#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EILever.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// PAR-6014aec: a lever's switch sound belongs to a timed move to another position. The original's SetState (ei-rebuild
// objects/lever.cpp:247-262) makes a timed switch from the previous target to the new one and an instant switch from the
// new position to itself, and the record's sound plays only when from != to (ReadNetState, :155-162). The port sounded
// at every SetState, so a script setting a gate to the state it already had, or snapping it with switch time 0,
// clanked each time. A guest replays the host's count (EICoopGuestClient), so both seats follow this one rule.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILeverSwitchSoundTest, "CursedLands.Campaign.Lever.SwitchSoundOnlyOnAMove",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILeverSwitchSoundTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated lever world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	ei::MobObject Spec;
	Spec.kind = "LEVER";
	Spec.templ = "sound_fixture";
	Spec.nid = 7;
	Spec.leverStates = 2;
	Spec.leverState = 0;
	auto* Lever = World->SpawnActor<AEILever>(AEILever::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("a two-state lever"), Lever)) return false;
	Lever->Setup(Spec, FVector::ZeroVector, {}, {}, 10.0f);
	Lever->SwitchSound = TEXT("sfx\\fixture_gate");
	int32 Seen = Lever->SwitchSoundsPlayed;
	const auto Step = [&](int32 State, float Ticks)
	{
		Lever->SetState(State, Ticks);
		const int32 N = Lever->SwitchSoundsPlayed - Seen;
		Seen = Lever->SwitchSoundsPlayed;
		return N;
	};
	const int32 Move = Step(1, 10.0f);
	TestEqual(TEXT("a timed switch to the other position sounds"), Move, 1);
	const int32 Again = Step(1, 10.0f);
	TestEqual(TEXT("the same state again is silent (before: a second clank)"), Again, 0);
	const int32 Snap = Step(0, 0.0f);
	TestEqual(TEXT("an instant switch is silent (before: a clank)"), Snap, 0);
	const int32 Kept = Step(0, -1.0f);
	TestEqual(TEXT("its state again at the table's time is silent"), Kept, 0);
	const int32 Back = Step(1, -1.0f);
	TestEqual(TEXT("a move at the table's time sounds"), Back, 1);
	TestEqual(TEXT("the lever ends at state 1"), Lever->State(), 1);
	return !HasAnyErrors();
}
#endif
