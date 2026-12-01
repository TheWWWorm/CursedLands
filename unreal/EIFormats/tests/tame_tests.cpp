// Taming (EIFormats_tame.h): the stage thresholds of Spells.tame and the
// charm's repeat for a player's caster.
#include "../EIFormats_tame.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testTameStages, "tame stages") {
	// Stage s needs power > s x 10 + tame skills.
	CHECK(!spells::tameSucceeds(0, 5.0f, 5.0f, false));
	CHECK(spells::tameSucceeds(0, 5.5f, 5.0f, false));
	CHECK(!spells::tameSucceeds(1, 15.0f, 5.0f, false));
	CHECK(spells::tameSucceeds(2, 25.5f, 5.0f, false));
	CHECK(!spells::tameSucceeds(0, 100.0f, 0.0f, true));  // a player's unit
	bool ok = false;
	// A player's charm: to the pet stage in one cast, or nothing.
	CHECK(spells::charmStages(0, 26.0f, 5.0f, false, true, false, ok) == 3 && ok);
	CHECK(spells::charmStages(0, 16.0f, 5.0f, false, true, false, ok) == 0 && !ok);
	CHECK(spells::charmStages(0, 6.0f, 5.0f, false, true, false, ok) == 0 && !ok);
	CHECK(spells::charmStages(0, 5.0f, 5.0f, false, true, false, ok) == 0 && !ok);
	// The remake's zone1 boar (tame skills 0) and the plain charm (power 10).
	CHECK(spells::charmStages(0, 10.0f, 0.0f, false, true, false, ok) == 0 && !ok);
	// A stage another side began stays when the first try fails.
	CHECK(spells::charmStages(2, 6.0f, 5.0f, false, true, false, ok) == 2 && !ok);
	CHECK(spells::charmStages(2, 6.0f, 5.0f, false, true, true, ok) == 0 && !ok);
	CHECK(spells::charmStages(2, 26.0f, 5.0f, false, true, false, ok) == 3 && ok);
	// An NPC's: one stage a cast.
	CHECK(spells::charmStages(0, 26.0f, 5.0f, false, false, false, ok) == 1 && ok);
	CHECK(spells::charmStages(1, 26.0f, 5.0f, false, false, true, ok) == 2 && ok);
}

EI_TEST_CASE(testNpcTamingStopsAtStageTwo, "NPC taming stops at stage two") {
	bool ok = false;
	int stage = spells::charmStages(2, 25.5f, 5.0f, false, false, false, ok);
	CHECK(stage == 2 && ok);
	stage = spells::charmStages(stage, 35.5f, 5.0f, false, false, true, ok);
	CHECK(stage == 2 && ok);
	CHECK(spells::charmStages(stage, 25.0f, 5.0f, false, true, false, ok) == 2 && !ok);
	CHECK(spells::charmStages(stage, 25.5f, 5.0f, false, true, false, ok) == spells::PetStage && ok);
}

EI_TEST_CASE(testPetParty, "pet party key") {
	CHECK(spells::petParty("cursed_lands", "Disguise") == "Disguise" && spells::petParty("cursed_lands", "").empty());
	CHECK(spells::petParty("lost_in_astral", "FSusel").empty() && spells::petParty("lost_in_astral", "").empty());
	CHECK(spells::petParty("lost_in_astral", "Shaina") == "Shaina");
}

EI_TEST_CASE(testSavedPetOwnership, "saved taming keeps pet ownership separate from stage") {
	CHECK(!spells::savedPet(3, true, false, false));
	CHECK(!spells::savedPet(4, true, false, false));
	CHECK(spells::savedPet(3, true, true, false));
	CHECK(spells::savedPet(3, false, false, true));
	CHECK(spells::savedPet(3, false, false, false));
	CHECK(!spells::savedPet(2, false, false, false));
}
