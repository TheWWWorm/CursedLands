#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopGuestTypes.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitPanelDetails.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// PAR-274086e: the original's Attributes page (PaintUnitInfo, ei-rebuild ui_hud_side.cpp:1290-1306) prints the damage
// of GetAttackParams: a named unit's held weapon's range, scaled by the damage effects (Strength, Weakness) at least 1
// (combat.cpp:308-353, unit_vitals.cpp:309-311), the range every blow samples. The port printed the prototype's
// unbuffed stats, so a hero under Strength saw the old range while each blow dealt the scaled one. The panel and the
// blow now read one range (AEIUnit::BlowDamageRange); the details are built once and sent to a guest as they are.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPanelDamageTest, "CursedLands.Campaign.Hud.PanelDamageFollowsEffects",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPanelDamageTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
			{
				auto* Candidate = UEIGameDataSubsystem::Get(Existing);
				if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
				{
					Game = Existing->GetGameInstance();
					Data = Candidate;
					break;
				}
			}
	if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;

	// A monster prototype with a damage range of whole points (min 2 or more, so Weakness has room below it).
	FString Prototype;
	FEIUnitStats S;
	for (const ei::DbRow& Proto : Data->Game().db->table("monster_prototypes"))
	{
		const FString Name = UTF8_TO_TCHAR(ei::Database::text(Proto, "name").c_str());
		if (Name.IsEmpty() || Data->Game().db->find("npcs", TCHAR_TO_UTF8(*Name))) continue;
		const FEIUnitStats Candidate = Data->UnitStats(Name, false);
		if (Candidate.bFound && !Candidate.Figure.IsEmpty() && Candidate.DamageMin >= 2.0f && Candidate.DamageMax > Candidate.DamageMin + 1.0f)
		{
			Prototype = Name;
			S = Candidate;
			break;
		}
	}
	if (!TestFalse(TEXT("a prototype with a damage range"), Prototype.IsEmpty())) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	World->InitializeActorsForPlay(FURL());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	FEIUnitSpawn Row;
	Row.Prototype = Prototype;
	Row.Name = TEXT("scout");
	Row.Template = S.Figure;
	Row.Texture = TEXT("default0");
	Row.Complexion = S.Complexion;
	Row.Side = 1;
	Row.Nid = 4243;
	AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
	if (!TestNotNull(TEXT("the unit"), Unit)) return false;

	const FEICoopPanelAttributes Plain = EIBuildPanelDetails(*Unit, false).Attributes;
	TestEqual(TEXT("unbuffed: the prototype's minimum"), Plain.DamageMin, int32(S.DamageMin));
	TestEqual(TEXT("unbuffed: the prototype's maximum"), Plain.DamageMax, int32(S.DamageMax));

	// Strength x 2: the line doubles, as each blow does.
	ei::spells::Buff Strong;
	Strong.ticks = 100;
	Strong.dmgMul = 2.0f;
	Unit->AddBuff("strength", Strong);
	const FEICoopPanelAttributes Buffed = EIBuildPanelDetails(*Unit, false).Attributes;
	TestEqual(TEXT("under Strength the minimum is scaled (before: unbuffed)"), Buffed.DamageMin, int32(FMath::Max(1.0f, S.DamageMin * 2.0f)));
	TestEqual(TEXT("under Strength the maximum is scaled (before: unbuffed)"), Buffed.DamageMax, int32(FMath::Max(1.0f, S.DamageMax * 2.0f)));

	// Weakness to a tenth: at least 1, the blow's floor.
	Unit->Buffs.clear();
	ei::spells::Buff Weak;
	Weak.ticks = 100;
	Weak.dmgMul = 0.01f;
	Unit->AddBuff("weakness", Weak);
	const FEICoopPanelAttributes Weakened = EIBuildPanelDetails(*Unit, false).Attributes;
	TestEqual(TEXT("under Weakness at least 1 (minimum)"), Weakened.DamageMin, 1);
	TestEqual(TEXT("under Weakness at least 1 (maximum)"), Weakened.DamageMax, 1);

	// The panel's range is the blow's (one rule).
	float Min = 0, Max = 0;
	TArray<float> Types;
	Unit->ShownDamageRange(Min, Max, Types);
	TestEqual(TEXT("the panel reads ShownDamageRange"), Weakened.DamageMax, int32(Max));
	return !HasAnyErrors();
}
#endif
