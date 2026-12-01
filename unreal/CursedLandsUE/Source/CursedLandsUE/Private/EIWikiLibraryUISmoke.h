#pragma once
#include "CoreMinimal.h"
class UWorld;
class FJsonObject;
namespace EIWikiLibraryUISmoke {void Start(UWorld*,const FString&,TSharedRef<FJsonObject>,bool PreviouslyPaused);void Reopen(UWorld*,const FString&,const FString& ProfileRoot);}
