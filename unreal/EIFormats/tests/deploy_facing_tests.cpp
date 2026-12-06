// Original deployment heading, independently of camera/figure coordinate bases.
#include "../EIFormats.h"
#include "ei_test.h"
using namespace ei;
// ACC-53f4846: game.exe 0x590700 turns a deployed party by one angle (0x5908d5..0x5908ff): the exit's #deployangle,
// else atan2(start - map centre) - pi/2, the start being the middle of the exit's #deploy rectangle. #view only
// places the camera. The body faces that angle less a quarter turn. Before, an exit without #deployangle faced the
// party along #view.
EI_TEST_CASE(testDeployFacingAngles, "campaign deployment body heading: #deployangle, else toward the map centre") {
 const auto z = daylight::zoneById("#zone gz1g gipat game\n#res\nzone1 zone1\n#exit 1\nnone 0\n#deploy\n49 133 59 143\n#view\n90\n#exit 2\nnone 0\n#view\n270\n#deployangle\n0\n#exit 3\nnone 0\n#view\n15\n#deployangle\n95\n", "gz1g");
 CHECK(z.found && z.exits.size()==3);
 CHECK(!z.exits[0].hasDeployAngle && near(z.exits[0].viewDegrees,90));
 // zone1 (8 x 6 sectors, 256 x 192 m), entrance 1 at (54, 138): atan2(42, -74) - 90 = 60.42, less 90 = -29.58.
 const Vec2 start = daylight::deployCentre(z, 1, 256.0f, 192.0f);
 CHECK(near(start.x,54) && near(start.y,138));
 CHECK(near(daylight::deployFacingDegrees(z,1,start,256.0f,192.0f),-29.5778f,1e-3f)); // before: 90 (#view)
 CHECK(near(daylight::deployFacingDegrees(z,1,start,256.0f,192.0f),
  daylight::deployLineRadians(z,1,start,256.0f,192.0f)*180.0f/3.1415927f-90.0f));
 CHECK(z.exits[1].hasDeployAngle && near(z.exits[1].deployAngle,0));
 CHECK(near(daylight::deployFacingDegrees(z,2,start,256.0f,192.0f),-90)); // explicit zero must not mean absent
 CHECK(near(daylight::deployFacingDegrees(z,3,start,256.0f,192.0f),5)); // original cage-style deploy95, camera15
 CHECK(near(daylight::deployFacingDegrees(z,0,start,256.0f,192.0f),daylight::deployLineRadians(z,0,start,256.0f,192.0f)*180.0f/3.1415927f-90.0f)); // no such exit: the centre rule
 CHECK(near(daylight::deployFacingDegrees(z,4,start,256.0f,192.0f),daylight::deployLineRadians(z,4,start,256.0f,192.0f)*180.0f/3.1415927f-90.0f)); // no such exit: the centre rule
 // #view never turns the party: the same exit with any camera heading faces the same way.
 for (int angle : {0,90,180,270,-90,540}) {
  auto e=daylight::zoneById("#zone x gipat game\n#exit 1\nnone 0\n#deploy\n10 20 14 24\n#view\n"+std::to_string(angle)+"\n", "x");
  const Vec2 at = daylight::deployCentre(e, 1, 64.0f, 64.0f);
  // (12, 22) on a 64 m map: atan2(-10, -20) - 90 deg = -243.43, less 90 = -333.43.
  CHECK(near(daylight::deployFacingDegrees(e,1,at,64.0f,64.0f),
   float(std::atan2(-10.0,-20.0)*180.0/3.14159265358979323846)-180.0f,1e-3f));
 }
 const auto repeated=daylight::zoneById("#zone x gipat game\n#exit 1\nnone 0\n#view\n10\n#view\n120\n#deployangle\n0\n#deployangle\n180\n#exit 2\nnone 0\n", "x");
 CHECK(near(daylight::deployFacingDegrees(repeated,1,{32,32},64.0f,64.0f),90));
 // No #deploy: the party stands at the map centre, atan2(0, 0) = 0, so -90 less a quarter turn.
 CHECK(near(daylight::deployFacingDegrees(repeated,2,daylight::deployCentre(repeated,2,64.0f,64.0f),64.0f,64.0f),-180));
}
