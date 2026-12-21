#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopGameMode.h"
#include "EICoopPlayerController.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIUnit.h"
#include "EIPlayerController.h"
#include "EIUnitAI.h"
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopViewProducerTest,"CursedLands.Coop.Replica.MetadataProducer",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopViewProducerTest::RunTest(const FString& Parameters)
{
    if(!TestNotNull(TEXT("native engine registry"),GEngine))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("actual isolated authority world"),World))return false;
    auto& Context=GEngine->CreateNewWorldContext(EWorldType::Game);
    Context.SetCurrentWorld(World);
    TestTrue(TEXT("fixture context does not rebind a shared game instance"),Context.OwningGameInstance==nullptr);
    ON_SCOPE_EXIT
    {
        const bool Begun=World->HasBegunPlay();
        TestEqual(TEXT("actual EndPlay precedes world destruction"),World->EndPlay(EEndPlayReason::Quit),Begun);
        TestFalse(TEXT("fixture has ended before world destruction"),World->HasBegunPlay());
        World->DestroyWorld(false);
        if(GEngine->GetWorldContextFromWorld(World))GEngine->DestroyWorldContext(World);
        TestNull(TEXT("fixture removes its engine world context"),GEngine->GetWorldContextFromWorld(World));
    };
    // Register real controllers through normal actor initialization. This does
    // not call BeginPlay/StartPlay or start the opt-in hosted simulation.
    World->InitializeActorsForPlay(FURL());
    if(!TestTrue(TEXT("world actors initialized before controller spawn"),World->AreActorsInitialized()))return false;
    TestTrue(TEXT("initialized fixture retains its actual engine context"),GEngine->GetWorldContextFromWorld(World)!=nullptr);
    TestFalse(TEXT("component fixture does not start hosted gameplay"),World->HasBegunPlay());
    auto Mode=World->SpawnActor<AEICoopGameMode>();
    auto Unit=World->SpawnActor<AEIUnit>();
    auto PC=World->SpawnActor<AEICoopPlayerController>();
    if(!TestTrue(TEXT("actual native mode unit and receiver"),Mode && Unit && PC))return false;
    TestTrue(TEXT("real controller completes native initialization"),PC->IsActorInitialized());
    TestTrue(TEXT("native controller is registered with its world"),World->GetFirstPlayerController()==PC);
    Unit->Figure->SetRate(1.25f);
    World->GetWorldSettings()->SetTimeDilation(55.f/27.f);
    const auto FastPose=EICoopViewWire::CaptureMotion(*Unit,20,1);
    TestEqual(TEXT("host animation is projected onto the real snapshot clock at 2x"),FastPose.Rate,1.25f*(55.f/27.f));
    TestEqual(TEXT("camera idle uses the same authority stance on guest"),FastPose.EyeIdleClip,Unit->EyeIdleClip());
    TestEqual(TEXT("camera action policy has authority state on guest"),FastPose.InActionClip,Unit->InActionClip());
    World->GetWorldSettings()->SetTimeDilation(1.f);
    auto& S=*Mode->CoopAuthority;
    const ei::coop::Manifest Manifest{3,"cursed_lands","fixture-content","fixture-rules"};
    S.Core=MakeUnique<ei::coop::Authority>(Manifest);S.Core->begin_world(1,"gz1g",{0,0,100,100});
    S.Core->grant(20,1);S.Entities.Add(20,Unit);S.Loaded=true;
    Unit->Stats.MaxHP=30;Unit->Stats.MaxMana=12;Unit->HP=18;Unit->Mana=7;Unit->bPlayerUnit=true;
    Unit->Stats.InfoScale=1.37f;Unit->Stats.Altitude=.42f;
    Unit->SetNameSource(TEXT("Original source"),{ei::unitview::NameKind::Literal,"Original source"});
    const auto First=Mode->MetadataFor(20,Unit);
    TestEqual(TEXT("initial stable metadata version"),First.Version,int64(1));
    TestEqual(TEXT("ownership comes from actual authority grant"),First.Owner,1);
    TestTrue(TEXT("native reliable producer carries actual runtime panel scale"),First.HasPanelScale && First.InfoScale==1.37f && First.Altitude==.42f);
    const auto FirstDecoded=EICoopViewWire::Decode(First,1);
    TestTrue(TEXT("actual receiver decode retains explicit display metadata"),FirstDecoded.hasPanelScale && FirstDecoded.infoScale==1.37f && FirstDecoded.altitude==.42f);
    {
        // What an unusable spell lacks crosses the wire, so the guest's refusal names it as the host's (FieldSpellRefused).
        auto Unfit=First;FEICoopKnownSpell Slot;Slot.Code=TEXT("lightning");Slot.Usable=false;
        Slot.Needs.Add({TEXT("elemental"),3,8});Slot.Needs.Add({FString(),5,12});Unfit.Spells={Slot};
        const auto Seen=EICoopViewWire::Decode(Unfit,1);
        TestTrue(TEXT("an unusable spell's needs reach the guest's view"),Seen.spells.size()==1 && !Seen.spells[0].usable && Seen.spells[0].needs.size()==2
            && Seen.spells[0].needs[0].skill=="elemental" && Seen.spells[0].needs[0].have==3 && Seen.spells[0].needs[0].need==8
            && Seen.spells[0].needs[1].skill.empty() && Seen.spells[0].needs[1].need==12);
    }
    Unit->Stats.LegSegment=4;Unit->Stats.FootprintType=2;Unit->Stats.bFirstStepRight=true;Unit->Stats.Detonation=1.75f;
    const auto Ground=EICoopViewWire::Capture(*Unit,20,1);
    const auto GroundDecoded=EICoopViewWire::Decode(Ground,1);
    TestTrue(TEXT("computed ground style crosses the real wire adapter"),GroundDecoded.ground.legSegment==4 && GroundDecoded.ground.footprintType==2 && GroundDecoded.ground.firstStepRight && GroundDecoded.ground.detonation==1.75f);
    const auto Standing=EICoopViewWire::CaptureMotion(*Unit,20,1);
    Unit->Stance=2;const auto Crawling=EICoopViewWire::CaptureMotion(*Unit,20,1);
    TestEqual(TEXT("stance reaches shared motion record"),EICoopViewWire::Decode(Crawling,1,2).stance,uint8(2));
    TestFalse(TEXT("stance-only change cannot be suppressed as idle motion"),EICoopViewWire::SameMotionState(Standing,Crawling));
    auto BadStance=Crawling;BadStance.Stance=3;TestFalse(TEXT("undefined posture is rejected before presentation"),EICoopViewWire::ValidPose(BadStance));
    Unit->Stance=0;Unit->Stats.LegSegment=First.LegSegment;Unit->Stats.FootprintType=First.FootprintType;Unit->Stats.bFirstStepRight=First.FirstStepRight;Unit->Stats.Detonation=First.Detonation;
    const auto BeforeHUD=Unit->GetActorTransform();const float BeforeHP=Unit->HP,BeforeMana=Unit->Mana;
    const auto HUDView=Mode->ReadHUDView(20);
    if(!TestNotNull(TEXT("actual host presentation record without fake gameplay actor"),HUDView))return false;
    TestEqual(TEXT("host HUD uses real grant, not host0 fallback"),HUDView->identity.owner,int64(1));
    TestEqual(TEXT("host HUD record retains actual maximum pool"),HUDView->maxHealth,30.f);
    TestTrue(TEXT("host HUD native actor identity preserved"),Mode->HUDSubject(20)==Unit);
    TestNull(TEXT("unknown entity cannot invent a presentation actor"),Mode->HUDSubject(999));
    TestFalse(TEXT("party/ownership alone do not invent declared hero role"),Mode->HUDHero(20));
    S.GuestEntity=20;
    TestTrue(TEXT("explicit authoritative hero declaration is used"),Mode->HUDHero(20));
    TestFalse(TEXT("missing zero hero is never displayed"),Mode->HUDHero(0));
    TestTrue(TEXT("presentation reads preserve real gameplay transform and pools"),Unit->GetActorTransform().Equals(BeforeHUD) && Unit->HP==BeforeHP && Unit->Mana==BeforeMana);

    Unit->SetActorLocation(FVector(300,200,100));Unit->HP=17;Unit->Mana=6;
    const auto MotionOnly=Mode->MetadataFor(20,Unit);
    TestEqual(TEXT("pose and current pools do not churn stable metadata"),MotionOnly.Version,First.Version);
    Unit->SetNameSource(TEXT("Changed source"),{ei::unitview::NameKind::Literal,"Changed source"});Unit->Stats.MaxHP=60;
    const auto Changed=Mode->MetadataFor(20,Unit);
    TestEqual(TEXT("real runtime stable changes increment independent version"),Changed.Version,int64(2));
    TestEqual(TEXT("current source name is transported without localizing"),Changed.NameValue,FString(TEXT("Changed source")));
    TestEqual(TEXT("real maximum pool change is transported"),Changed.MaxHealth,60.f);
    TestEqual(TEXT("unchanged stable metadata keeps version"),Mode->MetadataFor(20,Unit).Version,int64(2));
    Unit->Side=99;
    TestEqual(TEXT("presentation faction never changes explicit ownership"),Mode->MetadataFor(20,Unit).Owner,1);
    S.Core->grant(20,0);
    const auto Regrant=Mode->MetadataFor(20,Unit);
    TestEqual(TEXT("actual changed grant is a reliable metadata change"),Regrant.Owner,0);
    TestEqual(TEXT("changed actual grant increments metadata version"),Regrant.Version,int64(3));
    Unit->Stats.InfoScale=1.71f;
    const auto Rescaled=Mode->MetadataFor(20,Unit);
    TestEqual(TEXT("runtime display-scale change increments reliable metadata version"),Rescaled.Version,Regrant.Version+1);
    TestEqual(TEXT("new scale is captured from live unit rather than prototype"),Rescaled.InfoScale,1.71f);
    const auto Ungranted=World->SpawnActor<AEIUnit>();Ungranted->bPlayerUnit=true;Ungranted->Side=Unit->Side;
    Ungranted->Stats.MaxHP=30;Ungranted->Stats.MaxMana=12;S.Entities.Add(30,Ungranted);
    TestEqual(TEXT("party flag and same side never invent missing player0 grant"),Mode->MetadataFor(30,Ungranted).Owner,-1);
    // A second peer's baseline ticket remains valid after unrelated motion or
    // another peer advances the global unreliable serial.
    TestTrue(TEXT("actual core admits receiver"),S.Core->admit(42,1,Manifest));
    auto& Peer=S.Peers.AddDefaulted_GetRef();Peer.Controller=PC;Peer.Connection=42;Peer.PlayerSlot=1;Peer.Hello=true;Peer.BaselineSerial=100;
    S.Serial=1000;
    Mode->BaselineReady(PC,1,99);
    TestFalse(TEXT("wrong peer baseline serial is refused"),Peer.Ready);
    Mode->BaselineReady(PC,2,100);
    TestFalse(TEXT("old ticket cannot acknowledge a different world"),Peer.Ready);
    Mode->BaselineReady(PC,1,100);
    TestTrue(TEXT("per-peer baseline ticket survives global motion advance"),Peer.Ready);
    TestEqual(TEXT("one actual baseline acknowledgment"),S.BaselineAcks,1);
    Mode->BaselineReady(PC,1,100);
    TestEqual(TEXT("duplicate readiness acknowledgment is idempotent"),S.BaselineAcks,1);
    S.Core->begin_world(2,"gz1g",{0,0,100,100});
    S.Core->grant(20,1);S.GuestEntity=20;S.Probe=true;
    Peer.Ready=false;Peer.BaselineSerial=1001;
    Mode->BaselineReady(PC,2,1001);
    TestTrue(TEXT("actual epoch2 readiness retains stale control instead of unsafe immediate RPC"),Peer.PendingStaleProbe);
    TestEqual(TEXT("stale control is not consumed before a send-ready tick"),Peer.StaleProbe.pending(),size_t(0));
    auto Body=World->SpawnActor<AEIUnit>();Body->bPlayerUnit=false;Body->Stats.MaxHP=50;Body->HP=50;
    // CL-700: a guest must receive the same input readiness and contact counter as the host.
    auto CheckCombat=[&](const TCHAR* Label,bool Ready,uint32 Contacts)
    {
        const auto Host=EIUnitView::ReadCombat(*Body);
        const auto Guest=EICoopViewWire::Decode(EICoopViewWire::CaptureMotion(*Body,99,1),1,1);
        TestTrue(Label,Host.ready==Ready && Host.contacts==Contacts &&
            Guest.attackReady==Host.ready && Guest.directContacts==Host.contacts);
    };
    if(auto* Controller=Body->GetController())Controller->UnPossess();
    CheckCombat(TEXT("no controller"),false,0);
    auto* CombatAI=World->SpawnActor<AEIUnitAI>();
    if(!TestNotNull(TEXT("combat controller"),CombatAI))return false;
    CombatAI->Possess(Body);
    CheckCombat(TEXT("ready"),true,0);
    CombatAI->DirectContacts=7;
    CheckCombat(TEXT("contact change"),true,7);
    Body->HoldActionAtLeast(1.f);
    CheckCombat(TEXT("busy"),false,7);
    Body->Kill();
    Body->HoldActionAtMost(0.f);
    CheckCombat(TEXT("dead"),false,Body->GetController()?7u:0u);
    const auto Corpse=EICoopViewWire::Capture(*Body,99,-1);
    TestEqual(TEXT("lootable body fact crosses native adapter"),EICoopViewWire::Decode(Corpse,1).targetTraits,uint8(1));
    Body->bPlayerUnit=true;Body->bPet=false;Body->bScriptControlled=false;
    auto* Host = World->SpawnActor<AEIPlayerController>();
    if (!TestNotNull(TEXT("host roster for the fallen unit"), Host)) return false;
    World->AddController(Host);
    TestEqual(TEXT("a detached character is neither loot nor a party target"), EICoopViewWire::Capture(*Body,99,-1).TargetTraits, uint8(0));
    Host->AddMember(Body);
    TestEqual(TEXT("party hero body is distinct from loot"),EICoopViewWire::Capture(*Body,99,-1).TargetTraits,uint8(2));
    Body->bScriptControlled=true;
    // Session.lootable spares heroes only: a script-controlled body is loot, still no revival candidate (AUD-53514b3).
    TestEqual(TEXT("script-controlled corpse is lootable, not a party revival candidate"),EICoopViewWire::Capture(*Body,99,-1).TargetTraits,uint8(1));
    return true;
}
#endif
