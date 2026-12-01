#include "EIHireSmoke.h"

#include "Dom/JsonObject.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Misc/CommandLine.h"

namespace EIHireSmoke
{
namespace
{
struct FHireState
{
	int32 Step = 0, N = -1;
	TWeakObjectPtr<AEIUnit> Unit;
	FString Result = TEXT("none");
	int32 KitArmors = -1, KitWeapons = -1, Armors = -1, Weapons = -1, RehiredArmors = -1, RehiredWeapons = -1;
};
FHireState& HireState()
{
	static FHireState S;
	return S;
}
}

void Tick(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds)
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayHireHere"));
	if (!bOn) return;
	FHireState& S = HireState();
	AEIUnit* U = S.Unit.Get();
	if (S.Step == 0 && Elapsed >= PlaySeconds * 0.3f)
	{
		S.Step = 1;
		for (AEIUnit* X : Mode.Units)
		{
			if (!X || X->bPlayerUnit || X->MercNumber >= 0 || !X->MobName.StartsWith(TEXT("merc"), ESearchCase::IgnoreCase)) continue;
			S.N = FCString::Atoi(*X->MobName.Mid(4));
			S.Unit = X;
			S.KitArmors = X->SpawnRecord.bHasArmors ? X->SpawnRecord.Armors.Num() : 0;
			S.KitWeapons = X->SpawnRecord.bHasWeapons ? X->SpawnRecord.Weapons.Num() : 0;
			S.Result = FString::Printf(TEXT("merc%d:%s"), S.N, Mode.HireMerc(S.N) ? TEXT("hired") : TEXT("refused"));
			break;
		}
	}
	else if (S.Step == 1 && Elapsed >= PlaySeconds * 0.5f)
	{
		S.Step = 2;
		if (U) {S.Armors = U->Armors.Num();S.Weapons = U->Weapons.Num();}
	}
	else if (S.Step == 2 && Elapsed >= PlaySeconds * 0.55f)
	{
		S.Step = 3;
		if (U)
		{
			U->Armors.Reset();
			U->ArmorWear.Reset();
			U->Weapons.Reset();
			U->WeaponWear.Reset();
			U->WeaponInstances.Reset();
			U->WeaponCellInstances.Reset();
			U->WeaponSlots.Reset();
		}
	}
	else if (S.Step == 3 && Elapsed >= PlaySeconds * 0.65f)
	{
		S.Step = 4;
		if (U) Mode.DismissMerc(S.N, true);
	}
	else if (S.Step == 4 && Elapsed >= PlaySeconds * 0.8f)
	{
		S.Step = 5;
		if (U && Mode.HireMerc(S.N)) {S.RehiredArmors = U->Armors.Num();S.RehiredWeapons = U->Weapons.Num();}
	}
}

void Fields(FJsonObject& J)
{
	const FHireState& S = HireState();
	J.SetStringField(TEXT("hire_here"), S.Result);
	J.SetNumberField(TEXT("hire_here_step"), S.Step);
	J.SetNumberField(TEXT("hire_here_kit_armors"), S.KitArmors);
	J.SetNumberField(TEXT("hire_here_kit_weapons"), S.KitWeapons);
	J.SetNumberField(TEXT("hire_here_armors"), S.Armors);
	J.SetNumberField(TEXT("hire_here_weapons"), S.Weapons);
	J.SetNumberField(TEXT("hire_here_rehired_armors"), S.RehiredArmors);
	J.SetNumberField(TEXT("hire_here_rehired_weapons"), S.RehiredWeapons);
}
}
