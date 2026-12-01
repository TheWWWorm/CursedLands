// Game.revive_target / Revive.order's helper, one rule for every seat (EIFormats_revive.h, CL-330).
#include "../EIFormats_revive.h"
#include "ei_test.h"

namespace rv = ei::revive;

EI_TEST_CASE(testReviveTargetOneRule, "revive target one rule for every seat") {
	rv::Unit body;
	body.id = 7;
	body.visible = body.party = body.heroRecord = true;
	rv::Unit closer;
	closer.id = 1;
	closer.alive = closer.visible = closer.heroRecord = closer.obeys = true;
	closer.x = 100;
	rv::Unit farther = closer;
	farther.id = 2;
	farther.x = 400;
	CHECK(rv::revivable(body, true));
	CHECK(rv::helper(body, true, {farther, closer}) == 1);  // the nearest helps
	CHECK(rv::helper(body, true, {closer, closer}) == 0);   // the first of equals
	CHECK(rv::helper(body, true, {}) == -1);
	// The body: the option (a guest's is the host's), shown, a party unit, a hero record, fallen.
	CHECK(rv::helper(body, false, {closer}) == -1);
	rv::Unit unshown = body;
	unshown.visible = false;  // script-hidden or fogged: a guest's row says so, the host's unit too
	CHECK(!rv::revivable(unshown, true) && rv::helper(unshown, true, {closer}) == -1);
	rv::Unit stray = body;
	stray.party = false;
	CHECK(rv::helper(stray, true, {closer}) == -1);
	rv::Unit animal = body;
	animal.heroRecord = false;
	CHECK(rv::helper(animal, true, {closer}) == -1);
	rv::Unit living = body;
	living.alive = true;
	CHECK(rv::helper(living, true, {closer}) == -1);
	// The helper: may be ordered (a script block refuses), living, shown, a hero record, not the body itself.
	rv::Unit blocked = closer;
	blocked.obeys = false;
	CHECK(rv::helper(body, true, {blocked}) == -1);
	CHECK(rv::helper(body, true, {blocked, farther}) == 1);
	rv::Unit dead = closer;
	dead.alive = false;
	CHECK(rv::helper(body, true, {dead}) == -1);
	rv::Unit hidden = closer;
	hidden.visible = false;
	CHECK(rv::helper(body, true, {hidden}) == -1);
	rv::Unit pet = closer;
	pet.heroRecord = false;
	CHECK(rv::helper(body, true, {pet}) == -1);
	rv::Unit self = closer;
	self.id = body.id;
	CHECK(rv::helper(body, true, {self}) == -1);
}
