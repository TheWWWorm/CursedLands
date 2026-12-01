#if WITH_DEV_AUTOMATION_TESTS
#include "EIEquipmentView.h"
#include "EIUnit.h"
#include "EISaveGame.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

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
#endif
