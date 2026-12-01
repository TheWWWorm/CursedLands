#pragma once
#include <string>
namespace ei::walk_timestamps {
struct SampleKey { int index=-1; char axis=0; };
// Only the existing 19 Walk fixture coordinate pairs, never arbitrary campaign variables.
inline SampleKey sampleKey(const std::string& key) {
    if(key.size()<9 || key.size()>10 || key.compare(0,7,"t.walk.")!=0 || (key[7]!='x' && key[7]!='y')) return {};
    const std::string digits=key.substr(8);
    if(digits.empty() || (digits.size()>1 && digits[0]=='0')) return {};
    int index=0;
    for(char c:digits) { if(c<'0'||c>'9') return {}; index=index*10+c-'0'; }
    return index<=18 ? SampleKey{index,key[7]} : SampleKey{};
}
}
