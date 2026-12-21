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
#include "EISeatScreens.h"
#include "EIDeathNotice.h"
#include "EIFormats_controls.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "EIHUD.h"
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

void AEICoopSessionPlayerController::SendGuestNumber(ei::coopguest::Order Kind, int32 Number, bool bFlag, const TArray<uint64>& Units)
{
	FEICoopGuestOrder Order;
	Order.Kind = uint8(Kind);
	Order.Number = Number;
	Order.bFlag = bFlag;
	Order.SetActors(Units);
	SendGuestOrder(Order);
}
// The guest's belt primitives (FieldBeltUse, EIFieldSeat.cpp); the holder and its cell are FieldBeltItem's (CL-357).
bool AEICoopSessionPlayerController::SeatBeltUseNow(uint64 Holder, const FString& Item, int32 Slot, bool bInPlace)
{
	FEICoopGuestOrder Order;
	Order.Kind = uint8(ei::coopguest::Order::Belt);
	Order.Character = int64(Holder);
	Order.A = Item;
	Order.Slot = Slot;
	Order.Number = int32(bInPlace);
	return SendGuestOrder(Order);
}

FEISeatBeltChoice AEICoopSessionPlayerController::SeatBeltIdentity() const
{
	if (GuestBelt.IsEmpty() || CoopHUD->BeltEpoch != HUDContext().epoch)
		return {};
	return {uint64(CoopHUD->BeltCaster), GuestBelt, GuestBeltSlot};
}

void AEICoopSessionPlayerController::SeatArmBelt(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot)
{
	CoopHUD->BeltCaster = int64(Holder);
	CoopHUD->BeltEpoch = HUDContext().epoch;
	GuestBelt = Item;
	GuestBeltSlot = Slot;
}
bool AEICoopSessionPlayerController::GuestAimBelt(int64 Target, const FVector* Ground, bool bPreviewOnly)
{
	if (!Target && !Ground) return false;
	// Game.pending_target and cast_on on what this process knows; the host checks again. CL-377: the host's own
	// decision (EIBeltCast::Aim, which OrderBelt runs) on the facts the host published for the holder (FromView: the
	// script hold and Feeblemind of its row, the record's belt), so a holder the host refuses is refused here too.
	FEIEquipmentView Equipment;
	if (!FieldBeltTarget(bPreviewOnly, &Equipment)) return false;
	const auto* Holder = HUDView(int64(Equipment.Entity));
	if (!Holder) return false;
	const auto* View = Target ? HUDView(Target) : nullptr;
	const bool bLiving = View && View->alive;
	// Transport: the order carries "no place" as (0, 0) (GuestAimedBelt reads it so), so this click is that too.
	const bool bGround = Ground && !FVector2D(Ground->X, Ground->Y).IsNearlyZero();
	const bool bInPlace = FieldCastInPlace();
	const auto Aim = EIBeltCast::Aim(this, EIBeltCast::FromView(*Holder, Equipment.Quick), GuestBelt, bLiving,
		bLiving ? FVector(View->feet[0], View->feet[1], View->feet[2]) : FVector::ZeroVector,
		Target != 0 && uint64(Target) == Equipment.Entity, bGround ? Ground : nullptr, bInPlace, GuestBeltSlot);
	if (bPreviewOnly) return Aim.bOk;
	if (!Aim.bOk)
	{
		++BeltRefusals;
		return false;
	}
	FEICoopGuestOrder Order;
	Order.Kind = uint8(ei::coopguest::Order::Belt);
	Order.Character = Equipment.Entity;
	Order.A = Aim.Item;
	Order.Slot = Aim.Slot;
	Order.bFlag = true;
	Order.Number = int32(bInPlace);
	Order.Entity = bLiving ? Target : 0;
	Order.Point = bGround ? *Ground : FVector::ZeroVector;
	if (!SendGuestOrder(Order)) return false;
	++GuestBeltAims;
	return true;
}
FString AEICoopSessionPlayerController::SeatPendingSpell() const
{
	if (GuestBelt.IsEmpty()) return Super::SeatPendingSpell();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db) return {};
	return UTF8_TO_TCHAR(ei::shops::beltSpell(*Data->Game().db, TCHAR_TO_UTF8(*GuestBelt)).c_str());
}
bool AEICoopSessionPlayerController::SeatAimPending(uint64 Target, const FVector* Ground, bool bPreviewOnly)
{
	if (GuestBelt.IsEmpty()) return Super::SeatAimPending(Target, Ground, bPreviewOnly);
	return GuestAimBelt(int64(Target), Ground, bPreviewOnly);
}
void AEICoopSessionPlayerController::SeatApplyGait(const TArray<uint64>& Units, int32 Gait)
{
	SendGuestNumber(ei::coopguest::Order::Gait, Gait, false, Units);
}
void AEICoopSessionPlayerController::SeatApplyAggression(const TArray<uint64>& Units, bool bOn)
{
	SendGuestNumber(ei::coopguest::Order::Aggression, 0, bOn, Units);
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

bool AEICoopSessionPlayerController::SeatCursorReady() const
{
	// Wait for this player's published interaction facts, even after a same-map rejoin.
	return EICoopGuest::IsGuest(this) && GuestParty();
}

bool AEICoopSessionPlayerController::GuestInventoryReady() const
{
	// An entity-free lobby preview can display its document without a field.
	return bGuestInventoryReady && (!HasGameplayPresentation() || GuestParty());
}

bool AEICoopSessionPlayerController::SeatWorldLoaded() const
{
	return HasGameplayBaseline() && GuestInventoryReady() && !WaitingForParty();
}
bool AEICoopSessionPlayerController::SeatScreens(FEISeatScreens& Out)
{
	// The guest's menu lives on this controller; never managing the game, it has no Save / Load screen.
	Out = {};
	Out.Map = &GuestMap;
	Out.bReportedMap = GuestState.bMapOpen;
	Out.Objectives = &GuestObjectiveScreen;
	Out.ObjectiveFrame = &GuestObjectiveFrame;
	Out.Pending = &bGuestObjectivesPending;
	Out.Notice = GuestNotice;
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
void AEICoopSessionPlayerController::SeatLeaveAnswered(int32 Exit, bool bYes, bool bAsked)
{
	// The host holds the exit until a guest answers; a box that could not show answers "no" (transport).
	SendGuestNumber(ei::coopguest::Order::LeaveExit, Exit, !bYes);
}
void AEICoopSessionPlayerController::GuestRemoveMenus()
{
	// The textures die with this controller; the viewport outlives both.
	auto* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	const auto Remove = [Viewport](const TSharedPtr<SWidget>& Widget)
	{
		if (Viewport && Widget.IsValid()) Viewport->RemoveViewportWidgetContent(Widget.ToSharedRef());
	};
	FieldCloseEscMenu();
	Remove(GuestEsc);
	Remove(GuestEscFooter);
	Remove(GuestBox);
	Remove(GuestNotice);
	Remove(GuestOptionsPanel);
	Remove(GuestObjectiveScreen);
	GuestEsc.Reset();
	GuestEscFooter.Reset();
	GuestBox.Reset();
	GuestNotice.Reset();
	GuestOptionsPanel.Reset();
	GuestObjectiveScreen.Reset();
}
