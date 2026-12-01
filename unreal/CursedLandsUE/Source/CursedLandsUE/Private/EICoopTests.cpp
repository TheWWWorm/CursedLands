// Real actor regression for the same gameplay gate used by authenticated RPC orders.
#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopInternal.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopLivingPartyCommandTest, "CursedLands.Coop.LivingPartyCommand",
                                 (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
                                  EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
                                     EAutomationTestFlags::EngineFilter)
bool FEICoopLivingPartyCommandTest::RunTest(const FString &Parameters)
{
    const auto Init = UWorld::InitializationValues()
                          .AllowAudioPlayback(false)
                          .CreatePhysicsScene(true)
                          .CreateNavigation(false)
                          .CreateAISystem(false);
    UWorld *World =
        UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated actor world"), World))
        return false;
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
    };
    AEIUnit *Unit = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("actual hero actor"), Unit))
        return false;
    Unit->bPlayerUnit = true;
    Unit->bScriptBlocked = false;
    TestTrue(TEXT("living party Move permitted"), EICoopBridge::CanCommand(Unit, ei::coop::Action::Move));
    TestTrue(TEXT("living party Stop permitted"), EICoopBridge::CanCommand(Unit, ei::coop::Action::Stop));
    Unit->bPlayerUnit = false;
    TestFalse(TEXT("NPC is not guest-commandable"), EICoopBridge::CanCommand(Unit, ei::coop::Action::Move));
    TestFalse(TEXT("missing actor refused"), EICoopBridge::CanCommand(nullptr, ei::coop::Action::Move));
    Unit->bPlayerUnit = true;
    Unit->bScriptBlocked = true;
    TestFalse(TEXT("normal script movement block preserved"), EICoopBridge::CanCommand(Unit, ei::coop::Action::Move));
    Unit->bScriptBlocked = false;
    Unit->Kill();
    TestFalse(TEXT("normal death path produced a dead hero"), Unit->IsAlive());
    TestFalse(TEXT("dead owned party Move refused"), EICoopBridge::CanCommand(Unit, ei::coop::Action::Move));
    TestFalse(TEXT("dead owned party Stop refused"), EICoopBridge::CanCommand(Unit, ei::coop::Action::Stop));
    return true;
}
#endif
