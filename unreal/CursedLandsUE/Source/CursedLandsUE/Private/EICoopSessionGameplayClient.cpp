#include "EICoopSessionPlayerController.h"
#include "EICoopZoneAhead.h"
#include "EICoopBroadcast.h"
#include "EICoopSessionSubsystem.h"
#include "EIScriptSubsystem.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionGameplayWire.h"
#include "EICoopSessionGameplayProbe.h"
#include "EICoopFrontend.h"
#include "EICoopMenuDriver.h"
#include "EIOptions.h"
#include "EIText.h"
#include "EICoopState.h"
#include "EICoopReplica.h"
#include "EIDaylightSubsystem.h"
#include "EIHUD.h"
#include "EITouchActions.h"
#include "EIPlayGameState.h"
#include "EIMapActor.h"
#include "EIGameData.h"
#include "Engine/World.h"
#include "Engine/NetConnection.h"
#include "Misc/ScopeExit.h"
#include "Misc/CommandLine.h"
#include "EIWorldPresentation.h"

void AEICoopSessionPlayerController::AcceptServerIdentity(const FString& Name,const FString& Prototype) {
    if(HasAuthority()){LocalName=Name;LocalCharacter=Prototype;}
}
void AEICoopSessionPlayerController::ServerSessionCharacter_Implementation(const FString& CharacterPrototype) {
    if(!EICoopSessionIdentity::GameplayRequested())return;
    auto Session=UEICoopSessionSubsystem::Get(this);
    if(!Session || !Session->ChooseCharacter(this,CharacterPrototype)) {
        CloseGameplay(TEXT("session character choice refused"));if(auto Connection=GetNetConnection())Connection->Close();
    }
}
bool AEICoopSessionPlayerController::HasGameplayBaseline() const {
    if(Failed || !GameplayActive)return false;
    if(GetNetMode()==NM_Client)return CoopClient->Baseline && IncomingGameplay.ready() && ReplicaMap && ReplicaMap->TerrainData() && ReplicaMap->GetTerrainMaterial();
    auto Session=UEICoopSessionSubsystem::Get(this);int64 CommandOwner=-1;
    return Session && Session->GameplayReady() && Session->ReadOwner(this,CommandOwner) && CommandOwner==0;
}
int64 AEICoopSessionPlayerController::BaselinesInstalled() const {return CoopClient?int64(CoopClient->Baselines):0;}
bool AEICoopSessionPlayerController::HasGameplayPresentation() const {
    // The replicas drawn before a same-world re-baseline stay on screen until its rows are in.
    return HasGameplayBaseline() || (bHeldPresentation && !Failed && GetNetMode()==NM_Client && ReplicaMap && !Replicas.IsEmpty());
}
void AEICoopSessionPlayerController::EnableGameplayPresentation() {
    if(!IsLocalController() || !HasGameplayBaseline())return;
    ResetIgnoreMoveInput();ResetIgnoreLookInput();
    if (!GuestDirect.Entity && (bBaselineNewWorld || !HUDFieldBlocked()))
    {
        // The host's field input mode with its confine_mouse lock (CL-386); a same-world re-baseline under a
        // covering screen keeps that screen's input.
        bShowMouseCursor=true;
        FieldInputMode();
    }
    if(!GetHUD())ClientSetHUD(AEIHUD::StaticClass());RefreshHUD();
    FlushGuestTutorials();
    // TouchActions for a guest (touch_actions.gd): the host's install (FieldTouchActions, CL-386) with the guest's bar;
    // a host's own seat has its AEIPlayerController's bar.
    if(GetNetMode()==NM_Client)FieldTouchActions(GuestTouch,[this]{return SNew(SEITouchActions).Guest(this);});
}
void AEICoopSessionPlayerController::ActivateLocalGameplay() {
    if(!HasAuthority() || !IsLocalController() || GetNetConnection())return;
    auto Session=UEICoopSessionSubsystem::Get(this);int64 CommandOwner=-1;
    if(!Session || !Session->GameplayReady() || !Session->ReadOwner(this,CommandOwner) || CommandOwner!=0)return;
    GameplayActive=true;EnableGameplayPresentation();
    // CL-139: under the guests' hold the cover stays; TickWorldHold lifts it when the world runs again.
    if(EICoopSessionIdentity::MenuSession()) {
        if(Session->HoldingWorld())Session->bHostCoverHeld=true;
        else EICoopBroadcast::GuestLoadEnd(*this);
    }
}
void AEICoopSessionPlayerController::CloseGameplay_Implementation(const FString& Error) {
    GameplayActive=false;Failed=true;bHeldPresentation=false;CoopClient->Baseline=false;CoopClient->Error=Error;
    ResetProjectileVisuals();
    LastHitFeedback=0;
    ResetHitFeedbackPresentation();
    PendingTutorials.Reset();
    ResetGuestPanelDetails();
    if (auto* Hud = Cast<AEIHUD>(GetHUD())) Hud->ResetGuestTutorialContext();
    EICoopBroadcast::GuestLost(*this);
    IncomingGameplay.abort();PendingRows.Reset();SetIgnoreMoveInput(true);SetIgnoreLookInput(true);
    FInputModeUIOnly Input;SetInputMode(Input);CancelHUDTarget();
    UE_LOG(LogTemp,Display,TEXT("Native session gameplay closed: %s"),*Error);
    if(auto Frontend=UEICoopFrontend::Get(this);Frontend && GetNetMode()==NM_Client)Frontend->SessionClosed(EIText::T(TEXT("The connection to the host was lost.")));
}
ei::coophud::Context AEICoopSessionPlayerController::HUDContext() const {
    if(!HasGameplayPresentation())return {};
    if(GetNetMode()==NM_Client)return {uint64(CoopClient->Epoch),CoopClient->LocalPlayer,true};
    auto Session=UEICoopSessionSubsystem::Get(this);return {uint64(Session->WorldEpoch()),0,true};
}
const ei::unitview::Record* AEICoopSessionPlayerController::HUDView(int64 Entity) {
    if(!HasGameplayPresentation())return nullptr;if(GetNetMode()==NM_Client)return ReadView(Entity);
    auto Session=UEICoopSessionSubsystem::Get(this);return Session?Session->GameplayView(Entity):nullptr;
}
int64 AEICoopSessionPlayerController::HUDQuickCastTarget(const ei::unitview::Record& Caster)
{
    if (GetNetMode() != NM_Client || !EICoopSessionIdentity::MenuSession()) return INDEX_NONE;
    if (!HasGameplayBaseline()
        || GuestState.TutorialEpoch != CoopClient->Epoch || GuestState.TutorialHero != CoopClient->Owned
        || Caster.identity.epoch != uint64(CoopClient->Epoch)
        // The hero or its own companions, alive or not the hero (PAR-23c899b): the host's NearestEnemy finds for
        // whichever party member uses the item or spell, from that member's own enemies.
        || !GuestOwnsView(Caster))
    {
        return 0;
    }
    return GuestQuickCastPick(Caster);
}
int64 AEICoopSessionPlayerController::GuestQuickCastPick(const ei::unitview::Record& Caster)
{
    // The host's own pick (AEIPlayerController::NearestEnemy, CL-344) over the host's visible-enemy list for this caster.
    const FEICoopEntityList* Enemies = GuestState.QuickCastEnemies.Find(int64(Caster.identity.entity));
    if (!Enemies) return 0;
    TArray<int64> Ids;
    std::vector<ei::unitview::Spot> Spots;
    for (const int64 Id : Enemies->Ids)
    {
        const auto* Candidate = HUDView(Id);
        if (!Candidate || !Candidate->alive || !Candidate->visible) continue;
        Ids.Add(Id);
        Spots.push_back({double(Candidate->feet[0]), double(Candidate->feet[1])});
    }
    const int32 Best = ei::unitview::nearest({double(Caster.feet[0]), double(Caster.feet[1])}, Spots);
    return Best >= 0 ? Ids[Best] : 0;
}
AActor* AEICoopSessionPlayerController::HUDSubject(int64 Entity) const {
    if(!HasGameplayPresentation())return nullptr;if(GetNetMode()==NM_Client)return PresentationActor(Entity);
    auto Session=UEICoopSessionSubsystem::Get(this);return Session?Session->GameplaySubject(Entity):nullptr;
}
TArray<int64> AEICoopSessionPlayerController::HUDSubjects() const {
    TArray<int64> Out;if(!HasGameplayPresentation())return Out;
    if(GetNetMode()==NM_Client)Replicas.GetKeys(Out);else if(auto Session=UEICoopSessionSubsystem::Get(this))Out=Session->GameplaySubjects();Out.Sort();return Out;
}
TArray<int64> AEICoopSessionPlayerController::HUDParty() {
    // A guest also lists the host's companions (party units without an owner: only the
    // host has followers), so their faces take a spell such as a quick heal.
    // Its own companions (granted to it: owner = its player, out of the host's party) come with them.
    const bool bGuest=GetNetMode()==NM_Client;const int64 Me=bGuest?int64(HUDContext().player):-2;
    TArray<int64> Out;for(const auto Id:HUDSubjects())if(const auto View=HUDView(Id);View && View->alive
        && ((View->party && (View->identity.owner>=0 || bGuest)) || (bGuest && View->identity.owner==Me)))Out.Add(Id);
    return Out;
}
bool AEICoopSessionPlayerController::HUDShownFace(int64 Entity) {
    if(HUDHero(Entity))return true;
    const auto View=GetNetMode()==NM_Client?HUDView(Entity):nullptr;
    return View && ((View->party && View->identity.owner<0) || View->identity.owner==int64(HUDContext().player));
}
bool AEICoopSessionPlayerController::HUDHero(int64 Entity) const {
    if(!HasGameplayPresentation())return false;
    if(GetNetMode()==NM_Client)return Entity==CoopClient->Owned || Entity==CoopClient->Host;
    auto Session=UEICoopSessionSubsystem::Get(this);return Session && Session->GameplayHero(Entity);
}
bool AEICoopSessionPlayerController::DispatchHUDRequest(const ei::coop::Command& Request) {
    if(!HasGameplayBaseline())return false;
    if(GetNetMode()!=NM_Client){auto Session=UEICoopSessionSubsystem::Get(this);return Session && Session->QueueLocalGameplay(this,Request);}
    if(CoopClient->Outbound>=MAX_int64 || Request.actor>uint64(MAX_int64) || Request.target>uint64(MAX_int64))return false;
    if(!Request.additionalActors.empty()) {
        SendGroupMove(++CoopClient->Outbound,CoopClient->Epoch,PendingGameplay.Zone,Request);
        return true;
    }
    ServerSessionGameplayIntent(++CoopClient->Outbound,CoopClient->Epoch,PendingGameplay.Zone,uint8(Request.action),int64(Request.actor),int64(Request.target),UTF8_TO_TCHAR(Request.spell.c_str()),FVector2D(Request.x,Request.y),Request.aim,Request.inPlace,Request.run, Request.hasView, FVector(Request.viewOffset.x,Request.viewOffset.y,Request.viewOffset.z), FVector(Request.viewDirection.x,Request.viewDirection.y,Request.viewDirection.z));return true;
}
void AEICoopSessionPlayerController::ServerSessionGameplayIntent_Implementation(int64 Sequence,int64 Epoch,const FString& Zone,uint8 Action,int64 Entity,int64 Target,const FString& Spell,const FVector2D& Goal,int32 Aim,bool InPlace,bool Run, bool HasView, const FVector& ViewOffset, const FVector& ViewDirection) {
    if(Sequence<=0 || Epoch<=0 || Entity<=0 || Target<0 || Spell.Len()>128 || Zone.Len()>128){CloseGameplay(TEXT("invalid session input framing"));if(auto Connection=GetNetConnection())Connection->Close();return;}
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->QueueGameplay(this,Sequence,Epoch,Zone,{ei::coop::Action(Action),uint64(Entity),Goal.X,Goal.Y,Run,uint64(Target),TCHAR_TO_UTF8(*Spell),Aim,InPlace,HasView,{float(ViewOffset.X),float(ViewOffset.Y),float(ViewOffset.Z)},{float(ViewDirection.X),float(ViewDirection.Y),float(ViewDirection.Z)}});
}
void AEICoopSessionPlayerController::ServerSessionGameplayAck_Implementation(int64 Epoch,int64 Baseline,int64 Roster,int64 Serial) {
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->GameplayAcknowledge(this,Epoch,Baseline,Roster,Serial);
}
void AEICoopSessionPlayerController::ClientSessionGameplayBegin_Implementation(const FEICoopManifest& Manifest,const FEICoopSessionBaseline& Header) {
    if(GetNetMode()!=NM_Client || !IsLocalController() || Failed)return;
    // Before the header check: its IncomingGameplay.begin already ends the old baseline's readiness.
    const bool bWasPresenting=HasGameplayBaseline();
    if(!ManifestReady || !EICoopSessionIdentity::SameEdition(LocalManifest,Manifest) || !ClientRoster.ready() ||
        uint64(Header.Epoch)!=ClientRoster.epoch() || uint64(Header.Roster)!=ClientRoster.revision() || Header.LocalOwner!=ClientRoster.localOwner().value ||
        !IncomingGameplay.begin(EICoopSessionWire::Header(Header))) {CloseGameplay(TEXT("invalid session baseline header"));return;}
    // LmpTravel's generation: a party placed in another zone (its own departure, AUD-039769e) gets that zone's
    // baseline in this same world; it is a new world as a travel's is.
    const bool bOtherZone=PendingGameplay.Baseline!=0 && !PendingGameplay.Zone.Equals(Header.Zone,ESearchCase::IgnoreCase);
    const bool bNewWorld=PendingGameplay.Baseline==0 || PendingGameplay.Epoch!=Header.Epoch || bOtherZone;
    // A same-world baseline refresh keeps the guest's visible field and HUD through reactivation.
    bHeldPresentation=!bNewWorld && EICoopSessionIdentity::MenuSession() && bWasPresenting;
    bBaselineNewWorld=bNewWorld;
    // A held re-baseline keeps the read views (ReadView needs Baseline): the HUD's faces, panel
    // and selection read them. Incoming motion still waits for GameplayActive.
    GameplayActive=false;if(!bHeldPresentation)CoopClient->Baseline=false;PendingGameplay=Header;PendingRows.Reset(Header.Count);
    ResetGuestPanelDetails();
    if(bNewWorld)ResetProjectileVisuals();
    LastHitFeedback=0;
    ResetHitFeedbackPresentation(bHeldPresentation);
    if(EICoopSessionIdentity::MenuSession() && bNewWorld) {
        bGuestInventoryReady=false;bPendingView=false;
        PendingTutorials.RemoveAll([Epoch=Header.Epoch](const auto& Request){return Request.Epoch < Epoch;});
        if(auto Hud=Cast<AEIHUD>(GetHUD())) {
            Hud->ResetGuestLog();
            Hud->ResetGuestTutorialContext();
        }
        if(auto GS=GetWorld()->GetGameState<AEIPlayGameState>()) {
            GS->Messages.Reset();
            ++GS->MessagesAdded;
            GS->TrophyIds.Reset();GS->TrophyCounts.Reset();++GS->TrophyRevision;  // a new zone's finds
        }
        EICoopBroadcast::GuestLoadBegin(*this,PendingGameplay.Zone);
    }
    FEICoopSessionGameplayProbe::BeforeBaseline(*this);
}
void AEICoopSessionPlayerController::ClientSessionGameplayChunk_Implementation(int64 Epoch,int64 Baseline,const TArray<FEICoopSessionSpawn>& Rows) {
    if(GetNetMode()!=NM_Client || !IsLocalController() || Failed)return;
    if(Epoch!=PendingGameplay.Epoch || Baseline!=PendingGameplay.Baseline || Rows.IsEmpty() || Rows.Num()>8 || PendingRows.Num()+Rows.Num()>PendingGameplay.Count){CloseGameplay(TEXT("invalid session baseline chunk"));return;}
    for(const auto& Row:Rows)if(!EICoopViewWire::ValidPose(Row.Motion) || !IncomingGameplay.append(EICoopSessionWire::Row(Row,Epoch,PendingGameplay.Serial))) {CloseGameplay(TEXT("invalid session baseline entity"));return;}
    PendingRows.Append(Rows);
}
bool AEICoopSessionPlayerController::InstallGameplayActors() {
    if(!IncomingGameplay.seal() || PendingRows.Num()!=PendingGameplay.Count)return false;
    TMap<int64,TObjectPtr<AEICoopReplica>> Next;TArray<TWeakObjectPtr<AEICoopReplica>> Created;
    AEIMapActor* NewMap=nullptr;bool Committed=false;
    ON_SCOPE_EXIT {if(!Committed){for(auto Weak:Created)if(auto Actor=Weak.Get())Actor->Destroy();if(NewMap)NewMap->Destroy();}};
    FString RenderMode=GuestRenderMode;
    // Another zone in this same world: a new map replaces the shown one once this baseline commits.
    const FString MapKey=PendingGameplay.Map+TEXT("|")+PendingGameplay.Mob;
    const bool bReplaceMap=ReplicaMap && bBaselineNewWorld && !ReplicaMapKey.IsEmpty() && ReplicaMapKey!=MapKey;
    if(!ReplicaMap || bReplaceMap) {
        // Load audit LDP: the map built when the host announced this zone, when the header names the same one.
        bool bEnvironment=false;
        NewMap = EICoopZoneAhead::Take(*GetWorld(),PendingGameplay.Map,PendingGameplay.Mob,RenderMode,bEnvironment);
        if (!NewMap) {
            // The campaign environment is the world's, once (a replaced map keeps it).
            if (!bEnvironment && !bReplaceMap) RenderMode = EIWorldPresentation::SpawnCampaignEnvironment(*GetWorld());
            NewMap = EIWorldPresentation::SpawnCampaignMap(*GetWorld(), false);
            if (!NewMap) return false;
            FString Error;
            if(!NewMap->LoadMap(UEIGameDataSubsystem::DefaultRoot(),PendingGameplay.Map,PendingGameplay.Mob,false,false,Error))return false;
        }
        if(!NewMap->TerrainData() || !NewMap->GetTerrainMaterial() || NewMap->Stats.FindRef(TEXT("quantized_height_cells"))<=0 ||
            NewMap->Stats.FindRef(TEXT("mob_objects"))<=0 || NewMap->Stats.FindRef(TEXT("placed_parts"))<=0)return false;

    }
    for(const auto& Row:PendingRows) {
        // A held unit keeps its actor (and figure, and playback): only the read view restarts.
        if(AEICoopReplica* Held=bHeldPresentation && !NewMap?Replicas.FindRef(Row.Motion.Entity).Get():nullptr;IsValid(Held)) {
            if(!Held->RebaseReadView(EICoopSessionWire::Metadata(Row.View,PendingGameplay.Epoch),Row.Motion,PendingGameplay.Serial))return false;
            Next.Add(Row.Motion.Entity,Held);++HeldReplicasReused;continue;
        }
        auto Actor=GetWorld()->SpawnActor<AEICoopReplica>();if(!Actor)return false;Created.Add(Actor);
        if(!Actor->InitializeReadView(EICoopSessionWire::Metadata(Row.View,PendingGameplay.Epoch),Row.Motion,PendingGameplay.Serial))return false;
        Next.Add(Row.Motion.Entity,Actor);
    }
    if(!IncomingGameplay.commit())return false;
    for(const auto& Pair:Replicas)if(Pair.Value && Next.FindRef(Pair.Key)!=Pair.Value)Pair.Value->Destroy();Replicas=MoveTemp(Next);
    if(NewMap) {
        if(ReplicaMap && ReplicaMap!=NewMap) {
            for(const auto& Actor:GuestSceneActors)if(AActor* A=Actor.Get())A->Destroy();
            GuestSceneActors.Reset();
            ReplicaMap->Destroy();
            ++ReplicaMapsReplaced;
        }
        ReplicaMap=NewMap;ReplicaMapKey=MapKey;GuestRenderMode=RenderMode;AppliedWaterLevels.Reset();
    }
    GuestTornadoRevision=-1;GuestEffectRevision=-1;CoopClient->PendingEffects.Reset();  // the next rows are this baseline's
    SceneryLeverRevision=SceneryObjectRevision=-1;if(NewMap)bGuestQuestMobApplied=false;
    if (EICoopSessionIdentity::MenuSession())
    {
        if (auto* Day = UEIDaylightSubsystem::Get(this))
        {
            Day->StartReplica(PendingGameplay.Zone, PendingGameplay.Map, ReplicaMap->SizeEI());
            // CL-160: the host's hour from the baseline, through the same sync as every later guest view; the
            // replica showed the guest's own clock until the first view arrived.
            if (PendingGameplay.WorldHour >= 0.0f)
            {
                if (auto* Script = UEIScriptSubsystem::Get(this)) Script->WorldHour = PendingGameplay.WorldHour;
                Day->SyncReplicaHour(PendingGameplay.WorldHour);
            }
        }
        // The zone's local presentation, once per map: wind, scenery effects, grass, ambient life.
        if (NewMap)
        {
            EIWorldPresentation::ActivateCampaignRenderer(*GetWorld(), RenderMode);
            InstallGuestPresentation();
        }
    }
    auto& State=*CoopClient;State.Fences.clear();
    for(const auto& Row:PendingRows){if(Row.Motion.Entity==PendingGameplay.Owned)State.BaselineOwnedWireFeet=State.LastOwnedWireFeet=State.LastOwnedPresentedFeet=Row.Motion.Feet;auto& Fence=State.Fences[Row.Motion.Entity];Fence.prepare(uint64(PendingGameplay.Epoch));Fence.baseline(uint64(PendingGameplay.Epoch),uint64(PendingGameplay.Serial));}
    State.Epoch=PendingGameplay.Epoch;State.BaselineSerial=PendingGameplay.Serial;State.Owned=PendingGameplay.Owned;State.Host=PendingGameplay.Host;State.LocalPlayer=PendingGameplay.LocalOwner;
    State.Baseline=true;State.ManifestReady=true;State.InitPhase=EEICoopClientPhase::BaselineReady;
    // The hold lasts to the host's activation: HasGameplayBaseline waits for GameplayActive.
    PendingRows.Reset();++State.Baselines;Committed=true;return true;
}
void AEICoopSessionPlayerController::ClientSessionGameplayEnd_Implementation(int64 Epoch,int64 Baseline) {
    if(GetNetMode()!=NM_Client || !IsLocalController() || Failed)return;
    if(Epoch!=PendingGameplay.Epoch || Baseline!=PendingGameplay.Baseline || !InstallGameplayActors()) {CloseGameplay(TEXT("session baseline real presentation commit failed"));return;}
    if(EICoopMenuDriver::Enabled() && EICoopMenuDriver::HoldGameplayAck(Epoch,Baseline,
        [Weak=TWeakObjectPtr<AEICoopSessionPlayerController>(this),Epoch,Baseline,
         Roster=PendingGameplay.Roster,Serial=PendingGameplay.Serial]{
            if(auto PC=Weak.Get();PC && !PC->Failed && PC->PendingGameplay.Epoch==Epoch
                && PC->PendingGameplay.Baseline==Baseline)
                PC->ServerSessionGameplayAck(Epoch,Baseline,Roster,Serial);
        }))return;
    ServerSessionGameplayAck(Epoch,Baseline,PendingGameplay.Roster,PendingGameplay.Serial);
}
void AEICoopSessionPlayerController::ClientSessionGameplayActive_Implementation(int64 Epoch,int64 Baseline) {
    if(GetNetMode()!=NM_Client || !IsLocalController() || Failed || !IncomingGameplay.ready() ||
        Epoch!=PendingGameplay.Epoch || Baseline!=PendingGameplay.Baseline)return;
    GameplayActive=true;bHeldPresentation=false;EnableGameplayPresentation();
    // Load audit LDP: the guest's zone-change timing (travel start to this line) in its log.
    UE_LOG(LogTemp,Display,TEXT("Native session gameplay active: zone %s epoch %lld"),*PendingGameplay.Zone,Epoch);
    // LoadingScreen (CLIENT): the cover ClientSessionGameplayBegin raised ends with the activation
    // (Godot frames 9 and 10); only the local-authority path ended it, so a guest played under it.
    if(EICoopSessionIdentity::MenuSession())EICoopBroadcast::GuestLoadEnd(*this);
    if(auto Frontend=UEICoopFrontend::Get(this))Frontend->GameplayActive(this);
    // Game.attach_world (the seats' shared flow, CL-177): select the hero, and the camera goes to it and follows it.
    // The guest only followed with cam_follow on and never moved there, so a load left its old view.
    if(EICoopSessionIdentity::MenuSession() && CoopClient->Owned>0 && bBaselineNewWorld) {
        FieldAttachWorld();
        FieldZoneView(PendingGameplay.Zone,PendingGameplay.Entrance);  // PAR-8b08698: the host's rule, this seat's camera
    }
}
void AEICoopSessionPlayerController::ClientSessionGameplayMetadata_Implementation(int64 Epoch,const TArray<FEICoopSessionView>& Rows) {
    if(GetNetMode()!=NM_Client || !HasGameplayBaseline() || Epoch!=CoopClient->Epoch || Rows.Num()>8)return;
    for(const auto& Row:Rows)if(auto Actor=Replicas.FindRef(Row.Shape.Entity)) {
        const auto Decision=Actor->ApplyReadViewMetadata(EICoopSessionWire::Metadata(Row,Epoch));
        if(Decision==ei::coopview::Decision::Invalid){CloseGameplay(TEXT("invalid session reliable metadata"));return;}
        if(Decision==ei::coopview::Decision::Accepted)CoopClient->Fences[Row.Shape.Entity].snapshot(uint64(Epoch),Actor->MotionSerial());
    }
}

void AEICoopSessionPlayerController::InstallGuestReplica(int64 Id,AEICoopReplica* Actor) {
    Replicas.Add(Id,Actor);
    TArray<AEICoopReplica::FEffect> Rows;
    if(CoopClient->PendingEffects.RemoveAndCopyValue(Id,Rows))Actor->ApplyEffects(Rows);
}

void AEICoopSessionPlayerController::ClientSessionGameplayEntities_Implementation(int64 Epoch,int64 Baseline,int64 Serial,const TArray<FEICoopSessionSpawn>& Added,const TArray<int64>& Removed) {
    if(GetNetMode()!=NM_Client || !HasGameplayBaseline() || Epoch!=PendingGameplay.Epoch || Baseline!=PendingGameplay.Baseline)return;
    if(Serial<=0 || Added.Num()+Removed.Num()>8){CloseGameplay(TEXT("invalid entity delta"));return;}
    std::vector<ei::coopgame::Row> DeltaRows;
    std::vector<uint64_t> DeltaRemoved;
    for(const auto& Row:Added)DeltaRows.push_back(EICoopSessionWire::Row(Row,Epoch,Serial));
    for(const int64 Id:Removed)DeltaRemoved.push_back(uint64_t(Id));
    if(!IncomingGameplay.validDelta(uint64(Epoch),uint64(Baseline),DeltaRows,DeltaRemoved)){CloseGameplay(TEXT("invalid entity delta fence"));return;}
    TSet<int64> Seen;
    TMap<int64,TObjectPtr<AEICoopReplica>> Created;
    bool Committed=false;
    ON_SCOPE_EXIT {if(!Committed)for(const auto& Pair:Created)if(Pair.Value)Pair.Value->Destroy();};
    for(const int64 Id:Removed) {
        if(Id<=0 || Id==CoopClient->Owned || Id==CoopClient->Host || Seen.Contains(Id) || !Replicas.Contains(Id)) {CloseGameplay(TEXT("invalid entity retirement"));return;}
        Seen.Add(Id);
    }
    for(const auto& Row:Added) {
        const int64 Id=Row.Motion.Entity;
        if(Id<=0 || Seen.Contains(Id) || Replicas.Contains(Id) || Replicas.Num()-Removed.Num()+Created.Num()>=int32(ei::coopgame::MaxRows)) {CloseGameplay(TEXT("invalid entity introduction"));return;}
        Seen.Add(Id);
        auto* Actor=GetWorld()->SpawnActor<AEICoopReplica>();
        if(!Actor){CloseGameplay(TEXT("entity allocation failed"));return;}
        Created.Add(Id,Actor);
        if(!Actor->InitializeReadView(EICoopSessionWire::Metadata(Row.View,Epoch),Row.Motion,Serial)) {CloseGameplay(TEXT("invalid entity presentation"));return;}
    }
    if(!IncomingGameplay.delta(uint64(Epoch),uint64(Baseline),DeltaRows,DeltaRemoved)){CloseGameplay(TEXT("entity delta commit failed"));return;}
    for(const int64 Id:Removed) {
        if(auto* Actor=Replicas.FindRef(Id).Get())Actor->Destroy();
        Replicas.Remove(Id);CoopClient->PendingEffects.Remove(Id);CoopClient->Fences.erase(uint64(Id));
    }
    for(const auto& Pair:Created) {
        InstallGuestReplica(Pair.Key,Pair.Value);
        auto& Fence=CoopClient->Fences[uint64(Pair.Key)];Fence.prepare(uint64(Epoch));Fence.baseline(uint64(Epoch),uint64(Serial));
    }
    Committed=true;
}

void AEICoopSessionPlayerController::ClientSessionGameplayProbeStage_Implementation(int32 Phase,int64 Target,const FVector2D& Goal,const FString& Spell) {
    if(GetNetMode()==NM_Client && IsLocalController())FEICoopSessionGameplayProbe::Stage(*this,Phase,Target,Goal,Spell);
}
void AEICoopSessionPlayerController::ClientSessionGameplayProbeFinished_Implementation(const FString& Error) {
    if(GetNetMode()==NM_Client && IsLocalController())FEICoopSessionGameplayProbe::Complete(*this,Error);
}
