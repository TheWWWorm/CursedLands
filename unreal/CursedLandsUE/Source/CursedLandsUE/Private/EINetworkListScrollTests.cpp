#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopFrontend.h"
#include "EINetworkPanel.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINetworkListScrollTest, "CursedLands.Menu.Network.JoinListWheelStaysInRange",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEINetworkListScrollTest::RunTest(const FString& Parameters)
{
	using ei::netmenu::Page;
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	UGameInstance* Game = nullptr;
	if (GEngine) for (const FWorldContext& C : GEngine->GetWorldContexts()) if (auto* W = C.World(); W && W->GetGameInstance()) { Game = W->GetGameInstance(); break; }
	auto* Fe = Game ? Game->GetSubsystem<UEICoopFrontend>() : nullptr;
	if (!TestNotNull(TEXT("front end"), Fe)) return false;
	const Page WasPage = Fe->Page; const TArray<FString> WasBook = Fe->Book;
	TSharedRef<SEINetworkPanel> Panel = SNew(SEINetworkPanel);
	Panel->Setup(Fe);
	ON_SCOPE_EXIT { Panel->bUp = false; Fe->Page = WasPage; Fe->Book = WasBook; };
	Fe->Book.Reset();
	for (int32 I = 0; I < 7; ++I) Fe->Book.Add(FString::Printf(TEXT("a%d"), I));       // 7 recent addresses, 5 rows shown
	Panel->ShowPage(Page::JoinCoop);
	Panel->bUp = true;

	const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(800, 600)).CreateTitleBar(false);
	const FGeometry Root = FGeometry::MakeRoot(FVector2f(800, 600), FSlateLayoutTransform());
	const auto Paint = [&]()
	{
		FHittestGrid Grid; FSlateWindowElementList List(Window);
		const FPaintArgs Args(nullptr, Grid, FVector2f::ZeroVector, FSlateApplication::Get().GetCurrentTime(), 0.02f);
		Panel->OnPaint(Args, Root, FSlateRect(0, 0, 800, 600), List, 0, FWidgetStyle(), true);
	};
	const auto Shown = [&](int32 I) { return Panel->HasTarget(FString::Printf(TEXT("book:a%d"), I)); };
	const auto Wheel = [&](const FVector2D& At, float Delta)
	{
		const FPointerEvent E(0, At, At, TSet<FKey>(), EKeys::MouseWheelAxis, Delta, FModifierKeysState());
		Panel->OnMouseWheel(Root, E);
	};
	Paint();
	if (!TestTrue(TEXT("the first five addresses are rows"), Shown(0) && Shown(4) && !Shown(5))) return false;
	FVector2D Over;
	if (!TestTrue(TEXT("a row's place"), Panel->TargetAbsolute(TEXT("book:a0"), Over))) return false;

	for (int32 I = 0; I < 10; ++I) Wheel(Over, -1.0f);          // ten notches down over the list
	Paint();
	TestTrue(TEXT("the list stops at its last full page"), !Shown(1) && Shown(2) && Shown(6));
	Wheel(Over, 1.0f);                                          // one notch up
	Paint();
	TestTrue(TEXT("one notch up moves it at once (before: the stored position was 10, so 9: no move)"), Shown(1) && Shown(5) && !Shown(6));
	for (int32 I = 0; I < 3; ++I) Wheel(FVector2D(2.0, 2.0), -1.0f);   // the wheel off the list, in the panel's corner
	Paint();
	TestTrue(TEXT("a wheel away from the list does not scroll it (before: it did)"), Shown(1) && !Shown(6));
	return !HasAnyErrors();
}
#endif
