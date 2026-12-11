#pragma once
// A guest's own screens in a co-op session (ui/camp_view.gd, ui/dialog_panel.gd,
// ui/travel_map.gd on a Godot client). A guest's world holds no units, only
// presentation replicas. Screens read character/equipment values and purse;
// orders are validated by the host and acknowledged into that projection.
#include "CoreMinimal.h"
#include "EICoopGuestTypes.h"
#include "EIFormats_coopguest.h"

class AEICoopSessionPlayerController;
class AEIPlayGameState;
class AEIPlayGameMode;
class UWorld;
class AEIUnit;
class UEICoopSessionSubsystem;
class UEISaveGame;
class AEIMapActor;
struct FEITravelOption;

namespace EICoopGuest
{
struct FViewProducer {
    TSharedPtr<FEICoopGuestView> Last;
    uint64 Samples=0,Encodes=0,Unchanged=0;
    void Reset() {Last.Reset();}
    bool Encode(const FEICoopGuestView& View,bool Force,TArray<uint8>& Out);
};
// The part of a guest's view common to every player in one world, read once per frame and world. World is the
// gameplay context the view is of: players in different worlds (a guest at the held base, LMP parties in other
// zones) each get their own world's (before: the first one read that frame, for all of them). Anything per player
// is filled in after Capture.
struct FWorldViewProducer {
    TSharedPtr<FEICoopGuestView> Last;
    const void* World=nullptr;
    uint64 Epoch=0,Frame=0,Captures=0;
    const FEICoopGuestView& Capture(uint64 InEpoch,uint64 InFrame,bool Force,const void* InWorld,
        TFunctionRef<void(FEICoopGuestView&)> Read);
};
// Compressed view plus its consumer serial; no second compression layer.
TArray<uint8> FrameView(int64 Serial,const TArray<uint8>& Payload);
bool UnframeView(const TArray<uint8>& Frame,int64& Serial,TArray<uint8>& Payload);
// This process plays a guest's side of a Multiplayer screen session; else null.
AEICoopSessionPlayerController* Guest(const UObject* Context);
inline bool IsGuest(const UObject* Context) {return Guest(Context) != nullptr;}
// The local copy of the guest's hero (null away from a guest's world).
// Session.camp_available as the host last said it.
bool CampAvailable(const UObject* Context);
// Sends the order when this is a guest's world: true when it was sent.
bool Send(const UObject* Context, ei::coopguest::Order Kind, const FString& A = FString(), const FString& B = FString(), const FString& C = FString(),
	const TArray<FString>& List1 = TArray<FString>(), const TArray<FString>& List2 = TArray<FString>(), bool bFlag = false, int64 Entity = 0);
// Struct <-> bytes (tagged, compressed): records hold maps, which RPCs cannot carry.
bool PackBytes(const UScriptStruct* Type, const void* Value, TArray<uint8>& Out);
bool UnpackBytes(const UScriptStruct* Type, void* Value, const TArray<uint8>& In);
template <class T> TArray<uint8> Pack(const T& Value) {TArray<uint8> Out;PackBytes(T::StaticStruct(), &Value, Out);return Out;}
template <class T> bool Unpack(T& Value, const TArray<uint8>& In) {return UnpackBytes(T::StaticStruct(), &Value, In);}
// The scenery stream: what the host's map shows (sections with revision >= 0) and how a guest's map takes it.
FEICoopGuestScenery CaptureScenery(const AEIMapActor& Map, int64 Epoch, int64 Baseline, int64 LeverRevision, int64 ObjectRevision);
uint32 LeverSignature(const AEIMapActor& Map);   // states, permissions, locks, motion endpoints, files
uint32 ObjectSignature(const AEIMapActor& Map);  // QuerySceneChanges
bool ApplyScenery(AEIMapActor& Map, const FEICoopGuestScenery& S, bool bFresh, bool& bQuestMobApplied);
// CoopProgress._load_origin / main_hero: the guest's choice of hero.
// Read: the decoded save, when it is one (CL-222: the co-op merges start from it).
bool ReadBring(const UObject* Context, const FString& Slot, const FString& PlayerName, FEICoopGuestBring& Out,
	class UEISaveGame** Read = nullptr);
// CoopProgress.main_party: the roster, purse and bag the player's own hero belongs to; in LiA the
// archived FSusel party while a substitute (Shaina) plays, else the current one. Null without one.
struct FMainParty
{
	TArray<FEISavedUnit>* Roster = nullptr;
	int32* Money = nullptr;
	TMap<FString, int32>* Bag = nullptr;
};
FMainParty MainParty(UEISaveGame& Save);
// CoopProgress.merge: the host's progress into a copy of the brought save (variables, the main
// party's hero, purse and bag); the hero keeps its own name and place. False without a hero.
// With a context, a package replacing the checkpoint also takes the save's own quest items out first.
bool MergeInto(UEISaveGame& Save, const FEICoopGuestProgress& P, const UObject* Context = nullptr);
// Materialize a credited opening scene before loading its map. Refusal leaves Save intact.
bool RestoreOpeningZone(UEISaveGame& Save, bool* Applied = nullptr);
// coop_checkpoint.gd: signatures (SHA-1 of ei::coopguest::storyText) of a brought story and of a world's
// stored zones; a save's own bring (its main party, story and receipts); the receipt a complete package
// leaves in the merged save.
FString Signature(const ei::coopguest::Story& Story);
ei::coopguest::Story BringStory(const UObject* Context, const FEICoopGuestBring& Bring);
FString WorldSignature(const TMap<FString, TArray<uint8>>& Zones);
FString WorldSignature(const UEISaveGame& Save);
bool BringFromSave(const UObject* Context, UEISaveGame& Save, FEICoopGuestBring& Out);
void StampCheckpoint(const UObject* Context, UEISaveGame& Save, const FEICoopGuestProgress& P);
bool IsQuestItem(const UObject* Context, const FString& Id);
// CL-422: AEICampaignViewController::FieldEnemyOf for each of a player's units (Party: unit and entity) towards U:
// U's entity Id joins that unit's list in the view's PartyHostile. A guest's cursor reads its first selected unit's.
void AddPartyHostile(const TArray<TPair<const AEIUnit*, int64>>& Party, const AEIUnit* U, int64 Id, TMap<int64, FEICoopEntityList>& Out);
// PAR-23c899b: the host's NearestEnemy(Caster) candidates (AEIPlayerController::IsVisibleEnemy(U, caster)) for each
// living unit of a player: U's entity Id joins that caster's list in the view's QuickCastEnemies.
// PAR-d4bc273: the host's EnemyBarFighting for a guest's bars: U engages one of the player's living units (Party).
bool EnemyBarEngaged(const AEIUnit& U, const TArray<AEIUnit*>& Party, int64 Owner);
bool EnemyBarAimable(const AEIUnit& U, const TArray<AEIUnit*>& Party, int64 Owner);
// Session.leave_zone's "travel" options as a guest event and back (PAR-8b25809: the cross-island and return-trip
// fields went missing, so a guest's map drew neither): Names zones, Values the titles then the return allods,
// Numbers entrances, Hours, Slots 1 a revisit + 2 a cross-island route.
void PackTravelOptions(const TArray<FEITravelOption>& Options, FEICoopGuestEvent& Event);
TArray<FEITravelOption> UnpackTravelOptions(const FEICoopGuestEvent& Event);
void AddQuickCastEnemy(const TArray<TPair<const AEIUnit*, int64>>& Party, const AEIUnit* U, int64 Id, TMap<int64, FEICoopEntityList>& Out);
TOptional<FString> DesiredRole(const AEIPlayGameMode& Mode);
// A hidden, idle unit with a record's look, far under the map: a screen's figure, never a body.
}

// CoopProgress.with_purse: a guest who brought its hero trades, loots and is
// rewarded with its own gold and bag, which stand in for the campaign's while
// this lives. A class hero uses the campaign's. `bFound`: what comes into the
// purse is a find, copied to the others with coop_share_loot on.
class FEICoopPurseScope
{
public:
	FEICoopPurseScope(const UObject* Context, const AEIUnit* Who, bool bFound = false);
	FEICoopPurseScope(UEICoopSessionSubsystem* InSession, int64 Owner, bool bFound = false);
	~FEICoopPurseScope();
private:
	void Enter(int64 Owner, bool bFound);
	TWeakObjectPtr<UEICoopSessionSubsystem> Session;
	int64 Previous = -1, OwnerNow = 0, PreviousMessages = -1;
	int32 MoneyBefore = 0;
	std::map<std::string, int> ItemsBefore;  // the purse's counts, quest items left out (AUD-987927e)
	bool bSwapped = false, bFinds = false, bMessages = false;
};
