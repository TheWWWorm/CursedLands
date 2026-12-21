#if WITH_DEV_AUTOMATION_TESTS
#include "EICameraPawn.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionIdentity.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIGamepadSubsystem.h"
#include "EIGridNav.h"
#include "EILmp.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPathFollowingComponent.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITacticalVillageExitTest, "CursedLands.Campaign.Travel.TacticalStickExit",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITacticalVillageExitTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign world"), World)) return false;
	// Startup movies belong to the automation client's game instance. Give the
	// synthetic campaign its own instance so it inherits no front-end movie.
	auto* Game = NewObject<UGameInstance>(GEngine);
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.OwningGameInstance = Game;
	Context.SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};

	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* PC = World->SpawnActor<AEIPlayerController>();
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Grid = UEIGridNav::Get(World);
	auto* Day = UEIDaylightSubsystem::Get(World);
	auto* Pad = UEIGamepadSubsystem::Get(World);
	auto* Script = UEIScriptSubsystem::Get(World);
	if (!TestTrue(TEXT("normal campaign input, village, script and Grid services"),
		Mode && PC && Camera && Map && Grid && Day && Pad && Script)) return false;

	// Use the authored base Gipath restriction and exit on a flat movement grid.
	const auto Campaign = ei::daylight::parseCampaign(
		"#zone bz1g gipat brief\n#restrict\n66 66 20\n#exit 1\ngz1g_bz1g 1\n#remove\n56 39 62.5 45\n");
	const auto* Village = Campaign.zone("bz1g");
	if (!TestTrue(TEXT("first exit retains its authored removal rectangle"),
		Village && Village->exits.size() == 1 && Village->exits[0].hasRemove)) return false;
	Day->Zone = *Village;
	Mode->CurrentZone = TEXT("bz1g");

	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index)
			Header[Offset + Index] = uint8(Value >> (Index * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 3);
	Put(12, 3);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestNotNull(TEXT("terrain for script fixture"), Terrain.get())) return false;
	ei::Mob Mob;
	Mob.scriptText = "WorldScript(Sleep(200))";
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {});
	Mode->Map = Map;

	Grid->AppliesCache = 1;
	Grid->Grid = MakeUnique<ei::nav::Grid>();
	Grid->bPrepared = true;
	ei::nav::CellSource Ground;
	Ground.quadsX = Ground.quadsY = 80;
	Ground.vertexWidth = 81;
	Ground.maxAltitude = 8;
	Ground.heights.assign(81 * 81, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(80 * 80, 0);
	if (!TestTrue(TEXT("flat native campaign pathing grid"), Grid->Grid->build(Ground, {}, 1))) return false;

	const FVector Approach(5925, -4680, 90);
	const FVector Inside(5925, -4380, 90);
	const FTransform Transform(FRotator(0, 90, 0), Approach);
	auto* Hero = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, Map, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	auto* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("native hero and AI"), Hero && AI)) return false;
	Hero->AutoPossessAI = EAutoPossessAI::Disabled;
	Hero->FinishSpawning(Transform);
	Hero->SetActorEnableCollision(false);
	Hero->HP = 100;
	Hero->bPlayerUnit = true;
	Hero->bAggressive = false;
	Hero->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	AI->Possess(Hero);
	Grid->AddUnit(Hero);
	auto* Path = Cast<UEIPathFollowingComponent>(AI->GetPathFollowingComponent());
	if (!TestNotNull(TEXT("real Grid path follower"), Path)) return false;

	Mode->Party.Add(Hero);
	PC->Possess(Camera);
	PC->SetViewTarget(Camera);
	PC->SetParty({Hero});
	PC->SelectOnly(Hero);
	Pad->State.config = {};
	Pad->State.driving = true;
	Pad->PadTargetDue = TNumericLimits<double>::Max();
	// The isolated world has no viewport widget to take focus from the automation
	// client's menu. Its edit box must not intercept the fixture's field input.
	const TSharedPtr<SWidget> PreviousFocus = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetKeyboardFocusedWidget() : nullptr;
	const bool bRestoreFocus = PreviousFocus.IsValid()
		&& PreviousFocus->GetTypeAsString().Contains(TEXT("EditableText"));
	if (bRestoreFocus) FSlateApplication::Get().ClearKeyboardFocus();
	ON_SCOPE_EXIT
	{
		if (bRestoreFocus) FSlateApplication::Get().SetKeyboardFocus(PreviousFocus);
	};
	bool bReady = TestTrue(TEXT("fixture controller is the world's input controller"),
		World->GetFirstPlayerController() == PC);
	bReady &= TestTrue(TEXT("fixture camera is possessed and is the view target"),
		PC->GetPawn() == Camera && PC->GetViewTarget() == Camera);
	bReady &= TestTrue(TEXT("fixture hero is selected as the steering leader"), PC->DirectLeader() == Hero);
	bReady &= TestTrue(TEXT("fixture gamepad is driving"), Pad->Driving());
	bReady &= TestTrue(TEXT("fixture accepts direct and tactical world control"), PC->DirectUsable());
	bReady &= TestTrue(TEXT("fixture gamepad accepts field commands"), Pad->Field());
	bReady &= TestFalse(TEXT("fixture gamepad is in stick mode"), PC->GamepadPointer());
	if (!bReady) return false;
	// Without a viewport point to sample, UpdateGameCursor would choose the
	// system arrow. The field still owns cursor visibility before the next tick.
	PC->bShowMouseCursor = true;
	PC->CurrentMouseCursor = EMouseCursor::Default;
	TestTrue(TEXT("tactical stick mode hides the viewport cursor immediately"), PC->GetMouseCursor() == EMouseCursor::None);
	PC->bGamepadPointer = true;
	TestTrue(TEXT("pad pointer mode immediately restores the viewport cursor"), PC->GetMouseCursor() == EMouseCursor::Default);
	PC->bGamepadPointer = false;
	Pad->State.driving = false;
	TestTrue(TEXT("switching to the mouse also restores it"), PC->GetMouseCursor() == EMouseCursor::Default);
	Pad->State.driving = true;
	TArray<FString> Labels, Commands;
	TArray<int32> Indices;
	TArray<AEIPlayerController::FPadEntryInfo> Entries;
	PC->GamepadEntries(TEXT("context"), 0, Labels, Commands, Indices, &Entries);
	TestEqual(TEXT("ground ring opens on Move in a village"), PC->PadWheelPreselect, 0);
	TestTrue(TEXT("a village permits ordinary ground movement and disables swarm"), Entries.Num() == 4
		&& Entries[0].bEnabled && Entries[1].bEnabled && Entries[2].bEnabled && !Entries[3].bEnabled);
	Labels.Reset(); Commands.Reset(); Indices.Reset(); Entries.Reset();
	PC->GamepadEntries(TEXT("gait"), 0, Labels, Commands, Indices, &Entries);
	TestTrue(TEXT("the village gait wheel enables only run and walk"), Entries.Num() == 4
		&& Entries[0].bEnabled && Entries[1].bEnabled && !Entries[2].bEnabled && !Entries[3].bEnabled);
	if (!TestTrue(TEXT("fixture script initializes a real zone gate"), Script->Start(Map, {Hero}, {Hero}))) return false;

	const int32 OriginalAuto = EIOptions::Get("auto_exit");
	ON_SCOPE_EXIT { EIOptions::Set("auto_exit", OriginalAuto); };
	if (!TestTrue(TEXT("Auto Exit explicitly off"), EIOptions::Set("auto_exit", 0)
		&& EIOptions::Get("auto_exit") == 0)) return false;
	const std::string Gate = EILmp::ExitVar(World, Day->Zone.exits[0].to);
	const auto Place = [&](const FVector& At)
	{
		Hero->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
	};
	const auto Check = [&]
	{
		PC->TickExits(1.0f);
	};
	const auto Reset = [&]
	{
		PC->GamepadStopSteering();
		AI->ScriptStop();
		Pad->State.axes[0] = {};
		PC->DirectMode = 1;
		PC->ExitState = {};
		PC->ExitsLeft = 0;
		Mode->PendingTravelTo.Empty();
		Mode->PendingTravelEntrance = 0;
		Script->SetVar(Gate, 0.0f);
		Place(Approach);
		Check();  // observe a fresh world from outside the removal rectangle
	};
	const auto Steer = [&](float Yaw)
	{
		Camera->SetYaw(Yaw);
		Pad->State.axes[0] = {0, -1};
		PC->GamepadStep(*Pad, 0.02f);
	};
	const auto CheckTravel = [&](const TCHAR* Case)
	{
		TestEqual(FString(Case) + TEXT(" queues the authored destination"), Mode->PendingTravelTo, FString(TEXT("gz1g_bz1g")));
		TestEqual(FString(Case) + TEXT(" queues entrance 1"), Mode->PendingTravelEntrance, 1);
		TestEqual(FString(Case) + TEXT(" fires exactly one departure"), PC->ExitsLeft, 1);
		Mode->PendingTravelTo.Empty();
		Check();
		TestEqual(FString(Case) + TEXT(" does not repeat departure"), PC->ExitsLeft, 1);
	};

	Reset();
	// Sample the same hold while a second selected unit receives its own order.
	auto* Companion = World->SpawnActor<AEIUnit>();
	auto* Follower = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("selected companion and its native AI"), Companion && Follower)) return false;
	Companion->SetActorLocation(Approach + FVector(200, 0, 0));
	Companion->bPlayerUnit = true;
	Companion->HP = 100;
	Follower->Possess(Companion);
	PC->Selected.Add(Companion);
	Steer(-90);
	TestTrue(TEXT("steering starts the companion following"), Follower->PartyLeaderUnit() == Hero);
	// ONE-e3fb252: the stick's walk takes the camera to its leader once, and only in the modern style with cam_follow on
	// (pad_field.gd). Before, the host's camera was locked to the walker on every issue, in every style.
	{
		const int32 OldStyle = EIOptions::Get("camera_style"), OldFollow = EIOptions::Get("cam_follow");
		ON_SCOPE_EXIT { EIOptions::Set("camera_style", OldStyle); EIOptions::Set("cam_follow", OldFollow); };
		const FVector CameraAt = Camera->GetActorLocation();
		for (const int32 Case : {0, 1, 2})  // the original's camera; modern without following; modern with it
		{
			PC->GamepadStopSteering();
			Camera->Follow(nullptr);
			EIOptions::Set("camera_style", Case > 0 ? 1 : 0);
			EIOptions::Set("cam_follow", Case == 1 ? 0 : 1);
			const FVector Away = Hero->GetActorLocation() + FVector(900, 700, 400);
			Camera->SetActorLocation(Away);
			PC->GamepadStep(*Pad, 0.01f);
			TestFalse(FString::Printf(TEXT("camera case %d: the stick's walk does not lock the camera to the walker"), Case), Camera->IsFollowing());
			const FVector Expected = Case == 2 ? Hero->GetActorLocation() : Away;
			TestTrue(FString::Printf(TEXT("camera case %d: %s"), Case, Case == 2 ? TEXT("it is centred on the walker") : TEXT("it stays where the player left it")),
				FVector::Dist2D(Camera->GetActorLocation(), Expected) < 1.0);
			Camera->SetActorLocation(Away);
			Camera->SetYaw(0);
			PC->GamepadStep(*Pad, 0.01f);
			Camera->SetYaw(-90);
			PC->GamepadStep(*Pad, 0.01f);
			TestTrue(FString::Printf(TEXT("camera case %d: a turned walk leaves the camera alone"), Case),
				!Camera->IsFollowing() && FVector::Dist2D(Camera->GetActorLocation(), Away) < 1.0);
		}
		Camera->SetActorLocation(CameraAt);
	}
	Follower->OrderMove(Approach + FVector(400, 0, 0), false);
	const uint32 BeforeTurn = AI->MoveOrderSerial();
	Camera->SetYaw(0);
	PC->GamepadStep(*Pad, 0.01f);
	TestTrue(TEXT("turning inside the 200 ms interval issues the new heading immediately"),
		AI->MoveOrderSerial() == BeforeTurn + 1);
	FPlatformProcess::Sleep(.22f);
	PC->GamepadStep(*Pad, 0.01f);
	TestNull(TEXT("holding the stick preserves the companion's replacement order"), Follower->PartyLeaderUnit());
	PC->GamepadStopSteering();
	const uint32 BeforeRestart = AI->MoveOrderSerial();
	PC->GamepadStep(*Pad, 0.01f);
	TestTrue(TEXT("restarting the stick immediately starts a new gesture"),
		AI->MoveOrderSerial() == BeforeRestart + 1 && Follower->PartyLeaderUnit() == Hero);
	auto* Enemy = World->SpawnActor<AEIUnit>();
	if (!TestNotNull(TEXT("companion's attack target"), Enemy)) return false;
	Enemy->HP = 100;
	Follower->OrderAttack(Enemy);
	TestTrue(TEXT("companion has accepted an attack during the new hold"), Follower->ActTarget() == Enemy);
	Camera->SetYaw(90);
	PC->GamepadStep(*Pad, 0.01f);
	TestTrue(TEXT("steering the leader preserves that attack"), Follower->ActTarget() == Enemy);
	PC->Selected.Remove(Companion);

    Reset();
    Steer(-90);
    const FVector LocalGoal = AI->ScriptMoveGoal();
    Reset();
    ei::coop::Command Walk;
    Walk.action = ei::coop::Action::PadWalk;
    Walk.y = 1;
    ei::coop::Command Effective = Walk;
    EICoopCommand::Execute(*Mode, *Hero, nullptr, Walk, true, &Effective);
    TestTrue(TEXT("remote stick resolves the same native grid goal as the local stick"),
        AI->OrdinaryMoveRequest().IsValid() && AI->ScriptMoveGoal().Equals(LocalGoal, 1) &&
        Effective.action == ei::coop::Action::Move);
    ei::coop::Command Release;
    Release.action = ei::coop::Action::PadRelease;
    EICoopCommand::Execute(*Mode, *Hero, nullptr, Release);
    TestFalse(TEXT("guest release stops its own grid route"), AI->OrdinaryMoveRequest().IsValid());
    EICoopCommand::Execute(*Mode, *Hero, nullptr, Walk);
    AI->OrderMove(LocalGoal + FVector(0, 75, 0), false);
    const uint32 Replacement = AI->MoveOrderSerial();
    EICoopCommand::Execute(*Mode, *Hero, nullptr, Release);
    TestTrue(TEXT("guest release preserves a later field move"), AI->OnPlainMove() && AI->MoveOrderSerial() == Replacement);
    Pad->PadTargetDue = 0;
    TestTrue(TEXT("soft-target scans use wall time at either game speed"),
        Pad->TargetRefreshDue(4) && !Pad->TargetRefreshDue(4.10) && Pad->TargetRefreshDue(4.13));
    Pad->PadTargetDue = TNumericLimits<double>::Max();

	Reset();
	// A HideObject between the last stick sample and its release must not strand a walk.
	// Exercise the guest's ownership and gameplay gates before executing the real grid order.
	{
		const ei::coop::Manifest Manifest{4, "campaign", "pad-release", "pad-release"};
		ei::coop::Authority Core(Manifest);
		if (!TestTrue(TEXT("the guest is admitted to this village"),
			Core.begin_world(1, "bz1g", {0, 0, 80, 80}) && Core.admit(5, 1, Manifest) && Core.baseline_ready(5, 1))) return false;
		Core.allow_world_commands();
		Core.grant(2, 1);
		uint64 Sequence = 0;
		const auto Submit = [&](ei::coop::Command Request)
		{
			const bool Previous = EICoopSessionIdentity::MenuSession();
			EICoopSessionIdentity::SetMenuSession(true);
			ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(Previous); };
			Request.actor = 2;
			return Core.receive(5, {++Sequence, 1, "bz1g", Request},
				[&](ei::coop::Player, const ei::coop::Command& Command)
				{
					return EICoopCommand::CanExecute(*Mode, Hero, nullptr, Command);
				},
				[&](ei::coop::Player Owner, const ei::coop::Command& Command)
				{
					EICoopCommand::Execute(*Mode, *Hero, nullptr, Command, true, nullptr, Owner);
				});
		};
		for (const int32 Case : {0, 1, 2, 3})
			for (const bool bReplace : {false, true})
			{
				const bool bGuest = (Case & 1) != 0, bEnding = Case >= 2;
				Reset();
				const FString Seat = FString(bGuest ? TEXT("guest ") : TEXT("host ")) + (bEnding ? TEXT("ending: ") : TEXT("hidden: "));
				if (bGuest) TestTrue(Seat + TEXT("an owned stick request is accepted"), Submit(Walk).applied == 1);
				else Steer(-90);
				if (!TestTrue(Seat + TEXT("the stick is walking"), AI->StickWalking() && AI->OrdinaryMoveRequest().IsValid())) return false;
				if (bReplace) AI->OrderMove(LocalGoal + FVector(0, 75, 0), false);
				const uint32 Before = AI->MoveOrderSerial();
				TGuardValue<bool> End(Mode->bEnding, bEnding);
				Hero->SetScriptHidden(!bEnding);
				if (bGuest)
				{
					TestTrue(Seat + TEXT("the hold still blocks a new walk"), Submit(Walk).applied == 0);
					Core.grant(2, 0);
					const auto Foreign = Submit(Release);
					TestTrue(Seat + TEXT("another owner's release is refused"),
						Foreign.rejected.size() == 1 && Foreign.rejected.front() == ei::coop::Reject::Ownership
						&& AI->MoveOrderSerial() == Before && AI->OnPlainMove());
					Core.grant(2, 1);
					TestTrue(Seat + TEXT("release is admitted for the owner"), Submit(Release).applied == 1);
				}
				else
				{
					Pad->State.axes[0] = {};
					PC->GamepadStep(*Pad, 0.02f);
				}
				Hero->SetScriptHidden(false);
				if (bReplace)
					TestTrue(Seat + TEXT("the later ground order survives release"), AI->OnPlainMove()
						&& AI->MoveOrderSerial() == Before && AI->OrdinaryMoveRequest().IsValid());
				else
					TestTrue(Seat + TEXT("release under a hold ends the walk"), !AI->StickWalking()
						&& !AI->OnPlainMove() && !AI->OrdinaryMoveRequest().IsValid());
			}
	}
	Reset();
	Steer(-90);
	TestTrue(TEXT("interior stick still submits a normal route to its requested goal"),
		AI->OrdinaryMoveRequest().IsValid() && FVector::Dist2D(AI->ScriptMoveGoal(), FVector(5925, -4980, 90)) < 1.0);
	Place(Inside);
	Check();
	TestFalse(TEXT("an interior stick order does not grant exit intent"), Mode->HasPendingTravel());

	Reset();
	Steer(90);
	if (!TestTrue(TEXT("tactical stick submits an ordinary Grid route beyond the circle into the open exit"),
		AI->OrdinaryMoveRequest().IsValid() && PC->OpenExitAt(AI->ScriptMoveGoal()) == 0)) return false;
	TestEqual(TEXT("tactical movement has no pointer exit arm with Auto Exit off"), PC->ExitState.armed, -1);
	Check();
	TestFalse(TEXT("approach alone does not depart"), Mode->HasPendingTravel());
	// Complete the real native request at its destination without depending on
	// movement interpolation or a rendered frame between the two checks.
	Place(AI->ScriptMoveGoal());
	Path->FinishGridMove(true);
	TestTrue(TEXT("ordinary route can complete between periodic exit checks"), AI->IsIdle());
	Check();
	CheckTravel(TEXT("tactical corridor arrival"));

	// The AI can renew a route before the next stick repeat. The original held gesture
	// still owns that order after it finishes between periodic exit checks.
	Reset();
	Steer(90);
	const uint32 FirstWalk = AI->MoveOrderSerial();
	Place(AI->PadWalkGoal - AI->PadWalkDirection * 140.0);
	if (!TestTrue(TEXT("the walk is near its first goal and still outside"), PC->ExitAtPoint(Hero->GetActorLocation()) < 0
		&& AI->StickWalking())) return false;
	AI->PadWalkTick(Hero);
	if (!TestTrue(TEXT("the held stick re-aims into the open exit"), AI->MoveOrderSerial() != FirstWalk
		&& AI->StickWalking() && PC->OpenExitAt(AI->ScriptMoveGoal()) == 0)) return false;
	Place(AI->ScriptMoveGoal());
	Path->FinishGridMove(true);
	Check();
	CheckTravel(TEXT("re-aimed tactical corridor arrival"));

	Reset();
	Steer(90);
	Pad->State.axes[0] = {};
	PC->GamepadStep(*Pad, 0.02f);
	TestFalse(TEXT("releasing the stick stops its own route"), AI->OrdinaryMoveRequest().IsValid());
	Place(Inside);
	Check();
	TestFalse(TEXT("released stick leaves no exit intent"), Mode->HasPendingTravel());

	Reset();
	Steer(90);
	PC->GamepadAction(TEXT("cancel"), 0);
	TestFalse(TEXT("cancel stops the route while the stick is still held"), AI->OrdinaryMoveRequest().IsValid());
	Place(Inside);
	Check();
	TestFalse(TEXT("cancelled stick leaves no exit intent"), Mode->HasPendingTravel());

	Reset();
	Steer(90);
	PC->OrderMove(Inside, false, true);
	TestEqual(TEXT("deliberate pointer exit click arms the first exit"), PC->ExitState.armed, 0);
	Pad->State.axes[0] = {};
	PC->GamepadStep(*Pad, 0.02f);
	TestTrue(TEXT("releasing the superseded stick preserves the newer pointer route"),
		AI->OrdinaryMoveRequest().IsValid());
	TestEqual(TEXT("releasing the superseded stick preserves the pointer arm"), PC->ExitState.armed, 0);
	Place(Inside);
	Check();
	CheckTravel(TEXT("pointer arrival"));

	Reset();
	PC->OrderMove(Inside, false, true);
	Steer(-90);
	TestEqual(TEXT("a new interior stick order replaces a previous pointer arm"), PC->ExitState.armed, -1);
	Place(Inside);
	Check();
	TestFalse(TEXT("superseded pointer arm does not leak into interior movement"), Mode->HasPendingTravel());

	Reset();
	PC->DirectMode = 2;
	Steer(90);
	TestTrue(TEXT("direct mode consumes the stick as steering rather than a path order"),
		PC->PadMoveInput.Y > 0.99 && !AI->OrdinaryMoveRequest().IsValid());
	Place(Inside);
	Check();
	CheckTravel(TEXT("direct steering arrival"));

	Reset();
	Script->SetVar(Gate, 1.0f);
	if (!TestTrue(TEXT("story closes the authored exit without removing its rectangle"),
		PC->ExitAtPoint(Inside) == 0 && PC->OpenExitAt(Inside) < 0)) return false;
	Steer(90);
	const FVector ClosedGoal = AI->ScriptMoveGoal();
	TestTrue(TEXT("closed exit keeps the tactical goal in the village circle"),
		FVector2D(ClosedGoal.X - 6600, ClosedGoal.Y + 6600).Size() <= 2000.1);
	Place(Inside);
	Check();
	TestFalse(TEXT("a closed exit refuses tactical arrival"), Mode->HasPendingTravel());

    Reset();
    PC->SelectOnly(Hero);
    const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(WasMenuSession); };
    const auto CompareMove = [&](const TCHAR* Label, const FVector& Point, bool ExpectClamped, int ExitIndex = -1)
    {
        AI->ScriptStop();
        PC->OrderMove(Point, false, true);
        const FVector Local = AI->ScriptMoveGoal();
        TestTrue(FString(Label) + TEXT(" local move accepted"), AI->OrdinaryMoveRequest().IsValid());
        TestEqual(FString(Label) + TEXT(" local boundary applied"), FVector::Dist2D(Local, Point) > 1, ExpectClamped);
        ei::coop::Command Move;
        Move.action = ei::coop::Action::Move;
        Move.x = Point.X / 100.;
        Move.y = -Point.Y / 100.;
        Move.aim = ExitIndex;
        for (bool NativeAuthority : {false, true})
        {
            AI->ScriptStop();
            if (NativeAuthority) World->RemoveController(PC);
            auto Effective = Move;
            EICoopCommand::Execute(*Mode, *Hero, nullptr, Move, false, &Effective);
            if (NativeAuthority) World->AddController(PC);
            const FString Case = FString(Label) + (NativeAuthority ? TEXT(" native authority") : TEXT(" menu authority"));
            TestTrue(Case + TEXT(" order path ends at the accepted point"),
                FVector::Dist2D(FVector(Effective.x*100., -Effective.y*100., 0), Local) < 1);
            TestTrue(Case + TEXT(" guest move accepted"), AI->OrdinaryMoveRequest().IsValid());
            TestTrue(Case + TEXT(" guest route ends at the host destination"), FVector::Dist2D(AI->ScriptMoveGoal(), Local) < 1);
        }
    };

	// An exit at the actor's feet must arm without discarding its current route. Exercise the same
	// contact as an ordinary pointer order, an E/A interaction and a delivered guest order.
	for (const int32 Case : {0, 1, 2})
	{
		Reset();
		Place(Inside);
		AI->OrderMove(Approach, false);
		const FString Label = Case == 0 ? TEXT("pointer: ") : Case == 1 ? TEXT("interact: ") : TEXT("guest: ");
		const uint32 Existing = AI->MoveOrderSerial();
		const auto Request = AI->OrdinaryMoveRequest();
		if (!TestTrue(Label + TEXT("a route is active while inside"), Request.IsValid() && PC->OpenExitAt(Hero->FeetLocation()) == 0)) return false;
		if (Case == 0)
			TestTrue(Label + TEXT("the tagged click is accepted"), PC->OrderMove(Inside, false, true));
		else if (Case == 1)
		{
			PC->DirectUnit = Hero;
			TestFalse(Label + TEXT("a different exit cannot use this point"), PC->SeatInteractExit(1, Inside));
			TestTrue(Label + TEXT("the actual exit is accepted"), PC->SeatInteractExit(0, Inside));
			PC->DirectUnit.Reset();
		}
		else
		{
			ei::coop::Command Move;
			Move.action = ei::coop::Action::Move;
			Move.x = Inside.X / 100.;
			Move.y = -Inside.Y / 100.;
			Move.aim = 0;
			TestTrue(Label + TEXT("authority accepts contact"), EICoopCommand::CanExecute(*Mode, Hero, nullptr, Move));
			EICoopCommand::Execute(*Mode, *Hero, nullptr, Move, false);
		}
		TestTrue(Label + TEXT("arming the exit preserves the running route"),
			AI->MoveOrderSerial() == Existing && AI->OrdinaryMoveRequest() == Request);
		if (Case != 2) TestEqual(Label + TEXT("contact arms the exit"), PC->ExitState.armed, 0);
	}
	Reset();
    CompareMove(TEXT("Open exit"), Inside, false, 0);
    Script->SetVar(Gate, 1.f);
    CompareMove(TEXT("Closed exit"), Inside, true);
    Day->Zone.id = "bz1h";
    const FVector Outside(5500, -4500, Approach.Z);
    Script->SetVar("bz1h_night", 1.f);
    CompareMove(TEXT("Before the pen escape"), Outside, true);
    Script->SetVar("bz1h_night", 2.f);
    CompareMove(TEXT("After the pen escape"), Outside, false);
    return !HasAnyErrors();
}
#endif
