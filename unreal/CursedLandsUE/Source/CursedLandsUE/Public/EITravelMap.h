#pragma once

#include "CoreMinimal.h"
#include "EIFormats.h"
#include "GameFramework/Actor.h"
#include "EITravelMap.generated.h"

class SEITravelMapView;
class SEIZoneObjectives;
class UEIFigureComponent;
class UMaterialInstanceDynamic;
class USceneCaptureComponent2D;
class UTexture2D;
class UTextureRenderTarget2D;

// The global travel map (ui/travel_map.gd TravelMap; the original screen 4),
// shown when the party walks into an "edge" zone: the allod's island seen
// through the interface camera (its origin 10 units before screen point
// (400, 280), turned 144 degrees about the view x axis times the turn angle,
// ei::travel), unlit: the island ("down", <allod>mapg), the allod's game
// zones' pieces (<allod>map when explored, mapg when not; explored and done
// pieces x 0.5; the hovered one in the allod's highlight colour), the
// villages next to them (their #figure at #position, x 0.3), the quest
// markers of quests in progress (GS q.<zone>.<quest> = 1), the pointball and
// the bobbing arrow over the edge the party left by; three translucent
// astral layers of the original's cloud noise turning with the island. The
// screen: the allod and "Day N, h:mm" panel, the hovered place's panel (its
// name and quests), the turn buttons (held: pi / 4 a second; a right drag
// turns 1/300 rad a pixel) and the camp button (tips 90100..90102), the
// remake's "Stay here". wind.wav loops; zone.wav on a new place, move.wav,
// transit.wav, ok.wav. A piece travels by its quickest offered route (the
// zone objectives screen is not ported), a village (or on Gipat a piece
// linked to it) at once. Lives on its own stage 30 km below the world.
// A travel map destination: its zone, entrance and route hours. The remake's
// trips to other islands (ei::islands) carry their island (ReturnAllod) or a
// Suslanger revisit; a route into another allod than the map's (bCross) is a
// button of its own, as the return trips are (ui/travel_map.gd _build_extra).
struct FEITravelOption
{
	FString Zone;
	int32 Entrance = 1;
	float Hours = 0.0f;
	FString ReturnAllod;  // a return trip: that island's allod
	FString Title;        // the zone's name (the buttons and their tips)
	bool bRevisit = false, bCross = false;
};

UCLASS()
class CURSEDLANDSUE_API AEITravelMap : public AActor
{
	GENERATED_BODY()

public:
	AEITravelMap();

	using FOption = FEITravelOption;
	using FChoice = TDelegate<void(int32)>;
	void BindChoices(bool bLeader, FChoice Respond);
	static bool OpenForSeat(APlayerController& Player, TObjectPtr<AEITravelMap>& Slot, const FString& Edge,
		const TArray<FOption>& Routes, const TArray<FString>& Starts, bool bLeader, FChoice Respond, int64 Offer = 0);
	// TravelMap.setup: the edge left by, the offered routes, the starting areas
	// shown as their own piece.
	void Open(const FString& Edge, const TArray<FOption>& InOptions, const TArray<FString>& InStartZones);
	void Close();
	bool IsOpen() const { return bOpen; }
	// A co-op guest's map (TravelMap.setup leader false): it shows the routes and the
	// camp; the party's leader picks.
	bool bReadOnly = false;
	bool IsCovered() const { return bCovered; }
	// A test's press on the first offered piece's place, as the view's click does.
	void SmokePressFirst();
	// Hidden under the camp opened from it (shown again when the camp closes).
	void SetCovered(bool bInCovered);
	TFunction<void(const FOption&)> OnPicked;
	TFunction<void()> OnStay;
	TFunction<void()> OnCamp;
	TFunction<void()> OnMenu;
	// An explored piece (not one standing for its village): the zone objectives screen.
	TFunction<void(const FString& Zone)> OnObjectives;
	// game_hud.gd _show_travel on every peer (CL-367): the camp button opens the camp without a trader over the map
	// where Session.camp_available holds (the seat's own answer, UEICampSubsystem::CampAvailable), Esc the seat's
	// game menu, an explored piece the seat's objectives page. A seat supplies only those two.
	void BindSeat(TFunction<void(const FString& Zone)> Objectives, TFunction<void()> Menu);
	// The objectives page over the map (SEIZoneObjectives::OpenTravelForSeat): the cover holds while it is up.
	TWeakPtr<SEIZoneObjectives> CoverPage;
	int32 PagesClosedWithMap = 0;

	virtual void Tick(float DeltaSeconds) override;

	// The screen (SEITravelMapView): 800-space points (the 4:3 frame's height,
	// x from the window's centre).
	void Hover(float X800, float Y800);
	void Press(float X800, float Y800);
	void Release();
	void DragTurn(float Pixels);
	float Width800 = 800.0f;

	// What the screen draws.
	FString Allod, Here;
	float Angle = 0.0f;
	int32 Turn = 0;
	// The map's keys while it has the keyboard (PAR-9f7fc04): the field action a key is bound to (tutorial_script,
	// quicksave, quickload), or empty; Key hands it to the seat's FieldTravelKey.
	static FString KeyAction(const FKey& Key);
	bool Key(const FKey& Key);
	bool bNoCamp = false;
	int32 HoverIndex = -1;
	bool bHoverBrief = false;
	FString HoverName;
	TArray<FString> HoverQuests;
	// CL-550 (the EID3D renderer's world map previews): the hovered explored section's map (EISaves::ZonePicture, the
	// zone's #maps picture, north up) while travel_previews is on; null for a village, an unexplored piece or Off.
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> HoverPreview;
	int32 PreviewsDrawn = 0;  // automation: paints that drew it
	// -EIPlayTravelMap's hover (EITravelFlow): the view's mouse moves (Slate synthesizes them) leave it for its shot.
	bool bPinnedHover = false;
	FLinearColor Highlight = FLinearColor(0.0f, 1.0f, 0.0f);
	UMaterialInstanceDynamic* ViewMaterial() const { return ViewMat; }
	// The astral layers' textures and their island heights (the screen draws
	// them as projected grids: below the island, then above it).
	static constexpr int32 NumLayers = 3;
	UTexture2D* LayerTexture(int32 I) const;
	float LayerZ(int32 I) const;
	static float LayerSize();

	// Smoke counters and the last pick.
	int32 Opens = 0, Pieces = 0, Briefs = 0, Markers = 0, Picks = 0, Builds = 0;
	FString Picked, PieceStates;
	TArray<FOption> Options;
	TArray<FString> StartZones;
	// The screen point of a piece's or village's centre (smoke runs click it).
	bool PlaceCentre(const FString& Zone, float& X800, float& Y800) const;
	// The remake's buttons under the map (_build_extra): an option's button
	// pressed as the mouse does, or the pointer rested on it (smoke runs);
	// false when it is not drawn. ExtraButtons: the buttons the last frame drew.
	bool PressExtra(int32 Option);
	bool HoverExtra(int32 Option);
	int32 ExtraButtons = 0;
	// Frames a read-only (guest) map drew "The party leader chooses the destination." (PAR-8b25809).
	int32 LeaderNotes = 0;
	FString ExtraLabels;
	int32 PieceAt(float X800, float Y800) const;
	// TravelMap.pad_targets: the brief figures and the explored pieces at their centres (800-space points, a piece
	// only where it is the one picked there and no button is), for the pad's snap targets.
	void PadPoints(TArray<FVector2f>& Out800) const;
	// pad_right_stick: the island turns a quarter turn a second at full deflection.
	void PadTurn(float Radians);

private:
	friend class SEITravelMapView;
	friend class FEICoopOneRouteMapTest;  // an open map without the game's data
	friend class FEICoopOneTravelObjectivesTest;
	friend class FEIObjectivesFrameReleaseTest;  // AUD-f0d2cbd
	friend class FEITravelPreviewTest;  // CL-550
	friend class FEIWorldMapCampTest;  // CursedLands.Campaign.Camp.WorldMapCampAvailable (GPA-spells-1)

	struct FFigure
	{
		FString Id;            // the zone of a piece or village
		UEIFigureComponent* Figure = nullptr;
		TArray<UMaterialInstanceDynamic*> Mats;
		ei::Vec3 At{};
		float Scale = 1.0f;
		std::vector<ei::Vec3> Tris;  // island space
		int32 State = 0;       // GS z.<id>
		int32 Link = -1;       // a piece's linked village
		int32 Piece = -1;      // a village's piece
		TArray<FString> Quests;
	};
	TArray<FFigure> PieceFigs, BriefFigs, Others;
	int32 ArrowIndex = -1;
	ei::Vec3 HerePos{};
	int64 OpenOffer = 0;
	bool bOpen = false, bLink = false, bCovered = false;
	float Clock = 0.0f, Fade = 0.0f;
	UPROPERTY(Transient)
	TObjectPtr<USceneCaptureComponent2D> Capture;
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> Target;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ViewMat;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> Keep;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> AstralLayers;
	UPROPERTY(Transient)
	TObjectPtr<class UAudioComponent> Wind;
	TSharedPtr<SEITravelMapView> View;
	// Two 256 x 256 noise frames, sampled from four octaves each.
	TArray<float> CloudA, CloudB;
	FRandomStream Rng;
	FFigure* AddFigure(TArray<FFigure>& Into, const FString& Model, const FString& Texture, const ei::Vec3& At, float Scale, const FString& Id);
	void Place(FFigure& F);
	void PlaceAll();
	void ApplyHighlight();
	void ClearFigures();
	void UpdateClouds(float Dt);
	void NewCloudFrame(TArray<float>& Out);
	void Aim();
	int32 BriefAt(float X800, float Y800) const;
	bool SeparateBrief(int32 Piece) const;
	const FOption* Offer(const FString& Zone) const;
	void Sound(const TCHAR* Name) const;
	FVector ToStage(const ei::Vec3& View) const;
};
