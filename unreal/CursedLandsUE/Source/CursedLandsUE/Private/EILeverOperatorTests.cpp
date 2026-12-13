#if WITH_DEV_AUTOMATION_TESTS
// GPA-controls-13 / GPA-spells-11: the lever order goes to the first selected unit that is capable (its Use/Steal
// reaches the lever's science) and in reach, not simply the first; the hover says what a lever asks.
#include "EIGameData.h"
#include "EILever.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILeverOperatorTest, "CursedLands.Campaign.Interaction.LeverOperatorAndHint",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILeverOperatorTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) { GI = Open->GetGameInstance(); break; }
    auto* Data = GI ? GI->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    AEIPlayerController* PC = World->SpawnActor<AEIPlayerController>();
    if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
    AEILever* Lever = World->SpawnActor<AEILever>(FVector(0, 0, 100), FRotator::ZeroRotator);
    if (!TestTrue(TEXT("a seat and a lever"), PC && Lever)) return false;
    Lever->Template = TEXT("stga2");
    Lever->Rules.science = {1, 0, 6};   // LEVER_SCIENCE_STATS: the plain key asks for 6 Use/Steal
    if (!TestTrue(TEXT("the lever is usable"), Lever->IsUsable())) return false;

    const auto Unit = [&](double X, float Skill) -> AEIUnit*
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(FVector(X, 0, 100), FRotator::ZeroRotator);
        AEIUnitAI* AI = U ? World->SpawnActor<AEIUnitAI>() : nullptr;
        if (!U || !AI) return nullptr;
        U->bPlayerUnit = true;
        U->Stats.StealValue = Skill;
        AI->Possess(U);
        return U;
    };
    AEIUnit* Weak = Unit(20.0, 2.0f);      // first selected, nearest, cannot
    AEIUnit* Strong = Unit(-20.0, 8.0f);   // able, as close
    if (!TestTrue(TEXT("two units"), Weak && Strong)) return false;
    const float Reach = Cast<AEIUnitAI>(Weak->GetController())->OrderUseReach(Lever);
    if (!TestTrue(TEXT("both stand in reach"), Reach > 30.0f)) return false;

    TArray<TWeakObjectPtr<AEIUnit>> Selection = {Weak, Strong};
    TestTrue(TEXT("the able unit takes the lever (before: the first selected)"), PC->LeverOperator(Selection, Lever) == Strong);
    Selection = {Strong, Weak};
    TestTrue(TEXT("whichever the order of selection"), PC->LeverOperator(Selection, Lever) == Strong);
    Lever->Rules.science = {1, 0, 0};   // no demand: the first selected
    Selection = {Weak, Strong};
    TestTrue(TEXT("a lever that asks nothing goes to the first"), PC->LeverOperator(Selection, Lever) == Weak);
    Lever->Rules.science = {1, 0, 6};

    // The hover: what the lever asks, only while no selected unit can open it.
    TArray<FString> Lines;
    const std::vector<int> NoKeys;
    TestTrue(TEXT("a party of 2 asks for 6"), EIFormatLeverSkillTip(Data->Game(), *Lever, {2.0f}, NoKeys, Lines));
    if (TestEqual(TEXT("a kind line and a requirement line"), Lines.Num(), 2))
        TestTrue(TEXT("the requirement names the number"), Lines[1].Contains(TEXT("6")));
    TestFalse(TEXT("an able unit in the party: no hint"), EIFormatLeverSkillTip(Data->Game(), *Lever, {2.0f, 8.0f}, NoKeys, Lines));
    TestFalse(TEXT("nobody selected: no hint"), EIFormatLeverSkillTip(Data->Game(), *Lever, {}, NoKeys, Lines));
    return !HasAnyErrors();
}
#endif
