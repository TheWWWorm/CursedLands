#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
#include "EIDirectAim.h"
#include "EICoopReplica.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "EIGameData.h"
#include "EILever.h"
#include "EIParticles.h"
#include "EIFigurePick.h"
#include "EIPlayerController.h"
#include "EIQuestLights.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EISpells.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <cstring>

namespace {
std::unique_ptr<ei::Terrain> QueryFixtureTerrain()
{
    ei::Bytes Header(38,0);
    auto Put = [&](int At,uint32_t Value) { for(int I=0;I<4;++I) Header[At+I]=uint8(Value>>(8*I)); };
    Put(0,ei::Terrain::MP_MAGIC); Put(8,2); Put(12,2); Put(16,2); Put(20,256); Put(24,0); Put(28,64);
    return ei::arena::courtyardHeader(std::move(Header),false);
}
std::shared_ptr<ei::FigModel> QueryFixtureModel(bool bMorph)
{
    auto Model=std::make_shared<ei::FigModel>();ei::FigModel::Part Part;Part.name="base_deck";Part.hasFig=true;Part.fig.n=bMorph?8:1;
    Part.fig.data.resize(40+size_t(Part.fig.n)*40);std::vector<float> Data(size_t(Part.fig.n)*10,0);
    if(bMorph) { Part.bone.resize(24,0);for(int I=0;I<8;++I) {Data[24+I*3]=Data[25+I*3]=-0.8f;Data[48+I*3]=Data[49+I*3]=0.8f;Data[50+I*3]=(I&2)?5.f:1.f;Part.bone[I*3+2]=(I&2)?2.f:0.f;} }
    else {Data[3]=Data[4]=-0.8f;Data[6]=Data[7]=0.8f;Data[8]=1;}
    if (bMorph) for (int32 Index = 72; Index < 80; ++Index) Data[Index] = 1.5f;
    else Data[9] = 1.5f;
    std::memcpy(Part.fig.data.data()+40,Data.data(),Data.size()*sizeof(float));Model->parts.push_back(std::move(Part));return Model;
}
ei::Mob QueryFixtureMob()
{
    ei::Mob Mob;Mob.scriptText="WorldScript()";
    for(uint32_t Nid:{11u,12u,42u}) {ei::MobObject Object;Object.nid=Nid;Object.kind="OBJECT";Object.templ=Nid==42?"test_lift":"test_deck";Object.position=Nid==11?ei::Vec3{28,28,0}:Nid==12?ei::Vec3{36,36,0}:ei::Vec3{32,38,0};Mob.objects.push_back(Object);}
    return Mob;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIQuestLightSceneryCarrierTest, "CursedLands.Campaign.Quest.SceneryCarrierFollows",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIQuestLightSceneryCarrierTest::RunTest(const FString& Parameters)
{
    // AUD-12f5fe4: a scenery quest carrier kept its authored place, so a SetCP'd prop's light stayed behind and a
    // removed one kept its light and minimap dot. The light now follows the script's live object.
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated world"),World))return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false);};
    auto* Map=World->SpawnActor<AEIMapActor>();auto* Lights=World->SpawnActor<AEIQuestLights>();auto* Script=World->GetSubsystem<UEIScriptSubsystem>();
    if(!TestTrue(TEXT("map, lights and script"),Map&&Lights&&Script))return false;
    ei::Mob Mob=QueryFixtureMob();Mob.objects[0].questInfo="q9g.1";  // object 11 at 28,28
    std::map<std::string,std::shared_ptr<const ei::FigModel>> Models{{"test_deck",QueryFixtureModel(false)},{"test_lift",QueryFixtureModel(true)}};
    Map->InitializeQueryFixture(QueryFixtureTerrain(),Mob,Models);
    if(!TestTrue(TEXT("script started"),Script->Start(Map,{},{})))return false;
    Lights->Setup(Map,TEXT("gz1g"));
    TestEqual(TEXT("the scenery carrier has a row"),Lights->Carriers(),1);
    TestTrue(TEXT("quest given"),Script->RunSnippet(TEXT("GSSetVar(0,\"q.gz1g.q9g.1\",1)")));Script->Tick(0.055f);
    Lights->Refresh();
    TArray<FVector> Shown=Lights->ShownPoints();
    if(!TestEqual(TEXT("one light at the authored place"),Shown.Num(),1))return false;
    TestEqual(TEXT("authored x"),Shown[0].X/100.0,28.0,0.01);
    TestTrue(TEXT("SetCP the carrier"),Script->RunSnippet(TEXT("SetCP(GetObject(11),31,28,0)")));Script->Tick(0.055f);
    Lights->Tick(0.3f);Shown=Lights->ShownPoints();
    if(!TestEqual(TEXT("still one light"),Shown.Num(),1))return false;
    TestEqual(TEXT("the light follows the moved carrier"),Shown[0].X/100.0,31.0,0.01);
    TestTrue(TEXT("remove the carrier"),Script->RunSnippet(TEXT("RemoveObjectFromServer(GetObject(11))")));Script->Tick(0.055f);
    Lights->Tick(0.3f);
    TestEqual(TEXT("a removed carrier shows no light or dot"),Lights->ShownPoints().Num(),0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICarriedQuestLightTest, "CursedLands.Coop.Quest.CarriedLightHeight",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICarriedQuestLightTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Host = World->SpawnActor<AEIQuestLights>();
    auto* Guest = World->SpawnActor<AEIQuestLights>();
    auto* Unit = World->SpawnActor<AEIUnit>();
    auto* Replica = World->SpawnActor<AEICoopReplica>();
    if (!TestTrue(TEXT("both seats and bodies"), Map && Host && Guest && Unit && Replica)) return false;

    Unit->ScriptId = 411;
    Unit->SetActorLocation(FVector(750, 530, 300));
    Map->AddedQuestUnits.emplace_back(411, "q1g.1");
    Host->Setup(Map, TEXT("gz1g"));
    Host->QuestChanged("q.gz1g.q1g.1", 1);
    const TArray<FVector> Points = Host->ShownPoints();
    if (!TestEqual(TEXT("one carried light"), Points.Num(), 1)) return false;
    const FVector Height(0, 0, 200);
    TestEqual(TEXT("host light over feet"), Points[0], Unit->FeetLocation() + Height);

    // The guest's moving body interpolates behind the host. A fixed prop has only a network anchor.
    const FVector Fixed(120, 340, 710);
    Replica->SetActorLocation(FVector(690, 500, 85));
    Guest->ShowReplica({Points[0], Fixed}, {Replica, nullptr});
    auto CheckGuest = [&](const TCHAR* Stage)
    {
        const TArray<FVector> Shown = Guest->ShownPoints();
        if (!TestEqual(TEXT("guest receives both lights"), Shown.Num(), 2)) return;
        TestEqual(Stage, Shown[0], Replica->GetActorLocation() + Height);
        TestEqual(TEXT("fixed anchor retains its supplied height"), Shown[1], Fixed);
    };
    CheckGuest(TEXT("guest light over local feet when the snapshot arrives"));
    Replica->AddActorWorldOffset(FVector(40, 30, 15));
    Guest->Tick(0.016f);
    CheckGuest(TEXT("guest light follows local feet between snapshots"));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIQuantizedHeightLifecycleTest, "CursedLands.Campaign.Navigation.QuantizedHeightLifecycle",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIQuantizedHeightLifecycleTest::RunTest(const FString& Parameters)
{
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* A=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    UWorld* B=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestTrue(TEXT("isolated native worlds"),A&&B))return false;
    ON_SCOPE_EXIT {A->DestroyWorld(false);B->DestroyWorld(false);};
    auto Map=A->SpawnActor<AEIMapActor>();auto Reloaded=B->SpawnActor<AEIMapActor>();
    auto Script=A->GetSubsystem<UEIScriptSubsystem>();auto Reader=B->GetSubsystem<UEIScriptSubsystem>();
    if(!TestTrue(TEXT("actual map and script subsystems"),Map&&Reloaded&&Script&&Reader))return false;
    std::map<std::string,std::shared_ptr<const ei::FigModel>> Models{{"test_deck",QueryFixtureModel(false)},{"test_lift",QueryFixtureModel(true)}};
    Map->InitializeQueryFixture(QueryFixtureTerrain(),QueryFixtureMob(),Models);
    const float Base=float(64.0/63.875),Raised=float(447.0/63.875),Moved=float(319.0/63.875);
    TestEqual(TEXT("initial authored BASE floor"),float(Map->QuantizedHeightAtEI(28.25f,28.25f)),Base);
    TestEqual(TEXT("query floors leave original ground untouched"),Map->HeightAtEI(28.25f,28.25f),0.f);
    FActorSpawnParameters Spawn;Spawn.Owner=Map;auto Lever=A->SpawnActor<AEILever>(AEILever::StaticClass(),FTransform::Identity,Spawn);
    if(!TestNotNull(TEXT("native physical lever"),Lever))return false;
    Lever->Nid=42;Lever->Rules.states=2;Lever->SetState(1,10);
    TestEqual(TEXT("target floor takes effect before visual animation"),float(Map->QuantizedHeightAtEI(32.25f,38.25f)),Raised);
    Lever->Tick(0.1f);TestEqual(TEXT("visual tick retains committed floor"),float(Map->QuantizedHeightAtEI(32.25f,38.25f)),Raised);
    Lever->Restore(0,0,true);TestEqual(TEXT("lever restore rebuilds physical floor"),float(Map->QuantizedHeightAtEI(32.25f,38.25f)),Base);
    const FTransform UnitTransform(FVector(3100,-2800,500));
    auto Unit=A->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),UnitTransform,Map,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if(!TestNotNull(TEXT("real world-spawned unit query control"),Unit))return false;
    Unit->AutoPossessAI=EAutoPossessAI::Disabled;Unit->FinishSpawning(UnitTransform);Unit->ScriptId=101;Unit->SetActorTickEnabled(false);
    Script->Start(Map,{Unit},{});
    TestTrue(TEXT("native GetZValue, SetCP and removal snippet"),Script->RunSnippet(TEXT("SetCP(GetObject(11),31,28,4) RemoveObjectFromServer(GetObject(12)) GSSetVar(0,\"observed\",GetZValue(31.25,28.25)) GSSetVar(0,\"original_z\",GetZ(GetObject(11)))")));
    Script->Tick(0.055f);
    TestEqual(TEXT("GetZValue answers the actual query grid"),Script->Vars().FindRef(TEXT("observed")),Moved);
    // The synthetic BASE top is5m; maxAltitude8 gives511/8=63.875
    // steps/m, so its stored319steps are319/63.875m. GetZ adds the
    // object's relative4m, then rounds once. Expected math is independent
    // of production objectHeight and live query results.
    const float ObjectMovedZ=static_cast<float>(319.0/63.875+4.0);
    TestEqual(TEXT("object GetZ adds relative offset to quantized floor"),Script->Vars().FindRef(TEXT("original_z")),ObjectMovedZ);
    TestTrue(TEXT("unit and missing-object GetZ controls"),Script->RunSnippet(TEXT("GSSetVar(0,\"unit_z\",GetZ(GetObject(101))) GSSetVar(0,\"unit_id\",GetObjectID(GetObject(101))) GSSetVar(0,\"missing_z\",GetZ(GetObject(9999)))")));
    Script->Tick(0.055f);
    TestEqual(TEXT("unit control resolves its actual registered identity"),Script->Vars().FindRef(TEXT("unit_id")),101.f);
    TestEqual(TEXT("unit GetZ sees the moved authored floor at its XY"),Script->Vars().FindRef(TEXT("unit_z")),5.f);
    TestEqual(TEXT("missing-object GetZ retains zero"),Script->Vars().FindRef(TEXT("missing_z")),0.f);
    Script->OnUnitRemoved(Unit);
    TestTrue(TEXT("actual tomb GetZ control"),Script->RunSnippet(TEXT("GSSetVar(0,\"tomb_z\",GetZ(GetObject(101))) GSSetVar(0,\"tomb_id\",GetObjectID(GetObject(101))) GSSetVar(0,\"tomb_x\",GetX(GetObject(101)))")));
    Script->Tick(0.055f);TestEqual(TEXT("tomb GetZ retains existing terrain fallback"),Script->Vars().FindRef(TEXT("tomb_z")),0.f);
    TestEqual(TEXT("tomb control resolves its retained identity"),Script->Vars().FindRef(TEXT("tomb_id")),101.f);
    TestEqual(TEXT("tomb control retains actual unit position"),Script->Vars().FindRef(TEXT("tomb_x")),31.f);
    TestEqual(TEXT("GetZValue is dispatched"),Script->UnknownCalls().FindRef(TEXT("GetZValue")),0);
    TestEqual(TEXT("removed scenery floor disappears"),Map->QuantizedHeightAtEI(36.25f,36.25f),0.0);
    UEISaveGame* Save=NewObject<UEISaveGame>();Script->SaveThreads(*Save);
    TestTrue(TEXT("scene memento is explicitly present"),Save->bScriptSceneState);
    TestEqual(TEXT("moved and removed records are saved"),Save->ScriptSceneObjects.Num(),2);
    TArray<uint8> Bytes;if(!TestTrue(TEXT("actual SaveGame serialization"),UGameplayStatics::SaveGameToMemory(Save,Bytes)))return false;
    const auto Saved=Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));if(!TestNotNull(TEXT("actual SaveGame reload"),Saved))return false;
    Reloaded->InitializeQueryFixture(QueryFixtureTerrain(),QueryFixtureMob(),Models);Reader->Start(Reloaded,{},{});
    TestEqual(TEXT("fresh map exposes the old missing-state failure"),float(Reloaded->QuantizedHeightAtEI(28.25f,28.25f)),Base);
    UEISaveGame* MissingScene=DuplicateObject<UEISaveGame>(Saved,GetTransientPackage());MissingScene->bScriptSceneState=false;
    Reader->RestoreThreads(*MissingScene);
    TestTrue(TEXT("probe the actual old save behavior"),Reader->RunSnippet(TEXT("GSSetVar(0,\"old_x\",GetX(GetObject(11)))")));
    Reader->Tick(0.055f);TestEqual(TEXT("missing scene state reproduces lost SetCP position"),Reader->Vars().FindRef(TEXT("old_x")),28.f);
    Reader->RestoreThreads(*Saved);
    TestEqual(TEXT("moved floor survives full grid rebuild"),float(Reloaded->QuantizedHeightAtEI(31.25f,28.25f)),Moved);
    TestEqual(TEXT("removed floor stays removed"),Reloaded->QuantizedHeightAtEI(36.25f,36.25f),0.0);
    TestTrue(TEXT("restored script object position and identity"),Reader->RunSnippet(TEXT("GSSetVar(0,\"restored_x\",GetX(GetObject(11))) GSSetVar(0,\"restored_z\",GetZ(GetObject(11))) GSSetVar(0,\"removed\",GetObjectID(GetObject(12)))")));
    Reader->Tick(0.055f);
    TestEqual(TEXT("script object position survives reload"),Reader->Vars().FindRef(TEXT("restored_x")),31.f);
    TestEqual(TEXT("restored object GetZ preserves quantized floor plus relative offset"),Reader->Vars().FindRef(TEXT("restored_z")),ObjectMovedZ);
    TestEqual(TEXT("removed script reference stays absent"),Reader->Vars().FindRef(TEXT("removed")),0.f);
    Reloaded->InitializeQueryFixture(QueryFixtureTerrain(),QueryFixtureMob(),Models);Reader->Start(Reloaded,{},{});
    UEISaveGame* Legacy=NewObject<UEISaveGame>();TestFalse(TEXT("old saves default to authored scene"),Legacy->bScriptSceneState);
    Reader->RestoreThreads(*Legacy);TestEqual(TEXT("old save leaves authored floor intact"),float(Reloaded->QuantizedHeightAtEI(28.25f,28.25f)),Base);
    TestFalse(TEXT("an old save without scene or VM state is not a failed restore"),Reader->SceneRestoreFailed());
    return true;
}

// AUD-6e3ed6f: the last given quest (CampaignState.last_quest) is where the village objectives open. It was set only by
// live script writes, so a save, a zone change or a reload dropped it and the screen opened on the alphabetically first
// quest. The save (and the travel record, written the same way) now carries it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILastQuestSaveTest, "CursedLands.Campaign.Script.LastQuestSaved",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEILastQuestSaveTest::RunTest(const FString& Parameters)
{
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* A=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated native world"),A))return false;
    ON_SCOPE_EXIT {A->DestroyWorld(false);};
    auto Map=A->SpawnActor<AEIMapActor>();auto Script=A->GetSubsystem<UEIScriptSubsystem>();
    if(!TestTrue(TEXT("map and script subsystem"),Map&&Script))return false;
    std::map<std::string,std::shared_ptr<const ei::FigModel>> Models{{"test_deck",QueryFixtureModel(false)},{"test_lift",QueryFixtureModel(true)}};
    Map->InitializeQueryFixture(QueryFixtureTerrain(),QueryFixtureMob(),Models);
    Script->Start(Map,{},{});
    // Granted in the reverse of their sorted order: the latest is q1g, the first by name q5g's zone sorts after.
    TestTrue(TEXT("two quest grants"),Script->RunSnippet(TEXT("GSSetVar(0,\"q.gz2g.q5g\",1) GSSetVar(0,\"q.gz1g.q1g\",1) GSSetVar(0,\"q.gz1g.q1g.o1\",2)")));
    Script->Tick(0.055f);
    TestEqual(TEXT("the last grant names the quest"),Script->LastQuest,FString(TEXT("q1g")));
    UEISaveGame* Save=NewObject<UEISaveGame>();Script->SaveThreads(*Save);
    TArray<uint8> Bytes;if(!TestTrue(TEXT("SaveGame serialization"),UGameplayStatics::SaveGameToMemory(Save,Bytes)))return false;
    const auto Saved=Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));if(!TestNotNull(TEXT("SaveGame reload"),Saved))return false;
    TestEqual(TEXT("the save keeps the last given quest"),Saved->LastQuest,FString(TEXT("q1g")));
    TestTrue(TEXT("an older save has none"),NewObject<UEISaveGame>()->LastQuest.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectPointGroundTest, "CursedLands.Campaign.Combat.DirectPointGround",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIDirectPointGroundTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated direct point world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map with authored query geometry"), Map)) return false;
    auto Mob = QueryFixtureMob();
    Mob.objects[1].position = {28, 28, 2};
    auto RoofRecord = Mob.objects[1];
    RoofRecord.nid = 13;
    RoofRecord.templ = "test_roof";
    RoofRecord.position.z = 3;
    Mob.objects.push_back(RoofRecord);
    auto RoofModel = QueryFixtureModel(false);
    RoofModel->parts[0].name = "ordinary_roof";
    Map->InitializeQueryFixture(QueryFixtureTerrain(), Mob,
        {{"test_deck", QueryFixtureModel(false)}, {"test_lift", QueryFixtureModel(true)}, {"test_roof", RoofModel}});

    const FVector Eye(2720, -2800, 500), Down(1, 0, -4);
    auto* Roof = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("actual collision roof control"), Roof)) return false;
    auto* RoofBox = NewObject<UBoxComponent>(Roof);
    Roof->SetRootComponent(RoofBox);
    RoofBox->SetBoxExtent(FVector(90, 90, 2));
    RoofBox->SetCollisionObjectType(ECC_WorldStatic);
    RoofBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    RoofBox->SetCollisionResponseToAllChannels(ECR_Block);
    RoofBox->RegisterComponent();
    Roof->SetActorLocation(FVector(2800, -2800, 400));
    const FVector End = Eye + Down.GetSafeNormal() * 6000.0;
    if (!TestTrue(TEXT("ordinary roof really occludes a generic collision ray before either floor"),
        EIDirectAim::SceneFraction(World, nullptr, Eye, End) < 0.09f)) return false;

    const auto ExpectGround = [&](const TCHAR* Label, const FVector& Start, const FVector& Expected)
    {
        FVector Point;
        TestTrue(Label, EIDirectAim::GroundPoint(World, Start, Down, Point) && Point.Equals(Expected, 0.1));
    };
    TestEqual(TEXT("authored floor stands above raw terrain"), Map->HeightAtEI(27.7f, 28.f), 0.f);
    // The exact upper plane is 3 m, distinct from the quantized navigation cell and the ordinary roof.
    ExpectGround(TEXT("downward direct ray selects the first authored BASE plane"), Eye, FVector(2770, -2800, 300));
    ExpectGround(TEXT("same oblique ray outside the authored footprint still selects terrain"),
        FVector(2720, -3100, 500), FVector(2845, -3100, 0));

    if (!TestTrue(TEXT("upper deck removed by normal script scene path"), Map->RemoveQueryObject(12))) return false;
    ExpectGround(TEXT("lower authored deck is selected after the upper deck is removed"), Eye, FVector(2820, -2800, 100));
    if (!TestTrue(TEXT("remaining deck moved by normal script scene path"), Map->SetQueryObjectPosition(11, {30, 28, 0}))) return false;
    ExpectGround(TEXT("vacated position selects terrain through an ordinary roof"), Eye, FVector(2845, -2800, 0));
    ExpectGround(TEXT("translated deck is selectable in its new position"),
        FVector(2920, -2800, 500), FVector(3020, -2800, 100));

    const FVector LiftEye(3070, -3800, 900);
    ExpectGround(TEXT("initial lift's authored BASE plane"), LiftEye, FVector(3270, -3800, 100));
    Map->SetQueryObjectMorph(42, 1.f);
    ExpectGround(TEXT("committed lift morph immediately changes the direct point"), LiftEye, FVector(3120, -3800, 700));

    FVector Point;
    TestFalse(TEXT("aiming upward from beneath an authored floor cannot pick its underside"),
        EIDirectAim::GroundPoint(World, FVector(3000, -2800, 50), FVector(0, 0, 1), Point));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITacticalGroundPickTest, "CursedLands.Campaign.Navigation.TacticalGroundPick",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITacticalGroundPickTest::RunTest(const FString& Parameters)
{
    AEIPlayerController* Controller = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (UWorld* World = Context.World(); World && World->IsGameWorld() && AEIMapActor::Find(World))
        {
            Controller = Cast<AEIPlayerController>(World->GetFirstPlayerController());
            if (Controller && Controller->GetLocalPlayer()) break;
        }
    }
    if (!TestNotNull(TEXT("local campaign controller and viewport"), Controller)) return false;
    UWorld* World = Controller->GetWorld();
    const AEIMapActor* Map = AEIMapActor::Find(World);
    int32 Width = 0, Height = 0;
    Controller->GetViewportSize(Width, Height);
    if (!TestTrue(TEXT("the campaign camera has a viewport"), Width > 0 && Height > 0)) return false;
    const auto PreviousCursor = Controller->PlacedCursor;
    ON_SCOPE_EXIT { Controller->PlacedCursor = PreviousCursor; };
    Controller->PlacedCursor.Reset();

    FVector Surface, Eye, Direction;
    for (int32 Y = Height / 4; Y < 3 * Height / 4 && !Controller->PlacedCursor.IsSet(); Y += 8)
    {
        for (int32 X = Width / 4; X < 3 * Width / 4; X += 8)
        {
            if (!Controller->DeprojectScreenPositionToWorld(X, Y, Eye, Direction)
                || !EIDirectAim::GroundPoint(World, Eye, Direction, Surface)) continue;
            const float East = float(Surface.X / 100), North = float(-Surface.Y / 100);
            const float Water = Map->WaterLevelAtEI(East, North);
            if (Water > Map->HeightAtEI(East, North) + 0.3f && Surface.Z / 100 > Water + 0.5f)
            {
                Controller->PlacedCursor = FVector2D(X, Y);
                break;
            }
        }
    }
    if (!TestTrue(TEXT("camera ray reaches the authored bridge over water"), Controller->PlacedCursor.IsSet())) return false;

    auto* Crown = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("scenery collider fixture"), Crown)) return false;
    ON_SCOPE_EXIT { Crown->Destroy(); };
    auto* Box = NewObject<UBoxComponent>(Crown);
    Crown->SetRootComponent(Box);
    Box->SetBoxExtent(FVector(45, 45, 45));
    Box->SetCollisionObjectType(ECC_WorldStatic);
    Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Box->SetCollisionResponseToAllChannels(ECR_Block);
    Box->RegisterComponent();
    Crown->SetActorLocation(Surface - Direction * 300);
    FHitResult StaticHit;
    const TArray<TEnumAsByte<EObjectTypeQuery>> StaticTypes{UEngineTypes::ConvertToObjectType(ECC_WorldStatic)};
    if (!TestTrue(TEXT("ordinary static cursor trace is intercepted by the canopy"),
        Controller->GetHitResultAtScreenPosition(*Controller->PlacedCursor, StaticTypes, false, StaticHit)
        && StaticHit.GetActor() == Crown)) return false;
    FVector Target;
    TestTrue(TEXT("tactical cursor picks the bridge deck behind the canopy"),
        Controller->FieldPointerGround(Target) && Target.Equals(Surface, 0.1));
    return !HasAnyErrors();
}

// AUD-ad01898: the cursor, the lever tip and the HUD each picked at the same pointer in one frame, projecting every
// drawn figure's parts each time. A seat now keeps its pick for the rest of the frame while the pointer, the view and
// the skipped unit stay the same; another pointer picks again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPickOncePerFrameTest, "CursedLands.Campaign.Navigation.PickOncePerFrame",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FEIPickOncePerFrameTest::RunTest(const FString& Parameters)
{
    AEIPlayerController* Controller = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (UWorld* World = Context.World(); World && World->IsGameWorld() && AEIMapActor::Find(World))
        {
            Controller = Cast<AEIPlayerController>(World->GetFirstPlayerController());
            if (Controller && Controller->GetLocalPlayer()) break;
        }
    }
    if (!TestNotNull(TEXT("local campaign controller and viewport"), Controller)) return false;
    int32 Width = 0, Height = 0;
    Controller->GetViewportSize(Width, Height);
    if (!TestTrue(TEXT("the campaign camera has a viewport"), Width > 0 && Height > 0)) return false;
    FVector2D At;
    const AEIUnit* Shown = nullptr;
    for (TActorIterator<AEIUnit> It(Controller->GetWorld()); It && !Shown; ++It)
    {
        if (!It->Figure || It->IsHidden() || It->bScriptHidden || It->bFogged) continue;
        if (Controller->ProjectWorldLocationToScreen(It->GetActorLocation() + FVector(0, 0, 80), At, true)
            && At.X > 0 && At.Y > 0 && At.X < Width && At.Y < Height) Shown = *It;
    }
    if (!TestNotNull(TEXT("a drawn unit in view"), Shown)) return false;
    FEISeatInteractUnit Out;
    const int32 Start = FEIFigurePick::FiguresProjected;
    const bool bFirst = Controller->FieldInteractUnitAt(At, 0, Out);
    const int32 First = FEIFigurePick::FiguresProjected - Start;
    TestTrue(TEXT("the first pick projects the drawn figures"), First > 0);
    const bool bSecond = Controller->FieldInteractUnitAt(At, 0, Out);
    TestEqual(TEXT("the same pointer again in this frame projects nothing (before: every figure again)"),
        FEIFigurePick::FiguresProjected - Start - First, 0);
    TestEqual(TEXT("and picks the same"), bSecond, bFirst);
    const int32 Before = FEIFigurePick::FiguresProjected;
    Controller->FieldInteractUnitAt(At + FVector2D(3, 0), 0, Out);
    TestTrue(TEXT("another pointer picks again"), FEIFigurePick::FiguresProjected > Before);
    return !HasAnyErrors();
}

extern int32 GEIPickLeverScans;  // EIPlayerControls.cpp

// AUD-28dd400: the cursor, its tooltip and the seat's field checks each scanned every lever at the same pointer in one
// frame. The seats' one EIPickLever now keeps its pick for the frame while the pointer and the camera stay the same.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILeverPickOncePerFrameTest, "CursedLands.Campaign.Navigation.LeverPickOncePerFrame",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FEILeverPickOncePerFrameTest::RunTest(const FString& Parameters)
{
    AEIPlayerController* Controller = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (UWorld* World = Context.World(); World && World->IsGameWorld() && AEIMapActor::Find(World))
        {
            Controller = Cast<AEIPlayerController>(World->GetFirstPlayerController());
            if (Controller && Controller->GetLocalPlayer()) break;
        }
    }
    if (!TestNotNull(TEXT("local campaign controller and viewport"), Controller)) return false;
    int32 Width = 0, Height = 0;
    Controller->GetViewportSize(Width, Height);
    if (!TestTrue(TEXT("the campaign camera has a viewport"), Width > 0 && Height > 0 && Controller->PlayerCameraManager)) return false;
    const float X = Width * 0.5f, Y = Height * 0.5f;
    // The cursor can already have asked for the centre this frame. Begin at a known different pointer.
    EIPickLever(*Controller, X - 3.0f, Y);
    const int32 Start = GEIPickLeverScans;
    const AEILever* First = EIPickLever(*Controller, X, Y);
    TestEqual(TEXT("the first pick scans the levers"), GEIPickLeverScans - Start, 1);
    const AEILever* Second = EIPickLever(*Controller, X, Y);
    TestEqual(TEXT("the same pointer again in this frame scans nothing (before: every lever again)"), GEIPickLeverScans - Start, 1);
    TestTrue(TEXT("and picks the same"), First == Second);
    EIPickLever(*Controller, X + 3.0f, Y);
    TestEqual(TEXT("another pointer scans again"), GEIPickLeverScans - Start, 2);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectPointGroundFxTest, "CursedLands.Campaign.Combat.DirectPointGroundFx",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDirectPointGroundFxTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("stock spell database"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated point spell world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Fx = World->SpawnActor<AEIParticles>();
    auto* Spells = UEISpellSubsystem::Get(World);
    if (!TestTrue(TEXT("map, spell subsystem and particle actor"), Map && Spells && Fx)) return false;
    Map->InitializeQueryFixture(QueryFixtureTerrain(), QueryFixtureMob(),
        {{"test_deck", QueryFixtureModel(false)}, {"test_lift", QueryFixtureModel(true)}});

    const auto Cast = [&](const FVector& At, const FVector& Expected, const TCHAR* Label)
    {
        const int32 Index = Fx->NumEffects();
        Spells->Apply(nullptr, TEXT("acid_column"), nullptr, At);
        if (TestEqual(TEXT("real Acid Column created a particle effect"), Fx->NumEffects(), Index + 1))
        {
            TestTrue(Label, Fx->EffectLocation(Index).Equals(Expected, 0.1));
        }
    };
    const FVector Deck(2800, -2800, 100);
    Cast(Deck, Deck, TEXT("acid column effect keeps the authored floor height"));
    Cast(FVector(2800, -3100, 100), FVector(2800, -3100, 0),
        TEXT("the same submitted height over bare terrain uses the terrain surface"));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptFuturePositionTest, "CursedLands.Campaign.Script.FuturePosition",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
     EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptFuturePositionTest::RunTest(const FString& Parameters)
{
    if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated navigation world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };

    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
    auto* Nav = UEIGridNav::Get(World);
    if (!TestTrue(TEXT("native map, script and grid subsystems"), Map && Script && Nav)) return false;
    auto Terrain = QueryFixtureTerrain();
    if (!TestNotNull(TEXT("decoded terrain for script and movement"), Terrain.get())) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    auto Mob = QueryFixtureMob();
    Mob.objects.resize(1);
    Map->InitializeQueryFixture(std::move(Terrain), Mob, {{"test_deck", QueryFixtureModel(false)}});
    Nav->AppliesCache = 1;
    Nav->Grid = MakeUnique<ei::nav::Grid>();
    Nav->bPrepared = true;
    ei::nav::CellSource Ground;
    Ground.quadsX = Ground.quadsY = 32;
    Ground.vertexWidth = 33;
    Ground.maxAltitude = 51.1;
    Ground.heights.assign(33 * 33, 0.0f);
    Ground.costOf.fill(2);
    Ground.ground.assign(32 * 32, 0);
    auto Model = QueryFixtureModel(false);
    const float Bounds[] = {0, 0, 0, -1, -7, 0, 1, 7, 9, 0};
    std::memcpy(Model->parts[0].fig.data.data() + 40, Bounds, sizeof(Bounds));
    ei::MobObject Wall;
    Wall.kind = "OBJECT";
    Wall.templ = "nav_test_wall";
    Wall.nid = 73;
    Wall.position = {16, 12, 0};
    if (!TestTrue(TEXT("native grid with a wall to turn around"), Nav->Grid->build(Ground, {{Wall, Model}}, 1))) return false;

    const auto Spawn = [&](int64 Id, double Y, double Yaw) -> AEIUnit*
    {
        const FTransform At(FRotator(0, Yaw, 0), FVector(625, Y, 90));
        auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Map, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        auto* AI = World->SpawnActor<AEIUnitAI>();
        if (!Unit || !AI) return nullptr;
        Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        Unit->FinishSpawning(At);
        Unit->SetActorEnableCollision(false);
        Unit->SetActorTickEnabled(false);
        Unit->ScriptId = Id;
        Unit->HP = 100;
        Unit->bPlayerUnit = true;
        Unit->bAggressive = false;
        Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        AI->SetActorTickEnabled(false);
        AI->Possess(Unit);
        return Unit;
    };
    auto* Turning = Spawn(101, -1225, 180);
    auto* Straight = Spawn(102, -2625, 0);
    if (!TestTrue(TEXT("actual units registered with the script VM"),
        Turning && Straight && Script->Start(Map, {Turning, Straight}, {Turning, Straight}))) return false;
    CastChecked<AEIUnitAI>(Turning->GetController())->OrderMove(FVector(2625, -1225, 0), false);
    CastChecked<AEIUnitAI>(Straight->GetController())->OrderMove(FVector(2625, -2625, 0), false);
    auto* TurnRow = Nav->RowOf(Turning);
    auto* StraightRow = Nav->RowOf(Straight);
    if (!TestTrue(TEXT("native Grid planned both move orders"), TurnRow && StraightRow && TurnRow->bOrder && StraightRow->bOrder))
        return false;
    bool bTurnsAroundWall = false;
    for (const ei::Vec2 Point : TurnRow->Mover->path)
    {
        bTurnsAroundWall |= FMath::Abs(Point.y - 12.25f) > 3.0f;
    }
    if (!TestTrue(TEXT("obstructed route actually turns around the wall"), bTurnsAroundWall)) return false;

    const auto Step = [&](int32 Tick)
    {
        Nav->LogicTick(Tick * ei::play::LogicTick);
        Nav->Draw(*TurnRow, 1.0f);
        Nav->Draw(*StraightRow, 1.0f);
    };
    Step(0);
    if (!TestTrue(TEXT("both production motors have live splines"), TurnRow->Mover->hasMotion() && StraightRow->Mover->hasMotion()))
        return false;
    const FVector TurnBefore = Turning->GetActorLocation();
    const FVector StraightBefore = Straight->GetActorLocation();
    if (!TestTrue(TEXT("actual script builtins query the two active orders and fallback objects"),
        Script->RunSnippet(TEXT(
            "GSSetVar(0,\"turn_x\",GetFutureX(GetObject(101),19.6)) "
            "GSSetVar(0,\"turn_y\",GetFutureY(GetObject(101),19.6)) "
            "GSSetVar(0,\"straight_x\",GetFutureX(GetObject(102),6.6)) "
            "GSSetVar(0,\"straight_y\",GetFutureY(GetObject(102),6.6)) "
            "GSSetVar(0,\"zero_x\",GetFutureX(GetObject(101),0)) "
            "GSSetVar(0,\"negative_y\",GetFutureY(GetObject(101),-1)) "
            "GSSetVar(0,\"object_x\",GetFutureX(GetObject(11),20)) "
            "GSSetVar(0,\"missing_y\",GetFutureY(GetObject(999),20))"))))
        return false;
    Script->Tick(ei::play::LogicTick);
    if (!TestEqual(TEXT("the VM resolved all six unit forecasts"), Script->FutureQueries, 6)) return false;
    TestTrue(TEXT("query leaves both actors where they were"),
        Turning->GetActorLocation() == TurnBefore && Straight->GetActorLocation() == StraightBefore);

    FVector StraightAfter;
    for (int32 Tick = 1; Tick <= 20; ++Tick)
    {
        Step(Tick);
        if (Tick == 7) StraightAfter = Straight->LogicLocation();
    }
    const FVector TurnAfter = Turning->LogicLocation();
    TestTrue(TEXT("turn and straight controls really advanced"),
        FVector::Dist2D(TurnBefore, TurnAfter) > 25 && FVector::Dist2D(StraightBefore, StraightAfter) > 25);
    const auto Check = [&](const TCHAR* Name, double Expected)
    {
        const TMap<FString, float> Vars = Script->Vars();
        const float* Actual = Vars.Find(Name);
        if (TestNotNull(Name, Actual)) TestEqual(Name, *Actual, float(Expected), 0.002f);
    };
    Check(TEXT("turn_x"), TurnAfter.X / 100.0);
    Check(TEXT("turn_y"), -TurnAfter.Y / 100.0);
    Check(TEXT("straight_x"), StraightAfter.X / 100.0);
    Check(TEXT("straight_y"), -StraightAfter.Y / 100.0);
    Check(TEXT("zero_x"), TurnBefore.X / 100.0);
    Check(TEXT("negative_y"), -TurnBefore.Y / 100.0);
    Check(TEXT("object_x"), 28.0);
    Check(TEXT("missing_y"), 0.0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptUnitFloorTest, "CursedLands.Campaign.Script.UnitFloorPlacement",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
     EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptUnitFloorTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated script placement world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
    auto* Nav = UEIGridNav::Get(World);
    if (!TestTrue(TEXT("native script, map and Grid subsystems"), Map && Script && Nav)) return false;
    auto Model = QueryFixtureModel(false);
    auto Mob = QueryFixtureMob();
    Mob.objects.resize(1);
    Map->InitializeQueryFixture(QueryFixtureTerrain(), Mob, {{"test_deck", Model}});
    const auto* Terrain = Map->TerrainData();
    if (!TestNotNull(TEXT("decoded test terrain"), Terrain)) return false;
    ei::nav::CellSource Ground;
    Ground.quadsX = 32; Ground.quadsY = 32; Ground.vertexWidth = 33; Ground.maxAltitude = 8.0;
    Ground.heights.assign(33 * 33, 0.0f); Ground.costOf.fill(2); Ground.ground.assign(32 * 32, 0);
    Nav->AppliesCache = 1;
    Nav->Grid = MakeUnique<ei::nav::Grid>();
    Nav->bPrepared = true;
    if (!TestTrue(TEXT("actual Grid built with the same authored floor"),
        Nav->Grid->build(Ground, {{Mob.objects[0], Model}}, 1))) return false;

    const auto Spawn = [&](int64 Id, double Feet) -> AEIUnit*
    {
        const FTransform At(FVector(2825, -2825, 300));
        auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Map, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (Unit)
        {
            Unit->AutoPossessAI = EAutoPossessAI::Disabled;
            Unit->FinishSpawning(At);
            Unit->SetActorTickEnabled(false);
            Unit->SetActorEnableCollision(false);
            Unit->ScriptId = Id;
            Unit->HP = 100;
            Unit->SetActorLocation(FVector(2825, -2825, Feet + Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
        }
        return Unit;
    };
    auto* Unit = Spawn(101, 102);
    auto* Restored = Spawn(102, 102);
    auto* Legacy = Spawn(103, 102);
    if (!TestTrue(TEXT("actual registered unit, restore and legacy controls"),
        Unit && Restored && Legacy && Script->Start(Map, {Unit, Restored, Legacy}, {}))) return false;
    Nav->AddUnit(Unit);
    auto* Row = Nav->RowOf(Unit);
    if (!TestTrue(TEXT("the tested unit uses the actual movement row"), Row && Row->Handle >= 0)) return false;
    const auto Run = [&](const TCHAR* Commands)
    {
        if (!TestTrue(TEXT("native VM accepts the placement and height snippet"), Script->RunSnippet(Commands))) return false;
        Script->Tick(ei::play::LogicTick);
        return true;
    };
    const auto FeetAre = [&](const TCHAR* Label, const AEIUnit& Pawn, double X, double Feet)
    {
        const FVector Expected(X, -2825, Feet + Pawn.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        TestTrue(Label, Pawn.GetActorLocation().Equals(Expected, 0.1) && Pawn.LogicLocation().Equals(Expected, 0.1));
    };
    const auto Expect = [&](const TCHAR* Name, float Expected)
    {
        const TMap<FString, float> Vars = Script->Vars();
        const float* Actual = Vars.Find(Name);
        TestTrue(Name, Actual && FMath::IsNearlyEqual(*Actual, Expected, 0.00001f));
    };

    if (!Run(TEXT("GSSetVar(0,\"grounded_getz\",GetZ(GetObject(101))) "
        "GSSetVar(0,\"object_getz\",GetZ(GetObject(11))) GSSetVar(0,\"getzvalue\",GetZValue(28.25,28.25))"))) return false;
    Expect(TEXT("grounded_getz"), 1.f);
    const float Quantized = float(64.0 / 63.875);
    Expect(TEXT("object_getz"), Quantized);
    Expect(TEXT("getzvalue"), Quantized);
    TestEqual(TEXT("underlying terrain still reads zero"), Map->HeightAtEI(28.25f, 28.25f), 0.f);

    if (!Run(TEXT("SetCP(GetObject(101),28.25,28.25,0) GSSetVar(0,\"setcp_zero\",GetZ(GetObject(101)))"))) return false;
    FeetAre(TEXT("SetCP zero offset lands on the deck"), *Unit, 2825, 102);
    Expect(TEXT("setcp_zero"), 1.f);
    Row->bWasMoving = true;  // a stopped Grid move still owes its final ground resample
    if (!Run(TEXT("SetCPFast(GetObject(101),28.25,28.25,0.75) GSSetVar(0,\"setcpfast_positive\",GetZ(GetObject(101)))"))) return false;
    Nav->LogicTick(ei::play::LogicTick);
    Nav->Draw(*Row, 1.0f);
    FeetAre(TEXT("SetCPFast preserves positive height through the next Grid settle"), *Unit, 2825, 177);
    Expect(TEXT("setcpfast_positive"), 1.75f);

    auto* Save = NewObject<UEISaveGame>();
    Unit->SaveState(Save->Units.AddDefaulted_GetRef());
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("native save serializes the placed actor"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
    auto* Disk = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("native save reloads the placed actor"), Disk && Disk->Units.Num() == 1)) return false;
    Restored->RestoreState(Disk->Units[0]);
    FeetAre(TEXT("native save restores the capsule position"), *Restored, 2825, 177);
    FEISavedUnit Old;
    Old.Location = Legacy->GetActorLocation();
    Old.HP = 100;
    Legacy->RestoreState(Old);
    if (!Run(TEXT("GSSetVar(0,\"restored_getz\",GetZ(GetObject(102))) GSSetVar(0,\"legacy_getz\",GetZ(GetObject(103)))"))) return false;
    Expect(TEXT("restored_getz"), 1.75f);
    Expect(TEXT("legacy_getz"), 1.f);

    Old.bImportGround = true;
    Old.ImportPlacement = -0.125f;
    Legacy->RestoreState(Old);
    FeetAre(TEXT("imported XY and offset use the authored floor"), *Legacy, 2825, 89.5);
    if (!Run(TEXT("GSSetVar(0,\"imported_getz\",GetZ(GetObject(103)))"))) return false;
    Expect(TEXT("imported_getz"), 0.875f);

    if (!Run(TEXT("SetCP(GetObject(101),28.25,28.25,-0.25) GSSetVar(0,\"setcp_negative\",GetZ(GetObject(101)))"))) return false;
    FeetAre(TEXT("SetCP retains a negative authored placement"), *Unit, 2825, 77);
    Expect(TEXT("setcp_negative"), 0.75f);
    if (!Run(TEXT("SetCPFast(GetObject(101),24.25,28.25) GSSetVar(0,\"bare_default\",GetZ(GetObject(101)))"))) return false;
    FeetAre(TEXT("omitted offset clears the previous offset on bare terrain"), *Unit, 2425, 2);
    Expect(TEXT("bare_default"), 0.f);
    TestEqual(TEXT("original object and unit queries are known"), Script->UnknownCalls().FindRef(TEXT("GetZ")), 0);
    return !HasAnyErrors();
}
#endif
