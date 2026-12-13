#pragma once
#include "CoreMinimal.h"
#include <map>
#include <string>
class UWorld;
class FJsonObject;
namespace EIGraphicsSettings {
struct FValues { int32 Clouds=0;bool AmbientOcclusion=true,ContactShadows=true; };
const FValues& Current();
bool IsOption(const FString& Name);
// The row's state with its requirement chain: the one gate of the map, unit and sky code.
bool On(const char* Name);
int32 Value(const char* Name);
bool AppliesNextZone(const FString& Name);
// GfxPresets.values over the port's defaults.
std::map<std::string,int> PresetValues(int32 Preset);
// The rows that are console variables, at the priority they already hold (a launch keeps its own).
void ApplyRenderer(UWorld* World);
bool Texts(const FString& Name,FString& Label,FString& Help);
const TCHAR* SelectionBlock(const FString& Name,UWorld* World,bool DraftFilter=false);
bool LaunchOwns(const FString& Name);
int32 CloudMode(UWorld* World,bool Outdoors);
bool ProgressivePathTracingActive(UWorld* World);
bool RayTracedOcclusion(UWorld* World);
bool AllowAmbientOcclusion(UWorld* World);
bool AllowContactShadows(UWorld* World);
// Called only after a successful settings write or for a newly begun world.
void ApplySaved(UWorld* World);
void RefreshWorld(UWorld* World);
void Fields(UWorld* World,FJsonObject& Out);
}
