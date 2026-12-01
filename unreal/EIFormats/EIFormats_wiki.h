#pragma once

#include "EIFormats_sidequests.h"
#include <string_view>

namespace ei::wiki {

// Keys stay internal. Titles, prose, properties and related-page captions
// come from the installation and its selected language.
struct Article {
	std::string key, category, title, body;
	std::vector<std::string> related;
	bool listed = true; // incomplete recipes remain deep-linkable, outside ordinary search
};

using Catalog = std::map<std::string, Article>;
// SHA-256 of UTF-8 bytes, for the reviewed article/source fingerprints. The
// caller normalizes CR and outer whitespace as WikiLore.fingerprint does.
std::string fingerprint(std::string_view text);
std::string itemKey(const std::string& specification);
Catalog build(const GameData& game, const std::vector<sidequests::Quest>& sideQuests);

} // namespace ei::wiki
