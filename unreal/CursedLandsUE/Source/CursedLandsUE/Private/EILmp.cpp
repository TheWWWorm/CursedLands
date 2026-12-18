#include "EILmp.h"
#include "EIGameEngine.h"
#include "EILmpHits.h"
#include "EICampaignSubsystem.h"
#include "EICoopFrontend.h"
#include "EICoopSessionCharacter.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EILmpWorlds.h"
#include "Components/CapsuleComponent.h"
#include "EIFormats_astralscript.h"
#include "EIFormats_camp.h"
#include "EIFormats_sidequests.h"
#include "EIDaylightSubsystem.h"
#include "EIMapActor.h"
#include "EIMods.h"
#include "EngineUtils.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EISideQuests.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "EIUnit.h"
#include "EIFigureComponent.h"
#include "EIUnitAI.h"
#include "EIUnitView.h"
#include "EIUnrealConvert.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionState.h"
#include "EIGameplaySettings.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#endif

namespace
{
FString LmpWide(const std::string& S) {return UTF8_TO_TCHAR(S.c_str());}
std::string LmpNarrow(const FString& S) {return TCHAR_TO_UTF8(*S);}
void LmpUnpackGear(const ei::Database& Db, const std::vector<std::string>& Packed, TArray<FString>& Items, TArray<float>& Wear)
{
	for (const std::string& Item : Packed)
	{
		const std::string Id = ei::camp::unworn(Item);
		const float Lost = ei::camp::wearOf(Item);
		Items.Add(LmpWide(Id));
		Wear.Add(FMath::IsFinite(Lost) && Lost > 0.0f
			? FMath::Min(Lost, ei::play::itemMaxDurability(Db, Id.substr(0, Id.find('|')))) : 0.0f);
	}
}
TArray<TSharedPtr<FJsonValue>> LmpJsonList(const std::vector<std::string>& In)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const std::string& S : In) Out.Add(MakeShared<FJsonValueString>(LmpWide(S)));
	return Out;
}
std::vector<std::string> LmpListFrom(const TSharedPtr<FJsonObject>& J, const TCHAR* Key, int32 Limit = 64)
{
	std::vector<std::string> Out;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (J->TryGetArrayField(Key, Rows))
		for (const auto& V : *Rows)
			if (FString S; V.IsValid() && V->TryGetString(S) && S.Len() <= 128 && int32(Out.size()) < Limit) Out.push_back(LmpNarrow(S));
	return Out;
}
// The bag in a character file (GitHub #123): [{"id", "count"}], at most 1024 stacks of 1..1000000.
constexpr int32 LmpBagStacks = 1024, LmpBagCount = 1000000;
UEIGameDataSubsystem* LmpData(const UGameInstance* Instance)
{
	return Instance && Instance->GetWorld() ? UEIGameDataSubsystem::Get(Instance->GetWorld()) : nullptr;
}

struct FLmpDepartureToll
{
	ei::lmp::Toll Toll;
	FEISavedUnit Body;
};

FLmpDepartureToll DepartureToll(const AEIUnit& Unit, int32 Money, int64 Owner,
	const TMap<FString, int32>* Bag, UEIGameDataSubsystem* Data)
{
	const float LostMoney = Data ? Data->Game().aiValue("LMP", "Lost Money", 0.05f) : 0.05f;
	const float LostXp = Data ? Data->Game().aiValue("LMP", "Lost XP", 0.05f) : 0.05f;
	const ei::DbRow* Npc = Data && Data->Game().db ? Data->Game().db->find("npcs", LmpNarrow(Unit.Prototype)) : nullptr;
	const float ToDistribute = Npc ? ei::coopcharacter::number(*Npc, "exp_to_distribute", 0) : 0;
	FLmpDepartureToll Out;
	Out.Toll = ei::lmp::toll(Money, LostMoney, LostXp,
		ei::lmp::tollBase(Unit.TotalExperience, Unit.ExperienceDebt, Npc != nullptr, ToDistribute));
	EICoopSessionCharacter::Snapshot(Unit, Out.Body);
	Out.Body.ExperienceDebt += Out.Toll.debtAdded;
	Out.Body.bDead = true;
	Out.Body.bPresent = true;
	Out.Body.bRoster = false;
	Out.Body.Merc = -1;
	Out.Body.LmpBodyOwner = Owner;
	std::vector<std::pair<std::string, int>> Items;
	if (Bag)
		for (const TPair<FString, int32>& Item : *Bag) Items.emplace_back(LmpNarrow(Item.Key), Item.Value);
	Out.Body.Loot.Reset();
	for (const std::string& Spec : ei::lmp::bodyLoot(Out.Toll.moneyLost, Items)) Out.Body.Loot.Add(LmpWide(Spec));
	return Out;
}

}

UEILmpSubsystem* UEILmpSubsystem::Get(const UObject* Context)
{
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UEILmpSubsystem>() : nullptr;
}
void UEILmpSubsystem::Deinitialize()
{
	FString Error;
	ReleaseHeldWorlds();
	SwapData(false, Error);
	Super::Deinitialize();
}
bool UEILmpSubsystem::Available(FString* Why) const
{
	auto* Data = LmpData(GetGameInstance());
	if (!Data || !Data->IsOpen()) return false;
	if (AvailableGeneration != Data->DataGeneration())
	{
		AvailableGeneration = Data->DataGeneration();
		bAvailableKnown = false;  // GameData.lmp_available of the folder now open
		CachedTitles.Reset();
	}
	if (!bAvailableKnown)
	{
		bAvailableKnown = true;
		const FString Res = FPaths::Combine(UTF8_TO_TCHAR(Data->Game().root.c_str()), TEXT("res"));
		const bool bAstral = Data->CampaignId() == TEXT("lost_in_astral");
		const bool bFiles = IFileManager::Get().FileExists(*(Res / TEXT("databaselmp.res"))) && IFileManager::Get().FileExists(*(Res / TEXT("textslmp.res")));
		bAvailable = !bAstral && bFiles;
		AvailableWhy = bAstral ? TEXT("Lost in Astral does not include the original multiplayer campaign.")
			: !bFiles ? TEXT("Needs the multiplayer files of the original game (databaseLMP.res), missing from this installation.") : TEXT("");
	}
	if (Why) *Why = AvailableWhy.IsEmpty() ? FString() : EIText::T(*AvailableWhy);
	return bAvailable;
}
void UEILmpSubsystem::FollowData(const UEIGameDataSubsystem& Data)
{
	// GameData.enter_lmp reloads databaseLMP.res from the active root: what was read from another folder goes. The
	// new folder's data opened with its own database and texts, so nothing of the old swap is left in it.
	if (DataGeneration == Data.DataGeneration()) return;
	DataGeneration = Data.DataGeneration();
	LmpDatabase.reset();
	MainDatabase.reset();
	TextsLmp.reset();
	MergedMapBytes.clear();
	bDataOn = false;
}
bool UEILmpSubsystem::ReadNetworkData(const std::string& Table, const std::string& Field, const std::string& Text, double& Sum, ei::Bytes& Read, FString& Error)
{
	auto* Data = LmpData(GetGameInstance());
	if (bDataOn || !SwapData(true, Error)) return false;
	Sum = 0;
	if (Data->Game().db)
		for (const ei::DbRow& Row : Data->Game().db->table(Table)) Sum += ei::Database::number(Row, Field);
	Read = TextsLmp ? TextsLmp->read(Text) : ei::Bytes();
	return SwapData(false, Error);
}
bool UEILmpSubsystem::SwapData(bool bOn, FString& Error)
{
	auto* Data = LmpData(GetGameInstance());
	if (!Data || !Data->IsOpen()) {Error = TEXT("data"); return false;}
	FollowData(*Data);
	ei::GameData& Game = Data->Game();
	if (!Game.texts) {Error = TEXT("texts"); return false;}
	if (bOn == bDataOn) return true;
	if (!bOn)
	{
		if (MainDatabase) Game.db = MainDatabase;
		MainDatabase.reset();
		Game.texts->fallback = nullptr;
		Game.texts->entryFilter = nullptr;
		bDataOn = false;
		return true;
	}
	// GH-308: what was read under other mounted mods goes; the mods' databaselmp.res and textslmp.res overrides
	// hold in the network game.
	if (ModsRevision != EIMods::MountRevision())
	{
		ModsRevision = EIMods::MountRevision();
		CachedTitles.Reset();
		LmpDatabase.reset();
		TextsLmp.reset();
		MergedMapBytes.clear();
	}
	if (!LmpDatabase)
	{
		const std::unique_ptr<ei::ResArchive> Arc = ei::ResArchive::fromBytes(Game.readFile("res/databaselmp.res"));
		if (!Arc) {Error = TEXT("databaselmp"); return false;}
		EIMods::Overlay("databaselmp.res", *Arc);
		auto Loaded = std::make_shared<ei::Database>(ei::Database::load(*Arc));
		// GameData.use_lmp_database: the mounted packages' multiplayer patches ("database": "multiplayer"); one
		// that does not fit keeps the network game from starting, with the reason.
		if (const ei::modstore::Msg Refused = EIMods::PatchDatabase(EIMods::Current(), *Loaded, true))
		{
			Error = EIMods::Text(Refused);
			return false;
		}
		LmpDatabase = MoveTemp(Loaded);
	}
	if (!TextsLmp)
	{
		// The game data's own textslmp.res, which carries the mods' overlay (EIMods ApplyMounted); a second copy
		// read from the file did not, so a mod's multiplayer texts were lost in the network game.
		TextsLmp = Game.textsLmp ? Game.textsLmp : std::shared_ptr<ei::ResArchive>(ei::ResArchive::fromBytes(Game.readFile("res/textslmp.res")));
		if (!TextsLmp) {Error = TEXT("textslmp"); return false;}
	}
	if (MergedMapBytes.empty())
	{
		// CampaignMap.load_lmp: map-LMP.txt and every quest map's own, the original's bytes.
		const ei::Bytes Base = TextsLmp->read("map-lmp.txt");
		std::vector<std::string> Quests;
		for (const std::string& Id : Game.fileStems("maps", ".mq"))
		{
			// Only map.txt: the archive's index, not the whole .mq (load audit, third sweep).
			if (const std::unique_ptr<ei::ResArchive> Arc = EISideQuests::OpenArchive(Game, Id))
			{
				const ei::Bytes Map = Arc->read(Id + "/map.txt");
				if (!Map.empty()) Quests.emplace_back(Map.begin(), Map.end());
			}
		}
		MergedMapBytes = ei::lmp::mergedMap(std::string(Base.begin(), Base.end()), Quests);
	}
	MainDatabase = Game.db;
	Game.db = LmpDatabase;
	Game.texts->fallback = TextsLmp.get();
	const ei::Bytes Merged(MergedMapBytes.begin(), MergedMapBytes.end());
	Game.texts->entryFilter = [Merged](const std::string& Name, const ei::Bytes& Bytes) {return Name == "map.txt" ? Merged : Bytes;};
	bDataOn = true;
	return true;
}
bool UEILmpSubsystem::Enter(FString& Error)
{
	if (!Available(&Error) || !SwapData(true, Error)) return false;
	bActive = true;
	bWorldBegun = false;
	return true;
}
void UEILmpSubsystem::Leave()
{
	FString Error;
	ReleaseHeldWorlds();
	bActive = false;
	bWorldBegun = false;
	GuestCharacters.Reset();
	Purses.Reset();
	Waiting.Reset();
	Departed.Reset();
	AtPrivateBase.Reset();
	BaseCredits.Reset();
	const auto* Frontend = GetGameInstance()->GetSubsystem<UEICoopFrontend>();
	if (!Frontend || !Frontend->KeepingPrivateBase()) CompleteRejoin();
	KnownQuest.Reset();
	LastBase.Reset();
	Cycle.reset(std::string());  // a later session, hosted or joined, starts without this one's quest
	if (!bCharacterData) SwapData(false, Error);
}
bool UEILmpSubsystem::UseCharacterData(bool bOn, FString* Error)
{
	FString Why;
	bCharacterData = bOn;
	if (!bOn && bActive) return true;
	const bool bOk = SwapData(bOn, Why);
	if (Error) *Error = Why;
	return bOk;
}
const TArray<FString>& UEILmpSubsystem::Bases() const
{
	auto* Data = LmpData(GetGameInstance());
	if (!Data || !Data->IsOpen()) { BaseIds.Reset(); BaseGeneration = 0; return BaseIds; }
	if (BaseGeneration != Data->DataGeneration() || BaseRevision != EIMods::MountRevision() || BaseOptions != EIMods::FormulaRevision())
	{
		BaseGeneration = Data->DataGeneration();
		BaseRevision = EIMods::MountRevision();
		BaseOptions = EIMods::FormulaRevision();
		BaseIds.Reset();
		BaseConfigs.clear();
		CachedTitles.Reset();
		const auto& Game = Data->Game();
		const auto Map = Game.textsLmp ? ei::text::toUtf8(Game.textsLmp->read("map-lmp.txt"), Game.codePage) : Game.text("map-lmp.txt");
		for (const auto& Id : ei::lmp::networkBases(ei::daylight::parseCampaign(Map))) BaseIds.Add(LmpWide(Id));
		if (!BaseIds.Contains(BaseChoice)) BaseChoice = BaseIds.IsEmpty() ? FString() : BaseIds[0];
	}
	return BaseIds;
}

ei::lmp::BaseConfig UEILmpSubsystem::ConfigFor(const FString& Base) const
{
	const auto Id = ei::lmp::lowerOf(LmpNarrow(Base));
	ei::lmp::BaseConfig Config(Id);
	if (!Bases().Contains(Base)) return Config;
	if (const auto It = BaseConfigs.find(Id); It != BaseConfigs.end()) return It->second;
	if (EIMods::HasFormula("lmp_base_config"))
	{
		auto Input = ei::modjson::Value::makeObject();
		Input.object["base"] = ei::modjson::Value::makeString(Id);
		auto Value = Config.table();
		if (!EIMods::TableFormula(this, "lmp_base_config", Value, Input, "original_multiplayer",
			[&](auto& V) { return ei::lmp::BaseConfig(Id).read(V); })) return Config;
		Config.read(Value);
	}
	BaseConfigs.emplace(Id, Config);
	return Config;
}

FString UEILmpSubsystem::BaseTitle(const FString& Base) const
{
	if (!Bases().Contains(Base)) return Base;
	if (const FString* Known = CachedTitles.Find(Base)) return *Known;
	const auto Config = ConfigFor(Base);
	auto& Game = LmpData(GetGameInstance())->Game();
	const auto Bytes = Game.textsLmp ? Game.textsLmp->read(Config.title) : ei::Bytes{};
	const FString Title = LmpWide(Bytes.empty() ? Game.text(Config.title) : ei::text::toUtf8(Bytes, Game.codePage)).TrimStartAndEnd();
	CachedTitles.Add(Base, Title.IsEmpty() ? Base : Title);
	return CachedTitles[Base];
}
FString UEILmpSubsystem::QuestTitle(const FString& Quest) const
{
	const UGameInstance* Instance = GetGameInstance();
	const ei::sidequests::Quest* Q = Instance && Instance->GetWorld() ? EISideQuests::Find(Instance->GetWorld(), Quest) : nullptr;
	return Q ? LmpWide(Q->title) : Quest;
}
std::vector<ei::lmp::QuestZone> UEILmpSubsystem::QuestZones(const UObject* Context) const
{
	std::vector<ei::lmp::QuestZone> Out;
	auto* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen()) return Out;
	const ei::daylight::Campaign C = ei::daylight::parseCampaign(Data->Game().text("map.txt"));
	for (const ei::sidequests::Quest& Q : EISideQuests::All(Context))
	{
		const ei::daylight::Zone* Z = C.zone(Q.id);
		if (!Z) continue;
		ei::lmp::QuestZone Row;
		Row.id = Q.id;
		Row.mpr = Q.mpr;
		Row.game = Z->type.empty() || Z->type == "game";
		for (const auto& E : Z->exits) Row.exitsTo.push_back(ei::lmp::lowerOf(E.to));
		Out.push_back(std::move(Row));
	}
	return Out;
}
bool UEILmpSubsystem::BeginGame(const FString& Base, FString& Error)
{
	if (!Enter(Error)) return false;
	if (!Bases().Contains(Base)) {Error = TEXT("base"); return false;}
	HostFile = SelectedFile();
	if (HostFile.IsEmpty() || !SelectedCharacter(HostCharacter)) {Error = EIText::T(TEXT("No character selected")); return false;}
	Cycle.reset(LmpNarrow(Base));
	// A guest's own base: the way to the quest leads to the host's quest.
	if (Away.IsSet()) Cycle.quest = ei::lmp::lowerOf(LmpNarrow(Away->Quest));
	TWeakObjectPtr<UEILmpSubsystem> Self(this);
	Cycle.giverOf = [Self](const std::string& Quest)
	{
		const auto* S = Self.Get();
		return S ? ei::lmp::speaker(EISideQuests::BriefingText(S->GetGameInstance()->GetWorld(), LmpWide(Quest + "_1"))) : std::string("elder");
	};
	Cycle.nextOffers = [Self]()
	{
		const auto* S = Self.Get();
		if (!S) return std::vector<std::string>();
		const std::vector<ei::lmp::QuestZone> Zones = S->QuestZones(S->GetGameInstance()->GetWorld());
		std::vector<std::string> Offered = ei::lmp::offers(Zones, S->Cycle.base, S->Cycle.last, [](int N) {return FMath::RandHelper(N);},
			[S](const std::string& Mpr, int Count)
			{
				float N = 1;
				if (EIMods::HasFormula("lmp_quests_per_location"))
					EIMods::Formula(S, "lmp_quests_per_location", N, {{"quest_count", double(Count)}}, nullptr, {},
						{{"base", S->Cycle.base}, {"mpr", Mpr}});
				return int(N);
			});
		// Test runs may name the quest its group offers, as new_lmp_game's `quest` does (tests).
		FString Wanted;
		if (FParse::Value(FCommandLine::Get(), TEXT("EILmpOffer="), Wanted))
			for (const ei::lmp::QuestZone& W : Zones)
				if (W.id == LmpNarrow(Wanted) && std::find(Offered.begin(), Offered.end(), W.id) == Offered.end())
					for (std::string& Offer : Offered)
						for (const ei::lmp::QuestZone& Z : Zones)
							if (Z.id == Offer && Z.mpr == W.mpr) {Offer = W.id;return Offered;}
		return Offered;
	};
	bWorldBegun = false;
	Purses.Reset();
	GuestCharacters.Reset();
	return true;
}
bool UEILmpSubsystem::CharactersReady(UWorld* World, FString& OutMissing) const
{
	// Session.lmp_characters_ready: the whole lobby before the campaign state goes.
	if (!World) return false;
	for (auto It = World->GetPlayerControllerIterator(); It; ++It)
		if (auto* PC = Cast<AEICoopSessionPlayerController>(It->Get()); PC && !PC->IsLocalController() && !Waiting.Contains(PC))
		{
			OutMissing = PC->SessionDisplayName();
			return false;
		}
	return true;
}
void UEILmpSubsystem::Apply(const UObject* Context, const std::vector<ei::lmp::VarOp>& Ops)
{
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Context);
	if (!Script) return;
	for (const ei::lmp::VarOp& Op : Ops)
	{
		if (Op.erase) Script->DelVar(Op.key);
		else Script->SetVar(Op.key, Op.value);
	}
}
void UEILmpSubsystem::Say(const UObject* Context, const TCHAR* What, const FString& Quest)
{
	// SideQuests.lmp_say: textsLmp's line with the quest's title, to every player.
	auto* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data) return;
	const FString Line = LmpWide(Data->Game().text(LmpNarrow(FString(TEXT("string lmp_")) + What))).TrimStartAndEnd().Replace(TEXT("%s"), *QuestTitle(Quest));
	if (Line.IsEmpty()) return;
	LastSaid = Line;
	if (auto* Frontend = UEICoopFrontend::Get(Context)) Frontend->Notice(Line);
	if (const UWorld* World = Context->GetWorld())
		for (auto It = World->GetPlayerControllerIterator(); It; ++It)
			if (auto* PC = Cast<AEICoopSessionPlayerController>(It->Get()); PC && !PC->IsLocalController()) PC->ClientSessionChat(-1, FString(), Line);
}
void UEILmpSubsystem::Publish(const UObject* Context)
{
	// What the guests need before a zone comes: the quest whose objects it merges.
	if (const UWorld* World = Context->GetWorld())
		for (auto It = World->GetPlayerControllerIterator(); It; ++It)
			PublishTo(Cast<AEICoopSessionPlayerController>(It->Get()));
}
void UEILmpSubsystem::PublishTo(AEICoopSessionPlayerController* Controller) const
{
	if (!bActive || Cycle.base.empty() || !Controller || Controller->IsLocalController()) return;
	if (auto* Link = Controller->FindComponentByClass<UEILmpLink>())
		Link->ClientState(LmpWide(Cycle.base), LmpWide(Cycle.quest));
}
ei::lmp::QuestScript UEILmpSubsystem::ScriptOf(const UObject* Context, const std::string& Quest) const
{
	ei::lmp::QuestScript Out;
	if (const auto* Q = EISideQuests::Find(Context, LmpWide(Quest))) Out.receiveQuests = Q->receiveQuests;
	return Out;
}
void UEILmpSubsystem::WorldReady(AEIPlayGameMode& Mode)
{
	if (!bActive) return;
	if (!bWorldBegun)
	{
		bWorldBegun = true;
		auto* Data = UEIGameDataSubsystem::Get(&Mode);
		UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(&Mode);
		// LmpMode.base_vars, SideQuests.lmp_offer: a new server.
		const auto Config = ConfigFor(LmpWide(Cycle.base));
		std::vector<std::string> Intros;
		for (const std::string& Name : Config.intros)
		{
			const std::string Text = Data ? Data->Game().text("briefing " + Name) : std::string();
			Intros.push_back("b." + ei::lmp::speaker(Text) + "." + Name);
		}
		Apply(&Mode, Cycle.baseVars(Intros, [Script](const std::string& Key) {return Script ? Script->Var(Key) : 0.0f;}, &Config));
		// A guest's own base offers nothing: its way to the quest is open (SideQuests.take_lmp's erase).
		if (Away.IsSet()) Apply(&Mode, {{ei::lmp::GameZoneVar, 0, true}});
		else Apply(&Mode, Cycle.offer());
	}
	LastBase = LmpWide(Cycle.base);
	Publish(&Mode);
	SendParties(Mode);
}
FString UEILmpSubsystem::Route(const FString& Target) const {return LmpWide(Cycle.route(LmpNarrow(Target)));}
FString UEILmpSubsystem::BriefingTitle(const UObject* Context, const FString& Id) const
{
	// A quest map's own conversation: its first line that is no stage direction.
	if (!bActive) return FString();
	TArray<FString> Lines;
	LmpWide(EISideQuests::BriefingText(Context, Id)).ParseIntoArrayLines(Lines);
	for (const FString& L : Lines) if (!L.TrimStart().StartsWith(TEXT("#"))) return L.TrimStartAndEnd();
	return FString();
}
bool UEILmpSubsystem::BriefingDone(const UObject* Context, const FString& VarName)
{
	// Briefings: a finished "b.<giver>.<q>_<n>" (SideQuests.lmp_briefing).
	if (!bActive || !VarName.StartsWith(TEXT("b."), ESearchCase::IgnoreCase) || Context->GetWorld()->GetNetMode() == NM_Client) return false;
	FString Id;
	if (!VarName.Split(TEXT("."), nullptr, &Id, ESearchCase::IgnoreCase, ESearchDir::FromEnd)) return false;
	const std::string Name = LmpNarrow(Id);
	const int32 Action = Cycle.action(Name);
	if (!Action) return false;
	const std::string Quest = ei::lmp::Cycle::questOf(Name);
	const FString QuestId = LmpWide(Quest);
	auto* Campaign = UEICampaignSubsystem::Get(Context);
	auto* GS = Context->GetWorld()->GetGameState<AEIPlayGameState>();
	const ei::sidequests::Quest* Q = EISideQuests::Find(Context, QuestId);
	if (Action == 1)
	{
		if (!Q) return true;
		if (Campaign)
		{
			Campaign->SideQuests.Add(QuestId, TEXT("active"));
			Campaign->ForgetZone(QuestId);
		}
		Apply(Context, Cycle.take(Quest, ScriptOf(Context, Quest)));
		++QuestsTaken;
		// LmpTravel.quest_taken: the empty quest world held for a party before goes (CL-402).
		if (auto* Session = UEICoopSessionSubsystem::Get(Context)) Session->LmpQuestTaken(QuestId);
		Say(Context, TEXT("quest_taken"), QuestId);
		Say(Context, TEXT("zone_enabled"), QuestId);
		if (GS && !Q->receiveItems.empty())
		{
			TArray<FString> Items;
			for (const std::string& It : Q->receiveItems) Items.Add(LmpWide(It));
			GS->Receive(Items);
		}
	}
	else if (Action == 2)
	{
		Say(Context, TEXT("quest_canceled"), QuestId);
		if (Campaign) Campaign->SideQuests.Remove(QuestId);
		Apply(Context, Cycle.cancel(ScriptOf(Context, Quest)));
	}
	else
	{
		Say(Context, TEXT("quest_completed"), QuestId);
		if (Campaign) Campaign->SideQuests.Add(QuestId, TEXT("rewarded"));
		if (auto* Mode = Cast<AEIPlayGameMode>(Context->GetWorld()->GetAuthGameMode()); Mode && Q) PayAll(*Mode, Q->money, Q->exp);
		if (GS) GS->SmileParty();
		Apply(Context, Cycle.complete(Quest));
		++QuestsCompleted;
	}
	Publish(Context);
	return true;
}
bool UEILmpSubsystem::QuestFinished(const UObject* Context, const FString& Quest)
{
	if (!bActive) return false;
	Apply(Context, Cycle.finish(LmpNarrow(Quest)));
	return true;
}
void UEILmpSubsystem::PayAll(AEIPlayGameMode& Mode, int32 Money, float Experience)
{
	// SideQuests._lmp_complete: every player in the game, into its own purse (ei::lmp::handInPayees). A
	// disconnected guest's kept hero takes nothing; a guest at its own base takes it on its return.
	// PAR-94b7f79: each player takes its share, the reward divided by the players (game.exe CompleteZone,
	// ei::lmp::handInShare); the whole reward to everyone multiplied the economy by the player count.
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	ei::lmp::HandInPayees Payees;
	if (Session)
	{
		std::vector<long long> Cached, Connected, AtBase;
		for (const auto& Pair : GuestCharacters) Cached.push_back(Pair.Key);
		for (const int64 Owner : Session->ConnectedGuestOwners()) Connected.push_back(Owner);
		for (const int64 Owner : AtPrivateBase) AtBase.push_back(Owner);
		Payees = ei::lmp::handInPayees(Cached, Connected, AtBase);
	}
	const int32 Count = int32(1 + Payees.live.size() + Payees.atBase.size());
	const ei::lmp::HandInShare Share = ei::lmp::handInShare(Money, Experience, Count);
	LastHandInShare = Share.money;
	LastHandInWhole = Money;
	LastHandInExpShare = Share.exp;
	LastHandInExpWhole = Experience;
	if (auto* GS = Mode.GetWorld()->GetGameState<AEIPlayGameState>()) GS->Money += Share.money;
	if (AEIUnit* Hero = AEIPlayGameMode::MainHero(&Mode)) Hero->AwardShare(Share.exp, Experience, Count, "quest");
	if (Session)
	{
		for (const long long Owner : Payees.live) GuestPurse(Owner) += Share.money;
		for (const long long Owner : Payees.atBase)
		{
			ei::lmp::HandInCredit& Credit = BaseCredits.FindOrAdd(Owner);
			Credit.money += Share.money;
			// Store the final share once. applyCredit on return must not invoke the hook again.
			Credit.exp += EIMods::ExperienceShare(&Mode, GuestCharacters.FindChecked(Owner).prototype, true, false,
				Share.exp, Experience, Count, "quest");
		}
		for (AEIUnit* Guest : Session->ConnectedGuestHeroes())
			if (Guest) Guest->AwardShare(Share.exp, Experience, Count, "quest");
		HandInsPaid += int32(Payees.live.size());
		HandInsHeld += int32(Payees.atBase.size());
	}
	SendParties(Mode);
}
bool UEILmpSubsystem::RespawnForDeparture(AEIPlayGameMode& Mode, AEIUnit& Unit, int32& Money,
	int64 Owner, TMap<FString, int32>* Bag, bool bWorldStays)
{
	FLmpDepartureToll Prepared = DepartureToll(Unit, Money, Owner, Bag, UEIGameDataSubsystem::Get(&Mode));
	if (bWorldStays)
	{
		if (!Mode.SpawnLmpBody(Prepared.Body)) return false;
	}
	else Mode.LmpBodiesLeft.Add(MoveTemp(Prepared.Body));
	Money -= Prepared.Toll.moneyLost;
	Unit.ExperienceDebt += Prepared.Toll.debtAdded;
	if (Bag) Bag->Reset();
	Unit.Respawn();
	++BodiesLeft;
	++Tolls;
	return true;
}

bool UEILmpSubsystem::LeaderDied(AEIPlayGameMode& Mode, AEIUnit& Hero)
{
	if (!bActive || Hero.IsAlive()) return false;
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	auto* GS = Mode.GetWorld() ? Mode.GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	const bool bHost = !Mode.Party.IsEmpty() && Mode.Party[0].Get() == &Hero;
	const int64 Owner = bHost ? 0 : Session ? Session->HeroOwner(&Hero) : -1;
	if ((bHost && !GS) || (!bHost && Owner <= 0)) return false;
	// 66f480: the money toll (ROUND(money x LostMoney)) and every find go into a shared object at the death spot,
	// the death penalty is taken, and the party is redeployed at the zone's first exit (WorldServer::Redeploy,
	// entrance 0 in a network game). The same toll and body as a departure's (RespawnForDeparture), now, so the
	// departure finds the hero alive and takes nothing more (CL-416: one toll).
	bool bLeft = false;
	if (bHost)
	{
		int32 Purse = GS->Money;
		bLeft = RespawnForDeparture(Mode, Hero, Purse, 0, &GS->Bag, true);
		GS->Money = Purse;
	}
	else
	{
		if (Session) Session->CancelSwapsForDeparture(Owner);
		bLeft = RespawnForDeparture(Mode, Hero, GuestPurse(Owner), Owner, Session ? Session->LiveBag(Owner) : nullptr, true);
	}
	if (!bLeft) return false;
	FVector Spot;
	if (EILmpWorlds::DeploySpot(Mode, 1, Spot))
	{
		const float Half = Hero.GetCapsuleComponent() ? Hero.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 0.0f;
		Hero.SetActorLocation(Spot + FVector(0, 0, Half + 2.0f), false, nullptr, ETeleportType::TeleportPhysics);
	}
	++LeaderRespawns;
	SendParties(Mode);
	return true;
}

bool UEILmpSubsystem::DetachParty(AEIPlayGameMode& Mode, int64 Owner, AEIUnit& Hero)
{
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	if (!Session || Owner <= 0) return false;
	Session->CancelSwapsForDeparture(Owner);
	return Hero.IsAlive() || RespawnForDeparture(Mode, Hero, GuestPurse(Owner), Owner, Session->LiveBag(Owner), true);
}

void UEILmpSubsystem::BeforeLeaving(AEIPlayGameMode& Mode)
{
	if (!bActive) return;
	if (AEIUnit* Hero = Mode.Party.IsEmpty() ? nullptr : Mode.Party[0].Get(); Hero && !Hero->IsAlive())
		if (auto* GS = Mode.GetWorld()->GetGameState<AEIPlayGameState>())
		{
			int32 Purse = GS->Money;
			RespawnForDeparture(Mode, *Hero, Purse, 0, &GS->Bag, false);
			GS->Money = Purse;
		}
	if (auto* Session = UEICoopSessionSubsystem::Get(&Mode))
		for (AEIUnit* Guest : Session->GuestHeroes())
			if (Guest && !Guest->IsAlive())
			{
				const int64 Owner = Session->HeroOwner(Guest);
				// Session._lmp_respawn: the guest's own money and finds go into its body.
				if (Owner > 0) RespawnForDeparture(Mode, *Guest, GuestPurse(Owner), Owner, Session->LiveBag(Owner), false);
			}
	SendParties(Mode);
}

void UEILmpSubsystem::PrepareDeparture(AEIPlayGameMode& Mode, UEISaveGame& Snapshot) const
{
	if (!bActive) return;
	auto* Data = UEIGameDataSubsystem::Get(&Mode);
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	// Every fallen seat's hero, the host's (owner 0) first: one toll each (LmpTravel._lmp_respawn), on its own purse
	// and its bag with its open swap returns, its body and its risen record in the snapshot (CL-416).
	TArray<TPair<const AEIUnit*, int64>> Fallen;
	if (const AEIUnit* Hero = Mode.Party.IsEmpty() ? nullptr : Mode.Party[0].Get();
		Hero && !Hero->IsAlive() && Mode.GetWorld()->GetGameState<AEIPlayGameState>())
		Fallen.Emplace(Hero, 0);
	if (Session)
		for (const AEIUnit* Guest : Session->GuestHeroes())
			if (const int64 Owner = Guest && !Guest->IsAlive() ? Session->HeroOwner(Guest) : 0; Owner > 0) Fallen.Emplace(Guest, Owner);
	for (const auto& [Hero, Owner] : Fallen)
	{
		// The host's purse and bag are the snapshot's (its caller already added the host's swap returns,
		// AddSwapReturnsToSave); a guest's are its own purse and its live bag, projected the same way.
		TMap<FString, int32> GuestBag;
		if (Owner > 0)
		{
			if (const TMap<FString, int32>* LiveBag = Session->LiveBag(Owner)) GuestBag = *LiveBag;
			Session->AddSwapReturnsToBag(Owner, GuestBag);
		}
		TMap<FString, int32>& Bag = Owner > 0 ? GuestBag : Snapshot.Bag;
		const FLmpDepartureToll Prepared = DepartureToll(*Hero, Owner > 0 ? PurseOf(Owner) : Snapshot.Money, Owner, &Bag, Data);
		Snapshot.LmpBodies.Add(Prepared.Body);
		if (Snapshot.Units.IsValidIndex(Hero->SpawnIndex)) EICoopSessionCharacter::ProjectFullRespawn(*Hero, Prepared.Toll.debtAdded, Snapshot.Units[Hero->SpawnIndex]);
		if (Owner > 0) continue;
		// The host's own record is the snapshot's money, bag, party and variables (a guest's live on its seat).
		Snapshot.Money -= Prepared.Toll.moneyLost;
		Snapshot.Bag.Reset();
		if (!Snapshot.Party.IsEmpty()) EICoopSessionCharacter::ProjectFullRespawn(*Hero, Prepared.Toll.debtAdded, Snapshot.Party[0]);
		if (Hero->MercNumber >= 0) Snapshot.ScriptVars.Add(FString::Printf(TEXT("adeadn%d"), Hero->MercNumber), 0.0f);
	}
}
bool UEILmpSubsystem::MayLoot(const UObject* Context, const AEIUnit* Corpse, const AEIUnit* Looter)
{
	if (!Corpse || Corpse->LmpBodyOwner < 0) return true;
	const auto* Session = Looter ? UEICoopSessionSubsystem::Get(Context) : nullptr;
	const int64 Guest = Session ? Session->HeroOwner(Looter) : -1;
	// A hero with no entry here is the host's own (its own hero or companion).
	return ei::lmp::bodyLootable(Corpse->LmpBodyOwner, Guest > 0 ? Guest : 0);
}
void UEILmpSubsystem::TakeBodyMoney(const UObject* Context, int64 Owner, TArray<FString>& Loot)
{
	// CoopProgress.with_purse in take_loot: a guest's lost money comes back to its own purse.
	++BodiesLooted;
	if (Owner <= 0) return;
	int32 Money = 0;
	for (int32 I = Loot.Num() - 1; I >= 0; --I)
	{
		const ei::play::Stack St = ei::play::parseStack(TCHAR_TO_UTF8(*Loot[I]));
		if (St.id != "money") continue;
		Money += St.count;
		Loot.RemoveAt(I);
	}
	GuestPurse(Owner) += Money;
	if (auto* Session = UEICoopSessionSubsystem::Get(Context); Session && Money > 0)
	{
		FEICoopGuestEvent Event;
		Event.Kind = EEICoopGuestEvent::Received;
		Event.Number = Money;
		Session->BroadcastGuests(Event, Owner);
	}
}
FString UEILmpSubsystem::QuestForMob(const UObject* Context, const FString& Mob) const
{
	// Session._construct_world: a quest zone is its .mpr with its -LMP .mob and the quest's own.
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	const bool bGuest = World && World->GetNetMode() == NM_Client;
	const FString Quest = LmpWide(ei::lmp::overlayQuest(bGuest, Cycle.quest, LmpNarrow(KnownQuest)));
	if (!bActive || Quest.IsEmpty()) return FString();
	auto* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen()) return FString();
	const ei::daylight::Campaign C = ei::daylight::parseCampaign(Data->Game().text("map.txt"));
	const ei::daylight::Zone* Z = C.zone(LmpNarrow(Quest));
	return Z && LmpWide(Z->mob).Equals(Mob, ESearchCase::IgnoreCase) ? Quest : FString();
}
void UEILmpSubsystem::TickFrame(UWorld* World)
{
	// CL-704: the core ticker runs once after all early steps, with only the final slice.
	Tick(World, UEIGameEngine::ShownFrameSeconds());
}

void UEILmpSubsystem::Tick(UWorld* World, float DeltaSeconds)
{
	if (!World || World->GetNetMode() == NM_Client) return;
	// LmpTravel.physics: every held zone with its players ticks with the session's frame. Outside LMP too: the
	// campaign's base a guest visits alone (GitHub #314).
	for (const auto& Held : HeldWorlds)
		if (Held.Value && !World->IsPaused()) EILmpWorlds::Step(*Held.Value, DeltaSeconds);
	TMap<FString, bool> Releases = MoveTemp(PendingReleases);
	PendingReleases.Reset();
	for (const auto& Release : Releases) ReleaseHeldWorld(Release.Key, Release.Value);
	// Session._mp_tick: about every 50-99 s, the party back to its file.
	if (!bActive) return;
	if ((Resend -= DeltaSeconds) > 0) return;
	Resend = FMath::FRandRange(50.0f, 99.0f);
	if (auto* Mode = Cast<AEIPlayGameMode>(World->GetAuthGameMode())) SendParties(*Mode);
}
UWorld* UEILmpSubsystem::EnsureHeldWorld(const FString& Zone, FString& Error, UEISaveGame* Stored, bool bFrozen)
{
	const FString Key = Zone.ToLower();
	PendingReleases.Remove(Key);
	if (UWorld* Have = HeldWorld(Key)) return Have;
	UWorld* World = Stored ? EILmpWorlds::CreateStored(*GetGameInstance(), Key, *Stored, bFrozen, Error)
		: EILmpWorlds::Create(*GetGameInstance(), Key, Error);
	if (!World) return nullptr;
	HeldWorlds.Add(Key, World);
	if (Stored) StoredWorlds.Add(Key);
	return World;
}
UWorld* UEILmpSubsystem::HeldWorld(const FString& Zone) const
{
	UWorld* const* Have = HeldWorlds.Find(Zone.ToLower());
	return Have ? *Have : nullptr;
}
void UEILmpSubsystem::ReleaseHeldWorld(const FString& Zone, bool bPersist)
{
	const FString Key = Zone.ToLower();
	UWorld* World = HeldWorld(Key);
	// Godot lmp_travel.gd _drop_world(zone, persist): the zone as it is goes to the campaign before it goes.
	if (World && bPersist && !EILmpWorlds::Persist(*World))
		UE_LOG(LogTemp, Warning, TEXT("GitHub #314: the held %s could not be stored"), *Key);
	if (auto* Session = GetGameInstance()->GetSubsystem<UEICoopSessionSubsystem>()) Session->ReleaseHeldGameplay(Key);
	HeldWorlds.Remove(Key);
	StoredWorlds.Remove(Key);
	PendingReleases.Remove(Key);
	EILmpWorlds::Release(World);
}
void UEILmpSubsystem::ReleaseHeldWorldLater(const FString& Zone, bool bPersist)
{
	const FString Key = Zone.ToLower();
	if (HeldWorlds.Contains(Key)) PendingReleases.FindOrAdd(Key) |= bPersist;
}
void UEILmpSubsystem::ReleaseHeldWorlds()
{
	TArray<FString> Zones;
	HeldWorlds.GetKeys(Zones);
	for (const FString& Zone : Zones) ReleaseHeldWorld(Zone, StoredWorlds.Contains(Zone));
}
namespace
{
// Session._mp_send(idx) (game/src/game/session.gd:701): one seat's party record, the host's (Owner 0, to its file)
// and each guest's (to its client, and when it departs for its own base) alike: the hero, that seat's purse and its
// live bag with what that seat's open swap holds of it. A seat supplies only its own purse and bag; without a live
// bag the record keeps the one its character brought. CL-400: the host's copy read its bag without the escrow, so
// an item in its open offer was missing from its .mp file while a guest's was kept.
void ReadSeatCharacter(const UEILmpSubsystem& Lmp, const UEICoopSessionSubsystem* Session, int64 Owner,
	const AEIUnit& Hero, int32 Money, const TMap<FString, int32>* LiveBag, ei::lmp::Character& C)
{
	FEISavedUnit Saved;
	Hero.SaveState(Saved);
	Lmp.ReadRecord(Saved, Money, C);
	if (!LiveBag) return;
	TMap<FString, int32> Bag = *LiveBag;
	// The escrow is projected, not moved: a withdrawal or trade leaves its bag, and the next record reads that.
	if (Session) Session->AddSwapReturnsToBag(Owner, Bag);
	UEILmpSubsystem::ReadBag(Bag, C);
}
}
bool UEILmpSubsystem::SaveHostCharacter(AEIPlayGameMode& Mode)
{
	const auto* GS = Mode.GetWorld()->GetGameState<AEIPlayGameState>();
	const AEIUnit* Hero = Mode.Party.IsEmpty() ? nullptr : Mode.Party[0].Get();
	if (!Hero || !GS || HostFile.IsEmpty()) return false;
	ReadSeatCharacter(*this, UEICoopSessionSubsystem::Get(&Mode), 0, *Hero, GS->Money, &GS->Bag, HostCharacter);
	if (!SaveCharacter(HostFile, HostCharacter)) return false;
	++PartiesSaved;
	return true;
}
void UEILmpSubsystem::SendParties(AEIPlayGameMode& Mode)
{
	// Session._mp_send: the server's copy to each client, the host's own to its file.
	if (!bActive) return;
	SendParty(Mode, 0);
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	if (!Session) return;
	for (auto It = Mode.GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = Cast<AEICoopSessionPlayerController>(It->Get());
		int64 Owner = -1;
		if (PC && !PC->IsLocalController() && Session->ReadOwner(PC, Owner) && Owner > 0) SendParty(Mode, Owner);
	}
}
void UEILmpSubsystem::SendParty(AEIPlayGameMode& Mode, int64 Owner)
{
	if (!bActive) return;
	if (Owner == 0)
	{
		SaveHostCharacter(Mode);
		return;
	}
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	if (!Session || Owner < 0) return;
	for (auto It = Mode.GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = Cast<AEICoopSessionPlayerController>(It->Get());
		int64 PeerOwner = -1;
		if (!PC || PC->IsLocalController() || !Session->ReadOwner(PC, PeerOwner) || PeerOwner != Owner) continue;
		ei::lmp::Character* C = GuestCharacters.Find(Owner);
		if (!C) continue;
		for (AEIUnit* Guest : Session->GuestHeroes())
			if (Guest && Session->HeroOwner(Guest) == Owner)
				ReadSeatCharacter(*this, Session, Owner, *Guest, GuestPurse(Owner), Session->LiveBag(Owner), *C);
		if (auto* Link = PC->FindComponentByClass<UEILmpLink>())
		{
			Link->ClientParty(ToJson(*C));
			++PartiesSent;
		}
	}
}

// ---------------------------------------------------------------- characters
FString UEILmpSubsystem::Directory() const {return FPaths::GetPath(EIOptions::Path()) / TEXT("mp");}
TArray<UEILmpSubsystem::FFile> UEILmpSubsystem::Characters() const
{
	if (bFilesCached) return CachedFiles;
	TArray<FFile> Out;
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *Directory(), TEXT("*.mp"));
	Files.Sort([](const FString& A, const FString& B) {return A.ToLower() < B.ToLower();});
	for (const FString& F : Files)
	{
		FString Text;
		FFile Row;
		if (FFileHelper::LoadFileToString(Text, *(Directory() / F)) && FromJson(Text, Row.C))
		{
			Row.File = F;
			Out.Add(MoveTemp(Row));
		}
	}
	CachedFiles = Out;
	bFilesCached = true;
	return Out;
}
FString UEILmpSubsystem::NewFileName() const
{
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *Directory(), TEXT("*.mp"));
	std::vector<std::string> Names;
	for (const FString& F : Files) Names.push_back(LmpNarrow(F));
	return FString::Printf(TEXT("%d.mp"), ei::lmp::nextFileNumber(Names));
}
bool UEILmpSubsystem::SaveCharacter(const FString& File, const ei::lmp::Character& C) const
{
	IFileManager::Get().MakeDirectory(*Directory(), true);
	bFilesCached = false;
	// MpCharacter.save_file: never a half-written character.
	const FString Target = Directory() / File, Temp = Directory() / TEXT("temp.tmp");
	if (!FFileHelper::SaveStringToFile(ToJson(C), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) return false;
	return IFileManager::Get().Move(*Target, *Temp, true, true);
}
void UEILmpSubsystem::DeleteCharacter(const FString& File)
{
	IFileManager::Get().Delete(*(Directory() / File));
	bFilesCached = bSelectedCached = false;
	if (SelectedFile() == File || SelectedFile().IsEmpty()) SelectCharacter(FString());
}
void UEILmpSubsystem::SelectCharacter(const FString& File)
{
	IFileManager::Get().MakeDirectory(*Directory(), true);
	CachedSelected = File;
	bSelectedCached = true;
	FFileHelper::SaveStringToFile(File, *(Directory() / TEXT("selected.cfg")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
FString UEILmpSubsystem::SelectedFile() const
{
	if (bSelectedCached) return CachedSelected;
	FString File;
	FFileHelper::LoadFileToString(File, *(Directory() / TEXT("selected.cfg")));
	File.TrimStartAndEndInline();
	CachedSelected = !File.IsEmpty() && IFileManager::Get().FileExists(*(Directory() / File)) ? File : FString();
	bSelectedCached = true;
	return CachedSelected;
}
bool UEILmpSubsystem::SelectedCharacter(ei::lmp::Character& Out) const
{
	const FString File = SelectedFile();
	for (const FFile& Row : Characters())
		if (Row.File == File)
		{
			Out = Row.C;
			return true;
		}
	return false;
}
TArray<FString> UEILmpSubsystem::Faces(bool bFemale) const
{
	// MpCharacter.faces: NPC rows whose race model is unhuma or unhufe, byte sort, female reversed.
	TArray<FString> Out;
	auto* Data = LmpData(GetGameInstance());
	if (!Data || !Data->IsOpen() || !Data->Game().db) return Out;
	const ei::Database& Db = *Data->Game().db;
	std::vector<std::string> Names;
	for (const ei::DbRow& Npc : Db.table("npcs"))
	{
		const std::string Name = ei::coopcharacter::text(Npc, "name");
		const ei::DbRow* Proto = Db.find("monster_prototypes", Name);
		const ei::DbRow* Race = Proto ? Db.find("race_models", ei::coopcharacter::text(*Proto, "base_race")) : nullptr;
		if (Race && ei::lmp::lowerOf(ei::coopcharacter::text(*Race, "mask")) == (bFemale ? "unhufe" : "unhuma")) Names.push_back(Name);
	}
	std::sort(Names.begin(), Names.end());
	if (bFemale) std::reverse(Names.begin(), Names.end());
	for (const std::string& N : Names) Out.Add(LmpWide(N));
	return Out;
}
TArray<FString> UEILmpSubsystem::Voices(bool bFemale) const
{
	TArray<FString> Out;
	auto* Data = LmpData(GetGameInstance());
	if (!Data || !Data->IsOpen() || !Data->Game().db) return Out;
	const ei::Database& Db = *Data->Game().db;
	for (const ei::DbRow& Npc : Db.table("npcs"))
	{
		const auto* Voice = ei::coopcharacter::field(Npc, "voice");
		if (!Voice || Voice->n == 0) continue;
		const std::string Name = ei::coopcharacter::text(Npc, "name");
		const ei::DbRow* Proto = Db.find("monster_prototypes", Name);
		const ei::DbRow* Race = Proto ? Db.find("race_models", ei::coopcharacter::text(*Proto, "base_race")) : nullptr;
		if (Race && ei::lmp::lowerOf(ei::coopcharacter::text(*Race, "mask")) == (bFemale ? "unhufe" : "unhuma")) Out.Add(LmpWide(Name));
	}
	return Out;
}
bool UEILmpSubsystem::NewCharacter(const FString& Prototype, ei::lmp::Character& Out) const
{
	auto* Data = LmpData(GetGameInstance());
	if (!Data || !Data->IsOpen() || !Data->Game().db) return false;
	const std::string P = LmpNarrow(Prototype);
	const ei::Database& Db = *Data->Game().db;
	if (!ei::lmp::create(P, Db.find("monster_prototypes", P), Db.find("npcs", P), Out)) return false;
	if (EIMods::HasFormula("lmp_character_attributes"))
	{
		auto Rules = Out.attributes.table();
		if (!EIMods::TableFormula(this, "lmp_character_attributes", Rules, {}, "original_multiplayer",
			[](auto& V) { return ei::lmp::AttributeRules{}.read(V); })) return false;
		Out.attributes.read(Rules);
		Out.str = Out.dex = Out.intel = Out.attributes.initial;
		ei::lmp::reshape(Out);
	}
	const TArray<FString> V = Voices(Faces(true).Contains(Prototype));
	Out.voice = V.IsEmpty() ? std::string() : LmpNarrow(V[0]);
	return true;
}
FString UEILmpSubsystem::Title(const ei::lmp::Character& C) const {return LmpWide(ei::lmp::fullName(C.name, C.clan));}
FString UEILmpSubsystem::ToJson(const ei::lmp::Character& C)
{
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
	J->SetStringField(TEXT("magic"), TEXT("EIMP"));
	J->SetNumberField(TEXT("version"), 1);
	J->SetStringField(TEXT("prototype"), LmpWide(C.prototype));
	J->SetStringField(TEXT("name"), LmpWide(C.name));
	J->SetStringField(TEXT("clan"), LmpWide(C.clan));
	J->SetStringField(TEXT("voice"), LmpWide(C.voice));
	J->SetArrayField(TEXT("armors"), LmpJsonList(C.armors));
	J->SetArrayField(TEXT("weapons"), LmpJsonList(C.weapons));
	J->SetArrayField(TEXT("quick"), LmpJsonList(C.quick));
	J->SetArrayField(TEXT("spells"), LmpJsonList(C.spells));
	J->SetArrayField(TEXT("perks"), LmpJsonList(C.perks));
	TArray<TSharedPtr<FJsonValue>> Bag;
	for (const auto& [Id, Count] : C.bag)
	{
		TSharedRef<FJsonObject> Stack = MakeShared<FJsonObject>();
		Stack->SetStringField(TEXT("id"), LmpWide(Id));
		Stack->SetNumberField(TEXT("count"), Count);
		Bag.Add(MakeShared<FJsonValueObject>(Stack));
	}
	J->SetArrayField(TEXT("bag"), Bag);
	TArray<TSharedPtr<FJsonValue>> Skills;
	for (int32 V : C.skills) Skills.Add(MakeShared<FJsonValueNumber>(V));
	J->SetArrayField(TEXT("skills"), Skills);
	if (C.extraSkills.size() == 3)
	{
		TArray<TSharedPtr<FJsonValue>> Extra;
		for (uint8 V : C.extraSkills) Extra.Add(MakeShared<FJsonValueNumber>(V));
		J->SetArrayField(TEXT("extra_skills"), Extra);
	}
	J->SetNumberField(TEXT("str"), C.str);
	J->SetNumberField(TEXT("dex"), C.dex);
	J->SetNumberField(TEXT("int"), C.intel);
	J->SetNumberField(TEXT("money"), C.money);
	J->SetNumberField(TEXT("exp"), C.exp);
	J->SetNumberField(TEXT("exp_total"), C.expTotal);
	J->SetNumberField(TEXT("exp_debt"), C.debt);
	J->SetNumberField(TEXT("fat"), C.fat);
	J->SetNumberField(TEXT("muscle"), C.muscle);
	J->SetNumberField(TEXT("height"), C.height);
	FString Text;
	FJsonSerializer::Serialize(J, TJsonWriterFactory<>::Create(&Text));
	return Text;
}
bool UEILmpSubsystem::FromJson(const FString& Text, ei::lmp::Character& Out)
{
	TSharedPtr<FJsonObject> J;
	if (Text.Len() > 262144 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), J) || !J.IsValid()) return false;
	FString Magic;
	if (!J->TryGetStringField(TEXT("magic"), Magic) || Magic != TEXT("EIMP")) return false;
	ei::lmp::Character C;
	FString S;
	if (J->TryGetStringField(TEXT("prototype"), S)) C.prototype = LmpNarrow(S);
	if (J->TryGetStringField(TEXT("name"), S)) C.name = LmpNarrow(S);
	if (J->TryGetStringField(TEXT("clan"), S)) C.clan = LmpNarrow(S);
	if (J->TryGetStringField(TEXT("voice"), S)) C.voice = LmpNarrow(S);
	C.armors = LmpListFrom(J, TEXT("armors"), 16);
	C.weapons = LmpListFrom(J, TEXT("weapons"), 4);
	C.quick = LmpListFrom(J, TEXT("quick"), 32);
	C.spells = LmpListFrom(J, TEXT("spells"));
	C.perks = LmpListFrom(J, TEXT("perks"), 256);
	const TArray<TSharedPtr<FJsonValue>>* BagRows = nullptr;
	if (J->TryGetArrayField(TEXT("bag"), BagRows))
		for (const auto& V : *BagRows)
		{
			const TSharedPtr<FJsonObject>* Stack = nullptr;
			FString Id;
			double Count = 0;
			if (int32(C.bag.size()) >= LmpBagStacks || !V.IsValid() || !V->TryGetObject(Stack) || !(*Stack)->TryGetStringField(TEXT("id"), Id)
				|| Id.IsEmpty() || Id.Len() > 128 || !(*Stack)->TryGetNumberField(TEXT("count"), Count) || !(Count >= 1.0)) continue;
			C.bag.emplace_back(LmpNarrow(Id), int32(FMath::Min(Count, double(LmpBagCount))));
		}
	const TArray<TSharedPtr<FJsonValue>>* Skills = nullptr;
	if (J->TryGetArrayField(TEXT("skills"), Skills))
		for (int32 I = 0; I < Skills->Num() && I < int32(C.skills.size()); ++I) C.skills[size_t(I)] = FMath::Clamp(int32((*Skills)[I]->AsNumber()), 0, 1000);
	if (J->TryGetArrayField(TEXT("extra_skills"), Skills) && Skills->Num() == 3)
		for (const auto& Value : *Skills)
		{
			double Level = 0;
			if (!Value.IsValid() || !Value->TryGetNumber(Level) || !(Level >= 0 && Level <= 255) || Level != int32(Level))
			{
				C.extraSkills.clear();
				break;
			}
			C.extraSkills.push_back(uint8(Level));
		}
	double N = 0;
	if (J->TryGetNumberField(TEXT("str"), N)) C.str = int32(N);
	if (J->TryGetNumberField(TEXT("dex"), N)) C.dex = int32(N);
	if (J->TryGetNumberField(TEXT("int"), N)) C.intel = int32(N);
	if (J->TryGetNumberField(TEXT("money"), N)) C.money = int32(N);
	if (J->TryGetNumberField(TEXT("exp"), N)) C.exp = float(N);
	if (J->TryGetNumberField(TEXT("exp_total"), N)) C.expTotal = float(N);
	if (J->TryGetNumberField(TEXT("exp_debt"), N)) C.debt = float(N);
	if (J->TryGetNumberField(TEXT("fat"), N)) C.fat = float(N);
	if (J->TryGetNumberField(TEXT("muscle"), N)) C.muscle = float(N);
	if (J->TryGetNumberField(TEXT("height"), N)) C.height = float(N);
	if (C.prototype.empty()) return false;
	Out = MoveTemp(C);
	return true;
}
bool UEILmpSubsystem::MakeRecord(const ei::lmp::Character& C, FEISavedUnit& Out, FString& Error) const
{
	auto* Data = LmpData(GetGameInstance());
	if (!Data || !Data->IsOpen() || !Data->Game().db) {Error = TEXT("character_data_closed"); return false;}
	const ei::Database& Db = *Data->Game().db;
	const ei::DbRow* Npc = Db.find("npcs", C.prototype);
	if (!Npc || !Db.find("monster_prototypes", C.prototype)) {Error = TEXT("character_data_missing"); return false;}
	const FString Prototype = LmpWide(C.prototype);
	ei::play::Training T;
	T.skills = C.skills;
	T.perks = C.perks;
	T.str = C.str - int32(ei::coopcharacter::number(*Npc, "str", 25));
	T.dex = C.dex - int32(ei::coopcharacter::number(*Npc, "dex", 25));
	T.intel = C.intel - int32(ei::coopcharacter::number(*Npc, "int", 25));
	const auto Strings = [](const std::vector<std::string>& In) {TArray<FString> S;for (const std::string& V : In) S.Add(LmpWide(V));return S;};
	FEISavedUnit R;
	LmpUnpackGear(Db, C.armors, R.Armors, R.ArmorWear);
	LmpUnpackGear(Db, C.weapons, R.Weapons, R.WeaponWear);
	const FEIUnitStats Stats = Data->UnitStats(Prototype, true, nullptr, &R.Armors, &R.Weapons, &T);
	if (!Stats.bFound || !Stats.bCharacter || Stats.Figure.IsEmpty() || !FMath::IsFinite(Stats.MaxHP) || Stats.MaxHP <= 0) {Error = TEXT("character_stats_invalid"); return false;}
	R.Prototype = Prototype;
	// mp_character.gd: the chosen voice, an NPC with its own prototype (the original's deployed voice index).
	if (!C.voice.empty() && Db.find("npcs", C.voice) && Db.find("monster_prototypes", C.voice)) R.Voice = LmpWide(C.voice);
	R.MobName = LmpWide(ei::lmp::fullName(C.name, C.clan));
	R.LookTemplate = Stats.Figure;
	R.LookComplexion = FVector(C.fat, C.muscle, C.height);
	R.Build = R.LookComplexion;
	R.Side = 0;
	R.bGear = true;
	EIUnitView::SetSavedName(R, R.MobName, {ei::unitview::NameKind::Literal, LmpNarrow(R.MobName)});
	R.QuickItems = Strings(C.quick);
	R.bItems = true;
	R.Spells = Strings(C.spells);
	R.bSpells = true;
	for (int32 Skill : T.skills) R.Skills.Add(Skill);
	if (C.extraSkills.size() == 3) R.ExtraSkills.Append(C.extraSkills.data(), 3);
	R.TrainedPerks = Strings(C.perks);
	R.Grants = {T.str, T.dex, T.intel};
	R.Experience = C.exp;
	R.TotalExperience = C.expTotal;
	R.ExperienceDebt = C.debt;
	R.MaxHP = R.HP = Stats.MaxHP;
	R.MaxMana = R.Mana = Stats.MaxMana;
	for (int32 I = 0; I < 6; ++I)
	{
		R.PartFractions.Add(1);
		R.PartStates.Add(0);
	}
	Out = MoveTemp(R);
	return true;
}
void UEILmpSubsystem::ReadRecord(const FEISavedUnit& Saved, int32 Money, ei::lmp::Character& C) const
{
	const auto Strings = [](const TArray<FString>& In) {std::vector<std::string> S;for (const FString& V : In) S.push_back(LmpNarrow(V));return S;};
	C.armors = EIUnreal::PackWornItems(Saved.Armors, Saved.ArmorWear);
	C.weapons = EIUnreal::PackWornItems(Saved.Weapons, Saved.WeaponWear);
	C.quick = Strings(Saved.QuickItems);
	C.spells = Strings(Saved.Spells);
	C.perks = Strings(Saved.TrainedPerks);
	for (int32 I = 0; I < Saved.Skills.Num() && I < int32(C.skills.size()); ++I) C.skills[size_t(I)] = Saved.Skills[I];
	C.extraSkills.clear();
	if (Saved.ExtraSkills.Num() == 3) C.extraSkills.assign(Saved.ExtraSkills.GetData(), Saved.ExtraSkills.GetData() + 3);
	auto* Data = LmpData(GetGameInstance());
	const ei::DbRow* Npc = Data && Data->IsOpen() && Data->Game().db ? Data->Game().db->find("npcs", C.prototype) : nullptr;
	if (Npc && Saved.Grants.Num() == 3)
	{
		C.str = Saved.Grants[0] + int32(ei::coopcharacter::number(*Npc, "str", 25));
		C.dex = Saved.Grants[1] + int32(ei::coopcharacter::number(*Npc, "dex", 25));
		C.intel = Saved.Grants[2] + int32(ei::coopcharacter::number(*Npc, "int", 25));
	}
	C.exp = Saved.Experience;
	C.expTotal = Saved.TotalExperience;
	C.debt = Saved.ExperienceDebt;
	C.money = Money;
}
void UEILmpSubsystem::ReadBag(const TMap<FString, int32>& Bag, ei::lmp::Character& C)
{
	C.bag.clear();
	for (const TPair<FString, int32>& Item : Bag)
		if (Item.Value > 0 && int32(C.bag.size()) < LmpBagStacks) C.bag.emplace_back(LmpNarrow(Item.Key), FMath::Min(Item.Value, LmpBagCount));
	std::sort(C.bag.begin(), C.bag.end());
}
TMap<FString, int32> UEILmpSubsystem::BagOf(const ei::lmp::Character& C)
{
	TMap<FString, int32> Bag;
	for (const auto& [Id, Count] : C.bag)
		if (Count > 0) Bag.FindOrAdd(LmpWide(Id)) += Count;
	return Bag;
}
void UEILmpSubsystem::ReceiveCharacter(AEICoopSessionPlayerController* From, const FString& Json)
{
	if (From && Json.Len() <= 262144) Waiting.Add(From, Json);
}
bool UEILmpSubsystem::TakeGuestRecord(AEICoopSessionPlayerController* Controller, int64 Owner, FEISavedUnit& Out)
{
	const FString* Json = Waiting.Find(Controller);
	ei::lmp::Character C;
	if (!Json || !FromJson(*Json, C)) return false;
	// Accept the same bounded character file used for a new local multiplayer hero.
	const TArray<FString> Male = Faces(false), Female = Faces(true);
	const auto IsFace = [&](const std::string& P) {const FString W = LmpWide(P);return Male.Contains(W) || Female.Contains(W);};
	FString Error;
	if (!ei::lmp::accept(C, IsFace)) return false;
	// A hand-in paid while this guest was at its own base (AUD-13463fe).
	if (AtPrivateBase.Contains(Owner))
		if (const ei::lmp::HandInCredit* Credit = BaseCredits.Find(Owner)) ei::lmp::applyCredit(C, *Credit);
	if (!MakeRecord(C, Out, Error)) return false;
	BaseCredits.Remove(Owner);
	GuestCharacters.Add(Owner, C);
	Purses.Add(Owner, C.money);
	if (auto* Session = GetGameInstance()->GetSubsystem<UEICoopSessionSubsystem>())
	{
		// The host owns the bag through an ordinary reconnect. In a private base
		// the guest hosts its own transactions until its next admission here.
		const bool bBringBag = !Session->LiveBag(Owner) || AtPrivateBase.Contains(Owner);
		Session->AdoptLmpPurse(Owner, C.money);
		if (bBringBag)
			if (TMap<FString, int32>* Bag = Session->LiveBag(Owner)) *Bag = BagOf(C);
		AtPrivateBase.Remove(Owner);
	}
	return true;
}
int32 UEILmpSubsystem::PurseOf(int64 Owner) const
{
	auto* Session = GetGameInstance()->GetSubsystem<UEICoopSessionSubsystem>();
	if (const int32* Live = Session ? Session->LiveMoney(Owner) : nullptr) return *Live;
	return Purses.FindRef(Owner);
}
int32& UEILmpSubsystem::GuestPurse(int64 Owner)
{
	auto* Session = GetGameInstance()->GetSubsystem<UEICoopSessionSubsystem>();
	if (int32* Live = Session ? Session->LiveMoney(Owner) : nullptr) return *Live;
	return Purses.FindOrAdd(Owner);
}
void UEILmpSubsystem::ReceiveParty(const FString& Json)
{
	// Session._rpc_mp_party: the server's copy, written to this character's file.
	ei::lmp::Character C;
	const FString File = SelectedFile();
	if (bActive && !File.IsEmpty() && FromJson(Json, C) && SaveCharacter(File, C)) ++PartiesSaved;
}
ei::lmp::Departure UEILmpSubsystem::HostDeparture(const AEIPlayGameMode& Mode, const FString& To) const
{
	ei::lmp::DepartureCase C;
	C.host = true;
	C.away = Away.IsSet();
	const auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	// Registered guests hold the host here, fallen ones too: a fallen hero rises again or its player leaves
	// through its menu. Only connected players count: lmp_travel.gd disconnect_player detaches a leaving
	// player's party, so a hero kept for its player's return does not hold the host in the quest.
	if (Session)
		// LmpTravel.host_can_leave: the quest world's registered players. A dead unit does not remove its
		// connection; a player sent away or disconnected does (AUD-a985b71).
		for (const AEIUnit* Guest : Session->ConnectedGuestHeroes())
			if (Guest && !Departed.Contains(Session->GuestOwnerOf(Guest))) ++C.guestsHere;
	C.here = LmpNarrow(Mode.CurrentZone);
	C.to = LmpNarrow(To);
	C.base = Cycle.base;
	return ei::lmp::departure(C);
}
bool UEILmpSubsystem::GuestReturnsToBase(const AEIPlayGameMode& Mode, const FString& Target) const
{
	ei::lmp::DepartureCase C;
	C.host = false;
	C.here = LmpNarrow(Mode.CurrentZone);
	C.to = LmpNarrow(Route(Target));
	C.base = Cycle.base;
	return bActive && ei::lmp::departure(C) == ei::lmp::Departure::AwayToBase;
}
bool UEILmpSubsystem::GuestGoesAlone(const AEIPlayGameMode& Mode, const FString& Target) const
{
	ei::lmp::DepartureCase C;
	C.host = false;
	C.here = LmpNarrow(Mode.CurrentZone);
	C.to = LmpNarrow(Route(Target));
	C.base = Cycle.base;
	return bActive && !Away.IsSet() && ei::lmp::departure(C) == ei::lmp::Departure::Independent;
}
bool UEILmpSubsystem::GuestDeparts(AEIPlayGameMode& Mode, int64 Owner, AEIUnit& Hero)
{
	if (!bActive || Owner <= 0) return false;
	// Sent once: the guest disconnects itself when the message arrives.
	if (Departed.Contains(Owner)) return true;
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	ei::lmp::Character* Ch = GuestCharacters.Find(Owner);
	if (!Session || !Ch) return false;
	for (auto It = Mode.GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = Cast<AEICoopSessionPlayerController>(It->Get());
		int64 Of = -1;
		if (!PC || PC->IsLocalController() || !Session->ReadOwner(PC, Of) || Of != Owner) continue;
		auto* Link = PC->FindComponentByClass<UEILmpLink>();
		if (!Link) return false;
		if (!DetachParty(Mode, Owner, Hero)) return false;
		ReadSeatCharacter(*this, Session, Owner, Hero, GuestPurse(Owner), Session->LiveBag(Owner), *Ch);
		Link->ClientParty(ToJson(*Ch));
		++PartiesSent;
		Link->ClientAway(LmpWide(Cycle.base), LmpWide(Cycle.quest));
		Departed.Add(Owner);
		++AwaySent;
		return true;
	}
	return false;
}
bool UEILmpSubsystem::TakeDeparted(int64 Owner)
{
	if (!Departed.Remove(Owner)) return false;
	AtPrivateBase.Add(Owner);
	return true;
}
void UEILmpSubsystem::ReceiveAway(const FString& Base, const FString& Quest)
{
	auto* Frontend = GetGameInstance()->GetSubsystem<UEICoopFrontend>();
	if (!bActive || !Frontend || !Bases().Contains(Base)) return;
	Away = FAway{Frontend->Address, Frontend->JoinPassword, Base, Quest};
	BaseChoice = Base;
	++AwayBegun;
	Frontend->BeginAwayBase();
}
void UEILmpSubsystem::Rejoin(AEIPlayGameMode& Mode)
{
	auto* Frontend = GetGameInstance()->GetSubsystem<UEICoopFrontend>();
	if (!Away.IsSet() || PrivateBaseSnapshot || !Frontend) return;
	if (SaveHostCharacter(Mode)) PrivateBaseSnapshot = Mode.CapturePrivateBase();
	if (!PrivateBaseSnapshot)
	{
		Frontend->Notice(EIText::T(TEXT("Could not save the game.")));
		return;
	}
	++Rejoins;
	Frontend->BeginRejoin(Away->Address, Away->Password);
}
void UEILmpSubsystem::CompleteRejoin()
{
	Away.Reset();
	PrivateBaseSnapshot = nullptr;
}
UEISaveGame* UEILmpSubsystem::TakePrivateBaseSnapshot()
{
	auto* Frontend = GetGameInstance()->GetSubsystem<UEICoopFrontend>();
	if (!Away.IsSet() || !PrivateBaseSnapshot || !Frontend || !Frontend->LocalOnly()) return nullptr;
	UEISaveGame* Scene = PrivateBaseSnapshot;
	PrivateBaseSnapshot = nullptr;
	bWorldBegun = true;  // The restored world already contains its base scripts and trader.
	++PrivateBaseRestores;
	return Scene;
}
void UEILmpSubsystem::ReceiveState(const FString& Base, const FString& Quest)
{
	LastBase = Base;
	KnownQuest = Quest;
}
bool UEILmpSubsystem::ShapeHero(FEIUnitSpawn& Hero, const FEISavedUnit* Saved) const
{
	if (!bActive) return false;
	FEISavedUnit Fresh;
	FString Error;
	if (!Saved && !MakeRecord(HostCharacter, Fresh, Error)) return false;
	const FEISavedUnit& R = Saved ? *Saved : Fresh;
	Hero.Prototype = R.Prototype;
	Hero.Voice = R.Voice;
	Hero.Name = R.MobName;
	Hero.Template = R.LookTemplate;
	Hero.Complexion = R.LookComplexion;
	Hero.bHasArmors = Hero.bHasWeapons = true;
	Hero.Armors = R.Armors;
	Hero.Weapons = R.Weapons;
	Hero.QuickItems = R.QuickItems;
	return true;
}
void UEILmpSubsystem::HeroSpawned(AEIPlayGameMode& Mode, AEIUnit& Unit, bool bArrival)
{
	if (!bActive) return;
	if (!bArrival)
	{
		FEISavedUnit R;
		FString Error;
		if (MakeRecord(HostCharacter, R, Error))
		{
			Mode.ApplyRecord(&Unit, R);
			Unit.RefreshLoad();
		}
		// Session._ensure_lmp_hero: the character's money is its purse. Its bag comes back too (GitHub #123;
		// the remake started it empty).
		if (auto* GS = Mode.GetWorld()->GetGameState<AEIPlayGameState>())
		{
			GS->Money = HostCharacter.money;
			GS->Bag = BagOf(HostCharacter);
		}
	}
	const std::string Name = ei::lmp::fullName(HostCharacter.name, HostCharacter.clan);
	Unit.SetNameSource(LmpWide(Name), {ei::unitview::NameKind::Literal, Name});
}

UEILmpLink::UEILmpLink()
{
	SetIsReplicatedByDefault(true);
}
void UEILmpLink::BeginPlay()
{
	Super::BeginPlay();
	const auto* PC = Cast<APlayerController>(GetOwner());
	const auto* Lmp = UEILmpSubsystem::Get(this);
	if (!PC || !Lmp || !Lmp->Active() || !PC->IsLocalController() || GetWorld()->GetNetMode() != NM_Client) return;
	ei::lmp::Character C;
	if (Lmp->SelectedCharacter(C)) ServerCharacter(UEILmpSubsystem::ToJson(C));
}
void UEILmpLink::ServerCharacter_Implementation(const FString& Json)
{
	if (auto* Lmp = UEILmpSubsystem::Get(this)) Lmp->ReceiveCharacter(Cast<AEICoopSessionPlayerController>(GetOwner()), Json);
}
void UEILmpLink::ClientParty_Implementation(const FString& Json)
{
	if (auto* Lmp = UEILmpSubsystem::Get(this)) Lmp->ReceiveParty(Json);
}
void UEILmpLink::ClientState_Implementation(const FString& Base, const FString& Quest)
{
	if (auto* Lmp = UEILmpSubsystem::Get(this)) Lmp->ReceiveState(Base, Quest);
}
void UEILmpLink::ClientAway_Implementation(const FString& Base, const FString& Quest)
{
	if (auto* Lmp = UEILmpSubsystem::Get(this)) Lmp->ReceiveAway(Base, Quest);
}

namespace EILmp
{
bool Active(const UObject* Context)
{
	const auto* Lmp = UEILmpSubsystem::Get(Context);
	return Lmp && Lmp->Active();
}
int64 HumanPlayerOf(const AEIUnit& Unit)
{
	if (!Unit.bPlayerUnit) return -1;
	const auto* Session = UEICoopSessionSubsystem::Get(&Unit);
	if (!Session) return 0;
	if (const int64 Hero = Session->HeroOwner(&Unit); Hero >= 0) return Hero;
	const int64 Follower = Session->FollowerOwnerOf(&Unit);
	return Follower > 0 ? Follower : 0;
}
bool SparedFrom(const AEIUnit& Victim, const AEIUnit* Source)
{
	// 553f40: a hit with no source, or from a unit no player owns, lands; so does one between two of a player's own.
	if (!Source || Source == &Victim || !Active(&Victim)) return false;
	const int64 Hurt = HumanPlayerOf(Victim);
	const int64 By = Hurt >= 0 ? HumanPlayerOf(*Source) : -1;
	return Hurt >= 0 && By >= 0 && Hurt != By;
}
int32 PlainStoryFaces(UWorld* World)
{
	if (!World) return 0;
	// The players' heroes: their own characters, not hires or pets.
	std::vector<std::string> Heroes;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
		if (It->bPlayerUnit && !It->bPet && It->MercNumber < 0) Heroes.push_back(TCHAR_TO_UTF8(*It->SpawnRecord.Prototype.ToLower()));
	int32 Changed = 0;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		AEIUnit* U = *It;
		const int32 Want = ei::lmp::plainStoryFace(TCHAR_TO_UTF8(*U->SpawnRecord.Prototype), TCHAR_TO_UTF8(*U->MobName), U->bPlayerUnit, Heroes)
			? ei::gear::PlainSkin : -1;
		if (U->SpawnRecord.Skin == Want) continue;
		U->SpawnRecord.Skin = Want;
		if (U->Figure && !U->Figure->Template().IsEmpty()) U->RebuildFigure(U->bFigureOwnGear);
		++Changed;
	}
	return Changed;
}
FString PlaceLine(const UEICoopFrontend* Frontend, const FString& InZone)
{
	const UWorld* World = Frontend ? Frontend->GetGameInstance()->GetWorld() : nullptr;
	const auto* Lmp = World ? UEILmpSubsystem::Get(World) : nullptr;
	if (!Lmp || !Lmp->Active()) return InZone;
	const auto* Mode = Cast<AEIPlayGameMode>(World->GetAuthGameMode());
	const FString Zone = Mode ? Mode->CurrentZone : Frontend->CurrentGuestZone();
	auto* Data = UEIGameDataSubsystem::Get(World);
	const FString Base = Zone == Lmp->LastBase && Data ? LmpWide(Data->Game().text("string lmp_status_base")).TrimStartAndEnd() : FString();
	return Base.IsEmpty() ? InZone : Base;
}
std::string ExitVar(const UObject* Context, const std::string& To)
{
	return Active(Context) ? ei::lmp::exitVar(To) : "z." + To;
}

static bool PortalCellarReturnOpen(const UObject* Context, const ei::daylight::Zone& Zone, int32 N)
{
	// story_compat.gd portal_cellar_return_open: LiA's torch opens the cellar before q6 opens the Portal's
	// map region, and both return passages test that same flag, so the party would be trapped.
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Context);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (Active(Context) || Zone.id != "gz1d1" || (N != 0 && N != 1) || !Script || Script->Var("z.gz1d1") != 2.0f
		|| !Data || !Data->IsOpen() || Data->CampaignId() != TEXT("lost_in_astral")) return false;
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	TActorIterator<AEIMapActor> It(World);
	const ei::Mob* Cellar = It ? It->MobData() : nullptr;
	if (!Cellar) return false;
	// Per loaded script: the hover and label checks ask every frame. Nothing here is saved.
	static FString CachedRoot;
	static std::string CachedSource;
	static bool bCachedMatch = false;
	if (CachedRoot != Data->CampaignRoot() || CachedSource != Cellar->scriptText)
	{
		const ei::GameData& Game = Data->Game();
		const ei::Bytes MapTxt = Game.texts ? Game.texts->read("map.txt") : ei::Bytes();
		const ei::daylight::Zone Portal = ei::daylight::zoneById(ei::text::toUtf8(MapTxt, Game.codePage), "gz1h");
		const ei::Bytes PortalMob = Game.readFile("maps/zone1.mob");
		bCachedMatch = !PortalMob.empty() && ei::daylight::portalCellarLinks(Zone, Portal)
			&& ei::astralscript::portalCellarSources(Cellar->scriptText, ei::Mob::load(PortalMob).scriptText);
		CachedRoot = Data->CampaignRoot();
		CachedSource = Cellar->scriptText;
	}
	return bCachedMatch;
}

bool ExitOpen(const UObject* Context, const ei::daylight::Zone& Zone, int32 N)
{
	if (N < 0 || N >= int32(Zone.exits.size())) return false;
	const std::string& To = Zone.exits[size_t(N)].to;
	if (To.empty() || To == "none") return false;
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Context);
	return !Script || Script->Var(ExitVar(Context, To)) != 1.0f || PortalCellarReturnOpen(Context, Zone, N);
}

int32 PartyExit(const UObject* Context, const ei::daylight::Zone& Zone, const TArray<const AEIUnit*>& Party)
{
	int32 Shared = -1;
	bool bSame = true, bAny = false;
	for (const AEIUnit* U : Party)
	{
		if (!U || !U->IsAlive() || !U->IsPartyHero()) continue;
		bAny = true;
		const int32 E = ei::controls::exitAt(Zone, float(U->GetActorLocation().X) / 100.0f, -float(U->GetActorLocation().Y) / 100.0f);
		bSame = bSame && E >= 0 && (Shared < 0 || E == Shared);
		Shared = E >= 0 ? E : Shared;
	}
	return bAny && bSame && Shared >= 0 && ExitOpen(Context, Zone, Shared) ? Shared : -1;
}

bool TripHeldByFallen(const AEIPlayGameMode& Mode, bool bTell)
{
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(&Mode);
	if (!Session || !Session->FallenHoldsTrip(Mode)) return false;
	if (bTell) Session->NoticeAll(EIText::Keyed(TEXT("A fallen hero must be helped up before the party can leave.")));
	return true;
}

bool TripHeldBySplit(const AEIPlayGameMode& Mode, bool bTell)
{
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(&Mode);
	const FString Away = Session ? Session->AwayAtBase() : FString();
	if (Away.IsEmpty()) return false;
	if (bTell) Session->NoticeAll(EIText::Keyed(TEXT("The party cannot leave while %s is at the base."), Away));
	return true;
}
bool TripHeld(const AEIPlayGameMode& Mode, bool bTell)
{
	return TripHeldByFallen(Mode, bTell) || TripHeldBySplit(Mode, bTell);
}
bool LeaveExitAllowed(const AEIPlayGameMode& Mode, const ei::daylight::Zone& Zone, int32 Exit, int64 Leader, const TArray<const AEIUnit*>& Party)
{
	if (Exit < 0 || Exit >= int32(Zone.exits.size())) return false;
	// session.gd "leave_exit": lmp_travel != null or player == leave_player() (0, the host).
	if (!Active(&Mode)) return Leader == 0 && !TripHeld(Mode, true);
	if (Mode.HasPendingTravel() || !ExitOpen(&Mode, Zone, Exit)) return false;
	const bool bLiving = Party.ContainsByPredicate([](const AEIUnit* U) { return U && U->IsAlive() && U->IsPartyHero(); });
	return !bLiving || PartyExit(&Mode, Zone, Party) == Exit;
}

void LeaveWithEveryone(AEIPlayGameMode& Mode, const ei::daylight::Zone& Zone, int32 Exit, int64 Leader)
{
	if (Exit < 0 || Exit >= int32(Zone.exits.size())) return;
	const ei::daylight::ZoneExit& E = Zone.exits[size_t(Exit)];
	const UEICoopSessionSubsystem* Session = Leader != 0 ? UEICoopSessionSubsystem::Get(&Mode) : nullptr;
	if (UEICoopFrontend* Frontend = Session ? UEICoopFrontend::Get(&Mode) : nullptr)
		Frontend->Notice(EIText::T(TEXT("%s leaves the zone; everyone goes along.")).Replace(TEXT("%s"), *Session->OwnerLabelOf(Leader)));
	Mode.LeaveToZone(UTF8_TO_TCHAR(E.to.c_str()), E.toExit);
}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpBagKeptTest, "CursedLands.Development.Lmp.BagKept",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEILmpBagKeptTest::RunTest(const FString& Parameters)
{
	// GitHub #123: the multiplayer character's bag, through its file and the next session's first spawn.
	ei::lmp::Character C;
	C.prototype = "test hero";
	C.extraSkills = {0, 17, 255};
	C.bag = {{"test leggings", 1}, {"test potion", 3}};
	ei::lmp::Character Back;
	TestTrue(TEXT("the file reads back"), UEILmpSubsystem::FromJson(UEILmpSubsystem::ToJson(C), Back));
	TestTrue(TEXT("the bag is in the file"), Back.bag == C.bag);
	TestTrue(TEXT("the three script-only skills survive an LMP roundtrip"), Back.extraSkills == C.extraSkills);
	TestTrue(TEXT("an invalid skill byte discards the optional list"), UEILmpSubsystem::FromJson(
		TEXT("{\"magic\":\"EIMP\",\"prototype\":\"x\",\"extra_skills\":[1,2,256]}"), Back) && Back.extraSkills.empty());
	// A file's (or a guest's) bag is bounded: no empty ids, no counts under 1, at most 1000000.
	ei::lmp::Character Odd;
	TestTrue(TEXT("an odd bag reads"), UEILmpSubsystem::FromJson(TEXT("{\"magic\":\"EIMP\",\"prototype\":\"x\",\"bag\":[{\"id\":\"a\",\"count\":0},")
		TEXT("{\"id\":\"\",\"count\":2},{\"id\":\"b\",\"count\":5e9},7,{\"id\":\"c\"}]}"), Odd));
	TestTrue(TEXT("only the sane stack kept"), Odd.bag == std::vector<std::pair<std::string, int>>{{"b", 1000000}});
	// A file of before keeps its hero and an empty bag.
	ei::lmp::Character Old;
	TestTrue(TEXT("an old file reads"), UEILmpSubsystem::FromJson(TEXT("{\"magic\":\"EIMP\",\"prototype\":\"x\",\"money\":5}"), Old) && Old.bag.empty() && Old.money == 5);

	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	auto* Instance = NewObject<UGameInstance>();
	auto* Lmp = NewObject<UEILmpSubsystem>(Instance);
	Lmp->bActive = true;
	auto* Mode = World->SpawnActor<AEIPlayGameMode>();
	auto* GS = World->SpawnActor<AEIPlayGameState>();
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Hero = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
	if (!TestTrue(TEXT("mode, state and hero"), Mode && GS && Hero)) return false;
	World->SetGameState(GS);
	Mode->Party.Add(Hero);
	Mode->Units.Add(Hero);
	Hero->SpawnIndex = 0;
	Hero->bPlayerUnit = true;
	// The host's party sent to its file with two finds in the bag.
	const FString File = FString::Printf(TEXT("bag-test-%u.mp"), FPlatformProcess::GetCurrentProcessId());
	const FString Path = Lmp->Directory() / File;
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path, false, true, true); };
	Lmp->HostFile = File;
	Lmp->HostCharacter = C;
	Lmp->HostCharacter.bag.clear();
	Hero->Weapons = {TEXT("test axe"), TEXT("test bow")};
	Hero->WeaponWear = {0.5f};
	Hero->Armors = {TEXT("test mail")};
	Hero->ArmorWear = {1.25f};
	GS->Money = 40;
	GS->Bag = {{TEXT("test potion"), 2}, {TEXT("test leggings"), 1}};
	Lmp->SendParties(*Mode);
	FString Text;
	ei::lmp::Character Saved;
	TestTrue(TEXT("the character file is written"), FFileHelper::LoadFileToString(Text, *Path) && UEILmpSubsystem::FromJson(Text, Saved));
	TestTrue(TEXT("the bag is saved with the hero"), Saved.bag == std::vector<std::pair<std::string, int>>{{"test leggings", 1}, {"test potion", 2}});
	TestEqual(TEXT("the purse is saved"), Saved.money, 40);
	TestTrue(TEXT("both weapons keep their own wear"), Saved.weapons == std::vector<std::string>{"test axe@0.5", "test bow"});
	TestTrue(TEXT("armour wear is saved"), Saved.armors == std::vector<std::string>{"test mail@1.25"});
	ei::Database GearDb;
	ei::DbValue Name, Durability;
	Name.kind = ei::DbValue::Kind::String;
	Name.s = "test mail";
	Durability.kind = ei::DbValue::Kind::Number;
	Durability.n = 10;
	GearDb.appendMissing("armors", {{{"name", Name}, {"durability", Durability}}});
	TArray<FString> Items;
	TArray<float> Wear;
	auto Inputs = Saved.armors;
	Inputs.insert(Inputs.end(), {"test mail", "test mail@999", "test mail@nan"});
	LmpUnpackGear(GearDb, Inputs, Items, Wear);
	TestTrue(TEXT("all armour variants use the plain database id"), Items.Num() == 4 && !Items.ContainsByPredicate(
		[](const FString& Item) {return Item != TEXT("test mail");}));
	TestTrue(TEXT("wear survives import within the authored durability"), Wear == TArray<float>{1.25f, 0.0f, 10.0f, 0.0f});
	// The next session: the hero's first spawn gives the bag back (before: empty).
	Lmp->HostCharacter = Saved;
	GS->Bag.Reset();
	GS->Money = 0;
	Lmp->HeroSpawned(*Mode, *Hero, false);
	TestEqual(TEXT("the leggings are back"), GS->Bag.FindRef(TEXT("test leggings")), 1);
	TestEqual(TEXT("the potions are back"), GS->Bag.FindRef(TEXT("test potion")), 2);
	TestEqual(TEXT("the money is back"), GS->Money, 40);
	// An arrival in the next zone keeps the live bag.
	GS->Bag.Add(TEXT("test find"), 1);
	Lmp->HeroSpawned(*Mode, *Hero, true);
	TestEqual(TEXT("an arrival keeps the live bag"), GS->Bag.FindRef(TEXT("test find")), 1);
	// GitHub #277: a purchase, then the trader's close (or the leave to the menu) sends the host's party at once; the
	// file had waited for the 50-99 s resend, and a quick exit lost it.
	GS->Bag.Add(TEXT("test bought"), 2);
	GS->Money = 25;
	const int32 SavedBefore = Lmp->PartiesSaved;
	Lmp->SendParty(*Mode, 0);
	ei::lmp::Character Bought;
	TestTrue(TEXT("one party sent: the host's file is written"), Lmp->PartiesSaved == SavedBefore + 1
		&& FFileHelper::LoadFileToString(Text, *Path) && UEILmpSubsystem::FromJson(Text, Bought));
	TestTrue(TEXT("the purchase is in the file"), std::find(Bought.bag.begin(), Bought.bag.end(), std::pair<std::string, int>{"test bought", 2}) != Bought.bag.end());
	TestEqual(TEXT("the spent purse is in the file"), Bought.money, 25);
	Lmp->bActive = false;
	Lmp->SendParty(*Mode, 0);
	TestEqual(TEXT("no network game: nothing sent"), Lmp->PartiesSaved, SavedBefore + 1);
	return !HasAnyErrors();
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpSeatRecordTest, "CursedLands.Coop.Lmp.SeatRecordKeepsSwapEscrow",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEILmpSeatRecordTest::RunTest(const FString& Parameters)
{
	// CL-400: the host's party record (SaveHostCharacter) read its bag without its open swap's escrow while each
	// guest's (SendParty, GuestDeparts) added it, so an item in the host's open offer was missing from its .mp file.
	// One ReadSeatCharacter builds every seat's record: run here for the host through SendParty(0), for a guest
	// directly with that guest's purse and bag.
	UGameInstance* Game = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {Game = Open->GetGameInstance(); break;}
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
	if (!TestTrue(TEXT("a session subsystem with no live session"), Session && !Session->Authority)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { Session->Authority.Reset(); GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	auto* Lmp = NewObject<UEILmpSubsystem>(NewObject<UGameInstance>());
	Lmp->bActive = true;
	auto* Mode = World->SpawnActor<AEIPlayGameMode>();
	auto* GS = World->SpawnActor<AEIPlayGameState>();
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Hero = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
	auto* GuestHero = World->SpawnActor<AEIUnit>(FVector(500.0, 0.0, 0.0), FRotator::ZeroRotator, Spawn);
	if (!TestTrue(TEXT("mode, state and heroes"), Mode && GS && Hero && GuestHero)) return false;
	World->SetGameState(GS);
	Mode->Party.Add(Hero);
	Mode->Units.Add(Hero);
	Hero->SpawnIndex = 0;
	Hero->bPlayerUnit = true;
	GuestHero->bPlayerUnit = true;
	if (!TestTrue(TEXT("the session's world finds this session"), UEICoopSessionSubsystem::Get(Mode) == Session)) return false;

	Session->Authority = MakeShared<FEICoopSessionAuthority>();
	auto& A = *Session->Authority;
	A.World = World;
	A.Guests.Add(2);  // a guest on the campaign purse
	auto& Guest = A.Guests.Add(1);  // added last: a later Add could move it
	Guest.bOwnPurse = true;
	Guest.Money = 70;
	Guest.Bag = {{TEXT("guest kept"), 1}};
	// Two open offers as ei::swap::set leaves them: the offered copies out of their bags, in the offers.
	A.SwapOffers[0].to = 1;
	A.SwapOffers[0].items = {"host offered", "host offered"};
	A.SwapOffers[0].source = ei::swap::PurseId{-1, ""};
	A.SwapOffers[1].to = 0;
	A.SwapOffers[1].items = {"guest offered"};
	A.SwapOffers[1].source = ei::swap::PurseId{1, ""};
	const auto Offers = A.SwapOffers;
	const auto Count = [](const ei::lmp::Character& C, const char* Id)
	{
		for (const auto& [Item, N] : C.bag) if (Item == Id) return N;
		return 0;
	};

	const FString File = FString::Printf(TEXT("seat-record-test-%u.mp"), FPlatformProcess::GetCurrentProcessId());
	const FString Path = Lmp->Directory() / File;
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path, false, true, true); };
	Lmp->HostFile = File;
	Lmp->HostCharacter.prototype = "test hero";
	GS->Money = 40;
	GS->Bag = {{TEXT("host kept"), 1}, {TEXT("host offered"), 1}};
	Lmp->SendParty(*Mode, 0);
	FString Text;
	ei::lmp::Character Saved;
	if (!TestTrue(TEXT("the host's character file is written"), FFileHelper::LoadFileToString(Text, *Path) && UEILmpSubsystem::FromJson(Text, Saved)))
		return false;
	TestEqual(TEXT("both copies in the host's open offer are in its file (before: only the one left in the bag)"), Count(Saved, "host offered"), 3);
	TestEqual(TEXT("the host's kept item"), Count(Saved, "host kept"), 1);
	TestEqual(TEXT("not the guest's escrow"), Count(Saved, "guest offered"), 0);
	TestEqual(TEXT("the host's purse"), Saved.money, 40);
	TestTrue(TEXT("the record leaves the offers and the live bag as they were"),
		A.SwapOffers == Offers && GS->Bag.Num() == 2 && GS->Bag.FindRef(TEXT("host offered")) == 1);
	// Withdrawn: the copies back in the bag, the offer gone. The next record counts them once.
	A.SwapOffers.erase(0);
	GS->Bag.FindOrAdd(TEXT("host offered")) += 2;
	Lmp->SendParty(*Mode, 0);
	ei::lmp::Character Withdrawn;
	TestTrue(TEXT("the host's file is written again"), FFileHelper::LoadFileToString(Text, *Path) && UEILmpSubsystem::FromJson(Text, Withdrawn));
	TestEqual(TEXT("a withdrawn offer is not counted twice"), Count(Withdrawn, "host offered"), 3);
	A.SwapOffers = Offers;

	// A guest's record, the same function with its own purse and bag: its escrow, as before, and not the host's.
	ei::lmp::Character GuestRecord;
	GuestRecord.prototype = "test guest";
	ReadSeatCharacter(*Lmp, Session, 1, *GuestHero, Guest.Money, Session->LiveBag(1), GuestRecord);
	TestEqual(TEXT("the guest's open offer is in its record"), Count(GuestRecord, "guest offered"), 1);
	TestEqual(TEXT("the guest's kept item"), Count(GuestRecord, "guest kept"), 1);
	TestEqual(TEXT("not the host's escrow"), Count(GuestRecord, "host offered"), 0);
	TestEqual(TEXT("the guest's purse"), GuestRecord.money, 70);
	// Without a live bag of its own the record keeps the bag its character brought.
	ei::lmp::Character Brought;
	Brought.bag = {{"brought", 2}};
	ReadSeatCharacter(*Lmp, Session, 2, *GuestHero, 0, Session->LiveBag(2), Brought);
	TestTrue(TEXT("no live bag: the brought bag stays"), Brought.bag == std::vector<std::pair<std::string, int>>{{"brought", 2}});
	return !HasAnyErrors();
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpDepartureProjectionTest, "CursedLands.Development.Travel.LmpDepartureProjection",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEILmpDepartureProjectionTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	TestNull(TEXT("fixture never borrows a live game instance"), World->GetGameInstance());
	auto* Instance = NewObject<UGameInstance>();
	auto* Lmp = NewObject<UEILmpSubsystem>(Instance);
	Lmp->bActive = true;
	auto* Mode = World->SpawnActor<AEIPlayGameMode>();
	auto* GS = World->SpawnActor<AEIPlayGameState>();
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Hero = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
	if (!TestTrue(TEXT("actual mode, purse and unit"), Mode && GS && Hero)) return false;
	World->SetGameState(GS);
	Mode->Party.Add(Hero);
	Mode->Units.Add(Hero);
	Hero->SpawnIndex = 0;
	Hero->bPlayerUnit = true;
	Hero->Weapons = {TEXT("test sword")};
	Hero->QuickItems = {TEXT("test wand")};
	for (bool bWithBody : {false, true})
	{
		Mode->LmpBodiesLeft.Reset();
		GS->Money = 533;
		GS->Bag = {{TEXT("test find"), 2}};
		Hero->Kill(ei::anim::BlowSide::Front);
		constexpr float UnbuffedHP = 100.0f;
		constexpr float MaxMana = 40.0f;
		const float Multiplier = bWithBody ? 2.0f / 3.0f : 2.0f;
		const float BuffedHP = UnbuffedHP * Multiplier;
		Hero->Stats.MaxHP = BuffedHP;
		Hero->Stats.MaxMana = MaxMana;
		Hero->Mana = 0.0f;
		Hero->BuffHpApplied = Multiplier;
		Hero->Buffs.clear();
		ei::spells::Buff Buff;
		Buff.ticks = 300;
		Buff.hpMul = Multiplier;
		Hero->Buffs[bWithBody ? "weak" : "strength"] = Buff;
		Hero->TotalExperience = 1500;
		Hero->ExperienceDebt = 100;
		Hero->Body = {};
		if (bWithBody)
		{
			Hero->Body.empty = false;
			Hero->Body.maxHp = BuffedHP;
			for (ei::play::BodyPart& Part : Hero->Body.parts)
			{
				Part.size = 1;
				Part.max = BuffedHP;
				Part.cur = 0;
				Part.state = 2;
				Part.lethal = 1.0f / 6.0f;
			}
			Hero->Body.parts[2].state = 1; // severed parts rise with the rest
		}
		auto* Snapshot = NewObject<UEISaveGame>();
		Snapshot->Money = GS->Money;
		Snapshot->Bag = GS->Bag;
		Hero->SaveState(Snapshot->Party.AddDefaulted_GetRef());
		Hero->SaveState(Snapshot->Units.AddDefaulted_GetRef());
		Lmp->PrepareDeparture(*Mode, *Snapshot);
		TestEqual(TEXT("failed dispatch leaves live money"), GS->Money, 533);
		TestEqual(TEXT("failed dispatch leaves live bag"), GS->Bag.FindRef(TEXT("test find")), 2);
		TestTrue(TEXT("failed dispatch leaves the live hero dead and buffed"), !Hero->IsAlive() && Hero->Buffs.size() == 1);
		TestEqual(TEXT("failed dispatch leaves live debt"), Hero->ExperienceDebt, 100.0f);
		TestEqual(TEXT("failed dispatch leaves live buffed maximum"), Hero->Stats.MaxHP, BuffedHP);
		TestEqual(TEXT("failed dispatch leaves live mana spent"), Hero->Mana, 0.0f);
		TestEqual(TEXT("failed dispatch creates no live body"), Mode->LmpBodiesLeft.Num(), 0);
		TestEqual(TEXT("the projected toll is in the snapshot"), Snapshot->Money, 506);
		TestTrue(TEXT("the projected bag lies with the body"), Snapshot->Bag.IsEmpty());
		if (!TestEqual(TEXT("one projected body"), Snapshot->LmpBodies.Num(), 1)) return false;
		TestEqual(TEXT("the body's money and finds"), Snapshot->LmpBodies[0].Loot, TArray<FString>{TEXT("money[27]"), TEXT("test find[2]")});
		// The successful path is the comparison oracle for the same original actor and purse.
		Lmp->BeforeLeaving(*Mode);
		FEISavedUnit Actual;
		Hero->SaveState(Actual);
		TestEqual(TEXT("committed money matches the projection"), GS->Money, Snapshot->Money);
		TestTrue(TEXT("committed bag matches the projection"), GS->Bag.OrderIndependentCompareEqual(Snapshot->Bag));
		const FEISavedUnit& Projected = Snapshot->Party[0];
		TestEqual(TEXT("revival health matches"), Projected.HP, Actual.HP);
		TestEqual(TEXT("revival maximum matches"), Projected.MaxHP, Actual.MaxHP);
		TestEqual(TEXT("departure restores full health after clearing the buff"), Actual.HP, UnbuffedHP);
		TestEqual(TEXT("departure restores full mana"), Actual.Mana, MaxMana);
		TestEqual(TEXT("projected party restores the same full mana"), Projected.Mana, MaxMana);
		TestEqual(TEXT("revival debt matches"), Projected.ExperienceDebt, Actual.ExperienceDebt);
		TestEqual(TEXT("revival part fractions match"), Projected.PartFractions, Actual.PartFractions);
		TestEqual(TEXT("revival part states match"), Projected.PartStates, Actual.PartStates);
		TestTrue(TEXT("revival effects gone in both"), Projected.Effects.IsEmpty() && Actual.Effects.IsEmpty());
		TestFalse(TEXT("revival cleared saved death"), Projected.bDead);
		TestEqual(TEXT("zone unit revives with the party record"), Snapshot->Units[0].HP, Actual.HP);
		TestEqual(TEXT("projected zone unit restores the same full mana"), Snapshot->Units[0].Mana, MaxMana);
		TestEqual(TEXT("equipment preserved"), Projected.Weapons, Actual.Weapons);
		TestEqual(TEXT("belt preserved"), Projected.QuickItems, Actual.QuickItems);
		if (!TestEqual(TEXT("one committed body"), Mode->LmpBodiesLeft.Num(), 1)) return false;
		const FEISavedUnit& Body = Mode->LmpBodiesLeft[0];
		const FEISavedUnit& ProjectedBody = Snapshot->LmpBodies[0];
		TestEqual(TEXT("body loot matches"), ProjectedBody.Loot, Body.Loot);
		TestEqual(TEXT("body owner matches"), ProjectedBody.LmpBodyOwner, Body.LmpBodyOwner);
		TestEqual(TEXT("body debt matches"), ProjectedBody.ExperienceDebt, Body.ExperienceDebt);
		TestEqual(TEXT("body effects match"), ProjectedBody.Effects.Num(), Body.Effects.Num());
		TestEqual(TEXT("body part fractions match"), ProjectedBody.PartFractions, Body.PartFractions);
	}

	const TMap<FString, int32> GuestBag = {{TEXT("guest find"), 3}};
	const auto GuestBody = DepartureToll(*Hero, 200, 17, &GuestBag, nullptr);
	TestEqual(TEXT("guest body belongs to its player"), GuestBody.Body.LmpBodyOwner, int64(17));
	TestEqual(TEXT("guest toll uses its own purse"), GuestBody.Toll.moneyLost, 10);
	// PAR-ab7abd7: an exact half of a coin goes to the even number, as in the original.
	const auto Lost = [&](int32 Purse) { return DepartureToll(*Hero, Purse, 18, nullptr, nullptr).Toll.moneyLost; };
	TestEqual(TEXT("10 gold loses 0.5: none (before: 1)"), Lost(10), 0);
	TestEqual(TEXT("50 gold loses 2.5: 2 (before: 3)"), Lost(50), 2);
	TestEqual(TEXT("150 gold loses 7.5: 8"), Lost(150), 8);
	TestEqual(TEXT("guest body contains its own finds"), GuestBody.Body.Loot, TArray<FString>{TEXT("money[10]"), TEXT("guest find[3]")});
	TestEqual(TEXT("preparing guest body leaves its bag"), GuestBag.FindRef(TEXT("guest find")), 3);
	Hero->Kill(ei::anim::BlowSide::Front);
	Hero->Mana = 0.0f;
	Hero->Rise(1.0f);
	TestEqual(TEXT("manual field rise retains its limited health"), Hero->HP, 1.0f);
	TestEqual(TEXT("manual field rise does not refill mana"), Hero->Mana, 0.0f);

	UGameInstance* RunningGame = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Existing = Context.World(); Existing && Existing != World && Existing->GetGameInstance())
		{
			RunningGame = Existing->GetGameInstance();
			break;
		}
	auto* RunningLmp = RunningGame ? RunningGame->GetSubsystem<UEILmpSubsystem>() : nullptr;
	if (!RunningLmp)
	{
		AddWarning(TEXT("Host and AI field revival mode checks need a running native game instance."));
		return !HasAnyErrors();
	}
	World->SetGameInstance(RunningGame);
	ON_SCOPE_EXIT { World->SetGameInstance(nullptr); };
	TGuardValue<bool> LmpMode(RunningLmp->bActive, false);
	const FString CommandLine = FCommandLine::Get();
	ON_SCOPE_EXIT { FCommandLine::Set(*CommandLine); };
	const FString TestLine = TEXT("-EIRevive=1 ") + CommandLine;
	if (!TestTrue(TEXT("campaign field revival preference is on"),
		FCommandLine::Set(*TestLine) && UEIGameplaySettings::ReviveNow() == 1)) return false;
	auto* Host = World->SpawnActor<AEIPlayerController>();
	auto* Helper = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
	auto* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("native revival helper and host input"), Host && Helper && AI)) return false;
	Helper->bPlayerUnit = true;
	AI->Possess(Helper);
	Hero->SetActorLocation(FVector(25.0, 0.0, 0.0));
	Hero->Kill(ei::anim::BlowSide::Front);
	Host->SetParty({Helper, Hero});
	Host->SelectOnly(Helper);
	Helper->bPet = true;
	TestNull(TEXT("a selected tamed animal has no revive prompt"), Host->ReviveTarget(Hero));
	TestFalse(TEXT("a tamed animal cannot receive the host revive order"), Host->OrderRevive(Hero, false));
	AI->ScriptStop();
	const int32 PetOrders = AI->ReviveOrders;
	AI->OrderRevive(Hero, false);
	TestEqual(TEXT("a direct revive request from a pet is refused"), AI->ReviveOrders, PetOrders);
	Helper->bPet = false;
	Hero->bPet = true;
	TestNull(TEXT("a fallen tamed animal is not a revival target"), Host->ReviveTarget(Hero));
	Hero->bPet = false;
	Helper->MercNumber = 1;
	if (!TestTrue(TEXT("campaign host may target and start field revival"),
		Host->ReviveTarget(Hero) == Hero && Host->OrderRevive(Hero, false))) return false;
	for (int32 I = 0; I < 4 && AI->ReviveProgress() < 0.0f; ++I) static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
	if (!TestTrue(TEXT("campaign order starts assisted revival work"), AI->ReviveProgress() >= 0.0f)) return false;

	RunningLmp->bActive = true;
	if (!TestTrue(TEXT("the same world now sees actual LMP mode"), EILmp::Active(Hero))) return false;
	TestNull(TEXT("LMP host cannot target a fallen hero for assisted revival"), Host->ReviveTarget(Hero));
	TestFalse(TEXT("LMP host cannot start an assisted revival order"), Host->OrderRevive(Hero, false));
	static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
	TestTrue(TEXT("active LMP mode aborts already-ordered assisted work"),
		AI->IsIdle() && AI->ReviveProgress() < 0.0f && !Hero->IsAlive());
	AI->ScriptStop();
	const int32 Orders = AI->ReviveOrders;
	AI->OrderRevive(Hero, false);
	TestEqual(TEXT("direct AI order cannot bypass the LMP revival gate"), AI->ReviveOrders, Orders);
	return !HasAnyErrors();
}
#endif
