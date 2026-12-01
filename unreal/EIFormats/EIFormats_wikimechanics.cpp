#include "EIFormats_wikimechanics.h"
#include "EIFormats_wikimechanics_text.h"
#include "EIFormats_growth.h"
#include "EIFormats_spells.h"
#include <iomanip>
#include <locale>
#include <sstream>

namespace ei::wiki {
namespace {
std::string wikiMechanicsNumber(double value) {
 std::ostringstream stream;stream.imbue(std::locale::classic());stream<<std::fixed<<std::setprecision(3)<<value;
 std::string out=stream.str();
 while(!out.empty() && out.back()=='0') out.pop_back();
 if(!out.empty() && out.back()=='.') out.pop_back();
 return out=="-0"?"0":out;
}
void wikiMechanicsParagraph(std::string& body,const std::string& text) {
 if(text.empty()) return;
 if(!body.empty()) body+="\n\n";
 body+=text;
}
}

std::string mechanicsText(const std::string& key,const std::string& language) {
 if(language=="en") return key;
 for(const auto& row:detail::MechanicsTexts) if(key==row.key) return language=="ru"?row.ru:language=="de"?row.de:key;
 return key;
}

MechanicsExamples mechanicsExamples(const GameData& game,const Catalog& pages,const std::string& language) {
 MechanicsExamples out;
 const std::string lang=language.empty()?game.language:language;
 out.aim={play::aimPenalty(0),play::aimPenalty(1),play::aimPenalty(2)};
 const auto tuning=play::tuningFrom(game.ai);
 out.backstab=tuning.backstabAdd;
 for(size_t i=0;i<out.pools.size();++i) {
  const float attribute=std::array<float,3>{15,25,40}[i];
  out.pools[i]={attribute,play::basePoolWithTuning(0,attribute,tuning),play::basePoolWithTuning(0,attribute,tuning,true)};
 }
 std::set<std::string> seen;
 if(game.db) for(const auto& row:game.db->table("spell_prototypes")) {
  const std::string code=lower(Database::text(row,"code")),key="spell/"+code;
  if(!seen.insert(code).second) continue; // WikiCatalog._spell_codes dictionary
  const auto page=pages.find(key);
  if(spells::damageType(code)<0) continue;
  // WikiCatalog.spell_title: script-only/unlisted spells still have safe
  // reference captions. An authored installed caption always takes priority.
  std::string title=page!=pages.end()?page->second.title:std::string();
  if(title.empty()) {
   std::string label="Spell";
   for(const auto& alias:detail::MechanicsSpellNames) if(code==alias.code){label=alias.title;break;}
   title=mechanicsText(label,lang);
  }
  const auto spell=spells::parse(*game.db,code);
  out.spells.push_back({key,title,spell.effect,spell.mana,spell.radius});
 }
 return out;
}

void appendMechanics(Catalog& pages,const GameData& game,const MechanicsRules& rules) {
 if(!game.db) return;
 const std::string lang=rules.language.empty()?game.language:rules.language;
 const auto text=[&](const std::string& key){return mechanicsText(key,lang);};
 const auto examples=mechanicsExamples(game,pages,lang);
 // Missing archive captions do not remove calculated examples. Keep these
 // readable fallback articles deep-linkable, outside ordinary spell search.
 for(const auto& sample:examples.spells) if(!pages.count(sample.key)) {
  const std::string body=text("Power")+": "+wikiMechanicsNumber(sample.power)+"\n"+
   text("Stamina cost")+": "+wikiMechanicsNumber(sample.stamina)+"\n"+text("Radius")+": "+wikiMechanicsNumber(sample.radius);
  pages.emplace(sample.key,Article{sample.key,"Spells",sample.title,body,{},false});
 }
 for(const auto& title:detail::MechanicsTitles) {
  if(std::string(title.topic)=="planning" && !rules.plannerAvailable) continue;
  const std::string key=std::string("mechanics/")+title.topic;
  pages[key]={key,"Game mechanics",text(title.title),"",{}};
 }
 for(const auto& title:detail::MechanicsTitles) {
  const std::string key=std::string("mechanics/")+title.topic;
  auto at=pages.find(key);if(at==pages.end()) continue;
  Article& page=at->second;
  const auto pair=[&](const char* name,double value){return text(name)+": "+wikiMechanicsNumber(value);};
  for(const auto& line:detail::MechanicsLines) {
   if(std::string(line.topic)!="*" && std::string(line.topic)!=title.topic) continue;
   const std::string kind=line.kind;
   if(kind=="heading" || kind=="paragraph") wikiMechanicsParagraph(page.body,text(line.text));
   else if(kind=="related") {
    if(pages.count(line.text)) page.related.emplace_back(line.text);
   } else if(kind=="aim") {
    wikiMechanicsParagraph(page.body,text("Aimed strike")+" / "+text("Attack penalty"));
    for(size_t i=0;i<examples.aim.size();++i)
     wikiMechanicsParagraph(page.body,pair(std::array<const char*,3>{"Head","Torso","Limb"}[i],examples.aim[i]));
   } else if(kind=="backstab") wikiMechanicsParagraph(page.body,pair("Base backstab multiplier",examples.backstab));
   else if(kind=="armor_rule") {
    std::string value=text(line.text);
    const size_t position=value.find("%s");
    if(position!=std::string::npos) value.replace(position,2,text(rules.armorFormula==1?
     "At least 20% of each incoming damage type passes through armor.":"Armor can absorb damage completely."));
    wikiMechanicsParagraph(page.body,value);
   } else if(kind=="coverage") {
    wikiMechanicsParagraph(page.body,text("Body part")+" / "+text("Covering equipment"));
    for(const auto& row:std::array<std::array<const char*,2>,4>{{{"Head","Helmet"},{"Torso","Plate and shirt"},
     {"Arms","Plate, shirt and gloves"},{"Legs","Leggings, pants and boots"}}})
     wikiMechanicsParagraph(page.body,text(row[0])+": "+text(row[1]));
   } else if(kind=="runes") wikiMechanicsParagraph(page.body,pair("Maximum runes per spell",spells::MaxMods));
   else if(kind=="spell_examples") {
    for(const auto& sample:examples.spells) {
     wikiMechanicsParagraph(page.body,sample.title+"\n"+pair("Power",sample.power)+"; "+
      pair("Stamina cost",sample.stamina)+"; "+pair("Radius",sample.radius));
     page.related.push_back(sample.key);
    }
   } else if(kind=="pool_examples") {
    wikiMechanicsParagraph(page.body,text("Attribute at zero earned experience"));
    for(const auto& sample:examples.pools)
     wikiMechanicsParagraph(page.body,wikiMechanicsNumber(sample.attribute)+": "+pair("Health",sample.health)+"; "+pair("Stamina",sample.stamina));
   }
  }
 }
}
}
