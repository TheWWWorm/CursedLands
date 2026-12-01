// Staged regression: expected to fail on GetZ16's metadata/query-only SetCP.
// Requires -EISceneryOracle=<owned source-oracle.json>; no player files change.
#if WITH_DEV_AUTOMATION_TESTS
#include "EICampaignSubsystem.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_astralscript.h"
#include "EIMapActor.h"
#include "EITestTuningScope.h"
#include "EIGameData.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnrealConvert.h"
#include "CollisionQueryParams.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshResources.h"

namespace {
ei::Mob MakeSceneryFixture(const FJsonObject& Oracle, const ei::MobObject& Source, const char* Script)
{
    ei::Mob Fixture;
    Fixture.scriptText = Script;
    for (const auto& Value : Oracle.GetArrayField(TEXT("placements")))
    {
        const auto& P = Value->AsArray();
        auto Object = Source;
        Object.nid = uint32(P[0]->AsNumber());
        Object.kind = "OBJECT";
        Object.rotation = {};
        Object.position = {float(P[1]->AsNumber()), float(P[2]->AsNumber()), float(P[3]->AsNumber())};
        Fixture.objects.push_back(std::move(Object));
    }
    return Fixture;
}

std::unique_ptr<ei::Terrain> SceneryFixtureTerrain(const ei::ResArchive& Archive, const std::string& Name)
{
    auto Terrain = ei::arena::courtyardHeader(Archive.read(ei::Terrain::resolvePrefix(Archive, Name) + ".mp"), false);
    if (Terrain)
    {
        Terrain->texturesCount = 0;
        Terrain->textureSize = 1;
        Terrain->tileSize = 1;
        std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.f);
        std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), uint16(0));
    }
    return Terrain;
}

FVector SceneryProbePoint(const TSharedPtr<FJsonObject>& Row)
{
    const auto& P=Row->GetArrayField(TEXT("probe"));
    return FVector(P[0]->AsNumber()*100.0,-P[1]->AsNumber()*100.0,P[2]->AsNumber()*100.0);
}
bool SceneryMeshContains(const UStaticMesh* Mesh,const FTransform& Transform,const FVector& Point)
{
    if(!Mesh || !Mesh->bAllowCPUAccess || !Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.IsEmpty())return false;
    const FStaticMeshLODResources& Lod=Mesh->GetRenderData()->LODResources[0];
    const auto Indices=Lod.IndexBuffer.GetArrayView();const auto& Vertices=Lod.VertexBuffers.PositionVertexBuffer;
    for(int32 I=0;I+2<Indices.Num();I+=3)
    {
        const FVector A=Transform.TransformPosition(FVector(Vertices.VertexPosition(Indices[I])));
        const FVector B=Transform.TransformPosition(FVector(Vertices.VertexPosition(Indices[I+1])));
        const FVector C=Transform.TransformPosition(FVector(Vertices.VertexPosition(Indices[I+2])));
        if(FVector::DistSquared(Point,FMath::ClosestPointOnTriangleToPoint(Point,A,B,C))<0.04)return true;
    }
    return false;
}
bool SceneryRenderedAt(const AEIMapActor* Map,const FVector& Point)
{
    TInlineComponentArray<UStaticMeshComponent*> Components;Map->GetComponents(Components);
    for(const UStaticMeshComponent* Component:Components)
    {
        if(!Component->IsRegistered() || !Component->IsVisible() || Component->bHiddenInGame)continue;
        if(const auto Instances=Cast<UInstancedStaticMeshComponent>(Component))
        {
            for(int32 I=0;I<Instances->GetInstanceCount();++I){FTransform At;if(Instances->GetInstanceTransform(I,At,true) && SceneryMeshContains(Instances->GetStaticMesh(),At,Point))return true;}
        }
        else if(SceneryMeshContains(Component->GetStaticMesh(),Component->GetComponentTransform(),Point))return true;
    }
    return false;
}
bool SceneryCollidesAt(UWorld* World,const FVector& Point)
{
    FHitResult Hit;FCollisionQueryParams Query(SCENE_QUERY_STAT(EISceneryOwnership),true);
    return World->LineTraceSingleByChannel(Hit,Point+FVector(0,0,20),Point-FVector(0,0,20),ECC_Visibility,Query);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISceneryOwnershipTest,"CursedLands.Development.Scenery.OwnershipProbe",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEISceneryOwnershipTest::RunTest(const FString& Parameters)
{
    const auto OriginalTuning=ei::play::tuning();
    ON_SCOPE_EXIT {ei::play::setTuning(OriginalTuning);};
    const auto SentinelTuning=FEITestTuningScope::Sentinel(OriginalTuning);
    ei::play::setTuning(SentinelTuning);
    const bool bFixturePassed=[&]() -> bool
    {
        FEITestTuningScope TuningScope;

    FString OraclePath,Text;
    if(!TestTrue(TEXT("explicit owned source oracle"),FParse::Value(FCommandLine::Get(),TEXT("EISceneryOracle="),OraclePath) && FFileHelper::LoadFileToString(Text,*OraclePath)))return false;
    TSharedPtr<FJsonObject> Oracle;
    if(!TestTrue(TEXT("source oracle JSON"),FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Oracle) && Oracle.IsValid()))return false;
    if(!TestTrue(TEXT("explicit oracle source identity"),Oracle->GetStringField(TEXT("source_map"))==TEXT("zone1dun2") && Oracle->GetNumberField(TEXT("source_nid"))==2240358 && Oracle->GetStringField(TEXT("source_template"))==TEXT("stbr6")))return false;
    const FString Root=Oracle->GetStringField(TEXT("root"));ei::GameData Game;std::string Error;
    if(!TestTrue(TEXT("immutable official LiA fixture opens"),Game.open(TCHAR_TO_UTF8(*Root),&Error) && Game.officialAstral))return false;
    const auto Bytes=Game.readFile("maps/zone1dun2.mob");
    if(!TestEqual(TEXT("source map fingerprint"),FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Bytes.begin(),Bytes.end())).c_str())),Oracle->GetStringField(TEXT("mob_sha256"))))return false;
    const auto Mob=ei::Mob::load(Bytes);ei::MobObject Lift;bool bFound=false;
    for(const auto& Object:Mob.objects)if(Object.nid==2240358 && Object.templ=="stbr6"){Lift=Object;bFound=true;break;}
    if(!TestTrue(TEXT("actual Catacombs figure record"),bFound))return false;
    const ei::Mob Fixture = MakeSceneryFixture(*Oracle, Lift, "WorldScript()");
    // Map geometry/images use FEIMapData::Game directly. No units or levers
    // are spawned here; the empty WorldScript needs no GI-owned data at all.
    // Keep this world detached from every playing GameInstance and assert
    // the existing instances' data contexts remain unchanged on every exit.
    struct FDataContext {TWeakObjectPtr<UEIGameDataSubsystem> Data;bool bOpen;FString Root,Campaign;const ei::GameData* Game;const ei::Database* Database;};
    TArray<FDataContext> Prior;
    if(GEngine)for(const auto& Context:GEngine->GetWorldContexts())if(Context.World())
        if(auto Data=UEIGameDataSubsystem::Get(Context.World()))
            Prior.Add({Data,Data->IsOpen(),Data->CampaignRoot(),Data->CampaignId(),&Data->Game(),Data->Game().db.get()});
    ON_SCOPE_EXIT
    {
        for(const auto& Before:Prior)if(auto Data=Before.Data.Get())
        {
            TestEqual(TEXT("prior GI open state preserved"),Data->IsOpen(),Before.bOpen);
            TestEqual(TEXT("prior GI root preserved"),Data->CampaignRoot(),Before.Root);
            TestEqual(TEXT("prior GI campaign preserved"),Data->CampaignId(),Before.Campaign);
            TestTrue(TEXT("prior GI data/cache identity preserved"),&Data->Game()==Before.Game && Data->Game().db.get()==Before.Database);
        }
        else AddError(TEXT("prior GI data subsystem disappeared during fixture"));
    };
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated physical world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetBegunPlay(true);TestTrue(TEXT("runtime static-mesh mutation guard active"),World->HasBegunPlay());
    ON_SCOPE_EXIT
    {
        const bool bEnded=World->EndPlay(EEndPlayReason::Quit);
        TestTrue(TEXT("runtime fixture routes EndPlay before world cleanup"),bEnded && !World->HasBegunPlay());
        World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    };
    if(!TestTrue(TEXT("fixture has no shared GameInstance"),World->GetGameInstance()==nullptr && UEIGameDataSubsystem::Get(World)==nullptr))return false;
    auto CreateMap=[&]()
    {
        auto Map=World->SpawnActor<AEIMapActor>();Map->bCollision=true;Map->bWind=false;
        Map->SceneryFactory=[Fixture]{return Fixture;};
        Map->TerrainFactory = SceneryFixtureTerrain;
        FString Failure;if(!Map->LoadMap(Root,TEXT("zone1dun2"),TEXT("zone1dun2"),false,false,Failure)){AddError(Failure);return static_cast<AEIMapActor*>(nullptr);}
        const auto Owned=Map->OwnedGameDataForTest();if(!TestNotNull(TEXT("actual map-owned resource context"),Owned))return static_cast<AEIMapActor*>(nullptr);
        bool bIdentity=TestTrue(TEXT("map-owned resource root matches oracle"),FPaths::IsSamePath(FString(UTF8_TO_TCHAR(Owned->root.c_str())),Root));
        bIdentity=TestTrue(TEXT("map-owned official LiA identity"),Owned->officialAstral)&&bIdentity;
        const auto MapBytes=Owned->readFile("maps/zone1dun2.mob");
        bIdentity=TestEqual(TEXT("map-owned source map fingerprint"),FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(MapBytes.begin(),MapBytes.end())).c_str())),Oracle->GetStringField(TEXT("mob_sha256")))&&bIdentity;
        const TSharedPtr<FJsonObject>* Resources=nullptr;
        if(!TestTrue(TEXT("source oracle pins figure resource bytes"),Oracle->TryGetObjectField(TEXT("figure_resources"),Resources) && Resources && Resources->IsValid() && !(*Resources)->Values.IsEmpty()))return static_cast<AEIMapActor*>(nullptr);
        for(const auto& Resource:(*Resources)->Values)
        {
            if(!TestTrue(TEXT("strict fixture figure resource name"),Resource.Key==TEXT("stbr6.mod") || Resource.Key==TEXT("stbr6.fig") || Resource.Key==TEXT("stbr6.bon")))return static_cast<AEIMapActor*>(nullptr);
            const auto Asset=Owned->figureArchive("stbr6").read(TCHAR_TO_UTF8(*Resource.Key));const auto Pinned=Resource.Value->AsObject();
            bIdentity=TestTrue(TEXT("map-owned figure resource is present"),!Asset.empty())&&bIdentity;
            bIdentity=TestEqual(TEXT("map-owned figure resource length"),double(Asset.size()),Pinned->GetNumberField(TEXT("bytes")))&&bIdentity;
            bIdentity=TestEqual(TEXT("map-owned figure resource fingerprint"),FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Asset.begin(),Asset.end())).c_str())),Pinned->GetStringField(TEXT("sha256")))&&bIdentity;
        }
        return bIdentity ? Map : static_cast<AEIMapActor*>(nullptr);
    };
    AEIMapActor* Map=CreateMap();if(!TestNotNull(TEXT("actual merged scene"),Map))return false;
    if(!TestTrue(TEXT("default merged path required"),Map->Stats.FindRef(TEXT("merged_meshes"))>0))return false;
    auto Script=World->GetSubsystem<UEIScriptSubsystem>();if(!TestNotNull(TEXT("actual script subsystem"),Script))return false;
    Script->Start(Map,{},{});Script->Tick(0.055f);FlushRenderingCommands();
    const auto States=Oracle->GetObjectField(TEXT("states"));const auto Initial=States->GetObjectField(TEXT("initial"));
    bool bReady=true;
    for(const auto& Pair:Initial->Values)
    {
        const FVector Point=SceneryProbePoint(Pair.Value->AsObject());
        bReady=TestTrue(TEXT("baseline rendered source triangle"),SceneryRenderedAt(Map,Point))&&bReady;
        bReady=TestTrue(TEXT("baseline complex collision"),SceneryCollidesAt(World,Point))&&bReady;
    }
    if(!bReady)return false;AddInfo(TEXT("SCENERY_FIXTURE_READY real stbr6, default merged geometry and collision"));
    const double BeforeOldFloor=Map->QuantizedHeightAtEI(20.25f,20.25f),BeforeNewFloor=Map->QuantizedHeightAtEI(44.25f,20.25f);
    Map->RejectSceneryBuildCountdownForTest=2; // reject source chunk after dynamic mesh preparation
    TestTrue(TEXT("fault-injected source operation dispatch"),Script->RunSnippet(TEXT("SetCP(GetObject(9001),44,20,2) GSSetVar(0,\"rejected_x\",GetX(GetObject(9001)))")));Script->Tick(.055f);FlushRenderingCommands();
    TestEqual(TEXT("failed preparation retains script metadata"),Script->Var("rejected_x"),20.f);
    TestTrue(TEXT("failed preparation does not enter scene memento"),Map->QuerySceneChanges().empty());
    TestEqual(TEXT("failed preparation retains old query floor"),Map->QuantizedHeightAtEI(20.25f,20.25f),BeforeOldFloor);
    TestEqual(TEXT("failed preparation retains new query floor"),Map->QuantizedHeightAtEI(44.25f,20.25f),BeforeNewFloor);
    TestEqual(TEXT("injected mesh preparation rejection was exercised"),Map->Stats.FindRef(TEXT("scenery_injected_build_failures")),1.0);
    for(const auto& Pair:Initial->Values){const auto Point=SceneryProbePoint(Pair.Value->AsObject());TestTrue(TEXT("failed preparation retains rendered source geometry"),SceneryRenderedAt(Map,Point));TestTrue(TEXT("failed preparation retains physical source geometry"),SceneryCollidesAt(World,Point));}
    auto CheckShadows=[&]()
    {
        for(const auto& Value:Oracle->GetArrayField(TEXT("shadow_probes"))){const auto Point=SceneryProbePoint(Value->AsObject());TestTrue(TEXT("unselected duplicate/zero record remains rendered"),SceneryRenderedAt(Map,Point));TestTrue(TEXT("unselected duplicate/zero record retains collision"),SceneryCollidesAt(World,Point));}
    };
    CheckShadows();
    TSharedPtr<FJsonObject> Previous=Initial;
    for(const auto& Value:Oracle->GetArrayField(TEXT("actions")))
    {
        const auto Action=Value->AsObject();const FString Label=Action->GetStringField(TEXT("label"));const int32 Nid=int32(Action->GetNumberField(TEXT("nid")));
        const bool bMove=Action->GetStringField(TEXT("op"))==TEXT("move");FString Statement;
        if(bMove){const auto& P=Action->GetArrayField(TEXT("position"));Statement=FString::Printf(TEXT("SetCP(GetObject(%d),%d,%d,%d)"),Nid,int32(P[0]->AsNumber()),int32(P[1]->AsNumber()),int32(P[2]->AsNumber()));}
        else Statement=FString::Printf(TEXT("RemoveObjectFromServer(GetObject(%d))"),Nid);
        TestTrue(TEXT("authored operation dispatch"),Script->RunSnippet(Statement));Script->Tick(0.055f);FlushRenderingCommands();
        const auto Current=States->GetObjectField(Label);
        const FVector Old=SceneryProbePoint(Previous->GetObjectField(FString::FromInt(Nid)));
        TestFalse(*FString::Printf(TEXT("%s old render triangles removed"),*Label),SceneryRenderedAt(Map,Old));
        TestFalse(*FString::Printf(TEXT("%s old collision removed"),*Label),SceneryCollidesAt(World,Old));
        for(const auto& Pair:Current->Values)
        {
            const auto Row=Pair.Value->AsObject();const FVector Point=SceneryProbePoint(Row);const bool bPresent=Row->GetBoolField(TEXT("present"));
            TestEqual(*FString::Printf(TEXT("%s %s render ownership"),*Label,*Pair.Key),SceneryRenderedAt(Map,Point),bPresent);
            TestEqual(*FString::Printf(TEXT("%s %s collision ownership"),*Label,*Pair.Key),SceneryCollidesAt(World,Point),bPresent);
        }
        CheckShadows();Previous=Current;
    }
    TestEqual(TEXT("one-time promotion builds three rigid owners"),Map->Stats.FindRef(TEXT("scenery_dynamic_builds")),3.0);
    TestEqual(TEXT("three sequential initial chunk replacements"),Map->Stats.FindRef(TEXT("scenery_chunk_rebuilds")),3.0);
    TestEqual(TEXT("reuse moves existing rigid component"),Map->Stats.FindRef(TEXT("scenery_transform_updates")),1.0);
    const double BeforeMoves=Map->Stats.FindRef(TEXT("scenery_mutations"));
    const double BeforeQuery=Map->Stats.FindRef(TEXT("quantized_object_refreshes"));
    for(int32 I=0;I<3;++I){TestTrue(TEXT("same-position source operation"),Script->RunSnippet(TEXT("SetCP(GetObject(9003),32,44,2)")));Script->Tick(.055f);}
    TestEqual(TEXT("same-position operations do not rebuild or invalidate"),Map->Stats.FindRef(TEXT("scenery_mutations")),BeforeMoves);
    TestEqual(TEXT("same-position operations do not rerasterize query floors"),Map->Stats.FindRef(TEXT("quantized_object_refreshes")),BeforeQuery);
    const double RigidStart=FPlatformTime::Seconds();
    for(int32 I=0;I<1000;++I){TestTrue(TEXT("frequent rigid SetCP"),Script->RunSnippet(I%2?TEXT("SetCP(GetObject(9003),32,44,2)"):TEXT("SetCP(GetObject(9003),32.01,44,2)")));Script->Tick(.055f);}
    FlushRenderingCommands();
    TestEqual(TEXT("frequent rigid SetCP never re-cooks source chunks"),Map->Stats.FindRef(TEXT("scenery_chunk_rebuilds")),3.0);
    TestEqual(TEXT("frequent rigid SetCP never re-cooks promoted meshes"),Map->Stats.FindRef(TEXT("scenery_dynamic_builds")),3.0);
    TestEqual(TEXT("frequent rigid SetCP updates retained transforms"),Map->Stats.FindRef(TEXT("scenery_transform_updates")),1001.0);
    AddInfo(FString::Printf(TEXT("SCENERY_RIGID_SAMPLE calls1000 snippetAndTickMs%.3f ownershipTotalMs%.3f ownershipMaxMs%.3f"),(FPlatformTime::Seconds()-RigidStart)*1000,Map->Stats.FindRef(TEXT("scenery_mutation_ms")),Map->Stats.FindRef(TEXT("scenery_mutation_max_ms"))));
    const double ShadowFloor=Map->QuantizedHeightAtEI(20.25f,54.25f),LastFloor=Map->QuantizedHeightAtEI(44.25f,54.25f);
    TestTrue(TEXT("duplicate floor fixtures start independently"),ShadowFloor>0 && LastFloor>0);
    TestTrue(TEXT("duplicate NID selects the last source record"),Script->RunSnippet(TEXT("SetCP(GetObject(9004),32,54,2) GSSetVar(0,\"alias_x\",GetX(GetObject(9004)))")));Script->Tick(.055f);FlushRenderingCommands();
    TestEqual(TEXT("duplicate script metadata follows selected record"),Script->Var("alias_x"),32.f);
    TestEqual(TEXT("unselected duplicate floor remains"),Map->QuantizedHeightAtEI(20.25f,54.25f),ShadowFloor);
    TestEqual(TEXT("selected duplicate old floor removed"),Map->QuantizedHeightAtEI(44.25f,54.25f),0.0);
    TestEqual(TEXT("selected duplicate new floor present"),Map->QuantizedHeightAtEI(32.25f,54.25f),LastFloor);
    const auto Alias=Oracle->GetArrayField(TEXT("alias_actions"))[0]->AsObject();Previous=States->GetObjectField(Alias->GetStringField(TEXT("label")));
    for(const auto& Pair:Previous->Values){const auto Row=Pair.Value->AsObject();const auto Point=SceneryProbePoint(Row);TestEqual(TEXT("last-record alias render ownership"),SceneryRenderedAt(Map,Point),Row->GetBoolField(TEXT("present")));TestEqual(TEXT("last-record alias collision ownership"),SceneryCollidesAt(World,Point),Row->GetBoolField(TEXT("present")));}
    TestFalse(TEXT("selected duplicate old render removed"),SceneryRenderedAt(Map,SceneryProbePoint(States->GetObjectField(TEXT("reuseC"))->GetObjectField(TEXT("9004")))));
    CheckShadows();
    UEISaveGame* Save=NewObject<UEISaveGame>();Script->SaveThreads(*Save);TArray<uint8> Saved;
    if(!TestTrue(TEXT("actual scene SaveGame memory roundtrip"),UGameplayStatics::SaveGameToMemory(Save,Saved)))return false;
    for(const auto& Object:Save->ScriptSceneObjects)TestTrue(TEXT("scene saves retain public NIDs, never engine/private indices"),Object.Nid>0);
    auto Loaded=Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Saved));if(!TestNotNull(TEXT("scene snapshot reload"),Loaded))return false;
    // Audit 2026-11-10 P2: a scenery replay that fails leaves no saved VM; the load must learn of it.
    Map->Destroy();Map=CreateMap();if(!TestNotNull(TEXT("fresh map for a failed replay"),Map))return false;
    Map->RejectSceneryBuildCountdownForTest=2;Script->Start(Map,{},{});
    TestFalse(TEXT("a failed scenery replay fails the restore"),Script->RestoreThreads(*Loaded));
    TestTrue(TEXT("the failed scenery replay is reported to the load"),Script->SceneRestoreFailed());
    Map->Destroy();Map=CreateMap();if(!TestNotNull(TEXT("fresh render/collision bindings"),Map))return false;
    Script->Start(Map,{},{});Script->RestoreThreads(*Loaded);FlushRenderingCommands();
    TestFalse(TEXT("a whole replay is no failure"),Script->SceneRestoreFailed());
    for(const auto& Pair:Previous->Values)
    {
        const auto Row=Pair.Value->AsObject();const FVector Point=SceneryProbePoint(Row);const bool bPresent=Row->GetBoolField(TEXT("present"));
        TestEqual(TEXT("rebuilt render ownership restored by NID"),SceneryRenderedAt(Map,Point),bPresent);
        TestEqual(TEXT("rebuilt collision ownership restored by NID"),SceneryCollidesAt(World,Point),bPresent);
    }
    CheckShadows();TestEqual(TEXT("restored duplicate shadow floor"),Map->QuantizedHeightAtEI(20.25f,54.25f),ShadowFloor);TestEqual(TEXT("restored selected duplicate floor"),Map->QuantizedHeightAtEI(32.25f,54.25f),LastFloor);
    return true;
    }();
    const bool bTuningPreserved=TestTrue(TEXT("loaded fixture restores complete process-global tuning including vector state"),FEITestTuningScope::Equal(ei::play::tuning(),SentinelTuning));
    return bFixturePassed && bTuningPreserved;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSceneryRevisitTest, "CursedLands.Campaign.Travel.SceneryRestore",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSceneryRevisitTest::RunTest(const FString& Parameters)
{
    FEITestTuningScope TuningScope;
    FString OraclePath, Text;
    TSharedPtr<FJsonObject> Oracle;
    if (!TestTrue(TEXT("owned scenery oracle"), FParse::Value(FCommandLine::Get(), TEXT("EISceneryOracle="), OraclePath) &&
        FFileHelper::LoadFileToString(Text, *OraclePath) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Oracle) &&
        Oracle.IsValid())) return false;
    const FString Root = Oracle->GetStringField(TEXT("root"));
    ei::GameData Game;
    std::string OpenError;
    if (!TestTrue(TEXT("official Lost in Astral data"), Game.open(TCHAR_TO_UTF8(*Root), &OpenError) && Game.officialAstral)) return false;
    const auto Mob = ei::Mob::load(Game.readFile("maps/zone1dun2.mob"));
    const auto Lift = std::find_if(Mob.objects.begin(), Mob.objects.end(), [](const auto& Object) { return Object.nid == 2240358 && Object.templ == "stbr6"; });
    if (!TestTrue(TEXT("authored Catacombs prop"), Lift != Mob.objects.end())) return false;

    const auto Fixture = MakeSceneryFixture(*Oracle, *Lift,
        R"(WorldScript(GSSetVar(0,"fresh_start",1) Sleep(200) GSSetVar(0,"resumed",1)))");
    const auto States = Oracle->GetObjectField(TEXT("states"));
    const FVector OldProbe = SceneryProbePoint(States->GetObjectField(TEXT("initial"))->GetObjectField(TEXT("9001")));
    const FVector MovedProbe = SceneryProbePoint(States->GetObjectField(TEXT("moveA"))->GetObjectField(TEXT("9001")));

    UGameInstance* Instance = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            Instance = Existing->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("native game instance"), Instance)) return false;
    UWorld* OriginalWorld = Instance->GetWorld();
    if (!TestNotNull(TEXT("playing world"), OriginalWorld)) return false;
    UPackage* Package = OriginalWorld->GetOutermost();
    auto* Session = Instance->GetSubsystem<UEICoopSessionSubsystem>();
    if (!TestTrue(TEXT("unused session and valid recovery map package"),
        Session && !Session->Authority && FPackageName::DoesPackageExist(Package->GetName()))) return false;
    const bool bPackageWasDirty = Package->IsDirty();
    const FName WorldName(*(TEXT("SceneryRevisit_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, WorldName, Package, true, ERHIFeatureLevel::Num, &Init);
    Package->SetDirtyFlag(bPackageWasDirty);
    if (!TestNotNull(TEXT("isolated native fixture world"), World)) return false;
    ON_SCOPE_EXIT
    {
        Session->Authority.Reset();
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        if (GEngine->GetWorldContextFromWorld(World)) GEngine->DestroyWorldContext(World);
        Package->SetDirtyFlag(bPackageWasDirty);
        TestTrue(TEXT("playing instance kept its original world"), Instance->GetWorld() == OriginalWorld);
    };
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetBegunPlay(true);
    auto* Script = UEIScriptSubsystem::Get(World);
    if (!TestNotNull(TEXT("native world script subsystem"), Script)) return false;
    auto BuildMap = [&]() -> AEIMapActor*
    {
        auto* Map = World->SpawnActor<AEIMapActor>();
        if (!TestNotNull(TEXT("revisit scenery actor"), Map)) return nullptr;
        Map->bCollision = true;
        Map->bWind = false;
        Map->SceneryFactory = [&Fixture] { return Fixture; };
        Map->TerrainFactory = SceneryFixtureTerrain;
        FString Error;
        if (!Map->LoadMap(Root, TEXT("zone1dun2"), TEXT("zone1dun2"), false, false, Error))
        {
            AddError(Error);
            return nullptr;
        }
        return Map;
    };

    auto* Map = BuildMap();
    if (!Map || !TestTrue(TEXT("initial script"), Script->Start(Map, {}, {}))) return false;
    const double BaseHeight = Map->QuantizedHeightAtEI(20.25f, 20.25f);
    if (!TestTrue(TEXT("initial prop contributes to height queries"), BaseHeight > 0)) return false;
    if (!TestTrue(TEXT("move the prop before leaving"), Script->RunSnippet(TEXT("SetCP(GetObject(9001),44,20,2)")))) return false;
    Script->Tick(.055f);

    auto* Campaign = NewObject<UEICampaignSubsystem>(Instance);
    const FString Source = TEXT("gz1g"), Destination = TEXT("gz1d2");
    if (!TestTrue(TEXT("isolated campaign"), Campaign->SelectCampaign(TEXT("lost_in_astral")))) return false;
    auto* Save = NewObject<UEISaveGame>();
    Save->CampaignId = Campaign->CampaignId();
    Save->Zone = Destination;
    Save->ScriptVars.Add(TEXT("fresh_start"), 9);
    Script->SaveThreads(*Save);
    if (!TestTrue(TEXT("saved moved prop and suspended VM"), Save->ScriptSceneObjects.Num() == 1 &&
        Save->ScriptThreads.Num() == 1 && Save->ScriptThreads[0].bSleeping && !Save->ScriptThreads[0].Frames.IsEmpty())) return false;
    auto* TripSave = NewObject<UEISaveGame>();
    TripSave->CampaignId = Save->CampaignId;
    Campaign->StoreZone(Destination, Save);
    if (!TestTrue(TEXT("native zone handoff is accepted"), Campaign->BeginTravel(Source, Destination, 1, TripSave))) return false;
    FString From, To;
    int32 Entrance = 0;
    UEISaveGame* Party = nullptr;
    if (!TestTrue(TEXT("arrive at stored destination"), Campaign->TakeTravel(From, To, Entrance, Party) &&
        From == Source && To == Destination && Entrance == 1 && Party)) return false;
    TArray<FEISavedZone> Before;
    Campaign->SaveZones(Before, {});
    TMap<FString, TArray<uint8>> ZoneBytes;
    for (const auto& Zone : Before) ZoneBytes.Add(Zone.Id, Zone.Bytes);
    if (!TestEqual(TEXT("source and destination snapshots present"), ZoneBytes.Num(), 2)) return false;

    auto Prepare = [&](AEIPlayGameMode& Mode, bool bArrival, bool bFail)
    {
        Map->Destroy();
        Map = BuildMap();
        if (!Map) return false;
        Mode.Map = Map;
        Mode.LoadedSave = Campaign->StoredZone(To);
        Mode.CurrentZone = To;
        Mode.bArrival = bArrival;
        if (!Mode.LoadedSave || !Script->Start(Map, {}, {})) return false;
        if (bFail) Map->RejectSceneryBuildCountdownForTest = 2;
        return true;
    };
    auto CheckRejection = [&](AEIPlayGameMode& Mode, const FString& LoadSlot)
    {
        auto* Context = GEngine->GetWorldContextFromWorld(World);
        TestFalse(TEXT("native campaign restore rejects partial scene"), Mode.RestoreSavedCampaignScript(*Script, LoadSlot));
        TestTrue(TEXT("failure has queued localized menu recovery"), Context->TravelURL.Contains(TEXT("game=menu?EISaveUnreadable=1")));
        TestEqual(TEXT("second mesh failed in physical scenery replay"), Map->Stats.FindRef(TEXT("scenery_injected_build_failures")), 1.0);
        const double BeforeHours = Script->GameHours;
        Script->Tick(.2f);
        Mode.Tick(.2f);
        TestEqual(TEXT("rejected destination clock remains frozen"), Script->GameHours, BeforeHours);
        TestFalse(TEXT("VM remains dormant while menu recovery is pending"), Script->HasStarted());
        TestEqual(TEXT("fresh WorldScript cannot overwrite saved variables"), Script->Var("fresh_start"), 9.f);
        FlushRenderingCommands();
        TestTrue(TEXT("failed replay retains authored prop render and collision"),
            SceneryRenderedAt(Map, OldProbe) && SceneryCollidesAt(World, OldProbe));
        TestFalse(TEXT("failed replay does not install the moved prop"),
            SceneryRenderedAt(Map, MovedProbe) || SceneryCollidesAt(World, MovedProbe));
        TestEqual(TEXT("authored source prop retains its query height"), Map->QuantizedHeightAtEI(20.25f, 20.25f), BaseHeight);
        TestEqual(TEXT("rejected world cannot enter autosave frame loop"), Mode.PlayFrames, 0);
        TestEqual(TEXT("rejected world never enters absence catch-up"), Mode.AbsenceTicksRun, 0);
        Context->TravelURL.Reset();
    };

    auto* Explicit = World->SpawnActor<AEIPlayGameMode>();
    if (!Explicit || !Prepare(*Explicit, false, true)) return false;
    CheckRejection(*Explicit, TEXT("explicit-control"));

    World->SetGameInstance(Instance);
    auto* Revisit = World->SpawnActor<AEICoopSessionPlayGameMode>();
    if (!Revisit || !Prepare(*Revisit, true, true)) return false;
    auto Authority = MakeShared<FEICoopSessionAuthority>();
    Authority->World = World;
    Authority->WorldToken = TEXT("scenery-revisit");
    const uint64 DestinationWorld = EICoopWorldKey(World);
    const uint64 SourceWorld = DestinationWorld + 1000;
    if (!TestTrue(TEXT("destination already adopted its actual co-op lease"), Authority->WorldLease.begin(SourceWorld, 1) &&
        Authority->WorldLease.adopt(1, SourceWorld, DestinationWorld))) return false;
    Session->Authority = Authority;
    CheckRejection(*Revisit, {});
    TestTrue(TEXT("adopted co-op lease fails before gameplay publication"), Session->WorldPhase() == EEICoopSessionWorldPhase::Failed &&
        Authority->WorldToken.IsEmpty() && !Authority->Gameplay);
    Session->Authority.Reset();

    auto* Success = World->SpawnActor<AEIPlayGameMode>();
    if (!Success || !Prepare(*Success, true, false)) return false;
    TestTrue(TEXT("same native revisit can restore the scene and VM"), Success->RestoreSavedCampaignScript(*Script, {}));
    TestTrue(TEXT("successful saved VM is already started"), Script->HasStarted());
    TestEqual(TEXT("successful restore keeps saved variables"), Script->Var("fresh_start"), 9.f);
    FlushRenderingCommands();
    TestFalse(TEXT("successful replay vacates authored render and collision"),
        SceneryRenderedAt(Map, OldProbe) || SceneryCollidesAt(World, OldProbe));
    TestTrue(TEXT("successful replay restores moved prop render and collision"),
        SceneryRenderedAt(Map, MovedProbe) && SceneryCollidesAt(World, MovedProbe));
    TestEqual(TEXT("saved prop vacated authored height query"), Map->QuantizedHeightAtEI(20.25f, 20.25f), 0.0);
    TestEqual(TEXT("saved prop contributes at moved location"), Map->QuantizedHeightAtEI(44.25f, 20.25f), BaseHeight);
    auto* Restored = NewObject<UEISaveGame>();
    Script->SaveThreads(*Restored);
    if (TestEqual(TEXT("saved and restored suspended thread counts"), Restored->ScriptThreads.Num(), Save->ScriptThreads.Num()))
    {
        const auto& Expected = Save->ScriptThreads[0];
        const auto& Actual = Restored->ScriptThreads[0];
        TestEqual(TEXT("saved sleep time restored"), Actual.SleepTicks, Expected.SleepTicks);
        if (TestEqual(TEXT("saved VM stack depth restored"), Actual.Frames.Num(), Expected.Frames.Num()))
            for (int32 I = 0; I < Expected.Frames.Num(); ++I)
                TestEqual(TEXT("saved instruction counter restored"), Actual.Frames[I].I, Expected.Frames[I].I);
    }
    TArray<FEISavedZone> After;
    Campaign->SaveZones(After, {});
    TestEqual(TEXT("both stored snapshots remain"), After.Num(), ZoneBytes.Num());
    for (const auto& Zone : After)
        TestTrue(TEXT("stored snapshot remains byte-identical"), ZoneBytes.FindRef(Zone.Id) == Zone.Bytes);
    return true;
}
#endif
