// The project's global shaders and the screen ramp pass (EIScreenRamp.h).
#include "EIScreenRamp.h"

#include "CommonRenderResources.h"
#include "Framework/Application/SlateApplication.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PipelineStateCache.h"
#include "RHIStaticStates.h"
#include "RenderingThread.h"
#include "Rendering/SlateRenderer.h"
#include "ShaderParameterStruct.h"
#include "Slate/SlateViewportProvider.h"

class FEIScreenRampVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FEIScreenRampVS);
	SHADER_USE_PARAMETER_STRUCT(FEIScreenRampVS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FEIScreenRampVS, "/CursedLands/Private/EIScreenRamp.usf", "MainVS", SF_Vertex);

class FEIScreenRampPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FEIScreenRampPS);
	SHADER_USE_PARAMETER_STRUCT(FEIScreenRampPS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_TEXTURE(Texture2D<float4>, Source)
		SHADER_PARAMETER(FVector4f, Ramp)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FEIScreenRampPS, "/CursedLands/Private/EIScreenRamp.usf", "MainPS", SF_Pixel);

namespace
{
// Render-thread state (the ramp copied over from the game thread).
FVector4f RampRT(0.0f, 1.0f, 0.0f, 1.0f);
bool bOnRT = false;
FTextureRHIRef CopyRT;
std::atomic<int32> FramesDone{0};
FString ShotRT;  // a requested shot of the ramped back buffer (smoke runs)
bool bHooked = false;

bool HdrOutput()
{
	static const IConsoleVariable* Hdr = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.EnableHDROutput"));
	return Hdr && Hdr->GetInt() != 0;
}

void RampBackBuffer(SWindow&, ISlateViewportProvider& Viewport)
{
	FRHITexture* Back = Viewport.GetBackBufferResource();
	if (!bOnRT || !Back)
	{
		return;
	}
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	const FIntPoint Size(int32(Back->GetSizeX()), int32(Back->GetSizeY()));
	if (!CopyRT || CopyRT->GetSizeX() != uint32(Size.X) || CopyRT->GetSizeY() != uint32(Size.Y) || CopyRT->GetFormat() != Back->GetFormat())
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("EIScreenRampCopy"), Size, Back->GetFormat())
			.SetFlags(ETextureCreateFlags::ShaderResource)
			.SetInitialState(ERHIAccess::SRVGraphics);
		CopyRT = RHICmdList.CreateTexture(Desc);
	}
	RHICmdList.Transition({FRHITransitionInfo(Back, ERHIAccess::Unknown, ERHIAccess::CopySrc), FRHITransitionInfo(CopyRT, ERHIAccess::Unknown, ERHIAccess::CopyDest)});
	RHICmdList.CopyTexture(Back, CopyRT, FRHICopyTextureInfo());
	RHICmdList.Transition({FRHITransitionInfo(Back, ERHIAccess::CopySrc, ERHIAccess::RTV), FRHITransitionInfo(CopyRT, ERHIAccess::CopyDest, ERHIAccess::SRVGraphics)});
	FRHIRenderPassInfo Pass(Back, ERenderTargetActions::DontLoad_Store);
	RHICmdList.BeginRenderPass(Pass, TEXT("EIScreenRamp"));
	{
		RHICmdList.SetViewport(0.0f, 0.0f, 0.0f, float(Size.X), float(Size.Y), 1.0f);
		FGlobalShaderMap* Map = GetGlobalShaderMap(GMaxRHIFeatureLevel);
		TShaderMapRef<FEIScreenRampVS> VS(Map);
		TShaderMapRef<FEIScreenRampPS> PS(Map);
		FGraphicsPipelineStateInitializer Pso;
		RHICmdList.ApplyCachedRenderTargets(Pso);
		Pso.BlendState = TStaticBlendState<>::GetRHI();
		Pso.RasterizerState = TStaticRasterizerState<>::GetRHI();
		Pso.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
		Pso.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
		Pso.BoundShaderState.VertexShaderRHI = VS.GetVertexShader();
		Pso.BoundShaderState.PixelShaderRHI = PS.GetPixelShader();
		Pso.PrimitiveType = PT_TriangleList;
		SetGraphicsPipelineState(RHICmdList, Pso, 0);
		FEIScreenRampPS::FParameters P;
		P.Source = CopyRT;
		P.Ramp = RampRT;
		SetShaderParameters(RHICmdList, PS, PS.GetPixelShader(), P);
		RHICmdList.DrawPrimitive(0, 1, 1);
	}
	RHICmdList.EndRenderPass();
	++FramesDone;
	if (!ShotRT.IsEmpty())
	{
		// The ramped frame as the player sees it (engine screenshots are taken before this pass).
		TArray<FColor> Pixels;
		RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::RTV, ERHIAccess::CopySrc));
		RHICmdList.ReadSurfaceData(Back, FIntRect(FIntPoint::ZeroValue, Size), Pixels, FReadSurfaceDataFlags());
		RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::CopySrc, ERHIAccess::RTV));
		for (FColor& C : Pixels)
		{
			C.A = 255;
		}
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
		FFileHelper::SaveArrayToFile(Png, *ShotRT);
		ShotRT.Reset();
	}
}
// Bound once at engine start: adding the binding at the first Set ran on the game thread while the render thread
// could broadcast the same delegate (see FEIFrozenFrame::PresentHookHandle). Set binds only if this missed.
const FDelayedAutoRegisterHelper RampHook(EDelayedRegisterRunPhase::EndOfEngineInit, []
{
	if (bHooked || !FSlateApplication::IsInitialized() || !FApp::CanEverRender() || !FSlateApplication::Get().GetRenderer()) return;
	FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddStatic(&RampBackBuffer);
	bHooked = true;
});
}  // namespace

namespace EIScreenRamp
{
bool Available()
{
	return FSlateApplication::IsInitialized() && FApp::CanEverRender() && !HdrOutput() && GDynamicRHI != nullptr;
}

bool Set(const FVector4f& Ramp)
{
	if (!Available())
	{
		return false;
	}
	if (!bHooked)
	{
		FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddStatic(&RampBackBuffer);
		bHooked = true;
	}
	const bool bOn = !(Ramp.X == 0.0f && Ramp.Y == 1.0f && Ramp.Z == 0.0f && Ramp.W == 1.0f);
	ENQUEUE_RENDER_COMMAND(EIScreenRampSet)([Ramp, bOn](FRHICommandListImmediate&)
	{
		RampRT = Ramp;
		bOnRT = bOn;
		if (!bOn)
		{
			CopyRT.SafeRelease();
		}
	});
	return true;
}

int32 Frames()
{
	return FramesDone.load();
}

void Shot(const FString& Path)
{
	ENQUEUE_RENDER_COMMAND(EIScreenRampShot)([Path](FRHICommandListImmediate&) { ShotRT = Path; });
}
}  // namespace EIScreenRamp

class FCursedLandsShadersModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// /CursedLands/... -> the project's Shaders folder.
		AddShaderSourceDirectoryMapping(TEXT("/CursedLands"), FPaths::Combine(FPaths::ProjectDir(), TEXT("Shaders")));
	}
};
IMPLEMENT_MODULE(FCursedLandsShadersModule, CursedLandsShaders);
