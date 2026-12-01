#pragma once
#include "EIFormats_wiki.h"

namespace ei::wiki {

// WikiSource.read's reference-only translations. Original sources, unknown
// editions and changed mod text remain untouched. Hashes use complete decoded
// GameData.text UTF-8 bytes, without WikiLore's outer whitespace trimming.
struct ReferenceTexts {
 struct Quest { std::map<std::string,std::string> languages; std::vector<std::string> sources; };
 struct World { std::map<std::string,std::string> languages; std::string russian; };
 struct Astral { std::string source, english, german; };
 std::map<std::string,Quest> quests;
 std::map<std::string,World> worlds;
 std::map<std::string,Astral> references;

 std::string resolve(const std::string& rawKey, const std::string& original,
  const std::string& campaign, const std::string& language,
  const std::function<std::string(const std::string&)>& questFallback = {}) const {
  const std::string key=lower(rawKey);
  std::string source=original;
  if(campaign=="lost_in_astral") {
   // WikiReferenceText.apply precedes WikiWorldText.text in the wiki scope.
   const auto reference=references.find(key);
   if((language=="en" || language=="de") && reference!=references.end()
    && fingerprint(source)==reference->second.source)
    source=language=="en"?reference->second.english:reference->second.german;
   const auto world=worlds.find(key);
   if(world!=worlds.end() && source==world->second.russian) {
    const auto translated=world->second.languages.find(language);
    if(translated!=world->second.languages.end()) return translated->second;
   }
   return source;
  }
  if(campaign!="cursed_lands") return source;
  const auto quest=quests.find(key);
  if(quest==quests.end()) return source;
  if(source.empty() && questFallback) source=questFallback(key);
  if(std::find(quest->second.sources.begin(),quest->second.sources.end(),fingerprint(source))==quest->second.sources.end()) return source;
  const auto translated=quest->second.languages.find(language);
  return translated==quest->second.languages.end()?source:translated->second;
 }
};

} // namespace ei::wiki
