#include "EICoopMotionProbe.h"

namespace
{
double Percentile(TArray<double> Values, double Q)
{
	if (Values.IsEmpty()) return 0;
	Values.Sort();
	return Values[FMath::Clamp(int32(FMath::FloorToDouble(Q * (Values.Num() - 1) + .5)), 0, Values.Num() - 1)];
}
// Ground speed a frame (cm/s) over the walk's steady part, and how evenly it ran.
TSharedRef<FJsonObject> Evenness(const TArray<FEICoopMotionProbe::FSample>& S, int32 First, int32 Last, bool bCamera)
{
	TArray<double> Speeds;
	for (int32 I = First + 1; I <= Last; ++I)
	{
		const double Dt = S[I].Time - S[I - 1].Time;
		if (Dt <= 1e-4) continue;
		const FVector& A = bCamera ? S[I - 1].Camera : S[I - 1].Hero;
		const FVector& B = bCamera ? S[I].Camera : S[I].Hero;
		Speeds.Add(FVector::Dist2D(A, B) / Dt);
	}
	auto Out = MakeShared<FJsonObject>();
	double Sum = 0, Squares = 0;
	for (const double V : Speeds) Sum += V;
	const double Mean = Speeds.IsEmpty() ? 0 : Sum / Speeds.Num();
	for (const double V : Speeds) Squares += FMath::Square(V - Mean);
	const double Deviation = Speeds.Num() > 1 ? FMath::Sqrt(Squares / (Speeds.Num() - 1)) : 0;
	int32 Stalls = 0, Surges = 0;
	TArray<double> Jerks;
	for (int32 I = 0; I < Speeds.Num(); ++I)
	{
		Stalls += Speeds[I] < .3 * Mean;
		Surges += Speeds[I] > 1.6 * Mean;
		if (I && Mean > 1) Jerks.Add(FMath::Abs(Speeds[I] - Speeds[I - 1]) / Mean);
	}
	Out->SetNumberField(TEXT("frames"), Speeds.Num());
	Out->SetNumberField(TEXT("mean_cm_s"), Mean);
	Out->SetNumberField(TEXT("cv"), Mean > 1 ? Deviation / Mean : 0);
	Out->SetNumberField(TEXT("stall_frames"), Stalls);
	Out->SetNumberField(TEXT("surge_frames"), Surges);
	Out->SetNumberField(TEXT("jerk_p95"), Percentile(Jerks, .95));
	Out->SetNumberField(TEXT("jerk_max"), Jerks.IsEmpty() ? 0 : FMath::Max(Jerks));
	return Out;
}
}

void FEICoopMotionProbe::Start()
{
	Samples.Reset();
	LastSerial = 0;
	bActive = true;
}

void FEICoopMotionProbe::Add(double Time, const FVector& Hero, const FVector& Camera, uint64 Serial, double Delay, double Render, double PoseHost, const FVector& PoseFeet)
{
	if (!bActive) return;
	FSample& Row = Samples.AddDefaulted_GetRef();
	Row.Time = Time;
	Row.Hero = Hero;
	Row.Camera = Camera;
	Row.bArrived = LastSerial && Serial != LastSerial;
	Row.Delay = Delay;
	Row.Render = Render;
	Row.PoseHost = PoseHost;
	Row.PoseFeet = PoseFeet;
	LastSerial = Serial;
}

TSharedRef<FJsonObject> FEICoopMotionProbe::Summary() const
{
	auto Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("samples"), Samples.Num());
	if (Samples.Num() < 3) return Out;
	TArray<double> Frames, Gaps;
	double LastArrival = -1;
	for (int32 I = 1; I < Samples.Num(); ++I)
	{
		Frames.Add(Samples[I].Time - Samples[I - 1].Time);
		if (!Samples[I].bArrived) continue;
		if (LastArrival >= 0) Gaps.Add(Samples[I].Time - LastArrival);
		LastArrival = Samples[I].Time;
	}
	Out->SetNumberField(TEXT("frame_mean_s"), Percentile(Frames, .5));
	Out->SetNumberField(TEXT("frame_max_s"), FMath::Max(Frames));
	Out->SetNumberField(TEXT("arrivals"), Gaps.Num() + (LastArrival >= 0));
	Out->SetNumberField(TEXT("arrival_gap_p50_s"), Percentile(Gaps, .5));
	Out->SetNumberField(TEXT("arrival_gap_p95_s"), Percentile(Gaps, .95));
	Out->SetNumberField(TEXT("arrival_gap_max_s"), Gaps.IsEmpty() ? 0 : FMath::Max(Gaps));
	// The walk: from the first frame the hero is drawn moving to the last, less
	// its start and stop (0.4 s each), where speed changes on purpose.
	int32 First = INDEX_NONE, Last = INDEX_NONE;
	for (int32 I = 1; I < Samples.Num(); ++I)
		if (FVector::Dist2D(Samples[I].Hero, Samples[I - 1].Hero) > 1)
		{
			if (First == INDEX_NONE) First = I - 1;
			Last = I;
		}
	if (First == INDEX_NONE) return Out;
	// From the probe's start to the first frame the hero is drawn moving: the
	// order's round trip and playback delay (the script orders the move one
	// driver step, 0.15 s, after "motionprobe start").
	Out->SetNumberField(TEXT("first_move_s"), Samples[First + 1].Time - Samples[0].Time);
	const double From = Samples[First].Time + .4, To = Samples[Last].Time - .4;
	while (First < Last && Samples[First].Time < From) ++First;
	while (Last > First && Samples[Last].Time > To) --Last;
	Out->SetNumberField(TEXT("walk_s"), Samples[Last].Time - Samples[First].Time);
	Out->SetNumberField(TEXT("walk_m"), FVector::Dist2D(Samples[First].Hero, Samples[Last].Hero) / 100);
	Out->SetObjectField(TEXT("hero"), Evenness(Samples, First, Last, false));
	Out->SetObjectField(TEXT("camera"), Evenness(Samples, First, Last, true));
	// Every frame, for a closer look: time, hero x y, camera x y, arrival, delay,
	// lag, and the newest pose's host time, x and y.
	TArray<TSharedPtr<FJsonValue>> Trace;
	for (const FSample& Row : Samples)
	{
		TArray<TSharedPtr<FJsonValue>> Cells;
		for (const double V : {Row.Time - Samples[0].Time, Row.Hero.X, Row.Hero.Y, Row.Camera.X, Row.Camera.Y, double(Row.bArrived), Row.Delay, Row.Render, Row.PoseHost, Row.PoseFeet.X, Row.PoseFeet.Y})
			Cells.Add(MakeShared<FJsonValueNumber>(V));
		Trace.Add(MakeShared<FJsonValueArray>(Cells));
	}
	Out->SetArrayField(TEXT("trace"), Trace);
	return Out;
}
