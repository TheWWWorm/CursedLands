#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionGameMode.h"
#include "EICoopSessionState.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopInternal.h"
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "EIGameMode.h"
#include "EIPlayGameMode.h"
#include "EIScriptSubsystem.h"
#include "EISkyDome.h"
#include "EIUnit.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/HUD.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "HAL/ThreadSafeCounter.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PostProcessVolume.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace {
struct FCoopLobbyHudSpawnLog : FOutputDevice {
    FThreadSafeCounter MissingClass;
    FCoopLobbyHudSpawnLog(){GLog->AddOutputDevice(this);}
    ~FCoopLobbyHudSpawnLog(){GLog->RemoveOutputDevice(this);}
    void Serialize(const TCHAR* Message,ELogVerbosity::Type Verbosity,const FName& Category) override {
        if(Verbosity==ELogVerbosity::Warning && Category==FName(TEXT("LogSpawn")) && FString(Message).Contains(TEXT("SpawnActor failed because no class")))MissingClass.Increment();
    }
    bool CanBeUsedOnAnyThread() const override{return true;}
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopSessionFoundationTest,"CursedLands.Coop.Session.NativeFoundation",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopSessionFoundationTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI=nullptr;
    if(GEngine)for(const auto& Context:GEngine->GetWorldContexts())if(auto World=Context.World();World && World->GetGameInstance()){GI=World->GetGameInstance();break;}
    if(!TestNotNull(TEXT("actual native game instance"),GI))return false;
    auto Service=GI->GetSubsystem<UEICoopSessionSubsystem>();
    if(!TestNotNull(TEXT("actual registered persistent session subsystem"),Service))return false;
    if(!TestNull(TEXT("unrelated normal game has no active V4 session"),Service->HostRoster()))return false;
    const auto OriginalName=Service->PendingLocalName;const auto OriginalIdentity=Service->IdentityPlayer;
    const auto OriginalWorld=GI->GetWorld();const int32 PlayerCount=GI->GetNumLocalPlayers();
    auto Viewport=GI->GetGameViewportClient();if(!TestTrue(TEXT("real viewport game-instance identity without invented dimensions"),Viewport && Viewport->GetGameInstance()==GI))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    auto Other=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestTrue(TEXT("two actual isolated worlds"),World && Other))return false;
    ULocalPlayer* Local=nullptr;APlayerController* Host=nullptr;APlayerController* Borrowed=nullptr;
    ON_SCOPE_EXIT
    {
        Service->ReleaseWorld(World);
        Service->PendingLocalName=OriginalName;Service->IdentityPlayer=OriginalIdentity;
        if(Host)Host->Player=nullptr;if(Borrowed)Borrowed->Player=nullptr;
        if(Local){Local->PlayerRemoved();Local->PlayerController=nullptr;Local->ViewportClient=nullptr;}
        for(auto Fixture:{World,Other})
        {
            const bool Begun=Fixture->HasBegunPlay();TestEqual(TEXT("actual EndPlay precedes world destruction"),Fixture->EndPlay(EEndPlayReason::Quit),Begun);
            Fixture->DestroyWorld(false);if(GEngine->GetWorldContextFromWorld(Fixture))GEngine->DestroyWorldContext(Fixture);
            TestNull(TEXT("isolated engine context removed"),GEngine->GetWorldContextFromWorld(Fixture));
        }
        TestTrue(TEXT("shared GI owner and real player list unchanged"),GI->GetWorld()==OriginalWorld && GI->GetNumLocalPlayers()==PlayerCount);
        TestNull(TEXT("fixture releases only its bound session world"),Service->HostRoster());
    };
    for(auto Fixture:{World,Other})
    {
        auto& Context=GEngine->CreateNewWorldContext(EWorldType::Game);Context.SetCurrentWorld(Fixture);Fixture->SetGameInstance(GI);
        Fixture->InitializeActorsForPlay(FURL());TestTrue(TEXT("actors initialized before controllers without OwningGI rebind"),Fixture->AreActorsInitialized() && Context.OwningGameInstance==nullptr);
    }
    Host=World->SpawnActor<APlayerController>();Borrowed=World->SpawnActor<APlayerController>();
    auto Unbound=World->SpawnActor<APlayerController>();auto Foreign=Other->SpawnActor<APlayerController>();auto NoConnection=World->SpawnActor<AEICoopSessionPlayerController>();
    if(!TestTrue(TEXT("actual initialized controller actors"),Host && Borrowed && Unbound && Foreign && NoConnection && Host->IsActorInitialized()))return false;
    Local=NewObject<ULocalPlayer>(GEngine);Local->PlayerAdded(Viewport,INDEX_NONE);Local->PlayerController=Host;Host->Player=Local;Borrowed->Player=Local;
    TestTrue(TEXT("Engine ClassWithin and reciprocal identity are real"),Local->GetOuter()->IsA(Local->GetClass()->ClassWithin) && Local->GetPlayerController(World)==Host && Local->GetGameInstance()==GI);
    TestFalse(TEXT("no unbound input identity can set session display value"),Service->SetLocalIdentity(nullptr,TEXT("Guest")));
    TestTrue(TEXT("normal local frontend may supply explicit Unicode identity"),Service->SetLocalIdentity(Local,TEXT("Гость üЖ")));
    TestEqual(TEXT("persistent identity follows actual LocalPlayer without owner guess"),Service->LocalIdentity(Local),FString(TEXT("Гость üЖ")));
    // Real initialized lobby actor and real local controller. The inherited
    // BlueprintNativeEvent entry works against both fixed and old classes.
    auto Lobby=World->SpawnActor<AEICoopSessionGameMode>();
    if(!TestNotNull(TEXT("actual fresh roster-only lobby actor"),Lobby))return false;
    const auto PlayerStateBefore=Host->GetPlayerState<APlayerState>();
    const bool SpectatorBefore=PlayerStateBefore && PlayerStateBefore->IsOnlyASpectator();
    TestNull(TEXT("fresh lobby controller starts with no HUD"),Host->GetHUD());
    {
        FCoopLobbyHudSpawnLog Observed;
        struct {APlayerController* NewPlayer;} Arguments{Host};
        Lobby->ProcessEvent(Lobby->FindFunctionChecked(FName(TEXT("InitializeHUDForPlayer"))),&Arguments);
        TestEqual(TEXT("roster-only lobby never attempts null-class HUD spawn"),Observed.MissingClass.GetValue(),0);
    }
    TestNull(TEXT("lobby intentionally installs no gameplay HUD"),Host->GetHUD());
    TestTrue(TEXT("lobby presentation preserves the same PlayerState"),Host->GetPlayerState<APlayerState>()==PlayerStateBefore);
    TestEqual(TEXT("lobby presentation never marks a player spectator"),PlayerStateBefore && PlayerStateBefore->IsOnlyASpectator(),SpectatorBefore);
    TestTrue(TEXT("lobby presentation preserves reciprocal local-player identity"),Host->Player==Local && Local->PlayerController==Host && Local->GetPlayerController(World)==Host);
    Lobby->Destroy();
    FEICoopManifest Manifest;Manifest.Protocol=4;Manifest.Campaign=TEXT("cursed_lands");Manifest.Content=TEXT("fixture-only-content");Manifest.Rules=TEXT("fixture-only-V4-lobby");
    ei::cooprost::Document Roster;Roster.characters.push_back({ei::cooprost::Host,{"Host","host","host"},"Hero",true});
    for(int64 Index=1;Index<=8;++Index){const auto Name="reserved"+std::to_string(Index);Roster.characters.push_back({ei::cooprost::Owner{Index},{Name,Name,Name},"Mercenary",true});}
    Roster.characters.push_back({ei::cooprost::Owner{9000000000LL},{"Гость üЖ","гость üж","гость üж"},"Mercenary",true});
    FString Error;
    TestFalse(TEXT("capacity7 is rejected without clamping"),Service->ConfigureServer(World,Manifest,Roster,7,Error));TestNull(TEXT("bad configuration never publishes authority"),Service->HostRoster());
    auto OldManifest=Manifest;OldManifest.Protocol=3;
    TestFalse(TEXT("V3 cannot configure V4 native session"),Service->ConfigureServer(World,OldManifest,Roster,6,Error));
    if(!TestTrue(TEXT("actual subsystem accepts explicit valid signed64 roster"),Service->ConfigureServer(World,Manifest,Roster,6,Error)))return false;
    TestFalse(TEXT("foreign controller cannot bind host"),Service->BindLocalHost(Foreign));
    TestFalse(TEXT("unbound controller cannot bind host"),Service->BindLocalHost(Unbound));
    TestFalse(TEXT("borrowed local-player pointer cannot bind host"),Service->BindLocalHost(Borrowed));
    TestTrue(TEXT("actual reciprocal local host binds"),Service->BindLocalHost(Host));
    int64 Owner=777;TestTrue(TEXT("host owner read uses signed64 explicit ledger"),Service->ReadOwner(Host,Owner) && Owner==0);
    TestFalse(TEXT("borrowed pointer cannot read host privilege"),Service->ReadOwner(Borrowed,Owner));TestEqual(TEXT("missing owner stays explicit none"),Owner,int64(-1));
    TestEqual(TEXT("host-alone counts as one connected"),Service->Connected(),1);
    TestTrue(TEXT("six-connected capacity permits pending guests"),Service->HasPendingCapacity());
    TestFalse(TEXT("no actual UNetConnection means no remote registration"),Service->RegisterRemote(NoConnection));
    TestEqual(TEXT("V3 is refused before even untrusted name processing"),uint8(Service->Hello(NoConnection,OldManifest,FString::ChrN(300,TEXT('x')))),uint8(EEICoopSessionReply::Protocol));
    TestEqual(TEXT("V4 still needs actual authenticated connection"),uint8(Service->Hello(NoConnection,Manifest,TEXT("Guest"))),uint8(EEICoopSessionReply::Unauthenticated));
    TestEqual(TEXT("invalid RPC caller does not become a second peer"),Service->Connected(),1);
    const auto Projection=Service->HostRoster();if(!TestNotNull(TEXT("real native host projection"),Projection))return false;
    TestTrue(TEXT("reserved historical owner exceeds both seat5 and int32"),Projection->owners().back().owner.value==9000000000LL);
    TestFalse(TEXT("no placeholder Start without a real backend"),Service->CanStart(Host));
    int32 Starts=0;bool Succeed=false;
    TestTrue(TEXT("trusted world installs actual backend dispatch"),Service->BindGameplayStart(World,[&](UWorld* Actual,const ei::cooprost::Document& Saved,FString& Out)
    {++Starts;TestTrue(TEXT("backend receives actual world and unchanged durable history"),Actual==World && Saved.characters.back().owner.value==9000000000LL);return Succeed;}));
    TestTrue(TEXT("host-alone Start needs no artificial guest"),Service->CanStart(Host));
    TestFalse(TEXT("borrowed pointer cannot invoke backend"),Service->RequestStart(Borrowed,Error));TestEqual(TEXT("foreign privilege invokes zero callbacks"),Starts,0);
    TestFalse(TEXT("backend refusal does not mark world started"),Service->RequestStart(Host,Error));TestEqual(TEXT("one real backend callback attempted"),Starts,1);
    TestTrue(TEXT("refused start remains eligible for deliberate retry"),Service->CanStart(Host));Succeed=true;
    TestTrue(TEXT("host-alone native Start dispatches bound backend"),Service->RequestStart(Host,Error));TestEqual(TEXT("exactly two deliberate backend calls"),Starts,2);
    TestFalse(TEXT("completed Start is not dispatched twice"),Service->RequestStart(Host,Error));TestEqual(TEXT("no duplicate start callback"),Starts,2);
    // Actual native actor/controller boundary for the read-only script owner
    // seam. This does not pretend the fixture supplied a loaded campaign/B0.
    auto OwnerBoundaryUnit=[](UWorld* Target) {
        auto Unit=Target->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),FTransform::Identity,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if(Unit){Unit->AutoPossessAI=EAutoPossessAI::Disabled;Unit->SetActorEnableCollision(false);Unit->FinishSpawning(FTransform::Identity);Unit->SetActorTickEnabled(false);}
        return Unit;
    };
    auto Hero=OwnerBoundaryUnit(World);auto Unknown=OwnerBoundaryUnit(World);
    auto ForeignHero=OwnerBoundaryUnit(Other);auto GameplayMode=World->SpawnActor<AEIPlayGameMode>();
    if(!TestTrue(TEXT("real isolated unit and mode identities"),Hero && Unknown && ForeignHero && GameplayMode))return false;
    uint64 ObservedEpoch=999;bool HumanHero=true;Owner=777;
    TestFalse(TEXT("lobby/no gameplay never guesses control from a party flag"),Service->ReadControlledHuman(Hero,Owner,ObservedEpoch,&HumanHero));
    TestTrue(TEXT("all refused output privilege is cleared"),Owner==-1 && ObservedEpoch==0 && !HumanHero);
    auto& Authority=*Service->Authority;
    const uint64 SourceId=uint64(Other->GetUniqueID())+1,TargetId=uint64(World->GetUniqueID())+1;
    TestTrue(TEXT("fixture exercises actual lease API to current world"),Authority.WorldLease.begin(SourceId,1) && Authority.WorldLease.adopt(1,SourceId,TargetId) && Authority.WorldLease.complete(TargetId));
    auto Gameplay=MakeShared<FEICoopSessionGameplayState>();Gameplay->Mode=GameplayMode;
    const auto CoreManifest=EICoopBridge::Portable(Authority.Manifest);Gameplay->Core=MakeUnique<ei::coop::Authority>(CoreManifest);
    TestTrue(TEXT("actual current core world"),Gameplay->Core->begin_world(Authority.Epoch,"fixture",{0,0,100,100}));
    Gameplay->Core->grant(1,0);Gameplay->Core->allow_world_commands();Gameplay->Ready=true;
    Gameplay->Entities.Add(1,Hero);Gameplay->EntityForUnit.Add(Hero,1);Gameplay->OwnerEntity.Add(0,1);Authority.Gameplay=Gameplay;
    TestTrue(TEXT("real reciprocal local identity and core grant return host0 before B0"),Service->ReadControlledHuman(Hero,Owner,ObservedEpoch,&HumanHero) && Owner==0 && ObservedEpoch==Authority.Epoch && HumanHero);
    const auto OwnerBoundaryRules=Authority.Manifest.Rules;Authority.Manifest.Rules+=TEXT("foreign");
    TestFalse(TEXT("foreign core/session manifest cannot borrow current grants"),Service->ReadControlledHuman(Hero,Owner,ObservedEpoch,&HumanHero));Authority.Manifest.Rules=OwnerBoundaryRules;
    TestFalse(TEXT("unmapped actor never inherits control"),Service->ReadControlledHuman(Unknown,Owner,ObservedEpoch,&HumanHero));
    Gameplay->EntityForUnit.Add(ForeignHero,1);
    TestFalse(TEXT("foreign-world actor cannot borrow entity grant"),Service->ReadControlledHuman(ForeignHero,Owner,ObservedEpoch,&HumanHero));
    Gameplay->Entities[1]=Unknown;
    TestFalse(TEXT("inverse actor mapping must match actual owner actor"),Service->ReadControlledHuman(Hero,Owner,ObservedEpoch,&HumanHero));Gameplay->Entities[1]=Hero;
    Authority.Host=Borrowed;
    TestFalse(TEXT("borrowed local controller reciprocal identity remains refused"),Service->ReadControlledHuman(Hero,Owner,ObservedEpoch,&HumanHero));Authority.Host=Host;
    Gameplay->Core->grant(1,MAX_int64);
    TestFalse(TEXT("MAX signed64 grant cannot impersonate authenticated host0"),Service->ReadControlledHuman(Hero,Owner,ObservedEpoch,&HumanHero));Gameplay->Core->grant(1,0);
    Authority.Host.Reset();
    TestFalse(TEXT("retained core grant is not connected human control"),Service->ReadControlledHuman(Hero,Owner,ObservedEpoch,&HumanHero));Authority.Host=Host;
    TestTrue(TEXT("new core generation starts independently"),Gameplay->Core->begin_world(Authority.Epoch+1,"fixture",{0,0,100,100}));Gameplay->Core->grant(1,0);
    TestFalse(TEXT("stale authority/core epoch never grants control"),Service->ReadControlledHuman(Hero,Owner,ObservedEpoch,&HumanHero));
    TestTrue(TEXT("every refusal clears prior successful outputs"),Owner==-1 && ObservedEpoch==0 && !HumanHero);
    Authority.Gameplay.Reset();
    // This fixture makes no six-socket, gameplay-world or UI claim. The actual
    // NetDriver/RPC/roster multi-process cases are required after build/grant.
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopReplicaDaylightTest, "CursedLands.Coop.Session.ReplicaDaylight",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopReplicaDaylightTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
            {
                Game = Open->GetGameInstance();
                break;
            }
    const auto* Data = Game ? Game->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
    if (!TestTrue(TEXT("base campaign reference data is open"), Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))) return false;
    const struct
    {
        const TCHAR* Zone;
        const TCHAR* Map;
        FVector2D Size;
        bool bCave;
    } Cases[] = {
        {TEXT("gz1g"), TEXT("zone1"), FVector2D(256.0, 192.0), false},
        {TEXT("gz5g"), TEXT("zone5_1"), FVector2D(64.0, 96.0), true},
    };
    for (const auto& Case : Cases)
    {
        const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
            .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (!TestNotNull(TEXT("isolated replica environment world"), World)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->SetGameInstance(Game);
        ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
        auto* Day = UEIDaylightSubsystem::Get(World);
        auto* Script = UEIScriptSubsystem::Get(World);
        if (!TestTrue(TEXT("daylight and host clock mirrors exist"), Day && Script)) return false;
        EISpawnEnvironment(World, true);
        Script->WorldHour = 8.5f;  // first accepted host hour before the baseline commit
        TestNull(TEXT("the generic guest environment alone has no border fog"), Day->BorderMaterial.Get());
        if (!TestTrue(TEXT("committed replica starts the original zone daylight"), Day->StartReplica(Case.Zone, Case.Map, Case.Size))) return false;
        TestEqual(TEXT("replica selects the requested map.txt zone"), FString(UTF8_TO_TCHAR(Day->Zone.id.c_str())), FString(Case.Zone));
        TestEqual(TEXT("outdoor and cave lighting follow the zone"), Day->bCave, Case.bCave);
        TestTrue(TEXT("the zone lights were read"), Day->bLightsFound);
        TestEqual(TEXT("initial host hour reaches daylight"), Day->ShownHour, 8.5f);
        auto* Border = Day->BorderMaterial.Get();
        if (!TestNotNull(TEXT("production border post-process material"), Border)) return false;
        const FLinearColor Size = Border->K2_GetVectorParameterValue(TEXT("MapSize"));
        TestEqual(TEXT("replica map dimensions feed the fog"), FVector2D(Size.R, Size.G), Case.Size);
        TestEqual(TEXT("campaign border has the normal width"), Size.B, ei::gfx::BorderFog);
        TestEqual(TEXT("lower sky continues the gameplay border"), Size.A, 1.0f);
        TestEqual(TEXT("border pass enabled"), Border->K2_GetScalarParameterValue(TEXT("Enable")), 1.0f);
        const auto CountBorderBlendables = [&]()
        {
            int32 Count = 0;
            for (TActorIterator<APostProcessVolume> Volume(World); Volume; ++Volume)
                for (const FWeightedBlendable& Blendable : Volume->Settings.WeightedBlendables.Array)
                    if (Blendable.Object == Border && Blendable.Weight > 0.0f) ++Count;
            return Count;
        };
        TestEqual(TEXT("one active post-process blendable owns the border"), CountBorderBlendables(), 1);
        const FLinearColor FirstColour = Border->K2_GetVectorParameterValue(TEXT("FogColour"));
        const int32 FirstApplies = Day->Applies;
        const auto FirstDome = Day->SkyDome;
        TestTrue(TEXT("an accepted rebaseline can reuse the installed daylight"), Day->StartReplica(Case.Zone, Case.Map, Case.Size));
        TestTrue(TEXT("rebaseline reuses the same sky and border"), FirstDome == Day->SkyDome && Border == Day->BorderMaterial.Get());
        TestEqual(TEXT("rebaseline does not add a blendable"), CountBorderBlendables(), 1);
        TestEqual(TEXT("rebaseline does not run the setup again"), Day->Applies, FirstApplies);
        Script->WorldHour = 22.0f;
        Day->Tick(0.1f);
        TestEqual(TEXT("guest daylight does not tick from a local clock"), Day->ShownHour, 8.5f);
        Day->SyncReplicaHour(Script->WorldHour);
        TestEqual(TEXT("new host hour reaches the replica"), Day->ShownHour, 22.0f);
        TestEqual(TEXT("new host hour applies once"), Day->Applies, FirstApplies + 1);
        TestEqual(TEXT("caves keep their fixed fog while outdoor fog follows the hour"),
            Border->K2_GetVectorParameterValue(TEXT("FogColour")).Equals(FirstColour), Case.bCave);
        Day->SyncReplicaHour(Script->WorldHour);
        TestEqual(TEXT("unchanged host hour avoids another apply"), Day->Applies, FirstApplies + 1);
    }
    return !HasAnyErrors();
}
#endif
