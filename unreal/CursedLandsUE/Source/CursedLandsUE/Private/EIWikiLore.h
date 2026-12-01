#pragma once
#include "CoreMinimal.h"
#include "EIFormats_wiki.h"
class FJsonObject;
namespace EIWikiLore {
TSharedPtr<FJsonObject> SourceData();
// The reviewed lore as the JSON text of EIWikiLoreData.inl.
std::string JsonText();
void Append(ei::wiki::Catalog& Pages, const ei::GameData& Game,
 const TSharedPtr<FJsonObject>& Data = {},
 const std::function<std::string(const std::string&)>& WorldText = {});
}
