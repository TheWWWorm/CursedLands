// The remake option smile_faces' fight bookkeeping (EIFormats_smiles.h;
// game/smile_faces.gd battle_tick / _won).
#include "../EIFormats_smiles.h"
#include "../EIFormats_talk.h"
#include "../EIFormats_music.h"
#include "../EIFormats_options.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testSmileFights, "smile_faces won fights") {
	smiles::Tracker t;
	CHECK(!t.tick(false) && !t.active);
	CHECK(!t.tick(true) && t.active);
	CHECK(!t.tick(false) && t.quiet == 1);
	CHECK(!t.tick(true) && t.quiet == 0);  // engaged again
	CHECK(!t.tick(false) && t.tick(false) && !t.active);
	CHECK(!t.tick(false));  // report this fight only once
	// _won: a foe beaten and none of the others near the party.
	CHECK(smiles::won({{true, false}, {false, false}}));
	CHECK(!smiles::won({{true, false}, {false, true}}));   // the party broke off
	CHECK(!smiles::won({{false, false}, {false, false}})); // nobody beaten (they walked away)
	CHECK(!smiles::won({{true, false}}, false));           // no living party member
	CHECK(!smiles::won({}));
	CHECK(smiles::Code == 0x30 && smiles::Quiet == 2 && smiles::Check == 0.25f && smiles::Near == 15.0f);
}

EI_TEST_CASE(testQuestSmiles, "quest journal and briefing smiles") {
	std::set<std::string> completed;
	const auto quest = play::questVar("q.gipat.dragon");
	CHECK(!smiles::recordCompletion(completed, quest, 1));  // opened
	CHECK(!smiles::recordCompletion(completed, play::questVar("q.gipat.dragon.1"), 2));
	CHECK(!smiles::recordCompletion(completed, quest, 3));  // withdrawn
	CHECK(smiles::recordCompletion(completed, quest, 2));
	CHECK(!smiles::recordCompletion(completed, quest, 2));
	CHECK(!smiles::recordCompletion(completed, play::questVar("q.ingos.dragon"), 2));  // same id
	CHECK(!smiles::recordCompletion(completed, play::questVar("not.a.quest"), 2));
	CHECK(smiles::recordCompletion(completed, play::questVar("q.gipat.scroll"), 2));
	talk::Reward reward;
	reward.takeItems.emplace_back("key");
	reward.giveQuests.emplace_back("q.gipat.scroll");
	CHECK(!reward.grantsReward());
	reward.money = 1;
	CHECK(reward.grantsReward());
	reward.money = -1;
	CHECK(!reward.grantsReward());
	reward.experience = 1;
	CHECK(reward.grantsReward());
	reward.experience = 0;
	reward.giveItems.emplace_back("potion");
	CHECK(reward.grantsReward());
}

EI_TEST_CASE(testCombatRunning, "combat running and hostile spells") {
	for (const char* spell : {"arrow", "lightning", "acid_ray", "fireball", "inv_lit", "acid_column", "firewall", "litnwall", "acid_fog"}) {
		CHECK(!options::freeRunning(false, true, true, music::hostileCast(spell)));
	}
	for (const char* spell : {"healing", "antimagic", "campfire", "rick_magic"}) {
		CHECK(options::freeRunning(false, true, true, music::hostileCast(spell)));
	}
	CHECK(!options::freeRunning(false, false, true, false));  // a pet or script-controlled NPC
	CHECK(options::freeRunning(true, false, false, true));    // GodMode includes these units
}
