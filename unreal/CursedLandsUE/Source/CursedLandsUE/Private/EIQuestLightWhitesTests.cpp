#if WITH_DEV_AUTOMATION_TESTS
// CL-385: the quest-carrier and talk whites were re-applied by a guest loop (TickGuestPresentation, every 0.25 s over
// every replica) beside AEIQuestLights::Tick, whose replica branch returned before any whitening. Both seats now whiten
// through AEIQuestLights::Whiten from their own bodies: the host its rows' units, a guest its replicas.
#include "EICoopReplica.h"
#include "EIFigureComponent.h"
#include "EIMapActor.h"
#include "EIQuestLights.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIQuestLightWhitesTest, "CursedLands.Coop.Quest.OneWhiteStep",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIQuestLightWhitesTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Host = World->SpawnActor<AEIQuestLights>();
    auto* Guest = World->SpawnActor<AEIQuestLights>();
    auto* Unit = World->SpawnActor<AEIUnit>();
    auto* Carried = World->SpawnActor<AEICoopReplica>();
    auto* Talker = World->SpawnActor<AEICoopReplica>();
    if (!TestTrue(TEXT("both seats and bodies"), Map && Host && Guest && Unit && Unit->Figure && Carried && Carried->Figure
        && Talker && Talker->Figure)) return false;
    using F = UEIFigureComponent;

    // The host: a unit carrier is white while its row's light shows and loses it with the light.
    Unit->ScriptId = 411;
    Map->AddedQuestUnits.emplace_back(411, "q1g.1");
    Host->Setup(Map, TEXT("gz1g"));
    Host->QuestChanged("q.gz1g.q1g.1", 1);
    Host->Tick(0.016f);
    TestTrue(TEXT("host carrier white while its light shows"), Unit->Figure->LitBy(F::LitQuest));
    Host->QuestChanged("q.gz1g.q1g.1", 2);
    Host->Tick(0.016f);
    TestFalse(TEXT("host carrier dark once its light is gone"), Unit->Figure->LitBy(F::LitQuest));

    // The guest: the same step over its own replicas of the host's lists.
    Guest->ShowReplica({FVector::ZeroVector}, {Carried});
    Guest->ShowReplicaWhites({Carried}, {Talker});
    Guest->Tick(0.016f);
    TestTrue(TEXT("guest carrier white from the host's list"), Carried->Figure->LitBy(F::LitQuest));
    TestTrue(TEXT("guest talker white from its own list"), Talker->Figure->LitBy(F::LitTalk));
    TestFalse(TEXT("the talk white is its own reason"), Talker->Figure->LitBy(F::LitQuest));
    Carried->Figure->SetLit(false, F::LitQuest);  // as a rebuilt figure starts
    Guest->Tick(0.016f);
    TestTrue(TEXT("re-applied on the next frame"), Carried->Figure->LitBy(F::LitQuest));
    Guest->ShowReplicaWhites({}, {Carried});
    Guest->Tick(0.016f);
    TestFalse(TEXT("a carrier the host no longer lists goes dark"), Carried->Figure->LitBy(F::LitQuest));
    TestTrue(TEXT("and takes the talk white"), Carried->Figure->LitBy(F::LitTalk));
    TestFalse(TEXT("a talker no longer listed goes dark"), Talker->Figure->LitBy(F::LitTalk));
    return !HasAnyErrors();
}
#endif
