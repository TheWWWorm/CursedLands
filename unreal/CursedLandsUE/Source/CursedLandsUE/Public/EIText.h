#pragma once

#include "CoreMinimal.h"

// The play mode's own texts in the edition's language, as the remake's
// RemakeText (game/src/ei/remake_text.gd): keys are the English texts, each
// with its Russian and German translation. The language follows the opened
// edition (ei::text::detectLanguage); -EILang=en|ru|de overrides it for tests.
namespace EIText
{
// "en", "ru" or "de".
CURSEDLANDSUE_API FString Language();
CURSEDLANDSUE_API void SetLanguage(const FString& Lang);
// The English key's translation; a key missing from the table stays English.
CURSEDLANDSUE_API FString T(const TCHAR* English);
// Every key has both translations (checked by the play-mode smoke test).
CURSEDLANDSUE_API int32 MissingTranslations();
}
