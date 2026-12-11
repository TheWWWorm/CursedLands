// Optional native rendered regression. The core ticker continues while the
// encyclopedia owns the single-player pause, including a main-menu launch.
#include "EIWikiPageSmoke.h"
#include "EIWiki.h"
#include "EIWikiStatsSmoke.h"
#include "EIWikiLore.h"
#include "EIWikiReference.h"
#include "EIWikiMechanics.h"
#include "EIWikiBrowseSmoke.h"
#include "EIWikiBrowseInteraction.h"
#include "EIWikiConstructorSmoke.h"
#include "EIWikiPlannerSmoke.h"
#include "EIWikiCraftSlotSmoke.h"
#include "EIWikiLibrarySmoke.h"
#include "EIWikiFigureSmoke.h"
#include "EIGameData.h"
#include "Engine/World.h"
#include "EIText.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

namespace
{
void WikiModSourceProbe(const TSharedRef<FJsonObject>& Json)
{
 // Synthetic installed text archive: an unrecognized mod name and story.
 // No original data is embedded, modified or copied for this regression.
 const std::string Name="pers hero", Text="Mod_Hero [Original]";
 ei::Bytes Archive;
 auto Put32=[&](uint32_t N){for(int I=0;I<4;++I) Archive.push_back(uint8_t(N>>(I*8)));};
 Put32(ei::ResArchive::MAGIC); Put32(1); Put32(uint32_t(16+Text.size())); Put32(uint32_t(Name.size()));
 Archive.insert(Archive.end(),Text.begin(),Text.end());
 Put32(0); Put32(uint32_t(Text.size())); Put32(16); Put32(0);
 Archive.push_back(uint8_t(Name.size())); Archive.push_back(0); Put32(0);
 Archive.insert(Archive.end(),Name.begin(),Name.end());
 ei::GameData Mod; Mod.db=std::make_shared<ei::Database>(); Mod.codePage=1252;
 Mod.texts=ei::ResArchive::fromBytes(std::move(Archive));
 ei::wiki::Catalog Pages; EIWikiLore::Append(Pages,Mod);
 const auto Hero=Pages.find("character/hero");
 Json->SetBoolField(TEXT("mod_name_preserved"),Hero!=Pages.end() && Hero->second.title==Text);
 const std::string Omitted=TCHAR_TO_UTF8(*EIText::T(TEXT("Some story sections are unavailable because the installed sources differ from those used for this article.")));
 Json->SetBoolField(TEXT("mod_story_source_gate"),Hero!=Pages.end() && Hero->second.body.find(Omitted)!=std::string::npos
  && Hero->second.body.find("begins his journey")==std::string::npos);
}

std::string WikiReferenceQuest(const ei::GameData& Source)
{
 return EIWikiReference::Campaign(Source)=="lost_in_astral"?"quest fq10":"quest z12q1";
}

void WikiReferenceProbe(UWorld* World,const std::string& Before,const FString& Article,const TSharedRef<FJsonObject>& Json)
{
 auto* Data=UEIGameDataSubsystem::Get(World);
 if(!Data || !Data->IsOpen()) return;
 const ei::GameData& Source=Data->Game();
 const std::string Campaign=EIWikiReference::Campaign(Source), Key=WikiReferenceQuest(Source);
 const bool Astral=Campaign=="lost_in_astral";
 const auto Reference=EIWikiReference::Create(Source);
 const auto Records=Reference.Data->GetObjectField(TEXT("reference_texts"));
 const auto Quest=Records->GetObjectField(Astral?TEXT("astral_world"):TEXT("original_quests"))->GetObjectField(UTF8_TO_TCHAR(Key.c_str()));
 const std::string Expected=TCHAR_TO_UTF8(*Quest->GetStringField(EIText::Language()));
 Json->SetStringField(TEXT("wiki_campaign"),UTF8_TO_TCHAR(Campaign.c_str()));
 Json->SetBoolField(TEXT("wiki_reference_quest"),!Expected.empty() && Reference.View->text(Key)==Expected);
 const std::string Changed=Before+"\nModded quest source";
 auto Modded=Source.textView([Key,Changed](const std::string& K,const std::string& Text){return K==Key?Changed:Text;});
 {
  const auto ModReference=EIWikiReference::Create(*Modded);
  Json->SetBoolField(TEXT("wiki_reference_mod_preserved"),ModReference.View->text(Key)==Changed);
 }
 auto Empty=Source.textView([Key](const std::string& K,const std::string& Text){return K==Key?std::string():Text;});
 {
  const auto EmptyReference=EIWikiReference::Create(*Empty);
  const std::string Result=EmptyReference.View->text(Key);
  Json->SetBoolField(TEXT("wiki_reference_empty_source_policy"),Astral?Result.empty():!Expected.empty() && Result==Expected);
  Json->SetBoolField(TEXT("wiki_reference_mq_fallback"),!Astral && !Expected.empty() && Result==Expected);
 }
 Json->SetBoolField(TEXT("wiki_live_text_unchanged"),Source.text(Key)==Before);
 const std::string Title=Expected.substr(0,Expected.find('\n'));
 Json->SetBoolField(TEXT("wiki_quest_article_localized"),!Title.empty() && Article.Contains(UTF8_TO_TCHAR(Title.c_str())));
 Json->SetStringField(TEXT("wiki_expected_quest_title"),UTF8_TO_TCHAR(Title.c_str()));
 Json->SetStringField(TEXT("wiki_quest_article"),Article);
 if(Astral)
 {
  bool Sample=false;
  for(const auto& [Entry,Value]:Records->GetObjectField(TEXT("astral_reference"))->Values)
  {
   const auto& Row=Value->AsArray(); const std::string Name=TCHAR_TO_UTF8(*Entry), Raw=Source.text(Name);
   if(Raw.empty() || ei::wiki::fingerprint(Raw)!=TCHAR_TO_UTF8(*Row[0]->AsString())) continue;
   const FString Lang=EIText::Language();
   const std::string Text=Lang==TEXT("ru")?Raw:std::string(TCHAR_TO_UTF8(*Row[Lang==TEXT("de")?2:1]->AsString()));
   if(Text.empty()) continue;
   Sample=Reference.View->text(Name)==Text;
   Json->SetStringField(TEXT("wiki_astral_reference_key"),*Entry);
   break;
  }
  Json->SetBoolField(TEXT("wiki_reference_astral_text"),Sample);
  bool Names=true, Mods=true, Live=true;
  for(const auto& [Entry,Value]:Records->GetObjectField(TEXT("astral_names"))->Values)
  {
   const std::string Name=TCHAR_TO_UTF8(*Entry), Raw=Source.text(Name);
   const std::string Text=TCHAR_TO_UTF8(*Value->AsObject()->GetStringField(EIText::Language()));
   Names &= !Text.empty() && Reference.View->text(Name)==Text;
   auto Named=Source.textView([Name](const std::string& K,const std::string& Original){return K==Name?std::string("Modded_Person"):Original;});
   const auto NamedReference=EIWikiReference::Create(*Named);
   Mods &= NamedReference.View->text(Name)=="Modded_Person";
   Live &= Source.text(Name)==Raw;
  }
  Json->SetBoolField(TEXT("wiki_reference_citizen_names"),Names);
  Json->SetBoolField(TEXT("wiki_reference_named_mod_preserved"),Mods);
  Json->SetBoolField(TEXT("wiki_live_names_unchanged"),Live);
 }
}
}

void EIWiki::SmokeStart(UWorld* World)
{
 FString Output;
 if(FParse::Value(FCommandLine::Get(),TEXT("EIWikiFigureSmoke="),Output))
 { EIWikiFigureSmoke::Start(World);return; }
 if(FParse::Value(FCommandLine::Get(),TEXT("EIWikiLibrarySmoke="),Output))
 { EIWikiLibrarySmoke::Start(World);return; }
 if(FParse::Value(FCommandLine::Get(),TEXT("EIWikiCraftSlotSmoke="),Output))
 { EIWikiCraftSlotSmoke::Start(World);return; }
 if(FParse::Value(FCommandLine::Get(),TEXT("EIWikiPlannerSmoke="),Output))
 { EIWikiPlannerSmoke::Start(World);return; }
 if(FParse::Value(FCommandLine::Get(),TEXT("EIWikiConstructorSmoke="),Output))
 { EIWikiConstructorSmoke::Start(World);return; }
 if(FParse::Value(FCommandLine::Get(),TEXT("EIWikiStatsSmoke="),Output))
 { EIWikiStatsSmoke::Start(World);return; }
 if(FParse::Value(FCommandLine::Get(),TEXT("EIWikiBrowseBaseline="),Output))
 { EIWikiBrowseSmoke::Baseline(World);return; }
 if(FParse::Param(FCommandLine::Get(),TEXT("EIWikiPageSmokeRun"))){EIWikiPageSmoke::Start(World);return;}
 if(FParse::Value(FCommandLine::Get(),TEXT("EIWikiBrowseSmoke="),Output))
 { EIWikiBrowseInteraction::Start(World);return; }
 if(FParse::Value(FCommandLine::Get(),TEXT("EIWikiMechanicsSmoke="),Output))
 { EIWikiMechanics::SmokeStart(World);return; }
 if (!FParse::Value(FCommandLine::Get(), TEXT("EIWikiSmoke="), Output)) return;
 static bool Started = false;
 if (Started) return;
 Started = true;
 struct FWikiSmokeState
 {
  TWeakObjectPtr<UWorld> World;
  FString Output, First, QuestArticle, QuestKey, QuestPage=TEXT("quest/z12q1");
  std::string OriginalQuest;
  double Start = FPlatformTime::Seconds();
  int32 Step = 0;
  bool KeyOpened = false, NoResults = false, SearchFound = false, WasPaused = false, Closed = false, Switched = false;
 };
 const auto State = MakeShared<FWikiSmokeState>(); State->World=World; State->Output=Output;
 if(auto* Data=UEIGameDataSubsystem::Get(World);Data && Data->IsOpen())
 {
  const std::string Key=WikiReferenceQuest(Data->Game());
  State->OriginalQuest=Data->Game().text(Key);
  State->QuestPage=FString(UTF8_TO_TCHAR(Key.c_str())).Replace(TEXT("quest "),TEXT("quest/"));
 }
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float)
 {
  UWorld* W = State->World.Get();
  if (!W || W->bIsTearingDown || !FSlateApplication::IsInitialized()) return false;
  const double Elapsed = FPlatformTime::Seconds()-State->Start;
  if (Elapsed < 8 + State->Step*2) return true;
  SEIWiki* P=EIWiki::Panel(W); if (!P) return false;
  const FString Base=FPaths::ChangeExtension(State->Output,TEXT(""));
  switch (State->Step++)
  {
  case 0:
   State->WasPaused=UGameplayStatics::IsGamePaused(W);
   // Ordinary key delivery through Slate and the game's input stack.
   FSlateApplication::Get().SetAllUserFocusToGameViewport();
   FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::F7,FModifierKeysState(),0,false,0,0));
   break;
  case 1:
   State->KeyOpened=P->IsUp();
   FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::F7,FModifierKeysState(),0,false,0,0));
   if (!P->IsUp()) EIWiki::Open(W); // preserve diagnostics if key wiring failed
   { FString Other; if (FParse::Value(FCommandLine::Get(),TEXT("EIWikiCampaign="),Other)) State->Switched=P->SelectCampaign(Other); }
   { FString Key; if (FParse::Value(FCommandLine::Get(),TEXT("EIWikiPage="),Key)) P->Navigate(Key); }
   // CL-653: -EIWikiViewLocation presses the page's "View location" before the article's picture.
   if (FParse::Param(FCommandLine::Get(),TEXT("EIWikiViewLocation")) && !P->OpenScene()) UE_LOG(LogTemp,Warning,TEXT("EI wiki smoke: no location scene on %s"),*P->Current);
   State->First=P->Current;
   FScreenshotRequest::RequestScreenshot(Base+TEXT("-article.png"),true,false);
   break;
  case 2:
   P->Filter(TEXT("unmatchable_wiki_regression_17934")); State->NoResults=P->Results.IsEmpty();
   FScreenshotRequest::RequestScreenshot(Base+TEXT("-empty.png"),true,false);
   break;
  case 3:
   P->Filter(TEXT("")); P->CategoryAt(7); State->SearchFound=!P->Results.IsEmpty();
   if (!P->Results.IsEmpty()) P->Navigate(P->Results[0]);
   FScreenshotRequest::RequestScreenshot(Base+TEXT("-spells.png"),true,false);
   break;
  case 4:
   P->Navigate(State->QuestPage);
   FScreenshotRequest::RequestScreenshot(Base+TEXT("-quest.png"),true,false);
   break;
  case 5:
   State->QuestArticle=FString::Join(P->ArticleLines,TEXT(" "));
   State->QuestKey=P->Current;
   FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Escape,FModifierKeysState(),0,false,0,0));
   State->Closed=!P->IsUp();
   FScreenshotRequest::RequestScreenshot(Base+TEXT("-closed.png"),true,false);
   break;
  case 6:
  {
   const auto J=MakeShared<FJsonObject>();
   J->SetBoolField(TEXT("f7_opened"),State->KeyOpened); J->SetBoolField(TEXT("no_results"),State->NoResults);
   J->SetBoolField(TEXT("spells_found"),State->SearchFound); J->SetBoolField(TEXT("escape_closed"),State->Closed);
   J->SetBoolField(TEXT("pause_restored"),UGameplayStatics::IsGamePaused(W)==State->WasPaused);
   J->SetStringField(TEXT("language"),EIText::Language()); J->SetStringField(TEXT("first_article"),State->First);
   J->SetNumberField(TEXT("opens"),P->Opens); J->SetNumberField(TEXT("selections"),P->Selections);
   J->SetStringField(TEXT("wiki_results_caption"),P->ResultsCaption());
   J->SetNumberField(TEXT("wiki_results_count"),P->Results.Num());
   TArray<TSharedPtr<FJsonValue>> Lines;
   for (const auto& L:P->ArticleLines) Lines.Add(MakeShared<FJsonValueString>(L));
   J->SetArrayField(TEXT("article_lines"),Lines);
   WikiModSourceProbe(J);
   WikiReferenceProbe(W,State->OriginalQuest,State->QuestArticle,J);
   J->SetStringField(TEXT("wiki_quest_key"),State->QuestKey);
   J->SetBoolField(TEXT("wiki_campaign_switched"),State->Switched);
   FString Json; FJsonSerializer::Serialize(J,TJsonWriterFactory<>::Create(&Json));
   FFileHelper::SaveStringToFile(Json,*State->Output);
   FPlatformMisc::RequestExit(false); return false;
  }
  }
  return true;
 }));
}
