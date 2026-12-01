#include "EIWikiStatsSmoke.h"
#include "EIWiki.h"
#include "EIWikiReference.h"
#include "EIGameData.h"
#include "EIFormats_wikivariants.h"
#include "EIText.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

namespace {
FString WikiStatsNumber(double Value) {
 FString Out=FString::Printf(TEXT("%.3f"),Value);
 while(Out.EndsWith(TEXT("0")))Out.LeftChopInline(1);
 if(Out.EndsWith(TEXT(".")))Out.LeftChopInline(1);return Out==TEXT("-0")?TEXT("0"):Out;
}
FString WikiStatsLabel(const char* Key) {return UTF8_TO_TCHAR(ei::wiki::variants::text(Key,TCHAR_TO_UTF8(*EIText::Language())).c_str());}
bool WikiStatsRow(const FString& Lines,const char* Label,double Value) {
 const FString Expected=WikiStatsLabel(Label)+TEXT(": ")+WikiStatsNumber(Value);
 TArray<FString> Rows;Lines.ParseIntoArrayLines(Rows,false);return Rows.Contains(Expected);
}
TSharedPtr<FJsonObject> WikiStatsRecord(const TSharedPtr<FJsonObject>& Context,const TCHAR* Kind,const FString& Specification) {
 if(!Context.IsValid())return {};
 const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;if(!Context->TryGetArrayField(Kind,Rows))return {};
 for(const auto& Value:*Rows)if(const auto Row=Value->AsObject();Row.IsValid() && Row->GetStringField(TEXT("specification"))==Specification)return Row;
 return {};
}
bool WikiStatsCoverage(const FString& Lines,const char* Heading,const TArray<TSharedPtr<FJsonValue>>& Values,const char* Next=nullptr) {
 const FString Label=WikiStatsLabel(Heading);const int32 Begin=Lines.Find(Label);if(Begin==INDEX_NONE)return false;
 FString Section=Lines.Mid(Begin+Label.Len());if(Next){const int32 End=Section.Find(WikiStatsLabel(Next));if(End!=INDEX_NONE)Section=Section.Left(End);}
 const char* Types[]={"Piercing","Slashing","Crushing","Fire","Acid","Lightning","General"};
 for(int32 I=0;I<7 && I<Values.Num();++I)if(FMath::Abs(Values[I]->AsNumber())>=.00001 && !WikiStatsRow(Section,Types[I],Values[I]->AsNumber()))return false;
 return true;
}
}
void EIWikiStatsSmoke::Start(UWorld* World) {
 FString Output,ExpectedFile;if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiStatsSmoke="),Output))return;
 FParse::Value(FCommandLine::Get(),TEXT("EIWikiStatsExpected="),ExpectedFile);
 static bool Started=false;if(Started)return;Started=true;
 struct FWikiStatsState {
  TWeakObjectPtr<UWorld> World;FString Output,Item,Armor,Wand,LmpQuest,Spell=TEXT("arrow{e1}"),LiveText;
  TSharedPtr<FJsonObject> Expected,ItemRow,ArmorRow,WandRow,SpellRow;
  TSharedRef<FJsonObject> Report=MakeShared<FJsonObject>();ei::play::Tuning LiveTuning;
  std::shared_ptr<ei::Database> LiveDatabase;size_t LiveQuestRows=0;
  double Start=FPlatformTime::Seconds(),AfterAt=0;int32 Step=0;bool Paused=false;TFunction<void()> AfterShot;
 };
 const auto State=MakeShared<FWikiStatsState>();State->World=World;State->Output=Output;
 FString Json;TSharedPtr<FJsonObject> Root;
 if(FFileHelper::LoadFileToString(Json,*ExpectedFile))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root);
 auto* Data=UEIGameDataSubsystem::Get(World);
 const FString Campaign=Data?UTF8_TO_TCHAR(EIWikiReference::Campaign(Data->Game()).c_str()):TEXT("");
 if(Root.IsValid()) {const TSharedPtr<FJsonObject>* Context=nullptr;if(Root->TryGetObjectField(Campaign+TEXT(":")+EIText::Language(),Context))State->Expected=*Context;}
 if(State->Expected.IsValid()) {
  State->Item=State->Expected->GetObjectField(TEXT("defaults"))->GetStringField(TEXT("unique sword"));
  for(const auto& Value:State->Expected->GetArrayField(TEXT("rows"))) {
   const auto Row=Value->AsObject();if(Row->GetBoolField(TEXT("blueprint")))continue;
   if(State->Armor.IsEmpty() && Row->GetStringField(TEXT("table"))==TEXT("armors"))State->Armor=Row->GetStringField(TEXT("specification"));
   if(State->Wand.IsEmpty() && Row->GetStringField(TEXT("table"))==TEXT("quick_items") && !Row->GetStringField(TEXT("material")).IsEmpty() && Row->GetNumberField(TEXT("energy"))>0)State->Wand=Row->GetStringField(TEXT("specification"));
  }
  State->ItemRow=WikiStatsRecord(State->Expected,TEXT("rows"),State->Item);State->ArmorRow=WikiStatsRecord(State->Expected,TEXT("rows"),State->Armor);
  State->WandRow=WikiStatsRecord(State->Expected,TEXT("rows"),State->Wand);State->SpellRow=WikiStatsRecord(State->Expected,TEXT("spells"),State->Spell);
 }
 State->Report->SetBoolField(TEXT("independent_oracle_loaded"),State->ItemRow.IsValid() && State->ArmorRow.IsValid() && State->WandRow.IsValid() && State->SpellRow.IsValid());
 State->Report->SetStringField(TEXT("campaign"),Campaign);State->Report->SetStringField(TEXT("language"),EIText::Language());
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float) {
  auto* W=State->World.Get();if(!W || W->bIsTearingDown || !FSlateApplication::IsInitialized()){State->AfterShot=nullptr;return false;}
  if(State->AfterShot){if(FPlatformTime::Seconds()<State->AfterAt)return true;auto Action=MoveTemp(State->AfterShot);Action();return true;}
  if(FPlatformTime::Seconds()-State->Start<8+State->Step*2)return true;
  auto* Panel=EIWiki::Panel(W);auto* Data=UEIGameDataSubsystem::Get(W);if(!Panel || !Data)return false;
  const auto Defer=[&](TFunction<void()> Action){State->AfterShot=MoveTemp(Action);State->AfterAt=FPlatformTime::Seconds()+.5;};
  const auto Set=[&](const TCHAR* Key,bool Value){State->Report->SetBoolField(Key,Value);};
  const auto Shot=[&](const TCHAR* Stage){FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(State->Output,TEXT(""))+TEXT("-")+Stage+TEXT(".png"),true,false);};
  const auto Lines=[&](const TCHAR* Name){const FString Body=FString::Join(Panel->ArticleLines,TEXT("\n"));State->Report->SetStringField(Name,Body);return Body;};
  switch(State->Step++) {
  case 0:
   State->LiveDatabase=Data->Game().db;State->LiveQuestRows=State->LiveDatabase?State->LiveDatabase->table("quest_items").size():0;
   State->Paused=UGameplayStatics::IsGamePaused(W);State->LiveTuning=ei::play::tuning();State->LiveText=UTF8_TO_TCHAR(Data->Game().text("weapon unique_sword").c_str());
   FSlateApplication::Get().SetAllUserFocusToGameViewport();
   FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::F7,FModifierKeysState(),0,false,0,0));
   FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::F7,FModifierKeysState(),0,false,0,0));break;
  case 1: {
   Set(TEXT("ordinary_f7"),Panel->IsUp());
   const FString Quest=State->Report->GetStringField(TEXT("campaign"))==TEXT("lost_in_astral")?TEXT("hadogancagekey00"):TEXT("armorykey00");
   State->LmpQuest=Quest;const std::string Key="item/"+std::string(TCHAR_TO_UTF8(*Quest));
   const auto Reference=EIWikiReference::Create(Data->Game());
   const bool Exists=Reference.View->db && Reference.View->db->find("quest_items",TCHAR_TO_UTF8(*Quest));
   Panel->Navigate(UTF8_TO_TCHAR(Key.c_str()));
   Set(TEXT("lmp_quest_reference"),Exists && Panel->Current==UTF8_TO_TCHAR(Key.c_str()));break;
  }
  case 2: {
   const auto Body=Lines(TEXT("lmp_quest_lines"));
   Set(TEXT("lmp_quest_rendered"),!Body.IsEmpty() && Panel->ArticleLines.Num()>0 && !Panel->ArticleLines[0].Equals(State->LmpQuest,ESearchCase::IgnoreCase));
   Shot(TEXT("lmp-quest"));Defer([Panel]{Panel->Navigate(TEXT("item/unique sword"));});break;
  }
  case 3: {
   const auto Body=Lines(TEXT("item_lines"));bool Match=false;
   if(State->ItemRow.IsValid()) {
    const double Minimum=State->ItemRow->GetNumberField(TEXT("minimum")),Maximum=State->ItemRow->GetNumberField(TEXT("maximum")),Value=State->ItemRow->GetNumberField(TEXT("value"));
    Match=Minimum<=Maximum && Value>=0 && Body.Contains(WikiStatsLabel("Damage")+TEXT(": ")+WikiStatsNumber(Minimum)+TEXT("–")+WikiStatsNumber(Maximum)) && WikiStatsRow(Body,"Base value",Value) && WikiStatsRow(Body,"Weight",State->ItemRow->GetNumberField(TEXT("weight")));
   }
   Set(TEXT("item_calculated_range_value_weight"),Match);Shot(TEXT("item"));Defer([Panel,S=&State.Get()]{Panel->OpenContext(S->Armor);});break;
  }
  case 4: {
   const auto Body=Lines(TEXT("armor_lines"));bool Match=false;
   if(State->ArmorRow.IsValid())Match=WikiStatsRow(Body,"Durability",State->ArmorRow->GetNumberField(TEXT("durability"))) && WikiStatsCoverage(Body,"Armor: primary coverage",State->ArmorRow->GetArrayField(TEXT("primary")),"Armor: secondary coverage") && WikiStatsCoverage(Body,"Armor: secondary coverage",State->ArmorRow->GetArrayField(TEXT("secondary")));
   const auto InternalBase=ei::gear::itemId(TCHAR_TO_UTF8(*State->Armor)).first;
   FString Base=UTF8_TO_TCHAR(InternalBase.c_str());Base.ReplaceInline(TEXT("_"),TEXT(" "));
   FString Visible=Body;Visible.ReplaceInline(TEXT("_"),TEXT(" "));
   Set(TEXT("safe_selected_item_caption"),!Visible.Contains(Base,ESearchCase::IgnoreCase));
   Set(TEXT("armor_layers_durability"),Match);Shot(TEXT("armor"));Defer([Panel,S=&State.Get()]{Panel->OpenContext(S->Wand);});break;
  }
  case 5: {
   const auto Body=Lines(TEXT("wand_lines"));bool Match=false;
   if(State->WandRow.IsValid())Match=WikiStatsRow(Body,"Charge capacity",State->WandRow->GetNumberField(TEXT("energy"))) && WikiStatsRow(Body,"Rune slots",State->WandRow->GetNumberField(TEXT("slots"))) && WikiStatsRow(Body,"Weight",State->WandRow->GetNumberField(TEXT("weight")));
   Set(TEXT("wand_energy_slots_weight"),Match);Shot(TEXT("wand"));Defer([Panel]{Panel->Navigate(TEXT("material/steel"));});break;
  }
  case 6: {
   const auto Body=Lines(TEXT("material_lines"));bool Match=false;
   if(State->Expected.IsValid())for(const auto& Value:State->Expected->GetArrayField(TEXT("materials"))) {
    const auto Row=Value->AsObject();if(Row->GetStringField(TEXT("name"))!=TEXT("steel"))continue;
    Match=WikiStatsRow(Body,"Damage multiplier",Row->GetNumberField(TEXT("damage"))) && WikiStatsRow(Body,"Weight multiplier",Row->GetNumberField(TEXT("weight"))) && WikiStatsCoverage(Body,"Resistance multipliers",Row->GetArrayField(TEXT("resist")));break;
   }
   Set(TEXT("material_multipliers_resists"),Match);Shot(TEXT("material"));Defer([Panel,S=&State.Get()]{Panel->OpenContext(TEXT("spell:")+S->Spell);});break;
  }
  case 7: {
   const auto Body=Lines(TEXT("spell_lines"));bool Match=State->SpellRow.IsValid();
   if(Match) {
    for(const auto& Pair:TArray<TPair<const char*,const TCHAR*>>{{"Power",TEXT("effect")},{"Stamina cost",TEXT("mana")},{"Complexity",TEXT("complex")},{"Range",TEXT("range")},{"Area",TEXT("area")},{"Radius",TEXT("radius")},{"Duration (ticks)",TEXT("duration")},{"Targets",TEXT("targets")},{"Base value",TEXT("price")}})Match &= WikiStatsRow(Body,Pair.Key,State->SpellRow->GetNumberField(Pair.Value));
   }
   TArray<FString> Rows;Body.ParseIntoArrayLines(Rows,false);int32 Costs=0;for(const auto& Row:Rows)if(Row.StartsWith(WikiStatsLabel("Stamina cost")+TEXT(": ")))++Costs;
   Set(TEXT("spell_modified_fields"),Match);Set(TEXT("single_stamina_row"),Costs==1);State->Report->SetNumberField(TEXT("stamina_rows"),Costs);Shot(TEXT("spell"));break;
  }
  default: {
   Panel->Close();Set(TEXT("pause_restored"),UGameplayStatics::IsGamePaused(W)==State->Paused);
   Set(TEXT("live_database_unchanged"),Data->Game().db==State->LiveDatabase && State->LiveDatabase && State->LiveDatabase->table("quest_items").size()==State->LiveQuestRows);
   const auto& Live=ei::play::tuning();Set(TEXT("live_source_unchanged"),State->LiveText==UTF8_TO_TCHAR(Data->Game().text("weapon unique_sword").c_str()) && Live.hpVal==State->LiveTuning.hpVal && Live.mpVal==State->LiveTuning.mpVal);
   FString Json;FJsonSerializer::Serialize(State->Report,TJsonWriterFactory<>::Create(&Json));FFileHelper::SaveStringToFile(Json,*State->Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);FPlatformMisc::RequestExit(false);return false;
  }
  }
  return true;
 }));
}
