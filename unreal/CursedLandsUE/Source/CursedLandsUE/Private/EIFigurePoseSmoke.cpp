#include "EIFigurePoseSmoke.h"

#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavigationInvokerComponent.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
// Deliberately bypass geometry accessors: observe actual scene transforms before
// any gameplay query can request the current hidden pose.
TArray<FTransform> RawPose(UEIFigureComponent* Figure)
{
	TArray<USceneComponent*> Children;
	Figure->GetChildrenComponents(true, Children);
	TArray<FTransform> Out;
	for (USceneComponent* C : Children) if (Cast<UStaticMeshComponent>(C)) Out.Add(C->GetComponentTransform());
	return Out;
}

double PoseError(const TArray<FTransform>& A, const TArray<FTransform>& B)
{
	if (A.Num() != B.Num() || A.IsEmpty()) return 1e9;
	double Error = 0;
	for (int32 I = 0; I < A.Num(); ++I)
	{
		for (const FVector& Point : {FVector::ZeroVector, FVector(100,0,0), FVector(0,100,0), FVector(0,0,100)})
			Error = FMath::Max(Error, FVector::Dist(A[I].TransformPosition(Point), B[I].TransformPosition(Point)));
	}
	return Error;
}
}

void UEIFigurePoseProbeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	FParse::Value(FCommandLine::Get(), TEXT("EIFigurePoseProbe="), Output);
    FString HierarchyOutput;
    if (FParse::Value(FCommandLine::Get(),TEXT("EIFigureHierarchyProbe="),HierarchyOutput))
    { Output=HierarchyOutput; bHierarchyProbe=true; }
}

void UEIFigurePoseProbeSubsystem::Tick(float DeltaSeconds)
{
    if (bHierarchyProbe) { TickHierarchy(DeltaSeconds); return; }
	Age += DeltaSeconds;
	AEIUnit* Hero = AEIPlayGameMode::MainHero(this);
	if (!Hero && Age < 15.0f) return;
	bFinished = true;
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	FString Error;
	TArray<AEIUnit*> Fixtures;
	if (!Hero || !Hero->Figure) Error = TEXT("no reference hero");
	for (int I = 0; I < 2 && Error.IsEmpty(); ++I)
	{
		const FTransform At(FRotator::ZeroRotator, FVector(1000000, -1000000, 50000));
		AEIUnit* U = GetWorld()->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->SetActorTickEnabled(false);
		U->Figure->SetComponentTickEnabled(false);
		U->GetCharacterMovement()->SetComponentTickEnabled(false);
		if (UNavigationInvokerComponent* N = U->FindComponentByClass<UNavigationInvokerComponent>()) N->UnregisterComponent();
		U->FinishSpawning(At);
		Fixtures.Add(U);
		if (!U->SetupGear(Hero->SpawnRecord)) Error = TEXT("figure setup failed");
		U->SetActorEnableCollision(false);
	}
	if (Error.IsEmpty())
	{
		AEIUnit* Hidden = Fixtures[0];
		UEIFigureComponent* H = Hidden->Figure;
		UEIFigureComponent* E = Fixtures[1]->Figure;
		const FString Walk = H->FindClip({TEXT("cwalk"), TEXT("cwalk01")});
		const FString Idle = H->FindClip({TEXT("cidle"), TEXT("cidle01")});
		if (Walk.IsEmpty() || Idle.IsEmpty() || H->PartNames().IsEmpty()) Error = TEXT("required original clips/parts absent");
		else
		{
			Hidden->SetActorHiddenInGame(true);
			H->Play(Walk, 1.25f, 0, true); E->Play(Walk, 1.25f, 0, true);
			const auto Start = RawPose(H);
			auto Advance = [&](float Dt) { H->TickComponent(Dt, LEVELTICK_All, nullptr); E->TickComponent(Dt, LEVELTICK_All, nullptr); };
			for (int I = 0; I < 47; ++I) Advance(1.0f / 60.0f);
			Result->SetNumberField(TEXT("hidden_scene_drift"), PoseError(Start, RawPose(H)));
			Result->SetNumberField(TEXT("eager_scene_motion"), PoseError(Start, RawPose(E)));
			Result->SetNumberField(TEXT("clock_advance"), H->ClipTime());
			Result->SetNumberField(TEXT("clock_error"), FMath::Abs(H->ClipTime() - E->ClipTime()));
			const auto BeforeReadOnly = RawPose(H);
			FBox Rendered; bool bHead = false; float Height = 0;
			H->RenderedHeadBounds(Rendered, bHead, Height);
			Result->SetNumberField(TEXT("read_only_scene_error"), PoseError(BeforeReadOnly, RawPose(H)));
			double QueryError = 0;
			bool bAllQueries = true;
			int32 Checks = 0;
			auto Observe = [&](const TCHAR* Phase) {
				const double CurrentError = PoseError(RawPose(H), RawPose(E));
				Result->SetNumberField(FString(TEXT("pose_error_")) + Phase, CurrentError);
				QueryError = FMath::Max(QueryError, CurrentError); ++Checks;
			};
			const FString Part = H->PartNames().Contains(TEXT("hd")) ? TEXT("hd") : H->PartNames()[0];
			FVector A, B; float RadiusA = 0, RadiusB = 0;
			bAllQueries &= H->PartPoint(Part, A, RadiusA); bAllQueries &= E->PartPoint(Part, B, RadiusB);
			QueryError = FMath::Max(QueryError, FVector::Dist(A, B) + FMath::Abs(RadiusA - RadiusB)); Observe(TEXT("point"));
			Advance(.031f);
			bAllQueries &= H->PartBoxPoint(Part, FVector(0, -1, 1), A); bAllQueries &= E->PartBoxPoint(Part, FVector(0, -1, 1), B);
			QueryError = FMath::Max(QueryError, FVector::Dist(A, B)); Observe(TEXT("box_point"));
			Advance(.043f);
			bAllQueries &= H->FigureCentre(A); bAllQueries &= E->FigureCentre(B);
			QueryError = FMath::Max(QueryError, FVector::Dist(A, B)); Observe(TEXT("centre"));
			Advance(.037f);
			FBox BoxA, BoxB; bAllQueries &= H->PartBounds(Part, BoxA); bAllQueries &= E->PartBounds(Part, BoxB);
			QueryError = FMath::Max(QueryError, FVector::Dist(BoxA.Min, BoxB.Min) + FVector::Dist(BoxA.Max, BoxB.Max)); Observe(TEXT("bounds"));
			Advance(.029f);
			std::vector<ei::Vec3> VertA, VertB; FVector2D ForwardA, ForwardB; float BottomA = 0, BottomB = 0;
			bAllQueries &= H->PartVertices(Part, VertA, ForwardA, BottomA); bAllQueries &= E->PartVertices(Part, VertB, ForwardB, BottomB);
			if (VertA.empty() || VertA.size() != VertB.size()) Error = TEXT("vertex query missing");
			else for (size_t I = 0; I < VertA.size(); ++I)
				QueryError = FMath::Max(QueryError, double(FMath::Abs(VertA[I].x-VertB[I].x) + FMath::Abs(VertA[I].y-VertB[I].y) + FMath::Abs(VertA[I].z-VertB[I].z)) * 100.0);
			Observe(TEXT("vertices"));
			Advance(.033f); H->Parts(); E->Parts(); Observe(TEXT("parts"));
			H->Play(Idle, .75f, .4f, true); E->Play(Idle, .75f, .4f, true);
			Advance(.1f); H->PartPoint(Part, A, RadiusA); E->PartPoint(Part, B, RadiusB); Observe(TEXT("blend"));
			Advance(.07f);
			Hidden->SetActorHiddenInGame(false);
			Result->SetNumberField(TEXT("reveal_error"), PoseError(RawPose(H), RawPose(E)));
			Advance(.03f);
			Result->SetNumberField(TEXT("visible_tick_error"), PoseError(RawPose(H), RawPose(E)));
			Hidden->SetActorHiddenInGame(true);
			H->Resume(Walk, 1.1f, .123f); E->Resume(Walk, 1.1f, .123f);
			Advance(.04f); H->SetSevered(1, false); E->SetSevered(1, false); Observe(TEXT("severed"));
			// Pick one authored action variant, then compare that identical clip.
			// Two independent random ADB picks can legitimately choose different deaths.
			Fixtures[0]->PlayAction(TEXT("death")); E->Play(H->CurrentClip(), 1, .1f, true);
			if (H->CurrentClip().IsEmpty() || H->ClipLength() <= 0) Error = TEXT("death clip missing");
			Advance(H->ClipLength() + .5f);
			Result->SetBoolField(TEXT("one_shot_finished"), H->IsFinished() && E->IsFinished());
			H->HoldEnd(); E->HoldEnd(); Observe(TEXT("hold_end"));
			Result->SetNumberField(TEXT("query_checks"), Checks);
			Result->SetBoolField(TEXT("all_geometry_queries_succeeded"), bAllQueries);
			Result->SetNumberField(TEXT("query_error"), QueryError);
		}
	}
	for (AEIUnit* U : Fixtures) U->Destroy();
	Result->SetStringField(TEXT("error"), Error);
	FString Json; FJsonSerializer::Serialize(Result, TJsonWriterFactory<>::Create(&Json));
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Output), true);
	FFileHelper::SaveStringToFile(Json, *Output);
	FPlatformMisc::RequestExit(false);
}
