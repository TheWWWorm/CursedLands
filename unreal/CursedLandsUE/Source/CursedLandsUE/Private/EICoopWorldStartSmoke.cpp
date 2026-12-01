#include "EICoopWorldStartSmoke.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionGameMode.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionPlayerController.h"
#include "EIPlayerController.h"
#include "EIHUD.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIGameData.h"
#include "EIScriptSubsystem.h"
#include "EIFormats_campaignprofile.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetDriver.h"
#include "EngineGlobals.h"
#include "EngineUtils.h"
#include "IPAddress.h"
#include "Components/InputComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace EICoopWorldStartSmoke {
struct FProbe;
TWeakPtr<FProbe> Active;
struct FProbe : TSharedFromThis<FProbe> {
    TWeakObjectPtr<UEICoopSessionSubsystem> Session;
    TWeakObjectPtr<UGameInstance> Instance;
    TWeakObjectPtr<APlayerController> SourceController;
    TSharedRef<FJsonObject> Json=MakeShared<FJsonObject>();
    FString Output;double Deadline=0,SampleAt=0,DestinationSeenAt=0,LobbySeenAt=0;
    uint32 SourceWorldId=0,SourceControllerId=0,TargetWorldId=0;
    int64 SourceEpoch=0;int32 Phase=0,Revocations=0,Restorations=0,WorldTicks=0,MaxWorldTicksPerFrame=0,TicksThisFrame=0,ScriptTicksBefore=0;
    uint64 LastFrame=MAX_uint64,TransferTicket=0;
    bool Finished=false,RevocationObserved=false,RestorationObserved=false;
    FDelegateHandle WorldTickHandle,ExitHandle;FTSTicker::FDelegateHandle TickHandle;
    ~FProbe(){Detach();}
    void Detach(){if(WorldTickHandle.IsValid())FWorldDelegates::OnWorldPreActorTick.Remove(WorldTickHandle);WorldTickHandle.Reset();if(ExitHandle.IsValid())FCoreDelegates::OnEnginePreExit.Remove(ExitHandle);ExitHandle.Reset();}
    bool Save(const FString& Status,const FString& Error,const FString& Path)
    {
        Json->SetStringField(TEXT("status"),Status);Json->SetStringField(TEXT("error"),Error);
        FString Text;auto Writer=TJsonWriterFactory<>::Create(&Text);
        return FJsonSerializer::Serialize(Json,Writer) && FFileHelper::SaveStringToFile(Text,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }
    bool Finish(const FString& Error)
    {
        if(Finished)return false;Finished=true;Detach();Active.Reset();
        UE_LOG(LogTemp,Display,TEXT("EICoopWorldStartProbe phase=complete status=%s"),Error.IsEmpty()?TEXT("PASS"):TEXT("FAIL"));
        Json->SetNumberField(TEXT("revocations"),Revocations);Json->SetNumberField(TEXT("restorations"),Restorations);
        Json->SetBoolField(TEXT("source_endpoint_revoked"),RevocationObserved);Json->SetBoolField(TEXT("replacement_owner_restored"),RestorationObserved);
        Json->SetNumberField(TEXT("sample_world_ticks"),WorldTicks);Json->SetNumberField(TEXT("max_world_ticks_per_engine_frame"),MaxWorldTicksPerFrame);
        const bool Wrote=Save(Error.IsEmpty()?TEXT("PASS"):TEXT("FAIL"),Error,Output);
        FPlatformMisc::RequestExitWithStatus(false,!Wrote?3:Error.IsEmpty()?0:1);return false;
    }
    bool Tick()
    {
        if(Finished)return false;
        auto S=Session.Get();auto GI=Instance.Get();UWorld* W=GI?GI->GetWorld():nullptr;
        if(!S || !GI)return Finish(TEXT("session or owning game instance expired"));
        if(FPlatformTime::Seconds()>Deadline)return Finish(TEXT("host-only world-start deadline expired"));
        if(!W)return true;
        if(Phase==0)
        {
            auto Lobby=W->GetAuthGameMode<AEICoopSessionGameMode>();if(!Lobby)return true;
            auto Host=Cast<AEICoopSessionPlayerController>(GI->GetFirstLocalPlayerController(W));int64 HumanOwner=-1;
            if(LobbySeenAt==0)LobbySeenAt=FPlatformTime::Seconds();
            if(!Host || !S->CanStart(Host))
            {
                if(FPlatformTime::Seconds()-LobbySeenAt>8)
                {
                    auto Actual=GI->GetFirstLocalPlayerController(W);Json->SetStringField(TEXT("observed_source_controller"),Actual?Actual->GetClass()->GetPathName():FString());
                    Json->SetNumberField(TEXT("observed_source_connected"),S->Connected());Json->SetBoolField(TEXT("observed_source_owner_bound"),S->ReadOwner(Actual,HumanOwner));
                    Json->SetNumberField(TEXT("observed_source_owner"),HumanOwner);return Finish(TEXT("actual local host session did not become Start-ready"));
                }
                return true;
            }
            auto Driver=W->GetNetDriver();const auto Address=Driver?Driver->GetLocalAddr():nullptr;
            if(W->GetNetMode()!=NM_ListenServer || !Address.IsValid() || Address->ToString(false)!=TEXT("127.0.0.1") ||
                Address->GetPort()<=0 || Driver->ClientConnections.Num()!=0 || S->Connected()!=1 || !S->ReadOwner(Host,HumanOwner) || HumanOwner!=0)
                return Finish(TEXT("probe requires one actual localhost listen host and no guest connections"));
            int32 SourceUnits=0;for(TActorIterator<AEIUnit> It(W);It;++It)++SourceUnits;
            Json->SetNumberField(TEXT("source_native_unit_actors"),SourceUnits);
            if(SourceUnits!=0)return Finish(TEXT("source lobby already contains native simulation units"));
            SourceWorldId=W->GetUniqueID();SourceControllerId=Host->GetUniqueID();SourceController=Host;SourceEpoch=S->WorldEpoch();
            Json->SetNumberField(TEXT("source_world_id"),SourceWorldId);Json->SetNumberField(TEXT("source_controller_id"),SourceControllerId);
            Json->SetNumberField(TEXT("source_epoch"),SourceEpoch);Json->SetNumberField(TEXT("source_human_owner"),HumanOwner);
            Json->SetStringField(TEXT("listener"),Address->ToString(true));Json->SetBoolField(TEXT("host_alone"),true);
            Json->SetStringField(TEXT("source_controller_class"),Host->GetClass()->GetPathName());
            Json->SetNumberField(TEXT("start_requests"),1);Phase=1;Save(TEXT("RUNNING"),FString(),Output+TEXT(".progress.json"));
            UE_LOG(LogTemp,Display,TEXT("EICoopWorldStartProbe phase=source"));
            // Actual local PC command -> existing RequestStart -> ServerTravel.
            Host->StartSessionCampaign();
            if(S->WorldPhase()!=EEICoopSessionWorldPhase::Loading || !W->IsInSeamlessTravel())return Finish(TEXT("actual host Start did not queue seamless ServerTravel"));
            UE_LOG(LogTemp,Display,TEXT("EICoopWorldStartProbe phase=queued"));
            Json->SetBoolField(TEXT("actual_seamless_queued"),true);Save(TEXT("RUNNING"),FString(),Output+TEXT(".progress.json"));return true;
        }
        if(S->WorldPhase()==EEICoopSessionWorldPhase::Failed)return Finish(TEXT("session reported failed world handover"));
        auto Mode=W->GetAuthGameMode<AEICoopSessionPlayGameMode>();
        if(!Mode || S->WorldPhase()!=EEICoopSessionWorldPhase::Loaded)return true;
        auto PC=Cast<AEIPlayerController>(GI->GetFirstLocalPlayerController(W));auto Hero=AEIPlayGameMode::MainHero(Mode);int64 HumanOwner=-1;
        if(DestinationSeenAt==0)
        {
            DestinationSeenAt=FPlatformTime::Seconds();auto Actual=GI->GetFirstLocalPlayerController(W);
            Json->SetStringField(TEXT("observed_destination_mode"),Mode->GetClass()->GetPathName());
            Json->SetStringField(TEXT("observed_destination_controller"),Actual?Actual->GetClass()->GetPathName():FString());
            Json->SetNumberField(TEXT("observed_destination_units"),Mode->Units.Num());Json->SetNumberField(TEXT("observed_destination_party"),Mode->Party.Num());
            Save(TEXT("RUNNING"),FString(),Output+TEXT(".progress.json"));
        }
        if(!PC || !Hero || !Cast<AEIHUD>(PC->GetHUD()) || !PC->InputComponent || PC->KeyBindingsApplied<=0)
        {
            if(FPlatformTime::Seconds()-DestinationSeenAt>8)return Finish(TEXT("loaded world lacks normal host controller/hero/HUD/input readiness"));
            return true;
        }
        if(!S->ReadOwner(PC,HumanOwner) || HumanOwner!=0 || S->Connected()!=1 || W->GetNetMode()!=NM_ListenServer ||
            PC->GetNetConnection() || !PC->GetLocalPlayer() || PC->GetLocalPlayer()->PlayerController!=PC ||
            PC->GetLocalPlayer()->GetGameInstance()!=GI || W->GetUniqueID()==SourceWorldId || PC->GetUniqueID()==SourceControllerId ||
            S->WorldEpoch()!=SourceEpoch+1 || !Mode->Map || Mode->Units.Num()!=48 || Mode->Party.Num()!=1 || Mode->Party[0]!=Hero)
            return Finish(TEXT("actual destination identity, 48 units or one primary party body mismatch"));
        auto Driver=W->GetNetDriver();if(!Driver || Driver->ClientConnections.Num()!=0)return Finish(TEXT("unexpected guest in host-only probe"));
        int32 ActualUnits=0;for(TActorIterator<AEIUnit> It(W);It;++It)++ActualUnits;
        if(ActualUnits!=48)return Finish(TEXT("duplicate or missing actual native unit actors"));
        auto Data=UEIGameDataSubsystem::Get(Mode);if(!Data || !Data->IsOpen())return Finish(TEXT("selected game data unavailable"));
        const auto Start=ei::campaignprofile::newCampaignStart(ei::daylight::parseCampaign(Data->Game().text("map.txt")));
        if(!Start.valid() || Mode->CurrentZone!=UTF8_TO_TCHAR(Start.zone.c_str()) || Mode->LoadedMapName()!=UTF8_TO_TCHAR(Start.map.c_str()) || Mode->LoadedMobName()!=UTF8_TO_TCHAR(Start.mob.c_str()))
            return Finish(TEXT("data-selected logical zone and physical map/mob mismatch"));
        // Explicit server owner0 and local actor ID, not a fabricated wire entity.
        const auto View=EIUnitView::ReadNative(*Hero,{uint64(Hero->GetUniqueID())+1,uint64(S->WorldEpoch()),1,0},Hero->ReadNameSource(),true);
        if(!ei::unitview::valid(View) || !View.alive || View.maxHealth<=0 || View.maxStamina<=0 || !View.hasBody)
            return Finish(TEXT("actual primary hero readmodel is invalid"));
        if(Phase==1)
        {
            if(Revocations!=1 || Restorations!=1 || !RevocationObserved || !RestorationObserved)return Finish(TEXT("actual old-controller revoke/new-controller restore was not observed exactly once"));
            TargetWorldId=W->GetUniqueID();SampleAt=FPlatformTime::Seconds();Phase=2;
            UE_LOG(LogTemp,Display,TEXT("EICoopWorldStartProbe phase=target"));
            auto Scripts=W->GetSubsystem<UEIScriptSubsystem>();ScriptTicksBefore=Scripts?Scripts->Ticks:0;
            Json->SetNumberField(TEXT("target_world_id"),TargetWorldId);Json->SetNumberField(TEXT("target_controller_id"),PC->GetUniqueID());
            Json->SetNumberField(TEXT("target_epoch"),S->WorldEpoch());Json->SetNumberField(TEXT("target_human_owner"),HumanOwner);
            Json->SetStringField(TEXT("target_controller_class"),PC->GetClass()->GetPathName());Json->SetStringField(TEXT("target_hud_class"),PC->GetHUD()->GetClass()->GetPathName());
            Json->SetNumberField(TEXT("native_unit_actors"),ActualUnits);Json->SetNumberField(TEXT("party_bodies"),Mode->Party.Num());
            Json->SetBoolField(TEXT("normal_input_component"),PC->InputComponent!=nullptr);Json->SetNumberField(TEXT("key_bindings_applied"),PC->KeyBindingsApplied);
            Json->SetBoolField(TEXT("move_input_ignored"),PC->IsMoveInputIgnored());Json->SetBoolField(TEXT("look_input_ignored"),PC->IsLookInputIgnored());
            Json->SetStringField(TEXT("logical_zone"),Mode->CurrentZone);Json->SetStringField(TEXT("physical_map"),Mode->LoadedMapName());Json->SetStringField(TEXT("physical_mob"),Mode->LoadedMobName());
            Json->SetStringField(TEXT("hero_name"),EIUnitView::LocalizedName(View,Hero));Json->SetNumberField(TEXT("hero_name_kind"),int32(View.name.kind));
            Json->SetNumberField(TEXT("hero_max_health"),View.maxHealth);Json->SetNumberField(TEXT("hero_max_stamina"),View.maxStamina);
            Json->SetBoolField(TEXT("actual_host_readmodel"),true);Json->SetBoolField(TEXT("host_local_actor_id_not_wire_entity"),true);
            Json->SetBoolField(TEXT("logical_physical_start_matches"),true);Json->SetNumberField(TEXT("remote_connections"),Driver->ClientConnections.Num());
            Save(TEXT("RUNNING"),FString(),Output+TEXT(".progress.json"));return true;
        }
        if(MaxWorldTicksPerFrame>1)return Finish(TEXT("authoritative target world ticked twice within one engine frame"));
        if(FPlatformTime::Seconds()-SampleAt<3 || WorldTicks<5)return true;
        auto Scripts=W->GetSubsystem<UEIScriptSubsystem>();Json->SetNumberField(TEXT("script_logic_ticks_delta"),Scripts?Scripts->Ticks-ScriptTicksBefore:0);
        Json->SetBoolField(TEXT("world_paused"),W->IsPaused());Json->SetNumberField(TEXT("sample_seconds"),FPlatformTime::Seconds()-SampleAt);
        return Finish(W->IsPaused() || !Scripts || Scripts->Ticks<=ScriptTicksBefore?TEXT("authoritative script logic did not progress during world sample"):FString());
    }
};
void Begin(UEICoopSessionSubsystem* Session)
{
    FString Output;if(!Session || Active.IsValid() || !FParse::Value(FCommandLine::Get(),TEXT("EICoopWorldStartProbe="),Output))return;
    FString User,Bind;
    if(!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),User) || !FParse::Value(FCommandLine::Get(),TEXT("MULTIHOME="),Bind) || Bind!=TEXT("127.0.0.1") ||
        !FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Output),FPaths::ConvertRelativePathToFull(User)))
    {UE_LOG(LogTemp,Display,TEXT("World-start probe requires explicit localhost and owned-profile output"));FPlatformMisc::RequestExitWithStatus(false,3);return;}
    auto State=MakeShared<FProbe>();State->Session=Session;State->Instance=Session->GetGameInstance();State->Output=Output;State->Deadline=FPlatformTime::Seconds()+90;
    State->Json->SetStringField(TEXT("scope"),TEXT("actual-host-only-seamless-travel;remote-gameplay-unqualified;no-pixel-or-performance-claim"));
    State->Json->SetNumberField(TEXT("schema"),1);IFileManager::Get().MakeDirectory(*FPaths::GetPath(Output),true);Active=State;
    TWeakPtr<FProbe> Weak=State;
    State->WorldTickHandle=FWorldDelegates::OnWorldPreActorTick.AddLambda([Weak](UWorld* World,ELevelTick,float)
    {
        auto P=Weak.Pin();if(!P || P->Finished || P->Phase!=2 || !World || World->GetUniqueID()!=P->TargetWorldId || World->GetGameInstance()!=P->Instance.Get())return;
        if(P->LastFrame!=GFrameCounter){P->LastFrame=GFrameCounter;P->TicksThisFrame=0;}
        ++P->TicksThisFrame;++P->WorldTicks;P->MaxWorldTicksPerFrame=FMath::Max(P->MaxWorldTicksPerFrame,P->TicksThisFrame);
    });
    State->ExitHandle=FCoreDelegates::OnEnginePreExit.AddLambda([Weak]
    {if(auto P=Weak.Pin();P && !P->Finished){P->Finished=true;P->Save(TEXT("FAIL"),TEXT("engine exited before host-only travel acceptance"),P->Output);P->Detach();FTSTicker::GetCoreTicker().RemoveTicker(P->TickHandle);}});
    State->TickHandle=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float){return State->Tick();}));
}
void Revoked(UEICoopSessionSubsystem* Session,APlayerController* Previous,uint64 Ticket)
{
    auto P=Active.Pin();if(!P || P->Session.Get()!=Session || !Previous || Previous->GetUniqueID()!=P->SourceControllerId)return;
    int64 HumanOwner=-1;++P->Revocations;P->TransferTicket=Ticket;
    P->RevocationObserved=Ticket!=0 && !Session->ReadOwner(Previous,HumanOwner);
}
void Restored(UEICoopSessionSubsystem* Session,APlayerController* Current,uint64 Ticket)
{
    auto P=Active.Pin();if(!P || P->Session.Get()!=Session || !Current || Ticket!=P->TransferTicket)return;
    int64 HumanOwner=-1;++P->Restorations;
    P->RestorationObserved=Session->ReadOwner(Current,HumanOwner) && HumanOwner==0 && Current->GetUniqueID()!=P->SourceControllerId && Cast<AEIPlayerController>(Current);
}
}
