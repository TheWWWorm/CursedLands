#include "EIPortOptions.h"

#include "EIText.h"

namespace
{
struct FPortOptionText
{
	const TCHAR* Name;
	const TCHAR* Label;
	const TCHAR* Help;
};
const FPortOptionText PortOptionTexts[] = {
#include "EIPortOptionText.inl"
};
}

namespace EIPortOptions
{
bool Texts(const FString& Name, FString& Label, FString& Help)
{
	for (const FPortOptionText& T : PortOptionTexts)
	{
		if (Name == T.Name)
		{
			Label = EIText::T(T.Label);
			Help = EIText::T(T.Help);
			return true;
		}
	}
	return false;
}
}
