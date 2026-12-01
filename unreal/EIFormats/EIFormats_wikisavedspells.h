#pragma once
#include "EIFormats_wikiconstructor.h"
#include "EIFormats_wikilibrary.h"

namespace ei::wiki::constructor {
// The constructor's saved recipes (Godot wiki_camp_constructor.gd): every saved spell of the current campaign whose
// plan row is valid, with its complete rune list as the choice id, in library order. AUD-7999664.
std::vector<Choice> savedSpells(const GameData& game,const Catalog& pages,const std::vector<library::Record>& records,const std::string& campaign);
}
