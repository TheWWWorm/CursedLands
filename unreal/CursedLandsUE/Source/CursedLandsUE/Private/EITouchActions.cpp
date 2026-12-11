#include "EITouchActions.h"

#include "EICamp.h"
#include "EIFormats_cursor.h"
#include "EIFormats_touch.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EICoopFrontend.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EINetworkPanel.h"
#include "EIMovieSubsystem.h"
#include "EIPlayerController.h"
#include "EIPlayGameMode.h"
#include "EISideQuests.h"
#include "EISideQuestsPanel.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SCanvas.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
// touch_actions.gd _button's styles (Godot colours are sRGB).
const FLinearColor TouchFaceColor = FLinearColor::FromSRGBColor(FColor(41, 33, 20, 230)), TouchLitColor = FLinearColor::FromSRGBColor(FColor(77, 61, 33, 255));
const FLinearColor TouchPopupColor = FLinearColor::FromSRGBColor(FColor(14, 11, 6, 240));
const TCHAR* const TouchParts[6] = {TEXT("Head"), TEXT("Body"), TEXT("L arm"), TEXT("R arm"), TEXT("L leg"), TEXT("R leg")};
constexpr double TouchFrameSeconds = 0.125;  // GameCursor.FRAME_SEC
}

bool SEITouchActions::Enabled()
{
	return PLATFORM_ANDROID || PLATFORM_IOS || FParse::Param(FCommandLine::Get(), TEXT("EITouch"));
}

void SEITouchActions::Construct(const FArguments& Args)
{
	GuestPC = Args._Guest;
	PC = Args._Controller;
	SetVisibility(EVisibility::SelfHitTestInvisible);
	auto Visible = [](TFunction<bool()> When) { return TAttribute<EVisibility>::CreateLambda([When] { return When() ? EVisibility::Visible : EVisibility::Collapsed; }); };
	ChildSlot
	[
		SNew(SCanvas)
		// An outside tap closes the popup and goes no further (touch_actions.gd _input).
		+ SCanvas::Slot().Position(FVector2D::ZeroVector).Size(TAttribute<FVector2D>::CreateLambda([this] { return Size; }))
		[
			SNew(SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).Visibility(Visible([this] { return bPopup; }))
			.OnPressed_Lambda([this] { bPopup = false; })
		]
		+ SCanvas::Slot().Position(TAttribute<FVector2D>::CreateLambda([this] { return MenuAt; })).Size(TAttribute<FVector2D>::CreateLambda([this] { return FVector2D(Cell, Cell); }))
		[
			SNew(SBox).Visibility(Visible([this] { return bMenuShown; }))
			[
				Face(FText::FromString(TEXT("≡")), nullptr, [this] { ToggleMenu(); return bPopup && !bAimOpen; })
			]
		]
		+ SCanvas::Slot().Position(TAttribute<FVector2D>::CreateLambda([this] { return AimAt; })).Size(TAttribute<FVector2D>::CreateLambda([this] { return FVector2D(Cell, Cell); }))
		[
			SNew(SBox).Visibility(Visible([this] { return bAimShown; }))
			.ToolTipText_Lambda([] { return FText::FromString(EIText::T(TEXT("Aim at a body part"))); })
			[
				Face(FText::GetEmpty(), nullptr, [this] { ToggleAim(); return false; })
			]
		]
		+ SCanvas::Slot().Position(TAttribute<FVector2D>::CreateLambda([this] { return PopupAt; })).Size(TAttribute<FVector2D>::CreateLambda([this] { return Grid.IsValid() ? Grid->GetDesiredSize() + FVector2D(6, 6) : FVector2D::ZeroVector; }))
		[
			SNew(SBorder).Visibility(Visible([this] { return bPopup; })).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(TouchPopupColor).Padding(3)
			[
				SAssignNew(Grid, SUniformGridPanel).SlotPadding(FMargin(1))
			]
		]
	];
}

TSharedRef<SWidget> SEITouchActions::Face(TAttribute<FText> Label, const FSlateBrush* Icon, TFunction<bool()> Pressed, int32 Part) const
{
	// An empty label with no icon is the Aim button: its picture is the armed part's strip.
	const bool bAimButton = Label.Get().IsEmpty() && !Icon;
	TSharedPtr<bool> Down = MakeShared<bool>(false);
	SEITouchActions* Self = const_cast<SEITouchActions*>(this);
	return SNew(SButton)
		.ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder"))
		.ContentPadding(0)
		.OnPressed_Lambda([Pressed, Down] { *Down = Pressed(); })
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			// PAR-f8c713d: an aim part is lit while it is armed, every frame (touch_actions.gd :116-117, :157-158); before,
			// only by its own press, so a reopened popup marked nothing.
			.BorderBackgroundColor_Lambda([Down, Self, Part] { return *Down || Self->PartLit(Part) ? TouchLitColor : TouchFaceColor; })
			.Padding(2)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SImage).Image_Lambda([Self, Icon, bAimButton]() -> const FSlateBrush*
					{
						if (Icon) return Icon;
						if (!bAimButton || (!Self->PC.IsValid() && !Self->GuestPC.IsValid())) return nullptr;
						const int32 Armed = Self->ArmedPart();
						return Self->StripBrush(Armed >= 0 ? Armed : 1, Armed >= 0);
					})
					.ColorAndOpacity_Lambda([Self, bAimButton]
					{
						// _aim.modulate: warmer while a part is armed.
						return bAimButton && Self->ArmedPart() >= 0 ? FLinearColor(1.3f, 1.15f, 0.7f) : FLinearColor::White;
					})
				]
				+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(FMargin(6.0f, 0.0f))
				[
					SNew(STextBlock).Text(Label).ColorAndOpacity(EIUIFont::TextColor)
					.Font_Lambda([Self, Label] { return EIUIFont::Sans(FMath::Max(12, int32(Self->Cell * (Label.Get().ToString() == TEXT("≡") ? 0.40f : 0.29f)))); })
				]
			]
		];
}

void SEITouchActions::LoadStrips()
{
	const UObject* Context = PC.IsValid() ? static_cast<const UObject*>(PC.Get()) : GuestPC.Get();
	if (bStripsTried || !Context)
	{
		return;
	}
	bStripsTried = true;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen())
	{
		bStripsTried = false;  // the game data comes later
		return;
	}
	using namespace ei::cursor;
	for (int32 I = 0; I < 6; ++I)
	{
		// The original cursor_attack_* strips (Game.AIM_CURSORS order), one 32 x 32 frame each.
		ei::Image Image = Data->Game().loadImage(name(Kind(int(Head) + I)));
		if (prepareStrip(Image))
		{
			Strips[I].Frames = Image.width / 32;
			Strips[I].Texture.Reset(EIUnreal::MakeTexture(Image, true, true));
			Strips[I].Brush.DrawAs = ESlateBrushDrawType::Image;
			Strips[I].Brush.SetResourceObject(Strips[I].Texture.Get());
			Strips[I].Brush.ImageSize = FVector2D(32, 32);
		}
	}
}

const FSlateBrush* SEITouchActions::StripBrush(int32 Part, bool bAnimate)
{
	FStrip& S = Strips[FMath::Clamp(Part, 0, 5)];
	if (!S.Texture.IsValid() || S.Frames <= 0)
	{
		return nullptr;
	}
	const int32 Frame = bAnimate ? int32(FPlatformTime::Seconds() / TouchFrameSeconds) % S.Frames : 0;
	S.Brush.SetUVRegion(FBox2f(FVector2f(float(Frame) / S.Frames, 0), FVector2f(float(Frame + 1) / S.Frames, 1)));
	return &S.Brush;
}

bool SEITouchActions::EntryLit(const FString& Name) const
{
	const int32 I = Names.IndexOfByKey(Name);
	return EntryParts.IsValidIndex(I) && PartLit(EntryParts[I]);
}

bool SEITouchActions::PartLit(int32 Part) const
{
	return Part >= 0 && ArmedPart() == Part;
}

int32 SEITouchActions::ArmedPart() const
{
	if (PC.IsValid()) return PC->WheelAim;
	return GuestPC.IsValid() ? GuestPC->WheelAim : -1;
}

void SEITouchActions::Entry(const FString& Name, TFunction<void()> Action, int32 Aim)
{
	const int32 Index = Names.Num();
	Names.Add(Name);
	Actions.Add(Action);
	EntryParts.Add(Aim);
	const int32 Columns = bAimOpen ? 3 : 2;
	const FSlateBrush* Icon = Aim >= 0 ? StripBrush(Aim, false) : nullptr;
	TSharedRef<SWidget> Button = Face(Aim >= 0 ? FText::GetEmpty() : FText::FromString(EIText::T(*Name)), Icon, [this, Index, Aim]
	{
		bPopup = false;
		if (Actions.IsValidIndex(Index)) Actions[Index]();
		return false;  // an aim part's light follows the armed part (Face's Part)
	}, Aim);
	TSharedRef<SBox> Box = SNew(SBox)
		// custom_minimum_size: a cell at least this wide, wider when its label needs it ("Выбрать всех").
		.MinDesiredWidth_Lambda([this] { return Cell * (bAimOpen ? 1.0f : 1.8f); })
		.HeightOverride_Lambda([this] { return Cell; })
		[Button];
	if (Aim >= 0)
	{
		Box->SetToolTipText(FText::FromString(EIText::T(TouchParts[Aim])));
	}
	Grid->AddSlot(Index % Columns, Index / Columns)[Box];
}

void SEITouchActions::Fill()
{
	Grid->ClearChildren();
	Names.Reset();
	Actions.Reset();
	EntryParts.Reset();
	// touch_actions.gd _show_menu / _show_aim: one entry table for the host and a guest; each entry calls the
	// seat's primitive (its camp, menu, camera and units), ONE-touch.
	AEICampaignViewController* Seat = PC.IsValid() ? static_cast<AEICampaignViewController*>(PC.Get()) : GuestPC.Get();
	if (!Seat) return;
	TWeakObjectPtr<AEICampaignViewController> W = Seat;
	if (bAimOpen)
	{
		for (int32 I = 0; I < 6; ++I)
		{
			Entry(TouchParts[I], [W, I]
			{
				if (AEICampaignViewController* P = W.Get())
				{
					// _show_aim's entry: the part for the next click (Game.touch_aim).
					P->CancelTouchTarget();
					P->WheelAim = I;
				}
			}, I);
		}
		return;
	}
	Entry(TEXT("Inventory"), [W] { if (W.IsValid()) W->SeatToggleCamp(); });
	Entry(TEXT("Journal"), [W] { if (AEIHUD* Hud = W.IsValid() ? Cast<AEIHUD>(W->GetHUD()) : nullptr) Hud->ToggleJournal(); });
	Entry(TEXT("Menu"), [W] { if (W.IsValid()) W->SeatPadMenu(); });
	Entry(TEXT("Select all"), [W] { if (W.IsValid()) W->SelectAllTouch(); });
	Entry(TEXT("Centre"), [W] { if (W.IsValid() && W->SeatSelectedCount() > 0) W->SeatCameraFollowSelected(); });  // camera_track
	Entry(TEXT("Cancel action"), [W] { if (W.IsValid()) W->CancelTouchTarget(); });
	Entry(TEXT("Force move"), [W] { if (W.IsValid()) { W->CancelTouchTarget(); W->TouchForce = 1; } });
	Entry(TEXT("Force attack"), [W] { if (W.IsValid()) { W->CancelTouchTarget(); W->TouchForce = 2; } });
	// Side quests where the offers are: Session.shop_available, one fact for every seat.
	if (Seat->SeatVillage())
	{
		Entry(TEXT("Side quests"), [W] { if (W.IsValid()) W->FieldToggleSideQuests(); });
	}
	// _show_menu: Chat in a network game.
	if (EICoopSessionIdentity::MenuSession())
	{
		Entry(TEXT("Chat"), [W] { if (const UEICoopFrontend* Coop = W.IsValid() ? UEICoopFrontend::Get(W.Get()) : nullptr) if (const auto Overlay = Coop->Overlay()) Overlay->OpenChat(); });
	}
}

FString SEITouchActions::MenuHit() const
{
	if (!FSlateApplication::IsInitialized() || !bMenuShown) return TEXT("hidden");
	FSlateApplication& App = FSlateApplication::Get();
	const FVector2D At = FVector2D(LastGeometry.LocalToAbsolute(FVector2f(MenuAt + FVector2D(Cell, Cell) * 0.5)));
	const FWidgetPath Path = App.LocateWindowUnderMouse(At, App.GetInteractiveTopLevelWindows(), true);
	if (!Path.IsValid()) return TEXT("none");
	for (int32 I = Path.Widgets.Num() - 1; I >= 0; --I)
	{
		if (&Path.Widgets[I].Widget.Get() == this) return I < Path.Widgets.Num() - 1 ? TEXT("button") : TEXT("bar");
	}
	return Path.Widgets.Last().Widget->GetTypeAsString();
}

void SEITouchActions::ToggleMenu()
{
	if (bPopup && !bAimOpen)
	{
		bPopup = false;
		return;
	}
	bAimOpen = false;
	Fill();
	bPopup = true;
}

void SEITouchActions::ToggleAim()
{
	if (bPopup && bAimOpen)
	{
		bPopup = false;
		if (PC.IsValid()) PC->CancelTouchTarget();
		else if (GuestPC.IsValid()) GuestPC->CancelTouchTarget();
		return;
	}
	bAimOpen = true;
	LoadStrips();
	Fill();
	bPopup = true;
}

bool SEITouchActions::Press(const FString& Name)
{
	const int32 I = Names.IndexOfByKey(Name);
	if (!bPopup || I == INDEX_NONE)
	{
		return false;
	}
	bPopup = false;
	Actions[I]();
	return true;
}

void SEITouchActions::Tick(const FGeometry& Geometry, const double CurrentTime, const float DeltaTime)
{
	SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
	Size = FVector2D(Geometry.GetLocalSize());
	AEIPlayerController* C = PC.Get();
	AEICoopSessionPlayerController* G = C ? nullptr : GuestPC.Get();
	LoadStrips();  // the Aim button's picture
	const UEIMovieSubsystem* Movie = C ? UEIMovieSubsystem::Get(C) : G ? UEIMovieSubsystem::Get(G) : nullptr;
	const bool bOn = (C || (G && G->HasGameplayBaseline())) && !(Movie && Movie->IsPlaying());
	// TouchInput.target_pixels in this widget's units.
	int32 Dpi = 160;
#if PLATFORM_ANDROID || PLATFORM_IOS
	if (FPlatformApplicationMisc::GetPhysicalScreenDensity(Dpi) == EScreenPhysicalAccuracy::Unknown) Dpi = 160;
#endif
	// Once, and again when the widget's placement in the window changes (a resize, a rotation).
	const FVector4 Placed(Geometry.GetAbsolutePosition().X, Geometry.GetAbsolutePosition().Y, Geometry.GetAbsoluteSize().X, Geometry.GetAbsoluteSize().Y);
	if (!bDpiLogged || Placed != LoggedPlacement)
	{
		bDpiLogged = true;
		LoggedPlacement = Placed;
		UE_LOG(LogTemp, Display, TEXT("EITouchActions: %d dpi, scale %.2f, %s, absolute %s"), Dpi, Geometry.Scale, *Size.ToString(), *Placed.ToString());
	}
	Cell = ei::touch::cellPixels(float(Dpi), float(Size.Y * Geometry.Scale)) / FMath::Max(0.25f, Geometry.Scale);
	const double W = Size.X, H = Size.Y;
	// Beside the original top-left unit panel; the aim button left of the party faces.
	MenuAt = FVector2D(FMath::Min(H * 195.0 / 600.0, W - Cell - 12.0), 6.0);
	const AEIHUD* FaceHud = C ? Cast<AEIHUD>(C->GetHUD()) : G ? Cast<AEIHUD>(G->GetHUD()) : nullptr;
	const int32 Faces = FMath::Max(C ? C->PartyUnits().Num() : 0, FaceHud ? FaceHud->FacesDrawn : 0);  // the other players' faces too
	const double PartyWidth = FMath::Max(56.0, Faces * 56.0) * H / 600.0;
	AimAt = FVector2D(W * 0.5 - PartyWidth * 0.5 - Cell - 8.0, H - Cell - 8.0);
	// GameHUD.blocks_camera: a screen over the field (the camp, the journal, the Esc menu, a talk, ...).
	const UEICampSubsystem* Camp = C ? UEICampSubsystem::Get(C) : G ? UEICampSubsystem::Get(G) : nullptr;
	const AEIHUD* Hud = FaceHud;
	// The seat's screens over the field, every seat's FieldInputBlocked (CL-329); a guest's field waits under the
	// host's map too (transport: the authority's map is open for the session).
	const AEICampaignViewController* Field = C ? static_cast<const AEICampaignViewController*>(C) : G;
	const bool bBlocked = !Field || Field->FieldInputBlocked() || (G && G->GuestRecord().bMapOpen) || (Camp && Camp->IsOpen()) || (Hud && Hud->IsJournalOpen());
	bMenuShown = bOn && !bBlocked;
	// Game.touch_aim on either seat; a village keeps the side-quest board instead (the same shop_available fact).
	const AEICampaignViewController* Seat = C ? static_cast<const AEICampaignViewController*>(C) : G;
	bAimShown = bOn && !bBlocked && Seat && !Seat->SeatVillage();
	if (!bMenuShown)
	{
		bPopup = false;
	}
	LastGeometry = Geometry;
	FString Open;
	if (!bSmokeOpened && bMenuShown && FParse::Value(FCommandLine::Get(), TEXT("EITouchOpen="), Open))
	{
		bSmokeOpened = true;
		if (Open == TEXT("aim")) ToggleAim(); else ToggleMenu();
	}
	if (bPopup && Grid.IsValid())
	{
		const FVector2D P = Grid->GetDesiredSize() + FVector2D(6, 6);
		// The aim popup ends at its button's right edge (Godot centres it there and covers the party faces).
		PopupAt = bAimOpen ? FVector2D(FMath::Clamp(AimAt.X + Cell - P.X, 0.0, FMath::Max(0.0, W - P.X)), AimAt.Y - P.Y - 6.0)
			: FVector2D(FMath::Clamp(MenuAt.X, 0.0, FMath::Max(0.0, W - P.X)), MenuAt.Y + Cell + 6.0);
	}
}
