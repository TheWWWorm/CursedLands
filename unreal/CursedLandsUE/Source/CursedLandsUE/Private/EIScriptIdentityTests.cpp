#if WITH_DEV_AUTOMATION_TESTS
#include "EIScriptSubsystem.h"
#include "EIScriptIdentity.h"
#include "EIUnit.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include "EIScript.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include <limits>
struct FEIScriptIdentityTestAccess {
 static AEIUnit* Find(UEIScriptSubsystem* S,int64 Id){const auto* P=S->ById.Find(Id);return P?P->Get():nullptr;}
 static int32 Count(UEIScriptSubsystem* S){return S->ById.Num();}
 static int64 Next(UEIScriptSubsystem* S){return S->NextPartyScriptId;}
};
namespace {
struct FIdentityTestWorld {
 UWorld* World=nullptr;
 FIdentityTestWorld(){const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
  World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
  if(World){GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);World->InitializeActorsForPlay(FURL());}}
 ~FIdentityTestWorld(){if(World){World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);}}
 AEIUnit* Unit(){auto* U=World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),FTransform::Identity,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
  if(U){U->AutoPossessAI=EAutoPossessAI::Disabled;U->SetActorEnableCollision(false);U->FinishSpawning(FTransform::Identity);U->SetActorTickEnabled(false);}return U;}
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptIdentityAcceptance,"CursedLands.Development.Campaign.ScriptIdentityAcceptance",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEIScriptIdentityAcceptance::RunTest(const FString& Parameters) {
 if(!TestNotNull(TEXT("native engine"),GEngine))return false;
 FIdentityTestWorld Source,Loaded,Arrival;
 if(!TestTrue(TEXT("actual isolated rooted worlds"),Source.World&&Loaded.World&&Arrival.World&&Source.World->IsRooted()&&Loaded.World->IsRooted()))return false;
 TestFalse(TEXT("source fixture never fakes BeginPlay"),Source.World->HasBegunPlay());TestFalse(TEXT("load fixture never fakes BeginPlay"),Loaded.World->HasBegunPlay());
 auto* Before=Source.World->GetSubsystem<UEIScriptSubsystem>();auto* After=Loaded.World->GetSubsystem<UEIScriptSubsystem>();
 auto* A=Source.Unit();auto* B=Source.Unit();auto* Map=Source.World->SpawnActor<AEIMapActor>();
 auto* A2=Loaded.Unit();auto* B2=Loaded.Unit();auto* Other=Loaded.Unit();auto* Map2=Loaded.World->SpawnActor<AEIMapActor>();
 if(!TestTrue(TEXT("real unit/map/world subsystem prerequisites"),Before&&After&&A&&B&&Map&&A2&&B2&&Other&&Map2))return false;
 const int64 Dynamic=ei::scriptidentity::DynamicBase,High=std::numeric_limits<int64>::max();
 A->ScriptId=Dynamic;B->ScriptId=High;
 if(!TestTrue(TEXT("actual Script.Start accepts provided identities"),Before->Start(Map,{}, {A,B})))return false;
 TestTrue(TEXT("actual Start preserves dynamic and full signed64 IDs"),A->ScriptId==Dynamic&&B->ScriptId==High);
 auto* Save=NewObject<UEISaveGame>();Save->Map=TEXT("script-identity-native-fixture");Save->Zone=TEXT("gz1g");
 A->SaveState(Save->Party.AddDefaulted_GetRef());B->SaveState(Save->Party.AddDefaulted_GetRef());
 TestTrue(TEXT("real SaveState tags exact runtime identity"),Save->Party[0].bHasScriptIdentity&&Save->Party[0].ScriptIdentity==Dynamic&&Save->Party[1].ScriptIdentity==High);
 FEIScriptValue Subject;Subject.Kind=uint8(ei::script::Value::Obj);Subject.Obj=Dynamic;Save->ScriptGlobals.Add(TEXT("subject"),Subject);
 if(!TestTrue(TEXT("actual serialized envelope accepts distinct nonmap actors"),EIScriptIdentity::ValidateArchive(*Save)))return false;
 const FString Slot=TEXT("Tests/ScriptIdentity-")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
 if(!TestFalse(TEXT("owned disk fixture absent"),UGameplayStatics::DoesSaveGameExist(Slot,0)))return false;
 ON_SCOPE_EXIT {if(!HasAnyErrors())UGameplayStatics::DeleteGameInSlot(Slot,0);else UE_LOG(LogTemp,Display,TEXT("ScriptIdentity failed fixture retained in slot %s"),*Slot);};
 if(!TestTrue(TEXT("actual current-version identity save written"),UGameplayStatics::SaveGameToSlot(Save,Slot,0)))return false;
 auto* Disk=Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(Slot,0));
 if(!TestNotNull(TEXT("actual identity save read from disk"),Disk))return false;
 TestTrue(TEXT("disk keeps optional IDs and raw Obj64 reference"),Disk->Version==UEISaveGame::CurrentVersion&&Disk->Party[1].ScriptIdentity==High&&Disk->ScriptGlobals[TEXT("subject")].Obj==Dynamic);
 if(!TestTrue(TEXT("legacy loader default ID assignment remains available"),After->Start(Map2,{}, {B2,A2})))return false;
 const TArray<FEIScriptIdentityBinding> ExactBindings={{A2,&Disk->Party[0]},{B2,&Disk->Party[1]}};
 if(!TestTrue(TEXT("exact record bindings restore atomically without guessing names"),After->RestoreUnitIdentities(ExactBindings)))return false;
 TestTrue(TEXT("saved Obj resolves the same actor after physical reorder"),FEIScriptIdentityTestAccess::Find(After,Disk->ScriptGlobals[TEXT("subject")].Obj)==A2&&FEIScriptIdentityTestAccess::Find(After,High)==B2);
 if(!TestTrue(TEXT("same actor roster reorder preserves IDs"),After->ReplaceParty({A2,B2})))return false;
 TestTrue(TEXT("identity remains exact after roster reorder"),A2->ScriptId==Dynamic&&B2->ScriptId==High);
 if(!TestTrue(TEXT("dynamic allocation after restore uses fresh ID"),After->ReplaceParty({A2,B2,Other})))return false;
 TestTrue(TEXT("restored DynamicBase is not reused"),Other->ScriptId==Dynamic+1);
 const int32 Count=FEIScriptIdentityTestAccess::Count(After);const int64 Next=FEIScriptIdentityTestAccess::Next(After);
 FEISavedUnit Bad=Disk->Party[0];Bad.ScriptIdentity=High;
 TestFalse(TEXT("distinct actors cannot share restored identity"),After->RestoreUnitIdentities({{A2,&Bad},{B2,&Disk->Party[1]}}));
 TestTrue(TEXT("duplicate refusal changes no actor lookup or allocator"),A2->ScriptId==Dynamic&&B2->ScriptId==High&&FEIScriptIdentityTestAccess::Find(After,Dynamic)==A2&&FEIScriptIdentityTestAccess::Count(After)==Count&&FEIScriptIdentityTestAccess::Next(After)==Next);
 Bad.ScriptIdentity=Other->ScriptId;
 TestFalse(TEXT("an unrelated current world identity cannot be displaced"),After->RestoreUnitIdentities({{A2,&Bad}}));
 TestTrue(TEXT("world conflict refuses before ID mutation"),A2->ScriptId==Dynamic&&FEIScriptIdentityTestAccess::Find(After,Other->ScriptId)==Other);
 TestFalse(TEXT("foreign-world actor cannot borrow bindings"),After->RestoreUnitIdentities({{A,&Disk->Party[0]}}));
 FEISavedUnit Legacy=Disk->Party[0];Legacy.bHasScriptIdentity=false;Legacy.ScriptIdentity=High;
 TestTrue(TEXT("missing optional tag keeps legacy fallback without aliasing"),After->RestoreUnitIdentities({{A2,&Legacy}})&&A2->ScriptId==Dynamic);
 auto* Invalid=NewObject<UEISaveGame>();Invalid->Party=Disk->Party;Invalid->Party[1].ScriptIdentity=Dynamic;
 TestFalse(TEXT("duplicate serialized actors rejected before run admission"),EIScriptIdentity::ValidateArchive(*Invalid));
 auto* Alias=NewObject<UEISaveGame>();FEISavedUnit MapRecord=Disk->Party[0];MapRecord.ScriptIdentitySpawnIndex=0;MapRecord.bZoneUnit=true;Alias->Units.Add(MapRecord);Alias->Party.Add(MapRecord);
 TestTrue(TEXT("one exact map record may also occur in Party"),EIScriptIdentity::ValidateArchive(*Alias));Alias->Party.Add(MapRecord);
 TestFalse(TEXT("two party rows cannot masquerade as one map actor"),EIScriptIdentity::ValidateArchive(*Alias));
 auto* Redeploy=NewObject<UEISaveGame>();Redeploy->bRedeploy=true;Redeploy->Party.Add(MapRecord);
 TestTrue(TEXT("redeployed party descriptor is not a locator in the current map"),EIScriptIdentity::ValidateArchive(*Redeploy));
 // CL-319: a party record is a live actor here only under the host's deploy rule (ei::training::partyRecordOnField). One
 // that waits off the field may keep an identity this zone uses again; one that deploys here may not.
 auto* Field=NewObject<UEISaveGame>();Field->Zone=TEXT("gz1g");Field->CurrentParty=TEXT("merchants");
 Field->Party.Add(Disk->Party[0]);Field->Party.Add(Disk->Party[0]);
 TestFalse(TEXT("two deployed party records cannot share an identity"),EIScriptIdentity::ValidateArchive(*Field));
 FEISavedUnit& Waits=Field->Party[1];
 Waits.bTravelWaiting=true;Waits.TravelWaitingZone=TEXT("GZ1G");
 TestTrue(TEXT("a mercenary waiting in this zone is not deployed here: its identity may repeat"),EIScriptIdentity::ValidateArchive(*Field));
 Waits.TravelWaitingZone=TEXT("bz7g");
 TestFalse(TEXT("one whose farewell was in another zone deploys here: the duplicate is refused"),EIScriptIdentity::ValidateArchive(*Field));
 Waits.bTravelWaiting=false;Waits.TravelWaitingZone.Reset();Waits.bPetRecord=true;Waits.PetParty=TEXT("merchants");
 TestFalse(TEXT("the current party's pet deploys here: the duplicate is refused"),EIScriptIdentity::ValidateArchive(*Field));
 Waits.PetParty=TEXT("hunters");
 TestTrue(TEXT("another party's pet waits: its identity may repeat"),EIScriptIdentity::ValidateArchive(*Field));
 // The host compares the party keys exactly. The validator's own copy ignored case, so it refused this save.
 Waits.PetParty=TEXT("Merchants");
 TestTrue(TEXT("a party key that differs by case is another party, as in the host's deploy"),EIScriptIdentity::ValidateArchive(*Field));
 auto* Merc=Loaded.Unit();auto* Rehired=Loaded.Unit();
 if(!TestTrue(TEXT("mercenary fixtures"),Merc&&Rehired))return false;
 const int64 Named=ei::script::nameId("merc1");Merc->MercNumber=1;Merc->ScriptId=Named;After->AddUnit(Merc);After->OnUnitRemoved(Merc);Merc->Destroy();
 Rehired->MercNumber=1;
 TestTrue(TEXT("same explicit mercenary role reclaims its named tomb"),After->ReplaceParty({A2,B2,Other,Rehired})&&Rehired->ScriptId==Named&&FEIScriptIdentityTestAccess::Find(After,Named)==Rehired);
 // AUD-ed02822: an in-place pet redeploy leaves a tomb for the collected actor; the same pet (its pet id) takes its
 // saved id back, so a script's reference finds the new actor. Another pet cannot claim it.
 auto* Pet=Loaded.Unit();auto* Redeployed=Loaded.Unit();auto* Stranger=Loaded.Unit();
 if(!TestTrue(TEXT("pet fixtures"),Pet&&Redeployed&&Stranger))return false;
 const FGuid PetKey=FGuid::NewGuid();
 Pet->bPet=Redeployed->bPet=Stranger->bPet=true;Pet->PetId=Redeployed->PetId=PetKey;Stranger->PetId=FGuid::NewGuid();
 Pet->ScriptId=4242;After->AddUnit(Pet);
 FEISavedUnit PetRecord;PetRecord.bHasScriptIdentity=true;PetRecord.ScriptIdentity=4242;PetRecord.bPetRecord=true;
 After->OnUnitRemoved(Pet);Pet->Destroy();
 TestFalse(TEXT("another pet cannot take the tomb's id"),After->RestoreUnitIdentities({{Stranger,&PetRecord,false}},true));
 TestTrue(TEXT("the redeployed pet takes its id back"),After->RestoreUnitIdentities({{Redeployed,&PetRecord,false}},true)
  &&Redeployed->ScriptId==4242&&FEIScriptIdentityTestAccess::Find(After,4242)==Redeployed);
 auto* ArrivalScript=Arrival.World->GetSubsystem<UEIScriptSubsystem>();auto* Old=Arrival.Unit();auto* New=Arrival.Unit();auto* ArrivalMap=Arrival.World->SpawnActor<AEIMapActor>();
 if(!TestTrue(TEXT("arrival fixture prerequisites"),ArrivalScript&&Old&&New&&ArrivalMap))return false;
 Old->ScriptId=77;New->ScriptId=77;ArrivalScript->AddUnit(Old);
 TestFalse(TEXT("ordinary duplicate live identities still refuse"),ArrivalScript->Start(ArrivalMap,{Old},{New}));
 TestTrue(TEXT("only exact retiring actor may release its destination identity"),ArrivalScript->Start(ArrivalMap,{Old},{New},{Old}));
 ArrivalScript->OnUnitRemoved(Old);
 TestTrue(TEXT("retiring duplicate cannot erase arriving actor lookup"),FEIScriptIdentityTestAccess::Find(ArrivalScript,77)==New);
 Old->Destroy();
 // Source pet/mercenary IDs are map-local: fresh transit actors retain Start IDs.
 auto* SourcePet=Source.Unit();auto* SourceMerc=Source.Unit();auto* DestMercNpc=Arrival.Unit();auto* FreshPet=Arrival.Unit();auto* FreshMerc=Arrival.Unit();
 if(!TestTrue(TEXT("cross-zone typed record prerequisites"),SourcePet&&SourceMerc&&DestMercNpc&&FreshPet&&FreshMerc))return false;
 SourcePet->ScriptId=77;SourcePet->SpawnIndex=7;SourcePet->TameStage=3;
 SourceMerc->ScriptId=88;SourceMerc->SpawnIndex=9;SourceMerc->MercNumber=2;
 New->SpawnIndex=0;DestMercNpc->ScriptId=88;DestMercNpc->SpawnIndex=1;
 FreshPet->bPlayerUnit=true;FreshMerc->bPlayerUnit=true;FreshMerc->MercNumber=2;FreshMerc->ScriptId=ei::script::nameId("merc2");
 if(!TestTrue(TEXT("actual Start assigns fresh pet fallback and preserves destination named merc ID"),ArrivalScript->Start(ArrivalMap,{New,DestMercNpc},{FreshPet,FreshMerc})))return false;
 const int64 PetDestinationId=FreshPet->ScriptId,MercDestinationId=FreshMerc->ScriptId;
 auto* Cross=NewObject<UEISaveGame>();New->SaveState(Cross->Units.AddDefaulted_GetRef());DestMercNpc->SaveState(Cross->Units.AddDefaulted_GetRef());
 SourcePet->SaveState(Cross->Party.AddDefaulted_GetRef());Cross->Party[0].bPetRecord=true;
 SourceMerc->SaveState(Cross->Party.AddDefaulted_GetRef());
 TestTrue(TEXT("actual origin pet merc records keep same NIDs as unrelated destination NPCs"),Cross->Party[0].ScriptIdentity==77&&Cross->Party[1].ScriptIdentity==88);
 TestTrue(TEXT("valid arrival ignores only origin party identities despite same destination NIDs"),EIScriptIdentity::ValidateArchive(*Cross,true));
 Cross->bRedeploy=true;TestTrue(TEXT("valid fresh redeploy ignores old party numeric identities"),EIScriptIdentity::ValidateArchive(*Cross,false));Cross->bRedeploy=false;
 for(int32 FreshMode=0;FreshMode<2;++FreshMode) {
  const bool IsArrival=FreshMode==0,IsRedeploy=FreshMode==1;TArray<FEIScriptIdentityBinding> FreshBindings;
  FreshBindings.Add({New,&Cross->Units[0]});FreshBindings.Add({DestMercNpc,&Cross->Units[1]});
  for(int32 I=0;I<Cross->Party.Num();++I)if(ei::scriptidentity::restorePartyIdentity(IsArrival,IsRedeploy))
   FreshBindings.Add({I==0?FreshPet:FreshMerc,&Cross->Party[I],false});
  TestTrue(TEXT("actual fresh-party scoped binding plan accepts destination snapshot"),ArrivalScript->RestoreUnitIdentities(FreshBindings,IsArrival));
  TestTrue(TEXT("same-NID source pet merc cannot replace destination owner or fresh Start IDs"),FEIScriptIdentityTestAccess::Find(ArrivalScript,77)==New&&FEIScriptIdentityTestAccess::Find(ArrivalScript,88)==DestMercNpc&&FreshPet->ScriptId==PetDestinationId&&FreshMerc->ScriptId==MercDestinationId);
 }
 // Noncolliding origin ID must also stay ignored; destination cached Obj remains exact.
 Cross->Party[0].ScriptIdentity=900;Cross->Units[0].ScriptIdentity=79;
 TArray<FEIScriptIdentityBinding> DestinationOnly={{New,&Cross->Units[0]},{DestMercNpc,&Cross->Units[1]}};
 TestTrue(TEXT("destination snapshot IDs still restore during arrival"),ArrivalScript->RestoreUnitIdentities(DestinationOnly,true));
 TestTrue(TEXT("cached destination VM object ID retains exact actor while source party ID is ignored"),FEIScriptIdentityTestAccess::Find(ArrivalScript,79)==New&&FreshPet->ScriptId==PetDestinationId&&FreshMerc->ScriptId==MercDestinationId);
 TestTrue(TEXT("successful native save case requires no graphics/frame claims"),!Source.World->HasBegunPlay()&&!Loaded.World->HasBegunPlay());
 return true;
}
#endif
