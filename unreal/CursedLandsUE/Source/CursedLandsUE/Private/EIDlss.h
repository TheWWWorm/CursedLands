#pragma once
#include "CoreMinimal.h"
class FJsonObject;
namespace EIDlss
{
bool Supported();
bool RayReconstructionSupported();
bool Enabled();
bool RayReconstructionEnabled();
bool EnableLaunchReconstruction();
bool CommandLineOwnsSettings();
const TCHAR* SelectionBlock(bool RayReconstruction = false, int32 FsrVersion = -1, int32 DlssQuality = -1);
int32 EffectiveQuality();
bool Apply(int32 Quality, int32 ReconstructionPreference);
void ApplySaved();
void Fields(FJsonObject& Out);
}
