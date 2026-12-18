// Drives a real host or guest process from the main menu through the same screen,
// chat line and HUD dispatch a player uses, and records what actually happened.
#include "EICoopMenuDriver.h"
#include "EICoopMenuDriverInternal.h"
#include "EIMods.h"
#include "EIRayShadows.h"
#include "EIViewTangents.h"

namespace EICoopMenuDriver
{
FString& GivenGuestItem() {static FString Item;return Item;}  // lmp_give_guest
int32 FeedbackSplatters(UWorld& World)
{
	int32 Count = 0;
	for (TActorIterator<AEIGroundMarks> It(&World); It; ++It)
	{
		Count += It->Splatters;
	}
	return Count;
}

void RecordFeedbackSplatters(FJsonObject& Row, UWorld& World, int32 Before)
{
	Row.SetBoolField(TEXT("marks"), EIOptions::Get("marks") != 0);
	Row.SetNumberField(TEXT("splatters"), FeedbackSplatters(World) - Before);
}

TArray<TSharedPtr<FJsonValue>> FeedbackRows(const TArray<TPair<int32, uint8>>& Values)
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const auto& [Number, Flags] : Values)
	{
		auto Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("number"), Number);
		Row->SetNumberField(TEXT("flags"), Flags);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Rows;
}

void RecordProjection(APlayerController& PC, FJsonObject& Report, const FString& Tag)
{
	// CL-925. Read the cached view that actually reached the renderer. Compare
	// the culling frustum with projection and picking through the local player.
	FIntPoint Size = FIntPoint::ZeroValue;
	PC.GetViewportSize(Size.X, Size.Y);
	if (!PC.PlayerCameraManager || Size.X <= 0 || Size.Y <= 0) return;
	const FMinimalViewInfo& View = PC.PlayerCameraManager->GetCameraCacheView();
	auto Lens = MakeShared<FJsonObject>();
	Lens->SetNumberField(TEXT("width"), Size.X);
	Lens->SetNumberField(TEXT("height"), Size.Y);
	Lens->SetNumberField(TEXT("aspect"), View.AspectRatio);
	if (const auto* Target = PC.GetViewTarget()) Lens->SetStringField(TEXT("target"), Target->GetClass()->GetName());
	double X, Y;
	EIViewTangents::ForPlayer(&PC, View, X, Y);
	Lens->SetNumberField(TEXT("player_x"), X);
	Lens->SetNumberField(TEXT("player_y"), Y);
	const auto CheckAxis = [&](const FString& Key, EAspectRatioAxisConstraint Axis)
	{
		EIViewTangents::For(View, Axis, Size, X, Y);
		Lens->SetNumberField(Key + TEXT("_x"), X);
		Lens->SetNumberField(Key + TEXT("_y"), Y);
	};
	CheckAxis(TEXT("vertical"), AspectRatio_MaintainYFOV);
	CheckAxis(TEXT("horizontal"), AspectRatio_MaintainXFOV);
	CheckAxis(TEXT("major"), AspectRatio_MajorAxisFOV);

	const FVector Mark = View.Location + View.Rotation.RotateVector(FVector(1000, 200, 150));
	FVector2D Pixel;
	FVector Origin, Direction;
	if (PC.ProjectWorldLocationToScreen(Mark, Pixel) && PC.DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Origin, Direction))
	{
		Lens->SetNumberField(TEXT("pixel_x"), Pixel.X);
		Lens->SetNumberField(TEXT("pixel_y"), Pixel.Y);
		Lens->SetNumberField(TEXT("miss_cm"), FMath::PointDistToLine(Mark, Direction, Origin));
	}
	Report.SetObjectField(Tag + TEXT("_lens"), Lens);
}

TSharedPtr<FCoopMenuDriverState> GDriver;
FDelegateHandle QuestCameraHandle;
TArray<TSharedPtr<FJsonValue>> QuestCameraFrames;

// The real input path: Slate routes these events exactly as it routes the platform's,
// through the top widget or the game viewport to the player controller's bindings.
FVector2D WindowOrigin(UGameInstance* Instance)
{
	const UGameViewportClient* V = Instance->GetGameViewportClient();
	const TSharedPtr<SWindow> W = V ? V->GetWindow() : nullptr;
	return W.IsValid() ? FVector2D(W->GetPositionInScreen()) : FVector2D::ZeroVector;
}
FVector2D ViewportSize(UGameInstance* Instance)
{
	FVector2D Size = FVector2D::ZeroVector;
	if (const UGameViewportClient* V = Instance->GetGameViewportClient()) V->GetViewportSize(Size);
	return Size;
}
void SlateMove(UGameInstance* Instance, const FVector2D& Pixel)
{
	FSlateApplication& App = FSlateApplication::Get();
	const FVector2f Screen = FVector2f(WindowOrigin(Instance) + Pixel);
	const FPointerEvent Move(0, Screen, Screen - FVector2f(1, 1), TSet<FKey>(), EKeys::Invalid, 0, FModifierKeysState());
	App.SetCursorPos(FVector2D(Screen));
	App.ProcessMouseMoveEvent(Move);
}
void SlateClick(UGameInstance* Instance, const FVector2D& Pixel, const FKey& Button)
{
	FSlateApplication& App = FSlateApplication::Get();
	SlateMove(Instance, Pixel);
	const FVector2f Screen = FVector2f(WindowOrigin(Instance) + Pixel);
	TSet<FKey> Held;
	Held.Add(Button);
	App.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(0, Screen, Screen, Held, Button, 0, FModifierKeysState()));
	App.ProcessMouseButtonUpEvent(FPointerEvent(0, Screen, Screen, TSet<FKey>(), Button, 0, FModifierKeysState()));
}
void SlateKeyEvent(const FKey& Key, bool bDown, const FModifierKeysState& Modifiers, bool bRepeat)
{
	FSlateApplication& App = FSlateApplication::Get();
	const uint32* Code = nullptr, *Char = nullptr;
	FInputKeyManager::Get().GetCodesFromKey(Key, Code, Char);
	const FKeyEvent Event(Key, Modifiers, 0, bRepeat, Char ? *Char : 0, Code ? *Code : 0);
	if (bDown) App.ProcessKeyDownEvent(Event);
	else App.ProcessKeyUpEvent(Event);
}
void SlateKey(const FKey& Key) {SlateKeyEvent(Key, true);SlateKeyEvent(Key, false);}
FVector2D Camp800(UGameInstance* Instance, float X, float Y)
{
	const FVector2D Size = ViewportSize(Instance);
	const ei::talk::Frame F = ei::talk::fitFrame(float(Size.X), float(Size.Y));
	return FVector2D(F.x(X), F.y(Y));
}
void Step(FCoopMenuDriverState& D, const FString& Line, const FString& Result)
{
	TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("line"), Line);
	Row->SetStringField(TEXT("result"), Result);
	Row->SetNumberField(TEXT("at"), FPlatformTime::Seconds());
	D.Steps.Add(MakeShared<FJsonValueObject>(Row));
	UE_LOG(LogTemp, Display, TEXT("EICoopMenuDriver: %s -> %s"), *Line, *Result);
}
void Write(FCoopMenuDriverState& D)
{
	if (D.ReportPath.IsEmpty()) return;
	D.Report->SetArrayField(TEXT("steps"), D.Steps);
	D.Report->SetArrayField(TEXT("chat"), D.Chats);
	FString Text;
	FJsonSerializer::Serialize(D.Report, TJsonWriterFactory<>::Create(&Text));
	FFileHelper::SaveStringToFile(Text, *D.ReportPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
void Finish(FCoopMenuDriverState& D, const FString& Status)
{
	if (D.bFinished) return;
	UGameViewportClient::OnViewportRendered().Remove(QuestCameraHandle);
	QuestCameraHandle.Reset();
	D.bFinished = true;
	D.Report->SetStringField(TEXT("status"), Status);
	Write(D);
}
AEIPlayGameMode* PlayMode(UWorld* World) {return World ? Cast<AEIPlayGameMode>(World->GetAuthGameMode()) : nullptr;}
AEICoopSessionPlayerController* GuestPC(UGameInstance* Instance, UWorld* World)
{
	return World ? Cast<AEICoopSessionPlayerController>(Instance->GetFirstLocalPlayerController(World)) : nullptr;
}
int64 OwnHeroEntity(AEICoopSessionPlayerController* PC)
{
	for (const int64 Id : PC->HUDSubjects()) if (const auto* V = PC->HUDView(Id); V && V->identity.owner == PC->HUDContext().player && PC->HUDHero(Id)) return Id;
	return 0;
}
AActor* OwnHero(UGameInstance* Instance, UWorld* World)
{
	if (auto* Mode = PlayMode(World)) return AEIPlayGameMode::MainHero(Mode);
	if (auto* PC = GuestPC(Instance, World); PC && PC->HasGameplayBaseline()) return PC->HUDSubject(OwnHeroEntity(PC));
	return nullptr;
}

void Do(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line)
{
	UGameInstance* Instance = Fe->GetGameInstance();
	UWorld* World = Instance->GetWorld();
	auto Screen = Fe->Screen();
	auto Overlay = Fe->Overlay();
	FString Cmd, Rest;
	if (!Line.Split(TEXT(" "), &Cmd, &Rest)) Cmd = Line;
	auto* PC = GuestPC(Instance, World);
	auto* Mode = PlayMode(World);
	FString Result = TEXT("ok");
	if (RunCampaignExitCommand(D, World, Mode, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
    if(RunInteractionProbe(D,World,Mode,PC,Cmd,Rest,Result)){Step(D,Line,Result);return;}
	if (RunListScrollCommand(D, Screen, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (RunCompanionCommand(D, Instance, World, Mode, PC, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (RunFoeStageCommand(D, Instance, World, Mode, PC, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (RunLmpWriteCommand(D, Fe, Mode, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (RunChestCommand(D, Instance, Mode, PC, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (RunScienceCommand(D, Instance, Mode, PC, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (RunPadPageCommand(D, Instance, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (RunPadTargetCommand(D, Instance, PC, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (Cmd == TEXT("selectparty"))
	{
		auto* Field = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World));
		if (Field) Field->SelectAllTouch();
		else Result = TEXT("missing field controller");
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("pressbound"))
	{
		const auto Keys = AEIPlayerController::OptionKeysNow(Rest);
		if (Keys.IsEmpty()) Result = TEXT("action has no bound key");
		else SlateKey(Keys[0]);
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("stripclick") || Cmd == TEXT("stripreport"))
	{
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		const auto* Field = Cast<AEICampaignViewController>(Local);
		const auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		if (!Hud || !Field) Result = TEXT("missing field HUD");
		else if (Cmd == TEXT("stripreport"))
		{
			Record(D, Rest + TEXT("_clicks"), Hud->StripClicks);
			D.Report->SetBoolField(Rest + TEXT("_follow"), Field->StripFollowOn());
			D.Report->SetBoolField(Rest + TEXT("_science"), Field->StripScienceOn());
			// Q-94 (CL-463, CL-472): the seat's strip cells and the Use/Steal level its tip reads, from the shared rule.
			Record(D, Rest + TEXT("_cells"), Field->FieldStripCells());
			Record(D, Rest + TEXT("_science_level"), Field->FieldStripScienceLevel());
		}
		else if (Rest == TEXT("follow") || Rest == TEXT("science"))
		{
			const float Scale = ViewportSize(Instance).Y / 600.f;
			SlateClick(Instance, FVector2D(20.f, Rest == TEXT("follow") ? 490.f : 450.f) * Scale);
		}
		else Result = TEXT("unknown action strip cell");
		Step(D, Line, Result);
		return;
	}
	if (RunVillageNameCommand(D, Instance, Fe, Mode, PC, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (RunTalkLitCommand(D, World, Mode, PC, Cmd, Result)) {Step(D, Line, Result);return;}
	if (RunBaseStripCommand(D, World, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (RunOverlayCommand(D, Instance, World, Overlay, Cmd, Rest, Result)) {Step(D, Line, Result);return;}
	if (Cmd == TEXT("dragpointer") || Cmd == TEXT("dragreport"))
	{
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		auto* Host = Cast<AEIPlayerController>(Local);
		if (!Local || (!Host && !PC)) Result = TEXT("field controller unavailable");
		else if (Cmd == TEXT("dragreport"))
		{
			FVector2D A, B;
			const bool bFrame = Host ? Host->SelectionBox(A, B) : PC->HUDSelectionBox(A, B);
			D.Report->SetBoolField(Rest + TEXT("_frame"), bFrame);
			if (bFrame)
			{
				D.Report->SetNumberField(Rest + TEXT("_dx"), B.X - A.X);
				D.Report->SetNumberField(Rest + TEXT("_dy"), B.Y - A.Y);
			}
		}
		else
		{
			TArray<FString> Parts;
			Rest.ParseIntoArrayWS(Parts);
			if (Parts.Num() != 3) Result = TEXT("expected down, move or up and two pixel coordinates");
			else
			{
				const FVector2D Pixel(FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2]));
				SlateMove(Instance, Pixel);
				if (Host) Host->PlaceCursor(int32(Pixel.X), int32(Pixel.Y));
				if (Parts[0] != TEXT("move"))
				{
					const bool bDown = Parts[0] == TEXT("down");
					TSet<FKey> Held;
					if (bDown) Held.Add(EKeys::LeftMouseButton);
					const FVector2f At(WindowOrigin(Instance) + Pixel);
					const FPointerEvent Event(0, At, At, Held, EKeys::LeftMouseButton, 0, FModifierKeysState());
					if (bDown) FSlateApplication::Get().ProcessMouseButtonDownEvent(nullptr, Event);
					else if (Parts[0] == TEXT("up")) FSlateApplication::Get().ProcessMouseButtonUpEvent(Event);
					else Result = TEXT("unknown pointer action");
				}
			}
		}
		Step(D, Line, Result);
		return;
	}
    if (Cmd == TEXT("fieldgesture") && PC)
    {
        auto& App=FSlateApplication::Get();
        if(Rest==TEXT("flush"))PC->FlushPressedKeys();
        else if(Rest==TEXT("stop"))PC->HUDStop();
        else if(Rest==TEXT("down") || Rest==TEXT("up") || Rest==TEXT("frame-down") || Rest==TEXT("frame-drag"))
        {
            FVector2D Pixel=ViewportSize(Instance)*FVector2D(.64,.46);
            if(Rest.StartsWith(TEXT("frame-")))
            {
                auto* Actor=PC->HUDSubject(PC->GuestOwnEntity());
                if(!Actor || !PC->ProjectWorldLocationToScreen(Actor->GetActorLocation(),Pixel,false))Result=TEXT("frame subject unavailable");
                else Pixel+=Rest==TEXT("frame-down")?FVector2D(-120,-150):FVector2D(120,150);
            }
            else if(Rest==TEXT("up"))
            {
                float X=0,Y=0;PC->GetMousePosition(X,Y);Pixel=FVector2D(X,Y);
            }
            if(Result==TEXT("ok"))
            {
                SlateMove(Instance,Pixel);
                if(Rest!=TEXT("frame-drag"))
                {
                    const bool Down=Rest!=TEXT("up");TSet<FKey> Held;if(Down)Held.Add(EKeys::LeftMouseButton);
                    const FVector2f PointerScreen=FVector2f(WindowOrigin(Instance)+Pixel);
                    const FPointerEvent Event(0,PointerScreen,PointerScreen,Held,EKeys::LeftMouseButton,0,FModifierKeysState());
                    if(Down)App.ProcessMouseButtonDownEvent(nullptr,Event);else App.ProcessMouseButtonUpEvent(Event);
                }
            }
        }
        else
        {
            auto Row=MakeShared<FJsonObject>();PC->HUDFields(*Row);
            FVector2D A,B;Row->SetBoolField(TEXT("frame"),PC->HUDSelectionBox(A,B));
            Row->SetNumberField(TEXT("selected"),PC->HUDSelection().selected().size());
            Row->SetBoolField(TEXT("blocked"), PC->HUDClicksBlocked());
            Row->SetNumberField(TEXT("under_cursor"), double(PC->HUDUnderCursor()));
            FVector Ground;
            Row->SetBoolField(TEXT("on_ground"), PC->HUDGround(Ground));
            const auto Living = PC->GuestOwnUnits();
            Row->SetNumberField(TEXT("first_living"), Living.IsEmpty() ? 0. : double(Living[0]));
            Row->SetBoolField(TEXT("own_selected"),std::find(PC->HUDSelection().selected().begin(),PC->HUDSelection().selected().end(),uint64(PC->GuestOwnEntity()))!=PC->HUDSelection().selected().end());
            D.Report->SetObjectField(TEXT("gesture_")+Rest,Row);
        }
        Step(D, Line, Result);return;
    }
    if(Cmd==TEXT("departurereport"))
    {
        if(auto* Session=UEICoopSessionSubsystem::Get(Instance))Session->DepartureFields(*D.Report);
        Step(D,Line,Result);return;
    }
	if (Cmd == TEXT("keydown") || Cmd == TEXT("keyup"))
	{
		SlateKeyEvent(FKey(*Rest), Cmd == TEXT("keydown"));
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("camerawheel"))
	{
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		if (!Local) Result = TEXT("field controller unavailable");
		else Local->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseWheelAxis, IE_Axis, FCString::Atof(*Rest), 1));
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("mouselook"))
	{
		// "mouselook DX [DY]": the mouse's motion as the player's (a direct view turns its look with it).
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		FString X, Y;
		if (!Rest.Split(TEXT(" "), &X, &Y)) X = Rest;
		if (!Local) Result = TEXT("field controller unavailable");
		else
		{
			Local->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseX, IE_Axis, FCString::Atof(*X), 1));
			if (!Y.IsEmpty()) Local->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseY, IE_Axis, FCString::Atof(*Y), 1));
		}
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("viewreport"))
	{
		// "viewreport TAG" (CL-554): this seat's view now: its camera's yaw, its direct view and whether its world is paused.
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		const auto* Host = Cast<AEIPlayerController>(Local);
		const auto* Guest = Cast<AEICoopPlayerController>(Local);
		D.Report->SetNumberField(Rest + TEXT("_yaw"), Local && Local->PlayerCameraManager ? Local->PlayerCameraManager->GetCameraRotation().Yaw : -999.0);
		D.Report->SetNumberField(Rest + TEXT("_view"), Host ? Host->DirectViewMode() : Guest ? Guest->GuestDirectMode() : -1);
		if (Local) RecordProjection(*Local, *D.Report, Rest);
		D.Report->SetBoolField(Rest + TEXT("_paused"), World && World->IsPaused());
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("aimreport"))
	{
		// "aimreport TAG" (CL-555): this seat's aimed-strike wheel now, its selection and what its opening asks.
		auto* Field = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World));
		const auto* Host = Cast<AEIPlayerController>(Field);
		const auto* Guest = Cast<AEICoopPlayerController>(Field);
		D.Report->SetBoolField(Rest + TEXT("_wheel"), Field && Field->FieldAimWheelUp());
		D.Report->SetNumberField(Rest + TEXT("_opens"), Field ? Field->AimWheelOpens : -1);
		D.Report->SetBoolField(Rest + TEXT("_centred"), Field && Field->FieldAimWheelUp() && Field->bAimWheelDirect);
		D.Report->SetNumberField(Rest + TEXT("_aim"), Field ? Field->FieldHeldAim() : -1);
		D.Report->SetNumberField(Rest + TEXT("_selected"), Host ? Host->Selection().Num() : Guest ? int32(Guest->HUDSelection().selected().size()) : -1);
		D.Report->SetBoolField(Rest + TEXT("_leader"), Field && Field->FieldDirectLeader() != 0);
		D.Report->SetBoolField(Rest + TEXT("_may_open"), Field && Field->FieldAimWheelMayOpen());
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("levertipreport"))
	{
		// "levertipreport TAG" (CL-361, Q-94): this seat's view and the units its lever tip asks about (the shared
		// FieldLeverActors): how many, and their best known skill.
		const auto* Field = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World));
		TArray<float> Skills;
		if (Field) Field->FieldLeverActors(Skills);
		D.Report->SetBoolField(Rest + TEXT("_direct_view"), Field && Field->FieldDirectView());
		D.Report->SetBoolField(Rest + TEXT("_leader"), Field && Field->FieldDirectLeader() != 0);
		D.Report->SetNumberField(Rest + TEXT("_actors"), Skills.Num());
		D.Report->SetNumberField(Rest + TEXT("_best"), Skills.IsEmpty() ? -1.0 : double(FMath::Max(Skills)));
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("shadowbudget"))
	{
		// "shadowbudget TAG" (CL-552): the point-light shadow budget's counters now (its lights traced, changes, scans).
		const AEIRayShadows* Shadows = AEIRayShadows::Find(World);
		D.Report->SetNumberField(Rest + TEXT("_traced"), Shadows ? Shadows->Traced() : -1);
		D.Report->SetNumberField(Rest + TEXT("_changes"), Shadows ? Shadows->Changes : -1);
		D.Report->SetNumberField(Rest + TEXT("_selections"), Shadows ? Shadows->Selections : -1);
		D.Report->SetNumberField(Rest + TEXT("_candidates"), Shadows ? Shadows->Candidates : -1);
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("viewpose"))
	{
		// Reproduce a field view on either seat: EI x, y, yaw, distance in cm and tilt.
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		auto* Camera = Local ? Cast<AEICameraPawn>(Local->GetViewTarget()) : nullptr;
		const auto* Map = AEIMapActor::Find(World);
		TArray<FString> Args;
		Rest.ParseIntoArrayWS(Args);
		if (!Camera || !Map || Args.Num() != 5 || Args.ContainsByPredicate([](const FString& S) { return !S.IsNumeric(); }))
			Result = TEXT("expected a tactical camera and five coordinates");
		else
		{
			const float X = FCString::Atof(*Args[0]), Y = FCString::Atof(*Args[1]);
			const FVector At(X * 100.f, -Y * 100.f, Map->HeightAtEI(X, Y) * 100.f);
			Camera->Follow(nullptr);
			Camera->SetPose(At, FCString::Atof(*Args[2]), FCString::Atof(*Args[3]), FCString::Atof(*Args[4]));
			Camera->Focus(At);
		}
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("questcamera"))
	{
		if (Rest == TEXT("start") && !QuestCameraHandle.IsValid())
		{
			QuestCameraFrames.Reset();
			const TWeakObjectPtr<UGameInstance> Owner(Instance);
			QuestCameraHandle = UGameViewportClient::OnViewportRendered().AddLambda([Owner](FViewport* Viewport)
			{
				const auto* Game = Owner.Get();
				const auto* Client = Game ? Game->GetGameViewportClient() : nullptr;
				if (!Client || Client->Viewport != Viewport) return;
				UWorld* SampleWorld = Game->GetWorld();
				auto* LocalPC = SampleWorld ? Game->GetFirstLocalPlayerController(SampleWorld) : nullptr;
				const auto* Camera = LocalPC ? Cast<AEICameraPawn>(LocalPC->GetViewTarget()) : nullptr;
				if (!Camera) return;
				const auto* HostMode = PlayMode(SampleWorld);
				const auto* Guest = Cast<AEICoopSessionPlayerController>(LocalPC);
				const auto ObjectivesScreen = HostMode ? HostMode->Objectives : Guest ? Guest->GuestObjectives() : nullptr;
				FVector Eye;
				FRotator Rotation;
				LocalPC->GetPlayerViewPoint(Eye, Rotation);
				auto Frame = MakeShared<FJsonObject>();
				Frame->SetNumberField(TEXT("time"), FPlatformTime::Seconds());
				Frame->SetNumberField(TEXT("height"), Eye.Z);
				Frame->SetNumberField(TEXT("pitch"), Rotation.Pitch);
				Frame->SetBoolField(TEXT("attached"), Camera->HasDirectSubject());
				Frame->SetBoolField(TEXT("open"), ObjectivesScreen.IsValid() && ObjectivesScreen->IsUp());
				QuestCameraFrames.Add(MakeShared<FJsonValueObject>(Frame));
			});
		}
		else if (Rest == TEXT("stop") && QuestCameraHandle.IsValid())
		{
			UGameViewportClient::OnViewportRendered().Remove(QuestCameraHandle);
			QuestCameraHandle.Reset();
			D.Report->SetArrayField(TEXT("quest_camera_frames"), MoveTemp(QuestCameraFrames));
		}
		else Result = TEXT("invalid quest camera command");
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("camerareport"))
	{
		const auto* Local = Instance->GetFirstLocalPlayerController(World);
		const auto* Camera = Local ? Cast<AEICameraPawn>(Local->GetViewTarget()) : nullptr;
		if (!Camera) Result = TEXT("tactical camera unavailable");
		else
		{
			D.Report->SetNumberField(Rest + TEXT("_yaw"), Camera->ViewYaw());
			D.Report->SetNumberField(Rest + TEXT("_distance"), Camera->GetCameraDistance());
			FVector Eye;
			FRotator View;
			Local->GetPlayerViewPoint(Eye, View);
			D.Report->SetNumberField(Rest + TEXT("_pitch"), View.Pitch);
		}
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("crowdprobe"))
	{
		// "crowdprobe start", then "crowdprobe stop NAME": every drawn unit a frame (EICoopCrowdProbe), as crowd_NAME.
		FString Verb, Name;
		if (!Rest.Split(TEXT(" "), &Verb, &Name)) Verb = Rest;
		const UWorld* PaceWorld = Fe->GetGameInstance() ? Fe->GetGameInstance()->GetWorld() : nullptr;
		if (Verb == TEXT("start")) { D.Crowd.Start(); D.Crowd.PaceAtStart = FEICoopCrowdProbe::PaceNow(PaceWorld); }
		else if (Verb == TEXT("stop") && D.Crowd.bActive)
		{
			D.Crowd.bActive = false;
			const TSharedRef<FJsonObject> Summary = D.Crowd.Summary();
			FEICoopCrowdProbe::PaceFields(*Summary, D.Crowd.PaceAtStart, FEICoopCrowdProbe::PaceNow(PaceWorld));
			D.Report->SetObjectField(TEXT("crowd_") + Name, Summary);
		}
		else Result = TEXT("bad crowdprobe");
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("battle"))
	{
		// "battle N": the host clones N of the zone's hostile units round the heroes (half round each) and sends
		// them in, a large fight for the network checks. Heroes keep standing with "god 1".
		auto* Play = World->GetAuthGameMode<AEIPlayGameMode>();
		auto* Session = UEICoopSessionSubsystem::Get(World);
		AEIUnit* Main = Play ? AEIPlayGameMode::MainHero(Play) : nullptr;
		const auto* MainAI = Main ? Cast<AEIUnitAI>(Main->GetController()) : nullptr;
		TArray<AEIUnit*> Heroes = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		if (Main) Heroes.Insert(Main, 0);
		TArray<FEIUnitSpawn> Templates;
		if (Play && MainAI)
			for (AEIUnit* U : Play->Units)
				if (U && !U->bPlayerUnit && U->IsAlive() && MainAI->IsHostile(U) && !U->SpawnRecord.Prototype.IsEmpty()) Templates.Add(U->SpawnRecord);
		const int32 Count = FCString::Atoi(*Rest);
		if (!Play || !Play->Map || Heroes.IsEmpty() || Templates.IsEmpty() || Count <= 0) Result = TEXT("no heroes or hostile templates");
		else
		{
			int32 Spawned = 0;
			for (int32 I = 0; I < Count; ++I)
			{
				AEIUnit* Hero = Heroes[I % Heroes.Num()];
				FEIUnitSpawn Spawn = Templates[I % Templates.Num()];
				Spawn.Nid = 0;
				const float Angle = 2.f * PI * float(I) / float(FMath::Max(1, Count / Heroes.Num())) + 0.37f * float(I % Heroes.Num());
				const float Radius = 1400.f + 500.f * float((I / Heroes.Num()) % 3);
				FVector At = Hero->GetActorLocation() + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.f) * Radius;
				At.Z = Play->Map->HeightAtEI(At.X / 100., -At.Y / 100.) * 100.;
				Spawn.Location = At;
				AEIUnit* Made = AEIPlayGameMode::SpawnUnitIn(World, Spawn, false);
				if (!Made) continue;
				Play->Units.Add(Made);  // as AEIPlayGameMode::SpawnUnit: the zone's units, sent to the guests
				++Spawned;
				if (auto* AI = Cast<AEIUnitAI>(Made->GetController())) AI->OrderAttack(Hero, -1, true);
			}
			Record(D, TEXT("battle_spawned"), Spawned);
			Record(D, TEXT("battle_templates"), Templates.Num());
		}
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("camerafocus"))
	{
		// The tactical camera's ground distance to this seat's first selected unit (select keys, both seats).
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		const auto* Camera = Local ? Cast<AEICameraPawn>(Local->GetViewTarget()) : nullptr;
		const AActor* Chosen = nullptr;
		if (auto* Guest = Cast<AEICoopSessionPlayerController>(Local))
		{
			const auto& Selected = Guest->HUDSelection().selected();
			if (!Selected.empty()) Chosen = Guest->HUDSubject(int64(Selected[0]));
		}
		else if (auto* Field = Cast<AEIPlayerController>(Local))
		{
			if (!Field->Selection().IsEmpty()) Chosen = Field->Selection()[0].Get();
		}
		if (!Camera || !Chosen) Result = TEXT("camera or selection unavailable");
		else
		{
			D.Report->SetNumberField(Rest + TEXT("_offset"), FVector::Dist2D(Camera->GetActorLocation(), Chosen->GetActorLocation()));
			D.Report->SetBoolField(Rest + TEXT("_window_focused"), FApp::HasFocus());
		}
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("clipwatch"))
	{
		if (Rest == TEXT("start"))
		{
			D.ShownClips.Reset();
			D.ActionClips.Reset();
			D.HitStart.Reset();
			D.HitFrames = 0;
			D.HitTravel = 0;
			D.StrikeGaits.Reset();
			D.StrikePoseSamples = 0;
			D.StrikeLegDelta = D.StrikeChestError = 0;
			if (PC) D.ClipSubject = PC->HUDSubject(PC->GuestOwnEntity());
			else if (auto* Session = UEICoopSessionSubsystem::Get(World))
			{
				const auto Heroes = Session->GuestHeroes();
				D.ClipSubject = Heroes.IsEmpty() ? nullptr : Heroes[0];
			}
			if (!D.ClipSubject.IsValid()) Result = TEXT("guest hero unavailable");
		}
		else
		{
			for (const auto& Pair : {TPair<FString, const TSet<FString>*>(TEXT("shown"), &D.ShownClips),
				TPair<FString, const TSet<FString>*>(TEXT("action"), &D.ActionClips),
				TPair<FString, const TSet<FString>*>(TEXT("strike_gaits"), &D.StrikeGaits)})
			{
				TArray<TSharedPtr<FJsonValue>> Clips;
				for (const FString& Clip : *Pair.Value) Clips.Add(MakeShared<FJsonValueString>(Clip));
				D.Report->SetArrayField(Rest + TEXT("_") + Pair.Key, Clips);
			}
			D.Report->SetNumberField(Rest + TEXT("_strike_pose_samples"), D.StrikePoseSamples);
			D.Report->SetNumberField(Rest + TEXT("_hit_frames"), D.HitFrames);
			D.Report->SetNumberField(Rest + TEXT("_hit_travel_cm"), D.HitTravel);
			D.Report->SetNumberField(Rest + TEXT("_strike_leg_delta"), D.StrikeLegDelta);
			D.Report->SetNumberField(Rest + TEXT("_strike_chest_error"), D.StrikeChestError);
			D.ClipSubject.Reset();
		}
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("hudwatch"))
	{
		// "hudwatch start", then "hudwatch stop NAME": every guest frame between them, as hud_NAME.
		FString Verb, Name;
		if (!Rest.Split(TEXT(" "), &Verb, &Name)) Verb = Rest;
		auto* Guest = PC;
		if (!Guest) Result = TEXT("no guest");
		else if (Verb == TEXT("start"))
		{
			D.Hud = {};D.Hud.bActive = true;D.Hud.Baselines = Guest->BaselinesInstalled();D.Hud.Reused = Guest->HeldReplicasReused;
			D.Hud.Hero = Guest->PresentationActor(Guest->GuestOwnEntity());
			D.Hud.Corpse = PickEntity(D, Fe, TEXT("corpse"), Guest);
		}
		else if (Verb == TEXT("stop") && D.Hud.bActive)
		{
			D.Hud.bActive = false;
			const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
			J->SetNumberField(TEXT("frames"), D.Hud.Frames);
			J->SetNumberField(TEXT("blank_frames"), D.Hud.Blank);
			J->SetNumberField(TEXT("selected_frames"), D.Hud.Selected);
			J->SetNumberField(TEXT("ready_frames"), D.Hud.Ready);
			J->SetBoolField(TEXT("corpse_removed"), D.Hud.Corpse != 0 && !Guest->HUDSubject(D.Hud.Corpse));
			J->SetNumberField(TEXT("baselines"), double(Guest->BaselinesInstalled() - D.Hud.Baselines));
			J->SetNumberField(TEXT("reused"), double(Guest->HeldReplicasReused - D.Hud.Reused));
			J->SetBoolField(TEXT("hero_kept"), D.Hud.bHeroKept && D.Hud.Hero == Guest->PresentationActor(Guest->GuestOwnEntity()));
			D.Report->SetObjectField(TEXT("hud_") + Name, J);
		}
		else Result = TEXT("bad hudwatch");
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("motionprobe"))
	{
		// "motionprobe start", then "motionprobe stop NAME": the guest's own hero and
		// camera a frame, written as motion_NAME.
		FString Verb, Name;
		if (!Rest.Split(TEXT(" "), &Verb, &Name)) Verb = Rest;
		if (Verb == TEXT("start")) D.Motion.Start();
		else if (Verb == TEXT("stop") && D.Motion.bActive)
		{
			D.Motion.bActive = false;
			D.Report->SetObjectField(TEXT("motion_") + Name, D.Motion.Summary());
		}
		else Result = TEXT("bad motionprobe");
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("talkcursor") && Mode)
	{
		auto* Talk = UEIBriefingSubsystem::Get(World);
		const auto* Local = Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World));
		if (!Talk || !Local) Result = TEXT("no dialogue or controller");
		else if (Rest == TEXT("open"))
		{
			const auto* Unit = Mode->Units.FindByPredicate([&](const AEIUnit* Candidate)
			{
				return Candidate && Candidate->MobName == TEXT("elder") && !Talk->Topics(Candidate).IsEmpty();
			});
			if (!Unit || !Talk->Interact(*Unit)) Result = TEXT("no elder topics");
		}
		else if (Rest == TEXT("goodbye"))
		{
			const auto Panel = Talk->Box();
			const int32 Row = Panel ? Panel->TopicRows.Num() - 1 - Panel->TopicTop : INDEX_NONE;
			if (!Panel || Panel->Mode != SEIDialogBox::EMode::Topics || Row < 0 || Row >= ei::talk::TopicRows)
				Result = TEXT("no visible Goodbye row");
			else
			{
				const FVector2D Size = ViewportSize(Instance);
				const auto Frame = ei::talk::fitFrame(float(Size.X), float(Size.Y));
				const auto Rect = ei::talk::topicRow(Row);
				SlateClick(Instance, FVector2D(Frame.x(Rect.x + Rect.w / 2), Frame.y(Rect.y + Rect.h / 2)));
			}
		}
		else
		{
			D.Report->SetBoolField(Rest + TEXT("_cursor"), Local->bShowMouseCursor);
			D.Report->SetBoolField(Rest + TEXT("_aim"), Local->DirectAiming());
			D.Report->SetBoolField(Rest + TEXT("_attached"), Local->HasDirectView());
			D.Report->SetBoolField(Rest + TEXT("_dialogue"), Talk->IsActive());
			Record(D, Rest + TEXT("_view"), Local->DirectViewMode());
		}
		Step(D, Line, Result);
		return;
	}
	if (Cmd == TEXT("capacity"))
	{
		if (!Fe->MenuSession()) Fe->MaxPlayers = FMath::Clamp(FCString::Atoi(*Rest), 2, ei::netmenu::MaxPlayers);
		else Result = TEXT("session already started");
		Step(D, Line, Result);
		return;
	}
	if (!RunMenuInputCommands(D, Fe, Line, Instance, World, Screen, Overlay, Cmd, Rest, PC, Mode, Result)
		&& !RunReportOrderCommands(D, Fe, Line, Instance, World, Screen, Overlay, Cmd, Rest, PC, Mode, Result)
		&& !RunPanelSpellCommands(D, Fe, Line, Instance, World, Screen, Overlay, Cmd, Rest, PC, Mode, Result)
		&& !RunCampHostCommands(D, Fe, Line, Instance, World, Screen, Overlay, Cmd, Rest, PC, Mode, Result)
		&& !RunUnitTalkMapCommands(D, Fe, Line, Instance, World, Screen, Overlay, Cmd, Rest, PC, Mode, Result)
		&& !RunBeltHudSessionCommands(D, Fe, Line, Instance, World, Screen, Overlay, Cmd, Rest, PC, Mode, Result)
		&& !RunCombatFeedbackCommand(D, Instance, World, PC, Mode, Cmd, Rest, Result)
		&& !RunCorpsePoolCommand(D, World, PC, Mode, Cmd, Rest, Result)
		&& !RunLoadingCoverCommand(D, Instance, World, PC, Mode, Cmd, Rest, Result)
		&& !EINetDriver::Do(Fe, Cmd, Rest, *D.Report, Result))
	{
		// AUD-beda25c: a word some handler knows that did not apply here (a guest-only command in the host's script)
		// says so; a word no handler knows (a typo, a removed command) is a script error and ends the run FAIL at once
		// instead of passing as a recorded step.
		static const TSet<FString> Known{
#include "EICoopMenuDriverWords.inl"
		};
		if (!Known.Contains(Cmd))
		{
			Step(D, Line, TEXT("unknown"));
			Finish(D, TEXT("FAIL: unknown action: ") + Line);
			FPlatformMisc::RequestExit(false);
			return;
		}
		Result = TEXT("not on this seat");
	}
	Step(D, Line, Result);
}
void CaptureLiveElectricalCue(FCoopMenuDriverState& D, UGameInstance& Instance)
{
	auto& Sample = D.CombatFeedback;
	if (!Sample.bRecording || Sample.Electrical == 0 || Sample.bElectricalCaptured
		|| FScreenshotRequest::IsScreenshotRequested())
	{
		return;
	}
	UWorld* World = Instance.GetWorld();
	if (!World) return;
	const USceneComponent* Carrier = nullptr;
	if (const auto* Unit = Sample.HostSubject.Get(); Unit && !Unit->IsHidden())
	{
		Carrier = Unit->GetCapsuleComponent();
	}
	else if (auto* Guest = GuestPC(&Instance, World))
	{
		const auto* Replica = Cast<AEICoopReplica>(Guest->HUDSubject(Sample.Entity));
		if (Replica && !Replica->IsHidden()) Carrier = Replica->GetRootComponent();
	}
	if (!Carrier) return;

	for (TActorIterator<AEIParticles> It(World); It; ++It)
	{
		// Nine sparks appear first. The tenth sprite is the one-tick central flash.
		const int32 Live = It->AttachedVisibleParticles(0x2043, Carrier);
		if (Live != 10) continue;
		const FString Directory = FPaths::GetPath(FPaths::ConvertRelativePathToFull(D.ReportPath));
		const FString Path = Directory / TEXT("electrical-live.png");
		FScreenshotRequest::RequestScreenshot(Path, false, false);
		D.Report->SetNumberField(TEXT("feedback_electrical_live_particles"), Live);
		D.Report->SetStringField(TEXT("feedback_electrical_capture"), Path);
		Sample.bElectricalCaptured = true;
		return;
	}
}
}  // namespace EICoopMenuDriver

namespace EICoopMenuDriver
{
bool Enabled() {return GDriver.IsValid();}
bool BeginCombatGlyphs(const AActor* Subject)
{
	if (!GDriver || !GDriver->CombatFeedback.bRecording || !Subject) return false;
	auto& Sample = GDriver->CombatFeedback;
	if (const auto* Replica = Cast<AEICoopReplica>(Subject))
	{
		if (Replica->Entity != Sample.Entity) return false;
	}
	else if (Sample.HostSubject.Get() != Subject)
	{
		return false;
	}
	// A viewport can repaint in the same frame. Record one complete pass,
	// without deduplicating distinct contacts that have identical glyphs.
	Sample.DrawFrame = GFrameCounter;
	Sample.Glyphs.Reset();
	Sample.GlyphBounds.Reset();
	return true;
}

void PaintedHeroTag(APlayerController* Controller, const FString& Name, FVector2D BottomCenter, float Lift)
{
	if (!GDriver || GDriver->WatchedTagPose.IsEmpty() || Name != TEXT("Guest")) return;
	UWorld* World = Controller->GetWorld();
	AActor* Body = nullptr;
	if (Cast<AEICoopSessionPlayerController>(Controller)) Body = OwnHero(World->GetGameInstance(), World);
	else if (const auto* Session = UEICoopSessionSubsystem::Get(World))
	{
		const auto Guests = Session->GuestHeroes();
		if (!Guests.IsEmpty()) Body = Guests[0];
	}
	const auto* Figure = Body ? Body->FindComponentByClass<UEIFigureComponent>() : nullptr;
	FBox Head(ForceInit);
	bool HasHead = false;
	float Height = 0;
	if (!Figure || !Figure->RenderedHeadBounds(Head, HasHead, Height) || !HasHead || !Head.IsValid) return;
	FVector Top = Head.GetCenter();
	Top.Z = Head.Max.Z;
	FVector2D Screen;
	if (!Controller->ProjectWorldLocationToScreen(Top, Screen, true)) return;
	auto Row = MakeShared<FJsonObject>();
	Row->SetNumberField(TEXT("head_z"), Top.Z);
	Row->SetNumberField(TEXT("head_x_px"), Screen.X);
	Row->SetNumberField(TEXT("head_y_px"), Screen.Y);
	Row->SetNumberField(TEXT("label_center_x_px"), BottomCenter.X);
	Row->SetNumberField(TEXT("label_bottom_px"), BottomCenter.Y);
	Row->SetNumberField(TEXT("lift_px"), Lift);
	GDriver->Report->SetObjectField(TEXT("tag_") + GDriver->WatchedTagPose, Row);
	GDriver->WatchedTagPose.Reset();
}

void CombatGlyph(int32 Number, uint8 Flags, const ei::hud::Rect& Bounds)
{
	auto& Sample = GDriver->CombatFeedback;
	// The electrical bit has its own particle, and is not a glyph label.
	Sample.Glyphs.Emplace(Number, uint8(Flags & 0x0b));
	Sample.GlyphBounds.Add(Bounds);
	double& First = (Flags & 8) ? Sample.FirstXpAt : Sample.FirstHitAt;
	if (First == 0.0) First = FPlatformTime::Seconds();
}

void EndCombatGlyphs(const AActor* Subject)
{
	auto& D = *GDriver;
	auto& Sample = D.CombatFeedback;
	if (Sample.Glyphs.Num() > Sample.PeakGlyphs.Num())
	{
		Sample.PeakGlyphs = Sample.Glyphs;
		Sample.PeakBounds = Sample.GlyphBounds;
	}
	if (Sample.Glyphs.Num() == 5 && Cast<AEICoopReplica>(Subject) && !Sample.bNumbersCaptured
		&& !FScreenshotRequest::IsScreenshotRequested())
	{
		const FString Path = D.ShotBase + TEXT("-hit-feedback.png");
		FScreenshotRequest::RequestScreenshot(Path, false, false);
		D.Report->SetStringField(TEXT("feedback_numbers_capture"), Path);
		Sample.bNumbersCaptured = true;
	}
}

void CombatParticle(int32 Type)
{
	if (!GDriver || !GDriver->CombatFeedback.bRecording) return;
	auto& Sample = GDriver->CombatFeedback;
	if (Type == 0x2043) ++Sample.Electrical;
	if (Type == 0x200f || (Type >= 0x2031 && Type <= 0x2033)) ++Sample.Blood;
}
bool HoldInitialInputCover()
{
	static const bool bHold = FParse::Param(FCommandLine::Get(), TEXT("EITestHoldInputCover"));
	return bHold && (!GDriver || !GDriver->bReleaseInputCover);
}
bool HoldGameplayAck(int64 Epoch, int64 Baseline, TFunction<void()> Send)
{
	if (!GDriver) return false;
	auto& D = *GDriver;
	const FString& Mode = D.CoverAckMode;
	if (Mode == TEXT("initial") || (Mode == TEXT("refresh") && Epoch == D.CoverEpoch && Baseline != D.CoverBaseline)
		|| (Mode == TEXT("world") && Epoch > D.CoverEpoch)
		|| (D.CoverAck && Epoch == D.CoverEpoch && Baseline >= D.CoverBaseline))
	{
		D.CoverEpoch = Epoch;
		D.CoverBaseline = Baseline;
		D.CoverAck = MoveTemp(Send);
		return true;
	}
	return false;
}
bool HoldWeaponOrder(const FEICoopGuestOrder& Order)
{
	if (!GDriver || !GDriver->bHoldWeaponOrder || Order.Kind != uint8(ei::coopguest::Order::Weapon)) return false;
	GDriver->bHoldWeaponOrder = false;
	GDriver->HeldWeaponOrder = Order;
	return true;
}
void Begin(UEICoopFrontend*) {}
void Chat(const FString& Name, const FString& Text)
{
	if (!GDriver.IsValid()) return;
	GDriver->Chats.Add(MakeShared<FJsonValueString>(Name + TEXT(": ") + Text));
	Write(*GDriver);
}
void Tick(UEICoopFrontend* Fe, float DeltaSeconds)
{
	if (!GDriver.IsValid())
	{
		FString Path;
		static bool bTried = false;
		if (bTried) return;
		bTried = true;
		if (!FParse::Value(FCommandLine::Get(), TEXT("EICoopMenuScript="), Path)) return;
		auto D = MakeShared<FCoopMenuDriverState>();
		if (!FFileHelper::LoadFileToStringArray(D->Lines, *Path)) return;
		FParse::Value(FCommandLine::Get(), TEXT("EICoopMenuReport="), D->ReportPath);
		D->ShotBase = FPaths::GetBaseFilename(D->ReportPath, false);
		GDriver = D;
	}
	FCoopMenuDriverState& D = *GDriver;
	if (D.bFinished || D.Next >= D.Lines.Num()) return;
	if (const auto* AI = D.AimTraceAI.Get())
	{
		const FVector Direction = AI->DirectAimDirection();
		if (!Direction.Equals(D.LastAimDirection, 0.0001))
		{
			const auto Look = Direction.Rotation();
			TArray<TSharedPtr<FJsonValue>> Row;
			for (double Value : {FPlatformTime::Seconds(), double(Look.Yaw), double(Look.Pitch)})
				Row.Add(MakeShared<FJsonValueNumber>(Value));
			D.AimTrace.Add(MakeShared<FJsonValueArray>(Row));
			D.LastAimDirection = Direction;
		}
	}
	if (AActor* Subject = D.ClipSubject.Get())
	{
		EIUnitView::Presentation View;
		if (EIUnitView::ReadPresentation(Subject, View) && View.Figure)
		{
			const FString Clip = View.Figure->CurrentClip();
			D.ShownClips.Add(Clip);
			// CL-223: measure the guest body only while this seat actually displays its hit clip.
			if (Clip.StartsWith(TEXT("uhit")))
			{
				const FVector At = Subject->GetActorLocation();
				if (!D.HitStart.IsSet()) D.HitStart = At;
				D.HitTravel = FMath::Max(D.HitTravel, FVector::Dist2D(At, D.HitStart.GetValue()));
				++D.HitFrames;
			}
			else D.HitStart.Reset();
			if (View.InActionClip()) D.ActionClips.Add(Clip);
			if (Clip.StartsWith(TEXT("uattack")) && View.Figure->ClipTime() > .15f)
			{
				FQuat Chest, Leg, AuthoredChest, AuthoredLeg;
				if (View.Figure->ShownPartRotation(TEXT("ll1"), Leg) && View.Figure->ShownPartRotation(TEXT("bd"), Chest)
					&& View.Figure->AuthoredPartRotation(TEXT("ll1"), AuthoredLeg) && View.Figure->AuthoredPartRotation(TEXT("bd"), AuthoredChest))
				{
					const auto Gait = View.Figure->CaptureDirectGait();
					if (!Gait.Clip.IsEmpty()) D.StrikeGaits.Add(Gait.Clip);
					++D.StrikePoseSamples;
					D.StrikeLegDelta = FMath::Max(D.StrikeLegDelta, Leg.AngularDistance(AuthoredLeg));
					D.StrikeChestError = FMath::Max(D.StrikeChestError, Chest.AngularDistance(AuthoredChest));
				}
			}
		}
	}
	if (auto* Instance = Fe->GetGameInstance()) CaptureLiveElectricalCue(D, *Instance);
	if (D.bFrameWatch)
	{
		const double Now = FPlatformTime::Seconds();
		D.FrameWatchLongest = FMath::Max(D.FrameWatchLongest, Now - D.FrameWatchLast);
		D.FrameWatchLast = Now;
		++D.FrameWatchFrames;
	}
	if (auto* Instance = Fe->GetGameInstance(); Instance && !D.Projectile.Stage.IsEmpty())
		if (auto* World = Instance->GetWorld()) ObserveProjectile(D.Projectile, *World, GuestPC(Instance, World));
	// The host's click waits for the camera it just moved to have drawn a frame.
	if (D.HostClickPending > 0 && --D.HostClickPending == 0)
	{
		UGameInstance* Instance = Fe->GetGameInstance();
		const APlayerController* HostPC = Instance->GetFirstLocalPlayerController(Instance->GetWorld());
		FVector2D Pixel;
		// A body: where its lying figure is drawn and the pointer takes it (BodyPixel), else its actor's point.
		const bool bBody = D.HostTarget.IsValid() && !D.HostTarget->IsAlive();
		if (bBody && BodyPixel(HostPC, D.HostTarget.Get(), Pixel)) SlateClick(Instance, Pixel);
		else if (bBody && HostPC->ProjectWorldLocationToScreen(D.HostTarget->GetActorLocation(), Pixel)) SlateClick(Instance, Pixel);
		else if (D.HostTarget.IsValid() && UnitPixel(HostPC, D.HostTarget.Get(), Pixel)) SlateClick(Instance, Pixel);
		else D.Report->SetBoolField(TEXT("host_click_offscreen"), true);
	}
	if (D.Hud.bActive)
		if (UGameInstance* Instance = Fe->GetGameInstance())
			if (UWorld* World = Instance->GetWorld())
				if (auto* Guest = GuestPC(Instance, World))
				{
					++D.Hud.Frames;
					if (Guest->HasGameplayBaseline()) ++D.Hud.Ready;
					if (!ei::coophud::valid(Guest->HUDContext())) ++D.Hud.Blank;
					if (!Guest->HUDSelection().selected().empty()) ++D.Hud.Selected;
					if (Guest->PresentationActor(Guest->GuestOwnEntity()) != D.Hud.Hero) D.Hud.bHeroKept = false;
				}
	if (D.Motion.bActive)
		if (UGameInstance* Instance = Fe->GetGameInstance())
			if (UWorld* World = Instance->GetWorld())
				if (const AActor* Hero = OwnHero(Instance, World))
				{
					// The frame's own clock, the one the figures move by; the host samples its hero too.
					const APlayerController* Local = Instance->GetFirstLocalPlayerController(World);
					const auto* Replica = Cast<AEICoopReplica>(Hero);
					const FVector Camera = Local && Local->PlayerCameraManager ? Local->PlayerCameraManager->GetCameraLocation() : FVector::ZeroVector;
					D.Motion.Add(FApp::GetCurrentTime(), Hero->GetActorLocation(), Camera, Replica ? Replica->MotionSerial() : 0,
						Replica ? Replica->PlaybackDelay() : 0, Replica ? Replica->PlaybackLag() : 0,
						Replica ? Replica->NewestPoseHost() : 0, Replica ? Replica->NewestPoseFeet() : FVector::ZeroVector);
				}
	if (D.Crowd.bActive)
		if (UGameInstance* Instance = Fe->GetGameInstance())
			if (UWorld* World = Instance->GetWorld())
			{
				// Every drawn unit on a guest (its presentation replicas); on the host every unit of the session,
				// drawn or not, so each of a guest's jumps can be checked against the host's own unit.
				TArray<FEICoopCrowdProbe::FUnit> Shown;
				const auto* Session = UEICoopSessionSubsystem::Get(World);
				for (TActorIterator<AEIUnit> It(World); It; ++It)
				{
					const int64 Entity = Session ? Session->EntityOf(*It) : 0;
					if (!It->IsHidden() || Entity) Shown.Add({*It, Entity});
				}
				for (TActorIterator<AEICoopReplica> It(World); It; ++It) if (!It->IsHidden()) Shown.Add({*It, It->Entity});
				D.Crowd.Add(FApp::GetCurrentTime(), FApp::GetDeltaTime(), Shown);
			}
	D.Age += DeltaSeconds;
	if (D.Age > 900) {Finish(D, TEXT("driver timeout"));FPlatformMisc::RequestExit(false);return;}
	// GH-307: taking the host's mods restarts the game (after downloads, at any line): the run ends with its record.
	if (EIMods::RestartRequested())
	{
		D.Report->SetBoolField(TEXT("host_mods_restart"), true);
		if (Fe) D.Report->SetStringField(TEXT("host_mods_status"), Fe->Status);
		Finish(D, TEXT("PASS"));
		return;
	}
	if (D.Wait > 0) {D.Wait -= DeltaSeconds;return;}
	const FString Line = D.Lines[D.Next].TrimStartAndEnd();
	if (Line.IsEmpty() || Line.StartsWith(TEXT("#"))) {++D.Next;return;}
	if (Line.StartsWith(TEXT("wait "))) {D.Wait = FCString::Atof(*Line.RightChop(5));++D.Next;Step(D, Line, TEXT("ok"));return;}
	if (Line.StartsWith(TEXT("until ")))
	{
		const FString Body = Line.RightChop(6);
		FString Secs, What;
		Body.Split(TEXT(" "), &Secs, &What);
		D.Limit += DeltaSeconds;
		if (Holds(D, Fe, What)) {Step(D, Line, FString::Printf(TEXT("after %.1f"), D.Limit));D.Limit = 0;++D.Next;return;}
		if (D.Limit > FCString::Atof(*Secs))
		{
			Step(D, Line, TEXT("TIMEOUT"));
			Finish(D, TEXT("FAIL: ") + Line);
			FPlatformMisc::RequestExit(false);
		}
		return;
	}
	++D.Next;
	Do(D, Fe, Line);
	D.Wait = 0.15f;  // A frame for the screen to draw its targets.
	Write(D);
}
}
