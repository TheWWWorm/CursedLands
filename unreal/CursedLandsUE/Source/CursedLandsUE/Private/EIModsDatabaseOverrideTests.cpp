#if WITH_DEV_AUTOMATION_TESTS
// GH-308: a mod replaces files of database.res (here units.udb, with one monster renamed). The mount builds the
// database again from the replaced file before the field patches, so the mod's own record exists and its patches
// apply to it. Before: database.res was refused as an archive mods cannot touch. The package counts as gameplay.
#include "EIGameData.h"
#include "EIMods.h"
#include "EITestTuningScope.h"
#include "EIFormats.h"
#include "EIFormats_modstore.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include <algorithm>
#include <map>
#include <memory>
#include <string>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIModsDatabaseOverrideTest, "CursedLands.Mods.DatabaseOverrideRebuildsTheDatabase",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIModsDatabaseOverrideTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) {Data = W->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>(); break;}
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen() && Data->Game().db && Data->Game().database)) return false;
	const FString Campaign = Data->CampaignId();

	// units.udb with a monster renamed in place: the same length, one letter changed, so the file stays well formed.
	ei::GameData Copy;
	std::string Why;
	if (!TestTrue(TEXT("a copy opened"), Copy.open(TCHAR_TO_UTF8(*Data->CampaignRoot()), &Why) && Copy.db && Copy.database)) return false;
	ei::Bytes Units = Copy.database->readOriginal("units.udb");
	std::string Record, Renamed;
	size_t At = std::string::npos;
	for (const ei::DbRow& Row : Copy.db->table("monster_prototypes"))
	{
		const std::string Name = ei::Database::text(Row, "name");
		if (Name.size() < 4) continue;
		std::string Other = Name;
		Other.back() = Other.back() == 'Q' ? 'X' : 'Q';
		if (Copy.db->find("monster_prototypes", Other)) continue;
		const auto Hit = std::search(Units.begin(), Units.end(), Name.begin(), Name.end());
		if (Hit == Units.end() || std::search(Hit + 1, Units.end(), Name.begin(), Name.end()) != Units.end()) continue;
		Record = Name; Renamed = Other; At = size_t(Hit - Units.begin());
		break;
	}
	if (!TestTrue(TEXT("a monster named once in units.udb"), At != std::string::npos)) return false;
	Units[At + Record.size() - 1] = uint8(Renamed.back());
	const float Hp = ei::Database::number(*Copy.db->find("monster_prototypes", Record), "hp");
	const double PatchedHp = double(FMath::RoundToInt(Hp)) + 777.0;

	const FString Key = TEXT("test.dbfile@1");
	const FString Folder = EIMods::RootFolder() / Key;
	const FString Manifest = FString::Printf(TEXT("{\"api\":1,\"id\":\"test.dbfile\",\"version\":\"1\",\"title\":\"Database file\",\"campaigns\":[\"%s\"],")
		TEXT("\"overrides\":[{\"archive\":\"database.res\",\"entry\":\"units.udb\",\"file\":\"db/units.udb\"}],")
		TEXT("\"patches\":[{\"table\":\"monster_prototypes\",\"record\":\"%s\",\"field\":\"hp\",\"value\":%.0f}]}"),
		*Campaign, UTF8_TO_TCHAR(Renamed.c_str()), PatchedHp);
	TArray<uint8> File(Units.data(), int32(Units.size()));
	if (!TestTrue(TEXT("the package written"), FFileHelper::SaveStringToFile(Manifest, *(Folder / TEXT("mod.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		&& FFileHelper::SaveArrayToFile(File, *(Folder / TEXT("db/units.udb"))))) return false;
	const ei::modstore::Settings Before = EIMods::Settings().data();
	ON_SCOPE_EXIT
	{
		EIMods::Settings().commit(Before, uint64(FDateTime::UtcNow().ToUnixTimestamp()));
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		EIMods::Store().rescan();
	};
	EIMods::Store().rescan();
	if (!TestEqual(TEXT("the package is accepted"), EIMods::Store().catalog().count(TCHAR_TO_UTF8(*Key)), size_t(1))) return false;
	TestFalse(TEXT("a database file makes it a gameplay package"), ei::modstore::cosmeticOnly(EIMods::Store().catalog(), {TCHAR_TO_UTF8(*Key)}));
	ei::modstore::Settings Next = Before;
	Next.profiles["default"].packages.push_back(TCHAR_TO_UTF8(*Key));
	for (auto& [Name, Profile] : Next.profiles)
		if (std::find(Profile.packages.begin(), Profile.packages.end(), std::string(TCHAR_TO_UTF8(*Key))) == Profile.packages.end())
			Profile.packages.push_back(TCHAR_TO_UTF8(*Key));
	if (!TestTrue(TEXT("the profile saved"), EIMods::Settings().commit(Next, uint64(FDateTime::UtcNow().ToUnixTimestamp())).key.empty())) return false;

	const std::shared_ptr<ei::Database> Old = Copy.db;
	if (!TestTrue(TEXT("the copy mounts the package"), EIMods::MountCopy(Campaign, Copy))) return false;
	TestTrue(TEXT("a new database was built"), Copy.db != Old);
	TestNull(TEXT("the renamed monster's old name is gone"), Copy.db->find("monster_prototypes", Record));
	const ei::DbRow* Mine = Copy.db->find("monster_prototypes", Renamed);
	if (!TestNotNull(TEXT("the mod's monster is in the database"), Mine)) return false;
	TestEqual(TEXT("its patch applied after the rebuild"), double(ei::Database::number(*Mine, "hp")), PatchedHp);
	TestTrue(TEXT("other tables still read"), !Copy.db->table("npcs").empty() && !Copy.db->table("spell_prototypes").empty());
	TestNotNull(TEXT("the running game keeps its own"), Data->Game().db->find("monster_prototypes", Record));
	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIModPickFilterTest, "CursedLands.Mods.PickFilterInBounds",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// PAR-bac511d: the Import dialog's filter copied Len() + 2 characters from a string of Len() + 1 (one past its end).
bool FEIModPickFilterTest::RunTest(const FString& Parameters)
{
	const TArray<TCHAR> F = EIMods::PickFilter(TEXT("Mods"), TEXT("*.zip;*.ei"));
	const FString Whole = TEXT("Mods|*.zip;*.ei|");
	TestEqual(TEXT("the filter has the string's characters and its terminator (before: one more)"), F.Num(), Whole.Len() + 1);
	if (F.Num() != Whole.Len() + 1) return false;
	TestEqual(TEXT("the kind, then NUL"), FString(F.GetData()), FString(TEXT("Mods")));
	TestEqual(TEXT("the patterns, then NUL"), FString(F.GetData() + 5), FString(TEXT("*.zip;*.ei")));
	TestTrue(TEXT("a double NUL ends the list"), F[F.Num() - 2] == 0 && F.Last() == 0);
	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIModPickExtensionsTest, "CursedLands.Mods.PickExtensionsForMacPanel",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// CL-738: on macOS every Browse button and the Lost in Astral ISO import did nothing (the dialogs were Windows-only).
// The NSOpenPanel (EIFilePickerMac.mm) takes each caller's filter as extensions.
bool FEIModPickExtensionsTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("the installer filter"), EIMods::PickExtensions(TEXT("*.exe;*.eipack")), TArray<FString>{TEXT("exe"), TEXT("eipack")});
	TestEqual(TEXT("the disc filter"), EIMods::PickExtensions(TEXT("*.iso")), TArray<FString>{TEXT("iso")});
	TestEqual(TEXT("the mods filter"), EIMods::PickExtensions(TEXT("*.eimod;*.zip")), TArray<FString>{TEXT("eimod"), TEXT("zip")});
	TestEqual(TEXT("spaces, case and repeats"), EIMods::PickExtensions(TEXT(" *.ISO ; *.iso;.Zip")), TArray<FString>{TEXT("iso"), TEXT("zip")});
	TestTrue(TEXT("a wildcard-only filter allows every file"), EIMods::PickExtensions(TEXT("*.*;*")).IsEmpty());
	TestTrue(TEXT("no filter allows every file"), EIMods::PickExtensions(FString()).IsEmpty());
	return !HasAnyErrors();
}

namespace EIModAiTuning
{
// An ai.reg with one float: [RPG] BackstabAdd.
TArray<uint8> Reg(float BackstabAdd)
{
	TArray<uint8> Out;
	const auto Put16 = [&Out](uint32 V) { Out.Add(uint8(V)); Out.Add(uint8(V >> 8)); };
	const auto Put32 = [&Out](uint32 V) { for (int32 K = 0; K < 4; ++K) Out.Add(uint8(V >> (8 * K))); };
	const auto PutText = [&Out](const char* T) { for (; *T; ++T) Out.Add(uint8(*T)); };
	Put32(0x45AB3EFBu);
	Put16(1);               // one section
	Put16(0);
	Put32(12);              // at byte 12
	Put16(1);               // one key
	Put16(3);
	PutText("RPG");
	Put16(0);
	Put32(2 + 2 + 3 + 6);   // the key, from the section's start
	Out.Add(1);             // a float
	Put16(11);
	PutText("BackstabAdd");
	uint32 Bits = 0;
	FMemory::Memcpy(&Bits, &BackstabAdd, sizeof(Bits));
	Put32(Bits);
	return Out;
}
}

// PAR-764bf87: a mounted mod's ai.reg changed the game's ai records but not the tuning the fight reads, which stayed at
// the values of the game's own file. A copy's mount (MountCopy) leaves the running game's tuning.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIModAiTuningTest, "CursedLands.Mods.MountedAiRegReachesThePlayTuning",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIModAiTuningTest::RunTest(const FString& Parameters)
{
	const FEITestTuningScope Restore;  // the tuning is the process's
	const FString Folder = FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserTempDir())
		/ FString::Printf(TEXT("EIModAiTuning-%u"), FPlatformProcess::GetCurrentProcessId()));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Folder, false, true); };
	if (!TestTrue(TEXT("the game's and the mod's ai.reg written"),
		FFileHelper::SaveArrayToFile(EIModAiTuning::Reg(7.0f), *(Folder / TEXT("game/config/ai.reg")))
		&& FFileHelper::SaveArrayToFile(EIModAiTuning::Reg(5.0f), *(Folder / TEXT("mod.reg"))))) return false;
	ei::GameData Game;
	Game.root = TCHAR_TO_UTF8(*(Folder / TEXT("game")));
	const auto Mod = std::make_shared<const std::map<std::string, std::string>>(std::map<std::string, std::string>{
		{"config/ai.reg", std::string(TCHAR_TO_UTF8(*(Folder / TEXT("mod.reg"))))}});
	ei::play::setTuning(ei::play::Tuning());
	const float Shipped = ei::play::tuning().backstabAdd;
	if (!TestTrue(TEXT("the shipped value is neither file's"), Shipped != 5.0f && Shipped != 7.0f)) return false;

	Game.setLooseOverrides(Mod, false);
	TestEqual(TEXT("a copy's ai is the mod's"), float(ei::reg::value(Game.ai, "RPG", "BackstabAdd", 0)), 5.0f);
	TestEqual(TEXT("but a copy leaves the process's tuning"), ei::play::tuning().backstabAdd, Shipped);
	Game.setLooseOverrides(nullptr, false);
	Game.setLooseOverrides(Mod, true);
	TestEqual(TEXT("the running game's mount sets the tuning (before: the shipped value)"), ei::play::tuning().backstabAdd, 5.0f);
	Game.setLooseOverrides(nullptr, true);
	TestEqual(TEXT("unmounted, the game's own file's"), ei::play::tuning().backstabAdd, 7.0f);
	return !HasAnyErrors();
}
#endif
