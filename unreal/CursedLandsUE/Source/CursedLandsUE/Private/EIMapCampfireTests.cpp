#if WITH_DEV_AUTOMATION_TESTS
// PAR-b7f5d71: in the original every flame a zone places on the ground is a lasting "campfire" (decompile 0x5927c0:
// |object height + flame offset| < 0.7 m casts it at the flame with no caster), which burns a unit standing in it
// every 4 ticks. The port only drew and lit the fire: standing in a camp fire did nothing. The authority now lights
// them as the zone loads and as a script adds a mob (UEISpellSubsystem::LightMapCampfires); a torch on a post is only
// drawn.
#include "EIFormats.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMapCampfireTest, "CursedLands.Campaign.Spells.GroundFlamesBurn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMapCampfireTest::RunTest(const FString& Parameters)
{
	// The loader's rule: a flame on the ground, not one on a wall or a post.
	TestTrue(TEXT("a flame 0.3 m over the ground is a campfire"), ei::spells::mapCampfire(0.0f, 0.3f));
	TestFalse(TEXT("a torch 2 m up a post is not"), ei::spells::mapCampfire(2.0f, 0.3f));
	TestFalse(TEXT("the 0.7 m limit is exclusive"), ei::spells::mapCampfire(0.4f, 0.3f));

	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
				Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
			{
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("open native base campaign database"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };

	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map"), Map)) return false;
	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[Offset + I] = uint8(Value >> (I * 8)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("terrain"), Terrain != nullptr)) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});

	ei::Mob Mob;
	ei::MobObject Campfire;
	Campfire.kind = "TORCH";
	Campfire.nid = 4321;
	Campfire.torchStrength = 1.0f;
	Campfire.position = {20.0f, 20.0f, 0.0f};
	Campfire.torchOffset = {0.0f, 0.0f, 0.3f};
	Mob.objects.push_back(Campfire);
	ei::MobObject PostTorch = Campfire;
	PostTorch.nid = 4322;
	PostTorch.position = {40.0f, 20.0f, 2.0f};
	Mob.objects.push_back(PostTorch);

	// A unit standing in the camp fire and one under the post's torch.
	const auto Stand = [&](float X, float Y)
	{
		const FTransform At(FVector(X * 100.0f, -Y * 100.0f, 90.0f));
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->Stats.MaxHP = U->HP = 100.0f;
		U->FinishSpawning(At);
		return U;
	};
	AEIUnit* InFire = Stand(20.0f, 20.0f);
	AEIUnit* UnderPost = Stand(40.0f, 20.0f);
	if (!TestTrue(TEXT("two units"), InFire && UnderPost)) return false;

	auto* Spells = World->GetSubsystem<UEISpellSubsystem>();
	if (!TestNotNull(TEXT("spells"), Spells)) return false;
	Spells->LightMapCampfires(*Map, Mob);
	TestEqual(TEXT("only the ground flame is a campfire"), Spells->MapCampfires, 1);
	TestEqual(TEXT("it is a lasting spell"), Spells->LastingStarted, 1);
	for (int32 I = 0; I < 40; ++I) Spells->Tick(ei::play::LogicTick);
	AddInfo(FString::Printf(TEXT("in the fire %.1f hp, under the post %.1f hp"), InFire->HP, UnderPost->HP));
	// Before: nothing was cast, and the fire burned no one.
	TestTrue(TEXT("a unit standing in a camp fire is burned"), InFire->HP < 100.0f);
	TestEqual(TEXT("a unit under a torch on a post is not"), UnderPost->HP, 100.0f);
	return !HasAnyErrors();
}
#endif
