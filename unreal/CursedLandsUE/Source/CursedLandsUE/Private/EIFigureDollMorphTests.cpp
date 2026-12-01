// GitHub #290: in the unit panel's general view a dragon's or a harpy's wings tore while it moved: the panel doll
// copies its unit's pose (CopyPoseFrom), but only the parts' places. Its own clip never advances while it follows,
// so its vertex-morph meshes (the wings) kept their first shape. The doll now also shows its unit's morph blend.
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFigureDollMorphTest, "CursedLands.Figure.DollCopiesMorphs",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIFigureDollMorphTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("game instance with open data"), Game && Data)) return false;
	const FEIUnitStats Stats = Data->UnitStats(TEXT("willowispm1"));
	if (!TestTrue(TEXT("the Will-o'-wisp prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
	const ei::anim::Morphs* Morphs = Data->Morphs(Stats.Figure);
	if (!TestTrue(TEXT("its morphs"), Morphs && !Morphs->empty())) return false;
	// A clip with morph frames for some part, and a time inside it.
	FString Clip;
	float Seconds = 0.0f;
	for (const auto& [Part, Morph] : *Morphs)
		for (const auto& [Name, Span] : Morph.clips)
			if (Span.second >= 3 && Clip.IsEmpty())
			{
				Clip = UTF8_TO_TCHAR(Name.c_str());
				Seconds = float(Span.second) * 0.5f / ei::anim::FPS;
			}
	if (!TestFalse(TEXT("a clip with morph frames"), Clip.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	auto Make = [&]() -> UEIFigureComponent*
	{
		AActor* Holder = World->SpawnActor<AActor>();
		if (!Holder) return nullptr;
		UEIFigureComponent* F = NewObject<UEIFigureComponent>(Holder);
		Holder->SetRootComponent(F);
		F->RegisterComponent();
		return F->SetupGear(Stats.Figure, TEXT("willowispm1"), TEXT("default0"), Stats.Complexion, {}) ? F : nullptr;
	};
	UEIFigureComponent* Unit = Make();
	UEIFigureComponent* Doll = Make();
	if (!TestTrue(TEXT("the unit's figure and the doll"), Unit && Doll && Unit->MorphPartCount() > 0)) return false;

	// The unit mid-clip; the doll follows its pose.
	Unit->Resume(Clip, 1.0f, Seconds);
	Unit->SynchronizePose();
	const FString Shown = Unit->MorphState();
	TArray<FString> Parts;
	Shown.ParseIntoArray(Parts, TEXT(" "));
	bool bBlended = false;
	for (const FString& Part : Parts) bBlended |= !Part.Contains(TEXT(":-"));  // "index:A-B@T", A >= 0
	TestTrue(TEXT("some unit morph is blended mid-clip"), bBlended);
	const FString Before = Doll->MorphState();
	if (!TestTrue(TEXT("the doll follows the unit's pose"), Doll->CopyPoseFrom(Unit))) return false;
	TestEqual(TEXT("the doll shows the unit's morph blend (its first shape before)"), Doll->MorphState(), Shown);
	TestNotEqual(TEXT("which it did not show by itself"), Before, Shown);
	// Later in the clip both move on together.
	Unit->Resume(Clip, 1.0f, Seconds * 1.5f);
	Unit->SynchronizePose();
	Doll->CopyPoseFrom(Unit);
	TestEqual(TEXT("and follows it on"), Doll->MorphState(), Unit->MorphState());
	return !HasAnyErrors();
}

#endif
