#if WITH_DEV_AUTOMATION_TESTS
// CL-969: a death drew any of the figure's death clips, so a standing hero fell in the walking or running one
// (udeath17, udeath19), and one kneeling or lying got up to die. game.exe 0x553ac0 asks 0x550a80 for the posture's
// death, a standing human's by the side of the blow (0x5518f0): behind udeath02, front udeath04 / 12 / 13, right
// udeath06, left udeath08; a wall's or cloud's burn and KillUnit have no side and take the slow collapse udeath15.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDeathSideTest, "CursedLands.Campaign.Combat.DeathFollowsTheBlowsSide",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDeathSideTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    const auto Spawn = [&](const FVector& At, float Yaw) -> AEIUnit*
    {
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Unit = World->SpawnActor<AEIUnit>(At, FRotator(0.f, Yaw, 0.f), Params);
        if (!Unit) return nullptr;
        Unit->Prototype = TEXT("Human Hero");
        Unit->ApplyStats(Stats);
        FEIUnitSpawn Look;
        Look.Prototype = Unit->Prototype;
        Look.Template = Stats.Figure;
        Look.Complexion = Stats.Complexion;
        return Unit->SetupGear(Look) && Unit->Figure ? Unit : nullptr;
    };
    enum class EBlow { Weapon, Bolt, Wall, LaterBurn, Script };
    struct FCase { const TCHAR* Name; FVector From; EBlow Blow; int32 Stance; TArray<FString> Clips; };
    const TArray<FCase> Cases = {
        {TEXT("a blow from the front"), {100, 20, 0}, EBlow::Weapon, 0, {TEXT("udeath04"), TEXT("udeath12"), TEXT("udeath13")}},
        {TEXT("a blow from behind"), {-100, 20, 0}, EBlow::Weapon, 0, {TEXT("udeath02")}},
        {TEXT("a blow from the right"), {20, 100, 0}, EBlow::Weapon, 0, {TEXT("udeath06")}},
        {TEXT("a blow from the left"), {20, -100, 0}, EBlow::Weapon, 0, {TEXT("udeath08")}},
        {TEXT("a bolt from behind"), {-100, 0, 0}, EBlow::Bolt, 0, {TEXT("udeath02")}},
        {TEXT("a wall's first burn"), {100, 0, 0}, EBlow::Wall, 0, {TEXT("udeath15")}},
        {TEXT("a wall's later burn"), {100, 0, 0}, EBlow::LaterBurn, 0, {TEXT("udeath15")}},
        {TEXT("a script's KillUnit"), {100, 0, 0}, EBlow::Script, 0, {TEXT("udeath15")}},
        {TEXT("a kneeling hero"), {100, 0, 0}, EBlow::Weapon, ei::play::StanceKneel, {TEXT("udeath09")}},
        {TEXT("a crawling hero"), {100, 0, 0}, EBlow::Weapon, ei::play::StanceCrawl, {TEXT("udeath20"), TEXT("udeath21"), TEXT("udeath22")}}};
    for (const FCase& Case : Cases)
        for (int32 I = 0; I < 12; ++I)  // the old random pick passed some rolls
        {
            const float Yaw = 35.f * I;
            AEIUnit* Hero = Spawn(FVector::ZeroVector, Yaw);
            AEIUnit* Foe = Spawn(FRotator(0.f, Yaw, 0.f).RotateVector(Case.From), 0.f);
            if (!TestNotNull(TEXT("the struck hero"), Hero) || !TestNotNull(TEXT("the attacker"), Foe)) return false;
            Hero->Stance = Case.Stance;
            if (Case.Blow == EBlow::Script) Hero->Kill();
            else if (Case.Blow == EBlow::Weapon) Hero->TakeDamage(1e6f, FPointDamageEvent(), nullptr, Foe);
            else
            {
                FEISpellDamageEvent Burn;
                Burn.Type = 3;
                Burn.bNoSide = Case.Blow != EBlow::Bolt;
                Burn.bOwnerOnly = Case.Blow == EBlow::LaterBurn;
                Hero->TakeDamage(1e6f, Burn, nullptr, Foe);
            }
            TestFalse(FString::Printf(TEXT("%s kills"), Case.Name), Hero->IsAlive());
            const FString Clip = Hero->Figure->CurrentClip().ToLower();
            TestTrue(FString::Printf(TEXT("%s: falls in %s, not %s"), Case.Name, *FString::Join(Case.Clips, TEXT(" / ")), *Clip), Case.Clips.Contains(Clip));
            Hero->Destroy();
            Foe->Destroy();
        }
    return !HasAnyErrors();
}
#endif
