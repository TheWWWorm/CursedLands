#include "EILever.h"

#include "EIAudioSubsystem.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIFormats_catacomb.h"
#include "EIFormats_proctri.h"
#include "EIFormats_progression.h"
#include "EIGameplaySettings.h"

#include "EIUnrealConvert.h"
#include "Engine/CollisionProfile.h"
#include "ProceduralMeshComponent.h"

namespace
{
// The object's number for the fade material, as the merged scenery's vertex colour bytes.
TArray<FColor> LeverFadeColors(int32 FadeId, int32 Count)
{
	TArray<FColor> Colors;
	if (FadeId >= 0)
	{
		const ei::Color C = ei::camerafade::objectColor(FadeId);
		Colors.Init(FColor(uint8(FMath::RoundToInt(C.r * 255.0f)), uint8(FMath::RoundToInt(C.g * 255.0f)), 0, 255), Count);
	}
	return Colors;
}

// AUD-0655577: the target collision of every part goes to the engine in one call, so a pose requests one collision
// cook. Each CreateMeshSection or ClearMeshSection runs UpdateCollision, which in a game world aborts the cooks
// still queued and starts another: a multipart gate asked for a cook per part, the earlier ones of partial geometry.
// The parts keep their own sections (their slots are the collision's material ids).
void SubmitShape(UProceduralMeshComponent& Shape, TArray<FProcMeshSection>& Sections)
{
	const int32 Last = Sections.Num() - 1;
	if (Last < 0) return;
	// The first pose makes the slots; that call cooks the parts' empty sections once.
	if (Shape.GetNumSections() <= Last) Shape.SetProcMeshSection(Last, FProcMeshSection());
	for (int32 K = 0; K < Last; ++K) *Shape.GetProcMeshSection(K) = MoveTemp(Sections[K]);
	Shape.SetProcMeshSection(Last, Sections[Last]);  // the bounds, the one cook and the render state
}

// A section as CreateMeshSection(..., bCreateCollision = true) makes it from already valid triangles.
FProcMeshSection ShapeSection(const TArray<FVector>& Vertices, const TArray<int32>& Triangles, const TArray<FVector>& Normals, const TArray<FVector2D>& UV)
{
	FProcMeshSection Section;
	Section.ProcVertexBuffer.SetNum(Vertices.Num());
	for (int32 I = 0; I < Vertices.Num(); ++I)
	{
		FProcMeshVertex& V = Section.ProcVertexBuffer[I];
		V.Position = Vertices[I];
		V.Normal = Normals[I];
		V.UV0 = UV[I];
		V.Color = FColor(255, 255, 255);
		Section.SectionLocalBox += V.Position;
	}
	Section.ProcIndexBuffer.Reserve(Triangles.Num());
	for (const int32 Index : Triangles) Section.ProcIndexBuffer.Add(uint32(Index));
	Section.bEnableCollision = true;
	return Section;
}
}

AEILever::AEILever()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;  // only while switching
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Visual = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Visual"));
	Visual->SetupAttachment(RootComponent);
	Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Visual->SetCanEverAffectNavigation(false);
	Visual->bUseAsyncCooking = true;
	Shape = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Shape"));
	Shape->SetupAttachment(RootComponent);
	Shape->SetVisibility(false);
	Shape->SetCastShadow(false);
	Shape->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Shape->bUseComplexAsSimpleCollision = true;
	Shape->bUseAsyncCooking = true;
	// The actor registers before Setup supplies geometry; admit navigation only
	// after the complete target mesh exists, never with initial empty bounds.
	Shape->SetCanEverAffectNavigation(false);
}

void AEILever::Setup(const ei::MobObject& Object, const FVector& OriginEI, std::vector<ei::LeverPart> InParts, const TArray<UMaterialInterface*>& Materials, float InSwitchTicks)
{
	Nid = int64(Object.nid);
	Template = UTF8_TO_TCHAR(Object.templ.c_str());
	ObjectName = UTF8_TO_TCHAR(Object.name.c_str());
	Rules.state = Object.leverState;
	Rules.states = FMath::Max(1, Object.leverStates);
	Rules.cycled = Object.leverCycled;
	if (!Object.leverScience.empty())
	{
		Rules.science = Object.leverScience;
	}
	bDoor = Object.leverDoor;
	SwitchTicks = InSwitchTicks;
	Parts = std::move(InParts);
	MapAt = ei::Vec3{float(OriginEI.X), float(OriginEI.Y), float(OriginEI.Z)};
	MapRotation = Object.rotation;
	SpotPhase = Object.complexion.z;
	SetActorLocationAndRotation(EIUnreal::PosD(MapAt), EIUnreal::Rot(Object.rotation));
	for (int32 K = 0; K < int32(Parts.size()); ++K)
	{
		UMaterialInterface* M = Materials.IsValidIndex(K) ? Materials[K] : nullptr;
		Visual->SetMaterial(K, M);
		if (!Plain) Plain = M;
	}
	// A fresh map shows the figure as placed: the original keeps the .mob
	// complexion until the first SetState.
	Pose(Object.complexion.x, Object.complexion.x);
}

TArray<FVector> AEILever::UseSpots(float UserRadiusM) const
{
	TArray<FVector> Out;
	for (const ei::Vec3& P : ei::play::leverUseSpots(Row, MapAt, MapRotation, SpotPhase, UserRadiusM))
		Out.Add(EIUnreal::PosD(P));
	return Out;
}

void AEILever::Pose(float VisualT, float ShapeT)
{
	T = VisualT;
	for (int32 Pass = ShapeT >= 0.0f ? 0 : 1; Pass < 2; ++Pass)
	{
		const bool bShape = Pass == 0;
		PoseParts(bShape ? ShapeT : VisualT, bShape);
	}
	if (ShapeT >= 0.0f)
	{
		CollisionMorph = ShapeT;
		if (AEIMapActor* Map = Cast<AEIMapActor>(GetOwner())) Map->SetQueryObjectMorph(Nid,ShapeT);
	}
	++Reposes;
}

void AEILever::PoseParts(float At, bool bShape)
{
	bool bShapeHasTriangles = false;
	TArray<FProcMeshSection> ShapeSections;
	if (bShape) ShapeSections.SetNum(int32(Parts.size()));
	for (int32 K = 0; K < int32(Parts.size()); ++K)
	{
		const ei::FigMesh M = ei::leverMeshAt(Parts[size_t(K)], At);
		// A part with no vertices has no render/collision/bounds contribution.
		// Clear stale geometry if a reused section became truly empty. Keep
		// nonempty vertex-only parts: their authored bounds still define use radius.
		if (M.positions.empty())
		{
			if (bShape) continue;  // its slot stays empty in the one submission
			UProceduralMeshComponent* C = Visual;
			const FProcMeshSection* Section = C->GetProcMeshSection(K);
			if (Section && !Section->ProcVertexBuffer.IsEmpty()) C->ClearMeshSection(K);
			continue;
		}
		TArray<FVector> Vertices;
		TArray<FVector> Normals;
		TArray<FVector2D> UV;
		Vertices.Reserve(int32(M.positions.size()));
		Normals.Reserve(int32(M.positions.size()));
		UV.Reserve(int32(M.positions.size()));
		for (size_t I = 0; I < M.positions.size(); ++I)
		{
			Vertices.Add(EIUnreal::PosD(M.positions[I]));
			Normals.Add(FVector(EIUnreal::Dir(M.normals[I])));
			UV.Add(FVector2D(M.uv[I].x, M.uv[I].y));
		}
		const FProcMeshSection* Existing = Visual->GetProcMeshSection(K);
		const bool bFirst = !Existing || Existing->ProcVertexBuffer.IsEmpty();
		TArray<int32> Triangles;
		if (bFirst || bShape)
		{
			Triangles.Reserve(int32(M.indices.size()));
			// Same winding, upper clamp and index-degenerate rejection as the
			// engine's CreateMeshSection, before its warning/collision/render work.
			ei::proctri::unrealIndices(M.positions.size(), M.indices, [&](int32_t A, int32_t B, int32_t C)
			{
				Triangles.Append({A, B, C});
			});
		}
		if (bShape)
		{
			ShapeSections[K] = ShapeSection(Vertices, Triangles, Normals, UV);
			bShapeHasTriangles |= Triangles.Num() >= 3;
		}
		else if (bFirst)
		{
			Visual->CreateMeshSection(K, Vertices, Triangles, Normals, UV, LeverFadeColors(FadeId, Vertices.Num()), TArray<FProcMeshTangent>(), false);
		}
		else
		{
			Visual->UpdateMeshSection(K, Vertices, Normals, UV, LeverFadeColors(FadeId, Vertices.Num()), TArray<FProcMeshTangent>());
		}
	}
	if (bShape)
	{
		SubmitShape(*Shape, ShapeSections);
		Shape->SetCanEverAffectNavigation(bShapeHasTriangles);
	}
}

bool AEILever::FadeBox(ei::camerafade::Box& Out) const
{
	bool bAny = false;
	const FTransform World = GetActorTransform();
	const auto Add = [&](const ei::FigMesh& M)
	{
		for (const ei::Vec3& P : M.positions)
		{
			const FVector At = World.TransformPosition(EIUnreal::PosD(P));
			const ei::Vec3 E{float(At.X) / 100.0f, -float(At.Y) / 100.0f, float(At.Z) / 100.0f};
			Out.low = bAny ? ei::Vec3{FMath::Min(Out.low.x, E.x), FMath::Min(Out.low.y, E.y), FMath::Min(Out.low.z, E.z)} : E;
			Out.high = bAny ? ei::Vec3{FMath::Max(Out.high.x, E.x), FMath::Max(Out.high.y, E.y), FMath::Max(Out.high.z, E.z)} : E;
			bAny = true;
		}
	};
	for (const ei::LeverPart& Part : Parts)
	{
		Add(Part.at0);
		Add(Part.at1);
	}
	return bAny;
}

bool AEILever::FadeHides(const ei::Vec3& SegFrom, const ei::Vec3& SegTo) const
{
	const FTransform World = GetActorTransform();
	const auto Local = [&](const ei::Vec3& E)
	{
		const FVector P = World.InverseTransformPosition(FVector(E.x * 100.0, -E.y * 100.0, E.z * 100.0));
		return ei::Vec3{float(P.X), float(P.Y), float(P.Z)};
	};
	const ei::Vec3 A = Local(SegFrom), B = Local(SegTo);
	for (int32 K = 0; K < Visual->GetNumSections(); ++K)
	{
		const FProcMeshSection* Section = Visual->GetProcMeshSection(K);
		if (!Section) continue;
		const auto At = [&](uint32 I)
		{
			const FVector P = Section->ProcVertexBuffer[int32(I)].Position;
			return ei::Vec3{float(P.X), float(P.Y), float(P.Z)};
		};
		for (int32 I = 0; I + 2 < Section->ProcIndexBuffer.Num(); I += 3)
		{
			if (ei::camerafade::segmentHitsTriangle(A, B, At(Section->ProcIndexBuffer[I]), At(Section->ProcIndexBuffer[I + 1]), At(Section->ProcIndexBuffer[I + 2])))
			{
				return true;
			}
		}
	}
	return false;
}

void AEILever::WearMaterial(UMaterialInterface* Material)
{
	for (int32 K = 0; K < int32(Parts.size()); ++K)
	{
		Visual->SetMaterial(K, Material);
	}
}

float AEILever::UseRadius() const
{
	return float(FVector2D(Visual->Bounds.BoxExtent.X, Visual->Bounds.BoxExtent.Y).Size());
}

float AEILever::SetState(int32 NewState, float InTicks)
{
	ei::play::leverSetState(Rules, NewState);
	Ticks = ei::play::leverSwitchTicks(InTicks, SwitchTicks);
	const float NewTarget = ei::play::leverTarget(Rules);
	const bool bFast = ei::progression::fastDrop(UEIGameplaySettings::MechanismMotionNow(), Rules.states, EIUnreal::Utf8(Template));
	if (bFast)
	{
		Ticks = ei::progression::fastDropTime(Ticks);
		// Repeated requests for the same endpoint do not restart a pending drop.
		if (bFastMoving && FMath::IsNearlyEqual(Target, NewTarget))
		{
			return Ticks;
		}
	}
	const float PreviousTarget = Target;
	Target = NewTarget;
	bFastMoving = false;
	++Switches;
	// PAR-6014aec: the original's SetState (ei-rebuild objects/lever.cpp:247-262) makes a timed switch from the previous
	// target to the new one and an instant one from the new position to itself; the sound plays only when from != to
	// (ReadNetState :155-162). An instant switch, or one to the target it already has, is silent (Godot's
	// LeverSystem._sound clanked at every animated call). A guest replays this count (EICoopGuestClient).
	if (Ticks > 0.0f && !FMath::IsNearlyEqual(PreviousTarget, Target))
	{
		PlaySwitchSound();
	}
	// The navigation footprint takes the target state at once; the drawn figure follows.
	if (Ticks > 0.0f && !FMath::IsNearlyEqual(T, Target))
	{
		From = T;
		Elapsed = 0.0f;
		if (bFast)
		{
			// Raising revokes the lowered deck at once; a lowering opens only at its end.
			bFastMoving = true;
			FastTotal = ei::progression::fastDropTotal(Ticks);
			Pose(T, ei::progression::fastDropPhysical(T, Target, FastTotal));
		}
		else
		{
			Pose(ei::play::leverMorphT(From, Target, Ticks, 0.0f), Target);
		}
		SetActorTickEnabled(true);
	}
	else
	{
		Elapsed = -1.0f;
		Pose(Target, Target);
		SetActorTickEnabled(false);
	}
	return Ticks;
}

void AEILever::SetOutline(int32 Stencil)
{
	Stencil = FMath::Clamp(Stencil, 0, 255);
	if (!Visual || (Stencil == 0 && OutlineStencil == 0)) return;
	OutlineStencil = uint8(Stencil);
	if (Visual->bRenderCustomDepth != (Stencil > 0)) Visual->SetRenderCustomDepth(Stencil > 0);
	if (Stencil > 0 && Visual->CustomDepthStencilValue != Stencil) Visual->SetCustomDepthStencilValue(Stencil);
}

bool AEILever::VisualOutlined(int32 Stencil) const
{
	return Visual && Visual->bRenderCustomDepth && Visual->CustomDepthStencilValue == Stencil;
}

bool AEILever::IsUsable() const
{
 const auto Script=UEIScriptSubsystem::Get(this);
 const bool Recall=Script && Script->IsCatacombRecallSwitch(this);
 return ei::catacomb::recallUsable(Rules,Recall,Recall && Script->CatacombRecallAvailable(this));
}
void AEILever::ConsumeUse()
{
 auto Script=UEIScriptSubsystem::Get(this);
 const bool Recall=Script && Script->IsCatacombRecallSwitch(this);
 ei::catacomb::consumeUse(Rules,Recall);
 if(Recall)Script->RecallCatacombLift(this);
}

void AEILever::SaveMotion(FEISavedLever& Out) const
{
	if (!IsMoving())
	{
		return;
	}
	Out.MotionKind = bFastMoving ? FEISavedLever::FastMotion : FEISavedLever::OrdinaryMotion;
	Out.MotionFrom = From;
	Out.MotionTarget = Target;
	Out.MotionTicks = Ticks;
	Out.MotionElapsed = Elapsed;
	Out.MotionPhysical = CollisionMorph;
	Out.MotionFastTotal = bFastMoving ? FastTotal : 0;
}

void AEILever::PlaySwitchSound()
{
	if (SwitchSound.IsEmpty()) return;
	++SwitchSounds;
	++SwitchSoundsPlayed;
	UEIAudioSubsystem::At(this, SwitchSound, GetActorLocation());
}

void AEILever::Capture(FEISavedLever& Out) const
{
	Out.Nid = Nid;
	Out.SwitchSounds = SwitchSounds;
	Out.State = State();
	Out.T = FigureT();
	SaveMotion(Out);
	Out.bEnabled = Rules.enabled;
	Out.Science = TArray<int32>(Rules.science.data(), int32(Rules.science.size()));
}

void AEILever::Apply(const FEISavedLever& Saved, bool bRestoreMotion)
{
	// A repeated pose can change permission or the lock without restarting a moving lever.
	if (bRestoreMotion) Restore(Saved);
	else Rules.enabled = Saved.bEnabled;
	// LeverSystem.restore_science rejects the entire change for an invalid four-bit mask.
	if (Saved.Science.Num() == 3 && Saved.Science[0] >= 0 && Saved.Science[0] <= 15)
	{
		Rules.science.assign(Saved.Science.GetData(), Saved.Science.GetData() + 3);
	}
}

void AEILever::Restore(const FEISavedLever& Saved)
{
	Rules.state = FMath::Clamp(Saved.State, 0, FMath::Max(1, Rules.states) - 1);
	// AUD-5b3fb82: a legacy Godot row did not record whether use reached its end (levers.gd restore_row).
	const bool bEnabled = Saved.bLegacyUse
		? ei::play::leverLegacyEnabled(Rules, Saved.bEnabled, UEIScriptSubsystem::IsCatacombRecallShape(this)) : Saved.bEnabled;
	const float Endpoint = ei::play::leverTarget(Rules);
	const bool bFast = Saved.MotionKind == FEISavedLever::FastMotion;
	const bool bOrdinary = Saved.MotionKind == FEISavedLever::OrdinaryMotion;
	const float EndTick = bFast ? float(Saved.MotionFastTotal) : Saved.MotionTicks + 1.0f;
	const bool bFastShape = Rules.states == 2 && Template == TEXT("stbr9")
		&& Saved.MotionFastTotal > 0 && Saved.MotionFastTotal <= ei::progression::FastDropTicks
		&& FMath::IsFinite(Saved.MotionPhysical) && Saved.MotionPhysical >= 0.0f && Saved.MotionPhysical <= 1.0f
		&& (Endpoint > 0.0f || Saved.MotionPhysical > 0.0f);
	if (!(bOrdinary || (bFast && bFastShape)) || !FMath::IsFinite(Saved.T)
		|| !FMath::IsFinite(Saved.MotionFrom) || !FMath::IsFinite(Saved.MotionTicks)
		|| (bOrdinary && Saved.MotionTicks <= 0.0f)
		|| !FMath::IsFinite(Saved.MotionElapsed) || Saved.MotionElapsed < 0.0f || Saved.MotionElapsed >= EndTick
		|| !FMath::IsNearlyEqual(Saved.MotionTarget, Endpoint))
	{
		Restore(Saved.State, FMath::IsFinite(Saved.T) ? Saved.T : Endpoint, bEnabled);
		return;
	}

	Rules.enabled = bEnabled;
	From = Saved.MotionFrom;
	Target = Endpoint;
	Ticks = Saved.MotionTicks;
	Elapsed = Saved.MotionElapsed;
	bFastMoving = bFast;
	FastTotal = bFast ? Saved.MotionFastTotal : 0;
	// Restore the actual physical pose before units are placed or resume orders.
	Pose(Saved.T, bFast ? Saved.MotionPhysical : Target);
	SetActorTickEnabled(true);
}

void AEILever::Restore(int32 NewState, float InT, bool bEnabled)
{
	Rules.state = FMath::Clamp(NewState, 0, FMath::Max(1, Rules.states) - 1);
	Rules.enabled = bEnabled;
	Elapsed = -1.0f;
	bFastMoving = false;
	SetActorTickEnabled(false);
	Pose(InT, InT);
}

void AEILever::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Elapsed < 0.0f)
	{
		SetActorTickEnabled(false);
		return;
	}
	Elapsed += DeltaSeconds / ei::play::LogicTick;
	if (bFastMoving)
	{
		// LeverSystem.tick: elapsed / total; the footprint takes the target at the end.
		if (Elapsed >= float(FastTotal))
		{
			Elapsed = -1.0f;
			bFastMoving = false;
			Pose(Target, Target);
			SetActorTickEnabled(false);
			return;
		}
		Pose(FMath::Lerp(From, Target, Elapsed / float(FastTotal)));
		return;
	}
	if (Elapsed >= Ticks + 1.0f)
	{
		Elapsed = -1.0f;
		Pose(Target);
		SetActorTickEnabled(false);
		return;
	}
	Pose(ei::play::leverMorphT(From, Target, Ticks, Elapsed));
}

void AEILever::EndPlay(const EEndPlayReason::Type Reason)
{
	if (AEIMapActor* Map = Cast<AEIMapActor>(GetOwner()); IsValid(Map) && Map->FindLever(Nid) == this) Map->RemoveQueryObject(Nid);
	Super::EndPlay(Reason);
}
