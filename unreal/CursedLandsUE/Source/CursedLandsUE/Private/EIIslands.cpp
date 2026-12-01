// The remake's trips to other islands (game/session.gd island_return_options,
// suslanger_revisit_options, _remember_island_position,
// _restore_island_position; ui/travel_map.gd _build_extra): from an edge of
// Gipat, Ingos or Suslanger the other islands' villages (or where a voluntary
// trip off them left from) are buttons under the travel map; a return trip
// remembers where the party leaves this island and stands it where it left
// the other one. Suslanger's visited zones behind the one-way transfer are
// offered again once the desert was reached.
#include "EIPlayGameMode.h"

#include "Dom/JsonObject.h"
#include "EIBriefings.h"
#include "EICampaignSubsystem.h"
#include "EIFormats_islands.h"
#include "EIFormats_campaignprofile.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIMovieSubsystem.h"
#include "EIScriptSubsystem.h"
#include "EITravelMap.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
struct FIslandCampaign
{
	bool bOk = false;
	ei::daylight::Campaign C;
};

FIslandCampaign IslandCampaign(const UObject* Context)
{
	FIslandCampaign Out;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (Data && Data->IsOpen() && Data->Game().texts)
	{
		const ei::GameData& Game = Data->Game();
		Out.C = ei::daylight::parseCampaign(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage));
		Out.bOk = true;
	}
	return Out;
}

FString ZoneTitle(const UObject* Context, const FString& Id)
{
	// Session.zone_title: the "zone <id>" text's first line, else the id.
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	FString T = Data && Data->IsOpen() ? Data->TextLine(TEXT("zone ") + Id) : FString();
	T.Split(TEXT("\n"), &T, nullptr);
	T.TrimStartAndEndInline();
	return T.IsEmpty() ? Id : T;
}
}  // namespace

void AEIPlayGameMode::AddIslandOptions(const FString& Edge, TArray<FEITravelOption>& Options)
{
	const FIslandCampaign IC = IslandCampaign(this);
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	if (!IC.bOk || !Campaign)
	{
		return;
	}
	const ei::daylight::Campaign& C = IC.C;
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	const UEIMovieSubsystem* Movies = UEIMovieSubsystem::Get(this);
	const UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(this);
	const ei::daylight::Zone* Here = C.zone(TCHAR_TO_UTF8(*CurrentZone.ToLower()));
	// Session island_return_options / suslanger_revisit_options: original story only.
	ei::islands::Gates Gates;
	Gates.otherCampaign = !ei::campaignprofile::matches(TCHAR_TO_UTF8(*Campaign->CampaignId()), ei::campaignprofile::Id::Original);
	Gates.storyParty = !CurrentParty.IsEmpty();
	Gates.noCamp = Script && FMath::IsNearlyEqual(Script->Var("i.nocamp"), 1.0f);
	Gates.movie = Movies && Movies->IsPlaying();
	Gates.cage = Here && Here->cage;
	Gates.dialog = Briefings && Briefings->IsTalking();
	Gates.blocked = Party.ContainsByPredicate([](const AEIUnit* U) { return U && U->bScriptBlocked; });
	std::map<std::string, ei::islands::Return> Returns;
	for (const TPair<FString, FEIIslandReturn>& R : Campaign->IslandReturns)
	{
		Returns[TCHAR_TO_UTF8(*R.Key)] = {TCHAR_TO_UTF8(*R.Value.Zone.ToLower()), R.Value.Entrance};
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const FString Current = CurrentZone.ToLower();
	auto Visited = [&](const std::string& Id)
	{
		const FString F = UTF8_TO_TCHAR(Id.c_str());
		return F == Current || Campaign->HasZone(F);
	};
	auto Stored = [&](const std::string& Id)
	{
		// Visited, its map shipped and stored with its scripts (zone_exists, zones[id].vm).
		const ei::daylight::Zone* Z = C.zone(Id);
		// findFile always names a path: the file itself must be there (AUD-08c8cad).
		const std::string Mpr = Z && Data ? Data->Game().findFile("maps/" + Z->mpr + ".mpr") : std::string();
		return Z && Campaign->HasZone(UTF8_TO_TCHAR(Id.c_str())) && !Mpr.empty() && FPaths::FileExists(UTF8_TO_TCHAR(Mpr.c_str()));
	};
	const std::string E = TCHAR_TO_UTF8(*Edge.ToLower());
	const std::string WorldAllod = Here ? Here->allod : std::string();
	const ei::daylight::Zone* Ez = C.zone(E);
	const std::string MapAllod = Ez ? Ez->allod : WorldAllod;
	// _build_extra: an offered route into another allod is its own button.
	for (FEITravelOption& O : Options)
	{
		O.bCross = ei::islands::crossIsland(C, TCHAR_TO_UTF8(*O.Zone.ToLower()), MapAllod);
		O.Title = ZoneTitle(this, O.Zone);
	}
	for (const ei::islands::Option& O : ei::islands::returnOptions(C, E, WorldAllod, Gates, Returns, Stored))
	{
		FEITravelOption& T = Options.AddDefaulted_GetRef();
		T.Zone = UTF8_TO_TCHAR(O.zone.c_str());
		T.Entrance = O.entrance;
		T.ReturnAllod = UTF8_TO_TCHAR(O.returnAllod.c_str());
		T.Title = ZoneTitle(this, T.Zone);
	}
	for (const ei::islands::Option& O : ei::islands::revisitOptions(C, E, WorldAllod, TCHAR_TO_UTF8(*Current), Gates, Visited, Stored))
	{
		if (!Options.ContainsByPredicate([&O](const FEITravelOption& X) { return X.Zone == UTF8_TO_TCHAR(O.zone.c_str()); }))
		{
			FEITravelOption& T = Options.AddDefaulted_GetRef();
			T.Zone = UTF8_TO_TCHAR(O.zone.c_str());
			T.Entrance = O.entrance;
			T.bRevisit = true;
			T.Title = ZoneTitle(this, T.Zone);
		}
	}
	FString Offered;
	for (const FEITravelOption& O : Options)
	{
		if (!O.ReturnAllod.IsEmpty() || O.bRevisit || O.bCross)
		{
			Offered += FString::Printf(TEXT(" %s:%d%s"), *O.Zone, O.Entrance, !O.ReturnAllod.IsEmpty() ? *(TEXT("<") + O.ReturnAllod) : O.bRevisit ? TEXT("(revisit)") : TEXT("(cross)"));
		}
	}
	Campaign->IslandLog += FString::Printf(TEXT("map %s offers [%s]; "), *Edge.ToLower(), *Offered.TrimStart());
}

bool AEIPlayGameMode::IslandStillOffered(const FEITravelOption& O)
{
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	if (!Campaign || !TravelMap)
	{
		return false;
	}
	// Session._travel: the gates checked again at the pick (suslanger_revisit_options for a revisit).
	TArray<FEITravelOption> Now;
	AddIslandOptions(TravelMap->Here, Now);
	if (!Now.ContainsByPredicate([&O](const FEITravelOption& X)
		{ return X.Zone == O.Zone && X.Entrance == O.Entrance && X.ReturnAllod == O.ReturnAllod && X.bRevisit == O.bRevisit; }))
	{
		Campaign->IslandLog += TEXT("pick refused; ");
		return false;
	}
	return true;
}

bool AEIPlayGameMode::IslandPicked(const FEITravelOption& O)
{
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	if (!Campaign || !TravelMap)
	{
		return false;
	}
	if (!IslandStillOffered(O))
	{
		return false;
	}
	// _remember_island_position: this island's zone, entrance and spots
	// (coordinates only: the zone's state stays in its ordinary save).
	FEIIslandReturn Here;
	Here.Allod = CurrentAllod();
	Here.Zone = CurrentZone.ToLower();
	Here.Entrance = ArrivalEntrance > 0 ? ArrivalEntrance : 1;
	const auto Remember = [&Here](const AEIUnit* U)
	{
		const FVector L = U->GetActorLocation();
		FEIIslandPose& P = Here.Poses.Add_GetRef({U->DisplayName, FVector2D(L.X / 100.0, -L.Y / 100.0), float(U->GetActorRotation().Yaw)});
		P.Merc = U->MercNumber;
		if (U->bPet) P.Pet = U->PetId;
	};
	for (const AEIUnit* U : Party)
	{
		if (U && U->IsAlive()) Remember(U);
	}
	// AUD-1e4d065: the party's pets keep their spots too (they deploy through the pet path).
	for (const AEIUnit* U : Units)
	{
		if (U && U->bPet && U->bPlayerUnit && U->PetId.IsValid() && U->IsAlive() && !Party.Contains(U)) Remember(U);
	}
	// The trip's resume: the other island's point (taken before it is cleared).
	const FEIIslandReturn* There = Campaign->IslandReturns.Find(O.ReturnAllod);
	Campaign->PendingResume = There ? *There : FEIIslandReturn();
	Campaign->bPendingResume = There != nullptr;
	if (!Here.Allod.IsEmpty())
	{
		Campaign->IslandReturns.Add(Here.Allod, Here);
	}
	++Campaign->IslandTrips;
	Campaign->IslandLog += FString::Printf(TEXT("return to %s (%s:%d, resume %s) remembered %s:%d with %d spots; "), *O.ReturnAllod, *O.Zone, O.Entrance,
		Campaign->bPendingResume ? TEXT("saved") : TEXT("none"), *Here.Zone, Here.Entrance, Here.Poses.Num());
	return true;
}

void AEIPlayGameMode::IslandArrived()
{
	// Session._enter_zone: entering a zone of an allod clears its return point.
	if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this))
	{
		const FString Allod = CurrentAllod();
		if (Campaign->IslandReturns.Remove(Allod) > 0)
		{
			Campaign->IslandLog += FString::Printf(TEXT("entered %s: its point cleared; "), *Allod);
		}
		// The return trip's spots, for this arrival only (another trip's zone: none).
		Campaign->bArrivalResume = Campaign->bPendingResume && Campaign->PendingResume.Zone.Equals(CurrentZone, ESearchCase::IgnoreCase);
		Campaign->ArrivalResume = Campaign->bArrivalResume ? Campaign->PendingResume : FEIIslandReturn();
		Campaign->bPendingResume = false;
	}
}

bool AEIPlayGameMode::IslandPetSpot(const AEIUnit* Pet, FVector& At, FRotator& Rot) const
{
	// AUD-1e4d065: a returning pet on the spot it had on this island.
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	if (!Campaign || !Campaign->bArrivalResume || !Pet || !Pet->PetId.IsValid() || !Map) return false;
	const FEIIslandPose* Pose = Campaign->ArrivalResume.Poses.FindByPredicate([Pet](const FEIIslandPose& P) { return P.Pet == Pet->PetId; });
	if (!Pose || !FMath::IsFinite(Pose->Pos.X) || !FMath::IsFinite(Pose->Pos.Y)) return false;
	const FVector Now = Pet->GetActorLocation();
	const double Lift = Now.Z - Map->HeightAtEI(Now.X / 100.0, -Now.Y / 100.0) * 100.0;
	At = FVector(Pose->Pos.X * 100.0, -Pose->Pos.Y * 100.0, Map->HeightAtEI(Pose->Pos.X, Pose->Pos.Y) * 100.0 + Lift);
	Rot = FRotator(0.0f, Pose->Facing, 0.0f);
	return true;
}

bool AEIPlayGameMode::IslandSpot(int32 PartyIndex, FVector& At, FRotator& Rot) const
{
	// _restore_island_position: each unit on its spot (by name); one hired
	// during the trip next to the first hero's spot.
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	const AEIUnit* U = Party.IsValidIndex(PartyIndex) ? Party[PartyIndex].Get() : nullptr;
	if (!Campaign || !Campaign->bArrivalResume || !U || !Map || Campaign->ArrivalResume.Poses.IsEmpty())
	{
		return false;
	}
	const TArray<FEIIslandPose>& Poses = Campaign->ArrivalResume.Poses;
	// AUD-1e4d065: a mercenary by its number, whatever the party's order; the others (the hero, older records)
	// by name: the I-th unit of a name takes the I-th spot of that name (two "Zak"s).
	const FEIIslandPose* Pose = nullptr;
	if (U->MercNumber >= 0)
	{
		Pose = Poses.FindByPredicate([U](const FEIIslandPose& P) { return P.Merc == U->MercNumber; });
	}
	if (!Pose)
	{
		int32 Same = 0;
		for (int32 I = 0; I < PartyIndex; ++I)
		{
			Same += Party[I] && Party[I]->DisplayName == U->DisplayName && Party[I]->MercNumber < 0 ? 1 : 0;
		}
		for (const FEIIslandPose& P : Poses)
		{
			if (P.Unit == U->DisplayName && P.Merc < 0 && !P.Pet.IsValid() && Same-- == 0)
			{
				Pose = &P;
				break;
			}
		}
	}
	FVector2D Pos;
	if (Pose && FMath::IsFinite(Pose->Pos.X) && FMath::IsFinite(Pose->Pos.Y))
	{
		Pos = Pose->Pos;
		Rot = FRotator(0.0f, Pose->Facing, 0.0f);
	}
	else
	{
		const ei::Vec2 Q = ei::play::deploySlot({float(Poses[0].Pos.X), float(Poses[0].Pos.Y)}, PartyIndex);
		Pos = FVector2D(Q.x, Q.y);
	}
	At = FVector(Pos.X * 100.0, -Pos.Y * 100.0, Map->HeightAtEI(Pos.X, Pos.Y) * 100.0 + (At.Z - Map->HeightAtEI(At.X / 100.0, -At.Y / 100.0) * 100.0));
	return true;
}

// -EIPlayIslands: the trips to other islands over four levels, from bz1g
// (-Map basegipat): (1) the trip to Ingos' bz8k; (2) the hero steps 6 m
// east, gz11k_bz8k opens the map (-islands-ingos.png at +1, the return
// button hovered at +1.5, -islands-ingos-tip.png at +2.5) and "Return to
// Gipat" is pressed at +3.5; (3) at bz1g, gz1g_bz1g's map (-islands-gipat.png)
// and "Return to Ingos"; (4) at bz8k the hero stands where it left, a quick
// save and its load carry the points (5).
void AEIPlayGameMode::IslandSmoke()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayIslands"));
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	if (!bOn || !Campaign)
	{
		return;
	}
	static TWeakObjectPtr<UWorld> StepWorld;
	static int32 Step = 0;
	static float Clock = 0.0f;
	if (StepWorld.Get() != GetWorld())
	{
		StepWorld = GetWorld();
		Step = 0;
		Clock = 0.0f;
	}
	const FString Base = FPaths::GetBaseFilename(PlayLog, false);
	const FString Zone = CurrentZone.ToLower();
	if (Step == 0)
	{
		if (Elapsed < PlaySeconds * 0.3f || Party.IsEmpty() || !Party[0])
		{
			return;
		}
		++Step;
		const FVector L = Party[0]->GetActorLocation();
		Campaign->IslandLog += FString::Printf(TEXT("[%s%s hero %.1f,%.1f] "), *Zone, bArrival ? *FString::Printf(TEXT(" arrived:%d"), ArrivalEntrance) : LoadedSave ? TEXT(" loaded") : TEXT(""),
			L.X / 100.0, -L.Y / 100.0);
		if (LoadedSave && !bArrival)
		{
			Campaign->IslandLog += FString::Printf(TEXT("points after the load %d; "), Campaign->IslandReturns.Num());
			Step = 99;
		}
		else if (Zone == TEXT("bz1g") && !bArrival)
		{
			TravelTo(TEXT("bz8k"), 1);
			Step = 99;
		}
		else if (Zone == TEXT("bz8k") && Campaign->IslandTrips == 0)
		{
			// Away from the entrance first, so the way back shows the spot kept.
			const FVector2D P(L.X / 100.0 + 6.0, -L.Y / 100.0);
			Party[0]->TeleportTo(FVector(P.X * 100.0, -P.Y * 100.0, Map ? Map->HeightAtEI(P.X, P.Y) * 100.0 + 90.0 : L.Z), Party[0]->GetActorRotation(), false, true);
			LeaveToZone(TEXT("gz11k_bz8k"), 1);
		}
		else if (Zone == TEXT("bz1g") && Campaign->IslandTrips == 1)
		{
			LeaveToZone(TEXT("gz1g_bz1g"), 1);
		}
		else if (Zone == TEXT("bz8k") && Campaign->IslandTrips == 2)
		{
			const FEIIslandReturn* Gipat = Campaign->IslandReturns.Find(TEXT("gipat"));
			Campaign->IslandLog += FString::Printf(TEXT("points %d (gipat %s, ingos %s); "), Campaign->IslandReturns.Num(), Gipat ? *Gipat->Zone : TEXT("-"),
				Campaign->IslandReturns.Contains(TEXT("ingos")) ? TEXT("kept") : TEXT("cleared"));
			if (SaveToSlot(UEISaveGame::QuickSlot))
			{
				QuickLoad();
			}
			Step = 99;
		}
		else
		{
			Step = 99;
		}
		return;
	}
	if (Step >= 99 || !TravelMap)
	{
		return;
	}
	if (Step == 1)
	{
		if (TravelMap->IsOpen())
		{
			Clock = 0.0f;
			++Step;
		}
		return;
	}
	Clock += FApp::GetDeltaTime();
	int32 Return = -1;
	for (int32 I = 0; I < TravelMap->Options.Num(); ++I)
	{
		Return = Return < 0 && !TravelMap->Options[I].ReturnAllod.IsEmpty() ? I : Return;
	}
	if (Step == 4)
	{
		TravelMap->HoverExtra(Return);  // held there until the tip's shot (a window's mouse move resets it)
	}
	const float Steps[6] = {0.0f, 0.0f, 1.0f, 1.5f, 2.5f, 3.5f};
	if (Step >= 6 || Clock < Steps[Step])
	{
		return;
	}
	const FString Shot = Base + (Zone == TEXT("bz8k") ? TEXT("-islands-ingos") : TEXT("-islands-gipat"));
	switch (Step)
	{
	case 2:
		FScreenshotRequest::RequestScreenshot(Shot + TEXT(".png"), true, false);
		break;
	case 3:
		Campaign->IslandLog += FString::Printf(TEXT("buttons %d [%s] hover %d; "), TravelMap->ExtraButtons, *TravelMap->ExtraLabels, TravelMap->HoverExtra(Return) ? 1 : 0);
		break;
	case 4:
		FScreenshotRequest::RequestScreenshot(Shot + TEXT("-tip.png"), true, false);
		break;
	case 5:
		if (!TravelMap->PressExtra(Return) && TravelMap->OnStay)
		{
			Campaign->IslandLog += TEXT("no return button; ");
			TravelMap->OnStay();
		}
		break;
	default:
		break;
	}
	++Step;
}

void AEIPlayGameMode::IslandFields(FJsonObject& J) const
{
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	if (!Campaign)
	{
		return;
	}
	J.SetStringField(TEXT("islands"), Campaign->IslandLog);
	J.SetNumberField(TEXT("island_trips"), Campaign->IslandTrips);
	FString Points;
	for (const TPair<FString, FEIIslandReturn>& R : Campaign->IslandReturns)
	{
		Points += FString::Printf(TEXT("%s%s=%s:%d(%d)"), Points.IsEmpty() ? TEXT("") : TEXT(" "), *R.Key, *R.Value.Zone, R.Value.Entrance, R.Value.Poses.Num());
	}
	J.SetStringField(TEXT("island_points"), Points);
	if (!Party.IsEmpty() && Party[0])
	{
		const FVector L = Party[0]->GetActorLocation();
		J.SetStringField(TEXT("island_hero"), FString::Printf(TEXT("%s %.1f,%.1f"), *CurrentZone.ToLower(), L.X / 100.0, -L.Y / 100.0));
	}
}
