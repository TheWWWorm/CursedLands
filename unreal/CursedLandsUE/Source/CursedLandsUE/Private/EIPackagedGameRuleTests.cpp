#if WITH_DEV_AUTOMATION_TESTS
// More rules that only the native EIFormats tests covered (see EIPackagedRuleTests.cpp): trading, training, the saved
// level script and a package's file names, run inside the game so a package's own build of them is checked too.
#include "EIFormats.h"
#include "EIFormats_archives.h"
#include "EIFormats_modstore.h"
#include "EIFormats_shops.h"
#include "EIFormats_training.h"
#include "EIScript.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace EIPackagedGameRules
{
// The original database's records, as the installed files hold them: an id, the length (one byte below 64, else four),
// then the fields.
void Put32(ei::Bytes& Out, uint32 Value) { for (int32 K = 0; K < 4; ++K) Out.push_back(uint8(Value >> (8 * K))); }
ei::Bytes Node(uint8 Id, const ei::Bytes& Body)
{
	ei::Bytes Out{Id};
	if (Body.size() < 64) Out.push_back(uint8(Body.size() * 2));
	else Put32(Out, uint32(Body.size() * 2 + 1));
	Out.insert(Out.end(), Body.begin(), Body.end());
	return Out;
}
ei::Bytes Words(const char* Value) { return ei::Bytes(Value, Value + std::strlen(Value) + 1); }
ei::Bytes Whole(uint32 Value) { ei::Bytes Out; Put32(Out, Value); return Out; }
ei::Bytes Real(float Value) { uint32 Bits; std::memcpy(&Bits, &Value, 4); return Whole(Bits); }
ei::Bytes Join(std::initializer_list<ei::Bytes> Parts)
{
	ei::Bytes Out;
	for (const ei::Bytes& Part : Parts) Out.insert(Out.end(), Part.begin(), Part.end());
	return Out;
}

// Boots of a material that adds nothing, at this price, with durability 100.
ei::Database BootsAt(float Price)
{
	const ei::Bytes Materials = Node(0, Node(0, Join({Node(0, Words("Thin")), Node(1, Words("leather")), Node(4, Real(0)), Node(8, Real(1))})));
	const ei::Bytes Weapons = Node(1, Node(0, Join({Node(0, Words("Boots")), Node(1, Words("Boots")), Node(3, Words("leather")),
		Node(7, Real(Price)), Node(12, Real(100)), Node(13, Whole(0)), Node(15, ei::Bytes{1})})));
	ei::Database Db;
	Db.parseFile(Node(0, Join({Materials, Weapons})), {
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"},
		{"weapons", "SSISIIIFFFFIFIXB     IHFFFfHHFF", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,actions,unknown2,range,min_damage,max_damage,damage,unknown3,unknown4,attack,defence"}});
	return Db;
}

struct FPerk { const char* Code; const char* Required; uint32 Cost; };
ei::Database Perks(std::initializer_list<FPerk> Rows)
{
	ei::Bytes Body;
	for (const FPerk& Row : Rows)
	{
		const ei::Bytes One = Node(0, Join({Node(0, Words(Row.Code)), Node(1, Words(Row.Code)), Node(10, Words(Row.Required)),
			Node(18, Whole(Row.Cost)), Node(19, Whole(1)), Node(22, ei::Bytes{1})}));
		Body.insert(Body.end(), One.begin(), One.end());
	}
	ei::Database Db;
	Db.parseFile(Node(0, Node(0, Body)), {{"perks", "SSI       SSIIIFFFIIIIBI",
		"name,code,texture_type,required_perk,skill_type,skill_type_id,unknown,sl,str,dex,int,cost,modifier,multiplier,add,active,exclusive"}});
	return Db;
}
}

// AUD-cb053cf: a trade quotes from the item's own fractional price, as the original. Before, the price was cut to a whole
// number before the wear and the trader's share came off it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedFractionalPriceTest, "CursedLands.Rules.Trade.FractionalPriceIsQuotedWhole",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedFractionalPriceTest::RunTest(const FString& Parameters)
{
	namespace shops = ei::shops;
	const ei::Database Db = EIPackagedGameRules::BootsAt(64.5f);
	TestEqual(TEXT("new boots at 64.5 cost 64"), shops::dealPrice(Db, "boots.thin", shops::Buy), 64);
	TestEqual(TEXT("and sell for 32"), shops::dealPrice(Db, "boots.thin", shops::Sell), 32);
	TestEqual(TEXT("one point worn they still cost 64 (before: 63)"), shops::dealPrice(Db, "boots.thin@1", shops::Buy), 64);
	TestEqual(TEXT("and sell for 32 (before: 31)"), shops::dealPrice(Db, "boots.thin@1", shops::Sell), 32);
	TestEqual(TEXT("half worn they cost 58 (before: 57)"), shops::dealPrice(Db, "boots.thin@50", shops::Buy), 58);
	TestEqual(TEXT("and mend for 6"), shops::dealPrice(Db, "boots.thin@50", shops::Repair), 6);
	return !HasAnyErrors();
}

// AUD-68b1813: a sale that takes the purse past what it can hold is refused and changes nothing. Before, the purse was
// added up in 32 bits: one that went all the way round came out positive again, and the trade took the goods for it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedPurseTest, "CursedLands.Rules.Trade.SaleCannotOverflowThePurse",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedPurseTest::RunTest(const FString& Parameters)
{
	namespace shops = ei::shops;
	constexpr int32 Trader = 3;
	const ei::Database Db = EIPackagedGameRules::BootsAt(4000000.0f);
	const int64 Price = shops::dealPrice(Db, "boots.thin", shops::Sell, shops::coef(Trader));
	const int64 Pairs = Price > 0 ? (int64(1) << 32) / Price + 1 : 0;
	if (!TestTrue(TEXT("one trade can go round 32 bits and end above zero"),
		Pairs > 0 && Pairs <= shops::MaxTradeItems && Pairs * Price - (int64(1) << 32) < MAX_int32 - 1000)) return false;
	shops::Shop Shop;
	shops::addGoods(Shop.goods, "boots.thin", 2);
	shops::Goods Bag;
	shops::addGoods(Bag, "boots.thin", int32(Pairs));
	int Money = 1000;
	TestFalse(TEXT("the sale is refused (before: it went through)"),
		shops::trade(Db, Trader, {}, std::vector<std::string>(size_t(Pairs), "boots.thin"), Shop, Bag, Money));
	TestEqual(TEXT("the purse is as it was"), Money, 1000);
	TestEqual(TEXT("so is the bag"), shops::goodsCount(Bag, "boots.thin"), int32(Pairs));
	TestEqual(TEXT("and the trader's stock"), shops::goodsCount(Shop.goods, "boots.thin"), 2);

	const int64 Fits = MAX_int32 / Price;
	Money = int(MAX_int32 - Fits * Price);
	TestTrue(TEXT("a sale that fills the purse to its last coin goes through"),
		shops::trade(Db, Trader, {}, std::vector<std::string>(size_t(Fits), "boots.thin"), Shop, Bag, Money));
	TestEqual(TEXT("with every coin counted"), Money, int(MAX_int32));
	TestEqual(TEXT("and those pairs gone from the bag"), shops::goodsCount(Bag, "boots.thin"), int32(Pairs - Fits));
	return !HasAnyErrors();
}

// AUD-dd94b05: two perks built on the same first rank pay for that rank once. Before, each brought its own copy of it,
// so the second branch cost more and taking one back returned too much.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedPerkForkTest, "CursedLands.Rules.Training.SharedFirstRankIsPaidOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedPerkForkTest::RunTest(const FString& Parameters)
{
	const ei::Database Db = EIPackagedGameRules::Perks({{"Sword1", "none", 10}, {"Sword2", "Sword1", 20}, {"Sword3", "Sword2", 30},
		{"Fire2", "Sword1", 20}, {"Fire3", "Fire2", 30}});
	ei::training::Perks Perks(Db);
	TestEqual(TEXT("the first rank and one branch"), Perks.total({"sword1", "sword2"}), 480.0);
	TestEqual(TEXT("both branches pay the first rank once (before: twice)"), Perks.total({"sword1", "sword2", "fire2"}), 1280.0);
	TestEqual(TEXT("in whatever order they were learnt"), Perks.total({"fire2", "sword1", "sword2"}), 1280.0);
	TestEqual(TEXT("the second branch costs the difference"), int32(Perks.cost({"sword1", "sword2"}, "fire2")), 800);
	ei::play::Training Hero;
	Hero.perks = {"sword1", "sword2"};
	float Experience = 800.0f;
	TestTrue(TEXT("a hero with that much experience can learn it (before: too dear)"), Perks.learn(Hero, Experience, "fire2"));
	TestEqual(TEXT("and has none left"), Experience, 0.0f);
	return !HasAnyErrors();
}

// ACC-d0de66d: a perk's price is rounded as game.exe's SkillPrice does: the ranks cut to whole numbers first, then up
// below a hundred. Before, the fractions stayed in and the last step rounded to the nearest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedPerkPriceTest, "CursedLands.Rules.Training.PerkPriceRoundsAsTheOriginal",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedPerkPriceTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("37.1 is asked as 38 (before: 37)"), ei::training::roundedPrice(37.1), 38.0);
	TestEqual(TEXT("456.7 as 500"), ei::training::roundedPrice(456.7), 500.0);
	TestEqual(TEXT("1234.5 as 1200"), ei::training::roundedPrice(1234.5), 1200.0);
	const ei::Database Db = EIPackagedGameRules::Perks({{"Sword1", "none", 10}, {"Sword2", "Sword1", 20}, {"Sword3", "Sword2", 30},
		{"Health1", "none", 15}, {"Health2", "Health1", 25}, {"Health3", "Health2", 35}});
	ei::training::Perks Perks(Db);
	TestEqual(TEXT("a fourth rank costs 1700 (before: 1800)"), int32(Perks.cost({"sword1", "sword2", "health1"}, "health2")), 1700);
	return !HasAnyErrors();
}

namespace EIPackagedGameRules
{
struct FTraceHost : ei::script::Host
{
	std::vector<std::string> Log;
	ei::script::Value call(const std::string& Name, const std::vector<ei::script::Value>& Args, bool& Known) override
	{
		using ei::script::Value;
		if (Name == "GetObject") return Value::object(Args.empty() ? 0 : int64_t(ei::script::VM::num(Args[0])));
		if (Name == "Trace")
		{
			Log.push_back(ei::script::VM::text(Args.empty() ? Value() : Args[0]));
			return Value();
		}
		Known = false;
		return Value();
	}
	bool valid(int64_t Object) const override { return Object > 0; }
	int32 Count(const char* Line) const { return int32(std::count(Log.begin(), Log.end(), std::string(Line))); }
};

const char* const WatchScript = R"q(GlobalVars ( gN : float, gGuards : group )
DeclareScript Watch ( u : object, n : float )
Script Watch
(
	if ( IsGreater( gN, n ) )
	then ( Trace( "watch" ) Sleep( 6 ) Trace( "watched" ) KillScript( ) )
)
WorldScript
(
	AddObject( gGuards, GetObject( 5 ) )
	Watch( GetObject( 5 ), 0 )
	gN = 1
)
)q";

std::string Changed(const std::string& From, const std::string& To)
{
	std::string Text = WatchScript;
	const size_t At = Text.find(From);
	if (At != std::string::npos) Text.replace(At, From.size(), To);
	return Text;
}
}

// AUD-f673bac: a save made while a script waits, loaded over an edited level script, goes on after the same wait, or not
// at all when that wait is gone. Before, it went on at the same line number, whatever stood there now.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedScriptSaveTest, "CursedLands.Rules.Script.SavedWaitFollowsAnEditedScript",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedScriptSaveTest::RunTest(const FString& Parameters)
{
	using ei::script::Program;
	using ei::script::VM;
	namespace Rules = EIPackagedGameRules;
	constexpr float Step = 0.055f;
	constexpr int32 Limit = 200;
	Rules::FTraceHost First;
	VM Saving(Program::parse(Rules::WatchScript), &First);
	Saving.start();
	const auto Asleep = [](const VM::SavedState& State)
	{
		for (const auto& Instance : State.instances)
			if (Instance.name == "Watch" && Instance.sleeping && !Instance.frames.empty()) return true;
		return false;
	};
	for (int32 I = 0; I < Limit && !Asleep(Saving.saveState()); ++I) Saving.tick(Step);
	const VM::SavedState Saved = Saving.saveState();
	if (!TestTrue(TEXT("the watch waits in its Sleep"), Asleep(Saved) && First.Count("watch") == 1 && First.Count("watched") == 0)) return false;
	const auto Play = [&](const std::string& Text, Rules::FTraceHost& Host, int32& Dropped, int32& Moved)
	{
		VM Loaded(Program::parse(Text), &Host);
		Dropped = int32(Loaded.restoreState(Saved));
		Moved = int32(Loaded.relocatedFrames);
		for (int32 I = 0; I < Limit; ++I) Loaded.tick(Step);
	};
	int32 Dropped = -1, Moved = -1;
	Rules::FTraceHost Same;
	Play(Rules::WatchScript, Same, Dropped, Moved);
	TestTrue(TEXT("the same script: nothing dropped or moved"), Dropped == 0 && Moved == 0);
	TestTrue(TEXT("and the wait ends as it would have"), Same.Count("watched") > Same.Count("watch"));

	// Two commands before the wait: the saved line number is now one of them.
	Rules::FTraceHost Inserted;
	Play(Rules::Changed("Trace( \"watch\" ) Sleep( 6 )", "Trace( \"watch\" ) Trace( \"one\" ) Trace( \"two\" ) Sleep( 6 )"), Inserted, Dropped, Moved);
	TestEqual(TEXT("commands put before the wait: it is kept"), Dropped, 0);
	TestTrue(TEXT("at its new place (before: at the old line)"), Moved > 0);
	TestEqual(TEXT("the commands already passed are not run by it (before: the second one was)"), Inserted.Count("one"), Inserted.Count("two"));
	TestTrue(TEXT("and the wait ends"), Inserted.Count("watched") > Inserted.Count("two"));

	Rules::FTraceHost Other;
	Play(Rules::Changed("Sleep( 6 )", "Sleep( 60 )"), Other, Dropped, Moved);
	TestTrue(TEXT("another wait in its place: the saved one is dropped (before: it went on)"), Dropped > 0);
	return !HasAnyErrors();
}

// AUD-b4729a8: a package whose file names differ only in the case of a letter beyond ASCII is refused, as Windows keeps
// one file for both. Before, only A to Z were compared so, and the second file replaced the first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedZipNamesTest, "CursedLands.Rules.Mods.PackageNamesDifferingInCaseAreRefused",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedZipNamesTest::RunTest(const FString& Parameters)
{
	const FString File = FPaths::AutomationTransientDir() / TEXT("EIPackagedZipNames.zip");
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*File, false, true, true); };
	const auto Refusal = [&](std::initializer_list<const char*> Names) -> FString
	{
		const std::string Manifest = "{}";
		std::vector<std::pair<std::string, ei::Bytes>> Files{{"mod.json", ei::Bytes(Manifest.begin(), Manifest.end())}};
		for (const char* Name : Names) Files.emplace_back(Name, ei::Bytes{'x'});
		const ei::Bytes Zip = ei::archives::zipStore(Files);
		if (!FFileHelper::SaveArrayToFile(TArray<uint8>(Zip.data(), int32(Zip.size())), *File)) return TEXT("not written");
		const auto Index = ei::archives::zipInspect(ei::archives::fromUtf8(TCHAR_TO_UTF8(*File)), ei::modstore::MaxExtendedPackage, ei::modstore::MaxPackage);
		return FString(UTF8_TO_TCHAR(Index.error.c_str()));
	};
	const FString Duplicate = TEXT("Unsafe or duplicate ZIP path.");
	TestEqual(TEXT("ASCII names that differ in case, as before"), Refusal({"A.mmp", "a.mmp"}), Duplicate);
	TestEqual(TEXT("a German letter in both cases (before: accepted)"), Refusal({"\xc3\x84.mmp", "\xc3\xa4.mmp"}), Duplicate);
	TestEqual(TEXT("a Russian one (before: accepted)"), Refusal({"\xd0\x96.mmp", "\xd0\xb6.mmp"}), Duplicate);
	TestEqual(TEXT("different names are read"), Refusal({"\xc3\xa4.mmp", "\xd0\xb6.mmp"}), FString());
	return !HasAnyErrors();
}
#endif
