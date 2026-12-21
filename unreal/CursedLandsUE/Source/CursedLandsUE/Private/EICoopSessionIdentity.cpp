#include "EICoopSessionIdentity.h"
#include "EIFormats_coop_views.h"
#include "EILmp.h"
#include "EICoopInternal.h"
#include "Misc/CommandLine.h"
namespace EICoopSessionIdentity
{
namespace {bool GMenuSession=false;}

void SetMenuSession(bool bOn){GMenuSession=bOn;}

bool MenuSession(){return GMenuSession;}

bool GameplayRequested(){return GMenuSession || FParse::Param(FCommandLine::Get(),TEXT("EICoopSessionGameplay"));}
bool Manifest(const UObject* Context,FEICoopManifest& Out,FString& Error)
{
    // Reuse the real base-campaign content fingerprint. This foundation still
    // has the existing zone1 compatibility domain, not a full campaign hash.
    Out=EICoopBridge::Manifest(Context,Error);
    if(!Error.IsEmpty())return false;
    Out.Protocol=4;
    Out.Rules=GameplayRequested()?TEXT("native-session-v4;new-world-lease;signed-owner;max6;gameplay-b0-ack1"):TEXT("native-session-v4;new-world-lease;signed-owner;max6;roster-only-remote");
    Out.Rules+=TEXT(";resume-key1");
    if(EILmp::Active(Context))Out.Rules+=TEXT(";lmp");  // the other mode's database and maps
    // PAR-fc398c1: the joiner's "The host runs" line follows this (session.gd sends lobby_mode to each peer).
    const auto* Lmp=UEILmpSubsystem::Get(Context);
    Out.Lobby=Lmp && Lmp->Active()?TEXT("lmp:")+Lmp->BaseChoice:TEXT("coop");
    if (GameplayRequested())
    {
        Out.Rules += TEXT(";entities-delta1;fair-delivery1;latest-state1;visual-chunks1;scenery-chunks1;durable-chunks2;bulk-lane1;field-selection1;pad-walk1");
        Out.Rules += UTF8_TO_TCHAR(ei::coopview::MotionRules);
    }
    return !Out.Campaign.IsEmpty() && !Out.Content.IsEmpty();
}
bool SameEdition(const FEICoopManifest& A,const FEICoopManifest& B)
{
    return A.Protocol==4 && B.Protocol==4 && !A.Campaign.IsEmpty() && !A.Content.IsEmpty() && !A.Rules.IsEmpty() &&
        A.Campaign==B.Campaign && A.Content==B.Content && A.Rules==B.Rules;
}
}
