#include "EIViewportSmoke.h"

#include "Dom/JsonObject.h"
#include "EIGameViewportClient.h"
#include "EIMessageBox.h"
#include "EIPlayGameMode.h"
#include "EISaveScreens.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
const TCHAR* const OverLoadSlot = TEXT("smokeoverload");
int32 OverLoadStep = 0;
double OverLoadAt = 0.0;
bool bOverLoadSaved = false, bOverLoadSheetKept = false;
TSharedPtr<SEIMessageBox> OverLoadBox;
TWeakObjectPtr<UTexture2D> OverLoadSheet;
}  // namespace

void EIViewportSmoke::Tick(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds, bool bLoaded, const FString& PlayLog)
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayOverLoad"));
	if (!bOn || OverLoadStep >= 5)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();  // real time: the game over pauses the world
	if (!bLoaded)
	{
		if (OverLoadStep == 0 && Elapsed >= PlaySeconds * 0.3f)
		{
			bOverLoadSaved = Mode.SaveToSlot(OverLoadSlot, TEXT("Over load"));
			// A scripted failure persists even if a hero is still alive.
			Mode.GameOver(TEXT("game_over"), TEXT("game_over_msg"), FParse::Param(FCommandLine::Get(), TEXT("EIPlayScriptFailure")));
			OverLoadStep = 1;
			OverLoadAt = Now;
		}
		else if (OverLoadStep == 1 && Now - OverLoadAt >= 2.0 && Mode.SaveLoad.IsValid() && Mode.SaveLoad->IsUp())
		{
			// The save's row and the screen's own check, as a player picks it.
			SEISaveLoad& Screen = *Mode.SaveLoad;
			for (int32 Row = 0; Row < Screen.Saves.Num(); ++Row)
			{
				if (Screen.Saves[Row].Slot == OverLoadSlot)
				{
					OverLoadStep = 2;
					OverLoadAt = Now;
					Screen.Select(Row);
					Screen.Accept();
					break;
				}
			}
		}
		return;
	}
	UWorld* World = Mode.GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport)
	{
		return;
	}
	if (OverLoadStep == 2)
	{
		OverLoadStep = 3;
		OverLoadAt = Now;
	}
	else if (OverLoadStep == 3 && Now - OverLoadAt >= 1.0)
	{
		UTexture2D* Sheet = EIInterfaceTexture(&Mode, "saveload");
		OverLoadSheet = Sheet;
		OverLoadBox = SNew(SEIMessageBox);
		OverLoadBox->SetTexture(Sheet);
		Viewport->AddViewportWidgetContent(OverLoadBox.ToSharedRef(), 1100);
		OverLoadBox->Ask(TEXT("Load"), TEXT("A box whose sheet nothing else holds."), true, [](bool) {});
		GEngine->ForceGarbageCollection(true);
		OverLoadStep = 4;
		OverLoadAt = Now;
	}
	else if (OverLoadStep == 4 && Now - OverLoadAt >= 1.5)
	{
		bOverLoadSheetKept = OverLoadSheet.IsValid();
		if (!PlayLog.IsEmpty())
		{
			FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-overload.png"), true, false);
		}
		OverLoadStep = 5;
		OverLoadAt = Now;
	}
}

void EIViewportSmoke::Fields(FJsonObject& J, const UWorld* World)
{
	if (const UEIGameViewportClient* Viewport = World ? Cast<UEIGameViewportClient>(World->GetGameViewport()) : nullptr)
	{
		J.SetNumberField(TEXT("viewport_orphans"), Viewport->Orphans());
		J.SetNumberField(TEXT("viewport_orphans_visible"), Viewport->Orphans(true));
		J.SetNumberField(TEXT("viewport_orphans_removed"), Viewport->OrphansRemoved);
	}
	if (OverLoadStep > 0)
	{
		J.SetNumberField(TEXT("over_load_step"), OverLoadStep);
		J.SetBoolField(TEXT("over_load_saved"), bOverLoadSaved);
		J.SetBoolField(TEXT("over_load_sheet_kept"), bOverLoadSheetKept);
		// The box stays up for the run's last shot; it leaves with the run.
		if (OverLoadStep >= 5 && OverLoadBox.IsValid())
		{
			J.SetBoolField(TEXT("over_load_box_up"), OverLoadBox->IsUp());
		}
	}
}
