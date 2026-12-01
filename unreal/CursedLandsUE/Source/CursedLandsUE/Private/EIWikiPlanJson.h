#pragma once
#include "CoreMinimal.h"
#include "EIFormats_wikiplan.h"

namespace EIWikiPlanJson {
std::optional<ei::wiki::plan::Plan> Decode(const FString& Link);
FString Encode(const ei::wiki::plan::Plan& Plan);
FString Url(const ei::wiki::plan::Plan& Plan,const FString& Language);
enum class AddResult { Added,Full,Invalid };
AddResult Append(const ei::GameData&,const ei::wiki::Catalog&,ei::wiki::plan::Plan&,const FString& Specification,const FString& Slot=TEXT("auto"));
}
