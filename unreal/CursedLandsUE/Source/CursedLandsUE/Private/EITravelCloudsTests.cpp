#if WITH_DEV_AUTOMATION_TESTS
// AUD-cc46079: the route map's cloud layers took a pow per texel (65,536) on every tick while the map was shown. The
// opacity now comes from EITravelClouds::Opacity's table, which matches the pow within what an eight-bit alpha shows.
#include "EITravelClouds.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITravelCloudsTest, "CursedLands.Campaign.TravelMap.CloudOpacityTable",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITravelCloudsTest::RunTest(const FString& Parameters)
{
	float Worst = 0.0f;
	int32 ByteDiffers = 0;
	for (int32 I = 0; I <= 255 * 64; ++I)
	{
		const float V = float(I) / 64.0f;
		const float Exact = EITravelClouds::ExactOpacity(V), Table = EITravelClouds::Opacity(V);
		Worst = FMath::Max(Worst, FMath::Abs(Exact - Table));
		ByteDiffers += uint8(Exact * 255.0f) != uint8(Table * 255.0f) ? 1 : 0;
	}
	TestTrue(FString::Printf(TEXT("the table matches the pow within a thousandth (worst %g)"), Worst), Worst < 1e-3f);
	TestTrue(FString::Printf(TEXT("an eight-bit alpha rarely moves by the rounding (%d of 16321)"), ByteDiffers), ByteDiffers < 160);
	TestEqual(TEXT("clear below 119"), EITravelClouds::Opacity(100.0f), 0.0f);
	TestEqual(TEXT("out of range values clamp"), EITravelClouds::Opacity(300.0f), EITravelClouds::Opacity(256.0f));

	// A tick's worth: one opacity per texel of the 256 x 256 cloud frame.
	TArray<float> Values;
	Values.SetNumUninitialized(256 * 256);
	for (int32 I = 0; I < Values.Num(); ++I) Values[I] = float((I * 7919) % 25600) / 100.0f;
	volatile float Sink = 0.0f;
	double T0 = FPlatformTime::Seconds();
	for (const float V : Values) Sink = Sink + EITravelClouds::ExactOpacity(V);
	const double PowMs = (FPlatformTime::Seconds() - T0) * 1000.0;
	T0 = FPlatformTime::Seconds();
	for (const float V : Values) Sink = Sink + EITravelClouds::Opacity(V);
	const double TableMs = (FPlatformTime::Seconds() - T0) * 1000.0;
	AddInfo(FString::Printf(TEXT("AUD-cc46079: a tick's opacities: pow %.3f ms, table %.3f ms"), PowMs, TableMs));
	return !HasAnyErrors();
}
#endif
