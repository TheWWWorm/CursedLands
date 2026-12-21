// The field controls every co-op seat shares: Game._key_action's keys, the touch target's cancel, Follow and
// Use/Steal arming, and the pad's B. The host's AEIPlayerController and a guest's AEICoopSessionPlayerController
// both run this code; each supplies only the Seat* primitives (how it selects, orders and reads its units).
// Change behaviour here, never in one seat's primitive, so the seats cannot drift apart.
#include "EICampaignViewController.h"
#include "EICoopCommandFacade.h"
#include "EIFormats_coop_hud.h"
#include <utility>
#include "EIAudioSubsystem.h"
#include "EIBeltCast.h"
#include "EIBriefings.h"
#include "EICameraPawn.h"
#include "EICampaignSubsystem.h"
#include "EIFormats_controls.h"
#include "EIFieldInput.h"
#include "Components/InputComponent.h"
#include "EIGfxDetect.h"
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
#include "EISaveGame.h"
#include "EIFormats.h"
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
#include "EICoopSessionSubsystem.h"
#include "EICoopGuest.h"
#include "EICoopSessionPlayerController.h"
#include "EIGamepadSubsystem.h"
#include "EINetworkPanel.h"
#include "EICoopFrontend.h"
#include "EIControlGuide.h"
#include "EIWiki.h"
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "EISideQuestsPanel.h"
#include "EIMessageBox.h"
#include "EISeatScreens.h"
#include "EIPlayGameMode.h"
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

const TMap<FString, FString>& AEICampaignViewController::FieldKeyActions()
{
	// Keymap names and their Enhanced Input actions. Only the keymap decides which keys they get.
	static const TMap<FString, FString> Actions = {
		{TEXT("select1"), TEXT("IA_Select1")}, {TEXT("select2"), TEXT("IA_Select2")}, {TEXT("select3"), TEXT("IA_Select3")},
		{TEXT("select_all"), TEXT("IA_SelectAll")}, {TEXT("camera_track"), TEXT("IA_Follow")},
		{TEXT("camera1"), TEXT("IA_CameraView1")}, {TEXT("camera2"), TEXT("IA_CameraView2")},
		{TEXT("camera3"), TEXT("IA_CameraView3")}, {TEXT("camera4"), TEXT("IA_CameraView4")},
		{TEXT("follow"), TEXT("IA_FollowOrder")}, {TEXT("use_science"), TEXT("IA_UseScience")},
		{TEXT("pause"), TEXT("IA_ClockPause")}, {TEXT("decel"), TEXT("IA_ClockNormal")}, {TEXT("accel"), TEXT("IA_ClockFast")},
		{TEXT("swarm"), TEXT("IA_Aggression")}, {TEXT("crawl"), TEXT("IA_Crawl")}, {TEXT("sneak"), TEXT("IA_Sneak")},
		{TEXT("walk"), TEXT("IA_Walk")}, {TEXT("run"), TEXT("IA_Run")},
		{TEXT("spell1"), TEXT("IA_Spell1")}, {TEXT("spell2"), TEXT("IA_Spell2")},
		{TEXT("spell3"), TEXT("IA_Spell3")}, {TEXT("spell4"), TEXT("IA_Spell4")},
		{TEXT("spell5"), TEXT("IA_Spell5")}, {TEXT("spell6"), TEXT("IA_Spell6")},
		{TEXT("spell7"), TEXT("IA_Spell7")}, {TEXT("spell8"), TEXT("IA_Spell8")},
		{TEXT("item1"), TEXT("IA_Item1")}, {TEXT("item2"), TEXT("IA_Item2")},
		{TEXT("item3"), TEXT("IA_Item3")}, {TEXT("item4"), TEXT("IA_Item4")},
		{TEXT("weapon1"), TEXT("IA_Weapon1")}, {TEXT("weapon2"), TEXT("IA_Weapon2")},
		{TEXT("weapon3"), TEXT("IA_Weapon3")}, {TEXT("weapon4"), TEXT("IA_Weapon4")},
		{TEXT("w_info1"), TEXT("IA_UnitInfo1")}, {TEXT("w_info2"), TEXT("IA_UnitInfo2")},
		{TEXT("w_info3"), TEXT("IA_UnitInfo3")}, {TEXT("w_info4"), TEXT("IA_UnitInfo4")},
		{TEXT("w_text1"), TEXT("IA_LogMessages")}, {TEXT("w_text2"), TEXT("IA_LogItems")},
		{TEXT("w_minimap"), TEXT("IA_Minimap")}, {TEXT("camera_norm"), TEXT("IA_CameraNorth")},
		{TEXT("tutorial_script"), TEXT("IA_Tutorial")}, {TEXT("obj"), TEXT("IA_Objectives")},
		{TEXT("quicksave"), TEXT("IA_QuickSave")}, {TEXT("quickload"), TEXT("IA_QuickLoad")},
		{TEXT("inventory"), TEXT("IA_Inventory")}, {TEXT("journal"), TEXT("IA_Journal")},
		{TEXT("side_quests"), TEXT("IA_SideQuests")}, {TEXT("journal_up"), TEXT("IA_JournalPageUp")},
		{TEXT("journal_down"), TEXT("IA_JournalPageDown")}};
	return Actions;
}

TArray<FKey> AEICampaignViewController::FieldKeysFor(const FString& Name)
{
	TArray<FKey> Keys = AEIPlayerController::OptionKeysNow(Name);
	if (Keys.IsEmpty()) Keys = FieldFixedKeys(Name);
	if (Name == TEXT("pause")) Keys.AddUnique(EKeys::Pause);  // CL-390: same action and permission as Space
	return Keys;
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

bool AEICampaignViewController::SeatClockAllowed(int32 Sector) const
{
	return SeatClockEnabled() && ei::controls::speedAllowed(Sector, SeatVillage(), FieldScreens().MapHeld());
}

bool AEICampaignViewController::SeatClockPermitted(int32 Sector) const
{
	return ei::coopguest::clockPermitted(Sector, SeatClockMask());
}

void AEICampaignViewController::FieldClockKey(int32 Sector)
{
	// Accelerate, slow down and a held pad button leave a paused clock alone. The dial can resume it.
	if (ei::controls::clockKeyAllowed(Sector, SeatFieldPaused())) FieldClock(Sector);
}

void AEICampaignViewController::FieldClock(int32 Sector)
{
	// game.gd set_speed (CL-355): one gate, one notice and one click for every seat. The seat answers only its own menu,
	// the authority's gate and its grant, and carries the request; the host's GuestClock checks a guest's order again.
	if (FieldEscMenuUp() || !SeatClockAllowed(Sector)) return;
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
	FieldClockKey(SeatClockDial() == 1 ? 2 : 1);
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

void AEICampaignViewController::FieldToggleCamp()
{
	// GameHUD.toggle_inventory. Keyboard, touch and the pad use the same readiness as the ring.
	UEICampSubsystem* Camp = UEICampSubsystem::Get(this);
	if (Camp && (Camp->IsOpen() || (SeatFieldSession() && FieldInventoryReady()))) Camp->Toggle();
}

void AEICampaignViewController::FieldSubmitQuick(bool bSave, bool bLatest)
{
	const uint8 Command = uint8(ei::netmenu::quickCommand(bSave, bLatest));
	if (auto* Mode = FieldScreens().Authority)
	{
		UEICoopSessionSubsystem::IssueQuick(*Mode, Command);
	}
	else if (auto* Peer = EICoopGuest::Guest(this); Peer && Peer == this)
	{
		++Peer->GuestQuickSent;
		Peer->ServerSessionCommand(Command);
	}
}

void AEICampaignViewController::FieldQuick(bool bSave, bool bLatest)
{
	const TCHAR* Line = FieldQuickRefusal(bSave, SeatQuickFacts());
	if (!Line)
	{
		if (FieldEscMenuUp()) FieldCloseEscMenu();
		FieldSubmitQuick(bSave, bLatest);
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
	const TArray<FKey> Keys = FieldKeysFor(Action);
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
		FieldCloseAimWheel();
	// Game._key_action: a covering screen or the aim wheel takes the keys on every seat.
	if (FieldInputBlocked()) return false;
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
		FieldViewSlot(N + 1, bMod);
	}
	else if (Action == TEXT("camera_track")) FieldCameraFollowSelected();
	else if (Action == TEXT("follow")) ArmFieldTarget(EIFieldTargetMode::Follow, true);
	else if (Action == TEXT("use_science")) ArmFieldTarget(EIFieldTargetMode::Science, true);
	else if (Action == TEXT("pause") || Action == TEXT("decel") || Action == TEXT("accel"))
	{
		FieldClockKey(Action == TEXT("pause") ? 0 : Action == TEXT("decel") ? 1 : 2);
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
	else if (Stem == TEXT("item") && N >= 0) FieldBeltUse(N, bMod);          // Ctrl/Alt uses the belt item at once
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
	else if (Action == TEXT("inventory")) FieldToggleCamp();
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
		// PadField: the whole selection must be sneaking to toggle back to walking.
		FieldSetGait(1, true);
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
		FieldCameraFollowSelected();
}

ei::coophud::Context AEICampaignViewController::HUDContext() const
{
	// An authority owns this map. A network view supplies its received epoch and local player.
	const UWorld* World = GetWorld();
	return {World ? uint64(World->GetUniqueID()) : 0, 0, World != nullptr};
}

uint64 AEICampaignViewController::SeatGestureWorld() const
{
	const auto Context = HUDContext();
	return ei::coophud::valid(Context) ? Context.epoch : 0;
}

void AEICampaignViewController::FieldPress()
{
	RefreshHUD();
	FieldGesture.cancel();
	float X = 0, Y = 0;
	const uint64 Epoch = SeatGestureWorld();
	if (!Epoch || !FieldPointerAt(X, Y) || EIGfxDetect::WatchClick(GetWorld(), X, Y) || FieldClickRefused()) return;
	if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD()); Hud && Hud->ClickHud(X, Y)) return;
	FieldGesture.begin(X, Y, Epoch);
}

void AEICampaignViewController::FieldValidateGesture(bool bCovered)
{
	if (FieldGesture.active) FieldGesture.validate(SeatGestureWorld(), bCovered || FieldClickRefused());
}

bool AEICampaignViewController::SelectionBox(FVector2D& A, FVector2D& B) const
{
	return EIFieldSelectionBox(FieldGesture, FieldDirectView(), A, B,
		[this](float& X, float& Y) { return !FieldClickRefused() && FieldPointerAt(X, Y); });
}

void AEICampaignViewController::FieldRelease()
{
	RefreshHUD();
	const bool bAimWheelClick = FieldTakeAimWheelClick();
	float X = 0, Y = 0;
	const bool bPointer = FieldPointerAt(X, Y);
	if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD())) Hud->ReleaseHud(X, Y, bPointer);
	// A HUD press starts no gesture. A world press only survives in the world that started it.
	const auto Released = FieldGesture.release(X, Y, EIFieldFrameThreshold(FieldDirectView()), SeatGestureWorld(),
		bAimWheelClick || !bPointer || FieldClickRefused());
	if (Released.valid)
		FieldWorldClick(FVector2D(Released.x, Released.y), FVector2D(Released.toX, Released.toY), Released.frame, FieldShiftHeld());
}

void AEICampaignViewController::FlushPressedKeys()
{
	FieldGesture.cancel();
	PostureHeld = -1.0f;
	SeatCancelDirectInput();
	Super::FlushPressedKeys();
}

static std::vector<uint64> FieldSelectionKeys(const TArray<uint64>& Units)
{
	if (Units.IsEmpty()) return {};
	return std::vector<uint64>(Units.GetData(), Units.GetData() + Units.Num());
}

bool AEICampaignViewController::FieldOwnLivingUnit(uint64 Key, FEISeatUnit& Unit) const
{
	return Key && SeatUnit(Key, Unit) && Unit.bAlive && Unit.bParty && FieldUnitMine(Unit);
}

bool AEICampaignViewController::SeatSelectClicked(uint64 Unit, bool bAdd)
{
	// Keys and cycling choose from SeatOwnLivingUnits. World and portrait clicks
	// check the current row before playing feedback, even ahead of a roster update.
	TArray<uint64> Before;
	if (bAdd) SeatOwnSelectedLiving(Before);
	auto Chosen = FieldSelectionKeys(Before);
	const bool bSelected = ei::controls::chooseMember(Chosen, Unit, bAdd);
	SeatWriteSelection(Chosen);
	return bSelected;
}

bool AEICampaignViewController::SeatSelectMember(int32 Index, bool bAdd)
{
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	if (!Mine.IsValidIndex(Index) || !SeatSelectClicked(Mine[Index], bAdd)) return false;
	FieldSaySelected(Mine[Index], SeatOwnBody(Mine[Index]));
	return true;
}

bool AEICampaignViewController::SeatSelectAll(uint64& First, AActor*& FirstBody)
{
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	First = Mine.IsEmpty() ? 0 : Mine[0];
	FirstBody = First ? SeatOwnBody(First) : nullptr;
	if (!First) return false;
	SeatWriteSelection(FieldSelectionKeys(Mine));
	return true;
}

bool AEICampaignViewController::SeatBoxSelect(const FVector2D& A, const FVector2D& B, bool bAdd, uint64& First, AActor*& FirstBody)
{
	// Game._box_select visits my_units() in the portraits' order, even when a companion spawned first.
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	const auto Inside = EIFieldBodiesInBox<uint64>(*this, A, B, [&](auto Visit)
	{
		for (const uint64 Id : Mine) Visit(Id, SeatOwnBody(Id));
	});
	First = Inside.empty() ? 0 : Inside.front();
	FirstBody = First ? SeatOwnBody(First) : nullptr;
	if (!First) return false;
	TArray<uint64> Before;
	if (bAdd) SeatOwnSelectedLiving(Before);
	SeatWriteSelection(ei::controls::frameSelection(FieldSelectionKeys(Before), Inside, bAdd));
	return true;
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
	LastBeltPress = {};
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
	if (StripFollowOn() || SeatChoiceArmed())
	{
		if (Unit) FieldCastPortrait(Unit);
		return EIFaceClick::Cast;
	}
	// A stale own portrait must not start a double click, sound or focus change.
	if (!Unit || (bOwn && !FieldMember(Unit).Selectable())) return EIFaceClick::None;
	const double Now = FPlatformTime::Seconds();
	if (FieldLastFace == Unit && Now - FieldLastFaceTime < 0.35)
	{
		// e.double_click: rig.follow(u) and direct.focus_portrait(u), one's own units only in the port.
		FieldLastFaceTime = -1.0;
		const bool bFollowed = FieldFollowFace(Unit, Body);
		if (bOwn) FieldDirectFocusPortrait(Body);
		return bFollowed ? EIFaceClick::Follow : EIFaceClick::Click;
	}
	// An own cell: selected = [u]; another player's face only starts a double click.
	// PAR-5ed02a7: with Shift the unit toggles in or out of the selection instead, as game.exe's portrait release
	// (0x641de0 -> 0x638eb0 -> 0x6379a0 ToggleMember: Shift held toggles chosen[i], else clears all and sets it).
	// party_faces.gd replaced the selection either way.
	// PAR-67988e6: 0x638eb0 plays on_off.wav and 0x6379a0 has the clicked member say "Selected" when it ends chosen
	// (party_faces.gd, and the port before, said nothing).
	if (bOwn) FieldSelectClicked(Unit, Body, bAdd, false);
	FieldLastFace = Unit;
	FieldLastFaceTime = Now;
	// Remake (touch, TouchInput.enabled): one tap also makes the camera follow the unit, an own one or another
	// player's, as a double tap is awkward there (AUD-7d3728f: the port asked for the double click on touch too).
	const ei::enemybars::InputUse* Use = FieldInputUse();
	if (Use && Use->touch && FieldFollowFace(Unit, Body)) return EIFaceClick::Follow;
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
	return FieldEscMenuUp() || SeatObjectivesUp() || FieldZoneHolding();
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
	return (Talk && Talk->IsActive()) || (Movie && Movie->IsPlaying()) || SeatMenusOver() || IsLeaveBoxUp() || SeatEndingUp();
}

bool AEICampaignViewController::FieldInputBlocked() const
{
	return FieldAimWheelUp() || FieldScreenUp();
}

void AEICampaignViewController::BindCameraAxis()
{
	// Reapplying Options rebuilds key bindings on the same component. Axis bindings survive it.
	if (!InputComponent || InputComponent->AxisKeyBindings.ContainsByPredicate([this](const FInputAxisKeyBinding& Binding)
	{
		return Binding.AxisKey == EKeys::MouseWheelAxis && Binding.AxisDelegate.IsBoundToObject(this);
	})) return;
	InputComponent->BindAxisKey(EKeys::MouseWheelAxis, this, &AEICampaignViewController::FieldCameraWheel).bExecuteWhenPaused = true;
}

const TArray<FString>& AEICampaignViewController::FieldCameraActions()
{
	static const TArray<FString> Actions = {TEXT("camera_left"), TEXT("camera_right"), TEXT("camera_up"), TEXT("camera_down"),
		TEXT("camera_rotate_left"), TEXT("camera_rotate_right"), TEXT("camera_zoom_in"), TEXT("camera_zoom_out")};
	return Actions;
}

void AEICampaignViewController::FieldStopTacticalInput(AEICameraPawn* Camera)
{
	bHaveLastMouse = false;
	if (!Camera) return;
	Camera->SetPanInput(FVector2D::ZeroVector);
	Camera->SetTurnInput(0.f);
	Camera->SetTiltInput(0.f);
	Camera->SetOriginalInput({});  // camera_rig.gd _suspend_motion, including the original style (AUD-5413050)
}

bool AEICampaignViewController::FieldTacticalInput(AEICameraPawn& Camera)
{
	FieldRefreshCameraFollow(Camera);
	Camera.SetLookLimit(VillageLimit());
	if (FieldDirectView() || SeatDirectDriving() || FieldCameraBlocked())
	{
		FieldStopTacticalInput(&Camera);
		return false;
	}
	// CameraRig._process and _process_modern count a held action once, even with both its
	// alternative keys held. Clashing directions cancel, independent of which key came last.
	const uint64 Revision = EIOptions::KeyRevision();
	const bool bClassic = AEIPlayerController::ClassicKeyLayout();
	if (CameraKeys.IsEmpty() || CameraKeyRevision != Revision || bCameraClassic != bClassic)
	{
		for (const FString& Name : FieldCameraActions()) CameraKeys.Add(Name, AEIPlayerController::OptionKeysNow(Name));
		CameraKeyRevision = Revision;
		bCameraClassic = bClassic;
	}
	const auto Held = [this](const TCHAR* Name)
	{
		return EIDirectInput::Read(*this, CameraKeys, Name, EIDirectInput::EKeyState::Held);
	};
	const FVector2D Pan(Held(TEXT("camera_right")) - Held(TEXT("camera_left")), Held(TEXT("camera_up")) - Held(TEXT("camera_down")));
	const float Turn = Held(TEXT("camera_rotate_right")) - Held(TEXT("camera_rotate_left"));
	const float Zoom = Held(TEXT("camera_zoom_in")) - Held(TEXT("camera_zoom_out"));
	Camera.ApplyTacticalInput(*this, Pan, Turn, Zoom, FieldGesture.active, LastMouse, bHaveLastMouse);
	return true;
}

bool AEICampaignViewController::FieldCameraBlocked() const
{
	// CL-496: before, the host's CameraInputBlocked stopped the camera under the aim wheel and the game-over box but not
	// under the guide, item info, wiki or a lost focus; a guest's camera stopped under those but panned with the wheel up.
	return FieldAimWheelUp() || FieldViewBlocked();
}

bool AEICampaignViewController::FieldViewBlocked(bool bJournalBlocks) const
{
	// The journal takes camera input. Its own panel handles clicks, so clicks elsewhere still reach the field.
	return FieldScreenUp() || SeatGameOverUp() || !EIControlGuide::LocalUIAvailable(*this, bJournalBlocks);
}

// game.gd _process. The host advances the clock and exits, a replica prepares its
// local camera. Both take the same input before that work and update the same view
// afterwards. BeforeAim is only for the host's opt-in aim-wheel driver.
bool AEICampaignViewController::FieldRunFrame(float DeltaSeconds, TFunctionRef<bool()> PrepareView,
	TFunction<void()> BeforeAim)
{
	if (FieldSuspendInput(ei::coophud::valid(HUDContext()))) return false;
	const auto* Loading = UEILoadingScreen::Get(this);
	const bool bCovered = Loading && Loading->BlocksGameplayInput();
	if (!bCovered && BeforeAim) BeforeAim();
	FieldAimAndCancel(bCovered);
	if (!PrepareView()) return false;

	// Pause keeps the view and look (CL-554). A modal screen stops the input, but
	// a replacement actor must be followed even while the route map is up.
	TickDirectView(DeltaSeconds);
	if (AEICameraPawn* Cam = SeatCamera(); IsValid(Cam)) FieldTacticalInput(*Cam);
	// A target or drag can change the cursor with the mouse perfectly still.
	if (bShowMouseCursor)
	{
		UpdateGameCursor();
		if (FSlateApplication::IsInitialized()) FSlateApplication::Get().QueryCursor();
	}
	return true;
}

// The wiki and its F7 key belong to this seat's world (CL-420). A panel takes the pointer
// and stops the held input without leaving the selected camera mode (direct_control.gd:264).
bool AEICampaignViewController::FieldSuspendInput(bool bFieldReady)
{
	EIWiki::Tick(GetWorld());
	if (bFieldReady && !EIWiki::Up(GetWorld())) return false;
	FieldValidateGesture(true);
	if (SeatDirectDriving() || (bFieldReady && FieldDirectView())) FieldCoverDirect();
	FieldStopTacticalInput(SeatCamera());
	return true;
}

// game.gd _unhandled_input. The wheel gets first use of a right press or Escape, then the
// held aim, then any pending target, staged walk, journal or menu. Handle the press only once.
void AEICampaignViewController::FieldAimAndCancel(bool bCovered)
{
	// A temporary gap during rebaseline must not cancel an otherwise valid pick.
	if (SeatBeltPicked() && SeatWorldReady() && !SeatBeltChoice().Holder) SeatCancelPendingChoice();
	const bool bAimCancelled = FieldAimTick(bCovered);
	FieldValidateGesture(FieldInputBlocked());
	const bool bEscPressed = WasInputKeyJustPressed(EKeys::Escape);
	if (!bAimCancelled && (bEscPressed || WasInputKeyJustPressed(EKeys::RightMouseButton))) FieldCancelPress(bEscPressed);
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
	if (HasPendingTarget() && !FieldScreenUp())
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
		|| FieldZoneHolding() || SeatGameOverUp() || SeatEndingUp()) return true;  // one list for every seat (CL-978); a co-op defeat is not modal (CL-151)
	FieldOpenEscMenu();
	return true;
}

bool AEICampaignViewController::HasPendingTarget() const
{
	return PadAim >= 0 || ArmedAim >= 0 || WheelAim >= 0 || TouchForce != 0
		|| FieldTargetMode != EIFieldTargetMode::None || SeatChoiceArmed();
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

bool AEICampaignViewController::FieldPrepareOrders(ei::coop::Action Action, const ei::unitview::Record* Target,
	const FVector& At, bool bRun, int32 Aim, uint64 Only, TFunctionRef<void(const ei::coop::Command&)> Emit) const
{
	// A handover can land after selection but before the next input. Check ownership and the enabled
	// actions at the instant of the order, before counting a formation slot or showing any response.
	std::vector<uint64> Keys;
	if (Only) Keys.push_back(Only);
	else SeatSelectedKeys(Keys);
	ei::coophud::Selection Choice;
	Choice.prepare(HUDContext());
	ei::unitview::Record Local;
	bool bPrepared = false;
	for (const uint64 Key : Keys)
	{
		const auto* Actor = SeatMemberView(Key, Local, EEISeatView::Orders);
		if (!Actor || Actor->identity.entity != Key || !Choice.select(*Actor)) continue;
		const auto Order = Choice.request(*Actor, Action, Target, At.X / 100., -At.Y / 100., bRun, Aim);
		if (!Order) continue;
		bPrepared = true;
		Emit(*Order);
	}
	return bPrepared;
}

bool AEICampaignViewController::FieldSubmitOrder(const ei::coop::Command& Command, const FVector* Ground)
{
	// Both seats submit a complete gesture. Reject an oversized group before either can partially issue it.
	if (uint8(Command.action) >= uint8(ei::coop::Action::Count) || Command.additionalActors.size() >= ei::coop::MaxMoveMembers
		|| !SeatSubmitOrder(Command, Ground)) return false;
	Submitted[uint8(Command.action)] += 1 + int32(Command.additionalActors.size());
	return true;
}

bool AEICampaignViewController::FieldUnitOrder(ei::coop::Action Action, uint64 Target, bool bRun, int32 Aim)
{
	ei::unitview::Record LocalTarget;
	const auto* On = Target ? SeatMemberView(Target, LocalTarget) : nullptr;
	if (Target && (!On || On->identity.entity != Target)) return false;
	const auto Context = HUDContext();
	if (Action == ei::coop::Action::FormationFollow && (!On || !ei::unitview::canSelectOwned(*On, Context.player, Context.epoch))) return false;
	const FVector At = On ? FVector(On->feet[0], On->feet[1], On->feet[2]) : FVector::ZeroVector;
	return FieldPrepareOrders(Action, On, At, bRun, Aim, 0, [&](const ei::coop::Command& Order)
	{
		if (!FieldSubmitOrder(Order)) return;
		if (ei::coop::isFollow(Action)) ++FieldFollowOrders;
		if (On && Action != ei::coop::Action::FormationFollow)
		{
			OrderPoint = At;
			OrderTime = GetWorld()->GetRealTimeSeconds();
		}
	});
}

bool AEICampaignViewController::OrderMove(const FVector& Goal, bool bRun, bool bExitClick, TOptional<int32> SwarmAim, uint64 Only)
{
	// As in Game._tag_exit_click, only clicks on the ground carry an exit. Swarms carry their attack aim.
	const auto Action = SwarmAim.IsSet() ? ei::coop::Action::Swarm : ei::coop::Action::Move;
	const int32 Aim = SwarmAim.IsSet() ? SwarmAim.GetValue() : bExitClick ? OpenExitAt(Goal) : -1;
	ei::coop::Command Group;
	FieldPrepareOrders(Action, nullptr, Goal, bRun, Aim, Only, [&](const ei::coop::Command& Order)
	{
		if (!Group.actor) Group = Order;
		else Group.additionalActors.push_back(Order.actor);
	});
	if (!Group.actor) return false;
	if (FieldSubmitOrder(Group, &Goal))
	{
		OrderPoint = Goal;
		OrderTime = GetWorld()->GetRealTimeSeconds();
	}
	return true;
}

void AEICampaignViewController::SeatStopSelection()
{
	FieldUnitOrder(ei::coop::Action::Stop);
}

void AEICampaignViewController::SeatFollowClick(const FEIForcedTarget& On)
{
	FieldUnitOrder(ei::coop::Action::Follow, On.Unit);
}

void AEICampaignViewController::SeatFollowLeader(uint64 Leader)
{
	FieldUnitOrder(ei::coop::Action::FormationFollow, Leader);
}

void AEICampaignViewController::PadCancel()
{
	// PadField.cancel (B), one step per press: the pending choice, then the examination, then the stop.
	switch (ei::pad::cancelStep(HasPendingTarget(), FieldExaminingUnit()))
	{
	case ei::pad::CancelStep::Target:
		PadAim = -1;
		CancelTouchTarget();
		break;
	case ei::pad::CancelStep::Examine:
		ClearInspectHUD();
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
	// Game.pending_target on that unit uses the same preview as FieldPadCandidates.
	FEISeatPadMark T;
	if (!Point && FieldPadTargetShown(T) && T.Unit)
	{
		FVector From;
		TArray<FEISeatPadUnit> Units;
		const uint64 Leader = FieldDirectLeader();
		const FEISeatPadUnit* Target = nullptr;
		if (Leader && FieldPadUnits(Leader, From, Units))
			Target = Units.FindByPredicate([&T](const FEISeatPadUnit& U) { return U.Unit == T.Unit; });
		if (!Target || !FieldCanAimPending(Target->Unit)) return true;
	}
	const bool bMade = FieldAimPending(Point ? 0 : T.Unit, Point);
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
	FEISeatPadMark T;
	FieldPadTargetShown(T);
	if (StripFollowOn())
	{
		SetFollowMode(false);
		if (T.Unit) SeatFollowClick({T.Unit, T.Body, T.bAlive, T.Feet});
		return;
	}
	if (StripScienceOn())
	{
		SetScienceMode(false);
		FieldScienceOn(T.Unit, T.Body, false, T.Lever, false);
		return;
	}
	FieldPadOrder(T, false);
}

void AEICampaignViewController::FieldPadOrder(const FEISeatPadMark& T, bool bAdd)
{
	// pad_field.gd act and _ring_pick pass explicit targets. Leave the pointer alone so
	// the next mouse click acts on the unit or HUD cell under it, even after a swarm move.
	if (!T.Unit && !T.Lever) return;
	FieldOrderOn(T.Unit, T.Body, bAdd, false, false, T.Lever);
}

void AEICampaignViewController::RingPick(const FString& Command, int32 Index)
{
	using namespace EIGamepadRing;
	FEISeatPadMark T;
	FieldPadTargetShown(T, true);
	const FEIForcedTarget On{T.Unit, T.Body, T.bAlive, T.Feet};
	if (Command == TEXT("ringaim"))
	{
		PadLastAim = Index;
		if (T.Unit && T.bAlive) FieldForcedOn(ei::controls::Forced::Ctrl, On, nullptr, false, Index);
		return;
	}
	switch (Index)
	{
	case RingInteract:
	case RingLoot:
	case RingRevive:
	case RingSelect:
	case RingAdd:
		if (T.Unit) FieldPadOrder(T, Index == RingAdd);
		break;
	case RingForced:
		if (T.Unit) FieldForcedOn(ei::controls::Forced::Ctrl, On, nullptr, false, -1);
		break;
	case RingSteal:
		if (T.Unit && !SeatVillage() && FieldRingLeaderIsHero())
			SeatStealOn(FieldDirectLeader(), T.Unit, T.Body, false);
		break;
	case RingFollow:
		if (T.Unit && SeatSelectedCount() > 0) SeatFollowClick(On);
		break;
	case RingExamine: PadTarget = PadRingTarget; FieldExamineTarget(); break;
	case RingLever:
		if (T.Lever) FieldPadOrder(T, false);
		break;
	case RingMove:
	case RingRun:
		OrderMove(PadRingGround, Index == RingRun, true);
		break;
	case RingForcedMove:
	case RingSwarmMove:
		FieldForcedOn(Index == RingForcedMove ? ei::controls::Forced::Alt : ei::controls::Forced::Ctrl,
			{}, &PadRingGround, false, -1);
		break;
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
	// The mapping context keeps these keys whatever the layout.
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
	if (!SeatPanelsReady() || SeatSelectedCount() <= 0 || FieldInputBlocked() || SeatVillage() || StripFollowOn() || SeatChoiceArmed()
		|| FieldPointerUnit() || IsInputKeyDown(EKeys::LeftMouseButton) || IsInputKeyDown(EKeys::RightMouseButton)
		|| IsInputKeyDown(EKeys::MiddleMouseButton)) return false;
	// _dragging and cursor.camera_drag_active() are the held buttons above; rig.edge: an edge-scrolling camera.
	if (const AEICameraPawn* Camera = SeatCamera(); Camera && Camera->EdgeScrolling()) return false;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen()) return false;
	const auto* Hud = Cast<AEIHUD>(GetHUD());
	if (!Hud) return false;
	int32 W = 0, H = 0;
	GetViewportSize(W, H);
	if (Hud->CursorOverHud(X, Y, W, H)) return false;
	const AEILever* Lever = EIPickLever(*this, X, Y);
	if (!Lever) return false;
	TArray<float> Skills;
	FieldLeverActors(Skills);
	return EIFormatLeverSkillTip(Data->Game(), *Lever, Skills, SeatLeverQuestIds(), Lines);
}

// ---------------------------------------------------------------- spell keys

void AEICampaignViewController::FieldCyclePadTarget(int32 Step)
{
	TArray<FEIPadCandidate> Targets;
	if (!FieldPadCandidates(FVector::ZeroVector, Targets))
	{
		SeatClearPadTarget();
		return;
	}
	const int32 N = Targets.Num();
	if (!N) return;
	const int32 Current = Targets.Find(PadTarget);
	TArray<double> ScreenX;
	TArray<int32> Order;
	for (int32 I = 0; I < N; ++I)
	{
		FVector2D S;
		ScreenX.Add(ProjectWorldLocationToScreen(Targets[I].At, S) ? S.X : 0.0);
		Order.Add(I);
	}
	Order.StableSort([&](int32 A, int32 B) { return ScreenX[A] < ScreenX[B]; });
	if (auto* Pad = UEIGamepadSubsystem::Get(this)) Pad->ClearSpellPoint();
	PadTarget = Targets[Order[ei::pad::cycleTarget(N, Order.Find(Current), Step)]];
	PadManualUntil = FPlatformTime::Seconds() + 4.0;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\on_off.wav"));
}

void AEICampaignViewController::FieldPadAction(const FString& Action, int32 Index, bool bModifier)
{
	if (Action == TEXT("menu"))
	{
		FieldOpenEscMenu();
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
		SeatPadView(AEIPlayerController::NextPadView(DirectViewMode(), Action == TEXT("tactical"), PadLastPerspective));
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
		FieldOpenOverlay(Action == TEXT("players"));
		return;
	}
	// The wheels' shared entries.
	if (Action != TEXT("interact") && PadFieldAction(Action, Index, bModifier)) return;
	if (Action == TEXT("interact"))
	{
		GamepadStopSteering();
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
	SyncDirectContext(!SeatDirectPointer());
}

void AEICampaignViewController::FieldDirectTogglePointer()
{
	// CL-499: before, the host's TickDirectView and the guest's ToggleGuestDirectPointer each wrote this sequence.
	SeatCancelDirectInput();
	SeatSetDirectPointer(!SeatDirectPointer());
	FieldGesture.cancel();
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
	FieldGesture.cancel();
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
	return Watched && EIUnitView::ReadPresentation(Watched, Shown) && Shown.Figure && Shown.Visible && Shown.Alive ? Watched : Leader;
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
		FieldPress();  // _cursor_action: A is the pointer's click
		FieldRelease();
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
		for (const FKey& K : FieldAimPartKeys(I))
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
	return bWheelTook || (!FieldInputBlocked() && FieldAimKeysTick());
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
		for (const FKey& K : FieldAimPartKeys(I))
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
	const bool bOpening = !FieldAimWheelUp();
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
		FieldCloseAimWheel();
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
		FieldCloseAimWheel();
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
	FieldCloseAimWheel();
	CancelTouchTarget();
	WheelAim = Part;
}

// Session.command_allowed belongs to the field. Each seat supplies its village flag.
bool AEICampaignViewController::CommandAllowed(ei::controls::Command Command, int32 Gait, bool bSwarm) const
{
	return ei::controls::commandAllowed(SeatVillage(), Command, Gait, bSwarm);
}

bool AEICampaignViewController::SeatCastAllowed() const
{
	return CommandAllowed(ei::controls::Command::Cast);
}

bool AEICampaignViewController::SeatBeltAllowed() const
{
	return CommandAllowed(ei::controls::Command::Use);
}

bool AEICampaignViewController::SeatGaitAllowed(int32 Gait) const
{
	return CommandAllowed(ei::controls::Command::Gait, Gait);
}

bool AEICampaignViewController::SeatAggressionAllowed() const
{
	return CommandAllowed(ei::controls::Command::Aggression);
}

bool AEICampaignViewController::SeatMayOrderCaster(uint64 Caster) const
{
	// A stale selection can survive a death until the next HUD refresh. The
	// authority still checks the spell and applies any refusal on the order.
	FEISeatUnit U;
	return FieldOwnLivingUnit(Caster, U)
		&& (U.EnabledActions & ei::unitview::bit(ei::unitview::Action::Cast)) != 0;
}

void AEICampaignViewController::FieldSetGait(int32 Gait, bool bWalkIfActive)
{
	// GameHUD.set_move_mode: a selection and the gait allowed (a village walks and runs only), the click, the order.
	const FEISeatModes Modes = FieldSelectedModes();
	if (Gait < 0 || Modes.Actors.IsEmpty()) return;
	if (bWalkIfActive && ei::hud::common(Modes.Gaits) == Gait) Gait = 2;
	if (!SeatGaitAllowed(Gait)) return;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	SeatApplyGait(Modes.Actors, Gait);
}

void AEICampaignViewController::FieldToggleAggression()
{
	// GameHUD.toggle_aggression: the click, then all Defensive when all are Aggressive, else all Aggressive.
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	if (!SeatAggressionAllowed()) return;
	const FEISeatModes Modes = FieldSelectedModes();
	if (Modes.Actors.IsEmpty()) return;
	SeatApplyAggression(Modes.Actors, Modes.Aggression != 1);
}

bool AEICampaignViewController::FieldOwnsView(const ei::unitview::Record& View) const
{
	const auto Context = HUDContext();
	return ei::coophud::valid(Context) && View.identity.epoch == Context.epoch
		&& ei::unitview::controlledBy(View.identity.owner, Context.player);
}

FEISeatMember AEICampaignViewController::FieldMember(uint64 Unit, const ei::unitview::Record* View) const
{
	// An entity can change hands while its old roster entry or selection is still present.
	// Use the current owner even for a fallen hero. Life and visibility are questions for the caller.
	if (!Unit || !View || View->identity.entity != Unit || !FieldOwnsView(*View)) return {};
	return {Unit, View->alive, ei::unitview::canInspect(*View, HUDContext().epoch), View->party,
		View->health, View->maxHealth, View->level, ei::unitview::gait(*View), View->aggressive,
		FVector(View->feet[0], View->feet[1], View->feet[2])};
}

FEISeatMember AEICampaignViewController::FieldMember(uint64 Unit) const
{
	if (!Unit) return {};
	ei::unitview::Record Local;
	return FieldMember(Unit, SeatMemberView(Unit, Local));
}

void AEICampaignViewController::SeatOwnUnitStates(TArray<FEISeatMember>& Out, bool bSelection) const
{
	FEISeatRoster Roster;
	if (bSelection) SeatSelectedKeys(Roster.Units);
	else SeatRoster(Roster);
	FieldReadMembers(Roster.Units, Out);
}

void AEICampaignViewController::FieldReadMembers(const std::vector<uint64>& Keys, TArray<FEISeatMember>& Out) const
{
	ei::unitview::Record Local;
	for (const uint64 Unit : Keys)
	{
		if (!Unit) continue;
		const auto Member = FieldMember(Unit, SeatMemberView(Unit, Local));
		if (Member.Unit) Out.Add(Member);
	}
}

int32 AEICampaignViewController::SeatSelectedCount() const
{
	TArray<FEISeatMember> Selection;
	SeatOwnUnitStates(Selection, true);
	return Selection.Num();
}

FEISeatMember AEICampaignViewController::FieldFirstSelection() const
{
	TArray<FEISeatMember> Selection;
	SeatOwnUnitStates(Selection, true);
	return Selection.IsEmpty() ? FEISeatMember{} : Selection[0];
}

uint64 AEICampaignViewController::SeatFirstSelected() const
{
	return FieldFirstSelection().Unit;
}

int32 FEISeatCharacter::ScienceLevel() const
{
	// Skills.unit_level accepts only a complete list of training values.
	const TArray<int32>* Training = Native ? &Native->Skills : Saved ? &Saved->Skills : nullptr;
	return Training ? ei::play::trainedSkill(Training->GetData(), size_t(Training->Num()), 2) : 0;
}

TOptional<float> FEISeatCharacter::LeverSkill() const
{
	// Unlike training this includes script and equipment modifiers. An unpublished value is unknown.
	if (Native) return Native->ScienceValue();
	if (PublishedLever) return *PublishedLever;
	return {};
}

uint64 AEICampaignViewController::FieldLivingHero() const
{
	const auto Hero = FieldMember(SeatHeroKey());
	return Hero.bAlive ? Hero.Unit : 0;
}

AActor* AEICampaignViewController::SeatBirdHero() const
{
	const uint64 Hero = FieldLivingHero();
	return Hero ? SeatMemberBody(Hero) : nullptr;
}

AActor* AEICampaignViewController::SeatOwnBody(uint64 Unit) const
{
	return FieldMember(Unit).Unit ? SeatMemberBody(Unit) : nullptr;
}

bool AEICampaignViewController::SeatUnitFeet(uint64 Unit, FVector& Out) const
{
	// Camera and pad presentation follow the body where it is being drawn between motion packets.
	const AActor* Body = SeatOwnBody(Unit);
	if (!Body) return false;
	Out = EIUnitView::FeetOf(Body);
	return true;
}

void AEICampaignViewController::SeatOwnLivingUnits(TArray<uint64>& Out) const
{
	FEISeatRoster Roster;
	SeatRoster(Roster);
	TArray<FEISeatMember> Members;
	FieldReadMembers(Roster.Units, Members);
	std::vector<uint64> Living;
	for (const auto& Member : Members)
		if (Member.Selectable()) Living.push_back(Member.Unit);
	for (const uint64 Id : ei::controls::rosterOrder(std::move(Living), Roster.Order)) Out.Add(Id);
}

void AEICampaignViewController::SeatOwnSelectedLiving(TArray<uint64>& Out) const
{
	TArray<FEISeatMember> Selection;
	SeatOwnUnitStates(Selection, true);
	for (const auto& Member : Selection)
		if (Member.Selectable()) Out.Add(Member.Unit);
}

void AEICampaignViewController::SeatPadFeedback(TArray<TPair<uint64, bool>>& Party, uint64& Leader, float& Health, float& MaxHealth, int32& Level) const
{
	TArray<FEISeatMember> Members;
	SeatOwnUnitStates(Members);
	for (const auto& Member : Members) Party.Add({Member.Unit, Member.bAlive});
	// pad_field.gd::_rumble_poll reads the selection even while the party roster is catching up.
	const FEISeatMember Focus = FieldLeaderState();
	Leader = Focus.Unit;
	Health = Focus.Health;
	MaxHealth = Focus.MaxHealth;
	Level = Focus.Level;
}

int32 AEICampaignViewController::SeatOwnLiving() const
{
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	return Mine.Num();
}

bool AEICampaignViewController::FieldSelectFirstOwn()
{
	// Game.my_units() uses the faces' roster order. Attaching or reviving has no selection acknowledgement.
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	if (Mine.IsEmpty()) return false;
	SeatWriteSelection({Mine[0]});
	return SeatFirstSelected() == Mine[0];
}

AActor* AEICampaignViewController::CameraFollowed() const
{
	const AEICameraPawn* Cam = SeatCamera();
	return Cam ? Cam->FollowedActor() : nullptr;
}

bool AEICampaignViewController::FieldFollowFace(uint64 Unit, AActor* Body)
{
	const FEISeatUnitRef Ref = Unit ? SeatUnitRef(Unit) : FEISeatUnitRef{};
	if (Unit && (!Body || Ref.LiveBody() != Body)) return false;
	// The same record and world identity as InspectHUD. The guest already has that row.
	HUDChoice.prepare(HUDContext());
	if (Unit)
	{
		ei::unitview::Record Local;
		const auto* View = Ref.View ? Ref.View : SeatMemberView(Unit, Local);
		if (!View || View->identity.entity != Unit || !HUDChoice.follow(*View)) return false;
	}
	else HUDChoice.stopFollowing();
	AEICameraPawn* Cam = SeatCamera();
	if (Cam) Cam->Follow(Ref.Body);
	// CameraRig.follow with modern continuous follow off centres exactly once per request.
	FieldFollowed = Cam ? Cam->FollowedActor() : Ref.Body;
	bFollowPending = !Cam && Unit != 0;
	return true;
}

void AEICampaignViewController::FieldRefreshCameraFollow(AEICameraPawn& Camera)
{
	if (FieldFollowed.IsExplicitlyNull() && !bFollowPending) return;
	// An explicit pan, touch or a different camera owner takes precedence even if the actor
	// was retired in this frame. A stale weak pointer, in contrast, is still attached.
	if (!bFollowPending && (Camera.Detached() ||
		(Camera.IsFollowing() && Camera.FollowedActor() != FieldFollowed.Get())))
	{
		HUDChoice.stopFollowing();
		FieldFollowed.Reset();
		return;
	}
	const uint64 Unit = HUDChoice.followed();
	if (Unit)
	{
		const auto Ref = SeatUnitRef(Unit);
		AActor* Body = Ref.LiveBody();
		// A published entity can change its actor. A recycled local object index cannot
		// carry a follow across destruction of the actor the player chose.
		if (Body && (Body == FieldFollowed.Get() || Ref.View))
		{
			if (Camera.FollowedActor() != Body || bFollowPending) FieldFollowFace(Unit, Body);
			return;
		}
	}
	// CameraRig._follow falls back to the first living selection. The original style has
	// no automatic replacement and a manual pan never invokes this path.
	if (AEICameraPawn::ModernStyle() && EIOptions::Get("cam_follow") == 1)
	{
		const uint64 First = SeatFirstSelected();
		if (First && FieldFollowFace(First, SeatMemberBody(First))) return;
	}
	FieldFollowFace(0, nullptr);
}

void AEICampaignViewController::FieldLookAt(const FVector& Location)
{
	// Minimap._goto stops following both the actor and any retained replica identity.
	FieldFollowFace(0, nullptr);
	if (AEICameraPawn* Cam = SeatCamera()) Cam->Focus(Location);
}

void AEICampaignViewController::FieldCameraFollowSelected()
{
	// Game.camera_track. The first selected member is the subject. An empty selection releases the camera.
	const uint64 Unit = SeatFirstSelected();
	FieldFollowFace(Unit, Unit ? SeatOwnBody(Unit) : nullptr);
}

void AEICampaignViewController::FieldFocusParty()
{
	AEICameraPawn* Cam = SeatCamera();
	if (!Cam) return;
	if (const uint64 First = SeatFirstSelected())
	{
		if (const AActor* Subject = SeatOwnBody(First)) Cam->Focus(Subject->GetActorLocation());
		return;
	}
	// A saved world can start with this player's entire party down (GH-357). Show their body until
	// they can be revived. A dead member never gains selection, orders or a follow request.
	TArray<FEISeatMember> Mine;
	SeatOwnUnitStates(Mine);
	for (const auto& Member : Mine)
	{
		if (Member.bAlive || !Member.bShown || !Member.bParty) continue;
		if (const AActor* Body = SeatOwnBody(Member.Unit))
		{
			Cam->Focus(Body->GetActorLocation());
			return;
		}
	}
}

void AEICampaignViewController::FieldRevived()
{
	// game.gd _keep_selection: keep a player's control of another living member across a revival.
	if (SeatHasSelection() || SeatOwnLiving() != 1 || !FieldSelectFirstOwn()) return;
	FieldFocusParty();
	FieldCameraFollowSelected();
	++RevivedFocus;
}

void AEICampaignViewController::FieldAttachWorld()
{
	// Game.attach_world: the new party may reuse every ID of the old one.
	CancelTouchTarget();
	const bool bSelected = FieldSelectFirstOwn();
	FieldFocusParty();
	if (bSelected) FieldCameraFollowSelected();
	++WorldAttaches;
}

bool AEICampaignViewController::FieldVillageStartView(const FString& Zone)
{
	AEICameraPawn* Cam = SeatCamera();
	const uint64 First = SeatFirstSelected();
	return Cam && Cam->ApplyZoneStartView(Zone, First ? SeatOwnBody(First) : nullptr);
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

bool AEICampaignViewController::FieldBeltTarget(bool bPreviewOnly, FEIEquipmentView* OutGear) const
{
	// A held field still previews its choice. Confirmation needs the active world on either seat.
	return (bPreviewOnly || SeatWorldReady()) && SeatBeltChoice(OutGear).Holder != 0;
}

FEISeatBeltChoice AEICampaignViewController::SeatBeltChoice(FEIEquipmentView* OutGear) const
{
	if (!SeatBeltPicked()) return {};
	auto Pick = SeatBeltIdentity();
	if (!Pick.Holder) return {};
	auto Gear = FieldEquipment(Pick.Holder);
	Pick.Slot = MatchBeltSlot(Gear, Pick);
	if (Pick.Slot == INDEX_NONE) return {};
	if (OutGear) *OutGear = MoveTemp(Gear);
	return Pick;  // Keep the original token across charge ticks so the pad aim does not jump.
}

int32 AEICampaignViewController::MatchBeltSlot(const FEIEquipmentView& Gear, const FEISeatBeltChoice& Pick) const
{
	if (!Pick.Holder || Pick.Item.IsEmpty()) return INDEX_NONE;
	const int32 Slot = EIEquipmentView::FindQuick(Gear.Quick, Pick.Item, Pick.Slot);
	FString Item;
	uint64 Holder = 0;
	if (!EIEquipmentView::BeltCell(Gear, Slot, Item, Holder) || Holder != Pick.Holder) return INDEX_NONE;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db) return INDEX_NONE;
	const FString Spell = UTF8_TO_TCHAR(ei::shops::beltSpell(*Data->Game().db, TCHAR_TO_UTF8(*Item)).c_str());
	return !Spell.IsEmpty() && Spell == SeatPendingSpell() ? Slot : INDEX_NONE;
}

int32 AEICampaignViewController::FieldArmedBeltSlot()
{
	return SeatBeltPicked() ? ArmedBeltSlot(EIEquipmentView::Read(this)) : INDEX_NONE;
}

void AEICampaignViewController::FieldBeltUse(int32 Slot, bool bNow, TOptional<double> ClickTime)
{
	// The first press may have toggled off an existing pick. Remember the click independently
	// of targeting, but never let a different holder, cell or replacement item finish it.
	const FEISeatBeltChoice Previous = MoveTemp(LastBeltPress);
	LastBeltPress = {};
	// A same-world refresh can still draw the selected unit before it accepts commands.
	if (!SeatWorldReady()) return;
	FString Item;
	uint64 Holder = 0;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const auto Gear = EIEquipmentView::Read(this);
	if (!EIEquipmentView::BeltCell(Gear, Slot, Item, Holder) || !Data || !Data->IsOpen() || !Data->Game().db) return;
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
	if (ClickTime && Previous.Holder == Holder && Previous.Slot == Slot && LastBeltEpoch == Gear.Epoch
		&& *ClickTime - LastBeltClickTime < 0.35 && EIEquipmentView::FindQuick(Gear.Quick, Previous.Item, Slot) == Slot)
		bNow = true;
	// BeltStrip.use: touch_aim and touch_force end first, on either path.
	CancelArmedAim();
	if (bNow)
	{
		// Targeting ends even when no hostile unit is there.
		FieldTargetMode = EIFieldTargetMode::None;
		SeatCancelPendingChoice();
		if (!EIBeltCast::QuickTarget(Db, Spell, Holder, [this](uint64 Unit) { return SeatQuickEnemy(Unit); }))
		{
			// _no_target: nomagic.wav and the item is not used.
			UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\nomagic.wav"));
			++BeltRefusals;
			return;
		}
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
		BeltUses += SeatBeltUseNow(Holder, Item, Slot, FieldCastInPlace()) ? 1 : 0;
		return;
	}
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	const int32 Kind = ei::shops::quickKind(Db, Id);
	if (Kind != 5 && Kind != 8) return;
	const FString S = UTF8_TO_TCHAR(Spell.c_str());
	if (S.IsEmpty() || Slot == ArmedBeltSlot(Gear))
	{
		// A wand or potion without a spell leaves targeting; the same item again ends its choice (begin_belt).
		FieldTargetMode = EIFieldTargetMode::None;
		SeatCancelPendingChoice();
	}
	else
	{
		CancelTouchTarget();  // Game.begin_belt: the aim, the forced order, Follow and Use/Steal end
		SeatArmBelt(Holder, Item, S, Slot);
		++BeltPicks;
	}
	if (ClickTime && !S.IsEmpty())
	{
		LastBeltPress = {Holder, Item, Slot};
		LastBeltEpoch = Gear.Epoch;
		LastBeltClickTime = *ClickTime;
	}
}

EIUnitView::CasterView AEICampaignViewController::FieldSpells(uint64 Caster) const
{
	// Recheck a slot or wheel key even if its former caster is still drawn.
	return EIUnitView::ReadSpells(FieldLeaderBody(Caster));
}

bool AEICampaignViewController::SeatCasterSpell(uint64 Caster, int32 Slot, FString& Spell) const
{
	const auto List = FieldSpells(Caster);
	if (!List.Has(Slot)) return false;
	Spell = List.Code(Slot);
	return true;
}

bool AEICampaignViewController::SeatSpellSlot(uint64 Caster, int32 Slot, FString& Spell, bool& bUsable,
	std::vector<ei::unitview::SpellNeed>& Needs) const
{
	const auto List = FieldSpells(Caster);
	if (!List.Has(Slot)) return false;
	Spell = List.Code(Slot);
	bUsable = List.Usable(Slot);
	Needs.clear();
	if (!bUsable) Needs = List.Needs(Slot);
	return true;
}

bool AEICampaignViewController::SeatPadAimSource(AActor*& Caster, FString& Spell, TOptional<FVector>& Target) const
{
	if (FieldDirectView()) return false;
	const auto Belt = SeatBeltChoice();
	const bool bBelt = !Belt.Item.IsEmpty();
	const FString Choice = bBelt ? Belt.Item : SeatArmedSpell();
	if (Choice.IsEmpty()) return false;
	// A stale belt holder cannot lend its item to the new leader.
	const uint64 Id = bBelt ? Belt.Holder : FieldLearnedCaster(Choice);
	FEISeatUnit Unit;
	if (!FieldOwnLivingUnit(Id, Unit) || !Unit.Body) return false;
	Caster = Unit.Body;
	Spell = Choice;
	FEISeatPadMark Mark;
	if (FieldPadTargetShown(Mark)) Target = Mark.Lever ? Mark.Lever->GetActorLocation() : Mark.Feet;
	return true;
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
		const uint64 Target = EIBeltCast::QuickTarget(*Data->Game().db, TCHAR_TO_UTF8(*Spell), Caster,
			[this](uint64 Unit) { return SeatQuickEnemy(Unit); });
		if (!Target)
		{
			UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\nomagic.wav"));
			++SpellRefusals;
			return;
		}
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
		// pending_spell = "": a picked spell or belt item ends, and the cast goes out at once.
		FieldTargetMode = EIFieldTargetMode::None;
		SeatCancelPendingChoice();
		SpellCastsNow += FieldCastNow(Target, Spell) ? 1 : 0;
		return;
	}
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	if (SeatArmedSpell() == Spell)
	{
		SeatDisarmSpell();  // the picked spell again drops it
		return;
	}
	CancelTouchTarget();  // Game.begin_cast: the aim, Follow, Use/Steal and a picked belt item end
	if (SeatStoreSpell(Caster, Spell)) ++SpellPicks;
}

uint64 AEICampaignViewController::FieldLearnedCaster(const FString& Spell) const
{
	// Game.cast_on resolves selected[0] again. The new leader must know the spell, and a
	// silence received since the pick must stop the preview and the order on this seat.
	if (Spell.IsEmpty() || !SeatCastAllowed()) return 0;
	const uint64 Caster = FieldDirectLeader();
	if (!SeatMayOrderCaster(Caster)) return 0;
	const auto Slots = FieldSpells(Caster);
	const int32 Slot = Slots.Find(Spell);
	return Slot != INDEX_NONE && Slots.Usable(Slot) ? Caster : 0;
}

bool AEICampaignViewController::FieldCastNow(uint64 Target, const FString& Spell)
{
	// A quick cast never leaves a picked spell, even when the submission fails (PAR-fe79266).
	const bool bSent = Target && SeatStoreSpell(FieldDirectLeader(), Spell) && FieldAimPending(Target, nullptr);
	if (!bSent && SeatArmedSpell() == Spell) SeatDisarmSpell();
	return bSent;
}

bool AEICampaignViewController::FieldCanAimPending(uint64 Target, const FVector* Ground) const
{
	// A preview can refresh the view it reads but never sends an order or consumes the choice.
	return const_cast<AEICampaignViewController*>(this)->SeatAimPending(Target, Ground, true);
}

bool AEICampaignViewController::FieldAimPending(uint64 Target, const FVector* Ground)
{
	// Only a confirmed order ends a pad, direct or portrait choice. A field click consumes even a miss.
	if (!SeatAimPending(Target, Ground, false)) return false;
	SeatCancelPendingChoice();
	return true;
}

bool AEICampaignViewController::FieldCastPortrait(uint64 Target, bool bPreviewOnly)
{
	// Game.cast_portrait leaves an unfit target armed. Follow, a spell and a belt item end the same aim.
	FEISeatUnit Unit;
	if (!Target || !SeatUnit(Target, Unit) || !Unit.bAlive) return false;
	if (StripFollowOn())
	{
		if (!SeatHasSelection()) return false;
		if (bPreviewOnly) return true;
		FEIForcedTarget On;
		On.Unit = Target;
		On.Body = Unit.Body;
		SeatFollowClick(On);
	}
	else if (!SeatAimPending(Target, nullptr, bPreviewOnly)) return false;
	if (!bPreviewOnly) CancelTouchTarget();
	return true;
}

bool AEICampaignViewController::SeatPendingFriendly() const
{
	if (SeatBeltPicked() && !SeatBeltChoice().Holder) return false;
	const FString Spell = SeatPendingSpell();
	auto* Data = UEIGameDataSubsystem::Get(this);
	return !Spell.IsEmpty() && Data && Data->IsOpen() && Data->Game().db
		&& !ei::spells::offensive(*Data->Game().db, TCHAR_TO_UTF8(*Spell));
}

bool AEICampaignViewController::SeatSelfCastOk() const
{
	const uint64 Caster = SeatDirectHeld();
	return Caster && FieldCanAimPending(Caster);
}

bool AEICampaignViewController::FieldCastInPlace() const
{
	// Game.pending_in_range uses the active view, independently of input focus. The campaign can
	// choose a direct view before it takes its leader. Local co-op exposes only its held view.
	return FieldDirectView() || SeatDirectDriving();
}

void AEICampaignViewController::FieldSpellSubmitted(uint64 Caster, uint64 Target, const FString& Spell, FVector2D From, FVector2D At)
{
	// Game.issue starts a burst for a friendly spell on the caster or the ground at its feet.
	if (!Caster || (Target ? Target != Caster : !From.Equals(At, 0.01))) return;
	auto* Data = UEIGameDataSubsystem::Get(this);
	if (Data && Data->IsOpen() && Data->Game().db && !ei::spells::offensive(*Data->Game().db, TCHAR_TO_UTF8(*Spell)))
		NoteSelfCast(Caster, Spell);
}

void AEICampaignViewController::FieldHoldSelfCast(uint64 Caster)
{
	if (!Caster || Caster != FieldDirectLeader() || (SeatDirectHeld() && SeatDirectHeld() != Caster)) return;
	SeatStopDirectMove();
	SeatDirectHoldNeutral();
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
	SelfCastKey = FSeatSpellKey();
	SelfCastKey.Caster = Caster;
	SelfCastKey.Spell = Spell;
	SelfCastKey.At = FPlatformTime::Seconds();
}

bool AEICampaignViewController::SelfCastKeyBlocked(uint64 Caster, const FString& Spell, double Now)
{
	// Game._self_cast_key_blocked: a burst belongs to its first self-cast.
	if (!Caster || SelfCastKey.Caster != Caster || SelfCastKey.Spell != Spell) return false;
	// The host supplies the exact order phase. A script action has its own clip
	// and cannot count as a cast. The network grace ends at the first response.
	using ei::unitview::CastStage;
	const double Age = Now - SelfCastKey.At;
	const auto StillCasting = [&]()
	{
		if (!SeatMayOrderCaster(Caster)) return false;
		const auto List = FieldSpells(Caster);
		const int32 Slot = List.Find(Spell);
		if (Slot == INDEX_NONE || !List.Usable(Slot)) return false;
		const auto Stage = List.Stage();
		const bool bEcho = List.Published && !SelfCastKey.bObserved && Age < ei::coopguest::SelfCastOrderWait;
		if (Stage != CastStage::Idle) SelfCastKey.bObserved = true;
		const auto* Clip = Stage == CastStage::Playing ? List.Shown : nullptr;
		return ei::controls::selfCastTapBlocked(Clip != nullptr, Clip ? Clip->ClipTime() : 0.0f,
			Clip ? Clip->ClipLength() : 0.0f, Stage == CastStage::Queued || bEcho, Age);
	};
	const bool bBlocked = StillCasting();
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
		SpellDoubleTaps += FieldCastPortrait(Caster) ? 1 : 0;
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
	return FieldAimWheelUp() || (Pad && Pad->WheelOpen());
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
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !SeatVillage() || !SeatWorldReady() || FieldScreenUp() || !EIControlGuide::LocalUIAvailable(*this) || !FieldPointerAt(X, Y)) return false;
	const uint64 Key = FieldPointerUnit();
	FEISeatUnit U;
	if (!Key || !SeatUnit(Key, U) || !U.bAlive || !U.bShown) return false;
	const int64* Id = SeatPersona(Key);
	const FString* Found = Id ? Data->VillagePersona(*Id) : nullptr;
	if (Found) Title = EIUnitView::StoryLabel(*Found, U.Skin);
	return Found != nullptr;
}

void AEICampaignViewController::FieldSeatMessage(const FString& Text, const FLinearColor& Color, const FEIFieldSource& Source)
{
	AEIPlayGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	if (GS) GS->AddSeatMessage(Text, Color, Source);
	else if (UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(this)) Briefings->Note(Text);
	// Log first, independent of the current tab and visibility. Loot never uses the chat overlay (GH-362).
	const AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	if (!ei::hud::messageNoticeToo(GS && Hud && Hud->CanShowFieldLog(this), Hud && Hud->IsFieldLogShown(), Hud ? Hud->MessageLog().mode : 0, Source.IsLoot())) return;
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
	FieldSeatMessage(Line, FLinearColor(FColor::FromHex(FString::Printf(TEXT("%06X"), ei::play::questNoteColor(Var)))), EEIFieldLine::Campaign);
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
void AEICampaignViewController::FieldSeatLootCopy(const FEICoopGuestEvent& Event)
{
	FieldSeatMessage(UEICoopSessionSubsystem::CopyText(this, Event), EIFieldLogColor(), EEIFieldLine::Copy);
	// SmileFaces.copy: a shared loot copy's taker is this seat's own living hero.
	FieldSeatSmile(SeatBirdHero());
}
FString AEICampaignViewController::FieldPickupText(const UObject* Context, const FEIFieldSource& Source)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen() || Source.Item.IsEmpty() || Source.Count <= 0) return {};
	const FString Label = Data->TextLine(TEXT("string combat_picked_up")) + TEXT(" ");
	if (Source.Item != TEXT("money")) return Label + Data->ItemLogText(Source.Item, Source.Count);
	const FString Fmt = Data->TextLine(TEXT("string format_money"));
	return Label + (Fmt.Contains(TEXT("%d")) ? Fmt.Replace(TEXT("%d"), *FString::FromInt(Source.Count))
		: FString::Printf(TEXT("%s (%d)"), *Fmt, Source.Count));
}

void AEICampaignViewController::FieldSeatPickedUp(const TArray<FString>& Ids, const TArray<int32>& Counts, int32 Money)
{
	// CL-218, GH-363. Live and restored receipts use this seat's language. Only a live find adds trophies.
	AEIPlayGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	const auto Log = [this](const FEIFieldSource& Source)
	{
		const FString Line = FieldPickupText(this, Source);
		if (!Line.IsEmpty()) FieldSeatMessage(Line, EIFieldLogColor(), Source);
	};
	for (int32 I = 0; I < Ids.Num(); ++I)
	{
		const int32 Count = Counts.IsValidIndex(I) ? FMath::Max(1, Counts[I]) : 1;
		if (GS) GS->AddTrophy(Ids[I], Count);
		Log(FEIFieldSource(Ids[I], Count));
	}
	if (Money > 0) Log(FEIFieldSource(TEXT("money"), Money));
}

void AEICampaignViewController::FieldOpenOverlay(bool bPlayers)
{
	const UEICoopFrontend* Coop = UEICoopFrontend::Get(this);
	if (const TSharedPtr<SEICoopOverlay> Overlay = Coop ? Coop->Overlay() : nullptr)
	{
		if (!bPlayers) Overlay->OpenChat();
		else if (SeatCanManageGame()) Overlay->OpenPlayers();
	}
}

void AEICampaignViewController::FieldEscAction(const FString& Action)
{
	FEISeatScreens S;
	SeatScreens(S);
	if (S.Authority)
	{
		FString& Presses = S.Authority->EscActions;
		Presses += (Presses.IsEmpty() ? TEXT("") : TEXT(" ")) + Action;
	}
	if (Action == TEXT("resume"))
	{
		FieldCloseEscMenu();
	}
	else if (Action == TEXT("players") && SeatCanManageGame())
	{
		// GameHUD.open_players: the host's player list with Kick / Ban.
		FieldCloseEscMenu();
		FieldOpenOverlay(true);
	}
	else if (Action == TEXT("quicksave") || Action == TEXT("quickload"))
	{
		// The pad's shortcuts in the Esc menu: the quick keys' actions, the menu closed first when allowed.
		const bool bSave = Action == TEXT("quicksave");
		FieldQuick(bSave);
	}
	else if (Action == TEXT("save") || Action == TEXT("load"))
	{
		const bool bSave = Action == TEXT("save");
		if (S.Authority)
		{
			S.Authority->OpenSaveLoad(bSave, true);
		}
		else
		{
			FieldQuick(bSave, true);
		}
	}
	else if (Action == TEXT("exit"))
	{
		// (menu, "quit", "quit_msg"): yes leaves to the main menu (a guest leaves the session and the host's game
		// goes on); the cross stays in the Esc menu.
		const auto Box = FieldEscQuestion();
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		if (!Box || Box->IsUp() || !Data || !Data->IsOpen()) return;
		FieldCoverEsc(true);
		TWeakObjectPtr<AEICampaignViewController> Self(this);
		Box->Ask(Data->TextLine(TEXT("string quit")), Data->TextLine(TEXT("string quit_msg")), false, [Self](bool bYes)
		{
			AEICampaignViewController* Seat = Self.Get();
			if (!Seat) return;
			if (bYes) Seat->FieldQuitConfirmed();
			else Seat->FieldCoverEsc(false);
		});
	}
	else if (Action == TEXT("options"))
	{
		FieldOpenOptions();
	}
	else
	{
		if (S.Authority) ++S.Authority->EscNotPorted;
	}
}

// Game.order_on in town sends the pointer's ground to the first living own party member.
void AEICampaignViewController::FieldVillageWalk(const FVector& Ground, bool bRun)
{
	const auto Mine = FieldClickParty(true);
	if (!Mine.IsEmpty()) OrderMove(Ground, bRun, true, {}, Mine[0]);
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
	if (SeatSelectClicked(Next, false)) FieldSaySelected(Next, SeatOwnBody(Next));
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
		const FVector& At = bGround ? *Ground : On.Feet;
		if (OrderMove(At, bRun, bGround))
			FieldForcedLast = FEIForcedOrder{bGround ? EIForcedOrder::MoveGround : EIForcedOrder::Move, On.Unit, At, bRun, -1};
		return true;
	}
	if (On.Unit && On.bAlive)
	{
		// A living unit is attacked at that part, whatever its side.
		if (!ei::controls::commandAllowed(bVillage, ei::controls::Command::Attack)) return true;
		if (FieldUnitOrder(ei::coop::Action::Attack, On.Unit, bRun, Aim))
			FieldForcedLast = FEIForcedOrder{EIForcedOrder::Attack, On.Unit, On.Feet, bRun, Aim};
		return true;
	}
	if (!Ground || !ei::controls::commandAllowed(bVillage, ei::controls::Command::Move, 2, true)) return false;
	if (OrderMove(*Ground, bRun, false, Aim))
		FieldForcedLast = FEIForcedOrder{EIForcedOrder::Swarm, 0, *Ground, bRun, Aim};
	return true;
}

bool AEICampaignViewController::FieldUseLever(AEILever& Lever, bool bRun, bool bFirstOnly)
{
	// Game.order_on chooses the selection. Only a Use/Steal pick names just the caster.
	// Resolve that choice here, before either local execution or transmission.
	if (!SeatWorldReady()) return false;
	TArray<FEISeatMember> Selected;
	SeatOwnUnitStates(Selected, true);
	TArray<uint64> Units;
	for (const auto& Member : Selected)
	{
		if (Member.Selectable()) Units.Add(Member.Unit);
		if (bFirstOnly) break;
	}
	if (Units.IsEmpty() || !SeatUseLever(Lever, bRun, Units)) return false;
	++FieldLeverOrders;
	return true;
}

TArray<uint64> AEICampaignViewController::FieldClickParty(bool bVillageLeader) const
{
	TArray<uint64> Units;
	if (bVillageLeader)
	{
		SeatOwnLivingUnits(Units);
		if (Units.Num() > 1) Units.SetNum(1);
	}
	else SeatOwnSelectedLiving(Units);
	return Units;
}

bool AEICampaignViewController::FieldOrderOn(uint64 Unit, AActor* Body, bool bAdd, bool bDouble, bool bPointer, AEILever* TargetLever)
{
	// game.gd order_on, one flow on every seat (CL-338).
	ei::controls::Click C;
	FieldClickFacts(Unit, C);
	C.add = bAdd;
	AEILever* Lever = C.village ? nullptr : bPointer ? FieldPointerLever(true) : TargetLever;
	C.lever = Lever != nullptr;
	FVector Ground;
	const bool bGround = bPointer && FieldPointerGround(Ground);
	const ei::controls::Order Order = ei::controls::orderOn(C);
	if (Order == ei::controls::Order::Select)
	{
		// The click is consumed even when its old body has become unavailable.
		if (FieldMember(Unit).Selectable()) FieldSelectClicked(Unit, Body, bAdd, bDouble);
		return true;
	}
	if (Order == ei::controls::Order::VillageMove)
	{
		if (!bGround) return false;
		FieldVillageWalk(Ground, bDouble);
		return true;
	}
	// Revive, talk, loot, attack, the move to a unit or the lever beside it: the authority decides on its own facts.
	if (C.unit)
	{
		// In the field, only the retained selection can act. In a village talk, selection is immaterial.
		// A fallen body can still be a revive, which needs the selected helpers in both places.
		const auto Actors = FieldClickParty(C.village && C.alive);
		return !Actors.IsEmpty() && SeatClickOrder(Unit, Actors, bAdd, bDouble, bGround ? &Ground : nullptr, Lever);
	}
	if (Order == ei::controls::Order::Lever) return FieldUseLever(*Lever, bDouble);
	if (Order != ei::controls::Order::Move || !bGround) return false;
	OrderMove(Ground, bDouble, true);
	return true;  // A ground click is consumed even if the last unit has just changed hands.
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
	if (ei::controls::pickedTakesClick(Force, !SeatArmedSpell().IsEmpty(), SeatBeltChoice().Holder != 0, StripFollowOn(), StripScienceOn()))
	{
		const bool bDouble = FieldGesture.doubleClick(FPlatformTime::Seconds());
		FieldPointerTarget(On);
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
		const bool bGround = FieldPointerGround(Ground);
		if (!FieldAimPending(On.Unit, bGround ? &Ground : nullptr)) SeatCancelPendingChoice();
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
	const bool bDouble = FieldGesture.doubleClick(FPlatformTime::Seconds());
	FieldPointerTarget(On);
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
		const bool bGround = bNeedGround && FieldPointerGround(Ground);
		FieldForcedOn(Force, On, bGround ? &Ground : nullptr, bDouble, Aim);
		return;
	}
	FieldOrderOn(On.Unit, On.Body, bAdd, bDouble, true);
}

void AEICampaignViewController::FieldSaySelected(uint64 Unit, AActor* Body)
{
	++FieldSelectedSaid;
	// A delayed click can refer to an old roster or to a body that was replaced during travel.
	if (!SeatFieldSession() || !Body || Body != SeatOwnBody(Unit)) return;
	if (UEIAudioSubsystem::Ack(Body, ei::acks::SELECTED) == EEIAckDelivery::Local) ++SelectAcks;
}

void AEICampaignViewController::FieldSelectClicked(uint64 Unit, AActor* Body, bool bAdd, bool bDouble)
{
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\on_off.wav"));
	if (bDouble)
	{
		FieldFollowFace(Unit, Body);  // the first click selected it
		return;
	}
	if (SeatSelectClicked(Unit, bAdd)) FieldSaySelected(Unit, Body);
}

int32 AEICampaignViewController::FieldExitShown(int32 Exit) const
{
	// Open for this seat (white); open but not for this seat (amber); closed by the story (red). A guest's way back
	// from the base leads whatever the base's lock (GitHub #314 stage 2).
	if (SeatLeadsExit(Exit)) return 0;
	return SeatLabelExitOpen(Exit) ? 2 : 1;
}

FEISeatModes AEICampaignViewController::FieldSelectedModes() const
{
	// Game._keep_selection: a death or a change of controller can precede the next selection refresh.
	// Use the very same members for the dial, the aggression vote and the order.
	TArray<FEISeatMember> Selection;
	SeatOwnUnitStates(Selection, true);
	FEISeatModes Modes;
	std::vector<int> PageGaits;
	std::vector<bool> Flags;
	for (const auto& Member : Selection)
	{
		// An open gamepad page can retain a fallen companion's pose until selection refresh (CL-470).
		if (Member.bParty) PageGaits.push_back(Member.Gait);
		if (!Member.Selectable()) continue;
		Modes.Actors.Add(Member.Unit);
		Modes.Gaits.push_back(Member.Gait);
		Flags.push_back(Member.bAggressive);
	}
	Modes.WheelGait = ei::controls::selectionGait(PageGaits, Modes.Gaits.empty() ? -1 : Modes.Gaits.front());
	Modes.Aggression = ei::controls::selectionAggression(Flags);
	return Modes;
}

FEISeatMember AEICampaignViewController::FieldLeaderState() const
{
	TArray<FEISeatMember> Selection;
	SeatOwnUnitStates(Selection, true);
	for (const auto& Member : Selection)
		if (Member.Selectable()) return Member;
	return {};
}

uint64 AEICampaignViewController::FieldDirectLeader() const
{
	return FieldLeaderState().Unit;
}

const ei::enemybars::InputUse* AEICampaignViewController::FieldInputUse()
{
	const auto* Pad = UEIGamepadSubsystem::Get(this);
	DeviceInput.gamepad(Pad && Pad->Driving());
	return &DeviceInput;
}

int32 AEICampaignViewController::FieldViewFor(int32 ControlMode)
{
	// direct_control.gd active() reads PadInput.active on each seat.
	const ei::enemybars::InputUse* Use = FieldInputUse();
	return ei::camera::viewFor(ControlMode, Use && Use->pad);
}

bool AEICampaignViewController::FieldDirectView() const
{
	return ei::controls::directView(DirectViewMode());
}

bool AEICampaignViewController::FieldEnemyBarDirect(bool& bFirstPerson, const AActor*& Leader) const
{
	// enemy_bars.gd active() and entries(): direct := game.direct.active() (enemy_bars.gd:86, 117), a chosen direct view
	// with or without a leader (direct_control.gd:146-148); first person (control_mode 3, direct_control.gd:142-143)
	// leaves the leader's own bar out (enemy_bars.gd:135). CL-449: the host had asked its chosen view, a guest its view
	// with its leader drawn, so a guest's bars went off in a direct view without one.
	const bool bDirect = FieldDirectView();
	bFirstPerson = bDirect && DirectViewMode() == 3;
	Leader = FieldDirectBody();
	return bDirect;
}

void AEICampaignViewController::FieldLeverActors(TArray<float>& Skills) const
{
	// Game.world_tooltip on either seat (CL-361): a direct view without the pointer asks direct.leader() alone (none
	// without one); any other view every living own selected unit (Session.lever_requirement skips the fallen).
	TArray<uint64> Own;
	SeatOwnSelectedLiving(Own);
	const int32 Acting = ei::controls::leverTipActors(DirectViewMode(), SeatDirectPointer(), Own.Num());
	for (int32 I = 0; I < Acting; ++I)
		if (const auto Skill = SeatCharacter(Own[I]).LeverSkill()) Skills.Add(*Skill);
}

void AEICampaignViewController::FieldPadWalkStart(const FVector& LeaderAt)
{
	AEICameraPawn* Cam = SeatCamera();
	if (Cam && AEICameraPawn::ModernStyle() && !Cam->IsFollowing() && EIOptions::Get("cam_follow") == 1) Cam->Focus(LeaderAt);
}

void AEICampaignViewController::FieldSteerStart(uint64 Leader, const FVector* PadAt)
{
	// A direct or pad walk posts follow once. Followers then keep walking on their own.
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
		FieldUpdatePadTarget(EIGamepadRing::GroundDirection(Cam, Pad.State.movement()));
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
	TArray<FEISeatMember> States;
	SeatOwnUnitStates(States);
	bool bRisen = false;
	TSet<uint64> Dead;
	for (const auto& S : States)
	{
		if (!S.bAlive) Dead.Add(S.Unit);
		else if (FieldDeadLastTick.Contains(S.Unit)) bRisen = true;
	}
	FieldDeadLastTick = MoveTemp(Dead);
	if (bRisen) FieldRevived();
}

void AEICampaignViewController::FieldAskLeave(int32 Exit, const FString& Note)
{
	// GameHUD._show_leave_box on either seat: "leave_zone" / "leave_zone_msg", not over the seat's Esc menu, its
	// end-of-game notice or another box (ONE-leave). A refusal still answers (a guest's host waits for it).
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	SEIMessageBox* Box = Data && Data->IsOpen() ? FieldLeaveBox() : nullptr;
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

void AEICampaignViewController::FieldActivateInput(bool bNewWorld)
{
	if (!IsLocalController()) return;
	if (!SeatDirectHeld() && (bNewWorld || !FieldViewBlocked()))
	{
		bShowMouseCursor = true;
		FieldInputMode();
	}
	// A phone or -EITouch gets one bar, tied to this seat for its whole lifetime.
	if (TouchActions.IsValid() || !SEITouchActions::Enabled() || !SeatFieldSession()) return;
	if (GetNetMode() != NM_Client && !GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) return;
	if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
	{
		TouchActions = SNew(SEITouchActions).Controller(this);
		Viewport->AddViewportWidgetContent(TouchActions.ToSharedRef(), 1700);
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
	// A preview needs the current visible leader. Only the authority executing
	// an order needs its AI, which may be between controllers for a frame.
	if (!Leader || Leader != FieldDirectLeader() || !SeatUnit(Leader, Lead)) return false;
	LeaderAt = Lead.Feet;
	TArray<FEISeatUnitRef> Units;
	SeatUnits(Units);
	for (const FEISeatUnitRef& Ref : Units)
	{
		const uint64 Key = Ref.Key;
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
	TArray<FEISeatUnitRef> Units;
	SeatUnits(Units);
	for (const FEISeatUnitRef& Ref : Units)
	{
		const uint64 Key = Ref.Key;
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
	const uint64 Key = FieldUnitAtScreen(At, Skip);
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
	AEILever* Lever = nullptr;
	FEISeatUnit U;
	const bool bUnit = FieldReadPadTarget(true, U, Lever);
	Out.bLever = Lever != nullptr;
	if (!bUnit) return false;
	const uint64 Key = U.Unit;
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
	AEILever* Lever = nullptr;
	FEISeatUnit U;
	const bool bUnit = FieldReadPadTarget(false, U, Lever);
	T.bLever = Lever != nullptr;
	if (bUnit)
	{
		const uint64 Key = U.Unit;
		T.bUnit = true;
		T.bAlive = U.bAlive;
		T.bRevivable = FieldUnitRevivable(U);
		T.bHostile = U.bAlive && SeatHostileTo(FieldDirectLeader(), Key);
	}
	return T;
}

bool AEICampaignViewController::FieldPadTargetShown(FEISeatPadMark& Out, bool bRing) const
{
	// A soft target or the target held when the wheel opened.
	AEILever* Lever = nullptr;
	FEISeatUnit U;
	if (FieldReadPadTarget(bRing, U, Lever))
	{
		Out.Unit = U.Unit;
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
	const uint64 First = FieldDirectLeader();
	C.selection = First != 0;
	C.unit = Unit != 0;
	FEISeatUnit U;
	if (!Unit || !SeatUnit(Unit, U)) return;
	EICoopCommand::ReadClickTarget(C, U, SeatLocalPlayer(), SeatHostileTo(First, Unit));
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
	F.unitHostile = SeatHostileTo(FieldDirectLeader(), Unit);
	F.revive = FieldUnitRevivable(U);
	F.talkable = U.bTalks;
}
