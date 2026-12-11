#include "EIGameplaySettings.h"

#include "EIFormats.h"
#include "EILmp.h"
#include "EIOptions.h"
#include "EIText.h"
#include "Misc/CommandLine.h"

int32 UEIGameplaySettings::ArmorFormulaNow()
{
	int32 Value = GetDefault<UEIGameplaySettings>()->ArmorFormula;
	EIOptions::Override("armor_formula", Value);  // the player's Options screen
	FParse::Value(FCommandLine::Get(), TEXT("EIArmorFormula="), Value);
	return FMath::Clamp(Value, 0, 1);
}

float UEIGameplaySettings::ArmorMinimumFraction()
{
	return ei::play::armorMinimumFraction(ArmorFormulaNow());
}

FString UEIGameplaySettings::ArmorFormulaLabel()
{
	return EIText::T(TEXT("Armour formula"));
}

FString UEIGameplaySettings::ArmorFormulaChoice(int32 Value)
{
	return EIText::T(Value == 1 ? TEXT("20% minimum damage") : TEXT("Original"));
}

int32 UEIGameplaySettings::SpFullXpNow()
{
	int32 Value = GetDefault<UEIGameplaySettings>()->SpFullXp;
	EIOptions::Override("sp_full_xp", Value);
	FParse::Value(FCommandLine::Get(), TEXT("EISpFullXp="), Value);
	return FMath::Clamp(Value, 0, 2);
}

int32 UEIGameplaySettings::ReviveNow()
{
	int32 Value = GetDefault<UEIGameplaySettings>()->Revive;
	EIOptions::Override("revive", Value);
	FParse::Value(FCommandLine::Get(), TEXT("EIRevive="), Value);
	return FMath::Clamp(Value, 0, 1);
}

bool UEIGameplaySettings::FieldReviveAllowed(const UObject* Context)
{
	return ReviveNow() == 1 && !EILmp::Active(Context);
}

FString UEIGameplaySettings::ReviveLabel()
{
	return EIText::T(TEXT("Companions can revive the hero"));
}

FString UEIGameplaySettings::ReviveHelp()
{
	return EIText::T(TEXT("Select a living hero or companion and click a fallen party member (your hero, another player's hero or a hired companion): they walk to the body and tend it for 5 seconds, and it gets up with 1 health. Another order stops it; there is no other limit, but it is slow in a fight. Party bodies stay where they fell. Co-op: fallen heroes wait for help instead of rising after 5 seconds, and the party cannot leave the area until they are helped up. Off: as the original, the dead stay dead."));
}

int32 UEIGameplaySettings::BuffIconsNow()
{
	int32 Value = GetDefault<UEIGameplaySettings>()->CharacterBuffIcons;
	EIOptions::Override("character_buff_icons", Value);
	FParse::Value(FCommandLine::Get(), TEXT("EIBuffIcons="), Value);
	return FMath::Clamp(Value, 0, 1);
}

FString UEIGameplaySettings::BuffIconsLabel()
{
	return EIText::T(TEXT("Character buff icons"));
}

FString UEIGameplaySettings::BuffIconsHelp()
{
	return EIText::T(TEXT("Show active effect icons with remaining seconds in a vertical stack at the top right of the character's general view."));
}

int32 UEIGameplaySettings::MercTravelNow()
{
	int32 Value = GetDefault<UEIGameplaySettings>()->MercTravel;
	EIOptions::Override("merc_travel", Value);
	FParse::Value(FCommandLine::Get(), TEXT("EIMercTravel="), Value);
	return FMath::Clamp(Value, 0, 1);
}

int32 UEIGameplaySettings::MechanismMotionNow()
{
	int32 Value = GetDefault<UEIGameplaySettings>()->MechanismMotion;
	EIOptions::Override("mechanism_motion", Value);
	FParse::Value(FCommandLine::Get(), TEXT("EIMechanismMotion="), Value);
	return FMath::Clamp(Value, 0, 1);
}

FString UEIGameplaySettings::MechanismMotionLabel()
{
	return EIText::T(TEXT("Drawbridge motion"));
}

FString UEIGameplaySettings::MechanismMotionChoice(int32 Value)
{
	return EIText::T(Value == 1 ? TEXT("Original timing") : TEXT("Fast drop"));
}

FString UEIGameplaySettings::MechanismMotionHelp()
{
	return EIText::T(TEXT("Fast drop lowers moving drawbridges in at most 330 ms of game time; physical access opens only when lowering finishes. Original timing keeps the original motion and immediate physical access. The host's setting applies in co-op."));
}

FString UEIGameplaySettings::MercTravelLabel()
{
	return EIText::T(TEXT("Mercenaries travel between regions"));
}

FString UEIGameplaySettings::MercTravelHelp()
{
	return EIText::T(TEXT("Hired companions stay with their owner when the party travels to another allod or region. The host's setting applies in co-op. Off: the original regional companion rule."));
}

int32 UEIGameplaySettings::DeathNoticeNow()
{
	int32 Value = GetDefault<UEIGameplaySettings>()->DeathNotice;
	EIOptions::Override("sp_death_notice", Value);
	FParse::Value(FCommandLine::Get(), TEXT("EIDeathNotice="), Value);
	return FMath::Clamp(Value, 0, 1);
}

FString UEIGameplaySettings::DeathNoticeLabel()
{
	return EIText::T(TEXT("Game-over notice at the hero's death"));
}

FString UEIGameplaySettings::DeathNoticeHelp()
{
	return EIText::T(TEXT("Single player: when your main hero dies, the game-over sound plays at once and a small notice appears at the top of the screen, with Load, Main menu and Hide. The game is not paused and your companions fight on; leaving the area still ends the game. Off: nothing appears until the party tries to leave the area. (In the original, the hero's death ends the game at once.)"));
}

FString UEIGameplaySettings::OnOffChoice(int32 Value)
{
	return EIText::T(Value == 1 ? TEXT("On") : TEXT("Off"));
}

FString UEIGameplaySettings::SpFullXpLabel()
{
	return EIText::T(TEXT("Experience distribution"));
}

FString UEIGameplaySettings::SpFullXpChoice(int32 Value)
{
	// XpRules.CHOICES
	return EIText::T(Value == 1 ? TEXT("Full for everyone") : Value == 2 ? TEXT("Full for main hero") : TEXT("Original rules"));
}

FString UEIGameplaySettings::SpFullXpHelp()
{
	return EIText::T(TEXT("Original: divide experience equally among eligible party members. Full for everyone: each member gets the whole reward. Full for main hero: Zak gets the whole reward; companions keep their normal share. Revivable companions remain eligible."));
}

FString UEIGameplaySettings::ArmorFormulaHelp()
{
	return EIText::T(TEXT("Original armour can absorb all damage. The optional formula limits total natural and worn armour absorption to 80%, leaving at least 20% of each incoming damage type. Applies to attacks and spells. The host controls this rule."));
}
