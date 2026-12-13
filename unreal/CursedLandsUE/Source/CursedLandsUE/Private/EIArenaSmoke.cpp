#include "EIPlayerController.h"
#include "EIWiki.h"
#include "EIGroundMarks.h"
#include "EIArenaState.h"
#include "EIArenaScreen.h"
#include "EIArenaSave.h"
#include "EIArenaText.h"
#include "EIFormats_arena_ui.h"
#include "EIAudioSubsystem.h"
#include "EIOptions.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIGridNav.h"
#include "EIUnrealConvert.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "Components/StaticMeshComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "EIPortraits.h"
#include "EIQuestBird.h"
#include "EIQuestLights.h"
#include "EILever.h"
#include "EISpells.h"
#include "EIParticles.h"
#include "EIFigureComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Engine/DamageEvents.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Input/HittestGrid.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "ShaderCompiler.h"
#include "Engine/PostProcessVolume.h"
#include "ShowFlags.h"
#include "HAL/IConsoleManager.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "EIMenuGameMode.h"
#include "Engine/GameInstance.h"
#include "Containers/Ticker.h"
#include "Misc/CoreDelegates.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/ObjectKey.h"

static void PlaceRetargetActor(const FEIArenaBoard& Board, AEIUnit& Unit, const ei::arena::Point& Point)
{
    const auto WorldPoint = ei::arena::boardWorld(Board.Player, Point);
    const double Z = Board.Map->HeightAtEI(WorldPoint.x, WorldPoint.y) * 100;
    Unit.SetActorLocation(FVector(WorldPoint.x * 100, -WorldPoint.y * 100,
        Z + Unit.GetSimpleCollisionHalfHeight() + 2), false, nullptr, ETeleportType::TeleportPhysics);
    Unit.SetLogicSpot(Unit.GetActorLocation());
    Unit.NoteLogicDrawn(Unit.GetActorLocation());
    if (auto* Grid = UEIGridNav::Get(&Unit)) Grid->SyncPlacedUnit(&Unit);
}

void ArenaStageMeleeRetarget(FEIArenaBoard& Board, AEIUnit& Fighter, AEIUnit& First, AEIUnit& Second)
{
    // A connected fight can already have submitted movement before staging.
    for (AEIUnit* Unit : {&Fighter, &First, &Second})
        if (auto* AI = Cast<AEIUnitAI>(Unit->GetController())) AI->ScriptStop();
    PlaceRetargetActor(Board, Fighter, {23, 32});
    PlaceRetargetActor(Board, First, {28, 32});
    PlaceRetargetActor(Board, Second, {39, 34});
    // Only the recruit moves and deals damage. The second wolf cannot close the gap for it.
    for (AEIUnit* Wolf : {&First, &Second})
    {
        Wolf->GetController()->SetActorTickEnabled(false);
        Wolf->HP = 1;
        Wolf->Stats.HealthRegen = 0;
    }
    Fighter.Stats.ToHit = 1000;
    Fighter.Stats.DamageMin = Fighter.Stats.DamageMax = 100;
}

namespace {
// The retiring mode is destroyed inside LoadMap. Its result may be captured
// there, but process exit must wait for the real destination world's lifetime
// and first drawn frame. All callbacks are weak; the bounded ticker owns us.
struct FEIArenaRetiredExit
{
    TWeakObjectPtr<UWorld> OldWorld,Destination;
    TObjectKey<UWorld> OldIdentity;
    TWeakObjectPtr<UGameInstance> GameInstance;
    TWeakObjectPtr<UGameViewportClient> Viewport;
    TSharedRef<FJsonObject> Report;
    FString Output;
    double Started=FPlatformTime::Seconds();
    uint64 RetireFrame=GFrameCounter,OldFinishedFrame=0,LoadedFrame=0,DrawnFrame=0,EndFrame=0;
    bool bOldFinished=false,bLoaded=false,bDrawn=false,bEndFrame=false,bDone=false;
    FDelegateHandle OldHandle,LoadHandle,DrawHandle,FrameHandle,ExitHandle;
    FTSTicker::FDelegateHandle TickHandle;
    FEIArenaRetiredExit(UWorld* Old,const FString& File,const TSharedRef<FJsonObject>& Json)
        :OldWorld(Old),OldIdentity(Old),GameInstance(Old->GetGameInstance()),Viewport(Old->GetGameViewport()),Report(Json),Output(File){}
    void RemoveBindings(){
        FWorldDelegates::OnPreWorldFinishDestroy.Remove(OldHandle);OldHandle.Reset();
        FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(LoadHandle);LoadHandle.Reset();
        if(auto View=Viewport.Get())View->OnDrawn().Remove(DrawHandle);DrawHandle.Reset();
        FCoreDelegates::OnEndFrame.Remove(FrameHandle);FrameHandle.Reset();
        FCoreDelegates::OnEnginePreExit.Remove(ExitHandle);ExitHandle.Reset();
    }
    ~FEIArenaRetiredExit(){RemoveBindings();}
    bool DestinationReady()const{
        auto World=Destination.Get();auto View=Viewport.Get();
        return bLoaded&&World&&View&&View->GetWorld()==World&&World->GetGameInstance()==GameInstance.Get()
            &&TObjectKey<UWorld>(World)!=OldIdentity&&World->HasBegunPlay()&&World->GetAuthGameMode<AEIMenuGameMode>();
    }
    void Write(bool Ready,const FString& Error){
        if(bDone)return;bDone=true;
        Report->SetBoolField(TEXT("retirement_exit_wait"),true);
        Report->SetBoolField(TEXT("retirement_exit_complete"),Ready);
        Report->SetBoolField(TEXT("retirement_old_world_finished"),bOldFinished);
        Report->SetBoolField(TEXT("retirement_postload"),bLoaded);
        Report->SetBoolField(TEXT("retirement_viewport_drawn"),bDrawn);
        Report->SetBoolField(TEXT("retirement_end_frame"),bEndFrame);
        Report->SetBoolField(TEXT("retirement_destination_begin_play"),DestinationReady());
        if(auto World=Destination.Get()){
            Report->SetBoolField(TEXT("retirement_distinct_world"),TObjectKey<UWorld>(World)!=OldIdentity);
            Report->SetStringField(TEXT("retirement_destination_mode"),World->GetAuthGameMode()?World->GetAuthGameMode()->GetClass()->GetPathName():FString());
            Report->SetStringField(TEXT("retirement_destination_world"),World->GetPathName());
        }
        Report->SetNumberField(TEXT("retirement_retire_frame"),double(RetireFrame));
        Report->SetNumberField(TEXT("retirement_old_finished_frame"),double(OldFinishedFrame));
        Report->SetNumberField(TEXT("retirement_loaded_frame"),double(LoadedFrame));
        Report->SetNumberField(TEXT("retirement_drawn_frame"),double(DrawnFrame));
        Report->SetNumberField(TEXT("retirement_end_frame_number"),double(EndFrame));
        Report->SetNumberField(TEXT("retirement_exit_frame"),double(GFrameCounter));
        if(!Ready){Report->SetBoolField(TEXT("complete"),false);FString Prior=Report->GetStringField(TEXT("error"));Report->SetStringField(TEXT("error"),Prior.IsEmpty()?Error:Prior+TEXT("; ")+Error);}
        FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        RemoveBindings();
    }
    bool Tick(){
        if(bOldFinished&&bDrawn&&bEndFrame&&DestinationReady()&&GFrameCounter>EndFrame){
            Write(true,FString());FPlatformMisc::RequestExit(false);return false;
        }
        if(FPlatformTime::Seconds()-Started>10){
            Write(false,TEXT("Arena retirement did not finish the real menu world and first frame"));FPlatformMisc::RequestExit(false);return false;
        }
        return true;
    }
    static void Start(UWorld* Old,const FString& File,const TSharedRef<FJsonObject>& Json){
        auto State=MakeShared<FEIArenaRetiredExit>(Old,File,Json);TWeakPtr<FEIArenaRetiredExit> Weak=State;
        State->OldHandle=FWorldDelegates::OnPreWorldFinishDestroy.AddLambda([Weak](UWorld* World){if(auto S=Weak.Pin())if(World==S->OldWorld.GetEvenIfUnreachable()){S->bOldFinished=true;S->OldFinishedFrame=GFrameCounter;}});
        State->LoadHandle=FCoreUObjectDelegates::PostLoadMapWithWorld.AddLambda([Weak](UWorld* World){if(auto S=Weak.Pin())if(World&&TObjectKey<UWorld>(World)!=S->OldIdentity&&World->GetGameInstance()==S->GameInstance.Get()&&World->GetGameViewport()==S->Viewport.Get()&&World->HasBegunPlay()&&World->GetAuthGameMode<AEIMenuGameMode>()){
            S->Destination=World;S->bLoaded=true;S->LoadedFrame=GFrameCounter;
        }});
        if(auto View=State->Viewport.Get())State->DrawHandle=View->OnDrawn().AddLambda([Weak]{if(auto S=Weak.Pin())if(!S->bDrawn&&S->DestinationReady()){S->bDrawn=true;S->DrawnFrame=GFrameCounter;}});
        State->FrameHandle=FCoreDelegates::OnEndFrame.AddLambda([Weak]{if(auto S=Weak.Pin())if(!S->bEndFrame&&S->bDrawn&&S->DestinationReady()&&GFrameCounter>=S->DrawnFrame){S->bEndFrame=true;S->EndFrame=GFrameCounter;}});
        State->ExitHandle=FCoreDelegates::OnEnginePreExit.AddLambda([Weak]{if(auto S=Weak.Pin()){S->Write(false,TEXT("Arena retirement exit was interrupted before the destination frame"));FTSTicker::GetCoreTicker().RemoveTicker(S->TickHandle);}});
        State->TickHandle=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float){return State->Tick();}));
    }
};
}

// Opt-in, world-owned fixture. UI actions below reach SButton through Slate's
// pointer route; seed editing reaches SEditableTextBox through key/char events.
// The round uses native actors, AI, damage and survivors. The later equipment
// preparation save is explicitly a validated fixture, never a duel result.
struct FEIArenaSmoke
{
    double Born=FPlatformTime::Seconds(),PhaseAt=Born;
    int32 Phase=0,Frames=0,Clicks=0,Keys=0,Uid=0,RecruitCount=0;
    bool NullMapContext=false,RenderDiagnostic=false,AORestoreProbe=false,EscapeProbe=false,EscapeComplete=false;
    int32 EscapeSelected=0,EscapePlayer=0,EscapeItem=0;
    bool WikiProbe=false,WikiComplete=false;FKey WikiKey;int32 WikiWatched=0,WikiSelected=0;
    TArray<FString> LandingChoices,LandingVisited;int32 LandingChoiceIndex=0;
    FEIArenaFxOwner FxOldOwner;int32 FxHazeBefore=0,FxImmediateHazes=-1;bool FxPreviewGeometry=false,FxPreviewRejected=false;int32 FxNewId=0;uint64 FxNewGeneration=0;bool FxSameMap=false,FxReplayOkay=false;
    bool FxResetProbe=false,FxResetComplete=false,FxResetViolation=false;bool FxMarksSplashed=false;int32 FxOwn[3]{},FxOther[3]{};int32 FxImmediateOwn=-1,FxImmediateOther=-1;
    bool FxFinishProbe=false,FxFinishComplete=false,FxFinishViolation=false;int32 FxFinishIds[2]{};
    FEIArenaFxOwner FxFinishOwner;double FxResolvedTime=0,FxPausedTime=0;int32 FxPausedTicks=-1;
    bool FxHazardProbe=false,FxHazardComplete=false,FxHazardViolation=false,FxHazardCaptureRejected=false,FxHazardReaddRejected=false;
    FEIArenaFxOwner HazardOwn,HazardForeign;TWeakObjectPtr<AEIUnit> HazardWisp;
    int32 HazardForeignId=0,HazardPausedTicks=0,HazardDeadlineTicks=0,HazardWinner=-2;
    double HazardStartSim=0,HazardResolvedSim=0,HazardPausedSim=0,HazardPausedForeignTime=0,HazardDamage=0;
    bool HazardIdentities(AEIArenaGameMode* M)const{
        auto S=M->State();auto A=S->Boards.find(0),B=S->Boards.find(1);auto W=HazardWisp.Get();FVector Point;
        return A!=S->Boards.end()&&B!=S->Boards.end()&&A->second&&B->second&&W&&W->IsAlive()&&M->BoardFor(W)==A->second.get()
            &&W->Figure&&W->Figure->Template().Equals(TEXT("unmowi"),ESearchCase::IgnoreCase)&&W->BonePoint(0,Point)
            &&HazardOwn.Matches(FEIArenaFxOwner(M->GetWorld(),A->second->Map.Get(),A->second->FxGeneration,0))
            &&HazardForeign.Matches(FEIArenaFxOwner(M->GetWorld(),B->second->Map.Get(),B->second->FxGeneration,1));
    }
    int32 HazardWillows(AEIArenaGameMode* M)const{
        int32 Count=0;for(const auto& Pair:M->State()->Boards)if(Pair.second)for(const auto& A:Pair.second->Actors)
            if(auto U=A->Unit.Get();U&&U->IsAlive()&&U->Figure&&U->Figure->Template().Equals(TEXT("unmowi"),ESearchCase::IgnoreCase))++Count;
        return Count;
    }
    bool FxHiddenProbe=false,FxHiddenComplete=false,FxHiddenViolation=false,HiddenVisibleQuery=false,HiddenVisibleAttach=false,HiddenQuery=false,HiddenAttach=false,HiddenNullRejected=false;
    TWeakObjectPtr<AEIUnit> HiddenUnit;FEIArenaFxOwner HiddenOwner;
    int32 HiddenVisibleId=0,HiddenCandidateId=0,HiddenBone=0,HiddenPausedTicks=0;
    double HiddenPausedSim=0;FVector HiddenVisiblePoint=FVector::ZeroVector,HiddenAfterPoint=FVector::ZeroVector,HiddenActorPoint=FVector::ZeroVector;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> HiddenParts;TArray<bool> HiddenMasks;
    FVector HiddenCentre,HiddenBody,HiddenBox;double HiddenHelperError=0;
    bool HiddenMaskControl=false,HiddenSeveredRejected=false,HiddenBodyRetained=false,HiddenNoThrow=false;
    bool HiddenDisplay(AEIUnit* U)const{return U&&(U->IsHidden()||!U->Figure||!U->Figure->IsVisible()||U->Figure->bHiddenInGame);}
    bool HiddenMasksMatch()const{
        if(HiddenParts.IsEmpty()||HiddenParts.Num()!=HiddenMasks.Num())return false;
        for(int32 I=0;I<HiddenParts.Num();++I)if(!HiddenParts[I].IsValid()||HiddenParts[I]->GetVisibleFlag()!=HiddenMasks[I])return false;
        return true;
    }
    bool HiddenDrawFlags(bool Hidden)const{
        if(HiddenParts.IsEmpty())return false;
        for(const auto& Part:HiddenParts)if(!Part.IsValid()||bool(Part->bHiddenInGame)!=Hidden)return false;
        return true;
    }
    bool HiddenHelpers(AEIUnit* U,FVector& Centre,FVector& Body,FVector& Box)const{
        float Radius=0;
        return U&&U->Figure&&U->Figure->FigureCentre(Centre)&&U->Figure->PartPoint(TEXT("bd"),Body,Radius)
            &&U->Figure->PartBoxPoint(TEXT("bd"),FVector(0,-1,1),Box);
    }
    bool HiddenMembership(AEIArenaGameMode* M)const{
        auto U=HiddenUnit.Get();auto I=M->State()->Boards.find(1);
        return U&&U->IsAlive()&&I!=M->State()->Boards.end()&&I->second&&M->BoardFor(U)==I->second.get()
            &&HiddenOwner.Matches(FEIArenaFxOwner(M->GetWorld(),I->second->Map.Get(),I->second->FxGeneration,1));
    }
    bool AOOriginalOverride=false;float AOOriginalIntensity=1;
    TOptional<FEngineShowFlags> DiagnosticFlags;
    TWeakObjectPtr<APostProcessVolume> DiagnosticPost;
    bool DiagnosticToneOverride=false;float DiagnosticTone=0;
    FString DiagnosticStep;
    TOptional<bool> DiagnosticIndirect;
    IConsoleVariable* DiagnosticScreenTraces=nullptr;
    void BeginRenderDiagnostic(AEIArenaGameMode* M){
        if(auto View=M->GetWorld()->GetGameViewport())DiagnosticFlags=View->EngineShowFlags;
        if(auto Surround=M->State()->Surround.Get())DiagnosticIndirect=Surround->AffectsIndirectLighting();
        DiagnosticScreenTraces=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.ScreenProbeGather.ScreenTraces"));
        for(TActorIterator<APostProcessVolume> It(M->GetWorld());It;++It)if(It->bUnbound){DiagnosticPost=*It;DiagnosticToneOverride=It->Settings.bOverride_ToneCurveAmount;DiagnosticTone=It->Settings.ToneCurveAmount;break;}
    }
    void RestoreRenderDiagnostic(AEIArenaGameMode* M){
        if(DiagnosticFlags.IsSet())if(auto View=M->GetWorld()->GetGameViewport())View->EngineShowFlags=DiagnosticFlags.GetValue();
        if(auto Post=DiagnosticPost.Get()){Post->Settings.bOverride_ToneCurveAmount=DiagnosticToneOverride;Post->Settings.ToneCurveAmount=DiagnosticTone;}
        if(DiagnosticIndirect.IsSet()&&M->State())if(auto Surround=M->State()->Surround.Get())Surround->SetAffectsIndirectLighting(DiagnosticIndirect.GetValue());
        if(DiagnosticScreenTraces)DiagnosticScreenTraces->Unset(ECVF_SetByTemp,FName(TEXT("EIArenaRenderDiagnostic")));
        DiagnosticStep.Reset();
    }
    bool Done=false,Layout=false,WorldPressed=false,FixtureValidated=false,CompleteOnRetire=false,AudioProbe=false;
    bool OnlineSelectionProbe=false,EquipmentReopenProbe=false,LandingLayoutProbe=false;
    bool RetargetProbe=false, EyeApproachProbe=false, DragonCastProbe=false, OpeningApproachProbe=false;
    bool bVoidRecorded=false;  // Q-49
    double OpeningWaitStart[2]{-1,-1}, OpeningMaxWait[2]{};
    FVector OpeningStart[2]{};
    int32 DragonStartTick=0, DragonHitFrame=0;
    FVector EyeTargetStart=FVector::ZeroVector;
    double EyeStartDistance=0, EyeCastDistance=-1, EyeTargetHP=0;
    TWeakObjectPtr<AEIUnit> RetargetFighter, RetargetFirst, RetargetSecond;
    FVector RetargetStart=FVector::ZeroVector, RetargetAfterKill=FVector::ZeroVector;
    double RetargetKillTime=0;
    bool RetargetAcquiredSecond=false;
    std::string EquipmentKind;
    int32 EquipmentItemUid=0;
    bool Retired=false,DatabaseRestored=false,CampaignUnchanged=false,ForeignDamageRejected=false,ForeignCastRejected=false;int32 RetiredTimers=-1;
    // CL-547: the single deployment walk's speed from the order to its arrival and the pace arena_formation_motion.gd
    // gives it (m/s).
    double WalkSpeed=0,WalkPacedSpeed=0;
    TArray<AEIUnit*> SeenCasters; // identity comparison only, never dereferenced after retirement
    float NativeDamage=0;int32 NativeWinner=-2,NativeAlive[2]{0,0};double PausedBoardTime=0;
    int32 SavedGold=0,SavedWave=0,SavedArmy=0,LockedFamily=-1,TrainingBefore=0;
    FString Error,LastInput;
    TArray<TSharedPtr<FJsonValue>> Stages;
    TSharedPtr<FJsonObject> PendingShotStage;
    TWeakObjectPtr<AEIArenaGameMode> PendingShotMode;
    FString PendingShotFile,PendingShotName;
    FDelegateHandle ShotProcessedHandle;
    void CancelPendingScreenshot(){
        if(ShotProcessedHandle.IsValid())FScreenshotRequest::OnScreenshotRequestProcessed().Remove(ShotProcessedHandle);
        ShotProcessedHandle.Reset();PendingShotStage.Reset();PendingShotMode.Reset();PendingShotFile.Reset();PendingShotName.Reset();
    }
    ~FEIArenaSmoke(){CancelPendingScreenshot();}
    void ScreenshotProcessed(){
        auto Stage=PendingShotStage;auto Mode=PendingShotMode.Get();const FString File=PendingShotFile,Name=PendingShotName;
        CancelPendingScreenshot();if(!Stage)return;
        // ProcessScreenShots broadcasts after TakeScreenshot's PrivateDrawWindows
        // and image save. Read only the UI commands from that actual last paint.
        if(!Mode||!Mode->State()||Mode->State()->bRetiring||!Mode->State()->Screen||Stage->GetStringField(TEXT("stage"))!=Name||Stage->GetStringField(TEXT("screenshot_path"))!=File||File!=FPaths::ChangeExtension(Mode->State()->SmokeFile,FString())+TEXT(".")+Name+TEXT(".png")||!IFileManager::Get().FileExists(*File)){
            Stage->SetStringField(TEXT("screenshot_capture_error"),TEXT("Screenshot stage/file/world identity mismatch"));return;
        }
        Mode->State()->Screen->Fields(*Stage);
        Stage->SetBoolField(TEXT("arena_paint_capture"),true);
        Stage->SetNumberField(TEXT("screenshot_processed_frame"),double(GFrameCounter));
    }
    void QueueScreenshot(AEIArenaGameMode* Mode,const TSharedPtr<FJsonObject>& Stage,const FString& File){
        Stage->SetBoolField(TEXT("arena_paint_capture"),false);Stage->SetStringField(TEXT("screenshot_path"),File);
        Stage->SetNumberField(TEXT("record_frame"),double(GFrameCounter));
        double PreviousPaint=0;Stage->TryGetNumberField(TEXT("arena_paint_frame"),PreviousPaint);Stage->SetNumberField(TEXT("arena_record_paint_frame"),PreviousPaint);
        if(PendingShotStage.IsValid()||FScreenshotRequest::IsScreenshotRequested()||IFileManager::Get().FileExists(*File)){
            Stage->SetStringField(TEXT("screenshot_capture_error"),TEXT("Overlapping or preexisting screenshot request"));return;
        }
        PendingShotMode=Mode;PendingShotStage=Stage;PendingShotFile=File;PendingShotName=Stage->GetStringField(TEXT("stage"));
        ShotProcessedHandle=FScreenshotRequest::OnScreenshotRequestProcessed().AddRaw(this,&FEIArenaSmoke::ScreenshotProcessed);
        FScreenshotRequest::RequestScreenshot(File,true,false);
    }
    void Next(int32 To){Phase=To;PhaseAt=FPlatformTime::Seconds();Frames=0;}
    double PhaseTime()const{return FPlatformTime::Seconds()-PhaseAt;}
    bool Ready(){return !PendingShotStage.IsValid()&&++Frames>=4&&PhaseTime()>=.2;}
    int32 ClickFrameKey=-1;
    uint64 ClickFrame=0;
    bool Click(AEIArenaGameMode* M,const FString& Key)
    {
        auto Screen=M->State()->Screen;
        // ArenaPveScreen has no row of deployed creatures: a creature is chosen on the
        // field, which case 502 tests through the world click. Here its action.
        if(Key.StartsWith(TEXT("unit/"))){M->Action(TEXT("select"),FCString::Atoi(*Key.Mid(5)));++Clicks;LastInput=Key;return true;}
        // Godot's Menu has neither Save nor New game: it autosaves, and a run ends to the landing page.
        if(Key==TEXT("menu/save")){M->Action(TEXT("save"));++Clicks;LastInput=Key;return true;}
        if(Key==TEXT("menu/new")){M->Action(TEXT("new"));++Clicks;LastInput=Key;return true;}
        // Pause and speed are shown only once preparation ends, and Godot's Pause is
        // disabled once the round has left "fight". The presentation tail still pauses.
        if(Key==TEXT("pause")||Key==TEXT("speed")){auto Shown=Screen->TestButton(Key);if(!Shown||(!Shown->IsEnabled()&&M->Run()&&M->Run()->stage!="fight")){M->Action(Key);++Clicks;LastInput=Key;return true;}}
        // Auto arrange and Undo live in the Menu.
        if((Key==TEXT("arrange")||Key==TEXT("undo"))&&!Screen->TestButton(Key)){if(!M->State()->bMenu)M->Action(TEXT("menu"));return false;}
        // Withdrawing is a click on an empty reserve slot.
        if(Key==TEXT("bench")){if(auto R=M->Run()){const auto Slots=R->reserveSlots();for(int32 I=0;I<int32(Slots.size());++I)if(Slots[I]==0)return Click(M,FString::Printf(TEXT("reserve/%d"),I));}return false;}
        // Characters and skins are option lists.
        if(Key.StartsWith(TEXT("commander/"))&&!Screen->TestButton(Key)){Click(M,TEXT("picker/commander"));return false;}
        if(Key.StartsWith(TEXT("skin/"))&&!Screen->TestButton(Key)){if(Screen->TestButton(TEXT("picker/cancel"))){Click(M,TEXT("picker/cancel"));return false;}Click(M,TEXT("picker/skin"));return false;}
        // A saved run asks first.
        if(Key==TEXT("begin")&&Screen->TestButton(TEXT("confirm/begin")))return Click(M,TEXT("confirm/begin"));
        Screen->RevealTestButton(Key);
        auto W=M->State()->Screen->TestButton(Key);
        if(!W||!W->IsEnabled()||W->GetCachedGeometry().GetLocalSize().IsNearlyZero())return false;
        auto& App=FSlateApplication::Get();
        const FVector2D Point=W->GetCachedGeometry().LocalToAbsolute(W->GetCachedGeometry().GetLocalSize()*.5);
        FWidgetPath OwnerPath;if(!App.GeneratePathToWidgetUnchecked(W.ToSharedRef(),OwnerPath))return false;
        // RenderOffscreen windows are deliberately not OS-visible. Use the
        // painted window hit-test grid, retaining clipping and occlusion.
        auto Bubble=OwnerPath.GetWindow()->GetHittestGrid().GetBubblePath(Point,0,false);FWidgetPath Path(MakeArrayView(Bubble));
        if(!Path.ContainsWidget(W.Get()))return false;
        TSet<FKey> Buttons;
        FPointerEvent Move(0,Point,Point,Buttons,EKeys::Invalid,0,FModifierKeysState());
        App.RoutePointerMoveEvent(Path,Move,true);Buttons.Add(EKeys::LeftMouseButton);
        FPointerEvent Down(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());
        const bool Handled=App.RoutePointerDownEvent(Path,Down).IsEventHandled();
        Buttons.Reset();FPointerEvent Up(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());
        const bool Released=App.RoutePointerUpEvent(Path,Up).IsEventHandled();
        if(Handled&&Released){if(Key==TEXT("begin")&&Screen->Modal==SEIArenaScreen::ModalConfirm)return false;++Clicks;LastInput=Key;return true;}return false;
    }
    bool Seed(AEIArenaGameMode* M,const FString& Text)
    {
        auto W=M->State()->Screen->TestButton(TEXT("seed"));if(!W){Click(M,TEXT("seedtoggle"));return false;}
        auto& App=FSlateApplication::Get();App.SetKeyboardFocus(W,EFocusCause::SetDirectly);
        const FModifierKeysState Ctrl(false,false,true,false,false,false,false,false,false);
        App.ProcessKeyDownEvent(FKeyEvent(EKeys::A,Ctrl,0,false,0,0));
        App.ProcessKeyUpEvent(FKeyEvent(EKeys::A,FModifierKeysState(),0,false,0,0));
        for(TCHAR C:Text){App.ProcessKeyCharEvent(FCharacterEvent(C,FModifierKeysState(),0,false));++Keys;}
        return M->State()->SeedText==Text;
    }
    void Record(AEIArenaGameMode* M,const TCHAR* Stage,bool Shot=false)
    {
        auto S=M->State();auto J=MakeShared<FJsonObject>();J->SetStringField(TEXT("stage"),Stage);
        if (DragonCastProbe && RetargetFighter.IsValid())
        {
            auto* Unit = RetargetFighter.Get();
            auto* Fx = AEIParticles::Find(M);
            FVector Mouth, Bone;
            J->SetStringField(TEXT("caster"), Unit->Prototype);
            J->SetBoolField(TEXT("fitted"), Unit->Figure && Unit->Figure->HasArenaFit());
            if (Unit->Figure && Unit->Figure->PartBoxPoint(TEXT("hd"), FVector(0, -.25, 1), Mouth)
                && Unit->BonePoint(0, Bone) && Fx)
            {
                J->SetNumberField(TEXT("mouth_from_body_cm"), FVector::Dist(Mouth, Bone));
                for (const auto Type : {0x2027, 0x2000})
                {
                    ei::Vec3 Point;
                    if (Fx->LastOrderMarkAt(Type, Point))
                        J->SetNumberField(Type == 0x2027 ? TEXT("charge_from_mouth_cm") : TEXT("release_from_mouth_cm"),
                            FVector::Dist(EIUnreal::ToUnreal(Point), Mouth));
                }
                int32 Count = 0;
                Fx->ForEachOrderMarkParticle(0x2027, [&Count](const ei::Vec3&) { ++Count; });
                J->SetNumberField(TEXT("charge_particles"), Count);
            }
        }
        if (EyeApproachProbe && RetargetFighter.IsValid() && RetargetFirst.IsValid())
        {
            const AEIUnit& Eye = *RetargetFighter.Get();
            const AEIUnit& Target = *RetargetFirst.Get();
            const auto* AI = Cast<AEIUnitAI>(Eye.GetController());
            J->SetStringField(TEXT("eye_prototype"), Eye.Prototype);
            J->SetNumberField(TEXT("eye_range_cm"), Eye.Stats.Range);
            J->SetNumberField(TEXT("eye_start_cm"), EyeStartDistance);
            J->SetNumberField(TEXT("eye_cast_cm"), EyeCastDistance);
            J->SetNumberField(TEXT("eye_target_travel_cm"), FVector::Dist2D(Target.LogicLocation(), EyeTargetStart));
            J->SetNumberField(TEXT("eye_damage"), EyeTargetHP - Target.HP);
            J->SetNumberField(TEXT("eye_casts"), AI ? AI->CastsStarted : 0);
            J->SetNumberField(TEXT("eye_ai_casts"), AI ? AI->AiCasts : 0);
            J->SetNumberField(TEXT("eye_cast_no_path"), AI ? AI->CastNoPath : 0);
        }
        if (RetargetProbe && RetargetFighter.IsValid())
        {
            const auto* Fighter = RetargetFighter.Get();
            const auto* AI = Cast<AEIUnitAI>(Fighter->GetController());
            const auto* Board = M->BoardFor(Fighter);
            J->SetBoolField(TEXT("retarget_first_alive"), RetargetFirst.IsValid() && RetargetFirst->IsAlive());
            J->SetBoolField(TEXT("retarget_second_alive"), RetargetSecond.IsValid() && RetargetSecond->IsAlive());
            J->SetBoolField(TEXT("retarget_acquired_second"), RetargetAcquiredSecond);
            J->SetBoolField(TEXT("retarget_fighting"), Board && Board->bFighting);
            J->SetBoolField(TEXT("retarget_finished"), Board && Board->bFinished);
            J->SetBoolField(TEXT("retarget_ai_ticking"), AI && AI->IsActorTickEnabled());
            J->SetNumberField(TEXT("retarget_initial_travel_cm"), FVector::Dist2D(Fighter->FeetLocation(), RetargetStart));
            J->SetNumberField(TEXT("retarget_after_kill_cm"), RetargetKillTime > 0 ?
                FVector::Dist2D(Fighter->FeetLocation(), RetargetAfterKill) : 0);
            J->SetNumberField(TEXT("retarget_damage"), Board ? Board->Damage[0] : 0);
            J->SetNumberField(TEXT("retarget_strikes"), AI ? AI->Strikes : 0);
            J->SetNumberField(TEXT("retarget_board_time"), Board ? Board->Time : 0);
            // CL-186: a fighting board's units walk on the grid (arena_match.gd NavGrid), with the board's own map under them.
            const UEIGridNav* Grid = UEIGridNav::Get(Fighter);
            FVector2D Logic;
            J->SetBoolField(TEXT("retarget_grid_applies"), Grid && Grid->AppliesTo(Fighter));
            J->SetBoolField(TEXT("retarget_grid_motored"), Fighter->bGridMotored);
            J->SetBoolField(TEXT("retarget_grid_row"), Grid && Grid->LogicSpot(Fighter, Logic));
            J->SetBoolField(TEXT("retarget_map_at_board"), Board && Board->Map.Get() && M->MapAt(Fighter->GetActorLocation()) == Board->Map.Get());
        }
        if(AudioProbe)if(const auto* Audio=UEIAudioSubsystem::Get(M)){
            J->SetNumberField(TEXT("ui_sounds"),Audio->UiSounds);
            J->SetStringField(TEXT("ui_sound_last"),Audio->LastUi);
        }
        J->SetBoolField(TEXT("render_diagnostic"),RenderDiagnostic);J->SetBoolField(TEXT("wiki_up"),EIWiki::Up(M->GetWorld()));J->SetStringField(TEXT("render_diagnostic_step"),DiagnosticStep);
        if(RenderDiagnostic){
            if(auto Traces=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.ScreenProbeGather.ScreenTraces"))){J->SetNumberField(TEXT("render_screen_traces"),Traces->GetInt());J->SetNumberField(TEXT("render_screen_trace_flags"),uint32(Traces->GetFlags()));}
            if(auto View=M->GetWorld()->GetGameViewport()){J->SetBoolField(TEXT("render_gi"),View->EngineShowFlags.GlobalIllumination);J->SetBoolField(TEXT("render_ao"),View->EngineShowFlags.AmbientOcclusion);J->SetBoolField(TEXT("render_shadows"),View->EngineShowFlags.DynamicShadows);}
            APostProcessVolume* Post=DiagnosticPost.Get();if(!Post)for(TActorIterator<APostProcessVolume> It(M->GetWorld());It;++It)if(It->bUnbound){Post=*It;break;}
            if(Post){J->SetBoolField(TEXT("render_tone_override"),Post->Settings.bOverride_ToneCurveAmount);J->SetNumberField(TEXT("render_tone"),Post->Settings.ToneCurveAmount);}
        }
        if(FxFinishProbe)if(auto FX=AEIParticles::Find(M)){
            TArray<TSharedPtr<FJsonValue>> IDs;int32 Present=0,Particles=0;
            for(int32 Id:FxFinishIds){IDs.Add(MakeShared<FJsonValueNumber>(Id));Present+=FX->HasEffect(Id);Particles+=FX->EffectParticles(Id);}
            auto B=S->Boards.find(0);const bool Same=B!=S->Boards.end()&&B->second&&FxFinishOwner.Matches(FEIArenaFxOwner(M->GetWorld(),B->second->Map.Get(),B->second->FxGeneration,B->second->Player));
            J->SetArrayField(TEXT("fx_finish_ids"),IDs);J->SetNumberField(TEXT("fx_finish_present"),Present);J->SetNumberField(TEXT("fx_finish_particles"),Particles);
            J->SetBoolField(TEXT("fx_finish_world_paused"),M->GetWorld()->IsPaused());J->SetNumberField(TEXT("fx_finish_ticks"),FX->Ticks);J->SetNumberField(TEXT("fx_finish_sim_time"),M->GetWorld()->GetTimeSeconds());J->SetNumberField(TEXT("fx_finish_resolved_time"),FxResolvedTime);
            J->SetNumberField(TEXT("fx_finish_generation"),double(FxFinishOwner.Generation()));J->SetBoolField(TEXT("fx_finish_same_owner"),Same);
        }
        if(FxHiddenProbe)if(auto FX=AEIParticles::Find(M)){
            auto U=HiddenUnit.Get();J->SetBoolField(TEXT("fx_hidden_member"),HiddenMembership(M));
            J->SetBoolField(TEXT("fx_hidden_actor_hidden"),U&&U->IsHidden());J->SetBoolField(TEXT("fx_hidden_figure_visible"),U&&U->Figure&&U->Figure->IsVisible());
            J->SetBoolField(TEXT("fx_hidden_effective_hidden"),HiddenDisplay(U));
            J->SetBoolField(TEXT("fx_hidden_component_hidden"),U&&U->Figure&&U->Figure->bHiddenInGame);
            J->SetBoolField(TEXT("fx_hidden_authored_masks_match"),HiddenMasksMatch());
            J->SetBoolField(TEXT("fx_hidden_draw_flags_match"),HiddenDrawFlags(HiddenDisplay(U)));
            J->SetNumberField(TEXT("fx_hidden_part_count"),HiddenParts.Num());
            J->SetNumberField(TEXT("fx_hidden_helpers_error_cm"),HiddenHelperError);
            J->SetBoolField(TEXT("fx_hidden_mask_control"),HiddenMaskControl);J->SetBoolField(TEXT("fx_hidden_severed_rejected"),HiddenSeveredRejected);
            J->SetBoolField(TEXT("fx_hidden_body_retained"),HiddenBodyRetained);J->SetBoolField(TEXT("fx_hidden_no_throw"),HiddenNoThrow);
            J->SetBoolField(TEXT("fx_hidden_visible_query"),HiddenVisibleQuery);J->SetBoolField(TEXT("fx_hidden_visible_attach"),HiddenVisibleAttach);
            J->SetBoolField(TEXT("fx_hidden_query"),HiddenQuery);J->SetBoolField(TEXT("fx_hidden_attach"),HiddenAttach);J->SetBoolField(TEXT("fx_hidden_null_rejected"),HiddenNullRejected);
            J->SetNumberField(TEXT("fx_hidden_generation"),double(HiddenOwner.Generation()));J->SetNumberField(TEXT("fx_hidden_player"),HiddenOwner.Player());
            J->SetNumberField(TEXT("fx_hidden_bone"),HiddenBone);J->SetNumberField(TEXT("fx_hidden_point_error_cm"),(HiddenAfterPoint-HiddenVisiblePoint).Size());
            J->SetNumberField(TEXT("fx_hidden_actor_error_cm"),U?(U->GetActorLocation()-HiddenActorPoint).Size():-1);
            J->SetNumberField(TEXT("fx_hidden_sim_time"),M->GetWorld()->GetTimeSeconds());J->SetNumberField(TEXT("fx_hidden_ticks"),FX->Ticks);
            J->SetNumberField(TEXT("fx_hidden_visible_id"),HiddenVisibleId);J->SetNumberField(TEXT("fx_hidden_candidate_id"),HiddenCandidateId);
            J->SetBoolField(TEXT("fx_hidden_visible_present"),FX->HasEffect(HiddenVisibleId));J->SetBoolField(TEXT("fx_hidden_candidate_present"),FX->HasEffect(HiddenCandidateId));
            J->SetNumberField(TEXT("fx_hidden_particles"),FX->EffectParticles(HiddenCandidateId));
        }
        if(FxHazardProbe)if(auto FX=AEIParticles::Find(M)){
            auto A=S->Boards.find(0),B=S->Boards.find(1);const bool Home=A!=S->Boards.end()&&A->second,Other=B!=S->Boards.end()&&B->second;
            FVector WispPoint;J->SetBoolField(TEXT("fx_hazard_wisp_bone"),HazardWisp.IsValid()&&HazardWisp->BonePoint(0,WispPoint));
            {// CL-198: the wisp's body wears the soft-alpha glow material; the masked figure's alpha test drew none of its atlas.
            bool Soft=false;if(HazardWisp.IsValid()&&HazardWisp->Figure)for(const auto& Part:HazardWisp->Figure->Parts())if(Part)if(UMaterialInterface* Mat=Part->GetMaterial(0))
                Soft|=Mat->GetBaseMaterial()&&Mat->GetBaseMaterial()->GetPathName()==EIUnreal::FigureWispPath&&Mat->GetBlendMode()==BLEND_Translucent;
            J->SetBoolField(TEXT("fx_hazard_wisp_soft"),Soft);}
            J->SetBoolField(TEXT("fx_hazard_identities"),HazardIdentities(M));J->SetBoolField(TEXT("fx_hazard_wisp_alive"),HazardWisp.IsValid()&&HazardWisp->IsAlive());
            J->SetNumberField(TEXT("fx_hazard_willow_members"),HazardWillows(M));J->SetNumberField(TEXT("fx_hazard_wisps"),FX->NumWisps());J->SetNumberField(TEXT("fx_hazard_hazes"),FX->NumHazes());
            J->SetNumberField(TEXT("fx_hazard_foreign_id"),HazardForeignId);J->SetBoolField(TEXT("fx_hazard_foreign_present"),FX->HasEffect(HazardForeignId));J->SetNumberField(TEXT("fx_hazard_foreign_particles"),FX->EffectParticles(HazardForeignId));
            J->SetBoolField(TEXT("fx_hazard_home_finished"),Home&&A->second->bFinished);J->SetBoolField(TEXT("fx_hazard_foreign_fighting"),Other&&B->second->bFighting&&!B->second->bFinished);
            J->SetNumberField(TEXT("fx_hazard_own_generation"),double(HazardOwn.Generation()));J->SetNumberField(TEXT("fx_hazard_foreign_generation"),double(HazardForeign.Generation()));
            J->SetNumberField(TEXT("fx_hazard_home_remaining"),Home?A->second->FxFinishRemaining:0);J->SetNumberField(TEXT("fx_hazard_sim_time"),M->GetWorld()->GetTimeSeconds());
            J->SetNumberField(TEXT("fx_hazard_resolution_sim"),HazardResolvedSim);J->SetNumberField(TEXT("fx_hazard_age"),HazardResolvedSim>0?M->GetWorld()->GetTimeSeconds()-HazardResolvedSim:-1);
            J->SetNumberField(TEXT("fx_hazard_ticks"),FX->Ticks);J->SetNumberField(TEXT("fx_hazard_scan_ticks"),HazardDeadlineTicks?FX->Ticks-HazardDeadlineTicks:0);
            J->SetNumberField(TEXT("fx_hazard_damage"),HazardDamage);J->SetNumberField(TEXT("fx_hazard_winner"),HazardWinner);
            J->SetBoolField(TEXT("fx_hazard_capture_rejected"),FxHazardCaptureRejected);J->SetBoolField(TEXT("fx_hazard_readd_rejected"),FxHazardReaddRejected);
        }
        if(FxResetProbe)if(auto FX=AEIParticles::Find(M)){
            TArray<TSharedPtr<FJsonValue>> Own,Other;int32 OwnPresent=0,OtherPresent=0;
            for(int32 I=0;I<3;++I){Own.Add(MakeShared<FJsonValueNumber>(FxOwn[I]));Other.Add(MakeShared<FJsonValueNumber>(FxOther[I]));OwnPresent+=FX->HasEffect(FxOwn[I]);OtherPresent+=FX->HasEffect(FxOther[I]);}
            J->SetNumberField(TEXT("fx_haze_survivors"),FX->NumHazes()-FxHazeBefore);J->SetNumberField(TEXT("fx_immediate_hazes"),FxImmediateHazes);
            // AUD-2ff252d: the boards' blood marks (the home board's go with its round, the rival's stay).
            if(auto* Arenas=M->State())for(int32 Player=0;Player<2;++Player){const auto B=Arenas->Boards.find(Player);const auto* Marks=B!=Arenas->Boards.end()&&B->second?B->second->Marks.Get():nullptr;
                J->SetNumberField(Player?TEXT("marks_rival"):TEXT("marks_home"),Marks?Marks->Live():-1);}
            J->SetBoolField(TEXT("fx_preview_geometry"),FxPreviewGeometry);J->SetBoolField(TEXT("fx_preview_rejected"),FxPreviewRejected);
            J->SetNumberField(TEXT("fx_old_generation"),double(FxOldOwner.Generation()));J->SetNumberField(TEXT("fx_new_generation"),double(FxNewGeneration));
            J->SetBoolField(TEXT("fx_same_map"),FxSameMap);J->SetNumberField(TEXT("fx_new_id"),FxNewId);J->SetBoolField(TEXT("fx_new_present"),FX->HasEffect(FxNewId));
            J->SetNumberField(TEXT("fx_immediate_own"),FxImmediateOwn);J->SetNumberField(TEXT("fx_immediate_other"),FxImmediateOther);
            J->SetArrayField(TEXT("fx_own_ids"),Own);J->SetArrayField(TEXT("fx_other_ids"),Other);J->SetNumberField(TEXT("fx_own_present"),OwnPresent);J->SetNumberField(TEXT("fx_other_present"),OtherPresent);
        }
        J->SetNumberField(TEXT("age"),FPlatformTime::Seconds()-Born);J->SetNumberField(TEXT("phase_time"),PhaseTime());
        TArray<TSharedPtr<FJsonValue>> Choices;for(const auto& Choice:LandingVisited)Choices.Add(MakeShared<FJsonValueString>(Choice));J->SetArrayField(TEXT("landing_choices_clicked"),Choices);
        J->SetNumberField(TEXT("mode"),S->Mode);J->SetBoolField(TEXT("landing"),S->bLanding);
        J->SetBoolField(TEXT("overview"),S->bOverview);J->SetBoolField(TEXT("menu_open"),S->bMenu);M->SceneFields(*J);
        J->SetNumberField(TEXT("shader_jobs"),GShaderCompilingManager?GShaderCompilingManager->GetNumRemainingJobs():0);
        J->SetStringField(TEXT("commander"),S->Commander);J->SetStringField(TEXT("commander_title"),EIArenaText::Commander(TCHAR_TO_UTF8(*S->Commander)));
        J->SetNumberField(TEXT("speed"),S->Speed);J->SetNumberField(TEXT("fps"),S->FpsShown);
        J->SetNumberField(TEXT("round_starts"),S->RoundStarts);J->SetNumberField(TEXT("round_finishes"),S->RoundFinishes);
        // Q-49: boards voided at a round's start, and whether the seat's last result is void.
        J->SetNumberField(TEXT("voided_boards"),S->VoidedBoards);
        if(auto R=M->Run()){J->SetBoolField(TEXT("last_void"),R->lastResult.get("void").boolean());J->SetNumberField(TEXT("seat_health"),S->Mode?static_cast<ei::arena::Tournament*>(R)->health(0):R->lives);}
        J->SetStringField(TEXT("message"),S->Message);J->SetNumberField(TEXT("board_count"),S->Boards.size());J->SetNumberField(TEXT("boards_queued"),S->BoardsQueued);
        J->SetStringField(TEXT("numeric_pattern"),EIArenaText::Format(TEXT("Lives %d/%d"),2,3));
        J->SetStringField(TEXT("percent_pattern"),EIArenaText::ItemHelp("venom"));
        J->SetNumberField(TEXT("selected"),S->Selected);J->SetNumberField(TEXT("selected_player"),S->SelectedPlayer);
        if(EquipmentReopenProbe)J->SetNumberField(TEXT("picked_item"),S->PickedItem);
        J->SetNumberField(TEXT("watched"),S->Watched);J->SetBoolField(TEXT("paused"),S->bPaused);J->SetBoolField(TEXT("campaign_unchanged"),M->CampaignUnchanged());
        int32 Foreign=0,PreviewMembership=0,NativeLoot=0,PartyUnits=0;TArray<AEIUnit*> CurrentCasters;
        for(TActorIterator<AEIUnit> It(M->GetWorld());It;++It){auto U=*It;if(!IsValid(U)||U->IsActorBeingDestroyed())continue;bool Preview=false;for(const auto& Pair:M->ArenaPreviews)if(Pair.Value==U){Preview=true;break;}
            auto B=M->BoardFor(U);Foreign+=!Preview&&!B;PreviewMembership+=Preview&&(B||M->Units.Contains(U));PartyUnits+=U->bPlayerUnit;
            if(B){NativeLoot+=U->Loot.Num();CurrentCasters.Add(U);SeenCasters.AddUnique(U);}}
        int32 QuestActors=0;for(TActorIterator<AEIQuestBird> It(M->GetWorld());It;++It)++QuestActors;for(TActorIterator<AEIQuestLights> It(M->GetWorld());It;++It)++QuestActors;for(TActorIterator<AEILever> It(M->GetWorld());It;++It)++QuestActors;
        J->SetNumberField(TEXT("foreign_units"),Foreign);J->SetNumberField(TEXT("preview_membership"),PreviewMembership);J->SetNumberField(TEXT("quest_actors"),QuestActors);
        J->SetNumberField(TEXT("native_loot"),NativeLoot);J->SetNumberField(TEXT("party_units"),PartyUnits+M->Party.Num());
        if(auto Spells=UEISpellSubsystem::Get(M))J->SetNumberField(TEXT("running_arena_spells"),Spells->ArenaRunningCount(CurrentCasters));
        if(auto R=M->Run()){
            J->SetStringField(TEXT("run_stage"),UTF8_TO_TCHAR(R->stage.c_str()));J->SetNumberField(TEXT("wave"),R->wave);J->SetNumberField(TEXT("gold"),R->gold);
            J->SetNumberField(TEXT("army"),R->army.size());J->SetNumberField(TEXT("deployed"),R->deployedCount());J->SetNumberField(TEXT("items"),R->items.size());
            J->SetNumberField(TEXT("training"),R->training);if(R->shop.size()>2)J->SetBoolField(TEXT("locked_recruit"),R->shop[2].locked);
            if(auto E=R->unit(Uid)){J->SetNumberField(TEXT("rank"),E->rank);J->SetNumberField(TEXT("bench_slot"),E->benchSlot.value_or(-1));J->SetStringField(TEXT("item"),UTF8_TO_TCHAR(R->itemFor(Uid).c_str()));}
            if(S->Mode&&S->SelectedPlayer==1){auto& Rival=static_cast<ei::arena::Tournament*>(R)->company(1);
                if(auto E=Rival.unit(1))J->SetStringField(TEXT("expected_rival_carrier"),M->CreatureTitle(UTF8_TO_TCHAR(E->prototype.c_str()),E->family,E->rank));
                if(auto E=R->unit(1))J->SetStringField(TEXT("human_carrier"),M->CreatureTitle(UTF8_TO_TCHAR(E->prototype.c_str()),E->family,E->rank));}
        }
        if(S->Screen)S->Screen->Fields(*J);
        J->SetStringField(TEXT("save_path"),EIArenaSave::Path(S->Mode));Stages.Add(MakeShared<FJsonValueObject>(J));
        J->SetStringField(TEXT("options_path"),EIOptions::Path());
        if(Shot)QueueScreenshot(M,J,FPaths::ChangeExtension(S->SmokeFile,FString())+TEXT(".")+Stage+TEXT(".png"));
    }
    void Finish(AEIArenaGameMode* M,const FString& Why=FString())
    {
        if(Done)return;CancelPendingScreenshot();RestoreRenderDiagnostic(M);Error=Why;Record(M,TEXT("finish"));Done=true;
        auto J=MakeShared<FJsonObject>();J->SetBoolField(TEXT("fx_hidden_probe"),FxHiddenProbe);J->SetBoolField(TEXT("fx_hidden_complete"),FxHiddenComplete);J->SetBoolField(TEXT("fx_hazard_probe"),FxHazardProbe);J->SetBoolField(TEXT("fx_hazard_complete"),FxHazardComplete);J->SetBoolField(TEXT("fx_finish_probe"),FxFinishProbe);J->SetBoolField(TEXT("fx_finish_complete"),FxFinishComplete);J->SetBoolField(TEXT("fx_reset_probe"),FxResetProbe);J->SetBoolField(TEXT("fx_reset_complete"),FxResetComplete);J->SetBoolField(TEXT("escape_probe"),EscapeProbe);J->SetBoolField(TEXT("escape_probe_complete"),EscapeComplete);J->SetBoolField(TEXT("wiki_probe"),WikiProbe);J->SetBoolField(TEXT("wiki_probe_complete"),WikiComplete);J->SetNumberField(TEXT("escape_selected_before"),EscapeSelected);J->SetNumberField(TEXT("escape_player_before"),EscapePlayer);J->SetBoolField(TEXT("ao_restore_probe"),AORestoreProbe);J->SetBoolField(TEXT("complete"),Why.IsEmpty());J->SetStringField(TEXT("error"),Why);
        J->SetNumberField(TEXT("phase"),Phase);J->SetNumberField(TEXT("clicks"),Clicks);J->SetNumberField(TEXT("keys"),Keys);J->SetStringField(TEXT("last_input"),LastInput);
        J->SetNumberField(TEXT("native_damage"),NativeDamage);J->SetNumberField(TEXT("native_winner"),NativeWinner);
        J->SetNumberField(TEXT("native_alive_0"),NativeAlive[0]);J->SetNumberField(TEXT("native_alive_1"),NativeAlive[1]);
        J->SetBoolField(TEXT("fixture_validated"),FixtureValidated);J->SetArrayField(TEXT("stages"),Stages);
        J->SetBoolField(TEXT("null_map_context"),NullMapContext);J->SetBoolField(TEXT("layout_only"),Layout);J->SetBoolField(TEXT("retired"),Retired);
        J->SetBoolField(TEXT("database_restored"),DatabaseRestored);J->SetBoolField(TEXT("campaign_unchanged"),CampaignUnchanged);
        J->SetNumberField(TEXT("retired_timers"),RetiredTimers);
        J->SetBoolField(TEXT("foreign_damage_rejected"),ForeignDamageRejected);J->SetBoolField(TEXT("foreign_cast_rejected"),ForeignCastRejected);
        J->SetNumberField(TEXT("deployment_walk_speed"),WalkSpeed);J->SetNumberField(TEXT("deployment_walk_paced_speed"),WalkPacedSpeed);
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(M->State()->SmokeFile),true);
        if(CompleteOnRetire&&Retired){FEIArenaRetiredExit::Start(M->GetWorld(),M->State()->SmokeFile,J);return;}
        FString Text;FJsonSerializer::Serialize(J,TJsonWriterFactory<>::Create(&Text));
        FFileHelper::SaveStringToFile(Text,*M->State()->SmokeFile,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        FPlatformMisc::RequestExit(false);
    }
    bool HazardSave(AEIArenaGameMode* M){
        auto R=M->Run();if(!R||M->State()->Mode!=1||R->stage!="prepare")return false;
        ei::arena::Tournament F(R->content);if(!F.restore(R->snapshot()))return false;
        // Explicit detached preparation fixture: real recruits and legal source
        // deployment points, never fabricated winners or altered native HP.
        auto Add=[](ei::arena::Run& Company,int32 Uid,int32 Family,int32 Rank,ei::arena::Point Point){
            ei::arena::Entry E;E.uid=Uid;E.family=Family;E.rank=Rank;E.prototype=ei::arena::prototype(Family,Rank);E.deployed=true;E.point=Point;Company.army.push_back(E);
        };
        F.army.clear();F.nextUid=4;F.items.clear();F.nextItemUid=1;F.gold=0;F.preparationLeft=60;
        Add(F,1,21,0,{27,40});Add(F,2,1,2,{29,25});Add(F,3,1,2,{29,31});
        for(int32 Player=1;Player<=8;++Player){auto& Other=F.company(Player);Other.army.clear();Other.nextUid=2;Other.items.clear();Other.nextItemUid=1;Other.gold=0;Other.preparationLeft=60;Add(Other,1,12,0,{20,20});F.botPlans[Player-1].done=true;}
        ei::arena::Tournament Check(R->content);if(!Check.restore(F.snapshot()))return false;
        FString Why;if(!EIArenaSave::Write(1,Check,Why))return false;
        ei::arena::Tournament ReadBack(R->content);if(!EIArenaSave::Read(1,ReadBack,Why))return false;
        auto Wisp=ReadBack.unit(1);auto Foreign=ReadBack.company(1).unit(1);
        if(!Wisp||Wisp->family!=21||Wisp->prototype!="willowispm1"||!Foreign||Foreign->family!=12)return false;
        FixtureValidated=true;return true;
    }
    bool EquipmentSave(AEIArenaGameMode* M)
    {
        auto R=M->Run();if(!R)return false;
        std::unique_ptr<ei::arena::Run> F=M->State()->Mode?std::unique_ptr<ei::arena::Run>(new ei::arena::Tournament(R->content)):std::make_unique<ei::arena::Run>(R->content);
        if(!F->restore(R->snapshot()))return false;
        if(F->stage=="result")F->advance();if(F->stage!="prepare")return false;
        // Controlled input fixture, recorded as such: two basic copies, one
        // recruitable third copy, and a known item. All mutations target this
        // detached save, then pass the production restore validator.
        F->army.clear();F->nextUid=3;F->gold=10;F->items={{1,0,"vitality",{}}};F->nextItemUid=2;
        for(int I=0;I<2;++I){ei::arena::Entry E;E.uid=I+1;E.family=0;E.rank=0;E.prototype=ei::arena::prototype(0,0);E.deployed=true;E.point={22.,I?36.:28.};F->army.push_back(E);}
        F->shop[0]={0,0,false,true,{}};
        if(M->State()->Mode){auto& Rival=static_cast<ei::arena::Tournament&>(*F).company(1);
            // The same UID names a different creature in another company.
            // Its item carrier caption must resolve against that company.
            Rival.army.clear();Rival.nextUid=2;Rival.items={{1,1,"blade",{}}};Rival.nextItemUid=2;
            ei::arena::Entry E;E.uid=1;E.family=1;E.rank=0;E.prototype=ei::arena::prototype(1,0);E.deployed=true;E.point={22,32};Rival.army.push_back(E);}
        std::unique_ptr<ei::arena::Run> Check=M->State()->Mode?std::unique_ptr<ei::arena::Run>(new ei::arena::Tournament(R->content)):std::make_unique<ei::arena::Run>(R->content);
        if(!Check->restore(F->snapshot()))return false;
        FString Why;if(!EIArenaSave::Write(M->State()->Mode,*Check,Why))return false;
        FixtureValidated=true;Uid=1;return true;
    }
};

void AEIArenaGameMode::SmokeTick()
{
    if(!State()||State()->SmokeFile.IsEmpty())return;
    if(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())GShaderCompilingManager->FinishAllCompilation();
    if(!Smoke){
        Smoke=MakeShared<FEIArenaSmoke>();Smoke->NullMapContext=AEIMapActor::Find(nullptr)==nullptr;Smoke->Layout=FParse::Param(FCommandLine::Get(),TEXT("EIArenaSmokeLayout"));Smoke->RenderDiagnostic=FParse::Param(FCommandLine::Get(),TEXT("EIArenaRenderDiagnostic"));Smoke->EscapeProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaEscapeProbe"));Smoke->WikiProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaWikiProbe"));Smoke->FxResetProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaFxResetProbe"));Smoke->FxFinishProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaFxFinishProbe"));Smoke->FxHazardProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaFxHazardProbe"));Smoke->FxHiddenProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaFxHiddenProbe"));Smoke->AudioProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaAudioProbe"));
        Smoke->OnlineSelectionProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaOnlineSelectionProbe"));
        Smoke->EquipmentReopenProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaEquipmentReopenProbe"));
        Smoke->LandingLayoutProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaLandingLayoutProbe"));
        Smoke->RetargetProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaRetargetProbe"));
        Smoke->DragonCastProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaDragonCastProbe"));
        Smoke->EyeApproachProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaEyeApproachProbe"));
        Smoke->OpeningApproachProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaOpeningApproachProbe"));
    }
    auto& P=*Smoke;if(P.Done)return;auto S=State();auto R=Run();
    if(P.OnlineSelectionProbe && (!S->bLanding || S->bOnlineRun))return;
    auto Fail=[&](const TCHAR* Why){P.Finish(this,Why);};
    if(FPlatformTime::Seconds()-P.Born>210){Fail(TEXT("Arena input/native-round probe timed out"));return;}
    if(P.WorldPressed){GetWorld()->GetFirstPlayerController()->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton,IE_Released,0));P.WorldPressed=false;}
    // Observe the round result on its first gameplay tick, then pause as soon as its frame is painted.
    if (P.Phase == 802 || P.Phase == 803)
    {
        if (P.PendingShotStage.IsValid()) return;
    }
    else if (!P.Ready()) return;
    // Five seconds of painted frames: a stalled start (a slow first screenshot) gave a new widget no frame to appear in.
    if(P.ClickFrameKey!=P.Phase){P.ClickFrameKey=P.Phase;P.ClickFrame=GFrameCounter;}
    auto Click=[&](const FString& Key,int32 Next){if(P.Click(this,Key))P.Next(Next);else if(P.PhaseTime()>5&&GFrameCounter-P.ClickFrame>60)P.Finish(this,TEXT("No enabled Slate target: ")+Key);};
    switch(P.Phase)
    {
    case 0:
        if(P.PhaseTime()<2)return;
        P.Record(this,TEXT("landing"),true);
        if(P.RetargetProbe || P.EyeApproachProbe || P.DragonCastProbe || P.OpeningApproachProbe)P.Next(1580);
        else if(P.LandingLayoutProbe)P.Next(1560);
        else if(P.OnlineSelectionProbe)P.Next(1530);
        else P.Next(P.AudioProbe?1510:P.Layout?10080:1);
        break;
    case 1580:
    {
        if (S->Mode != (P.DragonCastProbe ? 2 : 1) || !BeginRun(7319, 0, TEXT("hero"), S->Mode == 2 ? S->AstralRoot : FString(), false))
        {
            Fail(TEXT("The retarget probe requires a native Autochess run"));
            break;
        }
        // The second neutral wave has two authored wolves. One melee recruit
        // must navigate to the first, strike it down, then approach the other.
        Run()->wave = 2;
        Run()->shop[0] = {P.EyeApproachProbe ? 18 : 0, 0, false};
        if (P.EyeApproachProbe) Run()->gold = 10;
        if (P.DragonCastProbe)
        {
            Run()->shop[0] = {23, 2, false};  // Brown dragon in its rank-three arena appearance.
            Run()->gold = 200;
        }
        P.Next(1581);
        break;
    }
    case 1581:
    {
        const ei::arena::Point Slot{28, 32};
        if (!PlacementError(0, 0, Slot).IsEmpty())
        {
            if (P.PhaseTime() > 8) Fail(TEXT("Retarget probe has no navigable deployment slot"));
            break;
        }
        Action(TEXT("buy"), 0);
        if (R->deployedCount() != 1) { Fail(TEXT("Retarget probe requires one deployed recruit")); break; }
        P.Next(1582);
        break;
    }
    case 1582:
    {
        if (!S->Boards.at(0)->PreparationMoves.IsEmpty() && P.PhaseTime() < 3) break;
        if (!P.Click(this, TEXT("start")))
        {
            if (P.PhaseTime() > 8) Fail(TEXT("Could not start the native retarget battle"));
            break;
        }
        auto& Board = *S->Boards.at(0);
        TArray<AEIUnit*> Wolves;
        for (const auto& Actor : Board.Actors)
        {
            if (auto* Unit = Actor->Unit.Get())
            {
                if (Actor->View.team == 0) P.RetargetFighter = Unit;
                else Wolves.Add(Unit);
            }
        }
        if (!Board.bFighting || !P.RetargetFighter.IsValid() || (P.RetargetProbe && P.RetargetFighter->Stats.bRanged) || (P.DragonCastProbe ? Wolves.IsEmpty() : Wolves.Num() != 2))
        {
            Fail(TEXT("The native board did not contain one melee recruit and both neutral opponents"));
            break;
        }
        if (P.DragonCastProbe)
        {
            auto* Dragon = P.RetargetFighter.Get();
            auto* Fx = AEIParticles::Find(this);
            auto* Spells = UEISpellSubsystem::Get(this);
            if (!Fx || !Spells || !Dragon->Figure) { Fail(TEXT("Dragon cast effects unavailable")); break; }
            for (auto* Enemy : Wolves) Enemy->GetController()->SetActorTickEnabled(false);
            Dragon->GetController()->SetActorTickEnabled(false);
            int32 Frames = 0;
            Dragon->PlayCast(Frames, P.DragonHitFrame);
            Dragon->Figure->HoldTime(true);
            Spells->CastStartFx(Dragon, TEXT("fireball"), 3.f);
            P.Record(this, TEXT("charge-born"));
            Dragon->Figure->Resume(Dragon->Figure->CurrentClip(), 1.f, P.DragonHitFrame * .055f);
            Dragon->Figure->HoldTime(true);
            P.DragonStartTick = Fx->Ticks;
            P.RetargetFirst = Wolves[0];
            P.Next(1586);
            break;
        }
        P.RetargetFirst = Wolves[0];
        P.RetargetSecond = Wolves[1];
        auto& Fighter = *P.RetargetFighter.Get();
        if (P.OpeningApproachProbe)
        {
            // Wave two, one melee recruit facing one live wolf. Leave both
            // controllers active, including their natural targeting and gait.
            Wolves[1]->Kill();
            P.RetargetFirst = Wolves[0];
            P.OpeningStart[0] = Fighter.LogicLocation();
            P.OpeningStart[1] = Wolves[0]->LogicLocation();
            P.Next(1587);
            break;
        }
        if (P.EyeApproachProbe)
        {
            // Only the recruit can close this gap or damage the stationary wolf.
            Wolves[1]->Kill();
            Wolves[0]->GetController()->SetActorTickEnabled(false);
            PlaceRetargetActor(Board, Fighter, {23, 32});
            PlaceRetargetActor(Board, *Wolves[0], {42, 32});
            P.EyeTargetStart = Wolves[0]->LogicLocation();
            P.EyeTargetHP = Wolves[0]->HP;
            P.EyeStartDistance = FVector::Dist2D(Fighter.LogicLocation(), P.EyeTargetStart);
            P.Record(this, TEXT("eye-start"));
            P.Next(1585);
            break;
        }
        ArenaStageMeleeRetarget(Board, Fighter, *Wolves[0], *Wolves[1]);
        P.RetargetStart = Fighter.FeetLocation();
        P.Record(this, TEXT("retarget-start"));
        P.Next(1583);
        break;
    }
    case 1587:
    {
        const auto& Board = *S->Boards.at(0);
        AEIUnit* Pair[] = {P.RetargetFighter.Get(), P.RetargetFirst.Get()};
        if (!Pair[0] || !Pair[1]) { Fail(TEXT("Opening approach lost a fighter")); break; }
        const double Gap = FVector::Dist2D(Pair[0]->LogicLocation(), Pair[1]->LogicLocation());
        bool InReach = false;
        for (int32 Seat = 0; Seat < 2; ++Seat)
        {
            const auto* AI = Cast<AEIUnitAI>(Pair[Seat]->GetController());
            if (!AI) { Fail(TEXT("Opening approach lost its controller")); return; }
            auto* Enemy = Pair[1 - Seat];
            InReach |= Gap <= AI->Reach(Enemy);
            if (AI->CurrentTarget() == Enemy && Gap > AI->Reach(Enemy) && !AI->WillWalk() && !Pair[Seat]->InAction())
            {
                if (P.OpeningWaitStart[Seat] < 0) P.OpeningWaitStart[Seat] = Board.Time;
                P.OpeningMaxWait[Seat] = FMath::Max(P.OpeningMaxWait[Seat], double(Board.Time) - P.OpeningWaitStart[Seat]);
            }
            else P.OpeningWaitStart[Seat] = -1;
        }
        if (InReach || Board.Time > 30 || Board.bFinished)
        {
            P.Record(this, TEXT("first-contact"), true);
            const auto& Sample = P.Stages.Last()->AsObject();
            Sample->SetBoolField(TEXT("in_reach"), InReach);
            for (int32 Seat = 0; Seat < 2; ++Seat)
            {
                const FString Prefix = Seat == 0 ? TEXT("recruit") : TEXT("wolf");
                Sample->SetNumberField(Prefix + TEXT("_advanced_cm"), FVector::Dist2D(P.OpeningStart[Seat], Pair[Seat]->LogicLocation()));
                Sample->SetNumberField(Prefix + TEXT("_wait_s"), P.OpeningMaxWait[Seat]);
            }
            P.Finish(this);
        }
        break;
    }
    case 1586:
    {
        auto* Fx = AEIParticles::Find(this);
        if (Fx->Ticks - P.DragonStartTick < 8) break;
        P.Record(this, TEXT("charge-held"), true);
        auto* Target = P.RetargetFirst.Get();
        UEISpellSubsystem::Get(this)->CastUnit(P.RetargetFighter.Get(), TEXT("fireball"), Target, Target->FeetLocation());
        P.Record(this, TEXT("fireball-release"));
        FEIFxRecipe Recipe{};
        Recipe.Type = 0x2027;
        Recipe.Size = 1.f;
        Recipe.Life = 24;
        if (!Fx->SpawnRecipe(Recipe, P.RetargetFighter.Get(), nullptr)) { Fail(TEXT("Dragon charge replay failed")); break; }
        P.Record(this, TEXT("replayed-charge"));
        P.Finish(this);
        break;
    }
    case 1583:
    {
        auto& Board = *S->Boards.at(0);
        auto* Fighter = P.RetargetFighter.Get();
        auto* First = P.RetargetFirst.Get();
        auto* Second = P.RetargetSecond.Get();
        const auto* AI = Fighter ? Cast<AEIUnitAI>(Fighter->GetController()) : nullptr;
        if (!AI || !First || !Second) { Fail(TEXT("Retarget fixture lost a board member")); break; }
        if (P.RetargetKillTime == 0 && !First->IsAlive())
        {
            P.RetargetKillTime = Board.Time;
            P.RetargetAfterKill = Fighter->FeetLocation();
            P.Record(this, TEXT("retarget-first-defeated"));
        }
        P.RetargetAcquiredSecond |= AI->CurrentTarget() == Second;
        if (Board.bFinished || Board.Time >= 22)
        {
            P.Record(this, TEXT("retarget-finished"), true);
            P.Next(1584);
        }
        break;
    }
    case 1584:
    {
        const auto& Board = *S->Boards.at(0);
        const auto* Fighter = P.RetargetFighter.Get();
        if (P.RetargetKillTime == 0 || Board.Damage[0] <= 0)
            Fail(TEXT("The recruit never reached and killed the first opponent"));
        else if (!P.RetargetAcquiredSecond || P.RetargetSecond->IsAlive() ||
                 FVector::Dist2D(Fighter->FeetLocation(), P.RetargetAfterKill) < 300)
            Fail(TEXT("The recruit stopped advancing toward the surviving opponent after its first kill"));
        else if (!Board.bFinished || !Fighter->IsAlive() || Fighter->GetController()->IsActorTickEnabled())
            Fail(TEXT("The completed board did not settle after both enemies died"));
        else P.Finish(this, FString());
        break;
    }
    case 1585:
    {
        auto& Board = *S->Boards.at(0);
        auto* Eye = P.RetargetFighter.Get();
        auto* Wolf = P.RetargetFirst.Get();
        const auto* AI = Eye ? Cast<AEIUnitAI>(Eye->GetController()) : nullptr;
        if (!AI || !Wolf) { Fail(TEXT("Evil Eye fixture lost its recruit or target")); break; }
        if (AI->CastsStarted && P.EyeCastDistance < 0)
            P.EyeCastDistance = FVector::Dist2D(Eye->LogicLocation(), Wolf->LogicLocation());
        if ((P.EyeCastDistance >= 0 && Wolf->HP < P.EyeTargetHP) || Board.bFinished || Board.Time >= 30)
        {
            P.Record(this, TEXT("eye-finished"));
            P.Finish(this, FString());
        }
        break;
    }
    case 1560:Click(S->Mode==2?TEXT("commander/lia_hero"):TEXT("commander/hero"),1561);break;
    case 1561:P.Record(this,TEXT("landing-hero"),true);P.Next(1562);break;
    case 1562:Click(S->Mode==2?TEXT("commander/lia_merc2"):TEXT("commander/merc1"),1563);break;
    case 1563:P.Record(this,TEXT("landing-mercenary"),true);P.Next(1564);break;
    case 1564:Click(S->Mode==2?TEXT("commander/lia_hero"):TEXT("commander/hero"),1565);break;
    case 1565:P.Record(this,TEXT("landing-restored"),true);P.Next(1566);break;
    case 1566:Click(S->Mode==2?TEXT("skin/lia_hero:wrapped"):TEXT("skin/hero:jun"),1567);break;
    case 1567:P.Record(this,TEXT("landing-skin"),true);P.Next(1568);break;
    case 1568:P.Finish(this,FString());break;
    case 1530:Click(S->Mode==2?TEXT("commander/lia_hero"):TEXT("commander/hero"),1531);break;
    case 1531:Click(S->Mode==2?TEXT("skin/lia_hero:wrapped"):TEXT("skin/hero:jun"),1532);break;
    case 1532:
        if(S->Commander!=(S->Mode==2?TEXT("lia_hero:wrapped"):TEXT("hero:jun"))){
            Fail(TEXT("The landing screen did not select the skin"));break;
        }
        Click(TEXT("online"),1533);break;
    case 1533:break;
    case 1510:Click(TEXT("seedtoggle"),1511);break;
    case 1511:P.Record(this,TEXT("seed-opened"));P.Next(1512);break;
    case 1512:if(P.Seed(this,TEXT("7191")))P.Next(6);else if(P.PhaseTime()>5)Fail(TEXT("Slate seed edit did not reach the model"));break;
    case 1513:Click(TEXT("shop"),1514);break;
    case 1514:P.Record(this,TEXT("shop-toggled"));P.Next(1515);break;
    case 1515:Click(TEXT("shop"),1516);break;
    case 1516:P.Record(this,TEXT("shop-retoggled"));P.Next(1517);break;
    case 1517:{
        int32 Offer=INDEX_NONE;
        for(int32 I=0;I<int32(R->shop.size());++I)if(R->purchaseError(I).empty()){Offer=I;break;}
        if(Offer==INDEX_NONE){Fail(TEXT("No affordable recruit for audio probe"));break;}
        Click(FString::Printf(TEXT("buy/%d"),Offer),1518);break;
    }
    case 1518:P.Record(this,TEXT("bought-one"));P.Next(1519);break;
    case 1519:Click(TEXT("start"),1520);break;
    case 1520:P.Record(this,TEXT("ready"));P.Finish(this,FString());break;
    // Reach every retained choice through its real painted/hit-tested button,
    // including nested commander and outer landing scroll viewports.
    case 10080:
        if(P.LandingChoices.IsEmpty()){
            for(const TCHAR* Id:{TEXT("hero"),TEXT("merc1"),TEXT("merc2"),TEXT("merc3"),TEXT("merc4"),TEXT("merc5"),TEXT("merc6"),TEXT("merc7"),TEXT("merc8"),TEXT("merc9"),TEXT("nalo")})P.LandingChoices.Add(FString(TEXT("commander/"))+Id);
            if(S->Mode==2)for(const TCHAR* Id:{TEXT("lia_hero"),TEXT("lia_merc2"),TEXT("lia_merc8"),TEXT("lia_merc10"),TEXT("lia_merc7")})P.LandingChoices.Add(FString(TEXT("commander/"))+Id);
            for(const TCHAR* Key:{TEXT("commander/hero"),TEXT("skin/hero"),TEXT("skin/hero:jun")})P.LandingChoices.Add(Key);
            if(S->Mode==2)for(const TCHAR* Key:{TEXT("commander/lia_hero"),TEXT("skin/lia_hero"),TEXT("skin/lia_hero:unmasked"),TEXT("skin/lia_hero:wrapped")})P.LandingChoices.Add(Key);
        }
        if(P.LandingChoiceIndex>=P.LandingChoices.Num()){Click(TEXT("picker/skin"),10082);break;}
        Click(P.LandingChoices[P.LandingChoiceIndex],10081);break;
    case 10081:{
        const FString Key=P.LandingChoices[P.LandingChoiceIndex];const bool Skin=Key.StartsWith(TEXT("skin/"));const FString Expected=Key.Mid(Skin?5:10);const FString Actual=Skin?S->Commander:S->Commander.Left(S->Commander.Find(TEXT(":"))<0?S->Commander.Len():S->Commander.Find(TEXT(":")));
        if(Actual!=Expected){Fail(TEXT("Painted commander choice did not select its own character"));break;}
        P.LandingVisited.Add(Key);++P.LandingChoiceIndex;P.Next(10080);break;}
    // The skin list stays open for the picture: its captions are the longest on the page.
    case 10082:if(!P.Ready())return;P.Record(this,TEXT("landing-choices"),true);P.Next(10083);break;
    case 10083:if(!P.Ready())return;Click(TEXT("picker/cancel"),1);break;
    case 1:Click(S->Mode==2?TEXT("commander/lia_hero"):TEXT("commander/hero"),2);break;
    case 2:Click(S->Mode==2?TEXT("skin/lia_hero:wrapped"):TEXT("skin/hero:jun"),3);break;
    case 3:if(P.Seed(this,TEXT("invalid")))P.Next(4);else if(P.PhaseTime()>5)Fail(TEXT("Slate seed edit did not reach the model"));break;
    case 4:Click(TEXT("begin"),5);break;
    case 5:if(S->Message.IsEmpty()){Fail(TEXT("Invalid seed was accepted"));break;}P.Record(this,TEXT("invalid-seed"));if(P.Seed(this,TEXT("7191")))P.Next(6);break;
    case 6:Click(TEXT("begin"),7);break;
    case 7:if(!R||R->stage!="prepare"){Fail(TEXT("Begin did not create preparation"));break;}if(!S->PendingBoards.IsEmpty()&&P.PhaseTime()<20)break;P.Record(this,TEXT("preparation"),true);P.Next(P.AudioProbe?1513:P.EquipmentReopenProbe?1540:70);break;
    case 1540:Click(TEXT("buy/0"),1541);break;
    case 1541:
        if(R->army.empty()){Fail(TEXT("Equipment fixture needs a creature"));break;}
        P.Uid=R->army.front().uid;
        Action(TEXT("select"),P.Uid);
        Action(TEXT("reserve"),0);
        if(R->unit(P.Uid)->benchSlot!=0){Fail(TEXT("Equipment fixture needs an occupied reserve slot"));break;}
        R->offerItemsAfter(3);
        P.EquipmentKind=R->pendingItems.front();
        Watch(1);
        P.Next(1542);
        break;
    case 1542:
        if(!S->Screen->TestButton(TEXT("chooseitem/0"))){if(P.PhaseTime()>5)Fail(TEXT("Round reward did not open"));break;}
        P.Record(this,TEXT("equipment-offered"),true);
        P.Next(15420);
        break;
    case 15420:Click(TEXT("modal/close"),1543);break;
    case 1543:
        P.Record(this,TEXT("equipment-dismissed"),true);
        P.Next(1544);
        break;
    case 1544:Click(TEXT("chooseitems"),1545);break;
    case 1545:
        if(!S->Screen->TestButton(TEXT("chooseitem/0"))){if(P.PhaseTime()>5)Fail(TEXT("Round reward did not reopen"));break;}
        P.Record(this,TEXT("equipment-reopened"),true);
        P.Next(1546);
        break;
    case 1546:Click(TEXT("chooseitem/0"),1547);break;
    case 1547:
        if(!S->PickedItem||S->Watched!=0||R->items.empty()||R->items.back().kind!=P.EquipmentKind)
        {if(P.PhaseTime()>5)Fail(TEXT("The chosen reward did not enter the hand on the player's board"));break;}
        P.EquipmentItemUid=S->PickedItem;
        P.Record(this,TEXT("equipment-held"),true);
        P.Next(1548);
        break;
    case 1548:Click(TEXT("cancelitem"),15480);break;
    case 15480:
        if(S->PickedItem){Fail(TEXT("Cancel kept the item in hand"));break;}
        P.Record(this,TEXT("equipment-cancelled"),true);
        P.Next(15481);
        break;
    case 15481:Click(FString::Printf(TEXT("item/%d"),P.EquipmentItemUid),15482);break;
    case 15482:Click(TEXT("reserve/0"),1549);break;
    case 1549:
        if(S->PickedItem||R->itemFor(P.Uid)!=P.EquipmentKind){Fail(TEXT("The chosen reward did not equip its intended creature"));break;}
        P.Record(this,TEXT("equipment-done"),true);
        P.Next(1550);
        break;
    case 1550:P.Finish(this,FString());break;
    case 70:P.LockedFamily=R->shop[2].family;Click(TEXT("lock/2"),71);break;
    case 71:if(!R->shop[2].locked){Fail(TEXT("Lock button did not retain recruit"));break;}P.Record(this,TEXT("locked"));Click(TEXT("refresh"),72);break;
    case 72:if(!R->shop[2].locked||R->shop[2].family!=P.LockedFamily){Fail(TEXT("Refresh changed locked recruit"));break;}Click(TEXT("lock/2"),73);break;
    case 73:if(R->shop[2].locked){Fail(TEXT("Unlock button left recruit locked"));break;}P.Record(this,TEXT("refreshed"));P.Next(8);break;
    case 8:{int Offer=-1,Cost=MAX_int32;for(int I=0;I<int(R->shop.size());++I)if(R->purchaseError(I).empty()&&R->offerCost(R->shop[I])<Cost){Offer=I;Cost=R->offerCost(R->shop[I]);}
        if(P.RecruitCount<3&&Offer>=0){if(P.Click(this,FString::Printf(TEXT("buy/%d"),Offer))){++P.RecruitCount;P.Next(8);}break;}
        if(R->army.empty()){Fail(TEXT("No native recruits after Slate purchases"));break;}P.Uid=R->army.front().uid;P.Record(this,TEXT("recruited"));P.Next(9);break;}
    case 9:Click(TEXT("arrange"),10);break;
    case 10:Click(FString::Printf(TEXT("unit/%d"),P.Uid),11);break;
    case 11:P.Record(this,TEXT("inspected"),true);P.Next(S->Mode?47:P.Layout?37:12);break;
    case 12:{
        const int32 Speed = P.FxFinishProbe ? 1 : 2;
        if(S->Speed!=Speed)Click(TEXT("speed"),12);else P.Next(13);
        break;}
    case 13:
    case 130:{
        if(P.Phase==13 && P.PhaseTime()<3)return;
        if(!FParse::Param(FCommandLine::Get(),TEXT("EIArenaFacingProbe"))){Click(TEXT("start"),14);break;}
        // CL-577: a standing fighter's single move order walks it to its slot, with no board rebuild in between
        // (before: the order went to Recast and the fighter stood still until another unit was moved).
        static bool bWalkChecked=false;
        if(P.Phase==13&&!bWalkChecked){bWalkChecked=true;P.Next(131);break;}
        auto& Board=*S->Boards.at(0);
        AEIUnit* Moving=nullptr;
        for(auto& Actor:Board.Actors)if(Actor->Placement.Core.team==0 && Actor->Unit.IsValid()){Moving=Actor->Unit.Get();break;}
        if(!Moving){Fail(TEXT("No deployed fighter for interrupted movement"));break;}
        const FVector Destination=Moving->FeetLocation()-FVector(150,0,0);
        PrepareMove(Board,Moving,Destination,false);
        if(!Board.PreparationMoves.Contains(Moving)){Fail(TEXT("Deployment movement was not queued"));break;}
        Moving->SetActorRotation(FRotator(0,180,0));
        if (P.Phase == 13)
        {
            auto* AI = Cast<AEIUnitAI>(Moving->GetController());
            auto* Path = AI ? AI->GetPathFollowingComponent() : nullptr;
            if (!Path) { Fail(TEXT("Deployment fighter has no path follower")); break; }
            // Reproduce a native completion within the 20 cm acceptance radius
            // but outside the arena's former 3 cm distance check.
            const FVector Feet = Moving->FeetLocation();
            Moving->AddActorWorldOffset(FVector(Destination.X + 12 - Feet.X, Destination.Y - Feet.Y, 0),
                                        false, nullptr, ETeleportType::TeleportPhysics);
            Path->RequestMoveWithImmediateFinish(EPathFollowingResult::Success);
            if (!Path->DidMoveReachGoal()) { Fail(TEXT("Could not complete the deployment path")); break; }
            AdvancePreparation(0.0f);
            if (R->stage != "prepare" || Board.PreparationMoves.Contains(Moving)
                || Moving->GetActorForwardVector().X < 0.99f
                || !FMath::IsNearlyEqual(Moving->CustomTimeDilation, 1.f))
            {
                Fail(TEXT("Fighter kept its travel facing after reaching the deployment slot"));
                break;
            }
            P.Record(this,TEXT("deployment-arrival-facing"),true);P.Next(130);break;
        }
        if(!P.Click(this,TEXT("start"))){if(P.PhaseTime()>5)Fail(TEXT("No enabled Slate target: start"));break;}
        if(!Board.PreparationMoves.IsEmpty()||R->stage!="fight"){Fail(TEXT("Round did not finalize deployment"));break;}
        int32 TeamCounts[2]{};
        for(auto& Actor:Board.Actors)if(auto* Unit=Actor->Unit.Get())
        {
            const int32 Team=Actor->Placement.Core.team;
            const float Forward=Team==0?1.f:-1.f;
            if(Unit->GetActorForwardVector().X*Forward<0.99f){Fail(TEXT("Fighter entered battle facing away from the opposing half"));return;}
            ++TeamCounts[Team];
        }
        if(TeamCounts[0]==0||TeamCounts[1]==0){Fail(TEXT("Facing probe requires both teams"));break;}
        P.Record(this,TEXT("battle-start-facing"),true);P.Next(14);break;}
    case 14:{if(S->RoundStarts<1){Fail(TEXT("Start button did not begin native combat"));break;}
        // Q-49: an injected setup failure voids the seat's board; the run goes back to preparation.
        if(S->FailBoard>=0||S->FailFighters>=0){
            if(!P.bVoidRecorded){if(S->VoidedBoards<1){if(P.PhaseTime()>5){Fail(TEXT("A board that could not be set up was not voided"));break;}return;}P.bVoidRecorded=true;P.Record(this,TEXT("voided"));return;}
            if(R->stage=="prepare"){P.Record(this,TEXT("voided-replay"));P.Finish(this);break;}
            if(P.PhaseTime()>60){Fail(TEXT("A void round did not return to preparation"));break;}
            return;}
        if(R->stage=="fight"){
            if(P.PhaseTime()<.2)return;
            if(S->Mode){AEIUnit* Target=nullptr;AEIUnit* Foreign=nullptr;
                for(auto& Pair:S->Boards)if(Pair.second&&Pair.second->bFighting)for(auto& A:Pair.second->Actors)if(auto U=A->Unit.Get();U&&U->IsAlive()){
                    if(Pair.first==0&&A->View.team==0&&!Target)Target=U;else if(Pair.first!=0&&A->View.team==1&&!Foreign)Foreign=U;}
                if(!Target||!Foreign){Fail(TEXT("No two live native boards for isolation probe"));break;}
                const float Before=Target->HP;const float Actual=Target->TakeDamage(1.f,FDamageEvent(),Foreign->GetController(),Foreign);
                P.ForeignDamageRejected=Actual==0&&Target->HP==Before;
                auto Spells=UEISpellSubsystem::Get(this);TArray<AEIUnit*> Casters{Foreign};const int Count=Spells?Spells->ArenaRunningCount(Casters):-1;
                if(Spells)Spells->CastAfter(Foreign,TEXT("arrow"),Target,Target->FeetLocation(),1);
                P.ForeignCastRejected=Spells&&Count==Spells->ArenaRunningCount(Casters);
                if(!P.ForeignDamageRejected||!P.ForeignCastRejected){Fail(TEXT("Foreign native damage/cast crossed board membership"));break;}
            }
            P.Record(this,TEXT("battle"),true);P.Next(P.FxFinishProbe?800:139);
        }else P.Next(15);break;}
    case 131:case 132:{
        static TWeakObjectPtr<AEIUnit> Walker;static FVector Slot,Start;static double StartedAt=0;
        auto& Board=*S->Boards.at(0);
        if(P.Phase==131){
            AEIUnit* U=nullptr;for(auto& Actor:Board.Actors)if(Actor->Placement.Core.team==0&&Actor->Unit.IsValid()&&!Board.PreparationMoves.Contains(Actor->Unit.Get())){U=Actor->Unit.Get();break;}
            if(!U){Fail(TEXT("No standing deployed fighter for the single move order"));break;}
            Walker=U;Slot=U->FeetLocation()+FVector(0,-200,0);Start=U->FeetLocation();StartedAt=GetWorld()->GetTimeSeconds();
            PrepareMove(Board,U,Slot,false);
            if(!Board.PreparationMoves.Contains(U)){Fail(TEXT("Deployment movement was not queued"));break;}
            {const double Run=FMath::Max(.05,double(U->RunSpeed)*.01);P.WalkPacedSpeed=FMath::Clamp(Run*3.5,7.,14.);P.WalkSpeed=0;}
            P.Next(132);break;}
        AEIUnit* U=Walker.Get();if(!U){Fail(TEXT("The walking fighter is gone"));break;}
        if(!Board.PreparationMoves.Contains(U)&&FVector::Dist2D(U->FeetLocation(),Slot)<60){
            P.WalkSpeed=FVector::Dist2D(U->FeetLocation(),Start)/100./FMath::Max(.001,GetWorld()->GetTimeSeconds()-StartedAt);P.Record(this,TEXT("deployment-single-order-arrived"),true);P.Next(133);break;}
        if(P.PhaseTime()>5){Fail(*FString::Printf(TEXT("A single deployment order did not walk the fighter (%.0f cm from its slot, queued %d)"),FVector::Dist2D(U->FeetLocation(),Slot),Board.PreparationMoves.Contains(U)?1:0));break;}
        break;}
    case 133:{
        // AUD-7786569: a board this seat does not show takes no walk-in. A move queued while shown is put on its slot
        // once the view leaves, and a move ordered while hidden is placed at once (Godot's formation_motion.settle).
        auto& Board=*S->Boards.at(0);
        AEIUnit* U=nullptr;for(auto& Actor:Board.Actors)if(Actor->Placement.Core.team==0&&Actor->Unit.IsValid()&&!Board.PreparationMoves.Contains(Actor->Unit.Get())){U=Actor->Unit.Get();break;}
        if(!U){Fail(TEXT("No standing deployed fighter for the hidden-board settle"));break;}
        const FVector Home=U->FeetLocation(),Slot=Home+FVector(0,200,0);
        PrepareMove(Board,U,Slot,false);
        if(!Board.PreparationMoves.Contains(U)){Fail(TEXT("A shown board's move was not queued"));break;}
        const int32 Settles=S->HiddenSettles,Watched=S->Watched;const bool Overview=S->bOverview;
        S->Watched=Board.Player+100;S->bOverview=false;
        AdvancePreparation(0.0f);
        const bool bWalkSettled=!Board.PreparationMoves.Contains(U)&&FVector::Dist2D(U->FeetLocation(),Slot)<10&&S->HiddenSettles==Settles+1;
        PrepareMove(Board,U,Home,false);
        const bool bOrderSettled=!Board.PreparationMoves.Contains(U)&&FVector::Dist2D(U->FeetLocation(),Home)<10&&S->HiddenSettles==Settles+2;
        S->Watched=Watched;S->bOverview=Overview;
        if(!bWalkSettled||!bOrderSettled){Fail(*FString::Printf(TEXT("A hidden board's movers were not put on their slots (walk %d, order %d, %.0f cm)"),bWalkSettled?1:0,bOrderSettled?1:0,FVector::Dist2D(U->FeetLocation(),Home)));break;}
        P.Record(this,TEXT("hidden-board-settled"),true);P.Next(13);break;}
    case 139:{auto B=S->Boards.find(0);if(B!=S->Boards.end())P.PausedBoardTime=B->second->Time;Click(TEXT("pause"),140);break;}
    case 140:{if(P.PhaseTime()<.6)return;auto B=S->Boards.find(0);if(!S->bPaused||!GetWorld()->IsPaused()||B==S->Boards.end()||FMath::Abs(B->second->Time-P.PausedBoardTime)>.001){Fail(TEXT("Slate pause did not hold native combat clock"));break;}P.Record(this,TEXT("paused"));Click(TEXT("pause"),141);break;}
    case 141:if(S->bPaused||GetWorld()->IsPaused()){Fail(TEXT("Slate resume left native world paused"));break;}P.Record(this,TEXT("resumed"));P.Next(15);break;
    // Optional real-round presentation tail. Never inject a result or retire/reset the board.
    case 800:{
        auto FX=AEIParticles::Find(this);auto It=S->Boards.find(0);
        if(S->Mode!=0||!FX||It==S->Boards.end()||!It->second||!It->second->bFighting||It->second->Actors.empty()){Fail(TEXT("Finish tail requires a genuine active Expedition board"));break;}
        auto& B=*It->second;auto U=B.Actors.front()->Unit.Get();if(!U||BoardFor(U)!=&B){Fail(TEXT("Finish tail lost genuine native fighter membership"));break;}
        const auto Origin=ei::arena::boardOrigin(0);P.FxFinishOwner=EIArenaFx::Capture(this,{float(Origin.x+20),float(Origin.y+24),.2f},U);
        if(!P.FxFinishOwner.IsLive()){Fail(TEXT("Finish tail has no immutable real board owner"));break;}
        for(int32 I=0;I<2;++I)P.FxFinishIds[I]=FX->SpawnScript(0x2003,{float(Origin.x+20+I*4),float(Origin.y+24),.2f},1);
        if(!P.FxFinishIds[0]||!P.FxFinishIds[1]){Fail(TEXT("Finish tail could not create persistent native emitters"));break;}
        P.Next(801);break;}
    case 801:{
        auto FX=AEIParticles::Find(this);if(!FX){Fail(TEXT("Finish tail particle actor disappeared before combat outcome"));break;}
        for(int32 Id:P.FxFinishIds)if(FX->EffectParticles(Id)<=0){if(P.PhaseTime()>3)Fail(TEXT("Finish tail sources never genuinely emitted"));return;}
        P.Record(this,TEXT("fx-finish-emitting"),true);P.Next(802);break;}
    case 802:{
        auto It=S->Boards.find(0);auto FX=AEIParticles::Find(this);if(It==S->Boards.end()||!It->second||!FX){Fail(TEXT("Finish tail board or particles disappeared"));break;}auto& B=*It->second;
        if(!B.bFinished){if(!B.bFighting){Fail(TEXT("Finish tail reached no real native outcome"));break;}return;}
        int32 Alive[2]{};for(auto& A:B.Actors)if(auto U=A->Unit.Get();U&&U->IsAlive()&&!ei::play::dyingHp(U->HP))++Alive[U->Side==1?0:1];
        const int32 Expected=Alive[0]>0&&Alive[1]==0?0:Alive[1]>0&&Alive[0]==0?1:-1;
        if(S->RoundFinishes<1||B.Damage[0]+B.Damage[1]<=0||int(R->lastResult.get("winner").integer(-2))!=Expected){Fail(TEXT("Finish tail requires real native damage and survivor outcome"));break;}
        for(int32 Id:P.FxFinishIds)if(!FX->HasEffect(Id)){Fail(TEXT("Finish tail erased existing particles at resolution"));return;}
        if (B.FxFinishRemaining < 1.49f){Fail(TEXT("Missed the frame that resolved the real round"));break;}
        P.FxResolvedTime=GetWorld()->GetTimeSeconds();P.Record(this,TEXT("fx-finish-resolved"),true);P.Next(803);break;}
    case 803:Click(TEXT("menu"),804);break;
    case 804:{
        auto FX=AEIParticles::Find(this);if(!FX||!S->bMenu||!GetWorld()->IsPaused()){Fail(TEXT("Finish tail menu did not pause the native world"));break;}
        P.FxPausedTime=GetWorld()->GetTimeSeconds();P.FxPausedTicks=FX->Ticks;
        for(int32 Id:P.FxFinishIds)if(!FX->HasEffect(Id)){Fail(TEXT("Finish tail expired before paused observation"));return;}
        P.Record(this,TEXT("fx-finish-paused"),true);P.Next(805);break;}
    case 805:{
        if(P.PhaseTime()<.45)return;auto FX=AEIParticles::Find(this);
        if(!FX||!S->bMenu||!GetWorld()->IsPaused()||FMath::Abs(GetWorld()->GetTimeSeconds()-P.FxPausedTime)>.001||FX->Ticks!=P.FxPausedTicks){Fail(TEXT("Finish tail simulation age advanced while paused"));break;}
        for(int32 Id:P.FxFinishIds)if(!FX->HasEffect(Id)){Fail(TEXT("Finish tail deleted paused particles"));return;}
        P.Record(this,TEXT("fx-finish-pause-held"));P.Next(806);break;}
    case 806:Click(TEXT("menu/menu"),807);break;
    case 807:if(S->bMenu||GetWorld()->IsPaused()){Fail(TEXT("Finish tail Continue left the world paused"));break;}P.Record(this,TEXT("resumed"));P.Next(808);break;
    case 808:{
        if(GetWorld()->GetTimeSeconds()-P.FxResolvedTime<1.55)return;
        auto FX=AEIParticles::Find(this);auto It=S->Boards.find(0);
        if(!FX||It==S->Boards.end()||!It->second||!P.FxFinishOwner.Matches(FEIArenaFxOwner(GetWorld(),It->second->Map.Get(),It->second->FxGeneration,It->second->Player))){Fail(TEXT("Finish tail probe crossed real board retirement or generation"));break;}
        P.FxFinishViolation=false;for(int32 Id:P.FxFinishIds)P.FxFinishViolation|=FX->HasEffect(Id);
        P.Record(this,TEXT("fx-finish-deadline"),true);P.Next(809);break;}
    case 809:
        // Ready() waits for the actual deadline screenshot callback before any terminal check.
        if(P.FxFinishViolation){Fail(TEXT("Existing board particles outlived source1.5simulation-second finish tail"));break;}
        P.FxFinishComplete=true;P.Next(15);break;
    case 15:{bool Active=false;for(auto& B:S->Boards)if(B.second&&B.second->bFighting)Active=true;if(Active)return;
        if(S->RoundFinishes<1){Fail(TEXT("No native outcome"));break;}auto It=S->Boards.find(0);if(It==S->Boards.end()){Fail(TEXT("No human native board"));break;}
        auto& B=*It->second;P.NativeDamage=float(B.Damage[0]+B.Damage[1]);P.NativeWinner=int(R->lastResult.get("winner").integer(-2));
        for(auto& A:B.Actors)if(auto U=A->Unit.Get();U&&U->IsAlive()&&!ei::play::dyingHp(U->HP))++P.NativeAlive[U->Side==1?0:1];
        const int Expected=P.NativeAlive[0]>0&&P.NativeAlive[1]==0?0:P.NativeAlive[1]>0&&P.NativeAlive[0]==0?1:-1;
        if(P.NativeDamage<=0||P.NativeWinner!=Expected){Fail(TEXT("Native result disagrees with real damage/survivors"));break;}
        // FinishBoard refreshes the widget tree earlier in this game tick.
        // Yield through Ready(), then require its actual laid-out safe rect.
        P.Next(151);break;}
    case 151:if(!S->Screen->BattleAreaPixels().IsSet())return;
        P.Record(this,TEXT("native-outcome"),true);P.Next(16);break;
    case 16:Click(TEXT("menu"),17);break;
    case 17:Click(TEXT("menu/save"),18);break;
    case 18:P.SavedGold=R->gold;P.SavedWave=R->wave;P.SavedArmy=int(R->army.size());P.Record(this,TEXT("saved"));Click(TEXT("menu/new"),19);break;
    case 19:Click(TEXT("continue"),20);break;
    case 20:if(!R||R->gold!=P.SavedGold||R->wave!=P.SavedWave||int(R->army.size())!=P.SavedArmy){Fail(TEXT("Continue changed saved army/gold/wave"));break;}P.Record(this,TEXT("continued"));P.Next(21);break;
    case 21:Click(TEXT("menu"),22);break;
    case 22:Click(TEXT("menu/new"),23);break;
    case 23:if(!P.EquipmentSave(this)){Fail(TEXT("Equipment preparation fixture failed production restore validation"));break;}P.Record(this,TEXT("fixture-installed"));P.Next(24);break;
    case 24:Click(TEXT("continue"),25);break;
    case 25:Click(TEXT("buy/0"),26);break;
    case 26:if(!R->unit(1)||R->unit(1)->rank!=1){Fail(TEXT("Third actual purchase did not merge the army copies"));break;}P.Record(this,TEXT("merged"),true);P.Next(27);break;
    case 27:Click(TEXT("item/1"),28);break;
    case 28:Click(TEXT("unit/1"),29);break;
    case 29:if(R->itemFor(1)!="vitality"){Fail(TEXT("Actual item/creature clicks did not equip"));break;}P.Record(this,TEXT("equipped"),true);P.Next(30);break;
    // After the equip the pointer rests where case 27 clicked; a creature that walks under it opens its rail, which
    // covers the tray (pkg-20261208e: the package runs past t.MaxFPS, so the 0.25 s hover delay passed before this
    // click and item/1 had no place to click). As a player moving to the tray, the probe parks its pointer on the item
    // and drops that rail first (case 80, CL-588).
    case 30:if(auto At=S->Screen->WidgetCentre(TEXT("item/1")))S->Screen->SetTestPointer(*At);
        S->Screen->ClearSelectionUi();Click(TEXT("item/1"),31);break;
    case 31:Click(TEXT("unequip"),32);break;
    case 32:if(!R->itemFor(1).empty()){Fail(TEXT("Unequip left item on the creature"));break;}P.Record(this,TEXT("unequipped"));S->Screen->ClearTestPointer();P.Next(S->Mode?80:33);break;  // the pointer case 30 parked goes
    // The rival's board from case 24's Continue may still be queued (PendingBoards); its creature is hovered at 82.
    // CL-588: after the unequip the pointer rests where the tray's 'Return to stash' row was, now over the field; a
    // creature there opens its rail, which covers the standings (as Godot's _hover_inspector), so watch/1 has no place
    // to click. The probe parks its pointer on the standings and drops that rail first, as a player moving there would.
    case 80:if(!S->PendingBoards.IsEmpty()&&P.PhaseTime()<20)break;
        if(auto At=S->Screen->WidgetCentre(TEXT("watch/1")))S->Screen->SetTestPointer(*At);
        else S->Screen->SetTestPointer(S->Screen->GetCachedGeometry().LocalToAbsolute(FVector2D(8.0,S->Screen->GetCachedGeometry().GetLocalSize().Y*.5)));  // the sidebar
        S->Screen->ClearSelectionUi();P.Next(85);break;
    case 85:Click(TEXT("watch/1"),81);break;
    case 81:S->Screen->ClearTestPointer();Click(TEXT("unit/1"),82);break;
    // The rival's creature, hovered: Godot's own items stay on the player's tray.
    case 82:
    {
        auto Board = S->Boards.find(S->Watched);
        auto* View = GetWorld()->GetGameViewport();
        auto* PC = GetWorld()->GetFirstPlayerController();
        if (Board != S->Boards.end() && Board->second && View && View->GetGameViewportWidget() && PC)
        {
            for (const auto& Actor : Board->second->Actors)
            {
                auto* Unit = Actor->Unit.Get();
                if (!Unit || Actor->Placement.Core.team != 0 || Actor->Placement.Core.uid != 1) continue;
                if (S->Screen->HoverUnit() == Unit && S->Screen->TestButton(TEXT("rivalitem/1")))
                {
                    FJsonObject Fields;
                    S->Screen->Fields(Fields);
                    if (Fields.GetStringField(TEXT("arena_rail")) == FString::Printf(TEXT("world:%u"), Unit->GetUniqueID()))
                    {
                        P.Record(this, TEXT("rival-equipment"), true);
                        P.Next(83);
                        return;
                    }
                }
                FVector2D Size;
                View->GetViewportSize(Size);
                FBox2D Bounds(ForceInit);
                if (Size.X > 0 && Size.Y > 0 && FigureScreenRect(PC, Unit->Figure, Bounds))
                {
                    const auto& Geometry = View->GetGameViewportWidget()->GetCachedGeometry();
                    auto HoverAt = [&](const FVector2D& Point)
                    {
                        if (PickArenaUnit(Point.X, Point.Y) != Unit) return false;
                        S->Screen->SetTestPointer(Geometry.LocalToAbsolute(Point / Size * Geometry.GetLocalSize()));
                        return true;
                    };
                    // In Astral the figures overlap. A player can also point at the wolf's health bar.
                    FBox Head(ForceInit);
                    bool HasHead = false;
                    float Height = 180.f;
                    Unit->Figure->RenderedHeadBounds(Head, HasHead, Height);
                    FVector Top = Unit->FeetLocation();
                    Top.Z = Head.IsValid ? Head.Max.Z : Top.Z + Height;
                    FVector2D Marker;
                    if (PC->ProjectWorldLocationToScreen(Top, Marker, true))
                    {
                        Marker.Y -= ei::arena::ui::MarkerRaise * ei::arena::ui::hudScale(Size.X, Size.Y);
                        if (HoverAt(Marker)) break;
                    }
                    HoverAt(Bounds.GetCenter());
                }
                break;
            }
        }
        if (P.PhaseTime() > 10) Fail(TEXT("Rival wolf's equipment inspector did not open"));
        break;
    }
    case 83:S->Screen->ClearTestPointer();Click(TEXT("home"),33);break;
    case 33:Click(TEXT("unit/1"),330);break;
    case 330:Click(TEXT("sell"),331);break;
    case 331:if(R->unit(1)){Fail(TEXT("Sell left selected creature in army"));break;}P.Record(this,TEXT("sold"));Click(TEXT("undo"),332);break;
    case 332:if(!R->unit(1)||R->unit(1)->rank!=1){Fail(TEXT("Undo did not restore sold creature"));break;}P.Record(this,TEXT("sale-undone"));P.TrainingBefore=R->training;Click(TEXT("train"),333);break;
    case 333:if(R->training<=P.TrainingBefore){Fail(TEXT("Train did not grant company XP"));break;}P.Record(this,TEXT("trained"));Click(TEXT("unit/1"),34);break;
    case 34:Click(TEXT("bench"),350);break;
    case 350:if(!R->unit(1)||R->unit(1)->deployed){Fail(TEXT("Bench button did not withdraw selected creature"));break;}Click(TEXT("unit/1"),354);break;
    case 354:Click(TEXT("reserve/2"),351);break;
    case 351:if(!R->unit(1)||R->unit(1)->benchSlot.value_or(-1)!=2){Fail(TEXT("Reserve slot click did not move reserve"));break;}P.Record(this,TEXT("reserve-moved"));Click(TEXT("unit/1"),352);break;
    case 352:Click(TEXT("reserve/0"),353);break;
    case 353:Click(TEXT("unit/1"),35);break;
    case 35:{if(!R->unit(1)||R->unit(1)->deployed){Fail(TEXT("Bench button did not reserve the selected creature"));break;}
        auto Point=ei::arena::boardWorld(0,{26,32});FVector2D Pixel;auto PC=GetWorld()->GetFirstPlayerController();
        if(!PC->ProjectWorldLocationToScreen(FVector(Point.x*100,-Point.y*100,0),Pixel,true)){Fail(TEXT("Deployment point not projected"));break;}
        PC->SetMouseLocation(FMath::RoundToInt(Pixel.X),FMath::RoundToInt(Pixel.Y));PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton,IE_Pressed,1));P.WorldPressed=true;P.Next(36);break;}
    case 36:if(!R->unit(1)||!R->unit(1)->deployed){if(P.PhaseTime()>5)Fail(TEXT("Controller field input did not deploy the reserve"));break;}P.Record(this,TEXT("deployed"),true);P.Next(37);break;
    case 37:Click(TEXT("menu"),38);break;
    case 38:Click(TEXT("menu/save"),39);break;
    case 39:P.Record(this,P.Layout?TEXT("layout-saved"):TEXT("fixture-saved"));P.CompleteOnRetire=true;Click(TEXT("menu/mainmenu"),40);break;
    case 40:if(P.PhaseTime()>10)Fail(TEXT("Main menu input did not retire the arena world"));break;
    case 47:Click(TEXT("watch/1"),48);break;
    case 48:{auto& Rival=static_cast<ei::arena::Tournament*>(R)->company(1);if(Rival.army.empty()){if(P.PhaseTime()>5)Fail(TEXT("Native rival army never appeared"));break;}Click(FString::Printf(TEXT("unit/%d"),Rival.army.front().uid),49);break;}
    case 49:{if(S->SelectedPlayer!=1||S->Watched!=1){Fail(TEXT("Rival inspection crossed player identity"));break;}auto Own=S->Boards.find(0),Other=S->Boards.find(1);
        // Bot companies may already have reserve entries before their timed
        // formation update creates deployed native actors. Sample scope only
        // after both genuine boards are ready; an empty board is not aliasing.
        if(Own==S->Boards.end()||Other==S->Boards.end()||Own->second->Actors.empty()||Other->second->Actors.empty()){
            if(P.PhaseTime()>5)Fail(TEXT("Native arena boards never deployed actors for the scope check"));break;
        }
        auto OwnUnit=Own->second->Actors.front()->Unit.Get(),OtherUnit=Other->second->Actors.front()->Unit.Get();
        if(!OwnUnit||!OtherUnit||BoardFor(OwnUnit)!=Own->second.get()||BoardFor(OtherUnit)!=Other->second.get()||CanScope(OwnUnit,OtherUnit)){
            Fail(TEXT("Native arena boards share combat scope"));break;
        }
        P.Record(this,TEXT("rival-inspected"),true);P.Next(P.EscapeProbe?4920:P.WikiProbe?4930:490);break;}
    // The selected real rival is legitimate in the ordinary scouting view.
    // Do not depend on selection surviving the source show-all transition.
    case 4920:Click(TEXT("menu"),4921);break;
    case 4921:
        if(!S->bMenu||S->bOverview||S->Watched!=1||S->Selected<=0||S->SelectedPlayer!=1){Fail(TEXT("No prior rival selection for the menu Escape probe"));break;}
        P.EscapeSelected=S->Selected;P.EscapePlayer=S->SelectedPlayer;P.EscapeItem=S->PickedItem;
        P.Record(this,TEXT("rival-menu"),true);P.Next(4922);break;
    case 4922:
        // Exactly one ordinary Slate Escape, also used by the pad bridge.
        FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Escape,FModifierKeysState(),0,false,0,0));
        FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Escape,FModifierKeysState(),0,false,0,0));++P.Keys;P.Next(4923);break;
    case 4923:
        if(S->bMenu){Fail(TEXT("One Escape did not close the rival menu"));break;}
        if(S->bOverview||S->Watched!=1||S->Selected!=P.EscapeSelected||S->SelectedPlayer!=P.EscapePlayer||S->PickedItem!=P.EscapeItem){Fail(TEXT("Rival menu Escape changed the underlying selection"));break;}
        P.EscapeComplete=true;P.Record(this,TEXT("rival-escape-closed"));P.Next(490);break;
    // AUD-4ee5a66: the configured wiki key in Trials, as one ordinary Slate key (an empty pointer: the wiki's home page).
    case 4930:{
        const TArray<FKey> Keys=AEIPlayerController::OptionKeysNow(TEXT("wiki_context"));
        if(Keys.IsEmpty()){Fail(TEXT("No wiki key is configured"));break;}
        if(EIWiki::Up(GetWorld())){Fail(TEXT("The wiki was already up"));break;}
        P.WikiKey=Keys[0];P.WikiWatched=S->Watched;P.WikiSelected=S->Selected;
        P.Record(this,TEXT("wiki-before"));
        FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(P.WikiKey,FModifierKeysState(),0,false,0,0));
        FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(P.WikiKey,FModifierKeysState(),0,false,0,0));++P.Keys;P.Next(4931);break;}
    case 4931:
        if(!EIWiki::Up(GetWorld())){if(P.PhaseTime()>3)Fail(TEXT("The wiki key opened nothing in Trials"));break;}
        P.Record(this,TEXT("wiki-opened"));
        FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(P.WikiKey,FModifierKeysState(),0,false,0,0));
        FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(P.WikiKey,FModifierKeysState(),0,false,0,0));++P.Keys;P.Next(4932);break;
    case 4932:
        if(EIWiki::Up(GetWorld())){if(P.PhaseTime()>3)Fail(TEXT("The wiki key did not close the wiki"));break;}
        if(S->Watched!=P.WikiWatched||S->Selected!=P.WikiSelected){Fail(TEXT("The wiki's close changed the board"));break;}
        P.WikiComplete=true;P.Record(this,TEXT("wiki-closed"));P.Next(490);break;
    case 490:
        P.AORestoreProbe=FParse::Param(FCommandLine::Get(),TEXT("EIArenaAORestoreProbe"));
        if(P.AORestoreProbe)if(auto Camera=ArenaCamera->GetCameraComponent()){
            P.AOOriginalOverride=Camera->PostProcessSettings.bOverride_LumenAmbientOcclusionIntensity;
            P.AOOriginalIntensity=Camera->PostProcessSettings.LumenAmbientOcclusionIntensity;
            Camera->PostProcessSettings.bOverride_LumenAmbientOcclusionIntensity=true;
            Camera->PostProcessSettings.LumenAmbientOcclusionIntensity=.37f;
        }
        Click(TEXT("overview"),501);break;
    case 501:if(!S->bOverview||S->Selected||S->PickedItem||S->SelectedPlayer!=0){Fail(TEXT("Overview transition did not clear scouting selection"));break;}P.Record(this,TEXT("overview"),true);P.Next(5010);break;
    // Explicit diagnostic launch only. Keep the overview for the profiler's
    // next rendered frame before any menu or board input can change it.
    case 5010:if(FParse::Param(FCommandLine::Get(),TEXT("EIArenaProfileGpu")))GetWorld()->GetFirstPlayerController()->ConsoleCommand(TEXT("profilegpu"),true);P.Next(5011);break;
    case 5011:Click(TEXT("menu"),5012);break;
    case 5012:if(!S->bMenu||!S->bOverview){Fail(TEXT("Overview menu did not open in place"));break;}P.Record(this,TEXT("overview-menu"),true);P.Next(5013);break;
    case 5013:Click(TEXT("menu/menu"),5014);break;
    case 5014:if(S->bMenu||!S->bOverview){Fail(TEXT("Overview menu did not resume the same overview"));break;}P.Record(this,TEXT("overview-menu-resumed"));P.Next(P.RenderDiagnostic?510:502);break;
    // Opt-in visual diagnosis only. Each mutation and screenshot is separated
    // by actual frames; restore the original runtime flags/lens after each
    // variant and on any early failure. No player option or scene default changes.
    case 510:P.BeginRenderDiagnostic(this);if(auto View=GetWorld()->GetGameViewport())View->EngineShowFlags.SetGlobalIllumination(false);P.DiagnosticStep=TEXT("NoGI");P.Next(511);break;
    case 511:if(P.PhaseTime()<1)return;P.Record(this,TEXT("diag-no-gi"),true);P.Next(512);break;
    case 512:P.RestoreRenderDiagnostic(this);if(auto View=GetWorld()->GetGameViewport())View->EngineShowFlags.SetAmbientOcclusion(false);P.DiagnosticStep=TEXT("NoAO");P.Next(513);break;
    case 513:if(P.PhaseTime()<1)return;P.Record(this,TEXT("diag-no-ao"),true);P.Next(514);break;
    case 514:P.RestoreRenderDiagnostic(this);if(auto View=GetWorld()->GetGameViewport())View->EngineShowFlags.SetDynamicShadows(false);P.DiagnosticStep=TEXT("NoDynamicShadows");P.Next(515);break;
    case 515:if(P.PhaseTime()<1)return;P.Record(this,TEXT("diag-no-shadows"),true);P.Next(516);break;
    case 516:P.RestoreRenderDiagnostic(this);if(auto Post=P.DiagnosticPost.Get()){Post->Settings.bOverride_ToneCurveAmount=true;Post->Settings.ToneCurveAmount=1;}P.DiagnosticStep=TEXT("Filmic");P.Next(517);break;
    case 517:if(P.PhaseTime()<1)return;P.Record(this,TEXT("diag-filmic"),true);P.Next(518);break;
    case 518:P.RestoreRenderDiagnostic(this);if(auto Surround=S->Surround.Get())Surround->SetAffectsIndirectLighting(true);P.DiagnosticStep=TEXT("ParticipatingGI");P.Next(519);break;
    case 519:if(P.PhaseTime()<2)return;P.Record(this,TEXT("diag-participating-gi"),true);P.Next(520);break;
    case 520:P.RestoreRenderDiagnostic(this);if(P.DiagnosticScreenTraces)P.DiagnosticScreenTraces->Set(0,ECVF_SetByTemp,FName(TEXT("EIArenaRenderDiagnostic")));P.DiagnosticStep=TEXT("NoScreenTraces");P.Next(521);break;
    case 521:if(P.PhaseTime()<1)return;P.Record(this,TEXT("diag-no-screen-traces"),true);P.Next(522);break;
    case 522:P.RestoreRenderDiagnostic(this);P.DiagnosticFlags.Reset();P.DiagnosticPost.Reset();P.DiagnosticIndirect.Reset();P.DiagnosticScreenTraces=nullptr;P.Next(502);break;
    case 502:{
        // Source _map_player rejects the outside of the complete192m square.
        // Route genuine controller input, after the overview screenshot frame.
        FVector2D Pixel;auto PC=GetWorld()->GetFirstPlayerController();
        if(!PC->ProjectWorldLocationToScreen(FVector(-800,-9600,0),Pixel,true)){Fail(TEXT("Outside overview point not projected"));break;}
        PC->SetMouseLocation(FMath::RoundToInt(Pixel.X),FMath::RoundToInt(Pixel.Y));PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton,IE_Pressed,1));P.WorldPressed=true;P.Next(503);break;}
    case 503:{
        if(!S->bOverview){Fail(TEXT("Outside overview click chose a board"));break;}
        auto Point=ei::arena::boardWorld(1,{32,32});FVector2D Pixel;auto PC=GetWorld()->GetFirstPlayerController();
        if(!PC->ProjectWorldLocationToScreen(FVector(Point.x*100,-Point.y*100,0),Pixel,true)){Fail(TEXT("Overview rival point not projected"));break;}
        PC->SetMouseLocation(FMath::RoundToInt(Pixel.X),FMath::RoundToInt(Pixel.Y));PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton,IE_Pressed,1));P.WorldPressed=true;P.Next(504);break;}
    case 504:if(S->bOverview||S->Watched!=1||S->Selected||S->PickedItem||S->SelectedPlayer!=1){Fail(TEXT("Overview field click did not choose a clean rival board"));break;}P.Record(this,TEXT("overview-picked"),true);P.Next(505);break;
    case 505:
        if(P.AORestoreProbe)if(auto Camera=ArenaCamera->GetCameraComponent()){
            if(!Camera->PostProcessSettings.bOverride_LumenAmbientOcclusionIntensity||!FMath::IsNearlyEqual(Camera->PostProcessSettings.LumenAmbientOcclusionIntensity,.37f)){Fail(TEXT("Overview did not restore prior camera AO override"));break;}
            Camera->PostProcessSettings.bOverride_LumenAmbientOcclusionIntensity=P.AOOriginalOverride;
            Camera->PostProcessSettings.LumenAmbientOcclusionIntensity=P.AOOriginalIntensity;
        }
        Click(TEXT("overview"),506);break;
    case 506:if(!S->bOverview){Fail(TEXT("Overview did not reopen after a field choice"));break;}Click(TEXT("watch/0"),50);break;
    case 50:if(S->Watched!=0||S->bOverview){Fail(TEXT("Return button did not restore home board"));break;}P.Next(P.FxHiddenProbe?1200:P.FxHazardProbe?900:P.FxResetProbe?690:P.Layout?37:12);break;
    // Separate logical-carrier regression. A real UI pause freezes geometry;
    // scouting changes display only, never membership or attachment eligibility.
    case 1200:
        if(!P.Layout||S->Mode!=1||S->bPaused||S->bMenu){Fail(TEXT("Hidden carrier probe requires ordinary Mode1 scouting"));break;}
        Click(TEXT("watch/1"),1201);break;
    case 1201:{
        if(!R||R->stage!="prepare"||S->Watched!=1||S->bOverview){Fail(TEXT("Hidden carrier scouting preparation window expired"));break;}
        auto& League=static_cast<ei::arena::Tournament&>(*R);auto B=S->Boards.find(1);auto FX=AEIParticles::Find(this);
        if(!League.botPlans[0].done||B==S->Boards.end()||!B->second||B->second->Actors.empty()){if(P.PhaseTime()>15)Fail(TEXT("Hidden carrier requires stable real rival preparation"));break;}
        P.HiddenBone=AEIParticles::DefaultBone(0x2003);AEIUnit* Carrier=nullptr;FVector Point;
        for(const auto& A:B->second->Actors)if(auto U=A->Unit.Get();U&&U->IsAlive()&&BoardFor(U)==B->second.get()&&U->Figure&&!P.HiddenDisplay(U)&&U->BonePoint(P.HiddenBone,Point)){Carrier=U;break;}
        if(!FX||!Carrier){Fail(TEXT("Hidden carrier has no genuine visible native bone geometry"));break;}
        P.HiddenUnit=Carrier;const auto Origin=ei::arena::boardOrigin(1);
        P.HiddenOwner=EIArenaFx::Capture(this,{float(Origin.x+12),float(Origin.y+12),.2f},Carrier);
        if(!P.HiddenMembership(this)||!P.HiddenOwner.IsLive()){Fail(TEXT("Hidden carrier did not retain real rival ownership"));break;}
        Click(TEXT("pause"),1202);break;}
    case 1202:{
        auto U=P.HiddenUnit.Get();auto FX=AEIParticles::Find(this);
        if(!P.HiddenMembership(this)||!FX||!U->Figure||P.HiddenDisplay(U)||!S->bPaused||!GetWorld()->IsPaused()){Fail(TEXT("Hidden carrier visible paused precondition changed"));break;}
        P.HiddenVisibleQuery=U->BonePoint(P.HiddenBone,P.HiddenVisiblePoint);P.HiddenActorPoint=U->GetActorLocation();
        TArray<USceneComponent*> CarrierParts;U->Figure->GetChildrenComponents(true,CarrierParts);
        for(auto Child:CarrierParts)if(auto Part=Cast<UStaticMeshComponent>(Child)){P.HiddenParts.Add(Part);P.HiddenMasks.Add(Part->GetVisibleFlag());}
        FVector Head;float Radius=0;
        if(!P.HiddenMasksMatch()||!P.HiddenDrawFlags(false)||!P.HiddenHelpers(U,P.HiddenCentre,P.HiddenBody,P.HiddenBox)
            ||!U->Figure->PartPoint(TEXT("hd"),Head,Radius)||U->Figure->SeveredMask()!=0){Fail(TEXT("Hidden carrier requires genuine intact authored head and trunk controls"));break;}
        const auto Origin=ei::arena::boardOrigin(1);const ei::Vec3 At{float(Origin.x+12),float(Origin.y+12),.2f};
        P.HiddenVisibleId=FX->SpawnScript(0x2003,At,1);P.HiddenCandidateId=FX->SpawnScript(0x2003,At,1);
        P.HiddenVisibleAttach=P.HiddenVisibleId&&FX->AttachEffect(P.HiddenVisibleId,U);P.HiddenNullRejected=!FX->AttachEffect(P.HiddenCandidateId,nullptr);
        if(!P.HiddenVisibleQuery||!P.HiddenVisibleAttach||!P.HiddenNullRejected||!P.HiddenCandidateId){Fail(TEXT("Hidden carrier visible control or invalid-carrier control failed"));break;}
        P.HiddenPausedSim=GetWorld()->GetTimeSeconds();P.HiddenPausedTicks=FX->Ticks;
        P.Record(this,TEXT("fx-hidden-visible"),true);P.Next(1203);break;}
    case 1203:Click(TEXT("home"),1204);break;
    case 1204:{
        auto U=P.HiddenUnit.Get();auto FX=AEIParticles::Find(this);
        if(!P.HiddenMembership(this)||!FX||!U->Figure||S->Watched!=0||S->bOverview||!P.HiddenDisplay(U)||!S->bPaused||!GetWorld()->IsPaused()||FMath::Abs(GetWorld()->GetTimeSeconds()-P.HiddenPausedSim)>.001||FX->Ticks!=P.HiddenPausedTicks||(U->GetActorLocation()-P.HiddenActorPoint).Size()>.001){Fail(TEXT("Hidden carrier display changed its paused actor or ownership"));break;}
        P.HiddenQuery=U->BonePoint(P.HiddenBone,P.HiddenAfterPoint);P.HiddenAttach=FX->AttachEffect(P.HiddenCandidateId,U);
        FVector Centre,Body,Box;
        const bool Helpers=P.HiddenHelpers(U,Centre,Body,Box);
        P.HiddenHelperError=Helpers?FMath::Max3((Centre-P.HiddenCentre).Size(),(Body-P.HiddenBody).Size(),(Box-P.HiddenBox).Size()):1e9;
        P.FxHiddenViolation=!P.HiddenQuery||!P.HiddenAttach||!P.HiddenMasksMatch()||!P.HiddenDrawFlags(true)||P.HiddenHelperError>.001||(P.HiddenAfterPoint-P.HiddenVisiblePoint).Size()>.001||!FX->HasEffect(P.HiddenVisibleId)||!FX->HasEffect(P.HiddenCandidateId);
        P.Record(this,TEXT("fx-hidden-observed"),true);P.Next(1205);break;}
    case 1205:
        if(P.FxHiddenViolation){Fail(TEXT("Hidden board display state rejected existing native carrier geometry"));break;}
        Click(TEXT("pause"),1206);break;
    case 1206:{
        auto U=P.HiddenUnit.Get();auto FX=AEIParticles::Find(this);
        if(!P.HiddenMembership(this)||!FX||!U->Figure||!P.HiddenDisplay(U)||S->bPaused||GetWorld()->IsPaused()){Fail(TEXT("Hidden carrier lost its real owner while resuming"));break;}
        if(FX->EffectParticles(P.HiddenCandidateId)<=0){if(P.PhaseTime()>3)Fail(TEXT("Hidden attached native source did not genuinely emit after resume"));break;}
        P.Record(this,TEXT("fx-hidden-emitting"),true);P.Next(1207);break;}
    case 1207:{
        auto U=P.HiddenUnit.Get();if(!P.HiddenMembership(this)||!U->Figure||!P.HiddenDisplay(U)){Fail(TEXT("Hidden authored-mask fixture lost its member"));break;}
        // A temporary authored severing mask, restored in this same tick. No
        // health/body edit or manual display/transform override is involved.
        const int32 Old=U->Figure->SeveredMask();FVector Point;float Radius=0;
        const bool HeadBefore=U->Figure->PartPoint(TEXT("hd"),Point,Radius);
        P.HiddenNoThrow=U->Figure->SetSevered(Old|1,true,FVector::ForwardVector)==0;
        P.HiddenSeveredRejected=!U->Figure->PartPoint(TEXT("hd"),Point,Radius);
        P.HiddenBodyRetained=U->Figure->PartPoint(TEXT("bd"),Point,Radius);
        const bool StayedHidden=P.HiddenDrawFlags(true);U->Figure->SetSevered(Old,false);
        P.HiddenMaskControl=HeadBefore&&P.HiddenNoThrow&&P.HiddenSeveredRejected&&P.HiddenBodyRetained&&StayedHidden
            &&P.HiddenMasksMatch()&&P.HiddenDrawFlags(true)&&U->Figure->PartPoint(TEXT("hd"),Point,Radius);
        if(!P.HiddenMaskControl){Fail(TEXT("View-hidden authored severing changed masks or threw a rendered limb"));break;}
        P.Record(this,TEXT("fx-hidden-masks"),true);P.Next(1208);break;}
    case 1208:Click(TEXT("watch/1"),1209);break;
    case 1209:{
        auto U=P.HiddenUnit.Get();FVector Point,Centre,Body,Box;
        if(!P.HiddenMembership(this)||S->Watched!=1||P.HiddenDisplay(U)||!P.HiddenMasksMatch()||!P.HiddenDrawFlags(false)
            ||!U->BonePoint(P.HiddenBone,Point)||!P.HiddenHelpers(U,Centre,Body,Box)){Fail(TEXT("Reveal lost authored geometry or retained a hidden display flag"));break;}
        P.Record(this,TEXT("fx-hidden-revealed"),true);P.Next(1210);break;}
    case 1210:Click(TEXT("home"),1211);break;
    case 1211:{
        auto U=P.HiddenUnit.Get();FVector Point;
        if(!P.HiddenMembership(this)||S->Watched!=0||!P.HiddenDisplay(U)||!P.HiddenMasksMatch()||!P.HiddenDrawFlags(true)
            ||!U->BonePoint(P.HiddenBone,Point)){Fail(TEXT("Repeated Home lost authored geometry or display isolation"));break;}
        P.Record(this,TEXT("fx-hidden-rehidden"),true);P.Next(1212);break;}
    case 1212:P.FxHiddenComplete=true;P.Next(37);break;
    // Separate opt-in stronger lifecycle fixture; accepted tail/reset paths stay unchanged.
    case 900:
        if(!P.Layout||S->Mode!=1){Fail(TEXT("Persistent hazard fixture requires explicit Mode1 layout"));break;}
        Click(TEXT("menu"),901);break;
    case 901:Click(TEXT("menu/new"),902);break;
    case 902:
        // New game deliberately saves the current company. Install the detached
        // fixture only after that real autosave, matching EquipmentSave below.
        if(!S->bLanding||!P.HazardSave(this)){Fail(TEXT("Persistent hazard preparation fixture failed production readback"));break;}
        P.Record(this,TEXT("fx-hazard-fixture-saved"));P.Next(9021);break;
    case 9021:Click(TEXT("continue"),903);break;
    case 903:{
        // Continue queues the boards (BuildBoards -> PendingBoards), as case 7 waits for; a packaged game builds them later.
        if(!S->PendingBoards.IsEmpty()&&P.PhaseTime()<20)break;
        auto FX=AEIParticles::Find(this);auto A=S->Boards.find(0),B=S->Boards.find(1);
        if(!R||R->stage!="prepare"||!FX||A==S->Boards.end()||B==S->Boards.end()||!A->second||!B->second){Fail(TEXT("Persistent hazard fixture did not reload real boards"));break;}
        auto Recruit=R->unit(1);auto ForeignRecruit=static_cast<ei::arena::Tournament&>(*R).company(1).unit(1);
        if(!Recruit||Recruit->family!=21||Recruit->prototype!="willowispm1"||!ForeignRecruit||ForeignRecruit->family!=12){Fail(TEXT("Continue overwrote the validated persistent hazard recruits"));break;}
        AEIUnit* Wisp=nullptr;for(const auto& Actor:A->second->Actors)if(auto U=Actor->Unit.Get();U&&U->IsAlive()&&U->Figure&&U->Figure->Template().Equals(TEXT("unmowi"),ESearchCase::IgnoreCase))Wisp=U;
        if(!Wisp||BoardFor(Wisp)!=A->second.get()||P.HazardWillows(this)!=1||FX->NumWisps()!=1){if(P.PhaseTime()>5){FVector Bone;const bool bBone=Wisp&&Wisp->BonePoint(0,Bone);int32 Parts=0,Meshes=0,Visible=0,Hidden=0;
            if(Wisp&&Wisp->Figure)for(const auto& Part:Wisp->Figure->Parts())if(Part){++Parts;Meshes+=Part->GetStaticMesh()?1:0;Visible+=Part->GetVisibleFlag()?1:0;Hidden+=Part->bHiddenInGame?1:0;}
            Fail(*FString::Printf(TEXT("One genuine living member willowisp must acquire its automatic stars (wisp %d, own board %d, willows %d, stars %d, bone %d, fx ticks %d, add %d, parts %d, meshes %d, visible %d, hidden %d)"),
            Wisp?1:0,Wisp&&BoardFor(Wisp)==A->second.get()?1:0,P.HazardWillows(this),FX->NumWisps(),bBone?1:0,FX->Ticks,Wisp&&FX->AddWisp(Wisp)?1:0,Parts,Meshes,Visible,Hidden));}break;}
        P.HazardWisp=Wisp;const auto Home=ei::arena::boardOrigin(0),Other=ei::arena::boardOrigin(1);
        const ei::Vec3 OwnAt{float(Home.x+20),float(Home.y+24),.2f},ForeignAt{float(Other.x+12),float(Other.y+12),.2f};
        P.HazardOwn=EIArenaFx::Capture(this,OwnAt,Wisp);P.HazardForeign=EIArenaFx::Capture(this,ForeignAt);
        if(!P.HazardIdentities(this)||!P.HazardOwn.IsLive()||!P.HazardForeign.IsLive()||P.HazardOwn.Matches(P.HazardForeign)||FX->NumHazes()!=0){Fail(TEXT("Persistent hazard requires distinct real owners and no unrelated haze"));break;}
        FX->AddHaze(OwnAt,1);FX->AddHaze(ForeignAt,1);P.HazardForeignId=FX->SpawnScript(0x2003,ForeignAt,1);
        if(FX->NumHazes()!=2||!P.HazardForeignId){Fail(TEXT("Persistent owner and foreign hazards did not genuinely spawn"));break;}
        P.Record(this,TEXT("fx-hazard-born"),true);P.Next(904);break;}
    case 904:if(S->Speed!=1)Click(TEXT("speed"),904);else P.Next(905);break;
    case 905:if(P.Click(this,TEXT("start"))){P.HazardStartSim=GetWorld()->GetTimeSeconds();P.Next(906);}else if(P.PhaseTime()>5)Fail(TEXT("Persistent hazard real start button unavailable"));break;
    case 906:{
        auto A=S->Boards.find(0),B=S->Boards.find(1);auto FX=AEIParticles::Find(this);
        if(!P.HazardIdentities(this)||!FX||S->RoundStarts<1||!A->second->bFighting||!B->second->bFighting||FX->NumHazes()!=2||FX->NumWisps()!=1){Fail(TEXT("Persistent hazards require two real active native fights"));break;}
        P.Record(this,TEXT("fx-hazard-fighting"),true);P.Next(907);break;}
    case 907:{
        auto A=S->Boards.find(0),B=S->Boards.find(1);auto FX=AEIParticles::Find(this);
        if(!P.HazardIdentities(this)||!FX||!B->second->bFighting||B->second->bFinished){Fail(TEXT("Foreign hazard fixture fight ended before the home tail"));break;}
        if(!A->second->bFinished){if(P.PhaseTime()>30)Fail(TEXT("Persistent hazard home fight did not naturally resolve"));break;}
        auto& Home=*A->second;int32 Alive[2]{};for(const auto& Actor:Home.Actors)if(auto U=Actor->Unit.Get();U&&U->IsAlive()&&!ei::play::dyingHp(U->HP))++Alive[U->Side==1?0:1];
        const int32 Expected=Alive[0]>0&&Alive[1]==0?0:Alive[1]>0&&Alive[0]==0?1:-1;
        auto& League=static_cast<ei::arena::Tournament&>(*R);auto Result=League.boardResults.find(0);P.HazardDamage=Home.Damage[0]+Home.Damage[1];
        if(Result==League.boardResults.end()||Result->second.winner!=Expected||Expected!=0||P.HazardDamage<=0||FX->NumHazes()!=2||FX->NumWisps()!=1){Fail(TEXT("Persistent hazard requires real winning damage, survivors and unexpired hazards"));break;}
        P.HazardWinner=Expected;P.NativeDamage=float(P.HazardDamage);P.NativeWinner=Expected;P.NativeAlive[0]=Alive[0];P.NativeAlive[1]=Alive[1];
        // Start click and the finished board's combat clock independently locate resolution.
        P.HazardResolvedSim=P.HazardStartSim+Home.Time;
        if(GetWorld()->GetTimeSeconds()-P.HazardResolvedSim>.4){Fail(TEXT("Persistent hazard missed the actual resolution observation window"));break;}
        P.Record(this,TEXT("fx-hazard-resolved"),true);P.Next(908);break;}
    case 908:Click(TEXT("pause"),909);break;
    case 909:{
        auto FX=AEIParticles::Find(this);auto B=S->Boards.find(1);
        if(!P.HazardIdentities(this)||!FX||!S->bPaused||!GetWorld()->IsPaused()||FX->NumHazes()!=2||FX->NumWisps()!=1||!B->second->bFighting){Fail(TEXT("Persistent hazards did not survive ordinary pause"));break;}
        P.HazardPausedSim=GetWorld()->GetTimeSeconds();P.HazardPausedTicks=FX->Ticks;P.HazardPausedForeignTime=B->second->Time;
        P.Record(this,TEXT("fx-hazard-paused"),true);P.Next(910);break;}
    case 910:{
        if(P.PhaseTime()<.5)return;auto FX=AEIParticles::Find(this);auto B=S->Boards.find(1);
        if(!P.HazardIdentities(this)||!FX||!S->bPaused||!GetWorld()->IsPaused()||FX->Ticks!=P.HazardPausedTicks||FMath::Abs(GetWorld()->GetTimeSeconds()-P.HazardPausedSim)>.001||FMath::Abs(B->second->Time-P.HazardPausedForeignTime)>.001||FX->NumHazes()!=2||FX->NumWisps()!=1){Fail(TEXT("Pause advanced or retired a persistent owner hazard"));break;}
        P.Record(this,TEXT("fx-hazard-pause-held"),true);P.Next(911);break;}
    case 911:Click(TEXT("pause"),912);break;
    case 912:if(S->bPaused||GetWorld()->IsPaused()){Fail(TEXT("Persistent hazard ordinary resume failed"));break;}P.Next(913);break;
    case 913:{
        auto FX=AEIParticles::Find(this);auto B=S->Boards.find(1);const double Age=GetWorld()->GetTimeSeconds()-P.HazardResolvedSim;
        if(!P.HazardIdentities(this)||!FX||Age<0||Age>=1.5||FX->NumHazes()!=2||FX->NumWisps()!=1||!B->second->bFighting){Fail(TEXT("Persistent hazard vanished before the source tail deadline"));break;}
        P.Record(this,TEXT("fx-hazard-before-deadline"),true);P.Next(914);break;}
    case 914:{
        if(GetWorld()->GetTimeSeconds()-P.HazardResolvedSim<1.55)return;
        auto FX=AEIParticles::Find(this);auto A=S->Boards.find(0),B=S->Boards.find(1);
        if(!P.HazardIdentities(this)||!FX||!A->second->bFinished||!B->second->bFighting||B->second->bFinished){Fail(TEXT("Persistent hazard lost its finished owner or live foreign generation"));break;}
        P.FxHazardCaptureRejected=!EIArenaFx::Capture(this,{},P.HazardWisp.Get()).HasIdentity();
        const int32 EffectsBefore=FX->NumEffects(),WispsBefore=FX->NumWisps();P.FxHazardReaddRejected=!FX->AddWisp(P.HazardWisp.Get())&&FX->NumEffects()==EffectsBefore&&FX->NumWisps()==WispsBefore;
        P.FxHazardViolation=FX->NumHazes()!=1||FX->NumWisps()!=0||!P.FxHazardCaptureRejected||!P.FxHazardReaddRejected||!FX->HasEffect(P.HazardForeignId)||FX->EffectParticles(P.HazardForeignId)<=0;
        P.HazardDeadlineTicks=FX->Ticks;P.Record(this,TEXT("fx-hazard-deadline"),true);P.Next(915);break;}
    case 915:
        if(P.FxHazardViolation){Fail(TEXT("Persistent owner haze or living wisp survived the source tail deadline"));break;}
        P.Next(916);break;
    case 916:{
        auto FX=AEIParticles::Find(this);auto B=S->Boards.find(1);if(!FX){Fail(TEXT("Persistent hazard particle actor disappeared"));break;}
        if(FX->Ticks-P.HazardDeadlineTicks<21)return; // crosses a genuine automatic ScanWisps period
        P.FxHazardViolation=!P.HazardIdentities(this)||!B->second->bFighting||B->second->bFinished||FX->NumHazes()!=1||FX->NumWisps()!=0||P.HazardWillows(this)!=1||!FX->HasEffect(P.HazardForeignId)||FX->EffectParticles(P.HazardForeignId)<=0;
        P.Record(this,TEXT("fx-hazard-no-respawn"),true);P.Next(917);break;}
    case 917:
        if(P.FxHazardViolation){Fail(TEXT("Expired owner willowisp respawned or foreign generation was retired"));break;}
        P.FxHazardComplete=true;P.Next(37);break;
    case 690:Click(TEXT("overview"),691);break;
    case 691:
        if(!S->bOverview||S->Watched!=0){Fail(TEXT("FX reset fixture did not enter the real overview"));break;}
        P.Record(this,TEXT("fx-reset-overview"),true);P.Next(700);break;
    case 700:{
        auto FX=AEIParticles::Find(this);auto Home=S->Boards.find(0),Rival=S->Boards.find(1);
        if(!FX||Home==S->Boards.end()||Rival==S->Boards.end()||Home->second->Actors.empty()||Rival->second->Actors.empty()){if(P.PhaseTime()>5)Fail(TEXT("Two genuine deployed boards are required for particle reset"));break;}
        for(int32 Player=0;Player<2;++Player){auto& Board=*S->Boards.find(Player)->second;auto Unit=Board.Actors.front()->Unit.Get();if(!Board.Map.IsValid()||!Unit||BoardFor(Unit)!=&Board){Fail(TEXT("Particle fixture requires genuine exact native board membership"));return;}}
        const auto Birth=ei::arena::boardOrigin(0);auto Preview=PreviewUnit(TEXT("willowispm1"));FVector PreviewPoint;
        P.FxPreviewGeometry=Preview&&Preview->IsAlive()&&!BoardFor(Preview)&&Preview->BonePoint(0,PreviewPoint);
        if(!P.FxPreviewGeometry){Fail(TEXT("A genuine nonmember preview with usable bones is required"));break;}
        const int32 BeforePreview=FX->NumEffects();P.FxPreviewRejected=!FX->AddWisp(Preview)&&FX->NumEffects()==BeforePreview&&!EIArenaFx::Capture(this,{float(Birth.x+12),float(Birth.y+12),.2f},Preview).HasIdentity();
        if(!P.FxPreviewRejected){Fail(TEXT("Portrait preview acquired a real board particle owner"));break;}
        P.FxHazeBefore=FX->NumHazes();P.FxOldOwner=EIArenaFx::Capture(this,{float(Birth.x+12),float(Birth.y+12),.2f},Home->second->Actors.front()->Unit.Get());
        if(!P.FxOldOwner.IsLive()){Fail(TEXT("Real home particle birth owner was not captured"));break;}
        bool Created=true;for(int32 Player=0;Player<2;++Player){
            const auto Origin=ei::arena::boardOrigin(Player);auto& Board=*S->Boards.find(Player)->second;int32* IDs=Player?P.FxOther:P.FxOwn;
            for(int32 I=0;I<3;++I)IDs[I]=FX->SpawnScript(0x2003,{float(Origin.x+12+I*4),float(Origin.y+12),.2f},1);
            FX->AddHaze({float(Origin.x+14),float(Origin.y+14),.2f},1);
            if(!IDs[0]||!IDs[1]||!IDs[2]||!FX->AttachEffect(IDs[1],Board.Actors.front()->Unit.Get())){Created=false;break;}
        }
        if(!Created||FX->NumHazes()!=P.FxHazeBefore+2){Fail(TEXT("Could not create genuine ground/carried/moving particle sources and hazes"));break;}
        // AUD-2ff252d: a blood splash on each board before the home board's round retires.
        P.FxMarksSplashed=true;for(int32 Player=0;Player<2;++Player){const auto& Splashed=*S->Boards.find(Player)->second;auto* Marks=Splashed.Marks.Get();const AEIMapActor* BoardMap=Splashed.Map.Get();
            // Marks take world metres (EI axes); each board's courtyard sits at its own offset.
            const FVector At=BoardMap?BoardMap->GetActorLocation():FVector::ZeroVector;const FVector2D Half=BoardMap?BoardMap->SizeEI()*.5:FVector2D::ZeroVector;
            P.FxMarksSplashed&=BoardMap&&Marks&&Marks->AddBlood(float(At.X/100.0+Half.X),float(-At.Y/100.0+Half.Y),.3f,.6f,1,true);}
        if(!P.FxMarksSplashed){Fail(TEXT("Could not place a blood mark on both boards"));break;}
        if(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())GShaderCompilingManager->FinishAllCompilation();
        P.Record(this,TEXT("fx-reset-born"));P.Next(701);break;}
    case 701:{
        auto FX=AEIParticles::Find(this);if(!FX){Fail(TEXT("Particle actor disappeared before reset"));break;}
        bool Live=true;for(int32 I=0;I<3;++I)Live&=FX->EffectParticles(P.FxOwn[I])>0&&FX->EffectParticles(P.FxOther[I])>0;
        if(!Live){if(P.PhaseTime()>3)Fail(TEXT("Native particle sources did not emit before reset"));break;}
        P.Record(this,TEXT("fx-reset-emitting"),true);P.Next(702);break;}
    case 702:{
        auto FX=AEIParticles::Find(this);const auto Home=ei::arena::boardOrigin(0),Rival=ei::arena::boardOrigin(1);
        // Move both ways across ownership boundaries before retiring home.
        if(!FX||!FX->PlaceEffect(P.FxOwn[2],{float(Rival.x+32),float(Rival.y+32),.2f})||!FX->PlaceEffect(P.FxOther[2],{float(Home.x+32),float(Home.y+32),.2f})||!ResetBoardForSmoke(0)){
            Fail(TEXT("Could not execute real particle-owner board retirement"));break;}
        P.FxImmediateHazes=FX->NumHazes()-P.FxHazeBefore;P.FxImmediateOwn=0;P.FxImmediateOther=0;for(int32 I=0;I<3;++I){P.FxImmediateOwn+=FX->HasEffect(P.FxOwn[I]);P.FxImmediateOther+=FX->HasEffect(P.FxOther[I]);}
        P.Next(703);break;}
    case 703:{
        auto FX=AEIParticles::Find(this);if(!FX){Fail(TEXT("Particle actor missing after one-board reset"));break;}
        int32 Own=0,Other=0;for(int32 I=0;I<3;++I){Own+=FX->HasEffect(P.FxOwn[I]);Other+=FX->HasEffect(P.FxOther[I]);}
        P.FxResetViolation=Own!=0||Other!=3||P.FxImmediateOwn!=0||P.FxImmediateOther!=3||P.FxImmediateHazes!=1||FX->NumHazes()!=P.FxHazeBefore+1;
        {const auto* Arenas=State();const auto* HomeMarks=Arenas?Arenas->Boards.find(0)->second->Marks.Get():nullptr;const auto* RivalMarks=Arenas?Arenas->Boards.find(1)->second->Marks.Get():nullptr;
         P.FxResetViolation|=!HomeMarks||HomeMarks->Live()!=0||!RivalMarks||RivalMarks->Live()<1;}  // AUD-2ff252d
        P.Record(this,TEXT("fx-reset-observed"),true);P.Next(704);break;}
    case 704:
        // Ready waits for this exact pending screenshot to finish before Fail
        // can remove its delegate or serialize the terminal observation.
        if(P.FxResetViolation){Fail(TEXT("Particle birth ownership did not isolate one-board retirement"));break;}
        P.Next(705);break;
    case 705:{
        auto FX=AEIParticles::Find(this);const auto Home=ei::arena::boardOrigin(0);const ei::Vec3 At{float(Home.x+16),float(Home.y+16),.2f};const auto NewOwner=EIArenaFx::Capture(this,At);
        P.FxNewGeneration=NewOwner.Generation();P.FxSameMap=NewOwner.SamePlace(P.FxOldOwner);
        if(!FX||!NewOwner.IsLive()||!P.FxSameMap||P.FxNewGeneration<=P.FxOldOwner.Generation()||!(P.FxNewId=FX->SpawnScript(0x2003,At,1))){Fail(TEXT("Board reset did not create a distinct generation on the same native map"));break;}
        P.Next(706);break;}
    case 706:{
        auto FX=AEIParticles::Find(this);if(!FX){Fail(TEXT("Particle actor missing for stale-owner replay"));break;}
        if(FX->EffectParticles(P.FxNewId)<=0){if(P.PhaseTime()>3)Fail(TEXT("New-generation particle did not emit"));break;}
        FX->RetireArenaOwner(P.FxOldOwner);
        int32 Own=0,Other=0;for(int32 I=0;I<3;++I){Own+=FX->HasEffect(P.FxOwn[I]);Other+=FX->HasEffect(P.FxOther[I]);}
        if(Own!=0||Other!=3||!FX->HasEffect(P.FxNewId)||FX->NumHazes()!=P.FxHazeBefore+1){Fail(TEXT("Stale particle owner replay touched another generation or board"));break;}
        P.FxReplayOkay=true;P.Record(this,TEXT("fx-reset-new-generation"),true);P.Next(707);break;}
    case 707:
        if(!P.FxReplayOkay){Fail(TEXT("Missing real stale-owner replay"));break;}
        P.FxResetComplete=true;P.Next(37);break;

    }
}

void AEIArenaGameMode::SmokeRetired(bool DatabaseRestored,bool CampaignUnchanged)
{
    if(!Smoke)return;auto& P=*Smoke;
    P.Retired=true;P.DatabaseRestored=DatabaseRestored;P.CampaignUnchanged=CampaignUnchanged;
    // This world has no campaign casters. Include null so weak caster handles
    // invalidated by Destroy cannot conceal a timer that should have retired.
    P.SeenCasters.AddUnique(nullptr);P.RetiredTimers=-1;
    if(auto Spells=UEISpellSubsystem::Get(this))P.RetiredTimers=Spells->ArenaRunningCount(P.SeenCasters);
    if(P.CompleteOnRetire)P.Finish(this,!DatabaseRestored?TEXT("Arena did not restore the original database"):
        !CampaignUnchanged?TEXT("Arena changed campaign state"):P.RetiredTimers?TEXT("Arena spell timers survived world retirement"):FString());
}
