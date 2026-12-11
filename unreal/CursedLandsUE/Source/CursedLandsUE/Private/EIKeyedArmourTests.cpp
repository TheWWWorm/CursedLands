#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// PAR-021a3b8: game.exe's GiveStartingEquipment (0x5141f0) equips every human (race type 0x32) map unit's prototype
// armour, and DamageSlot (0x525070) lets the layers absorb only for a keyed unit (0x4613a0: a text-key id). A named
// human NPC (a guard, a story NPC, an unhired merc) therefore takes less from a blow than the same prototype unnamed.
// The port gave only party units armour layers, so a named NPC fought with its natural protection alone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIKeyedArmourTest, "CursedLands.Campaign.Units.KeyedHumanArmourAbsorbs",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIKeyedArmourTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
			{
				auto* Candidate = UEIGameDataSubsystem::Get(Existing);
				if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
				{
					Game = Existing->GetGameInstance();
					Data = Candidate;
					break;
				}
			}
	if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
	const ei::Database& Db = *Data->Game().db;

	// A human prototype whose armour covers the torso (the struck part below).
	FString Prototype;
	for (const ei::DbRow& Proto : Db.table("monster_prototypes"))
	{
		const FString Name = UTF8_TO_TCHAR(ei::Database::text(Proto, "name").c_str());
		if (Name.IsEmpty()) continue;
		const FEIUnitStats S = Data->UnitStats(Name, false);
		if (!S.bFound || !S.bCharacter || S.Wears.IsEmpty()) continue;
		std::vector<std::string> Ids;
		for (const FString& W : S.Wears) Ids.push_back(TCHAR_TO_UTF8(*W));
		if (!ei::play::wornLayerItems(Db, Ids, ei::play::partGroup(1), nullptr).empty())
		{
			Prototype = Name;
			break;
		}
	}
	if (!TestFalse(TEXT("a human prototype with torso armour"), Prototype.IsEmpty())) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	World->InitializeActorsForPlay(FURL());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	int32 Slot = 0;
	const auto Spawn = [&](int32 Nid)
	{
		const FEIUnitStats S = Data->UnitStats(Prototype, false);
		FEIUnitSpawn Row;
		Row.Prototype = Prototype;
		Row.Name = TEXT("armoured");
		Row.Template = S.Figure;
		Row.Texture = TEXT("default0");
		Row.Complexion = S.Complexion;
		Row.Side = 1;
		Row.Nid = Nid;
		Row.Location.X += 2000.0f * float(Slot++);
		return AEIPlayGameMode::SpawnUnitIn(World, Row, false);
	};
	AEIUnit* Named = Spawn(1000000321);  // a text key
	AEIUnit* Plain = Spawn(4321);
	if (!TestTrue(TEXT("the named and the plain unit"), Named && Plain)) return false;
	TestTrue(TEXT("the named human meets blows with its kit"), Named->bKeyedArmour && !Named->WornArmors().IsEmpty());
	TestTrue(TEXT("the unnamed one with none (DamageSlot skips its layers)"), !Plain->bKeyedArmour && Plain->WornArmors().IsEmpty());
	TestTrue(TEXT("neither owns an armour list before hiring"), Named->Armors.IsEmpty() && Plain->Armors.IsEmpty());

	// The same aimed blow at the torso on each.
	std::array<float, 7> Types{};
	Types[2] = 1.0f;
	const float NamedBefore = Named->HP, PlainBefore = Plain->HP;
	AEIUnitAI::ApplyLandedHit(nullptr, Named, 12.0f, Types, 1, false, 1.0f, FVector(1, 0, 0));
	AEIUnitAI::ApplyLandedHit(nullptr, Plain, 12.0f, Types, 1, false, 1.0f, FVector(1, 0, 0));
	const float NamedLost = NamedBefore - Named->HP, PlainLost = PlainBefore - Plain->HP;
	TestTrue(FString::Printf(TEXT("%s named loses less to the blow (%.2f) than unnamed (%.2f); before: the same"), *Prototype, NamedLost, PlainLost),
		NamedLost < PlainLost);
	TestTrue(TEXT("the kit keeps no wear list on the map unit"), Named->ArmorWear.IsEmpty() && Named->Armors.IsEmpty());
	return !HasAnyErrors();
}
#endif
