// ArenaField.select_creature and ArenaWinterTerrain.set_deployment_guide: what the field shows while
// a creature waits for its place, and where the deployment zone ends.
#include "EIArenaState.h"
#include "EIArenaScreen.h"
#include "EIDaylightSubsystem.h"
#include "EIFigureComponent.h"
#include "EIFormats_arena_ui.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
namespace aui = ei::arena::ui;

UMaterialInstanceDynamic* GhostSkin(AActor* Owner, UMaterialInterface* Base, UMaterialInterface* Lit, UEIDaylightSubsystem* Light)
{
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, Owner);
	UTexture* Tex = nullptr;
	if (Lit && Lit->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Tex) && Tex) M->SetTextureParameterValue(TEXT("Tex"), Tex);
	float Sharp = 0;
	if (Lit && Lit->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Sharp")), Sharp)) M->SetScalarParameterValue(TEXT("Sharp"), Sharp);
	FLinearColor Tint;
	if (Lit && Lit->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Tint")), Tint)) M->SetVectorParameterValue(TEXT("Tint"), Tint);
	M->SetScalarParameterValue(TEXT("Opacity"), float(aui::GhostOpacity));
	// The board's own light: Godot's ghost stands in the scene. This material does not depend on the
	// renderer's lighting path, so it reads the same under the sampled and traced modes.
	if (Light && Light->IsRunning())
	{
		M->SetVectorParameterValue(TEXT("Ambient"), FLinearColor(Light->AmbientColor.r, Light->AmbientColor.g, Light->AmbientColor.b));
		M->SetVectorParameterValue(TEXT("Key"), FLinearColor(Light->SunColor.r, Light->SunColor.g, Light->SunColor.b));
		if (ADirectionalLight* Sun = Light->GetSun())
		{
			const FVector To = -Sun->GetActorForwardVector();
			M->SetVectorParameterValue(TEXT("L"), FLinearColor(float(To.X), float(To.Y), float(To.Z)));
		}
	}
	else
	{
		M->SetVectorParameterValue(TEXT("Ambient"), FLinearColor(.6f, .6f, .6f));
		M->SetVectorParameterValue(TEXT("Key"), FLinearColor(.6f, .6f, .6f));
		M->SetVectorParameterValue(TEXT("L"), FLinearColor(0, 0, 1));
	}
	return M;
}
}

void AEIArenaGameMode::UpdateGhost()
{
	if (!Arena || Arena->bRetiring) return;
	auto& S = *Arena;
	const ei::arena::Entry* Entry = nullptr;
	if (Run() && !S.bLanding && !S.bOverview && !S.bMenu && S.Watched == 0 && S.SelectedPlayer == 0 && S.Selected > 0 && Run()->stage == "prepare") Entry = Run()->unit(S.Selected);
	const FString Key = Entry ? FString::Printf(TEXT("%s|%d|%d"), UTF8_TO_TCHAR(Entry->prototype.c_str()), Entry->family, Entry->rank) : FString();
	if (Key != S.GhostKey)
	{
		S.GhostKey = Key;
		if (AActor* Old = S.GhostActor.Get()) Old->Destroy();
		S.GhostActor.Reset();
		S.GhostFigure.Reset();
		S.bGhostShown = false;
		AEIUnit* Look = Entry ? PreviewUnit(UTF8_TO_TCHAR(Entry->prototype.c_str()), Entry->family, Entry->rank) : nullptr;
		UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFigureGhost.M_EIFigureGhost"));
		if (Look && Base)
		{
			AActor* Holder = GetWorld()->SpawnActor<AActor>();
			UEIFigureComponent* F = Holder ? NewObject<UEIFigureComponent>(Holder) : nullptr;
			if (F)
			{
				Holder->SetRootComponent(F);
				F->RegisterComponent();
				const FEIUnitSpawn& Spawn = Look->SpawnRecord;
				if (F->SetupGear(Spawn.Template, Spawn.Prototype, Spawn.Texture, Spawn.Complexion, Spawn.Parts, &Look->Armors, &Look->Weapons))
				{
					float Radius = 0, Half = 0;
					F->FitArena(Radius, Half);
					F->Play(F->FindClip({TEXT("cidle"), TEXT("cidle01"), TEXT("")}), 1.0f, 0.0f, true);
					UEIDaylightSubsystem* Light = UEIDaylightSubsystem::Get(this);
					TArray<USceneComponent*> Parts;
					F->GetChildrenComponents(true, Parts);
					for (USceneComponent* Part : Parts) if (UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part))
					{
						for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot) Mesh->SetMaterial(Slot, GhostSkin(Holder, Base, Mesh->GetMaterial(Slot), Light));
						Mesh->SetCastShadow(false);
						Mesh->SetVisibleInRayTracing(false);
					}
					// Like the deployed pawn, turn the authored model forward along board +X.
					Holder->SetActorRotation(Look->Figure->GetRelativeRotation());
					Holder->SetActorHiddenInGame(true);
					S.GhostActor = Holder;
					S.GhostFigure = F;
					++S.GhostBuilt;
				}
				else Holder->Destroy();
			}
			else if (Holder) Holder->Destroy();
		}
	}
	AActor* Holder = S.GhostActor.Get();
	bool bShow = false;
	if (Holder && S.Screen && S.Screen->AllowsWorldInput() && !S.Screen->HoverUnit())
	{
		FVector2D Pixels;
		FVector Origin, Direction;
		APlayerController* PC = GetWorld()->GetFirstPlayerController();
		if (PC && S.Screen->PointerPixels(Pixels) && PC->DeprojectScreenPositionToWorld(Pixels.X, Pixels.Y, Origin, Direction) && FMath::Abs(Direction.Z) > .01)
		{
			const FVector Ground = Origin + Direction * (-Origin.Z / Direction.Z);
			const auto Cell = ei::arena::boardLocal(0, {Ground.X / 100, -Ground.Y / 100});
			// match_state.bounds(): the board.
			if (ei::arena::insideBoard(Cell, 0))
			{
				bShow = true;
				const FVector2D Hover(Cell.x, Cell.y);
				// placement_target: re-evaluated as the hover or board changes, every sixth frame.
				if (Hover != S.GhostHover || GFrameCounter / 6 != S.GhostFrame)
				{
					S.GhostHover = Hover;
					S.GhostFrame = GFrameCounter / 6;
					double X = 0, Y = 0;
					const int32 Uid = S.Selected;
					// A guest checks the received formation with the host's rules (AUD-98366f0); the host still decides.
					S.bGhostValid = aui::placementPoint(Cell.x, Cell.y, [this, Uid](double Cx, double Cy)
					{
						return PlacementError(0, Uid, ei::arena::Point{Cx, Cy}).IsEmpty();
					}, X, Y);
					if (S.bGhostValid) S.GhostAt = FVector2D(X, Y);
				}
				const FVector2D Local = S.bGhostValid ? S.GhostAt : S.GhostHover;
				const auto World = ei::arena::boardWorld(0, {Local.X, Local.Y});
				double Height = 0;
				const auto Found = S.Boards.find(0);
				if (Found != S.Boards.end() && Found->second && Found->second->Map.Get()) Height = Found->second->Map.Get()->HeightAtEI(float(World.x), float(World.y));
				Holder->SetActorLocation(FVector(World.x * 100, -World.y * 100, Height * 100));
			}
		}
	}
	S.bGhostShown = bShow;
	if (Holder) Holder->SetActorHiddenInGame(!bShow);
}

void AEIArenaGameMode::UpdateDeployGuide()
{
	if (!Arena) return;
	auto& S = *Arena;
	AEIParticles* FX = AEIParticles::Find(this);
	if (!FX) return;
	const bool bWant = !S.bRetiring && Run() && !S.bLanding && !S.bOverview && Run()->stage == "prepare" && S.Boards.count(S.Watched);
	if (!bWant || S.DeployGuideBoard != S.Watched || (S.DeployGuideId && !FX->HasEffect(S.DeployGuideId)))
	{
		if (S.DeployGuideId && FX->HasEffect(S.DeployGuideId)) FX->RemoveEffect(S.DeployGuideId);
		S.DeployGuideId = 0;
		S.DeployGuideBoard = -1;
	}
	if (!bWant || S.DeployGuideId) return;
	using Guide = aui::DeployGuide;
	const auto World = ei::arena::boardWorld(S.Watched, {Guide::X, Guide::CentreY});
	S.DeployGuideId = FX->SpawnDeployGuide(ei::Vec3{float(World.x), float(World.y), float(Guide::Z)}, float(Guide::Size), ei::Vec3{0, float(Guide::HalfY), 0});
	if (S.DeployGuideId)
	{
		S.DeployGuideBoard = S.Watched;
		++S.DeployGuideBuilt;
	}
}
