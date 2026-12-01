#pragma once

#include "CoreMinimal.h"

class AEIPlayGameMode;
class FJsonObject;
class UWorld;

// -EIPlayOverLoad (with -EIPlayGameOver=check -EIPlayEscReload -EIAudioDevice): the report of issue 174 as a smoke
// run. At 30 % of the run the game is saved and ends (GameOver); the check opens the Load screen, whose save is
// chosen two real seconds later with the screen's own check, as a player does. In the loaded level a message box is
// made the way the menu's region error and the Godot import notice make theirs (its sheet held by nothing else), a
// collection is forced and the box is painted for a while.
// Fields: viewport_orphans (widgets of a gone level that only the viewport still holds), viewport_orphans_visible,
// viewport_orphans_removed, over_load_step (5: the whole run), over_load_saved, over_load_sheet_kept.
// -EIKeepWorldWidgets leaves the orphans in the viewport: the behaviour before the fix, for the check's control run.
namespace EIViewportSmoke
{
void Tick(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds, bool bLoaded, const FString& PlayLog);
void Fields(FJsonObject& J, const UWorld* World);
}
