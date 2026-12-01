#pragma once

#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class UWorld;
class SEIGameSetup;

// PlayerProfileDialog (ui/player_profile_dialog.gd): the name used for multiplayer and autochess, from Options;
// and the in-game Game setup, DifficultyPanel.open(false) without a menu to host it.
namespace EIPlayerName
{
// Opened over every Options layer (AUD-1719080); OnClosed runs once it is gone. Returns its close (empty when
// nothing opened), which tests press as Cancel.
TFunction<void()> Open(UWorld* World, TFunction<void()> OnClosed = {});
// Above the main-menu Options (1005) and its box (1006), as the Game setup (1007).
constexpr int32 Layer = 1007;
// The setup that opened (null when there is no viewport): the test driver presses its controls.
TSharedPtr<SEIGameSetup> OpenSetup(UWorld* World, TFunction<void()> OnClosed = {});
}
