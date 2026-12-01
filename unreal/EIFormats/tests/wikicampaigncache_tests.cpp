#include "../EIFormats_wikicampaigncache.h"
#include "ei_test.h"

// AUD-c8aa3f1: browse LiA's wiki from the base game, pick another LiA installation through Game files, browse again:
// the wiki must read the new folder. The port's cache was keyed by campaign alone and kept the first folder's data.
EI_TEST_CASE(testWikiCampaignCacheFollowsTheFolder, "the wiki's other-campaign data follows its installation folder") {
	struct Data { std::string title; };
	int opens = 0;
	const auto open = [&opens](const std::string& root) -> std::shared_ptr<Data> {
		if (root.empty()) return nullptr;
		++opens;
		return std::make_shared<Data>(Data{root == "C:/LiA-ru" ? "Проклятые земли" : "Evil Islands"});
	};
	ei::wiki::CampaignCache<Data> cache;
	const auto first = cache.get("lost_in_astral", "C:/LiA-en", open);
	CHECK(first && first->title == "Evil Islands" && opens == 1);
	CHECK(cache.get("lost_in_astral", "C:/LiA-en", open) == first && opens == 1);  // browsing again keeps the copy
	// The folder changes: the next browse reads the new installation (before: the old copy).
	const auto second = cache.get("lost_in_astral", "C:/LiA-ru", open);
	CHECK(second && second != first && second->title == "Проклятые земли" && opens == 2);
	// Game files remembering another folder drops the stale copy at once; the same folder keeps it.
	CHECK(!cache.remember("lost_in_astral", "C:/LiA-ru") && cache.find("lost_in_astral") == second);
	CHECK(cache.remember("lost_in_astral", "C:/LiA-en") && !cache.find("lost_in_astral"));
	CHECK(!cache.remember("cursed_lands", "C:/EI"));
	// A folder that cannot be opened leaves nothing behind.
	CHECK(!cache.get("lost_in_astral", "", open) && !cache.find("lost_in_astral"));
}
