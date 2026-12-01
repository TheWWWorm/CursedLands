#pragma once

#include "CoreMinimal.h"

// A floating number over a unit (FlyingHP): a hit's lost health or an
// experience gain, started at real time Start.
struct FEIFlyingNumber
{
	int32 Number = 0;
	uint8 Flags = 0;  // 2: a head hit ("CRITICAL"), 8: experience ("EXP")
	double Start = 0.0;
};
