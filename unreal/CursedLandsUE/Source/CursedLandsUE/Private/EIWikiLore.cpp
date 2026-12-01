#include "EIWikiLore.h"
#include "EIWikiReference.h"
#include "EIFormats_astralpatch.h"
#include "EIText.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformMisc.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
#include "EIWikiLoreData.inl"

FString WikiLoreHash(FString Text)
{
 Text.ReplaceInline(TEXT("\r"), TEXT("")); Text.TrimStartAndEndInline();
 FTCHARToUTF8 Bytes(*Text);
 return UTF8_TO_TCHAR(ei::wiki::fingerprint(std::string_view(Bytes.Get(), Bytes.Length())).c_str());
}

bool WikiLoreMatches(const TSharedPtr<FJsonObject>& Row, const FString& Hash, const TCHAR* Field = TEXT("hashes"))
{
 const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
 if (Hash.IsEmpty() || !Row->TryGetArrayField(Field, Values)) return false;
 return Values->ContainsByPredicate([&](const auto& V) { return V->AsString() == Hash; });
}
}

std::string EIWikiLore::JsonText()
{
 std::string Json;
 for (const char* Part : WikiLoreJsonParts) Json += Part;
 return Json;
}

TSharedPtr<FJsonObject> EIWikiLore::SourceData()
{
 FString Json;
 for (const char* Part : WikiLoreJsonParts) Json += UTF8_TO_TCHAR(Part);
 TSharedPtr<FJsonObject> Data;
 if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Data)) return {};
 return Data;
}

void EIWikiLore::Append(ei::wiki::Catalog& Pages, const ei::GameData& Game,
 const TSharedPtr<FJsonObject>& InData,
 const std::function<std::string(const std::string&)>& WorldText)
{
 const TSharedPtr<FJsonObject> Data=InData.IsValid()?InData:SourceData();
 if(!Data.IsValid()) return;
 const FString Id=UTF8_TO_TCHAR(EIWikiReference::Campaign(Game).c_str());
 const auto Records = Data->GetObjectField(TEXT("campaigns"))->GetObjectField(Id);
 const auto Sources = Data->GetObjectField(TEXT("sources"))->GetObjectField(Id);
 const auto Texts = Data->GetObjectField(TEXT("texts"));
 const FString Lang = EIText::Language();
 auto Translate = [&](const FString& English)
 {
  const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
  return Lang != TEXT("en") && Texts->TryGetArrayField(English, Values) && Values->Num() >= 2 ? (*Values)[Lang == TEXT("ru") ? 0 : 1]->AsString() : English;
 };
 auto Read = [&](const FString& Key) { return FString(UTF8_TO_TCHAR(Game.text(TCHAR_TO_UTF8(*Key)).c_str())); };
 for (const auto& [Key, Value] : Records->Values)
 {
  const auto Row = Value->AsObject();
  const FString NameKey=Row->GetStringField(TEXT("name_key"));
  const bool Character=Row->GetStringField(TEXT("kind"))==TEXT("character");
  FString Name = (!Character && WorldText ? FString(UTF8_TO_TCHAR(WorldText(TCHAR_TO_UTF8(*NameKey)).c_str())) : Read(NameKey)).TrimStartAndEnd();
  if (Character && WikiLoreMatches(Row, WikiLoreHash(Name), TEXT("name_hashes")))
   Name = Row->GetObjectField(TEXT("names"))->GetStringField(Lang);
  Name = Name.Left(Name.Find(TEXT("\n")) < 0 ? Name.Len() : Name.Find(TEXT("\n")));
  if (Name.IsEmpty()) continue;
  const std::string K = TCHAR_TO_UTF8(*Key);
  if (!Pages.count(K)) Pages[K] = {K, Row->GetStringField(TEXT("kind")) == TEXT("character") ? "Characters" : "Allods", TCHAR_TO_UTF8(*Name), {}, {}};
  else Pages[K].title = TCHAR_TO_UTF8(*Name);
 }
 TMap<FString, FString> Hashes;
 for (const auto& [Key, Value] : Records->Values)
 {
  const std::string K = TCHAR_TO_UTF8(*Key);
  if (!Pages.count(K)) continue;
  auto& Page = Pages[K]; FString Body = UTF8_TO_TCHAR(Page.body.c_str()); bool Omitted = false;
  const auto Row = Value->AsObject();
  for (const auto& SectionValue : Row->GetArrayField(TEXT("sections")))
  {
   const auto Section = SectionValue->AsObject(); bool Matches = true;
   for (const auto& SourceValue : Section->GetArrayField(TEXT("sources")))
   {
    const FString Source = SourceValue->AsString(); const auto Spec = Sources->GetObjectField(Source);
    if (!Hashes.Contains(Source))
    {
     FString Text, Script;
     if (Spec->TryGetStringField(TEXT("script"), Script))
     {
      const auto Mob = ei::Mob::load(Game.readFile("maps/" + std::string(TCHAR_TO_UTF8(*Script)) + ".mob"));
      Text = UTF8_TO_TCHAR(Mob.scriptText.c_str());
     }
     // The text the history follows: an official LiA correction's archive original (WikiLore.source_text).
     else Text = UTF8_TO_TCHAR(ei::astral::sourceText(Game, TCHAR_TO_UTF8(*Source)).c_str());
     Hashes.Add(Source, WikiLoreHash(Text));
    }
    Matches &= WikiLoreMatches(Spec, Hashes[Source]);
   }
   if (!Matches) { Omitted = true; continue; }
   FString Text = Translate(Section->GetStringField(TEXT("text")));
   int32 Begin = 0;
   while ((Begin = Text.Find(TEXT("[["), ESearchCase::CaseSensitive, ESearchDir::FromStart, Begin)) >= 0)
   {
    const int32 End = Text.Find(TEXT("]]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Begin + 2);
    if (End < 0) break;
    FString Reference = Text.Mid(Begin + 2, End - Begin - 2), Target, Caption;
    if (!Reference.Split(TEXT("|"), &Target, &Caption)) Target = Reference;
    const auto Found = Pages.find(TCHAR_TO_UTF8(*Target));
    if (Caption.IsEmpty()) Caption = Found == Pages.end() ? EIText::T(TEXT("Page unavailable")) : FString(UTF8_TO_TCHAR(Found->second.title.c_str()));
    if (Found != Pages.end() && !Target.Equals(*Key))
    {
     const std::string T = TCHAR_TO_UTF8(*Target);
     if (std::find(Page.related.begin(), Page.related.end(), T) == Page.related.end()) Page.related.push_back(T);
    }
    Text = Text.Left(Begin) + Caption + Text.Mid(End + 2); Begin += Caption.Len();
   }
   Body += TEXT("\n\n") + Translate(Section->GetStringField(TEXT("heading"))) + TEXT("\n") + Text;
  }
  if (Omitted) Body += TEXT("\n\n") + EIText::T(TEXT("Some story sections are unavailable because the installed sources differ from those used for this article."));
  Page.body = TCHAR_TO_UTF8(*Body);
  const TArray<TSharedPtr<FJsonValue>>* Locations = nullptr;
  if (Row->TryGetArrayField(TEXT("locations"), Locations))
   for (const auto& L : *Locations)
   {
    const std::string Map = "map/" + std::string(TCHAR_TO_UTF8(*L->AsString()));
    if (Pages.count(Map)) { Page.related.push_back(Map); Pages[Map].related.push_back(K); }
   }
 }
}
