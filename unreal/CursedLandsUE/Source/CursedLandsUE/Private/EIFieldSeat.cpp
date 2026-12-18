// The field controls every co-op seat shares: Game._key_action's keys, the touch target's cancel, Follow and
// Use/Steal arming, and the pad's B. The host's AEIPlayerController and a guest's AEICoopSessionPlayerController
// both run this code; each supplies only the Seat* primitives (how it selects, orders and reads its units).
// Change behaviour here, never in one seat's primitive, so the seats cannot drift apart.
#include "EICampaignViewController.h"
#include <utility>
#include "EIAudioSubsystem.h"
#include "EIBriefings.h"
#include "EICameraPawn.h"
#include "EICampaignSubsystem.h"
#include "EIFormats_controls.h"
#include "EIFormats_lmp.h"
#include "EIFormats_spells.h"
#include "EIFormats_shops.h"
#include "EIEquipmentView.h"
#include "EIOptions.h"
#include "EIFormats_smiles.h"
#include "EIPortraits.h"
#include "EIDirectInput.h"
#include "EITouchActions.h"
#include "Engine/GameViewportClient.h"
#include "EIPlayGameState.h"
#include "EIQuestBird.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EIFormats_coopguest.h"
#include "EIFormats_netmenu.h"
#include "EIUnit.h"
#include "EIFormats_gamepad.h"
#include "EIGamepadRing.h"
#include "EIGridNav.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EICamp.h"
#include "EILoadingScreen.h"
#include "EIMovieSubsystem.h"
#include "EILever.h"
#include "EIPlayerController.h"
#include "EICoopSessionIdentity.h"
#include "EIGamepadSubsystem.h"
#include "EINetworkPanel.h"
#include "EICoopFrontend.h"
#include "EIControlGuide.h"
#include "EIUnitView.h"
#include "EISideQuestsPanel.h"
#include "EIMessageBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "Misc/ScopeExit.h"

namespace
{
// Godot keymap names with an index: "select2" -> ("select", 1). -1 when the name has no trailing digit.
int32 FieldKeyIndex(const FString& Action, FString& Stem)
{
	int32 Digits = 0;
	while (Digits < Action.Len() && FChar::IsDigit(Action[Action.Len() - 1 - Digits])) ++Digits;
	Stem = Action.LeftChop(Digits);
	return Digits ? FCString::Atoi(*Action.Right(Digits)) - 1 : -1;
}
}  // namespace

const TArray<FString>& AEICampaignViewController::FieldKeyNames()
{
	// Every key action FieldKeyAction handles; both seats bind exactly these (the drift test reads this list).
	static const TArray<FString> Names = {
		TEXT("select1"), TEXT("select2"), TEXT("select3"), TEXT("select_all"),
		TEXT("camera1"), TEXT("camera2"), TEXT("camera3"), TEXT("camera4"), TEXT("camera_track"),
		TEXT("follow"), TEXT("use_science"), TEXT("pause"), TEXT("decel"), TEXT("accel"),
		TEXT("swarm"), TEXT("crawl"), TEXT("sneak"), TEXT("walk"), TEXT("run"),
		TEXT("spell1"), TEXT("spell2"), TEXT("spell3"), TEXT("spell4"), TEXT("spell5"), TEXT("spell6"), TEXT("spell7"), TEXT("spell8"),
		TEXT("item1"), TEXT("item2"), TEXT("item3"), TEXT("item4"),
		TEXT("weapon1"), TEXT("weapon2"), TEXT("weapon3"), TEXT("weapon4"),
		TEXT("w_info1"), TEXT("w_info2"), TEXT("w_info3"), TEXT("w_info4"), TEXT("w_text1"), TEXT("w_text2"),
		TEXT("w_minimap"), TEXT("camera_norm"), TEXT("tutorial_script"), TEXT("obj"),
		TEXT("quicksave"), TEXT("quickload"), TEXT("inventory"), TEXT("journal"), TEXT("side_quests"),
		TEXT("journal_up"), TEXT("journal_down")};
	return Names;
}

bool AEICampaignViewController::FieldModifierHeld() const
{
	return IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl)
		|| IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt);
}

bool AEICampaignViewController::FieldShiftHeld() const
{
	return IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift);
}

void AEICampaignViewController::FieldClock(int32 Sector)
{
	// game.gd set_speed (CL-355): one gate, one notice and one click for every seat. The seat answers only its own menu,
	// the authority's gate and its grant, and carries the request; the host's GuestClock checks a guest's order again.
	if (Sector < 0 || Sector > 2 || SeatClockMenuUp() || !SeatClockAllowed(Sector)) return;
	if (!SeatClockPermitted(Sector))
	{
		++FieldClockRefused;
		if (auto* Frontend = UEICoopFrontend::Get(this))
			Frontend->Notice(EIText::T(Sector == 0 ? TEXT("The host has not allowed you to pause the game.") : TEXT("The host has not allowed you to change game speed.")));
		return;
	}
	++FieldClockSent;
	FieldClockLastSector = Sector;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\clock.wav"));
	SeatApplyClock(Sector);
}

void AEICampaignViewController::FieldPadSpeedHold()
{
	// pad_field.gd ["pause", "hold"] (CL-355): not while get_tree().paused, then set_speed(2 if game.speed == 0 else 1).
	// Before, the host turned a paused clock to normal (its GameSpeed) and a guest to fast (the dial in its view). A
	// guest asks as with its dial (Godot's _can_change_speed kept a guest's hold off: its game.speed was not the
	// host's clock; here the view's dial is).
	const int32 Dial = SeatClockDial();
	if (Dial <= 0) return;
	FieldClock(Dial == 1 ? 2 : 1);
}

const TCHAR* AEICampaignViewController::FieldQuickRefusal(bool bSave, const FEIQuickFacts& Facts)
{
	// Session.can_quick_save_load, with its reason (PAR-7727972). Before CL-994 only a guest asked it: the host's ring and
	// Esc menu offered a save its own game then refused, in LMP without a word.
	using ei::coopguest::QuickRefusal;
	switch (ei::coopguest::quickRefusal(bSave, Facts.Permissions, Facts.bLmp, Facts.bSplit))
	{
	case QuickRefusal::None: return nullptr;
	case QuickRefusal::Lmp: return bSave ? TEXT("The original multiplayer campaign keeps no saves.") : TEXT("The original multiplayer campaign has no saves to load.");
	case QuickRefusal::Split: return TEXT("The game cannot be saved while a player is away at the base.");
	default: return bSave ? TEXT("The host has not allowed you to trigger quicksave.") : TEXT("The host has not allowed you to trigger quickload.");
	}
}

void AEICampaignViewController::FieldQuick(bool bSave, bool bLatest)
{
	const TCHAR* Line = FieldQuickRefusal(bSave, SeatQuickFacts());
	if (!Line)
	{
		SeatQuick(bSave, bLatest);
		return;
	}
	++FieldQuicksRefused;
	LastQuickRefusal = Line;
	if (auto* Frontend = UEICoopFrontend::Get(this)) Frontend->Notice(EIText::T(Line));
}

bool AEICampaignViewController::FieldEscCampaignAllows(bool bSave) const
{
	FEIQuickFacts Facts = SeatQuickFacts();
	Facts.Permissions = ei::netmenu::PermAll;
	return !FieldQuickRefusal(bSave, Facts);
}

bool AEICampaignViewController::FieldTravelKey(const FString& Action, bool bNoCamp)
{
	if (Action == TEXT("tutorial_script"))
	{
		++FieldTravelHelps;
		if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD())) Hud->ShowHelp(bNoCamp ? TEXT("global_map_nocamp") : TEXT("global_map"));
		return true;
	}
	if (Action != TEXT("quicksave") && Action != TEXT("quickload")) return false;
	if (EICoopSessionIdentity::MenuSession()) return true;  // _travel_quick: single player only (the original's too)
	++FieldTravelQuicks;
	FieldQuick(Action == TEXT("quicksave"));
	return true;
}

bool AEICampaignViewController::FieldKeyAction(const FString& Action)
{
	if (FieldViewKeyTakes(Action))
	{
		++FieldKeysTakenByView;
		return false;
	}
	// The event's own modifiers, as Game._key_action(act, ctrl or alt, keyboard).
	return FieldAction(Action, FieldModifierHeld(), true);
}

bool AEICampaignViewController::FieldViewKeyTakes(const FString& Action) const
{
	// Game._unhandled_input asks direct.handle_input first: direct_tactical, when can_switch, cycles the view and
	// consumes the event, so the Classic minimap (or any field action) on the same key does not also run
	// (direct_control.gd:343-348). When it cannot switch, the key is the field's.
	if (!SeatDirectKeyPressed(TEXT("direct_tactical")) || !FieldDirectSwitchReady()) return false;
	TArray<FKey> Keys = AEIPlayerController::OptionKeysNow(Action);
	if (Keys.IsEmpty()) Keys = FieldFixedKeys(Action);
	const TArray<FKey> View = AEIPlayerController::DirectBinding(TEXT("direct_tactical"));
	return Keys.ContainsByPredicate([&View](const FKey& K) { return View.Contains(K); });
}

bool AEICampaignViewController::FieldToggleSideQuests()
{
	return EISideQuests::TogglePanel(GetWorld(), SeatVillage());
}

bool AEICampaignViewController::FieldAction(const FString& Action, bool bModifier, bool bKeyboard)
{
	// The original's spell and belt keys cast at once with Ctrl or Alt (key cases 0x1e-0x25, 0x2a-0x2d). The
	// remake's Alt aim wheel opens on that same Alt; such a key closes the wheel and casts, on every seat.
	if (bModifier && (Action.StartsWith(TEXT("spell")) || Action.StartsWith(TEXT("item"))) && FieldAimWheelUp())
		SeatCloseAimWheel();
	// Game._key_action: a covering screen or the aim wheel takes the keys on every seat.
	if (SeatKeysBlocked()) return false;
	++FieldKeysRun;
	const bool bMod = bModifier;
	AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	FString Stem;
	const int32 N = FieldKeyIndex(Action, Stem);
	if (Stem == TEXT("select") && N >= 0) SelectMemberKey(N, FieldShiftHeld());
	else if (Action == TEXT("select_all")) SelectAllKey();
	else if (Stem == TEXT("camera") && N >= 0)
	{
		// camera1-4 (cases 9-0xc, CameraRig.view_slot): recall the view; with Ctrl or Alt held, store it.
		if (AEIPlayerController::ViewSlotOn(SeatCamera(), N + 1, bMod)) SeatViewSlotUsed(bMod);
	}
	else if (Action == TEXT("camera_track")) SeatCameraFollowSelected();
	else if (Action == TEXT("follow")) ArmFieldTarget(EIFieldTargetMode::Follow, true);
	else if (Action == TEXT("use_science")) ArmFieldTarget(EIFieldTargetMode::Science, true);
	else if (Action == TEXT("pause") || Action == TEXT("decel") || Action == TEXT("accel"))
	{
		// Game.set_speed: decel / accel do nothing while paused; pause toggles.
		const int32 Sector = Action == TEXT("pause") ? 0 : Action == TEXT("decel") ? 1 : 2;
		// The seat's shown clock (a guest's is the host's, CL-355), not this process's own world.
		if (ei::controls::clockKeyAllowed(Sector, SeatFieldPaused())) SeatClock(Sector);
	}
	else if (Action == TEXT("swarm")) FieldToggleAggression();
	else if (Action == TEXT("crawl")) FieldSetGait(0);
	else if (Action == TEXT("sneak")) FieldSetGait(1);
	else if (Action == TEXT("walk")) FieldSetGait(2);
	else if (Action == TEXT("run")) FieldSetGait(3);
	else if (Stem == TEXT("spell") && N >= 0)
	{
		// Cases 0x1e-0x25, Ctrl/Alt casting at once: a key is the shortcut (double tap), the pad's wheel the slot.
		if (bKeyboard) FieldSpellShortcut(N, bMod);
		else SeatUseSpell(N, bMod);
	}
	else if (Stem == TEXT("item") && N >= 0) SeatUseBelt(N, bMod);          // Ctrl/Alt uses the belt item at once
	else if (Stem == TEXT("weapon") && N >= 0) { if (Hud) Hud->KeySelectWeapon(N); }
	else if (Stem == TEXT("w_info") && N >= 0) { if (Hud && SeatPanelsReady()) Hud->KeyPanel(N); }
	else if (Stem == TEXT("w_text") && N >= 0) { if (Hud && SeatPanelsReady()) Hud->KeyLog(N); }
	else if (Action == TEXT("w_minimap")) { if (Hud) Hud->ToggleMinimap(); }
	else if (Action == TEXT("camera_norm")) { if (Hud) Hud->MinimapNorth(); }
	else if (Action == TEXT("tutorial_script")) { if (Hud) Hud->ShowLastTutorial(); }
	else if (Action == TEXT("obj"))
	{
		// Keyboard.ini "obj" (Tab), also "direct_pointer" in a direct view, where it shows the cursor instead.
		if (FieldTabIsPointer()) return false;
		SeatOpenQuests();
	}
	else if (Action == TEXT("quicksave")) FieldQuick(true);
	else if (Action == TEXT("quickload")) FieldQuick(false);
	else if (Action == TEXT("inventory")) SeatToggleCamp();
	else if (Action == TEXT("journal")) { if (Hud) Hud->ToggleJournal(); }
	else if (Action == TEXT("side_quests")) FieldToggleSideQuests();
	else if (Action == TEXT("journal_up") || Action == TEXT("journal_down"))
	{
		if (Hud && Hud->IsJournalOpen()) Hud->PageJournal(Action == TEXT("journal_up") ? -1 : 1);
	}
	else
	{
		--FieldKeysRun;
		return false;
	}
	return true;
}

bool AEICampaignViewController::PadFieldAction(const FString& Action, int32 Index, bool bMod)
{
	// PadField._confirm and _system on every seat: the wheel's entries run Game._key_action where Godot routes them.
	// A seat keeps only what reads its own targets: interact, examine, the ring, the pointer and the views.
	AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	const auto Key = [this, bMod](const FString& Name) { FieldAction(Name, bMod, false); return true; };
	if (Action == TEXT("cancel")) { PadCancel(); return true; }
	if (Action == TEXT("camera"))
	{
		// "Centre the camera" is ["key", "camera_track"]; a view slot with LT stores and plays select.wav.
		if (Index < 0) return Key(TEXT("camera_track"));
		if (FieldAction(FString::Printf(TEXT("camera%d"), Index + 1), bMod, false) && bMod)
			UEIAudioSubsystem::Ui(this, TEXT("buttons\\save\\select.wav"));
		return true;
	}
	if (Action == TEXT("journal")) return Key(TEXT("journal"));
	if (Action == TEXT("quests")) return Key(TEXT("obj"));
	if (Action == TEXT("inventory")) return Key(TEXT("inventory"));
	if (Action == TEXT("minimap")) return Key(TEXT("w_minimap"));
	if (Action == TEXT("save")) return Key(TEXT("quicksave"));
	if (Action == TEXT("load")) return Key(TEXT("quickload"));
	if (Action == TEXT("tutorial")) return Key(TEXT("tutorial_script"));
	if (Action == TEXT("log"))
	{
		// PadField "log" cycles the text window's two modes.
		PadLogMode = (PadLogMode + 1) % 2;
		return Key(FString::Printf(TEXT("w_text%d"), PadLogMode + 1));
	}
	if (Action == TEXT("sneak"))
	{
		// set_move_mode("walk" if the leader sneaks else "sneak").
		FieldSetGait(SeatLeaderGait() == 1 ? 2 : 1);
		return true;
	}
	if (Action == TEXT("hidehint")) { if (Hud) Hud->HideTutorialHint(); return true; }
	if (Action == TEXT("guide")) { if (Hud) Hud->OpenGuide(); return true; }
	if (Action == TEXT("panelview")) { if (Hud) Hud->CyclePadPanelView(1); return true; }
	static const TCHAR* const Orders[] = {TEXT("spell"), TEXT("belt"), TEXT("weapon"), TEXT("gait"), TEXT("aggression"),
		TEXT("science"), TEXT("follow"), TEXT("sidequests"), TEXT("aim")};
	bool bOrder = false;
	for (const TCHAR* Name : Orders) bOrder |= Action == Name;
	if (!bOrder) return false;
	// The wheel's orders wait for the field as its other presses do (takes_input, CL-432).
	if (!FieldPadReady()) return true;
	static const TCHAR* const Gaits[] = {TEXT("crawl"), TEXT("sneak"), TEXT("walk"), TEXT("run")};
	if (Action == TEXT("spell")) return Key(FString::Printf(TEXT("spell%d"), Index + 1));
	if (Action == TEXT("belt")) return Key(FString::Printf(TEXT("item%d"), Index + 1));
	if (Action == TEXT("weapon")) return Key(FString::Printf(TEXT("weapon%d"), Index + 1));
	if (Action == TEXT("gait")) return Index >= 0 && Index < 4 ? Key(Gaits[Index]) : true;
	if (Action == TEXT("aggression")) return Key(TEXT("swarm"));
	if (Action == TEXT("science")) return Key(TEXT("use_science"));
	if (Action == TEXT("follow")) return Key(TEXT("follow"));
	if (Action == TEXT("sidequests")) return Key(TEXT("side_quests"));
	// "aim": the ring's preferred body part replaces a pending choice (-1 the default, again clears it).
	PadAim = PadAim == Index ? -1 : Index;
	SeatCancelPendingChoice();
	FieldTargetMode = EIFieldTargetMode::None;
	return true;
}

void AEICampaignViewController::SelectMemberKey(int32 Index, bool bAdd)
{
	// Cases 0x37-0x39: on_off.wav, the n-th living own unit says "Selected"; with Ctrl / Alt, or in the modern
	// camera style, the camera goes to it.
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\on_off.wav"));
	// With Shift the member toggles (game.exe 0x6379a0 ToggleMember, PAR-5ed02a7); the camera goes only to one added.
	if (SeatSelectMember(Index, bAdd) && ei::controls::selectMemberFollows(FieldModifierHeld(), AEICameraPawn::ModernStyle()))
		SeatCameraFollowSelected();
}

void AEICampaignViewController::SelectAllKey()
{
	// Case 0x3a: on_off.wav, every living own unit selected; not in a network game (Game._key_action
	// "select_all": not session.multiplayer_game, the pad's up-hold too), on either seat.
	if (EICoopSessionIdentity::MenuSession()) return;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\on_off.wav"));
	// PAR-67988e6: and the first of them says "Selected" (ei-rebuild ui_battle.cpp:1023-1031 SelectAll: Speech(party[0],
	// Selected)); before, silent.
	uint64 First = 0;
	AActor* FirstBody = nullptr;
	if (SeatSelectAll(First, FirstBody)) FieldSaySelected(First, FirstBody);
}

void AEICampaignViewController::SelectAllTouch()
{
	// TouchActions "Select all": game.selected = my_units(), in any game, without a sound.
	uint64 First = 0;
	AActor* FirstBody = nullptr;
	SeatSelectAll(First, FirstBody);
}

void AEICampaignViewController::CancelTouchTarget()
{
	// Game.cancel_touch_target: the aim, the forced order and pending_spell, which holds a picked spell, a belt
	// item, Follow and Use/Steal.
	ArmedAim = WheelAim = -1;
	TouchForce = 0;
	FieldTargetMode = EIFieldTargetMode::None;
	SeatCancelPendingChoice();
}

bool AEICampaignViewController::CancelArmedAim()
{
	if (ArmedAim < 0 && WheelAim < 0 && TouchForce == 0) return false;
	ArmedAim = WheelAim = -1;
	TouchForce = 0;
	return true;
}

EIFaceClick AEICampaignViewController::FieldFaceClick(uint64 Unit, AActor* Body, bool bOwn, bool bAdd)
{
	// party_faces.gd:203-226 on every seat (CL-335).
	if (SeatPortraitArmed())
	{
		if (Unit) SeatCastPortrait(Unit, Body);
		return EIFaceClick::Cast;
	}
	if (!Unit) return EIFaceClick::None;
	const double Now = FPlatformTime::Seconds();
	if (FieldLastFace == Unit && Now - FieldLastFaceTime < 0.35)
	{
		// e.double_click: rig.follow(u) and direct.focus_portrait(u), one's own units only in the port.
		FieldLastFaceTime = -1.0;
		const bool bFollowed = SeatFollowFace(Unit, Body);
		if (bOwn) FieldDirectFocusPortrait(Body);
		return bFollowed ? EIFaceClick::Follow : EIFaceClick::Click;
	}
	// An own cell: selected = [u]; another player's face only starts a double click.
	// PAR-5ed02a7: with Shift the unit toggles in or out of the selection instead, as game.exe's portrait release
	// (0x641de0 -> 0x638eb0 -> 0x6379a0 ToggleMember: Shift held toggles chosen[i], else clears all and sets it).
	// party_faces.gd replaced the selection either way.
	// PAR-67988e6: 0x638eb0 plays on_off.wav and 0x6379a0 has the clicked member say "Selected" when it ends chosen
	// (party_faces.gd, and the port before, said nothing).
	if (bOwn)
	{
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\on_off.wav"));
		bool bChosen = true;
		if (bAdd) bChosen = SeatSelectClicked(Unit, Body, true);
		else SeatSelectFace(Unit, Body);
		if (bChosen) FieldSaySelected(Unit, Body);
	}
	FieldLastFace = Unit;
	FieldLastFaceTime = Now;
	// Remake (touch, TouchInput.enabled): one tap also makes the camera follow the unit, an own one or another
	// player's, as a double tap is awkward there (AUD-7d3728f: the port asked for the double click on touch too).
	const ei::enemybars::InputUse* Use = FieldInputUse();
	if (Use && Use->touch && SeatFollowFace(Unit, Body)) return EIFaceClick::Follow;
	return EIFaceClick::Click;
}

bool AEICampaignViewController::FieldSpellCellClick(int32 Cell)
{
	const double Now = FPlatformTime::Seconds();
	const bool bDouble = Cell == FieldLastSpellCell && Now - FieldLastSpellTime < 0.35;
	FieldLastSpellCell = bDouble ? -1 : Cell;
	FieldLastSpellTime = Now;
	if (bDouble)
	{
		// PAR-4ed969f: the first press already refused a spell the hero cannot use (its line and nomagic.wav); the
		// double press says nothing more. Before, the refusal came twice.
		FString Spell;
		bool bUsable = false;
		std::vector<ei::unitview::SpellNeed> Needs;
		const uint64 Caster = FieldDirectLeader();
		if (Caster && SeatSpellSlot(Caster, Cell, Spell, bUsable, Needs) && !Spell.IsEmpty() && !bUsable) return true;
	}
	FieldUseSpell(Cell, bDouble);
	return bDouble;
}

bool AEICampaignViewController::SeatMenusOver() const
{
	return FieldEscMenuUp() || SeatObjectivesUp() || SeatMapUp();
}

bool AEICampaignViewController::FieldScreenUp() const
{
	// hud.blocks_input on every seat (CL-329).
	if (const UEILoadingScreen* Loading = UEILoadingScreen::Get(this); Loading && Loading->BlocksGameplayInput()) return true;
	const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this);
	// CL-816: like GameHUD.blocks_input, the defeat notice owns the pad while it drives
	// the buttons. The panel takes its own clicks and leaves the field's keyboard free.
	if (SeatNoticeUp())
	{
		const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(this);
		if (Pad && Pad->Driving()) return true;
	}
	return (Talk && Talk->IsActive()) || (Movie && Movie->IsPlaying()) || SeatMenusOver() || SeatLeaveBoxUp() || SeatEndingUp();
}

bool AEICampaignViewController::FieldInputBlocked() const
{
	return FieldAimWheelUp() || FieldScreenUp();
}

bool AEICampaignViewController::FieldCameraBlocked() const
{
	// CL-496: before, the host's CameraInputBlocked stopped the camera under the aim wheel and the game-over box but not
	// under the guide, item info, wiki or a lost focus; a guest's camera stopped under those but panned with the wheel up.
	return FieldInputBlocked() || !EIControlGuide::LocalUIAvailable(*this) || SeatGameOverUp();
}

bool AEICampaignViewController::FieldCancelPress(bool bEsc)
{
	// game.gd:810 direct.handle_input: in mouse look a right press is the direct view's.
	if (!bEsc && SeatDirectDriving() && !SeatDirectPointer()) return false;
	// The aim wheel's press (FieldAimWheelTick, FieldAimKeysTick) does nothing else.
	if (FieldPressTaken() || FieldAimWheelUp()) return true;
	// hud.blocks_input's loading (game.gd:813).
	if (const UEILoadingScreen* Loading = UEILoadingScreen::Get(this); Loading && Loading->BlocksGameplayInput()) return true;
	// touch_aim / touch_force: cancel_touch_target (game.gd:815-818). CL-334: the host's Esc had kept the touch force
	// without aim_press_once.
	if (CancelArmedAim())
	{
		FieldPressFrame = GFrameCounter;
		return true;
	}
	// pending_spell put back (game.gd:819-829, 856-858) unless a screen covers the field (blocks_input). CL-334: a
	// guest's Esc had asked no screen; the host's had missed a belt item held alone.
	if (HasPendingTarget() && !SeatClicksCovered())
	{
		CancelTouchTarget();
		return true;
	}
	if (!bEsc) return false;
	UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	// The walk to a conversation's marks: Esc skips it, as the box does with its key focus (GitHub #134).
	if (Talk && Talk->IsStaging())
	{
		Talk->SkipStaging();
		return true;
	}
	if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD()); Hud && Hud->IsJournalOpen())
	{
		Hud->SetJournal(false);
		return true;
	}
	// hud.toggle_menu under blocks_input: no menu over the camp, a film or a conversation's box (_dialog.visible;
	// CL-334: the host had asked IsTalking, a guest IsActive and no film).
	const UEICampSubsystem* Camp = UEICampSubsystem::Get(this);
	const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this);
	if ((Camp && Camp->IsOpen()) || (Movie && Movie->IsPlaying()) || (Talk && Talk->IsActive())
		|| SeatMapUp() || SeatGameOverUp() || SeatEndingUp()) return true;  // one list for every seat (CL-978); a co-op defeat is not modal (CL-151)
	FieldOpenEscMenu();
	return true;
}

bool AEICampaignViewController::HasPendingTarget() const
{
	return PadAim >= 0 || ArmedAim >= 0 || WheelAim >= 0 || TouchForce != 0
		|| FieldTargetMode != EIFieldTargetMode::None || SeatHasPendingChoice();
}

void AEICampaignViewController::SetFollowMode(bool bOn)
{
	if (bOn) CancelTouchTarget();
	SetFieldTargetMode(EIFieldTargetMode::Follow, bOn);
}

void AEICampaignViewController::SetScienceMode(bool bOn)
{
	if (bOn) CancelTouchTarget();
	SetFieldTargetMode(EIFieldTargetMode::Science, bOn);
}

bool AEICampaignViewController::ArmFieldTarget(EIFieldTargetMode Mode, bool bOn)
{
	// "follow" needs a selection; "use_science" one living selected unit (game.gd:1018-1019: selected.size() == 1
	// and selected[0] not dead, after _keep_selection kept only the player's own living units, game.gd:221-224): the
	// seats' one leader, FieldDirectLeader (CL-438: a third read, selected[0] alive, stood beside it). Switching a mode
	// off always works.
	if (bOn && Mode == EIFieldTargetMode::Follow && SeatSelectedCount() == 0) return false;
	if (bOn && Mode == EIFieldTargetMode::Science && (SeatSelectedCount() != 1 || FieldDirectLeader() == 0)) return false;
	if (Mode == EIFieldTargetMode::Follow) SetFollowMode(bOn);
	else if (Mode == EIFieldTargetMode::Science) SetScienceMode(bOn);
	return true;
}

void AEICampaignViewController::FieldStripClick(EIFieldTargetMode Mode)
{
	// action_strip.gd _gui_input on every peer (CL-447): click.wav; the lit cell again cancels its choice; another
	// goes through Game._key_action "follow" / "use_science" (action_strip.gd:141-148), which asks a selection for
	// Follow and one living own unit for Use/Steal (game.gd:1013-1022). The host's StripFollow / StripScience had
	// switched the mode with no check; a guest's strip went through ArmFieldTarget.
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	ArmFieldTarget(Mode, FieldTargetMode != Mode);
}

void AEICampaignViewController::PadCancel()
{
	// PadField.cancel (B), one step per press: the pending choice, then the examination, then the stop.
	switch (ei::pad::cancelStep(HasPendingTarget(), SeatExamining()))
	{
	case ei::pad::CancelStep::Target:
		PadAim = -1;
		CancelTouchTarget();
		break;
	case ei::pad::CancelStep::Examine:
		SeatEndExamination();
		break;
	case ei::pad::CancelStep::Stop:
		SeatStopSelection();
		break;
	}
}

bool AEICampaignViewController::FieldPadCastPending()
{
	if (!SeatChoiceArmed()) return false;
	UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(this);
	const FVector* Point = Pad && Pad->SpellPoint().IsSet() ? &Pad->SpellPoint().GetValue() : nullptr;
	++FieldPadCasts;
	// pad_field.gd act(): has_spell_target() and not pending_in_range(pending_target(u, reticle)) does nothing and
	// keeps the pick (a potion at any unit but its holder, a friendly spell at a foe). CL-641: the host's primitive
	// refused such a soft target and kept its pick, a guest's sent its belt order as a field click and dropped it.
	// The seat's Game.pending_target test on that unit (SeatPadPendingTargetOk, as FieldPadCandidates asks it).
	FEISeatPadMark T;
	if (!Point && FieldPadTargetShown(T) && T.Unit)
	{
		FVector From;
		TArray<FEISeatPadUnit> Units;
		const uint64 Leader = FieldDirectLeader();
		const FEISeatPadUnit* Target = nullptr;
		if (Leader && FieldPadUnits(Leader, From, Units))
			Target = Units.FindByPredicate([&T](const FEISeatPadUnit& U) { return U.Unit == T.Unit; });
		if (!Target || !SeatPadPendingTargetOk(*Target)) return true;
	}
	const bool bMade = SeatPadCastPick(Point);
	if (bMade && Pad) Pad->ClearSpellPoint();
	FieldPadCastsMade += bMade ? 1 : 0;
	return true;
}

void AEICampaignViewController::PadAct()
{
	// pad_field.gd act(): a pending spell or belt item goes to the target. Follow and Use/Steal are pending_spell
	// values in Godot, so they take the target too and end; only then the click rules (game.order_on). The host
	// once skipped them: A with Follow armed attacked or talked to the target and left Follow armed.
	if (FieldPadCastPending()) return;
	if (StripFollowOn())
	{
		SetFollowMode(false);
		SeatPadFollowTarget();
		return;
	}
	if (StripScienceOn())
	{
		SetScienceMode(false);
		SeatPadScienceTarget();
		return;
	}
	SeatPadClickTarget();
}

void AEICampaignViewController::RingPick(const FString& Command, int32 Index)
{
	// pad_field.gd _ring_pick: the gates are here, the same for every seat. The guest once stole without the
	// hero check, never cleared an examination, and moved with nothing selected.
	using namespace EIGamepadRing;
	if (Command == TEXT("ringaim")) { SeatRingAim(Index); return; }
	switch (Index)
	{
	case RingInteract:
	case RingLoot:
	case RingRevive:
	case RingSelect: SeatRingClick(false); break;
	case RingAdd: SeatRingClick(true); break;
	case RingForced: SeatRingForced(); break;
	case RingSteal: if (SeatRingLeaderIsHero()) SeatRingSteal(); break;
	case RingFollow: if (SeatSelectedCount() > 0) SeatRingFollow(); break;
	case RingExamine: SeatRingToPadTarget(); FieldExamineTarget(); break;
	case RingLever: SeatRingLever(); break;
	case RingMove:
	case RingRun: if (SeatSelectedCount() > 0) SeatRingGround(Index == RingRun ? 1 : 0); break;
	case RingForcedMove: SeatRingGround(2); break;
	case RingSwarmMove: SeatRingGround(3); break;
	default: break;
	}
}

FVector AEICampaignViewController::PadAheadFrom(const FVector& Feet, const FVector& GroundDir, float CameraYaw) const
{
	// pad_field.gd _ahead/_walk_goal_far: 5 m out, a metre back at a time until the point is walkable.
	const FVector D = GroundDir.IsNearlyZero() ? FRotator(0, CameraYaw, 0).Vector() : GroundDir;
	for (float L = 500.0f; L > 100.0f; L -= 100.0f)
	{
		FVector Goal;
		if (EINavQuery::Project(this, nullptr, Feet + D * L, 0.0f, Goal, FVector(70, 70, 250))) return Goal;
	}
	return Feet + D * 500.0f;
}

TArray<FKey> AEICampaignViewController::FieldFixedKeys(const FString& Action)
{
	// The host's mapping context keeps these keys whatever the layout (AEIPlayerController::SetupInputComponent).
	// game.gd reaches the J, G and B shortcuts only after the remapped actions: a key the player gave one of those
	// is that action's alone (AUD-63000ed: before, both ran). PgUp and PgDn stay, as the polled zoom keys share them.
	const auto Free = [](const FKey& Key) -> TArray<FKey>
	{
		for (const ei::options::Action& A : ei::options::actions())
			if (AEIPlayerController::OptionKeysNow(UTF8_TO_TCHAR(A.name)).Contains(Key)) return {};
		return {Key};
	};
	if (Action == TEXT("journal")) return Free(EKeys::J);
	if (Action == TEXT("side_quests")) return Free(EKeys::G);
	if (Action == TEXT("inventory")) return Free(EKeys::B);
	if (Action == TEXT("journal_up")) return {EKeys::PageUp};
	if (Action == TEXT("journal_down")) return {EKeys::PageDown};
	return {};
}

bool AEICampaignViewController::FieldLeverTip(float X, float Y, TArray<FString>& Lines) const
{
	// Game.world_tooltip: over open field (no screen, no HUD, no unit), no mouse button held, nothing armed but
	// Use/Steal, not in a village (shop_available), and a lever whose science the acting units lack.
	if (!SeatLeverTipReady() || SeatSelectedCount() <= 0 || SeatKeysBlocked() || SeatVillage() || StripFollowOn() || SeatChoiceArmed()
		|| SeatPointerOnUnit() || IsInputKeyDown(EKeys::LeftMouseButton) || IsInputKeyDown(EKeys::RightMouseButton)
		|| IsInputKeyDown(EKeys::MiddleMouseButton)) return false;
	// _dragging and cursor.camera_drag_active() are the held buttons above; rig.edge: an edge-scrolling camera.
	if (const AEICameraPawn* Camera = SeatCamera(); Camera && Camera->EdgeScrolling()) return false;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen()) return false;
	if (const AEIHUD* Hud = Cast<AEIHUD>(GetHUD()))
	{
		int32 W = 0, H = 0;
		GetViewportSize(W, H);
		if (Hud->CursorOverHud(X, Y, W, H)) return false;
	}
	const AEILever* Lever = EIPickLever(*this, X, Y);
	if (!Lever) return false;
	TArray<float> Skills;
	FieldLeverActors(Skills);
	TArray<int32> QuestIds;
	SeatLeverQuestIds(QuestIds);
	return EIFormatLeverSkillTip(Data->Game(), *Lever, Skills, std::vector<int>(QuestIds.GetData(), QuestIds.GetData() + QuestIds.Num()), Lines);
}

// ---------------------------------------------------------------- spell keys

void AEICampaignViewController::FieldCyclePadTarget(int32 Step)
{
	TArray<FVector> At;
	int32 Current = -1;
	const int32 N = SeatPadTargets(At, Current);
	if (N <= 0 || At.Num() != N) return;
	TArray<double> ScreenX;
	TArray<int32> Order;
	for (int32 I = 0; I < N; ++I)
	{
		FVector2D S;
		ScreenX.Add(ProjectWorldLocationToScreen(At[I], S) ? S.X : 0.0);
		Order.Add(I);
	}
	Order.StableSort([&](int32 A, int32 B) { return ScreenX[A] < ScreenX[B]; });
	if (auto* Pad = UEIGamepadSubsystem::Get(this)) Pad->ClearSpellPoint();
	SeatChoosePadTarget(Order[ei::pad::cycleTarget(N, Order.Find(Current), Step)], FPlatformTime::Seconds() + 4.0);
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\on_off.wav"));
}

void AEICampaignViewController::FieldPadAction(const FString& Action, int32 Index, bool bModifier)
{
	if (Action == TEXT("menu"))
	{
		SeatPadMenu();
		return;
	}
	if (Action == TEXT("pointer"))
	{
		// CL-956. Let the direct tick combine the pad tap with the keyboard edge on either seat.
		if (FieldDirectView()) bPadTogglePointer = true;
		else bGamepadPointer = !bGamepadPointer;
		return;
	}
	if (Action == TEXT("perspective") || Action == TEXT("tactical"))
	{
		SeatPadView(AEIPlayerController::NextPadView(SeatPadViewMode(), Action == TEXT("tactical"), PadLastPerspective));
		return;
	}
	if (Action == TEXT("examine"))
	{
		FieldPadExamine();
		return;
	}
	if (Action == TEXT("cancel")) SeatCancelDirectInput();
	if (Action == TEXT("chat") || Action == TEXT("players"))
	{
		if (const UEICoopFrontend* Coop = UEICoopFrontend::Get(this))
			if (const TSharedPtr<SEICoopOverlay> Overlay = Coop->Overlay())
			{
				if (Action == TEXT("chat")) Overlay->OpenChat();
				else Overlay->OpenPlayers();
			}
		return;
	}
	// The wheels' shared entries.
	if (Action != TEXT("interact") && PadFieldAction(Action, Index, bModifier)) return;
	if (Action == TEXT("interact"))
	{
		SeatPadStopSteering();
		// pad_field.gd: A takes orders in the active pause (act(), a pointer click); only the direct view's
		// interact refuses while paused (direct_control.gd interact()). An open aim wheel takes the press, not the
		// field (pad_field.gd _on_action, CL-432).
		if (bAimWheelOpen || !FieldPadReady()) return;
		FieldPadInteract();
		PadAim = -1;
		return;
	}
	if (bAimWheelOpen || !FieldPadReady()) return;
	if (Action == TEXT("ring") || Action == TEXT("ringaim")) RingPick(Action, Index);
}

void AEICampaignViewController::FieldDirectPointerTick()
{
	const bool bPadPointerToggle = std::exchange(bPadTogglePointer, false);
	if (SeatDirectKeyPressed(TEXT("direct_pointer")) || bPadPointerToggle)
		FieldDirectTogglePointer();
}

void AEICampaignViewController::FieldDirectTogglePointer()
{
	// CL-499: before, the host's TickDirectView and the guest's ToggleGuestDirectPointer each wrote this sequence.
	SeatCancelDirectInput();
	SeatSetDirectPointer(!SeatDirectPointer());
	SeatCancelFieldGesture();
	SeatDirectHoldNeutral();
	++FieldDirectPointerToggles;
}

void AEICampaignViewController::FieldDirectViewChange(int32 From, int32 To)
{
	// CL-498: before, the host's TickDirectView waited for neutral only to or from tactical and cancelled the gesture;
	// the guest's TickGuestDirect always waited and kept the gesture, so a frame drag survived its view change.
	if (From == To) return;
	SeatCancelDirectInput();
	SeatSetDirectPointer(false);
	SeatCancelFieldGesture();
	if (From == 1 || To == 1) SeatDirectHoldNeutral();
	++FieldDirectViewChanges;
}

void AEICampaignViewController::FieldDirectFocusPortrait(AActor* Body)
{
	// CL-500: before, the host stopped its walk and kept a dead watched unit; the guest sent no stop, made its stick
	// wait for neutral and forgot a watched face whose figure it could not read.
	if (!Body || !FieldDirectView() || !SeatDirectHeld()) return;
	SeatStopDirectMove();
	SeatSetDirectPointer(true);
	FieldDirectWatch = Body;
}

AActor* AEICampaignViewController::FieldDirectViewTarget(AActor* Leader)
{
	if (!SeatDirectPointer()) FieldDirectWatch.Reset();
	AActor* Watched = FieldDirectWatch.Get();
	EIUnitView::Presentation Shown;
	return Watched && EIUnitView::ReadPresentation(Watched, Shown) && Shown.Alive ? Watched : Leader;
}

bool AEICampaignViewController::FieldTabIsPointer() const
{
	// direct_control.gd handle_input: in a direct view (active()) the key bound to direct_pointer is taken, and only
	// `and can_switch()` (FieldDirectSwitchReady); otherwise the key goes on to Game._key_action. Before, the host
	// asked the literal Tab whatever the binding, the guest only while it drove a unit; then (PAR-3b189a7) a Tab-bound
	// pointer still took the key when the view could not switch, and a pointer on another key let "obj" run as well.
	if (!FieldDirectView() || !FieldDirectSwitchReady()) return false;
	// CL-955. The press and release can both arrive before the field dispatches the quest action.
	for (const FKey& Key : AEIPlayerController::OptionKeysNow(TEXT("direct_pointer")))
		if (IsInputKeyDown(Key) || WasInputKeyJustPressed(Key)) return true;
	return false;
}

void AEICampaignViewController::FieldPadInteract()
{
	// CL-493: before, the host's direct A interacted (dropping a picked spell) only when usable and did nothing
	// otherwise; the guest's ran the keyboard's direct_interact, which casts a picked friendly spell on the leader.
	if (GamepadPointer())
	{
		FieldPadInteractRoute = 1;
		SeatPadPointerClick();  // _cursor_action: A is the pointer's click
		return;
	}
	if (FieldDirectView() && FieldDirectLeader() != 0 && !SeatChoiceArmed())
	{
		FieldPadInteractRoute = 2;
		FieldDirectInteract();  // pad_action: interact()
		return;
	}
	FieldPadInteractRoute = 3;
	PadAct();  // pad_action's field().act() for a targeted pick, or the field's own act()
}

int32 AEICampaignViewController::FieldHeldAim() const
{
	// Game.held_aim: the pad ring's part, the wheel's (touch_aim), then the armed key or, aim_press_once off, a held key.
	if (PadAim >= 0) return PadAim;
	if (WheelAim >= 0) return WheelAim;
	if (EIOptions::Get("aim_press_once") != 0) return ArmedAim;
	for (int32 I = 0; I < 6; ++I)
		for (const FKey& K : SeatAimKeys(I))
			if (IsInputKeyDown(K)) return I;
	return -1;
}

void AEICampaignViewController::FieldAimKeyPressed(int32 I)
{
	const int32 Was = ArmedAim;
	WheelAim = -1;  // Game.touch_aim: any new assignment replaces the wheel's
	ArmedAim = ei::options::aimPress(ArmedAim, I, SeatHasSelection());
	if (ArmedAim >= 0 && ArmedAim != Was)
	{
		// The aim takes over from a picked spell or belt item, Follow, Use / Steal and a touch Force order
		// (Game._key_action touch_force = "").
		TouchForce = 0;
		FieldTargetMode = EIFieldTargetMode::None;
		SeatCancelPendingChoice();
	}
}

bool AEICampaignViewController::FieldAimTick(bool bCovered)
{
	// The click that closed the wheel lasts only while its button is down, on every seat (CL-454): the seat's world
	// click takes its release (FieldTakeAimWheelClick); a release it never saw (a press and its release in one frame,
	// one over another window) ends here. The host's had waited for a later release; a guest's had ended only here.
	if (bAimWheelClickHeld && !IsInputKeyDown(EKeys::LeftMouseButton)) bAimWheelClickHeld = false;
	// One order on every seat (CL-383): the guest once ran its aim keys before the wheel and under the loading cover.
	const bool bWheelTook = !bCovered && FieldAimWheelTick();
	return bWheelTook || (!SeatAimKeysBlocked() && FieldAimKeysTick());
}

bool AEICampaignViewController::FieldAimKeysTick()
{
	const bool bBack = WasInputKeyJustPressed(EKeys::RightMouseButton) || WasInputKeyJustPressed(EKeys::Escape);
	// Game._unhandled_input: a right press or Esc takes the wheel's aim back.
	if (WheelAim >= 0 && bBack)
	{
		WheelAim = -1;
		FieldPressFrame = GFrameCounter;
		return true;
	}
	if (EIOptions::Get("aim_press_once") == 0)
	{
		ArmedAim = -1;
		return false;
	}
	// aim_press_once: an aim key's press arms its aim; a right press or Esc disarms it (that Esc opens no menu).
	for (int32 I = 0; I < 6; ++I)
		for (const FKey& K : SeatAimKeys(I))
			if (WasInputKeyJustPressed(K)) FieldAimKeyPressed(I);
	if ((ArmedAim >= 0 || TouchForce != 0) && bBack)
	{
		ArmedAim = -1;
		TouchForce = 0;
		FieldPressFrame = GFrameCounter;
		return true;
	}
	return false;
}

bool AEICampaignViewController::FieldAimWheelTick()
{
	const bool bOpening = !SeatAimWheelShown();
	if (bOpening)
	{
		// The direct views read the player's key from the direct page; the others hold Alt.
		TArray<FKey> Keys;
		const bool bDirect = FieldDirectAimKeys(Keys);
		if (!bDirect) Keys = {EKeys::LeftAlt, EKeys::RightAlt};
		bool bPressed = false;
		for (const FKey& K : Keys) bPressed |= WasInputKeyJustPressed(K);
		// CL-555 (-EIAimTrace): each press and what the opening asked, so a refused one names its reason.
		static const bool bTrace = FParse::Param(FCommandLine::Get(), TEXT("EIAimTrace"));
		if (bTrace && bPressed)
			UE_LOG(LogTemp, Display, TEXT("EI aim press: frame=%llu selected=%d leader=%d takes_input=%d field=%d local_ui=%d attack=%d"),
				uint64(GFrameCounter), SeatSelectedCount(), FieldDirectLeader() != 0, FieldTakesInput(), SeatFieldOpen(), EIControlGuide::LocalUIAvailable(*this),
				ei::controls::commandAllowed(SeatVillage(), ei::controls::Command::Attack));
		if (!bPressed || !FieldAimWheelMayOpen()) return false;
		AimWheelKeys = MoveTemp(Keys);
		FieldOpenAimWheel(bDirect);
	}
	else if (!FieldAimWheelMayShow())
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("EIAimTrace")))
			UE_LOG(LogTemp, Display, TEXT("EI aim close: frame=%llu leader=%d takes_input=%d"), uint64(GFrameCounter), FieldDirectLeader() != 0, FieldTakesInput());
		SeatCloseAimWheel();
		return false;
	}
	// CL-947. Both edges can arrive in one input frame. Keep the centre on a tap, and let a
	// release followed by a fresh press keep the wheel open for the new hold.
	if (!bOpening) FieldHoverAimWheel();
	bool bReleased = false;
	for (const FKey& K : AimWheelKeys) bReleased |= WasInputKeyJustReleased(K) && !IsInputKeyDown(K);
	if (bOpening && !bReleased) return false;
	if (WasInputKeyJustPressed(EKeys::RightMouseButton) || WasInputKeyJustPressed(EKeys::Escape))
	{
		SeatCloseAimWheel();
		FieldPressFrame = GFrameCounter;  // that press does nothing else
		return true;
	}
	if (WasInputKeyJustPressed(EKeys::LeftMouseButton))
	{
		FieldFinishAimWheel();
		bAimWheelClickHeld = true;  // the click's release is no click in the world
		FieldPressFrame = GFrameCounter;
		return true;
	}
	if (bReleased) FieldFinishAimWheel();
	return true;
}

void AEICampaignViewController::FieldFinishAimWheel()
{
	// finish_keyboard_aim: the wheel chooses a body part (Default: none), not an attack target; the next world click
	// spends it, or every strike of a direct view until it is taken back.
	const int32 Part = FieldAimWheelPart();
	SeatCloseAimWheel();
	CancelTouchTarget();
	WheelAim = Part;
}

void AEICampaignViewController::FieldSetGait(int32 Gait)
{
	// GameHUD.set_move_mode: a selection and the gait allowed (a village walks and runs only), the click, the order.
	if (Gait < 0 || !SeatHasSelection() || !SeatGaitAllowed(Gait)) return;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	SeatApplyGait(Gait);
}

void AEICampaignViewController::FieldToggleAggression()
{
	// GameHUD.toggle_aggression: the click, then all Defensive when all are Aggressive, else all Aggressive.
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	if (!SeatAggressionAllowed()) return;
	const int32 Now = SeatSelectionAggression();
	if (Now == -1) return;
	SeatApplyAggression(Now != 1);
}

void AEICampaignViewController::FieldRevived()
{
	// game.gd _keep_selection: without selecting somebody else's party or stealing focus from another living
	// character; the camera jumps to it and follows.
	if (SeatHasSelection() || SeatOwnLiving() != 1 || !SeatSelectFirstOwn()) return;
	SeatCameraFollowSelected();
	if (AEICameraPawn* Cam = SeatCamera())
		if (const AActor* Followed = Cam->FollowedActor()) Cam->Focus(Followed->GetActorLocation());
	++RevivedFocus;
}

void AEICampaignViewController::FieldAttachWorld()
{
	if (!SeatSelectFirstOwn()) return;
	SeatCameraFollowSelected();
	if (AEICameraPawn* Cam = SeatCamera())
	{
		if (const AActor* Followed = Cam->FollowedActor()) Cam->Focus(Followed->GetActorLocation());
		else if (Cam->IsCentring()) Cam->Focus(Cam->CentringGoal());
	}
	++WorldAttaches;
}

void AEICampaignViewController::FieldZoneView(const FString& Zone, int32 Entrance)
{
	AEICameraPawn* Cam = SeatCamera();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Cam || !Data || !Data->IsOpen()) return;
	const ei::daylight::Campaign C = ei::daylight::parseCampaign(Data->Game().text("map.txt"));
	const ei::daylight::Zone* Z = C.zone(TCHAR_TO_UTF8(*Zone.ToLower()));
	if (!Z)
		for (const ei::daylight::Zone& Each : C.zones)
			if (FString(UTF8_TO_TCHAR(Each.id.c_str())).Equals(Zone, ESearchCase::IgnoreCase)) Z = &Each;
	Cam->bInBattleZone = Z && Z->type == "game";
	// A battle zone's arrival only: a village keeps its own start view (VillageStartView, the zone's .cam).
	if (!Cam->bInBattleZone || Entrance < 1 || Entrance > int32(Z->exits.size())) return;
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	Cam->ApplyArrivalView(Z->exits[size_t(Entrance - 1)].viewDegrees, Zone.Equals(TEXT("gz20g"), ESearchCase::IgnoreCase),
		Campaign ? &Campaign->LeftBattleView : nullptr);
}

bool AEICampaignViewController::FieldBeltItem(int32 Slot, FString& Item, uint64& Holder)
{
	// CL-357: BeltStrip._process's holder for every seat: this seat's equipment view (its unit, or a guest's view of
	// its unit and record) through the one cell rule. The host kept its own copy, the guest one that refused a
	// script-held holder, and the pad wheel used the guest's on both seats.
	return EIEquipmentView::BeltCell(EIEquipmentView::Read(this), Slot, Item, Holder);
}

bool AEICampaignViewController::FieldBeltCellArmed(int32 Slot)
{
	FString Item;
	uint64 Holder = 0;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!FieldBeltItem(Slot, Item, Holder) || !Data || !Data->IsOpen() || !Data->Game().db) return false;
	const FString Spell = UTF8_TO_TCHAR(ei::shops::beltSpell(*Data->Game().db, TCHAR_TO_UTF8(*Item)).c_str());
	return !Spell.IsEmpty() && SeatBeltArmed(Holder, Item, Spell, Slot);
}

void AEICampaignViewController::FieldBeltUse(int32 Slot, bool bNow)
{
	FString Item;
	uint64 Holder = 0;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!FieldBeltItem(Slot, Item, Holder) || !Data || !Data->IsOpen() || !Data->Game().db) return;
	const ei::Database& Db = *Data->Game().db;
	const std::string Id = TCHAR_TO_UTF8(*Item);
	const std::string Spell = ei::shops::beltSpell(Db, Id);
	// The remake gates "use" before anything, with a click (Session.command_allowed; begin_belt's own check).
	if (!SeatBeltAllowed())
	{
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
		++BeltRefusals;
		return;
	}
	// BeltStrip.use: touch_aim and touch_force end first, on either path.
	CancelArmedAim();
	if (bNow)
	{
		// Targeting ends even when no hostile unit is there.
		FieldTargetMode = EIFieldTargetMode::None;
		SeatCancelPendingChoice();
		const bool bOffensive = !Spell.empty() && ei::spells::offensive(Db, Spell);
		if (bOffensive && !SeatBeltHasEnemy(Holder))
		{
			// _no_target: nomagic.wav and the item is not used.
			UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\nomagic.wav"));
			++BeltRefusals;
			return;
		}
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
		BeltUses += SeatBeltUseNow(Holder, Item, bOffensive, Slot) ? 1 : 0;
		return;
	}
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	const int32 Kind = ei::shops::quickKind(Db, Id);
	if (Kind != 5 && Kind != 8) return;
	const FString S = UTF8_TO_TCHAR(Spell.c_str());
	if (S.IsEmpty() || SeatBeltArmed(Holder, Item, S, Slot))
	{
		// A wand or potion without a spell leaves targeting; the same item again ends its choice (begin_belt).
		FieldTargetMode = EIFieldTargetMode::None;
		SeatCancelPendingChoice();
		return;
	}
	CancelTouchTarget();  // Game.begin_belt: the aim, the forced order, Follow and Use/Steal end
	SeatArmBelt(Holder, Item, S, Slot);
	++BeltPicks;
}

void AEICampaignViewController::FieldUseSpell(int32 Slot, bool bNow)
{
	FString Spell;
	bool bUsable = false;
	std::vector<ei::unitview::SpellNeed> Needs;
	// spell_slots.gd _unit := game.selected[0] (spell_slots.gd:196, 251-255), the first own living selected unit after
	// _keep_selection (game.gd:221-224): the seats' one leader (CL-450: the host had read Selected[0], a script-hidden
	// hero too, a guest its first selected record). The seat reads that caster's spell.
	const uint64 Caster = FieldDirectLeader();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Caster || !SeatSpellSlot(Caster, Slot, Spell, bUsable, Needs) || Spell.IsEmpty() || !Data || !Data->IsOpen()
		|| !Data->Game().db) return;
	if (!bUsable)
	{
		// The remake says why (the spell is dimmed until the hero can use it).
		FieldSpellRefused(Spell, Needs);
		return;
	}
	// The remake gates the cast: a village clicks (Session.command_allowed); a caster this seat may not order, nomagic
	// (CL-356: one gate and its sounds for both seats).
	if (!SeatCastAllowed() || !SeatMayOrderCaster(Caster))
	{
		UEIAudioSubsystem::Ui(this, SeatCastAllowed() ? TEXT("buttons\\battle\\nomagic.wav") : TEXT("buttons\\battle\\click.wav"));
		return;
	}
	// spell_slots.gd use: touch_aim and touch_force end first, on either path.
	CancelArmedAim();
	if (bNow)
	{
		const bool bOffensive = ei::spells::offensive(*Data->Game().db, TCHAR_TO_UTF8(*Spell));
		if (bOffensive && !SeatSpellHasEnemy(Caster))
		{
			UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\nomagic.wav"));
			++SpellRefusals;
			return;
		}
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
		// pending_spell = "": a picked spell or belt item ends, and the cast goes out at once.
		FieldTargetMode = EIFieldTargetMode::None;
		SeatCancelPendingChoice();
		SpellCastsNow += SeatCastNow(Caster, Spell, bOffensive) ? 1 : 0;
		return;
	}
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	if (SeatArmedSpell() == Spell)
	{
		SeatDisarmSpell();  // the picked spell again drops it
		return;
	}
	CancelTouchTarget();  // Game.begin_cast: the aim, Follow, Use/Steal and a picked belt item end
	SeatPickSpell(Caster, Spell);
}

void AEICampaignViewController::FieldSpellRefused(const FString& Spell, const std::vector<ei::unitview::SpellNeed>& Needs)
{
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\nomagic.wav"));
	++SpellRefusals;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIPlayGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	if (!GS || !Data || !Data->IsOpen()) return;
	// spell_slots.gd use: the refusal, then what is missing (Spells.unmet).
	const FString Lack = AEIUnit::SpellNeedsText(this, Needs);
	LastSpellRefusal = FString::Printf(TEXT("%s: %s"), UTF8_TO_TCHAR(ei::spells::title(Data->Game(), TCHAR_TO_UTF8(*Spell)).c_str()),
		*EIText::T(TEXT("Spell requirements are not met."))) + (Lack.IsEmpty() ? FString() : TEXT(" ") + Lack);
	GS->AddMessage(LastSpellRefusal);
}

void AEICampaignViewController::NoteSelfCast(uint64 Caster, const FString& Spell)
{
	SelfCastKey.Slot = -1;
	SelfCastKey.Caster = Caster;
	SelfCastKey.Spell = Spell;
	SelfCastKey.At = FPlatformTime::Seconds();
}

bool AEICampaignViewController::SelfCastKeyBlocked(uint64 Caster, const FString& Spell, double Now)
{
	// Game._self_cast_key_blocked: a burst belongs to its first self-cast.
	if (!Caster || SelfCastKey.Caster != Caster || SelfCastKey.Spell != Spell) return false;
	bool bStarted = false, bWaiting = false;
	float ClipTime = 0.0f, ClipLength = 0.0f;
	const bool bBlocked = SeatSelfCastState(Caster, Spell, bStarted, ClipTime, ClipLength, bWaiting)
		&& ei::controls::selfCastTapBlocked(bStarted, bStarted ? ClipTime : 0.0f, bStarted ? ClipLength : 0.0f, bWaiting, Now - SelfCastKey.At);
	if (!bBlocked) SelfCastKey = FSeatSpellKey();
	return bBlocked;
}

void AEICampaignViewController::FieldSpellShortcut(int32 Slot, bool bMod)
{
	const double Now = FPlatformTime::Seconds();
	FString Requested;
	// game.gd _spell_shortcut's caster := selected[0] (game.gd:927): the seats' one leader, as the slots' (CL-450: the
	// host had read its first valid selected unit, a guest its first selected record).
	const uint64 Caster = FieldDirectLeader();
	if (!Caster || !SeatCasterSpell(Caster, Slot, Requested) || Requested.IsEmpty())
	{
		LastSpellKey = FSeatSpellKey();
		return;
	}
	const bool bOption = EIOptions::Get("spell_double_tap_self") != 0;
	if (!bMod && bOption && SelfCastKeyBlocked(Caster, Requested, Now))
	{
		LastSpellKey = FSeatSpellKey();
		if (SeatArmedSpell() == Requested) SeatDisarmSpell();
		return;
	}
	const bool bArmed = SeatArmedSpell() == Requested;
	const bool bRepeated = ei::controls::spellRepeated(bMod, bOption,
		LastSpellKey.Slot == Slot && LastSpellKey.Caster == Caster && LastSpellKey.Spell == Requested, bArmed, Now - LastSpellKey.At);
	LastSpellKey = FSeatSpellKey();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (bRepeated && Data && Data->IsOpen() && Data->Game().db && !ei::spells::offensive(*Data->Game().db, TCHAR_TO_UTF8(*Requested)))
	{
		// The same target checks and order as clicking the caster's portrait; an unfit cast stays picked.
		SpellDoubleTaps += SeatCastOnCaster(Caster) ? 1 : 0;
		return;
	}
	SeatUseSpell(Slot, bMod);
	if (!bMod && SeatArmedSpell() == Requested)
	{
		LastSpellKey.Slot = Slot;
		LastSpellKey.Caster = Caster;
		LastSpellKey.Spell = Requested;
		LastSpellKey.At = Now;
	}
}

FEIDirectHint AEICampaignViewController::FieldDirectHint() const
{
	// direct_control.gd interaction_hint: a friendly armed spell offers itself to the leader; else the target's verb.
	if (SeatPendingFriendly()) return {EIText::T(TEXT("Cast on self")), {}, SeatSelfCastOk()};
	const FEISeatHintTarget T = FieldDirectHintTarget();
	if (T.bUnit) return FEIDirectHint::Unit(T.Name, T.bAlive, T.bRevivable);
	return FEIDirectHint::Object(T.Lever, T.bExit);
}

FString AEICampaignViewController::FieldPadVerb(int32* Cursor) const
{
	// gamepad_controller.gd verb(): the pad's soft target as a click would take it.
	const FEISeatClick S = FieldPadClick();
	ei::controls::Click T;
	T.lever = S.bLever;
	T.unit = S.bUnit;
	T.alive = S.bAlive;
	T.revivable = !S.bAlive && S.bRevivable;
	T.hostile = S.bAlive && S.bHostile;
	return EIGamepadRing::Verb(T, StripFollowOn(), StripScienceOn(), SeatChoiceArmed(), Cursor);
}

bool AEICampaignViewController::FieldWheelShown() const
{
	const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(this);
	return SeatAimWheelShown() || (Pad && Pad->WheelOpen());
}

bool AEICampaignViewController::FieldTutorialUsable() const
{
	// tutorial_panel.gd _usable on either seat (ONE-d00bcce): game.my_units() not empty, not a village
	// (shop_available), no aim wheel, nothing over the field (hud.blocks_camera: the journal, wiki, item info, the
	// offers, the camp; a talk, a film) and no screen of the seat's own (its menus, the route map, loading).
	return SeatOwnLiving() > 0 && !SeatVillage() && !FieldWheelShown() && SeatWorldReady() && !FieldScreenUp()
		&& EIControlGuide::LocalUIAvailable(*this);
}

bool AEICampaignViewController::FieldVillageName(FString& Title, float& X, float& Y) const
{
	// VillageName._process on every seat (CL-363): shop_available, not hud.blocks_input, then pick_hover's living,
	// talk-ready unit with a title (the authority's UEIBriefingSubsystem::VillagePersonaReady). The pointer off the
	// interface is AEIHUD::DrawVillageName's. The pointer is the seat's field pointer (FieldPointerAt; village_name.gd:50
	// reads the peer's one pointer), CL-424: the host's own primitive had read its shown mouse alone, without a placed
	// pointer or mouse look's crosshair, a guest's FieldPointerAt.
	Title.Reset();
	int64 ScriptId = 0;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !SeatVillage() || !SeatWorldReady() || FieldScreenUp() || !EIControlGuide::LocalUIAvailable(*this) || !FieldPointerAt(X, Y)
		|| !SeatHoverPersona(ScriptId)) return false;
	const FString* Found = Data->VillagePersona(ScriptId);
	if (Found) Title = *Found;
	return Found != nullptr;
}

void AEICampaignViewController::FieldSeatMessage(const FString& Text, const FLinearColor& Color)
{
	// Session._on_event "msg" / "loot_copy": message.emit -> GameHUD.log_msg, the same on every seat. CL-217: the
	// host's "found ... you get a copy too" line went to the co-op overlay's notice under the top panel, a guest's
	// to its field log.
	AEIPlayGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	// GameHUD.log_msg: a running conversation shows the line too.
	if (UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(this)) Briefings->Note(Text);
	if (GS) GS->AddFieldMessage(Text, Color);
	// One place per line: the field log's bar shows the newest message closed as well as open, so a shown log is
	// enough whichever tab it shows (2026-11-16: every loot copy read twice; GitHub #286: the collected items tab
	// sent every line to the chat overlay too); without one the overlay's notice line shows it.
	const AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	if (!ei::hud::messageNoticeToo(GS && Hud && SeatFieldLogReady(), Hud && Hud->IsFieldLogShown(), Hud ? Hud->MessageLog().mode : 0)) return;
	// CL-553: the overlay only. Notice writes a session notice into the field log (AUD-551d325), so through it every
	// line of a seat with its log hidden was written twice.
	if (UEICoopFrontend* Frontend = UEICoopFrontend::Get(this)) Frontend->OverlayNotice(Text);
}

void AEICampaignViewController::FieldSeatQuestNote(const FString& Label, const FString& Quest, int32 Objective, int32 SoundPriority, bool bBird)
{
	// The one rule for a quest note on every seat (CL-253: the guest's copy had lost the quest colour).
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	if (!Script) return;
	if (bBird)
		if (AActor* Hero = SeatBirdHero(); Hero && AEIQuestBird::Visit(this, Hero)) ++Script->QuestBirds;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (Label.IsEmpty() || !Data || !Data->IsOpen()) return;
	// GameHUD._play_quest_sound, the next frame (UEIScriptSubsystem::PlayQuestSound on either seat).
	Script->QuestSoundPending = FMath::Max(Script->QuestSoundPending, FMath::Clamp(SoundPriority, 0, 3));
	const ei::play::QuestDoc& Doc = Script->QuestDoc(TCHAR_TO_UTF8(*Quest));
	std::string Title = Doc.title;
	if (Objective >= 0)
	{
		const auto O = Doc.objectives.find(Objective);
		Title = O != Doc.objectives.end() ? O->second.title : std::string();
	}
	ei::play::QuestVar Var;
	Var.objective = Objective;
	const FString Line = Data->TextLine(Label).TrimStartAndEnd() + TEXT(" ") + UTF8_TO_TCHAR(Title.c_str());
	// game.exe 636990 adds the line to the messages page's text (700d0c) whichever tab the text window shows, and to the
	// visible log (65cef0) only while it shows the messages (its mode 0); ei-rebuild ui_battle.cpp: pageTexts[0] +=,
	// then AddText on page 0. The field log draws the messages only on that tab, so the line is stored either way: hidden
	// under Collected Items, in the history back on Messages (as pickup lines, Q-84). PAR-747bc60: AUD-6fc8677 had
	// dropped the line under Collected Items for good. The dial's pulse and the sound's priority are set either way.
	FieldSeatMessage(Line, FLinearColor(FColor::FromHex(FString::Printf(TEXT("%06X"), ei::play::questNoteColor(Var)))));
	Script->JournalNoteLines.Add(Line);
	++Script->JournalNotes;
}

void AEICampaignViewController::FieldSeatSmile(const AActor* Body)
{
	// SmileFaces.show {"uid"}: the receiving seat's own option decides; its faces show the smile when the body is one of
	// theirs (the Kill acknowledgement's face, 4 s).
	if (!Body || EIOptions::Get("smile_faces") == 0) return;
	++SeatSmiles;
	if (AEIPortraits* Faces = AEIPortraits::Find(GetWorld())) Faces->AcknowledgeView(Body, ei::smiles::Code);
}
void AEICampaignViewController::FieldSeatSmileParty(int64 Party)
{
	// SmileFaces.show {"to"}: this seat's living units (game.my_units()) when the party is its own or every player's.
	if (Party >= 0 && Party != SeatLocalPlayer()) return;
	TArray<uint64> Units;
	SeatOwnLivingUnits(Units);
	for (const uint64 Unit : Units) FieldSeatSmile(SeatOwnBody(Unit));
}
void AEICampaignViewController::FieldSeatSmileCopy()
{
	// SmileFaces.copy: a shared loot copy's taker is this seat's own living hero.
	FieldSeatSmile(SeatBirdHero());
}
void AEICampaignViewController::FieldSeatPickedUp(const TArray<FString>& Ids, const TArray<int32>& Counts, int32 Money)
{
	// The one rule for a find's lines on every seat (CL-218: the host's and the guest's copies had drifted apart).
	AEIPlayGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	for (int32 I = 0; I < Ids.Num(); ++I)
	{
		// The zone's trophies (GitHub #194) are this player's finds: the Collected Items view lists them.
		if (GS) GS->AddTrophy(Ids[I], Counts.IsValidIndex(I) ? FMath::Max(1, Counts[I]) : 1);
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen()) return;
	const FString Label = Data->TextLine(TEXT("string combat_picked_up"));
	for (int32 I = 0; I < Ids.Num(); ++I)
	{
		// PAR-c7239fd: a stack is the localised format_item2 '%s "%s" (%d)' (item_texts.cpp:137-142), as the
		// Collected Items tab shows it (before: an English " x%d" suffix).
		FieldSeatMessage(Label + TEXT(" ") + Data->ItemLogText(Ids[I], Counts.IsValidIndex(I) ? FMath::Max(1, Counts[I]) : 1));
	}
	if (Money > 0)
	{
		const FString Fmt = Data->TextLine(TEXT("string format_money"));
		FieldSeatMessage(Label + TEXT(" ") + (Fmt.Contains(TEXT("%d")) ? Fmt.Replace(TEXT("%d"), *FString::FromInt(Money)) : FString::Printf(TEXT("%s (%d)"), *Fmt, Money)));
	}
}

void AEICampaignViewController::FieldEscAction(const FString& Action)
{
	if (Action == TEXT("resume"))
	{
		SeatCloseEsc();
	}
	else if (Action == TEXT("players") && SeatCanManageGame())
	{
		// GameHUD.open_players: the host's player list with Kick / Ban.
		SeatCloseEsc();
		SeatOpenPlayers();
	}
	else if (Action == TEXT("quicksave") || Action == TEXT("quickload"))
	{
		// The pad's shortcuts in the Esc menu: the quick keys' actions, the menu closed first when allowed.
		const bool bSave = Action == TEXT("quicksave");
		if (FieldQuickAllowed(bSave)) SeatCloseEsc();
		FieldQuick(bSave);
	}
	else if (Action == TEXT("save") || Action == TEXT("load"))
	{
		const bool bSave = Action == TEXT("save");
		if (SeatCanManageGame())
		{
			SeatOpenSaveLoad(bSave);
		}
		else
		{
			const bool bAllowed = FieldQuickAllowed(bSave);
			FieldQuick(bSave, true);
			if (bAllowed) SeatCloseEsc();
		}
	}
	else if (Action == TEXT("exit"))
	{
		// (menu, "quit", "quit_msg"): yes leaves to the main menu (a guest leaves the session and the host's game
		// goes on); the cross stays in the Esc menu.
		SEIMessageBox* Box = SeatEscBox();
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		if (!Box || Box->IsUp() || !Data || !Data->IsOpen()) return;
		SeatEscCovered(true);
		TWeakObjectPtr<AEICampaignViewController> Self(this);
		Box->Ask(Data->TextLine(TEXT("string quit")), Data->TextLine(TEXT("string quit_msg")), false, [Self](bool bYes)
		{
			AEICampaignViewController* Seat = Self.Get();
			if (!Seat) return;
			if (bYes) Seat->SeatQuitConfirmed();
			else Seat->SeatEscCovered(false);
		});
	}
	else if (Action == TEXT("options"))
	{
		FieldOpenOptions();
	}
	else
	{
		SeatEscNotPorted();
	}
}

// Game.order_on in town sends the pointer's ground to the first living own party member.
void AEICampaignViewController::FieldVillageWalk(const FVector& Ground, bool bRun, TFunctionRef<void(uint64, const FVector&, bool)> Move)
{
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	if (!Mine.IsEmpty()) Move(Mine[0], Ground, bRun);
}

void AEICampaignViewController::FieldCycleParty(int32 Step)
{
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	if (Mine.IsEmpty()) return;
	TArray<TPair<uint64, bool>> Units;
	uint64 Leader = 0;
	float Health = 0, MaxHealth = 0;
	int32 Level = 0;
	SeatPadFeedback(Units, Leader, Health, MaxHealth, Level);  // the pad's leader (direct control or the first living selected)
	const int32 I = Mine.IndexOfByKey(Leader);
	const uint64 Next = Mine[I >= 0 ? ((I + Step) % Mine.Num() + Mine.Num()) % Mine.Num() : 0];
	GamepadStopSteering();
	SeatSelectOnlySaid(Next);
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\on_off.wav"));
	FVector At;
	if (AEICameraPawn* Cam = SeatCamera(); Cam && SeatUnitFeet(Next, At)) Cam->Focus(At);
	SeatClearPadTarget();
}

bool AEICampaignViewController::FieldForcedOn(ei::controls::Forced Mode, const FEIForcedTarget& On, const FVector* Ground, bool bRun, int32 Aim)
{
	// game.gd forced_on, one rule on every seat (CL-333).
	const bool bVillage = SeatVillage();
	FieldForcedLast = FEIForcedOrder();
	if (Mode == ei::controls::Forced::Alt)
	{
		// to := u.pos if u else g; a ground point is tagged as an exit click (_tag_exit_click).
		if (!On.Unit && !Ground) return false;
		const bool bGround = !On.Unit;
		FieldForcedLast = FEIForcedOrder{bGround ? EIForcedOrder::MoveGround : EIForcedOrder::Move, On.Unit, bGround ? *Ground : On.Feet, bRun, -1};
		SeatForcedMove(FieldForcedLast.At, bRun, bGround);
		return true;
	}
	if (On.Unit && On.bAlive)
	{
		// A living unit is attacked at that part, whatever its side.
		if (!ei::controls::commandAllowed(bVillage, ei::controls::Command::Attack)) return true;
		FieldForcedLast = FEIForcedOrder{EIForcedOrder::Attack, On.Unit, On.Feet, bRun, Aim};
		SeatForcedAttack(On, bRun, Aim);
		return true;
	}
	if (!Ground || !ei::controls::commandAllowed(bVillage, ei::controls::Command::Move, 2, true)) return false;
	FieldForcedLast = FEIForcedOrder{EIForcedOrder::Swarm, 0, *Ground, bRun, Aim};
	SeatForcedSwarm(*Ground, bRun, Aim);
	return true;
}

bool AEICampaignViewController::FieldOrderOn(uint64 Unit, AActor* Body, bool bAdd, bool bDouble, bool bPointer)
{
	// game.gd order_on, one flow on every seat (CL-338).
	ei::controls::Click C;
	FieldClickFacts(Unit, C);
	C.unit = Unit != 0;
	C.add = bAdd;
	// PAR-2baef0c: a lever flagged 0xBBAC0007 is no plain click's target (game.exe 0x63923a: the click moves).
	AEILever* Lever = C.village || !bPointer ? nullptr : EIDirectUseLever(SeatPointerLever());
	C.lever = Lever != nullptr;
	FVector Ground;
	const bool bGround = bPointer && SeatPointerGround(Ground);
	const ei::controls::Order Order = ei::controls::orderOn(C);
	if (Order == ei::controls::Order::Select)
	{
		FieldSelectClicked(Unit, Body, bAdd, bDouble);
		return true;
	}
	if (Order == ei::controls::Order::VillageMove)
	{
		if (!bGround) return false;
		FieldVillageWalk(Ground, bDouble, [this](uint64 Id, const FVector& Goal, bool bRun) { SeatVillageMove(Id, Goal, bRun); });
		return true;
	}
	// Revive, talk, loot, attack, the move to a unit or the lever beside it: the authority decides on its own facts.
	if (C.unit) return SeatClickOrder(Unit, Body, bAdd, bDouble, bGround ? &Ground : nullptr, Lever);
	if (Order == ei::controls::Order::Lever) return SeatUseLever(*Lever, bDouble);
	return Order == ei::controls::Order::Move && bGround && SeatGroundMove(Ground, bDouble);
}

void AEICampaignViewController::FieldWorldClick(const FVector2D& A, const FVector2D& B, bool bBox, bool bAdd)
{
	// game.gd _unhandled_input's release, _cast_at and _click on every seat (CL-494). The click spends the armed and
	// wheel aims; a frame is no click and leaves them for the next one (PAR-6abb653: game.gd's framed release runs only
	// _box_select, pad_field.gd finish_keyboard_aim "Only the next world click consumes it").
	bool bSpendsAim = true;
	ON_SCOPE_EXIT
	{
		if (!bSpendsAim) return;
		ArmedAim = -1;
		WheelAim = -1;
	};
	const bool bSelection = SeatHasSelection();
	const int32 Aim = FieldHeldAim();
	const ei::controls::Forced Force = ei::controls::forcedMode(bSelection,
		IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt), Aim,
		IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl), TouchForce);
	FEIForcedTarget On;
	// A picked spell or belt item, Follow or Use/Steal: the click is theirs (Game._cast_at) unless a forced order is
	// held, and then they stay picked (CL-382).
	if (ei::controls::pickedTakesClick(Force, !SeatArmedSpell().IsEmpty(), SeatBeltPicked(), StripFollowOn(), StripScienceOn()))
	{
		const bool bDouble = SeatClickDouble();
		SeatFieldUnit(On);
		if (StripFollowOn())
		{
			SetFieldTargetMode(EIFieldTargetMode::Follow, false);
			SeatFollowClick(On);
			return;
		}
		if (StripScienceOn())
		{
			SetFieldTargetMode(EIFieldTargetMode::Science, false);
			FieldScienceOn(On.Unit, On.Body, bDouble, nullptr, true);  // CL-343
			return;
		}
		FVector Ground;
		const bool bGround = SeatPointerGround(Ground);
		SeatCastClick(On, bGround ? &Ground : nullptr);
		return;
	}
	if (bBox)
	{
		// PAR-67988e6: the first own unit inside the frame says "Selected" (ei-rebuild ui_battle.cpp:677-703 box
		// LeftUp: Speech(unitAt(first), Selected)); before, silent.
		uint64 First = 0;
		AActor* FirstBody = nullptr;
		if (SeatBoxSelect(A, B, bAdd, First, FirstBody)) FieldSaySelected(First, FirstBody);
		bSpendsAim = false;
		return;
	}
	const bool bDouble = SeatClickDouble();
	SeatFieldUnit(On);
	// Game._click: a key-armed aim is used only on a living unit.
	if (ei::controls::armedAimCancels(ArmedAim >= 0, bSelection, On.Unit && On.bAlive))
	{
		return;
	}
	if (Force != ei::controls::Forced::None)
	{
		TouchForce = 0;  // Game._click: the forced click spends the touch force
		// The ground under the pointer when the rule may need it: Alt's move without a unit, else no living unit.
		FVector Ground;
		const bool bNeedGround = Force == ei::controls::Forced::Alt ? !On.Unit : !On.bAlive;
		const bool bGround = bNeedGround && SeatPointerGround(Ground);
		FieldForcedOn(Force, On, bGround ? &Ground : nullptr, bDouble, Aim);
		return;
	}
	FieldOrderOn(On.Unit, On.Body, bAdd, bDouble, true);
}

void AEICampaignViewController::FieldSelectClicked(uint64 Unit, AActor* Body, bool bAdd, bool bDouble)
{
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\on_off.wav"));
	if (bDouble)
	{
		SeatFollowFace(Unit, Body);  // the first click selected it
		return;
	}
	if (SeatSelectClicked(Unit, Body, bAdd)) FieldSaySelected(Unit, Body);
}

int32 AEICampaignViewController::FieldExitShown(int32 Exit) const
{
	// Open for this seat (white); open but not for this seat (amber); closed by the story (red). A guest's way back
	// from the base leads whatever the base's lock (GitHub #314 stage 2).
	if (SeatLeadsExit(Exit)) return 0;
	return SeatLabelExitOpen(Exit) ? 2 : 1;
}

uint64 AEICampaignViewController::FieldDirectLeader() const
{
	TArray<uint64> Selected;
	SeatOwnSelectedLiving(Selected);
	return Selected.IsEmpty() ? 0 : Selected[0];
}

const ei::enemybars::InputUse* AEICampaignViewController::FieldInputUse()
{
	// PadInput.active and TouchInput.enabled, one read on every peer (enemy_bars.gd:67-74; CL-440: the enemy bars read
	// the host's LastInputUse and a guest's GuestEnemyBarDevices). The seat brings its own feed in, then the record.
	SeatRefreshInputUse();
	return SeatInputUse();
}

int32 AEICampaignViewController::FieldViewFor(int32 ControlMode)
{
	// direct_control.gd active(): wants(control_mode, PadInput.enabled() and PadInput.active == "pad") on every peer
	// (direct_control.gd:138-148). CL-448: the host had asked its record (LastInputUse().pad), a guest its pad's drive
	// (Pad->Driving()); both read the seat's input in use now (FieldInputUse, CL-440). No record: the keyboard.
	const ei::enemybars::InputUse* Use = FieldInputUse();
	return ei::camera::viewFor(ControlMode, Use && Use->pad);
}

bool AEICampaignViewController::FieldDirectView() const
{
	return ei::controls::directView(SeatPadViewMode());
}

bool AEICampaignViewController::FieldEnemyBarDirect(bool& bFirstPerson, const AActor*& Leader) const
{
	// enemy_bars.gd active() and entries(): direct := game.direct.active() (enemy_bars.gd:86, 117), a chosen direct view
	// with or without a leader (direct_control.gd:146-148); first person (control_mode 3, direct_control.gd:142-143)
	// leaves the leader's own bar out (enemy_bars.gd:135). CL-449: the host had asked its chosen view, a guest its view
	// with its leader drawn, so a guest's bars went off in a direct view without one.
	const bool bDirect = FieldDirectView();
	bFirstPerson = bDirect && SeatPadViewMode() == 3;
	Leader = FieldDirectBody();
	return bDirect;
}

void AEICampaignViewController::FieldLeverActors(TArray<float>& Skills) const
{
	// Game.world_tooltip on either seat (CL-361): a direct view without the pointer asks direct.leader() alone (none
	// without one); any other view every living own selected unit (Session.lever_requirement skips the fallen).
	TArray<uint64> Own;
	SeatOwnSelectedLiving(Own);
	const int32 Acting = ei::controls::leverTipActors(SeatPadViewMode(), SeatDirectPointer(), Own.Num());
	for (int32 I = 0; I < Acting; ++I)
		if (float Skill = 0.0f; SeatLeverSkill(Own[I], Skill)) Skills.Add(Skill);
}

void AEICampaignViewController::FieldPadWalkStart(const FVector& LeaderAt)
{
	AEICameraPawn* Cam = SeatCamera();
	if (Cam && AEICameraPawn::ModernStyle() && !Cam->IsFollowing() && EIOptions::Get("cam_follow") == 1) Cam->Focus(LeaderAt);
}

void AEICampaignViewController::FieldSteerStart(uint64 Leader, const FVector* PadAt)
{
	// On the steering's first frame only (the host's ApplyDirectSteering start, a guest's first moving send, the
	// pad walk's start): one order, then the followers keep walking after the leader on their own.
	SeatFollowLeader(Leader);
	if (PadAt) FieldPadWalkStart(*PadAt);
}

void AEICampaignViewController::FieldPadTacticalStep(UEIGamepadSubsystem& Pad, bool bSteer, float Dt)
{
	// pad_field.gd _process (CL-381): takes_input, then outside a direct view game.rig.pad_turn / pad_zoom from the
	// right stick and _update_target each 0.12 s; neither waits for a unit to steer.
	AEICameraPawn* Cam = SeatCamera();
	// The keyboard aim wheel holds the frame on every seat (pad_field.gd _process returns while _keyboard_aim; CL-419:
	// only the host's field check had asked it), then takes_input (FieldTakesInput, the wheel's gate's too).
	if (!bSteer || !Cam || FieldDirectView() || bAimWheelOpen || !FieldTakesInput())
	{
		// pad_turn goes back to 0 each frame there; the keys keep their own turn.
		if (bFieldPadTurned && Cam) Cam->SetTurnInput(0.0f);
		bFieldPadTurned = false;
		return;
	}
	// A held spell point keeps the target it started from.
	if (!Pad.SpellPoint().IsSet() && Pad.TargetRefreshDue(FPlatformTime::Seconds()))
	{
		SeatUpdatePadTarget(EIGamepadRing::GroundDirection(Cam, Pad.State.movement()));
		++FieldPadTargetRefreshes;
	}
	const auto Aim = ei::pad::stick(Pad.State.axes[0], Pad.State.axes[1], false, Pad.State.config);
	Cam->SetTurnInput(float(Aim.x));
	bFieldPadTurned = true;
	if (FMath::Abs(Aim.y) > .01) Cam->Zoom(float(-Aim.y * 4 * Dt));
}

void AEICampaignViewController::FieldKeepRevivedFocus()
{
	// game.gd "revived": any own unit that lay dead last tick and lives again (the host's party or a guest's hero
	// and companions alike) runs _keep_selection (ONE-revive).
	TArray<TPair<uint64, bool>> States;
	SeatOwnUnitStates(States);
	bool bRisen = false;
	TSet<uint64> Dead;
	for (const auto& S : States)
	{
		if (!S.Value) Dead.Add(S.Key);
		else if (FieldDeadLastTick.Contains(S.Key)) bRisen = true;
	}
	FieldDeadLastTick = MoveTemp(Dead);
	if (bRisen) FieldRevived();
}

void AEICampaignViewController::FieldAskLeave(int32 Exit, const FString& Note)
{
	// GameHUD._show_leave_box on either seat: "leave_zone" / "leave_zone_msg", not over the seat's Esc menu, its
	// end-of-game notice or another box (ONE-leave). A refusal still answers (a guest's host waits for it).
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	SEIMessageBox* Box = Data && Data->IsOpen() && SeatLeaveBoxMayShow() ? SeatLeaveBox() : nullptr;
	if (!Box || Box->IsUp())
	{
		SeatLeaveAnswered(Exit, false, false);
		return;
	}
	const auto Text = [Data](const char* Key) { return FString(UTF8_TO_TCHAR(Data->Game().text(std::string("string ") + Key).c_str())).TrimStartAndEnd(); };
	SeatLeaveBoxOpened();
	TWeakObjectPtr<AEICampaignViewController> Self(this);
	const FString Message = Note.IsEmpty() ? Text("leave_zone_msg") : Text("leave_zone_msg") + TEXT("\n\n") + Note;
	Box->Ask(Text("leave_zone"), Message, false, [Self, Exit](bool bYes)
	{
		AEICampaignViewController* Seat = Self.Get();
		if (!Seat) return;
		if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetAllUserFocusToGameViewport();
		Seat->SeatLeaveAnswered(Exit, bYes, true);
	});
}

EMouseLockMode AEICampaignViewController::FieldMouseLock()
{
	// GameData.free_mouse_mode on either seat (CL-386): the pointer outside mouse look, confined by option
	// confine_mouse (the development profile keeps it free). Mouse look's lock is the same rule's (EIDirectInput).
	return EIDirectInput::LookLockMode(false, EIOptions::Get("confine_mouse"));
}

void AEICampaignViewController::FieldInputMode()
{
	// The field's input mode on either seat (CL-386): game and UI, the pointer kept during capture, the lock above.
	FieldInputLock = FieldMouseLock();
	FInputModeGameAndUI Mode;
	Mode.SetLockMouseToViewportBehavior(FieldInputLock);
	Mode.SetHideCursorDuringCapture(false);
	SetInputMode(Mode);
	++FieldInputModes;
}

void AEICampaignViewController::FieldApplyMouse()
{
	// GameData.apply_mouse_mode after an options change, either seat (CL-386): the lock follows at once.
	if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
	{
		Viewport->SetMouseLockMode(FieldMouseLock());
	}
	++FieldMouseApplies;
}

void AEICampaignViewController::FieldTouchActions(TSharedPtr<SEITouchActions>& Bar, TFunctionRef<TSharedRef<SEITouchActions>()> Make)
{
	// GameHUD's TouchActions (game_hud.gd) on either seat (CL-386): on a phone or handheld, or -EITouch; above the
	// HUD, once. The seat makes its own bar (the host's controller, a guest's session controller).
	if (!IsLocalController() || !SEITouchActions::Enabled() || Bar.IsValid()) return;
	if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
	{
		Bar = Make();
		Viewport->AddViewportWidgetContent(Bar.ToSharedRef(), 1700);
	}
}

bool AEICampaignViewController::FieldMayLoot(int64 BodyOwner) const
{
	return ei::lmp::bodyLootable(BodyOwner, SeatLocalPlayer());
}

bool AEICampaignViewController::FieldPadUnits(uint64 Leader, FVector& LeaderAt, TArray<FEISeatPadUnit>& Out) const
{
	// pad_field.gd _candidates' units on every seat (CL-429): each unit the seat shows and the leader itself (the shared
	// candidates score it apart, leaderTargetScore, CL-439), with this player's facts for that leader. CL-995: the host
	// and a guest each built these from their own units (the host's place the body's centre, a guest's the feet).
	FEISeatUnit Lead;
	if (!Leader || !SeatLeads(Leader) || !SeatUnit(Leader, Lead)) return false;
	LeaderAt = Lead.Feet;
	TArray<uint64> Keys;
	SeatUnits(Keys);
	for (const uint64 Key : Keys)
	{
		FEISeatUnit U;
		if (!SeatUnit(Key, U) || !U.Body || (Key != Leader && !U.bShown)) continue;
		FEISeatPadUnit& P = Out.AddDefaulted_GetRef();
		P.Unit = Key;
		P.Body = U.Body;
		P.At = U.Feet;
		P.bAlive = U.bAlive;
		P.bEnemy = U.bAlive && SeatHostileTo(Leader, Key);
		P.bTalkable = FieldUnitTalkable(U);
		P.bMine = FieldUnitMine(U);
		P.bPlayerUnit = U.bParty;
		P.bSelected = U.bSelected;
		P.bLootable = FieldUnitLootable(U);
		P.bRevivable = FieldUnitRevivable(U);
	}
	return true;
}

void AEICampaignViewController::FieldLabelUnits(uint64 Leader, TArray<FEISeatLabelUnit>& Out) const
{
	// WorldLabels.entries' units on every seat (CL-458): each unit the seat shows, with this player's facts for the pad's
	// leader. CL-995: a guest took its player from its record as it came (none for the host's companion, so it showed
	// no label over it); its own companion never talked.
	TArray<uint64> Keys;
	SeatUnits(Keys);
	for (const uint64 Key : Keys)
	{
		FEISeatUnit U;
		if (!SeatUnit(Key, U) || !U.bShown) continue;
		FEISeatLabelUnit& L = Out.AddDefaulted_GetRef();
		L.Feet = U.Feet;
		L.Name = U.Name;
		L.bAlive = U.bAlive;
		L.bParty = U.bParty;
		L.Owner = FieldUnitPlayer(U);
		L.bHostile = U.bAlive && SeatHostileTo(Leader, Key);
		L.bTalkable = FieldUnitTalkable(U);
		L.bLootable = FieldUnitLootable(U);
		L.bRevivable = FieldUnitRevivable(U);
	}
}

bool AEICampaignViewController::FieldInteractUnitAt(const FVector2D& At, uint64 Skip, FEISeatInteractUnit& Out) const
{
	// FieldCrosshairUnit's unit (CL-460): the one the seat shows at the point, Skip never picked, with this player's facts.
	const uint64 Key = SeatUnitAtScreen(At, Skip);
	FEISeatUnit U;
	if (!Key || !SeatUnit(Key, U)) return false;
	Out.Unit = Key;
	Out.Body = U.Body;
	Out.Feet = U.Feet;
	Out.bAlive = U.bAlive;
	Out.bTalkable = FieldUnitTalkable(U);
	Out.bLootable = FieldUnitLootable(U);
	Out.bRevivable = FieldUnitRevivable(U);
	return true;
}

bool AEICampaignViewController::FieldRingUnit(FEISeatRingUnit& Out) const
{
	// The ring target's unit (CL-446) with this player's facts for its leader (pad_field.gd _ring_entries).
	const uint64 Key = SeatRingTargetKey();
	FEISeatUnit U;
	if (!Key || !SeatUnit(Key, U)) return false;
	Out.Name = U.Name;
	Out.bAlive = U.bAlive;
	Out.bOwn = FieldUnitMine(U);
	Out.bHostile = U.bAlive && SeatHostileTo(FieldDirectLeader(), Key);
	Out.bTalkable = FieldUnitTalkable(U);
	Out.bLootable = FieldUnitLootable(U);
	Out.bRevivable = FieldUnitRevivable(U);
	return true;
}

FEISeatClick AEICampaignViewController::FieldPadClick() const
{
	// pad_field.gd _verb's target: the soft target's unit or object, hostile to the leader (CL-423).
	FEISeatClick T;
	const AEILever* Lever = nullptr;
	const uint64 Key = SeatPadTargetKey(Lever);
	T.bLever = Lever != nullptr;
	FEISeatUnit U;
	if (Key && SeatUnit(Key, U))
	{
		T.bUnit = true;
		T.bAlive = U.bAlive;
		T.bRevivable = FieldUnitRevivable(U);
		T.bHostile = U.bAlive && SeatHostileTo(FieldDirectLeader(), Key);
	}
	return T;
}

bool AEICampaignViewController::FieldPadTargetShown(FEISeatPadMark& Out) const
{
	// The pad's soft target as the seat shows it (CL-339): its unit, else its object (false: none).
	const AEILever* Lever = nullptr;
	const uint64 Key = SeatPadTargetKey(Lever);
	FEISeatUnit U;
	if (Key && SeatUnit(Key, U))
	{
		Out.Unit = Key;
		Out.Body = U.Body;
		Out.Feet = U.Feet;
		Out.bAlive = U.bAlive;
		Out.Name = U.Name;
		return true;
	}
	Out.Lever = Lever;
	return Out.Lever != nullptr;
}

FEISeatHintTarget AEICampaignViewController::FieldDirectHintTarget() const
{
	// The direct view's hint target (CL-358): the shared interaction target's unit, object or exit.
	FEISeatHintTarget Out;
	const FEIDirectInteraction T = FieldDirectInteractionTarget(true);
	FEISeatUnit U;
	if (T.Unit && SeatUnit(T.Unit, U))
	{
		Out.bUnit = true;
		Out.Name = U.Name;
		Out.bAlive = U.bAlive;
		Out.bRevivable = FieldUnitRevivable(U);
	}
	Out.Lever = T.Lever.Get();
	Out.bExit = T.Exit >= 0;
	return Out;
}

void AEICampaignViewController::FieldClickFacts(uint64 Unit, ei::controls::Click& C) const
{
	// game.gd order_on's facts (CL-338) on every seat: the village, a selection, the clicked unit's life, this player's
	// own (fallen too: Shift toggles a fallen own unit), talk, loot, hostility to the first selected unit and a revive.
	// CL-995: a guest had filled only some of these and left the rest to the authority.
	C.village = SeatVillage();
	C.selection = SeatSelectedCount() > 0;
	C.unit = Unit != 0;
	FEISeatUnit U;
	if (!Unit || !SeatUnit(Unit, U)) return;
	C.alive = U.bAlive;
	C.own = FieldUnitMine(U);
	C.talkable = FieldUnitTalkable(U);
	C.talkReady = U.bAlive && C.village && U.bTalkReady;
	C.lootable = FieldUnitLootable(U);
	C.hostile = U.bAlive && SeatHostileTo(SeatFirstSelected(), Unit);
	C.revivable = FieldUnitRevivable(U);
}

void AEICampaignViewController::FieldCursorUnit(uint64 Unit, ei::cursor::FieldHover& F) const
{
	// game.gd _update_cursor's unit (CL-365): any party's, selected here, hostile to the first selected unit
	// (world.is_enemy(selected[0], u), CL-422), one to help up or talk to.
	FEISeatUnit U;
	if (!Unit || !SeatUnit(Unit, U)) return;
	F.unit = true;
	F.unitDead = !U.bAlive;
	F.unitOwn = U.bParty;
	F.unitSelected = U.bSelected;
	F.unitHostile = SeatHostileTo(SeatFirstSelected(), Unit);
	F.revive = FieldUnitRevivable(U);
	F.talkable = U.bTalks;
}
