#pragma once

class AEIPlayGameMode;

// -EICheckpoint=<request json> -EICheckpointOut=<result json> [-EICheckpointRealTime]: replays
// one original-game checkpoint (tools/parity/checkpoints_unreal.py). The request holds the
// original's before variables, the fixture and the steps, never the recorded result.
namespace EICheckpointRunner { void Tick(AEIPlayGameMode& Mode, float DeltaSeconds); }
