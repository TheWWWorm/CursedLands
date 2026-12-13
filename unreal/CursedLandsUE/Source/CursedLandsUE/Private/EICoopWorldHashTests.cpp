#if WITH_DEV_AUTOMATION_TESTS
// AUD-2d4a716: the co-op and online Arena content fingerprint hashed zone1 and the raw database, so the English and
// Russian editions (the same maps, a localized database) were refused, and a change to a later map was not seen.
// It is now Godot's NetStatus.world_hash (net_status.gd _hash_maps): every map, by lower-case name.
#include "EICoopInternal.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopWorldHashTest, "CursedLands.Coop.WorldHashCoversEveryMap",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopWorldHashTest::RunTest(const FString& Parameters)
{
    // A folder of two maps and a file that is not one; the expected digests come from Python's hashlib over the
    // same bytes, in Godot's order (lower-case name, then contents).
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Tests"), FGuid::NewGuid().ToString(), TEXT("maps"));
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Dir), false, true); };
    TestTrue(TEXT("first map"), FFileHelper::SaveStringToFile(TEXT("first"), *FPaths::Combine(Dir, TEXT("Zone1.MPR"))));
    TestTrue(TEXT("second map"), FFileHelper::SaveStringToFile(TEXT("second"), *FPaths::Combine(Dir, TEXT("zone2.mob"))));
    TestTrue(TEXT("not a map"), FFileHelper::SaveStringToFile(TEXT("ignored"), *FPaths::Combine(Dir, TEXT("readme.txt"))));
    TestEqual(TEXT("Godot's digest of the two maps"), EICoopBridge::MapsHash(Dir), FString(TEXT("4d0a79439cf5ff85c2c07bcc4e2dfbd9")));
    TestTrue(TEXT("a later map"), FFileHelper::SaveStringToFile(TEXT("second, changed"), *FPaths::Combine(Dir, TEXT("zone2.mob"))));
    TestEqual(TEXT("a change to a later map changes it (before: only zone1 counted)"), EICoopBridge::MapsHash(Dir),
        FString(TEXT("18ac7c868ca82ef086997593386a8f89")));
    // LDP-8dcff96: the digest is kept while name, size and write time are unchanged (before: every file was read and hashed again).
    const FString Later = FPaths::Combine(Dir, TEXT("zone2.mob"));
    const FString Kept = EICoopBridge::MapsHash(Dir);
    const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*Later);
    TestTrue(TEXT("the same bytes' length, other content"), FFileHelper::SaveStringToFile(TEXT("second, CHANGED"), *Later));
    TestTrue(TEXT("its write time put back"), IFileManager::Get().SetTimeStamp(*Later, Stamp));
    TestEqual(TEXT("an unchanged name, size and time answers from the kept digest"), EICoopBridge::MapsHash(Dir), Kept);
    TestTrue(TEXT("a later write time"), IFileManager::Get().SetTimeStamp(*Later, Stamp + FTimespan::FromSeconds(5)));
    TestNotEqual(TEXT("is seen and hashed again"), EICoopBridge::MapsHash(Dir), Kept);
    TestEqual(TEXT("no maps, no digest"), EICoopBridge::MapsHash(FPaths::Combine(Dir, TEXT("none"))), FString());

    // The stock data: the English, Russian and German editions here all give Godot's 856c25... over 137 maps.
    UEIGameDataSubsystem* Data = nullptr;
    UWorld* World = nullptr;
    if (GEngine)
        for (const auto& Context : GEngine->GetWorldContexts())
            if (auto* Candidate = UEIGameDataSubsystem::Get(Context.World()); Candidate && Candidate->IsOpen())
            {
                Data = Candidate;
                World = Context.World();
                break;
            }
    if (!Data || Data->CampaignId() != TEXT("cursed_lands")) return !HasAnyErrors();
    FString Root = UTF8_TO_TCHAR(Data->Game().root.c_str());
    FPaths::NormalizeFilename(Root);
    FString Error;
    const FEICoopManifest Manifest = EICoopBridge::Manifest(World, Error);
    TestTrue(FString::Printf(TEXT("a manifest (%s)"), *Error), Error.IsEmpty());
    TestEqual(TEXT("the manifest's content is the maps' digest"), Manifest.Content, EICoopBridge::MapsHash(FPaths::Combine(Root, TEXT("maps"))));
    AddInfo(FString::Printf(TEXT("stock maps under %s: %s"), *Root, *Manifest.Content));
    if (Root.Contains(TEXT("reference/evil-islands-")))
        TestEqual(TEXT("Godot's world hash of the stock maps"), Manifest.Content, FString(TEXT("856c25128b611bd1e61544b538f9418a")));
    return !HasAnyErrors();
}
#endif
