#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_timedspells.h"
#include "EIGameData.h"
#include "EIParticles.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-b7c43a8: a redeployed pet has no spawn or party slot, so its scalar save reference is the same as
// "no caster". Casts and missiles also saved its id, but delayed areas, lasting spells and timed spells did not, so a
// reload lost the pet as their source (side filtering, damage credit; Teleport and Clairvoyance stop without one).
// The original streams the caster's object id with every spell (0x67e920 / 0x67e790).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpellPetSourceTest, "CursedLands.Campaign.Spells.PetSourceSurvivesLoad",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISpellPetSourceTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const ei::spells::Spell Teleport = ei::spells::parse(*Data->Game().db, "teleport");
	if (!TestTrue(TEXT("stock Teleport"), Teleport.proto != nullptr)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	AEIUnit* Pet = World->SpawnActor<AEIUnit>();
	if (!TestTrue(TEXT("spells and pet"), Spells && Pet)) return false;
	Pet->bPet = true;
	Pet->PetId = FGuid::NewGuid();

	UEISpellSubsystem::FArea& Area = Spells->Areas.AddDefaulted_GetRef();
	Area.Caster = Pet;
	Area.Spell = TEXT("fireball");
	Area.Point = FVector(500.0, -500.0, 0.0);
	Area.Ticks = 4;
	FEISavedSpell Timed;
	Timed.Kind = 5;
	Timed.Spell = TEXT("teleport");
	Timed.Point = FVector(1000.0, -1000.0, 0.0);
	Timed.Ticks = ei::spells::teleportDuration(Teleport.duration);
	Timed.Counter = ei::spells::teleportCounter(Teleport.duration) - 2;
	Spells->RestoreTimed(Timed, Pet);

	// The pet has no scalar slot (-1, as an absent caster).
	TArray<FEISavedSpell> Out;
	Spells->SaveRunning(Out, [](const AEIUnit*) { return int32(INDEX_NONE); });
	const FEISavedSpell* SavedArea = Out.FindByPredicate([](const FEISavedSpell& S) { return S.Kind == 1; });
	const FEISavedSpell* SavedTimed = Out.FindByPredicate([](const FEISavedSpell& S) { return S.Kind == 5; });
	if (!TestTrue(TEXT("an area row and a timed row"), SavedArea && SavedTimed)) return false;
	TestTrue(TEXT("the area row names the pet"), SavedArea->CasterPet == Pet->PetId);
	TestTrue(TEXT("the timed row names the pet"), SavedTimed->CasterPet == Pet->PetId);

	Spells->Areas.Reset();
	Spells->Timed.Reset();
	Spells->RestoreRunning(Out, [](int32) -> AEIUnit* { return nullptr; },
		[Pet](const FGuid& Id) -> AEIUnit* { return Id == Pet->PetId ? Pet : nullptr; });
	TestTrue(TEXT("the restored area's source is the pet"), Spells->Areas.Num() == 1 && Spells->Areas[0].Caster.Get() == Pet);
	TestTrue(TEXT("the restored teleport's caster is the pet"), Spells->Timed.Num() == 1 && Spells->Timed[0].Caster.Get() == Pet);
	return !HasAnyErrors();
}
#endif
