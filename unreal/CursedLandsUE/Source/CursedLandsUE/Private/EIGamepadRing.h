#pragma once

#include "EIPlayerController.h"
#include "EIFormats_unit_view.h"

class SEIEscMenu;

namespace EIGamepadRing
{
enum ECommand : int32
{
	RingInteract, RingSteal, RingFollow, RingForced, RingExamine, RingSelect, RingAdd, RingLoot, RingRevive, RingLever,
	RingMove, RingRun, RingForcedMove, RingSwarmMove
};

FVector GroundDirection(const AEICameraPawn* Camera, const ei::pad::Vec& Stick);
FString Verb(const ei::controls::Click& Target, bool Follow, bool Science, bool Spell, int32* Cursor);
void FieldHints(APlayerController& Owner, const UEIGamepadSubsystem& Pad, TArray<TPair<FString,FString>>& Out, TSet<int32>* Off = nullptr);
// GameHUD._draw_esc_hints on every seat: the four prompts under the seat's own Esc signpost when it is up (the
// host mode's or a co-op guest's, PAR-f7c5a0f). True when it added them.
bool EscHints(UWorld* World, const UEIGamepadSubsystem& Pad, TArray<TPair<FString,FString>>& Out);
// The local seat's Esc signpost (GameHUD's on every seat): the host mode's, or a co-op guest's (CL-360).
TSharedPtr<SEIEscMenu> SeatEscMenu(UWorld* World);
int32 WorldLabelSightCm(const AEIUnit& Unit);
FString TargetName(const FString& Name, bool bAlive);
int32 Build(const ei::controls::Click& Target, bool bHeroLeads, int32 LastAim, FString& Title,
	TArray<FString>& Labels, TArray<FString>& Commands, TArray<int32>& Indices, TArray<AEIPlayerController::FPadEntryInfo>* Info);

struct FPageState
{
	bool bVillage = false, bHeroLeads = false, bHasSpellList = false;
	// GameHUD._selected_aggression: 1 / 0 when every selected unit agrees, -2 mixed, -1 none (CL-469).
	int32 Aggression = -1;
	int32 Gait = INDEX_NONE;
	std::vector<ei::unitview::KnownSpell> Spells;
	FString PendingSpell;
	int32 PendingBeltSlot = INDEX_NONE;
	TSharedPtr<const FEIEquipmentView> Equipment;
	bool bInventory = true, bSideQuests = false, bSave = true, bLoad = true;
	bool bChat = false, bPlayers = false;
	// _camera_entries' tip: PadInput.label(PadInput.button_of("mod")), the modifier's button in the pad's glyphs.
	FString ModButton;
};

int32 BuildPage(const APlayerController& Controller, const FString& Kind, int32 Page, const FPageState& State,
	TArray<FString>& Labels, TArray<FString>& Commands, TArray<int32>& Indices, TArray<AEIPlayerController::FPadEntryInfo>* Info);
}
