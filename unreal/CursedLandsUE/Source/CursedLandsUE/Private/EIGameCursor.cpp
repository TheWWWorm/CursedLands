#include "EIPlayerController.h"
#include "EICoopPlayerController.h"
#include "Engine/GameInstance.h"
#include "EIGamepadSubsystem.h"

#include "Dom/JsonObject.h"
#include "EIFormats_hud.h"
#include "EIBriefings.h"
#include "EICameraPawn.h"
#include "EICamp.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_cursor.h"
#include "EIControlGuide.h"
#include "EIFormats_controls.h"
#include "EILoadingScreen.h"
#include "EIGameData.h"
#include "EIGameViewportClient.h"
#include "EIHUD.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnrealConvert.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/CursorReply.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "Rendering/DrawElements.h"
#include "UnrealClient.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

class SEIGameCursor : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIGameCursor) : _LogDefaultPaint(false) {}
		SLATE_ARGUMENT(bool, LogDefaultPaint)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		bLogDefaultPaint = Args._LogDefaultPaint;
		SetVisibility(EVisibility::HitTestInvisible);
	}

	bool SetStrip(ei::cursor::Kind Kind, UEIGameDataSubsystem& Data, int32 Height)
	{
		FStrip& Strip = Strips[Kind];
		if (!Strip.bTried)
		{
			Strip.bTried = true;
			ei::Image Image = Data.Game().loadImage(ei::cursor::name(Kind));
			if (ei::cursor::prepareStrip(Image))
			{
				Strip.Frames = Image.width / 32;
				ei::cursor::padStrip(Image);  // AUD-3cb0348: no bleed from the next frame when enlarged
				Strip.Texture.Reset(EIUnreal::MakeTexture(Image, true, true));
			}
		}
		if (!Strip.Texture.IsValid()) return false;
		Shown = Kind;
		const int32 Size = ei::cursor::size(Height, EIOptions::Get("cursor_size"));
		if (Size != Side)
		{
			Side = Size;
			Invalidate(EInvalidateWidgetReason::Layout);
		}
		const double Now = FPlatformTime::Seconds();
		Frame = Animation.step(Kind, Strip.Frames, LastFrame == 0 ? 0 : Now - LastFrame);
		LastFrame = Now;
		Brush.DrawAs = ESlateBrushDrawType::Image;
		Brush.SetResourceObject(Strip.Texture.Get());
		const auto U = ei::cursor::frameUV(Frame, Strip.Frames);
		Brush.SetUVRegion(FBox2f(FVector2f(U[0], 0), FVector2f(U[1], 1)));
		return true;
	}

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Side, Side); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle&, bool) const override
	{
		// Slate centres its software cursor geometry on the pointer. The
		// original images instead anchor at the arrow tip or scrolling edge.
		const ei::Vec2 Hot = ei::cursor::hotspot(Shown);
		const FVector2f Extent = G.GetLocalSize();
		const FVector2f Offset = Extent * 0.5f - FVector2f(FMath::RoundToFloat(Hot.x * Extent.X / 32),
			FMath::RoundToFloat(Hot.y * Extent.Y / 32));
		PaintSize = Extent * G.Scale;
		PaintHotspot = FVector2f(FMath::RoundToFloat(Hot.x * Extent.X / 32), FMath::RoundToFloat(Hot.y * Extent.Y / 32)) * G.Scale;
		++Paints;
		if (bLogDefaultPaint && Paints == 1)
			UE_LOG(LogTemp, Display, TEXT("EI viewport cursor painted: %.0fx%.0f"), PaintSize.X, PaintSize.Y);
		FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(Extent, FSlateLayoutTransform(Offset)), &Brush);
		return Layer;
	}

	ei::cursor::Kind Shown = ei::cursor::Default;
	int32 Side = 32, Frame = 0;
	mutable FVector2f PaintSize = FVector2f::ZeroVector, PaintHotspot = FVector2f::ZeroVector;
	mutable uint64 Paints = 0;
	TWeakObjectPtr<AEIUnit> ProbeEnemy;
	TWeakObjectPtr<const AEILever> ProbeLever;
	int32 ProbeStep = 0, ProbeRetries = 0;
	double ProbeAt = 0;
	FString ProbeKinds;
	TOptional<FVector2D> ProbeDesktopCursor;
private:
	bool bLogDefaultPaint = false;
	struct FStrip
	{
		TStrongObjectPtr<UTexture2D> Texture;
		bool bTried = false;
		int32 Frames = 0;
	};
	FStrip Strips[ei::cursor::Count];
	ei::cursor::Animation Animation;
	FSlateBrush Brush;
	double LastFrame = 0;
};

TOptional<TSharedRef<SWidget>> UEIGameViewportClient::MapCursor(FViewport* InViewport, const FCursorReply& CursorReply)
{
	const EMouseCursor::Type Type = CursorReply.GetCursorType();
	if (Type != EMouseCursor::Default && Type != EMouseCursor::Hand)
		return Super::MapCursor(InViewport, CursorReply);

	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const int32 Height = InViewport ? InViewport->GetSizeXY().Y : 0;
	if (!Data || !Data->IsOpen() || Height <= 0) return {};

	const FString Root = Data->CampaignRoot();
	if (!DefaultGameCursor || DefaultCursorRoot != Root)
	{
		DefaultCursorRoot = Root;
		DefaultGameCursor = SNew(SEIGameCursor).LogDefaultPaint(FParse::Param(FCommandLine::Get(), TEXT("EIViewportCursorProbe")));
	}
	ei::cursor::Kind Kind = ei::cursor::Default;
	if (Type == EMouseCursor::Default && GetGameInstance())
		if (auto* Coop = Cast<AEICoopPlayerController>(GetGameInstance()->GetFirstLocalPlayerController(GetWorld())))
			Kind = Coop->HUDCursorKind();
	if (!DefaultGameCursor->SetStrip(Kind, *Data, Height)
		&& (Kind == ei::cursor::Default || !DefaultGameCursor->SetStrip(ei::cursor::Default, *Data, Height))) return {};
	return StaticCastSharedRef<SWidget>(DefaultGameCursor.ToSharedRef());
}

bool AEIHUD::CursorOverHud(float X, float Y, float W, float H) const
{
	if (bJournal) return true;
	// The campaign village HUD omits the field panels.
	if (!FieldWidgetsVisible()) return false;

	const ei::hud::MapLayout ML{W, H};
	const ei::hud::Layout LL = ei::hud::logLayout(W, H);  // the message log's own layout (AUD-1e10b08)
	const float K = ei::hud::topScale(W, H);  // the unit panel's own scale (AUD-68030ba)
	const ei::hud::Rect PanelBody{-ei::hud::panelOffset(Panel.slide), 0, 185, 225};
	const ei::hud::Rect LogBody{190, ei::hud::logOffset(Log.slide), 420, 90};
	return PanelBody.contains(X / K, Y / K) || ei::hud::panelTabAtScreen(Panel, X, Y, W, H) != ei::hud::PanelTab::None
		|| LogBody.contains(LL.x800(X), LL.y800(Y)) || ei::hud::logButtonAt(Log, LL.x800(X), LL.y800(Y)) != ei::hud::LogButton::None
		|| (MapPicture && ei::hud::minimapHas(MapPanel, ML.x800(X), ML.y800(Y)))
		|| HostFaceAt(W, H, X, Y) >= 0 || ei::hud::spellCellAt(X, Y, SpellCells.Num(), W, H) >= 0
		|| ei::hud::beltAt(BeltMask(), DialSize, W, H, X, Y) >= 0
		|| (Y >= H - DialSize && (X < DialSize * 3.0f || X >= W - DialSize))
		|| StripCellAt(X, Y, H / 600.0f) >= 0;  // the action strip's cells (ClickActionStrip's own test, AUD-6343c78)
}

void AEIPlayerController::ReleaseGameCursor()
{
	if (ULocalPlayer* LP = GetLocalPlayer(); GameCursor && LP && LP->ViewportClient
		&& LP->ViewportClient->GetSoftwareCursorWidget(EMouseCursor::Custom) == GameCursor)
	{
		LP->ViewportClient->SetSoftwareCursorWidget(EMouseCursor::Custom, TSharedPtr<SWidget>());
	}
	if (GameCursor && GameCursor->ProbeDesktopCursor.IsSet() && FSlateApplication::IsInitialized())
		FSlateApplication::Get().SetCursorPos(GameCursor->ProbeDesktopCursor.GetValue());
	GameCursor.Reset();
	ReleaseLeaveBox();
}

void AEIPlayerController::UpdateGameCursor()
{
	using namespace ei::cursor;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	ULocalPlayer* LP = GetLocalPlayer();
	int32 W = 0, H = 0;
	float X = 0, Y = 0;
	GetViewportSize(W, H);
	static const bool bProbe = FParse::Param(FCommandLine::Get(), TEXT("EIPlayCursor"));
	if ((bProbe || FParse::Param(FCommandLine::Get(), TEXT("EICursorPaintProbe"))) && !PlacedCursor.IsSet() && W > 0 && H > 0) PlaceCursor(W / 2, H / 2);
	if (!LP || !LP->ViewportClient || !Data || !Data->IsOpen() || !FSlateApplication::IsInitialized() ||
		W <= 0 || H <= 0 || !CursorPosition(X, Y))
	{
		CurrentMouseCursor = DefaultMouseCursor;
		return;
	}
	// PadUI: while the pad drives the field without its pointer, no cursor is drawn.
	if (const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(this); Pad && Pad->Driving() && Pad->Field() && !GamepadPointer())
	{
		CurrentMouseCursor = EMouseCursor::None;
		return;
	}
	if (!GameCursor)
	{
		GameCursor = SNew(SEIGameCursor);
		LP->ViewportClient->SetSoftwareCursorWidget(EMouseCursor::Custom, GameCursor);
	}
	// The smoke camera follows a real map enemy. Keep the pointer over it
	// as it moves, including when its corpse falls. The picker runs normally.
	if (bProbe && GameCursor->ProbeStep >= 2 && GameCursor->ProbeStep <= 8)
	{
		if (AEIUnit* Target = GameCursor->ProbeEnemy.Get())
		{
			Target->SetFogged(false);
			FVector2D P;
			if (ProjectWorldLocationToScreen(Target->GetActorLocation(), P))
			{
				PlaceCursor(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
				CursorPosition(X, Y);
			}
		}
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("EICursorPaintProbe")))
	{
		// Actual software-cursor mapping/paint requires a pointer over the
		// native viewport. Only this opt-in rendered fixture moves it; release
		// restores the desktop pointer and normal development stays unconfined.
		if (const auto View = LP->ViewportClient->GetGameViewportWidget())
		{
			const auto& Geometry = View->GetCachedGeometry();
			if (Geometry.GetLocalSize().X > 0 && Geometry.Scale > 0)
			{
				if (!GameCursor->ProbeDesktopCursor.IsSet())
				{
					GameCursor->ProbeDesktopCursor = FSlateApplication::Get().GetCursorPos();
					if (const auto Window = LP->ViewportClient->GetWindow()) Window->BringToFront(true);
					FSlateApplication::Get().SetAllUserFocusToGameViewport();
				}
				FSlateApplication::Get().SetCursorPos(Geometry.LocalToAbsolute(FVector2D(X,Y) / Geometry.Scale));
			}
		}
	}
	// The seats' one rule (FieldCursorKind, CL-365) at the host's pointer.
	const Kind Chosen = FieldCursorKind(X, Y, W, H);
	CurrentMouseCursor = GameCursor->SetStrip(Chosen, *Data, H) ? EMouseCursor::Custom : DefaultMouseCursor.GetValue();
	if (FParse::Param(FCommandLine::Get(), TEXT("EICursorPaintProbe"))) FSlateApplication::Get().QueryCursor();
	if (bProbe) ProbeGameCursor(W, H);
}

// Game._update_cursor on every seat (CL-365). The host's UpdateGameCursor and a guest's HUDCursorKind each wrote
// out their own gates and facts before ei::cursor::field: a guest drew the edge arrows in a direct view (the host and
// Godot only in the tactical one), the host ignored the touch bar's Force move / attack, a guest's turn cursor waited
// for its own rotation state and the covering screens differed. One order for every seat now: the seat's screens and
// the shared covers, a party face under an armed choice (Game.pending_cursor), the interface, a held turn button
// (game.gd: the right or middle button's mask), then the field rule from the shared facts and the seat's unit facts.
ei::cursor::Kind AEICampaignViewController::FieldCursorKind(float X, float Y, int32 W, int32 H)
{
	using namespace ei::cursor;
	// hud.blocks_input and a control under the pointer (the wiki, the guide, an item's box, the offers, camp, a talk,
	// a film: LocalUIAvailable), a load, and the seat's own screens.
	const UEILoadingScreen* Loading = UEILoadingScreen::Get(this);
	if (SeatCursorCovered() || (Loading && Loading->BlocksGameplayInput()) || !EIControlGuide::LocalUIAvailable(*this, false))
		return Default;
	FieldHover F;
	FieldCursorHover(X, Y, W, H, F);
	if (const AEIHUD* Hud = Cast<AEIHUD>(GetHUD()))
	{
		// A party face is an armed spell's, belt item's or Follow's target; any other face is interface.
		FEISeatCursorFace Face;
		if (SeatCursorFace(X, Y, W, H, Face)) return ei::cursor::portrait(F.pending, F.selected, Face.bAlive, Face.Valid);
		if (Hud->CursorOverHud(X, Y, float(W), float(H))) return Default;
	}
	if (IsInputKeyDown(EKeys::MiddleMouseButton) || IsInputKeyDown(EKeys::RightMouseButton)) return Kind::Camera;
	FieldProbes P;
	if (!SeatCursorFacts(F, P)) return Default;
	return ei::cursor::field(F, P);
}

void AEICampaignViewController::FieldCursorHover(float X, float Y, int32 W, int32 H, ei::cursor::FieldHover& F, bool bPointer) const
{
	// rig.edge (camera_rig.gd _edge_scroll): the screen's edges scroll a tactical camera only. A direct view's camera
	// is direct.apply_camera's (camera_rig.gd _process returns before the edges), a touch screen has none and a held
	// field gesture owns the pointer.
	const int32 Edge = EIOptions::Get("scroll_border");
	if (bPointer && !SeatFieldGestureActive() && Edge > 0 && !FieldDirectView() && !UEIGamepadSubsystem::NoEdgeScroll(this)
		&& !FPlatformMisc::SupportsTouchInput())
		ei::cursor::edgeAt(X, Y, W, H, Edge, F.edgeX, F.edgeY);
	F.selectedCount = SeatSelectedCount();
	F.selected = F.selectedCount > 0;
	F.village = SeatVillage();  // session.shop_available()
	if (bPointer)
	{
		// Game._forced_mode: the touch bar's Force move / attack first, then with a selection Alt, a held or armed
		// aim, Ctrl.
		const int32 Aim = FieldHeldAim();
		const auto Force = ei::controls::forcedMode(F.selected, IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt),
			Aim, IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl), TouchForce);
		F.alt = Force == ei::controls::Forced::Alt;
		F.aim = Force == ei::controls::Forced::Aim ? Aim : -1;
		F.ctrl = Force == ei::controls::Forced::Ctrl;
	}
	using EPending = ei::cursor::FieldHover::Pending;
	F.pending = StripFollowOn() ? EPending::Follow : StripScienceOn() ? EPending::Science
		: SeatChoiceArmed() ? EPending::Spell : EPending::None;
}

bool AEICampaignViewController::FieldEnemyOf(const AEIUnit* First, const AEIUnit* U)
{
	// game.gd _update_cursor: world.is_enemy(selected[0], u) on every peer (CL-422). The authority asks it for the
	// host's first selected unit (SeatCursorFacts) and for each unit of every guest's party (the view's PartyHostile,
	// EICoopGuest::AddPartyHostile); the guest's view held one list, against its hero, for any selection.
	const AEIUnitAI* AI = First ? Cast<AEIUnitAI>(First->GetController()) : nullptr;
	return AI && AI->IsHostile(U);
}

bool AEIPlayerController::SeatCursorCovered() const
{
	// The host's own screens over its field (FieldInputBlocked: its aim wheel, a leave box, the Esc menu, an ending,
	// the route map); a load, a talk, camp and a film are FieldCursorKind's shared covers.
	return FieldInputBlocked();
}

bool AEIPlayerController::SeatCursorFace(float X, float Y, int32 W, int32 H, FEISeatCursorFace& Face)
{
	const AEIHUD* Hud = Cast<AEIHUD>(GetHUD());
	AEIUnit* Unit = Hud ? Hud->FaceUnitAt(X, Y, float(W), float(H)) : nullptr;
	if (!Unit) return false;
	Face.Prototype = Unit->Prototype;
	Face.bAlive = Unit->IsAlive();
	const TWeakObjectPtr<AEIUnit> Weak(Unit);
	Face.Valid = [this, Weak] { return Weak.IsValid() && PortraitTargetValid(Weak.Get()); };
	return true;
}

bool AEIPlayerController::SeatCursorFacts(ei::cursor::FieldHover& F, ei::cursor::FieldProbes& P)
{
	// The host's facts: its unit under its pointer (hostile to its first selected unit: world.is_enemy(selected[0], u))
	// and its own lever, exit and cast tests.
	float X = 0, Y = 0;
	if (!CursorPosition(X, Y)) return false;
	const UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(this);
	AEIUnit* Unit = UnitUnderCursor();
	if (Unit)
	{
		F.unit = true;
		F.unitDead = !Unit->IsAlive();
		F.unitOwn = Unit->bPlayerUnit;
		F.unitSelected = Selected.ContainsByPredicate([Unit](const TWeakObjectPtr<AEIUnit>& S) { return S.Get() == Unit; });
		// world.is_enemy(selected[0], u): the rule a guest's view carries for its own first selected unit (CL-422).
		F.unitHostile = FieldEnemyOf(Selected.IsEmpty() ? nullptr : Selected[0].Get(), Unit);
		F.revive = ReviveTarget(Unit) != nullptr;
		F.talkable = Briefings && Briefings->CanTalkTo(Unit);
	}
	auto ExitUnder = [this](bool bOpenOnly)
	{
		FVector Ground;
		return GroundUnderCursor(Ground) && (bOpenOnly ? OpenExitAt(Ground) : ExitAtPoint(Ground)) >= 0;
	};
	P.anyExit = [ExitUnder] { return ExitUnder(false); };
	P.openExit = [ExitUnder] { return ExitUnder(true); };
	P.lever = [this, X, Y] { return PickLever(X, Y) != nullptr; };
	P.directLever = [this, X, Y] { return EIDirectUseLever(PickLever(X, Y)) != nullptr; };  // PAR-2baef0c
	P.pendingValid = [this, Unit]
	{
		FVector Ground;
		return CastOn(Unit, GroundUnderCursor(Ground) ? &Ground : nullptr, true);
	};
	return true;
}

void AEIPlayerController::CursorFields(FJsonObject& J) const
{
	ControlsFields(J);
	J.SetBoolField(TEXT("cursor_application_active"), FSlateApplication::IsInitialized() && FSlateApplication::Get().IsActive());
	const auto* CursorPlayer = GetLocalPlayer();
	J.SetBoolField(TEXT("cursor_viewport_focus"), CursorPlayer && CursorPlayer->ViewportClient && CursorPlayer->ViewportClient->Viewport && CursorPlayer->ViewportClient->Viewport->HasFocus());
	J.SetStringField(TEXT("cursor_kind"), GameCursor ? UTF8_TO_TCHAR(ei::cursor::name(GameCursor->Shown)) : TEXT(""));
	J.SetNumberField(TEXT("cursor_pixels"), GameCursor ? GameCursor->Side : 0);
	J.SetBoolField(TEXT("cursor_uses_original"), GameCursor && CurrentMouseCursor == EMouseCursor::Custom);
	J.SetNumberField(TEXT("cursor_paints"), GameCursor ? double(GameCursor->Paints) : 0);
	J.SetNumberField(TEXT("cursor_painted_width"), GameCursor ? GameCursor->PaintSize.X : 0);
	J.SetNumberField(TEXT("cursor_painted_height"), GameCursor ? GameCursor->PaintSize.Y : 0);
	J.SetNumberField(TEXT("cursor_painted_hotspot_x"), GameCursor ? GameCursor->PaintHotspot.X : 0);
	J.SetNumberField(TEXT("cursor_painted_hotspot_y"), GameCursor ? GameCursor->PaintHotspot.Y : 0);
	if (GameCursor && GameCursor->ProbeStep > 0) J.SetStringField(TEXT("cursor_probe"), GameCursor->ProbeKinds);
}

// The drawn parts the pointer picks a lever by (EIPickLever): its visible sections, not the actor's whole bounds.
static FBox LeverAim(const AEILever& Lever)
{
	FBox Box(ForceInit);
	TInlineComponentArray<UProceduralMeshComponent*> Meshes(&Lever);
	for (UProceduralMeshComponent* Mesh : Meshes)
	{
		if (!Mesh->IsVisible()) continue;
		for (int32 I = 0; I < Mesh->GetNumSections(); ++I)
			if (const FProcMeshSection* Section = Mesh->GetProcMeshSection(I))
				Box += Section->SectionLocalBox.TransformBy(Mesh->GetComponentTransform());
	}
	return Box;
}

// Exercise the regular hover and attack targeting against a real map unit.
// Stages record the last frame's resolved strip before changing the pointer.
void AEIPlayerController::ProbeGameCursor(int32 W, int32 H)
{
	SEIGameCursor& C = *GameCursor;
	if (C.ProbeStep > 9 || Selected.IsEmpty() || !Selected[0].IsValid() || FPlatformTime::Seconds() < C.ProbeAt) return;
	// -EIPlayLeverCursor (CL-159): the whole party selected, the pointer on the nearest usable object. The hand shows
	// whenever a click would use it, with any selection; it showed only with exactly one unit selected.
	static const bool bLever = FParse::Param(FCommandLine::Get(), TEXT("EIPlayLeverCursor"))
		|| FCString::Strifind(FCommandLine::Get(), TEXT("EIPlayLeverCursor=")) != nullptr;
	if (bLever)
	{
		const AEIMapActor* Map = AEIMapActor::Find(GetWorld());
		const AEILever* Lever = C.ProbeLever.Get();
		switch (C.ProbeStep)
		{
		case 0:
		{
			SelectAll();
			if (Selected.Num() < 2 || !Map || !CameraPawn()) return;  // the party is still arriving
			// -EIPlayLeverCursor=NID names the object; else the nearest usable one.
			int64 Wanted = 0;
			FParse::Value(FCommandLine::Get(), TEXT("EIPlayLeverCursor="), Wanted);
			float Best = TNumericLimits<float>::Max();
			int32 All = 0, Usable = 0, Shown = 0, Drawn = 0;
			for (const auto& Pair : Map->AllLevers())
			{
				const AEILever* L = Pair.Value;
				if (!L || (Wanted && Pair.Key != Wanted)) continue;
				++All;
				if (!L->IsUsable()) continue;
				++Usable;
				if (L->IsHidden()) continue;
				++Shown;
				if (!LeverAim(*L).IsValid) continue;
				++Drawn;
				const float Dist = FVector::DistSquared2D(L->GetActorLocation(), Selected[0]->GetActorLocation());
				if (Dist < Best) {Best = Dist; Lever = L;}
			}
			UE_LOG(LogTemp, Display, TEXT("EI lever cursor probe: levers %d usable %d shown %d drawn %d, chose %lld"),
				All, Usable, Shown, Drawn, Lever ? Lever->Nid : int64(0));
			if (!Lever) {C.ProbeKinds = FString::Printf(TEXT("no_lever levers=%d usable=%d shown=%d drawn=%d"), All, Usable, Shown, Drawn); C.ProbeStep = 10; return;}
			C.ProbeLever = Lever;
			CameraPawn()->Follow(nullptr);
			CameraPawn()->Focus(LeverAim(*Lever).GetCenter());
			break;
		}
		case 1: case 2:  // twice: the eased camera is still settling after the first placement
		{
			FVector2D P;
			if (Lever && ProjectWorldLocationToScreen(LeverAim(*Lever).GetCenter(), P))
				PlaceCursor(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
			break;
		}
		case 3:
		{
			float X = 0, Y = 0;
			const bool bPicked = Lever && CursorPosition(X, Y) && PickLever(X, Y) == Lever;
			// The camera can still be moved off the object after the placement (the party's arrival view on a
			// fresh start): focus and place again, a few times, before reading the cursor (a package missed the
			// chest in about one run in three).
			if (!bPicked && Lever && ++C.ProbeRetries < 5)
			{
				UE_LOG(LogTemp, Display, TEXT("EI lever cursor probe: the pointer missed the object, focusing again (%d)"), C.ProbeRetries);
				C.ProbeStep = 0;
				C.ProbeAt = FPlatformTime::Seconds() + 1.0;
				return;
			}
			C.ProbeKinds = FString::Printf(TEXT("%s selected=%d picked=%d retries=%d"), CurrentMouseCursor == EMouseCursor::Custom
				? UTF8_TO_TCHAR(ei::cursor::name(C.Shown)) : TEXT("system"), Selected.Num(), bPicked ? 1 : 0, C.ProbeRetries);
			C.ProbeStep = 10;
			return;
		}
		default: return;
		}
		++C.ProbeStep;
		C.ProbeAt = FPlatformTime::Seconds() + 1.0;
		return;
	}
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	AEIUnit* Target = C.ProbeEnemy.Get();
	if (C.ProbeStep == 0 && Mode && CameraPawn())
	{
		const AEIUnitAI* AI = Cast<AEIUnitAI>(Selected[0]->GetController());
		float Best = TNumericLimits<float>::Max();
		for (AEIUnit* U : Mode->Units)
		{
			if (!U || !U->IsAlive() || U->bScriptHidden || !AI || !AI->IsHostile(U)) continue;
			const float Dist = FVector::DistSquared(U->GetActorLocation(), Selected[0]->GetActorLocation());
			if (Dist < Best) { Best = Dist; Target = U; }
		}
		if (!Target) return;
		C.ProbeEnemy = Target;
		CameraPawn()->Follow(nullptr);
		CameraPawn()->Focus(Target->GetActorLocation());
	}
	if (!Target) return;
	Target->SetFogged(false);
	if (C.ProbeStep >= 2)
	{
		C.ProbeKinds += FString(C.ProbeKinds.IsEmpty() ? TEXT("") : TEXT(" ")) +
			(CurrentMouseCursor == EMouseCursor::Custom ? UTF8_TO_TCHAR(ei::cursor::name(C.Shown)) : TEXT("system"));
	}
	switch (C.ProbeStep++)
	{
	case 0: break;
	case 1:
	{
		FVector2D P;
		if (ProjectWorldLocationToScreen(Target->GetActorLocation(), P)) PlaceCursor(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
		break;
	}
	case 2:
	{
		FString Log;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), Log))
			FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(Log, false) + TEXT("-cursor-attack.png"), true, false);
		SetScienceMode(true);
		break;
	}
	case 3: SetScienceMode(false); SetFollowMode(true); break;
	case 4: SetFollowMode(false); AimKeyPressed(0); break;
	case 5: AimKeyPressed(0); Target->Kill(); break;
	case 6: SetFollowMode(true); break;
	case 7: SetFollowMode(false); PendingSpell = TEXT("invalid"); break;
	case 8: PendingSpell.Reset(); PlaceCursor(FMath::RoundToInt(10.0f * H / 600), FMath::RoundToInt(145.0f * H / 600)); break;
	default: break;
	}
	C.ProbeAt = FPlatformTime::Seconds() + 0.4;
}
