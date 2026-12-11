#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionState.h"
#include "EICoopSessionPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformTime.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopDepartureTest,"CursedLands.Coop.Architecture.DeparturePersistence",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopDepartureTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game=nullptr;
    if(GEngine)for(const auto& C:GEngine->GetWorldContexts())if(auto* W=C.World();W && W->GetGameInstance()){Game=W->GetGameInstance();break;}
    if(!TestNotNull(TEXT("game instance"),Game))return false;
    auto* Session=Game->GetSubsystem<UEICoopSessionSubsystem>();
    if(!TestNotNull(TEXT("session"),Session))return false;
    const auto Previous=Session->Authority;auto PreviousTravel=MoveTemp(Session->WorldTravelOverride);
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);World->SetGameInstance(Game);
    ON_SCOPE_EXIT{Session->CancelHostDeparture();Session->Authority=Previous;Session->WorldTravelOverride=MoveTemp(PreviousTravel);GEngine->DestroyWorldContext(World);World->DestroyWorld(false);};
    Session->Authority=MakeShared<FEICoopSessionAuthority>();Session->Authority->World=World;Session->Authority->Epoch=7;
    auto* PC=World->SpawnActor<AEICoopSessionPlayerController>();if(!TestNotNull(TEXT("owning endpoint"),PC))return false;
    const auto* RPC=PC->GetClass()->FindFunctionByName(TEXT("ServerGuestProgressSaved"));
    TestTrue(TEXT("receipt uses authenticated reliable server endpoint"),RPC && RPC->HasAllFunctionFlags(FUNC_NetServer|FUNC_NetReliable));
    PC->ProgressOutEpoch=7;PC->ProgressOutSequence=42;
    PC->ServerGuestProgressSaved_Implementation(6,42,true);PC->ServerGuestProgressSaved_Implementation(7,43,true);PC->ServerGuestProgressSaved_Implementation(7,41,true);
    TestEqual(TEXT("old worlds and non-final sequences cannot complete departure"),PC->ProgressSavedSequence,int64(0));
    int Travels=0;Session->WorldTravelOverride=[&](UWorld* W,const FString& URL){++Travels;return W==World && URL==TEXT("game=menu");};
    const auto Start=[&]{Session->DepartureWorld=World;Session->bDepartureWasPaused=true;Session->Departure.begin(7,FPlatformTime::Seconds());Session->Departure.expect(PC->GetUniqueID(),PC->ProgressOutSequence);Session->DeparturePeers.Add({PC,uint64(PC->GetUniqueID()),PC->ProgressOutSequence});};
    Start();Session->Departure.progress(PC->GetUniqueID(),100,FPlatformTime::Seconds());Session->TickHostDeparture(0);
    TestEqual(TEXT("accepted bytes and missing persistence never travel"),Travels,0);
    PC->ServerGuestProgressSaved_Implementation(7,42,false);TestEqual(TEXT("save failure delivered"),PC->ProgressFailedSequence,int64(42));
    Start();Session->TickHostDeparture(0);TestEqual(TEXT("failed save never travels"),Travels,0);
    PC->ServerGuestProgressSaved_Implementation(7,42,true);
    TestEqual(TEXT("failure is terminal for that package"),PC->ProgressSavedSequence,int64(0));
    PC->ProgressOutSequence=43;PC->ServerGuestProgressSaved_Implementation(7,43,true);
    TestEqual(TEXT("matching saved receipt accepted"),PC->ProgressSavedSequence,int64(43));
    Start();Session->TickHostDeparture(0);TestEqual(TEXT("saved receipt permits one teardown even after socket closes"),Travels,1);
    TestFalse(TEXT("handoff consumed"),Session->HostLeavePending());
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopLmpProgressTest,"CursedLands.Coop.Architecture.LmpGuestsTakeNoProgress",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopLmpProgressTest::RunTest(const FString& Parameters)
{
    // PAR-aad2ff0: an LMP player keeps its own purse (AdoptLmpPurse) but is no CoopProgress joiner (session.gd): it takes
    // no progress package and the host's leave does not wait for its receipt. Before, the purse made it one, its frontend
    // answered "not saved" and every host leave in an LMP game with a guest failed with "(2)".
    FEICoopSessionGuest Campaign;Campaign.bOwnPurse=true;
    FEICoopSessionGuest Lmp;Lmp.bOwnPurse=true;
    FEICoopSessionGuest Shared;
    FEICoopSessionGuest Role;Role.RoleParty=TEXT("story");Role.bOwnPurse=false;Role.bNormalOwnPurse=true;
    TestTrue(TEXT("a co-op campaign player on its own purse takes packages"),TakesProgressPackages(Campaign,false));
    TestFalse(TEXT("an LMP player on its own purse takes none"),TakesProgressPackages(Lmp,true));
    TestFalse(TEXT("a player on the campaign purse takes none"),TakesProgressPackages(Shared,false));
    TestTrue(TEXT("a story role asks its normal purse"),TakesProgressPackages(Role,false));
    TestFalse(TEXT("nor does a story role in LMP"),TakesProgressPackages(Role,true));
    return !HasAnyErrors();
}
#endif
