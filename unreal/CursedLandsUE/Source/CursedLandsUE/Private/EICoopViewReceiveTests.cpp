#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopPlayerController.h"
#include "EICoopReplica.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopViewReceiveTest,"CursedLands.Coop.Replica.MetadataStreams",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopViewReceiveTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI=nullptr;
    if(GEngine)for(const auto& Context:GEngine->GetWorldContexts())
        if(auto World=Context.World();World && World->GetGameInstance()){GI=World->GetGameInstance();break;}
    if(!TestNotNull(TEXT("loaded native game instance"),GI))return false;
    const auto Data=GI->GetSubsystem<UEIGameDataSubsystem>();
    if(!TestTrue(TEXT("actual original data is open"),Data && Data->IsOpen()))return false;
    const auto Stats=Data->UnitStats(TEXT("Human Hero"));
    if(!TestTrue(TEXT("actual source figure exists"),Stats.bFound && !Stats.Figure.IsEmpty()))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated component world"),World))return false;
    auto& Context=GEngine->CreateNewWorldContext(EWorldType::Game);
    Context.SetCurrentWorld(World);
    const auto OriginalGIWorld=GI->GetWorld();
    World->SetGameInstance(GI);
    TestTrue(TEXT("fixture context does not rebind a shared game instance"),Context.OwningGameInstance==nullptr);
    ON_SCOPE_EXIT
    {
        const bool Begun=World->HasBegunPlay();
        TestEqual(TEXT("actual EndPlay precedes world destruction"),World->EndPlay(EEndPlayReason::Quit),Begun);
        TestFalse(TEXT("fixture has ended before world destruction"),World->HasBegunPlay());
        World->DestroyWorld(false);
        if(GEngine->GetWorldContextFromWorld(World))GEngine->DestroyWorldContext(World);
        TestNull(TEXT("fixture removes its engine world context"),GEngine->GetWorldContextFromWorld(World));
        TestTrue(TEXT("fixture leaves loaded game-instance world unchanged"),GI->GetWorld()==OriginalGIWorld);
    };
    // Register real controllers through normal actor initialization. This does
    // not call BeginPlay/StartPlay or start the opt-in hosted simulation.
    World->InitializeActorsForPlay(FURL());
    if(!TestTrue(TEXT("world actors initialized before controller spawn"),World->AreActorsInitialized()))return false;
    TestTrue(TEXT("initialized fixture retains its actual engine context"),GEngine->GetWorldContextFromWorld(World)!=nullptr);
    TestFalse(TEXT("component fixture does not start hosted gameplay"),World->HasBegunPlay());
    auto PC=World->SpawnActor<AEICoopPlayerController>();
    if(!TestNotNull(TEXT("actual replica controller"),PC))return false;
    TestTrue(TEXT("real controller completes native initialization"),PC->IsActorInitialized());
    TestTrue(TEXT("native controller is registered with its world"),World->GetFirstPlayerController()==PC);
    auto& S=*PC->CoopClient;S.Probe=true;
    auto Make=[&](int64 Entity,int32 Player)
    {
        FEICoopSpawn Row;auto& Meta=Row.View;auto& Pose=Row.Motion;
        Meta.Entity=Pose.Entity=Entity;Meta.Version=Pose.MetadataVersion=7;Meta.Owner=Player;
        Meta.NameKind=uint8(ei::unitview::NameKind::PrototypeTitle);Meta.NameValue=TEXT("Human Hero");
        Meta.Party=true;Meta.HasBody=Pose.HasBody=true;Meta.MaxHealth=30;Meta.MaxStamina=12;Meta.Radius=40;Meta.EnabledActions=15;
        Meta.Look.Prototype=TEXT("Human Hero");Meta.Look.Template=Stats.Figure;Meta.Look.Complexion=Stats.Complexion;
        Meta.Look.OwnArmors=Meta.Look.OwnWeapons=true;Meta.Look.Armors=Stats.Wears;
        if(!Stats.Weapon.IsEmpty())Meta.Look.Weapons.Add(Stats.Weapon);
        for(size_t I=0;I<6;++I){Meta.Body[I].Maximum=10;Meta.Body[I].Lethal=-5;Meta.Body[I].Type=0;Pose.Body[I].Health=10;}
        Pose.Feet=FVector(100+Entity,200,300);Pose.HP=30;Pose.Mana=12;return Row;
    };
    TArray<FEICoopSpawn> Rows{Make(10,0),Make(20,1)};
    TestTrue(TEXT("whole baseline validates server-assigned ownership"),EICoopViewWire::ValidBaseline(Rows,1,100,1,20,10));
    auto ForeignOwnerRows=Rows;ForeignOwnerRows.Add(Make(30,9));
    TestFalse(TEXT("V3 foreign metadata cannot acquire a durable V4 owner"),EICoopViewWire::ValidBaseline(ForeignOwnerRows,1,100,1,20,10));
    TestFalse(TEXT("V3 metadata decode rejects owner9 even though portable V4 views support it"),ei::coopview::valid(EICoopViewWire::Decode(ForeignOwnerRows.Last().View,1)));
    // Shared native presentation accepts a durable command owner while the
    // V3 wrapper above retains its old wire-domain fence.
    auto DurableReplica=World->SpawnActor<AEICoopReplica>();
    if(!TestNotNull(TEXT("actual durable-owner plain presentation actor"),DurableReplica))return false;
    auto DurableRow=Make(30,1);auto DurableMeta=EICoopViewWire::Decode(DurableRow.View,1);
    DurableMeta.owner=9000000000LL;DurableMeta.name={ei::unitview::NameKind::Literal,"Guest üЖ"};
    DurableMeta.spells={{"healing",true}};
    if(!TestTrue(TEXT("actual native signed64 baseline uses the full read model"),DurableReplica->InitializeReadView(DurableMeta,DurableRow.Motion,100)))return false;
    const auto DurableView=DurableReplica->ReadView();
    TestTrue(TEXT("actual body, pools, spell, equipment and name reach native read model"),DurableView && DurableView->hasBody && DurableView->maxHealth==30 && DurableView->maxStamina==12 && DurableView->body[0].maximum==10 && DurableView->spells.size()==1 && DurableView->name.value=="Guest üЖ" && DurableView->appearance.ownArmors);
    TestEqual(TEXT("native replica owner preserves more than uint32"),DurableReplica->ReadView()->identity.owner,int64(9000000000LL));
    const FVector DurableFeet=DurableReplica->GetActorLocation();const auto DurableFigure=DurableReplica->Figure.Get();
    DurableMeta.version=8;DurableMeta.owner=MAX_int64;DurableMeta.maxHealth=60;
    TestEqual(TEXT("native signed64 metadata-only update accepted"),uint8(DurableReplica->ApplyReadViewMetadata(DurableMeta)),uint8(ei::coopview::Decision::Accepted));
    TestEqual(TEXT("native owner preserves signed64 maximum"),DurableReplica->ReadView()->identity.owner,int64(MAX_int64));
    TestEqual(TEXT("native metadata-only owner change preserves actual pose"),DurableReplica->GetActorLocation(),DurableFeet);
    TestTrue(TEXT("unchanged look keeps actual figure component"),DurableReplica->Figure.Get()==DurableFigure);
    TestEqual(TEXT("native metadata-only preserves motion fence"),DurableReplica->MotionSerial(),uint64(100));
    TestTrue(TEXT("native metadata keeps damaged pools while changing maximum"),DurableReplica->HP==30 && DurableReplica->ReadView()->maxHealth==60);
    auto OverflowMeta=DurableMeta;OverflowMeta.version=uint64(MAX_int64)+1;
    TestEqual(TEXT("native pose protocol rejects metadata-version overflow before cast"),uint8(DurableReplica->ApplyReadViewMetadata(OverflowMeta)),uint8(ei::coopview::Decision::Invalid));
    DurableMeta.version=9;DurableMeta.maxHealth=-1;
    TestEqual(TEXT("invalid new metadata is rejected atomically"),uint8(DurableReplica->ApplyReadViewMetadata(DurableMeta)),uint8(ei::coopview::Decision::Invalid));
    TestTrue(TEXT("invalid metadata leaves actual owner and figure unchanged"),DurableReplica->ReadView()->identity.owner==MAX_int64 && DurableReplica->Figure.Get()==DurableFigure && DurableReplica->MetadataVersion()==8);
    DurableReplica->Destroy();
    if(!TestTrue(TEXT("actual actors install atomically"),PC->InstallViewActors(1,100,1,20,10,Rows)))return false;
    const auto Guest=PC->Replicas.FindRef(20);const auto Host=PC->Replicas.FindRef(10);
    TestTrue(TEXT("baseline presentation is a plain actor with no simulation or active smoothing"),Guest && !Guest->IsA<APawn>() && !Guest->IsActorTickEnabled());
    TestEqual(TEXT("assigned player is explicit"),PC->LocalPlayerSlot(),1);
    TestTrue(TEXT("only actually owned party view is selectable"),PC->PartyViews()==TArray<int64>{20});
    TestTrue(TEXT("host view remains inspectable without guest ownership"),PC->ReadView(10) && PC->PresentationActor(10)==Host);
    S.BaselineOwnedWireFeet=Guest->GetActorLocation();
    const auto BaselineLocation=Guest->GetActorLocation();
    auto Future=Rows[1].Motion;Future.MetadataVersion=9;Future.Feet.X=700;Future.HP=8;Future.Mana=4;Future.Body[0].Health=-4;Future.Body[0].State=3;
    PC->ClientMotion_Implementation(1,200,{Future});
    Future.Feet.X=800;Future.HP=7;Future.Mana=3;
    PC->ClientMotion_Implementation(1,201,{Future});
    TestEqual(TEXT("future versions keep one bounded pending pose"),Guest->PendingViewMotions(),1);
    TestEqual(TEXT("future version cannot consume accepted serial"),Guest->MotionSerial(),uint64(100));
    TestEqual(TEXT("future version cannot move real actor"),Guest->GetActorLocation(),BaselineLocation);
    auto Metadata=Rows[1].View;Metadata.Version=8;Metadata.MaxHealth=60;Metadata.NameKind=uint8(ei::unitview::NameKind::Literal);Metadata.NameValue=TEXT("Source name");
    PC->ReceiveViewMetadata(1,{Metadata});
    TestEqual(TEXT("independent metadata applies below motion serial"),Guest->MetadataVersion(),uint64(8));
    TestEqual(TEXT("metadata does not rewind pose"),Guest->GetActorLocation(),BaselineLocation);
    TestEqual(TEXT("metadata does not replenish actual current HP"),Guest->HP,30.f);
    TestEqual(TEXT("metadata max pool is now readable"),Guest->ReadView()->maxHealth,60.f);
    Metadata.Version=9;PC->ReceiveViewMetadata(1,{Metadata});
    TestEqual(TEXT("matching metadata releases newest future pose"),Guest->GetActorLocation(),Future.Feet);
    TestEqual(TEXT("matching future serial becomes accepted once"),Guest->MotionSerial(),uint64(201));
    TestEqual(TEXT("matching future keeps signed body damage"),Guest->ReadView()->body[0].current,-4.f);
    TestEqual(TEXT("matching future updates real current health"),Guest->HP,7.f);
    TestEqual(TEXT("queued pose updates receiver fence"),S.Fences[20].serial(),uint64(201));
    TestEqual(TEXT("queued pose counts one accepted owned frame"),S.OwnedMotionFrames,1);
    TestEqual(TEXT("pending pose drains"),Guest->PendingViewMotions(),0);
    Metadata.Version=10;Metadata.MaxStamina=24;Metadata.EnabledActions=ei::unitview::bit(ei::unitview::Action::Stop);
    PC->ReceiveViewMetadata(1,{Metadata});
    TestEqual(TEXT("metadata-only leaves motion serial intact"),Guest->MotionSerial(),uint64(201));
    TestEqual(TEXT("metadata-only preserves real stamina"),Guest->Mana,3.f);
    TestEqual(TEXT("metadata-only preserves location"),Guest->GetActorLocation(),Future.Feet);
    TestEqual(TEXT("no metadata-only pose violation"),S.MetadataPoseViolations,0);
    const auto Start=Guest->GetActorLocation();
    auto Walk=Future;Walk.MetadataVersion=10;Walk.Feet+=FVector(120,0,0);Walk.Yaw=90;
    Walk.Clip=Guest->Figure->FindClip({TEXT("cwalk"),TEXT("cwalk01")});Walk.Pose=.10f;
    if(!TestFalse(TEXT("real source walking animation is available"),Walk.Clip.IsEmpty()))return false;
    PC->ClientMotion_Implementation(1,202,{Walk});
    TestEqual(TEXT("ordinary network motion does not snap the drawn actor"),Guest->GetActorLocation(),Start);
    TestTrue(TEXT("command read view takes the accepted location immediately"),Guest->ReadView()->feet[0]==Walk.Feet.X);
    // CL-18: the pose plays back a little behind its arrival, at an even pace.
    bool bBetween=false,bTurning=false;double LastX=Start.X;bool bForward=true;
    for(int32 Frame=0;Frame<60;++Frame)
    {
        Guest->Tick(1/60.f);const FVector At=Guest->GetActorLocation();const double Yaw=Guest->GetActorRotation().Yaw;
        bBetween|=At.X>Start.X+1 && At.X<Walk.Feet.X-1;bTurning|=Yaw>1 && Yaw<89;bForward&=At.X>=LastX-.01;LastX=At.X;
    }
    TestTrue(TEXT("drawn position advances between snapshots"),bBetween);
    TestTrue(TEXT("drawn facing turns between snapshots"),bTurning);
    TestTrue(TEXT("drawn position never steps back"),bForward);
    TestTrue(TEXT("drawing reaches the exact accepted position and holds it"),
        Guest->GetActorLocation().Equals(Walk.Feet,.01) && FMath::IsNearlyEqual(Guest->GetActorRotation().Yaw,90.,.01));
    TestEqual(TEXT("playback reaching the walk pose starts its walk"),Guest->Figure->CurrentClip(),Walk.Clip);
    const float Phase=Guest->Figure->ClipTime();
    Walk.Pose=.14f;PC->ClientMotion_Implementation(1,203,{Walk});
    TestEqual(TEXT("a second walking sample does not restart the current pose"),Guest->Figure->ClipTime(),Phase);
    for(int32 Frame=0;Frame<60;++Frame)Guest->Tick(1/60.f);
    TestEqual(TEXT("a second walking sample keeps the walk's phase"),Guest->Figure->ClipTime(),Phase);
    TestTrue(TEXT("walk phase correction advances playback toward the host"),Guest->Figure->ClipRate()>Walk.Rate);
    Walk.Rate=0;Walk.Pose=.25f;
    for (int32 Serial : {204,205})
    {
        PC->ClientMotion_Implementation(1,Serial,{Walk});
        for(int32 Frame=0;Frame<60;++Frame)Guest->Tick(1/60.f);
        TestEqual(TEXT("same walk freezes at authoritative phase"),Guest->Figure->ClipTime(),.25f);
        TestEqual(TEXT("frozen rate"),Guest->Figure->ClipRate(),0.f);
    }
    Walk.Rate=55.f/27.f;Walk.Pose=.27f;
    PC->ClientMotion_Implementation(1,206,{Walk});
    for(int32 Frame=0;Frame<60;++Frame)Guest->Tick(1/60.f);
    TestTrue(TEXT("walk resumes at fast speed"),Guest->Figure->ClipRate()>=Walk.Rate);
    Walk.Visible=false;Walk.Feet.X+=80;PC->ClientMotion_Implementation(1,207,{Walk});
    TestTrue(TEXT("hidden snapshots snap and suspend interpolation"),Guest->IsHidden() && Guest->GetActorLocation()==Walk.Feet && !Guest->IsActorTickEnabled());
    Walk.Visible=true;Walk.Feet.X+=80;PC->ClientMotion_Implementation(1,208,{Walk});
    TestTrue(TEXT("reveal snaps directly to the host's position"),!Guest->IsHidden() && Guest->GetActorLocation()==Walk.Feet);
    PC->ReceiveViewMetadata(1,{Rows[1].View});
    TestEqual(TEXT("stale metadata cannot restore old max pools"),Guest->MetadataVersion(),uint64(10));
    Future.MetadataVersion=11;Future.Feet.X=900;PC->ClientMotion_Implementation(1,999,{Future});
    auto Invalid=Rows;Invalid.Last().View.MaxHealth=-1;
    TestFalse(TEXT("invalid tail prevents whole new baseline"),PC->InstallViewActors(2,300,1,20,10,Invalid));
    TestTrue(TEXT("invalid tail retains both prior actual actors"),PC->Replicas.FindRef(20)==Guest && PC->Replicas.FindRef(10)==Host);
    TestEqual(TEXT("invalid tail retains prior epoch"),PC->ReplicaEpoch(),int64(1));
    TestFalse(TEXT("assigned local player cannot be guessed from side"),PC->InstallViewActors(2,300,0,20,10,Rows));
    TestTrue(TEXT("new valid world installs all rows"),PC->InstallViewActors(2,300,1,20,10,Rows));
    const auto Next=PC->Replicas.FindRef(20);
    TestTrue(TEXT("world change replaces old actual actor"),Next!=Guest);
    TestEqual(TEXT("world change clears future pose"),Next->PendingViewMotions(),0);
    Metadata.Version=11;PC->ReceiveViewMetadata(1,{Metadata});
    PC->ClientMotion_Implementation(1,999999,{Future});
    TestEqual(TEXT("old world metadata cannot change new view"),Next->MetadataVersion(),uint64(7));
    TestEqual(TEXT("old world motion cannot poison new fence"),Next->MotionSerial(),uint64(300));
    TestTrue(TEXT("native receiver retained clean error state"),S.Error.IsEmpty());
    return true;
}
#endif
