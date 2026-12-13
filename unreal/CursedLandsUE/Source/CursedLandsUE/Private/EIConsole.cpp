#include "EIConsoleSubsystem.h"

#include "Dom/JsonObject.h"
#include "EIDiagnostics.h"
#include "EIGameEngine.h"
#include "EIFormats_console.h"
#include "HAL/FileManager.h"
#include "Input/Reply.h"
#include "EIGameData.h"
#include "EICoopSessionIdentity.h"
#include "EILmp.h"
#include "EISaveScreens.h"

void EIMapClearKeptMaps();  // EIMapActor.cpp
#include "EIMovieSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EICampaignViewController.h"
#include "EIMapActor.h"
#include "EIGridNav.h"
#include "EIScriptSubsystem.h"
#include "EISideQuests.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformFileManager.h"
#include "Input/Events.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RHI.h"
#include "UnrealClient.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
FString ConsoleT(const char* English) { return EIText::T(UTF8_TO_TCHAR(English)); }
FString ConsoleF(const TCHAR* English, const FString& A)
{
	FString T = EIText::T(English);
	T.ReplaceInline(TEXT("%s"), *A);
	return T;
}
std::string ConsoleUtf(const FString& S) { return TCHAR_TO_UTF8(*S); }
FString ConsoleWide(const std::string& S) { return UTF8_TO_TCHAR(S.c_str()); }
// ConsoleCatalog's texts in the player's language, and its lower case for any letters.
std::string ConsoleTranslate(const std::string& English) { return ConsoleUtf(ConsoleT(English.c_str())); }
std::string ConsoleLower(const std::string& Text) { return ConsoleUtf(ConsoleWide(Text).ToLower()); }
// A caret between UTF-16 units and the catalog's UTF-8 bytes.
size_t ConsoleBytes(const FString& Text, int32 Column) { return ConsoleUtf(Text.Left(Column)).size(); }
int32 ConsoleColumn(const std::string& Text, size_t Bytes) { return ConsoleWide(Text.substr(0, Bytes)).Len(); }

bool ConsoleFloat(const FString& S, float& Out)
{
	if (!S.IsNumeric()) return false;
	Out = FCString::Atof(*S);
	return FMath::IsFinite(Out);
}

FString ConsoleDescribe(const AEIUnit* U)
{
	const FVector P = U->GetActorLocation();
	return FString::Printf(TEXT("%s [id %d]  HP %.1f/%.1f  %s %.1f/%.1f  %s %.2f, %.2f"), *U->DisplayName, U->ScriptId, U->HP, U->Stats.MaxHP,
		*EIText::T(TEXT("Energy")), U->Mana, U->Stats.MaxMana, *EIText::T(TEXT("Position")), P.X / 100.0, -P.Y / 100.0);
}
}

// A text box the console keys reach before it edits: Enter, Tab, Up, Down, Esc.
class SEIConsole : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEIConsole) {}
	SLATE_END_ARGS()

	UEIConsoleSubsystem* Owner = nullptr;
	TSharedPtr<SEditableTextBox> Input, Find;
	TSharedPtr<SVerticalBox> OutputLines, SuggestionLines;
	TSharedPtr<SBox> SuggestionBox;
	std::vector<ei::console::Candidate> Candidates;
	int32 SuggestionIndex = 0, Caret = 0;
	bool bEditing = false;
	TSharedPtr<SScrollBox> Scroll;
	TSharedPtr<STextBlock> Title, Hint;
	TSharedPtr<SButton> Unlock;
	TSharedPtr<SBox> Panel;
	TSharedPtr<SWidget> FindRow;
	TSharedPtr<SConstraintCanvas> Canvas;
	SConstraintCanvas::FSlot* Slot = nullptr;
	int32 HistoryIndex = 0;
	FString Draft;
	// The output rows shown, by their line's place in all printed lines, and what they were built for (AUD-3ba6726).
	TArray<TPair<int64, TSharedRef<SWidget>>> Rows;
	int64 RenderedEnd = 0;
	int32 RenderedGeneration = -1;
	FString RenderedNeedle;

	FSlateFontInfo Font() const { return EIUIFont::ConsoleMono(Owner ? Owner->FontSize : 16); }
	// game_console.gd sets its mono font on the output alone; a panel's font override does not reach its children.
	FSlateFontInfo UiFont() const { return EIUIFont::Sans(16); }
	FSlateFontInfo InputFont() const { return EIUIFont::Sans(Owner ? Owner->FontSize : 16); }

	TSharedRef<SWidget> Button(const char* Text, const char* Tip, TFunction<void()> Action)
	{
		return SNew(SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).ContentPadding(FMargin(6.0f, 2.0f)).OnClicked_Lambda([Action]() { Action(); return FReply::Handled(); }).ToolTipText(FText::FromString(ConsoleT(Tip)))
			[SNew(STextBlock).Text(FText::FromString(ConsoleT(Text))).ColorAndOpacity(FLinearColor(FColor(0xd5, 0xde, 0xed))).Font_Lambda([this] { return UiFont(); })];
	}

	void Construct(const FArguments&)
	{
		ChildSlot
		[
			SAssignNew(Canvas, SConstraintCanvas)
			+ SConstraintCanvas::Slot().Expose(Slot)
			[
				SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(FColor(0x15, 0x1d, 0x2a, 0xf5))).Padding(10.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[SAssignNew(Title, STextBlock).Font_Lambda([this] { return UiFont(); }).ColorAndOpacity(FLinearColor(FColor(0x9e, 0xcf, 0xff)))]
						+ SHorizontalBox::Slot().AutoWidth()[SAssignNew(Unlock, SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).ContentPadding(FMargin(6.0f, 2.0f)).OnClicked_Lambda([this]() { Owner->Run(TEXT("thingamabob")); FocusInput(); return FReply::Handled(); })
							.ToolTipText(FText::FromString(ConsoleT("Unlock console commands.")))[SNew(STextBlock).Text(FText::FromString(ConsoleT("Enable commands"))).ColorAndOpacity(FLinearColor(FColor(0xd5, 0xde, 0xed))).Font_Lambda([this] { return UiFont(); })]]
						+ SHorizontalBox::Slot().AutoWidth()[Button("Help", "Search commands and examples.", [this] { Owner->Run(TEXT("help")); FocusInput(); })]
						+ SHorizontalBox::Slot().AutoWidth()[Button("Find", "Find in console output (Ctrl+F).", [this] { ToggleFind(); })]
						+ SHorizontalBox::Slot().AutoWidth()[Button("Copy", "Copy console output.", [this] { Owner->Run(TEXT("copy")); })]
						+ SHorizontalBox::Slot().AutoWidth()[Button("A−", "Decrease console text size.", [this] { Resize(-1); })]
						+ SHorizontalBox::Slot().AutoWidth()[Button("A+", "Increase console text size.", [this] { Resize(1); })]
						+ SHorizontalBox::Slot().AutoWidth()[Button("×", "Close console (Esc).", [this] { Owner->Toggle(); })]
						+ SHorizontalBox::Slot().FillWidth(1.0f)[SNew(SSpacer)]
					]
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Find, SEditableTextBox).Visibility(EVisibility::Collapsed).Font_Lambda([this] { return UiFont(); })
						.HintText(FText::FromString(ConsoleT("Find in output…")))
						.OnTextChanged_Lambda([this](const FText&) { Render(); })]
					+ SVerticalBox::Slot().FillHeight(1.0f)[SAssignNew(Scroll, SScrollBox) + SScrollBox::Slot()[SAssignNew(OutputLines, SVerticalBox)]]
					// ConsoleCatalog's suggestions over the line being typed.
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(SuggestionBox, SBox).Visibility(EVisibility::Collapsed).MaxDesiredHeight_Lambda([this] { return FOptionalSize(float(Owner ? Owner->FontSize : 16) * 8.0f); })
						[SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(SuggestionLines, SVerticalBox)]]]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[SNew(STextBlock).Text(FText::FromString(TEXT(">"))).Font_Lambda([this] { return UiFont(); }).ColorAndOpacity(FLinearColor(FColor(0x9e, 0xcf, 0xff)))]
							+ SHorizontalBox::Slot().FillWidth(1.0f)[SNew(SBox).MinDesiredHeight_Lambda([this] { return FOptionalSize(float(Owner ? Owner->FontSize : 16) * 3.0f); })[SAssignNew(Input, SEditableTextBox).Font_Lambda([this] { return InputFont(); }).ClearKeyboardFocusOnCommit(false)
								.HintText(FText::FromString(ConsoleT("Type a command or help…")))
								.SelectAllTextWhenFocused(false).OnKeyDownHandler_Lambda([this](const FGeometry&, const FKeyEvent& E) { return InputKey(E); })
								.OnKeyCharHandler_Lambda([this](const FGeometry&, const FCharacterEvent&) { return OpeningChar() ? FReply::Handled() : FReply::Unhandled(); })
.OnCursorMovedWithSelection_Lambda([this](const FTextLocation& At, const FTextSelection&) { CaretMoved(At.GetOffset()); })
								.OnTextChanged_Lambda([this](const FText& T) { Changed(T.ToString()); })]]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)[SAssignNew(Hint, STextBlock).Font_Lambda([this] { return UiFont(); }).ColorAndOpacity(FLinearColor(FColor(0xac, 0xbb, 0xd0)))]
				]
			]
		];
		Refresh();
	}

	// CL-224: the key that opens the console is taken before every widget (FEIConsoleKeys), but Windows follows its
	// key-down with the key's character (` or, on a Russian layout, ё), which reached the input just focused and was
	// typed into it. The first character inside this short window after an opening is that key's own and is dropped.
	double OpeningCharUntil = 0.0;
	void ExpectOpeningChar() { OpeningCharUntil = FPlatformTime::Seconds() + 0.25; }
	bool OpeningChar()
	{
		const bool bTheKeys = FPlatformTime::Seconds() < OpeningCharUntil;
		OpeningCharUntil = 0.0;
		return bTheKeys;
	}

	void FocusInput()
	{
		if (FSlateApplication::IsInitialized() && Input.IsValid()) FSlateApplication::Get().SetAllUserFocus(Input.ToSharedRef(), EFocusCause::SetDirectly);
	}

	void ToggleFind()
	{
		const bool bShow = Find->GetVisibility() == EVisibility::Collapsed;
		Find->SetVisibility(bShow ? EVisibility::Visible : EVisibility::Collapsed);
		if (bShow) FSlateApplication::Get().SetAllUserFocus(Find.ToSharedRef(), EFocusCause::SetDirectly);
		else { Find->SetText(FText::GetEmpty()); FocusInput(); }
		Render();
	}

	void Resize(int32 Delta)
	{
		Owner->FontSize = FMath::Clamp(Owner->FontSize + Delta, 12, 32);
		Owner->Prefs(true);
		Render();
	}

	bool bTextChanging = false;
	int32 PlacedCaret = -1;  // SetInput's own caret, which arrives later: no suggestions for it

	void CaretMoved(int32 Column)
	{
		Caret = Column;
		if (Column == PlacedCaret)
		{
			PlacedCaret = -1;
			return;
		}
		PlacedCaret = -1;
		if (!bEditing && !bTextChanging) Complete(false);
	}

	void RefreshHint(const FString& Text)
	{
		Hint->SetText(FText::FromString(ConsoleWide(ei::console::hint(ConsoleUtf(Text), ConsoleTranslate, ConsoleLower))));
	}

	void SetInput(const FString& Text, int32 Column = -1)
	{
		// _set_input: the line changes, the suggestions go. It never runs anything.
		bEditing = true;
		Input->SetText(FText::FromString(Text));
		Caret = Column < 0 ? Text.Len() : Column;
		Input->GoTo(FTextLocation(0, Caret));
		PlacedCaret = Caret;
		bCompleteNext = false;
		bEditing = false;
		HideSuggestions();
		RefreshHint(Text);
	}

	void Changed(const FString& Raw)
	{
		if (bEditing) return;
		// _changed: one line, 4096 at most (a paste with line breaks never runs).
		PlacedCaret = -1;
		FString Text = Raw.Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" ")).Left(4096);
		if (Text != Raw)
		{
			SetInput(Text, FMath::Min(Caret, Text.Len()));
			return;
		}
		Caret = FMath::Min(Caret, Text.Len());
		// The new caret arrives after the text: an edit at the end moves it along.
		bTextChanging = true;
		RefreshHint(Text);
		bTextChanging = false;
		bCompleteNext = true;
	}

	bool bCompleteNext = false;

	virtual void Tick(const FGeometry& G, const double Now, const float Dt) override
	{
		SCompoundWidget::Tick(G, Now, Dt);
		if (bCompleteNext)
		{
			bCompleteNext = false;
			Complete(false);
		}
	}

	void HideSuggestions()
	{
		Candidates.clear();
		if (SuggestionBox.IsValid()) SuggestionBox->SetVisibility(EVisibility::Collapsed);
	}

	bool SuggestionsUp() const { return SuggestionBox.IsValid() && SuggestionBox->GetVisibility() == EVisibility::Visible; }

	void Complete(bool bForce)
	{
		// _complete: what fits at the caret; an empty line offers nothing until asked.
		if (bEditing || !Owner || !Owner->IsOpen()) return;
		const FString Text = Input->GetText().ToString();
		RefreshHint(Text);
		if (Text.IsEmpty() && !bForce)
		{
			HideSuggestions();
			return;
		}
		const std::string Typed = ConsoleUtf(Text);
		Candidates = ei::console::candidates(Typed, ConsoleBytes(Text, FMath::Min(Caret, Text.Len())), Owner->Live(Typed), ConsoleTranslate, ConsoleLower);
		ShowCandidates();
	}

	void ShowCandidates()
	{
		SuggestionIndex = 0;
		RenderCandidates();
		if (!Candidates.empty() && !Candidates[0].help.empty()) Hint->SetText(FText::FromString(ConsoleWide(Candidates[0].help)));
	}

	void RenderCandidates()
	{
		SuggestionLines->ClearChildren();
		for (int32 I = 0; I < int32(Candidates.size()); ++I)
		{
			const ei::console::Candidate& C = Candidates[size_t(I)];
			const FString Label = ConsoleWide(C.text) + (C.help.empty() ? FString() : TEXT("   ·   ") + ConsoleWide(C.help));
			SuggestionLines->AddSlot().AutoHeight()
			[
				SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(I == SuggestionIndex ? FLinearColor(FColor(0x35, 0x4c, 0x70)) : FLinearColor(0, 0, 0, 0)).Padding(4.0f, 1.0f)
				.OnMouseButtonDown_Lambda([this, I](const FGeometry&, const FPointerEvent&) { Accept(I); return FReply::Handled(); })
				.ToolTipText(FText::FromString(Label))
				[SNew(STextBlock).Text(FText::FromString(Label)).Font(Font()).ColorAndOpacity(FLinearColor(FColor(0xd5, 0xde, 0xed)))]
			];
		}
		SuggestionBox->SetVisibility(Candidates.empty() ? EVisibility::Collapsed : EVisibility::Visible);
	}

	void Accept(int32 Index)
	{
		// _accept_completion: into the line, the rest of the line kept. It runs nothing.
		if (Index < 0 || Index >= int32(Candidates.size())) return;
		const ei::console::Candidate C = Candidates[size_t(Index)];
		const std::string Typed = ConsoleUtf(Input->GetText().ToString());
		const std::string Line = Typed.substr(0, C.start) + C.insert + Typed.substr(C.end);
		SetInput(ConsoleWide(Line).Left(4096), ConsoleColumn(Line, C.start + C.offset));
		FocusInput();
	}

	void HistoryChoices()
	{
		// _history_choices: the newest commands holding what is typed, at most 16.
		Candidates.clear();
		const FString Text = Input->GetText().ToString();
		for (int32 I = Owner->History.Num() - 1; I >= 0 && Candidates.size() < 16; --I)
		{
			if (!Owner->History[I].Contains(Text)) continue;
			ei::console::Candidate C;
			C.text = C.insert = ConsoleUtf(Owner->History[I]);
			C.help = ConsoleUtf(ConsoleT("Command history"));
			C.start = 0;
			C.end = ConsoleUtf(Text).size();
			C.offset = C.insert.size();
			Candidates.push_back(C);
		}
		ShowCandidates();
	}

	FReply InputKey(const FKeyEvent& E)
	{
		const FKey K = E.GetKey();
		const bool bCtrl = E.IsControlDown();
		if (K == EKeys::Enter)
		{
			const FString Line = Input->GetText().ToString();
			SetInput(FString());
			Owner->Submit(Line);
			HistoryIndex = Owner->History.Num();
			return FReply::Handled();
		}
		if (K == EKeys::Escape)
		{
			// Suggestions first, then the find row, then the console.
			if (SuggestionsUp()) HideSuggestions();
			else if (Find->GetVisibility() != EVisibility::Collapsed) ToggleFind();
			else Owner->Toggle();
			return FReply::Handled();
		}
		if (K == EKeys::Tab)
		{
			if (!SuggestionsUp()) Complete(true);
			if (SuggestionsUp()) Accept(SuggestionIndex);
			return FReply::Handled();
		}
		if (bCtrl && K == EKeys::SpaceBar) { Complete(true); return FReply::Handled(); }
		if (bCtrl && K == EKeys::R) { HistoryChoices(); return FReply::Handled(); }
		if (K == EKeys::Up || K == EKeys::Down)
		{
			if (SuggestionsUp())
			{
				const int32 Count = int32(Candidates.size());
				SuggestionIndex = (SuggestionIndex + (K == EKeys::Up ? Count - 1 : 1)) % Count;
				RenderCandidates();
				const std::string& Help = Candidates[size_t(SuggestionIndex)].help;
				if (!Help.empty()) Hint->SetText(FText::FromString(ConsoleWide(Help)));
				return FReply::Handled();
			}
			const int32 Count = Owner->History.Num();
			if (HistoryIndex >= Count) Draft = Input->GetText().ToString();
			HistoryIndex = FMath::Clamp(HistoryIndex + (K == EKeys::Up ? -1 : 1), 0, Count);
			SetInput(HistoryIndex < Count ? Owner->History[HistoryIndex] : Draft);
			return FReply::Handled();
		}
		if (K == EKeys::PageUp || K == EKeys::PageDown)
		{
			Scroll->SetScrollOffset(Scroll->GetScrollOffset() + (K == EKeys::PageUp ? -1.0f : 1.0f) * Scroll->GetCachedGeometry().GetLocalSize().Y);
			return FReply::Handled();
		}
		if (bCtrl && K == EKeys::F) { ToggleFind(); return FReply::Handled(); }
		if (bCtrl && K == EKeys::L) { Owner->Run(TEXT("clear")); return FReply::Handled(); }
		if (bCtrl && E.IsShiftDown() && K == EKeys::C) { Owner->Run(TEXT("copy")); return FReply::Handled(); }
		return FReply::Unhandled();
	}

	// The output (game_console.gd _render_output). New output (bAppend) adds rows for its own lines and drops those
	// that left the line limit; a filter, font, clear or capture builds them all again. A view at the end follows the
	// new output; one scrolled up stays on the lines it shows (the original keeps it anchored; AUD-3ba6726).
	void Render(bool bAppend = false)
	{
		const float At = Scroll->GetScrollOffset();
		const bool bFollowing = Scroll->GetScrollOffsetOfEnd() - At <= 2.0f;
		const FString Needle = Find.IsValid() ? Find->GetText().ToString() : FString();
		const int64 Base = Owner->LinesBase, End = Base + Owner->Lines.Num();
		float Dropped = 0.0f;
		if (!bAppend || Needle != RenderedNeedle || Owner->LinesGeneration != RenderedGeneration || End < RenderedEnd)
		{
			OutputLines->ClearChildren();
			Rows.Reset();
			RenderedEnd = Base;
		}
		else
		{
			int32 Drop = 0;
			for (; Drop < Rows.Num() && Rows[Drop].Key < Base; ++Drop)
			{
				Dropped += Rows[Drop].Value->GetDesiredSize().Y;
				OutputLines->RemoveSlot(Rows[Drop].Value);
			}
			Rows.RemoveAt(0, Drop);
		}
		for (int64 I = FMath::Max(RenderedEnd, Base); I < End; ++I)
		{
			const FString& L = Owner->Lines[int32(I - Base)];
			if (!Needle.IsEmpty() && !L.Contains(Needle)) continue;
			TSharedRef<SWidget> Row = SNew(STextBlock).Text(FText::FromString(L)).Font(Font()).AutoWrapText(true).ColorAndOpacity(FLinearColor(FColor(0xd5, 0xde, 0xed)));
			OutputLines->AddSlot().AutoHeight()[Row];
			Rows.Emplace(I, Row);
			++Owner->OutputRowsBuilt;
		}
		RenderedEnd = End;
		RenderedNeedle = Needle;
		RenderedGeneration = Owner->LinesGeneration;
		if (bFollowing) Scroll->ScrollToEnd();
		else Scroll->SetScrollOffset(FMath::Max(0.0f, At - Dropped));
	}

	void Refresh()
	{
		if (!Owner) return;
		Title->SetText(FText::FromString(ConsoleT("Developer console")));
		Unlock->SetVisibility(Owner->bUnlocked ? EVisibility::Collapsed : EVisibility::Visible);
		if (Hint.IsValid()) RefreshHint(Input->GetText().ToString());
		if (Slot)
		{
			// _layout: top, bottom, centre, left, right or the whole window (anchors).
			const FString& P = Owner->Placement;
			const FAnchors A = P == TEXT("b") ? FAnchors(0.0f, 0.4f, 1.0f, 1.0f) : P == TEXT("c") ? FAnchors(0.0f, 0.2f, 1.0f, 0.8f)
				: P == TEXT("l") ? FAnchors(0.0f, 0.0f, 0.5f, 1.0f) : P == TEXT("r") ? FAnchors(0.5f, 0.0f, 1.0f, 1.0f) : P == TEXT("f") ? FAnchors(0.0f, 0.0f, 1.0f, 1.0f) : FAnchors(0.0f, 0.0f, 1.0f, 0.6f);
			Slot->SetAnchors(A);
			Slot->SetOffset(FMargin(0.0f));
		}
		Render();
	}
};

// What the input held right after -EIConsoleScript's opening press (CL-224).
static FString GConsoleOpenedLine;

// The ` key before everything else, on every screen.
class FEIConsoleKeys : public IInputProcessor
{
public:
	TWeakObjectPtr<UEIConsoleSubsystem> Owner;
	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& E) override
	{
		if (E.GetKey() == EKeys::Tilde && !E.IsRepeat())
		{
			if (UEIConsoleSubsystem* C = Owner.Get()) C->Toggle();
			return true;
		}
		return false;
	}
	virtual const TCHAR* GetDebugName() const override { return TEXT("EIConsoleKeys"); }
};

UEIConsoleSubsystem* UEIConsoleSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UEIConsoleSubsystem>() : nullptr;
}

void UEIConsoleSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Prefs(false);
	if (FSlateApplication::IsInitialized() && FApp::CanEverRender())
	{
		Keys = MakeShared<FEIConsoleKeys>();
		Keys->Owner = this;
		FSlateApplication::Get().RegisterInputPreProcessor(Keys);
	}
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEIConsoleSubsystem::Tick));
}

void UEIConsoleSubsystem::Deinitialize()
{
	FinishTextureReload(TextureReloadSlot);
	FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	if (Keys.IsValid() && FSlateApplication::IsInitialized()) FSlateApplication::Get().UnregisterInputPreProcessor(Keys);
	Keys.Reset();
	View.Reset();
	Super::Deinitialize();
}

void UEIConsoleSubsystem::FinishTextureReload(const FString& Slot)
{
	if (TextureReloadSlot.IsEmpty() || Slot != TextureReloadSlot) return;
	EISaves::DeleteSavedFiles(TextureReloadFile);
	IFileManager::Get().DeleteDirectory(*FPaths::GetPath(TextureReloadFile), false, false);
	TextureReloadFile.Reset();
	TextureReloadSlot.Reset();
}

FString UEIConsoleSubsystem::Directory() const
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("console"));
}

void UEIConsoleSubsystem::Prefs(bool bSave)
{
	const FString File = FPaths::Combine(Directory(), TEXT("console.cfg"));
	if (bSave)
	{
		FFileHelper::SaveStringToFile(FString::Printf(TEXT("font_size=%d\nplacement=%s\nline_limit=%d\n"), FontSize, *Placement, LineLimit), *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		FFileHelper::SaveStringToFile(FString::Join(History, TEXT("\n")), *FPaths::Combine(Directory(), TEXT("history.txt")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		return;
	}
	TArray<FString> Rows;
	if (FFileHelper::LoadFileToStringArray(Rows, *File))
	{
		for (const FString& Row : Rows)
		{
			FString K, V;
			if (!Row.Split(TEXT("="), &K, &V)) continue;
			if (K == TEXT("font_size")) FontSize = FMath::Clamp(FCString::Atoi(*V), 12, 32);
			if (K == TEXT("line_limit")) LineLimit = FMath::Clamp(FCString::Atoi(*V), 20, 5000);
			if (K == TEXT("placement") && V.Len() == 1) Placement = V;
		}
	}
	FFileHelper::LoadFileToStringArray(History, *FPaths::Combine(Directory(), TEXT("history.txt")));
}

bool UEIConsoleSubsystem::IsOpen() const
{
	return View.IsValid() && View->GetVisibility() == EVisibility::Visible;
}

#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> UEIConsoleSubsystem::TestOpenView()
{
	if (!View.IsValid())
	{
		View = SNew(SEIConsole);
		View->Owner = this;
	}
	View->SetVisibility(EVisibility::Visible);
	View->Refresh();
	return View.ToSharedRef();
}
float UEIConsoleSubsystem::TestOutputOffset() const { return View.IsValid() ? View->Scroll->GetScrollOffset() : 0.0f; }
float UEIConsoleSubsystem::TestOutputEnd() const { return View.IsValid() ? View->Scroll->GetScrollOffsetOfEnd() : 0.0f; }
void UEIConsoleSubsystem::TestScrollOutput(float Offset) { if (View.IsValid()) View->Scroll->SetScrollOffset(Offset); }
#endif

void UEIConsoleSubsystem::Toggle()
{
	UGameInstance* Instance = GetGameInstance();
	UGameViewportClient* Viewport = Instance ? Instance->GetGameViewportClient() : nullptr;
	if (!Viewport)
	{
		return;
	}
	if (IsOpen())
	{
		View->SetVisibility(EVisibility::Collapsed);
		Viewport->RemoveViewportWidgetContent(View.ToSharedRef());
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
		return;
	}
	if (!View.IsValid())
	{
		View = SNew(SEIConsole);
		View->Owner = this;
	}
	// A level change takes every viewport widget away: it is added on each opening.
	Viewport->AddViewportWidgetContent(View.ToSharedRef(), 2000);
	View->SetVisibility(EVisibility::Visible);
	View->HistoryIndex = History.Num();
	View->Refresh();
	View->FocusInput();
	View->ExpectOpeningChar();
	++Opens;
}

void UEIConsoleSubsystem::Append(const FString& Text)
{
	TArray<FString> Rows;
	Text.ParseIntoArray(Rows, TEXT("\n"), false);
	for (const FString& Row : Rows) Lines.Add(Row);
	if (Lines.Num() > LineLimit)
	{
		LinesBase += Lines.Num() - LineLimit;
		Lines.RemoveAt(0, Lines.Num() - LineLimit);
	}
	if (View.IsValid() && IsOpen()) View->Render(true);
}

TArray<FString> UEIConsoleSubsystem::Capture(TFunctionRef<void()> Run)
{
	TArray<FString> Kept = MoveTemp(Lines);
	const int32 KeptLimit = LineLimit;
	const int64 KeptBase = LinesBase;
	Lines.Reset();
	LineLimit = MAX_int32;
	++LinesGeneration;
	Run();
	TArray<FString> Printed = MoveTemp(Lines);
	Lines = MoveTemp(Kept);
	LineLimit = KeptLimit;
	LinesBase = KeptBase;
	++LinesGeneration;
	if (View.IsValid() && IsOpen()) View->Render();
	return Printed;
}

void UEIConsoleSubsystem::Submit(const FString& LineIn)
{
	const FString Line = LineIn.TrimStartAndEnd();
	if (Line.IsEmpty()) return;
	if (History.IsEmpty() || History.Last() != Line) History.Add(Line);
	if (History.Num() > 200) History.RemoveAt(0, History.Num() - 200);
	Append(TEXT("> ") + Line);
	Prefs(true);
	Run(Line);
}

void UEIConsoleSubsystem::WriteFile(const FString& Name, const FString& Text)
{
	if (!ei::console::validFileName(ConsoleUtf(Name)))
	{
		Append(EIText::T(TEXT("Could not read or write the console file.")));
		return;
	}
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(Directory(), Name));
	if (FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) Append(ConsoleF(TEXT("Saved to %s."), Path));
	else Append(EIText::T(TEXT("Could not read or write the console file.")));
}

bool UEIConsoleSubsystem::GamePlayable(AEIPlayGameMode*& OutMode) const
{
	UGameInstance* Instance = GetGameInstance();
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	OutMode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return OutMode != nullptr;
}

void UEIConsoleSubsystem::Run(const FString& Line)
{
	++Commands;
	TArray<FString> W;
	for (const std::string& S : ei::console::words(ConsoleUtf(Line))) W.Add(ConsoleWide(S));
	if (W.IsEmpty())
	{
		if (!Line.TrimStartAndEnd().IsEmpty()) Append(EIText::T(TEXT("Invalid console command or arguments.")));
		return;
	}
	const FString Cmd = W[0].ToLower();
	if (Cmd == TEXT("thingamabob") && W.Num() == 1)
	{
		bUnlocked = true;
		if (View.IsValid()) View->Refresh();
		Append(EIText::T(TEXT("Activated!")));
		return;
	}
	if (Cmd == TEXT("help"))
	{
		W.RemoveAt(0);
		const auto Found = ei::console::helpRows(ConsoleUtf(FString::Join(W, TEXT(" "))), ConsoleTranslate, ConsoleLower);
		for (const ei::console::HelpRow& R : Found)
		{
			Append(ConsoleWide(R.syntax) + TEXT(" — ") + ConsoleWide(R.description));
			if (!W.IsEmpty()) Append(ConsoleF(TEXT("Example: %s"), ConsoleWide(R.example)));
		}
		if (Found.empty()) Append(EIText::T(TEXT("No matches.")));
		Append(ConsoleF(TEXT("Console files are stored in %s."), FPaths::ConvertRelativePathToFull(Directory())));
		return;
	}
	if (Cmd == TEXT("console"))
	{
		if (W.Num() != 2 || !FString(TEXT("tbclrf")).Contains(W[1]) || W[1].Len() != 1)
		{
			Append(ConsoleF(TEXT("Usage: %s"), TEXT("console t|b|c|l|r|f")));
			return;
		}
		Placement = W[1];
		Prefs(true);
		if (View.IsValid()) View->Refresh();
		return;
	}
	if (Cmd == TEXT("history"))
	{
		if (W.Num() != 2 || !W[1].IsNumeric())
		{
			Append(ConsoleF(TEXT("Usage: %s"), TEXT("history 20..5000")));
			return;
		}
		LineLimit = FMath::Clamp(FCString::Atoi(*W[1]), 20, 5000);
		Prefs(true);
		Append(EIText::T(TEXT("Done.")));
		return;
	}
	if (Cmd == TEXT("clear"))
	{
		Lines.Reset();
		LinesBase = 0;
		++LinesGeneration;
		if (View.IsValid()) View->Render();
		return;
	}
	if (Cmd == TEXT("copy"))
	{
		FPlatformApplicationMisc::ClipboardCopy(*FString::Join(Lines, TEXT("\n")));
		Append(EIText::T(TEXT("Console output copied.")));
		return;
	}
	if (Cmd == TEXT("log") || Cmd == TEXT("report"))
	{
		if (W.Num() > 2)
		{
			Append(ConsoleF(TEXT("Usage: %s"), Cmd + TEXT(" [file]")));
			return;
		}
		const FString Name = W.Num() == 2 ? W[1] : Cmd + TEXT(".txt");
		FString Text = FString::Join(Lines, TEXT("\n")) + TEXT("\n");
		if (Cmd == TEXT("report"))
		{
			FString Rhi = GDynamicRHI ? GDynamicRHI->GetName() : TEXT("none");
			FString Header = FString::Printf(TEXT("Version: %s | Platform: %s\nRenderer: %s | Adapter: %s | FPS: %.0f\n\n"), *EIFooter::Version(), ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName()), *Rhi, *GRHIAdapterName, 1.0 / FMath::Max(double(UEIGameEngine::ShownFrameSeconds()), 0.0001));
			Text = Header + Text;
			AEIPlayGameMode* Mode = nullptr;
			if (GamePlayable(Mode) && Mode)
			{
				// Before: status ran into the capped output, so a full console evicted its oldest lines and the
				// report took none of the status (AUD-facb16d).
				for (const FString& Row : Capture([this] { RunGame(TEXT("status"), {TEXT("status")}); })) Text += Row + TEXT("\n");
			}
		}
		WriteFile(Name, Text);
		return;
	}
	if (Cmd == TEXT("lastfps"))
	{
		Append(FString::Printf(TEXT("%.0f"), 1.0 / FMath::Max(double(UEIGameEngine::ShownFrameSeconds()), 0.0001)));
		return;
	}
	if (Cmd == TEXT("cursor"))
	{
		if (W.Num() == 1) { LogCursor(); return; }
		if (W[1].ToLower() == TEXT("off") && W.Num() == 2) { CursorInterval = 0.0; Append(EIText::T(TEXT("Done."))); return; }
		float Interval = 0.1f;
		if (W[1].ToLower() != TEXT("on") || W.Num() > 3 || (W.Num() == 3 && (!ConsoleFloat(W[2], Interval) || Interval < 0.05f || Interval > 10.0f)))
		{
			Append(ConsoleF(TEXT("Usage: %s"), TEXT("cursor [on [0.05..10]|off]")));
			return;
		}
		CursorInterval = Interval;
		CursorNext = 0.0;
		return;
	}
	if (!bUnlocked)
	{
		Append(EIText::T(TEXT("Type thingamabob to unlock console commands.")));
		return;
	}
	if (Cmd == TEXT("quit") || Cmd == TEXT("exit"))
	{
		FPlatformMisc::RequestExit(false);
		return;
	}
	if (Cmd == TEXT("exec"))
	{
		if (W.Num() != 2 || !ei::console::validFileName(ConsoleUtf(W[1])) || ExecDepth >= 4)
		{
			Append(EIText::T(TEXT("Invalid console command or arguments.")));
			return;
		}
		FString Contents;
		const FString ExecPath = FPaths::Combine(Directory(), W[1]);
		const int64 ExecSize = IFileManager::Get().FileSize(*ExecPath);  // bytes, before reading (AUD-206684b)
		if (ExecSize < 0 || ExecSize > 65536 || !FFileHelper::LoadFileToString(Contents, *ExecPath))
		{
			Append(EIText::T(TEXT("Could not read or write the console file.")));
			return;
		}
		if (ExecDepth == 0) ExecRemaining = 256;
		++ExecDepth;
		TArray<FString> Rows;
		Contents.ParseIntoArrayLines(Rows);
		for (const FString& Row : Rows)
		{
			if (Row.TrimStartAndEnd().IsEmpty()) continue;
			if (ExecRemaining <= 0)
			{
				Append(EIText::T(TEXT("Command file limit reached (256 commands).")));
				break;
			}
			--ExecRemaining;
			Run(Row.TrimStartAndEnd());
		}
		--ExecDepth;
		return;
	}
	RunGame(Line, W);
}

void UEIConsoleSubsystem::RunGame(const FString& Line, const TArray<FString>& W)
{
	AEIPlayGameMode* Mode = nullptr;
	if (!GamePlayable(Mode) || !Mode)
	{
		Append(EIText::T(TEXT("Start or load a campaign first.")));
		return;
	}
	if (const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(Mode); (Movie && Movie->IsPlaying()) || !Mode->EndingStage.IsEmpty())
	{
		Append(EIText::T(TEXT("Console gameplay commands are unavailable during loading or cinematics.")));
		return;
	}
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Mode);
	AEIPlayGameState* State = Mode->GetWorld()->GetGameState<AEIPlayGameState>();
	const FString Cmd = W[0].ToLower();
	const FString Done = EIText::T(TEXT("Done."));
	const FString Invalid = EIText::T(TEXT("Invalid console command or arguments."));
	if (Cmd == TEXT("reload_textures"))
	{
		// session.gd reload_textures (CL-204): single-player only; save, empty the texture caches, load it back.
		if (W.Num() != 1)
		{
			Append(Invalid);
			return;
		}
		if (Mode->GetWorld()->GetNetMode() != NM_Standalone || EILmp::Active(Mode) || EICoopSessionIdentity::MenuSession()
			|| Mode->PresentationHoldsWorld() || !TextureReloadSlot.IsEmpty())
		{
			Append(EIText::T(TEXT("Texture reload needs a single-player game outside loading and cinematics.")));
			return;
		}
		Append(EIText::T(TEXT("Reloading textures...")));
		// A private directory also isolates orphaned sidecars from manually imported slots.
		const FString Folder = TEXT("texture-reload-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString DirectoryPath = FPaths::Combine(EISaves::Directory(), Folder);
		IFileManager& Files = IFileManager::Get();
		if (Files.DirectoryExists(*DirectoryPath) || !Files.MakeDirectory(*DirectoryPath, true))
		{
			Append(EIText::T(TEXT("Could not reload the textures.")));
			return;
		}
		const FString Slot = FPaths::Combine(Folder, TEXT("state"));
		TextureReloadSlot = Slot;
		TextureReloadFile = EISaves::SlotPath(Slot);
		if (!Mode->SaveToSlot(*Slot))
		{
			FinishTextureReload(Slot);
			Append(EIText::T(TEXT("Could not reload the textures.")));
			return;
		}
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Mode)) Data->ClearTextureCaches();
		EIMapClearKeptMaps();
		if (!Mode->LoadSlot(Slot))
		{
			FinishTextureReload(Slot);
			Append(EIText::T(TEXT("Could not reload the textures.")));
			return;
		}
		++TextureReloads;
		Append(EIText::T(TEXT("Textures reloaded.")));
		return;
	}
	const auto Targets = [&](const FString& Name)
	{
		TArray<AEIUnit*> Out;
		const FString N = Name.ToLower();
		if (N == TEXT("party")) { for (AEIUnit* U : Mode->Party) if (U) Out.Add(U); }
		else if (N == TEXT("hero")) { if (!Mode->Party.IsEmpty() && Mode->Party[0]) Out.Add(Mode->Party[0]); }
		else if (N == TEXT("selected"))
		{
			if (const AEIPlayerController* PC = Cast<AEIPlayerController>(Mode->GetWorld()->GetFirstPlayerController()))
			{
				for (const TWeakObjectPtr<AEIUnit>& U : PC->Selection()) if (U.IsValid()) Out.Add(U.Get());
			}
		}
		else
		{
			const bool bId = Name.IsNumeric();
			const int32 Id = FCString::Atoi(*Name);
			for (AEIUnit* U : Mode->Units)
			{
				if (U && ((bId && U->ScriptId == Id) || (!bId && (U->DisplayName.Equals(Name, ESearchCase::IgnoreCase))))) Out.Add(U);
			}
			for (AEIUnit* U : Mode->Party)
			{
				if (U && !Out.Contains(U) && ((bId && U->ScriptId == Id) || (!bId && (U->DisplayName.Equals(Name, ESearchCase::IgnoreCase))))) Out.Add(U);
			}
		}
		return Out;
	};
	if (Cmd == TEXT("status"))
	{
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Mode);
		Append(FString::Printf(TEXT("%s %s | %s %s | %s %s"), *EIText::T(TEXT("Version")), *EIFooter::Version(), *EIText::T(TEXT("Campaign")), Data ? *Data->CampaignId() : TEXT("?"), *EIText::T(TEXT("Zone")), *Mode->CurrentZone));
		Append(FString::Printf(TEXT("%s %.2f h | %s %d | %s %d"), *EIText::T(TEXT("Scene time")), Script ? Script->WorldHour : 0.0f, *EIText::T(TEXT("Units")), Mode->Units.Num(), *EIText::T(TEXT("Party")), Mode->Party.Num()));
		Append(ConsoleF(TEXT("God mode: %s"), EIText::T(AEIPlayGameMode::GodModeOn(Mode) ? TEXT("On") : TEXT("Off"))));
		return;
	}
	if (Cmd == TEXT("party"))
	{
		for (const AEIUnit* U : Mode->Party) if (U) Append(ConsoleDescribe(U));
		return;
	}
	if (Cmd == TEXT("inspect") || Cmd == TEXT("heal"))
	{
		if (W.Num() > 2)
		{
			Append(ConsoleF(TEXT("Usage: %s"), Cmd + TEXT(" [hero|selected|party|id|name]")));
			return;
		}
		const FString Name = W.Num() == 2 ? W[1] : (Cmd == TEXT("heal") ? FString(TEXT("party")) : FString(TEXT("selected")));
		const TArray<AEIUnit*> Found = Targets(Name);
		if (Found.IsEmpty())
		{
			Append(ConsoleF(TEXT("No matching unit: %s"), Name));
			return;
		}
		if (Cmd == TEXT("heal") && Found.ContainsByPredicate([](const AEIUnit* U) { return !U->IsAlive(); }))
		{
			Append(EIText::T(TEXT("Heal affects living units. Choose a living target.")));
			return;
		}
		for (AEIUnit* U : Found)
		{
			if (Cmd == TEXT("heal"))
			{
				U->Heal(U->Stats.MaxHP);
				U->Mana = U->Stats.MaxMana;
			}
			Append(ConsoleDescribe(U));
			if (Cmd == TEXT("inspect"))
			{
				Append(FString::Printf(TEXT("%s: %s | %s: %s"), *EIText::T(TEXT("Dead")), *EIText::T(U->IsAlive() ? TEXT("No") : TEXT("Yes")), *EIText::T(TEXT("Blocked")), *EIText::T(U->bScriptBlocked ? TEXT("Yes") : TEXT("No"))));
			}
		}
		return;
	}
	if (Cmd == TEXT("god"))
	{
		if (W.Num() > 2 || (W.Num() == 2 && W[1].ToLower() != TEXT("on") && W[1].ToLower() != TEXT("off")))
		{
			Append(ConsoleF(TEXT("Usage: %s"), TEXT("god [on|off]")));
			return;
		}
		// The script runs on its next pass: the answer is what was asked for.
		if (W.Num() == 2 && Script) Script->RunSnippet(FString::Printf(TEXT("GodMode(0,%d)"), W[1].ToLower() == TEXT("on") ? 1 : 0), nullptr, true);
		const bool bGod = W.Num() == 2 ? W[1].ToLower() == TEXT("on") : AEIPlayGameMode::GodModeOn(Mode);
		Append(ConsoleF(TEXT("God mode: %s"), EIText::T(bGod ? TEXT("On") : TEXT("Off"))));
		return;
	}
	if (Cmd == TEXT("teleport"))
	{
		float X = 0.0f, Y = 0.0f;
		if ((W.Num() != 3 && W.Num() != 4) || !ConsoleFloat(W[1], X) || !ConsoleFloat(W[2], Y))
		{
			Append(ConsoleF(TEXT("Usage: %s"), TEXT("teleport x y [hero|selected|id|name]")));
			return;
		}
		const FVector2D Size = Mode->Map ? Mode->Map->SizeEI() : FVector2D::ZeroVector;
		if (X < 0.0f || Y < 0.0f || X >= Size.X || Y >= Size.Y)
		{
			Append(EIText::T(TEXT("Coordinates are outside the current map.")));
			return;
		}
		const TArray<AEIUnit*> Found = Targets(W.Num() == 4 ? W[3] : FString(TEXT("hero")));
		if (Found.Num() != 1 || !Found[0]->IsAlive())
		{
			Append(EIText::T(TEXT("Choose exactly one living unit.")));
			return;
		}
		AEIUnit* U = Found[0];
		// console_tools.gd teleport (AUD-1ad3b50): the nearest ground this unit can walk within 3 m, then the script
		// relocation (SetCPFast), which drops its order. Before, the actor was set on the raw height, also in a
		// blocked cell, and its old order went on from there.
		FVector Spot;
		UEIGridNav* Grid = UEIGridNav::Get(U);
		if (!Script || !Grid || !Grid->NearestWalkable(U, FVector(X * 100.0, -Y * 100.0, Mode->Map->HeightAtEI(X, Y) * 100.0), 3.0f, Spot))
		{
			Append(EIText::T(TEXT("No walkable position near those coordinates.")));
			return;
		}
		Script->RelocateUnit(U, float(Spot.X / 100.0), float(-Spot.Y / 100.0), 0.0f);
		Append(ConsoleDescribe(U));
		return;
	}
	if (Cmd == TEXT("zones"))
	{
		if (W.Num() > 2)
		{
			Append(ConsoleF(TEXT("Usage: %s"), TEXT("zones [\"filter\"]")));
			return;
		}
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Mode);
		int32 Shown = 0, Matches = 0;
		if (Data && Data->IsOpen())
		{
			for (const ei::daylight::Zone& Z : ei::daylight::parseCampaign(Data->Game().text("map.txt")).zones)
			{
				if (Z.mpr.empty()) continue;
				const FString Id = ConsoleWide(Z.id);
				const FString Title = EISideQuests::ZoneTitle(Mode, Id);
				if (W.Num() == 2 && !(Id + TEXT(" ") + Title).Contains(W[1])) continue;
				++Matches;
				if (Shown < 80)
				{
					Append(Title + TEXT(" [") + Id + TEXT("]"));
					++Shown;
				}
			}
		}
		if (Matches == 0) Append(EIText::T(TEXT("No matches.")));
		if (Matches > 80) Append(ConsoleF(TEXT("Showing the first %s matches. Add a filter to narrow the list."), TEXT("80")));
		return;
	}
	if (Cmd == TEXT("travel"))
	{
		if ((W.Num() != 2 && W.Num() != 3) || (W.Num() == 3 && (!W[2].IsNumeric() || FCString::Atoi(*W[2]) < 1 || FCString::Atoi(*W[2]) > 100)))
		{
			Append(ConsoleF(TEXT("Usage: %s"), TEXT("travel zone [entrance]")));
			return;
		}
		const FString Zone = W[1].ToLower();
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Mode);
		bool bKnown = false;
		if (Data && Data->IsOpen())
		{
			for (const ei::daylight::Zone& Z : ei::daylight::parseCampaign(Data->Game().text("map.txt")).zones)
			{
				bKnown = bKnown || (ConsoleWide(Z.id).Equals(Zone, ESearchCase::IgnoreCase) && !Z.mpr.empty());
			}
		}
		if (!bKnown)
		{
			Append(EIText::T(TEXT("Unknown zone ")) + Zone);
			return;
		}
		Mode->TravelTo(Zone, W.Num() == 3 ? FCString::Atoi(*W[2]) : 1);
		Append(ConsoleF(TEXT("Travel requested: %s. Quest requirements are not completed."), EISideQuests::ZoneTitle(Mode, Zone)));
		return;
	}
	if (Cmd == TEXT("time"))
	{
		if (W.Num() == 1)
		{
			Append(FString::Printf(TEXT("%s: %.2f h"), *EIText::T(TEXT("Scene time")), Script ? Script->WorldHour : 0.0f));
			return;
		}
		float Hour = 0.0f;
		if (W.Num() > 3 || !ConsoleFloat(W[1], Hour) || Hour < 0.0f || Hour >= 24.0f || (W.Num() == 3 && W[2].ToLower() != TEXT("run") && W[2].ToLower() != TEXT("freeze")))
		{
			Append(ConsoleF(TEXT("Usage: %s"), TEXT("time 0..23.99 [run|freeze]")));
			return;
		}
		if (Script) Script->RunSnippet(FString::Printf(TEXT("%s(%f)"), W.Num() == 3 && W[2].ToLower() == TEXT("freeze") ? TEXT("FixWorldTime") : TEXT("RunWorldTime"), Hour), nullptr, true);
		Append(FString::Printf(TEXT("%s: %.2f h"), *EIText::T(TEXT("Scene time")), Hour));
		return;
	}
	if (Cmd == TEXT("give"))
	{
		float Amount = 0.0f;
		if (W.Num() != 4 || W[1] != TEXT("0") || !ConsoleFloat(W[3], Amount) || (W[2].ToLower() != TEXT("money") && W[2].ToLower() != TEXT("exp")))
		{
			Append(ConsoleF(TEXT("Usage: %s"), TEXT("give 0 money|exp amount")));
			return;
		}
		if (Amount < 0.0f || Amount > 100000000.0f)
		{
			Append(Invalid);
			return;
		}
		if (W[2].ToLower() == TEXT("money") && State)
		{
			State->Money += int32(Amount);
		}
		else if (W[2].ToLower() == TEXT("exp"))
		{
			// Native give divides equally, then each member's intelligence applies.
			TArray<AEIUnit*> Living;
			for (AEIUnit* U : Mode->Party) if (U && U->IsAlive()) Living.Add(U);
			for (AEIUnit* U : Living) U->GainExperience(Amount / FMath::Max(1, Living.Num()));
		}
		Append(Done);
		return;
	}
	if (Cmd == TEXT("getvar") || Cmd == TEXT("setvar"))
	{
		float Value = 0.0f;
		if (W.Num() != (Cmd == TEXT("getvar") ? 3 : 4) || W[1] != TEXT("0") || !Script || (Cmd == TEXT("setvar") && !ConsoleFloat(W[3], Value)))
		{
			Append(Invalid);
			return;
		}
		if (Cmd == TEXT("setvar"))
		{
			Script->SetVar(ConsoleUtf(W[2]), Value);
			Append(Done);
			return;
		}
		// Vars() returns a copy: keep it alive while reading (a Find on the temporary read freed memory).
		const TMap<FString, float> Vars = Script->Vars();
		const float* Found = Vars.Find(W[2]);
		Append(FString::SanitizeFloat(Found ? *Found : 0.0f));
		return;
	}
	if (Cmd == TEXT("listvar"))
	{
		if ((W.Num() != 2 && W.Num() != 3) || W[1] != TEXT("0") || !Script)
		{
			Append(Invalid);
			return;
		}
		TArray<FString> Rows;
		for (const TPair<FString, float>& P : Script->Vars()) Rows.Add(FString::Printf(TEXT("\"%s\" %s"), *P.Key, *FString::SanitizeFloat(P.Value)));
		Rows.Sort();
		if (W.Num() == 3) WriteFile(W[2], FString::Join(Rows, TEXT("\n")) + TEXT("\n"));
		else for (const FString& R : Rows) Append(R);
		return;
	}
	if (Cmd == TEXT("loadvar"))
	{
		FString Contents;
		if (W.Num() != 3 || W[1] != TEXT("0") || !Script || !ei::console::validFileName(ConsoleUtf(W[2])) || IFileManager::Get().FileSize(*FPaths::Combine(Directory(), W[2])) < 0
			|| IFileManager::Get().FileSize(*FPaths::Combine(Directory(), W[2])) > 65536 || !FFileHelper::LoadFileToString(Contents, *FPaths::Combine(Directory(), W[2])))
		{
			Append(EIText::T(TEXT("Could not read or write the console file.")));
			return;
		}
		// The whole batch is checked before any variable changes.
		TArray<FString> Rows;
		Contents.ParseIntoArrayLines(Rows);
		TArray<TPair<FString, float>> Parsed;
		for (const FString& Row : Rows)
		{
			TArray<FString> Fields;
			for (const std::string& S : ei::console::words(ConsoleUtf(Row))) Fields.Add(ConsoleWide(S));
			if (Fields.IsEmpty()) continue;
			float V = 0.0f;
			if (Fields.Num() != 2 || !ConsoleFloat(Fields[1], V))
			{
				Append(Invalid);
				return;
			}
			Parsed.Add({Fields[0], V});
		}
		for (const TPair<FString, float>& P : Parsed) Script->SetVar(ConsoleUtf(P.Key), P.Value);
		Append(Done);
		return;
	}
	const TCHAR First = Line.IsEmpty() ? TEXT(' ') : Line[0];
	if (First != TEXT('@') && First != TEXT('#') && First != TEXT('$'))
	{
		Append(EIText::T(TEXT("Unknown command.")));
		return;
	}
	const FString Expression = Line.Mid(1).TrimStartAndEnd();
	if (!ei::console::validScript(ConsoleUtf(Expression), First == TEXT('@')) || !Script)
	{
		Append(Invalid);
		return;
	}
	// ConsoleCommands._eval: the types checked and a read answered at once; "#" a number, "$" a text.
	FString Answer;
	int32 Kind = 0;
	if (!Script->ConsoleEval(Expression, First != TEXT('@'), Answer, Kind))
	{
		Append(Invalid);
		return;
	}
	if (First == TEXT('@'))
	{
		// At once, as ConsoleCommands._eval: a later line (a command file's #GSGetVar, a setvar) follows it (AUD-e1b870e).
		Append(Script->RunSnippet(Expression, nullptr, true) ? Done : Invalid);
		return;
	}
	Append(Kind == (First == TEXT('#') ? 1 : 2) ? Answer : Invalid);
}

ei::console::LiveData UEIConsoleSubsystem::Live(const std::string& Typed) const
{
	ei::console::LiveData Out;
	UGameInstance* Instance = GetGameInstance();
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	if (Mode)
	{
		if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Mode))
		{
			for (const TPair<FString, float>& P : Script->Vars())
			{
				Out.variables.push_back({ConsoleUtf(P.Key), ConsoleUtf(FString::SanitizeFloat(P.Value))});
			}
		}
		const auto AddUnit = [&](const AEIUnit* U)
		{
			if (!U) return;
			Out.unitIds.push_back({std::to_string(U->ScriptId), ConsoleUtf(U->DisplayName)});
			if (!U->MobName.IsEmpty()) Out.unitNames.push_back({ConsoleUtf(U->MobName), ConsoleUtf(U->DisplayName)});
		};
		for (const AEIUnit* U : Mode->Party) AddUnit(U);
		for (const AEIUnit* U : Mode->Units) if (!Mode->Party.Contains(U)) AddUnit(U);
		// Reading the campaign's map only for the line that asks for a zone.
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Mode);
		if (ei::console::lower(Typed).rfind("travel", 0) == 0 && Data && Data->IsOpen())
		{
			for (const ei::daylight::Zone& Z : ei::daylight::parseCampaign(Data->Game().text("map.txt")).zones)
			{
				if (!Z.mpr.empty()) Out.zones.push_back({Z.id, ConsoleUtf(EISideQuests::ZoneTitle(Mode, ConsoleWide(Z.id)))});
			}
		}
	}
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory(), TEXT("*.txt")), true, false);
	for (const FString& F : Files) Out.files.push_back(ConsoleUtf(F));
	return Out;
}

FString UEIConsoleSubsystem::CursorText() const
{
	const double Seconds = FPlatformTime::Seconds() - GStartTime;
	UGameInstance* Instance = GetGameInstance();
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	float MX = 0.0f, MY = 0.0f;
	if (PC) PC->GetMousePosition(MX, MY);
	// AUD-637773f: the seat's own ground picker, the one its movement clicks use (the host's field picker, a guest's
	// HUD picker; game_console.gd projects through the field's terrain picker on every peer). It was a Visibility
	// trace in an authority game mode only, so a guest got pixels and a prop's top read as ground.
	AEICampaignViewController* Seat = const_cast<AEICampaignViewController*>(Cast<AEICampaignViewController>(PC));
	const AEIMapActor* Map = World ? AEIMapActor::Find(World) : nullptr;
	FVector Ground;
	double X = 0.0, Y = 0.0;
	if (Seat && Map && Seat->FieldPointerGround(Ground)
		&& ei::console::cursorMapPoint(Ground.X / 100.0, -Ground.Y / 100.0, Map->SizeEI().X, Map->SizeEI().Y, X, Y))
	{
		return FString::Printf(TEXT("%s %.3f s: map x=%.3f, y=%.3f | teleport %.3f %.3f"), *EIText::T(TEXT("Cursor at")), Seconds, X, Y, X, Y);
	}
	return FString::Printf(TEXT("%s %.3f s: x=%.1f, y=%.1f px | %s"), *EIText::T(TEXT("Cursor at")), Seconds, MX, MY, *EIText::T(TEXT("No map ground under cursor.")));
}

void UEIConsoleSubsystem::LogCursor()
{
	Append(CursorText());
}

bool UEIConsoleSubsystem::Tick(float)
{
	if (CursorInterval > 0.0)
	{
		const double Now = FPlatformTime::Seconds();
		if (Now >= CursorNext)
		{
			CursorNext = Now + CursorInterval;
			LogCursor();
		}
	}
	SmokeTick();
	return true;
}

void UEIConsoleSubsystem::SmokeTick()
{
	// -EIConsoleScript=<file>: real key presses through the window, then the lines of
	// the file typed one by one, as the keyboard would.
	static FString ScriptFile;
	static const bool bScript = FParse::Value(FCommandLine::Get(), TEXT("EIConsoleScript="), ScriptFile);
	static int32 Step = 0;
	static double At = 0.0;
	static TArray<FString> Script;
	if (!bScript || !FSlateApplication::IsInitialized()) return;
	UGameInstance* Instance = GetGameInstance();
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	if (!World || !World->GetAuthGameMode<AEIPlayGameMode>() || World->GetTimeSeconds() < 3.0) return;
	const double Now = FPlatformTime::Seconds();
	if (Now < At) return;
	At = Now + 0.15;
	if (Step == 0)
	{
		FFileHelper::LoadFileToStringArray(Script, *ScriptFile);
		FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Tilde, FModifierKeysState(), 0, false, 0, 0));
		FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(TEXT('`'), FModifierKeysState(), 0, false));
		FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Tilde, FModifierKeysState(), 0, false, 0, 0));
		GConsoleOpenedLine = View.IsValid() ? View->Input->GetText().ToString() : TEXT("<closed>");
		++Step;
		return;
	}
	if (Step - 1 == Script.Num())
	{
		// The console as the player sees it, with the interface.
		++Step;
		FString Shot;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIConsoleShot="), Shot)) FScreenshotRequest::RequestScreenshot(Shot, true, false);
		return;
	}
	if (Step - 1 < Script.Num())
	{
		const FString Line = Script[Step - 1];
		++Step;
		// "?" lines drive the editor without running anything: "?complete text|with caret" asks
		// for the suggestions there, "?tab", "?down", "?esc", "?ctrlr" press those keys.
		if (View.IsValid() && Line.StartsWith(TEXT("?")))
		{
			const auto Press = [](const FKey& K, bool bCtrl = false)
			{
				const FModifierKeysState Mods(false, false, bCtrl, false, false, false, false, false, false);
				FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(K, Mods, 0, false, 0, 0));
				FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(K, Mods, 0, false, 0, 0));
			};
			if (Line.StartsWith(TEXT("?complete ")))
			{
				FString Text = Line.Mid(10), Left, Right;
				const int32 Column = Text.Split(TEXT("|"), &Left, &Right) ? Left.Len() : Text.Len();
				if (Column < Text.Len() || Text.Contains(TEXT("|"))) Text = Left + Right;
				View->FocusInput();
				View->SetInput(Text, Column);
				View->Complete(true);
			}
			else if (Line == TEXT("?tab")) Press(EKeys::Tab);
			else if (Line == TEXT("?down")) Press(EKeys::Down);
			else if (Line == TEXT("?esc")) Press(EKeys::Escape);
			else if (Line == TEXT("?ctrlr")) Press(EKeys::R, true);
			FString Names;
			for (const ei::console::Candidate& C : View->Candidates) Names += ConsoleWide(C.text) + TEXT(",");
			SuggestionLog += Line + TEXT(" => [") + Names + TEXT("] up=") + (View->SuggestionsUp() ? TEXT("1") : TEXT("0")) + TEXT(" sel=") + FString::FromInt(View->SuggestionIndex)
				+ TEXT(" line=") + View->Input->GetText().ToString() + TEXT(" caret=") + FString::FromInt(View->Caret) + TEXT(" hint=") + View->Hint->GetText().ToString() + TEXT("\n");
			return;
		}
		if (View.IsValid())
		{
			View->SetInput(Line);
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0));
		}
	}
}

void UEIConsoleSubsystem::Fields(FJsonObject& J) const
{
	J.SetBoolField(TEXT("console_open"), IsOpen());
	J.SetBoolField(TEXT("console_unlocked"), bUnlocked);
	J.SetNumberField(TEXT("console_texture_reloads"), TextureReloads);
	J.SetNumberField(TEXT("console_opens"), Opens);
	J.SetStringField(TEXT("console_opened_line"), GConsoleOpenedLine);
	J.SetNumberField(TEXT("console_commands"), Commands);
	J.SetStringField(TEXT("console_output"), FString::Join(Lines, TEXT("\n")));
	J.SetStringField(TEXT("console_suggestions"), SuggestionLog);
}
