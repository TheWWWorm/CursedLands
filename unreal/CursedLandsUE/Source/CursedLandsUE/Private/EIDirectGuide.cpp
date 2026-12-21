// DirectControl's reticle feedback and E prompt (direct_control.gd _update_feedback, interaction_hint,
// _interaction_target, _nearby_lever, _nearby_loot; DirectCombat.preview). The port drew a plain white cross and no
// prompt, and E used one line trace: no nearby chest or body, no zone exit.
#include "EIPlayerController.h"
#include "EIControlGuide.h"
#include "EIGamepadRing.h"
#include "EIUnitView.h"
#include "EIBriefings.h"
#include "EIDaylightSubsystem.h"
#include "EIDirectAim.h"
#include "EIFormats_controls.h"
#include "EIFormats_interaction.h"
#include "EILever.h"
#include "EIText.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"

const TCHAR* EILeverKindOf(const FString& Template);

uint64 AEIPlayerController::SeatUnitKey(const AActor* Body) const
{
	return KeyOf(Cast<AEIUnit>(Body));
}

bool AEICampaignViewController::FieldCrosshairUnit(FEISeatInteractUnit& Out) const
{
	// direct_control.gd _interaction_target: target := game.pick_unit(p, u) at the screen's centre with the leader
	// skipped (direct_control.gd:669-673), whatever the pointer, on every peer (CL-460). The host's copy asked its field
	// pointer (UnitUnderCursor: Tab's pointer or a placed one, its driven unit skipped only in mouse look); a guest's
	// asked the centre with its driven entity skipped. The seat shows the unit there (SeatInteractUnitAt).
	int32 W = 0, H = 0;
	GetViewportSize(W, H);
	FieldCrosshairAt = FVector2D(W * 0.5f, H * 0.5f);
	FieldCrosshairSkip = FieldDirectLeader();
	return FieldInteractUnitAt(FieldCrosshairAt, FieldCrosshairSkip, Out);
}

FEIDirectInteraction AEICampaignViewController::FieldDirectInteractionTarget(bool bNearby) const
{
	FEIDirectInteraction Out;
	EIUnitView::Presentation Source;
	float Heading = 0.0f;
	// direct_control.gd _interaction_target: the living leader's (leader()).
	if (!SeatDirectSource(Source, Heading) || !Source.Alive) return Out;
	// The crosshair unit (FieldCrosshairUnit, CL-460) counts when this player may use it: a body to revive or loot,
	// someone to talk to (can_talk_to: a village's).
	FEISeatInteractUnit Cross;
	const bool bCross = FieldCrosshairUnit(Cross);
	const bool bUsable = bCross && (Cross.bAlive ? Cross.bTalkable : (Cross.bRevivable || Cross.bLootable));
	TArray<FEISeatInteractUnit> Loot;
	const EIDirectAim::Interaction Pick = EIDirectAim::InteractionTarget(*this, Source, Heading, SeatVillage(), bNearby,
		bCross ? &Cross.Feet : nullptr, bUsable, [&](TArray<FVector>& Feet) {
			FieldShownLoot(Loot);
			for (const FEISeatInteractUnit& Body : Loot) Feet.Add(Body.Feet);
		});
	const FEISeatInteractUnit* Unit = Pick.Unit == 0 && bCross ? &Cross
		: Pick.Unit > 0 && Loot.IsValidIndex(Pick.Unit - 1) ? &Loot[Pick.Unit - 1] : nullptr;
	if (Unit)
	{
		Out.Unit = Unit->Unit;
		Out.Body = Unit->Body;
	}
	Out.Lever = Pick.Lever;
	Out.Exit = Pick.Exit;
	Out.ExitAt = Pick.ExitAt;
	return Out;
}

void AEICampaignViewController::FieldDirectInteract()
{
	// interact(): attack()'s gate with the stick at neutral; a script holding the leader refuses it (CL-358).
	if (!FieldDirectControlAllowed() || SeatDirectWaitNeutral() || SeatDirectLeaderBlocked()) return;
	// game.pending_spell = "" and _fire = false.
	SeatCancelPendingChoice();
	SeatCancelDirectInput();
	const FEIDirectInteraction Action = FieldDirectInteractionTarget(true);
	if (Action.IsEmpty()) return;
	// stop_move; a held stick must be released before it can cancel the approach or the use (_neutral).
	if (!SeatStopDirectMove(true)) return;
	bDirectWaitNeutral = true;
	bool bOrdered = false;
	// Direct view supplies a target to the same order as the pointer and pad. It never picks behind it.
	if (Action.Unit || Action.Lever.IsValid())
		bOrdered = FieldOrderOn(Action.Unit, Action.Body.Get(), false, false, false, Action.Lever.Get());
	// A move to the exit with its id: the authority arms it from inside, approaches it, or refuses a closed one.
	else if (Action.Exit >= 0) bOrdered = SeatInteractExit(Action.Exit, Action.ExitAt);
	FieldDirectInteracts += bOrdered ? 1 : 0;
}

void AEICampaignViewController::FieldDirectInteractKey()
{
	// handle_input "direct_interact": a picked friendly spell or belt item on the leader (cast_self: attack()'s gate,
	// the stick at neutral, _self_target), else interact().
	if (!SeatPendingFriendly())
	{
		FieldDirectInteract();
		return;
	}
	if (FieldDirectControlAllowed() && !SeatDirectWaitNeutral() && SeatSelfCastOk()) FieldAimPending(SeatDirectHeld(), nullptr);
}

bool AEICampaignViewController::SeatDirectSource(EIUnitView::Presentation& Out, float& Heading) const
{
	Heading = DirectHeading;
	return EIUnitView::ReadPresentation(SeatDirectHeldBody(), Out);
}

void AEICampaignViewController::FieldShownLoot(TArray<FEISeatInteractUnit>& Out) const
{
	// _nearby_loot uses the same visibility and loot rights as a pad or crosshair. The prompt follows the
	// drawn body's feet, including interpolation, and disappears as soon as the body goes into fog.
	TArray<FEISeatUnitRef> Units;
	SeatUnits(Units);
	for (const FEISeatUnitRef& Ref : Units)
	{
		if (Ref.bAlive) continue;
		const uint64 Key = Ref.Key;
		FEISeatUnit U;
		if (!SeatUnit(Key, U) || !U.bShown || !FieldUnitLootable(U)) continue;
		EIUnitView::Presentation Seen;
		if (!EIUnitView::ReadPresentation(U.Body, Seen) || !Seen.Visible) continue;
		FEISeatInteractUnit& Loot = Out.AddDefaulted_GetRef();
		Loot.Unit = Key;
		Loot.Body = U.Body;
		Loot.Feet = Seen.Feet;
		Loot.bLootable = true;
	}
}

FString FEIDirectHint::WithKey(const FString& Key) const
{
	return Verb.IsEmpty() ? FString() : Key + TEXT(": ") + Verb + (Title.IsEmpty() ? FString() : TEXT(" — ") + Title);
}

FEIDirectHint FEIDirectHint::Unit(const FString& Name, bool Alive, bool Revivable)
{
	const char* Verb = ei::controlguide::verb(ei::controlguide::Target::Unit, Revivable, !Alive, false);
	return {EIText::T(UTF8_TO_TCHAR(Verb)), EIGamepadRing::TargetName(Name, Alive)};
}

FEIDirectHint FEIDirectHint::Object(const AEILever* Lever, bool Exit)
{
	if (!Lever) return Exit ? FEIDirectHint{EIText::T(TEXT("Exit")), {}} : FEIDirectHint{};
	const FString Kind = EILeverKindOf(Lever->Template);
	const bool Loot = Kind == TEXT("Skeleton") || Kind == TEXT("Remains");
	return {EIText::T(UTF8_TO_TCHAR(ei::controlguide::verb(ei::controlguide::Target::Lever, false, false, Loot))), EIText::T(*Kind)};
}

FEIDirectHint AEIPlayerController::DirectHint() const
{
	return FieldDirectHint();  // the shared hint (EIFieldSeat.cpp), also the guest's
}

bool AEIPlayerController::DirectInteractionHint(FString& Text, bool& bEnabled) const
{
	const auto Hint = DirectHint();
	Text = Hint.WithKey(DirectKeyLabel(TEXT("direct_interact")));
	bEnabled = Hint.Enabled;
	return !Text.IsEmpty();
}

