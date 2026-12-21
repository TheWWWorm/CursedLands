#pragma once
// A belt item cast on a clicked unit or place (Game.pending_target modes 3 / 4, Session "use" with a target), for
// the host's own pick (AEIPlayerController::CastOn) and a guest's aimed use carried out by the host
// (UEICoopSessionSubsystem::GuestAimedBelt) alike: one gate (ei::coopguest::beltCastTarget) and one order.
// A known spell is cast the same way for every seat (OrderSpell, CL-387).
#include "CoreMinimal.h"
#include "EIFormats_spells.h"

class AEIUnit;
namespace ei::unitview { struct Record; }

namespace EIBeltCast
{
// SpellSlots.use and BeltStrip.use choose the same quick target. Only the lookup differs - a unit or a seat key.
template<class T, class FindEnemy>
T QuickTarget(const ei::Database& Db, const std::string& Spell, T Caster, FindEnemy Enemy)
{
	return !Spell.empty() && ei::spells::offensive(Db, Spell) ? Enemy(Caster) : Caster;
}

struct FCast
{
	bool bOk = false;
	FVector At = FVector::ZeroVector;  // the order's place: the living unit's or the ground
	float Reach = 0.0f;                // the spell's range in centimetres, for the order marks
	FString Spell;                     // the spell it casts (the marks' ray reads its require_trace, AUD-c78e0fa)
	bool bUnit = false;                // the spell takes the clicked unit (else the place At)
	void ShowMarks(AEIUnit& Caster, int64 CommandOwner) const;
};

// CL-377: what a belt aim is decided on, gathered by the seat that previews or orders it. The host reads its unit
// (FromUnit: the host's CastOn and a guest's GuestAimedBelt, both through OrderBelt); a guest reads the host's row of
// that unit and the record's belt (FromView: its preview, HUDBeltAimValid). One decision (Aim) for all of them.
struct FHolder
{
	TArray<FString> Quick;            // the holder's belt
	FVector At = FVector::ZeroVector;  // its place
	bool bObeysCast = false;          // living and not held by a script ("cast", AEIPlayerController::Obeys; CL-388)
	bool bCannotCast = false;         // a buff refuses its casts (Feeblemind): a wand is refused, a potion is not
};
FHolder FromUnit(const AEIUnit& Holder);
FHolder FromView(const ei::unitview::Record& View, const TArray<FString>& Quick);
struct FAim : FCast
{
	FString Item;  // the belt's own entry
	bool bPotion = false;
	int32 Slot = INDEX_NONE;  // AUD-b4c1ab1: its place on the belt
};
// Game.pending_target's belt modes and Session "use" with a target: the holder's item `Requested` on a living clicked
// unit (at UnitAt; bOnHolder: the holder itself) or Ground; with bInPlace the target must already be in range.
FAim Aim(const UObject* Context, const FHolder& Holder, const FString& Requested, bool bLiving, const FVector& UnitAt,
	bool bOnHolder, const FVector* Ground, bool bInPlace, int32 Slot = INDEX_NONE);

// The holder's belt item `Requested` on Clicked (living) or Ground. With bInPlace the target must already be in the
// spell's range. bPreviewOnly checks without ordering.
FCast OrderBelt(AEIUnit& Holder, const FString& Requested, AEIUnit* Clicked, const FVector* Ground, bool bInPlace, bool bPreviewOnly,
	int32 Slot = INDEX_NONE);
// Session._item_command's use-now for every player (the host's belt key, a guest's order; ONE-belt): a living holder
// not held by a script ("use"), an offensive item on the nearest enemy, any other on the holder itself.
// Slot (AUD-b4c1ab1): the belt cell the item was picked from (EIEquipmentView::FindQuick).
bool UseNow(AEIUnit& Holder, const FString& Item, int32 Slot = INDEX_NONE, bool bInPlace = false);
// The same geometry decides the cursor preview, the seat's request and the authoritative order.
FCast SpellAim(const ei::Database& Db, const FString& Spell, const FVector& From, const FVector* LivingAt,
	const FVector* Ground, bool bInPlace);
// CL-387: Game.pending_target / Session "cast" for every seat: the host's CastOn and a guest's Cast command (its gate
// EICoopBridge::CanCombatCommand previews it, EICoopCommand::Execute orders it). The caster's known spell (CanUseSpell:
// a trained player unit, SpellCaster's rule), "cast" obeyed, ei::controls::castTarget's kind and in-place range, one
// order. A feebleminded caster is refused by the order itself (OrderCast's "can't cast"), as the host's click is.
FCast OrderSpell(AEIUnit& Caster, const FString& Spell, AEIUnit* Clicked, const FVector* Ground, bool bInPlace, bool bPreviewOnly);
}
