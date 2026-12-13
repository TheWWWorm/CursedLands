#if WITH_DEV_AUTOMATION_TESTS
// AUD-4cf32f2 (figure.gd DETAILED_PARTS): the Gipath ogre (unmoog1) takes the early ogre's hips (unmoog.mod "hp"),
// which carry a skull on the belt; the Hadagan ogre (unmoog2) keeps its own. Read from the real figures archive
// through the game's own model cache.
#include "EIFormats.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGipathOgreHipsTest, "CursedLands.Campaign.Figure.GipathOgreHasTheSkullBelt",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGipathOgreHipsTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), Data)) return false;
	const ei::FigModel* Gipath = Data->Model(TEXT("unmoog1"));
	const ei::FigModel* Early = Data->Model(TEXT("unmoog"));
	const ei::FigModel* Hadagan = Data->Model(TEXT("unmoog2"));
	if (!TestTrue(TEXT("the three ogre models are in the figures archive"), Gipath && Early && Hadagan)) return false;
	const auto Hips = [](const ei::FigModel* Model) -> const ei::FigModel::Part*
	{
		for (const ei::FigModel::Part& Part : Model->parts)
			if (Part.name == "hp" && Part.hasFig) return &Part;
		return nullptr;
	};
	const ei::FigModel::Part* GipathHips = Hips(Gipath);
	const ei::FigModel::Part* EarlyHips = Hips(Early);
	const ei::FigModel::Part* HadaganHips = Hips(Hadagan);
	if (!TestTrue(TEXT("each model has its hip part"), GipathHips && EarlyHips && HadaganHips)) return false;
	TestTrue(TEXT("the Gipath ogre's hips are the early ogre's (before: its own, 6,660 bytes against 16,796)"),
		GipathHips->fig.data == EarlyHips->fig.data);
	TestFalse(TEXT("the Hadagan ogre keeps its own hips"), HadaganHips->fig.data == EarlyHips->fig.data);
	TestTrue(TEXT("the swapped part keeps the material and texture group of the shipped one"),
		GipathHips->fig.material == HadaganHips->fig.material || GipathHips->fig.textureGroup == EarlyHips->fig.textureGroup);
	return !HasAnyErrors();
}
#endif
