#include "EICoopGameMode.h"
#include "EICoopPlayerController.h"
#include "EICoopReplica.h"
#include "EICoopState.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIHUD.h"
#include "Engine/World.h"
#include "Dom/JsonObject.h"

namespace
{
void CoopHudBeforeFields(const TSharedRef<FJsonObject>& J,APlayerController* Controller,const FString& Expected)
{
    if(const auto Coop=Cast<AEICoopPlayerController>(Controller))Coop->HUDFields(*J);
    const auto HUD=Controller?Cast<AEIHUD>(Controller->GetHUD()):nullptr;
    J->SetBoolField(TEXT("hud_controller_present"),Controller!=nullptr);
    J->SetStringField(TEXT("hud_actor_class"),Controller && Controller->GetHUD()?Controller->GetHUD()->GetClass()->GetName():FString());
    J->SetBoolField(TEXT("normal_coop_hud"),HUD!=nullptr);
    J->SetStringField(TEXT("expected_hud_owned_name"),Expected);
    J->SetNumberField(TEXT("hud_faces_drawn"),HUD?HUD->FacesDrawn:0);
    J->SetNumberField(TEXT("hud_face_tiles"),HUD?HUD->FaceTiles:0);
    J->SetStringField(TEXT("hud_panel_name"),HUD?HUD->PanelName:FString());
    J->SetNumberField(TEXT("hud_panel_triangles"),HUD?HUD->PanelTris:0);
    J->SetNumberField(TEXT("hud_spell_tiles"),HUD?HUD->SpellTiles:0);
    J->SetNumberField(TEXT("hud_spell_cells"),HUD?HUD->SpellCells.Num():0);
}
}

void AEICoopPlayerController::AppendClientViewDiagnostics(const TSharedRef<FJsonObject>& J)
{
    const auto& S=*CoopClient;
    const auto OwnView=ReadView(S.Owned);
    CoopHudBeforeFields(J,this,OwnView?EIUnitView::LocalizedName(*OwnView,this):FString());
    J->SetNumberField(TEXT("local_player_slot"),S.LocalPlayer);
    J->SetNumberField(TEXT("view_metadata_rpcs"),S.MetadataRPCs);
    J->SetNumberField(TEXT("view_metadata_rows"),S.MetadataRows);
    J->SetNumberField(TEXT("view_future_motion_rows"),S.FutureMotionRows);
    J->SetNumberField(TEXT("view_max_pending_motion"),S.MaxPendingMotions);
    J->SetNumberField(TEXT("view_metadata_pose_violations"),S.MetadataPoseViolations);
    J->SetNumberField(TEXT("view_initial_version"),S.InitialViewVersion);
    J->SetNumberField(TEXT("view_initial_owner"),S.InitialViewOwner);
    J->SetStringField(TEXT("view_initial_name"),S.InitialViewName);
    J->SetNumberField(TEXT("view_initial_max_hp"),S.InitialViewMaxHealth);
    J->SetNumberField(TEXT("view_initial_max_mana"),S.InitialViewMaxStamina);
    if(const auto Actor=Replicas.FindRef(S.Owned))
        if(const auto View=Actor->ReadView())
        {
            J->SetNumberField(TEXT("view_owned_version"),Actor->MetadataVersion());
            J->SetNumberField(TEXT("view_owned_motion_serial"),Actor->MotionSerial());
            J->SetNumberField(TEXT("view_owned_pending_motion"),Actor->PendingViewMotions());
            J->SetNumberField(TEXT("view_owned_owner"),View->identity.owner);
            J->SetNumberField(TEXT("view_owned_name_kind"),int32(View->name.kind));
            J->SetStringField(TEXT("view_owned_name"),UTF8_TO_TCHAR(View->name.value.c_str()));
            J->SetNumberField(TEXT("view_owned_max_hp"),View->maxHealth);
            J->SetNumberField(TEXT("view_owned_max_mana"),View->maxStamina);
            J->SetNumberField(TEXT("view_owned_spell_count"),View->spells.size());
            J->SetBoolField(TEXT("view_owned_has_body"),View->hasBody);
            J->SetStringField(TEXT("view_owned_model"),UTF8_TO_TCHAR(View->appearance.model.c_str()));
        }
}
void AEICoopGameMode::AppendViewDiagnostics(const TSharedRef<FJsonObject>& J)
{
    const auto& S=*CoopAuthority;
    APlayerController* Local=nullptr;
    for(auto It=GetWorld()->GetPlayerControllerIterator();It;++It)
        if(auto Controller=It->Get();Controller && Controller->IsLocalController() && Controller->GetLocalPlayer()) {Local=Controller;break;}
    FString Expected;
    if(const auto Unit=S.Entities.FindRef(S.HostEntity).Get())
    {
        int32 Player=-1;uint64 Epoch=0;
        if(TryGetAuthorityOwner(Unit,Player,Epoch))
            Expected=EIUnitView::LocalizedName(EIUnitView::ReadNative(*Unit,{uint64(S.HostEntity),Epoch,1,Player},Unit->ReadNameSource(),true),this);
    }
    CoopHudBeforeFields(J,Local,Expected);
    J->SetBoolField(TEXT("view_probe"),S.ViewProbe);
    J->SetNumberField(TEXT("view_probe_stage"),S.ViewProbeStage);
    J->SetNumberField(TEXT("view_metadata_rpcs"),S.MetadataRPCs);
    J->SetNumberField(TEXT("view_metadata_rows"),S.MetadataRows);
    if(const auto Guest=S.Entities.FindRef(S.GuestEntity).Get())
    {
        const auto Name=Guest->ReadNameSource();
        J->SetStringField(TEXT("view_guest_name"),UTF8_TO_TCHAR(Name.value.c_str()));
        J->SetNumberField(TEXT("view_guest_name_kind"),int32(Name.kind));
        J->SetNumberField(TEXT("view_guest_max_hp"),Guest->Stats.MaxHP);
        J->SetNumberField(TEXT("view_guest_max_mana"),Guest->Stats.MaxMana);
    }
}
