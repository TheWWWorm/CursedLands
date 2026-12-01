#pragma once
#include "EICoopTypes.h"
#include "EIFormats_coop.h"
class AEIUnit;
namespace EICoopBridge
{
FEICoopManifest Manifest(const UObject *Context, FString &Error);
// net_status.gd _hash_maps (AUD-2d4a716): MD5 over Dir's *.mpr and *.mob, sorted by lower-case name, each lower-case
// name (UTF-8) then its bytes; empty when there are none.
FString MapsHash(const FString &Dir);
ei::coop::Manifest Portable(const FEICoopManifest &Manifest);
bool CanCommand(const AEIUnit *Unit, ei::coop::Action Action);
bool TargetScope(const AEIUnit *Caster, const AEIUnit *Target);
bool CanCombatCommand(const AEIUnit *Caster, const AEIUnit *Target, const ei::coop::Command &Command);
bool IsLoopback(const FString &Address);
} // namespace EICoopBridge
