#include "EIWikiConstructorText.h"
#include "EIText.h"
namespace {
struct FWikiConstructorTranslation {const TCHAR *English,*Russian,*German;};
#include "EIWikiConstructorText.inl"
}
FString EIWikiConstructorText::T(const TCHAR* English) {
 const auto Language=EIText::Language();
 if(Language!=TEXT("en"))for(const auto& Row:WikiConstructorTranslations)
  if(FCString::Strcmp(English,Row.English)==0)return Language==TEXT("ru")?Row.Russian:Row.German;
 return EIText::T(English);
}
