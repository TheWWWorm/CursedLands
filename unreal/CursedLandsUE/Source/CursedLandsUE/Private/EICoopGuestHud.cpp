#include "EIEquipmentView.h"
// Guest field widgets read the authoritative party records.
#include "EIHUD.h"

#include "CanvasItem.h"
#include "EIAudioSubsystem.h"
#include "EICameraPawn.h"
#include "EICoopGuest.h"
#include "EIDaylightSubsystem.h"
#include "EICoopSessionPlayerController.h"
#include "EIFormats_hud.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIPortraits.h"
#include "EIText.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EICoopReplica.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

void AEIHUD::CaptureWeaponBar(AEIUnit* Unit)
{
    CaptureEquipmentView(EIEquipmentView::FromNative(Unit));
}
void AEIHUD::CaptureEquipmentView(const FEIEquipmentView& View)
{
    if(!EquipmentShown)EquipmentShown=MakeShared<FEIEquipmentView>();
    *EquipmentShown=View;WeaponUnit=View.Native;
    WeaponItems=View.Weapons;DrawnWeaponInstances=View.Instances;WeaponActive=View.Active;
}
void AEIHUD::DrawWeaponCells()
{
    WeaponHeight=Canvas->ClipY;WeaponCells=WeaponTiles=0;
    auto* Stage=AEIPortraits::Get(GetWorld());const float K=DialSize/80.f;TSet<int32> Shown;
    for(int32 I=0;Stage && I<WeaponItems.Num();++I)
    {
        const auto P=ei::hud::weaponPlace(I,I==WeaponActive,DialSize,Canvas->ClipY);
        Shown.Add(AEIPortraits::WeaponSlotBase+I);
        if(auto* M=Stage->ItemView(AEIPortraits::WeaponSlotBase+I,WeaponItems[I],P,K))
        {
            FCanvasTileItem Tile(FVector2D(P.pixels.x,P.pixels.y),M->GetRenderProxy(),FVector2D(P.pixels.w,P.pixels.h));
            DrawUiItem(Tile);++WeaponTiles;
        }
        ++WeaponCells;
    }
    if(Stage)Stage->RetainItems(AEIPortraits::WeaponSlotBase,AEIPortraits::WeaponSlotBase+ei::hud::WeaponSlotCount,Shown);
}
void AEIHUD::DrawBeltCells(int32 Armed)
{
    BeltFilled=BeltTiles=0;BeltPicked=BeltInspected=INDEX_NONE;
    auto* Stage=AEIPortraits::Get(GetWorld());const float K=DialSize/80.f;TSet<int32> Shown;
    // GitHub #317: the picked wand or potion's cell is drawn raised and lit (belt_strip.gd: scale 0.65, add_color
    // 0x40) until it is used, cancelled or another is picked; every seat asks its field the same (ArmedBeltSlot).
    // A quest item's cell is drawn picked while its information is open (belt_strip.gd inspected, scale 1.0).
    const FString Inspected = InspectedQuestItem();
    for(int32 I=0;Stage && I<BeltItems.Num();++I)
    {
        if(BeltItems[I].IsEmpty())continue;
        const bool bPicked=I<4?I==Armed:!Inspected.IsEmpty() && Inspected==BeltItems[I];
        if(bPicked)(I<4?BeltPicked:BeltInspected)=I;
        ++BeltFilled;const auto P=ei::hud::beltPlace(I,bPicked,DialSize,Canvas->ClipX,Canvas->ClipY);
        Shown.Add(AEIPortraits::BeltSlotBase+I);
        if(auto* M=Stage->ItemView(AEIPortraits::BeltSlotBase+I,BeltItems[I],P,K))
        {
            FCanvasTileItem Tile(FVector2D(P.pixels.x,P.pixels.y),M->GetRenderProxy(),FVector2D(P.pixels.w,P.pixels.h));
            DrawUiItem(Tile);++BeltTiles;
        }
    }
    if(Stage)Stage->RetainItems(AEIPortraits::BeltSlotBase,AEIPortraits::BeltSlotBase+ei::hud::BeltSlotCount,Shown);
}

void AEIHUD::DrawGear(AEICampaignViewController& Seat, bool bPointer, float MX, float MY, float Scale)
{
	// _process: the hero's cells (a living own hero: the view's Ready), its first four quick items and for the seat's
	// own hero (not a mercenary) the newest four quest items in the party's bag (PAR-adec57d); _get_tooltip for the one under the pointer.
	WeaponCells = WeaponTiles = 0;
	BeltItems.Reset();
	BeltFilled = BeltTiles = 0;
	BeltTip.Reset();
	WeaponTip.Reset();
	DialSize = ei::hud::dialSize(Canvas->ClipY);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const auto Equipment = EIEquipmentView::Read(&Seat);
	const bool bShown = Equipment.Ready && Data && Data->IsOpen() && Data->Game().db;
	CaptureEquipmentView(bShown ? Equipment : FEIEquipmentView());
	DrawWeaponCells();  // with no hero: no cells, and the stage lets their figures go
	if (bShown) FillBeltItems(Equipment.Quick, Equipment.OwnHero);
	DrawBeltCells(Seat.ArmedBeltSlot(Equipment));
	if (!bShown || !bPointer)
	{
		return;
	}
	WeaponTipAt(ei::hud::weaponAt(WeaponItems.Num(), DialSize, Canvas->ClipY, MX, MY), MX, Scale);
	BeltTipAt(ei::hud::beltAt(BeltMask(), DialSize, Canvas->ClipX, Canvas->ClipY, MX, MY), MX, Scale);
}

bool AEIHUD::ClickGearAt(AEICampaignViewController* Seat, float X, float Y, float W, float H)
{
	// The weapon bar takes every click on it (the dial's side x 2 wide); one on another weapon's cell makes it the
	// active weapon.
	if (!Seat) return false;
	if (X >= DialSize && X < DialSize * 3.0f && Y >= H - DialSize)
	{
		const int32 Cell = ei::hud::weaponAt(WeaponItems.Num(), DialSize, H, X, Y);
		if (EquipmentShown && EIEquipmentView::Select(*Seat, *EquipmentShown, Cell))
		{
			UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\weapon.wav"));
			++WeaponClicks;
		}
		return true;
	}
	// The belt: only its filled cells take the mouse; a press on a lower cell picks its item, a double click
	// (0.35 s) uses it at once.
	const int32 Belt = ei::hud::beltAt(BeltMask(), DialSize, W, H, X, Y);
	if (Belt >= 0)
	{
		if (Belt < 4)
		{
			Seat->FieldBeltUse(Belt, false, FPlatformTime::Seconds());
		}
		else
		{
			// beltAt only returns a filled cell from BeltMask. Quest items have no instant use.
			Seat->LastBeltPress = {};
			InspectQuestItem(BeltItems[Belt]);
		}
		++BeltClicks;
		return true;
	}
	return false;
}

void AEIHUD::ReadMapUnits(AEICoopSessionPlayerController* PC, const FVector& At, std::vector<ei::hud::MapUnit>& Units, std::vector<ei::Vec2>& Quest, std::vector<ei::Vec2>& Bodies)
{
	const FEICoopGuestView& R = PC->GuestRecord();
	const int64 Me = PC->MinimapPlayer();
	// The host's fog decided what is shown and hostility is the host's (is_enemy(u, mine[0])); this seat's
	// primitives are its own party and those lists, keyed by the replica's entity (ONE-minimap).
	const auto EntityOf = [](const AActor& A) { const auto* Rep = Cast<AEICoopReplica>(&A); return Rep ? Rep->Entity : int64(0); };
	MinimapFeed(*PC->GetWorld(), At, R.bFog, [](const AActor&) { return false; },
		[&](const AActor& A) { const int64 Id = EntityOf(A); const auto* View = Id ? PC->HUDView(Id) : nullptr;
			return View && View->party && View->identity.owner == Me; },  // PAR-9cdabe9: its party, as the host's
		[&](const AActor& A) { const int64 Id = EntityOf(A); return Id && R.MinimapRed.Contains(Id); },  // CL-362: the authority's
		PC->MinimapPlayer(), Units, Quest, Bodies);
}
