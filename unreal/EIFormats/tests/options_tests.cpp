// The Options screen (EIFormats_options.h, ui/options_panel.gd OptionsPanel).
#include "../EIFormats_options.h"
#include "ei_test.h"
#include <iterator>
#include <set>

using namespace ei;

EI_TEST_CASE(testBackgroundMode, "in background: a frame rate cap or a pause, never a pause online") {
	// CL-544: a display row with its five choices, off (keep running) by default.
	const options::Option* o = options::find("background_mode");
	CHECK(o && o->group == options::RemakeGroup && o->row == 3 && o->def == 0 && options::applied("background_mode"));
	CHECK(options::choices("background_mode").size() == 5 && o && o->max == 5);
	// In front: nothing.
	for (int m = 0; m < 5; ++m) CHECK(options::background(m, true, false).fps == 0 && !options::background(m, true, false).pause);
	// Behind another window: the cap, or the pause.
	CHECK(options::background(0, false, false).fps == 0 && !options::background(0, false, false).pause);
	CHECK(options::background(1, false, false).fps == 60 && options::background(2, false, false).fps == 30 && options::background(3, false, false).fps == 15);
	CHECK(options::background(4, false, false).pause && options::background(4, false, false).fps == 15);
	// A co-op host or guest keeps running for the others: Pause caps the frame rate only.
	CHECK(!options::background(4, false, true).pause && options::background(4, false, true).fps == 15 && options::background(2, false, true).fps == 30);
	// Never a higher rate than the one in front.
	CHECK(options::background(1, false, false, 30).fps == 30 && options::background(3, false, false, 30).fps == 15 && options::background(0, false, false, 30).fps == 0);
	// A stored value out of range reads as the nearest choice.
	CHECK(options::background(9, false, false).pause && options::background(-1, false, false).fps == 0);
}

EI_TEST_CASE(testSharperArtworkOption, "opt-in sharper artwork setting") {
	const options::Option* Art = options::find("sharper_art");
	CHECK(Art && Art->group == options::ScreenGroup && Art->row == 12 && Art->def == 0);
	CHECK(options::applied("sharper_art") && !options::live("sharper_art"));
	CHECK(options::choices("sharper_art") == (std::vector<std::string>{"Off", "On"}));
	CHECK(options::parse("sharper_art=1\n").at("sharper_art") == 1);
	CHECK(options::platformDefaults(false).at("sharper_art") == 0);
	CHECK(options::platformDefaults(true).at("sharper_art") == 0);
}

EI_TEST_CASE(testCdCameraProfile, "CD camera input defaults and saved preferences") {
	const auto fresh = options::parse("show_fps=1\n", options::platformDefaults(false));
	CHECK(fresh.at("power_kbd") == 23);  // 23 / 50 = CD 1.06 keyboard power 0.46
	CHECK(fresh.at("scroll_border") == 1 && fresh.at("rubber_select") == 3);
	const auto saved = options::parse("power_kbd=25\nscroll_border=5\nrubber_select=2\n", fresh);
	CHECK(saved.at("power_kbd") == 25 && saved.at("scroll_border") == 5 && saved.at("rubber_select") == 2);
}

EI_TEST_CASE(testBorderlessDefault, "new desktop profiles default to borderless fullscreen") {
	const auto defaults = options::platformDefaults(false);
	CHECK(defaults.at("display_mode") == 2);
	CHECK(options::parse("[options]\nshow_fps=1\n", defaults).at("display_mode") == 2);
	for (int mode : {0, 1, 2}) {
		const options::Values saved{{"display_mode", mode}};
		CHECK(options::parse(options::serialize(saved), defaults).at("display_mode") == mode);
	}
}

EI_TEST_CASE(testFrameGenerationWindow, "DLSS frame generation never runs in exclusive fullscreen") {
	// CL-163: Alt+Tab crashed Streamline's present in exclusive fullscreen with frame generation on.
	CHECK(options::windowMode(1, true) == 2 && options::windowMode(1, false) == 1);
	CHECK(options::windowMode(0, true) == 0 && options::windowMode(2, true) == 2 && options::windowMode(2, false) == 2);
}

EI_TEST_CASE(testOptionsTable, "options table and file") {
	CHECK(!options::parse("distant_ai=1\n").contains("distant_ai"));
	// The original's table plus the port's applied remake rows; every row is placed once per group.

	// Freeze the55 accepted pre-gamepad option identities, layout and defaults.
	// Adding controller rows must not replace or silently alter an earlier option.
	const options::Option Legacy[] = {
		{"volume_sfx", 0, 100, 1, 0, 100},
		{"volume_stream", 0, 100, 1, 1, 100},
		{"volume_voice", 0, 100, 1, 2, 100},
		{"power_kbd", 0, 100, 30, 7, 23},
		{"power_mouse", 0, 100, 2, 0, 50},
		{"scroll_border", 0, 10, 2, 3, 1},  // CL-259: the CD 1.06 default (was 5)
		{"power_mouse_y", 0, 100, 30, 8, 50},
		{"rubber_select", 0, 10, 30, 9, 3},  // CL-259: the CD 1.06 default (was 2)
		{"marks", 1, 2, 30, 0, 1},
		{"footprints", 1, 2, 30, 1, 1},
		// GitHub #244: the green triangle under the selected units has its row again (Interface), with the same default.
		{"select_type", 1, 2, 17, 6, 0},
		{"show_path", 1, 2, 30, 3, 1},
		{"brightness", 0, 100, 12, 9, 50},
		{"contrast", 0, 100, 12, 10, 50},
		{"gamma", 0, 100, 12, 11, 50},
		{"show_flying_hp", 1, 2, 17, 1, 1},
		{"show_tutorial", 1, 2, 17, 4, 1},
		{"autosave", 1, 2, 18, 1, 1},
		{"tooltip_time", 0, 20, 30, 10, 2},
		{"switch_filters", 1, 2, 30, 11, 1},
		{"camera_reverse_x", 1, 2, 2, 1, 0},
		{"camera_reverse_y", 1, 2, 2, 2, 0},
		{"reverse_stereo", 1, 2, 30, 5, 0},
		{"difficulty", 1, 2, 18, 0, 0},
		{"cave_echo", 1, 2, 30, 6, 1},
		{"display_mode", 1, 3, 12, 0, 2},
		{"resolution", 1, 1, 12, 1, 0},
		{"render_scale", 1, 8, 30, 43, 4},
		{"lighting_mode", 1, 4, 28, 1, 0},
		{"rtx_upscaling", 1, 6, 30, 45, 0},
		{"pt_ray_reconstruction", 1, 3, 28, 2, 2},
		{"fps_limit", 1, 8, 12, 5, 0},
		{"vsync", 1, 2, 12, 6, 1},  // three choices until 2026-11-13: Adaptive did the same as On and was removed (owner)
		{"show_fps", 1, 2, 12, 7, 0},
		{"character_buff_icons", 1, 2, 17, 2, 1},
		{"enemy_hp_bars", 1, 3, 17, 0, 2},
		{"sp_full_xp", 1, 3, 18, 4, 0},
		{"revive", 1, 2, 18, 5, 1},
		{"sp_death_notice", 1, 2, 30, 26, 1},
		{"merc_travel", 1, 2, 18, 6, 0},
		{"armor_formula", 1, 2, 18, 10, 0},
		// GitHub #245: press once or hold (the original) is the player's again, under the aimed-strike keys.
		{"aim_press_once", 1, 2, 9, 6, 1},
		{"path_through", 1, 2, 30, 17, 0},
		{"start_zones", 1, 2, 18, 3, 1},
		{"smile_faces", 1, 2, 30, 16, 1},
		{"free_run", 1, 2, 18, 8, 0},
		{"stamina_regen", 1, 2, 18, 9, 0},
		{"direct_fov_first", 1, 13, 16, 6, 5},
		{"direct_fov_third", 1, 13, 16, 7, 3},
		{"direct_mouse_first", 0, 100, 30, 33, 50},
		{"direct_mouse_third", 0, 100, 30, 34, 50},
		{"direct_invert_x", 1, 2, 30, 35, 0},
		{"direct_invert_y", 1, 2, 30, 36, 0},
		{"direct_hints", 1, 3, 17, 5, 1},
		{"cursor_size", 1, 4, 17, 3, 0},
	};
	// Exact first gamepad batch: eight base rows plus six direct-aim rows.
	const options::Option Gamepad[] = {
		{"pad_enabled", 1, 2, 20, 0, 1},
		{"pad_rumble", 0, 100, 20, 1, 70},
		{"pad_deadzone", 0, 40, 20, 2, 13},
		{"pad_cursor_speed", 0, 100, 20, 3, 50},
		{"pad_target_radius", 0, 26, 30, 31, 6},
		{"pad_wheel_pause", 1, 2, 20, 8, 1},
		{"pad_glyphs", 1, 5, 20, 6, 0},
		{"pad_swap_sticks", 1, 2, 20, 7, 0}, {"pad_light", 1, 2, 30, 32, 1}, {"pad_gyro", 1, 2, 20, 9, 0}, {"pad_gyro_sensitivity", 0, 100, 20, 10, 50},
		{"direct_pad_x", 0, 100, 20, 4, 50},
		{"direct_pad_y", 0, 100, 30, 39, 50},
		{"direct_pad_deadzone", 0, 40, 30, 40, 13},
		{"direct_pad_curve", 1, 3, 20, 5, 1},
		{"direct_pad_invert_x", 1, 2, 30, 41, 0},
		{"direct_pad_invert_y", 1, 2, 30, 42, 0},
	};
    // Exact native graphics subset: keep all69 accepted identities/defaults.
    const options::Option Graphics[] = {
        {"gfx_clouds",1,4,15, 0,0}, {"gfx_ssao",1,2,14, 4,1}, {"gfx_contact_shadows",1,2,14, 5,1}
    };
    // The graphics rows with a real Unreal counterpart (records/gfx-settings-compare.txt), Godot's pages and rows.
    const options::Option GfxRows[] = {{"auto_graphics", 1, 2, 30, 4, 1}, {"graphics_preset", 1, 9, 0, 0, 0}, {"auto_vram", 1, 2, 31, 5, 1}, {"q_aa", 1, 6, 30, 44, 5}, {"gfx_hd_textures", 1, 2, 0, 5, 1}, {"gfx_materials", 1, 2, 13, 0, 1}, {"gfx_sharp_units", 1, 2, 13, 1, 1}, {"gfx_detailed_heads", 1, 2, 13, 2, 1}, {"gfx_sky", 1, 2, 13, 3, 1}, {"gfx_far_view", 1, 2, 0, 10, 1}, {"q_aniso", 1, 5, 13, 4, 4}, {"gfx_ambient_wildlife", 1, 2, 13, 5, 1}, {"gfx_ambient_particles", 1, 2, 13, 6, 1}, {"gfx_terrain", 1, 3, 0, 6, 1}, {"gfx_wind", 1, 2, 22, 2, 1}, {"gfx_soft_ground", 1, 2, 22, 3, 1}, {"gfx_ground_contact", 1, 2, 22, 4, 1}, {"gfx_terrain_cliffs", 1, 2, 22, 5, 1}, {"gfx_terrain_surface", 1, 2, 22, 6, 0}, {"gfx_firelight", 1, 2, 14, 0, 1}, {"gfx_torch_glow", 1, 2, 14, 1, 1}, {"gfx_lava_light", 1, 2, 14, 2, 1}, {"gfx_foliage_light", 1, 2, 14, 3, 1}, {"gfx_volumetric", 1, 2, 0, 8, 1}, {"gfx_bloom", 1, 2, 14, 6, 1}, {"figure_lighting", 1, 2, 14, 7, 0}, {"gfx_depth_of_field", 1, 2, 0, 9, 1}, {"q_shadows", 1, 4, 0, 4, 3}, {"rt_shadows", 1, 2, 28, 0, 0}, {"rt_gi", 1, 2, 30, 51, 1}, {"q_rt_lighting", 1, 3, 0, 3, 0}, {"pt_accumulation", 1, 2, 28, 4, 0}, {"pt_restir", 1, 2, 28, 5, 0}, {"pt_target_fps", 1, 4, 28, 6, 0}, {"pt_sharc", 1, 2, 28, 7, 0}, {"pt_refraction", 1, 2, 28, 8, 0}, {"gfx_water", 1, 2, 23, 0, 1}, {"gfx_water_reflections", 1, 4, 0, 7, 3}, {"gfx_water_interaction", 1, 2, 23, 1, 1}, {"gfx_water_caustics", 1, 2, 23, 2, 1}, {"gfx_water_current", 1, 2, 23, 3, 1}, {"gfx_water_waves", 1, 2, 23, 4, 1}, {"gfx_waterfalls", 1, 2, 23, 5, 1}, {"gfx_weather_surfaces", 1, 2, 15, 2, 1}, {"gfx_heat_haze", 1, 2, 15, 5, 1}, {"gfx_soft_particles", 1, 2, 15, 6, 1}, {"gfx_lit_particles", 1, 2, 15, 7, 1}, {"gfx_severed_limbs", 1, 2, 18, 11, 1}, {"gfx_rain_puddles", 1, 2, 15, 3, 1}, {"gfx_cloud_shadows", 1, 2, 15, 1, 1}, {"gfx_weather_mist", 1, 2, 15, 4, 1}, {"gfx_weather_sand", 1, 2, 15, 8, 1}, {"gfx_fire_burns", 1, 2, 15, 9, 1}};
	CHECK(std::size(Legacy) == 55 && std::size(Gamepad) == 17);
	const options::Option Path[]={{"pt_mode",1,4,30, 50,0}};
	const options::Option Fsr[] = {{"fsr_upscaling", 1, 3, 30, 46, 0}, {"fsr_quality", 1, 4, 30, 47, 1}, {"fsr_frame_generation", 1, 3, 30, 48, 0}, {"rtx_frame_generation", 1, 2, 30, 49, 0}};
    CHECK(std::size(Path)==1);
    const options::Option Vegetation[]={{"gfx_grass",1,2,22, 0,1},{"gfx_vegetation_interaction",1,2,22, 1,0}};
	// GameData.OPTIONS rows of the player's controls, exactly as the remake's.
	const options::Option Controls[] = {{"auto_exit", 1, 2, 18, 7, 0}, {"spell_double_tap_self", 1, 2, 30, 23, 1}, {"cam_follow", 1, 2, 16, 3, 1},
		{"cam_pan_speed", 0, 100, 16, 5, 50}, {"cam_rotate_speed", 0, 100, 30, 13, 50}, {"cam_zoom_speed", 0, 100, 30, 14, 50}};
	// GameData.OPTIONS "mechanism_motion" (levers.gd LeverSystem._fast).
	const options::Option Mechanism[] = {{"mechanism_motion", 1, 2, 30, 27, 0}};
	// GameData.OPTIONS: the camera, view, interface and gameplay rows (test_unreal_port_extras).
	const options::Option ViewRows[] = {{"camera_style", 1, 2, 16, 0, 1}, {"cam_see_through", 1, 2, 16, 4, 1}, {"village_start_view", 1, 2, 30, 15, 0}, {"cam_wasd", 1, 2, 16, 1, 1},
		{"control_mode", 1, 4, 16, 2, 0}, {"character_light", 1, 3, 16, 8, 0}, {"direct_first_person_actions", 1, 2, 30, 37, 1}, {"selection_glow", 1, 3, 30, 38, 0},
		{"confine_mouse", 1, 2, 12, 8, 1}, {"item_icon_fit", 1, 2, 30, 19, 1}, {"ui_active_buttons", 1, 2, 30, 20, 1}, {"skill_reset_button", 1, 2, 30, 21, 1}, {"original_rune_layout", 1, 2, 30, 22, 1},
		{"hide_remake_hints", 1, 2, 30, 24, 0}, {"show_player_status", 1, 2, 30, 25, 1}, {"unit_fog", 1, 2, 18, 2, 1}, {"esc_menu_rise", 1, 2, 30, 29, 0}, {"discord_presence", 1, 2, 11, 2, 1}};
	// GameData.OPTIONS: the co-op group (the Multiplayer screen's settings).
	const options::Option Coop[] = {{"coop_full_xp", 1, 3, 19, 0, 1}, {"coop_scale", 1, 4, 19, 1, 2}, {"coop_share_loot", 1, 2, 19, 2, 1}, {"coop_player_names", 1, 2, 30, 30, 1},
		{"net_upnp", 1, 2, 19, 6, 1}, {"coop_clock", 1, 2, 19, 3, 1}, {"coop_guest_clock", 1, 4, 19, 4, 0}, {"coop_guest_saves", 1, 4, 19, 5, 0}};
	// The Sound page's master volume (owner, 2026-11-16), live, under the sliders; it replaced the sound_on switch.
	const options::Option Sound[] = {{"volume_master", 0, 100, 1, 3, 100}};
	const options::Option Artwork[] = {{"sharper_art", 1, 2, options::ScreenGroup, 12, 0}};
	const options::Option Background[] = {{"background_mode", 1, 5, options::RemakeGroup, 3, 0},  // CL-544
		{"portable_saves", 1, 2, options::RemakeGroup, 4, 0}};  // GitHub #372
	const options::Option Outline[] = {{"hover_outline", 1, 3, options::InterfaceGroup, 7, 1}, {"talk_outline", 1, 2, options::InterfaceGroup, 8, 0}};  // CL-543
	const options::Option Previews[] = {{"travel_previews", 1, 2, options::InterfaceGroup, 9, 1}};  // CL-550
	CHECK(options::live("volume_master") && options::applied("volume_master") && !options::find("sound_on"));
	// An older file's "All sound" off is the master volume at 0; on, or a volume_master line, keeps the slider's value.
	CHECK(options::parse("sound_on=0\n").at("volume_master") == 0 && options::parse("sound_on=1\n").at("volume_master") == 100);
	CHECK(options::parse("sound_on=0\nvolume_master=40\n").at("volume_master") == 40 && options::parse("volume_master=40\nsound_on=0\n").at("volume_master") == 40);
	CHECK(options::parse("").at("volume_master") == 100 && options::parse("volume_master=250\n").at("volume_master") == 100);
	CHECK(options::serialize(options::parse("sound_on=0\n")).find("sound_on") == std::string::npos);
	CHECK(options::table().size() == std::size(Artwork) + std::size(Sound) + std::size(Fsr) + std::size(GfxRows) + std::size(Legacy) + std::size(Gamepad) + std::size(Graphics)+std::size(Path)+std::size(Vegetation)+std::size(Controls)+std::size(Mechanism)+std::size(ViewRows)+std::size(Coop)+std::size(Background)+std::size(Outline)+std::size(Previews));
	std::set<std::string> ExpectedNames, ActualNames;
    size_t TableIndex=0;
	const auto Verify = [&](const auto& Expected, bool IsGamepad) {
		for (const options::Option& Row : Expected) {
			CHECK(ExpectedNames.insert(Row.name).second);
            CHECK(TableIndex<options::table().size());
            if(TableIndex<options::table().size())CHECK(std::string(options::table()[TableIndex].name)==Row.name);
            ++TableIndex;
			const options::Option* Actual = options::find(Row.name);
			CHECK(Actual != nullptr);
			if (!Actual) continue;
			CHECK(Actual->kind == Row.kind && Actual->max == Row.max && Actual->group == Row.group
				&& Actual->row == Row.row && Actual->def == Row.def);
			CHECK(options::defaults().at(Row.name) == Row.def);
			if (IsGamepad) CHECK(options::applied(Row.name) && !options::live(Row.name));
		}
	};
	Verify(Legacy, false);
	Verify(Gamepad, true);
    Verify(Graphics,false);
    Verify(Path,false);
    Verify(Vegetation,false);
    Verify(Controls,false);
    Verify(Mechanism,false);
    Verify(ViewRows,false);
	Verify(GfxRows, false);
	Verify(Coop, false);
	Verify(Fsr, false);
	Verify(Sound, false);
	Verify(Artwork, false);
	Verify(Background, false);
	Verify(Outline, false);
	Verify(Previews, false);
	CHECK(options::applied("travel_previews") && options::choices("travel_previews").size() == 2);
	CHECK(options::applied("hover_outline") && options::choices("hover_outline").size() == 3);
	CHECK(options::applied("talk_outline") && options::choices("talk_outline").size() == 2);
	// GitHub #293 (Q-95): the figure lighting row, Strong (the coefficient 2.0) by default, Moderate 1.0.
	CHECK(options::applied("figure_lighting") && !options::live("figure_lighting") && options::choices("figure_lighting").size() == 2);
	CHECK(options::defaults().at("figure_lighting") == 0);
	CHECK(options::parent(options::CoopGroup) == -1);  // a tab of its own (Multiplayer) since 2026-11-13
	CHECK(options::choices("coop_scale").size() == 4 && options::choices("coop_guest_clock").size() == 4 && options::choices("coop_guest_saves").size() == 4 && options::choices("coop_full_xp").size() == 3);
    CHECK(options::applied("mechanism_motion") && !options::live("mechanism_motion"));
    for(const auto& Row:Controls)CHECK(options::applied(Row.name) && !options::live(Row.name));
    CHECK(options::choices("auto_exit").size()==2 && options::choices("spell_double_tap_self").size()==2 && options::choices("cam_follow").size()==2);
    for(const auto& Row:Vegetation)CHECK(options::applied(Row.name) && !options::live(Row.name));
    CHECK(options::applied("pt_mode") && !options::live("pt_mode"));
    CHECK(std::size(Graphics)==3);
    for(const auto& Row:Graphics)CHECK(options::applied(Row.name) && !options::live(Row.name));
	for (const options::Option& Row : options::table()) CHECK(ActualNames.insert(Row.name).second);
	CHECK(ActualNames == ExpectedNames);
	// GH-345. Existing profiles keep the protection. A player's opt-out survives a save.
	CHECK(options::parse("q_shadows=3\n").at("auto_vram") == 1);
	const auto unlimited = options::parse("auto_vram=0\nq_shadows=3\ngfx_hd_textures=1\n");
	CHECK(options::parse(options::serialize(unlimited)).at("auto_vram") == 0);
	CHECK((options::choices("auto_vram") == std::vector<std::string>{"Off", "On"}));

	std::map<std::pair<int, int>, int> placed;
	for (const options::Option& o : options::table()) ++placed[{o.group, o.row}];
	bool once = true;
	for (const auto& [at, n] : placed) once = once && n == 1;
	CHECK(once);
	const options::Option* v = options::find("volume_voice");
	CHECK(v && v->kind == 0 && v->max == 100 && v->group == 1 && v->row == 2 && v->def == 100);
	CHECK(options::find("difficulty") && options::find("difficulty")->group == options::GameplayGroup);
	CHECK(options::applied("scroll_border") && options::applied("autosave") && options::applied("tooltip_time") && options::applied("gamma"));
	// Every row of the table is applied (the last six: select_type, show_path,
	// switch_filters, difficulty, reverse_stereo and cave_echo).
	bool all = true;
	// No grey rows are left: net_websocket and pt_denoiser, which nothing here could apply, were removed (owner, 2026-11-13).
	for (const options::Option& o : options::table()) all = all && options::applied(o.name);
	CHECK(options::applied("coop_share_loot"));
	CHECK(all && !options::applied("phys_interp"));
	// aim_press_once (Game._key_action cs_*): a press arms its aim, the same key
	// disarms it, another switches, nothing without a selection.
	CHECK(options::find("aim_press_once") && options::find("aim_press_once")->def == 1 && options::find("path_through")->def == 0 && options::find("start_zones")->group == 18);
	CHECK(options::aimPress(-1, 2, true) == 2 && options::aimPress(2, 2, true) == -1 && options::aimPress(2, 4, true) == 4 && options::aimPress(-1, 3, false) == -1);
	// smile_faces (on), free_run and stamina_regen (off) as the remake's defaults; free_running.
	CHECK(options::find("smile_faces")->def == 1 && options::find("free_run")->def == 0 && options::find("stamina_regen")->row == 9);
	CHECK(options::freeRunning(true, false, false, true) && options::freeRunning(false, true, true, false) && !options::freeRunning(false, true, true, true)
		&& !options::freeRunning(false, false, true, false) && !options::freeRunning(false, true, false, false));
	CHECK(options::applied("show_path") && options::applied("reverse_stereo") && options::applied("cave_echo") && options::applied("difficulty"));
	CHECK(options::applied("volume_sfx") && options::applied("select_type") && options::live("show_fps") && !options::live("autosave"));
	CHECK(options::choices("cave_echo").size() == 2 && options::choices("footprints").empty());
	CHECK(options::choices("fps_limit").size() == 8 && options::fpsLimit(2) == 60 && options::fpsLimit(7) == -1 && options::fpsLimit(0) == 0);
	// Screen's resolution and render scale (GameData.resolutions, RENDER_SCALES, _apply_window).
	CHECK(options::live("resolution") && options::live("render_scale") && options::choices("render_scale").size() == 8);
	CHECK(options::applied("lighting_mode") && options::live("lighting_mode"));
	CHECK(options::defaults().at("lighting_mode") == 0 && options::find("lighting_mode")->group == options::PathGroup && options::find("lighting_mode")->row == 1);
	CHECK(options::find("enemy_hp_bars")->group == options::InterfaceGroup && options::find("enemy_hp_bars")->row == 0);
	// GitHub #245: aim_press_once had no row, so the original's hold-to-aim could not be chosen. It stands on the
	// aimed-strike keys' page (9), below the six keys, and keeps its default.
	CHECK(options::find("aim_press_once")->group == 9 && options::find("aim_press_once")->row == 6 && options::find("aim_press_once")->def == 1);
	for (const options::Action& a : options::actions()) CHECK(!(a.group == 9 && a.row == 6));
	// GitHub #244: the 2026-11-13 menu left the selection marker (SelectionType) without a row, so a player could
	// not switch the green triangle on. It stands on Interface under its original label and tip, off by default.
	CHECK(options::find("select_type")->group == options::InterfaceGroup && options::find("select_type")->row == 6
		&& options::find("select_type")->kind == 1 && options::find("select_type")->max == 2 && options::find("select_type")->def == 0);
	CHECK(options::defaults().at("enemy_hp_bars") == 2 && options::applied("enemy_hp_bars") && !options::live("enemy_hp_bars"));
	CHECK((options::choices("enemy_hp_bars") == std::vector<std::string>{"Off", "Auto", "Always"}));
	CHECK((options::choices("lighting_mode") == std::vector<std::string>{"Lumen", "ReSTIR GI", "ReSTIR PT", "Real-time PT"}));
	for (int mode = 0; mode <= 3; ++mode)
		CHECK(options::parse(options::serialize({{"lighting_mode", mode}})).at("lighting_mode") == mode);
	CHECK(options::defaults().at("render_scale") == 4 && options::renderScale(4) == 1.0f && options::renderScale(0) == 0.5f && options::renderScale(9) == 2.0f);
	const std::vector<options::Size> res = options::resolutions({2560, 1440});
	auto is = [](const options::Size& s, int w, int h) { return s.w == w && s.h == h; };
	CHECK(res.size() == 13 && is(res[0], 2560, 1440) && is(res[1], 800, 600) && is(res.back(), 2560, 1080));
	CHECK(options::resolutions({1920, 1080}).size() == 10);
	{
		// CL-637: this machine's layout, a portrait 2160 x 3840 primary at 0,0 and a 3840 x 2160 screen to its left.
		const std::vector<options::ScreenRect> screens = {{0, 0, 2160, 3840}, {-3840, 920, 0, 3080}};
		CHECK(options::screenAt(screens, -3800 + 640, 920 + 360) == 1);  // a 1280 x 720 window on the landscape screen
		CHECK(options::screenAt(screens, 1080, 1920) == 0);
		CHECK(options::screenAt(screens, -1000, 500) == 1);  // in neither: the nearest (420 px above the landscape one)
		CHECK(options::screenAt(screens, -100, 500) == 0);   // in neither: 100 px left of the primary
		CHECK(options::screenAt(screens, 0, 500) == 0);                  // the primary's left edge is its own
		CHECK(options::screenAt({}, 0, 0) == -1);
	}
	CHECK(options::resolutionCode(res, 0) == 0 && options::resolutionCode(res, 3) == 12800720 && options::resolutionIndex(res, 12800720) == 3);
	CHECK(options::resolutionIndex(res, 38402160) == 0 && options::resolutionIndex(res, 0) == 0);  // a size the monitor lacks: native
	CHECK(options::parse("resolution=12800720\n").at("resolution") == 12800720 && options::parse("render_scale=12\n").at("render_scale") == 7);
	CHECK(options::viewScale(4, 0, {1280, 720}, {2560, 1440}) == 1.0f && options::viewScale(4, 1, {1280, 720}, {2560, 1440}) == 0.5f);
	CHECK(options::viewScale(0, 2, {1280, 720}, {2560, 1440}) == 0.25f && options::viewScale(7, 1, {2560, 1440}, {2560, 1440}) == 2.0f);
	CHECK(options::actions().size() == 74 && options::actions()[3].group == 3 && options::actions()[3].row == 6);
	// The file: defaults, then known names; values clamped; junk skipped.
	const options::Values d = options::defaults();
	CHECK(d.at("volume_sfx") == 100 && d.at("display_mode") == 2 && d.at("armor_formula") == 0);
	const options::Values p = options::parse("volume_sfx=0\r\nshow_fps=5\nnope=3\nvsync=x\nbad\nscroll_border=7\n");
	CHECK(p.at("volume_sfx") == 0 && p.at("show_fps") == 1 && p.at("vsync") == 1 && p.at("scroll_border") == 7 && !p.count("nope"));
	CHECK(options::parse(options::serialize(p)) == p);
	CHECK(options::serialize(p).find("volume_sfx=0\n") != std::string::npos);
	// Tabs and sections.
	CHECK(options::TabCount == 10 && options::TabOrder[0] == options::ScreenGroup && options::TabOrder[1] == 0 && options::TabOrder[9] == options::RemakeGroup);
	CHECK(options::nextTab(options::ScreenGroup, -1) == options::RemakeGroup && options::nextTab(options::RemakeGroup, 1) == options::ScreenGroup && options::nextTab(options::ScreenGroup, 1) == 0);
	CHECK(options::parent(options::GameplayGroup) == -1 && options::parent(3) == 2);
	CHECK(options::groups()[options::GameplayGroup] == "r_game" && options::groups()[options::ScreenGroup] == "screen");
}

EI_TEST_CASE(testOptionTabLinks, "options: ten tabs, every page under one, a row for each thing, hidden keys kept, followers") {
	using namespace options;
	// Owner, 2026-11-13: the menu is the port's own, not the original's eleven pages with the remake's sections hung on.
	CHECK(TabCount == 10);
	const std::set<int> tabs(std::begin(TabOrder), std::end(TabOrder));
	CHECK(tabs.size() == 10 && !tabs.count(HiddenGroup));
	for (const int tab : TabOrder) CHECK(parent(tab) == -1);
	// Every link stands on a row no option or key holds, on a tab or a page under one, and opens its page alone.
	std::set<std::pair<int, int>> places;
	std::set<int> opened;
	for (const PageLink& l : Links) {
		CHECK(l.row >= 0 && l.row < Rows && places.insert({l.page, l.row}).second && opened.insert(l.to).second);
		for (const Option& op : table()) CHECK(!(op.group == l.page && op.row == l.row));
		for (const Action& a : actions()) CHECK(!(a.group == l.page && a.row == l.row));
		CHECK(parent(l.to) == l.page && !tabs.count(l.to));
		int top = l.page, steps = 0;
		while (parent(top) >= 0 && steps++ < 4) top = parent(top);
		CHECK(tabs.count(top) == 1);
		// A page under a tab keeps row 13 for its « row.
		if (!tabs.count(l.page)) CHECK(l.row != BackRow);
	}
	// Every option stands on a tab or on a page a link opens, or has no row.
	std::map<int, int> rows;
	for (const Option& op : table()) {
		CHECK(op.group == HiddenGroup || tabs.count(op.group) || opened.count(op.group));
		if (op.group != HiddenGroup) {
			CHECK(op.row >= 0 && op.row < (tabs.count(op.group) ? Rows : BackRow));
			++rows[op.group];
		}
	}
	for (const Action& a : actions()) CHECK((tabs.count(a.group) || opened.count(a.group)) && a.row < (tabs.count(a.group) ? Rows : BackRow));
	// The pages whose rows moved away hold nothing and nothing opens them: first / third person, controller aiming.
	CHECK(!rows.count(DirectGroup) && !rows.count(DirectPadGroup) && !opened.count(DirectGroup) && !opened.count(DirectPadGroup));
	// What a player meets first, the tabs' rows: fewer than half of the 166 keys.
	int front = 0, hidden = 0;
	for (const Option& op : table()) {
		front += tabs.count(op.group) ? 1 : 0;
		hidden += op.group == HiddenGroup ? 1 : 0;
	}
	CHECK(front <= 80 && hidden >= 40 && front + hidden < int(table().size()));
	// A key without a row keeps its stored value (an options file, a test switch): it is not shown, not switched off.
	const Values kept = parse("cave_echo=0\nmarks=0\nesc_menu_rise=1\n");
	CHECK(find("cave_echo")->group == HiddenGroup && kept.at("cave_echo") == 0 && kept.at("marks") == 0 && kept.at("esc_menu_rise") == 1);
	CHECK(serialize(kept).find("cave_echo=0\n") != std::string::npos && applied("cave_echo") && applied("esc_menu_rise"));
	// One row for what several keys did: the lead has a row, its followers none, and they are of one kind and range.
	int led = 0;
	for (const Option& op : table()) {
		for (const std::string& name : followers(op.name)) {
			const Option* f = find(name);
			CHECK(f && f->group == HiddenGroup && op.group != HiddenGroup && f->kind == op.kind && f->max == op.max);
			CHECK(followers(name).empty());
			++led;
		}
	}
	CHECK(led == 11);
	CHECK((followers("power_mouse") == std::vector<std::string>{"power_mouse_y", "direct_mouse_first", "direct_mouse_third"}));
	CHECK((followers("camera_reverse_y") == std::vector<std::string>{"direct_invert_y", "direct_pad_invert_y"}) && followers("vsync").empty());
	// Where the things a player looks for stand.
	CHECK(find("difficulty")->group == GameplayGroup && find("autosave")->group == GameplayGroup && find("show_tutorial")->group == InterfaceGroup);
	CHECK(find("q_rt_lighting")->group == 0 && find("rt_shadows")->group == PathGroup);
	CHECK(find("confine_mouse")->group == ScreenGroup && find("discord_presence")->group == RemakeGroup && find("gfx_severed_limbs")->group == GameplayGroup);
	CHECK(find("direct_fov_first")->group == CameraGroup && find("direct_pad_x")->group == GamepadGroup && find("graphics_preset")->row == 0);
	CHECK(find("pt_mode")->group == HiddenGroup && find("rt_gi")->group == HiddenGroup && find("q_rt_lighting")->group == 0);
	CHECK(parent(FsrGroup) == -1 && parent(PathGroup) == 0 && parent(AdvancedGroup) == 0 && parent(WaterGroup) == AdvancedGroup);
	CHECK(parent(5) == 2 && parent(DirectKeysGroup) == 2 && parent(PadButtonsGroup) == GamepadGroup);
}

EI_TEST_CASE(testDirectCameraOptions, "direct camera preferences and section navigation") {
	// Camera is a tab; the first / third person page gave its rows to Camera and Controls (2026-11-13).
	CHECK(options::parent(options::CameraGroup) == -1 && options::parent(options::DirectGroup) == -1);
	const auto defaults = options::defaults();
	CHECK(defaults.at("direct_fov_first") == 5 && defaults.at("direct_fov_third") == 3);
	CHECK(defaults.at("direct_mouse_first") == 50 && defaults.at("direct_mouse_third") == 50);
	CHECK(defaults.at("direct_invert_x") == 0 && defaults.at("direct_invert_y") == 0);
	const auto fov = options::choices("direct_fov_first");
	CHECK(fov.size() == 13 && fov[5] == "75°" && options::choices("direct_fov_third")[3] == "65°");
	const auto edited = options::parse("direct_fov_first=12\ndirect_fov_third=4\ndirect_mouse_first=87\ndirect_mouse_third=23\ndirect_invert_y=1\n");
	CHECK(options::parse(options::serialize(edited)) == edited);
	CHECK(edited.at("direct_fov_first") == 12 && edited.at("direct_mouse_first") == 87 && edited.at("direct_invert_y") == 1);
	for (const char* name : {"direct_fov_first", "direct_fov_third", "direct_mouse_first", "direct_mouse_third", "direct_invert_x", "direct_invert_y"}) {
		// The two fields of view stand on Camera; the mouse and invert keys follow the Controls rows.
		CHECK(options::find(name)->group == (std::string(name).rfind("direct_fov", 0) == 0 ? options::CameraGroup : options::HiddenGroup) && options::applied(name));
		CHECK(!options::live(name));  // applied together on the screen's accept; cancel drops them
	}
}

EI_TEST_CASE(testOptionsKeys, "options key map") {
	const options::KeyMap defaults = {{"run", {"Z"}}, {"walk", {"X"}}, {"camera_up", {"W", "Up"}}, {"obj", {"Tab"}}};
	options::KeyMap m = defaults;
	// A free key: the action's keys replaced by it.
	CHECK(options::assign(m, "camera_up", "I").empty() && (m["camera_up"] == std::vector<std::string>{"I"}));
	// Another action's key: it leaves that action.
	CHECK(options::assign(m, "run", "X") == "walk" && (m["run"] == std::vector<std::string>{"X"}) && m["walk"].empty());
	// Its own key: nothing changes.
	CHECK(options::assign(m, "run", "X").empty() && m["run"].size() == 1);
	CHECK(options::owner(m, "Tab") == "obj" && options::owner(m, "Z").empty());
	// AUD-902dfe4: a modifier's right-hand key takes the action's left one away (the direct bindings answer to both).
	for (const auto& [left, right] : std::vector<std::pair<std::string, std::string>>{{"LeftShift", "RightShift"}, {"LeftControl", "RightControl"}, {"LeftAlt", "RightAlt"}}) {
		options::KeyMap mods = {{"direct_sprint", {left}}, {"direct_attack", {"LeftMouseButton"}}};
		CHECK(options::assign(mods, "direct_attack", right) == "direct_sprint" && mods["direct_sprint"].empty()
			&& (mods["direct_attack"] == std::vector<std::string>{right}));
		mods = {{"direct_sprint", {right}}, {"direct_attack", {"LeftMouseButton"}}};
		CHECK(options::assign(mods, "direct_attack", left) == "direct_sprint" && mods["direct_sprint"].empty());
		CHECK(options::owner(mods, right) == "direct_attack");
	}
	{
		// Other keys still compare exactly, and a key in another layout stays.
		options::KeyMap other = {{"direct_sprint", {"LeftShift"}}, {"run", {"RightShift"}}};
		CHECK(options::assign(other, "direct_attack", "RightShift") == "direct_sprint" && (other["run"] == std::vector<std::string>{"RightShift"}));
	}
	const options::KeyMap changed = options::changedKeys(m, defaults);
	CHECK(changed.size() == 3 && !changed.count("obj") && changed.count("walk"));
	const std::string text = options::serializeKeys(changed);
	CHECK(text.find("key.walk=\n") != std::string::npos && text.find("key.camera_up=I\n") != std::string::npos);
	// Back from the file (with the options' own lines and junk around).
	const options::KeyMap back = options::parseKeys("volume_sfx=3\r\nkey.run=X,X,Y\nkey.nope=Q\nkey.walk=\n" + text);
	CHECK((back.at("run") == std::vector<std::string>{"X"}) && back.at("walk").empty() && !back.count("nope") && (back.at("camera_up") == std::vector<std::string>{"I"}));
	CHECK(options::parse("key.run=X\nvolume_sfx=3\n").at("volume_sfx") == 3);
	CHECK(options::findAction("swarm") && !options::findAction("nope"));
}

EI_TEST_CASE(testOptionsGammaRamp, "options gamma ramp") {
	// 50 / 50 / 50: the identity (the remake hides its layer).
	CHECK(options::gammaRamp(50, 50, 50).identity());
	// Brightness 100: +0.5 on every channel, clamped.
	const options::GammaRamp b = options::gammaRamp(100, 50, 50);
	CHECK(near(b.bright, 0.5f) && near(b.apply(0.2f), 0.7f) && near(b.apply(0.8f), 1.0f));
	// Contrast 100: k 3, off -1 (around 0.5); 0: k 1/3, off 1/3.
	const options::GammaRamp c = options::gammaRamp(50, 100, 50);
	CHECK(near(c.k, 3.0f) && near(c.off, -1.0f) && near(c.apply(0.5f), 0.5f) && near(c.apply(0.6f), 0.8f));
	const options::GammaRamp c0 = options::gammaRamp(50, 0, 50);
	CHECK(near(c0.k, 1.0f / 3.0f) && near(c0.off, 1.0f / 3.0f));
	// Gamma 100: e = 1 / 3.5 (brighter mids); 0: e = 1 / 0.75.
	CHECK(near(options::gammaRamp(50, 50, 100).e, 1.0f / 3.5f) && near(options::gammaRamp(50, 50, 0).e, 1.0f / 0.75f));
	CHECK(options::gammaRamp(50, 50, 100).apply(0.25f) > 0.6f);
}

EI_TEST_CASE(testOptionsLayout, "options layout and hits") {
	// The slider of row 0: (530,163) 150 x 10; the thumb runs 556..654.
	const hud::Rect s = options::sliderRect(0);
	CHECK(near(s.x, 530.0f) && near(s.y, 163.0f) && near(s.w, 150.0f));
	CHECK(near(options::sliderX(s, 0, 100), 556.0f) && near(options::sliderX(s, 100, 100), 654.0f) && near(options::sliderX(s, 50.7f, 100), 605.0f));
	CHECK(options::sliderHit(s, 50, 100, 535, 168) == options::SliderPart::Left);
	CHECK(options::sliderHit(s, 50, 100, 675, 168) == options::SliderPart::Right);
	CHECK(options::sliderHit(s, 50, 100, 610, 161) == options::SliderPart::Thumb);
	CHECK(options::sliderHit(s, 50, 100, 570, 168) == options::SliderPart::Track);
	CHECK(options::sliderHit(s, 50, 100, 570, 180) == options::SliderPart::None);
	CHECK(options::sliderValue(s, 100, 556) == 0 && options::sliderValue(s, 100, 700) == 100 && options::sliderValue(s, 10, 605) == 5);
	float acc = 0;
	CHECK(options::holdStep(acc, 0.05f, 1) == 0 && options::holdStep(acc, 0.05f, 1) == 1 && near(acc, 0.6f));
	CHECK(options::step(0, -1, 3) == 2 && options::step(2, 1, 3) == 0);
	std::map<int, options::Row> rows;
	rows[0] = {options::RowKind::Slider, 50, 100};
	rows[1] = {options::RowKind::Switch};
	rows[4] = {options::RowKind::Keys};
	CHECK(options::hit(250, 540, rows).what == options::Hit::Ok && options::hit(550, 540, rows).what == options::Hit::Cancel);
	const options::HitAt g = options::hit(150, 160 + 24, rows);
	CHECK(g.what == options::Hit::Group && g.index == options::TabOrder[1] && g.index == 0);
	// Ten buttons: nothing below the tenth.
	CHECK(options::hit(150, 160 + 24 * 9, rows).what == options::Hit::Group && options::hit(150, 160 + 24 * 10, rows).what == options::Hit::None);
	CHECK(options::hit(600, 168, rows).what == options::Hit::Slider && options::hit(600, 168, rows).part == options::SliderPart::Thumb);
	CHECK(options::hit(600, 186, rows).what == options::Hit::Switch && options::hit(600, 186, rows).index == 1);
	CHECK(options::hit(300, 260, rows).what == options::Hit::Row && options::hit(300, 260, rows).index == 4);
	CHECK(options::hit(600, 260, rows).what == options::Hit::Row);   // a key row's keys
	CHECK(options::hit(600, 210, rows).what == options::Hit::None);  // no row 2
	CHECK(options::nextRow(4, 1, rows) == 0 && options::nextRow(0, -1, rows) == 4 && options::nextRow(1, 1, rows) == 4);
	CHECK(near(options::boardY(0), 700.0f) && near(options::boardY(1), 480.0f) && near(options::boardY(0.5f), 590.0f));
}

EI_TEST_CASE(testOptionsRemovedRows, "options: net_websocket, pt_denoiser and VSync's Adaptive are gone and older option files still load") {
	// Owner, 2026-11-13: the three did nothing here. Browser-compatible host had no browser build to serve and PT
	// denoising no renderer control (both were drawn grey); Adaptive set the same UGameUserSettings switch as On.
	CHECK(!options::find("net_websocket") && !options::find("pt_denoiser"));
	CHECK(options::choices("net_websocket").empty() && options::choices("pt_denoiser").empty());
	CHECK(!path_presets::tuningRow("pt_denoiser") && path_presets::tuningRow("pt_sharc") && path_presets::tuningRow("pt_refraction"));
	const options::Option* vsync = options::find("vsync");
	CHECK(vsync && vsync->kind == 1 && vsync->max == 2 && vsync->group == options::ScreenGroup && vsync->row == 6 && vsync->def == 1);
	CHECK((options::choices("vsync") == std::vector<std::string>{"Off", "On"}));
	// The path tracing page keeps its rows; the co-op page was repacked with the menu's new layout.
	CHECK(options::find("net_upnp")->group == options::CoopGroup && options::find("coop_clock")->group == options::CoopGroup);
	CHECK(options::find("pt_sharc")->row == 7 && options::find("pt_refraction")->row == 8);
	// Every row left is one the port applies.
	bool applied = true;
	for (const options::Option& o : options::table()) applied = applied && options::applied(o.name);
	CHECK(applied);
	// An options file written before the removal: Adaptive reads as On, the two rows' lines are skipped and not
	// written back, and the lines beside them are kept.
	const options::Values old = options::parse("vsync=2\nnet_websocket=1\npt_denoiser=1\nnet_upnp=0\npt_sharc=1\nfps_limit=7\n");
	CHECK(old.at("vsync") == 1 && !old.count("net_websocket") && !old.count("pt_denoiser"));
	CHECK(old.at("net_upnp") == 0 && old.at("pt_sharc") == 1 && old.at("fps_limit") == 7);
	const std::string saved = options::serialize(old);
	CHECK(saved.find("net_websocket") == std::string::npos && saved.find("pt_denoiser") == std::string::npos && saved.find("vsync=1\n") != std::string::npos);
	CHECK(options::parse("vsync=0\n").at("vsync") == 0 && options::parse("vsync=1\n").at("vsync") == 1 && options::parse("vsync=9\n").at("vsync") == 1);
}

EI_TEST_CASE(testOptionsMergedRows, "options: Display's three rows stand for the seven anti-aliasing, upscaling and frame generation keys") {
	using namespace options;
	using namespace options::merged;
	// Owner, 2026-11-13: one row for the filters and both vendors' upscalers, the chosen one's quality under it, one row
	// for both frame generations. The keys stay; none of them has a row of its own, and no page of FSR rows is left.
	for (const char* name : {"q_aa", "render_scale", "rtx_upscaling", "fsr_upscaling", "fsr_quality", "rtx_frame_generation", "fsr_frame_generation"}) {
		CHECK(key(name) && find(name) && find(name)->group == HiddenGroup && applied(name));
	}
	CHECK(!key("vsync") && !key("pt_ray_reconstruction") && find("pt_ray_reconstruction")->group == PathGroup);
	CHECK(key("pt_mode") && key("rt_gi"));
	std::set<int> display;
	for (const Option& o : table())
		if (o.group == ScreenGroup) display.insert(o.row);
	CHECK(display.size() == 10 && !display.count(MethodRow) && !display.count(QualityRow) && !display.count(FramesRow) && *display.rbegin() == 12);
	CHECK(find("lighting_mode")->group == PathGroup && find("lighting_mode")->row == 1);
	CHECK(MethodRow == 2 && QualityRow == 3 && FramesRow == 4);
	for (const PageLink& l : Links) CHECK(l.page != ScreenGroup && l.to != FsrGroup);
	const std::vector<int> none = {0}, both = {0, 1, 2}, old = {0, 1};
	// What draws the picture: a new profile's TSR; DLSS before FSR; a stored upscaler this computer cannot run is not it.
	Values v = defaults();
	CHECK(method(v, true, both) == Tsr && std::string(qualityKey(Tsr)) == "render_scale");
	v["q_aa"] = 0;
	CHECK(method(v, true, both) == Off);
	v["q_aa"] = 1;
	CHECK(method(v, false, none) == Fxaa);
	v["q_aa"] = 4;
	CHECK(method(v, false, none) == Taa);
	v["rtx_upscaling"] = 3;
	CHECK(method(v, true, both) == Dlss && method(v, false, both) == Taa && std::string(qualityKey(Dlss)) == "rtx_upscaling");
	v["rtx_upscaling"] = 0;
	v["fsr_upscaling"] = 2;
	CHECK(method(v, true, both) == Fsr4 && method(v, true, old) == Taa && method(v, true, none) == Taa);
	v["fsr_upscaling"] = 1;
	CHECK(method(v, false, old) == Fsr31 && std::string(qualityKey(Fsr31)) == "fsr_quality" && std::string(qualityKey(Fsr4)) == "fsr_quality");
	// The choices: the four filters everywhere, an upscaler where it runs.
	CHECK((methods(false, none) == std::vector<int>{Off, Fxaa, Taa, Tsr}));
	CHECK((methods(true, none) == std::vector<int>{Off, Fxaa, Taa, Tsr, Dlss}));
	CHECK((methods(true, both) == std::vector<int>{Off, Fxaa, Taa, Tsr, Dlss, Fsr31, Fsr4}));
	CHECK((methods(false, old) == std::vector<int>{Off, Fxaa, Taa, Tsr, Fsr31}));
	CHECK(std::string(MethodNames[Dlss]) == "NVIDIA DLSS" && std::string(MethodNames[Fsr4]) == "AMD FSR 4" && std::string(FramesNames[NoFrames]) == "Off");
	// A choice writes its keys with the other vendor's upscaler off first, so each write is allowed when it comes.
	const auto writes = [](const std::vector<Write>& w) {
		std::string s;
		for (const Write& one : w) s += std::string(one.key) + "=" + std::to_string(one.value) + " ";
		return s;
	};
	CHECK(writes(setMethod(v, Dlss)) == "fsr_upscaling=0 rtx_upscaling=2 ");
	CHECK(writes(setMethod(v, Fsr4)) == "rtx_upscaling=0 fsr_upscaling=2 ");
	CHECK(writes(setMethod(v, Fsr31)) == "rtx_upscaling=0 fsr_upscaling=1 ");
	CHECK(writes(setMethod(v, Tsr)) == "rtx_upscaling=0 fsr_upscaling=0 q_aa=5 ");
	CHECK(writes(setMethod(v, Taa)) == "rtx_upscaling=0 fsr_upscaling=0 q_aa=4 ");
	CHECK(writes(setMethod(v, Fxaa)) == "rtx_upscaling=0 fsr_upscaling=0 q_aa=1 ");
	CHECK(writes(setMethod(v, Off)) == "rtx_upscaling=0 fsr_upscaling=0 q_aa=0 ");
	// Applied, a choice is the method the row then shows; DLSS's stored mode is kept when it is chosen again.
	for (const int m : methods(true, both)) {
		Values after = v;
		for (const Write& one : setMethod(v, m)) after[one.key] = one.value;
		CHECK(method(after, true, both) == m);
	}
	Values kept = defaults();
	kept["rtx_upscaling"] = 4;
	CHECK(writes(setMethod(kept, Dlss)) == "fsr_upscaling=0 rtx_upscaling=4 ");
	// Frame generation: DLSS's shows while it is stored (it can always be switched off); FSR's where it runs.
	Values f = defaults();
	CHECK(frames(f, both) == NoFrames);
	f["fsr_frame_generation"] = 2;
	CHECK(frames(f, both) == Fsr4Frames && frames(f, old) == NoFrames);
	f["rtx_frame_generation"] = 1;
	CHECK(frames(f, none) == DlssFrames);
	CHECK((framesOffered(false, none) == std::vector<int>{NoFrames}) && (framesOffered(true, old) == std::vector<int>{NoFrames, DlssFrames, Fsr31Frames}));
	CHECK(writes(setFrames(DlssFrames)) == "fsr_frame_generation=0 rtx_frame_generation=1 ");
	CHECK(writes(setFrames(Fsr31Frames)) == "rtx_frame_generation=0 fsr_frame_generation=1 ");
	CHECK(writes(setFrames(Fsr4Frames)) == "rtx_frame_generation=0 fsr_frame_generation=2 ");
	CHECK(writes(setFrames(NoFrames)) == "rtx_frame_generation=0 fsr_frame_generation=0 ");
	for (const int choice : framesOffered(true, both)) {
		Values after = defaults();
		for (const Write& one : setFrames(choice)) after[one.key] = one.value;
		CHECK(frames(after, both) == choice);
	}
	// An options file written before still says what it said: the keys are read as they were.
	const Values file = parse("rtx_upscaling=3\nfsr_quality=2\nrender_scale=2\nq_aa=1\nrtx_frame_generation=1\n");
	CHECK(file.at("rtx_upscaling") == 3 && file.at("fsr_quality") == 2 && file.at("render_scale") == 2 && file.at("q_aa") == 1);
	CHECK(method(file, true, both) == Dlss && method(file, false, none) == Fxaa && frames(file, none) == DlssFrames);
	// The way to a page for a click-through: its tab, then each link's row.
	CHECK(tabOf(WaterGroup) == 0 && tabOf(PathGroup) == 0 && tabOf(5) == 2 && tabOf(GameplayGroup) == GameplayGroup && route(GameplayGroup).empty());
	const std::vector<PageLink> water = route(WaterGroup);
	CHECK(water.size() == 2 && water[0].page == 0 && water[0].to == AdvancedGroup && water[1].page == AdvancedGroup && water[1].to == WaterGroup);
	CHECK(route(PathGroup).size() == 1 && route(PathGroup)[0].row == 12);
	// The path tracing page: the preset, (the link to Display on row 1,) the ray-traced rows, Ray Reconstruction, the
	// renderer's selector, with no gap; the tuning rows after them.
	int at = 0;
	for (const char* name : {"rt_shadows", "lighting_mode", "pt_ray_reconstruction", "", "pt_accumulation", "pt_restir", "pt_target_fps", "pt_sharc", "pt_refraction"}) {
		if (*name) CHECK(find(name)->group == PathGroup && find(name)->row == at);
		++at;
	}
	// Graphics: nine rows a player sets first; grass and clouds stand with their sections.
	int graphics = 0;
	for (const Option& o : table()) graphics += o.group == 0 ? 1 : 0;
	CHECK(graphics == 9 && find("gfx_grass")->group == TerrainGroup && find("gfx_clouds")->group == EffectsGroup && find("graphics_preset")->row == 0);
}

EI_TEST_CASE(testOptionsLightingLadder, "options: one Lighting row for the preset, the global illumination and the original's flat light") {
	using namespace options;
	using namespace options::merged;
	// Owner, 2026-11-13: the four rows that chose the lighting over two pages became one ladder on Graphics.
	// pt_mode and rt_gi keep their keys and their stored values, and have no row.
	for (const char* name : {"pt_mode", "rt_gi"}) CHECK(key(name) && find(name)->group == HiddenGroup && applied(name));
	CHECK(find("q_rt_lighting")->group == 0 && find("q_rt_lighting")->row == 3 && LightingRow == 2);
	// The ray tracing page keeps what the ladder does not say: its own shadows, the renderer's selector, Ray
	// Reconstruction, the link to Display and the tuning rows, with no gap.
	int at = 0;
	for (const char* name : {"rt_shadows", "lighting_mode", "pt_ray_reconstruction", "", "pt_accumulation", "pt_restir", "pt_target_fps", "pt_sharc", "pt_refraction"}) {
		if (*name) CHECK(find(name)->group == PathGroup && find(name)->row == at);
		++at;
	}
	CHECK(PathLinkRow == 3);
	for (const Option& o : table()) CHECK(!(o.group == PathGroup && o.row == PathLinkRow));
	// What the picture is lit by, from the preset the screen displays and the stored global illumination.
	CHECK(lighting(0, 0) == Original && lighting(0, 1) == Lumen);
	CHECK(lighting(3, 0) == PtPerformance && lighting(1, 1) == PtBalanced && lighting(2, 0) == PtQuality);
	CHECK(lightingOfPreset(ei::path_presets::Performance) == PtPerformance && lightingOfPreset(ei::path_presets::Off) == Original);
	CHECK(lightingPreset(PtBalanced) == ei::path_presets::Balanced && lightingPreset(PtQuality) == ei::path_presets::Quality && lightingPreset(Lumen) == 0);
	// Where no preset can run, the ladder offers the two that can.
	CHECK((lightingChoices(false) == std::vector<int>{Original, Lumen}));
	CHECK((lightingChoices(true) == std::vector<int>{Original, Lumen, PtPerformance, PtBalanced, PtQuality}));
	CHECK(std::string(LightingNames[Original]) == "Original light" && std::string(LightingNames[PtQuality]) == "Quality PT");
	// A choice writes its keys in an order where each write is allowed when it comes: the preset lets go of the
	// renderer before the ray-traced rows are set, and the original look puts the shadows out too.
	const auto writes = [](const std::vector<Write>& w) {
		std::string s;
		for (const Write& one : w) s += std::string(one.key) + "=" + std::to_string(one.value) + " ";
		return s;
	};
	CHECK(writes(setLighting(Original)) == "pt_mode=0 rt_gi=0 rt_shadows=0 ");
	CHECK(writes(setLighting(Lumen)) == "pt_mode=0 rt_gi=1 ");
	CHECK(writes(setLighting(PtPerformance)) == "pt_mode=3 ");
	CHECK(writes(setLighting(PtBalanced)) == "pt_mode=1 ");
	CHECK(writes(setLighting(PtQuality)) == "pt_mode=2 ");
	// Applied, a choice is what the ladder then shows (the preset's display value is its stored mode once chosen).
	for (const int choice : lightingChoices(true)) {
		Values after = defaults();
		for (const Write& one : setLighting(choice)) after[one.key] = one.value;
		const int display = ei::path_presets::mode(after.at("pt_mode"));
		CHECK(lighting(display, after.at("rt_gi")) == choice);
		if (choice == Original) CHECK(after.at("rt_shadows") == 0);
	}
	// An options file written before still says what it said, and reads as the ladder's step.
	const Values file = parse("pt_mode=2\nrt_gi=1\nrt_shadows=1\nq_rt_lighting=2\n");
	CHECK(file.at("pt_mode") == 2 && file.at("rt_gi") == 1 && file.at("rt_shadows") == 1 && file.at("q_rt_lighting") == 2);
	CHECK(lighting(ei::path_presets::mode(file.at("pt_mode")), file.at("rt_gi")) == PtQuality);
	// Without a preset of its own the file's lighting is Lumen or the original's, whatever the renderer does.
	const Values plain = parse("rt_gi=0\n");
	CHECK(lighting(0, plain.at("rt_gi")) == Original && lighting(0, defaults().at("rt_gi")) == Lumen);
	// Graphics holds ten rows a player sets and its two links; the ladder's row is free of any option.
	std::set<int> graphics;
	for (const Option& o : table())
		if (o.group == 0) CHECK(graphics.insert(o.row).second);
	CHECK(graphics.size() == 9 && !graphics.count(LightingRow) && !graphics.count(1) && *graphics.rbegin() == 10);
}

EI_TEST_CASE(testOptionsAutoUpscalerNotPersisted, "AUD-9849813: saving another option leaves the automatic upscaler pick unwritten") {
	using namespace ei::options;
	// A fresh profile: the start picked DLSS Quality in memory (rtx_upscaling 2); the player saves a sound change.
	Values store = defaults();
	store["rtx_upscaling"] = 2;
	std::set<std::string> written;
	Values draft = store;
	draft["volume_sfx"] = store["volume_sfx"] == 10 ? 20 : 10;
	for (const auto& [name, value] : draft)
		if (commitWritesRow(name, value, store[name], written)) written.insert(name);
	CHECK(written.count("volume_sfx") && !written.count("rtx_upscaling") && !written.count("fsr_upscaling"));
	const Values saved = persisted(draft, written);
	CHECK(saved.count("volume_sfx") && !saved.count("rtx_upscaling") && !saved.count("fsr_upscaling") && !saved.count("fsr_quality"));
	// Before: the save held rtx_upscaling=2 and fsr_upscaling=0, and the next start's presence check kept them.
	const std::string text = serialize(saved);
	CHECK(text.find("rtx_upscaling=") == std::string::npos && text.find("fsr_upscaling=") == std::string::npos);
	// The player turns the upscaler Off: that is a choice, written and kept.
	draft["rtx_upscaling"] = 0;
	for (const auto& [name, value] : draft)
		if (commitWritesRow(name, value, store[name], written)) written.insert(name);
	CHECK(written.count("rtx_upscaling") && persisted(draft, written).at("rtx_upscaling") == 0);
	// A chosen FSR keeps its quality with it.
	std::set<std::string> fsr{"fsr_upscaling"};
	const Values fsrSaved = persisted(store, fsr);
	CHECK(fsrSaved.count("fsr_upscaling") && fsrSaved.count("fsr_quality") && !fsrSaved.count("rtx_upscaling"));
	// Ordinary rows are written as before, and pt_mode only once written.
	CHECK(commitWritesRow("volume_sfx", 5, 5, {}) && !persisted(store, {}).count("pt_mode"));
}

EI_TEST_CASE(testOptionsFrameGenerationBorderless, "UPS-db36c3c: a stored DLSS-G choice holds Fullscreen borderless only where it can run") {
	using namespace ei::options;
	// RTX 40 with DLSS on: Fullscreen is borderless (CL-163).
	CHECK(windowMode(1, holdsBorderless(1, true, false)) == 2);
	// The profile on another GPU, a build without DLSS-G, or DLSS off: exclusive fullscreen as chosen (before: borderless).
	CHECK(windowMode(1, holdsBorderless(1, false, false)) == 1);
	// No stored choice: as chosen.
	CHECK(windowMode(1, holdsBorderless(0, true, false)) == 1);
	// Generation already ran this session: borderless until the next launch, whatever the row says now.
	CHECK(windowMode(1, holdsBorderless(0, false, true)) == 2);
	// Windowed and borderless are never changed.
	CHECK(windowMode(0, holdsBorderless(1, true, true)) == 0 && windowMode(2, holdsBorderless(0, false, false)) == 2);
}

EI_TEST_CASE(testOptionsReconstructionOffNeedsNoSupport, "UPS-4609869: Ray Reconstruction Off is allowed where Ray Reconstruction is unsupported") {
	using namespace ei::options;
	CHECK(!reconstructionNeedsSupport(ReconstructionOff));
	CHECK(reconstructionNeedsSupport(ReconstructionOn) && reconstructionNeedsSupport(ReconstructionAutomatic));
	// Off never turns it on, so the support it does not need cannot be the reason it is refused.
	CHECK(!reconstruct(ReconstructionOff, 2, false, true) && !reconstruct(ReconstructionOff, 2, true, true));
}
