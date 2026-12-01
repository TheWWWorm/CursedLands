// UProceduralMeshComponent::CreateMeshSection input adaptation. Do not alter
// source FIG topology, vertex attributes/bounds, or discard geometric slivers.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ei::proctri {
// Input is FigMesh's clockwise-front order. The engine clamps upper indices
// then drops only triangles containing repeated indices. Keep exactly that
// effective topology, including distinct-index coincident/collinear vertices.
// Source FIG import has already validated its uint16 indices against vertices.
template<class Emit>
size_t unrealIndices(size_t vertices,const std::vector<uint32_t>& indices,Emit emit) {
    if (!vertices) return 0;
    const int32_t maximum=int32_t(vertices)-1;
    size_t kept=0;
    for (size_t i=0;i+2<indices.size();i+=3) {
        const int32_t a=std::min(int32_t(indices[i]),maximum);
        const int32_t b=std::min(int32_t(indices[i+2]),maximum);
        const int32_t c=std::min(int32_t(indices[i+1]),maximum);
        if (a==b || a==c || b==c) continue;
        emit(a,b,c); ++kept;
    }
    return kept;
}
}
