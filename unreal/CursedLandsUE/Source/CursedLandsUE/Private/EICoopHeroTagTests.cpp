#if WITH_DEV_AUTOMATION_TESTS
// CL-572: in co-op the seat's own hero name was drawn over its body in first person too, right over the camera, where
// it blinked as the head moved. UEICoopSessionSubsystem::HeroTags (both seats) now leaves out the body the seat looks
// out of (its figure's eye view); every other living, shown hero keeps its tag, and the own tag returns in the other
// views.
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

bool EICoopHeroTagShown(const EIUnitView::Presentation& Body);

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHeroTagTest, "CursedLands.Coop.Names.NoOwnTagInFirstPerson",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopHeroTagTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FEIUnitStats Stats = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("the hero's figure"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Hero = [&](const FVector& At)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator, Spawn);
        if (!U) return U;
        U->bPlayerUnit = true;
        U->Prototype = TEXT("Human Hero");
        U->ApplyStats(Stats);
        U->HP = Stats.MaxHP;
        FEIUnitSpawn Body;
        Body.Prototype = U->Prototype;
        Body.Template = Stats.Figure;
        Body.Complexion = Stats.Complexion;
        return U->SetupGear(Body) ? U : nullptr;
    };
    AEIUnit* Own = Hero(FVector(0, 0, 100));
    AEIUnit* Partner = Hero(FVector(300, 0, 100));
    if (!TestTrue(TEXT("two heroes"), Own && Partner && Own->Figure && Partner->Figure)) return false;
    EIUnitView::Presentation OwnBody, PartnerBody;
    if (!TestTrue(TEXT("their shown bodies"), EIUnitView::ReadPresentation(Own, OwnBody) && EIUnitView::ReadPresentation(Partner, PartnerBody))) return false;
    TestTrue(TEXT("the own hero is tagged from outside"), EICoopHeroTagShown(OwnBody));
    TestTrue(TEXT("the partner is tagged"), EICoopHeroTagShown(PartnerBody));

    // First person: the seat looks out of its own figure.
    Own->Figure->SetEyeView(true);
    TestFalse(TEXT("no own tag in first person (before: drawn over the camera)"), EICoopHeroTagShown(OwnBody));
    TestTrue(TEXT("the partner keeps its tag"), EICoopHeroTagShown(PartnerBody));
    // Back to the third-person or tactical view: the own tag returns.
    Own->Figure->SetEyeView(false);
    TestTrue(TEXT("the own tag returns"), EICoopHeroTagShown(OwnBody));
    // A fallen hero has none, as before.
    OwnBody.Alive = false;
    TestFalse(TEXT("no tag over a fallen hero"), EICoopHeroTagShown(OwnBody));
    return !HasAnyErrors();
}
#endif
