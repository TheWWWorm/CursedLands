#include "CoreMinimal.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#define EI_WIKILIBRARY_WINDOWS_INCLUDED 1
#endif
THIRD_PARTY_INCLUDES_START
#include "EIFormats_wikilibraryfile.cpp"
THIRD_PARTY_INCLUDES_END
#if PLATFORM_WINDOWS
#undef EI_WIKILIBRARY_WINDOWS_INCLUDED
#endif
