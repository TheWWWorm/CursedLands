#include "EIMarksPauseSmoke.h"

#include "Camera/CameraComponent.h"
#include "Dom/JsonObject.h"
#include "EICameraPawn.h"
#include "EIGridNav.h"
#include "EIParticles.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"

namespace EIMarksPauseSmoke
{
namespace
{
struct FMarksPauseState
{
	int32 Step = 0;
	float Clock = 0.0f;
	FVector From = FVector::ZeroVector;
	int32 FreeStart = -1, FreeEnd = -1, PauseStart = -1, PauseEnd = -1;
	float ZoomTarget = -1.0f, ZoomEye = -1.0f;
};
FMarksPauseState& MarksPauseState()
{
	static FMarksPauseState S;
	return S;
}
int32 Live(const AEIPlayGameMode& Mode)
{
	const AEIParticles* Fx = AEIParticles::Find(&Mode);
	return Fx ? Fx->LiveOrderMarks() : -1;
}
FVector Goal(AEIPlayGameMode& Mode, const AEIUnit* Unit, const FVector& From)
{
	FVector Out;
	for (int32 Try = 0; Try < 50; ++Try)
	{
		if (EINavQuery::RandomPoint(&Mode, Unit, From, 9.0f, Out) && FVector::Dist2D(Out, From) > 400.0f) return Out;
	}
	return From + FVector(600.0, 0.0, 0.0);
}
}

void Tick(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds)
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayMarksPause"));
	FMarksPauseState& S = MarksPauseState();
	if (!bOn || S.Step >= 5) return;
	AEIPlayerController* PC = Cast<AEIPlayerController>(Mode.GetWorld()->GetFirstPlayerController());
	if (!PC || PC->PartyUnits().IsEmpty() || !PC->PartyUnits()[0].IsValid()) return;
	const AEIUnit* Hero = PC->PartyUnits()[0].Get();
	if (S.Step == 0)
	{
		if (Elapsed < PlaySeconds * 0.25f) return;
		PC->SelectAll();
		// CL-644: zone1's opening line keeps the hero script-blocked past this step with the Russian voice; the order
		// was refused and no mark drawn. As the other smokes do, the smoke clears it.
		for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits()) if (U.IsValid()) U->bScriptBlocked = false;
		S.From = Hero->GetActorLocation();
		PC->SmokeOrderMove(Goal(Mode, Hero, S.From));
		S.Clock = 0.0f;
		S.Step = 1;
		return;
	}
	S.Clock += FApp::GetDeltaTime();
	if (S.Step == 1 && S.Clock >= 0.3f)
	{
		S.FreeStart = Live(Mode);
		S.Step = 2;
	}
	else if (S.Step == 2 && S.Clock >= 7.0f)
	{
		S.FreeEnd = Live(Mode);
		Mode.SetTickableWhenPaused(true);  // the smoke's steps go on in the pause
		PC->SetPause(true);
		PC->SmokeOrderMove(Goal(Mode, Hero, Hero->GetActorLocation()));
		S.Step = 3;
	}
	else if (S.Step == 3 && S.Clock >= 7.3f)
	{
		S.PauseStart = Live(Mode);
		if (AEICameraPawn* Cam = Cast<AEICameraPawn>(PC->GetPawn()))
		{
			Cam->Zoom(-6.0f);
			S.ZoomTarget = Cam->GetCameraDistance();
		}
		S.Step = 4;
	}
	else if (S.Step == 4 && S.Clock >= 14.0f)
	{
		S.PauseEnd = Live(Mode);
		if (const AEICameraPawn* Cam = Cast<AEICameraPawn>(PC->GetPawn()))
		{
			if (const UCameraComponent* Eye = Cam->FindComponentByClass<UCameraComponent>())
			{
				S.ZoomEye = float(FVector::Dist(Eye->GetComponentLocation(), Cam->GetActorLocation()));
			}
		}
		PC->SetPause(false);
		Mode.SetTickableWhenPaused(false);
		S.Step = 5;
	}
}

void Fields(FJsonObject& J)
{
	const FMarksPauseState& S = MarksPauseState();
	J.SetNumberField(TEXT("marks_pause_step"), S.Step);
	J.SetNumberField(TEXT("marks_free_start"), S.FreeStart);
	J.SetNumberField(TEXT("marks_free_end"), S.FreeEnd);
	J.SetNumberField(TEXT("marks_pause_start"), S.PauseStart);
	J.SetNumberField(TEXT("marks_pause_end"), S.PauseEnd);
	J.SetNumberField(TEXT("pause_zoom_target_cm"), S.ZoomTarget);
	J.SetNumberField(TEXT("pause_zoom_eye_cm"), S.ZoomEye);
}
}
