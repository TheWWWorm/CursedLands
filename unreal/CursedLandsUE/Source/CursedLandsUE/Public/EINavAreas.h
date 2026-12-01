#pragma once

#include "CoreMinimal.h"
#include "NavAreas/NavArea.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "EINavAreas.generated.h"

// Water, banded by the movement classes it closes (nav_grid.gd _cell_value:
// a class is closed at depth >= its class height - 1 step; class 1 by any
// water). Deep<N> closes the N lowest of the classes 1 (any depth), 2 (1.0 m),
// 3 (1.6 m), 5 (1.7 m), 4 (2.2 m), 6 (3.0 m) and 7 (6.0 m); Deep7 also holds
// the 63-step abyss that closes every walking class. Each class's query filter
// (EINav::FilterFor) excludes the bands that close it. The costs are the
// remake's step weights (ei::play::stepWeight; 1 a road cell, grass 2) over
// the ground the shipped maps have under water (CostMul 2): shallow water
// (speed 880) 0x732 / 1024; wading (+30, speed 800) 0x3ffc / 1024. The bands
// from 2 up are wading for the classes that cross them, and so is
// UEINavArea_Wade, the part of band 1 deeper than half a standing human's 1.6 m.
UCLASS(Abstract)
class CURSEDLANDSUE_API UEINavArea_Deep : public UNavArea
{
	GENERATED_BODY()

public:
	UEINavArea_Deep()
	{
		DefaultCost = float(0x3ffc) / 1024.0f;
		DrawColor = FColor(20, 40, 140);
	}
};

// Band 1 shallower than wading depth: shallow water.
UCLASS() class CURSEDLANDSUE_API UEINavArea_Deep1 : public UEINavArea_Deep { GENERATED_BODY() public: UEINavArea_Deep1() { DefaultCost = float(0x732) / 1024.0f; } };
UCLASS() class CURSEDLANDSUE_API UEINavArea_Deep2 : public UEINavArea_Deep { GENERATED_BODY() };
UCLASS() class CURSEDLANDSUE_API UEINavArea_Deep3 : public UEINavArea_Deep { GENERATED_BODY() };
UCLASS() class CURSEDLANDSUE_API UEINavArea_Deep4 : public UEINavArea_Deep { GENERATED_BODY() };
UCLASS() class CURSEDLANDSUE_API UEINavArea_Deep5 : public UEINavArea_Deep { GENERATED_BODY() };
UCLASS() class CURSEDLANDSUE_API UEINavArea_Deep6 : public UEINavArea_Deep { GENERATED_BODY() };
UCLASS() class CURSEDLANDSUE_API UEINavArea_Deep7 : public UEINavArea_Deep { GENERATED_BODY() };

// Band 1 at wading depth for a standing human (0.8 m and deeper).
UCLASS()
class CURSEDLANDSUE_API UEINavArea_Wade : public UEINavArea_Deep
{
	GENERATED_BODY()

public:
	UEINavArea_Wade()
	{
		DrawColor = FColor(40, 90, 200);
	}
};

// Dry ground by its path cost (nav_grid.gd: the tiledesc.reg CostMul of the
// cell's ground through the step cost table): the A* weight of a cell, 1 a
// road cell, which the default area keeps (and the floors laid on objects,
// ROAD in the remake); grass 2, the water tile 5, CostMul 10..34 16, swamp
// 35. A ground above CostMul 70 is closed (UNavArea_Null).
UCLASS(Abstract)
class CURSEDLANDSUE_API UEINavArea_Ground : public UNavArea
{
	GENERATED_BODY()

public:
	UEINavArea_Ground()
	{
		DefaultCost = 2.0f;
		DrawColor = FColor(60, 140, 40);
	}
};

UCLASS() class CURSEDLANDSUE_API UEINavArea_Ground2 : public UEINavArea_Ground { GENERATED_BODY() };
UCLASS() class CURSEDLANDSUE_API UEINavArea_Ground5 : public UEINavArea_Ground { GENERATED_BODY() public: UEINavArea_Ground5() { DefaultCost = 5.0f; DrawColor = FColor(110, 120, 40); } };
UCLASS() class CURSEDLANDSUE_API UEINavArea_Ground16 : public UEINavArea_Ground { GENERATED_BODY() public: UEINavArea_Ground16() { DefaultCost = float(0x3ffc) / 1024.0f; DrawColor = FColor(140, 90, 30); } };
UCLASS() class CURSEDLANDSUE_API UEINavArea_Ground35 : public UEINavArea_Ground { GENERATED_BODY() public: UEINavArea_Ground35() { DefaultCost = float(0x8bd8) / 1024.0f; DrawColor = FColor(90, 60, 30); } };

namespace EINav
{
constexpr int32 Bands = 7;
// The area of dry ground of A* weight `Weight` (ei::play::stepWeight):
// none for a road cell (1), UNavArea_Null when closed (0).
CURSEDLANDSUE_API TSubclassOf<UNavArea> GroundArea(float Weight);
// The area of a band 1..7; band 1 at a standing human's wading depth: Wade.
CURSEDLANDSUE_API TSubclassOf<UNavArea> WaterArea(int32 Band, bool bWading = false);
// The highest band a movement class crosses: 0 for class 1, 1 for 2, 2 for
// 3, 3 for 5, 4 for 4, 5 for 6, 6 for 7, and all 7 for fliers (class 0).
CURSEDLANDSUE_API int32 PassableBands(int32 MoveClass);
// The query filter of a movement class.
CURSEDLANDSUE_API TSubclassOf<UNavigationQueryFilter> FilterFor(int32 MoveClass);
}

// Query filters by the water bands a class may cross.
UCLASS(Abstract)
class CURSEDLANDSUE_API UEINavFilter_Base : public UNavigationQueryFilter
{
	GENERATED_BODY()

protected:
	void ExcludeFrom(int32 FirstClosedBand);
};

UCLASS() class CURSEDLANDSUE_API UEINavFilter_Walk00 : public UEINavFilter_Base { GENERATED_BODY() public: UEINavFilter_Walk00() { ExcludeFrom(1); } };
UCLASS() class CURSEDLANDSUE_API UEINavFilter_Walk10 : public UEINavFilter_Base { GENERATED_BODY() public: UEINavFilter_Walk10() { ExcludeFrom(2); } };
UCLASS() class CURSEDLANDSUE_API UEINavFilter_Walk16 : public UEINavFilter_Base { GENERATED_BODY() public: UEINavFilter_Walk16() { ExcludeFrom(3); } };
UCLASS() class CURSEDLANDSUE_API UEINavFilter_Walk17 : public UEINavFilter_Base { GENERATED_BODY() public: UEINavFilter_Walk17() { ExcludeFrom(4); } };
UCLASS() class CURSEDLANDSUE_API UEINavFilter_Walk22 : public UEINavFilter_Base { GENERATED_BODY() public: UEINavFilter_Walk22() { ExcludeFrom(5); } };
UCLASS() class CURSEDLANDSUE_API UEINavFilter_Walk30 : public UEINavFilter_Base { GENERATED_BODY() public: UEINavFilter_Walk30() { ExcludeFrom(6); } };
UCLASS() class CURSEDLANDSUE_API UEINavFilter_Walk60 : public UEINavFilter_Base { GENERATED_BODY() public: UEINavFilter_Walk60() { ExcludeFrom(7); } };

// Class 0 ignores the ground's water: every band at the plain cost.
UCLASS()
class CURSEDLANDSUE_API UEINavFilter_Fly : public UEINavFilter_Base
{
	GENERATED_BODY()

public:
	UEINavFilter_Fly();
};
