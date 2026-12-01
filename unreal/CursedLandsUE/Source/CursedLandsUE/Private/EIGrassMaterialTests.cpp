// Actual UObject reachability regression for the paused wiki/resume crash.
// Does not install the production UPROPERTY fix; safe weak-loss fail-before.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIGrass.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/Pawn.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SceneComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGrassMaterialGcLifetimeTest,"CursedLands.Rendering.Grass.MaterialGcLifetime",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)

bool FEIGrassMaterialGcLifetimeTest::RunTest(const FString& Parameters)
{
 auto Report=MakeShared<FJsonObject>();FString Output;FParse::Value(FCommandLine::Get(),TEXT("EIGrassGcReport="),Output);
 ON_SCOPE_EXIT {
  Report->SetBoolField(TEXT("automation_errors_present"),HasAnyErrors());
  if(!Output.IsEmpty()){FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));FFileHelper::SaveStringToFile(Json,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);}
 };
 if(!TestNotNull(TEXT("native engine world registry"),GEngine))return false;
 // Keep the field's referenced terrain alive through world teardown. It has
 // no renderable sectors; a negative focus prevents chunk creation entirely.
 ei::Terrain Terrain;Terrain.sectorsX=0;Terrain.sectorsY=0;
 const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
 UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
 if(!TestNotNull(TEXT("rooted isolated material world"),World))return false;
 GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
 TWeakObjectPtr<AEIGrass> GrassWeak;
 ON_SCOPE_EXIT {
  // Never resolve a dead unreflected TObjectPtr during the negative run.
  if(auto Grass=GrassWeak.Get()){
   Grass->SetActorTickEnabled(false);Grass->MoundMaterial=nullptr;Grass->ContactMaterial=nullptr;
   Grass->Material=nullptr;Grass->CoverMaterial=nullptr;Grass->FarMaterial=nullptr;
  }
  if(auto Settings=World->GetWorldSettings(false))Settings->SetPauserPlayerState(nullptr);
  World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
 };
 TestTrue(TEXT("fixture world actually rooted"),World->IsRooted());
 TestTrue(TEXT("fixture has no borrowed game instance"),World->GetGameInstance()==nullptr);
 World->InitializeActorsForPlay(FURL());
 TestFalse(TEXT("fixture never fakes BeginPlay"),World->HasBegunPlay());
 Report->SetBoolField(TEXT("fixture_not_begun_play"),!World->HasBegunPlay());
 auto Grass=World->SpawnActor<AEIGrass>();auto Controller=World->SpawnActor<APlayerController>();auto Pawn=World->SpawnActor<APawn>();auto Pauser=World->SpawnActor<APlayerState>();
 if(!TestTrue(TEXT("real isolated actors"),Grass&&Controller&&Pawn&&Pauser))return false;
 GrassWeak=Grass;Grass->SetActorTickEnabled(false);
 // Bare APawn has no root: SetActorLocation would return false and leave
 // focus at the origin. Create an actual owned/registered scene root and
 // require the real production focus, rather than weakening chunk guards.
 auto PawnRoot=NewObject<USceneComponent>(Pawn,TEXT("GrassGcFocusRoot"));
 Pawn->SetRootComponent(PawnRoot);PawnRoot->RegisterComponent();
 if(!TestTrue(TEXT("actual pawn moves to isolated negative focus"),Pawn->SetActorLocation(FVector(-1.e9,1.e9,0))))return false;
 const FVector ActualFocus=Pawn->GetActorLocation();
 const bool FocusOutside=ActualFocus.Equals(FVector(-1.e9,1.e9,0),.01);
 Report->SetNumberField(TEXT("actual_focus_x"),ActualFocus.X);Report->SetNumberField(TEXT("actual_focus_y"),ActualFocus.Y);Report->SetNumberField(TEXT("actual_focus_z"),ActualFocus.Z);
 Report->SetBoolField(TEXT("actual_far_negative_focus"),FocusOutside);
 if(!TestTrue(TEXT("actual post-set XYZ matches isolated production focus"),FocusOutside))return false;
 Controller->SetPawn(Pawn);
 if(!Controller->PlayerCameraManager)Controller->PlayerCameraManager=World->SpawnActor<APlayerCameraManager>();
 if(!TestNotNull(TEXT("real production tick camera"),Controller->PlayerCameraManager.Get()))return false;
 Grass->Field=std::make_unique<ei::grass::Field>(Terrain);
 UMaterial* Parent=UMaterial::GetDefaultMaterial(MD_Surface);
 if(!TestNotNull(TEXT("real native parent material"),Parent))return false;
 // Create has no mesh attachment, strong local, AddToRoot or FGCObject. Only
 // each real actor field can retain its MID. Weak observations never root it.
 const auto Assign=[&](TObjectPtr<UMaterialInstanceDynamic>& Field,const TCHAR* Name){Field=UMaterialInstanceDynamic::Create(Parent,Grass,FName(Name));return TWeakObjectPtr<UMaterialInstanceDynamic>(Field.Get());};
 const auto Mound=Assign(Grass->MoundMaterial,TEXT("GrassGcMound"));
 const auto Contact=Assign(Grass->ContactMaterial,TEXT("GrassGcContact"));
 const auto Base=Assign(Grass->Material,TEXT("GrassGcBaseControl"));
 const auto Cover=Assign(Grass->CoverMaterial,TEXT("GrassGcCoverControl"));
 const auto Far=Assign(Grass->FarMaterial,TEXT("GrassGcFarControl"));
 const TWeakObjectPtr<UMaterialInstanceDynamic> Unowned=UMaterialInstanceDynamic::Create(Parent,Grass,TEXT("GrassGcUnownedControl"));
 const bool Ready=Mound.IsValid()&&Contact.IsValid()&&Base.IsValid()&&Cover.IsValid()&&Far.IsValid()&&Unowned.IsValid();
 Report->SetBoolField(TEXT("all_six_mids_live_before_gc"),Ready);
 TestEqual(TEXT("no chunk references exist before GC"),Grass->Chunks(),0);
 TestEqual(TEXT("no geometry has existed before GC"),Grass->ChunksBuilt,0);
 if(!TestTrue(TEXT("all six actual MID observations valid before GC"),Ready))return false;
 for(const auto Weak:{Mound,Contact,Base,Cover,Far,Unowned})TestFalse(TEXT("MIDs have no artificial roots"),Weak->IsRooted());
 World->GetWorldSettings()->SetPauserPlayerState(Pauser);
 const bool Paused=UGameplayStatics::IsGamePaused(World);Report->SetBoolField(TEXT("actual_world_paused"),Paused);
 if(!TestTrue(TEXT("actual game pause before collection"),Paused))return false;
 CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS,true);
 const bool OwnerAlive=GrassWeak.IsValid(),MoundAlive=Mound.IsValid(),ContactAlive=Contact.IsValid();
 const bool ControlsAlive=Base.IsValid()&&Cover.IsValid()&&Far.IsValid(),UnownedGone=!Unowned.IsValid();
 Report->SetBoolField(TEXT("grass_owner_survives"),OwnerAlive);Report->SetBoolField(TEXT("mound_survives_paused_gc"),MoundAlive);Report->SetBoolField(TEXT("contact_survives_paused_gc"),ContactAlive);
 Report->SetBoolField(TEXT("three_reflected_controls_survive"),ControlsAlive);Report->SetBoolField(TEXT("unowned_mid_collected"),UnownedGone);
 TestTrue(TEXT("rooted world's real Grass actor survives"),OwnerAlive);
 TestTrue(TEXT("nearby reflected material controls survive paused GC"),ControlsAlive);
 TestTrue(TEXT("unowned control proves full GC actually collected MIDs"),UnownedGone);
 TestTrue(TEXT("MoundMaterial survives actual paused GC"),MoundAlive);
 TestTrue(TEXT("ContactMaterial survives actual paused GC"),ContactAlive);
 if(!OwnerAlive||!ControlsAlive||!UnownedGone||!MoundAlive||!ContactAlive){Report->SetBoolField(TEXT("early_weak_loss_avoided_dereference"),true);AddInfo(TEXT("GRASS_GC_EARLY_WEAK_LOSS: no stale material dereference"));return false;}
 World->GetWorldSettings()->SetPauserPlayerState(nullptr);
 const bool Resumed=!UGameplayStatics::IsGamePaused(World);Report->SetBoolField(TEXT("actual_world_resumed"),Resumed);TestTrue(TEXT("actual pause owner released before production tick"),Resumed);
 Grass->Tick(.016f); // exact production bool/dereference path, no mesh refs
 Report->SetBoolField(TEXT("production_resume_tick_completed"),true);
 TestTrue(TEXT("production tick retains exact material identities"),Grass->MoundMaterial.Get()==Mound.Get()&&Grass->ContactMaterial.Get()==Contact.Get());
 TestEqual(TEXT("no chunk attachment can mask material reachability"),Grass->Chunks(),0);
 TestEqual(TEXT("no geometry creation during lifetime fixture"),Grass->ChunksBuilt,0);
 return !HasAnyErrors();
}
#endif
