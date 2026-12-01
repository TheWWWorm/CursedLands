#pragma once
#include "CoreMinimal.h"
#include "EIFormats.h"

class UEIGameDataSubsystem;

// WikiSource.gd: the wiki browses another installed campaign read-only. Its archives open beside the
// game's and nothing else changes: not the session, the saves, the live text or the preferences.
// Godot's GameData.campaign_roots: the folder last opened per campaign, remembered with the game
// folder; -EIWikiRoots=<campaign>=<folder>[;...] adds folders for a test run.
namespace EIWikiCampaign
{
// "cursed_lands", "lost_in_astral": the order of the wiki's buttons.
const TArray<FString>& Campaigns();
// What the wiki reads now.
const ei::GameData& Source(UEIGameDataSubsystem& Data);
FString Selected(UEIGameDataSubsystem& Data);
// Its folder is known, or it is the running game's.
bool Available(UEIGameDataSubsystem& Data, const FString& Campaign);
// False leaves the selection unchanged and says why.
bool Select(UEIGameDataSubsystem& Data, const FString& Campaign, FString* Error = nullptr);
// The wiki closed or the game's data reopened.
void Reset();
void Remember(const FString& Campaign, const FString& Root);
}
