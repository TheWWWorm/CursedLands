// Session.leave_zone into an edge on AEIPlayGameMode: the revealed zones, the
// travel options, the global map (AEITravelMap) and the trip it picks.
#include "Dom/JsonObject.h"
#include "EIOptions.h"
#include "EICamp.h"
#include "EICampaignSubsystem.h"
#include "EICoopSessionSubsystem.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EITravelMap.h"
#include "EIPortraits.h"
#include "EIZoneObjectives.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

void AEIPlayGameMode::OpenTravelMap(const FString& Edge)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!Data || !Data->IsOpen() || !Data->Game().texts || !Campaign || !PC)
	{
		return;
	}
	const ei::GameData& Game = Data->Game();
	const ei::daylight::Campaign C = ei::daylight::parseCampaign(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage));
	const std::string E = TCHAR_TO_UTF8(*Edge.ToLower());
	auto Var = [Script](const std::string& K) { return Script ? Script->Var(K) : 0.0f; };
	// _reveal_travel_zones: entering an edge reveals its adjacent game zones (0 -> 1).
	for (const std::string& Id : ei::daylight::adjacentGameZones(C, E))
	{
		if (Script && Var("z." + Id) == 0.0f)
		{
			Script->SetVar("z." + Id, 1.0f);
		}
	}
	const FString Current = CurrentZone.ToLower();
	auto Exists = [&C, &Game](const std::string& Id)
	{
		// zone_exists: an edge, else a zone whose .mpr ships.
		const ei::daylight::Zone* Z = C.zone(Id);
		// findFile always names a path: the file itself must be there (GameFiles.exists; AUD-08c8cad).
		const std::string Mpr = Z && Z->type != "edge" ? Game.findFile("maps/" + Z->mpr + ".mpr") : std::string();
		return Z && (Z->type == "edge" || (!Mpr.empty() && FPaths::FileExists(UTF8_TO_TCHAR(Mpr.c_str()))));
	};
	auto Visited = [&Current, Campaign](const std::string& Id)
	{
		const FString F = UTF8_TO_TCHAR(Id.c_str());
		return F == Current || Campaign->HasZone(F);
	};
	auto Open = [&](const std::string& Id)
	{
		// zone_open: visited, z.<id> >= 1, or a village.
		const ei::daylight::Zone* Z = C.zone(Id);
		return Exists(Id) && (Visited(Id) || Var("z." + Id) >= 1.0f || (Z && Z->type == "brief"));
	};
	std::vector<ei::daylight::TravelOption> Found = ei::daylight::routeOptions(C, E, Var, Exists);
	if (Found.empty())
	{
		std::set<std::string> Seen = {TCHAR_TO_UTF8(*Current), E};
		Found = ei::daylight::edgeOptions(C, E, Seen, Open);
	}
	// START_ZONES (gz1g): its own piece only when visited and not the zone left
	// (the remake option start_zones, on by default; off: none, as the original).
	TArray<FString> StartZones;
	if (EIOptions::Get("start_zones") != 0 && Current != TEXT("gz1g") && Visited("gz1g") && Exists("gz1g"))
	{
		StartZones.Add(TEXT("gz1g"));
	}
	TArray<AEITravelMap::FOption> Options;
	TravelMapOptions.Reset();
	for (const ei::daylight::TravelOption& O : Found)
	{
		const FString Z = UTF8_TO_TCHAR(O.zone.c_str());
		if (Z == TEXT("gz1g") && !StartZones.Contains(Z))
		{
			continue;
		}
		Options.Add({Z, O.entrance, O.hours});
		TravelMapOptions += FString::Printf(TEXT("%s%s:%d@%.0f"), TravelMapOptions.IsEmpty() ? TEXT("") : TEXT(" "), *Z, O.entrance, O.hours);
	}
	AddIslandOptions(Edge, Options);  // the remake's trips to other islands (EIIslands.cpp)
	if (Options.IsEmpty())
	{
		// "leave_zone: no route from <edge>": the party stays.
		++TravelsRefused;
		TravelRefusal = TEXT("no route ") + Edge;
		return;
	}
	if (!TravelMap)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		TravelMap = GetWorld()->SpawnActor<AEITravelMap>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!TravelMap)
		{
			return;
		}
		TWeakObjectPtr<AEIPlayGameMode> Self(this);
		TravelMap->OnPicked = [Self](const AEITravelMap::FOption& O)
		{
			AEIPlayGameMode* M = Self.Get();
			if (!M) return;
			if (O.ReturnAllod.IsEmpty())
			{
				// A Suslanger revisit offered when the map opened may have lost its gate since: the map stays open
				// (session.gd _travel; Port audit AUD-22680a8). The authority's pick serves both seats.
				if (O.bRevisit && !M->IslandStillOffered(O)) return;
				M->TravelPicked(O.Zone, O.Entrance, O.Hours);
				return;
			}
			UEICampaignSubsystem* State = UEICampaignSubsystem::Get(M);
			if (!State) return;
			const auto PreviousReturns = State->IslandReturns;
			const FEIIslandReturn PreviousResume = State->PendingResume;
			const bool bPreviousResume = State->bPendingResume;
			const int32 PreviousTrips = State->IslandTrips;
			const FString PreviousLog = State->IslandLog;
			if (M->IslandPicked(O) && !M->TravelPicked(O.Zone, O.Entrance, O.Hours))
			{
				State->IslandReturns = PreviousReturns;
				State->PendingResume = PreviousResume;
				State->bPendingResume = bPreviousResume;
				State->IslandTrips = PreviousTrips;
				State->IslandLog = PreviousLog;
			}
		};
		TravelMap->OnStay = [Self]
		{
			AEIPlayGameMode* M = Self.Get();
			if (!M || !M->TravelMap)
			{
				return;
			}
			// Remake: "Stay here" closes the map; the party stays in the zone.
			++M->TravelMapStays;
			M->TravelMapResult = TEXT("stay");
			M->TravelMap->Close();
			if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(M))
			{
				Session->GuestTravelClosed();
			}
			if (APlayerController* P = M->GetWorld()->GetFirstPlayerController())
			{
				P->SetPause(M->bTravelMapPaused);
			}
		};
		// The camp, Esc and objectives buttons: one binding for every seat's map (CL-367); the host supplies its
		// objectives page and its game menu.
		TravelMap->BindSeat([Self](const FString& Zone)
		{
			if (AEIPlayGameMode* M = Self.Get()) M->OpenTravelObjectives(Zone);
		}, [Self]
		{
			if (AEIPlayGameMode* M = Self.Get()) M->OpenEscMenu();
		});
	}
	bTravelMapPaused = PC->IsPaused();
	SetTickableWhenPaused(true);
	{
		// A network game's world stops for the map too (Game "travel"); no other screen stops it.
		TGuardValue<bool> Hold(bSessionHold, true);
		PC->SetPause(true);
	}
	PC->SetShowMouseCursor(true);
	TravelMap->Open(Edge, Options, StartZones);
	if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
	{
		Session->GuestTravelOpened(Edge, Options, StartZones);
	}
	TravelMapResult.Reset();
	// The zones a route may pass (the edge's neighbours and theirs): z.<id> and whether their map ships.
	FString Passing;
	if (const ei::daylight::Zone* Ez = C.zone(E))
	{
		for (const ei::daylight::ZoneExit& Ex : Ez->exits)
		{
			Passing += FString::Printf(TEXT(" %s=%g%s"), UTF8_TO_TCHAR(Ex.to.c_str()), Var("z." + Ex.to), Exists(Ex.to) ? TEXT("") : TEXT("(no map)"));
		}
	}
	Campaign->TravelMapLog = FString::Printf(TEXT("opened %s allod %s pieces %d villages %d markers %d states [%s] options [%s] next [%s]"), *Edge.ToLower(),
		*TravelMap->Allod, TravelMap->Pieces, TravelMap->Briefs, TravelMap->Markers, *TravelMap->PieceStates, *TravelMapOptions, *Passing.TrimStart());
}

bool AEIPlayGameMode::TravelPicked(const FString& Zone, int32 Entrance, float Hours)
{
	// The handoff carries the route time. A refusal keeps the route map,
	// its pause and the live clocks ready for the same choice to be retried.
	if (!TravelTo(Zone, Entrance, Hours))
	{
		return false;
	}
	TravelMapResult = FString::Printf(TEXT("%s:%d +%.1fh"), *Zone, Entrance, Hours);
	if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this))
	{
		const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
		Campaign->TravelMapLog += FString::Printf(TEXT(" picked %s game_hours %.2f"), *TravelMapResult, Script ? Script->GameHours : -1.0);
	}
	if (TravelMap)
	{
		TravelMap->Close();
	}
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->SetPause(bTravelMapPaused);
	}
	if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
	{
		Session->GuestTravelClosed();
	}
	return true;
}

// -EIPlayTravelMap=<edge>[:<zone>|:auto|:stay|:camp] (auto: the longest offered
// route; -EIPlayTravelMapVars=<var>=<value>,... set first) (not after an arrival): the edge left
// by at 30 % of the run; in real seconds after the map opens: a
// -travelmap.png at +1, the pointer on the zone's place at +1.5 (a
// -travelmap-hover.png at +2.5), then at +3.5 the zone pressed (its quickest
// route) or Stay here; a piece opens its objectives screen, whose check is
// pressed at +6 unless -EIPlayObjectives=travel* drives it.
// :camp (GitHub #282): the map's camp button at +1.5, the dressing screen's doll sampled at +2.5 and +3.5 with the
// world's pause (travel_map: "camp paused P doll A -> B"), then the camp closed and Stay here.
// -EIPlayTravelMapEsc: the game menu opened from the map at +1.5 (a
// -travelmap-esc.png at +2.5), closed before the press.
// -EIPlayTravelMapTurn: the right button drags the island 300 pixels (1 rad)
// at +1.2 first. -EIPlayTravelMapArrived: also once on a level entered by a
// trip (-EIPlayTravel's), e.g. bz1g after zone1 (option start_zones).
void AEIPlayGameMode::TravelMapSmoke()
{
	ObjectivesSmoke();
	IslandSmoke();
	static FString Spec;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIPlayTravelMap="), Spec);
	static const bool bAfterTrip = FParse::Param(FCommandLine::Get(), TEXT("EIPlayTravelMapArrived"));
	// Once: the first arrived level only, not the one its own pick opens.
	static TWeakObjectPtr<UWorld> TripWorld;
	static bool bTripTaken = false;
	if (bOn && bArrival && bAfterTrip && !bTripTaken)
	{
		bTripTaken = true;
		TripWorld = GetWorld();
	}
	const bool bTripLevel = bArrival && bAfterTrip && TripWorld.Get() == GetWorld();
	if (!bOn || (bArrival && !bTripLevel) || (LoadedSave && !bArrival) || TravelMapSmokeStep >= 7)
	{
		return;
	}
	FString Edge = Spec, Zone;
	Spec.Split(TEXT(":"), &Edge, &Zone);
	if (TravelMapSmokeStep == 0)
	{
		if (Elapsed >= PlaySeconds * 0.3f)
		{
			// -EIPlayTravelMapVars=<var>=<value>,...: GS vars first (a visited village, a done zone).
			FString VarSpec;
			if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayTravelMapVars="), VarSpec, false))
			{
				TArray<FString> Pairs;
				VarSpec.ParseIntoArray(Pairs, TEXT(","));
				for (const FString& P : Pairs)
				{
					FString K, V;
					if (P.Split(TEXT("="), &K, &V))
					{
						if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
						{
							Script->SetVar(TCHAR_TO_UTF8(*K), FCString::Atof(*V));
						}
					}
				}
			}
			LeaveToZone(Edge, 1);
			++TravelMapSmokeStep;
		}
		return;
	}
	if (TravelMapSmokeStep == 1)
	{
		if (TravelMap && TravelMap->IsOpen())
		{
			TravelMapSmokeClock = 0.0f;
			++TravelMapSmokeStep;
		}
		return;
	}
	TravelMapSmokeClock += FApp::GetDeltaTime();
	const float Steps[7] = {0.0f, 0.0f, 1.0f, 1.5f, 2.5f, 3.5f, 6.0f};
	if (TravelMapSmokeClock < Steps[TravelMapSmokeStep] || !TravelMap)
	{
		return;
	}
	const FString Base = FPaths::GetBaseFilename(PlayLog, false);
	float X = 400.0f, Y = 300.0f;
	if (Zone == TEXT("auto"))
	{
		// The offered zone with the longest route.
		float Most = -1.0f;
		for (const AEITravelMap::FOption& O : TravelMap->Options)
		{
			if (O.Hours > Most)
			{
				Most = O.Hours;
				Zone = O.Zone;
			}
		}
	}
	switch (TravelMapSmokeStep)
	{
	case 2:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-travelmap.png"), true, false);
		break;
	case 3:
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTravelMapTurn")))
		{
			TravelMap->DragTurn(300.0f);
		}
		if (!Zone.IsEmpty() && Zone != TEXT("stay") && TravelMap->PlaceCentre(Zone, X, Y))
		{
			TravelMap->Hover(X, Y);
			TravelMap->bPinnedHover = true;  // until the press below (the real pointer would move it off)
			if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this))
			{
				Campaign->TravelMapLog += FString::Printf(TEXT(" point %s %.1f,%.1f -> %d '%s'"), *Zone, X, Y, TravelMap->HoverIndex, *TravelMap->HoverName);
			}
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTravelMapEsc")) && TravelMap->OnMenu)
		{
			TravelMap->OnMenu();
		}
		if (Zone == TEXT("camp") && TravelMap->OnCamp)
		{
			TravelMap->OnCamp();
		}
		break;
	case 4:
		if (Zone == TEXT("camp"))
		{
			const AEIPortraits* Stage = AEIPortraits::Find(GetWorld());
			TravelMapSmokeDoll = Stage ? Stage->DollClipTime() : -1.0f;
			FScreenshotRequest::RequestScreenshot(Base + TEXT("-travelmap-camp.png"), true, false);
			break;
		}
		// The pieces' shapes may come after the +1.5 s point: point again before the shot when nothing is hovered.
		if (!IsEscMenuOpen() && TravelMap->HoverIndex < 0 && !Zone.IsEmpty() && Zone != TEXT("stay") && TravelMap->PlaceCentre(Zone, X, Y))
		{
			TravelMap->Hover(X, Y);
			TravelMap->bPinnedHover = true;
		}
		FScreenshotRequest::RequestScreenshot(Base + (IsEscMenuOpen() ? TEXT("-travelmap-esc.png") : TEXT("-travelmap-hover.png")), true, false);
		if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this))
		{
			Campaign->TravelMapLog += FString::Printf(TEXT(" hover '%s' quests %d angle %.2f"), *TravelMap->HoverName, TravelMap->HoverQuests.Num(), TravelMap->Angle);
		}
		break;
	case 5:
		if (Zone == TEXT("camp"))
		{
			const AEIPortraits* Stage = AEIPortraits::Find(GetWorld());
			const UEICampSubsystem* Camp = UEICampSubsystem::Get(this);
			if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this))
			{
				Campaign->TravelMapLog += FString::Printf(TEXT(" camp open %d paused %d doll %.3f -> %.3f"), Camp && Camp->IsOpen() ? 1 : 0,
					GetWorld()->IsPaused() ? 1 : 0, TravelMapSmokeDoll, Stage ? Stage->DollClipTime() : -1.0f);
			}
			if (UEICampSubsystem* Open = UEICampSubsystem::Get(this); Open && Open->IsOpen())
			{
				Open->Close();
			}
			if (TravelMap->OnStay)
			{
				TravelMap->OnStay();
			}
			break;
		}
		if (IsEscMenuOpen())
		{
			CloseEscMenu();
		}
		if (Zone == TEXT("stay") && TravelMap->OnStay)
		{
			TravelMap->OnStay();
		}
		else
		{
			// AUD-d1ece45: the log names how the pick was made. "pick click" is the map's own press (the piece taken,
			// or its objectives screen up); "pick route-only" calls the travel callback past a place the map refused
			// (no piece, or an unexplored one, which Godot and the original reject too), so a run that arrives by it
			// proves the route and arrival, not the map's input.
			const bool bPlace = TravelMap->PlaceCentre(Zone, X, Y);
			TravelMap->bPinnedHover = false;
			if (bPlace)
			{
				TravelMap->Press(X, Y);
			}
			const bool bClicked = bPlace && (!TravelMap->IsOpen() || IsObjectivesOpen());
			UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
			if (Campaign)
			{
				Campaign->TravelMapLog += bClicked ? TEXT(" pick click ") + Zone
					: TEXT(" pick route-only ") + Zone + (bPlace ? TEXT(" (press refused)") : TEXT(" (no place)"));
			}
			if (bClicked)
			{
				break;
			}
			// The quickest option to the zone, as the pick.
			const AEITravelMap::FOption* Best = nullptr;
			for (const AEITravelMap::FOption& O : TravelMap->Options)
			{
				if (O.Zone == Zone && (!Best || O.Hours < Best->Hours))
				{
					Best = &O;
				}
			}
			if (Best && TravelMap->OnPicked)
			{
				const AEITravelMap::FOption Pick = *Best;
				TravelMap->OnPicked(Pick);
			}
		}
		break;
	default:
		if (Objectives.IsValid() && Objectives->IsUp() && Objectives->Mode == SEIZoneObjectives::EMode::Travel)
		{
			// The piece's objectives screen still up: its check (the quickest entrance).
			Objectives->ClickAt(Objectives->ControlPoint(0));
		}
		// Still open (nothing taken): the party stays, so the run can end.
		if (TravelMap->IsOpen() && TravelMap->OnStay)
		{
			TravelMap->OnStay();
		}
		break;
	}
	++TravelMapSmokeStep;
}

void AEIPlayGameMode::TravelMapFields(FJsonObject& J) const
{
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	J.SetStringField(TEXT("travel_map"), Campaign ? Campaign->TravelMapLog : FString());
	J.SetStringField(TEXT("travel_map_result"), TravelMapResult);
	J.SetNumberField(TEXT("travel_map_stays"), TravelMapStays);
	J.SetBoolField(TEXT("travel_map_open"), TravelMap && TravelMap->IsOpen());
	J.SetStringField(TEXT("travel_map_picked"), TravelMap ? TravelMap->Picked : FString());
	ObjectivesFields(J);
	IslandFields(J);
}
