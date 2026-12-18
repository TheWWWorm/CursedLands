#if WITH_DEV_AUTOMATION_TESTS
// AUD-49cc5c0: the wildlife and ground particles counted every unit within 55 m, on screen or not, and took any
// action lock for fighting: a script animation raised a still unit's 1.4 m scare radius to the 9 m of combat. Godot's
// _threats keeps the units near the screen and gives 9 m only to attack, hit and cast actions. The shared rule (both
// seats read a unit or a replica through EIUnitView) now reads the playing clip's .adb action and this seat's view.
#include "EIAmbientLife.h"
#include "EICoopReplica.h"
#include "EICoopTestSeat.h"
#include "EICoopViewWire.h"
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

	// ONE-0a97ea5: a guest reads its replicas by the same rule (before: never as fighting, so critters stayed beside a
	// strike). The hero itself is hidden here: only its replica is shown.
	constexpr int64 Entity = 41, Epoch = 3;
	auto Meta = EICoopViewWire::Capture(*Unit, Entity, 1);
	Meta.Version = 1;
	Meta.Look.Prototype = Row.Prototype;
	Meta.Look.Template = Stats.Figure;
	Meta.Look.Complexion = Stats.Complexion;
	FEICoopMotion Motion = EICoopViewWire::CaptureMotion(*Unit, Entity, Meta.Version);
	Motion.HostTime = 10.0;
	EICoopTestSeat::Set(World, NM_Client);
	ON_SCOPE_EXIT { EICoopTestSeat::Set(World, NM_Standalone); };
	auto* Replica = World->SpawnActor<AEICoopReplica>();
	if (!TestTrue(TEXT("a guest's replica of the hero"), Replica && Replica->InitializeReadView(EICoopViewWire::Decode(Meta, Epoch), Motion, 1))) return false;
	Unit->SetActorHiddenInGame(true);
	Replica->Figure->Resume(Special, 1.0f, 0.1f);
	TestEqual(TEXT("a replica's script animation keeps the still radius"), Radius(nullptr), 1.4f);
	Replica->Figure->Resume(Attack, 1.0f, 0.1f);
	TestEqual(TEXT("a replica's strike scares from 9 m too (before: 1.4 m)"), Radius(nullptr), 9.0f);
	TestEqual(TEXT("only the replica is counted"), int32(Life->LifeThreats.size()), 1);
	// A walk: 2 m/s of host poses played back, then the same place held (before: a guest's unit never counted as moving).
	FEICoopMotion Walk = Motion;
	Walk.Clip = Special;
	int64 Serial = 1;
	const auto Play = [&](int32 Poses, double Step)
	{
		for (int32 I = 0; I < Poses; ++I)
		{
			Walk.HostTime += 0.1;
			Walk.Feet.X += Step;
			Replica->ApplyViewMotion(Epoch, ++Serial, Walk);
			Replica->Tick(0.1f);
		}
	};
	Play(12, 20.0);
	TestTrue(TEXT("a walking replica is moving"), Replica->IsMoving());
	const float Walking = Radius(nullptr);
	TestTrue(FString::Printf(TEXT("and scares from further than a still one (%.1f m)"), Walking), Walking > 1.4f && Walking < 9.0f);
	Play(12, 0.0);
	TestFalse(TEXT("a replica that stopped is not"), Replica->IsMoving());
	TestEqual(TEXT("and has the still radius again"), Radius(nullptr), 1.4f);
	return !HasAnyErrors();
}
#endif
