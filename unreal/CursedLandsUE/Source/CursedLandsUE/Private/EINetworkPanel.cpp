// The Multiplayer screen (ui/network_panel.gd, ui/internet_panel.gd).
#include "EINetworkPanel.h"
#include "EIPlayGameState.h"
#include "EICamp.h"
#include "EIFormats_arena_ui.h"
#include "Engine/GameInstance.h"
#include "EICoopGuest.h"
#include "EIPlayGameMode.h"
#include "EIPortraits.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "EIArenaOnline.h"
#include "EIArenaText.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "EICoopFrontend.h"
#include "EICoopNetServices.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_camp.h"
#include "EIFormats_talk.h"
#include "EIOptions.h"
#include "EIMenuGameMode.h"
#include "EIMessageBox.h"
#include "EIStoneButton.h"
#include "EISaveScreens.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

using ei::netmenu::Page;
namespace
{
const FLinearColor NetText(FColor(0xe4, 0xd7, 0xa7)), NetGrey(FColor(0xa0, 0xa0, 0xa0)), NetOrange(FColor(0xff, 0xb3, 0x31)),
	NetYellow(FColor(0xee, 0xe3, 0x31)), NetGreen(FColor(0x9c, 0xd8, 0x7a));
const FLinearColor NetPanelFill(0, 0, 0, float(0xa0) / 255.0f);
const FColor NetBar(0xa0, 0x68, 0x00, 0xc8), NetHoverBar(0xa0, 0x68, 0x00, 0x60);
const FVector4f OkRect(213, 526, 74, 48), CancelRect(513, 526, 74, 48);
const float FullUv[4] = {0.0f, 0.0f, 256.0f, 256.0f};
constexpr int32 KitCellBase = AEIPortraits::KitSlotBase;  // its own range, not the wheel's or the wiki's
const FVector4f TopRect(100, 60, 600, 258), LowRect(100, 328, 600, 172), StatusRect(110, 4, 580, 48), HintRect(110, 94, 580, 50);
constexpr float Row0 = 150;
constexpr int32 BookRows = 5;
const float PlateUv[4] = {122, 108, 252, 127}, OkUvs[4] = {81, 2, 155, 50}, CancelUvs[4] = {160, 2, 234, 50};
const TCHAR* const PageNames[7] = {TEXT("modes"), TEXT("host_coop"), TEXT("join_coop"), TEXT("host_lmp"), TEXT("join_lmp"), TEXT("host_chess"), TEXT("join_chess")};
constexpr int32 ModePages = 6;

float NetWidth(const FString& S, int32 Px)
{
	const TSharedPtr<FSlateFontMeasure> M = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	return M.IsValid() ? float(M->Measure(S, EIUIFont::Info(Px)).X) : float(S.Len() * Px) * 0.5f;
}
TArray<FString> NetWrap(const FString& S, int32 Px, float Width)
{
	TArray<FString> Out, Paragraphs;
	S.ParseIntoArray(Paragraphs, TEXT("\n"), false);
	for (const FString& Paragraph : Paragraphs)
	{
		TArray<FString> Words;
		Paragraph.ParseIntoArray(Words, TEXT(" "), true);
		FString Line;
		for (const FString& Word : Words)
		{
			const FString T = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
			if (Line.IsEmpty() || NetWidth(T, Px) <= Width) Line = T;
			else {Out.Add(Line);Line = Word;}
		}
		Out.Add(Line);
	}
	return Out;
}
FString OnOff(bool bOn) {return EIText::T(bOn ? TEXT("On") : TEXT("Off"));}
// ArenaCommanders.choices: every character of this mode.
std::vector<std::string> ChessCommanders(bool bLia)
{
	std::vector<std::string> All{"hero"};
	for (const char* Who : {"merc1", "merc2", "merc3", "merc4", "merc5", "merc6", "merc7", "merc8", "merc9", "nalo"}) All.push_back(Who);
	if (bLia) for (const char* Who : {"lia_hero", "lia_merc2", "lia_merc8", "lia_merc10", "lia_merc7"}) All.push_back(Who);
	return All;
}
const TCHAR* const ScaleChoices[4] = {TEXT("Off"), TEXT("Light"), TEXT("Normal"), TEXT("Strong")};
const TCHAR* const XpChoices[3] = {TEXT("Original"), TEXT("Full for everyone"), TEXT("Full for main hero")};

// The paint context of one screen: 800x600 units fitted to the window.
struct FNetDraw
{
	const FGeometry& G;
	FSlateWindowElementList& Out;
	ei::talk::Frame F;
	float Scale;
	FVector2f Abs;
	int32 Layer;
	float Sh;
	FPaintGeometry Px(float X, float Y, float W, float H) const
	{
		return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale));
	}
	FPaintGeometry At(float X, float Y, float W, float H) const {return Px(F.x(X), F.y(Y), W * F.k, H * F.k);}
	// UiScale.font_px: rounded (the camp's own sizes truncate).
	int32 FontPx(int32 I) const {static const float Em[3] = {0.01733f, 0.01867f, 0.024f}; return FMath::Max(6, FMath::RoundToInt(800.0f * F.k * Em[FMath::Clamp(I, 0, 2)]));}
	float LineH(int32 I) const {return EIUIFont::LineHeight(FontPx(I)) / F.k;}
	void Fill(const FVector4f& R, const FColor& C, int32 L = 2) const
	{
		FSlateDrawElement::MakeBox(Out, Layer + L, At(R.X, R.Y, R.Z, R.W), FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, FLinearColor(C));
	}
	void Line(float X0, float Y0, float X1, float Y1, const FLinearColor& C) const
	{
		FSlateDrawElement::MakeBox(Out, Layer + 2, At(X0, Y0, FMath::Max(X1 - X0, 1.0f / F.k), FMath::Max(Y1 - Y0, 1.0f / F.k)), FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, C);
	}
	void Sprite(const FSlateBrush& Brush, const FVector4f& R, const float* Uv, const FColor& Tint, int32 L = 3) const
	{
		if (!Brush.GetResourceObject()) return;
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
		const float X[4] = {R.X, R.X + R.Z, R.X + R.Z, R.X}, Y[4] = {R.Y, R.Y, R.Y + R.W, R.Y + R.W};
		const float U[4] = {Uv[0], Uv[2], Uv[2], Uv[0]}, V[4] = {Uv[1], Uv[1], Uv[3], Uv[3]};
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(X[I]), Abs.Y + F.y(Y[I])), FVector2f(U[I] / 256.0f, 1.0f - V[I] / 256.0f), Tint));
		FSlateDrawElement::MakeCustomVerts(Out, Layer + L, Handle, Verts, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
	}
	// NetworkPanel._arrow: the scroll bar's arrow, turned a quarter, as a choice's step button.
	void Arrow(const FSlateBrush& Brush, float Cx, float Cy, bool bLeft, const FColor& Tint, int32 L = 3) const
	{
		if (!Brush.GetResourceObject()) return;
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
		// The corners of a 10 x 12 sprite about its centre, rotated by 90 degrees: (x, y) -> (-y, x).
		const float X[4] = {Cx + 6, Cx + 6, Cx - 6, Cx - 6}, Y[4] = {Cy - 5, Cy + 5, Cy + 5, Cy - 5};
		const float V0 = bLeft ? 128.0f : 176.0f, V1 = bLeft ? 176.0f : 128.0f;
		const float U[4] = {40.0f, 80.0f, 80.0f, 40.0f}, V[4] = {V0, V0, V1, V1};
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(X[I]), Abs.Y + F.y(Y[I])), FVector2f(U[I] / 256.0f, 1.0f - V[I] / 256.0f), Tint));
		FSlateDrawElement::MakeCustomVerts(Out, Layer + L, Handle, Verts, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
	}
	// The scroll bar's down arrow, unturned: a dropdown's mark.
	void DownArrow(const FSlateBrush& Brush, float Cx, float Cy, const FColor& Tint, int32 L = 3) const
	{
		if (!Brush.GetResourceObject()) return;
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
		const float X[4] = {Cx - 5, Cx + 5, Cx + 5, Cx - 5}, Y[4] = {Cy - 6, Cy - 6, Cy + 6, Cy + 6};
		const float U[4] = {40.0f, 80.0f, 80.0f, 40.0f}, V[4] = {128.0f, 128.0f, 176.0f, 176.0f};
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(X[I]), Abs.Y + F.y(Y[I])), FVector2f(U[I] / 256.0f, 1.0f - V[I] / 256.0f), Tint));
		FSlateDrawElement::MakeCustomVerts(Out, Layer + L, Handle, Verts, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
	}
	void Panel(const FVector4f& R, const FSlateBrush& Saveload) const
	{
		Fill(R, NetPanelFill.ToFColor(true), 1);
		FSlateDrawElement::MakeBox(Out, Layer + 1, At(R.X, R.Y, R.Z, R.W), FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, NetPanelFill);
		Frame(FVector4f(R.X - 5.0f, R.Y - 5.0f, R.Z + 10.0f, R.W + 10.0f), Saveload);
	}
	// Interface800.frame: the carved 5-unit frame round Outer.
	void Frame(const FVector4f& R, const FSlateBrush& Saveload) const
	{
		if (!Saveload.GetResourceObject()) return;
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Saveload);
		for (const ei::talk::Quad& Q : ei::talk::frameQuads({R.X, R.Y, R.Z, R.W}))
		{
			TArray<FSlateVertex> V;
			for (int32 I = 0; I < 4; ++I)
				V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(Q.x[I]), Abs.Y + F.y(Q.y[I])), FVector2f(Q.u[I] / 256.0f, 1.0f - Q.v[I] / 256.0f), FColor::White));
			FSlateDrawElement::MakeCustomVerts(Out, Layer + 2, Handle, V, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
		}
	}
	// Interface800.text: one line with its shadow; 0 left, 1 centre, 2 right.
	void Text(const FVector4f& R, const FString& S, int32 FontI, const FLinearColor& Col, int32 Align = 0, bool bClipFront = false, float VCentre = -1) const
	{
		if (S.IsEmpty()) return;
		const int32 Font = FontPx(FontI);
		FString T = S;
		const float Wpx = R.Z * F.k;
		if (NetWidth(T, Font) > Wpx)
		{
			if (bClipFront) while (T.Len() > 1 && NetWidth(T, Font) > Wpx) T.RightChopInline(1);
			else
			{
				while (T.Len() > 1 && NetWidth(T + TEXT("…"), Font) > Wpx) T.LeftChopInline(1);
				T += TEXT("…");
			}
		}
		const float Tw = NetWidth(T, Font);
		const float X0 = Align == 1 ? F.x(R.X) + (Wpx - Tw) * 0.5f : Align == 2 ? F.x(R.X) + Wpx - Tw : F.x(R.X);
		const float Lh = EIUIFont::LineHeight(Font);
		const float Y0 = VCentre >= 0 ? F.y(R.Y) + (R.W * F.k - Lh) * 0.5f : F.y(R.Y);
		const FSlateFontInfo Info = EIUIFont::Info(Font);
		FSlateDrawElement::MakeText(Out, Layer + 4, Px(X0 + Sh, Y0 + Sh, Tw + 8.0f, Lh * 2.0f), T, Info, ESlateDrawEffect::None, EIUIFont::ShadowColor);
		FSlateDrawElement::MakeText(Out, Layer + 5, Px(X0, Y0, Tw + 8.0f, Lh * 2.0f), T, Info, ESlateDrawEffect::None, Col);
	}
	void TextVc(const FVector4f& R, const FString& S, int32 FontI, const FLinearColor& Col, int32 Align = 0, bool bClipFront = false) const
	{
		Text(R, S, FontI, Col, Align, bClipFront, 1);
	}
	float Block(const FVector4f& R, const FString& S, int32 FontI, const FLinearColor& Col, int32 Lines = 99, int32 Align = 0) const
	{
		const TArray<FString> Rows = NetWrap(S, FontPx(FontI), R.Z * F.k);
		const float H = LineH(FontI);
		const int32 N = FMath::Min3(Rows.Num(), Lines, FMath::Max(0, FMath::FloorToInt(R.W / H)));
		for (int32 I = 0; I < N; ++I)
		{
			FString T = Rows[I];
			if (I == N - 1 && Rows.Num() > N) T += TEXT("…");
			Text(FVector4f(R.X, R.Y + H * I, R.Z, H), T, FontI, Col, Align);
		}
		return H * N;
	}
};
bool InRect(const FVector4f& R, const FVector2f& P) {return P.X >= R.X && P.Y >= R.Y && P.X < R.X + R.Z && P.Y < R.Y + R.W;}
}  // namespace

void SEINetworkPanel::Construct(const FArguments&)
{
	for (int32 Cell = 0; Cell < FaceSlots * 2; ++Cell) FaceMaterials[Cell].Bind(&FaceBrushes[Cell]);
	SetVisibility(EVisibility::Collapsed);
	Register();
}
bool SEINetworkPanel::PadActive() const
{
	// pad_active: not under a message box or the clan box, and not in View (the camp's own pad).
	return bUp && (CharMode == 1 || CharMode == 2 || CharMode == 3) && !CharBoxUp() && !bEditClan;
}
void SEINetworkPanel::PadTargets(TArray<FBox2D>& Out) const
{
	// pad_targets: the targets as last painted (the pointer's own hit rectangles), in the 800 x 600 frame.
	for (const FString& Id : TargetOrder)
		if (const FVector4f* R = Targets.Find(Id))
			Out.Add(IEIPadPanel::FrameRect(PadGeometry, R->X, R->Y, R->X + R->Z, R->Y + R->W));
}
bool SEINetworkPanel::PadPress(const FString& Action, bool bDown)
{
	// pad_press "pause": Y is the screen's OK (the selection, Next) through the pointer's own hit test.
	if (Action == TEXT("pause"))
	{
		if (bDown) PressTarget(TEXT("ok"));
		return true;
	}
	return false;
}
void SEINetworkPanel::Setup(UEICoopFrontend* InFrontend) {Frontend = InFrontend;}
void SEINetworkPanel::Refresh(UTexture2D* Saveload, UTexture2D* Scrollbar)
{
	SaveloadBrush.SetResourceObject(Saveload);
	ScrollbarBrush.SetResourceObject(Scrollbar);
}
void SEINetworkPanel::Open(TSharedPtr<FEIFrozenFrame> InFrame)
{
	Frame = InFrame;
	LoadCharSheets();
	if (auto* Fe = Frontend.Get()) Fe->ResolveHeroClass();
	bUp = true;
	SetVisibility(EVisibility::Visible);
	if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
}
void SEINetworkPanel::Close()
{
	HeldCreationTarget.Reset();
	ReleaseCharFigure();
	ReleaseCharScreens();
	// The game-instance panel survives travel and collapsed widgets no longer tick.
	BoardBrush.SetResourceObject(nullptr);
	BoardMaterial.Reset();
	if (const auto* Fe = Frontend.Get())
		if (AEIPortraits* Stage = AEIPortraits::Find(Fe->GetGameInstance()->GetWorld()))
			Stage->ReleaseBoard(TEXT("multiplayer"));
	CommitName();
	bUp = false;
	bInternet = false;
	SetVisibility(EVisibility::Collapsed);
}
void SEINetworkPanel::ShowPage(Page P)
{
	auto* Fe = Frontend.Get();
	if (!Fe) return;
	Fe->Page = P;
	// An earlier Autochess session's message goes with its page.
	if (auto* C = Chess(); C && !C->Active()) C->Status.Reset();
	Focus.Reset();
	Hover.Reset();
	BookSelected.Reset();
	Selected = -1;
	Targets.Reset();
	TargetOrder.Reset();
	if (P == Page::HostCoop || P == Page::JoinCoop) Fe->RefreshStartSaves();
	if (P == Page::Modes)
	{
		for (int32 I = Fe->bChessOnly ? int32(Page::HostChess) - 1 : 0; I < ModePages; ++I)
			if (ModeOff(Page(I + 1)).IsEmpty()) {Selected = I;break;}
	}
	else if (ei::netmenu::joinPage(P) && Fe->Address.TrimStartAndEnd().IsEmpty()) Focus = TEXT("addr");
	if (auto* Lan = Fe->Lan()) Lan->Scan(ei::netmenu::joinPage(P));
}
FString SEINetworkPanel::ModeOff(Page P) const
{
	// NetworkPanel._mode_off with LmpMode.unavailable_reason.
	const auto* Fe = Frontend.Get();
	return Fe ? Fe->ModeError(P) : FString();
}
FString SEINetworkPanel::ModeTitle(Page P) const
{
	switch (P)
	{
	case Page::HostCoop: return EIText::T(TEXT("Host co-op campaign"));
	case Page::JoinCoop: return EIText::T(TEXT("Join co-op campaign"));
	case Page::HostLmp: return EIText::T(TEXT("Host multiplayer game"));
	case Page::JoinLmp: return EIText::T(TEXT("Join multiplayer game"));
	case Page::HostChess: return EIText::T(TEXT("Host autochess"));
	case Page::JoinChess: return EIText::T(TEXT("Join autochess"));
	default: return EIText::T(TEXT("Multiplayer"));
	}
}
FString SEINetworkPanel::ModeDesc(Page P) const
{
	switch (P)
	{
	case Page::HostCoop: return EIText::T(TEXT("Play the story together from your save or a new game; friends join with their own hero."));
	case Page::JoinCoop: return EIText::T(TEXT("Join a friend's campaign; bring your hero from a single-player save."));
	case Page::HostLmp:
	{
		TArray<FString> Titles;
		if (const auto* L = Lmp()) for (const char* Base : ei::lmp::bases()) Titles.Add(L->BaseTitle(UTF8_TO_TCHAR(Base)));
		return EIText::T(TEXT("Pick a base (%s), take quests with network characters. No saving.")).Replace(TEXT("%s"), *FString::Join(Titles, TEXT(", ")));
	}
	case Page::JoinLmp: return EIText::T(TEXT("Join such a game with your network character."));
	case Page::HostChess: return EIText::T(TEXT("Create a tournament and share your address with friends."));
	case Page::JoinChess: return EIText::T(TEXT("Enter a friend's address and compete with your own army."));
	default: return FString();
	}
}
FString SEINetworkPanel::StatusLine() const
{
	const auto* Fe = Frontend.Get();
	if (!Fe) return FString();
	// arena_online_panel.gd _status_text: the Autochess session's message. Before, nothing drew it, so a refused join
	// left the page as it was (CL-673).
	const auto* C = ei::netmenu::chessPage(Fe->Page) ? Chess() : nullptr;
	FString Line = Fe->Status.IsEmpty() && C ? C->Status : Fe->Status;
	if (Fe->IsHosting() && !Fe->UpnpText.IsEmpty()) Line += (Line.IsEmpty() ? TEXT("") : TEXT("\n")) + Fe->UpnpText;
	return Line;
}
FString SEINetworkPanel::PageDesc() const
{
	const auto* Fe = Frontend.Get();
	switch (Fe ? Fe->Page : Page::Modes)
	{
	case Page::Modes: if (Fe->bChessOnly) return EIText::T(TEXT("Host or join a nine-player tournament. Computers fill empty seats.")); return EIText::T(Fe->CampaignOnly() ? TEXT("Play Lost in Astral together. Every player needs the expansion and the same remake version.") : TEXT("Choose what you want to play. Every player needs their own copy of Evil Islands."));
	case Page::HostCoop: return EIText::T(TEXT("You lead the story as %s; friends join with their own hero. Set guest permissions in Co-op settings.")).Replace(TEXT("%s"), TEXT("Zak"));
	case Page::JoinCoop: return EIText::T(TEXT("Join a friend's campaign: you play in the host's world with your own hero."));
	case Page::HostLmp: return EIText::T(TEXT("The original game's multiplayer: every player has a network character, quests are taken at the base and played in their own zone. There is no saving; characters keep what they earn."));
	case Page::JoinLmp: return EIText::T(TEXT("Join a friend's multiplayer game with your network character."));
	case Page::HostChess: case Page::JoinChess: return EIText::T(TEXT("Host or join a nine-player tournament. Computers fill empty seats."));
	default: return FString();
	}
}
TArray<SEINetworkPanel::FRow> SEINetworkPanel::Rows() const
{
	TArray<FRow> Out;
	const auto* Fe = Frontend.Get();
	if (!Fe) return Out;
	const bool bHosting = Fe->IsHosting(), bJoining = Fe->IsJoining();
	const bool bLocked = bHosting || bJoining;
	const FString PasswordLabel = EIText::T(TEXT("Password"));
	if (ei::netmenu::chessPage(Fe->Page))
	{
		// ArenaOnlinePanel._rows.
		const auto* C = Chess();
		const bool bBusy = ChessActive();
		Out.Add({TEXT("name"), TEXT("edit"), EIText::T(TEXT("Your name")), Fe->PlayerName, EIText::T(TEXT("Your name in the autochess tournament.")), !bBusy});
		Out.Add({TEXT("arena_mode"), TEXT("choice"), EIText::T(TEXT("Mode")), EIText::T(C && C->ArenaMode == 2 ? TEXT("LiA autochess") : TEXT("Autochess")), EIText::T(TEXT("Adds Lost in Astral creatures and characters. Requires both games installed.")), !bBusy && C && !C->AstralRoot.IsEmpty()});
		const std::vector<std::string> SkinIds = C ? ei::arena::ui::commanderSkins(ei::arena::validCommander(TCHAR_TO_UTF8(*C->Commander.Left(C->Commander.Find(TEXT(":")) < 0 ? C->Commander.Len() : C->Commander.Find(TEXT(":")))), C->ArenaMode == 2)) : std::vector<std::string>();
		Out.Add({TEXT("commander"), TEXT("choice"), EIText::T(TEXT("Choose your character")), C ? EIArenaText::Commander(ei::arena::validCommander(TCHAR_TO_UTF8(*C->Commander), C->ArenaMode == 2)) : FString(), EIText::T(TEXT("Your character represents you on the board. This choice does not change your army.")), !bBusy});
		if (SkinIds.size() > 1) Out.Add({TEXT("skin"), TEXT("choice"), EIArenaText::T(TEXT("Skin")), EIArenaText::Skin(ei::arena::validCommander(TCHAR_TO_UTF8(*C->Commander), C->ArenaMode == 2)), EIArenaText::T(TEXT("Choose an original story appearance. This only changes your character's look.")), !bBusy});
		if (Fe->Page == Page::JoinChess) Out.Add({TEXT("addr"), TEXT("edit"), EIText::T(TEXT("Host's address")), Fe->Address, EIText::T(TEXT("Enter the host's public address or a LAN/VPN address. Browser players need a secure WebSocket address.")), !bBusy});
		Out.Add({TEXT("password"), TEXT("edit"), PasswordLabel, Fe->Page == Page::HostChess ? Fe->HostPassword : Fe->JoinPassword, EIText::T(TEXT("Friends must type it to join; leave it empty for a game anyone can join.")), !bBusy});
		if (Fe->Page == Page::HostChess)
		{
			Out.Add({TEXT("port"), TEXT("edit"), EIText::T(TEXT("Port")), C ? C->PortText : FString(), EIText::T(TEXT("The host listens on this port. Include it in the join address.")), !bBusy});
			Out.Add({TEXT("upnp"), TEXT("switch"), EIText::T(TEXT("Open the port on the router")), OnOff(false), EIText::T(TEXT("This version asks routers for UDP ports only; forward this TCP port by hand.")), false});
			// Godot's WebSocket switch has no row here: this port's guests are its own native clients, so the row could only
			// be shown off and grey (removed, owner 2026-11-13).
		}
		return Out;
	}
	Out.Add({TEXT("name"), TEXT("edit"), EIText::T(TEXT("Your name")), Fe->PlayerName, EIText::T(TEXT("Your name in the co-op game.")), !bLocked});
	if (ei::netmenu::lmpPage(Fe->Page))
	{
		const bool bHostPage = Fe->Page == Page::HostLmp;
		const auto* L = Lmp();
		ei::lmp::Character Selection;
		const bool bHasCharacter = L && L->SelectedCharacter(Selection);
		const FString CharHint = EIText::T(bHasCharacter ? TEXT("Kept on this device; it keeps the experience, gold and things it earns.") : TEXT("None chosen yet: you would play a plain default hero. Create one: it is kept on this device and keeps what it earns."));
		if (bHostPage) Out.Add({TEXT("base"), TEXT("choice"), EIText::T(TEXT("Base")), L ? L->BaseTitle(L->BaseChoice) : FString(), EIText::T(TEXT("The base the game starts in; its giver offers the quests of its zones.")), !bLocked});
		Out.Add({TEXT("char"), TEXT("switch"), EIText::T(TEXT("Network character:")).TrimEnd().LeftChop(1), CharacterTitle(), CharHint, !bLocked});
		if (bHostPage)
		{
			Out.Add({TEXT("players"), TEXT("slider"), EIText::T(TEXT("Players")), FString::FromInt(Fe->MaxPlayers), EIText::T(TEXT("At most, you included.")), !bHosting});
			Out.Add({TEXT("password"), TEXT("edit"), PasswordLabel, Fe->HostPassword, EIText::T(TEXT("Friends must type it to join; leave it empty for a game anyone can join.")), !bHosting});
			Out.Add({TEXT("upnp"), TEXT("switch"), EIText::T(TEXT("Open the port on the router")), OnOff(EIOptions::Get("net_upnp") == 1), EIText::T(TEXT("Asks your router to let friends in from the internet (UPnP / NAT-PMP / PCP). Leave it on.")), !bHosting});
		}
		else
		{
			Out.Add({TEXT("addr"), TEXT("edit"), EIText::T(TEXT("Host's address")), Fe->Address, EIText::T(TEXT("The address your friend's screen shows: an IP address, IP:port, or [IPv6]:port. Without a port, %d is used.")).Replace(TEXT("%d"), *FString::FromInt(ei::netmenu::GamePort)), !bJoining});
			Out.Add({TEXT("password"), TEXT("edit"), PasswordLabel, Fe->JoinPassword, EIText::T(TEXT("Only if the host set one (the list shows “%s”); otherwise leave it empty.")).Replace(TEXT("%s"), *EIText::T(TEXT("Password required"))), !bJoining});
		}
		return Out;
	}
	if (Fe->Page == Page::HostCoop)
	{
		int32 Index = Fe->StartSlots.IndexOfByKey(Fe->StartSlot);
		const FString Title = Index > 0 && Fe->StartTitles.IsValidIndex(Index) ? Fe->StartTitles[Index] : EIText::T(TEXT("A new game (the beginning of the story)"));
		Out.Add({TEXT("start"), TEXT("choice"), EIText::T(TEXT("Start from")), Title, EIText::T(TEXT("Choose a new game or a save before hosting. Its saved mod rules apply to the whole lobby.")), !bLocked});
		Out.Add({TEXT("players"), TEXT("slider"), EIText::T(TEXT("Players")), FString::FromInt(Fe->MaxPlayers), EIText::T(TEXT("At most, you included.")), !bHosting});
		Out.Add({TEXT("password"), TEXT("edit"), PasswordLabel, Fe->HostPassword, EIText::T(TEXT("Friends must type it to join; leave it empty for a game anyone can join.")), !bHosting});
		Out.Add({TEXT("fullxp"), TEXT("choice"), EIText::T(TEXT("Co-op experience distribution")), EIText::T(XpChoices[FMath::Clamp(EIOptions::Get("coop_full_xp"), 0, 2)]),
			EIText::T(TEXT("Original: share kill and quest experience among player heroes, weighted by their experience; companions get none. Full for everyone: every hero and mercenary gets the whole reward. Full for main hero: each player hero gets the whole reward; their companions receive an equal party share.")), true});
		Out.Add({TEXT("scale"), TEXT("choice"), EIText::T(TEXT("Scale monsters to player count")), EIText::T(ScaleChoices[FMath::Clamp(EIOptions::Get("coop_scale"), 0, 3)]),
			EIText::T(TEXT("Monsters get more health and hit harder for each player beyond the first.")), true});
		Out.Add({TEXT("upnp"), TEXT("switch"), EIText::T(TEXT("Open the port on the router")), OnOff(EIOptions::Get("net_upnp") == 1),
			EIText::T(TEXT("Asks your router to let friends in from the internet (UPnP / NAT-PMP / PCP). Leave it on.")), !bHosting});
	}
	else if (Fe->Page == Page::JoinCoop)
	{
		Out.Add({TEXT("addr"), TEXT("edit"), EIText::T(TEXT("Host's address")), Fe->Address,
			EIText::T(TEXT("The address your friend's screen shows: an IP address, IP:port, or [IPv6]:port. Without a port, %d is used.")).Replace(TEXT("%d"), *FString::FromInt(ei::netmenu::GamePort)), !bJoining});
		Out.Add({TEXT("password"), TEXT("edit"), PasswordLabel, Fe->JoinPassword, EIText::T(TEXT("Only if the host set one (the list shows “%s”); otherwise leave it empty.")).Replace(TEXT("%s"), *EIText::T(TEXT("Password required"))), !bJoining});
		if (Fe->ChoosingHero())
		{
			// GH-316: the host's save holds heroes for its players; this guest says which is its own.
			Out.Add({TEXT("hero"), TEXT("choice"), EIText::T(TEXT("Your hero")), Fe->HeroTitleOf(Fe->HeroPick), Fe->HeroHint(), true});
			if (Fe->HeroPick == TEXT("new"))
				Out.Add({TEXT("class"), TEXT("choice"), EIText::T(TEXT("Class")), Fe->ClassTitle(Fe->HeroClass()),
					EIText::T(TEXT("A new hero of the class below, made for this game.")), true});
			return Out;
		}
		Out.Add({TEXT("bring"), TEXT("choice"), EIText::T(TEXT("Your hero")), Fe->BringTitle(), Fe->BringHint(), !bJoining});
		if (Fe->BringSlot.IsEmpty())
		{
			Out.Add({TEXT("class"), TEXT("choice"), EIText::T(TEXT("Class")), Fe->ClassTitle(Fe->HeroClass()),
				EIText::T(TEXT("A hero of the class below, made for this game; nothing is kept afterwards.")), !bJoining});
		}
	}
	return Out;
}
FString SEINetworkPanel::OkLabel() const
{
	const auto* Fe = Frontend.Get();
	if (!Fe) return FString();
	if (CharMode == 1) return EIText::T(TEXT("Choose"));
	if (CharMode == 2) return EIText::T(TEXT("Next"));
	switch (Fe->Page)
	{
	case Page::Modes: return Selected >= 0 ? EIText::T(TEXT("Choose")) : FString();
	case Page::HostCoop: case Page::HostLmp: return EIText::T(Fe->IsHosting() ? TEXT("Start the game") : TEXT("Start hosting"));
	case Page::HostChess: return EIText::T(ChessActive() ? TEXT("Start the game") : TEXT("Start hosting"));
	case Page::JoinChess:
	{
		const auto* C = Chess();
		if (!ChessActive()) return EIText::T(TEXT("Join"));
		if (C && !C->Admitted()) return EIText::T(TEXT("Connecting…"));
		return EIText::T(C && C->OwnReady() ? TEXT("Not ready") : TEXT("Ready"));
	}
	default: break;
	}
	if (Fe->ChoosingHero()) return EIText::T(TEXT("Choose"));
	if (Fe->IsJoining()) return EIText::T(Fe->Players().IsEmpty() ? TEXT("Connecting…") : TEXT("Waiting for the host…"));
	return EIText::T(TEXT("Join"));
}
bool SEINetworkPanel::OkEnabled() const
{
	const auto* Fe = Frontend.Get();
	if (!Fe) return false;
	if (CharMode == 1) return Lmp() && Lmp()->Characters().IsValidIndex(CharSelected);
	if (CharMode == 2) return !CharName.TrimStartAndEnd().IsEmpty() && ei::lmp::pointsLeft(Draft) == 0;
	if (Fe->Page == Page::Modes) return Selected >= 0 && ModeOff(Page(Selected + 1)).IsEmpty();
	if (Fe->Page == Page::HostChess) {const auto* C = Chess();return !C || !C->IsHost() || C->AllReady();}
	if (Fe->Page == Page::JoinChess) {const auto* C = Chess();return !ChessActive() || (C && C->Admitted());}
	if (ei::netmenu::hostPage(Fe->Page)) return true;
	if (Fe->ChoosingHero()) return !Fe->HeroPickTaken();
	return !Fe->IsJoining();
}
FString SEINetworkPanel::CancelLabel() const
{
	const auto* Fe = Frontend.Get();
	if (CharMode) return EIText::T(TEXT("Back"));
	if (Fe && ei::netmenu::chessPage(Fe->Page) && ChessActive()) return EIText::T(Chess()->IsHost() ? TEXT("Stop hosting") : TEXT("Disconnect"));
	if (Fe && Fe->IsHosting()) return EIText::T(TEXT("Stop hosting"));
	if (Fe && Fe->IsJoining()) return EIText::T(TEXT("Disconnect"));
	return EIText::T(TEXT("Back"));
}
TArray<ei::netmenu::Game> SEINetworkPanel::LanItems() const
{
	const auto* Fe = Frontend.Get();
	TArray<ei::netmenu::Game> All = Fe && Fe->Lan() ? Fe->Lan()->Games(SortColumn, bSortDescending) : TArray<ei::netmenu::Game>();
	// One discovery port for every mode; the page lists its own (LanDiscovery.modes).
	if (Fe) All.RemoveAll([Fe](const ei::netmenu::Game& G) {return G.mode != ei::netmenu::pageMode(Fe->Page) && (ei::netmenu::chessPage(Fe->Page) || G.mode == "autochess");});
	return All;
}

int32 SEINetworkPanel::OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	Targets.Reset();
	TargetOrder.Reset();
	const auto* Fe = Frontend.Get();
	if (!bUp || !Fe) return Layer;
	++Paints;
	PadGeometry = IEIPadPanel::DesktopGeometry(Args, G);
	const float Scale = G.Scale;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FVector2f Size = G.GetLocalSize() * Scale;
	CachedAbs = Abs;
	CachedSize = Size;
	CachedScale = Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	FNetDraw D{G, Out, F, Scale, Abs, Layer, FMath::Max(1.0f, FMath::RoundToFloat(F.k))};
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	// The frame under the screen, frozen and greyed; while the world behind it
	// is the bare lobby level and no frame was captured, plain black.
	if (Frame.IsValid() && Frame->Grey.IsValid())
	{
		auto& Brush = const_cast<FSlateBrush&>(GreyBrush);
		if (Brush.GetResourceObject() != Frame->Grey.Get()) Brush.SetResourceObject(Frame->Grey.Get());
		FSlateDrawElement::MakeBox(Out, Layer, D.Px(0, 0, Size.X, Size.Y), &GreyBrush);
	}
	else if (Fe && Fe->bChessOnly) FSlateDrawElement::MakeBox(Out, Layer, D.Px(0, 0, Size.X, Size.Y), White, ESlateDrawEffect::None, FLinearColor(FColor(0x22, 0x22, 0x22)));
	else FSlateDrawElement::MakeBox(Out, Layer, D.Px(0, 0, Size.X, Size.Y), White, ESlateDrawEffect::None, FLinearColor(0.02f, 0.02f, 0.025f, 1));
	// _board: under the panels, over the dimmed screen.
	if (BoardBrush.GetResourceObject())
		FSlateDrawElement::MakeBox(Out, Layer, D.Px(0, 0, Size.X, Size.Y), &BoardBrush, AEIPortraits::SlateEffect);
	auto Target = [&](const FString& Id, const FVector4f& R) {Targets.Add(Id, R);TargetOrder.Add(Id);};
	auto Plate = [&](const FString& Id, const FVector4f& R, const FString& Label, bool bOn = true)
	{
		Target(Id, R);
		D.Sprite(SaveloadBrush, R, PlateUv, bOn ? FColor::White : FColor(128, 128, 128));
		const FLinearColor Col = bOn ? (Hover == Id ? FLinearColor::White : NetText) : NetGrey;
		D.TextVc(R, Label, NetWidth(Label, D.FontPx(1)) <= (R.Z - 6) * F.k ? 1 : 0, Col, 1);
	};
	auto Edit = [&](const FVector4f& R, const FString& S, bool bFocus, bool bOn, const FString& Placeholder)
	{
		FSlateDrawElement::MakeBox(Out, Layer + 2, D.At(R.X, R.Y, R.Z, R.W), White, ESlateDrawEffect::None, FLinearColor(0, 0, 0, 0.55f));
		const FLinearColor Edge = bFocus ? FLinearColor(NetOrange.R, NetOrange.G, NetOrange.B, 0.8f) : FLinearColor(NetGrey.R, NetGrey.G, NetGrey.B, 0.45f);
		D.Line(R.X, R.Y, R.X + R.Z, R.Y, Edge);D.Line(R.X, R.Y + R.W, R.X + R.Z, R.Y + R.W, Edge);D.Line(R.X, R.Y, R.X, R.Y + R.W, Edge);D.Line(R.X + R.Z, R.Y, R.X + R.Z, R.Y + R.W, Edge);
		const FVector4f Tr(R.X + 4, R.Y, R.Z - 8, R.W);
		if (S.IsEmpty() && !bFocus) D.TextVc(Tr, Placeholder, 0, FLinearColor(NetGrey.R, NetGrey.G, NetGrey.B, 0.7f));
		else
		{
			const bool bCaret = bFocus && FMath::Fmod(FPlatformTime::Seconds() - CaretStart, 1.0) < 0.5;
			D.TextVc(Tr, bCaret ? S + TEXT("|") : S, 1, bOn ? FLinearColor::White : NetGrey, 0, true);
		}
	};
	if (const FString Line = StatusLine(); !Line.IsEmpty()) D.Block(StatusRect, Line, 0, NetText, 3);
	// The sprite sheet and Interface800.vbar, for the character screens and the Join and Internet lists (PAR-8c65a74).
	const auto Sheet = [&](const FSlateBrush& Brush, float X, float Y, float W, float H, float U0, float V0, float U1, float V1, const FColor& Tint = FColor::White, int32 L = 1)
	{
		const float Uv[4] = {U0, V0, U1, V1};
		D.Sprite(Brush, FVector4f(X, Y, W, H), Uv, Tint, L);
	};
	// Interface800.vbar: the track, the arrows and the thumb, when the list can scroll.
	const auto VBar = [&](const FVector4f& R, int32 Pos, int32 MaxPos, const FString& Id)
	{
		if (MaxPos <= 0) return;
		const float X2 = R.X + R.Z, Y1 = R.Y, Y2 = R.Y + R.W;
		Sheet(ScrollbarBrush, X2 - 8, Y1 + 4, 6, Y2 - Y1 - 8, 8, 4, 32, 252, FColor::White, 3);
		Sheet(ScrollbarBrush, X2 - 10, Y1, 10, 12, 40, 176, 80, 128, FColor::White, 3);
		Sheet(ScrollbarBrush, X2 - 10, Y2 - 12, 10, 12, 40, 128, 80, 176, FColor::White, 3);
		const float Ty = Y1 + 26.0f + float(Pos) * (R.W - 52.0f) / float(MaxPos);
		Sheet(ScrollbarBrush, X2 - 10, Ty - 14, 10, 28, 40, 8, 80, 120, FColor::White, 3);
		Target(Id + TEXT(":up"), FVector4f(X2 - 10, Y1, 10, 12));
		Target(Id + TEXT(":down"), FVector4f(X2 - 10, Y2 - 12, 10, 12));
	};
	if (CharMode)
	{
#include "EINetworkCharPaint.inl"
	}
	else if (bInternet)
	{
		// ui/internet_panel.gd.
		const FVector4f List(110, 206, 580, 168);
		const auto* Dir = Fe->Directory();
		D.Panel(FVector4f(90, 50, 620, 470), SaveloadBrush);
		D.Text(FVector4f(110, 65, 580, 26), EIText::T(TEXT("Internet games")), 2, NetOrange, 1);
		D.Text(FVector4f(110, 98, 580, 20), EIText::T(TEXT("Game directory URL")), 1, NetText);
		Target(TEXT("url"), FVector4f(110, 121, 490, 24));
		Edit(FVector4f(110, 121, 490, 24), Fe->DirectoryUrl, Focus == TEXT("url"), true, FString());
		Plate(TEXT("paste_url"), FVector4f(612, 121, 78, 24), EIText::T(TEXT("Paste")));
		D.Text(FVector4f(110, 151, 440, 38), EIText::T(TEXT("Choose a directory run by your community.")), 0, NetGrey);
		Plate(TEXT("refresh"), FVector4f(570, 151, 120, 24), EIText::T(TEXT("Refresh")));
		D.Text(FVector4f(110, 181, 580, 20), Dir ? Dir->StatusText() : FString(), 0, NetGrey);
		const TArray<ei::netmenu::Game> Games = Dir ? Dir->Listed() : TArray<ei::netmenu::Game>();
		const int32 Top = FMath::Clamp(InternetTop, 0, FMath::Max(0, Games.Num() - 7));
		InternetCount = Games.Num();
		InternetRect = FVector4f(List.X, List.Y, List.Z, 24 * 7);
		VBar(InternetRect, Top, Games.Num() - 7, TEXT("gamelist"));  // internet_panel.gd's scroll bar
		for (int32 I = 0; I < 7 && Top + I < Games.Num(); ++I)
		{
			const int32 N = Top + I;
			const auto& Game = Games[N];
			const FVector4f Rr(List.X, List.Y + 24 * I, List.Z - 14, 24);
			Target(FString::Printf(TEXT("game:%d"), N), Rr);
			if (N == InternetSelected) D.Fill(Rr, NetBar);
			const FLinearColor Col = ei::netmenu::canJoin(Game) ? NetText : NetGrey;
			const FString Name = UTF8_TO_TCHAR(Game.name.empty() ? Game.address.c_str() : Game.name.c_str());
			D.TextVc(FVector4f(Rr.X + 4, Rr.Y, 285, 24), Name, 1, Col);
			D.TextVc(FVector4f(402, Rr.Y, 65, 24), FString::Printf(TEXT("%d/%d"), Game.players, Game.max), 1, Col);
			D.TextVc(FVector4f(474, Rr.Y, 182, 24), GameIsland(Game), 0, Col);
			if (Game.pw) D.TextVc(FVector4f(660, Rr.Y, 16, 24), TEXT("*"), 1, Col);
		}
		if (ei::netmenu::hostPage(Fe->Page))
		{
			Target(TEXT("public"), FVector4f(110, 393, 580, 24));
			D.Text(FVector4f(110, 393, 440, 24), EIText::T(TEXT("List my hosted game publicly")), 1, NetText);
			D.Text(FVector4f(570, 393, 120, 24), OnOff(Fe->bDirectoryPublic), 1, NetOrange);
			D.Text(FVector4f(110, 425, 580, 20), EIText::T(TEXT("Public join address (blank: detect IP and port)")), 0, NetText);
			Target(TEXT("diraddress"), FVector4f(110, 448, 490, 24));
			Edit(FVector4f(110, 448, 490, 24), Fe->DirectoryAddress, Focus == TEXT("diraddress"), true, FString());
			Plate(TEXT("paste_address"), FVector4f(612, 448, 78, 24), EIText::T(TEXT("Paste")));
			D.Text(FVector4f(110, 480, 580, 22), EIText::T(TEXT("Your router must allow connections to the game's port.")), 0, NetGrey);
		}
		else
		{
			const ei::netmenu::Game* Sel = Games.IsValidIndex(InternetSelected) ? &Games[InternetSelected] : nullptr;
			if (Sel)
			{
				D.Text(FVector4f(110, 393, 580, 24), UTF8_TO_TCHAR(Sel->address.c_str()), 1, NetOrange);
				FString HintText = Sel->pw ? EIText::T(TEXT("Password required")) : FString();
				if (!ei::netmenu::canJoin(*Sel)) HintText = EIText::T(TEXT("This game uses another protocol."));
				D.Text(FVector4f(110, 425, 580, 24), HintText, 0, NetGrey);
			}
			Plate(TEXT("use"), FVector4f(110, 480, 160, 24), EIText::T(TEXT("Use address")), Sel && ei::netmenu::canJoin(*Sel));
		}
		Plate(TEXT("close"), FVector4f(570, 540, 120, 26), EIText::T(TEXT("Back")));
		return Layer + 8;
	}
	if (CharMode) {}
	else if (Fe->Page == Page::Modes && Fe->bChessOnly)
	{
		// ArenaOnlinePanel._draw_modes.
		D.Panel(FVector4f(100, 120, 600, 380), SaveloadBrush);
		D.Text(FVector4f(100, 142, 600, 28), EIText::T(TEXT("Online autochess")), 2, NetText, 1);
		D.Block(FVector4f(120, 180, 560, 56), PageDesc(), 1, NetGrey, 3, 1);
		for (int32 K = 0; K < 2; ++K)
		{
			const Page Pg = K == 0 ? Page::HostChess : Page::JoinChess;
			const FVector4f Rr(110, 258 + K * 90, 580, 76);
			const FString Off = ModeOff(Pg);
			Target(FString(TEXT("mode:")) + PageNames[int32(Pg)], Rr);
			if (int32(Pg) - 1 == Selected) D.Fill(Rr, NetBar);
			const FVector4f Pl(120, Rr.Y + 24, 190, 24);
			D.Sprite(SaveloadBrush, Pl, PlateUv, Off.IsEmpty() ? FColor::White : FColor(128, 128, 128));
			D.TextVc(Pl, ModeTitle(Pg), 1, Off.IsEmpty() ? NetText : NetGrey, 1);
			D.Block(FVector4f(326, Rr.Y + 12, 352, 60), Off.IsEmpty() ? ModeDesc(Pg) : Off, 1, Off.IsEmpty() ? NetText : NetGrey, 3);
		}
	}
	else if (Fe->Page == Page::Modes)
	{
		// _draw_modes: below the signpost board; online autochess has its own screen (Trials of the Allods).
		D.Panel(FVector4f(100, 120, 600, 380), SaveloadBrush);
		D.Text(FVector4f(100, 128, 600, 24), EIText::T(Fe->CampaignOnly() ? TEXT("Co-op campaign") : TEXT("Multiplayer")), 2, NetText, 1);
		D.Block(FVector4f(110, 152, 580, 32), PageDesc(), 0, NetGrey, 2, 1);
		float Y = 186;
		// Lost in Astral has a story campaign, but no original LMP base campaign.
		const bool bCampaignOnly = Fe->CampaignOnly();
		for (int32 Group = 0; Group < (bCampaignOnly ? 1 : 2); ++Group)
		{
			D.Text(FVector4f(110, Y, 580, 20), EIText::T(Group == 0 ? TEXT("Story campaign together") : TEXT("The original game's multiplayer")), 1, NetOrange);
			Y += 22;
			for (int32 K = 0; K < 2; ++K)
			{
				const Page P = Page(Group * 2 + K + 1);
				const int32 I = int32(P) - 1;
				const FVector4f R(110, Y, 580, 58);
				const FString Off = ModeOff(P);
				Target(FString(TEXT("mode:")) + PageNames[int32(P)], R);
				if (I == Selected) D.Fill(R, NetBar);
				const FVector4f Pl(120, R.Y + 29 - 10.5f, 190, 21);
				D.Sprite(SaveloadBrush, Pl, PlateUv, Off.IsEmpty() ? FColor::White : FColor(128, 128, 128));
				const FString Title = ModeTitle(P);
				D.TextVc(Pl, Title, NetWidth(Title, D.FontPx(1)) <= (Pl.Z - 12) * F.k ? 1 : 0, !Off.IsEmpty() ? NetGrey : (I == Selected ? FLinearColor::White : NetText), 1);
				// The description centred on the row.
				const int32 DescN = FMath::Min(NetWrap(ModeDesc(P), D.FontPx(0), 362.0f * F.k).Num(), Off.IsEmpty() ? 3 : 2);
				const int32 OffN = Off.IsEmpty() ? 0 : FMath::Min(NetWrap(Off, D.FontPx(0), 362.0f * F.k).Num(), 2);
				const float Dy = R.Y + 29.0f - float(DescN + OffN) * D.LineH(0) * 0.5f;
				const float Dh = D.Block(FVector4f(322, Dy, 362, 48.0f), ModeDesc(P), 0, Off.IsEmpty() ? NetText : NetGrey, Off.IsEmpty() ? 3 : 2);
				if (!Off.IsEmpty()) D.Block(FVector4f(322, Dy + Dh, 362, 32), Off, 0, NetOrange, 2);
				Y += 60;
			}
			Y += 8;
		}
	}
	else
	{
		D.Panel(TopRect, SaveloadBrush);
		D.Text(FVector4f(TopRect.X, 68, TopRect.Z, 24), ModeTitle(Fe->Page), 2, NetText, 1);
		const TArray<FRow> List = Rows();
		FString Desc = PageDesc();
		FLinearColor HintCol = NetGrey;
		for (int32 I = 0; I < List.Num(); ++I)
			if (Hover == TEXT("row:") + List[I].Id || (Hover.IsEmpty() && I == Selected)) {Desc = List[I].Hint;HintCol = NetText;}
		D.Block(HintRect, Desc, 0, HintCol, 3, 1);
		const float RowH = FMath::Min(24.0f, FMath::FloorToFloat((TopRect.Y + TopRect.W - Row0) / FMath::Max(1, List.Num())));
		for (int32 I = 0; I < List.Num(); ++I)
		{
			const FRow& R = List[I];
			const FVector4f Rr(110, Row0 + RowH * I, 580, RowH);
			const float M = (RowH - 18) * 0.5f;
			Target(TEXT("row:") + R.Id, Rr);
			if (I == Selected) D.Fill(Rr, NetBar);
			const FLinearColor Col = R.bOn ? NetText : NetGrey;
			D.TextVc(FVector4f(120, Rr.Y, 275, RowH), R.Label, 1, Col);
			if (R.Kind == TEXT("edit"))
			{
				const float W = R.Id == TEXT("addr") ? 208 : 285;
				const FString Ph = R.Id == TEXT("addr") ? EIText::T(TEXT("e.g. 192.168.1.20 or 203.0.113.7:27015")) : R.Id == TEXT("password") ? EIText::T(TEXT("none")) : FString();
				Edit(FVector4f(400, Rr.Y + M, W, 18), R.Value, Focus == R.Id && R.bOn, R.bOn, Ph);
				if (R.Id == TEXT("addr")) Plate(TEXT("paste"), FVector4f(613, Rr.Y + M, 74, 19), EIText::T(TEXT("Paste")), R.bOn);
			}
			else if (R.Kind == TEXT("choice") && DropShown(R.Id))
			{
				// More than three entries: a box with the value and a down arrow; a click opens the list.
				const FColor Tint = R.bOn ? FColor::White : FColor(115, 115, 115);
				const FVector4f Box(400, Rr.Y + M, 291, 18);
				Target(TEXT("drop:") + R.Id, FVector4f(400, Rr.Y, 291, RowH));
				D.Fill(Box, FColor(0, 0, 0, DropRow == R.Id ? 170 : 110));
				const FLinearColor Edge = Hover == TEXT("drop:") + R.Id || DropRow == R.Id ? NetText : NetGrey;
				D.Line(Box.X, Box.Y, Box.X + Box.Z, Box.Y + 1, Edge);
				D.Line(Box.X, Box.Y + Box.W - 1, Box.X + Box.Z, Box.Y + Box.W, Edge);
				D.Line(Box.X, Box.Y, Box.X + 1, Box.Y + Box.W, Edge);
				D.Line(Box.X + Box.Z - 1, Box.Y, Box.X + Box.Z, Box.Y + Box.W, Edge);
				if (ScrollbarBrush.GetResourceObject()) D.DownArrow(ScrollbarBrush, 681, Rr.Y + RowH * .5f, Tint);
				else D.TextVc(FVector4f(675, Rr.Y, 14, RowH), TEXT("v"), 1, FLinearColor(Tint), 1);
				D.TextVc(FVector4f(406, Rr.Y, 266, RowH), R.Value, 1, Col);
			}
			else if (R.Kind == TEXT("choice"))
			{
				const FColor Tint = R.bOn ? FColor::White : FColor(115, 115, 115);
				Target(TEXT("prev:") + R.Id, FVector4f(400, Rr.Y, 18, RowH));
				Target(TEXT("next:") + R.Id, FVector4f(673, Rr.Y, 18, RowH));
				if (ScrollbarBrush.GetResourceObject())
				{
					D.Arrow(ScrollbarBrush, 408, Rr.Y + RowH * .5f, true, Tint);
					D.Arrow(ScrollbarBrush, 682, Rr.Y + RowH * .5f, false, Tint);
				}
				else
				{
					D.TextVc(FVector4f(402, Rr.Y, 14, RowH), TEXT("<"), 1, FLinearColor(Tint), 1);
					D.TextVc(FVector4f(675, Rr.Y, 14, RowH), TEXT(">"), 1, FLinearColor(Tint), 1);
				}
				D.TextVc(FVector4f(418, Rr.Y, 254, RowH), R.Value, 1, Col, 1);
			}
			else if (R.Kind == TEXT("switch")) D.TextVc(FVector4f(400, Rr.Y, 285, RowH), R.Value, 1, Col);
			else if (R.Kind == TEXT("slider"))
			{
				if (R.bOn)
				{
					const FVector4f Bar(400, Rr.Y + RowH * 0.5f - 2, 180, 4);
					Target(TEXT("slider:players"), FVector4f(400, Rr.Y, 180, RowH));
					FSlateDrawElement::MakeBox(Out, Layer + 2, D.At(Bar.X, Bar.Y, Bar.Z, Bar.W), White, ESlateDrawEffect::None, FLinearColor(NetGrey.R, NetGrey.G, NetGrey.B, 0.45f));
					const float T = float(Fe->MaxPlayers - 1) / float(ei::netmenu::MaxPlayers - 1);
					FSlateDrawElement::MakeBox(Out, Layer + 3, D.At(Bar.X + T * (Bar.Z - 8), Rr.Y + RowH * 0.5f - 6, 8, 12), White, ESlateDrawEffect::None, NetOrange);
				}
				D.TextVc(FVector4f(R.bOn ? 590.f : 400.f, Rr.Y, 95, RowH), R.Value, 1, Col);
			}
		}
		D.Panel(LowRect, SaveloadBrush);
		const float X0 = LowRect.X + 10;
		const float LowEnd = LowRect.Y + LowRect.W;
		if (ei::netmenu::chessPage(Fe->Page) && ChessActive())
		{
			// ArenaOnlinePanel._draw_friends / _roster: nine seats, the empty ones computers.
			const auto* C = Chess();
			const float Rx = C->IsHost() ? 460.f : 110.f, Rw = C->IsHost() ? 230.f : 340.f;
			float Ry = LowRect.Y + 6;
			D.Text(FVector4f(Rx, Ry, Rw, 20), EIText::T(TEXT("Players: %d / %d")).Replace(TEXT("%d / %d"), *FString::Printf(TEXT("%d / %d"), C->Members().Num(), ei::arena::online::Seats)), 1, NetText);
			Ry += 20;
			for (int32 Seat = 0; Seat < ei::arena::online::Seats; ++Seat)
			{
				const auto* Member = C->Members().Find(Seat);
				D.Text(FVector4f(Rx + 4, Ry, Rw * 0.6f, 16), FString::Printf(TEXT("%d. "), Seat + 1) + (Member ? FString(UTF8_TO_TCHAR(Member->name.c_str())) : EIText::T(TEXT("Computer"))), 0, Member ? NetOrange : NetGrey);
				if (Member) D.Text(FVector4f(Rx + Rw * 0.6f, Ry, Rw * 0.4f, 16), EIText::T(Member->ready ? TEXT("Ready") : TEXT("Not ready")), 0, Member->ready ? NetGreen : NetGrey, 2);
				Ry += 15.5f;
			}
			const float X1 = C->IsHost() ? X0 : 470.f, W1 = C->IsHost() ? 340.f : 218.f;
			float Fy = LowRect.Y + 6;
			if (C->IsHost())
			{
				D.Text(FVector4f(X1, Fy, W1, 20), EIText::T(TEXT("Port: %d")).Replace(TEXT("%d"), *FString::FromInt(C->HostPort)) + TEXT(" (TCP)"), 1, NetText);
				Fy += 22;
				int32 ShareIndex = 0;
				for (const auto& A : Fe->ShareAddresses())
				{
					D.Text(FVector4f(X1, Fy + 2, 78, 18), A.Value, 0, NetGrey);
					D.Text(FVector4f(X1 + 80, Fy + 2, 196, 20), FString::Printf(TEXT("%s:%d"), *A.Key.Left(A.Key.Find(TEXT(":"), ESearchCase::IgnoreCase, ESearchDir::FromEnd)), C->HostPort), 1, NetYellow);
					// ArenaOnlinePanel._draw_friends: the same address, one press from the clipboard.
					Plate(FString::Printf(TEXT("copychess:%d"), ShareIndex++), FVector4f(390, Fy + 1, 60, 19), EIText::T(TEXT("Copy")));
					Fy += 22;
				}
			}
			else D.Block(FVector4f(X1, Fy, W1, 70), C->Admitted() ? EIText::T(TEXT("Connected to %s. Waiting for the host to start the game.")).Replace(TEXT("%s"), *Fe->Address) : EIText::T(TEXT("Connecting…")), 0, NetText, 4);
			// ArenaOnlinePanel._draw_friends: the router's advice under the addresses; this port's tournament is on TCP.
			if (C->IsHost()) D.Block(FVector4f(X1, Fy + 2, W1, LowEnd - Fy - 6), EIText::T(TEXT("Friends on your home network use the LAN address. For the internet, forward TCP port %d on your router to this device by hand (automatic router setup is off).")).Replace(TEXT("%d"), *FString::FromInt(C->HostPort)), 0, NetText, 6);
			else D.Block(FVector4f(X1, LowEnd - 44, W1, 40), EIText::T(TEXT("Wait for all human players to be ready. Empty seats become computers.")), 0, NetGrey, 3);
		}
		else if (Fe->Page == Page::HostChess)
		{
			// ArenaOnlinePanel._draw_friends before hosting: the tournament's own port, not the co-op default.
			const auto* C = Chess();
			const FString PortShown = C ? C->PortText : FString();
			D.Text(FVector4f(X0, LowRect.Y + 6, 340, 20), EIText::T(TEXT("Port: %d")).Replace(TEXT("%d"), *PortShown) + TEXT(" (TCP)"), 1, NetText);
			D.Block(FVector4f(X0, LowRect.Y + 32, 340, 128), EIText::T(TEXT("Press “Start hosting”. The addresses to give your friends appear here; they choose “%s” and type one of them.")).Replace(TEXT("%s"), *ModeTitle(Page::JoinChess)), 0, NetText, 7);
			D.Block(FVector4f(460, LowRect.Y + 10, 230, 148), EIText::T(TEXT("Wait for all human players to be ready. Empty seats become computers.")), 1, NetGrey, 7);
		}
		else if (ei::netmenu::hostPage(Fe->Page))
		{
			float Y = LowRect.Y + 6;
			const int32 Port = Fe->HostPort > 0 ? Fe->HostPort : ei::netmenu::GamePort;
			D.Text(FVector4f(X0, Y, 340, 20), EIText::T(TEXT("For your friends")), 1, NetOrange);
			D.Text(FVector4f(460, Y, 230, 20), EIText::T(TEXT("Port: %d")).Replace(TEXT("%d"), *FString::FromInt(Port)) + TEXT(" (UDP)"), 1, NetText);
			Y += 22;
			if (!Fe->IsHosting())
				D.Block(FVector4f(X0, Y, 340, 140), EIText::T(TEXT("Press “Start hosting”. The addresses to give your friends appear here; they choose “%s” and type one of them.")).Replace(TEXT("%s"), *ModeTitle(Page(int32(Fe->Page) + 1))), 0, NetText, 4);
			else
			{
				D.Text(FVector4f(X0, Y, 340, 18), EIText::T(TEXT("Give your friends one of these addresses:")), 0, NetGrey);
				Y += 18;
				const auto Share = Fe->ShareAddresses();
				if (Share.IsEmpty()) Y += D.Block(FVector4f(X0, Y, 340, 40), EIText::T(TEXT("No network address found. Check that this device is connected to a network.")), 0, NetOrange, 2);
				for (int32 I = 0; I < Share.Num(); ++I)
				{
					D.Text(FVector4f(X0, Y + 3, 78, 18), Share[I].Value, 0, NetGrey);
					D.Text(FVector4f(X0 + 80, Y + 2, 196, 20), Share[I].Key, 1, NetYellow);
					Plate(FString::Printf(TEXT("copy:%d"), I), FVector4f(X0 + 280, Y + 1, 60, 19), EIText::T(TEXT("Copy")));
					Y += 22;
				}
				const auto* Upnp = Fe->Upnp();
				const FString Router = Upnp ? Upnp->RouterText(Port) : FString();
				if (Y < LowEnd - 14) D.Block(FVector4f(X0, Y + 2, 340, LowEnd - Y - 6), Router, 0, Upnp && Upnp->Mapped() ? NetGreen : NetText, 5);
				const auto Players = Fe->Players();
				float Py = LowRect.Y + 28;
				D.Text(FVector4f(460, Py, 230, 20), EIText::T(TEXT("Players: %d / %d")).Replace(TEXT("%d / %d"), *FString::Printf(TEXT("%d / %d"), Players.Num(), Fe->MaxPlayers)), 1, NetText);
				Py += 22;
				for (const auto& P : Players)
				{
					if (Py > LowEnd - 20) break;
					D.Text(FVector4f(470, Py, 220, 20), P.Name, 1, NetOrange);
					Py += 20;
				}
				if (Players.Num() <= 1 && Py < LowEnd - 30)
					D.Block(FVector4f(460, Py + 2, 230, LowEnd - Py - 6), EIText::T(TEXT("Waiting for friends to join… You can also start alone; friends can join later.")), 0, NetGrey, 3);
			}
		}
		else
		{
			// The local network's games and the recent addresses in one list.
			float Y = LowRect.Y + 6;
			const float Bx = LowRect.X + 8, By = LowRect.Y + 28;
			const TArray<ei::netmenu::Game> Lan = LanItems();
			const float Cx[4] = {Bx + 4, Bx + 146, Bx + 188, Bx + 282}, Cw[4] = {140, 40, 92, 44};
			const FString Heads[4] = {EIText::T(TEXT("Name")), TEXT("#"), EIText::T(TEXT("Island")), EIText::T(TEXT("Ping"))};
			const int32 Aligns[4] = {0, 1, 0, 2};
			for (int32 I = 0; I < 4; ++I)
			{
				Target(FString::Printf(TEXT("sort:%d"), I), FVector4f(Cx[I], Y, Cw[I], 20));
				D.Text(FVector4f(Cx[I], Y, Cw[I], 20), Heads[I], 1, NetOrange, Aligns[I]);
			}
			D.Line(Bx, By - 3, Bx + 326, By - 3, FLinearColor(NetOrange.R, NetOrange.G, NetOrange.B, 0.6f));
			TArray<TPair<FString, const ei::netmenu::Game*>> Items;
			for (const auto& Game : Lan) Items.Add({FString(TEXT("lan:")) + UTF8_TO_TCHAR(Game.address.c_str()), &Game});
			for (const FString& A : Fe->Book)
			{
				bool bListed = false;
				for (const auto& Game : Lan) if (A == UTF8_TO_TCHAR(Game.address.c_str())) bListed = true;
				if (!bListed) Items.Add({TEXT("book:") + A, nullptr});
			}
			if (Items.IsEmpty()) D.Text(FVector4f(X0, By + 2, 330, 18), Fe->IsJoining() ? EIText::T(TEXT("none")) : EIText::T(TEXT("Looking for games on your network…")), 0, NetGrey);
			const int32 Top = FMath::Clamp(BookTop, 0, FMath::Max(0, Items.Num() - BookRows));
			BookCount = Items.Num();
			BookRect = FVector4f(Bx, By, 340, 22 * BookRows);
			VBar(BookRect, Top, Items.Num() - BookRows, TEXT("booklist"));  // network_panel.gd :861 vbar
			for (int32 K = 0; K < BookRows && Top + K < Items.Num(); ++K)
			{
				const auto& Item = Items[Top + K];
				const FVector4f Rr(Bx, By + 22 * K, 326, 22);
				Target(Item.Key, Rr);
				if (BookSelected == Item.Key) D.Fill(Rr, NetBar);
				else if (Hover == Item.Key && !Fe->IsJoining()) D.Fill(Rr, NetHoverBar);
				const FLinearColor Col = Fe->IsJoining() ? NetGrey : (Item.Value ? NetText : NetYellow);
				if (!Item.Value) D.TextVc(FVector4f(Rr.X + 4, Rr.Y, Rr.Z - 8, Rr.W), Item.Key.RightChop(5), 1, Col, 0, true);
				else
				{
					const auto& Game = *Item.Value;
					const FString Cells[4] = {UTF8_TO_TCHAR((Game.name.empty() ? Game.address : Game.name).c_str()), FString::Printf(TEXT("%d/%d"), Game.players, Game.max), GameIsland(Game), FString::FromInt(Game.ping)};
					for (int32 C = 0; C < 4; ++C) D.TextVc(FVector4f(Cx[C], Rr.Y, Cw[C], Rr.W), Cells[C], C == 0 ? 1 : 0, Col, Aligns[C]);
				}
			}
			Plate(TEXT("remove"), FVector4f(X0, LowEnd - 26, 110, 19), EIText::T(TEXT("Remove")), BookSelected.StartsWith(TEXT("book:")) && !Fe->IsJoining());
			const float Rx = 460;
			float Ry = LowRect.Y + 6;
			if (!Fe->IsJoining())
			{
				const ei::netmenu::Game* Sel = nullptr;
				for (const auto& Item : Items) if (Item.Key == BookSelected) Sel = Item.Value;
				if (Sel)
				{
					const FString Lines[5] = {EIText::T(TEXT("Server name:")) + TEXT(" ") + UTF8_TO_TCHAR(Sel->name.c_str()),
						EIText::T(TEXT("Players:")) + FString::Printf(TEXT(" %d / %d"), Sel->players, Sel->max),
						EIText::T(TEXT("Base:")) + TEXT(" ") + GameIsland(*Sel),
						FString(TEXT("IP: ")) + UTF8_TO_TCHAR(Sel->address.c_str()),
						EIText::T(TEXT("Ping:")) + TEXT(" ") + FString::FromInt(Sel->ping)};
					for (const FString& L : Lines) {D.Text(FVector4f(Rx, Ry, 230, 20), L, 1, NetText);Ry += 20;}
					if (Sel->pw) {D.Text(FVector4f(Rx, Ry, 230, 20), EIText::T(TEXT("Password required")), 1, NetOrange);Ry += 20;}
					if (Sel->protocol != ei::netmenu::Protocol) D.Block(FVector4f(Rx, Ry, 230, LowEnd - Ry - 4), EIText::T(TEXT("Wrong communication protocol version")), 0, NetOrange, 2);
				}
				else
				{
					D.Text(FVector4f(Rx, Ry, 230, 20), EIText::T(TEXT("Host's address")), 1, NetOrange);
					D.Block(FVector4f(Rx, Ry + 22, 230, 140), EIText::T(TEXT("The address your friend's screen shows: an IP address, IP:port, or [IPv6]:port. Without a port, %d is used.")).Replace(TEXT("%d"), *FString::FromInt(ei::netmenu::GamePort)), 0, NetText, 8);
				}
			}
			else
			{
				D.Text(FVector4f(Rx, Ry, 230, 20), EIText::T(TEXT("Connection")), 1, NetOrange);
				Ry += 22;
				const auto Players = Fe->Players();
				const FString Connection = (Players.IsEmpty() ? EIText::T(TEXT("Connecting to %s…")) : Fe->ChoosingHero() ? EIText::T(TEXT("Connected to %s. The host's save holds heroes for its players: choose yours, then press Choose.")) : EIText::T(TEXT("Connected to %s. Waiting for the host to start the game."))).Replace(TEXT("%s"), *Fe->Address);
				// PAR-fc398c1: what the host runs, from its session manifest (before: from this seat's own page).
				const FString HostRuns = UEICoopFrontend::HostRunsText(Fe, Fe->HostLobby);
				const FString Text = HostRuns.IsEmpty() ? Connection : Connection + TEXT("\n") + HostRuns;
				Ry += D.Block(FVector4f(Rx, Ry, 230, 60), Text, 0, NetText, 4) + 4;
				D.Text(FVector4f(Rx, Ry, 230, 20), EIText::T(TEXT("Players: %d")).Replace(TEXT("%d"), *FString::FromInt(Players.Num())), 1, NetText);
				Ry += 20;
				for (const auto& P : Players)
				{
					if (Ry > LowEnd - 18) break;
					D.Text(FVector4f(Rx + 10, Ry, 220, 18), P.Name, 0, NetOrange);
					Ry += 16;
				}
			}
		}
		const bool bJoining = Fe->IsJoining();
		if (!ei::netmenu::chessPage(Fe->Page)) Plate(TEXT("internet"), FVector4f(620, 506, 120, 19), EIText::T(TEXT("Internet games")), !bJoining);
		if (Fe->Page == Page::HostCoop) Plate(TEXT("coop_settings"), FVector4f(100, 506, 200, 19), EIText::T(TEXT("Co-op settings…")), !Fe->IsHosting());
	}
	if (CharMode) return Layer + 8;
	// _setup_button: the Multiplayer page's, in the window's corner, the menu's stone.
	if (Fe->Page == Page::Modes && !Fe->bChessOnly && Cast<UTexture2D>(CampInfoBrush.GetResourceObject()) && Fe->GetGameInstance()->GetWorld()->GetAuthGameMode<AEIMenuGameMode>())
	{
		const float Sk = FMath::Max(1.0f, Size.Y / 1080.0f);
		const FVector2f Px0(Size.X - 220.0f * Sk, Size.Y - 50.0f * Sk), Pw(204.0f * Sk, 44.0f * Sk);
		SEIStoneButton::PaintPlate(G, Out, Layer + 3, Px0, Pw, Sk, Hover == TEXT("game_setup") ? 1.0f : 0.65f, SaveloadBrush, CampInfoBrush);
		const FString Label = EIText::T(TEXT("Game setup…"));
		const int32 LabelPx = FMath::RoundToInt(20.0f * Sk);
		const float Lw = NetWidth(Label, LabelPx), Lh = EIUIFont::LineHeight(LabelPx);
		const FLinearColor LabelCol = Hover == TEXT("game_setup") ? NetText : NetGrey;
		FSlateDrawElement::MakeText(Out, Layer + 5, D.Px(Px0.X + (Pw.X - Lw) * 0.5f, Px0.Y + (Pw.Y - Lh) * 0.5f, Lw + 8.0f, Lh * 2.0f), Label, EIUIFont::Info(LabelPx), ESlateDrawEffect::None, LabelCol);
		Target(TEXT("game_setup"), FVector4f(F.toX(Px0.X), F.toY(Px0.Y), Pw.X / F.k, Pw.Y / F.k));
	}
	const FString Ok = OkLabel();
	Target(TEXT("ok"), OkRect);
	Target(TEXT("cancel"), CancelRect);
	TArray<FString> Items;
	int32 Now = 0;
	if (!DropRow.IsEmpty() && ChoiceItems(DropRow, Items, Now) && Targets.Contains(TEXT("drop:") + DropRow))
	{
		const FVector4f A = Targets[TEXT("drop:") + DropRow];
		const float RowH = 20.0f;
		ei::dropdown::List L = ei::dropdown::place({A.X, A.Y + (A.W - 18) * 0.5f, A.Z, 18}, Items.Num(), Now, RowH, 40.0f, 596.0f);
		L.first = DropFirst = FMath::Clamp(DropFirst, 0, FMath::Max(0, L.count - L.shown));
		FNetDraw Top = D;
		Top.Layer = Layer + 10;
		const FVector4f Bx(L.box.x, L.box.y, L.box.w, L.box.h);
		Target(TEXT("droplist"), Bx);
		Top.Fill(Bx, FColor(14, 12, 10, 250), 0);
		Top.Line(Bx.X, Bx.Y, Bx.X + Bx.Z, Bx.Y + 1, NetText);
		Top.Line(Bx.X, Bx.Y + Bx.W - 1, Bx.X + Bx.Z, Bx.Y + Bx.W, NetText);
		Top.Line(Bx.X, Bx.Y, Bx.X + 1, Bx.Y + Bx.W, NetText);
		Top.Line(Bx.X + Bx.Z - 1, Bx.Y, Bx.X + Bx.Z, Bx.Y + Bx.W, NetText);
		const float TextW = L.box.w - (L.scrolls() ? 18.0f : 10.0f);
		for (int32 I = L.first; I < FMath::Min(L.count, L.first + L.shown); ++I)
		{
			const ei::dropdown::Box E = L.row(I);
			const FString Id = FString::Printf(TEXT("dropitem:%d"), I);
			Target(Id, FVector4f(E.x, E.y, E.w, E.h));
			if (I == DropHover || Hover == Id) Top.Fill(FVector4f(E.x, E.y, E.w, E.h), NetBar);
			Top.TextVc(FVector4f(E.x + 4, E.y, TextW, E.h), Items[I], 1, I == DropHover || Hover == Id ? FLinearColor::White : I == Now ? NetOrange : NetText);
		}
		if (L.scrolls())
		{
			// Where the shown part sits in the whole list.
			const float Th = FMath::Max(12.0f, (L.box.h - 4) * float(L.shown) / float(L.count));
			const float Ty = L.box.y + 2 + (L.box.h - 4 - Th) * float(L.first) / float(L.count - L.shown);
			Top.Fill(FVector4f(L.box.x + L.box.w - 8, Ty, 5, Th), NetGrey.ToFColor(true));
		}
	}
	if (!Ok.IsEmpty())
	{
		const bool bOn = OkEnabled();
		D.Sprite(SaveloadBrush, OkRect, OkUvs, bOn ? FColor::White : FColor(128, 128, 128));
		D.Text(FVector4f(OkRect.X + OkRect.Z * 0.5f - 110, 576, 220, 22), Ok, 1, bOn ? (Hover == TEXT("ok") ? FLinearColor::White : NetText) : NetGrey, 1);
	}
	D.Sprite(SaveloadBrush, CancelRect, CancelUvs, FColor::White);
	D.Text(FVector4f(CancelRect.X + CancelRect.Z * 0.5f - 110, 576, 220, 22), CancelLabel(), 1, Hover == TEXT("cancel") ? FLinearColor::White : NetText, 1);
	return Layer + 16;
}
FString SEINetworkPanel::Hit(const FVector2f& P) const
{
	for (int32 I = TargetOrder.Num() - 1; I >= 0; --I)
		if (const FVector4f* R = Targets.Find(TargetOrder[I]); R && InRect(*R, P)) return TargetOrder[I];
	return FString();
}
FVector2f SEINetworkPanel::To800(const FVector2D& Absolute) const
{
	const ei::talk::Frame F = ei::talk::fitFrame(CachedSize.X, CachedSize.Y);
	return FVector2f(F.toX(float(Absolute.X) - CachedAbs.X), F.toY(float(Absolute.Y) - CachedAbs.Y));
}
FString& SEINetworkPanel::FieldText(const FString& Id)
{
	static FString Empty;
	auto* Fe = Frontend.Get();
	if (!Fe) return Empty;
	if (Id == TEXT("name")) return Fe->PlayerName;
	if (Id == TEXT("addr")) return Fe->Address;
	if (Id == TEXT("url")) return Fe->DirectoryUrl;
	if (Id == TEXT("diraddress")) return Fe->DirectoryAddress;
	if (Id == TEXT("password")) return ei::netmenu::hostPage(Fe->Page) ? Fe->HostPassword : Fe->JoinPassword;
	if (Id == TEXT("port")) {static FString None;auto* C = Chess();return C ? C->PortText : None;}
	if (Id == TEXT("charname")) return CharName;
	if (Id == TEXT("charclan")) return CharClan;
	return Empty;
}
void SEINetworkPanel::CommitName()
{
	if (auto* Fe = Frontend.Get(); Fe && bNameEdited)
	{
		bNameEdited = false;
		const std::string Clean = ei::netmenu::cleanName(TCHAR_TO_UTF8(*Fe->PlayerName));
		if (!Clean.empty()) Fe->PlayerName = UTF8_TO_TCHAR(Clean.c_str());
		Fe->SaveProfile();
	}
}
void SEINetworkPanel::Activate(const FString& Id, int32 Dir)
{
	auto* Fe = Frontend.Get();
	if (!Fe) return;
	const int32 Step = Dir < 0 ? -1 : 1;
	if (ei::netmenu::chessPage(Fe->Page) && (Id == TEXT("arena_mode") || Id == TEXT("commander") || Id == TEXT("skin"))) {PressChess(Id, Dir);return;}
	if (Id == TEXT("name") || Id == TEXT("addr") || Id == TEXT("password") || Id == TEXT("port"))
	{
		for (const FRow& R : Rows()) if (R.Id == Id && !R.bOn) return;
		Focus = Id;
		CaretStart = FPlatformTime::Seconds();
		return;
	}
	for (const FRow& R : Rows()) if (R.Id == Id && !R.bOn) return;
	if (Id == TEXT("char")) {OpenCharacters();return;}
	if (Id == TEXT("base"))
	{
		if (auto* L = Lmp())
		{
			const int32 N = int32(ei::lmp::bases().size());
			L->BaseChoice = UTF8_TO_TCHAR(ei::lmp::bases()[size_t((FMath::Max(0, ei::lmp::baseIndex(TCHAR_TO_UTF8(*L->BaseChoice))) + Step + N) % N)]);
		}
		return;
	}
	if (Id == TEXT("start"))
	{
		const int32 N = Fe->StartSlots.Num();
		if (N > 0) Fe->StartSlot = Fe->StartSlots[(FMath::Max(0, Fe->StartSlots.IndexOfByKey(Fe->StartSlot)) + Step + N) % N];
	}
	else if (Id == TEXT("players"))
	{
		if (Dir == 0) return;
		Fe->MaxPlayers = FMath::Clamp(Fe->MaxPlayers + Step, 1, ei::netmenu::MaxPlayers);
	}
	else if (Id == TEXT("fullxp")) {EIOptions::Set("coop_full_xp", (EIOptions::Get("coop_full_xp") + Step + 3) % 3);ei::options::Values V = EIOptions::Values();EIOptions::Commit(V);}
	else if (Id == TEXT("scale")) {EIOptions::Set("coop_scale", (EIOptions::Get("coop_scale") + Step + 4) % 4);ei::options::Values V = EIOptions::Values();EIOptions::Commit(V);}
	else if (Id == TEXT("upnp")) {EIOptions::Set("net_upnp", EIOptions::Get("net_upnp") == 1 ? 0 : 1);ei::options::Values V = EIOptions::Values();EIOptions::Commit(V);}
	else if (Id == TEXT("class"))
	{
		Fe->StepHeroClass(Step);
	}
	else if (Id == TEXT("hero"))
	{
		Fe->RefreshStartSaves();
		Fe->StepHeroPick(Step);
	}
	else if (Id == TEXT("bring"))
	{
		// NetworkPanel._save_selected (arrows here, as Start from).
		Fe->RefreshStartSaves();
		const TArray<FString> Choices = Fe->BringChoices();
		const int32 N = Choices.Num();
		if (N > 0) Fe->BringSlot = Choices[(FMath::Max(0, Choices.IndexOfByKey(Fe->BringSlot)) + Step + N) % N];
	}
}
void SEINetworkPanel::Primary()
{
	auto* Fe = Frontend.Get();
	if (!Fe) return;
	CommitName();
	if (CharMode) {PressCharacter(TEXT("ok"));return;}
	if (ei::netmenu::chessPage(Fe->Page)) {PressChess(TEXT("primary"), 0);return;}
	switch (Fe->Page)
	{
	case Page::Modes:
		if (Selected >= 0 && ModeOff(Page(Selected + 1)).IsEmpty()) ShowPage(Page(Selected + 1));
		break;
	case Page::HostCoop: case Page::HostLmp:
		if (Fe->IsHosting()) Fe->StartGame();else Fe->StartHosting();
		break;
	case Page::JoinCoop: case Page::JoinLmp:
	{
		if (Fe->ChoosingHero()) {Fe->AnswerHero(nullptr);return;}
		if (Fe->IsJoining()) return;
		const std::string A = TCHAR_TO_UTF8(*Fe->Address);
		if (ei::netmenu::strip(A).empty())
		{
			Fe->Status = EIText::T(TEXT("Type the host's address first."));
			Focus = TEXT("addr");
			return;
		}
		if (const auto Game = Fe->Lan() ? Fe->Lan()->GameAt(Fe->Address) : TOptional<ei::netmenu::Game>(); Game.IsSet() && Game->protocol != ei::netmenu::Protocol)
		{
			Fe->Status = EIText::T(TEXT("Wrong communication protocol version"));
			return;
		}
		Focus.Reset();
		Fe->Join();
		break;
	}
	default: break;
	}
}
void SEINetworkPanel::GoBack()
{
	auto* Fe = Frontend.Get();
	if (!Fe) return;
	Focus.Reset();
	if (CharMode) {CloseCharacters();return;}
	if (ei::netmenu::chessPage(Fe->Page) && ChessActive()) {PressChess(TEXT("stop"), 0);return;}
	if (bInternet) {bInternet = false;Fe->SaveProfile();if (auto* Dir = Fe->Directory()) Dir->ReloadPublishing();return;}
	if (Fe->IsHosting() || Fe->IsJoining()) Fe->Leave();
	else if (Fe->Page != Page::Modes) ShowPage(Page::Modes);
	else Fe->CloseScreen();
}
void SEINetworkPanel::OpenInternet()
{
	auto* Fe = Frontend.Get();
	if (!Fe) return;
	bInternet = true;
	InternetSelected = -1;
	InternetTop = 0;
	Focus = Fe->DirectoryUrl.IsEmpty() ? TEXT("url") : FString();
	if (auto* Dir = Fe->Directory(); Dir && !Fe->DirectoryUrl.IsEmpty()) Dir->Refresh(Fe->DirectoryUrl);
}
void SEINetworkPanel::Press(const FString& Id)
{
	HeldCreationTarget.Reset();
	auto* Fe = Frontend.Get();
	if (!Fe) return;
	const auto Clipboard = []
	{
		FString C;
		FPlatformApplicationMisc::ClipboardPaste(C);
		C.TrimStartAndEndInline();
		int32 Nl = INDEX_NONE;
		if (C.FindChar(TEXT('\n'), Nl)) C = C.Left(Nl).TrimEnd();
		return C.Left(ei::netmenu::AddressMax);
	};
	// The lists' scroll bar arrows (network_panel.gd :1338-1347), clamped as the wheel.
	if (Id == TEXT("booklist:up") || Id == TEXT("booklist:down")) {BookTop = ei::netmenu::listTop(BookTop, Id.EndsWith(TEXT(":up")) ? -1 : 1, BookCount, BookRows);return;}
	if (Id == TEXT("gamelist:up") || Id == TEXT("gamelist:down")) {InternetTop = ei::netmenu::listTop(InternetTop, Id.EndsWith(TEXT(":up")) ? -1 : 1, InternetCount, 7);return;}
	if (bInternet)
	{
		if (Id == TEXT("url") || Id == TEXT("diraddress")) {Focus = Id;CaretStart = FPlatformTime::Seconds();return;}
		Focus.Reset();
		if (Id == TEXT("paste_url")) Fe->DirectoryUrl = Clipboard();
		else if (Id == TEXT("paste_address")) Fe->DirectoryAddress = Clipboard();
		else if (Id == TEXT("refresh"))
		{
			InternetSelected = -1;
			if (auto* Dir = Fe->Directory()) Dir->Refresh(Fe->DirectoryUrl);
			Fe->SaveProfile();
		}
		else if (Id == TEXT("public")) Fe->bDirectoryPublic = !Fe->bDirectoryPublic;
		else if (Id == TEXT("close")) GoBack();
		else if (Id.StartsWith(TEXT("game:"))) InternetSelected = FCString::Atoi(*Id.RightChop(5));
		else if (Id == TEXT("use"))
		{
			const auto Games = Fe->Directory() ? Fe->Directory()->Listed() : TArray<ei::netmenu::Game>();
			if (Games.IsValidIndex(InternetSelected) && ei::netmenu::canJoin(Games[InternetSelected]))
			{
				Fe->Address = UTF8_TO_TCHAR(Games[InternetSelected].address.c_str());
				BookSelected.Reset();
				bInternet = false;
				Fe->SaveProfile();
				if (Games[InternetSelected].pw && Fe->JoinPassword.IsEmpty()) Focus = TEXT("password");
			}
		}
		return;
	}
	if (Id == TEXT("ok"))
	{
		if (OkEnabled()) {UEIAudioSubsystem::Ui(Fe->GetGameInstance()->GetWorld(), TEXT("buttons\\messbox\\ok.wav"));Primary();}
		return;
	}
	if (Id == TEXT("game_setup"))
	{
		if (auto* Menu = Fe->GetGameInstance()->GetWorld()->GetAuthGameMode<AEIMenuGameMode>()) Menu->OpenSetupFromNetwork();
		return;
	}
	if (Id == TEXT("cancel")) {UEIAudioSubsystem::Ui(Fe->GetGameInstance()->GetWorld(), TEXT("buttons\\messbox\\cancel.wav"));GoBack();return;}
	if (Id == TEXT("internet")) {if (!Fe->IsJoining()) OpenInternet();return;}
	if (CharMode) {PressCharacter(Id);return;}
	if (Id == TEXT("coop_settings")) {Fe->OpenCoopSettings();return;}
	if (Id.StartsWith(TEXT("mode:")))
	{
		for (int32 I = 1; I <= ModePages; ++I)
			if (Id.RightChop(5) == PageNames[I] && ModeOff(Page(I)).IsEmpty()) {Selected = I - 1;ShowPage(Page(I));}
		return;
	}
	if (Id == TEXT("paste")) {if (!Fe->IsJoining()) {Fe->Address = Clipboard();Focus = TEXT("addr");}return;}
	if (Id == TEXT("remove"))
	{
		if (BookSelected.StartsWith(TEXT("book:")))
		{
			Fe->RemoveAddress(Fe->Book.IndexOfByKey(BookSelected.RightChop(5)));
			BookSelected.Reset();
		}
		return;
	}
	if (Id.StartsWith(TEXT("copychess:")))
	{
		const auto Share = Fe->ShareAddresses();
		const int32 I = FCString::Atoi(*Id.RightChop(10));
		if (Share.IsValidIndex(I) && Chess())
		{
			const FString Address = FString::Printf(TEXT("%s:%d"), *Share[I].Key.Left(Share[I].Key.Find(TEXT(":"), ESearchCase::IgnoreCase, ESearchDir::FromEnd)), Chess()->HostPort);
			FPlatformApplicationMisc::ClipboardCopy(*Address);
			Fe->Status = EIText::T(TEXT("Copied: %s")).Replace(TEXT("%s"), *Address);
		}
		return;
	}
	if (Id.StartsWith(TEXT("copy:")))
	{
		const auto Share = Fe->ShareAddresses();
		const int32 I = FCString::Atoi(*Id.RightChop(5));
		if (Share.IsValidIndex(I))
		{
			FPlatformApplicationMisc::ClipboardCopy(*Share[I].Key);
			Fe->Status = EIText::T(TEXT("Copied: %s")).Replace(TEXT("%s"), *Share[I].Key);
		}
		return;
	}
	if (Id.StartsWith(TEXT("sort:")))
	{
		const int32 C = FCString::Atoi(*Id.RightChop(5));
		if (!Fe->IsJoining())
		{
			bSortDescending = C == SortColumn ? !bSortDescending : false;
			SortColumn = C;
			BookTop = 0;
		}
		return;
	}
	if (Id.StartsWith(TEXT("lan:")) || Id.StartsWith(TEXT("book:")))
	{
		if (Fe->IsJoining()) return;
		BookSelected = Id;
		Fe->Address = Id.RightChop(Id.StartsWith(TEXT("lan:")) ? 4 : 5);
		if (const auto Game = Fe->Lan() ? Fe->Lan()->GameAt(Fe->Address) : TOptional<ei::netmenu::Game>(); Game.IsSet() && Game->pw && Fe->JoinPassword.IsEmpty()) Focus = TEXT("password");
		return;
	}
	if (!DropRow.IsEmpty() && Id != TEXT("droplist"))
	{
		// The open list: an entry picks it, any other click closes the list.
		if (Id.StartsWith(TEXT("dropitem:"))) PickDrop(FCString::Atoi(*Id.RightChop(9)));
		DropRow.Reset();
		return;
	}
	if (Id == TEXT("droplist")) return;
	if (Id.StartsWith(TEXT("drop:"))) {OpenDrop(Id.RightChop(5));return;}
	if (Id.StartsWith(TEXT("prev:"))) {Activate(Id.RightChop(5), -1);return;}
	if (Id.StartsWith(TEXT("next:"))) {Activate(Id.RightChop(5), 1);return;}
	if (Id == TEXT("slider:players")) {bDrag = true;return;}
	if (Id.StartsWith(TEXT("row:")))
	{
		const TArray<FRow> List = Rows();
		for (int32 I = 0; I < List.Num(); ++I) if (TEXT("row:") + List[I].Id == Id) Selected = I;
		const FString Row = Id.RightChop(4);
		if (Focus != Row) Focus.Reset();
		if (DropShown(Row)) {OpenDrop(Row);return;}
		Activate(Row, 0);
		return;
	}
}
bool SEINetworkPanel::ChoiceItems(const FString& Id, TArray<FString>& Titles, int32& Index) const
{
	Titles.Reset();
	Index = 0;
	const auto* Fe = Frontend.Get();
	if (!Fe) return false;
	if (Id == TEXT("start"))
	{
		for (int32 I = 0; I < Fe->StartSlots.Num(); ++I)
			Titles.Add(I == 0 || !Fe->StartTitles.IsValidIndex(I) ? EIText::T(TEXT("A new game (the beginning of the story)")) : Fe->StartTitles[I]);
		Index = FMath::Max(0, Fe->StartSlots.IndexOfByKey(Fe->StartSlot));
	}
	else if (Id == TEXT("hero"))
	{
		const TArray<FString> Choices = Fe->HeroChoices();
		for (const FString& Choice : Choices) Titles.Add(Fe->HeroTitleOf(Choice));
		Index = FMath::Max(0, Choices.IndexOfByKey(Fe->HeroPick));
	}
	else if (Id == TEXT("bring"))
	{
		const TArray<FString> Slots = Fe->BringChoices();
		for (const FString& Slot : Slots) Titles.Add(Fe->BringTitleOf(Slot));
		Index = FMath::Max(0, Slots.IndexOfByKey(Fe->BringSlot));
	}
	else if (Id == TEXT("class"))
	{
		for (const FString& Proto : Fe->ClassChoices()) Titles.Add(Fe->ClassTitle(Proto));
		Index = FMath::Clamp(Fe->Hero, 0, FMath::Max(0, Titles.Num() - 1));
	}
	else if (Id == TEXT("base"))
	{
		const auto* L = Lmp();
		if (!L) return false;
		for (const auto& B : ei::lmp::bases()) Titles.Add(L->BaseTitle(UTF8_TO_TCHAR(B)));
		Index = FMath::Max(0, ei::lmp::baseIndex(TCHAR_TO_UTF8(*L->BaseChoice)));
	}
	else if (Id == TEXT("scale"))
	{
		for (const TCHAR* C : ScaleChoices) Titles.Add(EIText::T(C));
		Index = FMath::Clamp(EIOptions::Get("coop_scale"), 0, 3);
	}
	else if (Id == TEXT("fullxp"))
	{
		for (const TCHAR* C : XpChoices) Titles.Add(EIText::T(C));
		Index = FMath::Clamp(EIOptions::Get("coop_full_xp"), 0, 2);
	}
	else if (Id == TEXT("commander") || Id == TEXT("skin"))
	{
		const auto* C = Chess();
		if (!C) return false;
		const std::string Now = ei::arena::validCommander(TCHAR_TO_UTF8(*C->Commander), C->ArenaMode == 2);
		const std::vector<std::string> Ids = Id == TEXT("skin") ? ei::arena::ui::commanderSkins(Now.substr(0, Now.find(':'))) : ChessCommanders(C->ArenaMode == 2);
		for (const std::string& Who : Ids) Titles.Add(Id == TEXT("skin") ? EIArenaText::Skin(Who) : EIArenaText::Commander(ei::arena::validCommander(Who, C->ArenaMode == 2)));
		const auto It = std::find(Ids.begin(), Ids.end(), Id == TEXT("skin") ? Now : Now.substr(0, Now.find(':')));
		Index = It == Ids.end() ? 0 : int32(It - Ids.begin());
	}
	else return false;
	return Titles.Num() > 0;
}
bool SEINetworkPanel::DropRowOn(const FString& Id) const
{
	for (const FRow& R : Rows()) if (R.Id == Id) return R.bOn && R.Kind == TEXT("choice");
	return false;
}
void SEINetworkPanel::OpenDrop(const FString& Id)
{
	if (!DropRowOn(Id)) return;
	if (auto* Fe = Frontend.Get(); Fe && (Id == TEXT("start") || Id == TEXT("bring") || Id == TEXT("hero"))) Fe->RefreshStartSaves();
	TArray<FString> Items;
	int32 Now = 0;
	if (!ChoiceItems(Id, Items, Now)) return;
	DropRow = Id;
	DropHover = Now;
	DropFirst = ei::dropdown::keepInView(0, Now, 10, Items.Num());
	const TArray<FRow> List = Rows();
	for (int32 I = 0; I < List.Num(); ++I) if (List[I].Id == Id) Selected = I;
}
void SEINetworkPanel::PickDrop(int32 Index)
{
	// The entry by stepping the choice forward, the way its arrows do, so every row keeps its own rules.
	TArray<FString> Items;
	int32 Now = 0;
	const FString Id = DropRow;
	if (!ChoiceItems(Id, Items, Now) || !Items.IsValidIndex(Index)) return;
	for (int32 Steps = (Index - Now + Items.Num()) % Items.Num(); Steps > 0; --Steps) Activate(Id, 1);
}
bool SEINetworkPanel::PressTarget(const FString& Id)
{
	const FVector4f* R = Targets.Find(Id);
	if (!R) return false;
	const FVector2f C(R->X + R->Z * 0.5f, R->Y + R->W * 0.5f);
	const FString Found = Hit(C);
	if (Found != Id && !(Found.StartsWith(TEXT("prev:")) || Found.StartsWith(TEXT("next:")) || Found == TEXT("slider:players"))) return false;
	Hover = Id;
	Press(Id);
	CharTurnDir = 0;
	return true;
}
bool SEINetworkPanel::TargetAbsolute(const FString& Id, FVector2D& Out) const
{
	const FVector4f* R = Targets.Find(Id);
	if (!R) return false;
	const ei::talk::Frame F = ei::talk::fitFrame(CachedSize.X, CachedSize.Y);
	Out = FVector2D(CachedAbs.X + F.x(R->X + R->Z * 0.5f), CachedAbs.Y + F.y(R->Y + R->W * 0.5f));
	return true;
}
bool SEINetworkPanel::PressTargetShift(const FString& Id)
{
	bClickShift = true;
	const bool bPressed = PressTarget(Id);
	bClickShift = false;
	return bPressed;
}
void SEINetworkPanel::TypeText(const FString& Text)
{
	if (Focus.IsEmpty()) return;
	const int32 Limit = Focus == TEXT("charname") || Focus == TEXT("charclan") ? ei::lmp::NameMax : Focus == TEXT("port") ? 5 : Focus == TEXT("name") ? ei::netmenu::NameMax : Focus == TEXT("password") ? ei::netmenu::PasswordMax : ei::netmenu::AddressMax;
	FString& Field = FieldText(Focus);
	for (TCHAR C : Text)
	{
		if (Focus == TEXT("port") && (C < TEXT('0') || C > TEXT('9'))) continue;
		if ((Focus == TEXT("charname") || Focus == TEXT("charclan")) && !ei::lmp::nameCharOk(char32_t(C))) continue;
		if (C >= 32 && C != 127 && Field.Len() < Limit) Field.AppendChar(C);
	}
	if (Focus == TEXT("name")) bNameEdited = true;
	CaretStart = FPlatformTime::Seconds();
}
void SEINetworkPanel::PressKey(FKey Key)
{
	auto* Fe = Frontend.Get();
	if (!Fe) return;
	if (!DropRow.IsEmpty())
	{
		// The open list: Up / Down move, Enter or Space picks, Escape (or anything else) closes it.
		const FKey K = Key;
		TArray<FString> Items;
		int32 Now = 0;
		if (ChoiceItems(DropRow, Items, Now) && (K == EKeys::Up || K == EKeys::Down || K == EKeys::Gamepad_DPad_Up || K == EKeys::Gamepad_DPad_Down))
		{
			const bool bUpKey = K == EKeys::Up || K == EKeys::Gamepad_DPad_Up;
			DropHover = FMath::Clamp((DropHover < 0 ? Now : DropHover) + (bUpKey ? -1 : 1), 0, Items.Num() - 1);
			DropFirst = ei::dropdown::keepInView(DropFirst, DropHover, 10, Items.Num());
			return;
		}
		if (K == EKeys::Enter || K == EKeys::SpaceBar || K == EKeys::Gamepad_FaceButton_Bottom) PickDrop(DropHover);
		DropRow.Reset();
		return;
	}
	if (CharMode == 1 && bEditClan)
	{
		if (Key == EKeys::Escape) {bEditClan = false;Focus.Reset();return;}
		// AUD-82d3cd4: Enter keeps the clan and saves the character (mp_char_panel.gd: the rename handler); before,
		// it fell to the generic field Enter, which only dropped the focus and committed the player name.
		if (Key == EKeys::Enter) {PressCharacter(TEXT("ok"));return;}
	}
	else if (CharMode >= 2 || CharMode == 1)
	{
		if (Key == EKeys::Escape) {UEIAudioSubsystem::Ui(Fe->GetGameInstance()->GetWorld(), TEXT("buttons\\messbox\\cancel.wav"));GoBack();return;}
		if (Key == EKeys::Enter) {PressCharacter(TEXT("ok"));return;}
		if (CharMode == 1 && (Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::PageUp || Key == EKeys::PageDown))
		{
			const int32 N = Lmp() ? Lmp()->Characters().Num() : 0;
			if (N == 0) return;
			const int32 Step = Key == EKeys::Up ? -1 : Key == EKeys::Down ? 1 : Key == EKeys::PageUp ? -CharRows : CharRows;
			CharSelected = FMath::Clamp(CharSelected + Step, 0, N - 1);
			CharTop = FMath::Clamp(CharTop, FMath::Max(0, CharSelected - CharRows + 1), CharSelected);
			return;
		}
		if (CharMode == 2 && (Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::PageUp || Key == EKeys::PageDown))
		{
			if (CharVoices.IsEmpty()) return;
			const int32 Step = Key == EKeys::Up ? -1 : Key == EKeys::Down ? 1 : Key == EKeys::PageUp ? -CharVoiceRows : CharVoiceRows;
			ChooseVoice(VoiceIndex + Step);
			VoiceTop = FMath::Clamp(VoiceTop, FMath::Max(0, VoiceIndex - CharVoiceRows + 1), VoiceIndex);
			return;
		}
	}
	if (Key == EKeys::Escape) {if (!Focus.IsEmpty()) Focus.Reset();else {UEIAudioSubsystem::Ui(Fe->GetGameInstance()->GetWorld(), TEXT("buttons\\messbox\\cancel.wav"));GoBack();}return;}  // GitHub #226: with the Cancel button's sound
	if (Key == EKeys::Enter)
	{
		if (Focus == TEXT("url")) {Press(TEXT("refresh"));return;}
		if (!Focus.IsEmpty()) {Focus.Reset();CommitName();return;}
		if (bInternet) return;
		if (Fe->Page != Page::Modes && Selected >= 0)
		{
			const TArray<FRow> List = Rows();
			if (List.IsValidIndex(Selected) && List[Selected].Kind == TEXT("edit")) {Activate(List[Selected].Id, 0);return;}
		}
		Press(TEXT("ok"));
		return;
	}
	if (!Focus.IsEmpty())
	{
		if (Key == EKeys::BackSpace) {FString& F = FieldText(Focus);if (!F.IsEmpty()) F.LeftChopInline(1);if (Focus == TEXT("name")) bNameEdited = true;}
		else if (Key == EKeys::V && FSlateApplication::Get().GetModifierKeys().IsControlDown())
		{
			FString C;
			FPlatformApplicationMisc::ClipboardPaste(C);
			TypeText(C.TrimStartAndEnd());
		}
		return;
	}
	if (bInternet) return;
	const int32 N = Fe->Page == Page::Modes ? (Fe->CampaignOnly() ? 2 : 4) : Rows().Num();
	if (Fe->Page == Page::Modes && Fe->bChessOnly && (Key == EKeys::Up || Key == EKeys::Down))
	{
		Selected = Selected == int32(Page::HostChess) - 1 ? int32(Page::JoinChess) - 1 : int32(Page::HostChess) - 1;
		return;
	}
	if (Key == EKeys::Up || Key == EKeys::Down)
	{
		const int32 Step = Key == EKeys::Up ? -1 : 1;
		for (int32 I = 0; I < N; ++I)
		{
			Selected = N > 0 ? (Selected + Step + N) % N : -1;
			if (Fe->Page != Page::Modes || ModeOff(Page(Selected + 1)).IsEmpty()) break;
		}
	}
	else if ((Key == EKeys::Left || Key == EKeys::Right) && Fe->Page != Page::Modes)
	{
		const TArray<FRow> List = Rows();
		if (List.IsValidIndex(Selected) && List[Selected].Kind != TEXT("edit")) Activate(List[Selected].Id, Key == EKeys::Left ? -1 : 1);
	}
}
void SEINetworkPanel::FieldReport(TArray<FString>& Out) const
{
	for (const FRow& R : Rows()) Out.Add(R.Id + TEXT("=") + R.Value);
	// The last voice line a creation voice said (GitHub #154).
	if (const UEIAudioSubsystem* Audio = Frontend.Get() ? UEIAudioSubsystem::Get(Frontend.Get()->GetGameInstance()->GetWorld()) : nullptr)
		Out.Add(TEXT("voice_preview=") + Audio->LastVoicePreview);
	Out.Add(FString::Printf(TEXT("voice_index=%d"), VoiceIndex));  // AUD-68f66d0: the keys move it too
	// Whose line that was: two voices may share one acknowledgement set, so the line alone cannot tell them apart.
	Out.Add(TEXT("voice_previewed=") + PreviewedVoice);
	Out.Add(TEXT("voice_chosen=") + (CharVoices.IsValidIndex(VoiceIndex) ? CharVoices[VoiceIndex] : FString()));
	// The figure on show: its build as drawn (GitHub #155).
	if (const AEIUnit* U = CharFigure.Get())
		Out.Add(FString::Printf(TEXT("doll_complexion=%.3f,%.3f,%.3f"), U->ShownComplexion.X, U->ShownComplexion.Y, U->ShownComplexion.Z));
	if (const AEIPortraits* Stage = Frontend.Get() ? AEIPortraits::Find(Frontend.Get()->GetGameInstance()->GetWorld()) : nullptr)
		Out.Add(TEXT("doll_key=") + Stage->DollKey);
	// The draft's attributes and training for the menu driver.
	if (CharMode == 2)
		Out.Add(FString::Printf(TEXT("draft_attributes=%d,%d,%d"), Draft.str, Draft.dex, Draft.intel));
	if (CharMode == 3)
	{
		TArray<FString> Perks;
		for (const std::string& Code : Draft.perks) Perks.Add(UTF8_TO_TCHAR(Code.c_str()));
		Out.Add(TEXT("kit_perks=") + FString::Join(Perks, TEXT(",")));
		Out.Add(FString::Printf(TEXT("kit_exp=%d"), FMath::FloorToInt(Draft.exp)));
		Out.Add(TEXT("kit_help=") + ShownHelp);
	}
}
FReply SEINetworkPanel::OnMouseButtonDown(const FGeometry&, const FPointerEvent& E)
{
	if (!bUp || E.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Handled();
	const FString Id = Hit(To800(E.GetScreenSpacePosition()));
	EITip::Press(CharTip);
	bClickShift = E.IsShiftDown();
	if (!Id.IsEmpty()) Press(Id);else if (CharMode != 2) Focus.Reset();
	bClickShift = false;
	return FReply::Handled().SetUserFocus(AsShared());
}
FReply SEINetworkPanel::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
	bDrag = false;
	CharTurnDir = 0;
	CharRepeat.stop();
	ReleaseFaceGlides();
	HeldCreationTarget.Reset();
	return FReply::Handled();
}
FReply SEINetworkPanel::OnMouseMove(const FGeometry&, const FPointerEvent& E)
{
	if (!bUp) return FReply::Unhandled();
	const FVector2f P = To800(E.GetScreenSpacePosition());
	CharPointer = P;
	if (auto* Fe = Frontend.Get(); Fe && bDrag && !Fe->IsHosting())
		Fe->MaxPlayers = FMath::Clamp(1 + FMath::RoundToInt((P.X - 400.0f) / 180.0f * float(ei::netmenu::MaxPlayers - 1)), 1, ei::netmenu::MaxPlayers);
	Hover = Hit(P);
	if (Hover.StartsWith(TEXT("dropitem:"))) DropHover = FCString::Atoi(*Hover.RightChop(9));
	if (auto* Fe = Frontend.Get(); Fe && Fe->Page == Page::Modes && Hover.StartsWith(TEXT("mode:")))
		for (int32 I = 1; I <= ModePages; ++I)
			if (Hover.RightChop(5) == PageNames[I] && ModeOff(Page(I)).IsEmpty()) Selected = I - 1;
	return FReply::Handled();
}
FReply SEINetworkPanel::OnMouseWheel(const FGeometry&, const FPointerEvent& E)
{
	const int32 Step = E.GetWheelDelta() > 0 ? -1 : 1;
	if (!DropRow.IsEmpty()) {DropFirst += Step;return FReply::Handled();}
	if (CharMode) {ScrollCharacters(To800(E.GetScreenSpacePosition()), Step, E.IsShiftDown());return FReply::Handled();}
	// network_panel.gd :1325-1328, internet_panel.gd :174-175: only over the list, clamped to its items (PAR-8c65a74).
	const FVector2f P = To800(E.GetScreenSpacePosition());
	const auto Over = [&P](const FVector4f& R) { return P.X >= R.X && P.X < R.X + R.Z && P.Y >= R.Y && P.Y < R.Y + R.W; };
	if (bInternet) {if (Over(InternetRect)) InternetTop = ei::netmenu::listTop(InternetTop, Step, InternetCount, 7);}
	else if (Over(BookRect)) BookTop = ei::netmenu::listTop(BookTop, Step, BookCount, BookRows);
	return FReply::Handled();
}
FReply SEINetworkPanel::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	PressKey(E.GetKey());
	return FReply::Handled();
}
#include "EINetworkChar.inl"
FReply SEINetworkPanel::OnKeyChar(const FGeometry&, const FCharacterEvent& E)
{
	const TCHAR C = E.GetCharacter();
	if (!Focus.IsEmpty() && C >= 32 && C != 127) TypeText(FString::Chr(C));
	return FReply::Handled();
}
