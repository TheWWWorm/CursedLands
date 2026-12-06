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
	// What Run prints, apart from the console's own output: that is left as it was, whatever the line limit (the
	// report's status, game_console.gd's separate response; AUD-facb16d).
	TArray<FString> Capture(TFunctionRef<void()> Run);
	void Fields(FJsonObject& J) const;
	void SmokeTick();

	// Consume only the snapshot this game instance created for texture reload.
	void FinishTextureReload(const FString& Slot);
	int32 TextureReloads = 0;  // reload_textures runs that started a load (CL-204)
	bool bUnlocked = true;  // no unlock word needed (CL-209); "thingamabob" still answers
	FString Placement = TEXT("t");
	int32 LineLimit = 500, FontSize = 16;
	TArray<FString> History, Lines;
	// AUD-3ba6726: the output's place in all the lines ever printed (Lines[0] is line LinesBase), a count bumped when
	// Lines is replaced as a whole (clear, a capture), and the output rows built: new output adds its own rows.
	int64 LinesBase = 0;
	int32 LinesGeneration = 0, OutputRowsBuilt = 0;
	int32 Opens = 0, Commands = 0;
	FString SuggestionLog;  // -EIConsoleScript's "?" lines
	FString Directory() const;
#if WITH_DEV_AUTOMATION_TESTS
	// The console's panel shown without a game viewport (a test paints it offscreen), and its output's scroll offset.
	TSharedRef<class SWidget> TestOpenView();
	float TestOutputOffset() const;
	float TestOutputEnd() const;
	void TestScrollOutput(float Offset);
#endif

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
