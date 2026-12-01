#include "EINavAreas.h"

#include "EIFormats.h"
#include "NavAreas/NavArea_Null.h"

namespace EINav
{
TSubclassOf<UNavArea> WaterArea(int32 Band, bool bWading)
{
	switch (Band)
	{
	case 1: return bWading ? TSubclassOf<UNavArea>(UEINavArea_Wade::StaticClass()) : TSubclassOf<UNavArea>(UEINavArea_Deep1::StaticClass());
	case 2: return UEINavArea_Deep2::StaticClass();
	case 3: return UEINavArea_Deep3::StaticClass();
	case 4: return UEINavArea_Deep4::StaticClass();
	case 5: return UEINavArea_Deep5::StaticClass();
	case 6: return UEINavArea_Deep6::StaticClass();
	default: return UEINavArea_Deep7::StaticClass();
	}
}

TSubclassOf<UNavArea> GroundArea(float Weight)
{
	if (Weight <= 0.0f)
	{
		return UNavArea_Null::StaticClass();
	}
	if (Weight <= 1.0f)
	{
		return nullptr;
	}
	return Weight <= 2.0f ? TSubclassOf<UNavArea>(UEINavArea_Ground2::StaticClass())
		: Weight <= 5.0f ? TSubclassOf<UNavArea>(UEINavArea_Ground5::StaticClass())
		: Weight <= 16.0f ? TSubclassOf<UNavArea>(UEINavArea_Ground16::StaticClass())
		: TSubclassOf<UNavArea>(UEINavArea_Ground35::StaticClass());
}

int32 PassableBands(int32 MoveClass)
{
	return ei::play::passableBands(MoveClass);
}

TSubclassOf<UNavigationQueryFilter> FilterFor(int32 MoveClass)
{
	switch (PassableBands(MoveClass))
	{
	case 0: return UEINavFilter_Walk00::StaticClass();
	case 1: return UEINavFilter_Walk10::StaticClass();
	case 3: return UEINavFilter_Walk17::StaticClass();
	case 4: return UEINavFilter_Walk22::StaticClass();
	case 5: return UEINavFilter_Walk30::StaticClass();
	case 6: return UEINavFilter_Walk60::StaticClass();
	case Bands: return UEINavFilter_Fly::StaticClass();
	default: return UEINavFilter_Walk16::StaticClass();
	}
}
}

void UEINavFilter_Base::ExcludeFrom(int32 FirstClosedBand)
{
	for (int32 Band = FirstClosedBand; Band <= EINav::Bands; ++Band)
	{
		for (const bool bWading : {false, true})
		{
			if (bWading && Band != 1)
			{
				continue;
			}
			FNavigationFilterArea& Area = Areas.AddDefaulted_GetRef();
			Area.AreaClass = EINav::WaterArea(Band, bWading);
			Area.bIsExcluded = true;
		}
	}
}

UEINavFilter_Fly::UEINavFilter_Fly()
{
	for (int32 Band = 1; Band <= EINav::Bands; ++Band)
	{
		for (const bool bWading : {false, true})
		{
			if (bWading && Band != 1)
			{
				continue;
			}
			FNavigationFilterArea& Area = Areas.AddDefaulted_GetRef();
			Area.AreaClass = EINav::WaterArea(Band, bWading);
			Area.bOverrideTravelCost = true;
			Area.TravelCostOverride = 1.0f;
		}
	}
}
