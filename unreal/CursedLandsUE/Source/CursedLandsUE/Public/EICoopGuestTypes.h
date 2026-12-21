#pragma once
#include "CoreMinimal.h"
#include "EISaveGame.h"
#include "EICoopSessionGameplayTypes.h"
#include "EICoopGuestTypes.generated.h"

// One order from a guest's screens (Session.submit), checked and run by the host.
USTRUCT()
struct FEICoopGuestOrder
{
	GENERATED_BODY()
	UPROPERTY() int64 Sequence = 0;
	UPROPERTY() uint8 Kind = 0;  // ei::coopguest::Order
	UPROPERTY() int64 Entity = 0;
	UPROPERTY() int32 Shop = 0;
	UPROPERTY() int32 Number = 0;
	UPROPERTY() int32 Slot = INDEX_NONE;  // AUD-b4c1ab1: a belt order's cell
	UPROPERTY() bool bFlag = false;
	UPROPERTY() FVector Point = FVector::ZeroVector;
	UPROPERTY() FString A;
	UPROPERTY() FString B;
	UPROPERTY() FString C;
	UPROPERTY() TArray<FString> List1;
	UPROPERTY() TArray<FString> List2;
	// The camp's chosen character when it is one of the player's own companions (its entity), else 0: the hero.
	UPROPERTY() int64 Character = 0;
	UPROPERTY() TArray<int64> Selection;
	// Serialize the ordered actors chosen by the seat. The first is also the speaker for a village interaction.
	void SetActors(const TArray<uint64>& Units)
	{
		Selection.Reset(Units.Num());
		for (uint64 Unit : Units) Selection.Add(int64(Unit));
		Character = Selection.IsEmpty() ? 0 : Selection[0];
	}
	// A Click's pointer ground (Point, when bPoint) and the usable lever under it (its Nid, 0 none): CL-338.
	UPROPERTY() bool bPoint = false;
	UPROPERTY() int64 Lever = 0;
};

// What the host tells one or every guest (Session.broadcast's UI events).
UENUM()
enum class EEICoopGuestEvent : uint8
{
	Topics,       // Entity the partner, Names variables, Values titles
	Staging,      // A variable, B briefing: the cast walks to its marks
	Dialog,       // A variable, B briefing, C hero's name; Entities the cast, Names / Slots the #show actors
	DialogClose,  // A variable
	Shop,         // Number the trader
	Travel,       // A edge, Names zones, Values titles, Numbers entrances, Hours, Names2 start zones
	TravelClose,
	Message,      // A a line for the text window
	LootCopy,     // A who found it, Names the items, Number the money
	Received,     // Names ids, Numbers counts, Number money: the guest's own find
	GameOver,     // A title, B text, Flag the guest may load
	Dismiss,      // the game-over notice goes
	QuestNote,    // A the label's text key, B the quest, Number its objective, Flag the line came already
	LeaveBox,     // Number the exit: "Leave this zone?" on this player's screen (LMP)
	Swap,         // PlayerSwap._rpc_offers: Entity this player's owner; Names offers "owner,to,money,agreed,rev,ack,paired", Values their items (one a line)
	States,       // NetStatus.status: Entity this player's owner; Names2 "owner,purse key,state,hero entity"
	Movie,        // Session.broadcast "movie": A the name, Entity its serial (acknowledged by Order::MovieDone)
	MovieRelease, // "movie_release": Entity the serial
	Music,        // the script's PlayMusic: A the track
	Tutorial,     // "tutorial <id>": A the id
	EndOfGame,    // the script's "endofgame" box
	Ending,       // the ending's credits
	FormulaStop,  // Session "mod_script_failed": the host's formula run stopped
	WeaponProjectiles,  // Entity epoch, Entities baseline/revision/projectile IDs, Slots direct flags, Hours poses
	HitFeedback,        // Entity epoch, Entities baseline then (sequence, subject), Numbers hit data, Hours loss/age
	CorpsePools,        // Entity epoch, Entities baseline/revision/IDs, Numbers and Hours pool recipes
	Tornadoes,          // Entity epoch, Entities baseline/revision, Hours seven numbers a tornado (AEITornadoes::SaveReplica)
	WeatherStrike,      // Entity epoch, Hours x y z tx ty tz, Number sound, Flag thunder only
	Speech,             // Entity epoch, A line id, B prototype, Entities speaker, Number block, Flag text came already
	SpellCue,           // Entity epoch, A spell, Number 1 impact / 2 sound / 4 cast start (Numbers: duration in ticks), Hours origin xyz, cast point xyz, point xyz,
	                    // Entities caster, target (0 for none), then the affected units
	VisionFog,          // Entity epoch, Number 1 draw / 0 end, Flag first, Hours the VisionParams, eye xyz, target feet xyz
	UnitEffects,        // Entity epoch, Entities baseline/revision then entity per row, Names effect, Values shown code, Numbers ticks, Hours strength
	ScriptSound,        // Entity epoch, A sfx path, Hours x y z min max (the script's CreateFX one-shot)
	OrderPath,          // Entity epoch, Entities the unit, Number dots mode, bFlag cross, Hours dots xyz then target xyz
	Ack,                // Entity epoch, Entities the unit, Number the code, Numbers {the quiet code said} (game.gd "ack")
	Saved,              // session.gd save() "saved": every peer's notify line (ONE-notify)
	MagicFx,            // Entity epoch, Entities the unit, A the code, Hours seconds strength, Numbers warn named (spells.gd "magicfx")
	RunningSpells,      // Entity epoch, Names spell per row, Numbers kind caster target counter left ticks hit per row (caster and
	                    // target index Entities, -1 none), Hours point xyz pos xyz dir xy radius per row (ONE-lasting-replay)
	Smile,              // Entity epoch; Entities {the unit} or none: Number the player whose party smiles (-1 every player's)
	                    // (SmileFaces "smile", PAR-b83b28f)
	FieldLine,          // One live line for the player whose order is running, including its text colour
	FieldLog,           // Entity epoch, A zone, FieldLines and the campaign's ordered trophy Names / Numbers
	CastWait,           // Entity epoch, Entities {the caster} waiting for stamina on the commanding seat
	Remark              // Entity epoch, Entities {noticed NPC}, Number reaction code. Separate from a private Ack.
};

USTRUCT()
struct FEICoopGuestEvent
{
	GENERATED_BODY()
	UPROPERTY() EEICoopGuestEvent Kind = EEICoopGuestEvent::Message;
	UPROPERTY() int64 Entity = 0;
	UPROPERTY() int32 Number = 0;
	UPROPERTY() bool bFlag = false;
	UPROPERTY() FString A;
	UPROPERTY() FString B;
	UPROPERTY() FString C;
	UPROPERTY() TArray<FString> Names;
	UPROPERTY() TArray<FString> Values;
	UPROPERTY() TArray<FString> Names2;
	UPROPERTY() TArray<int32> Numbers;
	UPROPERTY() TArray<float> Hours;
	UPROPERTY() TArray<int64> Entities;
	UPROPERTY() TArray<int32> Slots;
	UPROPERTY() TArray<FEIMessage> FieldLines;
};

// Bounded durable UI documents. Events use FEICoopGuestEvent directly.
USTRUCT()
struct FEICoopDurableState
{
    GENERATED_BODY()
    UPROPERTY() int64 Serial = 0;
    UPROPERTY() TArray<uint8> Payload;
    UPROPERTY() TArray<FString> Keys;
    UPROPERTY() TArray<float> Values;
    UPROPERTY() int64 Baseline = 0;
    UPROPERTY() int32 Index = 0;
    UPROPERTY() int32 Count = 0;
    UPROPERTY() TArray<FEICoopSessionView> Metadata;
    UPROPERTY() TArray<FEICoopSessionSpawn> Added;
    UPROPERTY() TArray<int64> Removed;
};

// Session zone state "levers" / "objs" / "add_mob" (session.gd): the host's mutable scenery as a whole
// complete snapshot per revision through the bounded visual-state transport.
USTRUCT()
struct FEICoopGuestScenery
{
	GENERATED_BODY()
	UPROPERTY() int64 Epoch = 0;
	UPROPERTY() int64 Baseline = 0;
	UPROPERTY() int64 LeverRevision = -1;
	UPROPERTY() int64 ObjectRevision = -1;
	UPROPERTY() FString QuestMob;           // AEIMapActor::SideQuest(): the quest .mob merged at load
	UPROPERTY() TArray<uint8> AddedMobModes;
	UPROPERTY() TArray<FString> AddedMobs;  // AEIMapActor::AddedMobs, in order
	UPROPERTY() TArray<FEISavedLever> Levers;
	UPROPERTY() TArray<FEISavedScriptObject> Objects;
};

USTRUCT()
struct FEICoopPanelAttributes
{
	GENERATED_BODY()
	UPROPERTY() int32 Health = 0;
	UPROPERTY() int32 MaxHealth = 0;
	UPROPERTY() int32 Stamina = 0;
	UPROPERTY() int32 MaxStamina = 0;
	UPROPERTY() int32 Sight = 0;
	UPROPERTY() int32 Attack = 0;
	UPROPERTY() int32 Defence = 0;
	UPROPERTY() int32 DamageMin = 0;
	UPROPERTY() int32 DamageMax = 0;
	UPROPERTY() int32 DamageKind = -1;
	UPROPERTY() int32 Actions = 0;
	UPROPERTY() int32 Armour = 0;
	UPROPERTY() int32 BaseLevel = 0;
	// The consider line's two CUnit::Level values (0x647000): the unit's, and the viewing seat's first own unit's
	// (PAR-7d9c4ba: the viewer had been level 1 on every seat). The authority fills both for each seat.
	UPROPERTY() int32 Level = 0;
	UPROPERTY() int32 ViewerLevel = 1;
	UPROPERTY() float Speed = 0.0f;
	// The race's locomotion (1 walks, 2 flies, 3 rooted): the Speed line's "move_<kind - 1>" (PAR-f3da802).
	UPROPERTY() int32 Locomotion = 1;
	UPROPERTY() bool bHasSpells = false;
	UPROPERTY() uint8 Resistances = 0;
	UPROPERTY() uint8 Vulnerabilities = 0;
	// A party hero's unspent experience in a network game, the row after the others (-1: no row; AUD-e6c8893).
	UPROPERTY() int32 Experience = -1;
};

USTRUCT()
struct FEICoopPanelEffect
{
	GENERATED_BODY()
	UPROPERTY() FString Spell;
	UPROPERTY() int32 Steps = 0;
	UPROPERTY() int32 Seconds = 0;  // the general view's icon label (panelBuffSeconds), as the host shows it
};

USTRUCT()
struct FEICoopPanelDetails
{
	GENERATED_BODY()
	// Every running effect, for the general view's icons (the effects view lists the first six: EffectRows); CL-514:
	// six had been all a guest received, so its icons stopped there as the host's did not.
	static constexpr int32 MaxEffects = 32;
	static constexpr int32 EffectRows = 6;
	UPROPERTY() int64 Entity = 0;
	UPROPERTY() int64 Epoch = 0;
	UPROPERTY() int64 Baseline = 0;
	UPROPERTY() FEICoopPanelAttributes Attributes;
	UPROPERTY() TArray<FEICoopPanelEffect> Effects;
	UPROPERTY() int32 EffectCount = 0;  // the unit's effects running (the effects view marks more than six)

	bool IsValid() const
	{
		if (Entity <= 0 || Epoch <= 0 || Baseline <= 0 || Effects.Num() > MaxEffects || EffectCount < 0
			|| Attributes.Health < 0 || Attributes.MaxHealth < 0 || Attributes.MaxStamina < 0
			|| !FMath::IsFinite(Attributes.Speed) || Attributes.Speed < 0.0f
			|| Attributes.DamageKind < -1 || Attributes.DamageKind >= 7
			|| (Attributes.Resistances & 0xc0) || (Attributes.Vulnerabilities & 0xc0))
		{
			return false;
		}
		for (const FEICoopPanelEffect& Effect : Effects)
		{
			if (Effect.Spell.IsEmpty() || Effect.Spell.Len() > 128 || Effect.Steps < 0 || Effect.Seconds < 0) return false;
		}
		return true;
	}
};

// Session.state_for: a guest's own record, purse and bag, and the open trader's goods.
// EITutorial::HeroRow for one unit a guest controls (tutorial_context.gd's my_units row): the host's numbers that
// have no unit row. Health, gait and mode come from the unit's own view (CL-36).
USTRUCT()
struct FEICoopTutorialRow
{
	GENERATED_BODY()
	UPROPERTY() int64 Entity = 0;
	UPROPERTY() int32 Actions = 0;
	UPROPERTY() FString ReadyHeal;
	UPROPERTY() bool OrderFailed = false;  // unit.gd order_failed (AUD-5db09b1)
};

// A list of entities: FEICoopGuestView::PartyHostile's value (a TMap cannot hold arrays).
USTRUCT()
struct FEICoopEntityList
{
	GENERATED_BODY()
	UPROPERTY() TArray<int64> Ids;
};

USTRUCT()
struct FEICoopGuestView
{
	GENERATED_BODY()
	UPROPERTY() int64 Acknowledged = 0;
	// The last camp deal's settlement (session.gd's trade / repair / spell_constr reply): its order, the outcome,
	// the spell constructor's operation and pieces.
	UPROPERTY() int64 DealSequence = 0;
	UPROPERTY() bool bDealDone = false;
	UPROPERTY() FString DealOp;
	UPROPERTY() TArray<FString> DealMade;
	UPROPERTY() bool bPanelDetailsSupported = false;
	// The host's last given quest (session.gd "state" last_quest): both seats' village objectives open on it.
	UPROPERTY() FString LastQuest;
	UPROPERTY() int64 PanelDetailsSequence = 0;
	UPROPERTY() FEICoopPanelDetails PanelDetails;
	// The hero's character document. Its life, pools, gait and mode are the unit's own view (CL-36).
	UPROPERTY() bool bHero = false;
	UPROPERTY() FEISavedUnit Hero;
	// The player's own companions and pets (Session.party_units(player)), their entities beside: the camp's
	// characters, the constructor's roster and the faces.
	UPROPERTY() TArray<FEISavedUnit> Followers;
	UPROPERTY() TArray<int64> FollowerEntities;
	// Live skills of commanded actors and the keys this player may use on a field lock.
	UPROPERTY() TMap<int64, float> LeverSkills;
	UPROPERTY() TArray<int32> LeverQuestIds;
    // The host stamps every hero document and its followers with the same world and hero
    // as the tutorial facts. A different story party can arrive before its field actors.
    const FEICoopGuestView* ForParty(int64 Epoch, int64 Primary) const
    {
        return bHero && Primary > 0 && TutorialEpoch == Epoch && TutorialHero == Primary ? this : nullptr;
    }
    // Only the active field has a stamp for its hero. A story replacement published
    // ahead of its actors has party identity but no such stamp yet.
    bool MatchesField(int64 Epoch, int64 Primary, int64 Baseline) const
    {
        return Baseline > 0 && EnemyBarBaseline == Baseline && ForParty(Epoch, Primary);
    }
    const FEISavedUnit* PartyRecord(int64 Entity) const
    {
        if (Entity <= 0) return nullptr;
        if (Entity == TutorialHero) return bHero ? &Hero : nullptr;
        const int32 Index = FollowerEntities.IndexOfByKey(Entity);
        return Followers.IsValidIndex(Index) ? &Followers[Index] : nullptr;
    }
	UPROPERTY() bool bOwnPurse = false;
	UPROPERTY() int32 Money = 0;
	UPROPERTY() TMap<FString, int32> Bag;
	UPROPERTY() bool bVillage = false;
	// Session.village_move_limit in EI metres. A story trigger can lift the restriction.
	UPROPERTY() FVector3f VillageCircle = FVector3f::ZeroVector;
	UPROPERTY() bool bMapOpen = false;
	UPROPERTY() bool bRevive = true;
	UPROPERTY() int32 Shop = 0;
	UPROPERTY() FEIShopRecord ShopRecord;
	UPROPERTY() double GameHours = 0.0;
	UPROPERTY() float WorldHour = 0.0f;
	// The dials and the Esc menu: the shared clock (0 paused, 1 normal, 2 fast), its
	// rule and what the host lets this player do (ei::netmenu::Permission).
	UPROPERTY() int32 Clock = 1;
	UPROPERTY() bool bClockEnabled = false;
	UPROPERTY() int32 Permissions = 0;
	UPROPERTY() bool bLmp = false;
	UPROPERTY() bool bSplit = false;  // a player away at the base (GitHub #314, Q-86): no quick save or load (PAR-7727972)
	// The minimap: the units hostile to this hero, the shown quest lights, the fog's rule.
	UPROPERTY() TArray<int64> Hostile;
	// CL-422: per unit of this player (its hero and companions, by entity) the units hostile to it
	// (AEICampaignViewController::FieldEnemyOf: world.is_enemy(member, u)). The cursor asks the seat's first selected
	// unit's list, as the host's cursor asks FieldEnemyOf(Selected[0], u); Hostile above stays the hero's.
	UPROPERTY() TMap<int64, FEICoopEntityList> PartyHostile;
	bool PartyHostileTo(int64 Member, int64 Target) const
	{
		const FEICoopEntityList* List = PartyHostile.Find(Member);
		return List && List->Ids.Contains(Target);
	}
	UPROPERTY() TArray<int64> Talkable;
	UPROPERTY() TMap<int64, int64> VillagePersonas;
	UPROPERTY() TArray<int32> OpenExits;
	// GitHub #314 stage 2: the exits this guest's own hero leads out of (UEICoopSessionSubsystem::GuestLeadsExit): in
	// a multiplayer map the open ones, in the campaign only its trip to the base and back. Its stars and clicks read it.
	UPROPERTY() TArray<int32> LeadExits;
	UPROPERTY() TArray<FVector> QuestPoints;
	UPROPERTY() bool bFog = false;
	// UEIUnitFogSubsystem's pass: whether it fogs now and its eyes (feet X, Y, range cm), so spell effects and lights
	// out of the party's sight are hidden on every seat (GH-268, ONE-fog-sight).
	UPROPERTY() bool bSightFogging = false;
	UPROPERTY() TArray<FVector> SightCircles;
	// Per QuestPoints entry, the carrier's entity (0 for a map object's fixed light): each seat follows its own body.
	UPROPERTY() TArray<int64> QuestPointCarriers;
	// This player's living party members' sight radii for object labels. Positions come from the replica stream.
	UPROPERTY() TMap<int64, int32> LabelSightCm;
	// The host's combat-music flag (UEIMusicSubsystem::CombatFlag, 0 or 2): the party is every player's units, so the
	// host's flag is the session's. The guest's music runs (presentation) but has no units of its own to read.
	UPROPERTY() uint8 MusicCombat = 0;
	// AEIRainSnow::State on the host (0 dry, 1 rain, 2 snow).
	UPROPERTY() uint8 Weather = 0;
	UPROPERTY() float WeatherFade = 0.0f;  // the fade (ticks) the host's change took (CL-384)
	// CL-547: AEISandStorm::State on the host (0 calm, 1 sand storm) and the fade its change took.
	UPROPERTY() uint8 Sand = 0;
	UPROPERTY() float SandFade = 0.0f;
	// UEIScriptSubsystem::WaterLevels: material -> (ticks, offset, step); the whole list, an empty one clears.
	UPROPERTY() TMap<int32, FVector> WaterLevels;
	// AEIQuestLights: the entities whose figure the quest light whitens (white_units), and the village units with a
	// pending topic drawn white (#182, LitTalk).
	UPROPERTY() TArray<int64> QuestCarriers;
	UPROPERTY() TArray<int64> TalkLit;
	// UEIScriptSubsystem::WorldFx: the script's sustained sounds, particles, lights and bolts (as a save keeps them).
	UPROPERTY() TArray<FEISavedScriptFxCommand> WorldFx;
	// Quick casts and offensive belt items: per living unit of this player (its hero and companions, by entity) the
	// visible enemies of that unit (AEIPlayerController::IsVisibleEnemy(candidate, caster, player), PAR-23c899b: before, one
	// list for the hero, empty while it was down).
	UPROPERTY() TMap<int64, FEICoopEntityList> QuickCastEnemies;
	// The seat's red minimap markers (CL-362): AEIUnit::IsRedOnMinimap towards AEIHUD::MinimapObserver, the host's own
	// rule. Quick casts keep their own targets (QuickCastEnemies).
	UPROPERTY() TArray<int64> MinimapRed;
	// Visible hostiles fighting this guest's own hero; the epoch and hero below also fence this projection.
	UPROPERTY() int64 EnemyBarBaseline = 0;
	UPROPERTY() TArray<int64> EnemyBarEngaged;
	// AEIHUD::EnemyBarHostility towards this seat's lead (its first living unit): the lead hostile to the unit, the
	// unit hostile to the lead (CL-516).
	UPROPERTY() TArray<int64> EnemyBarOutgoing;
	UPROPERTY() TArray<int64> EnemyBarIncoming;
	// CL-651: the shown units some living unit of this player is hostile to either way (ei::enemybars::hostileToParty,
	// what an aimed unit needs to count as fighting), and this player's units in an attack or cast action.
	UPROPERTY() TArray<int64> EnemyBarPartyHostile;
	UPROPERTY() TArray<int64> EnemyBarActing;
	// The world and hero identity fence both quick casts and contextual tutorials.
	UPROPERTY() int64 TutorialEpoch = 0;
	UPROPERTY() int64 TutorialHero = 0;
	UPROPERTY() TArray<FEICoopTutorialRow> TutorialRows;  // every unit this player controls (ONE-tutorial-sample)
	UPROPERTY() TArray<int64> TutorialOpponents;
	// The village's offers: CampaignState.side_quests and state.visited.
	UPROPERTY() TMap<FString, FString> SideQuests;
	UPROPERTY() TArray<FString> Zones;
};

// CoopProgress._rpc_bring: the hero a guest brings from its own save.
USTRUCT()
struct FEICoopGuestBring
{
	GENERATED_BODY()
	UPROPERTY() FString CampaignId;
	UPROPERTY() bool bNew = false;
	UPROPERTY() FEISavedUnit Hero;
	UPROPERTY() int32 Money = 0;
	UPROPERTY() TMap<FString, int32> Bag;
	UPROPERTY() TMap<FString, float> Vars;
	UPROPERTY() TArray<FString> Visited;
	UPROPERTY() FString Zone;
	// _rpc_bring side_quests, and the packages its save took per tally (coop.applied seq).
	UPROPERTY() TMap<FString, FString> SideQuests;
	UPROPERTY() TMap<FString, int64> Applied;
	// Checkpoint.receipts: per tally, the story signature this save still stands at since that package.
	UPROPERTY() TMap<FString, FString> Checkpoints;
};

// CoopProgress.package: what comes back to the guest's own "Co-op: <host>" save.
// GH-316: a hero the host's save holds for guests (ei::coopguest::SavedHero), offered to a joining guest.
USTRUCT()
struct FEICoopHeroOffer
{
	GENERATED_BODY()
	UPROPERTY() FString Key;
	UPROPERTY() FString Name;
	UPROPERTY() FString Prototype;
	UPROPERTY() float Experience = 0.0f;
	UPROPERTY() TArray<FString> Gear;
	UPROPERTY() bool bClassHero = false;
	UPROPERTY() bool bOccupied = false;
};
USTRUCT()
struct FEICoopGuestProgress
{
	GENERATED_BODY()
	UPROPERTY() FString CampaignId;
	UPROPERTY() FString HostName;
	UPROPERTY() FString Tally;
	UPROPERTY() int64 Sequence = 0;
	UPROPERTY() FEISavedUnit Hero;
	UPROPERTY() int32 Money = 0;
	UPROPERTY() TMap<FString, int32> Bag;
	UPROPERTY() TMap<FString, float> Vars;
	UPROPERTY() TArray<FString> Visited;
	// coop_progress.gd package credits.zones / quest_items: the zones as they were left while this
	// player shared them, and the campaign's quest items it gained (count) or used up (0).
	UPROPERTY() TArray<FEISavedZone> Zones;
	UPROPERTY() TMap<FString, int32> QuestItems;
	// credits.side_quests: a side quest's state as it changed with this player ("" ended).
	UPROPERTY() TMap<FString, FString> SideQuests;
	// package complete_checkpoint (shared in step, clean and present) and replace_checkpoint (the
	// credits are the host's whole story: the save's own story goes first, Checkpoint.clear_story).
	UPROPERTY() bool bCompleteCheckpoint = false;
	UPROPERTY() bool bReplaceCheckpoint = false;
};
