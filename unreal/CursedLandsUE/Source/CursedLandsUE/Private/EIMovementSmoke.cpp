#include "EIMovementSmoke.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIUnitMovement.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavigationInvokerComponent.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
UBoxComponent* MovementProbeFloor(UWorld* World, const FVector& Centre, bool bMoving = false)
{
	AActor* Actor = World->SpawnActor<AActor>();
	UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
	Box->SetMobility(EComponentMobility::Movable);
	Box->InitBoxExtent(FVector(400.0, 400.0, 50.0));
	Box->SetCollisionProfileName(TEXT("BlockAll"));
	Box->SetCanEverAffectNavigation(false);
	Actor->SetRootComponent(Box);
	Box->SetWorldLocation(Centre);
	Box->SetMobility(bMoving ? EComponentMobility::Movable : EComponentMobility::Static);
	Box->RegisterComponent();
	Actor->AddInstanceComponent(Box);
	return Box;
}
}

void UEIMovementProbeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	FParse::Value(FCommandLine::Get(), TEXT("EIMovementProbe="), Output);
	if (!Output.IsEmpty()) Results = MakeShared<FJsonObject>();
}

void UEIMovementProbeSubsystem::Finish(const FString& Error)
{
	bFinished = true;
	Results->SetStringField(TEXT("error"), Error);
	Results->SetNumberField(TEXT("phases"), Phase);
	if (const AEIUnit* Unit = Fixture.Get())
	{
		const UEIUnitMovement* Move = CastChecked<UEIUnitMovement>(Unit->GetCharacterMovement());
		Results->SetStringField(TEXT("fixture_position"), Unit->GetActorLocation().ToString());
		Results->SetNumberField(TEXT("fixture_movement_mode"), int32(Move->MovementMode));
		Results->SetNumberField(TEXT("fixture_movement_ticks"), double(Move->MovementTicks));
		Results->SetNumberField(TEXT("fixture_floor_queries"), double(Move->FloorQueries));
	}
	FString Json;
	FJsonSerializer::Serialize(Results.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Output), true);
	FFileHelper::SaveStringToFile(Json, *Output);
	if (Fixture.IsValid()) Fixture->Destroy();
	if (Ground.IsValid()) Ground->GetOwner()->Destroy();
	if (OtherGround.IsValid()) OtherGround->GetOwner()->Destroy();
	if (MovingGround.IsValid()) MovingGround->GetOwner()->Destroy();
	FPlatformMisc::RequestExit(false);
}

void UEIMovementProbeSubsystem::Tick(float DeltaSeconds)
{
	Age += DeltaSeconds;
	PhaseTime += DeltaSeconds;
	if (Age > 25.0f) { Finish(TEXT("movement probe timed out")); return; }
	if (Phase == 0)
	{
		const FVector Centre(1000000.0, -1000000.0, 50000.0);
		Ground = MovementProbeFloor(GetWorld(), Centre);
		OtherGround = MovementProbeFloor(GetWorld(), Centre + FVector(1500.0, 0.0, 200.0));
		MovingGround = MovementProbeFloor(GetWorld(), Centre + FVector(3000.0, 0.0, 400.0), true);
		const FTransform At(FRotator::ZeroRotator, Centre + FVector(0.0, 0.0, 145.0));
		AEIUnit* Unit = GetWorld()->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->SetActorTickEnabled(false);
		Unit->Figure->SetComponentTickEnabled(false);
		if (UNavigationInvokerComponent* Invoker = Unit->FindComponentByClass<UNavigationInvokerComponent>()) Invoker->UnregisterComponent();
		UEIUnitMovement* Move = CastChecked<UEIUnitMovement>(Unit->GetCharacterMovement());
		Move->bRunPhysicsWithNoController = true;
		Move->bUseRVOAvoidance = false;
		Unit->FinishSpawning(At);
		Fixture = Unit;
		++Phase; PhaseTime = 0;
		return;
	}
	AEIUnit* Unit = Fixture.Get();
	if (!Unit || !Ground.IsValid() || !OtherGround.IsValid() || (Phase < 11 && !MovingGround.IsValid())) { Finish(TEXT("movement fixture disappeared")); return; }
	UEIUnitMovement* Move = CastChecked<UEIUnitMovement>(Unit->GetCharacterMovement());
	switch (Phase)
	{
	case 1:
		if (PhaseTime < 1.0f || !Move->IsMovingOnGround()) break;
		Rest = Unit->GetActorLocation();
		BeforeQueries = Move->FloorQueries; BeforeTicks = Move->MovementTicks;
		Results->SetBoolField(TEXT("always_check_floor"), Move->bAlwaysCheckFloor);
		++Phase; PhaseTime = 0;
		break;
	case 2:
		if (PhaseTime < 2.0f || Move->MovementTicks - BeforeTicks < 20) break;
		Results->SetNumberField(TEXT("idle_frames"), double(Move->MovementTicks - BeforeTicks));
		Results->SetNumberField(TEXT("idle_floor_queries"), double(Move->FloorQueries - BeforeQueries));
		Results->SetNumberField(TEXT("idle_drift_cm"), FVector::Dist(Rest, Unit->GetActorLocation()));
		BeforeQueries = Move->FloorQueries; MoveStart = Unit->GetActorLocation();
		++Phase; PhaseTime = 0;
		break;
	case 3:
		Unit->AddMovementInput(FVector::ForwardVector);
		if (PhaseTime < 0.8f) break;
		Results->SetNumberField(TEXT("walk_cm"), FVector::Dist2D(MoveStart, Unit->GetActorLocation()));
		Results->SetNumberField(TEXT("walking_floor_queries"), double(Move->FloorQueries - BeforeQueries));
		Move->StopMovementImmediately();
		++Phase; PhaseTime = 0;
		break;
	case 4:
		if (PhaseTime < 0.25f) break;
		Rest = Unit->GetActorLocation(); BeforeQueries = Move->FloorQueries;
		Ground->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		++Phase; PhaseTime = 0;
		break;
	case 5:
		if (PhaseTime < 0.6f) break;
		Results->SetNumberField(TEXT("disabled_floor_drop_cm"), Rest.Z - Unit->GetActorLocation().Z);
		Results->SetBoolField(TEXT("disabled_floor_falling"), Move->IsFalling());
		Results->SetNumberField(TEXT("disabled_floor_queries"), double(Move->FloorQueries - BeforeQueries));
		Ground->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		// The same external teleport API used by map/script/test placement.
		Unit->SetActorLocation(OtherGround->GetComponentLocation() + FVector(0, 0, 220), false, nullptr, ETeleportType::TeleportPhysics);
		Move->SetMovementMode(MOVE_Walking);
		BeforeQueries = Move->FloorQueries;
		++Phase; PhaseTime = 0;
		break;
	case 6:
		if (PhaseTime < 1.0f) break;
		Results->SetNumberField(TEXT("teleport_feet_error_cm"), FMath::Abs(Unit->FeetLocation().Z - (OtherGround->GetComponentLocation().Z + 50)));
		Results->SetNumberField(TEXT("teleport_floor_queries"), double(Move->FloorQueries - BeforeQueries));
		// Resizing a stance must not leave the foot floating or inside its base.
		Unit->GetCapsuleComponent()->SetCapsuleHalfHeight(60.0f, true);
		++Phase; PhaseTime = 0;
		break;
	case 7:
		if (PhaseTime < 1.0f) break;
		Results->SetNumberField(TEXT("resized_feet_error_cm"), FMath::Abs(Unit->FeetLocation().Z - (OtherGround->GetComponentLocation().Z + 50)));
		Unit->SetActorLocation(MovingGround->GetComponentLocation() + FVector(0, 0, 120), false, nullptr, ETeleportType::TeleportPhysics);
		++Phase; PhaseTime = 0;
		break;
	case 8:
		if (PhaseTime < 1.0f) break;
		Results->SetNumberField(TEXT("moving_base_start_error_cm"), FMath::Abs(Unit->FeetLocation().Z - (MovingGround->GetComponentLocation().Z + 50)));
		Rest = Unit->GetActorLocation();
		BeforeQueries = Move->FloorQueries;
		++Phase; PhaseTime = 0;
		break;
	case 9:
		MovingGround->AddWorldOffset(FVector(0, 0, 80.0 * DeltaSeconds));
		if (PhaseTime < 1.0f) break;
		++Phase; PhaseTime = 0;
		break;
	case 10:
		if (PhaseTime < 0.25f) break;
		Results->SetNumberField(TEXT("moving_base_lift_cm"), Unit->GetActorLocation().Z - Rest.Z);
		Results->SetNumberField(TEXT("moving_base_feet_error_cm"), FMath::Abs(Unit->FeetLocation().Z - (MovingGround->GetComponentLocation().Z + 50)));
		Results->SetNumberField(TEXT("moving_base_floor_queries"), double(Move->FloorQueries - BeforeQueries));
		Rest = Unit->GetActorLocation();
		MovingGround->GetOwner()->Destroy(); MovingGround.Reset();
		++Phase; PhaseTime = 0;
		break;
	case 11:
		if (PhaseTime < 0.6f) break;
		Results->SetNumberField(TEXT("destroyed_floor_drop_cm"), Rest.Z - Unit->GetActorLocation().Z);
		Results->SetBoolField(TEXT("destroyed_floor_falling"), Move->IsFalling());
		++Phase;
		Finish();
		break;
	}
}
