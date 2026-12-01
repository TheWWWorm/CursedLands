#include "EIFrameGenSmoke.h"

#include "Dom/JsonObject.h"
#include "EIDlssFG.h"
#include "EIFormats_options.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIPlayGameMode.h"
#include "EIShaderWarmup.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"

namespace EIFrameGenSmoke
{
namespace
{
enum class EStep { Wait, Open, Flip, Accept, Close, Watch, Done };
struct FToggleState
{
	EStep Step = EStep::Wait;
	float Clock = 0.0f;   // real seconds in the current step (the menu pauses the world)
	float Steady = 0.0f;  // real seconds the field has shown the option's state
	int32 Cycles = 0, Generated = 0;
	int32 Before = -1;
	bool bGeneratedThisCycle = false;
	FString Row, Log;
};
FToggleState& ToggleState()
{
	static FToggleState S;
	return S;
}
int32 Wanted()
{
	static int32 N = -1;
	if (N < 0 && !FParse::Value(FCommandLine::Get(), TEXT("EIPlayFrameGenToggles="), N)) N = 0;
	return N;
}

// CL-163 stress: -EIPlayFrameGenResizes=N resizes a window that is generating, N times, through the player's own
// resolution path (EIOptions::ApplyResolution, which stops generation in the same call). With
// -EIPlayFrameGenResizeSettle=S the driver stops generation first and resizes S real seconds later instead.
struct FResizeState
{
	float Clock = 0.0f, Steady = 0.0f;
	int32 Cycles = 0, Generated = 0;
	bool bSettling = false;
	FString Log;
};
FResizeState& ResizeState()
{
	static FResizeState S;
	return S;
}
void TickResizes(float Elapsed, float PlaySeconds)
{
	static int32 N = -1;
	static float Settle = 0.0f;
	if (N < 0)
	{
		if (!FParse::Value(FCommandLine::Get(), TEXT("EIPlayFrameGenResizes="), N)) N = 0;
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayFrameGenResizeSettle="), Settle);
	}
	FResizeState& S = ResizeState();
	if (N <= 0 || S.Cycles >= N || EIShaderWarmup::Active() || Elapsed < PlaySeconds * 0.1f) return;
	const float Dt = FApp::GetDeltaTime();
	S.Clock += Dt;
	if (S.bSettling)
	{
		if (S.Clock < Settle) return;
	}
	else
	{
		S.Steady = EIDlssFG::Generating() ? S.Steady + Dt : 0.0f;
		if (S.Steady < 1.0f) return;
		++S.Generated;
		if (Settle > 0.0f)
		{
			EIDlssFG::SuspendForViewportChange();
			S.bSettling = true;
			S.Clock = 0.0f;
			return;
		}
	}
	// Two sizes from the player's list, alternately (index 0 is the native work area).
	EIOptions::Set("resolution", 1 + S.Cycles % 2);
	EIOptions::ApplyResolution();
	++S.Cycles;
	S.bSettling = false;
	S.Steady = 0.0f;
	S.Clock = 0.0f;
}
}

void Tick(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds)
{
	TickResizes(Elapsed, PlaySeconds);
	FToggleState& S = ToggleState();
	const int32 N = Wanted();
	if (N <= 0 || S.Step == EStep::Done) return;
	const float Dt = FApp::GetDeltaTime();
	S.Clock += Dt;
	const bool bOption = EIOptions::Get("rtx_frame_generation") > 0;
	switch (S.Step)
	{
	case EStep::Wait:
		if (EIShaderWarmup::Active() || Elapsed < PlaySeconds * 0.15f) return;
		// The state the option asks for: generating when on, not generating when off.
		S.Steady = EIDlssFG::Generating() == bOption ? S.Steady + Dt : 0.0f;
		if (S.Steady < 3.0f) return;
		S.Before = bOption ? 1 : 0;
		Mode.OpenOptions();
		S.Step = EStep::Open;
		S.Clock = 0.0f;
		return;
	case EStep::Open:
		if (S.Clock < 1.0f) return;
		if (!Mode.OptionsPanel.IsValid() || !Mode.OptionsPanel->IsUp())
		{
			S.Log += TEXT(" [options did not open]");
			S.Step = EStep::Done;
			return;
		}
		Mode.OptionsPanel->ClickAt(SEIOptions::GroupPoint(ei::options::ScreenGroup), false);
		S.Step = EStep::Flip;
		S.Clock = 0.0f;
		return;
	case EStep::Flip:
	{
		if (S.Clock < 0.5f) return;
		SEIOptions& O = *Mode.OptionsPanel;
		const auto* Found = O.Rows.Find(ei::options::FramesRow);
		S.Row = Found ? Found->Name : FString(TEXT("none"));
		// The row offers Off and On for DLSS; a player clicks its control until the value changes.
		for (int32 I = 0; I < 3 && (O.Values["rtx_frame_generation"] > 0) == (S.Before > 0); ++I)
			O.ClickAt(SEIOptions::RowPoint(ei::options::FramesRow, true), false);
		S.Step = EStep::Accept;
		S.Clock = 0.0f;
		return;
	}
	case EStep::Accept:
		if (S.Clock < 0.5f) return;
		Mode.OptionsPanel->Accept();
		S.Step = EStep::Close;
		S.Clock = 0.0f;
		return;
	case EStep::Close:
		if (S.Clock < 1.0f) return;
		if (Mode.OptionsPanel.IsValid() && Mode.OptionsPanel->IsUp()) Mode.OptionsPanel->Close();
		Mode.CloseEscMenu();
		S.bGeneratedThisCycle = false;
		S.Step = EStep::Watch;
		S.Clock = 0.0f;
		return;
	case EStep::Watch:
		S.bGeneratedThisCycle |= EIDlssFG::Generating();
		if (S.Clock < 5.0f) return;
		++S.Cycles;
		if (bOption && S.bGeneratedThisCycle) ++S.Generated;
		S.Log += FString::Printf(TEXT(" [%d row=%s %d->%d window=%d generated=%d]"), S.Cycles, *S.Row, S.Before,
			bOption ? 1 : 0, EIOptions::ActualWindowMode(), S.bGeneratedThisCycle ? 1 : 0);
		S.Step = S.Cycles >= N ? EStep::Done : EStep::Wait;
		S.Steady = 0.0f;
		S.Clock = 0.0f;
		return;
	default:
		return;
	}
}

void Fields(FJsonObject& J)
{
	const FToggleState& S = ToggleState();
	J.SetNumberField(TEXT("fg_toggle_cycles"), S.Cycles);
	J.SetNumberField(TEXT("fg_toggle_generated"), S.Generated);
	J.SetStringField(TEXT("fg_toggle_log"), S.Log.TrimStart());
	const FResizeState& R = ResizeState();
	J.SetNumberField(TEXT("fg_resize_cycles"), R.Cycles);
	J.SetNumberField(TEXT("fg_resize_generated"), R.Generated);
}
}
