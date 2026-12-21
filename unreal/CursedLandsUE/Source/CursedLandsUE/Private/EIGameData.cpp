#include "EIGameData.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeExit.h"
#include "EIFigureComponent.h"
#include "EIArtUpscale.h"
#include "EITestRolls.h"
#include "EIMods.h"
#include "EINativePath.h"
#include "EIWikiCampaign.h"
#include "EIGraphicsSettings.h"
#include "EIRenderLighting.h"
#include "EIFormats_gfx.h"
#include "EIFormats_surface.h"
#include "EIFormats_gameimport.h"
#include "Misc/ConfigCacheIni.h"
#include "EIFormats_campaignprofile.h"
#include "EISaveScreens.h"
#include "EIScript.h"

#include "EIText.h"
#include "EIOptions.h"
#include "EIUnrealConvert.h"
#include "EIFormats_wounds.h"
#include "EIFormats_spells.h"
#include "EIFormats_arena_content.h"
#include "EIArenaText.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include <filesystem>
#include <map>
#include <memory>
#include <tuple>
#include <unordered_set>

DEFINE_LOG_CATEGORY_STATIC(LogEIData, Log, All);

struct FEIGameDataCache
{
	ei::GameData Game;
	ei::GameData MissingArenaAssets;
	ei::arena::DatabaseLease ArenaLease;
	std::unique_ptr<ei::GameData> ArenaAstral;
	std::shared_ptr<ei::Database> ArenaAstralDatabase;
	// Load audit LDP: the merged encounter database, reused while its base, expansion and the mod mount are the ones
	// it was made from (held, so a freed database's address cannot match).
	std::shared_ptr<ei::Database> ArenaMerged, ArenaMergedBase, ArenaMergedExpansion;
	uint64 ArenaMergedRevision = 0;
	// Load audit LDP: TextLine's answers (the HUD asks every frame), while the texts archive, the mod mount, the
	// language, code page and Lost in Astral patching are the ones they were read under.
	std::shared_ptr<ei::ResArchive> LinesTexts;
	uint64 LinesRevision = 0;
	std::string LinesLanguage;
	int32 LinesCodePage = -1;
	bool bLinesAstral = false;
	TMap<FString, FString> Lines;
	FString ArenaAstralRoot;
	bool bOpen = false;
	FString Root;
	TOptional<TMap<int64, FString>> VillagePersonas;
	ei::campaignprofile::Id Profile = ei::campaignprofile::Id::Original;
	std::map<std::string, std::shared_ptr<ei::FigModel>> Models;
	// Figure part geometry by fig and complexion; the material is the component's own (slot 0), so outfits of one
	// figure share it (AUD-d73529c, Godot figure.gd's figure and complexion key).
	std::map<std::pair<const ei::Fig*, std::string>, UStaticMesh*> PartMeshes;
	std::map<std::string, std::unique_ptr<ei::AnimClip>> Clips;  // "<template>|<clip>", null when missing
	std::map<std::string, std::unique_ptr<ei::anim::Morphs>> Morphs;  // "<template>"
	std::map<std::string, TArray<FString>> ClipNames;
	std::map<std::string, TArray<ei::anim::AdbClip>> Adb;
	// Load audit LDP: the pickers copied the names and the ADB rows on each pick and searched the names linearly.
	std::map<std::string, std::vector<ei::anim::AdbClip>> AdbRows;  // "<template>": Adb as the pickers take it
	std::map<std::string, std::unordered_set<std::string>> ClipSet;  // "<template>": lower-case ClipNames
	// The recent templates' .anm archives (AnmArchive): their clip names, clips and morphs come out of one read.
	std::map<std::string, std::pair<uint64, std::unique_ptr<ei::ResArchive>>> Anm;  // "<template>" -> (last use, .anm)
	uint64 AnmUses = 0;
};

namespace
{
std::string Utf8Lower(const FString& S)
{
	return std::string(TCHAR_TO_UTF8(*S.ToLower()));
}

// The settings a figure material is made under: gfx_sharp_units (Sharp) and, for a layered one with surfaces,
// gfx_materials (the surface texture). The materials outlive a zone, so they are part of the cache key: the next zone
// after a change makes materials of the new settings instead of reusing ones of the old (Port audit AUD-f0320fd).
bool FigureSharp(bool bPortraitFace)
{
	return !bPortraitFace && !FParse::Param(FCommandLine::Get(), TEXT("EINoSharpUnits")) && EIGraphicsSettings::On("gfx_sharp_units");
}
bool FigureSurfaces(bool bSurfaces)
{
	return bSurfaces && !FParse::Param(FCommandLine::Get(), TEXT("EINoUnitSurfaces")) && EIGraphicsSettings::On("gfx_materials");
}
FString FigureSettingsKey(bool bSharp, bool bSurfaces)
{
	return FString::Printf(TEXT("|sharp=%d|surface=%d"), bSharp ? 1 : 0, bSurfaces ? 1 : 0);
}

// A template's .anm (null without one), kept for the AnmKept templates used last: each clip of a template read the
// whole .anm again (5 ms a clip on zone13's 167 units).
constexpr size_t AnmKept = 32;
const ei::ResArchive* AnmArchive(FEIGameDataCache& Cache, const std::string& Key, const ei::GameData& Game, const std::string& Native)
{
	auto It = Cache.Anm.find(Key);
	if (It == Cache.Anm.end())
	{
		if (Cache.Anm.size() >= AnmKept)
		{
			auto Oldest = Cache.Anm.begin();
			for (auto Entry = Cache.Anm.begin(); Entry != Cache.Anm.end(); ++Entry)
			{
				Oldest = Entry->second.first < Oldest->second.first ? Entry : Oldest;
			}
			Cache.Anm.erase(Oldest);
		}
		It = Cache.Anm.emplace(Key, std::make_pair(uint64(0), ei::anim::anmArchive(Game.figureArchive(Native), Native))).first;
	}
	It->second.first = ++Cache.AnmUses;
	return It->second.second.get();
}

ei::Image ComposeGear(const ei::GameData& Game, const std::string& Mask, const std::vector<std::string>& Names,
	bool* bHasAuthoredLevel = nullptr)
{
	if (bHasAuthoredLevel) *bHasAuthoredLevel = false;
	auto Layers = ei::gear::loadLayers(Game, Mask, Names);
	if (EIArtUpscale::Enabled() && !Layers.empty())
	{
		std::vector<ei::Image> Prepared;
		Prepared.reserve(Layers.size());
		const int32 Limit = EIArtUpscale::TextureLimit();
		for (const ei::Image& Layer : Layers)
		{
			if (!Layer.valid()) continue;
			ei::Image Ready = EIArtUpscale::Resolve(Layer, true, Limit);
			// Keep the authored density until every contributing layer is ready.
			if (!Ready.valid()) return ei::gear::composeImages(MoveTemp(Layers));
			Prepared.push_back(MoveTemp(Ready));
		}
		ei::Image CloseUp = ei::gear::composeImages(MoveTemp(Prepared), false);
		ei::surface::authoredMips2x(CloseUp, ei::gear::composeImages(MoveTemp(Layers), false));
		if (bHasAuthoredLevel) *bHasAuthoredLevel = CloseUp.mips.size() > 1;
		return CloseUp;
	}
	return ei::gear::composeImages(MoveTemp(Layers));
}

FString DataRootFile()
{
	return FPaths::GetBaseFilename(EIOptions::Path(), false) + TEXT("-GameFolder.txt");
}

std::filesystem::path NativeDataFilename(const FString& Filename)
{
	const FString Absolute = EINativePath(Filename);
#if PLATFORM_WINDOWS
	return std::filesystem::path(*Absolute);
#else
	return std::filesystem::path(TCHAR_TO_UTF8(*Absolute));
#endif
}
}

void UEIGameDataSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Cache = MakeShared<FEIGameDataCache>();
	++Generation;
}

void UEIGameDataSubsystem::Deinitialize()
{
	Cache.Reset();
	Super::Deinitialize();
}

UEIGameDataSubsystem* UEIGameDataSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
	return GI ? GI->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
}

const ei::Database* UEIGameDataSubsystem::Db(const UObject* WorldContext)
{
	UEIGameDataSubsystem* Data = Get(WorldContext);
	return Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
}

bool UEIGameDataSubsystem::IsQuestItem(const ei::Database* InDb, const std::string& Id)
{
	return InDb && ei::play::itemKind(*InDb, Id) == "quest";
}

bool UEIGameDataSubsystem::IsQuestItem(const UObject* WorldContext, const FString& Id)
{
	return IsQuestItem(Db(WorldContext), std::string(TCHAR_TO_UTF8(*Id)));
}

FString UEIGameDataSubsystem::DefaultRoot()
{
	FString Root;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIRoot="), Root))
	{
		return Root;
	}
	if (FFileHelper::LoadFileToString(Root, *DataRootFile()) && !Root.TrimStartAndEnd().IsEmpty())
	{
		return Root.TrimStartAndEnd();
	}
#if PLATFORM_ANDROID
	// No APPDATA on a phone: the game files sit in the app's own external folder, as the Godot build keeps them in user://game.
	return FPaths::Combine(FPaths::ProjectPersistentDownloadDir(), TEXT("game"));
#else
	FString Base = GodotRoot(TEXT("cursed_lands"));
	return Base.IsEmpty() ? GodotRoot(TEXT("lost_in_astral")) : Base;
#endif
}

FString UEIGameDataSubsystem::GodotRoot(const FString& Campaign)
{
#if PLATFORM_WINDOWS
	const FString AppData = FPlatformMisc::GetEnvironmentVariable(TEXT("APPDATA"));
	if (AppData.IsEmpty()) return FString();
	const FString Folder = FPaths::Combine(AppData, TEXT("Godot/app_userdata/Cursed Lands"));
	// Each menu open asks for both campaigns, and every candidate opens texts.res and parses map.txt: keep each
	// campaign's answer while Godot's settings file is the same (load audit LDP).
	const FString Settings = FPaths::Combine(Folder, TEXT("settings.cfg"));
	const FString Key = Campaign + FString::Printf(TEXT("|%lld|"), IFileManager::Get().FileSize(*Settings))
		+ IFileManager::Get().GetTimeStamp(*Settings).ToString();
	static FCriticalSection KnownLock;
	static TMap<FString, FString> Known;
	{
		FScopeLock Lock(&KnownLock);
		if (const FString* Found = Known.Find(Key)) return *Found;
	}
	const FString Found = [&]() -> FString
	{
	FConfigFile Library;
	Library.Read(Settings);
	FString Installed, LastOpened;
	Library.GetString(TEXT("games"), *Campaign, Installed);
	Library.GetString(TEXT("game"), TEXT("root"), LastOpened);
	for (FString Root : {Installed, LastOpened, FPaths::Combine(Folder, TEXT("game"))})
	{
		Root = Root.TrimStartAndEnd().TrimQuotes();
		if (Root.IsEmpty()) continue;
		if (Root.StartsWith(TEXT("user://"))) Root = FPaths::Combine(Folder, Root.Mid(7));
		FPaths::NormalizeDirectoryName(Root);
		if (ei::gameimport::folderCampaign(NativeDataFilename(Root)) == TCHAR_TO_UTF8(*Campaign)) return Root;
	}
	return FString();
	}();
	FScopeLock Lock(&KnownLock);
	Known.Add(Key, Found);
	return Found;
#else
	return FString();
#endif
}

bool UEIGameDataSubsystem::ProbeRoot(const FString& Root, const FString& Expected, FString& OutError)
{
	// What GameData::open needs to succeed (res/textures.res and res/figures.res open as archives) and map.txt's
	// campaign, without the database, the tuning and the other archives a whole open reads: the switch opens the
	// game for real after OpenLevel (load audit LDP; the probe was a second full open in the button's frame). No
	// tuning is installed, so the open game keeps its own (AUD-8046d1d).
	if (Root.IsEmpty())
	{
		OutError = TEXT("no game files");
		return false;
	}
	ei::GameData Probe;
	Probe.root = TCHAR_TO_UTF8(*Root);
	const std::unique_ptr<ei::ResArchive> Textures = ei::ResArchive::open(Probe.findFile("res/textures.res"));
	const std::unique_ptr<ei::ResArchive> Figures = Textures ? ei::ResArchive::open(Probe.findFile("res/figures.res")) : nullptr;
	if (!Textures || !Figures)
	{
		OutError = FString(TEXT("Could not read res/textures.res or res/figures.res under ")) + Root;
		return false;
	}
	const std::unique_ptr<ei::ResArchive> Texts = ei::ResArchive::open(Probe.findFile("res/texts.res"));
	const int CodePage = Texts ? ei::text::detectCodePage(*Texts) : Probe.codePage;
	const ei::Bytes Map = Texts ? Texts->read("map.txt") : ei::Bytes();
	const FString Found = UTF8_TO_TCHAR(std::string(ei::campaignprofile::name(
		ei::campaignprofile::detect(ei::daylight::parseCampaign(ei::text::toUtf8(Map, CodePage))))).c_str());
	if (!Expected.IsEmpty() && Found != Expected)
	{
		OutError = TEXT("wrong campaign: ") + Found;
		return false;
	}
	return true;
}

bool UEIGameDataSubsystem::RememberRoot(const FString& Root)
{
	const FString File = DataRootFile();
	const FString Temp = File + TEXT(".") + FGuid::NewGuid().ToString();
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	std::error_code Error;
	if (FFileHelper::SaveStringToFile(Root, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		// Atomic same-directory replacement, including on Windows. A failed
		// write or rename leaves the last successful choice intact.
		std::filesystem::rename(NativeDataFilename(Temp), NativeDataFilename(File), Error);
		if (!Error) return true;
	}
	IFileManager::Get().Delete(*Temp, false, false, true);
	return false;
}

bool UEIGameDataSubsystem::EnsureOpen(const FString& Root, FString& OutError)
{
	return EnsureOpen(Root, OutError, false);
}

bool UEIGameDataSubsystem::EnsureOpen(const FString& Root, FString& OutError, bool bReload)
{
	if (!bReload && Cache->bOpen && Cache->Root == Root)
	{
		EISaves::SelectCampaign(CampaignId());
		return true;
	}
	// A rejected first-run selection may have opened only part of a game.
	// Never reuse its database, figures or textures for the next folder.
	if (bReload || Cache->Root != Root)
	{
		Cache = MakeShared<FEIGameDataCache>();
		++Generation;
		// PAR-a0d3e0b: every texture cache, the mouth composites and texture sources too. They are keyed by unique ids
		// the engine reuses, so a new figure atlas could find the old data's mouth (before: only five were reset).
		ClearTextureCaches();
	}
	std::string Error;
	const double OpenStart = FPlatformTime::Seconds();
	Cache->bOpen = Cache->Game.open(TCHAR_TO_UTF8(*Root), &Error);
	Cache->Root = Root;
	// LDP-cf62fef: what a campaign switch pays for its game data (a fresh cache decodes everything again).
	UE_LOG(LogTemp, Display, TEXT("EI data open %s: %.0f ms (generation %d) at %.3f s"), *Root,
		(FPlatformTime::Seconds() - OpenStart) * 1000.0, int32(Generation), FPlatformTime::Seconds());
	if (!Cache->bOpen)
	{
		OutError = UTF8_TO_TCHAR(Error.c_str());
	}
	else
	{
		const ei::Bytes Map = Cache->Game.texts ? Cache->Game.texts->read("map.txt") : ei::Bytes();
		Cache->Profile = ei::campaignprofile::detect(ei::daylight::parseCampaign(ei::text::toUtf8(Map, Cache->Game.codePage)));
		EISaves::SelectCampaign(UTF8_TO_TCHAR(std::string(ei::campaignprofile::name(Cache->Profile)).c_str()));
	}
	// The language follows the edition (RemakeText.detect); -EILang= overrides it.
	FString Lang = UTF8_TO_TCHAR(Cache->Game.language.c_str());
	FParse::Value(FCommandLine::Get(), TEXT("EILang="), Lang);
	EIText::SetLanguage(Lang.ToLower());
	// The rules' own remake texts (item title prefixes) through EIText.
	Cache->Game.remakeText = [](const std::string& English)
	{
		return std::string(TCHAR_TO_UTF8(*EIText::T(*FString(UTF8_TO_TCHAR(English.c_str())))));
	};
	if (Cache->bOpen)
	{
		EIWikiCampaign::Remember(CampaignId(), Root);  // GameData.campaign_roots
		EIMods::Mount(CampaignId(), Cache->Game);  // ModStore.mount: the profile's packages over these archives
	}
	return Cache->bOpen;
}

void UEIGameDataSubsystem::ClearTextureCaches()
{
	// The part meshes are keyed by raw material pointers: they go with the materials (CL-204).
	if (Cache) Cache->PartMeshes.clear();
	Meshes.Reset();
	Textures.Reset();
	FigureMaterials.Reset();
	LayeredMaterials.Reset();
	Wounds.Reset();
	Mouths.Reset();
	TextureSources.Reset();
}

bool UEIGameDataSubsystem::IsOpen() const
{
	return Cache && Cache->bOpen;
}

FString UEIGameDataSubsystem::CampaignId() const
{
	const auto Id = Cache ? Cache->Profile : ei::campaignprofile::Id::Original;
	return UTF8_TO_TCHAR(std::string(ei::campaignprofile::name(Id)).c_str());
}

FString UEIGameDataSubsystem::CampaignRoot() const
{
	return Cache && Cache->bOpen ? FPaths::ConvertRelativePathToFull(Cache->Root) : FString();
}

ei::GameData& UEIGameDataSubsystem::Game()
{
	return Cache->Game;
}

bool UEIGameDataSubsystem::CanShareMapData(const FString& Root) const
{
	if (!Cache || !Cache->bOpen || Root.IsEmpty())
	{
		return false;
	}
	const ei::GameData& Open = Cache->Game;
	if (!Open.texts || Open.texts->fallback || Open.texts->entryFilter)
	{
		return false;  // LMP's swap: a map opened the plain campaign files, and still does then
	}
	return FPaths::IsSamePath(FPaths::ConvertRelativePathToFull(UTF8_TO_TCHAR(Open.root.c_str())), FPaths::ConvertRelativePathToFull(Root));
}

uint64 UEIGameDataSubsystem::ActivateArena(const UObject* Owner, const FString& AstralRoot, FString& Error)
{
	if (!Owner || !IsOpen() || !Game().db) { Error = TEXT("Could not read the game archives in res/."); return 0; }
	const auto Base = Cache->ArenaLease.base(Game().db);
	ei::arena::ContentView View(*Base);
	bool bExpansionMounted = false;
	std::unique_ptr<ei::GameData> Candidate;
	std::shared_ptr<ei::Database> ExpansionDatabase = Cache->ArenaAstralDatabase;
	FString CandidateRoot;
	if (!AstralRoot.IsEmpty())
	{
		const FString Root = FPaths::ConvertRelativePathToFull(AstralRoot);
		if (!Cache->ArenaAstral || Cache->ArenaAstralRoot != Root)
		{
			if (Cache->ArenaAstral && Cache->ArenaLease.active()) { Error = TEXT("Finish the current encounter first."); return 0; }
			Candidate = std::make_unique<ei::GameData>();
			std::string Why;
			// The expansion's archives join the encounter; its ai.reg does not replace the campaign's tuning (AUD-8046d1d).
			const ei::play::Tuning Kept = ei::play::tuning();
			const bool bOpened = Candidate->open(TCHAR_TO_UTF8(*Root), &Why);
			ei::play::setTuning(Kept);
			if (!bOpened || !Candidate->figures || !Candidate->textures || !Candidate->redress)
			{
				Error = TEXT("Could not read the game archives in res/."); return 0;
			}
			// Opening a second archive view never changes the active UI language.
			ExpansionDatabase = Candidate->db;
			CandidateRoot = Root;
		}
		if (!ExpansionDatabase || !View.mountExpansion(*ExpansionDatabase))
		{
			Error = TEXT("Could not read the game archives in res/."); return 0;
		}
		bExpansionMounted = true;
	}
	// The copy took every table (one allocation per field) at each run start, Continue and mode-2 folder pick.
	const std::shared_ptr<ei::Database> UsedExpansion = bExpansionMounted ? ExpansionDatabase : nullptr;
	const uint64 Revision = EIMods::MountRevision();
	std::shared_ptr<ei::Database> Merged;
	if (Cache->ArenaMerged && Cache->ArenaMergedBase == Base && Cache->ArenaMergedExpansion == UsedExpansion
		&& Cache->ArenaMergedRevision == Revision)
	{
		Merged = Cache->ArenaMerged;
	}
	else
	{
		Merged = std::make_shared<ei::Database>(View.databaseCopy());
		Cache->ArenaMerged = Merged;
		Cache->ArenaMergedBase = Base;
		Cache->ArenaMergedExpansion = UsedExpansion;
		Cache->ArenaMergedRevision = Revision;
	}
	const uint64 Token = Cache->ArenaLease.activate(Owner, Game().db, Merged);
	if (Candidate)
	{
		Cache->ArenaAstral = std::move(Candidate);
		Cache->ArenaAstralDatabase = ExpansionDatabase;
		Cache->ArenaAstralRoot = CandidateRoot;
	}
	if (Cache->ArenaAstral) Cache->ArenaAstral->db = Merged;
	Error.Reset(); return Token;
}
void UEIGameDataSubsystem::ReleaseArena(const UObject* Owner, uint64 Token)
{
	if (Cache) Cache->ArenaLease.release(Owner, Token, Cache->Game.db);
}
const ei::Database* UEIGameDataSubsystem::ArenaBaseDatabase() const
{
	return Cache ? Cache->ArenaLease.base(Cache->Game.db).get() : nullptr;
}
const ei::Database* UEIGameDataSubsystem::ArenaExpansionDatabase() const
{
	return Cache ? Cache->ArenaAstralDatabase.get() : nullptr;
}
FString UEIGameDataSubsystem::AssetName(const FString& Name)
{
	return Name.Mid(AssetPrefix(Name).Len());
}
FString UEIGameDataSubsystem::AssetPrefix(const FString& Name)
{
	if (Name.StartsWith(ArenaAssetPrefix, ESearchCase::IgnoreCase)) return ArenaAssetPrefix;
	return Name.StartsWith(WikiAssetPrefix, ESearchCase::IgnoreCase) ? WikiAssetPrefix : TEXT("");
}
bool UEIGameDataSubsystem::AssetMissing(const FString& Name) const
{
	return !Cache || (AssetPrefix(Name) == ArenaAssetPrefix && !Cache->ArenaAstral);
}
ei::GameData& UEIGameDataSubsystem::AssetGame(const FString& Name)
{
	const FString Prefix = AssetPrefix(Name);
	if (Prefix.IsEmpty()) return Cache->Game;
	// CL-536: the wiki's other campaign (EIWikiCampaign::Source), read only; the running game's while none is open.
	if (Prefix == WikiAssetPrefix) return const_cast<ei::GameData&>(EIWikiCampaign::Source(*this));
	return Cache->ArenaAstral ? *Cache->ArenaAstral : Cache->MissingArenaAssets;
}
FString UEIGameDataSubsystem::AssetKey(const FString& Name) const
{
	const FString Prefix = AssetPrefix(Name);
	if (Prefix.IsEmpty() || !Cache) return Name.ToLower();
	if (Prefix == WikiAssetPrefix)
		return WikiAssetPrefix + FString(UTF8_TO_TCHAR(EIWikiCampaign::Source(*const_cast<UEIGameDataSubsystem*>(this)).root.c_str())) + TEXT("|") + Name.ToLower();
	return Cache->ArenaAstralRoot + TEXT("|") + Name.ToLower();
}

UMaterialInterface* UEIGameDataSubsystem::LoadBase(const TCHAR* Path)
{
	// Callers ask every frame (each stealthed figure's tick, SetStealth): LoadObject's lookup of a loaded
	// material came to about 5500 calls a second in a 170-unit fight. The game thread keeps what it found.
	static TMap<FName, TWeakObjectPtr<UMaterialInterface>> Found;
	const bool bCache = IsInGameThread();
	const FName Key = bCache ? FName(Path) : NAME_None;
	if (bCache)
	{
		if (const TWeakObjectPtr<UMaterialInterface>* Known = Found.Find(Key); Known && Known->IsValid()) return Known->Get();
	}
	UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (M && bCache) Found.Add(Key, M);
	if (!M)
	{
		UE_LOG(LogEIData, Warning, TEXT("Missing %s; run Scripts/create_assets.py. Using the default material."), Path);
		M = UMaterial::GetDefaultMaterial(MD_Surface);
	}
	return M;
}

const ei::FigModel* UEIGameDataSubsystem::Model(const FString& Template)
{
	if (AssetMissing(Template)) return nullptr;
	const std::string Key = Utf8Lower(AssetKey(Template));
	std::shared_ptr<ei::FigModel>& M = Cache->Models[Key];
	if (!M)
	{
		M = std::make_shared<ei::FigModel>(AssetGame(Template).model(Utf8Lower(AssetName(Template))));
	}
	return M->empty() ? nullptr : M.get();
}

UStaticMesh* UEIGameDataSubsystem::PartMesh(const ei::Fig& Fig, const ei::Vec3& Complexion, UMaterialInterface* Material)
{
	char Key[96];
	std::snprintf(Key, sizeof Key, "%.6g|%.6g|%.6g", Complexion.x, Complexion.y, Complexion.z);
	UStaticMesh*& Mesh = Cache->PartMeshes[{&Fig, std::string(Key)}];
	if (!Mesh)
	{
		ei::FigMesh Built = ei::fig::build(Fig, Complexion, EIRenderLighting::FigureZeroNormal());
		EIUnreal::FMeshInput In;
		In.Positions = &Built.positions;
		In.Normals = &Built.normals;
		In.UV = &Built.uv;
		In.Indices = &Built.indices;
		Mesh = EIUnreal::BuildMesh(this, In, Material);
		if (Mesh)
		{
			Meshes.Add(Mesh);
		}
	}
	return Mesh;
}

UMaterialInstanceDynamic* UEIGameDataSubsystem::FigureMaterial(const FString& Texture, bool bPortraitFace)
{
	const bool bSharp = FigureSharp(bPortraitFace);
	const FString Key = (bPortraitFace ? AssetKey(Texture) + TEXT("|portrait") : AssetKey(Texture)) + FigureSettingsKey(bSharp, false);
	if (TObjectPtr<UMaterialInstanceDynamic>* Found = FigureMaterials.Find(Key))
	{
		return *Found;
	}
	ei::Image Image = AssetGame(Texture).loadImage(TCHAR_TO_UTF8(*AssetName(Texture)));
	const bool bMasked = Image.valid() && Image.hasTransparency();
	const bool bWisp = EIUnreal::FigureIsWisp(AssetName(Texture));
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(LoadBase(bWisp ? EIUnreal::FigureWispPath : bMasked ? EIUnreal::FigureMaskedPath : EIUnreal::FigureOpaquePath), this);
	if (EIRenderLighting::PlansSampledLighting()) M->SetScalarParameterValue(TEXT("TracedSpecular"), ei::gfx::TracedSpecular);
	M->SetScalarParameterValue(TEXT("Sharp"), bSharp ? 1.0f : 0.0f);  // gfx_sharp_units: units only
	if (Image.valid())
	{
		// An oblique hair triangle can sample the pale atlas gutter with the world's anisotropic filter.
		// portrait.gd uses one bilinear level for its interface faces, including expression variants.
		if (bPortraitFace) Image.mips.resize(1);
		if (UTexture2D* T = EIUnreal::MakeTexture(Image, true, false, !bPortraitFace))
		{
			Textures.Add(T);
			FTextureSource& Source = TextureSources.Add(T->GetUniqueID());
			Source.Texture = Texture;
			Source.bAnisotropic = !bPortraitFace;
			M->SetTextureParameterValue(TEXT("Tex"), T);
		}
	}
	else
	{
		M->SetVectorParameterValue(TEXT("Tint"), Texture.IsEmpty() ? FLinearColor(0.55f, 0.5f, 0.45f) : FLinearColor(0.8f, 0.2f, 0.8f));
	}
	FigureMaterials.Add(Key, M);
	return M;
}

UTexture2D* UEIGameDataSubsystem::WoundTexture(const FString& Mask, const uint8* Levels, bool bCharacter)
{
	ei::wounds::Levels Lv{};
	FString Key = AssetKey(Mask) + (bCharacter ? TEXT("|h|") : TEXT("|o|"));
	bool bAny = false;
	for (int32 I = 0; I < 6; ++I)
	{
		Lv[size_t(I)] = Levels[I];
		Key.AppendChar(TCHAR('0' + Levels[I]));
		bAny |= Levels[I] != 0;
	}
	if (!bAny || !Cache)
	{
		return nullptr;
	}
	if (TObjectPtr<UTexture2D>* Found = Wounds.Find(Key))
	{
		return *Found;
	}
	if (Wounds.Num() >= 256)
	{
		Wounds.Reset();  // figures keep their own references through their materials
	}
	UTexture2D* T = EIUnreal::MakeTexture(ei::wounds::composeLayer(AssetGame(Mask), Utf8Lower(AssetName(Mask)), Lv, bCharacter), false, false);
	WoundTextures += T ? 1 : 0;
	Wounds.Add(Key, T);
	return T;
}

void UEIGameDataSubsystem::RefreshLighting()
{
	const float Traced = EIRenderLighting::DrawsSampledLighting() ? ei::gfx::TracedSpecular : 0.0f;
	for (const auto* Cached : {&FigureMaterials, &LayeredMaterials})
	{
		for (const auto& Pair : *Cached)
		{
			if (UMaterialInstanceDynamic* M = Pair.Value)
			{
				M->SetScalarParameterValue(TEXT("TracedSpecular"), Traced);
			}
		}
	}
}

UMaterialInstanceDynamic* UEIGameDataSubsystem::LayeredMaterial(const FString& Mask, const TArray<FString>& Layers,
	const std::vector<std::array<float, 3>>* Surfaces)
{
	// Profiles are part of the key (bone and bronze share the code "br").
	const bool bSharp = FigureSharp(false), bSurfaced = FigureSurfaces(Surfaces != nullptr);
	FString Key = AssetKey(Mask) + TEXT("|") + FString::Join(Layers, TEXT("|")) + FigureSettingsKey(bSharp, bSurfaced);
	if (Surfaces)
	{
		for (const std::array<float, 3>& S : *Surfaces)
		{
			Key += FString::Printf(TEXT("|%.2f,%.2f,%.2f"), S[0], S[1], S[2]);
		}
	}
	if (TObjectPtr<UMaterialInstanceDynamic>* Found = LayeredMaterials.Find(Key))
	{
		return *Found;
	}
	std::vector<std::string> Names;
	bool bNamed = false;
	for (const FString& L : Layers)
	{
		Names.push_back(Utf8Lower(L));
		bNamed |= !L.IsEmpty();
	}
	const ei::Image Image = ComposeGear(AssetGame(Mask), Utf8Lower(AssetName(Mask)), Names);
	const bool bMasked = Image.valid() && Image.hasTransparency();
	const bool bWisp = EIUnreal::FigureIsWisp(AssetName(Mask));
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(LoadBase(bWisp ? EIUnreal::FigureWispPath : bMasked ? EIUnreal::FigureMaskedPath : EIUnreal::FigureOpaquePath), this);
	if (EIRenderLighting::PlansSampledLighting()) M->SetScalarParameterValue(TEXT("TracedSpecular"), ei::gfx::TracedSpecular);
	M->SetScalarParameterValue(TEXT("Sharp"), bSharp ? 1.0f : 0.0f);  // gfx_sharp_units: units only
	// Anisotropic like a plain figure's texture: trilinear left geared heroes soft at a slant, q_aniso never reached
	// them, and their talking mouths followed (2026-11-16).
	UTexture2D* T = Image.valid() ? EIUnreal::MakeTexture(Image, true, false, true, false) : nullptr;
	if (T)
	{
		Textures.Add(T);
		FTextureSource& Source = TextureSources.Add(T->GetUniqueID());
		Source.Mask = Mask;
		Source.Layers = Layers;
		Source.bLayered = true;
		Source.bAnisotropic = true;
		M->SetTextureParameterValue(TEXT("Tex"), T);
	}
	else
	{
		// No layer present: neutral grey, or magenta for named layers that are missing.
		M->SetVectorParameterValue(TEXT("Tint"), bNamed ? FLinearColor(0.8f, 0.2f, 0.8f) : FLinearColor(0.55f, 0.5f, 0.45f));
	}
	// gfx_materials (unit_model.gd _compose_surface): the per-texel highlight,
	// roughness and metalness of skin, cloth, leather and metal layers.
	if (bSurfaced)
	{
		const ei::Image Surface = ei::gear::composeSurface(AssetGame(Mask), Utf8Lower(AssetName(Mask)), Names, *Surfaces);
		if (UTexture2D* S = Surface.valid() ? EIUnreal::MakeTexture(Surface, false, false) : nullptr)
		{
			Textures.Add(S);
			M->SetTextureParameterValue(TEXT("Surface"), S);
			M->SetScalarParameterValue(TEXT("SurfaceOn"), 1.0f);
			++SurfacedMaterials;
		}
	}
	LayeredMaterials.Add(Key, M);
	return M;
}

UMaterialInterface* UEIGameDataSubsystem::WithBackfaceCulling(UMaterialInterface* Material)
{
	UMaterialInstanceDynamic* Layered = Cast<UMaterialInstanceDynamic>(Material);
	if (!Layered || !Layered->IsTwoSided()) return Material;
	const FString Key = FString::Printf(TEXT("|culled|%u"), Layered->GetUniqueID());
	if (const auto* Found = LayeredMaterials.Find(Key)) return *Found;
	const TCHAR* Path = Layered->GetBlendMode() == BLEND_Masked
		? TEXT("/Game/EI/M_EIFigureMaskedCulled.M_EIFigureMaskedCulled")
		: TEXT("/Game/EI/M_EIFigureCulled.M_EIFigureCulled");
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Base) return Material;
	UMaterialInstanceDynamic* OneSided = UMaterialInstanceDynamic::Create(Base, this);
	OneSided->CopyParameterOverrides(Layered);
	LayeredMaterials.Add(Key, OneSided);
	return OneSided;
}

const ei::AnimClip* UEIGameDataSubsystem::Clip(const FString& Template, const FString& Name)
{
	if (AssetMissing(Template)) return nullptr;
	const std::string Key = Utf8Lower(AssetKey(Template)) + "|" + Utf8Lower(Name);
	auto It = Cache->Clips.find(Key);
	if (It == Cache->Clips.end())
	{
		const double LoadStart = FPlatformTime::Seconds();
		const std::string Native = Utf8Lower(AssetName(Template));
		ei::AnimClip C = ei::anim::loadClipIn(AnmArchive(*Cache, Utf8Lower(AssetKey(Template)), AssetGame(Template), Native), Utf8Lower(Name));
		It = Cache->Clips.emplace(Key, C.empty() ? nullptr : std::make_unique<ei::AnimClip>(std::move(C))).first;
		EIFigureSetupTimes().ClipLoadMs += (FPlatformTime::Seconds() - LoadStart) * 1000.0;
		++EIFigureSetupTimes().ClipLoads;
	}
	return It->second.get();
}

const TArray<FString>& UEIGameDataSubsystem::ClipNames(const FString& Template)
{
	static const TArray<FString> None;
	if (AssetMissing(Template)) return None;
	const std::string Key = Utf8Lower(AssetKey(Template));
	auto It = Cache->ClipNames.find(Key);
	if (It == Cache->ClipNames.end())
	{
		const double LoadStart = FPlatformTime::Seconds();
		ON_SCOPE_EXIT
		{
			EIFigureSetupTimes().ClipLoadMs += (FPlatformTime::Seconds() - LoadStart) * 1000.0;
			++EIFigureSetupTimes().ClipLoads;
		};
		TArray<FString> Names;
		const std::string Native = Utf8Lower(AssetName(Template));
		for (const std::string& N : ei::anim::clipNamesIn(AnmArchive(*Cache, Key, AssetGame(Template), Native)))
		{
			Names.Add(UTF8_TO_TCHAR(N.c_str()));
		}
		It = Cache->ClipNames.emplace(Key, MoveTemp(Names)).first;
	}
	return It->second;
}

const TArray<ei::anim::AdbClip>* UEIGameDataSubsystem::AdbClips(const FString& Template)
{
	const std::string Key = Utf8Lower(AssetKey(Template));
	auto It = Cache->Adb.find(Key);
	if (It == Cache->Adb.end())
	{
		const double LoadStart = FPlatformTime::Seconds();
		ON_SCOPE_EXIT
		{
			EIFigureSetupTimes().ClipLoadMs += (FPlatformTime::Seconds() - LoadStart) * 1000.0;
			++EIFigureSetupTimes().ClipLoads;
		};
		TArray<ei::anim::AdbClip> Records;
		if (AssetGame(Template).database)
		{
			for (ei::anim::AdbClip& C : ei::anim::parseAdb(AssetGame(Template).database->read(Utf8Lower(AssetName(Template)) + ".adb")))
			{
				Records.Add(MoveTemp(C));
			}
		}
		It = Cache->Adb.emplace(Key, MoveTemp(Records)).first;
	}
	return &It->second;
}

FString UEIGameDataSubsystem::UnitTitle(const FString& Prototype)
{
	if (AssetPrefix(Prototype) == ArenaAssetPrefix)
	{
		const std::string Key = ei::arena::ContentView::expansionTitleKey(TCHAR_TO_UTF8(*Prototype));
		return EIArenaText::T(Key.empty() ? std::string("Creature") : Key);
	}
	return IsOpen() ? FString(UTF8_TO_TCHAR(Game().unitTitle(TCHAR_TO_UTF8(*Prototype)).c_str())) : FString();
}

UEIGameDataSubsystem::FClipTables UEIGameDataSubsystem::ClipTables(const FString& Template)
{
	FClipTables Out;
	const TArray<ei::anim::AdbClip>* Records = AdbClips(Template);
	if (!Records) return Out;
	const TArray<FString>& Names = ClipNames(Template);
	const std::string Key = Utf8Lower(AssetKey(Template));
	auto Rows = Cache->AdbRows.find(Key);
	if (Rows == Cache->AdbRows.end())
	{
		Rows = Cache->AdbRows.emplace(Key, std::vector<ei::anim::AdbClip>(Records->GetData(), Records->GetData() + Records->Num())).first;
	}
	auto Set = Cache->ClipSet.find(Key);
	if (Set == Cache->ClipSet.end())
	{
		// FString's Contains ignored case: the set holds lower-case names and is asked in lower case.
		std::unordered_set<std::string> Lower;
		for (const FString& N : Names) Lower.insert(ei::lower(std::string(TCHAR_TO_UTF8(*N))));
		Set = Cache->ClipSet.emplace(Key, MoveTemp(Lower)).first;
	}
	Out.Adb = &Rows->second;
	Out.Names = &Set->second;
	return Out;
}

FString UEIGameDataSubsystem::PickClip(const FString& Template, const FString& Action, int32 State, int32 WeaponBit, int32 PoseMod)
{
	const FClipTables Tables = ClipTables(Template);
	if (!Tables.Adb)
	{
		return FString();
	}
	const uint32 Code = ei::anim::adbCode(Utf8Lower(Action), uint32(State), uint32(WeaponBit), uint32(PoseMod));
	const std::string Name = ei::anim::adbPickAction(*Tables.Adb, Code,
		[Tables](const std::string& N) { return Tables.Names->count(ei::lower(N)) != 0; },
		[] { return EITestRolls::Roll(EITestRolls::EPurpose::Clip, nullptr, [] { return uint32(FMath::Rand()); }); });
	return UTF8_TO_TCHAR(Name.c_str());
}

FString UEIGameDataSubsystem::SpecialClip(const FString& Template, uint32 Modifier)
{
	const FClipTables Tables = ClipTables(Template);
	if (!Tables.Adb) return FString();
	return UTF8_TO_TCHAR(ei::anim::adbSpecial(*Tables.Adb, Modifier, [Tables](const std::string& N) { return Tables.Names->count(ei::lower(N)) != 0; }).c_str());
}

FString UEIGameDataSubsystem::PickClipCode(const FString& Template, uint32 Code)
{
	const FClipTables Tables = Code != 0 ? ClipTables(Template) : FClipTables();
	if (!Tables.Adb)
	{
		return FString();
	}
	const std::string Name = ei::anim::adbPick(*Tables.Adb, Code, true, false,
		[Tables](const std::string& N) { return Tables.Names->count(ei::lower(N)) != 0; },
		[] { return EITestRolls::Roll(EITestRolls::EPurpose::Clip, nullptr, [] { return uint32(FMath::Rand()); }); });
	return UTF8_TO_TCHAR(Name.c_str());
}

bool UEIGameDataSubsystem::HasNeutral(const FString& Template)
{
	const FClipTables Tables = ClipTables(Template);
	return Tables.Adb && ei::anim::hasNeutral(*Tables.Adb);
}

FEIUnitStats UEIGameDataSubsystem::UnitStats(const FString& Prototype, bool bHero, const TArray<FString>* MapWeapons,
	const TArray<FString>* HeroArmors, const TArray<FString>* HeroWeapons, const ei::play::Training* Training,
	const TArray<int32>* ImportStats)
{
	FEIUnitStats Out;
	// CL-536: a wiki/ prototype is read in the campaign the wiki browses; its figure keeps the prefix.
	const bool bWiki = AssetPrefix(Prototype) == WikiAssetPrefix;
	ei::GameData& Stats = bWiki ? AssetGame(Prototype) : Game();
	if (!IsOpen() || !Stats.db)
	{
		return Out;
	}
	const std::string Name = TCHAR_TO_UTF8(*(bWiki ? AssetName(Prototype) : Prototype));
	auto Utf8 = [](const TArray<FString>* In) {
		std::vector<std::string> V;
		for (const FString& X : *In)
		{
			V.push_back(TCHAR_TO_UTF8(*X));
		}
		return V;
	};
	const std::vector<std::string> Armors = HeroArmors ? Utf8(HeroArmors) : std::vector<std::string>();
	const std::vector<std::string> Weapons = HeroWeapons ? Utf8(HeroWeapons) : std::vector<std::string>();
	const std::vector<int32_t> Imported = ImportStats ? std::vector<int32_t>(ImportStats->GetData(), ImportStats->GetData() + ImportStats->Num())
		: std::vector<int32_t>();
	ei::play::UnitStats S = bHero ? ei::play::heroStats(*Stats.db, Name, HeroArmors ? &Armors : nullptr, HeroWeapons ? &Weapons : nullptr, Training)
		: ei::play::unitStats(*Stats.db, Name, ImportStats ? &Imported : nullptr);
	if (!bHero && MapWeapons)
	{
		const std::vector<std::string> Held = Utf8(MapWeapons);
		ei::play::heldWeapon(*Stats.db, S, &Held);
	}
	Out.bFound = S.found;
	Out.Race = UTF8_TO_TCHAR(S.race.c_str());
	Out.Figure = AssetPrefix(Prototype) + UTF8_TO_TCHAR(S.figure.c_str());
	Out.bCharacter = S.character;
	Out.RaceType = S.raceType;
	Out.BloodType = S.bloodType;
	Out.FootprintType = S.footprintType;
	Out.LegSegment = S.legSegment;
	Out.Detonation = S.detonation;
	Out.VoiceDir = UTF8_TO_TCHAR(S.voiceDir.c_str());
	for (const std::string& Step : S.stepsPath)
	{
		Out.StepsPath.Add(UTF8_TO_TCHAR(Step.c_str()));
	}
	Out.IdleSoundP = S.idleSoundP;
	Out.AttackSoundP = S.attackSoundP;
	Out.HeldWeaponType = S.heldWeaponType;
	Out.WeaponTypeId = S.weaponTypeId;
	Out.RealWeaponType = S.realWeaponType;
	Out.SkinType = UTF8_TO_TCHAR(S.skinType.c_str());
	Out.bFirstStepRight = S.firstStepRight;
	Out.Complexion = FVector(S.complexion.x, S.complexion.y, S.complexion.z);
	Out.MaxHP = S.hp;
	Out.MaxMana = S.mana;
	const bool bRecord = bHero && S.found;
	// BuildFromPrototype 0x5136d0: a prototype with an npcs row takes the row's attributes, any other HP / 3, mana / 3
	// and 25 (CL-650: before, only the row's dexterity reached a map unit).
	Out.bNpcRow = S.npcRow;
	Out.Str = bRecord ? S.str : S.npcRow ? S.npcStr : S.hp / 3.0f;
	// BuildFromPrototype (rebuild objects/map_object_manager.cpp:374-389): a prototype with an npcs row takes its
	// attributes, any other its mana / 3 (PAR-7eafe02: a keyed map unit's rate reads this dexterity).
	Out.Dex = bRecord ? S.dex : S.npcRow ? S.npcDex : S.mana / 3.0f;
	Out.Intel = bRecord ? S.intel : S.npcRow ? S.npcIntel : 25.0f;
	Out.KillExperience = S.killExperience;
	Out.BaseLevel = S.baseLevel;
	Out.Altitude = S.altitude;
	Out.HeadHeight = S.headHeight;
	Out.InfoScale = S.infoScale;
	Out.TotalExperience = S.totalExperience;
	Out.ToHit = S.toHit;
	Out.Parry = S.parry;
	Out.HitFraction = S.hitFraction;
	Out.ParryFraction = S.parryFraction;
	Out.DamageMin = S.damageMin;
	Out.DamageMax = S.damageMax;
	Out.HitRandom = S.hitRandom;
	Out.Actions = S.actions;
	Out.TuningActions = S.tuningActions;
	Out.bArmed = S.armed;
	Out.WeaponActions = S.weaponActions;
	Out.ProtoWeaponWeight = S.protoWeaponWeight;
	Out.HeldWeaponWeight = S.heldWeaponWeight;
	Out.Weapon = UTF8_TO_TCHAR(S.weapon.c_str());
	for (const std::string& W : S.wears)
	{
		Out.Wears.Add(UTF8_TO_TCHAR(W.c_str()));
	}
	Out.WalkSpeed = S.walk * 100.0f;
	Out.RunSpeed = S.run * 100.0f;
	Out.Sight = S.sight * 100.0f;
	Out.NightSight = S.nightSight;
	Out.LifeSense = S.lifeSense;
	Out.LifeDetect = S.lifeDetect;
	Out.Hearing = S.hearing;
	Out.HearingDetect = S.hearingDetect;
	Out.SightDetect = S.sightDetect;
	Out.Peripheral = S.peripheral * 100.0f;
	Out.bHasSpells = S.hasSpells;
	for (const std::string& Spell : S.spells)
	{
		Out.ProtoSpells.Add(UTF8_TO_TCHAR(Spell.c_str()));
	}
	Out.AnimSpeed = S.animSpeed;
	Out.CastAnimSpeed = S.castAnimSpeed;
	Out.Locomotion = S.locomotion;
	Out.VisionArc = S.visionArc;
	Out.Range = S.range * 100.0f;
	Out.bRanged = S.ranged;
	for (const ei::play::PartSpec& P : S.parts)
	{
		Out.Parts.Add({P.type, int32(P.sever), P.size, P.lethal});
	}
	Out.RaceRun = S.raceRun;
	Out.RaceWalk = S.raceWalk;
	Out.TuningMove = S.tuningMove;
	Out.bStanceSpeeds = S.stanceSpeeds;
	Out.StealValue = ei::play::stealValue(S, bHero);
	Out.UnkeyedStealValue = ei::play::stealValue(S, bHero, false);
	Out.TameSkills = S.tameSkills;
	Out.HealthRegen = S.healthRegen;
	for (const std::string& P : S.perks)
	{
		Out.Perks.Add(UTF8_TO_TCHAR(P.c_str()));
	}
	Out.HealthPerk = S.healthPerk;
	Out.ManaPerk = S.manaPerk;
	Out.BackstabPerk = S.backstabPerk;
	Out.Load = S.load;
	Out.MaxLoad = bHero ? S.maxLoad : 0.0f;
	Out.RegenHpPercent = S.regenHpPercent;
	Out.RegenManaPercent = S.regenManaPercent;
	Out.ManaRegen = S.manaRegen;
	Out.RaceSneak = S.raceSneak;
	Out.RaceCrawl = S.raceCrawl;
	Out.Reach = S.reach * 100.0f;
	Out.Armour.Append(S.armour.data(), 7);
	Out.DamageTypes.Append(S.damageTypes.data(), 7);
	Out.Knowledge.Append(S.knowledge.data(), int32(S.knowledge.size()));
	for (const auto& Group : S.worn)
	{
		FEIWornLayers& W = Out.Worn.AddDefaulted_GetRef();
		for (const auto& Layer : Group)
		{
			W.Layers.Append(Layer.data(), 7);
		}
	}
	return Out;
}

TArray<FString> UEIGameDataSubsystem::RollLoot(const FString& Prototype, const TArray<FString>& QuickItems, const TArray<FString>& QuestItems)
{
	TArray<FString> Out;
	if (!IsOpen() || !Game().db)
	{
		return Out;
	}
	auto Utf8 = [](const TArray<FString>& In) {
		std::vector<std::string> V;
		for (const FString& S : In)
		{
			V.push_back(TCHAR_TO_UTF8(*S));
		}
		return V;
	};
	const ei::play::UnitStats S = ei::play::unitStats(*Game().db, TCHAR_TO_UTF8(*Prototype));
	for (const std::string& Item : ei::play::rollLoot(S, Utf8(QuickItems), Utf8(QuestItems), [] { return FMath::FRand(); }))
	{
		Out.Add(CanonicalItem(UTF8_TO_TCHAR(Item.c_str())));  // AUD-e8c6166: "rune.e1" is the rune piece
	}
	return Out;
}

FString UEIGameDataSubsystem::CanonicalItem(const FString& Id)
{
	if (!IsOpen()) return Id;
	if (Id.StartsWith(TEXT("rune."), ESearchCase::IgnoreCase))
		return UTF8_TO_TCHAR(ei::spells::canonicalRune(*Game().db, TCHAR_TO_UTF8(*Id)).c_str());
	// GH-313: a unique item's raw '[spell {runes}]' (an older save's bag or kit) in the enchanted '|spell{runes}' form.
	if (Id.Contains(TEXT("[")))
		return UTF8_TO_TCHAR(ei::play::canonicalEquipment(*Game().db, TCHAR_TO_UTF8(*Id)).c_str());
	return Id;
}

void UEIGameDataSubsystem::CanonicalBag(const UObject* WorldContext, TMap<FString, int32>& Bag)
{
	UEIGameDataSubsystem* Data = Get(WorldContext);
	if (!Data || !Data->IsOpen()) return;
	TMap<FString, int32> Fixed;
	bool bChanged = false;
	for (const TPair<FString, int32>& Item : Bag)
	{
		const FString Id = Data->CanonicalItem(Item.Key);
		bChanged |= Id != Item.Key;
		Fixed.FindOrAdd(Id) += Item.Value;
	}
	if (bChanged) Bag = MoveTemp(Fixed);
}

FString UEIGameDataSubsystem::ItemLogText(const FString& Id, int32 Count)
{
	return IsOpen() ? FString(UTF8_TO_TCHAR(ei::play::itemLogText(Game(), TCHAR_TO_UTF8(*Id), Count).c_str())) : Id;
}

FString UEIGameDataSubsystem::TipText(const FString& Key)
{
	return IsOpen() ? FString(UTF8_TO_TCHAR(Game().text(TCHAR_TO_UTF8(*Key)).c_str())).TrimStartAndEnd() : FString();
}

FString UEIGameDataSubsystem::TextLine(const FString& Key)
{
	if (!IsOpen())
	{
		return FString();
	}
	const ei::GameData& G = Game();
	// Only the game thread, and only this data's own texts (a view's borrowed texts and filter are not kept).
	const bool bKeep = IsInGameThread() && G.texts;
	if (bKeep)
	{
		const uint64 Revision = EIMods::MountRevision();
		if (Cache->LinesTexts != G.texts || Cache->LinesRevision != Revision || Cache->LinesLanguage != G.language
			|| Cache->LinesCodePage != int32(G.codePage) || Cache->bLinesAstral != G.officialAstral)
		{
			Cache->Lines.Reset();
			Cache->LinesTexts = G.texts;
			Cache->LinesRevision = Revision;
			Cache->LinesLanguage = G.language;
			Cache->LinesCodePage = int32(G.codePage);
			Cache->bLinesAstral = G.officialAstral;
		}
		if (const FString* Found = Cache->Lines.Find(Key)) return *Found;
	}
	++TextLineReads;
	FString T = UTF8_TO_TCHAR(G.text(TCHAR_TO_UTF8(*Key)).c_str());
	int32 Nl;
	if (T.FindChar(TEXT('\n'), Nl))
	{
		T.LeftInline(Nl);
	}
	T.TrimStartAndEndInline();
	if (bKeep) Cache->Lines.Add(Key, T);
	return T;
}

const FString* UEIGameDataSubsystem::VillagePersona(int64 ScriptId)
{
	if (ScriptId <= 0 || !IsOpen() || !Game().texts) return nullptr;
	if (!Cache->VillagePersonas.IsSet())
	{
		auto& Personas = Cache->VillagePersonas.Emplace();
		for (const std::string& Key : Game().texts->namesWithSuffix(""))
		{
			if (Key.rfind("pers ", 0) != 0) continue;
			FString Title = TextLine(EIUnreal::Wide(Key));
			if (!Title.IsEmpty() && !Title.StartsWith(TEXT("pers ")))
				Personas.Add(ei::script::nameId(Key.substr(5)), MoveTemp(Title));
		}
	}
	return Cache->VillagePersonas->Find(ScriptId);
}

int32 UEIGameDataSubsystem::AdbHitFrame(const FString& Template, const FString& ClipName)
{
	const std::string Name = Utf8Lower(ClipName);
	for (const ei::anim::AdbClip& C : *AdbClips(Template))
	{
		if (C.name == Name)
		{
			return C.hitFrame;
		}
	}
	return -1;
}

const ei::anim::AdbClip* UEIGameDataSubsystem::AdbRecord(const FString& Template, const FString& ClipName)
{
	const std::string Name = Utf8Lower(ClipName);
	for (const ei::anim::AdbClip& C : *AdbClips(Template))
	{
		if (C.name == Name)
		{
			return &C;
		}
	}
	return nullptr;
}

float UEIGameDataSubsystem::AdbSpeed(const FString& Template, const FString& ClipName)
{
	const std::string Name = Utf8Lower(ClipName);
	for (const ei::anim::AdbClip& C : *AdbClips(Template))
	{
		if (C.name == Name)
		{
			return C.speed;
		}
	}
	return 0.0f;
}

UTexture2D* UEIGameDataSubsystem::MouthTexture(UTexture2D* Base, const FString& Mask, const ei::talk::MouthSpec& Spec, bool bDetailedHead, bool bOpen)
{
	const FTextureSource* Source = Base && Spec.valid() && Cache ? TextureSources.Find(Base->GetUniqueID()) : nullptr;
	if (!Source)
	{
		return nullptr;
	}
	const FString Key = FString::Printf(TEXT("%u|%s|%s|%d%d"), Base->GetUniqueID(), *AssetKey(Mask), UTF8_TO_TCHAR(Spec.name.c_str()), bDetailedHead ? 1 : 0, bOpen ? 1 : 0);
	if (TObjectPtr<UTexture2D>* Found = Mouths.Find(Key))
	{
		return *Found;
	}
	if (Mouths.Num() >= 128)
	{
		Mouths.Reset();  // the figures' materials keep the ones they show
	}
	// DialogueMouth.prepare: <mask>mouth[_skin].mmp from the redress archive, else the textures.
	const ei::GameData& Game = AssetGame(Mask);
	const std::string Name = Spec.name + ".mmp";
	ei::Bytes Bytes;
	if (Game.redress) Bytes = Game.redress->read(Name);
	if (Bytes.empty() && Game.textures) Bytes = Game.textures->read(Name);
	const ei::Image MouthImage = Bytes.empty() ? ei::Image() : ei::mmp::decode(Bytes);
	ei::Image BaseImage;
	bool bHasAuthoredLevel = false;
	if (MouthImage.valid())
	{
		if (Source->bLayered)
		{
			std::vector<std::string> Names;
			for (const FString& L : Source->Layers) Names.push_back(Utf8Lower(L));
			BaseImage = ComposeGear(AssetGame(Source->Mask), Utf8Lower(AssetName(Source->Mask)), Names, &bHasAuthoredLevel);
		}
		else
		{
			BaseImage = AssetGame(Source->Texture).loadImage(TCHAR_TO_UTF8(*AssetName(Source->Texture)));
			if (EIArtUpscale::Enabled())
			{
				ei::Image Prepared = EIArtUpscale::Resolve(BaseImage, true, EIArtUpscale::TextureLimit());
				if (Prepared.valid())
				{
					ei::surface::authoredMips2x(Prepared, MoveTemp(BaseImage));
					BaseImage = MoveTemp(Prepared);
					bHasAuthoredLevel = true;
				}
			}
		}
	}
	const ei::Image Composite = ei::talk::composeMouth(BaseImage, MouthImage, Spec, bDetailedHead, bOpen, bHasAuthoredLevel);
	UTexture2D* T = Composite.valid() ? EIUnreal::MakeTexture(Composite, true, false, Source->bAnisotropic, false) : nullptr;
	MouthTextures += T ? 1 : 0;
	Mouths.Add(Key, T);
	return T;
}

const ei::anim::Morphs* UEIGameDataSubsystem::Morphs(const FString& Template)
{
	if (AssetMissing(Template)) return nullptr;
	const std::string Key = Utf8Lower(AssetKey(Template));
	auto It = Cache->Morphs.find(Key);
	if (It == Cache->Morphs.end())
	{
		const std::string Native = Utf8Lower(AssetName(Template));
		It = Cache->Morphs.emplace(Key, std::make_unique<ei::anim::Morphs>(ei::anim::loadMorphsIn(AnmArchive(*Cache, Utf8Lower(AssetKey(Template)), AssetGame(Template), Native)))).first;
	}
	return It->second->empty() ? nullptr : It->second.get();
}
