#pragma once
// The Options screen (ui/options_panel.gd OptionsPanel; game_data.gd OPTIONS,
// OPTION_GROUPS; keymap.gd ACTIONS; interface800.gd hslider): its table of
// options and key actions, the 800 x 600 layout, hits, the horizontal slider
// and the player's options file. Header only.
#include "EIFormats_hud.h"
#include "EIFormats_graphics_options.h"
#include "EIFormats_path_presets.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace ei {
namespace options {

enum Reconstruction { ReconstructionOff, ReconstructionOn, ReconstructionAutomatic };
// UPS-4609869: only a preference that can turn Ray Reconstruction on needs its support; Off is always allowed.
inline bool reconstructionNeedsSupport(int preference) { return preference != ReconstructionOff; }

inline bool reconstruct(int preference, int quality, bool supported, bool pathTracing) {
	return quality > 0 && supported &&
		(preference == ReconstructionOn || (preference == ReconstructionAutomatic && pathTracing));
}

// GameData.OPTION_GROUPS (the index is the group): the original's 11
// ("video" .. "windows"), then the remake's.
inline const std::vector<std::string>& groups() {
	static const std::vector<std::string> g = {"video", "sound", "sens", "game", "select", "actions", "camera", "items",
		"spells", "cshots", "windows", "remake", "screen", "r_world", "r_lighting", "r_effects", "r_camera", "r_interface",
		"r_game", "r_coop", "gamepad", "gamepad_buttons", "r_terrain", "r_water", "direct_view", "direct_keys", "direct_pad"};
	return g;
}
constexpr int WorldGroup = 13, LightingGroup = 14, EffectsGroup = 15, TerrainGroup = 22, WaterGroup = 23;
constexpr int PathGroup = 28;
// The port's own menu (owner, 2026-11-13: fewer rows, one place for each thing; the original's eleven pages are not
// kept). HiddenGroup holds the keys that have no row any more: their stored values still apply (an options file, a
// test switch), a follower's value comes from its lead row (followers below). AdvancedGroup is the page of links to
// the look's leaf sections, under Graphics.
constexpr int HiddenGroup = 30, AdvancedGroup = 31;
// The remake's page of FSR rows: none of them stands there now (merged below), and nothing opens it.
constexpr int FsrGroup = 29;
// Display's merged rows (namespace merged): the method, its quality, frame generation. Graphics' own
// merged row: the lighting ladder, over the quality the lighting uses.
constexpr int MethodRow = 2, QualityRow = 3, FramesRow = 4;
constexpr int LightingRow = 2, PathLinkRow = 3;
constexpr int CoopGroup = 19;
constexpr int DirectKeysGroup = 25;
constexpr int RemakeGroup = 11, ScreenGroup = 12, CameraGroup = 16, InterfaceGroup = 17, GameplayGroup = 18, DirectGroup = 24, GamepadGroup = 20, PadButtonsGroup = 21, DirectPadGroup = 26;
// The group buttons top to bottom: Display, Graphics, Sound, Camera, Controls, Gamepad, Interface, Gameplay,
// Multiplayer, System. (The remake's OptionsPanel.TAB_ORDER has the original's eleven, Screen and Remake.)
constexpr int TabCount = 10;
constexpr int TabOrder[TabCount] = {ScreenGroup, 0, 1, CameraGroup, 2, GamepadGroup, InterfaceGroup, GameplayGroup, CoopGroup, RemakeGroup};
// The look's leaf sections (the "Original look" row stands on them).
constexpr bool isGraphicsLink(int group) {return group == WorldGroup || group == TerrainGroup || group == LightingGroup || group == WaterGroup || group == EffectsGroup;}
constexpr int BackRow = 13, Rows = 14;
// A page's link rows: the page, the row, the page it opens. Graphics opens the lighting page and the advanced
// sections; Controls the key pages; Gamepad its buttons.
struct PageLink {
	int page, row, to;
};
constexpr PageLink Links[] = {{0, 12, PathGroup}, {0, 13, AdvancedGroup},
	{AdvancedGroup, 0, WorldGroup}, {AdvancedGroup, 1, TerrainGroup}, {AdvancedGroup, 2, LightingGroup}, {AdvancedGroup, 3, WaterGroup}, {AdvancedGroup, 4, EffectsGroup},
	{2, 4, 3}, {2, 5, 4}, {2, 6, 5}, {2, 7, 6}, {2, 8, 7}, {2, 9, 8}, {2, 10, 9}, {2, 11, 10}, {2, 12, DirectKeysGroup},
	{GamepadGroup, 12, PadButtonsGroup}};
// A page's parent: its « row (13) and Esc lead back there; a tab has none.
inline int parent(int group) {
	for (const PageLink& l : Links)
		if (l.to == group) return l.page;
	return -1;
}
// The way to a page: its tab's button, then the link row of each page on the way down.
inline int tabOf(int group) {
	int at = group;
	for (int guard = 0; parent(at) >= 0 && guard < 4; ++guard) at = parent(at);
	return at;
}
inline std::vector<PageLink> route(int group) {
	std::vector<PageLink> steps;
	int at = group;
	for (int guard = 0; parent(at) >= 0 && guard < 4; ++guard)
		for (const PageLink& l : Links)
			if (l.to == at) {
				steps.insert(steps.begin(), l);
				at = l.page;
				break;
			}
	return steps;
}
// The window the display_mode option asks for (0 windowed, 1 fullscreen, 2 borderless). DLSS frame generation never
// runs in exclusive fullscreen: Windows turns that swap chain windowed on Alt+Tab before the game hears of it, and
// Streamline's asynchronous present then fails with DXGI_ERROR_INVALID_CALL (CL-163). Fullscreen is borderless then.
inline int windowMode(int displayMode, bool dlssFrameGeneration) { return displayMode == 1 && dlssFrameGeneration ? 2 : displayMode; }
// UPS-db36c3c: the frame generation that holds Fullscreen borderless: the stored choice where DLSS-G can run here (this
// build, GPU, driver and a DLSS mode), or generation that already ran this session (CL-163: the window stays
// borderless until the next launch). Before, the stored choice alone did, on any GPU and in a build without DLSS-G.
inline bool holdsBorderless(int frameGeneration, bool canGenerate, bool generatedThisSession) {
	return (frameGeneration > 0 && canGenerate) || generatedThisSession;
}

// One row for what several keys did: when the lead row changes, its followers take the same value. (Mouse
// sensitivity for every view, one pair of inverts, one camera speed, one stick dead zone, one aim sensitivity.)
inline std::vector<std::string> followers(const std::string& lead) {
	if (lead == "power_mouse") return {"power_mouse_y", "direct_mouse_first", "direct_mouse_third"};
	if (lead == "camera_reverse_x") return {"direct_invert_x", "direct_pad_invert_x"};
	if (lead == "camera_reverse_y") return {"direct_invert_y", "direct_pad_invert_y"};
	if (lead == "cam_pan_speed") return {"cam_rotate_speed", "cam_zoom_speed"};
	if (lead == "pad_deadzone") return {"direct_pad_deadzone"};
	if (lead == "direct_pad_x") return {"direct_pad_y"};
	return {};
}

// GameData.OPTIONS: name, 0 slider / 1 switch, max (sliders 0..max; switches
// that many choices), group, row, default. The original's rows, then the
// remake's the port applies (Screen; Interface; Gameplay).
struct Option {
	const char* name;
	int kind, max, group, row, def;
};
inline const std::vector<Option>& table() {
	// scroll_border and rubber_select start at the original CD 1.06 installer's CAMERABORDERSCROLLAREA 1 and
	// CAMERAFRAMESELECTIONSENSETIVEAREA 30 (x10 px) instead of game.exe's 5 and 20 (CL-259, GitHub #285, owner Q-17).
	static const std::vector<Option> t = {
		{"volume_sfx", 0, 100, 1, 0, 100}, {"volume_stream", 0, 100, 1, 1, 100},
		{"volume_voice", 0, 100, 1, 2, 100}, {"power_kbd", 0, 100, HiddenGroup, 7, 23},
		{"power_mouse", 0, 100, 2, 0, 50}, {"scroll_border", 0, 10, 2, 3, 1},
		{"power_mouse_y", 0, 100, HiddenGroup, 8, 50}, {"rubber_select", 0, 10, HiddenGroup, 9, 3},
		{"marks", 1, 2, HiddenGroup, 0, 1}, {"footprints", 1, 2, HiddenGroup, 1, 1},
		{"select_type", 1, 2, InterfaceGroup, 6, 0}, {"show_path", 1, 2, HiddenGroup, 3, 1},
		{"brightness", 0, 100, 12, 9, 50}, {"contrast", 0, 100, 12, 10, 50},
		{"gamma", 0, 100, 12, 11, 50}, {"show_flying_hp", 1, 2, InterfaceGroup, 1, 1},
		{"show_tutorial", 1, 2, InterfaceGroup, 4, 1}, {"autosave", 1, 2, GameplayGroup, 1, 1},
		{"tooltip_time", 0, 20, HiddenGroup, 10, 2}, {"switch_filters", 1, 2, HiddenGroup, 11, 1},
		{"camera_reverse_x", 1, 2, 2, 1, 0}, {"camera_reverse_y", 1, 2, 2, 2, 0},
		{"reverse_stereo", 1, 2, HiddenGroup, 5, 0}, {"difficulty", 1, 2, GameplayGroup, 0, 0},
		{"cave_echo", 1, 2, HiddenGroup, 6, 1},
		{"display_mode", 1, 3, 12, 0, 2}, {"resolution", 1, 1, 12, 1, 0}, {"render_scale", 1, 8, HiddenGroup, 43, 4},
		{"lighting_mode", 1, 4, PathGroup, 1, 0},
		{"rtx_upscaling", 1, 6, HiddenGroup, 45, 0}, {"pt_ray_reconstruction", 1, 3, PathGroup, 2, ReconstructionAutomatic},
		{"fps_limit", 1, 8, 12, 5, 0}, {"vsync", 1, 2, 12, 6, 1},
		{"show_fps", 1, 2, 12, 7, 0},
		{"character_buff_icons", 1, 2, 17, 2, 1},
		{"enemy_hp_bars", 1, 3, 17, 0, 2},
		{"sp_full_xp", 1, 3, 18, 4, 0}, {"revive", 1, 2, 18, 5, 1}, {"sp_death_notice", 1, 2, HiddenGroup, 26, 1},
		{"merc_travel", 1, 2, 18, 6, 0}, {"armor_formula", 1, 2, 18, 10, 0},
		{"aim_press_once", 1, 2, 9, 6, 1}, {"path_through", 1, 2, HiddenGroup, 17, 0}, {"start_zones", 1, 2, 18, 3, 1},
		{"smile_faces", 1, 2, HiddenGroup, 16, 1}, {"free_run", 1, 2, 18, 8, 0}, {"stamina_regen", 1, 2, 18, 9, 0},
		{"direct_fov_first", 1, 13, CameraGroup, 6, 5}, {"direct_fov_third", 1, 13, CameraGroup, 7, 3},
		{"direct_mouse_first", 0, 100, HiddenGroup, 33, 50}, {"direct_mouse_third", 0, 100, HiddenGroup, 34, 50},
		{"direct_invert_x", 1, 2, HiddenGroup, 35, 0}, {"direct_invert_y", 1, 2, HiddenGroup, 36, 0},
		{"direct_hints", 1, 3, InterfaceGroup, 5, 1}, {"cursor_size", 1, 4, InterfaceGroup, 3, 0},
		{"pad_enabled", 1, 2, 20, 0, 1},
		{"pad_rumble", 0, 100, 20, 1, 70},
		{"pad_deadzone", 0, 40, 20, 2, 13},
		{"pad_cursor_speed", 0, 100, 20, 3, 50},
		{"pad_target_radius", 0, 26, HiddenGroup, 31, 6},
		{"pad_wheel_pause", 1, 2, 20, 8, 1},
		{"pad_glyphs", 1, 5, 20, 6, 0},
		{"pad_swap_sticks", 1, 2, 20, 7, 0}, {"pad_light", 1, 2, HiddenGroup, 32, 1}, {"pad_gyro", 1, 2, 20, 9, 0}, {"pad_gyro_sensitivity", 0, 100, 20, 10, 50},
		{"direct_pad_x", 0, 100, GamepadGroup, 4, 50},
		{"direct_pad_y", 0, 100, HiddenGroup, 39, 50},
		{"direct_pad_deadzone", 0, 40, HiddenGroup, 40, 13},
		{"direct_pad_curve", 1, 3, GamepadGroup, 5, 1},
		{"direct_pad_invert_x", 1, 2, HiddenGroup, 41, 0},
		{"direct_pad_invert_y", 1, 2, HiddenGroup, 42, 0},
        {"gfx_clouds", 1, 4, EffectsGroup, 0, 0},
        {"gfx_ssao", 1, 2, LightingGroup, 4, 1},
        {"gfx_contact_shadows", 1, 2, LightingGroup, 5, 1},
        {"pt_mode", 1, 4, HiddenGroup, 50, 0},
        // CL-571 (owner 2026-12-03): the remake's ground cover (gfx_biome_cover: flowers, tufts, litter, stones and
        // the snow mounds) is gone; an older file's line is skipped as any unknown row.
        {"gfx_grass", 1, 2, TerrainGroup, 0, 1},
        {"gfx_vegetation_interaction", 1, 2, TerrainGroup, 1, 0},
		{"auto_exit", 1, 2, GameplayGroup, 7, 0},
		{"spell_double_tap_self", 1, 2, HiddenGroup, 23, 1},
		{"cam_follow", 1, 2, CameraGroup, 3, 1},
		{"cam_pan_speed", 0, 100, CameraGroup, 5, 50}, {"cam_rotate_speed", 0, 100, HiddenGroup, 13, 50},
		{"cam_zoom_speed", 0, 100, HiddenGroup, 14, 50},
		{"mechanism_motion", 1, 2, HiddenGroup, 27, 0},
		{"camera_style", 1, 2, CameraGroup, 0, 1}, {"cam_see_through", 1, 2, CameraGroup, 4, 1},
		{"village_start_view", 1, 2, HiddenGroup, 15, 0}, {"cam_wasd", 1, 2, CameraGroup, 1, 1},
		{"control_mode", 1, 4, CameraGroup, 2, 0}, {"character_light", 1, 3, CameraGroup, 8, 0},
		{"direct_first_person_actions", 1, 2, HiddenGroup, 37, 1}, {"selection_glow", 1, 3, HiddenGroup, 38, 0},
		{"confine_mouse", 1, 2, ScreenGroup, 8, 1}, {"item_icon_fit", 1, 2, HiddenGroup, 19, 1}, {"ui_active_buttons", 1, 2, HiddenGroup, 20, 1},
		{"skill_reset_button", 1, 2, HiddenGroup, 21, 1}, {"original_rune_layout", 1, 2, HiddenGroup, 22, 1},
		{"hide_remake_hints", 1, 2, HiddenGroup, 24, 0}, {"show_player_status", 1, 2, HiddenGroup, 25, 1},
		{"unit_fog", 1, 2, GameplayGroup, 2, 1},
		{"esc_menu_rise", 1, 2, HiddenGroup, 29, 0}, {"discord_presence", 1, 2, RemakeGroup, 2, 1},
        // Defaults are what the port draws today (the accepted look), not Godot's phone-first
        // "off by default": the first-run test or a preset lowers them per machine.
        {"auto_graphics", 1, 2, HiddenGroup, 4, 1}, {"graphics_preset", 1, 9, 0, 0, 0},
        {"auto_vram", 1, 2, AdvancedGroup, 5, 1},
        {"q_aa", 1, 6, HiddenGroup, 44, 5},
        {"gfx_hd_textures", 1, 2, 0, 5, 1}, {"gfx_materials", 1, 2, WorldGroup, 0, 1},
        {"gfx_sharp_units", 1, 2, WorldGroup, 1, 1}, {"gfx_detailed_heads", 1, 2, WorldGroup, 2, 1},
        {"gfx_sky", 1, 2, WorldGroup, 3, 1}, {"gfx_far_view", 1, 2, 0, 10, 1}, {"q_aniso", 1, 5, WorldGroup, 4, 4},
        {"gfx_ambient_wildlife", 1, 2, WorldGroup, 5, 1}, {"gfx_ambient_particles", 1, 2, WorldGroup, 6, 1},
        {"gfx_terrain", 1, 3, 0, 6, 1}, {"gfx_wind", 1, 2, TerrainGroup, 2, 1},
        {"gfx_soft_ground", 1, 2, TerrainGroup, 3, 1}, {"gfx_ground_contact", 1, 2, TerrainGroup, 4, 1},
        {"gfx_terrain_cliffs", 1, 2, TerrainGroup, 5, 1}, {"gfx_terrain_surface", 1, 2, TerrainGroup, 6, 0},
        {"gfx_firelight", 1, 2, LightingGroup, 0, 1}, {"gfx_torch_glow", 1, 2, LightingGroup, 1, 1},
        {"gfx_lava_light", 1, 2, LightingGroup, 2, 1}, {"gfx_foliage_light", 1, 2, LightingGroup, 3, 1},
        {"gfx_volumetric", 1, 2, 0, 8, 1}, {"gfx_bloom", 1, 2, LightingGroup, 6, 1},
        // GitHub #293 (owner, Q-95): how strongly the sun and the character light reach units and map objects in the
        // raster look. Strong is the figure coefficient 2.0 (the port's look since CL-258), Moderate 1.0.
        {"figure_lighting", 1, 2, LightingGroup, 7, 0},
        {"gfx_depth_of_field", 1, 2, 0, 9, 1}, {"q_shadows", 1, 4, 0, 4, 3},
        {"rt_shadows", 1, 2, PathGroup, 0, 0}, {"rt_gi", 1, 2, HiddenGroup, 51, 1}, {"q_rt_lighting", 1, 3, 0, 3, 0},
        {"pt_accumulation", 1, 2, PathGroup, 4, 0}, {"pt_restir", 1, 2, PathGroup, 5, 0}, {"pt_target_fps", 1, 4, PathGroup, 6, 0},
        {"pt_sharc", 1, 2, PathGroup, 7, 0}, {"pt_refraction", 1, 2, PathGroup, 8, 0},
        {"gfx_water", 1, 2, WaterGroup, 0, 1}, {"gfx_water_reflections", 1, 4, 0, 7, 3},
        {"gfx_water_interaction", 1, 2, WaterGroup, 1, 1}, {"gfx_water_caustics", 1, 2, WaterGroup, 2, 1},
        {"gfx_water_current", 1, 2, WaterGroup, 3, 1}, {"gfx_water_waves", 1, 2, WaterGroup, 4, 1}, {"gfx_waterfalls", 1, 2, WaterGroup, 5, 1},
        {"gfx_weather_surfaces", 1, 2, EffectsGroup, 2, 1}, {"gfx_heat_haze", 1, 2, EffectsGroup, 5, 1},
        {"gfx_soft_particles", 1, 2, EffectsGroup, 6, 1}, {"gfx_lit_particles", 1, 2, EffectsGroup, 7, 1},
        {"gfx_severed_limbs", 1, 2, GameplayGroup, 11, 1}, {"gfx_rain_puddles", 1, 2, EffectsGroup, 3, 1},
        {"gfx_cloud_shadows", 1, 2, EffectsGroup, 1, 1}, {"gfx_weather_mist", 1, 2, EffectsGroup, 4, 1},
        {"gfx_weather_sand", 1, 2, EffectsGroup, 8, 1}, {"gfx_fire_burns", 1, 2, EffectsGroup, 9, 1},
		{"coop_full_xp", 1, 3, CoopGroup, 0, 1}, {"coop_scale", 1, 4, CoopGroup, 1, 2},
		{"coop_share_loot", 1, 2, CoopGroup, 2, 1}, {"coop_player_names", 1, 2, HiddenGroup, 30, 1},
		{"net_upnp", 1, 2, CoopGroup, 6, 1},
		{"coop_clock", 1, 2, CoopGroup, 3, 1},
		{"coop_guest_clock", 1, 4, CoopGroup, 4, 0}, {"coop_guest_saves", 1, 4, CoopGroup, 5, 0},
		{"fsr_upscaling", 1, 3, HiddenGroup, 46, 0}, {"fsr_quality", 1, 4, HiddenGroup, 47, 1}, {"fsr_frame_generation", 1, 3, HiddenGroup, 48, 0}, {"rtx_frame_generation", 1, 2, HiddenGroup, 49, 0},
		// The Sound page's master volume under the three sliders (owner, 2026-11-16): it replaced the 2026-11-15
		// "All sound" switch (sound_on); parse reads sound_on=0 from an older file as volume_master=0.
		{"volume_master", 0, 100, 1, 3, 100},
		{"sharper_art", 1, 2, ScreenGroup, 12, 0},
		// CL-544: the System page's In background row (the Display page has no free row).
		{"background_mode", 1, 5, RemakeGroup, 3, 0},
		{"portable_saves", 1, 2, RemakeGroup, 4, 0},
		// CL-543: the Interface page's Glow outline row (under the pointer by default).
		{"hover_outline", 1, 3, InterfaceGroup, 7, 1},
		// CL-543: the Interface page's Glow on characters to talk to row (off by default: the talk light stays).
		{"talk_outline", 1, 2, InterfaceGroup, 8, 0},
		// CL-550: the Interface page's Section previews row (the world map's hovered section shows its map).
		{"travel_previews", 1, 2, InterfaceGroup, 9, 1},
	};
	return t;
}
inline const Option* find(const std::string& name) {
	for (const Option& o : table())
		if (name == o.name) return &o;
	return nullptr;
}
// The rows the port applies (drawn in the text colour; the rest grey, as the
// remake's rows outside OPTIONS_APPLIED). Every row of the table is applied: net_websocket
// and pt_denoiser, which nothing here could apply, were removed (owner, 2026-11-13); parse
// skips their lines in an older options file.
inline bool applied(const std::string& name) {
	static const char* const A[] = {"show_player_status", "coop_full_xp", "coop_scale", "coop_share_loot", "coop_player_names", "net_upnp", "coop_clock", "coop_guest_clock", "coop_guest_saves", "volume_sfx", "volume_stream", "volume_voice", "volume_master", "display_mode", "fps_limit", "vsync",
		"gfx_grass", "gfx_vegetation_interaction", "show_fps", "pt_mode", "gfx_clouds", "gfx_ssao", "gfx_contact_shadows",
		"auto_vram",
		"auto_graphics", "graphics_preset", "q_aa", "gfx_hd_textures", "gfx_materials", "gfx_sharp_units", "gfx_detailed_heads", "gfx_sky", "gfx_far_view", "q_aniso", "gfx_ambient_wildlife", "gfx_ambient_particles",
		"gfx_terrain", "gfx_wind", "gfx_soft_ground", "gfx_ground_contact", "gfx_terrain_cliffs", "gfx_terrain_surface", "gfx_firelight", "gfx_torch_glow", "gfx_lava_light", "gfx_foliage_light", "gfx_volumetric", "gfx_bloom", "gfx_depth_of_field", "q_shadows", "figure_lighting",
		"rt_shadows", "rt_gi", "q_rt_lighting", "pt_accumulation", "pt_restir", "pt_target_fps", "pt_sharc", "pt_refraction", "gfx_water", "gfx_water_reflections", "gfx_water_interaction", "gfx_water_caustics", "gfx_water_current", "gfx_water_waves", "gfx_waterfalls",
		"gfx_weather_surfaces", "gfx_heat_haze", "gfx_soft_particles", "gfx_lit_particles", "gfx_severed_limbs", "gfx_rain_puddles", "gfx_cloud_shadows", "gfx_weather_mist", "gfx_weather_sand", "gfx_fire_burns", "character_buff_icons", "sp_full_xp", "revive", "sp_death_notice", "merc_travel", "mechanism_motion", "armor_formula",
		"power_kbd", "power_mouse", "power_mouse_y", "scroll_border", "camera_reverse_x", "camera_reverse_y", "autosave",
		"marks", "footprints", "show_flying_hp", "tooltip_time", "rubber_select", "brightness", "contrast", "gamma",
		"show_tutorial", "resolution", "render_scale", "select_type", "show_path", "switch_filters", "difficulty", "reverse_stereo", "cave_echo",
		"aim_press_once", "path_through", "start_zones", "smile_faces", "free_run", "stamina_regen", "lighting_mode", "rtx_upscaling", "pt_ray_reconstruction", "rtx_frame_generation", "fsr_upscaling", "fsr_quality", "fsr_frame_generation",
		"auto_exit", "spell_double_tap_self", "cam_follow", "cam_pan_speed", "cam_rotate_speed", "cam_zoom_speed",
		"background_mode", "hover_outline", "talk_outline", "travel_previews", "camera_style", "cam_see_through", "village_start_view", "cam_wasd", "control_mode", "character_light", "direct_first_person_actions", "selection_glow",
		"confine_mouse", "sharper_art", "item_icon_fit", "ui_active_buttons", "skill_reset_button", "original_rune_layout", "hide_remake_hints", "unit_fog", "esc_menu_rise", "discord_presence", "portable_saves",
		"direct_fov_first", "direct_fov_third", "direct_mouse_first", "direct_mouse_third", "direct_invert_x", "direct_invert_y", "enemy_hp_bars", "direct_hints", "cursor_size", "pad_enabled", "pad_gyro", "pad_gyro_sensitivity", "pad_rumble", "pad_deadzone", "pad_cursor_speed", "pad_target_radius", "pad_wheel_pause", "pad_glyphs", "pad_swap_sticks", "pad_light", "direct_pad_x", "direct_pad_y", "direct_pad_deadzone", "direct_pad_curve", "direct_pad_invert_x", "direct_pad_invert_y"};
	return std::any_of(std::begin(A), std::end(A), [&](const char* a) { return name == a; });
}
// OptionsPanel.LIVE: applied at once while the screen is up, restored by ✗.
inline bool live(const std::string& name) {
	static const char* const L[] = {"volume_sfx", "volume_stream", "volume_voice", "volume_master", "brightness", "contrast", "gamma",
		"reverse_stereo", "cave_echo", "display_mode", "resolution", "fps_limit", "vsync", "show_fps", "render_scale", "lighting_mode", "rtx_upscaling", "pt_ray_reconstruction", "rtx_frame_generation", "fsr_upscaling", "fsr_quality", "fsr_frame_generation"};
	return std::any_of(std::begin(L), std::end(L), [&](const char* l) { return name == l; });
}
// The remake's choice rows (DISPLAY_CHOICES), English: RemakeText translates them.
inline std::vector<std::string> choices(const std::string& name) {
    if(name=="coop_full_xp")return {"Original","Full for everyone","Full for main hero"};
    if(name=="coop_scale")return {"Off","Light","Normal","Strong"};
    if(name=="coop_guest_clock")return {"Host only","Pause only","Speed only","Pause and speed"};
    if(name=="coop_guest_saves")return {"Host only","Save only","Load only","Save and load"};
    if(name=="pt_mode")return {"Off","Balanced","Quality","Performance"};
    if(name=="figure_lighting")return {"Strong","Moderate"};
    if(name=="pt_accumulation")return {"Responsive","Still scene"};
    if(name=="pt_restir")return {"Off","On"};
    if(name=="pt_target_fps")return {"Off","30 FPS","45 FPS","60 FPS"};
    if(name=="pt_sharc" || name=="pt_refraction")return {"Off","On"};
    if(name=="gfx_clouds")return {"Off","Moving layer","Volume: Low","Volume: High"};
    if(name=="q_aa")return {"Off","FXAA","TAA","TSR"};
    if(name=="q_shadows")return {"Low","Medium","High","Ultra"};
    if(name=="q_aniso")return {"Off","2×","4×","8×","16×"};
    if(name=="q_rt_lighting")return {"Low","Medium","High"};
    if(name=="gfx_water_reflections")return {"Off","Natural","Mirror","Ray traced"};
    if(name=="gfx_terrain")return {"Original","Detailed","Natural transitions"};
    if(name=="graphics_preset")return {"Original","Very low","Low","Medium","High","Very high","Ultra"};
    if(name.rfind("gfx_",0)==0 || name=="auto_graphics" || name=="auto_vram" || name=="rt_shadows" || name=="rt_gi")return {"Off","On"};
	if (name == "pad_glyphs") return {"Automatic", "Xbox", "PlayStation", "Nintendo", "Steam Deck"};
	if (name == "camera_style") return {"Original", "Modern"};
	if (name == "control_mode") return {"Auto (gamepad)", "Classic", "Third person", "First person"};
	if (name == "character_light" || name == "selection_glow") return {"Auto", "Off", "On"};
	if (name == "cam_see_through" || name == "village_start_view" || name == "cam_wasd" || name == "direct_first_person_actions"
		|| name == "confine_mouse" || name == "sharper_art" || name == "item_icon_fit" || name == "ui_active_buttons" || name == "skill_reset_button" || name == "original_rune_layout"
		|| name == "hide_remake_hints" || name == "show_player_status" || name == "unit_fog" || name == "esc_menu_rise" || name == "discord_presence" || name == "portable_saves" || name == "talk_outline" || name == "travel_previews") return {"Off", "On"};
	if (name == "direct_pad_curve") return {"Linear", "Precision", "Fine"};
	if (name == "pad_enabled" || name == "pad_wheel_pause" || name == "pad_swap_sticks" || name == "pad_light" || name == "pad_gyro" || name == "direct_pad_invert_x" || name == "direct_pad_invert_y") return {"Off", "On"};
	if (name == "enemy_hp_bars") return {"Off", "Auto", "Always"};
	if (name == "direct_hints") return {"Off", "Compact", "Full guide"};
	if (name == "cursor_size") return {"Automatic", "32 px", "48 px", "64 px"};
	if (name == "direct_fov_first" || name == "direct_fov_third")
		return {"50°", "55°", "60°", "65°", "70°", "75°", "80°", "85°", "90°", "95°", "100°", "105°", "110°"};
	if (name == "direct_invert_x" || name == "direct_invert_y") return {"Off", "On"};
	if (name == "rtx_upscaling") return {"Off", "DLAA", "Quality", "Balanced", "Performance", "Ultra Performance"};
	if (name == "pt_ray_reconstruction") return {"Off", "On", "Automatic"};
	if (name == "rtx_frame_generation") return {"Off", "On"};
	if (name == "fsr_upscaling" || name == "fsr_frame_generation") return {"Off", "FSR 3.1", "FSR 4"};
	if (name == "fsr_quality") return {"Native AA", "Quality", "Balanced", "Performance"};
	if (name == "lighting_mode") return {"Lumen", "ReSTIR GI", "ReSTIR PT", "Real-time PT"};
	if (name == "display_mode") return {"Windowed", "Fullscreen", "Borderless fullscreen"};
	if (name == "fps_limit") return {"Off", "30", "60", "120", "144", "165", "240", "Display refresh"};
	if (name == "hover_outline") return {"Off", "Under the pointer", "Under the pointer and selected"};
	if (name == "background_mode") return {"Keep running", "Limit to 60 FPS", "Limit to 30 FPS", "Limit to 15 FPS", "Pause"};
	// The remake's third choice, Adaptive, did the same as On here (one UGameUserSettings switch) and was removed
	// (owner, 2026-11-13). A stored 2 reads as On (clampValue).
	if (name == "vsync") return {"Off", "On"};
	if (name == "cave_echo" || name == "path_through" || name == "aim_press_once" || name == "start_zones" || name == "smile_faces"
		|| name == "free_run" || name == "stamina_regen" || name == "auto_exit" || name == "spell_double_tap_self" || name == "cam_follow")
		return {"Off", "On"};
	if (name == "render_scale") return {"50 %", "67 %", "75 %", "85 %", "100 %", "125 %", "150 %", "200 %"};
	return {};
}
// GameUnit.free_running: god mode, or with the remake option free_run a party
// hero while the party is out of combat runs without the stamina gate and
// drain (wounds and load still refuse a run; spells still cost stamina).
inline bool freeRunning(bool godMode, bool partyHero, bool option, bool partyInCombat) {
	return godMode || (partyHero && option && !partyInCombat);
}
// Remake option aim_press_once (Game._key_action cs_*): one press of aim key
// `key` arms that aim until the next click (the same key again disarms it,
// another key switches; nothing armed without a selection). The armed aim after the press.
inline int aimPress(int armed, int key, bool selected) {
	if (armed == key) return -1;
	return selected ? key : armed;
}
// RENDER_SCALES: the 3D view's size relative to the window.
inline float renderScale(int v) {
	constexpr float S[8] = {0.5f, 0.67f, 0.75f, 0.85f, 1.0f, 1.25f, 1.5f, 2.0f};
	return S[std::clamp(v, 0, 7)];
}
// GameData.resolutions: the monitor's size first ("native"), then the common
// sizes that fit it (COMMON_SIZES), smallest first.
struct Size {
	int w = 0, h = 0;
	bool operator==(const Size& o) const { return w == o.w && h == o.h; }
};
inline std::vector<Size> resolutions(Size native) {
	static const Size Common[] = {{800, 600}, {1024, 768}, {1280, 720}, {1280, 800}, {1280, 1024}, {1366, 768}, {1440, 900},
		{1600, 900}, {1680, 1050}, {1920, 1080}, {1920, 1200}, {2560, 1080}, {2560, 1440}, {2560, 1600}, {3440, 1440}, {3840, 2160}};
	std::vector<Size> out = {native};
	for (const Size& s : Common)
		if (s.w <= native.w && s.h <= native.h && !(s == native)) out.push_back(s);
	return out;
}
// CL-637: the screen a window is on (Godot game_data.gd window_get_current_screen), whose size is the window's
// "native": the screen whose rectangle holds the window's centre, else the nearest one; -1 without screens. Rectangles
// are left, top, right (exclusive), bottom (exclusive) in desktop pixels. Before, the primary display's size was used,
// so exclusive fullscreen on a second screen took a portrait primary's 2160 x 3840.
struct ScreenRect {
	int left = 0, top = 0, right = 0, bottom = 0;
};
inline int screenAt(const std::vector<ScreenRect>& screens, double x, double y) {
	int best = -1;
	double bestDistance = 0.0;
	for (size_t i = 0; i < screens.size(); ++i) {
		const ScreenRect& r = screens[i];
		const double dx = x < r.left ? r.left - x : x >= r.right ? x - (r.right - 1) : 0.0;
		const double dy = y < r.top ? r.top - y : y >= r.bottom ? y - (r.bottom - 1) : 0.0;
		const double distance = dx * dx + dy * dy;
		if (best < 0 || distance < bestDistance) {
			best = int(i);
			bestDistance = distance;
		}
	}
	return best;
}
// The options file keeps the size, not the list's index (GameData.resolution_size:
// "native" or "WxH", so a change of monitor keeps the choice): 0 the native
// size, else w x 10000 + h.
inline int resolutionCode(const std::vector<Size>& list, int index) {
	if (index <= 0 || list.empty()) return 0;
	const Size& s = list[size_t(std::min(index, int(list.size()) - 1))];
	return s.w * 10000 + s.h;
}
inline int resolutionIndex(const std::vector<Size>& list, int code) {
	if (code <= 0) return 0;
	const Size s{code / 10000, code % 10000};
	for (size_t i = 1; i < list.size(); ++i)
		if (list[i] == s) return int(i);
	return 0;  // GameData: maxi(0, find) - a size the monitor lacks is native
}
// _apply_window's 3D scale: the render scale, times size / native in
// fullscreen below the native size (the 3D view drawn smaller and scaled up,
// the interface sharp), clamped to 0.25 .. 2.
inline float viewScale(int renderScaleValue, int displayMode, const Size& size, const Size& native) {
	float s = renderScale(renderScaleValue);
	if (displayMode != 0 && !(size == native) && native.w > 0) s *= float(size.w) / float(native.w);
	return std::clamp(s, 0.25f, 2.0f);
}
// fps_limit's frames per second (0: none; -1: the display's refresh).
inline int fpsLimit(int v) {
	constexpr int F[8] = {0, 30, 60, 120, 144, 165, 240, -1};
	return F[std::clamp(v, 0, 7)];
}
// CL-544 (the EID3D renderer's background limit and pause): what background_mode does while another window is in
// front. fps: the frame rate cap there (0: none), never above the limit the window has in front (`frontFps`, 0: none);
// pause: a single-player game stops until its window is in front again. A networked game (a co-op host or guest)
// never pauses: its simulation keeps running for the other players, and Pause only caps its frame rate.
struct Background {
	int fps = 0;
	bool pause = false;
};
inline Background background(int mode, bool foreground, bool networked, int frontFps = 0) {
	Background b;
	if (foreground) return b;
	constexpr int F[5] = {0, 60, 30, 15, 15};
	const int m = std::clamp(mode, 0, 4);
	b.fps = F[m] > 0 && frontFps > 0 ? std::min(F[m], frontFps) : F[m];
	b.pause = m == 4 && !networked;
	return b;
}

// EIKeymap.ACTIONS (the original's): id, name, group, row.
struct Action {
	int id;
	const char* name;
	int group, row;
};
inline const std::vector<Action>& actions() {
	static const std::vector<Action> a = {{1, "pause", 3, 4}, {2, "decel", 3, 3}, {3, "accel", 3, 2}, {4, "obj", 3, 6},
		{5, "camera_up", 6, 1}, {6, "camera_down", 6, 2}, {7, "camera_left", 6, 3}, {8, "camera_right", 6, 4},
		{9, "camera_zoom_in", 6, 5}, {10, "camera_zoom_out", 6, 6}, {11, "camera_track", 6, 0},
		{12, "camera_norm", 6, 8}, {13, "camera1", 6, 9}, {14, "camera2", 6, 10}, {15, "camera3", 6, 11},
		{16, "camera4", 6, 12}, {17, "cs_head", 9, 0}, {18, "cs_body", 9, 1}, {19, "cs_rleg", 9, 2},
		{20, "cs_lleg", 9, 3}, {21, "cs_rhand", 9, 4}, {22, "cs_lhand", 9, 5}, {23, "crawl", 5, 7},
		{24, "sneak", 5, 6}, {25, "walk", 5, 5}, {26, "run", 5, 4}, {27, "swarm", 5, 2}, {28, "follow", 5, 0},
		{29, "use_science", 5, 1}, {30, "spell1", 8, 0}, {31, "spell2", 8, 1}, {32, "spell3", 8, 2},
		{33, "spell4", 8, 3}, {34, "spell5", 8, 4}, {35, "spell6", 8, 5}, {36, "spell7", 8, 6},
		{37, "spell8", 8, 7}, {38, "weapon1", 7, 0}, {39, "weapon2", 7, 1}, {40, "weapon3", 7, 2},
		{41, "weapon4", 7, 3}, {42, "item1", 7, 5}, {43, "item2", 7, 6}, {44, "item3", 7, 7},
		{45, "item4", 7, 8}, {46, "w_info1", 10, 3}, {47, "w_info2", 10, 4}, {48, "w_info3", 10, 5},
		{49, "w_info4", 10, 6}, {50, "w_text1", 10, 0}, {51, "w_text2", 10, 1}, {52, "w_minimap", 10, 8},
		{53, "quicksave", 3, 8}, {54, "quickload", 3, 9}, {55, "select1", 4, 0}, {56, "select2", 4, 1},
		{57, "select3", 4, 2}, {58, "select_all", 4, 4}, {59, "tutorial_script", 10, 10}, {115, "wiki_context", 10, 12},
		{100, "camera_rotate_left", 16, 9}, {101, "camera_rotate_right", 16, 10},
		{102, "direct_forward", 25, 0}, {103, "direct_back", 25, 1}, {104, "direct_left", 25, 2}, {105, "direct_right", 25, 3},
		{106, "direct_interact", 25, 4}, {107, "direct_pointer", 25, 5}, {108, "direct_posture", 25, 6}, {109, "direct_aim", 25, 7},
		{111, "direct_tactical", 25, 8}, {112, "direct_sprint", 25, 9}, {113, "direct_attack", 25, 10}, {114, "direct_quests", 25, 11}};
	return a;
}

// Layout (800 x 600): the panel (100,100)-(700,500) in its 5 px frame; the
// title (100,110)-(700,134) font 2; group button i (100,156+24i)-(250,180+24i)
// with its sprite (110,158+24i) 130 x 19, saveload UV 122,108-252,127; row r
// (250,156+24r), its label from x 260, its control from x 530; the bar
// (250,156+24r) 442 x 24; ✓ / ✗.
constexpr hud::Rect Panel{100, 100, 600, 400};
constexpr hud::Rect OkRect{213, 526, 74, 48}, CancelRect{513, 526, 74, 48};
constexpr float OkUv[4] = {81, 2, 155, 50}, CancelUv[4] = {160, 2, 234, 50}, GroupUv[4] = {122, 108, 252, 127};
inline float rowY(int r) { return 156.0f + 24.0f * float(r); }
inline hud::Rect sliderRect(int r) { return {530.0f, 163.0f + 24.0f * float(r), 150.0f, 10.0f}; }
// Interface800.hslider_x: the thumb's centre.
inline float sliderX(const hud::Rect& r, float pos, float max) {
	const float x0 = r.x + 26.0f, x1 = r.x + r.w - 26.0f;
	return x0 + (max > 0.0f ? std::floor(pos) * (x1 - x0) / max : 0.0f);
}
enum class SliderPart { None, Left, Right, Thumb, Track };
inline SliderPart sliderHit(const hud::Rect& r, float pos, float max, float x, float y) {
	if (x < r.x || x >= r.x + r.w || y < r.y - 3.0f || y >= r.y + r.h + 3.0f) return SliderPart::None;
	if (x < r.x + 12.0f) return SliderPart::Left;
	if (x >= r.x + r.w - 12.0f) return SliderPart::Right;
	if (std::fabs(x - sliderX(r, pos, max)) <= 14.0f) return SliderPart::Thumb;
	return SliderPart::Track;
}
inline int sliderValue(const hud::Rect& r, float max, float x) {
	const float x0 = r.x + 26.0f, x1 = r.x + r.w - 26.0f;
	return std::clamp(int(std::lround((x - x0) / (x1 - x0) * max)), 0, int(max));
}
// The held arrow: dt x 16 units a second; whole units move the value.
inline int holdStep(float& acc, float dt, int dir) {
	acc += dt * 16.0f * float(dir);
	const int step = int(acc);
	acc -= float(step);
	return step;
}
// A choice row stepped (posmod).
inline int step(int v, int d, int count) { return count > 0 ? ((v + d) % count + count) % count : v; }

// A row as the hit test sees it.
enum class RowKind { Slider, Switch, Keys, Link };
struct Row {
	RowKind kind = RowKind::Switch;
	float pos = 0, max = 0;
};
enum class Hit { None, Ok, Cancel, Group, Slider, Switch, Row };
struct HitAt {
	Hit what = Hit::None;
	int index = -1;  // the group (TabOrder value) or the row
	SliderPart part = SliderPart::None;
};
// OptionsPanel._hit: ✓, ✗, the group buttons, then each row's slider /
// switch, its region (250..520) and, for key and link rows, 520..692.
inline HitAt hit(float x, float y, const std::map<int, Row>& rows) {
	auto in = [&](const hud::Rect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
	if (in(OkRect)) return {Hit::Ok};
	if (in(CancelRect)) return {Hit::Cancel};
	for (int i = 0; i < TabCount; ++i)
		if (in({100.0f, rowY(i), 150.0f, 24.0f})) return {Hit::Group, TabOrder[i]};
	for (const auto& [r, row] : rows) {
		if (row.kind == RowKind::Slider) {
			const SliderPart p = sliderHit(sliderRect(r), row.pos, row.max, x, y);
			if (p != SliderPart::None) return {Hit::Slider, r, p};
		} else if (row.kind == RowKind::Switch && in({530.0f, rowY(r) + 4.0f, 160.0f, 16.0f})) {
			return {Hit::Switch, r};
		}
		if (in({250.0f, rowY(r), 270.0f, 24.0f})) return {Hit::Row, r};
		if ((row.kind == RowKind::Keys || row.kind == RowKind::Link) && in({520.0f, rowY(r), 172.0f, 24.0f})) return {Hit::Row, r};
	}
	return {};
}
// Up / Down: the next row with a control, wrapping (top ↔ bottom).
inline int nextRow(int sel, int d, const std::map<int, Row>& rows) {
	int r = sel;
	for (int i = 0; i < Rows; ++i) {
		r = ((r + d) % Rows + Rows) % Rows;
		if (rows.count(r)) return r;
	}
	return sel;
}
// PgUp / PgDn: the group button above / below the lit one, wrapping.
inline int nextTab(int group, int d) {
	int i = 0;
	for (int k = 0; k < TabCount; ++k)
		if (TabOrder[k] == group) i = k;
	return TabOrder[((i + d) % TabCount + TabCount) % TabCount];
}

// The player's options file: "name=value" lines; unknown names and bad
// values are skipped, values clamped to the option's range.
using Values = std::map<std::string, int>;
// EIKeymap.display_name: the key names GetKeyNameText gives on an English system, from Unreal's key names;
// "" keeps Unreal's own. keyScan: the order the remake lists a double binding in, its scan code.
inline std::string keyDisplay(const std::string& key) {
	static const std::map<std::string, std::string> Names = {{"PageUp", "Page Up"}, {"PageDown", "Page Down"}, {"LeftAlt", "Alt"}, {"RightAlt", "Alt"},
		{"LeftControl", "Ctrl"}, {"RightControl", "Ctrl"}, {"LeftShift", "Shift"}, {"RightShift", "Shift"}, {"Insert", "Insert"}, {"Delete", "Delete"},
		{"NumPadZero", "Num 0"}, {"NumPadOne", "Num 1"}, {"NumPadTwo", "Num 2"}, {"NumPadThree", "Num 3"}, {"NumPadFour", "Num 4"}, {"NumPadFive", "Num 5"},
		{"NumPadSix", "Num 6"}, {"NumPadSeven", "Num 7"}, {"NumPadEight", "Num 8"}, {"NumPadNine", "Num 9"}, {"Multiply", "Num *"}, {"Add", "Num +"},
		{"Subtract", "Num -"}, {"Divide", "Num /"}, {"Decimal", "Num Del"}, {"CapsLock", "Caps Lock"}, {"SpaceBar", "Space"}, {"Up", "Up"}, {"Down", "Down"},
		{"Left", "Left"}, {"Right", "Right"}, {"Home", "Home"}, {"End", "End"}, {"Tab", "Tab"}, {"Pause", "Pause"}};
	const auto it = Names.find(key);
	return it == Names.end() ? std::string() : it->second;
}
inline int keyScan(const std::string& key) {
	static const char* Order[] = {"Escape", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine", "Zero", "Hyphen", "Equals", "BackSpace", "Tab",
		"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "LeftBracket", "RightBracket", "Enter", "LeftControl", "A", "S", "D", "F", "G", "H", "J", "K", "L",
		"Semicolon", "Apostrophe", "Tilde", "LeftShift", "Backslash", "Z", "X", "C", "V", "B", "N", "M", "Comma", "Period", "Slash", "RightShift", "Multiply",
		"LeftAlt", "SpaceBar", "CapsLock", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "NumLock", "ScrollLock", "NumPadSeven", "NumPadEight",
		"NumPadNine", "Subtract", "NumPadFour", "NumPadFive", "NumPadSix", "Add", "NumPadOne", "NumPadTwo", "NumPadThree", "NumPadZero", "Decimal", "F11", "F12",
		"RightControl", "Divide", "RightAlt", "Pause", "Home", "Up", "PageUp", "Left", "Right", "End", "Down", "PageDown", "Insert", "Delete"};
	int at = 0;
	for (const char* name : Order) {
		if (key == name) return at;
		++at;
	}
	return at;
}
inline Values defaults() {
	Values v;
	for (const Option& o : table()) v[o.name] = o.def;
	return v;
}
// Portability.defaults: a phone, handheld or browser starts without the costly effects, anti-aliasing, shadows and
// pointer confinement, at 60 FPS, with no edge scrolling. A fresh profile there holds these, and graphics detection
// tests from them (GfxDetect.base_values): against the desktop defaults a phone's first start read as already
// customised, so it was never tested. render_scale stays at the port's 100 %: phones draw at their native resolution
// (owner, 2026-11-08), where Godot's 75 % looked blurry.
inline Values platformDefaults(bool constrained) {
	Values v = defaults();
	if (!constrained) return v;
	v["display_mode"] = 1;
	for (const char* k : {"gfx_hd_textures", "gfx_volumetric", "gfx_ssao", "gfx_water_reflections", "gfx_heat_haze", "gfx_weather_sand", "gfx_soft_particles",
			"gfx_torch_glow", "gfx_far_view", "gfx_materials", "gfx_grass", "gfx_soft_ground", "gfx_ground_contact"})
		v[k] = 0;
	v["q_aa"] = 0;
	v["q_shadows"] = 0;
	v["q_aniso"] = 1;
	v["fps_limit"] = 2;
	v["confine_mouse"] = 0;
	v["scroll_border"] = 0;
	return v;
}
inline int clampValue(const Option& o, int v) {
    if(std::string(o.name)=="pt_mode")return ei::path_presets::mode(v);
	if (std::string(o.name) == "resolution") return std::max(v, 0);  // a size code (resolutionCode)
	return std::clamp(v, 0, o.kind == 0 ? o.max : o.max - 1);
}
inline Values parse(const std::string& text, Values into = defaults()) {
	std::istringstream in(text);
	std::string line;
	bool masterLine = false, soundOff = false;
	while (std::getline(in, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		const size_t eq = line.find('=');
		if (eq == std::string::npos) continue;
		const std::string name = line.substr(0, eq), value = line.substr(eq + 1);
		// The 2026-11-15 "All sound" switch, replaced by volume_master: off reads as the master volume at 0.
		if (name == "sound_on") soundOff = value == "0";
		if (name == "volume_master") masterLine = true;
		const Option* o = find(name);
		if (!o || value.empty() || !std::all_of(value.begin(), value.end(), [](char c) { return (c >= '0' && c <= '9') || c == '-'; }))
			continue;
		into[name] = clampValue(*o, std::atoi(value.c_str()));
	}
	if (soundOff && !masterLine) into["volume_master"] = 0;
	return into;
}
// Display's three rows for seven keys (owner, 2026-11-13). "Anti-aliasing and upscaling" stands for q_aa, rtx_upscaling
// and fsr_upscaling; the row under it is the chosen method's own quality key (render_scale, rtx_upscaling's modes,
// fsr_quality); "Frame generation" stands for rtx_frame_generation and fsr_frame_generation. The keys keep their meaning
// and their lines in the options file: only their separate rows are gone.
namespace merged {
enum Method { Off, Fxaa, Taa, Tsr, Dlss, Fsr31, Fsr4, MethodCount };
enum Frames { NoFrames, DlssFrames, Fsr31Frames, Fsr4Frames, FramesCount };
constexpr const char* MethodNames[MethodCount] = {"Off", "FXAA", "TAA", "TSR", "NVIDIA DLSS", "AMD FSR 3.1", "AMD FSR 4"};
constexpr const char* FramesNames[FramesCount] = {"Off", "NVIDIA DLSS", "AMD FSR 3.1", "AMD FSR 4"};
struct Write {
	const char* key;
	int value;
};
inline bool key(const std::string& name) {
	for (const char* k : {"q_aa", "render_scale", "rtx_upscaling", "fsr_upscaling", "fsr_quality", "rtx_frame_generation", "fsr_frame_generation",
			"pt_mode", "rt_gi"})
		if (name == k) return true;
	return false;
}
inline int value(const Values& v, const char* name) {
	const auto it = v.find(name);
	return it != v.end() ? it->second : find(name)->def;
}
inline bool has(const std::vector<int>& ids, int id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }
// What draws the picture. dlss: DLSS can run on this computer; fsr: the fsr_upscaling values that can
// (fsr::upscalingChoices). A stored choice this computer cannot run is not the method: the anti-aliasing under it is.
inline int method(const Values& v, bool dlss, const std::vector<int>& fsr) {
	if (dlss && value(v, "rtx_upscaling") > 0) return Dlss;
	const int version = value(v, "fsr_upscaling");
	if (version > 0 && has(fsr, version)) return version == 1 ? Fsr31 : Fsr4;
	return ei::graphics_options::idChoiceIndex("q_aa", value(v, "q_aa"));
}
// The row's choices here: the four filters everywhere, an upscaler where it can run.
inline std::vector<int> methods(bool dlss, const std::vector<int>& fsr) {
	std::vector<int> ids = {Off, Fxaa, Taa, Tsr};
	if (dlss) ids.push_back(Dlss);
	if (has(fsr, 1)) ids.push_back(Fsr31);
	if (has(fsr, 2)) ids.push_back(Fsr4);
	return ids;
}
// The keys a choice writes, in the order that keeps each step allowed: the other vendor's upscaler goes off first
// (the two exclude each other). DLSS starts at Quality; a filter leaves both upscalers off.
inline std::vector<Write> setMethod(const Values& v, int m) {
	if (m == Dlss) return {{"fsr_upscaling", 0}, {"rtx_upscaling", value(v, "rtx_upscaling") > 0 ? value(v, "rtx_upscaling") : 2}};
	if (m == Fsr31 || m == Fsr4) return {{"rtx_upscaling", 0}, {"fsr_upscaling", m == Fsr31 ? 1 : 2}};
	return {{"rtx_upscaling", 0}, {"fsr_upscaling", 0}, {"q_aa", ei::graphics_options::idChoiceValue("q_aa", m)}};
}
inline const char* qualityKey(int m) { return m == Dlss ? "rtx_upscaling" : m == Fsr31 || m == Fsr4 ? "fsr_quality" : "render_scale"; }
// fsr: the fsr_frame_generation values that can run (fsr::framesChoices). DLSS's is shown while it is stored, so it
// can always be switched off.
inline int frames(const Values& v, const std::vector<int>& fsr) {
	if (value(v, "rtx_frame_generation") > 0) return DlssFrames;
	const int version = value(v, "fsr_frame_generation");
	return version > 0 && has(fsr, version) ? (version == 1 ? Fsr31Frames : Fsr4Frames) : NoFrames;
}
inline std::vector<int> framesOffered(bool dlss, const std::vector<int>& fsr) {
	std::vector<int> ids = {NoFrames};
	if (dlss) ids.push_back(DlssFrames);
	if (has(fsr, 1)) ids.push_back(Fsr31Frames);
	if (has(fsr, 2)) ids.push_back(Fsr4Frames);
	return ids;
}
inline std::vector<Write> setFrames(int f) {
	if (f == DlssFrames) return {{"fsr_frame_generation", 0}, {"rtx_frame_generation", 1}};
	if (f == Fsr31Frames || f == Fsr4Frames) return {{"rtx_frame_generation", 0}, {"fsr_frame_generation", f == Fsr31Frames ? 1 : 2}};
	return {{"rtx_frame_generation", 0}, {"fsr_frame_generation", 0}};
}

// Graphics' own merged row (owner, 2026-11-13): one ladder for what chose the lighting over two pages —
// pt_mode's preset, rt_gi's global illumination, and with them the original's flat light. The renderer's own
// selector (lighting_mode), ray-traced shadows and Ray Reconstruction stay on the ray tracing page.
enum Lighting { Original, Lumen, PtPerformance, PtBalanced, PtQuality, LightingCount };
// The three presets are the remake's names with "PT" after them (owner, 2026-11-14: "Quality" alone did not say the
// lighting was path traced). "Path tracing: Performance" and its translations do not fit the value column (Russian
// elided at 2560x1440, 2026-11-13).
constexpr const char* LightingNames[LightingCount] = {"Original light", "Lumen", "Performance PT", "Balanced PT", "Quality PT"};
// ei::path_presets' stored ids: Balanced 1, Quality 2, Performance 3.
inline int lightingPreset(int choice) { return choice == PtPerformance ? 3 : choice == PtBalanced ? 1 : choice == PtQuality ? 2 : 0; }
inline int lightingOfPreset(int preset) { return preset == 3 ? PtPerformance : preset == 1 ? PtBalanced : preset == 2 ? PtQuality : Original; }
// What the picture is lit by: the preset in force (pt_mode as the screen displays it, which is -1 when the renderer
// is in a path-traced mode no preset chose), else Lumen's global illumination, else the original's flat light.
inline int lighting(int presetDisplay, int rtGi) {
	if (presetDisplay > 0) return lightingOfPreset(presetDisplay);
	return rtGi != 0 ? Lumen : Original;
}
inline std::vector<int> lightingChoices(bool pathTracing) {
	std::vector<int> ids = {Original, Lumen};
	if (pathTracing) {
		ids.push_back(PtPerformance);
		ids.push_back(PtBalanced);
		ids.push_back(PtQuality);
	}
	return ids;
}
// A preset is chosen by itself; Lumen and the original look first stop the preset owning the renderer. The original
// look also puts the ray-traced shadows out: it is the 2000 lighting, whole.
inline std::vector<Write> setLighting(int choice) {
	if (choice >= PtPerformance) return {{"pt_mode", lightingPreset(choice)}};
	if (choice == Lumen) return {{"pt_mode", 0}, {"rt_gi", 1}};
	return {{"pt_mode", 0}, {"rt_gi", 0}, {"rt_shadows", 0}};
}
}  // namespace merged
// GfxPresets.values' top: each graphics row at its highest stored choice. The ray-traced
// reflections' ID is the one "on" Unreal has; render scale stays native, AA stays out.
inline Values gfxMaximum() {
	Values m;
	for (const Option& o : table()) {
		const std::string n = o.name;
		if (n.rfind("gfx_", 0) == 0 || n == "q_shadows" || n == "q_aniso" || n == "q_rt_lighting" || n == "rt_gi") m[n] = o.max - 1;
	}
	m["render_scale"] = 4;
	return m;
}
// AUD-9849813: the upscaler rows an automatic choice fills in memory at every start (DLSS, else FSR 4, else TSR),
// so a new card or window size chooses again; they are the player's, and written, only once the player sets one.
inline bool autoChosenRow(const std::string& name) {
	return name == "rtx_upscaling" || name == "fsr_upscaling" || name == "fsr_quality";
}
// A commit marks a row written when it is not an automatic row, is written already, or the player changed it.
inline bool commitWritesRow(const std::string& name, int incoming, int current, const std::set<std::string>& written) {
	return !autoChosenRow(name) || written.count(name) || incoming != current;
}
// The rows a save writes: all but pt_mode while unwritten and the automatic upscaler rows while unwritten (FSR's
// quality goes with a written FSR choice). Before, any save wrote the automatic pick and it became permanent.
inline Values persisted(Values v, const std::set<std::string>& written) {
	if (!written.count("pt_mode")) v.erase("pt_mode");
	v.erase("portable_saves");  // held by the marker beside the Saved folder (EIFormats_portable.h), GitHub #372
	for (const char* name : {"rtx_upscaling", "fsr_upscaling", "fsr_quality"}) {
		const bool kept = written.count(name) || (std::string(name) == "fsr_quality" && written.count("fsr_upscaling"));
		if (!kept) v.erase(name);
	}
	return v;
}
inline std::string serialize(const Values& v) {
	std::string out;
	for (const auto& [name, value] : v)
		if (find(name)) out += name + "=" + std::to_string(value) + "\n";
	return out;
}
// GameData.gamma_ramp: brightness / contrast / gamma (0..100, 50 neutral) as
// the screen layer's c' = clamp(clamp(c^e * k + off) + bright).
struct GammaRamp {
	float bright = 0, k = 1, off = 0, e = 1;
	bool identity() const { return bright == 0.0f && k == 1.0f && off == 0.0f && e == 1.0f; }
	float apply(float c) const { return std::clamp(std::clamp(std::pow(std::max(c, 0.0f), e) * k + off, 0.0f, 1.0f) + bright, 0.0f, 1.0f); }
};
inline GammaRamp gammaRamp(int brightness, int contrast, int gamma) {
	const float b = std::clamp(float(brightness) * 0.02f - 1.0f, -1.0f, 1.0f) * 0.5f;
	const float c = std::clamp(float(contrast) * 0.02f - 1.0f, -1.0f, 1.0f) * 0.5f;
	const float g = std::clamp(float(gamma) * 0.02f - 1.0f, -1.0f, 1.0f) * 0.5f;
	float k = std::fabs(c) * 4.0f + 1.0f;
	if (c < 0.0f) k = 1.0f / k;
	float e = 1.0f;
	if (g > 0.0f) e = 1.0f / (g * 5.0f + 1.0f);
	else if (g < 0.0f) e = 1.0f / (g * 0.5f + 1.0f);
	return {b, k, (1.0f - k) * 0.5f, e};
}

// The key map (OptionsPanel._kmap / _klist): each key action's keys, by the
// engine's key names. The player's file keeps the actions changed from the
// defaults as "key.<action>=<key>[,<key>]" lines ("key.<action>=" none).
using KeyMap = std::map<std::string, std::vector<std::string>>;
inline const Action* findAction(const std::string& name) {
	for (const Action& a : actions())
		if (name == a.name) return &a;
	return nullptr;
}
// EIKeymap's layouts (keyboard.ini, keyboard_wasd.ini, keyboard_direct.ini): the
// key map's name of an action in the layout (the classic layout's "classic/x").
inline std::string layoutAction(const std::string& action, bool classic) {
	return classic && action.rfind("direct_", 0) != 0 ? "classic/" + action : action;
}
inline std::string plainAction(const std::string& action) {
	return action.rfind("classic/", 0) == 0 ? action.substr(8) : action;
}
inline bool sameLayout(const std::string& a, const std::string& b) {
	const auto layout = [](const std::string& x) { return x.rfind("classic/", 0) == 0 ? 1 : x.rfind("direct_", 0) == 0 ? 2 : 0; };
	return layout(a) == layout(b);
}
// A modifier's right-hand key is the same key as its left one for conflicts (the direct bindings answer to both,
// as Godot's physical keys; AUD-902dfe4). Stored names stay as pressed.
inline std::string sameKeyAs(const std::string& key) {
	if (key == "RightShift") return "LeftShift";
	if (key == "RightControl") return "LeftControl";
	if (key == "RightAlt") return "LeftAlt";
	return key;
}
inline bool holdsKey(const std::vector<std::string>& keys, const std::string& key) {
	const std::string k = sameKeyAs(key);
	return std::any_of(keys.begin(), keys.end(), [&k](const std::string& x) { return sameKeyAs(x) == k; });
}
// The action of `like`'s layout a key is bound to ("" none).
inline std::string ownerLike(const KeyMap& m, const std::string& key, const std::string& like) {
	for (const auto& [action, keys] : m)
		if (sameLayout(action, like) && holdsKey(keys, key)) return action;
	return "";
}
// The action a key is bound to ("" none).
inline std::string owner(const KeyMap& m, const std::string& key) {
	for (const auto& [action, keys] : m)
		if (holdsKey(keys, key)) return action;
	return "";
}
// OptionsPanel._assign: unless the key is already this action's, the
// action's listed keys are replaced by it, and it leaves the action that had
// it. Returns that action ("" none).
inline std::string assign(KeyMap& m, const std::string& action, const std::string& key) {
	const std::string other = ownerLike(m, key, action);
	if (other == action) return "";
	m[action] = {key};
	if (!other.empty()) {
		std::vector<std::string>& o = m[other];
		const std::string k = sameKeyAs(key);
		o.erase(std::remove_if(o.begin(), o.end(), [&k](const std::string& x) { return sameKeyAs(x) == k; }), o.end());
	}
	return other;
}
inline KeyMap parseKeys(const std::string& text) {
	KeyMap out;
	std::istringstream in(text);
	std::string line;
	while (std::getline(in, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		const size_t eq = line.find('=');
		if (line.rfind("key.", 0) != 0 || eq == std::string::npos) continue;
		const std::string action = line.substr(4, eq - 4);
		if (!findAction(plainAction(action))) continue;
		std::vector<std::string>& keys = out[action];
		keys.clear();  // a later line wins
		std::istringstream list(line.substr(eq + 1));
		std::string k;
		while (std::getline(list, k, ','))
			if (!k.empty() && std::find(keys.begin(), keys.end(), k) == keys.end()) keys.push_back(k);
	}
	return out;
}
// The actions whose keys differ from the defaults.
inline KeyMap changedKeys(const KeyMap& now, const KeyMap& defaults) {
	KeyMap out;
	for (const auto& [action, keys] : now) {
		const auto it = defaults.find(action);
		if (it == defaults.end() ? !keys.empty() : it->second != keys) out[action] = keys;
	}
	return out;
}
inline std::string serializeKeys(const KeyMap& changed) {
	std::string out;
	for (const auto& [action, keys] : changed) {
		if (!findAction(plainAction(action))) continue;
		out += "key." + action + "=";
		for (size_t i = 0; i < keys.size(); ++i) out += (i ? "," : "") + keys[i];
		out += "\n";
	}
	return out;
}

// The slide-in board (OptionsPanel._place_board): y 480 + 220 (1 - e).
inline float boardY(float t) {
	t = std::clamp(t, 0.0f, 1.0f);
	const float e = t < 0.5f ? 2.0f * t * t : 1.0f - 2.0f * (1.0f - t) * (1.0f - t);
	return 480.0f + 220.0f * (1.0f - e);
}

}  // namespace options
}  // namespace ei
