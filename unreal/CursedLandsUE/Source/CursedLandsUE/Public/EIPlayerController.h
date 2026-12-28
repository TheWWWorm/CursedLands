#pragma once

#include "CoreMinimal.h"
#include "EICampaignViewController.h"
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
	friend class FEICoopOneClickRefusedTest;  // CL-465: FieldPress, FieldGesture
	friend struct FEICoopOnePadSeats;  // CL-429, CL-431: the selection
	friend struct FEICoopOnePageSeats;  // CL-457, CL-458: the selection
	friend class FEICoopOneEnemyBarDirectTest;  // CL-449: DirectMode
	friend class FEILeverOperatorTest;  // GPA-controls-13: LeverOperator
#endif
	// The living or dead unit under the cursor (the unit panel, game.pick_hover).
	AEIUnit* HoveredUnit() const { return UnitUnderCursor(); }
	bool DirectAiming() const;
	bool DirectSelected() const { return FieldDirectView(); }  // direct_control.gd active(), as every seat (CL-361)
	// Mouse look (first/third person without Tab's pointer): the crosshair at the screen centre is the pointer
	// (Game.world_tooltip, UnitPanel's pick), the leader is never picked, the HUD gets no hover.
	bool MouseLook() const { return FieldMouseLook(); }  // the seats' one rule (CL-425)
	// DirectControl._feedback and the reticle's hit ticks: the seats' one FieldControlGuide (CL-430).
	// interaction_hint: "E: Loot — Wolf", false when there is nothing to act on.
	bool DirectInteractionHint(FString& Text, bool& bEnabled) const;
	struct FEIDirectHint DirectHint() const;
	FString DirectKeyLabel(const TCHAR* Action) const;
	void SmokeLookPitch(float Pitch) { DirectTilt = Pitch; }
	void StripFollow();
	void StripScience();
	AEIUnit* DirectLeader() const;
	AEICameraPawn* CameraPawn() const;
	// The unit the reticle's bar names along the view: the spell picker's own target (EIDirectAim::PickSpellTarget),
	// so a hidden, fogged or dead body in the way neither takes the bar nor hides the target behind it (AUD-faa86bb).
	static AEIUnit* AimedBarUnit(AEIUnit& Actor, const FVector& Eye, const FVector& Direction);
 // Native gamepad adapter; normal order, selection and combat paths remain authoritative.
 // Held zones have a world and an AI for the unit, but no local controller.
 static bool IssuePadWalk(AEIUnit* Leader, const FVector& Direction, FVector& Goal);
 static bool ApplyPadOrder(const UWorld* World, AEIUnit* Leader, const ei::coop::Command& Command, FVector& Goal);
 static void StopPadWalk(AEIUnit* Unit);
 // PadWheel's entry beyond its label: a short caption, its tip, greyed, the "on" arc, its own angle (-1 spaced).
 // Gait: HudDial.gait_icon's figure (0 crawl .. 3 run); Item: the item whose model the cell shows (ItemView).
 // PadField.world_info (L3 held) and WorldLabels.entries for either seat's HUD: the seats' one FieldPadWorldLabels
 // (CL-458) for the seat that owns it.
 using FPadWorldLabel = FEIPadWorldLabel;
 static void PadWorldLabels(APlayerController& Owner, TArray<FPadWorldLabel>& Out);
 static int32 NextPadView(int32 Current, bool Tactical, int32& LastPerspective);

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
	// keyboard.ini select_all (case 0x3a): on_off.wav, every living party member selected.
	void SelectAll();
	AEIPlayerController();
	// The HUD's hover point in viewport pixels: a smoke's placed point while
	// set (a window larger than the desktop cannot hold the real cursor
	// there, so 3840 x 2160 captures need it), else the mouse.
	void CursorFields(class FJsonObject& J) const;
	void ProbeGameCursor(int32 W, int32 H);

	const TArray<TWeakObjectPtr<AEIUnit>>& Selection() const { return Selected; }
	const TArray<TWeakObjectPtr<AEIUnit>>& PartyUnits() const { return Party; }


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
	AEIUnit* ReviverFor(AEIUnit* Body, const TArray<TWeakObjectPtr<AEIUnit>>& Selection, int64 CommandOwner) const;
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
	virtual FEISeatCharacter SeatCharacter(uint64 Unit) const override;  // FieldStripScienceLevel's (CL-472)
	virtual uint64 SeatHeroKey() const override;
	virtual void RefreshHUD() override;
	virtual void SeatWriteSelection(const std::vector<uint64>& Units) override;
	virtual class AEICameraPawn* SeatCamera() const override;
	virtual bool SeatClockEnabled() const override;
	virtual int32 SeatClockMask() const override;
	virtual void SeatApplyClock(int32 Sector) override { ApplyClockSector(Sector); }
	virtual int32 SeatClockDial() const override { return ClockDial(); }
	virtual void SeatApplyGait(const TArray<uint64>& Units, int32 Gait) override { ApplyPartyGait(ResolveActors(Units), Gait); }
	virtual void SeatApplyAggression(const TArray<uint64>& Units, bool bOn) override { ApplyPartyAggression(ResolveActors(Units), bOn); }
	virtual uint64 SeatQuickEnemy(uint64 Caster) override;
	FString PendingSpell;
	virtual bool SeatStoreSpell(uint64 Caster, const FString& Spell) override { PendingSpell = Spell; return true; }
	virtual FString SeatPendingSpell() const override { return PendingSpell; }
	virtual void SeatDisarmSpell() override { PendingSpell.Reset(); }
	virtual bool SeatAimPending(uint64 Target, const FVector* Ground, bool bPreviewOnly) override;
	AEIUnit* BeltHolder() const;
	// CL-995: the host's reads of its units (ReadUnit, EICoopCommand::UnitFacts) and its unit keys (GetUniqueID).
	virtual void SeatVisitUnits(FEISeatUnitVisitor Visit) const override;
	virtual void SeatUnitDetails(const FEISeatUnitRef& Ref, FEISeatUnit& Out) const override;
	virtual bool SeatHostileTo(uint64 Against, uint64 Unit) const override;
	static AEIUnit* UnitByKey(uint64 Key);
	static uint64 KeyOf(const AEIUnit* Unit);
	FEISeatUnitRef LocalUnitRef(AEIUnit* Unit) const;
	virtual FEISeatUnitRef SeatUnitRef(uint64 Unit) const override;
	virtual bool SeatBeltUseNow(uint64 Holder, const FString& Item, int32 Slot, bool bInPlace) override;
	virtual FEISeatBeltChoice SeatBeltIdentity() const override;
	virtual void SeatArmBelt(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot = INDEX_NONE) override;
	virtual bool SeatVillage() const override;
	virtual bool SeatWorldLoaded() const override;
	virtual void SeatRoster(FEISeatRoster& Out) const override;
	virtual void SeatSelectedKeys(std::vector<uint64>& Out) const override;
	virtual const ei::unitview::Record* SeatMemberView(uint64 Unit, ei::unitview::Record& Local, EEISeatView Fields) const override;
	virtual const FEICoopPanelDetails* SeatPanelDetails(uint64 Unit, FEICoopPanelDetails& Local) override;
	virtual bool HUDPanelDetailsSupported() const override { return true; }
	bool ScreenHoldsPause() const { return LeavePause.bClaimed || AimWheelPause.bClaimed; }
	void YieldScreenPause() { LeavePause.Yield(); AimWheelPause.Yield(); }
	virtual void SeatLeaveBoxOpened() override;
	virtual void SeatLeaveAnswered(int32 Exit, bool bYes, bool bAsked) override;
	virtual AActor* SeatMemberBody(uint64 Unit) const override;
	virtual FEIQuickFacts SeatQuickFacts() const override;
	virtual bool SeatCanManageGame() const override { return true; }
	// CL-379: the host's Esc menu lives on its game mode, which names what its game allows, records the presses for its
	// smoke runs, holds the world's pause (authority) and adds its Save / Load screen.
	virtual bool SeatScreens(struct FEISeatScreens& Out) override;
	AEIUnit* PartyUnitById(uint64 Id) const;
	// This seat's direct control primitives (CL-358, CL-359; EIDirectControl.cpp, EIDirectGuide.cpp).
	// FieldCoverDirect's and FieldDirectPaused's host primitives (CL-451).
	virtual bool SeatSendDirect(const FEIDirectOrder& Order, float DeltaSeconds) override;
	// FieldDirectTake's and FieldDirectRelease's host primitives (CL-336): its own unit under direct control.
	virtual uint64 SeatDirectHeld() const override;
	virtual void SeatBindDirect(uint64 Leader, AActor* Body) override;
	// FieldClickRefused's host primitive (CL-465): its screens over the field (the aim wheel is the shared rule's).
	// FieldFaceClick's host primitives (CL-335).
	virtual uint64 SeatUnitKey(const AActor* Body) const override;
	virtual int64 SeatLocalPlayer() const override { return 0; }  // the host is player 0 (CL-471)
	virtual void SeatStealOn(uint64 Thief, uint64 Unit, AActor* Body, bool bDouble) override;
	virtual bool SeatFieldSession() const override { return true; }  // the authority's field is the session's (CL-426)
	virtual const int64* SeatPersona(uint64 Unit) const override;
	virtual std::vector<int> SeatLeverQuestIds() const override;
	virtual void SeatClearBelt() override { PendingBelt.Reset(); }
	virtual bool SeatSubmitOrder(const ei::coop::Command& Command, const FVector* Ground = nullptr) override;
	// The host's parts of the seats' pad forced order, ring opening and ring facts (CL-444, CL-445, CL-446).
	// The host's parts of the seats' pad pages and world labels (CL-457, CL-458).
	virtual bool SeatBagReady() const override { return true; }  // local inventory is already live
	virtual bool SeatNetworkGame() const override;
	virtual int32 SeatLabelSight(uint64 Unit) const override;
	virtual bool SeatLabelFog() const override;
	virtual bool SeatLabelExitOpen(int32 Exit) const override;
	int32 BigAttackAcks = 0;

	// Move marker for the HUD: the last order's ground point and its age.
	// OrderMarks: the path dots and the target's mark of an order (option show_path).
	static void ShowOrderMarks(AEIUnit* Unit, const FVector& At, int32 Mode, float ReachCm, int64 CommandOwner = 0, const FString& Spell = FString(),
		bool bSpellOnUnit = false);
	bool ApplyLeverSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Actors, class AEILever* Lever, bool bRun, int64 CommandOwner);
	// Game.order_on's orders on the authority for any player's click (CL-346: the host's OrderOn and the authority's
	// GuestClick each had a switch): CommandOwner 0 the host's own click, else that guest's, with that player's selection (judged
	// against its first, CL-428), the unit that talks for it and its pointer's ground and lever. The order applied:
	// None when nothing was (a seat's own select and village walk are never the authority's).
	bool IssueClick(int64 CommandOwner, int32& ReviveCount, AEIUnit* Hero, const TArray<TWeakObjectPtr<AEIUnit>>& Selection,
		AEIUnit* Clicked, bool bAdd, bool bDouble, const FVector* Ground, class AEILever* Lever);
	ei::controls::Order ApplyClickOrder(int64 CommandOwner, AEIUnit* Hero, const TArray<TWeakObjectPtr<AEIUnit>>& Selection, AEIUnit* Clicked,
		bool bAdd, bool bDouble, const FVector* Ground, class AEILever* Lever);
	int32 ApplyGroundSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Units, const FVector& Goal, bool bRun, int32 Exit,
		TOptional<int32> SwarmAim, int64 CommandOwner);
	void ApplyTargetSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Units, AEIUnit* Clicked, ei::controls::Order Order,
		bool bRun, int32 Aim, int64 CommandOwner);
	bool LastOrder(FVector& OutPoint, float& OutAge) const;

	bool OrderStealBy(AEIUnit* Thief, AEIUnit* Target, bool bDouble);  // Session "steal" with its checks and ack
	// Session "steal" on the authority for any player (the click, the pad ring, a guest's order; ONE-steal): a living
	// unit not of the players, not the thief, not hidden; the command allowed; a thief not held by a script; the
	// approach (a double order stands up first) and the order's acknowledgement.
	static bool StealOrder(AEIUnit* Thief, AEIUnit* Target, bool bDouble);
    static void ApplyPartyGait(const TArray<TWeakObjectPtr<AEIUnit>>& Units, int32 Gait);
    static void ApplyPartyAggression(const TArray<TWeakObjectPtr<AEIUnit>>& Units, bool bAggressive);
    static TArray<FKey> DirectBinding(const FString& Action);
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
	// The picked belt item and its holder ("" for none).
	FString PendingBelt;
	int32 PendingBeltSlot = INDEX_NONE;  // AUD-b4c1ab1: its belt cell
	TWeakObjectPtr<class AEIUnit> PendingBeltUnit;
	int32 BeltCasts = 0;
	// Session.belt_enemy: the nearest living unit the party sees that is hostile to the caster.
	static bool IsVisibleEnemy(const AEIUnit& Candidate, const AEIUnit& Caster, int64 Player);
	static class AEIUnit* NearestEnemy(class AEIUnit* Caster);
	int32 SpellCasts = 0;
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
	virtual bool SeatEndingUp() const override;
	virtual bool SeatGameOverUp() const override;
	FString ClockLog;  // -EIPlayClockSave
	void VillageLimitSmoke();  // -EIPlayVillageLimit
	FString VillageLimitLog;
	// GameHUD.blocks_camera: every seat's FieldCameraBlocked (CL-496).
	// Game.has_portrait_target / cast_portrait: an armed spell, belt item or
	// Follow takes a party face as its target; the selection stays.
	// Game.pick_lever: the usable lever under a screen point, with the 40 pixel assist.
	class AEILever* PickLever(float X, float Y) const;
	// Game._box_select: the living own units whose body meets the frame.
	AEIUnit* BoxSelect(const FVector2D& A, const FVector2D& B, bool bAdd);  // the first own unit inside, or null
	// PAR-acd7acc: the exit a move order armed (ExitWatch.armed, -1 none), which a save keeps; a load arms it again
	// so the leave box opens when the party arrives (ei-rebuild ui_battle.cpp exitPending / pendingExit).
	int32 ArmedExit() const { return ExitState.armed; }
	void RestoreArmedExit(int32 Exit) { ExitState.armed = Exit; }
	// The campaign driver's whole party selection.
	void SelectAllParty();
	void ControlsFields(class FJsonObject& J) const;

protected:
	virtual void PlayerTick(float DeltaTime) override;

private:
	// EIPlayerControls.cpp: the click rules (Game.order_on, _forced_click), the
	// zone exits (Session._check_exits) and the clock across zones.
	// bPointer false: order_on(u, add) with no pointer (p null), as the direct views' interact: no lever or
	// ground is picked under the cursor, and a living unit's move goes to the unit.
	void OrderOn(AEIUnit* Clicked, bool bAdd, bool bDouble, bool bPointer = true);
	// FieldOrderOn's host primitives (CL-338).
	static TArray<TWeakObjectPtr<AEIUnit>> ResolveActors(const TArray<uint64>& Units);
	virtual bool SeatClickOrder(uint64 Unit, const TArray<uint64>& Units, bool bAdd, bool bDouble, const FVector* Ground, class AEILever* Lever) override;
	virtual bool SeatUseLever(class AEILever& Lever, bool bRun, const TArray<uint64>& Units) override;
	// FieldWorldClick's host primitives (CL-494).
	virtual bool SeatBeltPicked() const override { return !PendingBelt.IsEmpty(); }
	AEIUnit* LeverOperator(const TArray<TWeakObjectPtr<AEIUnit>>& Selection, class AEILever* Lever, int64 CommandOwner = 0) const;
public:
	// Session._double_stand: a double-clicked order stands a low unit that is out of reach first. Every order that
	// takes the flag calls it, the revival's too (AUD-343a34e).
	static void DoubleStand(AEIUnit* Unit, bool bRun, const FVector& At, float ReachCm);
private:
	bool ProjectBox(const FBox& Box, ei::controls::ScreenRect& Out) const;
	void TickExits(float DeltaTime);

	void NoteMoveOrder(const FVector& At, bool bHasUnits, bool bExitClick);
	bool CampaignField() const;
	void SyncClock();
	void ControlsSmoke();
	ei::controls::ExitWatch ExitState;
	float ExitCheckIn = 0.0f;
	FEIPauseClaim LeavePause;
	int32 LeaveBoxes = 0, ExitsLeft = 0;
	bool bClockSynced = false;
	bool bDialogueClock = false;  // a conversation was on at the last SyncClock (begin_dialogue_clock's edge)
public:
	int32 DialogueUnpauses = 0;
private:
	FVector LastMoveGoal = FVector::ZeroVector;
	TSharedPtr<struct FEIControlsProbe> ControlsProbe;
	bool DirectUsable() const;
    bool DirectInputPending() const;
	// DirectControl._repeat: a held attack button strikes again 0.2 s after the last strike input, not on each frame
	// (a click of a few frames buffered a second swing, GitHub #176).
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
	TWeakObjectPtr<AEIUnit> DirectUnit;
	int32 DirectSmokeStep = 0;
	double DirectSmokeAt = -1.0;
	FVector DirectSmokeOrigin = FVector::ZeroVector;
	float DirectWalkDistance = 0.0f;
	float DirectSmokeHeading = 0.0f, DirectLookDegrees = 0.0f;
	float DirectLookSigned = 0.0f, DirectFirstFov = 0.0f, DirectThirdFov = 0.0f;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICoopOneFieldCursorTest;
#endif

	AEIUnit* UnitUnderCursor() const;
	void ClearSelection();
	void AddToSelection(AEIUnit* Unit);

	// Game.held_aim: the first held aim key in AIM_ORDER, else -1.
	int32 HeldAim() const;
	// Ctrl held: the forced order (Game._forced_mode "ctrl").
	bool HeldCtrl() const;
	// The wheel, its open flag, its opens and the placed pointer are the seats' shared ones (AEICampaignViewController).
	int32 AimWheelStep = 0;
	double AimWheelSmokeAt = 0.0, AimWheelOrderBefore = 0.0;
	FString AimWheelLog;
	void AimWheelSmoke();
	// GameUnit._outside_village_move for the steering views, with their corridor to an open exit.
	static bool OnVillageExitPath(const UObject* Context, const FVector& At);
public:
	// GameUnit._outside_village_move for a direct step (a guest's steering too).
	static FVector2D VillageSteering(AEIUnit& Unit, const FVector& Direction, float DeltaTime);
	static bool OutsideVillageStep(const AEIUnit& Unit, const FVector& From, const FVector& To);
private:
	static FVector VillageSteerGoal(const AEIUnit* Leader, const FVector& Goal);
	bool HasTacticalVillageExitIntent(const AEIUnit* Leader) const;

	TArray<TWeakObjectPtr<AEIUnit>> Selected;
	TArray<TWeakObjectPtr<AEIUnit>> Party;
 TWeakObjectPtr<AEIUnit> PadWalker;
};
