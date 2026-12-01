#pragma once
// GitHub #297 (and #139): figure parts that hold a sheet with its own back face.
#include "EIFormats.h"

namespace ei::fig {
// True when two triangles of the mesh lie on the same three points with opposite winding: a sheet with a back face
// of its own, such as the flap of the Hadagan leggings (hp.armor08) or the plate's arm pads (lh1/rh1.armor08).
// Godot draws figures with back faces culled (unit_model.gd UNIT_SHADER cull_back), so only the outer sheet shows;
// drawn two-sided, the inner sheet lies at the same depth and can win, showing its texture (for the leggings the
// skin under a transparent strip) in place of the outer one.
bool hasBackSheet(const FigMesh& m);
}  // namespace ei::fig
