#include "EISideQuests.h"
#include "EILmp.h"
#include "EICoopSessionIdentity.h"

#include "EIBriefings.h"
#include "EICampaignSubsystem.h"
#include "EICoopGuest.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats.h"
#include "EIFormats_hud.h"
#include "EIFormats_savedlayout.h"
#include "EIGameData.h"
#include "EIPlayGameState.h"
#include "EIScriptSubsystem.h"
#include "EISaveGame.h"
#include "EIUnrealConvert.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "UObject/ObjectKey.h"

namespace EISideQuests
{
namespace
{
struct FQuestCache
{
	std::string Root;
	std::vector<ei::sidequests::Quest> Quests;
	ei::daylight::Campaign Campaign;
	std::map<std::string, std::string> QuestZones;
};

// CampaignMap.zone_by_map: the zone whose #res map is the quest's ("" none).
std::string ZoneOfMpr(const FQuestCache& C, const std::string& Mpr)
{
	for (const ei::daylight::Zone& Z : C.Campaign.zones)
	{
		if (!Mpr.empty() && ei::sidequests::lowerOf(Z.mpr) == Mpr)
		{
			return ei::sidequests::lowerOf(Z.id);
		}
	}
	return {};
}

// A side quest's archive. Load audit LDP: the whole .mq was read (byte by byte, before readWholeFile) for three small
// entries; an archive opened from its file reads only its index and the entries asked for. The Lost in Astral byte
// mapping (readFile) still applies to the official expansion's files.
std::unique_ptr<ei::ResArchive> OpenQuest(const ei::GameData& Game, const std::string& Id)
{
	if (!Game.officialAstral)
	{
		const std::string File = Game.findFile("maps/" + Id + ".mq");
		if (std::unique_ptr<ei::ResArchive> Arc = ei::ResArchive::open(File)) return Arc;
	}
	return ei::ResArchive::fromBytes(Game.readFile("maps/" + Id + ".mq"));
}

FQuestCache& Cache(const UObject* Context)
{
	// One per game folder, so a campaign switch and back keeps both (load audit LDP).
	static std::map<std::string, FQuestCache> Kept;
	static FQuestCache None;
	UEIGameDataSubsystem* Data = Context ? UEIGameDataSubsystem::Get(Context) : nullptr;
	if (!Data || !Data->IsOpen())
	{
		return None;
	}
	ei::GameData& Game = Data->Game();
	if (const auto Found = Kept.find(Game.root); Found != Kept.end())
	{
		return Found->second;
	}
	FQuestCache& C = Kept[Game.root];
	C.Root = Game.root;
	C.Campaign = ei::daylight::parseCampaign(Game.text("map.txt"));
	// SideQuests.all: every maps/*.mq, in file name order.
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(UTF8_TO_TCHAR(Game.root.c_str()), TEXT("maps")), TEXT("*.mq"));
	Files.Sort([](const FString& A, const FString& B) { return A.ToLower() < B.ToLower(); });
	for (const FString& F : Files)
	{
		const std::string Id = EIUnreal::Utf8(FPaths::GetBaseFilename(F).ToLower());
		std::unique_ptr<ei::ResArchive> Arc = OpenQuest(Game, Id);
		if (!Arc)
		{
			continue;
		}
		C.Quests.push_back(ei::sidequests::makeQuest(Id, ei::text::toUtf8(Arc->read("quest " + Id), Game.codePage),
			ei::text::toUtf8(Arc->read(Id + "/map.txt"), Game.codePage), ei::reg::parse(Arc->read(Id + "/quest.reg"))));
		const std::string Zone = ZoneOfMpr(C, C.Quests.back().mpr);
		if (!Zone.empty())
		{
			C.QuestZones.emplace(Id, Zone);
		}
	}
	return C;
}

std::map<std::string, std::string> States(const UObject* Context)
{
	std::map<std::string, std::string> Out;
	if (const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(Context))
	{
		for (const TPair<FString, FString>& S : Campaign->SideQuests)
		{
			Out[EIUnreal::Utf8(S.Key)] = EIUnreal::Utf8(S.Value);
		}
	}
	return Out;
}

std::string AllodOfZone(const FQuestCache& C, const std::string& Zone)
{
	const ei::daylight::Zone* Z = Zone.empty() ? nullptr : C.Campaign.zone(Zone);
	return Z ? ei::sidequests::lowerOf(Z->allod) : std::string();
}

std::string HereZone(const UObject* Context)
{
	const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(Context);
	return D ? ei::sidequests::lowerOf(D->Zone.id) : std::string();
}

std::string HereAllod(const UObject* Context)
{
	const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(Context);
	return D ? ei::sidequests::lowerOf(D->Zone.allod) : std::string();
}

void SetState(const UObject* Context, const FString& Id, const TCHAR* State)
{
	if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(Context))
	{
		Campaign->SideQuests.Add(Id.ToLower(), State);
	}
}
}  // namespace

std::unique_ptr<ei::ResArchive> OpenArchive(const ei::GameData& Game, const std::string& Id)
{
	return OpenQuest(Game, Id);
}

std::vector<ei::sidequests::Quest> ReadAll(const ei::GameData& Game)
{
	std::vector<ei::sidequests::Quest> Out;
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(UTF8_TO_TCHAR(Game.root.c_str()), TEXT("maps")), TEXT("*.mq"));
	Files.Sort([](const FString& A, const FString& B) { return A.ToLower() < B.ToLower(); });
	for (const FString& F : Files)
	{
		const std::string Id = EIUnreal::Utf8(FPaths::GetBaseFilename(F).ToLower());
		if (std::unique_ptr<ei::ResArchive> Arc = OpenQuest(Game, Id))
		{
			Out.push_back(ei::sidequests::makeQuest(Id, ei::text::toUtf8(Arc->read("quest " + Id), Game.codePage),
				ei::text::toUtf8(Arc->read(Id + "/map.txt"), Game.codePage), ei::reg::parse(Arc->read(Id + "/quest.reg"))));
		}
	}
	return Out;
}

const std::vector<ei::sidequests::Quest>& All(const UObject* Context)
{
	return Cache(Context).Quests;
}

// A co-op game browses every village's quests, as an LMP one (zone_objectives.gd, AUD-889f7a5); both seats call this.
static bool MultiplayerBrowse(const UObject* Context)
{
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	return EICoopSessionIdentity::MenuSession() || (World && World->GetNetMode() != NM_Standalone);
}

TArray<FString> VillageQuestZones(const UObject* Context, const FString& Zone, FString* Allod)
{
	TArray<FString> Zones;
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Context);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (!Script || !Data || !Data->IsOpen() || !Data->Game().texts) return Zones;
	const ei::GameData& Game = Data->Game();
	const ei::daylight::Campaign C = ei::daylight::parseCampaign(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage));
	const ei::daylight::Zone* Here = C.zone(TCHAR_TO_UTF8(*Zone.ToLower()));
	if (Allod) *Allod = Here ? UTF8_TO_TCHAR(Here->allod.c_str()) : TEXT("?");
	auto AllodOf = [&C](const std::string& Z) { const ei::daylight::Zone* R = C.zone(Z); return R ? R->allod : std::string(); };
	for (const std::string& Z : ei::objectives::browseZones(Script->VarList(), AllodOf, Here ? Here->allod : std::string(),
		TCHAR_TO_UTF8(*Script->LastQuest), CampaignZones(Context), !EILmp::Active(Context) && !MultiplayerBrowse(Context)))
	{
		Zones.Add(UTF8_TO_TCHAR(Z.c_str()));
	}
	return Zones;
}

const std::map<std::string, std::string>& CampaignZones(const UObject* Context)
{
	// ZoneObjectives._display_zone: LMP plays an .mq archive as its own zone (its map.txt record, map picture and
	// allod are the archive's), so its q.<archive>.<archive> is not moved to the campaign zone (GitHub #189).
	static const std::map<std::string, std::string> None;
	if (EILmp::Active(Context)) return None;
	return Cache(Context).QuestZones;
}

FString GroundZone(const UObject* Context, const FString& Archive)
{
	const auto& Zones = Cache(Context).QuestZones;
	const auto It = Zones.find(EIUnreal::Utf8(Archive.ToLower()));
	return It == Zones.end() ? FString() : EIUnreal::Wide(It->second);
}

void ObjectiveReward(const UObject* Context, const FString& Id, float& Exp, float& Money)
{
	const ei::sidequests::Quest* Side = Find(Context, Id);
	Exp = Side ? Side->objectiveExp : 0.0f;
	Money = Side ? Side->objectiveMoney : 0.0f;
	const ei::Database* Db = UEIGameDataSubsystem::Db(Context);
	if (const ei::DbRow* Row = Db ? Db->find("quests", EIUnreal::Utf8(Id.ToLower())) : nullptr)
	{
		Exp = ei::Database::number(*Row, "experience", 0.0f);
		Money = ei::Database::number(*Row, "money", 0.0f);
	}
}

const ei::sidequests::Quest* Find(const UObject* Context, const FString& Id)
{
	const std::string Want = EIUnreal::Utf8(Id.ToLower());
	for (const ei::sidequests::Quest& Q : All(Context))
	{
		if (Q.id == Want)
		{
			return &Q;
		}
	}
	return nullptr;
}

FString ZoneOf(const UObject* Context, const ei::sidequests::Quest& Q)
{
	return EIUnreal::Wide(ZoneOfMpr(Cache(Context), Q.mpr));
}

FString ZoneTitle(const UObject* Context, const FString& Zone)
{
	// Session.zone_title: the "zone <id>" text's first line, else the id.
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	const FString T = Data && Data->IsOpen() ? Data->TextLine(TEXT("zone ") + Zone) : FString();
	return T.IsEmpty() ? Zone : T;
}

TArray<const ei::sidequests::Quest*> Offers(const UObject* Context, bool& bBusy)
{
	TArray<const ei::sidequests::Quest*> Out;
	const std::map<std::string, std::string> S = States(Context);
	bBusy = false;
	for (const auto& [Id, State] : S)
	{
		bBusy |= State == "active" || State == "done";
	}
	if (!UEIBriefingSubsystem::IsVillage(Context))
	{
		return Out;
	}
	const FQuestCache& C = Cache(Context);
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(Context);
	const std::string Here = HereZone(Context);
	// state.visited: the zones entered (kept when left) and this one.
	auto Visited = [Campaign, &Here](const std::string& Z) { return Z == Here || (Campaign && Campaign->HasZone(EIUnreal::Wide(Z))); };
	for (const ei::sidequests::Quest* Q : ei::sidequests::offers(C.Quests, S, [&C](const std::string& M) { return ZoneOfMpr(C, M); }, Visited,
		[&C](const std::string& Z) { return AllodOfZone(C, Z); }, HereAllod(Context)))
	{
		Out.Add(Q);
	}
	return Out;
}

bool Accept(const UObject* Context, const FString& Id)
{
	bool bBusy = false;
	const TArray<const ei::sidequests::Quest*> O = Offers(Context, bBusy);
	const ei::sidequests::Quest* const* Q = O.FindByPredicate([&Id](const ei::sidequests::Quest* X) { return X->id == EIUnreal::Utf8(Id.ToLower()); });
	UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(Context);
	if (!Q || !Briefings)
	{
		return false;
	}
	const FString QuestId = EIUnreal::Wide((*Q)->id);
	// SideQuestPanel: a command to the host, which plays the offer for the whole party.
	if (EICoopGuest::Send(Context, ei::coopguest::Order::SideQuest, QuestId))
	{
		return true;
	}
	SetState(Context, QuestId, TEXT("active"));
	Briefings->Play(QuestId + TEXT("_1"), FString::Printf(TEXT("sq.%s.1"), *QuestId));
	return true;
}

void BriefingDone(const UObject* Context, const FString& VarName)
{
	TArray<FString> Parts;
	VarName.ParseIntoArray(Parts, TEXT("."), false);
	const ei::sidequests::Quest* Q = Parts.Num() >= 3 ? Find(Context, Parts[1]) : nullptr;
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Context);
	AEIPlayGameState* GS = Context && Context->GetWorld() ? Context->GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	if (!Q || !Script)
	{
		return;
	}
	if (Parts[2] == TEXT("1"))
	{
		// The offer: its quests given (1) and its quest items.
		for (const std::string& V : Q->receiveQuests)
		{
			Script->SetVar(V, 1.0f);
		}
		if (GS && !Q->receiveItems.empty())
		{
			TArray<FString> Items;
			for (const std::string& It : Q->receiveItems)
			{
				Items.Add(EIUnreal::Wide(It));
			}
			GS->Receive(Items);
		}
	}
	else if (Parts[2] == TEXT("3"))
	{
		// The reward: rewarded, its money and experience, q.<q>.<q> = 2.
		const FString Id = EIUnreal::Wide(Q->id);
		SetState(Context, Id, TEXT("rewarded"));
		if (GS)
		{
			GS->Money += Q->money;
			GS->SmileParty();
		}
		Script->GivePartyExperience(Q->exp, "side");
		Script->RecordRewardedQuest(Q->id);
		Script->SetVar(EIUnreal::Utf8(FString::Printf(TEXT("q.%s.%s"), *Id, *Id)), 2.0f);
	}
}

void Finish(const UObject* Context, const FString& Id)
{
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(Context);
	const FString* S = Campaign ? Campaign->SideQuests.Find(Id.ToLower()) : nullptr;
	if (!S || *S != TEXT("active"))
	{
		return;
	}
	SetState(Context, Id, TEXT("done"));
	if (UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(Context)) Lmp->QuestFinished(Context, Id);
}

bool CheckRewards(const UObject* Context)
{
	if (EILmp::Active(Context)) return false;  // LMP: the reward is a topic of the base's giver
	UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(Context);
	if (!Briefings || !UEIBriefingSubsystem::IsVillage(Context))
	{
		return false;
	}
	const FQuestCache& C = Cache(Context);
	const std::string Id = ei::sidequests::rewardDue(C.Quests, States(Context), [&C](const std::string& M) { return ZoneOfMpr(C, M); },
		[&C](const std::string& Z) { return AllodOfZone(C, Z); }, HereAllod(Context));
	if (Id.empty())
	{
		return false;
	}
	const FString Q = EIUnreal::Wide(Id);
	Briefings->Play(Q + TEXT("_3"), FString::Printf(TEXT("sq.%s.3"), *Q));
	return true;
}

FString ActiveForMap(const UObject* Context, const FString& Terrain, const FString& MobName)
{
	return EIUnreal::Wide(ei::sidequests::activeOnZone(All(Context), States(Context), EIUnreal::Utf8(Terrain), EIUnreal::Utf8(MobName)));
}

namespace
{
struct FRestoredLayout
{
	std::vector<ei::savedlayout::QuestOverlay> Overlays;
	std::string Source;
	int After = 0;
	int Mobs = 0;
};
TMap<TObjectKey<UWorld>, FRestoredLayout>& RestoredLayouts()
{
	static TMap<TObjectKey<UWorld>, FRestoredLayout> Layouts;
	return Layouts;
}
}

void SetRestoredLayout(const UObject* Context, const UEISaveGame* Save)
{
	UWorld* World = Context ? Context->GetWorld() : nullptr;
	if (!World) return;
	if (!Save)
	{
		RestoredLayouts().Remove(World);
		return;
	}
	FRestoredLayout L;
	for (const FEISavedQuestOverlay& O : Save->QuestOverlays)
		L.Overlays.push_back({EIUnreal::Utf8(O.Id.ToLower()), O.AfterMobs, false, O.bMovedIds});
	L.Source = EIUnreal::Utf8(Save->ScriptQuestSource.ToLower());
	L.After = Save->QuestUnitsAfterMobs;
	L.Mobs = Save->AddedMobs.Num();
	RestoredLayouts().Add(World, MoveTemp(L));
}

std::vector<ei::savedlayout::QuestOverlay> OverlaysForMap(const UObject* Context, const FString& Active)
{
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	const FRestoredLayout* L = World ? RestoredLayouts().Find(World) : nullptr;
	return L ? ei::savedlayout::questOverlays(L->Overlays, L->Source, L->After, L->Mobs, EIUnreal::Utf8(Active.ToLower()))
		: ei::savedlayout::questOverlays({}, "", 0, 0, EIUnreal::Utf8(Active.ToLower()));
}

std::string BriefingText(const UObject* Context, const FString& Id)
{
	// SideQuests.text: the quest map of the briefing's quest.
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen())
	{
		return {};
	}
	const std::string Brief = EIUnreal::Utf8(Id.ToLower());
	const std::string Quest = ei::sidequests::questOfBriefing(Brief);
	if (!Find(Context, EIUnreal::Wide(Quest)))
	{
		return {};
	}
	std::unique_ptr<ei::ResArchive> Arc = OpenQuest(Data->Game(), Quest);
	if (!Arc)
	{
		return {};
	}
	std::string T = ei::text::toUtf8(Arc->read("briefing " + Brief), Data->Game().codePage);
	T.erase(std::remove(T.begin(), T.end(), '\r'), T.end());
	return T;
}
}  // namespace EISideQuests
