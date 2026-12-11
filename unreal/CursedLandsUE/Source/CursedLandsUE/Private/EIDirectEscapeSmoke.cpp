// -EIPlayDirectEscape: walk the leader out of where it starts in third-person direct control, as a player steers:
// for eight directions a grid route to a point 30 m away, then only the forward input with the view turned to the
// route a little ahead. The port's first direct movement refused every step whose straight line was not clear,
// and the hero could not leave zone1's starting ruins; the grid's own steps (ei::direct::gridStep) follow Godot.
#include "EIPlayerController.h"
#include "EIControlGuide.h"
#include "EIGridNav.h"
#include "EIOptions.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
struct FEIDirectEscape
{
	bool bStarted = false, bDone = false, bStruck = false;
	int32 Shot = 0;
	FVector Home = FVector::ZeroVector, Goal = FVector::ZeroVector;
	int32 Attempt = -1, Next = 0, Reached = 0, Routed = 0, Look = 0;
	double AttemptAt = 0.0, Deadline = 0.0, LastProgressAt = 0.0;
	float Closest = 0.0f;
	TArray<FVector> Route;
	FString Log;
};
FEIDirectEscape GEscape;
}

void AEIPlayerController::DirectEscapeSmoke()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirectEscape"));
	if (!bOn || GEscape.bDone || Selected.IsEmpty() || !Selected[0].IsValid()) return;
	AEIUnit* U = Selected[0].Get();
	// After zone1's opening (Zak wakes on the floor, uspecial25: an action lock, as Godot's _anim_lock).
	// The zone's opening story blocks the hero while its line plays (a SCENARIO_BLOCK ack). The Russian voice's opening
	// outlasts the whole run, so the walk never began (no prints, test_unreal_footprint_size). Once he is up from the
	// floor the smoke clears it, as the aim wheel's and the click smokes do (CL-639).
	if (!GEscape.bStarted && !U->InAction()) U->bScriptBlocked = false;
	if (U->bScriptBlocked || !DirectUsable() || (!GEscape.bStarted && U->InAction())) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (!GEscape.bStarted)
	{
		GEscape.bStarted = true;
		GEscape.Home = U->GetActorLocation();
		EIOptions::Keep("control_mode", 2);  // as F6 does: the chosen view is kept (Auto follows the device)
		PadViewRequest = 2;  // third person
		GEscape.AttemptAt = Now + 1.0;
		return;
	}
	if (DirectMode != 2) return;
	const FVector At = U->GetActorLocation();
	if (GEscape.Attempt < 0 || Now >= GEscape.Deadline || FVector::Dist2D(At, GEscape.Goal) < 200.0f)
	{
		PadMoveInput = FVector2D::ZeroVector;  // the stick released between routes
		if (Now < GEscape.AttemptAt) return;
		if (GEscape.Attempt >= 0)
		{
			const bool bReached = FVector::Dist2D(At, GEscape.Goal) < 200.0f;
			GEscape.Reached += bReached;
			GEscape.Log += FString::Printf(TEXT("%d:%s:%.0fm "), GEscape.Attempt, bReached ? TEXT("reached") : TEXT("stuck"), FVector::Dist2D(At, GEscape.Goal) / 100.0f);
		}
		PadMoveInput = FVector2D::ZeroVector;
		for (++GEscape.Attempt; GEscape.Attempt < 8; ++GEscape.Attempt)
		{
			const float Angle = GEscape.Attempt * PI / 4.0f;
			const FVector Wanted = GEscape.Home + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f) * 3000.0f;
			EINavQuery::FPathOptions Options;
			Options.bPoints = true;
			EINavQuery::FPath Path;
			if (EINavQuery::FindPath(this, U, GEscape.Home, Wanted, Options, Path) && Path.Points.Num() > 1
				&& FVector::Dist2D(Path.Points.Last(), GEscape.Home) > 1500.0f)
			{
				GEscape.Route = Path.Points;
				GEscape.Goal = Path.Points.Last();
				break;
			}
			GEscape.Log += FString::Printf(TEXT("%d:no-route "), GEscape.Attempt);
		}
		if (GEscape.Attempt >= 8)
		{
			GEscape.bDone = true;
			PadMoveInput = FVector2D::ZeroVector;
			return;
		}
		++GEscape.Routed;
		U->SetActorLocation(GEscape.Home);
		GEscape.Next = 0;
		GEscape.LastProgressAt = Now;
		float Length = 0.0f;
		for (int32 I = 1; I < GEscape.Route.Num(); ++I) Length += FVector::Dist2D(GEscape.Route[I - 1], GEscape.Route[I]);
		GEscape.Deadline = Now + 6.0 + Length / 100.0f;  // a metre a second at worst
		GEscape.AttemptAt = Now + 0.5;
		return;
	}
	if (Now - GEscape.LastProgressAt >= 2.0)
	{
		GEscape.LastProgressAt = Now;
		UEIGridNav* Nav = UEIGridNav::Get(this);
		GEscape.Log += FString::Printf(TEXT("[%.0f,%.0f n%d/%d look%d heading%.0f %s] "), At.X - GEscape.Home.X, At.Y - GEscape.Home.Y, GEscape.Next, GEscape.Route.Num(), GEscape.Look, DirectHeading, Nav ? *Nav->DirectStats(U) : TEXT("-"));
	}
	if (Now < GEscape.AttemptAt) return;
	// -EIPlayDirectEscapeShots: on the first route, a strike while walking and the frames of the walk and the
	// swing (the top-left figure shows the drawn pose, Paperdoll follow_pose).
	static const bool bShots = FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirectEscapeShots"));
	if (bShots && GEscape.Attempt == 0)
	{
		const double Walked = Now - GEscape.AttemptAt;
		static const double ShotAt[] = {2.0, 3.15, 3.4, 3.65, 3.9};
		static const TCHAR* ShotName[] = {TEXT("walk"), TEXT("strike1"), TEXT("strike2"), TEXT("strike3"), TEXT("strike4")};
		if (!GEscape.bStruck && Walked >= 3.0)
		{
			GEscape.bStruck = true;
			DirectAction(false);
		}
		FString PlayLog;
		if (GEscape.Shot < 5 && Walked >= ShotAt[GEscape.Shot] && FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), PlayLog))
		{
			FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-") + ShotName[GEscape.Shot] + TEXT(".png"), true, false);
			FString Hint;
			bool bHintOn = false;
			DirectInteractionHint(Hint, bHintOn);
			const FEIControlGuideFrame& F = FieldControlGuide();  // the seats' one guide frame (CL-430)
			const AEIUnitAI* SAI = Cast<AEIUnitAI>(U->GetController());
			GEscape.Log += FString::Printf(TEXT("<%s kind%d ready%d text'%s' hint'%s' due%d rec%d cast%d act%.2f cross%d clip'%s' hp%.0f> "), ShotName[GEscape.Shot], int32(F.Kind), F.Ready ? 1 : 0, *F.Status, *Hint,
				SAI && SAI->DirectStrikeDue() ? 1 : 0, SAI && SAI->RecoveringFromAttack() ? 1 : 0, SAI && SAI->DirectCastProtected() ? 1 : 0, U->ActionSeconds(), U->bCrossClip ? 1 : 0, U->Figure ? *U->Figure->CurrentClip() : TEXT("-"), U->HP);
			++GEscape.Shot;
		}
	}
	// The point of the route two metres ahead of the hero: the view turns to it, the stick holds forward.
	while (GEscape.Next < GEscape.Route.Num() - 1 && FVector::Dist2D(At, GEscape.Route[GEscape.Next]) < 200.0f) ++GEscape.Next;
	// As a player looks where the way is open: the furthest route point within three metres in a clear line.
	int32& Look = GEscape.Look;
	Look = GEscape.Next;
	for (int32 I = GEscape.Next; I < GEscape.Route.Num() && FVector::Dist2D(At, GEscape.Route[I]) < 300.0f; ++I)
	{
		if (EINavQuery::LineClear(this, U, At, GEscape.Route[I], false, nullptr, nullptr)) Look = I;
	}
	const FVector Aim = GEscape.Route[Look] - At;
	DirectHeading = FMath::RadiansToDegrees(FMath::Atan2(Aim.Y, Aim.X));
	PadMoveInput = FVector2D(0.0f, 1.0f);
}

void AEIPlayerController::DirectEscapeFields(FJsonObject& J) const
{
	J.SetBoolField(TEXT("direct_escape_done"), GEscape.bDone);
	J.SetNumberField(TEXT("direct_escape_routed"), GEscape.Routed);
	J.SetNumberField(TEXT("direct_escape_reached"), GEscape.Reached);
	J.SetStringField(TEXT("direct_escape_log"), GEscape.Log);
}
