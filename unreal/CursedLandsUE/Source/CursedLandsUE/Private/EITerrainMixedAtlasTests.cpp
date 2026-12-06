#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-7105eb0: a texture pack's terrain layer at twice the header's size was packed as magenta (the
// packer took only layers of exactly the header's size). The map's atlas now sizes the pack to its largest square
// multiple (EIUnreal::FitAtlasesToSource, Godot terrain.gd's mixed-pack sizing): the large layer is kept, the
// smaller original ones are resampled to it, and only a missing layer reads as magenta.
#include "EIUnrealConvert.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITerrainMixedAtlasTest, "CursedLands.Rendering.Terrain.MixedAtlasPack",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

namespace
{
ei::Image SolidAtlas(int32 Size, uint8 R, uint8 G, uint8 B)
{
	ei::Image Out;
	Out.width = Out.height = Size;
	std::vector<uint8_t> Pixels(size_t(Size) * Size * 4);
	for (size_t P = 0; P < size_t(Size) * Size; ++P)
	{
		Pixels[P * 4] = R; Pixels[P * 4 + 1] = G; Pixels[P * 4 + 2] = B; Pixels[P * 4 + 3] = 255;
	}
	Out.mips.push_back(std::move(Pixels));
	return Out;
}

// Pixels of atlas `Index` in the vertical pack that are magenta (255, 0, 255).
int32 Magenta(const ei::Image& Packed, int32 Size, int32 Index)
{
	int32 Count = 0;
	const uint8_t* Atlas = Packed.rgba().data() + size_t(Index) * Size * Size * 4;
	for (size_t P = 0; P < size_t(Size) * Size; ++P)
		Count += Atlas[P * 4] == 255 && Atlas[P * 4 + 1] == 0 && Atlas[P * 4 + 2] == 255 ? 1 : 0;
	return Count;
}
}  // namespace

bool FEITerrainMixedAtlasTest::RunTest(const FString& Parameters)
{
	// Header size 64: an original 64 px layer, a pack's 128 px replacement, another original, and a missing one.
	std::vector<ei::Image> Atlases{SolidAtlas(64, 40, 120, 40), SolidAtlas(128, 120, 90, 40), SolidAtlas(64, 90, 90, 90), ei::Image()};
	const int32 Size = EIUnreal::FitAtlasesToSource(Atlases, 64);
	TestEqual(TEXT("the pack takes the replacement's size"), Size, 128);
	const ei::Image Packed = EIUnreal::PackAtlasesVertically(Atlases, Size);
	TestTrue(TEXT("one atlas row per layer"), Packed.width == 128 && Packed.height == 128 * 4);
	TestEqual(TEXT("the replacement is kept, not magenta"), Magenta(Packed, Size, 1), 0);
	TestEqual(TEXT("the original layers are resampled, not magenta"), Magenta(Packed, Size, 0) + Magenta(Packed, Size, 2), 0);
	const uint8_t* Kept = Packed.rgba().data() + size_t(1) * Size * Size * 4;
	TestTrue(TEXT("the replacement's own colour"), Kept[0] == 120 && Kept[1] == 90 && Kept[2] == 40);
	const uint8_t* Grass = Packed.rgba().data();
	TestTrue(TEXT("a resampled layer keeps its colour"), Grass[0] == 40 && Grass[1] == 120 && Grass[2] == 40);
	TestEqual(TEXT("only the missing layer is magenta"), Magenta(Packed, Size, 3), Size * Size);
	// Without a pack, the header's size as before.
	std::vector<ei::Image> Stock{SolidAtlas(64, 1, 2, 3), SolidAtlas(64, 4, 5, 6)};
	TestEqual(TEXT("stock layers keep the header's size"), EIUnreal::FitAtlasesToSource(Stock, 64), 64);
	return !HasAnyErrors();
}
#endif
