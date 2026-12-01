#pragma once
// ModStore's place in the game: the installed packages under Saved/mods, each named
// profile's choice of them, what is mounted over the original archives for this run
// and the downloads. The rules are EIFormats_modstore. Packages are data, except a formula
// package's Lua hooks, which run only in the bounded kernel of EIFormats_modlua (EILua).
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EIFormats_modstore.h"

class UEISaveGame;
namespace ei { class GameData; class ResArchive; }

namespace EIMods
{
ei::modstore::Store& Store();
ei::modstore::SettingsFile& Settings();
FString RootFolder();
// A message in the player's language, its arguments too where they are keys.
FString Text(const ei::modstore::Msg& Message);
FString ToF(const std::string& Utf8);
std::string ToUtf8(const FString& Text);
std::string Language();

// ModStore.mount: what GameData::open's archives read for this campaign's profile. A failure
// mounts nothing and is kept as StartupError, which stops a new game until it is fixed.
void Mount(const FString& Campaign, ei::GameData& Game);
void Overlay(const char* Archive, ei::ResArchive& Target);
// The mounted packages on another copy of the same campaign's data: its texture archives read the packages'
// entries and its database takes their patches. The map opens its own ei::GameData; without this the ground,
// creatures and objects kept the original textures while the interface showed the packages' (issue 152).
void ApplyMounted(ei::GameData& Game);
// WikiSource.select_campaign: another campaign's opened data with that campaign's own profile packages (their database
// patches and archive overrides), resolved without mounting them into this run: Current, MountRevision and the
// formulas stay this run's (AUD-2267e38). False, with nothing patched, when the profile cannot be resolved or a patch
// does not fit.
bool MountCopy(const FString& Campaign, ei::GameData& Game);
const ei::modstore::Mounted& Current();
// Changes at each Mount and ApplyMounted: the only runtime writers of a game database (load audit LDP keys the
// Arena's merged database on it).
uint64 MountRevision();
FString StartupError();
FString MountedCampaign();
// A bound option's value, its ModSchema default without one.
float Capability(const char* Binding);

// ModFormula (game/mod_formula.gd): the mounted formula packages' hooks, each in a fresh
// bounded Lua state, on the host only (a guest's call keeps Value and returns true).
// False when the run is stopped, now or before: Value is unchanged and the caller skips
// its write. A failure is Session.stop_mod_script: the log line MOD_FORMULA_STOP, the
// world held by a pause nothing lifts, every player told, saves refused until the menu.
bool HasFormula(const char* Hook);
bool Formula(const UObject* Context, const char* Hook, float& Value, const std::map<std::string, double>& Numbers = {}, const char* Source = nullptr);
bool FormulaStopped();
void StopFormulas(const UObject* Context, const FString& Diagnostic);
void ClearFormulaStop();
int32 FormulaCalls();

// The selected profile's packages differ from what this run mounted.
bool NeedsRestart();
// After a profile switch that needs no restart: the mount takes the selected profile's option values (AUD-13d9da4).
void FollowProfile();
// DataSwitch.restart: a new process into the menu, so every cache of the old files goes.
// bDropDataRoot: the relaunch leaves out -EIRoot=, so a game folder the player just imported or chose (and
// remembered) is the one it opens; a forced root would bring the old files back and hide the campaign switch.
void Restart(bool bDropDataRoot = false);
// The command line without its -EIRoot= argument (quoted or not).
FString WithoutDataRoot(const FString& CommandLine);
bool RestartRequested();

// ModPanel._save_packages. Enabling on the original saves makes a separate profile first.
bool ApplyPackages(const TArray<FString>& Keys, FString& Error);
bool ApplyValues(const std::map<std::string, double>& Values, FString& Error);
std::vector<ei::modstore::OptionDef> ProfileOptions();
// The option values in force: a run's own (a loaded save, an edit in play), else the profile's; defaults filled in.
std::map<std::string, double> EffectiveValues();
// mod_store.gd apply_settings during a run (AUD-1d1ed6d): at camp, the host's edit goes into this run and its saves;
// the profile keeps its own values.
bool ApplyRunValues(const std::map<std::string, double>& Values, UWorld* World, FString& Error);
FString ModeError(const char* Mode);
bool AllowsMultiplayer(bool bOriginalMultiplayer);
// The new profile about to be seeded (ModStore.create_profile's initial packages).
FString ConfigForNewProfile(const FString& ProfileId);
// Writes the new profile's packages before the profile is published (AUD-07558f2: ModStore.create_profile writes
// profiles and selection together, so a failed write leaves nothing behind). True when nothing is pending.
bool RecordNewProfile(const FString& ProfileId, FString& Error);

// Saves
FString CaptureConfig();
FString SavedError(const FString& Config);
void RestoreRun(const FString& Config);
void EndRun();
void KeepSaveError(const FString& Message);
FString TakeSaveError();

// ModStore.copy_default_save
FString CopyDefaultSave(const FString& Slot);
TArray<FString> DefaultSaveSlots();

const std::vector<ei::modstore::CatalogEntry>& CatalogEntries();

// One package job per process. Preparation runs on a worker and publishing runs on the game thread.
class FPackageJobs
{
public:
	FPackageJobs();
	~FPackageJobs();
	FString StartDownload(const FString& Id);
	FString StartImport(TArray<FString> Files);
	void Cancel();
	bool Busy() const { return Worker.IsValid(); }
	bool Importing() const { return !Imports.IsEmpty(); }
	FString TakeResult();
	FString Title() const;
	FString Status() const;
	TOptional<float> Progress() const;
private:
	void StartImportFile();
	void StartTicker();
	void Tick();
	void Shutdown();
	void ClearWorker();
	void FinishImport(const FString& Error, bool bCancelled);

	struct FWorker;
	TSharedPtr<FWorker> Worker;
	FTSTicker::FDelegateHandle TickHandle;
	ei::modstore::CatalogEntry Item;
	TArray<FString> Imports;
	TArray<FString> ImportErrors;
	int32 ImportIndex = 0, InstalledCount = 0;
	FString Work;
	FString Completion;
};
FPackageJobs& PackageJobs();

// The transport: WinHTTP with redirects off, so every hop is checked first (EIModHttp.cpp).
ei::modstore::Fetcher HttpFetcher();
bool HttpAvailable();

// The system's file dialogs. -EIFilePick=<a>|<b> answers them in a test.
TArray<FString> PickFiles(const FString& Kind, const FString& Patterns, bool bMultiple);
FString PickFolder();
}
