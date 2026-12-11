#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWeaponCellRechargeTest, "CursedLands.Campaign.Combat.WeaponCellRecharge",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWeaponCellRechargeTest::RunTest(const FString& Parameters)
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
    if (!TestTrue(TEXT("open campaign item database"), Game && Data)) return false;

    const ei::Database& Db = *Data->Game().db;
    const FString FullBlade = TEXT("unique sword.steel|weak{it}");
    const FString Axe = TEXT("stone axe.rock");
    const auto Charge = [&](const FString& Item) { return ei::shops::charge(Db, TCHAR_TO_UTF8(*Item)); };
    const float FullCharge = Charge(FullBlade);
    if (!TestTrue(TEXT("both original items are weapons and the blade has charge"),
        ei::shops::kind(Db, "unique sword.steel") == "weapon"
        && ei::shops::kind(Db, "stone axe.rock") == "weapon" && FullCharge > 0.0f)) return false;
    const FString DrainedBlade = UTF8_TO_TCHAR(
        ei::shops::withCharge(Db, TCHAR_TO_UTF8(*FullBlade), FullCharge * .5f).c_str());
    if (!TestTrue(TEXT("the duplicate starts partially drained"), Charge(DrainedBlade) < FullCharge)) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated weapon inventory world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    World->InitializeActorsForPlay(FURL());

    FEIUnitSpawn Spawn;
    Spawn.Prototype = TEXT("Human Hero");
    Spawn.Template = Data->UnitStats(Spawn.Prototype).Figure;
    Spawn.Texture = TEXT("default0");

    const auto CheckCells = [&](bool bDuplicate)
    {
        Spawn.Location.X += 1000.0;
        AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
        if (!TestNotNull(TEXT("player figure with a real equipment kit"), Unit)) return;

        FEISavedUnit Kit;
        Unit->SaveState(Kit);
        Kit.Weapons = {DrainedBlade, Axe};
        Kit.WeaponWear = {10.0f, 5.0f};
        if (bDuplicate)
        {
            Kit.Weapons.Add(FullBlade);
            Kit.WeaponWear.Add(25.0f);
        }
        Kit.WeaponSlots = Kit.Weapons;
        Kit.WeaponInstances.Reset();
        Kit.WeaponCellInstances.Reset();
        Unit->RestoreState(Kit);
        if (!TestTrue(TEXT("initial display cells follow the seeded kit"), Unit->WeaponCells() == Kit.WeaponSlots)) return;

        const FString& Held = bDuplicate ? FullBlade : Axe;
        const int32 HeldCell = bDuplicate ? 2 : 1;
        const float HeldWear = bDuplicate ? 25.0f : 5.0f;
        if (!TestTrue(TEXT("select the item in the last display cell"), Unit->SelectWeapon(Held)
            && Unit->Weapons.Num() == Kit.Weapons.Num() && Unit->WeaponWear.Num() == Kit.Weapons.Num()
            && Unit->Weapons[0] == Held && Unit->WeaponWear[0] == HeldWear
            && Unit->WeaponCells() == Kit.WeaponSlots)) return;

        const TArray<FGuid> FixedCells = Unit->WeaponCellInstances;
        if (!TestTrue(TEXT("every display cell has an equipped instance"),
            FixedCells.Num() == Kit.Weapons.Num() && FixedCells[0].IsValid() && FixedCells[HeldCell].IsValid())) return;
        const FGuid DelayedSelection = FixedCells[0];

        const FString Stale = Unit->Weapons[1];
        TArray<FString> Cells;
        float PreviousCharge = Charge(DrainedBlade);
        for (int32 Tick = 1; Tick <= 3; ++Tick)
        {
            Unit->RechargeQuick();
            Cells = Unit->WeaponCells();
            const FString& RechargedBlade = Unit->Weapons[1];
            const float Recharged = Charge(RechargedBlade);
            const FString Context = FString::Printf(TEXT("%s, recharge tick %d"), bDuplicate ? TEXT("duplicate") : TEXT("single blade"), Tick);
            TestTrue(Context + TEXT(" increases only the drained blade's charge"),
                Recharged > PreviousCharge && Recharged < FullCharge && Unit->WeaponWear[1] == 10.0f);
            TestTrue(Context + TEXT(" retains the held copy and its wear"),
                Unit->Weapons[0] == Held && Unit->WeaponWear[0] == HeldWear);
            if (!TestEqual(Context + TEXT(" retains the cell count"), Cells.Num(), Kit.Weapons.Num())) return;
            TestEqual(Context + TEXT(" keeps the recharging blade in cell one"), Cells[0], RechargedBlade);
            TestEqual(Context + TEXT(" keeps the axe in cell two"), Cells[1], Axe);
            TestEqual(Context + TEXT(" keeps the active weapon in its display cell"), Unit->WeaponActiveCell(), HeldCell);
            TestTrue(Context + TEXT(" retains the fixed instance order"), Unit->WeaponCellInstances == FixedCells);
            PreviousCharge = Recharged;
        }

        // AUD-1beec69: an order by the name the click saw; a recharge since has changed the charge in it.
        const FString Fresh = Unit->Weapons[1];
        TestTrue(TEXT("the recharge changed the weapon's name"), Fresh != Stale);
        TestTrue(TEXT("the name from before the recharge selects the weapon (before: refused)"),
            Unit->SelectWeapon(Stale) && Unit->Weapons[0] == Fresh && Unit->WeaponWear[0] == 10.0f);
        TestTrue(TEXT("and the other can be taken back"), Unit->SelectWeapon(Held) && Unit->Weapons[0] == Held && Unit->WeaponWear[0] == HeldWear);

        TestTrue(TEXT("a pre-recharge cell selection still selects the intended copy"),
            Unit->SelectWeaponInstance(DelayedSelection) && Unit->WeaponActiveCell() == 0
            && Unit->WeaponWear[0] == 10.0f && FMath::IsNearlyEqual(Charge(Unit->Weapons[0]), PreviousCharge));
        if (!bDuplicate) return;

        auto* Save = NewObject<UEISaveGame>();
        Unit->SaveState(Save->Party.AddDefaulted_GetRef());
        TArray<uint8> Bytes;
        if (!TestTrue(TEXT("native save serializes the active and display orders"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return;
        auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
        if (!TestTrue(TEXT("native save returns the recorded equipment"), Loaded && Loaded->Party.Num() == 1)) return;
        if (!TestTrue(TEXT("change the live active cell before restore"), Unit->SelectWeapon(Axe))) return;
        Unit->RestoreState(Loaded->Party[0]);
        TestTrue(TEXT("save and reload retain both orders and the same active copy"),
            Unit->WeaponCellInstances == FixedCells && Unit->WeaponInstances[0] == DelayedSelection
            && Unit->WeaponActiveCell() == 0 && Unit->WeaponWear[0] == 10.0f);

        // In a legacy row, reserve the later exact match before matching the stale first charge label.
        Kit.Weapons = {FullBlade, DrainedBlade, Axe};
        Kit.WeaponWear = {25.0f, 10.0f, 5.0f};
        const FString OldCharge = UTF8_TO_TCHAR(ei::shops::withCharge(Db, TCHAR_TO_UTF8(*FullBlade), FullCharge * .25f).c_str());
        Kit.WeaponSlots = {OldCharge, Axe, FullBlade};
        Unit->RestoreState(Kit);
        TestTrue(TEXT("legacy migration reserves the later exact match"),
            Unit->WeaponCells() == TArray<FString>{DrainedBlade, Axe, FullBlade} && Unit->WeaponActiveCell() == 2);

        Kit.Weapons = Kit.WeaponSlots = {FullBlade, Axe, FullBlade};
        Kit.WeaponWear = {10.0f, 5.0f, 25.0f};
        Unit->RestoreState(Kit);
        if (!TestEqual(TEXT("both same-label copies receive cells"), Unit->WeaponCellInstances.Num(), 3)) return;
        const FGuid First = Unit->WeaponCellInstances[0], Third = Unit->WeaponCellInstances[2];
        if (!TestTrue(TEXT("identical labels select separate physical copies"),
            First.IsValid() && Third.IsValid() && First != Third && Unit->SelectWeaponInstance(Third)
            && Unit->WeaponActiveCell() == 2 && Unit->WeaponWear[0] == 25.0f)) return;
        if (!TestTrue(TEXT("cell one still selects its lower-wear copy"),
            Unit->SelectWeaponInstance(First) && Unit->WeaponActiveCell() == 0 && Unit->WeaponWear[0] == 10.0f)) return;

        Unit->RemoveEquippedWeapon(Unit->WeaponInstances.IndexOfByKey(Third), true);
        Unit->AppendEquippedWeapon(FullBlade, 35.0f);
        if (!TestEqual(TEXT("identical replacement occupies the last cell"), Unit->WeaponCellInstances.Num(), 3)) return;
        const FGuid Replacement = Unit->WeaponCellInstances[2];
        TestTrue(TEXT("removed selection cannot bind to the same-label replacement"),
            Replacement.IsValid() && Replacement != Third && !Unit->SelectWeaponInstance(Third)
            && Unit->WeaponInstances[0] == First);
        TestTrue(TEXT("replacement selection activates only the new physical copy"),
            Unit->SelectWeaponInstance(Replacement) && Unit->WeaponWear[0] == 35.0f && Unit->WeaponActiveCell() == 2);
    };

    CheckCells(false);
    CheckCells(true);
    return !HasAnyErrors();
}
#endif
