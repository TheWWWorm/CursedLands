#pragma once
#include "CoreMinimal.h"
#include <initializer_list>
#include <string>
namespace EIArenaText
{
FString T(const TCHAR* Key);
FString T(const std::string& Key);
bool Has(const TCHAR* Key);
int32 Count();
FString Commander(const std::string& Id);
FString Format(const TCHAR* Key,int32 A);
FString Format(const TCHAR* Key,int32 A,int32 B);
FString Skin(const std::string& Id);
FString ItemHelp(const std::string& Kind);
FString AllianceHelp(const std::string& Key);
// %d and %s in order, for patterns with more than two values.
FString Fill(const TCHAR* Key, std::initializer_list<int32> Values);
// ArenaAlliances.effect, ArenaRules.FAMILIES[].hook and BOONS, ArenaEquipmentReward.role_name.
FString AllianceEffect(const std::string& Key, int32 Level);
FString Hook(int32 Family);
FString Boon(const std::string& Kind, bool bDescription);
FString BoonArt(const std::string& Kind);
FString ItemRole(const std::string& Kind);
FString ItemEffectMarkup(const std::string& Kind);
}
