#if WITH_DEV_AUTOMATION_TESTS
// AUD-f0d2cbd: closing the objectives screen kept its frozen frame (the full-resolution shot and its grey and plain
// textures) in the widget and in the seat that opened it, until the next opening. Close now lets go of the widget's
// copy and, through the shared OpenForSeat / OpenTravelForSeat path, the seat's copy, on the host and on a guest.
#include "EICoopSessionPlayerController.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "EITravelMap.h"
#include "EIZoneObjectives.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
struct FFrameReleaseWorld
{
	UWorld* World = nullptr;
	FFrameReleaseWorld()
	{
		UGameInstance* GI = nullptr;
		if (GEngine)
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
				if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance(); break;}
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
			.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		if (GI) World->SetGameInstance(GI);
	}
	~FFrameReleaseWorld()
	{
		if (!World) return;
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}
	template <class T> T* Spawn() const
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		return World->SpawnActor<T>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	}
};
}  // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIObjectivesFrameReleaseTest, "CursedLands.Coop.Architecture.ObjectivesFrameReleased",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIObjectivesFrameReleaseTest::RunTest(const FString& Parameters)
{
	const FFrameReleaseWorld Setup;
	if (!TestNotNull(TEXT("isolated world"), Setup.World)) return false;
	AEIPlayGameMode* Mode = Setup.Spawn<AEIPlayGameMode>();
	auto* Host = Setup.Spawn<AEIPlayerController>();
	auto* Guest = Setup.Spawn<AEICoopSessionPlayerController>();
	AEITravelMap* GuestMap = Setup.Spawn<AEITravelMap>();
	if (!TestTrue(TEXT("both seats and their maps"), Mode && Host && Guest && GuestMap)) return false;
	Mode->TravelMap = Setup.Spawn<AEITravelMap>();
	if (!TestNotNull(TEXT("the host's map"), Mode->TravelMap.Get())) return false;
	TSharedPtr<SEIZoneObjectives> GuestScreen;
	TSharedPtr<FEIFrozenFrame> GuestFrame;
	bool bGuestPending = false;
	struct FSeat
	{
		const TCHAR* Name;
		APlayerController* PC;
		AEITravelMap* Map;
		TSharedPtr<SEIZoneObjectives>& Screen;
		TSharedPtr<FEIFrozenFrame>& Backdrop;
		bool& bPending;
	};
	const FSeat Seats[] = {
		{TEXT("host"), Host, Mode->TravelMap.Get(), Mode->Objectives, Mode->ObjectivesFrame, Mode->bObjectivesPending},
		{TEXT("guest"), Guest, GuestMap, GuestScreen, GuestFrame, bGuestPending}};
	for (const FSeat& S : Seats)
	{
		const auto Say = [&S](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), S.Name, What); };
		ON_SCOPE_EXIT {S.Map->bOpen = false; S.Screen.Reset(); S.Backdrop.Reset(); S.bPending = false;};
		S.Map->bOpen = true;
		S.Screen = SNew(SEIZoneObjectives);
		SEIZoneObjectives::OpenTravelForSeat(S.PC, S.Map, TEXT("gz2r"), nullptr, S.Screen, S.Backdrop, S.bPending);
		if (!TestTrue(*Say(TEXT("the page takes a frame")), S.Backdrop.IsValid())) continue;
		const TWeakPtr<FEIFrozenFrame> Taken = S.Backdrop;
		if (S.bPending)
		{
			// The capture is still on its way: a Close of the page that is not up yet keeps the waiting pick's frame.
			S.Screen->Close();
			TestTrue(*Say(TEXT("a waiting pick keeps its frame")), S.Backdrop == Taken.Pin());
			// Its page as the capture opens it.
			S.bPending = false;
			S.Screen->Frame = S.Backdrop;
			S.Screen->bUp = true;
		}
		TestTrue(*Say(TEXT("the page is up on its frame")), S.Screen->IsUp() && S.Screen->Frame == Taken.Pin());
		S.Screen->Close();
		// Before: the seat and the widget both kept the frame until the next opening.
		TestFalse(*Say(TEXT("the seat lets go of the frame")), S.Backdrop.IsValid());
		TestFalse(*Say(TEXT("the widget lets go of the frame")), S.Screen->Frame.IsValid());
		TestFalse(*Say(TEXT("nobody holds it")), Taken.IsValid());
		TestNull(*Say(TEXT("the grey brush holds no texture")), S.Screen->GreyBrush.GetResourceObject());

		// A newer pick's frame is not dropped by an older page's close.
		S.Screen->bUp = true;
		S.Backdrop = MakeShared<FEIFrozenFrame>();
		S.Screen->Close();
		TestTrue(*Say(TEXT("a newer frame stays")), S.Backdrop.IsValid());
	}
	return !HasAnyErrors();
}
#endif
