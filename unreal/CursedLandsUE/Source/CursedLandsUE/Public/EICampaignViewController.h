#pragma once

#include "GameFramework/PlayerController.h"
#include "EIFormats_direct.h"
#include "EIPauseClaim.h"
#include "EIFormats_enemybars.h"
#include "EIFormats_gamepad.h"
#include "EIFormats_field_input.h"
#include "EIFormats_cursor.h"
#include "EIFormats_unit_view.h"
#include "EIFormats_coop_hud.h"
#include "EIFieldLog.h"
#include "EICampaignViewController.generated.h"

enum class EIFieldTargetMode : uint8 { None, Follow, Science };
struct FEIDirectHint;
struct FEIDirectOrder;
struct FEICoopGuestEvent;
struct FEIControlGuideFrame;
namespace EIDirectAim { struct CameraView; struct SpellTarget; }
namespace EIUnitView { struct Presentation; struct CasterView; }
struct FEICoopPanelDetails;
enum class EEISeatView : uint8 { Member, Orders, Panel };
namespace ei::coop { enum class Action : uint8_t; struct Command; }
namespace ei::pad { struct Vec; }
namespace ei::revive { struct Unit; }
namespace ei::controls { struct Circle; struct Click; enum class Forced; enum class Command; }
namespace EIGamepadRing { struct FPageState; }
struct FEIEquipmentView;
struct FEISavedUnit;
class AEIUnit;
class SEIAimWheel;
class UEIGamepadSubsystem;
class AEILever;

// What a seat knows of its direct-control interact target and its pad's soft target (CL-36): the shared hint and
// verb are built from these, each seat reading its own units (host AEIUnit, guest replica record).
struct FEISeatHintTarget
{
	bool bUnit = false, bAlive = false, bRevivable = false, bExit = false;
	FString Name;
	const AEILever* Lever = nullptr;
};
struct FEISeatBeltChoice
{
	uint64 Holder = 0;
	FString Item;
	int32 Slot = INDEX_NONE;
};
struct FEISeatClick
{
	bool bUnit = false, bLever = false, bAlive = false, bRevivable = false, bHostile = false;
};
// CL-358: a unit as a seat sees it for the direct interact target: its seat key (a host unit's id, a guest's entity)
// and shown body, its feet, and what the authority lets this player do with it (talk in a village, loot, revive).
struct FEISeatInteractUnit
{
	uint64 Unit = 0;
	AActor* Body = nullptr;
	FVector Feet = FVector::ZeroVector;
	bool bAlive = false, bTalkable = false, bLootable = false, bRevivable = false;
};
// What Session.can_quick_save_load asks about a seat: its permissions (the host's: all), an LMP game, and a party split by
// a guest away at the base. The authority's answer for either seat is UEICoopSessionSubsystem::QuickFacts.
struct FEIQuickFacts
{
	int32 Permissions = 0;
	bool bLmp = false, bSplit = false;
};
// direct_control.gd _interaction_target's answer on either seat (CL-358): a unit (its seat key and shown body), a
// usable object, or a zone exit and its centre.
struct FEIDirectInteraction
{
	uint64 Unit = 0;
	TWeakObjectPtr<AActor> Body;
	TWeakObjectPtr<AEILever> Lever;
	int32 Exit = -1;
	FVector ExitAt = FVector::ZeroVector;
	bool IsEmpty() const { return !Unit && !Lever.IsValid() && Exit < 0; }
};
// A party face under a seat's pointer for FieldCursorKind (CL-365): that unit's life and the armed choice's test on it;
// and for FieldWikiContextAt (CL-421, PartyFaces.wiki_context): its prototype, the face's creature page.
struct FEISeatCursorFace
{
	FString Prototype;
	bool bAlive = false;
	std::function<bool()> Valid;
};
// pad_field.gd _candidates' facts about a unit as a seat shows it (CL-429): its seat key (a host unit's id, a guest's
// entity) and shown body, its position, and the authority's answers for the seat's leader: hostile to it
// (world.is_enemy: FieldEnemyOf, a guest's PartyHostileTo), someone to talk to in the village, this player's own, any
// player's party unit (a controller), selected, a body this player may loot or help up.
struct FEISeatPadUnit
{
	uint64 Unit = 0;
	AActor* Body = nullptr;
	FVector At = FVector::ZeroVector;
	bool bAlive = false, bEnemy = false, bTalkable = false, bMine = false, bPlayerUnit = false, bSelected = false;
	bool bLootable = false, bRevivable = false;
};
// CL-995: one unit as a seat reads it, with no decision: its seat key and shown body, feet and shown name, drawn on this
// seat's field, life, any player's party unit, selected here, the player its record names (a guest's own > 0; the host's
// Commander), and the authority's answers for this player: Briefings.can_talk_to and the village's readiness, the
// lootable trait and the body's owner. The shared Field* code decides from these (FieldUnitPlayer,
// FieldUnitMine, FieldUnitTalkable, FieldUnitLootable, FieldUnitRevivable): each seat had decided them itself.
struct FEISeatUnit
{
	uint64 Unit = 0;
	AActor* Body = nullptr;
	FVector Feet = FVector::ZeroVector;
	FString Name, Prototype;
	int32 Skin = -1;
	bool bShown = false, bAlive = false, bParty = false, bSelected = false;
	int64 Player = -1;
	bool bTalks = false, bTalkReady = false;
	int64 BodyOwner = -1;
	uint8 TargetTraits = 0, EnabledActions = 0;
	bool PartyHero() const { return ei::unitview::hasTrait(TargetTraits, ei::unitview::TargetTrait::PartyHero); }
	bool LootTrait() const { return ei::unitview::hasTrait(TargetTraits, ei::unitview::TargetTrait::Lootable); }
};
// A cheap pass for the direct prompt. Resolving names, dialogue and revive helpers for every living unit
// on every frame would be unnecessary work.
struct FEISeatUnitRef
{
	uint64 Key = 0;
	bool bAlive = false;
	AActor* Body = nullptr;
	bool bShown = false;
	// An immediate read only, just like Body. The guest supplies its current published row.
	const ei::unitview::Record* View = nullptr;
	bool bVisible = false, bParty = false;
	AActor* LiveBody() const { return bAlive && bShown ? Body : nullptr; }
};
using FEISeatUnitVisitor = TFunctionRef<void(const FEISeatUnitRef&)>;
// The player's roster as read from the party or the replicated rows. Keep the fallen here for
// camera placement, revival detection, and the pad's feedback. Only living faces can be selected.
// Local party keys are already ordered. A network view also has the published hero and
// companion order because replication can deliver their actors in a different order.
struct FEISeatRoster
{
	std::vector<uint64> Units;
	std::vector<uint64> Order;
};

// Borrowed for a single read. A live unit carries its effective skills and gear. A published
// character carries its training and gear, with the effective lever skill supplied separately.
struct FEISeatCharacter
{
	AEIUnit* Native = nullptr;
	const FEISavedUnit* Saved = nullptr;
	const float* PublishedLever = nullptr;
	bool bInventoryReady = false;
	int32 ScienceLevel() const;
	TOptional<float> LeverSkill() const;
};

struct FEISeatMember
{
	uint64 Unit;
	bool bAlive, bShown, bParty;
	float Health, MaxHealth;
	int32 Level;
	int32 Gait = -1;
	bool bAggressive = false;
	FVector Feet = FVector::ZeroVector;
	bool Selectable() const { return bAlive && bShown && bParty; }
};
// pad_field.gd ["context", "down"] (pad_field.gd:629-634) on every seat (FieldPadContextChoice, CL-354).
// A mixed selection has no lit dial sector. The gait wheel can still preselect its leader's mode.
struct FEISeatModes
{
	TArray<uint64> Actors;
	std::vector<int> Gaits;
	int32 WheelGait = -1;
	int32 Aggression = -1;
};

enum class EIPadContext : uint8 { CastSelf, Forced, Ring };
// game.gd cast_on SCIENCE (game.gd:1391-1404) on every seat (FieldScienceChoice, CL-343).
enum class EIScienceClick : uint8 { None, Steal, Lever };
// A pad soft-target candidate on either seat (FieldPadCandidates): a unit (its seat key and body) or a usable object,
// and its score (ei::pad::unitTargetScore / leverTargetScore, lower first).
struct FEIPadCandidate
{
	uint64 Unit = 0;
	TWeakObjectPtr<AActor> Body;
	TWeakObjectPtr<AEILever> Lever;
	double Score = 0.0;
	FVector At = FVector::ZeroVector;
	uint64 Epoch = 0;

	bool operator==(const FEIPadCandidate& Other) const
	{
		return Epoch == Other.Epoch && Unit == Other.Unit && Body == Other.Body && Lever == Other.Lever;
	}
};
// The pad's soft target as a seat shows it (FieldPadMarker, FieldPadExamine, CL-339): a unit (its seat key, shown body,
// feet, life and shown name) or a usable object.
struct FEISeatPadMark
{
	uint64 Unit = 0;
	AActor* Body = nullptr;
	FVector Feet = FVector::ZeroVector;
	bool bAlive = false;
	FString Name;
	AEILever* Lever = nullptr;
};

// pad_field.gd _ring_entries' unit as a seat shows it (FieldRingClick, CL-446): its shown name and life, and the
// authority's answers for this player: its own, hostile to the seat's leader (FieldEnemyOf; a guest's PartyHostileTo),
// someone to talk to in the village, a body it may loot or help up.
struct FEISeatRingUnit
{
	FString Name;
	bool bLever = false;
	bool bAlive = false, bOwn = false, bHostile = false, bTalkable = false, bLootable = false, bRevivable = false;
};

// WorldLabels.entries' unit as a seat shows it (FieldPadWorldLabels, CL-458): its feet, shown name and life, any
// player's party unit, and the authority's answers for this player: hostile to the seat's pad leader (FieldEnemyOf; a
// guest's PartyHostileTo), someone to talk to (Briefings.pending_for), a body it may loot or help up.
struct FEISeatLabelUnit
{
	FVector Feet = FVector::ZeroVector;
	FString Name;
	bool bAlive = false, bParty = false, bHostile = false, bTalkable = false, bLootable = false, bRevivable = false;
	int64 Owner = -1;  // the player who controls it (world_labels.gd u.controller), -1 none (CL-471)
};
// WorldLabels._eyes' eye: one of this player's living units, its place and its label sight (UnitFog.range_of).
struct FEISeatLabelEye
{
	FVector At = FVector::ZeroVector;
	int32 SightCm = 0;
};
// Game.forced_on's unit as a seat shows it (FieldForcedOn, CL-333): its key (0: none, the ground), the seat's body for
// it (the host's unit; a guest's none), living, and its feet.
struct FEIForcedTarget
{
	uint64 Unit = 0;
	AActor* Body = nullptr;
	bool bAlive = false;
	FVector Feet = FVector::ZeroVector;
};
// The order Game.forced_on decided: the forced move (to a unit's place or, tagged as an exit click, the ground), the
// attack on a living unit, the swarm move round the ground point.
enum class EIForcedOrder : uint8 { None, Move, MoveGround, Attack, Swarm };
struct FEIForcedOrder { EIForcedOrder Kind = EIForcedOrder::None; uint64 Unit = 0; FVector At = FVector::ZeroVector; bool bRun = false; int32 Aim = -1; };
// What a party face's click did (FieldFaceClick, CL-335): nothing (no unit, the click goes on), the armed choice took
// it, a double click followed the unit, a click.
enum class EIFaceClick : uint8 { None, Cast, Follow, Click };
// PadField.world_info's label (WorldLabels.entries): a world point, its text and colour, the cursor beside it (an
// ei::cursor::Kind, 0 none).
struct FEIPadWorldLabel { FVector At; FString Text; FLinearColor Colour; int32 Cursor = 0; };

// The local campaign viewport and action strip on either side of a session.
UCLASS(Abstract)
class CURSEDLANDSUE_API AEICampaignViewController : public APlayerController
{
	GENERATED_BODY()

public:
	AEICampaignViewController();
	// The seat's player for the minimap's own LMP bodies (AUD-33ac017): SeatLocalPlayer, 0 the host.
	int64 MinimapPlayer() const { return SeatLocalPlayer(); }
	bool StripFollowOn() const { return FieldTargetMode == EIFieldTargetMode::Follow; }
	bool StripScienceOn() const { return FieldTargetMode == EIFieldTargetMode::Science; }
	void GamepadStep(const UEIGamepadSubsystem& Pad, float Dt);
	void GamepadStopSteering();
	virtual void BeginPlay() override;
	// DirectControl: the visible subject, the local camera and the controls for this seat.
	int32 DirectViewMode() const { return DirectMode; }
	bool FirstPersonView() const { return DirectMode == 3; }
	bool HasDirectView() const { return FieldDirectView() && SeatDirectDriving(); }
	bool HasDirectPointer() const { return bDirectPointer; }
	AActor* DirectViewSubject() const { return HasDirectView() ? SeatDirectHeldBody() : nullptr; }
	void SeatPadView(int32 Mode) { PadViewRequest = Mode; bPadViewChosen = true; }
	void SeatDirectHold(uint64 Leader, AActor* Body, float Heading, float Tilt);
	int32 FieldSelectionCount() const { return SeatSelectedCount(); }
	uint64 SeatFirstSelected() const;
	FEIEquipmentView FieldEquipment(uint64 Unit, bool bWeaponCells = false) const;

	// One implementation for every co-op seat (EIFieldSeat.cpp): Game._key_action's field keys, the touch
	// target's cancel, Follow and Use/Steal arming and the pad's B. Both seats' bindings call FieldKeyAction
	// with a FieldKeyActions() entry; a seat only supplies the Seat* primitives below.
	static const TMap<FString, FString>& FieldKeyActions();
	static TArray<FKey> FieldKeysFor(const FString& Name);
	const class UInputMappingContext* MappingContext() const { return CampaignKeys; }
	static TArray<FKey> FieldFixedKeys(const FString& Action);  // keys keyboard.ini does not remap (J, G, B, PgUp, PgDn)
	bool FieldKeyAction(const FString& Action);  // a key: its own Ctrl / Alt, the keyboard's spell shortcut
	// The travel map's keys on every seat (travel_map.gd _unhandled_key_input, game_hud.gd map.help / _travel_quick):
	// H opens the map's guide page; quick save / load in single player only (a network game takes the key and does
	// nothing). False for any other action. PAR-9f7fc04.
	bool FieldTravelKey(const FString& Action, bool bNoCamp);
	int32 FieldTravelQuicks = 0, FieldTravelHelps = 0;
	// direct_control.gd handle_input before Game._key_action (AUD-2f68cbf): the view key, pressed now and able to
	// switch, takes a field key bound to the same key.
	bool FieldViewKeyTakes(const FString& Action) const;
	int32 FieldKeysTakenByView = 0;
	// Game.set_speed: 0 toggles pause, 1 normal, 2 accelerated. All inputs and both seats use this request.
	void FieldClock(int32 Sector);
	void FieldClockKey(int32 Sector);
	bool SeatClockAllowed(int32 Sector) const;
	bool SeatClockPermitted(int32 Sector) const;
	bool SeatFieldPaused() const { return SeatClockDial() == 0; }
	// pad_field.gd ["pause", "hold"] on every seat (CL-355): nothing while the clock stands, else fast from normal and
	// normal from fast, read from the seat's shown clock (a guest's is the host's).
	void FieldPadSpeedHold();
	int32 FieldClockSent = 0, FieldClockRefused = 0, FieldClockLastSector = -1;
	bool FieldAction(const FString& Action, bool bModifier, bool bKeyboard);  // Game._key_action(act, mod, keyboard)
	// G (side_quests) on every seat (CL-522): an open village-offers panel closes, a closed one opens in a village
	// (the seat's SeatVillage). Before, a guest asked its village flag before the toggle, so it could not close the
	// panel once the village flag was gone. Returns whether the panel is up.
	bool FieldToggleSideQuests();
	// Game.my_units() is not empty on this seat: a living unit it commands (CL-514: the unit panel's consider line;
	// the host had asked its whole party list, a guest its selection).
	bool FieldHasOwnUnits() const { return SeatOwnLiving() > 0; }
	bool PadFieldAction(const FString& Action, int32 Index, bool bModifier);  // PadField._confirm / _system entries
	// PadField._on_action's field buttons and the wheels' picks (menu, pointer, views, examine, chat, A, the ring),
	// either seat; A and the ring wait for the field (takes_input).
	// The same wheel and soft target drive every seat. Only the identity of a unit is local.
	struct FPadEntryInfo
	{
		FString Short, Tip, Item;
		bool bEnabled = true, bOn = false;
		double Angle = -1.0;
		std::string Icon;
		int32 SpellTexture = -1, Gait = -1;
		TSharedPtr<const struct FEIEquipmentView> Equipment;
	};
	mutable int32 PadWheelPreselect = -1;
	mutable FString PadRingTitle;
	int32 PadLastAim = 0;
	FVector PadRingGround = FVector::ZeroVector;
	void FieldPadOrder(const FEISeatPadMark& Target, bool bAdd);
	void GamepadAction(const FString& Action, int32 Index = INDEX_NONE);
	void GamepadEntries(const FString& Kind, int32 Page, TArray<FString>& Labels, TArray<FString>& Commands,
		TArray<int32>& Indices, TArray<FPadEntryInfo>* Info = nullptr) const;
	void PadRingEntries(TArray<FString>& Labels, TArray<FString>& Commands, TArray<int32>& Indices, TArray<FPadEntryInfo>* Info, FString& Title) const;
	FVector PadStickGround(const ei::pad::Vec& Stick) const;
	int32 IssuedLeverOrders() const { return FieldLeverOrders; }
	void FieldPadAction(const FString& Action, int32 Index, bool bModifier);
	// Tactical pointer mode is local to this seat. In direct view the pad uses the same pointer as Tab.
	bool GamepadPointer() const { return FieldDirectView() ? SeatDirectPointer() : bGamepadPointer; }
	bool bGamepadPointer = false;
	bool bPadTogglePointer = false;
	// CL-36: the direct interact hint ("E: Loot — Wolf", "Cast on self"), the pad's target verb and the pad's prompt
	// strip, one implementation for both seats (EIFieldSeat.cpp) over these primitives.
	FEIDirectHint FieldDirectHint() const;
	FString FieldPadVerb(int32* OutCursor = nullptr) const;
	// Off: the indices of the hints drawn greyed (pad_field.gd hints()' third field, PAR-0bb11eb).
	void FieldPadHints(const UEIGamepadSubsystem& Pad, TArray<TPair<FString, FString>>& Out, TSet<int32>* Off = nullptr) const;
	// The strip itself from the pad's pointer state and its buttons' names (FieldPadHints passes the subsystem's).
	void FieldPadStrip(bool bPointer, TFunctionRef<FString(const char*)> Button, TArray<TPair<FString, FString>>& Out, TSet<int32>* Off = nullptr) const;
	// PadField.cycle_target: the next soft target left or right on screen, held for 4 s, either seat.
	void FieldCyclePadTarget(int32 Step);
	// pad_field.gd examine() (D-pad down) on every seat (CL-339): no unit targeted ends the examination, the examined
	// one again turns the unit panel's page, another is examined, with the click. FieldExamineTarget: _ring_pick
	// "examine", the target examined (none ends it). FieldPadTargetChosen: _update_target's end (CL-332), a new target
	// away from the examined unit ends the examination; a kept one (by hand, or within 2 m of the best) leaves it.
	// FieldPadMarker: marker(), the target's feet, head (a living body's height, 0.6 m when dead, 1.4 m over an
	// object), shown name and cursor. The seat shows its target (SeatPadTargetShown) and its examination.
	void FieldPadExamine();
	bool FieldExaminingUnit() { return SeatExaminedUnit() != 0; }
	const ei::coophud::Selection& HUDSelection() const { return HUDChoice; }
	bool InspectHUD(int64 Entity);
	void ClearInspectHUD();
	virtual bool HUDPanelDetailsSupported() const { return false; }
	virtual const FEICoopPanelDetails* SeatPanelDetails(uint64 Unit, FEICoopPanelDetails& Local) { return nullptr; }
	// pad_field.gd _on_mode on every seat: leaving the pad ends its examination (unit_panel.examine = null), so the
	// pad's pinned unit does not outlast the switch to the mouse (AUD-d83bb06).
	void FieldPadModeLeft();
	void FieldExamineTarget();
	void FieldPadTargetChosen(bool bKept);
	// The ring freezes the current target while its menu is open. Unit keys can be reused after travel,
	// so both the weak actor and its current row must still match when the target is consumed.
	FEIPadCandidate PadTarget, PadRingTarget;
	double PadManualUntil = 0.0;
	void FieldUpdatePadTarget(const FVector& GroundDir);
	FEIPadCandidate FieldPadUnit(uint64 Key) const;
	bool FieldReadPadTarget(bool bRing, FEISeatUnit& Out, AEILever*& Lever) const;
	bool SeatPadHasTarget() const;
	void SeatClearPadTarget() { PadTarget = {}; PadManualUntil = 0.0; }
	bool FieldPadTargetAt(float X, float Y);
	FVector FieldPadAhead(const FVector& GroundDir) const;
	bool FieldPadMarker(FVector& Feet, FVector& Head, FString& Name, int32& Cursor) const;
	// The soft target is a unit (its mark stacks over the unit's HP bar), not a usable object.
	bool FieldPadMarksUnit() const;
	// pad_field.gd _forced, open_ring and _ring_entries on every seat (CL-444, CL-445, CL-446; the host's PadForced,
	// PadOpenRing and PadRingEntries and a guest's GuestPadForced, GuestPadOpenRing and GuestRingEntries were copies).
	// FieldPadForced: nothing without a selection; Ctrl's forced attack on a living soft target, Alt's forced move to
	// the target alive or dead, else either to the ground ahead; Game.held_aim goes with it. FieldPadOpenRing: in a
	// direct view without its pointer the unit at the screen's centre (never the leader) becomes the soft target, else
	// an empty one is chosen afresh; the ring takes the soft target and the ground ahead. FieldRingClick: the ring
	// target's click facts, its shown name and whether the leader is this player's hero (the steal's own gate), for
	// EIGamepadRing::Build. The last forced order's facts are kept for the probes.
	// The ground under this seat's pointer, as its movement clicks pick it (the console's cursor; AUD-637773f).
	bool FieldPointerGround(FVector& Out) const;
	void FieldPadForced(bool bAlt, const FVector& GroundDir);
	void FieldPadOpenRing(const FVector& GroundDir);
	bool FieldRingLeaderIsHero() const;
	void FieldRingClick(ei::controls::Click& Out, FString& Title, bool& bHeroLeads) const;
	// Game.forced_on (game.gd:486-508) on every seat (CL-333; the host's ForcedClick and a guest's GuestForced were
	// copies): Alt moves to the unit's place or the ground; a living unit is attacked at the held aim whatever its side;
	// else the swarm move round the ground point. The authority's command gates (the village) ask first. False: no
	// order (no target and no ground). The last decided order is kept for the probes.
	bool FieldForcedOn(ei::controls::Forced Mode, const FEIForcedTarget& On, const FVector* Ground, bool bRun, int32 Aim);
	FEIForcedOrder FieldForcedLast;
	int32 FieldFollowOrders = 0;
	int32 Submitted[uint8(ei::coop::Action::Count)] = {};
	int32 FieldPadMoves() const { return Submitted[uint8(ei::coop::Action::PadWalk)]; }
	uint64 FieldPadForcedUnit = 0;
	// Game.order_on (game.gd:1099-1180, CL-338). The seat reads the clicked unit, then ei::controls::orderOn
	// decides between selection, a village walk and a command for the authority. A pointer may also pick a
	// lever or the ground. A pad or direct interaction supplies its own target. Returns false if nothing ran.
	// The click's ordered actors, including a direct view. A village talk or walk takes the first living party member.
	TArray<uint64> FieldClickParty(bool bVillageLeader) const;
	bool FieldOrderOn(uint64 Unit, AActor* Body, bool bAdd, bool bDouble, bool bPointer, AEILever* TargetLever = nullptr);
	// Game._click and _cast_at (CL-494). Resolve a picked choice, a drag selection, a forced order or an
	// ordinary click in that order. A held forced order bypasses the picked choice. A keyboard aim is spent
	// only on a living unit. A and B bound the released gesture on the screen.
	void FieldWorldClick(const FVector2D& A, const FVector2D& B, bool bBox, bool bAdd);
	// Game._click on an own unit: on_off.wav; a double click follows it with the camera; Shift toggles it in the
	// selection, else it is the selection; a unit selected by the click says "selected".
	void FieldSelectClicked(uint64 Unit, AActor* Body, bool bAdd, bool bDouble);
	FVector FieldPadForcedGround = FVector::ZeroVector;
	int32 FieldPadForcedAim = -1, FieldPadForcedCount = 0;
	// pad_field.gd _page_entries, _system_entries and _gait_entries' facts (CL-457; the host's GamepadEntries and a
	// guest's GuestPadEntries each built them) and WorldLabels.entries (CL-458; PadWorldLabels' host and guest
	// branches) on every seat. FieldPadPageState: a wheel page's state for EIGamepadRing::BuildPage (the village, the
	// leader's hero record, the selection's aggression, the leader's spells, belt, weapons and gait, the picked spell
	// and belt item, the game page's entries). FieldPadWorldLabels: the labels within 30 m of this player's living
	// units (objects and exits also inside their sight under the unit fog), enemies of the pad's leader red.
	void FieldPadPageState(const FString& Kind, int32 Page, EIGamepadRing::FPageState& State) const;
	void FieldPadWorldLabels(TArray<FEIPadWorldLabel>& Out) const;
	// CL-995: the seats' one reading of a unit (each seat only reads it, SeatUnit): its player (world_labels.gd
	// u.controller: a guest's own, else the host's party 0, else none), this player's own, someone to talk to in the
	// village, a body to loot or help up; and what the pad, the labels, the crosshair, the ring, the hints, the click
	// and the cursor read of their units. Each seat had built these itself (two copies of nine).
	static int64 FieldUnitPlayer(const FEISeatUnit& U) { return U.Player > 0 ? U.Player : U.bParty ? 0 : -1; }
	bool FieldUnitMine(const FEISeatUnit& U) const { return FieldUnitPlayer(U) == SeatLocalPlayer(); }
	bool FieldOwnLivingUnit(uint64 Key, FEISeatUnit& Unit) const;
	bool FieldUnitTalkable(const FEISeatUnit& U) const { return U.bAlive && SeatVillage() && U.bTalks; }
	bool FieldUnitLootable(const FEISeatUnit& U) const { return !U.bAlive && U.LootTrait() && FieldMayLoot(U.BodyOwner); }
	uint64 FieldReviver(uint64 Body) const;
	bool FieldUnitRevivable(const FEISeatUnit& U) const { return !U.bAlive && U.bShown && FieldReviver(U.Unit) != 0; }
	bool FieldPadUnits(uint64 Leader, FVector& LeaderAt, TArray<FEISeatPadUnit>& Out) const;
	FString FieldUnitName(uint64 Unit) const
	{
		FEISeatUnit Shown;
		return Unit && SeatUnit(Unit, Shown) ? Shown.Name : FString();
	}
	void FieldLabelUnits(uint64 Leader, TArray<FEISeatLabelUnit>& Out) const;
	bool FieldInteractUnitAt(const FVector2D& At, uint64 Skip, FEISeatInteractUnit& Out) const;
	bool FieldRingUnit(FEISeatRingUnit& Out) const;
	FEISeatClick FieldPadClick() const;
	bool FieldPadTargetShown(FEISeatPadMark& Out, bool bRing = false) const;
	FEISeatHintTarget FieldDirectHintTarget() const;
	void FieldClickFacts(uint64 Unit, ei::controls::Click& C) const;
	void FieldCursorUnit(uint64 Unit, ei::cursor::FieldHover& F) const;
	int32 PadLastPerspective = 2;  // the perspective view the tactical view returns to
	int32 PadLogMode = 0;
	// bAdd (Shift held): the member toggles in or out of the selection, as game.exe ToggleMember (PAR-5ed02a7).
	void SelectMemberKey(int32 Index, bool bAdd = false);
	void SelectAllKey();    // F4 and the pad's up-hold: case 0x3a, not in a network game
	void SelectAllTouch();  // touch_actions.gd "Select all": also in a network game, silent
	void CancelTouchTarget();
	// Game._unhandled_input's first cancel: a right press or Esc takes back the armed aim or forced order
	// (touch_aim, touch_force) before pending_spell. True when there was one.
	bool CancelArmedAim();
	// Game.held_aim and an aim key's press (aim_press_once), either seat.
	int32 FieldHeldAim() const;
	void FieldAimKeyPressed(int32 I);
	// The aim keys' presses and their disarm by a right press or Esc; true when that press took an aim back.
	bool FieldAimKeysTick();
	// PadField's keyboard aim wheel (open_keyboard_aim, finish_keyboard_aim, close_wheel), either seat; true when
	// this frame's input belongs to the wheel.
	bool FieldAimWheelTick();
	void FieldFinishAimWheel();
	// pad_field.gd's wheel gate on every seat (CL-378; the guest's copy closed a shown wheel in a village and never
	// asked for the view): it may stay while there is a living leader and the field takes input (FieldTakesInput); it
	// may open when attacks are allowed too (session.command_allowed attack: a village keeps Alt for its forced move).
	bool FieldAimWheelMayShow() const;
	bool FieldAimWheelMayOpen() const;
	// pad_field.gd takes_input on every seat (CL-419; each seat had one field check for the wheel and another for the
	// pad): the seat's field open (SeatFieldOpen) and nothing local over it with the window focused (LocalUIAvailable).
	// The aim wheel's gate and the pad's tactical frame both ask it.
	bool FieldTakesInput() const;
	// direct_control.gd can_switch on every seat (CL-426): the session's world (SeatFieldSession), a leader
	// (FieldDirectLeader), the field taking input (FieldTakesInput) and the aim wheel shut. EIControlGuide::FieldReady.
	bool FieldControlReady() const;
	// GH-314: the exit stars' state on this seat, one rule for every seat: 0 open, 1 closed by the story, 2 open but
	// not for this seat (a campaign co-op guest follows the host's zone change). Before, a guest's stars asked its own
	// world's script (EILmp::ExitOpen), so they were white even where the host's story had closed the exit.
	int32 FieldExitShown(int32 Exit) const;
	// direct_control.gd's Reticle context and _update_feedback on every seat (CL-430; the host's UpdateDirectFeedback
	// and a guest's GuestControlGuide were two copies sharing only CombatFeedback, and the guest's usable added its
	// own leader checks): active, usable / can_switch (EIControlGuide::Available), the pointer, the keyboard, the
	// follow marker, the village and the held aim; the 180 ms hit ticks when the leader's contacts grow; the interact
	// prompt; and each 0.08 s the reticle's feedback ("Spell selected" / "Out of range" for an armed spell, nothing
	// in a village, under the paused clock or with the leader held, else DirectCombat.preview). One frame per engine
	// frame: the host's tick and HUD and a guest's HUD read it (EIControlGuide.cpp).
	const FEIControlGuideFrame& FieldControlGuide();
	TSharedPtr<FEIControlGuideFrame> FieldGuide;
	TWeakObjectPtr<AActor> FieldGuideBody;  // the leader's body whose contacts FieldGuideContacts counts
	uint32 FieldGuideContacts = 0;
	double FieldGuideDue = 0.0, FieldGuideHitUntil = 0.0;
	uint64 FieldGuideFrameAt = 0;
	// The wheel follows the seat's pointer (FieldPointerAt) and its part is read (-1: Default) on every seat (CL-417).
	void FieldHoverAimWheel();
	int32 FieldAimWheelPart() const;
	// A right press or Esc already spent this frame (by the wheel or an aim taken back): it does nothing else.
	bool FieldPressTaken() const { return FieldPressFrame == GFrameCounter; }
	uint64 FieldPressFrame = 0;
	bool bAimWheelClickHeld = false;  // the click that closed the wheel holds the button
	TArray<FKey> AimWheelKeys;  // the keys that opened the wheel: their release finishes it
	// pad_field.gd open_keyboard_aim / close_wheel on every seat (CL-383; the host's and a guest's copies had drifted):
	// the wheel at the pointer, or the screen's centre with the look on the mouse (bCentred). A held stick walk ends,
	// a buffered direct strike is dropped, mouse look lets the pointer go, and the pointer goes to the wheel's centre
	// unless it was placed (PlacedCursor), a warp that is no mouse use. Remove: the level is going.
	void FieldOpenAimWheel(bool bDirectView);
	bool FieldDirectAimKeys(TArray<FKey>& Keys) const;
	const TArray<FKey>& FieldAimPartKeys(int32 Part) const;
	mutable TArray<FKey> AimKeys[6];
	mutable uint64 AimKeyRevision = 0;
	mutable bool bAimClassic = false;
	static void FieldBuildDirectBindings(TMap<FString, TArray<FKey>>& Keys);
	void FieldCloseAimWheel();
	void FieldRemoveAimWheel();
	// PlayerTick's aim order on every seat (pad_field.gd _input takes the wheel's events before game.gd
	// _unhandled_input's aim keys): the wheel, not under the loading cover; then the aim keys unless the wheel took
	// the frame's input or the field is blocked. True when the frame's right press or Esc was spent.
	bool FieldAimTick(bool bCovered);
	TSharedPtr<SEIAimWheel> AimWheel;  // made on the first open
	bool bAimWheelOpen = false, bAimWheelDirect = false;
	// pad_field.gd wheel.visible on every seat (CL-436): the open aim wheel takes the field's keys, the spell keys' close,
	// the direct posture and interact keys, the right and middle presses, Esc and the camera wheel (pad_field.gd:860-880
	// _input while _keyboard_aim; direct_control.gd:165, 297). The click that closed it is not the wheel: it keeps only
	// its own click (FieldDirectStrike; the release's world click). A guest's copy had counted that click until its
	// button came up.
	bool FieldAimWheelUp() const { return bAimWheelOpen; }
	int32 AimWheelOpens = 0, AimWheelWarps = 0;
	TOptional<FVector2D> PlacedCursor;  // a pointer the pad's boxes, a driver or a smoke placed (PlaceCursor)
	// The seat's field pointer on every seat (CL-418; a guest's HUDPointer had read only its mouse): a placed pointer
	// first, then mouse look's centre (CL-425) unless the aim wheel is up, else the mouse. The host's CursorPosition and
	// a guest's HUDPointer are it.
	bool FieldPointerAt(float& X, float& Y) const;
	bool SelectionBox(FVector2D& A, FVector2D& B) const;
	virtual void FlushPressedKeys() override;
	// Either seat's pointer moved there and kept for FieldPointerAt; the warp is no mouse use (pad_ui.gd).
	void PlaceCursor(int32 X, int32 Y);
	// direct_control.gd's captured mouse look on every seat (CL-425): a direct view, its leader driven, no Tab pointer.
	bool FieldMouseLook() const;
	// game.pick_unit's skip at the seat's field pointer on every seat (CL-459): mouse look's pointer is the crosshair,
	// which never picks the leader (FieldDirectLeader; direct_control.gd:534, 673, 894); any other pointer picks every
	// unit, the leader too (game.gd:476, 1087, 1286, 1754). 0: none skipped.
	uint64 FieldPointerPickSkip() const;
	// game.pick_unit takes full viewport pixels. A direct crosshair and a pointer can skip different units.
	uint64 FieldUnitAtScreen(const FVector2D& At, uint64 Skip = 0) const;
	TOptional<FVector2D> FieldPointerPixel() const;
	uint64 FieldPointerUnit() const;
	AActor* FieldPointerBody() const;
	void FieldSelectionBodies(TSet<const AActor*>& Out) const;
	// direct_control.gd _capture on every seat (CL-433): Tab's pointer or the open aim wheel shows the cursor and stops
	// a driven direct view's mouse look; the click that closed the wheel does not (FieldDirectStrike's own rule).
	bool FieldDirectCursor() const;
	// pad_field.gd takes_input on every seat (CL-432): the session's world (SeatFieldSession) and the field taking
	// input (FieldTakesInput; SeatFieldOpen holds the loading cover). No leader; the aim wheel let through: the direct
	// view keeps it (DirectUsable) and FieldPadAction gives no press to the field under it.
	bool FieldPadReady() const;
	bool HasPendingTarget() const;
	void SetFollowMode(bool bOn);
	void SetScienceMode(bool bOn);
	bool ArmFieldTarget(EIFieldTargetMode Mode, bool bOn);
	// action_strip.gd _gui_input on every seat (CL-447): click.wav, the lit cell again cancels its choice, another
	// arms it through Game._key_action's selection check (ArmFieldTarget).
	void FieldStripClick(EIFieldTargetMode Mode);
	// action_strip.gd _process on every seat (CL-463; action_strip.gd:66-74): the strip's cells (0 none, 1 Follow, 2
	// Follow and Use/Steal) over the retained selection, including in a direct view.
	int32 FieldStripCells() const;
	// action_strip.gd _get_tooltip's level on every seat (CL-472): Skills.unit_level(_hero(), "science") of the first
	// selected unit while it lives (action_strip.gd:83-87, 119-123); -1 for none, so no tip.
	int32 FieldStripScienceLevel() const;
	void PadCancel();
	void PadAct();
	// pad_field.gd act()'s pending branch on every seat (CL-501): nothing picked, false; else the seat's cast at the
	// spell point or the soft target, and a made one ends the spell point (reticle = null). Before, a guest kept the
	// point after its cast.
	bool FieldPadCastPending();
	int32 FieldPadCasts = 0, FieldPadCastsMade = 0;
	// The pad's A on every seat (CL-493): pad_field.gd _on_action with direct_control.gd pad_action. The pointer shown
	// (cursor_mode: a direct view's own, else the field's): its left click. A direct view with a leader (usable()):
	// a targeted pick (Game.has_spell_target) is act()'s cast at the soft target, else interact(). Anything else: act().
	// FieldPadInteractRoute: the last route (1 click, 2 interact, 3 act), the regression's view of it.
	void FieldPadInteract();
	// pad_field.gd _process: the movement stick walks or steers only while the field takes the pad (takes_input) and
	// the seat has a leader, on every seat (CL-497): the pad's own drive (bSteer: driving, the field, no pointer),
	// FieldDirectLeader and FieldPadReady. Before, a guest steered outside the session's world and in a direct view
	// whatever its field.
	bool FieldPadSteers(bool bSteer) const { return bSteer && FieldDirectLeader() != 0 && FieldPadReady(); }
	int32 FieldPadInteractRoute = 0;
	void RingPick(const FString& Command, int32 Index);
	bool FieldModifierHeld() const;
	bool FieldShiftHeld() const;
	// Game._spell_shortcut: a spell key picks its slot; with spell_double_tap_self a second tap of a picked
	// friendly spell casts it on the caster (as its portrait), and taps while that cast runs do nothing.
	void FieldSpellShortcut(int32 Slot, bool bMod);
	// The HUD, keyboard and wheel read the same slots (CL-450). An armed
	// belt item lights its own cell, including when its spell is also learned.
	EIUnitView::CasterView FieldSpells(uint64 Caster) const;
	bool SeatCasterSpell(uint64 Caster, int32 Slot, FString& Spell) const;
	// A learned pick holds the spell code. Resolve its caster when aiming or sending.
	int32 SpellPicks = 0;
	virtual void SeatDisarmSpell() {}
	FString SeatArmedSpell() const { return SeatBeltPicked() ? FString() : SeatPendingSpell(); }
	bool SeatSpellSlot(uint64 Caster, int32 Slot, FString& Spell, bool& bUsable, std::vector<ei::unitview::SpellNeed>& Needs) const;
	bool SeatChoiceArmed() const { return SeatBeltPicked() ? SeatBeltChoice().Holder != 0 : !SeatPendingSpell().IsEmpty(); }
	// Game.issue's _self_cast_key: a seat's self-cast order (the burst its tap started).
	void NoteSelfCast(uint64 Caster, const FString& Spell);
	int32 SpellDoubleTaps = 0;
	// spell_slots.gd use on an unusable spell, either seat: nomagic.wav and "<spell>: Spell requirements are
	// not met. <what is missing>" in the message log.
	void FieldSpellRefused(const FString& Spell, const std::vector<ei::unitview::SpellNeed>& Needs);
	int32 SpellRefusals = 0, SpellCastsNow = 0;
	// BeltStrip.use, cells 0-3. One click arms or cancels an aimed item.
	// A double click or modified shortcut uses a potion on its owner or
	// orders a cast. The cast spends the charge on release (GH-369).
	void FieldBeltUse(int32 Slot, bool bNow, TOptional<double> ClickTime = {});
	// CL-357: the belt's holder and its item at a cell 0-3 for every seat (false: none usable), the one rule the keys
	// (FieldBeltUse) and the pad wheel (EIEquipmentView::ResolveQuick) read: EIEquipmentView::BeltCell.
	bool FieldBeltItem(int32 Slot, FString& Item, uint64& Holder);
	// GitHub #317: the belt cell whose wand or potion waits for its target (belt_strip.gd picked: the pending spell
	// is this holder's item in this cell), for every seat's HUD; the cell is drawn raised and lit (beltPlace).
	int32 FieldArmedBeltSlot();
	// SpellSlots.use for a spell cell 0-7, either seat: a cell's click (a double click casts at once), its key
	// (Ctrl/Alt casts at once) and the pad's spell entries.
	void FieldUseSpell(int32 Slot, bool bNow);
	bool FieldCastNow(uint64 Target, const FString& Spell);
	bool FieldCanAimPending(uint64 Target, const FVector* Ground = nullptr) const;
	bool FieldAimPending(uint64 Target, const FVector* Ground);
	bool FieldCastPortrait(uint64 Target, bool bPreviewOnly = false);
	bool FieldCastInPlace() const;
	void FieldSpellSubmitted(uint64 Caster, uint64 Target, const FString& Spell, FVector2D From, FVector2D At);
	void FieldHoldSelfCast(uint64 Caster);
	// PartyFaces._gui_input on every seat (party_faces.gd:203-226; CL-335: AEIHUD::ClickHud and ClickCoopHud each had
	// it): an armed spell, belt item or Follow takes the face as its target (cast_portrait; an unfit one stays armed,
	// the click consumed); a second click within 0.35 s follows the unit with the camera and, for one's own, watches it
	// in a direct view (focus_portrait); a click selects one's own unit only. Unit 0: an empty cell.
	// bAdd (Shift held): an own face toggles its unit in or out of the selection (PAR-5ed02a7).
	EIFaceClick FieldFaceClick(uint64 Unit, AActor* Body, bool bOwn, bool bAdd = false);
	// The spell column's press (spell_slots.gd): the cell's spell picked, a second press within 0.35 s casts it at once
	// (FieldUseSpell's now). True: that was the double press.
	bool FieldSpellCellClick(int32 Cell);
	uint64 FieldLastFace = 0;
	double FieldLastFaceTime = -1.0;
	int32 FieldLastSpellCell = -1;
	double FieldLastSpellTime = -1.0;
	// GameHUD.set_move_mode and toggle_aggression, either seat.
	void FieldSetGait(int32 Gait, bool bWalkIfActive = false);
	void FieldToggleAggression();
	// game.gd "revived" + _keep_selection, either seat (CL-142): this player's unit risen again is selected,
	// focused and followed when nothing is selected and it is the player's only living unit.
	void FieldRevived();
	// game.gd attach_world, either seat (CL-177): a new world selects the player's first own unit, and the camera
	// goes to it and follows it (the camera keeps cam_follow's centring rule). The host's load then applies the
	// save's camera record on top.
	void FieldAttachWorld();
	bool FieldSelectFirstOwn();
	int32 SeatOwnLiving() const;
	void FieldCameraFollowSelected();
	// A minimap jump cancels the portrait follow before moving the tactical camera.
	void FieldLookAt(const FVector& Location);
	// The faces and the control guide mark a continuous follow, never a one-time camera centre.
	AActor* CameraFollowed() const;
	// CameraRig.view_slot: keys, the pad and the options smoke all count successful stores and recalls here.
	bool FieldViewSlot(int32 Slot, bool bStore);
	static bool ViewSlotOn(class AEICameraPawn* Cam, int32 Slot, bool bStore);
	int32 ViewStores = 0, ViewRecalls = 0;
	bool FieldVillageStartView(const FString& Zone);
	// PAR-8b08698, either seat: the zone the seat stands in and, on an arrival (Entrance > 0, 1-based as map.txt), the
	// arrival view its camera takes: the entrance's #view heading and the battle view the seat kept (game.exe sends
	// the placement to every player). The host passes its ArrivalEntrance, a guest the baseline's.
	void FieldZoneView(const FString& Zone, int32 Entrance);
	// GameData.free_mouse_mode and GameHUD.TouchActions. Local play starts at BeginPlay.
	// A guest first needs a baseline and keeps a covering screen during a same-world refresh.
	static EMouseLockMode FieldMouseLock();
	void FieldInputMode();
	void FieldApplyMouse();
	void FieldActivateInput(bool bNewWorld);
	EMouseLockMode FieldInputLock = EMouseLockMode::DoNotLock;  // the lock FieldInputMode last set
	int32 FieldInputModes = 0, FieldMouseApplies = 0;
	// The seat's own interface (the HUD's dials, gear and faces, the touch bar) calls its primitives directly.
	friend class AEIHUD;
	friend class SEITouchActions;
	friend class UEIGamepadSubsystem;  // the pad's aim source reads the seat's camera
	// tutorial_panel.gd _usable on either seat: own living units, not a village, no aim wheel, nothing over the
	// field (blocks_camera: the journal, wiki, item info, offers, camp, a talk, a film) and none of the seat's own
	// covering screens (ONE-d00bcce).
	bool FieldTutorialUsable() const;
	// tutorial_panel.gd's PadInput.field.wheel_kind() != "" on either seat: the seat's aim wheel or the pad's game wheel
	// (actions, items, system, gait, context) is open (AUD-f35284f: the pad's wheel let a hint run behind it).
	bool FieldWheelShown() const;
	// VillageName._process on either seat (CL-363): a village, none of the seat's covering screens nor the shared blocks
	// (LocalUIAvailable: a talk, the journal, wiki, camp, offers, a film), the seat's shown pointer and the unit under it
	// with the authority's persona. Title: its "pers" line; X / Y: the pointer.
	bool FieldVillageName(FString& Title, float& X, float& Y) const;
	// game.gd "revived" for any own unit, either seat (ONE-revive): run each tick; an own unit that rose since the
	// last tick runs FieldRevived.
	void FieldKeepRevivedFocus();
	// GameHUD._show_leave_box on either seat (ONE-leave): not over the seat's Esc menu, its end-of-game notice or
	// another box; the answer goes to the seat (the host leaves, a guest tells the host).
	// Note: a line the authority adds under the question (a guest's companions staying, GitHub #314).
	void FieldAskLeave(int32 Exit, const FString& Note = FString());
	// pad_field.gd _rumble_poll / _light_poll's facts on either seat (ONE-d4aec7c): each own unit's alive flag and
	// the leader with its health.
	void SeatPadFeedback(TArray<TPair<uint64, bool>>& Party, uint64& Leader, float& Health, float& MaxHealth, int32& Level) const;
	// pad_field.gd cycle_party on either seat (ONE-cycle): the next own living unit after the leader, selected alone
	// with "Selected", the camera centred on it, the walk and the soft target dropped.
	void FieldCycleParty(int32 Step);
	void FieldVillageWalk(const FVector& Ground, bool bRun);
	// direct_control.gd leader() on either seat (ONE-direct): the first living own selected unit. The pad's leader too
	// (CL-431: the host's DirectLeader and a guest's GuestPadLeader resolve this key). pad_field.gd leader() is
	// selected[0] unless dead, and game.gd _keep_selection drops the dead and other players' units from the selection
	// every frame (game.gd:212, 222-226), so its first is this unit.
	FEISeatMember FieldLeaderState() const;
	FEISeatModes FieldSelectedModes() const;
	int32 SeatSelectionAggression() const { return FieldSelectedModes().Aggression; }
	int32 SeatLeaderGait() const { return FieldLeaderState().Gait; }
	uint64 FieldDirectLeader() const;
	// One local input record for the HUD, control guide and Auto view. Only the pad adapter decides
	// whether an enabled, connected device is driving. A read also catches a silent disconnect.
	const ei::enemybars::InputUse* FieldInputUse();
	ei::enemybars::InputUse* SeatInputUse() { return &DeviceInput; }
	virtual void UpdateForceFeedback(class IInputInterface* InputInterface, const int32 ControllerId) override;
	virtual bool InputKey(const FInputKeyEventArgs& Args) override;
	virtual bool InputTouch(FTouchId TouchId, ETouchType::Type Type, const FVector2D& Location, float Force, uint64 Timestamp) override;
	void RecordInputDeviceMouse(const FVector2D& Delta, bool bTouch = false);
	void FlushInputDeviceMouse();
	void RecordInputDevicePad();
	// direct_control.gd active()'s wants(control_mode, PadInput.active == "pad") on every seat (CL-448): the view
	// (1 tactical, 2 shoulder, 3 eyes) a control mode asks for with the seat's input in use (FieldInputUse).
	int32 FieldViewFor(int32 ControlMode);
	// pad_field.gd _candidates on every seat (CL-429): around FieldDirectLeader, the pending order's context (the
	// village, a spell or belt item picked and whether it is friendly, the strip's Use / Follow), each unit the seat
	// shows (SeatPadUnits) scored by ei::pad::unitTargetScore and each usable object by leverTargetScore. False: no
	// leader, no candidates. FieldPadPick: _update_target's choice (ei::pad::chooseTarget), the current one kept while
	// the player chose it by hand.
	bool FieldPadCandidates(const FVector& GroundDir, TArray<FEIPadCandidate>& Out) const;
	// The pad's X in the tactical field: friendly_spell() (a picked friendly spell or belt item, SeatPendingFriendly) casts
	// it on the leader (cast_self), else LT gives the forced move, else the ring (CL-354).
	EIPadContext FieldPadContextChoice(bool bMod) const;
	// Use/Steal on a unit (its seat key and body) or none: nothing without a selection; a living unit not of the party is
	// the theft's victim; else the lever (CL-343). FieldScienceOn acts on it: the first selected unit steals, or uses
	// the lever under the seat's pointer (bPointer) or the given one (the pad's target).
	bool FieldScienceVictim(uint64 Unit) const;
	EIScienceClick FieldScienceChoice(uint64 Unit) const;
	void FieldScienceOn(uint64 Unit, AActor* Body, bool bDouble, class AEILever* Lever, bool bPointer);
	// cast_self (pad_field.gd:338-343): game.cast_portrait(leader()), the picked choice at the seats' one leader.
	void FieldPadCastSelf();
	// PlayerNames.active (player_names.gd:53-56): a network game with the coop_player_names option, outside villages.
	bool FieldPlayerNamesShown() const;
	// NetStatus.colour(controller, players): that player's colour by their seat in the players list (CL-471).
	static FLinearColor FieldPlayerColour(const UObject* Context, int64 Owner);
	static int32 FieldPadPick(const TArray<FEIPadCandidate>& List, int32 Current, bool bManual);
	// direct_control.gd active() on either seat (CL-361): a direct view is chosen, with or without a usable leader
	// (the host's DirectSelected, a guest's GuestPadDirect).
	bool FieldDirectView() const;
	// A stored key can outlast selection. Slots and direct control require the current living leader.
	AActor* FieldLeaderBody(uint64 Leader) const;
	// direct_control.gd _process holds the visible leader even when input is covered (CL-437).
	AActor* FieldDirectBody() const { return FieldDirectBody(FieldDirectLeader()); }
	AActor* FieldDirectBody(uint64 Leader) const;
	// The field's pause over a direct view on every seat (CL-451, CL-452): the seat's paused clock (SeatFieldPaused: the
	// host's world, a guest's view of the host's clock) but the aim wheel's own pause (SeatAimWheelPause, CL-412).
	bool FieldDirectPaused() const;
	// CL-976: direct_control.gd step on every seat: the look and the legs from this frame's input. A leader that cannot
	// take steering (SeatDirectSteers) and a paused field (CL-554) turn the view and walk nowhere.
	ei::direct::ControlFrame FieldDirectStep(ei::direct::ControlInput Input, float& Heading, float& Tilt, bool& bWaitNeutral) const;
	// Its primitive: whether the authority lets this seat's leader walk by the stick (AEIUnit::DirectSteeringScale).
	bool SeatDirectSteers() const;
	// DirectControl.step and steer on both seats. Only the final delivery crosses the network.
	bool FieldDirectAims() const;
	void FieldDirectLegs(const ei::direct::ControlFrame& Frame, bool bSprint, float DeltaSeconds);
	// direct_control.gd _process's `not can` for a held view on every seat (CL-451): a chosen view with its leader's
	// body whose control usable(true) refuses (FieldPadReady) or the field's pause takes (FieldDirectPaused).
	// FieldCoverDirect: that view's control given up, the view kept: no capture, the buffered strike dropped, the walk
	// stopped, the stick waiting for neutral, the posture's hold ended (the seat's primitives).
	bool FieldDirectCovered(const AActor* Leader) const;
	void FieldCoverDirect();
	// direct_control.gd _process's view apply on every seat (CL-336). FieldDirectTake: the view takes that leader (the
	// one it held let go with its walk stopped; none held: the tactical pose kept for the way back), heading its facing,
	// the stick waiting for neutral; the pointer stays as it is. FieldDirectRelease: the held leader let go, the kept
	// pose back and, in the tactical view, centred on the hero the view held (center_on(_hero)).
	void FieldDirectTake(class AEICameraPawn* Cam, AActor* Body, uint64 Leader);
	void FieldDirectRelease(class AEICameraPawn* Cam);
	// _saved_pose: the tactical camera before the direct view, one on every seat (CL-336).
	struct FDirectSavedPose { FVector At = FVector::ZeroVector; float Yaw = 0.0f, Distance = 0.0f, Tilt = 0.0f; bool bSaved = false; };
	FDirectSavedPose DirectPose;
	// switch_view / cycle_view's can_switch on every seat (CL-452): FieldControlReady under the running clock
	// (FieldDirectPaused). Every view change of a seat (a key, the pad, Auto, the option) waits for it.
	bool FieldDirectSwitchReady() const;
	// The release of the click that closed the aim wheel on every seat (CL-454): true once for that click, which ends
	// it. FieldRelease consumes it before any click reaches the world.
	bool FieldTakeAimWheelClick();
	// switch_view and cycle_view on every seat (CL-464; direct_control.gd:302-340): the pad's chosen view (Chosen >= 1)
	// or the key's cycle from Current under can_switch (FieldDirectSwitchReady), saved as control_mode by
	// _set_view_mode; 0 when nothing is chosen. active()'s wants (Auto, the option's view: FieldViewFor) save nothing.
	int32 FieldChooseView(int32 Current, int32 Chosen, bool bKey);
	// game.gd _unhandled_input's left button on every seat (CL-465; game.gd:809-834): its press and its release are not
	// the field's while the direct view's control takes them (FieldDirectControlAllowed), the aim wheel is up or the
	// click that closed it is held, or the seat's screens cover the field (FieldScreenUp: hud.blocks_input).
	bool FieldClickRefused() const;
	// enemy_bars.gd active() and entries() on every seat (CL-449): direct := game.direct.active() (FieldDirectView,
	// with or without a leader), first person, and the leader's body (FieldDirectBody; null without one).
	bool FieldEnemyBarDirect(bool& bFirstPerson, const AActor*& Leader) const;
	// enemy_bars.gd aimed on every seat (CL-651): in a usable direct view without the pointer, while the leader fires
	// (the attack held, FieldDirectStrike's read), attacks or casts (SeatDirectCombatAction), the body the spell picker
	// takes at the screen's centre (EIDirectAim::PickSpellTarget: a unit on the host, a replica on a guest).
	AActor* FieldEnemyBarAimed() const;
	bool SeatDirectCombatAction(AActor*& Leader) const;
	// direct_control.gd usable() and attack()'s gate on either seat (CL-359): a direct view driving its leader, no
	// pointer, no aimed-strike wheel, the pad's field gate (FieldPadReady, CL-435: the session's world, no screen or
	// loading over it) and the clock running.
	// The host's DirectAiming.
	bool FieldDirectControlAllowed() const;
	// attack()'s first line (direct_control.gd:527): that gate, no script holding the leader, the stick back to
	// neutral. A strike asks it, and the pad's trigger at its press, so a refused press is gone (ONE-c87f596).
	bool FieldDirectStrikeAllowed() const;
	// attack(), _fire / _repeat and _process's direct_cancel on either seat (CL-359): a buffered strike is dropped
	// while control is refused (a script holding the leader too) or a spell or belt item waits for its target; the
	// strike or aimed cast is due on a press, or held each 0.2 s, once the stick came back to neutral (_neutral). A
	// picked spell or belt item takes a fresh press (arm_targeting): holding casts nothing. FieldDirectStrike reads
	// the seat's attack key and the mouse button (not the click that closed the wheel, nor a press spent this frame);
	// the seat strikes (ApplyDirectAttack) when it answers true.
	bool FieldDirectStrike(AActor& Leader, const TMap<FString, TArray<FKey>>& Keys);
	bool FieldDirectStrikeDue(AActor& Leader, bool bHeld, bool bPressed);
	// direct_control.gd _interaction_target and interact() on either seat (CL-358): the crosshair unit when this
	// player may use it (a body to revive or loot, someone to talk to), the object under the crosshair or ahead, loot
	// nearby or an exit (EIDirectAim::InteractionTarget). interact(), under attack()'s gate with the stick at neutral,
	// drops the picked spell, stops the walk and gives the ordinary order: order_on for a unit, use_lever for the
	// selection outside a village, a move to the exit that the authority arms or approaches. FieldDirectInteractKey:
	// handle_input's key (and a guest's pad), a picked friendly spell cast on the leader instead (cast_self).
	FEIDirectInteraction FieldDirectInteractionTarget(bool bNearby) const;
	// _interaction_target's crosshair unit on every seat (CL-460): game.pick_unit at the screen's centre with the leader
	// skipped (direct_control.gd:669-673), whatever the pointer; the seat shows the unit there (SeatInteractUnitAt).
	// FieldCrosshairAt / FieldCrosshairSkip: the point and the skip it last asked.
	bool FieldCrosshairUnit(FEISeatInteractUnit& Out) const;
	mutable FVector2D FieldCrosshairAt = FVector2D(-1.0, -1.0);
	mutable uint64 FieldCrosshairSkip = 0;
	void FieldDirectInteract();
	void FieldDirectInteractKey();
	// direct_control.gd "direct_pointer" on every seat (CL-499): pointer = not pointer. The buffered strike, the field
	// gesture and the posture key's hold end, and the stick waits for neutral (SeatDirectHoldNeutral).
	void FieldDirectPointerTick();
	void FieldDirectTogglePointer();
	int32 FieldDirectPointerToggles = 0;
	// A view change's side effects on every seat (CL-498), from one view mode to another (1 tactical): the buffered
	// strike ends, the pointer hides and the field gesture is cancelled; to or from tactical the stick waits for
	// neutral (direct_control.gd _process's active() change). Nothing for the same view.
	void FieldDirectViewChange(int32 From, int32 To);
	// direct_control.gd focus_portrait and view_target on every seat (CL-500): in a direct view that holds its leader a
	// double-clicked own face stops the walk, shows the pointer and is watched; the camera views the watched body while
	// the pointer is up and it lives, else the leader (a dead one is skipped, not forgotten). Pointer away: no watch.
	void FieldDirectFocusPortrait(AActor* Body);
	AActor* FieldDirectViewTarget(AActor* Leader);
	TWeakObjectPtr<AActor> FieldDirectWatch;
	int32 FieldDirectViewChanges = 0;
	// The same handle_input in a direct view: a Tab bound to direct_pointer shows the pointer, not the quests (CL-499).
	bool FieldTabIsPointer() const;
	int32 FieldDirectCancels = 0, FieldDirectInteracts = 0;
	// Game.world_tooltip's actors on either seat (CL-361): the lever skills of the units the lever tip asks about.
	void FieldLeverActors(TArray<float>& Skills) const;
	// pad_field.gd _direct_move's start on either seat (ONE-padwalk): a modern camera the player let go centres on
	// the walker once, with cam_follow on; a walk never pulls the camera back otherwise.
	void FieldPadWalkStart(const FVector& LeaderAt);
	// direct_control.gd steer() and pad_field.gd's walk start on every seat (CL-502): the other selected living units
	// get one follow order to the steered leader; a pad walk's start also takes FieldPadWalkStart's camera rule.
	void FieldSteerStart(uint64 Leader, const FVector* PadAt = nullptr);
	// pad_field.gd _process's tactical frame on either seat (CL-381): while the pad steers the field (no pointer, no
	// direct view, the field taking input), the soft target re-chosen each 0.12 s along the movement stick (not while
	// a spell point is held; with no living leader _candidates is empty and the target goes) and the right stick
	// turning and zooming the camera, a living leader or not (game.rig.pad_turn / pad_zoom). The pad's tick calls it
	// for the seat that owns the view; FieldTakesInput reads its camera and screens before FieldUpdatePadTarget.
	void FieldPadTacticalStep(UEIGamepadSubsystem& Pad, bool bSteer, float Dt);
	int32 FieldPadTargetRefreshes = 0;
	bool bFieldPadTurned = false;  // the pad set the camera's turn: released once when it stops steering
	// The seat's own units for those: its living ones in the faces' order, its living selected ones in order; one
	// selected alone saying "Selected"; a unit's feet; the pad's soft target dropped.
	void SeatOwnLivingUnits(TArray<uint64>& Out) const;
	void SeatOwnSelectedLiving(TArray<uint64>& Out) const;
	// The same roster drives the portrait strip, number keys, touch, pad and selection frame.
	bool SeatSelectMember(int32 Index, bool bAdd = false);
	bool SeatSelectAll(uint64& First, AActor*& FirstBody);
	bool SeatUnitFeet(uint64 Unit, FVector& Out) const;
	// Quick save / load allowed now on this seat: the pad ring's entries and the keys alike (ONE-ring).
	virtual FEIQuickFacts SeatQuickFacts() const { return {}; }
	// Used after permission is checked, including the authority's Load offer on defeat.
	void FieldSubmitQuick(bool bSave, bool bLatest);
	// CL-994: one quick save and load rule (ei::coopguest::quickRefusal) for the keys, the pad's ring, the Esc menu, the
	// game's own saves and a guest's request: the English line of the reason it is refused, null when it may go ahead.
	static const TCHAR* FieldQuickRefusal(bool bSave, const FEIQuickFacts& Facts);
	bool FieldQuickAllowed(bool bSave) const { return !FieldQuickRefusal(bSave, SeatQuickFacts()); }
	// Saves or loads, or tells this player why not. bLatest: the newest save, not the quick slot.
	void FieldQuick(bool bSave, bool bLatest = false);
	int32 FieldQuicksRefused = 0;
	FString LastQuickRefusal;  // the English line of the last refusal (reports)
	// GameHUD._on_esc_board on either seat (ONE-esc): resume; the players list (the game's manager); the quick save /
	// load shortcuts; the save / load boards for the manager, the quick ones the host allows for another player
	// (Load: the host's newest save, CL-172); options; the quit question. Each seat supplies its screens.
	void FieldEscAction(const FString& Action);
	void FieldOpenOverlay(bool bPlayers);
	// Session._on_event "msg" / "loot_copy": message.emit -> GameHUD.log_msg on the host and every guest (CL-217).
	void FieldSeatMessage(const FString& Text, const FLinearColor& Color = EIFieldLogColor(), const FEIFieldSource& Source = {});
	static FString FieldPickupText(const UObject* Context, const FEIFieldSource& Source);
	// GameHUD._quest_note on every seat, host or guest alike (CL-253): a whole quest done, the messenger bird to this
	// seat's own living hero; with a label, the journal's pulse, the note's sound (the highest of a frame) and the
	// "<got / done / failed> <title>" line in the quest's colour. The authority decides the label, quest, objective
	// and sound; each seat presents them here.
	void FieldSeatQuestNote(const FString& Label, const FString& Quest, int32 Objective, int32 SoundPriority, bool bBird);
	// GameHUD._send_bird: this seat's own living hero, or none.
	AActor* SeatBirdHero() const;
	uint64 FieldLivingHero() const;
	// Session.take_loot -> GameHUD._got_items on the finder's seat, host or guest alike (CL-218): the zone's trophies
	// and one "You picked up:" line per item id with its count, then the money.
	void FieldSeatPickedUp(const TArray<FString>& Ids, const TArray<int32>& Counts, int32 Money);
	// SmileFaces.show / copy (remake option smile_faces, PAR-b83b28f): the authority decides who smiles and tells every
	// seat; each seat shows it on its own faces with its own option. One body; the party of player Party (-1: every
	// player's); a loot copy's taker, this seat's own hero. SeatSmiles counts the smiles this seat showed.
	void FieldSeatSmile(const AActor* Body);
	void FieldSeatSmileParty(int64 Party);
	void FieldSeatLootCopy(const FEICoopGuestEvent& Event);
	int32 SeatSmiles = 0;
	// The body this seat shows for one of its own units (SeatOwnLivingUnits' keys): the host's unit, a guest's replica.
	AActor* SeatOwnBody(uint64 Unit) const;
	virtual bool SeatCanManageGame() const { return false; }  // Session.can_manage_game
	// GameHUD._on_esc_board "options" on every seat (CL-427): the Options screen on the seat's Esc menu slots
	// (SeatScreens), the menu opened first where it is not up, its closing closing the menu.
	void FieldOpenOptions();
	// GameHUD._open_menu / _close_menu on every seat (CL-379): the signpost built once (menus.reg's boards, its
	// BuildVersion footer, the saveload box, the boards the game refuses), opened over a modal frozen frame with the
	// pointer shown (never during the shader warm-up), closed with its options and its box answered no. FieldEscMenuUp
	// is IsEscMenuOpen: the frame held for it counts.
	bool FieldEnsureEscMenu();
	void FieldOpenEscMenu();
	// game.gd _unhandled_input's cancel on every seat (game.gd:809-861; CL-334): a right press in a direct view's mouse
	// look is the view's (direct.handle_input, false); the aim wheel's press does no more; the loading cover takes it;
	// the armed aim or touch force is cancelled (cancel_touch_target), else a picked choice (pending_spell: a spell, a
	// belt item, Follow, Use/Steal) when no screen covers the field; then Esc alone skips a conversation's walk to its
	// marks (GitHub #134), closes the journal, or opens the Esc menu unless a screen holds it.
	// False: the press is left to the seat (a right press turns the camera).
	bool FieldCancelPress(bool bEsc);
	// FieldFaceClick's primitives (CL-335): an armed choice for a portrait (a spell, a belt item, Follow), cast_portrait
	// on that unit, the camera following it (false: not shown here), focus_portrait, the click's selection.
	bool FieldFollowFace(uint64 Unit, AActor* Body);
	void FieldCloseEscMenu(bool bRestorePause = true);
	bool FieldEscMenuUp() const;
	TSharedPtr<class SEIEscMenu> FieldEscMenu();
	TSharedPtr<class SEIMessageBox> FieldEscQuestion();
	TSharedPtr<class SEIOptions> FieldOptions();
	void FieldCoverEsc(bool bCovered);
	void FieldQuitConfirmed();
	// Menus with a frozen frame over the field. The HUD and co-op nameplates share this list.
	bool SeatMenusOver() const;
	// GameHUD.blocks_input's screens on every seat (game_hud.gd:1227; CL-329: the host's FieldScreenUp and a guest's
	// GuestFieldScreenUp / SeatKeysBlocked kept their own lists): the loading cover, a conversation, a film, the Esc
	// menu, the leave box, the zone objectives, the death notice, the seat's map and the ending. FieldInputBlocked:
	// those or the aim wheel.
	bool FieldScreenUp() const;
	bool SeatFieldOpen() const;
	bool FieldViewBlocked(bool bJournalBlocks = true) const;
	bool FieldInputBlocked() const;
	// camera_rig.gd _input_blocked on every seat (CL-496): those, the window's and a text field's focus and the
	// local overlays (LocalUIAvailable: journal, guide, wiki, item info, camp, offers, a talk, a film) and the seat's
	// modal game-over box (hud._panel_open). The tactical camera's pan, turn and wheel stop under it.
	bool FieldCameraBlocked() const;
	static const TArray<FString>& FieldCameraActions();
	void ApplyKeyBindings();
	int32 KeyBindingsApplied = 0;
	void FieldCameraWheel(float Notches);
	bool FieldTacticalInput(AEICameraPawn& Camera);
	void FieldStopTacticalInput(AEICameraPawn* Camera);
	bool FieldRunFrame(float DeltaSeconds, TFunctionRef<bool()> PrepareView, TFunction<void()> BeforeAim = {});
	bool FieldSuspendInput(bool bFieldReady);
	void FieldAimAndCancel(bool bCovered);
	virtual bool SeatGameOverUp() const { return false; }
	// FieldScreenUp's primitives (CL-329): this seat's own screens.
	bool IsLeaveBoxUp() const;
	void AnswerLeaveBox(bool bYes);
	bool SeatObjectivesUp() const;
	bool SeatNoticeUp() const;
	bool SeatMapUp() const;
	// The reliable offer may arrive either side of the general view. A visible map or the authority's
	// travel hold covers field input. Controls on the actual map still use SeatMapUp.
	bool FieldZoneHolding() const;
	bool SeatCampaignCovered() const;
	bool SeatWorldReady() const { return SeatWorldLoaded() && !FieldZoneHolding(); }
	// Inventory is also usable in the field once the seat has its bag. Management needs camp.
	bool FieldCampAvailable() const;
	bool FieldInventoryReady() const { return SeatBagReady() || FieldCampAvailable(); }
	void FieldToggleCamp();
	virtual bool SeatEndingUp() const { return false; }
	// Its primitives: where the seat's menu lives; what its game allows (the Save and Load boards); a board's press,
	// into FieldEscAction; the authority's world clock under the menu (single player pauses; a network game never
	// stops the shared world); the seat's own screens beside it, built with it and kept over it once the frame comes.
	virtual bool SeatScreens(struct FEISeatScreens& Out) { return false; }
	struct FEISeatScreens FieldScreens() const;
	class AEITravelMap* FieldTravelMap() const;
	TSharedPtr<class SEIZoneObjectives> FieldObjectives() const;
	TSharedPtr<class SEIDeathNotice> FieldDeathNotice() const;
	void FieldTravelObjectives(const FString& Zone);
	void SeatOpenQuests();
	// Whether this game keeps saves at all now, whoever may ask for them (Issue 142).
	bool FieldEscCampaignAllows(bool bSave) const;
	// The seat's direct key (its DirectBinding keys) pressed this frame: the host's own keys, a guest's GuestDirect.
	bool SeatDirectKeyPressed(const TCHAR* Action) const;
	// UpdateSpellPoint's source (ONE-aim): an armed spell or belt item's caster, its id and the pad's soft target.
	bool SeatPadAimSource(AActor*& Caster, FString& Spell, TOptional<FVector>& Target) const;
	int32 WorldAttaches = 0;
	int32 RevivedFocus = 0;
	FEISeatBeltChoice LastBeltPress;
	uint64 LastBeltEpoch = 0;
	double LastBeltClickTime = 0.0;
	int32 BeltPicks = 0, BeltUses = 0, BeltRefusals = 0;
	FString LastSpellRefusal;  // the last refusal line, for the probes
	// PadField._ahead: 5 m from the leader's feet along the stick (or the camera's yaw), pulled back to the
	// first walkable point.
	FVector PadAheadFrom(const FVector& Feet, const FVector& GroundDir, float CameraYaw) const;
	// Game.touch_aim: the aim key armed with aim_press_once, the aimed-strike wheel's and the pad ring's
	// part (-1 none); Game.touch_force: TouchActions Force move (1) / attack (2).
	int32 ArmedAim = -1;
	int32 WheelAim = -1;
	int32 PadAim = -1;
	int32 TouchForce = 0;
	int32 FieldKeysRun = 0;
	// Game.pick_lever: the skill aim and glow take the raw pick. A plain click needs a usable door key.
	bool FieldDirectUseBlocked(const class AEILever& Lever) const;
	class AEILever* FieldPointerLever(bool bPlain = false) const;
	class AEILever* FieldPointerObject() const { return SeatVillage() ? nullptr : FieldPointerLever(); }
	virtual void UpdateHiddenComponents(const FVector& ViewLocation, TSet<FPrimitiveComponentId>& Hidden) override;

protected:
	void SetFieldTargetMode(EIFieldTargetMode Mode, bool bOn)
	{
		if (bOn) FieldTargetMode = Mode;
		else if (FieldTargetMode == Mode) FieldTargetMode = EIFieldTargetMode::None;
	}
	EIFieldTargetMode FieldTargetMode = EIFieldTargetMode::None;
	// Game._last_spell_key / _self_cast_key. Caster: the seats' one leader's key (FieldDirectLeader, CL-450).
	struct FSeatSpellKey
	{
		int32 Slot = -1;
		uint64 Caster = 0;
		FString Spell;
		double At = 0.0;
		bool bObserved = false;
	};
	FSeatSpellKey LastSpellKey, SelfCastKey;
	bool SelfCastKeyBlocked(uint64 Caster, const FString& Spell, double Now);
	// The seat primitives FieldKeyAction and the shared flows call.
	// Game.world_tooltip on every seat: the lever under X, Y and its science need for the acting units.
	bool FieldLeverTip(float X, float Y, TArray<FString>& Lines) const;
	// CL-36 primitives for FieldDirectHint, FieldPadVerb and FieldPadHints.
	bool SeatPendingFriendly() const;  // the armed spell is a friendly one
	bool SeatSelfCastOk() const;  // and the direct leader may take it now
	// FieldControlReady's seat primitive (CL-426): the seat's field is the session's world (the authority's always; a
	// guest's with the host's baseline in hand).
	virtual bool SeatFieldSession() const { return false; }
	virtual const int64* SeatPersona(uint64 Unit) const { return nullptr; }  // VillagePersonaReady's id
	// FieldCursorKind reads a gesture, a party face and the visible unit under the pointer from the same seat.
	bool SeatFieldGestureActive() const { return FieldGesture.active; }
	mutable ei::controls::FieldGesture FieldGesture;
	virtual ei::coophud::Context HUDContext() const;
	uint64 SeatGestureWorld() const;
	void FieldPress();
	void FieldRelease();
	void FieldValidateGesture(bool bCovered);
	bool FieldCursorFace(float X, float Y, int32 W, int32 H, FEISeatCursorFace& Face);
	virtual bool SeatCursorReady() const { return true; }
	// Refresh the local selection against a newly received roster before processing the gesture.
	virtual void RefreshHUD() {}
public:
	// Game._update_cursor on either seat (CL-365, EIGameCursor.cpp): the seat's covering screens and the shared ones
	// (a load, hud.blocks_input and a control under the pointer: LocalUIAvailable), a party face under an armed choice
	// (pending_cursor), the interface, a held turn button, then ei::cursor::field from FieldCursorHover and the seat's
	// unit facts. X, Y: the seat's pointer in a W x H viewport.
	ei::cursor::Kind FieldCursorKind(float X, float Y, int32 W, int32 H);
	bool HUDCursorFacts(uint64 Target, ei::cursor::FieldHover& F, ei::cursor::FieldProbes& P, bool bPointer = false);
	ei::cursor::Kind HUDContextCursor(uint64 Target);
	ei::cursor::Kind HUDCursorKind();
	virtual EMouseCursor::Type GetMouseCursor() const override;
	// The facts every seat reads alike: rig.edge (a tactical camera's edges only: not in a direct view, on a touch
	// screen or under a held gesture), the selection, the village, Game._forced_mode (the touch bar's Force first) and
	// the armed choice. bPointer false: no pointer state (no edge, no forced mode), as the probes ask about a unit.
	void FieldCursorHover(float X, float Y, int32 W, int32 H, ei::cursor::FieldHover& F, bool bPointer = true) const;
	void FieldCursorWorld(ei::cursor::FieldProbes& P);
	int32 ExitAtPoint(const FVector& At) const;
	int32 OpenExitAt(const FVector& At) const;
	bool FieldPointerExit(bool bOpenOnly);
	// world.is_enemy(selected[0], u) (game.gd _update_cursor, CL-422): U hostile to the seat's first selected unit
	// First. The authority's rule: the host's cursor asks it, and a guest's view carries it for each of its units.
	static bool FieldEnemyOf(const class AEIUnit* First, const class AEIUnit* U);
	// GameHUD._unhandled_key_input's subject on either seat (CL-364, EIWikiFlow.cpp): the interface under the seat's
	// pointer (an item, then the seat's own party face: FieldCursorFace), else off the interface the unit under it. Item: an item or
	// spell for SEIWiki::OpenContext; Page: a wiki key. False: nothing under the pointer (the home page).
	bool FieldWikiPointerContext(FString& Page, FString& Item);
	bool FieldWikiContextAt(float X, float Y, int32 W, int32 H, FString& Page, FString& Item);
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICoopOneUnitFactsTest;
	friend class FEICoopOneBeltTest;
	friend class FEICoopOneFieldCursorTest;
	friend class FEICoopOnePadRumbleDispatchTest;
	friend class FEICoopOneClickRefusedTest;
	friend class FEICoopOneDirectStrikeTest;
	friend class FEICoopOneControlGuideTest;  // CL-430: the seats' guide primitives
	friend class FEICoopOnePadHintsTest;  // PAR-0bb11eb: the strip's gates
	friend class FEICoopOneDirectTakeTest;  // CL-336: the view's take and release primitives
	friend class FEICoopOneCancelPressTest;  // CL-334
	friend class FEICoopOneFaceClickTest;  // CL-335
	friend class FEICoopFrameRosterTest;
	friend class FEICoopOneWorldClickTest;  // CL-494
	friend class FEICoopOneScreenListTest;  // CL-329
#endif
public:
	int32 SelectAcks = 0;  // selection replies admitted for local presentation
	// Drivers and smokes (AUD-2f31b03): the seat's shown loot marks and its loot rule, read as the field asks them.
	void FieldShownLoot(TArray<FEISeatInteractUnit>& Out) const;
	bool FieldMayLootFor(int64 BodyOwner) const { return FieldMayLoot(BodyOwner); }
	int64 FieldLocalPlayer() const { return SeatLocalPlayer(); }
protected:
	// The quest ids the levers ask about and the direct view's pointer (direct_control.gd).
	virtual std::vector<int> SeatLeverQuestIds() const { return {}; }
	bool SeatDirectPointer() const { return bDirectPointer; }
	// FieldEnemyBarAimed's primitives (CL-651): the seat's direct key bindings, and whether its direct leader is in an
	// attack or cast action (the host: its AI; a guest: the host's fact in its view, EnemyBarActing).
	const TMap<FString, TArray<FKey>>* SeatDirectBindings() const { return &DirectKeys; }
	// FieldDirectTogglePointer's primitives (CL-499): the seat's pointer flag set, its field gesture cancelled.
	void SeatSetDirectPointer(bool bOn) { bDirectPointer = bOn; bDirectPointerSeen |= bOn; }
	// FieldDirectControlAllowed, FieldDirectStrike and FieldDirectInteract (CL-358, CL-359): the direct view drives a
	// unit now (the field's gate is the shared FieldPadReady, CL-435); the stick waits for neutral; a script
	// holds the leader (the host's own check; a guest's orders meet the authority's Obeys); the leader's shown body
	// and heading; the crosshair unit and the shown lootable bodies but the leader's; the walk stopped (false: not
	// sent); the orders (true: given): order_on for a unit, use_lever, the move to an exit; the friendly cast on the
	// leader.
	bool SeatDirectDriving() const { return SeatDirectHeld() != 0; }
	bool SeatDirectWaitNeutral() const { return bDirectWaitNeutral; }
	bool SeatDirectLeaderBlocked() const;
	bool SeatDirectSource(EIUnitView::Presentation& Out, float& Heading) const;
	// FieldCoverDirect's and FieldDirectPaused's primitives (CL-451): the walk this seat steers stopped, the seat's
	// stick waiting for neutral with the posture's hold ended, and the open aim wheel holding its own pause.
	bool SeatStopDirectMove(bool bForce = false);
	void SeatDirectHoldNeutral();
	// FieldDirectTake's and FieldDirectRelease's primitives (CL-336): the leader the seat's view holds (0 none) and its
	// body, taking a leader (the authority's unit or the guest's request) with the view's heading and tilt, letting the
	// held one go back to its orders. FieldFollowFace then handles the tactical camera.
	virtual uint64 SeatDirectHeld() const { return 0; }
	AActor* SeatDirectHeldBody() const;
	virtual void SeatBindDirect(uint64 Leader, AActor* Body) {}
	bool SeatAimWheelPause() const { return bAimWheelOpen && bAimWheelHoldsPause; }
	// The guide reads a picked body's seat key. All previews use the same pending spell, attack and hostility rules.
	bool SeatGuideFollowMarker() const { return CameraFollowed() != nullptr; }
	virtual uint64 SeatUnitKey(const AActor* Body) const { return 0; }
	// FieldCrosshairUnit's primitive (CL-460): the unit the seat shows at a screen point, Skip never picked (0: none).
	mutable TSharedPtr<struct FEIFieldPickCache> FieldPickCache;
	bool SeatInteractExit(int32 Exit, const FVector& At);
	// Session.my_index: the player this seat is (the host 0; CL-471).
	virtual int64 SeatLocalPlayer() const { return 0; }
	// LmpRules.body_lootable for this seat's player: a body of another player is not offered for Loot by the reticle, the
	// shown-loot marks, the pad's candidates or its ring, as the final take refuses it (AUD-2f31b03). BodyOwner -1:
	// no player's body.
	bool FieldMayLoot(int64 BodyOwner) const;
	// FieldScienceChoice's and FieldScienceOn's primitives (CL-343): a living unit not of the players; the first
	// selected unit's theft from it; that unit's use of the lever.
	virtual void SeatStealOn(uint64 Thief, uint64 Unit, AActor* Body, bool bDouble) {}
	int32 SeatSelectedCount() const;
	FEISeatMember FieldFirstSelection() const;
	virtual FEISeatCharacter SeatCharacter(uint64 Unit) const { return {}; }
	// Write the chosen keys to the local units or HUD view, without changing their order or playing a sound.
	virtual void SeatWriteSelection(const std::vector<uint64>& Units) {}
	void FieldRefreshCameraFollow(AEICameraPawn& Camera);
	bool bFollowPending = false;
	// The body the camera actually took. A one-time centre leaves this empty.
	TWeakObjectPtr<AActor> FieldFollowed;
	void FieldFocusParty();
	virtual class AEICameraPawn* SeatCamera() const { return nullptr; }
	virtual ei::controls::Circle VillageLimit() const;
	// Read the authority's clock and apply a local request or send it to the authority.
	virtual bool SeatClockEnabled() const { return false; }
	virtual int32 SeatClockMask() const { return 0; }
	virtual void SeatApplyClock(int32 Sector) {}
	virtual int32 SeatClockDial() const { return 1; }
	// The dials (FieldSetGait, FieldToggleAggression): a selection; Session.command_allowed's gait and aggression;
	// the gait for the selection; _selected_aggression (1 all, 0 none, -2 mixed, -1 nothing); aggression for it.
	bool SeatHasSelection() const { return SeatFirstSelected() != 0; }
	bool CommandAllowed(ei::controls::Command Command, int32 Gait = 2, bool bSwarm = false) const;
	bool SeatGaitAllowed(int32 Gait) const;
	bool SeatAggressionAllowed() const;
	virtual void SeatApplyGait(const TArray<uint64>& Units, int32 Gait) {}
	virtual void SeatApplyAggression(const TArray<uint64>& Units, bool bOn) {}
	// The belt (FieldBeltUse; its holder and item are FieldBeltItem's, CL-357): Session "use" allowed; a hostile unit
	// in view for an offensive item; the use at once (true: made); this item already picked by that unit; and picking
	// it.
	// The aim (FieldHeldAim, FieldAimWheelTick): an aim key's bindings; the wheel up; the seat's field open for it
	// (its camera as the view, no screen of its own over it: FieldAimWheelMayShow). The shared opening reads
	// SeatDirectBindings and SeatDirectPointer for the chosen direct view.
	// The pad (FieldPadAction): the Esc menu; the view now and a requested one; examine the
	// soft target; end a direct view's buffered strike; stop the stick's walk; A's act (its gate: FieldPadReady, CL-432).
	// The soft targets in reach (their world points; Current: the one held now, -1 none) and the choice of one.
	void SeatCancelDirectInput();
	bool SeatSubmitStrike(const EIDirectAim::CameraView& View, int32 Aim);
	bool FieldSubmitDirect(const FEIDirectOrder& Order, float DeltaSeconds = 0.f);
	virtual bool SeatSendDirect(const FEIDirectOrder& Order, float DeltaSeconds) { return false; }
	bool FieldStickOrder(uint64 Unit, const FVector* Direction = nullptr);
	ei::pad::WalkGesture<uint64> PadWalk;
	bool bPadSteering = false;
	// FieldPadTacticalStep (CL-381): the soft target re-chosen along a ground direction.
	// CL-995: the units the seat knows (their keys), one of them as it reads it (false: none), hostility to one of this
	// player's units (world.is_enemy: FieldEnemyOf, a guest's PartyHostileTo). FieldPadCandidates (CL-429):
	// whether the friendly spell or belt item picked may be aimed at a unit (Game.pending_target).
	// A list, a camera and a full click must agree about the same body's presence in this field.
	FEISeatUnitRef FieldUnitRef(uint64 Key, AActor* Body, bool bAlive, bool bParty, bool bVisible, const ei::unitview::Record* View = nullptr) const;
	virtual FEISeatUnitRef SeatUnitRef(uint64 Unit) const { return {}; }
	virtual void SeatVisitUnits(FEISeatUnitVisitor Visit) const {}
	virtual void SeatUnitDetails(const FEISeatUnitRef& Ref, FEISeatUnit& Out) const {}
	void SeatUnits(TArray<FEISeatUnitRef>& Out) const;
	bool SeatUnit(uint64 Unit, FEISeatUnit& Out) const;
	ei::revive::Unit FieldReviveUnit(uint64 Key, const ei::coophud::Context& Context) const;
	virtual bool SeatReviveEnabled() const;
	virtual bool SeatHostileTo(uint64 Against, uint64 Unit) const { return false; }
	// FieldOpenAimWheel, FieldCloseAimWheel and FieldAimTick (CL-383): the seat's pointer (the host's CursorPosition,
	// a guest's HUDPointer); mouse look let go (direct_control.gd _capture(false)); the pad's grace during
	// pointer warps (PadInput.ignore_mouse_until); the wheel opened
	// and closed (the host's single-player pause hold, pad_field.gd _hold_pause: a network game never pauses); the aim
	// keys blocked (the wheel or a screen over the field).
	void SeatReleaseMouseLook() { SetDirectMouseLook(false); }
	ei::enemybars::InputUse DeviceInput;
	FVector2D PendingDeviceMouse = FVector2D::ZeroVector;
	void WarpFieldCursor(int32 X, int32 Y);
	void SeatAimWheelOpened();
	void SeatAimWheelClosed();
	bool bAimWheelHoldsPause = false;
	FEIPauseClaim AimWheelPause;
	bool SeatBeltAllowed() const;
	// Slot (AUD-b4c1ab1): the belt cell the item is on, so a recharge cannot send the use to another copy.
	virtual bool SeatBeltUseNow(uint64 Holder, const FString& Item, int32 Slot, bool bInPlace) { return false; }
	// A picked item belongs to the unit that supplied it, even after the selection changes.
	int32 ArmedBeltSlot(const FEIEquipmentView& Gear) const { return MatchBeltSlot(Gear, SeatBeltIdentity()); }
	int32 MatchBeltSlot(const FEIEquipmentView& Gear, const FEISeatBeltChoice& Pick) const;
	FEISeatBeltChoice SeatBeltChoice(FEIEquipmentView* OutGear = nullptr) const;
	bool FieldBeltTarget(bool bPreviewOnly, FEIEquipmentView* OutGear = nullptr) const;
	virtual FEISeatBeltChoice SeatBeltIdentity() const { return {}; }
	virtual void SeatArmBelt(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot = INDEX_NONE) {}
	void SeatUseSpell(int32 Slot, bool bNow) { FieldUseSpell(Slot, bNow); }  // SpellSlots.use, the pad's spell entries
	// The cast gate (CL-356): Session.command_allowed for a cast on this seat (a village refuses it), and whether this
	// seat may order the caster (the host its own units; a guest what the host lets it request).
	bool SeatCastAllowed() const;
	bool SeatMayOrderCaster(uint64 Caster) const;
	virtual uint64 SeatQuickEnemy(uint64 Caster) { return 0; }
	uint64 FieldLearnedCaster(const FString& Spell) const;
	virtual bool SeatStoreSpell(uint64 Caster, const FString& Spell) { return false; }
	virtual FString SeatPendingSpell() const { return {}; }  // includes a picked belt item's spell
	virtual bool SeatAimPending(uint64 Target, const FVector* Ground, bool bPreviewOnly) { return false; }
	bool SeatPanelsReady() const { return SeatFieldSession() && SeatBagReady(); }
	virtual bool SeatVillage() const { return false; }
	void HandleDirectObjectivesKey(const TMap<FString, TArray<FKey>>& Bindings);
	void SeatCancelPendingChoice() { SeatDisarmSpell(); SeatClearBelt(); }
	virtual void SeatClearBelt() {}
	// The examination belongs to the local choice and to this exact actor, even if a key is reused.
	ei::coophud::Selection HUDChoice;
	TWeakObjectPtr<AActor> ExaminedBody;
	// FieldPadExamine, FieldPadMarker and FieldPadTargetChosen (CL-339, CL-332): the pad's soft target (its unit's key,
	// 0: none, or its object), the unit its panel examines (0: none) and the examination of a unit.
	uint64 SeatExaminedUnit();
	// Every seat builds a command from the same current unit records. Only submission differs.
	// One current selection, or the single village walker independent of the selection.
	bool FieldPrepareOrders(ei::coop::Action Action, const ei::unitview::Record* Target, const FVector& At, bool bRun,
		int32 Aim, uint64 Only, TFunctionRef<void(const ei::coop::Command&)> Emit) const;
	bool OrderMove(const FVector& Goal, bool bRun, bool bExitClick = false, TOptional<int32> SwarmAim = {}, uint64 Only = 0);
	bool FieldUnitOrder(ei::coop::Action Action, uint64 Target = 0, bool bRun = false, int32 Aim = -1);
	bool FieldSubmitOrder(const ei::coop::Command& Command, const FVector* Ground = nullptr);
	// Ground is the exact local hit, including elevation. The wire takes its coordinates from Command.
	virtual bool SeatSubmitOrder(const ei::coop::Command& Command, const FVector* Ground = nullptr) { return false; }
	FVector OrderPoint = FVector::ZeroVector;
	double OrderTime = -100.0;
	void SeatStopSelection();
	// FieldOrderOn reads the pointer, clicked unit and lever. The authority applies the unit click.
	// FieldWorldClick's primitives (CL-494): the click's double test (the seat's gesture), the unit under the pointer as
	// the seat shows it (key 0: none), a picked belt item, Follow's and the picked spell's or item's use on that unit
	// (the choice ends whatever it found) and the frame's selection.
	void FieldPointerTarget(FEIForcedTarget& Out) const;
	virtual bool SeatBeltPicked() const { return false; }
	void SeatFollowClick(const FEIForcedTarget& On);
	// One follow order to the leader for every other selected unit, through the seat's transport (CL-502).
	void SeatFollowLeader(uint64 Leader);
	// The frame's selection; the first own unit inside it in First / FirstBody. False when the frame holds none.
	bool SeatBoxSelect(const FVector2D& A, const FVector2D& B, bool bAdd, uint64& First, AActor*& FirstBody);
	virtual bool SeatClickOrder(uint64 Unit, const TArray<uint64>& Units, bool bAdd, bool bDouble, const FVector* Ground, class AEILever* Lever) { return false; }
	int32 FieldLeverOrders = 0;
	bool FieldUseLever(AEILever& Lever, bool bRun, bool bFirstOnly = false);
	virtual bool SeatUseLever(class AEILever& Lever, bool bRun, const TArray<uint64>& Units) { return false; }
	bool SeatSelectClicked(uint64 Unit, bool bAdd);
	// A click, frame or key can request a reply before this seat has a live world.
	void FieldSaySelected(uint64 Unit, AActor* Body);
	int32 FieldSelectedSaid = 0;  // requests, including a selection in a held view
	// FieldPadPageState's primitives (CL-457; the hero record is FieldRingLeaderIsHero, the aggression
	// SeatSelectionAggression, the gait SeatLeaderGait, the picked spell SeatArmedSpell): the
	// first eight with whether each may be used (false: no such leader); its equipment, the weapon cells made first for
	// the weapons page, and the belt item picked for it (false: none); the inventory's records in (the host's always); a
	// network game (Session.multiplayer_game).
	void SeatPadEquipment(uint64 Leader, bool bWeapons, TSharedPtr<const FEIEquipmentView>& Out, int32& BeltSlot) const;
	virtual bool SeatBagReady() const { return false; }
	virtual bool SeatNetworkGame() const { return false; }
	// FieldPadWorldLabels' primitives (CL-458): this player's living units as eyes (game.my_units, UnitFog.range_of);
	// the unit fog on; zone exit Exit open. Its units are FieldLabelUnits.
	void SeatLabelEyes(TArray<FEISeatLabelEye>& Out) const;
	virtual int32 SeatLabelSight(uint64 Unit) const { return 0; }
	virtual bool SeatLabelFog() const { return false; }
	virtual bool SeatLabelExitOpen(int32 Exit) const { return false; }
	// GH-314: whether this seat leads out of exit Exit: the host out of every open exit; a guest by its own hero
	// (UEICoopSessionSubsystem::GuestLeadsExit, published per exit).
	virtual bool SeatLeadsExit(int32 Exit) const { return SeatLabelExitOpen(Exit); }
	// Baseline and local hero readiness. SeatWorldReady also accounts for travel on either seat.
	virtual bool SeatWorldLoaded() const { return false; }
	// A full roster includes the fallen. Read just the selection, in selection order, for direct control.
	void SeatOwnUnitStates(TArray<FEISeatMember>& Out, bool bSelection = false) const;
	bool FieldOwnsView(const ei::unitview::Record& View) const;
	FEISeatMember FieldMember(uint64 Unit, const ei::unitview::Record* View) const;
	FEISeatMember FieldMember(uint64 Unit) const;
	// These supply only keys and storage. The host can fill the local scratch record in place.
	// A replicated seat borrows the current row directly, even when the party contains a corpse.
	virtual uint64 SeatHeroKey() const { return 0; }
	virtual void SeatSelectedKeys(std::vector<uint64>& Out) const {}
	void FieldReadMembers(const std::vector<uint64>& Keys, TArray<FEISeatMember>& Out) const;
	virtual const ei::unitview::Record* SeatMemberView(uint64 Unit, ei::unitview::Record& Local, EEISeatView Fields = EEISeatView::Member) const { return nullptr; }
	virtual AActor* SeatMemberBody(uint64 Unit) const { return nullptr; }
	// The host's party order, as local unit keys or as the published hero and follower entities.
	virtual void SeatRoster(FEISeatRoster& Out) const {}
	TSet<uint64> FieldDeadLastTick;
	// FieldAskLeave: the box may show over the seat's screens; the seat's box widget (made on first use); the
	// host's single-player pause on opening; the answer (bAsked false: refused without showing).
	// GameHUD._leave_box is independent of the menu's quit / save questions on every seat.
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	TSharedPtr<class SEITouchActions> TouchActions;
	TSharedPtr<class SEIGameCursor> GameCursor;
	void UpdateGameCursor();
	void ReleaseGameCursor();
	TSharedPtr<class SEIMessageBox> LeaveBox;
	TStrongObjectPtr<class UTexture2D> LeaveBoxTexture;
	class SEIMessageBox* FieldLeaveBox();
	virtual void SeatLeaveBoxOpened() {}
	virtual void SeatLeaveAnswered(int32 Exit, bool bYes, bool bAsked) {}
	virtual void SetupInputComponent() override;
	void BindCameraAxis();
	TWeakObjectPtr<UInputComponent> BoundInput;
	UPROPERTY(Transient) TObjectPtr<class UInputMappingContext> CampaignKeys;
	UPROPERTY(Transient) TMap<FString, TObjectPtr<class UInputAction>> FieldActions;
	UPROPERTY(Transient) TObjectPtr<class UInputMappingContext> DirectContext;
	UPROPERTY(Transient) TObjectPtr<class UInputAction> DirectBlockAction;
	bool bDirectContextOn = false;
	void SyncDirectContext(bool bOn);
	TMap<FString, TArray<FKey>> DirectKeys;
	bool DirectHeld(const TCHAR* Action) const;
	void ApplyControlMode();
	int32 PadViewRequest = -1;
	// A chosen view persists. Auto device changes and applying the options only request a view.
	bool bPadViewChosen = false;
	int32 DirectMode = 1;
	bool bDirectPointer = false, bDirectWaitNeutral = false;
	bool bDirectWalking = false;  // the accepted stick gesture, independent of packet refreshes or a path retry
	bool bDirectCaptured = false, bDirectPointerSeen = false;
	float DirectHeading = 0.0f, DirectTilt = -7.0f, PostureHeld = -1.0f;
	FVector2D PadMoveInput = FVector2D::ZeroVector;
	bool TickDirectView(float DeltaTime);
	void DirectAction(bool bInteract);
	void SetDirectMouseLook(bool bOn);
	void FieldDropDirectLeader(bool bNotify = true);
	TMap<FString, TArray<FKey>> CameraKeys;
	uint64 CameraKeyRevision = 0;
	bool bCameraClassic = false;
	FVector2D LastMouse = FVector2D::ZeroVector;
	bool bHaveLastMouse = false;
	void ApplyDirectAttack(AActor& Subject, const EIDirectAim::CameraView& View, TFunctionRef<bool()> Strike);
	bool DirectAttackDue(AActor& Subject, bool bTargeting, bool bHeld, bool bPressed);
	ei::direct::AttackRepeat DirectRepeat;
	int32 DirectEyeParts = 0;
};
