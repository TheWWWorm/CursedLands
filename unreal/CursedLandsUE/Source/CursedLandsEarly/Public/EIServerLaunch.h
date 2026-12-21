#pragma once

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

// GH-309. Both modules need the same decision. The early module runs before the
// renderer, the game module owns all configuration and the session itself.
namespace EIServer
{
inline bool Requested()
{
	static const bool bRequested = []()
	{
		// FParse::Param only recognizes a single dash.
		const TCHAR* Cursor = FCommandLine::Get();
		FString Token;
		while (FParse::Token(Cursor, Token, false))
			if (Token.Equals(TEXT("-EIServer"), ESearchCase::IgnoreCase) || Token == TEXT("--start_server_only")) return true;
		return false;
	}();
	return bRequested;
}
}
