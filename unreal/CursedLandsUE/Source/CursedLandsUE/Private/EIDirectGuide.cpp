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
#include "EngineUtils.h"
#include "Engine/World.h"

const TCHAR* EILeverKindOf(const FString& Template);

namespace
{
bool DirectShown(const AEIUnit* T)
{
	return T && !T->IsHidden() && !T->bScriptHidden;
}
}

void AEIPlayerController::UpdateDirectFeedback(float DeltaTime)
{
	// _update_feedback is the seats' one guide frame (CL-430, EIControlGuide.cpp), a guest's too; the tick keeps it
	// current without the HUD (the smokes read it).
	FieldControlGuide();
}

bool AEIPlayerController::SeatGuideFollowMarker()
{
	return CameraFollowed() != nullptr;  // the camera pawn's followed unit
}

bool AEIPlayerController::SeatPendingAimOk(AActor* Body, const FVector* Ground)
{
	return CastOn(Cast<AEIUnit>(Body), Ground, true, true);
}

bool AEIPlayerController::SeatDirectHostile(AActor* Body)
{
	// The controlled unit's FieldEnemyOf, which a guest reads from the authority's view for its own (CL-423).
	return FieldEnemyOf(DirectUnit.Get(),Cast<AEIUnit>(Body));
}

AActor* AEIPlayerController::SeatDirectMelee(const EIUnitView::Presentation& Source, const FVector& Direction)
{
	// CL-655: the one reticle preview, over the bodies this seat shows, as a guest's (EIDirectAim::ShownMelee); the
	// strike itself is the authority's DirectMeleeTarget, the same MeleePick. Before: the host previewed with its AI's
	// own copy (another trace and origin).
	return EIDirectAim::ShownMelee(GetWorld(), Source, Direction);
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
	return SeatInteractUnitAt(FieldCrosshairAt, FieldCrosshairSkip, Out);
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
			SeatShownLoot(Loot);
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
	if (!SeatDirectInteractStop()) return;
	bool bOrdered = false;
	// Talking, looting and reviving keep their ordinary approach orders (game.order_on), marks and acknowledgements.
	if (Action.Unit) bOrdered = SeatInteractUnit(Action.Unit, Action.Body.Get());
	// order_on(null, false, null, lever): use_lever for the selection; a village's order_on gives none.
	else if (AEILever* Lever = Action.Lever.Get()) bOrdered = !SeatVillage() && SeatInteractLever(*Lever);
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
	if (FieldDirectControlAllowed() && !SeatDirectWaitNeutral() && SeatSelfCastOk()) SeatDirectCastSelf();
}

bool AEIPlayerController::SeatDirectSource(EIUnitView::Presentation& Out, float& Heading) const
{
	Heading = DirectHeading;
	return EIUnitView::ReadPresentation(DirectUnit.Get(), Out);
}

bool AEIPlayerController::SeatInteractUnitAt(const FVector2D& At, uint64 Skip, FEISeatInteractUnit& Out) const
{
	// FieldCrosshairUnit's host primitive (CL-460): the unit drawn at the point (UnitAtScreen), the skipped leader's unit
	// never picked.
	AEIUnit* Target = UnitAtScreen(At, Skip ? Cast<AEIUnit>(SeatDirectBody(Skip)) : nullptr);
	if (!Target) return false;
	const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	Out.Unit = uint64(Target->GetUniqueID());
	Out.Body = Target;
	Out.Feet = Target->GetActorLocation();
	Out.bAlive = Target->IsAlive();
	Out.bTalkable = Out.bAlive && Talk && Talk->CanTalkTo(Target);  // Briefings.can_talk_to: a village's
	Out.bLootable = Target->IsLootable() && FieldMayLoot(Target->LmpBodyOwner);
	Out.bRevivable = ReviveTarget(Target) != nullptr;
	return true;
}

void AEIPlayerController::SeatShownLoot(TArray<FEISeatInteractUnit>& Out) const
{
	const AEIUnit* U = DirectUnit.Get();
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		if (*It != U && It->IsLootable() && FieldMayLoot(It->LmpBodyOwner) && DirectShown(*It))
		{
			FEISeatInteractUnit& Body = Out.AddDefaulted_GetRef();
			Body.Unit = uint64(It->GetUniqueID());
			Body.Body = *It;
			Body.Feet = It->FeetLocation();
			Body.bLootable = true;
		}
}

bool AEIPlayerController::SeatDirectInteractStop()
{
	StopDirectMove();
	bDirectWaitNeutral = true;
	return true;
}

bool AEIPlayerController::SeatInteractUnit(uint64 Unit, AActor* Body)
{
	AEIUnit* Target = Cast<AEIUnit>(Body);
	if (!Target) return false;
	OrderOn(Target, false, false, false);
	return true;
}

bool AEIPlayerController::SeatInteractLever(AEILever& Lever)
{
	OrderLeverUse(&Lever, false, false);
	return true;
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

bool AEIPlayerController::SeatPendingFriendly() const
{
	return PadPendingFriendly();
}

bool AEIPlayerController::SeatSelfCastOk() const
{
	AEIUnit* Me = DirectUnit.Get();
	return Me && const_cast<AEIPlayerController*>(this)->CastOn(Me, nullptr, true);
}

FEISeatHintTarget AEIPlayerController::SeatDirectHintTarget() const
{
	FEISeatHintTarget Out;
	const FEIDirectInteraction T = FieldDirectInteractionTarget(true);  // the shared target (CL-358), a guest's too
	if (AEIUnit* Unit = Cast<AEIUnit>(T.Body.Get()))
	{
		Out.bUnit = true;
		Out.Name = Unit->DisplayName;
		Out.bAlive = Unit->IsAlive();
		Out.bRevivable = ReviveTarget(Unit) != nullptr;
	}
	Out.Lever = T.Lever.Get();
	Out.bExit = T.Exit >= 0;
	return Out;
}

bool AEIPlayerController::DirectInteractionHint(FString& Text, bool& bEnabled) const
{
	const auto Hint = DirectHint();
	Text = Hint.WithKey(DirectKeyLabel(TEXT("direct_interact")));
	bEnabled = Hint.Enabled;
	return !Text.IsEmpty();
}

void AEIPlayerController::DirectCastSelf()
{
	// cast_self: the selected friendly spell on the hero itself, when it may take it.
	AEIUnit* Me = DirectUnit.Get();
	if (!Me || !MouseLook() || !CastOn(Me, nullptr, true)) return;
	CastOn(Me, nullptr);
	PendingSpell.Reset();
	PendingBelt.Reset();
}

