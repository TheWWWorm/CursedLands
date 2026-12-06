#if WITH_DEV_AUTOMATION_TESTS
// AUD-adde770: the spell bar parsed every slot's spell again on every drawn frame for its icon. The icon texture is a
// fixed fact of the spell's prototype, so the HUD now parses each spell once while the database, the campaign and the
// mounted mods stay the same, and the icon it draws is the one a parse gives.
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpellTextureCacheTest, "CursedLands.Campaign.Hud.SpellTextureCached",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISpellTextureCacheTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("the original data"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	AEIHUD* Hud = World->SpawnActor<AEIHUD>();
	if (!TestNotNull(TEXT("a HUD"), Hud)) return false;

	const ei::Database& Db = *Data->Game().db;
	const auto Parsed = [&](const char* Spell)
	{
		const auto P = ei::spells::parse(Db, Spell);
		return P.proto ? int32(ei::Database::number(*P.proto, "texture_type", -1.0f)) : -1;
	};
	// Eight slots drawn for 60 frames: two spells parsed once each.
	int32 Fire = -2, Heal = -2;
	for (int32 Frame = 0; Frame < 60; ++Frame)
		for (int32 Slot = 0; Slot < 8; ++Slot)
		{
			const int32 T = Hud->SpellTexture(*Data, Slot % 2 ? TEXT("healing") : TEXT("fireball"));
			(Slot % 2 ? Heal : Fire) = T;
		}
	TestTrue(TEXT("a spell icon"), Fire >= 0 && Heal >= 0);
	TestEqual(TEXT("the fireball's icon is its prototype's"), Fire, Parsed("fireball"));
	TestEqual(TEXT("the healing's icon is its prototype's"), Heal, Parsed("healing"));
	// Before: 480 parses (every slot of every frame).
	TestEqual(TEXT("each spell parsed once"), Hud->SpellTextureParses, 2);
	TestEqual(TEXT("no spell, no icon"), Hud->SpellTexture(*Data, TEXT("not a spell")), -1);
	// Another database (a campaign switch, a mod mounted) reads it again.
	Hud->SpellTexturesDb = nullptr;
	Hud->SpellTexture(*Data, TEXT("fireball"));
	TestEqual(TEXT("a changed database parses again"), Hud->SpellTextureParses, 4);
	return !HasAnyErrors();
}
#endif
