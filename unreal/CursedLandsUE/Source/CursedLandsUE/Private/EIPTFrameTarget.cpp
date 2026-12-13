#include "EIPTFrameTarget.h"
#include "EIDlss.h"
#include "EIFsr.h"
#include "EIOptions.h"
#include "EIPTPresets.h"
#include "EIRenderLighting.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include <array>

namespace EIPTFrameTarget
{
namespace
{
int32 AppliedTarget = 0, RefusedTarget = 0;
// The values and their priority (the ECVF_SetBy bits) as they were before the target took them.
struct FWas { float Value = 0.0f; uint32 Priority = 0; };
TOptional<std::array<FWas, 4>> Before;
const std::array<const TCHAR*, 4> DynamicResNames{TEXT("r.DynamicRes.OperationMode"), TEXT("r.DynamicRes.MinScreenPercentage"),
	TEXT("r.DynamicRes.MaxScreenPercentage"), TEXT("r.DynamicRes.FrameTimeBudget")};

IConsoleVariable* Find(size_t I) { return IConsoleManager::Get().FindConsoleVariable(DynamicResNames[I]); }

// A game setting may write it: not read-only, and nothing above a game setting has set it (EIPTPresets' rule).
bool Writable(const IConsoleVariable* V)
{
	const uint32 Flags = uint32(V->GetFlags());
	return !(Flags & uint32(ECVF_ReadOnly)) && (Flags & uint32(ECVF_SetByMask)) <= uint32(ECVF_SetByGameSetting);
}

// The earlier values back with their own priority, where the target still owns them (AUD-5f07c76: before, they came
// back as game settings and a refused write was never undone).
void RestoreBefore()
{
	if (!Before.IsSet()) return;
	for (size_t I = 0; I < DynamicResNames.size(); ++I)
	{
		IConsoleVariable* V = Find(I);
		if (!V || (uint32(V->GetFlags()) & uint32(ECVF_SetByMask)) != uint32(ECVF_SetByGameSetting)) continue;
		const FWas& W = (*Before)[I];
		V->ClearFlags(ECVF_SetByMask);
		V->Set(W.Value, EConsoleVariableFlags(W.Priority));
	}
	Before.Reset();
}

std::array<float, 4> TargetValues(int32 Want)
{
	return {2.0f, float(ei::path_presets::TargetMinPercent), float(ei::path_presets::TargetMaxPercent), 1000.0f / float(Want)};
}

bool OwnsTarget(int32 Want)
{
	const auto Values = TargetValues(Want);
	for (size_t I = 0; I < Values.size(); ++I)
	{
		const auto* V = Find(I);
		if (!V || !Writable(V) || (uint32(V->GetFlags()) & uint32(ECVF_SetByMask)) != uint32(ECVF_SetByGameSetting)
			|| !FMath::IsNearlyEqual(V->GetFloat(), Values[I], 0.01f)) return false;
	}
	return true;
}

// All four or none: each must be writable, and each must read back as written.
bool Write(int32 Want)
{
	std::array<IConsoleVariable*, 4> Vars{};
	for (size_t I = 0; I < DynamicResNames.size(); ++I)
	{
		Vars[I] = Find(I);
		if (!Vars[I] || !Writable(Vars[I])) return false;
	}
	if (!Before.IsSet())
	{
		std::array<FWas, 4> Was{};
		for (size_t I = 0; I < Vars.size(); ++I) Was[I] = {Vars[I]->GetFloat(), uint32(Vars[I]->GetFlags()) & uint32(ECVF_SetByMask)};
		Before = Was;
	}
	const auto Values = TargetValues(Want);
	for (const size_t I : {size_t(1), size_t(2), size_t(3), size_t(0)}) Vars[I]->Set(Values[I], ECVF_SetByGameSetting);
	for (size_t I = 0; I < Vars.size(); ++I)
		if (!FMath::IsNearlyEqual(Vars[I]->GetFloat(), Values[I], 0.01f)) return false;
	return true;
}
}

int32 ApplyTarget(int32 Want)
{
	// A higher priority can take back any part of the target, including its millisecond budget.
	if (Want == AppliedTarget && (Want == 0 || OwnsTarget(Want))) return AppliedTarget;
	if (Want > 0 && Write(Want))
	{
		if (Want != AppliedTarget)
		{
			UE_LOG(LogTemp, Display, TEXT("EIPTFrameTarget: %d FPS"), Want);
		}
		AppliedTarget = Want;
		RefusedTarget = 0;
		return AppliedTarget;
	}
	RestoreBefore();
	if (Want > 0 && RefusedTarget != Want)
	{
		UE_LOG(LogTemp, Display, TEXT("EIPTFrameTarget: %d FPS refused (the renderer's settings are held)"), Want);
	}
	else if (Want == 0 && AppliedTarget != 0)
	{
		UE_LOG(LogTemp, Display, TEXT("EIPTFrameTarget: off"));
	}
	RefusedTarget = Want;
	AppliedTarget = 0;
	return AppliedTarget;
}

namespace
{
// scene_raytrace.gd _budget.configure, at a frame boundary and only when the answer changes.
void Tick()
{
	if (!EIPTPresets::Tuning() && AppliedTarget == 0) return;
	// The game's world, so a progressive view counts (CapabilityBlock refuses it).
	UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	const bool bCapable = EIRenderLighting::Supported() && EIPTPresets::CapabilityBlock(World) == nullptr;
	const bool bPathOn = ei::path_presets::frameTargetAdmitted(EIPTPresets::OwnsSaved(), EIRenderLighting::CommandLineOwnsMode(), bCapable,
		bCapable ? EIRenderLighting::EffectiveMode() : 0);
	const int32 Want = bPathOn ? ei::path_presets::frameTarget(EIPTPresets::Tuning(), EIOptions::Get("pt_mode"), EIOptions::Get("pt_accumulation"),
		EIDlss::RayReconstructionEnabled(), EIDlss::Enabled() || EIFsr::UpscalingActive(), EIOptions::Get("pt_target_fps")) : 0;
	ApplyTarget(Want);
}

const FDelayedAutoRegisterHelper FrameTargetHook(EDelayedRegisterRunPhase::PreObjectSystemReady, []
{
	FCoreDelegates::OnBeginFrame.AddStatic(&Tick);
});
}

int32 Applied() {return AppliedTarget;}

void Fields(FJsonObject& Out)
{
	Out.SetNumberField(TEXT("path_frame_target"), AppliedTarget);
	for (const TCHAR* Name : DynamicResNames)
		if (auto* V = IConsoleManager::Get().FindConsoleVariable(Name)) Out.SetNumberField(Name, V->GetFloat());
}
}
