// The main menu's Game setup dialog (ui/difficulty_panel.gd DifficultyPanel).
#include "EIGameSetup.h"
#include "EIFormats_setupfocus.h"
#include "EIRulesProfiles.h"

#include "EIFormats_talk.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
const FLinearColor SetupPanel(0.0f, 0.0f, 0.0f, float(0xa0) / 255.0f);    // Interface800.PANEL
const FLinearColor SetupGrey(FColor(0xa0, 0xa0, 0xa0));                    // Interface800.GREY (MUTED)
const FLinearColor SetupCardFill(0.0f, 0.0f, 0.0f, 0.25f);                 // card(): plate fill
const FLinearColor SetupCardBorder(0.38f, 0.34f, 0.25f, 0.6f);             // and its 1-unit border
const TCHAR* SetupChoice[2] = {TEXT("Normal"), TEXT("Easy")};
const TCHAR* SetupHelp[2] = {TEXT("The standard challenge, with the original combat balance."), TEXT("A gentler challenge for exploring the story.")};

TSharedPtr<FSlateFontMeasure> SetupMeasure()
{
	return FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
}

// Label autowrap (AUTOWRAP_WORD_SMART): lines no wider than Width pixels.
TArray<FString> SetupWrap(const FString& S, int32 Px, float Width)
{
	const TSharedPtr<FSlateFontMeasure> Measure = SetupMeasure();
	const FSlateFontInfo Font = EIUIFont::Info(Px);
	TArray<FString> Out, Paras;
	S.ParseIntoArray(Paras, TEXT("\n"), false);
	for (const FString& Para : Paras)
	{
		TArray<FString> Words;
		Para.ParseIntoArray(Words, TEXT(" "), true);
		FString Line;
		for (const FString& Word : Words)
		{
			const FString T = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
			if (Line.IsEmpty() || !Measure.IsValid() || float(Measure->Measure(T, Font).X) <= Width)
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

int32 SetupPx(float Size, float Scale)
{
	return FMath::Max(1, FMath::RoundToInt(Size * Scale));
}
}  // namespace

void SEIGameSetup::Construct(const FArguments&)
{
	SetVisibility(EVisibility::Collapsed);
}

void SEIGameSetup::SetTextures(UTexture2D* Saveload, UTexture2D* Campinfo)
{
	bSaveload = Saveload != nullptr;
	bCampinfo = Campinfo != nullptr;
	SaveloadBrush.SetResourceObject(Saveload);
	CampinfoBrush.SetResourceObject(Campinfo);
}

void SEIGameSetup::RulesApplied(const ei::ruleprofiles::Rules& Rules)
{
	if (!bNewGame)
	{
		FString Error;
		const bool bStored = StoreRules ? StoreRules(Rules, Error) : EIRulesProfiles::StoreRules(Rules, Error);
		if (!bStored)
		{
			RulesError = Error;
			RefreshProfile();
			return;
		}
	}
	RulesError.Reset();
	Draft = Rules;
	if (const auto Found = Rules.find("difficulty"); Found != Rules.end()) Level = Found->second;
	RefreshProfile();
}

void SEIGameSetup::Open(bool bInNewGame, int32 CurrentLevel)
{
	Draft = EIRulesProfiles::PreferenceRules();  // the player's settings (Q-4)
	bProfilesOpen = false;
	RulesError.Reset();
	// open(): Start game takes the focus (difficulty_panel.gd _start.grab_focus); the return from the profiles keeps
	// Mods and rules (_mods_button.grab_focus). Before, this line sat inside the comment above and never ran, so a
	// reopened screen kept the last focus and error (AUD-81de05f).
	FocusControl = 3;
	bNewGame = bInNewGame;
	Level = bNewGame ? 0 : CurrentLevel;  // ModStore.new_game_defaults: Normal
	Hover = -1;
	bUp = true;
	++Opens;
	LayoutScale = 0.0f;
	SetVisibility(EVisibility::Visible);
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
	}
}

void SEIGameSetup::Close()
{
	bUp = false;
	Hover = -1;
	SetVisibility(EVisibility::Collapsed);
}

void SEIGameSetup::Press(int32 Control)
{
	if (!bUp||bProfilesOpen)
	{
		return;
	}
 if(Control==4){if(!bModsAvailable)return;FocusControl=4;if(OnProfiles){bProfilesOpen=true;OnProfiles();}return;}
	if (Control == 0 || Control == 1)
	{
		Level = Control;Draft["difficulty"]=Level;  // _choose: the toggles share one ButtonGroup
	}
	else if (Control == 2)
	{
		Close();
		if (OnCancel)
		{
			OnCancel();
		}
	}
	else if (Control == 3)
	{
		Close();
		if (!bNewGame)
		{
			if (OnDone)
			{
				OnDone(Level);
			}
		}
		else if (OnAccept)
		{
			OnAccept(Level);
		}
	}
}

void SEIGameSetup::Relayout(const FVector2f& View) const
{
	const float S = ei::menu::setupScale(View.X - 32.0f, View.Y - 32.0f);
	if (S == LayoutScale && View == ViewPx)
	{
		return;
	}
	LayoutScale = S;
	ViewPx = View;
	const ei::hud::Rect Surface = ei::menu::setupSurface(View.X, View.Y, S);
	const float W = Surface.w / S, H = Surface.h / S;
	// The heading 32 px, labels 22, the help 17 (heights in dialog units).
	const float TitleH = EIUIFont::LineHeight(SetupPx(32.0f, S)) / S;
	// Godot's Label boxes: the theme's line, its 3 units between wrapped lines.
	const float LineH = 24.25f;
	const float HelpLineH = 19.4f;
	// CampaignChoices.title + the profile's name.
	SummaryLines = SetupWrap(EIText::T(*CampaignTitleKey) + TEXT("\n") + EIRulesProfiles::SelectedName(), SetupPx(22.0f, S), (W - 48.0f) * S);
	// _status: the rules' note on a new campaign, else what went wrong.
	StatusLines = SetupWrap(!RulesError.IsEmpty() ? RulesError : bNewGame ? EIText::T(TEXT("Standard rules. Customize them with Mods and rules.")) : FString(), SetupPx(22.0f, S), (W - 48.0f) * S);
	for (int32 I = 0; I < 2; ++I)
	{
		HelpLines[I] = SetupWrap(EIText::T(SetupHelp[I]), SetupPx(17.0f, S), (W - 80.0f) * S);
	}
	Layout = ei::menu::setup(TitleH, LineH * float(SummaryLines.Num()) + 2.9f * float(FMath::Max(0, SummaryLines.Num() - 1)), LineH, HelpLineH * float(HelpLines[0].Num()), HelpLineH * float(HelpLines[1].Num()), W, H);
}

FString SEIGameSetup::LayoutText() const
{
	auto R = [](const TCHAR* Name, const ei::hud::Rect& Q)
	{
		return FString::Printf(TEXT("%s %.0f,%.0f %.0fx%.0f"), Name, Q.x, Q.y, Q.w, Q.h);
	};
	return FString::Join(TArray<FString>{R(TEXT("title"), Layout.title), R(TEXT("summary"), Layout.summary), R(TEXT("normal"), Layout.choice[0]),
		R(TEXT("easy"), Layout.choice[1]), R(TEXT("back"), Layout.back), R(TEXT("start"), Layout.start)}, TEXT("; "));
}

int32 SEIGameSetup::HitAt(const FVector2f& Px) const
{
	if (LayoutScale <= 0.0f)
	{
		return -1;
	}
	const ei::hud::Rect Surface = ei::menu::setupSurface(ViewPx.X, ViewPx.Y, LayoutScale);
 const float X=(Px.X-Surface.x)/LayoutScale,Y=(Px.Y-Surface.y)/LayoutScale;
 if(X>=Layout.mods.x&&X<=Layout.mods.x+Layout.mods.w&&Y>=Layout.mods.y&&Y<=Layout.mods.y+Layout.mods.h)return 4;
	return ei::menu::setupHit(Layout,X,Y);
}

FVector2f SEIGameSetup::ControlCentre(int32 Control) const
{
	if (LayoutScale <= 0.0f || Control < 0 || Control > 4)
	{
		return FVector2f(-1.0f, -1.0f);
	}
	const ei::hud::Rect Surface = ei::menu::setupSurface(ViewPx.X, ViewPx.Y, LayoutScale);
	const ei::hud::Rect R = ei::menu::setupControl(Layout, Control);
	return FVector2f(Surface.x + (R.x + R.w * 0.5f) * LayoutScale, Surface.y + (R.y + R.h * 0.5f) * LayoutScale);
}

int32 SEIGameSetup::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle&, bool) const
{
	if (!bUp)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FVector2f View = G.GetLocalSize() * Scale;
	Relayout(View);
	const float S = LayoutScale;
	const ei::hud::Rect Surface = ei::menu::setupSurface(View.X, View.Y, S);
	const FVector2f Abs = G.GetAbsolutePosition();
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	// Dialog units -> paint geometry.
	auto At = [&](float X, float Y, float W, float H)
	{
		return G.ToPaintGeometry(FVector2f(W * S, H * S), FSlateLayoutTransform(1.0f / Scale, FVector2f(Surface.x + X * S, Surface.y + Y * S) / Scale));
	};
	auto Box = [&](float X, float Y, float W, float H, const FLinearColor& C, int32 Lr)
	{
		FSlateDrawElement::MakeBox(Out, Lr, At(X, Y, W, H), White, ESlateDrawEffect::None, C);
	};
	// A textured quad: dialog-unit corners, UVs in 256ths of the remake's flipped image.
	auto Quad = [&](const FSlateBrush& Brush, float X0, float Y0, float X1, float Y1, float U0, float V0, float U1, float V1, int32 Lr, const FColor& Tint)
	{
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
		const float Xs[4] = {X0, X1, X1, X0}, Ys[4] = {Y0, Y0, Y1, Y1};
		const float Us[4] = {U0, U1, U1, U0}, Vs[4] = {V0, V0, V1, V1};
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(),
				FVector2f(Abs.X + Surface.x + Xs[I] * S, Abs.Y + Surface.y + Ys[I] * S), FVector2f(Us[I] / 256.0f, 1.0f - Vs[I] / 256.0f), Tint));
		}
		const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(Out, Lr, Handle, Verts, Indices, nullptr, 0, 0);
	};
	// StyleBoxTexture AXIS_STRETCH_MODE_TILE at the source's logical size (1 unit a texel of 256).
	auto Tile = [&](const FSlateBrush& Brush, float X, float Y, float W, float H, float SX, float SY, float SW, float SH, int32 Lr, const FColor& Tint)
	{
		for (float TY = 0.0f; TY < H - 1e-3f; TY += SH)
		{
			const float TH = FMath::Min(SH, H - TY);
			for (float TX = 0.0f; TX < W - 1e-3f; TX += SW)
			{
				const float TW = FMath::Min(SW, W - TX);
				Quad(Brush, X + TX, Y + TY, X + TX + TW, Y + TY + TH, SX, SY, SX + TW, SY + TH, Lr, Tint);
			}
		}
	};
	const TSharedPtr<FSlateFontMeasure> Measure = SetupMeasure();
	auto Text = [&](const FString& Row, float X, float Y, float W, int32 Px, const FLinearColor& C, bool bCentre, bool bShadow, int32 Lr)
	{
		const FSlateFontInfo Font = EIUIFont::Info(Px);
		const float TextW = Measure.IsValid() ? float(Measure->Measure(Row, Font).X) / S : W;
		const float LX = bCentre ? X + (W - TextW) * 0.5f : X;
		const float LineH = EIUIFont::LineHeight(Px) / S;
		if (bShadow)
		{
			FSlateDrawElement::MakeText(Out, Lr, At(LX + 1.0f, Y + 1.0f, TextW + 8.0f, LineH * 2.0f), Row, Font, ESlateDrawEffect::None, EIUIFont::ShadowColor);
		}
		FSlateDrawElement::MakeText(Out, Lr + 1, At(LX, Y, TextW + 8.0f, LineH * 2.0f), Row, Font, ESlateDrawEffect::None, C);
	};
	// CampaignChoices.style_button: the stone plate, 0.65 at rest, 1.0 hovered or pressed.
	auto Plate = [&](const ei::hud::Rect& R, const TCHAR* Label, bool bLit, int32 Lr)
	{
		const float Light = bLit ? 1.0f : 0.65f;
		const FColor Tint = FLinearColor(Light, Light, Light, 1.0f).ToFColor(false);
		if (bSaveload)
		{
			const float L = 12.0f, Rt = 11.0f, T = 7.0f, B = 6.0f;
			const float DX[4] = {R.x, R.x + L, R.x + R.w - Rt, R.x + R.w}, DY[4] = {R.y, R.y + T, R.y + R.h - B, R.y + R.h};
			const float SX[4] = {122.0f, 122.0f + L, 252.0f - Rt, 252.0f}, SY[4] = {108.0f, 108.0f + T, 127.0f - B, 127.0f};
			if (bCampinfo)
			{
				Tile(CampinfoBrush, DX[1], DY[1], DX[2] - DX[1], DY[2] - DY[1], 14.0f, 14.0f, 100.0f, 100.0f, Lr, Tint);
			}
			for (int32 Y = 0; Y < 3; ++Y)
			{
				for (int32 X = 0; X < 3; ++X)
				{
					if ((X == 1 && Y == 1 && bCampinfo) || DX[X + 1] <= DX[X] || DY[Y + 1] <= DY[Y])
					{
						continue;
					}
					Tile(SaveloadBrush, DX[X], DY[Y], DX[X + 1] - DX[X], DY[Y + 1] - DY[Y], SX[X], SY[Y], SX[X + 1] - SX[X], SY[Y + 1] - SY[Y], Lr + 1, Tint);
				}
			}
		}
		else
		{
			// Without the original textures: the plain plate.
			Box(R.x, R.y, R.w, R.h, FLinearColor(0.38f, 0.39f, 0.29f) * Light, Lr);
			Box(R.x + 3.0f, R.y + 3.0f, R.w - 6.0f, R.h - 6.0f, FLinearColor(0.08f, 0.09f, 0.065f), Lr + 1);
		}
		const int32 Px = SetupPx(22.0f, S);
		const float LineH = EIUIFont::LineHeight(Px) / S;
		Text(EIText::T(Label), R.x, R.y + (R.h - LineH) * 0.5f, R.w, Px, bLit ? EIUIFont::TextColor : SetupGrey, true, true, Lr + 2);
	};
	const ei::menu::SetupLayout& L = Layout;
	// The panel and the carved frame over its edge (SettingsDialog.CarvedFrame).
	Box(0.0f, 0.0f, L.w, L.h, SetupPanel, Layer);
	if (bSaveload)
	{
		for (const ei::talk::Quad& Q : ei::talk::frameQuads({0.0f, 0.0f, L.w, L.h}))
		{
			const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(SaveloadBrush);
			TArray<FSlateVertex> Verts;
			for (int32 I = 0; I < 4; ++I)
			{
				Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(),
					FVector2f(Abs.X + Surface.x + Q.x[I] * S, Abs.Y + Surface.y + Q.y[I] * S), FVector2f(Q.u[I] / 256.0f, 1.0f - Q.v[I] / 256.0f), FColor::White));
			}
			const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
			FSlateDrawElement::MakeCustomVerts(Out, Layer + 1, Handle, Verts, Indices, nullptr, 0, 0);
		}
	}
	else
	{
		Box(0.0f, 0.0f, L.w, 5.0f, FLinearColor(FColor(0x8b, 0x79, 0x53)), Layer + 1);
		Box(0.0f, L.h - 5.0f, L.w, 5.0f, FLinearColor(FColor(0x8b, 0x79, 0x53)), Layer + 1);
		Box(0.0f, 0.0f, 5.0f, L.h, FLinearColor(FColor(0x8b, 0x79, 0x53)), Layer + 1);
		Box(L.w - 5.0f, 0.0f, 5.0f, L.h, FLinearColor(FColor(0x8b, 0x79, 0x53)), Layer + 1);
	}
	const int32 Body = SetupPx(22.0f, S);
	const float BodyH = EIUIFont::LineHeight(Body) / S;
	Text(EIText::T(TEXT("Game setup")), L.title.x, L.title.y, L.title.w, SetupPx(32.0f, S), EIUIFont::TextColor, false, false, Layer + 2);
	for (int32 I = 0; I < SummaryLines.Num(); ++I)
	{
		Text(SummaryLines[I], L.summary.x, L.summary.y + BodyH * float(I), L.summary.w, Body, SetupGrey, false, false, Layer + 2);
	}
	// The Difficulty card.
	Box(L.card.x, L.card.y, L.card.w, L.card.h, SetupCardFill, Layer + 2);
	Box(L.card.x, L.card.y, L.card.w, 1.0f, SetupCardBorder, Layer + 3);
	Box(L.card.x, L.card.y + L.card.h - 1.0f, L.card.w, 1.0f, SetupCardBorder, Layer + 3);
	Box(L.card.x, L.card.y, 1.0f, L.card.h, SetupCardBorder, Layer + 3);
	Box(L.card.x + L.card.w - 1.0f, L.card.y, 1.0f, L.card.h, SetupCardBorder, Layer + 3);
	Text(EIText::T(TEXT("Difficulty")), L.label.x, L.label.y, L.label.w, Body, EIUIFont::TextColor, false, false, Layer + 4);
	const int32 HelpPx = SetupPx(17.0f, S);
	const float HelpH = EIUIFont::LineHeight(HelpPx) / S;
	for (int32 C = 0; C < 2; ++C)
	{
		Plate(L.choice[C], SetupChoice[C], C == Level || C == Hover || C==FocusControl, Layer + 4);
		for (int32 I = 0; I < HelpLines[C].Num(); ++I)
		{
			Text(HelpLines[C][I], L.help[C].x, L.help[C].y + HelpH * float(I), L.help[C].w, HelpPx, SetupGrey, false, false, Layer + 4);
		}
	}
	Plate(L.mods, TEXT("Mods and rules…"), Hover == 4 || FocusControl == 4, Layer + 4);
	for (int32 I = 0; I < StatusLines.Num(); ++I)
	{
		Text(StatusLines[I], L.status.x, L.status.y + BodyH * float(I), L.status.w, Body, FLinearColor(FColor(0xa0, 0xa0, 0xa0)), false, false, Layer + 4);
	}
	Plate(L.back, TEXT("Back"), Hover == 2||FocusControl==2, Layer + 4);
	Plate(L.start, bNewGame ? TEXT("Start game") : TEXT("Done"), Hover == 3||FocusControl==3, Layer + 4);
	// The focused control (Enter presses it; open() gives Start game the focus), framed in the text colour; the
	// arrows and Tab move the frame with the focus (AUD-81de05f).
	const ei::hud::Rect F = ei::menu::setupFocusFrame(L, FocusControl);
	Box(F.x, F.y, F.w, 1.0f, EIUIFont::TextColor, Layer + 7);
	Box(F.x, F.y + F.h - 1.0f, F.w, 1.0f, EIUIFont::TextColor, Layer + 7);
	Box(F.x, F.y, 1.0f, F.h, EIUIFont::TextColor, Layer + 7);
	Box(F.x + F.w - 1.0f, F.y, 1.0f, F.h, EIUIFont::TextColor, Layer + 7);
	return Layer + 8;
}

FReply SEIGameSetup::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	Hover = bUp ? HitAt(G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale) : -1;
	return bUp ? FReply::Handled() : FReply::Unhandled();
}

FReply SEIGameSetup::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	if (E.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		Press(HitAt(G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale));
	}
	return FReply::Handled();  // modal
}

FReply SEIGameSetup::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
 const FKey Key=E.GetKey();
 const int32 Step=(Key==EKeys::Up||Key==EKeys::Left||(Key==EKeys::Tab&&E.IsShiftDown()))?-1:(Key==EKeys::Down||Key==EKeys::Right||Key==EKeys::Tab)?1:0;
 if(Step){const int32 Order[5]={0,1,4,3,2};int32 At=0;for(int32 I=0;I<5;++I)if(Order[I]==FocusControl)At=I;FocusControl=Order[(At+Step+5)%5];return FReply::Handled();}
 if(E.GetKey()==EKeys::F2){Press(4);return FReply::Handled();}
	if (E.GetKey() == EKeys::Escape)
	{
		Press(2);  // UiInput.is_cancel: Back
	}
	else if (E.GetKey() == EKeys::Enter || E.GetKey() == EKeys::SpaceBar)
	{
		Press(FocusControl);  // initial focus is Start; arrows/Tab include the profile control
	}
	return FReply::Handled();
}
