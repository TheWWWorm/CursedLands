#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EIFormats_wikipage.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

// PAR-59dfcbd: no item page lists one property twice (a potion listed "Charge capacity" twice).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiItemRowsOnceTest, "CursedLands.Wiki.Page.ItemPropertiesListedOnce",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIWikiItemRowsOnceTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* W = Context.World(); W && W->GetGameInstance()) {Data = W->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>(); break;}
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen() && Data->Game().db)) return false;
	ei::wiki::page::Options Options;
	Options.language = "en";            // the row label is then the English "Charge capacity"
	ei::wiki::cut::Data Cut;
	ei::wiki::page::Model Model;
	Model.rebuild(Data->Game(), Cut, Options);
	const std::string Label = "Charge capacity";
	int32 Items = 0, WithRow = 0, MostRows = 0;
	for (const auto& [Key, Entry] : Model.entries())
	{
		if (Entry.kind != "item") continue;
		const std::string Html = Model.page(Key).html;
		int32 Rows = 0;
		for (size_t At = Html.find(Label); At != std::string::npos; At = Html.find(Label, At + Label.size())) ++Rows;
		++Items;
		WithRow += Rows > 0 ? 1 : 0;
		MostRows = FMath::Max(MostRows, Rows);
		if (Rows > 1) AddError(FString::Printf(TEXT("%s lists Charge capacity %d times"), UTF8_TO_TCHAR(Key.c_str()), Rows));
	}
	TestTrue(TEXT("the catalogue has item pages"), Items > 100);
	TestTrue(TEXT("and they show the row at all (the label is the English one)"), WithRow > 50);
	TestEqual(TEXT("no page lists it twice (before: every potion and quick item did)"), MostRows, 1);
	return !HasAnyErrors();
}
#endif
