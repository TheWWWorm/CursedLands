#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <cstring>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSavedLeverMotionTest, "CursedLands.Campaign.Lever.SavedMotion",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSavedLeverMotionTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("open campaign supplies the native save profile"), Game)) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign mechanism world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};

	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestTrue(TEXT("native save authority and query map"), Mode && Map)) return false;
	Mode->Map = Map;
	Mode->CurrentMap = Mode->CurrentMob = TEXT("zone7");
	Mode->CurrentZone = TEXT("gz7g");

	const int32 PreviousMotion = EIOptions::Get("mechanism_motion");
	if (!TestTrue(TEXT("fixture enables the normal fast drop policy"), EIOptions::Set("mechanism_motion", 0))) return false;
	ON_SCOPE_EXIT { EIOptions::Set("mechanism_motion", PreviousMotion); };
	TGuardValue<int32> DefaultMotion(GetMutableDefault<UEIGameplaySettings>()->MechanismMotion, 0);
	if (!TestEqual(TEXT("authored stbr9 uses fast drop while the other lever uses ordinary timing"),
		UEIGameplaySettings::MechanismMotionNow(), 0)) return false;

	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestNotNull(TEXT("terrain for real standing floor queries"), Terrain.get())) return false;

	// A raised authored BASE part whose top changes with the lever complexion.
	auto Model = std::make_shared<ei::FigModel>();
	ei::FigModel::Part Part;
	Part.name = "base_deck";
	Part.hasFig = true;
	Part.fig.n = 8;
	Part.fig.data.resize(40 + 8 * 40);
	Part.bone.resize(24, 0);
	float Data[80] = {};
	for (int32 I = 0; I < 8; ++I)
	{
		Data[24 + I * 3] = Data[25 + I * 3] = -0.8f;
		Data[48 + I * 3] = Data[49 + I * 3] = 0.8f;
		Data[50 + I * 3] = (I & 2) ? 5.0f : 1.0f;
		Part.bone[I * 3 + 2] = (I & 2) ? 2.0f : 0.0f;
		Data[72 + I] = 1.5f;
	}
	std::memcpy(Part.fig.data.data() + 40, Data, sizeof(Data));
	Model->parts.push_back(std::move(Part));

	ei::MobObject Ordinary;
	Ordinary.kind = "LEVER";
	Ordinary.templ = "motion_fixture";
	Ordinary.nid = 41;
	Ordinary.position = {32, 38, 0};
	Ordinary.leverStates = 2;
	Ordinary.leverScience = {1, 6, 5};
	ei::MobObject Fast = Ordinary;
	Fast.templ = "stbr9";
	Fast.nid = 42;
	Fast.position = {40, 38, 0};
	Fast.leverState = 1;
	Fast.complexion.x = 1.0f;
	ei::MobObject Legacy = Ordinary;
	Legacy.nid = 43;
	Legacy.position = {48, 38, 0};
	ei::Mob Mob;
	Mob.objects = {Ordinary, Fast, Legacy};
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {{Ordinary.templ, Model}, {Fast.templ, Model}});

	const auto Spawn = [&](const ei::MobObject& Spec)
	{
		FActorSpawnParameters Params;
		Params.Owner = Map;
		auto* Lever = World->SpawnActor<AEILever>(AEILever::StaticClass(), FTransform::Identity, Params);
		if (Lever)
		{
			Lever->Setup(Spec, FVector(Spec.position.x, Spec.position.y, Spec.position.z), {}, {}, 10);
			Map->Levers.Add(Spec.nid, Lever);
		}
		return Lever;
	};
	auto* O = Spawn(Ordinary);
	auto* F = Spawn(Fast);
	auto* L = Spawn(Legacy);
	if (!TestTrue(TEXT("three distinct mechanisms registered by native identity"), O && F && L)) return false;

	const auto Floor = [&](const ei::MobObject& Spec)
	{
		return float(Map->QuantizedHeightAtEI(Spec.position.x + .25f, Spec.position.y + .25f));
	};
	const float OrdinaryLow = Floor(Ordinary);
	const float FastHigh = Floor(Fast);
	O->SetState(1, 10.0f);
	F->SetState(0, 10.0f);
	O->Tick(3.25f * ei::play::LogicTick);
	F->Tick(2.25f * ei::play::LogicTick);
	// A repeated zero-time request updates the last request's ticks, while the
	// accepted fast transition still uses its original whole-tick total.
	F->SetState(0, 0.0f);
	TestEqual(TEXT("duplicate request leaves zero as the last requested time"), F->LastSwitchTicks(), 0.0f);
	const float SavedVisualO = O->FigureT();
	const float SavedVisualF = F->FigureT();
	const float OrdinaryHigh = Floor(Ordinary);
	if (!TestTrue(TEXT("pre-save ordinary target floor is already raised and fast drop floor stays raised"),
		O->IsMoving() && !O->IsFastMoving() && F->IsFastMoving() && OrdinaryHigh > OrdinaryLow + 1.0f
		&& Floor(Fast) == FastHigh && O->CollisionT() == 1.0f && F->CollisionT() == 1.0f
		&& SavedVisualO > 0.0f && SavedVisualO < 1.0f && SavedVisualF > 0.0f && SavedVisualF < 1.0f))
		return false;
	// This settled record has the same shape as a pre-motion-schema archive.
	L->Restore(0, .5f, false);
	const float LegacyFloor = Floor(Legacy);
	F->Rules.enabled = false;
	O->Rules.science = {3, 11, 17};

	auto* Snapshot = Mode->MakeSaveGame(false);
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("campaign snapshot serializes real lever rows"),
		Snapshot && Snapshot->Levers.Num() == 3 && UGameplayStatics::SaveGameToMemory(Snapshot, Bytes))) return false;
	auto* Saved = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	if (!TestTrue(TEXT("real archive round trip accepted by campaign restore"),
		Saved && EIRulesProfiles::Compatible(*Saved))) return false;

	O->Restore(0, 0.0f, false);
	F->Restore(1, 0.0f, true);
	L->Restore(1, 1.0f, true);
	O->Rules.science.clear();
	const int32 SwitchesO = O->Switches, SwitchesF = F->Switches;
	Mode->RestoreSnapshot(*Saved, {});
	if (!TestEqual(TEXT("normal archive restore applied all mechanism identities"), Mode->RestoredLevers, 3))
		return false;
	TestTrue(TEXT("restored ordinary motion retains logical state, permission and visual phase"),
		O->IsMoving() && O->State() == 1 && O->Rules.enabled && O->FigureT() == SavedVisualO);
	TestTrue(TEXT("restored ordinary floor takes the committed endpoint immediately"),
		O->CollisionT() == 1.0f && Floor(Ordinary) == OrdinaryHigh);
	TestTrue(TEXT("restored fast motion retains logical state, permission and visual phase"),
		F->IsFastMoving() && F->State() == 0 && !F->Rules.enabled && F->FigureT() == SavedVisualF);
	TestTrue(TEXT("restored fast drop keeps its raised collision and floor until completion"),
		F->CollisionT() == 1.0f && Floor(Fast) == FastHigh);
	TestTrue(TEXT("restore does not replay switching or change the saved lock"),
		O->Switches == SwitchesO && F->Switches == SwitchesF && O->Rules.science == std::vector<int32_t>{3, 11, 17});
	TestTrue(TEXT("settled legacy row retains its exact visible and physical pose"),
		!L->IsMoving() && !L->Rules.enabled && L->State() == 0 && L->FigureT() == .5f && L->CollisionT() == .5f
		&& Floor(Legacy) == LegacyFloor);

	O->Tick(7.5f * ei::play::LogicTick);
	F->Tick(3.5f * ei::play::LogicTick);
	TestTrue(TEXT("ordinary motion continues at its original rate and collision"),
		O->IsMoving() && FMath::IsNearlyEqual(O->FigureT(), .975f) && Floor(Ordinary) == OrdinaryHigh);
	// Lerp's float subtraction and the equivalent fraction round differently.
	TestEqual(TEXT("fast drop reaches the expected visual phase a quarter tick before the end"),
		F->FigureT(), 1.0f / 24.0f, 1.0e-6f);
	TestTrue(TEXT("fast drop still holds the raised floor just before the original end"),
		F->IsFastMoving() && F->CollisionT() == 1.0f && Floor(Fast) == FastHigh);
	O->Tick(.5f * ei::play::LogicTick);
	F->Tick(.5f * ei::play::LogicTick);
	TestTrue(TEXT("ordinary animation reaches its original endpoint and stops"),
		!O->IsMoving() && O->FigureT() == 1.0f && Floor(Ordinary) == OrdinaryHigh);
	TestTrue(TEXT("fast drop publishes the lowered navigation floor when it ends"),
		!F->IsMoving() && F->FigureT() == 0.0f && F->CollisionT() == 0.0f && Floor(Fast) < FastHigh - 1.0f);
	return !HasAnyErrors();
}
#endif
