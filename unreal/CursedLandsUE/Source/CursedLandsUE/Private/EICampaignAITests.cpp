// These tests exercise real native AI ticks in an isolated transient world.
// No reference assets, rendering, audio or party save profiles are needed.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_audio.h"
#include "EIUnitAI.h"
#include "EIUnit.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EICampaignSubsystem.h"
#include "EIFigureComponent.h"
#include "EIDirectAim.h"
#include "EICoopCommandFacade.h"
#include "EIGameData.h"
#include "EIFormats_shops.h"
#include "EIFormats_timedspells.h"
#include "EIDaylightSubsystem.h"
#include "EIUnitFog.h"
#include "EIScriptSubsystem.h"
#include "EIFormats_fog.h"
#include "EIMissile.h"
#include "EIHostilitySubsystem.h"
#include "EIBeltCast.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignTargetLossTest, "CursedLands.Campaign.AI.TargetLoss",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignTargetLossTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIUnit* U = World->SpawnActor<AEIUnit>();
    AEIUnit* T = World->SpawnActor<AEIUnit>();
    AEIUnit* Ally = World->SpawnActor<AEIUnit>();
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    AEIUnitAI* AllyAI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("actors"), U && T && Ally && AI && AllyAI)) return false;
    AI->Possess(U); AllyAI->Possess(Ally);
    U->bPlayerUnit = Ally->bPlayerUnit = true;
    U->Side = Ally->Side = 0; T->Side = 1;
    U->bAggressive = false;
    U->SetActorLocation(FVector(0,0,200));
    T->SetActorLocation(FVector(6000,0,200));
    Ally->SetActorLocation(FVector(-10000,0,200));
    AI->SightCm = AllyAI->SightCm = 100;
    T->SetFogged(true);
    TestFalse(TEXT("live target nobody notices or is shown"), AI->PartyKnows(T));
    AI->State = AEIUnitAI::EState::Fighting; AI->Target = T; AI->ImpactIn = -1;
    U->bRunning = true;
    AI->FightTick(.055f);
    TestTrue(TEXT("lost attack ends before approach"), AI->IsIdle());
    TestNull(TEXT("lost attack target cleared"), AI->CurrentTarget());
    TestFalse(TEXT("running cleared"), U->bRunning);
    TestEqual(TEXT("one lost-order acknowledgement"), AI->PartyTargetsLost, 1);
    TestEqual(TEXT("no new strike"), AI->Strikes, 0);
    // A started strike keeps its contact schedule, but never adds an approach.
    AI->State = AEIUnitAI::EState::Fighting; AI->Target = T; AI->ImpactIn = .5f;
    AI->FightTick(.055f);
    TestEqual(TEXT("committed target kept until contact"), AI->CurrentTarget(), T);
    TestTrue(TEXT("committed contact still scheduled"), AI->ImpactIn > 0);
    AI->ImpactIn = .001f; AI->FightTick(.055f);
    TestTrue(TEXT("order ends after scheduled contact"), AI->IsIdle());
    TestEqual(TEXT("second lost order acknowledged once"), AI->PartyTargetsLost, 2);
    // Cast tick must cancel before parsing/paying/moving; data is deliberately absent.
    // The old code also idled for absent data, but retained CastTarget and did
    // not acknowledge NO_TARGET; checking these distinguishes the failure.
    for (int Phase : {0,1}) {
        AI->State = AEIUnitAI::EState::Casting; AI->CastPhase = Phase; AI->CastTarget = T;
        U->Mana = 37; const int32 Lost = AI->PartyTargetsLost;
        AI->CastTick(.055f);
        TestTrue(TEXT("lost unpaid cast ends"), AI->IsIdle());
        TestFalse(TEXT("lost cast target cleared"), AI->CastTarget.IsValid());
        TestEqual(TEXT("cast loss acknowledgement"), AI->PartyTargetsLost, Lost + 1);
        TestEqual(TEXT("no cast payment"), U->Mana, 37.f);
        TestEqual(TEXT("no spell started"), AI->CastsStarted, 0);
    }
    T->SetFogged(false);
    TestTrue(TEXT("shown-to remake allowance"), AI->PartyKnows(T));
    T->SetFogged(true); T->Side = U->Side;
    TestTrue(TEXT("same-side target remains known"), AI->PartyKnows(T));
    T->Side = 1; T->bPlayerUnit = true;
    TestTrue(TEXT("same player remains known"), AI->PartyKnows(T));
    T->bPlayerUnit = false;
    // The ally can see it while the ordering unit cannot (life sense is not required).
    Ally->SetActorLocation(FVector(5900,0,200)); AllyAI->SightCm = 1000;
    TestTrue(TEXT("party union of notice"), AI->PartyKnows(T));
    Ally->SetActorLocation(FVector(-10000,0,200));
    TestFalse(TEXT("leaving last observer loses target"), AI->PartyKnows(T));
    // AUD-fe1c096: owners by seat (the host 0, an LMP guest 7).
    TMap<const AEIUnit*, int64> Owners;
    const auto CommanderOf = [&Owners](const AEIUnit* X) { return Owners.FindRef(X); };
    Ally->SetActorLocation(FVector(5900,0,200));
    TestTrue(TEXT("a unit of the same commander lends its notice"), AI->PartyKnows(T, CommanderOf));
    Owners.Add(Ally, 7);
    TestFalse(TEXT("another player's notice does not keep the target (before: it did)"), AI->PartyKnows(T, CommanderOf));
    Ally->SetActorLocation(FVector(-10000,0,200));
    T->bPlayerUnit = true; T->Side = 2; Owners.Add(T, 7);
    TestFalse(TEXT("another player's hidden unit of another side is not known (before: any player unit was)"), AI->PartyKnows(T, CommanderOf));
    Owners.Add(T, 0);
    TestTrue(TEXT("a unit of the issuer's own seat stays known"), AI->PartyKnows(T, CommanderOf));
    Owners.Add(T, 7); T->Side = U->Side;
    TestTrue(TEXT("same side stays known whoever commands it"), AI->PartyKnows(T, CommanderOf));
    T->bPlayerUnit = false; T->Side = 1;
    U->bPlayerUnit = false;
    TestTrue(TEXT("NPC pursuit remains permitted"), AI->PartyKnows(T));
    // ACC-288ae84: the fight is won; AggressionMode::Leave forgets the noticed point, so the NPC goes calm instead of
    // walking to the old hit.
    {
        ei::Vec2 Point;
        const int32 Forgets = AI->FightEndForgets;
        AI->Suspect(U->GetActorLocation() + FVector(2500.0, 0.0, 0.0), 1000.0f, -2.0f);
        TestTrue(TEXT("the NPC holds a noticed point from the hit"), AI->SuspicionPoint(Point));
        T->Kill();
        if (!TestFalse(TEXT("the foe lies dead"), T->IsAlive())) return false;
        AI->State = AEIUnitAI::EState::Fighting; AI->Target = T; AI->ImpactIn = -1;
        U->bRunning = true;
        AI->FightTick(.055f);
        TestTrue(TEXT("the NPC is calm"), AI->IsIdle());
        TestFalse(TEXT("the noticed point is forgotten (before: kept, the NPC investigates it)"), AI->SuspicionPoint(Point));
        TestEqual(TEXT("one fight end forgot it"), AI->FightEndForgets, Forgets + 1);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSupportPostTest, "CursedLands.Campaign.AI.SupportPost",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignSupportPostTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIUnit* U = World->SpawnActor<AEIUnit>();
    AEIUnit* T = World->SpawnActor<AEIUnit>();
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("actors"), U && T && AI)) return false;
    AI->Possess(U); U->Side = T->Side = 1;
    U->SetActorLocation(FVector(10000,0,200)); T->SetActorLocation(FVector(10500,0,200));
    ei::aiopts::Option Heal; Heal.type = 7; Heal.range = 1;
    TestFalse(TEXT("unposted and out of cast range"), AI->AiNearPost(Heal,T));
    TArray<FEIPatrolPoint> Route; Route.SetNum(3);
    Route[0].Location = FVector(0,0,200); Route[1].Location = FVector(10000,0,200);
    Route[2].Location = FVector(10000,10000,200);
    AI->Configure(2,1000,FVector::ZeroVector,&Route);
    AI->StartCalm();
    TestTrue(TEXT("patrol support near current post far from spawn"), AI->AiNearPost(Heal,T));
    AI->StartCalm(); T->SetActorLocation(FVector(10500,5000,200));
    TestTrue(TEXT("support near middle of moving post segment"), AI->AiNearPost(Heal,T));
    T->SetActorLocation(FVector(13000,5000,200));
    TestFalse(TEXT("strict 30 metre segment boundary"), AI->AiNearPost(Heal,T));
    Heal.range = 200;
    TestTrue(TEXT("out-of-post in-range fallback"), AI->AiNearPost(Heal,T)); Heal.range = 1;
    FEISavedUnit Saved; AI->SaveSupportPost(Saved);
    AI->SupportPost = {}; AI->RestoreSupportPost(Saved);
    T->SetActorLocation(FVector(10500,5000,200));
    TestTrue(TEXT("save restores moving segment"), AI->AiNearPost(Heal,T));
    AI->RestoreSupportPost(FEISavedUnit());
    TestFalse(TEXT("old save has no post yet"), AI->AiNearPost(Heal,T));
    AI->Configure(3,1000,FVector::ZeroVector,nullptr); AI->StartCalm();
    T->SetActorLocation(FVector(500,0,200));
    TestTrue(TEXT("origin sentry post is valid"), AI->AiNearPost(Heal,T));
    AI->SupportPost = {}; AI->Configure(1,1000,FVector(20000,0,200),nullptr); AI->StartCalm();
    T->SetActorLocation(FVector(20500,0,200));
    TestTrue(TEXT("guard posts even before nav is ready"), AI->AiNearPost(Heal,T));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSavedStrikeTest, "CursedLands.Campaign.Combat.SavedStrike",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICampaignSavedStrikeTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
            {
                Game = Open->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance for isolated campaign mode"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native campaign mode installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    UEIHostilitySubsystem* Hostility = World->GetSubsystem<UEIHostilitySubsystem>();
    if (!TestTrue(TEXT("campaign and hearing simulation"), Mode && Hostility)) return false;
    Mode->CurrentZone = TEXT("gz1g");

    struct FFight
    {
        AEIUnit* Attacker = nullptr;
        AEIUnit* Victim = nullptr;
        AEIUnitAI* AI = nullptr;
        bool IsValid() const { return Attacker && Victim && AI; }
    };
    constexpr float StartingHP = 100.0f;
    constexpr float Damage = 10.0f;
    double LaneY = 0.0;
    const auto NewFight = [&](bool bFromBehind)
    {
        const auto SpawnUnit = [&](const FVector& At, float Yaw, bool bPlayer)
        {
            const FTransform Transform(FRotator(0.0, Yaw, 0.0), At);
            AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
                ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if (U)
            {
                U->AutoPossessAI = EAutoPossessAI::Disabled;
                U->bPlayerUnit = bPlayer;
                U->Side = bPlayer ? 0 : 1;
                U->FinishSpawning(Transform);
            }
            return U;
        };
        FFight F;
        F.Attacker = SpawnUnit(FVector(0.0, LaneY, 200.0), 0.0f, true);
        F.Victim = SpawnUnit(FVector(100.0, LaneY, 200.0), bFromBehind ? 0.0f : 180.0f, false);
        LaneY += 2000.0;
        F.AI = World->SpawnActor<AEIUnitAI>();
        if (F.IsValid())
        {
            F.Attacker->Stats.DamageMin = F.Attacker->Stats.DamageMax = Damage;
            F.Attacker->Stats.HitRandom = 0.0f;
            F.Attacker->Stats.ToHit = 1000.0f;
            F.Attacker->Stats.HearingDetect = 1.0f;
            F.Victim->Stats.Parry = 0.0f;
            F.Victim->Stats.MaxHP = F.Victim->HP = StartingHP;
            F.Victim->SpawnIndex = 42;
            F.AI->Possess(F.Attacker);
            Hostility->Register(F.Attacker, 0.0f);
        }
        return F;
    };
    const auto Commit = [&](const FFight& F)
    {
        F.AI->Fight(F.Victim);
        F.AI->bLogicFrame = true;
        F.AI->FightTick(ei::play::LogicTick);
        return TestTrue(TEXT("melee swing commits before impact"), F.AI->bBlowCommitted && F.AI->ImpactIn > 0.0f
            && F.Victim->HP == StartingHP && F.Victim->FlyingNumbers.IsEmpty());
    };
    const auto BackstabFlag = [](const FFight& F)
    {
        return !F.Victim->FlyingNumbers.IsEmpty() && (F.Victim->FlyingNumbers.Last().Flags & 1) != 0;
    };
    const auto CheckBackstab = [&](bool bDetachBeforeSaving)
    {
        const FFight Live = NewFight(true);
        const FFight Restored = NewFight(false);
        if (!TestTrue(TEXT("source and restore actors"), Live.IsValid() && Restored.IsValid()) || !Commit(Live)) return;
        const float ContactAfter = Live.AI->ImpactIn + 0.005f;
        if (bDetachBeforeSaving) Live.AI->ScriptStop();
        // A turn after commitment must not change what was rolled for this swing.
        Live.Victim->SetActorRotation(FRotator(0.0, 180.0, 0.0));
        UEISaveGame* Save = NewObject<UEISaveGame>();
        Live.Attacker->SaveState(Save->Party.AddDefaulted_GetRef());
        TArray<uint8> Bytes;
        if (!TestTrue(TEXT("campaign save writes in-flight swing"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return;
        const UEISaveGame* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
        if (!TestTrue(TEXT("campaign save reads back"), Loaded && Loaded->Party.Num() == 1)) return;
        const FEISavedUnit& Phase = Loaded->Party[0];
        if (!TestTrue(TEXT("loaded blow resolves to its original victim"), Phase.PhaseZone == Mode->CurrentZone
            && Phase.PhaseBlowSpawn == Restored.Victim->SpawnIndex && Phase.PhaseBlowIn > 0.0f)) return;
        Restored.AI->ResumeSavedAction(Phase, nullptr, Restored.Victim);

        int32 NoisesBefore = Hostility->NoisesMade;
        if (bDetachBeforeSaving) Live.AI->Tick(ContactAfter);
        else Live.AI->FightTick(ContactAfter);
        const float LiveDamage = StartingHP - Live.Victim->HP;
        TestEqual(TEXT("uninterrupted backstab inflicts multiplied damage"), LiveDamage,
            Damage * ei::play::backstabFactor(Live.Attacker->Stats.BackstabPerk), 0.001f);
        TestEqual(TEXT("uninterrupted backstab lands once"), Live.Victim->FlyingNumbers.Num(), 1);
        TestTrue(TEXT("uninterrupted hit has backstab flag"), BackstabFlag(Live));
        TestEqual(TEXT("uninterrupted backstab stays quiet"), Hostility->NoisesMade, NoisesBefore);

        NoisesBefore = Hostility->NoisesMade;
        Restored.AI->Tick(ContactAfter);
        TestEqual(TEXT("restored backstab inflicts the same damage"), StartingHP - Restored.Victim->HP, LiveDamage, 0.001f);
        TestEqual(TEXT("restored backstab lands once"), Restored.Victim->FlyingNumbers.Num(), 1);
        TestTrue(TEXT("restored hit has backstab flag"), BackstabFlag(Restored));
        TestEqual(TEXT("restored backstab stays quiet"), Hostility->NoisesMade, NoisesBefore);
    };
    CheckBackstab(false);
    CheckBackstab(true);

    // AUD-8091e63: 530a60 normalises the whole 3D vector. 40 cm behind and 55 cm aside is inside the rear cone on
    // the level (0.59), and outside it 60 cm up (0.44).
    for (const double Rise : {0.0, 60.0})
    {
        const FFight Raised = NewFight(true);
        if (!TestTrue(TEXT("raised strike actors"), Raised.IsValid())) return false;
        const FVector Offset(-40.0, 55.0, Rise);
        Raised.Attacker->SetActorLocation(Raised.Victim->GetActorLocation() + Offset);
        Raised.Attacker->SetActorRotation(FRotator(0.0, FVector(-Offset.X, -Offset.Y, 0.0).Rotation().Yaw, 0.0));
        if (!Commit(Raised)) return false;
        Raised.AI->FightTick(Raised.AI->ImpactIn + 0.005f);
        TestEqual(FString::Printf(TEXT("rise %.0f cm: the blow lands once"), Rise), Raised.Victim->FlyingNumbers.Num(), 1);
        TestEqual(FString::Printf(TEXT("rise %.0f cm: a backstab only on the level (before: from above too)"), Rise),
            BackstabFlag(Raised), Rise == 0.0);
    }

    // AUD-37f3d8f: a backstab on a victim in worn plate and helm never credits the armour with negative damage.
    {
        const FString Plate = TEXT("uniquegipathadagan plate.steel|healing{it}");
        const FString Helm = TEXT("uniquegipathadagan helm.iron|prot_fire{it}");
        float Lowest = 0.0f, Total = 0.0f;
        for (int32 Round = 0; Round < 8; ++Round)
        {
            const FFight Worn = NewFight(true);  // from behind: x3 backstab
            if (!TestTrue(TEXT("worn-armour combatants"), Worn.IsValid())) return false;
            Worn.Attacker->Stats.DamageMin = Worn.Attacker->Stats.DamageMax = 100.0f;  // the committed blow keeps it
            if (!Commit(Worn)) return false;
            Worn.Victim->Stats.Armour.Init(0.0f, 7);
            Worn.Victim->Armors = {Plate, Helm};
            Worn.Victim->ArmorWear = {0.0f, 0.0f};
            Worn.Victim->Stats.MaxHP = Worn.Victim->HP = 5000.0f;
            Worn.AI->FightTick(Worn.AI->ImpactIn + 0.005f);
            TestEqual(TEXT("the blow lands once"), Worn.Victim->FlyingNumbers.Num(), 1);
            TestTrue(TEXT("and is a backstab"), BackstabFlag(Worn));
            Lowest = FMath::Min(Lowest, Worn.AI->WornAbsorbed);
            Total += Worn.AI->WornAbsorbed;
        }
        TestTrue(FString::Printf(TEXT("worn protection is never negative (lowest %f; before: about -150 per blow)"), Lowest), Lowest >= 0.0f);
        TestTrue(TEXT("and the armour did meet the blows"), Total > 0.0f);
    }

    // An ordinary hit isolates deadline handling from backstab classification.
    const FFight Ordinary = NewFight(false);
    if (!TestTrue(TEXT("ordinary deadline control actors"), Ordinary.IsValid()) || !Commit(Ordinary)) return false;
    const float ExactContact = Ordinary.AI->ImpactIn;
    Ordinary.AI->ScriptStop();
    const int32 NoisesBefore = Hostility->NoisesMade;
    Ordinary.AI->Tick(ExactContact);
    TestEqual(TEXT("ordinary detached strike lands at its exact deadline"), Ordinary.Victim->HP, StartingHP - Damage);
    TestEqual(TEXT("ordinary hit makes noise"), Hostility->NoisesMade, NoisesBefore + 1);
    TestFalse(TEXT("ordinary hit has no backstab flag"), BackstabFlag(Ordinary));
    Ordinary.AI->Tick(ei::play::LogicTick);
    TestEqual(TEXT("ordinary detached strike only lands once"), Ordinary.Victim->FlyingNumbers.Num(), 1);
    TestEqual(TEXT("ordinary detached strike only makes noise once"), Hostility->NoisesMade, NoisesBefore + 1);

    // The normal strength effect changes an attack begun after it is installed.
    std::string StrengthName;
    ei::spells::Buff Strength;
    if (!TestTrue(TEXT("strength buff fixture"), ei::spells::buffOf("strength", 100.0f, 120, false, StrengthName, Strength))) return false;
    const FFight LateStrength = NewFight(false);
    const FFight EarlyStrength = NewFight(false);
    if (!TestTrue(TEXT("strength test combatants"), LateStrength.IsValid() && EarlyStrength.IsValid()) || !Commit(LateStrength)) return false;
    LateStrength.Attacker->AddBuff(StrengthName, Strength);
    EarlyStrength.Attacker->AddBuff(StrengthName, Strength);
    if (!TestTrue(TEXT("strength actually increases live damage"), LateStrength.Attacker->BuffDamageMul() > 1.0f)
        || !Commit(EarlyStrength)) return false;
    LateStrength.AI->FightTick(LateStrength.AI->ImpactIn);
    EarlyStrength.AI->FightTick(EarlyStrength.AI->ImpactIn);
    TestEqual(TEXT("mid-windup strength does not change the pending blow"), StartingHP - LateStrength.Victim->HP, Damage, .001f);
    TestEqual(TEXT("strength already active at commitment changes the blow"), StartingHP - EarlyStrength.Victim->HP,
        Damage * EarlyStrength.Attacker->BuffDamageMul(), .001f);

    // The effect changes the rolled damage before the strength multiplier.
    // The blow keeps that sample even when the effect expires before impact.
    const FFight Enhanced = NewFight(false);
    if (!TestTrue(TEXT("scripted damage combatants"), Enhanced.IsValid())) return false;
    Enhanced.Attacker->AddBuff(StrengthName, Strength);
    Enhanced.Attacker->ScriptBlowBonus = 2.5f;
    if (!Commit(Enhanced)) return false;
    Enhanced.Attacker->ScriptBlowBonus = 0.f;
    Enhanced.AI->FightTick(Enhanced.AI->ImpactIn);
    TestEqual(TEXT("flat damage before strength, sampled once"), StartingHP - Enhanced.Victim->HP,
        (Damage + 2.5f) * 1.3f, .001f);

    // PAR-f6bed84 (Q-172), game.exe DeliverAttack 0x54f450: a natural ranged attack (a sling, a spit: no bow or
    // crossbow item) lands at the hit frame like a blow, and no stone or dart is drawn (only the clip).
    {
        const FFight Sling = NewFight(false);
        if (!TestTrue(TEXT("natural ranged combatants"), Sling.IsValid())) return false;
        Sling.Attacker->Stats.bRanged = true;
        Sling.Attacker->Stats.HeldWeaponType = -1;
        if (!Commit(Sling)) return false;
        Sling.AI->FightTick(Sling.AI->ImpactIn);
        TestEqual(TEXT("PAR-f6bed84: the sling's blow lands at the hit frame (before: at the missile's arrival)"),
            StartingHP - Sling.Victim->HP, Damage, .001f);
        TestEqual(TEXT("PAR-f6bed84: no damaging missile"), Sling.AI->Shots, 0);
        int32 Drawn = 0;
        for (TActorIterator<AEIMissile> It(World); It; ++It) ++Drawn;
        TestEqual(TEXT("PAR-f6bed84: no stone or dart is drawn, as in game.exe (before 2026-12-09's check: a visual shot)"), Drawn, 0);
        TArray<FEISavedPhysicalShot> Flights;
        AEIMissile::SaveRunning(World, Flights, [&](const AEIUnit* U)
        {
            FEISavedMissileActorRef Ref;
            if (U == Sling.Attacker || U == Sling.Victim) { Ref.Kind = EISavedMissileActorKind::Unit; Ref.Index = U == Sling.Attacker ? 0 : 1; }
            return Ref;
        });
        TestEqual(TEXT("PAR-f6bed84: no flight is saved"), Flights.Num(), 0);
        const float After = Sling.Victim->HP;
        for (int32 I = 0; I < 60; ++I)
            for (TActorIterator<AEIMissile> It(World); It; ++It) It->Tick(ei::play::LogicTick);
        TestEqual(TEXT("PAR-f6bed84: its arrival deals nothing more"), Sling.Victim->HP, After);
    }

    auto* Data = UEIGameDataSubsystem::Get(World);
    if (!Data || !Data->IsOpen() || !Data->Game().db)
    {
        AddWarning(TEXT("Weapon selection cases need the original item database open (-EIRoot)."));
        return !HasAnyErrors();
    }
    const FString Sword = TEXT("short sword.iron");
    const FString Axe = TEXT("stone axe.rock");
    const FString Bow = TEXT("long bow.iron");
    constexpr float ReplacementDamage = 25.0f;
    const auto Equip = [&](const FFight& F, const FString& Held, const FString& Spare)
    {
        F.Attacker->Prototype = TEXT("Human Hero");
        F.Attacker->Skills.Init(0, 6);
        F.Attacker->Weapons = {Held, Spare};
        F.Attacker->RefreshEquipment();
        // Exact damage and distinct type vectors make a hybrid measurable without RNG.
        F.Attacker->Stats.DamageMin = F.Attacker->Stats.DamageMax = Damage;
        F.Attacker->Stats.DamageTypes.Init(0.0f, 7);
        F.Attacker->Stats.DamageTypes[2] = 1.0f;
        F.Attacker->Stats.HitRandom = 0.0f;
        F.Attacker->Stats.ToHit = 1000.0f;
    };
    const auto Switch = [&](const FFight& F, const FString& Spare, bool bRanged)
    {
        if (!TestTrue(TEXT("production selector changes the held weapon during windup"),
            F.AI->bBlowCommitted && F.AI->ImpactIn > 0.0f && F.Attacker->SelectWeapon(Spare)
            && F.Attacker->Weapons[0] == Spare && F.Attacker->Stats.bRanged == bRanged)) return false;
        F.Attacker->Stats.DamageMin = F.Attacker->Stats.DamageMax = ReplacementDamage;
        F.Attacker->Stats.DamageTypes.Init(0.0f, 7);
        F.Attacker->Stats.DamageTypes[5] = 1.0f;
        F.Attacker->Stats.ToHit = 0.0f;
        return true;
    };
    const auto CheckMelee = [&](const FFight& F)
    {
        TestEqual(TEXT("committed melee remains melee"), F.AI->Shots, 0);
        TestEqual(TEXT("committed melee retains its raw damage"), StartingHP - F.Victim->HP, Damage, .001f);
        if (TestEqual(TEXT("committed melee hits once"), F.Victim->FlyingNumbers.Num(), 1))
        {
            TestEqual(TEXT("committed melee retains its original damage type"), int32(F.Victim->FlyingNumbers[0].Flags & 4), 0);
        }
    };
    const auto CommitMelee = [&](const FFight& F, const FString& Spare)
    {
        if (!F.IsValid()) return false;
        Equip(F, Sword, Spare);
        return TestFalse(TEXT("fixture sword is melee"), F.Attacker->Stats.bRanged) && Commit(F);
    };

    for (const FString& Spare : {Axe, Bow})
    {
        const FFight Switched = NewFight(false);
        if (!CommitMelee(Switched, Spare) || !Switch(Switched, Spare, Spare == Bow)) return false;
        Switched.AI->FightTick(Switched.AI->ImpactIn);
        CheckMelee(Switched);
    }


    const FFight Reverse = NewFight(false);
    if (!TestTrue(TEXT("bow-to-sword test combatants"), Reverse.IsValid())) return false;
    Equip(Reverse, Bow, Sword);
    if (!TestTrue(TEXT("fixture bow is ranged"), Reverse.Attacker->Stats.bRanged)
        || !Commit(Reverse) || !Switch(Reverse, Sword, false)) return false;
    Reverse.AI->FightTick(Reverse.AI->ImpactIn);
    TestEqual(TEXT("committed bow releases one ordered arrow"), Reverse.AI->Shots, 1);
    TestEqual(TEXT("the victim takes damage at arrow arrival"), Reverse.Victim->HP, StartingHP);
    TArray<FEISavedPhysicalShot> Released;
    AEIMissile::SaveRunning(World, Released, [&](const AEIUnit* U)
    {
        FEISavedMissileActorRef Ref;
        if (U == Reverse.Attacker || U == Reverse.Victim)
        {
            Ref.Kind = EISavedMissileActorKind::Unit;
            Ref.Index = U == Reverse.Attacker ? 0 : 1;
        }
        return Ref;
    });
    if (TestEqual(TEXT("ordered arrow has one physical flight record"), Released.Num(), 1))
    {
        const FEISavedPhysicalShot& Shot = Released[0];
        TestEqual(TEXT("ordered arrow carries committed damage"), Shot.RawDamage, Damage, .001f);
        TestTrue(TEXT("ordered arrow carries committed type and hit result"),
            Shot.DamageTypes.Num() == 7 && Shot.DamageTypes[2] == 1.0f && Shot.DamageTypes[5] == 0.0f && Shot.bHit);
    }

    // AUD-fdbd701: the part is rolled when the arrow leaves; a part severed in flight takes nothing on arrival.
    for (const bool bSever : {false, true})
    {
        const FFight Archer = NewFight(false);
        if (!TestTrue(TEXT("archer combatants"), Archer.IsValid())) return false;
        Equip(Archer, Bow, Sword);
        if (!TestTrue(TEXT("the archer holds a bow"), Archer.Attacker->Stats.bRanged) || !Commit(Archer)) return false;
        Archer.Victim->Stats.MaxHP = Archer.Victim->HP = 5000.0f;
        Archer.Victim->Body = ei::play::makeBody({ei::play::PartSpec{0, 0, 0.4f, 0.5f}, {1, 0, 1.0f, 1.0f}, {2, 0, 0.3f, 0.1f},
            {3, 0, 0.3f, 0.1f}, {4, 0, 0.3f, 0.1f}, {5, 0, 0.3f, 0.1f}}, 5000.0f);
        Archer.AI->FightTick(Archer.AI->ImpactIn + 0.005f);  // the arrow leaves
        TArray<FEISavedPhysicalShot> Flying;
        AEIMissile::SaveRunning(World, Flying, [&](const AEIUnit* U)
        {
            FEISavedMissileActorRef Ref;
            if (U == Archer.Attacker || U == Archer.Victim)
            {
                Ref.Kind = EISavedMissileActorKind::Unit;
                Ref.Index = U == Archer.Attacker ? 20 : 21;
            }
            return Ref;
        });
        const FEISavedPhysicalShot* Mine = Flying.FindByPredicate([](const FEISavedPhysicalShot& S) { return S.Target.Index == 21; });
        if (!TestTrue(TEXT("the arrow's record carries a part rolled at launch (before: -1)"), Mine && Mine->Aim >= 0 && Mine->Aim < 6)) return false;
        const int32 Planned = Mine->Aim;
        if (bSever) Archer.Victim->Body.parts[size_t(Planned)].state = 1;  // another blow severs it in flight
        for (int32 Step = 0; Step < 80; ++Step)
            for (TActorIterator<AEIMissile> It(World); It; ++It) It->Tick(ei::play::LogicTick);
        if (bSever)
        {
            TestEqual(TEXT("a severed planned part takes nothing (before: an intact neighbour was drawn)"), Archer.Victim->HP, 5000.0f);
            TestEqual(TEXT("the arrival counts as a blow at a gone part"), Archer.AI->AimGoneBlows, 1);
        }
        else
        {
            TestTrue(TEXT("an intact planned part takes the arrow"), Archer.Victim->HP < 5000.0f);
            TestEqual(TEXT("on the planned part"), Archer.AI->LastHitPart, Planned);
        }
    }

    const FFight LiveSwitch = NewFight(false);
    const FFight SavedSwitch = NewFight(false);
    if (!TestTrue(TEXT("save switch test combatants"), LiveSwitch.IsValid() && SavedSwitch.IsValid())
        || !CommitMelee(LiveSwitch, Bow) || !Switch(LiveSwitch, Bow, true)) return false;
    LiveSwitch.AI->ScriptStop();
    auto* Save = NewObject<UEISaveGame>();
    LiveSwitch.Attacker->SaveState(Save->Party.AddDefaulted_GetRef());
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("detached switched blow writes to a real archive"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
    const auto* Reloaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("detached switched blow reloads with the bow still active"), Reloaded && Reloaded->Party.Num() == 1
        && Reloaded->Party[0].Weapons.Num() == 2 && Reloaded->Party[0].Weapons[0] == Bow
        && Reloaded->Party[0].PhaseBlowIn > 0.0f)) return false;
    const FEISavedUnit& Phase = Reloaded->Party[0];
    Equip(SavedSwitch, Phase.Weapons[0], Phase.Weapons[1]);
    if (!TestTrue(TEXT("reloaded equipment is ranged"), SavedSwitch.Attacker->Stats.bRanged)) return false;
    SavedSwitch.AI->ResumeSavedAction(Phase, nullptr, SavedSwitch.Victim);
    LiveSwitch.AI->Tick(Phase.PhaseBlowIn);
    SavedSwitch.AI->Tick(Phase.PhaseBlowIn);
    CheckMelee(LiveSwitch);
    CheckMelee(SavedSwitch);
    SavedSwitch.AI->Tick(ei::play::LogicTick);
    TestEqual(TEXT("restored switched attack resolves once"), SavedSwitch.Victim->FlyingNumbers.Num(), 1);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSavedDirectStrikeTest, "CursedLands.Campaign.Combat.SavedDirectStrike",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICampaignSavedDirectStrikeTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
            {
                Game = Open->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance for isolated campaign mode"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated direct combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native campaign mode installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    Mode->CurrentZone = TEXT("gz1g");

    constexpr float StartingHP = 100.0f;
    constexpr float Damage = 10.0f;
    constexpr int32 Aim = 4;
    const FVector SavedViewOffset(350.0, 0.0, 150.0);
    const FVector SavedView(0.0, 1.0, 0.0);
    const FVector TurnedView(0.0, -1.0, 0.0);
    const auto Spawn = [&](const FVector& At, bool bPlayer, bool bRanged)
    {
        const FTransform Pose(FRotator(0.0, bPlayer ? 0.0 : 180.0, 0.0), At);
        AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Pose, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return U;
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->bPlayerUnit = bPlayer;
        U->Side = bPlayer ? 0 : 1;
        U->Stats.bRanged = bRanged;
        U->Stats.DamageMin = U->Stats.DamageMax = Damage;
        U->Stats.HitRandom = 0.0f;
        U->Stats.ToHit = 1000.0f;
        U->Stats.Parry = 0.0f;
        U->Stats.MaxHP = U->HP = StartingHP;
        U->FinishSpawning(Pose);
        return U;
    };
    const auto Controller = [&](AEIUnit* U)
    {
        AEIUnitAI* AI = U ? World->SpawnActor<AEIUnitAI>() : nullptr;
        if (AI) AI->Possess(U);
        return AI;
    };
    // The remote envelope must reach the same view model used by local combat.
    auto* ViewUnit=Spawn(FVector(50000,50000,100),true,true);
    auto* ViewAI=Controller(ViewUnit);
    if(!TestNotNull(TEXT("remote camera authority fixture"),ViewAI))return false;
    ViewAI->SetDirectControlled(true);
    ei::coop::Command View;View.action=ei::coop::Action::DirectMove;View.hasView=true;
    View.viewOffset={-3,.2f,1};View.viewDirection={.6f,0,-.8f};
    EICoopCommand::Execute(*Mode,*ViewUnit,nullptr,View,false);
    TestTrue(TEXT("remote camera retains exact relative origin"),ViewAI->DirectViewOffset.Equals(FVector(-300,20,100),.001));
    TestTrue(TEXT("remote camera retains pitch"),ViewAI->DirectViewDirection.Equals(FVector(.6,0,-.8),.001));
    TestTrue(TEXT("network view expiry uses wall time"),FMath::IsNearlyEqual(ViewAI->DirectViewUntil,World->GetRealTimeSeconds()+.5));
    View.action=ei::coop::Action::DirectAttack;View.x=1;
    EICoopCommand::Execute(*Mode,*ViewUnit,nullptr,View,false);
    TestTrue(TEXT("remote strike carries full ray rather than flat fallback"),ViewAI->DirectStrikeDirection.Equals(FVector(.6,0,-.8),.001));
    ViewAI->Destroy();ViewUnit->Destroy();
    const auto RoundTrip = [&](const FEISavedUnit& Record, FEISavedUnit& Back)
    {
        UEISaveGame* Save = NewObject<UEISaveGame>();
        Save->Party.Add(Record);
        TArray<uint8> Bytes;
        if (!TestTrue(TEXT("campaign action archive writes"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
        const UEISaveGame* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
        if (!TestTrue(TEXT("campaign action archive reloads"), Loaded && Loaded->Party.Num() == 1)) return false;
        Back = Loaded->Party[0];
        return true;
    };
    const auto CommitQueued = [&](AEIUnitAI* AI)
    {
        AI->bLogicFrame = true;
        AI->DirectStrikeTick(ei::play::LogicTick);
        return TestTrue(TEXT("windup committed before contact or launch"),
            AI->DirectSwings == 1 && !AI->DirectStrikeDue() && AI->DirectImpactIn > 0.0f
            && AI->DirectContacts == 0 && AI->Shots == 0);
    };
    const auto Queue = [&](AEIUnitAI* AI)
    {
        AI->SetDirectControlled(true);
        const auto* Shooter=Cast<AEIUnit>(AI->GetPawn());
        const bool Ranged=Shooter && Shooter->Stats.bRanged;
        // Melee now shares camera-to-muzzle convergence with the reticle.
        // Aim its fixture at the victim ahead; keep the distinct sideways ray
        // for ranged save/view retention assertions below.
        AI->UpdateDirectAim(Ranged?SavedViewOffset:FVector::ZeroVector,Ranged?SavedView:FVector::ForwardVector);
        return TestTrue(TEXT("actual free-aim attack accepted"), AI->DirectAttack(FVector::ForwardVector, Aim));
    };
    const auto Commit = [&](AEIUnitAI* AI) { return Queue(AI) && CommitQueued(AI); };

    AEIUnit* LiveMelee = Spawn(FVector(0, 0, 200), true, false);
    AEIUnit* RestoredMelee = Spawn(FVector(0, 20000, 200), true, false);
    AEIUnit* LiveVictim = Spawn(FVector(100, 0, 200), false, false);
    AEIUnit* RestoredVictim = Spawn(FVector(100, 20000, 200), false, false);
    AEIUnitAI* LiveMeleeAI = Controller(LiveMelee);
    AEIUnitAI* RestoredMeleeAI = Controller(RestoredMelee);
    if (!TestTrue(TEXT("isolated melee actors"), LiveMeleeAI && RestoredMeleeAI && LiveVictim && RestoredVictim)
        || !Commit(LiveMeleeAI)) return false;
    LiveMelee->HoldActionAtLeast(0.6f);  // Fixture actors have no attack clip asset.
    LiveMeleeAI->Tick(LiveMeleeAI->DirectImpactIn * 0.25f);
    const float MeleeLeft = LiveMeleeAI->DirectImpactIn;
    FEISavedUnit MeleeRecord, LoadedMelee;
    LiveMelee->SaveState(MeleeRecord);
    if (!RoundTrip(MeleeRecord, LoadedMelee)) return false;
    RestoredMeleeAI->ResumeSavedAction(LoadedMelee, nullptr, nullptr);
    TestTrue(TEXT("melee lock and cooldown survive the save"), RestoredMelee->InAction()
        && FMath::IsNearlyEqual(RestoredMeleeAI->Cooldown, LiveMeleeAI->Cooldown));
    const float Half = MeleeLeft * 0.5f;
    RestoredMeleeAI->Tick(Half);
    TestEqual(TEXT("restored swing does not land early"), RestoredVictim->HP, StartingHP);
    LiveMeleeAI->Tick(MeleeLeft);
    RestoredMeleeAI->Tick(MeleeLeft - Half);
    TestEqual(TEXT("uninterrupted melee contact"), LiveVictim->HP, StartingHP - Damage);
    TestEqual(TEXT("restored melee lands on the saved deadline"), RestoredVictim->HP, LiveVictim->HP);
    TestEqual(TEXT("restored melee uses one contact"), RestoredMeleeAI->DirectContacts, 1);
    RestoredMeleeAI->Tick(ei::play::LogicTick);
    TestEqual(TEXT("restored melee does not repeat"), RestoredVictim->FlyingNumbers.Num(), 1);
    TestEqual(TEXT("restore does not start a new melee swing"), RestoredMeleeAI->DirectSwings, 0);

    AEIUnit* LiveBow = Spawn(FVector(0, 40000, 200), true, true);
    AEIUnit* RestoredBow = Spawn(FVector(0, 60000, 200), true, true);
    AEIUnitAI* LiveBowAI = Controller(LiveBow);
    AEIUnitAI* RestoredBowAI = Controller(RestoredBow);
    if (!TestTrue(TEXT("isolated ranged actors"), LiveBowAI && RestoredBowAI) || !Commit(LiveBowAI)) return false;
    LiveBow->HoldActionAtLeast(0.6f);
    const float BowLeft = LiveBowAI->DirectImpactIn;
    // The current camera turns after commitment. With direct control released, the shot uses the queued fallback.
    LiveBowAI->UpdateDirectAim(FVector::ZeroVector, TurnedView);
    LiveBowAI->SetDirectControlled(false);
    FEISavedUnit BowRecord, LoadedBow;
    LiveBow->SaveState(BowRecord);
    if (!RoundTrip(BowRecord, LoadedBow)) return false;
    RestoredBowAI->UpdateDirectAim(FVector::ZeroVector, TurnedView);
    RestoredBowAI->ResumeSavedAction(LoadedBow, nullptr, nullptr);
    TestFalse(TEXT("restore leaves direct control off"), RestoredBowAI->bDirectControlled);
    TestTrue(TEXT("ranged cooldown restores without replaying the input"), RestoredBowAI->DirectInputBusy()
        && !RestoredBowAI->DirectStrikeDue() && FMath::IsNearlyEqual(RestoredBowAI->Cooldown, LiveBowAI->Cooldown));
    const int32 Launches = AEIMissile::DirectLaunched;
    LiveBowAI->Tick(BowLeft);
    TestEqual(TEXT("uninterrupted bow releases one arrow"), AEIMissile::DirectLaunched, Launches + 1);
    RestoredBowAI->Tick(BowLeft);
    TestEqual(TEXT("restored bow releases one arrow"), AEIMissile::DirectLaunched, Launches + 2);
    RestoredBowAI->Tick(ei::play::LogicTick);
    TestEqual(TEXT("restored bow releases no second arrow"), AEIMissile::DirectLaunched, Launches + 2);
    TestEqual(TEXT("restore does not start a new ranged swing"), RestoredBowAI->DirectSwings, 0);

    const FVector Expected = (SavedViewOffset + SavedView * 6000.0).GetSafeNormal();
    int32 RestoredArrows = 0;
    for (TActorIterator<AEIMissile> It(World); It; ++It)
    {
        if (!It->GetActorLocation().Equals(EIDirectAim::Muzzle(RestoredBow), 0.01)) continue;
        const ei::direct::Shot* Shot = It->DirectSnapshot();
        if (!TestNotNull(TEXT("restored release creates a physical free-aim arrow"), Shot)) continue;
        ++RestoredArrows;
        TestEqual(TEXT("released arrow carries the saved aim"), Shot->aim, Aim);
        TestEqual(TEXT("released arrow rolls damage at release"), Shot->raw, Damage);
        TestTrue(TEXT("released arrow uses both saved fallback view vectors"), It->DirectFlightDirection().Equals(Expected, 0.001));
    }
    TestEqual(TEXT("one arrow at the restored muzzle"), RestoredArrows, 1);

    FEISavedUnit Released, LoadedReleased;
    LiveBow->SaveState(Released);
    FEISavedUnit Legacy;
    Legacy.PhaseZone = LoadedBow.PhaseZone;
    Legacy.PhaseLock = LoadedBow.PhaseLock;
    Legacy.PhaseCooldown = LoadedBow.PhaseCooldown;
    Legacy.PhaseClip = LoadedBow.PhaseClip;
    Legacy.PhaseKind = LoadedBow.PhaseKind;
    FEISavedUnit LoadedLegacy;
    if (!RoundTrip(Released, LoadedReleased) || !RoundTrip(Legacy, LoadedLegacy)) return false;
    AEIUnitAI* ReleasedAI = Controller(Spawn(FVector(0, 80000, 200), true, true));
    AEIUnitAI* LegacyAI = Controller(Spawn(FVector(0, 100000, 200), true, true));
    AEIUnitAI* OtherZoneAI = Controller(Spawn(FVector(0, 120000, 200), true, true));
    if (!TestTrue(TEXT("save compatibility controls"), ReleasedAI && LegacyAI && OtherZoneAI)) return false;
    const int32 BeforeControls = AEIMissile::DirectLaunched;
    ReleasedAI->ResumeSavedAction(LoadedReleased, nullptr, nullptr);
    ReleasedAI->Tick(BowLeft + ei::play::LogicTick);
    TestEqual(TEXT("a phase saved after release does not launch again"), AEIMissile::DirectLaunched, BeforeControls);
    LegacyAI->ResumeSavedAction(LoadedLegacy, nullptr, nullptr);
    TestTrue(TEXT("a legacy clip-only record restores its lock"), LegacyAI->DirectInputBusy());
    LegacyAI->Tick(BowLeft + ei::play::LogicTick);
    TestEqual(TEXT("a legacy clip-only record schedules no arrow"), AEIMissile::DirectLaunched, BeforeControls);
    LoadedBow.PhaseZone = TEXT("another_zone");
    OtherZoneAI->ResumeSavedAction(LoadedBow, nullptr, nullptr);
    OtherZoneAI->Tick(BowLeft + ei::play::LogicTick);
    TestEqual(TEXT("a different zone never replays the shot"), AEIMissile::DirectLaunched, BeforeControls);
    AEIUnitAI* OlderPendingAI = Controller(Spawn(FVector(0, 130000, 200), true, true));
    if (!TestNotNull(TEXT("legacy pending arrow fixture"), OlderPendingAI)) return false;
    LoadedBow.PhaseZone = Mode->CurrentZone;
    LoadedBow.PhaseDirectWeapon = {};
    OlderPendingAI->ResumeSavedAction(LoadedBow, nullptr, nullptr);
    OlderPendingAI->Tick(BowLeft + ei::play::LogicTick);
    OlderPendingAI->Tick(ei::play::LogicTick);
    TestEqual(TEXT("a legacy pending strike without weapon data still releases once"), AEIMissile::DirectLaunched, BeforeControls + 1);
    AEIUnitAI* BadPendingAI = Controller(Spawn(FVector(0, 135000, 200), true, true));
    if (!TestNotNull(TEXT("malformed pending strike fixture"), BadPendingAI)) return false;
    LoadedBow.PhaseDirectWeapon.bPresent = true;
    BadPendingAI->ResumeSavedAction(LoadedBow, nullptr, nullptr);
    BadPendingAI->Tick(BowLeft + ei::play::LogicTick);
    TestEqual(TEXT("malformed committed weapon data schedules no strike"), AEIMissile::DirectLaunched, BeforeControls + 1);

    auto* Data = UEIGameDataSubsystem::Get(World);
    if (!Data || !Data->IsOpen() || !Data->Game().db)
    {
        AddWarning(TEXT("Free-aim weapon-switch cases need the original item database open (-EIRoot)."));
        return !HasAnyErrors();
    }
    const FString Bow = TEXT("long bow.iron");
    const FString Sword = TEXT("unique sword.steel");
    const auto& Db = *Data->Game().db;
    if (!TestTrue(TEXT("stock bow and sword decode as weapons"),
        ei::shops::kind(Db, TCHAR_TO_UTF8(*Bow)) == "weapon"
        && ei::shops::kind(Db, TCHAR_TO_UTF8(*Sword)) == "weapon")) return false;
    const auto Equip = [&](AEIUnit* Unit, bool bBow)
    {
        Unit->Prototype = TEXT("Human Hero");
        Unit->Skills.Init(0, 6);
        Unit->Weapons = {bBow ? Bow : Sword, bBow ? Sword : Bow};
        Unit->WeaponWear.Init(0.0f, Unit->Weapons.Num());
        Unit->EnsureWeaponCellInstances();
        Unit->RefreshEquipment();
        const bool bRightClass = TestTrue(TEXT("the held item arms the unit with the expected attack class"),
            Unit->Stats.bArmed && Unit->Stats.bRanged == bBow);
        const bool bDistinctInstances = TestTrue(TEXT("the two weapons have distinct instance identities"),
            Unit->WeaponInstances.Num() == 2
            && Unit->WeaponInstances[0].IsValid() && Unit->WeaponInstances[1].IsValid()
            && Unit->WeaponInstances[0] != Unit->WeaponInstances[1]);
        return bRightClass && bDistinctInstances;
    };
    const auto SetDamage = [](AEIUnit* Unit, float Amount, int32 Type)
    {
        Unit->Stats.DamageMin = Unit->Stats.DamageMax = Amount;
        Unit->Stats.DamageTypes.Init(0.0f, 7);
        Unit->Stats.DamageTypes[Type] = 1.0f;
    };
    const auto CheckRelease = [&](AEIUnitAI* AI, AEIUnit* Attacker, AEIUnit* Victim, bool bBow, float Left,
        const FGuid& WeaponInstance, float WeaponReach, float DamageScale = 1.0f)
    {
        const int32 Before = AEIMissile::DirectLaunched;
        const float First = Left * 0.5f;
        AI->Tick(First);
        TestEqual(TEXT("switched strike cannot launch early"), AEIMissile::DirectLaunched, Before);
        TestEqual(TEXT("switched strike cannot hit early"), Victim->HP, StartingHP);
        AI->Tick(Left - First);
        TestEqual(TEXT("only a committed bow launches an arrow"), AEIMissile::DirectLaunched, Before + (bBow ? 1 : 0));
        TestEqual(TEXT("only a committed sword contacts the nearby victim"), AI->DirectContacts, bBow ? 0 : 1);
        TestEqual(TEXT("committed sword keeps its original damage"), Victim->HP, bBow ? StartingHP : StartingHP - Damage);
        if (bBow)
        {
            const ei::direct::Shot* Arrow = nullptr;
            for (TActorIterator<AEIMissile> It(World); It; ++It)
                if (It->GetActorLocation().Equals(EIDirectAim::Muzzle(Attacker), 0.01)) Arrow = It->DirectSnapshot();
            if (TestNotNull(TEXT("committed bow releases from this attacker"), Arrow))
            {
                TestEqual(TEXT("committed arrow keeps bow damage and applies the active damage buff"), Arrow->raw, Damage * DamageScale);
                TestEqual(TEXT("committed arrow keeps bow damage type"), Arrow->types[3], 1.0f);
                TestEqual(TEXT("committed arrow keeps aim"), Arrow->aim, Aim);
                FEISavedMissileActorRef Ref;
                Ref.Kind = EISavedMissileActorKind::Party;
                Ref.Index = 0;
                TArray<FEISavedPhysicalShot> Shots;
                AEIMissile::SaveRunning(World, Shots, [&](const AEIUnit* Unit)
                {
                    return Unit == Attacker ? Ref : FEISavedMissileActorRef();
                });
                if (TestEqual(TEXT("the released arrow belongs to the attacking hero"), Shots.Num(), 1))
                {
                    TestTrue(TEXT("the arrow preserves the original weapon instance for enchantment"),
                        Shots[0].LaunchWeaponInstance == WeaponInstance);
                    TestEqual(TEXT("the arrow preserves the original bow range"), Shots[0].Remaining,
                        FMath::Clamp(WeaponReach, 100.0f, 10000.0f));
                }
            }
        }
        AI->Tick(ei::play::LogicTick);
        TestEqual(TEXT("switched strike does not launch twice"), AEIMissile::DirectLaunched, Before + (bBow ? 1 : 0));
        TestEqual(TEXT("switched strike does not contact twice"), AI->DirectContacts, bBow ? 0 : 1);
    };
    double Lane = 140000.0;
    for (const bool bBow : {true, false})
    {
        const FVector LiveAt(0.0, Lane, 200.0), ReloadAt(0.0, Lane + 20000.0, 200.0);
        Lane += 40000.0;
        AEIUnit* Attacker = Spawn(LiveAt, true, bBow);
        AEIUnit* Victim = Spawn(LiveAt + FVector(100.0, 0.0, 0.0), false, false);
        AEIUnit* Reloaded = Spawn(ReloadAt, true, !bBow);
        AEIUnit* ReloadedVictim = Spawn(ReloadAt + FVector(100.0, 0.0, 0.0), false, false);
        AEIUnitAI* AttackAI = Controller(Attacker);
        AEIUnitAI* ReloadedAI = Controller(Reloaded);
        if (!TestTrue(TEXT("live and saved weapon-switch fixtures"),
            AttackAI && Victim && ReloadedAI && ReloadedVictim) || !Equip(Attacker, bBow)) return false;
        const FGuid OriginalWeapon = Attacker->WeaponInstances[0];
        const FGuid Replacement = Attacker->WeaponInstances[1];
        const float WeaponReach = Attacker->Stats.Reach;
        SetDamage(Attacker, Damage, 3);
        if (!Commit(AttackAI)) return false;
        if (!TestTrue(TEXT("weapon selection remains available after the strike commits"),
            Attacker->SelectWeaponInstance(Replacement) && Attacker->Stats.bRanged != bBow
            && Attacker->WeaponInstances[0] == Replacement)) return false;
        SetDamage(Attacker, 25.0f, 5);
        const float Left = AttackAI->DirectImpactIn;
        FEISavedUnit Record, Loaded;
        Attacker->SaveState(Record);
        if (!RoundTrip(Record, Loaded)) return false;
        CheckRelease(AttackAI, Attacker, Victim, bBow, Left, OriginalWeapon, WeaponReach);
        Reloaded->Prototype = Attacker->Prototype;
        Reloaded->RestoreState(Loaded);
        Reloaded->SetActorLocation(ReloadAt);
        if (!TestTrue(TEXT("reload restores the replacement in hand before restoring the strike"),
            Reloaded->WeaponInstances.Num() == 2 && Reloaded->WeaponInstances[0] == Replacement
            && Reloaded->Stats.bRanged != bBow)) return false;
        SetDamage(Reloaded, 25.0f, 5);
        ReloadedAI->ResumeSavedAction(Loaded, nullptr, nullptr);
        TestTrue(TEXT("reload keeps the committed impact deadline"), FMath::IsNearlyEqual(ReloadedAI->DirectImpactIn, Left));
        CheckRelease(ReloadedAI, Reloaded, ReloadedVictim, bBow, Left, OriginalWeapon, WeaponReach);
    }

    const FVector BufferedAt(0.0, Lane, 200.0);
    AEIUnit* Buffered = Spawn(BufferedAt, true, false);
    AEIUnit* BufferedVictim = Spawn(BufferedAt + FVector(100.0, 0.0, 0.0), false, false);
    AEIUnitAI* BufferedAI = Controller(Buffered);
    if (!TestTrue(TEXT("buffered strike fixture"), BufferedAI && BufferedVictim)
        || !Equip(Buffered, false) || !Queue(BufferedAI)) return false;
    const FGuid BufferedBow = Buffered->WeaponInstances[1];
    if (!TestTrue(TEXT("weapon selection remains available before commitment"),
        BufferedAI->DirectStrikeDue() && Buffered->SelectWeaponInstance(BufferedBow) && Buffered->Stats.bRanged)) return false;
    SetDamage(Buffered, Damage, 3);
    if (!CommitQueued(BufferedAI)) return false;
    auto& Strength = Buffered->Buffs["strength"];
    Strength.ticks = 100;
    Strength.dmgMul = 2.0f;
    CheckRelease(BufferedAI, Buffered, BufferedVictim, true, BufferedAI->DirectImpactIn,
        BufferedBow, Buffered->Stats.Reach, Strength.dmgMul);

    enum class EArrowCase { BowHeld, SwordHeld, SwordHeldAfterReload };
    for (const EArrowCase Case : {EArrowCase::BowHeld, EArrowCase::SwordHeld, EArrowCase::SwordHeldAfterReload})
    {
        Lane += 20000.0;
        const FVector At(0.0, Lane, 200.0);
        AEIUnit* Shooter = Spawn(At, true, true);
        AEIUnit* Defender = Spawn(At + FVector(800.0, 0.0, 0.0), false, false);
        AEIUnitAI* ShooterAI = Controller(Shooter);
        if (!TestTrue(TEXT("physical arrow accuracy fixture"), ShooterAI && Defender) || !Equip(Shooter, true)) return false;
        Defender->Stats.HeldWeaponType = Defender->Stats.WeaponTypeId = -1;
        Defender->Stats.Parry = 300.0f;
        Shooter->Stats.ToHit = 1000.0f;
        Shooter->Stats.HitRandom = 0.0f;
        SetDamage(Shooter, Damage, 2);
        const FGuid SwordInstance = Shooter->WeaponInstances[1];
        if (!TestTrue(TEXT("bow accuracy exceeds the defender's rating"),
            Shooter->AttackRating(1) > Defender->DefenceRating(1))) return false;
        ShooterAI->SetDirectControlled(true);
        if (!TestTrue(TEXT("ordinary physical free-aim attack is accepted"), ShooterAI->DirectAttack(FVector::ForwardVector, -1))
            || !CommitQueued(ShooterAI)) return false;
        ShooterAI->Tick(ShooterAI->DirectImpactIn);
        const auto FindArrow = [&](const FVector& Position)
        {
            for (TActorIterator<AEIMissile> It(World); It; ++It)
                if (!It->IsActorBeingDestroyed() && It->IsDirectShot() && It->GetActorLocation().Equals(Position, 0.01)) return *It;
            return static_cast<AEIMissile*>(nullptr);
        };
        AEIMissile* Arrow = FindArrow(EIDirectAim::Muzzle(Shooter));
        if (!TestNotNull(TEXT("committed bow releases a physical arrow"), Arrow)) return false;
        Arrow->Tick(0.1f);
        if (!TestTrue(TEXT("arrow is airborne before selection and has not reached the defender"),
            !Arrow->IsActorBeingDestroyed() && Arrow->GetActorLocation().X > At.X && ShooterAI->DirectContacts == 0)) return false;
        if (Case != EArrowCase::BowHeld)
        {
            if (!TestTrue(TEXT("actual sword selection succeeds while the arrow is airborne"),
                Shooter->SelectWeaponInstance(SwordInstance) && !Shooter->Stats.bRanged)) return false;
            Shooter->Stats.ToHit = Shooter->Stats.HitRandom = 0.0f;
        }
        if (Case == EArrowCase::SwordHeldAfterReload)
        {
            FEISavedMissileActorRef ShooterRef;
            ShooterRef.Kind = EISavedMissileActorKind::Party;
            ShooterRef.Index = 0;
            auto* Save = NewObject<UEISaveGame>();
            Shooter->SaveState(Save->Party.AddDefaulted_GetRef());
            AEIMissile::SaveRunning(World, Save->PhysicalShots, [&](const AEIUnit* Unit)
            {
                return Unit == Shooter ? ShooterRef : FEISavedMissileActorRef();
            });
            TArray<uint8> Bytes;
            if (!TestTrue(TEXT("airborne arrow and switched shooter save together"),
                Save->PhysicalShots.Num() == 1 && UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
            const auto* Back = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
            if (!TestTrue(TEXT("physical arrow and shooter reload together"),
                Back && Back->Party.Num() == 1 && Back->PhysicalShots.Num() == 1)) return false;
            Arrow->Destroy();
            ShooterAI->Destroy();
            Shooter->Destroy();
            Shooter = Spawn(At, true, false);
            ShooterAI = Controller(Shooter);
            if (!TestNotNull(TEXT("fresh shooter for the airborne arrow"), ShooterAI)) return false;
            Shooter->Prototype = TEXT("Human Hero");
            Shooter->RestoreState(Back->Party[0]);
            if (!TestTrue(TEXT("sword remains in hand after reloading the airborne arrow"),
                Shooter->WeaponInstances.Num() == 2 && Shooter->WeaponInstances[0] == SwordInstance
                && !Shooter->Stats.bRanged)) return false;
            Shooter->Stats.ToHit = Shooter->Stats.HitRandom = 0.0f;
            AEIMissile::RestoreRunning(World, Back->PhysicalShots, [&](const FEISavedMissileActorRef& Ref)
            {
                return Ref.Kind == ShooterRef.Kind && Ref.Index == ShooterRef.Index ? Shooter : nullptr;
            });
            Arrow = FindArrow(Back->PhysicalShots[0].Position);
            if (!TestNotNull(TEXT("arrow resumes at the saved point in its flight"), Arrow)) return false;
        }
        if (Case != EArrowCase::BowHeld)
            TestTrue(TEXT("the equipped sword would miss this defender"),
                Shooter->AttackRating(1) < Defender->DefenceRating(1));
        Arrow->Tick(0.5f);
        TestEqual(TEXT("the physical arrow contacts the defender once"), ShooterAI->DirectContacts, 1);
        TestEqual(TEXT("the physical arrow hits using the bow rating"), ShooterAI->Hits, 1);
        TestEqual(TEXT("the physical arrow deals its prepared damage"), Defender->HP, StartingHP - Damage);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignTamingStagesTest, "CursedLands.Campaign.Combat.TamingStages",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEICampaignTamingStagesTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated taming world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    UEISpellSubsystem* Spells = World->GetSubsystem<UEISpellSubsystem>();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto SpawnUnit = [&] { return World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn); };
    AEIUnit* Animal = SpawnUnit();
    AEIUnit* FirstNpc = SpawnUnit();
    AEIUnit* SecondNpc = SpawnUnit();
    AEIUnit* Player = SpawnUnit();
    if (!TestTrue(TEXT("native taming actors and subsystem"), Spells && Animal && FirstNpc && SecondNpc && Player)) return false;
    Animal->Side = 6;
    Animal->Stats.TameSkills = 5;
    FirstNpc->Side = 7;
    SecondNpc->Side = 8;
    Player->Side = 0;
    Player->bPlayerUnit = true;

    TestTrue(TEXT("the first NPC can establish peace"), Spells->Tame(FirstNpc, Animal, 25.5f));
    TestEqual(TEXT("peace is stage one"), Animal->TameStage, 1);
    TestTrue(TEXT("stage one grants peace without changing faction"), Animal->PeaceSides.Contains(7) && Animal->Side == 6);
    TestTrue(TEXT("the first NPC can change the animal's side"), Spells->Tame(FirstNpc, Animal, 25.5f));
    TestEqual(TEXT("faction change is stage two"), Animal->TameStage, 2);
    TestEqual(TEXT("stage two uses the first NPC's faction"), Animal->Side, 7);

    TestTrue(TEXT("another NPC can succeed at the current threshold"), Spells->Tame(SecondNpc, Animal, 25.5f));
    TestTrue(TEXT("another high-power NPC cast still succeeds"), Spells->Tame(SecondNpc, Animal, 35.5f));
    TestEqual(TEXT("repeated NPC casts leave the stage at two"), Animal->TameStage, 2);
    TestEqual(TEXT("successful stage-two casts remember the latest caster's side"), Animal->TameSide, 8);
    TestEqual(TEXT("the second NPC did not change the animal's faction"), Animal->Side, 7);
    TestEqual(TEXT("original faction retained for an undo"), Animal->TameOriginalSide, 6);
    TestFalse(TEXT("no player ownership or pet flag"), Animal->bPlayerUnit || Animal->bPet);
    TestEqual(TEXT("only actual stage transitions counted"), Spells->TameStages, 2);

    TestFalse(TEXT("player power at the strict threshold still fails"), Spells->Tame(Player, Animal, 25.0f));
    TestEqual(TEXT("the other side's failed cast does not undo stage two"), Animal->TameStage, 2);
    TestTrue(TEXT("a player can finish with the original stage-two power"), Spells->Tame(Player, Animal, 25.5f));
    TestEqual(TEXT("the player reaches stage three"), Animal->TameStage, 3);
    TestTrue(TEXT("pet joins the player's faction"), Animal->bPlayerUnit && Animal->bPet && Animal->Side == 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSavedPetStrikeTest, "CursedLands.Campaign.Combat.SavedPetStrike",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSavedPetStrikeTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            Game = Existing->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance for isolated native campaign"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native campaign authority installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Hostility = World->GetSubsystem<UEIHostilitySubsystem>();
    if (!TestTrue(TEXT("actual campaign and hostility subsystem"), Mode && Hostility)) return false;
    Mode->CurrentZone = TEXT("gz1g");

    constexpr float StartingHP = 100.0f;
    constexpr float Damage = 10.0f;
    const auto Spawn = [&](const FVector& At, float Yaw, bool bPet, int32 Index)
    {
        const FTransform Transform(FRotator(0.0, Yaw, 0.0), At);
        auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        auto* AI = World->SpawnActor<AEIUnitAI>();
        if (!Unit || !AI) return static_cast<AEIUnit*>(nullptr);
        Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        Unit->Side = bPet ? 0 : 1;
        Unit->SpawnIndex = Index;
        Unit->FinishSpawning(Transform);
        Unit->Stats.MaxHP = Unit->HP = StartingHP;
        Unit->Stats.DamageMin = Unit->Stats.DamageMax = Damage;
        Unit->Stats.HitRandom = Unit->Stats.Parry = 0.0f;
        Unit->Stats.ToHit = 1000.0f;
        AI->Possess(Unit);
        AI->SetGenericTeamId(Unit->GetGenericTeamId());
        Hostility->Register(Unit, 0.0f);
        if (bPet)
        {
            Unit->MobName = TEXT("Same name");
            Unit->TameStage = 3;
            Unit->BecomePet();
        }
        Mode->Units.Add(Unit);
        return Unit;
    };
    const auto AIOf = [](AEIUnit* Unit) { return CastChecked<AEIUnitAI>(Unit->GetController()); };
    const auto Commit = [&](AEIUnit* Attacker, AEIUnit* Target)
    {
        Hostility->Hate(Attacker, Target->Side, true);
        auto* AI = AIOf(Attacker);
        AI->Fight(Target);
        AI->bLogicFrame = true;
        AI->FightTick(ei::play::LogicTick);
        return TestTrue(TEXT("strike committed with no contact yet"),
            AI->bBlowCommitted && AI->ImpactIn > 0.0f && Target->FlyingNumbers.IsEmpty());
    };
    const auto ResetUnits = [&]
    {
        const auto Prior = Mode->Units;
        for (AEIUnit* Unit : Prior) Mode->RemoveUnit(Unit);
    };
    for (bool bLegacyMapPet : {false, true})
    {
        const int32 PetIndex = bLegacyMapPet ? 1 : INDEX_NONE;
        auto* Enemy = Spawn(FVector(0, 0, 200), 0.0f, false, 0);
        auto* Pet = Spawn(FVector(100, 0, 200), 180.0f, true, PetIndex);
        if (!TestTrue(TEXT("two live combatants"), Enemy && Pet && Pet->bPet) ||
            !Commit(Pet, Enemy) || !Commit(Enemy, Pet)) return false;

        AIOf(Enemy)->RestoreNoticed(Pet);  // the enemy knows the pet (PAR-105bfef)
        // PAR-fafc114: a call for help naming the pet is still on its way to the enemy when the game is saved.
        if (!bLegacyMapPet) Hostility->RestoreSound(Enemy, FVector2D(3.0, 4.0), 12, Pet);
        auto* Save = NewObject<UEISaveGame>();
        Enemy->SaveState(Save->Units.AddDefaulted_GetRef());
        if (bLegacyMapPet) Pet->SaveState(Save->Units.AddDefaulted_GetRef());
        Mode->AppendPetRecords(Save->Party);
        if (!TestEqual(TEXT("one active pet captured through native party save"), Save->Party.Num(), 1)) return false;
        const float EnemyContact = Save->Units[0].PhaseBlowIn + .005f;
        const float PetContact = Save->Party[0].PhaseBlowIn + .005f;
        if (bLegacyMapPet)
        {
            TestEqual(TEXT("old same-map spawn locator is still written"), Save->Units[0].PhaseBlowSpawn, PetIndex);
            Save->Party[0].PetId.Invalidate();
            Save->Units[1].PetId.Invalidate();
            Save->Units[0].AttackPet.Invalidate();
            Save->Units[0].PhaseBlowPet.Invalidate();
        }
        else
        {
            TestTrue(TEXT("new save encodes carried pet despite missing spawn/party slot"),
                Save->Party[0].PetId.IsValid() && Save->Units[0].PhaseBlowPet == Save->Party[0].PetId &&
                Save->Units[0].AttackPet == Save->Party[0].PetId && Save->Units[0].PhaseBlowSpawn == INDEX_NONE &&
                Save->Units[0].PhaseBlowParty == INDEX_NONE);
            // PAR-105bfef: the enemy's notice of the carried pet is saved by its key too (before: (-1, -1), lost).
            TestTrue(TEXT("the enemy noticed the pet"), AIOf(Enemy)->HasNoticed(Pet));
            TestTrue(TEXT("its noticed list keeps the pet's key"), Save->Units[0].NoticedPet.Contains(Save->Party[0].PetId));
            TestTrue(TEXT("the heard call is saved with its threat's key (PAR-fafc114)"),
                Save->Units[0].HeardTicks.Num() == 1 && Save->Units[0].HeardTicks[0] == 12 &&
                Save->Units[0].HeardThreatPet.Num() == 1 && Save->Units[0].HeardThreatPet[0] == Save->Party[0].PetId);
            Save->Zone = Mode->CurrentZone;  // a load in the zone it was saved in
        }

        // Detach the already committed hits for the uninterrupted control, as on a restore.
        AIOf(Enemy)->ScriptStop();
        AIOf(Pet)->ScriptStop();
        AIOf(Enemy)->Tick(EnemyContact);
        AIOf(Pet)->Tick(PetContact);
        if (!TestTrue(TEXT("uninterrupted combat lands one blow each"),
            Enemy->HP < StartingHP && Pet->HP < StartingHP &&
            Enemy->FlyingNumbers.Num() == 1 && Pet->FlyingNumbers.Num() == 1)) return false;
        const float EnemyHP = Enemy->HP, PetHP = Pet->HP;
        ResetUnits();

        TArray<uint8> Bytes;
        if (!TestTrue(TEXT("real UE save roundtrip begins"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
        const auto* Reloaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
        if (!TestNotNull(TEXT("real UE save roundtrip ends"), Reloaded)) return false;
        Enemy = Spawn(FVector(0, 0, 200), 0.0f, false, 0);
        Pet = Spawn(FVector(100, 0, 200), 180.0f, true, PetIndex);
        auto* Decoy = Spawn(FVector(100, 50, 200), 180.0f, true, 2);
        if (!TestTrue(TEXT("fresh actors and same-name decoy"), Enemy && Pet && Decoy)) return false;
        Enemy->RestoreState(Reloaded->Units[0]);
        Pet->RestoreState(bLegacyMapPet ? Reloaded->Units[1] : Reloaded->Party[0]);
        if (!bLegacyMapPet)
        {
            TestTrue(TEXT("body restore reinstalls the pet key on the new actor"),
                Pet->PetId == Reloaded->Party[0].PetId && Decoy->PetId != Pet->PetId);
        }
        AEIPlayGameMode::FDeployedPetRecords Deployed;
        if (!bLegacyMapPet) Deployed.Emplace(Pet, &Reloaded->Party[0]);
        Mode->RestoreSavedActions(*Reloaded, {}, Deployed);
        if (!bLegacyMapPet)
        {
            const TArray<ei::play::DelayedSound> Heard = Hostility->SoundsFor(Enemy);
            TestTrue(TEXT("the call is on its way again after the load, still naming the pet (PAR-fafc114)"),
                Heard.Num() == 1 && Heard[0].ticks == 12 && FMath::IsNearlyEqual(Heard[0].at.x, 3.0f) && Hostility->SoundThreat(Heard[0]) == Pet);
        }
        if (!bLegacyMapPet)
            TestTrue(FString::Printf(TEXT("the enemy still knows the pet after the load, not the decoy (PAR-105bfef; saved %d keys)"), Reloaded->Units[0].NoticedPet.Num()),
                AIOf(Enemy)->HasNoticed(Pet) && !AIOf(Enemy)->HasNoticed(Decoy));
        AIOf(Enemy)->Tick(EnemyContact);
        AIOf(Pet)->Tick(PetContact);
        TestEqual(TEXT("restored pet attack matches uninterrupted damage"), Enemy->HP, EnemyHP, 0.001f);
        TestEqual(TEXT("restored attack hits the intended pet"), Pet->HP, PetHP, 0.001f);
        TestEqual(TEXT("same-name decoy stays untouched"), Decoy->HP, StartingHP);
        TestEqual(TEXT("restored pet attack lands once"), Enemy->FlyingNumbers.Num(), 1);
        TestEqual(TEXT("restored attack on pet lands once"), Pet->FlyingNumbers.Num(), 1);
        ResetUnits();

        if (!bLegacyMapPet)
        {
            // A keyed target with no live binding must not fall back to a recycled spawn.
            auto* Missing = DuplicateObject<UEISaveGame>(Reloaded, GetTransientPackage());
            Missing->Units[0].PhaseBlowSpawn = Missing->Units[0].AttackSpawn = 2;
            Enemy = Spawn(FVector(0, 0, 200), 0.0f, false, 0);
            Decoy = Spawn(FVector(100, 0, 200), 180.0f, true, 2);
            if (!Enemy || !Decoy) return false;
            Mode->RestoreSavedActions(*Missing, {}, {});
            AIOf(Enemy)->Tick(EnemyContact);
            TestEqual(TEXT("absent pet key cannot redirect to a reused spawn"), Decoy->HP, StartingHP);
            TestTrue(TEXT("absent pet never receives an impact"), Decoy->FlyingNumbers.IsEmpty());
            ResetUnits();

            Enemy = Spawn(FVector(0, 0, 200), 0.0f, false, 0);
            Pet = Spawn(FVector(100, 0, 200), 180.0f, true, PetIndex);
            Decoy = Spawn(FVector(100, 50, 200), 180.0f, true, 2);
            if (!Enemy || !Pet || !Decoy) return false;
            Pet->PetId = Decoy->PetId = Reloaded->Party[0].PetId;
            Mode->RestoreSavedActions(*Reloaded, {}, {});
            AIOf(Enemy)->Tick(EnemyContact);
            TestTrue(TEXT("duplicate pet keys cannot choose either actor"),
                Pet->HP == StartingHP && Decoy->HP == StartingHP &&
                Pet->FlyingNumbers.IsEmpty() && Decoy->FlyingNumbers.IsEmpty());
            ResetUnits();
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSavedPhysicalShotTest, "CursedLands.Campaign.Combat.SavedPhysicalShot",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSavedPhysicalShotTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native projectile world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    const int32 Launched = AEIMissile::Launched, Arrived = AEIMissile::Arrived;
    const int32 DirectLaunched = AEIMissile::DirectLaunched, DirectArrived = AEIMissile::DirectArrived;
    const int32 DirectBlocked = AEIMissile::DirectBlocked, DirectExpired = AEIMissile::DirectExpired;
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
        AEIMissile::Launched = Launched;
        AEIMissile::Arrived = Arrived;
        AEIMissile::DirectLaunched = DirectLaunched;
        AEIMissile::DirectArrived = DirectArrived;
        AEIMissile::DirectBlocked = DirectBlocked;
        AEIMissile::DirectExpired = DirectExpired;
    };
    World->InitializeActorsForPlay(FURL());

    constexpr float StartingHP = 100.0f;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto NewUnit = [&](const FVector& At, bool bPet)
    {
        const FTransform Pose(FRotator::ZeroRotator, At);
        auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Pose, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        auto* AI = World->SpawnActor<AEIUnitAI>();
        if (!Unit || !AI) return static_cast<AEIUnit*>(nullptr);
        Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        Unit->Side = bPet ? 0 : 1;
        Unit->FinishSpawning(Pose);
        Unit->Stats.MaxHP = Unit->HP = StartingHP;
        Unit->Stats.Armour.Init(0.0f, 7);
        Unit->Stats.ToHit = 1000.0f;
        Unit->Stats.HitRandom = Unit->Stats.Parry = 0.0f;
        Unit->Body.empty = true;
        AI->Possess(Unit);
        if (bPet)
        {
            Unit->MobName = TEXT("Same pet name");
            Unit->TameStage = 3;
            Unit->BecomePet();
        }
        return Unit;
    };
    const auto Retire = [](AEIUnit* Unit)
    {
        if (AController* AI = Unit->GetController()) AI->Destroy();
        Unit->Destroy();
    };
    const auto InFlight = [&]()
    {
        TArray<AEIMissile*> Shots;
        for (TActorIterator<AEIMissile> It(World); It; ++It)
            if (!It->IsActorBeingDestroyed()) Shots.Add(*It);
        return Shots;
    };
    const auto Finish = [&](AEIMissile* Shot)
    {
        for (int32 I = 0; I < 80 && IsValid(Shot) && !Shot->IsActorBeingDestroyed(); ++I)
            Shot->Tick(ei::play::LogicTick);
        return TestTrue(TEXT("projectile retires after its last flight step"), !IsValid(Shot) || Shot->IsActorBeingDestroyed());
    };
    const auto RoundTrip = [&](UEISaveGame* Save) -> UEISaveGame*
    {
        TArray<uint8> Bytes;
        if (!TestTrue(TEXT("native projectile archive writes"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return nullptr;
        auto* Back = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
        TestNotNull(TEXT("native projectile archive reads"), Back);
        return Back;
    };

    FEISavedMissileActorRef SourceRef, PetRef;
    SourceRef.Kind = EISavedMissileActorKind::Unit;
    SourceRef.Index = 0;
    PetRef.Kind = EISavedMissileActorKind::Party;
    PetRef.Index = 2; // a serialized party row can differ from a live roster slot
    ei::direct::Shot Damage;
    Damage.raw = 20.0f;
    Damage.types[0] = 1.0f;
    Damage.aim = 1;

    for (int32 Case = 0; Case < 6; ++Case)
    {
        const bool bDirect = Case == 1 || Case == 2 || Case == 5;
        const bool bShort = Case == 2;
        const bool bSourceGone = Case == 3;
        Damage.allLocations = Case >= 4;  // scripted attack, ordered and free aim
        const FVector TargetAt(bShort ? 200.0 : 1400.0, 0.0, 200.0);
        const FVector SourceAt(0.0, 0.0, 200.0);
        auto* Source = NewUnit(SourceAt, false);
        auto* Pet = NewUnit(TargetAt, true);
        auto* Shot = World->SpawnActor<AEIMissile>(SourceAt, FRotator::ZeroRotator, Spawn);
        if (!TestTrue(TEXT("actual combatants and flying actor"), Source && Pet && Shot && Pet->bPet && Pet->SpawnIndex == INDEX_NONE)) return false;
        if (bDirect) Shot->LaunchDirect(Source, FVector::ForwardVector, Damage, bShort ? 100.0f : 2000.0f);
        else Shot->Launch(bSourceGone ? nullptr : Source, Pet, true, Damage);
        Shot->Tick(bShort ? .02f : .1f);
        const FVector SavedAt = Shot->GetActorLocation();
        if (!TestTrue(TEXT("arrow is airborne, short case has under 100 cm remaining"),
            !Shot->IsActorBeingDestroyed() && SavedAt.X > 0.0 && SavedAt.X < TargetAt.X && Pet->HP == StartingHP)) return false;

        auto* Save = NewObject<UEISaveGame>();
        Source->SaveState(Save->Units.AddDefaulted_GetRef());
        Save->Party.SetNum(3);
        Save->Party[0].bPresent = false;
        Save->Party[0].bPending = true;
        Pet->SaveState(Save->Party[2]);
        Save->Party[2].bPetRecord = true;
        const auto RefOf = [&](const AEIUnit* Unit)
        {
            if (Unit == Source) return SourceRef;
            if (Unit == Pet) return PetRef;
            return FEISavedMissileActorRef();
        };
        AEIMissile::SaveRunning(World, Save->PhysicalShots, RefOf);
        if (!TestEqual(TEXT("one in-flight shot captured"), Save->PhysicalShots.Num(), 1)) return false;
        auto* Back = RoundTrip(Save);
        if (!Back || !TestEqual(TEXT("one in-flight shot persisted"), Back->PhysicalShots.Num(), 1)) return false;

        // A targeted projectile tracks the moving pet after the capture boundary.
        if (!bDirect) Pet->AddActorWorldOffset(FVector(0.0, 250.0, 0.0));
        if (!Finish(Shot)) return false;
        const float ControlHP = Pet->HP;
        if (!TestTrue(TEXT("uninterrupted result establishes a hit or exact range expiry"),
            bShort ? ControlHP == StartingHP && Pet->FlyingNumbers.IsEmpty()
                   : ControlHP < StartingHP && Pet->FlyingNumbers.Num() == 1)) return false;
        Retire(Pet);
        Retire(Source);

        Source = NewUnit(SourceAt, false);
        Pet = NewUnit(TargetAt, true);
        auto* Decoy = NewUnit(TargetAt + FVector(0.0, 500.0, 0.0), true);
        if (!TestTrue(TEXT("new bodies with same-name decoy"), Source && Pet && Decoy)) return false;
        Source->RestoreState(Back->Units[0]);
        Pet->RestoreState(Back->Party[2]);
        TestTrue(TEXT("new pet body has the archived key, unlike its decoy"),
            Pet->PetId == Back->Party[2].PetId && Decoy->PetId != Pet->PetId);
        const auto Lookup = [&](const FEISavedMissileActorRef& Ref) -> AEIUnit*
        {
            if (Ref.Kind == SourceRef.Kind && Ref.Index == SourceRef.Index) return Source;
            if (Ref.Kind == PetRef.Kind && Ref.Index == PetRef.Index) return Pet;
            return nullptr;
        };
        if (!bDirect)
        {
            AEIMissile::RestoreRunning(World, Back->PhysicalShots, [&](const FEISavedMissileActorRef& Ref)
            {
                return Ref.Kind == EISavedMissileActorKind::Unit ? Lookup(Ref) : nullptr;
            });
            TestTrue(TEXT("missing ordered target does not bind the same-name decoy"), InFlight().IsEmpty());
            Pet->AddActorWorldOffset(FVector(0.0, 250.0, 0.0));
        }
        else
        {
            AEIMissile::RestoreRunning(World, Back->PhysicalShots, [](const FEISavedMissileActorRef&) -> AEIUnit* { return nullptr; });
            TestTrue(TEXT("direct projectile cannot resume without its shooter"), InFlight().IsEmpty());
        }

        const int32 BeforeRestore = AEIMissile::Launched;
        AEIMissile::RestoreRunning(World, Back->PhysicalShots, Lookup);
        const auto Restored = InFlight();
        if (!TestEqual(TEXT("one projectile restored without issuing a new attack"), Restored.Num(), 1)) return false;
        TestEqual(TEXT("restored actor starts at exact saved in-flight position"), Restored[0]->GetActorLocation(), SavedAt);
        TestEqual(TEXT("restoration does not count as a new launch"), AEIMissile::Launched, BeforeRestore);
        TArray<FEISavedPhysicalShot> Resaved;
        AEIMissile::SaveRunning(World, Resaved, RefOf);
        TestTrue(TEXT("restored shot keeps the launch-time hit locations"),
            Resaved.Num() == 1 && Resaved[0].bAllLocations == Damage.allLocations);
        if (!Finish(Restored[0])) return false;
        TestEqual(TEXT("restored contact or expiry matches uninterrupted play"), Pet->HP, ControlHP, .001f);
        TestEqual(TEXT("restored shot contacts at most once"), Pet->FlyingNumbers.Num(), bShort ? 0 : 1);
        TestEqual(TEXT("unrelated same-name pet is untouched"), Decoy->HP, StartingHP);
        AEIMissile::SaveRunning(World, Back->PhysicalShots, [](const AEIUnit*) { return FEISavedMissileActorRef(); });
        TestTrue(TEXT("retired projectile never enters a later save"), Back->PhysicalShots.IsEmpty());
        Retire(Decoy);
        Retire(Pet);
        Retire(Source);
    }

    const auto* Old = RoundTrip(NewObject<UEISaveGame>());
    if (!Old) return false;
    AEIMissile::RestoreRunning(World, Old->PhysicalShots, [](const FEISavedMissileActorRef&) -> AEIUnit* { return nullptr; });
    return TestTrue(TEXT("legacy save without a projectile array spawns nothing"), InFlight().IsEmpty());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSavedPetSpellTest, "CursedLands.Campaign.Combat.SavedPetSpell",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSavedPetSpellTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            auto* Candidate = Existing->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
            if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Existing->GetGameInstance();
                Data = Candidate;
                break;
            }
        }
    if (!TestTrue(TEXT("native test requires an open base campaign database"), Game && Data)) return false;
    const auto& Db = *Data->Game().db;
    const FString Potion = TEXT("tiny potion 1");
    const std::string PotionSpell = ei::shops::beltSpell(Db, TCHAR_TO_UTF8(*Potion));
    const auto Heal = ei::spells::parse(Db, "healing");
    const auto PotionHeal = ei::spells::parse(Db, PotionSpell);
    const auto Arrow = ei::spells::parse(Db, "arrow");
    if (!TestTrue(TEXT("ordinary healing, aimed healing potion and Magic Arrow exist"),
        Heal.proto && Heal.code == "healing" && !Heal.point && Heal.mana > 0.0 &&
        PotionHeal.proto && PotionHeal.code == "healing" && !PotionHeal.point &&
        Arrow.proto && ei::spells::delivery(Arrow.code) == ei::spells::Delivery::Missile)) return false;

    const auto NewWorld = [&]() -> UWorld*
    {
        const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
            .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
        auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (World)
        {
            GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
            World->SetGameInstance(Game);
            World->InitializeActorsForPlay(FURL());
        }
        return World;
    };
    UWorld* BeforeWorld = NewWorld();
    UWorld* AfterWorld = NewWorld();
    ON_SCOPE_EXIT
    {
        for (UWorld* World : {BeforeWorld, AfterWorld}) if (World)
        {
            World->EndPlay(EEndPlayReason::Quit);
            World->DestroyWorld(false);
            GEngine->DestroyWorldContext(World);
        }
    };
    auto* Before = BeforeWorld ? UEISpellSubsystem::Get(BeforeWorld) : nullptr;
    auto* After = AfterWorld ? UEISpellSubsystem::Get(AfterWorld) : nullptr;
    if (!TestTrue(TEXT("separate source and restored native spell subsystems"), Before && After)) return false;

    const auto Spawn = [&](UWorld* World, const FVector& At, bool bPet) -> AEIUnit*
    {
        FEIUnitSpawn Row;
        Row.Prototype = TEXT("Human Hero");
        Row.Name = bPet ? TEXT("same-name pet") : TEXT("caster");
        const FEIUnitStats Stats = Data->UnitStats(Row.Prototype, !bPet);
        Row.Template = Stats.Figure;
        Row.Texture = TEXT("default0");
        Row.Complexion = Stats.Complexion;
        Row.Location = At;
        Row.Side = 0;
        auto* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, !bPet);
        if (!Unit) return nullptr;
        if (!Unit->GetController())
            if (auto* AI = World->SpawnActor<AEIUnitAI>()) AI->Possess(Unit);
        if (bPet)
        {
            Unit->TameStage = 3;
            Unit->BecomePet();
            Unit->Stats.MaxHP = 100.0f;
            ei::play::setBodyMaxHp(Unit->Body, 100.0f);
            ei::play::bodyDamage(Unit->Body, 30.0f);
            Unit->HP = ei::play::bodyHp(Unit->Body);
            Unit->Stats.Armour.Init(0.0f, 7);
        }
        else
        {
            Unit->Stats.MaxMana = Unit->Mana = 200.0f;
        }
        return Unit;
    };
    const auto Retire = [](AEIUnit* Unit)
    {
        if (auto* AI = Unit->GetController()) AI->Destroy();
        Unit->Destroy();
    };
    const auto RoundTrip = [&](UEISaveGame* Save) -> UEISaveGame*
    {
        TArray<uint8> Bytes;
        if (!TestTrue(TEXT("spell archive writes native save bytes"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return nullptr;
        auto* Back = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
        TestNotNull(TEXT("spell archive reloads native save bytes"), Back);
        return Back;
    };
    const auto Finish = [](UEISpellSubsystem& Spells)
    {
        for (int32 I = 0; I < 140; ++I) Spells.Tick(ei::play::LogicTick);
    };
    const auto Hostile = [](AEIUnit* Caster, const AEIUnit* Target)
    {
        Caster->SetSide(1);
        if (auto* Net = UEIHostilitySubsystem::Get(Caster)) Net->Hate(Caster, Target->Side, true);
    };
    for (int32 Case = 0; Case < 3; ++Case)
    {
        const bool bBelt = Case == 1;
        const bool bMissile = Case == 2;
        const FString Spell = bBelt ? FString(UTF8_TO_TCHAR(PotionSpell.c_str())) : bMissile ? TEXT("arrow") : TEXT("healing");
        const double CastDistance = FMath::Min(120.0, (bBelt ? PotionHeal.range : Heal.range) * 50.0);
        const FVector TargetAt(bMissile ? 1800.0 : CastDistance, 0.0, 0.0);
        auto* Caster = Spawn(BeforeWorld, FVector::ZeroVector, false);
        auto* Pet = Spawn(BeforeWorld, TargetAt, true);
        auto* AI = Caster ? Cast<AEIUnitAI>(Caster->GetController()) : nullptr;
        if (!TestTrue(TEXT("live wounded pet has no map spawn index"), AI && Pet && Pet->bPet && Pet->SpawnIndex == INDEX_NONE &&
            Pet->PetId.IsValid() && Pet->HP > 0.0f && Pet->HP < Pet->Stats.MaxHP)) return false;
        const float OriginalHP = Pet->HP;
        const float OriginalMana = Caster->Mana;
        const int32 BeforeHeals = Before->Heals;
        const int32 BeforeHits = Before->MissileHits;
        if (bMissile)
        {
            Hostile(Caster, Pet);
            Before->Apply(Caster, Spell, Pet, Pet->GetActorLocation());
            Before->Tick(ei::play::LogicTick);
            if (!TestTrue(TEXT("native Magic Arrow is in flight before contact"),
                Before->MissilesInFlight() == 1 && Before->MissileHits == BeforeHits && Pet->HP == OriginalHP)) return false;
        }
        else
        {
            if (bBelt) Caster->QuickItems = {Potion, TEXT("tiny potion 2")};
            AI->OrderCast(Spell, Pet, Pet->GetActorLocation(), bBelt ? Potion : FString(), true);
            for (int32 I = 0; I < 100 && AI->CastsStarted == 0; ++I)
                static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
            if (!TestTrue(TEXT("actual aimed cast paid before scheduling delivery"),
                AI->CastsStarted == 1 && Before->PendingCount() == 1 && Before->Heals == BeforeHeals && Pet->HP == OriginalHP))
            {
                AddInfo(FString::Printf(TEXT("Cast fixture %s: orders %d started %d wait %d lost %d refused %d pending %d"),
                    *Spell, AI->CastOrders, AI->CastsStarted, AI->CastWaits, AI->CastsLost, AI->CastRefusals, Before->PendingCount()));
                return false;
            }
            // PAR-5f4ba87: game.exe 0x54ee10 pays at the cast's fire; a started cast owes its item or stamina until then.
            TestTrue(TEXT("the started cast has not paid yet"), Caster->QuickUses == 0 && Caster->Mana == OriginalMana);
        }

        auto* Save = NewObject<UEISaveGame>();
        Caster->SaveState(Save->Party.AddDefaulted_GetRef());
        Pet->SaveState(Save->Party.AddDefaulted_GetRef());
        Save->Party[1].bPetRecord = true;
        Before->SaveRunning(Save->RunningSpells, [Caster](const AEIUnit* Unit) { return Unit == Caster ? -2 : INDEX_NONE; });
        if (!TestTrue(TEXT("paid cast or missile identifies the carried pet with no scalar target"),
            Save->RunningSpells.Num() == 1 && Save->RunningSpells[0].Kind == (bMissile ? 2 : 3) &&
            Save->RunningSpells[0].Target == INDEX_NONE && Save->RunningSpells[0].TargetPet == Pet->PetId &&
            Save->RunningSpells[0].bNeedsTarget)) return false;
        auto* Back = RoundTrip(Save);
        if (!Back || !TestTrue(TEXT("optional pet reference and requirement round-trip"),
            Back->RunningSpells.Num() == 1 && Back->RunningSpells[0].TargetPet == Back->Party[1].PetId &&
            Back->RunningSpells[0].bNeedsTarget)) return false;

        Finish(*Before);
        if (!bMissile && bBelt)
        {
            TestEqual(TEXT("aimed potion consumes only its belt item at the release"), Caster->QuickUses, 1);
            TestTrue(TEXT("aimed potion uses no mana and leaves the other item"),
                Caster->Mana == OriginalMana && Caster->QuickItems == TArray<FString>{TEXT("tiny potion 2")});
        }
        else if (!bMissile) TestTrue(TEXT("ordinary spell pays its stamina at the release"), Caster->Mana < OriginalMana);
        const float Paid = OriginalMana - Caster->Mana;
        const float ExpectedHP = Pet->HP;
        if (!TestTrue(TEXT("uninterrupted cast reaches the pet exactly once"),
            bMissile ? Before->MissileHits == BeforeHits + 1 && ExpectedHP < OriginalHP
                     : Before->Heals == BeforeHeals + 1 && ExpectedHP > OriginalHP)) return false;
        Retire(Pet);
        Retire(Caster);

        Caster = Spawn(AfterWorld, FVector::ZeroVector, false);
        Pet = Spawn(AfterWorld, TargetAt, true);
        auto* Decoy = Spawn(AfterWorld, TargetAt + FVector(0.0, 120.0, 0.0), true);
        if (!TestTrue(TEXT("fresh caster, pet and unrelated same-name pet"), Caster && Pet && Decoy)) return false;
        Caster->RestoreState(Back->Party[0]);
        Pet->RestoreState(Back->Party[1]);
        if (bMissile) Hostile(Caster, Pet);
        const float DecoyHP = Decoy->HP;
        const auto ResolveScalar = [&](int32 Ref) -> AEIUnit*
        {
            if (Ref == -2) return Caster;
            return Ref == 17 ? Decoy : nullptr;
        };
        Back->RunningSpells[0].Target = 17; // a coincident legacy locator must not override the pet key
        After->RestoreRunning(Back->RunningSpells, ResolveScalar, [](const FGuid&) -> AEIUnit* { return nullptr; });
        TestTrue(TEXT("missing required pet cannot fall back to an unrelated scalar target"),
            After->PendingCount() == 0 && After->MissilesInFlight() == 0);
        const int32 RestoredHeals = After->Heals;
        const int32 RestoredHits = After->MissileHits;
        After->RestoreRunning(Back->RunningSpells, ResolveScalar,
            [Pet](const FGuid& Id) -> AEIUnit* { return Pet->PetId == Id ? Pet : nullptr; });
        if (!TestTrue(TEXT("exact fresh pet is bound before the restored timer advances"),
            bMissile ? After->MissilesInFlight() == 1 : After->PendingCount() == 1)) return false;
        TestEqual(TEXT("no impact just from restore"), Pet->HP, OriginalHP, 0.001f);
        Finish(*After);
        TestEqual(TEXT("native restored delivery matches uninterrupted HP"), Pet->HP, ExpectedHP, 0.001f);
        TestEqual(TEXT("restored heal runs exactly once"), After->Heals, RestoredHeals + (bMissile ? 0 : 1));
        TestEqual(TEXT("restored missile lands exactly once"), After->MissileHits, RestoredHits + (bMissile ? 1 : 0));
        // A cast saved mid-clip still owes its cost: the restored release pays it once (PAR-5f4ba87).
        TestEqual(TEXT("the restored release pays the stamina once"), Caster->Mana, Back->Party[0].Mana - Paid, 0.001f);
        TestTrue(TEXT("and uses the belt item once"), Caster->QuickItems == (bBelt
            ? TArray<FString>{TEXT("tiny potion 2")} : Back->Party[0].QuickItems));
        TestEqual(TEXT("the unrelated same-name pet is untouched"), Decoy->HP, DecoyHP);
        Retire(Decoy);
        Retire(Pet);
        Retire(Caster);
    }

    auto* LostCaster = Spawn(BeforeWorld, FVector::ZeroVector, false);
    auto* LostPet = Spawn(BeforeWorld, FVector(100, 0, 0), true);
    auto* RestoredCaster = Spawn(AfterWorld, FVector::ZeroVector, false);
    if (!TestTrue(TEXT("live actors for removed-target control"), LostCaster && LostPet && RestoredCaster)) return false;
    Before->CastAfter(LostCaster, TEXT("healing"), LostPet, LostPet->GetActorLocation(), .2f);
    Retire(LostPet);
    auto* LostSave = NewObject<UEISaveGame>();
    Before->SaveRunning(LostSave->RunningSpells, [LostCaster](const AEIUnit* Unit) { return Unit == LostCaster ? -2 : INDEX_NONE; });
    auto* LostBack = RoundTrip(LostSave);
    if (!LostBack || !TestTrue(TEXT("expired weak target stays required with no surviving reference"),
        LostBack->RunningSpells.Num() == 1 && LostBack->RunningSpells[0].bNeedsTarget &&
        !LostBack->RunningSpells[0].TargetPet.IsValid() && LostBack->RunningSpells[0].Target == INDEX_NONE)) return false;
    const int32 HealsBeforeLost = After->Heals;
    After->RestoreRunning(LostBack->RunningSpells,
        [RestoredCaster](int32 Ref) -> AEIUnit* { return Ref == -2 ? RestoredCaster : nullptr; },
        [](const FGuid&) -> AEIUnit* { return nullptr; });
    Finish(*After);
    TestEqual(TEXT("an expired required target never turns into a heal of nobody"), After->Heals, HealsBeforeLost);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignStruckSpellProtectionTest, "CursedLands.Campaign.Combat.StruckSpellProtection",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignStruckSpellProtectionTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            auto* Candidate = Existing->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
            if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Existing->GetGameInstance();
                Data = Candidate;
                break;
            }
        }
    if (!TestTrue(TEXT("native fixture requires an open base campaign database"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };

    auto* Spells = UEISpellSubsystem::Get(World);
    if (!TestNotNull(TEXT("actual native spell subsystem"), Spells)) return false;
    const auto& Db = *Data->Game().db;
    const std::string Armor = "uniquegipathadagan helm.iron";
    const std::string Fire = Armor + "|prot_fire{it}";
    const std::string Lightning = Armor + "|prot_electro{it}";
    const std::string FireSpell = ei::shops::chargedSpell(Db, Fire);
    const std::string LightningSpell = ei::shops::chargedSpell(Db, Lightning);
    const auto FireProtection = ei::spells::parse(Db, FireSpell);
    const auto LightningProtection = ei::spells::parse(Db, LightningSpell);
    if (!TestTrue(TEXT("real charged protection enchantments can trigger on struck"),
        FireProtection.proto && FireProtection.code == "prot_fire" && FireProtection.effect > 0.0 &&
        LightningProtection.proto && LightningProtection.code == "prot_electro" && LightningProtection.effect > 0.0 &&
        ei::shops::firesWhenStruck(Db, FireSpell) && ei::shops::firesWhenStruck(Db, LightningSpell) &&
        FireProtection.mana > 0.0 && ei::shops::charge(Db, Fire) >= FireProtection.mana &&
        LightningProtection.mana > 0.0 && ei::shops::charge(Db, Lightning) >= LightningProtection.mana)) return false;
    const std::string Empty = ei::shops::withCharge(Db, Fire, 0.0f);
    auto Incoming = ei::spells::parse(Db, "arrow");
    if (!TestTrue(TEXT("authored instant fire damage record"), Incoming.proto && ei::spells::damageType(Incoming.code) == 3)) return false;
    Incoming.effect = 12.0;
    Incoming.duration = 1;

    const auto Spawn = [&](bool bPlayer)
    {
        auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), FTransform::Identity, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (Unit)
        {
            Unit->AutoPossessAI = EAutoPossessAI::Disabled;
            Unit->bPlayerUnit = bPlayer;
            Unit->Side = bPlayer ? 0 : 1;
            Unit->FinishSpawning(FTransform::Identity);
        }
        return Unit;
    };
    auto* Caster = Spawn(false);
    if (!TestNotNull(TEXT("actual caster"), Caster)) return false;
    struct FStrike
    {
        float LostHP = 0.0f, FireArmor = 0.0f, LightningArmor = 0.0f, Charge = 0.0f;
        int32 Procs = 0;
    };
    const auto Strike = [&](const std::string& Item, bool bAlreadyProtected)
    {
        auto* Target = Spawn(true);
        if (!TestNotNull(TEXT("actual target"), Target)) return FStrike();
        Target->Stats.MaxHP = Target->HP = 100.0f;
        Target->Stats.Armour.Init(0.0f, 7);
        Target->Stats.Armour[3] = 3.0f;
        Target->Body.empty = true; // isolate natural absorption from worn layers
        Target->Armors = {UTF8_TO_TCHAR(Item.c_str())};
        Target->ArmorWear = {0.0f};
        if (bAlreadyProtected)
            Spells->CastUnit(Target, UTF8_TO_TCHAR(FireSpell.c_str()), Target, Target->GetActorLocation());
        Spells->SpellDamage(Caster, Incoming, Target);
        return FStrike{100.0f - Target->HP, ei::spells::buffProtection(Target->Buffs, "fire"),
            ei::spells::buffProtection(Target->Buffs, "lightning"), ei::shops::charge(Db, TCHAR_TO_UTF8(*Target->Armors[0])),
            Target->ArmorSpellCasts};
    };
    const auto NoCharge = Strike(Empty, false);
    const auto Preexisting = Strike(Empty, true);
    const auto Matching = Strike(Fire, false);
    const auto Unrelated = Strike(Lightning, false);
    TestTrue(TEXT("empty charge admits the unprotected hit and never triggers"),
        NoCharge.LostHP > 0.0f && NoCharge.Procs == 0 && NoCharge.FireArmor == 0.0f);
    TestTrue(TEXT("preexisting fire protection is a measurable absorption control"),
        Preexisting.Procs == 0 && Preexisting.FireArmor > 0.0f && Preexisting.LostHP < NoCharge.LostHP);
    TestTrue(TEXT("matching charge triggers synchronously and spends one cast"),
        Matching.Procs == 1 && Matching.FireArmor == Preexisting.FireArmor && Matching.Charge < ei::shops::charge(Db, Fire));
    TestEqual(TEXT("matching on-struck protection absorbs the spell that triggered it"), Matching.LostHP, Preexisting.LostHP, 0.001f);
    TestTrue(TEXT("unrelated school still triggers without giving fire protection"),
        Unrelated.Procs == 1 && Unrelated.LightningArmor > 0.0f && Unrelated.FireArmor == 0.0f);
    TestEqual(TEXT("unrelated protection does not absorb the incoming fire"), Unrelated.LostHP, NoCharge.LostHP, 0.001f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignPetOwnershipTest, "CursedLands.Campaign.Combat.SavedPetOwnership",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICampaignPetOwnershipTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
            {
                Game = Open->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with reference data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated pet ownership world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Npc = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    AEIUnit* RestoredNpc = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("real source and restored NPC"), Npc && RestoredNpc)) return false;
    Npc->TameStage = 3;
    Npc->Side = 7;
    Npc->TameSide = 7;
    Npc->TameOriginalSide = 6;
    Npc->HP = 60;
    Npc->Stats.MaxHP = RestoredNpc->Stats.MaxHP = 100;
    UEISaveGame* Native = NewObject<UEISaveGame>();
    Npc->SaveState(Native->Units.AddDefaulted_GetRef());
    TestTrue(TEXT("native snapshot records unowned status independently of high stage"),
        Native->Units[0].bHasPetState && !Native->Units[0].IsPet());
    const auto RoundTrip = [&](UEISaveGame* Save)
    {
        TArray<uint8> Bytes;
        TestTrue(TEXT("real campaign serializer writes"), UGameplayStatics::SaveGameToMemory(Save, Bytes));
        return Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    };
    UEISaveGame* Current = RoundTrip(Native);
    if (!TestNotNull(TEXT("native snapshot decoded"), Current)) return false;
    RestoredNpc->RestoreState(Current->Units[0]);
    TestFalse(TEXT("ordinary reload does not promote an NPC at stage three"), RestoredNpc->bPlayerUnit || RestoredNpc->bPet);
    TestEqual(TEXT("historical stage is preserved"), RestoredNpc->TameStage, 3);

    // Old snapshots had no owner flag. A genuine pet was also written into
    // Party, whereas the incorrectly advanced NPC had no travelling record.
    UEISaveGame* Legacy = NewObject<UEISaveGame>();
    FEISavedUnit Pet = Native->Units[0];
    Pet.bHasPetState = false;
    Pet.Location = FVector(1000, 2000, 100);
    Pet.Side = 7;  // Faction does not establish player ownership.
    Pet.Prototype = TEXT("Human Hero");
    Pet.LookTemplate = TEXT("unhuma");
    Pet.LookTexture = TEXT("default0");
    Pet.bZoneUnit = true;
    Pet.bPetRecord = true;
    Pet.bHasScriptIdentity = false;
    Pet.ScriptIdentitySpawnIndex = -1;
    FEISavedUnit LegacyNpc = Pet;
    LegacyNpc.bPetRecord = false;
    LegacyNpc.Location.X += 500;
    Legacy->Party = {Pet};
    Legacy->Units = {LegacyNpc, Pet, Pet};
    Legacy->Units[1].bPetRecord = Legacy->Units[2].bPetRecord = false;
    UEISaveGame* Old = RoundTrip(Legacy);
    if (!TestNotNull(TEXT("legacy snapshot decoded"), Old)) return false;
    TestFalse(TEXT("identifiable legacy NPC stays outside the travelling roster"), Old->Units[0].IsPet());
    TestTrue(TEXT("older pet is identified from its paired roster record"), Old->Units[1].IsPet());
    TestTrue(TEXT("indistinguishable older pet candidates retain the old behavior"), Old->Units[2].IsPet());
    TestTrue(TEXT("older standalone travelling pet remains owned"), Old->Party[0].IsPet());
    TestEqual(TEXT("legacy migration retains original faction history"), Old->Units[0].TameOriginalSide, 6);
    RestoredNpc->RestoreState(Old->Units[0]);
    TestFalse(TEXT("legacy native reload preserves the NPC's lack of player ownership"), RestoredNpc->bPlayerUnit || RestoredNpc->bPet);
    UEISaveGame* ImportedLegacy = NewObject<UEISaveGame>();
    ImportedLegacy->bImportedGodot = true;
    ImportedLegacy->Party = {Pet};
    ImportedLegacy->Party[0].bZoneUnit = false;
    UEISaveGame* OldImported = RoundTrip(ImportedLegacy);
    TestTrue(TEXT("older converted Godot pet needs no original map-unit record"),
        OldImported && OldImported->Party[0].IsPet());

    // A stored destination normalizes while it still has its own roster.
    // The arriving party can then replace it without erasing that history.
    UEICampaignSubsystem* Campaign = NewObject<UEICampaignSubsystem>(Game);
    Campaign->StoreZone(TEXT("test-pet-zone"), Legacy);
    UEISaveGame* Arrival = Campaign->StoredZone(TEXT("test-pet-zone"));
    if (!TestNotNull(TEXT("actual stored-zone decoder restores the snapshot"), Arrival)) return false;
    Arrival->Party.Reset();
    TestFalse(TEXT("NPC remains in the destination"), Arrival->Units[0].IsPet());
    TestTrue(TEXT("original pet map copy still leaves with its travelling record"), Arrival->Units[1].IsPet());

    // Explicit new flags disambiguate even bit-identical body snapshots.
    FEISavedUnit Overlap = Native->Units[0];
    Overlap.bHasPetState = false;
    Overlap.bPetRecord = Overlap.bZoneUnit = true;
    Native->Party = {Overlap};
    Native->Units = {Native->Units[0], Native->Units[0]};
    Native->Units[1].bPet = true;
    Current = RoundTrip(Native);
    if (!TestNotNull(TEXT("explicit ownership snapshot decoded"), Current)) return false;
    TestFalse(TEXT("explicit NPC remains unowned beside a pet record"), Current->Units[0].IsPet());
    TestTrue(TEXT("explicit pet stays owned without relying on its stage"), Current->Units[1].IsPet());

    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("real campaign pet deployment mode"), Mode)) return false;
    AEIUnit* Deployed = Mode->DeployPet(Old->Party[0], FVector(2000, 0, 0), true);
    if (!TestNotNull(TEXT("legacy pet deployed through the arrival path"), Deployed)) return false;
    TestTrue(TEXT("arriving old pet keeps ownership"), Deployed->bPet && Deployed->bPlayerUnit);
    Mode->RedeployPets(FVector(3000, 0, 0), 0, 0);
    int32 Pets = 0;
    for (AEIUnit* Unit : Mode->Units)
        Pets += Unit && Unit->IsAlive() && Unit->bPet && Unit->bPlayerUnit ? 1 : 0;
    TestEqual(TEXT("in-place party redeploy keeps one actual pet"), Pets, 1);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSavedPetProgressAndKit, "CursedLands.Campaign.Combat.SavedPetProgressAndKit",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEICampaignSavedPetProgressAndKit::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
            {
                Game = Open->GetGameInstance();
                break;
            }
    auto* Data = Game ? Game->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
    if (!TestTrue(TEXT("base campaign reference data is open"), Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated pet fixture world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    auto* Mode = World->SpawnActor<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("native campaign game mode"), Mode)) return false;

    FEIUnitSpawn Spawn;
    Spawn.Prototype = TEXT("Human Hero");
    const FEIUnitStats PrototypeStats = Data->UnitStats(Spawn.Prototype);
    if (!TestTrue(TEXT("a weapon-bearing prototype with body parts"), PrototypeStats.bFound && PrototypeStats.WeaponTypeId == 8 && PrototypeStats.Parts.Num() == 6)) return false;
    Spawn.Template = PrototypeStats.Figure;
    Spawn.Texture = TEXT("default0");
    Spawn.Complexion = PrototypeStats.Complexion;
    Spawn.bHasArmors = true;
    Spawn.Armors = {TEXT("gipat brigand shirt.tiger hide")};
    Spawn.bHasWeapons = true;
    Spawn.Weapons = {TEXT("stone short bow.granite")};
    auto* Source = AEIPlayGameMode::SpawnUnitIn(World, Spawn, false);
    if (!TestNotNull(TEXT("MOB-style creature with authored kit"), Source)) return false;
    Source->TameStage = 3;
    Source->BecomePet();
    Source->GainExperience(120.0f);
    Source->ExperienceDebt = 7.0f;
    ei::play::hurtPart(Source->Body, 1, Source->Body.parts[1].max * 0.4f);
    Source->HP = ei::play::bodyHp(Source->Body);
    Source->Mana *= 0.4f;
    TestTrue(TEXT("fixture has changed pool maxima and spent mana"), Source->HP < Source->Stats.MaxHP
        && Source->Mana > 0 && Source->Mana < Source->Stats.MaxMana && Source->Stats.MaxHP != PrototypeStats.MaxHP);
    TestTrue(TEXT("authored bow supplies its range"), Source->Stats.bRanged && Source->Stats.Range > 0.0f);

    auto* Save = NewObject<UEISaveGame>();
    Source->SaveState(Save->Units.AddDefaulted_GetRef());
    Mode->Units.Add(Source);
    Mode->AppendPetRecords(Save->Party);
    Mode->Units.Remove(Source); // Keep the original as the uninterrupted XP control.
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("actual native save serializes"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
    const auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("native save carries both pet rows"), Loaded && Loaded->Units.Num() == 1 && Loaded->Party.Num() == 1)) return false;
    TestTrue(TEXT("authored kit flags and arrays survived serialization"), Loaded->Party[0].bHasPetArmors && Loaded->Party[0].bHasPetWeapons
        && Loaded->Party[0].Armors == Spawn.Armors && Loaded->Party[0].Weapons == Spawn.Weapons);

    const auto CheckPet = [&](const AEIUnit& Pet)
    {
        TestTrue(TEXT("restored creature remains an untrained pet"), Pet.bPet && Pet.bPlayerUnit && Pet.Skills.Num() != 6);
        TestEqual(TEXT("spendable XP"), Pet.Experience, Source->Experience);
        TestEqual(TEXT("lifetime XP"), Pet.TotalExperience, Source->TotalExperience);
        TestEqual(TEXT("XP debt"), Pet.ExperienceDebt, Source->ExperienceDebt);
        TestEqual(TEXT("maximum HP"), Pet.Stats.MaxHP, Source->Stats.MaxHP);
        TestEqual(TEXT("wounded HP"), Pet.HP, Source->HP);
        TestEqual(TEXT("maximum mana"), Pet.Stats.MaxMana, Source->Stats.MaxMana);
        TestEqual(TEXT("partly spent mana"), Pet.Mana, Source->Mana);
        TestEqual(TEXT("native body maximum"), Pet.Body.maxHp, Source->Body.maxHp);
        TestEqual(TEXT("wounded torso pool"), Pet.Body.parts[1].cur, Source->Body.parts[1].cur);
        TestTrue(TEXT("worn armour comes from the creature's spawn record"), Pet.ShownArmors() && *Pet.ShownArmors() == Spawn.Armors);
        TestTrue(TEXT("weapon comes from the creature's spawn record"), Pet.ShownWeapons() && *Pet.ShownWeapons() == Spawn.Weapons);
        TestTrue(TEXT("authored weapon keeps its ranged combat stats"), Pet.Stats.bRanged);
        TestEqual(TEXT("authored attack range"), Pet.Stats.Range, Source->Stats.Range);
        TestEqual(TEXT("figure's held weapon type"), Pet.Figure->WeaponType(), Source->Figure->WeaponType());
    };
    auto* SameMap = AEIPlayGameMode::SpawnUnitIn(World, Spawn, false);
    if (!TestNotNull(TEXT("fresh same-map MOB actor"), SameMap)) return false;
    SameMap->RestoreState(Loaded->Units[0]);
    CheckPet(*SameMap);
    auto* Arrival = Mode->DeployPet(Loaded->Party[0], FVector(2000, 0, 0), true);
    if (!TestNotNull(TEXT("carried pet at the next zone"), Arrival)) return false;
    CheckPet(*Arrival);

    Mode->RedeployPets(FVector(3000, 0, 0), 0, 0);
    AEIUnit* Redeployed = nullptr;
    int32 Count = 0;
    for (AEIUnit* Unit : Mode->Units)
        if (Unit && Unit->IsAlive() && Unit->bPet)
        {
            ++Count;
            Redeployed = Unit;
        }
    if (!TestTrue(TEXT("one new pet after in-place party redeploy"), Count == 1 && Redeployed && Redeployed != Arrival)) return false;
    CheckPet(*Redeployed);
    TestEqual(TEXT("next award pays the same debt and gives the same XP"), Redeployed->GainExperience(50.0f), Source->GainExperience(50.0f));
    CheckPet(*Redeployed);

    ei::spells::Buff Strength;
    Strength.ticks = 1;
    Strength.hpMul = 1.5f;
    Redeployed->AddBuff("strength", Strength);
    TestEqual(TEXT("buff-driven figure rebuild retains the bow"), Redeployed->Figure->WeaponType(), Source->Figure->WeaponType());
    Redeployed->TickBuffs();
    CheckPet(*Redeployed);

    FEIUnitSpawn Empty = Spawn;
    Empty.bHasArmors = false;
    Empty.Armors.Reset();
    Empty.Weapons.Reset();
    auto* EmptySource = AEIPlayGameMode::SpawnUnitIn(World, Empty, false);
    if (!TestNotNull(TEXT("creature with explicitly empty weapons"), EmptySource)) return false;
    EmptySource->TameStage = 3;
    EmptySource->BecomePet();
    Mode->Units.Reset();
    Mode->Units.Add(EmptySource);
    TArray<FEISavedUnit> EmptyRecords;
    Mode->AppendPetRecords(EmptyRecords);
    if (!TestEqual(TEXT("empty-weapon pet collected"), EmptyRecords.Num(), 1)) return false;
    auto* EmptyArrival = Mode->DeployPet(EmptyRecords[0], FVector(4000, 0, 0), true);
    if (!TestNotNull(TEXT("empty-weapon pet travels"), EmptyArrival)) return false;
    TestTrue(TEXT("explicitly empty weapons are distinct from prototype fallback"),
        EmptyArrival->ShownWeapons() && EmptyArrival->ShownWeapons()->IsEmpty() && !EmptyArrival->Stats.bRanged);
    TestNull(TEXT("absent armour override still uses the prototype"), EmptyArrival->ShownArmors());

    FEISavedUnit Legacy = Loaded->Party[0];
    Legacy.bHasPetArmors = Legacy.bHasPetWeapons = false;
    Legacy.Armors.Reset();
    Legacy.Weapons.Reset();
    Legacy.MaxHP = Legacy.MaxMana = 0.0f;
    Legacy.Experience = Legacy.TotalExperience = Legacy.ExperienceDebt = 0.0f;
    auto* LegacyPet = Mode->DeployPet(Legacy, FVector(5000, 0, 0), true);
    if (!TestNotNull(TEXT("older converted pet without saved progression or kit"), LegacyPet)) return false;
    TestEqual(TEXT("missing legacy HP maximum uses the prototype"), LegacyPet->Stats.MaxHP, PrototypeStats.MaxHP);
    TestEqual(TEXT("missing legacy mana maximum uses the prototype"), LegacyPet->Stats.MaxMana, PrototypeStats.MaxMana);
    TestNull(TEXT("absent weapon override still uses the prototype"), LegacyPet->ShownWeapons());
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignQueuedCastEligibilityTest, "CursedLands.Campaign.Combat.QueuedCastEligibility",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignQueuedCastEligibilityTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            auto* Candidate = UEIGameDataSubsystem::Get(Existing);
            if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Existing->GetGameInstance();
                Data = Candidate;
                break;
            }
        }
    if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native casting world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    World->InitializeActorsForPlay(FURL());
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };

    auto* Spells = UEISpellSubsystem::Get(World);
    auto* PC = World->SpawnActor<AEIPlayerController>();
    if (!TestTrue(TEXT("native input and spell subsystem"), PC && Spells)) return false;
    const auto& Db = *Data->Game().db;
    const FString Healing = TEXT("healing");
    const FString Potion = TEXT("tiny potion 1");
    const auto Heal = ei::spells::parse(Db, "healing");
    const std::string PotionSpell = ei::shops::beltSpell(Db, TCHAR_TO_UTF8(*Potion));
    const std::string WandSpec = "wand 1.malachite|arrow";
    const FString Wand = UTF8_TO_TCHAR(WandSpec.c_str());
    const std::string WandSpell = ei::shops::beltSpell(Db, WandSpec);
    const auto Arrow = ei::spells::parse(Db, WandSpell);
    if (!TestTrue(TEXT("learned Healing definition"), Heal.proto && Heal.mana > 0.0) ||
        !TestTrue(TEXT("aimed healing potion definition"), ei::shops::quickKind(Db, TCHAR_TO_UTF8(*Potion)) == 8 &&
            ei::spells::parse(Db, PotionSpell).code == "healing") ||
        !TestTrue(TEXT("stock wand definition"), ei::shops::isWand(Db, WandSpec)) ||
        !TestTrue(TEXT("positive wand spell cost"), Arrow.proto && Arrow.code == "arrow" && Arrow.mana > 0.0) ||
        !TestTrue(FString::Printf(TEXT("wand charge %.1f covers %.1f"), ei::shops::charge(Db, WandSpec), Arrow.mana),
            ei::shops::charge(Db, WandSpec) >= Arrow.mana)) return false;

    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    Row.Name = TEXT("caster");
    const FEIUnitStats Stats = Data->UnitStats(Row.Prototype, true);
    Row.Template = Stats.Figure;
    Row.Texture = TEXT("default0");
    Row.Complexion = Stats.Complexion;
    Row.Side = 0;
    const auto NewCaster = [&]() -> AEIUnit*
    {
        Row.Location.X += 2000.f;
        auto* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
        if (!Unit) return nullptr;
        if (!Unit->GetController())
            if (auto* AI = World->SpawnActor<AEIUnitAI>()) AI->Possess(Unit);
        Unit->bAggressive = false;
        Unit->Stats.Intel = 100;
        Unit->Stats.MaxMana = Unit->Mana = 1000.f;
        Unit->Skills.Init(100, 6);
        Unit->Spells = {Healing};
        ei::play::bodyDamage(Unit->Body, 5.0f);
        Unit->HP = ei::play::bodyHp(Unit->Body);
        return Unit;
    };
    const auto Curse = [](AEIUnit& Unit)
    {
        ei::spells::Buff Effect;
        Effect.ticks = 1;
        Effect.noCast = true;
        Unit.AddBuff("feeblemind", Effect);
    };
    const auto TickCast = [](AEIUnitAI& AI)
    {
        for (int32 I = 0; I < 80 && AI.IsCasting() && AI.CastsStarted == 0; ++I)
            static_cast<AActor&>(AI).Tick(ei::play::LogicTick);
    };
    const auto DrainDelivery = [&]()
    {
        for (int32 I = 0; I < 160 && Spells->PendingCount() > 0; ++I)
            Spells->Tick(ei::play::LogicTick);
        TestEqual(TEXT("paid delivery queue drained"), Spells->PendingCount(), 0);
    };
    const auto QueueKnownHeal = [&](AEIUnit& Unit)
    {
        PC->SelectOnly(&Unit);
        PC->PendingSpell.Reset();
        PC->UseSpell(0, false);
        return PC->PendingSpell == Healing && PC->CastOn(&Unit, nullptr);
    };

    // A real player order is waiting for stamina; replenishing it would
    // immediately pay unless the spell/Feeblemind is checked again.
    for (bool bFeeblemind : {true, false})
    {
        auto* Unit = NewCaster();
        auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
        if (!TestTrue(TEXT("trained hero with native AI"), AI && Unit->CanUseSpell(Healing))) return false;
        Unit->Mana = 0.f;
        if (!TestTrue(TEXT("real spell input enqueues one order"), QueueKnownHeal(*Unit) && AI->CastOrders == 1)) return false;
        for (int32 I = 0; I < 80 && AI->CastWaits == 0 && AI->IsCasting(); ++I)
            static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
        if (!TestTrue(TEXT("spell is still unpaid at its stamina wait"), AI->CastWaits > 0 &&
            AI->IsCasting() && AI->CastsStarted == 0 && Spells->PendingCount() == 0)) return false;
        if (bFeeblemind) Curse(*Unit); else Unit->Spells.Reset();
        TestTrue(TEXT("the chosen permission was revoked"), bFeeblemind ? Unit->CannotCast() : !Unit->CanUseSpell(Healing));
        Unit->Mana = 1000.f;
        TickCast(*AI);
        TestTrue(bFeeblemind ? TEXT("Feeblemind ends the queued cast before payment")
            : TEXT("removing the learned spell ends the queued cast before payment"),
            !AI->IsCasting() && AI->CastsStarted == 0 && Unit->Mana == 1000.f && Spells->PendingCount() == 0);
        // PAR-b7b2d32: the refusal says "spell too complex" (0x13), not "no stamina" (0x0F).
        if (bFeeblemind) TestEqual(TEXT("Feeblemind's refusal is SpellTooComplex (before: CantCast 0x0F)"), AI->CastRefusalAck, int32(ei::acks::SPELL_TOO_COMPLEX));
        if (bFeeblemind) Unit->TickBuffs(); else Unit->Spells = {Healing};
        static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
        TestFalse(TEXT("the canceled order does not resume when permission returns"), AI->IsCasting());
        DrainDelivery();
    }

    // A started order lives in the delivery queue and no longer depends on the
    // loadout. It pays at its release (PAR-5f4ba87, 0x54ee10); Feeblemind at the release still loses the paid cast.
    for (bool bFeeblemind : {true, false})
    {
        auto* Unit = NewCaster();
        auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
        if (!TestTrue(TEXT("real player order for the paid delivery control"), AI && QueueKnownHeal(*Unit))) return false;
        TickCast(*AI);
        if (!TestTrue(TEXT("one started spell, not yet paid, has not reached release"), AI->CastsStarted == 1 &&
            Spells->PendingCount() == 1 && Unit->Mana == 1000.f && AI->LastCastCost > 0.0f)) return false;
        const float PaidMana = 1000.f - AI->LastCastCost;
        const int32 DroppedBefore = Spells->Dropped;
        const int32 HealsBefore = Spells->Heals;
        if (bFeeblemind) Curse(*Unit); else Unit->Spells.Reset();
        DrainDelivery();
        TestEqual(TEXT("the release pays once, cursed or not"), Unit->Mana, PaidMana);
        TestEqual(TEXT("the paid curse control loses the spell at release"), Spells->Dropped - DroppedBefore, bFeeblemind ? 1 : 0);
        TestEqual(TEXT("the paid loadout control delivers without the learned slot"), Spells->Heals - HealsBefore, bFeeblemind ? 0 : 1);
    }

    // PAR-5f4ba87: game.exe 0x54ee10 pays at the cast's fire, right before CastSpell. A cast whose target dies before
    // the fire never reaches it: no stamina is paid and no belt item used. The port paid both when the clip started.
    for (const bool bItem : {false, true})
    {
        auto* Unit = NewCaster();
        auto* Other = NewCaster();
        auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
        if (!TestTrue(TEXT("a caster and the ally it heals"), AI && Other)) return false;
        Other->SetActorLocation(Unit->GetActorLocation() + FVector(150.0, 0.0, 0.0));  // within reach: no walk
        const FString Item = bItem ? Potion : FString();
        if (bItem) Unit->QuickItems = {Potion};
        const FString Spell = bItem ? FString(UTF8_TO_TCHAR(PotionSpell.c_str())) : Healing;
        AI->OrderCast(Spell, Other, Other->GetActorLocation(), Item);
        TickCast(*AI);
        if (!TestTrue(TEXT("the cast started and waits for its fire"), AI->CastsStarted == 1 && Spells->PendingCount() == 1)) return false;
        const int32 DroppedBefore = Spells->Dropped;
        Other->Kill();
        DrainDelivery();
        TestEqual(TEXT("the cast is lost with its target"), Spells->Dropped - DroppedBefore, 1);
        TestEqual(FString::Printf(TEXT("%s: no stamina paid (before: paid at the clip's start)"), *Spell), Unit->Mana, 1000.f);
        TestTrue(TEXT("and no belt item used"), Unit->QuickUses == 0 && Unit->QuickItems.Num() == (bItem ? 1 : 0));
    }

    // CL-652, game.exe 0x552300 / 0x5499f0: a stun mid-cast pauses it (it still pays and fires once the stun ends);
    // a move order mid-cast cuts it (EndOrder(1)): no spell, nothing paid, the clip ends and the walk starts.
    for (const bool bMove : {false, true})
    {
        auto* Unit = NewCaster();
        auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
        if (!TestTrue(TEXT("CL-652: a caster with a started heal"), AI && QueueKnownHeal(*Unit))) return false;
        TickCast(*AI);
        if (!TestTrue(TEXT("CL-652: the cast waits for its fire, unpaid"), AI->CastsStarted == 1 &&
            Spells->PendingCount() == 1 && Unit->Mana == 1000.f && Unit->InAction())) return false;
        const float PaidMana = 1000.f - AI->LastCastCost;
        const int32 HealsBefore = Spells->Heals, DroppedBefore = Spells->Dropped;
        if (bMove)
        {
            AI->OrderMove(Unit->GetActorLocation() + FVector(400.0, 0.0, 0.0), false);
            TestTrue(TEXT("CL-652: the move order cut the cast clip (before: the walk waited for it)"),
                Unit->CastsAborted == 1 && !Unit->InAction());
            DrainDelivery();
            TestEqual(TEXT("CL-652: the cut cast is dropped (before: it fired)"), Spells->Dropped - DroppedBefore, 1);
            TestEqual(TEXT("CL-652: and nothing is healed"), Spells->Heals - HealsBefore, 0);
            TestEqual(TEXT("CL-652: and nothing is paid"), Unit->Mana, 1000.f);
            continue;
        }
        ei::spells::Buff Stun;
        Stun.ticks = 1;
        Stun.stun = true;
        Unit->AddBuff("stun", Stun);
        if (!TestTrue(TEXT("CL-652: the caster is stunned"), Unit->IsStunned())) return false;
        for (int32 I = 0; I < 160; ++I) Spells->Tick(ei::play::LogicTick);
        TestEqual(TEXT("CL-652: a stunned caster's cast waits (before: it fired through the stun)"), Spells->PendingCount(), 1);
        TestEqual(TEXT("CL-652: unpaid while stunned"), Unit->Mana, 1000.f);
        Unit->TickBuffs();
        TestFalse(TEXT("CL-652: the stun ended"), Unit->IsStunned());
        DrainDelivery();
        TestEqual(TEXT("CL-652: after the stun the cast fires"), Spells->Heals - HealsBefore, 1);
        TestEqual(TEXT("CL-652: and pays once"), Unit->Mana, PaidMana);
    }

    // Unflagged story and belt orders use the same native OrderCast entry.
    // Only the wand should be canceled when its caster becomes feebleminded.
    for (int32 Case = 0; Case < 3; ++Case)
    {
        const bool bPotion = Case == 1;
        const bool bWand = Case == 2;
        auto* Unit = NewCaster();
        auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
        if (!TestNotNull(TEXT("native story and item caster"), AI)) return false;
        Unit->Spells.Reset();
        const FString Item = bPotion ? Potion : bWand ? Wand : FString();
        if (!Item.IsEmpty()) Unit->QuickItems = {Item};
        const FString Spell = bWand ? FString(UTF8_TO_TCHAR(WandSpell.c_str()))
            : bPotion ? FString(UTF8_TO_TCHAR(PotionSpell.c_str())) : Healing;
        AI->OrderCast(Spell, Unit, Unit->GetActorLocation(), Item);
        if (!TestTrue(TEXT("unflagged or belt order initially admitted"), AI->IsCasting() && AI->CastOrders == 1)) return false;
        if (bPotion || bWand) Curse(*Unit);
        TickCast(*AI);
        TestEqual(TEXT("story and potion still start; Feeblemind prevents a wand cast"), AI->CastsStarted, bWand ? 0 : 1);
        DrainDelivery();  // the payment comes at the release (PAR-5f4ba87)
        TestEqual(TEXT("the potion is consumed and the cursed wand is untouched"), Unit->QuickUses, bPotion ? 1 : 0);
        if (bWand) TestTrue(TEXT("the wand retains its exact original charge"), Unit->QuickItems == TArray<FString>{Wand});
        TestTrue(TEXT("only story magic pays stamina"), (Unit->Mana < 1000.f) == (!bPotion && !bWand));
    }
    return !HasAnyErrors();
}

#endif

#if WITH_DEV_AUTOMATION_TESTS
// GitHub #255: game.exe 54ee10 ends a cast from a wand or potion (an item of kind 5 or 8) as it ends a learned spell,
// with the noise of 26 ticks at twice the caster's hearing detectability unless the spell's prototype is of type 1.
// GH-369. The goblin doll and wands play a normal cast. Charge and noise both wait for release,
// even on the belt shortcut. A potion never enters the cast queue.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignBeltCastNoiseTest, "CursedLands.Campaign.Combat.BeltCastNoise",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignBeltCastNoiseTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            auto* Candidate = UEIGameDataSubsystem::Get(Existing);
            if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Existing->GetGameInstance();
                Data = Candidate;
                break;
            }
        }
    if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated belt world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    World->InitializeActorsForPlay(FURL());
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Spells = UEISpellSubsystem::Get(World);
    auto* Net = UEIHostilitySubsystem::Get(World);
    if (!TestTrue(TEXT("spell and hostility systems"), Spells && Net)) return false;
    const auto& Db = *Data->Game().db;
    const auto TypeOf = [&](const std::string& Spell)
    {
        const auto S = ei::spells::parse(Db, Spell);
        return S.proto ? int(ei::Database::number(*S.proto, "type_id", 0)) : -1;
    };
    // A sense (type 1) spell on a wand: the original's exception.
    std::string Sense;
    for (const char* Code : {"eagle_sight", "invisibility", "vision", "clairvoyence", "detect_life", "fear", "blindness"})
        if (TypeOf(Code) == 1 && ei::spells::parse(Db, Code).mana <= 20.0) { Sense = Code; break; }
    const std::string WandArrow = "wand 1.malachite|arrow", WandSense = "wand 1.malachite|" + Sense;
    const std::string Potion = "tiny potion 1";
    if (!TestTrue(TEXT("a wand, a potion and a sense spell"), ei::shops::isWand(Db, WandArrow)
        && ei::shops::quickKind(Db, Potion) == 8 && !Sense.empty())) return false;

    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    Row.Name = TEXT("belt");
    const FEIUnitStats Stats = Data->UnitStats(Row.Prototype, true);
    Row.Template = Stats.Figure;
    Row.Texture = TEXT("default0");
    Row.Complexion = Stats.Complexion;
    Row.Side = 0;
    int32 Cases = 0;
    const std::string Doll = "wand 6.rock|weak", WandWeak = "wand 1.malachite|weak";
    for (const std::string& Item : {WandArrow, Potion, WandSense, Doll, WandWeak, Doll})
    {
        Row.Location.X += 2000.f;
        auto* Hero = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
        if (!TestNotNull(TEXT("belt holder"), Hero)) return false;
        ei::play::bodyDamage(Hero->Body, 5.0f);
        Hero->HP = ei::play::bodyHp(Hero->Body);
        Hero->QuickItems = {UTF8_TO_TCHAR(Item.c_str())};
        const std::string Spell = ei::shops::beltSpell(Db, Item);
        // PAR-391c819: only a wand's cast ends in 54ee10 with the noise; a potion is used at once, silently (554f50).
        const bool bWand = ei::shops::isWand(Db, Item);
        const bool bLoud = TypeOf(Spell) != 1 && bWand;
        auto* AI = Cast<AEIUnitAI>(Hero->GetController());
        FEIUnitSpawn Victim = Row;
        Victim.Side = 1;
        Victim.Location.X += 300.f;
        auto* Enemy = AEIPlayGameMode::SpawnUnitIn(World, Victim, false);
        if (!TestTrue(TEXT("belt controller and nearby target"), AI && Enemy)) return false;
        Net->RestoreMask(Enemy, {Hero->Side});
        Enemy->SetFogged(false);
        Hero->SetActorRotation((Enemy->GetActorLocation() - Hero->GetActorLocation()).Rotation());
        const int32 Made = Net->NoisesMade, Cast = Spells->CastNoises;
        const float Mana = Hero->Mana;
        const FString Id = Hero->QuickItems[0];
        const bool bAimed = Item == Doll && Cases == 5;
        const FString Label = Id + (bAimed ? TEXT(" aimed") : TEXT(" shortcut"));
        const bool bAccepted = bAimed ? EIBeltCast::OrderBelt(*Hero, Id, Enemy, nullptr, false, false, 0).bOk
                                     : EIBeltCast::UseNow(*Hero, Id, 0);
        if (!TestTrue(Label + TEXT(" accepted"), bAccepted)) return false;
        if (bWand)
        {
            TestEqual(Label + TEXT(" enters the cast order"), AI->CastOrders, 1);
            TestTrue(Label + TEXT(" no immediate payment"), Hero->QuickUses == 0 && Hero->QuickItems[0] == Id);
            TestEqual(Label + TEXT(" silent on input"), Spells->CastNoises, Cast);
            if (AI->IsCasting())
            {
                if (ei::spells::offensive(Db, Spell)) TestTrue(Label + TEXT(" targets the enemy"), AI->ActTarget() == Enemy);
                AI->CastTick(ei::play::LogicTick);
                TestTrue(Label + TEXT(" starts with an animation"), AI->LastCastClip.Contains(TEXT("cast")) &&
                    AI->LastCastFire > 0 && AI->CastsStarted == 1 && Spells->PendingCount() == 1);
                for (int32 I = 0; I < AI->LastCastFire; ++I) Spells->Tick(ei::play::LogicTick);
                TestTrue(Label + TEXT(" unspent until the release tick"), Hero->QuickUses == 0 && Hero->QuickItems[0] == Id);
                TestEqual(Label + TEXT(" silent during windup"), Spells->CastNoises, Cast);
                Spells->Tick(ei::play::LogicTick);
                TestEqual(Label + TEXT(" charge paid once at release"), Hero->QuickUses, 1);
                TestTrue(Label + TEXT(" spell cost from the item"), Hero->QuickItems.Num() == 1 &&
                    FMath::IsNearlyEqual(ei::shops::charge(Db, TCHAR_TO_UTF8(*Hero->QuickItems[0])),
                        ei::shops::charge(Db, Item) - float(ei::spells::parse(Db, Spell).mana)));
                TestEqual(Label + TEXT(" no stamina charge"), Hero->Mana, Mana);
            }
        }
        else
            TestTrue(Label + TEXT(" potion used immediately"), Hero->QuickItems.IsEmpty() && Hero->QuickUses == 1 &&
                AI->CastOrders == 0 && Spells->PendingCount() == 0);
        TestEqual(FString::Printf(TEXT("%hs (%hs, type %d): the cast's noise"), Item.c_str(), Spell.c_str(), TypeOf(Spell)),
            Spells->CastNoises - Cast, bLoud ? 1 : 0);
        TestEqual(FString::Printf(TEXT("%hs: the hostility net hears it"), Item.c_str()), Net->NoisesMade - Made, bLoud ? 1 : 0);
        ++Cases;
    }
    TestEqual(TEXT("six belt uses"), Cases, 6);

    // PAR-391c819: the aimed belt order with a potion (EIBeltCast::OrderBelt, both seats) drinks it at once: the fight goes
    // on, no cast starts, no noise. Before, the potion became a cast order that dropped the attack, played the cast clip
    // and healed one cast time later.
    Row.Location.X += 2000.f;
    auto* Drinker = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
    FEIUnitSpawn FoeRow = Row;
    FoeRow.Name = TEXT("foe");
    FoeRow.Side = 1;
    FoeRow.Location.X += 150.f;
    auto* Foe = AEIPlayGameMode::SpawnUnitIn(World, FoeRow, false);
    auto* DrinkerAI = Drinker ? Cast<AEIUnitAI>(Drinker->GetController()) : nullptr;
    if (!TestTrue(TEXT("a hero in a fight and its foe"), Drinker && Foe && DrinkerAI)) return false;
    ei::play::bodyDamage(Drinker->Body, 5.0f);
    Drinker->HP = ei::play::bodyHp(Drinker->Body);
    const float Hurt = Drinker->HP;
    Drinker->QuickItems = {UTF8_TO_TCHAR(Potion.c_str())};
    AEIPlayerController::IssueAttackOrder(*Drinker, *DrinkerAI, *Foe, -1, false, false);
    if (!TestEqual(TEXT("the hero attacks"), FString(DrinkerAI->OrderKind()), FString(TEXT("attack")))) return false;
    const int32 Noises = Spells->CastNoises, Orders = DrinkerAI->CastOrders;
    const EIBeltCast::FCast Drunk = EIBeltCast::OrderBelt(*Drinker, UTF8_TO_TCHAR(Potion.c_str()), Drinker, nullptr, false, false);
    TestTrue(TEXT("the belt order takes the potion"), Drunk.bOk);
    TestEqual(TEXT("it is used up at once"), Drinker->QuickUses, 1);
    TestEqual(TEXT("the attack goes on (before: a cast order)"), FString(DrinkerAI->OrderKind()), FString(TEXT("attack")));
    TestEqual(TEXT("no cast order"), DrinkerAI->CastOrders, Orders);
    TestEqual(TEXT("and no noise"), Spells->CastNoises, Noises);
    for (int32 I = 0; I < 40; ++I) Spells->Tick(ei::play::LogicTick);
    TestTrue(FString::Printf(TEXT("it heals (%.1f -> %.1f)"), Hurt, Drinker->HP), Drinker->HP > Hurt);
    return !HasAnyErrors();
}

// PAR-28bc18f: a suspicion restored from a save reads its level at its saved age. RestoreSuspicion set the rule's t0
// from the saved age but not SuspSetAt, the clock SuspicionLevel() counts from, so the level after a load was read at
// the clock's age since its origin: a hit of 1000 decaying 2 a tick read near 0 instead of where it was.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISuspicionRestoredAgeTest, "CursedLands.Campaign.AI.SuspicionRestoredAge",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISuspicionRestoredAgeTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            auto* Candidate = UEIGameDataSubsystem::Get(Existing);
            if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Existing->GetGameInstance();
                Data = Candidate;
                break;
            }
        }
    if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated suspicion world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    Row.Name = TEXT("watch");
    const FEIUnitStats Stats = Data->UnitStats(Row.Prototype, true);
    Row.Template = Stats.Figure;
    Row.Texture = TEXT("default0");
    Row.Complexion = Stats.Complexion;
    Row.Side = 1;
    auto* First = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    Row.Location.X += 4000.f;
    auto* Second = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    auto* A = First ? Cast<AEIUnitAI>(First->GetController()) : nullptr;
    auto* B = Second ? Cast<AEIUnitAI>(Second->GetController()) : nullptr;
    if (!TestTrue(TEXT("two watchers"), A && B)) return false;
    const auto Ticks = [World](int32 N) { for (int32 I = 0; I < N; ++I) { ++GFrameCounter; World->Tick(LEVELTICK_All, ei::play::LogicTick); } };
    Ticks(20);
    A->Suspect(First->GetActorLocation() + FVector(3000.0, 0.0, 0.0), 1000.0f, -2.0f);
    if (!TestTrue(TEXT("a fresh suspicion at 1000"), FMath::Abs(A->SuspicionLevel() - 1000.0f) < 2.5f)) return false;
    Ticks(200);
    const float AtSave = A->SuspicionLevel();
    FEISavedSuspicion Saved;
    A->SaveSuspicion(Saved);
    if (!TestTrue(FString::Printf(TEXT("it decayed before the save (%.1f)"), AtSave), Saved.bHas && AtSave < 900.0f && AtSave > 0.0f))
        return false;
    Ticks(300);  // the load comes later on the clock
    B->RestoreSuspicion(Saved);
    const float Loaded = B->SuspicionLevel();
    TestTrue(FString::Printf(TEXT("the loaded level is the saved one (%.1f saved, %.1f loaded)"), AtSave, Loaded),
        FMath::Abs(Loaded - AtSave) <= 2.5f);
    Ticks(10);
    TestTrue(FString::Printf(TEXT("and decays on from there (%.1f)"), B->SuspicionLevel()),
        FMath::Abs(B->SuspicionLevel() - (AtSave - 20.0f)) <= 2.5f);
    return !HasAnyErrors();
}

// AUD-c2e0bfb: a wall, fog or teleport released by the pending loop first steps on the next logic tick (spells.gd
// registers it for the next world tick), as delayed areas already did. The subsystem's logic loop ran right after
// the release and stepped the new counter on the cast's own update: a wall whose counter is a multiple of four
// struck at once, any other lost a step, and a teleport lost one tick of its delay.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpellFreshOnsetTest, "CursedLands.Campaign.Spells.FreshLastingOnset",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISpellFreshOnsetTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            auto* Candidate = UEIGameDataSubsystem::Get(Existing);
            if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Existing->GetGameInstance();
                Data = Candidate;
                break;
            }
        }
    if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated spell world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    World->InitializeActorsForPlay(FURL());
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Spells = UEISpellSubsystem::Get(World);
    if (!TestNotNull(TEXT("spell system"), Spells)) return false;
    const auto& Db = *Data->Game().db;

    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    Row.Name = TEXT("caster");
    const FEIUnitStats Stats = Data->UnitStats(Row.Prototype, true);
    Row.Template = Stats.Figure;
    Row.Texture = TEXT("default0");
    Row.Complexion = Stats.Complexion;
    Row.Side = 0;
    auto* Hero = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
    if (!TestNotNull(TEXT("caster"), Hero)) return false;
    const FVector At = Hero->GetActorLocation() + FVector(800.0, 0.0, 0.0);
    const float Tick = ei::play::LogicTick;

    // Walls and fog, released on an update that also runs a logic tick (and, for the second half, on one that
    // does not: the next logic tick is then already the cast's next tick).
    for (const char* Code : {"firewall", "litnwall", "acid_fog"})
    {
        const ei::spells::Spell Sp = ei::spells::parse(Db, Code);
        if (!TestTrue(FString::Printf(TEXT("%hs exists"), Code), Sp.proto != nullptr)) return false;
        const int32 First = ei::spells::lastingStart(Sp.code, int32(Sp.duration)).counter;
        for (const bool bHalf : {false, true})
        {
            Spells->Lastings.Reset();
            Spells->Clock = 0.0f;
            const int32 Strikes = Spells->LastingStrikes;
            Spells->CastAfter(Hero, UTF8_TO_TCHAR(Code), nullptr, At, 0.0f);
            Spells->Tick(bHalf ? Tick * 0.5f : Tick);
            if (!TestEqual(FString::Printf(TEXT("%hs (half %d): one row"), Code, bHalf), Spells->Lastings.Num(), 1)) return false;
            TestEqual(FString::Printf(TEXT("%hs (half %d, counter %d): no step on the cast's update"), Code, bHalf, First),
                Spells->Lastings[0].State.counter, First);
            TestEqual(FString::Printf(TEXT("%hs (half %d): no strike on the cast's update"), Code, bHalf),
                Spells->LastingStrikes, Strikes);
            Spells->Tick(bHalf ? Tick * 0.5f : Tick);
            TestEqual(FString::Printf(TEXT("%hs (half %d): the first step on the next logic tick"), Code, bHalf),
                Spells->Lastings.Num() == 1 ? Spells->Lastings[0].State.counter : -999, First - 1);
            TestEqual(FString::Printf(TEXT("%hs (half %d): strikes then iff its counter is a multiple of four"), Code, bHalf),
                Spells->LastingStrikes - Strikes, (First & 3) == 0 ? 1 : 0);
        }
    }
    Spells->Lastings.Reset();

    // Teleport: the cast step runs on release, the first decrement on the next logic tick.
    {
        const ei::spells::Spell Sp = ei::spells::parse(Db, "teleport");
        if (!TestTrue(TEXT("teleport exists"), Sp.proto != nullptr)) return false;
        const int32 First = ei::spells::teleportCounter(Sp.duration);
        Spells->Timed.Reset();
        Spells->Clock = 0.0f;
        Spells->CastAfter(Hero, TEXT("teleport"), nullptr, At, 0.0f);
        Spells->Tick(Tick);
        if (!TestEqual(TEXT("teleport: one timed row"), Spells->Timed.Num(), 1)) return false;
        TestEqual(TEXT("teleport: its counter untouched on the cast's update"), Spells->Timed[0].Counter, First);
        Spells->Tick(Tick);
        TestEqual(TEXT("teleport: the first decrement on the next logic tick"),
            Spells->Timed.Num() == 1 ? Spells->Timed[0].Counter : -999, First - 1);
        Spells->Timed.Reset();
    }
    return !HasAnyErrors();
}

// AUD-72a7f8c: one 110 ms update must run as the two 55 ms updates it stands for. The subsystem ran every due buff
// tick before any cast and then the whole batch of logic ticks, so a missile launched by a cast due on the second
// tick moved twice in the long update and once in the split ones.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpellCadenceTest, "CursedLands.Campaign.Spells.LongFrameCadence",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISpellCadenceTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            auto* Candidate = UEIGameDataSubsystem::Get(Existing);
            if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Existing->GetGameInstance();
                Data = Candidate;
                break;
            }
        }
    if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated spell world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    World->InitializeActorsForPlay(FURL());
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Spells = UEISpellSubsystem::Get(World);
    if (!TestNotNull(TEXT("spell system"), Spells)) return false;

    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    Row.Name = TEXT("caster");
    const FEIUnitStats Stats = Data->UnitStats(Row.Prototype, true);
    Row.Template = Stats.Figure;
    Row.Texture = TEXT("default0");
    Row.Complexion = Stats.Complexion;
    Row.Side = 0;
    auto* Caster = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
    Row.Name = TEXT("target");
    Row.Side = 1;
    Row.Location = FVector(3000.0, 0.0, 0.0);  // 30 m: far beyond two missile steps
    auto* Target = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
    if (!TestTrue(TEXT("caster and target"), Caster && Target)) return false;
    const float Tick = ei::play::LogicTick;

    // Run one cast due 1.5 ticks after the start with the given update lengths; report the missile's moves.
    const auto Run = [&](std::initializer_list<float> Updates, float Due)
    {
        Spells->Missiles.Reset();
        Spells->Pending.Reset();
        Spells->Clock = 0.0f;
        Spells->BuffClock = 0.0f;
        Spells->CastAfter(Caster, TEXT("arrow"), Target, Target->GetActorLocation(), Due);
        for (const float Update : Updates)
        {
            Spells->Tick(Update);
        }
        const int32 Moves = Spells->Missiles.Num() == 1 ? Spells->Missiles[0].Ticks : -1;
        Spells->Missiles.Reset();
        return Moves;
    };
    for (const float Due : {0.5f * Tick, 1.5f * Tick, 2.5f * Tick})
    {
        const int32 Split = Run({Tick, Tick, Tick}, Due);
        const int32 Long = Run({3.0f * Tick}, Due);
        const int32 Short = Run({Tick * 0.25f, Tick * 0.25f, Tick * 0.25f, Tick * 0.25f, Tick * 0.25f, Tick * 0.25f,
            Tick * 0.25f, Tick * 0.25f, Tick * 0.25f, Tick * 0.25f, Tick * 0.25f, Tick * 0.25f}, Due);
        const int32 Expected = 3 - int32(Due / Tick);  // the release slice's tick and the ones after it
        TestEqual(FString::Printf(TEXT("due %.2f ticks: moves over three 55 ms updates"), Due / Tick), Split, Expected);
        TestEqual(FString::Printf(TEXT("due %.2f ticks: one 165 ms update moves it as often"), Due / Tick), Long, Split);
        TestEqual(FString::Printf(TEXT("due %.2f ticks: twelve short updates move it as often"), Due / Tick), Short, Split);
    }
    Spells->Pending.Reset();
    return !HasAnyErrors();
}

// AUD-86f61dd: a scripted clock can stand at a negative hour (the original keeps gtime -1.25 as hour -1.25). The
// daylight shows it as 23:00, but unit fog took a negative shown hour for "none shown yet" and read the clock
// fallback instead: with the clock elsewhere it saw no darkness at all. The shown flag now decides.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINegativeShownHourTest, "CursedLands.Campaign.AI.NegativeShownHourSight",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEINegativeShownHourTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            Game = Existing->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    auto* Day = UEIDaylightSubsystem::Get(World);
    auto* Fog = UEIUnitFogSubsystem::Get(World);
    auto* Clock = UEIScriptSubsystem::Get(World);
    if (!TestTrue(TEXT("daylight, unit fog and clock"), Day && Fog && Clock)) return false;
    Clock->WorldHour = 12.0f;
    // Nothing shown yet: the campaign clock's noon.
    Day->ShownHour = -1.0f;
    Day->bHourShown = false;
    Fog->SampleSight();
    TestEqual(TEXT("before any hour is shown: the clock's darkness"), Fog->Dark, ei::fog::darkness(12.0f));
    // Hour -1 on screen (shown as 23:00): the night's darkness, not the clock's noon.
    Day->ShownHour = -1.0f;
    Day->bHourShown = true;
    Fog->SampleSight();
    TestEqual(TEXT("shown hour -1: darkness of 23:00"), Fog->Dark, ei::fog::darkness(23.0f));
    TestEqual(TEXT("the ambience reads the same hour"), Day->ShownHourOr(12.0f), -1.0f);
    Day->ShownHour = 23.0f;
    Fog->SampleSight();
    TestEqual(TEXT("shown hour 23 alike"), Fog->Dark, 0.75f);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignPatrolCursorTest, "CursedLands.Campaign.AI.PatrolCursor",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignPatrolCursorTest::RunTest(const FString& Parameters)
{
    // Port audit AUD-b9c9cec: a patroller walking to its third point is saved and loaded; it walks to the third
    // point again, not back to the second (before: the cursor started at 0 and the next walk went to point 1).
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIUnit* U = World->SpawnActor<AEIUnit>();
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("actors"), U && AI)) return false;
    AI->Possess(U);
    U->SetActorLocation(FVector(0,0,200));
    TArray<FEIPatrolPoint> Route; Route.SetNum(4);
    for (int32 I = 0; I < 4; ++I) Route[I].Location = FVector(5000.0 * I, 3000.0, 200);
    AI->Configure(2,1000,FVector::ZeroVector,&Route);
    AI->StartCalm(); AI->StartCalm();
    TestEqual(TEXT("walking to point 2"), AI->RouteIndex, 2);
    FEISavedUnit Saved; AI->SavePatrol(Saved);
    TestEqual(TEXT("the last point reached is 1"), Saved.PatrolPoint, 1);
    // The load: a fresh configuration, then the record.
    AI->Configure(2,1000,FVector::ZeroVector,&Route);
    AI->RouteIndex = 0;
    AI->RestorePatrol(Saved);
    AI->StartCalm();
    TestEqual(TEXT("the loaded patrol walks to point 2 again"), AI->RouteIndex, 2);
    // PAR-c2527d0: saved during point 1's glances, the loaded patroller goes on to point 2 (before: the save held
    // point 0, so the load walked back to point 1 and replayed its glances).
    AI->Configure(2,1000,FVector::ZeroVector,&Route);
    AI->RouteIndex = 0;
    U->SetActorLocation(Route[1].Location);  // within 50 cm: StartCalm arrives at once
    AI->StartCalm();
    TestEqual(TEXT("arrived at point 1"), AI->RouteIndex, 1);
    FEISavedUnit AtPoint; AI->SavePatrol(AtPoint);
    TestEqual(TEXT("the point reached is saved"), AtPoint.PatrolPoint, 1);
    AI->Configure(2,1000,FVector::ZeroVector,&Route);
    AI->RouteIndex = 0;
    AI->RestorePatrol(AtPoint);
    AI->StartCalm();
    TestEqual(TEXT("the loaded patrol goes on to point 2"), AI->RouteIndex, 2);
    U->SetActorLocation(FVector(0,0,200));
    // An older save has no cursor: the patrol starts as before.
    AI->RouteIndex = 0; AI->RestorePatrol(FEISavedUnit());
    TestEqual(TEXT("no cursor: unchanged"), AI->RouteIndex, 0);
    // A guard keeps none.
    AI->Configure(1,1000,FVector(20000,0,200),nullptr);
    FEISavedUnit Guard; AI->SavePatrol(Guard);
    TestEqual(TEXT("a guard saves no cursor"), Guard.PatrolPoint, -1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignEmptyPatrolTest, "CursedLands.Campaign.AI.EmptyPatrolOwnPoint",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignEmptyPatrolTest::RunTest(const FString& Parameters)
{
    // ACC-9bf084d: game.exe's patrol with no points (0x5d16b0) adds one at the unit, the coordinates
    // (round(2 m) + 0.5) * 0.5 (0x5d12b0), and patrols it: it arrives and looks round with the default looks.
    // Ours made it a sentry at its home instead.
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIUnit* U = World->SpawnActor<AEIUnit>();
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("actors"), U && AI)) return false;
    AI->Possess(U);
    U->SetActorLocation(FVector(123, -456, 200));  // logic (1.23 m, 4.56 m)
    AI->Configure(2, 1000, FVector(20000, 0, 200), nullptr);
    AI->StartCalm();
    float Radius = 0.0f, Stay = 0.0f;
    FVector Home;
    TArray<FEIPatrolPoint> Route;
    AI->CalmParams(Radius, Home, Stay, Route);
    if (!TestEqual(TEXT("one point was added (before: none, a sentry)"), Route.Num(), 1)) return false;
    const FVector At = EILogicAt(U);
    const FVector Expected(125.0, -475.0, At.Z);  // x: round(2.46) = 2 -> 1.25 m; y: round(9.12) = 9 -> 4.75 m
    TestTrue(FString::Printf(TEXT("at the unit's cell, %s"), *Route[0].Location.ToString()), Route[0].Location.Equals(Expected, 0.01));
    TestTrue(TEXT("with no looks of its own"), Route[0].Glances.IsEmpty());
    TestEqual(TEXT("the patrol reached its point at once (not a walk to its home)"), AI->PatrolArrivals, 1);
    AI->StartCalm();
    AI->CalmParams(Radius, Home, Stay, Route);
    TestEqual(TEXT("the next round keeps the one point"), Route.Num(), 1);
    TestEqual(TEXT("and patrols it again"), AI->PatrolArrivals, 2);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignBackstabReloadTest, "CursedLands.Campaign.AI.BackstabReload",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignBackstabReloadTest::RunTest(const FString& Parameters)
{
    // Port audit AUD-280c9e2: a committed backstab saved before its impact lands as a backstab after the load (its
    // flag and its committed damage factor), not as an ordinary hit.
    // The restore replays only in the zone it was saved in (AEIPlayGameMode::CurrentZone): the running game's world.
    UWorld* World = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetAuthGameMode<AEIPlayGameMode>()) { World = Context.World(); break; }
    if (!World) { AddInfo(TEXT("no play game world here: skipped")); return true; }
    FActorSpawnParameters Spawn; Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* U = World->SpawnActor<AEIUnit>(AEIUnit::StaticClass(), FTransform(FVector(0, 0, 100000)), Spawn);
    AEIUnit* T = World->SpawnActor<AEIUnit>(AEIUnit::StaticClass(), FTransform(FVector(200, 0, 100000)), Spawn);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>(AEIUnitAI::StaticClass(), FTransform(), Spawn);
    ON_SCOPE_EXIT { if (AI) AI->Destroy(); if (U) U->Destroy(); if (T) T->Destroy(); };
    if (!TestTrue(TEXT("actors"), U && T && AI)) return false;
    AI->Possess(U);
    AI->bBlowCommitted = true; AI->ImpactIn = 0.3f; AI->BlowTarget = T; AI->BlowReach2 = 4.0f;
    AI->bBlowLands = true; AI->bBlowBackstab = true; AI->BlowAim = 0;
    AI->BlowDamage.Raw = 12.0f; AI->BlowDamage.Types[0] = 1.0f; AI->BlowDamage.BackstabFactor = 3.5f;
    FEISavedUnit Saved; AI->SaveActionState(Saved);
    TestTrue(TEXT("the save keeps the backstab"), Saved.bPhaseBlowBackstab);
    TestEqual(TEXT("and its factor"), Saved.PhaseBlowBackstabFactor, 3.5f);
    // The load: a fresh AI state, then the record.
    AI->bBlowCommitted = false; AI->ImpactIn = -1.0f; AI->bBlowBackstab = false;
    AI->DetachedBlowIn = -1.0f; AI->bDetachedBackstab = false; AI->DetachedBlowDamage = {};
    AI->ResumeSavedAction(Saved, nullptr, T);
    TestEqual(TEXT("the blow is due again"), AI->DetachedBlowIn, 0.3f);
    TestTrue(TEXT("as a backstab"), AI->bDetachedBackstab);
    TestEqual(TEXT("with its committed factor"), AI->DetachedBlowDamage.BackstabFactor, 3.5f);
    TestEqual(TEXT("and raw damage"), AI->DetachedBlowDamage.Raw, 12.0f);
    // BuildAttackHit fixes the mode when the swing begins. Changing it
    // while the swing is pending, including over a load, cannot reroll it.
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    TGuardValue<int32> ModeGuard(Mode->GodMode, 2);
    U->bPlayerUnit = true;
    AI->bBlowCommitted = true; AI->ImpactIn = 0.3f; AI->BlowTarget = T;
    AI->bBlowBackstab = false; AI->BlowAim = -1;
    AI->BlowReach2 = FMath::Square(300.f);
    AI->bBlowLands = AI->RollBlow(T, AI->BlowAim, false);
    TestTrue(TEXT("the scripted attack committed a hit"), AI->bBlowLands);
    AI->BlowDamage = AI->SampleBlowDamage(false);
    AI->DrawCommittedPart(T);
    TestTrue(TEXT("a protected attack uses all locations and types"), AI->BlowDamage.bAllLocations
        && AI->BlowDamage.Raw > 1.e35f && AI->BlowDamage.Types[5] == 1.f && AI->BlowDamage.Part == -1);
    AI->SaveActionState(Saved);
    Mode->GodMode = 1;
    TestFalse(TEXT("byte one protects without changing attacks"), AI->SampleBlowDamage(false).bAllLocations);
    AI->bBlowCommitted = false; AI->ImpactIn = -1.0f;
    AI->DetachedBlowIn = -1.0f; AI->DetachedBlowDamage = {};
    AI->ResumeSavedAction(Saved, nullptr, T);
    TestTrue(TEXT("the saved attack keeps its original mode"), AI->DetachedBlowDamage.bAllLocations);
    T->HP = T->Stats.MaxHP = 100.f;
    // Advance the actual detached action. Calling LandBlow directly
    // would omit its saved hit roll and roll again at the new mode.
    T->bPlayerUnit = true;
    AI->Tick(Saved.PhaseBlowIn);
    TestEqual(TEXT("the restored hit reached its target"), AI->Hits, 1);
    TestEqual(TEXT("the target's own protection still applies"), T->HP, 100.f);
    T->bPlayerUnit = false;
    AI->ResumeSavedAction(Saved, nullptr, T);
    AI->Tick(Saved.PhaseBlowIn);
    TestEqual(TEXT("the same hit reached a mortal target"), AI->Hits, 2);
    TestFalse(TEXT("the same hit defeats a mortal target"), T->IsAlive());
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignDirectStrikeReloadTest, "CursedLands.Campaign.AI.DirectStrikeReload",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignDirectStrikeReloadTest::RunTest(const FString& Parameters)
{
    // Port audit AUD-3fd9203: a free-aim swing saved after its windup and before its strike frame keeps its countdown,
    // direction, aim and fallback view, so the strike is dispatched after the load (DirectMeleeTick).
    UWorld* World = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetAuthGameMode<AEIPlayGameMode>()) { World = Context.World(); break; }
    if (!World) { AddInfo(TEXT("no play game world here: skipped")); return true; }
    FActorSpawnParameters Spawn; Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* U = World->SpawnActor<AEIUnit>(AEIUnit::StaticClass(), FTransform(FVector(0, 0, 100000)), Spawn);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>(AEIUnitAI::StaticClass(), FTransform(), Spawn);
    ON_SCOPE_EXIT { if (AI) AI->Destroy(); if (U) U->Destroy(); };
    if (!TestTrue(TEXT("actors"), U && AI)) return false;
    AI->Possess(U);
    AI->DirectImpactIn = 0.25f;
    AI->DirectStrikeDirection = FVector(0, 1, 0);
    AI->DirectStrikeAim = 2;
    AI->bDirectStrikeView = true;
    AI->DirectStrikeViewOffset = FVector(0, 0, 180);
    AI->DirectStrikeViewDirection = FVector(1, 0, 0);
    FEISavedUnit Saved; AI->SaveActionState(Saved);
    TestEqual(TEXT("the save keeps the countdown"), Saved.PhaseDirectIn, 0.25f);
    AI->DirectImpactIn = -1.0f; AI->DirectStrikeDirection = FVector::ZeroVector; AI->DirectStrikeAim = -1; AI->bDirectStrikeView = false;
    AI->ResumeSavedAction(Saved, nullptr, nullptr);
    TestEqual(TEXT("the strike is due again"), AI->DirectImpactIn, 0.25f);
    TestTrue(TEXT("in its saved direction"), AI->DirectStrikeDirection.Equals(FVector(0, 1, 0), 1e-4));
    TestEqual(TEXT("at its aim"), AI->DirectStrikeAim, 2);
    TestTrue(TEXT("with its fallback view"), AI->bDirectStrikeView && AI->DirectStrikeViewDirection.Equals(FVector(1, 0, 0), 1e-4));
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignCastBarReloadTest, "CursedLands.Campaign.AI.CastBarReload",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignCastBarReloadTest::RunTest(const FString& Parameters)
{
    // Port audit AUD-bcf6aea: a paid cast keeps its target's enemy bar for the cast's length (NoteUIPaidCast), and a
    // committed blow until its impact. Neither relationship was saved, so a load showed no bar for a full-health
    // target the spell or blow was still coming for. campaign_state.gd saves "cast_target" / "cast_left" and
    // _pending_hit with the phase and replays both.
    UWorld* World = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetAuthGameMode<AEIPlayGameMode>()) { World = Context.World(); break; }
    if (!World) { AddInfo(TEXT("no play game world here: skipped")); return true; }
    FActorSpawnParameters Spawn; Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* U = World->SpawnActor<AEIUnit>(AEIUnit::StaticClass(), FTransform(FVector(0, 0, 100000)), Spawn);
    AEIUnit* T = World->SpawnActor<AEIUnit>(AEIUnit::StaticClass(), FTransform(FVector(200, 0, 100000)), Spawn);
    AEIUnit* V = World->SpawnActor<AEIUnit>(AEIUnit::StaticClass(), FTransform(FVector(-200, 0, 100000)), Spawn);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>(AEIUnitAI::StaticClass(), FTransform(), Spawn);
    ON_SCOPE_EXIT { if (AI) AI->Destroy(); if (U) U->Destroy(); if (T) T->Destroy(); if (V) V->Destroy(); };
    if (!TestTrue(TEXT("actors"), U && T && V && AI)) return false;
    AI->Possess(U);
    const double Now = World->GetTimeSeconds();
    AI->UICastTarget = T;
    AI->UICastUntil = Now + 0.8;
    FEISavedUnit Saved; AI->SaveActionState(Saved);
    TestTrue(TEXT("the save keeps the paid cast's time left"), FMath::IsNearlyEqual(Saved.PhaseCastBarLeft, 0.8f, 0.01f));
    // The load: a fresh AI, then the record with its resolved target.
    AI->ClearUICombat();
    TestNull(TEXT("no bar before the restore"), AI->UICombatTarget());
    AI->ResumeSavedAction(Saved, nullptr, nullptr, nullptr, T);
    TestTrue(TEXT("the paid cast's target keeps its bar"), AI->UICombatTarget() == T);
    TestTrue(TEXT("for the time it had left"), FMath::IsNearlyEqual(AI->UICastUntil - World->GetTimeSeconds(), 0.8, 0.01));
    // An expired relationship is not saved.
    AI->UICastUntil = World->GetTimeSeconds() - 0.1;
    FEISavedUnit Expired; AI->SaveActionState(Expired);
    TestEqual(TEXT("an expired cast saves no time"), Expired.PhaseCastBarLeft, 0.0f);
    // A committed blow brings its victim's bar back with the blow.
    AI->ClearUICombat();
    AI->bBlowCommitted = true; AI->ImpactIn = 0.3f; AI->BlowTarget = V; AI->BlowReach2 = 4.0f; AI->bBlowLands = true;
    FEISavedUnit Blow; AI->SaveActionState(Blow);
    AI->bBlowCommitted = false; AI->ImpactIn = -1.0f; AI->DetachedBlowIn = -1.0f;
    AI->ResumeSavedAction(Blow, nullptr, V);
    TestTrue(TEXT("the blow's victim keeps its bar"), AI->UICombatTarget() == V);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignRestHoldReloadTest, "CursedLands.Campaign.AI.RestHoldReload",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignRestHoldReloadTest::RunTest(const FString& Parameters)
{
    // Port audit AUD-be37b35: a rest-marked glance (the Rest order 0xb) rests the NPC from the think that sets its
    // deadline until the row is dropped. The save keeps the row and its time left, but the restore left the rest
    // latch off, so the NPC stood for the rest of the hold. campaign_state.gd keeps "resting".
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIUnit* U = World->SpawnActor<AEIUnit>();
    AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
    if (U && !AI)
    {
        AI = World->SpawnActor<AEIUnitAI>();
        if (AI) AI->Possess(U);
    }
    if (!TestTrue(TEXT("a unit and its AI"), U && AI)) return false;
    const auto Load = [&](bool bRestRow, float Left)
    {
        FEISavedUnit In;
        In.bCalmBusy = true;
        FEISavedGlance& G = In.CalmLook.AddDefaulted_GetRef();
        G.Yaw = 90.0f;
        G.Hold = 3.0f;
        G.bRest = bRestRow;
        In.CalmUntilLeft = Left;
        AI->RestoreCalm(In);
    };
    Load(true, 1.5f);
    TestTrue(TEXT("a save during a rest hold reloads resting (before: standing)"), AI->IsResting());
    Load(true, -1.0f);
    TestFalse(TEXT("a rest row whose hold has not begun is not resting yet"), AI->IsResting());
    Load(false, 1.5f);
    TestFalse(TEXT("an ordinary glance's hold is not a rest"), AI->IsResting());
    return true;
}
// AUD-810ea6b: 5d1e90 keeps the smaller of the fading minimum and the new level when the new suspicion is at the same
// point; a new point restarts it. No tick runs between the notices, so no walk has moved the minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISuspicionSamePointTest, "CursedLands.Campaign.AI.SuspicionSamePointKeepsItsMinimum",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISuspicionSamePointTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            auto* Candidate = UEIGameDataSubsystem::Get(Existing);
            if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Existing->GetGameInstance();
                Data = Candidate;
                break;
            }
        }
    if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated suspicion world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    Row.Name = TEXT("watch");
    const FEIUnitStats Stats = Data->UnitStats(Row.Prototype, true);
    Row.Template = Stats.Figure;
    Row.Texture = TEXT("default0");
    Row.Complexion = Stats.Complexion;
    Row.Side = 1;
    auto* Watcher = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    auto* A = Watcher ? Cast<AEIUnitAI>(Watcher->GetController()) : nullptr;
    if (!TestNotNull(TEXT("a watcher with its AI"), A)) return false;
    const auto Saved = [A]() { FEISavedSuspicion S; A->SaveSuspicion(S); return S; };
    const FVector At = Watcher->GetActorLocation() + FVector(3000.0, 0.0, 0.0);

    A->Suspect(At, 200.0f, -2.0f);
    FEISavedSuspicion S = Saved();
    if (!TestTrue(TEXT("a suspicion at 200 with its minimum 200"), S.bHas && FMath::IsNearlyEqual(S.M, 200.0f, 0.01f))) return false;
    A->Suspect(At, 1000.0f, -2.0f);  // a stronger notice at the same point
    S = Saved();
    TestTrue(TEXT("the stronger notice took over (level 1000)"), S.bHas && FMath::IsNearlyEqual(S.L0, 1000.0f, 0.01f));
    TestEqual(TEXT("the fading minimum is the smaller of the two (before: 1000)"), S.M, 200.0f);
    A->Suspect(At + FVector(1000.0, 0.0, 0.0), 1500.0f, -2.0f);  // another point restarts the minimum
    S = Saved();
    TestTrue(TEXT("the notice at another point took over (level 1500)"), S.bHas && FMath::IsNearlyEqual(S.L0, 1500.0f, 0.01f));
    TestEqual(TEXT("a new point's minimum is its level"), S.M, 1500.0f);
    return !HasAnyErrors();
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptFollowDeadLeaderTest, "CursedLands.Campaign.AI.ScriptFollowDeadLeader",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

// PAR-423494f: a scripted follower (UMFollow, logic model 6) whose leader dies stands where it is
// (ei-rebuild unit_ai.cpp:469-473 UpdateFollow stops on a dead target); before, it walked to the body.
bool FEIScriptFollowDeadLeaderTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIUnit* U = World->SpawnActor<AEIUnit>();
    AEIUnit* L = World->SpawnActor<AEIUnit>();
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("actors"), U && L && AI)) return false;
    AI->Possess(U); U->Side = L->Side = 1;
    U->SetActorLocation(FVector(0,0,200)); L->SetActorLocation(FVector(2000,0,200));
    AI->ScriptCalm(6, FVector::ZeroVector, 0.0f, 0.0f, L);
    AI->StartCalm();
    TestEqual(TEXT("a living leader 20 m away is followed"), AI->FollowWalks, 1);
    TestTrue(TEXT("its distance is known"), AI->FollowDistance() > 19.0f);
    // This world has no navigation, so the move ended at once: put the follower back on its way.
    AI->State = AEIUnitAI::EState::Walking;
    L->Kill();
    TestFalse(TEXT("the leader is dead"), L->IsAlive());
    AI->Tick(0.05f);
    TestTrue(TEXT("the walk stops when the leader dies (before: it went on to the body)"), AI->State != AEIUnitAI::EState::Walking);
    AI->StartCalm();
    TestTrue(TEXT("no new walk to the dead leader (before: one)"), AI->FollowWalks == 1 && AI->State == AEIUnitAI::EState::Idle);
    TestTrue(TEXT("a dead leader has no follow distance"), AI->FollowDistance() < 0.0f);
    return true;
}
#endif
