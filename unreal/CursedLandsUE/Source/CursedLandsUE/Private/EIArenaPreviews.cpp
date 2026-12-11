#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIFormats_arena_appearance.h"
#include "EIArenaText.h"
#include "EIUnit.h"
#include "EIGameData.h"
#include "EIPortraits.h"
#include "EIFigureComponent.h"
#include "NavigationInvokerComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"

AEIUnit* AEIArenaGameMode::PreviewUnit(const FString& Prototype,int32 Family,int32 Rank){
    auto Data=UEIGameDataSubsystem::Get(this);if(!Arena||Arena->bRetiring||!Data||!Data->IsOpen())return nullptr;const FString Key=Data->AssetKey(Prototype)+FString::Printf(TEXT("|%d|%d"),Family,Rank);if(auto Existing=ArenaPreviews.Find(Key))if(IsValid(*Existing))return *Existing;
    auto Stats=Data->UnitStats(Prototype,false);if(!Stats.bFound)return nullptr;const FVector Position(0,0,-500000-ArenaPreviews.Num()*1000);FTransform Transform(FRotator::ZeroRotator,Position);auto U=GetWorld()->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),Transform,this,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);if(!U)return nullptr;
    // A portrait subject is not a fighter or campaign party member. Disable
    // auto-possession before FinishSpawning so no AI/perception is registered.
    U->AutoPossessAI=EAutoPossessAI::Disabled;U->bPlayerUnit=false;U->bScriptHidden=true;U->Prototype=Prototype;U->MobName=TEXT("ArenaPortraitSubject");U->FinishSpawning(Transform);U->ApplyStats(Stats);
    FEIUnitSpawn Spawn;Spawn.Prototype=Prototype;Spawn.Template=Stats.Figure;Spawn.Complexion=Stats.Complexion;Spawn.Name=TEXT("ArenaPortraitSubject");Spawn.Location=Position;
    const std::string Id=TCHAR_TO_UTF8(*Prototype);auto Look=ei::arena::appearance(ei::lower(Id),Family,Rank,Family>=0&&ei::lower(Id)==ei::arena::prototype(Family,Rank));auto Texture=ei::arena::ContentView::expansionTexture(Id);if(Texture.empty())Texture=Look.texture;if(!Texture.empty())Spawn.Texture=Data->AssetPrefix(Prototype)+FString(UTF8_TO_TCHAR(Texture.c_str()));if(!Look.lookRace.empty())if(auto Race=Data->Game().db->find("race_models",Look.lookRace)){Spawn.Template=UTF8_TO_TCHAR(ei::Database::text(*Race,"mask").c_str());Spawn.LookRace=UTF8_TO_TCHAR(Look.lookRace.c_str());}
    // CL-192: the prototype's own kit, as a board fighter wears it; SetupGear fills it for player units only.
    if(!U->SetupGear(Spawn)){U->Destroy();return nullptr;}U->TakeSpawnKit();U->DisplayName=Data->UnitTitle(Prototype);U->SetActorEnableCollision(false);U->GetCharacterMovement()->DisableMovement();U->GetCharacterMovement()->SetComponentTickEnabled(false);if(U->NavInvoker){U->NavInvoker->Deactivate();U->NavInvoker->UnregisterComponent();}U->SetActorTickEnabled(false);U->Figure->SetComponentTickEnabled(false);U->SetActorHiddenInGame(true);ArenaPreviews.Add(Key,U);return U;
}
void AEIArenaGameMode::ClearPreviews(){if(auto Portraits=AEIPortraits::Find(GetWorld())){TSet<const AEIUnit*> Shown;for(auto U:Units)if(U)Shown.Add(U);Portraits->Retain(Shown);}for(auto& Pair:ArenaPreviews)if(IsValid(Pair.Value))Pair.Value->Destroy();ArenaPreviews.Reset();}

FString AEIArenaGameMode::CreatureTitle(const FString& Prototype,int32 Family,int32 Rank)const{if(Family==38)return EIArenaText::T(TEXT("Orc archer"));auto Data=UEIGameDataSubsystem::Get(this);if(!Data)return EIArenaText::T(TEXT("Creature"));const std::string Id=TCHAR_TO_UTF8(*Prototype);auto Look=ei::arena::appearance(ei::lower(Id),Family,Rank,Family>=0&&ei::lower(Id)==ei::arena::prototype(Family,Rank));auto Title=Data->UnitTitle(UTF8_TO_TCHAR(Look.titlePrototype.c_str()));return Title.IsEmpty()?EIArenaText::T(TEXT("Creature")):EIArenaText::T(TCHAR_TO_UTF8(*Title));}
