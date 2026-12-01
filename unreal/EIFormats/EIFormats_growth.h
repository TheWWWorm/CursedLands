#pragma once
#include "EIFormats.h"

namespace ei::play {
// Skills.base_pool with an explicit campaign snapshot. Reference readers must
// never replace live tuning merely to calculate another campaign's examples.
inline float basePoolWithTuning(float totalExp, float attribute, const Tuning& values, bool mana = false) {
 const auto& v=mana?values.mpVal:values.hpVal;
 const double e=std::max(double(totalExp),1.0);
 return float(attribute/double(v[0])*double(v[1])*std::pow(double(v[3]),std::log(e/double(v[2]))/std::log(double(v[4]))));
}
}
