#include "EIPlayerController.h"
#include "EIHostilitySubsystem.h"
#include "EIFieldInput.h"
#include "EICoopFrontend.h"
#include "EIMessageBox.h"
#include "EINetworkPanel.h"
#include "EISaveScreens.h"
#include "EIGamepadSubsystem.h"
#include "EIFigurePick.h"
#include "EIFormats_field_input.h"
#include "EILoadingScreen.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionSubsystem.h"
#include "EITouchActions.h"

#include "EIFormats_shops.h"

#include "EIAudioSubsystem.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EIDirectAim.h"
#include "EIHUD.h"
#include "EIWiki.h"

#include "EILever.h"

#include "EICameraPawn.h"
#include "EIGfxDetect.h"
#include <utility>
#include "EICampaignSubsystem.h"
#include "EIFormats.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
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
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EICoopSessionPlayGameMode.h"
#include "EIFormats_options.h"
#include "Misc/ScopeExit.h"
#include "EIOrderMarks.h"
#include "EISideQuestsPanel.h"
#include "EIFormats_marks.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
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
	// 1286, 1754). The host's cursor pick skipped its driven unit only in mouse look; a guest's (HUDUnitAt) always
	// skipped its driven entity, so with Tab's pointer it could not hover or click its own leader.
	return FieldMouseLook() ? FieldDirectLeader() : 0;
}

void AEICampaignViewController::PlaceCursor(int32 X, int32 Y)
{
	// Either seat: the warp is no mouse use (pad_ui.gd PadInput.ignore_mouse_until) and the point is kept.
	if (ei::enemybars::InputUse* Use = SeatInputUse()) Use->ignoreMouseUntil = FPlatformTime::Seconds() + 0.2;
	SetMouseLocation(X, Y);
	PlacedCursor = FVector2D(X, Y);
}

bool AEIPlayerController::CursorPosition(float& X, float& Y) const
{
	return FieldPointerAt(X, Y);
}

UInputAction* AEIPlayerController::MakeAction(const TCHAR* Name, int32 ValueType, bool bWhenPaused)
{
	UInputAction* A = NewObject<UInputAction>(this, Name);
	A->ValueType = EInputActionValueType(ValueType);
	A->bTriggerWhenPaused = bWhenPaused;
	Actions.Add(A);
	return A;
}

void AEIPlayerController::BeginPlay()
{
	Super::BeginPlay();
	// TouchActions (ui/touch_actions.gd) in a play world: the install a guest's presentation runs too (CL-386).
	if (GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
	{
		FieldTouchActions(TouchActions, [this] { return SNew(SEITouchActions).Controller(this); });
	}
	RegisterInputDeviceObserver();
	// Option control_mode: the view the player chose (F6 keeps it, âœ“ changes it).
	DirectMode = ei::camera::viewFor(EIOptions::Get("control_mode"), false);
	if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this)) Campaign->LocalViewMode = DirectMode;
	// The field's input mode with the confine_mouse lock, as a guest's presentation sets it (CL-386).
	FieldInputMode();
}

void AEIPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	PanAction = MakeAction(TEXT("IA_Pan"), int32(EInputActionValueType::Axis2D), true);
	ZoomAction = MakeAction(TEXT("IA_Zoom"), int32(EInputActionValueType::Axis1D), true);
	TurnAction = MakeAction(TEXT("IA_Turn"), int32(EInputActionValueType::Axis1D), true);
	ClickAction = MakeAction(TEXT("IA_Click"), int32(EInputActionValueType::Boolean), true);
	FollowAction = MakeAction(TEXT("IA_Follow"), int32(EInputActionValueType::Boolean), true);
	QuickSaveAction = MakeAction(TEXT("IA_QuickSave"), int32(EInputActionValueType::Boolean), true);
	QuickLoadAction = MakeAction(TEXT("IA_QuickLoad"), int32(EInputActionValueType::Boolean), true);
	ScienceAction = MakeAction(TEXT("IA_UseScience"), int32(EInputActionValueType::Boolean), true);
	FollowOrderAction = MakeAction(TEXT("IA_FollowOrder"), int32(EInputActionValueType::Boolean), true);
	AggressionAction = MakeAction(TEXT("IA_Aggression"), int32(EInputActionValueType::Boolean), true);
	JournalAction = MakeAction(TEXT("IA_Journal"), int32(EInputActionValueType::Boolean), true);
	InventoryAction = MakeAction(TEXT("IA_Inventory"), int32(EInputActionValueType::Boolean), true);
	LogActions[0] = MakeAction(TEXT("IA_LogMessages"), int32(EInputActionValueType::Boolean), true);
	LogActions[1] = MakeAction(TEXT("IA_LogItems"), int32(EInputActionValueType::Boolean), true);
	for (int32 I = 0; I < 4; ++I)
	{
		InfoActions[I] = MakeAction(*FString::Printf(TEXT("IA_UnitInfo%d"), I + 1), int32(EInputActionValueType::Boolean), true);
	}
	MinimapAction = MakeAction(TEXT("IA_Minimap"), int32(EInputActionValueType::Boolean), true);
	NorthAction = MakeAction(TEXT("IA_CameraNorth"), int32(EInputActionValueType::Boolean), true);
	JournalPageUpAction = MakeAction(TEXT("IA_JournalPageUp"), int32(EInputActionValueType::Boolean), true);
	JournalPageDownAction = MakeAction(TEXT("IA_JournalPageDown"), int32(EInputActionValueType::Boolean), true);
	static const TCHAR* ClockNames[3] = {TEXT("IA_ClockPause"), TEXT("IA_ClockNormal"), TEXT("IA_ClockFast")};
	for (int32 I = 0; I < 3; ++I)
	{
		ClockActions[I] = MakeAction(ClockNames[I], int32(EInputActionValueType::Boolean), true);
	}
	ObjectivesAction = MakeAction(TEXT("IA_Objectives"), int32(EInputActionValueType::Boolean), true);
	static const TCHAR* GaitNames[4] = {TEXT("IA_Crawl"), TEXT("IA_Sneak"), TEXT("IA_Walk"), TEXT("IA_Run")};
	for (int32 I = 0; I < 4; ++I)
	{
		GaitActions[I] = MakeAction(GaitNames[I], int32(EInputActionValueType::Boolean), true);
	}
	static const TCHAR* SpellNames[8] = {TEXT("IA_Spell1"), TEXT("IA_Spell2"), TEXT("IA_Spell3"), TEXT("IA_Spell4"),
		TEXT("IA_Spell5"), TEXT("IA_Spell6"), TEXT("IA_Spell7"), TEXT("IA_Spell8")};
	for (int32 I = 0; I < 8; ++I)
	{
		SpellActions[I] = MakeAction(SpellNames[I], int32(EInputActionValueType::Boolean), true);
	}
	static const TCHAR* BeltNames[4] = {TEXT("IA_Item1"), TEXT("IA_Item2"), TEXT("IA_Item3"), TEXT("IA_Item4")};
	for (int32 I = 0; I < 4; ++I)
	{
		BeltActions[I] = MakeAction(BeltNames[I], int32(EInputActionValueType::Boolean), true);
	}
	const TCHAR* MemberNames[3] = {TEXT("IA_Select1"), TEXT("IA_Select2"), TEXT("IA_Select3")};
	for (int32 I = 0; I < 3; ++I)
	{
		MemberActions[I] = MakeAction(MemberNames[I], int32(EInputActionValueType::Boolean), true);
	}
	for (int32 I = 0; I < 4; ++I)
	{
		ViewActions[I] = MakeAction(*FString::Printf(TEXT("IA_CameraView%d"), I + 1), int32(EInputActionValueType::Boolean), true);
		WeaponActions[I] = MakeAction(*FString::Printf(TEXT("IA_Weapon%d"), I + 1), int32(EInputActionValueType::Boolean), true);
	}
	SelectAllAction = MakeAction(TEXT("IA_SelectAll"), int32(EInputActionValueType::Boolean), true);
	TutorialAction = MakeAction(TEXT("IA_Tutorial"), int32(EInputActionValueType::Boolean), true);
	SideQuestsAction = MakeAction(TEXT("IA_SideQuests"), int32(EInputActionValueType::Boolean), true);

	Context = NewObject<UInputMappingContext>(this, TEXT("IMC_Campaign"));
	// A 2D pan axis from four keys: X from A/D, Y from W/S (swizzled), negated where needed.
	auto MapPan = [this](const FKey& Key, bool bSwizzle, bool bNegate)
	{
		FEnhancedActionKeyMapping& M = Context->MapKey(PanAction, Key);
		if (bSwizzle)
		{
			M.Modifiers.Add(NewObject<UInputModifierSwizzleAxis>(this));
		}
		if (bNegate)
		{
			M.Modifiers.Add(NewObject<UInputModifierNegate>(this));
		}
	};
	MapPan(EKeys::D, false, false);
	MapPan(EKeys::A, false, true);
	MapPan(EKeys::W, true, false);
	MapPan(EKeys::S, true, true);
	MapPan(EKeys::Right, false, false);
	MapPan(EKeys::Left, false, true);
	MapPan(EKeys::Up, true, false);
	MapPan(EKeys::Down, true, true);
	Context->MapKey(ZoomAction, EKeys::MouseWheelAxis);
	// camera_rotate_left / right: Q / E (WASD layout), Delete / End (remake defaults).
	Context->MapKey(TurnAction, EKeys::E);
	Context->MapKey(TurnAction, EKeys::End);
	Context->MapKey(TurnAction, EKeys::Q).Modifiers.Add(NewObject<UInputModifierNegate>(this));
	Context->MapKey(TurnAction, EKeys::Delete).Modifiers.Add(NewObject<UInputModifierNegate>(this));
	Context->MapKey(ClickAction, EKeys::LeftMouseButton);
	Context->MapKey(FollowAction, EKeys::Home);
	Context->MapKey(QuickSaveAction, EKeys::F5);
	Context->MapKey(QuickLoadAction, EKeys::F8);
	Context->MapKey(ScienceAction, EKeys::T);
	Context->MapKey(FollowOrderAction, EKeys::F);
	Context->MapKey(AggressionAction, EKeys::R);
	Context->MapKey(JournalAction, EKeys::J);
	Context->MapKey(InventoryAction, EKeys::B);
	Context->MapKey(LogActions[0], EKeys::L);
	Context->MapKey(LogActions[1], EKeys::K);
	Context->MapKey(InfoActions[0], EKeys::Comma);
	Context->MapKey(InfoActions[1], EKeys::Period);
	Context->MapKey(InfoActions[2], EKeys::Slash);
	Context->MapKey(InfoActions[3], EKeys::Apostrophe);
	Context->MapKey(MinimapAction, EKeys::M);
	Context->MapKey(NorthAction, EKeys::N);
	Context->MapKey(JournalPageUpAction, EKeys::PageUp);
	Context->MapKey(JournalPageDownAction, EKeys::PageDown);
	// keyboard.ini "SPACE pause", "KP_MINUS decel", "KP_PLUS accel" and "TAB obj"
	// (the clock's sectors; 1-8 are the spell keys).
	Context->MapKey(ClockActions[0], EKeys::SpaceBar);
	Context->MapKey(ClockActions[1], EKeys::Subtract);
	Context->MapKey(ClockActions[2], EKeys::Add);
	Context->MapKey(ObjectivesAction, EKeys::Tab);
	Context->MapKey(GaitActions[0], EKeys::V);
	Context->MapKey(GaitActions[1], EKeys::C);
	Context->MapKey(GaitActions[2], EKeys::X);
	Context->MapKey(GaitActions[3], EKeys::Z);
	Context->MapKey(MemberActions[0], EKeys::F1);
	Context->MapKey(MemberActions[1], EKeys::F2);
	Context->MapKey(MemberActions[2], EKeys::F3);
	for (int32 I = 0; I < 8; ++I)
	{
		Context->MapKey(SpellActions[I], SpellKey(I));
	}
	for (int32 I = 0; I < 4; ++I)
	{
		Context->MapKey(BeltActions[I], BeltKey(I));
	}
	// keyboard.ini F9-F12 camera1..4, F4 select_all; the WASD layout's 9 0 - + weapon1..4.
	const FKey ViewKeys[4] = {EKeys::F9, EKeys::F10, EKeys::F11, EKeys::F12};
	const FKey WeaponKeys[4] = {EKeys::Nine, EKeys::Zero, EKeys::Hyphen, EKeys::Equals};
	for (int32 I = 0; I < 4; ++I)
	{
		Context->MapKey(ViewActions[I], ViewKeys[I]);
		Context->MapKey(WeaponActions[I], WeaponKeys[I]);
	}
	Context->MapKey(SelectAllAction, EKeys::F4);
	Context->MapKey(TutorialAction, EKeys::H);
	Context->MapKey(SideQuestsAction, EKeys::G);
	// The player's key map (the Options screen) over these defaults.
	DirectContext = NewObject<UInputMappingContext>(this, TEXT("IMC_DirectKeys"));
	DirectBlockAction = MakeAction(TEXT("IA_DirectBlock"), int32(EInputActionValueType::Boolean), true);
	DefaultMappings = Context->GetMappings();
	ApplyKeyBindings();

	if (UEnhancedInputComponent* Input = Cast<UEnhancedInputComponent>(InputComponent))
	{
		Input->BindAction(PanAction, ETriggerEvent::Triggered, this, &AEIPlayerController::OnPan);
		Input->BindAction(PanAction, ETriggerEvent::Completed, this, &AEIPlayerController::OnPan);
		Input->BindAction(ZoomAction, ETriggerEvent::Triggered, this, &AEIPlayerController::OnZoom);
		Input->BindAction(TurnAction, ETriggerEvent::Triggered, this, &AEIPlayerController::OnTurn);
		Input->BindAction(TurnAction, ETriggerEvent::Completed, this, &AEIPlayerController::OnTurn);
		Input->BindAction(ClickAction, ETriggerEvent::Started, this, &AEIPlayerController::OnClickStart);
		Input->BindAction(ClickAction, ETriggerEvent::Completed, this, &AEIPlayerController::OnClickEnd);
		// Game._key_action: every field key runs the seats' shared FieldKeyAction (EIFieldSeat.cpp), as a guest's do.
		const auto Key = [this, Input](UInputAction* Action, const FString& Name)
		{
			if (Action) Input->BindActionValueLambda(Action, ETriggerEvent::Started, [this, Name](const FInputActionValue&) { FieldKeyAction(Name); });
		};
		Key(FollowAction, TEXT("camera_track"));
		Key(ScienceAction, TEXT("use_science"));
		Key(FollowOrderAction, TEXT("follow"));
		Key(AggressionAction, TEXT("swarm"));
		Key(InventoryAction, TEXT("inventory"));
		Key(JournalAction, TEXT("journal"));
		Key(ClockActions[0], TEXT("pause"));
		Key(ClockActions[1], TEXT("decel"));
		Key(ClockActions[2], TEXT("accel"));
		for (int32 I = 0; I < 8; ++I) Key(SpellActions[I], FString::Printf(TEXT("spell%d"), I + 1));
		for (int32 I = 0; I < 4; ++I) Key(BeltActions[I], FString::Printf(TEXT("item%d"), I + 1));
		for (int32 I = 0; I < 2; ++I) Key(LogActions[I], FString::Printf(TEXT("w_text%d"), I + 1));
		for (int32 I = 0; I < 4; ++I) Key(InfoActions[I], FString::Printf(TEXT("w_info%d"), I + 1));
		Key(MinimapAction, TEXT("w_minimap"));
		Key(NorthAction, TEXT("camera_norm"));
		Key(ObjectivesAction, TEXT("obj"));
		Key(JournalPageUpAction, TEXT("journal_up"));
		Key(JournalPageDownAction, TEXT("journal_down"));
		static const TCHAR* const Gaits[] = {TEXT("crawl"), TEXT("sneak"), TEXT("walk"), TEXT("run")};
		for (int32 I = 0; I < 4; ++I) Key(GaitActions[I], Gaits[I]);
		Key(QuickSaveAction, TEXT("quicksave"));
		Key(QuickLoadAction, TEXT("quickload"));
		for (int32 I = 0; I < 3; ++I) Key(MemberActions[I], FString::Printf(TEXT("select%d"), I + 1));
		for (int32 I = 0; I < 4; ++I)
		{
			Key(ViewActions[I], FString::Printf(TEXT("camera%d"), I + 1));
			Key(WeaponActions[I], FString::Printf(TEXT("weapon%d"), I + 1));
		}
		Key(SelectAllAction, TEXT("select_all"));
		Key(TutorialAction, TEXT("tutorial_script"));
		Key(SideQuestsAction, TEXT("side_quests"));
	}
	if (ULocalPlayer* LP = GetLocalPlayer())
	{
		if (UEnhancedInputLocalPlayerSubsystem* Sub = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
		{
			Sub->AddMappingContext(Context, 0);
		}
	}
}

bool AEIPlayerController::HeldCtrl() const
{
	return IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
}

void AEIPlayerController::SmokeClick()
{
	const FInputActionValue V;
	OnClickStart(V);
	OnClickEnd(V);
}

void AEIPlayerController::AimKeyPressed(int32 I)
{
	FieldAimKeyPressed(I);
}

int32 AEIPlayerController::HeldAim() const
{
	return FieldHeldAim();
}

void AEIPlayerController::ToggleAggression()
{
	FieldToggleAggression();
}

int32 AEIPlayerController::SeatSelectionAggression() const
{
	// The seat's own selected units' flags; the fold is shared (ei::controls::selectionAggression, CL-380).
	std::vector<bool> Flags;
	for (const TWeakObjectPtr<AEIUnit>& U : Selected)
		if (U.IsValid() && U->bPlayerUnit) Flags.push_back(U->bAggressive);
	return ei::controls::selectionAggression(Flags);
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
	AEIUnit* U = Cast<AEIUnit>(SeatDirectBody(FieldDirectLeader()));
	return U && U->HasTraining() ? U : nullptr;
}

bool AEIPlayerController::IsVisibleEnemy(const AEIUnit& Candidate, const AEIUnit& Caster)
{
	if (&Candidate == &Caster || !Candidate.IsAlive() || Candidate.bFogged || Candidate.bScriptHidden) return false;
	const auto* AI = Cast<AEIUnitAI>(Candidate.GetController());
	return AI && AI->IsHostile(&Caster);
}

AEIUnit* AEIPlayerController::NearestEnemy(AEIUnit* Caster)
{
	UWorld* World = Caster ? Caster->GetWorld() : nullptr;
	if (!World) return nullptr;
	TArray<AEIUnit*> Units;
	std::vector<ei::unitview::Spot> Spots;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		// UnitFog.relevant_for: the units the party sees; world.is_enemy(u, caster).
		if (!IsVisibleEnemy(**It, *Caster))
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

bool AEIPlayerController::SeatSpellSlot(uint64 Caster, int32 Slot, FString& Spell, bool& bUsable, std::vector<ei::unitview::SpellNeed>& Needs)
{
	AEIUnit* U = Cast<AEIUnit>(SeatDirectBody(Caster));  // the caster's unit (FieldDirectLeader's key, CL-450)
	if (!U || !U->HasTraining() || Slot < 0 || Slot >= FMath::Min(8, U->Spells.Num())) return false;
	Spell = U->Spells[Slot];
	bUsable = U->CanUseSpell(Spell);
	if (!bUsable) Needs = U->SpellNeeds(Spell);
	return true;
}

bool AEIPlayerController::SeatSpellHasEnemy(uint64 Caster) const
{
	AEIUnit* U = SpellCaster();
	return U && const_cast<AEIPlayerController*>(this)->NearestEnemy(U);
}

bool AEIPlayerController::SeatCastNow(uint64 Caster, const FString& Spell, bool bOffensive)
{
	AEIUnit* U = SpellCaster();
	AEIUnit* T = U && bOffensive ? NearestEnemy(U) : U;
	if (!T) return false;
	// The picked choice has ended (FieldUseSpell): CastOn casts this spell, not a picked belt item.
	PendingSpell = Spell;
	const bool bCast = CastOn(T, nullptr);
	PendingSpell.Reset();
	return bCast;
}

void AEIPlayerController::SeatPickSpell(uint64 Caster, const FString& Spell)
{
	PendingSpell = Spell;
	PendingBelt.Reset();
	++SpellPicks;
}

void AEIPlayerController::UseBelt(int32 Slot, bool bNow)
{
	FieldBeltUse(Slot, bNow);
}

// The host's belt primitives (FieldBeltUse, EIFieldSeat.cpp); the holder and its cell are FieldBeltItem's (CL-357).
AEIUnit* AEIPlayerController::BeltHolder() const
{
	// The shared rule's holder (EIEquipmentView::BeltCell reads the same view), resolved to this seat's unit.
	const FEIEquipmentView View = EIEquipmentView::Read(const_cast<AEIPlayerController*>(this));
	return View.Ready ? View.Native.Get() : nullptr;
}

bool AEIPlayerController::SeatBeltHasEnemy(uint64 Holder) const
{
	AEIUnit* U = BeltHolder();
	return U && const_cast<AEIPlayerController*>(this)->NearestEnemy(U);
}

bool AEIPlayerController::SeatBeltUseNow(uint64 Holder, const FString& Item, bool bOffensive, int32 Slot)
{
	// The one use-now order, a guest's too (ONE-belt).
	AEIUnit* U = BeltHolder();
	return U && EIBeltCast::UseNow(*U, Item, Slot);
}

bool AEIPlayerController::SeatBeltArmed(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot) const
{
	return PendingBelt == Item && PendingBeltSlot == Slot && PendingSpell == Spell && PendingBeltUnit.Get() == BeltHolder();
}

void AEIPlayerController::SeatArmBelt(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot)
{
	PendingSpell = Spell;
	PendingBelt = Item;
	PendingBeltSlot = Slot;
	PendingBeltUnit = BeltHolder();
}

bool AEIPlayerController::CastOn(AEIUnit* Clicked, const FVector* Ground, bool bPreviewOnly, bool bInPlace)
{
	// A picked belt item: its holder casts its spell (pending_target modes 3 / 4).
	const bool bBelt = !PendingBelt.IsEmpty();
	if (!CommandAllowed(bBelt ? ei::controls::Command::Use : ei::controls::Command::Cast))
	{
		return false;
	}
	AEIUnit* Caster = bBelt ? PendingBeltUnit.Get() : SpellCaster();
    bInPlace |= DirectMode>1 && DirectUsable();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIUnitAI* AI = Caster && Caster->IsAlive() ? Cast<AEIUnitAI>(Caster->GetController()) : nullptr;
	// The script block ("cast") is the shared orders' own gate (EIBeltCast::Order, CL-388; OrderSpell, CL-387).
	if (!AI || PendingSpell.IsEmpty() || (!bBelt && !Caster->CanUseSpell(PendingSpell)) || !Data || !Data->IsOpen()
		|| !Data->Game().db)
	{
		return false;
	}
	if (bBelt)
	{
		// The holder's item on the click: the gate and order every seat shares (EIBeltCast, a guest's aimed use too).
		const EIBeltCast::FCast Belt = EIBeltCast::Order(*Caster, PendingBelt, Clicked, Ground, bInPlace, bPreviewOnly, PendingBeltSlot);
		if (!Belt.bOk) return false;
		if (bPreviewOnly) return true;
		ShowOrderMarks(Caster, Belt.At, ei::marks::Attack, Belt.Reach, 0, Belt.Spell, Belt.bUnit);
		++SpellCasts;
		++BeltCasts;
		PendingBelt.Reset();
		OrderPoint = Belt.At;
		OrderTime = GetWorld()->GetRealTimeSeconds();
		return true;
	}
	const ei::spells::Spell P = ei::spells::parse(*Data->Game().db, TCHAR_TO_UTF8(*PendingSpell));
	// CL-387: the spell's gate (pending_target, pending_in_range: ei::controls::castTarget) and order every seat shares
	// (EIBeltCast::OrderSpell, a guest's Cast command too); the marks, the self-cast key and OrderPoint stay this seat's.
	const EIBeltCast::FCast SpellOrder = EIBeltCast::OrderSpell(*Caster, PendingSpell, Clicked, Ground, bInPlace, bPreviewOnly);
	if (!SpellOrder.bOk) return false;
	if (bPreviewOnly) return true;
	ShowOrderMarks(Caster, SpellOrder.At, ei::marks::Attack, SpellOrder.Reach, 0, SpellOrder.Spell, SpellOrder.bUnit);
    // A stamina-starved self-cast releases held steering and requires neutral
    // input again. A new weapon tap may still replace this refused wait.
    if(bInPlace && Clicked==Caster && Caster->Mana<ei::spells::castCost(P.mana,Caster->Stats.Intel,Caster->bPlayerUnit))
    {
        StopDirectMove(); Caster->GetCharacterMovement()->StopMovementImmediately(); bDirectWaitNeutral=true;
    }
	++SpellCasts;
	if (Clicked == Caster && !ei::spells::offensive(*Data->Game().db, TCHAR_TO_UTF8(*PendingSpell)))
	{
		// Game.issue: _self_cast_key, the burst this key press started.
		NoteSelfCast(uint64(Caster->GetUniqueID()), PendingSpell);
	}
	OrderPoint = SpellOrder.At;
	OrderTime = GetWorld()->GetRealTimeSeconds();
	return true;
}


AActor* AEIPlayerController::CameraFollowed() const
{
	const AEICameraPawn* Cam = CameraPawn();
	return Cam ? Cam->FollowedActor() : nullptr;
}

void AEIPlayerController::SeatOwnUnitStates(TArray<TPair<uint64, bool>>& Out) const
{
	for (const TWeakObjectPtr<AEIUnit>& W : Party)
		if (W.IsValid()) Out.Add({uint64(W->GetUniqueID()), W->IsAlive()});
}

void AEIPlayerController::SeatPadFeedback(TArray<TPair<uint64, bool>>& Out, uint64& Leader, float& Health, float& MaxHealth, int32& Level) const
{
	SeatOwnUnitStates(Out);
	const AEIUnit* L = DirectLeader();
	Leader = L ? uint64(L->GetUniqueID()) : 0;
	Health = L ? L->HP : 0.0f;
	MaxHealth = L ? L->Stats.MaxHP : 0.0f;
	Level = L ? FMath::Max(0, L->Level()) : 0;  // as the view row carries it to a guest (EIUnitView)
}

bool AEIPlayerController::SeatTutorialCovered() const
{
	// The host's own covering screens: the loading cover and its menus (SeatMenusOver).
	if (const auto* Loading = UEILoadingScreen::Get(this); Loading && Loading->BlocksGameplayInput()) return true;
	return SeatMenusOver();
}

bool AEIPlayerController::SeatMenusOver() const
{
	// The host's menus with a frozen frame over the field: the Esc menu and its screens, the quests screen, the route map.
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	return Mode && (Mode->IsEscMenuOpen() || Mode->IsObjectivesOpen() || (Mode->TravelMap && Mode->TravelMap->IsOpen()));
}

AActor* AEIPlayerController::SeatBirdHero() const
{
	// The party's hero (the script's Party[0]), living.
	AEIUnit* Hero = AEIPlayGameMode::MainHero(this);
	return Hero && Hero->IsAlive() ? Hero : nullptr;
}

int32 AEIPlayerController::SeatOwnLiving() const
{
	// Game.my_units().size(): the faces' and the pad cycle's one list, SeatOwnLivingUnits (PAR-53f3a69: a
	// script-hidden member counted here, not in a guest's list).
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	return Mine.Num();
}

bool AEIPlayerController::SeatSelectFirstOwn()
{
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	if (Mine.IsEmpty()) return false;
	SelectOnly(PartyUnitById(Mine[0]));
	return !Selected.IsEmpty();
}

void AEIPlayerController::FollowWithCamera(AEIUnit* Unit)
{
	if (AEICameraPawn* Cam = CameraPawn())
	{
		Cam->Follow(Unit);
	}
}

void AEIPlayerController::SetClockSector(int32 Sector)
{
	// Game.set_speed: the host's dial, keys and pad make the one request every seat makes (FieldClock, CL-355); its
	// gate is ClockAllowed, its change ApplyClockSector, both shared with a guest's request (ONE-clock).
	FieldClock(Sector);
}

bool AEIPlayerController::SeatClockMenuUp() const
{
	// The host's Esc menu (with its save and options boards) over the field.
	const AEIPlayGameMode* ClockMode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return ClockMode && ClockMode->IsEscMenuOpen();
}

bool AEIPlayerController::ClockAllowed(int32 Sector) const
{
	// Session.set_coop_clock: AUD-93ee3bd, a co-op or network (LMP, GitHub #281) session's clock only with sharing on
	// (Session.can_change_clock); a village or the route map takes the pause alone (Game.set_speed); a film holds the
	// world (movie_active, AUD-21db16f).
	const AEIPlayGameMode* ClockMode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	if (!AEICoopSessionPlayGameMode::ClockOn(this) || (ClockMode && ClockMode->PresentationHoldsWorld())) return false;
	return ei::controls::speedAllowed(Sector, UEIBriefingSubsystem::IsVillage(this), ClockMode && ClockMode->TravelMap && ClockMode->TravelMap->IsOpen());
}

void AEIPlayerController::ApplyClockSector(int32 Sector)
{
	AEIPlayGameMode* ClockMode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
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

void AEIPlayerController::SetSelectionGait(int32 Gait)
{
	FieldSetGait(Gait);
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

void AEIPlayerController::OnPan(const FInputActionValue& Value)
{
	PanInput = Value.Get<FVector2D>();
}

void AEIPlayerController::OnZoom(const FInputActionValue& Value)
{
	ApplyCameraWheel(CameraPawn(), Value.Get<float>(), DirectMode, CameraInputBlocked());
}

void AEICampaignViewController::ApplyCameraWheel(AEICameraPawn* Cam, float Notches, int32 ViewMode, bool bBlocked)
{
	if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD()); Hud && Hud->IsJournalOpen())
	{
		Hud->WheelJournal(FMath::RoundToInt(Notches));
		return;
	}
	if (!Cam || bBlocked) return;
	if (ViewMode > 1)
	{
		if (ViewMode == 2 && FieldDirectControlAllowed()) Cam->DirectZoom(Notches);
		return;
	}
	// The original style's wheel: the 1.05 step's exponent times the CD zoom speed (CL-255); a pad's zoom keeps its own.
	Cam->Zoom(Notches * (Cam->ModernStyle() ? ei::controls::speedFactor(EIOptions::Get("cam_zoom_speed")) : ei::camera::ZoomSpeed));
}

void AEIPlayerController::OnTurn(const FInputActionValue& Value)
{
	// PlayerTick hands it on, with the Ctrl / Alt turn (CameraRig._process_modern).
	TurnKeys = DirectMode > 1 ? 0.0f : Value.Get<float>();
}

void AEIPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	// Game._keep_selection: the dead leave the selection, and the panel with them.
	Selected.RemoveAll([](const TWeakObjectPtr<AEIUnit>& U) { return !U.IsValid() || !U->IsAlive(); });
	FieldKeepRevivedFocus();
	EIWiki::Tick(GetWorld());
	if (EIWiki::Up(GetWorld())) return;
	const auto* Loading = UEILoadingScreen::Get(this);
	const bool bCovered = Loading && Loading->BlocksGameplayInput();
	// The wheel, then the aim keys (remake option aim_press_once: an aim key's press arms its aim; a right press or
	// Esc disarms it, and that Esc opens no menu), in one order on every seat (FieldAimTick, CL-383).
	if (!bCovered) AimWheelSmoke();
	bool bAimCancelled = FieldAimTick(bCovered);
	const bool bFieldBlocked = FieldInputBlocked();
	if (bFieldBlocked)
	{
		FieldGesture.cancel();  // Game.frame_rect: a screen pushed over the field drops the frame
	}
	// Game._unhandled_input's cancel, every seat's (FieldCancelPress, CL-334): the aim, the picked choice, then Esc's
	// walk skip, journal and menu.
	const bool bEscPressed = WasInputKeyJustPressed(EKeys::Escape);
	if (!bAimCancelled && (bEscPressed || WasInputKeyJustPressed(EKeys::RightMouseButton))) FieldCancelPress(bEscPressed);
	SyncClock();
	TickExits(DeltaTime);
	ControlsSmoke();
	// The direct views hold their own input. A held view under a screen is every seat's covered view (FieldDirectCovered,
	// FieldCoverDirect, CL-451: the pointer freed, the buffered strike dropped, the walk stopped, the stick waiting for
	// neutral). The pause alone keeps the view, its mouse look and its view changes on every seat, as Godot's usable()
	// and can_switch() (Q-56, owner 2026-11-29); strikes and uses wait for the clock (FieldDirectControlAllowed) and the
	// legs for the world (FieldDirectPaused in TickDirectView). CL-554: the host had returned here under its own pause,
	// before TickDirectView, so its look stood still and F6 did nothing while a guest's TickGuestDirect, run every frame,
	// turned and cycled.
	const bool bDirect = TickDirectView(DeltaTime);
	if (bShowMouseCursor) UpdateGameCursor();
	if (bDirect) return;
	AEICameraPawn* Cam = CameraPawn();
	if (!Cam)
	{
		return;
	}
	Cam->SetLookLimit(VillageLimit());
	// CameraRig._input_blocked: polled keys bypass the screens' event handling.
	if (CameraInputBlocked())
	{
		Cam->SetPanInput(FVector2D::ZeroVector);
		Cam->SetTurnInput(0.0f);
		Cam->SetTiltInput(0.0f);
		if (bCovered)
		{
			PanInput = FVector2D::ZeroVector;
		}
		Cam->SetOriginalInput({});  // camera_rig.gd stops the velocities whenever input is blocked (AUD-5413050)
		bHaveLastMouse = false;
		return;
	}
	Cam->ApplyTacticalInput(*this, PanInput, TurnKeys, ZoomInKeys, ZoomOutKeys, FieldGesture.active, LastMouse, bHaveLastMouse);
}

bool AEIPlayerController::GroundUnderCursor(FVector& OutPoint) const
{
	float X, Y;
	return CursorPosition(X, Y) && EIDirectAim::GroundUnderPointer(*this, FVector2D(X, Y), OutPoint);
}

AEIUnit* AEIPlayerController::UnitUnderCursor() const
{
	// The pointer, or a smoke's placed point (CursorPosition), with the seats' one skip (FieldPointerPickSkip, CL-459):
	// mouse look's crosshair never picks its leader.
	float MX, MY;
	if (!CursorPosition(MX, MY))
	{
		return nullptr;
	}
	const uint64 Skip = FieldPointerPickSkip();
	return UnitAtScreen(FVector2D(MX, MY), Skip ? Cast<AEIUnit>(SeatDirectBody(Skip)) : nullptr);
}

namespace
{
// Each host controller's pick this frame (AUD-ad01898). Here rather than on the controller so its widely included
// header does not change.
TMap<FObjectKey, TEIPickMemo<TWeakObjectPtr<AEIUnit>>> GHostPicks;

// The pick itself: the figures ranked by their shown parts, then a figureless unit's capsule.
AEIUnit* PickUnitAt(const APlayerController& PC, FEIFigurePick& Pick, const FVector2D& Pointer, const AEIUnit* Exclude)
{
    AEIUnit* Best = nullptr;
    for (TActorIterator<AEIUnit> It(PC.GetWorld()); It; ++It)
    {
        AEIUnit* U = *It;
        if (!U->Figure || U->IsHidden() || U->bScriptHidden || U->bFogged || U == Exclude) continue;
        if (Pick.Consider(*U->Figure, U->GetActorLocation(), U->IsAlive())) Best = U;
    }
    if (Best) return Best;
	// A figure without drawn parts: its capsule.
	FHitResult Hit;
	if (PC.GetHitResultAtScreenPosition(Pointer, TArray<TEnumAsByte<EObjectTypeQuery>>{UEngineTypes::ConvertToObjectType(ECC_Pawn)}, false, Hit))
	{
		if (AEIUnit* U = Cast<AEIUnit>(Hit.GetActor()); U && !U->Figure && !U->IsHidden() && !U->bScriptHidden && !U->bFogged
			&& U != Exclude)  // AUD-f5daa0a
		{
			return U;
		}
	}
	return nullptr;
}
}

AEIUnit* AEIPlayerController::UnitAtScreen(const FVector2D& Pointer, const AEIUnit* Exclude) const
{
	// game.pick_unit(p, exclude): the drawn unit at a screen point (its shown parts), Exclude never picked (CL-445: the
	// cursor's pick and the pad ring's crosshair).
    FEIFigurePick Pick(*this, Pointer, true);
    TEIPickMemo<TWeakObjectPtr<AEIUnit>>& Memo = GHostPicks.FindOrAdd(FObjectKey(this));
    const uint64 Skip = uint64(UPTRINT(Exclude));
    TWeakObjectPtr<AEIUnit> Kept;
    if (Memo.Find(Pick, Skip, Kept) && !Kept.IsStale()) return Kept.Get();
    AEIUnit* Picked = PickUnitAt(*this, Pick, Pointer, Exclude);
    Memo.Store(Pick, Skip, Picked);
    return Picked;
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
	return EICoopCommand::Commander(Unit) == 0;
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

bool AEIPlayerController::SeatSelectMember(int32 Index, bool bAdd)
{
	// Game.my_units: the n-th of SeatOwnLivingUnits (the roster order; the dead and the script-hidden left out, as
	// a guest's list, PAR-53f3a69).
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	AEIUnit* Member = Mine.IsValidIndex(Index) ? PartyUnitById(Mine[Index]) : nullptr;
	if (!Member) return false;
	// bAdd: toggled as a Shift-click on the unit (SeatSelectClicked); one taken out says nothing.
	if (bAdd)
	{
		if (!SeatSelectClicked(0, Member, true)) return false;
	}
	else SelectOnly(Member);
	++SelectAcks;
	UEIAudioSubsystem::Ack(Member, ei::acks::SELECTED);
	return true;
}

void AEIPlayerController::OnClickStart(const FInputActionValue&)
{
	FieldGesture.cancel();
	bDialClick = false;
	// The watchdog's two words, over whatever the field shows (Watchdog._input).
	float WatchX, WatchY;
	if (CursorPosition(WatchX, WatchY) && EIGfxDetect::WatchClick(GetWorld(), WatchX, WatchY))
	{
		bDialClick = true;
		return;
	}
	// game.gd _unhandled_input's press, every seat's (FieldClickRefused, CL-465): a direct view's button strikes in the
	// field's direct tick (FieldDirectStrike, CL-359), the aim wheel spends the press, the screens take it.
	if (FieldClickRefused())
	{
		return;
	}
	float X, Y;
	AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	// CursorPosition: a smoke's placed point, as the rest of the click reads it.
	bDialClick = CursorPosition(X, Y) && Hud && Hud->ClickHud(X, Y);
	if (bDialClick)
	{
		return;
	}
	if (CursorPosition(X, Y))
	{
		FieldGesture.begin(X,Y,GetWorld()->GetUniqueID());
	}
}

bool AEIPlayerController::SelectionBox(FVector2D& OutA, FVector2D& OutB) const
{
	return EIFieldSelectionBox(FieldGesture, DirectSelected(), OutA, OutB,
		[this](float& X, float& Y) { return !FieldInputBlocked() && CursorPosition(X, Y); });
}

void AEIPlayerController::OnClickEnd(const FInputActionValue&)
{
	const bool bAimWheelClick = FieldTakeAimWheelClick();  // every seat's release of the wheel's closing click (CL-454)
	const bool bHudClick = std::exchange(bDialClick, false);
    float X=0,Y=0;
    const bool HasPointer=CursorPosition(X,Y);
    if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD())) Hud->ReleaseHud(X, Y, HasPointer);  // the strip's release (AUD-d8ae6e0)
    const auto Released=FieldGesture.release(X,Y,EIFieldFrameThreshold(DirectSelected()),
        GetWorld()->GetUniqueID(),bAimWheelClick || bHudClick || FieldClickRefused() || !HasPointer);  // CL-465
    if(!Released.valid)return;
	// aim_press_once: the click uses the armed aim, then it is gone; Game._click is every seat's FieldWorldClick (CL-494).
	FieldGesture.cancel();
	FieldWorldClick(FVector2D(Released.x, Released.y), FVector2D(Released.toX, Released.toY), Released.frame,
		IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift));
}

void AEIPlayerController::SeatFieldUnit(FEIForcedTarget& Out) const
{
	if (AEIUnit* Clicked = UnitUnderCursor())
	{
		Out.Unit = uint64(Clicked->GetUniqueID());
		Out.Body = Clicked;
		Out.bAlive = Clicked->IsAlive();
		Out.Feet = Clicked->GetActorLocation();
	}
}

void AEIPlayerController::SeatFollowClick(const FEIForcedTarget& On)
{
	FollowOn(Cast<AEIUnit>(On.Body));
}

void AEIPlayerController::SeatFollowLeader(uint64 Id)
{
	AEIUnit* Leader = PartyUnitById(Id);
	if (!Leader) return;
	// The leader key is a formation follow: the leader itself keeps its own orders (a guest's FormationFollow skips it
	// alike); only the clicked Follow releases a selected unit's own leader (PAR-f32faf8). IssueFollow skips the dead.
	for (const TWeakObjectPtr<AEIUnit>& W : Selected)
		if (W.Get() != Leader) IssueFollowOrder(W.Get(), Leader, false);
}

void AEIPlayerController::SeatCastClick(const FEIForcedTarget& On, const FVector* Ground)
{
	// Game._cast_at: the picked spell or belt item (its PendingSpell, SeatArmBelt) at the unit or the ground; the
	// choice ends whatever it found.
	CastOn(Cast<AEIUnit>(On.Body), Ground);
	PendingSpell.Reset();
	PendingBelt.Reset();
}

void AEIPlayerController::SeatCastPortrait(uint64 Unit, AActor* Body)
{
	CastPortrait(Cast<AEIUnit>(Body));
}

bool AEIPlayerController::SeatFollowFace(uint64 Unit, AActor* Body)
{
	AEIUnit* U = Cast<AEIUnit>(Body);
	if (!U) return false;
	FollowWithCamera(U);
	return true;
}


void AEIPlayerController::SeatSelectFace(uint64 Unit, AActor* Body)
{
	if (AEIUnit* U = Cast<AEIUnit>(Body)) SelectOnly(U);
}

bool AEIPlayerController::SeatEscMenuBlocked() const
{
	const AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return !Mode || Mode->GameOverBlocksField() || !Mode->EndingStage.IsEmpty();
}

bool AEIPlayerController::SeatHasPendingChoice() const
{
	return !PendingSpell.IsEmpty() || !PendingBelt.IsEmpty();
}

void AEIPlayerController::SeatCancelPendingChoice()
{
	PendingSpell.Reset();
	PendingBelt.Reset();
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

ei::controls::Circle AEIPlayerController::MoveOrderLimit(const FVector& Goal, bool bExitClick) const
{
    return EICoopCommand::MoveOrderLimit(this, Goal, bExitClick);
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

void AEIPlayerController::OrderMove(const FVector& Goal, bool bRun, bool bExitClick)
{
	OrderGroundSelection(Goal, bRun, bExitClick, {});
}

void AEIPlayerController::OrderSwarm(const FVector& Goal, bool bRun, int32 Aim)
{
	OrderGroundSelection(Goal, bRun, false, Aim);
}

void AEIPlayerController::OrderGroundSelection(const FVector& Goal, bool bRun, bool bExitClick, TOptional<int32> SwarmAim)
{
	const int32 Slot = ApplyGroundSelection(Selected, Goal, bRun, bExitClick, SwarmAim, 0);
	NoteMoveOrder(Goal, Slot > 0, bExitClick);
	if (Slot > 0)
	{
		OrderPoint = Goal;
		OrderTime = GetWorld()->GetRealTimeSeconds();
	}
}

int32 AEIPlayerController::ApplyGroundSelection(const TArray<TWeakObjectPtr<AEIUnit>>& Units, const FVector& Goal, bool bRun,
	bool bExitClick, TOptional<int32> SwarmAim, int64 CommandOwner)
{
	// CL-389: Session.apply_command's ground order, the one rule a guest's command runs too (EICoopCommand::Execute):
	// its members, the click's group and each member's order.
	const auto Limit = MoveOrderLimit(Goal, bExitClick);
	TSharedPtr<FEIGroupMove> Group;
	// PAR-db92669: a swarm's movers are a group too, for their formation points only (OrderSwarm takes no group).
	Group = EICoopCommand::GroundGroup(Units, SwarmAim.IsSet());
	int32 Slot = 0;
	for (const auto& U : Units)
	{
		if (!EICoopCommand::CanGroundMove(U.Get(), SwarmAim.IsSet())) continue;
		const FVector To = EICoopCommand::GroundMemberOrder(*U.Get(), Goal, Slot++, Limit, bRun, SwarmAim, Group, true, CommandOwner, this);
		if (!CommandOwner && !SwarmAim.IsSet()) LastMoveGoal = To;
	}
	return Slot;
}

void AEIPlayerController::ShowOrderMarks(AEIUnit* Unit, const FVector& At, int32 Mode, float ReachCm, int64 CommandOwner, const FString& Spell,
	bool bSpellOnUnit)
{
	if (CommandOwner > 0)
	{
		if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->SendGuestOrderMarks(CommandOwner,Unit,At,Mode,ReachCm,Spell,bSpellOnUnit);
		return;
	}
	if (AEIOrderMarks* Marks = AEIOrderMarks::Find(this))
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

void AEIPlayerController::SeatCameraFollowSelected()
{
	// CameraRig.follow: the first selected unit; none stops the follow (Game camera_track, case 0xb).
	AEICameraPawn* Cam = CameraPawn();
	if (!Cam) return;
	for (const TWeakObjectPtr<AEIUnit>& U : Selected)
		if (U.IsValid())
		{
			Cam->Follow(U.Get());
			return;
		}
	Cam->Follow(nullptr);
}

bool AEIPlayerController::SeatKeysBlocked() const { return FieldInputBlocked(); }
int32 AEIPlayerController::SeatSelectedCount() const { return Selected.Num(); }
void AEIPlayerController::SeatSelectedStates(TArray<TPair<uint64, bool>>& Out) const
{
	// FieldStripCells' host primitive (CL-463): the selection's units still in the world, each living or not.
	for (const TWeakObjectPtr<AEIUnit>& W : Selected)
		if (const AEIUnit* U = W.Get()) Out.Add({uint64(U->GetUniqueID()), U->IsAlive()});
}
void AEIPlayerController::SeatSelectedGaits(std::vector<int>& Out) const
{
	// FieldPadPageState's host primitive (CL-470): game.selected's valid units' gaits (game_hud.gd _selected_gait).
	for (const TWeakObjectPtr<AEIUnit>& W : Selected)
		if (const AEIUnit* U = W.Get()) Out.push_back(U->Gait());
}
int32 AEIPlayerController::SeatUnitScience(uint64 Unit) const
{
	// FieldStripScienceLevel's host primitive (CL-472): the selected unit with that id (SeatSelectedStates' key), its
	// trained science skill.
	for (const TWeakObjectPtr<AEIUnit>& W : Selected)
		if (const AEIUnit* U = W.Get(); U && uint64(U->GetUniqueID()) == Unit)
			return ei::play::trainedSkill(U->Skills.GetData(), size_t(U->Skills.Num()), 2);  // PAR-ccc3c34: the seats' one rule
	return 0;
}
AEICameraPawn* AEIPlayerController::SeatCamera() const { return CameraPawn(); }
void AEIPlayerController::SeatViewSlotUsed(bool bStore) { ++(bStore ? ViewStores : ViewRecalls); }
void AEIPlayerController::SeatClock(int32 Sector) { SetClockSector(Sector); }
void AEIPlayerController::SeatUseSpell(int32 Slot, bool bNow) { UseSpell(Slot, bNow); }
int32 AEIPlayerController::SeatLeaderGait() const { const AEIUnit* U = DirectLeader(); return U ? U->Gait() : -1; }
void AEIPlayerController::SeatUseBelt(int32 Slot, bool bNow) { UseBelt(Slot, bNow); }
bool AEIPlayerController::SeatVillage() const { return UEIBriefingSubsystem::IsVillage(this); }

void AEIPlayerController::SeatOpenQuests()
{
	if (AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) Mode->OpenQuests();
}

void AEIPlayerController::SeatCloseEsc()
{
	if (AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) Mode->CloseEscMenu();
}

void AEIPlayerController::SeatOpenPlayers()
{
	if (UEICoopFrontend* Fe = UEICoopFrontend::Get(this); Fe && Fe->Overlay().IsValid()) Fe->Overlay()->OpenPlayers();
}

void AEIPlayerController::SeatOpenSaveLoad(bool bSave)
{
	if (AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) Mode->OpenSaveLoad(bSave, true);
}

void AEIPlayerController::SeatEscCovered(bool bCovered)
{
	if (AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>(); Mode && Mode->EscMenu.IsValid()) Mode->EscMenu->SetCovered(bCovered);
}

SEIMessageBox* AEIPlayerController::SeatEscBox()
{
	AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	return Mode ? Mode->MenuBox.Get() : nullptr;
}

void AEIPlayerController::SeatQuitConfirmed()
{
	if (AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) Mode->EscQuitConfirmed();
}

void AEIPlayerController::SeatEscNotPorted()
{
	if (AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) ++Mode->EscNotPorted;
}

void AEIPlayerController::SeatQuick(bool bSave)
{
	if (AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) bSave ? Mode->QuickSave() : Mode->QuickLoad();
}

void AEIPlayerController::SeatToggleCamp()
{
	if (UEICampSubsystem* Camp = UEICampSubsystem::Get(this)) Camp->Toggle();
}


bool AEIPlayerController::SeatExamining() const
{
	const AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	return Hud && Hud->ExaminedUnit();
}

void AEIPlayerController::SeatEndExamination()
{
	if (AEIHUD* Hud = Cast<AEIHUD>(GetHUD())) Hud->ExamineUnit(nullptr);
}

void AEIPlayerController::SeatStopSelection()
{
	for (const TWeakObjectPtr<AEIUnit>& W : Selected)
		if (AEIUnit* U = W.Get(); U && U->IsAlive() && Obeys(U, "stop"))
			if (auto* AI = Cast<AEIUnitAI>(U->GetController())) AI->ScriptStop();
}


void AEIPlayerController::FlushPressedKeys()
{
    PostureHeld=-1;
    FieldGesture.cancel();
    Super::FlushPressedKeys();
}
