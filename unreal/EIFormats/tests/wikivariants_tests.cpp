#include "../EIFormats_wikivariants.h"
#include "ei_test.h"
#include "../EIFormats_wikibrowse.h"
#include <cstdlib>

namespace {
ei::DbValue variantNumber(double value){ei::DbValue out;out.kind=ei::DbValue::Kind::Number;out.n=value;return out;}
ei::DbValue variantName(const char* value){ei::DbValue out;out.kind=ei::DbValue::Kind::String;out.s=value;return out;}
}
EI_TEST_CASE(testWikiVariantNumbers,"wiki selected material numbers preserve prototype range and loaded source isolation") {
 ei::GameData source;source.db=std::make_shared<ei::Database>();
 source.db->appendMissing("weapons",{{{"name",variantName("sword")},{"min_damage",variantNumber(3)},{"max_damage",variantNumber(5)},
  {"weight",variantNumber(2)},{"durability",variantNumber(40)},{"slots",variantNumber(2)},{"mana",variantNumber(3)}}});
 source.db->appendMissing("materials",{{{"name",variantName("bronze")},{"damage",variantNumber(1.5)},{"weight",variantNumber(2)},
  {"durability",variantNumber(2)},{"slots",variantNumber(4)},{"mana",variantNumber(6)}}});
 const auto view=ei::wiki::variants::itemNumbers(source,"sword.bronze@3~1");
 CHECK(view.valid && view.weapon && !view.armor && !view.blueprint);
 CHECK(view.minimum==4.5 && view.maximum==12 && view.weight==4 && view.durability==80 && view.slots==6 && view.energy==9);
 CHECK(view.base=="sword" && view.material=="bronze");
 const auto plain=ei::wiki::variants::itemNumbers(source,"sword");CHECK(plain.minimum==3 && plain.maximum==8);
 CHECK(!ei::wiki::variants::itemNumbers(source,"missing.bronze").valid);
 const auto blueprint=ei::wiki::variants::itemNumbers(source,"bp:sword");CHECK(blueprint.valid && blueprint.blueprint && blueprint.components==1 && blueprint.weight==0);
 CHECK(source.db->table("weapons").size()==1 && source.db->table("materials").size()==1);
}
EI_TEST_CASE(testWikiVariantSpellNumbers,"wiki spell view validates real code fields and keeps repeated rune order") {
 ei::GameData source;source.db=std::make_shared<ei::Database>();
 ei::DbValue allowed;allowed.kind=ei::DbValue::Kind::Bytes;allowed.bytes={1,1,1,1,1};
 source.db->appendMissing("spell_prototypes",{{{"name",variantName("Localized prototype")},{"code",variantName("arrow")},
  {"subtype",variantName("fire")},{"effect",variantNumber(4)},{"mana",variantNumber(5)},{"complex",variantNumber(2)},{"mods",allowed}}});
 source.db->appendMissing("spell_modifiers",{{{"name",variantName("Localized modifier")},{"code",variantName("e1")},
  {"type",variantNumber(3)},{"value",variantNumber(.5)},{"mana",variantNumber(2)},{"complex",variantNumber(3)}}});
 const auto view=ei::wiki::variants::spellNumbers(source,"keystone:arrow{e1;e1}");
 CHECK(view.valid && view.code=="arrow" && view.school=="elemental");
 CHECK(view.power==8 && view.stamina==9 && view.complexity==8);
 CHECK(view.runes==std::vector<std::string>({"e1","e1"}));
 CHECK(!ei::wiki::variants::spellNumbers(source,"arrow{missing}").valid);
 CHECK(!ei::wiki::variants::spellNumbers(source,"missing{e1}").valid);
 CHECK(!ei::wiki::variants::spellNumbers(source,"arrow{e1;e1;e1;e1;e1;e1;e1;e1;e1}").valid);
 CHECK(ei::Database::number(*ei::play::spellPrototype(*source.db,"arrow"),"effect")==4);
}
EI_TEST_CASE(testWikiComputedArticleRows,"wiki computed rows replace raw adjustments and duplicate spell stamina") {
 ei::GameData source;source.db=std::make_shared<ei::Database>();
 source.texts=ei::ResArchive::fromBytes(ei::Bytes{0x3c,0xe2,0x9c,0x01,0,0,0,0,16,0,0,0,0,0,0,0});
 // A text view keeps synthetic archive prose separate from the immutable DB.
 const std::map<std::string,std::string> archive={
  {"weapon unique_sword","Ancient sword\nPreserved mod prose: Price: -7 is an inscription."},
  {"spell arrow","Fire arrow\nPreserved spell prose."},
  {"modifier e1","Extra Effect\nDoubles power."},
  {"material steel","Steel\nA metal."}};
 auto game=source.textView([archive](const std::string& key,const std::string& raw){const auto found=archive.find(key);return found==archive.end()?raw:found->second;});
 game->db->appendMissing("weapons",{{{"name",variantName("unique sword")},{"material_type",variantName("metal")},
  {"min_damage",variantNumber(2)},{"max_damage",variantNumber(1)},{"price",variantNumber(-14000)},{"components",variantNumber(3)}}});
 game->db->appendMissing("materials",{{{"name",variantName("steel")},{"type",variantName("metal")},
  {"damage",variantNumber(2)},{"price",variantNumber(5000)}}});
 ei::DbValue allowed;allowed.kind=ei::DbValue::Kind::Bytes;allowed.bytes={1,1,1,1,1};
 game->db->appendMissing("spell_prototypes",{{{"name",variantName("Fire Arrow prototype")},{"code",variantName("arrow")},
  {"effect",variantNumber(4)},{"mana",variantNumber(5)},{"mods",allowed}}});
 game->db->appendMissing("spell_modifiers",{{{"name",variantName("Extra Effect")},{"code",variantName("e1")},
  {"type",variantNumber(3)},{"value",variantNumber(.5)},{"mana",variantNumber(2)}}});
 const auto live=ei::play::tuning();const auto rowsBefore=game->db->table("weapons");
 CHECK(ei::wiki::variants::defaultItem(*game,"unique sword")=="unique sword.steel");
 const bool negative=std::getenv("EI_WIKI_STATS_NEGATIVE_CONTROL")!=nullptr;
 for(const std::string language:{"en","ru","de"}) {
  auto pages=ei::wiki::build(*game,{});
  const auto context=ei::wiki::browse::itemContext(*game->db,"spell:arrow{e1;e1}");
  CHECK(ei::wiki::browse::addContext(pages,*game,context));
  if(!negative)ei::wiki::variants::replaceComputed(pages,*game,language);
  const auto& item=pages.at("item/unique sword").body;
  const auto& spell=pages.at(context.key).body;
  CHECK(item.find(ei::wiki::variants::text("Damage",language)+": 4–6")!=std::string::npos);
  CHECK(item.find(ei::wiki::variants::text("Base value",language)+": 1000")!=std::string::npos);
  CHECK(item.find("Preserved mod prose: Price: -7 is an inscription.")!=std::string::npos);
  const std::string stamina=ei::wiki::variants::text("Stamina cost",language)+": ";
  const auto first=spell.find(stamina);
  CHECK(first!=std::string::npos && spell.find(stamina,first+stamina.size())==std::string::npos);
  CHECK(spell.find(stamina+"9")!=std::string::npos && spell.find("Preserved spell prose.")!=std::string::npos);
  const auto selected=ei::wiki::variants::body(*game,"item/unique sword","unique sword.steel@3",language);
  CHECK(selected && selected->find(ei::wiki::variants::text("Damage",language)+": 4–6")!=std::string::npos);
 }
 CHECK(game->db->table("weapons").size()==rowsBefore.size());
 CHECK(ei::Database::number(game->db->table("weapons")[0],"price")==-14000);
 CHECK(ei::play::tuning().hpVal==live.hpVal && ei::play::tuning().mpVal==live.mpVal);
}
