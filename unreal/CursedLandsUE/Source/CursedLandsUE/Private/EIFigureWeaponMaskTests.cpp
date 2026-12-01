#if WITH_DEV_AUTOMATION_TESTS
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// AUD-8287463: game.exe 5341a0 reads the playing ADB record and 537cb0 hides the weapon parts when its weapon mask is
// zero (unit_model.gd _update_weapon_visibility). StartClip never looked at the record, so a held sword stayed drawn
// through unarmed clips. A unit holding a sword plays an unarmed clip (its weapon meshes go, the rest stays) and an
// armed one (they come back).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFigureWeaponMaskTest, "CursedLands.Campaign.Figure.UnarmedClipHidesWeapon",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFigureWeaponMaskTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with the original animations"), Game)) return false;
	UEIGameDataSubsystem* Data = Game->GetSubsystem<UEIGameDataSubsystem>();
	const FEIUnitStats Human = Data->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("stock human figure"), Human.bFound && !Human.Figure.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated figure world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	FEIUnitSpawn Look;
	Look.Prototype = TEXT("Human Hero");
	Look.Template = Human.Figure;
	Look.Complexion = Human.Complexion;
	Look.Weapons = {TEXT("short sword.iron")};
	const FTransform At(FRotator::ZeroRotator, FVector(0, 0, 150));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("unit"), Unit)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(At);
	Unit->ApplyStats(Human);
	if (!TestTrue(TEXT("unit holding a sword"), Unit->SetupGear(Look) && Unit->Figure)) return false;
	UEIFigureComponent& Figure = *Unit->Figure;
	TestTrue(TEXT("a world unit applies the weapon mask"), Figure.bWeaponMask);
	// One unarmed and one armed clip of this figure, from its own ADB records.
	const TArray<ei::anim::AdbClip>* Records = Data->AdbClips(Figure.Template());
	if (!TestNotNull(TEXT("the figure's ADB records"), Records)) return false;
	FString Unarmed, Armed;
	for (const ei::anim::AdbClip& C : *Records)
	{
		const FString Name = UTF8_TO_TCHAR(C.name.c_str());
		if (!Figure.HasClip(Name)) continue;
		if (!C.armed() && Unarmed.IsEmpty()) Unarmed = Name;
		if (C.armed() && Armed.IsEmpty()) Armed = Name;
	}
	if (!TestTrue(TEXT("an unarmed and an armed clip"), !Unarmed.IsEmpty() && !Armed.IsEmpty())) return false;
	const auto Visible = [&Figure]
	{
		int32 N = 0;
		for (const UStaticMeshComponent* Part : Figure.Parts()) N += Part && Part->GetVisibleFlag() ? 1 : 0;
		return N;
	};
	TestTrue(TEXT("armed clip plays"), Figure.Play(Armed, 1.0f, 0.0f, true));
	const int32 WithWeapon = Visible();
	TestFalse(TEXT("an armed clip shows the weapon"), Figure.WeaponsMasked());
	TestTrue(TEXT("unarmed clip plays"), Figure.Play(Unarmed, 1.0f, 0.0f, true));
	TestTrue(TEXT("an unarmed clip masks the weapon"), Figure.WeaponsMasked());
	TestTrue(TEXT("only the weapon's meshes go"), Visible() < WithWeapon && Visible() > 0);
	TestTrue(TEXT("armed clip again"), Figure.Play(Armed, 1.0f, 0.0f, true));
	TestFalse(TEXT("the weapon is back"), Figure.WeaponsMasked());
	TestEqual(TEXT("every part shown as before"), Visible(), WithWeapon);
	return true;
}
#endif
