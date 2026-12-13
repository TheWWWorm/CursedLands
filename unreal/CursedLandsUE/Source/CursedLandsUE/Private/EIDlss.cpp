#include "EIDlss.h"
#include "EIFsr.h"
#include "EIOptions.h"
#include "EIRenderLighting.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "UnrealClient.h"
#if EI_WITH_DLSS
#include "DLSSLibrary.h"
#endif

namespace EIDlss
{
namespace
{
IConsoleVariable* Variable(const TCHAR* Name) { return IConsoleManager::Get().FindConsoleVariable(Name); }
[[maybe_unused]] bool RendererOwns(const TCHAR* Name)
{
    const auto V = Variable(Name);
    return V && (V->TestFlags(ECVF_ReadOnly) || (V->GetFlags() & ECVF_SetByMask) >= ECVF_SetByCommandline);
}
#if EI_WITH_DLSS
struct FPreviousSettings
{
    bool Saved=false;float Percentage=100;int32 Upscaler=1,Upsampling=1,Method=ei::graphics_options::UpscalerAaMethod;
    TMap<FString,int32> Denoisers;
};
FPreviousSettings Previous;
void SetPlayerVariable(const TCHAR* Name,float Value)
{
    if(auto V=Variable(Name)) V->Set(Value,EConsoleVariableFlags(FMath::Max(uint32(ECVF_SetByGameSetting),uint32(V->GetFlags() & ECVF_SetByMask))));
}
UDLSSMode QualityMode(int32 Quality)
{
    const UDLSSMode Modes[]{UDLSSMode::Off,UDLSSMode::DLAA,UDLSSMode::Quality,UDLSSMode::Balanced,UDLSSMode::Performance,UDLSSMode::UltraPerformance};
    return Modes[FMath::Clamp(Quality,0,5)];
}
float Percentage(int32 Quality)
{
    FVector2D Size(1920,1080);
    if(GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
        Size=FVector2D(GEngine->GameViewport->Viewport->GetSizeXY());
    bool Available=false,Fixed=false;float Optimal=100,Minimum=100,Maximum=100,Sharpness=0;
    UDLSSLibrary::GetDLSSModeInformation(QualityMode(Quality),Size,Available,Optimal,Fixed,Minimum,Maximum,Sharpness);
    return Available?Optimal:0;
}
#endif
}
bool Supported()
{
#if EI_WITH_DLSS
    return UDLSSLibrary::IsDLSSSupported();
#else
    return false;
#endif
}
bool RayReconstructionSupported()
{
#if EI_WITH_DLSS
    return UDLSSLibrary::IsDLSSRRSupported();
#else
    return false;
#endif
}
bool Enabled()
{
#if EI_WITH_DLSS
    return UDLSSLibrary::IsDLSSEnabled();
#else
    return false;
#endif
}
bool RayReconstructionEnabled()
{
#if EI_WITH_DLSS
    return UDLSSLibrary::IsDLSSRREnabled();
#else
    return false;
#endif
}
bool EnableLaunchReconstruction()
{
#if EI_WITH_DLSS
    // CL-719: use the same SDK guard and denoiser ownership as the options path.
    if (!Enabled() || !RayReconstructionSupported()) return false;
    UDLSSLibrary::EnableDLSSRR(true);
    return RayReconstructionEnabled();
#else
    return false;
#endif
}
bool CommandLineOwnsSettings()
{
    FString Value;
    const TCHAR* Cmd=FCommandLine::Get();
    if(FParse::Value(Cmd,TEXT("EIDLSS="),Value) || FParse::Param(Cmd,TEXT("EINoRT"))
        || FParse::Value(Cmd,TEXT("EIRTDebug="),Value)) return true;
    return FParse::Value(Cmd,TEXT("EIRender="),Value) &&
        (Value.Equals(TEXT("raster"),ESearchCase::IgnoreCase) || Value.Equals(TEXT("pathtracing"),ESearchCase::IgnoreCase));
}
const TCHAR* SelectionBlock(bool RayReconstruction, int32 FsrVersion, int32 DlssQuality)
{
    if(CommandLineOwnsSettings()) return TEXT("A launch option controls DLSS for this session.");
#if !EI_WITH_DLSS
    return TEXT("This build does not include NVIDIA DLSS.");
#else
    if(!Supported()) return TEXT("DLSS is unavailable on this GPU or driver, or its runtime could not be loaded.");
    // One external upscaler at a time: a running FSR is turned off first (the plugin's readme).
    if(FsrVersion < 0 ? EIFsr::UpscalingActive() : FsrVersion != 0) return TEXT("Set FSR upscaling to Off before selecting NVIDIA DLSS.");
    if(RayReconstruction && !RayReconstructionSupported())
        return TEXT("DLSS Ray Reconstruction is unavailable on this GPU or driver, or its runtime could not be loaded.");
    if(RayReconstruction && (DlssQuality < 0 ? EIOptions::Get("rtx_upscaling") : DlssQuality)==0) return TEXT("Select DLSS or DLAA first.");
    for(const TCHAR* Name:{TEXT("r.NGX.DLSS.Enable"),TEXT("r.NGX.DLSS.DenoiserMode"),TEXT("r.ScreenPercentage"),TEXT("r.TemporalAA.Upscaler"),TEXT("r.TemporalAA.Upsampling")})
        if(RendererOwns(Name)) return TEXT("A renderer override controls DLSS for this session.");
    return nullptr;
#endif
}
int32 EffectiveQuality()
{
    if(!Enabled()) return 0;
#if EI_WITH_DLSS
    const auto V=Variable(TEXT("r.ScreenPercentage"));
    if(V) for(int32 Mode=1;Mode<6;++Mode) if(FMath::IsNearlyEqual(V->GetFloat(),Percentage(Mode),.1f)) return Mode;
#endif
    return -1;
}
bool Apply(int32 Quality,int32 ReconstructionPreference)
{
    if(Quality<0 || Quality>5 || SelectionBlock()) return false;
#if EI_WITH_DLSS
    const bool RayReconstruction = ei::options::reconstruct(ReconstructionPreference, Quality,
        RayReconstructionSupported(), EIRenderLighting::EffectiveMode() >= 2);
    const float Percent=Quality?Percentage(Quality):100;
    if(Quality && Percent<=0) return false;
    if(Quality && !Enabled() && !Previous.Saved)
    {
        Previous.Saved=true;
        Previous.Denoisers.Reset();
        for(const TCHAR* Name:{TEXT("r.Shadow.Denoiser"),TEXT("r.Lumen.Reflections.ScreenSpaceReconstruction"),TEXT("r.Lumen.Reflections.Temporal"),TEXT("r.Lumen.Reflections.BilateralFilter"),TEXT("r.Lumen.Reflections.ExportHitT")})
            if(auto V=Variable(Name)) Previous.Denoisers.Add(Name,V->GetInt());
        if(auto V=Variable(TEXT("r.ScreenPercentage"))) Previous.Percentage=V->GetFloat();
        if(auto V=Variable(TEXT("r.TemporalAA.Upscaler"))) Previous.Upscaler=V->GetInt();
        if(auto V=Variable(TEXT("r.TemporalAA.Upsampling"))) Previous.Upsampling=V->GetInt();
        if(auto V=Variable(TEXT("r.AntiAliasingMethod"))) Previous.Method=V->GetInt();
    }
    // The official SDK wrapper snapshots/restores the ordinary denoisers.
    // Disable RR first, so turning SR off does not retain an implicit RR request.
    if(!Quality || !RayReconstruction) UDLSSLibrary::EnableDLSSRR(false);
    UDLSSLibrary::EnableDLSS(Quality!=0);
    if(Quality)
    {
        // UPS-8c444f1: the plugin runs only on a temporally upscaled view, which q_aa's Off or FXAA never give.
        SetPlayerVariable(TEXT("r.AntiAliasingMethod"),float(ei::graphics_options::UpscalerAaMethod));
        SetPlayerVariable(TEXT("r.ScreenPercentage"),Percent);
        UDLSSLibrary::EnableDLSSRR(RayReconstruction);
    }
    else
    {
        if(Previous.Saved)
        {
            SetPlayerVariable(TEXT("r.ScreenPercentage"),Previous.Percentage);
            SetPlayerVariable(TEXT("r.TemporalAA.Upscaler"),float(Previous.Upscaler));
            SetPlayerVariable(TEXT("r.TemporalAA.Upsampling"),float(Previous.Upsampling));
            SetPlayerVariable(TEXT("r.AntiAliasingMethod"),float(Previous.Method));
            Previous.Saved=false;
        }
        EIOptions::ApplyRenderScale();
    }
    return EffectiveQuality()==Quality;
#else
    return false;
#endif
}
void ApplySaved()
{
    if(CommandLineOwnsSettings()) return;
    if(EIOptions::IsSet("rtx_upscaling") || EIOptions::IsSet("pt_ray_reconstruction"))
        Apply(EIOptions::Get("rtx_upscaling"),EIOptions::Get("pt_ray_reconstruction"));
}
void Fields(FJsonObject& Out)
{
#if EI_WITH_DLSS
    const auto Ordinary=MakeShared<FJsonObject>();
    for(const auto& Pair:Previous.Denoisers) Ordinary->SetNumberField(Pair.Key,Pair.Value);
    Out.SetObjectField(TEXT("dlss_ordinary_denoisers"),Ordinary);
#endif
    for(const TCHAR* Name:{TEXT("r.Shadow.Denoiser"),TEXT("r.Lumen.Reflections.ScreenSpaceReconstruction"),TEXT("r.Lumen.Reflections.Temporal"),TEXT("r.Lumen.Reflections.BilateralFilter"),TEXT("r.Lumen.Reflections.ExportHitT")})
        if(auto V=Variable(Name)) Out.SetNumberField(Name,V->GetInt());
    Out.SetBoolField(TEXT("dlss_supported"),Supported());
    Out.SetBoolField(TEXT("dlss_rr_supported"),RayReconstructionSupported());
    Out.SetBoolField(TEXT("dlss_enabled"),Enabled());
    Out.SetBoolField(TEXT("dlss_rr_enabled"),RayReconstructionEnabled());
    Out.SetNumberField(TEXT("dlss_quality_effective"),EffectiveQuality());
    Out.SetNumberField(TEXT("option_rtx_upscaling"),EIOptions::Get("rtx_upscaling"));
    Out.SetNumberField(TEXT("option_pt_ray_reconstruction"),EIOptions::Get("pt_ray_reconstruction"));
    if(auto V=Variable(TEXT("r.ScreenPercentage"))) Out.SetNumberField(TEXT("dlss_screen_percentage"),V->GetFloat());
}
}
