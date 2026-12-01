#if WITH_DEV_AUTOMATION_TESTS
// AUD-931f50c: UpdateTextureRegions reads its source rows later on the render thread. The water contacts handed it
// their actor array, which the next tick rewrote before the upload read it. The shared queue uploads a copy taken at
// the call and frees it once the render thread has read it. The submission is held here as the render thread would
// hold it, so the test needs no RHI.
#include "EITextureUpload.h"
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITextureUploadSnapshotTest, "CursedLands.Render.TextureUpload.RowsAreSnapshot",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEITextureUploadSnapshotTest::RunTest(const FString& Parameters)
{
	constexpr int32 W = 64, H = 3;
	UTexture2D* Texture = UTexture2D::CreateTransient(W, H, PF_A32B32G32R32F);
	if (!TestNotNull(TEXT("transient texture"), Texture)) return false;

	struct FHeld
	{
		uint8* Rows;
		const FUpdateTextureRegion2D* Region;
		TFunction<void(uint8*, const FUpdateTextureRegion2D*)> Cleanup;
	};
	TArray<FHeld> Held;
	EITextureUpload::GSubmitForTest = [&](uint8* Rows, const FUpdateTextureRegion2D* Region, TFunction<void(uint8*, const FUpdateTextureRegion2D*)> Cleanup)
	{
		Held.Add({Rows, Region, MoveTemp(Cleanup)});
	};
	ON_SCOPE_EXIT
	{
		EITextureUpload::GSubmitForTest = nullptr;
		for (FHeld& U : Held) U.Cleanup(U.Rows, U.Region);
	};

	const int32 PendingBefore = EITextureUpload::Pending();
	TArray<FLinearColor> Rows;
	Rows.Init(FLinearColor(1, 1, 1, 1), W * H);
	const FUpdateTextureRegion2D Region(0, 0, 0, 0, W, H);
	const uint32 Pitch = W * sizeof(FLinearColor);
	const SIZE_T Bytes = SIZE_T(Rows.Num()) * sizeof(FLinearColor);
	TestTrue(TEXT("the first rows are queued"), EITextureUpload::Queue(Texture, Region, Pitch, sizeof(FLinearColor), Rows.GetData(), Bytes));
	// The next tick rewrites the same array before the render thread reads the first upload (as the contacts did).
	for (FLinearColor& C : Rows) C = FLinearColor(2, 2, 2, 2);
	TestTrue(TEXT("the second rows are queued"), EITextureUpload::Queue(Texture, Region, Pitch, sizeof(FLinearColor), Rows.GetData(), Bytes));
	for (FLinearColor& C : Rows) C = FLinearColor(3, 3, 3, 3);
	if (!TestEqual(TEXT("two uploads submitted"), Held.Num(), 2)) return false;
	TestEqual(TEXT("both are pending"), EITextureUpload::Pending(), PendingBefore + 2);

	const auto At = [&](int32 Upload, int32 Texel) { return reinterpret_cast<const FLinearColor*>(Held[Upload].Rows)[Texel]; };
	TestTrue(TEXT("the uploads own their rows (before: the caller's array)"),
		Held[0].Rows != reinterpret_cast<uint8*>(Rows.GetData()) && Held[1].Rows != Held[0].Rows);
	TestTrue(TEXT("the first upload reads the rows of its call (before: the rewritten 3s)"), At(0, 0).R == 1.0f && At(0, W * H - 1).A == 1.0f);
	TestTrue(TEXT("the second upload reads its own rows"), At(1, 0).R == 2.0f && At(1, W * H - 1).A == 2.0f);
	TestTrue(TEXT("each owns a copy of the region"), Held[0].Region != &Region && Held[0].Region->Width == uint32(W) && Held[0].Region->Height == uint32(H));

	for (FHeld& U : Held) U.Cleanup(U.Rows, U.Region);
	Held.Reset();
	TestEqual(TEXT("the render thread's cleanup frees them"), EITextureUpload::Pending(), PendingBefore);

	EITextureUpload::GSubmitForTest = nullptr;
	TestFalse(TEXT("a texture without a resource queues nothing"),
		Texture->GetResource() == nullptr && EITextureUpload::Queue(Texture, Region, Pitch, sizeof(FLinearColor), Rows.GetData(), Bytes));
	TestEqual(TEXT("nothing left pending"), EITextureUpload::Pending(), PendingBefore);
	return !HasAnyErrors();
}
#endif
