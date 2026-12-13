#include "EIFrameGenSmoke.h"

#include "Dom/JsonObject.h"
#include "EIDlss.h"
#include "EIDlssFG.h"
#include "HAL/IConsoleManager.h"
#include "EIFormats_options.h"
#include "EIFormats_dlssg.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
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
	ei::dlssg::PresentWindow Presents;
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
	ei::dlssg::PresentWindow Presents;
	FIntPoint Target = FIntPoint::ZeroValue;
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
	if (N <= 0 || S.Generated >= N || EIShaderWarmup::Active() || Elapsed < PlaySeconds * 0.1f) return;
	const float Dt = FApp::GetDeltaTime();
	S.Clock += Dt;
	if (S.bSettling)
	{
		if (S.Clock < Settle) return;
	}
	else
	{
		if (!GEngine || !GEngine->GameViewport || !GEngine->GameViewport->Viewport) return;
		const FIntPoint Actual = GEngine->GameViewport->Viewport->GetSizeXY();
		if (S.Cycles > S.Generated && Actual != S.Target) return;
		S.Steady = EIDlssFG::Generating() ? S.Steady + Dt : 0.0f;
		const bool Measured = S.Presents.observe(GFrameNumber, FPlatformTime::Seconds(), EIDlssFG::PresentedFps() > 0);
		if (S.Steady < 1.0f || !Measured) return;
		if (S.Cycles > S.Generated)
		{
			++S.Generated;
			S.Log += FString::Printf(TEXT(" %dx%d:%u"), Actual.X, Actual.Y, S.Presents.samples);
			if (S.Generated >= N) return;
		}
		const auto Sizes = EIOptions::Resolutions();
		if (Sizes.Num() < 3) return;
		S.Target = Sizes[1] == Actual ? Sizes[2] : Sizes[1];
		if (Settle > 0.0f)
		{
			EIDlssFG::SuspendForViewportChange();
			S.bSettling = true;
			S.Clock = 0.0f;
			return;
		}
	}
	// Two sizes from the player's list, alternately (index 0 is the native work area).
	const int32 Code = S.Target.X * 10000 + S.Target.Y;
	if (EIOptions::Get("resolution") == Code) EIOptions::ApplyResolution();
	else if (!EIOptions::Set("resolution", Code)) return;
	S.Presents = {};
	++S.Cycles;
	S.bSettling = false;
	S.Steady = 0.0f;
	S.Clock = 0.0f;
}

// UPS-8c444f1: -EIPlayUpscalerToDlss chooses NVIDIA DLSS on the anti-aliasing and upscaling row once, the player's way
// (Esc > Options > Display, the row's control clicked until DLSS is the choice, Accept), from whatever filter the
// options file stored. It logs "EIFrameGenSmoke: DLSS chosen in Options" before Accept, so a run's log shows whether
// the DLSS plugin created its NGX feature after the choice ("Creating   NGX DLSS Feature").
struct FUpscalerState
{
	EStep Step = EStep::Wait;
	float Clock = 0.0f;
	int32 Clicks = 0, QaaBefore = -1, AaBefore = -1, AaAfter = -1, Chosen = 0;
	bool bDlssAfter = false;
	FString Row, Log;
};
FUpscalerState& UpscalerState()
{
	static FUpscalerState S;
	return S;
}
int32 AaMethod()
{
	const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"));
	return V ? V->GetInt() : -1;
}
void TickUpscaler(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds)
{
	static int32 bWanted = -1;
	if (bWanted < 0) bWanted = FParse::Param(FCommandLine::Get(), TEXT("EIPlayUpscalerToDlss")) ? 1 : 0;
	FUpscalerState& S = UpscalerState();
	if (!bWanted || S.Step == EStep::Done) return;
	S.Clock += FApp::GetDeltaTime();
	switch (S.Step)
	{
	case EStep::Wait:
		if (EIShaderWarmup::Active() || Elapsed < PlaySeconds * 0.15f || S.Clock < 3.0f) return;
		S.QaaBefore = EIOptions::Get("q_aa");
		S.AaBefore = AaMethod();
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
		const auto* Found = O.Rows.Find(ei::options::MethodRow);
		S.Row = Found ? Found->Name : FString(TEXT("none"));
		// The row steps through its choices (Off, FXAA, TAA, TSR, NVIDIA DLSS, ...): click until DLSS is chosen.
		for (; S.Clicks < 8 && O.Values["rtx_upscaling"] <= 0; ++S.Clicks)
			O.ClickAt(SEIOptions::RowPoint(ei::options::MethodRow, true), false);
		S.Chosen = O.Values["rtx_upscaling"];
		S.Step = EStep::Accept;
		S.Clock = 0.0f;
		return;
	}
	case EStep::Accept:
		if (S.Clock < 0.5f) return;
		UE_LOG(LogTemp, Display, TEXT("EIFrameGenSmoke: DLSS chosen in Options (rtx_upscaling %d after %d clicks)"), S.Chosen, S.Clicks);
		Mode.OptionsPanel->Accept();
		S.Step = EStep::Close;
		S.Clock = 0.0f;
		return;
	case EStep::Close:
		if (S.Clock < 1.0f) return;
		if (Mode.OptionsPanel.IsValid() && Mode.OptionsPanel->IsUp()) Mode.OptionsPanel->Close();
		Mode.CloseEscMenu();
		S.Step = EStep::Watch;
		S.Clock = 0.0f;
		return;
	case EStep::Watch:
		if (S.Clock < 5.0f) return;
		S.AaAfter = AaMethod();
		S.bDlssAfter = EIDlss::Enabled();
		S.Log += FString::Printf(TEXT(" [row=%s q_aa=%d aa %d->%d rtx_upscaling=%d dlss=%d]"), *S.Row, S.QaaBefore, S.AaBefore,
			S.AaAfter, S.Chosen, S.bDlssAfter ? 1 : 0);
		S.Step = EStep::Done;
		return;
	default:
		return;
	}
}
}

void Tick(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds)
{
	TickResizes(Elapsed, PlaySeconds);
	TickUpscaler(Mode, Elapsed, PlaySeconds);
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
		S.Presents = {};
		S.bGeneratedThisCycle = false;
		S.Step = EStep::Watch;
		S.Clock = 0.0f;
		return;
	case EStep::Watch:
		if (bOption)
			S.bGeneratedThisCycle |= S.Presents.observe(GFrameNumber, FPlatformTime::Seconds(), EIDlssFG::PresentedFps() > 0);
		else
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
	J.SetStringField(TEXT("fg_resize_log"), R.Log.TrimStart());
	const FUpscalerState& U = UpscalerState();
	J.SetBoolField(TEXT("upscaler_flip_done"), U.Step == EStep::Done && U.AaAfter >= 0);
	J.SetNumberField(TEXT("upscaler_flip_q_aa"), U.QaaBefore);
	J.SetNumberField(TEXT("upscaler_flip_aa_before"), U.AaBefore);
	J.SetNumberField(TEXT("upscaler_flip_aa_after"), U.AaAfter);
	J.SetNumberField(TEXT("upscaler_flip_rtx_upscaling"), U.Chosen);
	J.SetBoolField(TEXT("upscaler_flip_dlss"), U.bDlssAfter);
	J.SetStringField(TEXT("upscaler_flip_log"), U.Log.TrimStart());
}
}
