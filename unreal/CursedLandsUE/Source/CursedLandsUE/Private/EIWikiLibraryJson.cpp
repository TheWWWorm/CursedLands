#include "EIWikiLibraryJson.h"
#include "EIOptions.h"
#include "EINativePath.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include "Misc/DateTime.h"
#include <cmath>
#include <set>
namespace {
std::string WikiLibraryUtf8(FString Text){
 // The original JSON parser replaces escaped U+0000 with the replacement
 // character. Preserve every other Unicode character and embedded length.
 for(int32 Index=0;Index<Text.Len();++Index)if(Text[Index]==0)Text[Index]=TCHAR(0xfffd);
 FTCHARToUTF8 Converted(*Text,Text.Len());return std::string(Converted.Get(),size_t(Converted.Length()));
}
bool WikiLibraryJsonValue(const TSharedPtr<FJsonValue>& Input,ei::wiki::plan::Value& Out,int32 Depth){
 if(!Input.IsValid()||Depth>7)return false;using V=ei::wiki::plan::Value;
 switch(Input->Type){
 case EJson::Null:Out=V();return true;
 case EJson::Boolean:Out=Input->AsBool();return true;
 case EJson::String:Out=WikiLibraryUtf8(Input->AsString());return true;
 case EJson::Number:{const double Number=Input->AsNumber();Out=std::isfinite(Number)&&std::abs(Number)<=9007199254740991.0&&std::floor(Number)==Number?V(int64_t(Number)):V(Number);return true;}
 case EJson::Array:{
  if(Depth!=1&&Depth!=4&&Depth!=6){Out=V::Array{};return true;}
  V::Array Rows;for(const auto& Child:Input->AsArray()){V Row;if(!WikiLibraryJsonValue(Child,Row,Depth+1))return false;Rows.push_back(std::move(Row));}Out=std::move(Rows);return true;
 }
 case EJson::Object:{
  const std::set<std::string> Root={"v","records"},Record={"id","type","name","updated","plan"},Plan={"v","campaign","strength","dexterity","intelligence","experience","skills","entries"},Skills={"melee","archery","science","elemental","sense","astral"},Entry={"key","variant","spell","runes","count","slot"};
  V::Object Rows;for(const auto& Child:Input->AsObject()->Values){const std::string Key=WikiLibraryUtf8(FString(*Child.Key));const bool Keep=Depth==0?Root.count(Key)!=0:Depth==2?Record.count(Key)!=0:Depth==3?Plan.count(Key)!=0:Depth==4?Skills.count(Key)!=0:Depth==5?Entry.count(Key)!=0:false;if(!Keep)continue;V Row;if(!WikiLibraryJsonValue(Child.Value,Row,Depth+1))return false;Rows.emplace(Key,std::move(Row));}Out=std::move(Rows);return true;
 }
 default:return false;
 }
}
// The profile folder as the native file code must see it: on Android only Unreal's own file layer maps the
// engine-relative profile path, so the library goes through EINativePath like the mods and rules profiles (AUD-cb1a230).
FString WikiLibraryProfileFolder(){return FPaths::GetPath(EINativePath(EIOptions::Path()));}
std::filesystem::path WikiLibraryProfileDirectory(){const auto Utf8=WikiLibraryUtf8(WikiLibraryProfileFolder());return std::filesystem::path(std::u8string(Utf8.begin(),Utf8.end()));}
}
FString EIWikiLibrary::Path(){return FPaths::Combine(WikiLibraryProfileFolder(),TEXT("wiki-creations.json"));}
ei::wiki::plan::JsonReader EIWikiLibrary::Reader(){return [](std::string_view Bytes)->std::optional<ei::wiki::plan::Value>{
 if(Bytes.size()>ei::wiki::library::MaxBytes)return {};FUTF8ToTCHAR Converted(Bytes.data(),int32(Bytes.size()));const FString Json(Converted.Length(),Converted.Get());
 TSharedPtr<FJsonObject> Object;if(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Object)||!Object.IsValid())return {};
 ei::wiki::plan::Value Out;if(!WikiLibraryJsonValue(MakeShared<FJsonValueObject>(Object),Out,0))return {};return Out;
};}
namespace {
int32 GWikiLibraryDiskReads=0;
}
ei::wiki::library::State EIWikiLibrary::Read(){++GWikiLibraryDiskReads;return ei::wiki::library::ProfileFile(WikiLibraryProfileDirectory(),Reader()).read();}
int32 EIWikiLibrary::DiskReads(){return GWikiLibraryDiskReads;}
ei::wiki::library::SaveResult EIWikiLibrary::Save(const FString& Name,const FString& Type,const ei::wiki::plan::Plan& Plan){const auto Now=FDateTime::UtcNow();return ei::wiki::library::ProfileFile(WikiLibraryProfileDirectory(),Reader()).save(WikiLibraryUtf8(FGuid::NewGuid().ToString(EGuidFormats::Digits)),WikiLibraryUtf8(Name),WikiLibraryUtf8(Type),Now.ToUnixTimestamp()*1000+Now.GetMillisecond(),Plan);}
ei::wiki::library::Error EIWikiLibrary::Remove(const FString& Id){return ei::wiki::library::ProfileFile(WikiLibraryProfileDirectory(),Reader()).remove(WikiLibraryUtf8(Id));}
