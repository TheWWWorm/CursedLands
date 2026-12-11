#if WITH_DEV_AUTOMATION_TESTS
// PAR-5c6eddb: the camp read each of its constructor switches (i.offitemconstr, i.onitemconstr, i.noconstr ...)
// through a copy of the whole campaign variable table, five copies a side list and about fifty a paint. It reads
// the one key now (UEIScriptSubsystem::Var), on either seat, with the same result.
#include "EICamp.h"
#include "EICampScreen.h"
#include "EIFormats_camp.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIPlayGameState.h"
#include "EIScriptSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampVarReadTest, "CursedLands.Campaign.Camp.SwitchesReadWithoutTableCopy",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampVarReadTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
	if (!TestNotNull(TEXT("a play state"), GS)) return false;
	World->SetGameState(GS);
	UEICampSubsystem* Camp = UEICampSubsystem::Get(World);
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("camp, script and campaign database"), Camp && Script && Data && Data->IsOpen())) return false;
	if (!TestFalse(TEXT("no level script: the guest's copy of the table is read"), Script->IsRunning())) return false;

	Camp->ShopId = 1;
	const bool bSells = ei::shops::sellsItems(1, Camp->ShopEdition());
	// The switches turn the item group the other way, and hide both constructors.
	Script->SetGuestVar("i.offitemconstr", bSells ? 1.0f : 0.0f);
	Script->SetGuestVar("i.onitemconstr", bSells ? 0.0f : 1.0f);
	Script->SetGuestVar("i.noconstr", 1.0f);
	for (int32 K = 0; K < 500; ++K) Script->SetGuestVar("b.pad" + std::to_string(K), 1.0f);  // a late campaign's table
	Script->VarTableCopies = 0;
	TestEqual(TEXT("the switch flips the item group"), Camp->ItemGroup(), !bSells);
	TestTrue(TEXT("i.noconstr is read"), Camp->NoConstr());
	if (FSlateApplication::IsInitialized())
	{
		TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
		Screen->SetOwner(Camp);
		Screen->Mode = TEXT("itemtrade");
		TestTrue(TEXT("the side list builds"), !Screen->Sides().empty());
	}
	TestEqual(TEXT("no copy of the variable table (before: five per side list)"), Script->VarTableCopies, 0);

	Script->SetGuestVar("i.offitemconstr", 0.0f);
	Script->SetGuestVar("i.onitemconstr", 0.0f);
	Script->SetGuestVar("i.noconstr", 0.0f);
	TestEqual(TEXT("without the switches the record decides"), Camp->ItemGroup(), bSells);
	TestFalse(TEXT("and the constructors show"), Camp->NoConstr());
	return !HasAnyErrors();
}
#endif
