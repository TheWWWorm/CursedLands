#include "EIWikiBrowseText.h"
#include "EIText.h"

namespace {
struct FWikiBrowseTranslation {const TCHAR *English,*Russian,*German;};
#include "EIWikiBrowseText.inl"
}
FString EIWikiBrowseText::T(const TCHAR* English)
{
 const FString Language=EIText::Language();
 if(Language!=TEXT("en"))for(const auto& Row:WikiBrowseTranslations)
  if(FCString::Strcmp(English,Row.English)==0)return Language==TEXT("ru")?Row.Russian:Row.German;
 return EIText::T(English);
}
