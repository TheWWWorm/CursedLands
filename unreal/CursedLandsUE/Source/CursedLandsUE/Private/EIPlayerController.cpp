#include "EIPlayerController.h"
#include "EIHostilitySubsystem.h"
#include "EIFieldInput.h"
#include "EICoopFrontend.h"
#include "EIMessageBox.h"
#include "EINetworkPanel.h"
#include "EISaveScreens.h"
#include "EIGamepadSubsystem.h"
#include "EIFormats_field_input.h"
#include "EICoopCommandFacade.h"
#include "EIDaylightSubsystem.h"
#include "EICoopSessionSubsystem.h"

#include "EIFormats_shops.h"

#include "EIAudioSubsystem.h"
#include "EIBriefings.h"
#include "EIHUD.h"

#include "EILever.h"

#include "EICameraPawn.h"
#include <utility>
#include "EICampaignSubsystem.h"
#include "EIFormats.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIUnitFog.h"
#include "EIUnitView.h"
#include "EIGridNav.h"
#include "EIUnitAI.h"
#include "EIBeltCast.h"
#include "EIEquipmentView.h"
#include "EIGameData.h"
#include "EIPlayGameState.h"
#include "EIText.h"
#include "EIFormats_spells.h"
#include "EngineUtils.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputAction.h"
#include "EITravelMap.h"
#include "Misc/App.h"
#include "EIPlayGameMode.h"
#include "EIFormats_netmenu.h"
#include "EIServerLaunch.h"
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EICoopSessionPlayGameMode.h"
#include "EIFormats_options.h"
#include "Misc/ScopeExit.h"
#include "EIOrderMarks.h"
#include "EISideQuestsPanel.h"
#include "EIFormats_marks.h"
#include "InputMappingContext.h"
#include "Kismet/GameplayStatics.h"

// keyboard.ini spell1-8.
FKey AEIPlayerController::SpellKey(int32 Slot)
{
	static const FKey Keys[8] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight};
	return Keys[FMath::Clamp(Slot, 0, 7)];
}

// keyboard.ini item1-4 (cases 0x2a-0x2d).
FKey AEIPlayerController::BeltKey(int32 Slot)
{
	static const FKey Keys[4] = {EKeys::P, EKeys::O, EKeys::I, EKeys::U};
	return Keys[FMath::Clamp(Slot, 0, 3)];
}

bool AEICampaignViewController::DirectAttackDue(AActor& Subject, bool bTargeting, bool bHeld, bool bPressed)
{
	if (auto* Pad = UEIGamepadSubsystem::Get(this))
		Pad->ReadDirectTrigger(Subject, bTargeting, bHeld, bPressed);
	return DirectRepeat.due(GetWorld()->GetRealTimeSeconds(), bHeld, bPressed);
}

AEICampaignViewController::AEICampaignViewController()
{
	bShowMouseCursor = true;
	bEnableClickEvents = false;
	// Unreal updates the local camera manager during a co-op arrival hold or active pause.
	bShouldPerformFullTickWhenPaused = true;
}

void AEICampaignViewController::UpdateHiddenComponents(const FVector& ViewLocation, TSet<FPrimitiveComponentId>& Hidden)
{
	Super::UpdateHiddenComponents(ViewLocation, Hidden);
	DirectEyeParts = FMath::Max(DirectEyeParts, AEICameraPawn::HideEyeParts(GetViewTarget(), Hidden));
}

AEIPlayerController::AEIPlayerController()
{
	DefaultMouseCursor = EMouseCursor::Default;
}

bool AEICampaignViewController::FieldPointerAt(float& X, float& Y) const
{
	// The seat's field pointer, the host's and every guest's (CL-418; a guest's HUDPointer had read only its mouse, so a
	// pointer placed on it was lost): one the pad's boxes, a driver or a smoke placed comes first (a window larger than
	// the desktop cannot hold the real cursor there). Mouse look points at the screen's centre, the crosshair, on every
	// seat (CL-425: the host's own read gave it, a guest's none, so its hover and picks found nothing); the aim wheel
	// frees the pointer (FieldOpenAimWheel), whose hover reads the mouse. Else the mouse. Godot has one pointer per peer
	// (get_viewport().get_mouse_position(), pad_field.gd open_keyboard_aim) that warp_mouse moves and mouse look captures
	// at the centre (direct_control.gd:281-284; its picks at the centre, direct_control.gd:893).
	if (PlacedCursor.IsSet())
	{
		X = float(PlacedCursor->X);
		Y = float(PlacedCursor->Y);
		return true;
	}
	if (FieldMouseLook() && !bAimWheelOpen)
	{
		int32 W = 0, H = 0;
		GetViewportSize(W, H);
		X = W * 0.5f;
		Y = H * 0.5f;
		return W > 0 && H > 0;
	}
	return GetMousePosition(X, Y);
}

bool AEICampaignViewController::FieldMouseLook() const
{
	// direct_control.gd _capture(true) on every seat (CL-425): a direct view (active()) whose leader the seat drives,
	// without Tab's pointer (direct_control.gd:254: usable(true) and not pointer). The host's MouseLook is it.
	return FieldDirectView() && SeatDirectDriving() && !SeatDirectPointer();
}

uint64 AEICampaignViewController::FieldPointerPickSkip() const
{
	// game.pick_unit at the seat's field pointer (FieldPointerAt) on every peer (CL-459): mouse look's pointer is the
	// crosshair at the screen's centre, which never picks the leader (pick_unit(p, leader()): direct_control.gd:534,
	// 673, 894; pad_field.gd:1175); any other pointer picks every unit, the leader too (pick_unit(p): game.gd:476, 1087,
	// 1286, 1754). The host's cursor pick skipped its driven unit only in mouse look; a guest always
	// skipped its driven entity, so with Tab's pointer it could not hover or click its own leader.
	return FieldMouseLook() ? FieldDirectLeader() : 0;
}

void AEICampaignViewController::WarpFieldCursor(int32 X, int32 Y)
{
	// PadUI sets the 200 ms grace on the device that receives the generated mouse motion.
	if (auto* Pad = UEIGamepadSubsystem::Get(this))
		Pad->State.ignoreMouseUntil = FMath::Max(Pad->State.ignoreMouseUntil, FPlatformTime::Seconds() + 0.2);
	SetMouseLocation(X, Y);
}

void AEICampaignViewController::PlaceCursor(int32 X, int32 Y)
{
	WarpFieldCursor(X, Y);
	PlacedCursor = FVector2D(X, Y);
}

void AEICampaignViewController::SetupInputComponent()
{
	Super::SetupInputComponent();
	if (!InputComponent) return;
	BindCameraAxis();
	const auto Action = [this](const TCHAR* Id)
	{
		auto* A = NewObject<UInputAction>(this, Id);
		A->ValueType = EInputActionValueType::Boolean;
		A->bTriggerWhenPaused = true;  // game.gd allows orders during an active pause
		return A;
	};
	if (!CampaignKeys)
	{
		CampaignKeys = NewObject<UInputMappingContext>(this, TEXT("IMC_Campaign"));
		DirectContext = NewObject<UInputMappingContext>(this, TEXT("IMC_DirectKeys"));
		DirectBlockAction = Action(TEXT("IA_DirectBlock"));
		for (const auto& Entry : FieldKeyActions()) FieldActions.Add(Entry.Key, Action(*Entry.Value));
	}
	ApplyKeyBindings();

	if (auto* Input = Cast<UEnhancedInputComponent>(InputComponent))
	{
		// UE can recreate the input component while the controller survives. Install each
		// callback once on that component. A key remap only changes the mapping context.
		if (BoundInput.Get() != Input)
		{
			BoundInput = Input;
			// A digital action can collapse two down/up pairs in one frame into one
			// Started event. Deliver each mouse edge, in order, even while paused.
			InputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AEICampaignViewController::FieldPress).bExecuteWhenPaused = true;
			InputComponent->BindKey(EKeys::LeftMouseButton, IE_Released, this, &AEICampaignViewController::FieldRelease).bExecuteWhenPaused = true;
			for (const auto& Entry : FieldActions)
				Input->BindActionValueLambda(Entry.Value, ETriggerEvent::Started,
					[this, Name = Entry.Key](const FInputActionValue&) { FieldKeyAction(Name); });
		}
	}
	if (ULocalPlayer* LP = GetLocalPlayer())
		if (auto* Sub = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
			Sub->AddMappingContext(CampaignKeys, 0);
}

bool AEIPlayerController::HeldCtrl() const
{
	return IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
}

void AEIPlayerController::SmokeClick()
{
	FieldPress();
	FieldRelease();
}

void AEIPlayerController::AimKeyPressed(int32 I)
{
	FieldAimKeyPressed(I);
}

int32 AEIPlayerController::HeldAim() const
{
	return FieldHeldAim();
}

void AEIPlayerController::ApplyPartyAggression(const TArray<TWeakObjectPtr<AEIUnit>>& Units, bool bAggressive)
{
    for (const auto& Unit : Units)
        if (Unit.IsValid() && Unit->bPlayerUnit) Unit->bAggressive = bAggressive;
}

AEIUnit* AEIPlayerController::SpellCaster() const
{
	// spell_slots.gd and game.gd _spell_shortcut: game.selected[0], the seats' one leader (FieldDirectLeader, CL-450:
	// this had read Selected[0] itself, a script-hidden hero too), a hero with its training.
	AEIUnit* U = Cast<AEIUnit>(FieldLeaderBody(FieldDirectLeader()));
	return EIUnitView::ReadSpells(U).Local ? U : nullptr;
}

bool AEIPlayerController::IsVisibleEnemy(const AEIUnit& Candidate, const AEIUnit& Caster, int64 Player)
{
	// session.gd belt_enemy uses the issuing player's sight. In LMP the
	// candidate's local fog flag describes only the host's screen.
	if (&Candidate == &Caster || !Candidate.IsAlive() || Candidate.bScriptHidden
		|| UEIUnitFogSubsystem::FoggedForPlayer(&Candidate, Player)) return false;
	const auto* AI = Cast<AEIUnitAI>(Candidate.GetController());
	return AI && AI->IsHostile(&Caster);
}

AEIUnit* AEIPlayerController::NearestEnemy(AEIUnit* Caster)
{
	UWorld* World = Caster ? Caster->GetWorld() : nullptr;
	if (!World) return nullptr;
	const int64 Player = EICoopCommand::Commander(Caster);
	TArray<AEIUnit*> Units;
	std::vector<ei::unitview::Spot> Spots;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		// UnitFog.relevant_for: the units the party sees; world.is_enemy(u, caster).
		if (!IsVisibleEnemy(**It, *Caster, Player))
		{
			continue;
		}
		Units.Add(*It);
		Spots.push_back({It->GetActorLocation().X, It->GetActorLocation().Y});
	}
	// CL-344: the pick a guest's quick cast makes too.
	const int32 Best = ei::unitview::nearest({Caster->GetActorLocation().X, Caster->GetActorLocation().Y}, Spots);
	return Best >= 0 ? Units[Best] : nullptr;
}

void AEIPlayerController::UseSpell(int32 Slot, bool bNow)
{
	FieldUseSpell(Slot, bNow);  // SpellSlots.use, shared with the guest's seat
}

uint64 AEIPlayerController::SeatQuickEnemy(uint64 Caster)
{
	return KeyOf(NearestEnemy(UnitByKey(Caster)));
}

bool AEIPlayerController::SeatAimPending(uint64 Target, const FVector* Ground, bool bPreviewOnly)
{
	return CastOn(UnitByKey(Target), Ground, bPreviewOnly);
}

// The host's belt primitives (FieldBeltUse, EIFieldSeat.cpp); the holder and its cell are FieldBeltItem's (CL-357).
AEIUnit* AEIPlayerController::BeltHolder() const
{
	// The shared rule's holder (EIEquipmentView::BeltCell reads the same view), resolved to this seat's unit.
	const FEIEquipmentView View = EIEquipmentView::Read(const_cast<AEIPlayerController*>(this));
	return View.Ready ? View.Native.Get() : nullptr;
}

bool AEIPlayerController::SeatBeltUseNow(uint64 Holder, const FString& Item, int32 Slot, bool bInPlace)
{
	// The one use-now order, a guest's too (ONE-belt).
	AEIUnit* U = UnitByKey(Holder);
	return U && EIBeltCast::UseNow(*U, Item, Slot, bInPlace);
}

FEISeatBeltChoice AEIPlayerController::SeatBeltIdentity() const
{
	return {KeyOf(PendingBeltUnit.Get()), PendingBelt, PendingBeltSlot};
}

void AEIPlayerController::SeatArmBelt(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot)
{
	PendingSpell = Spell;
	PendingBelt = Item;
	PendingBeltSlot = Slot;
	PendingBeltUnit = UnitByKey(Holder);
}

bool AEIPlayerController::CastOn(AEIUnit* Clicked, const FVector* Ground, bool bPreviewOnly, bool bInPlace)
{
	// A picked belt item: its holder casts its spell (pending_target modes 3 / 4).
	const bool bBelt = !PendingBelt.IsEmpty();
	// A weak reference can still be live after the holder left our party.
	if (bBelt && (!SeatBeltAllowed() || !FieldBeltTarget(bPreviewOnly))) return false;
	AEIUnit* Caster = bBelt ? PendingBeltUnit.Get() : UnitByKey(FieldLearnedCaster(PendingSpell));
	bInPlace |= FieldCastInPlace();
	if (!Caster || PendingSpell.IsEmpty()) return false;
	// Each order validates the caster, spell and target for both the click and the remote request.
	const auto CastOrder = bBelt
		? EIBeltCast::OrderBelt(*Caster, PendingBelt, Clicked, Ground, bInPlace, bPreviewOnly, PendingBeltSlot)
		: EIBeltCast::OrderSpell(*Caster, PendingSpell, Clicked, Ground, bInPlace, bPreviewOnly);
	if (!CastOrder.bOk || bPreviewOnly) return CastOrder.bOk;
	CastOrder.ShowMarks(*Caster, 0);
	++SpellCasts;
	if (bBelt)
	{
		++BeltCasts;
		PendingBelt.Reset();
	}
	else
	{
		FieldSpellSubmitted(KeyOf(Caster), CastOrder.bUnit ? KeyOf(Clicked) : 0, CastOrder.Spell,
			FVector2D(Caster->GetActorLocation()), FVector2D(CastOrder.At));
	}
	OrderPoint = CastOrder.At;
	OrderTime = GetWorld()->GetRealTimeSeconds();
	return true;
}


void AEIPlayerController::SeatRoster(FEISeatRoster& Out) const
{
	for (const TWeakObjectPtr<AEIUnit>& U : Party) Out.Units.push_back(KeyOf(U.Get()));
}

void AEIPlayerController::SeatSelectedKeys(std::vector<uint64>& Out) const
{
	for (const TWeakObjectPtr<AEIUnit>& U : Selected) Out.push_back(KeyOf(U.Get()));
}

const ei::unitview::Record* AEIPlayerController::SeatMemberView(uint64 Unit, ei::unitview::Record& Local, EEISeatView Fields) const
{
	const auto* Body = UnitByKey(Unit);
	if (!Body || Body->GetWorld() != GetWorld()) return nullptr;
	const ei::unitview::Identity Identity{Unit, HUDContext().epoch, 1, EICoopCommand::Commander(Body)};
	if (Fields == EEISeatView::Panel)
	{
		Local = EIUnitView::ReadLocalPortrait(*Body);
		Local.identity = Identity;
	}
	else
	{
		const bool bOrders = Fields == EEISeatView::Orders;
		EIUnitView::ReadMember(*Body, Identity, true, Local, bOrders);
		if (bOrders) Local.targetTraits = EIUnitView::TargetTraits(*Body, this);
	}
	return &Local;
}

bool AEIPlayerController::SeatWorldLoaded() const
{
	return true;  // the authority's world is this one
}

uint64 AEIPlayerController::SeatHeroKey() const
{
	return KeyOf(AEIPlayGameMode::MainHero(this));
}

void AEIPlayerController::RefreshHUD()
{
	const auto Context = HUDContext();
	ei::unitview::Record Local;
	Selected.RemoveAll([&](const TWeakObjectPtr<AEIUnit>& Ref)
	{
		auto* Unit = Ref.Get();
		if (!Unit) return true;
		if (ei::coophud::keepSelected(SeatMemberView(KeyOf(Unit), Local, EEISeatView::Member), Context)) return false;
		Unit->SetSelected(false);
		return true;
	});
}

void AEIPlayerController::SeatWriteSelection(const std::vector<uint64>& Units)
{
	ClearSelection();
	for (const uint64 Id : Units) AddToSelection(UnitByKey(Id));
}

int32 AEIPlayerController::SeatClockMask() const
{
	return ei::netmenu::PermAll;  // the local authority owns its clock
}

bool AEIPlayerController::SeatClockEnabled() const
{
	const auto* ClockMode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return AEICoopSessionPlayGameMode::ClockOn(this) && !(ClockMode && ClockMode->PresentationHoldsWorld());
}

void AEIPlayerController::ApplyClockSector(int32 Sector)
{
	AEIPlayGameMode* ClockMode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	if (ClockMode) ClockMode->ClockTakesPause();
	YieldScreenPause();
	if (Sector == 0)
	{
		if (ClockMode) ClockMode->bClockKey = true;
		SetPause(!IsPaused());
		if (ClockMode) ClockMode->bClockKey = false;
		return;
	}
	SetPause(false);
	GameSpeed = Sector - 1;
	// Session.field_speed: the choice outlives this level (SyncClock restores it).
	if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this))
	{
		Campaign->FieldSpeed = GameSpeed;
	}
	UEIHostilitySubsystem::SetFieldSpeed(this, GameSpeed);
}

void AEIPlayerController::ApplyPartyGait(const TArray<TWeakObjectPtr<AEIUnit>>& Units, int32 Gait)
{
	for (const TWeakObjectPtr<AEIUnit>& W : Units)
	{
		if (AEIUnit* U = W.Get())
		{
			U->SetGait(Gait);
		}
	}
}

AEICameraPawn* AEIPlayerController::CameraPawn() const
{
	return Cast<AEICameraPawn>(GetPawn());
}

void AEICampaignViewController::FieldCameraWheel(float Notches)
{
	if (Notches == 0.f) return;
	if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD()); Hud && Hud->IsJournalOpen())
	{
		Hud->WheelJournal(FMath::RoundToInt(Notches));
		return;
	}
	AEICameraPawn* Cam = SeatCamera();
	if (!Cam || FieldCameraBlocked()) return;
	const int32 ViewMode = DirectViewMode();
	if (ViewMode > 1)
	{
		if (ViewMode == 2 && FieldDirectControlAllowed()) Cam->DirectZoom(Notches);
		return;
	}
	// The original style's wheel: the 1.05 step's exponent times the CD zoom speed (CL-255); a pad's zoom keeps its own.
	Cam->Zoom(Notches * (Cam->ModernStyle() ? ei::controls::speedFactor(EIOptions::Get("cam_zoom_speed")) : ei::camera::ZoomSpeed));
}

void AEIPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (EIServer::Requested()) return;
	RefreshHUD();
	FieldKeepRevivedFocus();
	FieldRunFrame(DeltaTime, [this, DeltaTime]
	{
		SyncClock();
		TickExits(DeltaTime);
		ControlsSmoke();
		DirectSmokeInput();
		DirectMeleeSmoke();
		DirectEscapeSmoke();
		DirectMusicSmoke();
		StanceAttackSmoke();
		DirectRangedSmoke();
		DirectMotionSmoke();
		return true;
	}, [this] { AimWheelSmoke(); });
}

AEIUnit* AEIPlayerController::UnitUnderCursor() const
{
	return UnitByKey(FieldPointerUnit());
}

void AEIPlayerController::ClearSelection()
{
	for (const TWeakObjectPtr<AEIUnit>& U : Selected)
	{
		if (U.IsValid())
		{
			U->SetSelected(false);
		}
	}
	Selected.Reset();
}

bool AEIPlayerController::CommandsUnit(const AEIUnit* Unit) const
{
	return EICoopCommand::Commands(SeatLocalPlayer(), Unit);
}

void AEIPlayerController::AddToSelection(AEIUnit* Unit)
{
	if (Unit && CommandsUnit(Unit) && Unit->IsAlive() && !Selected.Contains(Unit))
	{
		Selected.Add(Unit);
		Unit->SetSelected(true);
	}
}

void AEIPlayerController::SelectOnly(AEIUnit* Unit)
{
	ClearSelection();
	AddToSelection(Unit);
}

void AEIPlayerController::SetParty(const TArray<AEIUnit*>& Units)
{
	Party.Reset();
	for (AEIUnit* U : Units)
	{
		Party.Add(U);
	}
}

void AEIPlayerController::AddMember(AEIUnit* Unit)
{
	Party.AddUnique(Unit);
}

void AEIPlayerController::RemoveMember(AEIUnit* Unit)
{
	Party.Remove(Unit);
	// PAR-54f4b75: a selected unit that leaves the party (dismissed, released, handed to a guest) is deselected too,
	// as SeatSelectClicked pairs them; its flag kept it drawn selected (white, outline, triangle, minimap) for good.
	if (Selected.Remove(Unit) > 0 && Unit) Unit->SetSelected(false);
}

void AEIPlayerController::SelectMember(int32 Index)
{
	SelectMemberKey(Index, FieldShiftHeld());  // the seats' shared select1..3 (EIFieldSeat.cpp)
}

int32 AEIPlayerController::FormationChecks = 0;

FVector2D AEIPlayerController::GroupOffset(int32 Index)
{
	const ei::Vec2 O = ei::play::groupOffset(Index);
	return FVector2D(O.x, O.y) * 100.0f;
}

bool AEIPlayerController::Obeys(const AEIUnit* Unit, const char* Order)
{
	return Unit && !(Unit->bScriptBlocked && ei::play::blockRefuses(Order, false));
}

float AEIPlayerController::IssueAttackOrder(AEIUnit& Unit, AEIUnitAI& AI, AEIUnit& Foe, int32 Aim, bool bRun,
	bool bAck, int32* BigAttackCount)
{
	const float Reach = AI.OrderReach(&Foe);
	DoubleStand(&Unit, bRun, Foe.GetActorLocation(), Reach);
	if (bAck && ei::acks::bigAttack(Foe.Level(), Unit.Level()))
	{
		if (BigAttackCount) ++*BigAttackCount;
		UEIAudioSubsystem::Ack(&Unit, ei::acks::BIG_ATTACK);
	}
	AI.OrderAttack(&Foe, Aim, bRun);
	if (bAck) UEIAudioSubsystem::Ack(&Unit, ei::acks::ATTACK);
	return Reach;
}

FVector AEIPlayerController::IssueGroundOrder(AEIUnit& Unit, const FVector& Center, int32 Slot, const ei::controls::Circle& Limit,
	bool bRun, TOptional<int32> SwarmAim, TSharedPtr<FEIGroupMove> Group)
{
	// CL-566: a player's order to a unit standing still steps it in this frame (every seat's one order path).
	UEIGridNav::FFirstStepNow FirstStep(UEIGridNav::Get(&Unit));
	FVector2D Offset = FVector2D::ZeroVector;
	{
		// PAR-db92669 (Q-180, owner 2026-12-09): a move order's member heads 1 m from the click in the direction it stands
		// from the click's movers' centre (game.exe FormationOffsets 0x66fd30), so the party keeps its arrangement; the
		// shifted point only when a path from the click reaches it within twice its distance (0x5d37e0), else the click.
		// Before: Godot's 1.6 m hex ring by selection order. One rule for a move and a swarm on every seat: a guest's
		// click has the same group.
		if (Group && Group->Members.Num() >= 2)
		{
			const FVector At = EILogicAt(&Unit);
			const ei::Vec2 O = ei::play::formationOffset({float(At.X / 100.), float(-At.Y / 100.)},
				{float(Group->Centre.X / 100.), float(-Group->Centre.Y / 100.)}, Group->Members.Num());
			const FVector Shifted = Center + FVector(O.x * 100., -O.y * 100., 0.);
			EINavQuery::FPathOptions Options;
			Options.LimitM = ei::play::formationLimit(O);
			EINavQuery::FPath Route;
			if (Options.LimitM > 0.0 && EINavQuery::FindPath(&Unit, &Unit, Center, Shifted, Options, Route) && Route.bFits)
				Offset = FVector2D(O.x, O.y) * 100.0f;
			++FormationChecks;
		}
	}
	FVector To = Center + FVector(Offset.X, -Offset.Y, 0);
	float EX = float(To.X / 100.), EY = float(-To.Y / 100.);
	ei::controls::clampToCircle(Limit, EX, EY);
	To.X = EX * 100.;
	To.Y = -EY * 100.;
	if (SwarmAim.IsSet())
	{
		if (bRun && Unit.Stance != ei::play::StanceStand) Unit.SetStance(ei::play::StanceStand);
		CastChecked<AEIUnitAI>(Unit.GetController())->OrderSwarm(To, Center, bRun, SwarmAim.GetValue());
	}
	else if (Group)
	{
		TGuardValue<int32> Starting(Group->StartingSlot, Group->Members.IndexOfByKey(&Unit));
		Unit.MoveTo(To, bRun, Group);
	}
	else Unit.MoveTo(To, bRun);
	// Session "move": the order keeps the circle, and a step out of it on the way fails it (AUD-d088680). An open
	// exit's click carries none (MoveOrderLimit).
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(Unit.GetController())) AI->LimitOrderToCircle(Limit);
	return To;
}

int32 AEIPlayerController::ApplyGroundSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Units, const FVector& Goal, bool bRun,
	int32 Exit, TOptional<int32> SwarmAim, int64 CommandOwner)
{
	// CL-389: Session.apply_command's ground order, the one rule a guest's command runs too (EICoopCommand::Execute):
	// its members, the click's group and each member's order.
	TSharedPtr<FEIGroupMove> Group;
	// PAR-db92669: a swarm's movers are a group too, for their formation points only (OrderSwarm takes no group).
	Group = EICoopCommand::GroundGroup(Units, SwarmAim.IsSet());
	int32 Slot = 0;
	for (const auto& U : Units)
	{
		if (!EICoopCommand::CanGroundMove(U.Get(), SwarmAim.IsSet())) continue;
		const auto To = EICoopCommand::GroundMemberOrder(*U.Get(), Goal, Slot, Exit, bRun, SwarmAim, Group, true, CommandOwner, this);
		if (!To) continue;
		++Slot;
		if (!CommandOwner && !SwarmAim.IsSet()) LastMoveGoal = To.GetValue();
	}
	return Slot;
}

void AEIPlayerController::ShowOrderMarks(AEIUnit* Unit, const FVector& At, int32 Mode, float ReachCm, int64 CommandOwner, const FString& Spell,
	bool bSpellOnUnit)
{
	if (!Unit) return;
	if (CommandOwner > 0)
	{
		if (auto* Session = UEICoopSessionSubsystem::Get(Unit)) Session->SendGuestOrderMarks(CommandOwner,Unit,At,Mode,ReachCm,Spell,bSpellOnUnit);
		return;
	}
	if (AEIOrderMarks* Marks = AEIOrderMarks::Find(Unit))
	{
		Marks->ShowOrder(Unit, At, Mode, ReachCm, Spell, bSpellOnUnit);
	}
}

bool AEIPlayerController::LastOrder(FVector& OutPoint, float& OutAge) const
{
	OutPoint = OrderPoint;
	OutAge = float(GetWorld()->GetRealTimeSeconds() - OrderTime);
	return OutAge < 1.0f;
}

FEISeatCharacter AEIPlayerController::SeatCharacter(uint64 Unit) const
{
	return {UnitByKey(Unit), nullptr, nullptr, true};
}

AEICameraPawn* AEIPlayerController::SeatCamera() const { return CameraPawn(); }
bool AEIPlayerController::SeatVillage() const { return UEIBriefingSubsystem::IsVillage(this); }

bool AEIPlayerController::SeatSubmitOrder(const ei::coop::Command& Command, const FVector* Ground)
{
	if (Ground)
	{
		TArray<TWeakObjectPtr<AEIUnit>> Units;
		Units.Add(UnitByKey(Command.actor));
		for (const auto Id : Command.additionalActors) Units.Add(UnitByKey(Id));
		const bool bSwarm = Command.action == ei::coop::Action::Swarm;
		const int32 Exit = bSwarm ? -1 : Command.aim;
		const int32 Count = ApplyGroundSelection(Units, *Ground, Command.run, Exit,
			bSwarm ? TOptional<int32>(Command.aim) : TOptional<int32>(), 0);
		NoteMoveOrder(*Ground, Count > 0, Exit >= 0);
		return Count > 0;
	}
	if (EICoopCommand::IsPadOrder(Command.action))
	{
		// A local key is an object index. Keep a weak binding so release cannot reach a recycled index.
		const bool bRelease = Command.action == ei::coop::Action::PadRelease;
		AEIUnit* Leader = UnitByKey(Command.actor);
		if (bRelease)
		{
			if (PadWalker.Get() != Leader) return false;
			PadWalker.Reset();
		}
		FVector Goal;
		if (!Leader || !EICoopCommand::Commands(0, Leader)
			|| !ApplyPadOrder(GetWorld(), Leader, Command, Goal)) return false;
		if (!bRelease)
		{
			PadWalker = Leader;
			if (const auto* Day = UEIDaylightSubsystem::Get(this); Day && Day->Zone.type == "brief")
				NoteMoveOrder(Goal, true, false);
		}
		return true;
	}
	return EICoopCommand::IssueUnitOrder(UnitByKey(Command.actor), UnitByKey(Command.target), Command, true, 0, this);
}
