#pragma once

#include "CoreMinimal.h"
#include "EIFieldLog.generated.h"

// Only campaign lines travel with a common purse. A private notification (a broken weapon,
// a device warning, etc.) is kept in the player's save without turning it into party news.
UENUM()
enum class EEIFieldLine : uint8 { Personal, Campaign, Pickup, Copy };

USTRUCT()
struct FEIFieldSource
{
	GENERATED_BODY()
	UPROPERTY() EEIFieldLine Kind = EEIFieldLine::Personal;
	UPROPERTY() FString Item;
	UPROPERTY() int32 Count = 0;

	FEIFieldSource() = default;
	FEIFieldSource(EEIFieldLine InKind) : Kind(InKind) {}
	FEIFieldSource(const FString& Id, int32 Quantity) : Kind(EEIFieldLine::Pickup), Item(Id), Count(Quantity) {}
	bool IsLoot() const { return Kind == EEIFieldLine::Pickup || Kind == EEIFieldLine::Copy; }
	bool IsShared() const { return Kind == EEIFieldLine::Campaign || IsLoot(); }
};

// PAR-d88fda5: the text window's default 0xE4D7A7, as on Collected Items.
inline FLinearColor EIFieldLogColor() { return FLinearColor(FColor(0xe4, 0xd7, 0xa7)); }

USTRUCT()
struct FEIMessage
{
	GENERATED_BODY()
	UPROPERTY() FString Text;
	double Time = 0.0;  // Local real time, assigned on insertion and never sent.
	UPROPERTY() FLinearColor Color = EIFieldLogColor();
	UPROPERTY() FEIFieldSource Source;
};
