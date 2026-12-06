#if WITH_DEV_AUTOMATION_TESTS
// AUD-7847dfa: a ground resident's figure stood at the authored terrain height while gfx_soft_ground draws the land
// lifted by its loose snow: in zone11 a snow mouse at EI (53.62, 12.28) stood 0.2 m inside the drawn snow. Godot keeps
// the authored height for the walk and puts the figure on the drawn surface (ambient_ground.gd elevation). The figure
// now stands on AEIMapActor::DrawnGroundAtEI (the CL-226 drawn land); a bird in the air keeps its height.
#include "EIAmbientLife.h"
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAmbientSnowGroundTest, "CursedLands.Campaign.Ambient.ResidentsStandOnDrawnSnow",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAmbientSnowGroundTest::RunTest(const FString& Parameters)
{
	FString Root;
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Root = Data->CampaignRoot();
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestTrue(TEXT("the base campaign's data"), !Root.IsEmpty() && GI)) return false;
	const int32 OldSoft = EIOptions::Get("gfx_soft_ground");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_soft_ground", OldSoft); };
	EIOptions::Set("gfx_soft_ground", 1);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };  // the snowfield's land, no objects
	FString Failure;
	if (!Map->LoadMap(Root, TEXT("zone11"), TEXT("zone11"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	auto* Life = World->SpawnActor<AEIAmbientLife>();
	if (!TestNotNull(TEXT("the ambient layer"), Life)) return false;
	Life->Setup(Map, TEXT("zone11"));

	ei::ambient::Resident Mouse;
	Mouse.kind = "snowmouse";
	Mouse.point = {53.62137f, 12.27553f, Map->HeightAtEI(53.62137f, 12.27553f)};
	const float Drawn = Map->DrawnGroundAtEI(Mouse.point.x, Mouse.point.y, Mouse.point.z);
	const FVector At = Life->CritterPoint(Mouse);
	AddInfo(FString::Printf(TEXT("authored %.4f m, drawn snow %.4f m, figure %.4f m"), Mouse.point.z, Drawn, At.Z / 100.0));
	TestTrue(TEXT("the snow is drawn lifted here"), Drawn - Mouse.point.z > 0.1f);
	TestTrue(TEXT("the mouse stands on the drawn snow (before: 0.2 m inside it)"), FMath::IsNearlyEqual(float(At.Z / 100.0), Drawn, 1e-3f));
	TestTrue(TEXT("at its own place"), FMath::IsNearlyEqual(float(At.X / 100.0), Mouse.point.x, 1e-3f) && FMath::IsNearlyEqual(float(-At.Y / 100.0), Mouse.point.y, 1e-3f));

	ei::ambient::Resident Bird = Mouse;
	Bird.kind = "bird";
	Bird.point.z += 6.0f;
	TestTrue(TEXT("a bird in the air keeps its height"), FMath::IsNearlyEqual(float(Life->CritterPoint(Bird).Z / 100.0), Bird.point.z, 1e-3f));
	return !HasAnyErrors();
}
#endif
