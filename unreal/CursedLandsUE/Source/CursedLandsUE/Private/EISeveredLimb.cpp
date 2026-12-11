#include "EISeveredLimb.h"

#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EIFormats.h"

int32 AEISeveredLimb::Thrown = 0;

AEISeveredLimb::AEISeveredLimb()
{
	PrimaryActorTick.bCanEverTick = true;
	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Box"));
	RootComponent = Box;
	Box->SetCollisionProfileName(UCollisionProfile::PhysicsActor_ProfileName);
	Box->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	// severed_limb.gd has no query body: the camera and the sight traces pass through (AUD-8b8867d).
	Box->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
	Box->SetCanEverAffectNavigation(false);
	Box->SetLinearDamping(0.1f);
	Box->SetAngularDamping(0.5f);
}

void AEISeveredLimb::Launch(const TArray<UStaticMeshComponent*>& Parts, const FVector& Velocity, float Spin)
{
	// The body: one box per part, the part's own mesh box oriented with it; the first is the root and the others weld to
	// it when it simulates. One box along the world axes round the parts' bounds rested a turned, tilted or bent limb on
	// its empty corners, the limb floating above the ground (AUD-a80d06d; Godot tests the meshes' own support points).
	struct FPartBox { FVector Centre; FQuat Turn; FVector Extent; };
	TArray<FPartBox> Boxes;
	for (const UStaticMeshComponent* P : Parts)
	{
		const UStaticMesh* Mesh = P ? P->GetStaticMesh() : nullptr;
		const FBox Local = Mesh ? Mesh->GetBoundingBox() : FBox(ForceInit);
		if (!Local.IsValid) continue;
		const FTransform& T = P->GetComponentTransform();
		Boxes.Add({T.TransformPosition(Local.GetCenter()), T.GetRotation(), (Local.GetExtent() * T.GetScale3D().GetAbs()).ComponentMax(FVector(4.0f))});
	}
	if (Boxes.IsEmpty())
	{
		Destroy();
		return;
	}
	SetActorLocationAndRotation(Boxes[0].Centre, Boxes[0].Turn);
	Box->SetBoxExtent(Boxes[0].Extent);
	for (int32 I = 1; I < Boxes.Num(); ++I)
	{
		UBoxComponent* Part = NewObject<UBoxComponent>(this);
		Part->SetCollisionProfileName(UCollisionProfile::PhysicsActor_ProfileName);
		Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
		Part->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
		Part->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
		Part->SetCanEverAffectNavigation(false);
		Part->SetBoxExtent(Boxes[I].Extent);
		Part->SetupAttachment(Box);
		Part->RegisterComponent();
		Part->SetWorldLocationAndRotation(Boxes[I].Centre, Boxes[I].Turn);
	}
	for (const UStaticMeshComponent* P : Parts)
	{
		UStaticMeshComponent* Copy = NewObject<UStaticMeshComponent>(this);
		Copy->SetStaticMesh(P->GetStaticMesh());
		for (int32 M = 0; M < P->GetNumMaterials(); ++M)
		{
			Copy->SetMaterial(M, P->GetMaterial(M));
		}
		Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Copy->SetupAttachment(Box);
		Copy->RegisterComponent();
		Copy->SetWorldTransform(P->GetComponentTransform());
	}
	Box->SetSimulatePhysics(true);
	Box->SetPhysicsLinearVelocity(Velocity);
	Box->SetPhysicsAngularVelocityInRadians(FVector(FMath::FRandRange(-1.0f, 1.0f), FMath::FRandRange(-1.0f, 1.0f), FMath::FRandRange(-1.0f, 1.0f)).GetSafeNormal() * Spin);
	++Thrown;
}

void AEISeveredLimb::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;
	// The flight takes a few seconds; then it rests and sinks away.
	if (!bSinking && Age > 3.0f + ei::play::LimbRestSeconds)
	{
		bSinking = true;
		Box->SetSimulatePhysics(false);
		Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		SinkFrom = Age;
	}
	if (bSinking)
	{
		// AUD-17b5828: the depth follows the sink's clamped progress (severed_limb.gd's interpolation): nothing on the
		// tick it starts, exactly LimbSinkDepth at its end (a full frame's step each tick overshot, 40 cm for 35).
		const float Was = FMath::Clamp((Age - DeltaSeconds - SinkFrom) / ei::play::LimbSinkSeconds, 0.0f, 1.0f);
		const float T = FMath::Clamp((Age - SinkFrom) / ei::play::LimbSinkSeconds, 0.0f, 1.0f);
		AddActorWorldOffset(FVector(0, 0, -ei::play::LimbSinkDepth * 100.0f * (T - Was)));
		if (T >= 1.0f)
		{
			Destroy();
		}
	}
}
