#include "EIFormats_wikireferencesource.h"
#include <algorithm>

namespace ei::wiki {
std::shared_ptr<Database> referenceDatabase(const std::shared_ptr<Database>& primary,const Database& fallback) {
 if(!primary)return primary;
 std::shared_ptr<Database> snapshot;
 for(const auto& row:fallback.table("quest_items")) {
  const auto name=Database::text(row,"name");
  if(name.empty() || primary->find("quest_items",name))continue;
  if(!snapshot)snapshot=std::make_shared<Database>(*primary);
  snapshot->appendMissing("quest_items",{row});
 }
 return snapshot?snapshot:primary;
}
std::unique_ptr<GameData> referenceSource(const GameData& source,GameData::TextFilter filter) {
 // Text fallback precedes the existing reference fingerprint/translation policy.
 // Capture an owning archive so a temporary loader cannot dangle from the view.
 std::shared_ptr<ResArchive> texts=ResArchive::fromBytes(source.readFile("res/textslmp.res"));
 const int codePage=source.codePage;
 auto view=source.textView([texts,codePage,filter=std::move(filter)](const std::string& key,const std::string& raw) {
  std::string value=raw;
  if(value.empty() && texts) {
   value=text::toUtf8(texts->read(key),codePage);
   value.erase(std::remove(value.begin(),value.end(),'\r'),value.end());
  }
  return filter?filter(key,value):value;
 });
 if(const auto archive=ResArchive::fromBytes(source.readFile("res/databaselmp.res")))
  view->db=referenceDatabase(source.db,Database::load(*archive));
 return view;
}
}
