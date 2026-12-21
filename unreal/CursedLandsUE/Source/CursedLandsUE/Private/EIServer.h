#pragma once

#include "CoreMinimal.h"
#include "EIServerLaunch.h"
#include "EIFormats_netmenu.h"

// GH-309. One immutable configuration for this process. A server uses the same
// lobby lease, permissions, world changes, characters and guest RPCs as Play.
namespace EIServer
{
struct FSettings
{
	FString Name = TEXT("Cursed Lands"), Password, Base = TEXT("bz1mpg"), Save;
	int32 Port = ei::netmenu::GamePort, MaxPlayers = ei::netmenu::MaxPlayers - 1;
	bool bCampaign = false, bAllowSaves = false;
	bool bAllowPause = true, bAllowModDownload = false;
	bool bFog = true, bFullXP = false;
	TOptional<TArray<FString>> Mods;
};
const FSettings& Settings();
FString CheckpointSlot();
bool Load(FString& Error);
void Log(const FString& Event);
void Fail(const FString& Error);
}
