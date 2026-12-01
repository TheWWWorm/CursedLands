#if WITH_DEV_AUTOMATION_TESTS
// AUD-ce15ed6: taming adds the pet to the player's roster, but binding the controller (a zone arrival or a load) rebuilt
// the roster from the party records and re-added only script-controlled units and mercenaries: the living pet stayed in
// the world and left numbered selection. The in-place redeploy did the same after recreating the pets. Both now append
// the host's living pets after the records (EIAddControlledMembers), as Godot's my_units appends controlled units.
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPetRosterTest, "CursedLands.Campaign.Party.PetsStayInRoster",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPetRosterTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    AEIPlayGameState* State = World->SpawnActor<AEIPlayGameState>();
    if (!TestTrue(TEXT("campaign authority"), Mode && State)) return false;
    World->SetGameState(State);
    Mode->Map = World->SpawnActor<AEIMapActor>();
    Mode->CurrentZone = TEXT("gz1g");
    auto* PC = World->SpawnActor<AEIPlayerController>();
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    AEIUnit* Merc = World->SpawnActor<AEIUnit>();
    AEIUnit* Pet = World->SpawnActor<AEIUnit>();
    AEIUnit* DeadPet = World->SpawnActor<AEIUnit>();
    AEIUnit* Wild = World->SpawnActor<AEIUnit>();
    if (!TestTrue(TEXT("a controller and units"), PC && Hero && Merc && Pet && DeadPet && Wild)) return false;
    if (World->GetFirstPlayerController() != PC)
    {
        if (APlayerController* First = World->GetFirstPlayerController()) World->RemoveController(First);
        World->AddController(PC);
    }
    if (!TestTrue(TEXT("the host's controller is the world's first"), World->GetFirstPlayerController() == PC)) return false;
    Hero->bPlayerUnit = true;
    for (AEIUnit* U : {Hero, Merc, Pet, DeadPet, Wild})
    {
        U->Stats.MaxHP = U->HP = 50.0f;
        Mode->Units.Add(U);
    }
    Merc->bPlayerUnit = true;
    Merc->MercNumber = 0;
    Mode->Party.Add(Hero);
    PC->SetParty({Hero, Merc});

    // Taming: the pet joins the roster (stage 3).
    Pet->BecomePet(Hero);
    DeadPet->BecomePet(Hero);
    const auto InRoster = [&](const AEIUnit* U) { return PC->PartyUnits().Contains(U); };
    if (!TestTrue(TEXT("a tamed pet is in the roster"), InRoster(Pet) && InRoster(DeadPet))) return false;
    DeadPet->Kill();

    // A zone arrival or a load binds the controller again (before: the roster lost the pet).
    Mode->BindPlayerController(PC);
    TestTrue(TEXT("the hero is first"), PC->PartyUnits().Num() > 0 && PC->PartyUnits()[0].Get() == Hero);
    TestTrue(TEXT("the mercenary stays (the control)"), InRoster(Merc));
    TestTrue(TEXT("the living pet stays in the roster"), InRoster(Pet));
    TestTrue(TEXT("after the party records"), PC->PartyUnits().IndexOfByKey(Pet) > PC->PartyUnits().IndexOfByKey(Hero));
    TestFalse(TEXT("a dead pet is not added back"), InRoster(DeadPet));
    TestFalse(TEXT("a wild animal is not"), InRoster(Wild));
    // Numbered selection reaches it: hero 1, mercenary 2, pet 3 (index 2).
    TestTrue(TEXT("select 3 picks the pet"), PC->SeatSelectMember(2) && PC->Selection().Num() == 1 && PC->Selection()[0].Get() == Pet);

    // The in-place redeploy rebuilds the roster through the same helper.
    FString Source;
    if (FFileHelper::LoadFileToString(Source, *FPaths::Combine(FPaths::GameSourceDir(), TEXT("CursedLandsUE/Private/EIParties.cpp"))))
    {
        TestTrue(TEXT("RedeployParty appends the controlled units"), Source.Contains(TEXT("EIAddControlledMembers(Units, *PC)")));
    }
    return !HasAnyErrors();
}
#endif
