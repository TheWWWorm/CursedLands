#if WITH_DEV_AUTOMATION_TESTS
// AUD-2267e38: the wiki's alternate campaign opened that campaign's original archives only, so its pages showed the
// unpatched database and the original textures while the campaign's own game mounts its profile's packages. Godot's
// WikiSource resolves the alternate profile into the copy without mounting it into the session. EIMods::MountCopy
// does the same for the copy EIWikiCampaign::Select opens. This installs a package patching a monster's health,
// opens a second copy of the campaign's data as Select does, and checks the copy (not this run's mount) takes it.
#include "EIGameData.h"
#include "EIMods.h"
#include "EIFormats.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiCampaignPackagesTest, "CursedLands.Wiki.Campaign.AlternateCopyTakesItsPackages",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIWikiCampaignPackagesTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) {Data = W->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>(); break;}
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const FString Campaign = Data->CampaignId();
	const auto& Monsters = Data->Game().db->table("monster_prototypes");
	if (!TestTrue(TEXT("a monster to patch"), !Monsters.empty())) return false;
	const std::string Record = ei::Database::text(Monsters[0], "name");
	const float LiveHp = ei::Database::number(Monsters[0], "hp");
	const double PatchedHp = double(FMath::RoundToInt(LiveHp)) + 1234.0;

	// A package for this campaign, chosen in its profile (as Mods and rules writes them).
	const FString Key = TEXT("test.wikicopy@1");
	const FString Folder = EIMods::RootFolder() / Key;
	const FString Manifest = FString::Printf(TEXT("{\"api\":1,\"id\":\"test.wikicopy\",\"version\":\"1\",\"title\":\"Wiki copy\",\"campaigns\":[\"%s\"],")
		TEXT("\"patches\":[{\"table\":\"monster_prototypes\",\"record\":\"%s\",\"field\":\"hp\",\"value\":%.0f}]}"),
		*Campaign, UTF8_TO_TCHAR(Record.c_str()), PatchedHp);
	if (!TestTrue(TEXT("the package written"), FFileHelper::SaveStringToFile(Manifest, *(Folder / TEXT("mod.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))) return false;
	const ei::modstore::Settings Before = EIMods::Settings().data();
	const uint64 Revision = EIMods::MountRevision();
	const size_t Mounted = EIMods::Current().order.size();
	ON_SCOPE_EXIT
	{
		EIMods::Settings().commit(Before, uint64(FDateTime::UtcNow().ToUnixTimestamp()));
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		EIMods::Store().rescan();
	};
	EIMods::Store().rescan();
	ei::modstore::Settings Next = Before;
	// Every profile this campaign could use (the default and any named one) chooses the package.
	Next.profiles["default"].packages.push_back(TCHAR_TO_UTF8(*Key));
	for (auto& [Name, Profile] : Next.profiles)
		if (std::find(Profile.packages.begin(), Profile.packages.end(), std::string(TCHAR_TO_UTF8(*Key))) == Profile.packages.end())
			Profile.packages.push_back(TCHAR_TO_UTF8(*Key));
	if (!TestTrue(TEXT("the profile saved"), EIMods::Settings().commit(Next, uint64(FDateTime::UtcNow().ToUnixTimestamp())).key.empty())) return false;

	// The wiki's copy: the same folder opened again, as EIWikiCampaign::Select opens another campaign.
	ei::GameData Copy;
	std::string Why;
	if (!TestTrue(TEXT("the copy opened"), Copy.open(TCHAR_TO_UTF8(*Data->CampaignRoot()), &Why) && Copy.db)) return false;
	TestEqual(TEXT("the copy starts unpatched"), ei::Database::number(*Copy.db->find("monster_prototypes", Record), "hp"), LiveHp);
	// Before: Select never mounted the packages, so this stayed the original value.
	TestTrue(TEXT("the copy takes its profile's packages"), EIMods::MountCopy(Campaign, Copy));
	TestEqual(TEXT("the patched health"), double(ei::Database::number(*Copy.db->find("monster_prototypes", Record), "hp")), PatchedHp);
	// This run's own data and mount are left as they were.
	TestEqual(TEXT("the running game's database untouched"), ei::Database::number(*Data->Game().db->find("monster_prototypes", Record), "hp"), LiveHp);
	TestEqual(TEXT("no new mount revision"), EIMods::MountRevision(), Revision);
	TestEqual(TEXT("this run's packages unchanged"), EIMods::Current().order.size(), Mounted);
	return !HasAnyErrors();
}
#endif
