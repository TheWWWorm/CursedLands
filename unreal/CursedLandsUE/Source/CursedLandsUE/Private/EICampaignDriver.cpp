// The Unreal side of unreal/tools/harness/campaign_run.py; unreal/godot/
// campaign_driver.gd is its Godot counterpart. Both read the same route text and write one
// snapshot per checkpoint: every campaign variable, money, quest items and the party.
// Teleports, the hero's god mode and kills only stand in for walking and combat; story
// flags, conversations, pick-ups (real AI orders), saves, loads and travel (exits, the
// leave box, the travel map, the script's LeaveToZone) use the normal handlers.
#include "EICampaignDriver.h"
#include "Components/CapsuleComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "EIBriefings.h"
#include "EIDaylightSubsystem.h"
#include "EIDialogBox.h"
#include "EIFormats_controls.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EICampaignSubsystem.h"
#include "EICoopSessionSubsystem.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIMovieSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIScriptSubsystem.h"
#include "EISpells.h"
#include "EISaveGame.h"
#include "EISideQuests.h"
#include "EITravelMap.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnrealConvert.h"
#include "EIFormats_talk.h"
#include "EIText.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EIScript.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include <algorithm>
#include <cstring>

bool UEIScriptSubsystem::ObjectPlace(int64 Id, FVector& OutPlace) const
{
	if (const FObject* O = Objects.Find(Id))
	{
		OutPlace = O->Pos;
		return true;
	}
	return false;
}

TArray<AEIUnit*> UEIScriptSubsystem::GlobalUnits(const FString& Name) const
{
	TArray<AEIUnit*> Out;
	if (!Machine.IsValid())
	{
		return Out;
	}
	for (const auto& Global : Machine->globals)
	{
		if (!FString(UTF8_TO_TCHAR(Global.first.c_str())).Equals(Name, ESearchCase::IgnoreCase))
		{
			continue;
		}
		const auto Add = [&](int64 Id)
		{
			if (const TWeakObjectPtr<AEIUnit>* U = ById.Find(Id); U && U->IsValid())
			{
				Out.Add(U->Get());
			}
		};
		if (Global.second.kind == ei::script::Value::Obj)
		{
			Add(Global.second.obj);
		}
		else if (Global.second.kind == ei::script::Value::Group)
		{
			for (const int64_t Id : Global.second.group)
			{
				Add(Id);
			}
		}
	}
	return Out;
}

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
constexpr float LogicTick = 0.055f;
constexpr double OpLimitSeconds = 180.0;

// One route line's progress; reset for each line.
struct FOp
{
	int32 Stage = 0;
	float Waited = 0.0f;
	float Wanted = 0.0f;
	double Began = 0.0;
	double LastKey = 0.0;
	TSet<FString> Done;
	FString Target;
	TWeakObjectPtr<AEIUnit> Unit;
	FVector Goal = FVector::ZeroVector;
	float StartX = 0.0f;
	FString GoExit;
	int32 Failures = 0;
	bool bGoDecided = false, bGoJump = false, bUnlessRuns = false;
	bool bArrived = false;  // a leave's target zone was the current one on some tick
};

struct FDriver
{
	TArray<FString> Route;
	FString Out, Slot;
	int32 At = 0, Checks = 0, Jumps = 0, ExitsUsed = 0, Reached = 0, WorldsSeen = 0, ChunkFrom = 0;
	double Started = 0.0, ChunkSeconds = 0.0;
	TArray<TSharedPtr<FJsonValue>> Snapshots, Problems, Talked;
	TSet<FString> Skip;
	FOp Op;
	TWeakObjectPtr<AEIPlayGameMode> Mode;
	TWeakObjectPtr<UWorld> World;
	FTSTicker::FDelegateHandle Ticker;
	int32 AttachTicks = 0;
	// The route's god mode ("god N"), given to every world the run reaches, as godot/campaign_driver.gd keeps
	// s.state.god_modes[0]: a "god 0" before a scripted trip must hold in its zone (LiA cz3j: Kel's death scene).
	int32 GodWanted = 1;
	// The zones reached since the last leave / go / waitzone finished: a scene zone that plays its briefing and
	// sends the party on during a wait (LiA cz4j -> gz36j) still counts for the next waitzone.
	TArray<FString> ZonesSinceTravel;
	uint64 AttachFrame = 0;
	bool bAwaitWorld = false, bFinished = false, bEnding = false;
	FString ReloadLabel;

	bool OnTick(float Dt);
	bool Ready(AEIPlayGameMode& M) const;
	void Fail(const FString& Text);
	void Next();
	bool Step(AEIPlayGameMode& M, const TArray<FString>& W, float Dt);
	bool Pump(AEIPlayGameMode& M);
	void Finish(int32 Code, bool bChunk);
	void Flush(bool bChunk = false);
	TSharedRef<FJsonObject> Snapshot(AEIPlayGameMode& M, const FString& Label) const;

	AEIUnit* Hero(AEIPlayGameMode& M) const;
	AEIUnit* UnitOf(AEIPlayGameMode& M, const FString& Spec) const;
	void TeleportParty(AEIPlayGameMode& M, float X, float Y, bool bAll);
	static void Teleport(AEIPlayGameMode& M, AEIUnit* U, float X, float Y);
	FString QuestItems(AEIPlayGameMode& M) const;
	float Value(AEIPlayGameMode& M, const FString& Key) const;
	bool QuestItem(AEIPlayGameMode& M, const FString& Item) const;
	bool Wait(float Dt, int32 Ticks);
	bool OpLeave(AEIPlayGameMode& M, const FString& To, const FString& Destination, float Dt);
	bool OpTalk(AEIPlayGameMode& M, const FString& Id, float Dt);
	bool OpTalkAll(AEIPlayGameMode& M, float Dt);
	TArray<FString> Offered(AEIPlayGameMode& M) const;
	AEIUnit* TopicOwner(AEIPlayGameMode& M, const FString& Key) const;
	bool OpGo(AEIPlayGameMode& M, const FString& Zone, float Dt);
	bool OpUse(AEIPlayGameMode& M, int64 Id, float Dt, bool bWalk = false);
	bool OpLoot(AEIPlayGameMode& M, const FString& Spec, float Dt);
	bool OpSteal(AEIPlayGameMode& M, const FString& Spec, float Dt);
	bool OpCheckpoint(AEIPlayGameMode& M, const FString& Label, float Dt);
};

TUniquePtr<FDriver> Driver;

void FDriver::Fail(const FString& Text)
{
	const FString Row = FString::Printf(TEXT("line %d [%s] %s"), At + 1, Route.IsValidIndex(At) ? *Route[At] : TEXT(""), *Text);
	Problems.Add(MakeShared<FJsonValueString>(Row));
	UE_LOG(LogTemp, Warning, TEXT("EICampaign FAIL %s"), *Row);
}

void FDriver::Next()
{
	++At;
	Op = FOp();
	Op.Began = FPlatformTime::Seconds();
}

AEIUnit* FDriver::Hero(AEIPlayGameMode& M) const
{
	for (AEIUnit* U : M.Party)
	{
		if (U && U->MercNumber < 0)
		{
			return U;
		}
	}
	// Lost in Astral's infiltration deliberately hands control to Shaina alone, a
	// mercenary, so the only party unit is the one the route drives (tools/tests/lia_campaign_shaina.gd).
	for (AEIUnit* U : M.Party)
	{
		if (U)
		{
			return U;
		}
	}
	return nullptr;
}

AEIUnit* FDriver::UnitOf(AEIPlayGameMode& M, const FString& Spec) const
{
	UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	if (!S)
	{
		return nullptr;
	}
	const TArray<AEIUnit*> Units = S->ScriptUnits();
	if (Spec.IsNumeric())
	{
		const int64 Id = FCString::Atoi64(*Spec);
		for (AEIUnit* U : Units)
		{
			if (U->ScriptId == Id)
			{
				return U;
			}
		}
		return nullptr;
	}
	if (const TArray<AEIUnit*> Global = S->GlobalUnits(Spec); !Global.IsEmpty())
	{
		// A group: its first living member, else its first.
		for (AEIUnit* U : Global)
		{
			if (U->IsAlive())
			{
				return U;
			}
		}
		return Global[0];
	}
	for (AEIUnit* U : Units)
	{
		if (U->MobName.Equals(Spec, ESearchCase::IgnoreCase))
		{
			return U;
		}
	}
	return nullptr;
}

void FDriver::Teleport(AEIPlayGameMode& M, AEIUnit* U, float X, float Y)
{
	if (!U || !M.Map)
	{
		return;
	}
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
	{
		AI->ScriptStop();
	}
	const FVector Ground(X * 100.0f, -Y * 100.0f, M.Map->HeightAtEI(X, Y) * 100.0f);
	U->SetActorLocation(Ground + FVector(0, 0, U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0f), false, nullptr, ETeleportType::TeleportPhysics);
}

void FDriver::TeleportParty(AEIPlayGameMode& M, float X, float Y, bool bAll)
{
	AEIUnit* H = Hero(M);
	Teleport(M, H, X, Y);
	for (AEIUnit* U : M.Party)
	{
		if (U && U != H && U->IsAlive())
		{
			Teleport(M, U, bAll ? X : X + 1.5f, Y);
		}
	}
}

float FDriver::Value(AEIPlayGameMode& M, const FString& Key) const
{
	const UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	if (!S)
	{
		return 0.0f;
	}
	for (const auto& V : S->VarList())
	{
		if (FString(UTF8_TO_TCHAR(V.first.c_str())).Equals(Key, ESearchCase::IgnoreCase))
		{
			return V.second;
		}
	}
	return 0.0f;
}

bool FDriver::QuestItem(AEIPlayGameMode& M, const FString& Item) const
{
	const AEIPlayGameState* GS = M.GetGameState<AEIPlayGameState>();
	if (GS)
	{
		for (const auto& P : GS->Bag)
		{
			if (P.Key.Equals(Item, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
	}
	// ACC-53f4846: a battle zone holds only its own quest items in the bag; the party's others are stored with it
	// (HeldQuestItems, CL-735) until a zone that takes them. The party still has them, as Godot's one list does.
	{
		const FEIQuestBag* Stored = &M.HeldQuestItems;
		for (const auto& P : Stored->Items)
		{
			if (P.Value > 0 && P.Key.Equals(Item, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
	}
	return false;
}

// The state a player would notice, the same keys as godot/campaign_driver.gd op_dump.
static TSharedRef<FJsonObject> EIGodotImportState(AEIPlayGameMode& M)
{
	auto J = MakeShared<FJsonObject>();
	const auto Strings = [](const TArray<FString>& In)
	{
		TArray<FString> Sorted = In;
		for (FString& S : Sorted) S = S.ToLower();
		Sorted.Sort();
		TArray<TSharedPtr<FJsonValue>> Out;
		for (const FString& S : Sorted) Out.Add(MakeShared<FJsonValueString>(S));
		return Out;
	};
	const UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	J->SetNumberField(TEXT("gtime"), S ? S->GameHours : 0.0);
	J->SetNumberField(TEXT("hour"), S ? S->WorldHour : 0.0);
	J->SetBoolField(TEXT("time_fixed"), S && S->bTimeFixed);
	J->SetNumberField(TEXT("threads_dropped"), S ? S->ThreadsDropped : 0);
	J->SetNumberField(TEXT("threads"), S ? S->ThreadsRestored : 0);
	const AEIPlayGameState* GS = M.GetWorld()->GetGameState<AEIPlayGameState>();
	J->SetNumberField(TEXT("money"), GS ? GS->Money : 0);
	TArray<FString> Bag;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(&M);
	if (GS)
	{
		for (const TPair<FString, int32>& P : GS->Bag)
		{
			if (Data && Data->IsOpen() && Data->Game().db && Data->Game().db->find("quest_items", TCHAR_TO_UTF8(*P.Key))) continue;
			for (int32 I = 0; I < P.Value; ++I) Bag.Add(P.Key);
		}
	}
	J->SetArrayField(TEXT("bag"), Strings(Bag));
	TArray<TSharedPtr<FJsonValue>> PartyRows;
	for (const AEIUnit* U : M.Party)
	{
		if (!U) continue;
		auto R = MakeShared<FJsonObject>();
		const FVector L = U->GetActorLocation();
		R->SetStringField(TEXT("name"), U->DisplayName.ToLower());
		R->SetStringField(TEXT("prototype"), U->Prototype.ToLower());
		R->SetNumberField(TEXT("merc"), U->MercNumber);
		R->SetNumberField(TEXT("x"), L.X / 100.0);
		R->SetNumberField(TEXT("y"), -L.Y / 100.0);
		const FVector F = U->GetActorForwardVector();
		R->SetNumberField(TEXT("fx"), F.X);
		R->SetNumberField(TEXT("fy"), -F.Y);
		R->SetNumberField(TEXT("hp"), U->HP);
		R->SetNumberField(TEXT("max_hp"), U->Stats.MaxHP);
		R->SetNumberField(TEXT("mana"), U->Mana);
		R->SetNumberField(TEXT("max_mana"), U->Stats.MaxMana);
		R->SetNumberField(TEXT("str"), U->Stats.Str);
		R->SetNumberField(TEXT("dex"), U->Stats.Dex);
		R->SetNumberField(TEXT("int"), U->Stats.Intel);
		R->SetNumberField(TEXT("exp"), U->Experience);
		R->SetNumberField(TEXT("exp_total"), U->TotalExperience);
		R->SetBoolField(TEXT("dead"), !U->IsAlive());
		TArray<TSharedPtr<FJsonValue>> Skills;
		for (const int32 V : U->Skills) Skills.Add(MakeShared<FJsonValueNumber>(V));
		R->SetArrayField(TEXT("skills"), Skills);
		R->SetArrayField(TEXT("perks"), Strings(U->TrainedPerks));
		R->SetArrayField(TEXT("spells"), Strings(U->Spells));
		R->SetArrayField(TEXT("armors"), Strings(U->Armors));
		R->SetArrayField(TEXT("weapons"), Strings(U->Weapons));
		R->SetArrayField(TEXT("quick"), Strings(U->QuickItems));
		TArray<TSharedPtr<FJsonValue>> Parts;
		for (const float V : U->ArmorWear) Parts.Add(MakeShared<FJsonValueNumber>(V));
		R->SetArrayField(TEXT("armor_wear"), Parts);
		PartyRows.Add(MakeShared<FJsonValueObject>(R));
	}
	J->SetArrayField(TEXT("party_units"), PartyRows);
	TArray<TSharedPtr<FJsonValue>> UnitRows;
	for (const AEIUnit* U : M.Units)
	{
		if (!U || U->bPlayerUnit || U->ScriptId == 0) continue;
		auto R = MakeShared<FJsonObject>();
		const FVector L = U->GetActorLocation();
		R->SetNumberField(TEXT("id"), double(U->ScriptId));
		R->SetNumberField(TEXT("x"), L.X / 100.0);
		R->SetNumberField(TEXT("y"), -L.Y / 100.0);
		R->SetNumberField(TEXT("hp"), U->IsAlive() ? U->HP : 0.0f);
		R->SetNumberField(TEXT("mana"), U->Mana);
		R->SetBoolField(TEXT("dead"), !U->IsAlive());
		R->SetBoolField(TEXT("hidden"), U->bScriptHidden);
		R->SetNumberField(TEXT("side"), U->Side);
		R->SetNumberField(TEXT("effects"), U->Buffs.size());
		UnitRows.Add(MakeShared<FJsonValueObject>(R));
	}
	J->SetArrayField(TEXT("units"), UnitRows);
	if (const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(&M))
	{
		auto Q = MakeShared<FJsonObject>();
		for (const TPair<FString, FString>& P : Campaign->SideQuests) Q->SetStringField(P.Key.ToLower(), P.Value.ToLower());
		J->SetObjectField(TEXT("side_quests"), Q);
	}
	if (const AEIMapActor* Map = M.Map)
	{
		TArray<TSharedPtr<FJsonValue>> Levers;
		for (const TPair<int64, TObjectPtr<AEILever>>& L : Map->AllLevers())
		{
			if (const AEILever* Lever = L.Value.Get())
			{
				auto R = MakeShared<FJsonObject>();
				R->SetNumberField(TEXT("id"), double(L.Key));
				R->SetNumberField(TEXT("state"), Lever->State());
				R->SetBoolField(TEXT("enabled"), Lever->Rules.enabled);
				Levers.Add(MakeShared<FJsonValueObject>(R));
			}
		}
		J->SetArrayField(TEXT("levers"), Levers);
	}
	return J;
}

TSharedRef<FJsonObject> FDriver::Snapshot(AEIPlayGameMode& M, const FString& Label) const
{
	auto J = MakeShared<FJsonObject>();
	J->SetStringField(TEXT("engine"), TEXT("unreal"));
	J->SetStringField(TEXT("label"), Label);
	J->SetNumberField(TEXT("line"), At + 1);
	J->SetStringField(TEXT("zone"), M.CurrentZone.ToLower());
	const UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	auto Vars = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Dup;
	for (const auto& V : S ? S->VarList() : std::vector<std::pair<std::string, float>>())
	{
		const FString Key = FString(UTF8_TO_TCHAR(V.first.c_str())).ToLower();
		if (Vars->HasField(Key))
		{
			Dup.Add(MakeShared<FJsonValueString>(FString(UTF8_TO_TCHAR(V.first.c_str()))));
		}
		Vars->SetNumberField(Key, V.second);
	}
	J->SetObjectField(TEXT("vars"), Vars);
	J->SetArrayField(TEXT("case_duplicates"), Dup);
	const AEIPlayGameState* GS = M.GetGameState<AEIPlayGameState>();
	J->SetNumberField(TEXT("money"), GS ? GS->Money : 0);
	TArray<FString> Quest;
	int32 Items = 0;
	if (GS)
	{
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(&M);
		for (const auto& P : GS->Bag)
		{
			if (Data && Data->IsOpen() && Data->Game().db && Data->Game().db->find("quest_items", TCHAR_TO_UTF8(*P.Key)))
			{
				Quest.Add(P.Key.ToLower());
			}
			else
			{
				Items += P.Value;
			}
		}
	}
	// The party's stored quest items too (ACC-53f4846: a battle zone's bag holds only its own), as QuestItem.
	{
		const FEIQuestBag* Stored = &M.HeldQuestItems;
		for (const auto& P : Stored->Items)
		{
			if (P.Value > 0) Quest.AddUnique(P.Key.ToLower());
		}
	}
	Quest.Sort();
	TArray<TSharedPtr<FJsonValue>> QuestRows;
	for (const FString& Q : Quest)
	{
		QuestRows.Add(MakeShared<FJsonValueString>(Q));
	}
	J->SetArrayField(TEXT("quest_items"), QuestRows);
	J->SetNumberField(TEXT("items"), Items);
	J->SetStringField(TEXT("party_set"), M.CurrentParty.ToLower());
	TArray<FString> Names;
	float Experience = 0.0f;
	for (const AEIUnit* U : M.Party)
	{
		if (U)
		{
			Names.Add((U->MobName.IsEmpty() ? FString(TEXT("hero")) : U->MobName).ToLower());
		}
	}
	if (const AEIUnit* H = Hero(M))
	{
		Experience = H->TotalExperience;
	}
	Names.Sort();
	TArray<TSharedPtr<FJsonValue>> PartyRows;
	for (const FString& N : Names)
	{
		PartyRows.Add(MakeShared<FJsonValueString>(N));
	}
	J->SetArrayField(TEXT("party"), PartyRows);
	J->SetNumberField(TEXT("experience"), Experience);
	if (S)
	{
		TArray<TSharedPtr<FJsonValue>> Unknown;
		for (const auto& U : S->UnknownCalls())
		{
			Unknown.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s x%d"), *U.Key, U.Value)));
		}
		J->SetArrayField(TEXT("unknown_calls"), Unknown);
		J->SetNumberField(TEXT("threads_dropped"), S->ThreadsDropped);
	}
	return J;
}

void FDriver::Flush(bool bChunk)
{
	auto J = MakeShared<FJsonObject>();
	J->SetStringField(TEXT("engine"), TEXT("unreal"));
	J->SetNumberField(TEXT("checks"), Checks);
	J->SetArrayField(TEXT("problems"), Problems);
	J->SetArrayField(TEXT("snapshots"), Snapshots);
	J->SetNumberField(TEXT("jumps"), Jumps);
	J->SetNumberField(TEXT("exits_used"), ExitsUsed);
	J->SetNumberField(TEXT("lines"), Route.Num());
	J->SetNumberField(TEXT("reached"), At + 1);
	J->SetBoolField(TEXT("chunk_end"), bChunk);
	J->SetNumberField(TEXT("next"), At);
	J->SetBoolField(TEXT("ending"), bEnding);
	J->SetArrayField(TEXT("talked"), Talked);
	J->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Started);
	FString Text;
	FJsonSerializer::Serialize(J, TJsonWriterFactory<>::Create(&Text));
	FFileHelper::SaveStringToFile(Text, *Out, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void FDriver::Finish(int32 Code, bool bChunk)
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	Flush(bChunk);
	FPlatformMisc::RequestExitWithStatus(false, Code);
}

// What a player would dismiss: conversation phrases by Space and Enter, movies by Esc.
bool FDriver::Pump(AEIPlayGameMode& M)
{
	const double Now = FPlatformTime::Seconds();
	if (UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(&M); Movie && Movie->IsPlaying())
	{
		if (Now - Op.LastKey > 0.5)
		{
			Op.LastKey = Now;
			Movie->Skip();
		}
		return true;
	}
	UEIBriefingSubsystem* B = UEIBriefingSubsystem::Get(&M);
	if (B && B->IsActive())
	{
		if (SEIDialogBox* Box = B->Box(); Box && Now - Op.LastKey > 0.12)
		{
			Op.LastKey = Now;
			if (Box->Mode == SEIDialogBox::EMode::Playing || Box->Mode == SEIDialogBox::EMode::Last)
			{
				const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
				Box->OnKeyDown(FGeometry(), Key);
			}
			else if (Box->Mode == SEIDialogBox::EMode::Staging && Now - Op.Began > 20.0)
			{
				B->SkipStaging();
			}
		}
		return true;
	}
	return false;
}

bool FDriver::Ready(AEIPlayGameMode& M) const
{
	const UWorld* W = M.GetWorld();
	const UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	return W && W->HasBegunPlay() && !W->bIsTearingDown && S && S->IsRunning() && M.Map && !M.Party.IsEmpty() && !M.HasPendingTravel();
}

bool FDriver::Wait(float Dt, int32 Ticks)
{
	Op.Waited += Dt;
	return Op.Waited >= float(Ticks) * LogicTick;
}

AEIUnit* FDriver::TopicOwner(AEIPlayGameMode& M, const FString& Key) const
{
	UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	UEIBriefingSubsystem* B = UEIBriefingSubsystem::Get(&M);
	if (S && B)
	{
		for (AEIUnit* U : S->ScriptUnits())
		{
			if (U->IsAlive())
			{
				for (const auto& T : B->Topics(U))
				{
					if (T.Key.Equals(Key, ESearchCase::IgnoreCase))
					{
						return U;
					}
				}
			}
		}
	}
	return nullptr;
}

TArray<FString> FDriver::Offered(AEIPlayGameMode& M) const
{
	TArray<FString> Rows;
	UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	UEIBriefingSubsystem* B = UEIBriefingSubsystem::Get(&M);
	if (!S || !B)
	{
		return Rows;
	}
	const FString ZoneName = M.CurrentZone.ToLower();
	for (const auto& V : S->VarList())
	{
		if (V.second != 1.0f)
		{
			continue;
		}
		const FString Key(UTF8_TO_TCHAR(V.first.c_str()));
		const FString Low = Key.ToLower();
		TArray<FString> Parts;
		Low.ParseIntoArray(Parts, TEXT("."), false);
		if (Parts.Num() != 3 || Parts[0] != TEXT("b") || Skip.Contains(Low))
		{
			continue;
		}
		const FString& Id = Parts[2];
		if (Id.StartsWith(TEXT("constr")) || Id.StartsWith(TEXT("buy_")) || Id.StartsWith(TEXT("n1_")) || Id.StartsWith(TEXT("n10_")))
		{
			continue;
		}
		if (Parts[1] == ZoneName)
		{
			Rows.Add(Key);
			continue;
		}
		// A topic's owner is a unit's map name or its script id (ei::talk::pending).
		if (TopicOwner(M, Key))
		{
			Rows.Add(Key);
		}
	}
	Rows.Sort([](const FString& A, const FString& C) { return A.ToLower() < C.ToLower(); });
	return Rows;
}

// Stage 0 waits out a conversation already showing, 1 opens the partner's list and picks
// the topic (or waits for a zone conversation), 2 waits for the conversation to end.
bool FDriver::OpTalk(AEIPlayGameMode& M, const FString& Id, float Dt)
{
	UEIBriefingSubsystem* B = UEIBriefingSubsystem::Get(&M);
	const float Current = Value(M, Id);
	if (Op.Stage == 0)
	{
		if (Current == 2.0f || Current == 3.0f)
		{
			return true;
		}
		if (B->IsActive())
		{
			return false;
		}
		Op.Waited += Dt;
		if (Current != 1.0f && Op.Waited < 80 * LogicTick)
		{
			return false;
		}
		if (Current != 1.0f)
		{
			Fail(FString::Printf(TEXT("topic %s is %g"), *Id, Current));
			return true;
		}
		Op.Stage = 1;
		Op.Waited = 0.0f;
	}
	FString Owner;
	Id.ToLower().Split(TEXT("."), nullptr, &Owner);
	Owner.Split(TEXT("."), &Owner, nullptr);
	if (Op.Stage == 1)
	{
		if (Owner == M.CurrentZone.ToLower())
		{
			Op.Waited += Dt;
			if (Current != 1.0f)
			{
				return true;
			}
			if (Op.Waited > 40.0f)
			{
				const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(&M);
				Fail(FString::Printf(TEXT("zone conversation did not play (value %g active %d box %d started %d zone started %d completed %d missing %d last %s paused %d movie %d zone %s)"), Current, B->IsActive() ? 1 : 0,
					B->Box() ? int32(B->Box()->Mode) : -1, B->Started, B->ZoneStarted, B->Completed, B->Missing, *B->LastStarted, M.GetWorld()->IsPaused() ? 1 : 0, Movie && Movie->IsPlaying() ? 1 : 0, *M.CurrentZone));
				return true;
			}
			return false;
		}
		AEIUnit* Npc = TopicOwner(M, Id);
		if (!Npc || !Npc->IsAlive())
		{
			Fail(TEXT("no conversation unit ") + Owner);
			return true;
		}
		if (UEIBriefingSubsystem::IsVillage(&M) && !B->CanTalkTo(Npc))
		{
			Op.Waited += Dt;
			if (Op.Waited > 60.0f)
			{
				Fail(TEXT("conversation unit never ready: ") + Owner);
				return true;
			}
			return false;
		}
		const auto Rows = B->Topics(Npc);
		int32 Row = -1;
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			if (Rows[I].Key.Equals(Id, ESearchCase::IgnoreCase))
			{
				Row = I;
			}
		}
		if (Row < 0)
		{
			Fail(FString::Printf(TEXT("topic not listed by %s"), *Owner));
			return true;
		}
		if (!B->Interact(Npc) || !B->Box())
		{
			Fail(TEXT("topic list did not open"));
			return true;
		}
		B->Box()->PickTopic(Row);
		Talked.Add(MakeShared<FJsonValueString>(Id.ToLower()));
		Op.Stage = 2;
		Op.Waited = 0.0f;
		return false;
	}
	if (Op.Stage == 2)
	{
		// Flavour topics are offered again as they close: the end of the conversation is the finish.
		Op.Waited += Dt;
		if (!B->IsActive() && Op.Waited > 0.1f)
		{
			// The writes a closed conversation's handler makes (a quest accepted, a route gate, the
			// next offer) land on a later tick here, where campaign_driver.gd applies them in the
			// closing tick itself. Settle so a talk means the same in both engines.
			Op.Stage = 3;
			Op.Waited = 0.0f;
			return false;
		}
		if (Op.Waited > 60.0f)
		{
			Fail(FString::Printf(TEXT("conversation did not finish (active %d box %d)"), B->IsActive() ? 1 : 0, B->Box() ? int32(B->Box()->Mode) : -1));
			return true;
		}
		return false;
	}
	return Wait(Dt, 4);
}

bool FDriver::OpTalkAll(AEIPlayGameMode& M, float Dt)
{
	if (Op.GoExit.IsEmpty())
	{
		Op.GoExit = M.CurrentZone;  // where this visit began
	}
	// A conversation can send the party on; the next zone is the route's next line.
	if (Op.GoExit != M.CurrentZone)
	{
		return true;
	}
	if (Op.Target.IsEmpty())
	{
		Op.Waited += Dt;
		if (Op.Waited < 12 * LogicTick)
		{
			return false;
		}
		TArray<FString> Rows = Offered(M);
		Rows.RemoveAll([&](const FString& K) { return Op.Done.Contains(K.ToLower()); });
		if (Rows.IsEmpty() || Op.Done.Num() >= 40)
		{
			return true;
		}
		Op.Target = Rows[0];
		Op.Done.Add(Rows[0].ToLower());
		Op.Waited = 0.0f;
		Op.Began = FPlatformTime::Seconds();
	}
	if (!Op.Target.IsEmpty() && OpTalk(M, Op.Target, Dt))
	{
		Op.Target.Empty();
		Op.Stage = 0;
		Op.Waited = 0.0f;
	}
	return false;
}

bool FDriver::OpUse(AEIPlayGameMode& M, int64 Id, float Dt, bool bWalk)
{
	AEIUnit* H = Hero(M);
	AEIUnitAI* AI = H ? Cast<AEIUnitAI>(H->GetController()) : nullptr;
	if (Op.Stage == 0)
	{
		AEILever* Lever = M.Map ? M.Map->FindLever(Id) : nullptr;
		if (!Lever || !AI)
		{
			Fail(FString::Printf(TEXT("no lever %lld"), Id));
			return true;
		}
		FVector L = Lever->GetActorLocation();
		// PAR-c087c61 (CL-683): a lever with use spots is worked only from a spot the hero can walk to. Put on the
		// lever itself (inside its obstacle, or on top of a chest) the hero reaches none and the order fails, so it
		// starts on the first open spot instead, where a player who walked up would stand.
		for (const FVector& Spot : Lever->UseSpots(H->UseRadius()))
		{
			FVector Open;
			if (EINavQuery::Project(&M, H, Spot, 0.0f, Open, FVector(20.0, 20.0, 400.0)))
			{
				L = Spot;
				break;
			}
		}
		// "walkuse" (Unreal only): the hero orders the use from where it stands and walks to the spot itself.
		if (!bWalk) Teleport(M, H, float(L.X) / 100.0f, -float(L.Y) / 100.0f);
		H->Stats.Dex = 999.0f;
		H->Stats.StealValue = 999.0f;
		Op.StartX = float(Lever->State());
		Op.Failures = AI->LeverUsesFailed;
		AI->OrderUseLever(Lever, false);
		Op.Stage = 1;
		return false;
	}
	Op.Waited += Dt;
	if (Op.Stage == 1)
	{
		if ((AI && AI->IsIdle() && Op.Waited > 0.2f) || Op.Waited > (bWalk ? 4000 : 400) * LogicTick)
		{
			AEILever* Lever = M.Map ? M.Map->FindLever(Id) : nullptr;
			UE_LOG(LogTemp, Display, TEXT("EICampaign use %lld state %g -> %d refused %d after %.2f s hero state %s at %s lever at %s usable %d"), Id, Op.StartX, Lever ? Lever->State() : -1,
				AI ? AI->LeverUsesFailed - Op.Failures : -1, Op.Waited, AI ? *AI->StateName() : TEXT("-"), H ? *H->GetActorLocation().ToCompactString() : TEXT("-"),
				Lever ? *Lever->GetActorLocation().ToCompactString() : TEXT("-"), Lever && Lever->IsUsable() ? 1 : 0);
			Op.Stage = 2;
			Op.Waited = 0.0f;
		}
		return false;
	}
	return Op.Waited >= 8 * LogicTick;
}

bool FDriver::OpLoot(AEIPlayGameMode& M, const FString& Spec, float Dt)
{
	AEIUnit* H = Hero(M);
	AEIUnitAI* AI = H ? Cast<AEIUnitAI>(H->GetController()) : nullptr;
	if (Op.Stage == 0)
	{
		AEIUnit* Body = UnitOf(M, Spec);
		if (!Body || !AI)
		{
			Fail(TEXT("no corpse ") + Spec);
			return true;
		}
		Op.Unit = Body;
		if (Body->IsAlive())
		{
			Body->KillBy(H);
		}
		Op.Stage = 1;
		return false;
	}
	Op.Waited += Dt;
	if (Op.Stage == 1)
	{
		if (Op.Waited < 2 * LogicTick)
		{
			return false;
		}
		AEIUnit* Body = Op.Unit.Get();
		if (!Body)
		{
			Op.Stage = 3;
			Op.Waited = 0.0f;
			return false;
		}
		const FVector L = Body->GetActorLocation();
		Teleport(M, H, float(L.X) / 100.0f, -float(L.Y) / 100.0f);
		AI->OrderLoot(Body, false);
		Op.Stage = 2;
		Op.Waited = 0.0f;
		return false;
	}
	if (Op.Stage == 2)
	{
		if ((AI && AI->IsIdle() && Op.Waited > 0.2f) || Op.Waited > 400 * LogicTick)
		{
			Op.Stage = 3;
			Op.Waited = 0.0f;
		}
		return false;
	}
	return Op.Waited >= 4 * LogicTick;
}

bool FDriver::OpSteal(AEIPlayGameMode& M, const FString& Spec, float Dt)
{
	AEIUnit* H = Hero(M);
	AEIUnitAI* AI = H ? Cast<AEIUnitAI>(H->GetController()) : nullptr;
	if (Op.Stage == 0)
	{
		AEIUnit* Victim = UnitOf(M, Spec);
		if (!Victim || !Victim->IsAlive() || !AI)
		{
			Fail(TEXT("no theft target ") + Spec);
			return true;
		}
		const FVector L = Victim->GetActorLocation();
		Teleport(M, H, float(L.X) / 100.0f + 1.0f, -float(L.Y) / 100.0f);
		H->Stats.Dex = 999.0f;
		H->Stats.StealValue = 999.0f;
		Op.Wanted = float(AI->StealsDone);
		AI->OrderSteal(Victim, false);
		Op.Stage = 1;
		return false;
	}
	Op.Waited += Dt;
	if (Op.Stage == 1)
	{
		if ((AI && AI->IsIdle() && Op.Waited > 0.2f) || Op.Waited > 600 * LogicTick)
		{
			// A patrolling victim can walk out of reach during the clip, and then nothing is stolen (PAR-b1b92f5, as in
			// game.exe): the route means the theft, so try again from beside the victim, up to five times.
			if (AI && float(AI->StealsDone) <= Op.Wanted && ++Op.Failures < 5)
			{
				UE_LOG(LogTemp, Display, TEXT("EICampaign steal %s: no theft (left reach %d, gave up %d), again"), *Spec, AI->StealsLeftReach, AI->StealsGaveUp);
				Op.Stage = 0;
				Op.Waited = 0.0f;
				return false;
			}
			Op.Stage = 2;
			Op.Waited = 0.0f;
		}
		return false;
	}
	return Op.Waited >= 8 * LogicTick;
}

// Stage 0 places the party and clicks the exit; 1 answers the leave box; 2 picks on the travel map; 3 waits for the zone.
bool FDriver::OpLeave(AEIPlayGameMode& M, const FString& To, const FString& Destination, float Dt)
{
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(&M);
	AEIPlayerController* PC = Cast<AEIPlayerController>(M.GetWorld()->GetFirstPlayerController());
	const FString Wanted = (Destination.IsEmpty() ? To : Destination).ToLower();
	if (Op.Stage >= 1 && Op.bArrived && Ready(M))
	{
		return true;  // reached, maybe already sent on by the zone's own script
	}
	if (Op.Stage == 0)
	{
		int32 Number = -1;
		for (int32 N = 0; Day && N < int32(Day->Zone.exits.size()); ++N)
		{
			if (FString(UTF8_TO_TCHAR(Day->Zone.exits[size_t(N)].to.c_str())).Equals(To, ESearchCase::IgnoreCase))
			{
				Number = N;
			}
		}
		if (Number < 0 || !PC)
		{
			Fail(TEXT("no exit to ") + To);
			return true;
		}
		const ei::daylight::ZoneExit& Ex = Day->Zone.exits[size_t(Number)];
		const float* R = Ex.hasRemove ? Ex.removeRect : Ex.hasDeployRect ? Ex.deployRect : nullptr;
		if (!R)
		{
			Fail(TEXT("exit without an area: ") + To);
			return true;
		}
		const float X = (R[0] + R[2]) * 0.5f, Y = (R[1] + R[3]) * 0.5f;
		const FVector Goal(X * 100.0f, -Y * 100.0f, M.Map->HeightAtEI(X, Y) * 100.0f);
		if (PC->OpenExitAt(Goal) != Number)
		{
			Fail(FString::Printf(TEXT("exit to %s closed (z=%g)"), *To, Value(M, TEXT("z.") + To)));
			return true;
		}
		TeleportParty(M, X, Y, true);
		PC->SelectAllParty();
		PC->SmokeOrderMove(Goal, true);
		Op.Stage = 1;
		Op.Waited = 0.0f;
		++ExitsUsed;
		return false;
	}
	Op.Waited += FMath::Max(Dt, 0.016f);
	if (Op.Stage == 1)
	{
		if (PC && PC->IsLeaveBoxUp())
		{
			PC->AnswerLeaveBox(true);
			Op.Stage = 2;
			Op.Waited = 0.0f;
			return false;
		}
		if (M.CurrentZone.ToLower() == Wanted && Ready(M) && Op.Waited > 0.5f)
		{
			return true;
		}
		if (M.TravelMap && M.TravelMap->IsOpen())
		{
			Op.Stage = 2;
			Op.Waited = 0.0f;
			return false;
		}
		if (Op.Waited > 15.0f)
		{
			Fail(TEXT("the exit did not open a leave box"));
			return true;
		}
		return false;
	}
	if (Op.Stage == 2)
	{
		if (!Destination.IsEmpty() && !Destination.Equals(To, ESearchCase::IgnoreCase))
		{
			if (!M.TravelMap || !M.TravelMap->IsOpen())
			{
				if (Op.Waited > 15.0f)
				{
					Fail(TEXT("no travel map"));
					return true;
				}
				return false;
			}
			for (const AEITravelMap::FOption& O : M.TravelMap->Options)
			{
				if (O.Zone.Equals(Destination, ESearchCase::IgnoreCase))
				{
					const AEITravelMap::FOption Picked = O;
					M.TravelMap->OnPicked(Picked);
					Op.Stage = 3;
					Op.Waited = 0.0f;
					return false;
				}
			}
			Fail(FString::Printf(TEXT("route %s does not offer %s"), *To, *Destination));
			return true;
		}
		Op.Stage = 3;
		Op.Waited = 0.0f;
		return false;
	}
	if (M.CurrentZone.ToLower() == Wanted && Ready(M))
	{
		Op.StartX += Dt;
		return Op.StartX >= 4 * LogicTick;
	}
	if (Op.Waited > 120.0f)
	{
		Fail(FString::Printf(TEXT("zone %s not reached (in %s)"), *Wanted, *M.CurrentZone));
		return true;
	}
	return false;
}

// A direct open exit, else a route exit whose map offers the zone, else the production
// LeaveToZone (a jump, counted).
bool FDriver::OpGo(AEIPlayGameMode& M, const FString& Zone, float Dt)
{
	const FString Wanted = Zone.ToLower();
	if (!Op.bGoDecided)
	{
		if (M.CurrentZone.ToLower() == Wanted)
		{
			return true;
		}
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(&M);
		const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(&M);
		const auto Open = [&](const std::string& To) { return Value(M, TEXT("z.") + FString(UTF8_TO_TCHAR(To.c_str()))) != 1.0f; };
		for (const ei::daylight::ZoneExit& Ex : Day->Zone.exits)
		{
			if (FString(UTF8_TO_TCHAR(Ex.to.c_str())).Equals(Wanted, ESearchCase::IgnoreCase) && Open(Ex.to))
			{
				Op.GoExit = Wanted;
				break;
			}
		}
		if (Op.GoExit.IsEmpty() && Data && Data->Game().texts)
		{
			const ei::GameData& Game = Data->Game();
			const ei::daylight::Campaign C = ei::daylight::parseCampaign(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage));
			const auto Var = [&](const std::string& K) { return Value(M, UTF8_TO_TCHAR(K.c_str())); };
			const auto Exists = [&](const std::string& Id)
			{
				const ei::daylight::Zone* Z = C.zone(Id);
				const std::string Mpr = Z && Z->type != "edge" ? Game.findFile("maps/" + Z->mpr + ".mpr") : std::string();
				return Z && (Z->type == "edge" || (!Mpr.empty() && FPaths::FileExists(UTF8_TO_TCHAR(Mpr.c_str()))));
			};
			for (const ei::daylight::ZoneExit& Ex : Day->Zone.exits)
			{
				const ei::daylight::Zone* T = C.zone(Ex.to);
				if (!T || T->type != "edge" || !Open(Ex.to) || Wanted == TEXT("gz1g"))
				{
					continue;
				}
				for (const ei::daylight::TravelOption& O : ei::daylight::routeOptions(C, Ex.to, Var, Exists))
				{
					if (FString(UTF8_TO_TCHAR(O.zone.c_str())).Equals(Wanted, ESearchCase::IgnoreCase))
					{
						Op.GoExit = FString(UTF8_TO_TCHAR(Ex.to.c_str()));
						break;
					}
				}
				if (!Op.GoExit.IsEmpty())
				{
					break;
				}
			}
		}
		if (Op.GoExit.IsEmpty())
		{
			++Jumps;
			M.LeaveToZone(Zone, 1);
			Op.bGoJump = true;
		}
		Op.bGoDecided = true;
		Op.Waited = 0.0f;
		return false;
	}
	if (!Op.bGoJump)
	{
		return OpLeave(M, Op.GoExit, Op.GoExit.Equals(Wanted, ESearchCase::IgnoreCase) ? FString() : Wanted, Dt);
	}
	Op.Waited += FMath::Max(Dt, 0.016f);
	if (M.CurrentZone.ToLower() == Wanted && Ready(M))
	{
		Op.StartX += Dt;
		return Op.StartX >= 8 * LogicTick;
	}
	if (Op.Waited > 120.0f)
	{
		Fail(FString::Printf(TEXT("zone not reached (in %s)"), *M.CurrentZone));
		return true;
	}
	return false;
}

bool FDriver::OpCheckpoint(AEIPlayGameMode& M, const FString& Label, float Dt)
{
	if (Op.Stage == 0)
	{
		if (!Wait(Dt, 6))
		{
			return false;
		}
		Snapshots.Add(MakeShared<FJsonValueObject>(Snapshot(M, Label)));
		const FString SaveSlot = TEXT("route_") + Label;
		if (!M.SaveToSlot(*SaveSlot))
		{
			Fail(TEXT("save failed"));
			return true;
		}
		Op.Stage = 1;
		Op.Waited = 0.0f;
		bAwaitWorld = true;
		Flush();
		M.LoadSlot(SaveSlot);
		return false;
	}
	if (!Wait(Dt, 12))
	{
		return false;
	}
	Snapshots.Add(MakeShared<FJsonValueObject>(Snapshot(M, Label + TEXT(":reloaded"))));
	Flush();
	return true;
}

bool FDriver::Step(AEIPlayGameMode& M, const TArray<FString>& W, float Dt)
{
	if (W[0] == TEXT("unless"))
	{
		// unless <var> <value> <op...>: an authored branch the world may have taken already.
		if (Op.Stage == 0 && !Op.bUnlessRuns && FMath::IsNearlyEqual(Value(M, W[1]), FCString::Atof(*W[2])))
		{
			return true;
		}
		Op.bUnlessRuns = true;
		TArray<FString> Rest(W.GetData() + 3, W.Num() - 3);
		return Step(M, Rest, Dt);
	}
	const FString& Name = W[0];
	UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	if (Name == TEXT("chapter"))
	{
		UE_LOG(LogTemp, Display, TEXT("EICampaign chapter %s at %s"), W.IsValidIndex(1) ? *W[1] : TEXT(""), *M.CurrentZone);
		if (ChunkSeconds > 0.0 && FPlatformTime::Seconds() - Started > ChunkSeconds && At > ChunkFrom)
		{
			if (M.SaveToSlot(TEXT("route_chunk")))
			{
				Finish(0, true);
			}
			else
			{
				Fail(TEXT("chunk save failed"));
			}
		}
		return true;
	}
	if (Name == TEXT("new"))
	{
		GodWanted = 1;
		M.GodMode = 1;
		return Wait(Dt, 8);
	}
	if (Name == TEXT("god"))
	{
		GodWanted = FCString::Atoi(*W[1]);
		M.GodMode = GodWanted;
		return true;
	}
	if (Name == TEXT("skip"))
	{
		Skip.Add(W[1].ToLower());
		return true;
	}
	// The save import's state comparison (tools/save_import_compare.py): "load" is what the
	// process start did here; "dump" is godot/campaign_driver.gd's row, with no tick of its own.
	if (Name == TEXT("load"))
	{
		return true;
	}
	if (Name == TEXT("dump"))
	{
		TSharedRef<FJsonObject> Row = Snapshot(M, W[1]);
		Row->SetObjectField(TEXT("state"), EIGodotImportState(M));
		Snapshots.Add(MakeShared<FJsonValueObject>(Row));
		return true;
	}
	if (Name == TEXT("go"))
	{
		return OpGo(M, W[1], Dt);
	}
	if (Name == TEXT("leave"))
	{
		return OpLeave(M, W[1], W.IsValidIndex(2) ? W[2] : FString(), Dt);
	}
	if (Name == TEXT("waitzone"))
	{
		if (M.CurrentZone.Equals(W[1], ESearchCase::IgnoreCase))
		{
			return Wait(Dt, 8);
		}
		if (ZonesSinceTravel.ContainsByPredicate([&W](const FString& Z) { return Z.Equals(W[1], ESearchCase::IgnoreCase); }))
		{
			UE_LOG(LogTemp, Display, TEXT("EICampaign waitzone %s: reached and left again for %s"), *W[1], *M.CurrentZone);
			return true;
		}
		// 170 s of game time (a paused world counts 16 ms a frame). Each frame counted at least 16 ms ended the wait
		// after some 20 s of game time in a fast headless run, before LiA cz3j's scene (about 22 s) sent the party on.
		Op.StartX += Dt > 0.0f ? Dt : 0.016f;
		if (Op.StartX > 170.0f)
		{
			Fail(FString::Printf(TEXT("scripted travel never reached it (in %s)"), *M.CurrentZone));
			return true;
		}
		return false;
	}
	if (Name == TEXT("wait"))
	{
		// The ending screen stops the world: the wait is over.
		return M.bEnding || Wait(Dt, FCString::Atoi(*W[1]));
	}
	if (Name == TEXT("teleport"))
	{
		if (Op.Stage == 0)
		{
			TeleportParty(M, FCString::Atof(*W[1]), FCString::Atof(*W[2]), false);
			Op.Stage = 1;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("place"))
	{
		if (Op.Stage == 0)
		{
			TeleportParty(M, FCString::Atof(*W[1]), FCString::Atof(*W[2]), true);
			Op.Stage = 1;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("offset"))
	{
		if (Op.Stage == 0)
		{
			AEIUnit* From = UnitOf(M, W[1]);
			if (!From)
			{
				Fail(TEXT("no unit ") + W[1]);
				return true;
			}
			const FVector L = From->GetActorLocation();
			TeleportParty(M, float(L.X) / 100.0f + FCString::Atof(*W[2]), -float(L.Y) / 100.0f + FCString::Atof(*W[3]), false);
			Op.Stage = 1;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("waitvar"))
	{
		if (Value(M, W[1]) >= FCString::Atof(*W[2]))
		{
			return true;
		}
		Op.StartX += FMath::Max(Dt, 0.016f);
		if (Op.StartX > 170.0f)
		{
			Fail(FString::Printf(TEXT("%s stayed %g"), *W[1], Value(M, W[1])));
			return true;
		}
		return false;
	}
	if (Name == TEXT("report"))
	{
		if (W[1] == TEXT("casts"))
		{
			// The script's casts so far: Cast orders (refused ones too), CastSpellPoint / CastSpellUnit, and whom they reached.
			const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(&M);
			const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(&M);
			UE_LOG(LogTemp, Display, TEXT("EICampaign report casts: script %d refused %d from %d | spells from %d applied %d targets %s | areas landed %d struck %d last ticks %d power %.1f damage %.1f"),
				Script ? Script->ScriptCasts : 0, Script ? Script->ScriptCastsRefused : 0, Script ? Script->ScriptCastsFrom : 0,
				Spells ? Spells->CastsFrom : 0, Spells ? Spells->CastsFromApplied : 0, Spells ? *FString::Join(Spells->CastsFromTargets, TEXT(",")) : TEXT("-"),
				Spells ? Spells->AreasLanded : 0, Spells ? Spells->AreaStruck : 0, Spells ? Spells->LastAreaTicks : 0,
				Spells ? Spells->LastPower : 0.0f, Spells ? Spells->LastDamage : 0.0f);
			return true;
		}
		const AEIUnit* Seen = UnitOf(M, W[1]);
		const AEIUnitAI* SeenAI = Seen ? Cast<AEIUnitAI>(Seen->GetController()) : nullptr;
		// What a script's SleepUntilIdle on it waits for: its script order, its own order, cast, target or action clip.
		const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(&M);
		UE_LOG(LogTemp, Display, TEXT("EICampaign report %s at %.3f,%.3f alive %d state %s hp %.0f busy %d ordered %d casting %d target %s action %d invulnerable %d god %d"), *W[1],
			Seen ? Seen->GetActorLocation().X / 100.0 : 0.0, Seen ? -Seen->GetActorLocation().Y / 100.0 : 0.0,
			Seen && Seen->IsAlive() ? 1 : 0, SeenAI ? *SeenAI->StateName() : TEXT("-"), Seen ? Seen->HP : 0.0f,
			Seen && Script && Script->IsScriptBusy(Seen) ? 1 : 0, SeenAI && SeenAI->IsOrdered() ? 1 : 0, SeenAI && SeenAI->IsCasting() ? 1 : 0,
			SeenAI && SeenAI->CurrentTarget() ? *SeenAI->CurrentTarget()->GetName() : TEXT("-"), Seen && Seen->InAction() ? 1 : 0,
			Seen && Seen->Invulnerable() ? 1 : 0, M.GodMode);
		return true;
	}
	if (Name == TEXT("teleport_unit"))
	{
		if (Op.Stage == 0)
		{
			if (AEIUnit* U = UnitOf(M, W[1]))
			{
				Teleport(M, U, FCString::Atof(*W[2]), FCString::Atof(*W[3]));
			}
			else
			{
				Fail(TEXT("no unit ") + W[1]);
			}
			Op.Stage = 1;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("near"))
	{
		if (Op.Stage == 0)
		{
			FVector L = FVector::ZeroVector;
			if (AEIUnit* U = UnitOf(M, W[1]))
			{
				L = U->GetActorLocation();
			}
			else if (AEILever* Lever = M.Map->FindLever(FCString::Atoi64(*W[1])))
			{
				L = Lever->GetActorLocation();
			}
			if (FVector Place; L.IsZero() && S && S->ObjectPlace(FCString::Atoi64(*W[1]), Place))
			{
				L = FVector(Place.X * 100.0, -Place.Y * 100.0, 0.0);
			}
			if (L.IsZero())
			{
				Fail(TEXT("nothing with that id"));
				return true;
			}
			TeleportParty(M, float(L.X) / 100.0f + 1.0f, -float(L.Y) / 100.0f, false);
			Op.Stage = 1;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("approach"))
	{
		if (Op.Stage == 0)
		{
			AEIUnit* U = UnitOf(M, W[1]);
			if (!U)
			{
				Fail(TEXT("no unit ") + W[1]);
				return true;
			}
			const FVector L = U->GetActorLocation();
			TeleportParty(M, float(L.X) / 100.0f + 0.5f, -float(L.Y) / 100.0f, false);
			if (AEIUnit* H = Hero(M))
			{
				H->SetActorRotation((L - H->GetActorLocation()).GetSafeNormal2D().Rotation());
			}
			Op.Stage = 1;
		}
		return Wait(Dt, 20);
	}
	if (Name == TEXT("talk"))
	{
		return OpTalk(M, W[1], Dt);
	}
	if (Name == TEXT("sidequest"))
	{
		// sidequest <id>: the village's side-quest panel takes the quest (EISideQuests::Accept, as the panel's
		// accept button); its offer conversation plays and closes, and the quest is active (campaign_driver.gd).
		UEIBriefingSubsystem* B = UEIBriefingSubsystem::Get(&M);
		const FString Id = W[1].ToLower();
		if (Op.Stage == 0)
		{
			if (B->IsActive())
			{
				return false;
			}
			if (!EISideQuests::Accept(&M, Id))
			{
				Fail(TEXT("side quest not offered here: ") + Id);
				return true;
			}
			Op.Stage = 1;
			Op.Waited = 0.0f;
			return false;
		}
		if (Op.Stage == 1)
		{
			Op.Waited += Dt;
			if (B->IsActive() || Op.Waited <= 0.1f)
			{
				if (Op.Waited > 60.0f)
				{
					Fail(TEXT("side quest offer did not finish: ") + Id);
					return true;
				}
				return false;
			}
			const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(&M);
			const FString* State = Campaign ? Campaign->SideQuests.Find(Id) : nullptr;
			if (!State || !State->Equals(TEXT("active"), ESearchCase::IgnoreCase))
			{
				Fail(FString::Printf(TEXT("side quest %s is %s after its offer"), *Id, State ? **State : TEXT("absent")));
				return true;
			}
			Op.Stage = 2;
			Op.Waited = 0.0f;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("talk_all"))
	{
		return OpTalkAll(M, Dt);
	}
	if (Name == TEXT("kill"))
	{
		if (Op.Stage == 0)
		{
			for (int32 I = 1; I < W.Num(); ++I)
			{
				AEIUnit* U = UnitOf(M, W[I]);
				if (!U)
				{
					Fail(TEXT("no unit ") + W[I]);
				}
				else if (U->IsAlive())
				{
					U->KillBy(Hero(M));
				}
			}
			Op.Stage = 1;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("killgroup"))
	{
		if (Op.Stage == 0)
		{
			const TArray<AEIUnit*> Group = S ? S->GlobalUnits(W[1]) : TArray<AEIUnit*>();
			if (Group.IsEmpty())
			{
				Fail(TEXT("empty group ") + W[1]);
			}
			for (AEIUnit* U : Group)
			{
				if (U->IsAlive())
				{
					U->KillBy(Hero(M));
				}
			}
			Op.Stage = 1;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("wound"))
	{
		// wound ID FRACTION: the unit keeps that share of its health (campaign_driver.gd).
		if (Op.Stage == 0)
		{
			AEIUnit* U = UnitOf(M, W[1]);
			if (!U || !U->IsAlive())
			{
				Fail(TEXT("no living unit ") + W[1]);
				return true;
			}
			U->HP = U->Stats.MaxHP * FCString::Atof(*W[2]);
			Op.Stage = 1;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("clear"))
	{
		// clear X Y R: every living unit hostile to the hero within R of (X, Y) dies (campaign_driver.gd).
		if (Op.Stage == 0)
		{
			AEIUnit* H = Hero(M);
			const FVector2D Centre(FCString::Atof(*W[1]), FCString::Atof(*W[2]));
			const double Range = FCString::Atof(*W[3]);
			for (AEIUnit* U : S ? S->ScriptUnits() : TArray<AEIUnit*>())
			{
				const FVector L = U->GetActorLocation();
				if (H && U != H && U->IsAlive() && FVector2D::Distance(FVector2D(L.X / 100.0, -L.Y / 100.0), Centre) <= Range
					&& U->AttitudeToSide(H->Side) == ETeamAttitude::Hostile)
				{
					U->KillBy(H);
				}
			}
			Op.Stage = 1;
		}
		return Wait(Dt, 4);
	}
	if (Name == TEXT("collect") || Name == TEXT("loot"))
	{
		return OpLoot(M, W[1], Dt);
	}
	if (Name == TEXT("key"))
	{
		// The carrier of a quest item, killed and looted.
		if (Op.Target.IsEmpty())
		{
			for (AEIUnit* U : S ? S->ScriptUnits() : TArray<AEIUnit*>())
			{
				for (const FString& Q : U->QuestItems)
				{
					if (Q.Equals(W[2], ESearchCase::IgnoreCase) && !U->bPlayerUnit)
					{
						Op.Target = FString::Printf(TEXT("%lld"), U->ScriptId);
					}
				}
			}
			if (Op.Target.IsEmpty())
			{
				Fail(TEXT("no carrier of ") + W[2]);
				return true;
			}
		}
		return OpLoot(M, Op.Target, Dt);
	}
	if (Name == TEXT("use"))
	{
		return OpUse(M, FCString::Atoi64(*W[1]), Dt);
	}
	if (Name == TEXT("walkuse"))
	{
		return OpUse(M, FCString::Atoi64(*W[1]), Dt, true);
	}
	if (Name == TEXT("steal"))
	{
		return OpSteal(M, W[1], Dt);
	}
	if (Name == TEXT("expect"))
	{
		++Checks;
		const float Got = Value(M, W[1]);
		if (!FMath::IsNearlyEqual(Got, FCString::Atof(*W[2])))
		{
			Fail(FString::Printf(TEXT("%s is %g, wanted %s"), *W[1], Got, *W[2]));
		}
		return true;
	}
	if (Name == TEXT("expect_item"))
	{
		++Checks;
		if (!QuestItem(M, W[1]))
		{
			// Name what the party holds, so a missing item shows where it went.
			FString Held;
			if (const AEIPlayGameState* GS = M.GetGameState<AEIPlayGameState>())
			{
				for (const auto& P : GS->Bag) Held += FString::Printf(TEXT(" %s:%d"), *P.Key.ToLower(), P.Value);
			}
			if (const FEIQuestBag* Stored = &M.HeldQuestItems)
			{
				Held += TEXT(" | held");
				for (const auto& P : Stored->Items) Held += FString::Printf(TEXT(" %s:%d"), *P.Key.ToLower(), P.Value);
			}
			if (const UEICoopSessionSubsystem* Seats = UEICoopSessionSubsystem::Get(&M))
			{
				if (const TMap<FString, int32>* Campaign = Seats->CampaignBagNow())
				{
					Held += TEXT(" | campaign");
					for (const auto& P : *Campaign) Held += FString::Printf(TEXT(" %s:%d"), *P.Key.ToLower(), P.Value);
				}
			}
			Fail(FString::Printf(TEXT("missing quest item %s (bag%s)"), *W[1], *Held));
		}
		return true;
	}
	if (Name == TEXT("expect_zone"))
	{
		++Checks;
		if (!M.CurrentZone.Equals(W[1], ESearchCase::IgnoreCase))
		{
			Fail(TEXT("in zone ") + M.CurrentZone);
		}
		return true;
	}
	if (Name == TEXT("expect_ending"))
	{
		++Checks;
		if (M.bEnding)
		{
			bEnding = true;
			return true;
		}
		Op.StartX += FMath::Max(Dt, 0.016f);
		if (Op.StartX > 30.0f)
		{
			Fail(TEXT("the ending never started"));
			return true;
		}
		return false;
	}
	if (Name == TEXT("cp"))
	{
		return OpCheckpoint(M, W[1], Dt);
	}
	Fail(TEXT("unknown op ") + Name);
	return true;
}

bool FDriver::OnTick(float Dt)
{
	if (bFinished)
	{
		return false;
	}
	AEIPlayGameMode* M = Mode.Get();
	if (!M || !M->GetWorld() || M->GetWorld()->bIsTearingDown)
	{
		// A refused load ends in the menu, where no play mode ever comes back.
		if (FPlatformTime::Seconds() - Op.Began > OpLimitSeconds)
		{
			Fail(TEXT("the play mode did not come back"));
			Finish(1, false);
			return false;
		}
		return true;
	}
	UWorld* W = M->GetWorld();
	if (World.Get() != W)
	{
		World = W;
		++WorldsSeen;
		bAwaitWorld = false;
		AttachFrame = GFrameCounter;
		const UEIScriptSubsystem* S = UEIScriptSubsystem::Get(M);
		AttachTicks = S ? S->Ticks : 0;
		M->GodMode = GodWanted;
		ZonesSinceTravel.Add(M->CurrentZone);
	}
	// A leave under way notes every tick its target is the current zone, before any gate below: a cutscene zone
	// (LiA cz2h) can show its briefing and send the party on within ten frames, before the step's own checks ran
	// (line 64 of the LiA route failed "zone cz2h not reached (in gz1h)").
	if (Op.Stage >= 1 && !Op.bArrived && Route.IsValidIndex(At))
	{
		TArray<FString> L;
		Route[At].ParseIntoArrayWS(L);
		if (L.Num() >= 2 && L[0] == TEXT("leave") && M->CurrentZone.Equals(L.Num() >= 3 && !L[2].StartsWith(TEXT("#")) ? L[2] : L[1], ESearchCase::IgnoreCase))
		{
			Op.bArrived = true;
		}
	}
	if (bAwaitWorld)
	{
		return true;
	}
	if (At >= Route.Num())
	{
		Finish(Problems.IsEmpty() ? 0 : 1, false);
		return false;
	}
	if (FPlatformTime::Seconds() - Op.Began > OpLimitSeconds)
	{
		Fail(TEXT("step timed out"));
		Next();
		return true;
	}
	// The world dt, so waits count game time; a paused map still passes its stages.
	const float GameDt = W->IsPaused() ? 0.0f : W->GetDeltaSeconds();
	const FString Line = Route[At].Left(Route[At].Find(TEXT("#")) >= 0 ? Route[At].Find(TEXT("#")) : Route[At].Len()).TrimStartAndEnd();
	if (Line.IsEmpty())
	{
		Next();
		return true;
	}
	TArray<FString> Words;
	Line.ParseIntoArrayWS(Words);
	const bool bExitLike = Words[0] == TEXT("leave") || Words[0] == TEXT("go") || Words[0] == TEXT("waitzone") || Words[0] == TEXT("cp");
	if (!Ready(*M) || GFrameCounter <= AttachFrame + 2)
	{
		if (!bExitLike)
		{
			return true;
		}
	}
	const UEIScriptSubsystem* S = UEIScriptSubsystem::Get(M);
	if (S && S->IsRunning() && S->Ticks < AttachTicks + 2 && !W->IsPaused())
	{
		return true;
	}
	const bool bPumped = Pump(*M);
	const bool bTalkOp = Words[0] == TEXT("talk") || Words[0] == TEXT("talk_all");
	if (bPumped && !bTalkOp)
	{
		return true;  // a showing conversation or movie holds the next step, as the Godot side's sim()
	}
	if (Step(*M, Words, GameDt))
	{
		UE_LOG(LogTemp, Display, TEXT("EICampaign %d: %s"), At + 1, *Line);
		if (Words[0] == TEXT("leave") || Words[0] == TEXT("go") || Words[0] == TEXT("waitzone"))
		{
			ZonesSinceTravel.Reset();
		}
		Next();
		// A checkpoint is a place to let a waiting build in, as a chapter line is.
		if (Words[0] == TEXT("cp") && ChunkSeconds > 0.0 && FPlatformTime::Seconds() - Started > ChunkSeconds)
		{
			if (M->SaveToSlot(TEXT("route_chunk")))
			{
				Finish(0, true);
			}
		}
	}
	return !bFinished;
}
}
#endif

void EICampaignDriver::Tick(AEIPlayGameMode& M, float DeltaSeconds)
{
#if WITH_DEV_AUTOMATION_TESTS
	static const bool bRequested = []() { FString Route; return FParse::Value(FCommandLine::Get(), TEXT("EICampaignRoute="), Route); }();
	if (!bRequested)
	{
		return;
	}
	if (!Driver)
	{
		Driver = MakeUnique<FDriver>();
		FString Path;
		FParse::Value(FCommandLine::Get(), TEXT("EICampaignRoute="), Path);
		FParse::Value(FCommandLine::Get(), TEXT("EICampaignOut="), Driver->Out);
		FParse::Value(FCommandLine::Get(), TEXT("EICampaignFrom="), Driver->At);
		FParse::Value(FCommandLine::Get(), TEXT("EICampaignChunk="), Driver->ChunkSeconds);
		FFileHelper::LoadFileToStringArray(Driver->Route, *Path);
		Driver->ChunkFrom = Driver->At;
		Driver->Started = FPlatformTime::Seconds();
		Driver->Op.Began = Driver->Started;
		// A resumed chunk still knows the route's skip list.
		for (int32 I = 0; I < Driver->At && I < Driver->Route.Num(); ++I)
		{
			TArray<FString> Words;
			Driver->Route[I].ParseIntoArrayWS(Words);
			if (Words.Num() == 2 && Words[0] == TEXT("skip"))
			{
				Driver->Skip.Add(Words[1].ToLower());
			}
		}
		Driver->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float Dt) { return Driver && Driver->OnTick(Dt); }));
	}
	Driver->Mode = &M;
#endif
}
