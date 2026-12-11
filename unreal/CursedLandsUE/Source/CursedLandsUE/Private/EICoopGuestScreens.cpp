#include "EIEquipmentView.h"
#include "EIBeltCast.h"
// A guest's field in a co-op session: the belt's target (BeltStrip.use, Game.begin_belt,
// pending_target, cast_on), the dials' orders (GameHUD.set_move_mode, toggle_aggression,
// Game.set_speed), the journal and side quest keys, the Esc menu (GameHUD._open_menu,
// _on_esc_board) and the quests screen (Game.open_quests). The host checks every order.
#include "EIAudioSubsystem.h"
#include "EILever.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EICoopFrontend.h"
#include "EICoopGuest.h"
#include "EIControlGuide.h"
#include "EICoopHudState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EIDaylightSubsystem.h"
#include "EIEscSeat.h"
#include "EIDeathNotice.h"
#include "EIFormats_controls.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "EIHUD.h"
#include "EITouchActions.h"
#include "EIMessageBox.h"
#include "EIMovieSubsystem.h"
#include "EILoadingScreen.h"
#include "EIOptionsScreen.h"
#include "EISaveScreens.h"
#include "EIScriptSubsystem.h"
#include "EISideQuests.h"
#include "EISideQuestsPanel.h"
#include "EIText.h"
#include "EITravelMap.h"
#include "EIUnit.h"
#include "EIZoneObjectives.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"

void AEICoopSessionPlayerController::SendGuestNumber(ei::coopguest::Order Kind, int32 Number, bool bFlag)
{
	FEICoopGuestOrder Order;
	Order.Kind = uint8(Kind);
	Order.Number = Number;
	Order.bFlag = bFlag;
    if (Kind == ei::coopguest::Order::Gait || Kind == ei::coopguest::Order::Aggression)
    {
        for (const uint64 Id : HUDSelection().selected())
            if (GuestOwnView(int64(Id))) Order.Selection.Add(Id);
        if (Order.Selection.IsEmpty()) return;
    }
    SendGuestOrder(Order);
}
void AEICoopSessionPlayerController::GuestUseBelt(int32 Slot, bool bNow)
{
	FieldBeltUse(Slot, bNow);
}

// The guest's belt primitives (FieldBeltUse, EIFieldSeat.cpp); the holder and its cell are FieldBeltItem's (CL-357).
bool AEICoopSessionPlayerController::SeatBeltAllowed() const
{
	return ei::controls::commandAllowed(GuestState.bVillage, ei::controls::Command::Use);
}

bool AEICoopSessionPlayerController::SeatBeltHasEnemy(uint64 Holder) const
{
	// QuickCastEnemies is published per caster (PAR-23c899b). The host resolves the nearest visible enemy from the
	// acting unit again when it applies the order.
	const auto* Caster = const_cast<AEICoopSessionPlayerController*>(this)->HUDView(int64(Holder));
	return Caster && const_cast<AEICoopSessionPlayerController*>(this)->HUDQuickCastTarget(*Caster) > 0;
}

bool AEICoopSessionPlayerController::SeatBeltUseNow(uint64 Holder, const FString& Item, bool bOffensive, int32 Slot)
{
	CoopHUD->Selection.cancel();
	FEICoopGuestOrder Order;
	Order.Kind = uint8(ei::coopguest::Order::Belt);
	Order.Character = int64(Holder);
	Order.A = Item;
	Order.Slot = Slot;
	SendGuestOrder(Order);
	return true;
}

bool AEICoopSessionPlayerController::SeatBeltArmed(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot) const
{
	return GuestBelt == Item && GuestBeltSlot == Slot && CoopHUD->BeltCaster == int64(Holder) && CoopHUD->BeltEpoch == EIEquipmentView::Read(const_cast<AEICoopSessionPlayerController*>(this)).Epoch;
}

void AEICoopSessionPlayerController::SeatArmBelt(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot)
{
	CoopHUD->BeltCaster = int64(Holder);
	CoopHUD->BeltEpoch = EIEquipmentView::Read(this).Epoch;
	GuestBelt = Item;
	GuestBeltSlot = Slot;
}
int64 AEICoopSessionPlayerController::GuestAimCaster() const
{
	return GuestBelt.IsEmpty() ? int64(HUDSelection().caster()) : CoopHUD->BeltCaster;
}
TOptional<bool> AEICoopSessionPlayerController::HUDBeltAimValid(int64 Target, const FVector* Ground)
{
	if (GuestBelt.IsEmpty()) return {};
	if (!Target && !Ground) return false;
	// Game.pending_target and cast_on on what this process knows; the host checks again. CL-377: the host's own
	// decision (EIBeltCast::Aim, which its Order runs) on the facts the host published for the holder (FromView: the
	// script hold and Feeblemind of its row, the record's belt), so a holder the host refuses is refused here too.
	const auto Equipment = EIEquipmentView::ReadGuest(*this, CoopHUD->BeltCaster);
	const auto* Holder = Equipment.Ready ? HUDView(int64(Equipment.Entity)) : nullptr;
	if (!Holder || Equipment.Epoch != CoopHUD->BeltEpoch) return false;
	const auto* View = Target ? HUDView(Target) : nullptr;
	const bool bLiving = View && View->alive;
	// Transport: the order carries "no place" as (0, 0) (GuestAimedBelt reads it so), so this click is that too.
	const bool bGround = Ground && !FVector2D(Ground->X, Ground->Y).IsNearlyZero();
	return EIBeltCast::Aim(this, EIBeltCast::FromView(*Holder, Equipment.Quick), GuestBelt, bLiving,
		bLiving ? FVector(View->feet[0], View->feet[1], View->feet[2]) : FVector::ZeroVector,
		Target != 0 && uint64(Target) == Equipment.Entity, bGround ? Ground : nullptr, GuestBeltInPlace(), GuestBeltSlot).bOk;
}
bool AEICoopSessionPlayerController::GuestBeltInPlace() const
{
	// CastOn's in place: the direct views confirm on the spot, as the guest's spells (HUDCastRequest).
	return GuestDirect.Entity && GuestDirect.Mode > 1;
}
bool AEICoopSessionPlayerController::GuestAimBelt(int64 Target, const FVector* Ground)
{
	if (!HUDBeltAimValid(Target, Ground).Get(false))
	{
		++BeltRefusals;
		return false;
	}
	FEICoopGuestOrder Order;
	Order.Kind = uint8(ei::coopguest::Order::Belt);
	const auto Equipment = EIEquipmentView::ReadGuest(*this, CoopHUD->BeltCaster);
	const int32 Item = EIEquipmentView::FindQuick(Equipment.Quick,GuestBelt,GuestBeltSlot);
	if (!Equipment.Quick.IsValidIndex(Item)) return false;
	Order.Character = Equipment.Entity;
	Order.A = Equipment.Quick[Item];
	Order.Slot = Item;
	Order.bFlag = true;
	Order.Number = GuestBeltInPlace() ? 1 : 0;
	const auto* View = Target ? HUDView(Target) : nullptr;
	Order.Entity = View && View->alive ? Target : 0;
	Order.Point = Ground ? *Ground : FVector::ZeroVector;
	SendGuestOrder(Order);
	++GuestBeltAims;
	return true;
}
std::string AEICoopSessionPlayerController::GuestPendingSpell() const
{
	if (GuestBelt.IsEmpty()) return HUDSelection().pendingSpell();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	return Data && Data->IsOpen() && Data->Game().db ? ei::shops::beltSpell(*Data->Game().db, TCHAR_TO_UTF8(*GuestBelt)) : std::string();
}
bool AEICoopSessionPlayerController::GuestAimPending(int64 Target, const FVector* Ground, bool bPreviewOnly)
{
	if (!GuestBelt.IsEmpty())
	{
		if (bPreviewOnly) return HUDBeltAimValid(Target, Ground).Get(false);
		// An invalid aim keeps the item picked, as the host's CastOn preview before its cast.
		if (!GuestAimBelt(Target, Ground)) return false;
		GuestBelt.Reset();
		return true;
	}
	return Super::GuestAimPending(Target, Ground, bPreviewOnly);
}
bool AEICoopSessionPlayerController::HUDAimedClick(int64 Target, bool bFace)
{
	if (bFace && StripFollowOn())
	{
		const auto* View = HUDView(Target);
		if (View && View->alive && !HUDSelection().selected().empty())
		{
			GuestFollowOn(Target);
			CancelTouchTarget();  // Game.cast_portrait: cancel_touch_target, the aim and Follow end (the host's CastPortrait)
		}
		return true;
	}
	if (GuestBelt.IsEmpty()) return false;
	FVector Ground = FVector::ZeroVector;
	const bool bGround = !bFace && HUDGround(Ground);
	const bool bSent = GuestAimBelt(Target, bGround ? &Ground : nullptr);
	// The field's click ends the choice whatever it found; a face's only when it was valid
	// (PartyFaces._gui_input: an invalid one stays armed, a valid one ends the aim too: cast_portrait).
	if (bSent && bFace) CancelTouchTarget();
	if (bSent || !bFace) GuestBelt.Reset();
	return true;
}
void AEICoopSessionPlayerController::HUDSpellPicked()
{
	// The host's UseSpell: the spell replaces Follow, Use/Steal, the wheel's aim and a picked belt item.
	GuestBelt.Reset();
	FieldTargetMode = EIFieldTargetMode::None;
	WheelAim = -1;
}
void AEICoopSessionPlayerController::CancelHUDTarget()
{
	GuestBelt.Reset();
	FieldTargetMode = EIFieldTargetMode::None;
	Super::CancelHUDTarget();
}
void AEICoopSessionPlayerController::HUDEscape()
{
	if (!EICoopGuest::IsGuest(this))
	{
		Super::HUDEscape();
		return;
	}
	// Game._unhandled_input's cancel, every seat's (FieldCancelPress, CL-334); the host lets only the talking player
	// skip a walk (SkipBy).
	FieldCancelPress(true);
}
void AEICoopSessionPlayerController::GuestSetGait(int32 Gait)
{
	FieldSetGait(Gait);
}
void AEICoopSessionPlayerController::GuestToggleAggression()
{
	FieldToggleAggression();
}
// The guest's dial primitives (FieldSetGait, FieldToggleAggression): its own party records; the host's next
// record shows the gait, the aggression is shown at once and confirmed.
bool AEICoopSessionPlayerController::SeatHasSelection() const
{
	return EICoopGuest::IsGuest(this) && !HUDSelection().selected().empty();
}
bool AEICoopSessionPlayerController::SeatGaitAllowed(int32 Gait) const
{
	return ei::controls::commandAllowed(GuestState.bVillage, ei::controls::Command::Gait, Gait);
}
bool AEICoopSessionPlayerController::SeatAggressionAllowed() const
{
	return EICoopGuest::IsGuest(this) && ei::controls::commandAllowed(GuestState.bVillage, ei::controls::Command::Aggression);
}
void AEICoopSessionPlayerController::SeatApplyGait(int32 Gait)
{
	SendGuestNumber(ei::coopguest::Order::Gait, Gait, false);
}
int32 AEICoopSessionPlayerController::SeatSelectionAggression() const
{
	// The seat's own selected units' flags; the fold is shared (ei::controls::selectionAggression, CL-380).
	std::vector<bool> Flags;
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	for (const uint64 Id : HUDSelection().selected())
		if (const auto* View = Self->GuestOwnView(int64(Id))) Flags.push_back(View->aggressive);
	return ei::controls::selectionAggression(Flags);
}
void AEICoopSessionPlayerController::SeatApplyAggression(bool bOn)
{
	// The host decides and the units' views bring the new mode back; nothing is predicted here (CL-36).
	SendGuestNumber(ei::coopguest::Order::Aggression, 0, bOn);
}
void AEICoopSessionPlayerController::GuestClockSector(int32 Sector)
{
	// Game.set_speed in a network game: the one request every seat makes (FieldClock, CL-355); no clock of its own,
	// only the host's shared one.
	FieldClock(Sector);
}
bool AEICoopSessionPlayerController::SeatClockAllowed(int32 Sector) const
{
	// The host's ClockAllowed: its answer for the pause (bClockEnabled = ClockAllowed(0): the shared-clock switch, a
	// village, a film's hold) with the sector's village and route-map rule it applies (ei::controls::speedAllowed), all
	// from the host's view; the switch is not derived a second time here.
	return GuestState.bClockEnabled && ei::controls::speedAllowed(Sector, GuestState.bVillage, GuestState.bMapOpen);
}
bool AEICoopSessionPlayerController::SeatClockPermitted(int32 Sector) const
{
	// Session.can_change_clock on a guest: the host's grant (its GuestClock asks it again as the authority).
	return ei::coopguest::clockPermitted(Sector, GuestState.Permissions);
}
void AEICoopSessionPlayerController::SeatApplyClock(int32 Sector)
{
	// Transport: only a guest's process has a host to ask; GuestClock decides and the view brings the clock back.
	if (EICoopGuest::IsGuest(this)) SendGuestNumber(ei::coopguest::Order::Clock, Sector, false);
}
void AEICoopSessionPlayerController::GuestToggleJournal()
{
	if (auto* Hud = Cast<AEIHUD>(GetHUD()); Hud && EICoopGuest::IsGuest(this)) Hud->ToggleJournal();
}
void AEICoopSessionPlayerController::GuestQuick(bool bSave, bool bLatest)
{
	// Session.can_quick_save_load, with the host's own check behind it.
	if (!EICoopGuest::IsGuest(this)) return;
	const TCHAR* Line = GuestQuickRefusal(bSave);
	if (!Line)
	{
		++GuestQuickSent;
		ServerSessionCommand(bSave ? uint8(ei::netmenu::PermSave) : bLatest ? uint8(ei::netmenu::GuestLoadLatest) : uint8(ei::netmenu::PermLoad));
		return;
	}
	++GuestQuickRefused;
	LastQuickRefusal = Line;
	if (auto* Frontend = UEICoopFrontend::Get(this)) Frontend->Notice(EIText::T(Line));
}
const TCHAR* AEICoopSessionPlayerController::GuestQuickRefusal(bool bSave) const
{
	// PAR-7727972: the refusal names its reason (ei::coopguest::quickRefusal, the rule SeatQuickAllowed asks); before,
	// every refusal said the host had not allowed it, also in LMP, and the split party was never known here.
	using ei::coopguest::QuickRefusal;
	switch (ei::coopguest::quickRefusal(bSave, GuestState.Permissions, GuestState.bLmp, GuestState.bSplit))
	{
	case QuickRefusal::None: return nullptr;
	case QuickRefusal::Lmp: return bSave ? TEXT("The original multiplayer campaign keeps no saves.") : TEXT("The original multiplayer campaign has no saves to load.");
	case QuickRefusal::Split: return bSave ? TEXT("The game cannot be saved while a player is away at the base.") : TEXT("The game cannot be loaded while a player is away at the base.");
	default: return bSave ? TEXT("The host has not allowed you to trigger quicksave.") : TEXT("The host has not allowed you to trigger quickload.");
	}
}
bool AEICoopSessionPlayerController::GuestMenuUp() const
{
	// The host's IsEscMenuOpen rule (CL-379): the frame held for the menu counts too.
	return FieldEscMenuUp();
}

bool AEICoopSessionPlayerController::SeatMenusOver() const
{
	// AEIHUD::DrawUnderMenus's guest primitive (CL-368): this seat's screens that are the host's Esc menu (with its
	// options), objectives screen (asked for or up, as IsObjectivesOpen) and route map.
	return GuestMenuUp() || bGuestObjectivesPending || (GuestObjectiveScreen && GuestObjectiveScreen->IsUp()) || (GuestMap && GuestMap->IsOpen());
}

bool AEICoopSessionPlayerController::SeatObjectivesUp() const
{
	return bGuestObjectivesPending || (GuestObjectiveScreen && GuestObjectiveScreen->IsUp());
}

bool AEICoopSessionPlayerController::SeatNoticeUp() const
{
	return GuestNotice && GuestNotice->IsUp();
}

bool AEICoopSessionPlayerController::SeatEscMenuBlocked() const
{
	return GuestMap && GuestMap->IsOpen();
}

bool AEICoopSessionPlayerController::SeatMapUp() const
{
	return GuestMap && GuestMap->IsOpen();
}

bool AEICoopSessionPlayerController::HUDFieldBlocked() const
{
	if (const auto* Loading=UEILoadingScreen::Get(this);Loading && Loading->BlocksGameplayInput()) return true;
	if (!EICoopGuest::IsGuest(this)) return false;
	if (FieldScreenUp()) return true;  // every seat's hud.blocks_input (CL-329)
	return !EIControlGuide::LocalUIAvailable(*this);
}

bool AEICoopSessionPlayerController::HUDClicksBlocked() const
{
	if (const auto* Loading=UEILoadingScreen::Get(this);Loading && Loading->BlocksGameplayInput()) return true;
	if (!EICoopGuest::IsGuest(this)) return false;
	if (FieldScreenUp()) return true;  // every seat's hud.blocks_input (CL-329)
	return !EIControlGuide::LocalUIAvailable(*this, false);
}

bool AEICoopSessionPlayerController::HUDVillage() const
{
	return EICoopGuest::IsGuest(this) && GuestState.bVillage;
}

bool AEICoopSessionPlayerController::HUDCursorFacts(int64 Target, ei::cursor::FieldHover& F, ei::cursor::FieldProbes& P)
{
	// PAR-5dbddf7: no village-and-dead-hero gate; the host's SeatCursorFacts has none and ei::cursor::field decides the
	// village itself (a companion still talks and walks to exits there).
	if (!EICoopGuest::IsGuest(this) || GuestState.TutorialEpoch != ReplicaEpoch() || GuestState.TutorialHero != GuestOwnEntity()) return false;
	// The selection, the village and the armed choice are FieldCursorHover's (every seat); the unit is this seat's.
	const auto& Selected = HUDSelection().selected();
	if (const auto* View = Target ? HUDView(Target) : nullptr)
	{
		F.unit = true;
		F.unitDead = !View->alive;
		F.unitOwn = View->party;
		F.unitSelected = std::any_of(Selected.begin(), Selected.end(), [Target](auto Id) { return int64(Id) == Target; });
		// world.is_enemy(selected[0], u) on every seat (CL-422): the authority's FieldEnemyOf for this seat's first
		// selected unit, as the host's cursor asks it of its own Selected[0] (the hero's list answered any selection).
		F.unitHostile = !Selected.empty() && GuestState.PartyHostileTo(int64(Selected[0]), Target);
		F.revive = GuestCanRevive(*View);
		F.talkable = GuestState.Talkable.Contains(Target);
	}
	P.lever = [this]
	{
		float PX = 0.0f, PY = 0.0f;
		// PAR-5dbddf7: in a village too, as the host's probe (the shared rule asks it before its village branch).
		return HUDPointer(PX, PY) && EIPickLever(*this, PX, PY);
	};
	P.directLever = [this]
	{
		float PX = 0.0f, PY = 0.0f;
		return HUDPointer(PX, PY) && EIDirectUseLever(EIPickLever(*this, PX, PY));  // PAR-2baef0c, as the host's probe
	};
	auto Exit = [this](bool bOpenOnly)
	{
		FVector Ground;
		const auto* Day = UEIDaylightSubsystem::Get(this);
		if (!Day || !HUDGround(Ground)) return false;
		const int32 Index = ei::controls::exitAt(Day->Zone, float(Ground.X / 100.), float(-Ground.Y / 100.));
		return Index >= 0 && (!bOpenOnly || GuestState.OpenExits.Contains(Index) || GuestState.LeadExits.Contains(Index));
	};
	P.anyExit = [Exit] { return Exit(false); };
	P.openExit = [Exit] { return Exit(true); };
	return true;
}

bool AEICoopSessionPlayerController::SeatTutorialCovered() const
{
	// FieldTutorialUsable's guest primitive: no baseline or inventory yet, no hero, the map or a field-blocking
	// screen (direct views keep it: TutorialGuide's direct prompts).
	return !HasGameplayBaseline() || !GuestInventoryReady() || !GuestState.bHero || GuestState.bMapOpen || HUDFieldBlocked();
}
void AEICoopSessionPlayerController::SeatOwnUnitStates(TArray<TPair<uint64, bool>>& Out) const
{
	// The guest's own units, the fallen too (HUDParty lists only the living); the host's party is the host's.
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	const auto Me = Self->HUDContext().player;
	for (const int64 Id : Self->HUDSubjects())
		if (const auto* View = Self->HUDView(Id); View && View->identity.owner == Me) Out.Add({uint64(Id), View->alive});
}
void AEICoopSessionPlayerController::SeatPadFeedback(TArray<TPair<uint64, bool>>& Party, uint64& Leader, float& Health, float& MaxHealth, int32& Level) const
{
	// pad_field.gd _rumble_poll / _light_poll on a guest: its own units, its direct-control or first living selected
	// unit and that unit's health.
	SeatOwnUnitStates(Party);
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	const ei::unitview::Record* View = GuestDirect.Entity ? Self->HUDView(int64(GuestDirect.Entity)) : nullptr;
	if (!View || !View->alive) View = Self->GuestPadLeader();
	if (!View) return;
	Leader = View->identity.entity;
	Health = View->health;
	MaxHealth = View->maxHealth;
	Level = View->level;  // the host's Game.unit_level for it (PAR-740417a)
}
void AEICoopSessionPlayerController::GuestOpenMenu()
{
	// GameHUD._open_menu in a network game: the one FieldOpenEscMenu (CL-379), the shared world running.
	FieldOpenEscMenu();
}
bool AEICoopSessionPlayerController::SeatEscSlots(FEIEscSeatSlots& Out)
{
	// The guest's menu lives on this controller; never managing the game, it has no Save / Load screen.
	Out.Menu = &GuestEsc;
	Out.Box = &GuestBox;
	Out.Footer = &GuestEscFooter;
	Out.Options = &GuestOptionsPanel;
	Out.SaveLoad = nullptr;
	Out.Frame = &GuestFrame;
	Out.Saveload = &GuestSaveloadTexture;
	Out.Scrollbar = &GuestScrollTexture;
	return true;
}
bool AEICoopSessionPlayerController::SeatLeaveBoxMayShow() const
{
	// FieldAskLeave on a guest: not over its Esc menu or its end-of-game notice.
	return !GuestMenuUp() && !(GuestNotice.IsValid() && GuestNotice->IsUp());
}
SEIMessageBox* AEICoopSessionPlayerController::SeatLeaveBox()
{
	FieldEnsureEscMenu();  // the leave box is the menu's box (CL-379)
	return GuestBox.Get();
}
void AEICoopSessionPlayerController::SeatLeaveAnswered(int32 Exit, bool bYes, bool bAsked)
{
	// The host holds the exit until a guest answers; a box that could not show answers "no" (transport).
	SendGuestNumber(ei::coopguest::Order::LeaveExit, Exit, !bYes);
}
bool AEICoopSessionPlayerController::GuestLeaveBoxUp() const
{
	return GuestBox.IsValid() && GuestBox->IsUp();
}
void AEICoopSessionPlayerController::GuestLeaveAnswer(bool bYes)
{
	if (GuestLeaveBoxUp()) GuestBox->Answer(bYes);
}
void AEICoopSessionPlayerController::GuestCloseMenu()
{
	// GameHUD._close_menu: the one FieldCloseEscMenu (CL-379); the objectives screen is not the menu's (as the host's).
	FieldCloseEscMenu();
}
void AEICoopSessionPlayerController::SeatEscCovered(bool bCovered)
{
	if (GuestEsc.IsValid()) GuestEsc->SetCovered(bCovered);
}
SEIMessageBox* AEICoopSessionPlayerController::SeatEscBox()
{
	return GuestEsc.IsValid() ? GuestBox.Get() : nullptr;
}
void AEICoopSessionPlayerController::SeatQuitConfirmed()
{
	// main.back_to_menu: this player leaves the session; the host's game goes on.
	GuestCloseMenu();
	if (auto* Frontend = UEICoopFrontend::Get(this)) Frontend->LeaveToMenu();
}
void AEICoopSessionPlayerController::SeatEscPressed(const FString& Action)
{
	// GameHUD._on_esc_board without can_manage_game: the one flow (ONE-esc).
	FieldEscAction(Action);
}
void AEICoopSessionPlayerController::GuestRemoveMenus()
{
	// The textures die with this controller; the viewport outlives both.
	auto* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	const auto Remove = [Viewport](const TSharedPtr<SWidget>& Widget)
	{
		if (Viewport && Widget.IsValid()) Viewport->RemoveViewportWidgetContent(Widget.ToSharedRef());
	};
	if (GuestMenuUp()) GuestCloseMenu();
	Remove(GuestEsc);
	Remove(GuestEscFooter);
	Remove(GuestBox);
	Remove(GuestOptionsPanel);
	Remove(GuestObjectiveScreen);
	Remove(GuestTouch);
	GuestTouch.Reset();
	GuestEsc.Reset();
	GuestEscFooter.Reset();
	GuestBox.Reset();
	GuestOptionsPanel.Reset();
	GuestObjectiveScreen.Reset();
	FieldRemoveAimWheel();
}
void AEICoopSessionPlayerController::GuestOpenQuests()
{
	if (!EICoopGuest::IsGuest(this) || GuestMenuUp() || (GuestMap && GuestMap->IsOpen())) return;
	const auto* Day = UEIDaylightSubsystem::Get(this);
	if (Day) SEIZoneObjectives::OpenForSeat(this, UTF8_TO_TCHAR(Day->Zone.id.c_str()), GuestState.bVillage,
		GuestObjectiveScreen, GuestObjectiveFrame, bGuestObjectivesPending);
}

void AEICoopSessionPlayerController::GuestTravelObjectives(const FString& Zone)
{
	// TravelMap.open_objectives(id) with leader false: the host's travel page (CL-366), without the check.
	if (EICoopGuest::IsGuest(this))
		SEIZoneObjectives::OpenTravelForSeat(this, GuestMap, Zone, nullptr, GuestObjectiveScreen, GuestObjectiveFrame, bGuestObjectivesPending);
}
