#include "EIPadLight.h"

#include "Async/Async.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include <atomic>
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <setupapi.h>
#include <hidsdi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
FCriticalSection PadLightLock;
ei::padlight::Rgb PadLightWanted{-1.0f, -1.0f, -1.0f};
ei::padlight::Rgb PadLightSent{-1.0f, -1.0f, -1.0f};
bool bPadLightBusy = false;
std::atomic<int32> PadLightWrites{0};
std::atomic<int32> PadLightPads{0};

#if PLATFORM_WINDOWS
// Every HID device of Sony's with a light bar gets the report (SDL writes the one it drives).
int32 PadLightWrite(const ei::padlight::Rgb& Colour)
{
	GUID Hid;
	HidD_GetHidGuid(&Hid);
	HDEVINFO Set = SetupDiGetClassDevsW(&Hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
	if (Set == INVALID_HANDLE_VALUE) return 0;
	int32 Found = 0;
	SP_DEVICE_INTERFACE_DATA Interface{};
	Interface.cbSize = sizeof(Interface);
	for (DWORD Index = 0; SetupDiEnumDeviceInterfaces(Set, nullptr, &Hid, Index, &Interface); ++Index)
	{
		DWORD Size = 0;
		SetupDiGetDeviceInterfaceDetailW(Set, &Interface, nullptr, 0, &Size, nullptr);
		if (Size == 0) continue;
		TArray<uint8> Buffer;
		Buffer.SetNumZeroed(int32(Size));
		auto* Detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(Buffer.GetData());
		Detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
		if (!SetupDiGetDeviceInterfaceDetailW(Set, &Interface, Detail, Size, nullptr, nullptr)) continue;
		HANDLE Device = CreateFileW(Detail->DevicePath, GENERIC_WRITE | GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
		if (Device == INVALID_HANDLE_VALUE) continue;
		HIDD_ATTRIBUTES Attributes{};
		Attributes.Size = sizeof(Attributes);
		const ei::padlight::Pad Pad = HidD_GetAttributes(Device, &Attributes) ? ei::padlight::padOf(Attributes.VendorID, Attributes.ProductID) : ei::padlight::Pad::None;
		PHIDP_PREPARSED_DATA Preparsed = nullptr;
		HIDP_CAPS Caps{};
		if (Pad != ei::padlight::Pad::None && HidD_GetPreparsedData(Device, &Preparsed))
		{
			const bool bCaps = HidP_GetCaps(Preparsed, &Caps) == HIDP_STATUS_SUCCESS;
			HidD_FreePreparsedData(Preparsed);
			// A Bluetooth pad's output reports are longer than its USB 32 / 48 bytes.
			if (bCaps && Caps.OutputReportByteLength > 0)
			{
				std::vector<uint8_t> Report = ei::padlight::report(Pad, Caps.OutputReportByteLength > 64, Colour);
				if (Report.size() < Caps.OutputReportByteLength) Report.resize(Caps.OutputReportByteLength, 0);
				DWORD Written = 0;
				if (Report.size() == Caps.OutputReportByteLength && WriteFile(Device, Report.data(), DWORD(Report.size()), &Written, nullptr)) ++Found;
			}
		}
		CloseHandle(Device);
	}
	SetupDiDestroyDeviceInfoList(Set);
	return Found;
}
#else
int32 PadLightWrite(const ei::padlight::Rgb&) { return 0; }
#endif

void PadLightPump()
{
	ei::padlight::Rgb Colour;
	{
		FScopeLock Lock(&PadLightLock);
		if (bPadLightBusy || PadLightWanted == PadLightSent) return;
		bPadLightBusy = true;
		Colour = PadLightWanted;
	}
	Async(EAsyncExecution::ThreadPool, [Colour]
	{
		PadLightPads = PadLightWrite(Colour);
		++PadLightWrites;
		{
			FScopeLock Lock(&PadLightLock);
			PadLightSent = Colour;
			bPadLightBusy = false;
		}
		// A colour asked for while this one was written goes next.
		AsyncTask(ENamedThreads::GameThread, [] { PadLightPump(); });
	});
}

// AUD-58c68a1: a pad that connects (a second one, or the owner plugged in again) has its own light, not the colour
// sent before it was there. Only a change was sent, so at a steady health it kept the wrong light until the health
// changed. pad_input.gd light() keys its "already sent" on the device as well as the colour; a connection here
// sends the wanted colour again.
void PadLightConnection(EInputDeviceConnectionState NewState, FPlatformUserId, FInputDeviceId)
{
	if (NewState != EInputDeviceConnectionState::Connected) return;
	{
		FScopeLock Lock(&PadLightLock);
		if (PadLightWanted.r < 0.0f) return;  // nothing asked for yet (the option off, no leader read)
		PadLightSent = ei::padlight::Rgb{-1.0f, -1.0f, -1.0f};
	}
	PadLightPump();
}

void WatchPadConnections()
{
	static bool bWatching = false;
	if (bWatching) return;
	bWatching = true;
	IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().AddStatic(&PadLightConnection);
}
}

namespace EIPadLight
{
void Set(const ei::padlight::Rgb& Colour)
{
	WatchPadConnections();
	{
		FScopeLock Lock(&PadLightLock);
		if (Colour == PadLightWanted) return;  // only a change is sent
		PadLightWanted = Colour;
	}
	PadLightPump();
}

ei::padlight::Rgb Last()
{
	FScopeLock Lock(&PadLightLock);
	return PadLightWanted;
}

int32 Writes() { return PadLightWrites; }
int32 Pads() { return PadLightPads; }
}
