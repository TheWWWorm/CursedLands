// The arena state/content policy is compiled in its own native unit so the
// campaign decoder unit and its existing include order remain unchanged.
#include "CoreMinimal.h"
THIRD_PARTY_INCLUDES_START
#include "EIFormats_arena.cpp"
#include "EIFormats_arena_content.cpp"
#include "EIFormats_arena_effects.cpp"
#include "EIFormats_arena_terrain.cpp"
THIRD_PARTY_INCLUDES_END
