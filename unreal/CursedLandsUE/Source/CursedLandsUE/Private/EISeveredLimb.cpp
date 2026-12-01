#include "EISeveredLimb.h"

#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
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
	// The box: the parts' world bounds, the actor at its centre.
	FBox Bounds(ForceInit);
	for (const UStaticMeshComponent* P : Parts)
	{
		Bounds += P->Bounds.GetBox();
	}
	if (!Bounds.IsValid)
	{
		Destroy();
		return;
	}
	SetActorLocation(Bounds.GetCenter());
	Box->SetBoxExtent(Bounds.GetExtent().ComponentMax(FVector(4.0f)));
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
