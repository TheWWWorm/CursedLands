#include "CoreMinimal.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <processthreadsapi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// After Alt+Tab Windows 11 may run a background process as EcoQoS (efficiency cores, lower clocks) and ignore its
// timer resolution while its window is covered. A co-op host's delivery to guests is budgeted per frame and its
// simulation per tick, so a slowed background host slowed every guest (2026-11-16). The game opts out of both.
// Returns whether Windows accepted the request (false on Windows before 10 1709 and elsewhere).
bool EIDisableBackgroundThrottling()
{
#if PLATFORM_WINDOWS
	PROCESS_POWER_THROTTLING_STATE State = {};
	State.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
	State.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
	State.StateMask = 0;  // controlled and off: never throttled
	return ::SetProcessInformation(::GetCurrentProcess(), ProcessPowerThrottling, &State, sizeof(State)) != 0;
#else
	return false;
#endif
}
