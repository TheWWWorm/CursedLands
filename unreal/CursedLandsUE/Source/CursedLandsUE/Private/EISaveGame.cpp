#include "EISaveGame.h"
#include "EIFormats_tame.h"
#include "Serialization/Archive.h"

const TCHAR* UEISaveGame::QuickSlot = TEXT("quick");
const TCHAR* UEISaveGame::AutoSlot = TEXT("autosave");

bool FEISavedUnit::IsPet() const
{
	return ei::spells::savedPet(TameStage, bHasPetState, bPet, bPetRecord);
}

namespace
{
bool SameLegacyPet(const FEISavedUnit& Unit, int32 Index, const FEISavedUnit& Pet)
{
	if (!Pet.bPetRecord || !Pet.bZoneUnit || !Pet.IsPet() || !Pet.bPresent || Pet.bDead || !Unit.bPresent || Unit.bDead)
	{
		return false;
	}
	if (Pet.ScriptIdentitySpawnIndex >= 0 && Pet.ScriptIdentitySpawnIndex != Index)
	{
		return false;
	}
	if (Pet.bHasScriptIdentity && Unit.bHasScriptIdentity && Pet.ScriptIdentity != Unit.ScriptIdentity)
	{
		return false;
	}
	// Before script identities were saved, SaveState wrote these fields twice
	// in the same tick, once to Units and once to the travelling-pet record.
	// Equal legacy rows are indistinguishable and retain their old pet behavior.
	return Pet.Location == Unit.Location && Pet.Yaw == Unit.Yaw
		&& Pet.HP == Unit.HP && Pet.Mana == Unit.Mana && Pet.Side == Unit.Side
		&& Pet.TameStage == Unit.TameStage && Pet.TameSide == Unit.TameSide
		&& Pet.TameOriginalSide == Unit.TameOriginalSide && Pet.PeaceSides == Unit.PeaceSides
		&& Pet.PartFractions == Unit.PartFractions && Pet.PartStates == Unit.PartStates;
}

void ResolveLegacyPetState(UEISaveGame& Save)
{
	for (int32 I = 0; I < Save.Units.Num(); ++I)
	{
		FEISavedUnit& Unit = Save.Units[I];
		if (Unit.bHasPetState) continue;
		Unit.bPet = Unit.bPetRecord || (Unit.TameStage >= ei::spells::PetStage
			&& Save.Party.ContainsByPredicate([&Unit, I](const FEISavedUnit& Pet) { return SameLegacyPet(Unit, I, Pet); }));
		Unit.bHasPetState = true;
	}
	// Genuine older pets are explicitly listed in Party. Detached NPCs were
	// saved only while outside the player roster, so a high stage grants none.
	for (TArray<FEISavedUnit>* Rows : {&Save.Party, &Save.DetachedUnits, &Save.LmpBodies})
	{
		for (FEISavedUnit& Unit : *Rows)
		{
			if (Unit.bHasPetState) continue;
			Unit.bPet = Unit.bPetRecord;
			Unit.bHasPetState = true;
		}
	}
}
}

namespace
{
// The stored zones' section after the tagged properties: "EIZN", its version, the count, then each zone's id and raw
// bytes. Tagged, a TArray<uint8> is serialised one element at a time (the engine's bulk path needs unversioned
// properties), and late-game saves are 20-46 MB of zone snapshots (load audit LDP). Saves without the section keep
// their tagged Zones.
constexpr uint32 ZoneSectionMagic = 0x4E5A4945u;  // "EIZN"
constexpr int32 ZoneSectionVersion = 1;

bool RawZoneArchive(const FArchive& Ar)
{
	return Ar.IsPersistent() && !Ar.IsObjectReferenceCollector() && !Ar.IsCountingMemory() && !Ar.IsTransacting()
		&& !Ar.IsTextFormat();
}
}

void UEISaveGame::Serialize(FArchive& Ar)
{
	const bool bRawZones = RawZoneArchive(Ar);
	if (bRawZones && Ar.IsSaving())
	{
		TArray<FEISavedZone> Raw = MoveTemp(Zones);
		Zones.Reset();
		Super::Serialize(Ar);
		Zones = MoveTemp(Raw);
		uint32 Magic = ZoneSectionMagic;
		int32 SectionVersion = ZoneSectionVersion;
		int32 Count = Zones.Num();
		Ar << Magic << SectionVersion << Count;
		for (FEISavedZone& Stored : Zones)
		{
			Ar << Stored.Id;
			int32 Size = Stored.Bytes.Num();
			Ar << Size;
			Ar.Serialize(Stored.Bytes.GetData(), Size);
		}
	}
	else
	{
		Super::Serialize(Ar);
	}
	if (bRawZones && Ar.IsLoading() && !Ar.IsError() && Ar.TotalSize() - Ar.Tell() >= int64(sizeof(uint32)))
	{
		const int64 SectionAt = Ar.Tell();
		uint32 Magic = 0;
		Ar << Magic;
		int32 SectionVersion = 0, Count = 0;
		if (Magic == ZoneSectionMagic) Ar << SectionVersion << Count;
		if (Magic != ZoneSectionMagic || SectionVersion != ZoneSectionVersion || Count < 0)
		{
			Ar.Seek(SectionAt);  // not this section: leave the rest as it was
		}
		else
		{
			for (int32 I = 0; I < Count && !Ar.IsError(); ++I)
			{
				FEISavedZone& Stored = Zones.AddDefaulted_GetRef();
				Ar << Stored.Id;
				int32 Size = 0;
				Ar << Size;
				if (Size < 0 || int64(Size) > Ar.TotalSize() - Ar.Tell())
				{
					Ar.SetError();
					break;
				}
				Stored.Bytes.SetNumUninitialized(Size);
				Ar.Serialize(Stored.Bytes.GetData(), Size);
			}
		}
	}
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsError())
	{
		// Stored-zone snapshots are decoded before the arriving party replaces
		// their old roster, so legacy ownership survives that replacement too.
		ResolveLegacyPetState(*this);
	}
}
