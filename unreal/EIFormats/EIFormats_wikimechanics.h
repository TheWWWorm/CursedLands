#pragma once
#include "EIFormats_wiki.h"

namespace ei::wiki {
struct MechanicsRules {
 int armorFormula=0;
 // The UI language can differ from the original edition (especially LiA).
 std::string language;
 bool plannerAvailable=false;
};
struct MechanicsSpellExample {
 std::string key, title;
 double power=0, stamina=0, radius=0;
};
struct MechanicsPoolExample { float attribute=0, health=0, stamina=0; };
struct MechanicsExamples {
 std::array<float,3> aim{};
 float backstab=3;
 std::vector<MechanicsSpellExample> spells;
 std::array<MechanicsPoolExample,3> pools{};
};
// Uses only this view's AI/DB and the catalog's readable localized captions;
// neither the live global tuning nor either input is mutated.
MechanicsExamples mechanicsExamples(const GameData& game,const Catalog& pages,const std::string& language = {});
std::string mechanicsText(const std::string& key,const std::string& language);
// Five substantive formula/example pages; planning is exposed once its actual
// construction controls are available, not as a nonfunctional action.
void appendMechanics(Catalog& pages,const GameData& game,const MechanicsRules& rules = {});
}
