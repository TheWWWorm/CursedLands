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

AEIUnit* AEIHUD::SelectedWeaponUnit() const
{
	if (const auto* Guest = Cast<AEICoopSessionPlayerController>(PlayerOwner))
	{
		return nullptr; // Guest equipment is a record, not a hidden gameplay unit.
	}
	const auto* PC = Cast<AEIPlayerController>(PlayerOwner);
	return PC && !PC->Selection().IsEmpty() ? PC->Selection()[0].Get() : nullptr;
}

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
bool AEIHUD::SelectDrawnWeapon(AEIUnit* Unit,int32 Cell)
{
    if(!PlayerOwner || !EquipmentShown || (EquipmentShown->Native.IsValid() && Unit!=EquipmentShown->Native.Get()))return false;
    return EIEquipmentView::Select(*PlayerOwner,*EquipmentShown,Cell);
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
void AEIHUD::DrawBeltCells()
{
    BeltFilled=BeltTiles=0;BeltPicked=BeltInspected=INDEX_NONE;
    auto* Stage=AEIPortraits::Get(GetWorld());const float K=DialSize/80.f;TSet<int32> Shown;
    // GitHub #317: the picked wand or potion's cell is drawn raised and lit (belt_strip.gd: scale 0.65, add_color
    // 0x40) until it is used, cancelled or another is picked; every seat asks its field the same (FieldBeltCellArmed).
    // A quest item's cell is drawn picked while its information is open (belt_strip.gd inspected, scale 1.0).
    auto* Seat=Cast<AEICampaignViewController>(GetOwningPlayerController());const FString Inspected=InspectedQuestItem();
    for(int32 I=0;Stage && I<BeltItems.Num();++I)
    {
        if(BeltItems[I].IsEmpty())continue;
        const bool bPicked=I<4?Seat && Seat->FieldBeltCellArmed(I):!Inspected.IsEmpty() && Inspected==BeltItems[I];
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

void AEIHUD::DrawCoopGear(AEICoopPlayerController* PC, float Scale)
{
	// Every seat's bar and belt (DrawGear, CL-518) over this seat's equipment view and pointer.
	float MX = 0.0f, MY = 0.0f;
	const bool bPointer = PC->HUDPointer(MX, MY);
	DrawGear(EIEquipmentView::Read(Cast<AEICoopSessionPlayerController>(PC)), bPointer, MX, MY, Scale);
}

void AEIHUD::DrawGear(const FEIEquipmentView& Equipment, bool bPointer, float MX, float MY, float Scale)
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
	const bool bShown = Equipment.Ready && Data && Data->IsOpen() && Data->Game().db;
	CaptureEquipmentView(bShown ? Equipment : FEIEquipmentView());
	DrawWeaponCells();  // with no hero: no cells, and the stage lets their figures go
	if (bShown) FillBeltItems(Equipment.Quick, Equipment.OwnHero);
	DrawBeltCells();
	if (!bShown || !bPointer)
	{
		return;
	}
	WeaponTipAt(ei::hud::weaponAt(WeaponItems.Num(), DialSize, Canvas->ClipY, MX, MY), MX, Scale);
	BeltTipAt(ei::hud::beltAt(BeltMask(), DialSize, Canvas->ClipX, Canvas->ClipY, MX, MY), MX, Scale);
}

bool AEIHUD::ClickGearAt(AEICampaignViewController* Seat, AEIUnit* GearUnit, float X, float Y, float W, float H)
{
	// The weapon bar takes every click on it (the dial's side x 2 wide); one on another weapon's cell makes it the
	// active weapon.
	if (!Seat) return false;
	if (X >= DialSize && X < DialSize * 3.0f && Y >= H - DialSize)
	{
		const int32 Cell = ei::hud::weaponAt(WeaponItems.Num(), DialSize, H, X, Y);
		if (SelectDrawnWeapon(GearUnit, Cell))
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
		const double Now = FPlatformTime::Seconds();
		const bool bDouble = Belt == LastBeltCell && Now - LastBeltClickTime < 0.35;
		LastBeltCell = bDouble ? -1 : Belt;
		LastBeltClickTime = Now;
		if (Belt < 4)
		{
			Seat->SeatUseBelt(Belt, bDouble);
		}
		else if (BeltItems.IsValidIndex(Belt) && !BeltItems[Belt].IsEmpty())
		{
			InspectQuestItem(BeltItems[Belt]);  // BeltStrip.use: a quest item's cell shows its information
		}
		++BeltClicks;
		return true;
	}
	return false;
}

bool AEICoopSessionPlayerController::SeatFieldLogReady() const
{
	const auto* Hud = Cast<AEIHUD>(GetHUD());
	return Hud && Hud->CanShowGuestLog(this);
}

bool AEIHUD::CanShowGuestLog(const AEICoopPlayerController* PC) const
{
	const auto* Guest = Cast<AEICoopSessionPlayerController>(PC);
	return bShowHUD && Guest && EICoopGuest::IsGuest(Guest) && Guest->HasGameplayBaseline()
		&& Guest->GuestInventoryReady() && !Guest->GuestRecord().bVillage;
}

void AEIHUD::DrawCoopGuestField(AEICoopPlayerController* PC)
{
	auto* Guest = Cast<AEICoopSessionPlayerController>(PC);
	if (!Guest || !EICoopGuest::IsGuest(Guest))
	{
		return;
	}
	const float Scale = FMath::Max(1.0f, Canvas->ClipY / 1080.0f);
	const FEICoopGuestView& R = Guest->GuestRecord();
	float MX = 0.0f, MY = 0.0f;
	const bool bCursor = PC->HUDPointer(MX, MY);
	std::vector<int> Gaits, Aggression;
    // The selected own units' gait and mode, from their views as the host reads its units (CL-36).
    for (const uint64 Id : PC->HUDSelection().selected())
    {
        if (const auto* View = Guest->GuestOwnView(int64(Id)))
        {
            Gaits.push_back(ei::unitview::gait(*View));
            Aggression.push_back(View->aggressive ? 1 : 0);
        }
    }
	PaintDials(Gaits, Aggression, R.Clock, bCursor, MX, MY, Scale);
	// A guest's HUD can outlive a zone: the picture goes with its zone.
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	const FString ZoneHere = Day ? FString(UTF8_TO_TCHAR(Day->Zone.id.c_str())) : FString();
	if (MapZoneShown != ZoneHere)
	{
		MapZoneShown = ZoneHere;
		bMapPictureTried = false;
		MapPicture = nullptr;
		MapActor = nullptr;
	}
	const int64 Me = PC->MinimapPlayer();
	PaintMinimap(PC, PC->HUDCameraPawn(), [PC, &R, Me](const FVector& At, std::vector<ei::hud::MapUnit>& Units, std::vector<ei::Vec2>& Quest, std::vector<ei::Vec2>& Bodies)
	{
		// The host's fog decided what is shown and hostility is the host's (is_enemy(u, mine[0])); this seat's
		// primitives are its own party and those lists, keyed by the replica's entity (ONE-minimap).
		const auto EntityOf = [](const AActor& A) { const auto* Rep = Cast<AEICoopReplica>(&A); return Rep ? Rep->Entity : int64(0); };
		MinimapFeed(*PC->GetWorld(), At, R.bFog, [](const AActor&) { return false; },
			[&](const AActor& A) { const int64 Id = EntityOf(A); const auto* View = Id ? PC->HUDView(Id) : nullptr;
				return View && View->party && View->identity.owner == Me; },  // PAR-9cdabe9: its party, as the host's
			[&](const AActor& A) { const int64 Id = EntityOf(A); return Id && R.MinimapRed.Contains(Id); },  // CL-362: the authority's
			PC->MinimapPlayer(), Units, Quest, Bodies);
	}, bCursor, MX, MY, Scale);
	if (CanShowGuestLog(PC))
	{
		DrawLog(PC, Scale);
	}
}

bool AEIHUD::ClickCoopGuestField(AEICoopPlayerController* PC, float X, float Y, float W, float H)
{
	auto* Guest = Cast<AEICoopSessionPlayerController>(PC);
	if (!Guest || !EICoopGuest::IsGuest(Guest) || DialSize <= 0.0f)
	{
		return false;
	}
    return ClickFieldDial(X, Y, W, H);  // the journal's panel took its clicks first (ClickJournal)
}
