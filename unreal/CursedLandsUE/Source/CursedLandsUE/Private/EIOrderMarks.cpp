#include "EIOrderMarks.h"

#include "Components/CapsuleComponent.h"
#include "EIFormats_marks.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "EIPlayerController.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopGuest.h"
#include "EICoopReplica.h"
#include "EIFormats_camera.h"
#include "EngineUtils.h"
#include "EICampaignViewController.h"
#include "EILever.h"
#include "Engine/LocalPlayer.h"
#include "HAL/IConsoleManager.h"
#include "Engine/GameViewportClient.h"
#include "SceneView.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MaterialShared.h"
#include "RHIGlobals.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "ProceduralMeshComponent.h"

// GitHub #341: 0 lays the outline over the whole view, as the post-process ring was, to compare their cost on a device.
static TAutoConsoleVariable<int32> CVarOutlineAreas(TEXT("ei.OutlineAreas"), 1,
	TEXT("1: M_EIOutline is drawn only near its marked figures (default). 0: over the whole view."));

AEIOrderMarks::AEIOrderMarks()
{
	PrimaryActorTick.bCanEverTick = true;
	// The selection's triangle follows the selection while the game is paused.
	PrimaryActorTick.bTickEvenWhenPaused = true;
	// CL-566: after the units are drawn for this frame. The grid places them in the tickable pass after the physics
	// groups and a guest's replicas in their own actor ticks; in the default group the triangle stood where the hero
	// was a frame before and trailed it while it ran (Godot's OrderMarks._process reads the frame's positions).
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	Triangles = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Triangles"));
	RootComponent = Triangles;
	Triangles->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Triangles->SetCastShadow(false);
	Triangles->bUseAsyncCooking = false;
}

AEIOrderMarks* AEIOrderMarks::Find(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	for (TActorIterator<AEIOrderMarks> It(World); World && It; ++It)
	{
		return *It;
	}
	return nullptr;
}

float AEIOrderMarks::GroundAt(float X, float Y)
{
	if (!Map.IsValid())
	{
		for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
		{
			Map = *It;
			break;
		}
	}
	return Map.IsValid() ? Map->HeightAtEI(X, Y) : 0.0f;
}

float AEIOrderMarks::StandGroundAt(float X, float Y, float FeetZ)
{
	// The camera's WalkGround rule (GH-234), in metres: Godot's world.ground_at takes the highest floor, which
	// would lift the mark of a unit walking under a bridge onto the deck.
	const float Terrain = GroundAt(X, Y);
	const auto Floor = Map.IsValid() ? Map->AuthoredFloorNearEI(X, Y, FeetZ, 1.5f) : std::nullopt;
	return Floor ? FMath::Max(Terrain, Floor->height) : Terrain;
}

void AEIOrderMarks::ViewerSelection(UWorld& World, TSet<const AActor*>& Out, bool& bDirect)
{
	Out.Reset();
	bDirect = false;
	if (const AEICoopSessionPlayerController* Guest = EICoopGuest::Guest(&World))
	{
		// A guest's world holds replicas; its selection is its HUD's, by host entity.
		bDirect = Guest->FieldDirectView();  // every seat's direct view (CL-463)
		TSet<int64> Ids;
		for (const uint64 Id : Guest->HUDSelection().selected())
		{
			Ids.Add(int64(Id));
		}
		for (TActorIterator<AEICoopReplica> It(&World); It && !Ids.IsEmpty(); ++It)
		{
			if (Ids.Contains(It->Entity))
			{
				Out.Add(*It);
			}
		}
		return;
	}
	const AEIPlayerController* ViewPC = Cast<AEIPlayerController>(World.GetFirstPlayerController());
	bDirect = ViewPC && ViewPC->FieldDirectView();
	for (TActorIterator<AEIUnit> It(&World); It; ++It)
	{
		if (It->IsSelected())
		{
			Out.Add(*It);
		}
	}
}

const AActor* AEIOrderMarks::ViewerHover(UWorld& World)
{
	if (const AEICoopSessionPlayerController* Guest = EICoopGuest::Guest(&World))
	{
		const int64 Entity = Guest->HUDUnderCursor();
		for (TActorIterator<AEICoopReplica> It(&World); It && Entity != 0; ++It)
		{
			if (It->Entity == Entity) return *It;
		}
		return nullptr;
	}
	const AEIPlayerController* ViewPC = Cast<AEIPlayerController>(World.GetFirstPlayerController());
	return ViewPC ? ViewPC->HoveredUnit() : nullptr;
}

AEILever* AEIOrderMarks::ViewerHoverLever(UWorld& World)
{
	AEICampaignViewController* Seat = Cast<AEICampaignViewController>(World.GetFirstPlayerController());
	return Seat ? Seat->FieldPointerObject() : nullptr;
}

void AEIOrderMarks::PresentSelection(const TSet<const AActor*>& Selected, bool bDirect, const AActor* Hovered, AEILever* HoveredLever)
{
	UWorld* World = GetWorld();
	const bool bGlow = ei::camera::selectionGlow(EIOptions::Get("selection_glow"), bDirect, EIOptions::Get("control_mode"));
	const int32 OutlineMode = EIOptions::Get("hover_outline");
	const int32 TalkMode = EIOptions::Get("talk_outline");
	const bool bTriangle = EIOptions::Get("select_type") == 1;
	// OrderMarks._process: SelectionType 1's band of six triangles under every
	// selected unit, at its drawn place, the apex along its facing.
	TArray<FVector> Vertices;
	TArray<int32> Indices;
	TriangleUnits = 0;
	WhiteUnits = 0;
	OutlinedUnits = 0;
	OutlinedActors.Reset();
	EIUnitView::ForEachPresentation(*World, [&](const EIUnitView::Presentation& P)
	{
		const bool bSelected = P.Alive && Selected.Contains(P.Actor);
		if (UEIFigureComponent* Figure = P.Figure)
		{
			const int32 Stencil = P.Actor->IsHidden() ? 0 : ei::camera::outlineStencil(OutlineMode, Hovered && P.Actor == Hovered, bSelected, P.Alive,
				Figure->LitBy(UEIFigureComponent::LitTalk), TalkMode);
			Figure->SetOutline(Stencil);
			OutlinedUnits += Stencil > 0 ? 1 : 0;
			if (Stencil > 0) OutlinedActors.Add(P.Actor);
			const bool bWhite = bSelected && bGlow;
			if (bWhite || Figure->LitBy(UEIFigureComponent::LitSelected))
			{
				Figure->SetLit(bWhite, UEIFigureComponent::LitSelected);
			}
			WhiteUnits += bWhite ? 1 : 0;
		}
		if (!bTriangle || !bSelected || P.Actor->IsHidden())
		{
			return;
		}
		const FVector F = P.Actor->GetActorForwardVector();
		const ei::Vec2 Centre{float(P.Feet.X / 100.0), float(-P.Feet.Y / 100.0)};
		for (const ei::Vec3& V : ei::marks::selectionTriangle(Centre, {float(F.X), float(-F.Y)}, StandGroundAt(Centre.x, Centre.y, float(P.Feet.Z / 100.0))))
		{
			Indices.Add(Vertices.Num());
			Vertices.Add(FVector(V.x * 100.0, -V.y * 100.0, V.z * 100.0));
		}
		++TriangleUnits;
	});
	// The object under the pointer: marked 1 like a hovered unit, the one it left cleared.
	AEILever* Lever = HoveredLever && !HoveredLever->IsHidden() && ei::camera::outlineStencil(OutlineMode, true, false, true) > 0 ? HoveredLever : nullptr;
	if (AEILever* Was = OutlinedLever.Get(); Was && Was != Lever) Was->SetOutline(0);
	OutlinedLever = Lever;
	if (Lever)
	{
		Lever->SetOutline(1);
		OutlinedActors.Add(Lever);
	}
	ShowOutline(OutlinedUnits > 0 || Lever);
	if (Vertices.IsEmpty())
	{
		if (Triangles->GetNumSections() > 0)
		{
			Triangles->ClearAllMeshSections();
			++TriangleClears;
		}
		ShownTriangles.Reset();
		return;
	}
	// AUD-d9eb09d: still units under an unchanged selection (a paused field) keep the section as it is; any move,
	// the interpolated ones included, writes it again.
	if (Triangles->GetNumSections() > 0 && Vertices == ShownTriangles)
	{
		return;
	}
	const uint32 C = ei::marks::SelColor;
	const FLinearColor Colour(float((C >> 16) & 255u) / 255.0f, float((C >> 8) & 255u) / 255.0f, float(C & 255u) / 255.0f, float(C >> 24) / 255.0f);
	TArray<FVector> Normals;
	Normals.Init(FVector::UpVector, Vertices.Num());
	TArray<FVector2D> UV;
	UV.Init(FVector2D::ZeroVector, Vertices.Num());
	TArray<FLinearColor> Colours;
	Colours.Init(Colour, Vertices.Num());
	Triangles->CreateMeshSection_LinearColor(0, Vertices, Indices, Normals, UV, Colours, TArray<FProcMeshTangent>(), false);
	ShownTriangles = MoveTemp(Vertices);
	++TriangleWrites;
	// The marker's material: unshaded, two-sided, half-transparent vertex colour, set once (the component keeps it
	// for the section's later writes, as Godot keeps its material).
	static const TCHAR* Path = TEXT("/Game/EI/M_EISelection.M_EISelection");
	if (!bTriangleMaterial)
	{
		if (UMaterialInterface* M = UEIGameDataSubsystem::LoadBase(Path))
		{
			Triangles->SetMaterial(0, M);
			bTriangleMaterial = true;
		}
	}
}

void AEIOrderMarks::ShowOutline(bool bAny)
{
	bOutlineWanted = bAny;
	if (!bAny && !OutlineQuads)
	{
		return;
	}
	if (!OutlineQuads)
	{
		// LoadBase stands in the default surface material for a missing asset: an older Content without the outline
		// material draws none, and is asked once.
		UMaterialInterface* Base = bOutlineMissing ? nullptr : UEIGameDataSubsystem::LoadBase(*OutlinePath);
		if (!Base || Base->GetName() != TEXT("M_EIOutline") || !OutlineDrawable(Base, GetWorld()->GetFeatureLevel()))
		{
			UE_CLOG(Base && Base->GetName() == TEXT("M_EIOutline"), LogTemp, Warning, TEXT("EI outline: M_EIOutline has no shaders for this renderer; no outline is drawn"));
			bOutlineMissing = true;
			return;
		}
		OutlineQuads = NewObject<UProceduralMeshComponent>(this, TEXT("OutlineQuads"));
		OutlineQuads->SetupAttachment(RootComponent);
		OutlineQuads->SetUsingAbsoluteLocation(true);
		OutlineQuads->SetUsingAbsoluteRotation(true);
		OutlineQuads->SetUsingAbsoluteScale(true);
		OutlineQuads->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		OutlineQuads->SetCastShadow(false);
		OutlineQuads->bUseAsyncCooking = false;
		OutlineQuads->bRenderCustomDepth = false;
		// Last among the translucent draws, over water and effects, as the post-process ring was.
		OutlineQuads->SetTranslucentSortPriority(32000);
		OutlineQuads->RegisterComponent();
		OutlineMaterial = UMaterialInstanceDynamic::Create(Base, this);
	}
	OutlineQuads->SetVisibility(bAny);
}

bool AEIOrderMarks::OutlineDrawable(const UMaterialInterface* Material, ERHIFeatureLevel::Type Level)
{
	const UMaterial* Base = Material ? Material->GetMaterial_Concurrent() : nullptr;
	const FMaterialResource* Resource = Base ? Base->GetMaterialResource(GShaderPlatformForFeatureLevel[Level]) : nullptr;
	return Resource && Resource->GetGameThreadShaderMap() != nullptr;
}

void AEIOrderMarks::UpdateOutlineAreas(const FSceneViewProjectionData* View)
{
	if (!OutlineMaterial || !OutlineQuads) return;
	const bool bWhole = !View || CVarOutlineAreas.GetValueOnGameThread() == 0;
	std::vector<ei::camera::OutlineBox> Marked;
	if (bWhole)
	{
		Marked.push_back({0.0f, 0.0f, 1.0f, 1.0f});
	}
	else
	{
		const FIntRect Rect = View->GetConstrainedViewRect();
		const FMatrix ViewProjection = View->ComputeViewProjectionMatrix();
		const FVector2D Size(FMath::Max(Rect.Width(), 1), FMath::Max(Rect.Height(), 1));
		for (const TWeakObjectPtr<const AActor>& Weak : OutlinedActors)
		{
			const AActor* Actor = Weak.Get();
			if (!Actor) continue;
			// The parts that write the outline's stencil, the figure's and its attached actors' (weapons, a lever's
			// visual); the actor's own bounds hold colliders and effects the ring never touches.
			FBox Drawn(ForceInit);
			Actor->ForEachComponent<UPrimitiveComponent>(true, [&](const UPrimitiveComponent* Part)
			{
				if (Part->IsRegistered() && Part->bRenderCustomDepth && Part->CustomDepthStencilValue > 0 && Part->IsVisible()) Drawn += Part->Bounds.GetBox();
			});
			if (!Drawn.IsValid) continue;
			const FVector Origin = Drawn.GetCenter(), Extent = Drawn.GetExtent();
			FBox2D Area(ForceInit);
			bool bBehind = false;
			for (int32 K = 0; K < 8 && !bBehind; ++K)
			{
				const FVector Corner = Origin + Extent * FVector(K & 1 ? 1 : -1, K & 2 ? 1 : -1, K & 4 ? 1 : -1);
				FVector2D At;
				bBehind = !FSceneView::ProjectWorldToScreen(Corner, Rect, ViewProjection, At);
				Area += (At - FVector2D(Rect.Min)) / Size;
			}
			Marked.push_back(bBehind ? ei::camera::OutlineBox{0.0f, 0.0f, 1.0f, 1.0f}
				: ei::camera::OutlineBox{float(Area.Min.X), float(Area.Min.Y), float(Area.Max.X), float(Area.Max.Y)});
		}
	}
	const std::vector<ei::camera::OutlineBox> Areas = ei::camera::outlineBoxes(Marked);
	ShownAreas.Reset();
	for (int32 I = 0; I < ei::camera::OutlineBoxes; ++I)
	{
		ShownAreas.Add(I < int32(Areas.size()) ? FVector4f(Areas[I].x0, Areas[I].y0, Areas[I].x1, Areas[I].y1) : FVector4f(2.0f, 2.0f, -1.0f, -1.0f));
	}
	if (!View)
	{
		return;  // nowhere to lay the quads out
	}
	// Every marked figure off the view: nothing is drawn.
	OutlineQuads->SetVisibility(!Areas.empty());
	if (Areas.empty())
	{
		return;
	}
	// The quads, padded by the ring's reach (M_EIOutline's Width at 1080 lines, scaled with the view) and two pixels,
	// stand 5 cm past the near plane along the view's rays, relative to the eye so they keep full precision far from
	// the world's origin.
	const FIntRect Rect = View->GetConstrainedViewRect();
	const FVector2D Size(FMath::Max(Rect.Width(), 1), FMath::Max(Rect.Height(), 1));
	float Width = 2.5f;
	OutlineMaterial->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Width")), Width);
	const double Pad = FMath::Max(1.0, Width * Size.Y / 1080.0) + 2.0;
	const FMatrix InverseViewProjection = View->ComputeViewProjectionMatrix().Inverse();
	TArray<FVector> Vertices;
	TArray<int32> Indices;
	for (int32 I = 0; I < ei::camera::OutlineBoxes; ++I)
	{
		const bool bUsed = I < int32(Areas.size());
		const ei::camera::OutlineBox& B = Areas[bUsed ? I : 0];
		const FVector2D Lo = FVector2D(Rect.Min) + FVector2D(B.x0, B.y0) * Size - Pad, Hi = FVector2D(Rect.Min) + FVector2D(B.x1, B.y1) * Size + Pad;
		const int32 First = Vertices.Num();
		for (const FVector2D& Pixel : {Lo, FVector2D(Hi.X, Lo.Y), Hi, FVector2D(Lo.X, Hi.Y)})
		{
			FVector Near, Direction;
			FSceneView::DeprojectScreenToWorld(bUsed ? Pixel : Lo, Rect, InverseViewProjection, Near, Direction);
			Vertices.Add(Near - View->ViewOrigin + Direction * 5.0);
		}
		Indices.Append({First, First + 1, First + 2, First, First + 2, First + 3});
	}
	OutlineQuads->SetWorldLocationAndRotation(View->ViewOrigin, FRotator::ZeroRotator);
	TArray<FVector> Normals;
	Normals.Init(FVector::UpVector, Vertices.Num());
	TArray<FVector2D> UV;
	UV.Init(FVector2D::ZeroVector, Vertices.Num());
	TArray<FLinearColor> Colours;
	Colours.Init(FLinearColor::White, Vertices.Num());
	if (OutlineQuads->GetNumSections() == 0)
	{
		OutlineQuads->CreateMeshSection_LinearColor(0, Vertices, Indices, Normals, UV, Colours, TArray<FProcMeshTangent>(), false);
		OutlineQuads->SetMaterial(0, OutlineMaterial);
	}
	else
	{
		OutlineQuads->UpdateMeshSection_LinearColor(0, Vertices, Normals, UV, Colours, TArray<FProcMeshTangent>());
	}
}

int32 AEIOrderMarks::OutlineQuadVertices() const
{
	const FProcMeshSection* Section = OutlineQuads ? OutlineQuads->GetProcMeshSection(0) : nullptr;
	return Section ? Section->ProcVertexBuffer.Num() : 0;
}

bool AEIOrderMarks::OutlineShown() const
{
	return OutlineQuads && OutlineQuads->IsVisible();
}

void AEIOrderMarks::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (const UEIGridNav* Grid = UEIGridNav::Get(GetWorld())) GridPassesAtTick = Grid->DrawPasses;
	TSet<const AActor*> Selected;
	bool bDirect = false;
	ViewerSelection(*GetWorld(), Selected, bDirect);
	// The pointer's picks only while the glow outline wants them; a unit under the pointer comes before an object.
	const AActor* Hovered = nullptr;
	AEILever* Lever = nullptr;
	if (EIOptions::Get("hover_outline") > 0)
	{
		Hovered = ViewerHover(*GetWorld());
		Lever = Hovered ? nullptr : ViewerHoverLever(*GetWorld());
	}
	PresentSelection(Selected, bDirect, Hovered, Lever);
	if (bOutlineWanted && OutlineQuads)
	{
		FSceneViewProjectionData View;
		const ULocalPlayer* LP = GetWorld()->GetFirstLocalPlayerFromController();
		if (LP && LP->ViewportClient && LP->ViewportClient->Viewport && LP->GetProjectionData(LP->ViewportClient->Viewport, View))
		{
			UpdateOutlineAreas(&View);
		}
	}
}

void AEIOrderMarks::ShowOrder(AEIUnit* Unit, const FVector& At, int32 Mode, float ReachCm, const FString& Spell, bool bSpellOnUnit)
{
	AEIParticles* Fx = AEIParticles::Find(this);
	if (!Unit || !Unit->IsAlive() || !Fx || EIOptions::Get("show_path") == 0)
	{
		return;
	}
	++Orders;
	FEIOrderNotice Notice;
	if (!BuildOrder(Unit, At, Mode, ReachCm, Notice, Spell, bSpellOnUnit))
	{
		return;
	}
	bool bPath = false, bTarget = false;
	ShowReplacing(*Fx, PausedMarks, int64(Unit->GetUniqueID()), GetWorld()->IsPaused(), Notice, &PausedReplaced, &bPath, &bTarget);
	if (bPath)
	{
		++PathMarks;
		PathDots += Notice.Ticks.Num();
	}
	if (bTarget)
	{
		(Notice.bCross ? Crosses : Rings) += 1;
	}
	LastOrder = FString::Printf(TEXT("%d %d %d"), Notice.DotsMode, Notice.bCross ? 1 : 0, Notice.Ticks.Num());
}

TArray<int32> AEIOrderMarks::ShowReplacing(AEIParticles& Fx, TMap<int64, TArray<int32>>& Paused, int64 Key, bool bPaused,
	const FEIOrderNotice& N, int32* Replaced, bool* bPath, bool* bTarget)
{
	if (TArray<int32>* Old = Paused.Find(Key))
	{
		for (const int32 Id : *Old)
			if (Fx.RemoveEffect(Id) && Replaced) ++*Replaced;
		Paused.Remove(Key);
	}
	TArray<int32> Made = PresentOrder(Fx, N, bPath, bTarget);
	if (bPaused && !Made.IsEmpty()) Paused.Add(Key, Made);
	return Made;
}

TArray<int32> AEIOrderMarks::PresentOrder(AEIParticles& Fx, const FEIOrderNotice& N, bool* bPath, bool* bTarget)
{
	TArray<int32> Made;
	if (!N.Ticks.IsEmpty())
	{
		std::vector<ei::Vec3> Ticks;
		for (const FVector& T : N.Ticks)
		{
			Ticks.push_back({float(T.X), float(T.Y), float(T.Z)});
		}
		if (const int32 Id = Fx.SpawnOrderMark(0x2039, Ticks.front(), ei::marks::pathK118(N.DotsMode), Ticks))
		{
			Made.Add(Id);
			if (bPath) *bPath = true;
		}
	}
	if (const int32 Id = Fx.SpawnOrderMark(N.bCross ? 0x203b : 0x203a, {float(N.Target.X), float(N.Target.Y), float(N.Target.Z)}, 0.0f, {}))
	{
		Made.Add(Id);
		if (bTarget) *bTarget = true;
	}
	return Made;
}

bool AEIOrderMarks::BuildOrder(AEIUnit* Unit, const FVector& At, int32 Mode, float ReachCm, FEIOrderNotice& Out, const FString& Spell,
	bool bSpellOnUnit)
{
	if (!Unit || !Unit->IsAlive())
	{
		return false;
	}
	// preview_order_path: the unit's own route to the point: a move plans from its
	// cell's table, an order on a unit lifts that unit, on a lever its footprint.
	const FVector From = Unit->GetActorLocation();
	EINavQuery::FPathOptions Options;
	Options.bPoints = true;
	Options.bMotion = true;
	Options.RecastContext = Unit->GetController() ? static_cast<AActor*>(Unit->GetController()) : static_cast<AActor*>(Unit);
	Options.bWetFlat = Mode == ei::marks::Move;
	Options.bFreshOrder = true;  // GH-265: the route the order will plan, not a replan's
	if (const UEIGridNav* Grid = Mode != ei::marks::Move && EINavQuery::UsesGrid(this) ? UEIGridNav::Get(this) : nullptr)
	{
		Options.Target = Grid->UnitAt(At);
		const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController());
		Options.ObjectKey = AI ? AI->UseObjectKey(At) : -1;
	}
	EINavQuery::FPath Route;
	const bool bFailed = !EINavQuery::FindPath(this, Unit, From, At, Options, Route);
	std::vector<ei::Vec2> Points;
	if (!bFailed)
	{
		for (const FVector& Q : Route.Points)
		{
			Points.push_back({float(Q.X / 100.0), float(-Q.Y / 100.0)});
		}
	}
	// _send_motion_notice: the dots' mode and the target's mark.
	const ei::Vec2 Pos{float(From.X / 100.0), float(-From.Y / 100.0)}, Target{float(At.X / 100.0), float(-At.Y / 100.0)};
	const ei::Vec2 End = bFailed ? Pos : Points.back();
	const float Reach = ReachCm < 0.0f ? -1.0f : ReachCm / 100.0f;
	// AUD-c78e0fa: in reach and with the action's ray clear from there (_ghost_ray, _ghost_in_range), as the strike
	// (AttackSightClear) and a traced cast need: a target in reach behind a wall is not "already there".
	ei::marks::GhostRay Ray;
	const UEIGridNav* RayGrid = Mode != ei::marks::Move && Reach >= 0.0f ? UEIGridNav::Get(this) : nullptr;
	RayGrid = RayGrid && RayGrid->AppliesTo(this) ? RayGrid : nullptr;
	const AEIMapActor* RayMap = RayGrid ? AEIMapActor::Find(Unit) : nullptr;
	double EyeCm = 0.0;
	if (RayGrid)
	{
		const bool bCasting = !Spell.IsEmpty();
		bool bTraced = false;
		if (UEIGameDataSubsystem* Data = bCasting ? UEIGameDataSubsystem::Get(this) : nullptr; Data && Data->IsOpen() && Data->Game().db)
		{
			const ei::spells::Spell S = ei::spells::parse(*Data->Game().db, TCHAR_TO_UTF8(*Spell));
			bTraced = S.proto && ei::Database::number(*S.proto, "require_trace", 0.0) != 0.0;
		}
		const AEIUnit* T = !bCasting || bSpellOnUnit ? Options.Target : nullptr;
		const FVector TAt = T ? T->LogicLocation() : At;
		Ray = ei::marks::ghostRay(T != nullptr, {float(TAt.X / 100.0), float(-TAt.Y / 100.0)}, T ? float(T->EyeZ(true) / 100.0) : 0.0f,
			T ? (Unit->BodyRadius() + T->BodyRadius()) / 100.0f : 0.0f, bCasting, bTraced, Target,
			RayMap ? RayMap->HeightAtEI(Target.x, Target.y) : float(At.Z / 100.0));  // world.ground_at: the terrain, not a floor
		// The ghost's eye: the unit standing, over its stand height there (unit.gd _ghost_eye_offset: no crouch).
		EyeCm = Unit->EyeZ(false) - RayGrid->StandZ(Unit->LogicLocation());
	}
	const auto RayClear = [&](ei::Vec2 P, ei::Vec2 To, float ToZ)
	{
		const FVector From3(P.x * 100.0, -P.y * 100.0, 0.0);
		return RayGrid->SightRay(FVector(From3.X, From3.Y, RayGrid->StandZ(From3) + EyeCm), FVector(To.x * 100.0, -To.y * 100.0, ToZ * 100.0)) >= 0.1f;
	};
	const auto InReach = [&](ei::Vec2 P) { return Reach >= 0.0f && ei::marks::ghostInRange(P, Target, Reach, Ray, RayClear); };
	const bool bAlready = InReach(Pos);
	const bool bEndIn = InReach(End);
	RayBlockedNotices += Reach >= 0.0f && ei::marks::dist2(Pos, Target) <= Reach * Reach && !bAlready ? 1 : 0;
	const ei::marks::Notice N = ei::marks::notice(Mode, Reach, bFailed, Pos, Target, End, bAlready, bEndIn);
	std::vector<ei::Vec3> Ticks;
	if (N.mode != ei::marks::NoDots && !bFailed)
	{
		// Follow the same support as movement. A terrain-only sample puts dots
		// beneath walkable scenery such as bridges, where water may hide them.
		const AEIMapActor* FloorMap = AEIMapActor::Find(Unit);
		const bool bAuthoredFloor = FloorMap && FloorMap->TerrainData();
		FVector Feet = From - FVector(0.0, 0.0, Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
		// On the grid the dots follow the unit's motion spline as Godot's do (_ghost_ticks); Recast's corners keep the polyline.
		std::vector<ei::Vec2> Dots;
		if (!Route.Motion.cells.empty())
		{
			const ei::nav::Spline Spline = ei::marks::ghostSpline(Route.MotionFrom, End, Route.Motion, Route.MotionFacing);
			const double Cutoff = N.cutoff ? ei::marks::ghostCutoffTicks(Spline, InReach) : 1e6;
			Dots = ei::marks::ghostSplineDots(Spline, Cutoff);
		}
		else
		{
			Dots = ei::marks::ghostDots(Points, N.cutoff ? ei::marks::reachCutoff(Points, Target, Reach) : -1.0f);
		}
		for (const ei::Vec2& D : Dots)
		{
			FVector Step(D.x * 100.0, -D.y * 100.0, Feet.Z);
			if (!bAuthoredFloor)
			{
				Step.Z = 0.0;
			}
			else if (!Ticks.empty() || FVector::DistSquared2D(Feet, Step) >= 1.0)
			{
				Step.Z = FloorMap->GridStepGroundZ(Feet, Step);
			}
			// GH-248: on a wading cell the dot sits on the water, not under it (the next step still reads the bed).
			// CL-226: on the drawn snow or sand, not under it.
			const float Ground = FloorMap ? FloorMap->DrawnGroundAtEI(D.x, D.y, float(Step.Z / 100.0)) : float(Step.Z / 100.0);
			Ticks.push_back({D.x, D.y, ei::marks::markSurface(Ground, FloorMap ? FloorMap->WaterLevelAtEI(D.x, D.y) : -INFINITY)});
			Feet = Step;
		}
	}
	// The target's mark on the same support as the dots (GitHub #129): a bridge deck, not the ground beneath.
	float TargetZ = GroundAt(Target.x, Target.y);
	if (const AEIMapActor* FloorMap = AEIMapActor::Find(Unit); FloorMap && FloorMap->TerrainData())
	{
		const FVector Feet = Ticks.empty() ? From - FVector(0.0, 0.0, Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight())
			: FVector(Ticks.back().x * 100.0, -Ticks.back().y * 100.0, Ticks.back().z * 100.0);
		TargetZ = float(FloorMap->GridStepGroundZ(Feet, FVector(At.X, At.Y, Feet.Z)) / 100.0);
		TargetZ = FloorMap->DrawnGroundAtEI(Target.x, Target.y, TargetZ);  // CL-226
		TargetZ = ei::marks::markSurface(TargetZ, FloorMap->WaterLevelAtEI(Target.x, Target.y));  // GH-248
	}
	Out.DotsMode = N.mode;
	Out.bCross = N.cross;
	Out.Ticks.Reset();
	for (const ei::Vec3& T : Ticks)
	{
		Out.Ticks.Add(FVector(T.x, T.y, T.z));
	}
	Out.Target = FVector(Target.x, Target.y, TargetZ);
	return true;
}
