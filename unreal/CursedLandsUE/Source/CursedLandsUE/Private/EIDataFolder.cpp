#include "EIDataFolder.h"
#include "EIDocumentPicker.h"

#include "EIMods.h"
#include "EIText.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

void SEIDataFolder::Construct(const FArguments& Args)
{
	OnUse = Args._OnUse;
	OnImported = Args._OnImported;
	Roots = Args._Roots;
	Selected = Args._Campaign;
	auto Label = [](const TCHAR* Key) { return FText::FromString(EIText::T(Key)); };
	const FSlateFontInfo Body = FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 15);
	const FSlateFontInfo Small = FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 13);
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	const EVisibility ImportShown = Args._Locked ? EVisibility::Collapsed : EVisibility::Visible;
	// Busy while importing and while the document chooser is out (AUD-05f104b; portable_setup.gd's busy screen).
	const auto Idle = [this] { return !Import.Busy() && !EIDocumentPicker::Pending(); };
	const auto TextButton = [&Body, &Label, &Idle](FName ButtonTag, const TCHAR* Key, FOnClicked Clicked)
	{
		return SNew(SButton).Tag(ButtonTag).ContentPadding(FMargin(12, 6)).IsEnabled_Lambda(Idle).OnClicked(Clicked)
			[SNew(STextBlock).Font(Body).Text(Label(Key))];
	};
	const auto Campaign = [this, &Body, &Label, &Idle, ImportShown](const TCHAR* Id, const TCHAR* Title)
	{
		const FString Name = Id;
		return SNew(SButton).Tag(FName(FString(TEXT("data.campaign.")) + Id)).ContentPadding(FMargin(10, 4)).IsEnabled_Lambda(Idle).Visibility(ImportShown)
			.ButtonColorAndOpacity_Lambda([this, Name] { return Selected == Name ? FLinearColor::White : FLinearColor(.45f, .45f, .45f); })
			.OnClicked_Lambda([this, Name] { Choose(Name); return FReply::Handled(); })
			[SNew(STextBlock).Font(Body).Text(Label(Title))];
	};
	ChildSlot
	[
		SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.016f, 0.019f, 0.022f))
		[
			SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
			[
				SNew(SBox).WidthOverride(800).HeightOverride(600).HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(700)
					[
						SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.055f, 0.062f, 0.07f)).Padding(20)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(STextBlock).Text(Label(TEXT("Locate the game files")))
								.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 23)).ColorAndOpacity(FLinearColor(1.0f, 0.79f, 0.45f))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
							[
								// PAR-92ffecb: the Russian titles are wider than the panel side by side, so the pair wraps.
								SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.0, 6.0))
								+ SWrapBox::Slot()[Campaign(TEXT("cursed_lands"), TEXT("Main game — Evil Islands"))]
								+ SWrapBox::Slot()[Campaign(TEXT("lost_in_astral"), TEXT("Expansion — Lost in Astral"))]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 6)
							[
								SNew(STextBlock).Text(Label(Args._Locked
									? TEXT("Check the folder supplied with -EIRoot and launch the game again.")
									: TEXT("Install either game or both. Choose a game above, then its installed folder, GOG installer or private .eipack. Each game keeps its own saves.")))
								.Font(Small).WrapTextAt(650)
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(STextBlock).Tag(TEXT("data.current")).Font(Small).WrapTextAt(650).ColorAndOpacity(FLinearColor(0.75f, 0.85f, 0.95f))
								.Visibility(Args._CurrentFiles.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
								.Text(FText::FromString(EIText::T(TEXT("Current game files: %s")).Replace(TEXT("%s"), *Args._CurrentFiles)))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot().FillWidth(1.0f)
								[
									SAssignNew(PathBox, SEditableTextBox).Tag(TEXT("data.path")).Text(FText::FromString(Args._InitialFolder)).Font(Body)
									.IsReadOnly(Args._Locked).SelectAllTextWhenFocused(true)
									.HintText(Label(TEXT("/path/to/Evil Islands")))
									.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type Why)
									{
										if (Why == ETextCommit::OnEnter) Submit();
									})
								]
								+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)
								[
									SNew(SBox).Visibility(ImportShown)
									[TextButton(TEXT("data.browse"), TEXT("Browse..."), FOnClicked::CreateLambda([this]
									{
										const FString Folder = EIMods::PickFolder();
										if (!Folder.IsEmpty()) SubmitPath(Folder);
										return FReply::Handled();
									}))]
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 4)
							[
								SAssignNew(ErrorLabel, STextBlock).Tag(TEXT("data.error")).Font(Small).ColorAndOpacity(FLinearColor(1.0f, 0.64f, 0.53f)).WrapTextAt(650)
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
								[
									SNew(SBox).Visibility(ImportShown)
									[TextButton(TEXT("data.use"), TEXT("Use this folder"), FOnClicked::CreateSP(this, &SEIDataFolder::Submit))]
								]
								+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
								[
									SNew(SBox).Visibility(Args._OnBack.IsBound() ? EVisibility::Visible : EVisibility::Collapsed)
									[TextButton(TEXT("data.back"), TEXT("Back"), FOnClicked::CreateLambda([Back = Args._OnBack] { Back.ExecuteIfBound(); return FReply::Handled(); }))]
								]
								+ SHorizontalBox::Slot().AutoWidth()
								[
									SNew(SButton).Tag(TEXT("data.quit")).ContentPadding(FMargin(12, 6))
									.OnClicked_Lambda([Quit = Args._OnQuit] { Quit.ExecuteIfBound(); return FReply::Handled(); })
									[ SNew(STextBlock).Font(Body).Text(Label(TEXT("Quit game"))) ]
								]
							]
							+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 8, 0, 4)
							[
								SNew(STextBlock).Font(Small).Visibility(ImportShown).Text(Label(TEXT("- or -")))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(SHorizontalBox).Visibility(ImportShown)
								+ SHorizontalBox::Slot().FillWidth(1.0f)
								[
									SAssignNew(InstallerBox, SEditableTextBox).Tag(TEXT("data.installer")).Font(Body)
									.HintText(Label(TEXT("/path/to/setup_evil_islands_2.0.0.5.exe or .eipack")))
								]
								+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)
								[
									TextButton(TEXT("data.installer.browse"), TEXT("Browse..."), FOnClicked::CreateLambda([this]
									{
										// Android: the system's document picker; the copy arrives in Tick.
										if (EIDocumentPicker::Available())
										{
											if (const int32 Request = EIDocumentPicker::Pick(TEXT("installer"), Chosen, {TEXT("application/octet-stream"), TEXT("application/x-msdownload"), TEXT("application/x-msdos-program"), TEXT("application/vnd.microsoft.portable-executable")}, false)) PickRequest = Request;
											return FReply::Handled();
										}
										const TArray<FString> Files = EIMods::PickFiles(EIText::T(TEXT("Evil Islands installer or data pack")), TEXT("*.exe;*.eipack"), false);
										if (!Files.IsEmpty())
										{
											InstallerBox->SetText(FText::FromString(Files[0]));
											StartInstaller(Files[0]);
										}
										return FReply::Handled();
									}))
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0).HAlign(HAlign_Left)
							[
								SNew(SBox).Visibility(ImportShown)
								[TextButton(TEXT("data.installer.import"), TEXT("Import from installer or data pack"), FOnClicked::CreateLambda([this]
								{
									StartInstaller(InstallerBox->GetText().ToString().TrimStartAndEnd().TrimQuotes());
									return FReply::Handled();
								}))]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
							[
								SNew(STextBlock).Font(Small).WrapTextAt(650).Text(Label(TEXT("For the expansion CDs, select both ISO images together. Disc order does not matter.")))
								.Visibility_Lambda([this, bLocked = Args._Locked] { return !bLocked && Selected == TEXT("lost_in_astral") ? EVisibility::Visible : EVisibility::Collapsed; })
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0).HAlign(HAlign_Left)
							[
								SNew(SBox).Visibility_Lambda([this, bLocked = Args._Locked] { return !bLocked && Selected == TEXT("lost_in_astral") ? EVisibility::Visible : EVisibility::Collapsed; })
								[TextButton(TEXT("data.discs"), TEXT("Import Lost in Astral ISO images…"), FOnClicked::CreateLambda([this]
								{
									if (EIDocumentPicker::Available())
									{
										if (const int32 Request = EIDocumentPicker::Pick(TEXT("discs"), Chosen, {TEXT("application/x-iso9660-image"), TEXT("application/octet-stream")}, true)) PickRequest = Request;
										return FReply::Handled();
									}
									const TArray<FString> Files = EIMods::PickFiles(EIText::T(TEXT("Lost in Astral disc images")), TEXT("*.iso"), true);
									if (!Files.IsEmpty()) StartDiscs(Files);
									return FReply::Handled();
								}))]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
							[
								SNew(SVerticalBox).Visibility_Lambda([this] { return Import.Busy() ? EVisibility::Visible : EVisibility::Collapsed; })
								+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Tag(TEXT("data.progress")).Font(Small).Text_Lambda([this] { return FText::FromString(Import.StatusText()); })]
								+ SVerticalBox::Slot().AutoHeight().Padding(0, 3)[SNew(SBox).HeightOverride(16)[SNew(SProgressBar).Percent_Lambda([this] { return TOptional<float>(Import.Fraction()); })]]
								+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
								[
									SNew(SButton).Tag(TEXT("data.cancel")).ContentPadding(FMargin(12, 4)).OnClicked_Lambda([this] { Import.Cancel(); return FReply::Handled(); })
									[SNew(STextBlock).Font(Body).Text(Label(TEXT("Cancel import")))]
								]
							]
						]
					]
				]
			]
		]
	];
}

void SEIDataFolder::Tick(const FGeometry& Geometry, const double Time, const float Delta)
{
	SCompoundWidget::Tick(Geometry, Time, Delta);
	// The document picker's answer to this screen's request: the copies go to the importer (installer, data pack or
	// discs) for the purpose and campaign it was asked with.
	EIDocumentPicker::FAnswer Answer;
	if (PickRequest && EIDocumentPicker::Take(PickRequest, Answer))
	{
		PickRequest = 0;
		const FString& Purpose = Answer.Purpose;
		const FString& PickError = Answer.Error;
		TArray<FString>& Picked = Answer.Paths;
		const int32 Asked = Picked.Num();
		Picked.RemoveAll([](const FString& File) { return !FPaths::FileExists(File); });
		if (Picked.IsEmpty())
		{
			// Cancelled: nothing. A document that could not be copied or read: Godot's message.
			if (!PickError.IsEmpty() || Asked > 0)
			{
				UE_LOG(LogTemp, Warning, TEXT("EIDocumentPicker: %s"), PickError.IsEmpty() ? TEXT("the document is not readable") : *PickError);
				SetError(EIText::T(TEXT("The selected document could not be opened.")));
			}
		}
		else if (!Import.Busy())
		{
			PickedCopies.Paths = Picked;
			if (Purpose == TEXT("discs"))
			{
				StartDiscs(Picked, Answer.Campaign);
			}
			else
			{
				InstallerBox->SetText(FText::FromString(FPaths::GetCleanFilename(Picked[0])));
				StartInstaller(Picked[0], Answer.Campaign);
			}
			++PickedImports;
		}
		else
		{
			EIDocumentPicker::Discard(Picked);
		}
	}
	Import.Tick();
	if (!Import.JustFinished()) return;
	// The picker's copies are not needed once the importer has unpacked them.
	EIDocumentPicker::Discard(PickedCopies.Paths);
	PickedCopies.Paths.Reset();
	if (!Import.Error.IsEmpty())
	{
		SetError(Import.Error);
		return;
	}
	SetError(FString());
	OnImported.ExecuteIfBound(Import.Folder, Import.Campaign);
}

void SEIDataFolder::FocusPath()
{
	FSlateApplication::Get().SetKeyboardFocus(PathBox, EFocusCause::SetDirectly);
}

void SEIDataFolder::SetError(const FString& Message)
{
	ErrorLabel->SetText(FText::FromString(Message));
}

FString SEIDataFolder::ErrorText() const
{
	return ErrorLabel->GetText().ToString();
}

FReply SEIDataFolder::Submit()
{
	OnUse.ExecuteIfBound(PathBox->GetText().ToString());
	return FReply::Handled();
}

void SEIDataFolder::SubmitPath(const FString& Path)
{
	PathBox->SetText(FText::FromString(Path));
	Submit();
}

void SEIDataFolder::Choose(const FString& Id)
{
	Selected = Chosen = Id;
	const FString* Root = Roots.Find(Id);
	PathBox->SetText(FText::FromString(Root ? *Root : FString()));
	SetError(EIText::T(Root ? TEXT("Installed") : TEXT("Not installed")));
}

void SEIDataFolder::StartInstaller(const FString& Path, const FString& Campaign)
{
	if (Path.IsEmpty() || Import.Busy()) return;
	SetError(FString());
	Import.Start({Path}, false, Campaign.IsEmpty() ? Chosen : Campaign);
}

void SEIDataFolder::StartDiscs(const TArray<FString>& Paths, const FString& Campaign)
{
	if (Import.Busy()) return;
	SetError(FString());
	Import.Start(Paths, true, Campaign.IsEmpty() ? Chosen : Campaign);
}

SEIDataFolder::FPickedCopies::~FPickedCopies()
{
	EIDocumentPicker::Discard(Paths);
}

SEIDataFolder::~SEIDataFolder()
{
	// A screen closed while the chooser is out: its answer goes nowhere (and its copies are removed).
	EIDocumentPicker::Abandon(PickRequest);
}
