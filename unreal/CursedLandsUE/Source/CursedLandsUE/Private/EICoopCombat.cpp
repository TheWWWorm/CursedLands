#include "EICoopInternal.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIArenaHooks.h"
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "EIBeltCast.h"
namespace EICoopBridge
{
bool TargetScope(const AEIUnit *Caster, const AEIUnit *Target)
{
    return Caster && Target && Caster->GetWorld() == Target->GetWorld() && EIArenaHooks::Scope(Caster, Target, true);
}
bool CanCombatCommand(const AEIUnit *Caster, const AEIUnit *Target, const ei::coop::Command &Command)
{
    if (!CanCommand(Caster, Command.action) || !Cast<AEIUnitAI>(Caster->GetController()))
        return false;
    if (Command.target && (!Target || !Target->IsAlive() || !TargetScope(Caster, Target)))
        return false;
    if (Command.action == ei::coop::Action::Attack)
        return Target && Target != Caster;
    if (Command.action != ei::coop::Action::Cast)
        return false;
    // CL-387: the host's spell gate, previewed (EIBeltCast::OrderSpell orders nothing with bPreviewOnly). Execute
    // orders on the terrain's height; this gate reads the plane only (castTarget's Dist2D, the arena board).
    const FVector Ground(Command.x * 100, -Command.y * 100, Caster->GetActorLocation().Z);
    // Transport: a remote seat's place is checked against its arena board before it reaches the order.
    if (!Target && !EIArenaHooks::PointScope(Caster, Ground, true))
        return false;
    return EIBeltCast::OrderSpell(*const_cast<AEIUnit *>(Caster), UTF8_TO_TCHAR(Command.spell.c_str()),
                                  const_cast<AEIUnit *>(Target), &Ground, Command.inPlace, true)
        .bOk;
}
} // namespace EICoopBridge
