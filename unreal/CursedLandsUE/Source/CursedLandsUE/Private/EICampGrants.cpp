#include "EICampGrants.h"
#include "EICoopSessionSubsystem.h"
#include "EIFormats_campgrants.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "EIPlayGameMode.h"
#include "EIScript.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Engine/World.h"

namespace
{
bool Astral(const UObject* Context)
{
	const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	return Data && Data->IsOpen() && Data->CampaignId() == TEXT("lost_in_astral");
}

// The unit's role: Kel (merc2), Kir (the host's own campaign hero) or none. Kel is named by his script name, as
// camp_grants.gd's unit.uid == name_id("merc2"): in bz1h the clerk trains him while he is still an NPC, and
// Apply gives him his npcs character first (CL-182; the grants were dropped while MercNumber 2 was required).
ei::campgrants::Role GrantRoleOf(const UObject* Context, const AEIUnit* U)
{
	if (!U) return ei::campgrants::Role::None;
	if (EICampGrants::IsKel(U)) return ei::campgrants::Role::Kel;
	if (!U->HasTraining()) return ei::campgrants::Role::None;
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(Context);
	const bool bGuest = Session && Session->GuestOwnerOf(U) > 0;
	return U->bPlayerUnit && U->MercNumber < 0 && !U->bRosterUnit && !bGuest ? ei::campgrants::Role::Hero : ei::campgrants::Role::None;
}

// grant: the receipt, then the effect itself (ScriptGrant pays a skill's price into total experience).
bool Give(AEIUnit* U, int32 Branch, ei::campgrants::Role Role, const std::string& Effect)
{
	ei::campgrants::Receipt R = ei::campgrants::sanitize(TCHAR_TO_UTF8(*U->CampChoice));
	if (!ei::campgrants::grant(R, Branch, Role, Effect)) return false;
	const int32 N = ei::campgrants::amount(Role, Branch, Effect);
	if (!U->ScriptGrant(UTF8_TO_TCHAR(ei::campgrants::builtin(Effect)), ei::campgrants::attribute(Effect) ? FString() : FString(UTF8_TO_TCHAR(Effect.c_str())), N)) return false;
	U->CampChoice = UTF8_TO_TCHAR(ei::campgrants::encode(R).c_str());
	++EICampGrants::Counters().Granted;
	return true;
}
}

namespace EICampGrants
{
FCounters& Counters()
{
	static FCounters C;
	return C;
}

bool IsKel(const AEIUnit* Unit)
{
	static const int64 Merc2 = ei::script::nameId("merc2");
	return Unit && (Unit->MercNumber == 2 || Unit->ScriptId == Merc2 || Unit->MobName.Equals(TEXT("merc2"), ESearchCase::IgnoreCase));
}

int32 Chosen(const UObject* Context)
{
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Context);
	if (!Script) return -1;
	return ei::campgrants::chosen(Astral(Context), [Script](const std::string& Key)
	{
		const float V = Script->Var(Key);
		return V != 0.0f ? V : Script->Var("b.clerk" + Key.substr(7));
	});
}

bool Apply(const UObject* Context, const std::string& ScriptName, const std::string& Builtin, const FString& Skill, int32 Args, float Last, AEIUnit* Unit)
{
	const AEIPlayGameMode* Mode = Context && Context->GetWorld() ? Context->GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	const ei::campgrants::Role Role = GrantRoleOf(Context, Unit);
	ei::campgrants::Call Call;
	Call.astral = Astral(Context);
	Call.lmp = EILmp::Active(Context);
	Call.zone = Mode ? TCHAR_TO_UTF8(*Mode->CurrentZone.ToLower()) : "";
	Call.script = ScriptName;
	Call.builtin = Builtin;
	Call.skill = TCHAR_TO_UTF8(*Skill);
	Call.args = Args;
	Call.last = Last;
	const int32 Branch = Chosen(Context);
	const std::string Effect = ei::campgrants::intercept(Call, Branch, Role);
	if (Effect.empty()) return false;
	++Counters().Intercepted;
	if (Role == ei::campgrants::Role::Kel && !Unit->EnsureNpcCharacter()) return false;
	// Kir's choice reaches every campaign hero in co-op; Kel stays one companion.
	TArray<AEIUnit*> Records{Unit};
	if (Role == ei::campgrants::Role::Hero)
	{
		if (const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(Context))
		{
			for (AEIUnit* Guest : Session->GuestHeroes())
			{
				if (Guest && Guest != Unit) Records.AddUnique(Guest);
			}
		}
	}
	for (AEIUnit* U : Records)
	{
		Give(U, Branch, Role, Effect);
	}
	return true;
}

bool CatchUp(const UObject* Context, AEIUnit* GuestHero)
{
	if (!GuestHero || EILmp::Active(Context)) return false;
	const int32 Branch = Chosen(Context);
	if (Branch < 0) return false;
	ei::campgrants::Receipt R = ei::campgrants::sanitize(TCHAR_TO_UTF8(*GuestHero->CampChoice));
	// An untouched Human Hero: no grants on top of the npcs row yet.
	const bool bUntouched = GuestHero->Prototype.Equals(TEXT("Human Hero"), ESearchCase::IgnoreCase) && GuestHero->GrantStr == 0 && GuestHero->GrantDex == 0 && GuestHero->GrantInt == 0;
	ei::campgrants::Receipt Probe = R;
	const std::vector<std::string> Due = ei::campgrants::catchUp(1, Branch, Probe, bUntouched);
	bool bChanged = false;
	for (const std::string& Effect : Due)
	{
		bChanged = Give(GuestHero, Branch, ei::campgrants::Role::Hero, Effect) || bChanged;
	}
	if (bChanged)
	{
		++Counters().CaughtUp;
		UE_LOG(LogTemp, Display, TEXT("CampGrants: a guest's hero caught up with the clerk's choice %c"), TCHAR('a' + Branch));
	}
	return bChanged;
}
}
