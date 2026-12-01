#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include <string>
#include "EIQuestLights.generated.h"

class AEIMapActor;
class AEIUnit;
class UPointLightComponent;
class UEIFigureComponent;

// QuestLights (game/fx/quest_lights.gd): .mob objects and units with an
// OBJ_QUEST_INFO name carry a purple (96, 40, 112) point light of radius
// 10 m, 2 m over them, while "q.<zone>.<info>" is 1; any value but 0 or 1
// removes it. The carriers' values are polled every 0.25 s (the initial
// dispatch included); a q.* change also switches every carrier of the
// key's suffix at once (UEIScriptSubsystem::OnVarChanged), whatever its
// zone, as the original's name match does. A unit carrier's figure is lit
// white (UEIFigureComponent::SetLit) while its light shows; removed units
// lose theirs.
UCLASS()
class CURSEDLANDSUE_API AEIQuestLights : public AActor
{
	GENERATED_BODY()

public:
	AEIQuestLights();
	void Setup(AEIMapActor* InMap, const FString& Zone);
	// world.units revision: carriers that joined later (an AddMob's units, CL-175) get their rows; the
	// existing rows and their lights stay.
	void Refresh();
	static AEIQuestLights* Find(const UObject* WorldContext);
	// quest_changed: the carriers named by the key's part after the second dot.
	void QuestChanged(const std::string& Key, float Value);
	virtual void Tick(float DeltaSeconds) override;

	int32 Carriers() const { return Rows.Num(); }
	// positions(): the shown lights' points (Unreal), for the minimap.
	TArray<FVector> ShownPoints() const;
	int32 Shown() const;
	int32 LitUnits() const;
	int32 LitParts() const;  // figure parts with Lit at 1 on the carriers
	// GitHub #182, the original's CBriefingScreen::Update (0x604130) and its message 0x19: every village unit with a
	// pending topic is drawn white (the selection's white, reason LitTalk) while no conversation or topic list is up;
	// rescanned with the quest lights every 0.25 s.
	TArray<FString> TalkLitNames() const;
	// The carriers whose light shows, and the units drawn white for a pending topic (the guest view's lists).
	void ShownCarriers(TArray<const AEIUnit*>& Out) const;
	// Player: whose white (0 the host's, drawn here; a guest's is sent in its view). CL-179.
	void TalkLitUnits(TArray<const AEIUnit*>& Out, int64 Player = 0) const;
	// GitHub #229: during a chosen conversation the set is kept (its speakers dropped once phrases show).
	void ScanTalk();
	int32 TalkFrozenScans = 0;  // scans that kept the white during a conversation (smoke)
	// A co-op guest: the host's shown lights at their points (ShownPoints); nothing is scanned there.
	// Carriers: per point, the seat's body that carries it (null for a fixed light); a carried light follows the body
	// every frame, as the host's rows do (ONE-quest-lights).
	void ShowReplica(const TArray<FVector>& Points, const TArray<AActor*>& Carriers);
	// CL-385: white_units and the talk white, one step for every seat, run each frame by Tick (a figure's parts can be
	// rebuilt): the carriers whose light shows (LitQuest) and the units with a pending topic for this seat's player
	// (LitTalk); a body that left a list loses that white. The host passes its rows' units and TalkLit (WhitenRows), a
	// guest its replicas of the host's lists (ShowReplicaWhites).
	void Whiten(const TArray<AActor*>& Carriers, const TArray<AActor*>& Talk);
	// A co-op guest: its bodies for the host's QuestCarriers and its own TalkLit; Tick whitens them every frame.
	void ShowReplicaWhites(const TArray<AActor*>& Carriers, const TArray<AActor*>& Talk);
	// The shown lights' points and carriers (null for a map object's), for the guest view.
	void ShownRows(TArray<FVector>& Points, TArray<const AEIUnit*>& Carriers) const;
	int32 ReplicaShown() const { return ReplicaLights.Num(); }
	int32 Made = 0, Removed = 0;
	float Intensity = 0.0f;  // the last light's
	FString FirstInfo;
	// GitHub #283: the first shown light as drawn (place in cm, radius, intensity, visible, registered, units).
	FString FirstLightState() const;

private:
	struct FRow
	{
		int64 Nid = 0;
		std::string Info;
		TWeakObjectPtr<AEIUnit> Unit;
		bool bUnit = false;
		FVector Fixed = FVector::ZeroVector;  // a map object's point (Unreal)
		float Last = 0.0f;  // A new carrier has no light, the same state as an unset quest variable.
		TObjectPtr<UPointLightComponent> Light;
	};
	void Scan();
	void AddRows();
	bool HasRow(int64 Nid) const;
	int32 AddedRows = 0;  // rows of the map's AddedQuestUnits
	TArray<TWeakObjectPtr<AEIUnit>> TalkLit;
	// CL-179: each present guest's own white (Briefings.pending_for(player)), by owner.
	TMap<int64, TArray<TWeakObjectPtr<AEIUnit>>> GuestTalkLit;
	// One player's white: the scan below with that player's topics, Prev kept while a conversation runs.
	TArray<TWeakObjectPtr<AEIUnit>> TalkWanted(int64 Player, const TArray<TWeakObjectPtr<AEIUnit>>& Prev);
	void Switch(FRow& Row, float Value);
	UPointLightComponent* MakeLight();
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPointLightComponent>> ReplicaLights;
	TArray<TWeakObjectPtr<AActor>> ReplicaCarriers;
	TArray<TWeakObjectPtr<AActor>> ReplicaWhiteCarriers, ReplicaWhiteTalk;  // ShowReplicaWhites
	// The figures the last Whiten lit, per reason, so a body that left its list loses that white.
	TArray<TWeakObjectPtr<UEIFigureComponent>> WhiteCarriers, WhiteTalk;
	void WhitenRows();  // the host's lists: its shown rows' units and TalkLit
	bool bReplica = false;
	bool bSampledGain = false;
	void Remove(FRow& Row);
	bool Current(const FRow& Row) const;
	FVector Anchor(const FRow& Row) const;
	float Value(const std::string& Info) const;
	TWeakObjectPtr<AEIMapActor> Map;
	std::string ZoneId;
	TArray<FRow> Rows;
	float ScanLeft = 0.0f;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPointLightComponent>> Lights;
};
