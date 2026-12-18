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

// PAR-4125143: the guide pages of the wiki taught the mouse whatever device was in use.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiGuideDeviceTest, "CursedLands.Wiki.Page.GuideTeachesTheDeviceInUse",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIWikiGuideDeviceTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* W = Context.World(); W && W->GetGameInstance()) {Data = W->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>(); break;}
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const std::string Key = "guide/zt1", MouseLine = "Click the ground to move";
	ei::wiki::cut::Data Cut;
	ei::wiki::page::Options Mouse;
	Mouse.language = "en";
	ei::wiki::page::Model ByMouse;
	ByMouse.rebuild(Data->Game(), Cut, Mouse);
	if (!TestTrue(TEXT("the movement page"), ByMouse.has(Key))) return false;
	TestTrue(TEXT("it teaches the mouse to a mouse player (control)"), ByMouse.page(Key).html.find(MouseLine) != std::string::npos);
	ei::wiki::page::Options Pad = Mouse;
	Pad.device.pad = true;
	Pad.device.stickLeft = "LSTICK";
	Pad.device.system = "START";
	ei::wiki::page::Model ByPad;
	ByPad.rebuild(Data->Game(), Cut, Pad);
	const std::string Html = ByPad.page(Key).html;
	TestTrue(TEXT("and the stick to a gamepad player (before: the mouse line)"), Html.find("Move with LSTICK.") != std::string::npos);
	TestTrue(TEXT("without the mouse line"), Html.find(MouseLine) == std::string::npos);
	return !HasAnyErrors();
}
#endif
