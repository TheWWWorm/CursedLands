#include "EIEquipmentView.h"
#include "EIGamepadRing.h"
#include "EICoopHudState.h"
#include "EIUnitView.h"
// PadField's soft target, target ring and wheel pages for a co-op guest (pad_field.gd: _candidates, _update_target,
// cycle_target, act, open_ring, _ring_entries, _ring_pick, _page_entries, _system_entries, _camera_entries,
// _gait_entries, hints, marker), as the host's (EIGamepadTarget.cpp, EIGamepadController.cpp) on the guest's own
// units, read from the host's records and ordered through its session. UEIGamepadSubsystem draws the wheel.
#include "EICoopSessionPlayerController.h"
#include "EILoadingScreen.h"
#include "EIControlGuide.h"
#include "EIAudioSubsystem.h"
#include "EICameraPawn.h"
#include "EICamp.h"
#include "EICoopFrontend.h"
#include "EINetworkPanel.h"
#include "EICoopGuest.h"
#include "EIFormats_cursor.h"
#include "EIFormats_gamepad.h"
#include "EIFormats_spells.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIGamepadSubsystem.h"
#include "EIFormats_netmenu.h"
#include "EIHUD.h"
#include "EILever.h"
#include "EIOptions.h"
#include "EIText.h"
#include "EIUnit.h"
#include "EngineUtils.h"

FVector AEICoopSessionPlayerController::GuestPadStickGround(double X, double Y) const
{
	return EIGamepadRing::GroundDirection(HUDCameraPawn(), {X, Y});
}

const ei::unitview::Record* AEICoopSessionPlayerController::GuestPadLeader()
{
	// The seats' one leader (FieldDirectLeader, CL-431; the host's DirectLeader resolves the same key to its unit): the
	// first living own selected unit the authority shows this player, as its record. Never a body.
	const uint64 Leader = FieldDirectLeader();
	return Leader ? HUDView(int64(Leader)) : nullptr;
}

FVector AEICoopSessionPlayerController::GuestPadAhead(const FVector& GroundDir)
{
	// The seats' shared PadField._ahead (EIFieldSeat.cpp).
	const auto* Leader = GuestPadLeader();
	const auto* Cam = HUDCameraPawn();
	return Leader ? PadAheadFrom(FVector(Leader->feet[0], Leader->feet[1], Leader->feet[2]), GroundDir, Cam ? Cam->ViewYaw() : 0.0f)
		: FVector::ZeroVector;
}

void AEICoopSessionPlayerController::UpdateGuestPadTarget(const FVector& GroundDir, bool bCyclingOnly, TArray<FGuestPadTarget>* OutList)
{
	// The seats' shared candidates and pick (FieldPadCandidates, FieldPadPick: CL-429); the guest keeps entities.
	TArray<FEIPadCandidate> Found;
	if (!FieldPadCandidates(GroundDir, Found))
	{
		GuestPadTarget = FGuestPadTarget();
		if (!bCyclingOnly) FieldPadTargetChosen(false);  // no leader: the target goes, and the examination with it
		return;
	}
	TArray<FGuestPadTarget> List;
	for (const FEIPadCandidate& F : Found)
	{
		FGuestPadTarget T;
		T.Unit = int64(F.Unit);
		T.Lever = F.Lever;
		List.Add(T);
	}
	if (OutList) *OutList = List;
	if (bCyclingOnly) return;
	int32 Current = -1;
	for (int32 I = 0; I < List.Num(); ++I)
		if (List[I] == GuestPadTarget) Current = I;
	const int32 Pick = FieldPadPick(Found, Current, FPlatformTime::Seconds() < GuestPadManualUntil);
	GuestPadTarget = Pick >= 0 ? List[Pick] : FGuestPadTarget();
	FieldPadTargetChosen(Current >= 0 && Pick == Current);  // the seats' examination rule (CL-332)
}

bool AEICoopSessionPlayerController::SeatUnit(uint64 Unit, FEISeatUnit& Out) const
{
	// CL-995: the record as the base reads it, with the authority's answers for this player in its view: whom it may
	// talk to (the host's UnitFacts for this player) and a fall it may help up (Game.revive_target, CL-330).
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	if (!AEICoopPlayerController::SeatUnit(Unit, Out)) return false;
	Out.bTalks = GuestState.Talkable.Contains(int64(Unit));
	Out.bRevive = Self->GuestCanRevive(*Self->HUDView(int64(Unit)));
	return true;
}

bool AEICoopSessionPlayerController::SeatHostileTo(uint64 Against, uint64 Unit) const
{
	// world.is_enemy(member, u): the authority's FieldEnemyOf for that unit of this player's (CL-423).
	return GuestState.PartyHostileTo(int64(Against), int64(Unit));
}


bool AEICoopSessionPlayerController::SeatPadPendingTargetOk(const FEISeatPadUnit& Unit) const
{
	// Game.pending_target(o): the picked belt item's aim (HUDBeltAimValid) or the picked spell's request on that unit.
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	const int64 Id = int64(Unit.Unit);
	return GuestBelt.IsEmpty() ? Self->HUDCastRequest(Id, nullptr).has_value() : Self->HUDBeltAimValid(Id, nullptr).Get(false);
}

FVector AEICoopSessionPlayerController::FGuestPadTarget::At(AEICoopSessionPlayerController& PC) const
{
	if (const auto* V = Unit ? PC.HUDView(Unit) : nullptr) return FVector(V->feet[0], V->feet[1], V->feet[2]);
	if (const AEILever* L = Lever.Get()) return L->GetActorLocation();
	return FVector::ZeroVector;
}

void AEICoopSessionPlayerController::CycleGuestPadTarget(int32 Step)
{
	FieldCyclePadTarget(Step);
}

int32 AEICoopSessionPlayerController::SeatPadTargets(TArray<FVector>& At, int32& Current)
{
	GuestPadCycleTargets.Reset();
	UpdateGuestPadTarget(FVector::ZeroVector, true, &GuestPadCycleTargets);
	for (int32 I = 0; I < GuestPadCycleTargets.Num(); ++I)
	{
		At.Add(GuestPadCycleTargets[I].At(*this));
		if (GuestPadCycleTargets[I] == GuestPadTarget) Current = I;
	}
	return GuestPadCycleTargets.Num();
}

void AEICoopSessionPlayerController::SeatChoosePadTarget(int32 Index, double HeldUntil)
{
	if (!GuestPadCycleTargets.IsValidIndex(Index)) return;
	GuestPadTarget = GuestPadCycleTargets[Index];
	GuestPadManualUntil = HeldUntil;
}

void AEICoopSessionPlayerController::SeatOwnLivingUnits(TArray<uint64>& Out) const
{
	for (const int64 Id : const_cast<AEICoopSessionPlayerController*>(this)->GuestOwnUnits()) Out.Add(uint64(Id));
}
void AEICoopSessionPlayerController::SeatSelectOnlySaid(uint64 Unit) { SelectHUDSaid(int64(Unit)); }
bool AEICoopSessionPlayerController::SeatUnitFeet(uint64 Unit, FVector& Out) const
{
	const auto* View = const_cast<AEICoopSessionPlayerController*>(this)->HUDView(int64(Unit));
	if (View) Out = FVector(View->feet[0], View->feet[1], View->feet[2]);
	return View != nullptr;
}
FEIQuickFacts AEICoopSessionPlayerController::SeatQuickFacts() const
{
	return {GuestState.Permissions, GuestState.bLmp, GuestState.bSplit};  // UEICoopSessionSubsystem::QuickFacts, published
}
bool AEICoopSessionPlayerController::SeatPadAimSource(AActor*& Caster, FString& Spell, TOptional<FVector>& Target) const
{
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	const auto& Selection = Self->HUDSelection();
	if (GuestPadDirect() || (Selection.pendingSpell().empty() && GuestBelt.IsEmpty())) return false;
	Caster = Self->HUDSubject(GuestAimCaster());
	Spell = GuestBelt.IsEmpty() ? FString(UTF8_TO_TCHAR(Selection.pendingSpell().c_str())) : GuestBelt;
	if (!GuestPadTarget.IsEmpty()) Target = GuestPadTarget.At(*Self);
	return true;
}

bool AEICoopSessionPlayerController::GuestPadClickOn(int64 Target, bool bAdd)
{
	// Game.order_on with no pointer, every seat's (FieldOrderOn, CL-338): the host's pad gives its OrderOn.
	return Target > 0 && FieldOrderOn(uint64(Target), nullptr, bAdd, false, false);
}

// The guest's parts of the seats' shared PadAct (EIFieldSeat.cpp).
bool AEICoopSessionPlayerController::SeatPadCastPick(const FVector* Point)
{
	// The guest's transport: a spell is the host's cast request, a belt item its belt order (or the aimed click on a
	// unit); each ends the guest's pick when sent.
	const int64 U = GuestPadTarget.Unit;
	if (!HUDSelection().pendingSpell().empty()) return HUDCastAt(Point ? 0 : U, Point);
	if (Point)
	{
		if (!GuestAimBelt(0, Point)) return false;
		CancelHUDTarget();
		return true;
	}
	return U && HUDAimedClick(U, false);
}

void AEICoopSessionPlayerController::SeatPadFollowTarget()
{
	GuestFollowOn(GuestPadTarget.Unit);
}

void AEICoopSessionPlayerController::SeatPadScienceTarget()
{
	// The seats' one flow (FieldScienceOn, CL-343: this had stolen from any unit, its own hero too).
	const int64 U = GuestPadTarget.Unit;
	FieldScienceOn(uint64(FMath::Max<int64>(U, 0)), U ? HUDSubject(U) : nullptr, false, GuestPadTarget.Lever.Get(), false);
}

void AEICoopSessionPlayerController::SeatPadClickTarget()
{
	const int64 U = GuestPadTarget.Unit;
	AEILever* L = GuestPadTarget.Lever.Get();
	if (U) GuestPadClickOn(U, false);
	else if (L && GuestFieldInteractionAllowed())
		GuestUseLever(*L, false, false);
	++GuestPadActs;
}

void AEICoopSessionPlayerController::GuestPadForced(bool bAlt, const FVector& GroundDir)
{
	FieldPadForced(bAlt, GroundDir);  // the seats' one _forced (CL-444), also the host's
}

void AEICoopSessionPlayerController::SeatPadForcedOn(bool bAlt, uint64 Unit, AActor* Body, const FVector* Ground, int32 Aim)
{
	// The guest's part of the seats' _forced (CL-444): game.forced_on through its order (GuestForced) on the record the
	// authority shows for the target, or on the ground.
	const auto* View = Unit ? HUDView(int64(Unit)) : nullptr;
	GuestForced(bAlt ? ei::controls::Forced::Alt : ei::controls::Forced::Ctrl, View, View ? nullptr : Ground, false, Aim);
}

void AEICoopSessionPlayerController::GuestPadOpenRing(const FVector& GroundDir)
{
	FieldPadOpenRing(GroundDir);  // the seats' one open_ring (CL-445), also the host's
}

bool AEICoopSessionPlayerController::SeatPadTargetAt(float X, float Y)
{
	// The guest's part of the seats' open_ring (CL-445): game.pick_unit(p, leader()) (pad_field.gd:1175), the unit the
	// authority shows there with the pad's leader skipped, as the host's UnitAtScreen (CL-459: this had skipped the
	// driven body and refused the leader, so a leader in front hid the unit behind it).
	const int64 Under = HUDUnitAt(X, Y, int64(FieldDirectLeader()));
	if (!Under) return false;
	GuestPadTarget = FGuestPadTarget();
	GuestPadTarget.Unit = Under;
	return true;
}

FString AEICoopSessionPlayerController::GuestPadVerb(int32* Cursor)
{
	return FieldPadVerb(Cursor);  // the shared verb (EIFieldSeat.cpp), also the host's
}

bool AEICoopSessionPlayerController::SeatFieldPaused() const
{
	return const_cast<AEICoopSessionPlayerController*>(this)->GuestRecord().Clock == 0;  // the host's clock
}

uint64 AEICoopSessionPlayerController::SeatPadTargetKey(const AEILever*& Lever) const
{
	Lever = GuestPadTarget.Lever.Get();
	return uint64(GuestPadTarget.Unit);
}


uint64 AEICoopSessionPlayerController::SeatExaminedUnit() const
{
	return uint64(HUDSelection().inspected());
}

void AEICoopSessionPlayerController::SeatExamineUnit(uint64 Unit, AActor* Body)
{
	InspectHUD(int64(Unit));
}

void AEICoopSessionPlayerController::GuestPadEntries(const FString& Kind, int32 Page, TArray<FString>& Labels, TArray<FString>& Commands,
	TArray<int32>& Indices, TArray<AEIPlayerController::FPadEntryInfo>* Info)
{
	if (Kind == TEXT("context"))
	{
		GuestRingEntries(Labels, Commands, Indices, Info);
		return;
	}
	// The seats' one page facts (FieldPadPageState, CL-457), also the host's; the guest keeps its preselect.
	EIGamepadRing::FPageState State;
	FieldPadPageState(Kind, Page, State);
	GuestPadPreselect = EIGamepadRing::BuildPage(*this, Kind, Page, State, Labels, Commands, Indices, Info);
}

bool AEICoopSessionPlayerController::SeatPadLeaderSpells(uint64 Leader, std::vector<ei::unitview::KnownSpell>& Out) const
{
	// The guest's part of the seats' spells page (CL-457): the authority's record of its leader's known spells.
	const auto* View = const_cast<AEICoopSessionPlayerController*>(this)->HUDView(int64(Leader));
	if (!View) return false;
	Out.assign(View->spells.begin(), View->spells.begin() + FMath::Min(size_t(8), View->spells.size()));
	return true;
}

bool AEICoopSessionPlayerController::SeatPadEquipment(uint64 Leader, bool bWeapons, TSharedPtr<const FEIEquipmentView>& Out, FString& Belt) const
{
	// The guest's part of the seats' belt and weapons pages (CL-457): its leader's equipment from the authority's
	// records (its weapon cells come with them) and the belt item it has picked for that unit.
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	const TSharedRef<FEIEquipmentView> View = MakeShared<FEIEquipmentView>(EIEquipmentView::ReadGuest(*Self, int64(Leader)));
	if (View->Entity == CoopHUD->BeltCaster && View->Epoch == CoopHUD->BeltEpoch) Belt = GuestBelt;
	Out = View;
	return true;
}

void AEICoopSessionPlayerController::SeatLabelEyes(TArray<FEISeatLabelEye>& Out) const
{
	// The guest's part of the seats' world labels (CL-458): game.my_units, its living own units the authority shows,
	// with the label sight the authority gives each (UnitFog.range_of; none without the fog).
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	for (const int64 Id : Self->GuestOwnUnits())
		if (const auto* V = Self->HUDView(Id))
			Out.Add({FVector(V->feet[0], V->feet[1], V->feet[2]), GuestState.LabelSightCm.FindRef(Id)});
}

void AEICoopSessionPlayerController::GuestRingEntries(TArray<FString>& Labels, TArray<FString>& Commands, TArray<int32>& Indices, TArray<AEIPlayerController::FPadEntryInfo>* Info)
{
	// The seats' one click facts, title and hero check (FieldRingClick, CL-446), also the host's; the guest keeps its
	// last aim.
	ei::controls::Click Target;
	bool bHeroLeads = false;
	FieldRingClick(Target, GuestPadRingTitle, bHeroLeads);
	GuestPadPreselect = EIGamepadRing::Build(Target, bHeroLeads, GuestPadLastAim, GuestPadRingTitle, Labels, Commands, Indices, Info);
}

uint64 AEICoopSessionPlayerController::SeatRingTargetKey() const
{
	return uint64(GuestRingTarget.Unit);
}


// The guest's parts of the seats' shared RingPick (EIFieldSeat.cpp).
void AEICoopSessionPlayerController::SeatRingAim(int32 Part)
{
	GuestPadLastAim = Part;
	const int64 Id = GuestRingTarget.Unit;
	if (const auto* U = Id ? HUDView(Id) : nullptr; U && U->alive) GuestForced(ei::controls::Forced::Ctrl, U, nullptr, false, Part);
}

void AEICoopSessionPlayerController::SeatRingClick(bool bAdd)
{
	if (const int64 Id = GuestRingTarget.Unit) GuestPadClickOn(Id, bAdd);
}

void AEICoopSessionPlayerController::SeatRingForced()
{
	const int64 Id = GuestRingTarget.Unit;
	if (const auto* U = Id ? HUDView(Id) : nullptr) GuestForced(ei::controls::Forced::Ctrl, U, nullptr, false, -1);
}

bool AEICoopSessionPlayerController::SeatRingLeaderIsHero() const
{
	// leader().has_meta("hero") (pad_field.gd:1023, 1129, 1338) for the seats' one leader (FieldDirectLeader, CL-431):
	// a party member with its roster record, a companion too (session.gd:5097-5108); the authority's IsPartyHero, the
	// host's own check, comes as the record's PartyHero trait. CL-457: this asked for the player's own hero, so with a
	// companion leading the ring's steal was greyed where the host offers it and the actions page's own copy did not.
	const uint64 Leader = FieldDirectLeader();
	const auto* View = Leader ? const_cast<AEICoopSessionPlayerController*>(this)->HUDView(int64(Leader)) : nullptr;
	return View && (View->targetTraits & ei::unitview::trait(ei::unitview::TargetTrait::PartyHero)) != 0;
}

void AEICoopSessionPlayerController::SeatRingSteal()
{
	if (const int64 Id = GuestRingTarget.Unit; Id && GuestFieldInteractionAllowed())
		EICoopGuest::Send(this, ei::coopguest::Order::Steal, FString(), FString(), FString(), TArray<FString>(), TArray<FString>(), false, Id);
}

void AEICoopSessionPlayerController::SeatRingFollow()
{
	if (const int64 Id = GuestRingTarget.Unit) GuestFollowOn(Id);
}

void AEICoopSessionPlayerController::SeatRingToPadTarget()
{
	GuestPadTarget = GuestRingTarget;
}

void AEICoopSessionPlayerController::SeatRingLever()
{
	if (const AEILever* L = GuestRingTarget.Lever.Get(); L && GuestFieldInteractionAllowed()) GuestUseLever(*L, false, false);
}

void AEICoopSessionPlayerController::SeatRingGround(int32 Kind)
{
	if (Kind <= 1) SubmitGroundOrder(GuestRingGround, Kind == 1);
	else GuestForced(Kind == 2 ? ei::controls::Forced::Alt : ei::controls::Forced::Ctrl, nullptr, &GuestRingGround, false, -1);
}

void AEICoopSessionPlayerController::GuestPadAction(const FString& Action, int32 Index, bool bMod)
{
	// The shared pad actions (EIFieldSeat.cpp), the same code the host's pad runs.
	FieldPadAction(Action, Index, bMod);
}

// The guest's pad primitives (FieldPadAction).
void AEICoopSessionPlayerController::SeatPadPointerClick()
{
	HUDLeftClick();
	HUDLeftRelease();
}
