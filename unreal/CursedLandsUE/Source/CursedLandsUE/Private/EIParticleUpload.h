#pragma once
// AEIParticles::Draw's per-group writes, kept apart so a test can run them on a bare instance mesh (AUD-2f1aff3).
#include "Components/InstancedStaticMeshComponent.h"
#include "Templates/Function.h"

namespace EIParticleUpload
{
// Puts a group's quads into its instance mesh. An empty mesh is not cleared, and a group that had no instances and
// gets none is left alone: ClearInstances invalidates the mesh's instance data and marks its render state dirty even
// when it is empty, so every empty group's scene proxy was rebuilt on every rendered frame (AUD-2f1aff3).
inline void Write(UInstancedStaticMeshComponent& Mesh, const TArray<FTransform>& Transforms, TFunctionRef<void(int32)> SetData)
{
	if (Mesh.GetInstanceCount() > 0)
	{
		Mesh.ClearInstances();
	}
	if (Transforms.IsEmpty())
	{
		return;
	}
	Mesh.AddInstances(Transforms, false, true, false);
	for (int32 I = 0; I < Transforms.Num(); ++I)
	{
		SetData(I);
	}
	Mesh.MarkRenderStateDirty();
}

// A quad wholly behind the eye: its centre lies further behind the view plane than any corner reaches (half the
// diagonal of its largest side). Godot's draw tests the camera frustum; the port built quads for nearby emitters
// behind the camera and uploaded them every frame (AUD-2f1aff3).
inline bool BehindEye(float Depth, const FVector& Scale)
{
	return Depth < -float(Scale.GetAbsMax()) * 100.0f * UE_INV_SQRT_2;
}
}
