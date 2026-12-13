#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIFormats_archives.h"
#include "EIFormats_codec.h"
#include "EIFormats_modstore.h"
#include "EIGameData.h"
#include "EIMods.h"
#include "EIParticles.h"
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMobZeroLengthByteTest, "CursedLands.Formats.MobZeroLengthByteRecord",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIMobZeroLengthByteTest::RunTest(const FString& Parameters)
{
	ei::Bytes D;
	D.reserve(64);                       // capacity past the end, so the one-past read lands in owned memory
	const auto Put = [&D](uint32 V) { for (int32 I = 0; I < 4; ++I) D.push_back(uint8(V >> (8 * I))); };
	Put(0xB001u); Put(16u);              // OBJECT holding one record
	Put(0xB011u); Put(8u);               // OBJ_PLAYER with no body, ending exactly at the end of the buffer
	D.push_back(7);
	D.pop_back();                        // the 7 stays in the vector's storage, just past size()
	const ei::Mob M = ei::Mob::load(D);
	if (!TestEqual(TEXT("the object is read"), int32(M.objects.size()), 1)) return false;
	TestEqual(TEXT("its side is 0 (before: 7, the byte past the buffer)"), int32(M.objects[0].player), 0);
	return !HasAnyErrors();
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIModDuplicatePatchTest, "CursedLands.Mods.DuplicatePatchIsRefusedAtInstall",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIModDuplicatePatchTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { Data = W->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>(); break; }
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const auto& Rows = Data->Game().db->table("monster_prototypes");   // table and field "hp" as the existing mod test uses them
	if (!TestFalse(TEXT("a monster record"), Rows.empty())) return false;
	const FString Record = UTF8_TO_TCHAR(ei::Database::text(Rows.front(), "name").c_str());
	const FString Campaign = Data->CampaignId();

	const auto Install = [&](const FString& Id, const FString& Patches) -> FString
	{
		const FString Key = Id + TEXT("@1");
		const FString Folder = EIMods::RootFolder() / Key;
		const FString Manifest = FString::Printf(TEXT("{\"api\":1,\"id\":\"%s\",\"version\":\"1\",\"title\":\"Dup test\",\"campaigns\":[\"%s\"],\"patches\":[%s]}"),
			*Id, *Campaign, *Patches);
		FFileHelper::SaveStringToFile(Manifest, *(Folder / TEXT("mod.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		return Key;
	};
	const auto Patch = [&](const FString& Name, int32 Value)
	{ return FString::Printf(TEXT("{\"table\":\"monster_prototypes\",\"record\":\"%s\",\"field\":\"hp\",\"value\":%d}"), *Name, Value); };
	const FString KeyGood = Install(TEXT("test.dupgood"), Patch(Record, 100));
	const FString KeyBad = Install(TEXT("test.dupbad"), Patch(Record, 100) + TEXT(",") + Patch(Record.ToLower() == Record ? Record.ToUpper() : Record.ToLower(), 200));   // same record, other letter case
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*(EIMods::RootFolder() / KeyGood), false, true);
		IFileManager::Get().DeleteDirectory(*(EIMods::RootFolder() / KeyBad), false, true);
		EIMods::Store().rescan();
	};
	EIMods::Store().rescan();
	TestEqual(TEXT("control: a manifest with one patch is accepted"), EIMods::Store().catalog().count(TCHAR_TO_UTF8(*KeyGood)), size_t(1));
	TestEqual(TEXT("the manifest naming one field twice is refused (before: accepted, then never enableable)"),
		EIMods::Store().catalog().count(TCHAR_TO_UTF8(*KeyBad)), size_t(0));
	bool bNamed = false;
	for (const ei::modstore::Msg& E : EIMods::Store().errors()) bNamed |= E.english().find("Duplicate database patch") != std::string::npos;
	TestTrue(TEXT("and the refusal names the duplicate"), bNamed);
	return !HasAnyErrors();
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFireballSpeedTest, "CursedLands.Campaign.Spells.FireballFlightUsesSpeed",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIFireballSpeedTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr; UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance())
				if (auto* D = UEIGameDataSubsystem::Get(W); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands") && D->Game().db) { Game = W->GetGameInstance(); Data = D; break; }
	if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
	const ei::spells::Spell P = ei::spells::parse(*Data->Game().db, "fireball");
	if (!TestTrue(TEXT("stock Fireball"), P.proto != nullptr)) return false;
	if (!TestTrue(TEXT("this data's fireball speed differs from its range (else the data cannot show the bug)"), P.speed > 0.0 && !FMath::IsNearlyEqual(P.speed, P.range))) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	World->InitializeActorsForPlay(FURL());
	ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	World->SpawnActor<AEIParticles>();
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	if (!TestNotNull(TEXT("spell system"), Spells)) return false;
	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero"); Row.Name = TEXT("caster");
	const FEIUnitStats Stats = Data->UnitStats(Row.Prototype, true);
	Row.Template = Stats.Figure; Row.Texture = TEXT("default0"); Row.Complexion = Stats.Complexion; Row.Side = 0;
	Row.Location = FVector(0.0, 0.0, 0.0);
	AEIUnit* Caster = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	if (!TestNotNull(TEXT("the caster"), Caster)) return false;
	for (const double Metres : {12.0, 30.0})
	{
		Spells->Apply(Caster, TEXT("fireball"), nullptr, FVector(Metres * 100.0, 0.0, 0.0));
		const int32 BySpeed = FMath::Max(1, int32(FMath::RoundHalfToEven(Metres / P.speed * 15.0)));
		const int32 ByRange = FMath::Max(1, int32(FMath::RoundHalfToEven(Metres / P.range * 15.0)));
		TestNotEqual(TEXT("the two rules differ at this distance"), BySpeed, ByRange);
		TestEqual(*FString::Printf(TEXT("%.0f m: the flight takes distance / speed x 15 ticks (before: / range)"), Metres), Spells->LastAreaTicks, BySpeed);
		if (Spells->FxLastFlightTicks >= 0) TestEqual(TEXT("and the flame and its light fly the same time"), Spells->FxLastFlightTicks, BySpeed);
	}
	return !HasAnyErrors();
}


namespace
{
void P32(ei::Bytes& B, uint32 V) { for (int32 I = 0; I < 4; ++I) B.push_back(uint8(V >> (8 * I))); }
void P64(ei::Bytes& B, uint64 V) { for (int32 I = 0; I < 8; ++I) B.push_back(uint8(V >> (8 * I))); }
void SzNumber(ei::Bytes& B, uint64 V) { if (V < 0x80) { B.push_back(uint8(V)); return; } B.push_back(0xff); P64(B, V); }
// Two files "a" = abc, "b" = def; Copy coder, one folder each; the header declares `Substreams` per folder.
ei::Bytes Build7z(const TArray<uint64>& Substreams)
{
	const std::pair<std::string, std::string> Files[2] = {{"a", "abc"}, {"b", "def"}};
	ei::Bytes Pack, H;
	for (const auto& F : Files) Pack.insert(Pack.end(), F.second.begin(), F.second.end());
	H.push_back(1); H.push_back(4);
	H.push_back(6); SzNumber(H, 0); SzNumber(H, 2);
	H.push_back(9); for (const auto& F : Files) SzNumber(H, F.second.size());
	H.push_back(0);
	H.push_back(7); H.push_back(11); SzNumber(H, 2); H.push_back(0);
	for (int32 I = 0; I < 2; ++I) { H.push_back(1); H.push_back(1); H.push_back(0); }
	H.push_back(12); for (const auto& F : Files) SzNumber(H, F.second.size());
	H.push_back(10); H.push_back(1);
	for (const auto& F : Files) P32(H, ei::codec::crc32(ei::Bytes(F.second.begin(), F.second.end())));
	H.push_back(0);
	H.push_back(8); H.push_back(13);
	for (uint64 C : Substreams) SzNumber(H, C);
	H.push_back(9);
	for (uint64 C : Substreams) for (uint64 K = 0; K + 1 < C; ++K) SzNumber(H, 1);
	H.push_back(0);
	H.push_back(0);
	H.push_back(5); SzNumber(H, 2);
	ei::Bytes Names; Names.push_back(0);
	for (const auto& F : Files) { for (const char C : F.first) { Names.push_back(uint8(C)); Names.push_back(0); } Names.push_back(0); Names.push_back(0); }
	H.push_back(17); SzNumber(H, Names.size()); H.insert(H.end(), Names.begin(), Names.end());
	H.push_back(0); H.push_back(0);
	ei::Bytes Out = {'7', 'z', 0xBC, 0xAF, 0x27, 0x1C, 0, 4}, Start;
	P64(Start, Pack.size()); P64(Start, H.size()); P32(Start, ei::codec::crc32(H));
	P32(Out, ei::codec::crc32(Start));
	Out.insert(Out.end(), Start.begin(), Start.end());
	Out.insert(Out.end(), Pack.begin(), Pack.end());
	Out.insert(Out.end(), H.begin(), H.end());
	return Out;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISevenZipTotalTest, "CursedLands.Formats.SevenZipSubstreamTotalIsCapped",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEISevenZipTotalTest::RunTest(const FString& Parameters)
{
	const FString File = FPaths::AutomationTransientDir() / TEXT("EISevenZipTotal.7z");
	const ei::Bytes Bytes = Build7z({3, 3});
	if (!TestTrue(TEXT("the archive is written"), FFileHelper::SaveArrayToFile(TArray<uint8>(Bytes.data(), int32(Bytes.size())), *File))) return false;
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
	const std::filesystem::path Path = ei::archives::fromUtf8(TCHAR_TO_UTF8(*File));
	ei::archives::SevenZipLimits Limits;
	Limits.files = 5;
	TestEqual(TEXT("two folders of three files together exceed a limit of five (before: each passed alone)"),
		FString(UTF8_TO_TCHAR(ei::archives::sevenZipOpen(Path, Limits).error.c_str())), FString(TEXT("The archive has too many files.")));
	Limits.files = 6;
	TestNotEqual(TEXT("at the sum the counts are read on"),
		FString(UTF8_TO_TCHAR(ei::archives::sevenZipOpen(Path, Limits).error.c_str())), FString(TEXT("The archive has too many files.")));
	return !HasAnyErrors();
}
// AUD-0200b17: the manifest reader decodes a raw string's scalar and refuses overlong forms, surrogates and values past
// U+10FFFF, as the archive path validator does. A valid four-byte emoji is the control.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIModManifestUtf8Test, "CursedLands.Mods.ManifestRefusesInvalidRawUtf8",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIModManifestUtf8Test::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { Data = W->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>(); break; }
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const auto& Rows = Data->Game().db->table("monster_prototypes");
	if (!TestFalse(TEXT("a monster record"), Rows.empty())) return false;
	const FString Record = UTF8_TO_TCHAR(ei::Database::text(Rows.front(), "name").c_str());
	const FString Campaign = Data->CampaignId();

	struct FCase { const TCHAR* Id; TArray<uint8> Title; bool bAccepted; };
	TArray<FCase> Cases;
	Cases.Add({TEXT("test.utf8emoji"), TArray<uint8>({0xF0, 0x9F, 0x98, 0x80}), true});       // U+1F600
	Cases.Add({TEXT("test.utf8overlong"), TArray<uint8>({0xE0, 0x80, 0xAF}), false});          // "/" in three bytes
	Cases.Add({TEXT("test.utf8surrogate"), TArray<uint8>({0xED, 0xA0, 0x80}), false});         // U+D800
	Cases.Add({TEXT("test.utf8toobig"), TArray<uint8>({0xF4, 0x90, 0x80, 0x80}), false});      // U+110000

	TArray<FString> Keys;
	for (const FCase& Case : Cases)
	{
		const FString Key = FString(Case.Id) + TEXT("@1");
		const FString Folder = EIMods::RootFolder() / Key;
		const FString Head = FString::Printf(TEXT("{\"api\":1,\"id\":\"%s\",\"version\":\"1\",\"title\":\"Raw "), Case.Id);
		const FString Tail = FString::Printf(TEXT("\",\"campaigns\":[\"%s\"],\"patches\":[{\"table\":\"monster_prototypes\",\"record\":\"%s\",\"field\":\"hp\",\"value\":100}]}"),
			*Campaign, *Record);
		const FTCHARToUTF8 HeadUtf8(*Head), TailUtf8(*Tail);
		TArray<uint8> File;
		File.Append(reinterpret_cast<const uint8*>(HeadUtf8.Get()), HeadUtf8.Length());
		File.Append(Case.Title);
		File.Append(reinterpret_cast<const uint8*>(TailUtf8.Get()), TailUtf8.Length());
		if (!TestTrue(FString(TEXT("written ")) + Case.Id, FFileHelper::SaveArrayToFile(File, *(Folder / TEXT("mod.json"))))) return false;
		Keys.Add(Key);
	}
	ON_SCOPE_EXIT
	{
		for (const FString& Key : Keys) IFileManager::Get().DeleteDirectory(*(EIMods::RootFolder() / Key), false, true);
		EIMods::Store().rescan();
	};
	EIMods::Store().rescan();
	for (int32 I = 0; I < Cases.Num(); ++I)
		TestEqual(FString(Cases[I].Id) + (Cases[I].bAccepted ? TEXT(": a valid emoji is accepted") : TEXT(": invalid raw UTF-8 is refused (before: accepted)")),
			EIMods::Store().catalog().count(TCHAR_TO_UTF8(*Keys[I])), Cases[I].bAccepted ? size_t(1) : size_t(0));
	return !HasAnyErrors();
}

#endif
