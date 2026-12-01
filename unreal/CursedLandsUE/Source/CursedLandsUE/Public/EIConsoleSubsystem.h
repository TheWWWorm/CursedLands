#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include <string>
#include "EIConsoleSubsystem.generated.h"

class FJsonObject;
namespace ei::console { struct LiveData; }
class SEIConsole;
class FEIConsoleKeys;

// The developer console (ui/game_console.gd): ` opens it over any screen. Output,
// history, Tab completion, placement, find and text size; commands stay locked
// until "thingamabob". Its files live in <Saved>/console.
UCLASS()
class CURSEDLANDSUE_API UEIConsoleSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static UEIConsoleSubsystem* Get(const UObject* WorldContext);
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void Toggle();
	bool IsOpen() const;
	// One line as if typed (the history keeps it).
	void Submit(const FString& Line);
	void Run(const FString& Line);
	void Append(const FString& Text);
	const TArray<FString>& Output() const { return Lines; }
	void Fields(FJsonObject& J) const;
	void SmokeTick();

	// Consume only the snapshot this game instance created for texture reload.
	void FinishTextureReload(const FString& Slot);
	int32 TextureReloads = 0;  // reload_textures runs that started a load (CL-204)
	bool bUnlocked = true;  // no unlock word needed (CL-209); "thingamabob" still answers
	FString Placement = TEXT("t");
	int32 LineLimit = 500, FontSize = 16;
	TArray<FString> History, Lines;
	int32 Opens = 0, Commands = 0;
	FString SuggestionLog;  // -EIConsoleScript's "?" lines
	FString Directory() const;

private:
	FString TextureReloadSlot, TextureReloadFile;
	friend class SEIConsole;
	TSharedPtr<SEIConsole> View;
	TSharedPtr<FEIConsoleKeys> Keys;
	FTSTicker::FDelegateHandle Ticker;
	double CursorInterval = 0.0, CursorNext = 0.0;
	int32 ExecDepth = 0, ExecRemaining = 0;
	bool Tick(float Dt);
	void Prefs(bool bSave);
	void WriteFile(const FString& Name, const FString& Text);
	bool GamePlayable(class AEIPlayGameMode*& OutMode) const;
	void RunGame(const FString& Line, const TArray<FString>& W);
	void LogCursor();
	FString CursorText() const;
	// What the suggestions may name: the campaign's variables, the units, the zones, the files.
	ei::console::LiveData Live(const std::string& Typed) const;
};
