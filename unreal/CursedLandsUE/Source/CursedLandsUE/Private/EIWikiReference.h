#pragma once
#include "CoreMinimal.h"
#include "EIFormats_wiki.h"
class FJsonObject;

namespace EIWikiReference
{
struct FContext {
 TSharedPtr<FJsonObject> Data;
 std::unique_ptr<ei::GameData> View;
};
// CampaignProfile.detect, independent of the selected language/folder name.
std::string Campaign(const ei::GameData& Game);
// Synchronous read-only reference context. Its source must outlive the view.
FContext Create(const ei::GameData& Source);
}
