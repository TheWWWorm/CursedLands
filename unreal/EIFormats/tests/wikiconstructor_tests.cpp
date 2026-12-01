#include "../EIFormats_wikiconstructor.h"
#include "../EIFormats_wikireferencesource.h"
#include "../EIFormats_shops.h"
#include "../EIFormats_astralpatch.h"
#include "ei_test.h"
#include "wikiconstructor_golden.h"
#include <cstdlib>
#include <cctype>
#include <cstring>

namespace {
ei::DbValue constructorTestName(const char* name){ei::DbValue value;value.kind=ei::DbValue::Kind::String;value.s=name;return value;}
ei::DbValue constructorTestNumber(double number){ei::DbValue value;value.kind=ei::DbValue::Kind::Number;value.n=number;return value;}
bool constructorTestFloat(double actual,double expected) {
 if(!std::isfinite(actual))return false;
 const double spacing=expected?std::pow(2.,std::floor(std::log2(std::fabs(expected)))-23):std::pow(2.,-149.);
 return std::fabs(actual-expected)<=std::max(1e-9,2*spacing);
}
void constructorTestSpell(const ei::wiki::variants::SpellNumbers& actual,const wikiConstructorGolden::Spell& expected) {
 CHECK(actual.valid==expected.valid);
 CHECK(constructorTestFloat(actual.power,expected.power));CHECK(constructorTestFloat(actual.stamina,expected.stamina));
 CHECK(constructorTestFloat(actual.complexity,expected.complexity));CHECK(constructorTestFloat(actual.range,expected.range));
 CHECK(constructorTestFloat(actual.area,expected.area));CHECK(constructorTestFloat(actual.radius,expected.radius));
 CHECK(constructorTestFloat(actual.duration,expected.duration));CHECK(constructorTestFloat(actual.value,expected.value));
 CHECK(actual.targets==expected.targets && actual.flags==expected.flags && actual.filter==expected.filter);
}
void constructorTestState(const ei::GameData& game,const ei::wiki::constructor::Draft& draft,const wikiConstructorGolden::State& expected) {
 const auto actual=ei::wiki::constructor::inspect(game,draft);
 CHECK(draft.item==expected.item && draft.spell==expected.spell);
 CHECK(actual.valid==expected.valid && actual.applicable==expected.applicable && actual.result==expected.result);
 CHECK(actual.baseValue==expected.baseValue && actual.baseConstruction==expected.baseConstruction);
 CHECK(actual.value==expected.value && actual.construction==expected.construction && actual.components==expected.components);
 CHECK(constructorTestFloat(actual.item.weight,expected.weight));CHECK(constructorTestFloat(actual.item.durability,expected.durability));
 CHECK(actual.item.slots==expected.slots);CHECK(constructorTestFloat(actual.item.energy,expected.energy));
 CHECK(constructorTestFloat(actual.item.minimum,expected.minimum));CHECK(constructorTestFloat(actual.item.maximum,expected.maximum));
 constructorTestSpell(actual.baseSpell,expected.baseSpell);constructorTestSpell(actual.draftSpell,expected.draftSpell);
}
}
EI_TEST_CASE(testWikiConstructorTransactionalDraft,"wiki constructor edits are validated source-scoped drafts without gameplay mutation") {
 using namespace ei::wiki::constructor;
 ei::GameData owner;owner.db=std::make_shared<ei::Database>();
 owner.db->appendMissing("weapons",{{{"name",constructorTestName("blade")},{"material_type",constructorTestName("metal")},{"deconstructable",constructorTestNumber(1)},
  {"slots",constructorTestNumber(5)},{"mana",constructorTestNumber(10)},{"components",constructorTestNumber(2)},{"price",constructorTestNumber(50)}}});
 owner.db->appendMissing("materials",{{{"name",constructorTestName("steel")},{"type",constructorTestName("metal")},{"slots",constructorTestNumber(4)},{"mana",constructorTestNumber(5)},{"price",constructorTestNumber(10)}}});
 ei::DbValue allowed;allowed.kind=ei::DbValue::Kind::Bytes;allowed.bytes={1,1,1,1,0};
 owner.db->appendMissing("spell_prototypes",{{{"name",constructorTestName("Arrow")},{"code",constructorTestName("arrow")},{"mods",allowed},{"mana",constructorTestNumber(2)},{"complex",constructorTestNumber(1)},{"price",constructorTestNumber(20)}}});
 owner.db->appendMissing("spell_modifiers",{
  {{"name",constructorTestName("Effect")},{"code",constructorTestName("e1")},{"type",constructorTestNumber(3)},{"complex",constructorTestNumber(1)},{"mana",constructorTestNumber(1)}},
  {{"name",constructorTestName("Trigger")},{"code",constructorTestName("it")},{"type",constructorTestNumber(9)},{"complex",constructorTestNumber(1)},{"mana",constructorTestNumber(2)}}});
 auto game=owner.textView([](const std::string& key,const std::string& raw){if(key=="instr blade")return std::string("Blade");return raw;});
 owner.db->appendMissing("materials",{{{"name",constructorTestName("troll_green2")},{"type",constructorTestName("metal")}}});
 auto named=game->textView([](const std::string& key,const std::string& raw){return key=="material troll_green"?std::string("Green trollskin"):raw;});
 for(const std::string language:{"en","ru","de"}) {
  named->language=language;named->remakeText=[language](const std::string& key){if(key=="%s (variant %d)")return language=="ru"?std::string("%s (вариант %d)"):language=="de"?std::string("%s (Variante %d)"):key;return key;};
  const auto choices=materials({},*named,open(*named,"item/blade","blade.steel"));CHECK(choices.size()==2);
  CHECK(choices[0].title==ei::wiki::variants::text("Material",language));
  CHECK(choices[1].title==std::string("Green trollskin (")+(language=="ru"?"вариант":language=="de"?"Variante":"variant")+" 2)");
 }
 const auto tuning=ei::play::tuning();auto draft=open(*game,"item/blade","blade.steel@3");
 CHECK(draft.mode==Mode::Item && draft.item=="blade.steel");
 CHECK(selectMaterial(*game,draft,"blade.foreign")==Result::InvalidMaterial && draft.item=="blade.steel");
 CHECK(selectMaterial(*game,draft,"bp:blade")==Result::InvalidMaterial);
 CHECK(selectSpell(*game,draft,"arrow")==Result::Applied && !inspect(*game,draft).applicable);
 CHECK(addRune(*game,draft,"missing")==Result::IncompatibleRune && draft.spell=="arrow");
 CHECK(addRune(*game,draft,"it")==Result::Applied && inspect(*game,draft).applicable);
 CHECK(addRune(*game,draft,"e1")==Result::Applied && draft.spell=="arrow{it;e1}");
 CHECK(removeRune(*game,draft,0)==Result::Applied && draft.spell=="arrow{e1}" && !inspect(*game,draft).applicable);
 CHECK(removeRune(*game,draft,99)==Result::InvalidIndex && draft.spell=="arrow{e1}");
 CHECK(resetRunes(*game,draft)==Result::Applied && draft.spell=="arrow");
 CHECK(selectSpell(*game,draft,"missing")==Result::UnknownSpell && draft.spell=="arrow");
 CHECK(selectSpell(*game,draft,"")==Result::Applied && inspect(*game,draft).result=="blade.steel");
 auto spell=open(*game,"spell/arrow");CHECK(spell.mode==Mode::Spell);
 for(int index=0;index<8;++index)CHECK(addRune(*game,spell,"e1")==Result::Applied);
 const auto full=spell.spell;CHECK(addRune(*game,spell,"e1")==Result::IncompatibleRune && spell.spell==full);
 CHECK(selectSpell(*game,spell,"")==Result::UnknownSpell && spell.spell==full);
 CHECK(open(*game,"item/unknown").mode==Mode::None && open(*game,"spell/missing").mode==Mode::None);
 CHECK(owner.db->table("weapons").size()==1 && owner.db->table("materials").size()==2);
 CHECK(ei::play::tuning().hpVal==tuning.hpVal && ei::play::tuning().mpVal==tuning.mpVal);
}
EI_TEST_CASE(testWikiConstructorActualGodotActions,"wiki constructor replays all306actual Godot states across24cases and6isolated sources") {
 using namespace ei::wiki::constructor;
 if(!std::getenv("EI_WIKI_CONSTRUCTOR_ORIGINAL"))return;
 struct Source {std::unique_ptr<ei::GameData> owner,view;size_t quests=0;};
 std::map<std::string,Source> sources;size_t states=0;
 for(const auto& test:wikiConstructorGolden::Cases) {
  const std::string context=test.context;const auto colon=context.find(':');const auto campaign=context.substr(0,colon),language=context.substr(colon+1);
  if(!sources.count(context)) {
   std::string locale=language;for(char& c:locale)c=char(std::toupper(static_cast<unsigned char>(c)));
   const auto variable=campaign=="lost_in_astral"?std::string("EI_WIKI_VARIANTS_ASTRAL_ROOT"):"EI_WIKI_VARIANTS_BASE_"+locale;
   const char* root=std::getenv(variable.c_str());CHECK(root && *root);if(!root)continue;
   Source source;source.owner=std::make_unique<ei::GameData>();source.owner->root=root;source.owner->language=language;
   source.owner->texts=ei::ResArchive::open(source.owner->findFile("res/texts.res"));source.owner->database=ei::ResArchive::open(source.owner->findFile("res/database.res"));
   CHECK(source.owner->texts && source.owner->database);if(!source.owner->texts || !source.owner->database)continue;
   source.owner->codePage=ei::text::detectCodePage(*source.owner->texts);source.owner->officialAstral=campaign=="lost_in_astral";
   if(source.owner->officialAstral)source.owner->database->entryFilter=[](const std::string& name,const ei::Bytes& bytes){return ei::astral::databaseEntry(name,bytes);};
   source.owner->db=std::make_shared<ei::Database>(ei::Database::load(*source.owner->database));
   source.quests=source.owner->db->table("quest_items").size();source.view=ei::wiki::referenceSource(*source.owner);sources.emplace(context,std::move(source));
  }
  const auto& source=sources.at(context);const auto& game=*source.view;
  CHECK(!craftable(game,"item/unique%20sword"));
  auto draft=open(game,test.key,std::strcmp(test.mode,"item")==0?test.item:test.spell);
  int before=g_failures;constructorTestState(game,draft,test.states[0]);++states;
  for(size_t at=0;at<test.actions.size();++at) {
   const auto& action=test.actions[at];Result result=Result::InvalidDraft;const std::string op=action.op;
   if(op=="material")result=selectMaterial(game,draft,action.value);
   else if(op=="spell")result=selectSpell(game,draft,action.value);
   else if(op=="add")result=addRune(game,draft,action.value);
   else if(op=="remove")result=removeRune(game,draft,action.index);
   else if(op=="reset")result=resetRunes(game,draft);
   CHECK((result==Result::Applied)==action.accepted);constructorTestState(game,draft,test.states[at+1]);++states;
   if(before!=g_failures){std::printf("  Constructor oracle mismatch %s %s action%zu %s\n",test.context,test.key,at,action.op);before=g_failures;}
  }
  CHECK(source.owner->db->table("quest_items").size()==source.quests);
 }
 CHECK(sources.size()==6 && wikiConstructorGolden::Cases.size()==24 && states==306);
}
