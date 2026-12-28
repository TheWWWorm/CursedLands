// Remake option "revive" (game/revive.gd Revive, GameUnit.rise,
// ui/revive_overlay.gd ReviveOverlay; on by default, UEIGameplaySettings::
// Revive): a selected living hero or companion clicked onto a fallen party
// member walks to the body, holds the use clip over it for 5 s and the body
// gets up with 1 health. The original has no way back for a dead party member
// in single player.
#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "EIAudioSubsystem.h"
#include "EIMods.h"
#include "EIFigureComponent.h"
#include "EIFormats_camp.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIHUD.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFormats_progression.h"
#include "EIFormats_revive.h"
#include "EIUnitView.h"
#include "EICoopReplica.h"
#include "Engine/Canvas.h"
#include "Engine/DamageEvents.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/Paths.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Sight.h"
#include "Rendering/SlateRenderer.h"
#include "TimerManager.h"
#include "UnrealClient.h"

void AEIUnit::Rise(float Total)
{
	RiseWithHealth(Total);
}

void AEIUnit::Respawn()
{
	RiseWithHealth({});
}

void AEIUnit::RiseWithHealth(TOptional<float> Total)
{
	if (IsAlive())
	{
		return;
	}
	bDead = false;
	CastHoldAt = -1.0f;  // AUD-6e3f4fe: no cast hold carries into the get-up clip
	CastHoldLeft = 0.0f;
	GetWorldTimerManager().ClearTimer(PoolTimer);
	// rise: the effects go, the maximum follows, then every part not missing
	// is whole again at one fraction so that the body holds `Total`.
	Buffs.clear();
	BuffShown.Reset();
	RefreshBuffs();
	const float Health = Total.Get(Stats.MaxHP);
	if (!Total.IsSet()) Mana = Stats.MaxMana;
	HP = RiseBody(Body, Stats.MaxHP, Health);
	if (Figure)
	{
		Figure->SetSevered(ei::play::severedMask(Body), false, FVector::ZeroVector);
	}
	RefreshSpeeds();
	GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
	{
		AI->OnRisen();
	}
	// The getting-up clip (_cross_clip(ST_LIE, ST_NEUTRAL)); without one the
	// standing clips take over.
	StartActionLock(0.0f);
	LastRiseClip.Reset();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (Data && Figure)
	{
		const uint32 WeaponBit = ei::gear::weaponBit(TCHAR_TO_UTF8(*Figure->WeaponType()));
		const FString Clip = Data->PickClipCode(Figure->Template(), ei::anim::crossCode(ei::anim::ST_LIE, ei::anim::ST_NEUTRAL, WeaponBit));
		if (!Clip.IsEmpty() && Figure->Play(Clip, 1.0f, 0.1f, true))
		{
			StartActionLock(Figure->ClipLength());
			LastRiseClip = Clip;
		}
	}
	++Rises;
	RisenAt = GetWorld()->GetTimeSeconds();
	RiseHp = HP;
	RiseFraction = !Body.empty && Body.parts[1].max > 0.0f ? Body.parts[1].cur / Body.parts[1].max : 1.0f;  // the torso's
	// Revive.finish: a companion is the party's again (adeadn<N> back to 0).
	if (MercNumber >= 0)
	{
		if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
		{
			Script->SetVar("adeadn" + std::to_string(MercNumber), 0.0f);
		}
	}
}

void AEIUnitAI::OnRisen()
{
	State = EState::Idle;
	Target.Reset();
	LootTarget.Reset();
	UseTarget.Reset();
	bStealing = false;
	bReviving = false;
	ImpactIn = -1.0f;
	// PAR-ac90f82: GameUnit.rise drops every order (orders.clear(), order = {}), the follow order with them: the risen
	// unit stands where it got up until the player orders it. Before, a follower went straight back after its leader
	// at 1 HP (and into the leader's fight).
	PartyLeader.Reset();
	bFollowAction = false;
	bFollowMove = false;
	// CL-150: the risen unit starts with a fresh mind (the revive is the remake's; the original has no way back): it
	// knows again only what it sees. Kept, the Horror noticed before the fall sent revived attack-mode heroes
	// straight back at it from any distance.
	ForgetNoticed();
	// EnterDeath took the unit off the sight sense: the next tick registers it again.
	bSightSource = false;
	GetPerceptionComponent()->SetSenseEnabled(UAISense_Sight::StaticClass(), true);
}

// _cross_clip: the model's crossing clip between two ADB pose states with its weapon, empty when it has none.
FString AEIUnitAI::KneelCrossClip(const AEIUnit* U, uint32 From, uint32 To)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(U);
	if (!Data || !U->Figure) return FString();
	return Data->PickClipCode(U->Figure->Template(), ei::anim::crossCode(From, To, ei::gear::weaponBit(TCHAR_TO_UTF8(*U->Figure->WeaponType()))));
}

bool AEIUnit::CanHelpUp(const AEIUnit* Fallen) const
{
	// Recheck the two records throughout approach and use. Party membership can change during the hold.
	return IsValid(Fallen) && Fallen->GetWorld() == GetWorld()
		&& ei::progression::revivable(!Fallen->IsAlive(), UEIGameplaySettings::FieldReviveAllowed(this), EIUnitView::PartyHero(*Fallen))
		&& ei::progression::canHelp(IsAlive(), !IsHidden() && !bScriptHidden, EIUnitView::PartyHero(*this), Fallen == this);
}

bool AEIUnitAI::OrderRevive(AEIUnit* Body, bool bRun)
{
	bOrderFailed = false;  // unit.gd order(): a new order (AUD-5db09b1)
	AEIUnit* U = Unit();
	if (State == EState::Dead || !U || !U->CanHelpUp(Body))
	{
		return false;
	}
	PartyLeader.Reset();
	bFollowMove = false;
	if (State == EState::Looting && bReviving && LootTarget.Get() == Body)
	{
		// The same order again (a click, then the double-click's second): Revive.order stands a low helper as well.
		if (LootPhase == 0) AEIPlayerController::DoubleStand(U, bRun, Body->GetActorLocation(), FMath::Max(30.0f, LootReachTo(Body) - 10.0f));
		U->bRunning |= bRun;
		return true;
	}
	StopWalkForInteraction();
	++ReviveOrders;
	State = EState::Looting;
	bStealing = false;
	bReviving = true;
	UseTarget.Reset();
	Glances.Reset();
	Target.Reset();
	ImpactIn = -1.0f;
	LootTarget = Body;
	LootPhase = 0;
	ReviveAt = Body->GetActorLocation();
	ReviveHeld = 0.0f;
	ReviveCrossFrom = -1;
	// Revive.order: the follow approach to just inside the reach, at least 0.3 m; a double-click stands a low helper
	// that is out of reach first (Session._double_stand), then runs (AUD-343a34e).
	const float Stop = FMath::Max(30.0f, LootReachTo(Body) - 10.0f);
	AEIPlayerController::DoubleStand(U, bRun, Body->GetActorLocation(), Stop);
	U->bRunning = U->OrderRuns(bRun);
	if (FVector::Dist2D(U->GetActorLocation(), Body->GetActorLocation()) <= Stop)
	{
		LootPhase = 1;
		return true;
	}
	// OnMoveCompleted may already have rejected the approach before MoveToLocation returns.
	const auto Result = MoveToLocation(Body->GetActorLocation(), Stop, false, true, true, true, nullptr, true);
	return Result != EPathFollowingRequestResult::Failed && State == EState::Looting && bReviving && LootTarget.Get() == Body;
}

float AEIUnitAI::ReviveProgress() const
{
	return State == EState::Looting && bReviving && LootPhase == 3
		? float(ei::play::reviveStep(ReviveHeld, ReviveSeconds)) / float(ei::play::ReviveSteps) : -1.0f;
}

void AEIUnitAI::ReviveTick(float DeltaSeconds)
{
	AEIUnit* U = Unit();
	AEIUnit* Body = LootTarget.Get();
	// Revive.begin's check: still a body, the option on, not moved away.
	if (!U || !U->CanHelpUp(Body)
		|| FVector::Dist2D(Body->GetActorLocation(), ReviveAt) > ei::play::ReviveMoved * 100.0f)
	{
		RevivesStopped += LootPhase == 3 ? 1 : 0;
		State = EState::Idle;
		bReviving = false;
		LootTarget.Reset();
		return;
	}
	if (LootPhase == 1)
	{
		const FVector To = Body->GetActorLocation() - U->GetActorLocation();
		FRotator R = U->GetActorRotation();
		R.Yaw = FMath::FixedTurn(R.Yaw, To.Rotation().Yaw, U->TurnRate * DeltaSeconds);
		U->SetActorRotation(R);
		if (To.Size2D() > 1.0f && FMath::Abs(FMath::FindDeltaAngleDegrees(R.Yaw, To.Rotation().Yaw)) > 0.5f)
		{
			return;
		}
		// Revive.begin: the hold's length, through a formula mod's revival_seconds.
		ReviveSeconds = EIMods::Capability("revival.seconds");
		if (EIMods::HasFormula("revival_seconds")
			&& !EIMods::Formula(U, "revival_seconds", ReviveSeconds, {{"helper_intelligence", U->Stats.Intel}, {"target_max_health", Body->Stats.MaxHP}}))
		{
			State = EState::Idle;
			bReviving = false;
			LootTarget.Reset();
			return;
		}
		// unit.gd _do_use: a helper not kneeling crosses into the kneeling pose first; the hold starts after it.
		ReviveCrossFrom = -1;
		if (ei::revive::kneelCross(U->Stance == ei::play::StanceKneel, !U->PickActionClip(TEXT("science")).IsEmpty()))
		{
			const uint32 From = U->PoseState();
			ReviveCrossFrom = int64(From);
			if (U->PlayPickedAction(KneelCrossClip(U, From, ei::anim::ST_WARRY), TEXT("cross")) > 0.0f)
			{
				LootPhase = 4;
				return;
			}
		}
		LootPhase = 4;
	}
	if (LootPhase == 4)
	{
		// The crossing's lock (_anim_lock) runs out before the hold begins.
		if (U->InAction())
		{
			return;
		}
		// The use action's science clip (AC_SPECIAL modifier 21), held.
		const float Len = U->PlayAction(TEXT("science"));
		ReviveClipLeft = Len > 0.0f ? Len : 1e9f;
		ReviveHeld = 0.0f;
		LootPhase = 3;
		return;
	}
	if (LootPhase == 3)
	{
		ReviveHeld += DeltaSeconds;
		if ((ReviveClipLeft -= DeltaSeconds) <= 0.0f)
		{
			// _keep_clip: the clip plays again until the work is done.
			const float Len = U->PlayAction(TEXT("science"));
			ReviveClipLeft = Len > 0.0f ? Len : 1e9f;
		}
		if (ReviveHeld >= ReviveSeconds)
		{
			LastReviveWork = ReviveHeld;
			// Include XP earned while downed before the formula reads the maximum.
			Body->RefreshExperiencePools();
			// Revive.finish: a formula mod's revival_health, at most the body's maximum.
			if (EIMods::HasFormula("revival_health"))
			{
				float Health = EIMods::Capability("revival.health");
				if (!EIMods::Formula(U, "revival_health", Health, {{"target_max_health", Body->Stats.MaxHP}}))
				{
					State = EState::Idle;
					bReviving = false;
					LootTarget.Reset();
					return;
				}
				Body->Rise(FMath::Min(Health, Body->Stats.MaxHP));
			}
			else Body->Rise(EIMods::Capability("revival.health"));
			++RevivesDone;
			State = EState::Idle;
			bReviving = false;
			LootTarget.Reset();
			U->bRunning = false;
			// The cross back to the pose the helper knelt from.
			if (ReviveCrossFrom >= 0)
			{
				U->PlayPickedAction(KneelCrossClip(U, ei::anim::ST_WARRY, uint32(ReviveCrossFrom)), TEXT("cross"));
				ReviveCrossFrom = -1;
			}
		}
	}
}

AEIUnit* AEIPlayerController::ReviveTarget(AEIUnit* Unit) const
{
	return SelectedReviver(Unit) ? Unit : nullptr;
}

namespace
{
// Game.revive_target and Revive.order (CL-330). Keep selection order for ties. Only the source
// of the rows differs between a local selection, a published one and a submitted order.
template <class Member, class Read>
uint64 BestReviver(const ei::revive::Unit& Body, bool bEnabled, const TArray<Member>& Selection, Read ReadUnit)
{
	std::vector<ei::revive::Unit> Helpers;
	Helpers.reserve(Selection.Num());
	for (const auto& Entry : Selection) Helpers.push_back(ReadUnit(Entry));
	const int Index = ei::revive::helper(Body, bEnabled, Helpers);
	return Index >= 0 ? Helpers[Index].id : 0;
}
}

bool AEICampaignViewController::SeatReviveEnabled() const
{
	return UEIGameplaySettings::FieldReviveAllowed(this);
}

ei::revive::Unit AEICampaignViewController::FieldReviveUnit(uint64 Key, const ei::coophud::Context& Context) const
{
	// The click and cursor use the same actor, world and order record. A render
	// hide can precede the next published row, so also require the body on screen.
	const auto Ref = SeatUnitRef(Key);
	if (!Key || Ref.Key != Key || !Ref.bShown) return {};
	ei::unitview::Record Local;
	const auto* View = Ref.View ? Ref.View : SeatMemberView(Key, Local, EEISeatView::Orders);
	if (!View || View->identity.entity != Key) return {};
	ei::revive::Unit Row;
	Row.id = Key;
	Row.alive = View->alive;
	Row.visible = ei::unitview::canInspect(*View, Context.epoch);
	Row.heroRecord = ei::unitview::hasTrait(View->targetTraits, ei::unitview::TargetTrait::PartyHero);
	Row.party = View->party;
	Row.obeys = ei::unitview::canRequest(*View, Context.player, Context.epoch, ei::unitview::Action::Move);
	Row.x = View->feet[0];
	Row.y = View->feet[1];
	return Row;
}

uint64 AEICampaignViewController::FieldReviver(uint64 Body) const
{
	if (!Body) return 0;
	const auto Context = HUDContext();
	// FieldMember in SeatOwnUnitStates already requires an admitted seat in the current world.
	TArray<FEISeatMember> Selection;
	SeatOwnUnitStates(Selection, true);
	if (Selection.IsEmpty()) return 0;
	const auto Fallen = FieldReviveUnit(Body, Context);
	return BestReviver(Fallen, SeatReviveEnabled(), Selection,
		[this, &Context](const FEISeatMember& Member) { return FieldReviveUnit(Member.Unit, Context); });
}

AEIUnit* AEIPlayerController::SelectedReviver(AEIUnit* Unit) const
{
	return UnitByKey(FieldReviver(KeyOf(Unit)));
}

AEIUnit* AEIPlayerController::ReviverFor(AEIUnit* Body, const TArray<TWeakObjectPtr<AEIUnit>>& Selection,
	int64 CommandOwner) const
{
	if (!IsValid(Body) || Body->GetWorld() != GetWorld()) return nullptr;
	auto Context = HUDContext();
	Context.player = CommandOwner;
	const auto Fallen = FieldReviveUnit(KeyOf(Body), Context);
	return UnitByKey(BestReviver(Fallen, SeatReviveEnabled(), Selection,
		[this, &Context](const TWeakObjectPtr<AEIUnit>& Member)
		{
			return FieldReviveUnit(KeyOf(Member.Get()), Context);
		}));
}

bool AEIPlayerController::StartRevive(AEIUnit* Best, AEIUnit* Body, bool bRun)
{
	AEIUnitAI* AI = IsValid(Best) ? Cast<AEIUnitAI>(Best->GetController()) : nullptr;
	if (!AI || !AI->OrderRevive(Body, bRun)) return false;
	UEIAudioSubsystem::Ack(Best, ei::acks::USE_OBJECT);  // Game's order acks: "revive" is USE_OBJECT
	return true;
}

bool AEIPlayerController::OrderRevive(AEIUnit* Body, bool bRun)
{
	if (!StartRevive(SelectedReviver(Body), Body, bRun)) return false;
	OrderPoint = Body->GetActorLocation();
	OrderTime = GetWorld()->GetRealTimeSeconds();
	++RevivesOrdered;
	return true;
}

float EIUnitView::Presentation::ReviveProgress() const
{
	if (const auto* Replica = Cast<AEICoopReplica>(Actor)) return Replica->ReviveProgress;
	const auto* Unit = Cast<AEIUnit>(Actor);
	const auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
	return AI ? AI->ReviveProgress() : -1.0f;
}

FString EIUnitView::RevivePrompt(const FString& Name)
{
	return EIText::T(TEXT("Help %s up")).Replace(TEXT("%s"), *Name);
}

FString EIUnitView::RevivePrompt(const ei::unitview::Record& View, const UObject* Context)
{
	return RevivePrompt(LocalizedName(View, Context));
}

void AEIHUD::DrawReviveOverlay(APlayerController* PC)
{
	ReviveLabel.Reset();
	ReviveBars = 0;
	const auto* Seat = Cast<AEICampaignViewController>(PC);
	if (!Canvas || !Seat || !Seat->SeatReviveEnabled()) return;
	const float K = float(Canvas->ClipY) / 600.0f;
	const auto Bar = [&](const FVector& Feet, float F)
	{
		FVector2D C;
		if (F < 0.0f || !PC->ProjectWorldLocationToScreen(Feet + FVector(0.0f, 0.0f, 180.0f), C)) return;
		const float W = 40.0f * K, H = 5.0f * K, X = float(C.X) - W * 0.5f, Y = float(C.Y) - H;
		DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.75f), X - 1.0f, Y - 1.0f, W + 2.0f, H + 2.0f);
		DrawRect(EIUIFont::TextColor, X, Y, W * F, H);
		++ReviveBars;
	};
	EIUnitView::ForEachPresentation(*GetWorld(), [&](const EIUnitView::Presentation& Shown)
	{
		if (Shown.Visible && IsValid(Shown.Actor)) Bar(Shown.Feet, Shown.ReviveProgress());
	});
	ReviveBarsMax = FMath::Max(ReviveBarsMax, ReviveBars);

	float MX = 0.0f, MY = 0.0f;
	if (!Seat->FieldPointerAt(MX, MY)) return;
	const uint64 Key = Seat->FieldPointerUnit();
	FEISeatUnit Target;
	if (!Key || !Seat->SeatUnit(Key, Target) || !Seat->FieldUnitRevivable(Target)) return;
	ReviveLabel = EIUnitView::RevivePrompt(Target.Name);
	const int32 Size = ei::camp::fontPx(1, K);
	const FSlateFontInfo Font = EIUIFont::Info(Size);
	const float W = FSlateApplication::IsInitialized()
		? float(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(ReviveLabel, Font).X) : float(ReviveLabel.Len() * Size) * 0.5f;
	AddPanelText(ReviveLabel, EIUIFont::TextColor, FVector2f(MX - 125.0f * K + (250.0f * K - W) * 0.5f, MY - 20.0f * K), Font,
		FMath::Max(1.0f, FMath::RoundToFloat(K)));
}

// -EIPlayRevive (a party of at least two, e.g. bz1g with merc-snippet.txt):
// party member 1 is put 1.5 m to the hero's right and killed at 40 % (run
// with -EIPlayStill: the party's own 40 % move would carry the camera off), the hero selected and the pointer put on
// the body at 45 % (a -revive-hover.png at 47 %), the revive ordered through
// the click's path at 50 %, a -revive-progress.png once the bar is half full.
void AEIPlayGameMode::ReviveSmoke()
{
	static const bool bRevive = FParse::Param(FCommandLine::Get(), TEXT("EIPlayRevive"));
	AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	if (!bRevive || !Hud || ReviveSmokeStep >= 5)
	{
		return;
	}
	const float Steps[4] = {0.4f, 0.45f, 0.47f, 0.5f};
	if (ReviveSmokeStep < 4 && Elapsed < PlaySeconds * Steps[ReviveSmokeStep])
	{
		return;
	}
	const FString Base = FPaths::GetBaseFilename(PlayLog, false);
	AEIUnit* Victim = ReviveVictim.Get();
	// The pointer stays on the body while the camera moves.
	if (Victim && ReviveSmokeStep >= 1 && ReviveSmokeStep <= 3)
	{
		FVector2D S;
		if (PC->ProjectWorldLocationToScreen(Victim->GetActorLocation(), S))
		{
			PC->PlaceCursor(int32(S.X), int32(S.Y));
		}
	}
	switch (ReviveSmokeStep)
	{
	case 0:
		if (Party.Num() < 2 || !Party[1])
		{
			ReviveSmokeStep = 5;
			return;
		}
		ReviveVictim = Party[1];
		// Beside the hero (bz1g's merc1 stands behind the camp's closed gate).
		if (Party[0])
		{
			Party[1]->SetActorLocation(Party[0]->GetActorLocation() + Party[0]->GetActorRightVector() * 150.0f, false, nullptr, ETeleportType::TeleportPhysics);
		}
		Party[1]->Kill(ei::anim::BlowSide::Front);
		break;
	case 1:
		PC->SelectMember(0);
		break;
	case 2:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-revive-hover.png"), true, false);
		break;
	case 3:
		ReviveHoverSeen = Hud->ReviveLabel;
		bReviveOrdered = Victim && PC->OrderRevive(Victim, false);
		ReviveOrderedAt = GetWorld()->GetTimeSeconds();
		break;
	default:
		// The shot once a bar is half full.
		for (AEIUnit* U : Party)
		{
			const AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			if (AI && AI->ReviveProgress() >= 0.5f)
			{
				FScreenshotRequest::RequestScreenshot(Base + TEXT("-revive-progress.png"), true, false);
				bReviveProgressShot = true;
				++ReviveSmokeStep;
			}
		}
		return;
	}
	++ReviveSmokeStep;
}

void AEIPlayGameMode::ReviveFields(FJsonObject& J) const
{
	J.SetNumberField(TEXT("revive_option"), UEIGameplaySettings::ReviveNow());
	J.SetNumberField(TEXT("revive_smoke_steps"), ReviveSmokeStep);
	J.SetStringField(TEXT("revive_hover"), ReviveHoverSeen);
	J.SetBoolField(TEXT("revive_ordered"), bReviveOrdered);
	J.SetBoolField(TEXT("revive_progress_shot"), bReviveProgressShot);
	const AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	const AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	J.SetNumberField(TEXT("revive_click_orders"), PC ? PC->RevivesOrdered : 0);
	if (PC)
	{
		AEIUnit* Hovered = PC->HoveredUnit();
		J.SetStringField(TEXT("revive_hovered"), Hovered ? Hovered->DisplayName : FString());
		J.SetBoolField(TEXT("revive_target_now"), ReviveVictim.IsValid() && PC->ReviveTarget(ReviveVictim.Get()) != nullptr);
		J.SetNumberField(TEXT("revive_party_list"), PC->PartyUnits().Num());
		J.SetNumberField(TEXT("revive_selected"), PC->Selection().Num());
	}
	if (!Party.IsEmpty() && Party[0] && ReviveVictim.IsValid())
	{
		const AEIUnitAI* AI = Cast<AEIUnitAI>(Party[0]->GetController());
		J.SetStringField(TEXT("revive_helper"), FString::Printf(TEXT("%s phase %d dist %.2f reach %.2f"), AI ? *AI->StateName() : TEXT("-"),
			AI ? AI->RevivePhase() : -1, FVector::Dist2D(Party[0]->GetActorLocation(), ReviveVictim->GetActorLocation()) / 100.0f,
			AI ? AI->ReviveReach(ReviveVictim.Get()) / 100.0f : 0.0f));
		J.SetNumberField(TEXT("revive_work_seconds"), AI ? AI->LastReviveWork : -1.0f);
	}
	J.SetNumberField(TEXT("revive_bars_max"), Hud ? Hud->ReviveBarsMax : 0);
	int32 Orders = 0, Done = 0, Stopped = 0;
	for (const AEIUnit* U : Party)
	{
		if (const AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
		{
			Orders += AI->ReviveOrders;
			Done += AI->RevivesDone;
			Stopped += AI->RevivesStopped;
		}
	}
	J.SetNumberField(TEXT("revive_orders"), Orders);
	J.SetNumberField(TEXT("revive_done"), Done);
	J.SetNumberField(TEXT("revive_stopped"), Stopped);
	if (const AEIUnit* V = ReviveVictim.Get())
	{
		TArray<FString> Parts;
		for (const ei::play::BodyPart& P : V->Body.parts)
		{
			Parts.Add(FString::Printf(TEXT("%d:%.4f"), P.state, P.max > 0.0f ? P.cur / P.max : 0.0f));
		}
		J.SetStringField(TEXT("revive_victim"), V->DisplayName);
		J.SetBoolField(TEXT("revive_victim_alive"), V->IsAlive());
		J.SetNumberField(TEXT("revive_victim_hp"), V->HP);
		J.SetStringField(TEXT("revive_victim_parts"), FString::Join(Parts, TEXT(" ")));
		float Lethal = 0.0f;
		TArray<FString> Each;
		for (const ei::play::BodyPart& P : V->Body.parts)
		{
			Lethal += P.state > 0 ? P.lethal : 0.0f;
			Each.Add(FString::Printf(TEXT("%.3f/%.2f"), P.lethal, P.max));
		}
		J.SetStringField(TEXT("revive_victim_body"), FString::Printf(TEXT("max %.3f lethal %.4f [%s]"), V->Body.maxHp, Lethal, *FString::Join(Each, TEXT(" "))));
		J.SetNumberField(TEXT("revive_rises"), V->Rises);
		J.SetNumberField(TEXT("revive_rise_hp"), V->RiseHp);
		J.SetNumberField(TEXT("revive_rise_fraction"), V->RiseFraction);
		J.SetStringField(TEXT("revive_rise_clip"), V->LastRiseClip);
		J.SetNumberField(TEXT("revive_seconds"), V->RisenAt >= 0.0 && ReviveOrderedAt >= 0.0 ? V->RisenAt - ReviveOrderedAt : -1.0);
		if (V->MercNumber >= 0)
		{
			if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
			{
				J.SetNumberField(TEXT("revive_adeadn"), Script->Var("adeadn" + std::to_string(V->MercNumber)));
			}
		}
	}
}
