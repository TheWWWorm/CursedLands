// Field of vision (game/vision_fog.gd VisionFog, the original case 0x17): the
// half-metre samples the spell's target observes, using the caster's visibility
// and detection as the reference, cut by the terrain, drawn as a translucent
// ground overlay and redrawn every 0.3 s. It ends at duration + 3 ticks, or when
// the target dies or the caster's body is gone; a new cast replaces the old one.
#include "EISpells.h"

#include "EIFormats_progression.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "ProceduralMeshComponent.h"
#include "EICoopBroadcast.h"
#include "EICoopSessionSubsystem.h"

void UEISpellSubsystem::EndVisionFog(int64 Seat)
{
	FVisionFogState* Fog = VisionFogs.Find(Seat);
	if (!Fog)
	{
		return;
	}
	if (AActor* Old = Fog->Actor.Get())
	{
		Old->Destroy();
	}
	if (Fog->GuestOwner > 0)
	{
		EICoopBroadcast::VisionFog(this, Fog->GuestOwner, false, nullptr, FVector::ZeroVector);
	}
	VisionFogs.Remove(Seat);
	if (Seat == 0)
	{
		VisionFogCells = 0;
	}
	++VisionFogsEnded;
}

void UEISpellSubsystem::StartVisionFog(AEIUnit* Caster, AEIUnit* Target, float Seconds)
{
	// game.gd's effect recipient: a guest's cast is shown on that guest's screen, not the host's (AUD-bba1c6f).
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	const int64 GuestOwner = Session && Caster ? Session->GuestOwnerOf(Caster) : -1;
	StartVisionFogFor(GuestOwner > 0 ? GuestOwner : 0, Caster, Target, Seconds);
}

void UEISpellSubsystem::StartVisionFogFor(int64 Seat, AEIUnit* Caster, AEIUnit* Target, float Seconds)
{
	// PAR-1f034e1: a new cast replaces its own player's overlay only; another player's stays.
	EndVisionFog(Seat);
	FVisionFogState Fog;
	Fog.Target = Target;
	Fog.Caster = Caster;
	Fog.GuestOwner = Seat > 0 ? Seat : -1;
	Fog.Until = FMath::Max(Seconds, 0.0f) + float(ei::progression::VisionFogExtraTicks) * ei::play::LogicTick;
	Fog.bOn = true;
	if (Seat <= 0)
	{
		// The host draws its own on its map; a guest draws its own from the parameters the tick sends.
		UWorld* World = GetWorld();
		AActor* Actor = nullptr;
		UProceduralMeshComponent* Mesh = World ? SpawnVisionMesh(*World, nullptr, Actor) : nullptr;
		if (!Mesh)
		{
			return;
		}
		Fog.Actor = Actor;
		Fog.Mesh = Mesh;
	}
	VisionFogs.Add(Seat, Fog);
	++VisionFogsStarted;
	TickVisionFog(Seat, 0.0f);
}

UProceduralMeshComponent* UEISpellSubsystem::SpawnVisionMesh(UWorld& World, AActor* Owner, AActor*& OutActor)
{
	FActorSpawnParameters Params;
	Params.Owner = Owner;
	OutActor = World.SpawnActor<AActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (!OutActor)
	{
		return nullptr;
	}
	UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(OutActor);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->SetCastShadow(false);
	OutActor->Tags.Add(TEXT("EIVisionFog"));
	OutActor->SetRootComponent(Mesh);
	Mesh->RegisterComponent();
	// The marker's material: unshaded, two-sided, the vertex colour and alpha.
	if (UMaterialInterface* M = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EISelection.M_EISelection")))
	{
		Mesh->SetMaterial(0, M);
	}
	return Mesh;
}

void UEISpellSubsystem::VisionFogTick(float DeltaTime)
{
	TArray<int64> Seats;
	VisionFogs.GetKeys(Seats);
	for (const int64 Seat : Seats)
	{
		TickVisionFog(Seat, DeltaTime);
	}
}

void UEISpellSubsystem::TickVisionFog(int64 Seat, float DeltaTime)
{
	FVisionFogState* Fog = VisionFogs.Find(Seat);
	if (!Fog)
	{
		return;
	}
	FVisionFogState& VisionFog = *Fog;
	VisionFog.Elapsed += DeltaTime;
	AEIUnit* T = VisionFog.Target.Get();
	AEIUnit* C = VisionFog.Caster.Get();
	UProceduralMeshComponent* Mesh = VisionFog.Mesh.Get();
	if (VisionFog.Elapsed >= VisionFog.Until || !T || !T->IsAlive() || !C || (!Mesh && VisionFog.GuestOwner <= 0))
	{
		EndVisionFog(Seat);
		return;
	}
	if (VisionFog.Elapsed < VisionFog.Next)
	{
		return;
	}
	VisionFog.Next = VisionFog.Elapsed + ei::progression::VisionFogRedraw;
	const AEIMapActor* Map = AEIMapActor::Find(this);
	if (!Map)
	{
		return;
	}
	const FVector2D Size = Map->SizeEI();
	const FVector At = T->GetActorLocation();
	const FVector Forward = T->GetActorForwardVector();
	// vision_fog.gd: the caster's posed eye above where it stands, world._stand_z (its floor; AUD-b7e8e20: the land
	// under it, so a caster on a deck gave an eye far above the ground).
	const UEIGridNav* Nav = UEIGridNav::Get(this);
	const double ReferenceGround = Nav && Nav->AppliesTo(C) ? Nav->StandZ(C->LogicLocation()) : C->FeetLocation().Z;
	ei::progression::VisionParams V;
	V.x = float(At.X / 100.0);
	V.y = float(-At.Y / 100.0);
	V.forwardX = float(Forward.X);
	V.forwardY = float(-Forward.Y);
	V.sight = C->VisFactor() * T->SightFactor() * C->SightDetect() * T->SightCm() / 100.0f;
	V.visionArcDegrees = T->Stats.VisionArc;
	V.lifeSense = T->LifeSense() * C->LifeDetect();
	V.peripheral = T->Stats.Peripheral / 100.0f;
	V.height = float((C->GetPawnViewLocation().Z - ReferenceGround) / 100.0);
	V.gridX = int32(Size.X * 2.0);
	V.gridY = int32(Size.Y * 2.0);
	const FVector Eye = T->GetPawnViewLocation();
	if (VisionFog.GuestOwner > 0)
	{
		// The guest draws it on its map from the same parameters.
		if (EICoopBroadcast::VisionFog(this, VisionFog.GuestOwner, true, &V, Eye))
		{
			++VisionFogsSent;
		}
		return;
	}
	VisionFogCells = DrawVisionCells(*Mesh, V, Eye, *Map);
	VisionFogPeakCells = FMath::Max(VisionFogPeakCells, VisionFogCells);
}

int32 UEISpellSubsystem::DrawVisionCells(UProceduralMeshComponent& Mesh, const ei::progression::VisionParams& V, const FVector& Eye, const AEIMapActor& InMap)
{
	const AEIMapActor* Map = &InMap;
	const std::vector<std::pair<float, float>> Cells = ei::progression::visionCells(V, [Map, &Eye](float X, float Y, float Height)
	{
		// _paint: the ray ends over the navigation height layer (nav._hq, authored floors included).
		const double Z = (Map->QuantizedHeightAtEI(X, Y) + double(Height)) * 100.0;
		return Map->SightRay(Eye, FVector(double(X) * 100.0, -double(Y) * 100.0, Z));
	});
	TArray<FVector> Vertices;
	TArray<int32> Indices;
	Vertices.Reserve(int32(Cells.size()) * 4);
	Indices.Reserve(int32(Cells.size()) * 6);
	const double Half = double(ei::progression::VisionCell) * 0.92 * 0.5 * 100.0;
	for (const std::pair<float, float>& Cell : Cells)
	{
		const double X = double(Cell.first) * 100.0, Y = -double(Cell.second) * 100.0;
		// world.ground_at: over a floor where one lies (AUD-b7e8e20: the land below it).
		const double Z = double(Map->StandableHeightAtEI(Cell.first, Cell.second)) * 100.0 + 8.0;
		const int32 Base = Vertices.Num();
		Vertices.Add(FVector(X - Half, Y - Half, Z));
		Vertices.Add(FVector(X + Half, Y - Half, Z));
		Vertices.Add(FVector(X + Half, Y + Half, Z));
		Vertices.Add(FVector(X - Half, Y + Half, Z));
		Indices.Append({Base, Base + 2, Base + 1, Base, Base + 3, Base + 2});
	}
	TArray<FVector> Normals;
	Normals.Init(FVector::UpVector, Vertices.Num());
	TArray<FVector2D> UV;
	UV.Init(FVector2D::ZeroVector, Vertices.Num());
	TArray<FLinearColor> Colours;
	Colours.Init(FLinearColor(0.45f, 0.75f, 1.0f, 0.28f), Vertices.Num());
	Mesh.CreateMeshSection_LinearColor(0, Vertices, Indices, Normals, UV, Colours, TArray<FProcMeshTangent>(), false);
	return int32(Cells.size());
}
