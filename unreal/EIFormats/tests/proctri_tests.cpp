#include "../EIFormats_proctri.h"
#include "ei_test.h"

namespace {
std::vector<int32_t> submitted(size_t vertices,const std::vector<uint32_t>& indices) {
    std::vector<int32_t> out;
    ei::proctri::unrealIndices(vertices,indices,[&](int32_t a,int32_t b,int32_t c){out.insert(out.end(),{a,b,c});});
    return out;
}
}

EI_TEST_CASE(testProcMeshRepeatedIndices,"procmesh drops only repeated-index faces before submission") {
    const std::vector<uint32_t> raw{0,1,2,0,0,3,1,2,1,2,3,3};
    CHECK((submitted(4,raw)==std::vector<int32_t>{0,2,1}));
    CHECK(raw.size()==12 && raw[1]==1); // original imported topology stays immutable
    CHECK(submitted(4,{0,0,0,1,1,2}).empty());
    // No positions or area threshold is admitted into this API: distinct
    // indices survive even for coincident or collinear source positions.
    CHECK((submitted(3,{0,1,2})==std::vector<int32_t>{0,2,1}));
}

EI_TEST_CASE(testProcMeshClampAndEmpty,"procmesh clamps before rejection and ignores incomplete or empty data") {
    CHECK((submitted(3,{0,1,99})==std::vector<int32_t>{0,2,1}));
    CHECK(submitted(3,{0,2,99}).empty());
    CHECK((submitted(3,{0,1,2,0,0})==std::vector<int32_t>{0,2,1}));
    CHECK(submitted(0,{0,1,2}).empty());
    CHECK(submitted(3,{}).empty());
}
