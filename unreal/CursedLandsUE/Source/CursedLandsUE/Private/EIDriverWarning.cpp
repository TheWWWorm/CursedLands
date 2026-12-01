// GitHub #147: the engine's "Known issues with graphics driver" prompt (RHIDetectAndWarnOfBadDrivers, r.WarnOfBadDrivers)
// came up on every start. Once the game has started on an adapter and driver version, they are noted in the profile
// (Saved/EIDriverWarning.txt: the adapter's name, then its driver version); CursedLandsEarly turns the prompt off
// before the next start's renderer when the same adapter still has the same driver. A new driver is checked again.
#include "HAL/FileManager.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RHIGlobals.h"

namespace
{
const FDelayedAutoRegisterHelper NoteDriver(EDelayedRegisterRunPhase::EndOfEngineInit, []
{
	if (GRHIAdapterName.IsEmpty() || GRHIAdapterUserDriverVersion.IsEmpty() || IsRunningCommandlet())
	{
		return;
	}
	const FString Note = GRHIAdapterName + TEXT("\n") + GRHIAdapterUserDriverVersion;
	const FString File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EIDriverWarning.txt"));
	FString Old;
	if (!FFileHelper::LoadFileToString(Old, *File) || Old != Note)
	{
		FFileHelper::SaveStringToFile(Note, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		UE_LOG(LogTemp, Display, TEXT("EIDriverWarning: noted %s driver %s"), *GRHIAdapterName, *GRHIAdapterUserDriverVersion);
	}
});
}
