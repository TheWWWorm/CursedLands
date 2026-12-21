#include "EIBeltCast.h"
#include "EIEquipmentView.h"
#include "EIFormats_coopguest.h"
#include "EIFormats_marks.h"
#include "EIFormats_unit_view.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIPlayerController.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitAI.h"

void EIBeltCast::FCast::ShowMarks(AEIUnit& Caster, int64 CommandOwner) const
{
	if (bOk) AEIPlayerController::ShowOrderMarks(&Caster, At, ei::marks::Attack, Reach, CommandOwner, Spell, bUnit);
}

bool EIBeltCast::UseNow(AEIUnit& Holder, const FString& Item, int32 Slot, bool bInPlace)
{
	auto* Data = UEIGameDataSubsystem::Get(&Holder);
	if (!Holder.IsAlive() || !AEIPlayerController::Obeys(&Holder, "use") || !Data || !Data->IsOpen() || !Data->Game().db) return false;
	const ei::Database& Db = *Data->Game().db;
	// GH-369. The shortcut chooses a target. The same order as an aimed click
	// checks the belt slot, charge, range and Feeblemind, then starts the cast.
	const std::string Spell = ei::shops::beltSpell(Db, TCHAR_TO_UTF8(*Item));
	AEIUnit* Target = QuickTarget(Db, Spell, &Holder, &AEIPlayerController::NearestEnemy);
	if (!Target) return false;
	return OrderBelt(Holder, Item, Target, nullptr, bInPlace, false, Slot).bOk;
}

EIBeltCast::FHolder EIBeltCast::FromUnit(const AEIUnit& Holder)
{
	FHolder Out;
	Out.Quick = Holder.QuickItems;
	Out.At = Holder.GetActorLocation();
	// CL-388: a script-held holder ("cast", as the host's CastOn asked) is refused, for the host's pick and a guest's
	// aimed use alike (CL-377: and the guest's preview, from the same fact in the unit's row).
	Out.bObeysCast = Holder.IsAlive() && AEIPlayerController::Obeys(&Holder, "cast");
	Out.bCannotCast = Holder.CannotCast();
	return Out;
}

EIBeltCast::FHolder EIBeltCast::FromView(const ei::unitview::Record& View, const TArray<FString>& Quick)
{
	// The host's row of the unit (EIUnitView::ReadNative): its Attack bit is a living party unit that obeys "attack",
	// its Cast bit that unit when it also obeys "cast" and no buff refuses its casts. A script block refuses "attack"
	// and "cast" alike (ei::play::blockRefuses), so Attack is FromUnit's bObeysCast, and Attack without Cast is its
	// bCannotCast. The authority decided both; this seat only reads them.
	using ei::unitview::Action;
	FHolder Out;
	Out.Quick = Quick;
	Out.At = FVector(View.feet[0], View.feet[1], View.feet[2]);
	Out.bObeysCast = View.alive && (View.enabledActions & ei::unitview::bit(Action::Attack)) != 0;
	Out.bCannotCast = Out.bObeysCast && (View.enabledActions & ei::unitview::bit(Action::Cast)) == 0;
	return Out;
}

EIBeltCast::FAim EIBeltCast::Aim(const UObject* Context, const FHolder& Holder, const FString& Requested, bool bLiving,
	const FVector& UnitAt, bool bOnHolder, const FVector* Ground, bool bInPlace, int32 Slot)
{
	FAim Out;
	auto* Data = UEIGameDataSubsystem::Get(Context);
	if (!Holder.bObeysCast || !Data || !Data->IsOpen() || !Data->Game().db) return Out;
	const ei::Database& Db = *Data->Game().db;
	const int32 Index = EIEquipmentView::FindQuick(Holder.Quick, Requested, Slot);
	if (Index < 0) return Out;
	const FString Item = Holder.Quick[Index];
	const std::string Id = TCHAR_TO_UTF8(*Item);
	const std::string Spell = ei::shops::beltSpell(Db, Id);
	if (Spell.empty()) return Out;
	const ei::spells::Spell P = ei::spells::parse(Db, Spell);
	ei::coopguest::BeltItem B;
	B.wand = ei::shops::isWand(Db, Id);
	B.potion = !B.wand && ei::shops::quickKind(Db, Id) == 8;
	B.point = P.point;
	B.charge = B.wand ? ei::shops::charge(Db, Id) : 0.0f;
	B.mana = float(P.mana);
	B.cannotCast = Holder.bCannotCast;
	const FVector At = bLiving ? UnitAt : Ground ? *Ground : Holder.At;
	const auto Kind = ei::coopguest::beltCastTarget(B, (P.flags & 0x10000000u) != 0, bLiving, bOnHolder, Ground != nullptr, bInPlace,
		FVector::Dist2D(Holder.At, At) / 100.0, P.range);
	if (Kind == ei::controls::CastTarget::None) return Out;
	Out.bOk = true;
	Out.At = At;
	Out.Reach = float(P.range) * 100.0f;
	Out.Item = Item;
	Out.bPotion = B.potion;
	Out.Slot = Index;
	Out.Spell = UTF8_TO_TCHAR(Spell.c_str());
	Out.bUnit = Kind == ei::controls::CastTarget::Unit;
	return Out;
}

EIBeltCast::FCast EIBeltCast::OrderBelt(AEIUnit& Holder, const FString& Requested, AEIUnit* Clicked, const FVector* Ground, bool bInPlace,
	bool bPreviewOnly, int32 Slot)
{
	auto* AI = Holder.IsAlive() ? Cast<AEIUnitAI>(Holder.GetController()) : nullptr;
	if (!AI) return FCast();
	// CL-377: the holder's facts and the decision every seat shares (a guest's preview decides on its view of them).
	const bool bLiving = Clicked && Clicked->IsAlive();
	const FAim A = Aim(&Holder, FromUnit(Holder), Requested, bLiving, bLiving ? Clicked->GetActorLocation() : FVector::ZeroVector,
		Clicked == &Holder, Ground, bInPlace, Slot);
	if (!A.bOk || bPreviewOnly) return A;
	if (A.bPotion)
	{
		// PAR-391c819. Only a potion resolves immediately (554f50 / 554d00).
		// It leaves the current order alone and makes no casting noise.
		auto* Spells = UEISpellSubsystem::Get(&Holder);
		if (!Spells || !Holder.ConsumeQuick(A.Item, A.Slot)) return FCast();
		Holder.LastQuickSpell = A.Spell;
		Spells->CastUnit(&Holder, A.Spell, A.bUnit ? Clicked : &Holder, A.At);
	}
	else
	{
		AI->OrderCast(A.Spell, A.bUnit ? Clicked : nullptr, A.At, A.Item, bInPlace, false, A.Slot);
	}
	return A;
}

EIBeltCast::FCast EIBeltCast::OrderSpell(AEIUnit& Caster, const FString& Spell, AEIUnit* Clicked, const FVector* Ground, bool bInPlace,
	bool bPreviewOnly)
{
	// CL-387: the host's click and a guest's command share this gate and order (no seat restates the kind or range).
	FCast Out;
	auto* Data = UEIGameDataSubsystem::Get(&Caster);
	auto* AI = Caster.IsAlive() ? Cast<AEIUnitAI>(Caster.GetController()) : nullptr;
	if (!AI || Spell.IsEmpty() || !Caster.CanUseSpell(Spell) || !AEIPlayerController::Obeys(&Caster, "cast") || !Data || !Data->IsOpen()
		|| !Data->Game().db) return Out;
	const bool bLiving = Clicked && Clicked->IsAlive();
	const FVector TargetAt = bLiving ? Clicked->GetActorLocation() : FVector::ZeroVector;
	Out = SpellAim(*Data->Game().db, Spell, Caster.GetActorLocation(), bLiving ? &TargetAt : nullptr, Ground, bInPlace);
	if (Out.bOk && !bPreviewOnly)
		AI->OrderCast(Spell, Out.bUnit ? Clicked : nullptr, Out.At, FString(), bInPlace, true);
	return Out;
}

EIBeltCast::FCast EIBeltCast::SpellAim(const ei::Database& Db, const FString& Spell, const FVector& From,
	const FVector* LivingAt, const FVector* Ground, bool bInPlace)
{
	FCast Out;
	const ei::spells::Spell P = ei::spells::parse(Db, TCHAR_TO_UTF8(*Spell));
	if (!P.proto) return Out;
	// Game.pending_in_range refuses a direct confirmation before posting it; the AI repeats it for a moving target.
	// pending_target: a unit spell (target flag 0x10000000) needs a living unit; a point spell takes the unit's place
	// or the ground; Session "cast" refuses the rest.
	const FVector At = LivingAt ? *LivingAt : Ground ? *Ground : From;
	const auto Kind = ei::controls::castTarget((P.flags & 0x10000000u) != 0, P.point, LivingAt != nullptr, Ground != nullptr,
		bInPlace, FVector::Dist2D(From, At) / 100.0, P.range);
	if (Kind == ei::controls::CastTarget::None) return Out;
	Out.bOk = true;
	Out.At = At;
	Out.Reach = float(P.range) * 100.0f;
	Out.Spell = Spell;
	Out.bUnit = Kind == ei::controls::CastTarget::Unit;
	return Out;
}
