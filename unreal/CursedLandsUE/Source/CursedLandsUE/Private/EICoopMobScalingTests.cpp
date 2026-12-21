// Port audits AUD-811b882 and AUD-311c693 (mob_scaling.gd apply): monster scaling counts the host and the admitted
// guests only (before: every connection, one still in its hello included), and a unit that joined a party (a tamed
// creature) goes back to 1 (before: it kept the enemy health and damage it had when tamed).
#include "EICampaignSubsystem.h"
#include "EICoopInternal.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopMobScalingTest, "CursedLands.Coop.Session.MobScaling",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopMobScalingTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && UEIGameDataSubsystem::Get(Open))
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance with reference data"), Game)) return false;
    UEICampaignSubsystem* Campaign = Game->GetSubsystem<UEICampaignSubsystem>();
    auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
    if (!TestTrue(TEXT("no other live session"), Campaign && Session && !Session->Authority)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    const int32 OldScale = EIOptions::Get("coop_scale");
    EIOptions::Set("coop_scale", 3);  // Strong: +100 % health and +50 % damage for each extra player
    ON_SCOPE_EXIT
    {
        EIOptions::Set("coop_scale", OldScale);
        Session->Authority.Reset();
        EICoopSessionIdentity::SetMenuSession(WasMenuSession);
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    AEIUnit* Monster = World->SpawnActor<AEIUnit>();
    AEIUnit* Tamed = World->SpawnActor<AEIUnit>();
    if (!TestTrue(TEXT("mode and units"), Mode && Monster && Tamed)) return false;
    for (AEIUnit* U : {Monster, Tamed})
    {
        U->Body.empty = true;
        U->HP = U->Stats.MaxHP = 100.0f;
        Mode->Units.Add(U);
    }

    FEICoopManifest Manifest;
    Manifest.Protocol = 4;
    Manifest.Campaign = Campaign->CampaignId();
    Manifest.Content = TEXT("mob-scaling-fixture");
    Manifest.Rules = TEXT("mob-scaling-fixture");
    ei::cooprost::Document Roster;
    Roster.characters.push_back({ei::cooprost::Host, {"Host", "host", "host"}, "Hero", true});
    Roster.characters.push_back({ei::cooprost::Owner{1}, {"Guest", "guest", "guest"}, "Hero", true});
    FString Error;
    if (!TestTrue(TEXT("co-op authority configures"), Session->ConfigureServer(World, Manifest, Roster, 6, Error))) return false;
    auto& A = *Session->Authority;
    const auto Scale = [&]
    {
        A.NextScaling = 0;
        Session->ApplyMobScaling(*Mode);
    };

    // A guest still in its hello: no player yet.
    auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
    Peer->Handle = ei::cooprost::Connection{5};
    Peer->Admitted = false;
    auto* Joining = Peer.Get();
    A.Peers.Add(MoveTemp(Peer));
    Scale();
    TestEqual(TEXT("a connection not yet admitted does not scale the monsters"), Monster->CoopHealthMul, 1.0f);
    TestEqual(TEXT("nor their damage"), Monster->CoopDamageMul, 1.0f);

    // Admitted: two players. Admission binds the roster owner with the same step.
    Joining->Owner = ei::cooprost::Owner{1};
    Joining->Admitted = true;
    Scale();
    TestEqual(TEXT("an admitted guest doubles a monster's health (Strong)"), Monster->CoopHealthMul, 2.0f);
    TestEqual(TEXT("its max HP follows"), Monster->Stats.MaxHP, 200.0f);
    TestEqual(TEXT("and raises its damage by half"), Monster->CoopDamageMul, 1.5f);

    // Closing: no longer a player.
    Joining->Closing = true;
    Scale();
    TestEqual(TEXT("a closing connection no longer scales the monsters"), Monster->CoopHealthMul, 1.0f);
    Joining->Closing = false;

    // A creature tamed while scaled: back to its own health fraction and damage.
    Scale();
    TestEqual(TEXT("the creature is scaled before taming"), Tamed->CoopHealthMul, 2.0f);
    Tamed->HP = 100.0f;  // half of its scaled 200
    Tamed->bPlayerUnit = true;
    Tamed->bPet = true;
    Scale();
    TestEqual(TEXT("a tamed creature's health scaling is back at 1"), Tamed->CoopHealthMul, 1.0f);
    TestEqual(TEXT("its max HP is its own"), Tamed->Stats.MaxHP, 100.0f);
    TestEqual(TEXT("it keeps its health fraction"), Tamed->HP, 50.0f);
    TestEqual(TEXT("and its damage scaling is back at 1"), Tamed->CoopDamageMul, 1.0f);
    TestEqual(TEXT("the monster beside it stays scaled"), Monster->CoopHealthMul, 2.0f);
    return !HasAnyErrors();
}
#endif
