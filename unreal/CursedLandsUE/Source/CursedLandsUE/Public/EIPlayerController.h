#pragma once

#include "CoreMinimal.h"
#include "EICampaignViewController.h"
#include "EnhancedActionKeyMapping.h"
#include "InputActionValue.h"
#include "EIFormats_enemybars.h"
#include "EIFormats_direct.h"
#include "EIFormats_controlguide.h"
#include "EIFormats_gamepad.h"
#include "EIFormats_controls.h"
#include "EIFormats_field_input.h"
#include "EIFormats_camera.h"
#include "EIFormats_camera.h"
#include "Templates/UniquePtr.h"
#include "EIPlayerController.generated.h"

class AEICameraPawn;
class AEIUnit;
class UInputAction;
class UInputMappingContext;

// Campaign controls on Enhanced Input, with the remake's defaults (Modern
// camera, WASD layout; game/src/game/game.gd, ei/keymap.gd). The actions and
// the mapping context are created in code, so the prototype ships no input assets.
//   WASD / arrows / screen edge (5 px)*  pan       Q / E, Delete / End   rotate
//   middle or right drag                  rotate and tilt                wheel  zoom
//   left click own unit                   select (Shift toggles), double click follows
//   left click ground                     move the selection there, double click runs
//   left drag (20 px)                     frame select (Shift adds)
//   Home  follow the selection    F1-F3  select party member    Space  pause
//   F4    select all              F9-F12 camera views (Ctrl / Alt + key stores)   PgUp / PgDn  zoom (held)
//   9 0 - =  the weapon bar's cells 1-4
//   F5    quick save              F8     quick load
//   Z run   X walk   C sneak   V crawl   (the selection's gait)
//   T     Use/Steal: the next click on another unit steals from it (crosshair cursor)
//   J     the quest journal (open / close)
//   L / K the message log (messages / collected items)   M  the minimap (open / close)
//   N     the camera looks north
//   numpad 8 / 5 / 6 / 4 / 3 / 1 held: aim at the head / body / left arm / right arm /
//         left leg / right leg; a click attacks the clicked living unit there
// * The defaults: the Options screen changes the keys (the key map), the edge width and the powers.
UCLASS()
class CURSEDLANDSUE_API AEIPlayerController : public AEICampaignViewController
{
	GENERATED_BODY()

public:
    virtual void FlushPressedKeys() override;
	friend class FEIUiDriver;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEITacticalVillageExitTest;
	friend class FEITacticalGroundPickTest;
	friend class FEICoopDefeatReviveTest;
	friend class FEICameraRecordFollowTest;
	friend class FEIDialogueClockTest;
	friend class FEICoopOneAimWheelTest;
	friend class FEICoopOneAimWheelGateTest;
	friend class FEICoopOneSideQuestsTest;
	friend class FEICoopOneUnitFactsTest;
	friend class FEIFollowSelfReleaseTest;  // CursedLands.Campaign.Party.FollowClickReleasesClicked (PAR-f32faf8)
	friend class FEICoopOneBeltTest;
	friend class FEICoopOnePadFieldStepTest;
	friend class FEICoopOneFieldPointerTest;
	friend class FEICoopOneMouseLookPointerTest;
	friend class FEICoopOneFieldReadyTest;
	friend class FEICoopOnePadFieldGateTest;
	friend class FEICoopOneDirectCursorTest;
	friend class FEICoopOneFieldOpenTest;
	friend class FEICoopOneDirectStrikeTest;
	friend class FEICoopOneDirectInteractTest;
	friend class FEICoopOneControlGuideTest;
	friend class FEICoopOneDirectFieldGateTest;  // CL-435
	friend class FEICoopOneAimWheelUpTest;  // CL-436
	friend class FEICoopOneDirectHoldTest;  // CL-437: TickDirectView
	friend class FEICoopOneDirectCoverTest;  // CL-451: TickDirectView
	friend class FEICoopOneDirectSwitchTest;  // CL-452: PadViewRequest
	friend class FEICoopOneDirectKeysTest;  // CL-453
	friend class FEICoopOneViewKeyTest;  // AUD-2f68cbf
	friend class FEICoopOneAimWheelClickTest;  // CL-454
	friend class FEICoopOneViewSaveTest;  // CL-464: TickDirectView, PadViewRequest
	friend class FEICoopOneDirectTakeTest;  // CL-336: DirectUnit, the view's state
	friend class FEICoopOneCancelPressTest;  // CL-334
	friend class FEICoopOneFaceClickTest;  // CL-335
	friend class FEICoopOneWorldClickTest;  // CL-494
	friend class FEICoopOneSteerStartTest;  // CL-502
	friend class FEICoopOneScreenListTest;  // CL-329
	friend class FEICoopOneClickRefusedTest;  // CL-465: OnClickStart, FieldGesture
	friend struct FEICoopOnePadSeats;  // CL-429, CL-431: the selection
	friend struct FEICoopOnePageSeats;  // CL-457, CL-458: the selection
	friend class FEICoopOneEnemyBarDirectTest;  // CL-449: DirectMode
	friend class FEILeverOperatorTest;  // GPA-controls-13: LeverOperator
#endif
	// The living or dead unit under the cursor (the unit panel, game.pick_hover).
	AEIUnit* HoveredUnit() const { return UnitUnderCursor(); }
	bool DirectAiming() const;
	bool DirectSelected() const { return FieldDirectView(); }  // direct_control.gd active(), as every seat (CL-361)
	bool HasDirectView() const { return DirectMode > 1 && DirectUnit.IsValid(); }
	bool HasDirectPointer() const { return bDirectPointer; }
	// Mouse look (first/third person without Tab's pointer): the crosshair at the screen centre is the pointer
	// (Game.world_tooltip, UnitPanel's pick), the leader is never picked, the HUD gets no hover.
	bool MouseLook() const { return FieldMouseLook(); }  // the seats' one rule (CL-425)
	// DirectControl._feedback and the reticle's hit ticks: the seats' one FieldControlGuide (CL-430).
	// interaction_hint: "E: Loot — Wolf", false when there is nothing to act on.
	bool DirectInteractionHint(FString& Text, bool& bEnabled) const;
	struct FEIDirectHint DirectHint() const;
	FString DirectKeyLabel(const TCHAR* Action) const;
	bool FirstPersonView() const { return DirectMode == 3; }
	int32 DirectViewMode() const { return DirectMode; }
	void SmokeLookPitch(float Pitch) { DirectTilt = Pitch; }
	void StripFollow();
	void StripScience();
	AEIUnit* DirectLeader() const;
	AActor* DirectViewSubject() const override;
	AEICameraPawn* CameraPawn() const;
	// The unit the reticle's bar names along the view: the spell picker's own target (EIDirectAim::PickSpellTarget),
	// so a hidden, fogged or dead body in the way neither takes the bar nor hides the target behind it (AUD-faa86bb).
	static AEIUnit* AimedBarUnit(AEIUnit& Actor, const FVector& Eye, const FVector& Direction);
	const ei::enemybars::InputUse& LastInputUse() const { return DeviceInput; }
	virtual bool InputKey(const FInputKeyEventArgs& Args) override;
	virtual bool InputTouch(FTouchId TouchId, ETouchType::Type Type, const FVector2D& Location, float Force, uint64 Timestamp) override;
	void RecordInputDeviceKey(const FKey& Key, EInputEvent Event, float Value, bool bTouch = false);
	void RecordInputDeviceMouse(const FVector2D& Delta, bool bTouch = false);
	void FlushInputDeviceMouse();
 // Native gamepad adapter; normal order, selection and combat paths remain authoritative.
 void GamepadStep(class UEIGamepadSubsystem& Pad,float RealDelta);
 void GamepadAction(const FString& Action,int32 Index=-1);
 void GamepadStopSteering() override;
 bool IssuePadWalk(AEIUnit* Leader, const FVector& Direction, FVector& Goal, uint32& OrderSerial);
 static void StopPadWalk(AEIUnit* Unit, uint32 OrderSerial);
 virtual void UpdateForceFeedback(class IInputInterface* InputInterface,const int32 ControllerId)override;
 // PadWheel's entry beyond its label: a short caption, its tip, greyed, the "on" arc, its own angle (-1 spaced).
 // Gait: HudDial.gait_icon's figure (0 crawl .. 3 run); Item: the item whose model the cell shows (ItemView).
 struct FPadEntryInfo
 {
     FString Short, Tip, Item;
     bool bEnabled = true, bOn = false;
     double Angle = -1.0;
     std::string Icon;
     int32 SpellTexture = -1, Gait = -1;
     TSharedPtr<const struct FEIEquipmentView> Equipment;
 };
 // PadField's soft target (EIGamepadTarget.cpp): a unit or a usable object A acts on, marked in the world.
 struct FPadSoftTarget
 {
  TWeakObjectPtr<AEIUnit> Unit;
  TWeakObjectPtr<class AEILever> Lever;
  bool IsEmpty() const { return !Unit.IsValid() && !Lever.IsValid(); }
  bool operator==(const FPadSoftTarget& O) const { return Unit == O.Unit && Lever == O.Lever; }
  FVector At() const;
 };
 const FPadSoftTarget& PadSoftTarget() const { return PadTarget; }
 // PadField.world_info (L3 held) and WorldLabels.entries for either seat's HUD: the seats' one FieldPadWorldLabels
 // (CL-458) for the seat that owns it.
 using FPadWorldLabel = FEIPadWorldLabel;
 static void PadWorldLabels(APlayerController& Owner, TArray<FPadWorldLabel>& Out);
 FVector PadStickGround(const ei::pad::Vec& Stick) const;
 void UpdatePadTarget(const FVector& GroundDir, bool bCyclingOnly = false, TArray<FPadSoftTarget>* OutList = nullptr);
 void CyclePadTarget(int32 Step);
 void PadForced(bool bAlt, const FVector& GroundDir);
 static int32 NextPadView(int32 Current, bool Tactical, int32& LastPerspective);

 void PadOpenRing(const FVector& GroundDir);
 FString PadVerb(int32* OutCursor = nullptr) const;
 bool PadPendingFriendly() const;
 mutable int32 PadWheelPreselect = -1;
 mutable FString PadRingTitle;
 void GamepadEntries(const FString& Kind,int32 Page,TArray<FString>& Labels,TArray<FString>& Commands,TArray<int32>& Indices,TArray<FPadEntryInfo>* Info = nullptr)const;
 bool GamepadPointer()const;
	void DirectFields(class FJsonObject& J) const;
	// The keys of the spell column's cells (1-8) and the belt's bottom row (P, O, I, U).
	static FKey SpellKey(int32 Slot);
	// Game._keep_selection: the player's own units; a co-op guest's hero is that player's, not the host's.
	bool CommandsUnit(const AEIUnit* Unit) const;
	static FKey BeltKey(int32 Slot);
	// The Options screen's key rows (EIOptionsFlow.cpp): the keys the port binds
	// to one of the original's key actions (keymap.gd ACTIONS names) by
	// default (none: the port has no such action), the player's keys now (the
	// options file's key map over the defaults) and those as "  |  "-joined names.
	static TArray<FKey> DefaultOptionKeys(const FString& Action);
	static TArray<FKey> OptionKeysNow(const FString& Action);
	// EIKeymap's layouts: the WASD one with camera_style modern and cam_wasd, else
	// the classic one (config/keyboard.ini), each with the player's changes.
	static bool ClassicKeyLayout();
	static TArray<FKey> DefaultOptionKeysIn(const FString& Action, bool bClassic);
	// The port's compiled keys (the stock keyboard.ini's): the input context's own mappings, and the defaults when the
	// installation has no keyboard.ini. DefaultOptionKeysIn takes the installed file's (AUD-3e488cb).
	static TArray<FKey> CompiledOptionKeysIn(const FString& Action, bool bClassic);
	// Checks: a keyboard.ini text to use instead of the installation's (unset: the installation's).
	static TOptional<FString>& InstalledKeyboardForTests();
	static TArray<FKey> OptionKeysIn(const FString& Action, bool bClassic);
	static FString OptionKeys(const FString& Action);
	// The mapping context from the defaults with the player's key map laid
	// over them: a changed action's default keys unmapped, its keys mapped to
	// the same input action with the same modifiers (EIKeymap.set_bindings).
	void ApplyKeyBindings();
	int32 KeyBindingsApplied = 0;
	// The actions read as held keys (the aim keys, camera_zoom_in / _out), not
	// through the mapping context: their keys are the player's (ApplyKeyBindings).
	static bool PolledOptionKey(const FString& Action);
	// keyboard.ini camera1..4 (CameraRig.view_slot): with Ctrl / Alt the view's
	// distance and tilt are stored (EICameraViews.cfg beside the options file),
	// else recalled (a slot never stored: 24 m, no tilt).
	void ViewSlot(int32 Slot, bool bStore);
	static bool ViewSlotOn(class AEICameraPawn* Cam, int32 Slot, bool bStore);
	// keyboard.ini select_all (case 0x3a): on_off.wav, every living party member selected.
	void SelectAll();
	int32 ViewStores = 0, ViewRecalls = 0, SelectAlls = 0;
	const UInputMappingContext* MappingContext() const { return Context; }
	AEIPlayerController();
	// The HUD's hover point in viewport pixels: a smoke's placed point while
	// set (a window larger than the desktop cannot hold the real cursor
	// there, so 3840 x 2160 captures need it), else the mouse.
	bool CursorPosition(float& X, float& Y) const;  // FieldPointerAt (CL-418, CL-425), the seats' one read
	void CursorFields(class FJsonObject& J) const;

	const TArray<TWeakObjectPtr<AEIUnit>>& Selection() const { return Selected; }
	const TArray<TWeakObjectPtr<AEIUnit>>& PartyUnits() const { return Party; }
	// The unit the camera follows (the faces' film-camera marker), else null.
	AActor* CameraFollowed() const;
	// A double click on a face: the camera follows the unit.
	void FollowWithCamera(AEIUnit* Unit);

	bool SelectionBox(FVector2D& OutA, FVector2D& OutB) const;

	void SelectOnly(AEIUnit* Unit);
	void SetParty(const TArray<AEIUnit*>& Units);
	// A unit taken under control (AddUnitUnderControl) joins the list after the heroes (game.gd my_units).
	void AddMember(AEIUnit* Unit);
	void RemoveMember(AEIUnit* Unit);
	// Smoke: the selection's move order (a ground click).
	void SmokeOrderMove(const FVector& Goal, bool bExitClick = false) { OrderMove(Goal, false, bExitClick); }
	// Smoke: a left click at the cursor (press and release), as the mouse.
	void SmokeClick();
	// Remake option "revive" (Game.revive_target, EIRevive.cpp): `Unit` when it
	// is a fallen party member a selected living hero or companion can help up.
	AEIUnit* SelectedReviver(AEIUnit* Body) const;
	// Revive.order's helper on the authority for any player's click (ONE-revive): a fallen party body (the host's
	// party, a guest's hero or follower) and the nearest selected living helper that may help it up.
	static AEIUnit* ReviverFor(AEIUnit* Body, const TArray<TWeakObjectPtr<AEIUnit>>& Selection);
	// game.gd selected[0]: the first unit of Units still there (FirstSelected). A unit click judges against it on every
	// seat: the host's OrderOn for its Selected, the authority's GuestClick for a guest's selection (CL-428).
	static AEIUnit* FirstOf(const TArray<TWeakObjectPtr<AEIUnit>>& Units);
	AEIUnit* ReviveTarget(AEIUnit* Unit) const;
	// Game.order_on's revive (Revive.order): the selected helper nearest to
	// the body walks to it and tends it (AEIUnitAI::OrderRevive).
	static bool StartRevive(AEIUnit* Helper, AEIUnit* Body, bool bRun);
	bool OrderRevive(AEIUnit* Body, bool bRun);
	int32 RevivesOrdered = 0;

	// The ring formation of group moves (session.gd group_offset): slot 0 is
	// the clicked point, ring k holds 6k slots at 1.6k m. Centimetres.
	static FVector2D GroupOffset(int32 Index);
	static int32 FormationChecks;  // PAR-db92669: members whose formation point was tested
	static FVector IssueGroundOrder(AEIUnit& Unit, const FVector& Center, int32 Slot, const ei::controls::Circle& Limit,
		bool bRun, TOptional<int32> SwarmAim = {}, TSharedPtr<struct FEIGroupMove> Group = {});
	// Game.block_refuses: a unit flagged by BlockUnit or a playing say_block
	// line refuses the order (ei::play::blockRefuses; no villages here).
	static bool Obeys(const class AEIUnit* Unit, const char* Order);
	// Game.issue: a unit ordered to attack a foe more than 5 levels above it
	// says "BigAttack" (0xa) before the order.
	static float IssueAttackOrder(AEIUnit& Unit, class AEIUnitAI& AI, AEIUnit& Foe, int32 Aim, bool bRun,
		bool bAck, int32* BigAttackCount = nullptr);
	// F1-F3: on_off.wav, select party member `Index` ("selected") and follow it.
	void SelectMember(int32 Index);
	// The seat primitives of the shared field controls (EIFieldSeat.cpp), on this seat's own units.
	virtual bool SeatKeysBlocked() const override;
	virtual bool SeatFieldLogReady() const override { return true; }  // the field HUD draws its log whenever shown
	virtual void SeatCloseAimWheel() override { FieldCloseAimWheel(); }
	virtual int32 SeatSelectedCount() const override;
	virtual void SeatSelectedStates(TArray<TPair<uint64, bool>>& Out) const override;  // FieldStripCells' (CL-463)
	virtual int32 SeatUnitScience(uint64 Unit) const override;  // FieldStripScienceLevel's (CL-472)
	virtual void SeatSelectedGaits(std::vector<int>& Out) const override;  // FieldPadPageState's (CL-470)
	virtual bool SeatSelectMember(int32 Index, bool bAdd = false) override;
	virtual bool SeatSelectAll(uint64& First, AActor*& FirstBody) override;
	virtual void SeatCameraFollowSelected() override;
	virtual int32 SeatOwnLiving() const override;
	virtual AActor* SeatBirdHero() const override;
	virtual bool SeatSelectFirstOwn() override;
	virtual class AEICameraPawn* SeatCamera() const override;
	virtual void SeatViewSlotUsed(bool bStore) override;
	virtual void SeatClock(int32 Sector) override;
	virtual bool SeatClockMenuUp() const override;
	virtual bool SeatClockAllowed(int32 Sector) const override { return ClockAllowed(Sector); }
	virtual bool SeatClockPermitted(int32 Sector) const override { return true; }  // authority: the host owns its clock
	virtual void SeatApplyClock(int32 Sector) override { ApplyClockSector(Sector); }
	virtual int32 SeatClockDial() const override { return ClockDial(); }
	virtual bool SeatHasSelection() const override { return !Selected.IsEmpty(); }
	virtual bool SeatGaitAllowed(int32 Gait) const override { return CommandAllowed(ei::controls::Command::Gait, Gait); }
	virtual bool SeatAggressionAllowed() const override { return CommandAllowed(ei::controls::Command::Aggression); }
	virtual void SeatApplyGait(int32 Gait) override { ApplyPartyGait(Selected, Gait); }
	virtual int32 SeatSelectionAggression() const override;
	virtual void SeatApplyAggression(bool bOn) override { ApplyPartyAggression(Selected, bOn); }
	virtual bool SeatCasterSpell(uint64 Caster, int32 Slot, FString& Spell) override;
	virtual FString SeatArmedSpell() const override { return PendingBelt.IsEmpty() ? PendingSpell : FString(); }
	virtual void SeatDisarmSpell() override { PendingSpell.Reset(); }
	virtual bool SeatSelfCastState(uint64 Caster, const FString& Spell, bool& bStarted, float& ClipTime, float& ClipLength, bool& bWaiting) override;
	virtual bool SeatCastOnCaster(uint64 Caster) override;
	virtual void SeatUseSpell(int32 Slot, bool bNow) override;
	virtual bool SeatSpellSlot(uint64 Caster, int32 Slot, FString& Spell, bool& bUsable, std::vector<ei::unitview::SpellNeed>& Needs) override;
	virtual bool SeatCastAllowed() const override { return CommandAllowed(ei::controls::Command::Cast); }
	virtual bool SeatMayOrderCaster(uint64 Caster) const override { return Caster != 0; }  // the host's own caster
	virtual bool SeatSpellHasEnemy(uint64 Caster) const override;
	virtual bool SeatCastNow(uint64 Caster, const FString& Spell, bool bOffensive) override;
	virtual void SeatPickSpell(uint64 Caster, const FString& Spell) override;
	AEIUnit* BeltHolder() const;
	virtual int32 SeatPadTargets(TArray<FVector>& At, int32& Current) override;
	virtual void SeatChoosePadTarget(int32 Index, double HeldUntil) override;
	TArray<FPadSoftTarget> PadCycleTargets;  // the list SeatPadTargets gave
	virtual void SeatPadMenu() override;
	virtual void SeatPadTogglePointer() override;
	virtual int32 SeatPadViewMode() const override { return DirectMode; }
	virtual void SeatPadView(int32 Mode) override { PadViewRequest = Mode; bPadViewChosen = true; }
	virtual void SeatCancelDirectInput() override { CancelDirectInput(); }
	virtual void SeatPadStopSteering() override { GamepadStopSteering(); }
	virtual void SeatUpdatePadTarget(const FVector& GroundDir) override { UpdatePadTarget(GroundDir); }
	virtual bool SeatPadUnits(uint64 Leader, FVector& LeaderAt, TArray<FEISeatPadUnit>& Out) const override;
	virtual bool SeatPadPendingTargetOk(const FEISeatPadUnit& Unit) const override;
	virtual bool SeatPadPointerOn() const override { return GamepadPointer(); }
	virtual void SeatPadPointerClick() override;
	virtual TArray<FKey> SeatAimKeys(int32 I) const override { return I >= 0 && I < 6 ? AimKeys[I] : TArray<FKey>(); }
	virtual bool SeatAimWheelShown() const override { return bAimWheelOpen; }
	virtual bool SeatFieldOpen() const override;
	virtual bool SeatDirectAimKeys(TArray<FKey>& Keys) const override;
	virtual void SeatOpenAimWheel(bool bDirectView) override { OpenAimWheel(); }
	virtual bool SeatAimWheelPointer(float& X, float& Y) const override { return CursorPosition(X, Y); }
	virtual void SeatReleaseMouseLook() override { SetDirectMouseLook(false); }
	virtual ei::enemybars::InputUse* SeatInputUse() override { return &DeviceInput; }
	// Transport: the record is fed by the input observer as the input comes (RecordInputDeviceKey / Mouse); a read
	// brings nothing in (CL-440).
	virtual void SeatRefreshInputUse() override {}
	virtual void SeatAimWheelOpened() override;
	virtual void SeatAimWheelClosed() override;
	virtual bool SeatAimKeysBlocked() const override { return FieldInputBlocked(); }
	virtual bool SeatBeltAllowed() const override { return CommandAllowed(ei::controls::Command::Use); }
	virtual bool SeatBeltHasEnemy(uint64 Holder) const override;
	virtual bool SeatBeltUseNow(uint64 Holder, const FString& Item, bool bOffensive, int32 Slot = INDEX_NONE) override;
	virtual bool SeatBeltArmed(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot = INDEX_NONE) const override;
	virtual void SeatArmBelt(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot = INDEX_NONE) override;
	virtual int32 SeatLeaderGait() const override;
	virtual void SeatUseBelt(int32 Slot, bool bNow) override;
	virtual bool SeatVillage() const override;
	virtual bool SeatTutorialCovered() const override;
	virtual bool SeatMenusOver() const override;
	virtual void SeatOwnUnitStates(TArray<TPair<uint64, bool>>& Out) const override;
	virtual bool SeatLeaveBoxMayShow() const override;
	virtual class SEIMessageBox* SeatLeaveBox() override;
	virtual void SeatLeaveBoxOpened() override;
	virtual void SeatLeaveAnswered(int32 Exit, bool bYes, bool bAsked) override;
	virtual void SeatPadFeedback(TArray<TPair<uint64, bool>>& Party, uint64& Leader, float& Health, float& MaxHealth, int32& Level) const override;
	virtual void SeatOwnLivingUnits(TArray<uint64>& Out) const override;
	virtual AActor* SeatOwnBody(uint64 Unit) const override;
	virtual void SeatOwnSelectedLiving(TArray<uint64>& Out) const override;
	virtual void SeatSelectOnlySaid(uint64 Unit) override;
	virtual bool SeatUnitFeet(uint64 Unit, FVector& Out) const override;
	virtual void SeatClearPadTarget() override { PadTarget = FPadSoftTarget(); }
	virtual bool SeatQuickAllowed(bool bSave) const override;
	virtual bool SeatCanManageGame() const override { return true; }
	virtual void SeatCloseEsc() override;
	virtual void SeatOpenPlayers() override;
	virtual void SeatOpenSaveLoad(bool bSave) override;
	virtual void SeatEscCovered(bool bCovered) override;
	virtual class SEIMessageBox* SeatEscBox() override;
	virtual void SeatQuitConfirmed() override;
	virtual void SeatEscNotPorted() override;
	// CL-379: the host's Esc menu lives on its game mode, which names what its game allows, records the presses for its
	// smoke runs, holds the world's pause (authority) and adds its Save / Load screen.
	virtual bool SeatEscSlots(struct FEIEscSeatSlots& Out) override;
	virtual bool SeatEscCampaignAllows(bool bSave) const override;
	virtual void SeatEscPressed(const FString& Action) override;
	virtual void SeatEscPause(bool bOn) override;
	virtual void SeatEscBuilt() override;
	virtual void SeatEscShown() override;
	virtual bool SeatPadAimSource(AActor*& Caster, FString& Spell, TOptional<FVector>& Target) const override;
	AEIUnit* PartyUnitById(uint64 Id) const;
	virtual bool SeatLeverTipReady() const override;
	virtual bool SeatChoiceArmed() const override;
	virtual bool SeatPendingFriendly() const override;
	virtual bool SeatSelfCastOk() const override;
	virtual FEISeatHintTarget SeatDirectHintTarget() const override;
	virtual FEISeatClick SeatPadClick() const override;
	virtual bool SeatDirectPointer() const override { return bDirectPointer; }
	virtual const TMap<FString, TArray<FKey>>* SeatDirectBindings() const override { return &DirectKeys; }
	virtual bool SeatDirectCombatAction() const override;
	virtual void SeatSetDirectPointer(bool bOn) override { bDirectPointer = bOn; bDirectPointerSeen |= bOn; }
	virtual void SeatCancelFieldGesture() override { FieldGesture.cancel(); }
	// This seat's direct control primitives (CL-358, CL-359; EIDirectControl.cpp, EIDirectGuide.cpp).
	virtual bool SeatDirectDriving() const override { return DirectUnit.IsValid(); }
	virtual bool SeatDirectWaitNeutral() const override { return bDirectWaitNeutral; }
	virtual bool SeatDirectLeaderBlocked() const override;
	virtual bool SeatDirectSource(EIUnitView::Presentation& Out, float& Heading) const override;
	virtual AActor* SeatDirectBody(uint64 Leader) const override;
	// FieldCoverDirect's and FieldDirectPaused's host primitives (CL-451).
	virtual void SeatStopDirectMove() override { StopDirectMove(); }
	virtual void SeatDirectHoldNeutral() override;
	// FieldDirectTake's and FieldDirectRelease's host primitives (CL-336): its own unit under direct control.
	virtual uint64 SeatDirectHeld() const override;
	virtual AActor* SeatDirectHeldBody() const override;
	virtual void SeatDirectHold(uint64 Leader, AActor* Body, float Heading, float Tilt) override;
	virtual float SeatDirectTiltNow() const override { return DirectTilt; }
	virtual void SeatDirectLetGo() override;
	virtual void SeatDirectFollow(uint64 Leader, AActor* Body) override;
	virtual bool SeatAimWheelPause() const override { return bAimWheelOpen && bAimWheelHoldsPause; }
	// FieldClickRefused's host primitive (CL-465): its screens over the field (the aim wheel is the shared rule's).
	virtual bool SeatClicksCovered() const override { return FieldScreenUp(); }
	// FieldCancelPress's host primitive (CL-334): the authority's game over and ending hold its menu (a co-op defeat
	// is not modal, GameOverBlocksField).
	virtual bool SeatEscMenuBlocked() const override;
	// FieldFaceClick's host primitives (CL-335).
	virtual bool SeatPortraitArmed() const override { return HasPortraitTarget(); }
	virtual void SeatCastPortrait(uint64 Unit, AActor* Body) override;
	virtual bool SeatFollowFace(uint64 Unit, AActor* Body) override;
	virtual void SeatSelectFace(uint64 Unit, AActor* Body) override;
	// FieldControlGuide's primitives (CL-430; EIDirectGuide.cpp). The authority's own script hold is the leader's.
	virtual bool SeatDirectLeaderHeld() override { return SeatDirectLeaderBlocked(); }
	virtual bool SeatGuideFollowMarker() override;
	virtual bool SeatPendingAimOk(AActor* Body, const FVector* Ground) override;
	virtual bool SeatDirectHostile(AActor* Body) override;
	virtual AActor* SeatDirectMelee(const EIUnitView::Presentation& Source, const FVector& Direction) override;
	virtual bool SeatInteractUnitAt(const FVector2D& At, uint64 Skip, FEISeatInteractUnit& Out) const override;
	virtual void SeatShownLoot(TArray<FEISeatInteractUnit>& Out) const override;
	virtual bool SeatDirectInteractStop() override;
	virtual bool SeatInteractUnit(uint64 Unit, AActor* Body) override;
	virtual bool SeatInteractLever(AEILever& Lever) override;
	virtual bool SeatInteractExit(int32 Exit, const FVector& At) override;
	virtual void SeatDirectCastSelf() override { DirectCastSelf(); }
	virtual void SeatCastPendingOn(uint64 Unit) override;  // FieldPadCastSelf's (CL-354)
	virtual int64 SeatLocalPlayer() const override { return 0; }  // the host is player 0 (CL-471)
	virtual bool SeatScienceVictim(uint64 Unit, const AActor* Body) const override;  // FieldScienceOn's (CL-343)
	virtual void SeatStealOn(uint64 Unit, AActor* Body, bool bDouble) override;
	virtual void SeatScienceLever(class AEILever& Lever, bool bDouble) override;
	virtual bool SeatPadHasTarget() const override;
	virtual bool SeatFieldPaused() const override { return IsPaused(); }
	virtual bool SeatPointerOnUnit() const override;
	virtual bool SeatFieldSession() const override { return true; }  // the authority's field is the session's (CL-426)
	virtual bool SeatHoverPersona(int64& ScriptId) const override;
	virtual bool SeatLeverSkill(uint64 Unit, float& Out) const override;
	virtual void SeatLeverQuestIds(TArray<int32>& Out) const override;
	virtual void SeatOpenQuests() override;
	virtual void SeatQuick(bool bSave) override;
	virtual void SeatToggleCamp() override;
	virtual bool SeatHasPendingChoice() const override;
	virtual void SeatCancelPendingChoice() override;
	virtual bool SeatExamining() const override;
	virtual void SeatEndExamination() override;
	virtual bool SeatPadTargetShown(FEISeatPadMark& Out) const override;
	virtual uint64 SeatExaminedUnit() const override;
	virtual void SeatExamineUnit(uint64 Unit, AActor* Body) override;
	virtual void SeatStopSelection() override;
	virtual bool SeatPadCastPick(const FVector* Point) override;
	virtual void SeatPadFollowTarget() override;
	virtual void SeatPadScienceTarget() override;
	virtual void SeatPadClickTarget() override;
	virtual void SeatRingAim(int32 Part) override;
	virtual void SeatRingClick(bool bAdd) override;
	virtual void SeatRingForced() override;
	virtual bool SeatRingLeaderIsHero() const override;
	virtual void SeatRingSteal() override;
	virtual void SeatRingFollow() override;
	virtual void SeatRingToPadTarget() override;
	virtual void SeatRingLever() override;
	virtual void SeatRingGround(int32 Kind) override;
	// The host's parts of the seats' pad forced order, ring opening and ring facts (CL-444, CL-445, CL-446).
	virtual void SeatPadForcedOn(bool bAlt, uint64 Unit, AActor* Body, const FVector* Ground, int32 Aim) override;
	virtual bool SeatPadTargetAt(float X, float Y) override;
	virtual FVector SeatPadAhead(const FVector& GroundDir) override { return PadAhead(GroundDir); }
	virtual void SeatRingTakeTarget(const FVector& Ground) override { PadRingTarget = PadTarget; PadRingGround = Ground; }
	virtual bool SeatRingUnit(FEISeatRingUnit& Out) const override;
	virtual bool SeatRingHasLever() const override { return PadRingTarget.Lever.IsValid(); }
	// The host's parts of the seats' pad pages and world labels (CL-457, CL-458).
	virtual bool SeatPadLeaderSpells(uint64 Leader, std::vector<ei::unitview::KnownSpell>& Out) const override;
	virtual bool SeatPadEquipment(uint64 Leader, bool bWeapons, TSharedPtr<const FEIEquipmentView>& Out, FString& Belt) const override;
	virtual bool SeatPadInventoryReady() const override { return true; }  // the host's bag is its own
	virtual bool SeatNetworkGame() const override;
	virtual void SeatLabelEyes(TArray<FEISeatLabelEye>& Out) const override;
	virtual void SeatLabelUnits(uint64 Leader, TArray<FEISeatLabelUnit>& Out) const override;
	virtual bool SeatLabelFog() const override;
	virtual bool SeatLabelExitOpen(int32 Exit) const override;
	// Smoke: "selected" and "BigAttack" acknowledgements.
	int32 SelectAcks = 0, BigAttackAcks = 0;

	// Move marker for the HUD: the last order's ground point and its age.
	// OrderMarks: the path dots and the target's mark of an order (option show_path).
	void IssueFollowOrder(AEIUnit* Unit, AEIUnit* Leader, bool bFeedback, int64 CommandOwner = 0);
	void ShowOrderMarks(AEIUnit* Unit, const FVector& At, int32 Mode, float ReachCm, int64 CommandOwner = 0, const FString& Spell = FString(),
		bool bSpellOnUnit = false);
	bool ApplyLeverSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Actors, class AEILever* Lever, bool bRun, int64 CommandOwner);
	// Game.order_on's orders on the authority for any player's click (CL-346: the host's OrderOn and the authority's
	// GuestClick each had a switch): CommandOwner 0 the host's own click, else that guest's, with that player's selection (judged
	// against its first, CL-428), the unit that talks for it and its pointer's ground and lever. The order applied:
	// None when nothing was (a seat's own select and village walk are never the authority's).
	ei::controls::Order ApplyClickOrder(int64 CommandOwner, AEIUnit* Hero, const TArray<TWeakObjectPtr<AEIUnit>>& Selection, AEIUnit* Clicked,
		bool bAdd, bool bDouble, const FVector* Ground, class AEILever* Lever);
	int32 ApplyGroundSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Units, const FVector& Goal, bool bRun, bool bExitClick,
		TOptional<int32> SwarmAim, int64 CommandOwner);
	void ApplyTargetSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Units, AEIUnit* Clicked, ei::controls::Order Order,
		bool bRun, int32 Aim, int64 CommandOwner);
	bool LastOrder(FVector& OutPoint, float& OutAge) const;

	// R (keyboard.ini "swarm", the HUD dial's inner disc): the selection
	// becomes Defensive when all of it is Aggressive, else Aggressive.
	void ToggleAggression();
	bool OrderStealBy(AEIUnit* Thief, AEIUnit* Target, bool bDouble);  // Session "steal" with its checks and ack
	// Session "steal" on the authority for any player (the click, the pad ring, a guest's order; ONE-steal): a living
	// unit not of the players, not the thief, not hidden; the command allowed; a thief not held by a script; the
	// approach (a double order stands up first) and the order's acknowledgement.
	static bool StealOrder(AEIUnit* Thief, AEIUnit* Target, bool bDouble);
	// The forced ground click: the selection's swarm move round Goal.
	void OrderSwarm(const FVector& Goal, bool bRun, int32 Aim);
	void SetSelectionGait(int32 Gait);
    static void ApplyPartyGait(const TArray<TWeakObjectPtr<AEIUnit>>& Units, int32 Gait);
    static void ApplyPartyAggression(const TArray<TWeakObjectPtr<AEIUnit>>& Units, bool bAggressive);
    static TArray<FKey> DirectBinding(const FString& Action);
	// D-pad down held: sneak, or walk again while sneaking (GameHUD.set_move_mode).
	void ToggleSneak();
	// Game.set_speed (the clock dial's sectors, Space / numpad - / +): 0 toggles the
	// pause; 1 normal; 2 accelerated, a 27 ms logic tick for 55 ms (the
	// world's time dilation 55 / 27). The clock sound either way. The one request every seat makes (FieldClock, CL-355).
	void SetClockSector(int32 Sector);
	// Session.set_coop_clock / Game.set_speed on the authority, the host's own dial and a guest's alike (ONE-clock):
	// the clock switch, the village / route-map rule and a film's hold; then the change itself. The requesting seat
	// keeps its own menu check and click.
	bool ClockAllowed(int32 Sector) const;
	// The clock dial's shown sector, 0 paused, 1 normal, 2 fast: the host's dial and each guest's view (CL-355).
	int32 ClockDial() const { return IsPaused() ? 0 : 1 + GameSpeed; }
	void ApplyClockSector(int32 Sector);
	int32 GameSpeed = 0;  // 0 normal, 1 accelerated
	// SpellSlots.use (keyboard.ini spell1-8: keys 1-8, or a press on the HUD's
	// spell column): the first selected hero's spell Slot. One it cannot use
	// gives nomagic.wav and a log line. bNow (Ctrl or Alt with the key, a
	// double click) casts at once: an offensive spell at the nearest hostile
	// unit the party sees (none: nomagic.wav), another on the caster. Else
	// click.wav and the spell is picked (picked again: put back); the next left
	// click casts it (CastOn), a right click or Esc puts it back.
	void UseSpell(int32 Slot, bool bNow);
	// Game.cast_on: the picked spell by its hero, a unit spell on a living unit,
	// a point spell at the unit or the ground point; false when refused.
	bool CastOn(class AEIUnit* Clicked, const FVector* Ground, bool bPreviewOnly = false, bool bInPlace = false);
	// The first selected unit when it is a living party hero.
	class AEIUnit* SpellCaster() const;
	FString PendingSpell;  // Game.pending_spell
	// BeltStrip.use: belt cell Slot of the first selected hero. bNow (Ctrl / Alt
	// with the key, a double click) uses it at once (Session "use": an offensive
	// spell at the nearest hostile unit the party sees, none: nomagic.wav and
	// the item kept; anything else on the holder); else a wand or potion with a
	// spell is picked (Game.begin_belt; the same item again puts it back) and
	// the next click casts it (CastOn), the item used up as the cast starts.
	void UseBelt(int32 Slot, bool bNow);
	// The picked belt item and its holder ("" for none).
	FString PendingBelt;
	int32 PendingBeltSlot = INDEX_NONE;  // AUD-b4c1ab1: its belt cell
	TWeakObjectPtr<class AEIUnit> PendingBeltUnit;
	int32 BeltCasts = 0;
	// Session.belt_enemy: the nearest living unit the party sees that is hostile to the caster.
	static bool IsVisibleEnemy(const AEIUnit& Candidate, const AEIUnit& Caster);
	static class AEIUnit* NearestEnemy(class AEIUnit* Caster);
	int32 SpellPicks = 0, SpellCasts = 0;
	// Remake option aim_press_once (Game.touch_aim, _key_action cs_*): aim key
	// I pressed arms that aim until the next click (the same key disarms it,
	// another switches; a right click or Esc cancels it). ArmedAim: -1 none.
	void AimKeyPressed(int32 I);
	// ArmedAim, TouchForce, WheelAim and CancelTouchTarget are the seats' shared ones (AEICampaignViewController).
	bool IsAimWheelOpen() const { return bAimWheelOpen; }
	void AimWheelFields(FJsonObject& J) const;
	int32 AimNow() const { return HeldAim(); }
	// FieldScreenUp's host primitives (CL-329): its leave box, zone objectives (pending or shown), death notice, travel
	// map and the ending's stages.
	virtual bool SeatLeaveBoxUp() const override { return IsLeaveBoxUp(); }
	virtual bool SeatObjectivesUp() const override;
	virtual bool SeatNoticeUp() const override;
	virtual bool SeatMapUp() const override;
	virtual bool SeatEndingUp() const override;
	virtual bool SeatGameOverUp() const override;
	FString ClockLog;  // -EIPlayClockSave
	void VillageLimitSmoke();  // -EIPlayVillageLimit
	FString VillageLimitLog;
	bool PanelOverField() const;
	// GameHUD.blocks_camera: every seat's FieldCameraBlocked (CL-496).
	bool CameraInputBlocked() const { return FieldCameraBlocked(); }
	// Session.command_allowed in this zone.
	bool CommandAllowed(ei::controls::Command Command, int32 Gait = 2, bool bSwarm = false) const;
	// Game.has_portrait_target / cast_portrait: an armed spell, belt item or
	// Follow takes a party face as its target; the selection stays.
	bool HasPortraitTarget() const { return StripFollowOn() || !PendingSpell.IsEmpty(); }
	bool CastPortrait(AEIUnit* Unit);
	bool PortraitTargetValid(AEIUnit* Unit);
	// Game.pick_lever: the usable lever under a screen point, with the 40 pixel assist.
	class AEILever* PickLever(float X, float Y) const;
	// Session.lever_requirement under the pointer: its name, then "Requires N ..." (Game.world_tooltip).
	bool LeverTip(TArray<FString>& OutLines) const;
	// Session._exit_at / open_exit_at for a world point; -1 none.
	int32 ExitAtPoint(const FVector& At) const;
	int32 OpenExitAt(const FVector& At) const;
	// Session.village_move_limit (EI metres, r 0: none).
	ei::controls::Circle VillageLimit() const;
	ei::controls::Circle MoveOrderLimit(const FVector& Goal, bool bExitClick) const;
	// Game._box_select: the living own units whose body meets the frame.
	AEIUnit* BoxSelect(const FVector2D& A, const FVector2D& B, bool bAdd);  // the first own unit inside, or null
	// Game._spell_shortcut: keys 1-8, with the double tap on a friendly spell.
	bool IsLeaveBoxUp() const;
	// PAR-acd7acc: the exit a move order armed (ExitWatch.armed, -1 none), which a save keeps; a load arms it again
	// so the leave box opens when the party arrives (ei-rebuild ui_battle.cpp exitPending / pendingExit).
	int32 ArmedExit() const { return ExitState.armed; }
	void RestoreArmedExit(int32 Exit) { ExitState.armed = Exit; }
	// The campaign driver: the leave box's check or cross (GameHUD._leave_box), the whole party selected.
	void AnswerLeaveBox(bool bYes);
	void SelectAllParty();
	void ControlsFields(class FJsonObject& J) const;

protected:
	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaTime) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	// EIPlayerControls.cpp: the click rules (Game.order_on, _forced_click), the
	// zone exits (Session._check_exits) and the clock across zones.
	// bPointer false: order_on(u, add) with no pointer (p null), as the direct views' interact: no lever or
	// ground is picked under the cursor, and a living unit's move goes to the unit.
	void OrderOn(AEIUnit* Clicked, bool bAdd, bool bDouble, bool bPointer = true);
	// FieldOrderOn's host primitives (CL-338).
	virtual void SeatClickFacts(uint64 Unit, AActor* Body, ei::controls::Click& C) override;
	virtual bool SeatPointerGround(FVector& Out) override { return GroundUnderCursor(Out); }
	virtual class AEILever* SeatPointerLever() override;
	virtual bool SeatClickOrder(uint64 Unit, AActor* Body, bool bAdd, bool bDouble, const FVector* Ground, class AEILever* Lever) override;
	virtual bool SeatUseLever(class AEILever& Lever, bool bRun) override;
	virtual bool SeatGroundMove(const FVector& To, bool bRun) override;
	virtual void SeatVillageMove(uint64 Leader, const FVector& Goal, bool bRun) override;
	virtual bool SeatSelectClicked(uint64 Unit, AActor* Body, bool bAdd) override;
	virtual void SeatSaySelected(uint64 Unit, AActor* Body) override;
	void ForcedClick(ei::controls::Forced Mode, AEIUnit* Clicked, bool bDouble);
	// FieldWorldClick's host primitives (CL-494).
	virtual bool SeatClickDouble() override { return ClickIsDouble(); }
	virtual void SeatFieldUnit(FEIForcedTarget& Out) const override;
	virtual bool SeatBeltPicked() const override { return !PendingBelt.IsEmpty(); }
	virtual void SeatFollowClick(const FEIForcedTarget& On) override;
	virtual void SeatFollowLeader(uint64 Leader) override;
	virtual void SeatCastClick(const FEIForcedTarget& On, const FVector* Ground) override;
	virtual bool SeatBoxSelect(const FVector2D& A, const FVector2D& B, bool bAdd, uint64& First, AActor*& FirstBody) override;
	// FieldForcedOn's host primitives (CL-333): its own orders.
	virtual void SeatForcedMove(const FVector& To, bool bRun, bool bGround) override { OrderMove(To, bRun, bGround); }
	virtual void SeatForcedAttack(const FEIForcedTarget& On, bool bRun, int32 Aim) override;
	virtual void SeatForcedSwarm(const FVector& To, bool bRun, int32 Aim) override { OrderSwarm(To, bRun, Aim); }
	void FollowOn(AEIUnit* Clicked);
	// bPointer false: the pad's target, no lever picked under the cursor (Lever is the target's instead).
	void OrderLeverUse(class AEILever* Lever, bool bRun, bool bFirstOnly);
	AEIUnit* LeverOperator(const TArray<TWeakObjectPtr<AEIUnit>>& Selection, class AEILever* Lever) const;
public:
	// Session._double_stand: a double-clicked order stands a low unit that is out of reach first. Every order that
	// takes the flag calls it, the revival's too (AUD-343a34e).
	static void DoubleStand(AEIUnit* Unit, bool bRun, const FVector& At, float ReachCm);
private:
	bool ClickIsDouble();
	bool HasSelection() const;
	AEIUnit* FirstSelected() const;
	bool ProjectBox(const FBox& Box, ei::controls::ScreenRect& Out) const;
	void TickExits(float DeltaTime);

	void ReleaseLeaveBox();
	void NoteMoveOrder(const FVector& At, bool bHasUnits, bool bExitClick);
	bool CampaignField() const;
	void SyncClock();
	void ControlsSmoke();
	ei::controls::ExitWatch ExitState;
	float ExitCheckIn = 0.0f;
	TSharedPtr<class SEIMessageBox> LeaveBox;
	TStrongObjectPtr<class UTexture2D> LeaveBoxTexture;
	bool bLeavePausedBefore = false;
	int32 LeaveBoxes = 0, ExitsLeft = 0;
	bool bClockSynced = false;
	bool bDialogueClock = false;  // a conversation was on at the last SyncClock (begin_dialogue_clock's edge)
public:
	int32 DialogueUnpauses = 0;
private:
	float TurnKeys = 0.0f;
	FVector LastMoveGoal = FVector::ZeroVector;
	TSharedPtr<struct FEIControlsProbe> ControlsProbe;
	void RegisterInputDeviceObserver();
	void ReleaseInputDeviceObserver();
	TSharedPtr<class IInputProcessor> InputDeviceObserver;
	ei::enemybars::InputUse DeviceInput;
	FVector2D PendingDeviceMouse = FVector2D::ZeroVector;
	bool TickDirectView(float DeltaTime);
	bool DirectUsable() const;
	void DirectAction(bool bInteract);
	void DirectAttackInput(class AEIUnitAI* AI, AEIUnit* Unit, const FVector& Direction, int32 Aim);
	void CancelDirectInput();
    bool DirectInputPending() const;
	// DirectControl._repeat: a held attack button strikes again 0.2 s after the last strike input, not on each frame
	// (a click of a few frames buffered a second swing, GitHub #176).
	void StopDirectMove();
	void SetDirectMouseLook(bool bOn);
	void DirectSmokeInput();
	void DirectMeleeSmoke();
	void DirectEscapeSmoke();
	void DirectEscapeFields(class FJsonObject& J) const;
	void DirectMusicSmoke();  // GitHub #175
	void DirectMusicFields(class FJsonObject& J) const;
	void StanceAttackSmoke();  // GitHub #118, #120
	void StanceAttackFields(class FJsonObject& J) const;
    void DirectRangedSmoke();
    void DirectRangedFields(class FJsonObject& Json) const;
	void DirectMotionSmoke();
	void DirectMotionFields(class FJsonObject& Json) const;
	TSharedPtr<struct FEIDirectMotionProbe> DirectMotionProbe;
    TSharedPtr<struct FEIDirectRangedProbe> DirectRangedProbe;
	void DirectBufferSmoke(AEIUnit* Unit, AEIUnit* Target, double Now);
	// -EIPlayDirectClick: the left button pressed for 0.15 s, then held for 1.6 s, through the player's input.
	void DirectClickSmoke(AEIUnit* Unit, double Now);
	int32 DirectClickSwings = -1, DirectHoldSwings = -1, DirectClickBase = 0;
	double DirectClickAt = 0.0;
	int32 DirectMeleeStep = 0;
	TWeakObjectPtr<AEIUnit> DirectMeleeVictim;
	FVector DirectMeleeOrigin = FVector::ZeroVector;
	float DirectMeleeDrift = 0.0f;
	int32 DirectMode = 1;
	bool bDirectPointer = false, bDirectWaitNeutral = false;
	bool bDirectCaptured = false;
	float DirectHeading = 0.0f, DirectTilt = -7.0f;
	TWeakObjectPtr<AEIUnit> DirectUnit;
	FPadSoftTarget PadTarget, PadRingTarget;
	FVector PadRingGround = FVector::ZeroVector;
	double PadManualUntil = 0.0;
	int32 PadLastAim = 0;  // pad_field.gd:34 last_aim := 0, the head, on every seat (CL-446)
	void PadPlaceAt(const FVector& World);
	FVector PadAhead(const FVector& GroundDir) const;
	void PadRingEntries(TArray<FString>& Labels, TArray<FString>& Commands, TArray<int32>& Indices, TArray<FPadEntryInfo>* Info, FString& Title) const;
	void UpdateDirectFeedback(float DeltaTime);
	void DirectCastSelf();
	int32 DirectSmokeStep = 0;
	double DirectSmokeAt = -1.0;
	FVector DirectSmokeOrigin = FVector::ZeroVector;
	float DirectWalkDistance = 0.0f;
	float DirectSmokeHeading = 0.0f, DirectLookDegrees = 0.0f;
	float DirectLookSigned = 0.0f, DirectFirstFov = 0.0f, DirectThirdFov = 0.0f;
	bool bDirectPointerSeen = false;
	TSharedPtr<class SEIGameCursor> GameCursor;
	void UpdateGameCursor();
	// FieldCursorKind's host primitives (CL-365, EIGameCursor.cpp) and FieldWikiPointerContext's (CL-364, EIWikiFlow.cpp).
	virtual bool SeatCursorCovered() const override;
	virtual bool SeatFieldGestureActive() const override { return FieldGesture.active; }
	virtual bool SeatCursorFace(float X, float Y, int32 W, int32 H, FEISeatCursorFace& Face) override;
	virtual bool SeatCursorFacts(ei::cursor::FieldHover& F, ei::cursor::FieldProbes& P) override;
	virtual bool SeatWikiPointer(float& X, float& Y) const override { return CursorPosition(X, Y); }
	virtual FString SeatWikiCreature() override;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICoopOneFieldCursorTest;
#endif
	void ReleaseGameCursor();
	void ProbeGameCursor(int32 W, int32 H);
	UInputAction* MakeAction(const TCHAR* Name, int32 ValueType, bool bWhenPaused = false);
	void OnPan(const FInputActionValue& Value);
	void OnZoom(const FInputActionValue& Value);
	void OnTurn(const FInputActionValue& Value);
	void OnClickStart(const FInputActionValue& Value);
	void OnClickEnd(const FInputActionValue& Value);

	bool GroundUnderCursor(FVector& OutPoint) const;
	AEIUnit* UnitUnderCursor() const;
	// The drawn unit at a screen point, Exclude never picked (game.pick_unit: the cursor's, the pad ring's, CL-445).
	AEIUnit* UnitAtScreen(const FVector2D& Pointer, const AEIUnit* Exclude) const;
	void ClearSelection();
	void AddToSelection(AEIUnit* Unit);
	void OrderMove(const FVector& Goal, bool bRun, bool bExitClick = false);
	void OrderGroundSelection(const FVector& Goal, bool bRun, bool bExitClick, TOptional<int32> SwarmAim);

	UPROPERTY(Transient)
	TObjectPtr<UInputMappingContext> Context;
	// The context's mappings as SetupInputComponent builds them (ApplyKeyBindings starts from them).
	TArray<FEnhancedActionKeyMapping> DefaultMappings;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInputAction>> Actions;

	TObjectPtr<UInputAction> PanAction, ZoomAction, TurnAction, ClickAction, FollowAction;
	// While a direct view takes the keys: its bindings' mapping, over the tactical ones.
	UPROPERTY(Transient) TObjectPtr<UInputMappingContext> DirectContext;
	TObjectPtr<UInputAction> DirectBlockAction;
	bool bDirectContextOn = false;
	void SyncDirectContext(bool bOn);
	// The direct keys now, polled.
	TMap<FString, TArray<FKey>> DirectKeys;
	bool DirectHeld(const TCHAR* Action) const;
	bool DirectJustPressed(const TCHAR* Action) const;
	virtual bool SeatDirectKeyPressed(const TCHAR* Action) const override { return DirectJustPressed(Action); }
	float PostureHeld = -1.0f;
	void DirectPosture(float DeltaTime, AEIUnit* Leader);
	void ApplyControlMode();
	TObjectPtr<UInputAction> QuickSaveAction, QuickLoadAction;
	TObjectPtr<UInputAction> GaitActions[4];
	TObjectPtr<UInputAction> ScienceAction;
	TObjectPtr<UInputAction> FollowOrderAction;
	TObjectPtr<UInputAction> AggressionAction;
	TObjectPtr<UInputAction> JournalAction;
	// Game._unhandled_input B: the camp screen (GameHUD.toggle_inventory).
	TObjectPtr<UInputAction> InventoryAction;
	// keyboard.ini w_text1 (L) / w_text2 (K): the message log's modes.
	TObjectPtr<UInputAction> LogActions[2];
	// keyboard.ini w_info1..4 (, . / '): the unit panel's views.
	UPROPERTY(Transient)
	TObjectPtr<UInputAction> InfoActions[4];
	// keyboard.ini w_minimap (M) / camera_norm (N): the minimap's Open / Close and N.
	TObjectPtr<UInputAction> MinimapAction, NorthAction;
	TObjectPtr<UInputAction> JournalPageUpAction, JournalPageDownAction;
	TObjectPtr<UInputAction> ClockActions[3];
	TObjectPtr<UInputAction> ObjectivesAction;

	// Game.held_aim: the first held aim key in AIM_ORDER, else -1.
	int32 HeldAim() const;
	// Ctrl held: the forced order (Game._forced_mode "ctrl").
	bool HeldCtrl() const;
	// F (keyboard.ini "F follow"): SetFollowMode, shared by the seats (AEICampaignViewController).
	TObjectPtr<UInputAction> MemberActions[3];
	// keyboard.ini camera1..4 (F9-F12), select_all (F4) and the remake's WASD
	// layout's weapon1..4 (9, 0, -, =).
	TObjectPtr<UInputAction> ViewActions[4];
	TObjectPtr<UInputAction> WeaponActions[4];
	TObjectPtr<UInputAction> SelectAllAction;
	// keyboard.ini tutorial_script (H): the last tutorial hint (TutorialPanel.show_last).
	TObjectPtr<UInputAction> TutorialAction;
	// Remake only (game.gd's G in a "brief" zone): the village's quest offers.
	TObjectPtr<UInputAction> SideQuestsAction;
	// The polled keys: cs_head, cs_body, cs_lhand, cs_rhand, cs_lleg, cs_rleg (AIM_ORDER); the zoom keys.
	TArray<FKey> AimKeys[6], ZoomInKeys, ZoomOutKeys;
	// TouchActions: the phone's menu and aim buttons (EITouchActions.h), null without touch controls.
	TSharedPtr<class SEITouchActions> TouchActions;
	// The wheel, its open flag, its opens and the placed pointer are the seats' shared ones (AEICampaignViewController).
	bool bAimWheelDirect = false, bAimWheelHoldsPause = false, bAimWheelPausedBefore = false;
	int32 AimWheelStep = 0;
	double AimWheelSmokeAt = 0.0, AimWheelOrderBefore = 0.0;
	FString AimWheelLog;
	void OpenAimWheel();
	void FinishAimWheel();
	void RemoveAimWheel();
	void AimWheelSmoke();
	// GameUnit._outside_village_move for the steering views, with their corridor to an open exit.
	bool OnVillageExitPath(const FVector& At) const;
public:
	// GameUnit._outside_village_move for a direct step (a guest's steering too).
	FVector2D VillageSteering(AEIUnit& Unit, const FVector& Direction, float DeltaTime) const;
	bool OutsideVillageStep(const FVector& From, const FVector& To) const;
private:
	FVector VillageSteerGoal(const FVector& Goal) const;
	bool NoteTacticalVillageMove(const FVector& Goal);
	bool HasTacticalVillageExitIntent(const AEIUnit* Leader) const;
	TObjectPtr<UInputAction> SpellActions[8];
	TObjectPtr<UInputAction> BeltActions[4];

	TArray<TWeakObjectPtr<AEIUnit>> Selected;
	TArray<TWeakObjectPtr<AEIUnit>> Party;
	FVector2D PanInput = FVector2D::ZeroVector, PadMoveInput = FVector2D::ZeroVector;
 bool bGamepadPointer=false,bPadTogglePointer=false;
 int32 PadViewRequest=-1;
 // The request is the player's chord (switch_view), not Auto following the device: it is saved as control_mode.
 bool bPadViewChosen=false;
 ei::pad::WalkGesture<TWeakObjectPtr<AEIUnit>> PadWalk;
 uint32 PadMoveOrderSerial=0;
 bool bPadWalkingToVillageExit=false;
	mutable ei::controls::FieldGesture FieldGesture;
	FVector2D LastMouse = FVector2D::ZeroVector;
	bool bDialClick = false;  // the press went to a HUD dial
	bool bHaveLastMouse = false;
	FVector OrderPoint = FVector::ZeroVector;
	double OrderTime = -100.0;
};
