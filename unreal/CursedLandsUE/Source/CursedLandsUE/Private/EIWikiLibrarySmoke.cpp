#include "EIWikiLibrarySmoke.h"
#include "EIWikiLibraryUISmoke.h"
#include "EIWikiLibraryJson.h"
#include "EIWiki.h"
#include "EIOptions.h"
#include "EIText.h"
#include "EIWikiPlanJson.h"
#include "EIWikiReference.h"
#include "EIGameData.h"
#include "Engine/World.h"
#include "CoreGlobals.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/DateTime.h"
#include "HAL/PlatformMisc.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include "tests/wikilibrary_golden.h"
#include <algorithm>
#include <set>
namespace {
namespace WikiLibraryProbeL=ei::wiki::library;
using WikiLibraryProbeV=WikiLibraryProbeL::Value;
TSharedPtr<FJsonValue> WikiLibraryProbeJson(const WikiLibraryProbeV& Value){
 if(Value.isString()){const auto Bytes=Value.text();FUTF8ToTCHAR Converted(Bytes.data(),int32(Bytes.size()));return MakeShared<FJsonValueString>(FString(Converted.Length(),Converted.Get()));}
 if(Value.isBool())return MakeShared<FJsonValueBoolean>(Value.boolean());
 if(Value.isNumber())return MakeShared<FJsonValueNumber>(Value.number());
 if(Value.isArray()){TArray<TSharedPtr<FJsonValue>> Rows;for(const auto& Row:Value.array())Rows.Add(WikiLibraryProbeJson(Row));return MakeShared<FJsonValueArray>(Rows);}
 if(Value.isObject()){auto Object=MakeShared<FJsonObject>();for(const auto& [Key,Row]:Value.object())Object->SetField(UTF8_TO_TCHAR(Key.c_str()),WikiLibraryProbeJson(Row));return MakeShared<FJsonValueObject>(Object);}
 return MakeShared<FJsonValueNull>();
}
std::string WikiLibraryProbeBytes(const WikiLibraryProbeV& Document){
 FString Json;FJsonSerializer::Serialize(WikiLibraryProbeJson(Document).ToSharedRef(),TEXT(""),TJsonWriterFactory<>::Create(&Json));FTCHARToUTF8 Converted(*Json,Json.Len());return {Converted.Get(),size_t(Converted.Length())};
}
WikiLibraryProbeV WikiLibraryProbeRows(const WikiLibraryProbeL::State& State){WikiLibraryProbeV::Array Rows;for(const auto& Row:State.records)Rows.push_back(WikiLibraryProbeL::document(Row));return Rows;}
bool WikiLibraryProbeAdapter(const TSharedRef<FJsonObject>& Report){
 namespace L=WikiLibraryProbeL;using V=WikiLibraryProbeV;const auto Reader=EIWikiLibrary::Reader();int32 Schemas=0,Files=0,Saves=0;bool ValidSchemas=true,ValidFiles=true,ValidSaves=true;
 for(const auto& [ContextId,Context]:wikiLibraryGolden::Contexts){
  for(const auto& Row:Context.get("validation").array()){
   const auto Actual=L::read(WikiLibraryProbeBytes(V::Object{{"v",1},{"records",V::Array{Row.get("input")}}}),Reader);const auto& Expected=Row.get("clean");
   if(Expected.object().empty())ValidSchemas&=Actual.error==L::Error::Corrupt&&Actual.records.empty();else ValidSchemas&=Actual.error==L::Error::None&&Actual.records.size()==1&&L::document(Actual.records[0])==Expected;++Schemas;
  }
  for(const auto& Row:Context.get("files").array()){
   const auto Name=Row.get("name").text();L::State Actual;
   if(Row.has("raw"))Actual=L::read(Row.get("raw").text(),Reader);
   else if(Row.has("input"))Actual=L::read(WikiLibraryProbeBytes(Row.get("input")),Reader);
   else if(Name=="missing")Actual=L::read(L::Store{[]{return L::Blob{};},{}},Reader);
   else {auto Bytes=std::string("{\"v\":1,\"records\":[]}");Bytes.resize(Name=="over2m"?L::MaxBytes+1:L::MaxBytes,' ');Actual=L::read(Bytes,Reader);}
   if(Row.has("state")){const auto& Expected=Row.get("state");ValidFiles&=std::string(L::message(Actual.error))==Expected.get("error").text()&&WikiLibraryProbeRows(Actual)==Expected.get("records");}
   if(Row.has("state_count"))ValidFiles&=Actual.error==L::Error::None&&Actual.records.size()==size_t(Row.get("state_count").integer());++Files;
  }
  for(const auto& Source:Context.get("persistence").get("saved").array()){
   const auto Plan=ei::wiki::plan::validate(Source.get("plan"));std::string Bytes;if(!Plan){ValidSaves=false;continue;}
   const auto Result=L::save({},"source_ue_adapter",Source.get("record_name").text(),Source.get("type").text(),12345,*Plan,[&](std::string_view Image){Bytes=Image;return true;});const auto Actual=L::read(Bytes,Reader);
   ValidSaves&=Result.error==L::Error::None&&Actual.error==L::Error::None&&Actual.records.size()==1&&ei::wiki::plan::document(Actual.records[0].plan)==Source.get("plan");++Saves;
  }
 }
 Report->SetNumberField(TEXT("adapter_schema_cases"),Schemas);Report->SetNumberField(TEXT("adapter_file_cases"),Files);Report->SetNumberField(TEXT("adapter_save_types"),Saves);Report->SetBoolField(TEXT("source174_schema"),ValidSchemas&&Schemas==174);Report->SetBoolField(TEXT("source72_file"),ValidFiles&&Files==72);Report->SetBoolField(TEXT("source18_save_types"),ValidSaves&&Saves==18);return ValidSchemas&&Schemas==174&&ValidFiles&&Files==72&&ValidSaves&&Saves==18;
}
bool WikiLibraryProbeProfile(const FString& ExplicitRoot,const FString& Campaign,const TSharedRef<FJsonObject>& Report){
 namespace L=WikiLibraryProbeL;const auto Root=FPaths::ConvertRelativePathToFull(ExplicitRoot);const auto Options=FPaths::ConvertRelativePathToFull(EIOptions::Path());const FString File=EIWikiLibrary::Path();
 const bool Isolated=!ExplicitRoot.IsEmpty()&&FPaths::IsSamePath(FPaths::GetPath(Options),Root)&&FPaths::IsSamePath(FPaths::GetPath(File),Root)&&!FPaths::FileExists(File);Report->SetBoolField(TEXT("actual_active_profile"),Isolated);if(!Isolated)return false;
 const auto Reader=EIWikiLibrary::Reader();const auto Empty=EIWikiLibrary::Read();Report->SetBoolField(TEXT("real_profile_missing_empty"),Empty.error==L::Error::None&&Empty.records.empty());if(Empty.error!=L::Error::None)return false;
 const auto ContextKey=std::string(TCHAR_TO_UTF8(*Campaign))+":"+TCHAR_TO_UTF8(*EIText::Language());const auto Context=std::find_if(wikiLibraryGolden::Contexts.begin(),wikiLibraryGolden::Contexts.end(),[&](const auto& Item){return ContextKey==Item.first;});if(Context==wikiLibraryGolden::Contexts.end())return false;
 bool Saved=true,Millis=true,Ids=true;std::set<std::string> Unique;std::vector<std::string> NewIds;const int64 Before=FDateTime::UtcNow().ToUnixTimestamp()*1000;
 for(const auto& Source:Context->second.get("persistence").get("saved").array()){
  const auto Plan=ei::wiki::plan::validate(Source.get("plan"));if(!Plan){Saved=false;continue;}
  const auto Result=EIWikiLibrary::Save(UTF8_TO_TCHAR(Source.get("record_name").text().c_str()),UTF8_TO_TCHAR(Source.get("type").text().c_str()),*Plan);Saved&=Result.error==L::Error::None&&Result.record.has_value();if(!Result.record)continue;
  const auto& Row=*Result.record;NewIds.push_back(Row.id);Ids&=Row.id.size()==32&&Unique.insert(Row.id).second&&std::all_of(Row.id.begin(),Row.id.end(),[](char Char){return (Char>='0'&&Char<='9')||(Char>='A'&&Char<='F')||(Char>='a'&&Char<='f');});Millis&=Row.updated>=Before&&Row.updated<=FDateTime::UtcNow().ToUnixTimestamp()*1000+999;
  Saved&=ei::wiki::plan::document(Row.plan)==Source.get("plan");
 }
 const auto Reopened=EIWikiLibrary::Read();Saved&=NewIds.size()==3&&Reopened.error==L::Error::None&&Reopened.records.size()==3;Report->SetBoolField(TEXT("real_save_reopen"),Saved);Report->SetBoolField(TEXT("saved_ids32_unique"),Ids&&NewIds.size()==3);Report->SetBoolField(TEXT("timestamps_milliseconds"),Millis&&NewIds.size()==3);
 if(!Saved)return false;
 const std::string Good=L::json(Reopened.records);const FString Broken=TEXT("broken unique library regression bytes");FFileHelper::SaveStringToFile(Broken,*File,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
 const auto BadRead=EIWikiLibrary::Read();const auto Failed=EIWikiLibrary::Save(TEXT("No overwrite"),TEXT("character"),ei::wiki::plan::blank(TCHAR_TO_UTF8(*Campaign)));const auto Removed=EIWikiLibrary::Remove(UTF8_TO_TCHAR(NewIds[0].c_str()));FString After;FFileHelper::LoadFileToString(After,*File);
 const bool Preserved=BadRead.error==L::Error::Corrupt&&Failed.error==L::Error::Corrupt&&Removed==L::Error::Corrupt&&After==Broken;Report->SetBoolField(TEXT("corrupt_exact_bytes_preserved"),Preserved);
 FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(Good.c_str())),*File,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
 const auto Remove=EIWikiLibrary::Remove(UTF8_TO_TCHAR(NewIds[0].c_str()));const auto Remaining=EIWikiLibrary::Read();const bool Selective=Remove==L::Error::None&&Remaining.error==L::Error::None&&Remaining.records.size()==2&&std::none_of(Remaining.records.begin(),Remaining.records.end(),[&](const auto& Row){return Row.id==NewIds[0];});Report->SetBoolField(TEXT("real_selective_remove"),Selective);
 Report->SetStringField(TEXT("profile_library_path"),File);return Saved&&Millis&&Ids&&Preserved&&Selective;
}
void WikiLibraryProbeKey(const FKey& Key){auto& App=FSlateApplication::Get();App.ProcessKeyDownEvent(FKeyEvent(Key,FModifierKeysState(),0,false,0,0));App.ProcessKeyUpEvent(FKeyEvent(Key,FModifierKeysState(),0,false,0,0));}
TSharedPtr<SWidget> WikiLibraryProbeTag(SWidget& Root,const FName& Tag){if(Root.GetTag()==Tag)return Root.AsShared();if(auto* Children=Root.GetChildren())for(int32 I=0;I<Children->Num();++I)if(auto Found=WikiLibraryProbeTag(Children->GetChildAt(I).Get(),Tag))return Found;return {};}
void WikiLibraryProbeFinish(const FString& Output,const TSharedRef<FJsonObject>& Report){FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));FFileHelper::SaveStringToFile(Json,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);FPlatformMisc::RequestExit(false);}
}
void EIWikiLibrarySmoke::Start(UWorld* World){
 FString Output,Root;if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiLibrarySmoke="),Output)||!FParse::Value(FCommandLine::Get(),TEXT("EIWikiLibraryProfileRoot="),Root))return;
 static bool Started=false;if(Started)return;Started=true;
 if(FParse::Param(FCommandLine::Get(),TEXT("EIWikiLibraryReopen"))){EIWikiLibraryUISmoke::Reopen(World,Output,Root);return;}
 struct FProbe {TWeakObjectPtr<UWorld> World;FString Output;TSharedRef<FJsonObject> Report=MakeShared<FJsonObject>();double Next=0,Deadline=0;uint64 Frame=0;int32 Step=0;bool Paused=false;};auto State=MakeShared<FProbe>();State->World=World;State->Output=Output;State->Next=FPlatformTime::Seconds()+.5;State->Deadline=State->Next+90;
 auto* Data=UEIGameDataSubsystem::Get(World);const FString Campaign=Data?UTF8_TO_TCHAR(EIWikiReference::Campaign(Data->Game()).c_str()):TEXT("");State->Report->SetStringField(TEXT("campaign"),Campaign);State->Report->SetStringField(TEXT("language"),EIText::Language());const bool ClosedBefore=!EIWiki::Up(World);State->Report->SetBoolField(TEXT("wiki_closed_before_storage"),ClosedBefore);
 const bool Adapter=WikiLibraryProbeAdapter(State->Report);State->Report->SetBoolField(TEXT("actual_json_adapter"),Adapter);
 // This independent primitive phase runs before registering any F7/UI ticker.
 const bool Storage=Adapter&&ClosedBefore&&WikiLibraryProbeProfile(Root,Campaign,State->Report);State->Report->SetBoolField(TEXT("actual_profile_storage"),Storage);
 const bool ClosedAfter=!EIWiki::Up(World);State->Report->SetBoolField(TEXT("wiki_closed_after_storage"),ClosedAfter);const bool Gate=Adapter&&Storage&&ClosedBefore&&ClosedAfter;State->Report->SetBoolField(TEXT("storage_gate_passed_before_wiki"),Gate);
 if(!Gate){State->Report->SetStringField(TEXT("failure"),TEXT("storage_gate_failed_before_wiki"));State->Report->SetBoolField(TEXT("ordinary_f7"),false);State->Report->SetBoolField(TEXT("library_ui_opened"),false);WikiLibraryProbeFinish(State->Output,State->Report);return;}
 if(FParse::Param(FCommandLine::Get(),TEXT("EIWikiLibraryStorageOnly"))){State->Report->SetBoolField(TEXT("storage_only"),true);State->Report->SetBoolField(TEXT("ordinary_f7"),false);State->Report->SetBoolField(TEXT("library_ui_opened"),false);WikiLibraryProbeFinish(State->Output,State->Report);return;}
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float){
  auto* World=State->World.Get();if(!World||World->bIsTearingDown||!FSlateApplication::IsInitialized()){State->Report->SetStringField(TEXT("failure"),TEXT("world_or_slate_unavailable"));WikiLibraryProbeFinish(State->Output,State->Report);return false;}
  if(FPlatformTime::Seconds()<State->Next||GFrameCounter<State->Frame)return true;
  auto* Panel=EIWiki::Panel(World);if(FPlatformTime::Seconds()>State->Deadline){State->Report->SetStringField(TEXT("failure"),TEXT("explicit_deadline"));WikiLibraryProbeFinish(State->Output,State->Report);return false;}if(!Panel)return true;
  const auto Wait=[&]{State->Next=FPlatformTime::Seconds()+.25;State->Frame=GFrameCounter+6;};
  // A fresh process still holds its loading pause for a moment: the state to restore is the game's own, sampled after it.
  if(State->Step==0 && UGameplayStatics::IsGamePaused(World)){static double StartupWait=0;const double Now=FPlatformTime::Seconds();if(StartupWait==0)StartupWait=Now;if(Now-StartupWait<30){Wait();return true;}}
  if(State->Step==0){State->Paused=UGameplayStatics::IsGamePaused(World);FSlateApplication::Get().SetAllUserFocusToGameViewport();WikiLibraryProbeKey(EKeys::F7);++State->Step;Wait();return true;}
  if(State->Step==1){State->Report->SetBoolField(TEXT("ordinary_f7"),Panel->IsUp());const auto Entry=WikiLibraryProbeTag(*Panel,TEXT("WikiLibraryOpen"));State->Report->SetBoolField(TEXT("entry_tag_found"),Entry.IsValid());if(Entry.IsValid()){EIWikiLibraryUISmoke::Start(World,State->Output,State->Report,State->Paused);return false;}State->Report->SetStringField(TEXT("failure"),Entry.IsValid()?TEXT("library_workflow_probe_phase2_pending"):TEXT("library_entry_missing"));FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(State->Output,TEXT(""))+TEXT("-missing-entry.png"),true,false);++State->Step;Wait();return true;}
  if(State->Step==2){WikiLibraryProbeKey(EKeys::Escape);++State->Step;Wait();return true;}
  State->Report->SetBoolField(TEXT("ordinary_escape_closed"),!Panel->IsUp());State->Report->SetBoolField(TEXT("pause_restored"),!Panel->IsUp()&&UGameplayStatics::IsGamePaused(World)==State->Paused);WikiLibraryProbeFinish(State->Output,State->Report);return false;
 }));
}
