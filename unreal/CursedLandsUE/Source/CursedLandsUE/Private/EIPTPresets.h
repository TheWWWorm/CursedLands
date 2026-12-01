#pragma once
#include "CoreMinimal.h"
#include "EIFormats_path_presets.h"
class UWorld;
class FJsonObject;

namespace EIPTPresets {
// Normal presets own native responsive PT only after an explicit saved choice.
bool OwnsSaved();
bool SavedOff();
int32 DisplayValue(); // -1 is a UI-only legacy/custom state, never serialized.
const TCHAR* CapabilityBlock(UWorld* World);
const TCHAR* SelectionBlock(UWorld* World);
const TCHAR* LegacyBlock(bool PendingEdit=false);
const TCHAR* Help();
// PathTraceSettings.tuning_enabled: -EIPtTuning (or Godot's --ei-pt-tuning) shows the tuning rows
// and lets their saved values replace what a preset derives.
bool Tuning();
struct FTuning {int32 Accumulation=0,Restir=0,Sharc=0,Refraction=0;};
FTuning SavedTuning();
bool ApplySaved(UWorld* World); // true means the explicit saved preset owns the request, even when unavailable.
void Fields(UWorld* World,FJsonObject& Out);

class FChange {
 ei::path_presets::Transaction Changes;
 std::vector<std::pair<std::string,ei::path_presets::State>> Raw;
 TWeakObjectPtr<UWorld> World;
 bool bActive=false,bPrepared=false;
public:
 bool Apply(int32 Stored,UWorld* InWorld,FString& Error,const FTuning* Tuning=nullptr);
 bool Rollback();
 void Keep();
};
}
