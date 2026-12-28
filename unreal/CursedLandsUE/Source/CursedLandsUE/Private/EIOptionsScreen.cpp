// The Options screen (ui/options_panel.gd OptionsPanel).
#include "EIOptionsScreen.h"
#include "EIFormats_rule_profiles.h"
#include "RHITypes.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/SlateFontInfo.h"
#include "EIUiState.h"
#include "EIPlayerNameDialog.h"
#include "EIRulesProfiles.h"
#include "EIGamepadSettings.h"
#include "EIGraphicsSettings.h"
#include "EIDiagnostics.h"
#include "EIMenuGameMode.h"
#include "EIPortOptions.h"
#include "EIPortable.h"
#include "Engine/GameViewportClient.h"
#include "EIPTPresets.h"
#include "EIGfxDetect.h"
#include "EIGamepadGlyph.h"
#include "Dom/JsonObject.h"
#include "EIGamepadSubsystem.h"
#include "EIRenderLighting.h"
#include "EIDlss.h"
#include "EIDlssFG.h"
#include "EIWikiBrowseText.h"

#include "EIAudioSubsystem.h"
#include "EIFormats_camp.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIMessageBox.h"
#include "EIFsr.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "EICoopPlayerController.h"
#include "EIPlayGameMode.h"
#include "EIGameMode.h"
#include "EIPortraits.h"
#include "EISaveScreens.h"
#include "EIText.h"
#include "EIVideoMemory.h"
#include "EIUIFont.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
const FLinearColor OptPanel(0.0f, 0.0f, 0.0f, float(0xa0) / 255.0f);  // Interface800.PANEL
const FLinearColor OptBar(FColor(0xa0, 0x68, 0x00, 0xc8));           // Interface800.BAR
const FLinearColor OptText(FColor(0xe4, 0xd7, 0xa7));                // Interface800.TEXT
const FLinearColor OptGrey(FColor(0xa0, 0xa0, 0xa0));                // Interface800.GREY

float OptWidth(const FString& S, int32 Px)
{
	const TSharedPtr<FSlateFontMeasure> M = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	return M.IsValid() ? float(M->Measure(S, EIUIFont::Info(Px)).X) : float(S.Len() * Px) * 0.5f;
}

FString Utf(const std::string& S)
{
	return UTF8_TO_TCHAR(S.c_str());
}

// The remake's gameplay rows: their labels, helps and choices (UEIGameplaySettings).
bool GameplayTexts(const FString& Name, FString& Label, FString& Help, TArray<FString>& Choices)
{
	auto OnOff = [&Choices] { Choices = {UEIGameplaySettings::OnOffChoice(0), UEIGameplaySettings::OnOffChoice(1)}; };
	if (Name == TEXT("armor_formula"))
	{
		Label = UEIGameplaySettings::ArmorFormulaLabel();
		Help = UEIGameplaySettings::ArmorFormulaHelp();
		Choices = {UEIGameplaySettings::ArmorFormulaChoice(0), UEIGameplaySettings::ArmorFormulaChoice(1)};
	}
	else if (Name == TEXT("sp_full_xp"))
	{
		Label = UEIGameplaySettings::SpFullXpLabel();
		Help = UEIGameplaySettings::SpFullXpHelp();
		Choices = {UEIGameplaySettings::SpFullXpChoice(0), UEIGameplaySettings::SpFullXpChoice(1), UEIGameplaySettings::SpFullXpChoice(2)};
	}
	else if (Name == TEXT("revive"))
	{
		Label = UEIGameplaySettings::ReviveLabel();
		Help = UEIGameplaySettings::ReviveHelp();
		OnOff();
	}
	else if (Name == TEXT("sp_death_notice"))
	{
		Label = UEIGameplaySettings::DeathNoticeLabel();
		Help = UEIGameplaySettings::DeathNoticeHelp();
		OnOff();
	}
	else if (Name == TEXT("merc_travel"))
	{
		Label = UEIGameplaySettings::MercTravelLabel();
		Help = UEIGameplaySettings::MercTravelHelp();
		OnOff();
	}
	else if (Name.StartsWith(TEXT("coop_")) || Name.StartsWith(TEXT("net_")))
	{
		static const TMap<FString, TPair<const TCHAR*, const TCHAR*>> CoopRows = {
			{TEXT("coop_full_xp"), {TEXT("Co-op experience distribution"), TEXT("Original: share kill and quest experience among player heroes, weighted by their experience; companions get none. Full for everyone: every hero and mercenary gets the whole reward. Full for main hero: each player hero gets the whole reward; their companions receive an equal party share.")}},
			{TEXT("coop_scale"), {TEXT("Scale monsters to player count"), TEXT("Co-op host: monsters get more health and hit harder for each player beyond the first (Light +25 % health / +12.5 % damage, Normal +50 % / +25 %, Strong +100 % / +50 % per extra player). Off: as the original.")}},
			{TEXT("coop_share_loot"), {TEXT("Shared loot"), TEXT("Co-op host: whatever a player finds — loot from bodies and chests, a theft, the money and items of a conversation or quest reward — every other player gets an identical copy of in their own bag, and the same money. Trades and items passed between players are not copied; quest items count for the whole party anyway. Off: as the original, a find belongs to whoever takes it.")}},
			{TEXT("coop_player_names"), {TEXT("Player names above heroes"), TEXT("Co-op: each player's name, in their colour, above their hero's head, so the heroes are easy to tell apart. Hidden while the hero cannot be seen. Single player is not affected. Off: as the original, no names.")}},
			{TEXT("net_upnp"), {TEXT("Open the port on the router"), TEXT("Co-op host: asks your router to forward UDP port 27015 to this computer so friends can join over the internet (UPnP, else NAT-PMP / PCP), and shows your external IP address to give them. The forwarding is removed when you stop hosting. Off: forward the port by hand.")}},
			{TEXT("coop_clock"), {TEXT("Shared pause and speed"), TEXT("One pause and speed for the whole co-op game. The host can grant guests permission to control them. Off: co-op always runs at normal speed.")}},
			{TEXT("coop_guest_clock"), {TEXT("Guest clock controls"), TEXT("Default guest permissions for new co-op games. Adjust each player in the Players menu. Permissions are saved with the campaign; loading restores them. Speed-only permission cannot resume a paused game.")}},
			{TEXT("coop_guest_saves"), {TEXT("Guest save controls"), TEXT("Allow guests to trigger the host's quicksave or quickload with F5/F8 and the Save/Load menu. Guests cannot choose other save files. Set each player's permissions in Players. Permissions are saved with the campaign.")}},
		};
		// In the player's language (EICoopLocalizedText.inl): the page showed these rows in English whatever it was.
		if (const auto* Row = CoopRows.Find(Name)) {Label = EIText::T(Row->Key);Help = EIText::T(Row->Value);}
		const auto Names = ei::options::choices(TCHAR_TO_UTF8(*Name));
		if (Names.empty()) OnOff();
		else for (const std::string& C : Names) Choices.Add(EIText::T(UTF8_TO_TCHAR(C.c_str())));
	}
	else if (Name == TEXT("mechanism_motion"))
	{
		Label = UEIGameplaySettings::MechanismMotionLabel();
		Help = UEIGameplaySettings::MechanismMotionHelp();
		Choices = {UEIGameplaySettings::MechanismMotionChoice(0), UEIGameplaySettings::MechanismMotionChoice(1)};
	}
	else if (Name == TEXT("character_buff_icons"))
	{
		Label = UEIGameplaySettings::BuffIconsLabel();
		Help = UEIGameplaySettings::BuffIconsHelp();
		OnOff();
	}
	else
	{
		return false;
	}
	return true;
}

// The Screen rows and cave_echo (GameData.REMAKE_OPTIONS), English: EIText translates them.
bool ScreenTexts(const FString& Name, const TCHAR*& Label, const TCHAR*& Help)
{
	if (Name == TEXT("sharper_art"))
	{
		Label = TEXT("Sharper artwork");
		Help = TEXT("Prepares 2× interface art and colour textures once from the main menu. Uses the GPU when available and falls back to the CPU. The game reuses saved textures on later loads. Uses extra disk space and video memory.");
	}
	else if (Name == TEXT("auto_exit"))
	{
		Label = TEXT("Automatic zone exits");
		Help = TEXT("Automatically opens travel when your party walks into an open exit. Off: click the ground inside the exit where the exit cursor appears. The host's setting applies in co-op; scripted story transfers still work.");
	}
	else if (Name == TEXT("spell_double_tap_self"))
	{
		Label = TEXT("Double-tap spell key to self-cast");
		Help = TEXT("Double-tap a friendly spell shortcut to self-cast. Extra taps are ignored until halfway through that cast; then double-tap again to queue another. One press selects a target. Off: a second press cancels selection.");
	}
	else if (Name == TEXT("cam_follow"))
	{
		Label = TEXT("Camera follows the hero");
		Help = TEXT("Modern camera: follows the selected hero until you pan away. Home, F1-F3 or a portrait double-click centres and resumes following. Moving a hero never pulls the camera back. Off: these controls centre without following.");
	}
	else if (Name == TEXT("cam_pan_speed"))
	{
		Label = TEXT("Camera pan speed (modern)");
		Help = TEXT("Speed of the modern camera's panning (keys, screen edges).");
	}
	else if (Name == TEXT("cam_rotate_speed"))
	{
		Label = TEXT("Camera turn speed (modern)");
		Help = TEXT("Speed of the modern camera's turning and tilting (drag, keys).");
	}
	else if (Name == TEXT("cam_zoom_speed"))
	{
		Label = TEXT("Camera zoom speed (modern)");
		Help = TEXT("Speed of the modern camera's zoom (wheel, keys).");
	}
	else if (Name == TEXT("cursor_size"))
    {
        Label = TEXT("Cursor size");
        Help = TEXT("Automatic scales the pointer with the window height. Choose a fixed size in screen pixels for a smaller or larger pointer.");
    }
    else if (Name == TEXT("direct_hints"))
    {
        Label = TEXT("Control guide");
        Help = TEXT("Compact shows a small view/cursor shortcut hint. Full guide adds movement keys and crosshair explanations. Off hides the lower guide.");
    }
    else if (Name == TEXT("enemy_hp_bars"))
	{
		Label = TEXT("Enemy health bars");
		Help = TEXT("A small health bar over nearby visible enemies who are hurt or fighting your party. Enemies in combat keep their bar at full health. Auto: while you play with a controller or by touch. Always: with every input. Off: as the original, health only in the unit panel. Third-person views show hurt characters and enemies in combat.");
	}
	else if (Name == TEXT("direct_fov_first"))
	{
		Label = TEXT("First-person FOV");
		Help = TEXT("Vertical field of view in first person.");
	}
	else if (Name == TEXT("direct_fov_third"))
	{
		Label = TEXT("Third-person FOV");
		Help = TEXT("Vertical field of view in third person.");
	}
	else if (Name == TEXT("direct_mouse_first"))
	{
		Label = TEXT("First-person look speed");
		Help = TEXT("Mouse sensitivity in first person. The midpoint is the default speed.");
	}
	else if (Name == TEXT("direct_mouse_third"))
	{
		Label = TEXT("Third-person look speed");
		Help = TEXT("Mouse sensitivity in third person. The midpoint is the default speed.");
	}
	else if (Name == TEXT("direct_invert_x"))
	{
		Label = TEXT("Invert mouse horizontal");
		Help = TEXT("Reverse horizontal mouse look in first and third person.");
	}
	else if (Name == TEXT("direct_invert_y"))
	{
		Label = TEXT("Invert mouse vertical");
		Help = TEXT("Reverse vertical mouse look in first and third person.");
	}
	else if (Name == TEXT("display_mode"))
	{
		Label = TEXT("Display mode");
		Help = TEXT("Windowed, fullscreen, or a borderless window covering the screen. Fullscreen uses a borderless window while DLSS frame generation is on.");
	}
	else if (Name == TEXT("resolution"))
	{
		Label = TEXT("Resolution");
		Help = TEXT("Window size when windowed; in fullscreen the 3D view is rendered at this size and scaled to the screen (the interface stays sharp).");
	}
	else if (Name == TEXT("render_scale"))
	{
		Label = TEXT("Render scale");
		Help = TEXT("Resolution of the 3D view relative to the window: below 100 % faster, above it sharper (supersampling).");
	}
	else if (Name == TEXT("lighting_mode"))
	{
		Label = TEXT("Indirect lighting");
		Help = TEXT("Choose Lumen, ReSTIR global illumination, ReSTIR path tracing or real-time path tracing. Path tracing costs more GPU time.");
	}
	else if (Name == TEXT("rtx_upscaling"))
	{
		Label = TEXT("NVIDIA DLSS");
		Help = TEXT("NVIDIA DLSS reconstructs the 3D view. DLAA uses native resolution; Quality, Balanced, Performance and Ultra Performance render fewer pixels. Overrides render scale while active. Requires a supported RTX GPU and Direct3D 12.");
	}
	else if (Name == TEXT("pt_ray_reconstruction"))
	{
		Label = TEXT("DLSS Ray Reconstruction");
		Help = TEXT("Reconstruct noisy ray-traced lighting. Automatic uses Ray Reconstruction with path tracing when DLSS or DLAA and a supported GPU and driver are available.");
	}
	else if (Name == TEXT("fsr_upscaling"))
	{
		Label = TEXT("FSR upscaling");
		Help = TEXT("Select FSR 3.1 or FSR 4 explicitly. FSR 4 requires a supported Radeon RX 7000 discrete GPU or RX 9000 or newer. FSR 3.1 also supports other compatible GPUs. Unavailable versions are disabled. Overrides Render scale while active.");
	}
	else if (Name == TEXT("fsr_quality"))
	{
		Label = TEXT("Upscale quality");
		Help = TEXT("Native AA renders at full resolution. Quality, Balanced and Performance render fewer pixels and reconstruct the image. Requires FSR upscaling to be selected.");
	}
	else if (Name == TEXT("fsr_frame_generation"))
	{
		Label = TEXT("Frame generation");
		Help = TEXT("Generate an extra frame during campaign gameplay, with or without FSR upscaling. FSR 3.1 supports compatible AMD and NVIDIA GPUs; FSR 4 requires Windows 11 and Radeon RX 9000 or newer. Pauses in menus, while loading and on focus loss. The FPS counter shows rendered FPS and measured presented FPS, including generated frames.");
	}
	else if (Name == TEXT("rtx_frame_generation"))
	{
		Label = TEXT("DLSS frame generation");
		Help = TEXT("Generate one extra display frame per rendered frame in campaign gameplay. Requires DLSS or DLAA, a compatible GPU and driver, and Windows hardware-accelerated GPU scheduling. NVIDIA Reflex is enabled automatically. Pauses during menus, loading and loss of focus. The FPS counter shows rendered and presented frames.");
	}
	else if (Name == TEXT("fps_limit"))
	{
		Label = TEXT("Frame rate limit");
		Help = TEXT("Highest frames per second; Display refresh = the monitor's refresh rate.");
	}
	else if (Name == TEXT("vsync"))
	{
		Label = TEXT("VSync");
		Help = TEXT("Wait for the monitor's refresh (no tearing).");
	}
	else if (Name == TEXT("skill_reset_button"))
	{
		Label = TEXT("Skill reset button");
		Help = TEXT("Show Reset skills in the camp. Skill and perk changes are applied when you accept them.");
	}
	else if (Name == TEXT("discord_presence"))
	{
		Label = TEXT("Discord activity");
		Help = TEXT("Show the current campaign location or main menu in the Windows Discord desktop app. Off clears the activity.");
	}
	else if (Name == TEXT("volume_master"))
	{
		Label = TEXT("Master volume");
		Help = TEXT("Volume of every game sound: effects, music, voices, videos and the interface. The sliders above set each kind within it.");
	}
	else if (Name == TEXT("cave_echo"))
	{
		Label = TEXT("Cave echo");
		Help = TEXT("Add echo to sounds in caves. Turn off for dry sound.");
	}
	else if (Name == TEXT("show_tutorial"))
	{
		Label = TEXT("Contextual hints");
		Help = TEXT("Show brief hints when useful. They fade after a few seconds or the relevant action, without pausing. The guide stays available when hints are off.");
	}
	else if (Name == TEXT("show_fps"))
	{
		Label = TEXT("Show FPS");
		Help = TEXT("A frames-per-second counter in the top right corner.");
	}
	else if (Name == TEXT("path_through"))
	{
		Label = TEXT("Show the move path through objects");
		Help = TEXT("The dots of a move path and the ring at its target stay visible under water, under arches and behind rocks and walls, faded where something covers them. Off: as the original, which hides them there.");
	}
	else if (Name == TEXT("aim_press_once"))
	{
		Label = TEXT("Aim keys: press once");
		Help = TEXT("Press an aimed-strike key (Num 8 head, Num 5 body …) once: its cursor stays until the next click. A click on a creature attacks it at that part; a click elsewhere, a right click, Esc or the same key again cancels it; another aim key switches. Off: as the original, the key must be held while clicking.");
	}
	else if (Name == TEXT("smile_faces"))
	{
		Label = TEXT("Smiling portraits");
		Help = TEXT("The party's portraits smile for a few seconds after a won fight (every living member), when a hero takes loot from a body or chest, and when a quest is finished or rewarded (the whole party). Co-op: also the hero who gets a copy of shared loot. A hit still shows pain at once. Off: as the original, a portrait smiles only after its character's kill.");
	}
	else if (Name == TEXT("free_run"))
	{
		Label = TEXT("Free running outside combat");
		Help = TEXT("Running costs no stamina while the party is out of combat. Combat running and spell costs stay normal. Injuries and carrying limits still apply. The host controls this rule.");
	}
	else if (Name == TEXT("stamina_regen"))
	{
		Label = TEXT("Always regenerate stamina");
		Help = TEXT("While moving, fighting or casting, party stamina regenerates at the health regeneration rate, even at full health. Standing idle retains the original faster stamina recovery. Running and spells still consume stamina. The host controls this rule.");
	}
	else if (Name == TEXT("start_zones"))
	{
		Label = TEXT("Starting areas on the travel map");
		Help = TEXT("The area where the campaign begins (the ruins where Zak wakes up) becomes a place on the travel map once you have left it, so the party can go back. You arrive at its path from the village; what was killed or taken there stays so, and the opening scenes do not play again. Co-op: the host's setting counts. Off: as the original, where its piece only leads to the village.");
	}
	else
	{
		return false;
	}
	return true;
}

// The remake's groups (GameData.REMAKE_OPTIONS): label and help.
bool RemakeGroupTexts(int32 G, const TCHAR*& Label, const TCHAR*& Help)
{
	// The port's own pages (2026-11-13): the tabs, the key pages under Controls and the advanced graphics page.
	switch (G)
	{
	case ei::options::ScreenGroup:
		Label = TEXT("Display");
		Help = TEXT("Display mode, resolution, render scale, anti-aliasing and DLSS, frame rate, VSync, the FPS counter, and brightness, contrast and gamma.");
		return true;
	case 0:
		Label = TEXT("Graphics");
		Help = TEXT("The graphics preset and the settings that change the picture or the frame rate most. The preset sets everything else; each effect is under Advanced graphics.");
		return true;
	case 1:
		Label = TEXT("Sound");
		Help = TEXT("Master volume and the volume of effects, music and speech.");
		return true;
	case ei::options::CameraGroup:
		Label = TEXT("Camera");
		Help = TEXT("Camera style and keys, the control view, following, seeing through obstacles, speed, field of view and the hero's light.");
		return true;
	case 2:
		Label = TEXT("Controls");
		Help = TEXT("Mouse sensitivity, inverted look, edge scrolling and every key.");
		return true;
	case ei::options::InterfaceGroup:
		Label = TEXT("Interface");
		Help = TEXT("Enemy health bars, damage numbers, effect icons, the cursor and hints.");
		return true;
	case ei::options::GameplayGroup:
		Label = TEXT("Gameplay");
		Help = TEXT("Difficulty, saving and the rules of a campaign.");
		return true;
	case ei::options::CoopGroup:
		Label = TEXT("Multiplayer");
		Help = TEXT("Co-op rules, what guests may do, and the router.");
		return true;
	case ei::options::RemakeGroup:
		Label = TEXT("System");
		Help = TEXT("The game files, the log for a bug report and Discord activity.");
		return true;
	case ei::options::AdvancedGroup:
		Label = TEXT("Advanced graphics");
		Help = TEXT("Every graphics effect by section. A graphics preset sets them all; a change here makes the preset Custom.");
		return true;
	case 3:
		Label = TEXT("Game speed and saving");
		Help = TEXT("Keys for game speed, pause, objectives, quick save and quick load.");
		return true;
	case 4:
		Label = TEXT("Selection");
		Help = TEXT("Keys for selecting heroes.");
		return true;
	case 5:
		Label = TEXT("Orders");
		Help = TEXT("Keys for orders and ways of moving.");
		return true;
	case 6:
		Label = TEXT("Camera keys");
		Help = TEXT("Keys for moving, turning and zooming the camera, and its saved views.");
		return true;
	case 7:
		Label = TEXT("Items");
		Help = TEXT("Keys for the weapons and items in the quick slots.");
		return true;
	case 8:
		Label = TEXT("Spells");
		Help = TEXT("Keys for the spells in the quick slots.");
		return true;
	case 9:
		Label = TEXT("Aimed strikes");
		Help = TEXT("Keys for aimed strikes at a part of the body.");
		return true;
	case 10:
		Label = TEXT("Windows");
		Help = TEXT("Keys for the windows, the minimap and the wiki.");
		return true;
	default:
		break;
	}
	switch (G)
	{
    case ei::options::TerrainGroup:
        Label=TEXT("Terrain and vegetation");Help=TEXT("Ground detail, wind, vegetation, snow and cliffs.");return true;
    case ei::options::WorldGroup:
        Label=TEXT("World and textures");Help=TEXT("Texture quality, sky, view distance and ambient life.");return true;
    case ei::options::WaterGroup:
        Label=TEXT("Water");Help=TEXT("Water surface, reflections, caustics, currents and waterfalls.");return true;
    case ei::options::LightingGroup:
        Label=TEXT("Lighting and shadows");Help=TEXT("Ambient occlusion, lights, fog, bloom, depth of field and shadow quality.");return true;
    case ei::options::EffectsGroup:
        Label=TEXT("Weather and effects");Help=TEXT("Sky clouds, weather on surfaces, particles and heat haze.");return true;
 case ei::options::PathGroup:
  Label=TEXT("Ray tracing / Path tracing");Help=TEXT("Ray-traced shadows, global illumination and responsive path-tracing presets.");return true;
	case ei::options::GamepadGroup:
  Label=TEXT("Gamepad");Help=TEXT("Controller input, pointer, buttons and feedback. Changes are kept with the check mark.");return true;
 case ei::options::PadButtonsGroup:
  Label=TEXT("Buttons…");Help=TEXT("Choose which controller button does what. The D-pad and the sticks keep their roles.");return true;
 case ei::options::DirectPadGroup:
  Label=TEXT("Controller aiming");Help=TEXT("Controller aiming settings. Hold Modifier + Pointer to switch perspective; Modifier + Quests toggles tactical view.");return true;
 case ei::options::DirectKeysGroup:
		Label = TEXT("Direct-control keys");
		Help = TEXT("These bindings apply to first and third person. Left click also attacks; the keys below can be changed independently of tactical controls.");
		return true;
 case ei::options::DirectGroup:
		Label = TEXT("First / third person");
		Help = TEXT("F6 cycles tactical, third-person and first-person views. WASD moves, Shift runs, the mouse looks, left click attacks, E interacts and Q opens quests. Tab releases the pointer for the interface.");
		return true;
	default:
		return false;
	}
}

// Display's merged rows (ei::options::merged): what this computer can run. The two upscalers exclude each other, so
// "can run" leaves that out: the row switches the other one off itself.
static bool DlssOffered()
{
	return !EIDlss::CommandLineOwnsSettings() && EIDlss::Supported();
}
static std::vector<int> FsrOffered()
{
	return EIDlss::CommandLineOwnsSettings() ? std::vector<int>{0} : ei::fsr::upscalingChoices(EIFsr::Facts());
}
static int32 MethodNow(const ei::options::Values& V)
{
	return ei::options::merged::method(V, DlssOffered(), FsrOffered());
}
static std::vector<int> MethodChoices()
{
	return ei::options::merged::methods(DlssOffered(), FsrOffered());
}
static std::vector<int> FramesChoices(const ei::options::Values& V)
{
	return ei::options::merged::framesOffered(EIDlssFG::SelectionBlock(ei::options::merged::value(V, "rtx_upscaling")) == nullptr || ei::options::merged::value(V, "rtx_frame_generation") > 0,
		ei::fsr::framesChoices(EIFsr::Facts()));
}
static int32 FramesNow(const ei::options::Values& V)
{
	return ei::options::merged::frames(V, ei::fsr::framesChoices(EIFsr::Facts()));
}

// Graphics' lighting ladder: the path-traced steps are offered where they can run.
static int32 LightingNow(const ei::options::Values& V)
{
	// The preset as the screen holds it while the player chooses: Open seeds it from EIPTPresets::DisplayValue, so a
	// value below zero is a renderer in a path-traced mode no preset chose.
	return ei::options::merged::lighting(ei::options::merged::value(V, "pt_mode"), ei::options::merged::value(V, "rt_gi"));
}
static std::vector<int> LightingChoices(UWorld* World)
{
	return ei::options::merged::lightingChoices(EIPTPresets::CapabilityBlock(World) == nullptr);
}

// One row for what several keys did (ei::options::followers): it is named for all it sets.
bool MergedTexts(const FString& Name, const TCHAR*& Label, const TCHAR*& Help)
{
	if (Name == TEXT("power_mouse"))
	{
		Label = TEXT("Mouse sensitivity");
		Help = TEXT("How fast the mouse turns and tilts the camera, in every view. Also the mouse wheel's zoom with the original camera.");
		return true;
	}
	if (Name == TEXT("camera_reverse_x"))
	{
		Label = TEXT("Invert horizontal look");
		Help = TEXT("Turns the camera the other way, for the mouse and the controller, in every view.");
		return true;
	}
	if (Name == TEXT("camera_reverse_y"))
	{
		Label = TEXT("Invert vertical look");
		Help = TEXT("Tilts the camera the other way, for the mouse and the controller, in every view.");
		return true;
	}
	if (Name == TEXT("cam_pan_speed"))
	{
		Label = TEXT("Camera speed");
		Help = TEXT("How fast either camera moves and turns, and how fast the modern camera zooms. The midpoint is the original speed.");
		return true;
	}
	if (Name == TEXT("direct_pad_x"))
	{
		Label = TEXT("Aim sensitivity");
		Help = TEXT("First and third person: how fast the right stick turns and tilts the view.");
		return true;
	}
	return false;
}

FString RemakeTip(const FString& Label, const FString& Help)
{
	// "%s\n%s\n(Remake option.)"
	return EIText::T(TEXT("%s\n%s\n(Remake option.)")).Replace(TEXT("%s"), *Label, ESearchCase::CaseSensitive).Replace(*Label, *Label);
}

FString Format2(const FString& Pattern, const FString& A, const FString& B)
{
	FString Out = Pattern;
	int32 I = Out.Find(TEXT("%s"));
	if (I != INDEX_NONE)
	{
		Out = Out.Left(I) + A + Out.Mid(I + 2);
		I = Out.Find(TEXT("%s"), ESearchCase::CaseSensitive, ESearchDir::FromStart, I + A.Len());
		if (I != INDEX_NONE)
		{
			Out = Out.Left(I) + B + Out.Mid(I + 2);
		}
	}
	return Out;
}
}  // namespace

void SEIOptions::Construct(const FArguments&)
{
	SetVisibility(EVisibility::Collapsed);
}

void SEIOptions::Setup(UWorld* InWorld, UTexture2D* Saveload, UTexture2D* Scrollbar, TSharedPtr<SEIMessageBox> InBox)
{
	World = InWorld;
	Box = InBox;
	SaveloadBrush.SetResourceObject(Saveload);
	ScrollBrush.SetResourceObject(Scrollbar);
}

void SEIOptions::Sound(const TCHAR* Path) const
{
	if (UWorld* W = World.Get())
	{
		UEIAudioSubsystem::Ui(W, FString(TEXT("buttons\\")) + Path + TEXT(".wav"));
	}
}

FString SEIOptions::Text(const FString& Key, const FString& Fallback) const
{
	// OptionsPanel._t: missing from texts.res, the id itself.
	UEIGameDataSubsystem* Data = World.IsValid() ? UEIGameDataSubsystem::Get(World.Get()) : nullptr;
	const FString T = Data && Data->IsOpen() ? Data->TextLine(Key) : FString();
	return T.IsEmpty() ? (Data && Data->IsOpen() ? Key.Replace(TEXT("string "), TEXT("")) : Fallback) : T;
}

FString SEIOptions::ActionLabel(const FString& Name) const
{
	FString PortLabel, PortTip;
	if (EIPortOptions::Texts(Name, PortLabel, PortTip)) return PortLabel;
	return Name == TEXT("wiki_context") ? EIWikiBrowseText::T(TEXT("Wiki under pointer")) : Text(TEXT("string action_") + Name, Name);
}

FString SEIOptions::TipText(const FString& Key) const
{
	UEIGameDataSubsystem* Data = World.IsValid() ? UEIGameDataSubsystem::Get(World.Get()) : nullptr;
	return Data && Data->IsOpen() ? FString(Utf(Data->Game().text(TCHAR_TO_UTF8(*Key)))).TrimStartAndEnd() : FString();
}

void SEIOptions::Open(TSharedPtr<FEIFrozenFrame> InFrame, bool bSlide)
{
	// The values as they are: the file's, the window's mode, the gameplay rows' in force.
	Snapshot = EIOptions::Values();
	LookFrom = -2;
 EIRulesProfiles::Overlay(Snapshot);
	Snapshot["display_mode"] = EIOptions::CurrentDisplayMode();
	Snapshot["armor_formula"] = UEIGameplaySettings::ArmorFormulaNow();
	Snapshot["sp_full_xp"] = UEIGameplaySettings::SpFullXpNow();
	Snapshot["revive"] = UEIGameplaySettings::ReviveNow();
	Snapshot["sp_death_notice"] = UEIGameplaySettings::DeathNoticeNow();
	Snapshot["merc_travel"] = UEIGameplaySettings::MercTravelNow();
	Snapshot["mechanism_motion"] = UEIGameplaySettings::MechanismMotionNow();
	Snapshot["character_buff_icons"] = UEIGameplaySettings::BuffIconsNow();
	bCampaign = World.IsValid() && Cast<AEIPlayGameMode>(World->GetAuthGameMode()) != nullptr;
	if (bCampaign)
	{
		Snapshot["difficulty"] = EICampaignDifficultyLevel();
	}
	Snapshot["pt_mode"]=EIPTPresets::DisplayValue();
 if(EIPTPresets::SavedOff()) Snapshot["lighting_mode"]=EIRenderLighting::EffectiveMode();
 bGameSetupUp = false;
 bPathPresetTouched=false;
	Values = Snapshot;
	// _load_keys: the port's own key actions, their keys now and by default.
	Keys.clear();
	KeyDefaults.clear();
	for (const ei::options::Action& A : ei::options::actions())
	{
		const FString Name = UTF8_TO_TCHAR(A.name);
		// A port action: compiled keys (an installation may leave it unbound).
		if (AEIPlayerController::CompiledOptionKeysIn(Name, AEIPlayerController::ClassicKeyLayout()).IsEmpty())
		{
			continue;
		}
		// Both layouts: Camera > style and WASD choose which one the pages show.
		for (const bool bClassic : {false, true})
		{
			const std::string Layout = ei::options::layoutAction(A.name, bClassic);
			KeyDefaults[Layout].clear();
			for (const FKey& K : AEIPlayerController::DefaultOptionKeysIn(Name, bClassic))
			{
				KeyDefaults[Layout].push_back(TCHAR_TO_UTF8(*K.GetFName().ToString()));
			}
			std::vector<std::string>& Now = Keys[Layout];
			Now.clear();
			for (const FKey& K : AEIPlayerController::OptionKeysIn(Name, bClassic))
			{
				Now.push_back(TCHAR_TO_UTF8(*K.GetFName().ToString()));
			}
		}
	}
	KeysSnapshot = Keys;
 PadKeys=PadKeysSnapshot=UEIGamepadSubsystem::LoadBindings();
 if(auto* Pad=UEIGamepadSubsystem::Get(World.Get()))Pad->SetOptions(StaticCastSharedRef<SEIOptions>(AsShared()));
	bWaiting = false;
	Frame = InFrame;
	GreyBrush.SetResourceObject(nullptr);
	Slide = bSlide ? 0.0f : 1.0f;
	bHideText = bSlide;
	Drag = Hold = -1;
	bUp = true;
	++Opens;
	ShowGroup(0);
	SetVisibility(EVisibility::Visible);
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
	}
}

void SEIOptions::Close(bool bDiscarded)
{
	DropRow = -1;
	if (!bUp)
	{
		return;
	}
	bUp = false;
 if(auto* Pad=UEIGamepadSubsystem::Get(World.Get()))Pad->SetOptions(nullptr);
	Drag = Hold = -1;
	SetVisibility(EVisibility::Collapsed);
	if (UWorld* W = World.Get())
	{
		if (AEIPortraits* P = AEIPortraits::Find(W))
		{
			P->ReleaseBoard(TEXT("options"));
		}
	}
	BoardMaterial.Reset();
	if (OnClosed)
	{
		OnClosed(bDiscarded);
	}
}

FString SEIOptions::Title(int32 G) const
{
	const TCHAR* Label = nullptr;
	const TCHAR* Help = nullptr;
	FString Own;
	if (RemakeGroupTexts(G, Label, Help))
	{
		// A link's dots ("Buttons…") are the link's, not the page's name.
		Own = EIText::T(Label).TrimChar(TEXT('…'));
	}
	else
	{
		const FString Key = Utf(ei::options::groups()[size_t(FMath::Clamp(G, 0, int32(ei::options::groups().size()) - 1))]);
		Own = Text(TEXT("string option_group_") + Key, Key);
	}
	// "Graphics › Water": the tab the page hangs under, then the page. The pages between are not named.
	int32 Tab = G;
	while (ParentOf(Tab) >= 0)
	{
		Tab = ParentOf(Tab);
	}
	return Tab == G ? Own : Title(Tab) + TEXT(" › ") + Own;
}

// _parent: a graphics section opened from Graphics goes back there.
int32 SEIOptions::ParentOf(int32 G) const
{
	return ei::options::parent(G);
}

void SEIOptions::ShowGroup(int32 G)
{
	DropRow = -1;
	Group = G;
	for (const int32 Tab : ei::options::TabOrder)
	{
		CameFrom = Tab == G ? G : CameFrom;
	}
	Rows.Reset();
	// Display's quality row is the chosen method's own key: the render scale, DLSS's modes or FSR's.
	const std::string QualityKey = ei::options::merged::qualityKey(MethodNow(Values));
	for (const ei::options::Option& O : ei::options::table())
	{
		const bool bQualityRow = G == ei::options::ScreenGroup && QualityKey == O.name;
		// HiddenGroup: keys without a row.
		if (!bQualityRow && (O.group != G || G == ei::options::HiddenGroup))
		{
			continue;
		}
		// PathTraceSettings.HIDDEN: the tuning rows show only under -EIPtTuning (options_panel.gd).
		if (ei::path_presets::tuningRow(O.name) && !EIPTPresets::Tuning()) continue;
		FRow R;
		R.Name = Utf(O.name);
#if !PLATFORM_WINDOWS
		if (R.Name == TEXT("auto_vram")) continue; // Only the DXGI budget is monitored.
#endif
		if (R.Name == TEXT("portable_saves") && !EIPortable::Supported) continue;
		R.Kind = O.kind == 0 ? ei::options::RowKind::Slider : ei::options::RowKind::Switch;
		R.Max = O.max;
		R.bApplied = ei::options::applied(O.name);
		const TCHAR* Label = nullptr;
		const TCHAR* Help = nullptr;
		FString L, H;
		if (R.Name == TEXT("difficulty"))
		{
			// CL-934: German texts.res omits this row. Keep each label or tip
			// supplied by the edition or a mod, filling gaps from the setup screen.
			EIOptionsRuleTexts(R.Name, R.Label, H, R.Choices);
			UEIGameDataSubsystem* Data = World.IsValid() ? UEIGameDataSubsystem::Get(World.Get()) : nullptr;
			if (Data && Data->IsOpen())
			{
				auto Original = [Data](const TCHAR* Key, FString& Value)
				{
					const FString Line = Data->TextLine(Key);
					if (!Line.IsEmpty()) Value = Line;
				};
				Original(TEXT("string option_difficulty"), R.Label);
				Original(TEXT("string difficulty_hard"), R.Choices[0]);
				Original(TEXT("string difficulty_easy"), R.Choices[1]);
				R.Label.TrimEndInline();
				R.Label.RemoveFromEnd(TEXT(":"));
				R.Label.TrimStartAndEndInline();
			}
			R.Tip = TipText(TEXT("tip option_difficulty"));
			if (R.Tip.IsEmpty())
			{
				R.Tip = R.Label + TEXT("\n") + R.Choices[0] + TEXT(" — ") + H + TEXT("\n") +
					R.Choices[1] + TEXT(" — ") + EIText::T(TEXT("A gentler challenge for exploring the story."));
			}
		}
		else if (GameplayTexts(R.Name, L, H, R.Choices))
		{
			R.Label = L;
			R.Tip = RemakeTip(L, H);
			R.Tip = Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")), L, H);
		}
        else if(R.Name==TEXT("pt_mode")){
            R.Label=EIText::T(TEXT("Path tracing"));R.Tip=Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")),R.Label,EIText::T(EIPTPresets::Help()));
            const TCHAR* Capability=EIPTPresets::CapabilityBlock(World.Get());
            const auto Labels=ei::options::choices("pt_mode");
            for(int32 Id:ei::path_presets::Order)if(!Capability || Id==0)R.Choices.Add(EIText::T(UTF8_TO_TCHAR(Labels[size_t(Id)].c_str())));
            if(Capability)R.Tip+=TEXT("\n")+EIText::T(Capability);
            if(const TCHAR* Reason=EIPTPresets::SelectionBlock(World.Get())){R.bApplied=false;R.Tip+=TEXT("\n")+EIText::T(Reason);}
            if(Values.at("pt_mode")<0)R.Tip+=TEXT("\n")+EIText::T(TEXT("Current renderer settings are preserved until you choose a preset."));
        }
        else if(ei::path_presets::tuningRow(O.name)){
            const bool bAccumulation=R.Name==TEXT("pt_accumulation"),bTarget=R.Name==TEXT("pt_target_fps");
            const bool bSharc=R.Name==TEXT("pt_sharc"),bRefraction=R.Name==TEXT("pt_refraction");
            R.Label=EIText::T(bAccumulation?TEXT("Path accumulation"):bTarget?TEXT("PT rendered frame target"):bSharc?TEXT("SHaRC indirect lighting"):bRefraction?TEXT("PT refraction"):TEXT("ReSTIR direct lighting"));
            R.Tip=Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")),R.Label,EIText::T(bAccumulation
             ?TEXT("Tuning: Responsive keeps a short filtered history during play. Still scene keeps averaging frames while the camera stands still; any camera movement restarts it. Replaces the preset's choice while path tracing is on.")
             :bSharc?TEXT("Tuning: reuses cached indirect lighting for the last light bounce to reduce noise and extend light bounces. Uses the renderer's surface cache instead of Godot's SHaRC grid. Only with Responsive path accumulation. Performance depends on the scene.")
             :bRefraction?TEXT("Tuning: traces bent rays through water and glass with ray-traced translucency. Uses extra GPU time and memory. Moving views can be noisy. Replaces the preset's choice while path tracing is on.")
             :bTarget?TEXT("Tuning: gradually adjusts the rendering resolution between 65 % and 100 % to approach this frame rate while path tracing. Counts rendered frames before frame generation. Only with Responsive accumulation, without Ray Reconstruction and without DLSS or FSR upscaling; cannot guarantee the target.")
             :TEXT("Tuning: uses NVIDIA RTXDI to reuse useful light samples across nearby pixels for local lights and glowing surfaces. Uses extra video memory and may show noise around changing lights. Replaces the preset's choice while path tracing is on.")));
            for(const auto& Choice:ei::options::choices(O.name))R.Choices.Add(EIText::T(UTF8_TO_TCHAR(Choice.c_str())));
            if(const TCHAR* Reason=EIPTPresets::CapabilityBlock(World.Get())){R.bApplied=false;R.Tip+=TEXT("\n")+EIText::T(Reason);}
        }
        else if(EIGraphicsSettings::Texts(R.Name,L,H)){
            R.Label=L;R.Tip=Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")),L,H);
            for(const auto& Choice:ei::options::choices(O.name))R.Choices.Add(EIText::T(UTF8_TO_TCHAR(Choice.c_str())));
            if(EIGraphicsSettings::AppliesNextZone(R.Name))R.Tip+=TEXT("\n")+EIText::T(TEXT("Applies from the next zone load."));
            if(const TCHAR* Reason=EIGraphicsSettings::SelectionBlock(R.Name,World.Get())){R.bApplied=false;R.Tip+=TEXT("\n")+EIText::T(Reason);}
        }
		else if (EIGamepadSettings::Texts(R.Name,L,H))
  {
   R.Label=L;R.Tip=Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")),L,H);
   for(const auto& C:ei::options::choices(O.name))R.Choices.Add(EIText::T(UTF8_TO_TCHAR(C.c_str())));
  }
  else if (EIPortOptions::Texts(R.Name,L,H))
  {
   R.Label=L;R.Tip=Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")),L,H);
   for(const auto& C:ei::options::choices(O.name))R.Choices.Add(EIText::T(UTF8_TO_TCHAR(C.c_str())));
  }
  else if (ScreenTexts(R.Name, Label, Help))
		{
			R.Label = EIText::T(Label);
			R.Tip = Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")), R.Label, EIText::T(Help));
			for (const std::string& C : ei::options::choices(O.name))
			{
				R.Choices.Add(EIText::T(*Utf(C)));
			}
			if (R.Name == TEXT("resolution"))
			{
				// GameData.option_choices: "Native (w × h)" first, then the sizes.
				ResList.clear();
				for (const FIntPoint& P : EIOptions::Resolutions())
				{
					ResList.push_back({P.X, P.Y});
					const FString Size = FString::Printf(TEXT("%d × %d"), P.X, P.Y);
					R.Choices.Add(ResList.size() == 1 ? EIText::T(TEXT("Native (%d × %d)")).Replace(TEXT("%d × %d"), *Size) : Size);
				}
			}
			else if (R.Name == TEXT("portable_saves"))
			{
				R.bApplied = EIPortable::Offered();
				if (!R.bApplied) R.Tip += TEXT("\n") + EIText::T(TEXT("The way this copy was started or installed already decides where its files are."));
				else if (EIPortable::StartFailed()) R.Tip += TEXT("\n") + EIText::T(TEXT("The files could not be copied at the last start, so they stayed where they were. Check the free space and try again."));
				else if (EIPortable::RestartNeeded()) R.Tip += TEXT("\n") + EIText::T(TEXT("Restart the game to move your saves and settings."));
			}
			else if (R.Name == TEXT("rtx_frame_generation"))
			{
				// RtxGraphics.reason(FRAME_GENERATION): the row greys with its reason; Off stays choosable.
				if (const TCHAR* Reason = EIDlssFG::SelectionBlock(Values.at("rtx_upscaling")))
				{
					R.bApplied = false;
					R.Tip += TEXT("\n") + EIText::T(Reason);
				}
			}
			else if (R.Name == TEXT("rtx_upscaling") || R.Name == TEXT("pt_ray_reconstruction"))
			{
				if (const TCHAR* Reason = EIDlss::SelectionBlock(R.Name == TEXT("pt_ray_reconstruction"), Values.at("fsr_upscaling"), Values.at("rtx_upscaling")))
				{
					R.bApplied = false;
					R.Tip = R.Label + TEXT("\n") + EIText::T(Reason);
					const int32 Saved = Values.at(O.name);
					if (R.Name == TEXT("pt_ray_reconstruction") && Saved > 0 && R.Choices.IsValidIndex(Saved) && !EIDlss::CommandLineOwnsSettings())
					{
						R.bApplied = true;
						R.ClearOnlyValue = Saved;
						const FString Previous = R.Choices[Saved];
						R.Choices.SetNum(1);
						R.Choices.Add(Previous);
					}
					else if (R.Choices.IsValidIndex(Saved) && Saved != 0) R.Tip += TEXT("\n") + EIText::T(TEXT("Saved choice: %s")).Replace(TEXT("%s"), *R.Choices[Saved]);
				}
			}
			else if (R.Name.StartsWith(TEXT("fsr_")))
			{
				// FsrGraphics: unavailable versions are not offered.
				const ei::fsr::Facts Fsr = EIFsr::Facts();
				if (R.Name != TEXT("fsr_quality"))
				{
					const std::vector<std::string> Versions = ei::options::choices(O.name);
					R.Choices.Reset();
					for (const int Id : R.Name == TEXT("fsr_upscaling") ? ei::fsr::upscalingChoices(Fsr) : ei::fsr::framesChoices(Fsr)) R.Choices.Add(EIText::T(*Utf(Versions[size_t(Id)])));
				}
				if (const TCHAR* Reason = EIFsr::SelectionBlock(O.name, Values.at("rtx_upscaling"), Values.at("fsr_upscaling")))
				{
					R.bApplied = false;
					R.Tip += TEXT("\n") + EIText::T(Reason);
				}
				if (R.Name == TEXT("fsr_frame_generation") && EIFsr::RestartNeeded(Values.at("fsr_frame_generation"))) R.Tip += TEXT("\n") + EIText::T(TEXT("Restart the game to start frame generation."));
			}
			else if (R.Name == TEXT("lighting_mode"))
			{
				if (EIPTPresets::SavedOff())
					Help = TEXT("Choose Lumen, ReSTIR global illumination, ReSTIR path tracing or real-time path tracing. Changes apply with the check mark.");
				R.Tip = R.Label + TEXT("\n") + EIText::T(Help);
				if (const TCHAR* Reason = EIRenderLighting::SelectionBlock())
				{
					R.bApplied = false;
					const int32 Saved = EIOptions::Get("lighting_mode");
					R.Tip = R.Label + TEXT("\n") + EIText::T(Reason);
					if (R.Choices.IsValidIndex(Saved) && Saved != 0)
					{
						R.Tip += TEXT("\n") + EIText::T(TEXT("Saved choice: %s")).Replace(TEXT("%s"), *R.Choices[Saved]);
					}
				}
			}
		}
		else
		{
			FString T = Text(TEXT("string option_") + R.Name, R.Name);
			T.TrimEndInline();
			T.RemoveFromEnd(TEXT(":"));
			R.Label = T.TrimStartAndEnd();
			R.Tip = TipText(TEXT("tip option_") + R.Name);
			// REMAKE_OPTIONS: the two mouse rows name their axis.
			if (R.Name == TEXT("power_mouse") || R.Name == TEXT("power_mouse_y"))
			{
				const bool bY = R.Name == TEXT("power_mouse_y");
				R.Label = EIText::T(bY ? TEXT("Vertical mouse sensitivity") : TEXT("Horizontal mouse sensitivity"));
				R.Tip = Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")), R.Label, EIText::T(bY
					? TEXT("Classic camera: vertical tilt and vertical dragging. Independent of horizontal sensitivity; lower this if vertical movement feels too fast.")
					: TEXT("Classic camera: horizontal rotation and horizontal dragging. Also controls mouse-wheel zoom. Vertical movement has its own sensitivity.")));
			}
		}
        if(R.Name==TEXT("lighting_mode"))if(const TCHAR* Reason=EIPTPresets::LegacyBlock(bPathPresetTouched)){R.bApplied=false;R.Tip+=TEXT("\n")+EIText::T(Reason);}
		if (const TCHAR* MergedLabel = nullptr, *MergedHelp = nullptr; MergedTexts(R.Name, MergedLabel, MergedHelp))
		{
			R.Label = EIText::T(MergedLabel);
			R.Tip = R.Label + TEXT("\n") + EIText::T(MergedHelp);
		}
		if (!R.Choices.IsEmpty())
		{
			R.Max = R.Choices.Num();
		}
		if (bQualityRow && O.group != G)
		{
			// The upscaler's own name is the row above's: this one says what it sets. DLSS's Off is that row's too.
			const FString Named = R.Label;
			R.Label = EIText::T(R.Name == TEXT("rtx_upscaling") ? TEXT("DLSS quality") : R.Name == TEXT("fsr_quality") ? TEXT("FSR quality") : TEXT("Render scale"));
			if (R.Tip.StartsWith(Named)) R.Tip = R.Label + R.Tip.Mid(Named.Len());
			if (R.Name == TEXT("rtx_upscaling") && R.Choices.Num() > 1)
			{
				R.Choices.RemoveAt(0);
				R.Max = R.Choices.Num();
			}
		}
		Rows.Add(bQualityRow ? ei::options::QualityRow : O.row, R);
	}
	for (const ei::options::Action& A : ei::options::actions())
	{
		if (A.group != G)
		{
			continue;
		}
		FRow R;
		R.Kind = ei::options::RowKind::Keys;
		R.Name = Utf(A.name);
		FString PortLabel, PortTip;
		const bool bPortAction = EIPortOptions::Texts(R.Name, PortLabel, PortTip);
		R.Label = ActionLabel(R.Name);
		R.Tip = R.Name == TEXT("wiki_context") ? EIWikiBrowseText::T(TEXT("Open the wiki for the item, spell, creature or quest under the pointer. With no subject under the pointer, open the wiki home page.")) : TipText(TEXT("tip action_") + R.Name);
		if (bPortAction) R.Tip = R.Label + TEXT("\n") + PortTip;
		R.Keys = KeysText(R.Name);
		R.bApplied = KeyDefaults.count(ei::options::layoutAction(A.name, ClassicLayout())) > 0;
		Rows.Add(A.row, R);
	}
	// LOOK_PAGES: the Original look toggle on the graphics sections.
	if (ei::options::isGraphicsLink(G))
	{
		FRow R;
		R.Kind = ei::options::RowKind::Link;
		R.To = G;
		R.bApplied = true;
		R.Name = TEXT("original_look");
		R.Label = EIText::T(TEXT("Original look"));
		// The catalog holds the complete "%s\n%s\n(Remake option.)", not the suffix alone: RU and DE fell back to the
		// English suffix (AUD-81d4ded).
		R.Tip = Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")), R.Label, EIText::T(TEXT("On: every remake graphics effect is off, leaving the original 2000 look. Off again: the effects come back as a new installation has them on this device, or as the graphics test chose them if its settings were in force before (confirm with ✓).")));
		R.Keys = EIText::T(OriginalLookOn() ? TEXT("On") : TEXT("Off"));
		Rows.Add(12, R);
	}
	// Links: the pages a page opens. The Gamepad page's buttons are built below.
	for (const ei::options::PageLink& Lk : ei::options::Links)
	{
		if (Lk.page != G || Lk.to == ei::options::PadButtonsGroup)
		{
			continue;
		}
		FRow R;
		R.Kind = ei::options::RowKind::Link;
		R.To = Lk.to;
		if (Lk.to == ei::options::DirectKeysGroup)
		{
			FString L, H;
			EIPortOptions::Texts(TEXT("direct_keys"), L, H);
			R.Label = L + TEXT("…");
			R.Tip = R.Label + TEXT("\n") + H;
		}
		else
		{
			const TCHAR* Label = nullptr;
			const TCHAR* Help = nullptr;
			RemakeGroupTexts(Lk.to, Label, Help);
			R.Label = EIText::T(Label) + TEXT("…");
			R.Tip = R.Label + TEXT("\n") + EIText::T(Help);
		}
		// The lighting the page details stands on the row above it, so the link carries no value of its own.
		Rows.Add(Lk.row, R);
	}
	// The co-op section's Player name dialog.
	if (G == ei::options::CoopGroup)
	{
		FRow R;
		R.Kind = ei::options::RowKind::Link;
		R.To = G;
		R.Name = TEXT("player_name");
		R.Label = EIText::T(TEXT("Player name…"));
		R.Tip = EIText::T(TEXT("Saved on this device and used automatically for multiplayer and autochess."));
		Rows.Add(7, R);
	}
	if (G == ei::options::GameplayGroup)
	{
		{
			FRow Setup;
			Setup.Kind = ei::options::RowKind::Link;
			Setup.To = G;
			Setup.Name = TEXT("game_setup");
			Setup.Label = EIText::T(TEXT("Game setup…"));
			Setup.Tip = EIText::T(TEXT("Difficulty, gameplay rules and optional mods."));
			Rows.Add(12, Setup);
		}
	}
	if (G == ei::options::RemakeGroup)
	{
		{
			FRow Files;Files.Kind=ei::options::RowKind::Link;Files.To=G;Files.Name=TEXT("game_files");Files.Label=EIText::T(TEXT("Game files…"));
			Files.bApplied=World.IsValid()&&World->GetAuthGameMode<AEIMenuGameMode>()!=nullptr;
			Files.Tip=Files.Label+TEXT("\n")+EIText::T(TEXT("Choose another Evil Islands folder or installer, or import the game data again. Saves and settings are kept."))+(Files.bApplied?FString():TEXT("\n")+EIText::T(TEXT("Available from the main menu.")));
			Rows.Add(0,Files);
			FRow Log;Log.Kind=ei::options::RowKind::Link;Log.To=G;Log.Name=TEXT("export_log");Log.Label=EIText::T(TEXT("Export log…"));
			Log.Tip=Log.Label+TEXT("\n")+EIText::T(TEXT("Saves the game's log with the system information to a folder you can open, or copies it, to send it with a bug report."));
			Rows.Add(1,Log);
		}
	}
 if(G==ei::options::PathGroup){
  FRow ScreenLink;ScreenLink.Name=TEXT("pt_screen");ScreenLink.Kind=ei::options::RowKind::Link;ScreenLink.To=ei::options::ScreenGroup;
  ScreenLink.Label=EIText::T(TEXT("Upscaling and frame generation…"));ScreenLink.Tip=EIText::T(TEXT("Open Display settings to choose anti-aliasing, upscaling and frame generation."));Rows.Add(ei::options::PathLinkRow,ScreenLink);
 }
	if (G == 0)
	{
		// One ladder for the lighting (ei::options::merged): the original's flat light, Lumen, or a path-tracing
		// preset where this build and GPU can run one. It writes pt_mode and rt_gi, which have no rows of their own.
		{
		FRow R;
		R.Name = TEXT("lighting");
		R.Label = EIText::T(TEXT("Lighting"));
		R.Tip = Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")), R.Label, EIText::T(TEXT("What lights the world. Original is the flat ambient light of 2000, with no ray tracing at all. Lumen traces bounced light and reflections. The path-tracing (PT) presets trace the light itself: Performance PT one indirect bounce at quarter resolution, Balanced PT two, Quality PT four with sampled direct light. The quality row below sets Lumen's detail; the ray tracing page holds the rest.")));
		for (const int Id : LightingChoices(World.Get()))
		{
			R.Choices.Add(EIText::T(*Utf(ei::options::merged::LightingNames[Id])));
		}
		if (const TCHAR* Reason = EIPTPresets::CapabilityBlock(World.Get()))
		{
			R.Tip += TEXT("\n") + EIText::T(Reason);
		}
		if (const TCHAR* Reason = EIPTPresets::SelectionBlock(World.Get()))
		{
			R.bApplied = false;
			R.Tip += TEXT("\n") + EIText::T(Reason);
		}
		else if (EIGraphicsSettings::LaunchOwns(TEXT("rt_gi")))
		{
			R.bApplied = false;
			R.Tip += TEXT("\n") + EIText::T(TEXT("A launch option controls the lighting for this session."));
		}
		R.Max = R.Choices.Num();
		Rows.Add(ei::options::LightingRow, R);
		}
		// DETECT_ROW: "Detect best settings" between the two graphics choices.
		FRow R;
		R.Kind = ei::options::RowKind::Link;
		R.Name = TEXT("gfx_detect");
		R.bApplied = !GUsingNullRHI;
		R.To = 0;
		R.Label = EIText::T(TEXT("Detect best settings"));
		R.Tip = R.Label + TEXT("\n") + EIText::T(TEXT("Runs a short graphics test (a few seconds) and picks the settings this device runs smoothly. Replaces the current graphics settings."));
		Rows.Add(1, R);
	}
 if(G==ei::options::DirectKeysGroup){
  FRow R;R.Kind=ei::options::RowKind::Link;R.To=G;R.Name=TEXT("direct_defaults");R.Label=EIText::T(TEXT("Default keys"));Rows.Add(12,R);
 }
 if(G==ei::options::GamepadGroup){
  // The remake's rows 10 and 11 (gyro sensitivity, "Calibrate gyro") stay. The port's controller status line stood on
  // row 10 and replaced the slider; the page has no row left for it (13 is its « row), so it is said beside "Buttons…".
  // options_panel.gd PAD_GYRO_CALIBRATE on row 11.
  FRow Calibrate;Calibrate.Kind=ei::options::RowKind::Link;Calibrate.To=G;Calibrate.Name=TEXT("pad_gyro_calibrate");Calibrate.Label=EIText::T(TEXT("Calibrate gyro"));Calibrate.Tip=Calibrate.Label+TEXT("\n")+EIText::T(TEXT("Keep the controller or handheld still for two seconds. Use this if the pointer drifts."));Rows.Add(11,Calibrate);
 }
 if(G==ei::options::GamepadGroup || G==ei::options::DirectGroup){
  FRow R;R.Kind=ei::options::RowKind::Link;R.To=G==ei::options::GamepadGroup?ei::options::PadButtonsGroup:ei::options::DirectPadGroup;
  R.Label=G==ei::options::GamepadGroup?EIText::T(TEXT("Buttons…")):EIText::T(TEXT("Controller aiming"))+TEXT("…");
  R.Tip=EIText::T(G==ei::options::GamepadGroup?TEXT("Choose which controller button does what. The D-pad and the sticks keep their roles."):TEXT("Controller aiming settings. Hold Modifier + Pointer to switch perspective; Modifier + Quests toggles tactical view."));
  if(G==ei::options::GamepadGroup){
   const auto* Pad=UEIGamepadSubsystem::Get(World.Get());
   R.Name=TEXT("pad_buttons");
   R.Keys=EIText::T(Pad && Pad->Simulated()?TEXT("Simulated controller input"):Pad && Pad->HardwareAttached()?TEXT("Controller connected"):TEXT("No controller detected"));
   R.Tip+=TEXT("\n")+R.Keys+TEXT("\n")+EIText::T(TEXT("Vibration needs a connected controller with supported motors. The gyro pointer and the light bar need a controller that has them."));
  }
  Rows.Add(G==ei::options::GamepadGroup?12:11,R);
 }
 if(G==ei::options::PadButtonsGroup){
  int32 I=0;for(const char* Action:ei::pad::actions()){
   FRow R;R.Kind=ei::options::RowKind::Keys;R.Name=UTF8_TO_TCHAR(Action);EIGamepadSettings::Texts(TEXT("action_")+R.Name,R.Label,R.Tip);R.Keys=KeysText(R.Name);R.Tip+=TEXT("\n")+PadBindingsHelp(R.Name);Rows.Add(I++,R);
  }
  FRow R;R.Kind=ei::options::RowKind::Link;R.Name=TEXT("pad_defaults");R.Label=EIText::T(TEXT("Default buttons"));R.Tip=EIText::T(TEXT("Restores the default button layout (confirm with ✓)."));Rows.Add(12,R);
 }
	if (G == ei::options::ScreenGroup)
	{
		// One row for the anti-aliasing filters and both vendors' upscalers: it writes q_aa, rtx_upscaling and
		// fsr_upscaling (ei::options::merged). An upscaler this computer cannot run is not offered; why, in the help.
		const int32 Method = MethodNow(Values);
		FRow R;
		R.Name = TEXT("aa_upscaling");
		R.Label = EIText::T(TEXT("Anti-aliasing and upscaling"));
		R.Tip = Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")), R.Label, EIText::T(TEXT("Smooths edges, or renders fewer pixels and rebuilds the picture. FXAA, TAA and TSR work everywhere; NVIDIA DLSS and AMD FSR are listed where this computer can run them. The row below sets the chosen method's quality.")));
		R.Tip += TEXT("\n") + EIText::T(TEXT("When neither DLSS nor FSR has been chosen, the game uses DLSS on a supported NVIDIA GPU, otherwise FSR 4 where it is supported, otherwise TSR, at a quality that suits the window height. A choice made here is kept."));
		const std::vector<int> Offered = MethodChoices();
		for (const int Id : Offered)
		{
			R.Choices.Add(EIText::T(*Utf(ei::options::merged::MethodNames[Id])));
		}
		if (!ei::options::merged::has(Offered, ei::options::merged::Dlss))
		{
			if (const TCHAR* Reason = EIDlss::SelectionBlock(false)) R.Tip += TEXT("\n") + EIText::T(Reason);
		}
		if (Method != ei::options::merged::Dlss && !ei::options::merged::has(Offered, ei::options::merged::Fsr31) && !ei::options::merged::has(Offered, ei::options::merged::Fsr4))
		{
			if (const TCHAR* Reason = EIFsr::SelectionBlock("fsr_upscaling")) R.Tip += TEXT("\n") + EIText::T(Reason);
		}
		// A launch option or the renderer holds the anti-aliasing: the row is grey with the reason.
		if (Method < ei::options::merged::Dlss)
		{
			if (const TCHAR* Reason = EIGraphicsSettings::SelectionBlock(TEXT("q_aa"), World.Get(), true))
			{
				R.bApplied = false;
				R.Tip += TEXT("\n") + EIText::T(Reason);
			}
		}
		R.Max = R.Choices.Num();
		Rows.Add(ei::options::MethodRow, R);
		// One row for both vendors' frame generation. A build with neither has no such row.
		if (EIDlssFG::Facts().engine || EIFsr::Facts().engine)
		{
			FRow F;
			F.Name = TEXT("frame_generation");
			F.Label = EIText::T(TEXT("Frame generation"));
			F.Tip = Format2(EIText::T(TEXT("%s\n%s\n(Remake option.)")), F.Label, EIText::T(TEXT("Shows extra frames between the rendered ones during campaign gameplay. NVIDIA DLSS needs DLSS or DLAA selected above; AMD FSR works with any method. Stays on in campaign menus. Pauses during loading, movies, dialogue and focus loss. The FPS counter shows rendered frames.")));
			const std::vector<int> Frames = FramesChoices(Values);
			for (const int Id : Frames)
			{
				F.Choices.Add(EIText::T(*Utf(ei::options::merged::FramesNames[Id])));
			}
			if (!ei::options::merged::has(Frames, ei::options::merged::DlssFrames))
			{
				if (const TCHAR* Reason = EIDlssFG::SelectionBlock(Values.at("rtx_upscaling"))) F.Tip += TEXT("\n") + EIText::T(Reason);
			}
			if (Frames.size() < 2 || (!ei::options::merged::has(Frames, ei::options::merged::Fsr31Frames) && !ei::options::merged::has(Frames, ei::options::merged::Fsr4Frames)))
			{
				if (const TCHAR* Reason = EIFsr::SelectionBlock("fsr_frame_generation")) F.Tip += TEXT("\n") + EIText::T(Reason);
			}
			if (EIFsr::RestartNeeded(ei::options::merged::value(Values, "fsr_frame_generation"))) F.Tip += TEXT("\n") + EIText::T(TEXT("Restart the game to start frame generation."));
			F.bApplied = Frames.size() > 1;
			F.Max = F.Choices.Num();
			Rows.Add(ei::options::FramesRow, F);
		}
	}
	if (ParentOf(G) >= 0)
	{
		FRow R;
		R.Kind = ei::options::RowKind::Link;
		R.To = ParentOf(G);
		// _section_label(_parent): the section's own name, not its whole path.
		FString Parent = Title(R.To);
		int32 Last = INDEX_NONE;
		if (Parent.FindLastChar(TEXT('›'), Last))
		{
			Parent = Parent.Mid(Last + 1).TrimStart();
		}
		R.Label = TEXT("« ") + Parent;
		Rows.Add(ei::options::BackRow, R);
	}
	// The first row with a control is selected; no row waits for a key.
	bWaiting = false;
	Sel = -1;
	for (int32 R = 0; R < ei::options::Rows; ++R)
	{
		if (Rows.Contains(R))
		{
			Sel = R;
			break;
		}
	}
}

FString SEIOptions::SwitchText(const FRow& Row) const
{
	const auto It = Values.find(TCHAR_TO_UTF8(*Row.Name));
	const int32 V = It != Values.end() ? It->second : 0;
    if(Row.Name==TEXT("pt_mode")){
     if(!Row.bApplied)return EIText::T(EIRenderLighting::CommandLineOwnsMode()?TEXT("Launch option"):TEXT("Unavailable"));
     if(V<0)return EIText::T(TEXT("Custom"));
     if(V>0 && EIPTPresets::CapabilityBlock(World.Get()))return EIText::T(TEXT("Unavailable"));
    }
    if(Row.Name==TEXT("lighting_mode") && EIPTPresets::LegacyBlock(bPathPresetTouched))return EIText::T(TEXT("Preset managed"));
    if(Row.Name==TEXT("rt_shadows") && !Row.bApplied && !EIGraphicsSettings::LaunchOwns(Row.Name) && EIGraphicsSettings::RayTracedOcclusion(World.Get()))
        return EIText::T(TEXT("Preset managed"));
    if(EIGraphicsSettings::IsOption(Row.Name) && !Row.bApplied)return EIText::T(EIGraphicsSettings::LaunchOwns(Row.Name)?TEXT("Launch option"):TEXT("Unavailable"));
    if(Row.Name==TEXT("graphics_preset") && ChoiceIndex(Row)<0)return EIText::T(V==ei::gfx_presets::Detected?TEXT("Detected"):TEXT("Custom"));
	if ((Row.Name == TEXT("rtx_upscaling") || Row.Name == TEXT("pt_ray_reconstruction")) && !Row.bApplied)
	{
		if (EIDlss::CommandLineOwnsSettings()) return EIText::T(TEXT("Launch option"));
		if (V != 0) return EIText::T(TEXT("Unavailable"));
	}
	if (Row.Name == TEXT("lighting"))
	{
		if (!Row.bApplied) return EIText::T(EIRenderLighting::CommandLineOwnsMode() || EIGraphicsSettings::LaunchOwns(TEXT("rt_gi")) ? TEXT("Launch option") : TEXT("Unavailable"));
		if (ChoiceIndex(Row) < 0) return EIText::T(TEXT("Custom"));
	}
	if (Row.Name == TEXT("aa_upscaling") && !Row.bApplied) return EIText::T(EIGraphicsSettings::LaunchOwns(TEXT("q_aa")) ? TEXT("Launch option") : TEXT("Unavailable"));
	if ((Row.Name == TEXT("fsr_upscaling") || Row.Name == TEXT("fsr_frame_generation")) && ChoiceIndex(Row) < 0) return EIText::T(TEXT("Unavailable"));
	if (Row.Name == TEXT("lighting_mode") && !Row.bApplied)
	{
		if (EIRenderLighting::CommandLineOwnsMode()) return EIText::T(TEXT("Launch option"));
		if (V != EIRenderLighting::EffectiveMode()) return EIText::T(TEXT("Unavailable"));
	}
	if (!Row.Choices.IsEmpty())
	{
		return Row.Choices[FMath::Clamp(ChoiceIndex(Row), 0, Row.Choices.Num() - 1)];
	}
	return V == 1 ? Text(TEXT("string option_on"), TEXT("On")) : Text(TEXT("string option_off"), TEXT("Off"));
}

bool SEIOptions::ClassicLayout() const
{
	// _select_key_profile: the pending rows choose the layout the key pages show.
	const auto Style = Values.find("camera_style");
	const auto Wasd = Values.find("cam_wasd");
	return !((Style == Values.end() || Style->second == 1) && (Wasd == Values.end() || Wasd->second == 1));
}

void SEIOptions::SetValue(const FString& Name, int32 V)
{
	const std::string N = TCHAR_TO_UTF8(*Name);
	if (N == "aa_upscaling" || N == "frame_generation" || N == "lighting")
	{
		// A launch option or a renderer override owns the lighting: the ladder is drawn grey and changes nothing.
		if (N == "lighting" && EIPTPresets::SelectionBlock(World.Get())) return;
		// A merged row writes the keys it stands for, in an order where each write is allowed when it comes;
		// each goes through its own checks.
		const auto Before = Values;
		for (const ei::options::merged::Write& W : N == "aa_upscaling" ? ei::options::merged::setMethod(Values, V)
				: N == "lighting" ? ei::options::merged::setLighting(V) : ei::options::merged::setFrames(V))
		{
			if (ei::options::merged::value(Values, W.key) == W.value) continue;
			SetValue(UTF8_TO_TCHAR(W.key), W.value);
			if (N != "lighting" && ei::options::merged::value(Values, W.key) != W.value)
			{
				Values = Before;
				break;
			}
			// The ladder owns the keys it writes. While a path-traced mode is still live the graphics guard refuses
			// rt_gi and rt_shadows ("Path-tracing modes keep their own lighting"), but this same choice turns that
			// mode off, so the player's value stands as the pending one and applies with the check mark.
			if (N == "lighting" && std::string(W.key) != "pt_mode" && ei::options::merged::value(Values, W.key) != W.value) Values[W.key] = W.value;
		}
		const int32 PreviousRow = Sel;
		ShowGroup(Group);
		Sel = PreviousRow;
		return;
	}
 if(EIRulesProfiles::PerGame(N)&&!EIRulesProfiles::ChangeAllowed(N.c_str(),World.Get()))return;
 if(N=="pt_mode" && EIPTPresets::SelectionBlock(World.Get()))return;
 if(N=="lighting_mode" && EIPTPresets::LegacyBlock(bPathPresetTouched))return;
    if(EIGraphicsSettings::IsOption(Name) && EIGraphicsSettings::SelectionBlock(Name,World.Get(), N == "q_aa" && MethodNow(Values) < ei::options::merged::Dlss))return;
    // OptionsPanel._set_value: a preset writes its rows and ends automatic tests; a
    // change by hand of one of them makes the preset Custom.
    if(N=="graphics_preset"){
     for(const auto& [Key,Value]:EIGraphicsSettings::PresetValues(V))Values[Key]=Value;
     Values["auto_graphics"]=0;
    }else if(ei::gfx_presets::controls(N) && Values.count(N) && Values.at(N)!=V){
     Values["graphics_preset"]=ei::gfx_presets::Custom;Values["auto_graphics"]=0;
    }
 if(N=="pt_mode"){V=ei::path_presets::mode(V);if(V>0 && EIPTPresets::CapabilityBlock(World.Get()))return;bPathPresetTouched=true;}
	const bool ClearProvider = (!V && (N == "rtx_upscaling" || N == "fsr_upscaling"))
		|| (N == "pt_ray_reconstruction" && !ei::options::reconstructionNeedsSupport(V));
	if (ClearProvider && EIDlss::CommandLineOwnsSettings()) return;
	if (!ClearProvider && (N == "rtx_upscaling" || N == "pt_ray_reconstruction") && EIDlss::SelectionBlock(N == "pt_ray_reconstruction", Values.at("fsr_upscaling"), Values.at("rtx_upscaling"))) return;
	if (N == "rtx_frame_generation" && V != 0 && EIDlssFG::SelectionBlock(Values.at("rtx_upscaling"))) return;
	if (!ClearProvider && N.rfind("fsr_", 0) == 0 && EIFsr::SelectionBlock(N.c_str(), Values.at("rtx_upscaling"), Values.at("fsr_upscaling"))) return;
	// A legacy choice made after Off replaces preset ownership on acceptance.
	if (N == "lighting_mode" && EIPTPresets::SavedOff())
	{
		if (!EIRenderLighting::SelectionBlock()) Values[N] = V;
		return;
	}
	Values[N] = V;
	// One row for several keys: the followers take the lead's value.
	if (Values.count(N) && Values.at(N) == V)
	{
		for (const std::string& Follower : ei::options::followers(N))
		{
			Values[Follower] = V;
		}
	}
	if (N == "camera_style" || N == "cam_wasd")
	{
		// _select_key_profile: the key pages show the layout these rows choose.
		for (TPair<int32, FRow>& KeyRow : Rows)
		{
			if (KeyRow.Value.Kind == ei::options::RowKind::Keys) KeyRow.Value.Keys = KeysText(KeyRow.Value.Name);
		}
	}
	if (N == "rtx_upscaling" || N == "pt_ray_reconstruction" || N.rfind("fsr_", 0) == 0) { const int32 PreviousRow=Sel; ShowGroup(Group); Sel=PreviousRow; }
 if(N=="pt_mode"){const int32 PreviousRow=Sel;ShowGroup(Group);Sel=PreviousRow;}
    if(EIGraphicsSettings::IsOption(Name)){const int32 PreviousRow=Sel;ShowGroup(Group);Sel=PreviousRow;}
}

int32 SEIOptions::ChoiceIndex(const FRow& Row) const
{
	if (Row.ClearOnlyValue) return Values.at("pt_ray_reconstruction") == Row.ClearOnlyValue ? 1 : 0;
	const auto It = Values.find(TCHAR_TO_UTF8(*Row.Name));
	const int32 V = It != Values.end() ? It->second : 0;
	if (Row.Name == TEXT("fsr_upscaling") || Row.Name == TEXT("fsr_frame_generation"))
	{
		const std::vector<int> Ids = Row.Name == TEXT("fsr_upscaling") ? ei::fsr::upscalingChoices(EIFsr::Facts()) : ei::fsr::framesChoices(EIFsr::Facts());
		for (size_t I = 0; I < Ids.size(); ++I) if (Ids[I] == V) return int32(I);
		return -1;
	}
	if (Row.Name == TEXT("lighting"))
	{
		// A renderer in a path-traced mode no preset chose has no place on the ladder: the row says Custom.
		if (ei::options::merged::value(Values, "pt_mode") < 0) return -1;
		const std::vector<int> Ids = LightingChoices(World.Get());
		const int Now = LightingNow(Values);
		for (size_t I = 0; I < Ids.size(); ++I) if (Ids[I] == Now) return int32(I);
		return -1;
	}
	if (Row.Name == TEXT("aa_upscaling") || Row.Name == TEXT("frame_generation"))
	{
		const bool bMethod = Row.Name == TEXT("aa_upscaling");
		const std::vector<int> Ids = bMethod ? MethodChoices() : FramesChoices(Values);
		const int Now = bMethod ? MethodNow(Values) : FramesNow(Values);
		for (size_t I = 0; I < Ids.size(); ++I) if (Ids[I] == Now) return int32(I);
		return 0;
	}
	// The quality row: Off is the method row's, DLAA is its first choice.
	if (Row.Name == TEXT("rtx_upscaling")) return V - 1;
    if(Row.Name==TEXT("gfx_clouds"))return ei::graphics_options::cloudChoiceIndex(V);
    if(!ei::graphics_options::choiceIds(TCHAR_TO_UTF8(*Row.Name)).empty())return ei::graphics_options::idChoiceIndex(TCHAR_TO_UTF8(*Row.Name),V);
 if(Row.Name==TEXT("pt_mode"))return ei::path_presets::choiceIndex(V);
	return Row.Name == TEXT("resolution") ? ei::options::resolutionIndex(ResList, V) : V;
}

int32 SEIOptions::ChoiceValue(const FRow& Row, int32 Index) const
{
	if (Row.ClearOnlyValue) return Index == 0 ? 0 : Row.ClearOnlyValue;
	if (Row.Name == TEXT("fsr_upscaling") || Row.Name == TEXT("fsr_frame_generation"))
	{
		const std::vector<int> Ids = Row.Name == TEXT("fsr_upscaling") ? ei::fsr::upscalingChoices(EIFsr::Facts()) : ei::fsr::framesChoices(EIFsr::Facts());
		return Ids[size_t(FMath::Clamp(Index, 0, int32(Ids.size()) - 1))];
	}
	if (Row.Name == TEXT("lighting"))
	{
		const std::vector<int> Ids = LightingChoices(World.Get());
		return Ids[size_t(FMath::Clamp(Index, 0, int32(Ids.size()) - 1))];
	}
	if (Row.Name == TEXT("aa_upscaling") || Row.Name == TEXT("frame_generation"))
	{
		const std::vector<int> Ids = Row.Name == TEXT("aa_upscaling") ? MethodChoices() : FramesChoices(Values);
		return Ids[size_t(FMath::Clamp(Index, 0, int32(Ids.size()) - 1))];
	}
	if (Row.Name == TEXT("rtx_upscaling")) return Index + 1;
    if(Row.Name==TEXT("gfx_clouds"))return ei::graphics_options::cloudChoiceValue(Index);
    if(!ei::graphics_options::choiceIds(TCHAR_TO_UTF8(*Row.Name)).empty())return ei::graphics_options::idChoiceValue(TCHAR_TO_UTF8(*Row.Name),Index);
 if(Row.Name==TEXT("pt_mode"))return ei::path_presets::choiceValue(Index);
	return Row.Name == TEXT("resolution") ? ei::options::resolutionCode(ResList, Index) : Index;
}

void SEIOptions::Toggle(int32 R, bool bList)
{
	const FRow* Row = Rows.Find(R);
	if (!Row)
	{
		return;
	}
	if(Row->Name==TEXT("pad_defaults")){PadKeys=ei::pad::defaults();ShowGroup(Group);return;}
	if(Row->Name==TEXT("pad_gyro_calibrate")){
		// options_panel.gd gyro_calibrate: PadGyro.calibrate, or "No gyroscope is available." in the row's help.
		auto* Pad=UEIGamepadSubsystem::Get(World.Get());const bool bStarted=Pad && Pad->CalibrateGyro();
		Sound(bStarted?TEXT("messbox\\ok"):TEXT("messbox\\cancel"));
		if(!bStarted)if(FRow* Shown=Rows.Find(R)){Shown->bApplied=false;Shown->Tip=Shown->Label+TEXT("\n")+EIText::T(TEXT("No gyroscope is available."));}
		return;
	}
	if(Row->Name==TEXT("export_log")){
		// CrashReportBox: Save report and Copy to clipboard over the screen.
		Sound(TEXT("messbox\\ok"));
		UWorld* W=World.Get();UGameViewportClient* Viewport=W?W->GetGameViewport():nullptr;UEIDiagnostics* Diagnostics=UEIDiagnostics::Get(W);
		if(Viewport&&Diagnostics){
			TSharedRef<TSharedPtr<SWidget>> Shown=MakeShared<TSharedPtr<SWidget>>();TWeakObjectPtr<UGameViewportClient> WeakViewport(Viewport);
			TSharedRef<SWidget> ReportBox=Diagnostics->MakeBox(W,false,[Shown,WeakViewport]{if(WeakViewport.IsValid()&&Shown->IsValid())WeakViewport->RemoveViewportWidgetContent(Shown->ToSharedRef());Shown->Reset();});
			*Shown=ReportBox;Viewport->AddViewportWidgetContent(ReportBox,1500);
		}
		return;
	}
	if(Row->Name==TEXT("game_files")){
		// Remake's "Game files…", main menu only: the first-run screen again.
		Sound(TEXT("messbox\\ok"));
		if(AEIMenuGameMode* Menu=World.IsValid()?World->GetAuthGameMode<AEIMenuGameMode>():nullptr){if(!ApplyBeforeLeaving())return;Close();Menu->OpenGameFiles();}
		return;
	}
	// _toggle_original_look: every gfx_* row off, or back as the graphics test chose them when Original look went on
	// over its settings, else as a new installation has them (AUD-c6d0338); pending until the check mark.
	if (Row->Name == TEXT("original_look"))
	{
		Sound(TEXT("save\\select"));
		const bool bOn = !OriginalLookOn();
		const ei::gfx_presets::Record Rec = EIGfxDetect::LoadDetectRecord();
		if (bOn) LookFrom = ei::gfx_presets::originalLookFrom(Rec, Values);
		const int From = LookFrom != -2 ? LookFrom : Rec.originalLookFrom;
		for (const auto& [Key, Value] : ei::gfx_presets::originalLookValues(bOn, Rec, From, EIOptions::Defaults()))
		{
			SetValue(UTF8_TO_TCHAR(Key.c_str()), Value);
		}
		ShowGroup(Group);
		return;
	}
	if (Row->Name == TEXT("player_name"))
	{
		Sound(TEXT("save\\select"));
		// AUD-1719080: as Game setup, the dialog is this screen's child (options_panel.gd: input blocked under it).
		// Before, main-menu Options (1005) and its frozen backdrop stayed above the dialog (1004) it opened.
		if (bGameSetupUp) return;
		const TWeakPtr<SEIOptions> WeakOptions = StaticCastSharedRef<SEIOptions>(AsShared());
		PlayerNameClose = EIPlayerName::Open(World.Get(), [WeakOptions]
		{
			if (const TSharedPtr<SEIOptions> Options = WeakOptions.Pin(); Options && Options->IsUp())
			{
				Options->bGameSetupUp = false;
				Options->PlayerNameClose = nullptr;
				Options->SetVisibility(EVisibility::Visible);
				FSlateApplication::Get().SetKeyboardFocus(Options.ToSharedRef(), EFocusCause::SetDirectly);
			}
		});
		if (PlayerNameClose)
		{
			bGameSetupUp = true;
			SetVisibility(EVisibility::Hidden);
		}
		return;
	}
	if (Row->Name == TEXT("game_setup"))
	{
		Sound(TEXT("save\\select"));
		if (bGameSetupUp) return;
		bGameSetupUp = true;
		SetVisibility(EVisibility::Hidden);
		const TWeakPtr<SEIOptions> WeakOptions = StaticCastSharedRef<SEIOptions>(AsShared());
		// options_panel.gd's DifficultyPanel.closed: every rule the setup changed becomes this screen's value and snapshot,
		// so the check mark does not write the screen's older draft over it (AUD-7408c94: before, only the difficulty).
		std::map<std::string, int32> Before;
		for (const char* Key : ei::ruleprofiles::keys()) Before[Key] = EIOptions::Get(Key);
		const auto ReturnToOptions = [WeakOptions, Before]
		{
			if (const TSharedPtr<SEIOptions> Options = WeakOptions.Pin(); Options && Options->IsUp())
			{
				Options->bGameSetupUp = false;
				Options->SetVisibility(EVisibility::Visible);
				for (const auto& [Key, Was] : Before)
				{
					const int32 Now = EIOptions::Get(Key.c_str());
					if (Now != Was) Options->Values[Key] = Options->Snapshot[Key] = Now;
				}
				FSlateApplication::Get().SetKeyboardFocus(Options.ToSharedRef(), EFocusCause::SetDirectly);
			}
		};
		GameSetupReturn = ReturnToOptions;
		if (auto* Menu = World.IsValid() ? World->GetAuthGameMode<AEIMenuGameMode>() : nullptr) Menu->OpenSetupFromNetwork(ReturnToOptions);
		else if (!EIPlayerName::OpenSetup(World.Get(), ReturnToOptions)) ReturnToOptions();
		return;
	}
	if(Row->Name==TEXT("direct_defaults")){
		// Default keys: the direct page's own map (confirmed with the check mark).
		for(const auto& [Action,DefaultKeys]:KeyDefaults)if(Action.rfind("direct_",0)==0)Keys[Action]=DefaultKeys;
		ShowGroup(Group);return;
	}
 // GfxDetect.start(true): the test replaces the graphics settings, so the screen closes first.
 if(Row->Name==TEXT("gfx_detect")){Sound(TEXT("messbox\\ok"));if(!ApplyBeforeLeaving())return;TWeakObjectPtr<UWorld> W=World;Close();EIGfxDetect::Start(W.Get(),true);return;}
 if (Row->Kind == ei::options::RowKind::Switch && bList && DropShown(*Row))
	{
		OpenDrop(R);
		return;
	}
 if (Row->Kind == ei::options::RowKind::Switch)
	{
		Sound(TEXT("messbox\\ok"));
		SetValue(Row->Name, ChoiceValue(*Row, ei::options::step(ChoiceIndex(*Row), 1, Row->Max)));
	}
	else if (Row->Kind == ei::options::RowKind::Link)
	{
		Sound(TEXT("save\\select"));
		const int32 From = Group;
		const bool bBack = Row->To == ParentOf(Group);
		ShowGroup(Row->To);
		if (bBack)
		{
			// _go_back: on the row that leads to the page left.
			for (const TPair<int32, FRow>& P : Rows)
			{
				if (P.Value.To == From)
				{
					Sel = P.Key;
				}
			}
		}
	}
}

bool SEIOptions::DropShown(const FRow& Row) const
{
	return Row.Kind == ei::options::RowKind::Switch && Row.bApplied && ei::dropdown::uses(Row.Choices.Num());
}

ei::dropdown::List SEIOptions::DropList() const
{
	const FRow* Row = Rows.Find(DropRow);
	if (!Row) return {};
	const int32 N = Row->Choices.Num();
	ei::dropdown::List L = ei::dropdown::place({528.0f, ei::options::rowY(DropRow) + 3.0f, 164.0f, 18.0f}, N,
		FMath::Clamp(ChoiceIndex(*Row), 0, N - 1), 20.0f, 4.0f, 596.0f);
	L.first = DropFirst = FMath::Clamp(DropFirst, 0, FMath::Max(0, L.count - L.shown));
	return L;
}

void SEIOptions::OpenDrop(int32 R)
{
	const FRow* Row = Rows.Find(R);
	if (!Row) return;
	Sound(TEXT("save\\select"));
	Sel = DropRow = R;
	DropHover = FMath::Clamp(ChoiceIndex(*Row), 0, Row->Choices.Num() - 1);
	DropFirst = ei::dropdown::place({528.0f, ei::options::rowY(R) + 3.0f, 164.0f, 18.0f}, Row->Choices.Num(), DropHover, 20.0f, 4.0f, 596.0f).first;
}

void SEIOptions::PickDrop(int32 Index)
{
	const FRow* Row = Rows.Find(DropRow);
	DropRow = -1;
	if (!Row || !Row->Choices.IsValidIndex(Index)) return;
	Sound(TEXT("messbox\\ok"));
	const FRow Picked = *Row;
	if (ChoiceIndex(Picked) != Index) SetValue(Picked.Name, ChoiceValue(Picked, Index));
}

FReply SEIOptions::OnMouseWheel(const FGeometry&, const FPointerEvent& E)
{
	if (!bUp || DropRow < 0) return FReply::Unhandled();
	DropFirst += E.GetWheelDelta() > 0 ? -1 : 1;
	return FReply::Handled();
}

bool SEIOptions::Changed() const
{
	return Values != Snapshot || Keys != KeysSnapshot || PadKeys != PadKeysSnapshot;
}

bool SEIOptions::OriginalLookOn() const
{
	return LookOn(Values);
}

bool SEIOptions::LookOn(const ei::options::Values& Of)
{
	for (const auto& [Key, Value] : Of)
	{
		if (Key.rfind("gfx_", 0) == 0 && Value != 0) return false;
	}
	return true;
}

FString SEIOptions::KeysText(const FString& Action) const
{
	if(Group==ei::options::PadButtonsGroup){
  const auto Family=UEIGamepadSubsystem::FamilyFor(World.Get(),Values.count("pad_glyphs")?Values.at("pad_glyphs"):0);
  const auto Presentation=ei::pad::bindingPresentation(PadKeys,TCHAR_TO_UTF8(*Action),Family);
  return Presentation.primary.empty()?EIText::T(TEXT("Unassigned")):FString(UTF8_TO_TCHAR(Presentation.token.c_str()));
 }
 // The listed keys' names joined by "  |  " (_keys_text).
	FString Out;
	const auto It = Keys.find(ei::options::layoutAction(TCHAR_TO_UTF8(*Action), ClassicLayout()));
	if (It != Keys.end())
	{
			// _keys_text: EIKeymap.display_name, in scan code order.
		std::vector<std::string> Listed = It->second;
		std::stable_sort(Listed.begin(), Listed.end(), [](const std::string& A, const std::string& B) {return ei::options::keyScan(A) < ei::options::keyScan(B);});
		for (const std::string& K : Listed)
		{
			const std::string Named = ei::options::keyDisplay(K);
			Out += (Out.IsEmpty() ? TEXT("") : TEXT("  |  ")) + (Named.empty() ? FKey(FName(UTF8_TO_TCHAR(K.c_str()))).GetDisplayName(false).ToString() : FString(UTF8_TO_TCHAR(Named.c_str())));
		}
	}
	return Out;
}

FString SEIOptions::PadBindingsHelp(const FString& Action)const
{
 const auto Family=UEIGamepadSubsystem::FamilyFor(World.Get(),Values.count("pad_glyphs")?Values.at("pad_glyphs"):0);
 const auto P=ei::pad::bindingPresentation(PadKeys,TCHAR_TO_UTF8(*Action),Family);
 const FString Primary=P.primary.empty()?EIText::T(TEXT("Unassigned")):EIGamepadGlyph::ButtonName(P.primary,Family);
 FString Help=EIText::T(TEXT("Main button: %s")).Replace(TEXT("%s"),*Primary);
 if(!P.secondary.empty()){
  FString Others;for(const auto& Button:P.secondary)Others+=(Others.IsEmpty()?TEXT(""):TEXT(" / "))+EIGamepadGlyph::ButtonName(Button,Family);
  Help+=TEXT("\n")+EIText::T(TEXT("Other compatible buttons: %s")).Replace(TEXT("%s"),*Others);
 }
 return Help;
}
void SEIOptions::PadBindingFields(FJsonObject& J)const
{
 const bool Current=bUp && Group==ei::options::PadButtonsGroup && PadBindingPaintFrame>0 && GFrameCounter-PadBindingPaintFrame<=2;
 J.SetBoolField(TEXT("binding_paint_current"),Current);J.SetNumberField(TEXT("binding_paint_frame"),double(PadBindingPaintFrame));J.SetNumberField(TEXT("binding_observe_frame"),double(GFrameCounter));
 TArray<TSharedPtr<FJsonValue>> DrawRows;
 for(const auto& D:PadBindingDraws){
  auto R=MakeShared<FJsonObject>();R->SetStringField(TEXT("action"),D.Action);R->SetStringField(TEXT("primary"),D.Primary);R->SetStringField(TEXT("token"),D.Token);R->SetStringField(TEXT("painted"),D.Painted);R->SetStringField(TEXT("help"),D.Help);R->SetBoolField(TEXT("vector"),D.bVector);R->SetBoolField(TEXT("pictures"),D.bPictures);R->SetBoolField(TEXT("elided"),D.bElided);
  const auto Rect=[](const FBox2D& B){TArray<TSharedPtr<FJsonValue>> V;for(double F:{B.Min.X,B.Min.Y,B.Max.X,B.Max.Y})V.Add(MakeShared<FJsonValueNumber>(F));return V;};
  R->SetArrayField(TEXT("slot"),Rect(D.Slot));R->SetArrayField(TEXT("ink"),Rect(D.Ink));R->SetNumberField(TEXT("centre_x"),D.Centre.X);R->SetNumberField(TEXT("centre_y"),D.Centre.Y);R->SetNumberField(TEXT("radius"),D.Radius);R->SetNumberField(TEXT("thickness"),D.Thickness);
  DrawRows.Add(MakeShared<FJsonValueObject>(R));
 }
 J.SetArrayField(TEXT("binding_rows"),DrawRows);J.SetStringField(TEXT("binding_tip"),PadBindingTip);
}

void SEIOptions::GraphicsPaintFields(FJsonObject& Json)const
{
 Json.SetBoolField(TEXT("graphics_paint_current"),bUp && !bHideText && (Group==ei::options::LightingGroup || Group==ei::options::EffectsGroup || Group==ei::options::TerrainGroup || Group==ei::options::WorldGroup || Group==ei::options::WaterGroup) && !(Box.IsValid() && Box->IsUp()) && GraphicsPaintFrame>0 && GFrameCounter-GraphicsPaintFrame<=2);
 Json.SetNumberField(TEXT("graphics_paint_frame"),double(GraphicsPaintFrame));Json.SetNumberField(TEXT("graphics_observe_frame"),double(GFrameCounter));
 TArray<TSharedPtr<FJsonValue>> DrawnGraphics;
 const auto Rect=[](const FBox2D& Bounds){TArray<TSharedPtr<FJsonValue>> Numbers;for(double Number:{Bounds.Min.X,Bounds.Min.Y,Bounds.Max.X,Bounds.Max.Y})Numbers.Add(MakeShared<FJsonValueNumber>(Number));return Numbers;};
 for(const auto& Draw:GraphicsPaintRows){
  auto Item=MakeShared<FJsonObject>();Item->SetStringField(TEXT("name"),Draw.Name);Item->SetStringField(TEXT("help"),Draw.Help);Item->SetBoolField(TEXT("applied"),Draw.bApplied);Item->SetNumberField(TEXT("pending_value"),Draw.PendingValue);Item->SetNumberField(TEXT("choice_index"),Draw.ChoiceIndex);
  Item->SetStringField(TEXT("label_painted"),Draw.Label.Text);Item->SetStringField(TEXT("value_painted"),Draw.Value.Text);Item->SetBoolField(TEXT("label_elided"),Draw.Label.bElided);Item->SetBoolField(TEXT("value_elided"),Draw.Value.bElided);Item->SetArrayField(TEXT("label_bounds"),Rect(Draw.Label.Bounds));Item->SetArrayField(TEXT("value_bounds"),Rect(Draw.Value.Bounds));Item->SetArrayField(TEXT("label_slot"),Rect(Draw.LabelSlot));Item->SetArrayField(TEXT("value_slot"),Rect(Draw.ValueSlot));DrawnGraphics.Add(MakeShared<FJsonValueObject>(Item));
 }
 Json.SetArrayField(TEXT("graphics_paint_rows"),DrawnGraphics);
 Json.SetStringField(TEXT("graphics_paint_tip"),GraphicsPaintTip);Json.SetArrayField(TEXT("graphics_tip_bounds"),Rect(GraphicsTipBounds));
}

void SEIOptions::Assign(const FString& Action, const FKey& K)
{
	ei::options::assign(Keys, ei::options::layoutAction(TCHAR_TO_UTF8(*Action), ClassicLayout()), TCHAR_TO_UTF8(*K.GetFName().ToString()));
	++KeyAssigns;
	for (TPair<int32, FRow>& P : Rows)
	{
		if (P.Value.Kind == ei::options::RowKind::Keys)
		{
			P.Value.Keys = KeysText(P.Value.Name);
		}
	}
}

void SEIOptions::PathPaintFields(FJsonObject& Json)const
{
 Json.SetBoolField(TEXT("path_paint_current"),bUp && !bHideText && (Group==ei::options::PathGroup || Group==0) && !(Box.IsValid() && Box->IsUp()) && PathPaintFrame>0 && GFrameCounter-PathPaintFrame<=2);
 Json.SetNumberField(TEXT("path_paint_frame"),double(PathPaintFrame));Json.SetNumberField(TEXT("path_observe_frame"),double(GFrameCounter));Json.SetNumberField(TEXT("path_paint_group"),Group);Json.SetBoolField(TEXT("path_pending_explicit"),bPathPresetTouched);
 const auto Rect=[](const FBox2D& Bounds){TArray<TSharedPtr<FJsonValue>> Numbers;for(double Number:{Bounds.Min.X,Bounds.Min.Y,Bounds.Max.X,Bounds.Max.Y})Numbers.Add(MakeShared<FJsonValueNumber>(Number));return Numbers;};
 TArray<TSharedPtr<FJsonValue>> DrawnPaths;
 for(const auto& Draw:PathPaintRows){
  auto Item=MakeShared<FJsonObject>();Item->SetStringField(TEXT("name"),Draw.Name);Item->SetStringField(TEXT("help"),Draw.Help);Item->SetBoolField(TEXT("applied"),Draw.bApplied);Item->SetBoolField(TEXT("link"),Draw.bLink);TArray<TSharedPtr<FJsonValue>> Choices;for(const auto& Choice:Draw.Choices)Choices.Add(MakeShared<FJsonValueString>(Choice));Item->SetArrayField(TEXT("choices"),Choices);Item->SetNumberField(TEXT("pending_value"),Draw.PendingValue);Item->SetNumberField(TEXT("choice_index"),Draw.ChoiceIndex);
  Item->SetStringField(TEXT("label_painted"),Draw.Label.Text);Item->SetStringField(TEXT("value_painted"),Draw.Value.Text);Item->SetBoolField(TEXT("label_elided"),Draw.Label.bElided);Item->SetBoolField(TEXT("value_elided"),Draw.Value.bElided);Item->SetArrayField(TEXT("label_bounds"),Rect(Draw.Label.Bounds));Item->SetArrayField(TEXT("value_bounds"),Rect(Draw.Value.Bounds));Item->SetArrayField(TEXT("label_slot"),Rect(Draw.LabelSlot));Item->SetArrayField(TEXT("value_slot"),Rect(Draw.ValueSlot));DrawnPaths.Add(MakeShared<FJsonValueObject>(Item));
 }
 Json.SetArrayField(TEXT("path_paint_rows"),DrawnPaths);Json.SetStringField(TEXT("path_paint_tip"),PathPaintTip);Json.SetArrayField(TEXT("path_tip_bounds"),Rect(PathTipBounds));
 Json.SetStringField(TEXT("path_title_painted"),PathTitleDraw.Text);Json.SetBoolField(TEXT("path_title_elided"),PathTitleDraw.bElided);Json.SetArrayField(TEXT("path_title_bounds"),Rect(PathTitleDraw.Bounds));Json.SetArrayField(TEXT("path_title_slot"),Rect(PathTitleSlot));
}

void SEIOptions::PadButton(const FString& Button)
{
 if(!bUp || !bWaiting || Group!=ei::options::PadButtonsGroup)return;
 if(Button==TEXT("MENU")){bWaiting=false;return;}
 const FRow* Row=Rows.Find(Sel);if(!Row || Row->Kind!=ei::options::RowKind::Keys)return;
 if(ei::pad::rebind(PadKeys,TCHAR_TO_UTF8(*Row->Name),TCHAR_TO_UTF8(*Button))){bWaiting=false;++KeyAssigns;for(auto& P:Rows)if(P.Value.Kind==ei::options::RowKind::Keys){P.Value.Keys=KeysText(P.Value.Name);FString Label,Help;EIGamepadSettings::Texts(TEXT("action_")+P.Value.Name,Label,Help);P.Value.Tip=Help+TEXT("\n")+PadBindingsHelp(P.Value.Name);}}
}
void SEIOptions::PressKey(const FKey& K)
{
	if (K == EKeys::Escape)
	{
		bWaiting = false;  // Esc stops waiting
		return;
	}
	if(Group==ei::options::PadButtonsGroup)return;
 if (!K.IsValid() || K.IsMouseButton() || K.IsGamepadKey() || K.IsTouch() || K.IsAxis1D() || K.IsAxis2D())
	{
		Sound(TEXT("messbox\\cancel"));  // not a key the map takes: still waiting
		return;
	}
	bWaiting = false;
	const FRow* Row = Rows.Find(Sel);
	if (!Row || Row->Kind != ei::options::RowKind::Keys)
	{
		return;
	}
	Sound(TEXT("messbox\\ok"));
	const FString Action = Row->Name;
	const std::string Layout = ei::options::layoutAction(TCHAR_TO_UTF8(*Action), ClassicLayout());
	const std::string Other = ei::options::ownerLike(Keys, TCHAR_TO_UTF8(*K.GetFName().ToString()), Layout);
	const std::string OtherAction = ei::options::plainAction(Other);  // "classic/camera_up" is labelled camera_up (AUD-6f15af4)
	if (!Other.empty() && Other != Layout && Box.IsValid())
	{
		// «key_already_mapped» / «key_already_mapped_msg» (the key, that action's label).
		const FString OtherLabel = ActionLabel(UTF8_TO_TCHAR(OtherAction.c_str()));
		++Boxes;
		TWeakPtr<SEIOptions> Self = StaticCastSharedRef<SEIOptions>(AsShared());
		Box->Ask(Text(TEXT("string key_already_mapped"), TEXT("Key already mapped")),
			Format2(TipText(TEXT("string key_already_mapped_msg")), K.GetDisplayName(false).ToString(), OtherLabel), false, [Self, Action, K](bool bYes)
		{
			if (const TSharedPtr<SEIOptions> S = Self.Pin(); S && bYes)
			{
				S->Assign(Action, K);
			}
		});
		return;
	}
	Assign(Action, K);
}

void SEIOptions::Restore()
{
	Keys = KeysSnapshot;
 PadKeys=PadKeysSnapshot;
	Values = Snapshot;
}

bool SEIOptions::ApplyBeforeLeaving()
{
	// AUD-3f89202: before, these rows closed the screen with the changes neither saved nor put back.
	if (!Changed()) return true;
	if (!Finish()) return false;
	++LeaveApplies;
	return true;
}

bool SEIOptions::Finish()
{
	const ei::options::KeyMap Changed = ei::options::changedKeys(Keys, KeyDefaults);
	ei::options::Values ToFile = Values;
	// The screen initially shows the live window even when a launch override differs from the preference.
	const bool bDisplayModePicked = Values.at("display_mode") != Snapshot.at("display_mode");
	if (!bDisplayModePicked) ToFile["display_mode"] = EIOptions::Get("display_mode");
 if(!bPathPresetTouched && !EIPTPresets::OwnsSaved())ToFile.erase("pt_mode");
 const bool bLegacyLightingChanged = !bPathPresetTouched && EIPTPresets::SavedOff() &&
  Values.at("lighting_mode") != Snapshot.at("lighting_mode");
 if(EIPTPresets::SavedOff() && !bLegacyLightingChanged)
  ToFile["lighting_mode"] = EIOptions::Preference("lighting_mode");
	const bool bLegacyCampaign = bCampaign && !EIRulesProfiles::Running();
	if (bLegacyCampaign) ToFile["difficulty"] = EIOptions::Get("difficulty");
	const bool PadChanged=PadKeys!=PadKeysSnapshot;
 auto SaveError=[this](const TCHAR* Reason=nullptr){
  if(!Box.IsValid())return;
  const TWeakPtr<SEIOptions> Self=StaticCastSharedRef<SEIOptions>(AsShared());
  const TWeakPtr<SEIMessageBox> FailedBox=Box;
  Box->Ask(EIText::T(TEXT("Options")),Reason?EIText::T(Reason):(EIOptions::CommitError().IsEmpty()?EIText::T(TEXT("Could not save settings. Check the settings folder and try again.")):EIText::T(*EIOptions::CommitError())),true,[Self,FailedBox](bool){
   const TSharedPtr<SEIOptions> S=Self.Pin();const TSharedPtr<SEIMessageBox> Failed=FailedBox.Pin();
   // Answer has closed this error. Return ordinary keys to its still-open owner;
   // a replaced dialog or a retired options panel must retain its own focus.
   if(S && S->IsUp() && Failed && S->Box==Failed && !Failed->IsUp() && FSlateApplication::IsInitialized())
    FSlateApplication::Get().SetKeyboardFocus(S.ToSharedRef(),EFocusCause::SetDirectly);
  });
 };
 // GitHub #372: only the choice is kept now, the files move at the next start.
 const bool bPortableWas=EIPortable::Current(), bPortableChanged=EIPortable::Offered() && (Values.at("portable_saves")!=0)!=bPortableWas;
 if(bPortableChanged && !EIPortable::Request(!bPortableWas)){SaveError(TEXT("The game folder cannot be written. Move the game to a folder you own, or keep this setting off."));return false;}
 if(PadChanged && !UEIGamepadSubsystem::SaveBindings(PadKeys)){if(bPortableChanged)EIPortable::Request(bPortableWas);SaveError();return false;}
	const bool Committed = bPathPresetTouched ? EIOptions::CommitPreset(ToFile, &Changed, bDisplayModePicked) :
		bLegacyLightingChanged ? EIOptions::CommitLegacyLighting(ToFile, &Changed, bDisplayModePicked) :
		EIOptions::Commit(ToFile, &Changed, bDisplayModePicked);
 if(!Committed){if(bPortableChanged)EIPortable::Request(bPortableWas);if(PadChanged)UEIGamepadSubsystem::SaveBindings(PadKeysSnapshot);SaveError();return false;}
 if (bLegacyCampaign && Values["difficulty"] != EICampaignDifficultyLevel()) EISetDifficultyLevel(Values["difficulty"]);
 // _apply: Original look switched (by its row or the switches one by one) is the player's choice, noted in the
 // detection record with the tier it went on over (AUD-c6d0338).
 if (LookOn(Values) != LookOn(Snapshot))
 {
  const ei::gfx_presets::Record Rec = EIGfxDetect::LoadDetectRecord();
  const int From = LookFrom != -2 ? LookFrom : ei::gfx_presets::originalLookFrom(Rec, Snapshot);
  EIGfxDetect::SaveDetectRecord(ei::gfx_presets::originalLookRecord(Rec, LookOn(Values), From, EIGfxDetect::DetectFingerprint()));
 }
 LookFrom = -2;
 // FSR frame generation needs the swap chain a session starts with: say so once the choice is saved.
 bRestartNotice = ei::fsr::restartNotice(ei::options::merged::value(Snapshot, "fsr_frame_generation"), ei::options::merged::value(Values, "fsr_frame_generation"),
  EIFsr::Facts(), EIFsr::SwapChainActive());
 bPortableNotice = bPortableChanged && EIPortable::RestartNeeded();
 PadKeysSnapshot=PadKeys;
 if(auto* Pad=UEIGamepadSubsystem::Get(World.Get()))Pad->Reload();
	Snapshot = Values;
	KeysSnapshot = Keys;
	// EIKeymap.set_bindings: the controller's map follows at once.
	if (UWorld* W = World.Get())
	{
		if (auto* Seat = Cast<AEICampaignViewController>(W->GetFirstPlayerController())) Seat->ApplyKeyBindings();
	}
 return true;
}

void SEIOptions::Accept()
{
	if (bGameSetupUp) return;
	Sound(TEXT("messbox\\ok"));
	++Accepts;
	// CL-545: settings that ask more of a nearly full video memory are asked about first; yes saves them.
	if (FString Question; Box.IsValid() && EIVideoMemory::WarnBeforeSaving(Snapshot, Values, Question))
	{
		Drag = Hold = -1;
		++Boxes;
		++VramWarnings;
		const TWeakPtr<SEIOptions> Self = StaticCastSharedRef<SEIOptions>(AsShared());
		Box->Ask(EIText::T(TEXT("Video memory")), Question, false, [Self](bool bYes)
		{
			if (const TSharedPtr<SEIOptions> S = Self.Pin(); S && bYes && S->Finish()) S->CloseAfterNotices();
		});
		return;
	}
	if(Finish())CloseAfterNotices();
}

void SEIOptions::CloseAfterNotices()
{
	const bool bFrames = bRestartNotice, bFiles = bPortableNotice;
	bRestartNotice = bPortableNotice = false;
	if (!(bFrames || bFiles) || !Box.IsValid())
	{
		Close();
		return;
	}
	// Saved already; the panel closes when the player has read it.
	Drag = Hold = -1;
	++Boxes;
	++RestartNotices;
	const TWeakPtr<SEIOptions> Self = StaticCastSharedRef<SEIOptions>(AsShared());
	const auto Read = [Self](bool)
	{
		if (const TSharedPtr<SEIOptions> S = Self.Pin()) S->Close();
	};
	if (bFiles)
	{
		const FString Files = EIText::T(TEXT("Restart the game to move your saves and settings."));
		Box->Ask(EIText::T(TEXT("Keep saves in the game folder")), bFrames ? Files + TEXT("\n") + EIText::T(TEXT("Restart the game to start frame generation.")) : Files, true, Read);
		return;
	}
	Box->Ask(EIText::T(TEXT("Frame generation")), EIText::T(TEXT("Restart the game to start frame generation.")), true, Read);
}

void SEIOptions::Cancel()
{
	if (bGameSetupUp) return;
	++Cancels;
	if (Changed() && Box.IsValid())
	{
		// Remake: unsaved changes are offered first.
		Drag = Hold = -1;
		++Boxes;
		TWeakPtr<SEIOptions> Self = StaticCastSharedRef<SEIOptions>(AsShared());
		// Esc on the question (AUD-3f89202, owner Q-75): only the question goes, the screen and its edits stay
		// (options_panel.gd _ask_unsaved esc_closes); the check saves, the cross drops the edits and closes.
		Box->AskEscCloses(EIText::T(TEXT("Options")), EIText::T(TEXT("Some settings were changed but not applied. Save them?")), false, [Self](bool bYes)
		{
			if (const TSharedPtr<SEIOptions> S = Self.Pin())
			{
				if (bYes)
				{
					if(!S->Finish())return;
					S->CloseAfterNotices();
					return;
				}
				S->Restore();
				S->Close(true);
			}
		}, [Self]
		{
			if (const TSharedPtr<SEIOptions> S = Self.Pin(); S && S->IsUp() && FSlateApplication::IsInitialized())
				FSlateApplication::Get().SetKeyboardFocus(S.ToSharedRef(), EFocusCause::SetDirectly);
		});
		return;
	}
	Sound(TEXT("messbox\\cancel"));
	Restore();
	Close(true);
}

std::map<int, ei::options::Row> SEIOptions::HitRows() const
{
	std::map<int, ei::options::Row> Out;
	for (const TPair<int32, FRow>& P : Rows)
	{
		const auto It = Values.find(TCHAR_TO_UTF8(*P.Value.Name));
		Out[P.Key] = {P.Value.Kind, float(It != Values.end() ? It->second : 0), float(P.Value.Max)};
	}
	return Out;
}

FVector2f SEIOptions::RowPoint(int32 R, bool bControl)
{
	return bControl ? FVector2f(605.0f, ei::options::rowY(R) + 12.0f) : FVector2f(300.0f, ei::options::rowY(R) + 12.0f);
}

FVector2f SEIOptions::GroupPoint(int32 G)
{
	for (int32 I = 0; I < ei::options::TabCount; ++I)
	{
		if (ei::options::TabOrder[I] == G)
		{
			return FVector2f(175.0f, ei::options::rowY(I) + 12.0f);
		}
	}
	return FVector2f(-1.0f, -1.0f);
}

void SEIOptions::ClickAt(const FVector2f& P, bool bDouble, bool bPointer)
{
	if (!bUp || (Box.IsValid() && Box->IsUp()))
	{
		return;
	}
	if (DropRow >= 0)
	{
		// The open list: an entry picks it, a click elsewhere closes the list.
		const ei::dropdown::List L = DropList();
		const int32 I = ei::dropdown::hit(L, P.X, P.Y);
		if (I >= 0) PickDrop(I);
		else if (!L.box.contains(P.X, P.Y)) DropRow = -1;
		return;
	}
	const ei::options::HitAt H = ei::options::hit(P.X, P.Y, HitRows());
	bWaiting = false;  // a click on a row or group stops waiting
	switch (H.what)
	{
	case ei::options::Hit::Ok:
		Accept();
		break;
	case ei::options::Hit::Cancel:
		Cancel();
		break;
	case ei::options::Hit::Group:
		Sound(TEXT("save\\select"));
		ShowGroup(H.index);
		break;
	case ei::options::Hit::Switch:
		Sel = H.index;
		Toggle(H.index, bPointer);
		break;
	case ei::options::Hit::Row:
		if (bDouble && Rows[H.index].Kind == ei::options::RowKind::Keys && Rows[H.index].bApplied)
		{
			// A double click: select.wav, the row waits for a key.
			Sound(TEXT("save\\select"));
			Sel = H.index;
			bWaiting = true;
		}
		else if (Rows[H.index].Kind == ei::options::RowKind::Link || (bDouble && Rows[H.index].Kind != ei::options::RowKind::Keys))
		{
			Sel = H.index;
			Toggle(H.index, bPointer);
		}
		else
		{
			Sound(TEXT("save\\select"));
			Sel = H.index;
		}
		break;
	case ei::options::Hit::Slider:
		Sel = H.index;
		if (H.part == ei::options::SliderPart::Thumb)
		{
			Drag = H.index;
		}
		else if (H.part == ei::options::SliderPart::Left || H.part == ei::options::SliderPart::Right)
		{
			Hold = H.index;
			HoldDir = H.part == ei::options::SliderPart::Left ? -1 : 1;
			HoldAcc = 0.0f;
		}
		break;
	default:
		break;
	}
}

void SEIOptions::Key(const FKey& K)
{
	if (!bUp || (Box.IsValid() && Box->IsUp()))
	{
		return;
	}
	if (bWaiting)
	{
		PressKey(K);
		return;
	}
	if (DropRow >= 0)
	{
		// The open list: Up / Down move, Enter or Space picks, Escape (or another key) closes it.
		const FRow* Row = Rows.Find(DropRow);
		const int32 N = Row ? Row->Choices.Num() : 0;
		if (N > 0 && (K == EKeys::Up || K == EKeys::Down))
		{
			Sound(TEXT("save\\select"));
			DropHover = FMath::Clamp((DropHover < 0 ? ChoiceIndex(*Row) : DropHover) + (K == EKeys::Up ? -1 : 1), 0, N - 1);
			DropFirst = ei::dropdown::keepInView(DropFirst, DropHover, DropList().shown, N);
			return;
		}
		if (N > 0 && (K == EKeys::Enter || K == EKeys::SpaceBar))
		{
			PickDrop(DropHover);
			return;
		}
		DropRow = -1;
		return;
	}
	if (K == EKeys::Enter && Rows.Contains(Sel) && Rows[Sel].Kind == ei::options::RowKind::Keys)
	{
		if (Rows[Sel].bApplied)
		{
			bWaiting = true;  // case 0xd
			Sound(TEXT("messbox\\ok"));
		}
		return;
	}
	if (K == EKeys::Escape)
	{
		if (ParentOf(Group) >= 0)
		{
			// Remake: a section goes back one level.
			for (const TPair<int32, FRow>& P : Rows)
			{
				if (P.Value.To == ParentOf(Group))
				{
					Toggle(P.Key);
					return;
				}
			}
		}
		Cancel();
	}
	else if (K == EKeys::Enter)
	{
		Toggle(Sel, true);
	}
	else if (K == EKeys::PageUp || K == EKeys::PageDown)
	{
		Sound(TEXT("save\\select"));
		int32 Tab = Group;
		while (ParentOf(Tab) >= 0)
		{
			Tab = ParentOf(Tab);
		}
		ShowGroup(ei::options::nextTab(Tab, K == EKeys::PageUp ? -1 : 1));
	}
	else if (K == EKeys::Up || K == EKeys::Down)
	{
		Sound(TEXT("save\\select"));
		Sel = ei::options::nextRow(Sel, K == EKeys::Up ? -1 : 1, HitRows());
	}
	else if ((K == EKeys::Left || K == EKeys::Right) && Rows.Contains(Sel))
	{
		const FRow& Row = Rows[Sel];
		const int32 D = K == EKeys::Left ? -1 : 1;
		const auto It = Values.find(TCHAR_TO_UTF8(*Row.Name));
		const int32 V = It != Values.end() ? It->second : 0;
		if (Row.Kind == ei::options::RowKind::Slider)
		{
			SetValue(Row.Name, FMath::Clamp(V + D, 0, Row.Max));
		}
		// Left and Right step remake choices. Difficulty keeps the original click/Enter switch controls.
		else if (!Row.Choices.IsEmpty() && Row.Name != TEXT("difficulty"))
		{
			Sound(TEXT("messbox\\ok"));
			SetValue(Row.Name, ChoiceValue(Row, ei::options::step(ChoiceIndex(Row), D, Row.Max)));
		}
	}
}

FString SEIOptions::TipAt(const FVector2f& P) const
{
 if(bWaiting && Group==ei::options::PadButtonsGroup)return EIText::T(TEXT("Press a controller button; Menu cancels."));
	const ei::options::HitAt H = ei::options::hit(P.X, P.Y, HitRows());
	switch (H.what)
	{
	case ei::options::Hit::Ok:
		return TipText(TEXT("tip 70100"));
	case ei::options::Hit::Cancel:
		return TipText(TEXT("tip 70101"));
	case ei::options::Hit::Group:
	{
		const TCHAR* Label = nullptr;
		const TCHAR* Help = nullptr;
		if (RemakeGroupTexts(H.index, Label, Help))
		{
			return H.index == ei::options::ScreenGroup ? EIText::T(Label) + TEXT("\n") + EIText::T(Help)
				: EIText::T(TEXT("%s\nThe remake's own settings; not part of the original game.")).Replace(TEXT("%s"), *EIText::T(Label)) + TEXT("\n") + EIText::T(Help);
		}
		return TipText(TEXT("tip option_group_") + Utf(ei::options::groups()[size_t(H.index)]));
	}
	case ei::options::Hit::None:
		return FString();
	default:
		// The watcher can lower another level while this page stays open.
		if (const FRow* Row = Rows.Find(H.index))
		{
			if (Row->Name == TEXT("q_shadows") || Row->Name == TEXT("gfx_hd_textures") || Row->Name == TEXT("auto_vram"))
				if (const FString Vram = EIVideoMemory::HelpLine(Row->Name); !Vram.IsEmpty()) return Row->Tip + TEXT("\n") + Vram;
			return Row->Tip;
		}
		return FString();
	}
}

FVector2f SEIOptions::ToPoints(const FGeometry& G, const FVector2f& Local) const
{
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const FVector2f P = Local * G.Scale;
	return FVector2f(F.toX(P.X), F.toY(P.Y));
}

void SEIOptions::Tick(const FGeometry& G, const double CurrentTime, const float DeltaTime)
{
	SLeafWidget::Tick(G, CurrentTime, DeltaTime);
	if (!bUp)
	{
		return;
	}
	if (Frame.IsValid() && GreyBrush.GetResourceObject() != Frame->Grey.Get())
	{
		GreyBrush.SetResourceObject(Frame->Grey.Get());
	}
	if (Slide < 1.0f)
	{
		Slide = FMath::Min(1.0f, Slide + DeltaTime / 0.5f);
		bHideText = Slide < 1.0f;
	}
	// A held slider arrow: dt x 16 units a second.
	if (Hold >= 0 && Rows.Contains(Hold))
	{
		const FRow& Row = Rows[Hold];
		const int32 Step = ei::options::holdStep(HoldAcc, DeltaTime, HoldDir);
		if (Step != 0)
		{
			const auto It = Values.find(TCHAR_TO_UTF8(*Row.Name));
			SetValue(Row.Name, FMath::Clamp((It != Values.end() ? It->second : 0) + Step, 0, Row.Max));
		}
	}
	// The escMenu signpost's "options" board under the panel.
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	UWorld* W = World.Get();
	AEIPortraits* Stage = W ? AEIPortraits::Get(W) : nullptr;
	UMaterialInstanceDynamic* M = nullptr;
	if (Stage && F.k > 0.0f && !(Box.IsValid() && Box->IsUp()))
	{
		M = Stage->Board(TEXT("options"), TEXT("unmoco1"), TEXT("escmenu00"), TEXT("escmenu00labels"), {TEXT("options"), TEXT("optionslabel")},
			PI * 0.5f, FVector(400.0, ei::options::boardY(Slide), 4.8), F.k);
	}
	BoardMaterial.Reset(M);
	BoardBrush.SetResourceObject(M);
}

int32 SEIOptions::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle&, bool) const
{
 PadBindingDraws.Reset();PadBindingPaintFrame=0;PadBindingTip.Reset();
 GraphicsPaintRows.Reset();GraphicsPaintFrame=0;GraphicsPaintTip.Reset();GraphicsTipBounds=FBox2D(FVector2D::ZeroVector,FVector2D::ZeroVector);
 PathPaintRows.Reset();PathPaintFrame=0;PathPaintTip.Reset();PathTipBounds=FBox2D(FVector2D::ZeroVector,FVector2D::ZeroVector);PathTitleDraw=FGraphicsTextDraw{};
	if (!bUp)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FVector2f Size = G.GetLocalSize() * Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const float K = F.k;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	auto Px = [&](float X, float Y, float W, float H) { return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale)); };
	auto At = [&](float X, float Y, float W, float H) { return Px(F.x(X), F.y(Y), W * K, H * K); };
	if (GreyBrush.GetResourceObject())
	{
		FSlateDrawElement::MakeBox(Out, Layer, Px(0.0f, 0.0f, Size.X, Size.Y), &GreyBrush);
	}
	else
	{
		FSlateDrawElement::MakeBox(Out, Layer, Px(0.0f, 0.0f, Size.X, Size.Y), White, ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.6f));
	}
	if (Box.IsValid() && Box->IsUp())
	{
		return Layer + 1;  // the frozen frame and the box only
	}
	if (BoardBrush.GetResourceObject())
	{
		FSlateDrawElement::MakeBox(Out, Layer + 1, At(0.0f, 0.0f, 800.0f, 600.0f), &BoardBrush, AEIPortraits::SlateEffect);
	}
	// A textured quad turned by Angle about its centre (Interface800.sprite), UVs in 256ths of the flipped sheet.
	auto Sprite = [&](const FSlateBrush& Brush, float Cx, float Cy, float Hw, float Hh, const float* Uv, float Angle, int32 Lr, const FColor& Tint)
	{
		if (!Brush.GetResourceObject())
		{
			return;
		}
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
		const float Ox[4] = {-Hw, Hw, Hw, -Hw}, Oy[4] = {-Hh, -Hh, Hh, Hh};
		const float Us[4] = {Uv[0], Uv[2], Uv[2], Uv[0]}, Vs[4] = {Uv[1], Uv[1], Uv[3], Uv[3]};
		const float C = FMath::Cos(Angle), S = FMath::Sin(Angle);
		TArray<FSlateVertex> V;
		for (int32 I = 0; I < 4; ++I)
		{
			const float X = Cx + Ox[I] * C - Oy[I] * S, Y = Cy + Ox[I] * S + Oy[I] * C;
			V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(X), Abs.Y + F.y(Y)),
				FVector2f(Us[I] / 256.0f, 1.0f - Vs[I] / 256.0f), Tint));
		}
		FSlateDrawElement::MakeCustomVerts(Out, Lr, Handle, V, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
	};
	auto Rect = [&](const FSlateBrush& Brush, const ei::hud::Rect& R, const float* Uv, int32 Lr, const FColor& Tint)
	{
		Sprite(Brush, R.x + R.w * 0.5f, R.y + R.h * 0.5f, R.w * 0.5f, R.h * 0.5f, Uv, 0.0f, Lr, Tint);
	};
	// Interface800.panel: the dark panel and its 5 px frame.
	{
		const ei::hud::Rect& R = ei::options::Panel;
		FSlateDrawElement::MakeBox(Out, Layer + 2, At(R.x, R.y, R.w, R.h), White, ESlateDrawEffect::None, OptPanel);
		if (SaveloadBrush.GetResourceObject())
		{
			const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(SaveloadBrush);
			for (const ei::talk::Quad& Q : ei::talk::frameQuads({R.x - 5.0f, R.y - 5.0f, R.w + 10.0f, R.h + 10.0f}))
			{
				TArray<FSlateVertex> V;
				for (int32 I = 0; I < 4; ++I)
				{
					V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(Q.x[I]), Abs.Y + F.y(Q.y[I])),
						FVector2f(Q.u[I] / 256.0f, 1.0f - Q.v[I] / 256.0f), FColor::White));
				}
				FSlateDrawElement::MakeCustomVerts(Out, Layer + 3, Handle, V, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
			}
		}
	}
	const int32 Font1 = ei::camp::fontPx(1, K), Font2 = ei::camp::fontPx(2, K);
	const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(K));
	// Interface800.text: one line from the rect's top with its shadow; left, centred or cut with "...".
	auto Label = [&](const FString& S, float X, float Y, float W, int32 FontSize, const FLinearColor& Col, bool bCentre, int32 Lr, FGraphicsTextDraw* Recorded=nullptr)
	{
		if (S.IsEmpty() || bHideText)
		{
			return;
		}
		FString T = S;
		const float Wpx = W * K;
		if (!bCentre && OptWidth(T, FontSize) > Wpx)
		{
			while (T.Len() > 1 && OptWidth(T + TEXT("..."), FontSize) > Wpx)
			{
				T.LeftChopInline(1);
			}
			T += TEXT("...");
		}
		const float Tw = OptWidth(T, FontSize);
		const float X0 = bCentre ? F.x(X) + (Wpx - Tw) * 0.5f : F.x(X);
		const float Lh = EIUIFont::LineHeight(FontSize) * 2.0f;
		const FSlateFontInfo Font = EIUIFont::Info(FontSize);
        if(Recorded){
         Recorded->Text=T;Recorded->bElided=T!=S;
         const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
         const FVector2D InkSize=Measure->Measure(T,Font);
         Recorded->Bounds=FBox2D(FVector2D(X0,F.y(Y)),FVector2D(X0,F.y(Y))+InkSize+FVector2D(Shadow,Shadow));
        }
		FSlateDrawElement::MakeText(Out, Lr, Px(X0 + Shadow, F.y(Y) + Shadow, Tw + 8.0f, Lh), T, Font, ESlateDrawEffect::None, EIUIFont::ShadowColor);
		FSlateDrawElement::MakeText(Out, Lr + 1, Px(X0, F.y(Y), Tw + 8.0f, Lh), T, Font, ESlateDrawEffect::None, Col);
	};
 const bool ObservePathTitle=Group==ei::options::PathGroup || Group==0;
 PathTitleSlot=FBox2D(FVector2D(F.x(100),F.y(108)),FVector2D(F.x(700),F.y(136)));
	Label(Title(Group), 100.0f, 110.0f, 600.0f, Font2, OptText, true, Layer + 5,ObservePathTitle?&PathTitleDraw:nullptr);
	// The group buttons: the lit one (the page's, or the one it hangs under) at full colour.
	int32 Tab = Group;
	while (ParentOf(Tab) >= 0)
	{
		Tab = ParentOf(Tab);
	}
	for (int32 I = 0; I < ei::options::TabCount; ++I)
	{
		const int32 Gi = ei::options::TabOrder[I];
		const float Y = ei::options::rowY(I);
		const bool bCur = Gi == Tab;
		Rect(SaveloadBrush, {110.0f, Y + 2.0f, 130.0f, 19.0f}, ei::options::GroupUv, Layer + 4, bCur ? FColor::White : FColor(128, 128, 128));
		// group_font_px: smaller until the label fits 122 points.
		const FString L = Title(Gi);
		int32 Fs = Font1;
		while (Fs > 6 && OptWidth(L, Fs) > 122.0f * K)
		{
			--Fs;
		}
		Label(L, 110.0f, Y + 4.0f, 130.0f, Fs, bCur ? OptText : OptGrey, true, Layer + 5);
	}
	if (Sel >= 0)
	{
		FSlateDrawElement::MakeBox(Out, Layer + 4, At(250.0f, ei::options::rowY(Sel), 442.0f, 24.0f), White, ESlateDrawEffect::None, OptBar);
	}
 if(Group==ei::options::PadButtonsGroup && !bHideText)PadBindingPaintFrame=GFrameCounter;
	for (const TPair<int32, FRow>& P : Rows)
	{
		const FRow& Row = P.Value;
		const float Y = ei::options::rowY(P.Key);
		const bool bText = Row.Kind == ei::options::RowKind::Link || Row.bApplied;
		// A waiting key row: its label and keys in red (COLORREF 0xff).
		const FLinearColor Col = bWaiting && P.Key == Sel && Row.Kind == ei::options::RowKind::Keys ? FLinearColor(1.0f, 0.0f, 0.0f) : bText ? OptText : OptGrey;
        const bool ObserveGraphics=EIGraphicsSettings::IsOption(Row.Name) && !bHideText;
        FGraphicsRowDraw GraphicsDraw;
        const bool ObservePath=!bHideText && (Row.Name==TEXT("rt_shadows") || Row.Name==TEXT("lighting") || Row.Name==TEXT("pt_screen") || Row.Name==TEXT("lighting_mode"));
        FPathRowDraw PathDraw;
        if(ObservePath){PathDraw.Choices=Row.Choices;PathDraw.Name=Row.Name;PathDraw.Help=Row.Tip;PathDraw.bApplied=Row.bApplied;PathDraw.bLink=Row.Kind==ei::options::RowKind::Link;const auto Found=Values.find(Row.Name==TEXT("lighting")?std::string("pt_mode"):std::string(TCHAR_TO_UTF8(*Row.Name)));PathDraw.PendingValue=Found==Values.end()?0:Found->second;PathDraw.ChoiceIndex=ChoiceIndex(Row);PathDraw.LabelSlot=FBox2D(FVector2D(F.x(260),F.y(Y+2)),FVector2D(F.x(PathDraw.bLink?690:520),F.y(Y+24)));PathDraw.ValueSlot=FBox2D(FVector2D(F.x(530),F.y(Y+2)),FVector2D(F.x(690),F.y(Y+24)));}

        if(ObserveGraphics){GraphicsDraw.Name=Row.Name;GraphicsDraw.Help=Row.Tip;GraphicsDraw.bApplied=Row.bApplied;GraphicsDraw.PendingValue=Values.at(TCHAR_TO_UTF8(*Row.Name));GraphicsDraw.ChoiceIndex=ChoiceIndex(Row);GraphicsDraw.LabelSlot=FBox2D(FVector2D(F.x(260),F.y(Y+2)),FVector2D(F.x(520),F.y(Y+24)));GraphicsDraw.ValueSlot=FBox2D(FVector2D(F.x(530),F.y(Y+2)),FVector2D(F.x(690),F.y(Y+24)));}
		const bool bLimited = Group == 0 && !EIVideoMemory::LimitValue(Row.Name).IsEmpty();
		Label(bLimited ? Row.Label + TEXT(" *") : Row.Label, 260.0f, Y + 4.0f, Row.Kind == ei::options::RowKind::Link ? 430.0f : 260.0f, Font1, Col, false, Layer + 5,ObserveGraphics?&GraphicsDraw.Label:ObservePath?&PathDraw.Label:nullptr);
		const auto It = Values.find(TCHAR_TO_UTF8(*Row.Name));
		const float V = It != Values.end() ? float(It->second) : 0.0f;
		// Original look: the original's checkbox and On / Off (options_panel.gd).
		if (Row.Name == TEXT("original_look") && !bHideText)
		{
			static const float CheckOn[4] = {186.0f, 55.0f, 207.0f, 76.0f};
			static const float CheckOff[4] = {209.0f, 55.0f, 230.0f, 76.0f};
			const bool bLook = OriginalLookOn();
			Rect(SaveloadBrush, ei::hud::Rect{530.0f, Y + 1.5f, 21.0f, 21.0f}, bLook ? CheckOn : CheckOff, Layer + 5, FColor::White);
			Label(EIText::T(bLook ? TEXT("On") : TEXT("Off")), 558.0f, Y + 4.0f, 132.0f, Font1, OptText, false, Layer + 5);
		}
		if (Row.Kind == ei::options::RowKind::Slider && ScrollBrush.GetResourceObject() && !bHideText)
		{
			// Interface800.hslider: the upright bar's sprites turned by pi / 2.
			const ei::hud::Rect R = ei::options::sliderRect(P.Key);
			const float X0 = R.x, X1 = R.x + R.w, Y1 = R.y + R.h, Len = X1 - X0 - 8.0f, A = PI * 0.5f;
			const float Track[4] = {8, 4, 32, 252}, Left[4] = {40, 128, 80, 176}, Right[4] = {40, 176, 80, 128}, Thumb[4] = {40, 8, 80, 120};
			Sprite(ScrollBrush, (X0 + X1) * 0.5f, Y1 - 5.0f, 3.0f, Len * 0.5f, Track, A, Layer + 5, FColor::White);
			Sprite(ScrollBrush, X0 + 6.0f, Y1 - 5.0f, 5.0f, 6.0f, Left, A, Layer + 6, FColor::White);
			Sprite(ScrollBrush, X1 - 6.0f, Y1 - 5.0f, 5.0f, 6.0f, Right, A, Layer + 6, FColor::White);
			Sprite(ScrollBrush, ei::options::sliderX(R, V, float(Row.Max)), R.y + 5.0f, 5.0f, 14.0f, Thumb, A, Layer + 7, FColor::White);
		}
		else if (Row.Kind == ei::options::RowKind::Switch && DropShown(Row) && !bHideText)
		{
			// More than three entries: a box with the value and a down arrow; a click opens the list.
			const bool bOpen = DropRow == P.Key;
			FSlateDrawElement::MakeBox(Out, Layer + 4, At(528.0f, Y + 3.0f, 164.0f, 18.0f), White, ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, bOpen ? 0.65f : 0.4f));
			const FLinearColor Edge = bOpen || P.Key == Sel ? OptText : OptGrey;
			for (const FVector4f& E : {FVector4f(528, Y + 3, 164, 1), FVector4f(528, Y + 20, 164, 1), FVector4f(528, Y + 3, 1, 18), FVector4f(691, Y + 3, 1, 18)})
				FSlateDrawElement::MakeBox(Out, Layer + 5, At(E.X, E.Y, E.Z, E.W), White, ESlateDrawEffect::None, Edge);
			static const float Down[4] = {40.0f, 128.0f, 80.0f, 176.0f};
			Sprite(ScrollBrush, 682.0f, Y + 12.0f, 5.0f, 6.0f, Down, 0.0f, Layer + 6, FColor::White);
			const FString ValueText = SwitchText(Row);
			int32 ValueFont = Font1;
			if (Row.Name == TEXT("lighting"))
			{
				// Keep the identifying PT suffix visible beside the dropdown arrow.
				while (ValueFont > 6 && OptWidth(ValueText, ValueFont) > 144.0f * K)
				{
					--ValueFont;
				}
			}
			Label(ValueText, 532.0f, Y + 4.0f, 144.0f, ValueFont, Col, false, Layer + 5,ObserveGraphics?&GraphicsDraw.Value:ObservePath?&PathDraw.Value:nullptr);
		}
		else if (Row.Kind == ei::options::RowKind::Switch)
		{
			Label(SwitchText(Row), 530.0f, Y + 4.0f, 160.0f, Font1, Col, false, Layer + 5,ObserveGraphics?&GraphicsDraw.Value:ObservePath?&PathDraw.Value:nullptr);
		}
		else if (Row.Kind == ei::options::RowKind::Keys)
		{
            if(Group==ei::options::PadButtonsGroup && !bHideText){
             FPadBindingDraw D;D.Action=Row.Name;D.Primary=UTF8_TO_TCHAR(ei::pad::buttonOf(PadKeys,TCHAR_TO_UTF8(*Row.Name)).c_str());D.Token=D.Painted=Row.Keys;D.Help=Row.Tip;
             D.Slot=FBox2D(FVector2D(F.x(530),F.y(Y+2)),FVector2D(F.x(690),F.y(Y+24)));
             D.Centre=FVector2D(F.x(539),F.y(Y+12));D.Radius=7*K;D.Thickness=2*K;
             // OptionsPanel._draw_pad_buttons: each button's picture, 20 x 20 from x 530, 24 apart.
             const auto PadFamily=UEIGamepadSubsystem::FamilyFor(World.Get(),Values.count("pad_glyphs")?Values.at("pad_glyphs"):0);
             const auto PadShown=ei::pad::bindingPresentation(PadKeys,TCHAR_TO_UTF8(*Row.Name),PadFamily);
             std::vector<std::string> PadButtons;if(!PadShown.primary.empty())PadButtons.push_back(PadShown.primary);for(const auto& Other:PadShown.secondary)if(PadFamily=="ps" || (Other!="TOUCHPAD" && Other!="SHARE"))PadButtons.push_back(Other);
             float PadX=530;bool bPictures=!PadButtons.empty();
             for(const auto& Button:PadButtons)bPictures=bPictures && EIGamepadGlyph::Picture(Button,PadFamily)!=nullptr;
             D.bPictures=bPictures;
             if(bPictures)
             {
              D.Ink=FBox2D(FVector2D(F.x(530),F.y(Y+2)),FVector2D(F.x(530+24.f*PadButtons.size()-4),F.y(Y+22)));
              for(const auto& Button:PadButtons)
              {
               FSlateBrush& Brush=PadGlyphBrushes.FindOrAdd(UTF8_TO_TCHAR(Button.c_str()));
               Brush=FSlateBrush();Brush.SetResourceObject(EIGamepadGlyph::Picture(Button,PadFamily));Brush.ImageSize=FVector2D(20,20);
               FSlateDrawElement::MakeBox(Out,Layer+6,Px(F.x(PadX),F.y(Y+2),20*K,20*K),&Brush);
               if(EIUiState::Recording())EIUiState::WidgetPicture(EIGamepadGlyph::PictureName(Button,PadFamily),F.x(PadX),F.y(Y+2),20*K,20*K,Layer+60);
               PadX+=24;
              }
             }
             else D.bVector=EIGamepadGlyph::DrawFace(Out,G,Layer+6,Row.Keys,D.Centre,D.Radius,D.Thickness,Col);
             if(bPictures){}
             else if(D.bVector){const double R=D.Radius+D.Thickness*.5;D.Ink=FBox2D(D.Centre-FVector2D(R,R),D.Centre+FVector2D(R,R));}
             else {
              const FSlateFontInfo Font=EIUIFont::Info(Font1);const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
              if(Measure->Measure(D.Painted,Font).X>160*K){D.bElided=true;while(D.Painted.Len()>1 && Measure->Measure(D.Painted+TEXT("..."),Font).X>160*K)D.Painted.LeftChopInline(1);D.Painted+=TEXT("...");}
              const FVector2D TextAt(F.x(530),F.y(Y+4)),Extent=Measure->Measure(D.Painted,Font);D.Ink=FBox2D(TextAt,TextAt+Extent+FVector2D(Shadow,Shadow));
              FSlateDrawElement::MakeText(Out,Layer+5,Px(float(TextAt.X)+Shadow,float(TextAt.Y)+Shadow,float(Extent.X)+8,float(Extent.Y)),D.Painted,Font,ESlateDrawEffect::None,EIUIFont::ShadowColor);
              FSlateDrawElement::MakeText(Out,Layer+6,Px(float(TextAt.X),float(TextAt.Y),float(Extent.X)+8,float(Extent.Y)),D.Painted,Font,ESlateDrawEffect::None,Col);
             }
             PadBindingDraws.Add(D);
            }else Label(Row.Keys, 530.0f, Y + 4.0f, 160.0f, Font1, Col, false, Layer + 5);
		}
		else if (Row.Kind == ei::options::RowKind::Link && Row.Name == TEXT("pad_buttons") && !bHideText)
		{
			// The controller's state, grey, beside "Buttons…".
			Label(Row.Keys, 470.0f, Y + 4.0f, 225.0f, Font1, OptGrey, false, Layer + 5);
		}
        if(ObserveGraphics){GraphicsPaintRows.Add(GraphicsDraw);GraphicsPaintFrame=GFrameCounter;}
        if(ObservePath){PathPaintRows.Add(PathDraw);PathPaintFrame=GFrameCounter;}
	}
	// GH-345. Keep the saved choices in the controls. Show the live caps as read-only values.
	if (Group == ei::options::AdvancedGroup && !bHideText)
	{
		int32 Line = 7;
		for (const TCHAR* Name : {TEXT("q_shadows"), TEXT("gfx_hd_textures")})
		{
			const FString Limit = EIVideoMemory::LimitValue(Name);
			if (Limit.IsEmpty()) continue;
			const float Y = ei::options::rowY(Line++) + 4.0f;
			Label(EIVideoMemory::LimitLabel(Name), 260.0f, Y, 260.0f, Font1, OptText, false, Layer + 5);
			Label(Limit, 530.0f, Y, 160.0f, Font1, OptText, false, Layer + 5);
		}
	}
	Rect(SaveloadBrush, ei::options::OkRect, ei::options::OkUv, Layer + 6, FColor::White);
	Rect(SaveloadBrush, ei::options::CancelRect, ei::options::CancelUv, Layer + 6, FColor::White);
	// The hovered control's tip (GameData.TipLayer): its lines wrapped at 300 points, inside the frame.
	const FString Tip = bHideText || DropRow >= 0 ? FString() : TipAt(Pointer);  // no tip over an open dropdown
 if(Group==ei::options::PadButtonsGroup)PadBindingTip=Tip;
 if(Group==ei::options::LightingGroup || Group==ei::options::EffectsGroup || Group==ei::options::TerrainGroup || Group==ei::options::WorldGroup || Group==ei::options::WaterGroup)GraphicsPaintTip=Tip;
 if(Group==ei::options::PathGroup || Group==0)PathPaintTip=Tip;
	if (!Tip.IsEmpty())
	{
		TArray<FString> Lines;
		TArray<FString> Paras;
		Tip.ParseIntoArray(Paras, TEXT("\n"), false);
		for (const FString& Para : Paras)
		{
			TArray<FString> Words;
			Para.ParseIntoArray(Words, TEXT(" "), true);
			FString Line;
			for (const FString& Wd : Words)
			{
				const FString Next = Line.IsEmpty() ? Wd : Line + TEXT(" ") + Wd;
				if (!Line.IsEmpty() && OptWidth(Next, Font1) > 300.0f * K)
				{
					Lines.Add(Line);
					Line = Wd;
				}
				else
				{
					Line = Next;
				}
			}
			Lines.Add(Line);
		}
		float Tw = 0.0f;
		for (const FString& L : Lines)
		{
			Tw = FMath::Max(Tw, OptWidth(L, Font1) / K);
		}
		const float Lh = EIUIFont::LineHeight(Font1) / K;
		const float Th = Lh * float(Lines.Num());
		const float X = FMath::Clamp(Pointer.X + 12.0f, 4.0f, 796.0f - Tw);
		const float Y = Pointer.Y + 20.0f + Th > 596.0f ? FMath::Max(4.0f, Pointer.Y - 8.0f - Th) : Pointer.Y + 20.0f;
        if(Group==ei::options::LightingGroup || Group==ei::options::EffectsGroup || Group==ei::options::TerrainGroup || Group==ei::options::WorldGroup || Group==ei::options::WaterGroup)GraphicsTipBounds=FBox2D(FVector2D(F.x(X-4.0f),F.y(Y-2.0f)),FVector2D(F.x(X+Tw+4.0f),F.y(Y+Th+2.0f)));
        if(Group==ei::options::PathGroup || Group==0)PathTipBounds=FBox2D(FVector2D(F.x(X-4.0f),F.y(Y-2.0f)),FVector2D(F.x(X+Tw+4.0f),F.y(Y+Th+2.0f)));
		FSlateDrawElement::MakeBox(Out, Layer + 8, At(X - 4.0f, Y - 2.0f, Tw + 8.0f, Th + 4.0f), White, ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.95f));
		const FSlateFontInfo Font = EIUIFont::Info(Font1);
		for (int32 I = 0; I < Lines.Num(); ++I)
		{
			FSlateDrawElement::MakeText(Out, Layer + 9, At(X, Y + Lh * float(I), Tw + 8.0f, Lh * 2.0f), Lines[I], Font, ESlateDrawEffect::None, EIUIFont::TextColor);
		}
	}
	if (const FRow* Open = Rows.Find(DropRow); Open && !bHideText)
	{
		// The open dropdown, over the rows and the tip.
		const ei::dropdown::List L = DropList();
		const int32 Now = ChoiceIndex(*Open);
		FSlateDrawElement::MakeBox(Out, Layer + 10, At(L.box.x, L.box.y, L.box.w, L.box.h), White, ESlateDrawEffect::None, FLinearColor(0.03f, 0.025f, 0.02f, 0.97f));
		for (const FVector4f& E : {FVector4f(L.box.x, L.box.y, L.box.w, 1), FVector4f(L.box.x, L.box.y + L.box.h - 1, L.box.w, 1),
			FVector4f(L.box.x, L.box.y, 1, L.box.h), FVector4f(L.box.x + L.box.w - 1, L.box.y, 1, L.box.h)})
			FSlateDrawElement::MakeBox(Out, Layer + 11, At(E.X, E.Y, E.Z, E.W), White, ESlateDrawEffect::None, OptText);
		const float TextW = L.box.w - (L.scrolls() ? 18.0f : 10.0f);
		for (int32 I = L.first; I < FMath::Min(L.count, L.first + L.shown); ++I)
		{
			const ei::dropdown::Box E = L.row(I);
			if (I == DropHover) FSlateDrawElement::MakeBox(Out, Layer + 11, At(E.x, E.y, E.w, E.h), White, ESlateDrawEffect::None, OptBar);
			Label(Open->Choices[I], E.x + 4.0f, E.y + 2.0f, TextW, Font1, I == DropHover ? FLinearColor::White : I == Now ? FLinearColor(FColor(0xff, 0xb0, 0x40)) : OptText, false, Layer + 12);
		}
		if (L.scrolls())
		{
			// Where the shown part sits in the whole list.
			const float Th = FMath::Max(12.0f, (L.box.h - 4.0f) * float(L.shown) / float(L.count));
			const float Ty = L.box.y + 2.0f + (L.box.h - 4.0f - Th) * float(L.first) / float(L.count - L.shown);
			FSlateDrawElement::MakeBox(Out, Layer + 12, At(L.box.x + L.box.w - 8.0f, Ty, 5.0f, Th), White, ESlateDrawEffect::None, OptGrey);
		}
		return Layer + 12;
	}
	return Layer + 9;
}

FReply SEIOptions::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	if (E.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		ClickAt(ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition())), false, true);
	}
	return FReply::Handled();
}

FReply SEIOptions::OnMouseButtonDoubleClick(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	if (E.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const FVector2f P = ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition()));
		if (DropRow < 0 && ei::options::hit(P.X, P.Y, HitRows()).what == ei::options::Hit::Row)
		{
			ClickAt(P, true, true);
		}
	}
	return FReply::Handled();
}

FReply SEIOptions::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
	Drag = Hold = -1;
	return bUp ? FReply::Handled() : FReply::Unhandled();
}

FReply SEIOptions::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	Pointer = ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition()));
	if (DropRow >= 0)
	{
		const int32 I = ei::dropdown::hit(DropList(), Pointer.X, Pointer.Y);
		if (I >= 0) DropHover = I;
	}
	if (Drag >= 0 && Rows.Contains(Drag))
	{
		const FRow& Row = Rows[Drag];
		const int32 V = ei::options::sliderValue(ei::options::sliderRect(Drag), float(Row.Max), Pointer.X);
		const auto It = Values.find(TCHAR_TO_UTF8(*Row.Name));
		if (It == Values.end() || It->second != V)
		{
			SetValue(Row.Name, V);
		}
	}
	return FReply::Handled();
}

FReply SEIOptions::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	Key(E.GetKey());
	return FReply::Handled();
}

void EIOptionsRuleTexts(const FString& Name,FString& Label,FString& Help,TArray<FString>& Choices)
{
 if(GameplayTexts(Name,Label,Help,Choices))return;
 const TCHAR* L=nullptr;const TCHAR* H=nullptr;
 if(ScreenTexts(Name,L,H)){Label=EIText::T(L);Help=EIText::T(H);Choices={EIText::T(TEXT("Off")),EIText::T(TEXT("On"))};return;}
 Label=EIText::T(TEXT("Difficulty"));Help=EIText::T(TEXT("The standard challenge, with the original combat balance."));
 Choices={EIText::T(TEXT("Normal")),EIText::T(TEXT("Easy"))};
}
