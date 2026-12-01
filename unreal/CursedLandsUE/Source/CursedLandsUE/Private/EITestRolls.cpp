#include "EITestRolls.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace EITestRolls
{
bool bActive = false;
bool bTickFrames = true;
bool bSharedArrowStart = true;
int32 CurrentTick = 0;

namespace
{
TArray<TSharedPtr<FJsonValue>> Draws;
const TCHAR* const Names[int32(EPurpose::Count)] = {TEXT("hit"), TEXT("damage"), TEXT("part"), TEXT("part_near"), TEXT("flinch"), TEXT("chatter"), TEXT("notice"),
	TEXT("rest"), TEXT("glance_count"), TEXT("glance_angle"), TEXT("glance_time"), TEXT("clip"), TEXT("flee"), TEXT("spot"), TEXT("suspicion")};

TSharedPtr<FJsonObject> Table;
TMap<TWeakObjectPtr<const AActor>, FString> Roles;
TMap<FString, int32> Counts;

const TArray<TSharedPtr<FJsonValue>>* Sequence(const FString& Role, const TCHAR* Purpose)
{
	const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
	for (const FString& Owner : {Role, FString(TEXT("default"))})
	{
		const TSharedPtr<FJsonObject>* Rows = nullptr;
		if (Table.IsValid() && Table->TryGetObjectField(Owner, Rows) && (*Rows)->TryGetArrayField(Purpose, Row) && !Row->IsEmpty())
		{
			return Row;
		}
	}
	return nullptr;
}

FString RoleOf(const AActor* Who)
{
	const FString* Role = Roles.Find(Who);
	return Role ? *Role : FString(TEXT("default"));
}
}

void Configure(const TSharedPtr<FJsonObject>& Rolls)
{
	Table = Rolls;
	Roles.Reset();
	Counts.Reset();
	bActive = Rolls.IsValid();
}

void UseFixedStep(float Seconds)
{
	FCoreDelegates::OnSamplingInput.AddLambda([Seconds]
	{
		if (GEngine)
		{
			GEngine->SetMaxFPS(0.0f);
		}
		FApp::SetDeltaTime(double(Seconds));
	});
}

void SetRole(const AActor* Unit, const FString& Role)
{
	Roles.Add(Unit, Role);
}

double Value(EPurpose Purpose, const AActor* Who)
{
	const FString Role = RoleOf(Who);
	const TCHAR* Name = Names[int32(Purpose)];
	int32& Count = Counts.FindOrAdd(Role + TEXT("/") + Name);
	const TArray<TSharedPtr<FJsonValue>>* Row = Sequence(Role, Name);
	const int32 At = Count++;
	const double Drawn = Row ? (*Row)[At % Row->Num()]->AsNumber() : 0.0;
	if (Purpose != EPurpose::Clip && Purpose != EPurpose::Chatter)
	{
		Draws.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(CurrentTick), MakeShared<FJsonValueString>(Name),
			MakeShared<FJsonValueString>(Role), MakeShared<FJsonValueNumber>(Drawn)}));
	}
	return Drawn;
}

void Note(const TCHAR* Name, const FVector& At)
{
	Draws.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(CurrentTick), MakeShared<FJsonValueString>(Name),
		MakeShared<FJsonValueNumber>(At.X / 100.0), MakeShared<FJsonValueNumber>(-At.Y / 100.0), MakeShared<FJsonValueNumber>(At.Z / 100.0)}));
}

TArray<TSharedPtr<FJsonValue>> DrawLog()
{
	return Draws;
}

double ValueByStrike(EPurpose Purpose, const AActor* Who)
{
	const FString Role = RoleOf(Who);
	const int32* Strikes = Counts.Find(Role + TEXT("/hit"));
	const TArray<TSharedPtr<FJsonValue>>* Row = Sequence(Role, Names[int32(Purpose)]);
	const int32 At = FMath::Max((Strikes ? *Strikes : 0) - 1, 0);
	return Row ? (*Row)[At % Row->Num()]->AsNumber() : 0.0;
}
}
