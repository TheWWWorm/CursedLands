#include "EIWikiPlanJson.h"
#include "EIFormats_wikibrowse.h"
#include "EIFormats_wikivariants.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <cmath>

namespace {
bool WikiPlanJsonValue(const TSharedPtr<FJsonValue>& Input,ei::wiki::plan::Value& Out,int32 Depth) {
 if(!Input.IsValid() || Depth>4)return false;using V=ei::wiki::plan::Value;
 switch(Input->Type) {
 case EJson::Null:Out=V();return true;
 case EJson::Boolean:Out=Input->AsBool();return true;
 case EJson::String:Out=std::string(TCHAR_TO_UTF8(*Input->AsString()));return true;
 case EJson::Number: {
  const double Number=Input->AsNumber();
  // Known numeric plan fields are bounded by the core. Retain number type
  // here so harmless unknown fields follow WikiPlan's discard policy too.
  Out=std::isfinite(Number) && std::abs(Number)<=9007199254740991.0 && std::floor(Number)==Number?V(int64_t(Number)):V(Number);return true;
 }
 case EJson::Array: {
  // Only entries and runes have meaningful array contents. Keep a wrong
  // type intact for validation without recursively walking irrelevant data.
  if(Depth!=1 && Depth!=3){Out=V::Array{};return true;}
  V::Array Rows;for(const auto& Child:Input->AsArray()){V Row;if(!WikiPlanJsonValue(Child,Row,Depth+1))return false;Rows.push_back(std::move(Row));}Out=std::move(Rows);return true;
 }
 case EJson::Object: {
  const std::set<std::string> RootKeys={"v","campaign","strength","dexterity","intelligence","experience","skills","entries"},SkillKeys={"melee","archery","science","elemental","sense","astral"},EntryKeys={"key","variant","spell","runes","count","slot"};
  V::Object Rows;for(const auto& Child:Input->AsObject()->Values){const std::string Key=TCHAR_TO_UTF8(*Child.Key);const bool Keep=Depth==0?RootKeys.count(Key)!=0:Depth==1?SkillKeys.count(Key)!=0:Depth==2?EntryKeys.count(Key)!=0:false;
   if(!Keep)continue;V Row;if(!WikiPlanJsonValue(Child.Value,Row,Depth+1))return false;Rows.emplace(Key,std::move(Row));}Out=std::move(Rows);return true;
 }
 default:return false;
 }
}
}
std::optional<ei::wiki::plan::Plan> EIWikiPlanJson::Decode(const FString& Link) {
 return ei::wiki::plan::decode(TCHAR_TO_UTF8(*Link),[](std::string_view Bytes)->std::optional<ei::wiki::plan::Value>{
  if(Bytes.size()>size_t(ei::wiki::plan::MaxLink*3/4))return {};
  FUTF8ToTCHAR Converted(Bytes.data(),int32(Bytes.size()));const FString Json(Converted.Length(),Converted.Get());
  TSharedPtr<FJsonObject> Object;if(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Object) || !Object.IsValid())return {};
  ei::wiki::plan::Value Value;if(!WikiPlanJsonValue(MakeShared<FJsonValueObject>(Object),Value,0))return {};return Value;
 });
}
FString EIWikiPlanJson::Encode(const ei::wiki::plan::Plan& Plan){return UTF8_TO_TCHAR(ei::wiki::plan::encode(Plan).c_str());}
FString EIWikiPlanJson::Url(const ei::wiki::plan::Plan& Plan,const FString& Language){return UTF8_TO_TCHAR(ei::wiki::plan::url(Plan,TCHAR_TO_UTF8(*Language)).c_str());}
EIWikiPlanJson::AddResult EIWikiPlanJson::Append(const ei::GameData& Game,const ei::wiki::Catalog& Pages,ei::wiki::plan::Plan& Plan,const FString& Specification,const FString& Slot) {
 namespace P=ei::wiki::plan;if(Plan.entries.size()>=P::Limit)return AddResult::Full;if(!Game.db)return AddResult::Invalid;
 const auto Context=ei::wiki::browse::itemContext(*Game.db,TCHAR_TO_UTF8(*Specification));
 P::Entry Row;std::string Magic;
 if(!Context.spell.empty()){Magic=Context.spell;const auto Parsed=ei::wiki::variants::spellNumbers(Game,Magic);if(!Parsed.valid)return AddResult::Invalid;Row.key="spell/"+ei::wiki::browse::uriEncode(Parsed.code);}
 else {if(Context.key.rfind("item/",0)!=0 || Context.variant.rfind("bp:",0)==0)return AddResult::Invalid;Row.variant=ei::shops::plain(Context.variant);Magic=ei::shops::spellOf(Context.variant);Row.key="item/"+ei::wiki::browse::uriEncode(ei::gear::itemId(Row.variant).first);}
 if(P::articleKey(Pages,Row.key).empty())return AddResult::Invalid;
 if(!Magic.empty()){const auto Parsed=ei::wiki::variants::spellNumbers(Game,Magic);if(!Parsed.valid)return AddResult::Invalid;Row.spell=Parsed.code;Row.runes=Parsed.runes;}
 auto Probe=P::blank(Plan.campaign);Probe.entries.push_back(Row);const auto Values=P::totals(Game,Pages,Probe);if(Values.rows.size()!=1 || !Values.rows[0].valid)return AddResult::Invalid;
 auto Candidate=Plan;if(Slot==TEXT("auto"))P::autoSlot(Game,Pages,Candidate,Row);else Row.slot="";Candidate.entries.push_back(std::move(Row));
 if(Slot!=TEXT("auto") && !P::assignSlot(Game,Pages,Candidate,int(Candidate.entries.size()-1),Slot==TEXT("inventory")?std::string():std::string(TCHAR_TO_UTF8(*Slot))))return AddResult::Invalid;
 Plan=std::move(Candidate);return AddResult::Added;
}
