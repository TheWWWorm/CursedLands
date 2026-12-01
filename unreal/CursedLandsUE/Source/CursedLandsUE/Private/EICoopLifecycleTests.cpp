#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopPlayerController.h"
#include "EICoopState.h"
#include "EIGameData.h"
#include "EIFormats.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "HAL/PlatformProcess.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopClientLifecycleTest, "CursedLands.Coop.Client.ManifestLifecycle",
                                 (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
                                  EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
                                     EAutomationTestFlags::EngineFilter)
bool FEICoopClientLifecycleTest::RunTest(const FString &Parameters)
{
    UGameInstance *GI = nullptr;
    if (GEngine)
        for (const FWorldContext &Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("native game instance"), GI))
        return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("real local data open"), Data && Data->IsOpen() && Data->Game().db))
        return false;
    const auto Init = UWorld::InitializationValues()
                          .AllowAudioPlayback(false)
                          .CreatePhysicsScene(true)
                          .CreateNavigation(false)
                          .CreateAISystem(false);
    auto World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated controller world"), World))
        return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    const FString TempRoot = FPaths::ConvertRelativePathToFull(FPlatformProcess::UserTempDir());
    const FString Output = FPaths::CreateTempFilename(*TempRoot, TEXT("EICoopLifecycle"), TEXT(".json"));
    if (!TestTrue(TEXT("owned result under explicit temp root"), FPaths::IsUnderDirectory(Output, TempRoot)))
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
        return false;
    }
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*Output, false, true);
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    auto Early = World->SpawnActor<AEICoopPlayerController>();
    auto Ready = World->SpawnActor<AEICoopPlayerController>();
    if (!TestTrue(TEXT("actual native controllers"), Early && Ready))
        return false;
    TestFalse(TEXT("world has not begun play"), World->HasBegunPlay());
    const FString Command = FString::Printf(TEXT("-EICoopResult=\"%s\" -EICoopProbe -EICoopCombatProbe"), *Output);
    Early->ConfigureClientDiagnostics(*Command);
    // Execute the exact client branch used by Tick, without inventing a
    // network peer or letting this unit fixture qualify transport acceptance.
    Early->TickReplicaClient(.1f);
    TestFalse(TEXT("pre-BeginPlay client is not manifest ready"), Early->CoopClient->ManifestReady);
    TestEqual(TEXT("early client state explicit"), int32(Early->CoopClient->InitPhase),
              int32(EEICoopClientPhase::AwaitingBeginPlay));
    TestEqual(TEXT("early Tick sends no empty hello"), Early->CoopClient->HelloAttempts, 0);
    TestFalse(TEXT("explicit retry remains gated"), Early->TrySendHello());
    Early->WriteClientResult(TEXT("early_refusal_preserved"));
    FString Text;
    TSharedPtr<FJsonObject> Report;
    if (!TestTrue(TEXT("configured early error file exists"), FFileHelper::LoadFileToString(Text, *Output)))
        return false;
    if (!TestTrue(TEXT("early error actual JSON"),
                  FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report) && Report.IsValid()))
        return false;
    TestEqual(TEXT("precise early error preserved"), Report->GetStringField(TEXT("error")),
              FString(TEXT("early_refusal_preserved")));
    TestEqual(TEXT("report retains pre-initialization phase"), Report->GetStringField(TEXT("client_init_state")),
              FString(TEXT("awaiting_begin_play")));
    TestFalse(TEXT("early report does not invent readiness"), Report->GetBoolField(TEXT("manifest_ready")));
    Ready->ConfigureClientDiagnostics(*Command);
    Ready->TickReplicaClient(.1f);
    TestEqual(TEXT("second early Tick still no hello"), Ready->CoopClient->HelloAttempts, 0);
    Ready->InitializeReplicaClient();
    TestTrue(TEXT("actual local manifest ready after initialization"), Ready->CoopClient->ManifestReady);
    TestFalse(TEXT("actual campaign is populated"), Ready->CoopClient->Manifest.Campaign.IsEmpty());
    TestFalse(TEXT("actual content hash is populated"), Ready->CoopClient->Manifest.Content.IsEmpty());
    TestFalse(TEXT("actual rules are populated"), Ready->CoopClient->Manifest.Rules.IsEmpty());
    Ready->TickReplicaClient(.1f);
    TestEqual(TEXT("initialized client attempts one normal hello"), Ready->CoopClient->HelloAttempts, 1);
    Ready->TickReplicaClient(.1f);
    TestEqual(TEXT("normal one-second hello retry rate preserved"), Ready->CoopClient->HelloAttempts, 1);
    return true;
}
#endif
