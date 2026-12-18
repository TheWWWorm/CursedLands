#include "EIFormats_field_actor.h"
#include "EIFormats_training.h"
#include "EIFormats_controls.h"
// A guest's process: its hero's local copy, purse and script variables, the events
// its screens open on, the save it brought and the "Co-op: <host>" save it keeps.
#include "EIBriefings.h"
#include "EICamp.h"
#include "EICampaignSubsystem.h"
#include "EICoopFrontend.h"
#include "EICoopGuest.h"
#include "EICoopMenuDriver.h"
#include "EICoopCommandFacade.h"
#include "EIPlayerSwap.h"
#include "EICoopBroadcast.h"
#include "EICoopDb.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopState.h"
#include "EIDaylightSubsystem.h"
#include "EIDeathNotice.h"
#include "EIFormats_campaignprofile.h"
#include "EIFormats_progression.h"
#include "EIFormats_revive.h"
#include "EIFormats_netmenu.h"
#include "EIFormats_script_identity.h"
#include "EIGameData.h"
#include "EIGamepadSubsystem.h"
#include "EIHUD.h"
#include "EIGroundMarks.h"
#include "EIMapActor.h"
#include "EILever.h"
#include "EIMods.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "EIMessageBox.h"
#include "EIScriptSubsystem.h"
#include "EIScriptIdentity.h"
#include "EIScript.h"
#include "EIAudioSubsystem.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "EITravelMap.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIZoneObjectives.h"
#include "EIParticles.h"
#include "EIWorldPresentation.h"
#include "EngineUtils.h"
#include "EIUnrealConvert.h"
#include "EIQuestBird.h"
#include "EICoopReplica.h"
#include "Components/CapsuleComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Compression.h"
#include "Misc/CommandLine.h"
#include "Misc/SecureHash.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "EISavedEffects.h"

namespace
{
constexpr int32 PackLimit = 4 * 1024 * 1024;
}

namespace EICoopGuest
{
TArray<uint8> FrameView(int64 Serial,const TArray<uint8>& Payload)
{
    TArray<uint8> Out;if(Serial<=0 || Payload.IsEmpty())return Out;
    FMemoryWriter Writer(Out,true);Writer<<Serial;Writer.Serialize(const_cast<uint8*>(Payload.GetData()),Payload.Num());return Out;
}
bool UnframeView(const TArray<uint8>& Frame,int64& Serial,TArray<uint8>& Payload)
{
    Serial=0;Payload.Reset();if(Frame.Num()<=int32(sizeof(int64)))return false;
    FMemoryReader Reader(Frame,true);Reader<<Serial;
    if(Reader.IsError() || Serial<=0)return false;
    Payload.Append(Frame.GetData()+sizeof(int64),Frame.Num()-sizeof(int64));return true;
}
const FEICoopGuestView& FWorldViewProducer::Capture(uint64 InEpoch,uint64 InFrame,bool Force,const void* InWorld,TFunctionRef<void(FEICoopGuestView&)> Read)
{
    if(!Last || Epoch!=InEpoch || Frame!=InFrame || World!=InWorld || Force) {
        Last=MakeShared<FEICoopGuestView>();Read(*Last);
        Epoch=InEpoch;Frame=InFrame;World=InWorld;++Captures;
    }
    return *Last;
}
bool FViewProducer::Encode(const FEICoopGuestView& View,bool Force,TArray<uint8>& Out)
{
    ++Samples;Out.Reset();
    if(!Force && Last && FEICoopGuestView::StaticStruct()->CompareScriptStruct(&View,Last.Get(),0)) {
        ++Unchanged;return false;
    }
    if(!PackBytes(FEICoopGuestView::StaticStruct(),&View,Out))return false;
    ++Encodes;Last=MakeShared<FEICoopGuestView>(View);return true;
}
AEICoopSessionPlayerController* Guest(const UObject* Context)
{
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	if (!World || World->GetNetMode() != NM_Client || !EICoopSessionIdentity::MenuSession()) return nullptr;
	const UGameInstance* Instance = World->GetGameInstance();
	return Instance ? Cast<AEICoopSessionPlayerController>(Instance->GetFirstLocalPlayerController(const_cast<UWorld*>(World))) : nullptr;
}
bool CampAvailable(const UObject* Context)
{
	const auto* PC = Guest(Context);
	return PC && PC->GuestCampAvailable();
}
FEICoopGuestScenery CaptureScenery(const AEIMapActor& Map, int64 Epoch, int64 Baseline, int64 LeverRevision, int64 ObjectRevision)
{
	FEICoopGuestScenery S;
	S.Epoch = Epoch;
	S.Baseline = Baseline;
	S.LeverRevision = LeverRevision;
	S.ObjectRevision = ObjectRevision;
	if (LeverRevision >= 0)
	{
		S.QuestMob = Map.SideQuest();
		S.AddedMobs = Map.AddedMobs;
		S.AddedMobModes = Map.AddedMobModes;
		for (const auto& L : Map.AllLevers())
			if (const AEILever* Lever = L.Value.Get())
			{
				FEISavedLever& Row = S.Levers.AddDefaulted_GetRef();
				Lever->Capture(Row);
				Row.Nid = L.Key;
			}
	}
	if (ObjectRevision >= 0)
		for (const auto& Change : Map.QuerySceneChanges())  // as UEIScriptSubsystem::SaveThreads
		{
			FEISavedScriptObject& Row = S.Objects.AddDefaulted_GetRef();
			Row.Nid = Change.nid;
			Row.bRemoved = Change.removed;
			Row.bHasPosition = Change.position.has_value();
			if (Change.position) Row.Position = FVector(Change.position->x, Change.position->y, Change.position->z);
		}
	return S;
}
uint32 LeverSignature(const AEIMapActor& Map)
{
	// Not the pose or the elapsed ticks: a moving lever's change every tick; its endpoint and kind do not.
	uint32 Crc = FCrc::StrCrc32(*Map.SideQuest());
	for (const FString& F : Map.AddedMobs) Crc = FCrc::StrCrc32(*F, Crc);
	for (const auto& L : Map.AllLevers())
		if (const AEILever* Lever = L.Value.Get())
		{
			FEISavedLever Row;
			Lever->Capture(Row);
			// PAR-65a6450: the switches sounded too, so a sound always travels with its moment (CL-517's count); before,
			// a sound whose state and motion matched a sampled one waited for an unrelated change.
			const int64 Key[] = {L.Key, Row.State, Row.bEnabled ? 1 : 0, Row.MotionKind, Row.SwitchSounds};
			Crc = FCrc::MemCrc32(Key, sizeof(Key), Crc);
			Crc = FCrc::MemCrc32(&Row.MotionTarget, sizeof(float), Crc);
			if (!Row.Science.IsEmpty()) Crc = FCrc::MemCrc32(Row.Science.GetData(), Row.Science.Num() * sizeof(int32), Crc);
		}
	return Crc;
}
uint32 ObjectSignature(const AEIMapActor& Map)
{
	uint32 Crc = 0;
	for (const auto& C : Map.QuerySceneChanges())
	{
		const float P[3] = {C.position ? C.position->x : 0.0f, C.position ? C.position->y : 0.0f, C.position ? C.position->z : 0.0f};
		const int64 K[] = {C.nid, C.removed ? 1 : 0, C.position ? 1 : 0};
		Crc = FCrc::MemCrc32(P, sizeof(P), FCrc::MemCrc32(K, sizeof(K), Crc));
	}
	return Crc;
}
bool ApplyScenery(AEIMapActor& Map, const FEICoopGuestScenery& S, bool bFresh, bool& bQuestMobApplied)
{
	// 1. Files first: their levers and objects are rows below (world.add_mob_objects; the quest's .mob joins by
	//    MergeSideQuest's rule, a template and a NID the zone lacks). Units in them come as replicas.
	if (S.LeverRevision >= 0)
	{
		// The host's AddMob: the files' torches and their fire (ONE-torch-fire).
		const auto Add = [&Map](const FString& File, EEIMobLoad LoadMode)
		{
			ei::Mob Added;
			EIWorldPresentation::AddMob(Map, File, Added, LoadMode);
		};
		if (!S.QuestMob.IsEmpty() && !bQuestMobApplied)
		{
			Add(S.QuestMob.ToLower() + TEXT(".mob"), EEIMobLoad::Once);
			bQuestMobApplied = true;
		}
		// Replicated lists are cumulative. A repeat is a new row, never a repeated packet.
		for (int32 I = Map.ReceivedMobCount; I < S.AddedMobs.Num(); ++I)
		{
			EEIMobLoad LoadMode;
			if (!EIReadMobLoad(S.AddedMobModes, S.AddedMobs.Num(), I, LoadMode)) return false;
			Add(S.AddedMobs[I], LoadMode);
			++Map.ReceivedMobCount;
		}
	}
	// 2. Moved and removed objects (SetCP, RemoveObjectFromServer), as a load restores them; only what differs
	//    from what this map already shows, so a lift's step rebuilds the lift alone.
	bool bOk = true;
	if (S.ObjectRevision >= 0)
	{
		TMap<int64, ei::navheight::ObjectChange> Shown;
		for (const auto& C : Map.QuerySceneChanges()) Shown.Add(C.nid, C);
		std::vector<ei::navheight::ObjectChange> Changes;
		for (const FEISavedScriptObject& O : S.Objects)
		{
			ei::navheight::ObjectChange C;
			C.nid = O.Nid;
			C.removed = O.bRemoved;
			if (O.bHasPosition) C.position = ei::Vec3{float(O.Position.X), float(O.Position.Y), float(O.Position.Z)};
			if (const auto* Was = Shown.Find(C.nid); Was && Was->removed == C.removed && Was->position.has_value() == C.position.has_value()
				&& (!C.position || (Was->position->x == C.position->x && Was->position->y == C.position->y && Was->position->z == C.position->z))) continue;
			Changes.push_back(C);
		}
		if (!Changes.empty()) bOk = Map.RestoreQuerySceneChanges(Changes);
	}
	// 3. Levers: LeverSystem.receive, restore_science and enabled.
	if (S.LeverRevision >= 0)
		for (const FEISavedLever& Row : S.Levers)
			if (AEILever* L = Map.FindLever(Row.Nid))
			{
				// CL-517: LeverSystem._sound on every peer, for the switches the host sounded (its row's count).
				if (ei::coopguest::leverSounds(L->SwitchSounds, Row.SwitchSounds, bFresh)) L->PlaySwitchSound();
				L->SwitchSounds = Row.SwitchSounds;
				switch (ei::coopguest::leverApply(L->State(), L->IsMoving(), Row.State, Row.MotionKind != 0, bFresh))
				{
				case ei::coopguest::LeverApply::Resume:
				case ei::coopguest::LeverApply::Settle:
					L->Apply(Row);  // resumes the host's motion where it is, or settles at its pose
					break;
				default:
					L->Rules.enabled = Row.bEnabled;
					if (Row.Science.Num() == 3) L->Rules.science.assign(Row.Science.GetData(), Row.Science.GetData() + 3);
					break;
				}
			}
	return bOk;
}
bool Send(const UObject* Context, ei::coopguest::Order Kind, const FString& A, const FString& B, const FString& C, const TArray<FString>& List1, const TArray<FString>& List2, bool bFlag, int64 Entity)
{
	auto* PC = Guest(Context);
	if (!PC) return false;
	FEICoopGuestOrder Order;
	Order.Kind = uint8(Kind);
	Order.A = A;
	Order.B = B;
	Order.C = C;
	Order.List1 = List1;
	Order.List2 = List2;
	Order.bFlag = bFlag;
	Order.Entity = Entity;
	const auto* Camp = UEICampSubsystem::Get(Context);
	Order.Shop = Camp ? Camp->ShopId : 0;
	PC->SendGuestOrder(Order);
	return true;
}
bool PackBytes(const UScriptStruct* Type, const void* Value, TArray<uint8>& Out)
{
	TArray<uint8> Raw;
	FMemoryWriter Writer(Raw, true);
	FObjectAndNameAsStringProxyArchive Ar(Writer, false);
	const_cast<UScriptStruct*>(Type)->SerializeItem(Ar, const_cast<void*>(Value), nullptr);
	if (Raw.Num() > PackLimit)
	{
		UE_LOG(LogTemp, Error, TEXT("Guest document %s exceeds receive limit (%d bytes)"), *Type->GetName(), Raw.Num());
		Out.Reset();
		return false;
	}
	int32 Size = FCompression::CompressMemoryBound(NAME_Zlib, Raw.Num());
	Out.SetNumUninitialized(Size + sizeof(int32));
	if (!FCompression::CompressMemory(NAME_Zlib, Out.GetData() + sizeof(int32), Size, Raw.GetData(), Raw.Num())) {Out.Reset();return false;}
	const int32 RawSize = Raw.Num();
	FMemory::Memcpy(Out.GetData(), &RawSize, sizeof(int32));
	Out.SetNum(Size + sizeof(int32));
	return true;
}
bool UnpackBytes(const UScriptStruct* Type, void* Value, const TArray<uint8>& In)
{
	if (In.Num() <= int32(sizeof(int32))) return false;
	int32 RawSize = 0;
	FMemory::Memcpy(&RawSize, In.GetData(), sizeof(int32));
	if (RawSize <= 0 || RawSize > PackLimit) return false;
	TArray<uint8> Raw;
	Raw.SetNumUninitialized(RawSize);
	if (!FCompression::UncompressMemory(NAME_Zlib, Raw.GetData(), RawSize, In.GetData() + sizeof(int32), In.Num() - sizeof(int32))) return false;
	FMemoryReader Reader(Raw, true);
	FObjectAndNameAsStringProxyArchive Ar(Reader, false);
	const_cast<UScriptStruct*>(Type)->SerializeItem(Ar, Value, nullptr);
	return !Reader.IsError();
}
FMainParty MainParty(UEISaveGame& Save)
{
	const bool bAstral = Save.CampaignId == TEXT("lost_in_astral");
	const auto Named = [&Save](const FString& Name) {return Save.Parties.FindByPredicate([&Name](const FEISavedParty& P) {return P.Name == Name;});};
	const FString Party = UTF8_TO_TCHAR(ei::coopguest::mainParty(bAstral, TCHAR_TO_UTF8(*Save.CurrentParty), Named(TEXT("FSusel")) != nullptr).c_str());
	FMainParty Out{&Save.Party, &Save.Money, &Save.Bag};
	if (bAstral && Party != Save.CurrentParty)
		if (FEISavedParty* P = Named(Party)) Out = {&P->Members, &P->Money, &P->Bag};
	return Out;
}
bool MergeInto(UEISaveGame& Save, const FEICoopGuestProgress& P, const UObject* Context)
{
	const FMainParty Main = MainParty(Save);
	if (!Main.Roster || Main.Roster->IsEmpty()) return false;
	if (P.bReplaceCheckpoint && P.bCompleteCheckpoint)
	{
		// Checkpoint.clear_story: a shared resume's packages carry the host's whole story; the save's own
		// story variables, zones, side quests and quest items go first (its hero, purse and items stay).
		for (auto It = Save.ScriptVars.CreateIterator(); It; ++It)
			if (ei::coopguest::clearedByCheckpoint(TCHAR_TO_UTF8(*It.Key()))) It.RemoveCurrent();
		Save.Zones.Reset();
		Save.SideQuests.Reset();
		if (Context)
			for (auto It = Main.Bag->CreateIterator(); It; ++It)
				if (IsQuestItem(Context, It.Key())) It.RemoveCurrent();
	}
	for (const TPair<FString, float>& V : P.Vars) Save.ScriptVars.Add(V.Key, V.Value);
	FEISavedUnit Merged = P.Hero;
	const FEISavedUnit& Old = (*Main.Roster)[0];
	// The hero's own name and place in its own game (CoopProgress.merge).
	if (!Old.DisplayName.IsEmpty())
	{
		Merged.DisplayName = Old.DisplayName;
		Merged.bHasNameSource = Old.bHasNameSource;
		Merged.NameSourceKind = Old.NameSourceKind;
		Merged.NameSourceValue = Old.NameSourceValue;
		Merged.MobName = Old.MobName;
	}
	Merged.Location = Old.Location;
	Merged.Yaw = Old.Yaw;
	Merged.Gait = Old.Gait;
	EISavedEffects::Drop(Merged);
	(*Main.Roster)[0] = Merged;
	*Main.Money = P.Money;
	*Main.Bag = P.Bag;
	// coop_progress.gd merge: the zones shared as they were left, and the campaign's quest items
	// gained or used up with them, so the variables never stand without their world.
	for (const FEISavedZone& Z : P.Zones)
	{
		if (Z.Id.IsEmpty()) continue;
		FEISavedZone* Stored = Save.Zones.FindByPredicate([&Z](const FEISavedZone& S) {return S.Id.Equals(Z.Id, ESearchCase::IgnoreCase);});
		if (Stored) Stored->Bytes = Z.Bytes;
		else Save.Zones.Add(Z);
	}
	for (const TPair<FString, int32>& Q : P.QuestItems)
	{
		if (Q.Value > 0) Main.Bag->Add(Q.Key, Q.Value);
		else Main.Bag->Remove(Q.Key);
	}
	for (const TPair<FString, FString>& S : P.SideQuests)
	{
		if (S.Value.IsEmpty()) Save.SideQuests.Remove(S.Key);
		else Save.SideQuests.Add(S.Key, S.Value);
	}
	// coop.applied: this save holds every package of the tally up to this one.
	if (!P.Tally.IsEmpty()) Save.CoopApplied.Add(P.Tally, P.Sequence);
	return true;
}
namespace
{
FString CoopOpeningAsset(FString Name, const TCHAR* Extension)
{
	Name.TrimStartAndEndInline();
	Name.ToLowerInline();
	Name.ReplaceInline(TEXT("\\"), TEXT("/"));
	if (Name.StartsWith(TEXT("/")) || Name.Contains(TEXT(":")) ||
		Name.Contains(TEXT("?")) || Name.Contains(TEXT("#")))
		return FString();
	Name.RemoveFromStart(TEXT("maps/"));
	Name.RemoveFromEnd(Extension);
	if (Name.IsEmpty() || Name.StartsWith(TEXT("/")) || Name.EndsWith(TEXT("/")) || Name.Contains(TEXT("//")))
		return FString();
	TArray<FString> Parts;
	Name.ParseIntoArray(Parts, TEXT("/"), false);
	for (const FString& Part : Parts)
		if (Part.IsEmpty() || Part == TEXT(".") || Part == TEXT("..")) return FString();
	return Name;
}

bool CoopOpeningPartyLead(const FEISavedUnit& Unit)
{
	return Unit.bPresent && Unit.Merc < 0 && !Unit.bPending && !Unit.bRoster &&
		!Unit.bDismissedMerc && !Unit.bTravelWaiting && !Unit.bPetRecord && !Unit.IsPet();
}

struct FCoopOpeningRefs
{
	TSet<int64> Scene;
	TSet<int64> HostParty;
	TSet<int64> RecipientMapActors;
	TSet<FGuid> ScenePets;
	TSet<int64> OmittedOrders;
	TArray<int32> DetachedRows;
	int64 HostLead = 0;
	int64 RecipientLead = 0;

	bool SceneActor(int64 Id) const {return Scene.Contains(Id);}
	int64 NarrativeActor(int64 Id) const
	{
		if (SceneActor(Id) || RecipientMapActors.Contains(Id)) return Id;
		return Id && Id == HostLead ? RecipientLead : 0;
	}
	int64 Narrative(int64 Id) const
	{
		if (const int64 Actor = NarrativeActor(Id)) return Actor;
		// Map scenery and unchanged legacy authored units need not have saved rows.
		if (Id > 0 && Id < ei::scriptidentity::PartyBase && !HostParty.Contains(Id)) return Id;
		return 0;
	}

	void ProjectValue(FEIScriptValue& Value) const
	{
		if (Value.Kind == uint8(ei::script::Value::Obj))
		{
			Value.Obj = Narrative(Value.Obj);
			if (!Value.Obj) Value.Kind = uint8(ei::script::Value::Null);
		}
		else if (Value.Kind == uint8(ei::script::Value::Group))
		{
			TArray<int64> Kept;
			TMap<int64, int64> FirstOrigin;
			for (int64 Id : Value.Group)
			{
				const int64 Projected = Narrative(Id);
				if (!Projected) continue;
				const int64* Origin = FirstOrigin.Find(Projected);
				if (Origin && *Origin != Id) continue;
				if (!Origin) FirstOrigin.Add(Projected, Id);
				Kept.Add(Projected);
			}
			Value.Group = MoveTemp(Kept);
		}
	}

	bool ProjectThread(FEIScriptThread& Thread, TMap<FString, FEIScriptValue>& Globals) const
	{
		for (auto& Pair : Thread.Locals) ProjectValue(Pair.Value);
		if (Thread.WaitUnit)
			Thread.WaitUnit = OmittedOrders.Contains(Thread.WaitUnit) ? 0 : NarrativeActor(Thread.WaitUnit);
		for (int32 Depth = 0; Depth < Thread.Frames.Num(); ++Depth)
		{
			FEIScriptFrame& Frame = Thread.Frames[Depth];
			if (!Frame.bLoop) continue;
			if (Depth == 0 || !Frame.Items.IsValidIndex(Frame.K)) return false;

			TArray<int64> Kept;
			TMap<int64, int64> Origins;
			int32 Current = INDEX_NONE, Next = INDEX_NONE;
			for (int32 I = 0; I < Frame.Items.Num(); ++I)
			{
				const int64 Id = Frame.Items[I];
				const int64 Projected = Narrative(Id);
				if (!Projected) continue;
				const int64* Origin = Origins.Find(Projected);
				if (Origin && *Origin != Id) continue;
				if (!Origin) Origins.Add(Projected, Id);
				const int32 NewIndex = Kept.Add(Projected);
				if (I == Frame.K) Current = NewIndex;
				if (I > Frame.K && Next == INDEX_NONE) Next = NewIndex;
			}
			Frame.Items = MoveTemp(Kept);
			if (Current != INDEX_NONE)
			{
				Frame.K = Current;
				continue;
			}

			// The parent frame already advanced past For. Restart the next
			// surviving iteration, or let the parent continue after the loop.
			Thread.bSleeping = Thread.bWaiting = false;
			Thread.SleepTicks = 0;
			Thread.WaitUnit = 0;
			Thread.WaitLeft = Thread.PollLeft = 0.0;
			if (Next != INDEX_NONE)
			{
				Frame.K = Next;
				Frame.I = 0;
				FEIScriptValue Value;
				Value.Kind = uint8(ei::script::Value::Obj);
				Value.Obj = Frame.Items[Next];
				if (auto* Local = Thread.Locals.Find(Frame.ForVar)) *Local = MoveTemp(Value);
				else Globals.Add(Frame.ForVar, MoveTemp(Value));
			}
			Thread.Frames.SetNum(Depth + (Next != INDEX_NONE ? 1 : 0), EAllowShrinking::No);
			break;
		}
		return true;
	}
};

bool CoopOpeningMapRef(const UEISaveGame& Scene, int32 Ref)
{
	return Ref == INDEX_NONE || (Scene.Units.IsValidIndex(Ref) && Scene.Units[Ref].bPresent);
}

void CoopOpeningAction(FEISavedUnit& Unit, const UEISaveGame& Scene, const FCoopOpeningRefs& Refs)
{
	if (Unit.bControlled)
	{
		Unit.PhaseDirectIn = -1.0f;
		Unit.PhaseLeverNid = -1;
	}
	Unit.bControlled = false;
	Unit.FollowParty = INDEX_NONE;
	if (!CoopOpeningMapRef(Scene, Unit.FollowSpawn)) Unit.FollowSpawn = INDEX_NONE;

	if (Unit.AttackParty != INDEX_NONE || !CoopOpeningMapRef(Scene, Unit.AttackSpawn) ||
		(Unit.AttackPet.IsValid() && !Refs.ScenePets.Contains(Unit.AttackPet)))
	{
		Unit.AttackParty = Unit.AttackSpawn = INDEX_NONE;
		Unit.AttackPet.Invalidate();
	}
	if (Unit.PhaseBlowParty != INDEX_NONE || !CoopOpeningMapRef(Scene, Unit.PhaseBlowSpawn) ||
		(Unit.PhaseBlowPet.IsValid() && !Refs.ScenePets.Contains(Unit.PhaseBlowPet)))
	{
		Unit.PhaseBlowParty = Unit.PhaseBlowSpawn = INDEX_NONE;
		Unit.PhaseBlowPet.Invalidate();
		Unit.PhaseBlowIn = -1.0f;
		Unit.bPhaseBlowLands = false;
	}
	TArray<int32> Noticed;
	for (int32 I = 0; I < Unit.NoticedParty.Num() && I < Unit.NoticedSpawn.Num(); ++I)
	{
		const int32 Spawn = Unit.NoticedSpawn[I];
		if (Unit.NoticedParty[I] == INDEX_NONE && Spawn >= 0 && CoopOpeningMapRef(Scene, Spawn)) Noticed.Add(Spawn);
	}
	Unit.NoticedSpawn = MoveTemp(Noticed);
	Unit.NoticedParty.Init(INDEX_NONE, Unit.NoticedSpawn.Num());
	Unit.ScriptNpc.FollowTarget = Unit.ScriptNpc.bFollowParty
		? (Unit.ScriptNpc.FollowTarget == Refs.HostLead ? Refs.RecipientLead : 0)
		: (Refs.SceneActor(Unit.ScriptNpc.FollowTarget) ? Unit.ScriptNpc.FollowTarget : 0);
	if (!Unit.ScriptNpc.FollowTarget) Unit.ScriptNpc.bFollowParty = false;
}

bool ProjectCoopOpeningActors(UEISaveGame& Scene, const UEISaveGame& Recipient)
{
	FCoopOpeningRefs Refs;
	TMap<int32, const FEISavedUnit*> OwnedRows;
	if (!Recipient.bRedeploy)
	{
		for (const FEISavedUnit& Unit : Recipient.Party)
		{
			if (!Unit.bPresent || !Unit.bZoneUnit || !Unit.bHasScriptIdentity || Unit.bPending || Unit.bDismissedMerc
				// The host's deploy rule, not a copy of it (CL-319).
				|| !ei::training::partyRecordOnField(Unit.bTravelWaiting, TCHAR_TO_UTF8(*Unit.TravelWaitingZone), TCHAR_TO_UTF8(*Recipient.Zone),
					Unit.bPetRecord, TCHAR_TO_UTF8(*Unit.PetParty), TCHAR_TO_UTF8(*Recipient.CurrentParty)))
				continue;
			const int32 Slot = Unit.ScriptIdentitySpawnIndex;
			if (!Recipient.Units.IsValidIndex(Slot) || !Scene.Units.IsValidIndex(Slot)) return false;
			const auto& Own = Recipient.Units[Slot];
			auto& Shared = Scene.Units[Slot];
			if (!Own.bPresent || !Own.bHasScriptIdentity || Own.ScriptIdentity != Unit.ScriptIdentity
				|| (Shared.bPresent && Shared.bHasScriptIdentity && Shared.ScriptIdentity != Unit.ScriptIdentity))
				return false;
			OwnedRows.Add(Slot, &Own);
			Refs.RecipientMapActors.Add(Unit.ScriptIdentity);
			// The shared snapshot cannot resume physical actions against
			// a body whose current state belongs to the recipient.
			Shared.bPresent = false;
		}
	}
	for (const FEISavedUnit& Unit : Scene.Party)
	{
		if (Unit.bHasScriptIdentity && Unit.ScriptIdentity) Refs.HostParty.Add(Unit.ScriptIdentity);
		if (!Unit.bZoneUnit && Unit.Merc >= 0 && !Unit.MobName.IsEmpty())
			Refs.HostParty.Add(ei::script::nameId(TCHAR_TO_UTF8(*Unit.MobName)));
	}
	for (const FEISavedCoopGuest& Guest : Scene.CoopGuests)
		if (Guest.Hero.bHasScriptIdentity && Guest.Hero.ScriptIdentity) Refs.HostParty.Add(Guest.Hero.ScriptIdentity);
	if (!Scene.Party.IsEmpty() && CoopOpeningPartyLead(Scene.Party[0]))
	{
		const auto& Lead = Scene.Party[0];
		Refs.HostLead = Lead.bHasScriptIdentity ? Lead.ScriptIdentity : ei::scriptidentity::PartyBase;
		Refs.HostParty.Add(Refs.HostLead);
	}
	if (Scene.CurrentParty.Equals(Recipient.CurrentParty, ESearchCase::IgnoreCase) && !Recipient.Party.IsEmpty()
		&& CoopOpeningPartyLead(Recipient.Party[0]))
	{
		const auto& Lead = Recipient.Party[0];
		Refs.RecipientLead = Lead.bHasScriptIdentity && !Recipient.bRedeploy
			? Lead.ScriptIdentity : ei::scriptidentity::PartyBase;
	}

	const auto Register = [&Refs](const FEISavedUnit& Unit)
	{
		if (Unit.bHasScriptIdentity && Unit.ScriptIdentity) Refs.Scene.Add(Unit.ScriptIdentity);
		if (!Unit.IsPet() || !Unit.PetId.IsValid()) return true;
		if (Refs.ScenePets.Contains(Unit.PetId)) return false;
		Refs.ScenePets.Add(Unit.PetId);
		return true;
	};
	for (FEISavedUnit& Unit : Scene.Units)
	{
		if (!Unit.bPresent) continue;
		// The host's recruited or carried bodies left with its party.
		if (Unit.Merc >= 0 || (Unit.IsPet() && !Unit.bDead))
		{
			if (Unit.bHasScriptIdentity && Unit.ScriptIdentity) Refs.HostParty.Add(Unit.ScriptIdentity);
			Unit.bPresent = Unit.bLooted = false;
			continue;
		}
		if (!Register(Unit)) return false;
	}
	TArray<FEISavedUnit> Detached;
	Refs.DetachedRows.Init(INDEX_NONE, Scene.DetachedUnits.Num());
	for (int32 I = 0; I < Scene.DetachedUnits.Num(); ++I)
	{
		auto& Unit = Scene.DetachedUnits[I];
		if (!Unit.bPresent || (Unit.IsPet() && !Unit.bDead)
			|| (Unit.bHasScriptIdentity && Refs.RecipientMapActors.Contains(Unit.ScriptIdentity)))
		{
			if (Unit.bHasScriptIdentity && Unit.ScriptIdentity) Refs.HostParty.Add(Unit.ScriptIdentity);
			continue;
		}
		if (!Register(Unit)) return false;
		Unit.Merc = INDEX_NONE;
		Refs.DetachedRows[I] = Detached.Add(MoveTemp(Unit));
	}
	Scene.DetachedUnits = MoveTemp(Detached);
	if (Refs.RecipientLead && Refs.Scene.Contains(Refs.RecipientLead)) return false;

	for (FEISavedUnit& Unit : Scene.Units) if (Unit.bPresent) CoopOpeningAction(Unit, Scene, Refs);
	for (FEISavedUnit& Unit : Scene.DetachedUnits) CoopOpeningAction(Unit, Scene, Refs);
	Scene.RunningSpells.RemoveAll([&](const FEISavedSpell& Spell)
	{
		if (Spell.Kind == 4) return false; // Scene danger has no actor endpoint.
		const bool bMapCaster = Spell.Caster >= 0 && CoopOpeningMapRef(Scene, Spell.Caster);
		const bool bMapTarget = Spell.Target >= 0 && CoopOpeningMapRef(Scene, Spell.Target);
		const bool bPetCaster = (Spell.Kind == 2 || Spell.Kind == 3) && Refs.ScenePets.Contains(Spell.CasterPet);
		const bool bPetTarget = (Spell.Kind == 2 || Spell.Kind == 3) && Refs.ScenePets.Contains(Spell.TargetPet);
		// A -1 caster can be an unsaved online participant. Treat it as
		// unprojectable for effects which can act without their original owner.
		return Spell.Kind < 0 || Spell.Kind > 5 || (!bMapCaster && !bPetCaster) ||
			(Spell.CasterPet.IsValid() && !bPetCaster) ||
			(Spell.TargetPet.IsValid() && !bPetTarget) ||
			(Spell.Target != INDEX_NONE && !bMapTarget && !bPetTarget) ||
			(Spell.bNeedsTarget && !bMapTarget && !bPetTarget);
	});
	const auto ShotRef = [&](FEISavedMissileActorRef& Ref)
	{
		switch (Ref.Kind)
		{
		case EISavedMissileActorKind::None: return true;
		case EISavedMissileActorKind::Unit: return Ref.Index >= 0 && CoopOpeningMapRef(Scene, Ref.Index);
		case EISavedMissileActorKind::Detached:
			if (!Refs.DetachedRows.IsValidIndex(Ref.Index)) return false;
			Ref.Index = Refs.DetachedRows[Ref.Index];
			return Ref.Index != INDEX_NONE;
		default: return false;
		}
	};
	// Project both endpoints on a separate array; RemoveAll predicates are read-only.
	TArray<FEISavedPhysicalShot> Shots;
	for (FEISavedPhysicalShot& Shot : Scene.PhysicalShots)
		if (Shot.Source.Kind != EISavedMissileActorKind::None && ShotRef(Shot.Source) && ShotRef(Shot.Target))
			Shots.Add(MoveTemp(Shot));
	Scene.PhysicalShots = MoveTemp(Shots);

	TArray<FEISavedScriptOrder> Orders;
	for (FEISavedScriptOrder& Order : Scene.ScriptOrders)
	{
		const int64 Original = Order.Unit;
		Order.Unit = Refs.NarrativeActor(Order.Unit);
		if (!Order.Unit)
		{
			Refs.OmittedOrders.Add(Original);
			continue;
		}
		const auto Target = [&](int64 Id)
		{
			const int64 Projected = Refs.NarrativeActor(Id);
			return Projected == Order.Unit ? int64(0) : Projected;
		};
		if (Order.Target)
		{
			Order.Target = Target(Order.Target);
			if (!Order.Target)
			{
				Order.State = 0;
				Order.bMoving = false;
			}
		}
		TArray<FEISavedScriptStep> Steps;
		for (auto& Step : Order.Steps)
			if (!Step.Target || (Step.Target = Target(Step.Target)) != 0) Steps.Add(MoveTemp(Step));
		Order.Steps = MoveTemp(Steps);
		if (Order.State || !Order.Steps.IsEmpty()) Orders.Add(MoveTemp(Order));
		else Refs.OmittedOrders.Add(Original);
	}
	Scene.ScriptOrders = MoveTemp(Orders);
	for (auto& Pair : Scene.ScriptGlobals) Refs.ProjectValue(Pair.Value);
	for (auto& Thread : Scene.ScriptThreads)
		if (!Refs.ProjectThread(Thread, Scene.ScriptGlobals)) return false;
	Scene.ScriptWorldFx.RemoveAll([&](const FEISavedScriptFxCommand& Command)
	{
		const auto Physical = [&](int64 Id)
		{
			return Refs.SceneActor(Id) || (Id && Refs.Narrative(Id) == Id
				&& !Refs.HostParty.Contains(Id) && !Refs.RecipientMapActors.Contains(Id));
		};
		for (const auto& Arg : Command.Args)
		{
			if (Arg.Kind == uint8(ei::script::Value::Obj) && Arg.Obj && !Physical(Arg.Obj)) return true;
			if (Arg.Kind == uint8(ei::script::Value::Group))
				for (const int64 Id : Arg.Group) if (Id && !Physical(Id)) return true;
		}
		return false;
	});
	for (const auto& Row : OwnedRows) Scene.Units[Row.Key] = *Row.Value;
	return true;
}
}

bool RestoreOpeningZone(UEISaveGame& Save, bool* Applied)
{
	if (Applied) *Applied = false;
	if (Save.CoopApplied.IsEmpty() || Save.Zone.IsEmpty()) return true;
	const FEISavedZone* Credit = nullptr;
	for (const FEISavedZone& Row : Save.Zones)
	{
		if (!Row.Id.Equals(Save.Zone, ESearchCase::IgnoreCase)) continue;
		if (Credit) return false;
		Credit = &Row;
	}
	if (!Credit) return true;
	if (!UEISaveGame::Readable(Save.Version)) return false;
	auto* Scene = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Credit->Bytes));
	if (!Scene || !UEISaveGame::Readable(Scene->Version) || Scene->CampaignId != Save.CampaignId ||
		!Scene->Zone.Equals(Save.Zone, ESearchCase::IgnoreCase) ||
		(Scene->bImportedGodot && !Save.bImportedGodot) ||
		!EIMods::SavedError(Scene->ModConfig).IsEmpty() ||
		!EIScriptIdentity::ValidateArchive(*Scene))
		return false;

	const FString RecipientMap = CoopOpeningAsset(Save.Map, TEXT(".mpr"));
	const FString SceneMap = CoopOpeningAsset(Scene->Map, TEXT(".mpr"));
	const FString RecipientMob = Save.Mob.IsEmpty() ? RecipientMap : CoopOpeningAsset(Save.Mob, TEXT(".mob"));
	const FString SceneMob = Scene->Mob.IsEmpty() ? SceneMap : CoopOpeningAsset(Scene->Mob, TEXT(".mob"));
	if (SceneMap.IsEmpty() || SceneMap != RecipientMap || SceneMob.IsEmpty() || SceneMob != RecipientMob ||
		(!Scene->Diplomacy.IsEmpty() && Scene->Diplomacy.Num() != 1024) ||
		!FMath::IsFinite(Scene->WorldHour) || Scene->WorldHour < 0.0f || Scene->WorldHour >= 24.0f)
		return false;
	TSet<FString> Added;
	for (int32 I = 0; I < Scene->AddedMobs.Num(); ++I)
	{
		FString& Mob = Scene->AddedMobs[I];
		const FString Name = CoopOpeningAsset(Mob, TEXT(".mob"));
		EEIMobLoad LoadMode;
		if (Name.IsEmpty() || !EIReadMobLoad(Scene->AddedMobModes, Scene->AddedMobs.Num(), I, LoadMode)) return false;
		if (LoadMode == EEIMobLoad::Once)
		{
			if (Added.Contains(Name)) return false;
			Added.Add(Name);
		}
		Mob = Name + TEXT(".mob");
	}
	if (!ProjectCoopOpeningActors(*Scene, Save)) return false;
	Scene->Party = Save.Party;
	Scene->CurrentParty = Save.CurrentParty;
	Scene->bRedeploy = Save.bRedeploy;
	if (!EIScriptIdentity::ValidateArchive(*Scene)) return false;

	// Only this scene's fields are adopted. Raw zone bytes still sign the checkpoint.
	Save.Map = SceneMap;
	Save.Mob = SceneMob;
	Save.Diplomacy = MoveTemp(Scene->Diplomacy);
	Save.AddedMobs = MoveTemp(Scene->AddedMobs);
	Save.AddedMobModes = MoveTemp(Scene->AddedMobModes);
	Save.Units = MoveTemp(Scene->Units);
	Save.DetachedUnits = MoveTemp(Scene->DetachedUnits);
	Save.WaterLevels = MoveTemp(Scene->WaterLevels);
	Save.AlarmOn = MoveTemp(Scene->AlarmOn);
	Save.AlarmTime = MoveTemp(Scene->AlarmTime);
	Save.AlarmPos = MoveTemp(Scene->AlarmPos);
	Save.Pools = MoveTemp(Scene->Pools);
	Save.Levers = MoveTemp(Scene->Levers);
	Save.Traps = MoveTemp(Scene->Traps);
	Save.Tornadoes = MoveTemp(Scene->Tornadoes);
	Save.RunningSpells = MoveTemp(Scene->RunningSpells);
	Save.PhysicalShots = MoveTemp(Scene->PhysicalShots);
	Save.bScriptSceneState = Scene->bScriptSceneState;
	Save.ScriptSceneObjects = MoveTemp(Scene->ScriptSceneObjects);
	Save.bScriptState = Scene->bScriptState;
	Save.bScriptLiaPatch = Scene->bScriptLiaPatch;
	Save.ScriptLiaPatchRevision = Scene->ScriptLiaPatchRevision;
	Save.ScriptLiaPatchScript = MoveTemp(Scene->ScriptLiaPatchScript);
	Save.ScriptGlobals = MoveTemp(Scene->ScriptGlobals);
	Save.ScriptAreas = MoveTemp(Scene->ScriptAreas);
	Save.ScriptThreads = MoveTemp(Scene->ScriptThreads);
	Save.ScriptOrders = MoveTemp(Scene->ScriptOrders);
	Save.ScriptQuestSource = MoveTemp(Scene->ScriptQuestSource);
	Save.bScriptWorldFx = Scene->bScriptWorldFx;
	Save.ScriptFxAuto = Scene->ScriptFxAuto;
	Save.ScriptFxSoundAuto = Scene->ScriptFxSoundAuto;
	Save.ScriptWorldFx = MoveTemp(Scene->ScriptWorldFx);
	Save.WorldHour = Scene->WorldHour;
	Save.bTimeFixed = Scene->bTimeFixed;
	if (Applied) *Applied = true;
	return true;
}

bool IsQuestItem(const UObject* Context, const FString& Id) { return UEIGameDataSubsystem::IsQuestItem(Context, Id); }
FString Signature(const ei::coopguest::Story& Story)
{
	const std::string Text = ei::coopguest::storyText(Story);
	FSHAHash Hash;
	FSHA1::HashBuffer(Text.data(), Text.size(), Hash.Hash);
	return Hash.ToString();
}
ei::coopguest::Story BringStory(const UObject* Context, const FEICoopGuestBring& Bring)
{
	ei::coopguest::Story S;
	for (const TPair<FString, float>& V : Bring.Vars) S.vars[TCHAR_TO_UTF8(*V.Key)] = V.Value;
	for (const FString& Z : Bring.Visited) S.visited.push_back(TCHAR_TO_UTF8(*Z));
	for (const TPair<FString, FString>& Q : Bring.SideQuests) S.sideQuests[TCHAR_TO_UTF8(*Q.Key)] = TCHAR_TO_UTF8(*Q.Value);
	for (const TPair<FString, int32>& Item : Bring.Bag)
		if (Item.Value > 0 && IsQuestItem(Context, Item.Key)) S.questItems[TCHAR_TO_UTF8(*Item.Key)] = Item.Value;
	S.zone = TCHAR_TO_UTF8(*Bring.Zone);
	S.leadPrototype = TCHAR_TO_UTF8(*Bring.Hero.Prototype);
	return S;
}
FString WorldSignature(const TMap<FString, TArray<uint8>>& Zones)
{
	// Checkpoint.world_signature: the stored zones, in id order.
	TArray<FString> Ids;
	Zones.GetKeys(Ids);
	Ids.Sort([](const FString& A, const FString& B) {return A.ToLower() < B.ToLower();});
	FSHA1 Sha;
	for (const FString& Id : Ids)
	{
		const FTCHARToUTF8 Name(*Id.ToLower());
		Sha.Update(reinterpret_cast<const uint8*>(Name.Get()), Name.Length() + 1);
		const TArray<uint8>& Bytes = Zones[Id];
		const uint32 Size = uint32(Bytes.Num());
		Sha.Update(reinterpret_cast<const uint8*>(&Size), sizeof(Size));
		if (Bytes.Num()) Sha.Update(Bytes.GetData(), Bytes.Num());
	}
	Sha.Final();
	FSHAHash Hash;
	Sha.GetHash(Hash.Hash);
	return Hash.ToString();
}
FString WorldSignature(const UEISaveGame& Save)
{
	TMap<FString, TArray<uint8>> Zones;
	for (const FEISavedZone& Z : Save.Zones) if (!Z.Id.IsEmpty()) Zones.Add(Z.Id.ToLower(), Z.Bytes);
	return WorldSignature(Zones);
}
bool BringFromSave(const UObject* Context, UEISaveGame& Save, FEICoopGuestBring& Out)
{
	// CoopProgress.main_party / main_hero / main_bag.
	const FMainParty Main = MainParty(Save);
	if (!Main.Roster || Main.Roster->IsEmpty()) return false;
	Out.Money = *Main.Money;
	Out.Bag = *Main.Bag;
	Out.Hero = (*Main.Roster)[0];
	Out.Vars = Save.ScriptVars;
	Out.Zone = Save.Zone;
	Out.SideQuests = Save.SideQuests;
	Out.Applied = Save.CoopApplied;
	Out.Visited.Reset();
	for (const FEISavedZone& Z : Save.Zones) Out.Visited.Add(Z.Id);
	if (!Save.Zone.IsEmpty()) Out.Visited.AddUnique(Save.Zone);
	// Checkpoint.receipts: the tallies whose last complete package this save still stands at.
	Out.Checkpoints.Reset();
	const FString Current = Signature(BringStory(Context, Out));
	const FString World = WorldSignature(Save);
	for (const TPair<FString, FString>& C : Save.CoopCheckpoints)
		if (C.Value == Current && Save.CoopCheckpointWorlds.FindRef(C.Key) == World) Out.Checkpoints.Add(C.Key, Current);
	return true;
}
void StampCheckpoint(const UObject* Context, UEISaveGame& Save, const FEICoopGuestProgress& P)
{
	// CoopProgress.merge: after a complete package, the merged save's own story and world signatures.
	if (!P.bCompleteCheckpoint || P.Tally.IsEmpty()) return;
	FEICoopGuestBring Mine;
	if (!BringFromSave(Context, Save, Mine)) return;
	Save.CoopCheckpoints.Add(P.Tally, Signature(BringStory(Context, Mine)));
	Save.CoopCheckpointWorlds.Add(P.Tally, WorldSignature(Save));
}
bool ReadBring(const UObject* Context, const FString& Slot, const FString& PlayerName, FEICoopGuestBring& Out, UEISaveGame** Read)
{
	auto* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen() || Slot.IsEmpty()) return false;
	Out.CampaignId = Data->CampaignId();
	if (Slot == UEICoopFrontend::NewHeroSlot)
	{
		// CoopProgress.fresh_state: the campaign's own hero, nothing earned yet.
		Out.bNew = true;
		Out.Hero.Prototype = TEXT("Human Hero");
		Out.Visited.Add(TEXT("gz1g"));
		Out.Zone = TEXT("gz1g");
		return true;
	}
	auto* Save = EISaves::LoadWorld(Slot);
	if (!Save || Save->CampaignId != Out.CampaignId) return false;
	if (Read) *Read = Save;
	return BringFromSave(Context, *Save, Out);
}
}  // namespace EICoopGuest

bool AEICoopSessionPlayerController::GuestCampAvailable() const
{
	// Session.camp_available: a village or the open route map, the same rule as the host's (no living-party
	// condition; Godot has none, ONE-swap).
	return ei::progression::campAvailable(GuestState.bVillage, GuestState.bMapOpen);
}
const FEICoopGuestView* AEICoopSessionPlayerController::GuestEnemyBarView() const
{
	const int64 Own = GuestOwnEntity();
	if (Own <= 0 || GetNetMode() != NM_Client || !IsLocalController() || !EICoopSessionIdentity::MenuSession()
		|| GuestState.TutorialHero != Own || GuestState.TutorialEpoch != PendingGameplay.Epoch
		|| GuestState.EnemyBarBaseline != PendingGameplay.Baseline
		|| GuestState.EnemyBarEngaged.Num() > int32(ei::coopgame::MaxRows)
		|| GuestState.EnemyBarOutgoing.Num() > int32(ei::coopgame::MaxRows) || GuestState.EnemyBarIncoming.Num() > int32(ei::coopgame::MaxRows)
		|| GuestState.EnemyBarPartyHostile.Num() > int32(ei::coopgame::MaxRows) || GuestState.EnemyBarActing.Num() > int32(ei::coopgame::MaxRows)) return nullptr;
	return &GuestState;
}

void AEICoopPlayerController::SeatRefreshInputUse()
{
	// FieldInputUse's guest feed (CL-440). Transport: this seat has no input observer of the host's kind, so the pad's
	// drive (PadInput.active) is read in here; the pointer and touches come in through RecordGuestEnemyBarPointer.
	const auto* Pad = UEIGamepadSubsystem::Get(this);
	if (Pad && Pad->Driving()) GuestEnemyBarInput.gamepad();
	else GuestEnemyBarInput.pad = false;
}

void AEICoopSessionPlayerController::RecordGuestEnemyBarPointer(const FVector2D& Delta, bool bTouch)
{
	if (UEIGamepadSubsystem::KeyBridge()) return;
	const double Now = FPlatformTime::Seconds();
	if (bTouch) GuestEnemyBarInput.touching(Now);
	else
	{
		const auto* Pad = UEIGamepadSubsystem::Get(this);
		GuestEnemyBarInput.mouse(Delta.X, Delta.Y, Now, Pad && Pad->IgnoreMouse());
	}
}

bool AEICoopSessionPlayerController::HUDPanelDetailsSupported() const
{
	return GetNetMode() == NM_Client && IsLocalController() && EICoopSessionIdentity::MenuSession()
		&& HasGameplayBaseline() && GuestState.bPanelDetailsSupported;
}

void AEICoopSessionPlayerController::HUDRequestPanelDetails(int64 Entity)
{
	if (!HUDPanelDetailsSupported()) return;

	const auto* View = Entity > 0 ? ReadView(Entity) : nullptr;
	WantedPanelEntity = View && View->alive && ei::unitview::canInspect(*View, uint64(PendingGameplay.Epoch)) ? Entity : 0;
	LastPanelDraw = FPlatformTime::Seconds();
	FlushGuestPanelDetails();
}

const FEICoopPanelDetails* AEICoopSessionPlayerController::HUDPanelDetails(int64 Entity) const
{
	if (!HUDPanelDetailsSupported() || Entity <= 0 || Entity != WantedPanelEntity || Entity != SentPanelRequest.entity)
	{
		return nullptr;
	}
	const FEICoopPanelDetails& Details = GuestState.PanelDetails;
	if (!SentPanelRequest.matches(Details.Epoch, Details.Baseline) || !SentPanelRequest.matches(PendingGameplay.Epoch, PendingGameplay.Baseline)
		|| Details.Entity != Entity || GuestState.PanelDetailsSequence != SentPanelRequest.sequence)
	{
		return nullptr;
	}
	const auto* View = ReadView(Entity);
	return View && View->alive && ei::unitview::canInspect(*View, uint64(PendingGameplay.Epoch)) ? &Details : nullptr;
}

void AEICoopSessionPlayerController::FlushGuestPanelDetails()
{
	if (!HUDPanelDetailsSupported()) return;
	const double Now = FPlatformTime::Seconds();
	// A covered or suppressed HUD can stop drawing without an explicit tab change.
	if (Now - LastPanelDraw > 2.0) WantedPanelEntity = 0;
	if (WantedPanelEntity == SentPanelRequest.entity || Now < NextPanelRequest || SentPanelRequest.sequence == MAX_int64) return;

	SentPanelRequest = {PendingGameplay.Epoch, PendingGameplay.Baseline, SentPanelRequest.sequence + 1, WantedPanelEntity};
	NextPanelRequest = Now + 0.25;
	FEICoopGuestOrder Order;
	Order.Kind = uint8(ei::coopguest::Order::InspectPanel);
	Order.A = LexToString(SentPanelRequest.epoch);
	Order.B = LexToString(SentPanelRequest.baseline);
	Order.Sequence = SentPanelRequest.sequence;
	Order.Entity = WantedPanelEntity;
	ServerGuestOrder(Order);
}

void AEICoopSessionPlayerController::ResetGuestPanelDetails()
{
	WantedPanelEntity = 0;
	SentPanelRequest = {};
	LastPanelDraw = NextPanelRequest = 0.0;
	GuestState.PanelDetailsSequence = PendingView.PanelDetailsSequence = 0;
	GuestState.PanelDetails = {};
	PendingView.PanelDetails = {};
}

int64 AEICoopSessionPlayerController::GuestFieldActor() const
{
	const auto& Selected = HUDSelection().selected();
	return GuestDirect.Entity ? GuestDirect.Entity : Selected.empty() ? 0 : int64(Selected.front());
}

bool AEICoopSessionPlayerController::GuestHasLivingActor()
{
	if (!HasGameplayBaseline()) return false;
	const auto* Actor = HUDView(GuestFieldActor());
	const auto Context = HUDContext();
	return Actor && ei::unitview::canSelectOwned(*Actor, Context.player, Context.epoch);
}

bool AEICoopSessionPlayerController::GuestCanRevive(const ei::unitview::Record& Body)
{
	// CL-330: Game.revive_target through the rule every seat runs (ei::revive::helper: the host's ReviveTarget and the
	// authority's ReviverFor, EIRevive.cpp); the guest supplies the facts of the host's rows. A party unit is one the
	// row marks so (the host's companion has no owner) or a player's own; a helper this player may order is its own
	// with the move order enabled (canRequest: the host's Obeys, a script block refuses loot and move alike).
	using namespace ei::unitview;
	const auto Facts = [](const Record& View)
	{
		ei::revive::Unit Fact;
		Fact.id = View.identity.entity;
		Fact.alive = View.alive;
		Fact.visible = View.visible;
		Fact.heroRecord = (View.targetTraits & trait(TargetTrait::PartyHero)) != 0;
		Fact.party = View.party || View.identity.owner >= 0;
		Fact.x = View.feet[0];
		Fact.y = View.feet[1];
		return Fact;
	};
	const auto Context = HUDContext();
	std::vector<ei::revive::Unit> Helpers;
	// Game.revive_target: any selected helper, in a direct view too (the host's SelectedReviver).
	for (const uint64 Id : HUDSelection().selected())
		if (const auto* Helper = HUDView(Id))
		{
			auto Fact = Facts(*Helper);
			Fact.obeys = canRequest(*Helper, Context.player, Context.epoch, Action::Move);
			Helpers.push_back(Fact);
		}
	return ei::revive::helper(Facts(Body), GuestState.bRevive, Helpers) >= 0;
}

void AEICoopSessionPlayerController::AddClickSelection(FEICoopGuestOrder& Order) const
{
	// Game.order_on issues a unit click to the whole selection and judges it against selected[0] (game.gd:1149-1158),
	// from a direct view's interact too (direct_control.gd:738): the authority's GuestClick orders this list and judges
	// against its first, as the host's OrderOn does with its Selected (CL-428). A direct view used to send none, so the
	// authority ordered, and looked for a reviver among, the leader alone.
	if (ei::coopguest::Order(Order.Kind) != ei::coopguest::Order::Click) return;
	for (uint64 Id : HUDSelection().selected()) Order.Selection.Add(int64(Id));
}

void AEICoopSessionPlayerController::SendGuestOrder(FEICoopGuestOrder& Order)
{
	if (EICoopMenuDriver::HoldWeaponOrder(Order)) return;
	// The camp acting for one of the player's companions names it (Camp.party_units(player)).
	if (const UEICampSubsystem* Camp = UEICampSubsystem::Get(this); Camp && Camp->IsOpen() && ei::coopguest::characterOrder(ei::coopguest::Order(Order.Kind)))
		Order.Character = Camp->CharacterForOrder();
    else if(ei::coopguest::fieldActorOrder(ei::coopguest::Order(Order.Kind))) {
        const int64 Acting=Order.Character ? Order.Character : GuestFieldActor();
        const auto* View=Acting?HUDView(Acting):nullptr;
        const auto Context=HUDContext();
        if(!View || !ei::unitview::canSelectOwned(*View,Context.player,Context.epoch))return;
        Order.Character=Acting;
        AddClickSelection(Order);
    }
	Order.Sequence = ++GuestSequence;
	ServerGuestOrder(Order);
}
AEILever* AEICoopSessionPlayerController::SeatPointerLever()
{
    float X = 0.0f, Y = 0.0f;
    return HUDPointer(X, Y) ? EIPickLever(*this, X, Y) : nullptr;
}
bool AEICoopSessionPlayerController::SeatClickOrder(uint64 Unit, AActor* Body, bool bAdd, bool bDouble, const FVector* Ground, AEILever* Lever)
{
	// The authority's ApplyClickOrder for this player (GuestClick): the unit, Shift (add), the double click, the pointer's
	// ground and the usable lever under it, so its move goal and lever are the host's own click's (CL-338/346).
	if (!EICoopSessionIdentity::MenuSession() || GetNetMode() != NM_Client || !Unit) return false;
	FEICoopGuestOrder Order;
	Order.Kind = uint8(ei::coopguest::Order::Click);
	Order.Entity = int64(Unit);
	Order.bFlag = bDouble;
	Order.Number = bAdd ? 1 : 0;
	Order.bPoint = Ground != nullptr;
	if (Ground) Order.Point = *Ground;
	Order.Lever = Lever ? Lever->Nid : 0;
	const auto* Camp = UEICampSubsystem::Get(this);
	Order.Shop = Camp ? Camp->ShopId : 0;
	SendGuestOrder(Order);
	return true;
}
bool AEICoopSessionPlayerController::SeatUseLever(AEILever& Lever, bool bRun)
{
	if (!EICoopGuest::IsGuest(this) || !GuestFieldInteractionAllowed()) return false;
	GuestUseLever(Lever, bRun, false);
	++GuestLeverOrders;
	return true;
}
void AEICoopSessionPlayerController::GuestUseLever(const AEILever& Lever, bool bRun, bool bFirstOnly)
{
	FEICoopGuestOrder Order;
	Order.Kind = uint8(ei::coopguest::Order::Lever);
	Order.Entity = Lever.Nid;
	Order.bFlag = bRun;
	// Game.order_on's use_lever names the selection, in a direct view too, as the host's OrderLeverUse (CL-358).
	if (!bFirstOnly)
		for (uint64 Id : HUDSelection().selected()) Order.Selection.Add(int64(Id));
	SendGuestOrder(Order);
}


bool AEICoopSessionPlayerController::GuestLeverTip(float X, float Y, TArray<FString>& Lines) const
{
	return FieldLeverTip(X, Y, Lines);
}

bool AEICoopSessionPlayerController::SeatLeverTipReady() const { return HasGameplayBaseline() && GuestInventoryReady(); }
bool AEICoopSessionPlayerController::SeatChoiceArmed() const { return !HUDSelection().pendingSpell().empty() || !GuestBelt.IsEmpty(); }
bool AEICoopSessionPlayerController::SeatPointerOnUnit() const { return HUDUnderCursor() != 0; }
bool AEICoopSessionPlayerController::SeatFieldSession() const
{
	// FieldControlReady's guest primitive (CL-426): this machine's own guest seat with the host's baseline in hand
	// (transport: a guest's field is the session's world only once the authority's world has reached it).
	return IsLocalController() && GetNetMode() == NM_Client && HasGameplayBaseline();
}
bool AEICoopSessionPlayerController::SeatHoverPersona(int64& ScriptId) const
{
	// The host's decided persona (PublishGuest: UEIBriefingSubsystem::VillagePersonaReady) for the unit under the
	// pointer, while its row shows it living and visible.
	const int64 Target = HUDUnderCursor();
	const auto* View = const_cast<AEICoopSessionPlayerController*>(this)->HUDView(Target);
	const int64* Found = GuestState.VillagePersonas.Find(Target);
	if (!View || !View->alive || !View->visible || !Found) return false;
	ScriptId = *Found;
	return true;
}

bool AEICoopSessionPlayerController::SeatLeverSkill(uint64 Unit, float& Out) const
{
	// The host's StealValue for each of this player's units (PublishGuest's LeverSkills).
	const float* Skill = GuestState.LeverSkills.Find(int64(Unit));
	if (Skill) Out = *Skill;
	return Skill != nullptr;
}

void AEICoopSessionPlayerController::SeatLeverQuestIds(TArray<int32>& Out) const
{
	for (const auto Id : GuestState.LeverQuestIds) Out.Add(int32(Id));
}

bool AEICoopSessionPlayerController::SeatScienceVictim(uint64 Unit, const AActor* Body) const
{
	// The host's record of it: living and not of the players (its party flag is the unit's bPlayerUnit).
	const auto* V = const_cast<AEICoopSessionPlayerController*>(this)->HUDView(int64(Unit));
	return V && V->alive && !V->party;
}
void AEICoopSessionPlayerController::SeatStealOn(uint64 Unit, AActor* Body, bool bDouble)
{
	// The order names its thief, the first selected unit (SendGuestOrder's field actor); the authority steals.
	if (!GuestFieldInteractionAllowed()) return;
	EICoopGuest::Send(this, ei::coopguest::Order::Steal, FString(), FString(), FString(), TArray<FString>(), TArray<FString>(), bDouble, int64(Unit));
	++GuestStealOrders;
}
void AEICoopSessionPlayerController::SeatScienceLever(AEILever& Lever, bool bDouble)
{
	if (!GuestFieldInteractionAllowed()) return;
	GuestUseLever(Lever, bDouble, true);
	++GuestLeverOrders;
}
void AEICoopSessionPlayerController::ApplyGuestScenery(const TArray<uint8>& Payload)
{
	if (GetNetMode() != NM_Client || !IsLocalController() || !EICoopSessionIdentity::MenuSession() || !HasGameplayBaseline() || !ReplicaMap) return;
	FEICoopGuestScenery S;
	if (!EICoopGuest::Unpack(S, Payload) || !ei::coopguest::acceptScenerySnapshot(S.Epoch, S.Baseline, PendingGameplay.Epoch, PendingGameplay.Baseline,
		S.LeverRevision, S.ObjectRevision, SceneryLeverRevision, SceneryObjectRevision, size_t(S.Levers.Num()), size_t(S.Objects.Num()), size_t(S.AddedMobs.Num())))
	{
		UE_LOG(LogTemp, Warning, TEXT("Session guest scenery refused: %d bytes"), Payload.Num());
		return;
	}
    if(FParse::Param(FCommandLine::Get(),TEXT("EICoopVisualTrace")))
        UE_LOG(LogTemp,Display,TEXT("Coop scenery receive levers=%lld objects=%lld bytes=%d"),
            S.LeverRevision,S.ObjectRevision,Payload.Num());
    // Complete refreshes can repeat either section. Do not rebuild unchanged
    // scenery, but validate all of it above before advancing either revision.
    if (S.LeverRevision == SceneryLeverRevision) {
        S.LeverRevision = -1; S.Levers.Reset(); S.AddedMobs.Reset(); S.AddedMobModes.Reset(); S.QuestMob.Reset();
    }
    if (S.ObjectRevision == SceneryObjectRevision) { S.ObjectRevision = -1; S.Objects.Reset(); }
    if (S.LeverRevision < 0 && S.ObjectRevision < 0) return;
	const bool bFresh = SceneryLeverRevision < 0 && S.LeverRevision >= 0;
	if (!EICoopGuest::ApplyScenery(*ReplicaMap, S, bFresh, bGuestQuestMobApplied)) {
		UE_LOG(LogTemp, Warning, TEXT("Session guest scenery: a scene change did not apply"));
        return; // An unchanged periodic refresh must retry the failed revision.
    }
	if (S.LeverRevision >= 0) SceneryLeverRevision = S.LeverRevision;
	if (S.ObjectRevision >= 0) SceneryObjectRevision = S.ObjectRevision;
	++GuestSceneries;
}
bool AEICoopSessionPlayerController::HUDAcceptsDead() const
{
	return EICoopSessionIdentity::MenuSession() && GetNetMode() == NM_Client;
}
int64 AEICoopSessionPlayerController::GuestOwnEntity() const
{
	// The held presentation of a same-world re-baseline (a loot, a spawn) keeps the hero: its
	// caster, belt and bars read through here and blanked for those frames (CL-24).
	return HasGameplayPresentation() ? CoopClient->Owned : 0;
}
void AEICoopSessionPlayerController::ServerGuestOrder_Implementation(const FEICoopGuestOrder& Order)
{
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->GuestOrder(this, Order);
}
void AEICoopSessionPlayerController::ServerGuestBring_Implementation(const TArray<uint8>& Payload)
{
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->GuestBring(this, Payload);
}
void AEICoopSessionPlayerController::ServerSessionClaimHero_Implementation(uint8 Claim, const FString& Key)
{
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->ClaimHero(this, Claim, Key);
}
void AEICoopSessionPlayerController::ClientSessionHeroOffers_Implementation(const TArray<FEICoopHeroOffer>& Offers, bool bRefused)
{
	// Kept by the frontend: the answer outlives this controller's world (the lobby's offers, the game's world).
	if (GetNetMode() != NM_Client || !IsLocalController()) return;
	if (auto* Frontend = UEICoopFrontend::Get(this)) Frontend->ReceiveHeroOffers(Offers, bRefused);
}
void AEICoopSessionPlayerController::ClientGuestVars_Implementation(const TArray<FString>& Keys, const TArray<float>& Values)
{
	if (GetNetMode() != NM_Client || Keys.Num() != Values.Num()) return;
	// NaN: the host's table no longer has it (LmpMode's erased topics, a taken quest's exit).
	if (auto* Script = UEIScriptSubsystem::Get(this))
		for (int32 I = 0; I < Keys.Num(); ++I)
		{
			if (FMath::IsNaN(Values[I])) Script->GuestVars.erase(TCHAR_TO_UTF8(*Keys[I]));
			else Script->SetGuestVar(TCHAR_TO_UTF8(*Keys[I]), Values[I]);
		}
}
void AEICoopSessionPlayerController::ClientGuestView_Implementation(int64 Epoch,int64 Serial,const TArray<uint8>& Payload)
{
	if (GetNetMode() != NM_Client || Epoch<=0 || Epoch!=PendingGameplay.Epoch || Serial<=0) return;
	if (GuestViewEpoch==Epoch && Serial<=GuestViewSerial)
	{
		if (Serial==GuestViewSerial) ServerGuestViewAck(Epoch,Serial);
		return;
	}
	FEICoopGuestView View;
	if (!EICoopGuest::Unpack(View, Payload))
	{
		UE_LOG(LogTemp, Warning, TEXT("Session guest view refused: %d bytes"), Payload.Num());
		return;
	}
	if (!View.bPanelDetailsSupported || !View.PanelDetails.IsValid()) View.PanelDetails = {};
	PendingView = MoveTemp(View);
	bPendingView = true;
	GuestViewEpoch=Epoch;GuestViewSerial=Serial;
	ApplyGuestView();
	// Accepted into the bounded latest-state slot, even if a newer local order
	// temporarily prevents its application. No queue of obsolete views is kept.
	ServerGuestViewAck(Epoch,Serial);
}
void AEICoopSessionPlayerController::ServerGuestViewAck_Implementation(int64 Epoch,int64 Serial)
{
	if (auto* Session=UEICoopSessionSubsystem::Get(this)) Session->GuestViewAcknowledged(this,Epoch,Serial);
}
void AEICoopSessionPlayerController::ApplyGuestView()
{
	if (!bPendingView) return;
	// An answer older than the player's last order would undo what it just did.
	if (PendingView.Acknowledged < GuestSequence) return;
	auto* GS = GetWorld()->GetGameState<AEIPlayGameState>();
	if (!GS) return;
	bPendingView = false;
	if (!GuestState.bHero) UE_LOG(LogTemp, Display, TEXT("Session guest view: %s, bag %d, money %d"), *PendingView.Hero.Prototype, PendingView.Bag.Num(), PendingView.Money);
	GuestState = PendingView;
	++GuestAppliedRevision;
	// The objectives screen reads the seat's script LastQuest through the one OpenForSeat path (AUD-6e3ed6f).
	if (auto* Script = UEIScriptSubsystem::Get(this)) Script->LastQuest = GuestState.LastQuest;
	GS->Money = GuestState.Money;
	GS->Bag = GuestState.Bag;
	if (!bGuestInventoryReady && HasGameplayBaseline())
	{
		bGuestInventoryReady = true;
		if (auto* Hud = Cast<AEIHUD>(GetHUD())) Hud->RebuildListing();
	}
	if (GuestState.Shop) GS->Shops.Add(GuestState.Shop, GuestState.ShopRecord);
	// SideQuests.offers reads these on a client, from Session's "state".
	if (auto* Campaign = UEICampaignSubsystem::Get(this))
	{
		Campaign->SideQuests = GuestState.SideQuests;
		Campaign->GuestZones = TSet<FString>(GuestState.Zones);
	}
	if (auto* Script = UEIScriptSubsystem::Get(this))
	{
		Script->GameHours = GuestState.GameHours;
		Script->WorldHour = GuestState.WorldHour;
	}
	if (auto* Day = UEIDaylightSubsystem::Get(this)) Day->SyncReplicaHour(GuestState.WorldHour);
	ApplyGuestPresentation();
	// Game "revived": the shared flow selects and follows the risen hero (CL-142).
	if (HasGameplayBaseline() && CoopClient->Owned > 0) FieldKeepRevivedFocus();
	if (auto* Camp = UEICampSubsystem::Get(this))
	{
		// The camp deal's settlement arrives after the state it changed (session.gd).
		Camp->SettleGuestDeal(GuestState.Acknowledged, GuestState.DealSequence, GuestState.bDealDone, GuestState.DealOp, GuestState.DealMade);
		// CL-509: no guest-only close when the party is dead; the camp stays open on every seat, as the host's and
		// Godot's (inventory_panel.gd refresh hands the camp a null hero), until the player closes it.
	}
}
void AEICoopSessionPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
	ResetProjectileVisuals();
	GuestRemoveMenus();
	// The notice's texture goes with this controller; the viewport outlives both.
	if (GuestNotice.IsValid())
	{
		if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr) Viewport->RemoveViewportWidgetContent(GuestNotice.ToSharedRef());
		GuestNotice.Reset();
	}
	Super::EndPlay(Reason);
}
void AEICoopSessionPlayerController::GuestCloseScreens()
{
	if (auto* Camp = UEICampSubsystem::Get(this)) Camp->Close();
	if (GuestMap) GuestMap->Close();
	GuestCloseMenu();
	// The menu's close leaves the leave box and the objectives screen (CL-379, as the host's); the sweep closes them.
	if (GuestLeaveBoxUp()) GuestBox->Answer(false);
	if (GuestObjectiveScreen.IsValid() && GuestObjectiveScreen->IsUp()) GuestObjectiveScreen->Close();
	GuestBelt.Reset();
	if (auto* Hud = Cast<AEIHUD>(GetHUD())) Hud->SetJournal(false);
	if (GuestNotice.IsValid())
	{
		GuestNotice->Close();
		if (auto* Viewport = GetWorld()->GetGameViewport()) Viewport->RemoveViewportWidgetContent(GuestNotice.ToSharedRef());
		GuestNotice.Reset();
	}
}
void AEICoopSessionPlayerController::ShowGuestGameOver(const FEICoopGuestEvent& Event)
{
	// GameHUD._show_coop_game_over: the host's own presenter (ONE-gameover). CL-172: the notice's Load is the host's
	// newest save, as the host's own notice opens its load board.
	TWeakObjectPtr<AEICoopSessionPlayerController> Self(this);
	EIDeathNotices::ShowCoopGameOver(*this, GuestNotice, GuestNoticeTexture, Event.A, Event.B, Event.bFlag, [Self]
	{
		if (auto* PC = Self.Get()) PC->ServerSessionCommand(ei::netmenu::GuestLoadLatest);
	});
}
void AEICoopSessionPlayerController::ApplyCorpsePools(const FEICoopGuestEvent& Event)
{
	if (!EICoopSessionIdentity::MenuSession() || !HasGameplayBaseline() || !ReplicaMap || Event.Entities.Num() < 2) return;
	const int32 Count = Event.Entities.Num() - 2;
	if (Count > int32(ei::marks::MaxPoolLedger) || Event.Numbers.Num() != 5 * Count || Event.Hours.Num() != 5 * Count) return;

	const FVector2D Size = ReplicaMap->SizeEI();
	TArray<ei::marks::PoolLedgerRow, TInlineAllocator<ei::marks::MaxPoolLedger>> Rows;
	Rows.Reserve(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		const auto* N = Event.Numbers.GetData() + 5 * I;
		const auto* F = Event.Hours.GetData() + 5 * I;
		const ei::marks::PoolRecord Recipe{F[0], F[1], F[2], N[0], N[1], F[3], N[2], N[3], F[4], N[4]};
		if (!ei::marks::validPoolSite(Recipe, Size.X, Size.Y)) return;
		Rows.Add({Event.Entities[I + 2], Recipe});
	}
	const int64 Revision = Event.Entities[1];
	if (!ei::marks::validPoolLedger(Event.Entity, Event.Entities[0], Revision, PendingGameplay.Epoch,
		PendingGameplay.Baseline, CorpsePoolRevision, Rows.GetData(), Rows.Num())) return;
	// An empty ledger clears existing replica pools without requiring a new actor.
	if (auto* Marks = EnsureGuestGroundMarks(!Rows.IsEmpty()))
	{
		if (!Marks->ApplyPoolLedger(Rows)) return;
	}
	else if (!Rows.IsEmpty()) return;
	CorpsePoolRevision = Revision;
}

void AEICoopSessionPlayerController::ApplyHitFeedback(const FEICoopGuestEvent& Event)
{
    if (!EICoopSessionIdentity::MenuSession() || !HasGameplayBaseline()) return;
    if (Event.Numbers.IsEmpty() || Event.Numbers.Num() % 4 != 0) return;
    const int32 Count = Event.Numbers.Num() / 4;
    if (Count > int32(ei::coopguest::HitFeedbackMaxBatch) || Event.Entities.Num() != 1 + 2 * Count
        || Event.Hours.Num() != 2 * Count || (!Event.Names.IsEmpty() && Event.Names.Num() != Count)) return;

    ei::coopguest::HitFeedback Rows[ei::coopguest::HitFeedbackMaxBatch];
    for (int32 I = 0; I < Count; ++I)
    {
        const int32 Flags = Event.Numbers[4 * I + 1];
        if (Flags < 0 || Flags > 31 || (Event.Names.IsValidIndex(I) && Event.Names[I].Len() > 128)) return;
        Rows[I] = {Event.Entities[2 * I + 1], Event.Entities[2 * I + 2], Event.Numbers[4 * I], uint8(Flags),
                   Event.Numbers[4 * I + 2], Event.Numbers[4 * I + 3], Event.Hours[2 * I], Event.Hours[2 * I + 1]};
    }
    if (!ei::coopguest::acceptHitFeedbackBatch(Event.Entity, Event.Entities[0], PendingGameplay.Epoch,
                                               PendingGameplay.Baseline, Rows, Count, LastHitFeedback)) return;
    for (int32 I = 0; I < Count; ++I)
    {
        const auto& Hit = Rows[I];
        const auto* View = ReadView(Hit.entity);
        const auto* Actor = View ? PresentationActor(Hit.entity) : nullptr;
        // CL-506: the sound for every body this seat holds, seen or not, as the host's; what it cannot see is left out
        // by the shared EIHitFeedback::Present (the body's presentation Visible).
        if (!Actor || Actor->IsActorBeingDestroyed()) continue;
        if (Hit.flags == ei::coopguest::HitMiss)
        {
            if (auto* Audio = UEIAudioSubsystem::Get(this)) Audio->PresentMiss(Actor->GetActorLocation());  // the host's Miss
        }
        else
        {
            PresentHitFeedback(Hit.entity, Hit.number, Hit.flags, Hit.bloodPart, Hit.bloodType, Hit.bloodLoss, Hit.age);
            if (Event.Names.IsValidIndex(I) && !Event.Names[I].IsEmpty())
                if (auto* Audio = UEIAudioSubsystem::Get(this)) Audio->PresentWeaponSound(Event.Names[I], Actor->GetActorLocation());
        }
    }
}
void AEICoopSessionPlayerController::ClientVisualSnapshot_Implementation(int64 Epoch,int64 Baseline,uint8 Stream,
    int64 Serial,int32 Total,int32 Offset,const TArray<uint8>& Chunk)
{
    if(GetNetMode()!=NM_Client || !HasGameplayBaseline() || Epoch!=PendingGameplay.Epoch || Baseline!=PendingGameplay.Baseline ||
       Stream>=5 || Serial<=0 || Total<=0 || Offset<0)return;
    std::vector<uint8_t> Complete;
    if(!CoopClient->VisualStreams[Stream].accept(uint64(Epoch),uint64(Baseline),uint64(Serial),size_t(Total),size_t(Offset),
        Chunk.GetData(),size_t(Chunk.Num()),Complete))return;
    TArray<uint8> Payload;Payload.Append(Complete.data(),int32(Complete.size()));
    if(Stream==4) {
        ApplyGuestScenery(Payload);
        return;
    }
    FEICoopGuestEvent Event;
    constexpr EEICoopGuestEvent Kinds[]={EEICoopGuestEvent::WeaponProjectiles,EEICoopGuestEvent::CorpsePools,
        EEICoopGuestEvent::Tornadoes,EEICoopGuestEvent::UnitEffects};
    if(!EICoopGuest::Unpack(Event,Payload) || Event.Kind!=Kinds[Stream] || Event.Entity!=Epoch)return;
    if(FParse::Param(FCommandLine::Get(),TEXT("EICoopVisualTrace")))
        UE_LOG(LogTemp,Display,TEXT("Coop visual receive stream=%d serial=%lld bytes=%d"),int32(Stream),Serial,Total);
    // Dispatch only complete state sets through the same validated consumer.
    ClientGuestEvent_Implementation(Event);
}

void AEICoopSessionPlayerController::ClientGuestEvent_Implementation(const FEICoopGuestEvent& Event)
{
	if (GetNetMode() != NM_Client || !IsLocalController()) return;
	auto* Talk = UEIBriefingSubsystem::Get(this);
	auto* Camp = UEICampSubsystem::Get(this);
	auto* Frontend = UEICoopFrontend::Get(this);
	const auto FieldMessage = [this](const FString& Text) {FieldSeatMessage(Text);};  // the host's lines too (CL-217)
	++GuestEvents;
	switch (Event.Kind)
	{
	case EEICoopGuestEvent::CorpsePools:
		ApplyCorpsePools(Event);
		break;
	case EEICoopGuestEvent::Tornadoes:
		ApplyGuestTornadoes(Event);
		break;
	case EEICoopGuestEvent::WeatherStrike:
		ApplyGuestStrike(Event);
		break;
	case EEICoopGuestEvent::Speech:
		ApplyGuestSpeech(Event);
		break;
	case EEICoopGuestEvent::SpellCue:
		ApplyGuestSpellCue(Event);
		break;
	case EEICoopGuestEvent::VisionFog:
		ApplyGuestVisionFog(Event);
		break;
	case EEICoopGuestEvent::UnitEffects:
		if (HasGameplayBaseline()) ApplyGuestEffects(Event);
		break;
	case EEICoopGuestEvent::RunningSpells:
		ApplyGuestRunningSpells(Event);
		break;
	case EEICoopGuestEvent::OrderPath:
		ApplyGuestOrderPath(Event);
		break;
	case EEICoopGuestEvent::ScriptSound:
		ApplyGuestScriptSound(Event);
		break;
	case EEICoopGuestEvent::Ack:
		ApplyGuestAck(Event);
		break;
	case EEICoopGuestEvent::Smile: ApplyGuestSmile(Event); break;
	case EEICoopGuestEvent::Saved: AEIHUD::NotifyLine(this, TEXT("string notify_saving"), TEXT("Game saved.")); break;  // the host's own line
	case EEICoopGuestEvent::MagicFx: ApplyGuestMagicFx(Event); break;
	case EEICoopGuestEvent::HitFeedback:
		ApplyHitFeedback(Event);
		break;
	case EEICoopGuestEvent::WeaponProjectiles:
		if (HasGameplayBaseline()) ApplyProjectileVisuals(Event);
		break;
	case EEICoopGuestEvent::Topics: if (Talk) Talk->GuestTopics(Event);break;
	case EEICoopGuestEvent::Staging: if (Talk) Talk->GuestStaging(Event);break;
	case EEICoopGuestEvent::Dialog: if (Talk) Talk->GuestDialog(Event);break;
	case EEICoopGuestEvent::DialogClose: if (Talk) Talk->GuestClose(Event);break;
	// The "shop" event on the player who picked the row (GameHUD on_event): the host's own screen step (CL-399).
	case EEICoopGuestEvent::Shop: if (Camp) Camp->PresentShop(Event.Number);break;
	case EEICoopGuestEvent::Travel:
	{
		// Session "travel": the map shows for everyone, the leader picks. GameHUD._show_travel.
		if (!GuestMap)
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			GuestMap = GetWorld()->SpawnActor<AEITravelMap>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
			if (GuestMap)
			{
				GuestMap->bReadOnly = true;
				TWeakObjectPtr<AEICoopSessionPlayerController> Self(this);
				// The camp, Esc and objectives buttons: the host's binding (CL-367; GameHUD connects map.camp and
				// map.menu on every seat); the guest supplies its objectives page and its Esc menu.
				GuestMap->BindSeat([Self](const FString& Zone)
				{
					if (auto* PC = Self.Get()) PC->GuestTravelObjectives(Zone);
				}, [Self]
				{
					if (auto* PC = Self.Get()) PC->GuestOpenMenu();
				});
			}
		}
		if (!GuestMap) break;
		GuestMap->Open(Event.A, EICoopGuest::UnpackTravelOptions(Event), Event.Names2);
		bShowMouseCursor = true;
		GuestState.bMapOpen = true;
		break;
	}
	case EEICoopGuestEvent::TravelClose:
		// CL-510: the map's own close takes its objectives page with it and leaves the camp, as the host's.
		if (GuestMap) GuestMap->Close();
		GuestState.bMapOpen = false;
		break;
	case EEICoopGuestEvent::Message: FieldMessage(EIText::Shown(Event.A));break;  // PAR-1f92ad9: in this seat's language
	case EEICoopGuestEvent::Swap: case EEICoopGuestEvent::States: EIPlayerSwap::ReadEvent(*this, Event);break;
	case EEICoopGuestEvent::Movie: case EEICoopGuestEvent::MovieRelease: case EEICoopGuestEvent::Music: case EEICoopGuestEvent::Tutorial:
	case EEICoopGuestEvent::EndOfGame: case EEICoopGuestEvent::Ending: case EEICoopGuestEvent::FormulaStop: EICoopBroadcast::ReadEvent(*this, Event);break;
	case EEICoopGuestEvent::LootCopy:
		FieldMessage(UEICoopSessionSubsystem::CopyText(this, Event));
		FieldSeatSmileCopy();  // SmileFaces.copy, as the host's seat (PAR-b83b28f)
		++GuestLootCopies;
		break;
	case EEICoopGuestEvent::Received:
	{
		// Session.take_loot's lines, in the guest's own language: the host's own rule (CL-218).
		FieldSeatPickedUp(Event.Names, Event.Numbers, Event.Number);
		break;
	}
	case EEICoopGuestEvent::GameOver: ShowGuestGameOver(Event);break;
	case EEICoopGuestEvent::Dismiss: if (GuestNotice.IsValid() && GuestNotice->IsUp()) GuestNotice->Close();break;  // CL-143: a revive ended it
	case EEICoopGuestEvent::LeaveBox: FieldAskLeave(Event.Number, EIText::Shown(Event.A));break;
	case EEICoopGuestEvent::QuestNote:
	{
		// GameHUD._quest_note on a client: the host's own rule, the host's facts (CL-253; the bird and sound,
		// AUD-aa0b5d3).
		if (Event.Numbers.Num() == 2) FieldSeatQuestNote(Event.A, Event.B, Event.Number, Event.Numbers[0], Event.Numbers[1] == 1);
		break;
	}
	default: break;
	}
}
AActor* AEICoopSessionPlayerController::SeatBirdHero() const
{
	// This player's own hero, once its field is in (AEIQuestBird::HeroTakesBird: a living one, CL-523).
	return HasGameplayBaseline() && CoopClient.IsValid() ? Replicas.FindRef(CoopClient->Owned).Get() : nullptr;
}

void AEICoopSessionPlayerController::ClientGuestProgressPart_Implementation(int32 Index, int32 Count, const TArray<uint8>& Part)
{
	// The parts in order (reliable); a new package starts at 0, anything else out of turn drops it.
	if (GetNetMode() != NM_Client) return;
	constexpr int32 MaxBytes = 64 * 1024 * 1024;
	if (Index == 0) {ProgressIn.Reset();ProgressInNext = 0;}
	if (Count <= 0 || Index != ProgressInNext || Index >= Count || Part.Num() > EICoopDb::PartBytes || ProgressIn.Num() + Part.Num() > MaxBytes)
	{
		ProgressIn.Reset();
		ProgressInNext = 0;
		return;
	}
	ProgressIn.Append(Part);
	ProgressInNext = Index + 1;
	if (ProgressInNext < Count) return;
	ProgressInNext = 0;
	const TArray<uint8> Whole = MoveTemp(ProgressIn);
	ProgressIn.Reset();
	ClientGuestProgress_Implementation(Whole);
}
void AEICoopSessionPlayerController::ClientGuestProgress_Implementation(const TArray<uint8>& Payload)
{
	if (GetNetMode() != NM_Client) return;
	FEICoopGuestProgress P;
	auto* Frontend = UEICoopFrontend::Get(this);
	if (!Frontend || !EICoopGuest::Unpack(P, Payload)) return;
	// The receipt once the merged save is on disk (CL-222: it is written off the game thread).
	Frontend->MergeProgress(this, P, [Self = TWeakObjectPtr<AEICoopSessionPlayerController>(this), Epoch = DurableInEpoch,
		Sequence = P.Sequence](bool bSaved) {if (auto* PC = Self.Get()) PC->ServerGuestProgressSaved(Epoch, Sequence, bSaved);});
}
