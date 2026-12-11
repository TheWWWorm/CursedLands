#pragma once

#include "Engine/GameInstance.h"
#include "EIGameInstance.generated.h"

UCLASS()
class CURSEDLANDSUE_API UEIGameInstance : public UGameInstance
{
	GENERATED_BODY()

public:
	virtual void Init() override;
	virtual TSubclassOf<AGameModeBase> OverrideGameModeClass(TSubclassOf<AGameModeBase> GameModeClass,
		const FString& MapName, const FString& Options, const FString& Portal) const override;
};
