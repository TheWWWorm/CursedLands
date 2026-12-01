#pragma once

#include "CoreMinimal.h"
#include "Engine/Texture2D.h"


// UTexture2D::UpdateTextureRegions queues its source pointer for the render thread and reads it later, so a caller's
// rows must stay unchanged until then. Queue copies the rows and the region now and frees both once the render thread
// has read them (nothing is queued when the texture has no resource). AUD-931f50c: the water contacts handed over an actor
// array the next tick rewrote.
namespace EITextureUpload
{
	bool Queue(UTexture2D* Texture, const FUpdateTextureRegion2D& Region, uint32 SrcPitch, uint32 SrcBpp, const void* Rows, SIZE_T Bytes);
	// The copies queued and not yet freed.
	int32 Pending();
	// Test only: takes the place of UpdateTextureRegions (and of the resource check), with the copy, the region and the
	// cleanup the render thread would call after reading them.
	using FSubmit = TFunction<void(uint8* Rows, const FUpdateTextureRegion2D* Region, TFunction<void(uint8*, const FUpdateTextureRegion2D*)> Cleanup)>;
	extern FSubmit GSubmitForTest;
}
