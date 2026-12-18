#if WITH_DEV_AUTOMATION_TESTS
// CL-542, AUD-b8271d9: the water contacts gathered the host's units and a guest's replicas in two loops, the host with
// the capsule's radius and a guest with the record's, and neither left out a dead or fogged body. A hidden wader kept
// a fading row, the fading rows could fill all 16 and push a newly admitted wader past the uploaded rows, and every
// row, fading ones too, stamped the wave field. Now one EIUnitView walk feeds both seats (water_interaction.gd
// shown(), figure_radius): an unshown owner leaves at once, a new wader takes a fading row when all are used, and only
// the admitted waders stamp the waves. Stock heroes in zone8's water.
#include "EICoopReplica.h"
#include "EICoopTestSeat.h"
#include "EICoopViewWire.h"
#include "EIFigureComponent.h"
#include "EIFormats_waterfall.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterContactsShownTest, "CursedLands.Rendering.Water.ContactsFollowTheShownWaders",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWaterContactsShownTest::RunTest(const FString& Parameters)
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
	const int32 OldWater = EIOptions::Get("gfx_water"), OldInteraction = EIOptions::Get("gfx_water_interaction");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("gfx_water", OldWater);
		EIOptions::Set("gfx_water_interaction", OldInteraction);
	};
	EIOptions::Set("gfx_water", 1);
	EIOptions::Set("gfx_water_interaction", 1);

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
	APlayerController* PC = World->SpawnActor<APlayerController>();
	// An isolated world starts no camera for its controller (no game mode): give it one.
	if (PC && !PC->PlayerCameraManager)
	{
		PC->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
		if (PC->PlayerCameraManager) PC->PlayerCameraManager->InitializeFor(PC);
	}
	// The world's player list (UWorld::GetFirstPlayerController, which the contacts read) gets it too.
	if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
	if (!TestTrue(TEXT("the world's player and its camera"), PC && PC->PlayerCameraManager && World->GetFirstPlayerController() == PC)) return false;
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };  // the canyon's land and water, no objects
	FString Failure;
	if (!Map->LoadMap(Data->CampaignRoot(), TEXT("zone8"), TEXT("zone8"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}

	// A wading spot 0.5 m or more deep, the camera 20 m off it, 4 m up, looking at it. Every place of the 4 x 4 crowd
	// (below) is in the drawn water at that level (AUD-6bb614f: the wake follows the drawn surface, and a crowd row on
	// a shore slope beside the spot stands clear of it).
	const ei::Terrain* T = Map->TerrainData();
	const int32 W = T->sectorsX * 32, H = T->sectorsY * 32;
	const std::array<bool, 64> NoLava{};
	const ei::falls::Surface Drawn(*T, NoLava, std::vector<float>(64, 0.0f));
	const auto CrowdWades = [&](float X, float Y, float Level)
	{
		for (int32 I = 0; I < 16; ++I)
		{
			const ei::falls::SurfaceHit Hit = Drawn.sample({X + float(I % 4) * 0.6f, Y - (float(I / 4) * 0.6f - 0.9f)});
			if (!Hit.valid || FMath::Abs(Hit.height - Level) > 0.05f) return false;
		}
		return true;
	};
	FVector Spot(-1.0);
	for (int32 Y = 2; Y < H - 2 && Spot.X < 0.0; ++Y)
		for (int32 X = 2; X < W - 2; ++X)
		{
			const size_t At = size_t(Y) * size_t(W) + size_t(X);
			if (FMath::IsFinite(T->water[At]) && T->waterMat[At] != 255 && T->water[At] - T->heightAt(X + 0.5f, Y + 0.5f) > 0.5f
				&& CrowdWades(X + 0.5f, Y + 0.5f, T->water[At]))
			{
				Spot = FVector(X + 0.5, Y + 0.5, T->water[At]);
				break;
			}
		}
	if (!TestTrue(TEXT("a wading spot"), Spot.X >= 0.0)) return false;
	const FVector Wade(Spot.X * 100.0, -Spot.Y * 100.0, Spot.Z * 100.0);
	FMinimalViewInfo POV;
	POV.FOV = 60.0f;
	POV.Location = Wade + FVector(-2000.0, 0.0, 400.0);
	POV.Rotation = (Wade - POV.Location).Rotation();
	PC->PlayerCameraManager->SetCameraCachePOV(POV);

	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	TArray<AEIUnit*> Crowd;
	const auto Place = [&](AEIUnit* Unit, int32 I) { Unit->SetActorLocation(Wade + FVector(double(I % 4) * 60.0, double(I / 4) * 60.0 - 90.0, 0.0)); };
	for (int32 I = 0; I < 16; ++I)
	{
		AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
		if (!Unit || !Unit->Figure) break;
		Place(Unit, I);
		Crowd.Add(Unit);
	}
	if (!TestEqual(TEXT("sixteen stock heroes"), Crowd.Num(), 16)) return false;
	const float Frame = 0.05f;

	// The radius is the figure's own (figure_radius x 0.6), on every seat.
	Map->UpdateContacts(Frame);
	const ei::water::Contact* First = Map->Contacts.Find(Crowd[0]);
	if (!TestNotNull(TEXT("the crowd wades"), First)) return false;
	const float Want = FMath::Clamp(Crowd[0]->Figure->FigureRadius * 0.6f, 0.06f, 1.5f);
	AddInfo(FString::Printf(TEXT("%d contacts; radius %.3f m, the figure's %.3f m, the capsule's %.3f m"), Map->Contacts.Num(), First->radius,
		Want, Crowd[0]->GetCapsuleComponent()->GetScaledCapsuleRadius() / 100.0f * 0.6f));
	TestEqual(TEXT("sixteen contacts"), Map->Contacts.Num(), 16);
	TestTrue(TEXT("the figure's radius (before: the capsule's)"), FMath::IsNearlyEqual(First->radius, Want, 1e-3f));

	// The crowd wades a second (full presence), then walks out of the water: sixteen fading rows. A new wader
	// still gets one, and alone stamps the waves.
	for (int32 I = 0; I < 20; ++I) Map->UpdateContacts(Frame);
	for (AEIUnit* Unit : Crowd) Unit->SetActorLocation(Unit->GetActorLocation() + FVector(0.0, 0.0, 5000.0));
	Map->UpdateContacts(Frame);
	TestEqual(TEXT("sixteen fading rows"), Map->Contacts.Num(), 16);
	AEIUnit* Newcomer = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
	if (!TestTrue(TEXT("a newcomer"), Newcomer && Newcomer->Figure)) return false;
	Place(Newcomer, 5);
	Map->UpdateContacts(Frame);
	AddInfo(FString::Printf(TEXT("after the crowd left: %d rows, newcomer %s, %d inputs"), Map->Contacts.Num(),
		Map->Contacts.Contains(Newcomer) ? TEXT("in") : TEXT("out"), Map->ContactInputs.Num()));
	TestTrue(TEXT("the newcomer has a row"), Map->Contacts.Contains(Newcomer));
	TestTrue(TEXT("within the 16 rows (before: 17, past the uploaded rows)"), Map->Contacts.Num() <= ei::water::MaxUnits);
	TestTrue(TEXT("only the admitted wader stamps the waves"), Map->ContactInputs.Num() == 1 && Map->ContactInputs.Contains(Newcomer));

	// The newcomer dies in the water: its row goes at once.
	Newcomer->KillBy(nullptr);
	Map->UpdateContacts(Frame);
	TestFalse(TEXT("a dead wader has no contact (before: admitted as fresh)"), Map->Contacts.Contains(Newcomer));

	// One of the crowd wades back in and is hidden: its row goes at once, no fading row.
	Place(Crowd[1], 1);
	Map->UpdateContacts(Frame);
	TestTrue(TEXT("it wades again"), Map->ContactInputs.Contains(Crowd[1]));
	Crowd[1]->SetActorHiddenInGame(true);
	Map->UpdateContacts(Frame);
	TestFalse(TEXT("a hidden wader leaves no fading row (before: it faded on)"), Map->Contacts.Contains(Crowd[1]));

	// AUD-896b6f3: on a guest the waders are replicas, not characters: one disturbs the water as the host's unit does.
	Place(Crowd[2], 2);
	constexpr int64 Entity = 41, Epoch = 3;
	auto Meta = EICoopViewWire::Capture(*Crowd[2], Entity, 1);
	Meta.Version = 1;
	Meta.Look.Prototype = Row.Prototype;
	Meta.Look.Template = Stats.Figure;
	Meta.Look.Complexion = Stats.Complexion;
	const FEICoopMotion Motion = EICoopViewWire::CaptureMotion(*Crowd[2], Entity, Meta.Version);
	Crowd[2]->SetActorLocation(Crowd[2]->GetActorLocation() + FVector(0.0, 0.0, 5000.0));
	EICoopTestSeat::Set(World, NM_Client);
	ON_SCOPE_EXIT { EICoopTestSeat::Set(World, NM_Standalone); };
	auto* Replica = World->SpawnActor<AEICoopReplica>();
	if (!TestTrue(TEXT("a guest's replica in the water"), Replica && Replica->InitializeReadView(EICoopViewWire::Decode(Meta, Epoch), Motion, 1))) return false;
	Map->UpdateContacts(Frame);
	TestTrue(TEXT("the replica has a contact (before: only characters did)"), Map->Contacts.Contains(Replica));
	TestTrue(TEXT("and stamps the waves"), Map->ContactInputs.Contains(Replica));
	Replica->SetActorHiddenInGame(true);
	Map->UpdateContacts(Frame);
	TestFalse(TEXT("a hidden replica leaves no fading row"), Map->Contacts.Contains(Replica));
	return !HasAnyErrors();
}
// AUD-1e4212b (water_interaction.gd: a frame over 0.5 s clears the contact and wave history) and AUD-2f86e83
// (water_wave_field.gd: changed material levels invalidate the field): one wader in zone8's water.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterFloodAndLongFrameTest, "CursedLands.Rendering.Water.FloodAndLongFrame",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIWaterFloodAndLongFrameTest::RunTest(const FString& Parameters)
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
    const int32 OldWater = EIOptions::Get("gfx_water"), OldInteraction = EIOptions::Get("gfx_water_interaction"), OldWaves = EIOptions::Get("gfx_water_waves");
    ON_SCOPE_EXIT
    {
        EIOptions::Set("gfx_water", OldWater);
        EIOptions::Set("gfx_water_interaction", OldInteraction);
        EIOptions::Set("gfx_water_waves", OldWaves);
    };
    EIOptions::Set("gfx_water", 1);
    EIOptions::Set("gfx_water_interaction", 1);
    EIOptions::Set("gfx_water_waves", 1);

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Data->GetGameInstance());
    ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    APlayerController* PC = World->SpawnActor<APlayerController>();
    if (PC && !PC->PlayerCameraManager)
    {
        PC->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
        if (PC->PlayerCameraManager) PC->PlayerCameraManager->InitializeFor(PC);
    }
    if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
    if (!TestTrue(TEXT("the world's player and its camera"), PC && PC->PlayerCameraManager && World->GetFirstPlayerController() == PC)) return false;
    auto* Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map actor"), Map)) return false;
    Map->bWind = false;
    Map->SceneryFactory = [] { return ei::Mob(); };
    FString Failure;
    if (!Map->LoadMap(Data->CampaignRoot(), TEXT("zone8"), TEXT("zone8"), false, false, Failure))
    {
        AddError(Failure);
        return false;
    }
    if (!TestTrue(TEXT("the map built its wave field (gfx_water_waves on)"), Map->bWaterWaves)) return false;

    // A wading spot: three neighbouring cells in one liquid at one level, 0.5 m or more deep.
    const ei::Terrain* T = Map->TerrainData();
    const int32 W = T->sectorsX * 32, H = T->sectorsY * 32;
    const auto Deep = [&](int32 X, int32 Y, float& Level, int32& Mat)
    {
        const size_t At = size_t(Y) * size_t(W) + size_t(X);
        if (!FMath::IsFinite(T->water[At]) || T->waterMat[At] == 255 || T->water[At] - T->heightAt(X + 0.5f, Y + 0.5f) <= 0.5f) return false;
        Level = T->water[At];
        Mat = T->waterMat[At];
        return true;
    };
    FVector Spot(-1.0);
    int32 Material = -1;
    for (int32 Y = 2; Y < H - 2 && Material < 0; ++Y)
        for (int32 X = 2; X < W - 4; ++X)
        {
            float L0 = 0, L1 = 0, L2 = 0;
            int32 M0 = -1, M1 = -1, M2 = -1;
            if (Deep(X, Y, L0, M0) && Deep(X + 1, Y, L1, M1) && Deep(X + 2, Y, L2, M2) && M0 == M1 && M1 == M2
                && FMath::Abs(L0 - L1) < 0.01f && FMath::Abs(L1 - L2) < 0.01f)
            {
                Spot = FVector(X + 0.5, Y + 0.5, L0);
                Material = M0;
                break;
            }
        }
    if (!TestTrue(TEXT("a wading spot with two metres of the same water beside it"), Material >= 0)) return false;
    const FVector Wade(Spot.X * 100.0, -Spot.Y * 100.0, Spot.Z * 100.0);
    FMinimalViewInfo POV;
    POV.FOV = 60.0f;
    POV.Location = Wade + FVector(-2000.0, 0.0, 400.0);
    POV.Rotation = (Wade - POV.Location).Rotation();
    PC->PlayerCameraManager->SetCameraCachePOV(POV);

    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    const auto Stats = Data->UnitStats(Row.Prototype);
    Row.Template = Stats.Figure;
    Row.Complexion = Stats.Complexion;
    Row.Texture = TEXT("default0");
    AEIUnit* Wader = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    if (!TestTrue(TEXT("a stock hero with its figure"), Wader && Wader->Figure)) return false;
    Wader->SetActorLocation(Wade);
    const float Frame = 0.05f;

    // AUD-1e4212b: the wader is a young contact, then it is corrected by 1 m (less than 2 m) across a 550 ms frame.
    for (int32 I = 0; I < 3; ++I) Map->UpdateContacts(Frame);
    const ei::water::Contact* Young = Map->Contacts.Find(Wader);
    if (!TestTrue(TEXT("the wader is a contact, still easing in (0.1 < presence < 0.99)"), Young && Young->presence > 0.1f && Young->presence < 0.99f)) return false;
    Wader->SetActorLocation(Wade + FVector(100.0, 0.0, 0.0));
    Map->UpdateContacts(0.55f);
    const ei::water::Contact* After = Map->Contacts.Find(Wader);
    if (!TestNotNull(TEXT("the wader is sampled again after the long frame"), After)) return false;
    TestTrue(TEXT("a long frame starts it afresh: presence not at once full (before: 1.0)"), After->presence < 0.2f);
    TestTrue(TEXT("no motion carried over the long frame (before: 1.0)"), After->motion < 0.05f);
    TestTrue(TEXT("and no speed from the stale sample (before: 1.8 m/s)"), After->speed < 0.05f);
    // Control: an ordinary frame's correction is the wake it always was.
    for (int32 I = 0; I < 12; ++I) Map->UpdateContacts(Frame);
    const ei::water::Contact* Settled = Map->Contacts.Find(Wader);
    TestTrue(TEXT("control: the contact eases in over the following frames"), Settled && Settled->presence > 0.9f);

    // AUD-2f86e83: the wave field stands on the wader's water; a flood clears and rebuilds it at the new level.
    if (!TestTrue(TEXT("the wave field is built, one domain over the wader"), Map->WaveField.valid && Map->WaveField.domainBuilds >= 1)) return false;
    constexpr int32 Cells = ei::water::waves::Size * ei::water::waves::Size;
    if (!TestEqual(TEXT("its domain is the whole window"), int32(Map->WaveField.domain.size()), Cells * 4)) return false;
    const auto Top = [&]
    {
        float Best = -1.0e9f;
        for (int32 I = 0; I < Cells; ++I)
            if (Map->WaveField.domain[size_t(I) * 4 + 3] == float(Material + 1)) Best = FMath::Max(Best, Map->WaveField.domain[size_t(I) * 4]);
        return Best;
    };
    const float Before = Top();
    if (!TestTrue(TEXT("the domain holds the wader's liquid"), Before > -1.0e8f)) return false;
    const int32 Builds = Map->WaveField.domainBuilds;
    for (int32 I = 0; I < 3; ++I) Map->UpdateContacts(Frame);
    TestEqual(TEXT("control: steady levels do not resample the domain"), Map->WaveField.domainBuilds, Builds);
    Map->SetWaterOffset(Material, 0.3f, false);
    Map->FlushWaterRebuild();
    Map->UpdateContacts(Frame);
    TestTrue(TEXT("the flood rebuilt the domain (before: the build count stayed)"), Map->WaveField.domainBuilds > Builds);
    TestTrue(TEXT("the field is live again"), Map->WaveField.valid);
    TestTrue(TEXT("and stands 0.3 m higher (before: the old level)"), FMath::Abs(Top() - (Before + 0.3f)) < 0.05f);
    return !HasAnyErrors();
}

#endif
