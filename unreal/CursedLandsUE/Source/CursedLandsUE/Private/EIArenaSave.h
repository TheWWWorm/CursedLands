#pragma once
#include "CoreMinimal.h"
#include "EIFormats_arena.h"

namespace EIArenaSave
{
FString Path(int32 Mode);
bool Exists(int32 Mode);
int32 SavedWave(int32 Mode);
// A readable save of a run still being played (ei::arena::resumableSnapshot): the landing's Continue.
bool Resumable(int32 Mode);
bool Encode(const ei::arena::Value& Value, FString& Out);
bool Decode(const FString& Json, ei::arena::Value& Out);
bool Write(int32 Mode, const ei::arena::Run& Run, FString& Error);
// Run::restore validates and migrates atomically, including interrupted combat.
bool Read(int32 Mode, ei::arena::Run& Run, FString& Error);
}
