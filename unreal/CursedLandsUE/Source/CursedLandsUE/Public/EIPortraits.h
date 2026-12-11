#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Rendering/RenderingCommon.h"
#include "EIFormats_hud.h"
#include "EIFormats_unit_view.h"
#include "EIPortraits.generated.h"

class AEIUnit;
class UEIFigureComponent;
class UMaterialInstanceDynamic;
class USceneCaptureComponent2D;
class UPointLightComponent;
class UMeshComponent;
class UStaticMeshComponent;
class UTextureRenderTarget2D;

// The party faces' portraits (ui/portrait.gd, PartyFaces): a member's
// interface face figure ("infa<race model><th|me|fa><hair + 1>face" with the
// "face<m|f><skin>" texture) seen through the original's 800 x 600 interface
// camera at its cell: x the cell's centre, y 548, depth 7, scale 0.3, turned
// by pi about the view x axis (the model looks up its +z). Unshaded, as the
// original draws it (the texture carries the face's shading).
// Native: the stage lies far below the world; each face has its own scene
// capture (lighting off, only its face shown) into a render target that the
// HUD draws through M_EIPortrait, its coverage over the cell. Each capture
// sees its rect with the interface camera's off-axis projection (a custom
// projection matrix from ei::hud::frustum), as portrait.gd's set_frustum.
// The weapon bar's and the belt's items (ui/item_view.gd ItemView) are drawn
// the same way: the item's inventory figure in its rest orientation, unlit,
// at its point and depth of the 800 x 600 screen.
// Expressions and head motion (portrait.gd, ei::hud::FaceState): the face
// texture's "a" (smile), "b" (tired) and "c" (pain) variants, the red flash
// after a hit, the nod for an order, the shake for a refusal, idle looks and
// the selected face leaning back; all in real time, held while paused.
UCLASS()
class CURSEDLANDSUE_API AEIPortraits : public AActor
{
	GENERATED_BODY()

public:
	AEIPortraits();
	// M_EIPortrait writes display values (its capture encoded to sRGB), as the
	// HUD canvas needs; Slate gamma-corrects a material's output once more, so
	// its draws of these materials (camp cells and doll, dialog shows) skip it.
	static constexpr ESlateDrawEffect SlateEffect = ESlateDrawEffect::NoGamma;
	// The world's stage, spawned on first use; Find does not spawn it.
	static AEIPortraits* Get(UWorld* World);
	static AEIPortraits* Find(const UWorld* World);
	// The material drawing Unit's face for a face rect (800 x 600 points) at
	// k pixels a point; null for a unit without an interface face.
	UMaterialInstanceDynamic* Face(AEIUnit* Unit, const ei::hud::Rect& FaceRect, float K, float ModelScale = ei::hud::FaceScale, float CenterY = ei::hud::FaceY);
	// The same renderer for a plain presentation actor and copied host values.
	// Subject is only the cache/lifetime key; no gameplay unit is constructed.
	UMaterialInstanceDynamic* FaceView(AActor* Subject, const ei::unitview::Record& View,
		const ei::hud::Rect& FaceRect, float K, float ModelScale = ei::hud::FaceScale, float CenterY = ei::hud::FaceY);
	float AnimateView(AActor* Subject, const ei::unitview::Record& View, bool bSelected, float Dt);
	void RetainViews(const TSet<const AActor*>& Shown);
	// Faces another widget keeps (the base strip's): RetainViews leaves them.
	void Pin(const AActor* Subject, bool bOn);
	void AcknowledgeView(const AActor* Subject, int32 Code);
	// A frame of Unit's face (after Face): the expression's texture and the
	// head's turn; Dt real seconds, 0 while paused. Returns the red flash's
	// alpha (0..1) over the face rect.
	float Animate(AEIUnit* Unit, bool bSelected, float Dt);
	// An acknowledgement said by (or for) a party member: the kill smiles,
	// refusals shake the head, orders nod.
	void Acknowledge(const AEIUnit* Unit, int32 Code);
	// Drops the faces of units no longer shown.
	void Retain(const TSet<const AEIUnit*>& Shown);
	// A HUD cell `Slot` showing Item (ItemView.show_item), placed, turned and
	// brightened as P says, at k pixels a point; null when the item has no
	// inventory figure or its texture is missing. Slots: the weapon bar
	// WeaponSlotBase + 0..3, the belt BeltSlotBase + 0..7.
	UMaterialInstanceDynamic* ItemView(int32 Slot, const FString& Item, const ei::hud::ItemPlace& P, float K);
	// Drops the cells in [First, End) not in Shown.
	void RetainItems(int32 First, int32 End, const TSet<int32>& Shown);
	// CampView's hero figure (Paperdoll camp_frame): a figure of its own with
	// Unit's look, armour and weapons, idling at the camp's clock rate
	// (ei::camp::DollClipRate), standing at ei::camp::dollPoint turned by
	// dollTurn(Angle), scaled 1.2, seen through DollRect at k pixels a point;
	// unlit like the other cells and captured every frame while shown. Rebuilt
	// when the look changes; null when the unit has no figure.
	UMaterialInstanceDynamic* Doll(AEIUnit* Unit, float Angle, float K);
    UMaterialInstanceDynamic* DollCharacter(const struct FEICharacterView* Character,float Angle,float K);
	// _camp_transform: past the room's middle the figure leans about the view axis.
	float DollLean = 0.0f;
	float DollPivotCm = -1.0f;  // the last doll's body centre off its origin (smoke)
	void ReleaseDoll();
	// UnitPanel's figure (Paperdoll._exe_frame, follow_pose): a figure of its
	// own with Unit's look, armour and weapons, mirroring Unit's clip, placed
	// by ei::hud::panelFigurePoint / Turn / Scale and seen through PanelFigure
	// at k pixels a point; Shade 0.5 outside the general view. Null when none.
	UMaterialInstanceDynamic* PanelFigure(AEIUnit* Unit, float K, float Shade);
	UMaterialInstanceDynamic* PanelFigureView(AActor* Subject,const ei::unitview::Record& View,
		const UEIFigureComponent* Pose,float K,float Shade);
	void ReleasePanelFigure();
	// InterfaceBoard (the Load / Save screens' boards, the Esc signpost): Model's
	// figure (Skin; its texture group 2 in Labels) with only Parts shown (all
	// when empty), turned Angle about the view x axis and placed at (At.X,
	// At.Y) of the 800 x 600 screen at depth At.Z; unlit, seen through the whole
	// screen at k pixels a point, captured every frame it is asked for. Its
	// clips play while the game is paused. Key names the board; null when the
	// figure is missing. Prototype (WikiPreview's creature): its wears and weapon
	// (ei::gear::plan) and complexion. Yaw turns the figure about its own up axis
	// (Paperdoll.turn_by). bIdle: its idle clip plays (Paperdoll.show_info).
	UMaterialInstanceDynamic* Board(const FString& Key, const FString& Model, const FString& Skin, const FString& Labels,
		const TArray<FString>& Parts, float Angle, const FVector& At, float K,
		const FString& Prototype = FString(), float Yaw = 0.0f, bool bIdle = false,
		const TArray<FString>* Armors = nullptr, const TArray<FString>* Weapons = nullptr);
	UEIFigureComponent* BoardFigure(const FString& Key) const;
	// After Board: the figure through a 30 degree camera of its own at Pixels, as a
	// WikiPreview (WikiPreview._fit_creature) or, bDoll, a plain Paperdoll frames it.
	// bRefit fits the shown pose again; Zoom moves the camera in that fit.
	void FrameBoard(const FString& Key, FIntPoint Pixels, float Zoom, bool bDoll, bool bRefit);
	// WikiScenePreview's island: each (figure, texture) at the origin, orthographic.
	UMaterialInstanceDynamic* AllodFigure(const FString& Key, const TArray<TPair<FString, FString>>& Figures, FIntPoint Pixels, float Angle, float Zoom);
	// WikiPreview(fit_slot): Look's figure, idling, fitted to a slot of its own at
	// the pixels it is shown at; Turn as Paperdoll.turn_by. bBust: ArenaCommanderPortrait's
	// close orthographic crop of head and shoulders, without weapons. Captured in turn
	// to bound the cost of a full shop; null when the unit has no figure.
	UMaterialInstanceDynamic* SlotFigure(const FString& Key, AEIUnit* Look, FIntPoint Pixels, float Turn, bool bBust, const FLinearColor& Glow);
	void RetainSlotFigures(const TSet<FString>& Shown);
	// ArenaCommanderPortrait: the bust's head turn (EI axes) and face blend, per frame.
	void SlotBust(const FString& Key, const FQuat& HeadAxes, float Smile, float Frown);
	int32 NumSlotFigures() const { return SlotViews.Num(); }
	int32 SlotFiguresBuilt = 0, SlotCaptures = 0;
	// An inventory figure for a reward card, sized to the card.
	UMaterialInstanceDynamic* SlotItem(int32 Slot, const FString& Item, FIntPoint Pixels);
	void ReleaseBoard(const FString& Key);
	int32 BoardsBuilt = 0, BoardCaptures = 0, BoardPartsShown = 0;
	int32 TargetResizes = 0;  // render targets made anew at another size (Aim, FrameBoard; CL-227)
	int32 BoardLabelParts = 0;  // the last built board's parts given its labels sheet (CL-228)
	int32 PanelFiguresBuilt = 0, PanelCaptures = 0, PanelPoseCopies = 0;
	FString PanelKey, PanelClip;
	int32 DollsBuilt = 0, DollCaptures = 0;
	// GitHub #329: the dressing doll's idle wraps (each one picks again) and the wraps that changed the idle.
	int32 DollIdleRepicks = 0, DollIdleChanges = 0;
	FString DollKey;      // the shown look: template|prototype|armour|weapons|build
	FString DollClip;     // its idle clip
	float DollClipTime() const;  // where its idle is now (GitHub #282: it moves under a held world too)
	static constexpr int32 WeaponSlotBase = 0;
	static constexpr int32 BeltSlotBase = 100;
	// Every screen's item cells, so no two share one: the dialog's 200 - 263 (SEIDialogBox::ShowSlotBase), the
	// camp's 400 - 463 (SEICampScreen::CellBase), the wiki's 900 - 949 (WikiPreviewCell and the planner's 910 on),
	// the multiplayer character's kit and the gamepad wheel below. The wheel, the kit and the wiki all began at
	// 900: the wheel's every-frame RetainItems released the kit's eight cells, which were rebuilt every frame
	// (issue 159: about 450 render targets a second, the memory and the descriptor heap with them).
	static constexpr int32 KitSlotBase = 1000;
	static constexpr int32 KitSlotCount = 100;
	static constexpr int32 WheelSlotBase = 1200;
	static constexpr int32 WheelSlotCount = 16;
	int32 ItemsBuilt = 0, ItemsMissing = 0;
	int32 NumItems() const { return Items.Num(); }
	int32 NumFaces() const { return Faces.Num(); }
	int32 FacesBuilt = 0, FacesMissing = 0;
	int32 BodyFacesBuilt = 0, BodyFacesFramed = 0;  // the figure fallback
	// Smoke counters: expression texture changes by suffix (base, a, b, c),
	// head motions begun (nod, shake, look), frames flashing.
	int32 ExpressionShows[4] = {0, 0, 0, 0};
	int32 MotionsBegun[3] = {0, 0, 0};
	int32 FlashFrames = 0;
	// Scene captures rendered (on demand: a change, then FreshFrames more).
	int32 Captures = 0;
	static constexpr int32 FreshFrames = 3;
	// The expression and flash each face shows now (smoke), by unit name.
	FString ShownExpressions() const;

	// 20 km below the world's origin.
	static constexpr double StageDepthCm = -2000000.0;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICoopPortraitViewTest;
	friend class FEIBustFaceSkinReleasedTest;  // CursedLands.Coop.Player.BustFaceSkinReleased (PAR-d822105)
	friend class FEIDollContinuityTest;
	friend class FEIDollTurnsWithoutDriftTest;  // CursedLands.Camp.DollTurnsWithoutDrift (GitHub #328)
	friend class FEIDollCyclesIdlesTest;  // CursedLands.Camp.DollCyclesIdles (GitHub #329)
	friend class FEIDollKeyTest;  // CursedLands.Camp.DollKeyFollowsTheLook (AUD-5e584f1)
	friend class FEIItemViewOneSidedTest;  // CursedLands.Camp.ItemViewOneSided
	friend class FEIPathTracedDollTest;  // CursedLands.Camp.PathTracedDoll (CL-59)
#endif
	struct FFace
	{
		TWeakObjectPtr<AActor> Subject;
		FString DiagnosticName;
		FString Key;
		UStaticMeshComponent* Mesh = nullptr;
		USceneCaptureComponent2D* Capture = nullptr;
		UTextureRenderTarget2D* Target = nullptr;
		UMaterialInstanceDynamic* Material = nullptr;
		ei::hud::Rect Rect;
		float K = 0.0f;
		float ModelScale = ei::hud::FaceScale, CenterY = ei::hud::FaceY;
		FTransform Placed;  // the mesh at rest (Place)
		FString Texture;    // the base face texture
		// The face texture's variants ("", a, b, c), resolved on first use (a
		// missing variant is the base face's material).
		UMaterialInterface* Skins[4] = {nullptr, nullptr, nullptr, nullptr};
		int32 Shown = 0;
		FQuat Turn = FQuat::Identity;  // the head's turn now (Animate)
		int32 Fresh = 0;               // frames still to capture
		ei::hud::FaceState State;
		FRandomStream Rng;
		// Portrait.show_unit without an interface face (_infa_face false): the
		// unit's own figure idling, a 30-degree camera on its head (_process).
		UEIFigureComponent* Body = nullptr;
		int32 Framed = 0;
	};
	bool BuildBody(FFace& F, const ei::unitview::Record& View);
	void FrameBody(FFace& F);
	float AnimatePools(AActor* Subject, float Health, float Stamina, float MaxStamina, bool bSelected, float Dt);
	void Motion(FFace& F, ei::hud::FaceMotion Kind);
	UMaterialInterface* Skin(FFace& F, int32 Code);
	// A capture of one component into its own render target, unlit. bLit: the lit equipment preview's own renderer.
	USceneCaptureComponent2D* NewCapture(UPrimitiveComponent* Shown, UTextureRenderTarget2D*& Target, bool bLit = false);
	static const TCHAR* const CaptureFlagsOff[25];
	// Captures while Fresh counts down (or shaders compile).
	void Refresh(USceneCaptureComponent2D* Capture, int32& Fresh);
	// The unlit HUD material (M_EIFigureUnlit) for a figure material. bItem: the item view's one-sided
	// M_EIFigureItemUnlit (the original culls back faces; GitHub #139), M_EIFigureUnlit when it is missing.
	UMaterialInterface* Unlit(UMaterialInterface* Lit, bool bItem = false);
	UPROPERTY(Transient)
	TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInstanceDynamic>> UnlitSkins;
	UPROPERTY(Transient)
	TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInstanceDynamic>> ItemUnlitSkins;
	// The capture sees the 800 x 600 rect View; the target is View x K pixels.
	// Offset: a stage of its own (the boards' whole-screen views see no other cell).
	void Aim(USceneCaptureComponent2D* Capture, UTextureRenderTarget2D* Target, const ei::hud::Rect& View, float K, const FVector& Offset = FVector::ZeroVector);
	// The boards' stage, 5 km below the faces' and items'.
	static constexpr double BoardStageCm = -500000.0;
	FVector ToStage(const ei::hud::CamPoint& P) const;
	struct FItem
	{
		int32 Slot = -1;
		FString Item;
		UStaticMeshComponent* Mesh = nullptr;
		USceneCaptureComponent2D* Capture = nullptr;
		UTextureRenderTarget2D* Target = nullptr;
		UMaterialInstanceDynamic* Material = nullptr;
		ei::hud::ItemPlace Place;
		float K = 0.0f;
		int32 Fresh = 0;
		// The figure's points (EI axes) for ItemPlace::fit.
		std::vector<ei::Vec3> Points;
	};
	bool BuildItem(FItem& I);
	void PlaceItem(FItem& I, const ei::hud::ItemPlace& P, float K);
	void ReleaseItem(FItem& I);
	TArray<FItem> Items;
	TSet<FString> MissingItems;
	// A figure of a unit's look seen by its own capture (the camp's doll, the unit panel's figure).
	struct FDollView
	{
		UEIFigureComponent* Figure = nullptr;
		USceneCaptureComponent2D* Capture = nullptr;
		UTextureRenderTarget2D* Target = nullptr;
		UMaterialInstanceDynamic* Material = nullptr;
		FString Key, Clip;
		float Angle = 0.0f, K = 0.0f, Yaw = 0.0f;
		FVector At = FVector::ZeroVector;  // a board's screen point and depth
		// The camp doll's body centre across the floor in the figure's own axes (at rest, unturned): it stands on the
		// pedestal's point and turns about it (GitHub #133), not about the model's origin beside it. Measured for
		// PivotClip, the idle it was measured over (CL-570).
		FVector Pivot = FVector::ZeroVector;
		bool bPivot = false;
		FString PivotClip;
		// GitHub #329: the idle's clip time at the last placement, -1 when none; a smaller time is a wrap.
		float IdleTime = -1.0f;
		// CL-570: where the figure's origin (its feet) stands on the stage: the pedestal's point less the turned
		// Pivot, so it stays while the doll stands and goes round the pivot with a turn (GitHub #328).
		FVector Feet = FVector::ZeroVector;
		// FrameBoard's camera: what it looks at and how far off, 0 until fitted.
		FVector FrameCentre = FVector::ZeroVector, FrameSize = FVector::ZeroVector;
		double FrameDistance = 0;
		int32 FrameFits = 0;
		bool bFrameMoved = false;
		// CL-59: under path tracing the camp doll and the unit panel figure keep their lit world materials and a
		// key and fill light of their own on lighting channel 2, in place of the unlit capture.
		bool bLit = false;
		UPointLightComponent* KeyLight = nullptr;
		UPointLightComponent* FillLight = nullptr;
	};
	FDollView CampDoll, PanelDoll;
	// Path tracing (the NvRTX sampled modes or the progressive tracer) draws the equipment previews lit.
	// LitDollOverride: -1 follows the renderer; 0 / 1 for tests.
	bool LitDolls() const;
	int32 LitDollOverride = -1;
	// The rig's illuminance at the figure (lux), about the unlit preview's level (pi lux = albedo). Matched save8 captures
	// at 2.67 and 4.2 lux came out alike; the fill at 0.6 of the key keeps the far side's form (CL-59).
	double DollKeyLux = 2.67, DollFillLux = 1.6;
	// A doll part's material and channels for the view's look (unlit, or lit by the view's own rig).
	void PrepareDollMesh(FDollView& V, UMeshComponent* Mesh);
	// The lit view's two lights around the figure's drawn box, seen from the capture.
	void LightDoll(FDollView& V);
	TWeakObjectPtr<AEIUnit> CampDollSubject;
	TMap<FString, FDollView> Boards;
	struct FSlotView : FDollView
	{
		FVector FitCentre = FVector::ZeroVector;
		double FitDistance = 0, FitHeight = 0;
		int32 FitFrames = 0;
		float Turn = 0;
		bool bBust = false;
		FIntPoint Pixels = FIntPoint::ZeroValue;
		FLinearColor Glow = FLinearColor::Transparent;
		UMaterialInstanceDynamic* FaceSkin = nullptr;
		// The bust face's own skins (SlotSkin with bFace makes one per material, uncached): kept while the view is
		// and let go with it (PAR-d822105: before, every rebuild left them in Keep for the world's life).
		TArray<UMaterialInstanceDynamic*> FaceSkins;
	};
	TMap<FString, FSlotView> SlotViews;
	bool BuildSlot(FSlotView& V, AEIUnit* Look, bool bBust);
	void ReleaseSlot(FSlotView& V);
	// M_EIFigureSlot with the part's texture, sharpening and tint, under the slot's own light.
	UMaterialInterface* SlotSkin(UMaterialInterface* Lit, bool bBust, bool bFace);
	TMap<UMaterialInterface*, TObjectPtr<UMaterialInstanceDynamic>> SlotSkins, BustSkins;
	void FitSlot(FSlotView& V);
	void PlaceBoard(FDollView& V);
	// The look's key (template|prototype|armour|weapons) and a new figure for it; false when none.
	static FString DollLook(const AEIUnit* Unit);
	bool BuildDoll(FDollView& V, AEIUnit* Unit, float Rate);
    bool BuildDollAppearance(FDollView& V,const ei::unitview::Record& Look,const FString& Key,float Rate);
    TSharedPtr<struct FEICharacterView> CampCharacterSubject;
	void ReleaseView(FDollView& V);
	void PlaceDoll();
	void CycleDollIdle(FDollView& V);
	UMaterialInstanceDynamic* CapturePanelFigure(const FString& Key, const UEIFigureComponent* From,
		const ei::unitview::Record* View, float Info, float Altitude, float K, float Shade, TFunctionRef<bool()> Build);
	void PlacePanelFigureValues(float Info,float Altitude);
	float PanelViewInfo = -1, PanelViewAltitude = 0;
	bool Build(FFace& F, const ei::unitview::Record& View);
	void Place(FFace& F, const ei::hud::Rect& FaceRect, float K, float ModelScale, float CenterY);
	void Release(FFace& F);
	TArray<FFace> Faces;
	TSet<TWeakObjectPtr<const AActor>> Pinned;
	TSet<FString> Missing;  // face keys without a model or texture
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> Keep;
};
