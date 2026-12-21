// -EIUiStates=<a/b/c> -EIUiStateOut=<dir> [-EIUiCatalog=<ui_states.json>]: drives the game through
// the listed interface states and writes <dir>/<state>.json and .png for tools/parity/ui_state.py.
// Each state's actions come from unreal/tools/ui_states.json, which godot/ei_ui_state.gd
// obeys as well: same fixture, same input. A test harness: nothing here runs without the switch.
#include "EIUiState.h"

#include "CoreGlobals.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EICampScreen.h"
#include "EIConsoleSubsystem.h"
#include "EIFormats_hud.h"
#include "EIGameData.h"
#include "EIGameSetup.h"
#include "EIHUD.h"
#include "EIHostilitySubsystem.h"
#include "EIMenuGameMode.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "EILever.h"
#include "EICameraPawn.h"
#include "EISideQuestsPanel.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIWiki.h"
#include "EIZoneObjectives.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HighResScreenshot.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "EICoopFrontend.h"
#include "EILoadingScreen.h"
#include "EIPortraits.h"
#include "EIScriptSubsystem.h"
#include "EINetworkPanel.h"
#include "Engine/DamageEvents.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SWindow.h"

DEFINE_LOG_CATEGORY_STATIC(LogEIUiState, Log, All);

namespace
{
AEIUnit* UiStateHero(AEIPlayerController* PC, int32 N)
{
	return PC && PC->PartyUnits().IsValidIndex(N) ? PC->PartyUnits()[N].Get() : nullptr;
}
}  // namespace

class FEIUiDriver
{
public:
	TArray<FString> States;
	FString OutDir;
	TSharedPtr<FJsonObject> Catalog;
	int32 Index = 0;
	int32 Action = 0;
	bool bResetDone = false;
	double WaitUntil = 0.0;
	int32 Phase = 0;
	double Started = 0.0;
	FString ShotPath;

	UWorld* World() const
	{
		return GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	}

	AEIPlayerController* Controller() const
	{
		UWorld* W = World();
		return W ? Cast<AEIPlayerController>(W->GetFirstPlayerController()) : nullptr;
	}

	AEIHUD* Hud() const
	{
		AEIPlayerController* PC = Controller();
		return PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	}

	AEIPlayGameMode* PlayMode() const
	{
		UWorld* W = World();
		return W ? W->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	}

	const TArray<TSharedPtr<FJsonValue>>* ActionsOf(const FString& State, const TCHAR* Field = TEXT("do")) const
	{
		const TSharedPtr<FJsonObject>* Defs = nullptr;
		const TSharedPtr<FJsonObject>* Def = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Catalog.IsValid() && Catalog->TryGetObjectField(TEXT("states"), Defs) && (*Defs)->TryGetObjectField(State, Def) && (*Def)->TryGetArrayField(Field, List))
		{
			return List;
		}
		return nullptr;
	}

	bool Run(const TArray<TSharedPtr<FJsonValue>>& A);
	bool Do(const TArray<TSharedPtr<FJsonValue>>& A);
	void Reset();
	AEIUnit* Enemy() const;

	FString EnemyName;
	FVector2D Held = FVector2D::ZeroVector;
	TWeakObjectPtr<AEIUnit> Corpse;
	TWeakObjectPtr<AEILever> LeverTarget;
	bool bHeld = false;

	void PointerAt(const TArray<TSharedPtr<FJsonValue>>& A)
	{
		// ["pointer", "tl"|"tr"|"bl"|"br"|"tc"|"bc"|"c", x, y]: 800 x 600 units from that anchor.
		AEIPlayerController* PC = Controller();
		int32 W = 0, H = 0;
		if (PC)
		{
			PC->GetViewportSize(W, H);
		}
		else if (GEngine && GEngine->GameViewport)
		{
			// The menu has no such controller; its screens read the pointer from Slate alone.
			FVector2D Size(1920.0, 1080.0);
			GEngine->GameViewport->GetViewportSize(Size);
			W = int32(Size.X);
			H = int32(Size.Y);
		}
		const float K = float(H) / 600.0f;
		const FString Anchor = A[1]->AsString();
		const float X8 = float(A[2]->AsNumber()), Y8 = float(A[3]->AsNumber());
		float X = X8 * K, Y = Y8 * K;
		if (Anchor.EndsWith(TEXT("r")))
		{
			X = float(W) + X8 * K;
		}
		else if (Anchor.EndsWith(TEXT("c")))
		{
			X = float(W) * 0.5f + (X8 - 400.0f) * K;
		}
		if (Anchor.StartsWith(TEXT("b")))
		{
			Y = float(H) + Y8 * K;
		}
		if (PC)
		{
			PC->PlaceCursor(FMath::RoundToInt(X), FMath::RoundToInt(Y));
		}
		Held = FVector2D(X, Y);
		bHeld = true;
		// The Slate screens read the pointer from Slate: its move, whatever the window's place among others.
		const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
		if (Window.IsValid() && FSlateApplication::IsInitialized())
		{
			const FVector2D Screen = FVector2D(Window->GetPositionInScreen()) + FVector2D(X, Y);
			FSlateApplication& App = FSlateApplication::Get();
			FPointerEvent Move(FSlateApplication::CursorPointerIndex, Screen, App.GetCursorPos(), TSet<FKey>(), EKeys::Invalid, 0.0f, FModifierKeysState());
			App.ProcessMouseMoveEvent(Move);
		}
	}

	void WalkPanels(const TSharedRef<SWidget>& Widget, TArray<FString>& Out) const
	{
		if (!Widget->GetVisibility().IsVisible())
		{
			return;
		}
		const FString Type = Widget->GetTypeAsString();
		if (Type.StartsWith(TEXT("SEI")))
		{
			Out.AddUnique(Type);
		}
		if (Type == TEXT("STextBlock"))
		{
			const TSharedRef<STextBlock> T = StaticCastSharedRef<STextBlock>(Widget);
			const FGeometry G = Widget->GetPaintSpaceGeometry();
			const FVector2f At = G.LocalToAbsolute(FVector2f(0.0f, 0.0f));
			const FVector2f End = G.LocalToAbsolute(FVector2f(G.GetLocalSize()));
			const FSlateColor Colour = T->GetColorAndOpacity();
			EIUiState::WidgetText(T->GetText().ToString(), Colour.IsColorSpecified() ? Colour.GetSpecifiedColor() : FLinearColor::White, T->GetFont(), G.Scale, At.X, At.Y, End.X - At.X, End.Y - At.Y, Widget->GetPersistentState().LayerId);
		}
		if (Type == TEXT("SButton") || Type == TEXT("SCheckBox") || Type == TEXT("SEditableTextBox") || Type == TEXT("SEditableText") || Type == TEXT("SMultiLineEditableText"))
		{
			const FGeometry G = Widget->GetPaintSpaceGeometry();
			const FVector2f At = G.LocalToAbsolute(FVector2f(0.0f, 0.0f));
			const FVector2f End = G.LocalToAbsolute(FVector2f(G.GetLocalSize()));
			EIUiState::WidgetButton(Type, Widget->IsEnabled(), At.X, At.Y, End.X - At.X, End.Y - At.Y, Widget->GetPersistentState().LayerId);
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 I = 0; Children && I < Children->Num(); ++I)
		{
			WalkPanels(Children->GetChildAt(I), Out);
		}
	}

	TArray<FString> Panels() const
	{
		TArray<FString> Out;
		if (GEngine && GEngine->GameViewport && GEngine->GameViewport->GetWindow().IsValid())
		{
			WalkPanels(GEngine->GameViewport->GetWindow().ToSharedRef(), Out);
			// What the figures in the panels are playing: a picture of the wrong pose has the right name.
			if (const AEIPortraits* Stage = World() ? AEIPortraits::Find(World()) : nullptr)
			{
				if (!Stage->PanelClip.IsEmpty())
				{
					Out.Add(TEXT("figure:panel:") + Stage->PanelClip);
				}
				if (!Stage->DollClip.IsEmpty())
				{
					Out.Add(TEXT("figure:doll:") + Stage->DollClip);
				}
			}
		}
		if (AEIHUD* H = Hud())
		{
			if (H->IsJournalOpen())
			{
				Out.Add(TEXT("journal"));
			}
		}
		return Out;
	}

	bool Tick(float)
	{
		const double Now = FPlatformTime::Seconds();
		// From the first moment: a pointer left at the screen's edge scrolls the camera before the first state.
		if (!bHeld && Controller())
		{
			TArray<TSharedPtr<FJsonValue>> Rest = {MakeShared<FJsonValueString>(TEXT("pointer")), MakeShared<FJsonValueString>(TEXT("tl")), MakeShared<FJsonValueNumber>(20.0), MakeShared<FJsonValueNumber>(320.0)};
			PointerAt(Rest);
		}
		// The system has one pointer and other games on this machine move it too: ours goes back every tick.
		if (AEIPlayerController* Holder = bHeld ? Controller() : nullptr)
		{
			float MouseX = 0.0f, MouseY = 0.0f;
			if (Holder->GetMousePosition(MouseX, MouseY) && !FVector2D(MouseX, MouseY).Equals(Held, 0.5))
			{
				Holder->SetMouseLocation(FMath::RoundToInt(Held.X), FMath::RoundToInt(Held.Y));
			}
		}
		else if (bHeld && FSlateApplication::IsInitialized() && GEngine && GEngine->GameViewport)
		{
			if (const TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow())
			{
				const FVector2D Screen = FVector2D(Window->GetPositionInScreen()) + Held;
				if (!FSlateApplication::Get().GetCursorPos().Equals(Screen, 0.5))
				{
					FSlateApplication::Get().SetCursorPos(Screen);
				}
			}
		}
		switch (Phase)
		{
		case 0:  // the first world ready
		{
			AEIPlayerController* PC = Controller();
			if (Started == 0.0)
			{
				Started = Now;
			}
			const bool bReady = FParse::Param(FCommandLine::Get(), TEXT("EIUiMenu")) ? World() != nullptr : PC && !PC->PartyUnits().IsEmpty();
			if (bReady)
			{
				// The fixture stays quiet for the whole run: nothing hostile within 60 m of the party.
				if (AEIUnit* First = UiStateHero(PC, 0))
				{
					const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(World());
					AEIPlayGameMode* M = PlayMode();
					TArray<AEIUnit*> Near;
					for (TActorIterator<AEIUnit> It(World()); It; ++It)
					{
						if (!It->bPlayerUnit && It->IsAlive() && Net && Net->Hates(*It, First->Side) && FVector::Dist2D(It->GetActorLocation(), First->GetActorLocation()) < 6000.0)
						{
							Near.Add(*It);
						}
					}
					for (AEIUnit* U : Near)
					{
						if (M)
						{
							M->RemoveUnit(U);
						}
					}
				}
				WaitUntil = Now + 6.0;
				Phase = 1;
			}
			else if (Now - Started > 300.0)
			{
				UE_LOG(LogEIUiState, Error, TEXT("The world was not ready"));
				FPlatformMisc::RequestExit(false);
				return false;
			}
			return true;
		}
		case 1:  // the next state's actions, one per tick; "wait" spends real time
		{
			if (Now < WaitUntil)
			{
				return true;
			}
			if (Index >= States.Num())
			{
				UE_LOG(LogEIUiState, Display, TEXT("EI_UI_STATE done"));
				FPlatformMisc::RequestExit(false);
				return false;
			}
			if (!bResetDone)
			{
				Reset();
				bResetDone = true;
				return true;
			}
			const TArray<TSharedPtr<FJsonValue>>* List = ActionsOf(States[Index]);
			if (List && Action < List->Num())
			{
				const TArray<TSharedPtr<FJsonValue>>& A = (*List)[Action]->AsArray();
				if (!Run(A))
				{
					UE_LOG(LogEIUiState, Warning, TEXT("EI_UI_STATE %s: action %s not available"), *States[Index], *A[0]->AsString());
				}
				++Action;
				return true;
			}
			if (!List)
			{
				UE_LOG(LogEIUiState, Warning, TEXT("EI_UI_STATE %s is not in the catalog"), *States[Index]);
			}
			WaitUntil = Now + 1.0;
			Phase = 2;
			return true;
		}
		case 2:  // settled: record the next frame
			if (Now >= WaitUntil)
			{
				EIUiState::Begin();
				Phase = 3;
			}
			return true;
		case 3:  // one frame later: write
		{
			EIUiState::Finish(OutDir / States[Index] + TEXT(".json"), States[Index], Panels());
			ShotPath = OutDir / States[Index] + TEXT(".png");
			FScreenshotRequest::RequestScreenshot(ShotPath, true, false);
			WaitUntil = Now + 6.0;
			Phase = 4;
			return true;
		}
		case 4:  // the shot is written
			if (IFileManager::Get().FileExists(*ShotPath) || Now >= WaitUntil)
			{
				UE_LOG(LogEIUiState, Display, TEXT("EI_UI_STATE %s written"), *States[Index]);
				if (const TArray<TSharedPtr<FJsonValue>>* Undo = ActionsOf(States[Index], TEXT("undo")))
				{
					for (const TSharedPtr<FJsonValue>& A : *Undo)
					{
						Run(A->AsArray());
					}
				}
				++Index;
				Action = 0;
				bResetDone = false;
				WaitUntil = 0.0;
				Phase = 1;
			}
			return true;
		}
		return true;
	}
};

namespace
{
FEIUiDriver* GUiStateDriver = nullptr;

void StartUiStates()
{
	FString Spec;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EIUiStates="), Spec, false))
	{
		return;
	}
	GUiStateDriver = new FEIUiDriver();
	Spec.ParseIntoArray(GUiStateDriver->States, TEXT("/"), true);
	FParse::Value(FCommandLine::Get(), TEXT("EIUiStateOut="), GUiStateDriver->OutDir);
	IFileManager::Get().MakeDirectory(*GUiStateDriver->OutDir, true);
	FString CatalogPath;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EIUiCatalog="), CatalogPath))
	{
		CatalogPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../tools/ui_states.json"));
	}
	FString Text;
	if (FFileHelper::LoadFileToString(Text, *CatalogPath))
	{
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		FJsonSerializer::Deserialize(Reader, GUiStateDriver->Catalog);
	}
	EIUiState::GEnabled = true;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float Dt) { return GUiStateDriver->Tick(Dt); }));
}

// Before any texture is made: the module's load, ahead of the first world.
struct FUiStateAutoStart
{
	FUiStateAutoStart()
	{
		FCoreDelegates::OnPostEngineInit.AddStatic(&StartUiStates);
	}
} GUiStateAutoStart;

}  // namespace

bool FEIUiDriver::Do(const TArray<TSharedPtr<FJsonValue>>& A)
{
	return Run(A);
}

AEIUnit* FEIUiDriver::Enemy() const
{
	AEIPlayerController* PC = Controller();
	AEIUnit* Hero = UiStateHero(PC, 0);
	UWorld* W = World();
	if (!Hero || !W)
	{
		return nullptr;
	}
	AEIUnit* Best = nullptr;
	for (TActorIterator<AEIUnit> It(W); It; ++It)
	{
		AEIUnit* U = *It;
		// By name, as the two engines' relations differ until units have met.
		if (!U->IsAlive() || U->bPlayerUnit || U->Side == Hero->Side || (!EnemyName.IsEmpty() && U->DisplayName != EnemyName))
		{
			continue;
		}
		if (!Best || FVector::DistSquared(U->GetActorLocation(), Hero->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Hero->GetActorLocation()))
		{
			Best = U;
		}
	}
	return Best;
}

void FEIUiDriver::Reset()
{
	TArray<TSharedPtr<FJsonValue>> Neutral = {MakeShared<FJsonValueString>(TEXT("pointer")), MakeShared<FJsonValueString>(TEXT("tl")), MakeShared<FJsonValueNumber>(20.0), MakeShared<FJsonValueNumber>(320.0)};
	PointerAt(Neutral);
	AEIPlayerController* PC = Controller();
	AEIHUD* H = Hud();
	AEIPlayGameMode* M = PlayMode();
	if (AEIMenuGameMode* Menu = World() ? World()->GetAuthGameMode<AEIMenuGameMode>() : nullptr)
	{
		if (Menu->OptionsScreen.IsValid() && Menu->OptionsScreen->IsUp())
		{
			Menu->OptionsScreen->Close();
		}
		if (Menu->LoadScreen.IsValid() && Menu->LoadScreen->IsUp())
		{
			Menu->LoadScreen->Close();
		}
		if (Menu->Setup.IsValid() && Menu->Setup->IsUp())
		{
			Menu->Setup->Press(2);
		}
		Menu->CloseMods();
		if (EIWiki::Up(World()) && EIWiki::Panel(World()))
		{
			EIWiki::Panel(World())->Close();
		}
		return;
	}
	if (!PC || !H || !M)
	{
		return;
	}
	if (M->OptionsPanel.IsValid() && M->OptionsPanel->IsUp())
	{
		M->OptionsPanel->Close();
	}
	if (M->SaveLoad.IsValid() && M->SaveLoad->IsUp())
	{
		M->SaveLoad->Close();
	}
	if (M->IsEscMenuOpen())
	{
		M->CloseEscMenu();
	}
	if (UEICampSubsystem* Camp = UEICampSubsystem::Get(World()))
	{
		if (Camp->IsOpen())
		{
			Camp->Close();
		}
	}
	H->SetJournal(false);
	if (EIWiki::Up(World()) && EIWiki::Panel(World()))
	{
		EIWiki::Panel(World())->Close();
	}
	if (M->Objectives.IsValid() && M->Objectives->IsUp())
	{
		M->Objectives->Close();
		if (M->Objectives->OnBack)
		{
			M->Objectives->OnBack();
		}
	}
	PC->PendingSpell.Reset();
	PC->PendingBelt.Reset();
	if (PC->StripFollowOn())
	{
		PC->StripFollow();
	}
	if (PC->StripScienceOn())
	{
		PC->StripScience();
	}
	H->ExamineUnit(nullptr);
	H->Panel.view = ei::hud::PanelTab::General;
	H->Panel.open = true;
	H->PanelPickLeft = 0.0f;
	if (!H->MapPanel.open)
	{
		H->ToggleMinimap();
	}
	if (!H->Log.open)
	{
		H->KeyLog(H->Log.mode);
	}
	PC->SetPause(false);
	PC->ClearSelection();
	if (AEIPlayGameState* GS = World()->GetGameState<AEIPlayGameState>())
	{
		GS->Bag.Empty();
		GS->Money = 0;
		H->RebuildListing();
	}
	for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits())
	{
		if (U.IsValid())
		{
			U->Buffs.clear();
			if (!U->Body.empty)
			{
				for (ei::play::BodyPart& Part : U->Body.parts)
				{
					Part.cur = Part.max;
				}
			}
			U->HP = U->Stats.MaxHP;
			U->Mana = U->Stats.MaxMana;
			U->QuickItems.Reset();
		}
	}
}

bool FEIUiDriver::Run(const TArray<TSharedPtr<FJsonValue>>& A)
{
	const FString Verb = A[0]->AsString();
	AEIPlayerController* PC = Controller();
	AEIHUD* H = Hud();
	UWorld* W = World();
	AEIPlayGameState* GS = W ? W->GetGameState<AEIPlayGameState>() : nullptr;
	AEIPlayGameMode* M = PlayMode();
	AEIMenuGameMode* Menu = W ? W->GetAuthGameMode<AEIMenuGameMode>() : nullptr;
	AEIUnit* Hero = UiStateHero(PC, 0);
	auto Str = [&A](int32 I) { return A[I]->AsString(); };
	auto Num = [&A](int32 I) { return A[I]->AsNumber(); };
	auto Sel = [&](const TCHAR* V) { return Verb == V; };
	if (Sel(TEXT("wait")))
	{
		WaitUntil = FPlatformTime::Seconds() + Num(1);
		return true;
	}
	if (Sel(TEXT("pointer")))
	{
		PointerAt(A);
		return true;
	}
	if (Sel(TEXT("board")) && Menu && Str(1) != TEXT("mods"))
	{
		for (size_t I = 0; I < ei::menu::Boards.size(); ++I)
		{
			if (Str(1) == UTF8_TO_TCHAR(ei::menu::Boards[I].action))
			{
				Menu->Act(int32(I));
				return true;
			}
		}
		return false;
	}
	if ((Sel(TEXT("net_chars")) || Sel(TEXT("net_char_new")) || Sel(TEXT("net_chars_close")) || Sel(TEXT("net_char_name")) || Sel(TEXT("net_char_next")) || Sel(TEXT("net_char_view"))) && Menu)
	{
		UEICoopFrontend* Front = UEICoopFrontend::Get(W);
		const TSharedPtr<SEINetworkPanel> Net = Front ? Front->Screen() : nullptr;
		if (!Net.IsValid())
		{
			return false;
		}
		if (Sel(TEXT("net_chars")))
		{
			Net->OpenCharacters();
		}
		else if (Sel(TEXT("net_char_new")))
		{
			Net->PressCharacter(TEXT("char:new"));
		}
		else if (Sel(TEXT("net_char_name")))
		{
			Net->TypeText(Str(1));
		}
		else if (Sel(TEXT("net_char_next")))
		{
			Net->PressCharacter(TEXT("ok"));
		}
		else if (Sel(TEXT("net_char_view")))
		{
			Net->PressCharacter(TEXT("char:view"));
		}
		else
		{
			while (Net->CharactersOpen())
			{
				Net->CloseCharacters();
			}
		}
		return true;
	}
	if (Sel(TEXT("setup_level")) && Menu && Menu->Setup.IsValid())
	{
		Menu->Setup->Press(int32(Num(1)));
		return true;
	}
	if (Sel(TEXT("menu_wiki")) && W)
	{
		EIWiki::Open(W, FString());
		return true;
	}
	if (Sel(TEXT("wiki_planner")) && W)
	{
		if (SEIWiki* Page = EIWiki::Panel(W))
		{
			Page->OpenPlanner();
		}
		return true;
	}
	if (Sel(TEXT("wiki_library")) && W)
	{
		if (SEIWiki* Page = EIWiki::Panel(W))
		{
			Page->OpenLibrary();
		}
		return true;
	}
	if (Sel(TEXT("wiki_page")) && W)
	{
		if (SEIWiki* Page = EIWiki::Panel(W))
		{
			Page->Navigate(Str(1));
		}
		return true;
	}
	if (W && EIWiki::Panel(W) && (Sel(TEXT("wiki_map_kind")) || Sel(TEXT("wiki_map_search")) || Sel(TEXT("wiki_map_pin")) || Sel(TEXT("wiki_map_zoom")) || Sel(TEXT("wiki_scroll")) || Sel(TEXT("wiki_hints")) || Sel(TEXT("wiki_version")) || Sel(TEXT("wiki_copy"))))
	{
		SEIWiki* Page = EIWiki::Panel(W);
		if (Sel(TEXT("wiki_map_kind"))) Page->SetMapKind(Str(1) == TEXT("exit") ? 0 : Str(1) == TEXT("quest") ? 1 : 2, Num(2) != 0);
		else if (Sel(TEXT("wiki_map_search"))) Page->SetMapQuery(Str(1));
		else if (Sel(TEXT("wiki_map_pin"))) Page->PressPinAt(int32(Num(1)));
		else if (Sel(TEXT("wiki_map_zoom"))) Page->ZoomMapBy(Num(1));
		else if (Sel(TEXT("wiki_scroll"))) Page->SetArticleScroll(Num(1));
		else if (Sel(TEXT("wiki_hints"))) Page->SetGuideShown(Num(1) != 0);
		else if (Sel(TEXT("wiki_version"))) Page->ChooseVersion(Str(1));
		else if (Sel(TEXT("wiki_copy"))) Page->CopyPageLink();
		return true;
	}
	if (Sel(TEXT("board")) && Menu && Str(1) == TEXT("mods"))
	{
		Menu->OpenMods();
		return true;
	}
	if (Sel(TEXT("menu_options_group")) && Menu && Menu->OptionsScreen.IsValid())
	{
		Menu->OptionsScreen->ShowGroup(int32(Num(1)));
		return true;
	}
	if (!PC || !H)
	{
		return false;
	}
	if (Sel(TEXT("money")) && GS)
	{
		GS->Money = int32(Num(1));
		H->RebuildListing();
		return true;
	}
	if (Sel(TEXT("select")))
	{
		AEIUnit* U = UiStateHero(PC, int32(Num(1)));
		if (U)
		{
			PC->SelectOnly(U);
		}
		return U != nullptr;
	}
	if (Sel(TEXT("pointer_unit")))
	{
		// The pointer over the nearest other unit (a village person's name, a hover).
		AEIUnit* Best = nullptr;
		for (TActorIterator<AEIUnit> It(W); It && Hero; ++It)
		{
			if (*It != Hero && It->IsAlive() && !It->IsHidden() && !It->bPlayerUnit
				&& (!Best || FVector::DistSquared(It->GetActorLocation(), Hero->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Hero->GetActorLocation())))
			{
				Best = *It;
			}
		}
		FVector2D S;
		if (Best && PC->ProjectWorldLocationToScreen(Best->GetActorLocation(), S))
		{
			PC->PlaceCursor(FMath::RoundToInt(S.X), FMath::RoundToInt(S.Y));
			Held = S;
			return true;
		}
		return false;
	}
	if (Sel(TEXT("select_none")))
	{
		PC->ClearSelection();
		return true;
	}
	if (Sel(TEXT("select_all")))
	{
		PC->SelectAll();
		return true;
	}
	if (Sel(TEXT("panel")))
	{
		const FString V = Str(1);
		H->Panel.view = V == TEXT("parts") ? ei::hud::PanelTab::Parts : V == TEXT("attributes") ? ei::hud::PanelTab::Attributes : V == TEXT("effects") ? ei::hud::PanelTab::Effects : ei::hud::PanelTab::General;
		H->Panel.open = true;
		H->PanelPickLeft = 0.0f;
		return true;
	}
	if (Sel(TEXT("panel_close")))
	{
		H->Panel.open = false;
		return true;
	}
	if (Sel(TEXT("examine_enemy")))
	{
		EnemyName = Str(1);
		H->ExamineUnit(Enemy());
		H->PanelPickLeft = 0.0f;
		return true;
	}
	if (Sel(TEXT("examine_hero")))
	{
		H->ExamineUnit(Hero);
		return true;
	}
	if (Sel(TEXT("wound")))
	{
		for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits())
		{
			if (U.IsValid())
			{
				if (!U->Body.empty)
				{
					ei::play::bodyDamage(U->Body, U->Stats.MaxHP * (1.0f - float(Num(1))));
					U->HP = ei::play::bodyHp(U->Body);
				}
				U->Mana = U->Stats.MaxMana * float(Num(2));
				U->HoldRegenClock(60.0f);  // as ei_ui_state.gd: the shot shows the set values, not the steps since
			}
		}
		return true;
	}
	if (Sel(TEXT("buff")) && Hero && M)
	{
		UEISpellSubsystem* Spells = UEISpellSubsystem::Get(W);
		if (Spells)
		{
			Spells->Apply(Hero, Str(1), Hero, Hero->GetActorLocation());
		}
		return Spells != nullptr;
	}
	if (Sel(TEXT("learn")) && Hero)
	{
		Hero->Spells.Remove(Str(1));
		Hero->Spells.Insert(Str(1), 0);
		return true;
	}
	if (Sel(TEXT("belt")) && Hero)
	{
		Hero->QuickItems.Insert(Str(1), 0);
		return true;
	}
	if (Sel(TEXT("give")) && GS)
	{
		GS->Bag.FindOrAdd(Str(1)) += A.Num() > 2 ? int32(Num(2)) : 1;
		H->RebuildListing();
		return true;
	}
	if (Sel(TEXT("arm_spell")))
	{
		PC->UseSpell(int32(Num(1)), false);
		return true;
	}
	if (Sel(TEXT("arm_belt")))
	{
		PC->FieldBeltUse(int32(Num(1)), false);
		return true;
	}
	if (Sel(TEXT("arm_follow")))
	{
		PC->StripFollow();
		return true;
	}
	if (Sel(TEXT("arm_science")))
	{
		PC->StripScience();
		return true;
	}
	if (Sel(TEXT("pause")))
	{
		PC->SetPause(A[1]->AsBool());
		return true;
	}
	if (Sel(TEXT("speed")))
	{
		PC->FieldClock(int32(Num(1)));
		return true;
	}
	if (Sel(TEXT("gait")))
	{
		const FString G = Str(1);
		PC->FieldSetGait(G == TEXT("crawl") ? 0 : G == TEXT("sneak") ? 1 : G == TEXT("walk") ? 2 : 3);
		return true;
	}
	if (Sel(TEXT("aggression")))
	{
		PC->FieldToggleAggression();
		return true;
	}
	if (Sel(TEXT("minimap_toggle")))
	{
		H->ToggleMinimap();
		return true;
	}
	if (Sel(TEXT("log_mode")))
	{
		H->KeyLog(int32(Num(1)));
		return true;
	}
	if (Sel(TEXT("log_toggle")))
	{
		H->KeyLog(H->Log.mode);
		return true;
	}
	if (Sel(TEXT("tutorial")))
	{
		EIOptions::Set("show_tutorial", 1);
		H->RequestTutorial(Str(1));
		return true;
	}
	if (Sel(TEXT("tutorial_off")))
	{
		EIOptions::Set("show_tutorial", 0);
		H->Tutorial.close(false, EITutorial::Progress());
		return true;
	}
	if (Sel(TEXT("log_msg")) && GS)
	{
		GS->AddMessage(Str(1));
		return true;
	}
	if (Sel(TEXT("hit")) && Hero)
	{
		Hero->AddFlyingNumber(int32(Num(1)), uint8(Num(2)));
		return true;
	}
	if (!M)
	{
		return false;
	}
	if (Sel(TEXT("esc")))
	{
		M->OpenEscMenu();
		return true;
	}
	if (Sel(TEXT("esc_board")))
	{
		if (Str(1) == TEXT("options"))
		{
			M->OpenOptions();
		}
		else
		{
			M->EscAction(Str(1));
		}
		return true;
	}
	if (Sel(TEXT("options_group")) && M->OptionsPanel.IsValid())
	{
		M->OptionsPanel->ShowGroup(int32(Num(1)));
		return true;
	}
	if (Sel(TEXT("journal")))
	{
		H->ToggleJournal();
		return true;
	}
	if (Sel(TEXT("objectives")))
	{
		M->OpenQuests();
		return true;
	}
	if (Sel(TEXT("camp")))
	{
		UEICampSubsystem* Camp = UEICampSubsystem::Get(W);
		if (Camp)
		{
			Camp->Open();
		}
		return Camp != nullptr;
	}
	if (Sel(TEXT("camp_mode")))
	{
		UEICampSubsystem* Camp = UEICampSubsystem::Get(W);
		if (Camp && Camp->Screen.IsValid())
		{
			Camp->Screen->SetMode(Str(1));
			return true;
		}
		return false;
	}
	if (Sel(TEXT("shop")))
	{
		UEICampSubsystem* Camp = UEICampSubsystem::Get(W);
		return Camp && Camp->OpenShop(int32(Num(1)));
	}
	if (Sel(TEXT("talk")))
	{
		UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(W);
		if (Talk)
		{
			Talk->Play(Str(1), TEXT("b.shot.") + Str(1), nullptr, true);
		}
		return Talk != nullptr;
	}
	if (Sel(TEXT("travel")))
	{
		M->OpenTravelMap(Str(1));
		return true;
	}
	if (Sel(TEXT("quest_var")))
	{
		UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(W);
		if (Script)
		{
			Script->SetVar(TCHAR_TO_UTF8(*Str(1)), float(Num(2)));
		}
		return Script != nullptr;
	}
	if (Sel(TEXT("kill")))
	{
		// Beside the next member, so that it can reach the body.
		AEIUnit* Body = UiStateHero(PC, int32(Num(1)));
		AEIUnit* Near = UiStateHero(PC, int32(Num(1)) + 1);
		if (!Body)
		{
			return false;
		}
		if (Near)
		{
			Body->SetActorLocation(Near->GetActorLocation() + Near->GetActorRightVector() * 150.0f, false, nullptr, ETeleportType::TeleportPhysics);
		}
		Body->TakeDamage(1e6f, FDamageEvent(), nullptr, nullptr);
		return true;
	}
	if (Sel(TEXT("death_notice")))
	{
		// The party is three heroes here, so the session's own "main hero dead" stays false.
		M->ShowDeathNotice(UiStateHero(PC, 0));
		return true;
	}
	if (Sel(TEXT("make_merc")))
	{
		// A real companion: the main hero's death then leaves the notice up (MainHeroDead).
		if (AEIUnit* Member = UiStateHero(PC, int32(Num(1))))
		{
			Member->MercNumber = 900 + int32(Num(1));
			return true;
		}
		return false;
	}
	if (Sel(TEXT("corpse")))
	{
		// A body to loot beside the hero (the use cursor over a dead unit).
		AEIUnit* Body = Enemy();
		if (!Body || !Hero)
		{
			return false;
		}
		Body->SetActorLocation(Hero->GetActorLocation() + FVector(300.0f, 0.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
		Body->TakeDamage(1e6f, FDamageEvent(), nullptr, nullptr);
		Corpse = Body;
		return true;
	}
	if (Sel(TEXT("pointer_corpse")))
	{
		FVector2D S;
		if (Corpse.IsValid() && PC->ProjectWorldLocationToScreen(Corpse->GetActorLocation(), S))
		{
			PC->PlaceCursor(FMath::RoundToInt(S.X), FMath::RoundToInt(S.Y));
			Held = S;
			return true;
		}
		return false;
	}
	if (Sel(TEXT("pointer_lever")))
	{
		// The first usable lever of the map, the camera on it.
		AEILever* First = nullptr;
		for (TActorIterator<AEILever> It(W); It; ++It)
		{
			if (It->IsUsable() && (!First || It->Nid < First->Nid))
			{
				First = *It;
			}
		}
		if (First)
		{
			if (AEICameraPawn* Rig = Cast<AEICameraPawn>(PC->GetPawn()))
			{
				// camera_rig.gd focus() drops the followed unit (_track = null); without this the rig went back to the hero.
				Rig->Follow(nullptr);
				Rig->Focus(First->GetActorLocation());
			}
			LeverTarget = First;
		}
		return true;
	}
	if (Sel(TEXT("pointer_lever_hold")))
	{
		FVector2D S;
		if (LeverTarget.IsValid() && PC->ProjectWorldLocationToScreen(LeverTarget->GetActorLocation(), S))
		{
			PC->PlaceCursor(FMath::RoundToInt(S.X), FMath::RoundToInt(S.Y));
			Held = S;
		}
		return true;
	}
	if (Sel(TEXT("save_slot")))
	{
		return M->SaveToSlot(*Str(1), Str(2));
	}
	if (Sel(TEXT("talk_npc")))
	{
		// The nearest unit with topics: Briefings.interact's list.
		UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(W);
		for (TActorIterator<AEIUnit> It(W); It && Talk; ++It)
		{
			if (*It != Hero && Talk->CanTalkTo(*It))
			{
				return Talk->Interact(*It);
			}
		}
		return false;
	}
	if (Sel(TEXT("belt_quest")) && GS)
	{
		UEIGameDataSubsystem* BeltData = UEIGameDataSubsystem::Get(W);
		if (!BeltData || !BeltData->IsOpen() || BeltData->Game().db->table("quest_items").empty())
		{
			return false;
		}
		const FString QuestId = FString(UTF8_TO_TCHAR(ei::Database::text(BeltData->Game().db->table("quest_items")[0], "name").c_str())).ToLower();
		GS->Bag.FindOrAdd(QuestId) = 1;
		if (A.Num() > 1)
		{
			H->InspectQuestItem(QuestId);
		}
		return true;
	}
	if (Sel(TEXT("revive_order")))
	{
		PC->SelectMember(1);
		return PC->OrderRevive(UiStateHero(PC, 0), false);
	}
	if (Sel(TEXT("loading")))
	{
		UEILoadingScreen* Loading = UEILoadingScreen::Get(W);
		if (Loading)
		{
			Loading->Begin(Str(1), Str(2), ei::loading::Kind::NewZone);
			Loading->Step(int32(Num(3)));
		}
		return Loading != nullptr;
	}
	if (Sel(TEXT("loading_end")))
	{
		UEILoadingScreen* Loading = UEILoadingScreen::Get(W);
		if (Loading)
		{
			Loading->End();
		}
		return Loading != nullptr;
	}
	if (Sel(TEXT("game_over")))
	{
		M->GameOver(TEXT("game_over"), TEXT("game_over_msg"), true);
		return true;
	}
	if (Sel(TEXT("side_quests")))
	{
		return EISideQuests::TogglePanel(W, UEIBriefingSubsystem::IsVillage(W));
	}
	if (Sel(TEXT("journal_click")))
	{
		// A real press on the journal's first quest title: its wiki page opens.
		if (H->JournalLinks.IsEmpty())
		{
			return false;
		}
		const FVector2D At = H->JournalLinks[0].Box.GetCenter();
		return H->ClickHud(float(At.X), float(At.Y));
	}
	if (Sel(TEXT("wiki")))
	{
		EIWiki::Open(W, FString());
		return true;
	}
	if (Sel(TEXT("credits")))
	{
		M->StartCredits();
		return true;
	}
	if (Sel(TEXT("console")))
	{
		UEIConsoleSubsystem* C = W->GetGameInstance()->GetSubsystem<UEIConsoleSubsystem>();
		if (C)
		{
			C->Toggle();
		}
		return C != nullptr;
	}
	return false;
}
