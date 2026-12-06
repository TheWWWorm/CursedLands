// ui/action_strip.gd and ui/village_name.gd on the battle HUD: the left strip's
// Follow and Use/Steal cells, and a village person's name under the pointer.
#include "EIBriefings.h"
#include "EICoopSessionPlayerController.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_hud.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "EIUIFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"

namespace
{
constexpr float StripCell = 40.0f, StripBottom = 470.0f;
}

UTexture2D* AEIHUD::StripIcon(const TCHAR* Name)
{
	if (TObjectPtr<UTexture2D>* Found = StripIcons.Find(Name))
	{
		return *Found;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UTexture2D* T = nullptr;
	if (Data && Data->IsOpen())
	{
		const ei::Image Image = Data->Game().loadImage(TCHAR_TO_UTF8(Name));
		if (Image.valid()) T = EIUnreal::MakeTexture(Image, true, false);
	}
	StripIcons.Add(Name, T);
	return T;
}

UTexture2D* AEIHUD::StripGlow(const TCHAR* Name)
{
	if (TObjectPtr<UTexture2D>* Found = StripGlows.Find(Name))
	{
		return *Found;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UTexture2D* T = nullptr;
	if (Data && Data->IsOpen())
	{
		ei::Image Image = Data->Game().loadImage(TCHAR_TO_UTF8(Name));
		if (Image.valid())
		{
			// COLOR = vec4(vec3(64.0 / 255.0), step(0.5, a)) in an additive pass: 0x40 on the screen
			// where opaque. The canvas encodes what it draws for display: 12 here adds 64 there.
			Image.mips.resize(1);
			std::vector<uint8_t>& Bytes = Image.mips[0];
			for (size_t I = 0; I + 3 < Bytes.size(); I += 4)
			{
				const uint8_t Add = Bytes[I + 3] >= 128 ? 12 : 0;
				Bytes[I] = Bytes[I + 1] = Bytes[I + 2] = Add;
				Bytes[I + 3] = 255;
			}
			T = EIUnreal::MakeTexture(Image, false, true);
		}
	}
	StripGlows.Add(Name, T);
	return T;
}

int32 AEICampaignViewController::FieldStripCells() const
{
	// action_strip.gd _process on every seat (CL-463; action_strip.gd:66-74): the selection's valid units; exactly one,
	// living, shows Follow and Use/Steal, any other selection Follow alone. AEIHUD::StripCells had a host branch (its
	// Selection(), DirectSelected) and a guest branch (its HUD selection's records, its raw view mode) with the same
	// results. A direct view shows the strip too, as Godot's (its strip asks no view; Q-57, owner 2026-11-29); both
	// branches had hidden it there.
	TArray<TPair<uint64, bool>> Units;
	SeatSelectedStates(Units);
	return Units.IsEmpty() ? 0 : Units.Num() == 1 && Units[0].Value ? 2 : 1;
}

int32 AEICampaignViewController::FieldStripScienceLevel() const
{
	// action_strip.gd _get_tooltip on every seat (CL-472): _hero() is selected[0] while it lives (action_strip.gd:83-87),
	// its level Skills.unit_level(u, "science") (action_strip.gd:122). AEIHUD::ActionStripTip had read a guest's party
	// record and the host's first selected unit by two branches.
	TArray<TPair<uint64, bool>> Units;
	SeatSelectedStates(Units);
	return Units.IsEmpty() || !Units[0].Value ? -1 : SeatUnitScience(Units[0].Key);
}

int32 AEIHUD::StripCells(APlayerController* PC) const
{
	// The seat's cells, drawn, clicked and tipped by one rule on every seat (FieldStripCells, CL-463).
	const auto* Field = Cast<AEICampaignViewController>(PC);
	return Field ? Field->FieldStripCells() : 0;
}

void AEIHUD::DrawActionStrip(APlayerController* PC, float)
{
	// The strip's cells are in the 800 x 600 frame's points.
	const float Scale = Canvas->ClipY / 600.0f;
	const int32 Cells = StripCells(PC);
	StripShown = Cells;
	if (!Cells) return;
	const auto* Field = CastChecked<AEICampaignViewController>(PC);
	static const TCHAR* const Names[2] = {TEXT("skill0011"), TEXT("skill0009")};
	for (int32 I = 0; I < Cells; ++I)
	{
		UTexture2D* Icon = StripIcon(Names[I]);
		if (!Icon)
		{
			continue;
		}
		// A click selects the cell: scale 1.15 and the 0x40 specular.
		const bool bOn = I == 0 ? Field->StripFollowOn() : Field->StripScienceOn();
		const std::array<ei::hud::Vertex, 30> Plate = ei::hud::stripPlate(I, bOn);
		TArray<FCanvasUVTri> Triangles;
		Triangles.Reserve(10);
		for (size_t V = 0; V + 2 < Plate.size(); V += 3)
		{
			FCanvasUVTri Tri;
			Tri.V0_Pos = FVector2D(Plate[V].x, Plate[V].y) * Scale;
			Tri.V1_Pos = FVector2D(Plate[V + 1].x, Plate[V + 1].y) * Scale;
			Tri.V2_Pos = FVector2D(Plate[V + 2].x, Plate[V + 2].y) * Scale;
			Tri.V0_UV = FVector2D(Plate[V].u, Plate[V].v);
			Tri.V1_UV = FVector2D(Plate[V + 1].u, Plate[V + 1].v);
			Tri.V2_UV = FVector2D(Plate[V + 2].u, Plate[V + 2].v);
			Tri.V0_Color = Tri.V1_Color = Tri.V2_Color = FLinearColor::White;
			Triangles.Add(Tri);
		}
		FCanvasTriangleItem Figure(Triangles, Icon->GetResource());
		Figure.BlendMode = SE_BLEND_Translucent;
		DrawUiItem(Figure);
		if (bOn)
		{
			if (UTexture2D* Glow = StripGlow(Names[I]))
			{
				FCanvasTriangleItem Add(Triangles, Glow->GetResource());
				Add.BlendMode = SE_BLEND_Additive;
				DrawUiItem(Add);
			}
		}
	}
}

void AEIHUD::ActionStripTip(APlayerController* PC)
{
	// ActionStrip._get_tooltip: tip 10510 with its key; "<Science> <level>", tip 10511.
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	float MX = 0.0f, MY = 0.0f;
	const float Scale = Canvas->ClipY / 600.0f;
	const int32 Cells = StripCells(PC);
	// The seat's one pointer and level rule (FieldPointerAt, FieldStripScienceLevel; CL-472).
	const auto* Field = Cast<AEICampaignViewController>(PC);
	if (!Cells || !Field || !Data || !Data->IsOpen() || !Field->FieldPointerAt(MX, MY) || MX < 0.0f || MX >= StripCell * Scale)
	{
		return;
	}
	for (int32 I = 0; I < Cells; ++I)
	{
		const float Top = (StripBottom - StripCell * float(I)) * Scale;
		if (MY < Top || MY >= Top + StripCell * Scale)
		{
			continue;
		}
		FString Tip;
		if (I == 0)
		{
			Tip = TipWithKey(Data->TipText(TEXT("tip 10510")), TEXT("follow"));
		}
		else
		{
			const int32 Level = Field->FieldStripScienceLevel();
			if (Level < 0) return;
			FString Title, Rest;
			Data->TextLine(TEXT("perk science")).Split(TEXT("\n"), &Title, &Rest);
			Title = Title.IsEmpty() ? Data->TextLine(TEXT("perk science")) : Title;
			Tip = TipWithKey(FString::Printf(TEXT("%s %d\n%s"), *Title.TrimStartAndEnd(), Level, *Data->TipText(TEXT("tip 10511"))), TEXT("use_science"));
		}
		Tip.ParseIntoArray(TipLines, TEXT("\n"), true);
		return;
	}
}

int32 AEIHUD::StripCellAt(float X, float Y, float Scale) const
{
	APlayerController* PC = PlayerOwner.Get();
	if (!PC || X < 0.0f || X >= StripCell * Scale) return -1;
	const int32 Cells = StripCells(PC);
	for (int32 I = 0; I < Cells; ++I)
	{
		const float Top = (StripBottom - StripCell * float(I)) * Scale;
		if (Y >= Top && Y < Top + StripCell * Scale) return I;
	}
	return -1;
}

bool AEIHUD::ClickActionStrip(float X, float Y, float Scale)
{
	// action_strip.gd _gui_input's press: it captures the strip; the release picks the cell (ReleaseHud, AUD-d8ae6e0).
	StripHeld = StripCellAt(X, Y, Scale);
	return StripHeld >= 0;
}

bool AEIHUD::ReleaseHud(float X, float Y, bool bHasPointer)
{
	if (StripHeld < 0) return false;
	StripHeld = -1;
	APlayerController* PC = PlayerOwner.Get();
	int32 W = 0, H = 0;
	if (PC) PC->GetViewportSize(W, H);
	// A release off the strip ends the press and arms nothing; over a cell, that cell acts.
	const int32 I = bHasPointer && H > 0 ? StripCellAt(X, Y, float(H) / 600.0f) : -1;
	if (I < 0) return true;
	// action_strip.gd _gui_input on every seat (FieldStripClick, CL-447: the host's cells had armed with no check).
	if (auto* Seat = Cast<AEICampaignViewController>(PlayerOwner.Get()))
		Seat->FieldStripClick(I == 0 ? EIFieldTargetMode::Follow : EIFieldTargetMode::Science);
	++StripClicks;
	return true;
}

void AEIHUD::DrawVillageName(AEICampaignViewController* PC)
{
	// VillageName: over a living unit ready to talk, its "pers" title, centred in 250 units above the pointer; units
	// without an entry get no label. One rule on every seat (CL-363: FieldVillageName), the pointer not over the
	// interface (gui_get_hovered_control).
	VillageNameShown.Reset();
	FString Title;
	float MX = 0.0f, MY = 0.0f;
	if (PC && PC->FieldVillageName(Title, MX, MY) && !CursorOverHud(MX, MY, Canvas->ClipX, Canvas->ClipY)) DrawVillageNameAt(Title, MX, MY);
}

void AEIHUD::DrawVillageNameAt(const FString& Title, float MX, float MY)
{
	if (!PanelText.IsValid() || !FSlateApplication::IsInitialized())
	{
		return;
	}
	// font 1 of the interface, its 1 px shadow, as every 800 x 600 text.
	const float K = Canvas->ClipY / 600.0f;
	const FSlateFontInfo NameFont = EIUIFont::Info(FMath::RoundToInt(800.0f * K * 0.01867f));
	const float NameW = float(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Title, NameFont).X);
	AddPanelText(Title, EIUIFont::TextColor, FVector2f(MX - NameW * 0.5f, MY - 20.0f * K), NameFont, 1.0f);
	VillageNameShown = Title;
	VillageNameSeen = Title;
}
