#include "EIWikiReference.h"
#include "EIFormats_wikireference.h"
#include "EIFormats_wikireferencesource.h"
#include "EIWikiLore.h"
#include "EIText.h"
#include "Dom/JsonObject.h"

namespace
{
std::map<std::string,std::string> WikiReferenceLanguages(const TSharedPtr<FJsonObject>& Row)
{
 std::map<std::string,std::string> Out;
 for(const char* Lang:{"en","ru","de"})
 {
  FString Text;
  if(Row->TryGetStringField(UTF8_TO_TCHAR(Lang),Text)) Out[Lang]=TCHAR_TO_UTF8(*Text);
 }
 return Out;
}
}

std::string EIWikiReference::Campaign(const ei::GameData& Game)
{
 const auto Campaign=ei::daylight::parseCampaign(Game.text("map.txt"));
 const auto* First=Campaign.zone("gz1g");
 return First && ei::lower(First->mpr)=="zonezero" && Campaign.allods.count("jigran") ? "lost_in_astral":"cursed_lands";
}

EIWikiReference::FContext EIWikiReference::Create(const ei::GameData& Source)
{
 FContext Context;
 Context.Data=EIWikiLore::SourceData();
 const auto Policy=std::make_shared<ei::wiki::ReferenceTexts>();
 const auto Names=std::make_shared<std::map<std::string,ei::wiki::ReferenceTexts::Quest>>();
 if(Context.Data.IsValid())
 {
  const auto Records=Context.Data->GetObjectField(TEXT("reference_texts"));
  for(const auto& [Key,Value]:Records->GetObjectField(TEXT("original_quests"))->Values)
  {
   const auto Row=Value->AsObject(); ei::wiki::ReferenceTexts::Quest Quest;
   Quest.languages=WikiReferenceLanguages(Row);
   for(const auto& Hash:Row->GetArrayField(TEXT("sources"))) Quest.sources.emplace_back(TCHAR_TO_UTF8(*Hash->AsString()));
   Policy->quests.emplace(TCHAR_TO_UTF8(*Key),std::move(Quest));
  }
  for(const auto& [Key,Value]:Records->GetObjectField(TEXT("astral_names"))->Values)
  {
   const auto Row=Value->AsObject(); ei::wiki::ReferenceTexts::Quest Name;
   Name.languages=WikiReferenceLanguages(Row);
   for(const auto& Hash:Row->GetArrayField(TEXT("sources"))) Name.sources.emplace_back(TCHAR_TO_UTF8(*Hash->AsString()));
   Names->emplace(TCHAR_TO_UTF8(*Key),std::move(Name));
  }
  for(const auto& [Key,Value]:Records->GetObjectField(TEXT("astral_world"))->Values)
  {
   const auto Row=Value->AsObject();
   Policy->worlds.emplace(TCHAR_TO_UTF8(*Key),ei::wiki::ReferenceTexts::World{WikiReferenceLanguages(Row),TCHAR_TO_UTF8(*Row->GetStringField(TEXT("ru")))});
  }
  for(const auto& [Key,Value]:Records->GetObjectField(TEXT("astral_reference"))->Values)
  {
   const auto& Row=Value->AsArray();
   if(Row.Num()==3) Policy->references.emplace(TCHAR_TO_UTF8(*Key),ei::wiki::ReferenceTexts::Astral{
    TCHAR_TO_UTF8(*Row[0]->AsString()),TCHAR_TO_UTF8(*Row[1]->AsString()),TCHAR_TO_UTF8(*Row[2]->AsString())});
  }
 }
 const std::string CampaignId=Campaign(Source), Lang=TCHAR_TO_UTF8(*EIText::Language());
 const auto Fallbacks=std::make_shared<std::map<std::string,std::string>>();
 auto Fallback=[&Source,Fallbacks](const std::string& Key)
 {
  auto It=Fallbacks->find(Key);
  if(It!=Fallbacks->end()) return It->second;
  std::string Text;
  if(Key.rfind("quest ",0)==0)
  {
   const std::string Id=Key.substr(6);
   if(const auto Arc=ei::ResArchive::fromBytes(Source.readFile("maps/"+Id+".mq")))
    Text=ei::text::toUtf8(Arc->read(Key),Source.codePage);
   Text.erase(std::remove(Text.begin(),Text.end(),'\r'),Text.end());
  }
  Fallbacks->emplace(Key,Text); return Text;
 };
 Context.View=ei::wiki::referenceSource(Source,[Policy,Names,CampaignId,Lang,Fallback](const std::string& Key,const std::string& Raw)
 {
  std::string Text=Raw;
  if(CampaignId=="lost_in_astral")
  {
   const auto Name=Names->find(Key);
   if(Name!=Names->end() && std::find(Name->second.sources.begin(),Name->second.sources.end(),ei::wiki::fingerprint(Raw))!=Name->second.sources.end())
   {
    const auto Translated=Name->second.languages.find(Lang);
    if(Translated!=Name->second.languages.end()) Text=Translated->second;
   }
  }
  return Policy->resolve(Key,Text,CampaignId,Lang,Fallback);
 });
 return Context;
}
