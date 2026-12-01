#pragma once
#include "CoreMinimal.h"
#include "EIFormats.h"
#include "UObject/ObjectKey.h"
class UWorld;
class AEIMapActor;
class AEIUnit;

// Captured once at emission birth. Position, scouting and later attachment do
// not transfer ownership. Empty tokens preserve the ordinary campaign path.
struct CURSEDLANDSUE_API FEIArenaFxOwner
{
    FEIArenaFxOwner()=default;
    FEIArenaFxOwner(UWorld* World,AEIMapActor* Map,uint64 Generation,int32 Player);
    bool HasIdentity()const;
    bool IsLive()const;
    bool SamePlace(const FEIArenaFxOwner& Other)const;
    bool Matches(const FEIArenaFxOwner& Other)const;
    uint64 Generation()const{return GenerationId;}
    int32 Player()const{return PlayerIndex;}
private:
    TWeakObjectPtr<UWorld> BirthWorld;
    TWeakObjectPtr<AEIMapActor> BirthMap;
    uint64 GenerationId=0;
    int32 PlayerIndex=-1;
};
namespace EIArenaFx
{
// A nonmember carrier is never reinterpreted as a ground emitter: portrait
// previews share the world and coordinates but are outside every real board.
CURSEDLANDSUE_API FEIArenaFxOwner Capture(const UObject* Context,const ei::Vec3& Position,const AEIUnit* Carrier=nullptr);
}
