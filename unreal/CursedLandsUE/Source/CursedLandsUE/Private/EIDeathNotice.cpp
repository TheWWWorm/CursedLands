// The remake's game-over notice at the main hero's death (option
// sp_death_notice; ui/game_over_notice.gd, GameHUD.show_death_notice,
// Session.hero_died) on AEIPlayGameMode and its Slate panel.
#include "EIDeathNotice.h"
#include "EICampaignViewController.h"
#include "EICoopFrontend.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionSubsystem.h"

#include "Dom/JsonObject.h"
#include "EIAudioSubsystem.h"
#include "EICameraPawn.h"
#include "EIHUD.h"
#include "EIMessageBox.h"
#include "EIFormats_camp.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EISaveGame.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Engine/DamageEvents.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Kismet/GameplayStatics.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"

namespace
{
const FLinearColor NoticePanel(0.0f, 0.0f, 0.0f, float(0xa0) / 255.0f);  // Interface800.PANEL
const FLinearColor NoticeTitle(FColor(0xff, 0xb3, 0x31));                 // COLORREF 0x31b3ff
const FLinearColor NoticeGrey(FColor(0xa0, 0xa0, 0xa0));                  // Interface800.GREY
const TCHAR* NoticeLabels[3] = {TEXT("Load"), TEXT("Main menu"), TEXT("Hide")};
const TCHAR* NoticeTips[3] = {TEXT("Load a saved game."), TEXT("End this game and go to the main menu."),
	TEXT("Hide this notice and keep watching. Leaving the area still ends the game.")};
constexpr float NoticeWrapW = 290.0f;  // W - 20

TSharedPtr<FSlateFontMeasure> NoticeMeasure()
{
	return FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
}

// Interface800.line_h(font) in points.
float NoticeLineH(int32 FontI, float K)
{
	const TSharedPtr<FSlateFontMeasure> Measure = NoticeMeasure();
	const int32 Px = ei::camp::fontPx(FontI, K);
	return (Measure.IsValid() ? float(Measure->GetMaxCharacterHeight(EIUIFont::Info(Px))) : float(Px) * 1.2f) / K;
}

// Interface800.wrap_text (DT_WORDBREAK): lines no wider than Width points.
TArray<FString> NoticeWrap(const FString& S, int32 FontI, float Width, float K)
{
	const TSharedPtr<FSlateFontMeasure> Measure = NoticeMeasure();
	const FSlateFontInfo Font = EIUIFont::Info(ei::camp::fontPx(FontI, K));
	TArray<FString> Out, Paras;
	if (S.IsEmpty())
	{
		return Out;
	}
	S.Replace(TEXT("\r"), TEXT("")).ParseIntoArray(Paras, TEXT("\n"), false);
	for (const FString& Para : Paras)
	{
		TArray<FString> Words;
		Para.ParseIntoArray(Words, TEXT(" "), true);
		FString Line;
		for (const FString& Word : Words)
		{
			const FString T = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
			if (Line.IsEmpty() || !Measure.IsValid() || float(Measure->Measure(T, Font).X) <= Width * K)
			{
				Line = T;
			}
			else
			{
				Out.Add(Line);
				Line = Word;
			}
		}
		Out.Add(Line);
	}
	return Out;
}
}  // namespace

void SEIDeathNotice::Construct(const FArguments&)
{
	Register();
	SetVisibility(EVisibility::Collapsed);
}

void SEIDeathNotice::SetTexture(UTexture2D* Saveload)
{
	bSaveload = Saveload != nullptr;
	SaveloadBrush.SetResourceObject(Saveload);
}

void SEIDeathNotice::Show(const FString& InTitle, const FString& InMessage, const FString& InHint, TFunction<void(int32)> InChosen)
{
	Register();  // shown last: on top for the pad
	Title = InTitle.TrimStartAndEnd();
	Message = InMessage.TrimStartAndEnd();
	Hint = InHint.TrimStartAndEnd();
	Chosen = MoveTemp(InChosen);
	FrameK = 0.0f;
	Hover = -1;
	bUp = true;
	// Not modal: the field keeps the keys; only the panel takes the mouse.
	SetVisibility(EVisibility::Visible);
}

void SEIDeathNotice::Close()
{
	bUp = false;
	Hover = -1;
	SetVisibility(EVisibility::Collapsed);
}

void SEIDeathNotice::Choose(int32 Choice)
{
	if (!bUp || (Choice == Load && !bAllowLoad))
	{
		return;
	}
	++Choices;
	Close();
	if (UWorld* World = GEngine ? GEngine->GetCurrentPlayWorld() : nullptr)
	{
		UEIAudioSubsystem::Ui(World, Choice == Hide ? TEXT("buttons\\messbox\\cancel.wav") : TEXT("buttons\\messbox\\ok.wav"));
	}
	if (Chosen)
	{
		Chosen(Choice);
	}
}

void SEIDeathNotice::Relayout(float K) const
{
	if (FrameK == K)
	{
		return;
	}
	FrameK = K;
	TitleLines = NoticeWrap(Title, 2, NoticeWrapW, K);
	MessageLines = NoticeWrap(Message, 1, NoticeWrapW, K);
	HintLines = NoticeWrap(Hint, 1, NoticeWrapW, K);
	const float H1 = NoticeLineH(1, K);
	const float HintH = HintLines.IsEmpty() ? 0.0f : H1 * float(HintLines.Num()) + 2.0f;
	Actions.Reset();
	for (int A : ei::hud::deathNoticeActions(bAllowLoad)) Actions.Add(A);
	Layout = ei::hud::deathNotice(NoticeLineH(2, K), H1 * float(MessageLines.Num()), HintH, Actions.Num());
}

FVector2f SEIDeathNotice::ToPoints(const FGeometry& G, const FVector2f& Local) const
{
	// UiScale.by_height, centred across, from the top.
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const float K = FMath::Max(Size.Y, 1.0f) / 600.0f;
	const FVector2f P = Local * G.Scale;
	return FVector2f((P.X - (Size.X - 800.0f * K) * 0.5f) / K, P.Y / K);
}

int32 SEIDeathNotice::OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle&, bool) const
{
	PaintGeometry = IEIPadPanel::DesktopGeometry(Args, G);
	if (!bUp)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FVector2f Size = G.GetLocalSize() * Scale;
	const float K = FMath::Max(Size.Y, 1.0f) / 600.0f, OX = (Size.X - 800.0f * K) * 0.5f;
	Relayout(K);
	const ei::hud::DeathNoticeLayout& L = Layout;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	auto At = [&](float X, float Y, float W, float H)
	{
		return G.ToPaintGeometry(FVector2f(W * K, H * K), FSlateLayoutTransform(1.0f / Scale, FVector2f((OX + X * K) / Scale, Y * K / Scale)));
	};
	auto Quad = [&](const float* X, const float* Y, const float* U, const float* V, int32 Lr, const FColor& Tint)
	{
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(SaveloadBrush);
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + OX + X[I] * K, Abs.Y + Y[I] * K),
				FVector2f(U[I], V[I]), Tint));
		}
		const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(Out, Lr, Handle, Verts, Indices, nullptr, 0, 0);
	};
	// Interface800.panel: the dark panel, the saveload frame 5 outside it.
	FSlateDrawElement::MakeBox(Out, Layer, At(L.panel.x, L.panel.y, L.panel.w, L.panel.h), White, ESlateDrawEffect::None, NoticePanel);
	if (bSaveload)
	{
		for (const ei::talk::Quad& Q : ei::talk::frameQuads({L.frame.x, L.frame.y, L.frame.w, L.frame.h}))
		{
			float U[4], V[4];
			for (int32 I = 0; I < 4; ++I)
			{
				U[I] = Q.u[I] / 256.0f;
				V[I] = 1.0f - Q.v[I] / 256.0f;
			}
			Quad(Q.x, Q.y, U, V, Layer + 1, FColor::White);
		}
	}
	const TSharedPtr<FSlateFontMeasure> Measure = NoticeMeasure();
	const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(K)) / K;
	// text_block, centred, with Interface800.text's 1 px shadow.
	auto Lines = [&](const TArray<FString>& Rows, int32 FontI, float X0, float Y0, float W0, const FLinearColor& Color)
	{
		const FSlateFontInfo Font = EIUIFont::Info(ei::camp::fontPx(FontI, K));
		const float LineH = NoticeLineH(FontI, K);
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			const float W = Measure.IsValid() ? float(Measure->Measure(Rows[I], Font).X) / K : 0.0f;
			const float X = X0 + (W0 - W) * 0.5f, Y = Y0 + LineH * float(I);
			FSlateDrawElement::MakeText(Out, Layer + 2, At(X + Shadow, Y + Shadow, W + 8.0f, LineH * 2.0f), Rows[I], Font, ESlateDrawEffect::None,
				EIUIFont::ShadowColor);
			FSlateDrawElement::MakeText(Out, Layer + 3, At(X, Y, W + 8.0f, LineH * 2.0f), Rows[I], Font, ESlateDrawEffect::None, Color);
		}
	};
	Lines(TitleLines, 2, L.title.x, L.title.y, L.title.w, NoticeTitle);
	Lines(MessageLines, 1, L.message.x, L.message.y, L.message.w, EIUIFont::TextColor);
	Lines(HintLines, 1, L.hint.x, L.hint.y, L.hint.w, NoticeTitle);
	// The Options screen's group buttons: the sprite at 0.6 (1.0 under the pointer), the label font 1.
	for (int32 B = 0; B < int32(L.buttons.size()); ++B)
	{
		const ei::hud::Rect& R = L.buttons[size_t(B)];
		const int32 Act = ActionAt(B);
		if (Act < 0) continue;
		const bool bOn = B == Hover;
		if (bSaveload)
		{
			const float* Uv = ei::hud::DeathNoticeButtonUv;
			const float X[4] = {R.x, R.x + R.w, R.x + R.w, R.x};
			const float Y[4] = {R.y, R.y, R.y + R.h, R.y + R.h};
			const float U[4] = {Uv[0] / 256.0f, Uv[2] / 256.0f, Uv[2] / 256.0f, Uv[0] / 256.0f};
			const float V[4] = {1.0f - Uv[1] / 256.0f, 1.0f - Uv[1] / 256.0f, 1.0f - Uv[3] / 256.0f, 1.0f - Uv[3] / 256.0f};
			Quad(X, Y, U, V, Layer + 2, FColor(255, 255, 255, bOn ? 255 : 153));
		}
		else
		{
			FSlateDrawElement::MakeBox(Out, Layer + 2, At(R.x, R.y, R.w, R.h), White, ESlateDrawEffect::None,
				bOn ? FLinearColor(FColor(0xa0, 0x68, 0x00, 0xc8)) : NoticePanel);
		}
		Lines({EIText::T(NoticeLabels[Act])}, 1, R.x, R.y + 2.0f, R.w, bOn ? EIUIFont::TextColor : NoticeGrey);
	}
	// The hovered button's tip under the pointer (Control tooltip).
	if (Hover >= 0 && ActionAt(Hover) >= 0)
	{
		const TArray<FString> Tip = NoticeWrap(EIText::T(NoticeTips[ActionAt(Hover)]), 1, 220.0f, K);
		const float LineH = NoticeLineH(1, K);
		const FVector2f P((Pointer.X * Scale - OX) / K + 12.0f, Pointer.Y * Scale / K + 20.0f);
		FSlateDrawElement::MakeBox(Out, Layer + 4, At(P.X - 4.0f, P.Y - 2.0f, 228.0f, LineH * float(Tip.Num()) + 4.0f), White, ESlateDrawEffect::None,
			FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
		const FSlateFontInfo Font = EIUIFont::Info(ei::camp::fontPx(1, K));
		for (int32 I = 0; I < Tip.Num(); ++I)
		{
			FSlateDrawElement::MakeText(Out, Layer + 5, At(P.X, P.Y + LineH * float(I), 240.0f, LineH * 2.0f), Tip[I], Font, ESlateDrawEffect::None,
				EIUIFont::TextColor);
		}
	}
	return Layer + 5;
}

FReply SEIDeathNotice::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	Pointer = G.AbsoluteToLocal(E.GetScreenSpacePosition());
	const FVector2f P = ToPoints(G, Pointer);
	Hover = bUp ? ei::hud::deathNoticeHit(Layout, P.X, P.Y) : -1;
	return FReply::Unhandled();  // the field still sees the pointer
}

FReply SEIDeathNotice::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	const FVector2f P = ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition()));
	if (!bUp || !ei::hud::deathNoticeTakes(Layout, P.X, P.Y))
	{
		return FReply::Unhandled();  // _has_point: the field around it plays on
	}
	if (E.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const int32 B = ei::hud::deathNoticeHit(Layout, P.X, P.Y);
		if (B >= 0 && ActionAt(B) >= 0)
		{
			Choose(ActionAt(B));
		}
	}
	return FReply::Handled();
}

// --- AEIPlayGameMode --------------------------------------------------------------

bool EIDeathNotices::ShowCoopGameOver(UObject& Seat, TSharedPtr<SEIDeathNotice>& Notice, TObjectPtr<UTexture2D>& Texture, const FString& TitleKey,
	const FString& TextKey, bool bAllowLoad, TFunction<void()> Load)
{
	UWorld* World = Seat.GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(&Seat);
	if (!Viewport || !FSlateApplication::IsInitialized())  // a shown notice takes the newer texts
	{
		return false;
	}
	UEIAudioSubsystem::Ui(&Seat, TEXT("buttons\\gameover.wav"));
	if (!Texture && Data && Data->IsOpen())
	{
		const ei::Image Frame = Data->Game().loadImage("saveload");
		Texture = Frame.valid() ? EIUnreal::MakeTexture(Frame, true, true) : nullptr;
	}
	if (!Notice.IsValid())
	{
		Notice = SNew(SEIDeathNotice);
		Notice->SetTexture(Texture);
		Viewport->AddViewportWidgetContent(Notice.ToSharedRef(), 39);
	}
	auto Text = [Data](const FString& Key)
	{
		return Data && Data->IsOpen() ? FString(UTF8_TO_TCHAR(Data->Game().text(TCHAR_TO_UTF8(*(TEXT("string ") + Key))).c_str())).TrimStartAndEnd() : FString();
	};
	Notice->bAllowLoad = bAllowLoad;
	TWeakObjectPtr<UObject> Self(&Seat);
	Notice->Show(Text(TitleKey), Text(TextKey), bAllowLoad ? FString() : EIText::T(TEXT("Waiting for the host to load the game.")), [Self, Load](int32 Choice)
	{
		UObject* Owner = Self.Get();
		if (!Owner)
		{
			return;
		}
		if (Choice == SEIDeathNotice::Load)
		{
			Load();
		}
		else if (Choice == SEIDeathNotice::Menu)
		{
			if (auto* Frontend = UEICoopFrontend::Get(Owner))
			{
				Frontend->LeaveToMenu();
			}
		}
	});
	return true;
}

bool EIDeathNotices::ShowEndOfGame(UObject& Seat, TSharedPtr<SEIMessageBox>& Box, bool bEscOpen, bool bGameOver, TFunction<void()> Freeze,
	TFunction<void()> Thaw, FString* OutTitle, FString* OutText)
{
	// _show_end_of_game: no sound; not over the seat's Esc menu, its game over or a box already up.
	if ((Box.IsValid() && Box->IsUp()) || bEscOpen || bGameOver || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	UWorld* World = Seat.GetWorld();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(&Seat);
	const bool bData = Data && Data->IsOpen();
	if (!Box.IsValid())
	{
		UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
		if (!Viewport || !bData)
		{
			return false;
		}
		Box = SNew(SEIMessageBox);
		const ei::Image Frame = Data->Game().loadImage("saveload");
		Box->SetTexture(Frame.valid() ? EIUnreal::MakeTexture(Frame, true, true) : nullptr);  // the box holds it
		Viewport->AddViewportWidgetContent(Box.ToSharedRef(), 40);
	}
	auto Text = [Data, bData](const char* Key)
	{
		return bData ? FString(UTF8_TO_TCHAR(Data->Game().text(std::string("string ") + Key).c_str())).TrimStartAndEnd() : FString();
	};
	const FString Title = Text("end_of_game"), Message = Text("end_of_game_msg");
	if (OutTitle)
	{
		*OutTitle = Title;
	}
	if (OutText)
	{
		*OutText = Message;
	}
	// (box, 1, 1): the seat frozen as it freezes, the pointer free over the box.
	APlayerController* PC = Cast<APlayerController>(&Seat);
	if (!PC && World)
	{
		PC = World->GetFirstPlayerController();
	}
	const bool bCursorBefore = PC && PC->ShouldShowMouseCursor();
	if (Freeze)
	{
		Freeze();
	}
	if (PC)
	{
		PC->SetShowMouseCursor(true);
	}
	TWeakObjectPtr<APlayerController> WeakPC(PC);
	Box->Ask(Title, Message, false, [WeakPC, bCursorBefore, Thaw](bool)
	{
		if (Thaw)
		{
			Thaw();
		}
		if (APlayerController* P = WeakPC.Get())
		{
			P->SetShowMouseCursor(bCursorBefore);
		}
	});
	return true;
}

void AEIPlayGameMode::ShowCoopGameOver(const FString& TitleKey, const FString& TextKey)
{
	// The shared notice; the host's load opens its own load board.
	TWeakObjectPtr<AEIPlayGameMode> Self(this);
	if (!EIDeathNotices::ShowCoopGameOver(*this, DeathNotice, GameOverSaveload, TitleKey, TextKey, true, [Self]
		{
			if (AEIPlayGameMode* Mode = Self.Get())
			{
				Mode->OpenEscMenu();
				Mode->EscAction(TEXT("load"));
			}
		}))
	{
		return;
	}
	++DeathNotices;
	UE_LOG(LogTemp, Display, TEXT("Death notice raised in %s"), *CurrentZone);
}

bool AEICampaignViewController::SeatNoticeUp() const
{
	const auto Notice = FieldDeathNotice();
	return Notice && Notice->IsUp();
}

void AEIPlayGameMode::ShowDeathNotice(AEIUnit* Fallen)
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (bGameOver || !Viewport || !FSlateApplication::IsInitialized())
	{
		return;
	}
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\gameover.wav"));
	if (!GameOverSaveload && Data && Data->IsOpen())
	{
		const ei::Image Frame = Data->Game().loadImage("saveload");
		GameOverSaveload = Frame.valid() ? EIUnreal::MakeTexture(Frame, true, true) : nullptr;
	}
	if (!DeathNotice.IsValid())
	{
		DeathNotice = SNew(SEIDeathNotice);
		DeathNotice->SetTexture(GameOverSaveload);
		Viewport->AddViewportWidgetContent(DeathNotice.ToSharedRef(), 39);
	}
	auto Text = [Data](const char* Key)
	{
		return Data && Data->IsOpen() ? FString(UTF8_TO_TCHAR(Data->Game().text(Key).c_str())).TrimStartAndEnd() : FString();
	};
	// Revive.helper_present: the revive option's hint while a companion could help.
	const bool bHelper = ReviveHelperPresent(Fallen);
	DeathNoticeHint = bHelper ? EIText::T(TEXT("A companion can still help the hero up: select one and click the body.")) : FString();
	++DeathNotices;
	UE_LOG(LogTemp, Display, TEXT("Death notice raised in %s"), *CurrentZone);
	TWeakObjectPtr<AEIPlayGameMode> Self(this);
	DeathNotice->Show(Text("string game_over"), Text("string game_over_msg"), DeathNoticeHint, [Self](int32 Choice)
	{
		if (AEIPlayGameMode* Mode = Self.Get())
		{
			static const TCHAR* Names[3] = {TEXT("load"), TEXT("menu"), TEXT("hide")};
			Mode->DeathNoticeChoice = Names[FMath::Clamp(Choice, 0, 2)];
			if (Choice == SEIDeathNotice::Load)
			{
				// _on_death_notice "load": the Esc menu's Load screen; closing it goes back to the game.
				Mode->OpenEscMenu();
				Mode->EscAction(TEXT("load"));
				Mode->DeathNoticeResult = TEXT("load screen");
			}
			else
			{
				Mode->DeathNoticeResult = Choice == SEIDeathNotice::Hide ? FString(TEXT("hidden")) : Mode->GameOverExit(false);
			}
		}
	});
}

void AEIPlayGameMode::DeathNoticeTick()
{
	// The co-op defeat panel holds the host's Load action until a choice.
	if (bGameOver && EICoopSessionIdentity::MenuSession())
	{
		// CL-143 (game_over_notice.gd still_dead = all_party_heroes_dead): a party-wipe defeat ends once a
		// counted hero lives again (a revive by another player); the notice goes on every seat. A scripted
		// failure keeps its notice until a load.
		UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
		if (!bGameOverScripted && Session && Session->DefeatHasSurvivor(*this))
		{
			bGameOver = false;
			++CoopDefeatsLifted;
			if (DeathNotice.IsValid() && DeathNotice->IsUp())
			{
				DeathNotice->Close();
				++DeathNoticesClosed;
			}
			Session->DismissGameOverForGuests();
		}
		return;
	}

	// still_dead: a revived hero (or the game-over box) takes the notice away.
	if (DeathNotice.IsValid() && DeathNotice->IsUp() && (bGameOver || (!MainHeroDead() && !bHoldDeathNotice)))
	{
		DeathNotice->Close();
		++DeathNoticesClosed;
	}
}

// -EIPlayDeathNotice=<load|menu|hide|revive|wait> (a party of two, e.g. bz1g
// with merc-snippet.txt, -EIPlayStill): the hero is killed at 40 %, a
// -death-notice.png at 45 % (the pointer on the Hide button: its tip), then at
// 55 % the button pressed, or (revive) the companion sent to help the hero up.
void AEIPlayGameMode::DeathNoticeSmoke()
{
	// -EIPlayKillHero: the main hero is killed at 40 % (GH-304: the game-over box comes after the death clip).
	static const bool bKill = FParse::Param(FCommandLine::Get(), TEXT("EIPlayKillHero"));
	if (bKill && HeroFellAt < 0.0f && Elapsed >= PlaySeconds * 0.4f && !Party.IsEmpty() && Party[0] && Party[0]->IsAlive())
	{
		Party[0]->TakeDamage(1e6f, FDamageEvent(), nullptr, nullptr);
	}
	static FString Mode;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIPlayDeathNotice="), Mode);
	AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	if (!bOn || !PC || DeathNoticeSmokeStep >= 3 || Party.Num() < 2 || !Party[0] || !Party[1])
	{
		return;
	}
	const float Steps[3] = {0.4f, 0.45f, 0.55f};
	if (Elapsed < PlaySeconds * Steps[DeathNoticeSmokeStep])
	{
		return;
	}
	switch (DeathNoticeSmokeStep)
	{
	case 0:
		// Beside the companion, so that it can reach the body.
		Party[0]->SetActorLocation(Party[1]->GetActorLocation() + Party[1]->GetActorRightVector() * 150.0f, false, nullptr, ETeleportType::TeleportPhysics);
		Party[0]->Kill(ei::anim::BlowSide::Front);
		break;
	case 1:
		if (DeathNotice.IsValid() && DeathNotice->IsUp())
		{
			int32 W = 0, H = 0;
			PC->GetViewportSize(W, H);
			const float K = float(H) / 600.0f;
			const ei::hud::Rect& B = !DeathNotice->Layout.buttons.empty() ? DeathNotice->Layout.buttons.back() : ei::hud::Rect{};  // Hide is last
			PC->PlaceCursor(int32((float(W) - 800.0f * K) * 0.5f + (B.x + B.w * 0.5f) * K), int32((B.y + B.h * 0.5f) * K));
		}
		FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-death-notice.png"), true, false);
		break;
	default:
		if (Mode == TEXT("revive"))
		{
			PC->SelectMember(1);
			PC->OrderRevive(Party[0], false);
		}
		else if (DeathNotice.IsValid() && DeathNotice->IsUp() && Mode != TEXT("wait"))
		{
			DeathNotice->Choose(Mode == TEXT("load") ? SEIDeathNotice::Load : Mode == TEXT("menu") ? SEIDeathNotice::Menu : SEIDeathNotice::Hide);
		}
		break;
	}
	++DeathNoticeSmokeStep;
}

void AEIPlayGameMode::DeathNoticeFields(FJsonObject& J) const
{
	J.SetNumberField(TEXT("death_notice_option"), UEIGameplaySettings::DeathNoticeNow());
	J.SetNumberField(TEXT("death_notices"), DeathNotices);
	J.SetNumberField(TEXT("death_notices_deferred"), DeathNoticesDeferred);
	J.SetNumberField(TEXT("death_notices_closed"), DeathNoticesClosed);
	J.SetBoolField(TEXT("death_notice_up"), DeathNotice.IsValid() && DeathNotice->IsUp());
	J.SetStringField(TEXT("death_notice_hint"), DeathNoticeHint);
	J.SetStringField(TEXT("death_notice_choice"), DeathNoticeChoice);
	J.SetStringField(TEXT("death_notice_result"), DeathNoticeResult);
	J.SetNumberField(TEXT("death_notice_smoke_steps"), DeathNoticeSmokeStep);
	J.SetNumberField(TEXT("hero_fell_at"), HeroFellAt);
	J.SetNumberField(TEXT("hero_death_reported_at"), HeroDeathReportedAt);
	J.SetNumberField(TEXT("hero_death_clip"), HeroDeathClip);
	if (const APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (const AEIHUD* Hud = Cast<AEIHUD>(PC->GetHUD()))
		{
			J.SetNumberField(TEXT("minimap_zoom_now"), Hud->MinimapState().zoom);  // the minimap's zoom as drawn
		}
	}
	if (DeathNotice.IsValid())
	{
		const ei::hud::DeathNoticeLayout& L = DeathNotice->Layout;
		J.SetStringField(TEXT("death_notice_texts"), FString::Join(DeathNotice->TitleLines, TEXT(" ")) + TEXT(" | ") +
			FString::Join(DeathNotice->MessageLines, TEXT(" ")) + TEXT(" | ") + FString::Join(DeathNotice->HintLines, TEXT(" ")));
		J.SetStringField(TEXT("death_notice_panel"), FString::Printf(TEXT("%.0f,%.0f %.0fx%.1f buttons at y %.1f"), L.panel.x, L.panel.y, L.panel.w, L.panel.h,
			L.buttons.empty() ? 0.0f : L.buttons[0].y));
		J.SetNumberField(TEXT("death_notice_hover"), DeathNotice->Hover);
	}
}

// -EIPlayCameraSave (with -EIPlaySave): at 70 %, before the quick save, the camera
// stops following and looks 6 m east and 4 m north of the hero, yaw 20,
// 16 m away, tilted 7 degrees, and the minimap zooms to 2; the load's log
// reports what came back (camera_restored).
void AEIPlayGameMode::CameraSaveSmoke()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayCameraSave"));
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	AEICameraPawn* Cam = PC ? Cast<AEICameraPawn>(PC->GetPawn()) : nullptr;
	if (!bOn || !Cam || LoadedSave || bCameraPosed || Elapsed < PlaySeconds * 0.7f || Party.IsEmpty() || !Party[0])
	{
		return;
	}
	bCameraPosed = true;
	Cam->Follow(nullptr);
	Cam->SetPose(Party[0]->GetActorLocation() + FVector(600.0, -400.0, 0.0), 20.0f, 1600.0f, 7.0f);
	if (AEIHUD* Hud = Cast<AEIHUD>(PC->GetHUD()))
	{
		Hud->MinimapPanel().zoom = 2.0f;
	}
	FVector At;
	float Y, D, T;
	Cam->GetPose(At, Y, D, T);
	CameraPosed = FString::Printf(TEXT("%.1f,%.1f yaw %.1f dist %.0f tilt %.1f free 1 zoom 2.00"), At.X / 100.0, -At.Y / 100.0, Y, D, T);
}

void SEIDeathNotice::PadTargets(TArray<FBox2D>& Out) const
{
	// The 800 x 600 points of the layout back to desktop pixels (UiScale.by_height, centred across).
	const FVector2f Size = PaintGeometry.GetLocalSize() * PaintGeometry.Scale;
	if (Size.Y <= 0.0f) return;
	const float K = Size.Y / 600.0f;
	const auto ToAbs = [&](float X, float Y)
	{
		const FVector2f Px((Size.X - 800.0f * K) * 0.5f + X * K, Y * K);
		return FVector2D(PaintGeometry.LocalToAbsolute(Px / PaintGeometry.Scale));
	};
	for (const ei::hud::Rect& R : Layout.buttons)
		Out.Add(FBox2D(ToAbs(R.x, R.y), ToAbs(R.x + R.w, R.y + R.h)));
}

bool SEIDeathNotice::PadPress(const FString& Action, bool bDown)
{
	if (bDown && Action == TEXT("cancel"))
	{
		Choose(Hide);
		return true;
	}
	return false;
}
