#include "../EIFormats_wikisavedspells.h"
#include "ei_test.h"

namespace {
ei::DbValue savedSpellName(const char* name){ei::DbValue value;value.kind=ei::DbValue::Kind::String;value.s=name;return value;}
ei::DbValue savedSpellNumber(double number){ei::DbValue value;value.kind=ei::DbValue::Kind::Number;value.n=number;return value;}
ei::wiki::library::Record savedSpellRecord(const char* name,const char* type,const char* campaign,const char* spell,std::vector<std::string> runes) {
 ei::wiki::library::Record record;record.id=name;record.name=name;record.type=type;record.plan=ei::wiki::plan::blank(campaign);
 ei::wiki::plan::Entry entry;entry.key=std::string("spell/")+spell;entry.spell=spell;entry.runes=std::move(runes);record.plan.entries.push_back(entry);return record;
}
}
// AUD-7999664: the item constructor offers the current campaign's saved spell recipes with all their runes, as Godot's
// wiki_camp_constructor.gd does; before, only base spells were listed and a named rune combination could not be chosen.
EI_TEST_CASE(testWikiConstructorSavedSpells,"wiki constructor offers the campaign's saved spell recipes with their runes") {
 using namespace ei::wiki::constructor;
 ei::GameData owner;owner.db=std::make_shared<ei::Database>();
 owner.db->appendMissing("weapons",{{{"name",savedSpellName("blade")},{"material_type",savedSpellName("metal")},{"deconstructable",savedSpellNumber(1)},
  {"slots",savedSpellNumber(5)},{"mana",savedSpellNumber(10)},{"components",savedSpellNumber(2)},{"price",savedSpellNumber(50)}}});
 owner.db->appendMissing("materials",{{{"name",savedSpellName("steel")},{"type",savedSpellName("metal")},{"slots",savedSpellNumber(4)},{"mana",savedSpellNumber(5)},{"price",savedSpellNumber(10)}}});
 ei::DbValue allowed;allowed.kind=ei::DbValue::Kind::Bytes;allowed.bytes={1,1,1,1,0};
 owner.db->appendMissing("spell_prototypes",{{{"name",savedSpellName("Arrow")},{"code",savedSpellName("arrow")},{"mods",allowed},{"mana",savedSpellNumber(2)},{"complex",savedSpellNumber(1)},{"price",savedSpellNumber(20)}}});
 owner.db->appendMissing("spell_modifiers",{
  {{"name",savedSpellName("Effect")},{"code",savedSpellName("e1")},{"type",savedSpellNumber(3)},{"complex",savedSpellNumber(1)},{"mana",savedSpellNumber(1)}},
  {{"name",savedSpellName("Trigger")},{"code",savedSpellName("it")},{"type",savedSpellNumber(9)},{"complex",savedSpellNumber(1)},{"mana",savedSpellNumber(2)}}});
 auto game=owner.textView([](const std::string& key,const std::string& raw){if(key=="instr blade")return std::string("Blade");return raw;});
 ei::wiki::Catalog pages;pages["spell/arrow"].title="Arrow";pages["item/blade"].title="Blade";
 const std::vector<ei::wiki::library::Record> records{
  savedSpellRecord("Triggered arrow","spell","base","arrow",{"it","e1"}),
  savedSpellRecord("Other campaign","spell","lost_in_astral","arrow",{"it"}),
  savedSpellRecord("A character","character","base","arrow",{"it"}),
  savedSpellRecord("Unknown spell","spell","base","missing",{}),
  savedSpellRecord("Plain arrow","spell","base","arrow",{}),
 };
 const auto saved=savedSpells(*game,pages,records,"base");
 CHECK(saved.size()==2);if(saved.size()!=2)return;
 CHECK(saved[0].id=="arrow{it;e1}" && saved[0].title=="Triggered arrow" && saved[0].enabled);
 CHECK(saved[1].id=="arrow" && saved[1].title=="Plain arrow");
 CHECK(savedSpells(*game,pages,records,"lost_in_astral").size()==1);
 // Choosing the named recipe puts its whole rune list on the item, which then fits (a triggered rune), as the
 // base spell plus the same runes added by hand would.
 auto draft=open(*game,"item/blade","blade.steel");CHECK(draft.mode==Mode::Item);
 CHECK(selectSpell(*game,draft,saved[0].id)==Result::Applied && draft.spell=="arrow{it;e1}");
 const auto chosen=inspect(*game,draft);CHECK(chosen.applicable && chosen.draftSpell.valid);
 auto byHand=open(*game,"item/blade","blade.steel");selectSpell(*game,byHand,"arrow");addRune(*game,byHand,"it");addRune(*game,byHand,"e1");
 const auto manual=inspect(*game,byHand);
 CHECK(chosen.result==manual.result && chosen.value==manual.value && chosen.construction==manual.construction);
}
