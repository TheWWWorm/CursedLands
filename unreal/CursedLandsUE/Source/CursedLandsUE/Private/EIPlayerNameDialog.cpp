#include "EIPlayerNameDialog.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Engine/UserInterfaceSettings.h"
#include "EIModPanel.h"

#include "EICoopFrontend.h"
#include "EIFormats_hud.h"
#include "EIFormats_netmenu.h"
#include "EIFormats_options.h"
#include "EIGameSetup.h"
#include "EIOptions.h"
#include "EIStoneButton.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace EIPlayerName
{
TFunction<void()> Open(UWorld* World, TFunction<void()> OnClosed)
{
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	UEICoopFrontend* Front = World ? UEICoopFrontend::Get(World) : nullptr;
	if (!Viewport || !Front || !FSlateApplication::IsInitialized()) return {};
	FVector2D Size(1920.0, 1080.0);
	Viewport->GetViewportSize(Size);
	const float S = ei::menu::setupScale(float(Size.X) - 32.0f, float(Size.Y) - 32.0f) / FMath::Max(Viewport->GetDPIScale(), 0.1f);
	TSharedPtr<SEditableTextBox> Edit;
	TSharedPtr<SWidget> Root;
	TWeakObjectPtr<UGameViewportClient> WeakViewport(Viewport);
	TSharedRef<TWeakPtr<SWidget>> Self = MakeShared<TWeakPtr<SWidget>>();
	const TSharedRef<TFunction<void()>> Closed = MakeShared<TFunction<void()>>(MoveTemp(OnClosed));
	const auto Close = [WeakViewport, Self, Closed]
	{
		const TSharedPtr<SWidget> W = Self->Pin();
		if (!W) return;
		if (UGameViewportClient* V = WeakViewport.Get()) V->RemoveViewportWidgetContent(W.ToSharedRef());
		*Self = nullptr;
		if (*Closed) {const TFunction<void()> Then = MoveTemp(*Closed);*Closed = nullptr;Then();}
	};
	TWeakObjectPtr<UEICoopFrontend> WeakFront(Front);
	const FSlateFontInfo Body = EIUIFont::Info(FMath::RoundToInt(22.0f * S));
	SAssignNew(Root, SOverlay)
	+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
	[
		SNew(SBox).WidthOverride(600.0f * S).HeightOverride(300.0f * S)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()[SNew(SEICarvedPanel).Scale(S)]
			+ SOverlay::Slot().Padding(24.0f * S)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 16.0f * S)
				[SNew(STextBlock).Font(EIUIFont::Info(FMath::RoundToInt(32.0f * S))).ColorAndOpacity(EIUIFont::TextColor).Text(FText::FromString(EIText::T(TEXT("Player name"))))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 16.0f * S)
				[SNew(STextBlock).Font(Body).AutoWrapText(true).ColorAndOpacity(FLinearColor(FColor(0xa0, 0xa0, 0xa0))).Text(FText::FromString(EIText::T(TEXT("Saved on this device and used automatically for multiplayer and autochess."))))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 16.0f * S)
				[SAssignNew(Edit, SEditableTextBox).Font(Body).Text(FText::FromString(Front->PlayerName))]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12.0f * S, 0)
					[EIStone::Button(EIText::T(TEXT("Save")), NAME_None, S, FSimpleDelegate::CreateLambda([Close, WeakFront, WeakEdit = TWeakPtr<SEditableTextBox>(Edit)]
					{
						const TSharedPtr<SEditableTextBox> Line = WeakEdit.Pin();
						if (UEICoopFrontend* F = WeakFront.Get(); F && Line.IsValid())
						{
							const std::string Clean = ei::netmenu::cleanName(TCHAR_TO_UTF8(*Line->GetText().ToString()));
							if (!Clean.empty())
							{
								F->PlayerName = UTF8_TO_TCHAR(Clean.c_str());
								F->SaveProfile();
							}
						}
						Close();
					}))]
					+ SHorizontalBox::Slot().AutoWidth()
					[EIStone::Button(EIText::T(TEXT("Cancel")), NAME_None, S, FSimpleDelegate::CreateLambda([Close] { Close(); }))]
				]
			]
		]
	];
	*Self = Root;
	Viewport->AddViewportWidgetContent(Root.ToSharedRef(), Layer);
	FSlateApplication::Get().SetKeyboardFocus(Edit);
	return Close;
}

TSharedPtr<SEIGameSetup> OpenSetup(UWorld* World, TFunction<void()> OnClosed)
{
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport || !FSlateApplication::IsInitialized()) return nullptr;
	TSharedRef<SEIGameSetup> Setup = SNew(SEIGameSetup);
	Setup->SetTextures(EIStone::RimSheet(), EIStone::FaceSheet());
	TWeakObjectPtr<UGameViewportClient> WeakViewport(Viewport);
	TWeakPtr<SEIGameSetup> Weak = Setup;
	// DifficultyPanel._open_mods during play: Mods and rules on its Game rules page (ModPanel.open("rules")).
	Setup->OnProfiles = [WeakViewport, Weak]
	{
		UGameViewportClient* V = WeakViewport.Get();
		const TSharedPtr<SEIGameSetup> S = Weak.Pin();
		if (!V || !S.IsValid())
		{
			if (S.IsValid()) S->bProfilesOpen = false;
			return;
		}
		FVector2D Size(1920.0, 1080.0);
		V->GetViewportSize(Size);
		const float Dpi = FMath::Max(0.1f, GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(int32(Size.X), int32(Size.Y))));
		Size /= Dpi;
		const float K = ei::menu::setupScale(float(Size.X) * Dpi - 32.0f, float(Size.Y) * Dpi - 32.0f) / Dpi;
		TSharedRef<SEIModPanel> Panel = SNew(SEIModPanel, K, true);
		// The panel replaces the setup while it is up, over the dimmed field (the menu's SetDim).
		S->SetVisibility(EVisibility::Collapsed);
		TSharedRef<SBorder> Overlay = SNew(SBorder).Padding(0).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.6f))
			.OnMouseButtonDown_Lambda([](const FGeometry&, const FPointerEvent&) { return FReply::Handled(); })
			[SNew(SOverlay) + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
				[SNew(SBox).WidthOverride(FMath::Min(float(Size.X) - 32.0f, 920.0f * K)).MaxDesiredHeight(FMath::Min(float(Size.Y) - 32.0f, 660.0f * K))[Panel]]];
		TWeakPtr<SWidget> WeakOverlay = Overlay;
		Panel->OnClose = [WeakViewport, Weak, WeakOverlay]
		{
			if (UGameViewportClient* View = WeakViewport.Get())
				if (const TSharedPtr<SWidget> O = WeakOverlay.Pin()) View->RemoveViewportWidgetContent(O.ToSharedRef());
			if (const TSharedPtr<SEIGameSetup> Back = Weak.Pin())
			{
				Back->SetVisibility(EVisibility::Visible);
				Back->bProfilesOpen = false;
				Back->RefreshProfile();
				FSlateApplication::Get().SetKeyboardFocus(Back.ToSharedRef());
			}
		};
		V->AddViewportWidgetContent(Overlay, 1005);
		FSlateApplication::Get().SetKeyboardFocus(Panel);
	};
	const auto Remove = [WeakViewport, Weak, OnClosed = MoveTemp(OnClosed)]
	{
		if (UGameViewportClient* V = WeakViewport.Get())
			if (const TSharedPtr<SEIGameSetup> W = Weak.Pin()) V->RemoveViewportWidgetContent(W.ToSharedRef());
		if (OnClosed) OnClosed();
	};
	Setup->OnDone = [Remove](int32 Level)
	{
		EIOptions::Set("difficulty", Level);
		ei::options::Values V = EIOptions::Values();
		EIOptions::Commit(V);
		Remove();
	};
	Setup->OnCancel = Remove;
	Viewport->AddViewportWidgetContent(Setup, 1004);
	Setup->Open(false, EIOptions::Get("difficulty"));
	return Setup;
}
}
