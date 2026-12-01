// Opt-in actual normal LiA campaign lifecycle. Mechanism commands use normal
// AI use with prepared approach, then a deterministic55ms script/lever clock.
// Separate subprocess cases isolate travel, recall and actual midtrip disk
// OpenLevel. No rider traversal, multiplayer transport or GPU acceptance.
#include "EIPlayGameMode.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EILever.h"
#include "EIScriptSubsystem.h"
#include "EIScript.h"
#include "EIFormats_astralscript.h"
#include "EISaveScreens.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIBriefings.h"
#include "EIFigureComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tickable.h"
#include "ProceduralMeshComponent.h"
#include "PhysicsEngine/BodySetup.h"

struct FEICatacombMotion
{
    FString Output,Case,Error,Digest;
    TSharedPtr<FJsonObject> Oracle,Layout,Checkpoint;
    TArray<TSharedPtr<FJsonValue>> Checks,Samples,Baseline,CollisionDiagnostics,Interactions;
    int32 Failures=0,Phase=0,Action=0,PhaseTicks=0,LogicSteps=0,LastScriptTicks=0,ResumeIndex=0;
    bool bReady=false,bFirstTick=false,bDone=false,bResumed=false;
    double Age=0,WaitUntil=0;
    TMap<int64,int32> LastReposes;
};
#if WITH_DEV_AUTOMATION_TESTS
// Access to the actual started machine is limited to this development fixture.
struct FEICatacombMotionAccess
{
    static const ei::script::Program* Program(const UEIScriptSubsystem* Script)
    {return Script && Script->Machine.IsValid()?&Script->Machine->program():nullptr;}
};
namespace {
constexpr int64 MotionLift=2240358,MotionUp=338779,MotionDown=1357456,MotionCall=1369841;
const int64 MotionIds[]{MotionLift,MotionUp,MotionDown,MotionCall};
TWeakObjectPtr<UWorld> CatacombMotionTravelSource;
void MotionCheck(FEICatacombMotion& P,bool Pass,const FString& Label)
{
    auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("label"),Label);Row->SetBoolField(TEXT("passed"),Pass);
    P.Checks.Add(MakeShared<FJsonValueObject>(Row));P.Failures+=!Pass;
}
void MotionWrite(FEICatacombMotion& P)
{
    auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("schema"),1);J->SetStringField(TEXT("proof"),TEXT("authored-catacomb-motion"));
    J->SetStringField(TEXT("case"),P.Case);J->SetStringField(TEXT("error"),P.Error);J->SetNumberField(TEXT("failures"),P.Failures);
    J->SetBoolField(TEXT("readiness"),P.bReady);J->SetBoolField(TEXT("resumed"),P.bResumed);J->SetStringField(TEXT("oracle_sha256"),P.Digest);
    J->SetNumberField(TEXT("logic_steps"),P.LogicSteps);J->SetArrayField(TEXT("checks"),P.Checks);J->SetArrayField(TEXT("samples"),P.Samples);J->SetArrayField(TEXT("collision_diagnostics"),P.CollisionDiagnostics);J->SetArrayField(TEXT("interaction_diagnostics"),P.Interactions);
    FString Text;FJsonSerializer::Serialize(J,TJsonWriterFactory<>::Create(&Text));FFileHelper::SaveStringToFile(Text,*P.Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
bool MotionRead(const FString& Path,TSharedPtr<FJsonObject>& Json,FString* Raw=nullptr)
{
    FString Text;if(!FFileHelper::LoadFileToString(Text,*Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Json) || !Json)return false;
    if(Raw)*Raw=Text;return true;
}
TArray<TSharedPtr<FJsonValue>> MotionVector(const FVector& P)
{return {MakeShared<FJsonValueNumber>(P.X),MakeShared<FJsonValueNumber>(P.Y),MakeShared<FJsonValueNumber>(P.Z)};}
ei::Vec3 MotionPosition(const AEIMapActor* Map,int64 Nid)
{
    for(const auto& Change:Map->QuerySceneChanges())if(Change.nid==Nid && Change.position)return *Change.position;
    if(const auto Mob=Map->MobData())for(const auto& Object:Mob->objects)if(int64(Object.nid)==Nid)return Object.position;
    return {};
}
TSharedPtr<FJsonObject> MotionPose(AEIPlayGameMode* Mode)
{
    auto J=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Rows;
    for(int64 Nid:MotionIds)
    {
        auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("nid"),double(Nid));const auto P=MotionPosition(Mode->Map,Nid);
        Row->SetArrayField(TEXT("position"),MotionVector(FVector(P.x,P.y,P.z)));
        if(const auto Lever=Mode->Map->FindLever(Nid))
        {Row->SetNumberField(TEXT("state"),Lever->State());Row->SetBoolField(TEXT("enabled"),Lever->Rules.enabled);Row->SetNumberField(TEXT("figure_t"),Lever->FigureT());}
        else Row->SetBoolField(TEXT("missing"),true);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    const auto P=MotionPosition(Mode->Map,MotionLift);J->SetNumberField(TEXT("quantized_centre"),Mode->Map->QuantizedHeightAtEI(P.x,P.y));J->SetArrayField(TEXT("objects"),Rows);return J;
}
bool MotionSamePose(const TSharedPtr<FJsonObject>& A,const TSharedPtr<FJsonObject>& B,double PositionTolerance=.003)
{
    const auto& Left=A->GetArrayField(TEXT("objects"));const auto& Right=B->GetArrayField(TEXT("objects"));if(Left.Num()!=4 || Right.Num()!=4)return false;
    for(int32 K=0;K<4;++K)
    {
        const auto X=Left[K]->AsObject(),Y=Right[K]->AsObject();if(X->HasField(TEXT("missing")) || Y->HasField(TEXT("missing")))return false;
        if(X->GetNumberField(TEXT("nid"))!=Y->GetNumberField(TEXT("nid")) || X->GetNumberField(TEXT("state"))!=Y->GetNumberField(TEXT("state")) || X->GetBoolField(TEXT("enabled"))!=Y->GetBoolField(TEXT("enabled")) || FMath::Abs(X->GetNumberField(TEXT("figure_t"))-Y->GetNumberField(TEXT("figure_t")))>.002)return false;
        const auto& P=X->GetArrayField(TEXT("position"));const auto& Q=Y->GetArrayField(TEXT("position"));if(P.Num()!=3 || Q.Num()!=3)return false;
        for(int32 I=0;I<3;++I)if(FMath::Abs(P[I]->AsNumber()-Q[I]->AsNumber())>PositionTolerance)return false;
    }
    return FMath::Abs(A->GetNumberField(TEXT("quantized_centre"))-B->GetNumberField(TEXT("quantized_centre")))<.00001;
}
TSharedPtr<FJsonObject> MotionSourcePose(const FEICatacombMotion& P,const FString& Label)
{
    for(const auto& Sample:P.Oracle->GetArrayField(TEXT("samples")))if(Sample->AsObject()->GetStringField(TEXT("label"))==Label)return Sample->AsObject()->GetObjectField(TEXT("pose"));
    return nullptr;
}
void MotionSample(FEICatacombMotion& P,AEIPlayGameMode* Mode,const FString& Label)
{
    auto J=MakeShared<FJsonObject>();J->SetStringField(TEXT("label"),Label);J->SetNumberField(TEXT("logic_tick"),P.LogicSteps);J->SetObjectField(TEXT("pose"),MotionPose(Mode));auto Costs=MakeShared<FJsonObject>();for(const TCHAR* Key:{TEXT("scenery_mutations"),TEXT("scenery_chunk_rebuilds"),TEXT("scenery_dynamic_builds"),TEXT("scenery_mutation_ms"),TEXT("scenery_mutation_max_ms")})Costs->SetNumberField(Key,Mode->Map->Stats.FindRef(Key));J->SetObjectField(TEXT("scenery_counters"),Costs);P.Samples.Add(MakeShared<FJsonValueObject>(J));
}
void MotionFreeze(FEICatacombMotion& P,AEIPlayGameMode* Mode,bool Check)
{
    auto Script=UEIScriptSubsystem::Get(Mode);if(Script)Script->SetTickableTickType(ETickableTickType::Never);
    int32 Count=0,AIcount=0;
    for(auto Unit:Mode->Units)if(Unit)
    {
        ++Count;Unit->SetActorTickEnabled(false);auto Move=Unit->GetCharacterMovement();Move->StopMovementImmediately();Move->DisableMovement();Move->SetComponentTickEnabled(false);
        if(auto AI=Cast<AEIUnitAI>(Unit->GetController())){++AIcount;AI->ScriptStop();AI->SetActorTickEnabled(false);if(Check)MotionCheck(P,!AI->IsActorTickEnabled(),TEXT("after BeginPlay AI automatic tick frozen"));}
        if(Check)MotionCheck(P,!Unit->IsActorTickEnabled() && !Move->IsComponentTickEnabled(),TEXT("after BeginPlay unit movement automatic ticks frozen"));
    }
    for(const auto& Pair:Mode->Map->AllLevers())if(Pair.Value)Pair.Value->SetActorTickEnabled(false);
    if(Check){MotionCheck(P,Count>0 && AIcount>0,TEXT("actual normal party and AI initialized"));MotionCheck(P,Script && Script->Ticks==P.LastScriptTicks,TEXT("script has not automatically advanced before manual clock"));}
}
void MotionStep(FEICatacombMotion& P,AEIPlayGameMode* Mode)
{
    auto Script=UEIScriptSubsystem::Get(Mode);const int32 Before=Script->Ticks;Script->Tick(ei::play::LogicTick);
    MotionCheck(P,Script->Ticks==Before+1,TEXT("exactly one production script logic tick"));
    for(const auto& Pair:Mode->Map->AllLevers())if(auto Lever=Pair.Value.Get()){Lever->Tick(ei::play::LogicTick);Lever->SetActorTickEnabled(false);}
    ++P.LogicSteps;
}
TSharedPtr<FJsonObject> MotionInteractionState(AEIUnit* Hero,AEIUnitAI* AI,AEILever* Lever)
{
 auto J=MakeShared<FJsonObject>();const auto Script=UEIScriptSubsystem::Get(Hero);const auto Data=UEIGameDataSubsystem::Get(Hero);
 J->SetBoolField(TEXT("hero_alive"),Hero->IsAlive());J->SetBoolField(TEXT("script_blocked"),Hero->bScriptBlocked);J->SetBoolField(TEXT("briefing_cast"),UEIBriefingSubsystem::IsCast(Hero));
 J->SetStringField(TEXT("ai_state"),AI->StateName());J->SetNumberField(TEXT("ai_ticks"),AI->AiTicks);J->SetNumberField(TEXT("script_ticks"),Script?Script->Ticks:-1);
 J->SetNumberField(TEXT("uses"),AI->LeverUses);J->SetNumberField(TEXT("use_failures"),AI->LeverUsesFailed);J->SetNumberField(TEXT("walks_gave_up"),AI->LeverWalksGaveUp);J->SetNumberField(TEXT("no_path"),AI->NoPathRefusals);
 J->SetArrayField(TEXT("hero_position_ue"),MotionVector(Hero->GetActorLocation()));J->SetArrayField(TEXT("lever_position_ue"),MotionVector(Lever->GetActorLocation()));J->SetNumberField(TEXT("hero_yaw"),Hero->GetActorRotation().Yaw);J->SetNumberField(TEXT("turn_rate"),Hero->TurnRate);
 J->SetNumberField(TEXT("use_value"),Hero->Stats.StealValue);J->SetNumberField(TEXT("animation_speed"),Hero->Stats.AnimSpeed);J->SetBoolField(TEXT("in_action"),Hero->InAction());
 J->SetStringField(TEXT("clip"),Hero->Figure->CurrentClip());J->SetNumberField(TEXT("clip_length"),Hero->Figure->ClipLength());J->SetNumberField(TEXT("hit_frame"),Data?Data->AdbHitFrame(Hero->Figure->Template(),Hero->Figure->CurrentClip()):-1);
 J->SetNumberField(TEXT("lever_state"),Lever->State());J->SetBoolField(TEXT("lever_enabled"),Lever->Rules.enabled);J->SetBoolField(TEXT("lever_usable"),Lever->IsUsable());TArray<TSharedPtr<FJsonValue>> Science;for(int32 Value:Lever->Rules.science)Science.Add(MakeShared<FJsonValueNumber>(Value));J->SetArrayField(TEXT("science"),Science);return J;
}
bool MotionUse(FEICatacombMotion& P,AEIPlayGameMode* Mode,int64 Nid,const FString& Label)
{
    auto Lever=Mode->Map->FindLever(Nid);auto Hero=Mode->Party.IsEmpty()?nullptr:Mode->Party[0].Get();auto AI=Hero?Cast<AEIUnitAI>(Hero->GetController()):nullptr;
    MotionCheck(P,Lever && Hero && AI,TEXT("real normal interaction actor/AI/lever ")+Label);if(!Lever || !Hero || !AI)return false;
    auto Interaction=MakeShared<FJsonObject>();Interaction->SetStringField(TEXT("label"),Label);Interaction->SetNumberField(TEXT("nid"),Nid);Interaction->SetObjectField(TEXT("before"),MotionInteractionState(Hero,AI,Lever));P.Interactions.Add(MakeShared<FJsonValueObject>(Interaction));
    const bool Healthy=Hero->IsAlive() && !Hero->bScriptBlocked && !UEIBriefingSubsystem::IsCast(Hero);
    MotionCheck(P,Healthy,TEXT("normal interaction source actors healthy and outside briefing"));if(!Healthy){Interaction->SetStringField(TEXT("setup_error"),TEXT("real actor restriction preserved"));return false;}
    const int32 Uses=AI->LeverUses;const bool Usable=Lever->IsUsable();MotionCheck(P,Usable,TEXT("feature interaction usable ")+Label);if(!Usable)return false;
    // Mechanism comparison accelerates only approach. It does not count this
    // teleport as boarding, path finding, group selection or rider traversal.
    Hero->SetActorLocation(Lever->GetActorLocation()+FVector(0,0,Hero->GetSimpleCollisionHalfHeight()+2),false,nullptr,ETeleportType::TeleportPhysics);
    AI->OrderUseLever(Lever,false);
    int32 ManualTicks=0;
    for(;ManualTicks<200 && AI->LeverUses==Uses && AI->LeverUsesFailed==0;++ManualTicks)static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
    Interaction->SetNumberField(TEXT("manual_ai_ticks"),ManualTicks);Interaction->SetObjectField(TEXT("after"),MotionInteractionState(Hero,AI,Lever));
    MotionCheck(P,AI->LeverUses==Uses+1,TEXT("feature normal AI use effect ")+Label);AI->SetActorTickEnabled(false);Lever->SetActorTickEnabled(false);return AI->LeverUses==Uses+1;
}
bool MotionAtStop(AEIPlayGameMode* Mode,double Height,int64 Next)
{
    const auto Up=Mode->Map->FindLever(MotionUp),Down=Mode->Map->FindLever(MotionDown),Lever=Mode->Map->FindLever(Next);
    return FMath::Abs(MotionPosition(Mode->Map,MotionLift).z-Height)<.003 && Up && Down && Lever && Up->State()==0 && Down->State()==0 && Lever->IsUsable();
}
FVector MotionToEI(const FVector& V){return FVector(V.X/100,-V.Y/100,V.Z/100);}
TArray<FVector> MotionDeckPoints(const FEICatacombMotion& P,AEIPlayGameMode* Mode)
{
    FVector Original;bool Found=false;
    for(const auto& Value:P.Layout->GetArrayField(TEXT("after"))){const auto Row=Value->AsObject();if(int64(Row->GetNumberField(TEXT("nid")))==MotionLift){const auto& At=Row->GetArrayField(TEXT("position"));Original=FVector(At[0]->AsNumber(),At[1]->AsNumber(),Row->GetNumberField(TEXT("world_z")));Found=true;break;}}
    if(!Found)return {};const auto Current=MotionPosition(Mode->Map,MotionLift);const FVector Now(Current.x,Current.y,Mode->Map->HeightAtEI(Current.x,Current.y)+Current.z);const FVector Delta=Now-Original;
    const auto Mesh=P.Layout->GetObjectField(TEXT("after_mesh"));const double Top=Mesh->GetArrayField(TEXT("godot_bounds"))[1]->AsArray()[1]->AsNumber();TArray<FVector> Points;
    for(const auto& Value:Mesh->GetArrayField(TEXT("top_triangle_centres_ei"))){const auto& At=Value->AsArray();if(FMath::Abs(At[2]->AsNumber()-Top)<.00001)Points.Add(FVector(At[0]->AsNumber(),At[1]->AsNumber(),At[2]->AsNumber())+Delta);}
    Points.Sort([&](const FVector& A,const FVector& B){return FVector::DistSquared2D(A,Now)<FVector::DistSquared2D(B,Now);});if(Points.Num()>3)Points.SetNum(3);return Points;
}
bool MotionTrace(AEIPlayGameMode* Mode,const FVector& Point,TSharedPtr<FJsonObject> Record=nullptr)
{
    const FVector At(Point.X*100,-Point.Y*100,Point.Z*100),Start=At+FVector(0,0,12),End=At-FVector(0,0,12);FHitResult Hit;FCollisionQueryParams Query(SCENE_QUERY_STAT(CatacombMotion),true);Query.bReturnFaceIndex=true;
    const bool bHit=Mode->GetWorld()->LineTraceSingleByChannel(Hit,Start,End,ECC_Visibility,Query);const auto Lift=Mode->Map->FindLever(MotionLift);const bool bOwn=bHit && Hit.GetActor()==Lift;
    if(Record){Record->SetArrayField(TEXT("requested_ei"),MotionVector(Point));Record->SetArrayField(TEXT("start_ei"),MotionVector(MotionToEI(Start)));Record->SetArrayField(TEXT("end_ei"),MotionVector(MotionToEI(End)));Record->SetBoolField(TEXT("trace_complex"),true);Record->SetNumberField(TEXT("channel"),int32(ECC_Visibility));Record->SetBoolField(TEXT("hit"),bHit);Record->SetBoolField(TEXT("hit_expected_lift"),bOwn);Record->SetStringField(TEXT("hit_actor"),GetPathNameSafe(Hit.GetActor()));Record->SetStringField(TEXT("hit_component"),GetPathNameSafe(Hit.GetComponent()));Record->SetStringField(TEXT("hit_actor_class"),Hit.GetActor()?Hit.GetActor()->GetClass()->GetPathName():FString());Record->SetStringField(TEXT("hit_component_class"),Hit.GetComponent()?Hit.GetComponent()->GetClass()->GetPathName():FString());Record->SetArrayField(TEXT("impact_ei"),MotionVector(MotionToEI(Hit.ImpactPoint)));Record->SetNumberField(TEXT("face_index"),Hit.FaceIndex);Record->SetNumberField(TEXT("impact_z_error_m"),bHit?(Hit.ImpactPoint.Z-At.Z)/100:0);}
    return bOwn && FMath::Abs(Hit.ImpactPoint.Z-At.Z)<3;
}
bool MotionCollisionAt(const FEICatacombMotion& P,AEIPlayGameMode* Mode)
{
    const auto Points=MotionDeckPoints(P,Mode);if(Points.Num()!=3)return false;bool All=true;for(const auto& Point:Points)All=MotionTrace(Mode,Point)&&All;return All;
}
void MotionCollisionDiagnostic(FEICatacombMotion& P,AEIPlayGameMode* Mode,const FString& Label,const TSharedPtr<FJsonObject>& Source)
{
    auto J=MakeShared<FJsonObject>();J->SetStringField(TEXT("label"),Label);const auto O=MotionPosition(Mode->Map,MotionLift);auto Wrong=MakeShared<FJsonObject>();MotionTrace(Mode,FVector(O.x,O.y,Source->GetNumberField(TEXT("centre_floor"))),Wrong);J->SetObjectField(TEXT("navigation_centre_reference_not_deck"),Wrong);
    TArray<TSharedPtr<FJsonValue>> Rays;for(const auto& Point:MotionDeckPoints(P,Mode)){auto Row=MakeShared<FJsonObject>();MotionTrace(Mode,Point,Row);Rays.Add(MakeShared<FJsonValueObject>(Row));}J->SetArrayField(TEXT("pinned_deck_triangle_rays"),Rays);
    TArray<TSharedPtr<FJsonValue>> Shapes;if(const auto Lift=Mode->Map->FindLever(MotionLift)){TInlineComponentArray<UProceduralMeshComponent*> Parts;Lift->GetComponents(Parts);for(const auto Part:Parts){auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("component"),Part->GetPathName());Row->SetBoolField(TEXT("registered"),Part->IsRegistered());Row->SetBoolField(TEXT("physics_state_created"),Part->IsPhysicsStateCreated());Row->SetNumberField(TEXT("collision_enabled"),int32(Part->GetCollisionEnabled()));Row->SetNumberField(TEXT("visibility_response"),int32(Part->GetCollisionResponseToChannel(ECC_Visibility)));Row->SetBoolField(TEXT("async_cooking"),Part->bUseAsyncCooking);Row->SetBoolField(TEXT("complex_as_simple"),Part->bUseComplexAsSimpleCollision);Row->SetArrayField(TEXT("world_location_ei"),MotionVector(MotionToEI(Part->GetComponentLocation())));Row->SetNumberField(TEXT("sections"),Part->GetNumSections());const auto Body=Part->GetBodyInstance();Row->SetBoolField(TEXT("valid_body_instance"),Body && Body->IsValidBodyInstance());const auto Setup=Body?Body->GetBodySetup():nullptr;Row->SetBoolField(TEXT("existing_body_setup"),Setup!=nullptr);if(Setup){Row->SetBoolField(TEXT("created_physics_meshes"),Setup->bCreatedPhysicsMeshes);Row->SetBoolField(TEXT("failed_physics_meshes"),Setup->bFailedToCreatePhysicsMeshes);Row->SetNumberField(TEXT("triangle_mesh_geometries"),Setup->TriMeshGeometries.Num());Row->SetNumberField(TEXT("collision_trace_flag"),int32(Setup->CollisionTraceFlag));}TArray<TSharedPtr<FJsonValue>> Sections;for(int32 K=0;K<Part->GetNumSections();++K)if(const auto Section=Part->GetProcMeshSection(K)){auto S=MakeShared<FJsonObject>();S->SetNumberField(TEXT("index"),K);S->SetNumberField(TEXT("vertices"),Section->ProcVertexBuffer.Num());S->SetNumberField(TEXT("indices"),Section->ProcIndexBuffer.Num());S->SetBoolField(TEXT("collision"),Section->bEnableCollision);Sections.Add(MakeShared<FJsonValueObject>(S));}Row->SetArrayField(TEXT("mesh_sections"),Sections);Shapes.Add(MakeShared<FJsonValueObject>(Row));}}J->SetArrayField(TEXT("prepared_mesh_components"),Shapes);P.CollisionDiagnostics.Add(MakeShared<FJsonValueObject>(J));
}
void MotionCheckStop(FEICatacombMotion& P,AEIPlayGameMode* Mode,const FString& SourceLabel,bool Feature=true)
{
    const FString Prefix=Feature?TEXT("feature "):TEXT("initial prerequisite ");
    const auto Source=MotionSourcePose(P,SourceLabel);MotionCheck(P,Source.IsValid(),TEXT("source stop sample ")+SourceLabel);if(!Source)return;
    MotionCheck(P,MotionSamePose(MotionPose(Mode),Source),Prefix+TEXT("original script stop/control/query pose ")+SourceLabel);
    const auto Lift=Mode->Map->FindLever(MotionLift);const auto O=MotionPosition(Mode->Map,MotionLift);
    MotionCollisionDiagnostic(P,Mode,SourceLabel,Source);
    MotionCheck(P,MotionCollisionAt(P,Mode),Prefix+TEXT("moved lift actual complex collision ")+SourceLabel);
    MotionCheck(P,Lift && Lift->GetActorLocation().Equals(FVector(O.x*100,-O.y*100,(Mode->Map->HeightAtEI(O.x,O.y)+O.z)*100),.3),Prefix+TEXT("actual lift actor follows source SetCP ")+SourceLabel);
    MotionSample(P,Mode,SourceLabel);
}
}
#endif

void AEIPlayGameMode::CatacombMotionStartup()
{
#if WITH_DEV_AUTOMATION_TESTS
    FString Output;if(!FParse::Value(FCommandLine::Get(),TEXT("EICatacombMotion="),Output))return;
    CatacombMotion=MakeShared<FEICatacombMotion>();auto& P=*CatacombMotion;P.Output=Output;
    auto Reject=[&](const TCHAR* Why){P.Error=Why;MotionWrite(P);FPlatformMisc::RequestExitWithStatus(false,4);};
    FString UserDir,Options,OraclePath,LayoutPath,Text;
    if(!FParse::Value(FCommandLine::Get(),TEXT("EICatacombMotionCase="),P.Case) || (P.Case!=TEXT("travel") && P.Case!=TEXT("recall") && P.Case!=TEXT("midtrip")))return Reject(TEXT("unknown explicit motion case"));
    if(!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),UserDir) || !FParse::Value(FCommandLine::Get(),TEXT("EIOptionsFile="),Options) || !FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Options),FPaths::ConvertRelativePathToFull(UserDir)) || FPaths::IsRelative(Output) || FPaths::IsUnderDirectory(Output,FPaths::ProjectDir()))return Reject(TEXT("owned isolated profile and absolute external proof required"));
    if(CurrentMap!=TEXT("zone1dun2") || CurrentMob!=CurrentMap || CurrentZone!=TEXT("gz1d2") || !Map || Map->SceneryFactory || Map->TerrainFactory || FParse::Param(FCommandLine::Get(),TEXT("EINoScripts")))return Reject(TEXT("normal actual Catacomb map required; factories prohibited"));
    if(!FParse::Value(FCommandLine::Get(),TEXT("EICatacombMotionOracle="),OraclePath) || !MotionRead(OraclePath,P.Oracle,&Text) || !FParse::Value(FCommandLine::Get(),TEXT("EICatacombLayoutOracle="),LayoutPath) || !MotionRead(LayoutPath,P.Layout))return Reject(TEXT("both actual source oracles required"));
    P.Digest=UTF8_TO_TCHAR(ei::astralscript::digest(TCHAR_TO_UTF8(*Text)).c_str());
    const auto Data=UEIGameDataSubsystem::Get(this);const auto Owned=Map->OwnedGameDataForTest();auto Script=UEIScriptSubsystem::Get(this);const auto Program=FEICatacombMotionAccess::Program(Script);
    if(!GetGameInstance() || !Data || !Data->IsOpen() || Data->CampaignId()!=TEXT("lost_in_astral") || !Owned || !Owned->officialAstral || !FPaths::IsSamePath(Data->CampaignRoot(),P.Oracle->GetStringField(TEXT("root"))) || !FPaths::IsSamePath(UTF8_TO_TCHAR(Owned->root.c_str()),Data->CampaignRoot()))return Reject(TEXT("actual normal initialized LiA game instance and map resource identity required"));
    const auto Bytes=Owned->readFile("maps/zone1dun2.mob");if(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Bytes.begin(),Bytes.end())).c_str())!=P.Oracle->GetStringField(TEXT("mob_sha256")) || UTF8_TO_TCHAR(ei::astralscript::digest(Map->MobData()->scriptText).c_str())!=P.Oracle->GetStringField(TEXT("script_sha256")))return Reject(TEXT("actual MOB/script identity mismatch"));
    const auto Mpr=Owned->readFile("maps/zone1dun2.mpr");if(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Mpr.begin(),Mpr.end())).c_str())!=P.Layout->GetStringField(TEXT("mpr_sha256")))return Reject(TEXT("actual terrain identity mismatch"));
    for(const auto& Pair:P.Layout->GetObjectField(TEXT("figure_resources"))->Values)
    {const FString Name(Pair.Key);const FString BaseName=FPaths::GetBaseFilename(Name);const auto Figure=Owned->figureArchive(TCHAR_TO_UTF8(*BaseName)).read(TCHAR_TO_UTF8(*Name));if(UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Figure.begin(),Figure.end())).c_str())!=Pair.Value->AsObject()->GetStringField(TEXT("sha256")))return Reject(TEXT("actual figure resource identity mismatch"));}
    if(!Program || !Program->officialPatch.recognized || Program->officialPatch.zone!="gz1d2" || Program->officialPatch.canonical.empty() || ei::astralscript::fingerprint(*Program)!=std::optional<std::string>(Program->officialPatch.canonical) || Script->ParseErrors || !Program->scripts.count("Lift#01") || !Program->scripts.count("Lift#11") || !Program->scripts.count("Lift#12"))return Reject(TEXT("actual canonical registered official script family required"));
    if(P.Oracle->GetStringField(TEXT("display_server"))!=TEXT("headless") || P.Oracle->GetBoolField(TEXT("rendering_device_present")) || P.Oracle->GetNumberField(TEXT("failures"))!=0)return Reject(TEXT("source behavioral oracle incomplete"));
    P.LastScriptTicks=Script->Ticks;MotionFreeze(P,this,false);
    if(LoadedSave)
    {
        TSharedPtr<FJsonObject> Resume;if(P.Case!=TEXT("midtrip") || !MotionRead(P.Output+TEXT(".resume.json"),Resume) || Resume->GetStringField(TEXT("oracle_sha256"))!=P.Digest)return Reject(TEXT("owned matching actual reload record required"));
        P.CollisionDiagnostics=Resume->GetArrayField(TEXT("collision_diagnostics"));P.Interactions=Resume->GetArrayField(TEXT("interaction_diagnostics"));P.Checks=Resume->GetArrayField(TEXT("checks"));P.Samples=Resume->GetArrayField(TEXT("samples"));P.Baseline=Resume->GetArrayField(TEXT("baseline"));P.Checkpoint=Resume->GetObjectField(TEXT("checkpoint"));P.LogicSteps=int32(Resume->GetNumberField(TEXT("logic_steps")));P.bResumed=true;P.Phase=4;
        MotionCheck(P,CatacombMotionTravelSource.IsStale() || (CatacombMotionTravelSource.IsValid() && CatacombMotionTravelSource.Get()!=GetWorld()),TEXT("actual OpenLevel replaced the source world"));
        MotionCheck(P,MotionSamePose(MotionPose(this),P.Checkpoint),TEXT("feature actual disk restores midtrip movers controls and floors before first tick"));
        MotionCheck(P,LoadedSave->bScriptState && LoadedSave->bScriptSceneState && Script->ThreadsDropped==0 && Script->ThreadsRestored>0,TEXT("actual disk restores running VM frames without drops"));
    }
    else
    {if(FPaths::FileExists(P.Output+TEXT(".resume.json")))return Reject(TEXT("fresh owned proof output required"));Script->SetVar("q.gz1d2.q03h",1);}
    P.bReady=true;MotionCheck(P,true,TEXT("CATACOMB_MOTION_FIXTURE_READY actual normal LiA GI canonical source and original movers"));MotionWrite(P);
#endif
}
void AEIPlayGameMode::CatacombMotionBeginPlay()
{
#if WITH_DEV_AUTOMATION_TESTS
    if(!CatacombMotion)return;auto& P=*CatacombMotion;if(!P.Error.IsEmpty())return;MotionCheck(P,GetWorld()->HasBegunPlay(),TEXT("normal actual BeginPlay completed"));MotionFreeze(P,this,true);
#endif
}
bool AEIPlayGameMode::CatacombMotionTick(float DeltaSeconds)
{
#if WITH_DEV_AUTOMATION_TESTS
    if(!CatacombMotion)return false;auto& P=*CatacombMotion;if(P.bDone)return true;P.Age+=DeltaSeconds;
    auto Finish=[&](){if(P.bReady){auto Active=UEIScriptSubsystem::Get(this);MotionCheck(P,Active && Active->UnknownCalls().IsEmpty(),TEXT("actual script family has no unknown native builtin calls"));}P.bDone=true;MotionWrite(P);FPlatformMisc::RequestExitWithStatus(false,P.Error.IsEmpty() && P.Failures==0?0:4);};
    if(!P.Error.IsEmpty() || P.Failures || P.Age>60){if(P.Age>60)P.Error=TEXT("native motion wallclock timeout");Finish();return true;}
    auto Script=UEIScriptSubsystem::Get(this);if(!Script || !Script->IsRunning()){P.Error=TEXT("normal script service disappeared");Finish();return true;}
    MotionCheck(P,Script->Ticks==P.LastScriptTicks,TEXT("automatic script ticks remain disabled across engine frames"));
    for(const auto& Pair:P.LastReposes)if(auto Lever=Map->FindLever(Pair.Key))MotionCheck(P,Lever->Reposes==Pair.Value,TEXT("automatic lever ticks remain disabled across engine frames"));
    if(P.Phase==5){P.LastScriptTicks=Script->Ticks;return true;} // actual engine travel pending
    if(!P.bFirstTick){MotionFreeze(P,this,true);P.bFirstTick=true;}
    struct FAction{int64 Id;double Height;int64 Next;const TCHAR* Label;};
    const FAction Common[]{{MotionCall,28.654,MotionDown,TEXT("first ascent stopped")},{MotionDown,-.3,MotionUp,TEXT("first descent stopped")},{P.Case==TEXT("recall")?MotionCall:MotionUp,28.654,MotionDown,P.Case==TEXT("recall")?TEXT("recall ascent stopped"):TEXT("moving ascent stopped")}};
    for(int32 Budget=0;Budget<8 && !P.Failures && P.Error.IsEmpty();++Budget)
    {
        if(P.Phase==0){MotionStep(P,this);if(++P.PhaseTicks==30){P.Phase=6;P.WaitUntil=P.Age+3;P.PhaseTicks=0;}continue;}
        if(P.Phase==6)
        {
            const auto Initial=MotionSourcePose(P,TEXT("initial ready"));
            if(Initial && !MotionCollisionAt(P,this) && P.Age<P.WaitUntil)break;
            MotionCheckStop(P,this,TEXT("initial ready"),false);P.Phase=1;continue;
        }
        if(P.Phase==1){if(!MotionUse(P,this,Common[P.Action].Id,Common[P.Action].Label))break;P.Phase=2;P.PhaseTicks=0;}
        if(P.Phase==2)
        {
            MotionStep(P,this);++P.PhaseTicks;
            if(P.Case==TEXT("midtrip") && P.Action==2 && P.PhaseTicks==81)
            {
                P.Checkpoint=MotionPose(this);const auto Pos=MotionPosition(Map,MotionLift);MotionCheck(P,Pos.z>-.3 && Pos.z<28.654,TEXT("feature checkpoint is actual in-flight original script SetCP"));
                MotionCheck(P,MotionSamePose(P.Checkpoint,P.Oracle->GetObjectField(TEXT("midtrip"))->GetObjectField(TEXT("checkpoint"))),TEXT("feature native checkpoint matches source mover/control/query pose"));
                const FString SavePath=EISaves::SlotPath(TEXT("catacomb-midtrip-probe"));FString UserDir;FParse::Value(FCommandLine::Get(),TEXT("UserDir="),UserDir);
                MotionCheck(P,FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(SavePath),FPaths::ConvertRelativePathToFull(UserDir)),TEXT("actual disk slot remains in owned UserDir"));
                if(P.Failures)break;MotionCheck(P,SaveToSlot(TEXT("catacomb-midtrip-probe")),TEXT("normal SaveToSlot writes actual midtrip disk save"));
                const auto Disk=Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(EISaves::StorageSlot(TEXT("catacomb-midtrip-probe")),0));
                MotionCheck(P,Disk && Disk->bScriptState && Disk->bScriptSceneState && !Disk->ScriptThreads.IsEmpty() && !Disk->ScriptSceneObjects.IsEmpty(),TEXT("actual disk bytes retain VM frames and scene memento"));P.Phase=3;P.PhaseTicks=0;continue;
            }
            if(MotionAtStop(this,Common[P.Action].Height,Common[P.Action].Next))
            {const TCHAR* Field=P.Action==0?TEXT("first_ascent_ticks"):P.Action==1?TEXT("descent_ticks"):P.Case==TEXT("recall")?TEXT("recall_ticks"):TEXT("ascent_ticks");MotionCheck(P,P.PhaseTicks==int32(P.Oracle->GetNumberField(Field)),FString(TEXT("feature original script logic stop deadline "))+Common[P.Action].Label);MotionCheckStop(P,this,Common[P.Action].Label);++P.Action;P.Phase=1;P.PhaseTicks=0;if(P.Action==3){Finish();return true;}}
            else if(P.PhaseTicks>1800){MotionCheck(P,false,FString(TEXT("feature original script reaches stop "))+Common[P.Action].Label);break;}
            continue;
        }
        if(P.Phase==3)
        {
            MotionStep(P,this);++P.PhaseTicks;P.Baseline.Add(MakeShared<FJsonValueObject>(MotionPose(this)));
            if(P.PhaseTicks>1800){MotionCheck(P,false,TEXT("feature uninterrupted midtrip control reaches upper stop"));break;}
            if(!MotionAtStop(this,28.654,MotionDown))continue;
            MotionCheck(P,P.PhaseTicks==int32(P.Oracle->GetObjectField(TEXT("midtrip"))->GetNumberField(TEXT("baseline_ticks"))),TEXT("feature native remaining tick deadline matches source oracle"));
            MotionCheckStop(P,this,TEXT("moving ascent stopped"));if(P.Failures)break;
            auto Resume=MakeShared<FJsonObject>();Resume->SetStringField(TEXT("oracle_sha256"),P.Digest);Resume->SetArrayField(TEXT("checks"),P.Checks);Resume->SetArrayField(TEXT("samples"),P.Samples);Resume->SetArrayField(TEXT("collision_diagnostics"),P.CollisionDiagnostics);Resume->SetArrayField(TEXT("interaction_diagnostics"),P.Interactions);Resume->SetArrayField(TEXT("baseline"),P.Baseline);Resume->SetObjectField(TEXT("checkpoint"),P.Checkpoint);Resume->SetNumberField(TEXT("logic_steps"),P.LogicSteps);
            FString Text;FJsonSerializer::Serialize(Resume,TJsonWriterFactory<>::Create(&Text));if(!FFileHelper::SaveStringToFile(Text,*(P.Output+TEXT(".resume.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)){P.Error=TEXT("native baseline receipt write failed");break;}
            CatacombMotionTravelSource=GetWorld();P.Phase=5;UGameplayStatics::OpenLevel(this,FName(*GetWorld()->GetOutermost()->GetName()),true,TEXT("game=play?EILoad=catacomb-midtrip-probe"));break;
        }
        if(P.Phase==4)
        {
            if(P.ResumeIndex>=P.Baseline.Num()){MotionCheck(P,false,TEXT("feature resumed original script overshot source remaining deadline"));break;}
            MotionStep(P,this);MotionCheck(P,MotionSamePose(MotionPose(this),P.Baseline[P.ResumeIndex]->AsObject(),.00001),TEXT("feature restored tick equals uninterrupted original mover/control/query sequence"));++P.ResumeIndex;
            if(P.ResumeIndex==P.Baseline.Num())
            {MotionCheck(P,MotionAtStop(this,28.654,MotionDown),TEXT("feature restored original script reaches same stop deadline"));MotionCheckStop(P,this,TEXT("moving ascent stopped"));Finish();return true;}
        }
    }
    P.LastScriptTicks=Script->Ticks;P.LastReposes.Reset();for(const auto& Pair:Map->AllLevers())if(Pair.Value)P.LastReposes.Add(Pair.Key,Pair.Value->Reposes);
    if(P.Failures || !P.Error.IsEmpty())Finish();return true;
#else
    return false;
#endif
}
