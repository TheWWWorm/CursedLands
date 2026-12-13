#if WITH_DEV_AUTOMATION_TESTS
// CL-550 (the EID3D renderer's world map previews): pointing at an explored section of the world map shows that
// zone's map (EISaves::ZonePicture) under its name, with the Interface row Section previews on (the default); an
// unexplored section, Off, or a place that is not a section shows none.
#include "EIFormats_hud.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EISaveScreens.h"
#include "EITravelMap.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITravelPreviewTest, "CursedLands.Campaign.Travel.SectionPreviews",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITravelPreviewTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Data->GetGameInstance());
	World->InitializeActorsForPlay(FURL());
	const int32 Mode = EIOptions::Get("travel_previews");
	AEITravelMap* Map = nullptr;
	ON_SCOPE_EXIT
	{
		EIOptions::Set("travel_previews", Mode);
		if (Map && Map->IsOpen()) Map->Close();
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Map = World->SpawnActor<AEITravelMap>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (!TestNotNull(TEXT("the world map"), Map)) return false;

	// Gipat, left by its first zone: the pieces that stand for themselves (not for a village) and have a map.
	Map->Open(TEXT("gz1g"), {}, {});
	TArray<FString> Own;
	for (const AEITravelMap::FFigure& P : Map->PieceFigs)
	{
		if (P.Link < 0 && EISaves::ZonePicture(Map, P.Id)) Own.Add(P.Id);
	}
	Map->Close();
	if (!TestTrue(TEXT("Gipat has sections with a map of their own"), Own.Num() >= 2)) return false;
	const FString Shown = Own[0], Hidden = Own[1];
	// The explored state (GS z.<zone>, a campaign's script variable, which an isolated world has none of).
	Map->Open(TEXT("gz1g"), {}, {});
	for (AEITravelMap::FFigure& P : Map->PieceFigs)
	{
		P.State = P.Id == Shown ? 1 : P.Id == Hidden ? 0 : P.State;
	}
	float X = 0.0f, Y = 0.0f, Hx = 0.0f, Hy = 0.0f;
	if (!TestTrue(TEXT("the sections on screen"), Map->PlaceCentre(Shown, X, Y) && Map->PlaceCentre(Hidden, Hx, Hy))) return false;

	EIOptions::Set("travel_previews", 1);
	Map->Hover(X, Y);
	const int32 At = Map->PieceAt(X, Y);
	AddInfo(FString::Printf(TEXT("at %.1f,%.1f: turn %d, button %d, piece %d (%s, state %d, link %d), hover %d, brief %d, link map %d"), X, Y, Map->Turn,
		ei::travel::buttonAt(X, Y, Map->Width800, Map->bNoCamp), At, At >= 0 ? *Map->PieceFigs[At].Id : TEXT("-"),
		At >= 0 ? Map->PieceFigs[At].State : -1, At >= 0 ? Map->PieceFigs[At].Link : -9, Map->HoverIndex, Map->bHoverBrief ? 1 : 0, Map->bLink ? 1 : 0));
	AddInfo(FString::Printf(TEXT("%s: %s, %s"), *Shown, *Map->HoverName, Map->HoverPreview ? *Map->HoverPreview->GetName() : TEXT("none")));
	TestFalse(TEXT("an explored section is named"), Map->HoverName.IsEmpty());
	TestTrue(TEXT("and shows its zone's map"), Map->HoverPreview && Map->HoverPreview == EISaves::ZonePicture(Map, Shown));
	Map->Hover(Hx, Hy);
	TestNull(TEXT("an unexplored section shows nothing"), Map->HoverPreview.Get());
	Map->Hover(-1000.0f, -1000.0f);
	TestNull(TEXT("off the island: nothing"), Map->HoverPreview.Get());
	EIOptions::Set("travel_previews", 0);
	Map->Hover(X, Y);
	TestFalse(TEXT("Off: the name stays"), Map->HoverName.IsEmpty());
	TestNull(TEXT("without the map"), Map->HoverPreview.Get());
	// AUD-10c01cc (travel_map.gd _on_press): anyone may open an explored region's objectives; only the leader travels.
	{
		TArray<FString> Pages;
		int32 Routes = 0;
		Map->OnObjectives = [&Pages](const FString& Zone) { Pages.Add(Zone); };
		Map->OnPicked = [&Routes](const FEITravelOption&) { ++Routes; };
		ON_SCOPE_EXIT { Map->OnObjectives = nullptr; Map->OnPicked = nullptr; Map->bReadOnly = false; };
		Map->Hover(-1000.0f, -1000.0f);
		if (TestTrue(TEXT("the explored section stands on a bare piece, away from the buttons"),
			Map->PieceAt(X, Y) >= 0 && Map->BriefAt(X, Y) < 0 && ei::travel::buttonAt(X, Y, Map->Width800, Map->bNoCamp) < 0))
		{
			Map->bReadOnly = true;
			Map->Press(X, Y);
			if (TestEqual(TEXT("a read-only map opens an explored region's objectives (before: the press was refused)"), Pages.Num(), 1))
				TestEqual(TEXT("for that region"), Pages[0], Shown);
			TestEqual(TEXT("and picks no route"), Routes, 0);
			Map->Press(Hx, Hy);
			TestEqual(TEXT("an unexplored region opens nothing"), Pages.Num(), 1);
			Map->bReadOnly = false;
			Map->Press(X, Y);
			TestEqual(TEXT("control: the leader's map opens it too"), Pages.Num(), 2);
		}
	}
	return !HasAnyErrors();
}
#endif
