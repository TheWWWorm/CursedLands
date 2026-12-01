// The session's overlay: chat (ui/chat_overlay.gd, ChatLine), player names over
// the heroes (ui/player_names.gd) and the players screen (ui/players_panel.gd).
#include "EICoopFrontend.h"
#include "EICoopMenuDriver.h"
#include "EIPlayerSwap.h"
#include "EIHUD.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EIFormats_camp.h"
#include "EIFormats_talk.h"
#include "EIPlayGameMode.h"
#include "EITravelMap.h"
#include "EINetworkPanel.h"
#include "EILmp.h"
#include "EIOptions.h"
#include "EISaveScreens.h"
#include "EIZoneObjectives.h"
#include "EIMessageBox.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
const float OverlayPlateUv[4] = {122, 108, 252, 127};
float OverlayWidth(const FString& S, int32 Px)
{
	const auto M = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	return M.IsValid() ? float(M->Measure(S, EIUIFont::Info(Px)).X) : float(S.Len() * Px) * 0.5f;
}
int64 OverlayNow() {return int64(FPlatformTime::Seconds() * 1000.0);}
FLinearColor SeatColour(int32 Seat)
{
	const auto C = ei::netmenu::colour(Seat);
	return FLinearColor(C[0], C[1], C[2]);
}
const TCHAR* const PermissionNames[4] = {TEXT("pause"), TEXT("speed"), TEXT("save"), TEXT("load")};
const TCHAR* const PermissionLabels[4] = {TEXT("Pause"), TEXT("Speed"), TEXT("Save"), TEXT("Load")};
}

void SEICoopOverlay::Construct(const FArguments&) {SetVisibility(EVisibility::HitTestInvisible);SetCanTick(true);}
void SEICoopOverlay::Setup(UEICoopFrontend* InFrontend) {Frontend = InFrontend;}
void SEICoopOverlay::Refresh()
{
	if (const auto* Fe = Frontend.Get()) SaveloadBrush.SetResourceObject(Fe->SaveloadTexture());
}
void SEICoopOverlay::UpdateVisibility()
{
	const bool bInput = bChat || bPlayers;
	SetVisibility(bInput ? EVisibility::Visible : EVisibility::HitTestInvisible);
	if (FSlateApplication::IsInitialized())
	{
		if (bInput) FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
		else FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}
float SEICoopOverlay::MeasureRow(const FString& Text)
{
	return OverlayWidth(Text, ei::camp::fontPx(1, 1.0f));
}
std::vector<std::string> SEICoopOverlay::Wrap(const FString& Text) const
{
	// ChatOverlay.wrap_text: whole words into rows of the width left beside the unit panel.
	TArray<FString> Words;
	Text.ParseIntoArray(Words, TEXT(" "), true);
	std::vector<std::string> Rows;
	FString Row;
	for (const FString& Word : Words)
	{
		const FString T = Row.IsEmpty() ? Word : Row + TEXT(" ") + Word;
		if (Row.IsEmpty() || MeasureRow(T) <= WrapWidth) Row = T;
		else {Rows.push_back(TCHAR_TO_UTF8(*Row));Row = Word;}
	}
	if (!Row.IsEmpty()) Rows.push_back(TCHAR_TO_UTF8(*Row));
	return Rows;
}
void SEICoopOverlay::AddChat(int32 Seat, const FString& Name, const FString& Text)
{
	Log.add(Clock(), Wrap(Name + TEXT(": ") + Text), size_t(Name.Len()), Seat + 1);
	LastText = Name + TEXT(": ") + Text;
}
void SEICoopOverlay::AddNotice(const FString& Text)
{
	Log.add(Clock(), Wrap(Text), 0, 7);  // wrapped like a chat line (it was one row)
	LastText = Text;
}
void SEICoopOverlay::Clear() {Log.clear();}
void SEICoopOverlay::OpenChat() {bChat = true;Line.Reset();Caret = 0;UpdateVisibility();}
void SEICoopOverlay::CloseChat()
{
	if (!bChat) return;
	bChat = false;
	Line.Reset();
	Caret = 0;
	UpdateVisibility();
}
void SEICoopOverlay::OnFocusLost(const FFocusEvent& Event)
{
	SLeafWidget::OnFocusLost(Event);
	if (bChat) CloseChat();
}
void SEICoopOverlay::OpenPlayers() {bPlayers = true;UpdateVisibility();}
void SEICoopOverlay::ClosePlayers()
{
	if (!bPlayers) return;
	bPlayers = false;
	UpdateVisibility();
}
void SEICoopOverlay::TypeText(const FString& Text)
{
	// ChatLine: a character goes in at the caret while the line stays under the cap and within the 780-unit field
	// (the original's 200-byte and 0x30c-pixel guards).
	for (TCHAR C : Text)
	{
		if (C < 32 || C == 127 || Line.Len() >= ei::netmenu::ChatMax) continue;
		Caret = FMath::Clamp(Caret, 0, Line.Len());
		const FString Next = Line.Left(Caret) + FString::Chr(C) + Line.Mid(Caret);
		if (MeasureRow(Next) > 780.0f) continue;
		Line = Next;
		++Caret;
	}
}
bool SEICoopOverlay::EditKey(const FKey& Key)
{
	Caret = FMath::Clamp(Caret, 0, Line.Len());
	if (Key == EKeys::Left) Caret = FMath::Max(0, Caret - 1);
	else if (Key == EKeys::Right) Caret = FMath::Min(Line.Len(), Caret + 1);
	else if (Key == EKeys::Home) Caret = 0;
	else if (Key == EKeys::End) Caret = Line.Len();
	else if (Key == EKeys::BackSpace) {if (Caret > 0) {Line.RemoveAt(Caret - 1);--Caret;}}
	else if (Key == EKeys::Delete) {if (Caret < Line.Len()) Line.RemoveAt(Caret);}
	else return false;
	return true;
}
void SEICoopOverlay::Submit()
{
	if (auto* Fe = Frontend.Get()) Fe->Say(Line);
	CloseChat();
}
int64 SEICoopOverlay::Clock() const
{
	const int64 Now = OverlayNow();
	return Now - HeldMs - (HeldAt >= 0 ? Now - HeldAt : 0);
}
bool SEICoopOverlay::Covered() const
{
	const auto* Fe = Frontend.Get();
	UGameInstance* Instance = Fe ? Fe->GetGameInstance() : nullptr;
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	APlayerController* Controller = World ? Instance->GetFirstLocalPlayerController(World) : nullptr;
	const auto* Hud = Controller ? Cast<AEIHUD>(Controller->GetHUD()) : nullptr;
	// The original takes the chat and the quest notices off the screen under the journal and puts them back after.
	if (Hud && Hud->IsJournalOpen()) return true;
	// The same under the quest screen (Tab): the host's and a guest's (GitHub #191).
	const auto* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	if (Mode && Mode->IsObjectivesOpen()) return true;
	const auto* Guest = Cast<AEICoopSessionPlayerController>(Controller);
	const TSharedPtr<SEIZoneObjectives> GuestQuests = Guest ? Guest->GuestObjectives() : nullptr;
	return GuestQuests.IsValid() && GuestQuests->IsUp();
}
void SEICoopOverlay::Tick(const FGeometry&, const double, const float)
{
	const int64 Now = OverlayNow();
	if (Covered())
	{
		if (HeldAt < 0) HeldAt = Now;
		return;
	}
	if (HeldAt >= 0)
	{
		HeldMs += Now - HeldAt;
		HeldAt = -1;
	}
	Log.tick(Clock());
}
bool SEICoopOverlay::PlayersPlateAt(const FVector2D& Absolute) const
{
	const auto* Fe = Frontend.Get();
	if (!Fe || !Fe->InGame()) return false;
	// PlayerList._has_point: a click on the drawn list (a guest's screen only has Disconnect).
	const float X = float(Absolute.X) - CachedAbs.X, Y = float(Absolute.Y) - CachedAbs.Y;
	return ListBox.Z > 0 && X >= ListBox.X && Y >= ListBox.Y && X < ListBox.X + ListBox.Z && Y < ListBox.Y + ListBox.W;
}
void SEICoopOverlay::Press(const FString& Id)
{
	auto* Fe = Frontend.Get();
	if (!Fe) return;
	if (Id == TEXT("close")) {ClosePlayers();return;}
	if (Id == TEXT("leave")) {ClosePlayers();Fe->LeaveToMenu();return;}
	if (const UWorld* World = Fe->GetGameInstance()->GetWorld())
		if (auto* Session = UEICoopSessionSubsystem::Get(World))
		{
			FString Kind, Owner;
			if (!Id.Split(TEXT(":"), &Kind, &Owner)) return;
			const int64 Who = FCString::Atoi64(*Owner);
			if (Kind == TEXT("kick") || Kind == TEXT("ban")) AskRemoval(Who, Kind == TEXT("ban"));
			else
				for (int32 I = 0; I < 4; ++I)
					if (Kind == PermissionNames[I]) Session->TogglePermission(Who, 1 << I);
		}
}
bool SEICoopOverlay::ConfirmUp() const {return Confirm.IsValid() && Confirm->IsUp();}
bool SEICoopOverlay::AnswerConfirm(bool bYes)
{
	if (!ConfirmUp()) return false;
	Confirm->Answer(bYes);
	return true;
}
void SEICoopOverlay::AskRemoval(int64 Who, bool bBan)
{
	// players_panel.gd: a MessageBox titled Kick / Ban; the player leaves only on Yes.
	auto* Fe = Frontend.Get();
	UGameViewportClient* Viewport = Fe && Fe->GetGameInstance() ? Fe->GetGameInstance()->GetGameViewportClient() : nullptr;
	if (!Viewport || ConfirmUp()) return;
	FString Name;
	for (const FEICoopPlayerLine& P : Fe->Players())
		if (P.Owner == Who) Name = P.Name;
	if (Name.IsEmpty()) return;
	if (!Confirm.IsValid())
	{
		Confirm = SNew(SEIMessageBox);
		Confirm->SetTexture(Fe->SaveloadTexture());
	}
	if (!Confirm->GetParentWidget().IsValid()) Viewport->AddViewportWidgetContent(Confirm.ToSharedRef(), 901);
	ConfirmMessage = EIText::T(bBan ? TEXT("Remove %s from the game and refuse their return until you stop hosting?") : TEXT("Remove %s from the game?")).Replace(TEXT("%s"), *Name);
	TWeakObjectPtr<UEICoopFrontend> Weak(Fe);
	Confirm->Ask(EIText::T(bBan ? TEXT("Ban") : TEXT("Kick")), ConfirmMessage, false, [Weak, Who, bBan](bool bYes)
	{
		auto* F = Weak.Get();
		if (!bYes || !F || !F->GetGameInstance()) return;
		bool bPresent = false;
		for (const FEICoopPlayerLine& P : F->Players()) bPresent |= P.Owner == Who;
		if (const UWorld* World = F->GetGameInstance()->GetWorld())
			if (auto* Session = UEICoopSessionSubsystem::Get(World))
				if (bPresent) Session->KickPlayer(Who, bBan);
	});
}
bool SEICoopOverlay::PressTarget(const FString& Id)
{
	if (!Targets.Contains(Id)) return false;
	Press(Id);
	return true;
}
FReply SEICoopOverlay::OnMouseButtonDown(const FGeometry&, const FPointerEvent& E)
{
	if (!bPlayers) return FReply::Unhandled();
	if (ConfirmUp()) return FReply::Handled();
	const FVector2D P = E.GetScreenSpacePosition();
	const float X = (float(P.X) - CachedAbs.X - CachedX) / CachedK, Y = (float(P.Y) - CachedAbs.Y - CachedY) / CachedK;
	for (const auto& T : Targets)
		if (X >= T.Value.X && Y >= T.Value.Y && X < T.Value.X + T.Value.Z && Y < T.Value.Y + T.Value.W) {Press(T.Key);break;}
	return FReply::Handled();
}
FReply SEICoopOverlay::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	const FKey Key = E.GetKey();
	if (bPlayers) {if (ConfirmUp()) return FReply::Unhandled();if (Key == EKeys::Escape) ClosePlayers();return FReply::Handled();}
	if (!bChat) return FReply::Unhandled();
	if (Key == EKeys::Escape) CloseChat();
	else if (Key == EKeys::Enter) Submit();
	else EditKey(Key);
	return FReply::Handled();
}
FReply SEICoopOverlay::OnKeyChar(const FGeometry&, const FCharacterEvent& E)
{
	if (bChat) TypeText(FString::Chr(E.GetCharacter()));
	return FReply::Handled();
}
int32 SEICoopOverlay::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	auto* Fe = Frontend.Get();
	if (!Fe || !Fe->InGame()) return Layer;
	const float Scale = G.Scale;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FVector2f Size = G.GetLocalSize() * Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	CachedAbs = Abs;CachedK = F.k;CachedX = F.ox;CachedY = F.oy;
	auto Px = [&](float X, float Y, float W, float H) {return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale));};
	const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(F.k));
	const int32 Font0 = ei::camp::fontPx(0, F.k), Font1 = ei::camp::fontPx(1, F.k), Font2 = ei::camp::fontPx(2, F.k);
	auto Label = [&](float X, float Y, const FString& S, int32 Font, const FLinearColor& Col, int32 Lr)
	{
		if (S.IsEmpty()) return;
		const float W = OverlayWidth(S, Font), H = EIUIFont::LineHeight(Font) * 2.0f;
		const FSlateFontInfo Info = EIUIFont::Info(Font);
		FSlateDrawElement::MakeText(Out, Layer + Lr, Px(X + Shadow, Y + Shadow, W + 8, H), S, Info, ESlateDrawEffect::None, EIUIFont::ShadowColor);
		FSlateDrawElement::MakeText(Out, Layer + Lr + 1, Px(X, Y, W + 8, H), S, Info, ESlateDrawEffect::None, Col);
		return;
	};
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	UGameInstance* Instance = Fe->GetGameInstance();
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	APlayerController* Controller = World ? Instance->GetFirstLocalPlayerController(World) : nullptr;
	const auto* Hud = Controller ? Cast<AEIHUD>(Controller->GetHUD()) : nullptr;
	Drawn = 0;
	if ((Hud && Hud->IsGuideUp()) || Covered())
	{
		Names = 0;
		Targets.Reset();
		ListBox = FVector4f(0, 0, 0, 0);
		return Layer;
	}
	const float ChatTop = Hud ? FMath::Max(F.y(30), Hud->FieldLogBottom(Size.X, Size.Y) + 8.0f * F.k) : F.y(30);
	FitTo(FVector2D(Size));  // the next rows wrap for this view
	// Keep chat below the open field log and beside the unit panel.
	const auto& Lines = Log.lines();
	for (int32 I = 0; I < int32(Lines.size()); ++I)
	{
		const auto& L = Lines[size_t(I)];
		const FString Full = UTF8_TO_TCHAR(L.text.c_str());
		const FString Head = Full.Left(int32(L.head)), Rest = Full.Mid(int32(L.head));
		const float X = ei::netmenu::chatLeft(float(Size.X), float(Size.Y)), Y = ChatTop + 16.0f * I * F.k;
		const auto Code = L.colour;
		const FLinearColor C(float((Code & 1) != 0), float((Code & 2) != 0), float((Code & 4) != 0));
		Label(X, Y, Head, Font1, C, 1);
		Label(X + OverlayWidth(Head, Font1), Y, Rest, Font1, FLinearColor::White, 1);
		++Drawn;
	}
	// Player names above the heroes (option coop_player_names).
	Names = 0;
	// PlayerNames.active: not in a village, and under the screens that cover the field.
	const auto* NameCamp = World ? UEICampSubsystem::Get(World) : nullptr;
	const auto* NameTalk = World ? UEIBriefingSubsystem::Get(World) : nullptr;
	const auto* GuestSide = Cast<AEICoopSessionPlayerController>(Controller);
	const auto* HostSide = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	const bool bCovered = UEIBriefingSubsystem::IsVillage(World) || (NameCamp && NameCamp->IsOpen()) || (NameTalk && NameTalk->IsActive())
		|| (GuestSide && GuestSide->GuestTravelMap() && GuestSide->GuestTravelMap()->IsOpen()) || (HostSide && HostSide->TravelMap && HostSide->TravelMap->IsOpen());
	if (Controller && !bCovered && EIOptions::Get("coop_player_names") != 0)
		if (const auto* Session = UEICoopSessionSubsystem::Get(World))
			for (const auto& Hero : Session->HeroTags(Controller))
			{
				FVector2D At;
				if (!Controller->ProjectWorldLocationToScreen(Hero.Location, At, true)) continue;
				const int32 NameFont = FMath::Clamp(Font1, 11, 22);
				const float W = OverlayWidth(Hero.Name, NameFont);
				const float LineHeight = EIUIFont::LineHeight(NameFont), Lift = 3.0f * F.k;
				const float X = float(At.X) - W * 0.5f, Y = float(At.Y) - LineHeight - Lift;
				if (X + W < 0 || X > Size.X || Y < 0 || Y > Size.Y) continue;
				Label(X, Y, Hero.Name, NameFont, SeatColour(Hero.Seat), 1);
				EICoopMenuDriver::PaintedHeroTag(Controller, Hero.Name, FVector2D(X + W * 0.5f, Y + LineHeight), Lift);
				++Names;
			}
	auto Sprite = [&](const FVector4f& R, int32 Lr)
	{
		if (!SaveloadBrush.GetResourceObject()) return;
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(SaveloadBrush);
		const float* Uv = OverlayPlateUv;
		const float X[4] = {R.X, R.X + R.Z, R.X + R.Z, R.X}, Y[4] = {R.Y, R.Y, R.Y + R.W, R.Y + R.W};
		const float U[4] = {Uv[0], Uv[2], Uv[2], Uv[0]}, V[4] = {Uv[1], Uv[1], Uv[3], Uv[3]};
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(X[I]), Abs.Y + F.y(Y[I])), FVector2f(U[I] / 256.0f, 1.0f - V[I] / 256.0f), FColor::White));
		FSlateDrawElement::MakeCustomVerts(Out, Layer + Lr, Handle, Verts, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
	};
	auto Plate = [&](const FVector4f& R, const FString& S, const FLinearColor& Col, int32 Lr)
	{
		Sprite(R, Lr);
		const int32 Font = OverlayWidth(S, Font1) <= (R.Z - 6) * F.k ? Font1 : Font0;
		Label(F.x(R.X) + (R.Z * F.k - OverlayWidth(S, Font)) * 0.5f, F.y(R.Y) + (R.W * F.k - EIUIFont::LineHeight(Font)) * 0.5f, S, Font, Col, Lr + 1);
	};
	// The line being typed (ChatLine).
	if (bChat)
	{
		const float Y = F.y(490);
		FSlateDrawElement::MakeBox(Out, Layer + 3, Px(F.x(10), Y, 780 * F.k, 22 * F.k), White, ESlateDrawEffect::None, FLinearColor(0, 0, 0, 0.6f));
		const bool bCaret = FMath::Fmod(FPlatformTime::Seconds(), 1.0) < 0.5;
		const int32 At = FMath::Clamp(Caret, 0, Line.Len());
		Label(F.x(14), Y + 2 * F.k, EIText::T(TEXT("Say:")) + TEXT(" ") + Line.Left(At) + (bCaret ? TEXT("|") : TEXT("")) + Line.Mid(At), Font1, FLinearColor::White, 4);
	}
	// PlayerList: one line per player under the minimap, right-aligned at x 795,
	// from y 170: the name in the player's colour, the ping, the status.
	Targets.Reset();
	ListBox = FVector4f(0, 0, 0, 0);
	// Not over the full-window camp and swap screens (PlayerList._process).
	const UEICampSubsystem* ListCamp = World ? UEICampSubsystem::Get(World) : nullptr;
	if (EIOptions::Get("show_player_status") != 0 && !(ListCamp && ListCamp->IsOpen()))
	{
		const TArray<FEICoopPlayerLine> Listed = Fe->Players();
		const float Right = Size.X - 5.0f * F.k;
		float Y = 186.0f * F.k;  // Below the HUD's money line (Godot's list starts at 170).
		float Left = Right;
		const float Top = Y;
		const float RowPx = EIUIFont::LineHeight(Font0) + 1;
		for (const FEICoopPlayerLine& P : Listed)
		{
			const int32 Ping = P.Owner == 0 || !World ? -1 : EIPlayerSwap::PingOf(World, P.Owner);
			// NetStatus: the host's state for each player (Trading, Enters, Connection
			// problems ...); no ping while connecting.
			const bool bStates = World && EIPlayerSwap::Session(World);
			const ei::netstatus::State St = bStates ? EIPlayerSwap::StateOf(World, P.Owner) : ei::netstatus::State::Zone;
			const FString State = bStates ? EIPlayerSwap::StateText(World, St) : EILmp::PlaceLine(Frontend.Get(), EIText::T(TEXT("In zone")));
			const FString Tail = (Ping >= 0 && St != ei::netstatus::State::Connect ? FString::Printf(TEXT(" %d ms"), Ping) : FString()) + TEXT("  ") + State;
			const float NameW = OverlayWidth(P.Name, Font0), TailW = OverlayWidth(Tail, Font0);
			Label(Right - TailW - NameW, Y, P.Name, Font0, SeatColour(P.Seat), 1);
			Label(Right - TailW, Y, Tail, Font0, FLinearColor(FColor(0xe4, 0xd7, 0xa7)), 1);
			Left = FMath::Min(Left, Right - TailW - NameW);
			Y += RowPx;
		}
		ListBox = FVector4f(Left, Top, Right - Left, Y - Top);
	}
	if (bPlayers)
	{
		const TArray<FEICoopPlayerLine> Rows = Fe->Players();
		const float X0 = 60, W0 = 680, RowH = 26;
		const float Height = 90 + RowH * Rows.Num();
		const float Top = 300 - Height * 0.5f;
		FSlateDrawElement::MakeBox(Out, Layer + 6, Px(F.x(X0), F.y(Top), W0 * F.k, Height * F.k), White, ESlateDrawEffect::None, FLinearColor(0, 0, 0, 0.82f));
		if (SaveloadBrush.GetResourceObject())
		{
			const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(SaveloadBrush);
			for (const ei::talk::Quad& Q : ei::talk::frameQuads({X0 - 5.0f, Top - 5.0f, W0 + 10.0f, Height + 10.0f}))
			{
				TArray<FSlateVertex> V;
				for (int32 I = 0; I < 4; ++I)
					V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(Q.x[I]), Abs.Y + F.y(Q.y[I])), FVector2f(Q.u[I] / 256.0f, 1.0f - Q.v[I] / 256.0f), FColor::White));
				FSlateDrawElement::MakeCustomVerts(Out, Layer + 7, Handle, V, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
			}
		}
		const FString Title = EIText::T(TEXT("Players"));
		Label(F.x(X0) + (W0 * F.k - OverlayWidth(Title, Font2)) * 0.5f, F.y(Top + 8), Title, Font2, FLinearColor(FColor(0xff, 0xb3, 0x31)), 8);
		auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
		float Y = Top + 44;
		for (const FEICoopPlayerLine& P : Rows)
		{
			Label(F.x(X0 + 12), F.y(Y + 2), P.Name, Font1, SeatColour(P.Seat), 8);
			const int32 Ping = World ? EIPlayerSwap::PingOf(World, P.Owner) : -1;
			Label(F.x(X0 + 174), F.y(Y + 3), P.Owner == 0 ? EIText::T(TEXT("host")) : Ping >= 0 ? FString::Printf(TEXT("%d ms"), Ping) : FString(), Font0, FLinearColor(FColor(0xa0, 0xa0, 0xa0)), 8);
			if (P.Owner != 0 && Fe->IsHosting())
			{
				const int32 Mask = Session ? Session->PermissionMask(P.Owner) : 0;
				for (int32 I = 0; I < 4; ++I)
				{
					const FVector4f R(X0 + 246 + I * 68, Y + 1, 64, 20);
					Targets.Add(FString::Printf(TEXT("%s:%lld"), PermissionNames[I], P.Owner), R);
					Plate(R, EIText::T(PermissionLabels[I]), (Mask >> I) & 1 ? FLinearColor(FColor(0x9c, 0xd8, 0x7a)) : FLinearColor(FColor(0xa0, 0xa0, 0xa0)), 8);
				}
				const FVector4f Kick(X0 + W0 - 10 - 64 * 2 - 6, Y + 1, 64, 20), Ban(X0 + W0 - 10 - 64, Y + 1, 64, 20);
				Targets.Add(FString::Printf(TEXT("kick:%lld"), P.Owner), Kick);
				Targets.Add(FString::Printf(TEXT("ban:%lld"), P.Owner), Ban);
				Plate(Kick, EIText::T(TEXT("Kick")), FLinearColor(FColor(0xe4, 0xd7, 0xa7)), 8);
				Plate(Ban, EIText::T(TEXT("Ban")), FLinearColor(FColor(0xe4, 0xd7, 0xa7)), 8);
			}
			Y += RowH;
		}
		if (!Fe->IsHosting())
		{
			const FVector4f Leave(X0 + 12, Y + 8, 110, 20);
			Targets.Add(TEXT("leave"), Leave);
			Plate(Leave, EIText::T(TEXT("Disconnect")), FLinearColor(FColor(0xe4, 0xd7, 0xa7)), 8);
		}
		const FVector4f Close(X0 + (W0 - 90) * 0.5f, Y + 8, 90, 20);
		Targets.Add(TEXT("close"), Close);
		Plate(Close, EIText::T(TEXT("Close")), FLinearColor(FColor(0xe4, 0xd7, 0xa7)), 8);
	}
	return Layer + 12;
}
