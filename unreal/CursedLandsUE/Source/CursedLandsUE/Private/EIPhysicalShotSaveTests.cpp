#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionState.h"
#include "EICoopSessionGameplayState.h"
#include "EIDirectAim.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIMissile.h"
#include "EIPlayGameMode.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Templates/UnrealTemplate.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignPhysicalShotSnapshotTest, "CursedLands.Campaign.Combat.SavedPhysicalShotSnapshot",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignPhysicalShotSnapshotTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with an open campaign"), Game)) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated save and replay world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    TGuardValue<int32> LaunchCount(AEIMissile::Launched, AEIMissile::Launched);
    TGuardValue<int32> ArrivalCount(AEIMissile::Arrived, AEIMissile::Arrived);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("actual campaign authority installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("native campaign authority"), Mode)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map provides authored spawn rows"), Mode->Map.Get())) return false;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

    FEIUnitSpawn& Authored = Mode->Map->UnitSpawns.AddDefaulted_GetRef();
    Authored.Template = TEXT("unhuma");
    Authored.Texture = TEXT("default0");
    Authored.Prototype = TEXT("Human Hero");
    Authored.Nid = 4242;
    Authored.Name = TEXT("archive guard");
    Authored.Side = 1;
    Authored.Location = FVector(1600.0, 0.0, 0.0);

    FEIUnitSpawn MercSpawn = Authored;
    MercSpawn.Nid = 0;
    MercSpawn.Name = TEXT("merc1");
    MercSpawn.Side = 0;
    MercSpawn.Location = FVector::ZeroVector;
    FEISavedUnit& Pending = Mode->PendingRecords.AddDefaulted_GetRef();
    Pending.bRoster = Pending.bPending = true;
    Pending.MobName = TEXT("waiting roster member");

    constexpr float StartingHP = 100.0f;
    constexpr float Damage = 20.0f;
    const FVector PetAt(3200.0, 0.0, 0.0);
    FEISavedUnit PetSeed;
    PetSeed.Prototype = Authored.Prototype;
    PetSeed.LookTemplate = Authored.Template;
    PetSeed.LookTexture = Authored.Texture;
    PetSeed.MobName = TEXT("archive pet");
    PetSeed.bHasPetState = PetSeed.bPet = PetSeed.bPetRecord = true;
    PetSeed.TameStage = 3;
    PetSeed.HP = PetSeed.MaxHP = StartingHP;

    const auto AddNpc = [&]()
    {
        AEIUnit* Npc = Mode->SpawnUnit(Authored, false);
        if (Npc) Npc->SpawnIndex = 0;
        return Npc;
    };
    const auto AddMerc = [&]()
    {
        AEIUnit* Merc = Mode->SpawnUnit(MercSpawn, true);
        if (Merc)
        {
            Merc->MercNumber = 1;
            Mode->Party.Add(Merc);
        }
        return Merc;
    };
    const auto HealthFixture = [](AEIUnit* Unit)
    {
        Unit->Body.empty = true;
        Unit->Stats.MaxHP = Unit->HP = StartingHP;
        Unit->Stats.Armour.Init(0.0f, 7);
    };
    AEIUnit* Npc = AddNpc();
    AEIUnit* Merc = AddMerc();
    AEIUnit* Pet = Mode->DeployPet(PetSeed, PetAt, true);
    if (!TestTrue(TEXT("live authored guard, party mercenary and travelled pet"),
        Npc && Merc && Pet && Pet->bPet && Pet->SpawnIndex == INDEX_NONE && Mode->Party.Num() == 1)) return false;
    HealthFixture(Npc);
    HealthFixture(Merc);
    HealthFixture(Pet);

    ei::direct::Shot Prepared;
    Prepared.raw = Damage;
    Prepared.types[2] = 1.0f;
    Prepared.aim = 1;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Launch = [&](AEIUnit* Shooter, AEIUnit* Target)
    {
        AEIMissile* Shot = World->SpawnActor<AEIMissile>(Shooter->GetActorLocation(), FRotator::ZeroRotator, Spawn);
        if (Shot)
        {
            Shot->Launch(Shooter, Target, true, Prepared);
            Shot->Tick(0.1f);
        }
        return Shot;
    };
    AEIMissile* MercShot = Launch(Merc, Npc);
    AEIMissile* GuardShot = Launch(Npc, Pet);
    if (!TestTrue(TEXT("two live shots have advanced without impact"), IsValid(MercShot) && IsValid(GuardShot)
        && !MercShot->IsActorBeingDestroyed() && !GuardShot->IsActorBeingDestroyed()
        && Npc->HP == StartingHP && Pet->HP == StartingHP)) return false;
    const FVector MercShotAt = MercShot->GetActorLocation(), GuardShotAt = GuardShot->GetActorLocation();

    auto* Save = Mode->MakeSaveGame(false);
    if (!TestTrue(TEXT("full native save captures two airborne shafts"),
        Save && Save->Units.Num() == 1 && Save->Party.Num() == 3 && Save->PhysicalShots.Num() == 2)) return false;
    TestTrue(TEXT("archive inserts waiting row before the mercenary and appends the pet"),
        Save->Party[0].bPending && Save->Party[1].Merc == Merc->MercNumber && Save->Party[2].bPetRecord);
    const auto HasShot = [Save](EISavedMissileActorKind Source, int32 SourceIndex, EISavedMissileActorKind Target, int32 TargetIndex)
    {
        return Save->PhysicalShots.ContainsByPredicate([=](const FEISavedPhysicalShot& Shot)
        {
            return Shot.Source.Kind == Source && Shot.Source.Index == SourceIndex
                && Shot.Target.Kind == Target && Shot.Target.Index == TargetIndex;
        });
    };
    TestTrue(TEXT("mercenary source uses archive row one"),
        HasShot(EISavedMissileActorKind::Party, 1, EISavedMissileActorKind::Unit, 0));
    TestTrue(TEXT("authored shooter targets the pet's exact party record"),
        HasShot(EISavedMissileActorKind::Unit, 0, EISavedMissileActorKind::Party, 2));

    const auto* ZoneSnapshot = Mode->MakeSnapshot(false);
    TestTrue(TEXT("travel snapshot does not capture airborne shafts"), ZoneSnapshot && ZoneSnapshot->PhysicalShots.IsEmpty());
    {
        TGuardValue<bool> Swapped(Mode->bPartySwapped, true);
        const auto* Redeploy = Mode->MakeSaveGame(false);
        TestTrue(TEXT("pending party replacement does not capture old shafts"),
            Redeploy && Redeploy->bRedeploy && Redeploy->PhysicalShots.IsEmpty());
    }

    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("full campaign save serializes"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
    const auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("decoded archive is compatible with the existing test profile"),
        Loaded && EIRulesProfiles::Compatible(*Loaded) && Loaded->Party.Num() == 3 && Loaded->PhysicalShots.Num() == 2)) return false;
    MercShot->Destroy();
    GuardShot->Destroy();
    Mode->RemoveUnit(Merc);
    Mode->RemoveUnit(Npc);
    Mode->RemoveUnit(Pet);

    Npc = AddNpc();
    Merc = AddMerc();
    Pet = Mode->DeployPet(Loaded->Party[2], PetAt);
    if (!TestTrue(TEXT("fresh actor bodies including the exact deployed pet record"), Npc && Merc && Pet &&
        Pet->bPet && Pet->PetId == Loaded->Party[2].PetId && Pet->SpawnIndex == INDEX_NONE)) return false;
    HealthFixture(Npc);
    HealthFixture(Merc);
    HealthFixture(Pet);
    auto* MercAI = Cast<AEIUnitAI>(Merc->GetController());
    auto* NpcAI = Cast<AEIUnitAI>(Npc->GetController());
    if (!TestTrue(TEXT("fresh shooter controllers can receive the original hit credit"), MercAI && NpcAI)) return false;
    AEIPlayGameMode::FDeployedPetRecords Deployed;
    Deployed.Emplace(Pet, &Loaded->Party[2]);
    const int32 BeforeLaunches = AEIMissile::Launched, BeforeArrivals = AEIMissile::Arrived;
    Mode->RestoreSnapshot(*Loaded, Deployed);

    TArray<AEIMissile*> Restored;
    for (TActorIterator<AEIMissile> It(World); It; ++It)
        if (!It->IsActorBeingDestroyed()) Restored.Add(*It);
    if (!TestEqual(TEXT("campaign snapshot restores both flights"), Restored.Num(), 2)) return false;
    TestTrue(TEXT("both shafts start from their exact archived positions"),
        Restored.ContainsByPredicate([&](const AEIMissile* Shot) { return Shot->GetActorLocation() == MercShotAt; }) &&
        Restored.ContainsByPredicate([&](const AEIMissile* Shot) { return Shot->GetActorLocation() == GuardShotAt; }));
    for (AEIMissile* Shot : Restored)
        for (int32 I = 0; I < 30 && IsValid(Shot) && !Shot->IsActorBeingDestroyed(); ++I)
            Shot->Tick(ei::play::LogicTick);

    TestEqual(TEXT("restore never counts a new launch"), AEIMissile::Launched, BeforeLaunches);
    TestEqual(TEXT("each restored flight has one arrival"), AEIMissile::Arrived, BeforeArrivals + 2);
    TestEqual(TEXT("mercenary is credited as the authored guard's shooter"), MercAI->Hits, 1);
    TestEqual(TEXT("authored guard is credited as the redeployed pet's shooter"), NpcAI->Hits, 1);
    TestEqual(TEXT("authored guard receives its prepared damage"), Npc->HP, StartingHP - Damage);
    TestEqual(TEXT("redeployed pet receives its prepared damage"), Pet->HP, StartingHP - Damage);
    TestEqual(TEXT("unrelated mercenary takes no damage"), Merc->HP, StartingHP);

    // CL-990: the host's hero and a menu session's guest's each shoot at the guard, are shot at by it and have a
    // free-aim shot in the air. One save and one load; before, the guest's three were not in the save.
    auto* Session = UEICoopSessionSubsystem::Get(World);
    if (!TestTrue(TEXT("no live session"), Session && !Session->Authority)) return false;
    Session->Authority = MakeShared<FEICoopSessionAuthority>();
    ON_SCOPE_EXIT { Session->Authority.Reset(); };
    TGuardValue<int32> KeepDirectLaunches(AEIMissile::DirectLaunched, AEIMissile::DirectLaunched);
    TGuardValue<int32> KeepDirectExpiries(AEIMissile::DirectExpired, AEIMissile::DirectExpired);
    FEICoopSessionAuthority& A = *Session->Authority;
    A.Guests.Add(1).Name = TEXT("Zoe");
    auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
    Peer->Owner = ei::cooprost::Owner{1};
    Peer->Admitted = true;
    A.Peers.Add(MoveTemp(Peer));
    const auto Enter = [&]()
    {
        A.Gameplay = MakeShared<FEICoopSessionGameplayState>();
        A.Gameplay->Mode = Mode;
    };
    AEIUnit* Host = nullptr;
    AEIUnit* Guest = nullptr;
    const auto AddHost = [&]()
    {
        FEIUnitSpawn Zak = MercSpawn;
        Zak.Name = TEXT("Zak");
        Zak.Location = FVector(0.0, 600.0, 0.0);
        Host = Mode->SpawnUnit(Zak, true);
        if (Host) Mode->Party.Add(Host);
    };
    const auto AddGuest = [&]()
    {
        // PrepareGameplayPeer: in the session's registry, not in the host's units or party.
        FEIUnitSpawn Zoe = MercSpawn;
        Zoe.Name = TEXT("Zoe");
        Zoe.Location = FVector(0.0, -600.0, 0.0);
        Guest = AEIPlayGameMode::SpawnUnitIn(World, Zoe, true);
        if (!Guest) return;
        HealthFixture(Guest);
        A.Gameplay->Entities.Add(2, Guest);
        A.Gameplay->OwnerEntity.Add(1, 2);
    };
    const auto InFlight = [World]()
    {
        TArray<AEIMissile*> Out;
        for (TActorIterator<AEIMissile> It(World); It; ++It)
            if (!It->IsActorBeingDestroyed()) Out.Add(*It);
        return Out;
    };
    const auto Fly = [&]()
    {
        for (AEIMissile* Shot : InFlight())
            for (int32 I = 0; I < 30 && IsValid(Shot) && !Shot->IsActorBeingDestroyed(); ++I) Shot->Tick(ei::play::LogicTick);
    };
    const auto Clear = [&]()
    {
        for (AEIMissile* Shot : InFlight()) Shot->Destroy();
        // A load starts in a world whose script registry holds none of these.
        if (auto* Script = UEIScriptSubsystem::Get(World))
            for (AEIUnit* Unit : {Npc, Host, Guest}) Script->ForgetRemovedUnit(Unit);
        Mode->RemoveUnit(Npc);
        Mode->RemoveUnit(Host);
        Mode->RemoveUnit(Guest);
        Npc = Host = Guest = nullptr;
    };
    const auto GuestRows = [](const UEISaveGame& From)
    {
        const FString Zoe = TEXT("guest:zoe");
        return From.PhysicalShots.FilterByPredicate([&Zoe](const FEISavedPhysicalShot& S) { return S.Source.Guest == Zoe || S.Target.Guest == Zoe; });
    };
    // The same shots, not aged: each row's place, way left and launch weapon.
    const auto Same = [](const TArray<FEISavedPhysicalShot>& One, const TArray<FEISavedPhysicalShot>& Two)
    {
        if (One.Num() != Two.Num()) return false;
        for (const FEISavedPhysicalShot& X : One)
            if (!Two.ContainsByPredicate([&X](const FEISavedPhysicalShot& Y)
                { return X.Position == Y.Position && X.Remaining == Y.Remaining && X.bDirect == Y.bDirect && X.LaunchWeaponInstance == Y.LaunchWeaponInstance
                    && X.Source.Kind == Y.Source.Kind && X.Source.Guest == Y.Source.Guest && X.Target.Kind == Y.Target.Kind && X.Target.Guest == Y.Target.Guest; })) return false;
        return true;
    };
    Mode->RemoveUnit(Merc);
    Mode->RemoveUnit(Pet);
    Mode->PendingRecords.Reset();
    Enter();
    HealthFixture(Npc);
    AddHost();
    AddGuest();
    if (!TestTrue(TEXT("both heroes"), Host && Guest)) return false;
    HealthFixture(Host);
    for (AEIUnit* Hero : {Host, Guest})
    {
        Launch(Hero, Npc);
        Launch(Npc, Hero);
        if (auto* Stray = World->SpawnActor<AEIMissile>(EIDirectAim::Muzzle(Hero), FRotator::ZeroRotator, Spawn))
        {
            Stray->LaunchDirect(Hero, FVector::UpVector, Prepared, 1800.0f);
            Stray->Tick(0.1f);
        }
    }
    auto* CoopSave = Mode->MakeSaveGame(false);
    if (!TestTrue(TEXT("a co-op save"), CoopSave != nullptr)) return false;
    TestEqual(TEXT("both heroes' three shots are saved (before: the host hero's alone)"), CoopSave->PhysicalShots.Num(), 6);
    TArray<uint8> CoopBytes;
    if (!TestTrue(TEXT("co-op save serializes"), UGameplayStatics::SaveGameToMemory(CoopSave, CoopBytes))) return false;
    const auto* CoopLoaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(CoopBytes));
    if (!TestNotNull(TEXT("co-op save reads back"), CoopLoaded)) return false;
    const TArray<FEISavedPhysicalShot> Theirs = GuestRows(*CoopLoaded);
    if (!TestEqual(TEXT("the guest's three name its hero by its key"), Theirs.Num(), 3)) return false;

    const auto Load = [&]()
    {
        Clear();
        Enter();
        Npc = AddNpc();
        AddHost();
        if (!Npc || !Host) return false;
        HealthFixture(Npc);
        HealthFixture(Host);
        Mode->RestoreSnapshot(*CoopLoaded, {});
        return true;
    };
    const auto HitsOf = [](const AEIUnit* Unit)
    {
        const auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
        return AI ? AI->Hits : -1;
    };
    if (!TestTrue(TEXT("the loaded guard and host hero"), Load())) return false;
    TestEqual(TEXT("every shot is back"), InFlight().Num(), 6);
    Fly();
    TestEqual(TEXT("the host hero's arrow lands at once"), HitsOf(Host), 1);
    TestEqual(TEXT("and the guard's at it"), HitsOf(Npc), 1);
    TestEqual(TEXT("only they have landed"), Npc->HP, StartingHP - Damage);
    for (const AEIMissile* Shot : InFlight())
        TestTrue(TEXT("a waiting shot is shown to nobody"), Shot->IsWaiting() && Shot->IsHidden() && !Shot->VisibleToCoop());
    const auto* Between = Mode->MakeSaveGame(false);
    TestTrue(TEXT("a save before the guest is back keeps its shots as they were"),
        Between && Between->PhysicalShots.Num() == 3 && Same(GuestRows(*Between), Theirs));
    AddGuest();
    if (!TestNotNull(TEXT("the guest's loaded hero"), Guest)) return false;
    Mode->ResumeWaitingSpells();
    const auto* Resumed = Mode->MakeSaveGame(false);
    TestTrue(TEXT("they go on from there with its body"), Resumed && Same(GuestRows(*Resumed), Theirs)
        && !InFlight().ContainsByPredicate([](const AEIMissile* Shot) { return Shot->IsWaiting() || Shot->IsHidden(); }));
    Fly();
    TestEqual(TEXT("the guest hero's arrow lands as the host's did"), HitsOf(Guest), 1);
    TestEqual(TEXT("and the guard's at it, too"), HitsOf(Npc), 2);
    TestEqual(TEXT("the guard is hurt by both heroes"), Npc->HP, StartingHP - 2.0f * Damage);
    TestEqual(TEXT("nothing stays in the air"), InFlight().Num(), 0);

    // The player is not here: its arrow at the guard hits without it; its free aim and the arrow at it wait on.
    A.Peers.Reset();
    if (!TestTrue(TEXT("loaded again"), Load())) return false;
    Fly();
    TestEqual(TEXT("an absent guest's arrow still hits"), Npc->HP, StartingHP - 2.0f * Damage);
    const auto* Away = Mode->MakeSaveGame(false);
    TestTrue(TEXT("the shots that need its body are kept"), Away && Away->PhysicalShots.Num() == 2 && GuestRows(*Away).Num() == 2);

    // CL-1114: the guard fights a hero, knows of it, has a blow on its way to it and a call against it to hear. A save
    // named only the host's party there, so after a load the guard had nothing against a guest's hero.
    auto Again = MakeUnique<FEICoopSessionAuthority::FPeer>();
    Again->Owner = ei::cooprost::Owner{1};
    Again->Admitted = true;
    A.Peers.Add(MoveTemp(Again));
    auto* Hostility = World->GetSubsystem<UEIHostilitySubsystem>();
    if (!TestNotNull(TEXT("the hostility registry"), Hostility)) return false;
    struct FFight {bool bAttack = false, bKnown = false, bBlow = false, bCall = false;};
    const auto FightOf = [&](const AEIUnit* Hero)
    {
        FFight Out;
        const auto* AI = Npc ? Cast<AEIUnitAI>(Npc->GetController()) : nullptr;
        if (!AI || !Hero) return Out;
        Out.bAttack = AI->CurrentTarget() == Hero;
        Out.bKnown = AI->HasNoticed(Hero);
        Out.bBlow = AI->DetachedBlowTarget == Hero && AI->DetachedBlowIn == 0.5f && AI->DetachedBlowDamage.Raw == Damage;
        for (const auto& Sound : Hostility->SoundsFor(Npc)) Out.bCall |= Hostility->SoundThreat(Sound) == Hero;
        return Out;
    };
    const auto All = [](const FFight& F) { return F.bAttack && F.bKnown && F.bBlow && F.bCall; };
    const auto None = [](const FFight& F) { return !F.bAttack && !F.bKnown && !F.bBlow && !F.bCall; };
    const auto Reread = [&](const UEISaveGame* From) -> const UEISaveGame*
    {
        TArray<uint8> Row;
        return From && UGameplayStatics::SaveGameToMemory(const_cast<UEISaveGame*>(From), Row)
            ? Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Row)) : nullptr;
    };
    for (const bool bGuest : {false, true})
    {
        const auto Say = [bGuest](const TCHAR* What) { return FString(bGuest ? TEXT("a guest's hero: ") : TEXT("the host's hero: ")) + What; };
        Clear();
        Enter();
        Npc = AddNpc();
        AddHost();
        AddGuest();
        if (!TestTrue(Say(TEXT("the guard and both heroes")), Npc && Host && Guest)) return false;
        HealthFixture(Npc);
        HealthFixture(Host);
        AEIUnit* Hero = bGuest ? Guest : Host;
        auto* GuardAI = Cast<AEIUnitAI>(Npc->GetController());
        if (!TestNotNull(Say(TEXT("the guard's mind")), GuardAI)) return false;
        GuardAI->State = AEIUnitAI::EState::Fighting;
        GuardAI->Target = Hero;
        GuardAI->RestoreNoticed(Hero);
        GuardAI->DetachedBlowIn = 0.5f;
        GuardAI->DetachedBlowTarget = Hero;
        GuardAI->bDetachedLands = true;
        GuardAI->DetachedBlowDamage = {};
        GuardAI->DetachedBlowDamage.Raw = Damage;
        GuardAI->DetachedBlowDamage.Types[2] = 1.0f;
        Hostility->RestoreSound(Npc, FVector2D(3.0, 4.0), 40, Hero);
        if (!TestTrue(Say(TEXT("the fight is on")), All(FightOf(Hero)))) return false;
        const UEISaveGame* Fought = Reread(Mode->MakeSaveGame(false));
        if (!TestNotNull(Say(TEXT("the save reads back")), Fought)) return false;
        const auto Restore = [&](const UEISaveGame& From)
        {
            Clear();
            Enter();
            Npc = AddNpc();
            AddHost();
            if (!Npc || !Host) return false;
            HealthFixture(Npc);
            HealthFixture(Host);
            Mode->RestoreSnapshot(From, {});
            return true;
        };
        if (!TestTrue(Say(TEXT("loaded")), Restore(*Fought))) return false;
        TestTrue(Say(TEXT("the guard has nothing against the wrong hero")), bGuest ? None(FightOf(Host)) : All(FightOf(Host)));
        const UEISaveGame* Early = Reread(Mode->MakeSaveGame(false));  // before the guest is back
        AddGuest();
        Mode->ResumeWaitingSpells();
        const auto Check = [&](const TCHAR* When)
        {
            const FFight F = FightOf(bGuest ? Guest : Host);
            TestTrue(Say(When) + TEXT(": the guard attacks it (guest before: nobody)"), F.bAttack);
            TestTrue(Say(When) + TEXT(": knows of it"), F.bKnown);
            TestTrue(Say(When) + TEXT(": its blow is on the way"), F.bBlow);
            TestTrue(Say(When) + TEXT(": the call against it is still to be heard"), F.bCall);
            TestTrue(Say(When) + TEXT(": and nothing against the other"), None(FightOf(bGuest ? Host : Guest)));
        };
        Check(TEXT("after the load"));
        if (!TestTrue(Say(TEXT("the save made before the guest was back loads")), Early && Restore(*Early))) return false;
        AddGuest();
        Mode->ResumeWaitingSpells();
        Check(TEXT("after a save made meanwhile"));
        if (!bGuest) continue;
        // A guard that found another enemy meanwhile keeps to it; one that died takes nothing up.
        if (!TestTrue(Say(TEXT("loaded once more")), Restore(*Fought))) return false;
        GuardAI = Cast<AEIUnitAI>(Npc->GetController());
        GuardAI->State = AEIUnitAI::EState::Fighting;
        GuardAI->Target = Host;
        AddGuest();
        Mode->ResumeWaitingSpells();
        TestTrue(Say(TEXT("a guard busy with the host's hero stays on it, and knows of the guest's")),
            GuardAI->CurrentTarget() == Host && FightOf(Guest).bKnown);
        // Entering a zone again forgets the party's heroes; a guest's is one of them (GitHub #261).
        FEISavedUnit Resident = Fought->Units[0];
        AEIPlayGameMode::RevisitResidentRecord(Resident);
        auto* Revisit = DuplicateObject<UEISaveGame>(Fought, GetTransientPackage());
        Revisit->Units[0] = Resident;
        if (!TestTrue(Say(TEXT("entered again")), Restore(*Revisit))) return false;
        AddGuest();
        Mode->ResumeWaitingSpells();
        const FFight Left = FightOf(Guest);
        TestTrue(Say(TEXT("a resident of a zone entered again has no attack, blow or notice left")), !Left.bAttack && !Left.bBlow && !Left.bKnown);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignDirectWeaponEnchantmentTest, "CursedLands.Campaign.Combat.DirectWeaponEnchantment",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignDirectWeaponEnchantmentTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("open campaign data and item database"), Game && Data)) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated weapon contact world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    TGuardValue<int32> KeepLaunches(AEIMissile::Launched, AEIMissile::Launched);
    TGuardValue<int32> KeepArrivals(AEIMissile::Arrived, AEIMissile::Arrived);
    TGuardValue<int32> KeepDirectLaunches(AEIMissile::DirectLaunched, AEIMissile::DirectLaunched);
    TGuardValue<int32> KeepDirectArrivals(AEIMissile::DirectArrived, AEIMissile::DirectArrived);
    TGuardValue<int32> KeepDirectBlocks(AEIMissile::DirectBlocked, AEIMissile::DirectBlocked);
    TGuardValue<int32> KeepDirectExpiries(AEIMissile::DirectExpired, AEIMissile::DirectExpired);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    World->InitializeActorsForPlay(FURL());

    const ei::Database& Db = *Data->Game().db;
    const FString PlainBow = TEXT("long bow.iron");
    const FString Bow = TEXT("long bow.iron|weak{it}");
    const FString Sword = TEXT("unique sword.steel|weak{it}");
    const float Cost = float(ei::spells::parse(Db, "weak{it}").mana);
    const auto Charge = [&](const FString& Item) { return ei::shops::charge(Db, TCHAR_TO_UTF8(*Item)); };
    const float FullBow = Charge(Bow), FullSword = Charge(Sword);
    if (!TestTrue(TEXT("both real enchantments can pay for a proc"), Cost > 0.0f && FullBow > Cost && FullSword >= Cost)) return false;
    const FString DrainedBow = UTF8_TO_TCHAR(ei::shops::withCharge(Db, TCHAR_TO_UTF8(*Bow), (FullBow + Cost) * 0.5f).c_str());

    FEIUnitSpawn Body;
    Body.Prototype = TEXT("Human Hero");
    Body.Template = Data->UnitStats(Body.Prototype).Figure;
    Body.Texture = TEXT("default0");
    Body.Side = 1;
    const auto NewUnit = [&](const FVector& Ground, bool bPlayer)
    {
        Body.Location = Ground;
        return AEIPlayGameMode::SpawnUnitIn(World, Body, bPlayer);
    };
    const auto Retire = [](AEIUnit* Unit)
    {
        if (AController* Controller = Unit->GetController()) Controller->Destroy();
        Unit->Destroy();
    };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    FEISavedMissileActorRef ShooterRef;
    ShooterRef.Kind = EISavedMissileActorKind::Party;
    ShooterRef.Index = 0;
    ei::direct::Shot Prepared;
    Prepared.raw = 10.0f;
    Prepared.types[2] = 1.0f;
    Prepared.aim = 1;

    enum class ECase { PlainToSword, BowToSword, DuplicateSave, BrokenAndReplaced, EmptyRay, Unchanged };
    double Lane = 0.0;
    for (const ECase Case : {ECase::PlainToSword, ECase::BowToSword, ECase::DuplicateSave,
        ECase::BrokenAndReplaced, ECase::EmptyRay, ECase::Unchanged})
    {
        const bool bDuplicate = Case == ECase::DuplicateSave;
        const bool bNoContact = Case == ECase::EmptyRay;
        const bool bDefended = Case != ECase::Unchanged;
        const FVector Ground(0.0, Lane, 0.0);
        Lane += 4000.0;
        auto* Shooter = NewUnit(Ground, true);
        auto* Target = NewUnit(Ground + FVector(1200.0, 0.0, 0.0), false);
        if (!TestTrue(TEXT("actual shooter and victim"), Shooter && Target)) return false;
        Shooter->Weapons = {Case == ECase::PlainToSword ? PlainBow : bDuplicate ? DrainedBow : Bow};
        if (Case == ECase::PlainToSword || Case == ECase::BowToSword) Shooter->Weapons.Add(Sword);
        if (bDuplicate) Shooter->Weapons.Add(Bow);
        Shooter->WeaponWear.Init(0.0f, Shooter->Weapons.Num());
        if (bDuplicate) Shooter->WeaponWear[0] = 1.25f;
        Shooter->WeaponSlots.Reset();
        Shooter->RefreshEquipment();
        Target->Stats.HeldWeaponType = Target->Stats.WeaponTypeId = -1;
        Target->Stats.Parry = bDefended ? 1000000.0f : 0.0f;
        auto* Shot = World->SpawnActor<AEIMissile>(EIDirectAim::Muzzle(Shooter), FRotator::ZeroRotator, Spawn);
        if (!TestNotNull(TEXT("actual free-aim shaft"), Shot)) return false;
        Shot->LaunchDirect(Shooter, FVector::ForwardVector, Prepared, bNoContact ? 100.0f : 1800.0f);
        TestEqual(TEXT("launch leaves enchantment unspent"), Shooter->WeaponSpellCasts, 0);

        if (Case == ECase::PlainToSword || Case == ECase::BowToSword || bDuplicate)
        {
            if (!TestTrue(TEXT("production selector moves the other item to hand"),
                Shooter->SelectWeapon(bDuplicate ? Bow : Sword))) return false;
        }
        if (Case == ECase::BrokenAndReplaced)
        {
            const float MaxWear = ei::play::itemMaxDurability(Db, TCHAR_TO_UTF8(*Bow));
            Shooter->WearWeapon(MaxWear);
            if (!TestTrue(TEXT("broken launch copy is replaced by a newly equipped identical bow"),
                MaxWear > 0.0f && Shooter->Weapons.IsEmpty() && Shooter->EquipWeapon(Bow))) return false;
        }
        if (bDuplicate)
        {
            const FString BeforeRecharge = Shooter->Weapons[1];
            Shooter->RechargeQuick();
            TestTrue(TEXT("the launch copy changes its charge key in place"), Shooter->Weapons[1] != BeforeRecharge);
            TestEqual(TEXT("wear distinguishes the inactive duplicate"), Shooter->WeaponWear[1], 1.25f);
            Shot->Tick(0.1f);
            auto* Save = NewObject<UEISaveGame>();
            Shooter->SaveState(Save->Party.AddDefaulted_GetRef());
            AEIMissile::SaveRunning(World, Save->PhysicalShots, [&](const AEIUnit* Unit)
            {
                return Unit == Shooter ? ShooterRef : FEISavedMissileActorRef();
            });
            TArray<uint8> Bytes;
            if (!TestTrue(TEXT("duplicate weapon and shaft serialize together"),
                Save->PhysicalShots.Num() == 1 && UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
            const auto* Back = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
            if (!TestTrue(TEXT("loaded full shot and shooter rows"), Back && Back->Party.Num() == 1 && Back->PhysicalShots.Num() == 1)) return false;
            Shot->Destroy();
            Retire(Shooter);
            Shooter = NewUnit(Ground, true);
            if (!TestNotNull(TEXT("fresh shooter body"), Shooter)) return false;
            Shooter->RestoreState(Back->Party[0]);
            AEIMissile::RestoreRunning(World, Back->PhysicalShots, [&](const FEISavedMissileActorRef& Ref)
            {
                return Ref.Kind == ShooterRef.Kind && Ref.Index == ShooterRef.Index ? Shooter : nullptr;
            });
            Shot = nullptr;
            for (TActorIterator<AEIMissile> It(World); It; ++It)
                if (!It->IsActorBeingDestroyed()) Shot = *It;
            if (!TestNotNull(TEXT("actual restored free-aim shaft"), Shot)) return false;
        }

        Shooter->Stats.ToHit = 1000.0f;
        Shooter->Stats.HitRandom = 0.0f;
        auto* AI = Cast<AEIUnitAI>(Shooter->GetController());
        if (!TestNotNull(TEXT("native shooter controller"), AI)) return false;
        const int32 ProcIndex = Case == ECase::BowToSword || bDuplicate ? 1 : Case == ECase::Unchanged ? 0 : INDEX_NONE;
        TArray<float> Before;
        for (const FString& Item : Shooter->Weapons) Before.Add(Charge(Item));
        for (int32 I = 0; I < 30 && IsValid(Shot) && !Shot->IsActorBeingDestroyed(); ++I) Shot->Tick(ei::play::LogicTick);

        TestEqual(TEXT("physical contact count"), AI->DirectContacts, bNoContact ? 0 : 1);
        TestEqual(TEXT("defended body still permits the bound enchantment"), AI->Hits, bDefended ? 0 : 1);
        TestEqual(TEXT("only the eligible launch instance procs once"), Shooter->WeaponSpellCasts, ProcIndex == INDEX_NONE ? 0 : 1);
        if (!TestEqual(TEXT("contact keeps the currently equipped items"), Shooter->Weapons.Num(), Before.Num())) return false;
        for (int32 I = 0; I < Before.Num(); ++I)
            TestEqual(TEXT("charge changes only on the launch copy"), Charge(Shooter->Weapons[I]), Before[I] - (I == ProcIndex ? Cost : 0.0f), 0.001f);
        Retire(Shooter);
        Retire(Target);
    }
    return !HasAnyErrors();
}
#endif
