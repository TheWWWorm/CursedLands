#pragma once
#include "CoreMinimal.h"
#include "EIText.h"
namespace EIGamepadSettings {
inline bool Texts(const FString& Name, FString& Label, FString& Help) {
 struct Entry {const TCHAR* Name; const TCHAR* Label; const TCHAR* Help;};
 static const Entry Entries[]={
 {TEXT("pad_enabled"), TEXT("Gamepad"), TEXT("Play with a controller (Xbox, PlayStation, Nintendo, Steam Deck and others). Left stick: move the hero; right stick: turn and zoom the camera; A: act on the highlighted target; X: more actions for it, including aimed strikes; LB / RB: spells and items; Y: pause. Without a controller nothing changes.")},
 {TEXT("pad_rumble"), TEXT("Vibration"), TEXT("Strength of the controller's vibration when your hero is hit, a party member falls or the ground shakes. 0 turns it off.")},
 {TEXT("pad_deadzone"), TEXT("Stick dead zone"), TEXT("How far a stick must move before it counts. Raise it if your hero or the camera drifts by itself.")},
 {TEXT("pad_cursor_speed"), TEXT("Pointer speed"), TEXT("Speed of the controller's pointer in cursor mode and the menus.")},
 {TEXT("pad_target_radius"), TEXT("Target range"), TEXT("How far around the leader the controller looks for a target to highlight (4 to 30 m).")},
 {TEXT("pad_wheel_pause"), TEXT("Pause while a wheel is open"), TEXT("Single player: the game pauses while a controller wheel (spells, items, actions, the target ring) is open. Network games never pause.")},
 {TEXT("pad_glyphs"), TEXT("Button pictures"), TEXT("Which controller's button pictures the prompts show. Automatic follows the controller in use.")},
 {TEXT("pad_swap_sticks"), TEXT("Swap sticks"), TEXT("The right stick moves the hero and the left stick turns the camera.")},
 {TEXT("pad_light"), TEXT("Light bar shows health"), TEXT("Controllers with a light bar (DualSense, DualShock 4): its colour follows the leader's health, from green to red.")},
 {TEXT("pad_gyro"), TEXT("Gyro pointer"), TEXT("Tilt a controller with a gyroscope to move the pointer in cursor mode and the menus. On Android, tilt the handheld itself. Keep it still briefly when first enabled.")},
 {TEXT("pad_gyro_sensitivity"), TEXT("Gyro sensitivity"), TEXT("How far the pointer moves when you tilt the controller or handheld.")},
 {TEXT("direct_pad_x"), TEXT("Horizontal aim speed"), TEXT("Controller horizontal look speed in first and third person.")},
 {TEXT("direct_pad_y"), TEXT("Vertical aim speed"), TEXT("Controller vertical look speed in first and third person.")},
 {TEXT("direct_pad_deadzone"), TEXT("Aim stick deadzone"), TEXT("Deadzone for the look stick, from 5% to 45%. Movement keeps its own deadzone.")},
 {TEXT("direct_pad_curve"), TEXT("Aim response"), TEXT("Linear, precise near the centre, or a stronger response curve for fine aiming.")},
 {TEXT("direct_pad_invert_x"), TEXT("Invert stick horizontal"), TEXT("Reverse horizontal controller look in first and third person.")},
 {TEXT("direct_pad_invert_y"), TEXT("Invert stick vertical"), TEXT("Reverse vertical controller look in first and third person.")},
 {TEXT("action_interact"), TEXT("Act / confirm"), TEXT("Acts on the highlighted target, or clicks at the pointer. Confirms a selected spell or item target.")},
 {TEXT("action_cancel"), TEXT("Cancel / back"), TEXT("Cancels a spell, item or aim being targeted, else stops the selected characters. Closes wheels and menus.")},
 {TEXT("action_context"), TEXT("Target ring"), TEXT("Choose an aimed strike, Use/Steal or Follow. Confirm the target with Act or the attack trigger.")},
 {TEXT("action_pause"), TEXT("Pause"), TEXT("Pauses or resumes the game. In co-op the host assigns pause and speed permissions. Held: normal or fast speed.")},
 {TEXT("action_actions"), TEXT("Spells and actions wheel"), TEXT("Spells, stance, Use/Steal and Follow. In an open wheel: the previous page.")},
 {TEXT("action_items"), TEXT("Items wheel"), TEXT("The belt and the weapons. In an open wheel: the next page.")},
 {TEXT("action_mod"), TEXT("Modifier"), TEXT("Hold while selecting a spell or item to use it immediately. With Pointer, switch perspective; with Quests, switch tactical view.")},
 {TEXT("action_system"), TEXT("Game wheel"), TEXT("Inventory, journal, quests, minimap, message log, quick save and load, tutorial. Its camera page: centre on the leader, camera views 1–4.")},
 {TEXT("action_cursor"), TEXT("Pointer"), TEXT("Switches the pointer on or off: the left stick moves it and A / B click as the mouse buttons.")},
 {TEXT("action_gait"), TEXT("Movement mode"), TEXT("Choose the selected characters' movement mode with either stick: run, walk, sneak or crawl.")},
 {TEXT("action_view"), TEXT("Quests"), TEXT("The quests screen. Held: the journal.")},
 {TEXT("action_menu"), TEXT("Menu"), TEXT("The game menu: save, load, options, exit.")}
 };
 for(const Entry& E:Entries)if(Name==E.Name){Label=EIText::T(E.Label);Help=EIText::T(E.Help);return true;}
 return false;
}
}
