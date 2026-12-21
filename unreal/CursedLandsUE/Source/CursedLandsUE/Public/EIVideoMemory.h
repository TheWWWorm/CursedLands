#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include <map>
#include <string>
#include "EIVideoMemory.generated.h"

// CL-545: the operating system's video memory budget for this process and what the process uses now (DXGI
// QueryVideoMemoryInfo, the local segment of the adapter the renderer runs on). False where it cannot be read
// (another platform, the null renderer, no matching adapter).
namespace EIVideoMemory
{
struct FReading
{
	int32 BudgetMb = 0;
	int32 UsageMb = 0;
};
CURSEDLANDSUE_API bool Read(FReading& Out);
// Automation: a reading Read returns instead of the adapter's (unset: the adapter's again).
CURSEDLANDSUE_API void SetTestReading(const TOptional<FReading>& Reading);

// The session's caps (ei::graphics_options::vramStep): the effective shadow quality is the saved one at most ShadowCap,
// and the HD textures are on only while HdTexturesAllowed (EIGraphicsSettings::ApplyRenderer and On). ResetCaps when
// the affected rows or the automatic limits setting change.
CURSEDLANDSUE_API int32 ShadowCap();
CURSEDLANDSUE_API bool HdTexturesAllowed();
CURSEDLANDSUE_API void ResetCaps();
// One check in a play world: lower one step when over budget and tell the local player once in the field log.
// A step waits StepSeconds after the last for the memory to come free. Each seat checks its own
// GPU: there is nothing to share. Returns the step taken (0 none, 1 shadows, 2 HD textures).
constexpr double StepSeconds = 10.0;
CURSEDLANDSUE_API int32 Check(UWorld* World, double Now);
// The active limits, separate from the player's saved choices. Empty for an unaffected row.
CURSEDLANDSUE_API FString LimitValue(const FString& Row);
CURSEDLANDSUE_API FString LimitLabel(const FString& Row);
// The rows' help line: the reading and the current limit.
CURSEDLANDSUE_API FString HelpLine(const FString& Row);
// Options' check mark: true when the values to save ask more of a nearly full memory (ei::graphics_options::vramWarn);
// Message is the question's text.
CURSEDLANDSUE_API bool WarnBeforeSaving(const std::map<std::string, int>& Now, const std::map<std::string, int>& Next, FString& Message);
// Automation: steps taken, notices shown.
CURSEDLANDSUE_API int32 Steps();
CURSEDLANDSUE_API int32 Notices();
}

// Every two seconds in a campaign world (a host's or a guest's: each checks its own GPU), EIVideoMemory::Check.
UCLASS()
class CURSEDLANDSUE_API UEIVideoMemoryWatch : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	FTSTicker::FDelegateHandle Tick;
};
