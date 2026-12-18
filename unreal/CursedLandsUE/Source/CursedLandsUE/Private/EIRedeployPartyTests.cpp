#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "EIFigureComponent.h"
#include "EICoopSessionCharacter.h"
#include "EIFormats_coopguest.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-4816522: RedeployParty removed the party's actors, skipped a record whose actor could not be made
// and returned success with the survivors; the record was gone from the roster and from the next save.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRedeployKeepsFailedRecord, "CursedLands.Campaign.Party.RedeployKeepsFailedRecord",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRedeployKeepsFailedRecord::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with an open campaign"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated party world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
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
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map"), Mode->Map.Get())) return false;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

    FEIUnitSpawn Hero;
    Hero.Prototype = TEXT("Human Hero");
    Hero.Template = Data->UnitStats(Hero.Prototype).Figure;
    Hero.Texture = TEXT("default0");
    Hero.Location = FVector(1000.0, -1000.0, 0.0);
    AEIUnit* Zak = Mode->SpawnUnit(Hero, true);
    if (!TestNotNull(TEXT("the hero"), Zak)) return false;
    Mode->Party.Add(Zak);
    // A roster member whose figure the data lacks (a broken mod, a missing file).
    FEISavedUnit& Broken = Mode->PendingRecords.AddDefaulted_GetRef();
    Broken.bPresent = true;
    Broken.bRoster = true;
    Broken.Prototype = TEXT("Human Hero");
    Broken.MobName = TEXT("broken member");
    Broken.LookTemplate = TEXT("ei_missing_figure");
    Broken.LookTexture = TEXT("ei_missing_texture");

    TestFalse(TEXT("a redeployment that loses a member reports it"), Mode->RedeployParty());
    TestEqual(TEXT("the hero is deployed"), Mode->Party.Num(), 1);
    const bool bKept = Mode->PendingRecords.ContainsByPredicate([](const FEISavedUnit& P) { return P.MobName == TEXT("broken member"); });
    TestTrue(TEXT("the member's record stays in the roster"), bKept);
    TArray<FEISavedUnit> Records;
    Mode->WritePartyRecords(Records);
    TestEqual(TEXT("the next save keeps both records"), Records.Num(), 2);

    // Control: once the figure exists, the next redeployment brings the member back.
    for (FEISavedUnit& P : Mode->PendingRecords)
        if (P.MobName == TEXT("broken member"))
        {
            P.LookTemplate = Hero.Template;
            P.LookTexture = Hero.Texture;
        }
    TestTrue(TEXT("a whole redeployment succeeds"), Mode->RedeployParty());
    TestEqual(TEXT("both are deployed"), Mode->Party.Num(), 2);
    // PAR-add4717: the second member took the first one's spot; they stand 1.5 m apart.
    if (Mode->Party.Num() == 2)
    {
        const FVector A = Mode->Party[0]->GetActorLocation(), B = Mode->Party[1]->GetActorLocation();
        TestTrue(FString::Printf(TEXT("apart: %s and %s"), *A.ToString(), *B.ToString()), FVector::Dist2D(A, B) > 100.0);
    }
    TestTrue(TEXT("no record is left waiting"), Mode->PendingRecords.IsEmpty());

    // Port audit AUD-a0aceec: CopyItems from an AddUnitToParty record that never deployed copied its empty lists
    // (and set the override flags), so the destination lost its gear. It carries the prototype's gear and spells.
    const FString Prototype = TEXT("Human Hero");
    const FEIUnitStats St = Data->UnitStats(Prototype, true);
    TArray<FString> Weapons;
    if (!St.Weapon.IsEmpty()) Weapons.Add(St.Weapon);
    TArray<FString> Spells;
    for (const std::string& S : ei::play::heroSpells(*Data->Game().db, TCHAR_TO_UTF8(*Prototype))) Spells.Add(UTF8_TO_TCHAR(S.c_str()));
    AddInfo(FString::Printf(TEXT("%s: %d armours, %d weapons, %d spells"), *Prototype, St.Wears.Num(), Weapons.Num(), Spells.Num()));
    if (!TestTrue(TEXT("the prototype carries gear to copy"), St.Wears.Num() + Weapons.Num() + Spells.Num() > 0)) return false;
    auto Pending = [&](const TCHAR* Name) -> FEISavedUnit&
    {
        FEISavedUnit& P = Mode->PendingRecords.AddDefaulted_GetRef();
        P.bPresent = false;
        P.bRoster = P.bPending = true;
        P.Prototype = Prototype;
        P.MobName = Name;
        return P;
    };
    Pending(TEXT("copysource"));
    FEISavedUnit& Target = Pending(TEXT("copytarget"));
    Target.Armors = {TEXT("ei_old_armour")};
    if (!TestTrue(TEXT("CopyItems from a member that never deployed"), Mode->CopyPartyItems(TEXT("copysource"), TEXT("copytarget")))) return false;
    const FEISavedUnit* Copied = Mode->PendingRecords.FindByPredicate([](const FEISavedUnit& P) { return P.MobName == TEXT("copytarget"); });
    if (!TestNotNull(TEXT("the target record"), Copied)) return false;
    TestTrue(TEXT("the prototype's armour"), Copied->Armors == St.Wears);
    TestTrue(TEXT("the prototype's weapon"), Copied->Weapons == Weapons);
    TestTrue(TEXT("the prototype's spells"), Copied->Spells == Spells);
    TestTrue(TEXT("one wear value per item"), Copied->ArmorWear.Num() == Copied->Armors.Num() && Copied->WeaponWear.Num() == Copied->Weapons.Num());
    Mode->PendingRecords.RemoveAll([](const FEISavedUnit& P) { return P.MobName.StartsWith(TEXT("copy")); });

    // Port audit AUD-b0259f7: CopyStats into a parked (previously deployed) hero gave its record the attributes,
    // perks and experience but kept its saved maxima, which its next deployment restored. A live copy recomputes them.
    AEIUnit* Parked = Mode->SpawnUnit(Hero, true);
    if (!TestNotNull(TEXT("the hero to park"), Parked)) return false;
    Parked->bRosterUnit = true;
    Parked->MobName = TEXT("parkedhero");
    Mode->Party.Add(Parked);
    TArray<FEISavedUnit> Written;
    Mode->WritePartyRecords(Written);
    const FEISavedUnit* ParkedRecord = Written.FindByPredicate([](const FEISavedUnit& P) { return P.MobName == TEXT("parkedhero"); });
    if (!TestNotNull(TEXT("the parked hero's record"), ParkedRecord)) return false;
    const float OldMaxHP = ParkedRecord->MaxHP, OldMaxMana = ParkedRecord->MaxMana;
    Mode->PendingRecords.Add(*ParkedRecord);
    Mode->Party.Remove(Parked);
    Parked->Destroy();
    // A highly trained source.
    AEIUnit* Source = Mode->Party[0];
    Source->TotalExperience = Source->Stats.TotalExperience = 400000.0f;
    Source->GrantStr += 30;
    Source->GrantDex += 30;
    Source->RefreshEquipment();
    Source->RefreshExperiencePools();
    const float WantHP = Source->Stats.MaxHP, WantMana = Source->Stats.MaxMana;
    AddInfo(FString::Printf(TEXT("parked maxima %.1f / %.1f, source %.1f / %.1f"), OldMaxHP, OldMaxMana, WantHP, WantMana));
    if (!TestTrue(TEXT("the source's maxima differ from the parked hero's"), FMath::Abs(WantHP - OldMaxHP) > 1.0f && FMath::Abs(WantMana - OldMaxMana) > 1.0f)) return false;
    if (!TestTrue(TEXT("CopyStats into the parked hero"), Mode->CopyPartyStats(TEXT("Hero"), TEXT("parkedhero")))) return false;
    TestTrue(TEXT("the deployment that follows"), Mode->RedeployParty());
    AEIUnit* Back = nullptr;
    for (AEIUnit* U : Mode->Party)
        if (U && U->MobName == TEXT("parkedhero")) Back = U;
    if (!TestNotNull(TEXT("the parked hero deployed"), Back)) return false;
    TestTrue(TEXT("its health maximum follows the copied stats"), FMath::IsNearlyEqual(Back->Stats.MaxHP, WantHP, 0.5f));
    TestTrue(TEXT("its mana maximum follows the copied stats"), FMath::IsNearlyEqual(Back->Stats.MaxMana, WantMana, 0.5f));
    AddInfo(FString::Printf(TEXT("deployed maxima %.1f / %.1f, pools %.1f / %.1f"), Back->Stats.MaxHP, Back->Stats.MaxMana, Back->HP, Back->Mana));
    TestTrue(TEXT("its pools stay within the maxima"), Back->HP <= Back->Stats.MaxHP + 0.01f && Back->Mana <= Back->Stats.MaxMana + 0.01f);
    // Saved and loaded again: the recomputation is not repeated or lost.
    TArray<FEISavedUnit> Again;
    Mode->WritePartyRecords(Again);
    const FEISavedUnit* Resaved = Again.FindByPredicate([](const FEISavedUnit& P) { return P.MobName == TEXT("parkedhero"); });
    if (!TestNotNull(TEXT("its next record"), Resaved)) return false;
    TestTrue(TEXT("its next record keeps the new maximum"), FMath::IsNearlyEqual(Resaved->MaxHP, WantHP, 0.5f));
    TestFalse(TEXT("no recomputation left pending"), Resaved->bImportPools);
    return !HasAnyErrors();
}

// CL-507: a co-op guest's role (CoopGuestRoles.seed_role with copy_stats) took its hero's training through
// CopyRecordStats, a copy of CopyPartyStats' record branch that set no pool recomputation (AUD-b0259f7) and no shown
// name: the role deployed with the maxima of its fresh seed. Every waiting record's copy is now the one IntoRecord.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRoleCopyRecomputesPools, "CursedLands.Campaign.Party.RoleCopyRecomputesPools",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRoleCopyRecomputesPools::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with an open campaign"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated party world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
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
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map"), Mode->Map.Get())) return false;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");
    // The guest's own hero, highly trained (its Normal record: Snapshot, as the role switch takes it).
    FEIUnitSpawn Spawn;
    Spawn.Prototype = TEXT("Human Hero");
    Spawn.Template = Data->UnitStats(Spawn.Prototype).Figure;
    Spawn.Texture = TEXT("default0");
    Spawn.Location = FVector(1000.0, -1000.0, 0.0);
    AEIUnit* Hero = Mode->SpawnUnit(Spawn, true);
    if (!TestNotNull(TEXT("the guest's hero"), Hero)) return false;
    Hero->DisplayName = TEXT("Tester");
    Hero->TotalExperience = Hero->Stats.TotalExperience = 400000.0f;
    Hero->GrantStr += 30;
    Hero->GrantDex += 30;
    Hero->RefreshEquipment();
    Hero->RefreshExperiencePools();
    FEISavedUnit Normal;
    EICoopSessionCharacter::Snapshot(*Hero, Normal);
    // seed_role("HeroAlone"): a fresh stock role that copies the stats.
    const ei::coopguest::Role Role = ei::coopguest::seedRole("HeroAlone");
    if (!TestTrue(TEXT("HeroAlone copies the stats"), Role.copyStats)) return false;
    FEISavedUnit Next;
    FString Error;
    if (!TestTrue(TEXT("the role's seed"), EICoopSessionCharacter::BuildNew(*Data, UTF8_TO_TCHAR(Role.prototype.c_str()), TEXT("Tester"), Next, Error, true, true))) return false;
    const float SeedMaxHP = Next.MaxHP;
    Mode->CopyRecordStats(Normal, Next);
    TestTrue(TEXT("the copied record leaves its maxima to the deployment (before: kept the seed's)"), Next.bImportPools);
    TestEqual(TEXT("the shown name follows the stats"), Next.DisplayName, Normal.DisplayName);
    // The deployment as DeployRecord makes it (this world has no ground to place on): the role's body, the record.
    FEIUnitSpawn RoleSpawn;
    RoleSpawn.Prototype = Next.Prototype;
    RoleSpawn.Template = Data->UnitStats(RoleSpawn.Prototype).Figure;
    RoleSpawn.Texture = TEXT("default0");
    RoleSpawn.Location = FVector(1500.0, -1000.0, 0.0);
    AEIUnit* Body = Mode->SpawnUnit(RoleSpawn, true);
    if (!TestNotNull(TEXT("the role's body"), Body)) return false;
    Mode->ApplyRecord(Body, Next);
    const float MaxHP = Body->Stats.MaxHP, MaxMana = Body->Stats.MaxMana;
    Body->RefreshEquipment();
    Body->RefreshExperiencePools();
    AddInfo(FString::Printf(TEXT("seed %.1f, deployed %.1f / %.1f, from the stats %.1f / %.1f"), SeedMaxHP, MaxHP, MaxMana, Body->Stats.MaxHP, Body->Stats.MaxMana));
    TestTrue(TEXT("the copied stats change the maximum"), FMath::Abs(Body->Stats.MaxHP - SeedMaxHP) > 1.0f);
    TestTrue(TEXT("the deployed health maximum follows the copied stats"), FMath::IsNearlyEqual(MaxHP, Body->Stats.MaxHP, 0.5f));
    TestTrue(TEXT("the deployed mana maximum follows the copied stats"), FMath::IsNearlyEqual(MaxMana, Body->Stats.MaxMana, 0.5f));
    return !HasAnyErrors();
}

// CL-50, 19 November 2026: Suslanger brings Zak back as a party roster record ("Hero", the Hadagan disguise and its
// return). RedeployParty and the roster deployment gave only the default hero the authored face, so the record's
// trained Agility build (0, .55, .90) chose the thin infaunhumath2face on both co-op seats. unit.gd figure_info
// keeps the prototype face for every party record but a hire, also when training rebuilds the figure in play.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRosterHeroKeepsAuthoredFace, "CursedLands.Campaign.Party.RosterHeroKeepsAuthoredFace",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRosterHeroKeepsAuthoredFace::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->CampaignId() == TEXT("cursed_lands"))
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with the base campaign"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated party world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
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
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map"), Mode->Map.Get())) return false;
    Mode->CurrentZone = TEXT("gz15h");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone15");

    const FString Prototype = TEXT("Human Hero");
    const FEIUnitStats St = Data->UnitStats(Prototype, true);
    const FVector Agility(0.0, 0.55, 0.90);  // the trained build in save6's parked roster
    const FString Normal = TEXT("infaunhumame2face"), Thin = TEXT("infaunhumath2face");
    FEIUnitSpawn Lead;
    Lead.Prototype = Prototype;
    Lead.Template = St.Figure;
    Lead.Texture = TEXT("default0");
    Lead.Location = FVector(1000.0, -1000.0, 0.0);
    AEIUnit* Leader = Mode->SpawnUnit(Lead, true);
    if (!TestNotNull(TEXT("the party leader"), Leader)) return false;
    Mode->Party.Add(Leader);
    FEISavedUnit& Record = Mode->PendingRecords.AddDefaulted_GetRef();
    Record.bPresent = true;
    Record.bRoster = true;
    Record.Prototype = Prototype;
    Record.MobName = TEXT("Hero");
    Record.LookTemplate = St.Figure;
    Record.LookTexture = TEXT("default0");
    Record.LookComplexion = Agility;
    Record.Build = Agility;
    if (!TestTrue(TEXT("the party redeploys with the roster hero"), Mode->RedeployParty())) return false;
    AEIUnit* Zak = nullptr;
    for (AEIUnit* U : Mode->Party)
        if (U && U->MobName == TEXT("Hero")) Zak = U;
    if (!TestNotNull(TEXT("the roster hero deployed"), Zak)) return false;
    AddInfo(FString::Printf(TEXT("roster hero face %s, body %s"), *Zak->Figure->PortraitFigure, *Zak->SpawnRecord.Complexion.ToString()));
    TestTrue(TEXT("the roster hero keeps its trained body"), Zak->SpawnRecord.Complexion.Equals(Agility, 0.001));
    TestEqual(TEXT("the redeployed roster hero shows the authored normal face"), Zak->Figure->PortraitFigure, Normal);
    TestTrue(TEXT("its face uses the prototype's morph values"), Zak->Figure->PortraitComplexion.Equals(St.Complexion, 0.001));

    // A party member joined in play has no spawn override; Agility training rebuilds its figure.
    Zak->Figure->FaceComplexionOverride.Reset();
    Zak->SpawnRecord.Complexion = Agility;
    Zak->RebuildFigure(true);
    TestEqual(TEXT("training in play keeps the party member's authored face"), Zak->Figure->PortraitFigure, Normal);
    // Control: a hire keeps the face its trained build selects, as in Godot.
    Zak->Figure->FaceComplexionOverride.Reset();
    Zak->MercNumber = 1;
    Zak->RebuildFigure(true);
    TestEqual(TEXT("a hire's training still selects its own face"), Zak->Figure->PortraitFigure, Thin);
    return !HasAnyErrors();
}
// Port audit AUD-f22774c: a Follow was saved as the leader's live party index, but the waiting roster records are
// written before the mercenaries; after the restore deploys them, the index named another member (the follower itself
// or the newcomer). The record now names the leader's saved row, which the restore maps to the live unit.
#include "EIUnitAI.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFollowKeepsLeaderRow, "CursedLands.Campaign.Party.FollowKeepsLeaderRow",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFollowKeepsLeaderRow::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with an open campaign"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated party world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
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
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map"), Mode->Map.Get())) return false;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

    FEIUnitSpawn Hero;
    Hero.Prototype = TEXT("Human Hero");
    Hero.Template = Data->UnitStats(Hero.Prototype).Figure;
    Hero.Texture = TEXT("default0");
    Hero.Location = FVector(1000.0, -1000.0, 0.0);
    AEIUnit* Zak = Mode->SpawnUnit(Hero, true);
    Hero.Location.X += 300.0;
    AEIUnit* First = Mode->SpawnUnit(Hero, true);
    Hero.Location.X += 300.0;
    AEIUnit* Second = Mode->SpawnUnit(Hero, true);
    if (!TestTrue(TEXT("the party"), Zak && First && Second)) return false;
    First->MercNumber = 0;
    Second->MercNumber = 1;
    Mode->Party = {Zak, First, Second};
    AEIUnitAI* AI = Cast<AEIUnitAI>(Second->GetController());
    if (!TestNotNull(TEXT("the second mercenary's AI"), AI)) return false;
    AI->OrderFollow(First);
    if (!TestTrue(TEXT("the second mercenary follows the first"), AI->PartyLeaderUnit() == First)) return false;
    // A roster member waiting to deploy: its record goes before the mercenaries.
    FEISavedUnit& Waiting = Mode->PendingRecords.AddDefaulted_GetRef();
    Waiting.bPresent = true;
    Waiting.bRoster = true;
    Waiting.Prototype = TEXT("Human Hero");
    Waiting.MobName = TEXT("waiting member");

    TArray<FEISavedUnit> Records;
    Mode->WritePartyRecords(Records);
    if (!TestEqual(TEXT("hero, waiting member, two mercenaries"), Records.Num(), 4)) return false;
    TestEqual(TEXT("the waiting member's row precedes the mercenaries"), Records[1].MobName, FString(TEXT("waiting member")));
    TestEqual(TEXT("the follower's record names its leader's saved row"), Records[3].FollowRow, 2);
    TestEqual(TEXT("the hero follows nobody"), Records[0].FollowRow, -1);

    // The restored live party in another order: the hero, the follower, the leader (live 0..2 from rows 0, 3, 2).
    Mode->Party = {Zak, Second, First};
    const TArray<int32> SavedOf = {0, 3, 2};
    TestTrue(TEXT("the restore maps the saved row to the leader"), Mode->SavedFollowLeader(Records[3], SavedOf) == First);
    // The old live index (1) would now name the follower itself.
    TestTrue(TEXT("the live index alone names the wrong member"), Mode->Party[Records[3].FollowParty] != First);
    // An older record without a row keeps its live index; a leader's row that was not deployed gives no leader.
    FEISavedUnit Old = Records[3];
    Old.FollowRow = -1;
    Old.FollowParty = 2;
    TestTrue(TEXT("an older record falls back to its index"), Mode->SavedFollowLeader(Old, SavedOf) == First);
    FEISavedUnit Gone = Records[3];
    Gone.FollowRow = 1;
    TestNull(TEXT("an undeployed leader's row gives no Follow"), Mode->SavedFollowLeader(Gone, SavedOf));
    return !HasAnyErrors();
}
// PAR-8ed5a32: an NPC's saved attack (and blow, cast bar and noticed list) named a party member by its live index, but
// the waiting roster records are written before the mercenaries, so after the restore deployed them the index named
// another member. The reference is now the member's saved row, which the restore maps to the live unit (as Follow).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAttackKeepsPartyRow, "CursedLands.Campaign.Party.AttackKeepsPartyRow",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAttackKeepsPartyRow::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with an open campaign"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated party world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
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
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map"), Mode->Map.Get())) return false;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

    FEIUnitSpawn Hero;
    Hero.Prototype = TEXT("Human Hero");
    Hero.Template = Data->UnitStats(Hero.Prototype).Figure;
    Hero.Texture = TEXT("default0");
    Hero.Location = FVector(1000.0, -1000.0, 0.0);
    AEIUnit* Zak = Mode->SpawnUnit(Hero, true);
    Hero.Location.X += 300.0;
    AEIUnit* First = Mode->SpawnUnit(Hero, true);
    Hero.Location.X += 300.0;
    AEIUnit* Second = Mode->SpawnUnit(Hero, true);
    FEIUnitSpawn Foe = Hero;
    Foe.Side = 1;
    Foe.Location.X += 200.0;
    AEIUnit* Npc = Mode->SpawnUnit(Foe, false);
    AEIUnitAI* AI = Npc ? Cast<AEIUnitAI>(Npc->GetController()) : nullptr;
    if (!TestTrue(TEXT("the party and an NPC"), Zak && First && Second && AI)) return false;
    First->MercNumber = 0;
    Second->MercNumber = 1;
    Mode->Party = {Zak, First, Second};
    // A roster member waiting to deploy: its record goes before the mercenaries.
    FEISavedUnit& Waiting = Mode->PendingRecords.AddDefaulted_GetRef();
    Waiting.bPresent = true;
    Waiting.bRoster = true;
    Waiting.Prototype = TEXT("Human Hero");
    Waiting.MobName = TEXT("waiting member");
    TArray<FEISavedUnit> Records;
    Mode->WritePartyRecords(Records);
    if (!TestEqual(TEXT("hero, waiting member, two mercenaries"), Records.Num(), 4)) return false;
    TestEqual(TEXT("the second mercenary's saved row"), Mode->PartySaveRow(Second), 3);

    AI->OrderAttack(Second);
    if (!TestEqual(TEXT("the NPC attacks the second mercenary"), FString(AI->OrderKind()), FString(TEXT("attack")))) return false;
    FEISavedUnit Saved;
    AI->SaveActionState(Saved);
    TestEqual(TEXT("its attack names the mercenary's saved row (before: the live index 2)"), Saved.AttackParty, 3);

    // The restored live party in another order: the hero, the second mercenary, the first (rows 0, 3, 2).
    Mode->Party = {Zak, Second, First};
    const TArray<int32> SavedOf = {0, 3, 2};
    TestTrue(TEXT("the restore maps the row back to the second mercenary"), Mode->PartyUnitOfRow(Saved.AttackParty, SavedOf) == Second);
    TestNull(TEXT("the waiting member's row, not deployed, names nobody"), Mode->PartyUnitOfRow(1, SavedOf));
    return !HasAnyErrors();
}
// Port audits AUD-2cdfc4c and AUD-d2a38ae: a travel arrival carried the party's notices of the zone left (spawn indices
// that named other units of the destination's map), and a revisit kept its residents' attack and committed blow by
// party index, which named the arriving roster's member at the former target's slot.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITravelDropsStaleReferences, "CursedLands.Campaign.Travel.DropsStaleReferences",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITravelDropsStaleReferences::RunTest(const FString& Parameters)
{
    FEISavedUnit Hero;
    Hero.FollowSpawn = 7;
    Hero.NoticedParty = {1, -1, 2};
    Hero.ScriptNpc.bCalm = true;
    Hero.ScriptNpc.Model = 2;
    Hero.ScriptNpc.PatrolRoute.AddDefaulted();
    Hero.ScriptNpc.bMotivations = true;
    Hero.PatrolPoint = 0;
    Hero.NoticedSpawn = {-1, 42, -1};
    AEIPlayGameMode::ArrivalPartyRecord(Hero);
    TestEqual(TEXT("the zone left's Follow goes"), Hero.FollowSpawn, -1);
    TestTrue(TEXT("a Lua unit mode belongs to the zone left"),
        !Hero.ScriptNpc.bCalm && !Hero.ScriptNpc.bMotivations &&
        Hero.ScriptNpc.PatrolRoute.IsEmpty() && Hero.PatrolPoint == -1);
    TestEqual(TEXT("the notice of the zone left's unit 42 goes"), Hero.NoticedSpawn.Num(), 2);
    TestFalse(TEXT("no spawn index is left"), Hero.NoticedSpawn.ContainsByPredicate([](int32 S) { return S >= 0; }));
    TestTrue(TEXT("the party members it knows stay"), Hero.NoticedParty == TArray<int32>({1, 2}));

    FEISavedUnit Resident;
    Resident.AttackParty = 1;
    Resident.PhaseBlowIn = 0.25f;
    Resident.PhaseBlowParty = 1;
    Resident.PhaseBlowPet = FGuid::NewGuid();
    Resident.AttackPet = FGuid::NewGuid();
    Resident.NoticedParty = {0, -1};
    Resident.NoticedSpawn = {-1, 3};
    AEIPlayGameMode::RevisitResidentRecord(Resident);
    TestEqual(TEXT("the old attack on a party slot goes"), Resident.AttackParty, -1);
    TestFalse(TEXT("the pet attack goes"), Resident.AttackPet.IsValid());
    TestTrue(TEXT("the committed blow goes"), Resident.PhaseBlowIn < 0.0f && Resident.PhaseBlowParty < 0 && !Resident.PhaseBlowPet.IsValid());
    TestTrue(TEXT("the resident's notice of another resident stays"), Resident.NoticedSpawn == TArray<int32>({3}) && Resident.NoticedParty == TArray<int32>({-1}));

    // Both run in the arrival: the revisit's residents only. The arrival is StartPlay's (CL-233 split it out).
    FString Source;
    FFileHelper::LoadFileToString(Source, *FPaths::Combine(FPaths::ProjectDir(), TEXT("Source/CursedLandsUE/Private/EIPlayGameModeStartPlay.cpp")));
    if (!Source.IsEmpty())
    {
        TestTrue(TEXT("the arrival forgets the zone left"), Source.Contains(TEXT("ArrivalPartyRecord(P);")));
        TestTrue(TEXT("a revisit drops its residents' fight"), Source.Contains(TEXT("if (bRevisit) RevisitResidentRecord(Resident);")));
    }
    return !HasAnyErrors();
}
// CL-36 step 5 (Q-44): a member coming back from its record had two rules. The host's RedeployParty restored the
// record as it was (wounds, effects, a dead hire as a corpse) and a co-op guest's hero returning from its role came
// back fresh (full pools, alive). The original stores a redeployed party through 0x590a40 -> 0x58fd90 -> 0x523c80:
// whole at full health, no effects, mana kept, a fallen hire's record dropped. Both seats now call
// AEIPlayGameMode::ReturningPartyRecord; the guest's body then goes through EICoopSessionCharacter::RestoreBody, as
// UEICoopSessionSubsystem::ReplaceGuestHero does.
// Q-44 (owner: "It should work like godot. Original has no coop"): in a co-op or LMP game both seats take Godot's rule
// instead (Session.redeploy_party -> CampaignState.apply_hero): a whole body keeping the recorded health, mana kept,
// effects gone, a fallen hero back alive at full health and mana. A single-player game keeps the original's rule.
#include "EICoopSessionCharacter.h"
#include "EICoopSessionIdentity.h"
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIReturningPartyBothSeats, "CursedLands.Campaign.Party.ReturningMemberBothSeats",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIReturningPartyBothSeats::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with an open campaign"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated party world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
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
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map"), Mode->Map.Get())) return false;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

    FEIUnitSpawn Spec;
    Spec.Prototype = TEXT("Human Hero");
    Spec.Template = Data->UnitStats(Spec.Prototype).Figure;
    Spec.Texture = TEXT("default0");
    Spec.Location = FVector(1000.0, -1000.0, 0.0);
    // One wounded, buffed hero with spent mana; the same state for both seats.
    const auto Hurt = [](AEIUnit& U)
    {
        U.Mana = U.Stats.MaxMana * 0.25f;
        ei::play::bodyDamage(U.Body, U.HP * 0.4f);
        U.HP = ei::play::bodyHp(U.Body);
        U.Buffs["ei_test_haste"].ticks = 400;
    };
    AEIUnit* Zak = Mode->SpawnUnit(Spec, true);
    if (!TestNotNull(TEXT("the hero"), Zak)) return false;
    Hurt(*Zak);
    const float WantMana = Zak->Mana, WantHP = Zak->HP, MaxHP = Zak->Stats.MaxHP;
    if (!TestTrue(TEXT("the fixture is wounded, spent and buffed"), Zak->HP < MaxHP - 1.0f && !Zak->Buffs.empty())) return false;
    FEISavedUnit Parked;
    EICoopSessionCharacter::Snapshot(*Zak, Parked);
    Mode->Party.Add(Zak);
    Spec.Location = FVector(1300.0, -1000.0, 0.0);
    AEIUnit* Hire = Mode->SpawnUnit(Spec, true);
    if (!TestNotNull(TEXT("a hire"), Hire)) return false;
    Hire->MercNumber = 1;
    Hire->MobName = TEXT("fallenhire");
    Hire->Kill();
    Mode->Party.Add(Hire);

    // Host seat: the script's RedeployParty.
    if (!TestTrue(TEXT("the host's redeployment"), Mode->RedeployParty())) return false;
    AEIUnit* Back = nullptr;
    bool bHireBack = false;
    for (AEIUnit* U : Mode->Party)
    {
        if (U && U->MercNumber < 0) Back = U;
        bHireBack |= U && U->MobName == TEXT("fallenhire");
    }
    if (!TestNotNull(TEXT("the hero comes back"), Back)) return false;
    TestFalse(TEXT("host: a fallen hire's record is dropped"), bHireBack);
    TestTrue(TEXT("host: the hero comes back at full health"), FMath::IsNearlyEqual(Back->HP, Back->Stats.MaxHP, 0.5f));
    TestTrue(TEXT("host: its mana is kept"), FMath::IsNearlyEqual(Back->Mana, WantMana, 0.5f));
    TestTrue(TEXT("host: no spell effect comes back"), Back->Buffs.empty());
    TestTrue(TEXT("host: alive"), Back->IsAlive());

    // The host seat of a co-op game: Godot's rule (Q-44).
    const bool bWasMenuSession = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWasMenuSession); };
    const auto PartyHero = [&]() -> AEIUnit*
    {
        for (AEIUnit* U : Mode->Party)
            if (U && U->MercNumber < 0) return U;
        return nullptr;
    };
    Hurt(*Back);
    const float CoopHP = Back->HP, CoopMana = Back->Mana;
    if (!TestTrue(TEXT("the co-op fixture is wounded again"), CoopHP < Back->Stats.MaxHP - 1.0f)) return false;
    if (!TestTrue(TEXT("the co-op host's redeployment"), Mode->RedeployParty())) return false;
    Back = PartyHero();
    if (!TestNotNull(TEXT("co-op host: the hero comes back"), Back)) return false;
    TestTrue(TEXT("co-op host: its health is kept (Godot), not healed"), FMath::IsNearlyEqual(Back->HP, CoopHP, 0.5f));
    TestTrue(TEXT("co-op host: its mana is kept"), FMath::IsNearlyEqual(Back->Mana, CoopMana, 0.5f));
    TestTrue(TEXT("co-op host: no spell effect comes back"), Back->Buffs.empty());
    TestEqual(TEXT("co-op host: a whole body, no severed limb"), ei::play::severedMask(Back->Body), 0);
    Back->Kill();
    if (!TestTrue(TEXT("the co-op host's redeployment of a fallen hero"), Mode->RedeployParty())) return false;
    Back = PartyHero();
    if (!TestNotNull(TEXT("co-op host: the fallen hero comes back"), Back)) return false;
    TestTrue(TEXT("co-op host: a fallen hero comes back alive"), Back->IsAlive());
    TestTrue(TEXT("co-op host: at full health and mana"), FMath::IsNearlyEqual(Back->HP, Back->Stats.MaxHP, 0.5f)
        && FMath::IsNearlyEqual(Back->Mana, Back->Stats.MaxMana, 0.5f));

    // A guest's hero is placed beside the host's leader on the walk grid (DeployRecord), so the guest seat needs the
    // flat Grid fixture the co-op checkpoint test builds (EICoopTravelTests.cpp).
    auto* Grid = UEIGridNav::Get(World);
    ei::Bytes Header(38, 0);
    const auto Write = [&](int32 At, uint32 Value)
    {
        for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (I * 8));
    };
    Write(0, ei::Terrain::MP_MAGIC);
    Write(8, 2);
    Write(12, 2);
    Write(16, 2);
    Write(20, 256);
    Write(28, 64);
    auto Flat = ei::arena::courtyardHeader(MoveTemp(Header), false);
    if (!TestTrue(TEXT("the guest seat has a real Grid and figure world"), Grid && Mode->Map && Flat)) return false;
    Flat->heights.assign(Flat->heights.size(), 0.0f);
    Flat->heightSamples.assign(Flat->heightSamples.size(), 0);
    Mode->Map->InitializeQueryFixture(MoveTemp(Flat), {}, {});
    Back->SetActorLocation(FVector(1000.0, -1000.0, 90.0), false, nullptr, ETeleportType::TeleportPhysics);
    Grid->FinishBuild();
    Grid->SyncPlacedUnit(Back);

    // Guest seat: UEICoopSessionSubsystem::ReplaceGuestHero's steps on the same parked hero.
    const auto GuestReturn = [&](const FEISavedUnit& Hero, FEISavedUnit& Record) -> AEIUnit*
    {
        FEISavedUnit Returning = Hero;
        AEIPlayGameMode::ReturningPartyRecord(Returning, true);
        FString Error;
        AEIUnit* Unit = EICoopSessionCharacter::DeployRecord(*Mode, 1, Returning, Record, Error);
        if (Unit) EICoopSessionCharacter::RestoreBody(*Unit, Returning, Record);
        else AddError(TEXT("guest deploy refused: ") + Error);
        return Unit;
    };
    FEISavedUnit Record;
    AEIUnit* Guest = GuestReturn(Parked, Record);
    if (!TestNotNull(TEXT("the guest's hero comes back"), Guest)) return false;
    TestTrue(TEXT("guest: its health is kept, as the co-op host's (it used to come back healed)"), FMath::IsNearlyEqual(Guest->HP, WantHP, 0.5f));
    TestTrue(TEXT("guest: its mana is kept, as the host's"), FMath::IsNearlyEqual(Guest->Mana, WantMana, 0.5f));
    TestTrue(TEXT("guest: no spell effect comes back"), Guest->Buffs.empty());
    TestTrue(TEXT("guest: the published record matches the body"), FMath::IsNearlyEqual(Record.HP, Guest->HP, 0.5f)
        && FMath::IsNearlyEqual(Record.Mana, Guest->Mana, 0.5f) && !Record.bDead);
    Guest->Kill();
    FEISavedUnit Fallen, FallenRecord;
    EICoopSessionCharacter::Snapshot(*Guest, Fallen);
    Guest->Destroy();
    AEIUnit* StillFallen = GuestReturn(Fallen, FallenRecord);
    if (!TestNotNull(TEXT("a fallen guest hero's record deploys"), StillFallen)) return false;
    TestTrue(TEXT("guest: a hero that fell comes back alive, as the co-op host's"), StillFallen->IsAlive());
    TestTrue(TEXT("guest: at full health and mana"), FMath::IsNearlyEqual(StillFallen->HP, StillFallen->Stats.MaxHP, 0.5f)
        && FMath::IsNearlyEqual(StillFallen->Mana, StillFallen->Stats.MaxMana, 0.5f));
    TestFalse(TEXT("guest: its record says so"), FallenRecord.bDead);
    StillFallen->Destroy();

    // CL-556: a host save's record of this zone stands where the save had it (CampaignState.restore_party_positions),
    // facing as saved; before, every load put the guest's hero beside the host's. Without the save's spot, or where the
    // ground does not take the body, it stands beside the host's hero as before.
    {
        FEISavedUnit Saved = Parked;
        AEIPlayGameMode::ReturningPartyRecord(Saved, true);
        Saved.Location = FVector(1500.0, -1500.0, 90.0);
        Saved.Yaw = 135.0f;
        FEISavedUnit SavedRecord;
        FString SpotError;
        AEIUnit* AtSave = EICoopSessionCharacter::DeployRecord(*Mode, 1, Saved, SavedRecord, SpotError, nullptr, &Saved);
        if (TestNotNull(TEXT("the saved guest hero deploys"), AtSave))
        {
            const float Off = FVector::Dist2D(AtSave->GetActorLocation(), Saved.Location);
            TestTrue(FString::Printf(TEXT("it stands where the save had it (%.0f cm off; the host's hero is %.0f cm away)"), Off,
                FVector::Dist2D(Saved.Location, Back->GetActorLocation())), Off < 60.0f);
            TestTrue(TEXT("facing as saved"), FMath::Abs(FRotator::NormalizeAxis(AtSave->GetActorRotation().Yaw - 135.0f)) < 1.0f);
            AtSave->Destroy();
        }
        AEIUnit* Beside = EICoopSessionCharacter::DeployRecord(*Mode, 1, Saved, SavedRecord, SpotError);
        if (TestNotNull(TEXT("without the save's spot it deploys"), Beside))
        {
            TestTrue(TEXT("without the save's spot: beside the host's hero"), FVector::Dist2D(Beside->GetActorLocation(), Back->GetActorLocation()) < 300.0f);
            Beside->Destroy();
        }
        Saved.Location = FVector(1.0e6, -1.0e6, 90.0);
        AEIUnit* Fallback = EICoopSessionCharacter::DeployRecord(*Mode, 1, Saved, SavedRecord, SpotError, nullptr, &Saved);
        if (TestNotNull(TEXT("a save spot off the ground still deploys"), Fallback))
        {
            TestTrue(TEXT("off the ground: beside the host's hero"), FVector::Dist2D(Fallback->GetActorLocation(), Back->GetActorLocation()) < 300.0f);
            Fallback->Destroy();
        }
    }
    return !HasAnyErrors();
}
// Accuracy audit ACC-4e79f64: StoreRecord restores the body slots of a member that leaves a zone alive and keeps
// no effects (rebuild world/world_quests.cpp:275-302); the party used to arrive wounded, severed and still buffed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITravelArrivesWhole, "CursedLands.Campaign.Travel.ArrivesWhole",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITravelArrivesWhole::RunTest(const FString& Parameters)
{
    FEISavedUnit Hero;
    Hero.HP = 12.0f;
    Hero.Mana = 7.0f;
    Hero.PartFractions = {0.5f, 0.25f, 0.0f, 1.0f, 0.75f, 1.0f};
    Hero.PartStates = {3, 3, 1, 3, 2, 0};
    Hero.Effects.AddDefaulted();
    AEIPlayGameMode::ArrivalPartyRecord(Hero);
    TestTrue(TEXT("every present part arrives whole"), Hero.PartFractions == TArray<float>({1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}));
    TestTrue(TEXT("a severed part grows back; an absent one stays absent"), Hero.PartStates == TArray<int32>({3, 3, 3, 3, 3, 0}));
    TestEqual(TEXT("no spell effect crosses"), Hero.Effects.Num(), 0);
    TestEqual(TEXT("mana is kept"), Hero.Mana, 7.0f);

    FEISavedUnit Dead;
    Dead.bDead = true;
    Dead.PartFractions = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    Dead.PartStates = {1, 1, 1, 1, 1, 1};
    AEIPlayGameMode::ArrivalPartyRecord(Dead);
    TestTrue(TEXT("a dead member's record is not healed"), Dead.PartStates == TArray<int32>({1, 1, 1, 1, 1, 1}));
    return !HasAnyErrors();
}
// Port audit AUD-8a3af50: recasting a lasting protection (or Speed, Regeneration) replaced the gameplay record but
// spawned another emitter beside the old one; particle_system.gd magic_fx deletes the previous emitter of that code.
#include "EIParticles.h"
#include "EISpells.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMagicFxRecastTest, "CursedLands.Campaign.Spells.MagicFxRecastReplaces",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMagicFxRecastTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with an open campaign"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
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
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    AEIParticles* Fx = AEIParticles::Find(World);
    if (!Fx) Fx = World->SpawnActor<AEIParticles>();
    UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
    if (!TestTrue(TEXT("map, particles and spells"), Mode->Map && Fx && Spells)) return false;
    FEIUnitSpawn Hero;
    Hero.Prototype = TEXT("Human Hero");
    Hero.Template = Data->UnitStats(Hero.Prototype).Figure;
    Hero.Texture = TEXT("default0");
    Hero.Location = FVector(1000.0, -1000.0, 0.0);
    AEIUnit* Zak = Mode->SpawnUnit(Hero, true);
    if (!TestNotNull(TEXT("the hero"), Zak)) return false;

    Spells->MagicFx(Zak, TEXT("prot_fire"), 30.0f, 1.0f);
    const int32 First = Fx->LastEffectId();
    if (!TestTrue(TEXT("the protection's emitter runs"), First != 0 && Fx->HasEffect(First))) return false;
    Spells->MagicFx(Zak, TEXT("prot_fire"), 30.0f, 2.0f);
    const int32 Second = Fx->LastEffectId();
    TestTrue(TEXT("the recast has its own emitter"), Second != First && Fx->HasEffect(Second));
    TestFalse(TEXT("the previous emitter is gone"), Fx->HasEffect(First));
    // Another code on the same unit keeps its emitter.
    Spells->MagicFx(Zak, TEXT("speed"), 30.0f, 1.0f);
    const int32 Speed = Fx->LastEffectId();
    Spells->MagicFx(Zak, TEXT("prot_fire"), 30.0f, 1.0f);
    TestTrue(TEXT("speed keeps running beside the protection"), Fx->HasEffect(Speed));
    TestFalse(TEXT("the second protection emitter is replaced too"), Fx->HasEffect(Second));
    return !HasAnyErrors();
}

// PAR-54f4b75: a selected hire that leaves the party (DismissMerc, RemoveFromParty, a release, a hand-over to a guest)
// left Selected through RemoveMember but kept its own selected flag, so the host drew it white, outlined, with the
// selection triangle and green on the minimap for good. Leaving the party now deselects it.
#include "EIPlayerController.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILeavingMemberDeselectedTest, "CursedLands.Campaign.Party.LeavingMemberDeselected",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEILeavingMemberDeselectedTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* W = Context.World(); W && W->GetGameInstance()) {GI = W->GetGameInstance(); break;}
    if (!TestNotNull(TEXT("native game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>();
    auto* Hero = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
    auto* Hire = World->SpawnActor<AEIUnit>(FVector(300, 0, 100), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("a seat, its hero and a hire"), Host && Hero && Hire)) return false;
    Hero->bPlayerUnit = Hire->bPlayerUnit = true;
    Host->AddMember(Hero);
    Host->AddMember(Hire);
    Host->SelectOnly(Hire);
    if (!TestTrue(TEXT("the hire is selected"), Hire->IsSelected() && Host->Selection().Contains(Hire))) return false;
    Host->RemoveMember(Hire);
    TestFalse(TEXT("the hire left the selection"), Host->Selection().Contains(Hire));
    TestFalse(TEXT("a dismissed hire is not drawn selected (before: kept its flag for good)"), Hire->IsSelected());
    Host->RemoveMember(Hero);  // an unselected member: nothing to clear
    return !HasAnyErrors();
}

// PAR-0a3db22 (Q-170, owner 2026-12-09): "an enemy I nearly killed must not come back at full health". Until health is
// kept apart from the parts, a revisited resident keeps its wounds and its health. The check spawns the unit from its
// revisit record, as the arrival does (33d7a1532 refilled the record's parts, and the spawn's health followed them).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITravelResidentKeepsHealth, "CursedLands.Campaign.Travel.ResidentKeepsHealth",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEITravelResidentKeepsHealth::RunTest(const FString& Parameters)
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
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Data->GetGameInstance());
    World->InitializeActorsForPlay(FURL());
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    const FEIUnitStats Stats = Data->UnitStats(Row.Prototype);
    Row.Template = Stats.Figure;
    Row.Complexion = Stats.Complexion;
    Row.Texture = TEXT("default0");
    Row.Side = 3;
    AEIUnit* Wounded = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    if (!TestTrue(TEXT("a resident with a body"), Wounded && !Wounded->Body.empty)) return false;
    const float Full = Wounded->HP;
    ei::play::bodyDamage(Wounded->Body, Full * 0.8f);
    Wounded->HP = ei::play::bodyHp(Wounded->Body);
    const float Left = Wounded->HP;
    if (!TestTrue(TEXT("nearly killed"), Left > 0.0f && Left < Full * 0.5f)) return false;
    FEISavedUnit Record;
    Wounded->SaveState(Record);
    AEIPlayGameMode::RevisitResidentRecord(Record);
    Row.Location.X += 500.0f;
    AEIUnit* Back = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    if (!TestNotNull(TEXT("the resident spawned again"), Back)) return false;
    Back->RestoreState(Record);
    TestEqual(TEXT("PAR-0a3db22: the revisited resident keeps its health (before: back at full health)"), Back->HP, Left, 0.01f);
    TestTrue(TEXT("and it is not healed"), Back->HP < Full * 0.5f);
    return !HasAnyErrors();
}

// PAR-3344b50: the Use/Steal value is split by the unit's key, not by its prototype's npcs row (session.gd steal_value
// tests the uid range first; ei-rebuild AttributeWithItems IsTextKey). A map unit without a key is no character: it
// takes its prototype's steal skills even where that prototype has an npcs row (before: the row's Dex - 25 + skill).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUnkeyedStealValueTest, "CursedLands.Campaign.Party.UnkeyedStealValue",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIUnkeyedStealValueTest::RunTest(const FString& Parameters)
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
    // A stock prototype with an npcs row whose two values differ.
    FString Prototype;
    FEIUnitStats Stats;
    for (const ei::DbRow& Row : Data->Game().db->table("npcs"))
    {
        const FString Name = UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str());
        if (Name.IsEmpty()) continue;
        const FEIUnitStats S = Data->UnitStats(Name);
        if (S.bFound && !S.Figure.IsEmpty() && !FMath::IsNearlyEqual(S.StealValue, S.UnkeyedStealValue))
        {
            Prototype = Name;
            Stats = S;
            break;
        }
    }
    if (!TestFalse(TEXT("a stock prototype with an npcs row"), Prototype.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Data->GetGameInstance());
    World->InitializeActorsForPlay(FURL());
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    FEIUnitSpawn Row;
    Row.Prototype = Prototype;
    Row.Template = Stats.Figure;
    Row.Complexion = Stats.Complexion;
    Row.Texture = TEXT("default0");
    Row.Side = 3;
    Row.Nid = 0;
    AEIUnit* Unkeyed = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    Row.Nid = 1000000123;
    Row.Location.X += 500.0f;
    AEIUnit* Keyed = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    if (!TestTrue(TEXT("both units spawned"), Unkeyed && Keyed)) return false;
    TestEqual(TEXT("PAR-3344b50: an unkeyed unit takes its steal skills (before: the npcs row's Dex - 25 + skill)"),
        Unkeyed->Stats.StealValue, Stats.UnkeyedStealValue, 0.01f);
    TestEqual(TEXT("a keyed character keeps Dex - 25 + skill"), Keyed->Stats.StealValue, Stats.StealValue, 0.01f);
    AddInfo(FString::Printf(TEXT("%s: keyed %.1f, unkeyed %.1f"), *Prototype, Stats.StealValue, Stats.UnkeyedStealValue));
    return !HasAnyErrors();
}
#endif
