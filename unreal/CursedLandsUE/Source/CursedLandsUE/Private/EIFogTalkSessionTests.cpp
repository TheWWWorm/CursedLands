#if WITH_DEV_AUTOMATION_TESTS
// ONE-9ce451a (unit_fog.gd: no talk reveal in a multiplayer game): a conversation shows the whole cast only in single
// player; in a network session every seat keeps the fog's one verdict.
#include "EIBriefings.h"
#include "EICoopSessionIdentity.h"
#include "EIOptions.h"
#include "EIUnit.h"
#include "EIUnitFog.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFogTalkSessionTest, "CursedLands.Coop.Fog.TalkRevealsOnlySinglePlayer",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFogTalkSessionTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) { Game = Open->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	const int32 OldFog = EIOptions::Get("unit_fog");
	const bool bMenuWas = EICoopSessionIdentity::MenuSession();
	EIOptions::Set("unit_fog", 1);
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	UEIBriefingSubsystem* Talk = World->GetSubsystem<UEIBriefingSubsystem>();
	ON_SCOPE_EXIT
	{
		if (Talk) Talk->Active.Reset();
		EICoopSessionIdentity::SetMenuSession(bMenuWas);
		EIOptions::Set("unit_fog", OldFog);
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	UEIUnitFogSubsystem* Fog = World->GetSubsystem<UEIUnitFogSubsystem>();
	AEIUnit* Hero = World->SpawnActor<AEIUnit>();
	AEIUnit* Npc = World->SpawnActor<AEIUnit>(FVector(100000.0, 0.0, 0.0), FRotator::ZeroRotator);  // a kilometre away
	if (!TestTrue(TEXT("fog, briefings, a hero and an NPC"), Fog && Talk && Hero && Npc)) return false;
	Hero->HP = Hero->Stats.MaxHP = Npc->HP = Npc->Stats.MaxHP = 40.0f;
	Hero->bPlayerUnit = true;

	const auto Pass = [&](bool bTalking, bool bSession)
	{
		EICoopSessionIdentity::SetMenuSession(bSession);
		Talk->Active = bTalking ? FString(TEXT("b.zone1.test")) : FString();
		Fog->TickAuthority(1.0f);  // Refresh is 0.1 s: every call is a pass
	};
	Pass(false, false);
	if (!TestTrue(TEXT("precondition: the unseen NPC is fogged"), Npc->bFogged)) return false;
	Pass(true, false);
	TestFalse(TEXT("single player: a conversation shows the whole cast"), Npc->bFogged);
	TestTrue(TEXT("and marks it talk-revealed for the peers"), Npc->bTalkRevealed && Npc->FoggedForPeers());
	Pass(true, true);
	TestTrue(TEXT("a network session: the conversation reveals nobody (before: the host's cast showed)"), Npc->bFogged);
	TestFalse(TEXT("and marks nothing talk-revealed"), Npc->bTalkRevealed);
	TestTrue(TEXT("the guests' verdict is the host's"), Npc->FoggedForPeers() == Npc->bFogged);
	Pass(false, true);
	TestTrue(TEXT("control: no conversation, still fogged in the session"), Npc->bFogged);
	return !HasAnyErrors();
}
#endif
