#if WITH_DEV_AUTOMATION_TESTS
// PAR-d6e6748: the belt's use-now key (EIBeltCast::UseNow, both seats' one path) fired a wand while its holder was
// feebleminded: it spent the charge and cast the spell. A wand is a cast in game.exe (554f50 / 554d00: a cast order,
// refused for a NoCasting unit), and the port's aimed belt use already refuses it (ei::coopguest::beltCastTarget).
// A healing wand (cast on the holder, so no enemy is needed) is refused under Feeblemind and works without it.
#include "EIBeltCast.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBeltUseNowFeeblemindTest, "CursedLands.Campaign.Belt.UseNowWandNeedsCasting",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIBeltUseNowFeeblemindTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->GetGameInstance())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (!TestTrue(TEXT("game data"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const ei::Database& Db = *Data->Game().db;
	const FString Wand = TEXT("wand 1.malachite|healing");
	const std::string Id = TCHAR_TO_UTF8(*Wand);
	const std::string Spell = ei::shops::beltSpell(Db, Id);
	if (!TestTrue(TEXT("a charged healing wand, cast on its holder"), ei::shops::isWand(Db, Id) && !Spell.empty()
		&& !ei::spells::offensive(Db, Spell) && ei::shops::charge(Db, Id) >= float(ei::spells::parse(Db, Spell).mana))) return false;

	const FTransform Transform(FRotator::ZeroRotator, FVector(1000.0, -1000.0, 150.0));
	AEIUnit* Holder = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("holder"), Holder)) return false;
	Holder->AutoPossessAI = EAutoPossessAI::Disabled;
	Holder->bPlayerUnit = true;
	Holder->FinishSpawning(Transform);
	Holder->Stats.MaxHP = 100.0f;
	Holder->HP = 50.0f;
	Holder->QuickItems = {Wand, Wand};
	auto* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestNotNull(TEXT("holder's controller"), AI)) return false;
	AI->Possess(Holder);

	ei::spells::Buff Feeble;
	Feeble.ticks = 100;
	Feeble.noCast = true;
	Holder->AddBuff("feeblemind", Feeble);
	if (!TestTrue(TEXT("the holder is feebleminded"), Holder->CannotCast())) return false;
	// Before: true, a wand spent and its spell cast.
	TestFalse(TEXT("Feeblemind refuses the wand's use now"), EIBeltCast::UseNow(*Holder, Wand));
	TestEqual(TEXT("both wands stay on the belt"), Holder->QuickItems.Num(), 2);
	TestTrue(TEXT("unspent"), Holder->QuickItems[0] == Wand && Holder->QuickItems[1] == Wand);

	TestEqual(TEXT("no cast order while feebleminded"), AI->CastOrders, 0);
	Holder->Buffs.erase("feeblemind");
	if (!TestFalse(TEXT("the feeblemind ended"), Holder->CannotCast())) return false;
	TestTrue(TEXT("without it the use now casts"), EIBeltCast::UseNow(*Holder, Wand));
	TestEqual(TEXT("a cast order after recovery"), AI->CastOrders, 1);
	TestTrue(TEXT("still unspent before release"), Holder->QuickUses == 0 && Holder->QuickItems[0] == Wand);
	return !HasAnyErrors();
}
#endif
