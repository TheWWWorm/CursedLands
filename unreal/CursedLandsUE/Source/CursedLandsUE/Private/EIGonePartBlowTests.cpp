#if WITH_DEV_AUTOMATION_TESTS
// ACC-24b89a2: a blow at a body part already gone. game.exe 5254b0 wears the attacker's weapon by what the target's
// natural protection stopped before 525070 refuses the severed part, and 553f40 then answers the 0 as a stopped blow
// (the diplomacy hit, the victim's alert and call for help). The port returned with no wear and no answer.
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGonePartBlowTest, "CursedLands.Campaign.Combat.GonePartBlowWearsAndAnswers",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGonePartBlowTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("open campaign data"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	World->InitializeActorsForPlay(FURL());
	UEIHostilitySubsystem* Hostility = UEIHostilitySubsystem::Get(World);
	if (!TestNotNull(TEXT("hostility"), Hostility)) return false;

	FEIUnitSpawn Body;
	Body.Prototype = TEXT("Human Hero");
	Body.Template = Data->UnitStats(Body.Prototype).Figure;
	Body.Texture = TEXT("default0");
	Body.Location = FVector(0, 0, 0);
	Body.Side = 0;
	AEIUnit* Attacker = AEIPlayGameMode::SpawnUnitIn(World, Body, true);
	Body.Location = FVector(150, 0, 0);
	Body.Side = 1;
	AEIUnit* Victim = AEIPlayGameMode::SpawnUnitIn(World, Body, false);
	if (!TestTrue(TEXT("attacker and victim"), Attacker && Victim)) return false;
	AEIUnitAI* AttackerAI = Cast<AEIUnitAI>(Attacker->GetController());
	if (!TestNotNull(TEXT("attacker controller"), AttackerAI)) return false;
	Attacker->Weapons = {TEXT("unique sword.steel")};
	Attacker->WeaponWear.Init(0.0f, 1);
	Attacker->WeaponSlots.Reset();
	Attacker->RefreshEquipment();
	if (!TestFalse(TEXT("a body with parts"), Victim->Body.empty)) return false;
	Victim->Stats.Armour.Init(0.0f, 7);
	Victim->Stats.Armour[2] = 4.0f;  // natural protection against the blow's type
	Victim->Body.parts[2].state = 1;  // the left arm is gone
	const float HpBefore = Victim->HP;
	const int32 CallsBefore = Hostility->HelpCalls;
	std::array<float, 7> Types{};
	Types[2] = 1.0f;
	AEIUnitAI::ApplyLandedHit(AttackerAI, Victim, 20.0f, Types, 2, false, 1.0f, FVector(1, 0, 0));
	TestEqual(TEXT("the blow counts as aimed at a gone part"), AttackerAI->AimGoneBlows, 1);
	TestEqual(TEXT("nothing is damaged"), Victim->HP, HpBefore);
	TestTrue(TEXT("the weapon wears by what the natural protection stopped (before: none)"), Attacker->WearTaken > 0.0f);
	TestTrue(TEXT("the victim answers the blow: it calls for help (before: no answer)"), Hostility->HelpCalls > CallsBefore);
	return !HasAnyErrors();
}

// PAR-0d7af67: an unaimed swing's part is drawn when the swing is planned (game.exe 0x54f970, only from the plan
// builders; FinishAction and DeliverAttack never draw it) and the blow keeps it. A part severed between the plan and
// the impact takes nothing; before, the port drew at impact and always struck an intact part.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPlannedPartTest, "CursedLands.Campaign.Combat.PlannedPartSevered",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPlannedPartTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("open campaign data"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	World->InitializeActorsForPlay(FURL());
	FEIUnitSpawn Body;
	Body.Prototype = TEXT("Human Hero");
	Body.Template = Data->UnitStats(Body.Prototype).Figure;
	Body.Texture = TEXT("default0");
	Body.Side = 0;
	AEIUnit* Attacker = AEIPlayGameMode::SpawnUnitIn(World, Body, true);
	Body.Location = FVector(150, 0, 0);
	Body.Side = 1;
	AEIUnit* Victim = AEIPlayGameMode::SpawnUnitIn(World, Body, false);
	if (!TestTrue(TEXT("attacker and victim"), Attacker && Victim)) return false;
	AEIUnitAI* AI = Cast<AEIUnitAI>(Attacker->GetController());
	if (!TestNotNull(TEXT("attacker controller"), AI) || !TestFalse(TEXT("a body with parts"), Victim->Body.empty)) return false;
	// The swing is planned: it lands, unaimed, and its damage and part are committed now.
	AI->bBlowLands = true;
	AI->BlowAim = -1;
	AI->BlowDamage = AI->SampleBlowDamage(false);
	AI->BlowDamage.Raw = FMath::Max(AI->BlowDamage.Raw, 10.0f);
	AI->DrawCommittedPart(Victim);
	const int32 Planned = AI->BlowDamage.Part;
	if (!TestTrue(TEXT("the planned swing keeps a part"), Planned >= 0 && Planned < 6)) return false;
	// Another blow severs that part before this one lands.
	Victim->Body.parts[size_t(Planned)].state = 1;
	const float HpBefore = Victim->HP;
	AI->bRollCarried = true;
	AI->bCarriedLands = true;
	AI->CarriedAim = -1;
	AI->LandBlow(Victim, -1.0f, false, &AI->BlowDamage);
	TestEqual(TEXT("PAR-0d7af67: the severed planned part takes nothing (before: an intact part was drawn at impact)"),
		Victim->HP, HpBefore);
	TestEqual(TEXT("the blow is the planned part's, not an aimed one"), AI->PlannedPartGoneBlows, 1);
	TestEqual(TEXT("no aimed blow is counted"), AI->AimGoneBlows, 0);
	// With the part intact the same committed blow lands on it.
	Victim->Body.parts[size_t(Planned)].state = 3;
	AI->LandBlow(Victim, -1.0f, false, &AI->BlowDamage);
	TestTrue(TEXT("an intact planned part takes the blow"), Victim->HP < HpBefore);
	TestEqual(TEXT("on the planned part"), AI->LastHitPart, Planned);
	return !HasAnyErrors();
}
#endif
