#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIScriptSubsystem.h"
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
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignMechanismCastTest, "CursedLands.Campaign.Combat.MechanismCast",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignMechanismCastTest::RunTest(const FString& Parameters)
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
    const FString Potion = TEXT("tiny potion 1");
    const std::string PotionSpell = ei::shops::beltSpell(*Db, TCHAR_TO_UTF8(*Potion));
    const auto Heal = ei::spells::parse(*Db, "healing");
    const auto BeltHeal = ei::spells::parse(*Db, PotionSpell);
    if (!TestTrue(TEXT("real mana and potion spells fit the approach fixture"),
        Heal.proto && Heal.code == "healing" && Heal.mana > 0.0 && Heal.range > 4.0 && Heal.range < 13.0 &&
        BeltHeal.proto && BeltHeal.code == "healing" && BeltHeal.range < 13.0)) return false;

    // The same expanding lever shape used by the portable Grid region test.
    auto LiftShape = std::make_shared<ei::FigModel>();
    auto& Part = LiftShape->parts.emplace_back();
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
    ei::MobObject Lift;
    Lift.kind = "LEVER";
    Lift.templ = "nav_test";
    Lift.nid = 10;
    Lift.position = {16, 16, 0};
    ei::nav::CellSource Ground;
    Ground.quadsX = Ground.quadsY = 32;
    Ground.vertexWidth = 33;
    Ground.maxAltitude = 51.1;
    Ground.heights.assign(33 * 33, 0.0f);
    Ground.costOf.fill(2);
    Ground.ground.assign(32 * 32, 0);

    ei::nav::CellSource StoryGround = Ground;
    StoryGround.quadsX = 96;
    StoryGround.vertexWidth = 97;
    StoryGround.heights.assign(97 * 33, 0.0f);
    StoryGround.ground.assign(96 * 32, 0);

    enum class ECase { ManaApproach, BeltApproach, NpcWaiting, PaidPlayer, PaidNpc, Outside, OrderedRoute, ScriptCombat, ScriptFollow };
    const auto Run = [&](ECase Case)
    {
        const bool bStory = Case == ECase::ScriptCombat || Case == ECase::ScriptFollow;
        const bool bNpc = Case == ECase::NpcWaiting || Case == ECase::PaidNpc;
        const bool bPaid = Case == ECase::PaidPlayer || Case == ECase::PaidNpc;
        const bool bApproach = Case == ECase::ManaApproach || Case == ECase::BeltApproach || Case == ECase::Outside;
        const bool bBelt = Case == ECase::BeltApproach;
        const bool bOutside = Case == ECase::Outside;

        const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
            .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
        auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (!TestNotNull(TEXT("isolated native mechanism world"), World)) return false;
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
        if (!TestTrue(TEXT("native grid and spell service"), Nav && Spells)) return false;
        Nav->AppliesCache = 1;
        Nav->Grid = MakeUnique<ei::nav::Grid>();
        Nav->bPrepared = true;
        if (bStory)
        {
            if (!TestTrue(TEXT("open script replacement route in production Grid"), Nav->Grid->build(StoryGround, {}, 1))) return false;
        }
        else if (!TestTrue(TEXT("morphable mechanism in production grid"), Nav->Grid->build(Ground, {{Lift, LiftShape}}, 1))) return false;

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
        if (bStory)
        {
            const bool bCombat = Case == ECase::ScriptCombat;
            const FString Label = bCombat ? TEXT("script replaces combat cast") : TEXT("script replaces temporary Follow");
            const auto Fireworks = ei::spells::parse(*Db, "fireworks");
            const auto Arrow = ei::spells::parse(*Db, "arrow");
            if (!TestTrue(Label + TEXT(" uses stock slot-zero point and combat target spells"),
                Fireworks.proto && Fireworks.point && Fireworks.range > 2.0 && Fireworks.range < 42.0
                && Arrow.proto && Arrow.range >= 3.0)) return false;

            auto* Map = World->SpawnActor<AEIMapActor>();
            auto* Script = UEIScriptSubsystem::Get(World);
            auto* Net = UEIHostilitySubsystem::Get(World);
            auto* Caster = Spawn(1625.0, false, true);
            auto* Previous = Spawn(bCombat ? 1925.0 : 825.0, false, false);
            auto* Home = Spawn(425.0, false, false);
            auto* AI = Caster ? Cast<AEIUnitAI>(Caster->GetController()) : nullptr;
            if (!TestTrue(Label + TEXT(" has actual VM, hostile service, NPCs and AI"),
                Map && Script && Net && Caster && Previous && Home && AI)) return false;

            ei::Bytes Header(38, 0);
            const auto Put = [&](int32 Offset, uint32 Value)
            {
                for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (8 * Index));
            };
            Put(0, ei::Terrain::MP_MAGIC);
            Put(8, 2);
            Put(12, 2);
            Put(16, 2);
            Put(20, 256);
            Put(28, 64);
            auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
            if (!TestNotNull(Label + TEXT(" has terrain for actual VM point lookup"), Terrain.get())) return false;
            std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
            std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
            ei::Mob Mob;
            Mob.scriptText = "WorldScript(Sleep(200))";
            Map->InitializeQueryFixture(std::move(Terrain), Mob, {});
            Caster->ScriptId = 101;
            Previous->ScriptId = 102;
            Home->ScriptId = 103;
            Previous->SetSide(bCombat ? 3 : 0);
            Caster->Stats.ProtoSpells = {TEXT("fireworks"), TEXT("arrow")};
            Caster->Stats.WeaponTypeId = 16;
            Caster->Stats.Range = float(Arrow.range * 100.0);
            Caster->Stats.RaceWalk = 1.2f;
            Caster->Stats.RaceRun = 2.4f;
            Caster->Stats.TuningMove = 1.0f;
            Caster->TurnRate = 720.0f;

            auto* Row = Nav->RowOf(Caster);
            if (!TestTrue(Label + TEXT(" has native Grid row and VM identities"),
                Row && Row->Handle >= 0 && Script->Start(Map, {Caster, Previous, Home}, {}))) return false;
            Script->Tick(ei::play::LogicTick);
            const float Mana = Caster->Mana;
            if (bCombat)
            {
                Net->Register(Caster);
                Net->Register(Previous);
                Net->RestoreMask(Caster, {Previous->Side});
                AI->NoticeThreat(Previous);
                AI->OrderAttack(Previous);
                const uint64 Attack = AI->ActiveAttackOrder;
                ++Net->LogicTicks;
                if (!TestTrue(Label + TEXT(" starts a real AI Fire Arrow from the tracked Attack"),
                    Attack != 0 && AI->AiChoose(AEIUnitAI::EAiFrom::Fight) && AI->bAiCast && AI->bCastThen
                    && AI->CastSpell == TEXT("arrow") && AI->ActTarget() == Previous
                    && AI->ActiveAttackOrder == Attack && AI->AiCastAttackTarget.Get() == Previous)) return false;
                Caster->HoldActionAtLeast(0.5f);
                AI->CastTick(ei::play::LogicTick);
                if (!TestTrue(Label + TEXT(" keeps the earlier cast in an unpaid in-range phase"),
                    AI->CastPhaseNow() == 1 && AI->CastsStarted == 0 && Caster->Mana == Mana)) return false;
                Caster->HoldActionAtMost(0.0f);
            }
            else
            {
                if (!TestTrue(Label + TEXT(" posts persistent and temporary Follow through the VM"),
                    Script->RunSnippet(TEXT("UMFollow(GetObject(101),GetObject(103)) Follow(GetObject(101),GetObject(102))"))))
                    return false;
                Script->Tick(ei::play::LogicTick);
                AI->StartCalm();
                if (!TestTrue(Label + TEXT(" has a live temporary Follow and native movement request"),
                    Script->IsScriptBusy(Caster) && AI->CalmLeader() == Previous
                    && AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return false;
            }

            const float TargetX = 16.25f + float(Fireworks.range) + 5.0f;
            if (!TestTrue(Label + TEXT(" posts the explicit cast and dependent wait through the VM"),
                Script->RunSnippet(FString::Printf(TEXT("Cast(GetObject(101),%.3f,16.25) SleepUntilIdle(GetObject(101)) GSSetVar(0,\"t.cast.replacement\",1)"), TargetX))))
                return false;
            Script->Tick(ei::play::LogicTick);
            TestTrue(Label + TEXT(" starts Fireworks without a previous AI continuation or Attack identity"),
                AI->IsCasting() && AI->CastSpell == TEXT("fireworks") && !AI->bAiCast && !AI->bCastThen
                && !AI->ActTarget() && AI->ActiveAttackOrder == 0 && !AI->AiCastAttackTarget.IsValid());
            if (!bCombat)
                TestEqual(Label + TEXT(" restores the persistent follow leader immediately"), AI->CalmLeader(), Home);

            ++Net->LogicTicks;
            if (AI->IsCasting()) AI->CastTick(ei::play::LogicTick);
            Script->Tick(ei::play::LogicTick);
            const bool bApproaching = AI->IsCasting() && AI->CastSpell == TEXT("fireworks") && AI->CastPhaseNow() == 0
                && AI->GetMoveStatus() == EPathFollowingStatus::Moving;
            TestTrue(Label + TEXT(" continues the real approach on the next VM tick"), bApproaching);
            TestTrue(Label + TEXT(" keeps the wait blocked through the unpaid approach"),
                Script->IsScriptBusy(Caster) && Script->Var("t.cast.replacement") == 0.0f
                && Caster->Mana == Mana && Spells->PendingCount() == 0);
            if (!bApproaching) return false;

            const double BeforeX = Caster->LogicLocation().X;
            for (int32 Tick = 0; Tick < 400 && AI->IsCasting() && AI->CastsStarted == 0; ++Tick)
            {
                Nav->UnitTick(*Row, Tick * ei::play::LogicTick);
                Nav->Draw(*Row, 1.0f);
                ++Net->LogicTicks;
                AI->CastTick(ei::play::LogicTick);
                Script->Tick(ei::play::LogicTick);
            }
            const double TravelCm = Caster->LogicLocation().X - BeforeX;
            TestTrue(Label + FString::Printf(TEXT(" walks into range (travelled %.2f cm)"), TravelCm), TravelCm > 400.0);
            const bool bStarted = TestEqual(Label + TEXT(" starts exactly one cast"), AI->CastsStarted, 1);
            const bool bPending = TestEqual(Label + TEXT(" schedules exactly one spell effect"), Spells->PendingCount(), 1);
            TestTrue(Label + TEXT(" returns to idle when the explicit cast is scheduled"), AI->IsIdle());
            // Native campaign NPC spells do not spend stamina.
            TestEqual(Label + TEXT(" records the stock NPC cast cost"), AI->LastCastCost, 0.0f);
            TestEqual(Label + TEXT(" keeps the NPC's stamina unchanged"), Caster->Mana, Mana);
            if (!bStarted || !bPending) return false;
            TestEqual(Label + TEXT(" releases the VM wait once the cast is scheduled"),
                Script->Var("t.cast.replacement"), 1.0f);
            for (int32 Tick = 0; Tick < AI->LastCastFire + 2; ++Tick) Spells->Tick(ei::play::LogicTick);
            TestTrue(Label + TEXT(" delivers only the authored Fireworks"),
                Spells->FireworksStarted == 1 && Spells->MissilesLaunched == 0 && Spells->PendingCount() == 0);
            return true;
        }
        if (Case == ECase::OrderedRoute)
        {
            auto* Walker = Spawn(1025.0, true, true);
            auto* AI = Walker ? Cast<AEIUnitAI>(Walker->GetController()) : nullptr;
            auto* Row = Walker ? Nav->RowOf(Walker) : nullptr;
            if (!TestTrue(TEXT("native ordered-move pawn and grid row"), AI && Row)) return false;
            Walker->Stats.RaceWalk = 0.4f;
            Walker->Stats.TuningMove = 1.0f;
            const FVector Goal(2925.0, -1625.0, 0.0);
            AI->OrderMove(Goal, false);
            const FAIRequestID Request = AI->OrdinaryMoveRequest();
            if (!TestTrue(TEXT("the real ordered move owns a native request and cached grid route"),
                Request.IsValid() && Row->bOrder && AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return false;
            const auto TickGrid = [&]
            {
                Nav->UnitTick(*Row, World->GetTimeSeconds());
                Nav->Draw(*Row, 1.0f);
            };
            TickGrid();
            if (!TestTrue(TEXT("the walker starts its cached route before the morph"), Row->Mover->hasMotion())) return false;
            Nav->ObjectMorph(Lift.nid, 1.0f);
            if (!TestTrue(TEXT("the lift closes ahead without relocating the walker"),
                Nav->Displaced == 0 && !Nav->Grid->cellOpen({16.25f, 16.25f}, Walker->MoveClass()))) return false;

            bool bPreservedRequest = false;
            for (int32 I = 0; I < 500 && Row->bOrder; ++I)
            {
                TickGrid();
                const auto& Current = Nav->Grid->unit(Row->Handle);
                if (!TestTrue(TEXT("the native grid motor never commits into the closed lift"),
                    Nav->Grid->cellOpen(Current.pos, Current.moveClass))) return false;
                if (Nav->Replans == 1 && !bPreservedRequest)
                {
                    if (!TestTrue(TEXT("recovery retains the same moving request and original goal"),
                        Row->bOrder && AI->OrdinaryMoveRequest().GetID() == Request.GetID() &&
                        AI->GetMoveStatus() == EPathFollowingStatus::Moving && AI->ScriptMoveGoal() == Goal)) return false;
                    bPreservedRequest = true;
                }
            }
            TestTrue(TEXT("the closed lift triggers exactly one native replan"), bPreservedRequest && Nav->Replans == 1);
            TestTrue(TEXT("the original native request completes once at its destination"),
                !Row->bOrder && AI->GetMoveStatus() == EPathFollowingStatus::Idle &&
                Nav->Arrivals == 1 && Nav->Failures == 0 &&
                FVector::Dist2D(Walker->GetActorLocation(), Goal) <= FMath::Max(25.0f, Row->AcceptCm) + 1.0f);
            return true;
        }
        auto* Caster = Spawn(bOutside ? 625.0 : 1625.0, !bNpc, true);
        auto* Target = Spawn(bApproach ? 2925.0 : 2025.0, true, false);
        auto* AI = Caster ? Cast<AEIUnitAI>(Caster->GetController()) : nullptr;
        if (!TestTrue(TEXT("native caster, target and controller"), AI && Target)) return false;
        Target->HP = 50.0f;
        if (bBelt) Caster->QuickItems = {Potion, TEXT("tiny potion 2")};
        const auto Belt = Caster->QuickItems;
        const float BeforeMana = Caster->Mana;
        const FVector Before = Caster->GetActorLocation();

        AI->OrderCast(bBelt ? FString(UTF8_TO_TCHAR(PotionSpell.c_str())) : TEXT("healing"), Target,
            Target->GetActorLocation(), bBelt ? Potion : FString());
        if (!TestTrue(TEXT("cast order admitted through production controller"), AI->IsCasting() && AI->ActTarget() == Target)) return false;
        if (bNpc)
        {
            // AiChoose marks the accepted ordinary cast before CastTick.
            AI->bAiCast = true;
            AI->AiCastFrom = AEIUnitAI::EAiFrom::Calm;
        }
        if (Case == ECase::NpcWaiting) Caster->HoldActionAtLeast(1.0f);
        AI->CastTick(ei::play::LogicTick);
        if (bApproach && !TestTrue(TEXT("out-of-range cast owns a real grid path before displacement"),
            AI->CastPhaseNow() == 0 && AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return false;
        if (Case == ECase::NpcWaiting &&
            !TestEqual(TEXT("NPC is waiting in the unpaid in-range phase"), AI->CastPhaseNow(), 1)) return false;
        if (!TestTrue(TEXT("only paid controls have already scheduled a spell"),
            Spells->PendingCount() == (bPaid ? 1 : 0) && AI->CastsStarted == (bPaid ? 1 : 0))) return false;
        // PAR-5f4ba87 (game.exe 0x54ee10): a started cast owes its stamina and pays it at the fire, not at the clip's start.
        if (Case == ECase::PaidPlayer) TestTrue(TEXT("player cast owes real stamina before displacement"),
            Caster->Mana == BeforeMana && AI->LastCastCost > 0.0f);
        if (Case == ECase::PaidNpc) TestEqual(TEXT("NPC uses phase two for paid recovery"), AI->CastPhaseNow(), 2);
        const float ManaAtMorph = Caster->Mana;

        Nav->ObjectMorph(Lift.nid, 1.0f);
        if (!TestTrue(TEXT("mechanism relocates only the caster standing inside its closed cells"),
            Nav->Displaced == (bOutside ? 0 : 1) && (FVector::Dist2D(Caster->GetActorLocation(), Before) > 1.0) == !bOutside)) return false;
        if (bOutside)
        {
            TestTrue(TEXT("caster outside the footprint keeps its target and active approach"),
                AI->IsCasting() && AI->ActTarget() == Target && AI->GetMoveStatus() == EPathFollowingStatus::Moving);
            return true;
        }
        if (bPaid)
        {
            TestEqual(TEXT("relocation leaves the paid spell timer"), Spells->PendingCount(), 1);
            TestTrue(TEXT("relocation leaves the paid cast action lock"), Caster->InAction());
            if (bNpc) TestEqual(TEXT("relocation preserves paid NPC recovery phase"), AI->CastPhaseNow(), 2);
        }
        else
        {
            TestTrue(TEXT("relocation drops the unpaid target and cast approach"),
                AI->IsIdle() && !AI->ActTarget() && AI->GetMoveStatus() == EPathFollowingStatus::Idle);
            TestTrue(TEXT("cancelled cast cannot keep a queued belt item or AI continuation"),
                AI->CastItem.IsEmpty() && !AI->bAiCast);
            // Bring the target into range after the displacement. A lingering cast can now pay and fire.
            const FVector At = Caster->GetActorLocation();
            Target->SetActorLocation(At + FVector(150, 0, 0), false, nullptr, ETeleportType::TeleportPhysics);
            Nav->SyncPlacedUnit(Target);
            Caster->HoldActionAtMost(0.0f);
            for (int32 I = 0; I < 25 && AI->CastsStarted == 0; ++I)
                static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
        }
        for (int32 I = 0; I < 140; ++I) Spells->Tick(ei::play::LogicTick);
        // The fire pays a paid cast's owed stamina once (clamped at 0); the relocation itself spends and refunds none.
        const float Owed = bPaid ? FMath::Max(AI->LastCastCost, 0.0f) : 0.0f;
        TestEqual(TEXT("relocation does not spend or refund stamina"), Caster->Mana, FMath::Max(ManaAtMorph - Owed, 0.0f));
        TestTrue(TEXT("relocation does not consume the unpaid belt item"), Caster->QuickItems == Belt && Caster->QuickUses == 0);
        TestEqual(TEXT("only the previously paid cast reaches its target"), Spells->Heals, bPaid ? 1 : 0);
        TestTrue(TEXT("only a previously paid cast changes target health"), (Target->HP > 50.0f) == bPaid);
        return true;
    };
    for (ECase Case : {ECase::ManaApproach, ECase::BeltApproach, ECase::NpcWaiting, ECase::PaidPlayer, ECase::PaidNpc, ECase::Outside, ECase::OrderedRoute,
        ECase::ScriptCombat, ECase::ScriptFollow})
        Run(Case);
    return !HasAnyErrors();
}
#endif
