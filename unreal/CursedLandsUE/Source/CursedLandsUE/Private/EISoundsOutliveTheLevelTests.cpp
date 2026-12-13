#if WITH_DEV_AUTOMATION_TESTS
// LDP-8ffcc4f: a decoded sound belongs to the process, not to the level's audio subsystem; before, each level decoded
// the sounds it plays again.
#include "EIAudioSubsystem.h"
#include "EIFormats_audio.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISoundsOutliveTheLevelTest, "CursedLands.Campaign.Audio.SoundsOutliveTheLevel",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISoundsOutliveTheLevelTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("the original data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	const auto Level = [&](const TFunctionRef<void(UEIAudioSubsystem&)>& Body) -> bool
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
		const bool bOk = Audio != nullptr;
		if (bOk) Body(*Audio);
		World->DestroyWorld(false);  // the level ends: its subsystem goes
		GEngine->DestroyWorldContext(World);
		return bOk;
	};
	const TCHAR* Path = TEXT("magic\\Firework\\end.wav");
	const ei::audio::Pcm* First = nullptr;
	bool bFirstValid = false;
	if (!TestTrue(TEXT("first level's audio"), Level([&](UEIAudioSubsystem& A) { First = A.Sfx(Path); bFirstValid = First && First->valid(); }))) return false;
	if (!TestTrue(TEXT("the sound decodes in the first level"), bFirstValid)) return false;
	const ei::audio::Pcm* Second = nullptr;
	int32 SecondDecodes = -1, SecondMissing = -1;
	if (!TestTrue(TEXT("second level's audio"), Level([&](UEIAudioSubsystem& A)
	{
		Second = A.Sfx(Path);
		SecondDecodes = A.SfxDecoded;
		SecondMissing = A.SfxMissing;
	}))) return false;
	TestEqual(TEXT("the second level decodes nothing (before: the sound again)"), SecondDecodes, 0);
	TestEqual(TEXT("and finds it"), SecondMissing, 0);
	TestTrue(TEXT("it is the very same decoded sound"), Second == First);
	return !HasAnyErrors();
}
#endif
