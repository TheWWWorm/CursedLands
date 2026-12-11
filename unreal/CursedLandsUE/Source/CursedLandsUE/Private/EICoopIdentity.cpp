#include "EICoopInternal.h"
#include "EICoopSessionIdentity.h"
#include "EILmp.h"
#include "EIMods.h"
#include "EIGameData.h"
#include "EIFormats_coop_views.h"
#include "EIFormats.h"
#include "EIFormats_transitions.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeLock.h"
namespace EICoopBridge
{
FString MapsHash(const FString &Dir)
{
    // The joiner builds every zone's ground and objects from its own files, so they must be the host's; texts,
    // speech and the database stay each player's own (the host's rows are sent, CoopDb). A later map counts as
    // much as the first. Kept while every file's name, size and write time are those it had (load audit LDP: the
    // manifest is asked at every co-op controller BeginPlay, world start and Arena hello).
    TArray<FString> Names;
    IFileManager &Files = IFileManager::Get();
    Files.FindFiles(Names, *FPaths::Combine(Dir, TEXT("*")), true, false);
    Names.RemoveAll([](const FString &Name) {
        const FString Ext = FPaths::GetExtension(Name).ToLower();
        return Ext != TEXT("mpr") && Ext != TEXT("mob");
    });
    if (Names.IsEmpty()) return FString();
    Names.Sort([](const FString &A, const FString &B) { return A.ToLower() < B.ToLower(); });
    FString Key = Dir;
    for (const FString &Name : Names)
    {
        const FString Path = FPaths::Combine(Dir, Name);
        Key += FString::Printf(TEXT("|%s:%lld:%lld"), *Name, Files.FileSize(*Path), Files.GetTimeStamp(*Path).GetTicks());
    }
    static FCriticalSection Lock;
    static FString KnownKey, KnownHash;
    {
        FScopeLock Held(&Lock);
        if (Key == KnownKey) return KnownHash;
    }
    FMD5 Md5;
    TArray<uint8> Bytes;
    for (const FString &Name : Names)
    {
        const FTCHARToUTF8 Lower(*Name.ToLower());
        Md5.Update(reinterpret_cast<const uint8 *>(Lower.Get()), Lower.Length());
        Bytes.Reset();
        if (!FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(Dir, Name))) return FString();
        Md5.Update(Bytes.GetData(), Bytes.Num());
    }
    uint8 Digest[16];
    Md5.Final(Digest);
    FString Hash;
    for (uint8 Byte : Digest) Hash += FString::Printf(TEXT("%02x"), Byte);
    FScopeLock Held(&Lock);
    KnownKey = Key;
    KnownHash = Hash;
    return Hash;
}
ei::coop::Manifest Portable(const FEICoopManifest &M)
{
    return {uint32(M.Protocol), TCHAR_TO_UTF8(*M.Campaign), TCHAR_TO_UTF8(*M.Content), TCHAR_TO_UTF8(*M.Rules)};
}
FEICoopManifest Manifest(const UObject *Context, FString &Error)
{
    FEICoopManifest M;
    auto Data = UEIGameDataSubsystem::Get(Context);
    if (!Data || !Data->EnsureOpen(UEIGameDataSubsystem::DefaultRoot(), Error))
        return M;
    if (!EIMods::AllowsMultiplayer(EILmp::Active(Context)))
    {
        Error = TEXT("rules_profile_unsupported");
        return M;
    }
    M.Campaign = Data->CampaignId();
    // Lost in Astral's co-op goes through the Multiplayer screen; it has no zone1.
    const bool bAstral = M.Campaign != TEXT("cursed_lands") && EICoopSessionIdentity::MenuSession();
    if (M.Campaign != TEXT("cursed_lands") && !bAstral)
    {
        Error = TEXT("bounded co-op slice requires base campaign");
        return M;
    }
    // AUD-2d4a716: NetStatus.world_hash, every map of the campaign (before: zone1 and the raw database, which
    // differ between the English and Russian editions while their maps are the same, and missed a later map).
    M.Content = MapsHash(FPaths::Combine(UTF8_TO_TCHAR(Data->Game().root.c_str()), TEXT("maps")));
    if (M.Content.IsEmpty())
    {
        Error = TEXT("missing gameplay fingerprint input maps");
        return M;
    }
    M.Rules = UTF8_TO_TCHAR(ei::coopview::Rules);
    M.Rules += TEXT(";direct-look1;formation-follow1;direct-gait1;group-move1");
    if (FParse::Param(FCommandLine::Get(), TEXT("EICoopMismatch")))
        M.Rules += TEXT("-mismatch");
    // GH-307: the seat's mods. This bridge compares the manifest whole, so its rules name the gameplay part; the
    // native session replaces the rules and matches Mods itself (EICoopSessionIdentity::Match).
    M.Mods = EIMods::CaptureConfig();
    M.Rules += TEXT(";mods=") + EIMods::MultiplayerSignature();
    return M;
}
bool IsLoopback(const FString &Address)
{
    return Address == TEXT("127.0.0.1") || Address.StartsWith(TEXT("127.0.0.1:"));
}
} // namespace EICoopBridge
