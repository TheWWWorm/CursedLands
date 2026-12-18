#pragma once

#include "CoreMinimal.h"
#include "EIFormats_sidequests.h"
#include "EIFormats_savedlayout.h"

// Side quests (game/side_quests.gd SideQuests, a remake feature on the
// original's quest maps; ei::sidequests): the quests of maps/*.mq, the
// village's offers (the G panel, SEISideQuests), accepting (the <q>_1 offer
// conversation, "sq.<q>.1": its quests and items), the active quest merged
// into its zone (AEIMapActor::MergeSideQuest), done when its objectives are
// met (QuestComplete), and back in a village of its allod the <q>_3 reward
// conversation ("sq.<q>.3": its money and experience, q.<q>.<q> = 2). The
// state per quest is the campaign's (UEICampaignSubsystem::SideQuests: active,
// done, rewarded), kept by saves.
// Global, so SetRestoredLayout's `class UEISaveGame` names this type and not one of EISideQuests' own
// (it was incomplete in a translation unit that saw this header before EISaveGame.h).
class UEISaveGame;
namespace EISideQuests
{
const std::vector<ei::sidequests::Quest>& All(const UObject* Context);
// A quest's maps/<id>.mq, opened from its file (index and asked-for entries only) where the expansion's byte
// mapping does not apply. Null when missing.
std::unique_ptr<ei::ResArchive> OpenArchive(const ei::GameData& Game, const std::string& Id);
// SideQuests.all over any installed game's maps/*.mq (the wiki's other campaign).
std::vector<ei::sidequests::Quest> ReadAll(const ei::GameData& Game);
// Quest archive id -> campaign zone of its map, excluding multiplayer-only maps.
const std::map<std::string, std::string>& CampaignZones(const UObject* Context);
// The campaign zone an .mq archive's ground (its #res .mpr) belongs to, also in LMP: an LMP quest map has no zone
// text of its own, so the quest screen titles it with its ground's (GitHub #189), including renamed terrain.
FString GroundZone(const UObject* Context, const ei::daylight::Zone& Zone);
const ei::sidequests::Quest* Find(const UObject* Context, const FString& Id);
// A quest's own experience and money, as its objectives show them and an LMP completion pays them (PAR-2939828):
// the quests database row when there is one, else the quest map's quest.reg [quest]. 0 when neither knows it.
void ObjectiveReward(const UObject* Context, const FString& Id, float& Exp, float& Money);
// The campaign zone the quest plays in ("" none) and its title.
FString ZoneOf(const UObject* Context, const ei::sidequests::Quest& Q);
FString ZoneTitle(const UObject* Context, const FString& Zone);
// SideQuests.offers in the village the party is in (none elsewhere); bBusy:
// a quest is active or done (one at a time).
TArray<const ei::sidequests::Quest*> Offers(const UObject* Context, bool& bBusy);
// SideQuests.accept: active, and its offer conversation plays.
bool Accept(const UObject* Context, const FString& Id);
// SideQuests.briefing_done for "sq.<q>.<n>".
void BriefingDone(const UObject* Context, const FString& VarName);
// SideQuests.finish: an active quest's objectives met.
void Finish(const UObject* Context, const FString& Id);
// SideQuests.check_rewards: in a village, a done quest's reward conversation.
bool CheckRewards(const UObject* Context);
// The active quest that plays on this zone map ("" none).
// The active quest playing on a zone whose terrain (#res .mpr) is Terrain (ei::sidequests::activeOnZone);
// CL-733: or whose object map (.mob) is MobName, as the quest names gz6g's zone6 (terrain zone6_2).
FString ActiveForMap(const UObject* Context, const FString& Terrain, const FString& MobName);
// CL-322 / CL-730: the restored zone's saved overlays (UEISaveGame::QuestOverlays, or an older save's
// ScriptQuestSource "q:<id>" and QuestUnitsAfterMobs) and its AddMob file count, set by StartPlay before the map
// loads (null: a new zone). OverlaysForMap: the overlays the map merges with Active the quest that plays
// (ei::savedlayout::questOverlays).
void SetRestoredLayout(const UObject* Context, const class UEISaveGame* Save);
std::vector<ei::savedlayout::QuestOverlay> OverlaysForMap(const UObject* Context, const FString& Active);
// SideQuests.text: a quest map's "briefing <id>" text ("" none).
std::string BriefingText(const UObject* Context, const FString& Id);
// ZoneObjectives in a village, both seats: the zones whose quests are open (browseZones over the active archives,
// across allods: the Cave is on Gipat, its LMP quests play in Suslanger). Allod: the village's own (map.txt).
TArray<FString> VillageQuestZones(const UObject* Context, const FString& Zone, FString* Allod = nullptr);
}
