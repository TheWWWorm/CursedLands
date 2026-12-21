// The saves' info and shots (game/save_info.gd SaveInfo), the Load / Save
// screen (ui/load_panel.gd LoadPanel) and the Esc menu (ui/esc_signpost.gd).
#include "EISaveScreens.h"
#include "EIAtomicFile.h"
#include "EIArtUpscale.h"
#include "EIMods.h"
#include "EIScriptIdentity.h"
#include "EISaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "EIPlayerSwap.h"
#include "EIOptions.h"
#include "EIRulesProfiles.h"

#include "EIAudioSubsystem.h"
#include "EIFormats_camp.h"
#include "EIFormats_campaignprofile.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIMessageBox.h"
#include "EIPortraits.h"
#include "EIFigureComponent.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "EIUIFont.h"
#include "EIUnrealConvert.h"
#include "Async/Async.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/ScopeLock.h"
#include "Containers/Ticker.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HDRHelper.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RHISurfaceDataConversion.h"
#include "Slate/SlateViewportProvider.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#endif

namespace
{
const FLinearColor SavePanel(0.0f, 0.0f, 0.0f, float(0xa0) / 255.0f);        // Interface800.PANEL
const FLinearColor SaveBar(FColor(0xa0, 0x68, 0x00, 0xc8));                 // Interface800.BAR
const FLinearColor SaveCaret(FColor(0xff, 0xb3, 0x31));                     // CPen 0x31b3ff
const TCHAR* const SaveBoardParts[2][2] = {{TEXT("load"), TEXT("loadlabel")}, {TEXT("save"), TEXT("savelabel")}};

TSharedPtr<FSlateFontMeasure> SaveMeasure()
{
	return FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
}

float SaveTextW(const FString& S, int32 Px)
{
	const TSharedPtr<FSlateFontMeasure> M = SaveMeasure();
	return M.IsValid() ? float(M->Measure(S, EIUIFont::Info(Px)).X) : float(S.Len() * Px) * 0.5f;
}

UEIGameDataSubsystem* SaveData(const UObject* Context)
{
	UEIGameDataSubsystem* Data = Context ? UEIGameDataSubsystem::Get(Context) : nullptr;
	return Data && Data->IsOpen() ? Data : nullptr;
}

FString SaveText(const UObject* Context, const FString& Key, const FString& Fallback)
{
	UEIGameDataSubsystem* Data = SaveData(Context);
	const FString T = Data ? Data->TextLine(Key) : FString();
	return T.IsEmpty() ? Fallback : T;
}

UTexture2D* SaveTransient(int32 W, int32 H, const TArray<FColor>& Pixels)
{
	UTexture2D* T = UTexture2D::CreateTransient(W, H, PF_B8G8R8A8);
	if (!T)
	{
		return nullptr;
	}
	T->SRGB = true;
	T->Filter = TF_Bilinear;
	FTexture2DMipMap& Mip = T->GetPlatformData()->Mips[0];
	void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Data, Pixels.GetData(), int64(Pixels.Num()) * sizeof(FColor));
	Mip.BulkData.Unlock();
	T->UpdateResource();
	return T;
}
}  // namespace

// --- the frozen frame -------------------------------------------------------

namespace
{
using FFrameResult = TFunction<void(int32, int32, const TArray<FColor>&)>;

struct FFrameCapture
{
	FDelegateHandle DrawHandle;
	FTSTicker::FDelegateHandle Timeout;
	FFrameResult Done;

	void Complete(int32 W, int32 H, const TArray<FColor>& Pixels)
	{
		UGameViewportClient::OnViewportRendered().Remove(DrawHandle);
		FTSTicker::RemoveTicker(Timeout);
		if (FFrameResult Callback = MoveTemp(Done))
		{
			Callback(W, H, Pixels);
		}
	}
};

// CL-184 / CL-141: the scene's pixels without stalling the game thread. The copy is queued behind the frame just drawn,
// read back once the GPU has finished it (polled each frame) and converted on a worker; Done runs on the game thread.
// The old path (ReadSurfaceData + FlushRenderingCommands) held the game thread for the GPU's whole queue, a visible
// hitch at 2560 x 1440 when Multiplayer, Autochess, Load or Options opened over the menu. -EIFrozenSync keeps it.
struct FAsyncScenePixels
{
	TUniquePtr<FRHIGPUTextureReadback> Readback;  // render thread
	FIntPoint Size = FIntPoint::ZeroValue;
	EPixelFormat Format = PF_Unknown;
	bool bHDR = false;
	EDisplayOutputFormat DisplayFormat = EDisplayOutputFormat::SDR_sRGB;
	TAtomic<bool> bPolling{false};
	TAtomic<bool> bFinished{false};
	FTSTicker::FDelegateHandle Poll;
	TFunction<void(FIntPoint, TArray<FColor>)> Done;  // game thread

	void Finish(FIntPoint Extent, TArray<FColor> Pixels)
	{
		check(IsInGameThread());
		if (bFinished.Exchange(true)) return;
		FTSTicker::RemoveTicker(Poll);
		if (auto Callback = MoveTemp(Done)) Callback(Extent, MoveTemp(Pixels));
	}
};

void ReadScenePixels(FViewport* Viewport, FIntPoint Size, bool bHDR, TFunction<void(FIntPoint, TArray<FColor>)> Done)
{
	const TSharedRef<FAsyncScenePixels, ESPMode::ThreadSafe> Read = MakeShared<FAsyncScenePixels, ESPMode::ThreadSafe>();
	Read->Size = Size;
	Read->bHDR = bHDR;
	Read->DisplayFormat = Viewport->GetDisplayOutputFormat();
	Read->Done = MoveTemp(Done);
	ENQUEUE_RENDER_COMMAND(EIQueueSceneRead)([Read, Viewport](FRHICommandListImmediate& Commands)
	{
		FRHITexture* Texture = Viewport->GetShaderResourceTexture();
		if (!Texture || uint32(Read->Size.X) > Texture->GetSizeX() || uint32(Read->Size.Y) > Texture->GetSizeY())
		{
			UE_LOG(LogTemp, Warning, TEXT("EIFrozenFrame: no scene texture for %dx%d (%s %dx%d)"), Read->Size.X, Read->Size.Y,
				Texture ? TEXT("texture") : TEXT("none"), Texture ? int32(Texture->GetSizeX()) : 0, Texture ? int32(Texture->GetSizeY()) : 0);
			return;
		}
		Read->Format = Texture->GetFormat();
		Read->Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("EIFrozenFrame"));
		Commands.Transition(FRHITransitionInfo(Texture, ERHIAccess::SRVMask, ERHIAccess::CopySrc));
		Read->Readback->EnqueueCopy(Commands, Texture, FIntVector::ZeroValue, 0, FIntVector(Read->Size.X, Read->Size.Y, 1));
		Commands.Transition(FRHITransitionInfo(Texture, ERHIAccess::CopySrc, ERHIAccess::SRVMask));
	});
	// One readiness check in flight at a time; a missing texture or readback ends with no pixels.
	Read->Poll = FTSTicker::GetCoreTicker().AddTicker(TEXT("EIFrozenFramePoll"), 0.0f, [Read](float)
	{
		if (Read->bFinished.Load()) return false;
		if (Read->bPolling.Exchange(true)) return true;
		ENQUEUE_RENDER_COMMAND(EIPollSceneRead)([Read](FRHICommandListImmediate&)
		{
			if (!Read->Readback)
			{
				AsyncTask(ENamedThreads::GameThread, [Read] { Read->Finish(FIntPoint::ZeroValue, {}); });
				return;
			}
			if (!Read->Readback->IsReady())
			{
				Read->bPolling = false;
				return;
			}
			const FIntPoint Size = Read->Size;
			const EPixelFormat Format = Read->Format;
			const int32 Stride = Size.X * GPixelFormats[Format].BlockBytes;
			int32 Pitch = 0, Height = 0;
			const auto* Source = static_cast<const uint8*>(Read->Readback->Lock(Pitch, &Height));
			TArray<uint8> Bytes;
			if (!Source || Pitch < Size.X || Height < Size.Y)
				UE_LOG(LogTemp, Warning, TEXT("EIFrozenFrame: readback %s pitch %d height %d for %dx%d format %d"),
					Source ? TEXT("mapped") : TEXT("unmapped"), Pitch, Height, Size.X, Size.Y, int32(Format));
			if (Source && Pitch >= Size.X && Height >= Size.Y)
			{
				Bytes.SetNumUninitialized(int64(Stride) * Size.Y);
				const int32 SourceStride = Pitch * GPixelFormats[Format].BlockBytes;
				for (int32 Y = 0; Y < Size.Y; ++Y)
					FMemory::Memcpy(Bytes.GetData() + int64(Y) * Stride, Source + int64(Y) * SourceStride, Stride);
			}
			if (Source) Read->Readback->Unlock();
			Read->Readback.Reset();
			Async(EAsyncExecution::ThreadPool, [Read, Size, Format, Stride, Bytes = MoveTemp(Bytes)]() mutable
			{
				TArray<FColor> Pixels;
				if (!Bytes.IsEmpty())
				{
					Pixels.SetNumUninitialized(Size.X * Size.Y);
					if (Read->bHDR)
					{
						TArray<FLinearColor> Linear;
						Linear.SetNumUninitialized(Pixels.Num());
						ConvertRAWSurfaceDataToFLinearColor(Format, Size.X, Size.Y, Bytes.GetData(), Stride, Linear.GetData(),
							FReadSurfaceDataFlags(RCM_MinMax));
						ConvertPixelDataToSCRGB(Linear, Read->DisplayFormat);
						for (int32 I = 0; I < Pixels.Num(); ++I) Pixels[I] = Linear[I].ToFColorSRGB();
					}
					else
					{
						ConvertRAWSurfaceDataToFColor(Format, Size.X, Size.Y, Bytes.GetData(), Stride, Pixels.GetData(), FReadSurfaceDataFlags());
					}
				}
				AsyncTask(ENamedThreads::GameThread, [Read, Size, Pixels = MoveTemp(Pixels)]() mutable
				{
					// The extent first: the arguments' order of evaluation is unspecified and the move empties Pixels.
					const FIntPoint Extent = Pixels.IsEmpty() ? FIntPoint::ZeroValue : Size;
					Read->Finish(Extent, MoveTemp(Pixels));
				});
			});
		});
		return true;
	});
}

bool FrozenSync()
{
	static const bool bSync = FParse::Param(FCommandLine::Get(), TEXT("EIFrozenSync"));
	return bSync;
}

int32 GBlockingFrameReads = 0;

// bWaitForWorld: skip the frames the world is not drawn in (the shader warmup's cover keeps it off for the first
// frames of a zone: a zone change's autosave read a black frame, GitHub #161), up to Timeout seconds.
void RequestFramePixels(UGameViewportClient* Client, bool bWithUI, FFrameResult Done, bool bWaitForWorld = false, float Timeout = 1.0f)
{
	if (!Client || !Client->Viewport)
	{
		Done(0, 0, {});
		return;
	}
	const TWeakObjectPtr<UGameViewportClient> ViewportClient(Client);
	const TWeakObjectPtr<UWorld> RequestedWorld(Client->GetWorld());
	const TSharedRef<FFrameCapture> Capture = MakeShared<FFrameCapture>();
	Capture->Done = MoveTemp(Done);
	// Read this viewport independently of UE's global screenshot request and file writer.
	Capture->DrawHandle = UGameViewportClient::OnViewportRendered().AddLambda([Capture, ViewportClient, RequestedWorld, bWithUI, bWaitForWorld](FViewport* Viewport)
	{
		const TSharedRef<FFrameCapture> Pending = Capture;
		UGameViewportClient* View = ViewportClient.Get();
		if (!View || !RequestedWorld.IsValid() || View->GetWorld() != RequestedWorld.Get())
		{
			Pending->Complete(0, 0, {});
			return;
		}
		if (View->Viewport != Viewport || (bWaitForWorld && View->bDisableWorldRendering))
		{
			return;
		}
		FIntPoint Size = Viewport->GetRenderTargetTextureSizeXY();
		TArray<FColor> Pixels;
		TArray<FLinearColor> HDR;
		const bool bHDR = Viewport->GetSceneHDREnabled();
		const TSharedPtr<SWindow> Window = bWithUI ? View->GetWindow() : nullptr;
		bool bRead = false;
		if (Window && FSlateApplication::IsInitialized())
		{
			FIntVector WindowSize(0, 0, 0);
			bRead = bHDR ? FSlateApplication::Get().TakeHDRScreenshot(Window.ToSharedRef(), HDR, WindowSize)
				: FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(), Pixels, WindowSize);
			Size = FIntPoint(WindowSize.X, WindowSize.Y);
		}
		else if (Size.X > 0 && Size.Y > 0 && !FrozenSync())
		{
			// Captured: no further frames are watched; the timeout still releases a caller whose read never lands.
			UGameViewportClient::OnViewportRendered().Remove(Pending->DrawHandle);
			ReadScenePixels(Viewport, Size, bHDR, [Pending](FIntPoint Extent, TArray<FColor> Read)
			{
				const bool bValid = Extent.X > 0 && Extent.Y > 0 && Read.Num() == int64(Extent.X) * Extent.Y;
				Pending->Complete(bValid ? Extent.X : 0, bValid ? Extent.Y : 0, Read);
			});
			return;
		}
		else if (Size.X > 0 && Size.Y > 0)
		{
			// The scene viewport's back buffer can exist only on the render thread.
			const FIntRect Rect(0, 0, Size.X, Size.Y);
			ENQUEUE_RENDER_COMMAND(EIReadSaveFrame)([Viewport, Rect, bHDR, &Pixels, &HDR](FRHICommandListImmediate& Commands)
			{
				FRHITexture* Texture = Viewport->GetShaderResourceTexture();
				if (!Texture || uint32(Rect.Max.X) > Texture->GetSizeX() || uint32(Rect.Max.Y) > Texture->GetSizeY())
				{
					return;
				}
				if (bHDR)
				{
					Commands.Transition(FRHITransitionInfo(Texture, ERHIAccess::SRVMask, ERHIAccess::CopySrc));
					Commands.ReadSurfaceData(Texture, Rect, HDR, FReadSurfaceDataFlags(RCM_MinMax));
					Commands.Transition(FRHITransitionInfo(Texture, ERHIAccess::CopySrc, ERHIAccess::SRVMask));
				}
				else
				{
					Commands.ReadSurfaceData(Texture, Rect, Pixels, FReadSurfaceDataFlags());
				}
			});
			FlushRenderingCommands();
			++GBlockingFrameReads;
			bRead = bHDR ? !HDR.IsEmpty() : !Pixels.IsEmpty();
		}
		if (bRead && bHDR)
		{
			ConvertPixelDataToSCRGB(HDR, Viewport->GetDisplayOutputFormat());
			Pixels.Reserve(HDR.Num());
			for (const FLinearColor& Color : HDR)
			{
				Pixels.Add(Color.ToFColorSRGB());
			}
		}
		const bool bValid = bRead && Size.X > 0 && Size.Y > 0 && Pixels.Num() == int64(Size.X) * Size.Y;
		Pending->Complete(bValid ? Size.X : 0, bValid ? Size.Y : 0, Pixels);
	});
	// A suspended or absent viewport still needs to release modal callers.
	Capture->Timeout = FTSTicker::GetCoreTicker().AddTicker(TEXT("EISaveFrame"), Timeout, [Capture](float)
	{
		const TSharedRef<FFrameCapture> Pending = Capture;
		Pending->Complete(0, 0, {});
		return false;
	});
}
}

void FEIFrozenFrame::Request(const TSharedPtr<FEIFrozenFrame>& Frame, TFunction<void()> Done, bool bWithUI)
{
	const TWeakPtr<FEIFrozenFrame> Weak = Frame;
	RequestFramePixels(Frame && GEngine ? GEngine->GameViewport : nullptr, bWithUI,
		[Weak, Done = MoveTemp(Done)](int32 W, int32 H, const TArray<FColor>& Pixels) mutable
	{
		if (IsEngineExitRequested()) return;
		if (W <= 0 || H <= 0 || !Weak.IsValid())
		{
			UE_LOG(LogTemp, Log, TEXT("EIFrozenFrame: no frame (%dx%d, %d pixels)"), W, H, Pixels.Num());
			if (Done) Done();
			return;
		}
		if (FrozenSync())
		{
			if (const TSharedPtr<FEIFrozenFrame> Target = Weak.Pin()) Target->Fill(W, H, Pixels);
			if (Done) Done();
			return;
		}
		// CL-184: the per-pixel grey and the shot's resize run on a worker; only the textures are made here.
		Async(EAsyncExecution::ThreadPool, [Weak, Done = MoveTemp(Done), W, H, Pixels = TArray<FColor>(Pixels)]() mutable
		{
			FEIFrozenFrame::FPrepared P = FEIFrozenFrame::Prepare(W, H, MoveTemp(Pixels));
			AsyncTask(ENamedThreads::GameThread, [Weak, Done = MoveTemp(Done), P = MoveTemp(P)]() mutable
			{
				// The render/task queues can drain after UObject shutdown has destroyed the transient package.
				if (IsEngineExitRequested()) return;
				if (const TSharedPtr<FEIFrozenFrame> Target = Weak.Pin()) Target->Apply(MoveTemp(P));
				if (Done) Done();
			});
		});
	});
}

namespace
{
struct FModalFrameCapture : public TSharedFromThis<FModalFrameCapture, ESPMode::ThreadSafe>
{
	FTSTicker::FDelegateHandle Timeout;
	TFunction<void()> Done;
	TWeakPtr<FEIFrozenFrame> Frame;
	TWeakObjectPtr<UGameViewportClient> Client;
	TWeakObjectPtr<UWorld> World;
	TAtomic<bool> bCompleted{false};
	// Readback state belongs to the render thread.
	TUniquePtr<FRHIGPUTextureReadback> Readback;
	FIntPoint ReadSize = FIntPoint::ZeroValue;
	EPixelFormat ReadFormat = PF_Unknown;
	bool bCopied = false;

	const SWindow* Window = nullptr;
	bool bCaptureHDR = false;
	EDisplayOutputFormat CaptureFormat = EDisplayOutputFormat::SDR_sRGB;

	// The render thread's step at each presented frame.
	void OnPresent(SWindow& DrawnWindow, ISlateViewportProvider& Viewport);
	void Complete(FIntPoint Extent, TArray<FColor> Grey);
};

// One present hook for the whole run (2026-11-22 co-op host crash: an access violation inside the Slate renderer's
// OnBackBufferReadyToPresent broadcast). Each capture added and removed its own binding on the game thread while the
// render thread broadcast the same delegate, which UE delegates do not allow. The hook is bound once at engine start;
// a capture only sets or clears the pending slot under a lock.
FCriticalSection PendingCaptureLock;
TSharedPtr<FModalFrameCapture, ESPMode::ThreadSafe> PendingCapture;

void PresentHook(SWindow& DrawnWindow, ISlateViewportProvider& Viewport)
{
	TSharedPtr<FModalFrameCapture, ESPMode::ThreadSafe> Capture;
	{
		FScopeLock Lock(&PendingCaptureLock);
		Capture = PendingCapture;
	}
	if (Capture) Capture->OnPresent(DrawnWindow, Viewport);
}

const FDelayedAutoRegisterHelper ModalCaptureHook(EDelayedRegisterRunPhase::EndOfEngineInit, []
{
	if (FSlateApplication::IsInitialized())
		if (FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer())
			FEIFrozenFrame::PresentHookHandle = Renderer->OnBackBufferReadyToPresent().AddStatic(&PresentHook);
});

void FModalFrameCapture::OnPresent(SWindow& DrawnWindow, ISlateViewportProvider& Viewport)
{
	const TSharedRef<FModalFrameCapture, ESPMode::ThreadSafe> Capture = AsShared();
	const bool bHDR = bCaptureHDR;
	const EDisplayOutputFormat DisplayFormat = CaptureFormat;
	if (&DrawnWindow != Window || Capture->bCompleted.Load() || Capture->bCopied) return;
	if (!Capture->Readback)
	{
		FRHITexture* Back = Viewport.GetBackBufferResource();
		if (!Back) return;
		const EPixelFormat Format = Back->GetFormat();
		if (Format != PF_B8G8R8A8 && Format != PF_R8G8B8A8 && Format != PF_A2B10G10R10 && Format != PF_FloatRGBA)
			return;
		Capture->ReadSize = Back->GetSizeXY();
		Capture->ReadFormat = Format;
		Capture->Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("EIQuestBackdrop"));
		auto& Commands = FRHICommandListImmediate::Get();
		Commands.Transition(FRHITransitionInfo(Back, ERHIAccess::Unknown, ERHIAccess::CopySrc));
		Capture->Readback->EnqueueCopy(Commands, Back);
		Commands.Transition(FRHITransitionInfo(Back, ERHIAccess::CopySrc, ERHIAccess::RTV));
		return;
	}
	if (!Capture->Readback->IsReady()) return;
	Capture->bCopied = true;
	const FIntPoint Size = Capture->ReadSize;
	const EPixelFormat Format = Capture->ReadFormat;
	const int32 Stride = Size.X * GPixelFormats[Format].BlockBytes;
	int32 Pitch = 0, Height = 0;
	const auto* Source = static_cast<const uint8*>(Capture->Readback->Lock(Pitch, &Height));
	TArray<uint8> Bytes;
	if (Source && Pitch >= Size.X && Height >= Size.Y)
	{
		Bytes.SetNumUninitialized(Stride * Size.Y);
		const int32 SourceStride = Pitch * GPixelFormats[Format].BlockBytes;
		for (int32 Y = 0; Y < Size.Y; ++Y)
			FMemory::Memcpy(Bytes.GetData() + Y * Stride, Source + Y * SourceStride, Stride);
	}
	if (Source) Capture->Readback->Unlock();
	Capture->Readback.Reset();
	Async(EAsyncExecution::ThreadPool, [Capture, Size, Format, Stride, bHDR, DisplayFormat, Bytes = MoveTemp(Bytes)]() mutable
	{
		if (Capture->bCompleted.Load()) return;
		TArray<FColor> Grey;
		if (!Bytes.IsEmpty())
		{
			Grey.SetNumUninitialized(Size.X * Size.Y);
			if (bHDR)
			{
				TArray<FLinearColor> Linear;
				Linear.SetNumUninitialized(Grey.Num());
				ConvertRAWSurfaceDataToFLinearColor(Format, Size.X, Size.Y, Bytes.GetData(), Stride,
					Linear.GetData(), FReadSurfaceDataFlags(RCM_MinMax));
				ConvertPixelDataToSCRGB(Linear, DisplayFormat);
				for (int32 I = 0; I < Grey.Num(); ++I) Grey[I] = Linear[I].ToFColorSRGB();
			}
			else
			{
				ConvertRAWSurfaceDataToFColor(Format, Size.X, Size.Y, Bytes.GetData(), Stride,
					Grey.GetData(), FReadSurfaceDataFlags());
			}
			for (FColor& C : Grey)
			{
				const uint8 Value = (2 * C.R + 4 * C.G + C.B + 8) >> 4;
				C = FColor(Value, Value, Value, 255);
			}
		}
		AsyncTask(ENamedThreads::GameThread, [Capture, Size, Grey = MoveTemp(Grey)]() mutable
		{
			Capture->Complete(Size, MoveTemp(Grey));
		});
	});
}

void FModalFrameCapture::Complete(FIntPoint Extent, TArray<FColor> Grey)
{
	{
		if (bCompleted.Exchange(true)) return;
		{
			FScopeLock Lock(&PendingCaptureLock);
			if (PendingCapture.Get() == this) PendingCapture.Reset();
		}
		FTSTicker::RemoveTicker(Timeout);
		if (IsEngineExitRequested() || !World.IsValid() || !Client.IsValid() || Client->GetWorld() != World.Get()) return;
		if (const TSharedPtr<FEIFrozenFrame> Target = Frame.Pin(); Target && !Grey.IsEmpty())
			Target->Grey.Reset(SaveTransient(Extent.X, Extent.Y, Grey));
		if (Done) Done();
	}
}
}

FDelegateHandle FEIFrozenFrame::PresentHookHandle;

void FEIFrozenFrame::RequestModal(const TSharedPtr<FEIFrozenFrame>& Frame, TFunction<void()> Done)
{
	UGameViewportClient* Client = GEngine ? GEngine->GameViewport.Get() : nullptr;
	const auto Window = Client ? Client->GetWindow() : nullptr;
	auto* Renderer = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer() : nullptr;
	if (!Client || !Client->Viewport || !Window || !Renderer || GUsingNullRHI || !PresentHookHandle.IsValid())
	{
		if (Done) Done();
		return;
	}
	const auto Capture = MakeShared<FModalFrameCapture, ESPMode::ThreadSafe>();
	TSharedPtr<FModalFrameCapture, ESPMode::ThreadSafe> Older;
	Capture->Frame = Frame;
	Capture->Client = Client;
	Capture->World = Client->GetWorld();
	Capture->Done = MoveTemp(Done);
	const bool bHDR = Client->Viewport->GetSceneHDREnabled();
	const auto DisplayFormat = Client->Viewport->GetDisplayOutputFormat();
	Capture->Window = Window.Get();
	Capture->bCaptureHDR = bHDR;
	Capture->CaptureFormat = DisplayFormat;
	{
		FScopeLock Lock(&PendingCaptureLock);
		Older = PendingCapture;
		PendingCapture = Capture;
	}
	if (Older) Older->Complete(FIntPoint::ZeroValue, {});
	Capture->Timeout = FTSTicker::GetCoreTicker().AddTicker(TEXT("EIQuestBackdrop"), 1.0f, [Capture](float)
	{
		Capture->Complete(FIntPoint::ZeroValue, {});
		return false;
	});
}

FEIFrozenFrame::FPrepared FEIFrozenFrame::Prepare(int32 InW, int32 InH, TArray<FColor> Colors)
{
	FPrepared P;
	if (InW <= 0 || InH <= 0 || Colors.Num() != InW * InH)
	{
		return P;
	}
	P.W = InW;
	P.H = InH;
	P.Pixels = MoveTemp(Colors);
	P.Grey.SetNumUninitialized(P.Pixels.Num());
	for (int32 I = 0; I < P.Pixels.Num(); ++I)
	{
		FColor& C = P.Pixels[I];
		C.A = 255;
		// Interface800.dim_layer on the shown (display) values.
		const uint8 V = uint8(FMath::Clamp(FMath::RoundToInt(0.125f * C.R + 0.25f * C.G + 0.0625f * C.B), 0, 255));
		P.Grey[I] = FColor(V, V, V, 255);
	}
	const std::pair<int, int> Size = ei::saves::shotSize(P.W, P.H);
	FImageUtils::ImageResize(P.W, P.H, P.Pixels, Size.first, Size.second, P.Small, false);
	if (P.Small.Num() == Size.first * Size.second)
	{
		P.SmallW = Size.first;
		P.SmallH = Size.second;
	}
	return P;
}

void FEIFrozenFrame::Apply(FPrepared&& P)
{
	if (P.W <= 0 || P.H <= 0)
	{
		return;
	}
	W = P.W;
	H = P.H;
	Pixels = MoveTemp(P.Pixels);
	Grey.Reset(SaveTransient(W, H, P.Grey));
	Shot.Reset(P.SmallW > 0 ? SaveTransient(P.SmallW, P.SmallH, P.Small) : nullptr);
	ShotW = P.SmallW;
	ShotH = P.SmallH;
	ShotPixels = MoveTemp(P.Small);
}

void FEIFrozenFrame::Fill(int32 InW, int32 InH, const TArray<FColor>& Colors)
{
	Apply(Prepare(InW, InH, Colors));
}

int32 FEIFrozenFrame::BlockingReads()
{
	return GBlockingFrameReads;
}

namespace
{
bool EncodeSaveShot(int32 W, int32 H, const TArray<FColor>& Pixels, TArray64<uint8>& Out)
{
	if (W <= 0 || H <= 0 || Pixels.Num() != int64(W) * H)
	{
		return false;
	}
	const std::pair<int, int> Size = ei::saves::shotSize(W, H);
	TArray<FColor> Small;
	FImageUtils::ImageResize(W, H, Pixels, Size.first, Size.second, Small, false);
	FImageUtils::PNGCompressImageArray(Size.first, Size.second, TArrayView64<const FColor>(Small.GetData(), Small.Num()), Out);
	return !Out.IsEmpty();
}
}

bool FEIFrozenFrame::ShotPng(TArray64<uint8>& Out) const
{
	// The shot Prepare resized on a worker (LDP-783ef41); a frame filled before it kept one resizes here.
	if (ShotW > 0 && ShotH > 0 && ShotPixels.Num() == int64(ShotW) * ShotH)
	{
		FImageUtils::PNGCompressImageArray(ShotW, ShotH, TArrayView64<const FColor>(ShotPixels.GetData(), ShotPixels.Num()), Out);
		return !Out.IsEmpty();
	}
	return EncodeSaveShot(W, H, Pixels, Out);
}

UTexture2D* EIInterfaceTexture(const UObject* Context, const char* Name)
{
	UEIGameDataSubsystem* Data = SaveData(Context);
	if (!Data)
	{
		return nullptr;
	}
	// Every menu open and save screen asks for the same few sheets (saveload, campinfo, Scrollbar): keep each one,
	// rooted, while the game's archives and mounted mods are unchanged (as EffectAtlas does; load audit, third
	// sweep). Upscaled art is still made per call, as before.
	const ei::GameData& Game = Data->Game();
	if (EIArtUpscale::Enabled())
	{
		const ei::Image Img = Game.loadImage(Name);
		return Img.valid() ? EIUnreal::MakeTexture(Img, true, true) : nullptr;
	}
	struct FKept
	{
		UTexture2D* Texture = nullptr;
		std::shared_ptr<ei::ResArchive> Textures, Menus;
		uint64 Revision = 0;
	};
	static TMap<FString, FKept> Kept;
	const FString Key = FString(UTF8_TO_TCHAR(Name)).ToLower();
	const uint64 Revision = EIMods::MountRevision();
	if (FKept* Found = Kept.Find(Key))
	{
		if (Found->Texture && Found->Textures == Game.textures && Found->Menus == Game.menus && Found->Revision == Revision)
			return Found->Texture;
		if (Found->Texture) Found->Texture->RemoveFromRoot();
		Kept.Remove(Key);
	}
	const ei::Image Img = Game.loadImage(Name);
	UTexture2D* Texture = Img.valid() ? EIUnreal::MakeTexture(Img, true, true) : nullptr;
	if (Texture)
	{
		Texture->AddToRoot();
		Kept.Add(Key, {Texture, Game.textures, Game.menus, Revision});
	}
	return Texture;
}

// --- SaveInfo ----------------------------------------------------------------

namespace EISaves
{
namespace
{
ei::campaignprofile::Id SaveProfile = ei::campaignprofile::Id::Original;
TMap<FString, uint64> PendingPreviews;
uint64 NextPreview = 0;

// Audit 2026-11-10 P2 (AUD-b16627c): a sidecar that could be neither replaced nor removed (locked, read-only)
// gets "<file>.stale" beside it. Readers skip a marked sidecar; a later successful write removes the mark.
FString StaleMark(const FString& Sidecar) { return Sidecar + TEXT(".stale"); }
bool MarkedStale(const FString& Sidecar) { return IFileManager::Get().FileExists(*StaleMark(Sidecar)); }
void ClearStale(const FString& Sidecar)
{
	if (MarkedStale(Sidecar)) IFileManager::Get().Delete(*StaleMark(Sidecar), false, true, true);
}

// The picture writes the thread pool makes, by file: the generation that may still write it. A newer request, a
// save or a delete of the slot changes it, so a late job drops its picture.
FCriticalSection& PreviewWriteLock()
{
	static FCriticalSection Lock;
	return Lock;
}
TMap<FString, uint64>& PreviewWritten()
{
	static TMap<FString, uint64> Written;
	return Written;
}
std::atomic<int32>& PreviewJobs()
{
	static std::atomic<int32> Jobs{0};
	return Jobs;
}
void ForgetPreviewWrite(const FString& PreviewFile)
{
	FScopeLock Lock(&PreviewWriteLock());
	PreviewWritten().Remove(PreviewFile);
}

FFrameResult DeferredPreview(const FString& WorldFile, const FString& PreviewFile)
{
	const uint64 Generation = ++NextPreview;
	PendingPreviews.Add(WorldFile, Generation);
	return [WorldFile, PreviewFile, Generation](int32 W, int32 H, const TArray<FColor>& Pixels)
	{
		const uint64* Current = PendingPreviews.Find(WorldFile);
		if (!Current || *Current != Generation)
		{
			return;
		}
		PendingPreviews.Remove(WorldFile);
		if (!IFileManager::Get().FileExists(*WorldFile))
		{
			return;
		}
		// The resize (from the full frame), the PNG and the flushed write held the game thread one frame after
		// every quick save and zone autosave (load audit LDP).
		{
			FScopeLock Lock(&PreviewWriteLock());
			PreviewWritten().Add(PreviewFile, Generation);
		}
		++PreviewJobs();
		Async(EAsyncExecution::ThreadPool, [PreviewFile, Generation, W, H, Copy = TArray<FColor>(Pixels)]()
		{
			ON_SCOPE_EXIT { --PreviewJobs(); };
			TArray64<uint8> Png;
			if (!EncodeSaveShot(W, H, Copy, Png)) return;
			FScopeLock Lock(&PreviewWriteLock());
			if (PreviewWritten().FindRef(PreviewFile) != Generation) return;
			PreviewWritten().Remove(PreviewFile);
			if (EIAtomicFile::Write(PreviewFile, Png)) ClearStale(PreviewFile);
		});
	};
}
}
bool SelectCampaign(const FString& Id)
{
	const std::string Stored = TCHAR_TO_UTF8(*Id);
	for (const auto Candidate : {ei::campaignprofile::Id::Original, ei::campaignprofile::Id::Astral})
	{
		if (ei::campaignprofile::matches(Stored, Candidate)) { SaveProfile = Candidate; return true; }
	}
	return false;
}
FString CampaignId()
{
	return UTF8_TO_TCHAR(std::string(ei::campaignprofile::name(SaveProfile)).c_str());
}
FString StorageSlot(const FString& LogicalSlot)
{
	const FString Subdirectory = UTF8_TO_TCHAR(std::string(ei::campaignprofile::saveSubdirectory(SaveProfile)).c_str());
	const FString Rules=EIRulesProfiles::StorageSuffix(CampaignId());
	const FString Base=Subdirectory.IsEmpty()?Rules:(Rules.IsEmpty()?Subdirectory:FPaths::Combine(Subdirectory,Rules));
	return Base.IsEmpty()?LogicalSlot:FPaths::Combine(Base,LogicalSlot);
}
FString Directory()
{
	const FString Base = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames"));
	const FString Subdirectory = StorageSlot(TEXT(""));
	return Subdirectory.IsEmpty() ? Base : FPaths::Combine(Base, Subdirectory);
}

FString SlotPath(const FString& Slot, const TCHAR* Ext)
{
	return FPaths::Combine(Directory(), Slot + TEXT(".") + Ext);
}

namespace
{
// The last save Readable decoded, for the load that follows it (TakeDecoded).
struct FDecodedSave
{
	FString Path;
	int64 Size = -1;
	FDateTime When;
	TWeakObjectPtr<UEISaveGame> Save;  // rooted while kept: static, so no strong pointer outliving the engine
};
FDecodedSave& LastDecodedSave()
{
	static FDecodedSave Kept;
	return Kept;
}

bool SameDecodedSaveFile(const FDecodedSave& Kept, const FString& Path)
{
	return Kept.Save.IsValid() && Kept.Path == Path && Kept.Size == IFileManager::Get().FileSize(*Path)
		&& Kept.When == IFileManager::Get().GetTimeStamp(*Path);
}

void ReleaseDecodedSave(FDecodedSave& Kept)
{
	if (UEISaveGame* Save = Kept.Save.Get()) Save->RemoveFromRoot();
	Kept = FDecodedSave();
}

void ForgetDecodedSave(const FString& Path)
{
	if (LastDecodedSave().Path == Path) ReleaseDecodedSave(LastDecodedSave());
}

UEISaveGame* DecodeKeptSave(const FString& Slot)
{
	const FString Path = SlotPath(Slot);
	FDecodedSave& Kept = LastDecodedSave();
	if (SameDecodedSaveFile(Kept, Path)) return Kept.Save.Get();
	ReleaseDecodedSave(Kept);
	UEISaveGame* Save = LoadWorld(Slot);
	if (Save)
	{
		Kept.Path = Path;
		Kept.Size = IFileManager::Get().FileSize(*Path);
		Kept.When = IFileManager::Get().GetTimeStamp(*Path);
		Kept.Save = Save;
		Save->AddToRoot();
	}
	return Save;
}
}

UEISaveGame* TakeDecoded(const FString& Slot)
{
	const FString Path = SlotPath(Slot);
	FDecodedSave& Kept = LastDecodedSave();
	if (SameDecodedSaveFile(Kept, Path))
	{
		UEISaveGame* Save = Kept.Save.Get();
		ReleaseDecodedSave(Kept);  // the caller's UPROPERTY holds it from here
		return Save;
	}
	ReleaseDecodedSave(Kept);
	return LoadWorld(Slot);
}

UEISaveGame* LoadWorld(const FString& Slot)
{
	{
		const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*SlotPath(Slot), FILEREAD_Silent));
		if (!Reader || Reader->TotalSize() < 4) return nullptr;
		int32 Tag = 0;
		*Reader << Tag;
		if (Reader->IsError() || Tag != 0x53415647) return nullptr;  // FSaveGameHeader's UE_SAVEGAME_FILE_TYPE_TAG
	}
	return Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(StorageSlot(Slot), 0));
}

bool WaitForPreviewWrites(double TimeoutSeconds)
{
	const double Until = FPlatformTime::Seconds() + TimeoutSeconds;
	while (PreviewJobs().load() > 0)
	{
		if (FPlatformTime::Seconds() > Until) return false;
		FPlatformProcess::Sleep(0.001f);
	}
	return true;
}

bool Readable(const FString& Slot, FString* Error, bool bKeyed)
{
	const UEISaveGame* Save = DecodeKeptSave(Slot);
	const bool bDecoded = Save && UEISaveGame::Readable(Save->Version) && !Save->Map.IsEmpty();
	// The script identity check StartPlay runs after OpenLevel, here before the live world is left (port audit
	// AUD-9e1bda1: two active rows with one tagged ID passed this check and closed the world for nothing).
	const TCHAR* Failure = !bDecoded ? TEXT("The save cannot be read.")
		: Save->CampaignId != CampaignId() ? TEXT("This save belongs to another campaign.")
		: !EIScriptIdentity::ValidateArchive(*Save) ? TEXT("This save contains inconsistent character data and could not be loaded.") : nullptr;
	if (Error)
	{
		*Error = !Failure ? FString() : bKeyed ? EIText::Keyed(Failure) : EIText::T(Failure);
	}
	return Failure == nullptr;
}

bool WriteSave(const FString& Slot, USaveGame* Save)
{
	// FGenericSaveGameSystem's <Saved>/SaveGames/<StorageSlot>.sav, written beside and moved over.
	TArray<uint8> Bytes;
	ForgetDecodedSave(SlotPath(Slot));
	if (Save && UGameplayStatics::SaveGameToMemory(Save, Bytes) && EIAtomicFile::Write(SlotPath(Slot), Bytes))
	{
		PendingPreviews.Remove(SlotPath(Slot));
		ForgetPreviewWrite(SlotPath(Slot, TEXT("shot.png")));
		return true;
	}
	return false;
}

namespace
{
TArray<FString> Slots()
{
	TArray<FString> Files, Out;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory(), TEXT("*.sav")), true, false);
	for (const FString& F : Files)
	{
		if (F.EndsWith(TEXT(".sav")) && !F.EndsWith(TEXT(".info.sav")))
		{
			Out.Add(FPaths::GetBaseFilename(F));
		}
	}
	return Out;
}
}  // namespace

FEISaveEntry Read(const FString& Slot)
{
	FEISaveEntry E;
	E.Slot = Slot;
	TArray<uint8> Bytes;
	const FString InfoPath = SlotPath(Slot, TEXT("info.sav"));
	const ei::saves::Info Info = !MarkedStale(InfoPath) && FFileHelper::LoadFileToArray(Bytes, *InfoPath, FILEREAD_Silent)
		? ei::saves::readInfo(ei::Bytes(Bytes.GetData(), Bytes.GetData() + Bytes.Num())) : ei::saves::Info();
	if (!Info.valid)
	{
		// Saves without info: what the file tells.
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*SlotPath(Slot));
		E.Time = Stamp == FDateTime::MinValue() ? 0 : Stamp.ToUnixTimestamp();
		E.bError = !IFileManager::Get().FileExists(*SlotPath(Slot));
		return E;
	}
	E.GameHours = Info.gtime;
	E.Allod = UTF8_TO_TCHAR(Info.allod.c_str());
	E.Zone = UTF8_TO_TCHAR(Info.zone.c_str());
	E.Time = int64(Info.time);
	E.Name = UTF8_TO_TCHAR(Info.name.c_str());
	return E;
}

TArray<FEISaveEntry> List()
{
	TArray<FEISaveEntry> Out;
	for (const FString& Slot : Slots())
	{
		Out.Add(Read(Slot));
	}
	Out.StableSort([](const FEISaveEntry& A, const FEISaveEntry& B) { return A.Time > B.Time; });
	return Out;
}

bool WriteInfo(const FString& Slot, float GameHours, const FString& Allod, const FString& Zone, const FString& Name)
{
	ei::saves::Info Info;
	Info.gtime = GameHours;
	Info.allod = TCHAR_TO_UTF8(*Allod.ToLower());
	Info.zone = TCHAR_TO_UTF8(*Zone.ToLower());
	Info.name = TCHAR_TO_UTF8(*Name.TrimStartAndEnd());
	Info.time = uint32(FDateTime::UtcNow().ToUnixTimestamp());
	const ei::Bytes B = ei::saves::writeInfo(Info);
	const FString Path = SlotPath(Slot, TEXT("info.sav"));
	if (!EIAtomicFile::Write(Path, TArrayView<const uint8>(B.data(), int32(B.size())))) return false;
	ClearStale(Path);
	return true;
}

namespace
{
std::atomic<int32>& SaveJobs()
{
	static std::atomic<int32> Jobs{0};
	return Jobs;
}
// The last write of the chain, game thread only. Released when no write is left (CL-325): a task kept until the
// static destructors at process exit went back to the task graph's block allocator after its shutdown, which freed
// a 64 KB block twice (packaged guests ended with a MallocBinned3 canary fatal after every co-op merge save).
FGraphEventRef& SaveChain()
{
	static FGraphEventRef Last;
	return Last;
}
}  // namespace

void WriteSaveLater(const FString& Slot, USaveGame* Save, float GameHours, const FString& Allod, const FString& Zone,
	const FString& Name, TFunction<void(bool)> Done)
{
	check(IsInGameThread());
	ForgetDecodedSave(SlotPath(Slot));
	if (!Save)
	{
		if (Done) Done(false);
		return;
	}
	// The worker encodes it too: a save is plain data (no object references), the caller hands it over and never
	// changes it again, and the root keeps it from the collector until the game thread releases it.
	Save->AddToRoot();
	PendingPreviews.Remove(SlotPath(Slot));
	ForgetPreviewWrite(SlotPath(Slot, TEXT("shot.png")));
	ei::saves::Info Info;
	Info.gtime = GameHours;
	Info.allod = TCHAR_TO_UTF8(*Allod.ToLower());
	Info.zone = TCHAR_TO_UTF8(*Zone.ToLower());
	Info.name = TCHAR_TO_UTF8(*Name.TrimStartAndEnd());
	Info.time = uint32(FDateTime::UtcNow().ToUnixTimestamp());
	const ei::Bytes InfoBytes = ei::saves::writeInfo(Info);
	// One chain: a later write never lands before an earlier one of the same slot.
	FGraphEventRef& Last = SaveChain();
	++SaveJobs();
	FGraphEventArray After;
	if (Last.IsValid() && !Last->IsComplete()) After.Add(Last);
	Last = FFunctionGraphTask::CreateAndDispatchWhenReady(
		[Save, World = SlotPath(Slot), InfoPath = SlotPath(Slot, TEXT("info.sav")),
			InfoBytes = TArray<uint8>(InfoBytes.data(), int32(InfoBytes.size())), Done = MoveTemp(Done)]() mutable
		{
			TArray<uint8> Bytes;
			const bool bWritten = UGameplayStatics::SaveGameToMemory(Save, Bytes) && EIAtomicFile::Write(World, Bytes)
				&& EIAtomicFile::Write(InfoPath, InfoBytes);
			if (bWritten) ClearStale(InfoPath);
			AsyncTask(ENamedThreads::GameThread, [Save, bWritten, Done = MoveTemp(Done)]
			{
				Save->RemoveFromRoot();
				if (--SaveJobs() == 0) SaveChain().SafeRelease();
				if (Done) Done(bWritten);
			});
		}, TStatId(), &After, ENamedThreads::AnyBackgroundThreadNormalTask);
}

bool WaitForSaveWrites(double TimeoutSeconds)
{
	const double Until = FPlatformTime::Seconds() + TimeoutSeconds;
	while (SaveJobs().load() > 0)
	{
		if (FPlatformTime::Seconds() > Until) return false;
		FPlatformProcess::Sleep(0.001f);
	}
	return true;
}

bool WriteShot(const FString& Slot, const FEIFrozenFrame& Frame)
{
	TArray64<uint8> Png;
	const FString Path = SlotPath(Slot, TEXT("shot.png"));
	if (!Frame.ShotPng(Png) || !EIAtomicFile::Write(Path, Png)) return false;
	ClearStale(Path);
	return true;
}

void WriteShotLater(const FString& Slot, const UWorld* World)
{
	UGameViewportClient* Client = GEngine ? GEngine->GameViewport : nullptr;
	if (Client && World && Client->GetWorld() == World)
	{
		// Nobody waits on it: the first frame the world is drawn in, within the zone warmup's bound (45 s).
		RequestFramePixels(Client, false, DeferredPreview(SlotPath(Slot), SlotPath(Slot, TEXT("shot.png"))), true, 60.0f);
	}
}

bool DropSidecar(const FString& Slot, const TCHAR* Ext)
{
	const FString Path = SlotPath(Slot, Ext);
	if (!IFileManager::Get().FileExists(*Path) || IFileManager::Get().Delete(*Path, false, true, true)) return true;
	// Kept in place (locked, read-only): marked, so the slot's new world does not show it.
	FFileHelper::SaveArrayToFile(TArrayView<const uint8>(), *StaleMark(Path));
	return false;
}

UTexture2D* LoadShot(const FString& Slot)
{
	const FString Path = SlotPath(Slot, TEXT("shot.png"));
	IFileManager& Files = IFileManager::Get();
	const bool bShown = Files.FileExists(*Path) && !MarkedStale(Path);  // a kept sidecar marked stale is skipped
	if (!bShown) return nullptr;
	// Load audit LDP: each selection move decoded the picture again (about 1.4 MB of PNG). The last few pictures are
	// kept (rooted) while their file keeps its size and write time; a rewrite or a stale mark is seen at once.
	struct FKeptShot
	{
		FString Path;
		FString Key;
		TWeakObjectPtr<UTexture2D> Texture;
	};
	static TArray<FKeptShot> Kept;
	const FString Key = FString::Printf(TEXT("%lld|%lld"), Files.FileSize(*Path), Files.GetTimeStamp(*Path).GetTicks());
	for (int32 I = Kept.Num() - 1; I >= 0; --I)
	{
		if (Kept[I].Path != Path) continue;
		if (Kept[I].Key == Key && Kept[I].Texture.IsValid())
		{
			const FKeptShot Hit = Kept[I];
			Kept.RemoveAt(I);
			Kept.Add(Hit);
			return Hit.Texture.Get();
		}
		if (UTexture2D* Old = Kept[I].Texture.Get()) Old->RemoveFromRoot();  // an older picture of this slot
		Kept.RemoveAt(I);
	}
	UTexture2D* Texture = FImageUtils::ImportFileAsTexture2D(Path);
	if (!Texture) return nullptr;
	Texture->AddToRoot();
	Kept.Add({Path, Key, Texture});
	while (Kept.Num() > 6)
	{
		if (UTexture2D* Old = Kept[0].Texture.Get()) Old->RemoveFromRoot();
		Kept.RemoveAt(0);
	}
	return Texture;
}

bool Rename(const FString& Slot, const FString& Name)
{
	TArray<uint8> Bytes;
	const FString Path = SlotPath(Slot, TEXT("info.sav"));
	std::string Clean;
	if (ei::saves::isProtected(TCHAR_TO_UTF8(*Slot)) || !IFileManager::Get().FileExists(*SlotPath(Slot))
		|| !ei::saves::renameName(TCHAR_TO_UTF8(*Name), Clean))
	{
		return false;
	}
	ei::saves::Info Info;
	if (!MarkedStale(Path) && FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent))
	{
		Info = ei::saves::readInfo(ei::Bytes(Bytes.GetData(), Bytes.GetData() + Bytes.Num()));
	}
	if (!Info.valid)
	{
		// save_info.gd rename: a loadable save whose info is missing, damaged or left from an older world file gets new
		// info from the row the list shows for it (the world file's time), as Read falls back (AUD-d158492: before, the
		// list offered F2 and the rename failed with a storage error).
		const FEISaveEntry Row = Read(Slot);
		Info = ei::saves::Info();
		Info.time = uint32(FMath::Max<int64>(Row.Time, 0));
		Info.name = Clean;
		Info.valid = true;
		const ei::Bytes Rebuilt = ei::saves::writeInfo(Info);
		if (!EIAtomicFile::Write(Path, TArrayView<const uint8>(Rebuilt.data(), int32(Rebuilt.size())))) return false;
		ClearStale(Path);
		return true;
	}
	Info.name = Clean;
	const ei::Bytes B = ei::saves::writeInfo(Info);
	const FString Temporary = SlotPath(Slot, TEXT("info.sav.rename"));
	if (!FFileHelper::SaveArrayToFile(TArrayView<const uint8>(B.data(), int32(B.size())), *Temporary))
	{
		return false;
	}
	if (!EIAtomicFile::Replace(Path, Temporary))
	{
		IFileManager::Get().Delete(*Temporary, false, true, true);
		return false;
	}
	return true;
}

UTexture2D* ZonePicture(const UObject* Context, const FString& Zone)
{
	static TMap<FString, TStrongObjectPtr<UTexture2D>> Pictures;
	UEIGameDataSubsystem* Data = Context ? UEIGameDataSubsystem::Get(Context) : nullptr;
	if (Zone.IsEmpty() || !Data || !Data->IsOpen() || !Data->Game().texts)
	{
		return nullptr;
	}
	const ei::GameData& Game = Data->Game();
	// Each zone's minimap name per game folder: a save without a picture read and parsed map.txt on each selection.
	static TMap<FString, FString> Minimaps;
	// The campaign too: the base game and Lost in Astral name different pictures alike (both "zone1map"), and a campaign
	// switch reloads the menu in this process (AUD-03e7d1f: before, the picture cache was keyed by the name alone).
	const FString GameKey = FString::Printf(TEXT("%s|%s|%d"), *CampaignId(), UTF8_TO_TCHAR(Game.root.c_str()), Game.codePage);
	const FString ZoneKey = GameKey + TEXT("|") + Zone.ToLower();
	const FString* KnownMinimap = Minimaps.Find(ZoneKey);
	const std::string Name = KnownMinimap ? std::string(TCHAR_TO_UTF8(**KnownMinimap))
		: ei::lower(ei::daylight::zoneById(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage), TCHAR_TO_UTF8(*Zone.ToLower())).minimap);
	if (!KnownMinimap) Minimaps.Add(ZoneKey, UTF8_TO_TCHAR(Name.c_str()));
	if (Name.empty())
	{
		return nullptr;
	}
	const FString Key = GameKey + TEXT("|") + UTF8_TO_TCHAR(Name.c_str());
	if (const TStrongObjectPtr<UTexture2D>* Hit = Pictures.Find(Key))
	{
		return Hit->Get();
	}
	ei::Image Image = Game.loadImage(Name);
	UTexture2D* T = nullptr;
	if (Image.valid())
	{
		// Row 0 is EI y 0 (the south edge): flipped so north is at the top.
		std::vector<uint8_t>& Px = Image.mips.front();
		const size_t Row = size_t(Image.width) * 4;
		for (int32 Y = 0; Y < Image.height / 2; ++Y)
		{
			std::swap_ranges(Px.begin() + Y * Row, Px.begin() + (Y + 1) * Row, Px.begin() + (Image.height - 1 - Y) * Row);
		}
		Image.mips.resize(1);
		T = EIUnreal::MakeTexture(Image, true, true);
	}
	Pictures.Add(Key, TStrongObjectPtr<UTexture2D>(T));
	return T;
}

bool DeleteSavedFiles(const FString& WorldFile)
{
	const FString Stem = FPaths::ChangeExtension(WorldFile, TEXT(""));
	IFileManager& Files = IFileManager::Get();
	const FString World = Stem + TEXT(".sav");
	Files.Delete(*World, false, true, true);
	if (Files.FileExists(*World))
	{
		return false;  // AUD-a7a7d6c: the save stays whole, its info and shot with it
	}
	ForgetDecodedSave(WorldFile);
	PendingPreviews.Remove(WorldFile);
	ForgetPreviewWrite(Stem + TEXT(".shot.png"));
	for (const TCHAR* Ext : {TEXT(".info.sav"), TEXT(".shot.png"), TEXT(".info.sav.stale"), TEXT(".shot.png.stale")})
	{
		Files.Delete(*(Stem + Ext), false, true, true);
	}
	return true;
}

bool Delete(const FString& Slot)
{
	return DeleteSavedFiles(SlotPath(Slot));
}

int32 DeleteSlots(const TArray<FString>& Slots, TArray<FString>& Failed)
{
	int32 Deleted = 0;
	for (const FString& Slot : Slots)
	{
		if (Delete(Slot)) ++Deleted;
		else Failed.Add(Slot);
	}
	return Deleted;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveChainReleased, "CursedLands.Development.Saves.WriteLaterChainReleased",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEISaveChainReleased::RunTest(const FString& Parameters)
{
	// CL-325: the deferred writer kept its last task until the process's static destructors, after the task graph
	// had shut down; a packaged guest's exit then freed a task block twice. Once its writes are done, it holds none.
	const FString Slot = TEXT("test-chain-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT { Delete(Slot); };
	int32 Finished = 0;
	bool bAllWritten = true;
	for (int32 I = 0; I < 2; ++I)
	{
		UEISaveGame* Save = NewObject<UEISaveGame>();
		Save->CampaignId = CampaignId();
		Save->Map = TEXT("zone1");
		WriteSaveLater(Slot, Save, 1.0f, TEXT("allod1"), TEXT("zone1"), TEXT("chain"), [&](bool bWritten) { ++Finished; bAllWritten &= bWritten; });
	}
	TestTrue(TEXT("the chain is held while its writes run"), SaveChain().IsValid() || Finished == 2);
	const double Until = FPlatformTime::Seconds() + 20.0;
	while (Finished < 2 && FPlatformTime::Seconds() < Until)
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FPlatformProcess::Sleep(0.002f);
	}
	TestEqual(TEXT("both writes finished"), Finished, 2);
	TestTrue(TEXT("both writes landed"), bAllWritten);
	TestFalse(TEXT("no task is kept once the writes are done"), SaveChain().IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISavePreviewKeepsIdentity, "CursedLands.Development.Saves.DeferredPreviewIdentity",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEISavePreviewKeepsIdentity::RunTest(const FString& Parameters)
{
	const FString InitialCampaign = CampaignId();
	const FString OtherCampaign = InitialCampaign == TEXT("lost_in_astral") ? TEXT("cursed_lands") : TEXT("lost_in_astral");
	const FString Slot = TEXT("test-preview-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT
	{
		SelectCampaign(OtherCampaign);
		Delete(Slot);
		SelectCampaign(InitialCampaign);
		Delete(Slot);
	};
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->CampaignId = InitialCampaign;
	Save->Map = TEXT("zone1");
	TestTrue(TEXT("saved world in the original profile"), WriteSave(Slot, Save));
	const FString SavePath = SlotPath(Slot), PreviewPath = SlotPath(Slot, TEXT("shot.png"));
	FFrameResult Original = DeferredPreview(SavePath, PreviewPath);

	SelectCampaign(OtherCampaign);
	const FString OtherPreview = SlotPath(Slot, TEXT("shot.png"));
	TestNotEqual(TEXT("the other profile resolves the slot separately"), OtherPreview, PreviewPath);
	const TArray<FColor> Pixels = { FColor::Red, FColor::Red, FColor::Red, FColor::Red };
	Original(2, 2, Pixels);
	TestTrue(TEXT("the picture write finishes"), WaitForPreviewWrites());
	TestTrue(TEXT("completion writes to the original profile"), IFileManager::Get().FileExists(*PreviewPath));
	TestFalse(TEXT("completion cannot create an orphan in the other profile"), IFileManager::Get().FileExists(*OtherPreview));
	SelectCampaign(InitialCampaign);
	DropSidecar(Slot, TEXT("shot.png"));

	FFrameResult Superseded = DeferredPreview(SavePath, PreviewPath);
	TestTrue(TEXT("a later write to the same slot"), WriteSave(Slot, Save));
	Superseded(2, 2, Pixels);
	TestTrue(TEXT("the picture write finishes"), WaitForPreviewWrites());
	TestFalse(TEXT("superseded capture cannot attach to the newer world file"), IFileManager::Get().FileExists(*PreviewPath));
	FFrameResult MissingFrame = DeferredPreview(SavePath, PreviewPath);
	MissingFrame(0, 0, {});
	TestTrue(TEXT("the picture write finishes"), WaitForPreviewWrites());
	TestFalse(TEXT("missing frame creates no preview"), IFileManager::Get().FileExists(*PreviewPath));
	FFrameResult Current = DeferredPreview(SavePath, PreviewPath);
	Current(2, 2, Pixels);
	TestTrue(TEXT("the picture write finishes"), WaitForPreviewWrites());
	TestTrue(TEXT("current capture writes the preview"), IFileManager::Get().FileExists(*PreviewPath));
	return true;
}
#endif

FString NewSlot()
{
	std::vector<std::string> Names;
	for (const FString& S : Slots())
	{
		Names.push_back(TCHAR_TO_UTF8(*S));
	}
	return UTF8_TO_TCHAR(ei::saves::newSlot(Names).c_str());
}

FString Latest()
{
	// The newer readable one (the autosave on a tie). The newer is decoded first and the older only when the newer
	// cannot load: each Readable decodes a whole save (load audit LDP).
	const FDateTime Quick = IFileManager::Get().GetTimeStamp(*SlotPath(TEXT("quick")));
	const FDateTime Auto = IFileManager::Get().GetTimeStamp(*SlotPath(TEXT("autosave")));
	const bool bAutoFirst = Auto >= Quick;
	for (const TCHAR* Slot : {bAutoFirst ? TEXT("autosave") : TEXT("quick"), bAutoFirst ? TEXT("quick") : TEXT("autosave")})
	{
		if (IFileManager::Get().GetTimeStamp(*SlotPath(Slot)) != FDateTime::MinValue() && Readable(Slot)) return Slot;
	}
	return FString();
}

FString DisplayName(const UObject* Context, const FEISaveEntry& E)
{
	if (!E.Name.IsEmpty())
	{
		return E.Name;
	}
	if (E.bError)
	{
		return EIText::T(TEXT("Error Save"));  // PAR-661bec6: the original's literal, translated
	}
	if (E.Slot == TEXT("quick"))
	{
		return SaveText(Context, TEXT("string save_quick"), EIText::T(TEXT("QUICK SAVE")));  // translated without game text
	}
	if (E.Slot == TEXT("autosave"))
	{
		return SaveText(Context, TEXT("string save_auto_enter"), EIText::T(TEXT("Autosave (when entering)")));
	}
	const FString Z = E.Zone.IsEmpty() ? FString() : SaveText(Context, TEXT("zone ") + E.Zone, FString());
	return Z.IsEmpty() ? SaveText(Context, TEXT("string save_camp"), TEXT("Camp")) : Z;
}

FString DateText(const FEISaveEntry& E)
{
	if (E.Time <= 0)
	{
		return FString();
	}
	// CTime::Format in local time.
	const FTimespan Bias = FDateTime::Now() - FDateTime::UtcNow();
	const FDateTime L = FDateTime::FromUnixTimestamp(E.Time) + FTimespan::FromMinutes(FMath::RoundToDouble(Bias.GetTotalMinutes()));
	return UTF8_TO_TCHAR(ei::saves::dateText(L.GetDay(), L.GetMonth(), L.GetHour(), L.GetMinute()).c_str());
}

FString AllodText(const UObject* Context, const FEISaveEntry& E)
{
	const FString A = E.Allod.IsEmpty() ? FString() : SaveText(Context, TEXT("allod ") + E.Allod, FString());
	return A.IsEmpty() ? EIText::T(TEXT("Unknown")) : A;
}

FString ZoneText(const UObject* Context, const FEISaveEntry& E)
{
	const FString Z = E.Zone.IsEmpty() ? FString() : SaveText(Context, TEXT("zone ") + E.Zone, FString());
	return Z.IsEmpty() ? E.Zone : Z;
}

FString DayText(const UObject* Context, const FEISaveEntry& E)
{
	const FString Day = SaveText(Context, TEXT("string save_day"), TEXT("Day"));
	return UTF8_TO_TCHAR(ei::saves::dayText(E.GameHours, TCHAR_TO_UTF8(*Day)).c_str());
}

bool DiskRoom(uint64 Free, TFunctionRef<int64()> Needed)
{
	if (Free >= 1000000ull + RoomyBytes)
	{
		return true;  // room no save comes near: no estimate
	}
	return Free >= uint64(1000000 + FMath::Max<int64>(Needed(), 0));
}

bool DiskOk(TFunctionRef<int64()> Needed)
{
	uint64 Total = 0, Free = 0;
	IFileManager::Get().MakeDirectory(*Directory(), true);
	if (!FPlatformMisc::GetDiskTotalAndFreeSpace(Directory(), Total, Free) || Free == 0)
	{
		return true;
	}
	return DiskRoom(Free, Needed);
}
}  // namespace EISaves

// --- the Load / Save screen --------------------------------------------------

void SEISaveLoad::Construct(const FArguments&)
{
	SetVisibility(EVisibility::Collapsed);
}

void SEISaveLoad::Setup(UWorld* InWorld, UTexture2D* Saveload, UTexture2D* Scrollbar, TSharedPtr<SEIMessageBox> InBox)
{
	World = InWorld;
	Box = InBox;
	bSaveload = Saveload != nullptr;
	bScroll = Scrollbar != nullptr;
	SaveloadBrush.SetResourceObject(Saveload);
	ScrollBrush.SetResourceObject(Scrollbar);
}

void SEISaveLoad::Sound(const TCHAR* Path) const
{
	if (UWorld* W = World.Get())
	{
		UEIAudioSubsystem::Ui(W, FString(TEXT("buttons\\")) + Path + TEXT(".wav"));
	}
}

void SEISaveLoad::Refresh(const FEISaveEntry* Fresh)
{
	FEISaveEntry Kept;
	const bool bKeep = !Fresh && bSaveMode && !Saves.IsEmpty() && Saves[0].bFresh;
	if (bKeep)
	{
		Kept = Saves[0];
	}
	Saves = EISaves::List();
	if (bSaveMode && (Fresh || bKeep))
	{
		Saves.Insert(Fresh ? *Fresh : Kept, 0);
	}
}

void SEISaveLoad::Open(bool bSave, TSharedPtr<FEIFrozenFrame> InFrame, bool bSlide, const FEISaveEntry* Fresh)
{
	bSaveMode = bSave && Fresh;
	Frame = InFrame;
	GreyBrush.SetResourceObject(Frame.IsValid() ? Frame->Grey.Get() : nullptr);
	Sel = -1;
	Selection = ei::saves::Selection();
	bRenaming = false;
	bEdited = false;
	Saves.Reset();
	Refresh(Fresh);
	Top = 0;
	Slide = bSlide ? 0.0f : 1.0f;
	bHideText = bSlide;
	bDrag = false;
	Hold = 0;
	Acc = 0.0f;
	bUp = true;
	++Opens;
	SetVisibility(EVisibility::Visible);
	// Load selects the newest save (none: -1), Save the new entry.
	Select(Saves.IsEmpty() ? -1 : 0);
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
	}
}

void SEISaveLoad::Close(bool bLoading)
{
	if (!bUp)
	{
		return;
	}
	bUp = false;
	bDrag = false;
	Hold = 0;
	Acc = 0.0f;
	SetVisibility(EVisibility::Collapsed);
	if (UWorld* W = World.Get())
	{
		if (AEIPortraits* P = AEIPortraits::Find(W))
		{
			P->ReleaseBoard(TEXT("saveload"));
		}
	}
	BoardMaterial.Reset();
	if (OnClosed)
	{
		OnClosed(bLoading);
	}
}

void SEISaveLoad::Select(int32 Index, bool bExtend, bool bToggle)
{
	if (bRenaming)
	{
		CancelRename();  // a changed selection discards the edit
	}
	const int32 Previous = Sel;
	ei::saves::select(Selection, Index, Saves.Num(), bExtend, bToggle);
	Sel = Selection.sel;
	if (Sel >= 0)
	{
		if (Sel >= Top + ei::saves::Rows)
		{
			Top = Sel - ei::saves::Rows + 1;
		}
		if (Sel < Top)
		{
			Top = Sel;
		}
		// save_info.gd lists a save only when its world decodes for this campaign (AUD-b485fd3: before, a damaged or
		// foreign world with valid info showed its preview and an active Load that the load's own check refused). In
		// the Load screen such a row is an error save: no preview, no Load; it can still be deleted.
		if (!bSaveMode && !Saves[Sel].bError && !Saves[Sel].bFresh && !EISaves::Readable(Saves[Sel].Slot))
		{
			Saves[Sel].bError = true;
			++UnreadableRows;
		}
		if (Previous != Sel || !Single())
		{
			bEdited = false;
			Edit = EISaves::DisplayName(World.Get(), Saves[Sel]);
			Caret = Edit.Len();
		}
	}
	// The preview: the new entry's frame, else the save's shot.
	UTexture2D* Shot = nullptr;
	if (Sel >= 0 && !Saves[Sel].bError)
	{
		Shot = Saves[Sel].bFresh ? (Frame.IsValid() ? Frame->Shot.Get() : nullptr) : EISaves::LoadShot(Saves[Sel].Slot);
		if (!Shot && !Saves[Sel].bFresh)
		{
			Shot = EISaves::ZonePicture(World.Get(), Saves[Sel].Zone);  // remake: the zone's minimap picture
			ZonePictures += Shot ? 1 : 0;
		}
	}
	ShotTexture.Reset(Shot);
	ShotBrush.SetResourceObject(Shot);
}

bool SEISaveLoad::Editable() const
{
	return (bSaveMode || bRenaming) && Single() && !ei::saves::isProtected(TCHAR_TO_UTF8(*Saves[Sel].Slot));
}

void SEISaveLoad::BeginRename()
{
	// F2 (either mode): an existing manual save, alone.
	if (!Single() || Saves[Sel].bError || Saves[Sel].bFresh || ei::saves::isProtected(TCHAR_TO_UTF8(*Saves[Sel].Slot)))
	{
		return;
	}
	bRenaming = true;
	bEdited = false;
	Edit = EISaves::DisplayName(World.Get(), Saves[Sel]);
	Caret = Edit.Len();
}

void SEISaveLoad::CancelRename()
{
	bRenaming = false;
	bEdited = false;
	if (Single())
	{
		Edit = EISaves::DisplayName(World.Get(), Saves[Sel]);
		Caret = Edit.Len();
	}
}

void SEISaveLoad::CommitRename()
{
	if (!bRenaming || !Single())
	{
		return;
	}
	if (bEdited)
	{
		if (!EISaves::Rename(Saves[Sel].Slot, Edit))
		{
			++RenameFailures;
			if (Box.IsValid())
			{
				++Boxes;
				Box->Ask(EIText::T(TEXT("Save name")), EIText::T(TEXT("Could not rename the save. Check free storage and file permissions.")), true, [](bool) {});
			}
			return;
		}
		Saves[Sel].Name = Edit.TrimStartAndEnd();
		++Renames;
	}
	CancelRename();
}

void SEISaveLoad::FirstEdit()
{
	// The first edit of a row clears its name (a typed key; the caret keys take it).
	if (!bEdited)
	{
		bEdited = true;
		Edit.Reset();
		Caret = 0;
	}
}

void SEISaveLoad::Accept()
{
	if (bRenaming)
	{
		CommitRename();  // Enter applies the new name
		return;
	}
	if (!Single())
	{
		return;
	}
	if (!bSaveMode)
	{
		LoadSelected();
		return;
	}
	Sound(TEXT("messbox\\ok"));
	if (Sel == 0)
	{
		SaveSelected();
		return;
	}
	if (Box.IsValid())
	{
		++Boxes;
		TWeakPtr<SEISaveLoad> Self = StaticCastSharedRef<SEISaveLoad>(AsShared());
		Box->Ask(SaveText(World.Get(), TEXT("string overwrite"), TEXT("Overwrite")), SaveText(World.Get(), TEXT("string overwrite_msg"), FString()), false,
			[Self](bool bYes)
			{
				if (const TSharedPtr<SEISaveLoad> S = Self.Pin())
				{
					if (bYes)
					{
						S->SaveSelected();
					}
					else if (FSlateApplication::IsInitialized())
					{
						FSlateApplication::Get().SetKeyboardFocus(S, EFocusCause::SetDirectly);
					}
				}
			});
	}
}

void SEISaveLoad::LoadSelected()
{
	if (!Single() || Saves[Sel].bError)
	{
		return;
	}
	Sound(TEXT("messbox\\ok"));
	const FString Slot = Saves[Sel].Slot;
	if (OnLoad && OnLoad(Slot))
	{
		++Loads;
		Close(true);
	}
}

void SEISaveLoad::SaveSelected()
{
	if (!Single())
	{
		return;
	}
	if (!EISaves::DiskOk([this]() -> int64 { return BytesNeeded ? BytesNeeded() : 0; }))
	{
		// ("no_disc_space", "no_disc_space_msg", check only): the check closes the screen.
		if (Box.IsValid())
		{
			++Boxes;
			TWeakPtr<SEISaveLoad> Self = StaticCastSharedRef<SEISaveLoad>(AsShared());
			Box->Ask(SaveText(World.Get(), TEXT("string no_disc_space"), FString()), SaveText(World.Get(), TEXT("string no_disc_space_msg"), FString()), true,
				[Self](bool bYes)
				{
					if (const TSharedPtr<SEISaveLoad> S = Self.Pin(); S && bYes)
					{
						S->Close();
					}
				});
		}
		return;
	}
	const FEISaveEntry E = Saves[Sel];
	// The edited text, else the row's name (the new entry: empty, its default name).
	const FString Name = bEdited ? Edit : (E.bFresh ? FString() : EISaves::DisplayName(World.Get(), E));
	if (!OnSave || !OnSave(E.Slot, ei::saves::isProtected(TCHAR_TO_UTF8(*E.Slot)) ? FString() : Name, Frame.Get()))
	{
		if (Box.IsValid())
		{
			++Boxes;
			const TWeakPtr<SEISaveLoad> Self = StaticCastSharedRef<SEISaveLoad>(AsShared());
			Box->Ask(EIText::T(TEXT("Save")), EIText::T(TEXT("Could not save the game.")), true, [Self](bool)
			{
				if (const TSharedPtr<SEISaveLoad> Panel = Self.Pin(); Panel && Panel->IsUp() && FSlateApplication::IsInitialized())
				{
					FSlateApplication::Get().SetKeyboardFocus(Panel, EFocusCause::SetDirectly);
				}
			});
		}
		return;
	}
	++SavesMade;
	Close();
}

void SEISaveLoad::DeleteSelected()
{
	// _delete: every selected save (not the Save mode's new entry).
	TArray<FString> Slots;
	for (const int32 I : Selection.marked)
	{
		if (Saves.IsValidIndex(I) && !Saves[I].bFresh)
		{
			Slots.Add(Saves[I].Slot);
		}
	}
	if (Slots.IsEmpty())
	{
		return;
	}
	Sound(TEXT("save\\delete"));
	if (!Box.IsValid())
	{
		return;
	}
	++Boxes;
	TWeakPtr<SEISaveLoad> Self = StaticCastSharedRef<SEISaveLoad>(AsShared());
	const FString Message = Slots.Num() > 1 ? EIText::T(TEXT("Delete %d selected saves?")).Replace(TEXT("%d"), *FString::FromInt(Slots.Num()))
		: SaveText(World.Get(), TEXT("string delete_msg"), FString());
	LastDeleteMessage = Message;
	Box->Ask(SaveText(World.Get(), TEXT("string delete"), TEXT("Delete")), Message, false,
		[Self, Slots](bool bYes)
		{
			const TSharedPtr<SEISaveLoad> S = Self.Pin();
			if (!S)
			{
				return;
			}
			TArray<FString> Failed;
			if (bYes)
			{
				// AUD-a7a7d6c: only the deleted count; a save left (locked or protected) is named to the player.
				S->Deletes += EISaves::DeleteSlots(Slots, Failed);
				S->DeleteFailures += Failed.Num();
				S->Refresh(nullptr);
				S->Top = FMath::Min(S->Top, ei::saves::maxTop(S->Saves.Num()));
				const int32 Keep = S->Sel;
				S->Sel = -1;
				S->Select(Keep);
				if (!Failed.IsEmpty() && S->Box.IsValid())
				{
					TArray<FString> Names;
					for (const FString& Slot : Failed)
					{
						const FEISaveEntry* Row = S->Saves.FindByPredicate([&Slot](const FEISaveEntry& R) { return R.Slot == Slot; });
						Names.Add(Row && !Row->Name.IsEmpty() ? Row->Name : FPaths::GetCleanFilename(Slot));
					}
					S->LastDeleteMessage = EIText::T(TEXT("Could not delete: %s. Check that the files are not open or protected."))
						.Replace(TEXT("%s"), *FString::Join(Names, TEXT(", ")));
					++S->Boxes;
					S->Box->Ask(SaveText(S->World.Get(), TEXT("string delete"), TEXT("Delete")), S->LastDeleteMessage, true, [](bool) {});
				}
			}
			if (FSlateApplication::IsInitialized())
			{
				FSlateApplication::Get().SetKeyboardFocus(S, EFocusCause::SetDirectly);
			}
		});
}

void SEISaveLoad::Cancel()
{
	if (bRenaming)
	{
		CancelRename();  // Esc drops the new name
		return;
	}
	Sound(TEXT("messbox\\cancel"));
	Close();
}

void SEISaveLoad::TypeChar(TCHAR C)
{
	if ((!bSaveMode && !bRenaming) || C < 32 || !Editable())
	{
		return;
	}
	FirstEdit();
	if (Edit.Len() < ei::saves::NameMax)
	{
		const FString T = Edit.Left(Caret) + FString::Chr(C) + Edit.Mid(Caret);
		// Under 178 points in font 1 (measured at the 800 x 600 size).
		if (SaveTextW(T, ei::camp::fontPx(1, 1.0f)) < ei::saves::NameW)
		{
			Edit = T;
			++Caret;
		}
	}
}

void SEISaveLoad::EditKey(const FKey& Key)
{
	if (!Editable())
	{
		return;
	}
	if (Key == EKeys::BackSpace || Key == EKeys::Delete)
	{
		FirstEdit();
		if (Key == EKeys::BackSpace && Caret > 0)
		{
			Edit.RemoveAt(Caret - 1);
			--Caret;
		}
		else if (Key == EKeys::Delete && Caret < Edit.Len())
		{
			Edit.RemoveAt(Caret);
		}
		return;
	}
	if (!bEdited)
	{
		bEdited = true;  // the caret keys take the row's name
		Edit = EISaves::DisplayName(World.Get(), Saves[Sel]);
		Caret = Edit.Len();
	}
	if (Key == EKeys::Left)
	{
		Caret = FMath::Max(0, Caret - 1);
	}
	else if (Key == EKeys::Right)
	{
		Caret = FMath::Min(Edit.Len(), Caret + 1);
	}
	else if (Key == EKeys::Home)
	{
		Caret = 0;
	}
	else if (Key == EKeys::End)
	{
		Caret = Edit.Len();
	}
}

FVector2f SEISaveLoad::RowCentre(int32 Row)
{
	const ei::hud::Rect R = ei::saves::rowRect(Row);
	return FVector2f(R.x + R.w * 0.5f, R.y + R.h * 0.5f);
}

void SEISaveLoad::ClickAt(const FVector2f& P, bool bDouble, bool bShift, bool bCtrl)
{
	const ei::saves::HitAt H = ei::saves::hit(P.X, P.Y, Top, Saves.Num());
	switch (H.what)
	{
	case ei::saves::Hit::Ok:
		Accept();
		break;
	case ei::saves::Hit::Cancel:
		Cancel();
		break;
	case ei::saves::Hit::Delete:
		DeleteSelected();
		break;
	case ei::saves::Hit::Row:
		if (!bDouble)
		{
			Sound(TEXT("save\\select"));
		}
		Select(H.row, bShift, bCtrl);
		if (bDouble && !bShift && !bCtrl)
		{
			Accept();
		}
		break;
	case ei::saves::Hit::Thumb:
		bDrag = true;
		Grab = P.Y - ei::saves::thumbY(Top, Saves.Num());
		break;
	case ei::saves::Hit::Up:
	case ei::saves::Hit::Down:
		Hold = H.what == ei::saves::Hit::Up ? -1 : 1;
		Acc = 0.0f;
		break;
	default:
		break;
	}
}

FVector2f SEISaveLoad::ToPoints(const FGeometry& G, const FVector2f& Local) const
{
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const FVector2f P = Local * G.Scale;
	return FVector2f(F.toX(P.X), F.toY(P.Y));
}

void SEISaveLoad::Tick(const FGeometry& G, const double CurrentTime, const float DeltaTime)
{
	SLeafWidget::Tick(G, CurrentTime, DeltaTime);
	if (!bUp)
	{
		return;
	}
	// The frozen frame arrives a frame after the opening.
	if (Frame.IsValid() && GreyBrush.GetResourceObject() != Frame->Grey.Get())
	{
		GreyBrush.SetResourceObject(Frame->Grey.Get());
	}
	if (Sel >= 0 && Saves[Sel].bFresh && !ShotTexture.IsValid() && Frame.IsValid() && Frame->Shot.IsValid())
	{
		ShotTexture.Reset(Frame->Shot.Get());
		ShotBrush.SetResourceObject(Frame->Shot.Get());
	}
	// The slide (real time); the texts appear when it ends.
	if (Slide < 1.0f)
	{
		Slide = FMath::Min(1.0f, Slide + DeltaTime / 0.5f);
		bHideText = Slide < 1.0f;
	}
	// A held arrow: dt x 16 rows a second; whole rows move the view.
	if (Hold != 0)
	{
		Acc += DeltaTime * 16.0f * float(Hold);
	}
	int32 N = 0;
	while (Acc >= 1.0f)
	{
		Acc -= 1.0f;
		++N;
	}
	while (Acc <= -1.0f)
	{
		Acc += 1.0f;
		--N;
	}
	if (N != 0)
	{
		Top = FMath::Clamp(Top + N, 0, ei::saves::maxTop(Saves.Num()));
	}
	// The escMenu signpost's board below the panels.
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	UWorld* W = World.Get();
	AEIPortraits* Stage = W ? AEIPortraits::Get(W) : nullptr;
	UMaterialInstanceDynamic* M = nullptr;
	if (Stage && F.k > 0.0f)
	{
		const int32 Mode = bSaveMode ? 1 : 0;
		M = Stage->Board(TEXT("saveload"), TEXT("unmoco1"), TEXT("escmenu00"), TEXT("escmenu00labels"),
			{SaveBoardParts[Mode][0], SaveBoardParts[Mode][1]}, PI * 0.5f,
			FVector(400.0, ei::saves::boardRestY(bSaveMode) + ei::saves::boardDrop(Slide, bSaveMode), 4.8), F.k);
	}
	BoardMaterial.Reset(M);
	BoardBrush.SetResourceObject(M);
}

int32 SEISaveLoad::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle&, bool) const
{
	if (!bUp)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FVector2f Size = G.GetLocalSize() * Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const float K = F.k;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	auto Px = [&](float X, float Y, float W, float H)
	{
		return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale));
	};
	auto At = [&](float X, float Y, float W, float H) { return Px(F.x(X), F.y(Y), W * K, H * K); };
	// The frozen, greyed frame over the whole window.
	if (GreyBrush.GetResourceObject())
	{
		FSlateDrawElement::MakeBox(Out, Layer, Px(0.0f, 0.0f, Size.X, Size.Y), &GreyBrush);
	}
	else
	{
		FSlateDrawElement::MakeBox(Out, Layer, Px(0.0f, 0.0f, Size.X, Size.Y), White, ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.6f));
	}
	if (Box.IsValid() && Box->IsUp())
	{
		return Layer + 1;  // the frozen frame and the box only
	}
	// The board, behind the panels.
	if (BoardBrush.GetResourceObject())
	{
		FSlateDrawElement::MakeBox(Out, Layer + 1, At(0.0f, 0.0f, 800.0f, 600.0f), &BoardBrush, AEIPortraits::SlateEffect);
	}
	auto Quad = [&](const FSlateBrush& Brush, float X0, float Y0, float X1, float Y1, float U0, float V0, float U1, float V1, int32 Lr, const FColor& Tint)
	{
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
		const float Xs[4] = {X0, X1, X1, X0}, Ys[4] = {Y0, Y0, Y1, Y1}, Us[4] = {U0, U1, U1, U0}, Vs[4] = {V0, V0, V1, V1};
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(Xs[I]), Abs.Y + F.y(Ys[I])),
				FVector2f(Us[I] / 256.0f, 1.0f - Vs[I] / 256.0f), Tint));
		}
		const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(Out, Lr, Handle, Verts, Indices, nullptr, 0, 0);
	};
	// Interface800.panel: the dark panel and its 5-point saveload frame.
	auto Panel = [&](const ei::hud::Rect& R)
	{
		FSlateDrawElement::MakeBox(Out, Layer + 2, At(R.x, R.y, R.w, R.h), White, ESlateDrawEffect::None, SavePanel);
		if (!bSaveload)
		{
			return;
		}
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(SaveloadBrush);
		for (const ei::talk::Quad& Q : ei::talk::frameQuads({R.x - 5.0f, R.y - 5.0f, R.w + 10.0f, R.h + 10.0f}))
		{
			TArray<FSlateVertex> Verts;
			for (int32 I = 0; I < 4; ++I)
			{
				Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(Q.x[I]), Abs.Y + F.y(Q.y[I])),
					FVector2f(Q.u[I] / 256.0f, 1.0f - Q.v[I] / 256.0f), FColor::White));
			}
			const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
			FSlateDrawElement::MakeCustomVerts(Out, Layer + 3, Handle, Verts, Indices, nullptr, 0, 0);
		}
	};
	Panel(ei::saves::ListPanel);
	Panel(ei::saves::PreviewPanel);
	Panel(ei::saves::InfoPanel);
	const int32 FontPx = ei::camp::fontPx(1, K);
	const FSlateFontInfo Font = EIUIFont::Info(FontPx);
	const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(K));
	// Interface800.text: one line from the rect's top with its 1 px shadow.
	auto Text = [&](const FString& S, float X, float Y, float W, int32 Align, bool bClip, int32 Lr)
	{
		if (S.IsEmpty() || bHideText)
		{
			return;
		}
		FString T = S;
		const float Wpx = W * K;
		if (Align == 0 && SaveTextW(T, FontPx) > Wpx)
		{
			if (bClip)
			{
				while (!T.IsEmpty() && SaveTextW(T, FontPx) > Wpx)
				{
					T.LeftChopInline(1);
				}
			}
			else
			{
				while (T.Len() > 1 && SaveTextW(T + TEXT("..."), FontPx) > Wpx)
				{
					T.LeftChopInline(1);
				}
				T += TEXT("...");
			}
		}
		const float Tw = SaveTextW(T, FontPx);
		const float X0 = Align == 2 ? F.x(X + W) - Tw : F.x(X);
		const float LineH = EIUIFont::LineHeight(FontPx) * 2.0f;
		FSlateDrawElement::MakeText(Out, Lr, Px(X0 + Shadow, F.y(Y) + Shadow, Tw + 8.0f, LineH), T, Font, ESlateDrawEffect::None, EIUIFont::ShadowColor);
		FSlateDrawElement::MakeText(Out, Lr + 1, Px(X0, F.y(Y), Tw + 8.0f, LineH), T, Font, ESlateDrawEffect::None, EIUIFont::TextColor);
	};
	// The selection bar and the rows.
	for (const int32 I : Selection.marked)
	{
		if (I >= Top && I < Top + ei::saves::Rows)
		{
			const ei::hud::Rect R = ei::saves::rowRect(I - Top);
			FSlateDrawElement::MakeBox(Out, Layer + 4, At(R.x, R.y, R.w, R.h), White, ESlateDrawEffect::None, SaveBar);
		}
	}
	for (int32 Row = 0; Row < ei::saves::Rows && Top + Row < Saves.Num(); ++Row)
	{
		const int32 I = Top + Row;
		const FEISaveEntry& E = Saves[I];
		const float Y = 111.0f + 24.0f * float(Row);
		const FString Name = I == Sel && (bSaveMode || bRenaming) && bEdited ? Edit : EISaves::DisplayName(World.Get(), E);
		Text(Name, ei::saves::NameX, Y, ei::saves::NameW, 0, true, Layer + 5);
		if (I == Sel && Editable() && !bHideText)
		{
			// The caret after the first Caret characters, while that is narrower than the column.
			const FString Shown = bEdited ? Edit : Name;
			const float Wc = SaveTextW(Shown.Left(FMath::Clamp(Caret, 0, Shown.Len())), FontPx) / K;
			if (Wc < ei::saves::NameW)
			{
				FSlateDrawElement::MakeBox(Out, Layer + 7, At(ei::saves::NameX + Wc, Y, FMath::Max(1.0f / K, 0.01f), 18.0f), White, ESlateDrawEffect::None, SaveCaret);
			}
		}
		if (!E.bFresh)
		{
			Text(EISaves::DateText(E), 290.0f, Y, 75.0f, 2, false, Layer + 5);
		}
	}
	// The scroll bar (hidden while nothing scrolls).
	const int32 MaxTop = ei::saves::maxTop(Saves.Num());
	if (MaxTop > 0 && bScroll)
	{
		ei::hud::ScrollBar B;
		B.rect = ei::saves::BarRect;
		B.maxPos = float(MaxTop);
		B.pos = float(Top);
		auto Tile = [&](const ei::hud::Rect& R, float U, float V, float UW, float VH, bool bFlip)
		{
			const float V0 = bFlip ? V + VH : V, V1 = bFlip ? V : V + VH;
			Quad(ScrollBrush, R.x, R.y, R.x + R.w, R.y + R.h, U, V0, U + UW, V1, Layer + 4, FColor::White);
		};
		Tile(B.trackRect(), 8, 4, 24, 248, false);
		Tile(B.upRect(), 40, 128, 40, 48, true);
		Tile(B.downRect(), 40, 128, 40, 48, false);
		const float Ty = ei::saves::thumbY(Top, Saves.Num());
		Tile({B.rect.x + B.rect.w - 10.0f, Ty - 14.0f, 10.0f, 28.0f}, 40, 8, 40, 112, false);
	}
	// The preview and the info (one save selected; several: their count).
	if (ShotBrush.GetResourceObject() && Single())
	{
		const ei::hud::Rect& P = ei::saves::Preview;
		FSlateDrawElement::MakeBox(Out, Layer + 4, At(P.x, P.y, P.w, P.h), &ShotBrush);
	}
	if (Single() && !Saves[Sel].bError)
	{
		const FEISaveEntry& E = Saves[Sel];
		if (!E.Zone.IsEmpty())
		{
			Text(EISaves::AllodText(World.Get(), E), 440.0f, 360.0f, 250.0f, 0, false, Layer + 5);
			Text(EISaves::ZoneText(World.Get(), E), 440.0f, 384.0f, 250.0f, 0, false, Layer + 5);
			Text(EISaves::DayText(World.Get(), E), 440.0f, 408.0f, 250.0f, 0, false, Layer + 5);
		}
		Text(E.Slot, 440.0f, 460.0f, 240.0f, 2, false, Layer + 5);
	}
	if (Selection.marked.size() > 1)
	{
		Text(EIText::T(TEXT("%d saves selected")).Replace(TEXT("%d"), *FString::FromInt(int32(Selection.marked.size()))), 430.0f, 360.0f, 250.0f, 0, false, Layer + 5);
	}
	// The check (dimmed without a selection), Delete and the cross.
	if (bSaveload)
	{
		auto Sprite = [&](const ei::hud::Rect& R, const float* Uv, const FColor& Tint)
		{
			Quad(SaveloadBrush, R.x, R.y, R.x + R.w, R.y + R.h, Uv[0], Uv[1], Uv[2], Uv[3], Layer + 6, Tint);
		};
		Sprite(ei::saves::OkRect, ei::saves::OkUv, Single() ? FColor::White : FColor(102, 102, 102));
		Sprite(ei::saves::DeleteRect, ei::saves::DeleteUv, FColor::White);
		Sprite(ei::saves::CancelRect, ei::saves::CancelUv, FColor::White);
	}
	// The buttons' tips (tip 60100 / 60101 / 60102 / 60103) under the pointer.
	const FVector2f P = Pointer;
	const ei::saves::HitAt H = ei::saves::hit(P.X, P.Y, Top, Saves.Num());
	const TCHAR* TipKey = H.what == ei::saves::Hit::Ok ? (bSaveMode ? TEXT("tip 60100") : TEXT("tip 60101"))
		: H.what == ei::saves::Hit::Delete ? TEXT("tip 60102") : H.what == ei::saves::Hit::Cancel ? TEXT("tip 60103") : nullptr;
	UEIGameDataSubsystem* TipData = SaveData(World.Get());
	FString TipText = TipKey && TipData ? TipData->TipText(TipKey) : FString();
	if (H.what == ei::saves::Hit::Row)
	{
		// _get_tooltip "row" (remake).
		TipText = EIText::T(TEXT("Ctrl-click to select individual saves; Shift-click to select a range.")) + TEXT("\n")
			+ EIText::T(TEXT("F2: rename the selected save. Enter: apply. Esc: cancel."));
	}
	EITip::Update(Tip, FVector2f(F.x(P.X), F.y(P.Y)), !bHideText ? TipText : FString());
	return EITip::Paint(Out, Layer + 8, Px, Size, Tip);
}

FReply SEISaveLoad::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	EITip::Press(Tip);
	if (E.GetEffectingButton() == EKeys::LeftMouseButton && !(Box.IsValid() && Box->IsUp()))
	{
		ClickAt(ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition())), false, E.IsShiftDown(), E.IsControlDown() || E.IsCommandDown());
	}
	return FReply::Handled();
}

FReply SEISaveLoad::OnMouseButtonDoubleClick(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	if (E.GetEffectingButton() == EKeys::LeftMouseButton && !(Box.IsValid() && Box->IsUp()))
	{
		const FVector2f P = ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition()));
		if (ei::saves::hit(P.X, P.Y, Top, Saves.Num()).what == ei::saves::Hit::Row)
		{
			ClickAt(P, true, E.IsShiftDown(), E.IsControlDown() || E.IsCommandDown());
		}
	}
	return FReply::Handled();
}

FReply SEISaveLoad::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
	bDrag = false;
	Hold = 0;
	Acc = 0.0f;
	return bUp ? FReply::Handled() : FReply::Unhandled();
}

FReply SEISaveLoad::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	if (bPinned && E.GetCursorDelta().IsNearlyZero())
	{
		return FReply::Handled();
	}
	bPinned = false;
	Pointer = ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition()));
	if (bDrag)
	{
		Top = ei::saves::dragTop(Pointer.Y, Grab, Saves.Num());
	}
	return FReply::Handled();
}

FReply SEISaveLoad::OnMouseWheel(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	// acc -= delta x speed / 120 over the list area (108, 108)-(374, 492).
	const FVector2f P = ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition()));
	const ei::hud::Rect List{ei::saves::BarRect.x, ei::saves::BarRect.y, ei::saves::BarRect.w - 10.0f, ei::saves::BarRect.h};
	if (List.contains(P.X, P.Y))
	{
		Acc -= E.GetWheelDelta();
	}
	return FReply::Handled();
}

FReply SEISaveLoad::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	const FKey Key = E.GetKey();
	if (Key == EKeys::Escape)
	{
		Cancel();
	}
	else if (Key == EKeys::Enter)
	{
		Accept();
	}
	else if (Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::PageUp || Key == EKeys::PageDown)
	{
		Sound(TEXT("save\\select"));
		const int32 D = Key == EKeys::Up ? -1 : Key == EKeys::Down ? 1 : Key == EKeys::PageUp ? -ei::saves::Rows : ei::saves::Rows;
		Select(Sel + D, E.IsShiftDown());
	}
	else if (Key == EKeys::F2)
	{
		BeginRename();
	}
	else if (Key == EKeys::Delete && !((bSaveMode || bRenaming) && Single()))
	{
		DeleteSelected();
	}
	else if (Key == EKeys::BackSpace || Key == EKeys::Delete || Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Home || Key == EKeys::End)
	{
		EditKey(Key);
	}
	return FReply::Handled();
}

FReply SEISaveLoad::OnKeyChar(const FGeometry&, const FCharacterEvent& E)
{
	// WM_CHAR other than Backspace, Tab, Enter and Esc; nothing with Ctrl or Alt.
	if (bUp && !E.IsControlDown() && !E.IsAltDown() && !E.IsCommandDown())
	{
		TypeChar(E.GetCharacter());
	}
	return bUp ? FReply::Handled() : FReply::Unhandled();
}

// --- the Esc menu ------------------------------------------------------------

void SEIEscMenu::Construct(const FArguments&)
{
	Register();
	SetVisibility(EVisibility::Collapsed);
}

void SEIEscMenu::Setup(UWorld* InWorld, const std::vector<std::array<float, 4>>& InRects)
{
	World = InWorld;
	Rects = InRects;
}

void SEIEscMenu::Open(TSharedPtr<FEIFrozenFrame> InFrame)
{
	Register();  // shown last: on top for the pad
	Frame = InFrame;
	GreyBrush.SetResourceObject(Frame.IsValid() ? Frame->Grey.Get() : nullptr);
	bUp = true;
	bCovered = bCoverOnOpen;
	bCoverOnOpen = false;
	bOpening = true;
	Hover = -1;
	HoverClip.Reset();
	++Opens;
	SetVisibility(bCovered ? EVisibility::HitTestInvisible : EVisibility::Visible);
	bPlayersButton = EIPlayerSwap::Hosting(World.Get());
	bPlayersHover = false;
	if (UWorld* W = World.Get())
	{
		UEIAudioSubsystem::Ui(W, TEXT("buttons\\menu\\shift.wav"));
	}
	if (!bCovered && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
	}
}

void SEIEscMenu::Close()
{
	bUp = false;
	bCoverOnOpen = false;
	SetVisibility(EVisibility::Collapsed);
	if (UWorld* W = World.Get())
	{
		if (AEIPortraits* P = AEIPortraits::Find(W))
		{
			P->ReleaseBoard(TEXT("esc"));
		}
	}
	BoardMaterial.Reset();
}

void SEIEscMenu::SetCovered(bool bInCovered)
{
	bCovered = bInCovered;
	if (!bUp) bCoverOnOpen = bInCovered;
	// Under the quit box the grey frame stays, the signpost dim in it (MessageBox over the frozen frame).
	SetVisibility(!bUp ? EVisibility::Collapsed : bCovered ? EVisibility::HitTestInvisible : EVisibility::Visible);
	if (bUp && !bCovered && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
	}
}

int32 SEIEscMenu::BoardAt(const FVector2f& P) const
{
	return ei::menu::boardAt(Rects, P.X, P.Y);
}

bool SEIEscMenu::IsLocked(int32 Board) const
{
	return Locked && Board >= 0 && Board < int32(ei::esc::Boards.size()) && Locked(UTF8_TO_TCHAR(ei::esc::Boards[size_t(Board)].action));
}

void SEIEscMenu::SetHover(int32 Board)
{
	if (IsLocked(Board))
	{
		Board = -1;
	}
	if (Board == Hover)
	{
		return;
	}
	Hover = Board;
	UWorld* W = World.Get();
	AEIPortraits* Stage = W ? AEIPortraits::Find(W) : nullptr;
	UEIFigureComponent* Fig = Stage ? Stage->BoardFigure(TEXT("esc")) : nullptr;
	if (Board >= 0 && W)
	{
		UEIAudioSubsystem::Ui(W, TEXT("buttons\\menu\\stone.wav"));
	}
	// A hovered board turns (its uspecial, held on its last frame); off them cidle.
	HoverClip = Board >= 0 ? FString::Printf(TEXT("uspecial%02d"), ei::esc::Boards[size_t(Board)].anim) : FString(TEXT("cidle"));
	if (Fig)
	{
		Fig->Play(HoverClip, 1.0f, 0.15f, true);
	}
}

void SEIEscMenu::Press(int32 Board)
{
	if (!bUp || Board < 0 || Board >= int32(ei::esc::Boards.size()))
	{
		return;
	}
	if (IsLocked(Board))
	{
		++LockedPresses;
		if (UWorld* W = World.Get())
		{
			UEIAudioSubsystem::Ui(W, TEXT("buttons\\messbox\\cancel.wav"));  // the screens' cross
		}
		return;
	}
	++Clicks;
	if (UWorld* W = World.Get())
	{
		UEIAudioSubsystem::Ui(W, TEXT("buttons\\menu\\ok.wav"));
	}
	if (OnAction)
	{
		OnAction(UTF8_TO_TCHAR(ei::esc::Boards[size_t(Board)].action));
	}
}

void SEIEscMenu::Tick(const FGeometry& G, const double CurrentTime, const float DeltaTime)
{
	SLeafWidget::Tick(G, CurrentTime, DeltaTime);
	if (!bUp || bCovered)
	{
		return;
	}
	if (Frame.IsValid() && GreyBrush.GetResourceObject() != Frame->Grey.Get())
	{
		GreyBrush.SetResourceObject(Frame->Grey.Get());
	}
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	UWorld* W = World.Get();
	AEIPortraits* Stage = W ? AEIPortraits::Get(W) : nullptr;
	UMaterialInstanceDynamic* M = Stage && F.k > 0.0f
		? Stage->Board(TEXT("esc"), TEXT("unmoco1"), TEXT("escmenu00"), TEXT("escmenu00labels"), {}, PI * 0.5f, FVector(400.0, 700.0, 4.8), F.k)
		: nullptr;
	if (bOpening && Stage)
	{
		// The opening uspecial02 starts on its last frame (the remake option
		// esc_menu_rise off: the original's post is in place at once).
		if (UEIFigureComponent* Fig = Stage->BoardFigure(TEXT("esc")))
		{
			Fig->Play(TEXT("uspecial02"), 1.0f, 0.0f, true);
			// Option esc_menu_rise: the signpost rises from the clip's first frame.
			if (EIOptions::Get("esc_menu_rise") == 0) Fig->HoldEnd();
			HoverClip = TEXT("uspecial02");
		}
		bOpening = false;
	}
	BoardMaterial.Reset(M);
	BoardBrush.SetResourceObject(M);
}

int32 SEIEscMenu::OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle&, bool) const
{
	PaintGeometry = IEIPadPanel::DesktopGeometry(Args, G);
	if (!bUp)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FVector2f Size = G.GetLocalSize() * Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	auto Px = [&](float X, float Y, float W, float H)
	{
		return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale));
	};
	if (GreyBrush.GetResourceObject())
	{
		FSlateDrawElement::MakeBox(Out, Layer, Px(0.0f, 0.0f, Size.X, Size.Y), &GreyBrush);
	}
	else
	{
		FSlateDrawElement::MakeBox(Out, Layer, Px(0.0f, 0.0f, Size.X, Size.Y), FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None,
			FLinearColor(0.0f, 0.0f, 0.0f, 0.6f));
	}
	if (BoardBrush.GetResourceObject())
	{
		const FLinearColor Dim = bCovered ? FLinearColor(0.25f, 0.25f, 0.25f, 1.0f) : FLinearColor::White;
		FSlateDrawElement::MakeBox(Out, Layer + 1, Px(F.x(0.0f), F.y(0.0f), 800.0f * F.k, 600.0f * F.k), &BoardBrush, AEIPortraits::SlateEffect, Dim);
	}
	if (bPlayersButton && !bCovered)
	{
		// EscButton._draw: the panel, the saveload plate (122,108 - 252,127), "Players".
		const float* R = PlayersRect;
		FSlateDrawElement::MakeBox(Out, Layer + 2, Px(F.x(R[0] - 4.0f), F.y(R[1] - 4.0f), (R[2] + 8.0f) * F.k, (R[3] + 8.0f) * F.k),
			FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.82f));
		if (!PlayersBrush.GetResourceObject())
		{
			if (UTexture2D* Sheet = EIInterfaceTexture(World.Get(), "saveload"))
			{
				PlayersSheet.Reset(Sheet);
				FSlateBrush& B = const_cast<FSlateBrush&>(PlayersBrush);
				B.SetResourceObject(Sheet);
				B.SetUVRegion(FBox2f(FVector2f(122.0f / 256.0f, 108.0f / 256.0f), FVector2f(252.0f / 256.0f, 127.0f / 256.0f)));
			}
		}
		const float Lit = bPlayersHover ? 1.0f : 0.6f;
		if (PlayersBrush.GetResourceObject())
		{
			FSlateDrawElement::MakeBox(Out, Layer + 3, Px(F.x(R[0]), F.y(R[1]), R[2] * F.k, R[3] * F.k), &PlayersBrush, ESlateDrawEffect::None,
				FLinearColor(Lit, Lit, Lit, Lit));
		}
		const FString Label = EIText::T(TEXT("Players"));
		const int32 FontPx = ei::camp::fontPx(1, F.k);
		const FSlateFontInfo Font = EIUIFont::Info(FontPx);
		const float W = float(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Label, Font).X);
		const float H = EIUIFont::LineHeight(FontPx);
		FSlateDrawElement::MakeText(Out, Layer + 4, Px(F.x(R[0]) + (R[2] * F.k - W) * 0.5f, F.y(R[1]) + (R[3] * F.k - H) * 0.5f, W + 8.0f, H + 4.0f),
			Label, Font, ESlateDrawEffect::None, bPlayersHover ? EIUIFont::TextColor : FLinearColor(FColor(0xa0, 0xa0, 0xa0)));
		return Layer + 4;
	}
	return Layer + 1;
}

bool SEIEscMenu::PlayersAt(const FVector2f& P) const
{
	const float* R = PlayersRect;
	return bPlayersButton && !bCovered && P.X >= R[0] - 5.0f && P.X < R[0] + R[2] + 5.0f && P.Y >= R[1] - 5.0f && P.Y < R[1] + R[3] + 5.0f;
}

void SEIEscMenu::PressPlayers()
{
	++PlayersPresses;
	if (UWorld* W = World.Get())
	{
		UEIAudioSubsystem::Ui(W, TEXT("buttons\\menu\\ok.wav"));
	}
	if (OnAction)
	{
		OnAction(TEXT("players"));
	}
}

bool SEIEscMenu::PadPress(const FString& Action, bool bDown, bool bHold)
{
	// A covered signpost (the wiki, Save/Load, Options over it) is not the top pad panel: its pause -> quicksave and
	// hold-context -> quickload shortcuts wait (PAR-46fa775; before, they acted under the screen on top).
	if (!bUp || bCovered || !OnAction) return false;
	const TCHAR* Shortcut = Action == TEXT("pause") && bDown ? TEXT("quicksave") : Action == TEXT("context") && bHold ? TEXT("quickload") : nullptr;
	if (!Shortcut) return false;
	OnAction(Shortcut);
	return true;
}

FReply SEIEscMenu::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp || bCovered)
	{
		return FReply::Unhandled();
	}
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const FVector2f P = G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale;
	bPlayersHover = PlayersAt(FVector2f(F.toX(P.X), F.toY(P.Y)));
	SetHover(BoardAt(FVector2f(F.toX(P.X), F.toY(P.Y))));
	return FReply::Handled();
}

FReply SEIEscMenu::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp || bCovered)
	{
		return FReply::Unhandled();
	}
	if (E.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const FVector2f Size = G.GetLocalSize() * G.Scale;
		const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
		const FVector2f P = G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale;
		if (PlayersAt(FVector2f(F.toX(P.X), F.toY(P.Y))))
		{
			PressPlayers();
			return FReply::Handled();
		}
		Press(BoardAt(FVector2f(F.toX(P.X), F.toY(P.Y))));
	}
	return FReply::Handled();
}

FReply SEIEscMenu::OnKeyDown(const FGeometry& G, const FKeyEvent& E)
{
	if (!bUp || bCovered)
	{
		return FReply::Unhandled();
	}
 const FKey Key=E.GetKey();
 if(Key==EKeys::Enter){Press(Hover>=0?Hover:0);return FReply::Handled();}
 const int32 Dir=Key==EKeys::Up || Key==EKeys::Left?-1:Key==EKeys::Down || Key==EKeys::Right?1:0;
 if(Dir && !Rects.empty()){
  // PAR-b0996f1: past the locked boards (ei::esc::stepBoard).
  TArray<bool> LockedBoards;for(int32 I=0;I<int32(Rects.size());++I)LockedBoards.Add(IsLocked(I));
  const int32 Next=ei::esc::stepBoard(Hover,Dir,int32(Rects.size()),LockedBoards.GetData());if(Next<0)return FReply::Handled();SetHover(Next);
  const auto& R=Rects[size_t(Next)];const FVector2f Size=FVector2f(G.GetLocalSize())*G.Scale;const auto F=ei::talk::fitFrame(Size.X,Size.Y);
  if(FSlateApplication::IsInitialized())FSlateApplication::Get().SetCursorPos(G.LocalToAbsolute(FVector2D(F.x((R[0]+R[2])*.5f),F.y((R[1]+R[3])*.5f))/G.Scale));
  return FReply::Handled();
 }
	if (E.GetKey() == EKeys::Escape)
	{
		// Esc (0x1b) plays ok.wav and returns to the game.
		if (UWorld* W = World.Get())
		{
			UEIAudioSubsystem::Ui(W, TEXT("buttons\\menu\\ok.wav"));
		}
		if (OnAction)
		{
			OnAction(TEXT("resume"));
		}
	}
	return FReply::Handled();
}

void SEIEscMenu::PadTargets(TArray<FBox2D>& Out) const
{
	if (PaintGeometry.GetLocalSize().Y <= 0.0f) return;
	for (const auto& R : Rects)
		if (R[2] > R[0] && R[3] > R[1]) Out.Add(FrameRect(PaintGeometry, R[0], R[1], R[2], R[3]));
}
