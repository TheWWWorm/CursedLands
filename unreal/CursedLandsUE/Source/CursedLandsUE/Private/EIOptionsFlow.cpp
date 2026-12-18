// The Options screen's openers: the Esc menu's "options" board (GameHUD:
// options over the Esc frame, sliding in; closing it closes the menu) and the
// main menu's (MainMenu: over the menu's frozen frame); the key rows' keys
// and the key actions added with them (camera views, select all, weapons).
#include "Dom/JsonObject.h"
#include "EIFormats_camera.h"
#include "EIPortraits.h"
#include "EIPlayGameState.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIScreenRamp.h"
#include "EIAudioSubsystem.h"
#include "EICameraPawn.h"
#include "EIFormats.h"
#include "EIMods.h"
#include "EIGameplaySettings.h"
#include "EIHUD.h"
#include "EIEquipmentView.h"
#include "EIUnit.h"
#include "EIAudioEffects.h"
#include "EIFigureComponent.h"
#include "EIOrderMarks.h"
#include "EIGuide.h"
#include "EIUIFont.h"
#include "EIFormats_marks.h"
#include "EIGameMode.h"
#include "EIUnitAI.h"
#include "EIParticles.h"
#include "EngineUtils.h"
#include "EIMenuGameMode.h"
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIFormats_keymap.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "EIOptionsScreen.h"
#include "EIEscSeat.h"
#include "EIRenderLighting.h"
#include "EIGraphicsSettings.h"
#include "Camera/CameraActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "InputMappingContext.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "HAL/IConsoleManager.h"
#include "NavigationSystem.h"

namespace
{
// CameraRig.SHORTCUTS_PATH's slots, beside the player's options file:
// "modern<n>=<cm>,<tilt degrees>" and "orig<n>=<cm>,<pitch degrees>" (ei::viewslots).
FString ViewSlotsPath()
{
	return FPaths::Combine(FPaths::GetPath(EIOptions::Path()), TEXT("EICameraViews.cfg"));
}
}  // namespace

void AEIPlayerController::ViewSlot(int32 Slot, bool bStore)
{
	if (ViewSlotOn(CameraPawn(), Slot, bStore)) ++(bStore ? ViewStores : ViewRecalls);
}

bool AEIPlayerController::ViewSlotOn(AEICameraPawn* Cam, int32 Slot, bool bStore)
{
	// A co-op guest's camera takes the same slots (its keys and the pad's camera page).
	if (!Cam)
	{
		return false;
	}
	TMap<FString, FString> Slots;
	TArray<FString> Lines;
	FFileHelper::LoadFileToStringArray(Lines, *ViewSlotsPath());
	for (const FString& L : Lines)
	{
		FString K, V;
		if (L.Split(TEXT("="), &K, &V))
		{
			Slots.Add(K.TrimStartAndEnd(), V.TrimStartAndEnd());
		}
	}
	const bool bModern = AEICameraPawn::ModernStyle();
	const FString Key = UTF8_TO_TCHAR(ei::viewslots::key(bModern, Slot).c_str());
	if (bStore)
	{
		FVector At;
		float Yaw, Distance, Tilt;
		Cam->GetPose(At, Yaw, Distance, Tilt);
		Slots.Add(Key, FString::Printf(TEXT("%.1f,%.3f"), Distance, Tilt));
		FString Out;
		for (const TPair<FString, FString>& P : Slots)
		{
			Out += P.Key + TEXT("=") + P.Value + TEXT("\n");
		}
		FFileHelper::SaveStringToFile(Out, *ViewSlotsPath());
		return true;
	}
	// A slot never stored: the original style's shortcut defaults; a modern one leaves the view (CL-167).
	ei::viewslots::View View;
	if (!ei::viewslots::recall(bModern, Slot, [&Slots](const std::string& K, ei::viewslots::View& Out)
	{
		const FString* V = Slots.Find(UTF8_TO_TCHAR(K.c_str()));
		FString D, T;
		if (!V || !V->Split(TEXT(","), &D, &T)) return false;
		Out = {FCString::Atof(*D), FCString::Atof(*T)};
		return true;
	}, View)) return false;
	Cam->SetStyleView(View.distanceCm, View.angle, bModern);
	return true;
}

void AEIPlayerController::SelectAll()
{
	SelectAllKey();  // the seats' shared select_all (EIFieldSeat.cpp)
}

bool AEIPlayerController::SeatSelectAll(uint64& First, AActor*& FirstBody)
{
	bool bFirst = true;
	First = 0;
	FirstBody = nullptr;
	TArray<uint64> Mine;  // Game.my_units: SeatOwnLivingUnits, the script-hidden left out (PAR-53f3a69)
	SeatOwnLivingUnits(Mine);
	for (const uint64 Id : Mine)
	{
		AEIUnit* U = PartyUnitById(Id);
		if (!U) continue;
		if (bFirst)
		{
			SelectOnly(U);
			First = Id;
			FirstBody = U;
			bFirst = false;
		}
		else AddToSelection(U);
	}
	++SelectAlls;
	return !bFirst;
}

bool AEIHUD::KeySelectWeapon(int32 Cell)
{
	// Villages hide the bar. A shortcut still addresses the selected unit's current weapon cells.
	if (!FieldWidgetsVisible()) return KeySelectWeapon(EIEquipmentView::Read(PlayerOwner), Cell);
	return EquipmentShown && KeySelectWeapon(*EquipmentShown, Cell);
}

bool AEIHUD::KeySelectWeapon(const FEIEquipmentView& Drawn, int32 Cell)
{
	if (!PlayerOwner || !EIEquipmentView::Select(*PlayerOwner, Drawn, Cell)) return false;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\weapon.wav"));
	++WeaponKeys;
	return true;
}

bool AEIPlayerController::ClassicKeyLayout()
{
	return !(EIOptions::Get("camera_style") == 1 && EIOptions::Get("cam_wasd") == 1);
}

namespace
{
// keyboard.ini's key names as Unreal keys (keymap.gd NAMES; letters, digits and F-keys by their own names).
FKey KeyOfIniName(const std::string& Name)
{
	static const TMap<FString, FKey> Named = {
		{TEXT("CTRL"), EKeys::LeftControl}, {TEXT("ALT"), EKeys::LeftAlt}, {TEXT("SHIFT"), EKeys::LeftShift},
		{TEXT("-"), EKeys::Hyphen}, {TEXT("+"), EKeys::Equals}, {TEXT("TAB"), EKeys::Tab}, {TEXT("["), EKeys::LeftBracket},
		{TEXT("]"), EKeys::RightBracket}, {TEXT(";"), EKeys::Semicolon}, {TEXT("'"), EKeys::Apostrophe},
		{TEXT("\\"), EKeys::Backslash}, {TEXT(","), EKeys::Comma}, {TEXT("."), EKeys::Period}, {TEXT("/"), EKeys::Slash},
		{TEXT("KP_STAR"), EKeys::Multiply}, {TEXT("SPACE"), EKeys::SpaceBar}, {TEXT("CAPSLOCK"), EKeys::CapsLock},
		{TEXT("PAUSE"), EKeys::Pause}, {TEXT("KP_HOME"), EKeys::NumPadSeven}, {TEXT("KP_UP"), EKeys::NumPadEight},
		{TEXT("KP_PGUP"), EKeys::NumPadNine}, {TEXT("KP_MINUS"), EKeys::Subtract}, {TEXT("KP_LEFT"), EKeys::NumPadFour},
		{TEXT("KP_CENTER"), EKeys::NumPadFive}, {TEXT("KP_RIGHT"), EKeys::NumPadSix}, {TEXT("KP_PLUS"), EKeys::Add},
		{TEXT("KP_END"), EKeys::NumPadOne}, {TEXT("KP_DOWN"), EKeys::NumPadTwo}, {TEXT("KP_PGDN"), EKeys::NumPadThree},
		{TEXT("KP_INS"), EKeys::NumPadZero}, {TEXT("KP_DEL"), EKeys::Decimal}, {TEXT("KP_SLASH"), EKeys::Divide},
		{TEXT("KP_NUMLOCK"), EKeys::NumLock}, {TEXT("HOME"), EKeys::Home}, {TEXT("UP"), EKeys::Up}, {TEXT("PGUP"), EKeys::PageUp},
		{TEXT("LEFT"), EKeys::Left}, {TEXT("RIGHT"), EKeys::Right}, {TEXT("END"), EKeys::End}, {TEXT("DOWN"), EKeys::Down},
		{TEXT("PGDN"), EKeys::PageDown}, {TEXT("INS"), EKeys::Insert}, {TEXT("DEL"), EKeys::Delete},
		{TEXT("1"), EKeys::One}, {TEXT("2"), EKeys::Two}, {TEXT("3"), EKeys::Three}, {TEXT("4"), EKeys::Four},
		{TEXT("5"), EKeys::Five}, {TEXT("6"), EKeys::Six}, {TEXT("7"), EKeys::Seven}, {TEXT("8"), EKeys::Eight},
		{TEXT("9"), EKeys::Nine}, {TEXT("0"), EKeys::Zero}};
	const FString Key = UTF8_TO_TCHAR(Name.c_str());
	if (const FKey* Found = Named.Find(Key)) return *Found;
	return FKey(FName(*Key));  // A..Z, F1..F12
}

// keymap.gd _load: the installation's config/keyboard.ini (no file, or no binding in it: none).
const ei::keymap::Map* InstalledKeyLayout(bool bClassic)
{
	// GH-308: Mods, the mount the file was read under: a mod's keyboard.ini (config folder) holds once mounted, and
	// the installation's again once it is removed.
	struct FCache { const void* Source = nullptr; FString Text; bool bRead = false; ei::keymap::Map Classic, Wasd; uint64 Mods = 0; };
	static FCache Cache;
	const TOptional<FString>& Override = AEIPlayerController::InstalledKeyboardForTests();
	const void* Source = nullptr;
	FString Text;
	if (Override.IsSet())
	{
		Text = Override.GetValue();
		Source = &Override;
	}
	else
	{
		UEIGameDataSubsystem* Data = nullptr;
		if (GEngine)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (const UGameInstance* Instance = Context.OwningGameInstance; Instance && (Data = Instance->GetSubsystem<UEIGameDataSubsystem>()) && Data->IsOpen()) break;
				else Data = nullptr;
			}
		}
		if (!Data) return nullptr;
		Source = &Data->Game();
		if (Cache.bRead && Cache.Source == Source && Cache.Mods == EIMods::MountRevision()) return Cache.Classic.empty() ? nullptr : bClassic ? &Cache.Classic : &Cache.Wasd;
		const ei::Bytes Bytes = Data->Game().readFile("config/keyboard.ini");
		Text = FString(UTF8_TO_TCHAR(std::string(Bytes.begin(), Bytes.end()).c_str()));
	}
	if (!(Cache.bRead && Cache.Source == Source && Cache.Text == Text))
	{
		const std::string Utf8 = TCHAR_TO_UTF8(*Text);
		Cache = FCache{Source, Text, true, ei::keymap::read(Utf8), {}, EIMods::MountRevision()};
		if (!Cache.Classic.empty())
		{
			ei::keymap::remakeDefaults(Cache.Classic);
			Cache.Wasd = ei::keymap::wasd(Cache.Classic);
		}
	}
	Cache.Mods = EIMods::MountRevision();  // the same text read again under another mount
	return Cache.Classic.empty() ? nullptr : bClassic ? &Cache.Classic : &Cache.Wasd;
}
}  // namespace

TOptional<FString>& AEIPlayerController::InstalledKeyboardForTests()
{
	static TOptional<FString> Text;
	return Text;
}

TArray<FKey> AEIPlayerController::DefaultOptionKeysIn(const FString& Action, bool bClassic)
{
	// keymap.gd: with no map of the player's, the installation's keyboard.ini is the Classic map and the WASD map is
	// derived from it (wasd_defaults). Before: the compiled keys, whatever the installation held (AUD-3e488cb).
	const TArray<FKey> Compiled = CompiledOptionKeysIn(Action, bClassic);
	const std::string Name = TCHAR_TO_UTF8(*Action);
	if (Compiled.IsEmpty() || !(ei::keymap::originalAction(Name) || Name == "wiki_context")) return Compiled;
	const ei::keymap::Map* Installed = InstalledKeyLayout(bClassic);
	if (!Installed) return Compiled;
	TArray<FKey> Keys;
	for (const std::string& Key : ei::keymap::keysFor(*Installed, Name))
		if (const FKey K = KeyOfIniName(Key); K.IsValid()) Keys.Add(K);
	return Keys;
}

TArray<FKey> AEIPlayerController::DefaultOptionKeys(const FString& Action)
{
	return DefaultOptionKeysIn(Action, ClassicKeyLayout());
}

TArray<FKey> AEIPlayerController::CompiledOptionKeysIn(const FString& Action, bool bClassic)
{
	// The keys SetupInputComponent binds to the original's key actions (none
	// when the port has no such action). Classic: config/keyboard.ini; WASD:
	// EIKeymap.WASD_DEFAULTS over it. Direct views have their own keys.
	TArray<FKey> Keys;
	if (bClassic)
	{
		if (Action == TEXT("camera_up")) return {EKeys::Up};
		if (Action == TEXT("camera_down")) return {EKeys::Down};
		if (Action == TEXT("camera_left")) return {EKeys::Left};
		if (Action == TEXT("camera_right")) return {EKeys::Right};
		if (Action == TEXT("camera_rotate_left")) return {EKeys::Delete};
		if (Action == TEXT("camera_rotate_right")) return {EKeys::End};
		if (Action == TEXT("swarm")) return {EKeys::A};
		if (Action == TEXT("use_science")) return {EKeys::S};
		if (Action == TEXT("weapon1")) return {EKeys::Q};
		if (Action == TEXT("weapon2")) return {EKeys::W};
		if (Action == TEXT("weapon3")) return {EKeys::E};
		if (Action == TEXT("weapon4")) return {EKeys::R};
	}
	if (Action == TEXT("camera_rotate_left")) Keys = {EKeys::Delete, EKeys::Q};
	else if (Action == TEXT("camera_rotate_right")) Keys = {EKeys::End, EKeys::E};
	else if (Action == TEXT("direct_forward")) Keys = {EKeys::W};
	else if (Action == TEXT("direct_back")) Keys = {EKeys::S};
	else if (Action == TEXT("direct_left")) Keys = {EKeys::A};
	else if (Action == TEXT("direct_right")) Keys = {EKeys::D};
	else if (Action == TEXT("direct_interact")) Keys = {EKeys::E};
	else if (Action == TEXT("direct_pointer")) Keys = {EKeys::Tab};
	else if (Action == TEXT("direct_posture")) Keys = {EKeys::LeftControl};
	else if (Action == TEXT("direct_aim")) Keys = {EKeys::LeftAlt};
	else if (Action == TEXT("direct_tactical")) Keys = {EKeys::F6};
	else if (Action == TEXT("direct_sprint")) Keys = {EKeys::LeftShift};
	else if (Action == TEXT("direct_attack")) Keys = {EKeys::F};
	else if (Action == TEXT("direct_quests")) Keys = {EKeys::Q};
	else
	if (Action == TEXT("pause")) Keys = {EKeys::SpaceBar};
	else if (Action == TEXT("decel")) Keys = {EKeys::Subtract};
	else if (Action == TEXT("accel")) Keys = {EKeys::Add};
	else if (Action == TEXT("obj")) Keys = {EKeys::Tab};
	else if (Action == TEXT("camera_up")) Keys = {EKeys::W, EKeys::Up};
	else if (Action == TEXT("camera_down")) Keys = {EKeys::S, EKeys::Down};
	else if (Action == TEXT("camera_left")) Keys = {EKeys::A, EKeys::Left};
	else if (Action == TEXT("camera_right")) Keys = {EKeys::D, EKeys::Right};
	else if (Action == TEXT("camera_track")) Keys = {EKeys::Home};
	else if (Action == TEXT("camera_norm")) Keys = {EKeys::N};
	else if (Action == TEXT("crawl")) Keys = {EKeys::V};
	else if (Action == TEXT("sneak")) Keys = {EKeys::C};
	else if (Action == TEXT("walk")) Keys = {EKeys::X};
	else if (Action == TEXT("run")) Keys = {EKeys::Z};
	else if (Action == TEXT("swarm")) Keys = {EKeys::R};  // "Aggressive/Defensive mode"
	else if (Action == TEXT("follow")) Keys = {EKeys::F};
	else if (Action == TEXT("use_science")) Keys = {EKeys::T};
	else if (Action == TEXT("w_info1")) Keys = {EKeys::Comma};
	else if (Action == TEXT("w_info2")) Keys = {EKeys::Period};
	else if (Action == TEXT("w_info3")) Keys = {EKeys::Slash};
	else if (Action == TEXT("w_info4")) Keys = {EKeys::Apostrophe};
	else if (Action == TEXT("w_text1")) Keys = {EKeys::L};
	else if (Action == TEXT("w_text2")) Keys = {EKeys::K};
	else if (Action == TEXT("w_minimap")) Keys = {EKeys::M};
	else if (Action == TEXT("quicksave")) Keys = {EKeys::F5};
	else if (Action == TEXT("quickload")) Keys = {EKeys::F8};
	else if (Action == TEXT("select1")) Keys = {EKeys::F1};
	else if (Action == TEXT("select2")) Keys = {EKeys::F2};
	else if (Action == TEXT("select3")) Keys = {EKeys::F3};
	else if (Action == TEXT("select_all")) Keys = {EKeys::F4};
	else if (Action == TEXT("tutorial_script")) Keys = {EKeys::H};
	else if (Action == TEXT("wiki_context")) Keys = {EKeys::F7};
	else if (Action == TEXT("camera1")) Keys = {EKeys::F9};
	else if (Action == TEXT("camera2")) Keys = {EKeys::F10};
	else if (Action == TEXT("camera3")) Keys = {EKeys::F11};
	else if (Action == TEXT("camera4")) Keys = {EKeys::F12};
	else if (Action == TEXT("weapon1")) Keys = {EKeys::Nine};
	else if (Action == TEXT("weapon2")) Keys = {EKeys::Zero};
	else if (Action == TEXT("weapon3")) Keys = {EKeys::Hyphen};
	else if (Action == TEXT("weapon4")) Keys = {EKeys::Equals};
	else if (Action == TEXT("cs_head")) Keys = {EKeys::NumPadEight};
	else if (Action == TEXT("cs_body")) Keys = {EKeys::NumPadFive};
	else if (Action == TEXT("cs_lhand")) Keys = {EKeys::NumPadSix};
	else if (Action == TEXT("cs_rhand")) Keys = {EKeys::NumPadFour};
	else if (Action == TEXT("cs_lleg")) Keys = {EKeys::NumPadThree};
	else if (Action == TEXT("cs_rleg")) Keys = {EKeys::NumPadOne};
	else if (Action == TEXT("camera_zoom_in")) Keys = {EKeys::PageUp};
	else if (Action == TEXT("camera_zoom_out")) Keys = {EKeys::PageDown};
	else if (Action.StartsWith(TEXT("spell")) && Action.Len() == 6) Keys = {SpellKey(FCString::Atoi(*Action.Mid(5)) - 1)};
	else if (Action.StartsWith(TEXT("item")) && Action.Len() == 5) Keys = {BeltKey(FCString::Atoi(*Action.Mid(4)) - 1)};
	return Keys;
}

TArray<FKey> AEIPlayerController::OptionKeysNow(const FString& Action)
{
	return OptionKeysIn(Action, ClassicKeyLayout());
}

TArray<FKey> AEIPlayerController::OptionKeysIn(const FString& Action, bool bClassic)
{
	// The player's key map over the defaults (only the port's own actions).
	const TArray<FKey> Defaults = DefaultOptionKeysIn(Action, bClassic);
	const auto It = EIOptions::Keys().find(ei::options::layoutAction(TCHAR_TO_UTF8(*Action), bClassic));
	// A port action (compiled keys) the installation leaves unbound still takes the player's keys.
	if (CompiledOptionKeysIn(Action, bClassic).IsEmpty() || It == EIOptions::Keys().end())
	{
		return Defaults;
	}
	TArray<FKey> Keys;
	for (const std::string& K : It->second)
	{
		const FKey Key{FName(UTF8_TO_TCHAR(K.c_str()))};
		if (Key.IsValid())
		{
			Keys.Add(Key);
		}
	}
	return Keys;
}

FString AEIPlayerController::OptionKeys(const FString& Action)
{
	// "  |  "-joined key names (the screen's key rows).
	FString Out;
	for (const FKey& K : OptionKeysNow(Action))
	{
		Out += (Out.IsEmpty() ? TEXT("") : TEXT("  |  ")) + K.GetDisplayName(false).ToString();
	}
	return Out;
}

bool AEIPlayerController::PolledOptionKey(const FString& Action)
{
	return Action==TEXT("wiki_context") || Action.StartsWith(TEXT("cs_")) || Action.StartsWith(TEXT("camera_zoom_")) || Action.StartsWith(TEXT("direct_"));
}

TArray<FKey> AEIPlayerController::DirectBinding(const FString& Action)
{
    TArray<FKey> Bound = OptionKeysNow(Action);
	// The modifiers' right-hand keys count as the left ones, as Godot's physical keys do.
	for (const FKey& K : TArray<FKey>(Bound))
	{
		if (K == EKeys::LeftShift) Bound.AddUnique(EKeys::RightShift);
		if (K == EKeys::LeftControl) Bound.AddUnique(EKeys::RightControl);
		if (K == EKeys::LeftAlt) Bound.AddUnique(EKeys::RightAlt);
	}
    return Bound;
}

TArray<FKey> AEICampaignViewController::FieldAimPartKeys(int32 Part)
{
	// Game.held_aim's AIM_ORDER. The host caches these at ApplyKeyBindings. A guest reads them live.
	static const TCHAR* const AimNames[] = {TEXT("cs_head"), TEXT("cs_body"), TEXT("cs_lhand"), TEXT("cs_rhand"), TEXT("cs_lleg"), TEXT("cs_rleg")};
	return Part >= 0 && Part < int32(UE_ARRAY_COUNT(AimNames)) ? AEIPlayerController::OptionKeysNow(AimNames[Part]) : TArray<FKey>();
}

void AEICampaignViewController::FieldBuildDirectBindings(TMap<FString, TArray<FKey>>& Keys)
{
	Keys.Reset();
	for (const auto& Action : ei::options::actions())
	{
		if (Action.group != ei::options::DirectKeysGroup) continue;
		const FString Name = UTF8_TO_TCHAR(Action.name);
		Keys.Add(Name, AEIPlayerController::DirectBinding(Name));
	}
}

void AEIPlayerController::ApplyKeyBindings()
{
	for (int32 I = 0; I < int32(UE_ARRAY_COUNT(AimKeys)); ++I) AimKeys[I] = FieldAimPartKeys(I);
	ZoomInKeys = OptionKeysNow(TEXT("camera_zoom_in"));
	ZoomOutKeys = OptionKeysNow(TEXT("camera_zoom_out"));
	if (!Context)
	{
		return;
	}
	// Start from the defaults; each changed action takes its default keys'
	// mapping (input action and modifiers: the pan's swizzle and negate) for its keys.
	Context->UnmapAll();
	TSet<FKey> Dropped;
	TArray<TPair<FKey, const FEnhancedActionKeyMapping*>> Added;
	for (const ei::options::Action& A : ei::options::actions())
	{
		const FString Name = UTF8_TO_TCHAR(A.name);
		// The mappings are built with the WASD layout; the classic one and the
		// player's changes take each action's mapping for their own keys.
		// The context's own mappings are the compiled WASD keys; the installation's and the player's are changes.
		const TArray<FKey> Defaults = CompiledOptionKeysIn(Name, false);
		const TArray<FKey> Now = OptionKeysNow(Name);
		if (Defaults.IsEmpty() || Now == Defaults || PolledOptionKey(Name))
		{
			continue;  // unchanged, or read as held keys (PgUp also turns the journal's pages)
		}
		const FEnhancedActionKeyMapping* Template = DefaultMappings.FindByPredicate([&Defaults](const FEnhancedActionKeyMapping& M) { return M.Key == Defaults[0]; });
		Dropped.Append(Defaults);
		for (const FKey& K : Now)
		{
			if (Template)
			{
				Added.Add({K, Template});
			}
		}
	}
	// The fixed shortcuts by the seats' one rule (FieldFixedKeys): a key a remapped action took is not theirs.
	const auto FixedName = [this](const UInputAction* Action) -> const TCHAR*
	{
		return Action == JournalAction ? TEXT("journal") : Action == InventoryAction ? TEXT("inventory")
			: Action == SideQuestsAction ? TEXT("side_quests") : nullptr;
	};
	for (const FEnhancedActionKeyMapping& M : DefaultMappings)
	{
		const TCHAR* Fixed = FixedName(M.Action);
		if (Fixed && !FieldFixedKeys(Fixed).Contains(M.Key)) continue;
		if (!Dropped.Contains(M.Key))
		{
			Context->MapKey(M.Action, M.Key).Modifiers = M.Modifiers;
		}
	}
	for (const TPair<FKey, const FEnhancedActionKeyMapping*>& P : Added)
	{
		Context->MapKey(P.Value->Action, P.Key).Modifiers = P.Value->Modifiers;
	}
	++KeyBindingsApplied;
	FieldBuildDirectBindings(DirectKeys);
	if (DirectContext) DirectContext->UnmapAll();
	if (DirectContext && DirectBlockAction)
	{
		for (const auto& Binding : DirectKeys)
			for (const FKey& K : Binding.Value) DirectContext->MapKey(DirectBlockAction, K);
	}
	ApplyControlMode();
	FieldApplyMouse();  // GameData.apply_mouse_mode, as a guest's ApplyGuestKeyBindings (CL-386)
	if (const ULocalPlayer* LP = GetLocalPlayer())
	{
		if (UEnhancedInputLocalPlayerSubsystem* Sub = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
		{
			Sub->RequestRebuildControlMappings();
		}
	}
}

void AEICampaignViewController::FieldOpenOptions()
{
	// GameHUD._on_esc_board "options" on every seat (CL-427; the host's OpenOptions and a guest's SeatOpenOptions
	// drifted): the signpost hidden and the Options screen opened over the menu's frame (game_hud.gd:1186-1188), built
	// once on the seat's own slots with the menu's saveload box; closing it closes the menu (game_hud.gd:191). The port's
	// direct entries (-EIPlayEsc=options, the smokes) open the menu first where it is not up.
	FEIEscSeatSlots S;
	if (!SeatEscSlots(S) || !S.Valid()) return;
	if (!S.Menu->IsValid() || !(*S.Menu)->IsUp()) FieldOpenEscMenu();
	if (!S.Menu->IsValid()) return;
	if (!S.Options->IsValid())
	{
		*S.Options = SNew(SEIOptions);
		// A seat with no game viewport (an isolated world) keeps it unshown, as FieldEnsureEscMenu's widgets.
		if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
		{
			Viewport->AddViewportWidgetContent(S.Options->ToSharedRef(), 42);
		}
		(*S.Options)->Setup(GetWorld(), S.Saveload->Get(), S.Scrollbar->Get(), *S.Box);
		TWeakObjectPtr<AEICampaignViewController> Self(this);
		(*S.Options)->OnClosed = [Self]
		{
			if (AEICampaignViewController* Seat = Self.Get()) Seat->FieldCloseEscMenu();
		};
	}
	(*S.Menu)->SetCovered(true);
	(*S.Options)->Open(*S.Frame, true);
}

void AEIPlayGameMode::OpenOptions()
{
	// The host seat's Options screen: the one FieldOpenOptions of every seat (CL-427); its smokes and drivers call it here.
	if (auto* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController())) PC->FieldOpenOptions();
}

// -EIPlayOptions=accept|cancel|keep with -EIPlayEsc=options: in real seconds
// after the screen opens, a -options.png at +1 (Graphics), Sound clicked at
// +1.5 and volume_sfx 40 steps up (Right) at +2 (-options-sound.png at
// +2.5), Screen with show_fps switched at +3 (-options-screen.png at +3.5),
// Remake › Gameplay at +4 with revive switched at +4.5 (-options-gameplay.png
// at +5), Controls at +5.5 with its "run" row double clicked, waiting for a
// key (-options-keys.png at +6), X pressed at +6.5 (walk's: the box,
// -options-keybox.png) and the box's ✓ at +7; at +7.5 ✓ (accept) or ✗
// (cancel: its box answered ✗; keep: ✓); the result logged at +8.5.
void AEIPlayGameMode::OptionsSmoke()
{
	// -EIPlayKeys (no menu): at 30 % of the run the added key actions through
	// their handlers: select all; the view stored in slot 1 after a zoom in,
	// slot 2 recalled (the default view), slot 1 recalled; weapon cell 1 by its
	// key; the polled keys and the mapping context as the player's key map
	// left them (keys_log).
	// -EIPlayRampShot: at half the run the ramped frame as presented
	// (-ramp.png, EIScreenRamp's shot) beside the engine's own screenshot
	// (-noramp.png, taken before the pass).
	static bool bRampShot = false;
	if (!bRampShot && FParse::Param(FCommandLine::Get(), TEXT("EIPlayRampShot")) && Elapsed >= PlaySeconds * 0.5f)
	{
		bRampShot = true;
		const FString Base = FPaths::GetBaseFilename(PlayLog, false);
		EIScreenRamp::Shot(Base + TEXT("-ramp.png"));
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-noramp.png"), true, false);
	}
	static int32 KeysStep = 0;
	if (KeysStep == 0 && FParse::Param(FCommandLine::Get(), TEXT("EIPlayKeys")) && Elapsed >= PlaySeconds * 0.3f)
	{
		KeysStep = 1;
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		AEICameraPawn* Cam = PC ? Cast<AEICameraPawn>(PC->GetPawn()) : nullptr;
		if (PC && Cam)
		{
			FVector At;
			float Yaw, D0, D1, D2, D3, Tilt;
			PC->SelectAll();
			OptionsLog += FString::Printf(TEXT(" keys: select_all %d of %d"), PC->Selection().Num(), PC->PartyUnits().Num());
			Cam->GetPose(At, Yaw, D0, Tilt);
			Cam->Zoom(3.0f);
			Cam->GetPose(At, Yaw, D1, Tilt);
			PC->ViewSlot(1, true);
			PC->ViewSlot(2, false);
			Cam->GetPose(At, Yaw, D2, Tilt);
			PC->ViewSlot(1, false);
			Cam->GetPose(At, Yaw, D3, Tilt);
			OptionsLog += FString::Printf(TEXT(" view start %.0f zoomed %.0f stored; slot2 %.0f slot1 %.0f (stores %d recalls %d)"), D0, D1, D2, D3, PC->ViewStores, PC->ViewRecalls);
			if (AEIHUD* Hud = Cast<AEIHUD>(PC->GetHUD()))
			{
				const int32 Before = Hud->WeaponActive;
				const bool bSel = Hud->KeySelectWeapon(1);
				OptionsLog += FString::Printf(TEXT(" weapon cells %d active %d key2 %d"), Hud->WeaponCells, Before, bSel ? 1 : 0);
			}
			OptionsLog += FString::Printf(TEXT(" aim head '%s' body '%s' zoom in '%s' out '%s' camera1 '%s' select_all '%s' weapon4 '%s'"),
				*AEIPlayerController::OptionKeys(TEXT("cs_head")), *AEIPlayerController::OptionKeys(TEXT("cs_body")),
				*AEIPlayerController::OptionKeys(TEXT("camera_zoom_in")), *AEIPlayerController::OptionKeys(TEXT("camera_zoom_out")),
				*AEIPlayerController::OptionKeys(TEXT("camera1")), *AEIPlayerController::OptionKeys(TEXT("select_all")),
				*AEIPlayerController::OptionKeys(TEXT("weapon4")));
			if (const UInputMappingContext* Ctx = PC->MappingContext())
			{
				FString Mapped;
				for (const FEnhancedActionKeyMapping& M : Ctx->GetMappings())
				{
					if (M.Action && (M.Key == EKeys::F9 || M.Key == EKeys::F7 || M.Key == EKeys::F4 || M.Key == EKeys::PageUp || M.Key == EKeys::G || M.Key == EKeys::Equals))
					{
						Mapped += FString::Printf(TEXT(" %s->%s"), *M.Key.GetFName().ToString(), *M.Action->GetName());
					}
				}
				OptionsLog += TEXT(" map") + Mapped;
			}
		}
	}
	// -EIPlaySoundToggle (with -EIAudioDevice): at 50 % of the run
	// reverse_stereo flipped as the Options screen's live row does; the
	// swapped frames logged then and 2 s later.
	static int32 SoundStep = 0;
	static double SoundAt = 0.0;
	if (SoundStep < 2 && FParse::Param(FCommandLine::Get(), TEXT("EIPlaySoundToggle")))
	{
		const double Now = FPlatformTime::Seconds();
		if (SoundStep == 0 && Elapsed >= PlaySeconds * 0.5f)
		{
			const int32 Was = EIOptions::Get("reverse_stereo");
			OptionsLog += FString::Printf(TEXT(" sound: reverse_stereo %d swapped %lld processed %lld ->"), Was,
				FSubmixEffectEISwap::SwappedFrames(), FSubmixEffectEISwap::ProcessedFrames());
			EIOptions::Set("reverse_stereo", Was ? 0 : 1);
			SoundAt = Now;
			SoundStep = 1;
		}
		else if (SoundStep == 1 && Now - SoundAt >= 2.0)
		{
			OptionsLog += FString::Printf(TEXT(" %d swapped %lld processed %lld;"), EIOptions::Get("reverse_stereo"),
				FSubmixEffectEISwap::SwappedFrames(), FSubmixEffectEISwap::ProcessedFrames());
			SoundStep = 2;
		}
	}
	// -EIPlayMarks (no menu, with -EIPlayStill): at 25 % of the run the party
	// selected and ordered through the controller to a point 8..14 m away
	// (-marks.png at +0.15 s: the dots, the ring, the selection's mark); at +2
	// the game paused and the selection ordered back (primed marks,
	// -marks-paused.png at +2.3), at +2.6 ordered again in the pause (the
	// first marks replaced), unpaused at +3; at +3.5 the hero's attack marks on
	// the nearest other unit. The order marks' fields log each step.
	static int32 MarksStep = 0;
	static float MarksClock = 0.0f;
	static FVector MarksFrom = FVector::ZeroVector, MarksGoal = FVector::ZeroVector;
	if (MarksStep < 6 && FParse::Param(FCommandLine::Get(), TEXT("EIPlayMarks")))
	{
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		const AEIOrderMarks* Marks = AEIOrderMarks::Find(this);
		const FString Base = FPaths::GetBaseFilename(PlayLog, false);
		auto Log = [this, Marks](const TCHAR* Step)
		{
			const AEIParticles* Fx = AEIParticles::Find(this);
			OptionsLog += FString::Printf(TEXT(" marks %s: orders %d dots %d/%d rings %d crosses %d replaced %d last '%s' triangle %d through %d/%d;"), Step,
				Marks ? Marks->Orders : -1, Marks ? Marks->PathMarks : -1, Marks ? Marks->PathDots : -1, Marks ? Marks->Rings : -1,
				Marks ? Marks->Crosses : -1, Marks ? Marks->PausedReplaced : -1, Marks ? *Marks->LastOrder : TEXT(""), Marks ? Marks->TriangleUnits : -1,
				Fx ? Fx->ThroughMarks : -1, Fx ? Fx->OrderMarks : -1);
		};
		// -EIPlayMarksBridge / -EIPlayMarksSnow: until the order, the units within 30 m of the hero other than its own
		// die (zone 1's bridge has an ogre by it), so the order is the hero's.
		if (PC && MarksStep == 0 && (FParse::Param(FCommandLine::Get(), TEXT("EIPlayMarksBridge")) || FParse::Param(FCommandLine::Get(), TEXT("EIPlayMarksSnow")))
			&& !PC->PartyUnits().IsEmpty() && PC->PartyUnits()[0].IsValid())
		{
			const FVector HeroAt = PC->PartyUnits()[0]->GetActorLocation();
			for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			{
				if (It->IsAlive() && !It->bPlayerUnit && FVector::Dist2D(It->GetActorLocation(), HeroAt) < 3000.0) It->Kill();
			}
		}
		if (PC && MarksStep == 0 && Elapsed >= PlaySeconds * 0.25f && !PC->PartyUnits().IsEmpty() && PC->PartyUnits()[0].IsValid())
		{
			PC->SelectAll();
			MarksFrom = PC->PartyUnits()[0]->GetActorLocation();
			FVector Goal;
			bool bGoal = false;
			for (int32 Try = 0; Try < 50 && !bGoal; ++Try)
			{
				bGoal = EINavQuery::RandomPoint(this, PC->PartyUnits()[0].Get(), MarksFrom, 14.0f, Goal) && FVector::Dist2D(Goal, MarksFrom) > 800.0f;
			}
			MarksGoal = bGoal ? Goal : MarksFrom + FVector(1000.0, 0.0, 0.0);
			// -EIPlayMarksWater: the deepest water within 25 m instead (option
			// path_through: the cross kept faded there).
			if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayMarksWater")) && Map)
			{
				float Best = -0.3f;
				for (int32 Dy = -50; Dy <= 50; ++Dy)
				{
					for (int32 Dx = -50; Dx <= 50; ++Dx)
					{
						const float X = float(MarksFrom.X / 100.0) + Dx * 0.5f, Y = float(-MarksFrom.Y / 100.0) + Dy * 0.5f;
						const float Depth = Map->WaterLevelAtEI(X, Y) - Map->HeightAtEI(X, Y);
						if (Depth > Best)
						{
							Best = Depth;
							MarksGoal = FVector(X * 100.0, -Y * 100.0, Map->HeightAtEI(X, Y) * 100.0);
						}
					}
				}
				OptionsLog += FString::Printf(TEXT(" marks water goal %s;"), Best > 0.3f ? *FString::Printf(TEXT("%.1f,%.1f depth %.1f m"), MarksGoal.X / 100.0, -MarksGoal.Y / 100.0, Best) : TEXT("none"));
			}
			// -EIPlayMarksSnow (CL-226): the nearest land point 8..25 m away whose drawn snow or sand stands at least
			// 0.1 m over the walked ground (gfx_soft_ground); -EIStart=x,y puts the party by a snow field.
			if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayMarksSnow")) && Map)
			{
				float Best = 1e9f, GroundZ = 0.0f, DrawnZ = 0.0f;
				for (int32 Dy = -50; Dy <= 50; ++Dy)
				{
					for (int32 Dx = -50; Dx <= 50; ++Dx)
					{
						const float X = float(MarksFrom.X / 100.0) + Dx * 0.5f, Y = float(-MarksFrom.Y / 100.0) + Dy * 0.5f;
						const float G = Map->HeightAtEI(X, Y), Drawn = Map->DrawnGroundAtEI(X, Y, G);
						const float D = float(Dx * Dx + Dy * Dy);
						if (Drawn - G >= 0.1f && Map->StandableHeightAtEI(X, Y) < G + 0.05f && D >= 256.0f && D < Best)
						{
							Best = D;
							GroundZ = G;
							DrawnZ = Drawn;
							MarksGoal = FVector(X * 100.0, -Y * 100.0, G * 100.0);
						}
					}
				}
				OptionsLog += Best < 1e9f ? FString::Printf(TEXT(" marks snow goal %.1f,%.1f ground %.2f drawn %.2f;"), MarksGoal.X / 100.0,
					-MarksGoal.Y / 100.0, GroundZ, DrawnZ) : FString(TEXT(" marks snow goal none;"));
			}
			// -EIPlayMarksBridge (GitHub #129): the nearest walkable floor at least 1.5 m over the ground with
			// water under it, within 40 m (a bridge deck); -EIStart=x,y puts the party by it.
			if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayMarksBridge")) && Map)
			{
				float Best = 1e9f, DeckZ = 0.0f, GroundZ = 0.0f, WaterZ = 0.0f;
				for (int32 Dy = -80; Dy <= 80; ++Dy)
				{
					for (int32 Dx = -80; Dx <= 80; ++Dx)
					{
						const float X = float(MarksFrom.X / 100.0) + Dx * 0.5f, Y = float(-MarksFrom.Y / 100.0) + Dy * 0.5f;
						const float G = Map->HeightAtEI(X, Y), S = Map->StandableHeightAtEI(X, Y), W = Map->WaterLevelAtEI(X, Y);
						const float D = float(Dx * Dx + Dy * Dy);
						if (S - G >= 1.5f && W > G + 0.3f && S > W + 0.5f && D >= 64.0f && D < Best)
						{
							Best = D;
							DeckZ = S;
							GroundZ = G;
							WaterZ = W;
							MarksGoal = FVector(X * 100.0, -Y * 100.0, S * 100.0);
						}
					}
				}
				OptionsLog += Best < 1e9f ? FString::Printf(TEXT(" marks bridge goal %.1f,%.1f deck %.2f ground %.2f water %.2f;"), MarksGoal.X / 100.0,
					-MarksGoal.Y / 100.0, DeckZ, GroundZ, WaterZ) : FString(TEXT(" marks bridge goal none;"));
				// None near: the nearest on the whole map, every metre, for a -EIStart by it.
				float Far = 1e18f;
				FVector2D FarAt(-1.0, -1.0);
				const FVector2D Size = Best < 1e9f ? FVector2D::ZeroVector : Map->SizeEI();
				for (int32 Y = 0; Y < int32(Size.Y); ++Y)
				{
					for (int32 X = 0; X < int32(Size.X); ++X)
					{
						const float G = Map->HeightAtEI(X + 0.5f, Y + 0.5f), S = Map->StandableHeightAtEI(X + 0.5f, Y + 0.5f);
						const float D = FMath::Square(X + 0.5f - float(MarksFrom.X / 100.0)) + FMath::Square(Y + 0.5f + float(MarksFrom.Y / 100.0));
						const float W = Map->WaterLevelAtEI(X + 0.5f, Y + 0.5f);
						if (S - G >= 1.5f && W > G + 0.3f && S > W + 0.5f && D < Far)
						{
							Far = D;
							FarAt = FVector2D(X + 0.5f, Y + 0.5f);
						}
					}
				}
				if (Far < 1e18f) OptionsLog += FString::Printf(TEXT(" marks bridge far %.1f,%.1f;"), FarAt.X, FarAt.Y);
			}
			// CL-644: zone1's opening story blocks the hero while its line plays, and with the Russian voice the line
			// outlasts this step, so the order was refused (marks orders 0). As the other smokes do, the smoke clears it.
			for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits()) if (U.IsValid()) U->bScriptBlocked = false;
			PC->SmokeOrderMove(MarksGoal);
			Log(TEXT("move"));
			MarksClock = 0.0f;
			MarksStep = 1;
		}
		else if (PC && MarksStep > 0)
		{
			MarksClock += FApp::GetDeltaTime();
			const float At[6] = {0.0f, 0.15f, 2.0f, 2.3f, 2.6f, 3.5f};
			if (MarksClock >= At[MarksStep])
			{
				switch (MarksStep)
				{
				case 1:
					FScreenshotRequest::RequestScreenshot(Base + TEXT("-marks.png"), true, false);
					Log(TEXT("shot"));
					// The marks' heights at the goal (GitHub #129): the ring's and the dots' within 1.5 m of it.
					if (const AEIParticles* Fx = AEIParticles::Find(this))
					{
						float GX = float(MarksGoal.X / 100.0), GY = float(-MarksGoal.Y / 100.0);
						// The target mark's own place (a ring, or a cross where the way ends short), and the ground and floor there.
						const int32 TargetType = [&] { ei::Vec3 Any; return Fx->LastOrderMarkAt(0x203b, Any) && !Fx->LastOrderMarkAt(0x203a, Any) ? 0x203b : 0x203a; }();
						if (ei::Vec3 R; Fx->LastOrderMarkAt(TargetType, R))
						{
							GX = R.x;
							GY = R.y;
							OptionsLog += FString::Printf(TEXT(" marks ring at %.1f,%.1f z %.2f ground %.2f floor %.2f water %.2f drawn %.2f;"), R.x, R.y, R.z,
								Map ? Map->HeightAtEI(R.x, R.y) : 0.0f, Map ? Map->StandableHeightAtEI(R.x, R.y) : 0.0f, Map ? Map->WaterLevelAtEI(R.x, R.y) : 0.0f,
								Map ? Map->DrawnGroundAtEI(R.x, R.y, Map->HeightAtEI(R.x, R.y)) : 0.0f);
						}
						float Lo, Hi, DLo, DHi;
						int32 A, DA;
						const int32 Ring = Fx->OrderMarkHeights(TargetType, GX, GY, 3.0f, Lo, Hi, A);
						const int32 Dots = Fx->OrderMarkHeights(0x2039, GX, GY, 3.0f, DLo, DHi, DA);
						OptionsLog += FString::Printf(TEXT(" marks goal heights ring %d %.2f..%.2f dots %d %.2f..%.2f alpha %d;"), Ring, Ring ? Lo : 0.0f, Ring ? Hi : 0.0f,
							Dots, Dots ? DLo : 0.0f, Dots ? DHi : 0.0f, Dots ? DA : -1);
						// CL-226: the dots on drawn snow or sand, and those under its surface (more than 2 cm).
						if (Map)
						{
							int32 OnSoft = 0, Under = 0;
							float Worst = 0.0f;
							Fx->ForEachOrderMarkParticle(0x2039, [&](const ei::Vec3& P)
							{
								const float G = Map->HeightAtEI(P.x, P.y), Drawn = Map->DrawnGroundAtEI(P.x, P.y, G);
								if (Drawn - G < 0.05f) return;
								++OnSoft;
								Under += P.z < Drawn - 0.02f ? 1 : 0;
								Worst = FMath::Max(Worst, Drawn - P.z);
							});
							OptionsLog += FString::Printf(TEXT(" marks soft dots %d under %d worst %.3f;"), OnSoft, Under, Worst);
						}
					}
					break;
				case 2:
					SetTickableWhenPaused(true);  // the smoke's steps go on in the pause
					PC->SetPause(true);
					PC->SmokeOrderMove(MarksFrom);
					Log(TEXT("paused"));
					break;
				case 3:
					FScreenshotRequest::RequestScreenshot(Base + TEXT("-marks-paused.png"), true, false);
					break;
				case 4:
					PC->SmokeOrderMove(MarksGoal);
					Log(TEXT("again"));
					PC->SetPause(false);
					SetTickableWhenPaused(false);
					break;
				case 5:
				{
					AEIUnit* Hero = PC->PartyUnits()[0].Get();
					AEIUnit* Foe = nullptr;
					for (TActorIterator<AEIUnit> It(GetWorld()); Hero && It; ++It)
					{
						if (*It != Hero && It->IsAlive() && !It->bPlayerUnit
							&& (!Foe || FVector::DistSquared(It->GetActorLocation(), Hero->GetActorLocation()) < FVector::DistSquared(Foe->GetActorLocation(), Hero->GetActorLocation())))
						{
							Foe = *It;
						}
					}
					const AEIUnitAI* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
					if (Foe && AI)
					{
						PC->ShowOrderMarks(Hero, Foe->GetActorLocation(), ei::marks::Attack, AI->OrderReach(Foe));
						OptionsLog += FString::Printf(TEXT(" marks foe %.1f m reach %.2f m;"), FVector::Dist2D(Foe->GetActorLocation(), Hero->GetActorLocation()) / 100.0,
							AI->OrderReach(Foe) / 100.0f);
					}
					Log(TEXT("attack"));
					break;
				}
				default:
					break;
				}
				++MarksStep;
			}
		}
	}
	// -EIPlayAimOnce (no menu): at 30 % of the run, option aim_press_once:
	// the party selected, Num 5 (body) pressed, again (disarmed), Num 8 (head)
	// then Num 6 (right hand: switched); the cursor on the nearest other unit
	// (-aim.png at +0.5 s, the aimed cursor) and a click at +1: the hero's
	// attack aimed at the right hand, the aim gone after the click.
	static int32 AimStep = 0;
	static float AimClock = 0.0f;
	if (AimStep < 3 && FParse::Param(FCommandLine::Get(), TEXT("EIPlayAimOnce")))
	{
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		AEIUnit* Hero = PC && !PC->PartyUnits().IsEmpty() ? PC->PartyUnits()[0].Get() : nullptr;
		if (PC && Hero && AimStep == 0 && Elapsed >= PlaySeconds * 0.3f)
		{
			PC->SelectAll();
			FString Seq;
			for (const int32 K : {1, 1, 0, 2})
			{
				PC->AimKeyPressed(K);
				Seq += FString::Printf(TEXT("%s%d"), Seq.IsEmpty() ? TEXT("") : TEXT(","), PC->AimNow());
			}
			AEIUnit* Foe = nullptr;
			for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			{
				if (*It != Hero && It->IsAlive() && !It->bPlayerUnit
					&& (!Foe || FVector::DistSquared(It->GetActorLocation(), Hero->GetActorLocation()) < FVector::DistSquared(Foe->GetActorLocation(), Hero->GetActorLocation())))
				{
					Foe = *It;
				}
			}
			FVector2D Screen = FVector2D::ZeroVector;
			const bool bOnScreen = Foe && PC->ProjectWorldLocationToScreen(Foe->GetActorLocation() + FVector(0.0, 0.0, 60.0), Screen);
			if (bOnScreen)
			{
				PC->PlaceCursor(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
			}
			OptionsLog += FString::Printf(TEXT(" aim presses [%s] armed %d foe %s %s;"), *Seq, PC->ArmedAim, Foe ? *Foe->DisplayName : TEXT("-"), bOnScreen ? TEXT("on screen") : TEXT("off screen"));
			AimClock = 0.0f;
			AimStep = 1;
		}
		else if (PC && Hero && AimStep > 0)
		{
			AimClock += FApp::GetDeltaTime();
			if (AimStep == 1 && AimClock >= 0.5f)
			{
				FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-aim.png"), true, false);
				AimStep = 2;
			}
			else if (AimStep == 2 && AimClock >= 1.0f)
			{
				PC->SmokeClick();
				const AEIUnitAI* AI = Cast<AEIUnitAI>(Hero->GetController());
				OptionsLog += FString::Printf(TEXT(" aim click: strike aim %d armed %d after;"), AI ? AI->StrikeAim : -9, PC->ArmedAim);
				AimStep = 3;
			}
		}
	}
	// -EIPlayGuide=<id> (no menu): at 30 % of the run the guide opened on that
	// topic (-guide.png at +1 s), the recent hints chosen at +1.5 (-guide-recent.png
	// at +2), a click on the list's third entry at +2.5, Esc at +3, the pointer
	// on the HUD's book at +3.5 (-book-tip.png at +5); the state in options_log.
	static int32 GuideStep = 0;
	static float GuideClock = 0.0f;
	static FString GuideId;
	if (GuideStep < 8 && FParse::Value(FCommandLine::Get(), TEXT("EIPlayGuide="), GuideId))
	{
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
		const FString Base = FPaths::GetBaseFilename(PlayLog, false);
		auto State = [Hud]
		{
			const SEIGuide* G = Hud->Guide.Get();
			return G ? FString::Printf(TEXT("up %d current '%s' entries %d lines %d first '%s' last '%s'"), G->IsUp() ? 1 : 0, *G->Current, G->Entries.Num(),
				G->ArticleLines.Num(), G->ArticleLines.Num() > 1 ? *G->ArticleLines[1] : TEXT(""), G->ArticleLines.IsEmpty() ? TEXT("") : *G->ArticleLines.Last())
				: FString(TEXT("none"));
		};
		if (Hud && GuideStep == 0 && Elapsed >= PlaySeconds * 0.3f)
		{
			Hud->OpenGuide(TEXT("guide/") + GuideId);
			GuideClock = 0.0f;
			GuideStep = 1;
		}
		else if (Hud && GuideStep > 0 && Hud->Guide.IsValid())
		{
			GuideClock += FApp::GetDeltaTime();
			const float At[8] = {0.0f, 1.0f, 1.5f, 2.0f, 2.5f, 3.0f, 3.5f, 5.0f};  // the tip after its delay (tooltip_time)
			if (GuideClock >= At[GuideStep])
			{
				SEIGuide& G = *Hud->Guide;
				switch (GuideStep)
				{
				case 1:
					FScreenshotRequest::RequestScreenshot(Base + TEXT("-guide.png"), true, false);
					OptionsLog += TEXT(" guide: ") + State();
					break;
				case 2:
					G.Select(TEXT("recent"));
					break;
				case 3:
					FScreenshotRequest::RequestScreenshot(Base + TEXT("-guide-recent.png"), true, false);
					OptionsLog += TEXT(" recent: ") + State() + TEXT(" lines [") + FString::Join(G.ArticleLines, TEXT(" | ")) + TEXT("]");
					break;
				case 4:
				{
					// The list's third row (Camera), clicked.
					const float K = FMath::Max(1.0f, float(GEngine->GameViewport->Viewport->GetSizeXY().Y) / 600.0f);
					const FVector2f Size(GEngine->GameViewport->Viewport->GetSizeXY());
					const float H = FMath::Min(500.0f, Size.Y / K - 40.0f) * K, W = FMath::Min(760.0f, Size.X / K - 40.0f) * K;
					const FVector2f Min((Size.X - W) * 0.5f, (Size.Y - H) * 0.5f);
					const float EntryH = EIUIFont::LineHeight(FMath::Max(8, FMath::RoundToInt(15.0f * K))) + 4.0f * K;
					G.ClickAt(FVector2f(Min.X + 14.0f * K + 40.0f * K, Min.Y + 40.0f * K + 4.0f * K + 2.5f * EntryH));
					OptionsLog += TEXT(" clicked: ") + State();
					break;
				}
				case 5:
				{
					FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
					OptionsLog += TEXT(" esc: ") + State() + FString::Printf(TEXT(" opens %d"), Hud->GuideOpens);
					FScreenshotRequest::RequestScreenshot(Base + TEXT("-guide-closed.png"), true, false);  // the HUD's book again
					break;
				}
				case 6:
					if (Hud->TutorialBook.bIsValid)
					{
						PC->SetMouseLocation(FMath::RoundToInt(Hud->TutorialBook.GetCenter().X), FMath::RoundToInt(Hud->TutorialBook.GetCenter().Y));
					}
					break;
				case 7:
					FScreenshotRequest::RequestScreenshot(Base + TEXT("-book-tip.png"), true, false);
					OptionsLog += FString::Printf(TEXT(" book: tips %d lines '%s'"), Hud->TutorialBookTips, *Hud->TutorialBookTip);
					break;
				default:
					break;
				}
				++GuideStep;
			}
		}
	}
	// -EIPlayTutorial=<id>[,<id>...] (no menu): at 30 % of the run the script's
	// "tutorial <id>" requests; in real seconds after them, a -tutorial.png at
	// +1.5, the tutorial key at +3 (-tutorial-last.png at +3.5), again at +5
	// (closed); the state in options_log.
	static int32 TutorialStep = 0;
	static float TutorialClock = 0.0f;
	static FString TutorialSpec;
	if (TutorialStep < 6 && FParse::Value(FCommandLine::Get(), TEXT("EIPlayTutorial="), TutorialSpec, false))
	{
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
		const FString Base = FPaths::GetBaseFilename(PlayLog, false);
		auto State = [Hud]
		{
			return FString::Printf(TEXT("visible %d current '%s' expanded %d alpha %.2f requests %d cues %d"), Hud->Tutorial.visible ? 1 : 0,
				UTF8_TO_TCHAR(Hud->Tutorial.current.c_str()), Hud->Tutorial.expanded ? 1 : 0, Hud->Tutorial.alpha(), Hud->TutorialRequests, Hud->TutorialCues);
		};
		if (Hud && TutorialStep == 0 && Elapsed >= PlaySeconds * 0.3f)
		{
			TArray<FString> Ids;
			TutorialSpec.ParseIntoArray(Ids, TEXT(","));
			for (const FString& Id : Ids)
			{
				Hud->RequestTutorial(Id);  // as the script's SendStringEvent "tutorial <id>"
			}
			TutorialClock = 0.0f;
			TutorialStep = 1;
			OptionsLog += TEXT(" tutorial: requested ") + TutorialSpec + TEXT(" pending '") + UTF8_TO_TCHAR(Hud->Tutorial.pending.c_str()) + TEXT("'");
		}
		else if (Hud && TutorialStep > 0)
		{
			TutorialClock += FApp::GetDeltaTime();
			const float At[6] = {0.0f, 1.5f, 3.0f, 3.5f, 5.0f, 5.5f};
			if (TutorialClock >= At[TutorialStep])
			{
				switch (TutorialStep)
				{
				case 1:
					FScreenshotRequest::RequestScreenshot(Base + TEXT("-tutorial.png"), true, false);
					OptionsLog += TEXT(" shown: ") + State();
					OptionsLog += Hud->TutorialCue.bIsValid ? FString::Printf(TEXT(" cue %.0f,%.0f %.0fx%.0f"), Hud->TutorialCue.Min.X, Hud->TutorialCue.Min.Y,
						Hud->TutorialCue.GetSize().X, Hud->TutorialCue.GetSize().Y) : FString(TEXT(" cue none"));
					// -EIPlayTutorialAct: the hero's aggressive / defensive mode
					// flipped (topic zt9 done: TutorialContext closes its card).
					if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTutorialAct")) && PC && !PC->PartyUnits().IsEmpty() && PC->PartyUnits()[0].IsValid())
					{
						AEIUnit* Hero = PC->PartyUnits()[0].Get();
						Hero->bAggressive = !Hero->bAggressive;
						OptionsLog += FString::Printf(TEXT(" acted: aggressive %d"), Hero->bAggressive ? 1 : 0);
					}
					break;
				case 2:
					if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTutorialAct")))
					{
						OptionsLog += TEXT(" after act: ") + State();
					}
					Hud->ShowLastTutorial();
					break;
				case 3:
					FScreenshotRequest::RequestScreenshot(Base + TEXT("-tutorial-last.png"), true, false);
					OptionsLog += TEXT(" key: ") + State();
					break;
				case 4:
					Hud->ShowLastTutorial();
					break;
				case 5:
					OptionsLog += TEXT(" key again: ") + State();
					break;
				default:
					break;
				}
				++TutorialStep;
			}
		}
	}
	// -EIGfxRowProbe: at 40 % of the run the camera low (gfx_depth_of_field) and a part cut
	// from the hero (gfx_severed_limbs); read back through gfx_dof_factor, severed_limbs_thrown.
	static bool bGfxProbe = false;
	if (!bGfxProbe && Elapsed >= PlaySeconds * 0.4f && FParse::Param(FCommandLine::Get(), TEXT("EIGfxRowProbe")))
	{
		bGfxProbe = true;
		if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
		{
			if (AEICameraPawn* Cam = Cast<AEICameraPawn>(PC->GetPawn()))
			{
				Cam->SetView(900.0f, -60.0f);
			}
			// -EIGfxSkyShot: the final shot looks up at the sky (gfx_clouds' sheet).
			if (FParse::Param(FCommandLine::Get(), TEXT("EIGfxSkyShot")) && !PC->PartyUnits().IsEmpty() && PC->PartyUnits()[0].IsValid())
			{
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				if (ACameraActor* Up = GetWorld()->SpawnActor<ACameraActor>(PC->PartyUnits()[0]->GetActorLocation() + FVector(0.0, 0.0, 300.0), FRotator(40.0, 30.0, 0.0), Params))
				{
					PC->SetViewTarget(Up);
				}
			}
			if (!PC->PartyUnits().IsEmpty() && PC->PartyUnits()[0].IsValid() && PC->PartyUnits()[0]->Figure)
			{
				OptionsLog += FString::Printf(TEXT(" sever thrown %d;"), PC->PartyUnits()[0]->Figure->SetSevered(1, true, FVector::ForwardVector));
			}
		}
	}
	// -EIPlayLightingSwitch=3/0/3: the lighting modes in turn within one session, a
	// -light<N>.png of each with what the sun's shadows run on.
	{
		static FString Switches;
		static const bool bSwitching = FParse::Value(FCommandLine::Get(), TEXT("EIPlayLightingSwitch="), Switches);
		static int32 SwitchStep = 0;
		static bool bSwitchShot = false;
		TArray<FString> Modes;
		if (bSwitching) Switches.ParseIntoArray(Modes, TEXT("/"));
		const float Slot = PlaySeconds / float(FMath::Max(1, Modes.Num()));
		if (bSwitching && SwitchStep < Modes.Num() && Elapsed >= Slot * float(SwitchStep) + (bSwitchShot ? Slot * 0.8f : 0.0f))
		{
			const FString Tag = FString::Printf(TEXT("%d"), SwitchStep);
			if (!bSwitchShot)
			{
				EIRenderLighting::ApplyPlayerMode(FCString::Atoi(*Modes[SwitchStep]));
				bSwitchShot = true;
			}
			else
			{
				const auto Int = [](const TCHAR* Name) { const auto* V = IConsoleManager::Get().FindConsoleVariable(Name); return V ? V->GetInt() : -1; };
				OptionsLog += FString::Printf(TEXT(" [light %s mode %d effective %d virtual %d traced %d]"), *Tag, FCString::Atoi(*Modes[SwitchStep]), EIRenderLighting::EffectiveMode(),
					Int(TEXT("r.Shadow.Virtual.Enable")), Int(TEXT("r.RayTracing.Shadows")));
				FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-light") + Tag + TEXT(".png"), true, false);
				bSwitchShot = false;
				++SwitchStep;
			}
		}
	}
	// -EIPlayOptionsPages: every graphics page in turn, a
	// -page<N>.png of each and its rows as painted (clipped rows show as ELIDED).
	static int32 PageStep = 0;
	static float PageClock = 0.0f;
	static bool bPagesOpened = false;
	if (!bPagesOpened && Elapsed >= PlaySeconds * 0.3f && FParse::Param(FCommandLine::Get(), TEXT("EIPlayOptionsPages")))
	{
		bPagesOpened = true;
		OpenOptions();
	}
	if (OptionsPanel.IsValid() && OptionsPanel->IsUp() && FParse::Param(FCommandLine::Get(), TEXT("EIPlayOptionsPages")))
	{
		static const int32 Pages[] = {0, ei::options::ScreenGroup, ei::options::WorldGroup, ei::options::TerrainGroup, ei::options::LightingGroup, ei::options::PathGroup, ei::options::WaterGroup, ei::options::EffectsGroup};
		PageClock += FApp::GetDeltaTime();
		if (PageStep < int32(UE_ARRAY_COUNT(Pages)) * 2 && PageClock >= 0.6f)
		{
			PageClock = 0.0f;
			const int32 Page = Pages[PageStep / 2];
			if (PageStep % 2 == 0)
			{
				OptionsPanel->ShowGroup(Page);
			}
			else
			{
				FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + FString::Printf(TEXT("-page%d.png"), Page), true, false);
				FString Painted;
				for (const auto& Row : OptionsPanel->GraphicsPaintRows)
				{
					Painted += FString::Printf(TEXT(" %s=%s%s%s;"), *Row.Label.Text, *Row.Value.Text, Row.Label.bElided ? TEXT(" LABEL-ELIDED") : TEXT(""), Row.Value.bElided ? TEXT(" VALUE-ELIDED") : TEXT(""));
				}
				OptionsLog += FString::Printf(TEXT(" [page %d rows %d:%s]"), Page, OptionsPanel->Rows.Num(), *Painted);
			}
			++PageStep;
		}
		else if (PageStep >= int32(UE_ARRAY_COUNT(Pages)) * 2 && PageClock >= 0.6f)
		{
			OptionsPanel->Close();  // the run's clock stops under the menu's pause
		}
	}
	static FString Mode;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIPlayOptions="), Mode);
	if (!bOn || OptionsSmokeStep >= 17 || !OptionsPanel.IsValid())
	{
		return;
	}
	SEIOptions& O = *OptionsPanel;
	if (OptionsSmokeStep == 0)
	{
		if (O.IsUp())
		{
			OptionsSmokeClock = 0.0f;
			++OptionsSmokeStep;
		}
		return;
	}
	OptionsSmokeClock += FApp::GetDeltaTime();
	const float Steps[17] = {0.0f, 1.0f, 1.5f, 2.0f, 2.5f, 3.0f, 3.5f, 4.0f, 4.5f, 5.0f, 5.5f, 6.0f, 6.5f, 7.0f, 7.5f, 8.0f, 8.5f};
	if (OptionsSmokeClock < Steps[OptionsSmokeStep])
	{
		return;
	}
	const FString Base = FPaths::GetBaseFilename(PlayLog, false);
	auto Page = [this, &O]
	{
		FString Rows;
		for (const TPair<int32, SEIOptions::FRow>& P : O.Rows)
		{
			const FString Value = P.Value.Kind == ei::options::RowKind::Keys ? P.Value.Keys
				: P.Value.Kind == ei::options::RowKind::Link ? TEXT("->") : P.Value.Kind == ei::options::RowKind::Slider
				? FString::FromInt(O.Values[TCHAR_TO_UTF8(*P.Value.Name)]) : O.SwitchText(P.Value);
			Rows += FString::Printf(TEXT("%s%d:%s=%s%s"), Rows.IsEmpty() ? TEXT("") : TEXT(" | "), P.Key, *P.Value.Label, *Value, P.Value.bApplied ? TEXT("") : TEXT("(grey)"));
		}
		OptionsLog += FString::Printf(TEXT(" [%s sel %d: %s]"), *O.Title(O.Group), O.Sel, *Rows);
	};
	switch (OptionsSmokeStep)
	{
	case 1:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-options.png"), true, false);
		Page();
		break;
	case 2:
		O.ClickAt(SEIOptions::GroupPoint(1), false);
		break;
	case 3:
		O.Sel = 0;
		for (int32 I = 0; I < 40; ++I)
		{
			O.Key(EKeys::Right);
		}
		OptionsLog += FString::Printf(TEXT(" sfx_gain %.2f"), EIOptions::Gain(EIOptions::ESound::Sfx));
		break;
	case 4:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-options-sound.png"), true, false);
		Page();
		break;
	case 5:
		O.ClickAt(SEIOptions::GroupPoint(ei::options::ScreenGroup), false);
		O.ClickAt(SEIOptions::RowPoint(ei::options::find("show_fps")->row, true), false);
		// -EIPlayScreenRows: the resolution three sizes on, the render scale to 50 %.
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayScreenRows")))
		{
			O.Sel = 1;
			for (int32 I = 0; I < 3; ++I)
			{
				O.Key(EKeys::Right);
			}
			O.Sel = 2;
			for (int32 I = 0; I < 4; ++I)
			{
				O.Key(EKeys::Left);
			}
			OptionsLog += FString::Printf(TEXT(" screen rows: resolution %d render_scale %d percentage %.1f"), EIOptions::Get("resolution"),
				EIOptions::Get("render_scale"), EIOptions::RenderScaleApplied());
		}
		break;
	case 6:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-options-screen.png"), true, false);
		Page();
		break;
	case 7:
		// The Gameplay tab (once Remake, then its Gameplay link).
		O.ClickAt(SEIOptions::GroupPoint(ei::options::GameplayGroup), false);
		Page();
		break;
	case 8:
		// -EIPlayOptionsInterface: the Interface tab instead, the pointer on the hit result row for its tip.
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayOptionsInterface")))
		{
			O.ClickAt(SEIOptions::GroupPoint(ei::options::InterfaceGroup), false);
			O.HoverAt(SEIOptions::RowPoint(ei::options::find("show_flying_hp")->row, false));
			break;
		}
		O.ClickAt(SEIOptions::RowPoint(ei::options::find("revive")->row, true), false);
		O.HoverAt(SEIOptions::RowPoint(ei::options::find("revive")->row, false));
		break;
	case 9:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-options-gameplay.png"), true, false);
		Page();
		break;
	case 10:
		// Controls: the "run" row double clicked waits for a key.
		// The orders' key page, under Controls.
		O.ShowGroup(5);
		O.HoverAt(SEIOptions::RowPoint(4, false));
		O.ClickAt(SEIOptions::RowPoint(4, false), true);
		break;
	case 11:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-options-keys.png"), true, false);
		Page();
		OptionsLog += FString::Printf(TEXT(" waiting %d tip '%s'"), O.bWaiting ? 1 : 0, *O.TipAt(SEIOptions::RowPoint(4, false)).Replace(TEXT("\n"), TEXT(" / ")));
		break;
	case 12:
		// X: walk's key, so the "already mapped" box asks first.
		O.PressKey(EKeys::X);
		OptionsLog += FString::Printf(TEXT(" pressed X boxes %d"), O.Boxes);
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-options-keybox.png"), true, false);
		break;
	case 13:
		if (MenuBox.IsValid() && MenuBox->IsUp())
		{
			OptionsLog += FString::Printf(TEXT(" box '%s' / '%s'"), *MenuBox->Title, *MenuBox->Message);
			MenuBox->Answer(true);
		}
		Page();
		// Game: the difficulty switched (the campaign's rule), the page shot.
		O.ClickAt(SEIOptions::GroupPoint(ei::options::GameplayGroup), false);
		OptionsLog += FString::Printf(TEXT(" difficulty before %d"), EIDifficultyLevel());
		O.ClickAt(SEIOptions::RowPoint(ei::options::find("difficulty")->row, true), false);
		Page();
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-options-game.png"), true, false);
		break;
	case 14:
		O.ClickAt(Mode == TEXT("accept") ? FVector2f(250.0f, 550.0f) : FVector2f(550.0f, 550.0f), false);
		OptionsLog += FString::Printf(TEXT(" %s boxes %d"), *Mode, O.Boxes);
		break;
	case 15:
		if (MenuBox.IsValid() && MenuBox->IsUp())
		{
			MenuBox->Answer(Mode == TEXT("keep"));
		}
		break;
	case 16:
	{
		FString File;
		FFileHelper::LoadFileToString(File, *EIOptions::Path());
		// The controller's map: which input action X and Z now drive.
		FString XAction, ZAction;
		if (const AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()); PC && PC->MappingContext())
		{
			for (const FEnhancedActionKeyMapping& M : PC->MappingContext()->GetMappings())
			{
				FString& Into = M.Key == EKeys::X ? XAction : M.Key == EKeys::Z ? ZAction : File;
				if (&Into != &File && M.Action)
				{
					Into += (Into.IsEmpty() ? TEXT("") : TEXT(",")) + M.Action->GetName();
				}
			}
			OptionsLog += FString::Printf(TEXT(" applied %d X->%s Z->%s run '%s' walk '%s'"), PC->KeyBindingsApplied, *XAction, *ZAction,
				*AEIPlayerController::OptionKeys(TEXT("run")), *AEIPlayerController::OptionKeys(TEXT("walk")));
		}
		OptionsLog += FString::Printf(TEXT(" difficulty now %d file %d"), EIDifficultyLevel(), EIOptions::Get("difficulty"));
		OptionsLog += FString::Printf(TEXT(" closed %d esc_open %d sfx %d show_fps %d revive_now %d gain %.2f file [%s]"), O.IsUp() ? 0 : 1,
			IsEscMenuOpen() ? 1 : 0, EIOptions::Get("volume_sfx"), EIOptions::Get("show_fps"), UEIGameplaySettings::ReviveNow(),
			EIOptions::Gain(EIOptions::ESound::Sfx), *File.Replace(TEXT("\n"), TEXT(" ")).TrimEnd());
		break;
	}
	default:
		break;
	}
	++OptionsSmokeStep;
}

FORCENOINLINE void AEIPlayGameMode::OptionsFields(FJsonObject& J) const
{
	if (const AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController())) PC->DirectFields(J);
	EIRenderLighting::Fields(J);
	EIGraphicsSettings::Fields(GetWorld(), J);
	J.SetNumberField(TEXT("visible_frame_ms_max"), VisibleFrameMsMax);
	J.SetNumberField(TEXT("visible_hitches_50ms"), VisibleHitches50);
	J.SetNumberField(TEXT("visible_hitches_100ms"), VisibleHitches100);
	J.SetStringField(TEXT("options_log"), OptionsLog.TrimStart());
	J.SetNumberField(TEXT("options_opens"), OptionsPanel.IsValid() ? OptionsPanel->Opens : 0);
	J.SetBoolField(TEXT("options_open"), OptionsPanel.IsValid() && OptionsPanel->IsUp());
	J.SetStringField(TEXT("options_file"), EIOptions::Path());
	// smile_faces, free_run and stamina_regen.
	if (const AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
	{
		J.SetNumberField(TEXT("smile_units"), GS->SmileUnits);
		J.SetNumberField(TEXT("smile_parties"), GS->SmileParties);
		J.SetNumberField(TEXT("fights_ended"), GS->FightsEnded);
		J.SetNumberField(TEXT("fights_won"), GS->FightsWon);
	}
	if (const AEIPortraits* Faces = AEIPortraits::Find(GetWorld()))
	{
		J.SetNumberField(TEXT("face_smiles"), Faces->ExpressionShows[1]);
	}
	float Saved = 0.0f;
	int32 Continuous = 0;
	for (const AEIUnit* U : Party)
	{
		Saved += U ? U->FreeRunSaved : 0.0f;
		Continuous += U ? U->ContinuousRegenSteps : 0;
	}
	J.SetNumberField(TEXT("free_run_saved"), Saved);
	J.SetNumberField(TEXT("continuous_regen_steps"), Continuous);
	// The brightness / contrast / gamma ramp: the back buffer's pass and its frames.
	J.SetBoolField(TEXT("screen_ramp"), EIOptions::ScreenRamp());
	J.SetNumberField(TEXT("screen_ramp_frames"), EIScreenRamp::Frames());
	J.SetNumberField(TEXT("display_applied"), EIOptions::DisplayApplied());
	// reverse_stereo / cave_echo: the samples' submixes.
	if (const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this))
	{
		J.SetBoolField(TEXT("sound_submixes"), Audio->bSubmixes);
		J.SetBoolField(TEXT("sound_swap"), Audio->bSwapOn);
		J.SetBoolField(TEXT("sound_reverb"), Audio->bReverbOn);
		J.SetBoolField(TEXT("sound_cave"), Audio->bCaveZone);
		J.SetNumberField(TEXT("sound_submix_waves"), Audio->SubmixWaves);
		J.SetNumberField(TEXT("sound_swapped_frames"), double(FSubmixEffectEISwap::SwappedFrames()));
		J.SetNumberField(TEXT("sound_processed_frames"), double(FSubmixEffectEISwap::ProcessedFrames()));
		J.SetBoolField(TEXT("sound_effects_settled"), Audio->bEffectsSettled);
	}
	// select_type / show_path: the selection's and the orders' marks.
	if (const AEIOrderMarks* Marks = AEIOrderMarks::Find(this))
	{
		J.SetNumberField(TEXT("order_marks_orders"), Marks->Orders);
		J.SetNumberField(TEXT("order_path_marks"), Marks->PathMarks);
		J.SetNumberField(TEXT("order_path_dots"), Marks->PathDots);
		J.SetNumberField(TEXT("order_rings"), Marks->Rings);
		J.SetNumberField(TEXT("order_crosses"), Marks->Crosses);
		J.SetNumberField(TEXT("order_paused_replaced"), Marks->PausedReplaced);
		J.SetStringField(TEXT("order_last"), Marks->LastOrder);
		J.SetNumberField(TEXT("selection_triangle_units"), Marks->TriangleUnits);
	}
	if (const AEIParticles* Fx = AEIParticles::Find(this))
	{
		J.SetNumberField(TEXT("order_mark_effects"), Fx->OrderMarks);
		J.SetNumberField(TEXT("order_marks_primed"), Fx->PrimedMarks);
	}
	int32 Selected = 0, White = 0;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		Selected += It->IsSelected() ? 1 : 0;
		White += It->IsSelected() && It->Figure && It->Figure->LitBy(UEIFigureComponent::LitSelected) && It->Figure->LitParts() > 0 ? 1 : 0;
	}
	J.SetNumberField(TEXT("selected_count"), Selected);
	// TutorialContext: its samples, the topics done, the fights' closes.
	if (const APlayerController* PCx = GetWorld()->GetFirstPlayerController())
	{
		if (const AEIHUD* Hud = Cast<AEIHUD>(PCx->GetHUD()))
		{
			J.SetNumberField(TEXT("tutorial_samples"), Hud->TutorialSamples);
			J.SetNumberField(TEXT("tutorial_acted"), Hud->TutorialActed);
			J.SetStringField(TEXT("tutorial_acted_log"), Hud->TutorialActedLog.Left(400));
			J.SetNumberField(TEXT("tutorial_fight_closes"), Hud->TutorialFightCloses);
			J.SetNumberField(TEXT("tutorial_act_closes"), Hud->TutorialActCloses);
			J.SetNumberField(TEXT("tutorial_combat_samples"), Hud->TutorialCombatSamples);
			J.SetBoolField(TEXT("tutorial_combat"), Hud->Tutorial.combat);
			J.SetBoolField(TEXT("tutorial_visible"), Hud->Tutorial.visible);
			J.SetStringField(TEXT("tutorial_current"), UTF8_TO_TCHAR(Hud->Tutorial.current.c_str()));
			J.SetStringField(TEXT("tutorial_cue"), Hud->TutorialCue.bIsValid ? FString::Printf(TEXT("%.0f,%.0f %.0fx%.0f"), Hud->TutorialCue.Min.X,
				Hud->TutorialCue.Min.Y, Hud->TutorialCue.GetSize().X, Hud->TutorialCue.GetSize().Y) : FString());
			J.SetNumberField(TEXT("tutorial_book_tips"), Hud->TutorialBookTips);
		}
	}
	J.SetNumberField(TEXT("selected_white"), White);
	J.SetNumberField(TEXT("option_select_type"), EIOptions::Get("select_type"));
	J.SetNumberField(TEXT("option_show_path"), EIOptions::Get("show_path"));
	// resolution / render_scale: the screen percentage set and the viewport's size.
	J.SetNumberField(TEXT("render_scale_applied"), EIOptions::RenderScaleApplied());
	if (const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage")))
	{
		J.SetNumberField(TEXT("screen_percentage"), V->GetFloat());
	}
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		const FIntPoint Size = GEngine->GameViewport->Viewport->GetSizeXY();
		J.SetStringField(TEXT("viewport_size"), FString::Printf(TEXT("%dx%d"), Size.X, Size.Y));
	}
}

bool EIOpenOwnOptions(UObject* Owner, TSharedPtr<SEIOptions>& Screen, TSharedPtr<SEIMessageBox>& Box,
	TObjectPtr<UTexture2D>& Saveload, TObjectPtr<UTexture2D>& Scrollbar, TFunction<void()> OnClosed)
{
	UWorld* World = Owner ? Owner->GetWorld() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	if (!Saveload)
	{
		Saveload = EIInterfaceTexture(Owner, "saveload");
		Scrollbar = EIInterfaceTexture(Owner, "Scrollbar");
	}
	if (!Box.IsValid())
	{
		Box = SNew(SEIMessageBox);
		Box->SetTexture(Saveload);
		Viewport->AddViewportWidgetContent(Box.ToSharedRef(), 1006);
	}
	if (!Screen.IsValid())
	{
		Screen = SNew(SEIOptions);
		Viewport->AddViewportWidgetContent(Screen.ToSharedRef(), 1005);
		Screen->Setup(World, Saveload, Scrollbar, Box);
		Screen->OnClosed = MoveTemp(OnClosed);
	}
	// The view's frame, frozen and greyed behind the screen.
	TSharedPtr<FEIFrozenFrame> Frame = MakeShared<FEIFrozenFrame>();
	FEIFrozenFrame::Request(Frame);
	Screen->Open(Frame, false);
	return true;
}

void AEIMenuGameMode::OpenOptions()
{
	TWeakObjectPtr<AEIMenuGameMode> Self(this);
	if (EIOpenOwnOptions(this, OptionsScreen, OptionsBox, LoadSaveload, LoadScrollbar, [Self]
		{
			if (AEIMenuGameMode* M = Self.Get())
			{
				M->OptionsClosed();
			}
		}))
	{
		bBusy = true;
	}
}
