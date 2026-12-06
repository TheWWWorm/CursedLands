#if WITH_DEV_AUTOMATION_TESTS
// AUD-49cc5c0: the wildlife and ground particles counted every unit within 55 m, on screen or not, and took any
// action lock for fighting: a script animation raised a still unit's 1.4 m scare radius to the 9 m of combat. Godot's
// _threats keeps the units near the screen and gives 9 m only to attack, hit and cast actions. The shared rule (both
// seats read a unit or a replica through EIUnitView) now reads the playing clip's .adb action and this seat's view.
#include "EIAmbientLife.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Camera/CameraTypes.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAmbientThreatsTest, "CursedLands.Campaign.Ambient.ThreatsNearViewAndFighting",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAmbientThreatsTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Data->GetGameInstance());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};

	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	if (!TestTrue(TEXT("a stock hero with its figure"), Unit && Unit->Figure)) return false;
	auto* Life = World->SpawnActor<AEIAmbientLife>();
	if (!TestNotNull(TEXT("the ambient layer"), Life)) return false;

	// The hero's own clips: a script animation (.adb action 1) and a strike (2).
	FString Special, Attack;
	if (const TArray<ei::anim::AdbClip>* Clips = Data->AdbClips(Unit->Figure->Template()))
		for (const ei::anim::AdbClip& C : *Clips)
		{
			const FString Name = UTF8_TO_TCHAR(C.name.c_str());
			if (!Unit->Figure->HasClip(Name)) continue;
			if (C.action() == 1 && Special.IsEmpty()) Special = Name;
			if (C.action() == 2 && Attack.IsEmpty()) Attack = Name;
		}
	if (!TestTrue(TEXT("a script clip and a strike clip"), !Special.IsEmpty() && !Attack.IsEmpty())) return false;

	const FVector Feet = Unit->FeetLocation();
	const ei::Vec2 Centre{float(Feet.X / 100.0), float(-Feet.Y / 100.0)};
	const auto Radius = [&](const FMinimalViewInfo* View) -> float
	{
		Life->UpdateThreatsIn(Centre, View, FMath::Tan(FMath::DegreesToRadians(30.0)), FMath::Tan(FMath::DegreesToRadians(30.0)) * 9.0 / 16.0);
		return Life->LifeThreats.empty() ? -1.0f : Life->LifeThreats[0].radius;
	};

	// A script animation: an action lock, but no fight.
	TestTrue(TEXT("the script clip plays"), Unit->PlayScriptClip(Special) > 0.0f);
	const float Scripted = Radius(nullptr);
	TestEqual(TEXT("a script animation keeps the still radius (before: 9 m)"), Scripted, 1.4f);
	// A strike: the combat radius.
	TestTrue(TEXT("the strike clip plays"), Unit->PlayScriptClip(Attack) > 0.0f);
	const float Striking = Radius(nullptr);
	TestEqual(TEXT("a strike scares from 9 m"), Striking, 9.0f);

	// The seat's view: 12 m south of the hero, a little up; looking at it, then away.
	FMinimalViewInfo View;
	View.FOV = 60.0f;
	View.Location = Feet + FVector(-1200.0, 0.0, 600.0);
	View.Rotation = (Feet - View.Location).Rotation();
	const float Seen = Radius(&View);
	View.Rotation.Yaw += 180.0f;
	const int32 Behind = (Radius(&View), int32(Life->LifeThreats.size()));
	AddInfo(FString::Printf(TEXT("%s %.1f m, %s %.1f m, in view %.1f m, behind the camera %d threats"), *Special, Scripted, *Attack, Striking, Seen, Behind));
	TestEqual(TEXT("in view it counts"), Seen, 9.0f);
	TestEqual(TEXT("behind the camera it does not (before: counted)"), Behind, 0);
	return !HasAnyErrors();
}
#endif
