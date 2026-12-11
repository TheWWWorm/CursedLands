#pragma once
// The arena HUD's type, colours and drawn controls (ArenaHudPanel, ArenaRoundButton,
// ArenaAllianceBadge, ArenaItemSlot, ArenaInfoPanel, ArenaStars): everything is
// stroked or rasterized at its displayed scale.
#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Styling/SlateTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

class AEIArenaGameMode;
class FSlateWindowElementList;
class UTexture2D;

namespace EIArenaUi
{
FLinearColor Hex(uint32 Rgb, float Alpha = 1.f);
inline FLinearColor Paper() { return Hex(0xf0eadc); }
inline FLinearColor Gold() { return Hex(0xd6b66f); }
inline FLinearColor Muted() { return Hex(0xb7c0bd); }
inline FLinearColor SnowAccent() { return Hex(0xf2d58f); }
inline FLinearColor OutlineInk() { return Hex(0x222222); }
FLinearColor Tribe(const FString& Key);

// Liberation Sans / Serif, as the Godot HUD's theme; px are logical HUD pixels.
FSlateFontInfo Sans(int32 Px, int32 Outline = 0, const FLinearColor& Edge = FLinearColor::Transparent);
FSlateFontInfo Bold(int32 Px, int32 Outline = 0, const FLinearColor& Edge = FLinearColor::Transparent);
FSlateFontInfo Serif(int32 Px, int32 Outline = 0, const FLinearColor& Edge = FLinearColor::Transparent);
FVector2D Measure(const FString& Text, const FSlateFontInfo& Font);

// ArenaCreatureCard.style: 1 px border, radius 2. Cached; lives for the process.
const FSlateBrush* StyleBrush(const FLinearColor& Fill, const FLinearColor& Border, float Radius = 2.f);
enum class EButton { Normal, Primary, Icon, Plain, Flat, Mode, ModeOn, Toggle, Tray, Option };
const FButtonStyle& ButtonStyle(EButton Kind);

// The bundled item picture, resampled to the size it is shown at.
const FSlateBrush* ItemBrush(const FString& Kind, int32 Pixels);
// ArenaPortraits: the 64 px render of a recruit's original model.
const FSlateBrush* PortraitBrush(int32 Family, int32 Rank);
bool ItemArtFound(const FString& Kind);
FString AssetRoot(const TCHAR* Sub);

// Stroke an icon of ei::arena::icons in a 24-unit square scaled to Rect.
void DrawIcon(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FString& Icon, const FSlateRect& Rect, const FLinearColor& Ink,
	const FLinearColor& Edge = FLinearColor::Transparent, float Glow = 0.f, const FLinearColor& GlowInk = FLinearColor::Transparent);
void DrawCircle(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FVector2D& Centre, float Radius, const FLinearColor& Fill);
void DrawRing(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FVector2D& Centre, float Radius, const FLinearColor& Ink, float Width);
void DrawArc(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FVector2D& Centre, float Radius, float From, float To, const FLinearColor& Ink, float Width);
void DrawCentredText(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FString& Text, const FVector2D& Baseline, const FSlateFontInfo& Font, const FLinearColor& Ink);
// ArenaHudPanel.draw_frame: the original save/load frame's strip around Rect.
void DrawFrame(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FSlateRect& Rect, float Width, UTexture2D* Strip);
UTexture2D* FrameTexture(const UObject* Context);
}

// An icon of ei::arena::icons at a fixed logical size.
class SEIArenaIcon : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaIcon) : _Size(22.f), _Ink(FLinearColor::White), _Edge(FLinearColor::Transparent), _Glow(0.f), _GlowInk(FLinearColor::Transparent) {}
		SLATE_ARGUMENT(FString, Icon) SLATE_ARGUMENT(float, Size) SLATE_ATTRIBUTE(FLinearColor, Ink) SLATE_ARGUMENT(FLinearColor, Edge) SLATE_ARGUMENT(float, Glow) SLATE_ARGUMENT(FLinearColor, GlowInk)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Size, Size); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	FString Icon; float Size = 22; TAttribute<FLinearColor> Ink; FLinearColor Edge, GlowInk; float Glow = 0;
};

// ArenaHudPanel: surface, and the original frame strip or an accent line.
class SEIArenaPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaPanel) : _Surface(FLinearColor(.045f, .06f, .065f, .94f)), _Edge(FLinearColor::Transparent), _Decorated(true), _Accented(false), _Pad(FMargin(12, 10)) {}
		SLATE_DEFAULT_SLOT(FArguments, Content) SLATE_ARGUMENT(UTexture2D*, Strip)
		SLATE_ARGUMENT(FLinearColor, Surface) SLATE_ARGUMENT(FLinearColor, Edge) SLATE_ARGUMENT(bool, Decorated) SLATE_ARGUMENT(bool, Accented) SLATE_ARGUMENT(FMargin, Pad)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	FLinearColor Surface, Edge; bool bDecorated = true, bAccented = false; TWeakObjectPtr<UTexture2D> Strip;
};

// ArenaInfoPanel: the small chamfered label.
class SEIArenaInfo : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaInfo) : _Accent(FLinearColor::White), _Highlighted(false) {}
		SLATE_DEFAULT_SLOT(FArguments, Content) SLATE_ARGUMENT(FLinearColor, Accent) SLATE_ATTRIBUTE(bool, Highlighted)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	FLinearColor Accent; TAttribute<bool> Highlighted;
};

// ArenaRoundButton._draw.
class SEIArenaRoundFace : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaRoundFace) : _Price(-1), _Progress(-1.f), _Enabled(true) {}
		SLATE_ARGUMENT(FString, Emblem) SLATE_ARGUMENT(FString, Value) SLATE_ARGUMENT(FString, Caption) SLATE_ARGUMENT(int32, Price) SLATE_ARGUMENT(float, Progress) SLATE_ARGUMENT(bool, Enabled) SLATE_ATTRIBUTE(bool, Active)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(80, 74); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	FString Emblem, Value, Caption; int32 Price = -1; float Progress = -1; bool bEnabled = true; TAttribute<bool> Active;
};

// ArenaAllianceBadge._draw.
class SEIArenaBadgeFace : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaBadgeFace) {} SLATE_ARGUMENT(FString, Key) SLATE_ARGUMENT(int32, Count) SLATE_ARGUMENT(TArray<int32>, Thresholds) SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(70, 50); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	FString Key; int32 Count = 0; TArray<int32> Thresholds;
};

// ArenaItemSlot._draw and its emblem.
class SEIArenaItemFace : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaItemFace) : _Size(40.f), _Tier(0), _Selected(false), _Equipped(false), _Attention(false), _Framed(false) {}
		SLATE_ARGUMENT(FString, Kind) SLATE_ARGUMENT(float, Size) SLATE_ARGUMENT(int32, Tier) SLATE_ARGUMENT(bool, Selected) SLATE_ARGUMENT(bool, Equipped) SLATE_ARGUMENT(bool, Attention) SLATE_ARGUMENT(bool, Framed)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Size, Size); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	FString Kind; float Size = 40; int32 Tier = 0; bool bSelected = false, bEquipped = false, bAttention = false, bFramed = false;
};

// The upgrade marker: U+21E7 is not in Liberation Sans.
// FlyingHP.readable_layout: a number and its flag labels from the original "numbers" picture,
// resampled to the displayed size. Anchor and view in viewport pixels; drawn in Geometry's frame.
namespace EIArenaUi { void DrawFlyingNumber(class AEIArenaGameMode* Mode, const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FVector2D& Anchor, const FVector2D& View, int32 Number, int32 Flags, float AgeMs, bool bParty); }

class SEIArenaCheck : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaCheck) {} SLATE_END_ARGS()
	void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }
	FVector2D ComputeDesiredSize(float) const override { return FVector2D(10, 10); }
	int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
};

class SEIArenaUpArrow : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaUpArrow) {} SLATE_END_ARGS()
	void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(22, 24); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
};
// A brush at its allotted size: item art, portraits.
class SEIArenaImage : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaImage) : _Brush(nullptr) {} SLATE_ARGUMENT(const FSlateBrush*, Brush) SLATE_ARGUMENT(TFunction<const FSlateBrush*()>, BrushLambda) SLATE_END_ARGS()
	void Construct(const FArguments& Args) { Brush = Args._Brush; Getter = Args._BrushLambda; SetVisibility(EVisibility::HitTestInvisible); }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(32, 32); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	const FSlateBrush* Brush = nullptr; TFunction<const FSlateBrush*()> Getter;
};
class SEIArenaPortraitArt : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaPortraitArt) : _Family(0), _Rank(0) {} SLATE_ARGUMENT(int32, Family) SLATE_ARGUMENT(int32, Rank) SLATE_END_ARGS()
	void Construct(const FArguments& Args) { Family = Args._Family; Rank = Args._Rank; SetVisibility(EVisibility::HitTestInvisible); }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(32, 32); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	int32 Family = 0, Rank = 0;
};
// ArenaRewardCard's picture: the original inventory figure of a camp reward.
class SEIArenaRewardArt : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaRewardArt) : _Slot(0) {} SLATE_ARGUMENT(AEIArenaGameMode*, Mode) SLATE_ARGUMENT(FString, Item) SLATE_ARGUMENT(int32, Slot) SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(160, 110); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	TWeakObjectPtr<AEIArenaGameMode> Mode; FString Item; int32 Slot = 0; mutable FSlateBrush Brush;
};
// ArenaEquipmentReward._draw: the stone card, with its tier rim above tier 1. The whole card lights under the
// pointer (_light, from the screen's own pointer so an injected or offscreen cursor lights it too): the pool
// brightens and the rim turns toward white, drawn for every tier (CL-188).
class SEIArenaRewardFrame : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaRewardFrame) : _Tier(1), _Accent(FLinearColor::White), _Lit(false) {} SLATE_DEFAULT_SLOT(FArguments, Content) SLATE_ARGUMENT(int32, Tier) SLATE_ARGUMENT(FLinearColor, Accent)
		SLATE_ATTRIBUTE(bool, Lit) SLATE_END_ARGS()
	void Construct(const FArguments& Args) { Tier = Args._Tier; Accent = Args._Accent; Lit = Args._Lit; ChildSlot[Args._Content.Widget]; }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	int32 Tier = 1; FLinearColor Accent; TAttribute<bool> Lit;
};

// arena_vignette.gdshader: darkened top and bottom, a whisper at the sides.
class SEIArenaVignette : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaVignette) {} SLATE_END_ARGS()
	void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
};

// WikiPreview(fit_slot): one original model, idling, fitted to the slot; or the
// ArenaCommanderPortrait's close bust. Uses a capture sized to the slot's pixels.
class SEIArenaFigure : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaFigure) : _Family(-1), _Rank(0), _Turn(-.35f), _Bust(false), _Opacity(1.f), _Width(80.f), _Height(72.f), _Glow(FLinearColor::Transparent) {}
		SLATE_ARGUMENT(AEIArenaGameMode*, Mode) SLATE_ARGUMENT(FString, Key) SLATE_ARGUMENT(FString, Prototype) SLATE_ARGUMENT(int32, Family) SLATE_ARGUMENT(int32, Rank) SLATE_ARGUMENT(float, Turn) SLATE_ARGUMENT(bool, Bust) SLATE_ARGUMENT(float, Opacity) SLATE_ARGUMENT(float, Width) SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(FLinearColor, Glow)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Width, Height); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
private:
	TWeakObjectPtr<AEIArenaGameMode> Mode; FString Key, Prototype; int32 Family = -1, Rank = 0; float Turn = -.35f, Opacity = 1, Width = 80, Height = 72; bool bBust = false;
	FLinearColor Glow = FLinearColor::Transparent;
	mutable FSlateBrush Brush;
};
// CL-549: figures painted with no size this session. A HUD tree drawn before its layout paints every figure at zero
// size, which clears the figure's picture for that frame (the reserves blinked).
namespace EIArenaUi { int32 UnlaidFigurePaints(); }
