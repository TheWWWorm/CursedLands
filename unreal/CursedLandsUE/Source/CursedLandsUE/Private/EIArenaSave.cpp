#include "EIArenaSave.h"
#include "EIAtomicFile.h"
#include "EIOptions.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <cmath>

namespace
{
TSharedPtr<FJsonValue> ArenaSaveToJson(const ei::arena::Value& V)
{
	using A = ei::arena::Value;
	if (std::holds_alternative<std::monostate>(V.data)) return MakeShared<FJsonValueNull>();
	if (V.isBool()) return MakeShared<FJsonValueBoolean>(V.boolean());
	if (V.isString()) return MakeShared<FJsonValueString>(UTF8_TO_TCHAR(V.text().c_str()));
	if (V.isNumber()) return MakeShared<FJsonValueNumber>(V.number());
	if (V.isArray())
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (const A& E : V.array()) Rows.Add(ArenaSaveToJson(E));
		return MakeShared<FJsonValueArray>(Rows);
	}
	TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
	for (const auto& E : V.object()) Object->SetField(UTF8_TO_TCHAR(E.first.c_str()), ArenaSaveToJson(E.second));
	return MakeShared<FJsonValueObject>(Object);
}
bool ArenaSaveFromJson(const TSharedPtr<FJsonValue>& V, ei::arena::Value& Out, int32 Depth)
{
	if (!V || Depth > 32) return false;
	using A = ei::arena::Value;
	switch (V->Type)
	{
	case EJson::Null: Out = A(); return true;
	case EJson::Boolean: Out = V->AsBool(); return true;
	case EJson::String: Out = std::string(TCHAR_TO_UTF8(*V->AsString())); return true;
	case EJson::Number:
	{
		const double N = V->AsNumber();
		if (!std::isfinite(N) || FMath::Abs(N) > 9007199254740991.0) return false;
		Out = std::floor(N) == N ? A(int64(N)) : A(N);
		return true;
	}
	case EJson::Array:
	{
		A::Array Rows;
		for (const auto& E : V->AsArray()) { A Row; if (!ArenaSaveFromJson(E, Row, Depth + 1)) return false; Rows.push_back(std::move(Row)); }
		Out = std::move(Rows); return true;
	}
	case EJson::Object:
	{
		A::Object Rows;
		for (const auto& E : V->AsObject()->Values) { A Row; if (!ArenaSaveFromJson(E.Value, Row, Depth + 1)) return false; Rows.emplace(TCHAR_TO_UTF8(*E.Key), std::move(Row)); }
		Out = std::move(Rows); return true;
	}
	default: return false;
	}
}
}
namespace EIArenaSave
{
FString Path(int32 Mode)
{
	const TCHAR* Name = Mode == 0 ? TEXT("arena-expedition.json") : Mode == 2 ? TEXT("arena-autochess-astral.json") : TEXT("arena-autochess.json");
	return FPaths::Combine(FPaths::GetPath(EIOptions::Path()), TEXT("Arena"), Name);
}
bool Exists(int32 Mode) { return IFileManager::Get().FileSize(*Path(Mode)) > 0; }
bool Encode(const ei::arena::Value& Value, FString& Out)
{
	if (!Value.isObject()) return false;
	Out.Reset();
	return FJsonSerializer::Serialize(ArenaSaveToJson(Value)->AsObject().ToSharedRef(), TJsonWriterFactory<>::Create(&Out));
}
bool Decode(const FString& Json, ei::arena::Value& Out)
{
	if (Json.Len() > 4 * 1024 * 1024) return false;
	TSharedPtr<FJsonObject> Object;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object) || !Object) return false;
	ei::arena::Value Candidate;
	if (!ArenaSaveFromJson(MakeShared<FJsonValueObject>(Object), Candidate, 0)) return false;
	Out = std::move(Candidate); return true;
}
namespace
{
// The last run each save file was written with. The Arena saves every five seconds and after every action and board
// finish; an unchanged run skips the flushed write while the file is still the one written (load audit LDP).
struct FArenaSaveWritten
{
	FString Json;
	int64 Size = -1;
	FDateTime When;
};
TMap<FString, FArenaSaveWritten>& ArenaSavesWritten()
{
	static TMap<FString, FArenaSaveWritten> Written;
	return Written;
}
}

bool Write(int32 Mode, const ei::arena::Run& Run, FString& Error)
{
	FString Json;
	if (!Encode(Run.snapshot(), Json)) { Error = TEXT("Could not write saves. Check free storage."); return false; }
	const FString Target = Path(Mode);
	const FArenaSaveWritten* Last = ArenaSavesWritten().Find(Target);
	if (Last && Last->Json == Json && Last->Size == IFileManager::Get().FileSize(*Target)
		&& Last->When == IFileManager::Get().GetTimeStamp(*Target))
	{
		Error.Reset(); return true;
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Target), true);
	if (!EIAtomicFile::WriteString(Target, Json))
	{
		ArenaSavesWritten().Remove(Target);
		Error = TEXT("Could not write saves. Check free storage."); return false;
	}
	FArenaSaveWritten& Now = ArenaSavesWritten().FindOrAdd(Target);
	Now.Json = MoveTemp(Json);
	Now.Size = IFileManager::Get().FileSize(*Target);
	Now.When = IFileManager::Get().GetTimeStamp(*Target);
	Error.Reset(); return true;
}
static bool ReadSnapshot(int32 Mode, ei::arena::Value& Out)
{
	FString Json;
	const FString File = Path(Mode);
	const int64 Size = IFileManager::Get().FileSize(*File);
	return Size > 0 && Size <= 4 * 1024 * 1024 && FFileHelper::LoadFileToString(Json, *File) && Decode(Json, Out);
}
int32 SavedWave(int32 Mode)
{
	ei::arena::Value Value;
	if (!ReadSnapshot(Mode, Value)) return 0;
	const int64 Wave = Value.get("wave").integer();
	return Wave > 0 && Wave <= MAX_int32 ? int32(Wave) : 0;
}
bool Resumable(int32 Mode)
{
	ei::arena::Value Value;
	return ReadSnapshot(Mode, Value) && ei::arena::resumableSnapshot(Value);
}
bool Read(int32 Mode, ei::arena::Run& Run, FString& Error)
{
	ei::arena::Value Value;
	if (!ReadSnapshot(Mode, Value) || !Run.restore(Value))
	{
		Error = TEXT("The saved run is damaged or incompatible."); return false;
	}
	Error.Reset(); return true;
}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaSaveCodecTest, "CursedLands.Arena.SaveCodec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIArenaSaveCodecTest::RunTest(const FString& Parameters)
{
	using V = ei::arena::Value;
	V Input = V::Object{{"schema",17},{"flag",true},{"false",false},{"state","-6298020127690892332"},{"point",V::Array{22.5,32}},{"text","Снежная арена / Schnee"}};
	FString Json; V Output;
	TestTrue(TEXT("JSON keeps booleans, fractional points, signed RNG strings and Unicode"), EIArenaSave::Encode(Input, Json) && EIArenaSave::Decode(Json, Output) && Output == Input);
	V Before = Output;
	TestFalse(TEXT("unsafe numeric precision rejected"), EIArenaSave::Decode(TEXT("{\"seed\":9007199254740992}"), Output));
	TestTrue(TEXT("failed parse preserves prior value"), Output == Before);
	TestFalse(TEXT("array is not an arena save"), EIArenaSave::Decode(TEXT("[]"), Output));
	TestTrue(TEXT("separate Expedition/Autochess/LiA profile files"), EIArenaSave::Path(0) != EIArenaSave::Path(1) && EIArenaSave::Path(1) != EIArenaSave::Path(2));
	return true;
}
#endif
