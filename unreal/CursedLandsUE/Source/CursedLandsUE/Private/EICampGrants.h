#pragma once
// CampGrants (game/script/camp_grants.gd, ei::campgrants): LiA's clerk in
// bz1h gives Kir's choice to every campaign hero in co-op and Kel's to Kel,
// once per character (AEIUnit::CampChoice, saved with the hero record).
#include "CoreMinimal.h"
#include <string>

class AEIUnit;
class UObject;

namespace EICampGrants
{
// vm.gd GiveSkill / GiveStrength / GiveDexterity / GiveIntelligence: true when
// the call is the clerk's initialization and was handled here (on the unit
// and, for Kir's choice, every guest's hero), false to grant it as usual.
bool Apply(const UObject* Context, const std::string& Script, const std::string& Builtin, const FString& Skill, int32 Args, float Last, AEIUnit* Unit);
// Session.catch_up: a guest's hero deployed after the choice gets what it lacks.
bool CatchUp(const UObject* Context, AEIUnit* GuestHero);
// The unit a clerk call names as its receiver: Kel (merc2, hired or not yet), Kir (the host's own campaign hero)
// or none (camp_grants.gd apply's role).
bool IsKel(const AEIUnit* Unit);
// The clerk's chosen branch (0..5), -1 none.
int32 Chosen(const UObject* Context);
// Counters for the regression checks.
struct FCounters
{
	int32 Intercepted = 0, Granted = 0, CaughtUp = 0;
};
FCounters& Counters();
}
