#if WITH_DEV_AUTOMATION_TESTS
// AUD-874d99e: a struck fighter's hit reaction was refused when its next strike came within 0.6 s, whatever its hit
// clip's length; Godot's _can_react_for asks about _hit_reaction_len (the clip, at most 0.6 s), as the original's
// 549d00 compares the next strike with the caller's interval. The stock spider (figure unmosp) is the base game's
// only creature with a hit clip under 0.55 s (uhit, 0.495 s).
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIPlayGameMode.h"
#include "EITestRolls.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/DamageEvents.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIShortHitReactionTest, "CursedLands.Campaign.Combat.ShortHitReactionFits",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIShortHitReactionTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const auto& Context : GEngine->GetWorldContexts())
            if (auto* Candidate = UEIGameDataSubsystem::Get(Context.World()); Candidate && Candidate->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Candidate;
                break;
            }
    if (!TestTrue(TEXT("stock campaign database and game instance"), Game && Data)) return false;
    if (!TestFalse(TEXT("dedicated test owns the authored roll table"), EITestRolls::On())) return false;
    auto Rolls = MakeShared<FJsonObject>();
    auto Defaults = MakeShared<FJsonObject>();
    Defaults->SetArrayField(TEXT("flinch"), {MakeShared<FJsonValueNumber>(1.0)});
    Rolls->SetObjectField(TEXT("default"), Defaults);
    EITestRolls::Configure(Rolls);
    ON_SCOPE_EXIT { EITestRolls::Configure(nullptr); };

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };

    // The stock spider: the first of its prototypes the database names.
    FEIUnitSpawn Row;
    FEIUnitStats Stats;
    for (const TCHAR* Name : {TEXT("spiderf10"), TEXT("spiderf13"), TEXT("spiderf14"), TEXT("spiderf15")})
    {
        Stats = Data->UnitStats(Name);
        if (Stats.bFound && Stats.Figure.Equals(TEXT("unmosp"), ESearchCase::IgnoreCase))
        {
            Row.Prototype = Name;
            break;
        }
    }
    if (!TestFalse(TEXT("a stock spider prototype"), Row.Prototype.IsEmpty())) return false;
    Row.Template = Stats.Figure;
    Row.Complexion = Stats.Complexion;
    Row.Side = 2;

    const auto Fighter = [&](float NextStrike, float& ClipSeconds) -> AEIUnit*
    {
        Row.Location.X += 300.0;
        AEIUnit* Spider = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
        AEIUnitAI* AI = Spider ? Cast<AEIUnitAI>(Spider->GetController()) : nullptr;
        if (!AI && Spider)
        {
            AI = World->SpawnActor<AEIUnitAI>();
            if (AI) AI->Possess(Spider);
        }
        if (!TestTrue(TEXT("a stock spider with its controller"), Spider && AI && Spider->Figure)) return nullptr;
        const FString Clip = Spider->PickActionClip(TEXT("hit"));
        const ei::AnimClip* Anim = Clip.IsEmpty() ? nullptr : Data->Clip(Spider->Figure->Template(), Clip.ToLower());
        ClipSeconds = Anim ? Anim->length : 0.0f;
        Spider->HP = Spider->Stats.MaxHP = 10000.0f;
        // Standing in its attack, the next strike NextStrike seconds away.
        AI->State = AEIUnitAI::EState::Fighting;
        AI->Cooldown = NextStrike;
        Spider->TakeDamage(5.0f, FDamageEvent(), nullptr, nullptr);
        return Spider;
    };

    float Fits = 0.0f;
    AEIUnit* Short = Fighter(0.52f, Fits);
    if (!Short) return false;
    if (!TestTrue(FString::Printf(TEXT("the spider's hit clip is shorter than its next strike (%.3f s)"), Fits),
        Fits > 0.0f && Fits < 0.52f)) return false;
    TestTrue(TEXT("a hit clip that ends before the next strike plays (before: refused, 0.6 s was asked)"),
        Short->InAction() && FMath::IsNearlyEqual(Short->ActionLeft, Fits, 0.01f));

    float Tight = 0.0f;
    AEIUnit* Late = Fighter(0.3f, Tight);
    if (!Late) return false;
    TestFalse(TEXT("a next strike before the clip's end still refuses the reaction"), Late->InAction());

    // AUD-3e1d038: 0x550a80 has no reaction rows for a moving creature, so one struck on its way walks on.
    UEIGridNav* Nav = UEIGridNav::Get(World);
    if (!TestNotNull(TEXT("the grid"), Nav)) return false;
    Nav->AppliesCache = 1;
    Nav->Grid = MakeUnique<ei::nav::Grid>();
    Nav->bPrepared = true;
    ei::nav::CellSource Ground;
    Ground.quadsX = 32;
    Ground.quadsY = 12;
    Ground.vertexWidth = 33;
    Ground.maxAltitude = 51.1;
    Ground.heights.assign(33 * 13, 0.0f);
    Ground.costOf.fill(2);
    Ground.ground.assign(32 * 12, 0);
    if (!TestTrue(TEXT("flat ground"), Nav->Grid->build(Ground, {}, 1))) return false;
    Row.Location = FVector(400.0, -600.0, 0.0);
    AEIUnit* Walker = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    AEIUnitAI* WalkAI = Walker ? Cast<AEIUnitAI>(Walker->GetController()) : nullptr;
    if (!WalkAI && Walker)
    {
        WalkAI = World->SpawnActor<AEIUnitAI>();
        if (WalkAI) WalkAI->Possess(Walker);
    }
    if (!TestTrue(TEXT("a walking spider"), Walker && WalkAI)) return false;
    Walker->HP = Walker->Stats.MaxHP = 10000.0f;
    WalkAI->OrderMove(FVector(2700.0, -600.0, 0.0), false);
    const FAIRequestID Walk = WalkAI->OrdinaryMoveRequest();
    if (!TestTrue(TEXT("the spider is on its way"), Walk.IsValid())) return false;
    for (int32 I = 0; I < 10; ++I) Nav->LogicTick(ei::play::LogicTick);
    if (!TestTrue(TEXT("and stepping"), Walker->HitWhileMoving())) return false;
    Walker->TakeDamage(5.0f, FDamageEvent(), nullptr, nullptr);
    TestTrue(TEXT("the blow hurts"), Walker->HP < 10000.0f);
    TestFalse(TEXT("a walking creature does not flinch (before: it did, and stopped)"), Walker->InAction());
    TestTrue(TEXT("and its order goes on"), WalkAI->OrdinaryMoveRequest().IsValid() && !Walker->BlocksOrderedMovement());
    return !HasAnyErrors();
}
#endif
