#if WITH_DEV_AUTOMATION_TESTS
// PAR-8a7f111: Lost in Astral's perks.pdb gives the first rank of 21 families a Strength, Dexterity or Intelligence
// floor (game.exe UnitStats::CanLearn 0x5260a0: a rank the hero misses is not learnable, so the camp never lists it).
// The native "lia perk attribute floors" case runs the rule on a made-up table; this one opens the installed Lost in
// Astral data (EI_UE_ASTRAL) and runs the calls AEIUnit::Train (Perks::learn) and the camp screen (camp::skillsView)
// make, with the shipped rows, also in a package. LiA's heroes start at 25/25/25; the clerk's warrior has Str 30,
// Dex 20, the mage Str 20, Int 30 (EIFormats_campgrants.h).
#include <algorithm>
#include "EIFormats.h"
#include "EIFormats_camp.h"
#include "EIFormats_training.h"
#include "Misc/AutomationTest.h"
#include "HAL/PlatformMisc.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAstralPerkFloorTest, "CursedLands.Training.AstralPerkFloors",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIAstralPerkFloorTest::RunTest(const FString& Parameters)
{
	const FString Astral = FPlatformMisc::GetEnvironmentVariable(TEXT("EI_UE_ASTRAL"));
	if (Astral.IsEmpty())
	{
		AddWarning(TEXT("EI_UE_ASTRAL is not set: the Lost in Astral perk floors are not checked"));
		return true;
	}
	ei::GameData Game;
	std::string Error;
	if (!TestTrue(FString::Printf(TEXT("the Lost in Astral data opens (%s)"), UTF8_TO_TCHAR(Error.c_str())),
			Game.open(TCHAR_TO_UTF8(*Astral), &Error) && Game.db))
		return false;
	ei::training::Perks Perks(*Game.db);
	const ei::play::Training Fresh;
	const std::array<float, 3> Plain{25, 25, 25}, Warrior{30, 20, 25}, Mage{20, 25, 30};
	const auto Offers = [&](const std::array<float, 3>& Attributes, const char* Code)
	{
		const std::vector<std::string> Codes = Perks.available(Fresh, &Attributes);
		return std::find(Codes.begin(), Codes.end(), Code) != Codes.end();
	};
	// Without the attributes every first rank is offered: the table really carries these ranks.
	const std::vector<std::string> All = Perks.available(Fresh);
	for (const char* Code : {"sword1", "lift1", "axe1", "vitality1", "bow1", "dagger1", "fire1", "mana1"})
		if (!TestTrue(FString::Printf(TEXT("the LiA table has %s"), UTF8_TO_TCHAR(Code)),
				std::find(All.begin(), All.end(), Code) != All.end()))
			return false;

	// An untouched hero: Str 21 ranks only.
	TestTrue(TEXT("25/25/25 learns sword1 (Str 21)"), Offers(Plain, "sword1"));
	TestTrue(TEXT("25/25/25 learns lift1 (Str 21)"), Offers(Plain, "lift1"));
	TestFalse(TEXT("25/25/25 cannot learn axe1 (Str 30)"), Offers(Plain, "axe1"));
	TestFalse(TEXT("25/25/25 cannot learn bow1 (Dex 30)"), Offers(Plain, "bow1"));
	TestFalse(TEXT("25/25/25 cannot learn fire1 (Int 30)"), Offers(Plain, "fire1"));
	// The clerk's warrior and mage.
	TestTrue(TEXT("the warrior learns axe1"), Offers(Warrior, "axe1"));
	TestTrue(TEXT("the warrior learns vitality1"), Offers(Warrior, "vitality1"));
	TestFalse(TEXT("the warrior cannot learn bow1"), Offers(Warrior, "bow1"));
	TestFalse(TEXT("the warrior cannot learn fire1"), Offers(Warrior, "fire1"));
	TestTrue(TEXT("the mage learns fire1"), Offers(Mage, "fire1"));
	TestTrue(TEXT("the mage learns mana1"), Offers(Mage, "mana1"));
	TestFalse(TEXT("the mage cannot learn axe1"), Offers(Mage, "axe1"));
	TestFalse(TEXT("the mage cannot learn vitality1"), Offers(Mage, "vitality1"));

	// The purchase (AEIUnit::Train -> Perks::learn) refuses what the list leaves out.
	ei::play::Training T;
	float Exp = 1.0e7f;
	TestFalse(TEXT("the warrior's fire1 purchase is refused"), Perks.learn(T, Exp, "fire1", &Warrior));
	TestTrue(TEXT("the refused purchase costs nothing"), T.perks.empty() && Exp == 1.0e7f);
	TestTrue(TEXT("the mage buys fire1"), Perks.learn(T, Exp, "fire1", &Mage));

	// The camp's skills list, shared by every seat, offers the same set.
	const ei::camp::SkillsView View = ei::camp::skillsView(Perks, Fresh, 1.0e7f, true, true, 0, 0, &Warrior);
	bool bAxe = false, bFire = false;
	for (const ei::camp::SkillLine& Line : View.lines)
	{
		if (Line.kind != ei::camp::SkillLine::Available) continue;
		bAxe |= Line.code == "axe1";
		bFire |= Line.code == "fire1";
	}
	TestTrue(TEXT("the camp offers the warrior axe1"), bAxe);
	TestFalse(TEXT("the camp does not offer the warrior fire1"), bFire);
	return !HasAnyErrors();
}
#endif
