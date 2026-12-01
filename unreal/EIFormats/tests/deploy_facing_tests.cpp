// Original deployment heading, independently of camera/figure coordinate bases.
#include "../EIFormats.h"
#include "ei_test.h"
using namespace ei;
EI_TEST_CASE(testDeployFacingAngles, "campaign deployment body heading and view fallback") {
 const auto z = daylight::zoneById("#zone gz1g gipat game\n#res\nzone1 zone1\n#exit 1\nnone 0\n#deploy\n49 133 59 143\n#view\n90\n#exit 2\nnone 0\n#view\n270\n#deployangle\n0\n#exit 3\nnone 0\n#view\n15\n#deployangle\n95\n", "gz1g");
 CHECK(z.found && z.exits.size()==3);
 CHECK(!z.exits[0].hasDeployAngle && near(z.exits[0].viewDegrees,90));
 CHECK(near(daylight::deployFacingDegrees(z,1),90)); // actual zone1 entrance fallback
 CHECK(z.exits[1].hasDeployAngle && near(z.exits[1].deployAngle,0));
 CHECK(near(daylight::deployFacingDegrees(z,2),-90)); // explicit zero must not mean absent
 CHECK(near(daylight::deployFacingDegrees(z,3),5)); // original cage-style deploy95, camera15
 CHECK(near(daylight::deployFacingDegrees(z,0),0));
 CHECK(near(daylight::deployFacingDegrees(z,4),0));
 for (int angle : {0,90,180,270,-90,540}) {
  auto e=daylight::zoneById("#zone x gipat game\n#exit 1\nnone 0\n#view\n"+std::to_string(angle)+"\n", "x");
  CHECK(near(daylight::deployFacingDegrees(e,1),float(angle)));
  // UE actorYaw=-EIheading, plus FigureYaw=-90, maps to Godot Y=(heading+90).
  const float rad=3.14159265358979323846f/180;
  const float ueYaw=-daylight::deployFacingDegrees(e,1);
  CHECK(near(std::cos(-(ueYaw-90)*rad),std::cos((angle+90)*rad)));
  CHECK(near(std::sin(-(ueYaw-90)*rad),std::sin((angle+90)*rad)));
 }
 const auto repeated=daylight::zoneById("#zone x gipat game\n#exit 1\nnone 0\n#view\n10\n#view\n120\n#deployangle\n0\n#deployangle\n180\n#exit 2\nnone 0\n", "x");
 CHECK(near(daylight::deployFacingDegrees(repeated,1),90));
 CHECK(near(daylight::deployFacingDegrees(repeated,2),0));
}
