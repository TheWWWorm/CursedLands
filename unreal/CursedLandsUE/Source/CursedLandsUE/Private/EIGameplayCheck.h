#pragma once
class AEIPlayGameMode;
// Opt-in through -EIGameplayCheck=<result.json> (unreal/tools/gameplay_checks.py).
namespace EIGameplayCheck
{
void Tick(AEIPlayGameMode& Mode, float DeltaSeconds);
// A load or an arrival, before the world's first tick.
void AfterStartPlay(AEIPlayGameMode& Mode);
// The world is about to be built; true when a check runs. A figure's measure draws its clip from the rolls.
bool BeforeStartPlay();
}
