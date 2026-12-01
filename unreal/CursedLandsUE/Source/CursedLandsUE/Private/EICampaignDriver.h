#pragma once

class AEIPlayGameMode;

// -EICampaignRoute=<route text> -EICampaignOut=<json> [-EICampaignFrom=<line>] [-EICampaignChunk=<seconds>]:
// plays a campaign route through the normal handlers (see EICampaignDriver.cpp).
namespace EICampaignDriver { void Tick(AEIPlayGameMode& Mode, float DeltaSeconds); }
