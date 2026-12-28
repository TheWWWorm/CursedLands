#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "Misc/ScopeExit.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIGodotImport.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/DamageEvents.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"

namespace
{
struct FNpcSaveWorld
{
	UWorld* World = nullptr;
	UEIScriptSubsystem* Script = nullptr;
	TArray<AEIUnit*> Actors;

	~FNpcSaveWorld() { if (World) World->DestroyWorld(false); }

	bool Setup(int64 LeaderId, UGameInstance* Game = nullptr, const char* ScriptText = "WorldScript()")
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return false;
		if (Game) World->SetGameInstance(Game);
		AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
		Script = World->GetSubsystem<UEIScriptSubsystem>();
		if (!Map || !Script) return false;
		ei::Bytes Header(38, 0);
		auto Put = [&Header](int At, uint32 Value)
		{
			for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
		};
		Put(0, ei::Terrain::MP_MAGIC);
		Put(8, 2);
		Put(12, 2);
		Put(16, 2);
		Put(20, 256);
		Put(28, 64);
		ei::Mob Mob;
		Mob.scriptText = ScriptText;
		Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
		TArray<AEIUnit*> Npcs, Party;
		for (int32 I = 0; I < 7; ++I)
		{
			const FTransform At(FVector(1000 * I, 0, 200));
			AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Map, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
			if (!Unit || !AI) return false;
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(At);
			Unit->bPlayerUnit = I == 5;
			Unit->ScriptId = Unit->bPlayerUnit ? LeaderId : 101 + I;
			Unit->SpawnIndex = Unit->bPlayerUnit ? -1 : I;
			AI->Possess(Unit);
			AI->Configure(1, 500.0f, FVector::ZeroVector);
			AI->SetMotivations(1, 0, Unit->bPlayerUnit);
			Actors.Add(Unit);
			(Unit->bPlayerUnit ? Party : Npcs).Add(Unit);
		}
		return Script->Start(Map, Npcs, Party);
	}

	AEIUnitAI* AI(int32 Index) const { return CastChecked<AEIUnitAI>(Actors[Index]->GetController()); }
};

UEISaveGame* RoundTrip(UEISaveGame* Save)
{
	TArray<uint8> Bytes;
	return UGameplayStatics::SaveGameToMemory(Save, Bytes)
		? Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes)) : nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIImportedStoryOrdersTest, "CursedLands.GodotImport.StoryOrderWait",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIImportedStoryOrdersTest::RunTest(const FString& Parameters)
{
	using namespace ei::godotimport;
	const char* Source = R"(
WorldScript(
    SleepUntilIdle(GetObject(102))
    GSSetVar(0,"t.imported.resume",1)
)
)";
	FNpcSaveWorld Loaded;
	if (!TestTrue(TEXT("script world and exact restored actors"), Loaded.Setup(106, nullptr, Source))) return false;
	Archive A;
	A.campaignId = "cursed_lands";
	A.current.id = "gz1g";
	A.current.map = "zone1";
	A.current.mob = "zone1";
	A.current.scriptState = true;
	ScriptThread Thread;
	Thread.name = "WorldScript";
	Thread.waitUnit = 102;
	Thread.frames.push_back({1});
	A.current.threads.push_back(Thread);
	StoryCommand Move;
	Move.kind = StoryCommandKind::Move;
	Move.actor = 102;
	Move.x = 25.0f;
	Move.y = 5.0f;
	Move.run = true;
	StoryCommand Turn;
	Turn.kind = StoryCommandKind::Turn;
	Turn.actor = 102;
	Turn.yaw = -90.0f;
	StoryCommand Follow;
	Follow.kind = StoryCommandKind::Follow;
	Follow.actor = 103;
	Follow.target = 104;
	StoryCommand Absent = Move;
	Absent.actor = 999999;
	A.current.storyOrders = {Move, Turn, Follow, Absent};

	UEISaveGame* Save = NewObject<UEISaveGame>();
	EIGodotImport::FillSave(*Save, A, FString());
	const UEISaveGame* Disk = RoundTrip(Save);
	if (!TestTrue(TEXT("Godot import survives the native archive"), Disk && Disk->ScriptThreads.Num() == 1)) return false;
	if (!TestTrue(TEXT("the imported continuation binds on the real VM"), Loaded.Script->RestoreThreads(*Disk))) return false;
	TestEqual(TEXT("the expected wait instance restored"), Loaded.Script->ThreadsRestored, 1);
	TestEqual(TEXT("a missing saved actor is skipped while existing actors are bound"), Loaded.Script->OrdersRestored, 2);
	AEIUnit* Walker = Loaded.Actors[1];
	Walker->HoldActionAtLeast(0.5f);
	Loaded.Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("the imported approach still owns the wait while action-locked"), Loaded.Script->IsScriptBusy(Walker));
	TestEqual(TEXT("SleepUntilIdle does not run the body while the move is queued"), Loaded.Script->Var("t.imported.resume"), 0.0f);
	TestTrue(TEXT("the imported Follow reuses the exact saved leader"), Loaded.AI(2)->CalmLeader() == Loaded.Actors[3]);

	UEISaveGame* Resave = NewObject<UEISaveGame>();
	Loaded.Script->SaveThreads(*Resave);
	const UEISaveGame* Reload = RoundTrip(Resave);
	if (TestNotNull(TEXT("native resave with queued imports"), Reload))
	{
		const FEISavedScriptOrder* Queue = Reload->ScriptOrders.FindByPredicate([](const auto& Row) { return Row.Unit == 102; });
		TestTrue(TEXT("native resave keeps both pending steps in order"), Queue && Queue->Steps.Num() == 2 &&
			!Queue->Steps[0].bTurn && Queue->Steps[1].bTurn && Queue->Steps[1].Yaw == -90.0f);
		const FEISavedScriptOrder* Follower = Reload->ScriptOrders.FindByPredicate([](const auto& Row) { return Row.Unit == 103; });
		TestTrue(TEXT("native resave keeps the active imported Follow"), Follower && Follower->Steps.Num() == 1 &&
			!Follower->Steps[0].bTurn && Follower->Target == 104);
	}

	// A supported command whose still-present actor cannot run it must not
	// silently release the dependent thread.
	FNpcSaveWorld Invalid;
	if (!TestTrue(TEXT("second native restore world"), Invalid.Setup(106, nullptr, Source))) return false;
	Invalid.AI(1)->UnPossess();
	TestFalse(TEXT("live wait actor without a controller refuses restore"), Invalid.Script->RestoreThreads(*Disk));
	TestTrue(TEXT("unrepresentable imported story command fails closed"), Invalid.Script->SceneRestoreFailed());

	// StartPlay begins with authored IDs, then loads exact saved IDs before
	// the first VM tick. A pre-snapshot ById lookup cannot bind this wait's actor.
	FNpcSaveWorld Rebound;
	if (!TestTrue(TEXT("authored actor exists before snapshot identity restore"), Rebound.Setup(106, nullptr, Source))) return false;
	UEISaveGame* ReboundSave = NewObject<UEISaveGame>();
	ReboundSave->bScriptState = true;
	FEIScriptThread& Wait = ReboundSave->ScriptThreads.Add_GetRef(Disk->ScriptThreads[0]);
	AEIUnit* ReboundWalker = Rebound.Actors[1];
	AEIUnit* TemporaryHolder = Rebound.Actors[3];
	const int64 SavedWalkerId = TemporaryHolder->ScriptId;
	Wait.WaitUnit = SavedWalkerId;
	FEISavedScriptOrder& Queue = ReboundSave->ScriptOrders.Add_GetRef(Disk->ScriptOrders[0]);
	Queue.Unit = SavedWalkerId;
	if (!TestTrue(TEXT("VM loads before actor identities are replaced"), Rebound.Script->RestoreThreads(*ReboundSave, true))) return false;
	TestEqual(TEXT("no story order is installed under an authored fallback"), Rebound.Script->OrdersRestored, 0);
	FEISavedUnit WalkerIdentity;
	WalkerIdentity.bHasScriptIdentity = true;
	WalkerIdentity.ScriptIdentity = SavedWalkerId;
	WalkerIdentity.ScriptIdentitySpawnIndex = ReboundWalker->SpawnIndex;
	FEISavedUnit OtherIdentity;
	OtherIdentity.bHasScriptIdentity = true;
	OtherIdentity.ScriptIdentity = ReboundWalker->ScriptId;
	OtherIdentity.ScriptIdentitySpawnIndex = TemporaryHolder->SpawnIndex;
	if (!TestTrue(TEXT("snapshot swaps the temporary identities for the saved holders"),
		Rebound.Script->RestoreUnitIdentities({{ReboundWalker, &WalkerIdentity}, {TemporaryHolder, &OtherIdentity}}))) return false;
	if (!TestTrue(TEXT("story orders attach after snapshot rebind"), Rebound.Script->RestoreScriptOrders(*ReboundSave))) return false;
	ReboundWalker->HoldActionAtLeast(0.5f);
	TemporaryHolder->HoldActionAtLeast(0.5f);
	Rebound.Script->Tick(ei::play::LogicTick);
	TestFalse(TEXT("the temporary old-ID holder cannot inherit the order"), Rebound.Script->IsScriptBusy(TemporaryHolder));
	TestTrue(TEXT("the rebound actor still owns its imported order"), Rebound.Script->IsScriptBusy(ReboundWalker));
	TestEqual(TEXT("the rebound wait does not run early"), Rebound.Script->Var("t.imported.resume"), 0.0f);

	Walker->HoldActionAtMost(0.0f);
	Loaded.Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("the move dispatch reaches the original goal coordinates"), FVector::Dist2D(
		Loaded.AI(1)->ScriptMoveGoal(), FVector(2500.0, -500.0, 0.0)) < 1.0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIImportedStoryAttackWaitTest, "CursedLands.GodotImport.StoryAttackCastWait",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIImportedStoryAttackWaitTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const auto& Context : GEngine->GetWorldContexts())
			if (const auto* Data = UEIGameDataSubsystem::Get(Context.World());
				Data && Data->IsOpen() && UEIGameDataSubsystem::Db(Context.World()) && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("stock campaign spell data"), Game)) return false;
	using namespace ei::godotimport;
	const char* Source = R"(
WorldScript(
    SleepUntilIdle(GetObject(102))
    GSSetVar(0,"t.imported.attack_resume",1)
)
)";
	for (bool bReplaceAttack : {false, true})
	{
		FNpcSaveWorld World;
		if (!TestTrue(TEXT("isolated VM and AI fixture"), World.Setup(106, Game, Source))) return false;
		AEIUnit* Caster = World.Actors[1];
		AEIUnit* Enemy = World.Actors[3];
		AEIUnitAI* AI = World.AI(1);
		Caster->Body.empty = true;
		Caster->Stats.MaxHP = 100.0f;
		Caster->HP = 40.0f;
		Caster->Stats.MaxMana = Caster->Mana = 200.0f;
		Caster->Stats.WeaponTypeId = 16; // stock spell-only option setup
		Caster->Stats.ProtoSpells = {TEXT("healing")};
		AI->Motivations().fight = true;
		AI->ResetAiOptions();
		if (!TestTrue(TEXT("stock Healing is an eligible NPC spell"), AI->HasAiSpells())) return false;

		Archive A;
		A.campaignId = "cursed_lands";
		A.current.id = "gz1g";
		A.current.map = "zone1";
		A.current.mob = "zone1";
		A.current.scriptState = true;
		ScriptThread Thread;
		Thread.name = "WorldScript";
		Thread.waitUnit = Caster->ScriptId;
		Thread.frames.push_back({1});
		A.current.threads.push_back(Thread);
		StoryCommand Attack;
		Attack.kind = StoryCommandKind::Attack;
		Attack.actor = Caster->ScriptId;
		Attack.target = Enemy->ScriptId;
		A.current.storyOrders.push_back(Attack);
		UEISaveGame* Save = NewObject<UEISaveGame>();
		EIGodotImport::FillSave(*Save, A, FString());
		if (!TestTrue(TEXT("restores the imported attack and wait"), World.Script->RestoreThreads(*Save))) return false;
		World.Script->Tick(ei::play::LogicTick);
		if (!TestTrue(TEXT("the imported order owns the exact fighting target"),
			AI->CurrentTarget() == Enemy && World.Script->IsScriptBusy(Caster))) return false;
		if (bReplaceAttack) AI->OrderAttack(Enemy); // same actor, different explicit attack
		static_cast<AActor&>(*AI).Tick(ei::play::LogicTick);
		if (!TestTrue(TEXT("production fight tick casts on self, not on the fight target"),
			AI->IsCasting() && AI->ActTarget() == Caster)) return false;
		World.Script->Tick(ei::play::LogicTick);
		TestEqual(TEXT("only the same imported attack owns the combat cast wait"), World.Script->IsScriptBusy(Caster), !bReplaceAttack);
		TestEqual(TEXT("the actual VM advances only for a replacement attack"),
			World.Script->Var("t.imported.attack_resume"), bReplaceAttack ? 1.0f : 0.0f);
		if (!bReplaceAttack)
		{
			AI->OrderCast(TEXT("healing"), Caster, Caster->GetActorLocation());
			World.Script->Tick(ei::play::LogicTick);
			TestTrue(TEXT("manual same-spell replacement keeps casting but releases the imported attack wait"),
				AI->IsCasting() && !World.Script->IsScriptBusy(Caster));
			TestEqual(TEXT("the released wait resumes its actual body"), World.Script->Var("t.imported.attack_resume"), 1.0f);
		}
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIImportedTerminalOrderTest, "CursedLands.GodotImport.StoryTerminalOrder",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIImportedTerminalOrderTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const auto& Context : GEngine->GetWorldContexts())
			if (const auto* Data = UEIGameDataSubsystem::Get(Context.World());
				Data && Data->IsOpen() && UEIGameDataSubsystem::Db(Context.World()) && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("stock campaign spell data"), Game)) return false;
	using namespace ei::godotimport;
	const char* Source = R"(
WorldScript(
    SleepUntilIdle(GetObject(102))
    GSSetVar(0,"t.imported.finished",1)
)
)";
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("isolated script world and native caster"), World.Setup(106, Game, Source))) return false;
	AEIUnit* Caster = World.Actors[1];
	AEIUnitAI* AI = World.AI(1);
	Caster->Stats.MaxMana = Caster->Mana = 200.0f;
	Archive A;
	A.campaignId = "cursed_lands";
	A.current.id = "gz1g";
	A.current.map = "zone1";
	A.current.mob = "zone1";
	A.current.scriptState = true;
	ScriptThread Thread;
	Thread.name = "WorldScript";
	Thread.waitUnit = Caster->ScriptId;
	Thread.frames.push_back({1});
	A.current.threads.push_back(Thread);
	StoryCommand Cast;
	Cast.kind = StoryCommandKind::Cast;
	Cast.actor = Cast.target = Caster->ScriptId;
	Cast.name = "healing";
	A.current.storyOrders.push_back(Cast);
	UEISaveGame* Save = NewObject<UEISaveGame>();
	EIGodotImport::FillSave(*Save, A, FString());
	if (!TestTrue(TEXT("restores the cast and waiting VM"), World.Script->RestoreThreads(*Save))) return false;
	World.Script->Tick(ei::play::LogicTick);
	if (!TestTrue(TEXT("the imported cast is active without queued steps"),
		AI->IsCasting() && World.Script->IsScriptBusy(Caster))) return false;
	if (!TestTrue(TEXT("Run retains the script's gait row"), World.Script->RunSnippet(TEXT("Run(GetObject(102))")))) return false;
	World.Script->Tick(ei::play::LogicTick);
	UEISaveGame* BeforeStop = NewObject<UEISaveGame>();
	World.Script->SaveThreads(*BeforeStop);
	if (!TestTrue(TEXT("active archive has the persistent gait flag"), BeforeStop->ScriptOrders.Num() == 1 &&
		BeforeStop->ScriptOrders[0].bRun && BeforeStop->ScriptOrders[0].Steps.Num() == 1)) return false;

	AI->ScriptStop();
	World.Script->Tick(ei::play::LogicTick);
	TestEqual(TEXT("the completed imported wait resumes once"), World.Script->Var("t.imported.finished"), 1.0f);
	TestTrue(TEXT("terminal cleanup preserves the script's running gait"), Caster->bGaitRun);
	AI->OrderCast(TEXT("healing"), Caster, Caster->GetActorLocation());
	if (!TestTrue(TEXT("a later manual same-spell cast was admitted"), AI->IsCasting())) return false;
	TestFalse(TEXT("a completed imported cast cannot reactivate its script wait"), World.Script->IsScriptBusy(Caster));
	if (!TestTrue(TEXT("a later independent wait starts"), World.Script->RunSnippet(TEXT(
		"SleepUntilIdle(GetObject(102))\nGSSetVar(0,\"t.imported.second\",1)")))) return false;
	World.Script->Tick(ei::play::LogicTick);
	TestEqual(TEXT("the later VM body is not blocked by the obsolete import"), World.Script->Var("t.imported.second"), 1.0f);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIImportedCastOwnershipTest, "CursedLands.GodotImport.StoryCastOwnership",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIImportedCastOwnershipTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const auto& Context : GEngine->GetWorldContexts())
			if (const auto* Data = UEIGameDataSubsystem::Get(Context.World());
				Data && Data->IsOpen() && UEIGameDataSubsystem::Db(Context.World()) && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("stock campaign spell data"), Game)) return false;
	using namespace ei::godotimport;
	const char* Source = R"(
WorldScript(
    SleepUntilIdle(GetObject(106))
    GSSetVar(0,"t.imported.cast_owned",1)
)
)";
	for (const TCHAR* Replacement : {TEXT("healing"), TEXT("fireball")})
	{
		FNpcSaveWorld World;
		if (!TestTrue(TEXT("isolated VM and native party caster"), World.Setup(106, Game, Source))) return false;
		AEIUnit* Caster = World.Actors[5];
		AEIUnit* PreviousTarget = World.Actors[2];
		AEIUnitAI* AI = World.AI(5);
		auto* Spells = UEISpellSubsystem::Get(World.World);
		if (!TestNotNull(TEXT("native spell subsystem for the replacement cast"), Spells)) return false;
		Caster->Body.empty = true;
		Caster->Stats.MaxHP = Caster->HP = 100.0f;
		Caster->Stats.MaxMana = Caster->Mana = 200.0f;
		Caster->Stats.Intel = 25.0f;
		Caster->Stance = ei::play::StanceKneel;
		Archive A;
		A.campaignId = "cursed_lands";
		A.current.id = "gz1g";
		A.current.map = "zone1";
		A.current.mob = "zone1";
		A.current.scriptState = true;
		ScriptThread Thread;
		Thread.name = "WorldScript";
		Thread.waitUnit = Caster->ScriptId;
		Thread.frames.push_back({1});
		A.current.threads.push_back(Thread);
		StoryCommand Cast;
		Cast.kind = StoryCommandKind::Cast;
		Cast.actor = Caster->ScriptId;
		Cast.target = PreviousTarget->ScriptId;
		Cast.name = "healing";
		A.current.storyOrders.push_back(Cast);
		UEISaveGame* Save = NewObject<UEISaveGame>();
		EIGodotImport::FillSave(*Save, A, FString());
		if (!TestTrue(TEXT("restores the imported Cast and sleeping thread"), World.Script->RestoreThreads(*Save))) return false;
		World.Script->Tick(ei::play::LogicTick);
		if (!TestTrue(TEXT("native imported cast targets the saved actor"),
			AI->IsCasting() && AI->ActTarget() == PreviousTarget && World.Script->IsScriptBusy(Caster))) return false;

		AI->OrderCast(TEXT("missing_story_cast_prototype"), Caster, Caster->GetActorLocation());
		UEISaveGame* Before = NewObject<UEISaveGame>();
		World.Script->SaveThreads(*Before);
		if (!TestTrue(TEXT("a refused replacement leaves the admitted imported Cast in the archive"),
			AI->CastOrders == 1 && Before->ScriptOrders.Num() == 1 && Before->ScriptOrders[0].Steps.Num() == 1 &&
			Before->ScriptOrders[0].Steps[0].Target == PreviousTarget->ScriptId)) return false;

		AEIUnit* ReplacementTarget = FCString::Strcmp(Replacement, TEXT("healing")) == 0 ? Caster : nullptr;
		AI->OrderCast(Replacement, ReplacementTarget, Caster->GetActorLocation());
		if (!TestTrue(TEXT("an immediate ordinary cast was admitted with its own target"),
			AI->CastOrders == 2 && AI->IsCasting() && AI->ActTarget() == ReplacementTarget)) return false;
		UEISaveGame* After = NewObject<UEISaveGame>();
		World.Script->SaveThreads(*After);
		After = RoundTrip(After);
		if (!TestNotNull(TEXT("native archive after replacing the live cast"), After)) return false;
		TestTrue(TEXT("the superseded cast and its target are absent before a script tick"),
			After->ScriptOrders.Num() == 1 && After->ScriptOrders[0].Steps.IsEmpty() && After->ScriptOrders[0].Target == 0);

		FNpcSaveWorld Reloaded;
		if (!TestTrue(TEXT("reload the script snapshot into a fresh controller"),
			Reloaded.Setup(106, Game, Source) && Reloaded.Script->RestoreThreads(*After))) return false;
		Reloaded.Script->Tick(ei::play::LogicTick);
		TestEqual(TEXT("the replaced imported cast never replays"), Reloaded.AI(5)->CastOrders, 0);
		TestEqual(TEXT("the reloaded VM resumes without the discarded cast"), Reloaded.Script->Var("t.imported.cast_owned"), 1.0f);

		World.Script->Tick(ei::play::LogicTick);
		TestTrue(TEXT("the live VM still waits while the admitted replacement is casting"), World.Script->IsScriptBusy(Caster));
		TestEqual(TEXT("the script body stays suspended while any cast occupies the order"), World.Script->Var("t.imported.cast_owned"), 0.0f);

		const float ManaBefore = Caster->Mana;
		for (int32 I = 0; I < 8 && AI->IsCasting() && AI->CastsStarted == 0; ++I)
			static_cast<AActor&>(*AI).Tick(ei::play::LogicTick);
		TestTrue(FString(Replacement) + TEXT(" completes its order and schedules exactly one paid spell"),
			AI->CastsStarted == 1 && AI->LastCastCost > 0.0f && !AI->IsCasting() && Spells->PendingCount() == 1);
		// PAR-5f4ba87: the cost is paid when the spell fires (game.exe 0x54ee10 pays, then casts), not at the clip's start.
		TestEqual(FString(Replacement) + TEXT(" pays nothing while its spell is pending"), Caster->Mana, ManaBefore);
		for (int32 I = 0; I < AI->LastCastFire + 2 && Spells->PendingCount() > 0; ++I) Spells->Tick(ei::play::LogicTick);
		TestTrue(FString(Replacement) + TEXT(" charges the party caster the actual stamina cost at the fire"),
			Spells->PendingCount() == 0 && Caster->Mana < ManaBefore && FMath::IsNearlyEqual(Caster->Mana, ManaBefore - AI->LastCastCost));
		World.Script->Tick(ei::play::LogicTick);
		TestFalse(TEXT("ordinary cast completion clears the imported wait"), World.Script->IsScriptBusy(Caster));
		TestEqual(TEXT("the original VM body resumes after the order ends"), World.Script->Var("t.imported.cast_owned"), 1.0f);
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPetQuestExperienceTest, "CursedLands.Campaign.Script.PetQuestExperience",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPetQuestExperienceTest::RunTest(const FString& Parameters)
{
	if (!TestEqual(TEXT("Original solo experience rules"), UEIGameplaySettings::SpFullXpNow(), 0)) return false;
	FNpcSaveWorld Source, Arrival;
	if (!TestTrue(TEXT("isolated source and arrival worlds"), Source.Setup(106) && Arrival.Setup(106))) return false;
	for (FNpcSaveWorld* Fixture : {&Source, &Arrival})
	{
		for (AEIUnit* U : Fixture->Actors)
		{
			U->Body.empty = true;
			U->Stats.MaxHP = U->HP = 100.0f;
			U->Stats.Intel = 25.0f;
			U->Stats.TameSkills = 0.0f;
			U->Experience = U->TotalExperience = U->ExperienceDebt = 0.0f;
		}
	}
	auto* Spells = UEISpellSubsystem::Get(Source.World);
	auto* ArrivalSpells = UEISpellSubsystem::Get(Arrival.World);
	if (!TestTrue(TEXT("native taming subsystems"), Spells && ArrivalSpells)) return false;
	auto* Hero = Source.Actors[5];
	auto* Pet = Source.Actors[1];
	auto* ArrivingHero = Arrival.Actors[5];
	auto* ArrivingPet = Arrival.Actors[1];
	const auto Award = [&](FNpcSaveWorld& Fixture, const char* RewardSource, const TCHAR* Case, float HeroShare, float PetShare)
	{
		const float HeroBefore = Fixture.Actors[5]->TotalExperience;
		const float PetBefore = Fixture.Actors[1]->TotalExperience;
		Fixture.Script->GivePartyExperience(120.0f, RewardSource);
		TestEqual(FString(Case) + TEXT(" hero share"), Fixture.Actors[5]->TotalExperience - HeroBefore, HeroShare);
		TestEqual(FString(Case) + TEXT(" pet share"), Fixture.Actors[1]->TotalExperience - PetBefore, PetShare);
	};
	if (!TestTrue(TEXT("two real tame stages do not deploy a pet"),
		Spells->Tame(Hero, Pet, 100.0f) && Spells->Tame(Hero, Pet, 100.0f) && !Pet->bPet)) return false;
	Award(Source, "quest", TEXT("partially tamed"), 120.0f, 0.0f);
	{
		// PAR-8347bb8: a zone without a level script still knows its party; the hero takes party experience.
		FNpcSaveWorld Bare;
		if (!TestTrue(TEXT("a zone with no level script starts"), Bare.Setup(106, nullptr, "") && !Bare.Script->IsRunning())) return false;
		AEIUnit* BareHero = Bare.Actors[5];
		BareHero->Body.empty = true;
		BareHero->Stats.MaxHP = BareHero->HP = 100.0f;
		BareHero->Stats.Intel = 25.0f;
		BareHero->Experience = BareHero->TotalExperience = BareHero->ExperienceDebt = 0.0f;
		Bare.Script->GivePartyExperience(120.0f, "quest");
		TestEqual(TEXT("the hero is paid without a level script (before: 0)"), BareHero->TotalExperience, 120.0f);
		TestEqual(TEXT("PartyNames lists the hero"), Bare.Script->PartyNames().Num(), 1);
	}
	{
		// A unit outside the party, with real experience pools (Str/Dex 25, a 30-point stamina pool).
		AEIUnit* Pool = Arrival.Actors[2];
		Pool->Stats.Str = Pool->Stats.Dex = 25.0f;
		Pool->Stats.HealthPerk = Pool->Stats.ManaPerk = 0;
		Pool->Stats.MaxHP = Pool->Stats.MaxMana = 30.0f;
		Pool->HP = 30.0f;
		Pool->Experience = Pool->TotalExperience = 50.0f;
		Pool->Mana = 15.0f;
		// AUD-8d0d10e: an award raises the maximum stamina and leaves the current stamina (before: 15 of 30 became
		// about 19.8 of 39.6).
		Pool->GainExperience(150.0f);
		TestTrue(TEXT("the award raised the maximum stamina"), Pool->Stats.MaxMana > 30.0f);
		TestEqual(TEXT("the current stamina stays"), Pool->Mana, 15.0f);
		// AUD-f92c74a: the XP number rounds half to even, as the original's FISTP (intelligence 25: the share itself).
		Pool->GainExperience(2.5f);
		TestEqual(TEXT("2.5 XP shows 2"), Pool->FlyingNumbers.Num() > 0 ? Pool->FlyingNumbers.Last().Number : -1, 2);
		Pool->GainExperience(3.5f);
		TestEqual(TEXT("3.5 XP shows 4"), Pool->FlyingNumbers.Num() > 0 ? Pool->FlyingNumbers.Last().Number : -1, 4);
	}
	{
		// AUD-6be6819: a money-only side quest gives 0 XP; nobody's gain path runs (before: a 0 XP gain per member).
		const int32 GainsBefore = Hero->ExperienceGains;
		Source.Script->GivePartyExperience(0.0f, "side");
		TestEqual(TEXT("a zero award is no gain"), Hero->ExperienceGains, GainsBefore);
	}
	if (!TestTrue(TEXT("third tame stage deploys the party pet"), Spells->Tame(Hero, Pet, 100.0f) && Pet->bPet && Pet->SharesExperience())) return false;

	auto* Victim = Source.Actors[2];
	Victim->Stats.KillExperience = 120.0f;
	const float HeroBeforeKill = Hero->TotalExperience;
	const FDamageEvent Hit;
	Victim->TakeDamage(200.0f, Hit, Hero->GetController(), Hero);
	if (!TestTrue(TEXT("real kill splits the same 120 experience equally"),
		!Victim->IsAlive() && Hero->TotalExperience - HeroBeforeKill == 60.0f && Pet->TotalExperience == 60.0f)) return false;
	Award(Source, "quest", TEXT("newly tamed quest reward"), 60.0f, 60.0f);
	Award(Source, "talk", TEXT("conversation reward"), 60.0f, 60.0f);

	auto* Save = NewObject<UEISaveGame>();
	FEISavedUnit& Carry = Save->Party.AddDefaulted_GetRef();
	Pet->SaveState(Carry);
	Carry.bPetRecord = true;
	const auto* Disk = RoundTrip(Save);
	if (!TestTrue(TEXT("pet carries an actual native save record"), Disk && Disk->Party.Num() == 1 && Disk->Party[0].IsPet())) return false;
	Award(Arrival, "quest", TEXT("waiting pet record has no deployed actor"), 120.0f, 0.0f);
	ArrivingPet->RestoreState(Disk->Party[0]);
	if (!TestTrue(TEXT("carried pet restores to the new world under its stable identity"),
		ArrivingPet->bPet && ArrivingPet->PetId == Pet->PetId && ArrivingPet->TotalExperience == Pet->TotalExperience)) return false;
	Award(Arrival, "side", TEXT("deployed pet after travel"), 60.0f, 60.0f);
	ArrivingPet->UndoTaming();
	if (!TestFalse(TEXT("undo taming removes party pet eligibility"), ArrivingPet->SharesExperience())) return false;
	Award(Arrival, "quest", TEXT("untamed animal"), 120.0f, 0.0f);

	if (!TestTrue(TEXT("the party can tame the animal again"),
		ArrivalSpells->Tame(ArrivingHero, ArrivingPet, 100.0f) && ArrivalSpells->Tame(ArrivingHero, ArrivingPet, 100.0f) &&
		ArrivalSpells->Tame(ArrivingHero, ArrivingPet, 100.0f) && ArrivingPet->bPet)) return false;
	ArrivingPet->TakeDamage(10000.0f, Hit, nullptr, nullptr);
	if (!TestTrue(TEXT("dead party pet cannot share experience"), !ArrivingPet->IsAlive() && ArrivingPet->bPet && !ArrivingPet->SharesExperience())) return false;
	Award(Arrival, "quest", TEXT("dead pet"), 120.0f, 0.0f);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptNpcBehaviorSaveTest, "CursedLands.Development.Saves.ScriptedNpcBehavior",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptNpcBehaviorSaveTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld Source, Loaded;
	if (!TestTrue(TEXT("isolated source and reload worlds"), Source.Setup(106) && Loaded.Setup(206))) return false;
	if (!TestTrue(TEXT("production commands dispatch"), Source.Script->RunSnippet(TEXT(
		"UMSentry(GetObject(101),31,28) UMClear(GetObject(102)) UMFollow(GetObject(103),GetObject(106)) "
		"UMGuardEx(GetObject(104),33,34,7,4) UMRevenge(GetObject(104)) UMFear(GetObject(104),1)")))) return false;
	Source.Script->Tick(ei::play::LogicTick);
	TestEqual(TEXT("source command applies the sentry model"), Source.AI(0)->CalmModel(), 3);
	TestEqual(TEXT("source command clears guard mode"), Source.AI(1)->CalmModel(), 0);
	TestTrue(TEXT("source command binds the requested leader"), Source.AI(2)->CalmLeader() == Source.Actors[5]);
	TestTrue(TEXT("temporary Follow command dispatches"), Source.Script->RunSnippet(TEXT("Follow(GetObject(103),GetObject(107))")));
	Source.Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("temporary order has a different target"), Source.AI(2)->CalmLeader() == Source.Actors[6]);

	UEISaveGame* Save = NewObject<UEISaveGame>();
	for (int32 I = 0; I < 5; ++I) Source.Actors[I]->SaveState(Save->Units.AddDefaulted_GetRef());
	Source.Actors[5]->SaveState(Save->Party.AddDefaulted_GetRef());
	Source.Script->SaveThreads(*Save);  // PAR-2d9d1fc: the story orders go with the units
	const UEISaveGame* Disk = RoundTrip(Save);
	if (!TestTrue(TEXT("save serialization round trip"), Disk && Disk->Units.Num() == 5 && Disk->Party.Num() == 1)) return false;
	TArray<FEIScriptIdentityBinding> Bindings;
	for (int32 I = 0; I < 5; ++I)
	{
		Loaded.Actors[I]->RestoreState(Disk->Units[I]);
		Bindings.Add({Loaded.Actors[I], &Disk->Units[I]});
	}
	Bindings.Add({Loaded.Actors[5], &Disk->Party[0], false});
	if (!TestTrue(TEXT("native identities restored before the follow reference"), Loaded.Script->RestoreUnitIdentities(Bindings))) return false;
	FEISavedUnit Legacy = Disk->Units[0];
	Legacy.ScriptNpc = {};
	Loaded.Script->RestoreNpcBehavior(Loaded.Actors[0], Legacy, false);
	TestEqual(TEXT("without the saved override the sentry goes back to its authored guard model"), Loaded.AI(0)->CalmModel(), 1);
	for (const FEIScriptIdentityBinding& Binding : Bindings)
	{
		Loaded.Script->RestoreNpcBehavior(Binding.Unit, *Binding.Record, false);
	}
	TestEqual(TEXT("restored sentry model"), Loaded.AI(0)->CalmModel(), 3);
	TestEqual(TEXT("restored sentry post in metres converted to centimetres"), FVector2D(Loaded.AI(0)->ScriptPoint), FVector2D(3100, -2800));
	TestEqual(TEXT("cleared guard stays without calm behavior"), Loaded.AI(1)->CalmModel(), 0);
	TestFalse(TEXT("cleared guard stays without a fight motivation"), Loaded.AI(1)->Motivations().fight);
	FEISavedUnit ClearedAgain;
	Loaded.Actors[1]->SaveState(ClearedAgain);
	TestTrue(TEXT("cleared guard's no-motivation script state survives"), ClearedAgain.ScriptNpc.bNoMotivation);
	TestTrue(TEXT("persistent follow binds the restored leader under its saved identity"), Loaded.AI(2)->CalmLeader() == Loaded.Actors[5]);
	{
		// PAR-2d9d1fc: the temporary Follow is a story order of the save (its row State 6, its leader); the reload commands
		// it again, as the original's AIBrain::Save keeps the action and its target and Godot's vm.gd restore re-commands a
		// saved "follow". Before, the row came back as following and nothing ordered it: the follower went back to its post
		// (zone13's q46bk escort stalled).
		const FEISavedScriptOrder* Row = Disk->ScriptOrders.FindByPredicate([](const FEISavedScriptOrder& R) { return R.Unit == 103; });
		if (!TestTrue(TEXT("the save keeps the story Follow's order row"), Row && Row->State == 6 && Row->Target == 107)) return false;
		if (!TestTrue(TEXT("story orders restore"), Loaded.Script->RestoreScriptOrders(*Disk))) return false;
		TestTrue(TEXT("the reloaded story Follow follows its leader again"),
			Loaded.AI(2)->CalmModel() == 6 && Loaded.AI(2)->CalmLeader() == Loaded.Actors[6]);
	}
	Loaded.Script->RestoreNpcBehavior(Loaded.Actors[2], Disk->Units[2], true);
	TestNull(TEXT("a fresh party arrival cannot claim an old party follow reference"), Loaded.AI(2)->CalmLeader());
	float Radius, Stay;
	FVector Home;
	TArray<FEIPatrolPoint> Route;
	Loaded.AI(3)->CalmParams(Radius, Home, Stay, Route);
	TestEqual(TEXT("guard's saved post"), FVector2D(Home), FVector2D(3300, -3400));
	TestEqual(TEXT("guard's saved radius"), Radius, 700.0f);
	TestEqual(TEXT("guard's saved stay time"), Stay, 4.0f);
	TestTrue(TEXT("guard's saved revenge motivation"), Loaded.AI(3)->Motivations().revenge);
	TestEqual(TEXT("guard's saved fear flag"), Loaded.AI(3)->FearFlag(), 1);
	TestFalse(TEXT("untouched authored guard keeps its authored behavior"), Loaded.AI(4)->bScriptCalm);

	FEISavedUnit Imported = Disk->Units[4];
	Imported.ImportMode = 1;
	Imported.ImportPoint = FVector2D(24, 27);
	Imported.ImportRadius = 8.0f;
	Imported.ImportStay = 5.0f;
	Imported.bImportUm = true;
	Imported.ImportUmFight = 2;
	Loaded.Script->RestoreNpcBehavior(Loaded.Actors[4], Imported, false);
	UEISaveGame* Resave = NewObject<UEISaveGame>();
	Loaded.Actors[4]->SaveState(Resave->Units.AddDefaulted_GetRef());
	const UEISaveGame* Native = RoundTrip(Resave);
	if (!TestTrue(TEXT("imported guard resaves as a native record"), Native && Native->Units.Num() == 1 && Native->Units[0].ImportMode == 0)) return false;
	Source.Script->RestoreNpcBehavior(Source.Actors[4], Native->Units[0], false);
	Source.AI(4)->CalmParams(Radius, Home, Stay, Route);
	TestEqual(TEXT("imported guard's post survives a native resave"), FVector2D(Home), FVector2D(2400, -2700));
	TestEqual(TEXT("imported guard's radius survives a native resave"), Radius, 800.0f);
	TestEqual(TEXT("imported guard's stay time survives a native resave"), Stay, 5.0f);
	TestTrue(TEXT("imported guard's revenge survives a native resave"), Source.AI(4)->Motivations().revenge);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptCarriedQuestItemsTest, "CursedLands.Campaign.Script.CarriedQuestItems",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptCarriedQuestItemsTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db
				&& Data->CampaignId() == TEXT("cursed_lands"))
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
		}
	}
	if (!TestNotNull(TEXT("stock base campaign supplies the letter and belt item"), Game)) return false;
	FNpcSaveWorld Source, Loaded;
	if (!TestTrue(TEXT("isolated runner and native restore worlds"), Source.Setup(106, Game) && Loaded.Setup(206, Game))) return false;
	const FString Letter = TEXT("letter2orcs00");
	const FString Potion = TEXT("tiny potion 1");
	const auto Count = [](const TArray<FString>& Items, const FString& Item)
	{
		return Items.FilterByPredicate([&](const FString& Row) { return Row == Item; }).Num();
	};
	const auto Run = [&](const FString& Statement)
	{
		if (!Source.Script->RunSnippet(Statement)) return false;
		Source.Script->Tick(ei::play::LogicTick);
		return true;
	};
	AEIUnit* Runner = Source.Actors[0];
	Runner->QuickItems = {Potion};
	if (!TestTrue(TEXT("authored runner letter grant dispatches"), Run(
		TEXT("GiveUnitQuestItem(GetObject(101),\"Letter2Orcs00\")")))) return false;
	TestEqual(TEXT("runner carries one letter"), Count(Runner->QuestItems, Letter), 1);
	TestFalse(TEXT("grant leaves untouched pockets unrolled"), Runner->HasPockets());
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Runner->SaveState(Save->Units.AddDefaulted_GetRef());
	const UEISaveGame* Disk = RoundTrip(Save);
	if (!TestTrue(TEXT("runner survives native tagged archive round trip"), Disk && Disk->Units.Num() == 1)) return false;
	TestFalse(TEXT("archive preserves the unrolled state"), Disk->Units[0].bPocketsRolled);
	Runner = Loaded.Actors[0];
	Runner->RestoreState(Disk->Units[0]);
	TestFalse(TEXT("restore keeps untouched pockets unrolled"), Runner->HasPockets());
	if (!TestTrue(TEXT("runner consumes the real belt item before death"), Runner->ConsumeQuick(Potion) && Runner->QuickItems.IsEmpty())) return false;
	Runner->Kill();
	TestTrue(TEXT("the first pocket roll happens when the runner becomes a corpse"), Runner->HasPockets() && Runner->IsLootable());
	TestEqual(TEXT("corpse keeps exactly one authored letter"), Count(Runner->Loot, Letter), 1);
	TestEqual(TEXT("corpse does not duplicate the consumed potion"), Count(Runner->Loot, Potion), 0);

	AEIUnit* Searched = Source.Actors[1];
	Searched->SetPockets({TEXT("money [7]"), Potion});
	const FString Grant = TEXT("GiveUnitQuestItem(GetObject(102),\"Letter2Orcs00\")");
	if (!TestTrue(TEXT("grant to previously searched unit dispatches"), Run(Grant))) return false;
	TestTrue(TEXT("grant appends once and preserves the existing rolled contents"), Searched->Pockets() == TArray<FString>({TEXT("money [7]"), Potion, Letter}));
	Searched->Kill();
	if (!TestTrue(TEXT("grant to a corpse dispatches"), Run(Grant))) return false;
	TestEqual(TEXT("corpse grant appends to the separate loot view once"), Count(Searched->Loot, Letter), 2);
	TestEqual(TEXT("corpse grant appends to the rolled pocket view once"), Count(Searched->Pockets(), Letter), 2);

	AEIUnit* Unsearched = Source.Actors[2];
	Unsearched->QuestItems = {Letter};
	Unsearched->QuickItems = {Potion};
	if (!TestTrue(TEXT("carried letter removal dispatches"), Run(
		TEXT("RemoveQuestItem(GetObject(103),\"Letter2Orcs00\")")))) return false;
	TestTrue(TEXT("removal takes the carried letter and leaves the pocket roll deferred"), Unsearched->QuestItems.IsEmpty() && !Unsearched->HasPockets());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptSentryMotivationTest, "CursedLands.Campaign.Script.SentryMotivations",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptSentryMotivationTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld Fixture;
	if (!TestTrue(TEXT("real VM and native NPC controllers"), Fixture.Setup(106))) return false;
	auto* Script = Fixture.Script;
	const auto Run = [&](const TCHAR* Commands)
	{
		if (!TestTrue(TEXT("native motivation snippet accepted"), Script->RunSnippet(Commands))) return false;
		Script->Tick(ei::play::LogicTick);
		return true;
	};
	if (!Run(TEXT("UMClear(GetObject(101)) UMClear(GetObject(104)) "
		"UMRevenge(GetObject(102)) UMFear(GetObject(102),1) "
		"UMRevenge(GetObject(103)) UMFear(GetObject(103),1)"))) return false;

	auto* Target = Fixture.Actors[5];
	Target->SetSide(1);
	Fixture.AI(1)->OrderAttack(Target, -1, false);
	Fixture.AI(2)->OrderAttack(Target, -1, false);
	if (!TestTrue(TEXT("passive and actively fighting NPCs are genuine distinct controls"),
		!Fixture.AI(0)->CanFight() && !Fixture.AI(3)->CanFight() &&
		Fixture.AI(1)->CurrentTarget() == Target && Fixture.AI(2)->CurrentTarget() == Target)) return false;
	const int32 SentryStops = Fixture.AI(1)->ScriptStops;
	const int32 UmStops = Fixture.AI(2)->ScriptStops;

	if (!Run(TEXT("Sentry(GetObject(101),1,2) Sentry(GetObject(102),11,2) "
		"UMSentry(GetObject(103),21,2) UMSentry(GetObject(104),31,2)"))) return false;
	for (int32 I = 0; I < 4; ++I)
	{
		auto* AI = Fixture.AI(I);
		TestEqual(TEXT("both commands set the sentry model"), AI->CalmModel(), 3);
		TestEqual(TEXT("both commands use the requested world post"), FVector2D(AI->ScriptPoint), FVector2D(100 + I * 1000, -200));
	}
	const auto Standard = [](AEIUnitAI* AI)
	{
		const auto& M = AI->Motivations();
		return M.fight && M.suspicion && M.corpse && M.fear == 0 && !M.revenge && !M.player;
	};
	TestTrue(TEXT("Sentry installs full native standard motivations on a passive NPC"), Standard(Fixture.AI(0)));
	TestTrue(TEXT("Sentry replaces old revenge and fear on an active fighter"), Standard(Fixture.AI(1)));
	TestTrue(TEXT("Sentry explicitly resets the old fight before going to the new post"),
		Fixture.AI(1)->ScriptStops == SentryStops + 1 && !Fixture.AI(1)->CurrentTarget());
	TestTrue(TEXT("UMSentry keeps the old revenge and fear motivations without a full reset"),
		Fixture.AI(2)->Motivations().revenge && Fixture.AI(2)->FearFlag() == 1 && Fixture.AI(2)->ScriptStops == UmStops);
	TestFalse(TEXT("UMSentry does not make a passive NPC aggressive"), Fixture.AI(3)->CanFight());

	auto* Net = UEIHostilitySubsystem::Get(Fixture.World);
	if (!TestNotNull(TEXT("campaign hostility service"), Net)) return false;
	for (int32 I : {0, 3})
	{
		auto* Unit = Fixture.Actors[I];
		auto* AI = Fixture.AI(I);
		AI->ScriptStop();
		Unit->SetSide(0);
		Unit->SetActorRotation(FRotator::ZeroRotator);
		AI->ApplySenses(1500.0f, 180.0f);
		Net->Register(Unit, 0.0f);
		Net->Hate(Unit, Target->Side, true);
		Target->SetActorLocation(Unit->GetActorLocation() + FVector(200, 0, 0));
		if (!TestTrue(TEXT("a new nearby hostile is visible at the post"), AI->IsHostile(Target) && AI->SensesNow(Target))) return false;
		AI->NoticeKiller(Target);
		TestTrue(TEXT("the standard Sentry response engages while the passive UMSentry stays quiet"),
			(AI->CurrentTarget() == Target) == (I == 0));
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptResetTargetTest, "CursedLands.Campaign.Script.ResetTarget",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptResetTargetTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld Fixture;
	if (!TestTrue(TEXT("real VM and native NPC controllers"), Fixture.Setup(106))) return false;
	auto* Script = Fixture.Script;
	auto* Npc = Fixture.Actors[0];
	auto* AI = Fixture.AI(0);
	auto* Leader = Fixture.Actors[5];
	auto* Control = Fixture.Actors[1];
	auto* Net = UEIHostilitySubsystem::Get(Fixture.World);
	if (!TestNotNull(TEXT("campaign hostility and alarm service"), Net)) return false;
	AI->Logics.SetNum(2);
	AI->Logics[0].LogicModel = 1;
	AI->Logics[0].Home = FVector(130, -240, 0);
	AI->Logics[1].LogicModel = 5;
	AI->Logics[1].Home = FVector(1700, -2200, 0);
	AI->Logics[1].GuardRadius = 720.0f;
	AI->Logics[1].Aggression = 2;
	AI->Logics[1].AlarmUse = 1;
	Net->Register(Npc, 0.0f);
	const FVector AlarmAt(900, -1400, 0);
	Net->RaiseAlarm(1, AlarmAt, true);
	if (!TestTrue(TEXT("the selected alarm descriptor is active before overrides"),
		AI->LogicIdx == 1 && AI->CalmModel() == 5 && AI->Motivations().corpse && !AI->CanFight())) return false;

	const auto Run = [&](const TCHAR* Commands)
	{
		if (!TestTrue(TEXT("native reset snippet accepted"), Script->RunSnippet(Commands))) return false;
		Script->Tick(ei::play::LogicTick);
		return true;
	};
	if (!Run(TEXT("UMClear(GetObject(101)) UMGuardEx(GetObject(101),5,6,3,9) "
		"UMRevenge(GetObject(101)) UMFear(GetObject(101),1) Follow(GetObject(101),GetObject(106))"))) return false;
	if (!TestTrue(TEXT("temporary follow and script motivations replace the alarm behavior"),
		AI->CalmModel() == 6 && AI->CalmLeader() == Leader && AI->Motivations().revenge && AI->FearFlag() == 1)) return false;
	const int32 Turns = Script->TurnsDone;
	for (AEIUnit* Unit : {Npc, Leader, Control})
	{
		Unit->SetActorRotation(FRotator::ZeroRotator);
		Unit->TurnRate = 1000.0f;
		Unit->HoldActionAtLeast(1.0f);
	}
	if (!Run(TEXT("RotateTo(GetObject(101),0,10) RotateTo(GetObject(106),50,10) RotateTo(GetObject(102),10,10)"))) return false;
	TestEqual(TEXT("all three turns wait behind the held actions"), Script->TurnsDone, Turns);
	AI->Suspect(AlarmAt, 350, -1);
	ei::Vec2 Suspected;
	if (!TestTrue(TEXT("NPC remembers a suspected point"), AI->SuspicionPoint(Suspected))) return false;
	for (AEIUnitAI* Brain : {AI, Fixture.AI(5), Fixture.AI(1)})
	{
		Brain->PendingCorpses.Add(Fixture.Actors[2]);
		Brain->SeenCorpses.Add(Fixture.Actors[2]);
	}
	if (!Run(TEXT("ResetTarget(GetObject(101)) ResetTarget(GetObject(106))"))) return false;
	TestFalse(TEXT("ResetTarget clears the suspected point"), AI->SuspicionPoint(Suspected));
	for (AEIUnitAI* Brain : {AI, Fixture.AI(5)})
	{
		TestTrue(TEXT("even without a descriptor both corpse lists are forgotten"),
			Brain->PendingCorpses.IsEmpty() && Brain->SeenCorpses.IsEmpty());
	}
	TestTrue(TEXT("another unit keeps its memory"),
		Fixture.AI(1)->PendingCorpses.Num() == 1 && Fixture.AI(1)->SeenCorpses.Num() == 1);
	TestEqual(TEXT("ResetTarget keeps the current descriptor index"), AI->LogicIdx, 1);
	TestEqual(TEXT("ResetTarget restores that descriptor's model"), AI->CalmModel(), 5);
	TestTrue(TEXT("ResetTarget restores the descriptor's exact motivation set"),
		!AI->CanFight() && !AI->Motivations().suspicion && AI->Motivations().corpse && AI->FearFlag() == 0);
	TestNull(TEXT("temporary Follow is discarded"), AI->CalmLeader());
	TestNull(TEXT("old combat target is gone"), AI->CurrentTarget());
	float Radius = 0, Stay = 0;
	FVector Home;
	TArray<FEIPatrolPoint> Route;
	AI->CalmParams(Radius, Home, Stay, Route);
	TestEqual(TEXT("model five uses the active alarm point, not the descriptor's literal home"), FVector2D(Home), FVector2D(AlarmAt));
	TestEqual(TEXT("the selected descriptor's radius is restored"), Radius, 720.0f);
	TestEqual(TEXT("the old scripted stay time is discarded"), Stay, -1.0f);
	FEISavedUnit State;
	Npc->SaveState(State);
	TestFalse(TEXT("a native save no longer persists the superseded behavior"),
		State.ScriptNpc.bCalm || State.ScriptNpc.bMotivations || State.ScriptNpc.bNoMotivation);

	Control->HoldActionAtMost(0.0f);
	for (int32 I = 0; I < 4; ++I) Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("unreset actor proves queued turns normally execute when the hold ends"),
		FMath::IsNearlyEqual(Control->GetActorRotation().Yaw, -90.0, 0.1) && Script->TurnsDone == Turns + 1);

	for (AEIUnit* Unit : {Npc, Leader}) Unit->HoldActionAtMost(0.0f);
	for (int32 I = 0; I < 4; ++I) Script->Tick(ei::play::LogicTick);
	TestEqual(TEXT("no old NPC turn runs after ResetTarget"), Npc->GetActorRotation().Yaw, 0.0);
	TestEqual(TEXT("a hero without a descriptor also loses its queued turn"), Leader->GetActorRotation().Yaw, 0.0);

	// The importer uses the same runtime order record. Its active Follow and
	// queued move must both disappear, including from the next native archive.
	FNpcSaveWorld Imported;
	if (!TestTrue(TEXT("imported order fixture world"), Imported.Setup(106))) return false;
	using namespace ei::godotimport;
	Archive ImportedSource;
	ImportedSource.campaignId = "cursed_lands";
	ImportedSource.current.id = "gz1g";
	ImportedSource.current.map = ImportedSource.current.mob = "zone1";
	ImportedSource.current.scriptState = true;
	StoryCommand Follow;
	Follow.kind = StoryCommandKind::Follow;
	Follow.actor = 102;
	Follow.target = 103;
	StoryCommand QueuedMove;
	QueuedMove.kind = StoryCommandKind::Move;
	QueuedMove.actor = 102;
	QueuedMove.x = 28.0f;
	QueuedMove.y = 4.0f;
	ImportedSource.current.storyOrders = {Follow, QueuedMove};
	auto* ImportSave = NewObject<UEISaveGame>();
	EIGodotImport::FillSave(*ImportSave, ImportedSource, FString());
	const auto* ImportArchive = RoundTrip(ImportSave);
	if (!TestTrue(TEXT("actual Godot order import restores native threads"),
		ImportArchive && Imported.Script->RestoreThreads(*ImportArchive))) return false;
	Imported.Script->Tick(ei::play::LogicTick);
	auto* ImportedAI = Imported.AI(1);
	auto* ImportedNpc = Imported.Actors[1];
	const FVector PriorGoal = ImportedAI->ScriptMoveGoal();
	if (!TestTrue(TEXT("the active imported Follow holds a pending move"),
		ImportedAI->CalmLeader() == Imported.Actors[2] && Imported.Script->IsScriptBusy(ImportedNpc))) return false;
	const auto HasSavedOrder = [&](bool bVerifyBothSteps)
	{
		auto* Save = NewObject<UEISaveGame>();
		Imported.Script->SaveThreads(*Save);
		const auto* Row = Save->ScriptOrders.FindByPredicate([](const auto& Entry) { return Entry.Unit == 102; });
		return Row && (!bVerifyBothSteps || (Row->Steps.Num() == 2 &&
			Row->Steps[0].ImportedCommand == uint8(StoryCommandKind::Follow) &&
			Row->Steps[1].ImportedCommand == uint8(StoryCommandKind::Move)));
	};
	if (!TestTrue(TEXT("native resave exposes both imported steps before reset"), HasSavedOrder(true))) return false;
	if (!TestTrue(TEXT("ResetTarget dispatches for the imported actor"),
		Imported.Script->RunSnippet(TEXT("ResetTarget(GetObject(102))")))) return false;
	for (int32 I = 0; I < 3; ++I) Imported.Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("reset ends the imported Follow and restores the underlying calm mode"),
		!ImportedAI->CalmLeader() && ImportedAI->CalmModel() == 1 && !Imported.Script->IsScriptBusy(ImportedNpc));
	TestEqual(TEXT("the queued imported move never becomes a controller order"), ImportedAI->ScriptMoveGoal(), PriorGoal);
	TestFalse(TEXT("native resave cannot resurrect either imported order"), HasSavedOrder(false));
	return !HasAnyErrors();
}
// AUD-a49206c: a scripted Follow cancelled by a fight becomes that fight's state (ai.gd _act "as rechoose"), so
// SleepUntilIdle ends with the fight, not when the still living former leader dies.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptFollowFightIdleTest, "CursedLands.Campaign.Script.FollowFightIdle",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptFollowFightIdleTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld Fixture;
	if (!TestTrue(TEXT("real VM and native NPC controllers"), Fixture.Setup(106))) return false;
	auto* Script = Fixture.Script;
	auto* Npc = Fixture.Actors[0];
	auto* Foe = Fixture.Actors[2];
	auto* Leader = Fixture.Actors[5];
	auto* AI = Fixture.AI(0);
	auto* Net = UEIHostilitySubsystem::Get(Fixture.World);
	if (!TestNotNull(TEXT("campaign hostility service"), Net)) return false;
	if (!TestTrue(TEXT("Follow accepted"), Script->RunSnippet(TEXT("Follow(GetObject(101),GetObject(106))")))) return false;
	Script->Tick(ei::play::LogicTick);
	if (!TestTrue(TEXT("a Follow keeps the script waiting while its leader lives"), Script->IsScriptBusy(Npc))) return false;
	Foe->SetSide(3);
	Net->Register(Npc);
	Net->Register(Foe);
	Net->RestoreMask(Npc, {Foe->Side});
	AI->NoticeThreat(Foe);
	AI->OrderAttack(Foe);
	Script->Tick(ei::play::LogicTick);
	if (!TestTrue(TEXT("the fight replaced the Follow"), AI->CurrentTarget() == Foe)) return false;
	TestTrue(TEXT("the script waits for the fight"), Script->IsScriptBusy(Npc));
	Foe->Kill();
	Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("the former leader still lives"), Leader->IsAlive());
	TestFalse(TEXT("the fight's end ends the wait"), Script->IsScriptBusy(Npc));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptGuestHeroesTest, "CursedLands.Coop.Script.GuestHeroInHeroes",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptGuestHeroesTest::RunTest(const FString& Parameters)
{
	// CL-147: a menu-session guest's hero stays out of the host's Party, and the script's Heroes group held only
	// the Party and the AddUnitUnderControl units, so an area step (Any(i, Heroes, IsInArea(...))) never saw the
	// guest: LiA's chest step waited for the host to come near. vm.gd _party_records counts every controlled hero.
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
			{
				Game = Open->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
	if (!TestTrue(TEXT("no live co-op session"), Session && !Session->Authority)) return false;
	FNpcSaveWorld Fixture;
	if (!TestTrue(TEXT("real VM with a Heroes group"), Fixture.Setup(106, Game, "GlobalVars ( Heroes : group )\nWorldScript\n(\n)\n"))) return false;
	auto* Script = Fixture.Script;
	AEIUnit* Host = Fixture.Actors[5];
	AEIUnit* Guest = Fixture.World->SpawnActor<AEIUnit>(FVector(9000, 0, 200), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("guest hero"), Guest)) return false;
	Guest->bPlayerUnit = true;
	Guest->ScriptId = 900;
	Guest->HP = Guest->Stats.MaxHP = 50.0f;
	if (!TestTrue(TEXT("the guest hero has a script identity"), Script->RegisterGuestHero(Guest))) return false;
	Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("the host's hero is a Hero"), Script->GlobalUnits(TEXT("Heroes")).Contains(Host));
	TestFalse(TEXT("no session: no guest"), Script->GlobalUnits(TEXT("Heroes")).Contains(Guest));
	Session->Authority = MakeShared<FEICoopSessionAuthority>();
	ON_SCOPE_EXIT { Session->Authority.Reset(); };
	auto& A = *Session->Authority;
	A.Gameplay = MakeShared<FEICoopSessionGameplayState>();
	A.Gameplay->OwnerEntity = {{1, 2}};
	A.Gameplay->Entities.Add(2, Guest);
	auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
	Peer->Owner = ei::cooprost::Owner{1};
	Peer->Admitted = true;
	A.Peers.Add(MoveTemp(Peer));
	Script->Tick(ei::play::LogicTick);
	const TArray<AEIUnit*> Heroes = Script->GlobalUnits(TEXT("Heroes"));
	TestTrue(TEXT("the connected guest's hero is a Hero"), Heroes.Contains(Guest));
	TestTrue(TEXT("the host's hero stays"), Heroes.Contains(Host));
	TestEqual(TEXT("each once"), Heroes.Num(), 2);
	// CL-323: the late-join trap watchers' roster has the connected guest too (before: Party and Controlled only).
	const auto Prison = Script->PrisonActors();
	TestTrue(TEXT("the prison-gate roster has the guest's hero"), std::any_of(Prison.begin(), Prison.end(),
		[](const ei::script::Host::PrisonActor& A) { return A.id == 900 && A.character == "g:900" && A.active && A.storySlot == -1; }));
	TestTrue(TEXT("and the host's"), std::any_of(Prison.begin(), Prison.end(), [Host](const ei::script::Host::PrisonActor& A) { return A.id == Host->ScriptId; }));
	// CL-152: bz1h's escape (RemakeEscapeMove / RemakeEscapeReady) runs the guest heroes past the camp gate and
	// the arrival waits for them; Kir and Kel alone used to start the Terror's attack.
	TestEqual(TEXT("the guest is the escape's guest hero"), Script->GuestHeroesHere().Num(), 1);
	Guest->SetActorLocation(FVector(40700, -9000, 200));  // EI (407, 90): still in the pen
	const int32 RunsBefore = Script->EscapeGuestRuns;
	Script->RunEscapeGuest(Guest, 0);
	TestEqual(TEXT("the escape sends the guest hero"), Script->EscapeGuestRuns, RunsBefore + 1);
	TestEqual(TEXT("it runs"), Guest->Gait(), 3);
	TestFalse(TEXT("a guest in the pen holds the arrival"), Script->EscapeGuestsReady());
	Guest->SetActorLocation(FVector(40700, -7850, 200));  // EI (407, 78.5): past the gate
	TestTrue(TEXT("past y 80 the arrival may go on"), Script->EscapeGuestsReady());
	Guest->SetActorLocation(FVector(9000, 0, 200));
	// As AddUnitUnderControl's units: only while alive and shown.
	Guest->bScriptHidden = true;
	Script->Tick(ei::play::LogicTick);
	TestFalse(TEXT("a hidden guest hero is not a Hero"), Script->GlobalUnits(TEXT("Heroes")).Contains(Guest));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptPlayerSentryTest, "CursedLands.Campaign.Script.PlayerSentryResumesWalk",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptPlayerSentryTest::RunTest(const FString& Parameters)
{
	// GH-247: zone1's villagers run UMClear UMPlayer Run UMSentry(post) (VTriger#0#134). The port let the Player
	// motivation decide their idle think, so one whose walk ended short of the post stood there for good and could
	// join a fight through the party call. The original runs the highest-priority motivation: Sentry 50, Player 10.
	FNpcSaveWorld Fixture;
	if (!TestTrue(TEXT("real VM and native NPC controllers"), Fixture.Setup(106))) return false;
	auto* Script = Fixture.Script;
	auto* AI = Fixture.AI(0);
	auto* Npc = Fixture.Actors[0];
	if (!TestTrue(TEXT("villager's commands accepted"), Script->RunSnippet(
		TEXT("UMClear(GetObject(101)) UMPlayer(GetObject(101)) Run(GetObject(101)) UMSentry(GetObject(101),31,2)")))) return false;
	Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("both motivations are kept"), AI->Motivations().player && AI->CalmModel() == 3);
	TestFalse(TEXT("the Sentry motivation outranks the Player one"), AI->PlayerRules());
	// The scripted walk ends short of the post (a grid route that stops early).
	AI->StopMovement();
	AI->ScriptStop();
	Npc->SetActorLocation(Npc->GetActorLocation() + FVector(800.0, 0.0, 0.0));
	const int32 Before = AI->CalmStarts;
	for (int32 I = 0; I < 6; ++I)
	{
		static_cast<AActor&>(*AI).Tick(ei::play::LogicTick);
	}
	TestTrue(TEXT("the villager's calm think walks it to the post again"), AI->CalmStarts > Before);
	// UMPlayer alone (no calm model) is still a player-ruled unit with its engage check.
	if (!TestTrue(TEXT("player-only commands accepted"), Script->RunSnippet(TEXT("UMClear(GetObject(101)) UMPlayer(GetObject(101))")))) return false;
	Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("the Player motivation alone decides"), AI->PlayerRules());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFollowCadenceTest, "CursedLands.Campaign.AI.FollowSwarmCadence",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIFollowCadenceTest::RunTest(const FString& Parameters)
{
	// AUD-56ccc17: Follow ran at most one check per frame and clamped the overrun away, and Swarm reset its timer,
	// so at 30 FPS or fast speed both fell behind the 55 ms AI ticks. One check per tick due, remainder kept; a
	// clip holds them and a deadline due in it fires once after it.
	FNpcSaveWorld Fixture;
	if (!TestTrue(TEXT("native controllers"), Fixture.Setup(106))) return false;
	AEIUnitAI* AI = Fixture.AI(0);
	AEIUnit* Npc = Fixture.Actors[0];
	AI->OrderFollow(Fixture.Actors[5]);
	const auto Frame = [AI](float Seconds) { static_cast<AActor&>(*AI).Tick(Seconds); };
	Frame(0.001f);
	const int32 Start = AI->FollowChecks;
	Frame(3.0f * ei::play::LogicTick + 0.001f);  // one long frame
	TestEqual(TEXT("a frame three ticks long runs three follow checks"), AI->FollowChecks - Start, 3);
	const int32 BeforeClip = AI->FollowChecks;
	Npc->HoldActionAtLeast(1.0f);
	for (int32 I = 0; I < 10; ++I) Frame(0.1f);
	TestEqual(TEXT("none while a clip holds the AI"), AI->FollowChecks, BeforeClip);
	Npc->HoldActionAtMost(0.0f);
	Frame(0.001f);
	TestEqual(TEXT("the deadline due in the clip fires once after it"), AI->FollowChecks, BeforeClip + 1);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptPlayerKeepsStepsTest, "CursedLands.Campaign.Script.PlayerKeepsQueuedSteps",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptPlayerKeepsStepsTest::RunTest(const FString& Parameters)
{
	// AUD-1113c81: UMPlayer removed the unit's whole script order record, the queued RotateTo and PlayAnimation
	// steps with it. The original resets only the AI (target, state); the queued commands still run.
	FNpcSaveWorld Fixture;
	if (!TestTrue(TEXT("real VM and native NPC controllers"), Fixture.Setup(106))) return false;
	auto* Script = Fixture.Script;
	if (!TestTrue(TEXT("two queued turns"), Script->RunSnippet(TEXT("RotateTo(GetObject(101),40,2) RotateTo(GetObject(101),1,-30)")))) return false;
	if (!TestTrue(TEXT("then UMPlayer"), Script->RunSnippet(TEXT("UMPlayer(GetObject(101))")))) return false;
	Script->Tick(ei::play::LogicTick);  // the snippets run on the script tick
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Script->SaveThreads(*Save);
	const FEISavedScriptOrder* Row = Save->ScriptOrders.FindByPredicate([](const auto& R) { return R.Unit == 101; });
	// The tick may already have started the first turn; the record and what is left of the queue stay.
	TestTrue(TEXT("the queued turns survive UMPlayer"), Row && Row->Steps.Num() >= 1 && Row->Steps.Last().bTurn);
	TestTrue(TEXT("and the Player motivation is set"), Fixture.AI(0)->Motivations().player);
	// With nothing queued UMPlayer still clears the record.
	if (!TestTrue(TEXT("UMPlayer on a unit with no queue"), Script->RunSnippet(TEXT("UMPlayer(GetObject(102))")))) return false;
	Script->Tick(ei::play::LogicTick);
	UEISaveGame* Again = NewObject<UEISaveGame>();
	Script->SaveThreads(*Again);
	TestFalse(TEXT("no record for a unit with nothing queued"), Again->ScriptOrders.ContainsByPredicate([](const auto& R) { return R.Unit == 102; }));
	return !HasAnyErrors();
}

// Port audit AUD-a73d602: SetPlayer changed the unit's side but kept its personal hate, which takes precedence in
// combat, so a unit converted to side 0 could stay hostile to side 0. The original (4b6760 case 0x36 -> 52e970)
// replaces the unit's enemy mask with the new faction's before writing the faction.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptSetPlayerMaskTest, "CursedLands.Campaign.Script.SetPlayerReplacesHate",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptSetPlayerMaskTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("script world"), World.Setup(1))) return false;
	UEIHostilitySubsystem* Hostility = UEIHostilitySubsystem::Get(World.World);
	if (!TestNotNull(TEXT("hostility"), Hostility)) return false;
	AEIUnit* Converted = World.Actors[0];
	AEIUnit* Other = World.Actors[1];
	Converted->Side = 3;
	Other->Side = 4;
	Hostility->Register(Converted);
	Hostility->Register(Other);
	// Hit-induced hate for side 0 (the conversion's target) and for side 4.
	Hostility->Hate(Converted, 0, true);
	Hostility->Hate(Converted, 4, true);
	Hostility->Hate(Other, 0, true);
	if (!TestTrue(TEXT("the unit hates sides 0 and 4 before the conversion"), Hostility->Hates(Converted, 0) && Hostility->Hates(Converted, 4))) return false;

	if (!TestTrue(TEXT("SetPlayer runs"), World.Script->RunSnippet(TEXT("SetPlayer(GetObject(101), 0)")))) return false;
	World.Script->Tick(ei::play::LogicTick);
	TestEqual(TEXT("the unit is on side 0"), Converted->Side, 0);
	TestFalse(TEXT("its old personal hate for side 0 is gone"), Hostility->Hates(Converted, 0));
	TestFalse(TEXT("its old personal hate for side 4 is gone"), Hostility->Hates(Converted, 4));
	TestTrue(TEXT("another unit keeps its mask"), Hostility->Hates(Other, 0));
	// New hate after the conversion is kept.
	Hostility->Hate(Converted, 4, true);
	TestTrue(TEXT("hate acquired after the conversion counts"), Hostility->Hates(Converted, 4));
	return !HasAnyErrors();
}
// Port audit AUD-a75d43c: a load restored the alarm descriptor on the controller alone, so the hostility subsystem kept
// the spawn descriptor's help radius for calls for help and hostility spreading until the next live alarm switch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAlarmRestoreHelpRadiusTest, "CursedLands.Campaign.AI.AlarmRestoreHelpRadius",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAlarmRestoreHelpRadiusTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("script world"), World.Setup(1))) return false;
	UEIHostilitySubsystem* Hostility = UEIHostilitySubsystem::Get(World.World);
	if (!TestNotNull(TEXT("hostility"), Hostility)) return false;
	AEIUnit* Guard = World.Actors[0];
	AEIUnitAI* AI = World.AI(0);
	FEIUnitLogic Base, Alarmed;
	Base.LogicModel = Alarmed.LogicModel = 1;
	Base.HelpRadius = 10.0f;
	Alarmed.HelpRadius = 40.0f;
	AI->Logics = {Base, Alarmed};
	AI->LogicIdx = 0;
	Hostility->Register(Guard, Base.HelpRadius);
	TestEqual(TEXT("the spawn descriptor's radius"), Hostility->HelpRadiusOf(Guard), 10.0f);

	// A load whose saved descriptor is the alarm one.
	Hostility->RestoreAlarmState(Guard, 1, false, ei::play::AlarmCountdown);
	TestEqual(TEXT("the controller runs the saved descriptor"), AI->LogicIdx, 1);
	TestEqual(TEXT("calls for help use the saved descriptor's radius"), Hostility->HelpRadiusOf(Guard), 40.0f);

	// ResetTarget's descriptor rebuild (native 5d7c30) and a live switch keep them together too.
	AI->SwitchLogic(0, FVector::ZeroVector);
	TestEqual(TEXT("a switch back restores the base radius"), Hostility->HelpRadiusOf(Guard), 10.0f);
	// A party unit keeps the party's radius whatever its controller holds.
	AEIUnit* Hero = World.Actors[5];
	Hostility->Register(Hero);
	const float PartyRadius = Hostility->HelpRadiusOf(Hero);
	Hostility->SetHelpRadius(Hero, 99.0f);
	TestEqual(TEXT("the party's radius stays"), Hostility->HelpRadiusOf(Hero), PartyRadius);
	return !HasAnyErrors();
}
// Port audit AUD-b5b7a8e: the original SetEnemy (opcode 0x38 -> 52e940) ORs a side's bit into one unit's hostility
// mask without changing its faction row; a later SetDiplomacy for that row and column clears it. The remake had no
// SetEnemy, so the call did nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptSetEnemyTest, "CursedLands.Campaign.Script.SetEnemyMarksOneUnit",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptSetEnemyTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("script world"), World.Setup(1))) return false;
	UEIHostilitySubsystem* Hostility = UEIHostilitySubsystem::Get(World.World);
	if (!TestNotNull(TEXT("hostility"), Hostility)) return false;
	AEIUnit* Marked = World.Actors[0];
	AEIUnit* Fellow = World.Actors[1];
	Marked->Side = Fellow->Side = 3;
	Hostility->Register(Marked);
	Hostility->Register(Fellow);

	if (!TestTrue(TEXT("SetEnemy runs"), World.Script->RunSnippet(TEXT("SetEnemy(GetObject(101), 0)")))) return false;
	World.Script->Tick(ei::play::LogicTick);
	TestFalse(TEXT("SetEnemy is a known command"), World.Script->UnknownCalls().Contains(TEXT("SetEnemy")));
	TestTrue(TEXT("the marked sentry hates side 0"), Hostility->Hates(Marked, 0));
	TestFalse(TEXT("its same-faction fellow does not"), Hostility->Hates(Fellow, 0));
	TestEqual(TEXT("the faction is unchanged"), Marked->Side, 3);
	// The original's bit: side 33 is bit 1.
	if (!TestTrue(TEXT("SetEnemy 33 runs"), World.Script->RunSnippet(TEXT("SetEnemy(GetObject(101), 33)")))) return false;
	World.Script->Tick(ei::play::LogicTick);
	TestTrue(TEXT("side 33 shifts to bit 1"), Hostility->Hates(Marked, 1));
	// SetDiplomacy for the unit's row and the side's column clears the bit again.
	if (!TestTrue(TEXT("SetDiplomacy runs"), World.Script->RunSnippet(TEXT("SetDiplomacy(3, 0, 1)")))) return false;
	World.Script->Tick(ei::play::LogicTick);
	TestFalse(TEXT("peace for the row clears the marked bit"), Hostility->Hates(Marked, 0));
	TestTrue(TEXT("another column's bit stays"), Hostility->Hates(Marked, 1));
	return !HasAnyErrors();
}
// Port audit AUD-cc06b6e: the sight alarm (conditions 0 and 2) accepted any combat target, a script's Attack on a
// neutral unit included, and its noticed-hostile check kept hidden and ignored units. ai.gd _alarm_check alerts only
// when enemies(u) (noticed, alive, not hidden, hostile, not ignored) is not empty.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAlarmSightEnemyListTest, "CursedLands.Campaign.AI.AlarmSightEnemyList",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAlarmSightEnemyListTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("script world"), World.Setup(1))) return false;
	UEIHostilitySubsystem* Hostility = UEIHostilitySubsystem::Get(World.World);
	AEIMapActor* Map = const_cast<AEIMapActor*>(AEIMapActor::Find(World.World));
	if (!TestTrue(TEXT("hostility and map"), Hostility && Map)) return false;
	AEIUnit* Guard = World.Actors[0];
	AEIUnit* Neutral = World.Actors[1];
	AEIUnit* Foe = World.Actors[2];
	Guard->Side = 3;
	Neutral->Side = 4;
	Foe->Side = 5;
	Map->SetRelation(3, 4, 1);
	Map->SetRelation(4, 3, 1);
	Map->SetRelation(3, 5, 2);
	AEIUnitAI* AI = World.AI(0);
	FEIUnitLogic Sight;
	Sight.LogicModel = 1;
	Sight.AlarmCond = 0;
	Sight.AlarmRaise = 1;
	AI->Logics = {Sight};
	AI->LogicIdx = 0;
	Hostility->Register(Guard);
	if (!TestFalse(TEXT("the neutral is not hostile"), AI->IsHostile(Neutral))) return false;

	// A script's Attack on the neutral: a combat target, but no enemy.
	if (!TestTrue(TEXT("Attack runs"), World.Script->RunSnippet(TEXT("Attack(GetObject(101), GetObject(102))")))) return false;
	World.Script->Tick(ei::play::LogicTick);
	AI->RestoreNoticed(Neutral);
	Hostility->AlarmChecks();
	TestFalse(TEXT("a neutral script target starts no countdown"), Hostility->IsAlerted(Guard));

	// A hidden hostile kept in the noticed list.
	Foe->bScriptHidden = true;
	AI->RestoreNoticed(Foe);
	if (!TestTrue(TEXT("the foe is hostile"), AI->IsHostile(Foe))) return false;
	Hostility->AlarmChecks();
	TestFalse(TEXT("a hidden noticed hostile starts no countdown"), Hostility->IsAlerted(Guard));

	// Control: once it shows, the guard is alerted.
	Foe->bScriptHidden = false;
	Hostility->AlarmChecks();
	TestTrue(TEXT("a visible noticed hostile alerts the guard"), Hostility->IsAlerted(Guard));
	return !HasAnyErrors();
}
// ACC-9bf084d: game.exe's hit handler (0x553f40 -> 0x5d7e90) alerts a unit whose alarm condition is 1 on any hit;
// only its call to allies is skipped for an allied attacker. Ours alerted it only for a non-friend's hit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFriendlyHitAlertsTest, "CursedLands.Campaign.AI.FriendlyHitAlerts",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFriendlyHitAlertsTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("script world"), World.Setup(1))) return false;
	UEIHostilitySubsystem* Hostility = UEIHostilitySubsystem::Get(World.World);
	if (!TestNotNull(TEXT("hostility"), Hostility)) return false;
	AEIUnit* Guard = World.Actors[0];
	AEIUnit* Friend = World.Actors[1];
	AEIUnit* Sentry = World.Actors[2];
	Guard->Side = Friend->Side = Sentry->Side = 3;
	if (!TestEqual(TEXT("the attacker is a friend"), Guard->RelationToSide(Friend->Side), 0)) return false;
	const auto Logic = [](int32 Cond)
	{
		FEIUnitLogic L;
		L.LogicModel = 1;
		L.AlarmCond = Cond;
		L.AlarmRaise = 1;
		return L;
	};
	AEIUnitAI* GuardAI = World.AI(0);
	AEIUnitAI* SentryAI = World.AI(2);
	if (!TestTrue(TEXT("two minds"), GuardAI && SentryAI)) return false;
	GuardAI->Logics = {Logic(1)};
	GuardAI->LogicIdx = 0;
	SentryAI->Logics = {Logic(0)};
	SentryAI->LogicIdx = 0;
	Hostility->Register(Guard);
	Hostility->Register(Sentry);
	Hostility->Register(Friend);
	const int32 Calls = Hostility->HelpCalls;

	GuardAI->OnAttacked(Friend);
	TestTrue(TEXT("a friend's hit alerts a unit of alarm condition 1 (before: not alerted)"), Hostility->IsAlerted(Guard));
	TestEqual(TEXT("and calls no help against the friend"), Hostility->HelpCalls, Calls);
	SentryAI->OnAttacked(Friend);
	TestFalse(TEXT("a unit of alarm condition 0 is not alerted by a hit"), Hostility->IsAlerted(Sentry));
	// A hit with no attacker (a lasting spell's tick): 0x5d7e90 calls help at the unit and alerts it all the same.
	AEIUnit* Burnt = World.Actors[3];
	AEIUnitAI* BurntAI = World.AI(3);
	if (!TestTrue(TEXT("a fourth mind"), Burnt && BurntAI)) return false;
	Burnt->Side = 3;
	BurntAI->Logics = {Logic(1)};
	BurntAI->LogicIdx = 0;
	Hostility->Register(Burnt);
	BurntAI->OnAttacked(nullptr);
	TestTrue(TEXT("a hit with no attacker alerts a unit of alarm condition 1 (before: not alerted)"), Hostility->IsAlerted(Burnt));
	return !HasAnyErrors();
}
// ACC-2457ef6: game.exe's party danger (0x66e3f0 -> PlayerServer+0x5120 == 2, read by PartyInDanger 0x5d4830) is
// each player's own: a living unit of that party fights, or a hostile unit aims at one of them within its sight or
// hearing reach. Ours had only 'any party unit of any seat fighting' (PartyInCombat), so one seat's fight held
// every seat's walk, and an enemy closing in on a party unit was no danger.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPartyDangerPerOwnerTest, "CursedLands.Campaign.AI.PartyDangerPerOwner",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPartyDangerPerOwnerTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance())
			{
				Game = W->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	UEICoopSessionSubsystem* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
	if (!TestNotNull(TEXT("co-op session"), Session)) return false;
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("script world"), World.Setup(1, Game))) return false;
	AEIMapActor* Map = const_cast<AEIMapActor*>(AEIMapActor::Find(World.World));
	if (!TestNotNull(TEXT("map"), Map)) return false;
	// Two seats' parties through the one rule: the host's hero (actor 5) and a guest's hero (actor 6, owner 7).
	auto Authority = MakeShared<FEICoopSessionAuthority>();
	auto Gameplay = MakeShared<FEICoopSessionGameplayState>();
	Authority->Gameplay = Gameplay;
	TGuardValue<TSharedPtr<FEICoopSessionAuthority>> KeepAuthority(Session->Authority, Authority);
	AEIUnit* Foe = World.Actors[0];
	AEIUnit* Host = World.Actors[5];
	AEIUnit* Guest = World.Actors[6];
	Guest->bPlayerUnit = true;
	Host->Side = Guest->Side = 0;
	Foe->Side = 3;
	Map->SetRelation(3, 0, 2);
	Map->SetRelation(0, 3, 2);
	Gameplay->Entities.Add(50, Guest);
	Gameplay->OwnerEntity.Add(7, 50);
	TestEqual(TEXT("the host's hero is the host's party"), int64(EICoopCommand::Commander(Host)), int64(0));
	TestEqual(TEXT("the guest's hero is its owner's"), int64(EICoopCommand::Commander(Guest)), int64(7));
	AEIUnitAI* HostAI = World.AI(5);
	AEIUnitAI* FoeAI = World.AI(0);
	if (!TestTrue(TEXT("minds"), HostAI && FoeAI && FoeAI->IsHostile(Guest))) return false;
	TestFalse(TEXT("calm: the host's party is safe"), AEIUnitAI::PartyInDanger(Host));
	TestFalse(TEXT("calm: the guest's party is safe"), AEIUnitAI::PartyInDanger(Guest));

	// IsFighting also reads the spell's fighting flag, before a hit or target lock.
	HostAI->State = AEIUnitAI::EState::Casting;
	HostAI->bHostileCast = false;
	TestFalse(TEXT("a healing cast leaves the party safe"), AEIUnitAI::PartyInDanger(Host));
	HostAI->bHostileCast = true;
	TestTrue(TEXT("an offensive cast puts its own party in danger"), AEIUnitAI::PartyInDanger(Host));
	TestFalse(TEXT("the guest is still safe during the host cast"), AEIUnitAI::PartyInDanger(Guest));
	HostAI->bHostileCast = false;

	// The host's hero fights: its party is in danger, the guest's is not.
	HostAI->State = AEIUnitAI::EState::Fighting;
	HostAI->Target = Foe;
	TestTrue(TEXT("a fighting unit puts its own party in danger"), AEIUnitAI::PartyInDanger(Host));
	TestFalse(TEXT("but not another seat's party (before: every seat's)"), AEIUnitAI::PartyInDanger(Guest));
	HostAI->State = AEIUnitAI::EState::Idle;
	HostAI->Target.Reset();

	// The foe goes for the guest's hero, 60 m away: danger within the hero's hearing reach of 80 m, none at 10 m.
	Guest->Stats.Sight = 0.0f;
	Guest->Stats.Hearing = 80.0f;
	FoeAI->State = AEIUnitAI::EState::Fighting;
	FoeAI->Target = Guest;
	TestTrue(TEXT("a hostile aiming at a party unit within its reach puts that party in danger (before: no)"), AEIUnitAI::PartyInDanger(Guest));
	TestFalse(TEXT("the host's party stays safe"), AEIUnitAI::PartyInDanger(Host));
	// CL-1113: the scripts' IsPlayerInDanger is one question over every player's party (vm.gd _in_danger walks each
	// controller). It asked the host's units alone, so a guest's fight was none to the story.
	auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
	Peer->Owner = ei::cooprost::Owner{7};
	Peer->Admitted = true;
	Authority->Peers.Add(MoveTemp(Peer));
	const auto ScriptDanger = [&World]
	{
		World.Script->RunSnippet(TEXT("GSSetVar(0,\"danger\",IsPlayerInDanger(0))"));
		World.Script->Tick(ei::play::LogicTick);
		return World.Script->Vars().FindRef(TEXT("danger")) == 1.0f;
	};
	TestEqual(TEXT("the guest's hero is here"), World.Script->GuestHeroesHere().Num(), 1);
	TestTrue(TEXT("a hostile aiming at a guest's hero is danger to the script (before: no)"), ScriptDanger());
	Guest->bScriptHidden = true;
	TestFalse(TEXT("a hidden hero is not asked"), ScriptDanger());
	Guest->bScriptHidden = false;
	FoeAI->Target = Host;
	Host->Stats.Hearing = 80.0f;
	TestTrue(TEXT("one aiming at the host's hero is, as before"), ScriptDanger());
	FoeAI->State = AEIUnitAI::EState::Idle;
	FoeAI->Target.Reset();
	TestFalse(TEXT("calm again: no danger to the script"), ScriptDanger());
	AEIUnitAI* GuestAI = World.AI(6);
	GuestAI->State = AEIUnitAI::EState::Fighting;
	GuestAI->Target = Foe;
	TestTrue(TEXT("a guest's hero fighting is danger to the script"), ScriptDanger());
	GuestAI->State = AEIUnitAI::EState::Idle;
	GuestAI->Target.Reset();
	// Its follower: a unit it commands, not its hero (actor 4, on loan to nobody).
	AEIUnit* Follower = World.Actors[4];
	Follower->bPlayerUnit = true;
	Follower->Side = 0;
	Follower->MercNumber = 5;
	Authority->MercOwners.Add(5, 7);
	if (TestEqual(TEXT("the guest commands its companion"), int64(EICoopCommand::Commander(Follower)), int64(7)))
	{
		World.AI(4)->State = AEIUnitAI::EState::Fighting;
		World.AI(4)->Target = Foe;
		TestTrue(TEXT("a guest's companion fighting is danger to the script"), ScriptDanger());
		World.AI(4)->State = AEIUnitAI::EState::Idle;
		World.AI(4)->Target.Reset();
	}
	FoeAI->State = AEIUnitAI::EState::Fighting;
	FoeAI->Target = Guest;
	Guest->Stats.Hearing = 10.0f;
	TestFalse(TEXT("out of the hero's reach it is no danger"), AEIUnitAI::PartyInDanger(Guest));
	FoeAI->State = AEIUnitAI::EState::Idle;
	FoeAI->Target.Reset();
	return !HasAnyErrors();
}
// Port audit AUD-ebfbfc0: CorpseScan paired every body with the whole registry. It now builds the living non-player
// watchers once a scan, in registry order, and the same watchers discover the same bodies.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICorpseScanWatchersTest, "CursedLands.Campaign.AI.CorpseScanWatchers",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICorpseScanWatchersTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("script world"), World.Setup(1))) return false;
	UEIHostilitySubsystem* Hostility = UEIHostilitySubsystem::Get(World.World);
	if (!TestNotNull(TEXT("hostility"), Hostility)) return false;
	// Actors stand 10 m apart on a line: 0 and 1 are bodies, 5 is the player's hero, 2, 3, 4 and 6 live.
	for (AEIUnit* Unit : World.Actors)
	{
		Unit->Side = 3;
		Hostility->Register(Unit);
	}
	for (int32 I : {0, 1}) World.Actors[I]->Kill();
	for (int32 I : {2, 3, 4, 6})
	{
		World.AI(I)->ApplySenses(1500.0f, 360.0f);
		if (!TestTrue(TEXT("the living NPCs watch for bodies"), World.AI(I)->WatchesCorpses())) return false;
	}
	if (!TestFalse(TEXT("the bodies are dead"), World.Actors[0]->IsAlive() || World.Actors[1]->IsAlive())) return false;
	Hostility->CorpsePairChecks = 0;
	Hostility->CorpseScan();
	// Two bodies against the four living NPCs (the hero and the bodies themselves are no watchers): 8 pairs, where
	// pairing each body with the whole registry of 7 looked at 14.
	TestEqual(TEXT("each body is paired with the living NPCs only"), Hostility->CorpsePairChecks, 8);
	// Within 15 m only the NPC 10 m from body 1 sees a body: that one, once, and the others none.
	TestTrue(TEXT("the near NPC finds the body in sight"), World.AI(2)->SeenCorpses.Contains(World.Actors[1])
		&& !World.AI(2)->SeenCorpses.Contains(World.Actors[0]) && World.AI(2)->CorpsesSeen == 1);
	for (int32 I : {3, 4, 6})
		TestEqual(TEXT("a far NPC finds no body"), World.AI(I)->CorpsesSeen, 0);
	Hostility->CorpseScan();
	TestEqual(TEXT("a body already seen is not found again"), World.AI(2)->CorpsesSeen, 1);
	return !HasAnyErrors();
}
// Port audit AUD-0bd6cae: IsUnitVisible used PlayerSee's group, so a body the party had seen was never visible to it.
// The original (0x66e0f0) and vm.gd add the watchers' seen corpses to IsUnitVisible's group only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptCorpseVisibleTest, "CursedLands.Campaign.Script.IsUnitVisibleSeenCorpse",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptCorpseVisibleTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("script world"), World.Setup(1))) return false;
	AEIUnit* Body = World.Actors[0];
	Body->bDead = true;
	World.AI(5)->SeenCorpses.Add(Body);
	if (!TestTrue(TEXT("queries run"), World.Script->RunSnippet(TEXT(
		"GSSetVar(0,\"visible\",IsUnitVisible(GetObject(101))) GSSetVar(0,\"seen\",GroupHas(PlayerSee(0),GetObject(101))) GSSetVar(0,\"other\",IsUnitVisible(GetObject(102)))"))))
		return false;
	World.Script->Tick(ei::play::LogicTick);
	TestEqual(TEXT("a seen body is visible to IsUnitVisible"), World.Script->Vars().FindRef(TEXT("visible")), 1.0f);
	TestEqual(TEXT("PlayerSee still leaves it out"), World.Script->Vars().FindRef(TEXT("seen")), 0.0f);
	TestEqual(TEXT("an unseen unit is not visible"), World.Script->Vars().FindRef(TEXT("other")), 0.0f);
	// The party's perception files the bodies it perceives (player_perceive's seen_corpses).
	FString Source;
	FFileHelper::LoadFileToString(Source, *FPaths::Combine(FPaths::ProjectDir(), TEXT("Source/CursedLandsUE/Private/EIUnitAI.cpp")));
	if (!Source.IsEmpty())
		TestTrue(TEXT("party observers file perceived bodies"), Source.Contains(TEXT("if (E && !E->IsAlive() && !E->bScriptHidden && !SeenCorpses.Contains(Candidate) && SensesNow(E))")));
	return !HasAnyErrors();
}
// AUD-947c6c4: a running Clairvoyance puts every unit within its radius in its caster's player's extra-visible group
// (the original 0x682610 case 0x14 -> 0x50f8), which PlayerSee and IsUnitVisible read; the AI notices nothing. The
// port only woke the area, so a unit the party had not noticed stayed out of both queries.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptClairvoyanceTest, "CursedLands.Campaign.Script.ClairvoyanceSeenByScripts",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptClairvoyanceTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld World;
	if (!TestTrue(TEXT("script world"), World.Setup(1))) return false;
	UEISpellSubsystem* Spells = World.World->GetSubsystem<UEISpellSubsystem>();
	if (!TestNotNull(TEXT("spells"), Spells)) return false;
	AEIUnit* Hero = World.Actors[5];
	const auto Query = [&](const TCHAR* Tag)
	{
		const FString Snippet = FString::Printf(TEXT("GSSetVar(0,\"%s_see\",GroupHas(PlayerSee(0),GetObject(102))) ")
			TEXT("GSSetVar(0,\"%s_vis\",IsUnitVisible(GetObject(102))) GSSetVar(0,\"%s_far\",IsUnitVisible(GetObject(105)))"), Tag, Tag, Tag);
		const bool bRan = World.Script->RunSnippet(Snippet);
		World.Script->Tick(ei::play::LogicTick);
		return bRan;
	};
	const auto Var = [&](const FString& Name) { return World.Script->Vars().FindRef(Name); };
	if (!TestTrue(TEXT("queries before the spell"), Query(TEXT("before")))) return false;
	TestEqual(TEXT("an unnoticed unit is not seen before the spell"), Var(TEXT("before_see")), 0.0f);
	// The hero's Clairvoyance over the unit at x = 10 m (id 102), 8 m across; the units at 0 m and 40 m stay outside.
	UEISpellSubsystem::FTimedSpell T;
	T.Code = TEXT("clairvoyence");
	T.Caster = Hero;
	T.At = World.Actors[1]->GetActorLocation();
	T.Radius = 8.0f;
	T.Counter = 50;
	T.Duration = 60;
	Spells->Timed.Add(T);
	if (!TestTrue(TEXT("queries during the spell"), Query(TEXT("during")))) return false;
	TestEqual(TEXT("PlayerSee lists a unit inside the spell's circle"), Var(TEXT("during_see")), 1.0f);
	TestEqual(TEXT("IsUnitVisible finds it too"), Var(TEXT("during_vis")), 1.0f);
	TestEqual(TEXT("a unit outside the circle stays unseen"), Var(TEXT("during_far")), 0.0f);
	TestFalse(TEXT("the hero's AI did not notice it"), World.AI(5)->HasNoticed(World.Actors[1]));
	Spells->Timed.Reset();
	if (!TestTrue(TEXT("queries after the spell"), Query(TEXT("after")))) return false;
	TestEqual(TEXT("the unit is out of PlayerSee once the spell ends"), Var(TEXT("after_see")), 0.0f);
	return !HasAnyErrors();
}

// AUD-e2ca8c8: UMAg, UMSuspection and UMCorpseWatcher were unknown builtins (logged, nothing done). They now change
// the motivations as game.exe's handlers do (dispatcher 0x4b6760: cases 0xc8, 0x2f, 0x30), and keep the calm post.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptAggressionModeTest, "CursedLands.Campaign.Script.AggressionModesAndWatchers",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptAggressionModeTest::RunTest(const FString& Parameters)
{
	FNpcSaveWorld W;
	if (!TestTrue(TEXT("isolated world"), W.Setup(306))) return false;
	if (!TestTrue(TEXT("the commands dispatch"), W.Script->RunSnippet(TEXT(
		"UMSentry(GetObject(101),31,28) UMStandard(GetObject(101)) UMFear(GetObject(101),1) UMAg(GetObject(101),0) "
		"UMSentry(GetObject(102),31,28) UMAg(GetObject(102),1) "
		"UMStandard(GetObject(103)) UMAg(GetObject(103),2) "
		"UMRevenge(GetObject(104)) UMAg(GetObject(104),2.5) "
		"UMStandard(GetObject(105)) UMFear(GetObject(105),1) UMAg(GetObject(105),5) UMSuspection(GetObject(105)) UMCorpseWatcher(GetObject(105))")))) return false;
	W.Script->Tick(ei::play::LogicTick);
	const auto Mots = [&](int32 I) { return W.AI(I)->ScriptMotivations(); };
	for (const TCHAR* Name : {TEXT("UMAg"), TEXT("UMSuspection"), TEXT("UMCorpseWatcher")})
		TestFalse(*FString::Printf(TEXT("%s is a known builtin"), Name), W.Script->UnknownCalls().Contains(Name));  // before: unknown
	const ei::play::Motivations M0 = Mots(0), M1 = Mots(1), M2 = Mots(2), M3 = Mots(3), M4 = Mots(4);
	TestTrue(TEXT("mode 0: Fear(1), Suspection, CorpseWatcher; no fight"), M0.fear == 1 && M0.suspicion && M0.corpse && !M0.fight && !M0.revenge);
	TestEqual(TEXT("mode 0 keeps the sentry post"), W.AI(0)->CalmModel(), 3);
	TestTrue(TEXT("mode 1: Fear(0), Suspection, CorpseWatcher"), M1.fear == 0 && M1.suspicion && M1.corpse && !M1.fight);
	TestEqual(TEXT("mode 1 keeps the sentry post"), W.AI(1)->CalmModel(), 3);
	TestTrue(TEXT("mode 2: Revenge, Fear(0), Suspection, CorpseWatcher"), M2.fight && M2.revenge && M2.fear == 0 && M2.suspicion && M2.corpse);
	TestTrue(TEXT("2.5 rounds half to even: mode 2"), M3.fight && M3.revenge && M3.fear == 0);
	TestTrue(TEXT("mode 5 only removes; the watchers added after it stay"), !M4.fight && M4.fear == -1 && M4.suspicion && M4.corpse);
	TestTrue(TEXT("mode 3: Aggression without revenge"), W.Script->RunSnippet(TEXT("UMAg(GetObject(103),3)")));
	W.Script->Tick(ei::play::LogicTick);
	const ei::play::Motivations M5 = Mots(2);
	TestTrue(TEXT("mode 3 fights on notice"), M5.fight && !M5.revenge && M5.fear == 0 && M5.suspicion && M5.corpse);
	return !HasAnyErrors();
}

#endif
