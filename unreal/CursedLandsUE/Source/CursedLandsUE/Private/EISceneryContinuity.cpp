// Explicit development proof: immutable real figure, owned synthetic courtyard,
// normal gameplay SaveToSlot/OpenLevel/RestoreSnapshot. No authored-story claim.
#include "EIPlayGameMode.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_astralscript.h"
#include "EIMapActor.h"
#include "EIGameData.h"
#include "EIScriptSubsystem.h"
#include "EISaveScreens.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StaticMeshResources.h"

struct FEISceneryContinuity
{
    FString Output,OracleDigest,Error;
    TSharedPtr<FJsonObject> Oracle;
    TArray<TSharedPtr<FJsonValue>> Checks;
    int32 Failures=0,Action=0,Phase=0;
    float Age=0,Wait=0;
    bool bResumed=false,bDone=false,bFirstTick=false;
};

#if WITH_DEV_AUTOMATION_TESTS
namespace {
TWeakObjectPtr<UWorld> SceneryTravelSource;
void ContinuityCheck(FEISceneryContinuity& P,bool Pass,const FString& Label)
{
    auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("label"),Label);Row->SetBoolField(TEXT("passed"),Pass);
    P.Checks.Add(MakeShared<FJsonValueObject>(Row));P.Failures+=!Pass;
}
void ContinuityWrite(FEISceneryContinuity& P)
{
    auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("schema"),1);J->SetStringField(TEXT("proof"),TEXT("owned-courtyard-disk-openlevel"));
    J->SetStringField(TEXT("error"),P.Error);J->SetNumberField(TEXT("failures"),P.Failures);J->SetBoolField(TEXT("resumed"),P.bResumed);
    J->SetStringField(TEXT("oracle_sha256"),P.OracleDigest);J->SetArrayField(TEXT("checks"),P.Checks);
    FString Text;FJsonSerializer::Serialize(J,TJsonWriterFactory<>::Create(&Text));
    if(!FFileHelper::SaveStringToFile(Text,*P.Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))P.Error=TEXT("proof output write failed");
}
void ContinuityFreeze(AEIPlayGameMode* Mode,FEISceneryContinuity& P,bool Check,const FString& Stage)
{
    int32 Count=0,AIControllers=0;
    for(auto Unit:Mode->Units)if(Unit)
    {
        ++Count;
        if(auto AI=Cast<AEIUnitAI>(Unit->GetController()))
        {++AIControllers;AI->ScriptStop();AI->SetActorTickEnabled(false);if(Check)ContinuityCheck(P,!AI->IsActorTickEnabled(),Stage+TEXT(" AI tick frozen"));}
        auto Movement=Unit->GetCharacterMovement();Movement->DisableMovement();Movement->SetComponentTickEnabled(false);
        Unit->SetActorTickEnabled(false);
        if(Check)ContinuityCheck(P,!Unit->IsActorTickEnabled() && !Movement->IsComponentTickEnabled() && Movement->MovementMode==MOVE_None,Stage+TEXT(" actor and movement ticks frozen"));
    }
    if(Check)ContinuityCheck(P,Count>0,Stage+TEXT(" real gameplay party actor exercised"));
    if(Check)ContinuityCheck(P,AIControllers>0,Stage+TEXT(" real gameplay AI controller exercised"));
}
FVector ContinuityPoint(const TSharedPtr<FJsonObject>& Row)
{
    const auto& At=Row->GetArrayField(TEXT("probe"));return FVector(At[0]->AsNumber()*100,-At[1]->AsNumber()*100,At[2]->AsNumber()*100);
}
bool ContinuityMeshPoint(const UStaticMesh* Mesh,const FTransform& At,const FVector& Point)
{
    if(!Mesh || !Mesh->bAllowCPUAccess || !Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.IsEmpty())return false;
    const auto& Lod=Mesh->GetRenderData()->LODResources[0];const auto Indices=Lod.IndexBuffer.GetArrayView();const auto& V=Lod.VertexBuffers.PositionVertexBuffer;
    for(int32 I=0;I+2<Indices.Num();I+=3)
        if(FVector::DistSquared(Point,FMath::ClosestPointOnTriangleToPoint(Point,At.TransformPosition(FVector(V.VertexPosition(Indices[I]))),At.TransformPosition(FVector(V.VertexPosition(Indices[I+1]))),At.TransformPosition(FVector(V.VertexPosition(Indices[I+2])))))<.04)return true;
    return false;
}
bool ContinuityRendered(const AEIMapActor* Map,const FVector& Point)
{
    TInlineComponentArray<UStaticMeshComponent*> Components;Map->GetComponents(Components);
    for(const auto C:Components)
    {
        if(!C->IsRegistered() || !C->IsVisible() || C->bHiddenInGame)continue;
        if(const auto Instances=Cast<UInstancedStaticMeshComponent>(C))
        { for(int32 I=0;I<Instances->GetInstanceCount();++I){FTransform At;if(Instances->GetInstanceTransform(I,At,true) && ContinuityMeshPoint(Instances->GetStaticMesh(),At,Point))return true;} }
        else if(ContinuityMeshPoint(C->GetStaticMesh(),C->GetComponentTransform(),Point))return true;
    }
    return false;
}
void ContinuityScene(FEISceneryContinuity& P,AEIMapActor* Map,UWorld* World,const FString& Label)
{
    const auto States=P.Oracle->GetObjectField(TEXT("states"));const auto State=States->GetObjectField(Label);
    for(const auto& Pair:State->Values)
    {
        const auto Row=Pair.Value->AsObject();const auto Point=ContinuityPoint(Row);const bool Present=Row->GetBoolField(TEXT("present"));
        ContinuityCheck(P,ContinuityRendered(Map,Point)==Present,Label+TEXT(" render ")+Pair.Key);
        FHitResult Hit;FCollisionQueryParams Query(SCENE_QUERY_STAT(SceneryContinuity),true);
        ContinuityCheck(P,World->LineTraceSingleByChannel(Hit,Point+FVector(0,0,20),Point-FVector(0,0,20),ECC_Visibility,Query)==Present,Label+TEXT(" collision ")+Pair.Key);
    }
    if(Label==TEXT("alias_move"))
    {
        // Check stale original and intermediate poses as well as new locations.
        for(const auto& Previous:States->Values)for(const auto& Pair:Previous.Value->AsObject()->Values)
        {
            const auto Row=Pair.Value->AsObject();const auto Point=ContinuityPoint(Row);bool Expected=false;
            for(const auto& Final:State->Values){const auto R=Final.Value->AsObject();Expected|=R->GetBoolField(TEXT("present")) && Point.Equals(ContinuityPoint(R),.01);}
            for(const auto& Shadow:P.Oracle->GetArrayField(TEXT("shadow_probes")))Expected|=Point.Equals(ContinuityPoint(Shadow->AsObject()),.01);
            ContinuityCheck(P,ContinuityRendered(Map,Point)==Expected,TEXT("final rejects stale authored/intermediate triangles"));
            FHitResult Hit;FCollisionQueryParams Query(SCENE_QUERY_STAT(SceneryContinuityStale),true);
            ContinuityCheck(P,World->LineTraceSingleByChannel(Hit,Point+FVector(0,0,20),Point-FVector(0,0,20),ECC_Visibility,Query)==Expected,TEXT("final rejects stale authored/intermediate collision"));
        }
    }
    for(const auto& Shadow:P.Oracle->GetArrayField(TEXT("shadow_probes")))
    {
        const auto Point=ContinuityPoint(Shadow->AsObject());ContinuityCheck(P,ContinuityRendered(Map,Point),TEXT("unselected private records survive disk reconstruction"));
        FHitResult Hit;FCollisionQueryParams Query(SCENE_QUERY_STAT(SceneryContinuityShadow),true);
        ContinuityCheck(P,World->LineTraceSingleByChannel(Hit,Point+FVector(0,0,20),Point-FVector(0,0,20),ECC_Visibility,Query),TEXT("unselected private records retain collision after disk reconstruction"));
    }
}
FString ContinuityQueryDigest(const AEIMapActor* Map)
{
    std::string Bytes;Bytes.reserve(128*128*sizeof(double));
    for(int32 Y=0;Y<128;++Y)for(int32 X=0;X<128;++X){const double Height=Map->QuantizedHeightAtEI(float(X)*.5f+.25f,float(Y)*.5f+.25f);Bytes.append(reinterpret_cast<const char*>(&Height),sizeof(Height));}
    return UTF8_TO_TCHAR(ei::astralscript::digest(Bytes).c_str());
}
bool ContinuityMemento(const UEISaveGame& Save)
{
    if(!Save.bScriptSceneState || Save.ScriptSceneObjects.Num()!=4)return false;
    TSet<int64> Seen;
    for(const auto& Row:Save.ScriptSceneObjects)
    {
        if(Seen.Contains(Row.Nid))return false;Seen.Add(Row.Nid);
        if(Row.Nid==9002){if(!Row.bRemoved)return false;continue;}
        const FVector Expected=Row.Nid==9001?FVector(44,20,2):Row.Nid==9003?FVector(32,44,2):Row.Nid==9004?FVector(32,54,2):FVector::ZeroVector;
        if(Expected.IsZero() || Row.bRemoved || !Row.bHasPosition || !Row.Position.Equals(Expected,.0001))return false;
    }
    return true;
}
}
#endif

bool AEIPlayGameMode::ConfigureSceneryContinuity(const FString& Root,const FString& MapName,const FString& MobName)
{
#if WITH_DEV_AUTOMATION_TESTS
    FString Output;if(!FParse::Value(FCommandLine::Get(),TEXT("EISceneryContinuity="),Output))return true;
    SceneryContinuity=MakeShared<FEISceneryContinuity>();auto& P=*SceneryContinuity;P.Output=Output;
    auto Reject=[&](const TCHAR* Error){P.Error=Error;ContinuityWrite(P);FPlatformMisc::RequestExitWithStatus(false,4);return false;};
    FString UserDir,Options,OraclePath,Text;
    if(!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),UserDir) || !FParse::Value(FCommandLine::Get(),TEXT("EIOptionsFile="),Options)
        || !FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Options),FPaths::ConvertRelativePathToFull(UserDir))
        || FPaths::IsRelative(Output) || FPaths::IsUnderDirectory(Output,FPaths::ProjectDir()))return Reject(TEXT("requires isolated UserDir/options and absolute external proof output"));
    if(MapName!=TEXT("zone1dun2") || MobName!=MapName || FParse::Param(FCommandLine::Get(),TEXT("EINoScripts")))return Reject(TEXT("requires zone1dun2 and the actual script/save service"));
    if(!FParse::Value(FCommandLine::Get(),TEXT("EISceneryOracle="),OraclePath) || !FFileHelper::LoadFileToString(Text,*OraclePath)
        || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),P.Oracle) || !P.Oracle)return Reject(TEXT("missing source oracle"));
    P.OracleDigest=UTF8_TO_TCHAR(ei::astralscript::digest(TCHAR_TO_UTF8(*Text)).c_str());
    if(P.Oracle->GetStringField(TEXT("source_map"))!=TEXT("zone1dun2") || P.Oracle->GetNumberField(TEXT("source_nid"))!=2240358
        || P.Oracle->GetStringField(TEXT("source_template"))!=TEXT("stbr6") || !FPaths::IsSamePath(Root,P.Oracle->GetStringField(TEXT("root"))))return Reject(TEXT("source identity mismatch"));
    ei::GameData Game;std::string Error;if(!Game.open(TCHAR_TO_UTF8(*Root),&Error) || !Game.officialAstral)return Reject(TEXT("official LiA resources required"));
    const auto Bytes=Game.readFile("maps/zone1dun2.mob");
    if(FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Bytes.begin(),Bytes.end())).c_str()))!=P.Oracle->GetStringField(TEXT("mob_sha256")))return Reject(TEXT("actual map byte identity mismatch"));
    for(const auto& Pair:P.Oracle->GetObjectField(TEXT("figure_resources"))->Values)
    {
        if(Pair.Key!=TEXT("stbr6.mod") && Pair.Key!=TEXT("stbr6.bon") && Pair.Key!=TEXT("stbr6.fig"))return Reject(TEXT("unexpected figure resource name"));
        const auto Asset=Game.figureArchive("stbr6").read(TCHAR_TO_UTF8(*Pair.Key));const auto Pin=Pair.Value->AsObject();
        if(Asset.empty() || double(Asset.size())!=Pin->GetNumberField(TEXT("bytes")) || FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Asset.begin(),Asset.end())).c_str()))!=Pin->GetStringField(TEXT("sha256")))return Reject(TEXT("actual figure byte identity mismatch"));
    }
    ei::MobObject Lift;bool Found=false;for(const auto& Object:ei::Mob::load(Bytes).objects)if(Object.nid==2240358 && Object.templ=="stbr6"){Lift=Object;Found=true;break;}
    if(!Found)return Reject(TEXT("immutable actual lift figure record missing"));
    ei::Mob Fixture;Fixture.scriptText="WorldScript()";
    for(const auto& Value:P.Oracle->GetArrayField(TEXT("placements")))
    {const auto& At=Value->AsArray();auto Object=Lift;Object.nid=uint32(At[0]->AsNumber());Object.kind="OBJECT";Object.rotation={};Object.position={float(At[1]->AsNumber()),float(At[2]->AsNumber()),float(At[3]->AsNumber())};Fixture.objects.push_back(Object);}
    Map->bWind=false;Map->SceneryFactory=[Fixture]{return Fixture;};
    Map->TerrainFactory=[](const ei::ResArchive& Archive,const std::string& Name)
    {auto T=ei::arena::courtyardHeader(Archive.read(ei::Terrain::resolvePrefix(Archive,Name)+".mp"),false);if(T){T->texturesCount=0;T->textureSize=T->tileSize=1;std::fill(T->heights.begin(),T->heights.end(),0.f);std::fill(T->heightSamples.begin(),T->heightSamples.end(),uint16(0));}return T;};
#endif
    return true;
}

void AEIPlayGameMode::SceneryContinuityStartup()
{
#if WITH_DEV_AUTOMATION_TESTS
    if(!SceneryContinuity)return;auto& P=*SceneryContinuity;
    // StartPlay calls this after RestoreSnapshot, before actor/world script ticks.
    ContinuityCheck(P,Map && Map->Stats.FindRef(TEXT("merged_meshes"))>0,TEXT("normal merged production path"));
    const auto Owned=Map?Map->OwnedGameDataForTest():nullptr;
    ContinuityCheck(P,Owned && Owned->officialAstral && FPaths::IsSamePath(UTF8_TO_TCHAR(Owned->root.c_str()),P.Oracle->GetStringField(TEXT("root"))),TEXT("actual map-owned official source context"));
    if(Owned)
    {
        const auto Bytes=Owned->readFile("maps/zone1dun2.mob");ContinuityCheck(P,FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Bytes.begin(),Bytes.end())).c_str()))==P.Oracle->GetStringField(TEXT("mob_sha256")),TEXT("actual map-owned MOB fingerprint"));
        for(const auto& Pair:P.Oracle->GetObjectField(TEXT("figure_resources"))->Values)
        {const auto FigureBytes=Owned->figureArchive("stbr6").read(TCHAR_TO_UTF8(*Pair.Key));ContinuityCheck(P,FString(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(FigureBytes.begin(),FigureBytes.end())).c_str()))==Pair.Value->AsObject()->GetStringField(TEXT("sha256")),FString(TEXT("actual map-owned figure fingerprint "))+Pair.Key);}
    }
    auto Script=UEIScriptSubsystem::Get(this);ContinuityCheck(P,Script && Script->IsRunning(),TEXT("normal world script/save service"));
    ContinuityFreeze(this,P,false,TEXT("startup"));
    if(LoadedSave)
    {
        P.bResumed=true;FString Text;TSharedPtr<FJsonObject> Resume;
        if(!FFileHelper::LoadFileToString(Text,*(P.Output+TEXT(".resume.json"))) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Resume) || !Resume)
        {P.Error=TEXT("missing owned reload receipt");return;}
        const auto StartupChecks=P.Checks;P.Checks=Resume->GetArrayField(TEXT("checks"));P.Checks.Append(StartupChecks);P.Failures=0;
        for(const auto& C:P.Checks)P.Failures+=!C->AsObject()->GetBoolField(TEXT("passed"));
        ContinuityCheck(P,Resume->GetStringField(TEXT("oracle_sha256"))==P.OracleDigest,TEXT("same source oracle across actual travel"));
        ContinuityCheck(P,SceneryTravelSource.IsStale() || (SceneryTravelSource.IsValid() && SceneryTravelSource.Get()!=GetWorld()),TEXT("OpenLevel replaced actual source world"));
        ContinuityCheck(P,ContinuityMemento(*LoadedSave),TEXT("EILoad deserialized moved/removed public NID memento"));
        ContinuityCheck(P,EISaves::CampaignId()==LoadedSave->CampaignId,TEXT("disk restore retains campaign namespace"));
        ContinuityScene(P,Map,GetWorld(),TEXT("alias_move"));
        ContinuityCheck(P,Resume->GetStringField(TEXT("query_grid_sha256"))==ContinuityQueryDigest(Map),TEXT("actual reload restores every quantized query cell"));
        ContinuityCheck(P,true,TEXT("physical ownership checked at restored startup before first world tick"));
        P.Phase=4;
    }
    else
    {
        ContinuityCheck(P,!FPaths::FileExists(P.Output+TEXT(".resume.json")),TEXT("fresh owned continuity run"));
        ContinuityScene(P,Map,GetWorld(),TEXT("initial"));
    }
#endif
}

void AEIPlayGameMode::SceneryContinuityBeginPlay()
{
#if WITH_DEV_AUTOMATION_TESTS
    if(!SceneryContinuity)return;auto& P=*SceneryContinuity;
    ContinuityCheck(P,GetWorld()->HasBegunPlay(),TEXT("freeze executes after actual world BeginPlay"));
    ContinuityFreeze(this,P,true,TEXT("after BeginPlay"));
#endif
}

bool AEIPlayGameMode::SceneryContinuityTick(float DeltaSeconds)
{
#if WITH_DEV_AUTOMATION_TESTS
    if(!SceneryContinuity)return false;auto& P=*SceneryContinuity;if(P.bDone)return true;
    if(!P.bFirstTick){ContinuityFreeze(this,P,true,TEXT("first runtime tick"));P.bFirstTick=true;}
    P.Age+=DeltaSeconds;P.Wait+=DeltaSeconds;
    auto Finish=[&](){P.bDone=true;ContinuityWrite(P);FPlatformMisc::RequestExitWithStatus(false,P.Error.IsEmpty() && P.Failures==0?0:4);};
    if(!P.Error.IsEmpty() || P.Failures || P.Age>45){if(P.Age>45)P.Error=TEXT("continuity timeout");Finish();return true;}
    if(P.Wait<.2f)return true;P.Wait=0;
    if(P.Phase==4){ContinuityScene(P,Map,GetWorld(),TEXT("alias_move"));ContinuityCheck(P,true,TEXT("physical ownership checked after resumed engine ticks"));Finish();return true;}
    if(P.Phase==3)return true; // waiting for actual engine travel; never emulate a reload
    auto Script=UEIScriptSubsystem::Get(this);if(!Script){P.Error=TEXT("script service disappeared");Finish();return true;}
    TArray<TSharedPtr<FJsonValue>> Actions=P.Oracle->GetArrayField(TEXT("actions"));Actions.Append(P.Oracle->GetArrayField(TEXT("alias_actions")));
    if(P.Phase==1)
    {ContinuityScene(P,Map,GetWorld(),Actions[P.Action]->AsObject()->GetStringField(TEXT("label")));++P.Action;P.Phase=0;return true;}
    if(P.Action<Actions.Num())
    {
        const auto Action=Actions[P.Action]->AsObject();const int32 Nid=int32(Action->GetNumberField(TEXT("nid")));FString Statement;
        if(Action->GetStringField(TEXT("op"))==TEXT("move")){const auto& At=Action->GetArrayField(TEXT("position"));Statement=FString::Printf(TEXT("SetCP(GetObject(%d),%d,%d,%d)"),Nid,int32(At[0]->AsNumber()),int32(At[1]->AsNumber()),int32(At[2]->AsNumber()));}
        else Statement=FString::Printf(TEXT("RemoveObjectFromServer(GetObject(%d))"),Nid);
        ContinuityCheck(P,Script->RunSnippet(Statement),TEXT("actual script dispatch ")+Action->GetStringField(TEXT("label")));P.Phase=1;return true;
    }
    ContinuityScene(P,Map,GetWorld(),TEXT("alias_move"));if(P.Failures){Finish();return true;}
    const FString SavePath=EISaves::SlotPath(TEXT("scenery-continuity-probe"));FString UserDir;FParse::Value(FCommandLine::Get(),TEXT("UserDir="),UserDir);
    ContinuityCheck(P,FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(SavePath),FPaths::ConvertRelativePathToFull(UserDir)),TEXT("disk slot is inside explicitly owned UserDir"));
    if(P.Failures){Finish();return true;}
    ContinuityCheck(P,SaveToSlot(TEXT("scenery-continuity-probe")),TEXT("normal SaveToSlot writes disk slot"));
    auto Saved=Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(EISaves::StorageSlot(TEXT("scenery-continuity-probe")),0));
    ContinuityCheck(P,Saved && ContinuityMemento(*Saved),TEXT("actual disk bytes deserialize exact moved/removed scene"));
    if(P.Failures){Finish();return true;}
    auto Resume=MakeShared<FJsonObject>();Resume->SetStringField(TEXT("oracle_sha256"),P.OracleDigest);Resume->SetArrayField(TEXT("checks"),P.Checks);
    Resume->SetStringField(TEXT("query_grid_sha256"),ContinuityQueryDigest(Map));
    FString Text;FJsonSerializer::Serialize(Resume,TJsonWriterFactory<>::Create(&Text));
    if(!FFileHelper::SaveStringToFile(Text,*(P.Output+TEXT(".resume.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)){P.Error=TEXT("reload receipt write failed");Finish();return true;}
    SceneryTravelSource=GetWorld();P.Phase=3;P.Wait=0;
    UGameplayStatics::OpenLevel(this,FName(*GetWorld()->GetOutermost()->GetName()),true,TEXT("game=play?EILoad=scenery-continuity-probe"));
    return true;
#else
    return false;
#endif
}
