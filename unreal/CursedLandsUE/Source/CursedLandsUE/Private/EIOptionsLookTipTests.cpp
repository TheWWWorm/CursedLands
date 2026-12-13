#if WITH_DEV_AUTOMATION_TESTS
// AUD-81d4ded: the Original look row on the graphics pages looked up the "(Remake option.)" suffix alone, which the
// catalog holds only inside the complete "%s\n%s\n(Remake option.)" format, so Russian and German showed the English
// suffix there. Every row's tip on every graphics page, in RU and DE, now carries the translated suffix.
#include "EIMessageBox.h"
#include "EIDlssFG.h"
#include "EIDlss.h"
#include "EIFsr.h"
#include "EIOptions.h"
#include "EIGraphicsSettings.h"
#include "EIRenderLighting.h"
#include "EIOptionsScreen.h"
#include "EIText.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsLookTipTest, "CursedLands.Options.GraphicsTipsTranslated",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOptionsLookTipTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the options screen is not built"));
		return true;
	}
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
	UWorld* World = Viewport ? Viewport->GetWorld() : nullptr;
	if (!TestNotNull(TEXT("the game's viewport world"), World)) return false;
	const FString Was = EIText::Language();
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT {EIText::SetLanguage(Was); EIOptions::Commit(Before);};

	const TPair<const TCHAR*, const TCHAR*> Suffixes[] = {{TEXT("ru"), TEXT("(Настройка ремейка.)")}, {TEXT("de"), TEXT("(Remake-Option.)")}};
	const int Pages[] = {ei::options::WorldGroup, ei::options::TerrainGroup, ei::options::LightingGroup, ei::options::WaterGroup, ei::options::EffectsGroup};
	for (const auto& [Lang, Suffix] : Suffixes)
	{
		EIText::SetLanguage(Lang);
		TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
		TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
		Viewport->AddViewportWidgetContent(Panel, 1005);
		ON_SCOPE_EXIT {Panel->Close(); Viewport->RemoveViewportWidgetContent(Panel);};
		Panel->Setup(World, nullptr, nullptr, Box);
		Panel->Open(nullptr, false);
		if (EIRenderLighting::EffectiveMode() > 0 && !EIGraphicsSettings::LaunchOwns(TEXT("rt_shadows")))
		{
			Panel->ShowGroup(ei::options::PathGroup);
			const auto& Shadows = Panel->Rows.FindChecked(0);
			TestTrue(TEXT("CL-714: sampled lighting owns the shadow row"), Shadows.Name == TEXT("rt_shadows")
				&& !Shadows.bApplied && Panel->SwitchText(Shadows) == EIText::T(TEXT("Preset managed")));
			const int32 Saved = Panel->Values.at("rt_shadows");
			Panel->SetValue(TEXT("rt_shadows"), 1 - Saved);
			TestEqual(TEXT("managed row keeps raster preference"), Panel->Values.at("rt_shadows"), Saved);
			AddInfo(TEXT("CL-714 sampled shadow ownership checked"));
		}
		for (const int Page : Pages)
		{
			Panel->ShowGroup(Page);
			bool bLook = false;
			for (const auto& [Index, Row] : Panel->Rows)
			{
				TestFalse(FString::Printf(TEXT("%s page %d row %s: no English suffix"), Lang, Page, *Row.Name), Row.Tip.Contains(TEXT("(Remake option.)")));
				if (Row.Name != TEXT("original_look")) continue;
				bLook = true;
				TestTrue(FString::Printf(TEXT("%s page %d: the Original look tip ends with %s (before: the English suffix)"), Lang, Page, Suffix), Row.Tip.EndsWith(Suffix));
			}
			TestTrue(FString::Printf(TEXT("%s page %d has the Original look row"), Lang, Page), bLook);
		}
	}
	if (!EIDlss::RayReconstructionSupported() && !EIDlss::CommandLineOwnsSettings())
	{
		TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
		TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
		Panel->Setup(World, nullptr, nullptr, Box);
		Panel->Open(nullptr, false);
		for (int32 Saved : {1,2})
		{
			Panel->Values["pt_ray_reconstruction"] = Saved;
			Panel->ShowGroup(ei::options::PathGroup);
			const auto* Row = Panel->Rows.Find(2);
			if (!TestTrue(TEXT("CL-698: Off and saved value only"), Row && Row->bApplied && Row->Choices.Num() == 2)) break;
			Panel->Toggle(2);
			TestEqual(TEXT("cleared RR"), Panel->Values.at("pt_ray_reconstruction"), 0);
			Panel->SetValue(TEXT("pt_ray_reconstruction"), Saved);
			TestEqual(TEXT("cannot enable unsupported RR"), Panel->Values.at("pt_ray_reconstruction"), 0);
		}
		Panel->Close();
	}
	// CL-688: inspect both pages before applying DLSS.
	if (EIDlss::Supported() && !EIDlss::CommandLineOwnsSettings())
	{
		TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
		TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
		Panel->Setup(World, nullptr, nullptr, Box);
		Panel->Open(nullptr, false);
		Panel->ShowGroup(ei::options::ScreenGroup);
		Panel->Values["rtx_frame_generation"] = 0;
		Panel->SetValue(TEXT("aa_upscaling"), ei::options::merged::Dlss);
		if (!EIDlssFG::SelectionBlock(2))
		{
			const auto* Frames = Panel->Rows.Find(ei::options::FramesRow);
			TestTrue(TEXT("pending DLSS offers frame generation"), Frames && Frames->Choices.Contains(EIText::T(TEXT("NVIDIA DLSS"))));
		}
		Panel->ShowGroup(ei::options::PathGroup);
		if (EIDlss::RayReconstructionSupported())
			TestTrue(TEXT("pending DLSS allows RR"), Panel->Rows.FindChecked(2).bApplied);
		Panel->Close();
	}
	if (!EIDlss::Supported() && !EIDlss::CommandLineOwnsSettings())
	{
		TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
		TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
		Panel->Setup(World, nullptr, nullptr, Box);
		Panel->Open(nullptr, false);
		Panel->ShowGroup(ei::options::ScreenGroup);
		Panel->Values["rtx_upscaling"] = 2;
		Panel->SetValue(TEXT("rtx_upscaling"), 0);
		TestEqual(TEXT("CL-697: stale DLSS can be cleared"), Panel->Values.at("rtx_upscaling"), 0);
		if (!EIFsr::SelectionBlock("fsr_upscaling", 0, 0))
		{
			Panel->Values["rtx_upscaling"] = 2;
			Panel->Values["fsr_upscaling"] = 0;
			Panel->SetValue(TEXT("aa_upscaling"), ei::options::merged::Fsr31);
			TestTrue(TEXT("replace unavailable DLSS in one edit"), !Panel->Values.at("rtx_upscaling") && Panel->Values.at("fsr_upscaling") == 1);
		}
		Panel->Close();
	}
	// CL-687: when an upscaler is active the pending method still selects the underlying filter.
	if ((EIFsr::UpscalingActive() || EIDlss::Enabled()) && !EIDlss::CommandLineOwnsSettings())
	{
		TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
		TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
		Panel->Setup(World, nullptr, nullptr, Box);
		Panel->Open(nullptr, false);
		Panel->ShowGroup(ei::options::ScreenGroup);
		Panel->Values["q_aa"] = 1;
		Panel->SetValue(TEXT("aa_upscaling"), ei::options::merged::Tsr);
		TestEqual(TEXT("TSR replaces FXAA in one edit"), Panel->Values.at("q_aa"), 5);
		TestTrue(TEXT("filter available before apply"), Panel->Rows.FindChecked(ei::options::MethodRow).bApplied);
		TestTrue(TEXT("providers cleared in draft"), Panel->Values.at("fsr_upscaling") == 0 && Panel->Values.at("rtx_upscaling") == 0);
		Panel->Close();
	}
	// CL-699: the merged row describes the campaign gate, including CL-565.
	if (EIDlssFG::Facts().engine || EIFsr::Facts().engine)
	{
		const TPair<const TCHAR*, const TCHAR*> Tips[] = {
			{TEXT("en"), TEXT("Stays on in campaign menus.")},
			{TEXT("ru"), TEXT("Работает в меню кампании.")},
			{TEXT("de"), TEXT("Bleibt in Kampagnenmenüs aktiv.")}};
		for (const auto& [Lang, Expected] : Tips)
		{
			EIText::SetLanguage(Lang);
			TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
			TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
			Panel->Setup(World, nullptr, nullptr, Box);
			Panel->Open(nullptr, false);
			Panel->ShowGroup(ei::options::ScreenGroup);
			const auto* Row = Panel->Rows.Find(ei::options::FramesRow);
			TestTrue(Expected, Row && Row->Tip.Contains(Expected));
			Panel->Close();
		}
	}
	return !HasAnyErrors();
}
#endif
