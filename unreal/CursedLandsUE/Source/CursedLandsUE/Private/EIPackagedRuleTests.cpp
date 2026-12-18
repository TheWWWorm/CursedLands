#if WITH_DEV_AUTOMATION_TESTS
// Rules that only the native EIFormats tests covered, run here inside the game so a package's own build of them is
// checked too. Each test is named by its rule; the board entry stands above it.
#include "EIArenaText.h"
#include "EIFormats.h"
#include "EIFormats_aiopts.h"
#include "EIFormats_arena_ui.h"
#include "EIFormats_bink.h"
#include "EIFormats_nav.h"
#include "EIFormats_water.h"
#include "EIText.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include <algorithm>
#include <string>
#include <vector>

// PAR-10f8d59: a diagonal route end pays by the nearer of the two axes' cell edges (ei-rebuild ai_path.cpp:240-243).
// Before, only the x offset counted, so a goal on a horizontal cell edge paid nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedTurnEndCostTest, "CursedLands.Rules.Navigation.TurnEndCostTakesBothAxes",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedTurnEndCostTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("a quarter metre off in x, on the edge in y: the whole cost (before: 0)"), ei::nav::turnEndCost({1.25f, 1.0f}), 2048);
	TestEqual(TEXT("on the edge in x, a quarter metre off in y: the whole cost"), ei::nav::turnEndCost({1.0f, 1.25f}), 2048);
	TestEqual(TEXT("off both edges: none"), ei::nav::turnEndCost({1.25f, 1.25f}), 0);
	TestEqual(TEXT("off both edges in the first cell: none"), ei::nav::turnEndCost({1.25f, 0.25f}), 0);
	return !HasAnyErrors();
}

// PAR-a549e05: game.exe LimitSteepCells closes one more cell per 40 to 60 degree cell to classes 5 and 6, the one two to
// +x. Before, Godot's rule closed the four neighbours, so a large unit stopped a cell short of the slope.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedSteepCellsTest, "CursedLands.Rules.Navigation.SteepCellsCloseOneCellToLargeUnits",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedSteepCellsTest::RunTest(const FString& Parameters)
{
	constexpr int32 Quads = 32, StepColumn = 16, RowY = 20;
	ei::nav::CellSource Source;
	Source.quadsX = Source.quadsY = Quads;
	Source.vertexWidth = Quads + 1;
	Source.maxAltitude = 51.1;  // 10 height steps per metre
	Source.heights.assign(size_t(Quads + 1) * (Quads + 1), 0.0f);
	Source.costOf.fill(2);
	Source.ground.assign(size_t(Quads) * Quads, 0);
	for (int32 Y = 0; Y <= Quads; ++Y)
		for (int32 X = StepColumn; X <= Quads; ++X) Source.heights[size_t(Y) * Source.vertexWidth + X] = 1.0f;
	ei::nav::Grid Grid;
	if (!TestTrue(TEXT("the grid builds"), Grid.build(Source, {}))) return false;
	const int32 Width = Grid.width();
	const auto Cell = [&](int32 X) { return size_t(RowY * Width + X); };
	if (!TestTrue(TEXT("the step's two cells are steep"), Grid.steep()[Cell(30)] == 1 && Grid.steep()[Cell(31)] == 1)) return false;
	const auto& Land = Grid.layer(5).land;
	TestEqual(TEXT("the cell before the slope is open to class 5 (before: closed)"), int32(Land[Cell(29)]), 0);
	TestEqual(TEXT("the cell two past the first steep one is closed"), int32(Land[Cell(32)]), 1);
	TestEqual(TEXT("and the one two past the second (before: open)"), int32(Land[Cell(33)]), 1);
	TestEqual(TEXT("the next is open"), int32(Land[Cell(34)]), 0);

	ei::nav::PathQuery Query;
	Query.from = ei::nav::centerOf({20, RowY});
	Query.to = ei::nav::centerOf({29, RowY});
	Query.cls = 5;
	const ei::nav::PathResult Path = Grid.findPath(Query);
	if (!TestFalse(TEXT("a large unit's route to the slope's foot"), Path.empty())) return false;
	const ei::nav::CellPos End = ei::nav::cellOf(Path.end);
	TestEqual(TEXT("it ends on the ordered cell (before: short of it)"), End.x, 29);
	TestEqual(TEXT("in its row"), End.y, RowY);
	return !HasAnyErrors();
}

namespace EIPackagedRules
{
struct FBitWriter
{
	ei::Bytes Out;
	size_t Count = 0;
	void Put(uint32 Value, int32 Bits)
	{
		for (int32 K = 0; K < Bits; ++K, ++Count)
		{
			if ((Count >> 3) >= Out.size()) Out.push_back(0);
			if ((Value >> K) & 1) Out[Count >> 3] |= uint8(1 << (Count & 7));
		}
	}
	void Align32() { while (Count & 31) Put(0, 1); }
};
void Put32(ei::Bytes& Out, uint32 Value) { for (int32 K = 0; K < 4; ++K) Out.push_back(uint8(Value >> (8 * K))); }

// A Bink 'i' file of one frame, with one mono track.
ei::Bytes OneFrameMovie(const ei::Bytes& Frame, int32 Width, int32 Height)
{
	ei::Bytes Out{'B', 'I', 'K', 'i'};
	Put32(Out, 0);  // the file's size - 8, below
	Put32(Out, 1);
	Put32(Out, 0);
	Put32(Out, 0);
	Put32(Out, uint32(Width));
	Put32(Out, uint32(Height));
	Put32(Out, 15);  // fps 15 / 1
	Put32(Out, 1);
	Put32(Out, 0);  // flags
	Put32(Out, 1);  // one audio track
	Put32(Out, 0);  // its largest decoded size
	Out.push_back(uint8(22050 & 255));
	Out.push_back(uint8(22050 >> 8));
	Out.push_back(0);  // mono, RDFT
	Out.push_back(0);
	Put32(Out, 7);  // the track's id
	Put32(Out, uint32(Out.size() + 4));  // the frame's offset
	Out.insert(Out.end(), Frame.begin(), Frame.end());
	const uint32 Size = uint32(Out.size() - 8);
	for (int32 K = 0; K < 4; ++K) Out[size_t(4 + K)] = uint8(Size >> (8 * K));
	return Out;
}
}

// PAR-121e2b6: a bundle ended for the plane (a 0 count) whose values the stream keeps taking is refused once the reads
// pass the buffer's capacity. Before, the decoder read on past its buffer and reported the frame as good.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedBinkBundleTest, "CursedLands.Rules.Movies.BinkBundleStaysInItsBuffer",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedBinkBundleTest::RunTest(const FString& Parameters)
{
	// 296 x 64 luma: 37 x 8 raw blocks of 64 colours each, the colour count 0 in row 0. Row 7 starts at colour 16576,
	// past the capacity of 16512; that row still ends inside the buffer, so the unfixed decoder reads nothing out of
	// bounds here either.
	constexpr int32 Blocks = 37;
	const auto Lengths = ei::bink::bundleBits(296, Blocks);
	EIPackagedRules::FBitWriter Bits;
	Bits.Put(0, 32);  // 'i': the chroma offset
	for (int32 B = 0; B < ei::bink::NB_SRC; ++B)
	{
		if (B == ei::bink::B_COLORS) for (int32 I = 0; I < 16; ++I) Bits.Put(0, 4);
		if (B != ei::bink::B_INTRA_DC && B != ei::bink::B_INTER_DC) Bits.Put(0, 4);
	}
	Bits.Put(uint32(Blocks * 8), Lengths[ei::bink::B_TYPES]);  // every block's type in row 0, filled with 9 (raw)
	Bits.Put(1, 1);
	Bits.Put(9, 4);
	for (int32 B = ei::bink::B_SUB; B < ei::bink::NB_SRC; ++B) Bits.Put(0, Lengths[size_t(B)]);  // the rest: ended
	Bits.Align32();
	ei::Bytes Packet;
	EIPackagedRules::Put32(Packet, 0);  // no audio
	Packet.insert(Packet.end(), Bits.Out.begin(), Bits.Out.end());

	ei::bink::Movie Movie;
	if (!TestTrue(TEXT("the movie opens"), Movie.open(EIPackagedRules::OneFrameMovie(Packet, 296, 64)))) return false;
	TestFalse(TEXT("the frame is refused (before: decoded without an error)"), Movie.decode(0));
	TestEqual(TEXT("with its reason"), FString(UTF8_TO_TCHAR(Movie.error.c_str())), FString(TEXT("bundle read past its end")));
	return !HasAnyErrors();
}

// PAR-bd090e1: the Autochess standings' "Out" tells when the final place comes, in all three languages. Before, an
// eliminated player without a place had no help.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedStandingHelpTest, "CursedLands.Rules.Arena.StandingNumberHelp",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedStandingHelpTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("a placed player's number needs no help"), ei::arena::ui::standingNumberHelp(0, 4) == nullptr);
	TestTrue(TEXT("nor does a living player's health"), ei::arena::ui::standingNumberHelp(12, 0) == nullptr);
	const char* Help = ei::arena::ui::standingNumberHelp(0, 0);
	if (!TestTrue(TEXT("a player out and not placed has help (before: none)"), Help && *Help)) return false;
	const FString Key = UTF8_TO_TCHAR(Help);
	TestTrue(TEXT("its line is in the arena's table"), EIArenaText::Has(*Key));
	const FString Was = EIText::Language();
	ON_SCOPE_EXIT { EIText::SetLanguage(Was); };
	const auto In = [&](const TCHAR* Language) { EIText::SetLanguage(Language); return EIArenaText::T(*Key); };
	const FString En = In(TEXT("en")), Ru = In(TEXT("ru")), De = In(TEXT("de"));
	TestEqual(TEXT("English"), En, Key);
	TestTrue(TEXT("Russian is translated"), !Ru.IsEmpty() && Ru != En);
	TestTrue(TEXT("German is translated"), !De.IsEmpty() && De != En && De != Ru);
	return !HasAnyErrors();
}

// CL-738: the Polish edition's texts are Windows-1250, whose letters at C0, C3, C5, E0, E3 and E5 are not Latin-1's.
// Before, the page was read as Windows-1251, then its table kept Latin-1's letters on those bytes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedCodePage1250Test, "CursedLands.Rules.Text.Windows1250Letters",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedCodePage1250Test::RunTest(const FString& Parameters)
{
	const std::string Got = ei::text::toUtf8(ei::Bytes{0xC0, 0xC3, 0xC5, 0xE0, 0xE3, 0xE5}, 1250);
	// R acute, A breve, L acute, then the same in lower case.
	const std::string Want = "\xC5\x94\xC4\x82\xC4\xB9\xC5\x95\xC4\x83\xC4\xBA";
	TestTrue(*FString::Printf(TEXT("the six letters (%s)"), UTF8_TO_TCHAR(Got.c_str())), Got == Want);
	// The Polish letters beside them.
	TestTrue(TEXT("L stroke and a ogonek"), ei::text::toUtf8(ei::Bytes{0xA3, 0xB9}, 1250) == "\xC5\x81\xC4\x85");
	return !HasAnyErrors();
}

// AUD-468eed9: the AI's area-spell score counts the units in the radius by the exact distance (0x5cf9a0), not by a square
// rounded to a float. A unit 0.7 m off lies just outside a 0.7 m radius; before, the rounding took it in.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedAreaScoreEdgeTest, "CursedLands.Rules.AI.AreaScoreMeasuresExactly",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedAreaScoreEdgeTest::RunTest(const FString& Parameters)
{
	ei::aiopts::Option Burst;
	Burst.type = 2;
	Burst.v[3] = 10;
	Burst.radius = 0.7f;
	Burst.range = 10.0f;
	ei::aiopts::Caster Caster;
	ei::aiopts::Candidate Aimed, Beside;
	Aimed.id = 1;
	Beside.id = 2;
	Aimed.hp = Beside.hp = 5.0f;
	const auto Score = [&](float Off)
	{
		Beside.pos = {Off, 0.0f};
		return ei::aiopts::score(Caster, Aimed, Burst, {Aimed, Beside}, false, 0.0f);
	};
	const float Alone = Score(5.0f), Both = Score(0.69f), Edge = Score(0.7f);
	TestTrue(TEXT("a unit inside the radius raises the score"), Both > Alone + 1.0f);
	TestEqual(TEXT("a unit on the rounded edge does not (before: it counted)"), Edge, Alone);
	return !HasAnyErrors();
}

// AUD-bc1ed09: the ripple a wader stamps stays in the water it stands in. Before, every wet cell in the stamp's disc was
// pushed, across a dry gap or a ledge into another pool.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedWaveStampPoolTest, "CursedLands.Rules.Water.WakeStaysInItsPool",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedWaveStampPoolTest::RunTest(const FString& Parameters)
{
	using namespace ei::water::waves;
	std::vector<float> Domain(size_t(Size) * Size * 4, 0.0f);
	const auto Wet = [&](int32 X, int32 Y, float Height, float Material)
	{
		const size_t At = (size_t(Y) * Size + X) * 4;
		Domain[At] = Height;
		Domain[At + 3] = Material;
	};
	// Two pools with a dry column between them (x 41), and beyond y 70 a pool 3 m higher of another material.
	for (int32 Y = 10; Y < 90; ++Y)
		for (int32 X = 10; X < 70; ++X)
			if (Y >= 70) Wet(X, Y, 3.0f, 2.0f);
			else if (X != 41) Wet(X, Y, 0.0f, 1.0f);
	const std::vector<float> Still(size_t(Size) * Size * 4, 0.0f);
	const auto Stamp = [&](float X, float Y)
	{
		const std::vector<Source> One{{(X + 0.5f) * Cell, (Y + 0.5f) * Cell, 1.0f, 1.0f, 1.0f, 0.0f}};
		return solve(Still, Domain, One, 0.0f, 0.0f, 1, 0.0);
	};
	const auto Trail = [](const std::vector<float>& State, int32 X, int32 Y) { return State[(size_t(Y) * Size + X) * 4 + 2]; };
	const std::vector<float> Gap = Stamp(39.5f, 40.0f), Ledge = Stamp(30.0f, 69.0f);
	if (!TestTrue(TEXT("the field keeps its size"), Gap.size() == Still.size() && Ledge.size() == Still.size())) return false;
	TestTrue(TEXT("the wader's own pool takes the wake"), Trail(Gap, 39, 40) > 0.0f && Trail(Ledge, 30, 69) > 0.0f);
	TestEqual(TEXT("the pool past the dry gap does not (before: it did)"), Trail(Gap, 42, 40), 0.0f);
	TestEqual(TEXT("nor the higher pool past the ledge (before: it did)"), Trail(Ledge, 30, 71), 0.0f);
	return !HasAnyErrors();
}
#endif
