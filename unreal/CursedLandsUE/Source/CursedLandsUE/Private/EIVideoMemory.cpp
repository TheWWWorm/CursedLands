#include "EIVideoMemory.h"
#include "EICampaignViewController.h"
#include "Engine/GameInstance.h"
#include "EIFormats_graphics_options.h"
#include "EIGraphicsSettings.h"
#include "EIOptions.h"
#include "EIText.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "RHI.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <dxgi1_4.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace EIVideoMemory
{
namespace
{
TOptional<FReading> GTestReading;
ei::graphics_options::VramCap GCap;
double GLastStep = -1.0e9;
int32 GSteps = 0;
int32 GNotices = 0;

// The translated line with its two %d: the use, then the budget (every translation keeps that order).
FString InUseOf(const TCHAR* English, const FReading& R)
{
	FString Line = EIText::T(English);
	for (const int32 Mb : {R.UsageMb, R.BudgetMb})
	{
		const int32 At = Line.Find(TEXT("%d"));
		if (At != INDEX_NONE) Line = Line.Left(At) + FString::FromInt(Mb) + Line.Mid(At + 2);
	}
	return Line;
}
}

void SetTestReading(const TOptional<FReading>& Reading)
{
	GTestReading = Reading;
}

int32 ShadowCap()
{
	return GCap.shadows;
}

bool HdTexturesAllowed()
{
	return GCap.hdTextures;
}

void ResetCaps()
{
	GCap = {};
	GLastStep = -1.0e9;
}

int32 Steps()
{
	return GSteps;
}

int32 Notices()
{
	return GNotices;
}

void StartSession()
{
	ResetCaps();
	GSteps = GNotices = 0;
}

int32 Check(UWorld* World, double Now)
{
	FReading R;
	if (!World || !EIOptions::Get("auto_vram") || Now - GLastStep < StepSeconds || !Read(R)) return 0;
	const ei::graphics_options::VramStep Step = ei::graphics_options::vramStep(GCap, EIOptions::Get("q_shadows"),
		ei::graphics_options::effectiveOn(EIOptions::Values(), "gfx_hd_textures"), R.UsageMb, R.BudgetMb);
	if (Step == ei::graphics_options::VramStep::None) return 0;
	GLastStep = Now;
	++GSteps;
	const bool bShadows = Step == ei::graphics_options::VramStep::Shadows;
	if (bShadows) EIGraphicsSettings::ApplyRenderer(World);
	UE_LOG(LogTemp, Display, TEXT("EIVideoMemory: %d of %d MB in use, %s"), R.UsageMb, R.BudgetMb,
		bShadows ? *FString::Printf(TEXT("shadow quality capped at %d"), GCap.shadows) : TEXT("HD textures off from the next zone"));
	if (GNotices == 0)
	{
		if (auto* Player = Cast<AEICampaignViewController>(World->GetFirstPlayerController()))
		{
			Player->FieldSeatMessage(bShadows
				? EIText::T(TEXT("Low video memory. Shadows reduced. See Graphics > Advanced."))
				: EIText::T(TEXT("Low video memory. HD textures off from the next area. See Graphics > Advanced.")));
			++GNotices;
		}
	}
	return bShadows ? 1 : 2;
}

FString LimitLabel(const FString& Row)
{
	if (Row == TEXT("q_shadows")) return EIText::T(TEXT("Shadow limit"));
	if (Row == TEXT("gfx_hd_textures")) return EIText::T(TEXT("HD textures next area"));
	return {};
}

FString LimitValue(const FString& Row)
{
	if (Row == TEXT("q_shadows") && GCap.shadows < ei::graphics_options::shadowQuality(EIOptions::Get("q_shadows")))
	{
		const auto Levels = ei::options::choices("q_shadows");
		return EIText::T(UTF8_TO_TCHAR(Levels[GCap.shadows].c_str()));
	}
	if (Row == TEXT("gfx_hd_textures") && !GCap.hdTextures && EIOptions::Get("gfx_hd_textures") > 0)
		return EIText::T(TEXT("Off"));
	return {};
}

FString HelpLine(const FString& Row)
{
	FReading R;
	FString Line;
	if (Read(R)) Line = InUseOf(TEXT("Video memory in use: %d of %d MB."), R);
	if (const FString Value = LimitValue(Row); !Value.IsEmpty())
	{
		if (!Line.IsEmpty()) Line += TEXT("\n");
		Line += LimitLabel(Row) + TEXT(" — ") + Value;
	}
	return Line;
}

bool WarnBeforeSaving(const std::map<std::string, int>& Now, const std::map<std::string, int>& Next, FString& Message)
{
	FReading R;
	if (!Read(R) || !ei::graphics_options::vramWarn(Now, Next, R.UsageMb, R.BudgetMb)) return false;
	Message = InUseOf(TEXT("Video memory is already %d of %d MB in use. These settings need more and may make the game stutter; the game then lowers shadows and textures by itself. Save them?"), R);
	return true;
}

bool Read(FReading& Out)
{
	if (GTestReading.IsSet())
	{
		Out = GTestReading.GetValue();
		return Out.BudgetMb > 0;
	}
	// A test run's reading, USAGE/BUDGET in MB (-EIVramReading=9500/10000): the question and the notices on screen.
	if (FString Fixed; FParse::Value(FCommandLine::Get(), TEXT("EIVramReading="), Fixed))
	{
		FString Usage, Budget;
		if (Fixed.Split(TEXT("/"), &Usage, &Budget))
		{
			Out.UsageMb = FCString::Atoi(*Usage);
			Out.BudgetMb = FCString::Atoi(*Budget);
			return Out.BudgetMb > 0;
		}
	}
#if PLATFORM_WINDOWS
	if (GUsingNullRHI) return false;
	// The adapter the renderer runs on: the vendor and device ids, and the name when two cards share them.
	static TRefCountPtr<IDXGIAdapter3> Adapter;
	static bool bTried = false;
	if (!bTried)
	{
		bTried = true;
		TRefCountPtr<IDXGIFactory1> Factory;
		if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)Factory.GetInitReference()))) return false;
		TRefCountPtr<IDXGIAdapter1> Found;
		for (UINT I = 0;; ++I)
		{
			TRefCountPtr<IDXGIAdapter1> A;
			if (Factory->EnumAdapters1(I, A.GetInitReference()) == DXGI_ERROR_NOT_FOUND) break;
			DXGI_ADAPTER_DESC1 D;
			if (FAILED(A->GetDesc1(&D)) || D.VendorId != GRHIVendorId || D.DeviceId != GRHIDeviceId) continue;
			const bool bNamed = GRHIAdapterName == FString(D.Description);
			if (!Found || bNamed) Found = A;
			if (bNamed) break;
		}
		if (Found) Found->QueryInterface(__uuidof(IDXGIAdapter3), (void**)Adapter.GetInitReference());
	}
	if (!Adapter) return false;
	DXGI_QUERY_VIDEO_MEMORY_INFO Info{};
	if (FAILED(Adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &Info))) return false;
	Out.BudgetMb = int32(Info.Budget >> 20);
	Out.UsageMb = int32(Info.CurrentUsage >> 20);
	return Out.BudgetMb > 0;
#else
	return false;
#endif
}
}

void UEIVideoMemoryWatch::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	EIVideoMemory::StartSession();
	Tick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float)
	{
		UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
		if (World && Cast<AEICampaignViewController>(World->GetFirstPlayerController()))
		{
			EIVideoMemory::Check(World, FPlatformTime::Seconds());  // the process clock: a world's restarts on travel
		}
		return true;
	}), 2.0f);
}

void UEIVideoMemoryWatch::Deinitialize()
{
	FTSTicker::GetCoreTicker().RemoveTicker(Tick);
	Super::Deinitialize();
}
