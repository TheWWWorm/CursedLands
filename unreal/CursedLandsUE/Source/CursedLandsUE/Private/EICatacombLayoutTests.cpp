// Actual authored-map baseline for the still-unported Godot CatacombLift.
// Separate from the synthetic rigid-scene ownership proof. Expected to fail
// after readiness on the stock17b source; no production workaround is present.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIMapActor.h"
#include "EITestTuningScope.h"
#include "EILever.h"
#include "EIGameData.h"
#include "EIFormats_astralscript.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshResources.h"

namespace {
ei::Vec3 CatacombVector(const TArray<TSharedPtr<FJsonValue>>& Row){return {float(Row[0]->AsNumber()),float(Row[1]->AsNumber()),float(Row[2]->AsNumber())};}
bool CatacombNear(const ei::Vec3& Actual,const TArray<TSharedPtr<FJsonValue>>& Row)
{return FMath::Abs(double(Actual.x)-Row[0]->AsNumber())<.00001 && FMath::Abs(double(Actual.y)-Row[1]->AsNumber())<.00001 && FMath::Abs(double(Actual.z)-Row[2]->AsNumber())<.00001;}
const ei::MobObject* CatacombObject(const ei::Mob& Mob,int64 Nid){for(const auto& Object:Mob.objects)if(int64(Object.nid)==Nid)return &Object;return nullptr;}
bool CatacombTriangle(const FVector& Point,const FVector& A,const FVector& B,const FVector& C)
{return FVector::DistSquared(Point,FMath::ClosestPointOnTriangleToPoint(Point,A,B,C))<.04;}
bool CatacombMeshPoint(const UStaticMesh* Mesh,const FTransform& At,const FVector& Point)
{
    if(!Mesh || !Mesh->bAllowCPUAccess || !Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.IsEmpty())return false;
    const auto& Lod=Mesh->GetRenderData()->LODResources[0];const auto Ids=Lod.IndexBuffer.GetArrayView();const auto& V=Lod.VertexBuffers.PositionVertexBuffer;
    for(int32 I=0;I+2<Ids.Num();I+=3)if(CatacombTriangle(Point,At.TransformPosition(FVector(V.VertexPosition(Ids[I]))),At.TransformPosition(FVector(V.VertexPosition(Ids[I+1]))),At.TransformPosition(FVector(V.VertexPosition(Ids[I+2])))))return true;
    return false;
}
bool CatacombVisualPoint(const AEIMapActor* Map,const FVector& Point)
{
    TInlineComponentArray<UStaticMeshComponent*> Static;Map->GetComponents(Static);
    for(const auto C:Static)if(C->IsRegistered() && C->IsVisible() && !C->bHiddenInGame)
    {
        if(const auto Instances=Cast<UInstancedStaticMeshComponent>(C)){for(int32 I=0;I<Instances->GetInstanceCount();++I){FTransform At;if(Instances->GetInstanceTransform(I,At,true) && CatacombMeshPoint(Instances->GetStaticMesh(),At,Point))return true;}}
        else if(CatacombMeshPoint(C->GetStaticMesh(),C->GetComponentTransform(),Point))return true;
    }
    for(const auto& Pair:Map->AllLevers())if(Pair.Value)
    {
        TInlineComponentArray<UProceduralMeshComponent*> Parts;Pair.Value->GetComponents(Parts);
        for(const auto Part:Parts)if(Part->IsRegistered() && Part->IsVisible() && !Part->bHiddenInGame)
            for(int32 K=0;K<Part->GetNumSections();++K)if(const auto Section=Part->GetProcMeshSection(K))
                for(int32 I=0;I+2<Section->ProcIndexBuffer.Num();I+=3)
                {const auto& Ids=Section->ProcIndexBuffer;const auto& Vertices=Section->ProcVertexBuffer;const auto& At=Part->GetComponentTransform();if(CatacombTriangle(Point,At.TransformPosition(Vertices[Ids[I]].Position),At.TransformPosition(Vertices[Ids[I+1]].Position),At.TransformPosition(Vertices[Ids[I+2]].Position)))return true;}
    }
    return false;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICatacombLayoutTest,"CursedLands.Development.Scenery.AuthoredCatacombLayout",
    (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEICatacombLayoutTest::RunTest(const FString& Parameters)
{
    const auto OriginalTuning=ei::play::tuning();
    ON_SCOPE_EXIT {ei::play::setTuning(OriginalTuning);};
    const auto SentinelTuning=FEITestTuningScope::Sentinel(OriginalTuning);
    ei::play::setTuning(SentinelTuning);
    const bool bFixturePassed=[&]() -> bool
    {
        FEITestTuningScope TuningScope;

    FString Path,Text;if(!TestTrue(TEXT("explicit owned CatacombLift oracle"),FParse::Value(FCommandLine::Get(),TEXT("EICatacombLayoutOracle="),Path) && FFileHelper::LoadFileToString(Text,*Path)))return false;
    TSharedPtr<FJsonObject> Oracle;if(!TestTrue(TEXT("actual source oracle JSON"),FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Oracle) && Oracle))return false;
    if(!TestTrue(TEXT("source oracle actually headless CPU"),Oracle->GetStringField(TEXT("display_server"))==TEXT("headless") && !Oracle->GetBoolField(TEXT("rendering_device_present")) && Oracle->GetStringField(TEXT("map"))==TEXT("zone1dun2")))return false;
    const FString Root=Oracle->GetStringField(TEXT("root"));ei::GameData Game;std::string Error;
    if(!TestTrue(TEXT("official actual LiA data"),Game.open(TCHAR_TO_UTF8(*Root),&Error) && Game.officialAstral))return false;
    const auto Raw=Game.readFile("maps/zone1dun2.mob"),Mpr=Game.readFile("maps/zone1dun2.mpr");
    if(!TestEqual(TEXT("actual MOB fingerprint"),FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Raw.begin(),Raw.end())).c_str())),Oracle->GetStringField(TEXT("mob_sha256"))))return false;
    if(!TestEqual(TEXT("actual terrain archive fingerprint"),FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Mpr.begin(),Mpr.end())).c_str())),Oracle->GetStringField(TEXT("mpr_sha256"))))return false;
    const auto RawMob=ei::Mob::load(Raw);bool Ready=TestEqual(TEXT("22 source layout records"),Oracle->GetArrayField(TEXT("before")).Num(),22);
    for(const auto& Value:Oracle->GetArrayField(TEXT("before")))
    {
        const auto Row=Value->AsObject();const auto Object=CatacombObject(RawMob,int64(Row->GetNumberField(TEXT("nid"))));
        Ready=TestTrue(TEXT("raw actual record agrees with source"),Object && Object->kind==TCHAR_TO_UTF8(*Row->GetStringField(TEXT("kind"))) && Object->templ==TCHAR_TO_UTF8(*Row->GetStringField(TEXT("template"))) && CatacombNear(Object->position,Row->GetArrayField(TEXT("position"))) && CatacombNear(Object->complexion,Row->GetArrayField(TEXT("complexion"))))&&Ready;
    }
    if(!Ready)return false;
    struct FPrior {TWeakObjectPtr<UEIGameDataSubsystem> Data;FString Root,Id;const ei::GameData* Game;const ei::Database* Db;};TArray<FPrior> Prior;
    for(const auto& Context:GEngine->GetWorldContexts())if(Context.World())if(auto Data=UEIGameDataSubsystem::Get(Context.World()))Prior.Add({Data,Data->CampaignRoot(),Data->CampaignId(),&Data->Game(),Data->Game().db.get()});
    ON_SCOPE_EXIT {for(const auto& Before:Prior)if(auto Data=Before.Data.Get()){TestEqual(TEXT("prior GI root unchanged"),Data->CampaignRoot(),Before.Root);TestEqual(TEXT("prior GI campaign unchanged"),Data->CampaignId(),Before.Id);TestTrue(TEXT("prior GI cache identity unchanged"),&Data->Game()==Before.Game && Data->Game().db.get()==Before.Db);}else AddError(TEXT("prior GI disappeared"));};
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);if(!TestNotNull(TEXT("isolated actual map world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);World->SetBegunPlay(true);
    ON_SCOPE_EXIT {TestTrue(TEXT("actual fixture EndPlay"),World->EndPlay(EEndPlayReason::Quit));World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    if(!TestTrue(TEXT("actual fixture has no shared GI"),World->GetGameInstance()==nullptr && UEIGameDataSubsystem::Get(World)==nullptr))return false;
    auto Map=World->SpawnActor<AEIMapActor>();Map->bWind=false;Map->bCollision=true;FString Failure;
    if(!TestTrue(TEXT("normal actual full map load"),Map->LoadMap(Root,TEXT("zone1dun2"),TEXT("zone1dun2"),false,false,Failure)))return false;
    const auto Owned=Map->OwnedGameDataForTest();if(!TestTrue(TEXT("actual map-owned official root"),Owned && Owned->officialAstral && FPaths::IsSamePath(UTF8_TO_TCHAR(Owned->root.c_str()),Root)))return false;
    for(const auto& Pair:Oracle->GetObjectField(TEXT("figure_resources"))->Values)
    {
        const FString Name(Pair.Key);if(!TestTrue(TEXT("source resource basename only"),FPaths::GetCleanFilename(Name)==Name))return false;
        const auto Asset=Owned->figureArchive(TCHAR_TO_UTF8(*FPaths::GetBaseFilename(Name))).read(TCHAR_TO_UTF8(*Name));
        if(!TestEqual(TEXT("actual map-owned figure bytes"),FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Asset.begin(),Asset.end())).c_str())),Pair.Value->AsObject()->GetStringField(TEXT("sha256"))))return false;
    }
    const auto Mob=Map->MobData();if(!TestNotNull(TEXT("actual loaded MobData"),Mob))return false;
    if(!TestTrue(TEXT("normal merged scenery path"),Map->Stats.FindRef(TEXT("merged_meshes"))>0))return false;
    for(const auto& Value:Oracle->GetArrayField(TEXT("before")))if(!TestNotNull(TEXT("actual loaded layout NID exists"),CatacombObject(*Mob,int64(Value->AsObject()->GetNumberField(TEXT("nid"))))))return false;
    AddInfo(TEXT("CATACOMB_LAYOUT_FIXTURE_READY actual full zone1dun2, 22 original records, owned official sources"));
    for(const auto& Value:Oracle->GetArrayField(TEXT("after")))
    {
        const auto Row=Value->AsObject();const int64 Nid=int64(Row->GetNumberField(TEXT("nid")));const auto Object=CatacombObject(*Mob,Nid);
        TestTrue(*FString::Printf(TEXT("%lld authored layout position"),Nid),CatacombNear(Object->position,Row->GetArrayField(TEXT("position"))));
        TestTrue(*FString::Printf(TEXT("%lld authored layout complexion"),Nid),CatacombNear(Object->complexion,Row->GetArrayField(TEXT("complexion"))));
        if(auto Lever=Map->FindLever(Nid))
        {const auto& P=Row->GetArrayField(TEXT("position"));const FVector Expected(P[0]->AsNumber()*100,-P[1]->AsNumber()*100,Row->GetNumberField(TEXT("world_z"))*100);TestTrue(*FString::Printf(TEXT("%lld actual lever actor pose"),Nid),Lever->GetActorLocation().Equals(Expected,.02));}
    }
    int32 Probes=0;const auto& Bounds=Oracle->GetObjectField(TEXT("before_mesh"))->GetArrayField(TEXT("godot_bounds"));const double Low=Bounds[0]->AsArray()[0]->AsNumber(),High=Bounds[1]->AsArray()[0]->AsNumber();
    for(const auto& Value:Oracle->GetObjectField(TEXT("after_mesh"))->GetArrayField(TEXT("top_triangle_centres_ei")))
    {const auto& P=Value->AsArray();if(P[0]->AsNumber()>=Low-.01 && P[0]->AsNumber()<=High+.01)continue;++Probes;TestTrue(TEXT("widened deck has actual CPU visual triangle"),CatacombVisualPoint(Map,FVector(P[0]->AsNumber()*100,-P[1]->AsNumber()*100,P[2]->AsNumber()*100)));}
    TestTrue(TEXT("actual source provides expanded deck probes"),Probes>0);
    for(const auto& Value:Oracle->GetArrayField(TEXT("after_query_samples")))
    {const auto& P=Value->AsArray();TestTrue(TEXT("actual authored widened floor query"),FMath::Abs(Map->QuantizedHeightAtEI(float(P[0]->AsNumber()),float(P[1]->AsNumber()))-P[2]->AsNumber())<.0000001);}
    // Existing public restoration API: old positions and already migrated
    // positions must agree with the actual Godot conversion, including a
    // second replay. No speculative production API is needed for the baseline.
    for(const auto& Value:Oracle->GetArrayField(TEXT("conversions")))
    {
        const auto Row=Value->AsObject();const int64 Nid=int64(Row->GetNumberField(TEXT("nid")));ei::navheight::ObjectChange Change;Change.nid=Nid;Change.position=CatacombVector(Row->GetArrayField(TEXT("input")));
        TestTrue(TEXT("old/new/custom scene position restoration accepted"),Map->RestoreQuerySceneChanges({Change}));
        bool Found=false;for(const auto& Saved:Map->QuerySceneChanges())if(Saved.nid==Nid){Found=true;TestTrue(TEXT("saved switch coordinates migrate as source once"),Saved.position && CatacombNear(*Saved.position,Row->GetArrayField(TEXT("output"))));Change=Saved;}
        TestTrue(TEXT("public NID memento present"),Found);TestTrue(TEXT("second scene restoration accepted"),Map->RestoreQuerySceneChanges({Change}));
        for(const auto& Saved:Map->QuerySceneChanges())if(Saved.nid==Nid)TestTrue(TEXT("second replay does not drift migrated switch"),Saved.position && CatacombNear(*Saved.position,Row->GetArrayField(TEXT("twice"))));
    }
    return true;
    }();
    const bool bTuningPreserved=TestTrue(TEXT("loaded fixture restores complete process-global tuning including vector state"),FEITestTuningScope::Equal(ei::play::tuning(),SentinelTuning));
    return bFixturePassed && bTuningPreserved;
}
#endif
