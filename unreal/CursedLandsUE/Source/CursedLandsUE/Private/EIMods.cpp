#include "EIMods.h"
#include "EIServer.h"
#include "EINativePath.h"
#include "EICoopBroadcast.h"
#include "EILmp.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIPlayGameState.h"
#include "EICampaignViewController.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"

#include "EIFormats.h"
#include "EIFormats_training.h"
#include "EIGameData.h"
#include "EIModDriver.h"
#include "EIBriefings.h"
#include "EIMovieSubsystem.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIText.h"
#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include <filesystem>

namespace EIMods
{
namespace
{
namespace ModsNs = ei::modstore;

struct FModsState
{
	TUniquePtr<ModsNs::Store> Store;
	TUniquePtr<ModsNs::SettingsFile> Settings;
	ModsNs::Mounted Current;
	FString StartupError, Campaign, MountedProfile;
	std::map<std::string, double> RunValues;
	bool bRunValues = false;
	FString SaveError;
	std::vector<ModsNs::CatalogEntry> Catalog;
	bool bCatalog = false;
	bool bRestarting = false;
	// Session.mod_script_failed and the hooks' invocation count (this process).
	bool bFormulaStopped = false;
	int32 FormulaCalls = 0;
	uint64 Revision = 1;
	// Only pure, hot lookups. The key contains every argument and the mode. Mounts and option changes clear it.
	using FLookup = std::tuple<std::string, std::string, std::string, float, std::map<std::string, double>>;
	std::map<FLookup, float> FormulaCache;
};
FModsState& ModsState()
{
	static FModsState State;
	return State;
}
std::filesystem::path ModsPath(const FString& Path)
{
	return std::filesystem::path(*EINativePath(Path));
}
TArray<FString>& ModsPendingPackages()
{
	static TArray<FString> Pending;
	return Pending;
}
FString ModsSettingsFile() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EIModProfiles.json")); }
FString ModsActiveProfile(const FString& Campaign)
{
	const FString Suffix = EIRulesProfiles::StorageSuffix(Campaign);
	if (Suffix.IsEmpty() || Suffix == TEXT("invalid-profile")) return TEXT("default");
	return FPaths::GetCleanFilename(Suffix);
}
}

FString RootFolder() { return EINativePath(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("mods"))); }

ModsNs::Store& Store()
{
	FModsState& S = ModsState();
	if (!S.Store)
	{
		S.Store = MakeUnique<ModsNs::Store>(ModsPath(RootFolder()));
		S.Store->rescan();
	}
	return *S.Store;
}

ModsNs::SettingsFile& Settings()
{
	FModsState& S = ModsState();
	if (!S.Settings) S.Settings = MakeUnique<ModsNs::SettingsFile>(ModsPath(ModsSettingsFile()));
	return *S.Settings;
}

FString ToF(const std::string& Utf8) { return UTF8_TO_TCHAR(Utf8.c_str()); }
std::string ToUtf8(const FString& Text) { return TCHAR_TO_UTF8(*Text); }

namespace
{
// Override only this process's active selection. The same catalog, package
// validation and multiplayer compatibility checks still run on both sides.
ModsNs::ProfileMods MountProfile(const FString& Profile)
{
	auto Choice = Settings().of(ToUtf8(Profile));
	if (EIServer::Requested() && EIServer::Settings().Mods.IsSet())
	{
		Choice.packages.clear();
		for (const FString& Key : EIServer::Settings().Mods.GetValue()) Choice.packages.push_back(ToUtf8(Key));
	}
	return Choice;
}
}

std::string Language() { return ToUtf8(EIText::Language()); }

FString Text(const ModsNs::Msg& Message)
{
	FString Out = EIText::T(*ToF(Message.key));
	for (const std::string& Arg : Message.args)
	{
		int32 At = Out.Find(TEXT("%s"), ESearchCase::CaseSensitive);
		if (At == INDEX_NONE) At = Out.Find(TEXT("%d"), ESearchCase::CaseSensitive);
		if (At == INDEX_NONE) break;
		// A nested message arrives in English; its own table entry when it has one.
		Out = Out.Left(At) + EIText::T(*ToF(Arg)) + Out.Mid(At + 2);
	}
	return Out;
}

uint64& MountRevisionValue()
{
	static uint64 Revision = 1;
	return Revision;
}

// GH-308: the game's archive a mod's overrides are laid over, by its name (ModsNs::overlaidArchives).
static ei::ResArchive* GameArchive(ei::GameData& Game, const std::string& Name)
{
	if (Name == "textures.res") return Game.textures.get();
	if (Name == "redress.res") return Game.redress.get();
	if (Name == "menus.res") return Game.menus.get();
	if (Name == "figures.res") return Game.figures.get();
	if (Name == "texts.res") return Game.texts.get();
	if (Name == "textslmp.res") return Game.textsLmp.get();
	return nullptr;
}

namespace
{
void OverlayFrom(const ModsNs::Mounted& Mounted, const char* Archive, ei::ResArchive& Target);

// GH-308: database.res read through the mounted overrides; when a mod replaces any of its files, the database is built
// again from them, before the field patches (which then patch the mod's tables).
// GH-308: the loose files (maps, lighting) the mounted mods replace or add, for GameData::findFile and readFile.
void MountLoose(const ModsNs::Mounted& Mounted, ei::GameData& Game, bool bProcessTuning)
{
	std::map<std::string, std::string> Loose = ModsNs::looseOverrides(Mounted.overrides);
	Game.setLooseOverrides(Loose.empty() ? nullptr : std::make_shared<const std::map<std::string, std::string>>(std::move(Loose)), bProcessTuning);
	// GH-308: aiinfo.res tiledesc.reg (the ground types) is read when the game data opens, before the mods mount; read
	// it again through the mounted overlay, so a mod's table holds and an unmounted one goes.
	if (const std::unique_ptr<ei::ResArchive> AiInfo = ei::ResArchive::open(Game.findFile("res/aiinfo.res")))
	{
		OverlayFrom(Mounted, "aiinfo.res", *AiInfo);
		Game.tiledesc = AiInfo->has("tiledesc.reg") ? ei::reg::parse(AiInfo->read("tiledesc.reg")) : ei::reg::File();
	}
}

void MountDatabase(const ModsNs::Mounted& Mounted, ei::GameData& Game)
{
	if (!Game.database) return;
	const bool bHad = Game.database->overrides != nullptr || Game.multiplayerDatabaseOverrides != nullptr;
	OverlayFrom(Mounted, "database.res", *Game.database);
	// The multiplayer quests' items the campaign takes from databaselmp.res follow a mod's copy of it too.
	const auto Lmp = Mounted.overrides.find("databaselmp.res");
	Game.multiplayerDatabaseOverrides = Lmp == Mounted.overrides.end() ? nullptr : std::make_shared<const std::map<std::string, std::string>>(Lmp->second);
	if (bHad || Game.database->overrides || Game.multiplayerDatabaseOverrides) Game.loadDatabase();
}
}

ModsNs::Msg PatchDatabase(const ModsNs::Mounted& Mounted, ei::Database& Db, bool bMultiplayer)
{
	for (const ModsNs::Patch& Patch : Mounted.patches)
	{
		if (Patch.multiplayer != bMultiplayer) continue;
		const ei::DbRow* Row = Db.find(Patch.table, Patch.record);
		const auto Column = Row ? Row->find(Patch.field) : ei::DbRow::const_iterator();
		if (!Row || Column == Row->end() || Column->second.kind != ei::DbValue::Kind::Number)
			return ModsNs::Msg("Cannot patch %s: %s", {Patch.package, Patch.table + "/" + Patch.record + "/" + Patch.field});
		if (ModsNs::patchFieldWhole(Patch.table, Patch.field) && Patch.value != std::floor(Patch.value))
			return ModsNs::Msg("This database field requires a whole number: %s", {Patch.field});
	}
	for (const ModsNs::Patch& Patch : Mounted.patches)
		if (Patch.multiplayer == bMultiplayer) Db.patchNumber(Patch.table, Patch.record, Patch.field, Patch.value);
	return {};
}

static void RefreshSkillLimit();
void Mount(const FString& Campaign, ei::GameData& Game)
{
	ei::training::setSkillLimit(100);
	EIModDriver::Start();  // a test's script, whichever mode opened the game first
	++MountRevisionValue();
	FModsState& S = ModsState();
	S.FormulaCache.clear();
	++S.Revision;
	S.Campaign = Campaign;
	S.MountedProfile = ModsActiveProfile(Campaign);
	S.StartupError.Reset();
	const auto Profile = MountProfile(S.MountedProfile);
	ModsNs::Mounted Mounted = ModsNs::mount(Store().catalog(), Profile, ToUtf8(Campaign));
	if (Mounted.error)
	{
		S.StartupError = Text(Mounted.error);
		S.Current = ModsNs::Mounted{};
		return;
	}
	// CL-208: an override whose file is missing is left out; the rest of the mod loads.
	for (const std::string& Skipped : Mounted.skipped) UE_LOG(LogTemp, Warning, TEXT("MOD_OVERRIDE_MISSING: %s"), *ToF(Skipped));
	// ModFormula.mount's activation: every formula package configures and declares its hooks.
	for (const ei::modlua::Bundle& Bundle : Mounted.formulas)
	{
		const ei::modlua::Result Checked = ei::modlua::activate(Bundle);
		if (!Checked.ok)
		{
			UE_LOG(LogTemp, Warning, TEXT("MOD_FORMULA_START: %s: %s"), *ToF(Bundle.id), *ToF(Checked.error));
			S.StartupError = EIText::T(TEXT("A formula mod could not start. See the game log for details."));
			S.Current = ModsNs::Mounted{};
			return;
		}
	}
	S.bFormulaStopped = false;
	MountDatabase(Mounted, Game);
	// ModStore.patch_database: every patch checked before any is applied.
	if (Game.db)
	{
		if (const ModsNs::Msg Error = PatchDatabase(Mounted, *Game.db, false))
		{
			S.StartupError = Text(Error);
			S.Current = ModsNs::Mounted{};
			MountDatabase(S.Current, Game);  // the game's own database again
			return;
		}
	}
	S.Current = MoveTemp(Mounted);
	// GH-308: every archive the mods lay their files over (ModsNs::overlaidArchives), and the loose files.
	for (const std::string& Name : ModsNs::overlaidArchives())
		if (ei::ResArchive* Target = GameArchive(Game, Name)) Overlay(Name.c_str(), *Target);
	MountLoose(S.Current, Game, true);
	RefreshSkillLimit();
}

namespace
{
void OverlayFrom(const ModsNs::Mounted& Mounted, const char* Archive, ei::ResArchive& Target)
{
	const auto It = Mounted.overrides.find(Archive);
	Target.overrides = It == Mounted.overrides.end() ? nullptr : std::make_shared<const std::map<std::string, std::string>>(It->second);
	const auto Flip = Mounted.flipped.find(Archive);
	Target.flipped = Flip == Mounted.flipped.end() || Flip->second.empty() ? nullptr : std::make_shared<const std::set<std::string>>(Flip->second);
}
}

void Overlay(const char* Archive, ei::ResArchive& Target)
{
	OverlayFrom(ModsState().Current, Archive, Target);
}

bool MountCopy(const FString& Campaign, ei::GameData& Game)
{
	const auto Profile = MountProfile(ModsActiveProfile(Campaign));
	const ModsNs::Mounted Mounted = ModsNs::mount(Store().catalog(), Profile, ToUtf8(Campaign));
	if (Mounted.error) return false;
	MountDatabase(Mounted, Game);
	// ModStore.patch_database: every patch checked before any is applied, as Mount.
	if (Game.db && PatchDatabase(Mounted, *Game.db, false)) return false;
	for (const std::string& Name : ModsNs::overlaidArchives())
		if (ei::ResArchive* Target = GameArchive(Game, Name)) OverlayFrom(Mounted, Name.c_str(), *Target);
	MountLoose(Mounted, Game, false);  // a wiki copy keeps the open game's play tuning (AUD-8046d1d)
	return true;
}

void ApplyMounted(ei::GameData& Game)
{
	++MountRevisionValue();
	MountDatabase(ModsState().Current, Game);
	// Checked when they were mounted (Mount): a patch that does not fit stopped the mount.
	if (Game.db) PatchDatabase(ModsState().Current, *Game.db, false);
	for (const std::string& Name : ModsNs::overlaidArchives())
		if (ei::ResArchive* Target = GameArchive(Game, Name)) Overlay(Name.c_str(), *Target);
	MountLoose(ModsState().Current, Game, true);
}

const ModsNs::Mounted& Current() { return ModsState().Current; }
uint64 MountRevision() { return MountRevisionValue(); }
FString StartupError() { return ModsState().StartupError; }
FString MountedCampaign() { return ModsState().Campaign; }

float Capability(const char* Binding)
{
	const FModsState& S = ModsState();
	if (S.bRunValues)
	{
		// The save's own values, through the options that bind this capability.
		for (const ModsNs::OptionDef& Def : ModsNs::optionDefinitions(Store().catalog(), S.Current.order, "en"))
		{
			if (Def.binding != Binding) continue;
			const auto Value = S.RunValues.find(Def.key);
			if (Value != S.RunValues.end()) return float(Value->second);
		}
	}
	const auto It = S.Current.capabilities.find(Binding);
	return float(It == S.Current.capabilities.end() ? ModsNs::capabilityDefault(Binding) : It->second);
}

bool NeedsRestart()
{
	const FModsState& S = ModsState();
	if (S.Campaign.IsEmpty()) return false;
	const auto Now = MountProfile(ModsActiveProfile(S.Campaign));
	std::vector<std::string> Wanted = Now.packages, Have = S.Current.order;
	std::sort(Wanted.begin(), Wanted.end());
	std::sort(Have.begin(), Have.end());
	return Wanted != Have;
}

void FollowProfile()
{
	FModsState& S = ModsState();
	if (S.Campaign.IsEmpty() || NeedsRestart()) return;
	S.FormulaCache.clear();
	++S.Revision;
	S.MountedProfile = ModsActiveProfile(S.Campaign);
	if (const ModsNs::Msg Problem = ModsNs::bindValues(S.Current, Store().catalog(), Settings().of(ToUtf8(S.MountedProfile)).values))
		UE_LOG(LogTemp, Warning, TEXT("MOD_OPTIONS_REFUSED: %s"), *Text(Problem));
	RefreshSkillLimit();
}

FString WithoutDataRoot(const FString& CommandLine)
{
	// Split on the spaces outside quotes; every other argument is kept as written.
	TArray<FString> Args;
	FString Arg;
	bool bQuoted = false;
	for (const TCHAR C : CommandLine)
	{
		if (C == TEXT('"')) bQuoted = !bQuoted;
		if (!bQuoted && FChar::IsWhitespace(C))
		{
			if (!Arg.IsEmpty()) Args.Add(MoveTemp(Arg));
			Arg.Reset();
			continue;
		}
		Arg.AppendChar(C);
	}
	if (!Arg.IsEmpty()) Args.Add(Arg);
	Args.RemoveAll([](const FString& A) { return A.Replace(TEXT("\""), TEXT("")).StartsWith(TEXT("-EIRoot="), ESearchCase::IgnoreCase); });
	return FString::Join(Args, TEXT(" "));
}

void Restart(bool bDropDataRoot)
{
	FModsState& S = ModsState();
	if (S.bRestarting) return;
	S.bRestarting = true;
	// A phone cannot start a second copy of the app (CreateProc is a fatal error on Android): it quits, and the
	// player opens it again.
	if (PLATFORM_DESKTOP && !FParse::Param(FCommandLine::Get(), TEXT("EIModNoRelaunch")))
	{
		FProcHandle Handle = FPlatformProcess::CreateProc(FPlatformProcess::ExecutablePath(), bDropDataRoot ? *WithoutDataRoot(FCommandLine::GetOriginal()) : FCommandLine::GetOriginal(), true, false, false, nullptr, 0, nullptr, nullptr);
		if (!Handle.IsValid()) UE_LOG(LogTemp, Warning, TEXT("EI mods: the game could not start again"));
		FPlatformProcess::CloseProc(Handle);
	}
	FPlatformMisc::RequestExit(false);
}

bool RestartRequested() { return ModsState().bRestarting; }

bool ApplyPackages(const TArray<FString>& Keys, FString& Error)
{
	Error.Reset();
	if (EIRulesProfiles::Running())
	{
		Error = EIText::T(TEXT("Return to the main menu to change packages."));
		return false;
	}
	std::vector<std::string> Packages;
	for (const FString& Key : Keys) Packages.push_back(ToUtf8(Key));
	const FString Campaign = ModsState().Campaign;
	const ModsNs::Resolved Checked = ModsNs::resolve(Store().catalog(), Packages, ToUtf8(Campaign));
	if (Checked.error)
	{
		Error = Text(Checked.error);
		return false;
	}
	FString Profile = ModsActiveProfile(Campaign);
	ModsNs::Settings Next = Settings().data();
	if (Profile == TEXT("default") && ModsNs::chooseDefaultPackages(Next, Store().catalog(), Packages, Checked.order))
	{
		// GH-306: cosmetic packages (or none) stay on Current defaults and its saves; committed below.
	}
	else if (Profile == TEXT("default"))
	{
		// A gameplay mod is in the selection. Validated above, so a failed choice cannot switch the profile. The new
		// profile's saves are seeded for these packages (ConfigForNewProfile), and
		// Create records them (RecordNewProfile) before it selects the profile, so
		// a failed write leaves the default profile selected (AUD-07558f2).
		ModsPendingPackages() = Keys;
		const bool bCreated = EIRulesProfiles::Create(EIText::T(TEXT("Modded game")), EIRulesProfiles::PreferenceRules(), Error);
		ModsPendingPackages().Reset();
		return bCreated;
	}
	else
	{
		ModsNs::ProfileMods Mods = Settings().of(ToUtf8(Profile));
		Mods.packages = Packages;
		// Disabled mods' preferences are dropped from the run; their defaults come back.
		const auto Definitions = ModsNs::optionDefinitions(Store().catalog(), Checked.order, "en");
		std::map<std::string, double> Valid;
		for (const ModsNs::OptionDef& Def : Definitions)
		{
			const auto Value = Mods.values.find(Def.key);
			if (Value != Mods.values.end()) Valid[Def.key] = Value->second;
		}
		Mods.values = MoveTemp(Valid);
		Next.profiles[ToUtf8(Profile)] = MoveTemp(Mods);
	}
	if (const ModsNs::Msg Problem = Settings().commit(MoveTemp(Next), uint64(FDateTime::UtcNow().ToUnixTimestamp())))
	{
		Error = Text(Problem);
		return false;
	}
	return true;
}

bool ApplyValues(const std::map<std::string, double>& Values, FString& Error)
{
	Error.Reset();
	if (EIRulesProfiles::Running())
	{
		Error = EIText::T(TEXT("Return to the main menu to change packages."));
		return false;
	}
	const auto Definitions = ProfileOptions();
	if (const ModsNs::Msg Problem = ModsNs::valuesError(Definitions, Values))
	{
		Error = Text(Problem);
		return false;
	}
	const std::string Profile = ToUtf8(ModsActiveProfile(ModsState().Campaign));
	ModsNs::Settings Next = Settings().data();
	ModsNs::ProfileMods& Mods = Next.profiles[Profile];
	for (const auto& [Key, Value] : Values) Mods.values[Key] = Value;
	if (const ModsNs::Msg Problem = Settings().commit(MoveTemp(Next), uint64(FDateTime::UtcNow().ToUnixTimestamp())))
	{
		Error = Text(Problem);
		return false;
	}
	// Bound and formula values are read through the mount (AUD-13d9da4: formula options too).
	ModsNs::bindValues(ModsState().Current, Store().catalog(), Settings().of(Profile).values);
	return true;
}

std::vector<ModsNs::OptionDef> ProfileOptions()
{
	return ModsNs::optionDefinitions(Store().catalog(), ModsState().Current.order, Language());
}

FString ModeError(const char* Mode)
{
	const FModsState& S = ModsState();
	if (!S.StartupError.IsEmpty()) return S.StartupError;
	const ModsNs::Msg Problem = ModsNs::modeError(Store().catalog(), S.Current.order, Mode);
	return Problem ? Text(Problem) : FString();
}

namespace
{
// AllowsMultiplayer's three answers: the profile is refused, a mod is (its reason), or it may play.
enum class EMultiplayer { Refused, ModRefused, Allowed };
EMultiplayer MultiplayerVerdict(bool bOriginalMultiplayer, FString* Problem)
{
	if (!EIRulesProfiles::Ready()) return EMultiplayer::Refused;
	if (EIRulesProfiles::IsDefaultProfile()) return EMultiplayer::Allowed;
	const auto& Profiles = EIRulesProfiles::Document().profiles;
	const auto Selected = Profiles.find(ToUtf8(EIRulesProfiles::SelectedId()));
	if (Selected == Profiles.end() || !Selected->second.unsupported.empty() || Selected->second.sandbox.on) return EMultiplayer::Refused;
	const FModsState& Mods = ModsState();
	if (!Mods.StartupError.IsEmpty())
	{
		if (Problem) *Problem = Mods.StartupError;
		return EMultiplayer::ModRefused;
	}
	// GH-307 (owner, Q-123): gameplay packages play together too, when each supports the mode (session.gd
	// mode_error); the join then matches the seats' packages and options (JoinRefusal). Before, only cosmetic ones.
	if (const ModsNs::Msg Wrong = ModsNs::modeError(Store().catalog(), Mods.Current.order,
		bOriginalMultiplayer ? "original_multiplayer" : "campaign_coop"))
	{
		if (Problem) *Problem = Text(Wrong);
		return EMultiplayer::ModRefused;
	}
	return EMultiplayer::Allowed;
}
}

bool AllowsMultiplayer(bool bOriginalMultiplayer)
{
	return MultiplayerVerdict(bOriginalMultiplayer, nullptr) == EMultiplayer::Allowed;
}

FString MultiplayerProblem(bool bOriginalMultiplayer)
{
	FString Problem;
	return MultiplayerVerdict(bOriginalMultiplayer, &Problem) == EMultiplayer::ModRefused ? Problem : FString();
}

// A download's host as the question names it ("disk.yandex.ru", "127.0.0.1:8080").
static FString UrlHost(const FString& Url)
{
	int32 Start = Url.Find(TEXT("://"));
	Start = Start == INDEX_NONE ? 0 : Start + 3;
	int32 End = Url.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
	return Url.Mid(Start, End == INDEX_NONE ? MAX_int32 : End - Start);
}

FString HostSetupQuestion(const FString& HostConfig, bool* bDownloads)
{
	const ModsNs::JoinPlan Plan = ModsNs::planJoin(ToUtf8(HostConfig), Store().catalog(), CatalogEntries());
	if (bDownloads) *bDownloads = Plan.obtainable();
	if (Plan.obtainable())
	{
		FString Names;
		for (const std::string& Key : Plan.missing)
		{
			if (!Names.IsEmpty()) Names += TEXT(", ");
			Names += FString::Printf(TEXT("%s %s %s"), *ToF(Key.substr(0, Key.find('@'))), *ToF(Key.substr(Key.find('@') + 1)), *EIText::T(TEXT("(from the host)")));
		}
		for (const std::string& Key : Plan.catalog)
		{
			const ModsNs::CatalogEntry* Entry = ModsNs::findCatalogEntry(CatalogEntries(), Key.substr(0, Key.find('@')));
			const FString Host = UrlHost(ToF(Entry->primary.url));
			if (!Names.IsEmpty()) Names += TEXT(", ");
			const bool bSmall = Entry->bytes < 1048576;
			const FString Amount = bSmall ? FString::FromInt(int32(FMath::Max<uint64>(1, (Entry->bytes + 1023) / 1024)))
				: FString::SanitizeFloat(FMath::RoundToDouble(double(Entry->bytes) / 104857.6) / 10.0);
			const FString Size = EIText::T(bSmall ? TEXT("%s KB") : TEXT("%s MB")).Replace(TEXT("%s"), *Amount);
			Names += FString::Printf(TEXT("%s %s (%s, %s)"), *ToF(Entry->title), *ToF(Entry->version), *Size, *Host);
		}
		return EIText::T(TEXT("The host plays with mods that are not installed here: %s. Mods are made by other players, and each download is checked against the host's copy before it is used. Download them, use the host's mods and restart the game?"))
			.Replace(TEXT("%s"), *Names);
	}
	if (!Plan.ready()) return FString();
	FString Names;
	for (const std::string& Key : Plan.keys)
	{
		const ModsNs::Package& Package = Store().catalog().at(Key);
		if (!Names.IsEmpty()) Names += TEXT(", ");
		Names += ToF(Package.title()) + TEXT(" ") + ToF(Package.version);
	}
	return EIText::T(TEXT("The host plays with these mods, installed here too: %s. Use the host's mods and restart the game? Join again after the restart."))
		.Replace(TEXT("%s"), *Names);
}

FString StartHostSetupDownloads(const FString& HostConfig, bool& bStarted)
{
	bStarted = false;
	const ModsNs::JoinPlan Plan = ModsNs::planJoin(ToUtf8(HostConfig), Store().catalog(), CatalogEntries());
	if (!Plan.obtainable()) return EIText::T(TEXT("The host's mods are not all installed here."));
	if (Plan.catalog.empty()) return FString();
	bStarted = true;
	TArray<FString> Ids, Digests;
	for (const std::string& Key : Plan.catalog)
	{
		Ids.Add(ToF(Key.substr(0, Key.find('@'))));
		Digests.Add(ToF(Plan.digests.at(Key)));
	}
	return PackageJobs().StartJoinDownloads(MoveTemp(Ids), MoveTemp(Digests));
}

void HostTransferKeys(const FString& HostConfig, TArray<FString>& Keys, TArray<FString>& Digests)
{
	Keys.Reset();
	Digests.Reset();
	const ModsNs::JoinPlan Plan = ModsNs::planJoin(ToUtf8(HostConfig), Store().catalog(), CatalogEntries());
	if (!Plan.obtainable() || !Plan.catalog.empty()) return;
	for (const std::string& Key : Plan.missing)
	{
		Keys.Add(ToF(Key));
		Digests.Add(ToF(Plan.digests.at(Key)));
	}
}

FString HostTransferProgress(int32 Package, int32 Count, float Fraction, bool bAskToStop)
{
	FString Line = FText::Format(FText::FromString(EIText::T(TEXT("Receiving the host's mods, {0} of {1}: {2}"))), FMath::Clamp(Package + 1, 1, FMath::Max(Count, 1)),
		FMath::Max(Count, 1), FText::FromString(FString::Printf(TEXT("%d%%"), FMath::RoundToInt(FMath::Clamp(Fraction, 0.0f, 1.0f) * 100.0f)))).ToString();
	if (bAskToStop) Line += TEXT(" ") + EIText::T(TEXT("Stop the download?"));
	return Line;
}

namespace
{
ModsNs::Json ModsCurrentConfig();
}

FString PackForGuest(const FString& Key, TArray<uint8>& Out)
{
	Out.Reset();
	const std::string Wanted = ToUtf8(Key);
	const std::vector<std::string>& Order = Current().order;
	const auto Found = Store().catalog().find(Wanted);
	if (std::find(Order.begin(), Order.end(), Wanted) == Order.end() || Found == Store().catalog().end() ||
		!ModsNs::joinRequired(ModsCurrentConfig(), Wanted))
		return EIText::T(TEXT("The package cannot be sent."));
	ei::codec::Bytes Packed;
	if (const ModsNs::Msg Problem = ModsNs::packInstalled(Found->second.root, Packed)) return Text(Problem);
	Out.Append(Packed.data(), int32(Packed.size()));
	return FString();
}

FString HostSetupDownloadProgress(bool bAskToStop)
{
	const FPackageJobs& Jobs = PackageJobs();
	FString Step = Jobs.Status();
	if (const TOptional<float> Done = Jobs.Progress(); Done.IsSet()) Step += FString::Printf(TEXT(" %d%%"), FMath::RoundToInt(Done.GetValue() * 100.0f));
	FString Line = FText::Format(FText::FromString(EIText::T(TEXT("Downloading the host's mods, {0} of {1}: {2}"))),
		FMath::Min(Jobs.JoinStep() + 1, FMath::Max(Jobs.JoinSteps(), 1)), FMath::Max(Jobs.JoinSteps(), 1), FText::FromString(Step)).ToString();
	if (bAskToStop) Line += TEXT(" ") + EIText::T(TEXT("Stop the download?"));
	return Line;
}

bool AdoptHostSetup(const FString& HostConfig, FString& Error)
{
	Error.Reset();
	const ModsNs::JoinPlan Plan = ModsNs::planJoin(ToUtf8(HostConfig), Store().catalog(), CatalogEntries());
	if (Plan.error)
	{
		Error = Text(Plan.error);
		return false;
	}
	if (!Plan.ready())
	{
		Error = EIText::T(TEXT("The host's mods are not all installed here."));
		return false;
	}
	const FModsState& S = ModsState();
	const std::vector<std::string> Order = ModsNs::adoptedPackages(Plan, Store().catalog(), S.Current.order);
	const ModsNs::Resolved Checked = ModsNs::resolve(Store().catalog(), Order, ToUtf8(S.Campaign));
	if (Checked.error)
	{
		Error = Text(Checked.error);
		return false;
	}
	// The values are checked against the new order's options before anything is written (ApplyValues reads the
	// mounted ones, which a restart changes).
	if (const ModsNs::Msg Problem = ModsNs::valuesError(ModsNs::optionDefinitions(Store().catalog(), Checked.order, "en"), Plan.values))
	{
		Error = Text(Problem);
		return false;
	}
	// A profile of this seat's own is left as it is: the host's setup gets a new one, from Current defaults.
	if (ModsActiveProfile(S.Campaign) != TEXT("default") && !EIRulesProfiles::Select(TEXT("default"), Error)) return false;
	TArray<FString> Keys;
	for (const std::string& Key : Order) Keys.Add(ToF(Key));
	if (!ApplyPackages(Keys, Error)) return false;
	const std::string Profile = ToUtf8(ModsActiveProfile(S.Campaign));
	ModsNs::Settings Next = Settings().data();
	ModsNs::ProfileMods& Mods = Next.profiles[Profile];
	for (const auto& [Key, Value] : Plan.values) Mods.values[Key] = Value;
	if (const ModsNs::Msg Problem = Settings().commit(MoveTemp(Next), uint64(FDateTime::UtcNow().ToUnixTimestamp())))
	{
		Error = Text(Problem);
		return false;
	}
	return true;
}

FString JoinRefusal(const FString& HostConfig, const FString& GuestConfig)
{
	const FModsState& S = ModsState();
	const ModsNs::Msg Problem = ModsNs::joinError(ToUtf8(HostConfig), ToUtf8(GuestConfig),
		ModsNs::optionDefinitions(Store().catalog(), S.Current.order, "en"));
	return Problem ? Text(Problem) : FString();
}

FString ConfigForNewProfile(const FString& ProfileId)
{
	const TArray<FString>& Pending = ModsPendingPackages();
	if (Pending.IsEmpty()) return FString();
	std::vector<std::string> Packages;
	for (const FString& Key : Pending) Packages.push_back(ToUtf8(Key));
	const FString Campaign = ModsState().Campaign;
	const ModsNs::Resolved Checked = ModsNs::resolve(Store().catalog(), Packages, ToUtf8(Campaign));
	if (Checked.error) return FString();
	return ToF(ei::modjson::canonical(ModsNs::snapshot(Store().catalog(), Checked.order, {}, ToUtf8(Campaign), ToUtf8(ProfileId))));
}

bool RecordNewProfile(const FString& ProfileId, FString& Error)
{
	Error.Reset();
	const TArray<FString>& Pending = ModsPendingPackages();
	if (Pending.IsEmpty()) return true;
	ModsNs::Settings Next = Settings().data();
	ModsNs::ProfileMods Mods;
	for (const FString& Key : Pending) Mods.packages.push_back(ToUtf8(Key));
	Next.profiles[ToUtf8(ProfileId)] = MoveTemp(Mods);
	if (const ModsNs::Msg Problem = Settings().commit(MoveTemp(Next), uint64(FDateTime::UtcNow().ToUnixTimestamp())))
	{
		Error = Text(Problem);
		return false;
	}
	return true;
}

namespace
{
// mod_store.gd effective(): the run's own values when it has them, else the active profile's.
const std::map<std::string, double>& ModsBaseValues()
{
	const FModsState& S = ModsState();
	return S.bRunValues ? S.RunValues : Settings().of(ToUtf8(ModsActiveProfile(S.Campaign))).values;
}

ModsNs::Json ModsCurrentConfig()
{
	const FModsState& S = ModsState();
	const std::string Profile = ToUtf8(ModsActiveProfile(S.Campaign));
	return ModsNs::snapshot(Store().catalog(), S.Current.order, ModsBaseValues(), ToUtf8(S.Campaign), Profile);
}
}

std::map<std::string, double> EffectiveValues()
{
	return ModsNs::runValues(ProfileOptions(), ModsBaseValues(), {});
}

bool ApplyRunValues(const std::map<std::string, double>& Values, UWorld* World, FString& Error)
{
	Error.Reset();
	const auto Definitions = ProfileOptions();
	ModsNs::Msg Problem = ModsNs::valuesError(Definitions, Values);
	if (!Problem)
	{
		const AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
		const UEIMovieSubsystem* Movie = World ? UEIMovieSubsystem::Get(World) : nullptr;
		const bool bBusy = !Mode || Mode->HasPendingTravel() || Mode->IsGameOver() || (Movie && Movie->IsPlaying());
		Problem = ModsNs::campEditError(World && World->GetNetMode() != NM_Client, EILmp::Active(World), bBusy,
			UEIBriefingSubsystem::IsVillage(World));
	}
	if (Problem)
	{
		Error = Text(Problem);
		return false;
	}
	FModsState& S = ModsState();
	S.FormulaCache.clear();
	++S.Revision;
	S.RunValues = ModsNs::runValues(Definitions, ModsBaseValues(), Values);
	S.bRunValues = true;
	ModsNs::bindValues(S.Current, Store().catalog(), S.RunValues);
	RefreshSkillLimit();
	return true;
}

bool HasFormula(const char* Hook)
{
	for (const ei::modlua::Bundle& Bundle : ModsState().Current.formulas)
	{
		for (const std::string& Declared : Bundle.hooks)
		{
			if (Declared == Hook) return true;
		}
	}
	return false;
}

uint64 FormulaRevision() { return ModsState().Revision; }
bool FormulaStopped() { return ModsState().bFormulaStopped; }
void ClearFormulaStop() { ModsState().bFormulaStopped = false; }
int32 FormulaCalls() { return ModsState().FormulaCalls; }

static ei::modlua::OptionOverrides FormulaOverrides(const FModsState& S)
{
	// A loaded save's own option values (session.mod_config), as Capability: passed beside the mounted bundles, which
	// are not copied (AUD-e382fbb).
	ei::modlua::OptionOverrides Saved;
	if (S.bRunValues)
	{
		for (const ModsNs::OptionDef& Def : ModsNs::optionDefinitions(Store().catalog(), S.Current.order, "en"))
		{
			if (!Def.binding.empty()) continue;
			const auto Run = S.RunValues.find(Def.key);
			if (Run != S.RunValues.end()) Saved[Def.modId][Def.id] = Run->second;
		}
	}
	return Saved;
}

static void RefreshSkillLimit()
{
	auto& S = ModsState();
	ei::training::setSkillLimit(100);
	if (!HasFormula("max_skill_level")) return;
	const auto Saved = FormulaOverrides(S);
	const auto Result = ei::modlua::transform(S.Current.formulas, "max_skill_level", 100, {},
		ToUtf8(S.Campaign), "configuration", &Saved);
	if (!Result.ok)
	{
		StopFormulas(nullptr, ToF(Result.error));
		S.StartupError = EIText::T(TEXT("A formula mod could not start. See the game log for details."));
		return;
	}
	ei::training::setSkillLimit(int(Result.value));
}

bool TableFormula(const UObject* Context, const char* Hook, ei::modlua::Value& Value, ei::modlua::Value Input,
	const char* Mode, const ei::modlua::Validate& Validate)
{
	// Deterministic configuration for creation screens and the authority, including before a world exists.
	if (!HasFormula(Hook)) return true;
	FModsState& S = ModsState();
	if (S.bFormulaStopped) return false;
	const auto Saved = FormulaOverrides(S);
	auto Result = ei::modlua::transformData(S.Current.formulas, Hook, Value, MoveTemp(Input), ToUtf8(S.Campaign), Mode, Validate, &Saved);
	S.FormulaCalls += Result.invocations;
	if (!Result.ok)
	{
		StopFormulas(Context, ToF(Result.error));
		return false;
	}
	Value = MoveTemp(Result.value);
	return true;
}

bool Formula(const UObject* Context, const char* Hook, float& Value, const std::map<std::string, double>& Numbers, const char* Source, const std::string& Prototype, const std::map<std::string, std::string>& Strings)
{
	FModsState& S = ModsState();
	UWorld* World = Context ? Context->GetWorld() : nullptr;
	// ModFormula.transform: nothing mounted, or not the host, keeps the value.
	if (S.Current.formulas.empty() || !World || World->GetNetMode() == NM_Client) return true;
	if (S.bFormulaStopped) return false;
	if (!HasFormula(Hook)) return true;
	ei::modjson::Value Input = ei::modjson::Value::makeObject();
	for (const auto& [Key, Number] : Numbers) Input.object[Key] = ei::modjson::Value::makeNumber(Number);
	if (Source) Input.object["source"] = ei::modjson::Value::makeString(Source);
	for (const auto& [Key, TextValue] : Strings) Input.object[Key] = ei::modjson::Value::makeString(TextValue);
	if (!Prototype.empty()) Input.object["prototype"] = ei::modjson::Value::makeString(Prototype);
	const UGameInstance* Instance = World->GetGameInstance();
	const UEILmpSubsystem* Lmp = Instance ? Instance->GetSubsystem<UEILmpSubsystem>() : nullptr;
	const char* Mode = Lmp && Lmp->Active() ? "original_multiplayer" : World->GetNetMode() != NM_Standalone ? "campaign_coop" : "single_player";
	const bool bCache = Strings.empty() && !Source && (FCStringAnsi::Strcmp(Hook, "unit_actions") == 0 || FCStringAnsi::Strncmp(Hook, "coop_", 5) == 0
		|| FCStringAnsi::Strcmp(Hook, "armor_minimum_fraction") == 0);
	FModsState::FLookup Lookup;
	if (bCache)
	{
		Lookup = std::make_tuple(Hook, Mode, Prototype, Value, Numbers);
		if (const auto Found = S.FormulaCache.find(Lookup); Found != S.FormulaCache.end())
		{
			Value = Found->second;
			return true;
		}
	}
	const auto Saved = FormulaOverrides(S);
	const ei::modlua::Transform Result = ei::modlua::transform(S.Current.formulas, Hook, double(Value), MoveTemp(Input), ToUtf8(S.Campaign), Mode,
		Saved.empty() ? nullptr : &Saved);
	S.FormulaCalls += Result.invocations;
	if (!Result.ok)
	{
		StopFormulas(Context, ToF(Result.error));
		return false;
	}
	Value = float(Result.value);
	if (bCache)
	{
		if (S.FormulaCache.size() >= 4096) S.FormulaCache.clear();
		S.FormulaCache.emplace(MoveTemp(Lookup), Value);
	}
	return true;
}

void CompanionExperience(const UObject* Context, const char* Source, int32 OnlyMerc)
{
	if (!HasFormula("companion_experience") || FormulaStopped()) return;
	UWorld* World = Context ? Context->GetWorld() : nullptr;
	if (!World || World->GetNetMode() != NM_Standalone || EILmp::Active(Context)) return;
	const auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	const AEIUnit* Hero = AEIPlayGameMode::MainHero(Context);
	if (!Mode || !Hero) return;

	TArray<TPair<AEIUnit*, float>> Totals;
	for (AEIUnit* Unit : Mode->Party)
	{
		if (!Unit || Unit == Hero || Unit->MercNumber < 0 || Unit->bPet
			|| (OnlyMerc >= 0 && OnlyMerc != Unit->MercNumber)) continue;
		float Total = Unit->TotalExperience;
		if (!Formula(Unit, "companion_experience", Total,
			{{"hero_total", Hero->TotalExperience}, {"hero_intelligence", Hero->Stats.Intel},
			 {"intelligence", Unit->Stats.Intel}, {"available", Unit->Experience}},
			Source, ToUtf8(Unit->Prototype))) return;
		if (Total != Unit->TotalExperience) Totals.Emplace(Unit, Total);
	}
	for (const auto& Pair : Totals)
	{
		AEIUnit* Unit = Pair.Key;
		// Preserve already spent points, including a deficit for a stronger hire.
		Unit->Experience += Pair.Value - Unit->TotalExperience;
		Unit->Stats.TotalExperience = Unit->TotalExperience = Pair.Value;
		if (Unit->IsAlive()) Unit->RefreshExperiencePools();
	}
}

float ExperienceShare(const UObject* Context, const std::string& Prototype, bool bPlayer, bool bCompanion,
	float Share, float Total, int32 Count, const char* Source)
{
	if (HasFormula("experience_share") && !Formula(Context, "experience_share", Share,
		{{"total", Total}, {"recipient_count", double(Count)}, {"is_player", double(bPlayer)},
		 {"is_companion", double(bCompanion)}, {"is_hero", double(bPlayer && !bCompanion)}}, Source, Prototype)) return 0;
	return Share;
}

void StopFormulas(const UObject* Context, const FString& Diagnostic)
{
	FModsState& S = ModsState();
	if (S.bFormulaStopped) return;
	S.bFormulaStopped = true;
	UE_LOG(LogTemp, Warning, TEXT("MOD_FORMULA_STOP: %s"), *Diagnostic);
	UWorld* World = Context ? Context->GetWorld() : nullptr;
	if (!World) return;
	// Session._on_event "mod_script_failed": message.emit on every peer. The host's run and a guest's FormulaStop event
	// (EICoopBroadcast::ReadEvent) both come here; the line is this seat's own field line (FieldSeatMessage, as "msg"),
	// once (CL-376).
	const FString Line = EIText::T(TEXT("A formula mod failed. Simulation and saving have stopped. Return to the main menu and load a valid save. See the game log for details."));
	if (auto* Seat = Cast<AEICampaignViewController>(World->GetFirstPlayerController())) Seat->FieldSeatMessage(Line);
	else if (auto* GS = World->GetGameState<AEIPlayGameState>()) GS->AddSeatMessage(Line);
	EICoopBroadcast::FormulaStop(Context);
	// world.process_mode = DISABLED: a pause whose CanUnpause stays false until the menu.
	AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	APlayerController* Host = World->GetFirstPlayerController();
	if (Mode && Host)
	{
		Mode->bSessionHold = true;
		Mode->SetPause(Host, FCanUnpause::CreateLambda([] { return !FormulaStopped(); }));
		Mode->bSessionHold = false;
	}
}

FString CaptureConfig()
{
	return ToF(ei::modjson::canonical(ModsCurrentConfig()));
}

FString MultiplayerSignature()
{
	return ToF(ModsNs::multiplayerSignature(ModsCurrentConfig()));
}

FString SavedError(const FString& Config)
{
	const FModsState& S = ModsState();
	if (!S.StartupError.IsEmpty()) return S.StartupError;
	const ModsNs::Msg Problem = ModsNs::savedError(ToUtf8(Config), ModsCurrentConfig(), ModsNs::optionDefinitions(Store().catalog(), S.Current.order, "en"));
	return Problem ? Text(Problem) : FString();
}

void RestoreRun(const FString& Config)
{
	FModsState& S = ModsState();
	S.FormulaCache.clear();
	++S.Revision;
	std::map<std::string, double> Values;
	if (Config.IsEmpty() || ModsNs::savedError(ToUtf8(Config), ModsCurrentConfig(), ModsNs::optionDefinitions(Store().catalog(), S.Current.order, "en"), &Values))
	{
		S.bRunValues = false;
		RefreshSkillLimit();
		return;
	}
	S.RunValues = MoveTemp(Values);
	S.bRunValues = true;
	S.bFormulaStopped = false;  // a valid save loads into a running formula run again
	RefreshSkillLimit();
}

void EndRun()
{
	ModsState().FormulaCache.clear();
	++ModsState().Revision;
	ModsState().bRunValues = false;
	RefreshSkillLimit();
}

void KeepSaveError(const FString& Message) { ModsState().SaveError = Message; }

FString TakeSaveError()
{
	FString Out = ModsState().SaveError;
	ModsState().SaveError.Reset();
	return Out;
}

namespace
{
FString ModsCampaignSaves()
{
	return ModsState().Campaign == TEXT("lost_in_astral") ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames/lost_in_astral")) : FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames"));
}
}

TArray<FString> DefaultSaveSlots()
{
	TArray<FString> Files, Out;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(ModsCampaignSaves(), TEXT("*.sav")), true, false);
	for (const FString& File : Files)
	{
		if (!File.EndsWith(TEXT(".info.sav"))) Out.Add(FPaths::GetBaseFilename(File));
	}
	Out.Sort();
	return Out;
}

FString CopyDefaultSave(const FString& Slot)
{
	const FString Campaign = ModsState().Campaign;
	const FString Profile = ModsActiveProfile(Campaign);
	if (EIRulesProfiles::Running() || Profile == TEXT("default")) return EIText::T(TEXT("Choose a named profile from the main menu first."));
	if (!ModsNs::identifier(ToUtf8(Slot))) return EIText::T(TEXT("Invalid save name."));
	if (!ModsState().StartupError.IsEmpty()) return ModsState().StartupError;
	const bool bAstral = Campaign == TEXT("lost_in_astral");
	const FString Source = bAstral ? FPaths::Combine(TEXT("lost_in_astral"), Slot) : Slot;
	UEISaveGame* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(Source, 0));
	if (!Save || !UEISaveGame::Readable(Save->Version)) return EIText::T(TEXT("The source save cannot be read."));
	// Only an unmodded save: its record names no gameplay package (GH-306: Current defaults may run cosmetic ones).
	ei::modjson::Value Config;
	if (!Save->ModConfig.IsEmpty())
	{
		if (!ei::modjson::parse(ToUtf8(Save->ModConfig), Config) || !ModsNs::unmoddedRecord(Config))
			return EIText::T(TEXT("Copy only an unmodded, non-sandbox save from Current defaults."));
	}
	Save->ModConfig = CaptureConfig();
	ei::ruleprofiles::Snapshot Snapshot;
	if (ei::ruleprofiles::decode(ToUtf8(Save->RulesSnapshot), Snapshot) || Save->RulesSnapshot.IsEmpty())
	{
		if (Save->RulesSnapshot.IsEmpty())
		{
			Snapshot = {ToUtf8(Campaign), "default", EIRulesProfiles::PreferenceRules()};
			Snapshot.rules["difficulty"] = FMath::Clamp(Save->Difficulty, 0, 1);
		}
		Snapshot.profile = ToUtf8(Profile);
		Save->RulesSnapshot = ToF(ei::ruleprofiles::encode(Snapshot));
	}
	const FString NewSlot = TEXT("copy_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(12).ToLower();
	const FString Folder = FPaths::Combine(TEXT("mods"), Profile, NewSlot);
	const FString Target = bAstral ? FPaths::Combine(TEXT("lost_in_astral"), Folder) : Folder;
	if (!UGameplayStatics::SaveGameToSlot(Save, Target, 0)) return EIText::T(TEXT("Could not create the save copy."));
	for (const TCHAR* Extension : {TEXT(".info.sav"), TEXT(".shot.png")})
	{
		const FString From = FPaths::Combine(ModsCampaignSaves(), Slot + Extension), To = FPaths::Combine(ModsCampaignSaves(), Folder + Extension);
		if (IFileManager::Get().FileExists(*From) && IFileManager::Get().Copy(*To, *From, false) != COPY_OK)
		{
			// mod_store.gd: a half copy is removed (AUD-28a2460).
			UGameplayStatics::DeleteGameInSlot(Target, 0);
			for (const TCHAR* Written : {TEXT(".info.sav"), TEXT(".shot.png")}) IFileManager::Get().Delete(*FPaths::Combine(ModsCampaignSaves(), Folder + Written), false, true, true);
			return EIText::T(TEXT("Could not finish the save copy."));
		}
	}
	return EIText::T(TEXT("Save copied to this profile: %s")).Replace(TEXT("%s"), *NewSlot);
}

const std::vector<ModsNs::CatalogEntry>& CatalogEntries()
{
	FModsState& S = ModsState();
	if (!S.bCatalog)
	{
		S.bCatalog = true;
		S.Catalog = ModsNs::catalogEntries();
#if !UE_BUILD_SHIPPING
		// A developer's local stand-in, loopback only: a test never contacts the real sources.
		FString File;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIModCatalogFile="), File))
		{
			FString Json;
			std::vector<ModsNs::CatalogEntry> Local;
			if (FFileHelper::LoadFileToString(Json, *File) && ModsNs::parseStandInCatalog(ToUtf8(Json), Local)) S.Catalog = MoveTemp(Local);
			else S.Catalog.clear();
		}
#endif
	}
	return S.Catalog;
}

// -------------------------------------------------------------- Package jobs ---
struct FPackageJobs::FWorker
{
	ModsNs::DownloadStatus Status;
	ModsNs::DownloadResult Result;
	TFuture<void> Future;
};

FPackageJobs& PackageJobs()
{
	static FPackageJobs Jobs;
	return Jobs;
}

FPackageJobs::FPackageJobs()
{
	FCoreDelegates::OnPreExit.AddRaw(this, &FPackageJobs::Shutdown);
}

FPackageJobs::~FPackageJobs()
{
	if (Worker) Shutdown();
}

void FPackageJobs::StartTicker()
{
	Completion.Reset();
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("EIModPackageJobs"), 0.0f, [this](float)
	{
		Tick();
		if (Busy()) return true;
		TickHandle.Reset();
		return false;
	});
}

void FPackageJobs::Shutdown()
{
	FTSTicker::RemoveTicker(TickHandle);
	TickHandle.Reset();
	if (!Worker) return;
	Cancel();
	Worker->Future.Wait();
	ClearWorker();
}

FString FPackageJobs::StartDownload(const FString& Id)
{
	if (Busy()) return EIText::T(TEXT("A package installation is already running."));
	ExpectedDigest.Reset();
	const FString Error = BeginDownload(Id);
	if (Error.IsEmpty()) StartTicker();
	return Error;
}

FString FPackageJobs::StartJoinDownloads(TArray<FString> Ids, TArray<FString> Digests)
{
	if (Busy()) return EIText::T(TEXT("A package installation is already running."));
	if (Ids.IsEmpty() || Ids.Num() != Digests.Num()) return EIText::T(TEXT("Unknown download."));
	JoinIds = MoveTemp(Ids);
	JoinDigests = MoveTemp(Digests);
	JoinIndex = 0;
	JoinError.Reset();
	bJoinDone = false;
	JoinFiles.Reset();
	const FString Error = BeginJoinStep();
	if (!Error.IsEmpty())
	{
		JoinIds.Reset();
		JoinDigests.Reset();
		ExpectedDigest.Reset();
		return Error;
	}
	StartTicker();
	return FString();
}

FString FPackageJobs::StartJoinImports(TArray<FString> Files, TArray<FString> Keys, TArray<FString> Digests)
{
	if (Busy()) return EIText::T(TEXT("A package installation is already running."));
	if (Files.IsEmpty() || Files.Num() != Keys.Num() || Keys.Num() != Digests.Num()) return EIText::T(TEXT("Unknown download."));
	JoinFiles = MoveTemp(Files);
	JoinIds = MoveTemp(Keys);
	JoinDigests = MoveTemp(Digests);
	JoinIndex = 0;
	JoinError.Reset();
	bJoinDone = false;
	const FString Error = BeginJoinStep();
	if (!Error.IsEmpty())
	{
		JoinIds.Reset();
		JoinDigests.Reset();
		JoinFiles.Reset();
		ExpectedDigest.Reset();
		return Error;
	}
	StartTicker();
	return FString();
}

FString FPackageJobs::BeginJoinStep()
{
	ExpectedDigest = JoinDigests[JoinIndex];
	return JoinFiles.IsEmpty() ? BeginDownload(JoinIds[JoinIndex]) : BeginJoinFile(JoinFiles[JoinIndex], JoinIds[JoinIndex]);
}

FString FPackageJobs::BeginJoinFile(const FString& File, const FString& Key)
{
	if (EIRulesProfiles::Running()) return EIText::T(TEXT("Return to the main menu to import mods."));
	// The archive must hold the package the host named: Tick compares its manifest with Item, as for a catalog entry.
	Item = ModsNs::CatalogEntry();
	FString Id, Version;
	if (!Key.Split(TEXT("@"), &Id, &Version)) return EIText::T(TEXT("Unknown download."));
	Item.id = ToUtf8(Id);
	Item.version = ToUtf8(Version);
	Item.title = Item.id;
	const FString Root = RootFolder();
	Work = FPaths::Combine(Root, TEXT(".import-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const std::filesystem::path Zip = ModsPath(File);
	const std::filesystem::path Staging(*Work), Installed(*Root);
	Worker = MakeShared<FWorker>();
	const TSharedPtr<FWorker> Job = Worker;
	Job->Future = Async(EAsyncExecution::Thread, [Job, Zip, Staging, Installed]
	{
		ModsNs::DownloadResult& Result = Job->Result;
		// The host's package: an override's file its folder lacks is not required (PAR-d00fb05); its digest is checked.
		ModsNs::Staged Stage = ModsNs::stagePackage(Zip, Staging, Installed, &Job->Status.cancel, true);
		Result.error = std::move(Stage.error);
		if (Result.error) return;
		Result.manifest = std::move(Stage.manifest);
		Result.staged = Staging;
		Result.inspected = ModsNs::inspectPackage(Staging, Result.manifest, &Job->Status.cancel);
	});
	return FString();
}

void FPackageJobs::FinishJoinStep(const FString& Error)
{
	FString Problem = Error;
	if (Problem.IsEmpty() && ++JoinIndex < JoinIds.Num())
	{
		Problem = BeginJoinStep();  // the running ticker goes on with it
		if (Problem.IsEmpty()) return;
	}
	JoinError = Problem;
	bJoinDone = true;
	JoinIds.Reset();
	JoinDigests.Reset();
	JoinFiles.Reset();
	ExpectedDigest.Reset();
}

bool FPackageJobs::TakeJoinResult(FString& Error)
{
	if (!bJoinDone) return false;
	bJoinDone = false;
	Error = MoveTemp(JoinError);
	JoinError.Reset();
	return true;
}

FString FPackageJobs::BeginDownload(const FString& Id)
{
	if (EIRulesProfiles::Running()) return EIText::T(TEXT("Return to the main menu to import mods."));
	const ModsNs::CatalogEntry* Found = ModsNs::findCatalogEntry(CatalogEntries(), ToUtf8(Id));
	if (!Found) return EIText::T(TEXT("Unknown download."));
	if (const ModsNs::Msg Problem = ModsNs::unavailable(*Found, ToUtf8(MountedCampaign()), HttpAvailable())) return Text(Problem);
	const FString Root = RootFolder();
	const FString Target = FPaths::Combine(Root, ToF(Found->key()));
	if (IFileManager::Get().DirectoryExists(*Target)) return EIText::T(TEXT("This version is already installed. Use a new version to preserve existing saves."));
	if (!ModsNs::urlAllowed(*Found, Found->primary.url, Found->primary.hosts)) return EIText::T(TEXT("The download source is not allowed."));
	Item = *Found;
	Work = FPaths::Combine(Root, TEXT(".download-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!IFileManager::Get().MakeDirectory(*Work, true)) return EIText::T(TEXT("Could not create the mod storage folder."));
	uint64 Total = 0, Free = 0;
	const uint64 Needed = Item.space ? Item.space : Item.bytes * 3;
	if (FPlatformMisc::GetDiskTotalAndFreeSpace(Work, Total, Free) && Free > 0 && Free < Needed)
	{
		IFileManager::Get().DeleteDirectory(*Work, false, true);
		return EIText::T(TEXT("Not enough free space for this download."));
	}
	Worker = MakeShared<FWorker>();
	const TSharedPtr<FWorker> Job = Worker;
	const ModsNs::CatalogEntry Copy = Item;
	const std::filesystem::path WorkPath(*Work), Installed(*Root);
	const ModsNs::Fetcher Fetch = HttpFetcher();
	Job->Future = Async(EAsyncExecution::Thread, [Job, Copy, WorkPath, Installed, Fetch]
	{
		Job->Result = ModsNs::downloadAndPrepare(Copy, WorkPath, Installed, Fetch, Job->Status);
	});
	return FString();
}

FString FPackageJobs::StartImport(TArray<FString> Files)
{
	if (Files.IsEmpty()) return FString();
	if (Busy()) return EIText::T(TEXT("A package installation is already running."));
	if (EIRulesProfiles::Running()) return EIText::T(TEXT("Return to the main menu to import mods."));
	Imports = MoveTemp(Files);
	ImportErrors.Reset();
	ImportIndex = InstalledCount = 0;
	StartImportFile();
	StartTicker();
	return FString();
}

void FPackageJobs::StartImportFile()
{
	const FString Root = RootFolder();
	Work = FPaths::Combine(Root, TEXT(".import-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const std::filesystem::path Zip = ModsPath(Imports[ImportIndex]);
	const std::filesystem::path Staging(*Work), Installed(*Root);
	Worker = MakeShared<FWorker>();
	const TSharedPtr<FWorker> Job = Worker;
	Job->Future = Async(EAsyncExecution::Thread, [Job, Zip, Staging, Installed]
	{
		ModsNs::DownloadResult& Result = Job->Result;
		ModsNs::Staged Stage = ModsNs::stagePackage(Zip, Staging, Installed, &Job->Status.cancel);
		Result.error = std::move(Stage.error);
		if (Result.error) return;
		Result.manifest = std::move(Stage.manifest);
		Result.staged = Staging;
		Result.inspected = ModsNs::inspectPackage(Staging, Result.manifest, &Job->Status.cancel);
	});
}

void FPackageJobs::Cancel()
{
	if (Worker) Worker->Status.cancel = true;
}

void FPackageJobs::ClearWorker()
{
	IFileManager::Get().DeleteDirectory(*Work, false, true);
	Worker.Reset();
}

void FPackageJobs::Tick()
{
	if (!Worker->Future.IsReady()) return;
	FString Error;
	const ModsNs::DownloadResult& Result = Worker->Result;
	const bool bCancelled = Worker->Status.cancel.load();
	if (bCancelled) Error = EIText::T(Importing() ? TEXT("Import cancelled.") : TEXT("Download cancelled."));
	else if (Result.error) Error = Text(Result.error);
	else if (!Importing() && (Result.manifest.get("id")->string != Item.id || Result.manifest.get("version")->string != Item.version)) Error = EIText::T(TEXT("The package does not match this catalog entry."));
	else if (!ExpectedDigest.IsEmpty() && ToF(Result.inspected.package.digest) != ExpectedDigest) Error = EIText::T(TEXT("The downloaded package differs from the host's copy."));
	else if (const ModsNs::Msg Problem = Store().publish(Result.staged, Result.manifest, &Result.inspected)) Error = Text(Problem);
	ClearWorker();
	if (Importing()) FinishImport(Error, bCancelled);
	else if (Joining()) FinishJoinStep(Error);
	else Completion = Error.IsEmpty() ? EIText::T(TEXT("Installed. Turn the mod on, then apply and restart.")) : Error;
}

void FPackageJobs::FinishImport(const FString& Error, bool bCancelled)
{
	if (Imports.Num() == 1)
	{
		Completion = Error.IsEmpty() ? EIText::T(TEXT("Installed. Turn the mod on, then apply and restart.")) : Error;
		Imports.Reset();
		return;
	}
	if (Error.IsEmpty()) ++InstalledCount;
	else if (bCancelled) ImportErrors.Add(Error);
	else ImportErrors.Add(FPaths::GetCleanFilename(Imports[ImportIndex]) + TEXT(" — ") + Error);
	++ImportIndex;
	if (!bCancelled && ImportIndex < Imports.Num())
	{
		StartImportFile();
		return;
	}
	Completion = FText::Format(FText::FromString(EIText::T(TEXT("Installed {0} of {1} packages."))), InstalledCount, Imports.Num()).ToString();
	if (InstalledCount > 0) Completion += TEXT(" ") + EIText::T(TEXT("Turn installed mods on, then apply and restart."));
	for (const FString& Problem : ImportErrors) Completion += TEXT("\n") + Problem;
	Imports.Reset();
	ImportErrors.Reset();
}

FString FPackageJobs::TakeResult()
{
	FString Result = MoveTemp(Completion);
	Completion.Reset();
	return Result;
}

FString FPackageJobs::Title() const
{
	return Importing() ? FPaths::GetCleanFilename(Imports[ImportIndex]) : ToF(Item.title);
}

FString FPackageJobs::Status() const
{
	if (!Worker) return FString();
	if (Worker->Status.cancel.load()) return EIText::T(TEXT("Cancelling…"));
	if (Importing()) return FText::Format(FText::FromString(EIText::T(TEXT("Installing package {0} of {1}…"))), ImportIndex + 1, Imports.Num()).ToString();
	return EIText::T(*ToF(Worker->Status.get()));
}

TOptional<float> FPackageJobs::Progress() const
{
	if (!Worker || Importing()) return {};
	const std::string Text = Worker->Status.get();
	const double Size = double(FMath::Max<uint64>(Item.bytes, 1));
	if (Text.rfind("Downloading", 0) == 0) return float(FMath::Clamp(double(Worker->Status.received.load()) / Size, 0.0, 1.0));
	if (Text.rfind("Verifying download", 0) == 0) return float(FMath::Clamp(double(Worker->Status.hashed.load()) / Size, 0.0, 1.0));
	return Worker->Status.fraction.load();
}
}
