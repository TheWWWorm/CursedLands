#if WITH_DEV_AUTOMATION_TESTS
// CL-545 (the EID3D renderer's video memory fallback): past 90 % of the system's video memory budget the session's
// shadow quality goes down a level a check, 10 s apart, then the HD textures; the saved rows stay and saving them
// again starts over. The two rows' help shows the reading, and Options' check mark asks first when memory is past
// 80 % and the new rows ask more of it. The reading here is EIVideoMemory::SetTestReading's.
#include "EIGraphicsSettings.h"
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIVideoMemory.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVideoMemoryTest, "CursedLands.Graphics.VideoMemoryStepDown",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIVideoMemoryTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT
	{
		EIVideoMemory::SetTestReading({});
		EIVideoMemory::ResetCaps();
		EIOptions::Commit(Before);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	ei::options::Values Start = Before;
	Start["q_shadows"] = 2;
	Start["gfx_hd_textures"] = 1;
	Start["auto_graphics"] = 0;
	EIOptions::Commit(Start);
	EIVideoMemory::ResetCaps();
	const int32 Steps = EIVideoMemory::Steps();
	const bool bHd = EIGraphicsSettings::On("gfx_hd_textures");

	// Room to spare: nothing changes.
	EIVideoMemory::SetTestReading(EIVideoMemory::FReading{10000, 5000});
	TestEqual(TEXT("half full: no step"), EIVideoMemory::Check(World, 100.0), 0);
	TestEqual(TEXT("the shadows as saved"), EIVideoMemory::ShadowCap(), 3);
	TestTrue(TEXT("the help shows the reading"), EIVideoMemory::HelpLine(TEXT("q_shadows")).Contains(TEXT("5000")) && EIVideoMemory::HelpLine(TEXT("q_shadows")).Contains(TEXT("10000")));
	TestFalse(TEXT("and nothing lowered"), EIVideoMemory::HelpLine(TEXT("q_shadows")).Contains(TEXT("\n")));

	// Nearly full: the saved level 2 goes to 1; the next step waits 10 s; then 0; then the HD textures.
	EIVideoMemory::SetTestReading(EIVideoMemory::FReading{10000, 9500});
	TestEqual(TEXT("full: shadows lowered"), EIVideoMemory::Check(World, 200.0), 1);
	TestEqual(TEXT("to level 1"), EIVideoMemory::ShadowCap(), 1);
	TestTrue(TEXT("the shadow row says it was lowered"), EIVideoMemory::HelpLine(TEXT("q_shadows")).Contains(TEXT("\n")));
	TestEqual(TEXT("5 s later: still waiting"), EIVideoMemory::Check(World, 205.0), 0);
	TestEqual(TEXT("10 s later: lowered again"), EIVideoMemory::Check(World, 211.0), 1);
	TestEqual(TEXT("to Off"), EIVideoMemory::ShadowCap(), 0);
	TestEqual(TEXT("then the HD textures"), EIVideoMemory::Check(World, 222.0), bHd ? 2 : 0);
	if (bHd)
	{
		TestFalse(TEXT("the HD textures are off for the session"), EIGraphicsSettings::On("gfx_hd_textures"));
		TestTrue(TEXT("the texture row says so"), EIVideoMemory::HelpLine(TEXT("gfx_hd_textures")).Contains(TEXT("\n")));
	}
	TestEqual(TEXT("nothing left to lower"), EIVideoMemory::Check(World, 240.0), 0);
	TestEqual(TEXT("steps counted"), EIVideoMemory::Steps() - Steps, bHd ? 3 : 2);
	TestEqual(TEXT("the saved rows stay"), EIOptions::Get("q_shadows"), 2);

	// The Options check mark: a higher shadow level on a memory past 80 % asks first; the cross keeps the screen and
	// saves nothing, the check saves and starts the caps over.
	if (FSlateApplication::IsInitialized())
	{
		TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
		TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
		Panel->Setup(World, nullptr, nullptr, Box);
		Panel->Open(nullptr, false);
		ON_SCOPE_EXIT {if (Panel->IsUp()) Panel->Close();};
		if (!TestTrue(TEXT("the screen is up"), Panel->IsUp())) return false;
		// The value itself: a null renderer (the automation run) blocks the graphics rows' choices.
		Panel->Values["q_shadows"] = 3;
		Panel->Accept();
		TestEqual(TEXT("asked once"), Panel->VramWarnings, 1);
		TestTrue(TEXT("the question is up"), Box->IsUp());
		Box->Answer(false);
		TestTrue(TEXT("no: the screen stays"), Panel->IsUp());
		TestEqual(TEXT("and nothing is saved"), EIOptions::Get("q_shadows"), 2);
		Panel->Accept();
		Box->Answer(true);
		TestFalse(TEXT("yes: saved and closed"), Panel->IsUp());
		TestEqual(TEXT("the new level is saved"), EIOptions::Get("q_shadows"), 3);
		TestEqual(TEXT("saving starts the caps over"), EIVideoMemory::ShadowCap(), 3);
		TestTrue(TEXT("and the HD textures are back"), !bHd || EIGraphicsSettings::On("gfx_hd_textures"));
	}
	else
	{
		AddWarning(TEXT("no Slate here: the Options question is not checked"));
	}
	return !HasAnyErrors();
}
#endif
