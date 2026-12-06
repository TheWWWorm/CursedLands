#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-a21dc30: game.exe's stat refresh (0x524560) takes the wounded-legs speed factor (0x524060: the worst leg part,
// type 3) only for a unit whose movement kind (+0x60) is 1, walking; any other gets 1.0. Three flying races have legs
// (Ancient Curse, Shadow, Succub; units.udb locomotion 2), so a wounded Succubus kept its speed in the original and
// slowed down in ours, which took the factor for every unit with a body.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILegWoundFlierTest, "CursedLands.Campaign.Combat.FlierLegWoundsKeepSpeed",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILegWoundFlierTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
			{
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("base campaign game instance"), GI)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	// (prototype, expected: slowed by leg wounds)
	const TPair<const TCHAR*, bool> Cases[] = {{TEXT("SuccubGreyM13"), false}, {TEXT("ShadowM13"), false}, {TEXT("Human Hero"), true}};
	double X = 0.0;
	for (const auto& Case : Cases)
	{
		const FString Name = Case.Key;
		const FEIUnitStats Stats = Data->UnitStats(Name);
		if (!TestTrue(Name + TEXT(": prototype and figure"), Stats.bFound && !Stats.Figure.IsEmpty())) continue;
		FActorSpawnParameters Spawn;
		Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEIUnit* Unit = World->SpawnActor<AEIUnit>(FVector(X, 0, 200), FRotator::ZeroRotator, Spawn);
		X += 1000.0;
		if (!TestNotNull(Name + TEXT(": unit"), Unit)) continue;
		Unit->Prototype = Name;
		Unit->ApplyStats(Stats);
		FEIUnitSpawn Look;
		Look.Prototype = Name;
		Look.Template = Stats.Figure;
		Look.Complexion = Stats.Complexion;
		if (!TestTrue(Name + TEXT(": body of parts"), Unit->SetupGear(Look) && !Unit->Body.empty)) continue;
		int32 Legs = 0;
		const double Whole = Unit->GridMoveBase(false);
		for (int32 I = 0; I < int32(Unit->Body.parts.size()); ++I)
			if (Unit->Body.parts[size_t(I)].type == 3)
			{
				ei::play::hurtPart(Unit->Body, I, Unit->Body.parts[size_t(I)].max * 0.9f);
				++Legs;
			}
		if (!TestTrue(Name + TEXT(": leg parts to wound"), Legs > 0)) continue;
		const double Wounded = Unit->GridMoveBase(false);
		AddInfo(FString::Printf(TEXT("%s: locomotion %d, %d legs, leg factor %.3f, move %.4f -> %.4f"), *Name, Unit->Stats.Locomotion,
			Legs, Unit->LegFactor(), Whole, Wounded));
		if (Case.Value)
			TestTrue(Name + TEXT(": a walker slows on wounded legs"), Unit->LegFactor() < 1.0f && Wounded < Whole);
		else
			TestTrue(Name + TEXT(": a flier keeps its speed (before: slowed)"), Unit->LegFactor() == 1.0f && Wounded == Whole);
	}
	return !HasAnyErrors();
}
#endif
