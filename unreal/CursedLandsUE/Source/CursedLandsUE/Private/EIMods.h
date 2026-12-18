#pragma once
// ModStore's place in the game: the installed packages under Saved/mods, each named
// profile's choice of them, what is mounted over the original archives for this run
// and the downloads. The rules are EIFormats_modstore. Packages are data, except a formula
// package's Lua hooks, which run only in the bounded kernel of EIFormats_modlua (EILua).
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EIFormats_modstore.h"

class UEISaveGame;
namespace ei { class Database; class GameData; class ResArchive; }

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
// ModStore.patch_database(db, multiplayer_db): the packages' field patches of one database, the campaign's or the
// original multiplayer one ("database": "multiplayer"), every one checked before any is applied. The message names
// the first that does not fit; nothing is changed then.
ei::modstore::Msg PatchDatabase(const ei::modstore::Mounted& Mounted, ei::Database& Db, bool bMultiplayer);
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
bool Formula(const UObject* Context, const char* Hook, float& Value, const std::map<std::string, double>& Numbers = {}, const char* Source = nullptr,
	const std::string& Prototype = {}, const std::map<std::string, std::string>& Strings = {});
uint64 FormulaRevision();
// Apply the optional solo companion total after all records or reward shares have settled.
void CompanionExperience(const UObject* Context, const char* Source, int32 OnlyMerc = -1);
float ExperienceShare(const UObject* Context, const std::string& Prototype, bool bPlayer, bool bCompanion,
	float Share, float Total, int32 Count, const char* Source);
bool TableFormula(const UObject* Context, const char* Hook, ei::modlua::Value& Value, ei::modlua::Value Input,
	const char* Mode, const ei::modlua::Validate& Validate);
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
// When AllowsMultiplayer is false: a mod's own reason (the mods could not start, a package does not support the
// mode) in the player's language; "" when the profile itself is refused (sandbox, unsupported rules).
FString MultiplayerProblem(bool bOriginalMultiplayer);
// GH-307, session.gd's hello: a joining seat's setup (its CaptureConfig) against the host's: "" when they may play
// together, else the reason in the player's language (the host's gameplay packages, or the options' values).
// The host refuses with it and the guest words the refusal with it (ei::modstore::joinError).
FString JoinRefusal(const FString& HostConfig, const FString& GuestConfig);
// GH-307: for a guest refused for its mods whose every one of the host's gameplay packages is installed here as the
// host has it (ei::modstore::planJoin): the question that offers the host's setup, naming the packages; else "".
// When the host's packages missing here are all in the catalog (planJoin's downloadable), the question offers to
// download them first, naming each with its size and source and saying that mods are other players' work.
// The packages the catalog does not offer come from the host (planJoin's obtainable), named "(from the host)".
FString HostSetupQuestion(const FString& HostConfig, bool* bDownloads = nullptr);
// GH-307: starts the catalog downloads of the host's packages missing here (PackageJobs().StartJoinDownloads);
// "" when started, else the reason.
// bStarted: there was a catalog download to start (none: the host sends everything missing).
FString StartHostSetupDownloads(const FString& HostConfig, bool& bStarted);
// GH-307: the host's packages missing here that the catalog does not offer, with the host's digests (planJoin's missing).
void HostTransferKeys(const FString& HostConfig, TArray<FString>& Keys, TArray<FString>& Digests);
// The host sending them ("Receiving the host's mods, 1 of 2: 40%"), with the question that stops it when bAskToStop.
FString HostTransferProgress(int32 Package, int32 Count, float Fraction, bool bAskToStop);
// GH-307, the host: one of its mounted gameplay packages, or a package one of them needs, as a package archive for a
// guest that lacks it ("" or the reason; ei::modstore::joinRequired). Any other cosmetic choice, another version or an
// unmounted package is refused.
FString PackForGuest(const FString& Key, TArray<uint8>& Out);
// The join downloads' progress in the player's language ("Downloading the host's mods, 1 of 2: ... 40%"), with the
// question that stops them when bAskToStop.
FString HostSetupDownloadProgress(bool bAskToStop);
// GH-307: takes the host's setup into a new game profile ("Modded game", as enabling a gameplay mod makes one; an
// existing profile is left as it is): the host's gameplay packages, this seat's cosmetic ones and the host's option
// values. A restart mounts them (Restart). False with the reason in the player's language.
bool AdoptHostSetup(const FString& HostConfig, FString& Error);
// The new profile about to be seeded (ModStore.create_profile's initial packages).
FString ConfigForNewProfile(const FString& ProfileId);
// Writes the new profile's packages before the profile is published (AUD-07558f2: ModStore.create_profile writes
// profiles and selection together, so a failed write leaves nothing behind). True when nothing is pending.
bool RecordNewProfile(const FString& ProfileId, FString& Error);

// Saves
FString CaptureConfig();
// GH-307: CaptureConfig's gameplay packages and their options as one digest (ei::modstore::multiplayerSignature).
FString MultiplayerSignature();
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
	// GH-307: the catalog packages a refused guest needs for the host's setup, one after another. Each is checked
	// against the host's content digest before it is published: one that differs leaves nothing installed.
	FString StartJoinDownloads(TArray<FString> Ids, TArray<FString> Digests);
	// The packages the host sent (archives at Files, Keys id@version), installed one after another the same way.
	FString StartJoinImports(TArray<FString> Files, TArray<FString> Keys, TArray<FString> Digests);
	bool Joining() const { return !JoinIds.IsEmpty(); }
	// The join downloads once they end: true, once, with "" or the reason in the player's language.
	bool TakeJoinResult(FString& Error);
	int32 JoinStep() const { return JoinIndex; }
	int32 JoinSteps() const { return JoinIds.Num(); }
	void Cancel();
	bool Busy() const { return Worker.IsValid(); }
	bool Importing() const { return !Imports.IsEmpty(); }
	FString TakeResult();
	FString Title() const;
	FString Status() const;
	TOptional<float> Progress() const;
private:
	void StartImportFile();
	FString BeginDownload(const FString& Id);
	FString BeginJoinStep();
	FString BeginJoinFile(const FString& File, const FString& Key);
	void FinishJoinStep(const FString& Error);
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
	TArray<FString> JoinIds, JoinDigests, JoinFiles;
	int32 JoinIndex = 0;
	FString ExpectedDigest, JoinError;
	bool bJoinDone = false;
	FString Work;
	FString Completion;
};
FPackageJobs& PackageJobs();

// The transport: WinHTTP with redirects off, so every hop is checked first (EIModHttp.cpp).
ei::modstore::Fetcher HttpFetcher();
bool HttpAvailable();

// The system's file dialogs. -EIFilePick=<a>|<b> answers them in a test.
TArray<FString> PickFiles(const FString& Kind, const FString& Patterns, bool bMultiple);
// The file dialog's filter: "Kind NUL Patterns NUL NUL" (OPENFILENAMEW lpstrFilter), Len() + 1 characters of "Kind|Patterns|".
TArray<TCHAR> PickFilter(const FString& Kind, const FString& Patterns);
FString PickFolder();
// The -EIFilePick=<a>|<b> answer, when the command line has one (not in Shipping).
TArray<FString> ModFilePickOverride(bool& bAnswered);
// A filter's extensions for the macOS panel: "*.exe;*.eipack" -> exe, eipack (lower case, no wildcard-only parts).
TArray<FString> PickExtensions(const FString& Patterns);
}
