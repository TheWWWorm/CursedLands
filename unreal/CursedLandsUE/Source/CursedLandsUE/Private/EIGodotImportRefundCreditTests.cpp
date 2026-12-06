// AUD-4ae3f87: a Godot hero's training refund credit (training_refund.gd) was dropped by the import, so a full reset
// paid only the current price of its allocation. The credit now survives the converted file, the unit's restore and a
// native resave, and the next reset pays it once.
#include "EIGodotImport.h"
#include "EISaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportRefundCreditTest, "CursedLands.GodotImport.RefundCredit",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGodotImportRefundCreditTest::RunTest(const FString& Parameters)
{
    using namespace ei::godotimport;
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
            {
                Game = Open->GetGameInstance();
                break;
            }
    auto* Data = Game ? Game->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
    if (!TestTrue(TEXT("base campaign data is open"), Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };

    Unit Hero;
    Hero.prototype = "Human Hero";
    Hero.noPosition = true;
    Hero.side = 0;
    Hero.experience = 10.0f;
    Hero.totalExperience = 10.0f;
    Hero.skills.assign(6, 0);
    Hero.refundCredit = 80.0;
    Archive Import;
    Import.campaignId = "cursed_lands";
    Import.current.id = "gz1g";
    Import.party = {Hero};
    auto* Save = NewObject<UEISaveGame>();
    EIGodotImport::FillSave(*Save, Import, TEXT("C:/reference"));
    const auto RoundTrip = [&](UEISaveGame* Value)
    {
        TArray<uint8> Bytes;
        TestTrue(TEXT("the archive serializes"), UGameplayStatics::SaveGameToMemory(Value, Bytes));
        return Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    };
    const UEISaveGame* Imported = RoundTrip(Save);
    if (!TestTrue(TEXT("the converted file holds the hero"), Imported && Imported->Party.Num() == 1)) return false;
    TestEqual(TEXT("the credit is in the converted file (before: dropped)"), Imported->Party[0].TrainingRefundCredit, 80.0);

    AEIUnit* U = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("hero"), U)) return false;
    U->bPlayerUnit = true;
    U->Prototype = TEXT("Human Hero");
    U->RestoreState(Imported->Party[0]);
    TestEqual(TEXT("the restored hero holds the credit"), U->TrainingRefundCredit, 80.0);
    FEISavedUnit Again;
    U->SaveState(Again);
    TestEqual(TEXT("a native resave keeps it"), Again.TrainingRefundCredit, 80.0);

    // Nothing allocated: the full reset pays the credit alone, once.
    TestTrue(TEXT("the credit alone can be refunded"), U->RefundTraining(true));
    TestEqual(TEXT("the reset paid the credit"), U->Experience, 90.0f);
    TestEqual(TEXT("and spent it"), U->TrainingRefundCredit, 0.0);
    TestFalse(TEXT("a second reset has nothing to pay"), U->RefundTraining(true));
    U->SaveState(Again);
    TestEqual(TEXT("the spent credit is saved as spent"), Again.TrainingRefundCredit, 0.0);
    return !HasAnyErrors();
}
#endif
