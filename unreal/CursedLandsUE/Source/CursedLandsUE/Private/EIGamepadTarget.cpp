// PadField's soft target and what the pad does with it (game/pad_field.gd: _candidates, _update_target,
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "EIMapActor.h"
#include "EISideQuests.h"
#include "EILmp.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_fog.h"
#include "EIUnitFog.h"
// cycle_target, act, _forced, examine, cycle_party, open_ring, _ring_entries, _ring_pick, hints, marker). The port
// had none of it: A clicked the nearest unit whatever the stick, X opened a fixed list, the D-pad did nothing in the
// field and nothing marked what A would act on.
#include "EIPlayerController.h"
#include "EIGamepadRing.h"
#include "EIControlGuide.h"
#include "EICoopSessionPlayerController.h"
#include "EIUnitView.h"
#include "EICoopCommandFacade.h"
#include "EIAudioSubsystem.h"
#include "Engine/Texture2D.h"
#include "Engine/Engine.h"
#include "Engine/Canvas.h"
#include "EIUIFont.h"
#include "EIFormats_cursor.h"
#include "EIBriefings.h"
#include "EICameraPawn.h"
#include "EIFormats_gamepad.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIGamepadSubsystem.h"
#include "EIGridNav.h"
#include "EIHUD.h"
#include "EILever.h"
#include "EIOptions.h"
#include "EICoopFrontend.h"
#include "EICoopSessionSubsystem.h"
#include "EIFormats_netmenu.h"
#include "EIText.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "EngineUtils.h"

const TCHAR* EILeverKindOf(const FString& Template);  // EIPlayerControls.cpp (WorldLabels.lever_kind)

namespace
{
bool PadTargetShown(const AEIUnit* U)
{
	return U && !U->IsHidden() && !U->bScriptHidden && !U->bFogged;
}

FString PadUnitName(const AEIUnit* U)
{
	return U ? EIGamepadRing::TargetName(U->DisplayName, U->IsAlive()) : FString();
}
}

FString EIGamepadRing::TargetName(const FString& Name, bool bAlive)
{
	return !bAlive && Name == EIText::T(TEXT("Creature")) ? EIText::T(TEXT("Remains")) : Name;
}

FVector EIGamepadRing::GroundDirection(const AEICameraPawn* Camera, const ei::pad::Vec& Stick)
{
	if (!Camera || Stick.length() < 0.01) return FVector::ZeroVector;
	const FRotationMatrix Facing(FRotator(0, Camera->ViewYaw(), 0));
	return (Facing.GetUnitAxis(EAxis::X) * -Stick.y + Facing.GetUnitAxis(EAxis::Y) * Stick.x).GetSafeNormal();
}

FVector AEIPlayerController::PadStickGround(const ei::pad::Vec& Stick) const
{
	return EIGamepadRing::GroundDirection(CameraPawn(), Stick);
}

void AEIPlayerController::SeatCastPendingOn(uint64 Unit)
{
	// The picked spell or belt item at that unit, as a click on its face (CastOn; CL-354).
	CastOn(Cast<AEIUnit>(SeatDirectBody(Unit)), nullptr);
}

bool AEIPlayerController::PadPendingFriendly() const
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (PendingSpell.IsEmpty() || !Data || !Data->IsOpen()) return false;
	return !ei::spells::offensive(*Data->Game().db, TCHAR_TO_UTF8(*PendingSpell));
}

EIPadContext AEICampaignViewController::FieldPadContextChoice(bool bMod) const
{
	// pad_field.gd ["context", "down"]: friendly_spell() (pad_field.gd:329-335, the belt's spell decoded), cast_self;
	// elif mod, _forced("alt"); else open_ring(). CL-354: the host had asked its PendingSpell (the belt's spell too),
	// a guest its picked spell alone, so a guest's picked friendly potion opened the ring.
	return SeatPendingFriendly() ? EIPadContext::CastSelf : bMod ? EIPadContext::Forced : EIPadContext::Ring;
}

EIScienceClick AEICampaignViewController::FieldScienceChoice(uint64 Unit, const AActor* Body) const
{
	// cast_on SCIENCE: no selection, nothing; u alive and not the player's (the authority refuses any player's unit,
	// StealOrder), the steal; else the lever (game.gd:1391-1404).
	if (!SeatHasSelection()) return EIScienceClick::None;
	return Unit && SeatScienceVictim(Unit, Body) ? EIScienceClick::Steal : EIScienceClick::Lever;
}

void AEICampaignViewController::FieldScienceOn(uint64 Unit, AActor* Body, bool bDouble, AEILever* Lever, bool bPointer)
{
	// One flow for a click and the pad's target on every seat (CL-343: the host's ScienceOn, a guest's HUDScienceClick
	// and its pad target's own steal of any unit): pick_lever(p) at the seat's pointer, or the pad's lever.
	switch (FieldScienceChoice(Unit, Body))
	{
	case EIScienceClick::Steal: SeatStealOn(Unit, Body, bDouble); break;
	case EIScienceClick::Lever:
	{
		float X = 0.0f, Y = 0.0f;
		if (bPointer) Lever = FieldPointerAt(X, Y) ? EIPickLever(*this, X, Y) : nullptr;
		if (Lever) SeatScienceLever(*Lever, bDouble);
		break;
	}
	default: break;
	}
}

bool AEICampaignViewController::FieldPlayerNamesShown() const
{
	return SeatNetworkGame() && EIOptions::Get("coop_player_names") != 0 && !SeatVillage();
}

FLinearColor AEICampaignViewController::FieldPlayerColour(const UObject* Context, int64 Owner)
{
	// The player's seat in the session's list; a player not listed takes the seat of its index.
	int32 Seat = int32(FMath::Clamp<int64>(Owner, 0, 7));
	if (const auto* Frontend = UEICoopFrontend::Get(Context))
		for (const FEICoopPlayerLine& Line : Frontend->Players())
			if (Line.Owner == Owner) Seat = Line.Seat;
	const auto C = ei::netmenu::colour(Seat);
	return FLinearColor(C[0], C[1], C[2]);
}

void AEICampaignViewController::FieldPadCastSelf()
{
	// cast_self: the picked choice at leader() (the host's had cast at its DirectLeader, a guest's at its pad leader).
	if (const uint64 Leader = FieldDirectLeader()) SeatCastPendingOn(Leader);
}

bool AEICampaignViewController::FieldPadCandidates(const FVector& GroundDir, TArray<FEIPadCandidate>& Out) const
{
	// pad_field.gd _candidates (pad_field.gd:347-428) on every seat (CL-429): the host's UpdatePadTarget and a guest's
	// UpdateGuestPadTarget had each assembled the context, the facts and the scores. A seat lists what it shows.
	Out.Reset();
	const uint64 Leader = FieldDirectLeader();
	FVector From = FVector::ZeroVector;
	TArray<FEISeatPadUnit> Units;
	UWorld* World = GetWorld();
	if (!Leader || !World || !SeatPadUnits(Leader, From, Units)) return false;
	From.Z = 0.0;
	ei::pad::TargetContext C;
	C.village = SeatVillage();
	C.radius = C.village ? 80.0 : 4.0 + EIOptions::Get("pad_target_radius");
	C.pendScience = StripScienceOn();
	C.pendFollow = StripFollowOn();
	// A picked belt item is pending too (Game.BELT); its spell makes the choice friendly or offensive.
	const bool bPicked = SeatChoiceArmed();
	C.pendNone = !bPicked && !C.pendScience && !C.pendFollow;
	C.friendly = SeatPendingFriendly();
	C.offensive = bPicked && !C.friendly;
	const bool bDir = !GroundDir.IsNearlyZero();
	bool bAnyEnemy = false;
	for (const FEISeatPadUnit& O : Units)
	{
		if (O.Unit == Leader)
		{
			// The leader itself first while a friendly choice may target it (pad_field.gd:373-375; CL-439: skipped).
			const double S = ei::pad::leaderTargetScore(C, C.friendly && SeatPadPendingTargetOk(O));
			if (S < ei::pad::NoCandidate)
			{
				FEIPadCandidate T;
				T.Unit = O.Unit;
				T.Body = O.Body;
				T.Score = S;
				Out.Add(T);
			}
			continue;
		}
		ei::pad::UnitCandidate U;
		const FVector Off = FVector(O.At.X, O.At.Y, 0.0) - From;
		U.dist = Off.Size() / 100.0;
		U.hasDir = bDir;
		U.dirDot = bDir ? FVector::DotProduct(GroundDir, Off.GetSafeNormal()) : 1.0;
		U.dead = !O.bAlive;
		// world.is_enemy(leader(), o): the authority's FieldEnemyOf for this seat's leader (CL-423).
		U.enemy = !U.dead && O.bEnemy;
		U.canTalk = !U.dead && C.village && O.bTalkable;
		U.mine = O.bMine;
		// o.controller >= 0 and o.controller != me: a party unit (the host's bPlayerUnit, a view's party) not ours.
		U.otherPlayer = O.bPlayerUnit && !U.mine;
		U.selected = O.bSelected;
		U.lootOrRevive = U.dead && (O.bLootable || O.bRevivable);
		U.pendingTargetOk = C.friendly && SeatPadPendingTargetOk(O);
		const double S = ei::pad::unitTargetScore(C, U, bAnyEnemy);
		if (S >= ei::pad::NoCandidate) continue;
		FEIPadCandidate T;
		T.Unit = O.Unit;
		T.Body = O.Body;
		T.Score = S;
		Out.Add(T);
	}
	for (TActorIterator<AEILever> It(World); It; ++It)
	{
		AEILever* L = *It;
		// PAR-2baef0c: a lever flagged 0xBBAC0007 is a target only of the Use-skill aim.
		if (!L->IsUsable() || L->IsHidden() || (L->DirectUseBlocked() && !C.pendScience)) continue;
		const FVector Off = (L->GetActorLocation() - From) * FVector(1, 1, 0);
		const double S = ei::pad::leverTargetScore(C, Off.Size() / 100.0, bAnyEnemy, bDir, bDir ? FVector::DotProduct(GroundDir, Off.GetSafeNormal()) : 1.0);
		if (S >= ei::pad::NoCandidate) continue;
		FEIPadCandidate T;
		T.Lever = L;
		T.Score = S;
		Out.Add(T);
	}
	return true;
}

int32 AEICampaignViewController::FieldPadPick(const TArray<FEIPadCandidate>& List, int32 Current, bool bManual)
{
	// _update_target: the best score; the current target stays while chosen on the D-pad or within 2 m of the best.
	std::vector<double> Scores;
	Scores.reserve(size_t(List.Num()));
	for (const FEIPadCandidate& T : List) Scores.push_back(T.Score);
	return ei::pad::chooseTarget(Scores, Current, bManual);
}

void AEICampaignViewController::FieldPadModeLeft()
{
	if (SeatExaminedUnit()) SeatEndExamination();
}

void AEICampaignViewController::FieldPadTargetChosen(bool bKept)
{
	// pad_field.gd _update_target's end (pad_field.gd:452-460) on every seat (CL-332): the host's UpdatePadTarget and a
	// guest's UpdateGuestPadTarget each ended the examination, also under a kept target. Godot returns first when it
	// keeps the target; a new one (none too) away from the examined unit ends the examination (UnitPanel.examine).
	if (bKept) return;
	FEISeatPadMark T;
	const uint64 Target = SeatPadTargetShown(T) ? T.Unit : 0;
	if (const uint64 Examined = SeatExaminedUnit(); Examined && Examined != Target) SeatEndExamination();
}

void AEICampaignViewController::FieldPadExamine()
{
	// pad_field.gd examine() (pad_field.gd:824-836) on every seat (CL-339; the host and a guest each had a copy): no
	// unit targeted ends the examination; the examined one again turns the unit panel to its next view; another is
	// examined. Both with the click.
	FEISeatPadMark T;
	if (!SeatPadTargetShown(T) || !T.Unit)
	{
		SeatEndExamination();
		return;
	}
	if (SeatExaminedUnit() == T.Unit)
	{
		if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD())) Hud->CyclePadPanelView(1);
	}
	else SeatExamineUnit(T.Unit, T.Body);
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
}

void AEICampaignViewController::FieldExamineTarget()
{
	// pad_field.gd _ring_pick "examine" (pad_field.gd:1343-1345) on every seat: the unit panel examines the soft target;
	// an object or nothing ends the examination.
	FEISeatPadMark T;
	if (SeatPadTargetShown(T) && T.Unit) SeatExamineUnit(T.Unit, T.Body);
	else SeatEndExamination();
}

bool AEICampaignViewController::FieldPadMarker(FVector& Feet, FVector& Head, FString& Name, int32& Cursor) const
{
	// pad_field.gd marker() (pad_field.gd:512-535) on every seat (CL-339; the host and a guest each had a copy): the
	// target's feet and head (over its bars: a living body's height, 0.6 m for a dead one, 1.4 m over an object) for
	// the ring, its cursor and shown name.
	Cursor = 0;
	FEISeatPadMark T;
	if (!SeatPadTargetShown(T)) return false;
	if (T.Unit)
	{
		Feet = T.Feet;
		Head = Feet + FVector(0, 0, T.bAlive && T.Body ? T.Body->GetSimpleCollisionHalfHeight() * 2.0f : 60.0f);
		// EnemyBars.head_top: a living drawn body's measured head, the HP bar's own anchor (AUD-f04611e: the capsule
		// top, so a boar's mark stood a man's height up and the cursor sat on its bar).
		EIUnitView::Presentation Shown;
		bool bBounds = false;
		if (T.bAlive && T.Body && EIUnitView::ReadPresentation(T.Body, Shown) && Shown.Figure)
		{
			const FVector Top = AEIHUD::EnemyBarTop(Feet, *Shown.Figure, &bBounds);
			if (bBounds) Head = Top;
		}
		Name = EIGamepadRing::TargetName(T.Name, T.bAlive);
	}
	else if (T.Lever)
	{
		Feet = T.Lever->GetActorLocation();
		Head = Feet + FVector(0, 0, 140.0f);
		Name.Reset();
	}
	else return false;
	FieldPadVerb(&Cursor);
	return true;
}

bool AEICampaignViewController::FieldPadMarksUnit() const
{
	FEISeatPadMark T;
	return SeatPadTargetShown(T) && T.Unit != 0;
}

void AEICampaignViewController::FieldPadForced(bool bAlt, const FVector& GroundDir)
{
	// pad_field.gd _forced (pad_field.gd:797-804) on every seat (CL-444; the host's PadForced and a guest's
	// GuestPadForced were copies, and the guest's sent the ring's part alone where the host's ForcedClick read
	// Game.held_aim): nothing without a selection; Ctrl's forced attack on a living soft target, Alt's forced move to
	// the target alive or dead (game.forced_on(m, u, null)); else the ground ahead (_ahead): Ctrl's swarm move, Alt's
	// forced move. The seat gives the decided order (SeatPadForcedOn).
	if (SeatSelectedCount() == 0) return;
	FEISeatPadMark T;
	const bool bUnit = SeatPadTargetShown(T) && T.Unit;
	const bool bOn = bUnit && (T.bAlive || bAlt);
	FieldPadForcedUnit = bOn ? T.Unit : 0;
	FieldPadForcedGround = bOn ? FVector::ZeroVector : SeatPadAhead(GroundDir);
	FieldPadForcedAim = FieldHeldAim();
	++FieldPadForcedCount;
	SeatPadForcedOn(bAlt, FieldPadForcedUnit, bOn ? T.Body : nullptr, bOn ? nullptr : &FieldPadForcedGround, FieldPadForcedAim);
}

void AEICampaignViewController::FieldPadOpenRing(const FVector& GroundDir)
{
	// pad_field.gd open_ring (pad_field.gd:1172-1179) on every seat (CL-445; the host's PadOpenRing asked mouse look, so
	// a direct view whose leader was not driven opened the ring on the ground, and a guest's GuestPadOpenRing read its
	// own pointer): in a direct view without its pointer (game.direct.active() and not cursor_mode; a direct view's
	// pointer is Tab's, SeatDirectPointer) the unit at the screen's centre, the leader excluded (game.pick_unit(centre,
	// leader())), becomes the soft target, else an empty one is chosen afresh (_update_target(Vector2.ZERO)); the ring
	// takes the soft target and the ground ahead (_ahead).
	if (FieldDirectView() && !SeatDirectPointer())
	{
		int32 W = 0, H = 0;
		GetViewportSize(W, H);
		const bool bUnder = W > 0 && H > 0 && SeatPadTargetAt(W * 0.5f, H * 0.5f);
		if (!bUnder && !SeatPadHasTarget()) SeatUpdatePadTarget(FVector::ZeroVector);
	}
	SeatRingTakeTarget(SeatPadAhead(GroundDir));
}

void AEICampaignViewController::FieldRingClick(ei::controls::Click& Out, FString& Title, bool& bHeroLeads) const
{
	// pad_field.gd _ring_entries (pad_field.gd:1112-1159) on every seat (CL-446; the host's PadRingEntries took the facts
	// from UnitClick and a guest's GuestRingEntries built them by hand, its steal entry asking its leader's PartyHero
	// trait beside the pick's own gate): the ring target's unit as the seat shows it (SeatRingUnit) or a usable object,
	// the village, the shown name for the title, and me.has_meta("hero") as RingPick's steal gate reads it.
	Out = ei::controls::Click();
	Out.village = SeatVillage();
	Out.selection = SeatSelectedCount() > 0;
	Out.lever = SeatRingHasLever();
	Title.Reset();
	FEISeatRingUnit U;
	if (SeatRingUnit(U))
	{
		Out.unit = true;
		Out.alive = U.bAlive;
		Out.own = U.bOwn;
		Out.hostile = U.bAlive && U.bHostile;
		Out.talkable = U.bAlive && Out.village && U.bTalkable;
		Out.lootable = U.bLootable;
		Out.revivable = !U.bAlive && U.bRevivable;
		Title = EIGamepadRing::TargetName(U.Name, U.bAlive);
	}
	bHeroLeads = SeatRingLeaderIsHero();
}

bool AEIPlayerController::SeatPadUnits(uint64 Leader, FVector& LeaderAt, TArray<FEISeatPadUnit>& Out) const
{
	// The host's part of the shared _candidates (CL-429): its units shown on the field (PadTargetShown) and its own
	// answers about them. The host orders its leader through the unit's AI: a body without one leads no pad (the
	// authority's own check, as before).
	AEIUnit* Me = DirectLeader();
	if (!Me || uint64(Me->GetUniqueID()) != Leader || !Cast<AEIUnitAI>(Me->GetController())) return false;
	LeaderAt = Me->GetActorLocation();
	const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	const bool bVillage = SeatVillage();
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		AEIUnit* O = *It;
		// The leader itself too: the shared candidates score it apart (leaderTargetScore, CL-439); skipping it here
		// left that branch unreached, so a picked friendly spell never offered the leader.
		if (O != Me && !PadTargetShown(O)) continue;
		FEISeatPadUnit P;
		P.Unit = uint64(O->GetUniqueID());
		P.Body = O;
		P.At = O->GetActorLocation();
		P.bAlive = O->IsAlive();
		// pad_field.gd _candidates: world.is_enemy(u, o) against the leader on every seat (CL-423); a guest reads the
		// same rule from the authority's view for its leader (PartyHostileTo).
		P.bEnemy = P.bAlive && FieldEnemyOf(Me, O);
		P.bTalkable = P.bAlive && bVillage && Talk && Talk->CanTalkTo(O);
		P.bMine = CommandsUnit(O);
		P.bPlayerUnit = O->bPlayerUnit;
		P.bSelected = Selected.Contains(O);
		P.bLootable = !P.bAlive && O->IsLootable() && FieldMayLoot(O->LmpBodyOwner);
		P.bRevivable = !P.bAlive && ReviveTarget(O) != nullptr;
		Out.Add(P);
	}
	return true;
}

bool AEIPlayerController::SeatPadPendingTargetOk(const FEISeatPadUnit& Unit) const
{
	// Game.pending_target(o): the picked spell's (or belt item's) cast on that unit, previewed.
	return const_cast<AEIPlayerController*>(this)->CastOn(Cast<AEIUnit>(Unit.Body), nullptr, true);
}

void AEIPlayerController::UpdatePadTarget(const FVector& GroundDir, bool bCyclingOnly, TArray<FPadSoftTarget>* OutList)
{
	// The seats' shared candidates and pick (FieldPadCandidates, FieldPadPick: CL-429); the host keeps its units.
	TArray<FEIPadCandidate> Found;
	if (!FieldPadCandidates(GroundDir, Found))
	{
		PadTarget = FPadSoftTarget();
		if (!bCyclingOnly) FieldPadTargetChosen(false);  // no leader: the target goes, and the examination with it
		return;
	}
	TArray<FPadSoftTarget> List;
	for (const FEIPadCandidate& F : Found)
	{
		FPadSoftTarget T;
		T.Unit = Cast<AEIUnit>(F.Body.Get());
		T.Lever = F.Lever;
		List.Add(T);
	}
	if (OutList) *OutList = List;
	if (bCyclingOnly) return;
	int32 Current = -1;
	for (int32 I = 0; I < List.Num(); ++I)
		if (List[I] == PadTarget) Current = I;
	const int32 Pick = FieldPadPick(Found, Current, FPlatformTime::Seconds() < PadManualUntil);
	PadTarget = Pick >= 0 ? List[Pick] : FPadSoftTarget();
	FieldPadTargetChosen(Current >= 0 && Pick == Current);  // the seats' examination rule (CL-332)
}

void AEIPlayerController::CyclePadTarget(int32 Step)
{
	FieldCyclePadTarget(Step);
}

int32 AEIPlayerController::SeatPadTargets(TArray<FVector>& At, int32& Current)
{
	PadCycleTargets.Reset();
	UpdatePadTarget(FVector::ZeroVector, true, &PadCycleTargets);
	for (int32 I = 0; I < PadCycleTargets.Num(); ++I)
	{
		At.Add(PadCycleTargets[I].At());
		if (PadCycleTargets[I] == PadTarget) Current = I;
	}
	return PadCycleTargets.Num();
}

void AEIPlayerController::SeatChoosePadTarget(int32 Index, double HeldUntil)
{
	if (!PadCycleTargets.IsValidIndex(Index)) return;
	PadTarget = PadCycleTargets[Index];
	PadManualUntil = HeldUntil;
}

void AEIPlayerController::PadPlaceAt(const FVector& World)
{
	FVector2D S;
	if (ProjectWorldLocationToScreen(World, S)) PlaceCursor(FMath::RoundToInt(S.X), FMath::RoundToInt(S.Y));
}

FVector AEIPlayerController::PadAhead(const FVector& GroundDir) const
{
	// The seats' shared PadField._ahead (EIFieldSeat.cpp).
	const AEIUnit* U = DirectLeader();
	const AEICameraPawn* Cam = CameraPawn();
	return U ? PadAheadFrom(U->FeetLocation(), GroundDir, Cam ? Cam->ViewYaw() : 0.0f) : FVector::ZeroVector;
}

// The host's parts of the seats' shared PadAct (EIFieldSeat.cpp).
bool AEIPlayerController::SeatPadCastPick(const FVector* Point)
{
	if (!CastOn(Point ? nullptr : PadTarget.Unit.Get(), Point)) return false;
	PendingSpell.Reset();
	return true;
}

void AEIPlayerController::SeatPadFollowTarget()
{
	FollowOn(PadTarget.Unit.Get());
}

void AEIPlayerController::SeatPadScienceTarget()
{
	AEIUnit* U = PadTarget.Unit.Get();
	FieldScienceOn(U ? uint64(U->GetUniqueID()) : 0, U, false, PadTarget.Lever.Get(), false);  // CL-343
}

void AEIPlayerController::SeatPadClickTarget()
{
	AEIUnit* U = PadTarget.Unit.Get();
	AEILever* L = PadTarget.Lever.Get();
	if (U)
	{
		PadPlaceAt(U->GetActorLocation());
		OrderOn(U, false, false);
	}
	else if (L)
	{
		PadPlaceAt(L->GetActorLocation());
		OrderLeverUse(L, false, false);
	}
}

void AEIPlayerController::PadForced(bool bAlt, const FVector& GroundDir)
{
	FieldPadForced(bAlt, GroundDir);  // the seats' one _forced (CL-444)
}

void AEIPlayerController::SeatPadForcedOn(bool bAlt, uint64 Unit, AActor* Body, const FVector* Ground, int32 Aim)
{
	// The host's part of the seats' _forced (CL-444): game.forced_on through its click (ForcedClick reads Game.held_aim,
	// held at the shared decision's aim); the ground ahead is the pointer's place.
	AEIUnit* On = Unit ? Cast<AEIUnit>(Body) : nullptr;
	if (!On && Ground) PadPlaceAt(*Ground);
	TGuardValue<int32> AimGuard(PadAim, Aim);
	ForcedClick(bAlt ? ei::controls::Forced::Alt : ei::controls::Forced::Ctrl, On, false);
}

bool AEIPlayerController::SeatPadTargetShown(FEISeatPadMark& Out) const
{
	// The host's part of the seats' shared marker and examination (CL-339): its soft target's unit or object.
	if (AEIUnit* U = PadTarget.Unit.Get())
	{
		Out.Unit = uint64(U->GetUniqueID());
		Out.Body = U;
		Out.Feet = U->FeetLocation();
		Out.bAlive = U->IsAlive();
		Out.Name = U->DisplayName;
		return true;
	}
	Out.Lever = PadTarget.Lever.Get();
	return Out.Lever != nullptr;
}

uint64 AEIPlayerController::SeatExaminedUnit() const
{
	const AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	const AEIUnit* U = Hud ? Hud->ExaminedUnit() : nullptr;
	return U ? uint64(U->GetUniqueID()) : 0;
}

void AEIPlayerController::SeatExamineUnit(uint64 Unit, AActor* Body)
{
	if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD())) Hud->ExamineUnit(Cast<AEIUnit>(Body));
}

void AEIHUD::CyclePadPanelView(int32 Step)
{
	const int32 Cur = FMath::Clamp(int32(UnitPanelState().view) - 1, 0, 3);
	KeyPanel(((Cur + Step) % 4 + 4) % 4);
}

AEIUnit* AEIPlayerController::PartyUnitById(uint64 Id) const
{
	for (const TWeakObjectPtr<AEIUnit>& W : Party)
		if (AEIUnit* U = W.Get(); U && uint64(U->GetUniqueID()) == Id) return U;
	return nullptr;
}

void AEIPlayerController::SeatOwnLivingUnits(TArray<uint64>& Out) const
{
	// The party faces' order: the own heroes and mercenaries shown (a script-hidden one is not on the field).
	for (const TWeakObjectPtr<AEIUnit>& W : Party)
		if (const AEIUnit* U = W.Get(); U && U->IsAlive() && !U->bScriptHidden) Out.Add(uint64(U->GetUniqueID()));
}
AActor* AEIPlayerController::SeatOwnBody(uint64 Unit) const
{
	for (const TWeakObjectPtr<AEIUnit>& W : Party)
		if (AEIUnit* U = W.Get(); U && uint64(U->GetUniqueID()) == Unit) return U;
	return nullptr;
}

void AEIPlayerController::SeatOwnSelectedLiving(TArray<uint64>& Out) const
{
	for (const TWeakObjectPtr<AEIUnit>& W : Selected)
		if (const AEIUnit* U = W.Get(); U && U->bPlayerUnit && U->IsAlive() && !U->bScriptHidden) Out.Add(uint64(U->GetUniqueID()));
}

void AEIPlayerController::SeatSelectOnlySaid(uint64 Unit)
{
	if (AEIUnit* U = PartyUnitById(Unit))
	{
		SelectOnly(U);
		UEIAudioSubsystem::Ack(U, ei::acks::SELECTED);
	}
}

bool AEIPlayerController::SeatUnitFeet(uint64 Unit, FVector& Out) const
{
	const AEIUnit* U = PartyUnitById(Unit);
	// The unit's feet, as a guest's view gives (PAR-32bd440: the see-through fade reads them on both seats).
	if (U) Out = U->GetActorLocation() - FVector(0.0, 0.0, U->GetSimpleCollisionHalfHeight());
	return U != nullptr;
}

void AEIPlayerController::PadOpenRing(const FVector& GroundDir)
{
	FieldPadOpenRing(GroundDir);  // the seats' one open_ring (CL-445)
}

bool AEIPlayerController::SeatPadTargetAt(float X, float Y)
{
	// The host's part of the seats' open_ring (CL-445): game.pick_unit(p, leader()), the unit drawn there (the cursor's
	// pick) with the pad's leader excluded.
	AEIUnit* Under = UnitAtScreen(FVector2D(X, Y), DirectLeader());
	if (!Under) return false;
	PadTarget = FPadSoftTarget();
	PadTarget.Unit = Under;
	return true;
}

int32 EIGamepadRing::Build(const ei::controls::Click& Target, bool bHeroLeads, int32 LastAim, FString& Title,
	TArray<FString>& Labels, TArray<FString>& Commands, TArray<int32>& Indices, TArray<AEIPlayerController::FPadEntryInfo>* Info)
{
	using ei::controls::Command;
	const auto Add = [&](const TCHAR* Label, int32 Command, const char* Icon = nullptr, const FString& Short = FString(), bool bEnabled = true, double Angle = -1.0)
	{
		Labels.Add(EIText::T(Label));
		Commands.Add(TEXT("ring"));
		Indices.Add(Command);
		if (Info)
		{
			AEIPlayerController::FPadEntryInfo E;
			E.Short = Short;
			E.bEnabled = bEnabled;
			E.Angle = Angle;
			E.Icon = Icon ? Icon : "";
			Info->Add(E);
		}
	};
	if (Target.alive && !Target.own)
	{
		if (Target.hostile && ei::controls::commandAllowed(Target.village, Command::Attack))
		{
			// Six equal sectors, the strike strips; the last part preselected.
			const TCHAR* Parts[6] = {TEXT("Head"), TEXT("Body"), TEXT("Left arm"), TEXT("Right arm"), TEXT("Left leg"), TEXT("Right leg")};
			const TCHAR* Shorts[6] = {TEXT("Head"), TEXT("Body"), TEXT("L arm"), TEXT("R arm"), TEXT("L leg"), TEXT("R leg")};
			const char* Strips[6] = {"cursor_attack_hd", "cursor_attack_bd", "cursor_attack_lh", "cursor_attack_rh", "cursor_attack_ll", "cursor_attack_rl"};
			for (int32 I = 0; I < 6; ++I)
			{
				Labels.Add(EIText::T(Parts[I]));
				Commands.Add(TEXT("ringaim"));
				Indices.Add(I);
				if (Info)
				{
					AEIPlayerController::FPadEntryInfo E;
					E.Short = EIText::T(Shorts[I]);
					E.Angle = ei::pad::aimAngles()[size_t(I)];
					E.Icon = Strips[I];
					E.Tip = EIText::T(TEXT("Aimed strike"));
					Info->Add(E);
				}
			}
			return LastAim;
		}
		Add(TEXT("Talk"), RingInteract, "cursor_talk");
		Add(TEXT("Use / steal"), RingSteal, "cursor_steal", FString(), bHeroLeads && ei::controls::commandAllowed(Target.village, Command::Steal));
		Add(TEXT("Follow"), RingFollow, "cursor_move");
		Add(TEXT("Forced attack"), RingForced, "cursor_attack", FString(), ei::controls::commandAllowed(Target.village, Command::Attack));
		Add(TEXT("Examine"), RingExamine, nullptr, TEXT("?"));
		return 0;
	}
	if (Target.alive)
	{
		if (Target.village && Target.talkable) Add(TEXT("Talk"), RingInteract, "cursor_talk");
		Add(TEXT("Select"), RingSelect, nullptr, EIText::T(TEXT("Select")));
		Add(TEXT("Add to selection"), RingAdd, nullptr, TEXT("+"));
		Add(TEXT("Follow"), RingFollow, "cursor_move");
		Add(TEXT("Examine"), RingExamine, nullptr, TEXT("?"));
		return 0;
	}
	if (Target.unit)
	{
		if (Target.lootable) Add(TEXT("Loot"), RingLoot, "cursor_use");
		if (Target.revivable) Add(TEXT("Revive"), RingRevive, "cursor_use");
		if (Target.lootable || Target.revivable) return 0;
	}
	else if (Target.lever)
	{
		Title.Reset();
		Add(TEXT("Use"), RingLever, "cursor_use", FString(), ei::controls::commandAllowed(Target.village, Command::Use));
		return 0;
	}
	// The ground ahead.
	Title = EIText::T(TEXT("Ground"));
	Add(TEXT("Move here"), RingMove, "cursor_move", FString(), true, 0.0);
	Add(TEXT("Run here"), RingRun, nullptr, EIText::T(TEXT("Run")), true, 90.0);
	Add(TEXT("Forced move"), RingForcedMove, nullptr, TEXT("Alt"), true, 180.0);
	Add(TEXT("Swarm move"), RingSwarmMove, "cursor_attack", FString(), ei::controls::commandAllowed(Target.village, Command::Move, 2, true), 270.0);
	return 0;
}

void AEIPlayerController::PadRingEntries(TArray<FString>& Labels, TArray<FString>& Commands, TArray<int32>& Indices, TArray<FPadEntryInfo>* Info, FString& Title) const
{
	// The seats' one click facts, title and hero check (FieldRingClick, CL-446); the host keeps its last aim.
	ei::controls::Click Target;
	bool bHeroLeads = false;
	FieldRingClick(Target, Title, bHeroLeads);
	PadWheelPreselect = EIGamepadRing::Build(Target, bHeroLeads, PadLastAim, Title, Labels, Commands, Indices, Info);
}

bool AEIPlayerController::SeatRingUnit(FEISeatRingUnit& Out) const
{
	// The host's part of the seats' ring facts (CL-446): its click facts for its leader (UnitClick) and its revive rule.
	AEIUnit* U = PadRingTarget.Unit.Get();
	if (!U) return false;
	AEIUnit* Me = DirectLeader();
	const auto Click = EICoopCommand::UnitClick(this, U, Me, 0);
	Out.Name = U->DisplayName;
	Out.bAlive = Click.alive;
	Out.bOwn = Click.own;
	Out.bHostile = Click.hostile;
	Out.bTalkable = Click.talkable;
	Out.bLootable = Click.lootable;
	Out.bRevivable = !Click.alive && ReviveTarget(U) != nullptr;
	return true;
}

// The host's parts of the seats' shared RingPick (EIFieldSeat.cpp).
void AEIPlayerController::SeatRingAim(int32 Part)
{
	PadLastAim = Part;
	AEIUnit* U = PadRingTarget.Unit.Get();
	if (!U || !U->IsAlive()) return;
	PadPlaceAt(U->GetActorLocation());
	PadAim = Part;
	ForcedClick(ei::controls::Forced::Ctrl, U, false);
	PadAim = -1;
}

void AEIPlayerController::SeatRingClick(bool bAdd)
{
	if (AEIUnit* U = PadRingTarget.Unit.Get()) { PadPlaceAt(U->GetActorLocation()); OrderOn(U, bAdd, false); }
}

void AEIPlayerController::SeatRingForced()
{
	if (AEIUnit* U = PadRingTarget.Unit.Get()) { PadPlaceAt(U->GetActorLocation()); ForcedClick(ei::controls::Forced::Ctrl, U, false); }
}

bool AEIPlayerController::SeatRingLeaderIsHero() const
{
	const AEIUnit* Me = DirectLeader();
	return Me && Me->IsPartyHero();
}

void AEIPlayerController::SeatRingSteal()
{
	// pad_field.gd "steal": the leader's steal through the same order as a click (OrderStealBy).
	AEIUnit* U = PadRingTarget.Unit.Get();
	if (AEIUnit* Me = DirectLeader(); Me && U) OrderStealBy(Me, U, false);
}

void AEIPlayerController::SeatRingFollow()
{
	if (AEIUnit* U = PadRingTarget.Unit.Get()) FollowOn(U);
}

void AEIPlayerController::SeatRingToPadTarget()
{
	PadTarget = PadRingTarget;
}

void AEIPlayerController::SeatRingLever()
{
	if (AEILever* L = PadRingTarget.Lever.Get()) { PadPlaceAt(L->GetActorLocation()); OrderLeverUse(L, false, false); }
}

void AEIPlayerController::SeatRingGround(int32 Kind)
{
	if (Kind <= 1) { OrderMove(PadRingGround, Kind == 1); return; }
	PadPlaceAt(PadRingGround);
	ForcedClick(Kind == 2 ? ei::controls::Forced::Alt : ei::controls::Forced::Ctrl, nullptr, false);
}

FString EIGamepadRing::Verb(const ei::controls::Click& T, bool Follow, bool Science, bool Spell, int32* Cursor)
{
	namespace c = ei::cursor;
	c::Kind Kind = c::Default;
	const TCHAR* Label = nullptr;
	if (Follow) { Kind = c::Move; Label = TEXT("Follow"); }
	else if (Science) { Kind = T.unit ? c::Steal : c::Use; Label = TEXT("Use / steal"); }
	else if (Spell) { Kind = c::Spell; Label = TEXT("Cast"); }
	else if (T.lever) { Kind = c::Use; Label = TEXT("Use"); }
	else if (T.unit && !T.alive) { Kind = c::Use; Label = T.revivable ? TEXT("Revive") : TEXT("Loot"); }
	else if (T.unit) { Kind = T.hostile ? c::Attack : c::Talk; Label = T.hostile ? TEXT("Attack") : TEXT("Talk"); }
	if (Cursor) *Cursor = int32(Kind);
	return Label ? EIText::T(Label) : FString();
}

FString AEIPlayerController::PadVerb(int32* Cursor) const
{
	return FieldPadVerb(Cursor);  // the shared verb (EIFieldSeat.cpp), also the guest's
}

FEISeatClick AEIPlayerController::SeatPadClick() const
{
	FEISeatClick T;
	T.bLever = PadTarget.Lever.IsValid();
	if (AEIUnit* U = PadTarget.Unit.Get())
	{
		T.bUnit = true;
		T.bAlive = U->IsAlive();
		T.bRevivable = !T.bAlive && ReviveTarget(U);
		// pad_field.gd _verb: world.is_enemy(leader(), u), a guest's from its view for its leader (CL-423).
		T.bHostile = T.bAlive && FieldEnemyOf(DirectLeader(), U);
	}
	return T;
}

bool AEIPlayerController::SeatPadHasTarget() const
{
	return !PadSoftTarget().IsEmpty();
}

void EIGamepadRing::FieldHints(APlayerController& Owner, const UEIGamepadSubsystem& Pad, TArray<TPair<FString,FString>>& Out, TSet<int32>* Off)
{
	// hints(): the field's prompt strip.
	const auto Add = [&](const FString& Button, const TCHAR* Label) { Out.Add({Button, EIText::T(Label)}); };
	const auto B = [&Pad](const char* Action) { return Pad.PadButton(Action); };
	// CL-36: one strip for both seats (AEICampaignViewController::FieldPadHints).
	if (const auto* Seat = Cast<AEICampaignViewController>(&Owner)) Seat->FieldPadHints(Pad, Out, Off);
}

void AEICampaignViewController::FieldPadHints(const UEIGamepadSubsystem& Pad, TArray<TPair<FString,FString>>& Out, TSet<int32>* Off) const
{
	FieldPadStrip(Pad.Pointer(), [&Pad](const char* Action) { return Pad.PadButton(Action); }, Out, Off);
}

void AEICampaignViewController::FieldPadStrip(bool bPointer, TFunctionRef<FString(const char*)> Button, TArray<TPair<FString,FString>>& Out, TSet<int32>* Off) const
{
	// pad_field.gd hints() on every seat. PAR-0bb11eb: a picked spell or belt item first (has_spell_target), with X's
	// "Cast on self" for a friendly one and RS aiming in a direct view; then the direct view; then a pending Use / Steal
	// or Follow with its verb and Cancel (before: the direct view hid the spell's hints, no X hint, and Use / Follow
	// fell through to the target's); the greyed entries as Godot's third field.
	const auto Put = [&](const FString& Button, const FString& Label, bool bOn) { if (!bOn && Off) Off->Add(Out.Num()); Out.Add({Button, Label}); };
	const auto Add = [&](const FString& Button, const TCHAR* Label, bool bOn = true) { Put(Button, EIText::T(Label), bOn); };
	const auto B = [&Button](const char* Action) { return Button(Action); };
	if (bPointer)
	{
		Add(B("interact"), TEXT("Click"));
		Add(B("cancel"), TEXT("Right click"));
		Add(B("cursor"), TEXT("Leave pointer"));
		return;
	}
	const bool bDirect = FieldDirectView();
	if (SeatChoiceArmed())
	{
		Add(B("interact"), TEXT("Cast"));
		if (SeatPendingFriendly()) Add(B("context"), TEXT("Cast on self"), SeatSelfCastOk());  // can_cast_portrait(leader())
		Add(TEXT("DPAD_LR"), TEXT("Target"));
		Add(bDirect ? TEXT("RS") : TEXT("LS"), TEXT("Aim at the ground"));
		Add(B("cancel"), TEXT("Cancel"));
		return;
	}
	if (bDirect)
	{
		const FString Verb = FieldDirectHint().Verb;
		// session.command_allowed({"t": "direct_attack"}): none in a village.
		Add(B("system"), TEXT("Attack / cast"), ei::controls::commandAllowed(SeatVillage(), ei::controls::Command::Attack));
		Put(B("interact"), Verb.IsEmpty() ? EIText::T(TEXT("Interact")) : Verb, !Verb.IsEmpty());
		Add(B("context"), TEXT("Aimed strike"));
		Add(B("actions"), TEXT("Spells"));
		Add(B("items"), TEXT("Items"));
		Add(B("cursor"), TEXT("Pointer"));
		return;
	}
	if (StripScienceOn() || StripFollowOn())
	{
		// game.pending_spell set to Use / Steal or Follow: its verb (_verb), the targets, the ground, Cancel.
		Put(B("interact"), FieldPadVerb(), true);
		Add(TEXT("DPAD_LR"), TEXT("Target"));
		Add(TEXT("LS"), TEXT("Aim at the ground"));
		Add(B("cancel"), TEXT("Cancel"));
		return;
	}
	if (SeatPadHasTarget())
	{
		Out.Add({B("interact"), FieldPadVerb()});
		Add(B("context"), TEXT("More"));
		Add(TEXT("DPAD_LR"), TEXT("Target"));
	}
	else
	{
		Add(B("context"), TEXT("Move"));
	}
	Add(B("gait"), TEXT("Movement"));
	Add(B("actions"), TEXT("Spells"));
	Add(B("items"), TEXT("Items"));
	// _can_change_speed: the seat's clock gate and the host's grant (FieldClock's own; a guest reads the host's clock).
	const int32 Sector = SeatFieldPaused() ? 1 : 0;
	Add(B("pause"), SeatFieldPaused() ? TEXT("Resume") : TEXT("Pause"), SeatClockAllowed(Sector) && SeatClockPermitted(Sector));
}

FVector AEIPlayerController::FPadSoftTarget::At() const
{
	if (const AEIUnit* U = Unit.Get()) return U->GetActorLocation();
	if (const AEILever* L = Lever.Get()) return L->GetActorLocation();
	return FVector::ZeroVector;
}

void AEIPlayerController::ToggleSneak()
{
	const AEIUnit* U = DirectLeader();
	SetSelectionGait(U && U->Gait() == 1 ? 2 : 1);
}

namespace
{
void DrawPadRing(AEIHUD& Hud, FVector2D Center, float Radius, float K, const FLinearColor& Colour)
{
	const float Alpha = 0.65f + 0.35f * FMath::Sin(float(FPlatformTime::Seconds()) * 5.f);
	FVector2D Previous = Center + FVector2D(Radius, 0.);
	for (int32 I = 1; I <= 40; ++I)
	{
		const double Angle = UE_TWO_PI * I / 40.;
		const FVector2D Next = Center + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle) * .45) * Radius;
		Hud.DrawLine(Previous.X, Previous.Y, Next.X, Next.Y, FLinearColor(0, 0, 0, .6f), 4.f * K);
		Hud.DrawLine(Previous.X, Previous.Y, Next.X, Next.Y, Colour.CopyWithNewOpacity(Alpha), 2.f * K);
		Previous = Next;
	}
}
}

void AEIHUD::DrawPadMarker(APlayerController* PC)
{
	// PadPrompts._draw: a pulsing ring at the soft target's feet, its cursor and name over its head (over the bars);
	// the attack colour on an enemy. Only while the pad drives the tactical field.
	const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(this);
	if (!PC || !Canvas || !Pad || !Pad->PadPresentation() || !Pad->Field() || Pad->Pointer()) return;
	if (Pad->SpellPoint().IsSet())
	{
		FVector2D At;
		if (PC->ProjectWorldLocationToScreen(*Pad->SpellPoint(), At))
		{
			const float K = Canvas->ClipY / 600.f;
			const FLinearColor Blue(FColor(150, 200, 255));
			DrawPadRing(*this, At, 20.f * K, K, Blue);
			DrawLine(At.X - 8*K, At.Y, At.X + 8*K, At.Y, Blue, 1.5f*K);
			DrawLine(At.X, At.Y - 8*K, At.X, At.Y + 8*K, Blue, 1.5f*K);
		}
		return;
	}
	FVector Feet3, Head3;
	FString Name;
	int32 Cursor = 0;
	// pad_field.gd marker() on every seat (CL-339): nothing in a direct view (the host's DirectSelected, a guest's
	// GuestPadDirect).
	const auto* Seat = Cast<AEICampaignViewController>(PC);
	if (!Seat || Seat->FieldDirectView() || !Seat->FieldPadMarker(Feet3, Head3, Name, Cursor)) return;
	// L3 held: the world labels name everything; the ring alone marks the target.
	if (Pad->bWorldInfo)
	{
		Cursor = 0;
		Name.Reset();
	}
	DrawPadMarkerAt(PC, Feet3, Head3, Name, Cursor, Seat->FieldPadMarksUnit());
}

void AEIHUD::DrawPadMarkerAt(APlayerController* PC, const FVector& Feet3, const FVector& Head3, const FString& Name, int32 Cursor, bool bUnit)
{
	// Any seat's soft target (AEICampaignViewController::FieldPadMarker).
	const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(this);
	FVector2D Feet, Head;
	if (!PC || !Canvas || !Pad || !PC->ProjectWorldLocationToScreen(Feet3, Feet) || !PC->ProjectWorldLocationToScreen(Head3, Head)) return;
	const float K = Canvas->ClipY / 600.0f;
	// pad_prompts.gd: a unit's cursor and name stacked over its HP bar (ei::enemybars::padCursorRect).
	const ei::enemybars::PadMarkRect Mark = ei::enemybars::padCursorRect({Head.X, Head.Y}, bUnit, Canvas->ClipX, Canvas->ClipY);
	const bool bAttack = Cursor == int32(ei::cursor::Attack);
	const FLinearColor Colour = bAttack ? FLinearColor(FColor(255, 120, 90)) : FLinearColor(FColor(238, 204, 128));
	const double T = FPlatformTime::Seconds();
	DrawPadRing(*this, Feet, 16.f * K, K, Colour);
	++PadMarkersDrawn;
	if (Cursor > 0)
	{
		int32 Frames = 1;
		if (UTexture2D* Tex = const_cast<UEIGamepadSubsystem*>(Pad)->CursorStrip(ei::cursor::name(ei::cursor::Kind(Cursor)), Frames))
		{
			const int32 Frame = int32(T / 0.125) % FMath::Max(1, Frames);
			DrawTexture(Tex, float(Mark.x), float(Mark.y), float(Mark.w), float(Mark.h), float(Frame) / Frames, 0.0f, 1.0f / Frames, 1.0f);
		}
	}
	if (!Name.IsEmpty() && FSlateApplication::IsInitialized())
	{
		// The interface font at 12 x k with a 3 k outline, rasterized at its displayed size.
		FSlateFontInfo Ink = EIUIFont::Info(FMath::Max(10, int32(12.0f * K)));
		Ink.OutlineSettings.OutlineSize = FMath::Max(1, FMath::RoundToInt(3.0f * K));
		Ink.OutlineSettings.OutlineColor = FLinearColor(0, 0, 0, 0.8f);
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2D S = Measure->Measure(Name, Ink);
		AddPanelText(Name, EIUIFont::TextColor, FVector2f(Head.X - S.X * 0.5f, float(Mark.nameY) - S.Y), Ink, 0.0f);
	}
}

int32 EIGamepadRing::WorldLabelSightCm(const AEIUnit& Unit)
{
	const float Range = ei::fog::range(Unit.SightCm() / 100.f, Unit.SightFactor(), Unit.LifeSense());
	return FMath::RoundToInt(100.f * FMath::Min(float(ei::pad::WorldLabelRange), Range));
}

void AEIPlayerController::PadWorldLabels(APlayerController& Owner, TArray<FPadWorldLabel>& Out)
{
	// The seats' one WorldLabels.entries (FieldPadWorldLabels, CL-458) for either seat's HUD.
	if (const auto* Seat = Cast<AEICampaignViewController>(&Owner)) Seat->FieldPadWorldLabels(Out);
}

void AEICampaignViewController::FieldPadWorldLabels(TArray<FEIPadWorldLabel>& Out) const
{
	// WorldLabels.entries (world_labels.gd:117-179) on every seat (CL-458; PadWorldLabels' host and guest branches each
	// assembled the eyes, the unit facts, the fog, the village and the open exits): within 30 m of one of this player's
	// living units (_eyes and _near, world_labels.gd:54-67; objects and exits also inside its sight under the unit
	// fog), living units (enemies of the pad's leader red, w.is_enemy(lead, u); a village's talkers with the talk
	// cursor), bodies to loot or revive (grey, the use cursor), usable objects outside villages and open zone exits (the
	// move cursor, the zone's name). The seat lists its eyes and the units it shows with their facts.
	UWorld* World = GetWorld();
	if (!World) return;
	struct FEye { FVector2D At; float Range2; };
	TArray<FEye> Eyes;
	TArray<FEISeatLabelEye> Seen;
	SeatLabelEyes(Seen);
	for (const FEISeatLabelEye& E : Seen) Eyes.Add({FVector2D(E.At) / 100., FMath::Square(float(E.SightCm) / 100.f)});
	const auto Near = [&](const FVector& At, bool bUseFog)
	{
		const FVector2D P = FVector2D(At) / 100.0;
		for (const FEye& E : Eyes)
		{
			const double D = FVector2D::DistSquared(E.At, P);
			if (D < ei::pad::WorldLabelRange * ei::pad::WorldLabelRange && (!bUseFog || D < E.Range2)) return true;
		}
		return false;
	};
	const bool bFog = SeatLabelFog();
	const bool bVillage = SeatVillage();
	const FLinearColor Text = EIUIFont::TextColor, Grey(FColor(0xa0, 0xa0, 0xa0)), Enemy(FColor(255, 120, 90));
	// A body to loot or revive; a living unit of no party, or one to talk to (the own party's faces and the selection
	// show the rest), red when hostile to the pad's leader (CL-423).
	TArray<FEISeatLabelUnit> Units;
	SeatLabelUnits(FieldDirectLeader(), Units);
	const int64 Me = SeatLocalPlayer();
	const bool bNames = FieldPlayerNamesShown();
	for (const FEISeatLabelUnit& U : Units)
	{
		if (!Near(U.Feet, false)) continue;
		const FString Name = EIGamepadRing::TargetName(U.Name, U.bAlive);
		const bool bTalk = U.bAlive && bVillage && U.bTalkable;
		if (!U.bAlive && (U.bLootable || U.bRevivable)) Out.Add({U.Feet + FVector(0, 0, 70), Name, Grey, int32(ei::cursor::Use)});
		if (U.bAlive && U.Owner >= 0 && U.Owner != Me)
		{
			// Another player's unit (u.controller >= 0): its name in that player's colour unless the name tags show it
			// (world_labels.gd:145-148; CL-471: these had carried none).
			if (!bNames) Out.Add({U.Feet + FVector(0, 0, 220), Name, FieldPlayerColour(this, U.Owner), 0});
			continue;
		}
		if (U.bAlive && (!U.bParty || bTalk))
			Out.Add({U.Feet + FVector(0, 0, 220), Name, U.bHostile && !U.bParty ? Enemy : Text, bTalk ? int32(ei::cursor::Talk) : 0});
	}
	if (!bVillage)
		for (TActorIterator<AEILever> It(World); It; ++It)
		{
			const AEILever* L = *It;
			if (!L->IsUsable() || L->IsHidden() || L->DirectUseBlocked() || !Near(L->GetActorLocation(), bFog)) continue;
			Out.Add({L->GetActorLocation() + FVector(0, 0, 130), EIText::T(EILeverKindOf(L->Template)), Text, int32(ei::cursor::Use)});
		}
	if (const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this))
	{
		AEIMapActor* Map = nullptr;
		for (TActorIterator<AEIMapActor> It(World); It; ++It) { Map = *It; break; }
		for (int32 I = 0; I < int32(Day->Zone.exits.size()); ++I)
		{
			const ei::daylight::ZoneExit& E = Day->Zone.exits[size_t(I)];
			if (E.to.empty() || E.to == "none" || !E.hasRemove || !SeatLabelExitOpen(I)) continue;
			const float CX = (E.removeRect[0] + E.removeRect[2]) * 0.5f, CY = (E.removeRect[1] + E.removeRect[3]) * 0.5f;
			const FVector At(CX * 100.0f, -CY * 100.0f, ((Map ? Map->HeightAtEI(CX, CY) : 0.0f) + 1.0f) * 100.0f);
			if (!Near(At, bFog)) continue;
			const FString To = UTF8_TO_TCHAR(E.to.c_str());
			FString Title = EISideQuests::ZoneTitle(this, To);
			if (Title.IsEmpty() || Title.ToLower() == To.ToLower()) Title = EIText::T(TEXT("Exit"));  // no "zone <id>" text
			Out.Add({At, Title, Text, int32(ei::cursor::Move)});
		}
	}
}

void AEIPlayerController::SeatLabelEyes(TArray<FEISeatLabelEye>& Out) const
{
	// The host's part of the seats' world labels (CL-458): game.my_units, its living party units it commands, with
	// their label sight (UnitFog.range_of).
	for (const auto& Member : PartyUnits())
		if (const AEIUnit* M = Member.Get(); M && M->IsAlive() && CommandsUnit(M))
			Out.Add({M->GetActorLocation(), EIGamepadRing::WorldLabelSightCm(*M)});
}

void AEIPlayerController::SeatLabelUnits(uint64 Leader, TArray<FEISeatLabelUnit>& Out) const
{
	// The host's part of the seats' world labels (CL-458): its units drawn on the field (PadTargetShown) and its own
	// answers about them: world_labels.gd's w.is_enemy(lead, u) for the pad's leader (CL-423), Briefings.pending_for,
	// Session.lootable and Game.revive_target.
	const AEIUnit* Lead = Cast<AEIUnit>(SeatDirectBody(Leader));
	const auto* Talk = UEIBriefingSubsystem::Get(this);
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		AEIUnit* U = *It;
		if (!PadTargetShown(U)) continue;
		FEISeatLabelUnit L;
		L.Feet = U->FeetLocation();
		L.Name = U->DisplayName;
		L.bAlive = U->IsAlive();
		L.bParty = U->bPlayerUnit;
		// Its player (CL-471): a guest's hero or companion is that guest's; the host's party the host's (0).
		const auto* Session = UEICoopSessionSubsystem::Get(this);
		int64 UnitPlayer = Session ? Session->GuestOwnerOf(U) : -1;
		if (UnitPlayer <= 0 && Session) UnitPlayer = Session->FollowerOwnerOf(U);
		L.Owner = UnitPlayer > 0 ? UnitPlayer : U->bPlayerUnit ? 0 : -1;
		L.bHostile = L.bAlive && FieldEnemyOf(Lead, U);
		L.bTalkable = L.bAlive && Talk && Talk->CanTalkTo(U);
		L.bLootable = !L.bAlive && U->IsLootable() && FieldMayLoot(U->LmpBodyOwner);
		L.bRevivable = !L.bAlive && ReviveTarget(U) != nullptr;
		Out.Add(L);
	}
}

bool AEIPlayerController::SeatLabelFog() const
{
	const auto* Fog = UEIUnitFogSubsystem::Get(this);
	return Fog && Fog->IsActive();
}

bool AEIPlayerController::SeatLabelExitOpen(int32 Exit) const
{
	// Travel's own rule (EILmp::ExitOpen) on the authority's zone.
	const auto* Day = UEIDaylightSubsystem::Get(this);
	return Day && EILmp::ExitOpen(this, Day->Zone, Exit);
}

void AEIHUD::DrawPadWorldLabels(APlayerController* PC)
{
	// WorldLabels._draw: the interface font at a fixed screen size with a 1 px shadow, the cursor beside the name;
	// nothing behind the camera or off screen; overlapping labels lifted (ei::pad::placeLabels).
	WorldLabelTexts.Reset();
	const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(this);
	if (!PC || !Canvas || !Pad || !Pad->bWorldInfo || !Pad->PadPresentation() || !Pad->Field() || !FSlateApplication::IsInitialized()) return;
	TArray<AEIPlayerController::FPadWorldLabel> Entries;
	AEIPlayerController::PadWorldLabels(*PC, Entries);
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float K = FMath::Min(W / 800.0f, H / 600.0f);
	const int32 Px = FMath::Clamp(FMath::RoundToInt(13.0f * K), 11, 22);
	const FSlateFontInfo Ink = EIUIFont::Info(Px);
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const float LineH = float(Measure->GetMaxCharacterHeight(Ink));
	const float Icon = float(Px) * 1.3f, Shadow = FMath::Max(1.0f, FMath::RoundToFloat(K));
	std::vector<ei::pad::LabelBox> Boxes;
	TArray<FVector2D> TextSize;
	for (int32 I = 0; I < Entries.Num(); ++I)
	{
		TextSize.Add(FVector2D::ZeroVector);
		FVector2D At;
		if (Entries[I].Text.IsEmpty() || !PC->ProjectWorldLocationToScreen(Entries[I].At, At)) continue;  // behind the camera
		At.Y -= 4.0f * K;
		const FVector2D S = Measure->Measure(Entries[I].Text, Ink);
		TextSize[I] = S;
		const float Iw = Entries[I].Cursor ? Icon + 2.0f : 0.0f;
		ei::pad::LabelBox B{float(At.X - (S.X + Iw) * 0.5f), float(At.Y - LineH), float(S.X + Iw), LineH,
			float(FVector2D::DistSquared(At, FVector2D(W * 0.5f, H * 0.5f))), I};
		if (B.x + B.w < 0.0f || B.x > W || B.y + B.h < 0.0f || B.y > H) continue;
		Boxes.push_back(B);
	}
	for (const ei::pad::LabelBox& B : ei::pad::placeLabels(Boxes))
	{
		// Godot draws them on a layer under the HUD: one whose middle lies under a HUD panel is covered.
		if (CursorOverHud(B.x + B.w * 0.5f, B.y + B.h * 0.5f, W, H)) continue;
		const AEIPlayerController::FPadWorldLabel& E = Entries[B.index];
		float X = B.x;
		if (E.Cursor)
		{
			int32 Frames = 1;
			if (UTexture2D* Tex = const_cast<UEIGamepadSubsystem*>(Pad)->CursorStrip(ei::cursor::name(ei::cursor::Kind(E.Cursor)), Frames))
				DrawTexture(Tex, X, B.y + B.h - Icon + 2.0f * K, Icon, Icon, 0.0f, 0.0f, 1.0f / FMath::Max(1, Frames), 1.0f);
			X += Icon + 2.0f;
		}
		AddPanelText(E.Text, E.Colour, FVector2f(X, B.y), Ink, Shadow);
		WorldLabelTexts.Add(E.Text);
	}
}
