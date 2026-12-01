#pragma once
#include "CoreMinimal.h"
#include "EIFormats_arena.h"
namespace EIArenaProfile
{
ei::arena::Value Read();
// Called once by a settled expedition battle, never by periodic run saves.
// Written, when given, receives the profile as written (load audit LDP: the caller read it back from the file).
bool Settled(const ei::arena::Run& Run, ei::arena::Value* Written = nullptr);
}
