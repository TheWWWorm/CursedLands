// The remake's view and camera extras in play: the village's opening view, the
// see-through and first-person checks of the smoke runs.
#include "Camera/CameraComponent.h"
#include "EIBriefings.h"
#include "EIConsoleSubsystem.h"
#include "EIDiagnostics.h"
#include "EIHUD.h"
#include "EICameraPawn.h"
#include "EICampaignSubsystem.h"
#include "EIFigureComponent.h"
#include "EIFormats_camera.h"
#include "EIGfxDetect.h"
#include "EILever.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIOptionsScreen.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "HighResScreenshot.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

// -EIPlayOptionTabs: what each tab's link showed (PortExtrasFields "option_tabs").
static TSharedPtr<FJsonObject> OptionTabNow;
static TArray<TSharedPtr<FJsonValue>> OptionTabsDone;
// Every options page's rows after that walk ("option_pages").
static TArray<TSharedPtr<FJsonValue>> OptionPagesDone;

namespace
{
ei::daylight::Zone PortZoneRecord(const UObject* Context, const FString& Id)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (Data && Data->IsOpen())
	{
		const auto Zones = ei::daylight::parseCampaign(Data->Game().text("map.txt")).zones;
		for (const ei::daylight::Zone& Z : Zones)
		{
			if (FString(UTF8_TO_TCHAR(Z.id.c_str())).Equals(Id, ESearchCase::IgnoreCase)) return Z;
		}
	}
	return ei::daylight::Zone();
}
}

void AEIPlayGameMode::VillageStartView()
{
	const auto* PC = GetWorld()->GetFirstPlayerController();
	auto* Cam = PC ? Cast<AEICameraPawn>(PC->GetPawn()) : nullptr;
	if (Cam && Cam->ApplyZoneStartView(CurrentZone, Party.IsEmpty() ? nullptr : Party[0].Get())) ++StartViewsApplied;
}

void AEICameraPawn::RestoreSavedPose(const FVector& At, float InYaw, float InDistance, float InTilt)
{
	SetPose(At, InYaw, InDistance, InTilt);
	MarkPoseRestored(InTilt);
	if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this)) Campaign->bZoneViewInitialized = true;  // _zone_view_initialized
}

bool AEICameraPawn::ApplyZoneStartView(const FString& ZoneId, AActor* Leader)
{
	bool bApplied = false;
	// CameraRig.village_start_view: the first view of the run, or every entry with the option.
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	const bool bReset = !Campaign || !Campaign->bZoneViewInitialized || EIOptions::Get("village_start_view") == 1;
	if (Campaign) Campaign->bZoneViewInitialized = true;
	const ei::daylight::Zone Zone = PortZoneRecord(this, ZoneId);
	if (Zone.type != "brief")
	{
		return false;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (bReset && Data && Data->IsOpen() && !Zone.camera.empty() && Zone.camera.find_first_of("/\\") == std::string::npos && Zone.camera.find("..") == std::string::npos)
	{
		const ei::Bytes File = Data->Game().readFile("camera/" + Zone.camera + ".cam");
		const ei::camera::CamPose Pose = ei::camera::firstPose(File.data(), File.size());
		if (Pose.valid)
		{
			SetViewAngle(EIUnreal::PosD(Pose.eye), FVector(Pose.back.x, -Pose.back.y, Pose.back.z));
			bApplied = true;
		}
	}
	if (Leader)
	{
		Focus(Leader->GetActorLocation());
		Follow(EIOptions::Get("cam_follow") == 1 ? Leader : nullptr);
	}
	return bApplied;
}

namespace
{
// CL-144: the leader's feet once a second (EI metres), to see a fall through a deck as it happens.
FString GLeaderZTrace;
double GLeaderZNext = 0.0;
}

void AEIPlayGameMode::PortExtrasTick(float DeltaSeconds)
{
	EIGfxDetect::WatchTick(GetWorld(), DeltaSeconds);
	if (UEIDiagnostics* Diagnostics = UEIDiagnostics::Get(this); Diagnostics && !bDiagnosticsNoted)
	{
		bDiagnosticsNoted = true;
		Diagnostics->Note(TEXT("zone ") + CurrentZone);
	}
	if (bStartViewPending)
	{
		bStartViewPending = false;
		VillageStartView();
	}
	if (PlayLog.IsEmpty())
	{
		return;
	}
	if (!Party.IsEmpty() && Party[0] && GetWorld()->GetTimeSeconds() >= GLeaderZNext)
	{
		GLeaderZNext = GetWorld()->GetTimeSeconds() + 1.0;
		const FVector Feet = Party[0]->GetNavAgentLocation();
		GLeaderZTrace += FString::Printf(TEXT("%.0f:%.2f,%.2f,%.2f/%d "), GetWorld()->GetTimeSeconds(), Feet.X / 100.0, -Feet.Y / 100.0, Feet.Z / 100.0,
			int32(Party[0]->GetCharacterMovement()->MovementMode.GetValue()));
	}
	// -EIPlayLookDown=<degrees>: the eye view tilted, a shot of the body at 70 %.
	static float LookDown = 0.0f;
	static const bool bLookDown = FParse::Value(FCommandLine::Get(), TEXT("EIPlayLookDown="), LookDown);
	static bool bLookShot = false;
	if (bLookDown && Elapsed >= PlaySeconds * 0.4f)
	{
		if (AEIPlayerController* LookPC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController())) LookPC->SmokeLookPitch(LookDown);
		if (!bLookShot && Elapsed >= PlaySeconds * 0.7f)
		{
			bLookShot = true;
			FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-look.png"), false, false);
		}
	}
	// -EIPlayZoomOut: the wheel all the way out, as far as the view may go.
	static const bool bZoomOut = FParse::Param(FCommandLine::Get(), TEXT("EIPlayZoomOut"));
	if (bZoomOut && Elapsed >= PlaySeconds * 0.3f)
	{
		if (const APlayerController* ZoomPC = GetWorld()->GetFirstPlayerController())
		{
			if (AEICameraPawn* ZoomCam = Cast<AEICameraPawn>(ZoomPC->GetPawn())) ZoomCam->Zoom(-1.0f);
		}
	}
	// -EIGfxWatchClick=lower|hide: the notice's own word, through the field's click, once it is up;
	// a shot of it first (the texts in the player's language at this window's size).
	static FString WatchWord;
	static const bool bWatchClick = FParse::Value(FCommandLine::Get(), TEXT("EIGfxWatchClick="), WatchWord);
	static int32 WatchStep = 0;
	static double WatchAt = 0.0;
	TSharedRef<FJsonObject> WatchState = MakeShared<FJsonObject>();
	if (bWatchClick && WatchStep < 2 && FPlatformTime::Seconds() >= WatchAt)
	{
		EIGfxDetect::WatchFields(*WatchState);
		if (WatchState->GetBoolField(TEXT("gfx_watch_visible")))
		{
			WatchAt = FPlatformTime::Seconds() + 1.0;
			if (WatchStep == 0)
			{
				FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-watch.png"), true, false);
			}
			else if (AEIPlayerController* WatchPC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
			{
				int32 VX = 0, VY = 0;
				WatchPC->GetViewportSize(VX, VY);
				const float K = FMath::Min(VX / 800.0f, VY / 600.0f);
				const float OriginX = (VX - 800.0f * K) * 0.5f, OriginY = (VY - 600.0f * K) * 0.5f;
				WatchPC->PlaceCursor(FMath::RoundToInt(OriginX + (WatchWord == TEXT("lower") ? 320.0f : 480.0f) * K), FMath::RoundToInt(OriginY + 98.0f * K));
				WatchPC->SmokeClick();
			}
			++WatchStep;
		}
	}
	// -EIPlayStrip: real presses on the strip's cells through the HUD's click path, with their
	// state; a villager under the pointer shows its name.
	static const bool bStrip = FParse::Param(FCommandLine::Get(), TEXT("EIPlayStrip"));
	static int32 StripStep = 0;
	if (bStrip && StripStep < 5 && Elapsed >= PlaySeconds * (0.3f + 0.08f * StripStep))
	{
		APlayerController* Base = GetWorld()->GetFirstPlayerController();
		AEIPlayerController* StripPC = Cast<AEIPlayerController>(Base);
		AEIHUD* Hud = Base ? Cast<AEIHUD>(Base->GetHUD()) : nullptr;
		if (StripPC && Hud)
		{
			int32 VX = 0, VY = 0;
			StripPC->GetViewportSize(VX, VY);
			const float K = float(VY) / 600.0f;
			// Follow, Follow again, Use, Use again, then the pointer on the nearest other unit.
			if (StripStep < 4)
			{
				const bool bHit = Hud->ClickHud(10.0f * K, (StripStep < 2 ? 490.0f : 450.0f) * K)
					&& Hud->ReleaseHud(10.0f * K, (StripStep < 2 ? 490.0f : 450.0f) * K, true);  // the cell acts on the release
				StripLog += FString::Printf(TEXT("%d:%d,%d,%d "), StripStep, bHit ? 1 : 0, StripPC->StripFollowOn() ? 1 : 0, StripPC->StripScienceOn() ? 1 : 0);
				// The figure as drawn: both cells, the picked one larger with its add.
				if (StripStep < 3) FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + FString::Printf(TEXT("-strip%d.png"), StripStep), true, false);
			}
			else
			{
				const AEIUnit* Nearest = nullptr;
				for (const AEIUnit* U : Units)
				{
					if (U && U->IsAlive() && !U->bPlayerUnit && (!Nearest || FVector::DistSquared(U->GetActorLocation(), Party[0]->GetActorLocation()) < FVector::DistSquared(Nearest->GetActorLocation(), Party[0]->GetActorLocation())) && !U->MobName.IsEmpty())
					{
						Nearest = U;
					}
				}
				FVector2D Screen;
				if (Nearest && StripPC->ProjectWorldLocationToScreen(Nearest->GetActorLocation(), Screen)) StripPC->SetMouseLocation(int32(Screen.X), int32(Screen.Y));
			}
		}
		++StripStep;
	}
	// -EIPlayExtraPages (with -EIPlayEsc=options): this port's option pages in turn, a shot of each.
	static int32 PageStep = 0;
	static double PageAt = 0.0;
	if (PageStep == 0 && !(OptionsPanel.IsValid() && OptionsPanel->IsUp()) && Elapsed >= PlaySeconds * 0.3f && FParse::Param(FCommandLine::Get(), TEXT("EIPlayExtraPages")))
	{
		OpenOptions();
	}
	if (OptionsPanel.IsValid() && OptionsPanel->IsUp() && FParse::Param(FCommandLine::Get(), TEXT("EIPlayExtraPages")))
	{
		static const int32 Pages[] = {ei::options::RemakeGroup, ei::options::CameraGroup, ei::options::AdvancedGroup, ei::options::DirectKeysGroup, ei::options::InterfaceGroup, ei::options::GameplayGroup, 2};
		const double Now = FPlatformTime::Seconds();
		if (PageStep < int32(UE_ARRAY_COUNT(Pages)) * 2 && Now >= PageAt)
		{
			PageAt = Now + 0.6;
			const int32 Page = Pages[PageStep / 2];
			if (PageStep % 2 == 0)
			{
				OptionsPanel->ShowGroup(Page);
			}
			else
			{
				FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + FString::Printf(TEXT("-extra%d.png"), Page), true, false);
				ExtraPagesShot += FString::Printf(TEXT("%d:%d "), Page, OptionsPanel->Rows.Num());
			}
			++PageStep;
		}
		else if (PageStep >= int32(UE_ARRAY_COUNT(Pages)) * 2 && Now >= PageAt)
		{
			OptionsPanel->Cancel();
			CloseEscMenu();
		}
	}
	// -EIPlayOptionTabs: every page a page opens (ei::options::Links). Real clicks on the tab (a page under a tab is
	// shown), on its link row and on the opened page's « row, with a shot of both and where each click led.
	static const bool bOptionTabs = FParse::Param(FCommandLine::Get(), TEXT("EIPlayOptionTabs"));
	static int32 TabStep = 0;
	static double TabAt = 0.0;
	if (bOptionTabs && TabStep == 0 && !(OptionsPanel.IsValid() && OptionsPanel->IsUp()) && Elapsed >= PlaySeconds * 0.3f)
	{
		OpenOptions();
	}
	if (bOptionTabs && OptionsPanel.IsValid() && OptionsPanel->IsUp())
	{
		const int32 Count = int32(UE_ARRAY_COUNT(ei::options::Links));
		const double Now = FPlatformTime::Seconds();
		const FString Prefix = FPaths::GetBaseFilename(PlayLog, false);
		if (TabStep < Count * 6 && Now >= TabAt)
		{
			TabAt = Now + 0.6;
			const ei::options::PageLink& Lk = ei::options::Links[TabStep / 6];
			switch (TabStep % 6)
			{
			case 0:
				if (ei::options::parent(Lk.page) < 0)
				{
					OptionsPanel->ClickAt(SEIOptions::GroupPoint(Lk.page), false);
				}
				else
				{
					OptionsPanel->ShowGroup(Lk.page);
				}
				break;
			case 1:
			{
				const SEIOptions::FRow* Row = OptionsPanel->Rows.Find(Lk.row);
				OptionTabNow = MakeShared<FJsonObject>();
				OptionTabNow->SetNumberField(TEXT("tab"), OptionsPanel->Group);
				OptionTabNow->SetStringField(TEXT("tab_title"), OptionsPanel->Title(OptionsPanel->Group));
				OptionTabNow->SetNumberField(TEXT("rows"), OptionsPanel->Rows.Num());
				OptionTabNow->SetNumberField(TEXT("row"), Lk.row);
				OptionTabNow->SetNumberField(TEXT("to"), Row ? Row->To : -1);
				OptionTabNow->SetBoolField(TEXT("link"), Row && Row->Kind == ei::options::RowKind::Link);
				OptionTabNow->SetStringField(TEXT("label"), Row ? Row->Label : FString());
				OptionTabNow->SetStringField(TEXT("help"), Row ? Row->Tip : FString());
				FScreenshotRequest::RequestScreenshot(Prefix + FString::Printf(TEXT("-tab%d-row%d.png"), Lk.page, Lk.row), true, false);
				break;
			}
			case 2:
				OptionsPanel->ClickAt(SEIOptions::RowPoint(Lk.row, false), false);
				break;
			case 3:
			{
				const SEIOptions::FRow* Back = OptionsPanel->Rows.Find(ei::options::BackRow);
				OptionTabNow->SetNumberField(TEXT("opened"), OptionsPanel->Group);
				OptionTabNow->SetStringField(TEXT("title"), OptionsPanel->Title(OptionsPanel->Group));
				OptionTabNow->SetNumberField(TEXT("back_to"), Back ? Back->To : -1);
				OptionTabNow->SetStringField(TEXT("back_label"), Back ? Back->Label : FString());
				FScreenshotRequest::RequestScreenshot(Prefix + FString::Printf(TEXT("-tab%d-section%d.png"), Lk.page, Lk.to), true, false);
				break;
			}
			case 4:
				OptionsPanel->ClickAt(SEIOptions::RowPoint(ei::options::BackRow, false), false);
				break;
			default:
				OptionTabNow->SetNumberField(TEXT("returned"), OptionsPanel->Group);
				OptionTabsDone.Add(MakeShared<FJsonValueObject>(OptionTabNow));
				break;
			}
			++TabStep;
		}
		else if (TabStep < Count * 6 + ei::options::TabCount * 2 + 2 && Now >= TabAt)
		{
			// Each of the ten tabs as its button opens it: a click, then a shot ("-page<group>.png"). Then Display again
			// with the pointer on its merged row, the menu's longest help ("-help-method.png").
			TabAt = Now + 0.6;
			const int32 Index = (TabStep - Count * 6) / 2;
			const bool bHelp = Index >= ei::options::TabCount;
			if ((TabStep - Count * 6) % 2 == 0)
			{
				OptionsPanel->ClickAt(SEIOptions::GroupPoint(bHelp ? ei::options::ScreenGroup : ei::options::TabOrder[Index]), false);
				if (bHelp)
				{
					OptionsPanel->HoverAt(SEIOptions::RowPoint(ei::options::MethodRow, false));
				}
			}
			else
			{
				FScreenshotRequest::RequestScreenshot(bHelp ? Prefix + TEXT("-help-method.png") : Prefix + FString::Printf(TEXT("-page%d.png"), OptionsPanel->Group), true, false);
			}
			++TabStep;
		}
		else if (TabStep >= Count * 6 + ei::options::TabCount * 2 + 2 && Now >= TabAt)
		{
			// Every page as the player reads it: each row's label, help and choices (the translation check).
			for (int32 Page = 0; Page < 32; ++Page)
			{
				// No such page, the keys without a row, and the pages whose rows moved to Camera, Gamepad and Display.
				if (Page == 27 || Page == ei::options::HiddenGroup || Page == ei::options::DirectGroup || Page == ei::options::DirectPadGroup || Page == ei::options::FsrGroup)
				{
					continue;
				}
				OptionsPanel->ShowGroup(Page);
				TArray<TSharedPtr<FJsonValue>> PageRows;
				for (const auto& It : OptionsPanel->Rows)
				{
					const auto RowJson = MakeShared<FJsonObject>();
					RowJson->SetNumberField(TEXT("row"), It.Key);
					RowJson->SetStringField(TEXT("name"), It.Value.Name);
					// The stored value the row shows (an options file's vsync=2 must read 1 here).
					if (const auto Stored = OptionsPanel->Values.find(std::string(TCHAR_TO_UTF8(*It.Value.Name))); Stored != OptionsPanel->Values.end())
					{
						RowJson->SetNumberField(TEXT("value"), Stored->second);
					}
					RowJson->SetStringField(TEXT("label"), It.Value.Label);
					RowJson->SetStringField(TEXT("help"), It.Value.Tip);
					TArray<TSharedPtr<FJsonValue>> ChoiceTexts;
					for (const FString& Choice : It.Value.Choices)
					{
						ChoiceTexts.Add(MakeShared<FJsonValueString>(Choice));
					}
					RowJson->SetArrayField(TEXT("choices"), ChoiceTexts);
					PageRows.Add(MakeShared<FJsonValueObject>(RowJson));
				}
				const auto PageJson = MakeShared<FJsonObject>();
				PageJson->SetNumberField(TEXT("group"), Page);
				PageJson->SetStringField(TEXT("title"), OptionsPanel->Title(Page));
				PageJson->SetArrayField(TEXT("rows"), PageRows);
				OptionPagesDone.Add(MakeShared<FJsonValueObject>(PageJson));
			}
			OptionsPanel->Cancel();
			CloseEscMenu();
		}
	}
	// -EIPlaySaveTransfer: a save, its backup and the backup back into new slots.
	static const bool bTransfer = FParse::Param(FCommandLine::Get(), TEXT("EIPlaySaveTransfer"));
	static int32 TransferStep = 0;
	if (bTransfer && TransferStep == 0 && Elapsed >= PlaySeconds * 0.4f && !Party.IsEmpty())
	{
		TransferStep = 1;
		QuickSave();
	}
	if (bTransfer && TransferStep == 1 && Elapsed >= PlaySeconds * 0.6f)
	{
		TransferStep = 2;
		SaveListBefore = EISaves::List().Num();
		const FString File = FPaths::GetBaseFilename(PlayLog, false) + TEXT(".eisaves");
		SaveTransferResult = EISaveTransfer::ExportToFile(File);
		int32 Count = 0;
		SaveTransferResult += TEXT(" | ") + EISaveTransfer::ImportFromFile(File, &Count);
		SaveListAfter = EISaves::List().Num();
		// A damaged backup and a wrong format are refused, nothing written.
		SaveTransferResult += TEXT(" | ") + EISaveTransfer::Restore(TEXT("{\"format\":\"other\"}"));
	}
	// -EIPlaySeeThrough[=off]: a hero is put behind the nearest tall object from
	// the camera. The fade itself runs as in play, from the camera's own tick.
	static const bool bSee = FParse::Param(FCommandLine::Get(), TEXT("EIPlaySeeThrough"));
	static bool bPlaced = false, bShotBefore = false, bShotFaded = false, bShotOff = false, bOff = false;
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	AEICameraPawn* Cam = PC ? Cast<AEICameraPawn>(PC->GetPawn()) : nullptr;
	if (bSee && Cam && Map && !Party.IsEmpty() && Party[0])
	{
		const FString Prefix = FPaths::GetBaseFilename(PlayLog, false);
		// -EIPlaySeeThroughLever: the view on the zone's lever, for the shots.
		static bool bLeverView = false;
		if (!bLeverView && FParse::Param(FCommandLine::Get(), TEXT("EIPlaySeeThroughLever")))
		{
			bLeverView = true;
			for (const TPair<int64, TObjectPtr<AEILever>>& Pair : Map->AllLevers())
			{
				if (Pair.Value && Pair.Value->FadeId >= 0)
				{
					Cam->Follow(nullptr);
					Cam->Focus(Pair.Value->GetActorLocation());
					break;
				}
			}
		}
		if (!bShotBefore && Elapsed >= PlaySeconds * 0.25f)
		{
			bShotBefore = true;
			FScreenshotRequest::RequestScreenshot(Prefix + TEXT("-see-before.png"), false, false);
		}
		if (!bPlaced && Elapsed >= PlaySeconds * 0.3f)
		{
			Cam->Follow(nullptr);
			FVector Foot;
			if (Map->SeeThroughFootBehind(Cam->Camera->GetComponentLocation(), Foot, FParse::Param(FCommandLine::Get(), TEXT("EIPlaySeeThroughLever"))))
			{
				Party[0]->SetActorLocation(Foot + FVector(0.0, 0.0, Party[0]->GetSimpleCollisionHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
				for (int32 I = 1; I < Party.Num(); ++I) if (Party[I]) Party[I]->SetActorLocation(Foot + FVector(0.0, 0.0, Party[I]->GetSimpleCollisionHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
				bPlaced = true;
			}
		}
		if (bPlaced && !bShotFaded && Elapsed >= PlaySeconds * 0.6f)
		{
			bShotFaded = true;
			FScreenshotRequest::RequestScreenshot(Prefix + TEXT("-see-faded.png"), false, false);
		}
		if (bPlaced && !bOff && Elapsed >= PlaySeconds * 0.65f)
		{
			bOff = true;
			Map->Stats.Add(TEXT("see_through_fading_on"), Map->Stats.FindRef(TEXT("see_through_fading")));
			Map->Stats.Add(TEXT("see_through_alpha_on"), Map->Stats.FindRef(TEXT("see_through_alpha")));
			EIOptions::Set("cam_see_through", 0);
		}
		if (bOff && !bShotOff && Elapsed >= PlaySeconds * 0.8f)
		{
			bShotOff = true;
			FScreenshotRequest::RequestScreenshot(Prefix + TEXT("-see-off.png"), false, false);
		}
	}
}

void AEIPlayGameMode::PortExtrasFields(FJsonObject& J) const
{
	const APlayerController* Base = GetWorld()->GetFirstPlayerController();
	const AEIPlayerController* PC = Cast<AEIPlayerController>(Base);
	const AEICameraPawn* Cam = Base ? Cast<AEICameraPawn>(Base->GetPawn()) : nullptr;
	J.SetNumberField(TEXT("start_views_applied"), StartViewsApplied);
	EIGfxDetect::WatchFields(J);
	if (PC) PC->AimWheelFields(J);
	if (Cam)
	{
		J.SetNumberField(TEXT("camera_max_distance"), Cam->MaxDistance);
		J.SetNumberField(TEXT("camera_distance"), Cam->GetCameraDistance());
		// CL-642: how far the camera's pivot stands from the main hero on the ground (metres): a camera scrolled off by
		// a pointer outside the window ends far from a hero told to stand still.
		if (const AEIUnit* Hero = MainHero(this))
			J.SetNumberField(TEXT("camera_pivot_to_hero_m"), FVector::Dist2D(Cam->GetActorLocation(), Hero->GetActorLocation()) / 100.0);
	}
	J.SetStringField(TEXT("save_transfer"), SaveTransferResult);
	J.SetStringField(TEXT("extra_pages"), ExtraPagesShot);
	if (!OptionTabsDone.IsEmpty()) J.SetArrayField(TEXT("option_tabs"), OptionTabsDone);
	if (!OptionPagesDone.IsEmpty()) J.SetArrayField(TEXT("option_pages"), OptionPagesDone);
	J.SetNumberField(TEXT("save_list_before"), SaveListBefore);
	J.SetNumberField(TEXT("save_list_after"), SaveListAfter);
	if (const UEIConsoleSubsystem* Console = UEIConsoleSubsystem::Get(this)) Console->Fields(J);
	if (const UEIDiagnostics* Diagnostics = UEIDiagnostics::Get(this)) Diagnostics->Fields(J);
	if (const AEIHUD* Hud = Cast<AEIHUD>(Base ? Base->GetHUD() : nullptr))
	{
		J.SetNumberField(TEXT("strip_cells"), Hud->StripShown);
		J.SetNumberField(TEXT("strip_clicks"), Hud->StripClicks);
		J.SetStringField(TEXT("village_name"), Hud->VillageNameShown);
		J.SetStringField(TEXT("village_name_seen"), Hud->VillageNameSeen);
		J.SetStringField(TEXT("strip_log"), StripLog);
	}
	if (Cam)
	{
		J.SetBoolField(TEXT("camera_modern"), AEICameraPawn::ModernStyle());
		J.SetNumberField(TEXT("camera_vertical_fov"), Cam->VerticalFOV);
		J.SetNumberField(TEXT("camera_original_pitch"), Cam->OriginalPitch());
		J.SetBoolField(TEXT("eye_view"), Cam->IsEyeView());
	}
	if (PC)
	{
		J.SetNumberField(TEXT("direct_mode"), PC->DirectViewMode());
		J.SetNumberField(TEXT("option_control_mode"), EIOptions::Get("control_mode"));
	}
	if (!Party.IsEmpty() && Party[0] && Party[0]->Figure)
	{
		const UEIFigureComponent* F = Party[0]->Figure;
		J.SetBoolField(TEXT("eye_figure_on"), F->EyeViewOn());
		J.SetBoolField(TEXT("eye_torso_closed"), F->EyeTorsoClosed());
		J.SetNumberField(TEXT("eye_rim_vertices"), F->EyeRimVertices());
		J.SetNumberField(TEXT("eye_shadows"), F->EyeShadowCount());
		J.SetBoolField(TEXT("eye_detailed_head_shadow"), F->HasDetailedEyeShadow());
		{
			int32 Parts = 0, Cast = 0, CastDynamic = 0, Hidden = 0, SectionsCast = 0, InRayTracing = 0;
			F->ShadowState(Parts, Cast, CastDynamic, Hidden, SectionsCast, InRayTracing);
			J.SetNumberField(TEXT("figure_shadow_parts"), Parts);
			J.SetNumberField(TEXT("figure_shadow_cast"), Cast);
			J.SetNumberField(TEXT("figure_shadow_dynamic"), CastDynamic);
			J.SetNumberField(TEXT("figure_shadow_hidden"), Hidden);
			J.SetNumberField(TEXT("figure_shadow_sections"), SectionsCast);
			J.SetNumberField(TEXT("figure_shadow_raytracing"), InRayTracing);
		}
		J.SetNumberField(TEXT("eye_shift_cm"), F->EyeShift().Size());
	}
	// CL-144: where the leader's feet are against the floor under them (a bridge deck or the ground), in EI metres.
	if (!Party.IsEmpty() && Party[0])
		if (const AEIMapActor* Floors = AEIMapActor::Find(GetWorld()))
		{
			const FVector Feet = Party[0]->GetNavAgentLocation();
			J.SetNumberField(TEXT("leader_ex"), Feet.X / 100.0);
			J.SetNumberField(TEXT("leader_ey"), -Feet.Y / 100.0);
			J.SetNumberField(TEXT("leader_ez"), Feet.Z / 100.0);
			J.SetNumberField(TEXT("leader_floor_ez"), Floors->StandableHeightAtEI(Feet.X / 100.0, -Feet.Y / 100.0));
			J.SetNumberField(TEXT("leader_ground_ez"), Floors->HeightAtEI(Feet.X / 100.0, -Feet.Y / 100.0));
			J.SetNumberField(TEXT("leader_move_mode"), int32(Party[0]->GetCharacterMovement()->MovementMode.GetValue()));
			J.SetStringField(TEXT("leader_ez_trace"), GLeaderZTrace);
		}
}
