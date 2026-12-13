#include "EICoopCommandFacade.h"
// The player's click rules and what follows from them, as the remake: Game.order_on,
// _forced_click, pick_lever and _spell_shortcut (game/game.gd), Session._arm_exit,
// _check_exits, _lever_unit and village_move_limit (game/session.gd). The decisions
// are ei::controls (EIFormats_controls.h); this is their Unreal side.
#include "EIPlayerController.h"
#include "EIHostilitySubsystem.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "EIDeathNotice.h"
#include "EIShaderWarmup.h"
#include "EIFieldInput.h"
#include "EITouchActions.h"
#include "InputKeyEventArgs.h"
#include "EIGamepadSubsystem.h"
#include "EILmp.h"

#include "Dom/JsonObject.h"
#include "EIArenaGameMode.h"
#include "EIAudioSubsystem.h"
#include "EIBriefings.h"
#include "EICameraPawn.h"
#include "EICamp.h"
#include "EICampaignSubsystem.h"
#include "EICoopGameMode.h"
#include "EIDialogBox.h"
#include "EIDaylightSubsystem.h"
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIFormats_hud.h"
#include "EIFormats_marks.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EILever.h"
#include "EILoadingScreen.h"
#include "EIMessageBox.h"
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EIOrderMarks.h"
#include "EICoopSessionSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIScriptSubsystem.h"
#include "EISideQuestsPanel.h"
#include "EIText.h"
#include "EITravelMap.h"
#include "EIGridNav.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnrealConvert.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

namespace
{
constexpr double DoubleClickSeconds = 0.5;
constexpr float ExitCheckSeconds = 0.25f;  // Session._exit_t
}
static ei::controls::Circle VillageMoveLimit(const UObject* Context);

bool AEIPlayerController::HasSelection() const
{
	return FirstSelected() != nullptr;
}

AEIUnit* AEIPlayerController::FirstSelected() const
{
	return FirstOf(Selected);
}

AEIUnit* AEIPlayerController::FirstOf(const TArray<TWeakObjectPtr<AEIUnit>>& Units)
{
	// game.gd selected[0] (_keep_selection drops the dead and the departed): the first entry still valid.
	for (const TWeakObjectPtr<AEIUnit>& U : Units)
	{
		if (U.IsValid())
		{
			return U.Get();
		}
	}
	return nullptr;
}

bool AEIPlayerController::ClickIsDouble()
{
    return FieldGesture.doubleClick(FPlatformTime::Seconds());
}

bool AEIPlayerController::CommandAllowed(ei::controls::Command Command, int32 Gait, bool bSwarm) const
{
	return ei::controls::commandAllowed(UEIBriefingSubsystem::IsVillage(this), Command, Gait, bSwarm);
}

// FieldScreenUp's host primitives (CL-329; the list itself is every seat's). The zone objectives and the death notice
// had not been on the host's list; a guest's had them.
bool AEIPlayerController::SeatObjectivesUp() const
{
	const AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return Mode && (Mode->bObjectivesPending || Mode->IsObjectivesOpen());
}

bool AEIPlayerController::SeatNoticeUp() const
{
	const AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return Mode && Mode->DeathNoticeUp();
}

bool AEIPlayerController::SeatMapUp() const
{
	const AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return Mode && Mode->TravelMap && Mode->TravelMap->IsOpen();
}

bool AEIPlayerController::SeatEndingUp() const
{
	const AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return Mode && !Mode->EndingStage.IsEmpty();
}

bool AEIPlayerController::SeatGameOverUp() const
{
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	return Mode && Mode->GameOverBlocksField();
}

bool AEIPlayerController::PanelOverField() const
{
	// GameHUD._panel_open.
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	const UEICampSubsystem* Camp = UEICampSubsystem::Get(this);
	const AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	const SEISideQuests* Offers = EISideQuests::Find(GetWorld());  // a query makes no panel (AUD-f0420a9)
	return (Camp && Camp->IsOpen()) || (Hud && Hud->IsJournalOpen()) || (Offers && Offers->IsUp())
		|| (Mode && (Mode->GameOverBlocksField() || Mode->IsObjectivesOpen()));
}

// ---------------------------------------------------------------- clicks

void AEIPlayerController::DoubleStand(AEIUnit* Unit, bool bRun, const FVector& At, float ReachCm)
{
	if (Unit && ei::controls::doubleStands(bRun, Unit->Stance == ei::play::StanceStand, float(FVector::Dist2D(Unit->GetActorLocation(), At)), ReachCm))
	{
		Unit->SetStance(ei::play::StanceStand);
	}
}

bool EICoopCommand::CanFollow(const AEIUnit* Unit, const AEIUnit* Leader)
{
	// PAR-f32faf8: Unit == Leader is game.exe's Follow sent to the clicked unit of the selection (ei-rebuild ui_battle
	// PendingAction::Follow: every selected member; CommandFollow 0x5d3de0 releases a unit's own leader when it is told to
	// follow itself), so a hero following B, selected with B and Follow clicked on it, stops following B.
	return Unit && Unit->IsAlive() && Leader && Leader->IsAlive()
		&& Cast<AEIUnitAI>(Unit->GetController()) && AEIPlayerController::Obeys(Unit, "follow");
}

void EICoopCommand::IssueFollow(AEIUnit* Unit, AEIUnit* Leader, bool bFeedback, int64 CommandOwner, AEIPlayerController* Presenter)
{
	if (!CanFollow(Unit, Leader)) return;
	CastChecked<AEIUnitAI>(Unit->GetController())->OrderFollow(Leader, VillageMoveLimit(Unit));
	if (bFeedback && Unit != Leader)
	{
		UEIAudioSubsystem::Ack(Unit, ei::acks::FOLLOW);
		if (Presenter) Presenter->ShowOrderMarks(Unit, Leader->GetActorLocation(), ei::marks::Follow, 200.0f, CommandOwner);
	}
}

void AEIPlayerController::IssueFollowOrder(AEIUnit* Unit, AEIUnit* Leader, bool bFeedback, int64 CommandOwner)
{
	EICoopCommand::IssueFollow(Unit, Leader, bFeedback, CommandOwner, this);
}

void AEIPlayerController::FollowOn(AEIUnit* Clicked)
{
	// Game.cast_on FOLLOW: a living unit; the selected units follow it, and the clicked unit, if selected, drops its own
	// leader (OrderFollow on itself, PAR-f32faf8).
	if (!Clicked || !Clicked->IsAlive())
	{
		return;
	}
	for (const TWeakObjectPtr<AEIUnit>& U : Selected)
	{
		IssueFollowOrder(U.Get(), Clicked, true);
	}
	OrderPoint = Clicked->GetActorLocation();
	OrderTime = GetWorld()->GetRealTimeSeconds();
}

bool AEIPlayerController::StealOrder(AEIUnit* Thief, AEIUnit* Target, bool bDouble)
{
	// Session "steal" (Game.cast_on SCIENCE, AUD-98f78d7) for every player: a living unit not of the players, not the
	// thief, not hidden; the command allowed (no theft in a village); a thief not held by a script; the approach to
	// just inside the reach (a double order stands up first) and the order's acknowledgement.
	AEIUnitAI* AI = Thief ? Cast<AEIUnitAI>(Thief->GetController()) : nullptr;
	if (!AI || !Thief->IsAlive() || !Target || Target == Thief || !Target->IsAlive() || Target->bPlayerUnit || Target->IsHidden()
		|| !Obeys(Thief, "steal") || !ei::controls::commandAllowed(UEIBriefingSubsystem::IsVillage(Thief), ei::controls::Command::Steal)) return false;
	DoubleStand(Thief, bDouble, Target->GetActorLocation(), FMath::Max(30.0f, AI->OrderStealReach(Target) - 10.0f));
	AI->OrderSteal(Target, bDouble);
	UEIAudioSubsystem::Ack(Thief, ei::acks::STEAL);
	return true;
}

bool AEIPlayerController::OrderStealBy(AEIUnit* Thief, AEIUnit* Target, bool bDouble)
{
	// The host's own steal (a click, the pad ring) through the one authority order (ONE-steal).
	if (!StealOrder(Thief, Target, bDouble)) return false;
	OrderPoint = Target->GetActorLocation();
	OrderTime = GetWorld()->GetRealTimeSeconds();
	return true;
}

// FieldScienceOn's host primitives (CL-343): the shared flow decides; the first selected unit steals or uses.
bool AEIPlayerController::SeatScienceVictim(uint64 Unit, const AActor* Body) const
{
	const AEIUnit* U = Cast<AEIUnit>(Body);
	return U && U->IsAlive() && !U->bPlayerUnit;
}
void AEIPlayerController::SeatStealOn(uint64 Unit, AActor* Body, bool bDouble)
{
	if (AEIUnit* First = FirstSelected()) OrderStealBy(First, Cast<AEIUnit>(Body), bDouble);
}
void AEIPlayerController::SeatScienceLever(AEILever& Lever, bool bDouble)
{
	OrderLeverUse(&Lever, bDouble, true);
}

void AEIPlayerController::ForcedClick(ei::controls::Forced Mode, AEIUnit* Clicked, bool bDouble)
{
	// Game.forced_on on every seat (FieldForcedOn, CL-333): the clicked unit as the host has it and the ground under
	// the pointer when the rule may need it.
	FEIForcedTarget On;
	if (Clicked)
	{
		On.Unit = uint64(Clicked->GetUniqueID());
		On.Body = Clicked;
		On.bAlive = Clicked->IsAlive();
		On.Feet = Clicked->GetActorLocation();
	}
	FVector Ground;
	const bool bNeedGround = Mode == ei::controls::Forced::Alt ? !Clicked : !On.bAlive;
	const bool bGround = bNeedGround && GroundUnderCursor(Ground);
	FieldForcedOn(Mode, On, bGround ? &Ground : nullptr, bDouble, HeldAim());
}

void AEIPlayerController::SeatForcedAttack(const FEIForcedTarget& On, bool bRun, int32 Aim)
{
	// FieldForcedOn's host primitive (CL-333): the selection attacks that unit at the part.
	AEIUnit* Clicked = Cast<AEIUnit>(On.Body);
	if (!Clicked) return;
	ApplyTargetSelection(Selected, Clicked, ei::controls::Order::Attack, bRun, Aim, 0);
	OrderPoint = Clicked->GetActorLocation();
	OrderTime = GetWorld()->GetRealTimeSeconds();
}

void AEIPlayerController::SeatClickFacts(uint64 Unit, AActor* Body, ei::controls::Click& C)
{
	AEIUnit* Clicked = Cast<AEIUnit>(Body);
	C = EICoopCommand::UnitClick(this, Clicked, FirstSelected(), 0);
	C.revivable = Clicked && ReviveTarget(Clicked);
}

AEILever* AEIPlayerController::SeatPointerLever()
{
	float X = 0.0f, Y = 0.0f;
	return CursorPosition(X, Y) ? PickLever(X, Y) : nullptr;
}

bool AEIPlayerController::SeatClickOrder(uint64 Unit, AActor* Body, bool bAdd, bool bDouble, const FVector* Ground, AEILever* Lever)
{
	AEIUnit* Clicked = Cast<AEIUnit>(Body);
	return Clicked && ApplyClickOrder(0, nullptr, Selected, Clicked, bAdd, bDouble, Ground, Lever) != ei::controls::Order::None;
}

bool AEIPlayerController::SeatUseLever(AEILever& Lever, bool bRun)
{
	OrderLeverUse(&Lever, bRun, false);
	return true;
}

bool AEIPlayerController::SeatGroundMove(const FVector& To, bool bRun)
{
	OrderMove(To, bRun, true);  // a ground click: tagged as an exit click
	return true;
}

void AEIPlayerController::SeatVillageMove(uint64 Leader, const FVector& Goal, bool bRun)
{
	if (AEIUnit* U = PartyUnitById(Leader))
	{
		TGuardValue<TArray<TWeakObjectPtr<AEIUnit>>> Restore(Selected, {U});
		OrderMove(Goal, bRun, true);
	}
}

bool AEIPlayerController::SeatSelectClicked(uint64 Unit, AActor* Body, bool bAdd)
{
	AEIUnit* Clicked = Cast<AEIUnit>(Body);
	if (!Clicked) return false;
	if (bAdd && Selected.Contains(Clicked))
	{
		Clicked->SetSelected(false);
		Selected.Remove(Clicked);
		return false;
	}
	if (bAdd) AddToSelection(Clicked);
	else SelectOnly(Clicked);
	return true;
}

void AEIPlayerController::SeatSaySelected(uint64 Unit, AActor* Body)
{
	++SelectAcks;
	UEIAudioSubsystem::Ack(Cast<AEIUnit>(Body), ei::acks::SELECTED);
}


void AEIPlayerController::ApplyTargetSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Units, AEIUnit* Clicked,
	ei::controls::Order Order, bool bRun, int32 Aim, int64 CommandOwner)
{
	const bool Loot = Order == ei::controls::Order::Loot;
	for (const auto& U : Units)
	{
		if (!U.IsValid() || !U->IsAlive() || U.Get() == Clicked || !Obeys(U.Get(), Loot ? "loot" : "attack")) continue;
		auto* AI = Cast<AEIUnitAI>(U->GetController());
		if (!AI) continue;
		if (Loot)
		{
			DoubleStand(U.Get(), bRun, Clicked->GetActorLocation(), AI->LootApproachRadius(Clicked));
			AI->OrderLoot(Clicked, bRun);
			UEIAudioSubsystem::Ack(U.Get(), ei::acks::LOOT);
			break;
		}
		const float Reach = IssueAttackOrder(*U.Get(), *AI, *Clicked, Aim, bRun, true, CommandOwner ? nullptr : &BigAttackAcks);
		ShowOrderMarks(U.Get(), Clicked->GetActorLocation(), ei::marks::Attack, Reach, CommandOwner);
	}
}

void AEIPlayerController::OrderOn(AEIUnit* Clicked, bool bAdd, bool bDouble, bool bPointer)
{
	FieldOrderOn(Clicked ? uint64(Clicked->GetUniqueID()) : 0, Clicked, bAdd, bDouble, bPointer);  // every seat's (CL-338)
}

ei::controls::Order AEIPlayerController::ApplyClickOrder(int64 CommandOwner, AEIUnit* Hero, const TArray<TWeakObjectPtr<AEIUnit>>& Selection,
	AEIUnit* Clicked, bool bAdd, bool bDouble, const FVector* Ground, AEILever* Lever)
{
	using ei::controls::Order;
	if (!Clicked) return Order::None;
	UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	auto C = EICoopCommand::UnitClick(this, Clicked, FirstOf(Selection), CommandOwner);
	C.add = bAdd;  // Game.order_on: "not add and revive_target(u)"
	// Revive.order's helper (ONE-revive): a party body and the nearest selected helper. The asker is the seat primitive:
	// the host's own click counts its party even when the world does not list its controller (SelectedReviver).
	AEIUnit* Helper = C.alive ? nullptr : CommandOwner ? ReviverFor(Clicked, Selection) : SelectedReviver(Clicked);
	C.revivable = Helper != nullptr;
	C.lever = !C.village && Lever != nullptr;
	// The host's own click also shows its order point (the cursor's flash, OrderPoint): its seat's presentation.
	const bool bHostSeat = CommandOwner == 0;
	const auto Point = [this, bHostSeat](const FVector& At)
	{
		if (!bHostSeat) return;
		OrderPoint = At;
		OrderTime = GetWorld()->GetRealTimeSeconds();
	};
	const Order Decided = ei::controls::orderOn(C);
	switch (Decided)
	{
	case Order::Revive:
		if (!StartRevive(Helper, Clicked, bDouble)) return Order::None;
		Point(Clicked->GetActorLocation());
		if (bHostSeat) ++RevivesOrdered;
		return Decided;
	case Order::Talk:
		// Transport: the host's list opens here; a guest's goes to that player (Briefings.interact's "topics" event).
		if (!Talk) return Order::None;
		if (bHostSeat) Talk->Interact(Clicked);
		else if (Hero) Talk->InteractFor(CommandOwner, Hero, Clicked);
		return Decided;
	case Order::Loot:
	case Order::Attack:
		ApplyTargetSelection(Selection, Clicked, Decided, bDouble, -1, CommandOwner);
		Point(Clicked->GetActorLocation());
		return Decided;
	case Order::Lever:
		if (!ApplyLeverSelection(Selection, Lever, bDouble, CommandOwner)) return Order::None;
		Point(Lever->GetActorLocation());
		return Decided;
	case Order::Move:
	{
		// The ground under the pointer, else the unit's place (no pointer); running on a double click.
		const FVector Goal = Ground ? *Ground : Clicked->GetActorLocation();
		const int32 Slot = ApplyGroundSelection(Selection, Goal, bDouble, false, {}, CommandOwner);
		if (bHostSeat) NoteMoveOrder(Goal, Slot > 0, false);
		if (Slot > 0) Point(Goal);
		return Slot > 0 ? Decided : Order::None;
	}
	default:
		if (ei::controls::talkClickSounds(C, Decided) && Talk) Talk->TalkClick(CommandOwner, Clicked);  // GH-274, every seat
		return Order::None;
	}
}

// ---------------------------------------------------------------- levers

bool AEIPlayerController::ProjectBox(const FBox& Box, ei::controls::ScreenRect& Out) const
{
	return EIProjectBox(*this, Box, Out);
}

AEILever* AEIPlayerController::PickLever(float X, float Y) const
{
	return EIPickLever(*this, X, Y);
}

bool EIProjectBox(const APlayerController& PC, const FBox& Box, ei::controls::ScreenRect& Out)
{
	if (!Box.IsValid)
	{
		return false;
	}
	bool bAny = false;
	const FVector Min = Box.Min, Max = Box.Max;
	for (int32 I = 0; I < 8; ++I)
	{
		const FVector Corner(I & 1 ? Max.X : Min.X, I & 2 ? Max.Y : Min.Y, I & 4 ? Max.Z : Min.Z);
		FVector2D S;
		if (!PC.ProjectWorldLocationToScreen(Corner, S, false))
		{
			continue;
		}
		if (!bAny)
		{
			Out = {float(S.X), float(S.Y), float(S.X), float(S.Y)};
			bAny = true;
		}
		else
		{
			Out.x0 = FMath::Min(Out.x0, float(S.X));
			Out.y0 = FMath::Min(Out.y0, float(S.Y));
			Out.x1 = FMath::Max(Out.x1, float(S.X));
			Out.y1 = FMath::Max(Out.y1, float(S.Y));
		}
	}
	return bAny;
}

// Lever picks that scanned the levers (AUD-28dd400; the rendered test reads it).
int32 GEIPickLeverScans = 0;

namespace
{
// AUD-28dd400: the cursor, its tooltip and the seat's field checks each scanned every lever and projected its
// sections at the same pointer in one frame. A seat keeps its lever pick for the rest of the frame while the pointer
// and the camera stay the same (Godot's game.gd caches the pick per camera and pointer), as the unit pick does.
struct FLeverPickMemo
{
	uint64 Frame = MAX_uint64;
	float X = 0.0f, Y = 0.0f;
	FMinimalViewInfo View;
	TWeakObjectPtr<AEILever> Lever;
	bool Same(const FMinimalViewInfo& Now, float AtX, float AtY) const
	{
		return Frame == GFrameCounter && X == AtX && Y == AtY && View.Location == Now.Location && View.Rotation == Now.Rotation
			&& View.FOV == Now.FOV && View.OrthoWidth == Now.OrthoWidth && View.AspectRatio == Now.AspectRatio;
	}
};
TMap<FObjectKey, FLeverPickMemo> GLeverPicks;
AEILever* ScanLevers(const APlayerController& PC, float X, float Y);
}

AEILever* EIPickLever(const APlayerController& PC, float X, float Y)
{
	if (!PC.PlayerCameraManager) return ScanLevers(PC, X, Y);
	const FMinimalViewInfo& Now = PC.PlayerCameraManager->GetCameraCacheView();
	FLeverPickMemo& Memo = GLeverPicks.FindOrAdd(FObjectKey(&PC));
	if (Memo.Same(Now, X, Y) && !Memo.Lever.IsStale()) return Memo.Lever.Get();
	AEILever* Picked = ScanLevers(PC, X, Y);
	Memo.Frame = GFrameCounter;
	Memo.X = X;
	Memo.Y = Y;
	Memo.View = Now;
	Memo.Lever = Picked;
	return Picked;
}

namespace
{
AEILever* ScanLevers(const APlayerController& PC, float X, float Y)
{
	++GEIPickLeverScans;
	TArray<AEILever*> Levers;
	std::vector<ei::controls::LeverSight> Sights;
	const FVector Eye = PC.PlayerCameraManager ? PC.PlayerCameraManager->GetCameraLocation() : FVector::ZeroVector;
	for (TActorIterator<AEILever> It(PC.GetWorld()); It; ++It)
	{
		if (!It->IsUsable() || It->IsHidden())
		{
			continue;
		}
		ei::controls::LeverSight Sight;
		// The drawn parts' current bounds, as a creature's: a gate many metres
		// across is hit on its parts, not on an origin under the floor.
		TInlineComponentArray<UProceduralMeshComponent*> Meshes(*It);
		for (const UProceduralMeshComponent* Mesh : Meshes)
		{
			if (!Mesh->IsVisible())
			{
				continue;
			}
			for (int32 I = 0; I < Mesh->GetNumSections(); ++I)
			{
				FProcMeshSection* Section = const_cast<UProceduralMeshComponent*>(Mesh)->GetProcMeshSection(I);
				ei::controls::ScreenRect Rect;
				if (!Section || !EIProjectBox(PC, Section->SectionLocalBox.TransformBy(Mesh->GetComponentTransform()), Rect) || !Rect.has(X, Y))
				{
					continue;
				}
				// screen_rect.h: the depth along the view, clamped at 0 (AUD-4792095).
				const FVector ViewForward = PC.PlayerCameraManager ? PC.PlayerCameraManager->GetCameraRotation().Vector() : FVector::ForwardVector;
				const FVector PartAt = Section->SectionLocalBox.TransformBy(Mesh->GetComponentTransform()).GetCenter();
				const float Depth = FMath::Max(0.0f, float(FVector::DotProduct(PartAt - Eye, ViewForward)));
				if (!Sight.inRect || Depth < Sight.depth)
				{
					Sight.inRect = true;
					Sight.depth = Depth;
				}
			}
		}
		FVector2D Origin;
		if (PC.ProjectWorldLocationToScreen(It->GetActorLocation() + FVector(0.0, 0.0, 60.0), Origin, false))
		{
			Sight.inFront = true;
			Sight.originPixels = float(FVector2D::Distance(Origin, FVector2D(X, Y)));
		}
		Levers.Add(*It);
		Sights.push_back(Sight);
	}
	const int32 Best = ei::controls::pickLever(Sights);
	return Best >= 0 ? Levers[Best] : nullptr;
}
}

// The key: each quest item's script id in the party bag.
std::vector<int> EILeverQuestIds(const ei::Database* Db, const TMap<FString, int32>& Bag)
{
	std::vector<int> Ids;
	if (Db)
	{
		for (const TPair<FString, int32>& Item : Bag)
		{
			if (const ei::DbRow* Row = Db->find("quest_items", TCHAR_TO_UTF8(*Item.Key)))
			{
				Ids.push_back(int(ei::Database::number(*Row, "script_id")));
			}
		}
	}
	return Ids;
}

std::vector<int> EICampaignLeverQuestIds(const UObject* Context)
{
	// CL-393: the session's campaign bag while it hosts; otherwise (and while the host's purse stands) the game state's.
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(Context);
	const TMap<FString, int32>* Bag = Session ? Session->CampaignBagNow() : nullptr;
	if (!Bag)
	{
		const UWorld* World = Context ? Context->GetWorld() : nullptr;
		const AEIPlayGameState* State = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
		Bag = State ? &State->Bag : nullptr;
	}
	return Bag ? EILeverQuestIds(UEIGameDataSubsystem::Db(Context), *Bag) : std::vector<int>();
}

namespace
{

// WorldLabels.lever_kind: by the figure's name, as OBJECT_TITLES and its fallbacks.
const TCHAR* LeverKind(const FString& Template)
{
	const FString Fig = Template.ToLower();
	static const TMap<FString, const TCHAR*> Titles = {
		{TEXT("stst19"), TEXT("Skeleton")}, {TEXT("stst106"), TEXT("Remains")}, {TEXT("stst107"), TEXT("Remains")}, {TEXT("stst110"), TEXT("Remains")},
		{TEXT("stst43"), TEXT("Chest")}, {TEXT("stst81"), TEXT("Chest")}, {TEXT("stst84"), TEXT("Chest")}, {TEXT("stst92"), TEXT("Chest")},
		{TEXT("stbr10"), TEXT("Lever")}, {TEXT("stsi3"), TEXT("Lever")}, {TEXT("stst58"), TEXT("Lever")}, {TEXT("stst66"), TEXT("Lever")}, {TEXT("stst95"), TEXT("Lever")},
		{TEXT("stga1"), TEXT("Gate")}, {TEXT("stga2"), TEXT("Gate")}, {TEXT("stga4"), TEXT("Gate")}, {TEXT("stga5"), TEXT("Gate")}, {TEXT("stga6"), TEXT("Gate")},
		{TEXT("stga8"), TEXT("Door")}, {TEXT("stst57"), TEXT("Door")}, {TEXT("stst38"), TEXT("Gate")}, {TEXT("stbuho64"), TEXT("Gate")},
		{TEXT("stwa7"), TEXT("Gate")}, {TEXT("stwa9"), TEXT("Gate")}, {TEXT("stbr14"), TEXT("Gate")}, {TEXT("stbr15"), TEXT("Gate")},
		{TEXT("stbuho15"), TEXT("Cage")}, {TEXT("stbuho48"), TEXT("Cage")}, {TEXT("stbuho57"), TEXT("Cage")}, {TEXT("stst32"), TEXT("Cage")}, {TEXT("stst33"), TEXT("Cage")},
		{TEXT("stbr9"), TEXT("Bridge")}, {TEXT("stbr17"), TEXT("Bridge")}, {TEXT("stbuho12"), TEXT("Mill")},
		{TEXT("stst105"), TEXT("Control panel")}, {TEXT("stst115"), TEXT("Control panel")}, {TEXT("stst62"), TEXT("Control panel")},
		{TEXT("stsi4"), TEXT("Letter")}, {TEXT("stst150"), TEXT("Document")}, {TEXT("stst153"), TEXT("Document")},
		{TEXT("stst27"), TEXT("Crypt")}, {TEXT("stst47"), TEXT("Grave")}, {TEXT("stst28"), TEXT("Fountain")}, {TEXT("stst34"), TEXT("Altar")}};
	if (const TCHAR* const* Title = Titles.Find(Fig))
	{
		return *Title;
	}
	if (Fig.Contains(TEXT("chest")) || Fig.Contains(TEXT("box"))) return TEXT("Chest");
	if (Fig.Contains(TEXT("door"))) return TEXT("Door");
	if (Fig.Contains(TEXT("gate"))) return TEXT("Gate");
	if (Fig.Contains(TEXT("lever"))) return TEXT("Lever");
	return TEXT("Object");
}
}  // namespace

const TCHAR* EILeverKindOf(const FString& Template)
{
	return LeverKind(Template);
}

bool EIFormatLeverSkillTip(const ei::GameData& Data, const AEILever& Lever, const TArray<float>& Skills,
	const std::vector<int>& QuestIds, TArray<FString>& Lines)
{
	const int32 Need = ei::controls::leverSkillRequired(Lever.Rules.science);
	if (Need <= 0 || Skills.IsEmpty() || Skills.ContainsByPredicate([&](float Skill) {
		return ei::play::leverScienceOk(Lever.Rules.science, Skill, QuestIds);
	})) return false;
	// Skills.title("science"): the first line of texts.res "perk science".
	FString Skill;
	if (EIText::Language() == UTF8_TO_TCHAR(Data.language.c_str()))
	{
		Skill = UTF8_TO_TCHAR(Data.text("perk science").c_str());
		Skill.Split(TEXT("\n"), &Skill, nullptr);
		Skill.TrimStartAndEndInline();
	}
	if (Skill.IsEmpty()) Skill = EIText::T(TEXT("Use/Steal"));
	Lines.Reset();
	Lines.Add(EIText::T(LeverKind(Lever.Template)));
	Lines.Add(EIText::T(TEXT("Requires %d %s to open.")).Replace(TEXT("%d"), *FString::FromInt(Need)).Replace(TEXT("%s"), *Skill));
	return true;
}

AEIUnit* AEIPlayerController::LeverOperator(const TArray<TWeakObjectPtr<AEIUnit>>& Selection, AEILever* Lever) const
{
	// Session._lever_unit: a selected unit that may use it and can get to it.
	TArray<AEIUnit*> Units;
	std::vector<ei::controls::LeverActor> Actors;
	const std::vector<int> Ids = EICampaignLeverQuestIds(this);
	for (const TWeakObjectPtr<AEIUnit>& W : Selection)
	{
		AEIUnit* U = W.Get();
		const AEIUnitAI* AI = U && U->IsAlive() && Obeys(U, "use_lever") ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
		if (!AI)
		{
			continue;
		}
		ei::controls::LeverActor A;
		A.capable = ei::play::leverScienceOk(Lever->Rules.science, U->Stats.StealValue, Ids);
		const float Reach = AI->OrderUseReach(Lever);
		A.reaches = FVector::Dist2D(U->GetActorLocation(), Lever->GetActorLocation()) < Reach;
		if (A.capable && !A.reaches && Selection.Num() > 1)
		{
			// _lever_unit: find_object_path, the lever's own footprint lifted.
			EINavQuery::FPathOptions Options;
			Options.ObjectKey = Lever->Nid;
			EINavQuery::FPath Path;
			A.reaches = EINavQuery::FindPath(this, U, U->GetActorLocation(), Lever->GetActorLocation(), Options, Path) && FVector::Dist2D(Path.End, Lever->GetActorLocation()) < Reach;
		}
		Units.Add(U);
		Actors.push_back(A);
	}
	return Units.IsEmpty() ? nullptr : Units[ei::controls::leverOperator(Actors)];
}

void AEIPlayerController::OrderLeverUse(AEILever* Lever, bool bRun, bool bFirstOnly)
{
	const TArray<TWeakObjectPtr<AEIUnit>> Leader = {FirstSelected()};
	if (ApplyLeverSelection(bFirstOnly ? Leader : Selected, Lever, bRun, 0))
	{
		OrderPoint = Lever->GetActorLocation();
		OrderTime = GetWorld()->GetRealTimeSeconds();
	}
}

bool AEIPlayerController::ApplyLeverSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Actors, AEILever* Lever, bool bRun, int64 CommandOwner)
{
	if (!Lever || !Lever->IsUsable() || Lever->IsHidden() || !CommandAllowed(ei::controls::Command::Use)) return false;
	AEIUnit* U = LeverOperator(Actors, Lever);
	if (AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
	{
		DoubleStand(U, bRun, Lever->GetActorLocation(), ei::controls::LeverStandReach * 100.0f);
		AI->OrderUseLever(Lever, bRun);
		UEIAudioSubsystem::Ack(U, ei::acks::USE_OBJECT);
		ShowOrderMarks(U, Lever->GetActorLocation(), ei::marks::Follow, AI->OrderUseReach(Lever), CommandOwner);
		return true;
	}
	return false;
}

bool AEIPlayerController::LeverTip(TArray<FString>& OutLines) const
{
	float X = 0.0f, Y = 0.0f;
	return CursorPosition(X, Y) && FieldLeverTip(X, Y, OutLines);
}

bool AEIPlayerController::SeatLeverTipReady() const { return Cast<AEIHUD>(GetHUD()) != nullptr; }
bool AEIPlayerController::SeatChoiceArmed() const { return !PendingSpell.IsEmpty(); }  // a belt item sets it too
bool AEIPlayerController::SeatPointerOnUnit() const { return UnitUnderCursor() != nullptr; }
bool AEIPlayerController::SeatHoverPersona(int64& ScriptId) const
{
	const AEIUnit* U = HoveredUnit();
	if (!UEIBriefingSubsystem::VillagePersonaReady(U, UEIGameDataSubsystem::Get(this))) return false;
	ScriptId = U->ScriptId;
	return true;
}

bool AEIPlayerController::SeatLeverSkill(uint64 Unit, float& Out) const
{
	for (const TWeakObjectPtr<AEIUnit>& U : Selected)
		if (U.IsValid() && uint64(U->GetUniqueID()) == Unit)
		{
			Out = U->Stats.StealValue;
			return true;
		}
	return false;
}

void AEIPlayerController::SeatLeverQuestIds(TArray<int32>& Out) const
{
	for (const int Id : EICampaignLeverQuestIds(this)) Out.Add(Id);
}

// ---------------------------------------------------------------- frames and faces

AEIUnit* AEIPlayerController::BoxSelect(const FVector2D& A, const FVector2D& B, bool bAdd)
{
	// AUD-51d6be1: Game.my_units' order, the face strip's: the roster (Party) first, then other commanded units in
	// world order. The first hit is the first selected, whose belt, spells and commands the HUD shows; the actor
	// iterator's spawn order had put an authored companion created before the protagonist first.
	const auto Inside = EIFieldBodiesInBox<AEIUnit*>(*this, A, B, [&](auto Visit)
	{
		TSet<const AEIUnit*> Seen;
		for (const TWeakObjectPtr<AEIUnit>& Member : Party)
		{
			AEIUnit* Unit = Member.Get();
			if (!Unit || Seen.Contains(Unit)) continue;
			Seen.Add(Unit);
			if (CommandsUnit(Unit) && Unit->IsAlive()) Visit(Unit, Unit);
		}
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			if (!Seen.Contains(*It) && CommandsUnit(*It) && It->IsAlive()) Visit(*It, *It);
	});
    if(Inside.empty())return nullptr;
    std::vector<AEIUnit*> Before;
    for(const auto& Unit:Selected)if(Unit.IsValid())Before.push_back(Unit.Get());
    const auto After=ei::controls::frameSelection(Before,Inside,bAdd);
    ClearSelection();for(auto* Unit:After)AddToSelection(Unit);
    return Inside.front();

}

bool AEIPlayerController::SeatBoxSelect(const FVector2D& A, const FVector2D& B, bool bAdd, uint64& First, AActor*& FirstBody)
{
	AEIUnit* U = BoxSelect(A, B, bAdd);
	First = U ? uint64(U->GetUniqueID()) : 0;
	FirstBody = U;
	return U != nullptr;
}

bool AEIPlayerController::PortraitTargetValid(AEIUnit* Unit)
{
	if (!Unit || !Unit->IsAlive())
	{
		return false;
	}
	return StripFollowOn() ? HasSelection() : CastOn(Unit, nullptr, true);
}

bool AEIPlayerController::CastPortrait(AEIUnit* Unit)
{
	// Game.cast_portrait: an unfit target leaves it armed.
	if (!PortraitTargetValid(Unit))
	{
		return false;
	}
	if (StripFollowOn())
	{
		FollowOn(Unit);
		SetFollowMode(false);
	}
	else
	{
		CastOn(Unit, nullptr);
		PendingSpell.Reset();
		PendingBelt.Reset();
	}
	ArmedAim = -1;
	WheelAim = -1;
	return true;
}

// ---------------------------------------------------------------- spell keys

// The spell keys' flow is the seats' own (FieldSpellShortcut, EIFieldSeat.cpp); these are the host's primitives.
bool AEIPlayerController::SeatCasterSpell(uint64 Caster, int32 Slot, FString& Spell)
{
	// The caster's unit (FieldDirectLeader's key, CL-450; this had read the first valid selected unit).
	AEIUnit* U = Cast<AEIUnit>(SeatDirectBody(Caster));
	if (!U || Slot < 0 || Slot >= FMath::Min(8, U->Spells.Num())) return false;
	Spell = U->Spells[Slot];
	return true;
}

bool AEIPlayerController::SeatSelfCastState(uint64 Caster, const FString& Spell, bool& bStarted, float& ClipTime, float& ClipLength, bool& bWaiting)
{
	AEIUnit* Unit = Cast<AEIUnit>(SeatDirectBody(Caster));  // the caster's unit (CL-450)
	const AEIUnitAI* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
	if (!AI || !Unit->IsAlive() || Unit->bScriptBlocked || !Unit->CanUseSpell(Spell)) return false;
	bStarted = AI->IsCasting() && AI->CastPhaseNow() >= 2 && Unit->Figure;
	bWaiting = AI->IsCasting() && !bStarted;
	ClipTime = bStarted ? Unit->Figure->ClipTime() : 0.0f;
	ClipLength = bStarted ? Unit->Figure->ClipLength() : 0.0f;
	return true;
}

bool AEIPlayerController::SeatCastOnCaster(uint64 Caster)
{
	AEIUnit* Unit = Cast<AEIUnit>(SeatDirectBody(Caster));  // the caster's unit (CL-450)
	return Unit && CastPortrait(Unit);
}

// ---------------------------------------------------------------- the zone's edge

bool AEIPlayerController::CampaignField() const
{
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	return Mode && Mode->AllowsCampaignTravel() && !Mode->IsA<AEIArenaGameMode>() && !Mode->IsA<AEICoopGameMode>();
}

static int32 VillageExitAt(const UObject* Context, const FVector& At, bool bOpenOnly)
{
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(Context);
	if (!Day) return -1;
	const int32 N = ei::controls::exitAt(Day->Zone, float(At.X) / 100.0f, -float(At.Y) / 100.0f);
	return bOpenOnly && !EILmp::ExitOpen(Context, Day->Zone, N) ? -1 : N;
}

int32 AEIPlayerController::ExitAtPoint(const FVector& At) const
{
	return VillageExitAt(this, At, false);
}

int32 AEIPlayerController::OpenExitAt(const FVector& At) const
{
	return VillageExitAt(this, At, true);
}

ei::controls::Circle EICoopCommand::MoveOrderLimit(const UObject* Context, const FVector& Goal, bool bExitClick)
{
	if (bExitClick && VillageExitAt(Context, Goal, true) >= 0) return {};
	return VillageMoveLimit(Context);
}

ei::controls::Circle AEIPlayerController::VillageLimit() const
{
	return VillageMoveLimit(this);
}

static ei::controls::Circle VillageMoveLimit(const UObject* Context)
{
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(Context);
	if (!Day)
	{
		return {};
	}
	// Session.village_move_limit: the slave pen's circle falls with the barrier
	// its night escape breaks (Lost in Astral bz1h, the barrier 1001009).
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Context);
	if (Day->Zone.id == "bz1h" && Script && Script->Var("bz1h_night") == 2.0f)
	{
		bool bBarrier = false;
		for (TActorIterator<AEIUnit> It(Context->GetWorld()); It && !bBarrier; ++It)
		{
			bBarrier = It->ScriptId == 1001009 && It->IsAlive();
		}
		if (!bBarrier)
		{
			return {};
		}
	}
	return ei::controls::villageCircle(Day->Zone);
}

bool AEIPlayerController::OnVillageExitPath(const FVector& At) const
{
	// Session.village_exit_path: each open exit's corridor from the circle.
	const ei::controls::Circle Limit = VillageLimit();
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	if (!Day || Limit.r <= 0.0f)
	{
		return false;
	}
	for (int32 N = 0; N < int32(Day->Zone.exits.size()); ++N)
	{
		const ei::daylight::ZoneExit& Exit = Day->Zone.exits[size_t(N)];
		const bool bOpen = EILmp::ExitOpen(this, Day->Zone, N);
		if (ei::controls::onExitPath(Limit, Exit, bOpen, float(At.X) / 100.0f, -float(At.Y) / 100.0f))
		{
			return true;
		}
	}
	return false;
}

bool AEIPlayerController::OutsideVillageStep(const FVector& From, const FVector& To) const
{
	// GameUnit._outside_village_move for a direct_move: its steps may take the corridor.
	const ei::controls::Circle Limit = VillageLimit();
	return Limit.r > 0.0f && !OnVillageExitPath(To)
		&& ei::controls::outsideCircle(Limit, float(From.X) / 100.0f, -float(From.Y) / 100.0f, float(To.X) / 100.0f, -float(To.Y) / 100.0f);
}

FVector AEIPlayerController::VillageSteerGoal(const FVector& Goal) const
{
	// Session "move" with "walk_exit" (the stick's moves): inside the circle unless on the way out.
	const ei::controls::Circle Limit = VillageLimit();
	if (Limit.r <= 0.0f || OnVillageExitPath(Goal))
	{
		return Goal;
	}
	float X = float(Goal.X) / 100.0f, Y = -float(Goal.Y) / 100.0f;
	ei::controls::clampToCircle(Limit, X, Y);
	return FVector(X * 100.0, -Y * 100.0, Goal.Z);
}

bool AEIPlayerController::NoteTacticalVillageMove(const FVector& Goal)
{
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	if (!Day || Day->Zone.type != "brief" || !CampaignField())
	{
		return false;
	}
	// Village steering replaces an old pointer arm without synthesizing an exit click.
	NoteMoveOrder(Goal, true, false);
	if (!EILmp::ExitOpen(this, Day->Zone, 0))
	{
		return false;
	}
	const auto& Exit = Day->Zone.exits[0];
	const float X = float(Goal.X) / 100.0f, Y = -float(Goal.Y) / 100.0f;
	return ei::controls::exitHas(Exit, X, Y)
		|| ei::controls::onExitPath(VillageLimit(), Exit, true, X, Y);
}

bool AEIPlayerController::HasTacticalVillageExitIntent(const AEIUnit* Leader) const
{
	if (!bPadWalkingToVillageExit || !Leader || PadWalk.actor().Get() != Leader || DirectLeader() != Leader)
	{
		return false;
	}
	const auto* AI = Cast<AEIUnitAI>(Leader->GetController());
	const auto* Pad = UEIGamepadSubsystem::Get(this);
	// A completed route may already be idle when the periodic exit check sees
	// the leader enter. A cancelled or replaced move has a different serial.
	return AI && AI->MoveOrderSerial() == PadMoveOrderSerial && (AI->OnPlainMove() || AI->IsIdle())
		&& Pad && Pad->Driving() && !Pad->Pointer() && Pad->State.movement().length() >= .01;
}

void AEIPlayerController::NoteMoveOrder(const FVector& At, bool bHasUnits, bool bExitClick)
{
	if (CampaignField())
	{
		const int32 Open = OpenExitAt(At);
		ei::controls::armExit(ExitState, Open, bHasUnits, EIOptions::Get("auto_exit") == 1, bExitClick ? Open : -1);
	}
}

void AEIPlayerController::TickExits(float DeltaTime)
{
	if (IsPaused() || !CampaignField() || IsLeaveBoxUp())
	{
		return;
	}
	ExitCheckIn -= DeltaTime;
	if (ExitCheckIn > 0.0f)
	{
		return;
	}
	ExitCheckIn = ExitCheckSeconds;
	AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	if (!Day || Day->Zone.exits.empty() || Mode->IsGameOver() || Mode->HasPendingTravel())
	{
		return;
	}
	const bool bBusy = (Mode->TravelMap && Mode->TravelMap->IsOpen()) || (Talk && Talk->IsActive());
	const bool bAuto = EIOptions::Get("auto_exit") == 1;
	const ei::daylight::Zone& Zone = Day->Zone;
	const auto IsOpen = [&](int32 N) { return EILmp::ExitOpen(this, Zone, N); };
	if (Zone.type == "brief")
	{
		// _village_exit_check: the party's first record alone, through the first exit.
		const AEIUnit* Lead = Party.IsValidIndex(0) ? Party[0].Get() : nullptr;
		ei::controls::VillageExits V;
		V.automatic = ei::lmp::exitAutomatic(bAuto, true, DirectMode > 1 || HasTacticalVillageExitIntent(Lead));
		V.first = 0;
		V.inside = Lead && Lead->IsAlive() && ei::controls::exitHas(Zone.exits[0], float(Lead->GetActorLocation().X) / 100.0f, -float(Lead->GetActorLocation().Y) / 100.0f);
		V.busy = bBusy;
		V.closed = !IsOpen(0);
		const int32 Leave = ei::controls::checkVillageExit(ExitState, V);
		if (Leave >= 0 && !EILmp::TripHeld(*Mode, true))  // GH-314: as a field exit's
		{
			++ExitsLeft;
			Mode->LeaveToZone(UTF8_TO_TCHAR(Zone.exits[size_t(Leave)].to.c_str()), Zone.exits[size_t(Leave)].toExit);
		}
		return;
	}
	// _party_exit and the armed exit, over every living hero of the party.
	ei::controls::FieldExits F;
	F.autoExit = bAuto;
	F.busy = bBusy;
	F.armedOpen = ExitState.armed >= 0 && ExitState.armed < int32(Zone.exits.size()) && IsOpen(ExitState.armed);
	F.allInArmed = true;
	TArray<const AEIUnit*> Heroes;
	for (const TWeakObjectPtr<AEIUnit>& W : Party)
	{
		const AEIUnit* U = W.Get();
		if (!U || !U->IsAlive() || !U->IsPartyHero())
		{
			continue;
		}
		F.anyHero = true;
		Heroes.Add(U);
		const float X = float(U->GetActorLocation().X) / 100.0f, Y = -float(U->GetActorLocation().Y) / 100.0f;
		F.allInArmed = F.allInArmed && F.armedOpen && ei::controls::exitHas(Zone.exits[size_t(ExitState.armed)], X, Y);
	}
	// CL-341: the same party exit the guests' alone-exit check compares with.
	F.partyExit = EILmp::PartyExit(this, Zone, Heroes);
	const int32 Ask = ei::controls::checkFieldExit(ExitState, F);
	// GH-314 (Q-85): no box while a player's hero lies fallen; every seat is told why, once for this exit.
	if (Ask >= 0 && !EILmp::TripHeld(*Mode, true))
	{
		FieldAskLeave(Ask);
	}
}

bool AEIPlayerController::IsLeaveBoxUp() const
{
	return LeaveBox.IsValid() && LeaveBox->IsUp();
}

void AEIPlayerController::AnswerLeaveBox(bool bYes)
{
	if (IsLeaveBoxUp())
	{
		LeaveBox->Answer(bYes);
	}
}

void AEIPlayerController::SelectAllParty()
{
	Selected.Reset();
	for (const TWeakObjectPtr<AEIUnit>& U : Party)
	{
		if (U.IsValid() && U->IsAlive())
		{
			Selected.Add(U);
		}
	}
}

// The host's leave box primitives (FieldAskLeave decides): its Esc menu and end-of-game box, its widget, the
// single player's pause while the box is up, and the answer that leaves through the exit.
bool AEIPlayerController::SeatLeaveBoxMayShow() const
{
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	return Mode && !Mode->IsEscMenuOpen() && !Mode->IsGameOver() && GetWorld()->GetGameViewport() && FSlateApplication::IsInitialized();
}

SEIMessageBox* AEIPlayerController::SeatLeaveBox()
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Viewport || !Data || !Data->IsOpen()) return nullptr;
	if (!LeaveBoxTexture.IsValid())
	{
		const ei::Image Frame = Data->Game().loadImage("saveload");
		if (Frame.valid())
		{
			LeaveBoxTexture.Reset(EIUnreal::MakeTexture(Frame, true, true));
		}
	}
	if (!LeaveBox.IsValid())
	{
		LeaveBox = SNew(SEIMessageBox);
		LeaveBox->SetTexture(LeaveBoxTexture.Get());
		Viewport->AddViewportWidgetContent(LeaveBox.ToSharedRef(), 40);
	}
	return LeaveBox.Get();
}

void AEIPlayerController::SeatLeaveBoxOpened()
{
	// The original pauses its single-player game under the box; the pause comes back as it was.
	bLeavePausedBefore = IsPaused();
	SetPause(true);
	++LeaveBoxes;
}

void AEIPlayerController::SeatLeaveAnswered(int32 Exit, bool bYes, bool bAsked)
{
	// A box the host could not show is simply not asked (its own exit check asks again).
	if (!bAsked) return;
	SetPause(bLeavePausedBefore && !bYes);
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	AEIPlayGameMode* M = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	// "leave_exit": ✓ leaves through it (Session.leave_zone); ✗ only closes.
	// The same rule and leave as a guest's order (EILmp::LeaveExitAllowed, LeaveWithEveryone, CL-391).
	TArray<const AEIUnit*> Heroes;
	for (const TWeakObjectPtr<AEIUnit>& W : Party) Heroes.Add(W.Get());
	if (bYes && M && Day && EILmp::LeaveExitAllowed(*M, Day->Zone, Exit, 0, Heroes))
	{
		++ExitsLeft;
		EILmp::LeaveWithEveryone(*M, Day->Zone, Exit, 0);
	}
}

void AEIPlayerController::ReleaseLeaveBox()
{
	if (LeaveBox.IsValid())
	{
		if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
		{
			Viewport->RemoveViewportWidgetContent(LeaveBox.ToSharedRef());
		}
		LeaveBox.Reset();
	}
	LeaveBoxTexture.Reset();
}

void AEIPlayerController::SyncClock()
{
	// Game.restore_speed / reset_speed: the field's choice comes back on arrival
	// and after the route map; a village or the map runs at the normal rate.
	if (!CampaignField())
	{
		return;
	}
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	if (!Campaign)
	{
		return;
	}
	// Session.begin_dialogue_clock (AUD-4549183): a conversation must stage and animate even when it opens under the
	// tactical pause, so its start (staging included) resets the shared clock to running at normal speed, once.
	// The briefing tick and the staging walk wait for a running world; under the pause they waited for good.
	const bool bConversation = Talk && Talk->IsActive() && !UEIBriefingSubsystem::IsVillage(this);
	if (bConversation && !bDialogueClock)
	{
		Campaign->FieldSpeed = 0;
		if (IsPaused() && !(Mode && Mode->IsEscMenuOpen()))
		{
			if (Mode) Mode->bClockKey = true;
			SetPause(false);
			if (Mode) Mode->bClockKey = false;
			++DialogueUnpauses;
		}
	}
	bDialogueClock = bConversation;
	// Session.begin_dialogue_clock: a conversation puts the choice back to normal. Not in a village: its clock is
	// normal already, and the field's choice is waiting for the way back (issue 130).
	if (Talk && Talk->IsTalking() && !UEIBriefingSubsystem::IsVillage(this))
	{
		Campaign->FieldSpeed = 0;
	}
	const int32 Want = ei::controls::zoneSpeed(Campaign->FieldSpeed, UEIBriefingSubsystem::IsVillage(this), Mode->TravelMap && Mode->TravelMap->IsOpen());
	if (Want != GameSpeed || !bClockSynced)
	{
		bClockSynced = true;
		GameSpeed = Want;
		UEIHostilitySubsystem::SetFieldSpeed(this, GameSpeed);
	}
}

// ---------------------------------------------------------------- smoke

// Kept across the load that reopens the level.
static FString& ClockKeptLog()
{
	static FString Kept;
	return Kept;
}

// -EIPlayControls: real clicks on a real zone, step by step, a step's result
// read a moment after the click. The fields go out through CursorFields.
struct FEIControlsProbe
{
	int32 Step = 0;
	double NextAt = 0.0;
	TWeakObjectPtr<AEIUnit> Friend, Foe;
	FVector Origin = FVector::ZeroVector;
	float PanNormal = 0.0f, PanFast = 0.0f;
	FVector2D GaitClick = FVector2D::ZeroVector;
	float LastWalkPhase = 0.0f;
	double PanFrom = 0.0;
	// Kept across levels: an exit's trip must not lose the field's steps.
	static TMap<FString, FString>& Results()
	{
		static TMap<FString, FString> Kept;
		return Kept;
	}
	void Set(const TCHAR* Key, const FString& Value) { Results().Add(Key, Value); }
};

// -EIPlayVillageLimit: in a village, the leader outside the circle and a follower ordered
// after it as the player does; the same with a script's plain follow; then the stick's goal.
void AEIPlayerController::VillageLimitSmoke()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayVillageLimit"));
	static int32 Step = 0;
	static double At = 0.0;
	static FVector2D VillageStick(0.9, 0.0);
	if (!bOn || Step < 0 || Party.Num() < 3 || !Party[0].IsValid() || !Party[1].IsValid() || !Party[2].IsValid() || FPlatformTime::Seconds() < At || (Step == 0 && VillageLimit().r <= 0.0f))
	{
		return;  // a trip may be on its way to the village
	}
	const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	if (Talk && Talk->IsActive())
	{
		if (SEIDialogBox* Box = Talk->Box()) Box->OnKeyDown(FGeometry(), FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
		At = FPlatformTime::Seconds() + 1.0;
		return;
	}
	At = FPlatformTime::Seconds() + 0.5;
	const ei::controls::Circle Limit = VillageLimit();
	AEIUnit* Leader = Party[0].Get();
	AEIUnit* Follower = Party[1].Get();
	AEIUnit* Free = Party[2].Get();
	AEIUnitAI* FollowerAI = Cast<AEIUnitAI>(Follower->GetController());
	AEIUnitAI* FreeAI = Cast<AEIUnitAI>(Free->GetController());
	const auto OutOf = [&](const AEIUnit* U) { return FMath::Sqrt(FMath::Square(U->GetActorLocation().X / 100.0 - Limit.x) + FMath::Square(-U->GetActorLocation().Y / 100.0 - Limit.y)); };
	const auto Place = [&](AEIUnit* U, float X, float Y)
	{
		FVector Spot(X * 100.0, -Y * 100.0, U->GetActorLocation().Z);
		if (const AEIMapActor* Map = AEIMapActor::Find(GetWorld())) Spot.Z = Map->HeightAtEI(X, Y) * 100.0 + U->GetSimpleCollisionHalfHeight();
        if (auto* AI = Cast<AEIUnitAI>(U->GetController())) AI->ScriptStop();
		U->SetActorLocation(Spot, false, nullptr, ETeleportType::TeleportPhysics);
        if (auto* Grid = UEIGridNav::Get(this)) Grid->SyncPlacedUnit(U);
	};
	const auto Log = [&](const FString& Row) { VillageLimitLog += (VillageLimitLog.IsEmpty() ? FString() : FString(TEXT(","))) + Row; };
	for (const TWeakObjectPtr<AEIUnit>& U : Party) if (U.IsValid()) U->bScriptBlocked = false;
	switch (Step++)
	{
	case 0:
	{
		if (!FollowerAI || !FreeAI) { Log(TEXT("radius=0")); Step = -1; break; }
		Log(FString::Printf(TEXT("radius=%.2f"), Limit.r));
		// Inside, at the edge, heading out; the leader 12 m past the edge in the same direction.
		const FVector2D Dir(1.0, 0.0);
		Place(Follower, Limit.x + (Limit.r - 3.0f) * Dir.X, Limit.y);
		Place(Free, Limit.x + (Limit.r - 3.0f) * Dir.X, Limit.y + 2.0f);
		Place(Leader, Limit.x + (Limit.r + 12.0f) * Dir.X, Limit.y);
		SelectOnly(Follower);
		FollowOn(Leader);
		FreeAI->OrderFollow(Leader);
		break;
	}
	case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 16:
		break;
	case 17:
		Log(FString::Printf(TEXT("leader_out=%.2f,follower_out=%.2f,follow_stops=%d,follow_kept=%d,free_follower_out=%.2f"), OutOf(Leader), OutOf(Follower),
			FollowerAI->VillageFollowStops, FollowerAI->FollowsPartyLeader() ? 1 : 0, OutOf(Free)));
		FreeAI->ScriptStop();
		break;
	case 18:
	{
		// The stick's goal, far out of the circle, comes back to its edge.
		const FVector Far((Limit.x + Limit.r + 40.0f) * 100.0, -Limit.y * 100.0, Leader->GetActorLocation().Z);
		const FVector Goal = VillageSteerGoal(Far);
		Log(FString::Printf(TEXT("stick_goal_out=%.2f"), FMath::Sqrt(FMath::Square(Goal.X / 100.0 - Limit.x) + FMath::Square(-Goal.Y / 100.0 - Limit.y))));
		// A goal on the way to an open exit is left alone.
		bool bFree = true;
		const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
		for (const ei::daylight::ZoneExit& Exit : Day->Zone.exits)
		{
			if (!Exit.hasRemove) continue;
			const FVector Into((Exit.removeRect[0] + Exit.removeRect[2]) * 50.0, -(Exit.removeRect[1] + Exit.removeRect[3]) * 50.0, Leader->GetActorLocation().Z);
			if (OpenExitAt(Into) >= 0) bFree &= VillageSteerGoal(Into).Equals(Into, 1.0);
		}
		Log(FString::Printf(TEXT("stick_exit_free=%d"), bFree ? 1 : 0));
		// The stick itself, on a pad's device: the leader near the edge, to the camera's right
		// of the centre, the stick held right (bz9k has open ground beyond its circle there).
		SelectOnly(Leader);
		VillageStick = FVector2D(0.9, 0.0);
		if (AEICameraPawn* Cam = CameraPawn())
		{
			const FVector Right = FRotationMatrix(FRotator(0.0f, Cam->ViewYaw(), 0.0f)).GetUnitAxis(EAxis::Y);
			Place(Leader, Limit.x + float(Right.X) * (Limit.r - 2.0f), Limit.y - float(Right.Y) * (Limit.r - 2.0f));
			Cam->Focus(Leader->GetActorLocation());
		}
        if (const auto* Pad = UEIGamepadSubsystem::Get(this))
            Log(FString::Printf(TEXT("stick_focus=%d,stick_field=%d,stick_pointer=%d,stick_usable=%d"),
                Pad->OwnsViewportInput(), Pad->Field(), Pad->Pointer(), DirectUsable()));
		Log(FString::Printf(TEXT("stick_start_out=%.2f"), OutOf(Leader)));
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftX, IE_Axis, float(VillageStick.X), 1, FInputDeviceId::CreateFromInternalId(7)));
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftY, IE_Axis, float(VillageStick.Y), 1, FInputDeviceId::CreateFromInternalId(7)));
		break;
	}
	case 19: case 20: case 21: case 22: case 23: case 24: case 25: case 26: case 27: case 28:
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftX, IE_Axis, float(VillageStick.X), 1, FInputDeviceId::CreateFromInternalId(7)));
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftY, IE_Axis, float(VillageStick.Y), 1, FInputDeviceId::CreateFromInternalId(7)));
		break;
	case 29:
	{
        if (const auto* Pad = UEIGamepadSubsystem::Get(this))
            Log(FString::Printf(TEXT("stick_axis=%.2f,stick_direct=%d,stick_last_order=%u,stick_gamepad_order=%u"),
                Pad->State.movement().length(), DirectSelected(), CastChecked<AEIUnitAI>(Leader->GetController())->MoveOrderSerial(), PadMoveOrderSerial));
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftX, IE_Axis, 0.0f, 1, FInputDeviceId::CreateFromInternalId(7)));
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftY, IE_Axis, 0.0f, 1, FInputDeviceId::CreateFromInternalId(7)));
        if (const auto* Pad = UEIGamepadSubsystem::Get(this))
            Log(FString::Printf(TEXT("stick_driving=%d,stick_order=%d,stick_focus_end=%d"),
                Pad->Driving(), PadWalk.walking(), Pad->OwnsViewportInput()));
		Log(FString::Printf(TEXT("stick_walked_out=%.2f"), OutOf(Leader)));
		// The direct views' step: out of the circle refused, back in free.
		const FVector Edge((Limit.x + Limit.r) * 100.0, -Limit.y * 100.0, 0.0), Out(Edge.X + 30.0, Edge.Y, 0.0), Beyond(Edge.X + 300.0, Edge.Y, 0.0), Back(Edge.X + 270.0, Edge.Y, 0.0);
		Log(FString::Printf(TEXT("step_out_refused=%d,step_in_free=%d"), OutsideVillageStep(Edge, Out) ? 1 : 0, OutsideVillageStep(Beyond, Back) ? 0 : 1));
		Step = -1;
		break;
	}
	default:
		break;
	}
}

void AEIPlayerController::ControlsSmoke()
{
	VillageLimitSmoke();
	static const bool bProbe = FParse::Param(FCommandLine::Get(), TEXT("EIPlayControls"));
	// -EIPlaySpeedFast: the first level picks the fast clock; the later legs must keep it.
	static const bool bFast = FParse::Param(FCommandLine::Get(), TEXT("EIPlaySpeedFast"));
	const UEICampaignSubsystem* Trips = UEICampaignSubsystem::Get(this);
	if (bFast && Trips && Trips->Travels == 0 && Trips->FieldSpeed == 0)
	{
		SetClockSector(2);
	}
	// -EIPlayClockSave=fast|pause: the clock set, saved, set back, then the save loaded: what the
	// loaded world shows came from the file. Its fields go out through ControlsFields.
	static FString ClockCase;
	static const bool bClockCase = FParse::Value(FCommandLine::Get(), TEXT("EIPlayClockSave="), ClockCase);
	static int32 ClockStep = 0;
	static double ClockAt = 0.0;
	AEIPlayGameMode* ClockMode = bClockCase ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	if (ClockMode && ClockAt == 0.0)
	{
		ClockAt = FPlatformTime::Seconds() + 3.0;  // the zone's opening has settled
	}
	if (ClockMode && FPlatformTime::Seconds() >= ClockAt)
	{
		ClockAt = FPlatformTime::Seconds() + 1.0;
		UEICampaignSubsystem* Clock = UEICampaignSubsystem::Get(this);
		const auto Shown = [&]() { return FString::Printf(TEXT("field=%d,game=%d,dilation=%.3f,paused=%d"), Clock ? Clock->FieldSpeed : -1, GameSpeed, UGameplayStatics::GetGlobalTimeDilation(this), IsPaused() ? 1 : 0); };
		// CL-557 (-EIPlayClockSave=fastkeep): the fast clock stays on through the load, as the player had it; the
		// loaded world's frames and its clock's pace over 2 s, then again after the speed is turned off and on.
		static double PaceReal = 0.0, PaceWorld = 0.0;
		static uint32 PaceFrames = 0;  // GFrameNumber advances once per render, including at 2x.
		const auto PaceStart = [&]() { PaceReal = FPlatformTime::Seconds(); PaceWorld = GetWorld()->GetTimeSeconds(); PaceFrames = GFrameNumber; };
		const auto Pace = [&]()
		{
			const double Real = FMath::Max(1e-3, FPlatformTime::Seconds() - PaceReal);
			return FString::Printf(TEXT("fps=%.1f,rate=%.2f"), double(uint32(GFrameNumber - PaceFrames)) / Real, (GetWorld()->GetTimeSeconds() - PaceWorld) / Real);
		};
		const bool bKeep = ClockCase == TEXT("fastkeep");
		switch (ClockStep)
		{
		case 0:
			ClockStep = 1;
			if (ClockCase == TEXT("fast") || bKeep) SetClockSector(2);
			else if (ClockCase == TEXT("pause")) SetClockSector(0);
			else if (Clock) Clock->FieldSpeed = 1;
			break;
		case 1:
			ClockStep = 2;
			ClockLog = TEXT("saved ") + Shown();
			ClockMode->QuickSave();
			break;
		case 2:
			ClockStep = 3;
			if (ClockCase == TEXT("pause")) SetClockSector(0);
			else if (!bKeep) SetClockSector(1);
			if (Clock && !bKeep) Clock->FieldSpeed = 0;
			ClockLog += TEXT(" | before load ") + Shown();
			break;
		case 3:
			ClockStep = 4;
			ClockKeptLog() = ClockLog;
			ClockMode->QuickLoad();
			break;
		case 4:
			// The loaded world's first second once the shader preparation has let it go (EIShaderWarmup holds a
			// standalone world while its cover is up; CL-252).
			if (EIShaderWarmup::Active()) break;
			ClockStep = 5;
			ClockKeptLog() += TEXT(" | loaded ") + Shown() +(ClockMode->IsLoadedFromSave() ? TEXT(",from_save=1") : TEXT(",from_save=0"));
			ClockLog = ClockKeptLog();
			if (IsPaused()) SetPause(false);  // the run's own clock needs the world going again
			if (bKeep) PaceStart();
			break;
		case 5: if (bKeep) ClockStep = 6; break;
		case 6:
			if (!bKeep) break;
			ClockStep = 7;
			ClockKeptLog() += TEXT(" | after load ") + Pace(); ClockLog = ClockKeptLog();
			SetClockSector(1);
			break;
		case 7:
			ClockStep = 8;
			SetClockSector(2);
			ClockKeptLog() += TEXT(" | toggled ") + Shown(); ClockLog = ClockKeptLog();
			PaceStart();
			break;
		case 8: ClockStep = 9; break;
		case 9:
			ClockStep = 10;
			ClockKeptLog() += TEXT(" | after toggle ") + Pace();
			ClockLog = ClockKeptLog();
			break;
		default:
			ClockLog = ClockKeptLog();
			break;
		}
	}
	static const bool bGaitClick = FParse::Param(FCommandLine::Get(), TEXT("EIPlayGaitClick"));
	if (!bProbe && !bGaitClick)
	{
		return;
	}
	if (!ControlsProbe.IsValid())
	{
		ControlsProbe = MakeShared<FEIControlsProbe>();
		ControlsProbe->NextAt = FPlatformTime::Seconds() + 2.0;
		// The field's speed choice as this level found it, before any step changes it.
		const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
		const UEIDaylightSubsystem* Here = UEIDaylightSubsystem::Get(this);
		ControlsProbe->Set(*(TEXT("arrival_field_speed_") + FString(Here ? UTF8_TO_TCHAR(Here->Zone.id.c_str()) : TEXT(""))), FString::FromInt(Campaign ? Campaign->FieldSpeed : -1));
	}
	FEIControlsProbe& P = *ControlsProbe;
	const double Now = FPlatformTime::Seconds();
	if (bGaitClick)
	{
		// A walk order followed by a double-click on the same live ground.
		if (P.Step < 0 || Now < P.NextAt || FieldInputBlocked() || !EINavQuery::Ready(this)) return;
		AEIUnit* Hero = !Party.IsEmpty() ? Party[0].Get() : nullptr;
		AEICameraPawn* Cam = CameraPawn();
		if (!Hero || !Hero->Figure || !Cam) return;
		const FString& Clip = Hero->Figure->CurrentClip();
		const float Phase = FMath::Fmod(Hero->Figure->ClipTime() / FMath::Max(0.001f, Hero->Figure->ClipLength()), 1.0f);
		static const bool bGaitDial = FParse::Param(FCommandLine::Get(), TEXT("EIPlayGaitDial"));
		const float Speed = float(Hero->GetVelocity().Size2D());
		FString Log;
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), Log);
		const auto Shot = [&Log](const TCHAR* Suffix)
		{
			if (!Log.IsEmpty()) FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(Log, false) + Suffix, true, false);
		};
		const auto Click = [this, &P]
		{
			PlaceCursor(FMath::RoundToInt(P.GaitClick.X), FMath::RoundToInt(P.GaitClick.Y));
			SmokeClick();
		};
		if (P.Step == 0)
		{
			if (bGaitDial)
			{
				// Keep the authored field and its obstacles while isolating the HUD input from combat.
				for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
				{
					if (It->bPlayerUnit) continue;
					if (AEIUnitAI* AI = Cast<AEIUnitAI>(It->GetController()))
					{
						AI->ScriptStop();
						AI->SetActorTickEnabled(false);
					}
				}
				Hero->bAggressive = false;
			}
			SelectOnly(Hero);
			SetSelectionGait(2);
			Cam->PanBy(Hero->GetActorLocation() - Cam->GetActorLocation());
			Cam->SetView(2000.0f, 70.0f);
			P.Origin = Hero->GetActorLocation();
			++P.Step;
			P.NextAt = Now + 0.25;
			return;
		}
		if (P.Step == 1)
		{
			const FVector From = Hero->FeetLocation();
			int32 W = 0, H = 0;
			GetViewportSize(W, H);
			for (int32 I = 0; I < 48; ++I)
			{
				FVector Goal, Hit;
				FVector2D Pixel;
				const double Distance = 900.0 - (I / 16) * 200.0;
				const FVector Want = From + FRotator(0, (I % 16) * 22.5, 0).Vector() * Distance;
				if (!EINavQuery::Project(this, Hero, Want, 0.8f, Goal, FVector(80.0, 80.0, 250.0))
					|| !ProjectWorldLocationToScreen(Goal, Pixel) || Pixel.X < W * .16 || Pixel.X > W * .84
					|| Pixel.Y < H * .16 || Pixel.Y > H * .80) continue;
				PlaceCursor(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
				if (UnitUnderCursor() || !GroundUnderCursor(Hit) || FVector::Dist2D(Hit, Goal) > 60.0
					|| !EINavQuery::LineClear(this, Hero, From, Hit, true, nullptr, Hero->GetController())) continue;
				P.GaitClick = Pixel;
				P.Set(TEXT("gait_goal"), Hit.ToString());
				Click();
				P.NextAt = Now + 0.60;
				++P.Step;
				return;
			}
			P.Set(TEXT("gait_error"), TEXT("no visible clear ground target"));
			P.Step = -1;
			return;
		}
		if (P.Step == 2 && Clip == Hero->StandingWalkClip() && Speed > 30 && Phase > 0.28f && Phase < 0.48f)
		{
			// Capture the walking view before timing the input pair. Screenshot readback can stall a frame.
			if (!FEIControlsProbe::Results().Contains(TEXT("gait_walk_capture")))
			{
				P.Set(TEXT("gait_walk_capture"), TEXT("1"));
				Shot(TEXT("-walking.png"));
				return;
			}
			P.Set(TEXT("gait_walk_clip"), Clip);
			P.Set(TEXT("gait_walk_speed"), FString::SanitizeFloat(Speed));
			P.Set(TEXT("gait_walk_distance"), FString::SanitizeFloat(FVector::Dist2D(P.Origin, Hero->GetActorLocation())));
			if (!bGaitDial) Click();
			P.NextAt = Now + 0.12;
			++P.Step;
		}
		else if (P.Step == 3)
		{
			P.Set(TEXT("gait_before_run_click"), Clip);
			P.LastWalkPhase = Phase;
			if (bGaitDial)
			{
				int32 W = 0, H = 0;
				GetViewportSize(W, H);
				const float R = ei::hud::dialSize(float(H)) * 0.8f;
				const float Angle = FMath::DegreesToRadians(78.75f);  // middle of the run sector
				PlaceCursor(FMath::RoundToInt(R * FMath::Cos(Angle)), H - FMath::RoundToInt(R * FMath::Sin(Angle)));
				SmokeClick();
			}
			else Click();
			P.Set(TEXT("gait_running_order"), Hero->bRunning ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("gait_selected_gait"), FString::FromInt(Hero->Gait()));
			++P.Step;
		}
		else if (P.Step == 4)
		{
			if (Clip == Hero->StandingWalkClip()) P.LastWalkPhase = Phase;
			else
			{
				P.Set(TEXT("gait_next_clip"), Clip);
				P.Set(TEXT("gait_last_walk_phase"), FString::SanitizeFloat(P.LastWalkPhase));
				P.Set(TEXT("gait_first_run_phase"), FString::SanitizeFloat(Phase));
				P.Set(TEXT("gait_first_run_speed"), FString::SanitizeFloat(Speed));
				P.NextAt = Now + 0.20;
				++P.Step;
			}
		}
		else if (P.Step == 5)
		{
			P.Set(TEXT("gait_final_clip"), Clip);
			P.Set(TEXT("gait_final_speed"), FString::SanitizeFloat(Speed));
			Shot(TEXT("-running-after-blend.png"));
			P.Step = -1;
		}
		return;
	}
	if (Now < P.NextAt)
	{
		return;
	}
	P.NextAt = Now + 0.6;
	AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	AEICameraPawn* Cam = CameraPawn();
	AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	if (!Mode || !Cam || !Hud || !Day || Party.IsEmpty() || !Party[0].IsValid())
	{
		return;
	}
	AEIUnit* First = Party[0].Get();
	AEIUnitAI* AI = Cast<AEIUnitAI>(First->GetController());
	const bool bVillage = UEIBriefingSubsystem::IsVillage(this);
	int32 W = 0, H = 0;
	GetViewportSize(W, H);
	const auto PointAt = [&](AActor* Actor)
	{
		Cam->Follow(nullptr);
		Cam->Focus(Actor->GetActorLocation());
	};
	const auto Under = [&](AActor* Actor)
	{
		FVector2D S;
		if (ProjectWorldLocationToScreen(Actor->GetActorLocation(), S))
		{
			PlaceCursor(FMath::RoundToInt(S.X), FMath::RoundToInt(S.Y));
		}
	};
	const auto Key = [&](const FKey& K, bool bDown)
	{
		InputKey(FInputKeyEventArgs::CreateSimulated(K, bDown ? IE_Pressed : IE_Released, bDown ? 1.0f : 0.0f));
	};
	const auto Dist = [](const FVector& A, const FVector& B) { return FVector::Dist2D(A, B) / 100.0; };
	// The steps test the clicks, not this zone's first-arrival story: its
	// conversation is skipped with the box's own key, its block on the hero lifted.
	const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	if (bVillage && P.Step == 0 && Talk && Talk->IsActive())
	{
		if (SEIDialogBox* Box = Talk->Box())
		{
			Box->OnKeyDown(FGeometry(), FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
		}
		P.Set(TEXT("village_waited_for_talk"), TEXT("1"));
		return;
	}
	const int32 Step = P.Step++;
	if (bVillage)
	{
		First->bScriptBlocked = false;
		const ei::controls::Circle Limit = VillageLimit();
		const FVector Centre(Limit.x * 100.0, -Limit.y * 100.0, First->GetActorLocation().Z);
		AEIUnit* Second = Party.IsValidIndex(1) ? Party[1].Get() : nullptr;
		switch (Step)
		{
		case 0:
		{
			P.Set(TEXT("zone"), UTF8_TO_TCHAR(Day->Zone.id.c_str()));
			P.Set(TEXT("restrict"), FString::Printf(TEXT("%.1f %.1f %.1f"), Limit.x, Limit.y, Limit.r));
			P.Set(TEXT("exits"), FString::FromInt(int32(Day->Zone.exits.size())));
			// The village gate: refused commands change nothing.
			const bool bAggressive = First->bAggressive;
			SelectOnly(First);
			ToggleAggression();
			P.Set(TEXT("village_aggression_refused"), First->bAggressive == bAggressive ? TEXT("1") : TEXT("0"));
			const int32 Stance = First->Stance;
			SetSelectionGait(0);
			P.Set(TEXT("village_crawl_refused"), First->Stance == Stance ? TEXT("1") : TEXT("0"));
			SetClockSector(2);
			P.Set(TEXT("village_speed_refused"), GameSpeed == 0 ? TEXT("1") : TEXT("0"));
			// The camera's look-at point held in the circle.
			Cam->Follow(nullptr);
			Cam->Focus(Centre + FVector(Limit.r * 300.0, 0.0, 0.0));
			break;
		}
		case 1:
			P.Set(TEXT("village_camera_from_centre"), FString::Printf(TEXT("%.2f"), Dist(Cam->GetActorLocation(), Centre)));
			// A ground click far outside: the leader alone, clamped; the selection stays.
			if (Second)
			{
				SelectOnly(Second);
			}
			Cam->Focus(Centre);
			break;
		case 2:
		{
			FVector Ground;
			PlaceCursor(W / 2, H * 3 / 4);
			P.Set(TEXT("village_ground_under_cursor"), GroundUnderCursor(Ground) ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("village_unit_under_cursor"), UnitUnderCursor() ? *UnitUnderCursor()->MobName : TEXT(""));
			SmokeClick();
			break;
		}
		case 3:
			P.Set(TEXT("village_click_leader_ordered"), AI && AI->IsOrdered() ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("village_click_other_ordered"), Second && Cast<AEIUnitAI>(Second->GetController()) && Cast<AEIUnitAI>(Second->GetController())->IsOrdered() ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("village_click_keeps_selection"), Second && Selected.Num() == 1 && Selected[0].Get() == Second ? TEXT("1") : TEXT("0"));
			SelectOnly(First);
			OrderMove(Centre + FVector(Limit.r * 500.0, 0.0, 0.0), false);
			P.Set(TEXT("village_goal_from_centre"), FString::Printf(TEXT("%.2f"), Dist(LastMoveGoal, Centre)));
			P.Set(TEXT("village_gait_walk_allowed"), CommandAllowed(ei::controls::Command::Gait, 2) ? TEXT("1") : TEXT("0"));
			break;
		case 4:
			// The village's first exit: the leader in it after a deliberate click leaves at once.
			if (!Day->Zone.exits.empty())
			{
				const ei::daylight::ZoneExit& E = Day->Zone.exits[0];
				const float* R = E.hasRemove ? E.removeRect : E.deployRect;
				const FVector In((R[0] + R[2]) * 50.0, -(R[1] + R[3]) * 50.0, First->GetActorLocation().Z);
				P.Set(TEXT("village_exit"), FString::Printf(TEXT("%s open=%d"), UTF8_TO_TCHAR(E.to.c_str()), OpenExitAt(In) >= 0 ? 1 : 0));
				P.Set(TEXT("village_exit_unarmed_left"), FString::FromInt(ExitsLeft));
				First->SetActorLocation(In + FVector(0.0, 0.0, 100.0));
				if (AI) AI->ScriptStop();
			}
			break;
		case 5:
			// Standing in it without the click does not leave.
			P.Set(TEXT("village_exit_stand_left"), FString::FromInt(ExitsLeft));
			if (!Day->Zone.exits.empty())
			{
				OrderMove(First->GetActorLocation(), false, true);
				P.Set(TEXT("village_exit_armed"), FString::FromInt(ExitState.armed));
			}
			break;
		case 6:
			P.Set(TEXT("village_exit_click_left"), FString::FromInt(ExitsLeft));
			P.Set(TEXT("village_exit_travel"), Mode->HasPendingTravel() || (Mode->TravelMap && Mode->TravelMap->IsOpen()) ? TEXT("1") : TEXT("0"));
			break;
		case 7:
			// "Stay here": the paused map would hold the run past its time.
			if (Mode->TravelMap && Mode->TravelMap->IsOpen() && Mode->TravelMap->OnStay)
			{
				Mode->TravelMap->OnStay();
			}
			break;
		default:
			break;
		}
		return;
	}
	AEIUnit* Second = Party.IsValidIndex(1) ? Party[1].Get() : nullptr;
	AEIUnit* Third = Party.IsValidIndex(2) ? Party[2].Get() : nullptr;
	static int32 PanSlider = 50;  // the slider the probe raises for one step and puts back (GPA-controls-14)
	switch (Step)
	{
	case 0:
	{
		// Two map enemies near the party; one becomes a friend of the party's side.
		TArray<AEIUnit*> Enemies;
		for (AEIUnit* U : Mode->Units)
		{
			if (U && U->IsAlive() && !U->bPlayerUnit && !U->bScriptHidden && AI && AI->IsHostile(U))
			{
				Enemies.Add(U);
			}
		}
		Enemies.Sort([&](const AEIUnit& A, const AEIUnit& B) { return FVector::DistSquared(A.GetActorLocation(), First->GetActorLocation()) < FVector::DistSquared(B.GetActorLocation(), First->GetActorLocation()); });
		P.Set(TEXT("enemies"), FString::FromInt(Enemies.Num()));
		if (Enemies.Num() >= 2)
		{
			P.Foe = Enemies[0];
			P.Friend = Enemies[1];
			Enemies[1]->SetSide(First->Side);
			Enemies[1]->SetFogged(false);
			Enemies[0]->SetFogged(false);
		}
		SelectOnly(First);
		if (P.Friend.IsValid())
		{
			P.Set(TEXT("friend_hostile"), AI && AI->IsHostile(P.Friend.Get()) ? TEXT("1") : TEXT("0"));
			PointAt(P.Friend.Get());
		}
		break;
	}
	case 1:
		if (P.Friend.IsValid())
		{
			Under(P.Friend.Get());
			P.Friend->SetFogged(false);
			P.Set(TEXT("friend_under_cursor"), UnitUnderCursor() == P.Friend.Get() ? TEXT("1") : TEXT("0"));
			First->bScriptBlocked = false;  // the zone's opening story blocks the hero for a moment
			float LX = 0.0f, LY = 0.0f;
			CursorPosition(LX, LY);
			const AEILever* Near = PickLever(LX, LY);
			P.Set(TEXT("friend_lever"), Near ? Near->Template : FString());
			P.Set(TEXT("friend_obeys"), Obeys(First, "move") ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("friend_blocked"), FieldInputBlocked() ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("friend_selected"), FString::FromInt(Selected.Num()));
			LastMoveGoal = FVector::ZeroVector;
			SmokeClick();
			P.Set(TEXT("friend_moved"), LastMoveGoal.IsZero() ? TEXT("0") : TEXT("1"));
		}
		break;
	case 2:
		// Audit Controls 1: a friend is walked to, not attacked.
		P.Set(TEXT("friend_click_target"), AI && AI->CurrentTarget() == P.Friend.Get() ? TEXT("1") : TEXT("0"));
		P.Set(TEXT("friend_click_state"), AI ? AI->StateName() : FString());
		P.Set(TEXT("friend_click_goal_m"), P.Friend.IsValid() ? FString::Printf(TEXT("%.1f"), Dist(LastMoveGoal, P.Friend->GetActorLocation())) : FString());
		if (P.Foe.IsValid())
		{
			PointAt(P.Foe.Get());
		}
		break;
	case 3:
		if (P.Foe.IsValid())
		{
			Under(P.Foe.Get());
			P.Foe->SetFogged(false);
			FieldGesture.lastClick = -1.0;
			P.Set(TEXT("foe_under_cursor"), UnitUnderCursor() == P.Foe.Get() ? TEXT("1") : TEXT("0"));
			// Controls 12: a click attacks at the hero's own crawl; the second click of a double click stands it up.
			First->SetStance(ei::play::StanceCrawl, false, false);
			SmokeClick();
			P.Set(TEXT("foe_click_crawls"), First->Stance == ei::play::StanceCrawl ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("foe_click_distance_m"), FString::Printf(TEXT("%.1f"), Dist(First->GetActorLocation(), P.Foe->GetActorLocation())));
			SmokeClick();
			P.Set(TEXT("foe_double_click_stands"), First->Stance == ei::play::StanceStand ? TEXT("1") : TEXT("0"));
		}
		break;
	case 4:
		P.Set(TEXT("foe_click_target"), AI && AI->CurrentTarget() == P.Foe.Get() ? TEXT("1") : TEXT("0"));
		// Alt over an enemy never attacks: in a field it opens the aimed-strike wheel (PadField._input),
		// whose click picks a part; where attacks are refused it stays the forced move.
		Key(EKeys::LeftAlt, true);
		break;
	case 5:
		if (P.Foe.IsValid())
		{
			Under(P.Foe.Get());
			FieldGesture.lastClick = -1.0;
			SmokeClick();
		}
		Key(EKeys::LeftAlt, false);
		P.Set(TEXT("alt_click_target"), AI && AI->CurrentTarget() == P.Foe.Get() ? TEXT("1") : TEXT("0"));
		P.Set(TEXT("alt_click_ordered"), AI && AI->IsOrdered() ? TEXT("1") : TEXT("0"));
		P.Set(TEXT("alt_click_wheel"), bAimWheelOpen ? TEXT("1") : TEXT("0"));  // CL-1: the owner keeps the aim wheel
		break;
	case 6:
	{
		// An armed aim on open ground only cancels (Controls 9).
		PlaceCursor(W / 2, H * 3 / 4);
		const double Before = OrderTime;
		AimKeyPressed(1);
		const bool bArmed = ArmedAim == 1;
		FieldGesture.lastClick = -1.0;
		AEIUnit* Over = UnitUnderCursor();
		SmokeClick();
		P.Set(TEXT("armed_ground_over_unit"), Over ? TEXT("1") : TEXT("0"));
		P.Set(TEXT("armed_ground_order"), OrderTime != Before ? TEXT("1") : TEXT("0"));
		P.Set(TEXT("armed_ground_disarmed"), bArmed && ArmedAim == -1 ? TEXT("1") : TEXT("0"));
		// Right click cancels Follow (Controls 8).
		SetFollowMode(true);
		Key(EKeys::RightMouseButton, true);
		break;
	}
	case 7:
		Key(EKeys::RightMouseButton, false);
		P.Set(TEXT("follow_right_click_cancels"), StripFollowOn() ? TEXT("0") : TEXT("1"));
		SetScienceMode(true);
		Key(EKeys::Escape, true);
		break;
	case 8:
		Key(EKeys::Escape, false);
		P.Set(TEXT("science_esc_cancels"), StripScienceOn() ? TEXT("0") : TEXT("1"));
		P.Set(TEXT("science_esc_menu"), Mode->IsEscMenuOpen() ? TEXT("1") : TEXT("0"));
		break;
	case 9:
		// A portrait takes Follow as its target; the selection stays (Controls 7).
		if (Second)
		{
			SelectOnly(First);
			SetFollowMode(true);
			ei::hud::Layout L;
			L.width = float(W);
			L.height = float(H);
			bool bHit = false;
			for (int32 Y = 0; Y < H && !bHit; Y += 4)
			{
				for (int32 X = 0; X < W && !bHit; X += 4)
				{
					if (Hud->FaceUnitAt(float(X), float(Y)) == Second)
					{
						PlaceCursor(X, Y);
						UpdateGameCursor();
						FJsonObject Cursor;
						CursorFields(Cursor);
						P.Set(TEXT("portrait_follow_cursor"), Cursor.GetStringField(TEXT("cursor_kind")));
						bHit = Hud->ClickHud(float(X), float(Y));
					}
				}
			}
			P.Set(TEXT("portrait_clicked"), bHit ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("portrait_follows"), AI && AI->PartyLeaderUnit() == Second ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("portrait_keeps_selection"), Selected.Num() == 1 && Selected[0].Get() == First ? TEXT("1") : TEXT("0"));
			P.Set(TEXT("portrait_ended_mode"), StripFollowOn() ? TEXT("0") : TEXT("1"));
		}
		break;
	case 10:
		// Screens over the field take its keys and clicks (Controls 5).
		Mode->OpenEscMenu();
		P.Set(TEXT("esc_blocks_field"), FieldInputBlocked() ? TEXT("1") : TEXT("0"));
		P.Set(TEXT("esc_blocks_camera"), CameraInputBlocked() ? TEXT("1") : TEXT("0"));
		// GPA-controls-5: the pan is held behind the menu; the camera must not move.
		Cam->Follow(nullptr);
		P.Origin = Cam->GetActorLocation();
		PanInput = FVector2D(1.0, 0.0);
		break;
	case 11:
	{
		P.Set(TEXT("esc_pan_moved_cm"), FString::Printf(TEXT("%.1f"), FVector::Dist2D(Cam->GetActorLocation(), P.Origin)));
		PanInput = FVector2D::ZeroVector;
		const int32 Stance = First->Stance;
		Key(EKeys::C, true);
		Key(EKeys::C, false);
		P.Set(TEXT("blocked_key_gait_kept"), First->Stance == Stance ? TEXT("1") : TEXT("0"));
		Mode->CloseEscMenu();
		break;
	}
	case 12:
		P.Set(TEXT("field_free_after_esc"), FieldInputBlocked() ? TEXT("0") : TEXT("1"));
		// F keys with a dead member (Controls 10) and a frame over the body (Controls 11).
		if (Second && Third)
		{
			// CL-249: the party stands bunched (34 px apart on screen), so a frame on the body also met the first
			// hero's drawn body and selected it, as it should. The body is laid 4 m to the camera's side, alone.
			const FVector Side = FRotationMatrix(FRotator(0.0, PlayerCameraManager->GetCameraRotation().Yaw, 0.0)).GetUnitAxis(EAxis::Y) * 400.0;
			FVector Spot = Second->GetActorLocation() + Side;
			if (const AEIMapActor* Map = AEIMapActor::Find(GetWorld()))
			{
				Spot.Z = Map->HeightAtEI(float(Spot.X / 100.0), float(-Spot.Y / 100.0)) * 100.0 + Second->GetSimpleCollisionHalfHeight();
			}
			if (AEIUnitAI* SecondAI = Cast<AEIUnitAI>(Second->GetController())) SecondAI->ScriptStop();
			Second->SetActorLocation(Spot, false, nullptr, ETeleportType::TeleportPhysics);
			if (UEIGridNav* Grid = UEIGridNav::Get(this)) Grid->SyncPlacedUnit(Second);
			PointAt(Second);
			Second->Kill();
		}
		break;
	case 13:
		if (Second && Third)
		{
			SelectMember(1);
			P.Set(TEXT("f2_with_second_dead"), Selected.Num() == 1 && Selected[0].Get() == Third ? TEXT("third") : Selected.Num() == 0 ? TEXT("none") : TEXT("other"));
			FVector2D S;
			if (ProjectWorldLocationToScreen(Second->GetActorLocation(), S))
			{
				BoxSelect(S - FVector2D(2.0, 2.0), S + FVector2D(2.0, 2.0), false);
			}
			P.Set(TEXT("frame_over_dead_keeps"), Selected.Num() == 1 && Selected[0].Get() == Third ? TEXT("1") : TEXT("0"));
			{
				// CL-249: who the frame left selected, and where the bodies stand on screen.
				FString Got;
				for (const auto& Unit : Selected)
				{
					Got += Unit.Get() == First ? TEXT("first ") : Unit.Get() == Second ? TEXT("second ") : Unit.Get() == Third ? TEXT("third ") : TEXT("other ");
				}
				P.Set(TEXT("frame_over_dead_got"), Got.TrimEnd());
				FString Where;
				for (AEIUnit* Unit : {First, Second, Third})
				{
					FVector2D At;
					ProjectWorldLocationToScreen(Unit->GetActorLocation(), At);
					Where += FString::Printf(TEXT("%.0f,%.0f "), At.X, At.Y);
				}
				P.Set(TEXT("frame_over_dead_screen"), Where.TrimEnd());
			}
			// Any part of the body in the frame is enough; the centre need not be.
			if (ProjectWorldLocationToScreen(Third->GetActorLocation() + FVector(0.0, 0.0, 70.0), S))
			{
				ClearSelection();
				BoxSelect(S - FVector2D(1.0, 1.0), S + FVector2D(1.0, 1.0), false);
				P.Set(TEXT("frame_over_chest_selects"), Selected.Num() >= 1 ? TEXT("1") : TEXT("0"));
			}
			// AUD-51d6be1: the parts' rectangles, not one box round the figure. A 2 px frame inside that box but on no
			// part (between the limbs or beside the head) and one touching the box's edge from outside select nothing;
			// one on a part does.
			TArray<ei::controls::ScreenRect> Parts;
			if (EIFieldBodyRects(*this, Third, Parts) && Parts.Num() > 1)
			{
				TArray<AEIUnit*> Kept;
				for (const auto& Unit : Selected) if (Unit.IsValid()) Kept.Add(Unit.Get());
				ei::controls::ScreenRect Box = Parts[0];
				for (const ei::controls::ScreenRect& R : Parts)
				{
					Box = {FMath::Min(Box.x0, R.x0), FMath::Min(Box.y0, R.y0), FMath::Max(Box.x1, R.x1), FMath::Max(Box.y1, R.y1)};
				}
				const auto Selects = [&](const ei::controls::ScreenRect& F)
				{
					ClearSelection();
					BoxSelect(FVector2D(F.x0, F.y0), FVector2D(F.x1, F.y1), false);
					return Selected.Num() == 1 && Selected[0].Get() == Third;
				};
				bool bGap = false;
				for (float Y = Box.y0 + 1.0f; !bGap && Y + 3.0f < Box.y1; Y += 2.0f)
				{
					for (float X = Box.x0 + 1.0f; X + 3.0f < Box.x1; X += 2.0f)
					{
						const ei::controls::ScreenRect F{X, Y, X + 2.0f, Y + 2.0f};
						if (Parts.ContainsByPredicate([&](const ei::controls::ScreenRect& R) { return EIFieldRectOverlaps(R, F); })) continue;
						P.Set(TEXT("frame_gap_selects"), Selects(F) ? TEXT("1") : TEXT("0"));
						bGap = true;
						break;
					}
				}
				P.Set(TEXT("frame_gap_found"), bGap ? TEXT("1") : TEXT("0"));
				P.Set(TEXT("frame_edge_selects"), Selects({Box.x1, (Box.y0 + Box.y1) * 0.5f, Box.x1 + 2.0f, (Box.y0 + Box.y1) * 0.5f + 2.0f}) ? TEXT("1") : TEXT("0"));
				const ei::controls::ScreenRect& Limb = Parts[Parts.Num() / 2];
				const float CX = (Limb.x0 + Limb.x1) * 0.5f, CY = (Limb.y0 + Limb.y1) * 0.5f;
				P.Set(TEXT("frame_part_selects"), Selects({CX - 1.0f, CY - 1.0f, CX + 1.0f, CY + 1.0f}) ? TEXT("1") : TEXT("0"));
				P.Set(TEXT("frame_parts"), FString::FromInt(Parts.Num()));
				// AUD-51d6be1: a frame over First and Third selects in roster order. The roster is reversed for the
				// check (Third before First), so the actor iterator's order (First spawned first) would put First first.
				FVector2D SF, ST;
				if (ProjectWorldLocationToScreen(First->GetActorLocation(), SF) && ProjectWorldLocationToScreen(Third->GetActorLocation(), ST))
				{
					const TArray<TWeakObjectPtr<AEIUnit>> Roster = Party;
					const int32 IF = Party.IndexOfByKey(First), IT = Party.IndexOfByKey(Third);
					if (IF != INDEX_NONE && IT != INDEX_NONE)
					{
						Party.Swap(IF, IT);
						ClearSelection();
						const FVector2D Pad(60.0, 140.0);
						BoxSelect(FVector2D(FMath::Min(SF.X, ST.X), FMath::Min(SF.Y, ST.Y)) - Pad, FVector2D(FMath::Max(SF.X, ST.X), FMath::Max(SF.Y, ST.Y)) + Pad, false);
						FString Got;
						for (const auto& Unit : Selected)
							Got += Unit.Get() == First ? TEXT("first ") : Unit.Get() == Third ? TEXT("third ") : TEXT("other ");
						P.Set(TEXT("frame_roster_order"), Got.TrimEnd());
						Party = Roster;
					}
				}
				ClearSelection();
				for (AEIUnit* Unit : Kept) AddToSelection(Unit);
			}
		}
		// Real-time camera (Controls 14): pan distance per real second at both speeds.
		Cam->Follow(nullptr);
		SetClockSector(1);
		P.Origin = Cam->GetActorLocation();
		P.PanFrom = Now;
		PanInput = FVector2D(1.0, 0.0);
		break;
	case 14:
		P.PanNormal = float(FVector::Dist2D(Cam->GetActorLocation(), P.Origin) / (Now - P.PanFrom));
		SetClockSector(2);
		P.Set(TEXT("field_speed_fast"), FString::Printf(TEXT("%d %.3f"), GameSpeed, UGameplayStatics::GetGlobalTimeDilation(this)));
		PanInput = FVector2D(-1.0, 0.0);
		P.Origin = Cam->GetActorLocation();
		P.PanFrom = Now;
		break;
	case 15:
		P.PanFast = float(FVector::Dist2D(Cam->GetActorLocation(), P.Origin) / (Now - P.PanFrom));
		P.Set(TEXT("camera_pan_cm_per_s"), FString::Printf(TEXT("%.0f %.0f"), P.PanNormal, P.PanFast));
		// And in the active pause, with the pan slider 25 higher (GPA-controls-14: x2).
		PanSlider = EIOptions::Get("cam_pan_speed");
		EIOptions::Set("cam_pan_speed", PanSlider + 25);
		SetClockSector(0);
		PanInput = FVector2D(1.0, 0.0);
		P.Origin = Cam->GetActorLocation();
		P.PanFrom = Now;
		break;
	case 16:
	{
		P.Set(TEXT("camera_pan_paused"), FString::Printf(TEXT("%.0f"), FVector::Dist2D(Cam->GetActorLocation(), P.Origin) / (Now - P.PanFrom)));
		P.Set(TEXT("camera_pause_was_on"), IsPaused() ? TEXT("1") : TEXT("0"));
		P.Set(TEXT("camera_pan_slider"), FString::Printf(TEXT("%d %d"), PanSlider, EIOptions::Get("cam_pan_speed")));
		EIOptions::Set("cam_pan_speed", PanSlider);
		PanInput = FVector2D::ZeroVector;
		SetClockSector(0);
		// A zone exit: every living hero in it after the deliberate click: the box (Story 1).
		int32 Exit = -1;
		for (int32 I = 0; I < int32(Day->Zone.exits.size()) && Exit < 0; ++I)
		{
			const ei::daylight::ZoneExit& E = Day->Zone.exits[size_t(I)];
			const float* R = E.hasRemove ? E.removeRect : E.deployRect;
			if ((E.hasRemove || E.hasDeployRect) && E.to != "none" && OpenExitAt(FVector((R[0] + R[2]) * 50.0, -(R[1] + R[3]) * 50.0, 0.0)) == I)
			{
				Exit = I;
			}
		}
		P.Set(TEXT("exit_chosen"), FString::FromInt(Exit));
		if (Exit >= 0)
		{
			const ei::daylight::ZoneExit& E = Day->Zone.exits[size_t(Exit)];
			const float* R = E.hasRemove ? E.removeRect : E.deployRect;
			const FVector In((R[0] + R[2]) * 50.0, -(R[1] + R[3]) * 50.0, 0.0);
			P.Set(TEXT("exit_to"), UTF8_TO_TCHAR(E.to.c_str()));
			P.Set(TEXT("exit_boxes_before"), FString::FromInt(LeaveBoxes));
			for (const TWeakObjectPtr<AEIUnit>& U : Party)
			{
				if (U.IsValid() && U->IsAlive())
				{
					U->SetActorLocation(FVector(In.X, In.Y, U->GetActorLocation().Z + 200.0));
					if (AEIUnitAI* UA = Cast<AEIUnitAI>(U->GetController())) UA->ScriptStop();
				}
			}
			Cam->Focus(In);
		}
		break;
	}
	case 17:
		// Standing there without the click asks nothing.
		P.Set(TEXT("exit_boxes_standing"), FString::FromInt(LeaveBoxes));
		ClearSelection();
		for (const TWeakObjectPtr<AEIUnit>& U : Party)
		{
			if (U.IsValid() && U->IsAlive())
			{
				AddToSelection(U.Get());
			}
		}
		OrderMove(First->IsAlive() ? First->GetActorLocation() : Third->GetActorLocation(), false, true);
		P.Set(TEXT("exit_armed"), FString::FromInt(ExitState.armed));
		// Back into the rectangle: the group move's slots may leave it.
		break;
	case 18:
		for (const TWeakObjectPtr<AEIUnit>& U : Party)
		{
			if (AEIUnitAI* UA = U.IsValid() && U->IsAlive() ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
			{
				U->SetActorLocation(First->GetActorLocation());
				UA->ScriptStop();
			}
		}
		break;
	case 19:
		P.Set(TEXT("exit_boxes_after_click"), FString::FromInt(LeaveBoxes));
		P.Set(TEXT("exit_box_up"), IsLeaveBoxUp() ? TEXT("1") : TEXT("0"));
		P.Set(TEXT("exit_box_paused"), IsPaused() ? TEXT("1") : TEXT("0"));
		if (IsLeaveBoxUp())
		{
			P.Set(TEXT("exit_box_title"), LeaveBox->Title);
			P.Set(TEXT("exit_box_text"), LeaveBox->Message);
			P.Set(TEXT("exit_box_blocks"), FieldInputBlocked() ? TEXT("1") : TEXT("0"));
			FString Log;
			if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), Log))
			{
				FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(Log, false) + TEXT("-leave-box.png"), true, false);
			}
		}
		break;
	case 20:
		if (IsLeaveBoxUp())
		{
			LeaveBox->Answer(true);
		}
		P.Set(TEXT("exit_left"), FString::FromInt(ExitsLeft));
		break;
	case 21:
		P.Set(TEXT("exit_travel_pending_or_map"), Mode->HasPendingTravel() || (Mode->TravelMap && Mode->TravelMap->IsOpen()) ? TEXT("1") : TEXT("0"));
		P.Set(TEXT("exit_map_speed"), FString::Printf(TEXT("%d %.3f"), GameSpeed, UGameplayStatics::GetGlobalTimeDilation(this)));
		break;
	case 22:
		if (Mode->TravelMap && Mode->TravelMap->IsOpen() && Mode->TravelMap->OnStay)
		{
			Mode->TravelMap->OnStay();
		}
		break;
	case 23:
		P.Set(TEXT("exit_stay_speed"), FString::Printf(TEXT("%d %.3f"), GameSpeed, UGameplayStatics::GetGlobalTimeDilation(this)));
		break;
	default:
		break;
	}
}

void AEIPlayerController::ControlsFields(FJsonObject& J) const
{
	// TouchActions: shown, the open popup's entries, the touch force (1 move, 2 attack) and the aim it armed.
	J.SetBoolField(TEXT("touch_actions"), TouchActions.IsValid());
	J.SetStringField(TEXT("touch_actions_entries"), TouchActions.IsValid() && TouchActions->IsPopupOpen() ? FString::Join(TouchActions->EntryNames(), TEXT(",")) : FString());
	J.SetNumberField(TEXT("touch_force"), TouchForce);
	J.SetNumberField(TEXT("touch_aim"), WheelAim);
	J.SetStringField(TEXT("touch_menu_hit"), TouchActions.IsValid() ? TouchActions->MenuHit() : FString());
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	J.SetNumberField(TEXT("controls_game_speed"), GameSpeed);
	J.SetNumberField(TEXT("controls_field_speed"), Campaign ? Campaign->FieldSpeed : -1);
	J.SetNumberField(TEXT("controls_time_dilation"), UGameplayStatics::GetGlobalTimeDilation(this));
	J.SetNumberField(TEXT("controls_leave_boxes"), LeaveBoxes);
	J.SetNumberField(TEXT("controls_exits_left"), ExitsLeft);
	J.SetNumberField(TEXT("controls_double_taps"), SpellDoubleTaps);
	J.SetStringField(TEXT("controls_clock_log"), ClockLog);
	// GitHub #318: the engine's developer lines over the game (texture pool and video memory warnings).
	J.SetBoolField(TEXT("engine_screen_messages"), GAreScreenMessagesEnabled);
	J.SetBoolField(TEXT("engine_debug_messages"), GEngine && GEngine->bEnableOnScreenDebugMessages);
	if (const IConsoleVariable* Demoted = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DemotedLocalMemoryWarning")))
		J.SetNumberField(TEXT("engine_demoted_memory_warning"), Demoted->GetInt());
	J.SetStringField(TEXT("controls_village_limit"), VillageLimitLog);
	if (ControlsProbe.IsValid())
	{
		for (const TPair<FString, FString>& Result : FEIControlsProbe::Results())
		{
			J.SetStringField(TEXT("controls_") + Result.Key, Result.Value);
		}
	}
}
