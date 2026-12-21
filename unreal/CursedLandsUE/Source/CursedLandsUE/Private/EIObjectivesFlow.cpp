// The zone objectives screen on AEIPlayGameMode: a travel map piece's
// (TravelMap.open_objectives) and Game.open_quests (TAB, the clock dial's scroll).
#include "Dom/JsonObject.h"
#include "EISeatScreens.h"
#include "EIAudioSubsystem.h"
#include "EICoopSessionPlayerController.h"
#include "EIDaylightSubsystem.h"
#include "EIBriefings.h"
#include "EICampaignSubsystem.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EILmp.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "EIScriptSubsystem.h"
#include "EISideQuests.h"
#include "EIText.h"
#include "EITravelMap.h"
#include "EIZoneObjectives.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
const TCHAR* ObjectivesModeName(SEIZoneObjectives::EMode Mode)
{
	return Mode == SEIZoneObjectives::EMode::Travel ? TEXT("travel") : Mode == SEIZoneObjectives::EMode::Field ? TEXT("field") : TEXT("village");
}

// One exit answer for the field, village and travel pages: a guest's page answers its own zone's exits from the
// host's replicated OpenExits (transport: the guest receives the authority's exit decisions for its current zone);
// any other seat asks travel's rule (EILmp::ExitOpen, AUD-026302e).
void SeatExitRule(SEIZoneObjectives* Screen, APlayerController* PC)
{
	Screen->ExitOpenRule = nullptr;
	if (auto* Guest = Cast<AEICoopSessionPlayerController>(PC))
	{
		Screen->ExitOpenRule = [Seat = TWeakObjectPtr<AEICoopSessionPlayerController>(Guest)](const FString& ZoneId, int32 Index) -> TOptional<bool>
		{
			const auto* Here = Seat.IsValid() ? UEIDaylightSubsystem::Get(Seat.Get()) : nullptr;
			if (Here && ZoneId == FString(UTF8_TO_TCHAR(Here->Zone.id.c_str())).ToLower())
				return Seat->GuestRecord().OpenExits.Contains(Index);
			return {};
		};
	}
}
}  // namespace

bool FEISeatScreens::ObjectivesUp() const
{
	return (Pending && *Pending) || (Objectives && Objectives->IsValid() && (*Objectives)->IsUp());
}

TSharedPtr<SEIZoneObjectives> AEICampaignViewController::FieldObjectives() const
{
	const auto S = FieldScreens();
	return S.Objectives ? *S.Objectives : nullptr;
}

bool AEICampaignViewController::SeatObjectivesUp() const
{
	return FieldScreens().ObjectivesUp();
}

bool AEIPlayGameMode::IsObjectivesOpen() const
{
	return EISeatScreensOf(const_cast<AEIPlayGameMode&>(*this)).ObjectivesUp();
}

void AEIPlayGameMode::OpenQuests()
{
	if (auto* Seat = Cast<AEICampaignViewController>(GetWorld()->GetFirstPlayerController())) Seat->SeatOpenQuests();
}

void AEICampaignViewController::SeatOpenQuests()
{
	const auto S = FieldScreens();
	if (!SeatFieldSession() || !S.Objectives || !S.ObjectiveFrame || !S.Pending || SeatMenusOver()) return;
	const auto* Day = UEIDaylightSubsystem::Get(this);
	if (!S.Authority && !Day) return;
	const FString Zone = S.Authority ? S.Authority->CurrentZone : FString(UTF8_TO_TCHAR(Day->Zone.id.c_str()));
	SEIZoneObjectives::OpenForSeat(this, Zone, SeatVillage(), *S.Objectives, *S.ObjectiveFrame, *S.Pending);
}

void SEIZoneObjectives::TakeFrame(UObject* Owner, TSharedPtr<FEIFrozenFrame>& Backdrop, bool& bPending)
{
	Backdrop = MakeShared<FEIFrozenFrame>();
	bPending = true;
	// Never release a later pick, even if the same widget is used again before the capture returns.
	OnReleased = [Weak = TWeakObjectPtr<UObject>(Owner), &Backdrop, &bPending, Made = TWeakPtr<FEIFrozenFrame>(Backdrop)]
	{
		if (!Weak.IsValid() || !Backdrop || Backdrop != Made.Pin()) return;
		bPending = false;
		Backdrop.Reset();
	};
}

void SEIZoneObjectives::OpenForSeat(APlayerController* PC, const FString& CurrentZone, bool bVillage,
	TSharedPtr<SEIZoneObjectives>& Screen, TSharedPtr<FEIFrozenFrame>& Backdrop, bool& bPending)
{
	if (!PC || bPending || (Screen && Screen->IsUp())) return;
	UWorld* World = PC->GetWorld();
	auto* Seat = Cast<AEICampaignViewController>(PC);
	auto* Host = Seat ? Seat->FieldScreens().Authority : nullptr;
	auto* Data = UEIGameDataSubsystem::Get(PC);
	auto* Viewport = World->GetGameViewport();
	if (!UEIScriptSubsystem::Get(PC) || !Data || !Data->IsOpen() || !Data->Game().texts || !Viewport || !FSlateApplication::IsInitialized()) return;

	const EMode Mode = bVillage ? EMode::Village : EMode::Field;
	TArray<FString> Zones;
	if (bVillage)
	{
		const auto* Talk = UEIBriefingSubsystem::Get(PC);
		if (Talk && Talk->IsTalking()) return;
		FString Allod;
		Zones = EISideQuests::VillageQuestZones(PC, CurrentZone, &Allod);
		if (Zones.IsEmpty())
		{
			if (Host) Host->ObjectivesLog += FString::Printf(TEXT(" village %s (allod %s): no open quest"), *CurrentZone, *Allod);
			return;
		}
	}
	else UEIAudioSubsystem::Ui(PC, TEXT("buttons\\battle\\click.wav"));
	if (!Screen)
	{
		Screen = SNew(SEIZoneObjectives);
		Viewport->AddViewportWidgetContent(Screen.ToSharedRef(), 40);
		Screen->Setup(World);
	}
	Screen->bMayConfirm = true;
	Screen->OnConfirm = nullptr;
	SeatExitRule(Screen.Get(), PC);
	const TWeakObjectPtr<AEIPlayGameMode> Authority(Host);
	const TWeakObjectPtr<APlayerController> Player(PC);
	Screen->OnBack = [Authority, Player]
	{
		if (auto* M = Authority.Get())
		{
			M->ObjectivesLog += TEXT(" back");
			if (Player.IsValid()) Player->SetPause(M->bObjectivesPaused);
			M->SetTickableWhenPaused(M->bEscTickWhenPaused);
		}
		if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetAllUserFocusToGameViewport();
	};
	const TWeakObjectPtr<UObject> Owner(Host ? static_cast<UObject*>(Host) : PC);
	Screen->TakeFrame(Owner.Get(), Backdrop, bPending);
	Screen->Mode = Mode;
	FEIFrozenFrame::RequestModal(Backdrop, [Owner, Authority, Player, Mode, Zone = CurrentZone.ToLower(), Zones,
		Widget = TWeakPtr<SEIZoneObjectives>(Screen), Frame = Backdrop, &Backdrop, &bPending]
	{
		if (!Owner.IsValid() || !bPending || Backdrop != Frame) return;
		bPending = false;
		const auto Panel = Widget.Pin();
		if (!Panel || !Player.IsValid())
		{
			Backdrop.Reset();
			return;
		}
		if (auto* M = Authority.Get())
		{
			// Only the authority can pause the campaign when its local map opens.
			M->bObjectivesPaused = Player->IsPaused();
			M->bEscTickWhenPaused = M->PrimaryActorTick.bTickEvenWhenPaused;
			M->SetTickableWhenPaused(true);
			Player->SetPause(true);
		}
		Panel->Open(Mode, Zone, {}, Zones, Frame);
		if (Mode == EMode::Field && Panel->IsUp())
			if (AEIHUD* Hud = Cast<AEIHUD>(Player->GetHUD())) Hud->ClearQuestPulse();
		if (auto* M = Authority.Get())
			M->ObjectivesLog += FString::Printf(TEXT(" open %s %s"), ObjectivesModeName(Mode), *Panel->Zone);
	});
}

void AEICampaignViewController::FieldTravelObjectives(const FString& Zone)
{
	const auto S = FieldScreens();
	if (!S.Objectives || !S.ObjectiveFrame || !S.Pending) return;
	const TWeakObjectPtr<AEIPlayGameMode> Self(S.Authority);
	SEIZoneObjectives::OpenTravelForSeat(this, FieldTravelMap(), Zone,
		[Self](const FString& To, int32 Entrance, float Hours)
		{
			AEIPlayGameMode* M = Self.Get();
			if (!M) return;
			M->ObjectivesLog += FString::Printf(TEXT(" confirm %s:%d@%.0f"), *To, Entrance, Hours);
			// The trip replaces this game mode: the screen's log goes with the travel map's.
			if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(M))
			{
				Campaign->TravelMapLog += TEXT(" objectives: ") + M->ObjectivesLog.TrimStart();
			}
		}, *S.Objectives, *S.ObjectiveFrame, *S.Pending);
}

bool AEIPlayGameMode::TravelObjectivesWanted(const FEIFrozenFrame* Captured) const
{
	return SEIZoneObjectives::TravelPageWanted(Captured, ObjectivesFrame, bObjectivesPending, TravelMap);
}

bool SEIZoneObjectives::TravelPageWanted(const FEIFrozenFrame* Captured, const TSharedPtr<FEIFrozenFrame>& Backdrop, bool bPending,
	const AEITravelMap* Map)
{
	// The travel page opens only for the pick still waiting, while its map is open.
	return Captured && bPending && Backdrop.Get() == Captured && Map && Map->IsOpen();
}

void SEIZoneObjectives::OpenTravelForSeat(APlayerController* PC, AEITravelMap* Map, const FString& Zone,
	TFunction<void(const FString& Zone, int32 Entrance, float Hours)> RecordChoice,
	TSharedPtr<SEIZoneObjectives>& Screen, TSharedPtr<FEIFrozenFrame>& Backdrop, bool& bPending)
{
	if (!PC || !Map || !Map->IsOpen() || bPending || (Screen && Screen->IsUp())) return;
	UWorld* World = PC->GetWorld();
	if (!World) return;
	if (!Screen)
	{
		UGameViewportClient* Viewport = World->GetGameViewport();
		if (!Viewport || !FSlateApplication::IsInitialized()) return;
		Screen = SNew(SEIZoneObjectives);
		Viewport->AddViewportWidgetContent(Screen.ToSharedRef(), 40);
		Screen->Setup(World);
	}
	// The zone's offered entrances (Session.travel_options for it).
	TArray<FOption> Options;
	for (const AEITravelMap::FOption& O : Map->Options)
	{
		if (O.Zone.Equals(Zone, ESearchCase::IgnoreCase)) Options.Add({O.Entrance, O.Hours});
	}
	auto* Seat = Cast<AEICampaignViewController>(PC);
	auto* Host = Seat ? Seat->FieldScreens().Authority : nullptr;
	const TWeakObjectPtr<AEIPlayGameMode> Authority(Host);
	const TWeakObjectPtr<AEITravelMap> MapRef(Map);
	// zone_objectives.gd leader: a host or the current headless campaign
	// leader can confirm. Look up the offered route again when pressed.
	Screen->bMayConfirm = !Map->bReadOnly;
	SeatExitRule(Screen.Get(), PC);
	Screen->OnConfirm = [MapRef, RecordChoice = MoveTemp(RecordChoice)](const FString& To, int32 Entrance, float Hours)
	{
		AEITravelMap* M = MapRef.Get();
		if (!M || !M->IsOpen()) return;
		M->SetCovered(false);
		if (M->bReadOnly || !M->OnPicked) return;
		const auto* Choice = M->Options.FindByPredicate([&](const FEITravelOption& O)
		{
			return O.Zone.Equals(To, ESearchCase::IgnoreCase) && O.Entrance == Entrance && O.Hours == Hours;
		});
		if (!Choice) return;
		const FEITravelOption Pick = *Choice;
		if (RecordChoice) RecordChoice(To, Entrance, Hours);
		M->OnPicked(Pick);
	};
	Screen->OnBack = [Authority, MapRef]
	{
		// ✗ / Esc: back to the map.
		if (AEIPlayGameMode* M = Authority.Get()) M->ObjectivesLog += TEXT(" back");
		if (AEITravelMap* M = MapRef.Get()) M->SetCovered(false);
	};
	// The map's panels and buttons stay in the frozen, greyed frame; the live map is hidden behind it.
	const TWeakObjectPtr<UObject> Owner(Host ? static_cast<UObject*>(Host) : PC);
	Screen->TakeFrame(Owner.Get(), Backdrop, bPending);
	Screen->Mode = EMode::Travel;
	Map->CoverPage = Screen;  // the map owns a pick from the press, including the frame wait
	FEIFrozenFrame::Request(Backdrop, [Owner, Authority, MapRef, Zone, Options, Widget = TWeakPtr<SEIZoneObjectives>(Screen),
		Frame = TWeakPtr<FEIFrozenFrame>(Backdrop), &Backdrop, &bPending]
	{
		const TSharedPtr<FEIFrozenFrame> Captured = Frame.Pin();
		if (!Owner.IsValid() || !Captured || Backdrop != Captured) return;  // another pick replaced this one: its capture decides
		// AUD-e7a3ebb: Stay here (or the host's trip) closed the map while the frame was taken: no page.
		const bool bWanted = TravelPageWanted(Captured.Get(), Backdrop, bPending, MapRef.Get());
		bPending = false;
		const TSharedPtr<SEIZoneObjectives> Panel = Widget.Pin();
		AEITravelMap* M = MapRef.Get();
		if (!bWanted || !Panel || !M)
		{
			Backdrop.Reset();
			return;
		}
		Panel->bMayConfirm = !M->bReadOnly;
		M->SetCovered(true);
		Panel->Open(EMode::Travel, Zone, Options, {}, Captured);
		if (AEIPlayGameMode* Mode = Authority.Get()) Mode->ObjectivesLog += FString::Printf(TEXT(" open travel %s"), *Panel->Zone);
	}, true);
}

// -EIPlayObjectives=field|village|travel|travel-back (-EIPlayObjectivesVars=<var>=<value>,...
// set first): field / village: TAB at 30 % of the run; travel: the screen the
// -EIPlayTravelMap press opens. In real seconds after it shows: its state in
// objectives_log and a -objectives.png at +1; field / village: the second row
// clicked at +1.5 (a -objectives-row.png at +2.5), the close button at +3;
// travel: the check (travel-back: the cross) at +2.
void AEIPlayGameMode::ObjectivesSmoke()
{
	static FString Spec;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIPlayObjectives="), Spec);
	if (!bOn || bArrival || LoadedSave || ObjectivesSmokeStep >= 7)
	{
		return;
	}
	const bool bTravel = Spec.StartsWith(TEXT("travel"));
	if (ObjectivesSmokeStep == 0)
	{
		if (Elapsed < PlaySeconds * 0.3f)
		{
			return;
		}
		FString VarSpec;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayObjectivesVars="), VarSpec, false))
		{
			TArray<FString> Pairs;
			VarSpec.ParseIntoArray(Pairs, TEXT(","));
			UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
			for (const FString& P : Pairs)
			{
				FString K, V;
				if (Script && P.Split(TEXT("="), &K, &V))
				{
					Script->SetVar(TCHAR_TO_UTF8(*K), FCString::Atof(*V));
				}
			}
		}
		if (!bTravel)
		{
			OpenQuests();
		}
		++ObjectivesSmokeStep;
		return;
	}
	if (ObjectivesSmokeStep == 1)
	{
		if (Objectives.IsValid() && Objectives->IsUp())
		{
			ObjectivesSmokeClock = 0.0f;
			++ObjectivesSmokeStep;
		}
		return;
	}
	ObjectivesSmokeClock += FApp::GetDeltaTime();
	const float Steps[7] = {0.0f, 0.0f, 1.0f, 1.5f, 2.5f, 3.0f, 4.0f};
	const float At = bTravel && ObjectivesSmokeStep == 3 ? 2.0f : Steps[ObjectivesSmokeStep];
	if (ObjectivesSmokeClock < At || !Objectives.IsValid())
	{
		return;
	}
	const FString Base = FPaths::GetBaseFilename(PlayLog, false);
	SEIZoneObjectives& O = *Objectives;
	switch (ObjectivesSmokeStep)
	{
	case 2:
	{
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-objectives.png"), true, false);
		FString Es;
		for (int32 I = 0; I < int32(O.Entrances.size()); ++I)
		{
			const ei::objectives::Entrance& E = O.Entrances[size_t(I)];
			Es += FString::Printf(TEXT("%s%d:%s@%.0f%s"), Es.IsEmpty() ? TEXT("") : TEXT(" "), E.n, E.ok ? TEXT("ok") : TEXT("no"), E.hours, I == O.EntranceSel ? TEXT("*") : TEXT(""));
		}
		FString Desc;
		for (const ei::objectives::Line& L : O.Desc)
		{
			for (const ei::objectives::Run& R : L)
			{
				Desc += (Desc.IsEmpty() ? TEXT("") : TEXT(" | ")) + FString(UTF8_TO_TCHAR(R.text.c_str())).Left(40);
			}
		}
		ObjectivesLog += FString::Printf(TEXT(" shown %s %s title '%s' quests [%s] sel %d top %d entrances [%s] areas %d zones [%s] desc [%s]"),
			ObjectivesModeName(O.Mode), *O.Zone, *O.Title, *FString::Join(O.Quests, TEXT(" ")), O.Sel, O.Top, *Es, int32(O.Areas.size()),
			*FString::Join(O.Zones, TEXT(" ")), *Desc);
		break;
	}
	case 3:
		if (bTravel)
		{
			// The check (or the cross): the route's trip, else back to the map.
			O.ClickAt(O.ControlPoint(Spec == TEXT("travel-back") ? 1 : 0));
			ObjectivesSmokeStep = 7;
			return;
		}
		if (O.Quests.Num() > 1)
		{
			O.ClickAt(FVector2f(100.0f, 30.0f + 24.0f * float(1 - O.Top) + 12.0f));
			ObjectivesLog += FString::Printf(TEXT(" row %d"), O.Sel);
			// The pointer rests there (the real cursor too): the row's tip in the shot.
			const FVector2f Rest(100.0f, 30.0f + 24.0f * float(1 - O.Top) + 12.0f);
			O.RestPointer(Rest);
			if (AEIPlayerController* RestPC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
			{
				int32 W = 0, H = 0;
				RestPC->GetViewportSize(W, H);
				const ei::talk::Frame F = ei::talk::fitFrame(float(W), float(H));
				RestPC->PlaceCursor(FMath::RoundToInt(F.x(Rest.X)), FMath::RoundToInt(F.y(Rest.Y)));
			}
		}
		break;
	case 4:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-objectives-row.png"), true, false);
		ObjectivesLog += TEXT(" tip ") + O.ShownTip().Replace(TEXT("\n"), TEXT(" | "));
		break;
	case 5:
		O.ClickAt(O.ControlPoint(0));
		break;
	default:
		break;
	}
	++ObjectivesSmokeStep;
}

FORCENOINLINE void AEIPlayGameMode::ObjectivesFields(FJsonObject& J) const
{
	J.SetStringField(TEXT("objectives_log"), ObjectivesLog.TrimStart());
	J.SetBoolField(TEXT("objectives_open"), Objectives.IsValid() && Objectives->IsUp());
	J.SetBoolField(TEXT("objectives_backdrop_captured"), ObjectivesFrame && ObjectivesFrame->Grey.IsValid());
	J.SetNumberField(TEXT("objectives_opens"), Objectives.IsValid() ? Objectives->Opens : 0);
	J.SetStringField(TEXT("objectives_last_row"), SEIZoneObjectives::LastRow);
	if (Objectives.IsValid())
	{
		// The screen's first-visit hint (ZoneObjectives.screen_tutorial).
		J.SetStringField(TEXT("objectives_hint"), FString::Printf(TEXT("%s shown %d cues %d"), UTF8_TO_TCHAR(Objectives->Hint.Hints.last.c_str()),
			Objectives->Hint.Hints.presented, Objectives->Hint.Cues));
	}
}
