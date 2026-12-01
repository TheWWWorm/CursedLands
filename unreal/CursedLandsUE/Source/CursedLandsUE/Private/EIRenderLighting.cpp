#include "EIRenderLighting.h"
#include "EIGraphicsSettings.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "Dom/JsonObject.h"
#include "EIOptions.h"
#include "EIDlss.h"
#include "EIFormats.h"
#include "EIFsr.h"
#include "EIPTPresets.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "RHI.h"
#include "RenderUtils.h"

namespace EIRenderLighting
{
namespace
{
IConsoleVariable* SampledCVar(const TCHAR* Name)
{
	IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name);
	return V && !V->TestFlags(ECVF_Unregistered) && !V->TestFlags(ECVF_CreatedFromIni) ? V : nullptr;
}

// NvRTX's PlatformSupportsSampledLighting uses this per-shader-platform
// flag. Stock UE lacks the member, so even a placeholder cvar is insufficient.
template <typename PlatformInfo>
constexpr bool HasSampledShaderPlatformAPI()
{
	return requires(EShaderPlatform Platform) { PlatformInfo::GetSupportsRTXDISampledLighting(Platform); };
}

template <typename PlatformInfo>
bool SampledShaderPlatform(EShaderPlatform Platform)
{
	if constexpr (requires { PlatformInfo::GetSupportsRTXDISampledLighting(Platform); })
	{
		return PlatformInfo::GetSupportsRTXDISampledLighting(Platform);
	}
	else
	{
		return false;
	}
}

const TCHAR* SupportBlock(IConsoleVariable** OutIndirect = nullptr, IConsoleVariable** OutMode = nullptr)
{
	// Stock cannot gain this compiled shader-platform capability by registering
	// a cvar. Avoid probing absent NvRTX cvars every scene update on that build;
	// NvRTX still checks live registration and renderer state below.
	if constexpr (!HasSampledShaderPlatformAPI<FDataDrivenShaderPlatformInfo>())
	{
		return TEXT("Additional lighting modes require the NvRTX build of the game.");
	}
	else
	{
	IConsoleVariable* Indirect = SampledCVar(TEXT("r.SampledLighting.Indirect"));
	IConsoleVariable* Mode = Indirect ? SampledCVar(TEXT("r.SampledLighting.Indirect.Mode")) : nullptr;
	if (!Indirect || !Mode)
	{
		return TEXT("Additional lighting modes require the NvRTX build of the game.");
	}
	if (GUsingNullRHI || !GRHIGlobals.RayTracing.SupportsShaders || !IsRayTracingEnabled(GMaxRHIShaderPlatform))
	{
		return TEXT("Additional lighting modes require hardware ray tracing.");
	}
	if (!SampledShaderPlatform<FDataDrivenShaderPlatformInfo>(GMaxRHIShaderPlatform) ||
		(Substrate::IsSubstrateEnabled() && !Substrate::IsSubstrateBlendableGBufferEnabled(GMaxRHIShaderPlatform)))
	{
		return TEXT("The current shader configuration does not support NvRTX sampled lighting.");
	}
	// These handles are valid only for this query; no cross-call cache.
	if (OutIndirect) *OutIndirect = Indirect;
	if (OutMode) *OutMode = Mode;
	return nullptr;
	}
}
}

bool Supported()
{
	return SupportBlock() == nullptr;
}

bool BuiltIn()
{
	return HasSampledShaderPlatformAPI<FDataDrivenShaderPlatformInfo>();
}

bool CommandLineOwnsMode()
{
	const TCHAR* Cmd = FCommandLine::Get();
	FString Value;
	return FParse::Value(Cmd, TEXT("EIRender="), Value) || FParse::Value(Cmd, TEXT("EISampledLighting="), Value, false)
		|| FParse::Param(Cmd, TEXT("EINoRT")) || FParse::Value(Cmd, TEXT("EIRTDebug="), Value);
}

const TCHAR* SelectionBlock()
{
	if (CommandLineOwnsMode()) return TEXT("A launch option controls lighting for this session.");
 if(const TCHAR* Reason=EIPTPresets::LegacyBlock())return Reason;
	if (const TCHAR* Reason = SupportBlock()) return Reason;
	for (const TCHAR* Name : {TEXT("r.SampledLighting.Indirect"), TEXT("r.SampledLighting.Indirect.Mode")})
	{
		const IConsoleVariable* V = SampledCVar(Name);
		if (V->TestFlags(ECVF_ReadOnly) || (V->GetFlags() & ECVF_SetByMask) > ECVF_SetByGameSetting)
		{
			return TEXT("A renderer override controls lighting for this session.");
		}
	}
	return nullptr;
}

int32 EffectiveMode()
{
	IConsoleVariable* Indirect = nullptr;
	IConsoleVariable* Mode = nullptr;
	if (SupportBlock(&Indirect, &Mode) || !Indirect->GetBool()) return 0;
	return Mode->GetInt();
}

ei::Vec3 FigureZeroNormal(bool bFlora)
{
	static const bool bCrownsOnTheirSide = [] { FString V; return FParse::Value(FCommandLine::Get(), TEXT("EICrown="), V) && V == TEXT("side"); }();
	return PlansSampledLighting() && (!bFlora || bCrownsOnTheirSide) ? ei::fig::TracedZeroNormal : ei::fig::ZeroNormal;
}

bool PlansSampledLighting()
{
	if (EffectiveMode() > 0) return true;
	if (CommandLineOwnsMode() || !Supported()) return false;
	if (EIPTPresets::OwnsSaved()) return EIPTPresets::DisplayValue() > 0;
	return EIOptions::IsSet("lighting_mode") && EIOptions::Get("lighting_mode") > 0;
}

bool DrawsSampledLighting()
{
	static bool bSeenSampled = false;
	if (EffectiveMode() > 0)
	{
		bSeenSampled = true;
		return true;
	}
	return !bSeenSampled && PlansSampledLighting();
}

bool ApplyPlayerMode(int32 Mode)
{
	if (Mode < 0 || Mode > 3 || SelectionBlock()) return false;
	if (Mode > 0) SampledCVar(TEXT("r.SampledLighting.Indirect.Mode"))->Set(Mode, ECVF_SetByGameSetting);
	SampledCVar(TEXT("r.SampledLighting.Indirect"))->Set(Mode != 0, ECVF_SetByGameSetting);
    const bool Applied=EffectiveMode()==Mode;
    if(Applied)EIGraphicsSettings::RefreshWorld(GEngine && GEngine->GameViewport?GEngine->GameViewport->GetWorld():nullptr);
    return Applied;
}

void ApplySavedMode()
{
	const bool bPreset = EIPTPresets::ApplySaved(GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr);
	if (!bPreset && !CommandLineOwnsMode() && EIOptions::IsSet("lighting_mode"))
	{
		const int32 Mode = EIOptions::Get("lighting_mode");
		if (!ApplyPlayerMode(Mode) && Mode != EffectiveMode())
		{
			UE_LOG(LogTemp, Warning, TEXT("Saved indirect lighting mode %d unavailable; active %d (%s)"), Mode,
				EffectiveMode(), SelectionBlock() ? SelectionBlock() : TEXT("mode write rejected"));
		}
	}
	EIDlss::ApplySaved();
}

void Fields(FJsonObject& Out)
{
	EIDlss::Fields(Out);
	EIFsr::Fields(Out);
	Out.SetNumberField(TEXT("option_lighting_mode"), EIOptions::Get("lighting_mode"));
	Out.SetNumberField(TEXT("lighting_mode_effective"), EffectiveMode());
	Out.SetBoolField(TEXT("sampled_lighting_supported"), Supported());
	Out.SetBoolField(TEXT("lighting_mode_changeable"), SelectionBlock() == nullptr);
}
}
