#pragma once
#include "EICoopTypes.h"
namespace EICoopSessionIdentity
{
bool GameplayRequested();

// A session entered through the Multiplayer screen: gameplay is on, the host

// plays with the normal campaign controller, and the world may change zones.

void SetMenuSession(bool bOn);

bool MenuSession();

// The screen's password and bans at a guest's login (NetStatus' refusals).

void CheckLogin(const UObject* Context,const FString& Options,const FString& Address,FString& Error);
// net_status.gd refuse(): one refusal code (EEICoopSessionReply) from every gate, PreLogin's error, the roster's
// Hello reply and a kick alike, and one text a refused guest reads (ONE-refuse).
FString RefusalError(uint8 Reason);
bool ParseRefusal(const FString& Error,uint8& Reason);
FString RefusalText(uint8 Reason);
bool Manifest(const UObject* Context,FEICoopManifest& Out,FString& Error);
// The same game: protocol, campaign, maps and rules. The mods are matched once, at the guest's hello (GH-307,
// UEICoopSessionSubsystem::Hello with EIMods::JoinRefusal): the host may change a mod option at camp later.
bool SameEdition(const FEICoopManifest& A,const FEICoopManifest& B);
}
