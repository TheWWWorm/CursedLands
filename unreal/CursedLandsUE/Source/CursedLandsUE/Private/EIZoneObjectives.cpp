// The zone objectives screen (ui/zone_objectives.gd ZoneObjectives).
#include "EIZoneObjectives.h"

#include "EIAudioSubsystem.h"
#include "EIFormats_camp.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EISaveScreens.h"
#include "EIScriptSubsystem.h"
#include "EISideQuests.h"
#include "EILmp.h"
#include "EIPlayerController.h"
#include "EIUIFont.h"
#include "EIUnrealConvert.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

FString SEIZoneObjectives::LastRow;

namespace
{
const FLinearColor ObjText(FColor(0xe4, 0xd7, 0xa7));
const FLinearColor ObjTitle(FColor(0xff, 0xb3, 0x31));
const FLinearColor ObjPanel(0.0f, 0.0f, 0.0f, float(0xa0) / 255.0f);
const FLinearColor ObjBar(FColor(0xa0, 0x68, 0x00, 0xc8));

TSharedPtr<FSlateFontMeasure> ObjMeasure()
{
	return FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
}

float ObjWidth(const FString& S, const FSlateFontInfo& Font)
{
	const TSharedPtr<FSlateFontMeasure> M = ObjMeasure();
	return M.IsValid() ? float(M->Measure(S, Font).X) : float(S.Len()) * 6.0f;
}

// A wrapped row: its pieces (text, colour, x offset in pixels).
struct FObjPiece
{
	FString Text;
	FLinearColor Color;
	float X = 0.0f;
};
using FObjRow = TArray<FObjPiece>;

// Word wrap of coloured runs at Width pixels (RichTextLabel autowrap).
TArray<FObjRow> ObjWrap(const ei::objectives::Line& Line, float Width, const FSlateFontInfo& Font)
{
	TArray<FObjRow> Rows;
	Rows.AddDefaulted();
	float X = 0.0f;
	const float Space = ObjWidth(TEXT(" "), Font);
	for (const ei::objectives::Run& R : Line)
	{
		const FLinearColor C = FLinearColor(FColor(uint8(R.color >> 16), uint8(R.color >> 8), uint8(R.color)));
		TArray<FString> Words;
		FString(UTF8_TO_TCHAR(R.text.c_str())).ParseIntoArray(Words, TEXT(" "), true);
		for (const FString& W : Words)
		{
			const float Ww = ObjWidth(W, Font);
			if (X > 0.0f && X + Ww > Width)
			{
				Rows.AddDefaulted();
				X = 0.0f;
			}
			Rows.Last().Add({W, C, X});
			X += Ww + Space;
		}
	}
	return Rows;
}
}  // namespace

void SEIZoneObjectives::Construct(const FArguments&)
{
	SetVisibility(EVisibility::Collapsed);
	ListBar.rect = ei::objectives::ListBar;
	ListBar.speed = 1.0f;
	DescBar.rect = ei::objectives::DescBar;
	DescBar.speed = 20.0f;
	ZoneBar.rect = ei::objectives::ZoneBar;
	ZoneBar.speed = 20.0f;
}

void SEIZoneObjectives::Setup(UWorld* InWorld)
{
	World = InWorld;
	UEIGameDataSubsystem* Data = InWorld ? UEIGameDataSubsystem::Get(InWorld) : nullptr;
	if (!Data || !Data->IsOpen())
	{
		return;
	}
	auto Load = [Data](const char* Name, TStrongObjectPtr<UTexture2D>& Into, FSlateBrush& Brush)
	{
		const ei::Image Img = Data->Game().loadImage(Name);
		Into.Reset(Img.valid() ? EIUnreal::MakeTexture(Img, true, true) : nullptr);
		Brush.SetResourceObject(Into.Get());
	};
	Load("saveload", Saveload, SaveloadBrush);
	Load("cross", Cross, CrossBrush);
	Load("Scrollbar", Scroll, ScrollBrush);
}

void SEIZoneObjectives::Sound(const TCHAR* Path) const
{
	if (UWorld* W = World.Get())
	{
		UEIAudioSubsystem::Ui(W, FString(TEXT("buttons\\")) + Path + TEXT(".wav"));
	}
}

void SEIZoneObjectives::Open(EMode InMode, const FString& InZone, const TArray<FOption>& InOptions, const TArray<FString>& InZones, TSharedPtr<FEIFrozenFrame> InFrame)
{
	Mode = InMode;
	Options = InOptions;
	Zones = InZones;
	Frame = InFrame;
	GreyBrush.SetResourceObject(Frame.IsValid() ? Frame->Grey.Get() : nullptr);
	ZoneIndex = 0;
	FString Id = InZone;
	if (Mode == EMode::Village && !Zones.IsEmpty())
	{
		// The screen opens on the last given quest's zone.
		const UEIScriptSubsystem* Script = World.IsValid() ? UEIScriptSubsystem::Get(World.Get()) : nullptr;
		if (Script && !Script->LastQuest.IsEmpty())
		{
			const auto Vars = Script->VarList();
			const auto& ArchiveZones = EISideQuests::CampaignZones(World.Get());
			for (int32 I = 0; I < Zones.Num(); ++I)
			{
				if (ei::objectives::questRows(Vars, EIUnreal::Utf8(Zones[I]), ArchiveZones).count(EIUnreal::Utf8(Script->LastQuest)))
				{
					ZoneIndex = I;
				}
			}
		}
		Id = Zones[ZoneIndex];
	}
	Fill(Id);
	Clock = 0.0f;
	// AUD-b74cfab: a fresh page holds no arrow or thumb (Godot builds a new one each opening); a release the hidden page
	// never received kept it scrolling on the next opening.
	ListBar.held = DescBar.held = ZoneBar.held = 0;
	bUp = true;
	++Opens;
	Hint.Show(World.Get(), Mode == EMode::Travel ? TEXT("quest_global_map") : TEXT("quest_mission"), false);
	SetVisibility(EVisibility::Visible);
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
	}
}

void SEIZoneObjectives::Close(bool bCancelPending)
{
	const bool bWasUp = bUp;
	bUp = false;
	ListBar.held = DescBar.held = ZoneBar.held = 0;  // AUD-b74cfab: a hold ends with the page
	SetVisibility(EVisibility::Collapsed);
	Hint.Close();
	Pic.Reset();
	PicBrush.SetResourceObject(nullptr);
	Frame.Reset();
	GreyBrush.SetResourceObject(nullptr);
	// A plain close leaves a pending pick alone. Removing its parent cancels that pick too.
	if (TFunction<void()> Released = (bWasUp || bCancelPending) ? MoveTemp(OnReleased) : TFunction<void()>())
	{
		OnReleased = nullptr;
		Released();
	}
}

void SEIZoneObjectives::Fill(const FString& Id)
{
	UWorld* W = World.Get();
	UEIGameDataSubsystem* Data = W ? UEIGameDataSubsystem::Get(W) : nullptr;
	const UEIScriptSubsystem* Script = W ? UEIScriptSubsystem::Get(W) : nullptr;
	Zone = Id.ToLower();
	Quests.Reset();
	RowZones.clear();
	Entrances.clear();
	EntranceSel = -1;
	Areas.clear();
	Desc.clear();
	ZoneLines.Reset();
	++TextRevision;
	Sel = -1;
	Top = 0;
	if (!Data || !Data->IsOpen() || !Data->Game().texts)
	{
		return;
	}
	ei::GameData& Game = Data->Game();
	const ei::daylight::Campaign C = ei::daylight::parseCampaign(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage));
	const ei::daylight::Zone* Z = C.zone(TCHAR_TO_UTF8(*Zone));
	if (Z)
	{
		SectorsX = FMath::Max(Z->sectorsX, 1);
		SectorsY = FMath::Max(Z->sectorsY, 1);
		PicRect = ei::objectives::picture(SectorsX, SectorsY);
		const ei::Image Img = Z->objtex.empty() ? ei::Image() : Game.loadImage(Z->objtex);
		Pic.Reset(Img.valid() ? EIUnreal::MakeTexture(Img, true, true) : nullptr);
		PicBrush.SetResourceObject(Pic.Get());
		// Entrances: travel, those with an offered route; else not while z.<target> = 1.
		Entrances = ei::objectives::entrances(*Z, [&](int N, float& Hours)
		{
			if (Mode == EMode::Travel)
			{
				for (const FOption& O : Options)
				{
					if (O.Entrance == N)
					{
						Hours = O.Hours;
						return true;
					}
				}
				return false;
			}
			// AUD-026302e: travel's own rule; the literal z.<to> showed the LiA cellar's open returns closed.
			if (ExitOpenRule)
				if (const TOptional<bool> Seat = ExitOpenRule(Zone, N - 1); Seat.IsSet()) return Seat.GetValue();
			return EILmp::ExitOpen(W, *Z, N - 1);
		}, Mode == EMode::Travel, EntranceSel);
	}
	const std::vector<std::pair<std::string, float>> Vars = Script ? Script->VarList() : std::vector<std::pair<std::string, float>>();
	RowZones = ei::objectives::questRows(Vars, EIUnreal::Utf8(Zone), EISideQuests::CampaignZones(W));
	const ei::Database* QuestDb = Game.db.get();
	for (const std::string& QuestId : ei::objectives::sortedQuests(RowZones, [QuestDb](const std::string& Quest, float& Order)
	{
		const ei::DbRow* Row = QuestDb ? QuestDb->find("quests", Quest) : nullptr;
		if (Row) Order = ei::Database::number(*Row, "record", 0.0f);
		return Row != nullptr;
	}))
	{
		Quests.Add(EIUnreal::Wide(QuestId));
	}
	// «zone <id>»: the title line, then its paragraph.
	TArray<FString> ZoneText;
	std::string ZoneKey = Game.text("zone " + std::string(TCHAR_TO_UTF8(*Zone)));
	// An LMP quest map has no text of its own: its ground's campaign zone's (z3q1 on zone3Obr: gz3g, the Foothills),
	// not its id (GitHub #189).
	if (ZoneKey.empty() && Z)
		if (const FString Ground = EISideQuests::GroundZone(W, *Z); !Ground.IsEmpty()) ZoneKey = Game.text("zone " + EIUnreal::Utf8(Ground));
	FString(UTF8_TO_TCHAR(ZoneKey.c_str())).ParseIntoArray(ZoneText, TEXT("\n"), false);
	Title = ZoneText.IsEmpty() || ZoneText[0].TrimStartAndEnd().IsEmpty() ? Zone : ZoneText[0].TrimStartAndEnd();
	FString Paragraph;
	for (int32 I = 1; I < ZoneText.Num(); ++I)
	{
		const FString L = ZoneText[I].TrimStartAndEnd();
		if (L.StartsWith(TEXT("#")))
		{
			break;  // _paragraph: up to the next directive
		}
		if (!L.IsEmpty())
		{
			Paragraph += (Paragraph.IsEmpty() ? TEXT("") : TEXT(" ")) + L;
		}
	}
	ZoneLines.Add(Paragraph);
	++TextRevision;
	AllAreas = C.questAreas;
	ZoneBar.setPos(0.0f);
	// The first row: the village's last given quest, else the last row shown.
	const FString Want = Mode == EMode::Village && Script ? Script->LastQuest : LastRow;
	int32 First = 0;
	for (int32 I = 0; I < Quests.Num(); ++I)
	{
		if (Quests[I].Equals(Want, ESearchCase::IgnoreCase))
		{
			First = I;
		}
	}
	SelectRow(First);
}

std::map<int, float> SEIZoneObjectives::SelectedStates() const
{
	std::map<int, float> States;
	UWorld* W = World.Get();
	UEIScriptSubsystem* Script = W ? UEIScriptSubsystem::Get(W) : nullptr;
	if (!Script || !Quests.IsValidIndex(Sel)) return States;
	const std::string Qs = TCHAR_TO_UTF8(*Quests[Sel]);
	const auto RowZone = RowZones.find(Qs);
	if (RowZone == RowZones.end()) return States;
	const std::string Prefix = "q." + RowZone->second + "." + Qs + ".";
	for (const auto& [N, O] : Script->QuestDoc(Qs).objectives)
	{
		States[N] = Script->Var(Prefix + std::to_string(N));
	}
	return States;
}

void SEIZoneObjectives::SelectRow(int32 Index)
{
	UWorld* W = World.Get();
	UEIGameDataSubsystem* Data = W ? UEIGameDataSubsystem::Get(W) : nullptr;
	UEIScriptSubsystem* Script = W ? UEIScriptSubsystem::Get(W) : nullptr;
	Desc.clear();
	DescStates.clear();
	++TextRevision;
	Areas.clear();
	if (Quests.IsEmpty() || !Data || !Data->IsOpen() || !Script)
	{
		Sel = -1;
		return;
	}
	Sel = FMath::Clamp(Index, 0, Quests.Num() - 1);
	if (Top + ei::objectives::Rows <= Sel)
	{
		Top = Sel - (ei::objectives::Rows - 1);
	}
	if (Sel < Top)
	{
		Top = Sel;
	}
	const FString Q = Quests[Sel];
	LastRow = Q;
	const std::string Qs = TCHAR_TO_UTF8(*Q);
	ei::GameData& Game = Data->Game();
	const ei::play::QuestDoc& Doc = Script->QuestDoc(Qs);
	const ei::sidequests::Quest* Side = EISideQuests::Find(W, Q);
	const std::string Prefix = "q." + RowZones.at(Qs) + "." + Qs + ".";
	std::map<int, float> States;
	for (const auto& [N, O] : Doc.objectives)
	{
		States[N] = Script->Var(Prefix + std::to_string(N));
	}
	float Exp = 0.0f, Money = 0.0f;
	EISideQuests::ObjectiveReward(W, Q, Exp, Money);  // the one lookup the LMP completion pays by (PAR-2939828)
	auto Str = [&Game](const char* Key) { std::string T = Game.text(std::string("string ") + Key); return std::string(TCHAR_TO_UTF8(*FString(UTF8_TO_TCHAR(T.c_str())).TrimStartAndEnd())); };
	Desc = ei::objectives::description(Doc, Exp, Money, {Str("obj_cost_exp"), Str("obj_cost_money"), Str("obj_completed"), Str("obj_failed")}, States);
	DescStates = States;
	++TextRevision;
	DescBar.setPos(0.0f);
	const std::vector<ei::Vec2> Empty;
	const auto It = AllAreas.find(Qs);
	Areas = ei::objectives::areaPoints(It != AllAreas.end() ? It->second : Empty, Side ? Side->places : Empty, SectorsX, SectorsY);
}

void SEIZoneObjectives::Back(const TCHAR* Path)
{
	Sound(Path);
	Close();
	if (OnBack)
	{
		OnBack();
	}
}

void SEIZoneObjectives::Travel()
{
	if (!bMayConfirm)
	{
		return;  // zone_objectives.gd: Enter and an entrance's double click are the leader's
	}
	Sound(TEXT("tutorial\\ok"));
	if (!CanTravel())
	{
		return;
	}
	const ei::objectives::Entrance E = Entrances[size_t(EntranceSel)];
	Close();
	if (OnConfirm)
	{
		OnConfirm(Zone, E.n, E.hours);
	}
}

ei::objectives::HitAt SEIZoneObjectives::HitAt(const FVector2f& P) const
{
	return ei::objectives::hit(P.X, P.Y, Mode == EMode::Travel, CanTravel(), Mode == EMode::Village && Zones.Num() > 1, Top, Quests.Num(), Entrances, Areas);
}

void SEIZoneObjectives::ClickAt(const FVector2f& P)
{
	if (!bUp)
	{
		return;
	}
	for (ei::hud::ScrollBar* B : {&ListBar, &DescBar, &ZoneBar})
	{
		if (B->maxPos > 0.0f && B->press(P.X, P.Y))
		{
			return;
		}
	}
	const ei::objectives::HitAt H = HitAt(P);
	switch (H.what)
	{
	case ei::objectives::Hit::Ok:
		Travel();
		break;
	case ei::objectives::Hit::Close:
		Back(TEXT("tutorial\\ok"));
		break;
	case ei::objectives::Hit::Back:
		Back(TEXT("messbox\\cancel"));
		break;
	case ei::objectives::Hit::Prev:
	case ei::objectives::Hit::Next:
		// Cases 2 / 3: the next zone, everything refilled, no sound.
		ZoneIndex = (ZoneIndex + (H.what == ei::objectives::Hit::Next ? 1 : -1) + Zones.Num()) % FMath::Max(Zones.Num(), 1);
		Fill(Zones[ZoneIndex]);
		break;
	case ei::objectives::Hit::Row:
		Sound(TEXT("objectives\\select"));
		SelectRow(H.index);
		break;
	case ei::objectives::Hit::Entrance:
		if (Mode == EMode::Travel && Entrances[size_t(H.index)].ok)
		{
			Sound(TEXT("objectives\\enter"));
			EntranceSel = H.index;
		}
		else
		{
			Sound(TEXT("messbox\\cancel"));
		}
		break;
	default:
		break;
	}
}

FVector2f SEIZoneObjectives::ControlPoint(int32 Control) const
{
	auto Centre = [](const ei::hud::Rect& R) { return FVector2f(R.x + R.w * 0.5f, R.y + R.h * 0.5f); };
	if (Control == 0)
	{
		return Centre(Mode == EMode::Travel ? ei::objectives::OkRect : ei::objectives::CloseRect);
	}
	if (Control == 1)
	{
		return Centre(ei::objectives::BackRect);
	}
	const size_t E = size_t(Control - 2);
	return E < Entrances.size() ? FVector2f(Entrances[E].at.x + Entrances[E].dir.x * 10.0f, Entrances[E].at.y + Entrances[E].dir.y * 10.0f) : FVector2f(-1.0f, -1.0f);
}

FVector2f SEIZoneObjectives::ToPoints(const FGeometry& G, const FVector2f& Local) const
{
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const FVector2f P = Local * G.Scale;
	return FVector2f(F.toX(P.X), F.toY(P.Y));
}

void SEIZoneObjectives::Tick(const FGeometry& G, const double CurrentTime, const float DeltaTime)
{
	SLeafWidget::Tick(G, CurrentTime, DeltaTime);
	if (!bUp)
	{
		return;
	}
	Clock += DeltaTime;
	if (Frame.IsValid() && GreyBrush.GetResourceObject() != Frame->Grey.Get())
	{
		GreyBrush.SetResourceObject(Frame->Grey.Get());
	}
	// AUD-d866fb5: the selected quest's objectives changed while the page is open (a guest's states from the host): its
	// description follows, where it was scrolled, as the parent row already does.
	if (Sel >= 0 && SelectedStates() != DescStates)
	{
		const float DescPos = DescBar.pos;
		SelectRow(Sel);
		DescBar.setPos(DescPos);
	}
	ListBar.maxPos = float(FMath::Max(0, Quests.Num() - ei::objectives::Rows));
	if (ListBar.held >= 2)
	{
		ListBar.hold(DeltaTime);
	}
	if (ListBar.held)
	{
		Top = int32(ListBar.pos);
	}
	else
	{
		ListBar.setPos(float(Top));
	}
	DescBar.maxPos = FMath::Max(0.0f, DescHeight - DescBar.rect.h);
	ZoneBar.maxPos = FMath::Max(0.0f, ZoneHeight - ZoneBar.rect.h);
	for (ei::hud::ScrollBar* B : {&DescBar, &ZoneBar})
	{
		if (B->held >= 2)
		{
			B->hold(DeltaTime);
		}
	}
}

int32 SEIZoneObjectives::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle&, bool) const
{
	if (!bUp)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FVector2f Size = G.GetLocalSize() * Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const float K = F.k;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	auto Px = [&](float X, float Y, float W, float H) { return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale)); };
	auto At = [&](float X, float Y, float W, float H) { return Px(F.x(X), F.y(Y), W * K, H * K); };
	// The frozen, greyed frame.
	if (GreyBrush.GetResourceObject())
	{
		FSlateDrawElement::MakeBox(Out, Layer, Px(0.0f, 0.0f, Size.X, Size.Y), &GreyBrush);
	}
	else
	{
		FSlateDrawElement::MakeBox(Out, Layer, Px(0.0f, 0.0f, Size.X, Size.Y), White, ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.6f));
	}
	// A textured polygon: 800-space points, UVs in 256ths of the flipped sheet.
	auto Poly = [&](const FSlateBrush& Brush, const TArray<FVector2f>& Pts, const TArray<FVector2f>& Uvs, const TArray<SlateIndex>& Idx, int32 Lr, const FColor& Tint)
	{
		if (!Brush.GetResourceObject())
		{
			return;
		}
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
		TArray<FSlateVertex> V;
		for (int32 I = 0; I < Pts.Num(); ++I)
		{
			V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(Pts[I].X), Abs.Y + F.y(Pts[I].Y)),
				FVector2f(Uvs[I].X / 256.0f, 1.0f - Uvs[I].Y / 256.0f), Tint));
		}
		FSlateDrawElement::MakeCustomVerts(Out, Lr, Handle, V, Idx, nullptr, 0, 0);
	};
	auto Sprite = [&](const FSlateBrush& Brush, const ei::hud::Rect& R, const float* Uv, int32 Lr, const FColor& Tint)
	{
		Poly(Brush, {{R.x, R.y}, {R.x + R.w, R.y}, {R.x + R.w, R.y + R.h}, {R.x, R.y + R.h}},
			{{Uv[0], Uv[1]}, {Uv[2], Uv[1]}, {Uv[2], Uv[3]}, {Uv[0], Uv[3]}}, {0, 1, 2, 0, 2, 3}, Lr, Tint);
	};
	for (int32 I = 0; I < 4; ++I)
	{
		const ei::hud::Rect& P = ei::objectives::Panels[I];
		FSlateDrawElement::MakeBox(Out, Layer + 1, At(P.x, P.y, P.w, P.h), White, ESlateDrawEffect::None, ObjPanel);
		if (SaveloadBrush.GetResourceObject())
		{
			const ei::hud::Rect& Fr = ei::objectives::Frames[I];
			for (const ei::talk::Quad& Q : ei::talk::frameQuads({Fr.x, Fr.y, Fr.w, Fr.h}))
			{
				Poly(SaveloadBrush, {{Q.x[0], Q.y[0]}, {Q.x[1], Q.y[1]}, {Q.x[2], Q.y[2]}, {Q.x[3], Q.y[3]}},
					{{Q.u[0], Q.v[0]}, {Q.u[1], Q.v[1]}, {Q.u[2], Q.v[2]}, {Q.u[3], Q.v[3]}}, {0, 1, 2, 0, 2, 3}, Layer + 2, FColor::White);
			}
		}
	}
	// The buttons by mode.
	if (Mode != EMode::Travel)
	{
		Sprite(SaveloadBrush, ei::objectives::CloseRect, ei::objectives::OkUv, Layer + 2, FColor::White);
		if (Mode == EMode::Village && Zones.Num() > 1)
		{
			Sprite(SaveloadBrush, ei::objectives::PrevRect, ei::objectives::PrevUv, Layer + 2, FColor::White);
			Sprite(SaveloadBrush, ei::objectives::NextRect, ei::objectives::NextUv, Layer + 2, FColor::White);
		}
	}
	else
	{
		if (CanTravel())
		{
			Sprite(SaveloadBrush, ei::objectives::OkRect, ei::objectives::OkUv, Layer + 2, FColor::White);
		}
		Sprite(SaveloadBrush, ei::objectives::BackRect, ei::objectives::BackUv, Layer + 2, FColor::White);
	}
	const int32 FontPx = ei::camp::fontPx(1, K);
	const FSlateFontInfo Font = EIUIFont::Info(FontPx);
	const float LineH = EIUIFont::LineHeight(FontPx) / K;
	const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(K));
	auto Label = [&](const FString& S, float X, float Y, float W, float H, const FLinearColor& C, bool bCentre, int32 Lr)
	{
		const float Tw = ObjWidth(S, Font);
		const float X0 = bCentre ? F.x(X) + (W * K - Tw) * 0.5f : F.x(X);
		const float Y0 = F.y(Y) + (H - LineH) * 0.5f * K;
		FSlateDrawElement::MakeText(Out, Lr, Px(X0 + Shadow, Y0 + Shadow, Tw + 8.0f, LineH * 2.0f * K), S, Font, ESlateDrawEffect::None, EIUIFont::ShadowColor);
		FSlateDrawElement::MakeText(Out, Lr + 1, Px(X0, Y0, Tw + 8.0f, LineH * 2.0f * K), S, Font, ESlateDrawEffect::None, C);
	};
	// The quest rows.
	UWorld* W = World.Get();
	UEIGameDataSubsystem* Data = W ? UEIGameDataSubsystem::Get(W) : nullptr;
	UEIScriptSubsystem* Script = W ? UEIScriptSubsystem::Get(W) : nullptr;
	for (int32 Row = 0; Row < ei::objectives::Rows && Top + Row < Quests.Num(); ++Row)
	{
		const int32 I = Top + Row;
		const float Y = 30.0f + 24.0f * float(Row);
		if (I == Sel)
		{
			FSlateDrawElement::MakeBox(Out, Layer + 3, At(60.0f, Y, 310.0f, 24.0f), White, ESlateDrawEffect::None, ObjBar);
		}
		const std::string Q = EIUnreal::Utf8(Quests[I]);
		const int32 St = Script ? int32(Script->Var("q." + RowZones.at(Q) + "." + Q)) : 0;
		if (St == 2 || St == 3)
		{
			const float U = St == 2 ? 68.0f : 0.0f;
			const float Uv[4] = {4.0f + U, 164.0f, 72.0f + U, 252.0f};
			Sprite(CrossBrush, {62.0f, Y + 1.0f, 17.0f, 22.0f}, Uv, Layer + 4, FColor::White);
		}
		// The quest document's first line, else the id.
		const std::string& DocTitle = Script ? Script->QuestDoc(TCHAR_TO_UTF8(*Quests[I])).title : std::string();
		FString RowTitle = DocTitle.empty() ? Quests[I] : FString(UTF8_TO_TCHAR(DocTitle.c_str()));
		// One line clipped at the column's edge.
		while (RowTitle.Len() > 1 && ObjWidth(RowTitle, Font) > 284.0f * K)
		{
			RowTitle.LeftChopInline(1);
		}
		Label(RowTitle, 86.0f, Y + 3.0f, 284.0f, 21.0f, ObjText, false, Layer + 5);
	}
	// The scroll bars ("Scrollbar" sprites, hidden while nothing scrolls).
	auto DrawBar = [&](const ei::hud::ScrollBar& B)
	{
		if (B.maxPos <= 0.0f)
		{
			return;
		}
		auto Tile = [&](const ei::hud::Rect& R, float U, float V, float UW, float VH, bool bFlip)
		{
			const float Uv[4] = {U, bFlip ? V + VH : V, U + UW, bFlip ? V : V + VH};
			Sprite(ScrollBrush, R, Uv, Layer + 5, FColor::White);
		};
		Tile(B.trackRect(), 8, 4, 24, 248, false);
		Tile(B.upRect(), 40, 128, 40, 48, true);
		Tile(B.downRect(), 40, 128, 40, 48, false);
		Tile(B.thumbRect(), 40, 8, 40, 112, false);
	};
	DrawBar(ListBar);
	DrawBar(DescBar);
	DrawBar(ZoneBar);
	// The zone picture, the quest's areas and the entrances.
	if (PicBrush.GetResourceObject())
	{
		Sprite(PicBrush, PicRect.rect, PicRect.uv, Layer + 3, FColor::White);
	}
	const float A2 = 0.6f + 0.4f * FMath::Cos(Clock * 5.0f), A1 = 0.5f + 0.3f * FMath::Cos(Clock * 2.5f);
	for (const ei::Vec2& A : Areas)
	{
		const float Uv[4] = {0.0f, 0.0f, 128.0f, 128.0f};
		Sprite(CrossBrush, {A.x - 10.0f, A.y - 10.0f, 20.0f, 20.0f}, Uv, Layer + 4, FLinearColor(1.0f, 0.0f, 0.0f, A2).ToFColor(false));
	}
	for (int32 I = 0; I < int32(Entrances.size()); ++I)
	{
		const ei::objectives::Entrance& E = Entrances[size_t(I)];
		const bool bOn = I == EntranceSel;
		const FColor Col = bOn ? FLinearColor(1.0f, 1.0f, 1.0f, A2).ToFColor(false) : FColor(0xc8, 0xc8, 0xc8, uint8(A1 * 255.0f));
		const float U = bOn || E.ok ? 0.0f : -32.0f;
		const auto T = ei::objectives::triangle(E.at, E.dir, bOn ? 1.2f : 1.0f);
		Poly(SaveloadBrush, {{T[0].x, T[0].y}, {T[1].x, T[1].y}, {T[2].x, T[2].y}}, {{240.0f + U, 226.0f}, {227.0f + U, 254.0f}, {253.0f + U, 254.0f}}, {0, 1, 2}, Layer + 5, Col);
	}
	Label(Title, 410.0f, 385.0f, 340.0f, 20.0f, ObjTitle, true, Layer + 6);
	// The wrapped description and zone text, kept while the texts and the font size stay (AUD-cfce864).
	if (RowsRevision != TextRevision || RowsPx != FontPx || RowsK != K)
	{
		DescRows.Reset();
		for (const ei::objectives::Line& L : Desc)
		{
			if (L.empty())
			{
				DescRows.AddDefaulted();
				continue;
			}
			for (const FObjRow& R : ObjWrap(L, 310.0f * K, Font))
			{
				TArray<FTextPiece>& Row = DescRows.AddDefaulted_GetRef();
				for (const FObjPiece& P : R) Row.Add({P.Text, P.Color, P.X, ObjWidth(P.Text, Font)});
			}
		}
		ZoneRows.Reset();
		for (const FString& S : ZoneLines)
		{
			for (const FObjRow& R : ObjWrap({{std::string(TCHAR_TO_UTF8(*S)), 0xe4d7a7u}}, 310.0f * K, Font))
			{
				FString Row;
				for (const FObjPiece& P : R)
				{
					Row += (Row.IsEmpty() ? TEXT("") : TEXT(" ")) + P.Text;
				}
				ZoneRows.Add(Row);
			}
		}
		RowsRevision = TextRevision;
		RowsPx = FontPx;
		RowsK = K;
		++TextLayouts;
	}
	// The description, clipped to its box and scrolled; a row outside the box draws nothing.
	{
		Out.PushClip(FSlateClippingZone(At(60.0f, 190.0f, 314.0f, 320.0f)));
		float Y = 190.0f - DescBar.pos;
		for (const TArray<FTextPiece>& R : DescRows)
		{
			if (Y + LineH >= 190.0f && Y <= 190.0f + 320.0f)
			{
				for (const FTextPiece& P : R)
				{
					const float X = F.x(60.0f) + P.X;
					FSlateDrawElement::MakeText(Out, Layer + 6, Px(X + Shadow, F.y(Y) + Shadow, P.W + 8.0f, LineH * 2.0f * K), P.Text, Font, ESlateDrawEffect::None, EIUIFont::ShadowColor);
					FSlateDrawElement::MakeText(Out, Layer + 7, Px(X, F.y(Y), P.W + 8.0f, LineH * 2.0f * K), P.Text, Font, ESlateDrawEffect::None, P.Color);
					DescTextDraws += 2;
				}
			}
			Y += LineH;
		}
		DescHeight = Y + DescBar.pos - 190.0f;
		Out.PopClip();
	}
	// The zone's text, centred, wrapped, scrolled.
	{
		Out.PushClip(FSlateClippingZone(At(420.0f, 405.0f, 310.0f, 110.0f)));
		float Y = 405.0f - ZoneBar.pos;
		for (const FString& Row : ZoneRows)
		{
			if (Y + LineH >= 405.0f && Y <= 405.0f + 110.0f)
			{
				Label(Row, 420.0f, Y, 310.0f, LineH, ObjText, true, Layer + 6);
			}
			Y += LineH;
		}
		ZoneHeight = Y + ZoneBar.pos - 405.0f;
		Out.PopClip();
	}
	// The hovered control's tip.
	const ei::objectives::HitAt H = HitAt(Pointer);
	const int32 TipId = H.what == ei::objectives::Hit::Ok ? 80100 : H.what == ei::objectives::Hit::Back ? 80101 : H.what == ei::objectives::Hit::Close ? 80102
		: H.what == ei::objectives::Hit::Prev ? 80200 : H.what == ei::objectives::Hit::Next ? 80201 : H.what == ei::objectives::Hit::Row ? 80111
		: H.what == ei::objectives::Hit::Entrance ? 80110 : H.what == ei::objectives::Hit::Area ? 80112 : 0;
	// ZoneObjectives._get_tooltip: the edition's whole tip (its title and description).
	EITip::Update(Tip, FVector2f(F.x(Pointer.X), F.y(Pointer.Y)),
		TipId && Data && Data->IsOpen() ? Data->TipText(FString::Printf(TEXT("tip %d"), TipId)) : FString());
	EITip::Paint(Out, Layer + 8, Px, Size, Tip);
	// The screen's hint (TutorialPanel in ZoneObjectives: the default layout,
	// 320 units at most from x 54, its bottom above the bottom 168 / 600; here
	// scaled by the height as the HUD's, for high resolutions).
	Hint.Update(World.Get(), true);
	EITutorial::FLayout HL;
	HL.K = FMath::Max(1.0f, Size.Y / 600.0f);
	HL.Width = FMath::Min(320.0f, (Size.X - 24.0f) / HL.K);
	HL.X = FMath::Clamp(54.0f * HL.K, 8.0f, Size.X - HL.Width * HL.K - 8.0f);
	HL.Bottom = Size.Y - FMath::Max(110.0f, Size.Y * 168.0f / 600.0f);
	Hint.Card = EITutorial::Lay(Hint.Hints, HL, EITutorial::DeviceFor(World.Get()));  // its help label for the device in use
	return EITutorial::Paint(Out, G, Layer + 10, Hint.Card);
}

FReply SEIZoneObjectives::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	EITip::Press(Tip);  // TipLayer: a press hides the tip
	if (E.GetEffectingButton() == EKeys::LeftMouseButton && !Hint.Click(World.Get(), G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale))
	{
		ClickAt(ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition())));
	}
	return FReply::Handled();
}

FReply SEIZoneObjectives::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
	ListBar.held = DescBar.held = ZoneBar.held = 0;
	return bUp ? FReply::Handled() : FReply::Unhandled();
}

FReply SEIZoneObjectives::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	Pointer = ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition()));
	for (ei::hud::ScrollBar* B : {&ListBar, &DescBar, &ZoneBar})
	{
		if (B->held == 1)
		{
			B->drag(Pointer.Y);
			if (B == &ListBar)
			{
				Top = int32(B->pos);
			}
		}
	}
	return FReply::Handled();
}

FReply SEIZoneObjectives::OnMouseWheel(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	const FVector2f P = ToPoints(G, G.AbsoluteToLocal(E.GetScreenSpacePosition()));
	const float D = -E.GetWheelDelta();
	if (ei::objectives::DescBar.contains(P.X, P.Y))
	{
		DescBar.setPos(DescBar.pos + 20.0f * D);
	}
	else if (ei::objectives::ZoneBar.contains(P.X, P.Y))
	{
		ZoneBar.setPos(ZoneBar.pos + 20.0f * D);
	}
	else if (ei::hud::Rect{60, 30, 314, 120}.contains(P.X, P.Y))
	{
		Top = FMath::Clamp(Top + int32(D), 0, FMath::Max(0, Quests.Num() - ei::objectives::Rows));
	}
	return FReply::Handled();
}

FReply SEIZoneObjectives::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	const FKey Key = E.GetKey();
	if (AEIPlayerController::OptionKeysNow(TEXT("tutorial_script")).Contains(Key))
	{
		Hint.Show(World.Get(), Mode == EMode::Travel ? TEXT("quest_global_map") : TEXT("quest_mission"), true);  // (1)
		return FReply::Handled();
	}
	if (Mode != EMode::Travel)
	{
		const AEIPlayerController* PC = World.IsValid() ? Cast<AEIPlayerController>(World->GetFirstPlayerController()) : nullptr;
		if (Key == EKeys::Enter || Key == EKeys::Escape)
		{
			Back(TEXT("tutorial\\ok"));
		}
		else if (QuestsKeyCloses(Key, PC && PC->DirectSelected(), AEIPlayerController::OptionKeysNow(TEXT("obj")),
			AEIPlayerController::OptionKeysNow(TEXT("direct_quests"))))
		{
			Back(TEXT("messbox\\ok"));  // the quests key closes it
		}
	}
	else if (Key == EKeys::Escape)
	{
		Back(TEXT("messbox\\cancel"));
	}
	else if (Key == EKeys::Enter)
	{
		Travel();
	}
	if (Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::PageUp || Key == EKeys::PageDown)
	{
		Sound(TEXT("objectives\\select"));
		const int32 D = Key == EKeys::Up ? -1 : Key == EKeys::Down ? 1 : Key == EKeys::PageUp ? -ei::objectives::Rows : ei::objectives::Rows;
		SelectRow(Sel + D);
	}
	return FReply::Handled();
}
