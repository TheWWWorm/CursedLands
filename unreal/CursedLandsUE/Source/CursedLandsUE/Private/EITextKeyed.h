#pragma once

#include "CoreMinimal.h"

// PAR-1f92ad9: a remake line that one seat sends to another travels as its English key and its one argument (a
// player's name), and every seat shows it in its own language (player_swap.gd _rpc_note: the key and the name go to
// the peer, which renders it itself). Before, the host's EIText::T made finished text in the host's language.
namespace EIText
{
// The wire form: the key, and Arg for its "%s".
FString Keyed(const TCHAR* English, const FString& Arg = FString());
// What a seat shows for a received line: a keyed line in this seat's language, any other text as it is.
FString Shown(const FString& Line);
}
