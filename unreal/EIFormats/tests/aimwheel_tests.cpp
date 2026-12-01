#include "../EIFormats_gamepad.h"
#include "ei_test.h"
#include <cmath>

// PadField.AIM_ANGLES, PadWheel._geom and hover for the Alt wheel.
EI_TEST_CASE(testAimWheelGeometry, "aimed strike wheel: sectors, centre and placement") {
	using namespace ei::pad;
	CHECK(aimAngles().size() == 6);
	// At 2560 x 1440, in the middle of the window: 1440 x 0.25 x 0.5 = 180 px.
	const AimWheelGeom g = aimWheelGeom(2560, 1440);
	CHECK(std::fabs(g.radius - 180) < 1e-6);
	CHECK(std::fabs(g.cell - 61.2) < 1e-6);
	CHECK(std::fabs(g.k - 1.2) < 1e-6);
	CHECK(std::fabs(g.x - 1280) < 1e-6);
	CHECK(std::fabs(g.y - (720 - 1440 * .06)) < 1e-6);
	// Every part from its own direction: head up, right limbs right, left limbs left, body down.
	const auto at = [&](double degrees) {
		const double a = degrees * 3.14159265358979323846 / 180;
		return aimWheelHover(g, g.x + std::sin(a) * g.radius, g.y - std::cos(a) * g.radius, -1);
	};
	CHECK(at(0) == 0);
	CHECK(at(180) == 1);
	CHECK(at(300) == 2);
	CHECK(at(60) == 3);
	CHECK(at(240) == 4);
	CHECK(at(120) == 5);
	// Inside the ring: the centre, Default. Just outside: a part.
	CHECK(aimWheelHover(g, g.x + 90, g.y, 3) == -1);
	CHECK(aimWheelHover(g, g.x + g.radius * .53, g.y, -1) >= 0);
	// A boundary keeps the current part rather than alternating (8 degrees).
	const double a = 33 * 3.14159265358979323846 / 180;
	CHECK(aimWheelHover(g, g.x + std::sin(a) * g.radius, g.y - std::cos(a) * g.radius, 0) == 0);
	CHECK(aimWheelHover(g, g.x + std::sin(a) * g.radius, g.y - std::cos(a) * g.radius, -1) == 3);
	// At the pointer, clear of the edges; the text below keeps its room.
	const AimWheelGeom corner = aimWheelGeom(2560, 1440, true, 0, 1440);
	const double outer = corner.radius + corner.cell * 1.35;
	CHECK(std::fabs(corner.x - 300 * corner.k) < 1e-6);
	CHECK(std::fabs(corner.y - (1440 - outer - 120 * corner.k)) < 1e-6);
	const AimWheelGeom middle = aimWheelGeom(2560, 1440, true, 1000, 700);
	CHECK(std::fabs(middle.x - 1000) < 1e-6 && std::fabs(middle.y - 700) < 1e-6);
}
#include <limits>
