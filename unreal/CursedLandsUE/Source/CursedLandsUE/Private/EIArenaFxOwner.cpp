#include "EIArenaFxOwner.h"
#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "Engine/World.h"

FEIArenaFxOwner::FEIArenaFxOwner(UWorld* World,AEIMapActor* Map,uint64 Generation,int32 Player)
    :BirthWorld(World),BirthMap(Map),GenerationId(Generation),PlayerIndex(Player){}
bool FEIArenaFxOwner::HasIdentity()const{return GenerationId!=0&&!BirthWorld.IsExplicitlyNull()&&!BirthMap.IsExplicitlyNull();}
bool FEIArenaFxOwner::IsLive()const{return HasIdentity()&&BirthWorld.IsValid()&&BirthMap.IsValid();}
bool FEIArenaFxOwner::SamePlace(const FEIArenaFxOwner& Other)const{
    return HasIdentity()&&Other.HasIdentity()&&PlayerIndex==Other.PlayerIndex
        &&BirthWorld.HasSameIndexAndSerialNumber(Other.BirthWorld)&&BirthMap.HasSameIndexAndSerialNumber(Other.BirthMap);
}
bool FEIArenaFxOwner::Matches(const FEIArenaFxOwner& Other)const{return SamePlace(Other)&&GenerationId==Other.GenerationId;}
FEIArenaFxOwner EIArenaFx::Capture(const UObject* Context,const ei::Vec3& Position,const AEIUnit* Carrier){
    auto Mode=AEIArenaGameMode::Get(Context);auto State=Mode?Mode->State():nullptr;
    if(!State||State->bRetiring)return {};
    FEIArenaBoard* Board=nullptr;
    if(Carrier){Board=Mode->BoardFor(Carrier);if(!Board)return {};}
    else for(auto& Pair:State->Boards){
        const auto Origin=ei::arena::boardOrigin(Pair.first);
        if(Position.x>=Origin.x&&Position.x<Origin.x+64&&Position.y>=Origin.y&&Position.y<Origin.y+64){Board=Pair.second.get();break;}
    }
    return Board&&!Board->bFxRetiring&&(!Board->bFinished||Board->FxFinishRemaining>0)&&Board->Map.IsValid()?FEIArenaFxOwner(Mode->GetWorld(),Board->Map.Get(),Board->FxGeneration,Board->Player):FEIArenaFxOwner();
}
