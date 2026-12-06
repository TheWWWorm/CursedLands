#if WITH_DEV_AUTOMATION_TESTS
// GH-303: an enemy mage on the far side of a wall with a closed gate struck the hero with lightning. The AI's cast
// path tested only the range, and a single-target lightning goes straight to its effect, so a known target was hit
// through any wall. The original's CanActFrom (rebuild combat/combat_sight.cpp 124-189) refuses a traced spell
// without the AI map's line of sight; an NPC now walks at its target until it sees it.
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Navigation/PathFollowingComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICastSightTest, "CursedLands.Campaign.Combat.NpcCastNeedsSight",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICastSightTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	const ei::Database* Db = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
				Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Db = Data->Game().db.get();
				break;
			}
	if (!TestTrue(TEXT("open native base campaign database"), Game && Db)) return false;
	const auto Lightning = ei::spells::parse(*Db, "lightning");
	if (!TestTrue(TEXT("stock lightning is a traced, direct spell reaching 8 m"),
		Lightning.proto && ei::spells::directCast(Lightning) && ei::Database::number(*Lightning.proto, "require_trace", 0.0) != 0.0
		&& Lightning.range > 8.5)) return false;

	// A lever 4 x 4 m around (16, 16): 0.25 m high open, 6 m closed (a gate).
	auto Shape = std::make_shared<ei::FigModel>();
	auto& Part = Shape->parts.emplace_back();
	Part.name = "body";
	Part.hasFig = true;
	Part.fig.n = 8;
	Part.fig.data.resize(40 + 8 * 40);
	Part.bone.resize(24, 0);
	float Bounds[80]{};
	for (int32 I = 0; I < 8; ++I)
	{
		Bounds[24 + I * 3] = Bounds[25 + I * 3] = -2.0f;
		Bounds[48 + I * 3] = Bounds[49 + I * 3] = 2.0f;
		Bounds[50 + I * 3] = (I & 2) ? 6.0f : 0.25f;
	}
	FMemory::Memcpy(Part.fig.data.data() + 40, Bounds, sizeof(Bounds));
	ei::MobObject Gate;
	Gate.kind = "LEVER";
	Gate.templ = "nav_test";
	Gate.nid = 10;
	Gate.position = {16, 16, 0};
	ei::nav::CellSource Ground;
	Ground.quadsX = Ground.quadsY = 32;
	Ground.vertexWidth = 33;
	Ground.maxAltitude = 51.1;
	Ground.heights.assign(33 * 33, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(32 * 32, 0);

	const auto Run = [&](bool bClosed, bool bPlayerCaster)
	{
		const FString Label = FString::Printf(TEXT("%s, %s gate"), bPlayerCaster ? TEXT("party caster") : TEXT("NPC caster"),
			bClosed ? TEXT("closed") : TEXT("open"));
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
		auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("isolated world"), World)) return;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		World->InitializeActorsForPlay(FURL());
		ON_SCOPE_EXIT
		{
			World->EndPlay(EEndPlayReason::Quit);
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		};
		auto* Nav = UEIGridNav::Get(World);
		auto* Spells = UEISpellSubsystem::Get(World);
		if (!TestTrue(TEXT("native grid and spell service"), Nav && Spells)) return;
		Nav->AppliesCache = 1;
		Nav->Grid = MakeUnique<ei::nav::Grid>();
		Nav->bPrepared = true;
		if (!TestTrue(TEXT("the gate in the production grid"), Nav->Grid->build(Ground, {{Gate, Shape}}, 1))) return;
		const auto Spawn = [&](double X, bool bPlayer, bool bController) -> AEIUnit*
		{
			const FTransform At(FVector(X, -1625, 90));
			auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!Unit) return nullptr;
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(At);
			Unit->SetActorEnableCollision(false);
			Unit->SetActorTickEnabled(false);
			Unit->bPlayerUnit = bPlayer;
			Unit->bAggressive = false;
			Unit->Side = 0;
			Unit->Body.empty = true;
			Unit->Stats.MaxHP = Unit->HP = 100.0f;
			Unit->Stats.MaxMana = Unit->Mana = 200.0f;
			Unit->Stats.Intel = 25.0f;
			Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
			if (bController)
			{
				auto* AI = World->SpawnActor<AEIUnitAI>();
				if (!AI) return nullptr;
				AI->SetActorTickEnabled(false);
				AI->Possess(Unit);
			}
			Nav->AddUnit(Unit);
			return Unit;
		};
		// Caster at x 12.25, its foe at x 20.25: 8 m apart, the gate (x 14..18) between them.
		auto* Caster = Spawn(1225.0, bPlayerCaster, true);
		auto* Foe = Spawn(2025.0, !bPlayerCaster, false);
		auto* AI = Caster ? Cast<AEIUnitAI>(Caster->GetController()) : nullptr;
		if (!TestTrue(Label + TEXT(": caster, foe and controller"), AI && Foe)) return;
		Foe->SetSide(3);
		if (bClosed) Nav->ObjectMorph(Gate.nid, 1.0f);
		TestEqual(Label + TEXT(": nobody stands in the gate"), Nav->Displaced, 0);
		const bool bClear = AI->CastSightClear(TEXT("lightning"), Foe, Foe->GetActorLocation());
		TestEqual(Label + TEXT(": the line of sight"), bClear, !bClosed);
		AI->OrderCast(TEXT("lightning"), Foe, Foe->GetActorLocation());
		if (!TestTrue(Label + TEXT(": cast order admitted"), AI->IsCasting() && AI->ActTarget() == Foe)) return;
		if (!bPlayerCaster)
		{
			AI->bAiCast = true;  // AiChoose's accepted cast
			AI->AiCastFrom = AEIUnitAI::EAiFrom::Calm;
		}
		AI->CastTick(ei::play::LogicTick);
		const bool bHeld = bClosed && !bPlayerCaster;
		// Before: the NPC fired through the closed gate (CastsStarted 1).
		TestEqual(Label + TEXT(": casts started"), AI->CastsStarted, bHeld ? 0 : 1);
		TestEqual(Label + TEXT(": held for sight"), AI->SightBlockedCasts, bHeld ? 1 : 0);
		if (bHeld)
		{
			TestTrue(Label + TEXT(": walks at the foe (or gives the order up with no way)"),
				AI->GetMoveStatus() == EPathFollowingStatus::Moving || AI->CastNoPath == 1);
			for (int32 I = 0; I < 40; ++I) Spells->Tick(ei::play::LogicTick);
			TestEqual(Label + TEXT(": nothing reaches the foe"), Foe->HP, 100.0f);
		}
	};
	Run(false, false);
	Run(true, false);
	Run(true, true);  // the party's own cast is not under the AI's CanActFrom here (GH-303 is the NPC's)
	return !HasAnyErrors();
}
#endif
