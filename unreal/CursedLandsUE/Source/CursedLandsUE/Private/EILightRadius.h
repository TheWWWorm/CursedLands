#pragma once
// AUD-874a0e9: a light's attenuation radius changed while it is in the scene. UE 5.8 hands a new radius of an
// unshadowed local light only to its proxy (ULocalLightComponent::PushRadiusToRenderThread); GPU Scene keeps the
// light's old inverse radius until something else updates the light, and a development build stops on the
// "Data for Id = N in GPU Scene Lights is stale" ensure (a 612 ms host hitch in a packaged co-op run). A shadowed
// light is re-created by the engine. Every radius change of a registered light goes through here, so the scene's
// light data follows (the transform update re-uploads it).
#include "Components/LocalLightComponent.h"

inline void EISetLightRadius(ULocalLightComponent& Light, float Radius)
{
	if (Light.AttenuationRadius == Radius) return;
	Light.SetAttenuationRadius(Radius);
	if (!Light.CastShadows) Light.MarkRenderTransformDirty();
}
