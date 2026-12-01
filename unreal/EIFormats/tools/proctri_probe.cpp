// Tiny opt-in actual-asset filter probe; raw assets stay outside this checkout.
#include "../EIFormats_proctri.h"
#include <iostream>
int main() {
    size_t vertices=0,count=0;
    if (!(std::cin>>vertices>>count) || vertices>1000000 || count>3000000) return 2;
    std::vector<uint32_t> indices(count);
    for (auto& value:indices) if (!(std::cin>>value)) return 2;
    std::vector<int32_t> out;
    const size_t kept=ei::proctri::unrealIndices(vertices,indices,[&](int32_t a,int32_t b,int32_t c){out.insert(out.end(),{a,b,c});});
    std::cout<<kept;
    for (const auto value:out) std::cout<<' '<<value;
    std::cout<<'\n';
    return 0;
}
