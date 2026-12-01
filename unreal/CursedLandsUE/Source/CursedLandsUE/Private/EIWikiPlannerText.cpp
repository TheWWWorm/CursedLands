#include "EIWikiPlannerText.h"
#include "EIText.h"
namespace {
struct FWikiPlannerTranslation {const TCHAR *key,*ru,*de;};
#include "EIWikiPlannerText.inl"
}
FString EIWikiPlannerText::T(const FString& Key) {
 const FString Language=EIText::Language();if(Language==TEXT("en"))return Key;
 for(const auto& Row:WikiPlannerTranslations)if(Key==Row.key)return Language==TEXT("ru")?Row.ru:Language==TEXT("de")?Row.de:Key;
 return Key;
}
