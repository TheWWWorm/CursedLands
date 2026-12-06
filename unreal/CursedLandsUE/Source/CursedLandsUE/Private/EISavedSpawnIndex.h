#pragma once
// A save names a non-party unit by its authored spawn. The action replay resolves every attack, pending hit and noticed
// reference of every unit (AEIPlayGameMode::RestoreSavedActions); each used to walk the whole roster, so a dense save
// cost units x references x units (AUD-9a236c8). The index is built once per load with the same rule: party heroes
// that are not pets never match, a unit being destroyed never matches, and a spawn two units share resolves to none.
#include "CoreMinimal.h"
#include "EIUnit.h"

namespace EISavedSpawnIndex
{
inline TMap<int32, AEIUnit*> Build(const TArray<TObjectPtr<AEIUnit>>& Units)
{
	TMap<int32, AEIUnit*> Index;
	Index.Reserve(Units.Num());
	for (AEIUnit* Unit : Units)
	{
		if (!IsValid(Unit) || Unit->IsActorBeingDestroyed() || (Unit->bPlayerUnit && !Unit->bPet) || Unit->SpawnIndex < 0)
		{
			continue;
		}
		if (AEIUnit** Seen = Index.Find(Unit->SpawnIndex))
		{
			*Seen = nullptr;  // ambiguous
		}
		else
		{
			Index.Add(Unit->SpawnIndex, Unit);
		}
	}
	return Index;
}
}
