#if WITH_DEV_AUTOMATION_TESTS
// PAR-53f3a69: the host's "my units" (select keys, select-all, world attach, revive focus) counted a script-hidden
// party member, while its faces, pad cycle and leader and every guest's list leave it out. They all read
// SeatOwnLivingUnits now.
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMyUnitsHiddenTest, "CursedLands.Campaign.Party.MyUnitsSkipScriptHidden",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMyUnitsHiddenTest::RunTest(const FString& Parameters)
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
    AEIUnit* Hidden = World->SpawnActor<AEIUnit>();
    AEIUnit* Third = World->SpawnActor<AEIUnit>();
    if (!TestTrue(TEXT("a controller and units"), PC && Hero && Hidden && Third)) return false;
    if (World->GetFirstPlayerController() != PC)
    {
        if (APlayerController* First = World->GetFirstPlayerController()) World->RemoveController(First);
        World->AddController(PC);
    }
    for (AEIUnit* U : {Hero, Hidden, Third})
    {
        U->bPlayerUnit = true;
        U->Stats.MaxHP = U->HP = 50.0f;
        Mode->Units.Add(U);
    }
    Mode->Party.Add(Hero);
    PC->SetParty({Hero, Hidden, Third});
    Hidden->bScriptHidden = true;  // HideObject on a party member
    TArray<uint64> Faces;
    PC->SeatOwnLivingUnits(Faces);
    if (!TestEqual(TEXT("the faces and the pad cycle leave it out (control)"), Faces.Num(), 2)) return false;
    TestEqual(TEXT("my units counts the two shown (before: 3)"), PC->SeatOwnLiving(), 2);
    TestTrue(TEXT("select2 is the second shown member (before: the hidden one)"),
        PC->SeatSelectMember(1) && PC->Selection().Num() == 1 && PC->Selection()[0].Get() == Third);
    uint64 FirstId = 0;
    AActor* FirstBody = nullptr;
    TestTrue(TEXT("select-all selects"), PC->SeatSelectAll(FirstId, FirstBody) && FirstBody == Hero);
    TestTrue(TEXT("select-all leaves it out"), PC->Selection().Num() == 2
        && !PC->Selection().ContainsByPredicate([&](const TWeakObjectPtr<AEIUnit>& W) { return W.Get() == Hidden; }));
    TestTrue(TEXT("the first own unit is the hero"), PC->FieldSelectFirstOwn() && PC->Selection().Num() == 1 && PC->Selection()[0].Get() == Hero);
    // Revive focus: with the hero the only shown living member, a revive selects it (before: three counted, none).
    Third->bScriptHidden = true;
    PC->SelectOnly(nullptr);
    if (!TestTrue(TEXT("nothing selected before the revive"), PC->Selection().IsEmpty())) return false;
    const int32 Focus = PC->RevivedFocus;
    PC->FieldRevived();
    TestEqual(TEXT("revive refocuses with one shown living member"), PC->RevivedFocus, Focus + 1);
    TestTrue(TEXT("on the hero"), PC->Selection().Num() == 1 && PC->Selection()[0].Get() == Hero);
    return true;
}
#endif
