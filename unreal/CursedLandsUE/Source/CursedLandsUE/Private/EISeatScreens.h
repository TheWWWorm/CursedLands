#pragma once
// Local screen storage. Campaign screens live on the authority's mode or the guest's controller.
// Read the slots on demand. Only the owner identified by Authority can pause or open a local save.
#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectPtr.h"

class AEIPlayGameMode;
class SEIEscMenu;
class SEIMessageBox;
class SEIOptions;
class SEISaveLoad;
class SWidget;
class UTexture2D;
struct FEIFrozenFrame;

struct FEISeatScreens
{
	AEIPlayGameMode* Authority = nullptr;         // local campaign owner, absent on a network guest
	TSharedPtr<SEIEscMenu>* Menu = nullptr;
	TSharedPtr<SEIMessageBox>* Box = nullptr;     // the saveload box: quit or a save, never a zone exit
	TSharedPtr<SWidget>* Footer = nullptr;       // EscSignpost's BuildVersion
	TSharedPtr<SEIOptions>* Options = nullptr;
	TSharedPtr<SEISaveLoad>* SaveLoad = nullptr;  // the manager's Save / Load screen: the host's; none on a guest
	TSharedPtr<FEIFrozenFrame>* Frame = nullptr;
	TObjectPtr<UTexture2D>* Saveload = nullptr;
	TObjectPtr<UTexture2D>* Scrollbar = nullptr;
	TObjectPtr<class AEITravelMap>* Map = nullptr;
	TSharedPtr<class SEIZoneObjectives>* Objectives = nullptr;
	TSharedPtr<FEIFrozenFrame>* ObjectiveFrame = nullptr;
	bool* Pending = nullptr;
	TSharedPtr<class SEIDeathNotice> Notice;
	bool ObjectivesUp() const;
	bool bReportedMap = false;  // a remote view, independent of the reliable route offer
	bool MapVisible() const;
	bool MapHeld() const { return bReportedMap || MapVisible(); }
	bool ZoneHolding() const;
	bool Valid() const { return Menu && Box && Footer && Options && Frame && Saveload && Scrollbar; }
	// IsEscMenuOpen on every seat: the frame held for the menu, the signpost, the Save / Load screen or the options up.
	bool EscUp() const;
	void SetPaused(bool bOn) const;
};

// The host seat's slots: its game mode's widgets.
FEISeatScreens EISeatScreensOf(AEIPlayGameMode& Mode);
