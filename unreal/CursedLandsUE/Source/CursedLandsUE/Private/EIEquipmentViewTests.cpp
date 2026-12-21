#if WITH_DEV_AUTOMATION_TESTS
#include "EIEquipmentView.h"
#include "EIUnit.h"
#include "EIFormats_hud.h"
#include "EISaveGame.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIEquipmentViewTest,"CursedLands.Coop.Architecture.EquipmentView",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIEquipmentViewTest::RunTest(const FString& Parameters)
{
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestTrue(TEXT("isolated equipment world"),World && GEngine))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT{World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    auto* Unit=World->SpawnActor<AEIUnit>();if(!TestNotNull(TEXT("native unit"),Unit))return false;
    const FGuid A(1,2,3,4),B(5,6,7,8),C(9,10,11,12);
    Unit->bPlayerUnit=true;Unit->HP=20;
    Unit->Weapons={TEXT("blade@20"),TEXT("axe"),TEXT("blade@80")};
    Unit->WeaponInstances={A,B,C};Unit->WeaponCellInstances={C,A,B};
    Unit->WeaponSlots={TEXT("blade@80"),TEXT("blade@20"),TEXT("axe")};
    Unit->QuickItems={TEXT("wand@12"),TEXT("Potion@2"),TEXT("wand@35")};
    const auto Local=EIEquipmentView::FromNative(Unit);
    FEISavedUnit Record;Record.Weapons=Unit->Weapons;Record.WeaponInstances=Unit->WeaponInstances;
    Record.WeaponCellInstances=Unit->WeaponCellInstances;Record.WeaponSlots=Unit->WeaponSlots;Record.QuickItems=Unit->QuickItems;
    const auto Remote=EIEquipmentView::FromRecord(Record,true,99,7);
    TestTrue(TEXT("local and remote consumers get identical equipment"),Local.Ready && Remote.Ready && Local.Weapons==Remote.Weapons && Local.Quick==Remote.Quick && Local.Instances==Remote.Instances && Local.Active==Remote.Active);
    TestEqual(TEXT("active inventory entry follows fixed cell identity"),Remote.Active,1);
    TestEqual(TEXT("exact quick item wins over same-base duplicate"),EIEquipmentView::FindQuick(Remote.Quick,TEXT("wand@35")),2);
    TestEqual(TEXT("old charge text follows existing case-insensitive base policy"),EIEquipmentView::FindQuick(Remote.Quick,TEXT("potion@0")),1);
    TestEqual(TEXT("unchanged active weapon is not selected again"),EIEquipmentView::Resolve(Remote,Remote,1),INDEX_NONE);
    Record.Weapons={TEXT("blade@100"),TEXT("axe"),TEXT("blade@20")};Record.WeaponInstances={C,B,A};
    const auto Recharged=EIEquipmentView::FromRecord(Record,true,99,7);
    TestEqual(TEXT("old draw follows GUID despite text and inventory order changes"),EIEquipmentView::Resolve(Remote,Recharged,2),2);
    TestEqual(TEXT("newly active duplicate is not accidentally selected"),EIEquipmentView::Resolve(Remote,Recharged,0),INDEX_NONE);
    auto Changed=Recharged;Changed.Epoch=8;
    TestEqual(TEXT("world replacement invalidates a drawn click"),EIEquipmentView::Resolve(Remote,Changed,2),INDEX_NONE);
    Changed=Recharged;Changed.Entity=100;
    TestEqual(TEXT("selection replacement invalidates a drawn click"),EIEquipmentView::Resolve(Remote,Changed,2),INDEX_NONE);
    TestEqual(TEXT("a belt pick cannot follow selection to another actor"),EIEquipmentView::ResolveQuick(Remote,Changed,0),INDEX_NONE);
    TestEqual(TEXT("the drawn duplicate belt cell is preserved"),EIEquipmentView::ResolveQuick(Remote,Remote,2),2);
    Changed=Recharged;Changed.Quick.Swap(0,2);
    TestEqual(TEXT("a reordered belt follows the drawn item on the same actor"),EIEquipmentView::ResolveQuick(Remote,Changed,2),0);
    // Hold the wheel open across a recharge. Both charge strings change while the two wands stay in their cells.
    Unit->QuickItems = {TEXT("wand@0~40"), TEXT("Potion@2"), TEXT("wand@0~10")};
    Record.QuickItems = Unit->QuickItems;
    const auto HostWheel = EIEquipmentView::FromNative(Unit);
    const auto GuestWheel = EIEquipmentView::FromRecord(Record, true, 99, 7);
    Unit->QuickItems = {TEXT("wand@0~39"), TEXT("Potion@2"), TEXT("wand@0~9")};
    Record.QuickItems = Unit->QuickItems;
    TestEqual(TEXT("host: the wheel keeps the second wand through recharge"),
        EIEquipmentView::ResolveQuick(HostWheel, EIEquipmentView::FromNative(Unit), 2), 2);
    TestEqual(TEXT("guest: the wheel keeps the second wand through recharge"),
        EIEquipmentView::ResolveQuick(GuestWheel, EIEquipmentView::FromRecord(Record, true, 99, 7), 2), 2);
    auto SameCharge = GuestWheel;
    SameCharge.Quick[0] = SameCharge.Quick[2];
    TestEqual(TEXT("the wheel keeps the cell when the items match exactly"),
        EIEquipmentView::ResolveQuick(SameCharge, SameCharge, 2), 2);
    auto DifferentWorld = SameCharge;
    ++DifferentWorld.Epoch;
    TestEqual(TEXT("a new world cannot reuse the same drawn belt"),
        EIEquipmentView::ResolveQuick(SameCharge, DifferentWorld, 2), INDEX_NONE);
    auto Missing = GuestWheel;
    Missing.Quick = {TEXT("Potion@2")};
    TestEqual(TEXT("a different item cannot inherit the drawn wheel action"),
        EIEquipmentView::ResolveQuick(GuestWheel, Missing, 2), INDEX_NONE);
    Changed=Recharged;Changed.Allowed=false;
    TestEqual(TEXT("script hold is checked at dispatch"),EIEquipmentView::Resolve(Remote,Changed,2),INDEX_NONE);
    Changed=Recharged;Changed.Instances.Reset();
    TestEqual(TEXT("loss of stable IDs never falls back to ambiguous item text"),EIEquipmentView::Resolve(Remote,Changed,2),INDEX_NONE);
    Record.bScriptBlocked=true;TestFalse(TEXT("record preserves authority script hold"),EIEquipmentView::FromRecord(Record,true,99,7).Allowed);
    Unit->WeaponInstances.Reset();Unit->WeaponCellInstances.Reset();
    const auto Legacy=EIEquipmentView::FromNative(Unit);
    TestTrue(TEXT("reading legacy equipment never mints authority inventory IDs"),Unit->WeaponInstances.IsEmpty() && Unit->WeaponCellInstances.IsEmpty() && Legacy.Instances.IsEmpty());
    TestTrue(TEXT("legacy display ordering uses the same unit policy"),Legacy.Weapons==Unit->WeaponCells() && Legacy.Active==Unit->WeaponActiveCell());

    return true;
}
// PAR-adec57d: the belt's top row is the seat's own hero's (ui_hud_slots.cpp:557-580 IsLeader; Godot belt_strip.gd: not a
// mercenary). The view read on each seat says whether the shown unit is its own hero (the host: SeatBirdHero, its
// player's Party[0]; a guest: its owned entity), and ei::hud::beltQuestItems shows the quest items only then. Before,
// every selected party unit (a hired mercenary too) showed them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBeltQuestRowOwnHeroTest,"CursedLands.Coop.Architecture.BeltQuestRowOwnHero",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIBeltQuestRowOwnHeroTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI=nullptr;
    if(GEngine)for(const auto& Context:GEngine->GetWorldContexts())if(auto* W=Context.World();W && W->GetGameInstance()){GI=W->GetGameInstance();break;}
    if(!TestNotNull(TEXT("loaded native game instance"),GI))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestTrue(TEXT("isolated belt world"),World && GEngine))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT{World->DestroyWorld(false);if(GEngine->GetWorldContextFromWorld(World))GEngine->DestroyWorldContext(World);};
    const FURL URL(nullptr,TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"),TRAVEL_Absolute);
    if(!TestTrue(TEXT("native campaign mode installed"),World->SetGameMode(URL)))return false;
    auto* Mode=World->GetAuthGameMode<AEIPlayGameMode>();
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host=World->SpawnActor<AEIPlayerController>();
    auto* Hero=World->SpawnActor<AEIUnit>(FVector(0,0,100),FRotator::ZeroRotator,Spawn);
    auto* Merc=World->SpawnActor<AEIUnit>(FVector(300,0,100),FRotator::ZeroRotator,Spawn);
    if(!TestTrue(TEXT("mode, seat, hero and a mercenary"),Mode && Host && Hero && Merc))return false;
    ON_SCOPE_EXIT{Mode->Party.Reset();};
    Hero->bPlayerUnit=Merc->bPlayerUnit=true;Hero->HP=Merc->HP=20;Merc->MercNumber=1;
    Mode->Party={Hero,Merc};
    Host->SelectOnly(Hero);
    const auto HeroView=EIEquipmentView::Read(Host);
    TestTrue(TEXT("host: its own hero's view says so"),HeroView.Ready && HeroView.OwnHero);
    Host->SelectOnly(Merc);
    const auto MercView=EIEquipmentView::Read(Host);
    TestTrue(TEXT("host: a mercenary's view is ready"),MercView.Ready);
    TestFalse(TEXT("host: a mercenary is not its own hero (before: the quest row showed for it)"),MercView.OwnHero);
    const std::vector<std::string> Bag{"key1","key2","key3","key4","key5"};
    TestTrue(TEXT("its own hero: the four newest quest items"),
        ei::hud::beltQuestItems(Bag,HeroView.OwnHero)==std::vector<std::string>{"key5","key4","key3","key2"});
    TestTrue(TEXT("a mercenary: none"),ei::hud::beltQuestItems(Bag,MercView.OwnHero).empty());
    return !HasAnyErrors();
}

#endif
