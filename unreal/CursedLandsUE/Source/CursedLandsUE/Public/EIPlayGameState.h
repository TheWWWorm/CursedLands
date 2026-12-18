#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "EISaveGame.h"
#include "EIFormats_smiles.h"
#include "EIPlayGameState.generated.h"

namespace ei { class Database; }

class AEIUnit;

// A line of the field's message log, at real time. PAR-d88fda5: unless coloured, in the text window's colour
// 0xE4D7A7 (ei-rebuild ui.h:346 kUiTextColour, the UiScrollText default; EIUIFont::TextColor), as the Collected
// Items tab; before, white (game_hud.gd log_msg).
inline FLinearColor EIFieldLogColor() { return FLinearColor(FColor(0xe4, 0xd7, 0xa7)); }
struct FEIMessage
{
	FString Text;
	double Time = 0.0;
	FLinearColor Color = EIFieldLogColor();
};

// The party's shared campaign state in the playable slice: the purse, the
// bag (item id -> count) and the message window. Session.take_loot moves a
// corpse's items and money here and takes the body off the world.
UCLASS()
class CURSEDLANDSUE_API AEIPlayGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	AEIPlayGameState();
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	int32 Money = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	TMap<FString, int32> Bag;

	// The traders' records (Session.shop_record), created on first use.
	UPROPERTY()
	TMap<int32, FEIShopRecord> Shops;

	// The field's messages (the log keeps the last MaxMessages); MessagesAdded
	// counts every one added.
	TArray<FEIMessage> Messages;
	// The zone's trophies (GitHub #194): what the party took in this zone since entering it, by id in the order
	// first taken, with the counts; the "Collected items" view lists them under the money. TrophyRevision counts
	// the changes (the view rebuilds on one).
	TArray<FString> TrophyIds;
	TArray<int32> TrophyCounts;
	int32 TrophyRevision = 0;
	void AddTrophy(const FString& Id, int32 Count);
	// A save's log and trophies (RestoreSnapshot), the lines as messages added now.
	void RestoreLog(const TArray<FString>& Lines, const TArray<FLinearColor>& Colors, const TArray<FString>& Ids, const TArray<int32>& Counts);
	int32 MessagesAdded = 0;
	static constexpr int32 MaxMessages = 512;

	// Session.take_loot: everything the corpse carried goes to the party, the
	// window lists it ("string combat_picked_up" + Items.log_text per stack,
	// then the money), and the corpse is removed whether or not it carried anything.
	// False when nothing was collected (no body, a living one, or another LMP player's body): AUD-06e4492.
	bool TakeLoot(AEIUnit* Looter, AEIUnit* Corpse);
	void AddMessage(const FString& Text, const FLinearColor& Color = EIFieldLogColor());
	// AddMessage for a line about the owner's own things: during a guest's order only that guest's log shows it.
	void AddOwnerMessage(const FString& Text, const FLinearColor& Color = EIFieldLogColor());
	// AddMessage on this seat only: a line every peer shows for itself (a "say" text), never routed to the
	// player whose order is running.
	void AddSeatMessage(const FString& Text, const FLinearColor& Color = EIFieldLogColor());
	// vm.gd "say": "<speaker>:" and texts.res "say <line>" on this seat's log and running conversation, when the
	// line has text (CL-353: the host's script and a guest's Speech event both show it here). Returns the line.
	static FString ShowSaid(const UObject* Context, const FString& Speaker, const FString& Said);
	void AddFieldMessage(const FString& Text, const FLinearColor& Color = EIFieldLogColor());
	// Session.steal at the steal clip's hit frame: with the thief's value above
	// the target's, one theft from its pockets (ei::play::stealFrom: one item, carried then belt, else all) goes to the
	// party with the pickup lines; otherwise the target hates the thief's side.
	void TakeTheft(AEIUnit* Thief, AEIUnit* Target);
	int32 TheftsTried = 0, TheftsWorked = 0, TheftsFailed = 0, TheftsEmpty = 0, ItemsStolen = 0, MoneyStolen = 0;
	// The purse as texts.res "string format_money" writes it.
	FString MoneyText() const;

	// Session._recharge_items: each world tick every enchanted item in the bag
	// regains 0.1 % of its Energy (a stack moves to its new id together).
	void RechargeBag(float DeltaSeconds);
	// One 55 ms step of the charged items in a bag (ei::shops::recharge); the stacks moved.
	static int32 RechargeItems(const ei::Database& Db, TMap<FString, int32>& InBag);
	float BagClock = 0.0f;
	int32 BagRecharges = 0;

	// The remake option smile_faces (SmileFaces): a hero's smile (a loot, a
	// theft) and the whole party's after a won fight (ei::smiles, checked every
	// 0.25 s of world time); the faces as the Kill acknowledgement's.
	void Smile(const AEIUnit* Unit);
	void SmileParty(int64 Player = -1);
	ei::smiles::Tracker SmileFights;
	TSet<TWeakObjectPtr<AEIUnit>> SmileFightUnits;
	float SmileClock = 0.0f;
	int32 SmileUnits = 0, SmileParties = 0, FightsEnded = 0, FightsWon = 0;

	int32 CorpsesLooted = 0;
	// Item specs and money into the bag and purse with Items.log_stacks lines; returns the items.
	// Only explicit LMP player grants keep quest items in the selected personal bag.
	int32 Receive(const TArray<FString>& Specs, int32* OutMoney = nullptr, bool bPrivateQuest = false);
	bool RemoveBagItems(const FString& Id, int32 Quantity);
	int32 ItemsLooted = 0;
};
