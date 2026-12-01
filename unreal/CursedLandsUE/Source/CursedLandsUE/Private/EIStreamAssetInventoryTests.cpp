#if WITH_DEV_AUTOMATION_TESTS
#include "EIStreamAssetInventory.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/GarbageCollection.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStreamInventoryLifecycleTest,"CursedLands.Development.Rendering.StreamAssetInventoryLifecycle",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEIStreamInventoryLifecycleTest::RunTest(const FString& Parameters)
{
 const int32 Baseline=FEIStreamAssetInventory::LiveScopes();const auto Report=MakeShared<FJsonObject>();FString Output;FParse::Value(FCommandLine::Get(),TEXT("EIStreamInventoryReport="),Output);
 ON_SCOPE_EXIT{Report->SetBoolField(TEXT("automation_errors_present"),HasAnyErrors());if(!Output.IsEmpty()){FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));FFileHelper::SaveStringToFile(Json,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);}};
 if(!TestNotNull(TEXT("native world registry"),GEngine))return false;
 const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
 UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
 if(!TestNotNull(TEXT("isolated rooted lifecycle world"),World))return false;GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
 ON_SCOPE_EXIT{if(World){World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);}};
 {
  FEIStreamAssetInventory First(250000,8192,0),Peer(250000,8192,0,true);
  TestFalse(TEXT("disabled diagnostic scope has no event window"),First.BeginEvents());TestTrue(TEXT("disabled path allocates no event ledger"),First.Events()==nullptr);TestTrue(TEXT("explicit diagnostic window begins"),Peer.BeginEvents());
  TestEqual(TEXT("two independent actual listener scopes"),FEIStreamAssetInventory::LiveScopes(),Baseline+2);
  TestTrue(TEXT("fixture world is actually rooted"),World->IsRooted());TestTrue(TEXT("fixture borrows no game instance"),World->GetGameInstance()==nullptr);
  const auto Before=First.Sample(FPlatformTime::Seconds(),true);TestTrue(TEXT("bounded initial membership observed"),Before.membershipKnown);
  const auto Epoch=First.MembershipEpoch();const auto PeerEpoch=Peer.MembershipEpoch();
  auto Texture=NewObject<UTexture2D>(World,FName(TEXT("StreamInventoryTransient")),RF_Transient);TWeakObjectPtr<UTexture2D> Weak=Texture;
  if(!TestNotNull(TEXT("real transient resource-class UObject"),Texture))return false;
  TestTrue(TEXT("creation callback observed metadata-only epoch"),First.MembershipEpoch()>Epoch && Peer.MembershipEpoch()>PeerEpoch);
  const auto Added=First.Sample(FPlatformTime::Seconds(),true);
  TestTrue(TEXT("actual completed-construction cache contains additional candidate"),Added.membershipKnown && Added.candidates>=Before.candidates+1);
  Report->SetNumberField(TEXT("before_candidates"),Before.candidates);Report->SetNumberField(TEXT("added_candidates"),Added.candidates);
  const auto StoppedEpoch=First.MembershipEpoch();First.Stop();First.Stop();TestEqual(TEXT("explicit stop idempotently unregisters one scope"),FEIStreamAssetInventory::LiveScopes(),Baseline+1);
  NewObject<UTexture2D>(World,FName(TEXT("StreamInventoryAfterStop")),RF_Transient);
  TestEqual(TEXT("stopped observer receives no new callback"),First.MembershipEpoch(),StoppedEpoch);
  const auto BeforeGc=Peer.MembershipEpoch();Texture=nullptr;CollectGarbage(RF_NoFlags);
  TestFalse(TEXT("weak cache does not keep real texture alive through GC"),Weak.IsValid());TestTrue(TEXT("live peer observes actual deletion"),Peer.MembershipEpoch()>BeforeGc);
  TestEqual(TEXT("stopped delete listener receives no GC callback"),First.MembershipEpoch(),StoppedEpoch);
  const auto AfterGc=Peer.Sample(FPlatformTime::Seconds(),true);TestTrue(TEXT("cache refresh after actual GC has known membership"),AfterGc.membershipKnown);
  Report->SetBoolField(TEXT("actual_transient_collected"),!Weak.IsValid());Report->SetBoolField(TEXT("post_gc_membership_known"),AfterGc.membershipKnown);
  {FEIStreamAssetInventory Capped(0,0,0);const auto Limited=Capped.Sample(FPlatformTime::Seconds(),true);TestTrue(TEXT("unknown cap refuses empty certification"),Limited.capped && !Limited.known() && !Limited.certifiedEmpty());}
  {FEIStreamAssetInventory LiveDiagnostic(250000,8192,0,true);TestTrue(TEXT("isolated live diagnostic arm"),LiveDiagnostic.BeginEvents());
   auto LiveTexture=NewObject<UTexture2D>(World,FName(TEXT("StreamInventoryLiveDiagnostic")),RF_Transient);LiveTexture->AddToRoot();ON_SCOPE_EXIT{LiveTexture->RemoveFromRoot();};
   TestFalse(TEXT("active window cannot certify final identity"),LiveDiagnostic.ResolveEvent(0).resolved);LiveDiagnostic.Stop();
   const auto Resolution=LiveDiagnostic.ResolveEvent(0);TestTrue(TEXT("GT classifies surviving completed create after stop"),Resolution.resolved);TestTrue(TEXT("actual class and outer paths captured after measurement"),!Resolution.className.IsEmpty()&&!Resolution.outer.IsEmpty());
  }
  World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);World=nullptr;CollectGarbage(RF_NoFlags);
  TestEqual(TEXT("stopped listener remains detached through world teardown"),First.MembershipEpoch(),StoppedEpoch);
  TestEqual(TEXT("world teardown does not corrupt independent live peer"),FEIStreamAssetInventory::LiveScopes(),Baseline+1);
  Peer.Stop();TestEqual(TEXT("peer stop before owner destruction"),FEIStreamAssetInventory::LiveScopes(),Baseline);
  const auto Ledger=Peer.Events();TestNotNull(TEXT("explicit metadata ledger retained for after-timing report"),Ledger);
  if(Ledger){TestFalse(TEXT("stop closes callback event window"),Ledger->enabled());TestTrue(TEXT("actual texture creates recorded"),Ledger->total(ei::stream_events::Type::Texture2D,ei::stream_events::Kind::Create)>=2);TestTrue(TEXT("actual GC deletes recorded"),Ledger->total(ei::stream_events::Type::Texture2D,ei::stream_events::Kind::Delete)>=1);TestTrue(TEXT("bounded fixture history fully published"),Ledger->complete());TestTrue(TEXT("actual GT events cover the closed epoch bracket"),Peer.EventHistoryComplete());}

 }
 TestEqual(TEXT("destructors leave no leaked global listener pairs"),FEIStreamAssetInventory::LiveScopes(),Baseline);
 Report->SetBoolField(TEXT("listener_pairs_returned_to_baseline"),FEIStreamAssetInventory::LiveScopes()==Baseline);Report->SetBoolField(TEXT("streaming_or_gpu_completion_claimed"),false);
 return !HasAnyErrors();
}
#endif
