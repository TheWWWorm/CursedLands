#include "../EIFormats_wikivariants.h"
#include "../EIFormats_wikireference.h"
#include "ei_test.h"
#include <cstdlib>

namespace {
ei::DbValue captionName(const char* name){ei::DbValue value;value.kind=ei::DbValue::Kind::String;value.s=name;return value;}
ei::DbValue captionNumber(double number){ei::DbValue value;value.kind=ei::DbValue::Kind::Number;value.n=number;return value;}
}
EI_TEST_CASE(testWikiSelectedAstralReferenceLanguage,"wiki selected LiA caption respects actual fingerprinted reference language instead of primary Russian text") {
 const char* root=std::getenv("EI_WIKI_VARIANTS_ASTRAL_ROOT");if(!root || !*root)return;
 ei::GameData source;source.root=root;
 source.texts=ei::ResArchive::open(source.findFile("res/texts.res"));
 source.database=ei::ResArchive::open(source.findFile("res/database.res"));
 CHECK(source.texts && source.database);if(!source.texts || !source.database)return;
 source.codePage=ei::text::detectCodePage(*source.texts);
 source.db=std::make_shared<ei::Database>(ei::Database::load(*source.database));
 const auto raw=source.text("weapon bad_sword bronze");
 const std::string hash="abba4388f5a703fba3a9a4186c8861d218e803d9111bed6578068a4e1e99be5e";
 CHECK(ei::wiki::fingerprint(raw)==hash);
 ei::wiki::ReferenceTexts policy;
 policy.references["weapon bad_sword bronze"]={hash,"Unbalanced sword\nYou will not swing this sword around easily!","Unausgewogenes Schwert\nDieses Schwert lässt sich nicht leicht schwingen!"};
 const auto beforeCount=source.db->table("quest_items").size();
 for(const std::string language:{"en","de"}) {
  auto reference=source.textView([policy,language](const std::string& key,const std::string& original){return policy.resolve(key,original,"lost_in_astral",language);});
  reference->language=language;const auto pages=ei::wiki::build(*reference,{});
  const std::string expected=language=="en"?"Unbalanced sword":"Unausgewogenes Schwert";
  CHECK(reference->text("weapon bad_sword bronze").substr(0,reference->text("weapon bad_sword bronze").find('\n'))==expected);
  const auto selected=std::getenv("EI_WIKI_CAPTION_NEGATIVE_CONTROL")?ei::play::itemTitle(source,"bad sword.bronze@3"):
   ei::wiki::variants::caption(pages,*reference,"item/bad sword","bad sword.bronze@3",language);
  CHECK(selected==expected && selected!=ei::play::itemTitle(source,"bad sword.bronze@3"));
 }
 CHECK(source.text("weapon bad_sword bronze")==raw && source.db->table("quest_items").size()==beforeCount);
}
EI_TEST_CASE(testWikiSafeSelectedCaptions,"wiki selected captions preserve family policy instead of leaking internal equipment IDs") {
 ei::GameData source;source.db=std::make_shared<ei::Database>();
 source.db->appendMissing("armors",{{{"name",captionName("internal armor")},{"material_type",captionName("metal")}}});
 source.db->appendMissing("weapons",{{{"name",captionName("crafted blade")},{"material_type",captionName("metal")},{"deconstructable",captionNumber(1)}}});
 source.db->appendMissing("materials",{{{"name",captionName("steel")},{"type",captionName("metal")}}});
 source.db->appendMissing("spell_prototypes",{{{"name",captionName("Arrow")},{"code",captionName("arrow")},{"subtype",captionName("fire")}}});
 const bool before=std::getenv("EI_WIKI_CAPTION_NEGATIVE_CONTROL")!=nullptr;
 for(const std::string language:{"en","ru","de"}) {
  const std::string safe=language=="ru"?"Безопасный доспех":language=="de"?"Sichere Rüstung":"Safe armor";
  const std::string material=language=="ru"?"Сталь":language=="de"?"Stahl":"Steel";
  const auto folded=language=="ru"?std::string("сталь"):ei::lower(material);
  auto view=source.textView([material,folded](const std::string& key,const std::string& raw){
   if(key=="instr internal_armor")return std::string("Internal_Armor_Prototype");
   if(key=="instr crafted_blade")return std::string("Crafted blade");
   if(key=="weapon crafted_blade steel")return std::string("Authored blade · ")+folded;
   return raw;
  });view->language=language;
  ei::wiki::Catalog pages;
  for(const auto& entry:std::vector<std::pair<std::string,std::string>>{{"item/internal armor",safe},{"item/crafted blade","Crafted blade"},{"material/steel",material},{"spell/arrow","Safe spell"}})
   pages.emplace(entry.first,ei::wiki::Article{entry.first,"",entry.second,"",{}});
  const auto selected=before?ei::play::itemTitle(*view,"internal armor.steel"):ei::wiki::variants::caption(pages,*view,"item/internal armor","internal armor.steel");
  CHECK(selected==safe);
  CHECK(ei::wiki::variants::caption(pages,*view,"item/crafted blade","crafted blade.steel")=="Authored blade · "+folded);
  CHECK(ei::wiki::variants::caption(pages,*view,"item/crafted blade","crafted blade.unknown")=="Crafted blade · "+ei::wiki::variants::text("Material",language));
  const auto blueprint=ei::wiki::variants::caption(pages,*view,"item/internal armor","bp:internal armor");
  CHECK(blueprint.find(safe)!=std::string::npos && blueprint.find("%s")==std::string::npos);
  CHECK(blueprint!=safe && blueprint==ei::wiki::variants::text("Blueprint: %s",language).replace(ei::wiki::variants::text("Blueprint: %s",language).find("%s"),2,safe));
  CHECK(ei::wiki::variants::caption(pages,*view,"item/internal armor","internal armor.steel|arrow")==safe+" · Safe spell");
  CHECK(ei::wiki::variants::caption(pages,*view,"spell/arrow","spell:arrow")=="Safe spell");
  CHECK(ei::wiki::variants::caption(pages,*view,"material/steel","material.steel")==material);
  CHECK(ei::wiki::variants::caption(pages,*view,"item/unavailable","unavailable").empty());
  CHECK(source.db->table("armors").size()==1 && source.db->table("weapons").size()==1);
 }
}
