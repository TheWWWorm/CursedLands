// The aimed-strike key (game/pad_field.gd _input, open_keyboard_aim, finish_keyboard_aim):
// the direct page's "direct_aim" in the direct views, Alt otherwise. Held, it opens six
// body-part sectors; its release or a left click picks one for the next strike, a right
// click or Esc takes it back. It chooses a body part, not a target: only the next world
// click spends it. ui/pad_wheel.gd draws the wheel.
#include "EIAimWheel.h"
#include "EIHUD.h"

#include "Dom/JsonObject.h"
#include "EIAudioSubsystem.h"
#include "EICameraPawn.h"
#include "EIControlGuide.h"
#include "EIFormats_controls.h"
#include "EIFormats_cursor.h"
#include "EIGameData.h"
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnrealConvert.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HighResScreenshot.h"
#include "InputKeyEventArgs.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"

namespace EIAimWheelLocal
{
const FLinearColor Panel(0, 0, 0, 0xa0 / 255.0f);
const FColor Bronze(176, 124, 50), BronzeHi(238, 204, 128), BronzeDark(58, 38, 12), Cell(24, 15, 4, 235), Bar(0xa0, 0x68, 0x00, 0xc8);
const TCHAR* const Parts[6] = {TEXT("Head"), TEXT("Body"), TEXT("L arm"), TEXT("R arm"), TEXT("L leg"), TEXT("R leg")};
constexpr float FrameSeconds = 0.125f;
}

void SEIAimWheel::Open(int32 Width, int32 Height, bool bAnchored, float X, float Y, UEIGameDataSubsystem* Data)
{
	using namespace ei::cursor;
	bAnchoredOpen = bAnchored;
	Anchor = FVector2D(X, Y);
	Refit(Width, Height);
	Selected = -1;
	OpenedAt = FPlatformTime::Seconds();
	bTextFits = true;
	for (int32 I = 0; I < 6; ++I)
	{
		FStrip& Strip = Strips[I];
		if (Strip.Texture.IsValid() || !Data || !Data->IsOpen())
		{
			continue;
		}
		// The original cursor_attack_* strips, as the wheel's sector pictures.
		ei::Image Image = Data->Game().loadImage(name(Kind(int(Head) + I)));
		if (prepareStrip(Image))
		{
			Strip.Frames = Image.width / 32;
			Strip.Texture.Reset(EIUnreal::MakeTexture(Image, true, true));
			Strip.Brush.DrawAs = ESlateBrushDrawType::Image;
			Strip.Brush.SetResourceObject(Strip.Texture.Get());
		}
	}
}

void SEIAimWheel::Refit(int32 Width, int32 Height) const
{
	if (Width > 0 && Height > 0) Wheel = ei::pad::aimWheelGeom(Width, Height, bAnchoredOpen, Anchor.X, Anchor.Y);
}

void SEIAimWheel::Hover(float X, float Y)
{
	Selected = ei::pad::aimWheelHover(Wheel, X, Y, Selected);
}

FVector2D SEIAimWheel::CellCentre(int32 Part) const
{
	const double A = FMath::DegreesToRadians(ei::pad::aimAngles()[size_t(FMath::Clamp(Part, 0, 5))]);
	return FVector2D(Wheel.x + FMath::Sin(A) * Wheel.radius, Wheel.y - FMath::Cos(A) * Wheel.radius);
}

int32 SEIAimWheel::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 L, const FWidgetStyle&, bool) const
{
	using namespace EIAimWheelLocal;
	const float Dpi = G.Scale;
	const FVector2D Size = FVector2D(G.GetLocalSize()) * Dpi;
	Refit(FMath::RoundToInt(Size.X), FMath::RoundToInt(Size.Y));  // _draw's _geom: the size drawn in now
	const FVector2D C(Wheel.x, Wheel.y);
	const float R = float(Wheel.radius), CellSize = float(Wheel.cell), K = float(Wheel.k);
	const auto Geo = [&](FVector2D P, FVector2D S) { return G.ToPaintGeometry(FVector2f(S), FSlateLayoutTransform(1 / Dpi, FVector2f(P / Dpi))); };
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	const FSlateResourceHandle WhiteHandle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*White);
	// A polygon around a centre point, in the window's pixels.
	const auto Fan = [&](int32 Layer, const FVector2D& Middle, const TArray<FVector2D>& Rim, const FColor& Color)
	{
		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indices;
		const auto Vertex = [&](const FVector2D& P)
		{
			FSlateVertex V;
			V.Position = FVector2f(G.LocalToAbsolute(FVector2f(P / Dpi)));
			V.Color = Color;
			V.TexCoords[0] = V.TexCoords[1] = 0.5f;
			V.TexCoords[2] = V.TexCoords[3] = 1.0f;
			Verts.Add(V);
		};
		Vertex(Middle);
		for (const FVector2D& P : Rim) Vertex(P);
		for (int32 I = 1; I + 1 < Verts.Num(); ++I)
		{
			Indices.Add(0);
			Indices.Add(SlateIndex(I));
			Indices.Add(SlateIndex(I + 1));
		}
		FSlateDrawElement::MakeCustomVerts(Out, Layer, WhiteHandle, Verts, Indices, nullptr, 0, 0);
	};
	const auto Line = [&](int32 Layer, const TArray<FVector2D>& Points, const FColor& Color, float Width)
	{
		TArray<FVector2f> P;
		for (const FVector2D& Q : Points) P.Add(FVector2f(Q));
		FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(FVector2f(Size), FSlateLayoutTransform(1 / Dpi, FVector2f::ZeroVector)), P, ESlateDrawEffect::None, FLinearColor(Color), true, Width);
	};
	const auto Dir = [](double Degrees) { const double A = FMath::DegreesToRadians(Degrees); return FVector2D(FMath::Sin(A), -FMath::Cos(A)); };
	const auto Circle = [&](float Radius)
	{
		TArray<FVector2D> Rim;
		for (int32 I = 0; I <= 96; ++I) Rim.Add(C + Dir(360.0 * I / 96) * Radius);
		return Rim;
	};
	const auto Text = [&](int32 Layer, const FString& Value, FVector2D Centre, int32 Px, const FLinearColor& Color, float Limit)
	{
		const FSlateFontInfo Font = EIUIFont::Info(Px);
		const FVector2D S = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Value, Font);
		const FVector2D P = Centre - S * 0.5;
		++PaintedLines;
		if (P.X < 0 || P.Y < 0 || P.X + S.X > Size.X || P.Y + S.Y > Size.Y || (Limit > 0 && S.X > Limit))
		{
			bTextFits = false;
		}
		FSlateDrawElement::MakeText(Out, Layer, Geo(P + FVector2D(1, 1), S), Value, Font, ESlateDrawEffect::None, FLinearColor(0.03f, 0.03f, 0.03f));
		FSlateDrawElement::MakeText(Out, Layer + 1, Geo(P, S), Value, Font, ESlateDrawEffect::None, Color);
	};
	// The backing disc.
	const FColor PanelColor = Panel.ToFColor(true);
	Fan(L, C, Circle(R + CellSize * 1.35f), PanelColor);
	// Sectors: the nearest-angle bounds the pointer uses.
	const float Inner = R * 0.52f, Outer = R + CellSize * 1.3f;
	const std::vector<double>& Angles = ei::pad::aimAngles();
	for (int32 I = 0; I < 6; ++I)
	{
		double Before = 360.0, After = 360.0;
		for (int32 J = 0; J < 6; ++J)
		{
			if (J == I) continue;
			Before = FMath::Min(Before, FMath::Fmod(Angles[size_t(I)] - Angles[size_t(J)] + 720.0, 360.0));
			After = FMath::Min(After, FMath::Fmod(Angles[size_t(J)] - Angles[size_t(I)] + 720.0, 360.0));
		}
		const double Start = Angles[size_t(I)] - Before * 0.5, End = Angles[size_t(I)] + After * 0.5;
		TArray<FVector2D> Edge;
		for (int32 Step = 0; Step <= 16; ++Step) Edge.Add(C + Dir(FMath::Lerp(Start, End, Step / 16.0)) * Outer);
		for (int32 Step = 0; Step <= 16; ++Step) Edge.Add(C + Dir(FMath::Lerp(End, Start, Step / 16.0)) * Inner);
		const bool bOn = I == Selected;
		Fan(L + 1, C + Dir(Angles[size_t(I)]) * (Inner + Outer) * 0.5, [&] { TArray<FVector2D> Rim = Edge; Rim.Add(Edge[0]); return Rim; }(), bOn ? Bar : Cell);
		TArray<FVector2D> Closed = Edge;
		Closed.Add(Edge[0]);
		Line(L + 2, Closed, bOn ? BronzeHi : Bronze, (bOn ? 2.5f : 1.5f) * K);
	}
	// The centre and the rings.
	Fan(L + 1, C, Circle(Inner), Selected < 0 ? Bar : Cell);
	Line(L + 2, Circle(R + CellSize * 1.35f), BronzeDark, 4.0f * K);
	Line(L + 2, Circle(Outer), Bronze, 1.5f * K);
	Line(L + 2, Circle(Inner), Selected < 0 ? BronzeHi : Bronze, 1.5f * K);
	// The selection's pointer from the centre.
	if (Selected >= 0)
	{
		const FVector2D D = Dir(Angles[size_t(Selected)]), Side = FVector2D(-D.Y, D.X) * 7.0f * K, Tip = C + D * (Inner + 6.0f * K);
		Fan(L + 3, Tip, {Tip + D * 9.0f * K, Tip + Side, Tip - Side, Tip + D * 9.0f * K}, BronzeHi);
	}
	// The cells: the cursor's picture, animated when picked, and the part's name.
	const double Age = FPlatformTime::Seconds() - OpenedAt;
	const int32 CaptionPx = FMath::Max(10, int32(12.0f * K));
	for (int32 I = 0; I < 6; ++I)
	{
		const FVector2D P = C + Dir(Angles[size_t(I)]) * R;
		const FStrip& Strip = Strips[I];
		if (Strip.Texture.IsValid() && Strip.Frames > 0)
		{
			const int32 Frame = I == Selected ? int32(Age / FrameSeconds) % Strip.Frames : 0;
			Strip.Brush.SetUVRegion(FBox2f(FVector2f(float(Frame) / Strip.Frames, 0), FVector2f(float(Frame + 1) / Strip.Frames, 1)));
			const float S = CellSize * 0.95f;
			FSlateDrawElement::MakeBox(Out, L + 3, Geo(P - FVector2D(S * 0.5f, S * 0.5f + CellSize * 0.18f), FVector2D(S, S)), &Strip.Brush);
		}
		Text(L + 3, EIText::T(Parts[I]), P + FVector2D(0, CellSize * 0.5f), CaptionPx, EIUIFont::TextColor, CellSize * 2.0f);
	}
	// The title over the wheel, the centre's word, the picked entry's help below.
	const FLinearColor Ink = EIUIFont::TextColor;
	Text(L + 3, EIText::T(TEXT("Aimed strike")), FVector2D(C.X, C.Y - R - CellSize * 1.35f - 18.0f * K), FMath::Max(1, int32(18.0f * K)), Ink, 600.0f * K);
	// The centre's word, in up to three lines inside the ring.
	{
		const int32 Px = FMath::Max(10, int32(15.0f * K));
		const FSlateFontInfo Font = EIUIFont::Info(Px);
		const FString Word = EIText::T(TEXT("Default"));
		const float Wide = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Word, Font).X;
		Text(L + 3, Word, C, Px, Ink, FMath::Max(R * 0.95f, Wide > R * 0.95f ? 0.0f : R * 0.95f));
	}
	const FString Tip = EIText::T(Selected < 0 ? TEXT("No preferred body part") : TEXT("Aimed strike"));
	const int32 TipPx = FMath::Max(10, int32(13.0f * K));
	const FVector2D TipSize = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Tip, EIUIFont::Info(TipPx));
	const float TipHeight = FMath::Max(TipPx * 1.15f, 15.0f * K);
	const FVector2D TipAt(C.X, C.Y + R + CellSize * 1.35f + 58.0f * K);
	FSlateDrawElement::MakeBox(Out, L + 2, Geo(FVector2D(TipAt.X - TipSize.X * 0.5 - 10.0f * K, TipAt.Y - TipHeight * 0.5f - 4.0f * K), FVector2D(TipSize.X + 20.0f * K, TipHeight + 8.0f * K)), White, ESlateDrawEffect::None, Panel);
	Text(L + 3, Tip, TipAt, TipPx, Ink, 520.0f * K);
	return L + 5;
}

// ---------------------------------------------------------------- the key

bool AEICampaignViewController::FieldAimWheelMayShow() const
{
	// pad_field.gd _process on every seat (CL-378): the wheel closes without a living leader (leader()), when the
	// field is not the seat's to see (no world, a direct view's change, a film), under a screen (hud.blocks_camera) or
	// without the window's focus (rig._window_focused): FieldTakesInput. A village does not close it.
	// leader() is the seats' one leader, FieldDirectLeader (CL-438: this read selected[0] alive beside it).
	return FieldDirectLeader() != 0 && FieldTakesInput();
}

bool AEICampaignViewController::FieldTakesInput() const
{
	// pad_field.gd takes_input and _process's wheel check (pad_field.gd:105-114, 145-147: game.world, hud.blocks_camera,
	// the window's focus), one rule on every seat (CL-419: each seat had a field check for the wheel and another for the
	// pad, and they had drifted; the host's wheel stayed through an Esc load, which hud.blocks_input refuses). The
	// seat's field (SeatFieldOpen: its camera as the view, no screen or panel of its own over it) and the local overlays
	// and focus (LocalUIAvailable: the journal, wiki, item info, camp, offers, a talk, a film, a text field's focus).
	return SeatFieldOpen() && EIControlGuide::LocalUIAvailable(*this);
}

bool AEICampaignViewController::FieldAimWheelMayOpen() const
{
	// pad_field.gd _input: those, and session.command_allowed({"t": "attack"}): a village keeps Alt for its forced
	// move (the guest's copy had put this in the show rule too, so its wheel closed in a village).
	return FieldAimWheelMayShow() && ei::controls::commandAllowed(SeatVillage(), ei::controls::Command::Attack);
}

void AEICampaignViewController::FieldHoverAimWheel()
{
	// pad_field.gd _input's mouse motion (wheel.hover) on every seat (CL-417): the seat's pointer is its primitive.
	float X = 0.0f, Y = 0.0f;
	if (!AimWheel.IsValid() || !SeatAimWheelPointer(X, Y)) return;
	int32 W = 0, H = 0;
	GetViewportSize(W, H);
	AimWheel->Refit(W, H);  // hover's _geom: the window's size now (AUD-996feb8)
	AimWheel->Hover(X, Y);
}

int32 AEICampaignViewController::FieldAimWheelPart() const
{
	// wheel.current(): the part under the pointer, -1 for Default.
	return AimWheel.IsValid() ? AimWheel->Selected : -1;
}

// The host's wheel primitives (FieldAimWheelMayShow above, FieldAimWheelTick in EIFieldSeat.cpp).
bool AEIPlayerController::SeatFieldOpen() const
{
	// FieldTakesInput's host primitive, the wheel's and the pad's (CL-419): its camera, the campaign's field with no
	// state over it (CampaignFieldOpen: the camera as the view, a shot or film takes it; an Esc load, the game over,
	// the ending, a pending travel, its menus, objectives, route map, options, saves and message box: GameHUD
	// blocks_input) and no screen (FieldScreenUp: the loading cover, the leave box, a talk, a film) or panel
	// (PanelOverField: GameHUD._panel_open) over it. Not the wheel itself: an open wheel must not close itself; the
	// pad's frame asks for the wheel beside it.
	return CameraPawn() && EIControlGuide::CampaignFieldOpen(*this) && !FieldScreenUp() && !PanelOverField();
}

bool AEICampaignViewController::FieldDirectAimKeys(TArray<FKey>& Keys) const
{
	// pad_field.gd asks direct.active(), even between driven bodies. An unbound action stays unbound.
	if (!FieldDirectView()) return false;
	const auto* Bindings = SeatDirectBindings();
	Keys = Bindings ? Bindings->FindRef(TEXT("direct_aim")) : TArray<FKey>();
	return true;
}

void AEICampaignViewController::FieldOpenAimWheel(bool bDirectView)
{
	const bool bCentred = bDirectView && !SeatDirectPointer();
	bAimWheelDirect = bCentred;
	// pad_field.gd open_keyboard_aim, the host's and every guest's (CL-383): at the pointer, or the screen's centre with
	// the look on the mouse. A held stick walk ends (_stop_moving), a buffered direct strike is dropped (_fire = false)
	// and mouse look lets the pointer go (direct_control.gd _capture(false)).
	float X = 0.0f, Y = 0.0f;
	SeatAimWheelPointer(X, Y);
	if (!bCentred) GamepadStopSteering();
	SeatCancelDirectInput();
	SeatReleaseMouseLook();
	bShowMouseCursor = true;
	bAimWheelOpen = true;
	++AimWheelOpens;
	int32 W = 0, H = 0;
	GetViewportSize(W, H);
	if (!AimWheel.IsValid()) AimWheel = SNew(SEIAimWheel);
	AimWheel->Open(W, H, !bCentred, X, Y, UEIGameDataSubsystem::Get(this));
	if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
	{
		Viewport->AddViewportWidgetContent(AimWheel.ToSharedRef(), 1900);
	}
	// The pointer starts on the centre, Default (warp_mouse); one the pad or a driver placed stays where it is. The
	// warp is no mouse use: the pad keeps the device (pad_ui.gd PadInput.ignore_mouse_until).
	if (!PlacedCursor.IsSet())
	{
		if (ei::enemybars::InputUse* Use = SeatInputUse()) Use->ignoreMouseUntil = FPlatformTime::Seconds() + 0.2;
		++AimWheelWarps;
		SetMouseLocation(FMath::RoundToInt(AimWheel->Geom().x), FMath::RoundToInt(AimWheel->Geom().y));
	}
	SeatAimWheelOpened();
}

void AEICampaignViewController::FieldCloseAimWheel()
{
	// pad_field.gd close_wheel on every seat.
	if (!bAimWheelOpen)
	{
		return;
	}
	bAimWheelOpen = false;
	if (AimWheel.IsValid())
	{
		if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
		{
			Viewport->RemoveViewportWidgetContent(AimWheel.ToSharedRef());
		}
	}
	SeatAimWheelClosed();
}

void AEICampaignViewController::FieldRemoveAimWheel()
{
	// The level is going: its widgets go with it.
	if (AimWheel.IsValid())
	{
		if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport()) Viewport->RemoveViewportWidgetContent(AimWheel.ToSharedRef());
		AimWheel.Reset();
	}
	bAimWheelOpen = false;
}

void AEIPlayerController::SeatAimWheelOpened()
{
	// _hold_pause: a single player game holds the pause while it is open, in every view. CL-412: the owner wants the
	// direct views (first and third person) paused as the tactical one is; Godot's _hold_pause(not direct) skipped them.
	// A network game never pauses for the wheel (a guest seat has no such hold).
	bAimWheelHoldsPause = GetNetMode() == NM_Standalone && EIOptions::Get("pad_wheel_pause") != 0;
	if (bAimWheelHoldsPause)
	{
		bAimWheelPausedBefore = IsPaused();
		SetPause(true);
	}
}

void AEIPlayerController::SeatAimWheelClosed()
{
	if (bAimWheelHoldsPause)
	{
		bAimWheelHoldsPause = false;
		SetPause(bAimWheelPausedBefore);
	}
}

void AEIPlayerController::RemoveAimWheel()
{
	// The level is going: its widgets go with it, and so does any pause it held.
	FieldRemoveAimWheel();
	bAimWheelHoldsPause = false;  // DirectUsable keeps the view only under an open wheel's own pause (CL-412)
}

void AEIPlayerController::FinishAimWheel()
{
	FieldFinishAimWheel();
}

void AEIPlayerController::AimWheelFields(FJsonObject& J) const
{
	J.SetNumberField(TEXT("aim_wheel_opens"), AimWheelOpens);
	J.SetBoolField(TEXT("aim_wheel_open"), bAimWheelOpen);
	J.SetNumberField(TEXT("aim_wheel_part"), WheelAim);
	J.SetStringField(TEXT("aim_wheel_log"), AimWheelLog);
	if (AimWheel.IsValid())
	{
		J.SetBoolField(TEXT("aim_wheel_text_fits"), AimWheel->bTextFits);
		J.SetNumberField(TEXT("aim_wheel_painted_lines"), AimWheel->PaintedLines);
	}
}

// -EIPlayAimWheel: the keys and clicks as the player's, the wheel's state after each.
void AEIPlayerController::AimWheelSmoke()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayAimWheel"));
	if (!bOn || AimWheelStep < 0 || Selected.IsEmpty() || !Selected[0].IsValid())
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (AimWheelSmokeAt == 0.0)
	{
		AimWheelSmokeAt = Now + 4.0;
	}
	if (Now < AimWheelSmokeAt)
	{
		return;
	}
	AimWheelSmokeAt = Now + 0.5;
	AEIUnit* U = Selected[0].Get();
	AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
	const auto Key = [&](const FKey& K, bool bDown) { InputKey(FInputKeyEventArgs::CreateSimulated(K, bDown ? IE_Pressed : IE_Released, bDown ? 1.0f : 0.0f)); };
	const auto Note = [&](const TCHAR* Name)
	{
		AimWheelLog += FString::Printf(TEXT("%s:open=%d,dir=%d,sel=%d,aim=%d,held=%d,paused=%d,cursor=%d;"), Name, bAimWheelOpen ? 1 : 0, bAimWheelDirect ? 1 : 0,
			AimWheel.IsValid() ? AimWheel->Selected : -9, WheelAim, HeldAim(), IsPaused() ? 1 : 0, bShowMouseCursor ? 1 : 0);
	};
	const auto Shot = [&](const TCHAR* Suffix)
	{
		FString PlayLog;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), PlayLog))
		{
			FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + Suffix, true, false);
		}
	};
	const auto Over = [&](int32 Part)
	{
		if (AimWheel.IsValid())
		{
			const FVector2D P = AimWheel->CellCentre(Part);
			PlaceCursor(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
		}
	};
	AEIUnit* Foe = nullptr;
	double Best = 1e30;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		const double D = FVector::DistSquared(It->GetActorLocation(), U->GetActorLocation());
		if (*It != U && !It->bPlayerUnit && It->IsAlive() && !It->bScriptHidden && AI && AI->IsHostile(*It) && D < Best)
		{
			Foe = *It;
			Best = D;
		}
	}
	int32 W = 0, H = 0;
	GetViewportSize(W, H);
	switch (AimWheelStep++)
	{
	case 0:
		// Classic: Alt held at a known spot, the world held still.
		PlaceCursor(W / 2, H / 2);
		Key(EKeys::LeftAlt, true);
		break;
	case 1:
		Note(TEXT("alt_down"));
		Shot(TEXT("-aimwheel-classic.png"));
		// Refused here (a village): nothing more to press; Esc would be the Esc menu.
		if (!bAimWheelOpen)
		{
			Key(EKeys::LeftAlt, false);
			AimWheelStep = -1;
		}
		break;
	case 2:
		Over(4);
		break;
	case 3:
		Note(TEXT("over_leg"));
		Shot(TEXT("-aimwheel-picked.png"));
		Key(EKeys::LeftAlt, false);
		break;
	case 4:
		Note(TEXT("alt_up"));
		AimWheelLog += FString::Printf(TEXT("cursor_kind=%d;"), HeldAim() >= 0 ? int32(ei::cursor::Head) + HeldAim() : -1);
		// The next click on an enemy spends it. Nothing is ordered before.
		if (Foe)
		{
			if (AI) AI->ScriptStop();
			// The zone's opening story blocks the hero while its line plays (a SCENARIO_BLOCK ack, EIAudioSubsystem), and
			// a blocked unit refuses the attack (Obeys): the Russian voice's line outlasts these first steps, so the
			// click was spent with no order (click_target=0). As EIPlayerControls' click smoke clears it.
			U->bScriptBlocked = false;
			Foe->SetFogged(false);
			if (AEICameraPawn* Cam = CameraPawn())
			{
				Cam->Follow(nullptr);
				Cam->Focus(Foe->GetActorLocation());
			}
			AimWheelLog += FString::Printf(TEXT("target_before=%d;"), AI && AI->CurrentTarget() ? 1 : 0);
		}
		break;
	case 5:
		if (Foe)
		{
			FVector2D S;
			Foe->SetFogged(false);
			if (ProjectWorldLocationToScreen(Foe->GetActorLocation(), S)) PlaceCursor(FMath::RoundToInt(S.X), FMath::RoundToInt(S.Y));
			FieldGesture.lastClick = -1.0;
			AimWheelLog += FString::Printf(TEXT("foe_under=%d;"), UnitUnderCursor() == Foe ? 1 : 0);
			SmokeClick();
		}
		break;
	case 6:
		AimWheelLog += FString::Printf(TEXT("click_target=%d,order_aim=%d,spent=%d;"), AI && AI->CurrentTarget() == Foe ? 1 : 0, AI ? AI->StrikeAim : -9, WheelAim == -1 ? 1 : 0);
		if (AI) AI->ScriptStop();
		// A right click takes the wheel back, and picks nothing.
		PlaceCursor(W / 2, H / 2);
		Key(EKeys::LeftAlt, true);
		break;
	case 7:
		Over(0);
		break;
	case 8:
		Key(EKeys::RightMouseButton, true);
		break;
	case 9:
		Key(EKeys::RightMouseButton, false);
		Key(EKeys::LeftAlt, false);
		Note(TEXT("right_click"));
		break;
	case 10:
		// Esc takes it back and opens no menu.
		PlaceCursor(W / 2, H / 2);
		Key(EKeys::LeftAlt, true);
		break;
	case 11:
		Key(EKeys::Escape, true);
		Key(EKeys::Escape, false);
		break;
	case 12:
		Key(EKeys::LeftAlt, false);
		Note(TEXT("esc"));
		if (const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) AimWheelLog += FString::Printf(TEXT("menu=%d;"), Mode->IsEscMenuOpen() ? 1 : 0);
		break;
	case 13:
		// A left click on the centre chooses Default; its release orders nothing.
		PlaceCursor(W / 2, H / 2);
		Key(EKeys::LeftAlt, true);
		break;
	case 14:
		Over(1);
		break;
	case 15:
		if (AimWheel.IsValid()) PlaceCursor(FMath::RoundToInt(AimWheel->Geom().x), FMath::RoundToInt(AimWheel->Geom().y));
		break;
	case 16:
		AimWheelOrderBefore = OrderTime;
		Note(TEXT("centre"));
		Key(EKeys::LeftMouseButton, true);
		break;
	case 17:
		Key(EKeys::LeftMouseButton, false);
		Key(EKeys::LeftAlt, false);
		break;
	case 18:
		Note(TEXT("left_click"));
		AimWheelLog += FString::Printf(TEXT("left_click_ordered=%d;"), OrderTime != AimWheelOrderBefore ? 1 : 0);
		PlacedCursor.Reset();
		// The direct view: its own key, the screen's centre, no pause.
		EIOptions::Set("control_mode", 2);
		ApplyControlMode();
		break;
	case 19:
		break;
	case 20:
	{
		const TArray<FKey>* Bound = DirectKeys.Find(TEXT("direct_aim"));
		AimWheelLog += FString::Printf(TEXT("direct_mode=%d,direct_keys=%d;"), DirectMode, Bound ? Bound->Num() : -1);
		if (Bound && !Bound->IsEmpty()) Key((*Bound)[0], true);
		break;
	}
	case 21:
		Note(TEXT("direct_down"));
		Shot(TEXT("-aimwheel-direct.png"));
		// The real pointer, not a placed one: the direct view's hover must read the mouse (GH-246).
		PlacedCursor.Reset();
		if (AimWheel.IsValid())
		{
			const FVector2D P = AimWheel->CellCentre(5);
			SetMouseLocation(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
		}
		break;
	case 22:
		Note(TEXT("direct_over"));
		// CL-412: the wheel's own pause keeps the direct view (its unit and camera), as the tactical view is paused.
		AimWheelLog += FString::Printf(TEXT("direct_held=%d;direct_paused=%d;"), DirectUnit.IsValid() ? 1 : 0, IsPaused() ? 1 : 0);
		Key(EKeys::LeftMouseButton, true);
		break;
	case 23:
		Key(EKeys::LeftMouseButton, false);
		if (const TArray<FKey>* Bound = DirectKeys.Find(TEXT("direct_aim")); Bound && !Bound->IsEmpty()) Key((*Bound)[0], false);
		Note(TEXT("direct_click"));
		PlacedCursor.Reset();
		break;
	case 24:
		// The next direct strike carries it, and it stays until taken back.
		DirectAction(false);
		AimWheelLog += FString::Printf(TEXT("direct_swing_aim=%d,direct_kept=%d;"), AI ? AI->DirectAimNow() : -9, WheelAim);
		break;
	case 25:
		// The reticle names the chosen part (drawn on the frame after the strike).
		if (const AEIHUD* Hud = Cast<AEIHUD>(GetHUD())) AimWheelLog += FString::Printf(TEXT("direct_reticle_aim=%s;"), Hud->ReticleAim.IsEmpty() ? TEXT("-") : *Hud->ReticleAim);
		// The key is the page's: Alt no longer opens it once G is bound.
		DirectKeys.Add(TEXT("direct_aim"), {EKeys::G});
		Key(EKeys::LeftAlt, true);
		break;
	case 26:
		Note(TEXT("rebound_alt"));
		Key(EKeys::LeftAlt, false);
		Key(EKeys::G, true);
		break;
	case 27:
		Note(TEXT("rebound_g"));
		Key(EKeys::G, false);
		break;
	case 28:
		Note(TEXT("rebound_up"));
		// Back to the classic view: Alt opens the wheel again.
		EIOptions::Set("control_mode", 0);
		ApplyControlMode();
		break;
	case 29:
	{
		static int32 KeysBefore = 0;
		KeysBefore = FieldKeysRun;
		Key(EKeys::LeftAlt, true);
		AimWheelLog += FString::Printf(TEXT("modifier_keys_before=%d;"), KeysBefore);
		break;
	}
	case 30:
		// The original's Alt spell key casts at once: with the wheel up on that Alt it closes the wheel and runs.
		Note(TEXT("modifier_alt"));
		Key(SpellKey(0), true);
		break;
	case 31:
		Key(SpellKey(0), false);
		Note(TEXT("modifier_spell"));
		AimWheelLog += FString::Printf(TEXT("modifier_keys_after=%d;"), FieldKeysRun);
		Key(EKeys::LeftAlt, false);
		break;
	case 32:
		Note(TEXT("modifier_up"));
		AimWheelStep = -1;
		break;
	default:
		break;
	}
}
