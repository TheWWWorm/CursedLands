#include "EIServer.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformMisc.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "RHI.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace EIServer
{
namespace
{
FSettings Config;

bool Parse(const FString& Text, FSettings& Out, FString& Error)
{
	TSharedPtr<FJsonObject> Json;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json)
	{
		Error = TEXT("invalid JSON configuration");
		return false;
	}
	// Fail closed on a misspelled field (in particular, a password). Never
	// include a supplied value in an error or print the raw configuration.
	for (const auto& Entry : Json->Values)
	{
		const FString Key(*Entry.Key);
		const auto& Value = Entry.Value;
		if (!Value.IsValid()) {Error = TEXT("invalid setting");return false;}
		if (Key == TEXT("name") || Key == TEXT("password") || Key == TEXT("mode") || Key == TEXT("base") || Key == TEXT("experience") || Key == TEXT("save"))
		{
			if (Value->Type != EJson::String) {Error = TEXT("expected a string for ") + Key;return false;}
			const FString S = Value->AsString();
			if (Key == TEXT("name")) Out.Name = S;
			else if (Key == TEXT("password")) Out.Password = S;
			else if (Key == TEXT("save"))
			{
				Out.Save = S;
				Out.Save.RemoveFromEnd(TEXT(".sav"), ESearchCase::IgnoreCase);
				// This is a logical save slot and will be passed to OpenLevel.
				// Never take a path, URL option or command-line argument.
				if (Out.Save.IsEmpty() || Out.Save.Len() > 128 ||
					Out.Save.GetCharArray().ContainsByPredicate([](TCHAR C)
					{
						return C && !FChar::IsAlnum(C) && C != TEXT('_') && C != TEXT('-');
					}))
				{Error = TEXT("invalid campaign save slot");return false;}
			}
			else if (Key == TEXT("base")) Out.Base = S.Equals(TEXT("gipath"), ESearchCase::IgnoreCase) ? TEXT("bz1mpg") : S.ToLower();
			else if (Key == TEXT("experience"))
			{
				if (S != TEXT("full") && S != TEXT("split")) {Error = TEXT("experience must be full or split");return false;}
				Out.bFullXP = S == TEXT("full");
			}
			else if (S.Equals(TEXT("coop"), ESearchCase::IgnoreCase)) Out.bCampaign = true;
			else if (!S.Equals(TEXT("multiplayer"), ESearchCase::IgnoreCase)) {Error = TEXT("mode must be multiplayer or coop");return false;}
		}
		else if (Key == TEXT("port") || Key == TEXT("maxPlayers"))
		{
			const int32 Limit = Key == TEXT("port") ? 65535 : ei::netmenu::MaxPlayers - 1;
			const double N = Value->Type == EJson::Number ? Value->AsNumber() : 0;
			if (!(N >= 1 && N <= Limit && N == int32(N)))
			{Error = FString::Printf(TEXT("%s must be an integer from 1 to %d"), *Key, Limit);return false;}
			(Key == TEXT("port") ? Out.Port : Out.MaxPlayers) = int32(N);
		}
		else if (Key == TEXT("allowPause") || Key == TEXT("allowWarFog") || Key == TEXT("allowSaves") || Key == TEXT("allowModDownload"))
		{
			if (Value->Type != EJson::Boolean) {Error = TEXT("expected a boolean for ") + Key;return false;}
			if (Key == TEXT("allowPause")) Out.bAllowPause = Value->AsBool();
			else if (Key == TEXT("allowSaves")) Out.bAllowSaves = Value->AsBool();
			else if (Key == TEXT("allowWarFog")) Out.bFog = Value->AsBool();
			else Out.bAllowModDownload = Value->AsBool();
		}
		else if (Key == TEXT("mods") && Value->Type == EJson::Array)
		{
			auto& Mods = Out.Mods.Emplace();
			for (const auto& Item : Value->AsArray())
			{
				if (!Item || Item->Type != EJson::String || Item->AsString().IsEmpty() || Mods.Contains(Item->AsString()))
				{Error = TEXT("mods must contain unique installed package keys");return false;}
				Mods.Add(Item->AsString());
			}
		}
		else {Error = TEXT("unknown server setting or incorrect type");return false;}
	}
	if (Out.bCampaign && Json->HasField(TEXT("base"))) {Error = TEXT("base is for multiplayer only");return false;}
	if (!Out.bCampaign && (!Out.Save.IsEmpty() || Out.bAllowSaves)) {Error = TEXT("campaign saves require coop mode");return false;}
	if (Out.Name.IsEmpty() || Out.Name != UTF8_TO_TCHAR(ei::netmenu::cleanName(TCHAR_TO_UTF8(*Out.Name)).c_str()))
	{Error = TEXT("name must be a valid multiplayer name");return false;}
	if (Out.Password != UTF8_TO_TCHAR(ei::netmenu::clean(TCHAR_TO_UTF8(*Out.Password), ei::netmenu::PasswordMax).c_str()))
	{Error = TEXT("password must be a valid multiplayer password");return false;}
	return true;
}
}

const FSettings& Settings() {return Config;}
FString CheckpointSlot() {return FString::Printf(TEXT("server_%d"), Config.Port);}

bool Load(FString& Error)
{
	FString Path, Text;
	if ((!FParse::Value(FCommandLine::Get(), TEXT("--config="), Path)
		&& !FParse::Value(FCommandLine::Get(), TEXT("EIServerConfig="), Path)) || Path.IsEmpty())
	{Error = TEXT("use --start_server_only --config=<server.json>");return false;}
	// A packaged game's working directory is Binaries/Win64. Resolve the
	// operator's relative path beside the top-level executable instead.
	Path = FPaths::ConvertRelativePathToFull(FPaths::RootDir(), Path);
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{Error = TEXT("could not read server configuration");return false;}
	if (!GUsingNullRHI || FApp::CanEverRender()) {Error = TEXT("server requires -nullrhi");return false;}
	FSettings Next;
	if (!Parse(Text, Next, Error)) return false;
	Config = MoveTemp(Next);
	return true;
}

void Log(const FString& Event)
{
	UE_LOG(LogTemp, Display, TEXT("EI server %s"), *Event);
	// Shipping may omit UE_LOG. Keep an operator log without command lines,
	// credentials, player names, addresses or the network driver's login URLs.
	const FString File = FPaths::ProjectLogDir() / FString::Printf(TEXT("Server-%d.log"), Config.Port);
	const FString Line = FDateTime::UtcNow().ToIso8601() + TEXT(" ") + Event + LINE_TERMINATOR;
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	const uint32 Flags = IFileManager::Get().FileSize(*File) < 2 * 1024 * 1024 ? FILEWRITE_Append : 0;
	FFileHelper::SaveStringToFile(Line, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), Flags | FILEWRITE_AllowRead);
}

void Fail(const FString& Error)
{
	Log(TEXT("stopped: ") + Error);
	// A startup refusal must signal failure to a supervising process. On
	// Windows a posted WM_QUIT before the game loop otherwise returns success.
	FPlatformMisc::RequestExitWithStatus(!WITH_EDITOR && !GIsRunning, 2);
}
}
