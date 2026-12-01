#pragma once
#include "CoreMinimal.h"
#include "EIFormats_controlguide.h"

class AEIPlayerController;
class APlayerController;

namespace EIControlGuide
{
// Source can_switch/usable visibility guards, without changing player input.
// Ordinary game pause is allowed; modal UI is not.
bool Available(const APlayerController& PC);
// Available without the pad's open wheel: the seat's AEICampaignViewController::FieldControlReady (CL-426).
bool FieldReady(const APlayerController& PC);
bool CampaignFieldAvailable(const AEIPlayerController& PC);  // CampaignFieldOpen with a living leader
// The host's campaign field with no state or screen over it (the view target, an Esc load, the game over, an ending,
// a pending travel, its menus), a living leader or not: the pad's camera (CL-381).
bool CampaignFieldOpen(const AEIPlayerController& PC);
bool LocalUIAvailable(const APlayerController& PC, bool bJournalBlocks = true);
}

// A direct interaction supplies the same verb to the gamepad strip and the keyboard prompt.
struct FEIDirectHint
{
    FString Verb, Title;
    bool Enabled = true;
    FString WithKey(const FString& Key) const;
    static FEIDirectHint Unit(const FString& Name, bool Alive, bool Revivable);
    static FEIDirectHint Object(const class AEILever* Lever, bool Exit);
};

// Painter input is independent of controller type and world authority. Adapters
// supply local presentation values; painting never queries AI or sends commands.
struct FEIControlGuideFrame
{
    ei::controlguide::Context Context;
    ei::controlguide::Kind Kind=ei::controlguide::Kind::Neutral;
    FString Status,Interaction,InteractionVerb;
    bool Ready=false,Recovering=false,HitMarked=false,InteractionEnabled=true;
    bool CameraFollowed=false,Village=false;
    int32 Aim=-1;  // the aimed strike's body part for the next direct strike, -1 none
    TFunction<FString(const TCHAR*)> Key;
};

class APlayerController;
class AActor;
namespace EIUnitView {struct Presentation;}
namespace EIControlGuide {
void CombatFeedback(APlayerController& PC,const EIUnitView::Presentation& Source,
    TFunctionRef<bool(AActor*)> Hostile,TFunctionRef<AActor*(const FVector&)> MeleeTarget,FEIControlGuideFrame& Out);
}
