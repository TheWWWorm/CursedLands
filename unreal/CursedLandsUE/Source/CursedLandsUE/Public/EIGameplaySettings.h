#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "EIGameplaySettings.generated.h"

// The remake's gameplay options (game_data.gd OPTIONS) as project settings
// (Config/DefaultGame.ini, [/Script/CursedLandsUE.EIGameplaySettings]; the
// editor's Project Settings > Game > Cursed Lands gameplay), each with a
// command-line override for test runs. The player's options screen is not
// ported; the option texts come in EN/RU/DE from RemakeText.
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Cursed Lands gameplay"))
class CURSEDLANDSUE_API UEIGameplaySettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	// "armor_formula": 0 Original (armour can absorb all damage), 1 20%
	// minimum damage (natural and worn armour absorb at most 80 % of each
	// incoming damage type, blows and spells). -EIArmorFormula=<0|1>.
	UPROPERTY(Config, EditAnywhere, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	int32 ArmorFormula = 0;

	// "sp_full_xp": 0 Original rules (kill and quest experience divided equally
	// among the living party), 1 Full for everyone (each member the whole
	// reward), 2 Full for main hero (Zak the whole reward, companions their
	// equal share). -EISpFullXp=<0|1|2>.
	UPROPERTY(Config, EditAnywhere, Category = "Rules", meta = (ClampMin = "0", ClampMax = "2"))
	int32 SpFullXp = 0;
	// "revive" (game/revive.gd, on by default in the remake): 1 a living hero
	// or companion can tend a fallen party member for 5 s and it gets up
	// with 1 health; 0 as the original, the dead stay dead. -EIRevive=<0|1>.
	UPROPERTY(Config, EditAnywhere, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	int32 Revive = 1;
	// "character_buff_icons" (ui/unit_panel.gd, on by default): the unit
	// panel's general view shows the effects' icons with their seconds left.
	// -EIBuffIcons=<0|1>.
	UPROPERTY(Config, EditAnywhere, Category = "Interface", meta = (ClampMin = "0", ClampMax = "1"))
	int32 CharacterBuffIcons = 1;
	// "sp_death_notice" (on by default): at the main hero's death, while
	// companions live on, the game-over notice at the top (Load, Main menu,
	// Hide); 0 as the original, nothing until the party leaves the area.
	// -EIDeathNotice=<0|1>.
	UPROPERTY(Config, EditAnywhere, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	int32 DeathNotice = 1;
	// "merc_travel" (off by default): 1 a hired companion's story farewell
	// (topic n10, the teleports' gate) keeps its record, and it deploys with
	// the party in the next zone; 0 the original regional rule (it leaves).
	// -EIMercTravel=<0|1>.
	UPROPERTY(Config, EditAnywhere, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	int32 MercTravel = 0;
	// "mechanism_motion" (levers.gd LeverSystem._fast): 0 Fast drop, moving
	// drawbridges lower in at most 330 ms and open only when down; 1 Original
	// timing. -EIMechanismMotion=<0|1>.
	UPROPERTY(Config, EditAnywhere, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	int32 MechanismMotion = 0;

	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	// The option as the game uses it (the override, else the setting).
	static int32 ArmorFormulaNow();
	// Combat.armor_minimum's share of the incoming damage (0.2 or 0).
	static float ArmorMinimumFraction();
	// The option's label, choice (0, 1) and help in the current language.
	static FString ArmorFormulaLabel();
	static FString ArmorFormulaChoice(int32 Value);
	static FString ArmorFormulaHelp();
	static int32 SpFullXpNow();
	static int32 ReviveNow();
	static bool FieldReviveAllowed(const UObject* Context);
	static FString ReviveLabel();
	static FString ReviveHelp();
	static int32 BuffIconsNow();
	static FString BuffIconsLabel();
	static FString BuffIconsHelp();
	// "Off" / "On" of the two-way options.
	static FString OnOffChoice(int32 Value);
	static int32 DeathNoticeNow();
	static int32 MercTravelNow();
	static FString MercTravelLabel();
	static FString MercTravelHelp();
	static int32 MechanismMotionNow();
	static FString MechanismMotionLabel();
	static FString MechanismMotionChoice(int32 Value);
	static FString MechanismMotionHelp();
	static FString DeathNoticeLabel();
	static FString DeathNoticeHelp();
	static FString SpFullXpLabel();
	static FString SpFullXpChoice(int32 Value);
	static FString SpFullXpHelp();
};
