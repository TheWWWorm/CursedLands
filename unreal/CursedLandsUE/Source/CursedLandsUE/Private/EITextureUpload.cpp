#include "EITextureUpload.h"

#include "Engine/Texture2D.h"
#include <atomic>

namespace EITextureUpload
{
FSubmit GSubmitForTest;

namespace
{
std::atomic<int32> GPending{0};
}

bool Queue(UTexture2D* Texture, const FUpdateTextureRegion2D& Region, uint32 SrcPitch, uint32 SrcBpp, const void* Rows, SIZE_T Bytes)
{
	if (!Texture || !Rows || Bytes == 0 || (!GSubmitForTest && !Texture->GetResource()))
	{
		return false;  // UpdateTextureRegions would neither upload nor free a copy
	}
	uint8* Copy = static_cast<uint8*>(FMemory::Malloc(Bytes));
	FMemory::Memcpy(Copy, Rows, Bytes);
	++GPending;
	TFunction<void(uint8*, const FUpdateTextureRegion2D*)> Cleanup = [](uint8* Data, const FUpdateTextureRegion2D* Regions)
	{
		FMemory::Free(Data);
		delete Regions;
		--GPending;
	};
	const FUpdateTextureRegion2D* Owned = new FUpdateTextureRegion2D(Region);
	if (GSubmitForTest)
	{
		GSubmitForTest(Copy, Owned, MoveTemp(Cleanup));
		return true;
	}
	Texture->UpdateTextureRegions(0, 1, Owned, SrcPitch, SrcBpp, Copy, MoveTemp(Cleanup));
	return true;
}

int32 Pending()
{
	return GPending.load();
}
}
