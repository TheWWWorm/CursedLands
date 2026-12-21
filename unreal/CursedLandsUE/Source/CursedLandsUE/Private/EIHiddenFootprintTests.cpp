#if WITH_DEV_AUTOMATION_TESTS
// PAR-719e62a: in game.exe every unit the client knows leaves footprints; those of a walker the party does not see
// are made hidden and show once a party unit comes within the print's scale x its vision range
// (MarkFootprintsInSight 0x56d740). The port made prints only for units seen and drawn on screen, so an unseen
// monster's trail never existed. A print can now be made hidden, and the seat's eyes reveal it.
#include "EIFormats.h"
#include "EIFormats_marks.h"
#include "EIGameData.h"
#include "EIGroundMarks.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EICoopReplica.h"
#include "EICoopViewWire.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIUnitFog.h"
#include "EIUnitView.h"
#include "Components/DecalComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHiddenFootprintTest, "CursedLands.Campaign.GroundMarks.UnseenWalkerTrail",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIHiddenFootprintTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("original data"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const int32 OldPrints = EIOptions::Get("footprints");
	ON_SCOPE_EXIT { EIOptions::Set("footprints", OldPrints); };
	EIOptions::Set("footprints", 1);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	FString Failure;
	if (!TestTrue(FString::Printf(TEXT("zone1 loads (%s)"), *Failure),
		Map->LoadMap(Data->CampaignRoot(), TEXT("zone1"), TEXT("zone1"), false, false, Failure))) return false;
	AEIGroundMarks* Marks = World->SpawnActor<AEIGroundMarks>();
	if (!TestNotNull(TEXT("marks"), Marks)) return false;
	Marks->Map = Map;
	Marks->FootRows = ei::marks::printRows(*Data->Game().db, "foot_prints");

	// A print on ground that takes footprints.
	const FVector2D Size = Map->SizeEI();
	ei::marks::Sole Sole;
	Sole.valid = true;
	Sole.w = 0.06f;
	Sole.h = 0.14f;
	for (float Y = 8.0f; Y < Size.Y && Sole.x == 0.0f; Y += 1.0f)
		for (float X = 8.0f; X < Size.X && Sole.x == 0.0f; X += 1.0f)
		{
			const int32 Row = Marks->MarkGroundAt(X, Y);
			if (Row >= 0 && Row < int32(Marks->FootRows.size()) && Marks->FootRows[size_t(Row)].valid())
			{
				Sole.x = X;
				Sole.y = Y;
			}
		}
	if (!TestTrue(TEXT("ground that takes footprints"), Sole.x > 0.0f)) return false;

	// An unseen walker's print, of visibility 0.8: made hidden (before: none was made at all).
	Marks->AddFootprint(Sole, 1, -1, true, 0.8f);
	if (!TestTrue(TEXT("the print is made"), Marks->Foot.Num() == 1 && Marks->Foot[0].Decal)) return false;
	AEIGroundMarks::FMark& Print = Marks->Foot[0];
	Marks->RefreshMarkVisibility();
	TestTrue(TEXT("hidden"), Print.bHiddenPrint && !Print.Decal->IsVisible() && Marks->HiddenPrintsMade == 1);

	// A party unit 20 m off with a vision range of 20 m: beyond 0.8 x 20 = 16 m, still hidden.
	TArray<AEIGroundMarks::FEye> Eyes{{Sole.x + 20.0f, Sole.y, 20.0f}};
	Marks->RevealPrints(Eyes);
	Marks->RefreshMarkVisibility();
	TestTrue(TEXT("beyond the scaled range it stays hidden"), Print.bHiddenPrint && !Print.Decal->IsVisible());
	// Walking up to 15 m: revealed.
	Eyes[0].X = Sole.x + 15.0f;
	Marks->RevealPrints(Eyes);
	Marks->RefreshMarkVisibility();
	TestTrue(TEXT("within it the trail shows"), !Print.bHiddenPrint && Print.Decal->IsVisible() && Marks->HiddenPrintsRevealed == 1);

	// A seen walker's print is shown at once; the footprints option still hides every print.
	Marks->AddFootprint(Sole, 1, -1);
	Marks->RefreshMarkVisibility();
	TestTrue(TEXT("a seen walker's print is shown"), Marks->Foot.Num() == 2 && Marks->Foot[1].Decal->IsVisible());
	EIOptions::Set("footprints", 0);
	Marks->RefreshMarkVisibility();
	TestTrue(TEXT("the option hides a revealed print too"), !Marks->Foot[0].Decal->IsVisible());
	// The authority seat's eyes: none without a party here (and a guest has no fog).
	TArray<AEIGroundMarks::FEye> Seat;
	Marks->SeatEyes(Seat);
	TestEqual(TEXT("no party, no eyes"), Seat.Num(), 0);
	return !HasAnyErrors();
}
// CL-660: a guest kept the old trail rule (only seen units on screen leave prints), because its replicas carried no
// sight for the reveal's eyes; and on both seats a walker that had faded fully into the fog (FogFadeStep hides the
// body) left no prints at all, since the step scan skipped every hidden actor. One path now on both seats: the eyes
// are the seat's living party bodies by their sight reach (the host's fog; a replica's record), and a body hidden
// only by the fog still walks its steps for hidden prints.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOneFootprintEyesTest, "CursedLands.Coop.Architecture.OneFootprintEyes",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOneFootprintEyesTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("original data"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const int32 OldPrints = EIOptions::Get("footprints");
	ON_SCOPE_EXIT { EIOptions::Set("footprints", OldPrints); };
	EIOptions::Set("footprints", 1);
	const FEIUnitStats Stats = Data->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("the hero figure"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	FString Failure;
	if (!TestTrue(FString::Printf(TEXT("zone1 loads (%s)"), *Failure),
		Map->LoadMap(Data->CampaignRoot(), TEXT("zone1"), TEXT("zone1"), false, false, Failure))) return false;
	AEIGroundMarks* Marks = World->SpawnActor<AEIGroundMarks>();
	if (!TestNotNull(TEXT("marks"), Marks)) return false;
	Marks->Map = Map;
	Marks->FootRows = ei::marks::printRows(*Data->Game().db, "foot_prints");
	FVector2D Ground(0, 0);  // ground that takes footprints (EI metres)
	const FVector2D Size = Map->SizeEI();
	for (float Y = 8.0f; Y < Size.Y && Ground.X == 0.0f; Y += 1.0f)
		for (float X = 8.0f; X < Size.X && Ground.X == 0.0f; X += 1.0f)
		{
			const int32 Row = Marks->MarkGroundAt(X, Y);
			if (Row >= 0 && Row < int32(Marks->FootRows.size()) && Marks->FootRows[size_t(Row)].valid()) Ground = FVector2D(X, Y);
		}
	if (!TestTrue(TEXT("ground that takes footprints"), Ground.X > 0.0f)) return false;
	const auto At = [&](float DX) { return FVector((Ground.X + DX) * 100.0, -Ground.Y * 100.0, Map->HeightAtEI(Ground.X + DX, Ground.Y) * 100.0 + 100.0); };

	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const auto Body = [&](const FVector& Where, bool bParty)
	{
		AEIUnit* U = World->SpawnActor<AEIUnit>(Where, FRotator::ZeroRotator, Spawn);
		if (!U) return U;
		U->Prototype = TEXT("Human Hero");
		U->ApplyStats(Stats);
		U->HP = Stats.MaxHP;
		U->bPlayerUnit = bParty;
		U->Side = bParty ? 1 : 2;
		FEIUnitSpawn Gear;
		Gear.Prototype = U->Prototype;Gear.Template = Stats.Figure;Gear.Complexion = Stats.Complexion;
		return U->SetupGear(Gear) ? U : nullptr;
	};
	AEIUnit* Hero = Body(At(6.0f), true);
	AEIUnit* Walker = Body(At(0.0f), false);
	if (!TestTrue(TEXT("a party hero and a walker"), Hero && Walker && Hero->Figure && Walker->Figure)) return false;
	UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(World);
	if (!TestNotNull(TEXT("the seat's fog"), Fog)) return false;
	const float Reach = Fog->SightReachOf(Hero);
	if (!TestTrue(FString::Printf(TEXT("the hero sees (%.2f m)"), Reach), Reach > 6.0f)) return false;

	// The host's eyes: its hero, by the fog's sight.
	TArray<AEIGroundMarks::FEye> Eyes;
	Marks->SeatEyes(Eyes);
	TestTrue(FString::Printf(TEXT("host: one eye, the hero's sight (%d)"), Eyes.Num()),
		Eyes.Num() == 1 && FMath::IsNearlyEqual(Eyes[0].Range, FMath::RoundToFloat(Reach * 4.f) / 4.f, 1e-4f));

	// The walker faded fully into the fog: hidden by FogFadeStep, it walks on.
	Walker->bFogged = true;
	Walker->SetActorHiddenInGame(true);
	EIUnitView::Presentation Shown;
	TestTrue(TEXT("a fog-hidden walker is hidden only by the fog"), EIUnitView::ReadPresentation(Walker, Shown) && Shown.FogHidden && !Shown.Visible);
	TestEqual(TEXT("its visibility is the unit's"), Shown.Conspicuity, Walker->VisFactor());
	Walker->Figure->Play(Walker->StandingWalkClip(), 1.0f, 0.0f);
	// A turning body can play this clip at rest. Fog must not make those steps plant.
	for (int32 I = 0; I < 60; ++I)
	{
		Walker->Figure->TickComponent(1.0f / 30.0f, LEVELTICK_All, nullptr);
		Marks->ScanSteps();
	}
	TestTrue(TEXT("a walk clip in place leaves no trail"), Marks->Foot.IsEmpty() && Marks->HiddenPrintsMade == 0);
	Walker->GetCharacterMovement()->Velocity = FVector(100.0, 0.0, 0.0);
	for (int32 I = 0; I < 120 && Marks->HiddenPrintsMade == 0; ++I)
	{
		Walker->SetActorLocation(At((I + 1) / 30.0f));
		Walker->Figure->TickComponent(1.0f / 30.0f, LEVELTICK_All, nullptr);
		Marks->ScanSteps();
	}
	TestTrue(FString::Printf(TEXT("its steps make hidden prints (before: none once it was hidden; %d made)"), Marks->HiddenPrintsMade),
		Marks->HiddenPrintsMade > 0);
	TestTrue(TEXT("none is shown before the hero's sight reaches it"),
		!Marks->Foot.ContainsByPredicate([](const AEIGroundMarks::FMark& M) { return !M.bHiddenPrint; }));
	// A script's hide is no fog: no steps at all.
	Walker->bScriptHidden = true;
	TestTrue(TEXT("a script-hidden walker is not fog-hidden"), EIUnitView::ReadPresentation(Walker, Shown) && !Shown.FogHidden);
	Walker->bScriptHidden = false;

	// The guest's body of the hero: a replica of its record and pose. Its eye is the same hero's sight.
	AEICoopReplica* Replica = World->SpawnActor<AEICoopReplica>(At(-6.0f), FRotator::ZeroRotator, Spawn);
	if (!TestNotNull(TEXT("a guest replica"), Replica)) return false;
	FEICoopSpawn Admit;
	Admit.View = EICoopViewWire::Capture(*Hero, 9, 1);
	Admit.View.Look.Template = Stats.Figure;
	Admit.Motion = EICoopViewWire::CaptureMotion(*Hero, 9, 1);
	Admit.Motion.Feet = Replica->GetActorLocation();
	if (!TestTrue(TEXT("the replica receives the hero's record"), Replica->Initialize(Admit) && Replica->ReadView())) return false;
	TestEqual(TEXT("the record carries the hero's sight reach (before: no such field)"), Replica->ReadView()->sight, FMath::RoundToFloat(Reach * 4.f) / 4.f);
	TestTrue(TEXT("the replica's presentation is a party eye"), EIUnitView::ReadPresentation(Replica, Shown) && Shown.PlayerUnit && Shown.Sight == Replica->ReadView()->sight);
	Hero->Destroy();  // the guest's seat: only the replica
	Marks->SeatEyes(Eyes);
	TestTrue(FString::Printf(TEXT("guest: the replica is an eye with the hero's range (before: none; %d)"), Eyes.Num()),
		Eyes.Num() == 1 && Eyes[0].Range == Replica->ReadView()->sight && FMath::IsNearlyEqual(Eyes[0].X, Ground.X - 6.0f, 0.05f));
	// A replica fogged on the guest's seat is hidden only by the fog, with the stance's visibility.
	Replica->bFogShownFogged = true;
	Replica->SetActorHiddenInGame(true);
	TestTrue(TEXT("a fog-hidden replica is hidden only by the fog"), EIUnitView::ReadPresentation(Replica, Shown) && Shown.FogHidden);
	TestEqual(TEXT("its visibility by the same stance rule"), Shown.Conspicuity, ei::play::visFactor(Replica->ReadView()->stance, false));
	return !HasAnyErrors();
}

#endif
