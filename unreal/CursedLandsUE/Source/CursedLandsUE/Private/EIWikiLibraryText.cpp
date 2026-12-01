#include "EIWikiLibraryText.h"
#include "EIText.h"
namespace {struct FWikiLibraryTranslation {const TCHAR *key,*ru,*de;};
#include "EIWikiLibraryText.inl"
}
FString EIWikiLibraryText::T(const FString& Key){const auto Language=EIText::Language();if(Language==TEXT("en"))return Key;for(const auto& Row:WikiLibraryTranslations)if(Key==Row.key)return Language==TEXT("ru")?Row.ru:Language==TEXT("de")?Row.de:Key;return Key;}
