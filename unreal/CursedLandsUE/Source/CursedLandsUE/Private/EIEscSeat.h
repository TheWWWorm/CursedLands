#pragma once
// GameHUD._open_menu / _close_menu's widgets on one seat (CL-379): the host's live on its game mode (its screens and
// smoke runs read them there), a guest's on its controller. AEICampaignViewController's FieldEnsureEscMenu,
// FieldOpenEscMenu, FieldCloseEscMenu and FieldEscMenuUp (EISaveMenus.cpp) run on them for every seat.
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

struct FEIEscSeatSlots
{
	TSharedPtr<SEIEscMenu>* Menu = nullptr;
	TSharedPtr<SEIMessageBox>* Box = nullptr;     // the saveload box: the quit question (a guest's leave box too)
	TSharedPtr<SWidget>* Footer = nullptr;       // EscSignpost's BuildVersion
	TSharedPtr<SEIOptions>* Options = nullptr;
	TSharedPtr<SEISaveLoad>* SaveLoad = nullptr;  // the manager's Save / Load screen: the host's; none on a guest
	TSharedPtr<FEIFrozenFrame>* Frame = nullptr;
	TObjectPtr<UTexture2D>* Saveload = nullptr;
	TObjectPtr<UTexture2D>* Scrollbar = nullptr;
	bool Valid() const { return Menu && Box && Footer && Options && Frame && Saveload && Scrollbar; }
	// IsEscMenuOpen on every seat: the frame held for the menu, the signpost, the Save / Load screen or the options up.
	bool Up() const;
};

// The host seat's slots: its game mode's widgets.
FEIEscSeatSlots EIEscSlotsOf(AEIPlayGameMode& Mode);
