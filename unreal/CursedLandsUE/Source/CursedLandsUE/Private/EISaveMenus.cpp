// The in-game Esc menu and the Load / Save screen on AEIPlayGameMode
// (ui/game_hud.gd _open_menu, _close_menu, _on_signpost, _on_esc_board; the
// LoadPanel's closed / save_requested / load_requested handlers).
#include "Dom/JsonObject.h"
#include "RHITypes.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "EINetworkPanel.h"
#include "EICoopFrontend.h"
#include "EIGameData.h"
#include "EILoadingScreen.h"
#include "EIPlayGameState.h"
#include "EIMessageBox.h"
#include "EICameraPawn.h"
#include "EITouchActions.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIShaderWarmup.h"
#include "EISeatScreens.h"
#include "EIDlssFG.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "EIScriptSubsystem.h"
#include "EIOptionsScreen.h"
#include "EIText.h"
#include "EITravelMap.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "EIDiagnostics.h"
#include "Kismet/GameplayStatics.h"
#include "EIUIFont.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Misc/FileHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "EIViewportSmoke.h"
#include "EIHireSmoke.h"
#include "EIFrameGenSmoke.h"
#include "EIMarksPauseSmoke.h"

namespace
{
}  // namespace

bool AEICampaignViewController::IsLeaveBoxUp() const
{
	return LeaveBox.IsValid() && LeaveBox->IsUp();
}

void AEICampaignViewController::AnswerLeaveBox(bool bYes)
{
	if (IsLeaveBoxUp())
	{
		LeaveBox->Answer(bYes);
	}
}

SEIMessageBox* AEICampaignViewController::FieldLeaveBox()
{
	if (FieldEscMenuUp() || SeatGameOverUp() || SeatNoticeUp() || SeatEndingUp() || !FSlateApplication::IsInitialized()) return nullptr;
	UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	if (!Viewport) return nullptr;
	if (!LeaveBox.IsValid())
	{
		LeaveBoxTexture.Reset(EIInterfaceTexture(this, "saveload"));
		LeaveBox = SNew(SEIMessageBox);
		LeaveBox->SetTexture(LeaveBoxTexture.Get());
		Viewport->AddViewportWidgetContent(LeaveBox.ToSharedRef(), 40);
	}
	return LeaveBox.Get();
}

void AEICampaignViewController::EndPlay(const EEndPlayReason::Type Reason)
{
	ReleaseGameCursor();
	// A local body needs its AI released. On a client the authority retires
	// that connection's input, and travel may have already closed the driver.
	FieldDropDirectLeader(GetNetMode() != NM_Client);
	FieldGesture.cancel();
	if (auto* Camera = SeatCamera(); IsValid(Camera)) FieldStopTacticalInput(Camera);
	SyncDirectContext(false);
	SetDirectMouseLook(false);
	if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
	{
		if (TouchActions.IsValid()) Viewport->RemoveViewportWidgetContent(TouchActions.ToSharedRef());
		if (LeaveBox.IsValid()) Viewport->RemoveViewportWidgetContent(LeaveBox.ToSharedRef());
	}
	TouchActions.Reset();
	LeaveBox.Reset();
	LeaveBoxTexture.Reset();
	FieldRemoveAimWheel();
	Super::EndPlay(Reason);
}

bool AEIPlayGameMode::IsEscMenuOpen() const
{
	return EISeatScreensOf(const_cast<AEIPlayGameMode&>(*this)).EscUp();
}

FEISeatScreens EISeatScreensOf(AEIPlayGameMode& Mode)
{
	FEISeatScreens S;
	S.Authority = &Mode;
	S.Map = &Mode.TravelMap;
	S.Objectives = &Mode.Objectives;
	S.ObjectiveFrame = &Mode.ObjectivesFrame;
	S.Pending = &Mode.bObjectivesPending;
	S.Notice = Mode.DeathNoticeWidget();
	S.Menu = &Mode.EscMenu;
	S.Box = &Mode.MenuBox;
	S.Footer = &Mode.EscFooter;
	S.Options = &Mode.OptionsPanel;
	S.SaveLoad = &Mode.SaveLoad;
	S.Frame = &Mode.EscFrame;
	S.Saveload = &Mode.MenuSaveload;
	S.Scrollbar = &Mode.MenuScrollbar;
	return S;
}

bool FEISeatScreens::EscUp() const
{
	return (Frame && Frame->IsValid()) || (Menu && Menu->IsValid() && (*Menu)->IsUp()) || (SaveLoad && SaveLoad->IsValid() && (*SaveLoad)->IsUp())
		|| (Options && Options->IsValid() && (*Options)->IsUp());
}

FEISeatScreens AEICampaignViewController::FieldScreens() const
{
	FEISeatScreens S;
	const_cast<AEICampaignViewController*>(this)->SeatScreens(S);
	return S;
}

TSharedPtr<SEIDeathNotice> AEICampaignViewController::FieldDeathNotice() const
{
	return FieldScreens().Notice;
}

bool AEICampaignViewController::FieldEscMenuUp() const
{
	return FieldScreens().EscUp();
}

TSharedPtr<SEIEscMenu> AEICampaignViewController::FieldEscMenu()
{
	FEISeatScreens S;
	return SeatScreens(S) && S.Menu ? *S.Menu : nullptr;
}

TSharedPtr<SEIMessageBox> AEICampaignViewController::FieldEscQuestion()
{
	FEISeatScreens S;
	return SeatScreens(S) && S.Box ? *S.Box : nullptr;
}

TSharedPtr<SEIOptions> AEICampaignViewController::FieldOptions()
{
	FEISeatScreens S;
	return SeatScreens(S) && S.Options ? *S.Options : nullptr;
}

void AEICampaignViewController::FieldCoverEsc(bool bCovered)
{
	if (const auto Menu = FieldEscMenu()) Menu->SetCovered(bCovered);
}

void AEICampaignViewController::FieldQuitConfirmed()
{
	FEISeatScreens S;
	if (!SeatScreens(S) || !S.Valid()) return;
	FieldCloseEscMenu(false);
	// Only the campaign owner can end the session. A guest disconnects its own seat.
	if (S.Authority) S.Authority->EscQuitConfirmed();
	else if (auto* Frontend = UEICoopFrontend::Get(this)) Frontend->LeaveToMenu();
}

bool AEICampaignViewController::FieldEnsureEscMenu()
{
	// GameHUD's EscSignpost and its box, made once for the seat (CL-379; the host's and a guest's copies drifted).
	FEISeatScreens S;
	if (!SeatScreens(S) || !S.Valid()) return false;
	if (S.Menu->IsValid()) return true;
	if (!FSlateApplication::IsInitialized()) return false;
	// A seat with no game viewport (an isolated world) keeps its widgets unshown.
	UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
	const auto Show = [Viewport](const TSharedRef<SWidget>& Widget, int32 Z)
	{
		if (Viewport) Viewport->AddViewportWidgetContent(Widget, Z);
	};
	*S.Saveload = EIInterfaceTexture(this, "saveload");
	*S.Scrollbar = EIInterfaceTexture(this, "Scrollbar");
	*S.Menu = SNew(SEIEscMenu);
	*S.Box = SNew(SEIMessageBox);
	(*S.Box)->SetTexture(S.Saveload->Get());
	Show(S.Menu->ToSharedRef(), 41);
	Show(S.Box->ToSharedRef(), 43);
	// The signpost's own child (esc_signpost.gd BuildVersion): up and hidden with it.
	TWeakPtr<SEIEscMenu> Menu = *S.Menu;
	*S.Footer = SNew(SBox).Visibility_Lambda([Menu]
	{
		const TSharedPtr<SEIEscMenu> M = Menu.Pin();
		return M.IsValid() && M->IsUp() && !M->IsCovered() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
	})[EIFooter::Make(GetWorld(), false)];
	Show(S.Footer->ToSharedRef(), 41);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::reg::File Reg = Data && Data->IsOpen() && Data->Game().menus && Data->Game().menus->has("menus.reg")
		? ei::reg::parse(Data->Game().menus->read("menus.reg")) : ei::reg::File();
	(*S.Menu)->Setup(GetWorld(), ei::esc::regRects(Reg));
	TWeakObjectPtr<AEICampaignViewController> Self(this);
	(*S.Menu)->OnAction = [Self](const FString& Action)
	{
		if (AEICampaignViewController* Seat = Self.Get()) Seat->FieldEscAction(Action);
	};
	// Issue 142: a board the seat's game refuses (an original multiplayer game: no saving, no campaign load).
	(*S.Menu)->Locked = [Self](const FString& Action)
	{
		const AEICampaignViewController* Seat = Self.Get();
		return Seat && (Action == TEXT("save") || Action == TEXT("load")) && !Seat->FieldEscCampaignAllows(Action == TEXT("save"));
	};
	if (S.Authority) S.Authority->BuildEscScreens();
	return true;
}

void AEICampaignViewController::FieldOpenEscMenu()
{
	// GameHUD._open_menu: the frame as the game switched to its menus; single player pauses (SeatEscPause). Over the
	// travel map its panels are in the frame (the window with Slate), so the menu shows once that frame is taken.
	FEISeatScreens S;
	if (!SeatScreens(S) || !S.Valid() || S.EscUp() || EIShaderWarmup::Active() || !FieldEnsureEscMenu() || !S.Menu->IsValid()) return;
	*S.Frame = MakeShared<FEIFrozenFrame>();
	S.SetPaused(true);
	EIDlssFG::SuspendForViewportChange();
	SetShowMouseCursor(true);
	const TWeakPtr<FEIFrozenFrame> Frame = *S.Frame;
	FEIFrozenFrame::RequestModal(*S.Frame, [Self = TWeakObjectPtr<AEICampaignViewController>(this), Frame]
	{
		AEICampaignViewController* Seat = Self.Get();
		const TSharedPtr<FEIFrozenFrame> Captured = Frame.Pin();
		FEISeatScreens Now;
		if (!Seat || !Captured || !Seat->SeatScreens(Now) || !Now.Valid() || *Now.Frame != Captured || !Now.Menu->IsValid()) return;
		(*Now.Menu)->Open(Captured);
		// A Load screen opened before the captured frame arrived stays above the signpost.
		if (Now.SaveLoad && Now.SaveLoad->IsValid() && (*Now.SaveLoad)->IsUp())
		{
			(*Now.Menu)->SetCovered(true);
			if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetKeyboardFocus(Now.SaveLoad->ToSharedRef(), EFocusCause::SetDirectly);
		}
	});
}

void AEICampaignViewController::FieldCloseEscMenu(bool bRestorePause)
{
	// GameHUD._close_menu: back to the game alone, the frozen frame dropped and the pause given back.
	FEISeatScreens S;
	if (!SeatScreens(S) || !S.Valid() || !S.Menu->IsValid() || !S.EscUp()) return;
	(*S.Menu)->Close();
	if (S.Options->IsValid() && (*S.Options)->IsUp()) (*S.Options)->Close();
	if (S.Box->IsValid() && (*S.Box)->IsUp()) (*S.Box)->Answer(false);
	if (bRestorePause) S.SetPaused(false);
	S.Frame->Reset();
	if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetAllUserFocusToGameViewport();
}

void AEIPlayGameMode::OpenEscMenu()
{
	// The host seat's menu: the one GameHUD._open_menu of every seat (CL-379); this mode supplies its screens and pause.
	if (auto* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController())) PC->FieldOpenEscMenu();
}

void AEIPlayGameMode::BuildEscScreens()
{
	// The host's own screens beside the signpost FieldEnsureEscMenu built (its box is the Save / Load screen's too).
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!SaveLoad.IsValid())
	{
		SaveLoad = SNew(SEISaveLoad);
		if (Viewport) Viewport->AddViewportWidgetContent(SaveLoad.ToSharedRef(), 42);
		// SaveTransfer: Export saves and Import saves over the Save / Load screen's corner, as in the main menu.
		{
			TWeakObjectPtr<AEIPlayGameMode> Weak(this);
			const auto TransferButton = [Weak](const TCHAR* Text, bool bSave)
			{
				return SNew(SButton).OnClicked_Lambda([Weak, bSave]()
				{
					AEIPlayGameMode* M = Weak.Get();
					FString Path = TEXT("cursed-lands.eisaves");
					FParse::Value(FCommandLine::Get(), TEXT("EISaveTransfer="), Path);
					if (!M || (!FParse::Param(FCommandLine::Get(), TEXT("EISaveTransferNoDialog")) && !EISaveTransfer::ChooseFile(bSave, Path)))
					{
						return FReply::Handled();
					}
					int32 Count = 0;
					const FString Message = bSave ? EISaveTransfer::ExportToFile(Path) : EISaveTransfer::ImportFromFile(Path, &Count);
					if (M->MenuBox.IsValid())
					{
						M->MenuBox->Ask(EIText::T(TEXT("Load")), Message, true, [](bool) {});
					}
					if (!bSave && Count > 0 && M->SaveLoad.IsValid())
					{
						M->SaveLoad->Reload();
					}
					return FReply::Handled();
				}).Visibility_Lambda([Weak]()
				{
					const AEIPlayGameMode* M = Weak.Get();
					return M && M->SaveLoad.IsValid() && M->SaveLoad->IsUp() ? EVisibility::Visible : EVisibility::Collapsed;
				})[SNew(STextBlock).Text(FText::FromString(EIText::T(Text))).Font(EIUIFont::Sans(16)).ColorAndOpacity(FLinearColor(FColor(0xe0, 0xe0, 0xe0)))];
			};
			if (Viewport) Viewport->AddViewportWidgetContent(SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0.0f, 8.0f, 12.0f, 0.0f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f)[TransferButton(TEXT("Export saves"), true)]
					+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f)[TransferButton(TEXT("Import saves"), false)]
				], 44);
		}
		SaveLoad->Setup(GetWorld(), MenuSaveload, MenuScrollbar, MenuBox);
		TWeakObjectPtr<AEIPlayGameMode> Self(this);
		SaveLoad->OnLoad = [Self](const FString& Slot)
		{
			AEIPlayGameMode* M = Self.Get();
			return M && M->LoadSlot(Slot);
		};
		SaveLoad->OnSave = [Self](const FString& Slot, const FString& Name, const FEIFrozenFrame* Frame)
		{
			if (AEIPlayGameMode* M = Self.Get(); M && M->SaveToSlot(*Slot, Name, Frame))
			{
				M->LastSaveSlot = Slot;
				return true;
			}
			return false;
		};
		SaveLoad->BytesNeeded = [Self]() -> int64
		{
			AEIPlayGameMode* M = Self.Get();
			return M ? M->SaveBytesNeeded() : 0;
		};
		SaveLoad->OnClosed = [Self](bool bLoading)
		{
			AEIPlayGameMode* M = Self.Get();
			if (!M)
			{
				return;
			}
			if (M->bGameOverLoad)
			{
				// The game over's Load screen closed without a load: the main menu.
				M->bGameOverLoad = false;
				if (!bLoading)
				{
					M->EscResult = M->GameOverExit(false);
					return;
				}
			}
			M->CloseEscMenu(!bLoading);
		};
	}
}

void AEIPlayGameMode::CloseEscMenu(bool bRestorePause)
{
	// The host seat's close: the one GameHUD._close_menu of every seat (CL-379).
	if (auto* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController())) PC->FieldCloseEscMenu(bRestorePause);
}

bool AEIPlayerController::SeatScreens(FEISeatScreens& Out)
{
	// The host seat's menu lives on its game mode (its screens and smoke runs read it there).
	AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	if (!Mode) return false;
	Out = EISeatScreensOf(*Mode);
	return true;
}

void FEISeatScreens::SetPaused(bool bOn) const
{
	// The authority's world clock: single player pauses under the menu (GameHUD._open_menu; a session's mode refuses
	// SetPause, so a network game runs on). AUD-97148e7: only a pause the menu took is released.
	AEIPlayGameMode* Mode = Authority;
	if (!Mode) return;
	if (bOn)
	{
		Mode->bEscTickWhenPaused = Mode->PrimaryActorTick.bTickEvenWhenPaused;
		Mode->SetTickableWhenPaused(true);
		Mode->EscPause.Acquire(Mode);
	}
	else
	{
		Mode->EscPause.Release(Mode);
		Mode->SetTickableWhenPaused(Mode->bEscTickWhenPaused);
	}
}

void AEIPlayGameMode::EscAction(const FString& Action)
{
	// The one Esc board flow, a guest's too (ONE-esc); this mode supplies the host seat's screens.
	if (auto* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController())) PC->FieldEscAction(Action);
	else ++EscNotPorted;
}

void AEIPlayGameMode::EscQuitConfirmed()
{
	EscResult = GameOverExit(false);  // the main menu (a smoke run records it)
	if (!PlayLog.IsEmpty())
	{
		EscPause.Release(this);
	}
}

void AEIPlayGameMode::OpenSaveLoad(bool bSave, bool bSlide, bool bFromGameOver)
{
	if (!EscMenu.IsValid() || !EscMenu->IsUp())
	{
		OpenEscMenu();
	}
	if (!SaveLoad.IsValid())
	{
		return;
	}
	EscMenu->SetCovered(true);
	bGameOverLoad = bFromGameOver;
	bEscLoading = false;
	// Session.fresh_save_entry: the next "save<n>" with the game's time, allod and zone.
	FEISaveEntry Fresh;
	Fresh.bFresh = true;
	Fresh.Slot = EISaves::NewSlot();
	const UEIScriptSubsystem* Clock = UEIScriptSubsystem::Get(this);
	Fresh.GameHours = Clock ? float(Clock->GameHours) : 0.0f;
	Fresh.Allod = CurrentAllod();
	Fresh.Zone = CurrentZone.ToLower();
	SaveLoad->Open(bSave, EscFrame, bSlide, bSave ? &Fresh : nullptr);
}

bool AEIPlayGameMode::LoadSlot(const FString& Slot, FEISaveReply* Reply)
{
	if (!AllowsCampaignLoad()) {++LoadsRefused;return false;}
	if (!CheckLoadSlot(Slot, Reply)) return false;
	auto Accepted = [this, &Slot]
	{
		bEscLoading = true;
		++LoadRequests;
		EscResult = TEXT("load ") + Slot;
	};
	if (!PlayLog.IsEmpty() && !FParse::Param(FCommandLine::Get(), TEXT("EIPlayEscReload")))
	{
		Accepted();  // a smoke run records it (-EIPlayEscReload: loads)
		return true;
	}
	return OpenCampaignLevel(FString::Printf(TEXT("game=play?EILoad=%s"), *Slot), [this, &Slot, &Accepted]
	{
		Accepted();
		if (UEILoadingScreen* Loading = UEILoadingScreen::Get(this)) Loading->PrepareSave(Slot);
	});
}

bool AEIPlayGameMode::LoadLatest(FEISaveReply* Reply)
{
	// CL-172 (owner decision 2026-11-21): a co-op guest's Load takes the newest readable save of the two the
	// field writes, not the quick slot when the autosave is newer. F9 stays the quick slot.
	if (!AllowsCampaignLoad()) {++LoadsRefused;return false;}
	const FString Slot = EISaves::Latest();
	if (Slot.IsEmpty() || Slot == UEISaveGame::QuickSlot) return QuickLoad(Reply);
	return LoadSlot(Slot, Reply);
}

int64 AEIPlayGameMode::SaveBytesNeeded()
{
	// Audit 2026-11-10 P2: the complete save the write makes (the other zones, guests and the rest), and
	// without cancelling a trade in progress: this is only an estimate.
	TArray<uint8> Bytes;
	// The guests' progress is sent by the save itself, not by this estimate (load audit LDP).
	UEISaveGame* Save = MakeSaveGame(false, false);
	return Save && UGameplayStatics::SaveGameToMemory(Save, Bytes) ? int64(Bytes.Num()) : 0;
}

namespace
{
// -EIPlayEsc=extras: the fixture saves (written before the menu opens) and what the screen did.
const TCHAR* const ExtraSlots[3] = {TEXT("smokeextra1"), TEXT("smokeextra2"), TEXT("smokeextra3")};
FString ExtrasLog;

int32 ExtraRow(const SEISaveLoad& S, int32 Fixture)
{
	for (int32 I = 0; I < S.Saves.Num(); ++I)
	{
		if (S.Saves[I].Slot == ExtraSlots[Fixture])
		{
			return I;
		}
	}
	return -1;
}

void ExtrasNote(const SEISaveLoad& S, const TCHAR* What)
{
	ExtrasLog += FString::Printf(TEXT("%s: sel %d marked %d single %d; "), What, S.Sel, int32(S.Selection.marked.size()), S.Single() ? 1 : 0);
}
}  // namespace

// -EIPlayEsc=<save|load|delete|exit|resume|options> (not after a load): Esc at
// 30 % of the run, then in real seconds (the menu pauses the game): the
// -esc.png at +1, the board hovered at +1.5 (-esc-hover.png at +2), pressed at
// +2.5; save: the name "Smoke save" typed at +3.5, a -save.png at +4, saved at
// +4.5 (a second run's save asks to overwrite: -EIPlayEscOverwrite); load /
// delete: a -load.png at +4, the first row loaded / deleted (confirmed) at
// +4.5; exit: the quit box confirmed at +3.5. extras (the remake's Load
// screen extras): three fixture saves (no shot, the current zone) written
// before; at +3.5 the first clicked, the third Shift-clicked, the second
// Ctrl-clicked off, the pointer on a row; -load.png at +4 (two bars, the
// zone's picture, the rows' tip); at +4.5 Delete asks for two (answered No),
// the first renamed by F2 and typing (-rename.png); at +6 Enter applies it,
// the three are selected and deleted through the screen.
void AEIPlayGameMode::EscSmoke()
{
	OptionsSmoke();
	EIViewportSmoke::Tick(*this, Elapsed, PlaySeconds, LoadedSave != nullptr, PlayLog);
	EIHireSmoke::Tick(*this, Elapsed, PlaySeconds);
	EIMarksPauseSmoke::Tick(*this, Elapsed, PlaySeconds);
	EIFrameGenSmoke::Tick(*this, Elapsed, PlaySeconds);
	static FString Mode;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIPlayEsc="), Mode);
	if (!bOn || (LoadedSave && !FParse::Param(FCommandLine::Get(), TEXT("EIPlayEscLoaded"))) || EscSmokeStep >= 9)
	{
		return;
	}
	if (EscSmokeStep == 0)
	{
		if (!EIShaderWarmup::Active() && Elapsed >= PlaySeconds * 0.3f)
		{
			if (Mode == TEXT("extras"))
			{
				for (const TCHAR* Slot : ExtraSlots)
				{
					FFileHelper::SaveStringToFile(TEXT("fixture"), *EISaves::SlotPath(Slot));
					EISaves::WriteInfo(Slot, 30.0f, FString(), CurrentZone, FString(Slot).Replace(TEXT("smokeextra"), TEXT("Fixture ")));
				}
			}
			OpenEscMenu();
			EscSmokeClock = 0.0f;
			++EscSmokeStep;
		}
		return;
	}
	EscSmokeClock += FApp::GetDeltaTime();  // real time: the world is paused
	const float Steps[9] = {0.0f, 1.0f, 1.5f, 2.0f, 2.5f, 3.5f, 4.0f, 4.5f, 6.0f};
	if (EscSmokeClock < Steps[EscSmokeStep])
	{
		return;
	}
	const FString Base = FPaths::GetBaseFilename(PlayLog, false);
	int32 Board = -1;
	for (int32 I = 0; I < int32(ei::esc::Boards.size()); ++I)
	{
		const FString Action = UTF8_TO_TCHAR(ei::esc::Boards[size_t(I)].action);
		if (Action == Mode || ((Mode == TEXT("delete") || Mode == TEXT("extras")) && Action == TEXT("load")))
		{
			Board = I;
		}
	}
	switch (EscSmokeStep)
	{
	case 1:
		if (Mode == TEXT("resume"))
		{
			if (auto* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
			{
				PC->FieldClock(0);
				if (PC->IsPaused()) EscResult = TEXT("pause locked");
			}
			if (EscFrame.IsValid() && EscFrame->Grey.IsValid()) EscResult += TEXT(" frozen frame");
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-esc.png"), true, false);
		break;
	case 2:
		if (EscMenu.IsValid() && EscMenu->IsUp())
		{
			if (Board >= 0)
			{
				// The pointer at the centre of the board's menus.reg rect.
				UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
				const ei::reg::File Reg = Data && Data->IsOpen() && Data->Game().menus ? ei::reg::parse(Data->Game().menus->read("menus.reg")) : ei::reg::File();
				const auto Rects = ei::esc::regRects(Reg);
				const auto& R = Rects[size_t(Board)];
				EscMenu->HoverAt(FVector2f((R[0] + R[2]) * 0.5f, (R[1] + R[3]) * 0.5f));
			}
		}
		break;
	case 3:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-esc-hover.png"), true, false);
		break;
	case 4:
		if (EscMenu.IsValid() && EscMenu->IsUp())
		{
			EscMenu->Press(Board >= 0 ? Board : 2);
		}
		break;
	case 5:
		if (Mode == TEXT("save") && SaveLoad.IsValid() && SaveLoad->IsUp())
		{
			for (const TCHAR C : FString(TEXT("Smoke save")))
			{
				SaveLoad->TypeChar(C);
			}
		}
		else if (Mode == TEXT("exit") && MenuBox.IsValid() && MenuBox->IsUp())
		{
			MenuBox->Answer(true);
		}
		else if (Mode == TEXT("extras") && SaveLoad.IsValid() && SaveLoad->IsUp())
		{
			SEISaveLoad& S = *SaveLoad;
			const int32 A = ExtraRow(S, 0), B = ExtraRow(S, 1), C = ExtraRow(S, 2);
			ExtrasLog += FString::Printf(TEXT("rows %d %d %d of %d; "), A, B, C, S.Saves.Num());
			if (A >= 0 && B >= 0 && C >= 0 && FMath::Max3(A, B, C) < ei::saves::Rows)
			{
				S.ClickAt(SEISaveLoad::RowCentre(A), false);
				ExtrasNote(S, TEXT("click"));
				S.ClickAt(SEISaveLoad::RowCentre(C), false, true);
				ExtrasNote(S, TEXT("shift"));
				S.ClickAt(SEISaveLoad::RowCentre(B), false, false, true);
				ExtrasNote(S, TEXT("ctrl"));
				S.PointAt(SEISaveLoad::RowCentre(FMath::Min(A, C)));
			}
		}
		break;
	case 6:
		if (SaveLoad.IsValid() && SaveLoad->IsUp())
		{
			FScreenshotRequest::RequestScreenshot(Base + (Mode == TEXT("save") ? TEXT("-save.png") : TEXT("-load.png")), true, false);
		}
		break;
	case 7:
		if (SaveLoad.IsValid() && SaveLoad->IsUp())
		{
			if (Mode == TEXT("save"))
			{
				if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayEscOverwrite")) && SaveLoad->Saves.Num() > 1)
				{
					SaveLoad->Select(1);  // an older save: asks "overwrite" first
				}
				SaveLoad->ClickAt(FVector2f(200.0f, 550.0f), false);  // the check
				if (MenuBox.IsValid() && MenuBox->IsUp())
				{
					MenuBox->Answer(true);
				}
			}
			else if (Mode == TEXT("extras"))
			{
				SEISaveLoad& S = *SaveLoad;
				// Delete with two selected: the remake's count box, answered No.
				const int32 Deleted = S.Deletes;
				S.ClickAt(FVector2f(400.0f, 550.0f), false);
				ExtrasLog += FString::Printf(TEXT("delete box \"%s\"; "), *S.LastDeleteMessage);
				if (MenuBox.IsValid() && MenuBox->IsUp())
				{
					MenuBox->Answer(false);
				}
				ExtrasLog += FString::Printf(TEXT("kept %d; "), S.Deletes - Deleted);
				const int32 A = ExtraRow(S, 0);
				S.ClickAt(SEISaveLoad::RowCentre(A), false);
				S.BeginRename();
				for (const TCHAR Ch : EIText::T(TEXT("Save name")))
				{
					S.TypeChar(Ch);
				}
				ExtrasNote(S, TEXT("rename"));
				ExtrasLog += FString::Printf(TEXT("renaming %d edit \"%s\"; "), S.bRenaming ? 1 : 0, *S.Edit);
				FScreenshotRequest::RequestScreenshot(Base + TEXT("-rename.png"), true, false);
			}
			else if (Mode == TEXT("delete"))
			{
				// The newest "save<n>" row, through its row's click and the Delete sprite.
				for (int32 I = 0; I < SaveLoad->Saves.Num(); ++I)
				{
					if (SaveLoad->Saves[I].Slot.StartsWith(TEXT("save")))
					{
						SaveLoad->Select(I);
						break;
					}
				}
				LastSaveSlot = SaveLoad->Sel >= 0 ? SaveLoad->Saves[SaveLoad->Sel].Slot : FString();
				SaveLoad->ClickAt(FVector2f(400.0f, 550.0f), false);
				if (MenuBox.IsValid() && MenuBox->IsUp())
				{
					MenuBox->Answer(true);
				}
			}
			else
			{
				SaveLoad->ClickAt(SEISaveLoad::RowCentre(0), true);  // the newest, double clicked
			}
		}
		break;
	default:
		if (Mode == TEXT("extras") && SaveLoad.IsValid() && SaveLoad->IsUp())
		{
			SEISaveLoad& S = *SaveLoad;
			S.Accept();  // Enter: the new name
			const FEISaveEntry Renamed = EISaves::Read(ExtraSlots[0]);
			ExtrasLog += FString::Printf(TEXT("renamed %d \"%s\" zone %s; "), S.Renames, *Renamed.Name, *Renamed.Zone);
			const int32 A = ExtraRow(S, 0), C = ExtraRow(S, 2);
			S.ClickAt(SEISaveLoad::RowCentre(A), false);
			S.ClickAt(SEISaveLoad::RowCentre(C), false, true);
			ExtrasNote(S, TEXT("all three"));
			const int32 Deleted = S.Deletes;
			S.DeleteSelected();
			if (MenuBox.IsValid() && MenuBox->IsUp())
			{
				MenuBox->Answer(true);
			}
			int32 Left = 0;
			for (const TCHAR* Slot : ExtraSlots)
			{
				Left += IFileManager::Get().FileExists(*EISaves::SlotPath(Slot)) || IFileManager::Get().FileExists(*EISaves::SlotPath(Slot, TEXT("info.sav"))) ? 1 : 0;
			}
			ExtrasLog += FString::Printf(TEXT("deleted %d left %d"), S.Deletes - Deleted, Left);
		}
		if (OptionsPanel.IsValid() && OptionsPanel->IsUp() && OptionsSmokeStep > 0 && OptionsSmokeStep < 17)
		{
			return;  // -EIPlayOptions still drives the screen
		}
		// The rest of the run unpaused (the menu closed by its action).
		if (IsEscMenuOpen())
		{
			CloseEscMenu();
		}
		break;
	}
	++EscSmokeStep;
}

void AEIPlayGameMode::EscFields(FJsonObject& J) const
{
	OptionsFields(J);
	J.SetNumberField(TEXT("esc_opens"), EscMenu.IsValid() ? EscMenu->Opens : 0);
	J.SetNumberField(TEXT("esc_clicks"), EscMenu.IsValid() ? EscMenu->Clicks : 0);
	J.SetNumberField(TEXT("esc_locked_presses"), EscMenu.IsValid() ? EscMenu->LockedPresses : 0);
	J.SetStringField(TEXT("esc_hover_clip"), EscMenu.IsValid() ? EscMenu->HoverClip : FString());
	J.SetStringField(TEXT("esc_actions"), EscActions);
	J.SetStringField(TEXT("esc_result"), EscResult);
	J.SetNumberField(TEXT("esc_not_ported"), EscNotPorted);
	J.SetBoolField(TEXT("esc_open"), IsEscMenuOpen());
	J.SetBoolField(TEXT("esc_smoke_pause_locked"), EscResult.Contains(TEXT("pause locked")));
	J.SetBoolField(TEXT("esc_smoke_frozen_frame"), EscResult.Contains(TEXT("frozen frame")));
	J.SetBoolField(TEXT("esc_frame"), EscFrame.IsValid() && EscFrame->Grey.IsValid());
	if (SaveLoad.IsValid())
	{
		J.SetNumberField(TEXT("saveload_opens"), SaveLoad->Opens);
		J.SetNumberField(TEXT("saveload_rows"), SaveLoad->Saves.Num());
		J.SetNumberField(TEXT("saveload_saves"), SaveLoad->SavesMade);
		J.SetNumberField(TEXT("saveload_loads"), SaveLoad->Loads);
		J.SetNumberField(TEXT("saveload_deletes"), SaveLoad->Deletes);
		J.SetNumberField(TEXT("saveload_boxes"), SaveLoad->Boxes);
		J.SetStringField(TEXT("saveload_edit"), SaveLoad->Edit);
		J.SetNumberField(TEXT("saveload_marked"), int32(SaveLoad->Selection.marked.size()));
		J.SetNumberField(TEXT("saveload_renames"), SaveLoad->Renames);
		J.SetNumberField(TEXT("saveload_rename_failures"), SaveLoad->RenameFailures);
		J.SetNumberField(TEXT("saveload_zone_pictures"), SaveLoad->ZonePictures);
		J.SetStringField(TEXT("saveload_extras"), ExtrasLog);
	}
	// The last save written through the screen: its info read back and its files.
	if (!LastSaveSlot.IsEmpty())
	{
		const FEISaveEntry E = EISaves::Read(LastSaveSlot);
		J.SetStringField(TEXT("save_slot"), LastSaveSlot);
		J.SetBoolField(TEXT("save_exists"), IFileManager::Get().FileExists(*EISaves::SlotPath(LastSaveSlot)));
		J.SetBoolField(TEXT("save_shot"), IFileManager::Get().FileExists(*EISaves::SlotPath(LastSaveSlot, TEXT("shot.png"))));
		J.SetStringField(TEXT("save_name"), EISaves::DisplayName(this, E));
		J.SetStringField(TEXT("save_info"), FString::Printf(TEXT("%s | %s | %s | %s"), *EISaves::AllodText(this, E), *EISaves::ZoneText(this, E),
			*EISaves::DayText(this, E), *EISaves::DateText(E)));
	}
	const UEIScriptSubsystem* Clock = UEIScriptSubsystem::Get(this);
	J.SetNumberField(TEXT("game_hours"), Clock ? Clock->GameHours : -1.0);
	J.SetNumberField(TEXT("saves_listed"), EISaves::List().Num());
}
