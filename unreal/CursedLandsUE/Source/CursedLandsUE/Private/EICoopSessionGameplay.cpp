#include "EITornadoes.h"
#include "EIPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EICampGrants.h"
#include "EICampaignSubsystem.h"
#include "EICoopGuest.h"
#include "EICoopCrowdProbe.h"
#include "EILmp.h"
#include "EIServerLaunch.h"
#include "EICoopSessionState.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionGameplayWire.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionCharacter.h"
#include "EICoopSessionGameplayProbe.h"
#include "EICoopCommandFacade.h"
#include "EICoopInternal.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitFog.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EIMapActor.h"
#include "EILmpWorlds.h"
#include "EIGroundMarks.h"
#include "EIGameData.h"
#include "EIScriptSubsystem.h"
#include "EIHUD.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "EngineGlobals.h"
#include "Misc/App.h"

namespace {
// CL-965: mirror PeerFence's two independent allowances in the probe counters.
void GameplaySent(FEICoopSessionGameplayState::FPeer& Peer,int32 MotionAllowance=0) {
    if(Peer.LastSendFrame!=GFrameCounter) {
        Peer.LastSendFrame=GFrameCounter;
        Peer.CallsThisFrame=Peer.MotionThisFrame=0;
    }
    if(MotionAllowance>0) {
        ++Peer.MotionThisFrame;
        Peer.MaxMotionPerFrame=FMath::Max(Peer.MaxMotionPerFrame,Peer.MotionThisFrame);
        Peer.bMotionBudgetExceeded|=Peer.MotionThisFrame>MotionAllowance;
    } else {
        ++Peer.CallsThisFrame;
        Peer.MaxCallsPerFrame=FMath::Max(Peer.MaxCallsPerFrame,Peer.CallsThisFrame);
    }
}
FEICoopSessionAuthority::FPeer* GameplayPeer(FEICoopSessionAuthority& State,const AEICoopSessionPlayerController* Controller) {
    for(auto& Peer:State.Peers)if(Peer->Controller.Get()==Controller)return Peer.Get();return nullptr;
}
void RefreshGameplayMetadata(FEICoopSessionGameplayState& Game,int64 Entity,AEIUnit& Unit) {
    ei::coop::Player Owner=-1;Game.Core->owner(uint64(Entity),Owner);
    FEICoopSessionView Value;Value.CommandOwner=Owner;Value.Shape=EICoopViewWire::Capture(Unit,Entity,-1);
    auto& Previous=Game.Metadata.FindOrAdd(Entity);
    if(Previous.Shape.Version>0) {
        Value.Shape.Version=Previous.Shape.Version;
        if(!FEICoopSessionView::StaticStruct()->CompareScriptStruct(&Previous,&Value,0)) {
            if(Value.Shape.Version>=MAX_int64){Game.Failed=true;Game.Error=TEXT("session metadata generation exhausted");return;}
            ++Value.Shape.Version;
        }
    }
    Previous=MoveTemp(Value);
}
void RetireGuestEntity(FEICoopSessionGameplayState& Game, int64 Entity, AEIUnit* Unit)
{
    if (!Entity) return;
    Game.Metadata.Remove(Entity);
    Game.EntityIds.Remove(uint64(Entity));
    Game.Entities.Remove(Entity);
    Game.HostViews.erase(Entity);
    Game.CapturedMotion.Remove(Entity);
    if (!Unit || Game.EntityForUnit.FindRef(Unit) != Entity) return;
    Game.EntityForUnit.Remove(Unit);
    if (auto* Mode = Game.Mode.Get())
    {
        if (auto* Script = UEIScriptSubsystem::Get(Mode)) Script->ForgetRemovedUnit(Unit);
        Mode->Units.Remove(Unit);
        if (Mode->Party.Remove(Unit))
            if (auto* Script = UEIScriptSubsystem::Get(Mode)) Script->RemovePartyMember(Unit);
    }
    if (auto* Controller = Unit->GetController()) Controller->Destroy();
    Unit->Destroy();
}
TSharedPtr<FEICoopSessionGameplayState> OwnerContext(FEICoopSessionAuthority& A, int64 Owner) {return EICoopOwnerContext(A,Owner);}
bool ShowsHitFeedback(const AEIUnit* Unit) {
    // A corpse can still receive the cue from its killing hit. CL-506: every hit goes to every guest, fogged or
    // script-hidden too: each seat hears it and its EIHitFeedback::Present leaves out what that seat cannot see.
    return Unit && !Unit->IsActorBeingDestroyed();
}
int64 EncodeHitFeedback(const FEICoopSessionGameplayState& Game,const FEICoopSessionGameplayState::FPeer& Peer,
                       double Now,FEICoopGuestEvent& Event) {
    Event.Kind=EEICoopGuestEvent::HitFeedback;
    Event.Entity=Peer.Header.Epoch;
    Event.Entities.Add(Peer.Header.Baseline);
    int64 Through=Peer.LastHitFeedback;
    for(const auto& Queued:Game.HitFeedback) {
        const auto& Hit=Queued.Hit;
        if(Hit.sequence<=Through)continue;
        Through=Hit.sequence;
        if(!ShowsHitFeedback(Game.Entities.FindRef(Hit.entity).Get()))continue;

        Event.Entities.Add(Hit.sequence);
        Event.Entities.Add(Hit.entity);
        Event.Numbers.Add(Hit.number);
        Event.Numbers.Add(Hit.flags);
        Event.Numbers.Add(Hit.bloodPart);
        Event.Numbers.Add(Hit.bloodType);
        Event.Names.Add(Queued.Impact);
        Event.Hours.Add(Hit.bloodLoss);
        Event.Hours.Add(float(FMath::Max(0.0,Now-Queued.Born)));
        if(Event.Hours.Num()==2*int32(ei::coopguest::HitFeedbackMaxBatch))break;
    }
    return Through;
}
FEICoopGuestEvent EncodeTornadoes(const AEITornadoes& Tornadoes,const FEICoopSessionBaseline& Baseline) {
    // session.gd's tornado replay: where each is now, a new set at once, a running set every 0.5 s against drift.
    FEICoopGuestEvent Event;
    Event.Kind=EEICoopGuestEvent::Tornadoes;
    Event.Entity=Baseline.Epoch;
    Event.Entities={Baseline.Baseline,Tornadoes.Revision()};
    Tornadoes.SaveReplica(Event.Hours);
    return Event;
}
// Under LMP the same unit can be visible on one seat and hidden on another.
void SamplePeerEffects(const FEICoopSessionGameplayState& Game,FEICoopSessionGameplayState::FPeer& Peer,int64 Owner) {
    if(Peer.EffectSample==Game.EffectSample)return;
    Peer.EffectSample=Game.EffectSample;
    TArray<FEICoopSessionGameplayState::FEffectRow> Rows;
    for(const auto& Row:Game.EffectRows) {
        const auto* U=Game.Entities.FindRef(Row.Entity).Get();
        if(!U || U->bScriptHidden || UEIUnitFogSubsystem::FoggedForPlayer(U,Owner))continue;
        Rows.Add(Row);
    }
    bool Changed=Rows.Num()!=Peer.EffectRows.Num();
    for(int32 I=0;!Changed && I<Rows.Num();++I) {
        const auto& A=Rows[I];const auto& B=Peer.EffectRows[I];
        Changed=A.Entity!=B.Entity||A.Effect!=B.Effect||A.Shown!=B.Shown||A.Ticks>B.Ticks||
            A.Strength!=B.Strength||A.bNamed!=B.bNamed;
    }
    Peer.EffectRows=MoveTemp(Rows);
    if(Changed)++Peer.EffectRevision;
}
FEICoopGuestEvent EncodeUnitEffects(const FEICoopSessionGameplayState::FPeer& Game,const FEICoopSessionBaseline& Baseline) {
    FEICoopGuestEvent Event;
    Event.Kind=EEICoopGuestEvent::UnitEffects;
    Event.Entity=Baseline.Epoch;
    Event.Entities={Baseline.Baseline,Game.EffectRevision};
    for(int32 Length:ei::coopguest::effectPages(Game.EffectRows.Num()))Event.Slots.Add(Length);
    for(const auto& Row:Game.EffectRows) {
        Event.Entities.Add(Row.Entity);Event.Names.Add(Row.Effect);Event.Values.Add(Row.Shown);
        Event.Numbers.Add(ei::coopguest::effectWord(Row.Ticks,Row.bNamed));Event.Hours.Add(Row.Strength);
    }
    return Event;
}
FEICoopGuestEvent EncodeCorpsePools(const AEIGroundMarks& Marks,const FEICoopSessionBaseline& Baseline) {
    FEICoopGuestEvent Event;
    Event.Kind=EEICoopGuestEvent::CorpsePools;
    Event.Entity=Baseline.Epoch;
    Event.Entities={Baseline.Baseline,Marks.PoolLedgerRevision()};
    TArray<ei::marks::PoolLedgerRow> Rows;
    Marks.CapturePoolLedger(Rows);
    Event.Entities.Reserve(2+Rows.Num());
    Event.Numbers.Reserve(5*Rows.Num());
    Event.Hours.Reserve(5*Rows.Num());
    for(const auto& Row:Rows) {
        Event.Entities.Add(Row.id);
        const auto& P=Row.pool;
        const int32 Numbers[]={P.life,P.fade,P.code,P.turn,P.age};
        const float Hours[]={P.x,P.y,P.r,P.alpha,P.angle};
        Event.Numbers.Append(Numbers,UE_ARRAY_COUNT(Numbers));
        Event.Hours.Append(Hours,UE_ARRAY_COUNT(Hours));
    }
    return Event;
}
// AUD-142d01a: under LMP a pose carries the fog verdict of the peer it goes to (the capture holds the host's).
void PeerFog(FEICoopMotion& Pose,const AEIUnit& Unit,int64 Owner) {
    const UEIUnitFogSubsystem* Fog=UEIUnitFogSubsystem::Get(&Unit);
    if(!Fog || !Fog->LmpFog() || Unit.bScriptHidden)return;
    const bool Fogged=Fog->FoggedFor(&Unit,Owner);
    Pose.Visible=!Fogged;Pose.Fogged=Fogged;
}
bool CaptureGameplayPose(FEICoopSessionGameplayState& Game,AEIUnit& Unit,int64 Entity,FEICoopMotion& Out);
// CL-602: a unit's spawn row for one peer, the baseline's and a later spawn's alike: its pose with that peer's own fog
// verdict. Lane 8's rows skipped PeerFog, so under LMP a unit spawned mid-game reached a guest with the host seat's
// verdict (shown if the host's party saw it) until its first motion row.
bool CapturePeerSpawnPose(FEICoopSessionGameplayState& Game,AEIUnit& Unit,int64 Entity,int64 Owner,FEICoopMotion& Out) {
    if(!CaptureGameplayPose(Game,Unit,Entity,Out))return false;
    PeerFog(Out,Unit,Owner);
    return true;
}
bool CaptureGameplayPose(FEICoopSessionGameplayState& Game,AEIUnit& Unit,int64 Entity,FEICoopMotion& Out) {
    const auto Cached=Game.Metadata.Find(Entity);if(!Cached)return false;
    // A body-presence change is structural metadata, not an old-version pose.
    // Refresh it on demand before capturing this exact pose/generation pair.
    if(ei::coopgame::needsBodyMetadata(Cached->Shape.HasBody,!Unit.Body.empty)) {
        RefreshGameplayMetadata(Game,Entity,Unit);++Game.BodyMetadataRefreshes;
    }
    if(Game.Failed)return false;
    const auto& Fresh=Game.Metadata.FindChecked(Entity);
    Out=EICoopViewWire::CaptureMotion(Unit,Entity,Fresh.Shape.Version);return true;
}
}
bool UEICoopSessionSubsystem::InitializeGameplay(AEIPlayGameMode* Mode,FString& Error) {
    if(!Authority || !Mode || WorldPhase()!=EEICoopSessionWorldPhase::Loaded || Mode->GetWorld()!=Authority->World.Get() ||
        !Mode->HasAuthority() || Mode->GetNetMode()==NM_Client || !Mode->Map || Authority->Gameplay)
    {Error=TEXT("session gameplay world is not ready");return false;}
    auto Data=UEIGameDataSubsystem::Get(Mode);
    if(!Data || (!EICoopSessionIdentity::MenuSession() && (Data->CampaignId()!=TEXT("cursed_lands") || Mode->CurrentZone!=TEXT("gz1g"))) || Mode->Units.Num()>int32(ei::coopgame::MaxRows))
    {Error=TEXT("first session gameplay supports a new base campaign starting zone only");return false;}
    auto Game=MakeShared<FEICoopSessionGameplayState>();Game->Mode=Mode;
    Game->Core=MakeUnique<ei::coop::Authority>(EICoopBridge::Portable(Authority->Manifest));
    const auto Size=Mode->Map->SizeEI();
    if(!Game->Core->begin_world(Authority->Epoch,TCHAR_TO_UTF8(*Mode->CurrentZone),{0,0,Size.X,Size.Y}))
    {Error=TEXT("session gameplay world bounds are invalid");return false;}
    auto Hero=AEIPlayGameMode::MainHero(Mode);
    for(auto Unit:Mode->Units)if(Unit) {
        Unit->SetReplicates(false);Unit->SetReplicateMovement(false);
        const int64 Entity=Game->NextEntity++;Game->Entities.Add(Entity,Unit);Game->EntityForUnit.Add(Unit,Entity);Game->EntityIds.Add(uint64(Entity));
        if(Unit==Hero){Game->Host=Entity;Game->OwnerEntity.Add(0,Entity);Game->Core->grant(uint64(Entity),0);}
    }
    if(!Game->Host && !(EIServer::Requested() && EILmp::Active(Mode))){Error=TEXT("session gameplay lost its actual primary hero");return false;}
    for(const auto& Pair:Game->Entities)if(auto Unit=Pair.Value.Get())RefreshGameplayMetadata(*Game,Pair.Key,*Unit);
    Game->Core->allow_world_commands();Game->Ready=true;Authority->Gameplay=Game;
    // GridNav draws positions in TickObjects, after ordinary actor ticks. Publish
    // only after that and the figure's PostUpdateWork pose, before net flushing.
    FWorldDelegates::OnWorldPreActorTick.RemoveAll(this);
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
    const TWeakObjectPtr<AEIPlayGameMode> WeakMode(Mode);
    // The network driver has received this frame's commands. Let movement and AI
    // consume them before capturing the resulting pose in the post-actor callback.
    FWorldDelegates::OnWorldPreActorTick.AddWeakLambda(this,[this,WeakMode](UWorld* World,ELevelTick,float) {
        if (auto* Live = WeakMode.Get(); Live && Live->GetWorld() == World && !World->IsPaused())
            ApplyQueuedGameplay(Live);
    });
    FWorldDelegates::OnWorldPostActorTick.AddWeakLambda(this,[this,WeakMode](UWorld* World,ELevelTick,float Delta) {
        if(auto* Live=WeakMode.Get();Live && Live->GetWorld()==World && !World->IsPaused())
            PumpGameplay(Live,Delta);
    });
    // The hold first, so the host's cover stays up while the world waits (CL-139).
    if(EICoopSessionIdentity::MenuSession())HoldWorldForGuests(*Mode);
    if(auto Host=Cast<AEICoopSessionPlayerController>(Authority->Host.Get()))Host->ActivateLocalGameplay();
    Error.Reset();return true;
}
bool UEICoopSessionSubsystem::HoldGameplay(AEIPlayGameMode* Held,FString& Error) {
    if(!GameplayReady() || !Held || !Held->Map || !EILmpWorlds::IsSubWorld(Held->GetWorld()) || Held->GetWorld()==Authority->World.Get())
    {Error=TEXT("no held world for session gameplay");return false;}
    const FString Zone=Held->CurrentZone.ToLower();
    if(Zone.IsEmpty() || Authority->HeldGameplay.Contains(Zone) || Held->Units.Num()>int32(ei::coopgame::MaxRows))
    {Error=TEXT("the zone is held already or too large");return false;}
    // InitializeGameplay's registry for the held zone's own units; no host hero is in it.
    auto Game=MakeShared<FEICoopSessionGameplayState>();Game->Mode=Held;Game->HeldZone=Zone;
    Game->Core=MakeUnique<ei::coop::Authority>(EICoopBridge::Portable(Authority->Manifest));
    const auto Size=Held->Map->SizeEI();
    if(!Game->Core->begin_world(Authority->Epoch,TCHAR_TO_UTF8(*Held->CurrentZone),{0,0,Size.X,Size.Y}))
    {Error=TEXT("session gameplay world bounds are invalid");return false;}
    for(auto Unit:Held->Units)if(Unit) {
        Unit->SetReplicates(false);Unit->SetReplicateMovement(false);
        const int64 Entity=Game->NextEntity++;Game->Entities.Add(Entity,Unit);Game->EntityForUnit.Add(Unit,Entity);Game->EntityIds.Add(uint64(Entity));
    }
    for(const auto& Pair:Game->Entities)if(auto Unit=Pair.Value.Get())RefreshGameplayMetadata(*Game,Pair.Key,*Unit);
    Game->Core->allow_world_commands();Game->Ready=true;
    Authority->HeldGameplay.Add(Zone,Game);
    // The held world's ticks (EILmpWorlds::Step) run InitializeGameplay's two callbacks under its context. Bound to
    // the held mode, so they go with its world (InitializeGameplay's RemoveAll(this) leaves them).
    const TWeakObjectPtr<AEIPlayGameMode> WeakHeld(Held);
    const auto Under=[this,Zone,WeakHeld](UWorld* World,const TFunctionRef<void(AEIPlayGameMode&)>& Run) {
        auto* Live=WeakHeld.Get();
        if(!Live || Live->GetWorld()!=World || World->IsPaused() || !Authority)return;
        const auto Context=Authority->HeldGameplay.FindRef(Zone);
        if(!Context || Context->Mode.Get()!=Live)return;
        FEICoopGameplayScope Scope(*Authority,Context);
        Run(*Live);
    };
    FWorldDelegates::OnWorldPreActorTick.AddWeakLambda(Held,[this,Under](UWorld* World,ELevelTick,float) {
        Under(World,[this](AEIPlayGameMode& Live){ApplyQueuedGameplay(&Live);});
    });
    FWorldDelegates::OnWorldPostActorTick.AddWeakLambda(Held,[this,Under](UWorld* World,ELevelTick,float Delta) {
        Under(World,[this,Delta](AEIPlayGameMode& Live){PumpGameplay(&Live,Delta);});
    });
    Error.Reset();return true;
}
bool UEICoopSessionSubsystem::DepartIndependent(AEIPlayGameMode& Mode,int64 Owner,AEIUnit& Hero,const FString& Target,int32 Entrance)
{
	auto* Lmp = UEILmpSubsystem::Get(&Mode);
	if (!Authority || !Authority->Gameplay || !Lmp || Owner <= 0 || Target.IsEmpty()) return false;
	auto& A = *Authority;
	// The context the party is in: the session's world, or a held zone it returns from.
	auto* WorldMode = A.World.IsValid() ? Cast<AEIPlayGameMode>(A.World->GetAuthGameMode()) : nullptr;
	if (!WorldMode || A.Gameplay->Mode.Get() != &Mode) return false;
	auto& Game = *A.Gameplay;
	if (Game.OwnerEntity.FindRef(Owner) != Game.EntityForUnit.FindRef(&Hero)) return false;
	const bool bLmp = Lmp->Active();
	// LmpTravel.adopt: everyone connected stands in the session's world until one of them is placed elsewhere.
	const std::string Here = TCHAR_TO_UTF8(*WorldMode->CurrentZone.ToLower());
	if (bLmp)
	{
		A.LmpOwners.base = Lmp->Cycle.base;
		A.LmpOwners.quest = Lmp->Cycle.quest;
	}
	TArray<int64> Players = ConnectedGuestOwners();
	Players.Add(0);
	for (const int64 Player : Players)
		if (!A.LmpOwners.has(Player))
		{
			A.LmpOwners.join(Player, Here, 1);
			A.LmpOwners.loaded(Player, Here, 1);
		}
	// The decision: LmpTravel.request in LMP; outside it a guest's own trip to the base village, rebuilt from its
	// stored state with its story frozen, and back to the host (GitHub #314 stage 2, owner Q-86/Q-93). The caller
	// checked the exit; a campaign trip pays no toll, so its hero must stand to go (soloTrip's ToBase). It comes back
	// fallen too, as it lies, when it fell at the base (owner Q-97, ReturnFallenGuests).
	std::string To;
	UEISaveGame* Stored = nullptr;
	if (bLmp) To = A.LmpOwners.request(Owner, TCHAR_TO_UTF8(*Target));
	else if (!A.LmpOwners.loading(Owner))
		switch (SoloTripAt(Mode, Owner, &Hero, Target, true))
		{
		case ei::coopguest::SoloTrip::ToBase:
			if (auto* Campaign = UEICampaignSubsystem::Get(WorldMode); Campaign && (Stored = Campaign->StoredZone(Target.ToLower())))
				To = TCHAR_TO_UTF8(*Target.ToLower());
			break;
		case ei::coopguest::SoloTrip::BackToHost: To = Here; break;
		default: break;
		}
	if (To.empty()) return false;
	const FString Zone = UTF8_TO_TCHAR(To.c_str());
	// Back into the session's world (LmpTravel: the base with the host), or a zone held beside it. A held
	// zone stays held when its last party leaves; the next quest taken drops it (LmpTravel.quest_taken).
	if (Zone != WorldMode->CurrentZone.ToLower())
	{
		FString Error;
		UWorld* Held = Lmp->EnsureHeldWorld(Zone, Error, Stored, !bLmp);
		AEIPlayGameMode* HeldMode = EILmpWorlds::ModeOf(Held);
		if (!HeldMode || (!A.HeldGameplay.Contains(Zone) && !HoldGameplay(HeldMode, Error)))
		{
			UE_LOG(LogTemp, Warning, TEXT("LMP: %s cannot be held for player %lld: %s"), *Zone, Owner, *Error);
			return false;
		}
	}
	// _perform: the party out of its world (_detach_party, the same as a guest's own way back to a base of its
	// own): its swaps cancelled and a fallen hero risen at the LMP toll, its body left in the world it leaves
	// (CL-402; the campaign respawn here took the campaign toll and left no body). Its record is what the other
	// world deploys. A campaign trip only cancels the swaps: its hero stands.
	if (bLmp)
	{
		if (!Lmp->DetachParty(Mode, Owner, Hero)) return false;
	}
	else CancelSwapsForDeparture(Owner);
	FEISavedUnit Saved;
	EICoopSessionCharacter::Snapshot(Hero, Saved);
	for (const auto& Peer : A.Peers)
		if (Peer->Owner.value == Owner)
		{
			const uint64 Handle = Peer->Handle.value;
			Game.Peers.Remove(Handle);
			Game.PendingReceipts.Remove(Handle);
			Game.CoreAdmitted.Remove(Handle);
			// The same controller keeps its outbound counter in the next zone. Retire this
			// world's outstanding commands while preserving their places in the stream.
			Game.Core->disconnect(Handle, &Peer->TravelInput);
			Game.Pending.RemoveAll([&](const FEICoopSessionGameplayState::FInput& Input)
			{
				if (Input.Connection != Handle) return false;
				Peer->TravelInput.retire(Input.Envelope.sequence);
				return true;
			});
		}
	const int64 Entity = Game.OwnerEntity.FindRef(Owner);
	Game.OwnerEntity.Remove(Owner);
	Game.CreatedOwners.Remove(Owner);
	RetireGuestEntity(Game, Entity, &Hero);
	A.CarriedHeroes.Add(Owner, MoveTemp(Saved));
	A.ArrivingHeroes.Add(Owner);
	// Only this owner's generation advances: its old map's orders are dropped, the others' stand.
	A.LmpOwners.perform(Owner, To, Entrance, A.LmpOwners.generationOf(Owner));
	// LmpTravel: the new deployment asks the "entered inside an exit" question anew (GuestZoneEntered's reset).
	A.Guests.FindOrAdd(Owner).LmpExit = ei::lmp::PlayerExit();
	++A.LmpOwnDepartures;
	// GitHub #314: the base the last guest left is stored as it is now (its hero retired above, so it is not in it)
	// and let go, after this frame's held steps (this runs inside its tick).
	if (!bLmp && !Game.HeldZone.IsEmpty() && A.LmpOwners.registered(TCHAR_TO_UTF8(*Game.HeldZone)).empty())
		Lmp->ReleaseHeldWorldLater(Game.HeldZone, true);
	return true;
}
void UEICoopSessionSubsystem::ReleaseHeldGameplay(const FString& Zone) {
    if(!Authority)return;
    if(auto Held=Authority->HeldGameplay.FindRef(Zone.ToLower())) {
        if(auto* Mode=Held->Mode.Get()) {
            FWorldDelegates::OnWorldPreActorTick.RemoveAll(Mode);
            FWorldDelegates::OnWorldPostActorTick.RemoveAll(Mode);
        }
    }
    Authority->HeldGameplay.Remove(Zone.ToLower());
}
bool UEICoopSessionSubsystem::LmpQuestTaken(const FString& Quest) {
    if(!Authority)return false;
    auto& Owners=Authority->LmpOwners;
    const FString Old=UTF8_TO_TCHAR(Owners.questHeld().c_str());
    Owners.quest=TCHAR_TO_UTF8(*Quest.ToLower());
    if(!Owners.dropEmptyQuest())return false;
    // _drop_world(quest_zone, false): no persistence; the world goes with its context.
    if(auto* Lmp=GetGameInstance()?GetGameInstance()->GetSubsystem<UEILmpSubsystem>():nullptr)Lmp->ReleaseHeldWorld(Old);
    else ReleaseHeldGameplay(Old);
    return true;
}
bool UEICoopSessionSubsystem::LocalSeatLive() const {
    if(Authority)return GameplayReady();
    const auto* Seat=Cast<AEICoopSessionPlayerController>(GetGameInstance()?GetGameInstance()->GetFirstLocalPlayerController():nullptr);
    return Seat && Seat->LocalGameplayActive();
}
bool UEICoopSessionSubsystem::GameplayReady() const {
    return Authority && Authority->Gameplay && Authority->Gameplay->Ready && !Authority->Gameplay->Failed && WorldPhase()==EEICoopSessionWorldPhase::Loaded;
}
void UEICoopSessionSubsystem::FailGameplay(const FString& Error) {
    if(!Authority || !Authority->Gameplay)return;auto& Game=*Authority->Gameplay;
    Game.Failed=true;Game.Ready=false;Game.Error=Error;Game.Pending.Reset();Game.PendingReceipts.Reset();
    if(auto Host=Cast<AEICoopSessionPlayerController>(Authority->Host.Get()))Host->CloseGameplay(Error);
    for(const auto& Peer:Authority->Peers)if(auto PC=Peer->Controller.Get()) {
        PC->CloseGameplay(Error);if(auto Connection=Peer->Transport.Get())Connection->Close();
    }
}
void UEICoopSessionSubsystem::RebaselineGameplay() {
    if(!GameplayReady())return;auto& Game=*Authority->Gameplay;
    for(auto& Pair:Game.Peers) {
        Pair.Value.Stage=0;Pair.Value.Ready=false;Pair.Value.Activation.reset();Pair.Value.Permit.revoke();Pair.Value.Motion.reset();
        Game.Core->baseline_wait(Pair.Key);
    }
}
bool UEICoopSessionSubsystem::PrepareGameplayPeer(AEICoopSessionPlayerController* Controller,FString& Error) {
    if(!GameplayReady() || !Controller || !IsRosterAcknowledged(Controller))return false;
    auto Peer=GameplayPeer(*Authority,Controller);int64 Owner=-1;
    if(!Peer || !ReadOwner(Controller,Owner) || Owner<=0 || Owner!=Peer->Owner.value)return false;
    auto& A = *Authority;
    auto& Game = *A.Gameplay;
    const uint64 Handle = Peer->Handle.value;
    if (Game.Peers.Contains(Handle)) return true;
    // LmpTravel.peers_here: a peer is fed by the context its party is in, the session's world unless it was placed
    // in a held zone (AUD-039769e). Elsewhere is no error.
    const FString PeerZone = Game.HeldZone.IsEmpty() && Game.Mode.IsValid() ? Game.Mode->CurrentZone.ToLower() : Game.HeldZone;
    if (A.LmpOwners.has(Owner) ? A.LmpOwners.zoneOf(Owner) != std::string(TCHAR_TO_UTF8(*PeerZone)) : !Game.HeldZone.IsEmpty()) return false;
    Error.Reset();
    auto* Mode = Game.Mode.Get();
    if (!Mode || !Game.Core) {Error = TEXT("session character authority missing");return false;}

    const int64 Previous = Game.OwnerEntity.FindRef(Owner);
    auto* Left = Game.Entities.FindRef(Previous).Get();
    ei::coop::Player Granted = -1;
    const bool bKnownOwner = Previous && Game.Core->owner(uint64(Previous), Granted);
    if (Left && (Game.EntityForUnit.FindRef(Left) != Previous || (bKnownOwner && Granted != Owner)))
    {Error = TEXT("session character registry is inconsistent");return false;}
    const bool bRetained = Left && !Left->IsActorBeingDestroyed() && Left->GetWorld() == Mode->GetWorld()
        && bKnownOwner;
    auto* Lmp = UEILmpSubsystem::Get(this);
    const bool bLmp = Lmp && Lmp->Active();
    const bool bReclaim = bRetained && !bLmp;
    const FEISavedUnit* Carried = nullptr;
    if (bReclaim)
    {
        // The gameplay registry owns the living hero or body in this world.
        // A pending story-role change uses the separate, retryable deployment.
        if (EICoopSessionIdentity::MenuSession())
            if (const auto Role = EICoopGuest::DesiredRole(*Mode); Role.IsSet())
            {
                const auto* Guest = A.Guests.Find(Owner);
                if ((Guest ? Guest->RoleParty : FString()) != Role.GetValue()) return false;
            }
    }
    else
    {
        // GH-316: a game from a save first asks the guest which of its heroes it is (or a new or brought one).
        if (!bRetained && !bLmp && !OfferSavedHeroes(*Peer, Mode->GetWorld()->GetRealTimeSeconds())) return false;
        if (!bRetained) ApplyBring(*Peer, Owner, Controller->SessionDisplayName());
        if (!bRetained && !bLmp) AdoptSavedClassHero(Owner, SavedRowKey(*Peer, Controller->SessionDisplayName()),
            Controller->SessionDisplayName(), Peer->Brought.IsValid());
        if (Peer->CharacterPrototype.IsEmpty()) return false;
        Carried = A.CarriedHeroes.Find(Owner);
        if (bLmp && !Carried)
        {
            FEISavedUnit Sent;
            if (!Lmp->TakeGuestRecord(Controller, Owner, Sent)) return false;
            Carried = &A.CarriedHeroes.Add(Owner, MoveTemp(Sent));
            A.ArrivingHeroes.Remove(Owner);
        }
        if ((Game.CreatedOwners.Contains(Owner) && !Carried) || Game.NextEntity == MAX_int64
            || (!Game.Entities.Contains(Previous) && Game.Entities.Num() >= int32(ei::coopgame::MaxRows)))
        {Error = TEXT("session character deployment unavailable");return false;}
    }
    const bool bAlreadyAdmitted = Game.Core->currentPeer(Handle, Owner);
    if (!bAlreadyAdmitted && !Game.Core->admit(Handle, Owner, EICoopBridge::Portable(A.Manifest), &Peer->TravelInput))
    {Error = TEXT("session gameplay admission failed");return false;}
    if (bReclaim)
    {
        Game.CoreAdmitted.Add(Handle);
        if (Left->IsAlive()) EICampGrants::CatchUp(this, Left);
        // The retained actor, alive or fallen, is the hero's one record (CL-36; Godot's orphan unit).
        A.CarriedHeroes.Remove(Owner);A.ArrivingHeroes.Remove(Owner);
        RefreshGameplayMetadata(Game, Previous, *Left);
        Game.Peers.Add(Handle);
	if (auto* G = A.Guests.Find(Owner); G && G->bOwnPurse && !G->Joiner.active)
	{
		// CoopProgress.on_hello for a returning player: in step only where its own game reached this zone.
		const FString Here = A.ZoneNow.ToLower();
		const float* Z = G->Vars.Find(TEXT("z.") + Here);
		ei::coopguest::reattach(G->Joiner, false, !Here.IsEmpty() && ei::coopguest::reachedZone(G->Visited.Contains(Here), Z ? *Z : 0.0f));
	}
        RebaselineGameplay();
        return true;
    }

    FEISavedUnit Record;
    // A held LMP zone has no host hero: the party stands at the entrance it came by (AUD-039769e).
    FVector Entrance;
    // A party that came back into the session's world by an exit stands at its entrance too.
    const bool bMoved = (bLmp && EIServer::Requested()) || !Game.HeldZone.IsEmpty() || (A.LmpOwners.has(Owner) && A.LmpOwners.generationOf(Owner) > 1);
    const bool bAtEntrance = bMoved && EILmpWorlds::DeploySpot(*Mode, A.LmpOwners.entranceOf(Owner), Entrance);
    // CL-556: a hero coming back from the host's save of this zone stands where the save had it (before: beside the
    // host's hero after every load). A travel record, an LMP world or an entrance keeps its own place.
    const FEISavedUnit* SavedSpot = Carried && !bLmp && !bAtEntrance ? A.CheckpointBodies.Find(Owner) : nullptr;
    if (SavedSpot && (SavedSpot->bImportNoPosition || A.CheckpointZone.IsEmpty() || A.CheckpointZone != Mode->CurrentZone))
        SavedSpot = nullptr;
    const FEISavedUnit* Checkpoint = !bLmp ? A.CheckpointBodies.Find(Owner) : nullptr;
    // PAR-f187efa: a trip's record arrives by the host party's rule (its mana kept, fallen if it travelled fallen);
    // a host checkpoint's body is applied below instead.
    const bool bArrival = Carried && !Checkpoint && A.ArrivingHeroes.Contains(Owner);
    auto* Unit = bArrival ? EICoopSessionCharacter::DeployArrival(*Mode, Owner, *Carried, Record, Error, bAtEntrance ? &Entrance : nullptr, SavedSpot)
        : Carried ? EICoopSessionCharacter::DeployRecord(*Mode, Owner, *Carried, Record, Error, bAtEntrance ? &Entrance : nullptr, SavedSpot)
        : EICoopSessionCharacter::DeployNew(*Mode, Owner, Peer->CharacterPrototype, Controller->SessionDisplayName(), Record, Error);
    if (Unit)
    {
        auto* Script = UEIScriptSubsystem::Get(Mode);
        if (!Script || !Script->RegisterGuestHero(Unit))
        {
            if (auto* AI = Unit->GetController()) AI->Destroy();
            Unit->Destroy();
            Unit = nullptr;
            Error = TEXT("session character script identity unavailable");
        }
    }
    if (!Unit)
    {
        if (!bAlreadyAdmitted) Game.Core->disconnect(Handle, &Peer->TravelInput);
        if (Error.IsEmpty()) Error = TEXT("session character deployment failed");
        return false;
    }
    const bool bRestoreCheckpoint = Checkpoint != nullptr;
    // A deliberate replacement retires the earlier actor only after the
    // factory has returned a usable body.
    RetireGuestEntity(Game, Previous, Left);
    Game.CoreAdmitted.Add(Handle);
    Unit->SetReplicates(false);Unit->SetReplicateMovement(false);
    const int64 Entity=Game.NextEntity++;
    // Session.catch_up: the clerk's choice made before this guest came (camp_grants.gd).
    if(Owner>0)EICampGrants::CatchUp(this,Unit);
    if (Checkpoint)
    {
        // The fresh factory validated the actor and its deployment spot.
        // Apply the host save's wounds, pools and magic effects to that body.
        EICoopSessionCharacter::RestoreBody(*Unit, *Checkpoint, Record, Mode->ScriptEffectWaits(Owner));
        A.CheckpointBodies.Remove(Owner);
    }
    // Factory success is the commit boundary. No grant, roster publication or
    // normal input exists for a failed/unbuilt figure or invalid placement.
    // The screen's sessions keep a guest's hero out of the host's records: the
    // host's saves, trips and portraits hold the host's party, the session the rest.
    if(!EICoopSessionIdentity::MenuSession()) {
        Mode->Units.AddUnique(Unit);Mode->Party.AddUnique(Unit);
        if(auto Script=UEIScriptSubsystem::Get(Mode))Script->AddPartyMember(Unit);
    }
    Game.Entities.Add(Entity,Unit);Game.EntityForUnit.Add(Unit,Entity);Game.EntityIds.Add(uint64(Entity));
    Game.Core->grant(uint64(Entity),Owner);Game.OwnerEntity.Add(Owner,Entity);Game.CreatedOwners.Add(Owner);
    // The deployed actor is now the hero's one record (CL-36): the carried copy it came from is spent.
    A.CarriedHeroes.Remove(Owner);A.ArrivingHeroes.Remove(Owner);
    // CL-234: the player's name keys its saved hero, a class hero on the campaign purse too.
    if (!bLmp) if (auto& G = A.Guests.FindOrAdd(Owner); G.Name.IsEmpty()) G.Name = Controller->SessionDisplayName();
    RefreshGameplayMetadata(Game,Entity,*Unit);Game.Peers.Add(Peer->Handle.value);
    // Spells.restore_lasting for this hero: the host's stands at the load, a guest's only from here (its player
    // connects, builds the map and chooses first). The same rows and the same function (CL-988).
    Mode->ResumeWaitingSpells();
    TakeSpellName(Owner);
    if ((bRestoreCheckpoint || bArrival) && !Unit->IsAlive()) HeroFell(*Mode, Unit);
	if (auto* G = A.Guests.Find(Owner); G && G->bOwnPurse && !G->Joiner.active)
	{
		// CoopProgress.on_hello for a returning player: in step only where its own game reached this zone.
		const FString Here = A.ZoneNow.ToLower();
		const float* Z = G->Vars.Find(TEXT("z.") + Here);
		ei::coopguest::reattach(G->Joiner, false, !Here.IsEmpty() && ei::coopguest::reachedZone(G->Visited.Contains(Here), Z ? *Z : 0.0f));
	}
    RebaselineGameplay();Error.Reset();return true;
}
bool UEICoopSessionSubsystem::ReplaceGuestHero(FEICoopSessionAuthority::FPeer&, AEIPlayGameMode& Mode, int64 Owner, const FEISavedUnit& Hero)
{
	// PrepareGameplayPeer's deployment for a player already here: a new unit under the same
	// grant, where the old one stood; its view goes out with the rebaseline.
	auto& Game = *Authority->Gameplay;
	const int64 Previous = Game.OwnerEntity.FindRef(Owner);
	AEIUnit* Left = Previous ? Game.Entities.FindRef(Previous).Get() : nullptr;
	if (!Left || Game.NextEntity == MAX_int64) return false;
	const FVector At = Left->GetActorLocation();
	const FRotator Facing = Left->GetActorRotation();
	// CL-36 / Q-44: the hero coming back from its record takes the host party's co-op rule
	// (AEIPlayGameMode::RedeployParty, Godot's): whole, its health and mana kept, without effects; a hero that fell
	// comes back alive at full health and mana.
	FEISavedUnit Returning = Hero;
	AEIPlayGameMode::ReturningPartyRecord(Returning, true);
	FEISavedUnit Record;
	FString Error;
	AEIUnit* Unit = EICoopSessionCharacter::DeployRecord(Mode, Owner, Returning, Record, Error);
	if (!Unit)
	{
		UE_LOG(LogTemp, Warning, TEXT("Session guest role refused: %s"), *Error);
		return false;
	}
	EICoopSessionCharacter::RestoreBody(*Unit, Returning, Record);
	RetireGuestEntity(Game, Previous, Left);
	Unit->SetActorLocationAndRotation(At, Facing, false, nullptr, ETeleportType::TeleportPhysics);
	Unit->SetReplicates(false);
	Unit->SetReplicateMovement(false);
	if (Owner > 0) EICampGrants::CatchUp(this, Unit);
	const int64 Entity = Game.NextEntity++;
	Game.Entities.Add(Entity, Unit);
	Game.EntityForUnit.Add(Unit, Entity);
	Game.EntityIds.Add(uint64(Entity));
	Game.Core->grant(uint64(Entity), Owner);
	Game.OwnerEntity.Add(Owner, Entity);
	RefreshGameplayMetadata(Game, Entity, *Unit);
	if (!Unit->IsAlive()) HeroFell(Mode, Unit);
	return true;
}
bool UEICoopSessionSubsystem::ChooseCharacter(AEICoopSessionPlayerController* Controller,const FString& CharacterPrototype) {
    if(!Authority || !EICoopSessionIdentity::GameplayRequested() || CharacterPrototype.IsEmpty() || CharacterPrototype.Len()>128)return false;
    auto Peer=GameplayPeer(*Authority,Controller);int64 Owner=-1;
    if(!Peer || !ReadOwner(Controller,Owner) || Owner<=0 || Owner!=Peer->Owner.value)return false;
    if(Peer->CharacterPrototype==CharacterPrototype)return true;
    // The save's hero stands in for the class it also names (CoopProgress.on_hello).
    if(Peer->Brought.IsValid())return true;
    if(EILmp::Active(this)){Peer->CharacterPrototype=CharacterPrototype;return true;}  // checked with its record
    // A returning player's hero comes from its record; the class they chose changes nothing.
    if(Authority->Gameplay && Authority->Gameplay->CreatedOwners.Contains(Owner)) {
        const auto& Game=*Authority->Gameplay;
        if(!Authority->CarriedHeroes.Contains(Owner) && !Game.Entities.FindRef(Game.OwnerEntity.FindRef(Owner)).Get())return false;
        Peer->CharacterPrototype=CharacterPrototype;return true;
    }
    auto Data=UEIGameDataSubsystem::Get(this);FEISavedUnit Record;FString Error;
    if(!Data || !EICoopSessionCharacter::BuildNew(*Data,CharacterPrototype,Controller->SessionDisplayName(),Record,Error))return false;
    Peer->CharacterPrototype=CharacterPrototype;return true;
}
bool UEICoopSessionSubsystem::QueueLocalGameplay(AEICoopSessionPlayerController* Controller,const ei::coop::Command& Command) {
    int64 Owner=-1;
    if(!GameplayReady() || !Controller || Authority->Host.Get()!=Controller || !ReadOwner(Controller,Owner) || Owner!=0)return false;
    auto& Game=*Authority->Gameplay;if(Game.Pending.Num()>=256 || Game.LocalSequence>=uint64(MAX_int64))return false;
    Game.Pending.Add({Controller,0,{++Game.LocalSequence,Authority->Epoch,TCHAR_TO_UTF8(*Game.Mode->CurrentZone),Command}});return true;
}
void UEICoopSessionSubsystem::QueueGameplay(AEICoopSessionPlayerController* Controller,int64 Sequence,int64 Epoch,const FString& Zone,const ei::coop::Command& Command) {
    if(!GameplayReady() || Sequence<=0 || Epoch<=0 || Zone.Len()>128)return;
    auto Peer=GameplayPeer(*Authority,Controller);int64 Owner=-1;
    if(!Peer || Peer->Closing || !ReadOwner(Controller,Owner) || Owner!=Peer->Owner.value)return;
    FEICoopGameplayScope Scope(*Authority,OwnerContext(*Authority,Owner));
    if(!GameplayReady())return;
    auto& Game=*Authority->Gameplay;
    // The reliable sender has already committed this sequence. Make room by
    // applying the bounded batch, so later orders can still advance in order.
    if (Game.Pending.Num() >= 256) ApplyQueuedGameplay(Game.Mode.Get());
    if (Game.Pending.Num() >= 256 || Peer->Closing) return;
    if(!Game.CoreAdmitted.Contains(Peer->Handle.value)) {
        if(!Game.Core->admit(Peer->Handle.value, Owner, EICoopBridge::Portable(Authority->Manifest), &Peer->TravelInput))return;
        Game.CoreAdmitted.Add(Peer->Handle.value);
    }
    // Queue even stale/not-yet-ready input through the same ordered core;
    // rejection consumes its sequence rather than opening a replay gap.
    Game.Pending.Add({Controller,Peer->Handle.value,{uint64(Sequence),uint64(Epoch),TCHAR_TO_UTF8(*Zone),Command}});
}
bool UEICoopSessionSubsystem::GameplayAcknowledge(AEICoopSessionPlayerController* Controller,int64 Epoch,int64 Baseline,int64 Roster,int64 Serial) {
    if(!GameplayReady() || Epoch<=0 || Baseline<=0 || Roster<=0 || Serial<=0 || !IsRosterAcknowledged(Controller))return false;
    auto Peer=GameplayPeer(*Authority,Controller);int64 Owner=-1;
    if(!Peer || !ReadOwner(Controller,Owner) || Owner!=Peer->Owner.value)return false;
    FEICoopGameplayScope Scope(*Authority,OwnerContext(*Authority,Owner));
    if(!GameplayReady())return false;
    auto& Game=*Authority->Gameplay;auto Delivery=Game.Peers.Find(Peer->Handle.value);
    if(!Delivery || Delivery->Stage!=3 || Delivery->Header.LocalOwner!=Owner || uint64(Roster)!=Authority->Revision ||
        !Delivery->Permit.acknowledge(uint64(Epoch),uint64(Baseline),uint64(Roster),uint64(Serial)))return false;
    // Duplicate valid ACKs are idempotent, including while a full frame defers
    // the single reliable active confirmation. No outgoing RPC is sent here.
    if(Delivery->Activation.acknowledge())++Delivery->Acknowledgements;
    // LmpTravel.loaded: the guest's view of its party's zone is built (AUD-039769e).
    auto& Owners=Authority->LmpOwners;
    if(Owners.loading(Owner))Owners.loaded(Owner,Owners.zoneOf(Owner),Owners.generationOf(Owner));
    return true;
}
bool UEICoopSessionSubsystem::SyncGameplayEntities(AEIPlayGameMode& InMode) {
    auto* Mode=&InMode;auto& Game=*Authority->Gameplay;
    // Entity membership is incremental. Only a change of the host hero requires
    // a new identity baseline; loot and ordinary spawns keep every command lease.
    bool Changed=false;
    for(auto Unit:Mode->Units)if(Unit && !Game.EntityForUnit.Contains(Unit)) {
        Unit->SetReplicates(false);Unit->SetReplicateMovement(false);
        if(Game.Entities.Num()>=int32(ei::coopgame::MaxRows) || Game.NextEntity==MAX_int64){FailGameplay(TEXT("session entity limit reached"));return false;}
        const int64 Id=Game.NextEntity++;Game.Entities.Add(Id,Unit);Game.EntityForUnit.Add(Unit,Id);Game.EntityIds.Add(uint64(Id));
    }
    for(auto It=Game.Entities.CreateIterator();It;++It)if(!It.Value().IsValid()) {
        Game.EntityForUnit.Remove(It.Value());
        Game.Metadata.Remove(It.Key());Game.EntityIds.Remove(uint64(It.Key()));Game.HostViews.erase(It.Key());Game.CapturedMotion.Remove(It.Key());It.RemoveCurrent();
    }
    // Session.redeploy_party: the story's party swap gives the host a new hero unit, whose
    // entity the guests' baselines must name, or they refuse it and lose the session.
    if(auto Hero=EICoopSessionIdentity::MenuSession()?AEIPlayGameMode::MainHero(Mode):nullptr;Hero && Game.Entities.FindRef(Game.Host).Get()!=Hero)
        if(const int64 Id=Game.EntityForUnit.FindRef(Hero)) {
            Game.Host=Id;Game.OwnerEntity.Add(0,Id);Game.Core->grant(uint64(Id),0);Changed=true;
        }
    // Followers: the player who hired or tamed one commands it while connected; else the host does (lent).
    auto* HostPC=Cast<AEIPlayerController>(Authority->Host.Get());
    if(!HostPC)HostPC=Cast<AEIPlayerController>(InMode.GetWorld()->GetFirstPlayerController());
    for(const auto& Pair:Game.Entities)if(auto Unit=Pair.Value.Get()) {
        const int64 Commander=FollowerCommanderOf(Unit);
        const bool Story=EIServer::Requested() && EIServer::Settings().bCampaign && Mode->Party.Contains(Unit);
        if(Commander<=0 && !Story && FollowerOwnerOf(Unit)<=0)continue;
        const bool Present=Commander>0;ei::coop::Player Current=-1;Game.Core->owner(uint64(Pair.Key),Current);
        if(Present && Current!=Commander){Game.Core->grant(uint64(Pair.Key),Commander);++Authority->FollowerGrants;}
        if(Story && !Present && Current>0)Game.Core->grant(uint64(Pair.Key),0);
        if(!HostPC)continue;
        const bool Has=HostPC->PartyUnits().ContainsByPredicate([Unit](const TWeakObjectPtr<AEIUnit>& P){return P.Get()==Unit;});
        if(Present && Has)HostPC->RemoveMember(Unit);
        else if(!Present && !Has && Unit->IsAlive()){HostPC->AddMember(Unit);++Authority->FollowersLent;}
    }
    for(const auto& Pair:Game.Entities)if(auto Unit=Pair.Value.Get())RefreshGameplayMetadata(Game,Pair.Key,*Unit);
    if(Game.Failed){FailGameplay(Game.Error);return false;}
    return Changed;
}
void UEICoopSessionSubsystem::QueueHitFeedback(const AEIUnit& Unit,int32 Number,uint8 Flags,int32 BloodPart,float BloodLoss,const FString& Impact) {
    if(!GameplayReady() || !EICoopSessionIdentity::MenuSession() || !Unit.HasAuthority() || !ShowsHitFeedback(&Unit))return;
    auto& Game=*Authority->Gameplay;
    if(Game.Peers.IsEmpty() || Game.HitFeedbackSerial==MAX_int64)return;
    const int64 Entity=EntityOf(&Unit);
    if(Game.Entities.FindRef(Entity).Get()!=&Unit)return;

    ei::coopguest::HitFeedback Hit;
    Hit.sequence=Game.HitFeedbackSerial+1;
    Hit.entity=Entity;
    Hit.number=Number;
    Hit.flags=Flags;
    if(BloodPart>=0 && BloodPart<6 && Unit.Stats.BloodType>=1 && Unit.Stats.BloodType<=8
        && FMath::IsFinite(BloodLoss) && BloodLoss>0.f) {
        Hit.bloodPart=BloodPart;
        Hit.bloodType=Unit.Stats.BloodType;
        Hit.bloodLoss=FMath::Min(BloodLoss,1.f);
    }
    if(!ei::coopguest::validHitFeedback(Hit))return;

    if(Game.HitFeedback.Num()==int32(ei::coopguest::HitFeedbackMaxQueue))
        Game.HitFeedback.RemoveAt(0,1,EAllowShrinking::No);
    Game.HitFeedback.Add({Hit,Unit.GetWorld()->GetRealTimeSeconds(),Impact});
    Game.HitFeedbackSerial=Hit.sequence;
}
void UEICoopSessionSubsystem::TickGameplay(AEIPlayGameMode* Mode,float DeltaSeconds) {
    // A paused world's actor callback does not run. Keep its existing hold/input
    // service, and allow isolated component fixtures before BeginPlay.
    if(Mode && (Mode->GetWorld()->IsPaused() || !Mode->GetWorld()->HasBegunPlay()))
    {
        ApplyQueuedGameplay(Mode);
        PumpGameplay(Mode,DeltaSeconds);
    }
}
void UEICoopSessionSubsystem::ApplyQueuedGameplay(AEIPlayGameMode* Mode) {
    if (!Mode || !GameplayReady() || Authority->Gameplay->Mode.Get() != Mode) return;
    if (!EICoopSessionIdentity::MenuSession() && Mode->CurrentZone != TEXT("gz1g")) return;
    auto& Game = *Authority->Gameplay;
    const auto Batch = MoveTemp(Game.Pending);
    for(const auto& Input:Batch) {
        int64 Owner=-1;auto Controller=Input.Controller.Get();
        if(!Controller || !ReadOwner(Controller,Owner))continue;
        if(Input.Connection==0 && (Owner!=0 || Controller!=Authority->Host.Get()))continue;
        if(Input.Connection) {
            auto Peer=GameplayPeer(*Authority,Controller);
            if(!Peer || Peer->Closing || Peer->Handle.value!=Input.Connection || Peer->Owner.value!=Owner)continue;
        }
        TSharedPtr<FEIGroupMove> Group;
        const auto Receipt=Game.Core->receive(Input.Connection,Input.Envelope,
            [&](ei::coop::Player,const ei::coop::Command& Command){return EICoopCommand::CanExecute(*Mode,Game.Entities.FindRef(int64(Command.actor)).Get(),Game.Entities.FindRef(int64(Command.target)).Get(),Command);},
            [&](ei::coop::Player,const ei::coop::Command& Command){
                auto Effective = Command;
                EICoopCommand::Execute(*Mode,*Game.Entities.FindRef(int64(Command.actor)).Get(),
                    Game.Entities.FindRef(int64(Command.target)).Get(),Command,Input.Connection && Owner>0,&Effective,Owner,
                    EICoopCommand::MoveGroup(Command,Game.Entities,Group));
                ++Game.Applied[uint8(Command.action)];
                if(Input.Connection && Owner>0) {
                    // The exit arm belongs to the click. Its drawn path ends at the accepted destination.
                    const auto& ExitIntent = Command.action==ei::coop::Action::Move ? Command : Effective;
                    ArmGuestExit(Owner,ExitIntent);
                }});
        Game.Rejected+=int32(Receipt.rejected.size());TArray<uint8> Rejected;
        for(auto Why:Receipt.rejected)Rejected.Add(uint8(Why));
        if(!Input.Connection)Controller->ClientIntentReceipt(int64(Receipt.acknowledged),int32(Receipt.applied),Rejected);
        else {
            auto& Pending=Game.PendingReceipts.FindOrAdd(Input.Connection);
            if(!Pending.appendOrClose(Receipt.acknowledged,Receipt.applied,Rejected.GetData(),size_t(Rejected.Num()),[&]{
                // Revoke core authority immediately, before later queued input
                // in this same Tick can reach the mutation callback.
                Game.Core->disconnect(Input.Connection);
                auto Peer=GameplayPeer(*Authority,Controller);if(Peer){Peer->Closing=true;Controller->CloseGameplay(TEXT("session receipt backlog exceeded"));if(auto Connection=Peer->Transport.Get())Connection->Close();}
            }))continue;
        }
    }
}
FEICoopSessionBaseline FEICoopSessionGameplayState::BaselineFor(const FEICoopSessionAuthority& Session,
    int64 Owner, int64 Baseline) const
{
    FEICoopSessionBaseline H;
    H.Epoch = int64(Session.Epoch);
    H.Baseline = Baseline;
    H.Roster = int64(Session.Revision);
    H.Serial = Serial;
    H.LocalOwner = Owner;
    H.Owned = OwnerEntity.FindRef(Owner);
    H.Host = EIServer::Requested() ? 0 : Host;
    H.Count = EntityIds.Num();
    H.Zone = Mode->CurrentZone;
    H.Map = Mode->LoadedMapName();
    H.Mob = Mode->LoadedMobName();
    // LmpTravel._perform deploys each travelling party at its own exit. A held world may
    // never have travelled, or the host may have taken a different entrance to this zone.
    const auto& Owners = Session.LmpOwners;
    const bool OwnArrival = Owners.generationOf(Owner) > 1 && Owners.loading(Owner) &&
        Owners.zoneOf(Owner) == std::string(TCHAR_TO_UTF8(*H.Zone.ToLower()));
    H.Entrance = OwnArrival ? Owners.entranceOf(Owner) :
        (Mode->ArrivedByTravel() ? Mode->ArrivalEntranceNumber() : 0);
    if (const auto* Script = UEIScriptSubsystem::Get(Mode.Get())) H.WorldHour=EICoopShownHour(Script->WorldHour);  // CL-160
    return H;
}

void UEICoopSessionSubsystem::PumpGameplay(AEIPlayGameMode* Mode,float DeltaSeconds) {
    if(!GameplayReady() || Authority->Gameplay->Mode.Get()!=Mode)return;
    auto& Game=*Authority->Gameplay;const double Now=Mode->GetWorld()->GetRealTimeSeconds();
    if(!EICoopSessionIdentity::MenuSession() && Mode->CurrentZone!=TEXT("gz1g")){FailGameplay(TEXT("session gameplay travel is not implemented"));return;}
    // Pose calls this frame by the real frame time (PeerFence::motionCallsFor), not the clock's scaled delta.
    const uint8_t MotionCalls=ei::coopv4::PeerFence::motionCallsFor(FApp::GetDeltaTime());
    // The session-wide services (scaling, guests' timers and respawns, exits) run with the session's world; a held
    // zone's share of them comes with its routing (AUD-039769e step 6).
    if(Game.HeldZone.IsEmpty()) {
        ApplyMobScaling(*Mode);
        TickGuests(*Mode);
        if(!GameplayReady())return; // A guest's exit can have retired this world.
    }
    for(const auto& Peer:Authority->Peers)if(Peer->Admitted && !Peer->Closing && IsRosterAcknowledged(Peer->Controller.Get())) {
        FString Error;if(!PrepareGameplayPeer(Peer->Controller.Get(),Error) && !Error.IsEmpty()) {
            UE_LOG(LogTemp,Warning,TEXT("Session gameplay refused a peer: %s"),*Error);
            Peer->Closing=true;Peer->Controller->CloseGameplay(Error);if(auto Connection=Peer->Transport.Get())Connection->Close();
        }
    }
    if(Now>=Game.NextMetadata) {
        Game.NextMetadata=Now+.25;
        const bool Changed=SyncGameplayEntities(*Mode);
        if(!GameplayReady())return;
        if(Changed)RebaselineGameplay();
        // unit.gd _buff_snapshot (AUD-abf9c2a): a set change or a restart of an effect is a new revision.
        TArray<FEICoopSessionGameplayState::FEffectRow> Rows;
        for(uint64 Id:Game.EntityIds) {
            const AEIUnit* U=Game.Entities.FindRef(int64(Id)).Get();
            if(!U || U->bScriptHidden)continue;
            for(const auto& [Name,Buff]:U->Buffs) {
                const FString Key=UTF8_TO_TCHAR(Name.c_str());const auto* Shown=U->BuffShown.Find(Key);
                Rows.Add({int64(Id),Key.Left(64),Shown?Shown->Key.Left(64):FString(),Buff.ticks,Shown?Shown->Value:0.f,
                    ei::play::namedUnit(U->ScriptId,U->bPlayerUnit)});
            }
        }
        Game.EffectRows=MoveTemp(Rows);++Game.EffectSample;
    }
    if(Game.Serial>=MAX_int64 || Game.NextBaseline>=MAX_int64){FailGameplay(TEXT("session generation exhausted"));return;}
    Game.Serial=FMath::Max(Game.Serial,Authority->SerialHigh)+1;Authority->SerialHigh=Game.Serial;
    if(EICoopSessionIdentity::MenuSession() && !Game.Peers.IsEmpty())
        Game.ProjectileVisuals.Capture(*Mode->GetWorld(),Now);
    const AEIGroundMarks* PoolMarks=EICoopSessionIdentity::MenuSession() && !Game.Peers.IsEmpty()
        ? AEIGroundMarks::Find(Mode) : nullptr;
    const AEITornadoes* Tornadoes=EICoopSessionIdentity::MenuSession() && !Game.Peers.IsEmpty()
        ? AEITornadoes::Find(Mode) : nullptr;
    // session.gd levers / objs / add_mob (AUD-42cb35c, AUD-15ef180, AUD-e127d00): a change from a script, an AI's
    // use or the lift's motion is a new revision of what the map shows.
    if(EICoopSessionIdentity::MenuSession() && !Game.Peers.IsEmpty() && Mode->Map && Now>=Game.NextSceneryScan) {
        Game.NextSceneryScan=Now+.05;
        const uint32 L=EICoopGuest::LeverSignature(*Mode->Map),O=EICoopGuest::ObjectSignature(*Mode->Map);
        if(Game.bScenerySigned && (L!=Game.LeverSignature || O!=Game.ObjectSignature))++Game.SceneryRevision;
        if(Game.bScenerySigned && L!=Game.LeverSignature)++Game.LeverRevision;
        if(Game.bScenerySigned && O!=Game.ObjectSignature)++Game.ObjectRevision;
        Game.LeverSignature=L;Game.ObjectSignature=O;Game.bScenerySigned=true;
    }
    Game.HitFeedback.RemoveAll([Now](const auto& Row){return Now-Row.Born>ei::coopguest::HitFeedbackMaxAge;});
    // Check acknowledgements, not Ready: Ready is published only after the confirmation flush.
    const bool MayActivate=ei::coopgame::arrivalReady(HoldingWorld() && Game.HeldZone.IsEmpty(),Authority->Peers,
        [&](const auto& Peer) {
            const auto* Delivery=Game.Peers.Find(Peer.Handle.value);
            return Delivery && Delivery->Permit.ready(Authority->Epoch,uint64(Delivery->Header.Baseline),Authority->Revision);
        });
    TOptional<FEICoopGuestScenery> SharedScenery;
    for(const auto& Peer:Authority->Peers) {
        auto PC=Peer->Controller.Get();auto Delivery=Game.Peers.Find(Peer->Handle.value);
        if(!Delivery || !PC || Peer->Closing)continue;
        int64 Owner=-1;if(!ReadOwner(PC,Owner) || Owner!=Peer->Owner.value)continue;
        // The baseline start clears the guest's field log; the notices of its own trip follow it (NoticeAll).
        const auto Begin=[&](const FEICoopSessionBaseline& H) {
            PC->ClientSessionGameplayBegin(Authority->Manifest,H);
            // GH-363. Queue history in the same reliable stream as subsequent pickups. A roster refresh
            // in this world keeps its live log and any personal lines, as it keeps the guest's HUD.
            if(Delivery->FieldLogEpoch!=H.Epoch && EICoopSessionIdentity::MenuSession() && !EILmp::Active(Mode) && PurseKey(Owner)<0) {
                Delivery->FieldLogEpoch=H.Epoch;
                if(const auto* GS=Mode->GetWorld()->GetGameState<AEIPlayGameState>()) {
                    FEICoopGuestEvent Log;
                    Log.Kind=EEICoopGuestEvent::FieldLog;Log.Entity=H.Epoch;Log.A=H.Zone;
                    for(const auto& Line:GS->Messages)if(Line.Source.IsShared())Log.FieldLines.Add(Line);
                    Log.Names=GS->TrophyIds;Log.Numbers=GS->TrophyCounts;
                    if(!Log.FieldLines.IsEmpty() || !Log.Names.IsEmpty())PC->ClientGuestEvent(Log);
                }
            }
            if (auto* G = Authority->Guests.Find(Owner))
            {
                for (const FString& Line : G->AfterBaseline) DeliverNotice(*PC, Line);
                G->AfterBaseline.Reset();
            }
        };
        auto Connection=PC->GetNetConnection();if(!Connection || !Connection->IsNetReady())continue;
        if(Delivery->Header.Roster!=int64(Authority->Revision) && Delivery->Stage!=0) {
            Delivery->Ready=false;Delivery->Stage=0;Delivery->Activation.reset();Delivery->Permit.revoke();Game.Core->baseline_wait(Peer->Handle.value);
        }
        if(Delivery->Stage==0) {
            if(!IsRosterAcknowledged(PC))continue;
            const int64 Baseline = FMath::Max(Game.NextBaseline, Authority->NextBaseline);
            if (Baseline >= MAX_int64) {FailGameplay(TEXT("session baseline generation exhausted")); return;}
            auto& H = Delivery->Header;
            H = Game.BaselineFor(*Authority, Owner, Baseline);
            Game.NextBaseline = Authority->NextBaseline = Baseline + 1;
            Delivery->Rows.Reset(H.Count);Delivery->SentMetadata.Reset();
            Delivery->LastMotion.Reset();Delivery->SnapshotBytes.reset();Delivery->Motion.reset();
            for(auto& Stream:Delivery->VisualStreams)Stream.reset();
            Delivery->PanelRequest={};Delivery->PanelDetails={};Delivery->SampledPanelSequence=0;Delivery->NextPanelSample=0;
            for(uint64 Id:Game.EntityIds)if(auto Unit=Game.Entities.FindRef(int64(Id)).Get()) {
                FEICoopSessionSpawn Row;if(!CapturePeerSpawnPose(Game,*Unit,int64(Id),Peer->Owner.value,Row.Motion))continue;
                Row.View=Game.Metadata.FindChecked(int64(Id));Delivery->SentMetadata.Add(int64(Id),Row.View.Shape.Version);Delivery->Rows.Add(MoveTemp(Row));
            }
            if(Delivery->Rows.Num()!=H.Count || !Delivery->Permit.target(EICoopSessionWire::Header(H))){UE_LOG(LogTemp,Warning,TEXT("Session baseline preparation failed: %d of %d rows, zone %s map %s mob %s owned %lld host %lld held %s"),Delivery->Rows.Num(),H.Count,*H.Zone,*H.Map,*H.Mob,H.Owned,H.Host,*Game.HeldZone);FailGameplay(TEXT("session baseline preparation failed"));return;}
            Delivery->NextRow=0;Delivery->Stage=1;
            if(Peer->Delivery->reserveNormalCall(GFrameCounter)){Begin(H);GameplaySent(*Delivery);Delivery->Stage=2;}
        }
        if(Delivery->Stage==1) {
            if(!Peer->Delivery->reserveNormalCall(GFrameCounter))continue;Begin(Delivery->Header);GameplaySent(*Delivery);Delivery->Stage=2;
        }
        while(Delivery->Stage==2 && Connection->IsNetReady() && Peer->Delivery->reserveNormalCall(GFrameCounter)) {
            if(Delivery->NextRow==Delivery->Rows.Num()) {PC->ClientSessionGameplayEnd(Delivery->Header.Epoch,Delivery->Header.Baseline);GameplaySent(*Delivery);Delivery->Stage=3;break;}
            const int32 Count=FMath::Min(8,Delivery->Rows.Num()-Delivery->NextRow);TArray<FEICoopSessionSpawn> Chunk;
            Chunk.Append(Delivery->Rows.GetData()+Delivery->NextRow,Count);PC->ClientSessionGameplayChunk(Delivery->Header.Epoch,Delivery->Header.Baseline,Chunk);GameplaySent(*Delivery);Delivery->NextRow+=Count;
        }
        if(Delivery->Activation.pending() && MayActivate && Delivery->Permit.ready(Authority->Epoch,uint64(Delivery->Header.Baseline),Authority->Revision)) {
            if(Delivery->Activation.flush([&]{return Connection->IsNetReady() && Peer->Delivery->reserveNormalCall(GFrameCounter);},[&]{
                PC->ClientSessionGameplayActive(Delivery->Header.Epoch,Delivery->Header.Baseline);GameplaySent(*Delivery);
            })) {
                if(!Game.Core->baseline_ready(Peer->Handle.value,Authority->Epoch)){FailGameplay(TEXT("session activation world fence failed"));return;}
                Delivery->LastHitFeedback=Game.HitFeedbackSerial;
                Delivery->Ready=true;
                ReplayStoryEvents(*Peer);  // Session._send_world_state: once the world it plays in is up
            }
        }
        if(!Delivery->Ready || !Delivery->Activation.active() || !Delivery->Permit.ready(Authority->Epoch,uint64(Delivery->Header.Baseline),Authority->Revision))continue;
        for(const auto& Resumed:Peer->ResumedSpells)PC->ClientGuestEvent(Resumed);
        Peer->ResumedSpells.Reset();
        TArray<int64> Heroes;Game.OwnerEntity.GenerateValueArray(Heroes);Heroes.Sort();
        size_t ChunkBytes=ei::coop::MotionBudget::Header;
        bool ChunkFull=false;
        const auto AddMotion=[&](int64 Id,bool Hero,bool ScheduledHero=false) {
            if(!Delivery->SentMetadata.Contains(Id))return;
            auto* Unit=Game.Entities.FindRef(Id).Get();if(!Unit)return;
            const auto* Last=Delivery->LastMotion.Find(Id);
            bool Near=Hero;
            for(const int64 HeroId:Heroes)if(auto* Player=Game.Entities.FindRef(HeroId).Get())
                Near|=FVector::DistSquared(Unit->FeetLocation(),Player->FeetLocation())<=FMath::Square(8000.);
            if(!ScheduledHero && !ei::coop::motionDue(Now,Last?Last->Time:-1,Hero,Near,true))return;
            auto& Cached=Game.CapturedMotion.FindOrAdd(Id);
            // Common authority capture/encoding is reused by every peer and lane
            // in this pump, after final movement. No queued frozen pose list.
            if(Cached.Serial!=Game.Serial) {
                if(!CaptureGameplayPose(Game,*Unit,Id,Cached.Pose))return;
                Cached.Serial=Game.Serial;Cached.Bytes=0;
            }
            FEICoopMotion Pose=Cached.Pose;PeerFog(Pose,*Unit,Peer->Owner.value);
            if(!ScheduledHero && !ei::coop::motionDue(Now,Last?Last->Time:-1,Hero,Near,
                !Last || !EICoopViewWire::SameMotionState(Last->Pose,Pose)))return;
            if(!Cached.Bytes)Cached.Bytes=EICoopViewWire::MotionBytes(Cached.Pose);
            if(!Cached.Bytes)return;
            const size_t Total=ChunkBytes+Cached.Bytes;
            // A single legal long-string row may need fragmentation; ordinary
            // packets fit the target without silently dropping that entity.
            if(!Delivery->Chunk.IsEmpty() && Total>ei::coop::MotionBudget::Packet){ChunkFull=true;return;}
            if(!Delivery->SnapshotBytes.motionReady(Now,Total,Connection->CurrentNetSpeed)){++FEICoopCrowdProbe::Send().ByteStalls;ChunkFull=true;return;}
            Delivery->Chunk.Add(Pose);ChunkBytes=Total;
        };
        const auto SentMotion=[&] {
            GameplaySent(*Delivery,MotionCalls);
            Delivery->SnapshotBytes.motionSent(ChunkBytes);
            auto& Counts=FEICoopCrowdProbe::Send();++Counts.Packets;Counts.Rows+=Delivery->Chunk.Num();Counts.Bytes+=int64(ChunkBytes);
            for(const auto& Row:Delivery->Chunk) {
                ++Delivery->SentMotionRows.FindOrAdd(Row.Entity);
                Delivery->LastMotion.Add(Row.Entity,{Row,Now});
            }
        };
        // CL-18: a guest watches its own hero and the other players' most, and the
        // sweep below reaches each unit only once per pass of the zone (a quarter
        // second or more in a busy one). The heroes go out 30 times a second.
        constexpr double HeroPeriod=1./30;
        // -EICoopSweepOnly: the sweep alone, as before, for comparison.
        static const bool SweepOnly=FParse::Param(FCommandLine::Get(),TEXT("EICoopSweepOnly"));
        if(!SweepOnly && Now>=Delivery->NextHeroes && Connection->IsNetReady()) {
            Delivery->NextHeroes=Delivery->NextHeroes+HeroPeriod>Now?Delivery->NextHeroes+HeroPeriod:Now+HeroPeriod;
            auto& Chunk=Delivery->Chunk;Chunk.Reset();Delivery->HeroRows.Reset();
            for(const int64 Id:Heroes)if(Chunk.Num()<8 && !Delivery->HeroRows.Contains(Id)) {
                // The end-of-frame pump has already waited for both movement paths:
                // CharacterMovement and the AI/grid subsystem's later drawn position.
                AddMotion(Id,true,true);
                Delivery->HeroRows.Add(Id);
            }
            // Fill the remaining packet with current world poses. Even under sustained
            // reliable traffic the world advances, not just the two player heroes.
            for(int32 Tried=0;Tried<Game.EntityIds.Num() && Chunk.Num()<8 && !ChunkFull;++Tried) {
                Delivery->HeroSweepCursor%=Game.EntityIds.Num();
                const int64 Id=int64(Game.EntityIds[Delivery->HeroSweepCursor++]);
                if(Delivery->HeroRows.Contains(Id) || !Delivery->SentMetadata.Contains(Id))continue;
                AddMotion(Id,false);
                if(ChunkFull)--Delivery->HeroSweepCursor;
            }
            if(!Chunk.IsEmpty() && Peer->Delivery->reserveMotionCall(GFrameCounter,MotionCalls)) {
                PC->ClientMotion(int64(Authority->Epoch),Game.Serial,Chunk);Delivery->HeroSerial=Game.Serial;
                SentMotion();
            }
        }
        // One due hero packet goes first; remaining capacity rotates across streams.
        // A continuously dirty effect/scenery stream cannot starve membership or motion.
        const int32 FirstLane=Delivery->DeliveryRotation.next;
        for(int32 Offset=0;Offset<ei::coopgame::DeliveryRotation::Lanes;++Offset) {
        const int32 Lane=Delivery->DeliveryRotation.lane(FirstLane,Offset);
        const auto ReserveFair=[&] {
            if(!Peer->Delivery->reserveNormalCall(GFrameCounter))return false;
            Delivery->DeliveryRotation.sent(Lane);return true;
        };
        if(auto Receipt=Game.PendingReceipts.Find(Peer->Handle.value);Lane==0 && Receipt && Connection->IsNetReady() && ReserveFair()) {
            TArray<uint8> Reasons;Reasons.Append(Receipt->rejected.data(),int32(Receipt->rejected.size()));
            PC->QueueIntentReceipt(int64(Receipt->acknowledged),Receipt->applied,Reasons);GameplaySent(*Delivery);Game.PendingReceipts.Remove(Peer->Handle.value);
        }
        // Short-lived cues participate in the same bounded rotation.
        if(Lane==1 && !Game.HitFeedback.IsEmpty() && Game.HitFeedback.Last().Hit.sequence>Delivery->LastHitFeedback
            && Connection->IsNetReady()) {
            FEICoopGuestEvent Feedback;
            const int64 Through=EncodeHitFeedback(Game,*Delivery,Now,Feedback);
            if(Feedback.Numbers.IsEmpty())Delivery->LastHitFeedback=Through;
            else if(ReserveFair()) {
                PC->ClientGuestEvent(Feedback);GameplaySent(*Delivery);Delivery->LastHitFeedback=Through;
            }
        }
        // Metadata uses a normal call. Stable strings are refreshed only every .25s.
        if(Lane==2) {
        TArray<FEICoopSessionView> Updates;
        for(const auto& Pair:Game.Metadata)if(Delivery->SentMetadata.Contains(Pair.Key) && Delivery->SentMetadata.FindRef(Pair.Key)<Pair.Value.Shape.Version) {
            Updates.Add(Pair.Value);if(Updates.Num()==8)break;
        }
        if(!Updates.IsEmpty() && Connection->IsNetReady() && ReserveFair()) {
            PC->ClientSessionGameplayMetadata(int64(Authority->Epoch),Updates);GameplaySent(*Delivery);for(const auto& Row:Updates)Delivery->SentMetadata.Add(Row.Shape.Entity,Row.Shape.Version);
        }
        }
        // Visual state is replaceable, not reliable event history. Packetized
        // documents share motion's byte credit and the fair RPC rotation.
        // Refresh unchanged state too: a dropped final empty set must recover.
        const auto Visual=[&](uint8 Stream,int64 Revision,auto Capture) {
            Delivery->VisualStreams[Stream].step(Now,Revision,[&] {
                const auto Payload=EICoopGuest::Pack(Capture());
                if(Payload.IsEmpty())return std::vector<uint8_t>{};
                return std::vector<uint8_t>(Payload.GetData(),Payload.GetData()+Payload.Num());
            },[&](size_t Bytes) {
                return Connection->IsNetReady() && Peer->Delivery->canReserveNormalCall(GFrameCounter) &&
                    Delivery->SnapshotBytes.visualReady(Now,Bytes,Connection->CurrentNetSpeed);
            },[&](uint64 Serial,size_t Total,size_t At,const uint8_t* Data,size_t Count) {
                if(!ReserveFair())return false;
                TArray<uint8> Chunk;Chunk.Append(Data,int32(Count));
                PC->ClientVisualSnapshot(Delivery->Header.Epoch,Delivery->Header.Baseline,Stream,int64(Serial),int32(Total),int32(At),Chunk);
                Delivery->SnapshotBytes.visualSent(Count+ei::coop::MotionBudget::Header);GameplaySent(*Delivery);return true;
            });
        };
        if(Lane==3 && Game.ProjectileVisuals.Revision()>0 && Connection->IsNetReady())
            Visual(0,Game.ProjectileVisuals.Revision(),[&]{return Game.ProjectileVisuals.Encode(Delivery->Header.Epoch,Delivery->Header.Baseline);});
        if(Lane==4 && PoolMarks && Connection->IsNetReady())
            Visual(1,PoolMarks->PoolLedgerRevision(),[&]{return EncodeCorpsePools(*PoolMarks,Delivery->Header);});
        if(Lane==5 && Tornadoes && Connection->IsNetReady())
            Visual(2,Tornadoes->Revision(),[&]{return EncodeTornadoes(*Tornadoes,Delivery->Header);});
        if(Lane==6 && EICoopSessionIdentity::MenuSession() && Connection->IsNetReady()) {
            SamplePeerEffects(Game,*Delivery,Owner);
            Visual(3,Delivery->EffectRevision,[&]{return EncodeUnitEffects(*Delivery,Delivery->Header);});
        }
        if(Lane==7 && EICoopSessionIdentity::MenuSession() && Mode->Map && Connection->IsNetReady())
            Visual(4,Game.SceneryRevision,[&] {
                if(!SharedScenery)SharedScenery=EICoopGuest::CaptureScenery(*Mode->Map,
                    Delivery->Header.Epoch,0,Game.LeverRevision,Game.ObjectRevision);
                auto Snapshot=SharedScenery.GetValue();Snapshot.Baseline=Delivery->Header.Baseline;
                return Snapshot;
            });
        if(Lane==8) {
            TArray<int64> Removed;
            TArray<FEICoopSessionSpawn> Added;
            for(const auto& Pair:Delivery->SentMetadata)
                if(!Game.Entities.Contains(Pair.Key) && Removed.Num()<8)Removed.Add(Pair.Key);
            for(const uint64 Id:Game.EntityIds) {
                if(Added.Num()+Removed.Num()>=8)break;
                if(Delivery->SentMetadata.Contains(int64(Id)))continue;
                if(auto* Unit=Game.Entities.FindRef(int64(Id)).Get()) {
                    FEICoopSessionSpawn Row;
                    if(!CapturePeerSpawnPose(Game,*Unit,int64(Id),Peer->Owner.value,Row.Motion))continue;
                    Row.View=Game.Metadata.FindChecked(int64(Id));Added.Add(MoveTemp(Row));
                }
            }
            if((!Added.IsEmpty() || !Removed.IsEmpty()) && Connection->IsNetReady() && ReserveFair()) {
                PC->ClientSessionGameplayEntities(Delivery->Header.Epoch,Delivery->Header.Baseline,Game.Serial,Added,Removed);
                GameplaySent(*Delivery);
                for(const int64 Id:Removed){Delivery->SentMetadata.Remove(Id);Delivery->SentMotionRows.Remove(Id);Delivery->LastMotion.Remove(Id);}
                for(const auto& Row:Added)Delivery->SentMetadata.Add(Row.Motion.Entity,Row.View.Shape.Version);
            }
        }
        if(Lane==9)Delivery->Motion.drain(Authority->Epoch,Now,[&](std::vector<uint64_t>& Ids){Ids.assign(Game.EntityIds.GetData(),Game.EntityIds.GetData()+Game.EntityIds.Num());},
            [&]{return Connection->IsNetReady();},[&](const uint64_t* Ids,size_t Count)->size_t {
                if(!Connection->IsNetReady())return 0;
                auto& Chunk=Delivery->Chunk;Chunk.Reset(int32(Count));ChunkBytes=ei::coop::MotionBudget::Header;ChunkFull=false;
                // A hero already posed this frame would repeat its serial; the receiver refuses that.
                const bool HeroesNow=Delivery->HeroSerial==Game.Serial;
                size_t Consumed=0;
                for(;Consumed<Count;++Consumed) {
                    if((!SweepOnly || HeroesNow) && Heroes.Contains(int64(Ids[Consumed])))continue;
                    AddMotion(int64(Ids[Consumed]),Heroes.Contains(int64(Ids[Consumed])));
                    if(ChunkFull)break;
                    // Eight rows a packet; the IDs past them wait for the next call (SnapshotPump offered).
                    if(Chunk.Num()>=8){++Consumed;break;}
                }
                if(Chunk.IsEmpty())return Consumed;
                // Pose packets take the motion allowance, not the normal calls the reliable lanes share.
                if(!Peer->Delivery->reserveMotionCall(GFrameCounter,MotionCalls)){++FEICoopCrowdProbe::Send().CallStalls;return 0;}
                PC->ClientMotion(int64(Authority->Epoch),Game.Serial,Chunk);
                SentMotion();return Consumed;
            },.1,8,MotionCalls,Game.EntityIds.Num());
        }
    }
    FEICoopSessionGameplayProbe::Server(*this,*Mode,Game,DeltaSeconds);
}
const ei::unitview::Record* UEICoopSessionSubsystem::GameplayView(int64 Entity) {
    if(!GameplayReady())return nullptr;auto& Game=*Authority->Gameplay;if(Game.Serial>=MAX_int64)return nullptr;auto Unit=Game.Entities.FindRef(Entity).Get();if(!Unit)return nullptr;
    FEICoopMotion Pose;if(!CaptureGameplayPose(Game,*Unit,Entity,Pose))return nullptr;
    const auto Meta=Game.Metadata.Find(Entity);if(!Meta)return nullptr;
    auto& View=Game.HostViews[Entity];
    if(!View.read()){View.prepare(Authority->Epoch);View.baseline(EICoopSessionWire::Metadata(*Meta,int64(Authority->Epoch)),EICoopViewWire::Decode(Pose,int64(Authority->Epoch),++Game.Serial));}
    else {View.metadata(EICoopSessionWire::Metadata(*Meta,int64(Authority->Epoch)));View.motion(EICoopViewWire::Decode(Pose,int64(Authority->Epoch),++Game.Serial));}
    return View.read();
}
AActor* UEICoopSessionSubsystem::GameplaySubject(int64 Entity) const {return GameplayReady()?Authority->Gameplay->Entities.FindRef(Entity).Get():nullptr;}
TArray<int64> UEICoopSessionSubsystem::GameplaySubjects() const {TArray<int64> Out;if(GameplayReady())Authority->Gameplay->Entities.GetKeys(Out);Out.Sort();return Out;}
bool UEICoopSessionSubsystem::GameplayHero(int64 Entity) const {
    if(!GameplayReady())return false;for(const auto& Pair:Authority->Gameplay->OwnerEntity)if(Pair.Value==Entity)return true;return false;
}
