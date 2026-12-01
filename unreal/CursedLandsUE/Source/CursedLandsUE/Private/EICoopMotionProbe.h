#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// A measuring aid for the co-op driver: the guest's own hero as drawn, the
// camera, and the host poses as they arrive, one sample a frame. The summary
// says how evenly the hero and camera moved (CL-18, the guest's laggy walk).
struct FEICoopMotionProbe
{
	struct FSample
	{
		double Time = 0;
		FVector Hero = FVector::ZeroVector, Camera = FVector::ZeroVector;
		bool bArrived = false;
		double Delay = 0, Render = 0;  // the replica's playback delay and clock lag, seconds
		double PoseHost = 0; FVector PoseFeet = FVector::ZeroVector;  // the newest pose held
	};
	bool bActive = false;
	TArray<FSample> Samples;
	uint64 LastSerial = 0;
	void Start();
	void Add(double Time, const FVector& Hero, const FVector& Camera, uint64 Serial, double Delay = 0, double Render = 0, double PoseHost = 0, const FVector& PoseFeet = FVector::ZeroVector);
	TSharedRef<FJsonObject> Summary() const;
};
