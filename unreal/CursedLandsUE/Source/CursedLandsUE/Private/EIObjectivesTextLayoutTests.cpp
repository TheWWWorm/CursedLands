#if WITH_DEV_AUTOMATION_TESTS
// AUD-cfce864: the objectives map split, measured and wrapped the unchanged quest and zone descriptions on every
// paint (a pulsing marker repaints it), and submitted every description line, those outside its box included. Godot
// keeps them in rich-text controls replaced on a selection or zone change. The rows are kept now while the texts and
// the font size stay; a row outside its box draws nothing. gz1g's first quest, at 1440p and 4K, EN/RU/DE.
#include "EIGameData.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EIZoneObjectives.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIObjectivesTextLayoutTest, "CursedLands.UI.ObjectivesTextWrapsOncePerLayout",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIObjectivesTextLayoutTest::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen()) { GI = Context.World()->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("a game instance with an open campaign"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
	if (!TestNotNull(TEXT("the seat's script state"), Script)) return false;
	Script->SetGuestVar("q.gz1g.q0g", 1.0f);
	const FString Was = EIText::Language();
	ON_SCOPE_EXIT { EIText::SetLanguage(Was); };

	const auto Paint = [&](const TSharedRef<SEIZoneObjectives>& Page, const FVector2f& Size)
	{
		const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(Size)).CreateTitleBar(false);
		FHittestGrid Grid;
		FSlateWindowElementList List(Window);
		const FGeometry Root = FGeometry::MakeRoot(Size, FSlateLayoutTransform());
		const FPaintArgs Args(nullptr, Grid, FVector2f::ZeroVector, FSlateApplication::Get().GetCurrentTime(), 0.0f);
		Page->Paint(Args, Root, FSlateRect(0, 0, Size.X, Size.Y), List, 0, FWidgetStyle(), true);
	};
	for (const TCHAR* Lang : {TEXT("en"), TEXT("ru"), TEXT("de")})
	{
		EIText::SetLanguage(Lang);
		const TSharedRef<SEIZoneObjectives> Page = SNew(SEIZoneObjectives);
		Page->Setup(World);
		Page->Open(SEIZoneObjectives::EMode::Field, TEXT("gz1g"), {}, {}, nullptr);
		ON_SCOPE_EXIT { Page->Close(); };
		const int32 Row = Page->Quests.IndexOfByKey(TEXT("q0g"));
		if (!TestTrue(FString(Lang) + TEXT(": Gipat's first quest is listed"), Row >= 0)) continue;
		Page->SelectRow(Row);
		if (!TestTrue(FString(Lang) + TEXT(": a description"), !Page->Desc.empty())) continue;
		const FVector2f QHD(2560, 1440), UHD(3840, 2160);
		Paint(Page, QHD);
		TestEqual(FString(Lang) + TEXT(": the first paint lays the text out"), Page->TextLayouts, 1);
		const TArray<TArray<SEIZoneObjectives::FTextPiece>> Rows = Page->DescRows;
		TestTrue(FString(Lang) + TEXT(": the description has rows"), Rows.Num() > 0);
		// The marker pulses and the page repaints: no new layout (before: one per paint).
		for (int32 I = 0; I < 5; ++I)
		{
			Page->Clock += 0.1f;
			Paint(Page, QHD);
		}
		TestEqual(FString(Lang) + TEXT(": repaints reuse the layout"), Page->TextLayouts, 1);
		TestEqual(FString(Lang) + TEXT(": with the same rows"), Page->DescRows.Num(), Rows.Num());
		// Scrolled past its box: rows above it draw nothing.
		const int32 DrawsBefore = Page->DescTextDraws;
		Paint(Page, QHD);
		const int32 PerPaint = Page->DescTextDraws - DrawsBefore;
		Page->DescBar.maxPos = 1e6f;
		Page->DescBar.setPos(1e5f);
		const int32 Scrolled = Page->DescTextDraws;
		Paint(Page, QHD);
		TestEqual(FString(Lang) + TEXT(": a scroll reuses the layout"), Page->TextLayouts, 1);
		TestEqual(FString(Lang) + TEXT(": rows outside the box submit no text (before: every row)"), Page->DescTextDraws - Scrolled, 0);
		TestTrue(FString(Lang) + TEXT(": rows in the box are drawn"), PerPaint > 0);
		Page->DescBar.setPos(0.0f);
		// 4K: its font size lays the text out again; a quest state change does too.
		Paint(Page, UHD);
		TestEqual(FString(Lang) + TEXT(": a new size lays out again"), Page->TextLayouts, 2);
		const auto& Doc = Script->QuestDoc("q0g");
		if (!Doc.objectives.empty())
		{
			const std::string Key = "q.gz1g.q0g." + std::to_string(Doc.objectives.rbegin()->first);
			Script->SetGuestVar(Key, 2.0f);
			Page->Tick(FGeometry(), 0.0, 0.05f);
			Paint(Page, UHD);
			TestEqual(FString(Lang) + TEXT(": a changed description lays out again"), Page->TextLayouts, 3);
			Script->SetGuestVar(Key, 0.0f);
		}
	}
	return !HasAnyErrors();
}
#endif
