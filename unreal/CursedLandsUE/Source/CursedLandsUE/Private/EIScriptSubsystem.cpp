#include "EIScriptSubsystem.h"
#include "EIFormats_godotimport.h"
#include "EIMods.h"
#include "EICampGrants.h"
#include "EICampaignViewController.h"
#include "EICoopBroadcast.h"
#include "EIFormats_console.h"
#include "EIFormats_fog.h"
#include "EngineUtils.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionIdentity.h"
#include "EILmp.h"
#include "EIOptions.h"
#include "EIFormats_gipatarrival.h"
#include "EIFormats_catacomb.h"
#include "EIFormats_astralscript.h"
#include "EISideQuests.h"

#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "EIFormats.h"
#include "EIFormats_navheight.h"
#include "EIFormats_shops.h"
#include "EIFormats_training.h"
#include "EIHostilitySubsystem.h"
#include "EILever.h"
#include "EISpells.h"
#include "EITraps.h"
#include "EIAudioSubsystem.h"
#include "EIGameData.h"
#include "EILightning.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIMusicSubsystem.h"
#include "EIHUD.h"
#include "EIMovieSubsystem.h"
#include "EIBriefings.h"
#include "EIDaylightSubsystem.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "EIPlayGameMode.h"
#include "EIGameplaySettings.h"
#include "EIPlayGameState.h"
#include "EIQuestBird.h"
#include "EIQuestLights.h"
#include "EIScript.h"
#include "EIFormats_script_queries.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "AIController.h"
#include "Engine/DamageEvents.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Sight.h"

#include <cmath>
#include <unordered_set>

DEFINE_LOG_CATEGORY_STATIC(LogEIScript, Log, All);

using ei::script::Value;
using ei::script::VM;

namespace
{
// CampaignState.HOUR_SECONDS: 900 logic ticks.
constexpr float HourSeconds = 900.0f * 0.055f;
constexpr int64 PartyIdBase = int64(1) << 32;
const FName ScriptPointLightTag(TEXT("EIScriptPointLight"));

template <typename LightComponent>
void KeepScriptLightUnshadowed(LightComponent& Light)
{
	// NvRTX's sampled direct pass traces occlusion even for lights with CastShadows off.
	// Authored sources such as the Suslanger braziers sit inside their scenery. Keep
	// their unshadowed direct light in the regular pass, including on co-op replicas.
	if constexpr (requires { Light.bSupportSampledLighting = false; })
	{
		Light.bSupportSampledLighting = false;
		Light.MarkRenderStateDirty();
	}
}

FVector2D EIOf(const FVector& L) { return FVector2D(L.X / 100.0, -L.Y / 100.0); }

// world.gd's script diplomacy: -1 war, 0 neutral, 1 alliance; the .mob table 2 / 1 / 0.

// world.gd water_levels as kept on the subsystem (material -> ticks, offset, step).
ei::script::WaterLevels LevelsIn(const TMap<int32, FVector>& In)
{
	ei::script::WaterLevels W;
	for (const TPair<int32, FVector>& P : In)
	{
		W.levels[P.Key] = {int(P.Value.X), float(P.Value.Y), float(P.Value.Z)};
	}
	return W;
}

TMap<int32, FVector> LevelsOut(const ei::script::WaterLevels& W)
{
	TMap<int32, FVector> Out;
	for (const auto& [M, E] : W.levels)
	{
		Out.Add(M, FVector(double(E.ticks), double(E.offset), double(E.step)));
	}
	return Out;
}

}  // namespace

bool UEIScriptSubsystem::IsScriptPointLight(const UPointLightComponent& Light)
{
	return Light.ComponentHasTag(ScriptPointLightTag);
}

// The world builtins of vm.gd _call over the play slice.
struct FEIScriptHost : public ei::script::Host, public ei::script::QueryFacts
{
	UEIScriptSubsystem& S;
	FRandomStream Rng;
	explicit FEIScriptHost(UEIScriptSubsystem& In) : S(In), Rng(int32(FPlatformTime::Cycles())) {}

	AEIUnit* Unit(int64 Id) const
	{
		// During a revisit's catch-up the party is out of the world (0x5957e0, StoreUnits 0x590a40): a script that
		// kept a hero's id resolves nothing (ACC-53f4846). bAbsent is set for the catch-up alone (EIAbsence.cpp).
		AEIUnit* U = S.FindScriptUnit(Id);
		return U && U->bAbsent ? nullptr : U;
	}
	AEIUnit* Unit(const Value& V) const { return V.kind == Value::Obj ? Unit(V.obj) : nullptr; }
	static Value Of(const AEIUnit* U) { return Value::object(U ? U->ScriptId : 0); }
	static float Num(const std::vector<Value>& A, size_t K) { return K < A.size() ? VM::num(A[K]) : 0.0f; }
	// A string argument (the original passes sfx.res paths as strings).
	static FString Str(const std::vector<Value>& A, size_t K) { return K < A.size() && A[K].kind == Value::Str ? FString(UTF8_TO_TCHAR(A[K].str.c_str())) : FString(); }
	static const Value& Arg(const std::vector<Value>& A, size_t K)
	{
		static const Value None;
		return K < A.size() ? A[K] : None;
	}
	static Value Bool(bool B) { return Value::number(B ? 1.0f : 0.0f); }
	FVector Ground(float X, float Y) const
	{
		const float H = S.Map.IsValid() ? S.Map->HeightAtEI(X, Y) : 0.0f;
		return FVector(X * 100.0f, -Y * 100.0f, H * 100.0f);
	}

	virtual bool valid(int64_t Id) const override
	{
		return Unit(Id) != nullptr || S.Tombs.Contains(Id) || S.Objects.Contains(Id);
	}
	virtual bool busy(int64_t Id) const override
	{
		const AEIUnit* U = Unit(Id);
		return U && S.IsScriptBusy(U);
	}
	virtual bool visibilityTarget(const Value& V) const override
	{
		// scene_visibility.gd: never a dead unit, a hero or a player's unit.
		const AEIUnit* U = Unit(V);
		return !U || (U->IsAlive() && !U->bPlayerUnit);
	}
	virtual bool livingGuard(int64_t Id) const override
	{
		const AEIUnit* Guard = Unit(Id);
		return Guard && Guard->IsAlive();
	}
	virtual std::vector<PrisonActor> prisonActors() const override { return S.PrisonActors(); }
	virtual void gipatArrivalParticles() override
	{
		// Future guest presentation remains closed until the actual owner/effect
		// fixture and campaign travel qualify it. This is not FX replication.
		constexpr bool bGipatGuestPresentationQualified = false;
#if UE_BUILD_SHIPPING
		constexpr bool bGipatGuestProbe = false;
#else
		static const bool bGipatGuestProbe = FParse::Param(FCommandLine::Get(), TEXT("EIGipatArrivalGuestProbe"));
#endif
		if (!bGipatGuestPresentationQualified && !bGipatGuestProbe) return;
		const auto Mode = S.GetWorld() ? S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
		const auto Data = UEIGameDataSubsystem::Get(&S);
		const auto Session = UEICoopSessionSubsystem::Get(&S);
		if (!Mode || !Data || !Data->IsOpen() || Data->CampaignId() != TEXT("lost_in_astral") || Mode->CurrentZone != TEXT("gz7g") || !Session) return;
		std::vector<std::pair<int64, TWeakObjectPtr<AEIUnit>>> Guests;
		TSet<AEIUnit*> Have;
		for (AEIUnit* U : Own())
		{
			int64 HumanOwner = -1; uint64 Epoch = 0; bool HumanHero = false;
			if (!U || Have.Contains(U)) continue;
			const bool Controlled = Session->ReadControlledHuman(U, HumanOwner, Epoch, &HumanHero);
			if (!ei::gipatarrival::eligible({HumanOwner, Controlled, HumanHero, U->MercNumber >= 0, U->bPet,
				U == PartyAt(0) || U == PartyAt(1), U->IsAlive(), !U->bScriptHidden})) continue;
			Have.Add(U); Guests.push_back({HumanOwner, U});
		}
		std::sort(Guests.begin(), Guests.end(), [](const auto& A, const auto& B) { return A.first < B.first; });
		for (const auto& Guest : Guests)
		{
			AEIUnit* U = Guest.second.Get(); int64 HumanOwner = -1; uint64 Epoch = 0; bool HumanHero = false;
			if (!U) continue;
			const bool Controlled = Session->ReadControlledHuman(U, HumanOwner, Epoch, &HumanHero);
			if (HumanOwner != Guest.first || !ei::gipatarrival::eligible({HumanOwner, Controlled, HumanHero, U->MercNumber >= 0, U->bPet,
				U == PartyAt(0) || U == PartyAt(1), U->IsAlive(), !U->bScriptHidden})) continue;
			if (S.FxAuto >= 0 || S.FxAuto == MIN_int32) break;
			const FVector At = U->GetActorLocation(); bool Known = true;  // -1: the builtin takes the next negative id
			call("CreateParticleSource", {Value::number(-1.0f), Value::number(float(At.X / 100)), Value::number(float(-At.Y / 100)),
				Value::number(8), Value::number(1), Value::string("teleport")}, Known);
		}
	}
	virtual std::string currentParty() const override
	{
		const AEIPlayGameMode* Mode = S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
		return Mode ? TCHAR_TO_UTF8(*Mode->CurrentParty) : "";
	}
	virtual bool leverEnabled(int64_t Id, bool& bEnabled) const override
	{
		const AEILever* Lever = S.Map.IsValid() ? S.Map->FindLever(Id) : nullptr;
		if (!Lever) return false;
		bEnabled = Lever->Rules.enabled;
		return true;
	}
	virtual std::vector<int64_t> additionalParty() const override
	{
		std::vector<int64_t> Out;
		TArray<AEIUnit*> Have;
		for (AEIUnit* U : Own())
		{
			if (!U->bPlayerUnit || U->bPet || Have.Contains(U)
				|| (!S.bRosterAway && (U == PartyAt(0) || U == PartyAt(1)))) continue;
			Have.Add(U);
			Out.push_back(U->ScriptId);
		}
		return Out;
	}
	virtual std::vector<int64_t> coopHeroes() const override
	{
		// GH-305: RemakeCoopAny's other players: the connected guests' heroes here (the host's is the authored one).
		std::vector<int64_t> Out;
		for (const AEIUnit* U : S.GuestHeroesHere()) Out.push_back(U->ScriptId);
		return Out;
	}
	virtual std::vector<PatrolTarget> patrolTargets(int64_t Intruder, bool bWholeParty) const override
	{
		std::vector<PatrolTarget> Out;
		auto AddLiving = [&](const AEIUnit* Target)
		{
			if (Target && Target->IsAlive() && !Target->bScriptHidden)
			{
				// PAR-7c5cfc8: the logical spot, as CL-540's other script reads (the drawn actor trails it by a tick).
				const FVector2D At = EIOf(Target->LogicLocation());
				Out.push_back({{float(At.X), float(At.Y)}, [this, Target](int64_t GuardId)
				{
					const AEIUnit* Guard = Unit(GuardId);
					const AEIUnitAI* AI = Guard ? Cast<AEIUnitAI>(Guard->GetController()) : nullptr;
					return AI && AI->SensesNow(Target);
				}});
			}
		};
		if (!bWholeParty)
		{
			AddLiving(Unit(Intruder));
		}
		else if (const AEIPlayGameMode* Mode = S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
		{
			// world.party_units includes tamed and script-controlled units,
			// even when a travelling pet was deployed without a script id.
			for (const AEIUnit* U : Mode->Units)
			{
				if (U && U->bPlayerUnit) AddLiving(U);
			}
		}
		return Out;
	}
	virtual bool position(int64_t Id, float& X, float& Y) const override
	{
		FVector2D P;
		if (!Where(Id, P))
		{
			X = Y = 0.0f;
			return false;
		}
		X = float(P.X);
		Y = float(P.Y);
		return true;
	}
	bool Where(int64 Id, FVector2D& Out) const
	{
		if (const AEIUnit* U = Unit(Id))
		{
			// CL-540: where the grid has the unit (unit.gd pos, game.exe's unit position), not its drawn actor, which
			// trails it by up to a tick: a VCheck ring saw the hero cross it late.
			Out = EIOf(U->LogicLocation());
			return true;
		}
		if (const UEIScriptSubsystem::FTomb* T = S.Tombs.Find(Id))
		{
			Out = T->Pos;
			return true;
		}
		if (const UEIScriptSubsystem::FObject* O = S.Objects.Find(Id))
		{
			Out = FVector2D(O->Pos.X, O->Pos.Y);
			return true;
		}
		Out = FVector2D::ZeroVector;
		return false;
	}
	virtual uint32_t random() override { return Rng.GetUnsignedInt(); }
	virtual bool astralCampaign() const override
	{
		const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(&S);
		return Data && Data->IsOpen() && Data->CampaignId() == TEXT("lost_in_astral");
	}
	// ---- what ei::script::objectQuery reads
	virtual ei::script::ObjectFacts object(int64_t Id) const override
	{
		ei::script::ObjectFacts F;
		FVector2D P;
		F.exists = Where(Id, P);
		F.x = P.X;
		F.y = P.Y;
		if (const AEIUnit* U = Unit(Id))
		{
			F.unit = true;
			F.objectZ = U->ScriptPlacementZ;
			F.alive = U->IsAlive();
			F.looted = U->bLooted;
			F.blocked = U->bScriptBlocked;
			F.hp = U->HP;
			F.maxHp = U->Stats.MaxHP;
			F.mana = U->Mana;
			F.maxMana = U->Stats.MaxMana;
			F.player = U->Side;  // SetPlayer's faction
		}
		if (const UEIScriptSubsystem::FTomb* T = S.Tombs.Find(Id))
		{
			F.tomb = true;
			F.looted = F.looted || T->bLooted;
		}
		if (const UEIScriptSubsystem::FObject* O = F.unit ? nullptr : S.Objects.Find(Id))
		{
			F.object = true;
			F.objectZ = float(O->Pos.Z);
		}
		return F;
	}
	virtual bool hasMap() const override { return S.Map.IsValid(); }
	virtual float groundHeight(float X, float Y) const override { return S.Map->HeightAtEI(X, Y); }
	virtual double unitGroundHeight(float X, float Y) const override { return S.Map->StandableHeightAtEI(X, Y); }
	virtual double quantizedHeight(float X, float Y) const override { return S.Map->QuantizedHeightAtEI(X, Y); }
	virtual int leverState(int64_t Id) const override
	{
		const AEILever* L = S.Map.IsValid() ? S.Map->FindLever(Id) : nullptr;
		return L ? L->State() : 0;
	}
	virtual float money() const override
	{
		const AEIPlayGameState* GS = Purse();
		return GS ? float(GS->Money) : 0.0f;
	}
	virtual bool hasQuestItem(const Value& Item) const override { return BagQuestItem(QuestKey(QuestName(Item))) != nullptr; }
	virtual float worldHour() const override { return S.WorldHour; }
	// One player rule for the grants and the GS variables (AUD-ae71632): 0, or a seated co-op player.
	virtual bool playerExists(int Player) const override
	{
		// A revisit's catch-up runs with no player in the world, the host's and every guest's alike (ACC-53f4846).
		if (AEIPlayGameMode::AbsenceRunning(&S)) return false;
		const UEICoopSessionSubsystem* Co = UEICoopSessionSubsystem::Get(&S);
		return Player == 0 || (Player > 0 && Co && Co->HasSeat(Player));
	}
	// Player zero's looted items (AEIPlayGameState::ItemsLooted); no other player has a record here.
	virtual int lootItems(int Player) const override
	{
		const AEIPlayGameState* GS = Player == 0 ? Purse() : nullptr;
		return GS ? GS->ItemsLooted : 0;
	}
	virtual int partyCount() const override { return S.Party.Num(); }
	virtual int64_t partyMember(int K) const override { const AEIUnit* U = PartyAt(K); return U ? U->ScriptId : 0; }
	virtual bool partyMemberAlive(int K) const override { const AEIUnit* U = PartyAt(K); return U && U->IsAlive(); }
	virtual bool rosterAway() const override { return S.bRosterAway; }
	// vm.gd _story_records outside LMP: a seated session player's records are the shared story party.
	virtual bool storyPlayer(int Player) const override
	{
		if (Player == 0) return true;
		const UEICoopSessionSubsystem* Co = UEICoopSessionSubsystem::Get(&S);
		return Co && Player > 0 && Co->HasSeat(Player);
	}

	TArray<AEIUnit*, TInlineAllocator<8>> LmpParty(int Player) const
	{
		TArray<AEIUnit*, TInlineAllocator<8>> Records;
		int64 Owner = 0;
		if (Player != 0)
		{
			const auto* Session = UEICoopSessionSubsystem::Get(&S);
			if (!Session) return Records;
			for (AEIUnit* Hero : Session->ConnectedGuestHeroes())
			{
				if (!Hero || Hero->GetWorld() != S.GetWorld()) continue;
				const int64 Candidate = Session->HeroOwner(Hero);
				if (Session->SeatOfOwner(Candidate) != Player) continue;
				Owner = Candidate;
				Records.Add(Hero);
				break;
			}
			if (Records.IsEmpty()) return Records;
		}
		// The primary comes before the recruited members, followed by units explicitly
		// added to the player's control. Dead and hidden records still occupy their slot.
		for (const auto* List : {&S.Party, &S.Controlled})
			for (const auto& Entry : *List)
				if (auto* U = Entry.Get(); U && EICoopCommand::Commander(U) == Owner)
					Records.AddUnique(U);
		return Records;
	}

	virtual int64_t playerMember(int Player, int Slot) const override
	{
		if (!EILmp::Active(&S)) return partyMember(Slot);
		const auto Records = LmpParty(Player);
		return Records.IsValidIndex(Slot) ? Records[Slot]->ScriptId : 0;
	}

	virtual int livingMembers(int Player) const override
	{
		if (!EILmp::Active(&S)) return QueryFacts::livingMembers(Player);
		int Living = 0;
		for (const AEIUnit* U : LmpParty(Player)) Living += U->IsAlive() ? 1 : 0;
		return Living;
	}

	const ei::Database* Db() const
	{
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(&S);
		return Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	}
	AEIPlayGameState* Purse() const { return S.GetWorld() ? S.GetWorld()->GetGameState<AEIPlayGameState>() : nullptr; }
	// vm.gd _quest_item_name: a name (lowercased) or a quest_items script id.
	std::string QuestName(const Value& V) const
	{
		if (V.kind == Value::Str)
		{
			return TCHAR_TO_UTF8(*FString(UTF8_TO_TCHAR(V.str.c_str())).ToLower());
		}
		const ei::Database* D = Db();
		const int Id = int(VM::num(V));
		return D ? ei::play::questItemByScriptId(*D, Id) : std::to_string(Id);
	}
	std::string QuestKey(const std::string& Name) const
	{
		const ei::Database* D = Db();
		return D ? ei::play::questItemKey(*D, Name) : Name;
	}
	// The party bag's quest item with that key (Session.have_quest_item, single player).
	const FString* BagQuestItem(const std::string& Key) const
	{
		const AEIPlayGameState* GS = Purse();
		const ei::Database* D = Db();
		if (!GS || !D)
		{
			return nullptr;
		}
		for (const TPair<FString, int32>& Item : GS->Bag)
		{
			const std::string Id = TCHAR_TO_UTF8(*Item.Key);
			if (Item.Value > 0 && ei::play::itemKind(*D, Id) == "quest" && ei::play::questItemKey(*D, Id) == Key)
			{
				return &Item.Key;
			}
		}
		return nullptr;
	}
	// _remove_carried_quest: the first match leaves each of the unit's views.
	void RemoveCarried(AEIUnit* U, const std::string& Key) const
	{
		auto Drop = [&](TArray<FString>& Items)
		{
			for (int32 I = 0; I < Items.Num(); ++I)
			{
				if (QuestKey(ei::play::parseStack(TCHAR_TO_UTF8(*Items[I])).id) == Key)
				{
					Items.RemoveAt(I);
					return true;
				}
			}
			return false;
		};
		bool bAny = Drop(U->QuestItems);
		if (U->HasPockets())
		{
			TArray<FString> Pockets = U->Pockets();
			if (Drop(Pockets))
			{
				U->SetPockets(Pockets);
				bAny = true;
			}
		}
		bAny |= Drop(U->Loot);
		S.UnitQuestItemsRemoved += bAny ? 1 : 0;
	}
	virtual void varChanged(const std::string& Key) override
	{
		++S.VarChanges;
		S.OnVarChanged(Key);
	}
	virtual bool gameHours(float& Out) const override
	{
		Out = float(S.GameHours);
		return true;
	}
	virtual void setGameHours(float Hours) override
	{
		S.GameHours = Hours;
	}

	// The party units of the script's player 0 that are alive and shown (_own_units).
	TArray<AEIUnit*> Own() const
	{
		TArray<AEIUnit*> Out;
		for (const TArray<TWeakObjectPtr<AEIUnit>>* List : {&S.Party, &S.Controlled})
		{
			for (const TWeakObjectPtr<AEIUnit>& W : *List)
			{
				if (AEIUnit* U = W.Get(); U && U->IsAlive() && !U->bScriptHidden)
				{
					Out.Add(U);
				}
			}
		}
		return Out;
	}
	// Noticed through the tick's memo (UEIScriptSubsystem::SightMemo): the same watcher asked again in the same tick,
	// with only queries run since, gets the list it had.
	void NoticedOf(const AEIUnit* W, TArray<AEIUnit*>& Out) const
	{
		if (S.bSightMemo)
		{
			if (const TArray<AEIUnit*>* Kept = S.SightMemo.Find(W))
			{
				for (AEIUnit* U : *Kept) Out.AddUnique(U);
				return;
			}
		}
		TArray<AEIUnit*> Own;
		Noticed(W, Own);
		++S.NoticeScans;
		if (S.bSightMemo) S.SightMemo.Add(W, Own);
		for (AEIUnit* U : Own) Out.AddUnique(U);
	}
	// vm.gd PURE_CALLS: the builtins that only read (no world, unit, group or campaign change).
	static bool PureQuery(const std::string& Name)
	{
		static const std::unordered_set<std::string> Pure = {"Not", "IsEqual", "IsLess", "IsGreater", "IsEqualString", "Add",
			"Sub", "Mul", "Div", "Random", "GSGetVar", "GetObject", "GetObjectByID", "GetObjectByName", "GetObjectID", "GroupSize",
			"GroupHas", "GroupCross", "UnitSee", "GroupSee", "PlayerSee", "GetUnitOfPlayer", "GetLeader", "GetMercsNumber", "GetX",
			"GetY", "GetZ", "GetZValue", "HP", "MaxHP", "GetMoney", "GetFutureX", "GetFutureY", "DistanceUnitUnit",
			"DistanceUnitPoint", "UnitInSquare", "IsDead", "IsAlive", "IsEnemy", "IsPlayerInDanger", "IsUnitVisible", "WasLooted",
			"IsUnitBlocked", "GetDiplomacy", "IsInArea", "GetLeverState", "HaveItem", "GetWorldTime", "Any", "Every",
			"RemakePartyAny", "RemakeNearestParty", "RemakeTrapActor", "RemakeCoopAny"};
		return Pure.count(Name) != 0;
	}
	// UnitSee / GroupSee: what the watchers notice (their sight perception).
	static void Noticed(const AEIUnit* W, TArray<AEIUnit*>& Out)
	{
		AEIUnitAI* AI = W ? Cast<AEIUnitAI>(W->GetController()) : nullptr;
		const UAIPerceptionComponent* P = AI ? AI->GetPerceptionComponent() : nullptr;
		if (!P)
		{
			return;
		}
		// vm.gd _noticed: the retained list (hostiles stay noticed at any distance),
		// brought up to date with what the watcher perceives now.
		TArray<AEIUnit*> Known;
		AI->NoticedUnits(Known);
		// A frozen watcher has no sense running and the sense never reports a friend, while the
		// noticed list holds any unit: perceive on demand, as ai.player_perceive (the Foothills'
		// sighting triggers poll units far from the party; gz16h's end waits for the party to
		// see a friendly rebel).
		if (W->IsAlive())
		{
			for (TActorIterator<AEIUnit> It(W->GetWorld()); It; ++It)
			{
				// ai.gd player_perceive files a dead unit under seen_corpses, never under noticed: a corpse is not
				// seen (gz3g's "P See WW" fired on the White Wolf's body once the party stood by it).
				// The scan's envelope holds every sense SensesNow tries: the visual notice radius, the
				// peripheral range and the life sense (port audit AUD-feb0e54: a living target 14 m behind a
				// watcher of sight 10 m, life sense 15 m, was cut before the life-sense check).
				const float Dist = FVector::Dist(It->GetActorLocation(), W->GetActorLocation());
				const float Flat = FVector::Dist2D(It->GetActorLocation(), W->GetActorLocation());  // CanBeSeenFrom's DistM
				const bool bInReach = Dist <= AI->NoticeRadius(*It, false) || Flat <= W->Stats.Peripheral
					|| ei::fog::lifeSees(W->LifeSense(), It->LifeDetect(), Flat / 100.0f, false);
				if (*It != W && It->IsAlive() && bInReach && AI->SensesNow(*It))
				{
					Known.AddUnique(*It);
				}
			}
		}
		for (AEIUnit* U : Known)
		{
			if (U && U != W && !U->bScriptHidden)
			{
				Out.AddUnique(U);
			}
		}
	}
	std::vector<int64_t> Ids(const TArray<AEIUnit*>& Units) const
	{
		std::vector<int64_t> Out;
		for (const AEIUnit* U : Units)
		{
			Out.push_back(U->ScriptId);
		}
		return Out;
	}
	TArray<AEIUnit*> Group(const Value& V) const
	{
		TArray<AEIUnit*> Out;
		if (V.kind == Value::Obj)
		{
			if (AEIUnit* U = Unit(V.obj))
			{
				Out.Add(U);
			}
		}
		else if (V.kind == Value::Group)
		{
			for (int64_t Id : V.group)
			{
				if (AEIUnit* U = Unit(Id))
				{
					Out.Add(U);
				}
			}
		}
		return Out;
	}
	// With bCorpses, the visible group IsUnitVisible (0xe5) reads: also the watchers' seen corpses (vm.gd
	// _player_visible(true), the original 0x66e0f0); PlayerSee leaves them out.
	TArray<AEIUnit*> PlayerVisible(int Player = 0, bool bCorpses = false) const
	{
		TArray<AEIUnit*> Watchers;
		const bool bLmp = EILmp::Active(&S);
		if (bLmp)
		{
			for (AEIUnit* U : LmpParty(Player))
				if (U->IsAlive() && !U->bScriptHidden) Watchers.Add(U);
		}
		else
		{
			if (!storyPlayer(Player)) return {};
			// Every player's units, a menu-session guest's primary too (ONE-heroes).
			Watchers = S.PlayersHeroesHere();
		}
		// AUD-947c6c4: the player's running Clairvoyance group first (PlayerSee copies 0x50f8 before its units).
		TArray<AEIUnit*> Out;
		if (const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(&S))
		{
			TArray<AEIUnit*> Party;
			if (bLmp) Party.Append(LmpParty(Player));
			Spells->ClairvoyanceSeen([&](const AEIUnit* C) { return bLmp ? Party.Contains(C) : C->bPlayerUnit; }, Out);
		}
		for (AEIUnit* W : Watchers) Out.AddUnique(W);
		for (const AEIUnit* W : Watchers)
		{
			NoticedOf(W, Out);
		}
		for (const AEIUnit* W : bCorpses ? Watchers : TArray<AEIUnit*>())
		{
			if (const AEIUnitAI* AI = Cast<AEIUnitAI>(W->GetController()))
			{
				for (const TWeakObjectPtr<AEIUnit>& C : AI->SeenCorpses)
				{
					if (AEIUnit* Body = C.Get()) Out.AddUnique(Body);
				}
			}
		}
		return Out;
	}
	bool InDanger() const
	{
		// ACC-2457ef6: game.exe's IsPlayerInDanger reads the party state 2, the one party rule
		// (AEIUnitAI::InDangerAmong), here over the script's own units (a guest's heroes count as the host's).
		const TArray<AEIUnit*> Mine = Own();
		return AEIUnitAI::InDangerAmong(S.GetWorld(), [&Mine](const AEIUnit* P) { return Mine.Contains(P); });
	}
	// A unit the script's motivations apply to: not a party hero.
	static AEIUnitAI* Npc(AEIUnit* U) { return U && !U->bPlayerUnit && U->IsAlive() ? Cast<AEIUnitAI>(U->GetController()) : nullptr; }
	// vm.gd _mode "none": the motivation goes and the order under way runs. Only a
	// calm walk or look round (no order in the remake's sense) ends here.
	static void CalmNoStop(AEIUnitAI& AI, const FVector& Point)
	{
		if (AI.IsOrdered() || AI.IsCasting())
		{
			AI.Configure(0, -1.0f, Point);
			AI.bScriptCalm = true;
			AI.ScriptPoint = Point;
		}
		else
		{
			AI.ScriptCalm(0, Point);
		}
	}
	AEIUnit* PartyAt(int32 K) const
	{
		AEIUnit* U = S.Party.IsValidIndex(K) ? S.Party[K].Get() : nullptr;
		return U && U->bAbsent ? nullptr : U;  // away for a revisit's catch-up (ACC-53f4846)
	}
	// GetObjectByName: a unit by its name id, "hero" the main hero (the first
	// of _story_records: none while the roster is away, between SetCurrentParty
	// and the new party's deployment), else a unit or object by its .mob name
	// (case-insensitive); none: null.
	Value ByName(const std::string& Text) const
	{
		const int64 NameId = ei::script::nameId(Text);
		// The original (4b56c0 -> 593aa0) looks the hash up in the server's one object index: units and
		// scenery alike (port audit AUD-ab2a95f: a lever whose NID is its script alias's hash).
		if (Unit(NameId) || S.Objects.Contains(NameId))
		{
			return Value::object(NameId);
		}
		const FString Want(UTF8_TO_TCHAR(Text.c_str()));
		if (Want.Equals(TEXT("hero"), ESearchCase::IgnoreCase))
		{
			return S.bRosterAway ? Value() : Of(PartyAt(0));
		}
		for (const TPair<int64, TWeakObjectPtr<AEIUnit>>& P : S.ById)
		{
			if (const AEIUnit* U = P.Value.Get(); U && U->MobName.Equals(Want, ESearchCase::IgnoreCase))
			{
				return Value::object(P.Key);
			}
		}
		for (const TPair<int64, UEIScriptSubsystem::FObject>& P : S.Objects)
		{
			if (P.Value.Name.Equals(Want, ESearchCase::IgnoreCase))
			{
				return Value::object(P.Key);
			}
		}
		return Value();
	}

	virtual Value call(const std::string& Name, const std::vector<Value>& A, bool& bKnown) override
	{
		const int32 N = int32(A.size());
		// The script fx sources' id (particles, sound loops, point lights, lightning): rounded, as the original's create
		// (0x4bd9a0) reads it, by every command of that id space (PAR-276702e: before, only the creates rounded and the
		// moves, sets and deletes truncated, so a fractional id never reached its own source).
		const auto FxId = [&]() { return N > 0 ? FMath::RoundToInt(Num(A, 0)) : 0; };
		UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(&S);
		if (!S.SightMemo.IsEmpty() && !PureQuery(Name))
		{
			S.SightMemo.Reset();  // this builtin may change what units notice
		}
		if (Name == "HaveItem")
		{
			++S.ItemChecks;
		}
		if (Value Answer; ei::script::objectQuery(Name, A, *this, Answer))
		{
			return Answer;
		}
		// ---- object lookup
		if (Name == "GetObject" || Name == "GetObjectByID")
		{
			const int64 Id = Name == "GetObject" ? int64(Num(A, 0)) : int64(FCString::Atoi64(UTF8_TO_TCHAR(VM::text(Arg(A, 0)).c_str())));
			// world.remove_looted: a looted body is off the server, so a lookup finds nothing and a
			// script's "Not IsAlive, Not IsDead" reads the body as taken (Lost in Astral's nugget carrier,
			// gz3h q16h). A reference a group already holds keeps its tomb and stays dead (vm.gd _get_object).
			const UEIScriptSubsystem::FTomb* Tomb = Unit(Id) ? nullptr : S.Tombs.Find(Id);
			return valid(Id) && !(Tomb && Tomb->bLooted && !S.Objects.Contains(Id)) ? Value::object(Id) : Value();
		}
		if (Name == "GetObjectByName")
		{
			return ByName(VM::text(Arg(A, 0)));
		}
		// ---- unit queries
		if (Name == "GetZValue")
		{
			return Value::number(S.Map.IsValid() ? float(S.Map->QuantizedHeightAtEI(Num(A,0),Num(A,1))) : 0.0f);
		}
		if (Name == "IsEnemy")
		{
			const AEIUnit* U = Unit(Arg(A, 0));
			return Bool(U && U->AttitudeToSide(int32(Num(A, 1)) & 31) == ETeamAttitude::Hostile);
		}
		if (Name == "IsPlayerInDanger")
		{
			return Bool(InDanger());
		}
		if (Name == "UnitSee" || Name == "GroupSee")
		{
			TArray<AEIUnit*> Out;
			for (const AEIUnit* W : Group(Arg(A, 0)))
			{
				NoticedOf(W, Out);
			}
			return Value::groupOf(Ids(Out));
		}
		if (Name == "PlayerSee")
		{
			return Value::groupOf(Ids(PlayerVisible(int32(Num(A, 0)))));
		}
		if (Name == "IsUnitVisible")
		{
			const AEIUnit* U = Unit(Arg(A, 0));
			return Bool(U && PlayerVisible(0, true).Contains(U));
		}
		// ---- unit control
		if (Name == "Crawl" || Name == "Lie" || Name == "Stand" || Name == "Walk" || Name == "Run")
		{
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				const int32 Gait = Name == "Crawl" ? 1 : Name == "Lie" ? 0 : Name == "Run" ? 3 : 2;
				U->SetGait(Gait);
				S.Orders.FindOrAdd(U).bRun = Name == "Run";
				if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
				{
					AI->bScriptRun = Name == "Run";
				}
			}
			return Value();
		}
		if (Name == "RemakeEscapeMove")
		{
			// The authored hero order, then every guest hero runs (repairEscapeParty, CL-152).
			const Value Done = call(std::string("MoveToPoint"), A, bKnown);
			const TArray<AEIUnit*> Guests = S.GuestHeroesHere();
			for (int32 I = 0; I < Guests.Num(); ++I) S.RunEscapeGuest(Guests[I], I);
			return Done;
		}
		if (Name == "RemakeEscapeReady")
		{
			return Value::number(S.EscapeGuestsReady() ? 1.0f : 0.0f);
		}
		if (Name == "RemakeStoryFailureDue")
		{
			return Value::number(S.CoopPartyRecovers() ? 0.0f : 1.0f);  // CL-562
		}
		if (Name == "MoveToPoint")
		{
			AEIUnit* U = Unit(Arg(A, 0));
			if (U && U->IsAlive())
			{
				// Builtin 0x2: OrderMove without the double-click flag, so the unit
				// moves at its gait (script Run or the HUD's, whichever came last),
				// or runs outside the party while its combat flag is set
				// (tools/tests/original_move_gait.py).
				S.OrderStoryMove(U, Ground(Num(A, 1), Num(A, 2)), ei::play::orderRuns(true, U->bPlayerUnit, U->bGaitRun, false, U->bRunning));
				++S.Moves;
			}
			return Value();
		}
		if (Name == "RotateTo")
		{
			// vm.gd: a queued turn at the unit's own rate; SleepUntilIdle waits on it
			// (AI state 1). The angle is taken now, from where the unit stands.
			if (AEIUnit* U = Unit(Arg(A, 0)); U && U->IsAlive())
			{
				const FVector2D P = EIOf(U->LogicLocation());
				const float Dx = Num(A, 1) - float(P.X), Dy = Num(A, 2) - float(P.Y);
				UEIScriptSubsystem::FOrder& O = S.Orders.FindOrAdd(U);
				UEIScriptSubsystem::FOrder::FStep Step;
				Step.bTurn = true;
				Step.Yaw = FMath::RadiansToDegrees(FMath::Atan2(-Dy, Dx));
				O.Steps.Add(Step);
				O.State = 1;
				O.Target.Reset();
				++S.Rotations;
			}
			return Value();
		}
		if (Name == "SetCP" || Name == "SetCPFast")
		{
			// The object is put there at once; a unit drops what it was doing and stands.
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				S.RelocateUnit(U, Num(A, 1), Num(A, 2), N > 3 ? Num(A, 3) : 0.0f);
			}
			else if (UEIScriptSubsystem::FObject* O = Arg(A, 0).kind == Value::Obj ? S.Objects.Find(Arg(A, 0).obj) : nullptr; O && N >= 3)
			{
				FVector Target(Num(A, 1), Num(A, 2), N > 3 ? Num(A, 3) : 0.0f);
				if(S.Map.IsValid()){const auto P=S.Map->MovedObjectPosition(Arg(A,0).obj,{float(Target.X),float(Target.Y),float(Target.Z)});Target=FVector(P.x,P.y,P.z);}
				if(!S.Map.IsValid() || S.Map->SetQueryObjectPosition(Arg(A,0).obj,{float(Target.X),float(Target.Y),float(Target.Z)}))
				{
					O->Pos=Target;++S.Teleports;
					if(UEITrapSubsystem* Traps=UEITrapSubsystem::Get(&S))Traps->MoveTrap(Arg(A,0).obj,Target,S.Map.IsValid()?S.Map->HeightAtEI(float(Target.X),float(Target.Y)):0.0f);
					// 0x4b6760 case 0x8e: SetCP then stands the units the object covers beside it; SetCPFast does not (AUD-d0aea87).
					if(Name=="SetCP" && S.Map.IsValid())if(UEIGridNav* G=UEIGridNav::Get(S.Map.Get()))G->ObjectSettled(Arg(A,0).obj);
				}
			}
			return Value();
		}
		if (Name == "Idle")
		{
			// _um_clear(unit, "none") and the AI state reset; an order under way runs.
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				if (AEIUnitAI* AI = Npc(U))
				{
					CalmNoStop(*AI, U->GetActorLocation());
					AI->ScriptMotivations() = ei::play::Motivations();
					S.NoMotivation.Add(U);
				}
				if (UEIScriptSubsystem::FOrder* O = S.Orders.Find(U))
				{
					// Queued turns and clips, and the Run gait, stay.
					O->State = 0;
					O->bStoryFollow = false;
					if (!O->bRun && O->Steps.IsEmpty())
					{
						S.Orders.Remove(U);
					}
				}
				++S.Idles;
			}
			return Value();
		}
		// ---- motivations (vm.gd _um_clear, _um_add, _mode); never the party's
		if (Name == "UMClear" || Name == "UMPlayer")
		{
			if (AEIUnitAI* AI = Npc(Unit(Arg(A, 0))))
			{
				// vm.gd _mode: no order is stopped (builtin 0x24, "no order is stopped").
				CalmNoStop(*AI, AI->GetPawn()->GetActorLocation());
				ei::play::Motivations M;
				// The Player motivation engages the enemies it notices; no calm walk.
				M.player = Name == "UMPlayer";
				AI->ScriptMotivations() = M;
				AEIUnit* Cleared = Unit(Arg(A, 0));
				if (UEIScriptSubsystem::FOrder* O = S.Orders.Find(Cleared))
				{
					O->bStoryFollow = false;
				}
				if (Name == "UMClear")
				{
					// ai_busy: the state goes on the next AI tick, not at once.
					S.NoMotivation.Add(Cleared);
				}
				else
				{
					// _player: its AI state is reset (the move order it waited on and its target). AUD-1113c81: the
					// turns and clips already queued are the unit's commands, not AI state; the original dispatcher
					// and vm.gd leave them, so they still run.
					S.NoMotivation.Remove(Cleared);
					if (UEIScriptSubsystem::FOrder* Kept = S.Orders.Find(Cleared))
					{
						if (Kept->Steps.IsEmpty())
						{
							S.Orders.Remove(Cleared);
						}
						else
						{
							Kept->State = 0;
							Kept->Target.Reset();
						}
					}
				}
				++S.MotivationChanges;
			}
			return Value();
		}
		if (Name == "UMStandard" || Name == "UMAggression" || Name == "UMRevenge" || Name == "UMFear")
		{
			if (AEIUnitAI* AI = Npc(Unit(Arg(A, 0))))
			{
				ei::play::Motivations& M = AI->ScriptMotivations();
				if (Name == "UMFear")
				{
					M.fear = N < 2 || VM::truthy(Arg(A, 1), this) ? 1 : 0;
				}
				else
				{
					M.fight = true;
					M.revenge = Name == "UMRevenge";
					M.suspicion = M.suspicion || Name == "UMStandard";
					M.corpse = M.corpse || Name == "UMStandard";
				}
				++S.MotivationChanges;
			}
			return Value();
		}
		// AUD-e2ca8c8: game.exe dispatcher 0x4b6760. UMSuspection (0x2f) and UMCorpseWatcher (0x30) only add their
		// motivation (an existing one is replaced, not doubled). UMAg (0xc8) removes Suspection, Aggression/Revenge,
		// CorpseWatcher and Fear, then by its mode (fistp: rounded half to even; anything but 0-3 adds nothing)
		// 0 Fear(1), 1 Fear(0), 2 Revenge and Fear(0), 3 Aggression and Fear(0), each with Suspection and
		// CorpseWatcher. None touches the calm motivation, the Player one, the AI state, the target or orders.
		if (Name == "UMSuspection" || Name == "UMCorpseWatcher" || Name == "UMAg")
		{
			if (AEIUnitAI* AI = Npc(Unit(Arg(A, 0))))
			{
				ei::play::Motivations& M = AI->ScriptMotivations();
				if (Name == "UMSuspection") M.suspicion = true;
				else if (Name == "UMCorpseWatcher") M.corpse = true;
				else
				{
					M.suspicion = M.corpse = M.fight = M.revenge = false;
					M.fear = -1;
					const double Mode = std::nearbyint(double(Num(A, 1)));
					if (Mode >= 0.0 && Mode <= 3.0)
					{
						const int32 Picked = int32(Mode);
						M.fear = Picked == 0 ? 1 : 0;
						M.suspicion = M.corpse = true;
						M.fight = Picked >= 2;
						M.revenge = Picked == 2;
					}
				}
				++S.MotivationChanges;
			}
			return Value();
		}
		if (Name == "UMSentry" || Name == "Sentry" || Name == "UMGuard" || Name == "UMGuardEx" || Name == "Guard")
		{
			if (AEIUnitAI* AI = Npc(Unit(Arg(A, 0))))
			{
				const FVector Point = Ground(Num(A, 1), Num(A, 2));
				S.NoMotivation.Remove(Unit(Arg(A, 0)));
				if (UEIScriptSubsystem::FOrder* Order = S.Orders.Find(Unit(Arg(A, 0))))
				{
					Order->bStoryFollow = false;  // a new calm motivation stays
				}
				if (Name == "Guard" || Name == "Sentry")
				{
					// Both native orders replace the motivation list with a
					// new calm post, Aggression, Suspection, CorpseWatcher and Fear(0).
					ei::play::Motivations M;
					M.fight = M.suspicion = M.corpse = true;
					M.fear = 0;
					AI->ScriptMotivations() = M;
					AI->ScriptStop();
					S.Orders.Remove(Unit(Arg(A, 0)));
				}
				if (Name == "UMSentry" || Name == "Sentry")
				{
					AI->ScriptCalm(3, Point);
				}
				else
				{
					const float Radius = N > 3 && Num(A, 3) >= 0.0f ? Num(A, 3) * 100.0f : -1.0f;
					AI->ScriptCalm(1, Point, Radius, Name == "UMGuardEx" && N > 4 ? Num(A, 4) : -1.0f);
				}
				// vm.gd _mode: a sentry or guard goes to its point at once, at the unit's script gait (Walk / Run).
				// The calm walk alone never left: a Player motivation has none, and a story clip (zone1's
				// praying peasants, cspecial28) held the AI's thinking, so "the people who flee" stood still.
				if (AEIUnit* Mover = Unit(Arg(A, 0)))
				{
					Mover->MoveTo(Point, AI->bScriptRun);
					++S.Moves;
				}
				++S.MotivationChanges;
			}
			return Value();
		}
		if (Name == "UMFollow" || Name == "Follow")
		{
			AEIUnit* U = Unit(Arg(A, 0));
			AEIUnit* T = Unit(Arg(A, 1));
			if (Name == "Follow")
			{
				// vm.gd: an order for any unit, a hero's too; no motivation changes,
				// and AI state 6 while the target is there (SleepUntilIdle).
				AEIUnitAI* Any = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
				if (Any && T && T != U && U->IsAlive())
				{
					UEIScriptSubsystem::FOrder& O = S.Orders.FindOrAdd(U);
					O.Steps.Reset();
					O.ActiveImported.Reset();
					S.BeginStoryFollow(*U, *Any, *T, O);
					++S.MotivationChanges;
				}
				return Value();
			}
			AEIUnitAI* AI = Npc(U);
			if (AI && T && T != U && U->IsAlive())
			{
				S.NoMotivation.Remove(U);
				if (UEIScriptSubsystem::FOrder* Order = S.Orders.Find(U))
				{
					Order->bStoryFollow = false;  // the lasting motivation replaces the order
				}
				AI->ScriptCalm(6, T->GetActorLocation(), -1.0f, -1.0f, T);
				++S.MotivationChanges;
			}
			return Value();
		}
		if (Name == "SetEnemy")
		{
			// Opcode 0x38: the side's bit into the unit's own hostility mask (AUD-b5b7a8e).
			AEIUnit* U = Unit(Arg(A, 0));
			if (UEIHostilitySubsystem* Hostility = U ? UEIHostilitySubsystem::Get(U) : nullptr) Hostility->AddEnemy(U, int32(Num(A, 1)));
			return Value();
		}
		if (Name == "SetPlayer")
		{
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				// The original replaces the unit's enemy mask with the new faction's, then writes the faction.
				if (UEIHostilitySubsystem* Hostility = UEIHostilitySubsystem::Get(U)) Hostility->NewFaction(U);
				U->SetSide(int32(Num(A, 1)));
			}
			return Value();
		}
		if (Name == "Attack")
		{
			AEIUnit* U = Unit(Arg(A, 0));
			AEIUnit* T = Unit(Arg(A, 1));
			if (U && U->IsAlive() && T)
			{
				if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
				{
					UEIScriptSubsystem::FOrder& O = S.Orders.FindOrAdd(U);
					O.Steps.Reset();
					S.EndStoryFollow(U, O);
					AI->OrderAttack(T);
					O.ActiveImported.Reset();
					O.State = 3;
					O.Target = T;
					++S.Attacks;
				}
			}
			return Value();
		}
		if (Name == "KillUnit")
		{
			// PAR-17c7a96: 4b6760 case 0x35 sends the kill as a damage record (522b40, vtable+0x7c ReceiveHit), and
			// TakeHit drops it for a player with god mode (ei-rebuild combat.cpp:463-466): such a unit lives.
			if (AEIUnit* U = Unit(Arg(A, 0)); U && U->IsAlive() && !U->Invulnerable())
			{
				U->Kill();
				++S.Kills;
			}
			return Value();
		}
		if (Name == "InflictDamage")
		{
			if (AEIUnit* U = Unit(Arg(A, 0)); U && U->IsAlive())
			{
				U->ScriptDamage(Num(A, 1));
			}
			return Value();
		}
		if (Name == "HideObject")
		{
			const bool bHide = VM::truthy(Arg(A, 1), this);
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				U->SetScriptHidden(bHide);
				++S.Hides;
			}
			else if (UEIScriptSubsystem::FObject* O = Arg(A, 0).kind == Value::Obj ? S.Objects.Find(Arg(A, 0).obj) : nullptr)
			{
				O->bHidden = bHide;
				++S.Hides;
			}
			return Value();
		}
		if (Name == "RemoveUnitFromServer" || Name == "RemoveObjectFromServer")
		{
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				if (AEIPlayGameMode* Mode = S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
				{
					Mode->RemoveUnit(U);
				}
				S.ById.Remove(Arg(A, 0).obj);
				++S.Removes;
			}
			else if (Arg(A, 0).kind == Value::Obj && S.Objects.Contains(Arg(A,0).obj) &&
				(!S.Map.IsValid() || S.Map->RemoveQueryObject(Arg(A,0).obj)))
			{
				S.Objects.Remove(Arg(A,0).obj);++S.Removes;
			}
			return Value();
		}
		if (Name == "PlayAnimation")
		{
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				const FString Clip = FString(UTF8_TO_TCHAR(VM::text(Arg(A, 1)).c_str())).ToLower();
				// vm.gd: queued behind the order under way and the clip playing.
				if (S.StepsWait(U))
				{
					UEIScriptSubsystem::FOrder::FStep Step;
					Step.Clip = Clip;
					S.Orders.FindOrAdd(U).Steps.Add(Step);
				}
				else
				{
					(U->PlayScriptClip(Clip) > 0.0f ? S.Animations : S.AnimationsMissing)++;
				}
			}
			return Value();
		}
		if (Name == "BlockUnit")
		{
			AEIUnit* U = Unit(Arg(A, 0));
			if (U)
			{
				U->bScriptBlocked = VM::truthy(Arg(A, 1), this);
			}
			return Value();
		}
		// ---- levers (LeverSystem): state, switching, permission
		if (Name == "SwitchLeverState" || Name == "SwitchLeverStateEx" || Name == "EnableLever")
		{
			AEILever* L = S.Map.IsValid() && Arg(A, 0).kind == Value::Obj ? S.Map->FindLever(Arg(A, 0).obj) : nullptr;
			if (L && Name == "EnableLever")
			{
				// Script changes neither consume nor restore a use; only this does.
				L->Rules.enabled = VM::truthy(Arg(A, 1), this);
			}
			else if (L)
			{
				// (state, time): state -1 the next one; SwitchLeverState uses the lever's time.
				L->SetState(N > 1 ? int32(Num(A, 1)) : -1, Name == "SwitchLeverStateEx" && N > 2 ? Num(A, 2) : -10.0f);
				++S.LeverSwitches;
			}
			return Value();
		}
		// Builtins 0xcd GiveSkill(unit, skill, n) and GiveStrength / GiveDexterity /
		// GiveIntelligence(unit, n): a party hero's training (AEIUnit::ScriptGrant).
		if (Name == "GiveSkill" || Name == "GiveStrength" || Name == "GiveDexterity" || Name == "GiveIntelligence")
		{
			const bool bSkill = Name == "GiveSkill";
			AEIUnit* Target = N >= 2 ? Unit(Arg(A, 0)) : nullptr;
			// camp_grants.gd: LiA's clerk initializes every co-op hero once per character.
			if (Target && EICampGrants::Apply(&S, callingScript, Name, bSkill && N >= 3 ? Str(A, 1) : FString(), int32(N), Num(A, int32(N) - 1), Target))
			{
				++S.ScriptGrants;
				return Value();
			}
			if (AEIUnit* U = N >= (bSkill ? 3 : 2) ? Unit(Arg(A, 0)) : nullptr)
			{
				S.ScriptGrants += U->ScriptGrant(UTF8_TO_TCHAR(Name.c_str()), bSkill ? Str(A, 1) : FString(), int32(Num(A, bSkill ? 2 : 1))) ? 1 : 0;
			}
			return Value();
		}
		// LeaveToZone(player, zone, exit): the exit index is 0-based (map.txt "#exit" = index + 1).
		if (Name == "LeaveToZone")
		{
			if (AEIPlayGameMode* Mode = N >= 3 ? S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
			{
				Mode->LeaveToZone(UTF8_TO_TCHAR(VM::text(Arg(A, 1)).c_str()), int32(Num(A, 2)) + 1);
			}
			return Value();
		}
		if (Name == "AddMob")
		{
			S.AddMob(Str(A, 0));
			return Value();
		}
		// AddUnitUnderControl(player, unit): the unit joins the player's side
		// and commands (AEIPlayGameMode::TakeUnderControl). AUD-68f4906: game.exe (0x4b6760 case 0x83) changes the
		// owner only when the player exists; the campaign's scripts have one, player 0 (co-op runs them as the host's,
		// the guests' heroes counting as its own), so another number changes nothing.
		if (Name == "AddUnitUnderControl")
		{
			if (AEIPlayGameMode* Mode = N >= 2 && Num(A, 0) == 0.0f ? S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
			{
				Mode->TakeUnderControl(Unit(Arg(A, 1)));
			}
			return Value();
		}
		// RemoveUnitFromControl(unit) (AUD-59d327e): the control ends (AEIPlayGameMode::ReleaseFromControl).
		if (Name == "RemoveUnitFromControl")
		{
			if (AEIPlayGameMode* Mode = N >= 1 ? S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
			{
				Mode->ReleaseFromControl(Unit(Arg(A, 0)));
			}
			return Value();
		}
		// AddUnitToParty(player, "[Party::]Unit", prototype) / RemoveUnitFromParty(player, ref):
		// the roster (AEIPlayGameMode::AddPartyRecord / RemoveFromParty).
		// Named parties (campaign_state.gd; session.gd redeploy_party): AEIPlayGameMode.
		if (Name == "CreateParty" || Name == "SetCurrentParty" || Name == "CopyStats" || Name == "CopyItems" || Name == "CopyLoot"
			|| Name == "AddLoot" || Name == "RedeployParty")
		{
			AEIPlayGameMode* Mode = S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
			auto Text = [&A](size_t K) { return FString(UTF8_TO_TCHAR(VM::text(Arg(A, K)).c_str())); };
			if (!Mode)
			{
				return Value();
			}
			if (Name == "CreateParty" && N >= 2)
			{
				Mode->CreateParty(Text(1));
			}
			else if (Name == "SetCurrentParty" && N >= 2)
			{
				Mode->SetCurrentParty(Text(1));
			}
			else if (Name == "CopyStats" && N >= 3)
			{
				Mode->CopyPartyStats(Text(1), Text(2));
			}
			else if (Name == "CopyItems" && N >= 3)
			{
				Mode->CopyPartyItems(Text(1), Text(2));
			}
			else if ((Name == "CopyLoot" || Name == "AddLoot") && N >= 3)
			{
				Mode->MovePartyLoot(Text(1), Text(2), Name == "CopyLoot");
			}
			else if (Name == "RedeployParty")
			{
				Mode->RedeployParty();
			}
			return Value();
		}
		if (Name == "SetWaterLevel")
		{
			// world.gd set_water_level(material, level, ticks).
			if (N >= 3)
			{
				ei::script::WaterLevels W = LevelsIn(S.WaterLevels);
				W.set(int(Num(A, 0)), Num(A, 1), int(Num(A, 2)));
				S.WaterLevels = LevelsOut(W);
				++S.WaterLevelCalls;
			}
			return Value();
		}
		if (Name == "RecalcMercBriefings")
		{
			if (AEIPlayGameMode* Mode = S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
			{
				Mode->RecalcMercBriefings();
			}
			return Value();
		}
		// vm.gd: Session.broadcast "movie" (ui/movie_player.gd; the world waits).
		if (Name == "PlayMovie")
		{
			if (UEIMovieSubsystem* Movie = N >= 1 ? UEIMovieSubsystem::Get(&S) : nullptr)
			{
				Movie->Play(Str(A, 0));
			}
			++S.MoviesPlayed;
			return Value();
		}
		// vm.gd broadcasts these to ParticleFx.script_cmd and the script sounds,
		// neither of which has a handler: in the remake they show and play
		// nothing (zone19's run points and runways). Counted, no effect.
		if (Name == "CreateRunPoint" || Name == "CreateRunPoint1" || Name == "CreateRunway" || Name == "CreateRandomizedFXSource")
		{
			++S.PresentationIgnored;
			return Value();
		}
		if (Name == "AddUnitToParty" || Name == "RemoveUnitFromParty")
		{
			AEIPlayGameMode* Mode = N >= 2 ? S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
			if (Mode && Name == "AddUnitToParty" && N >= 3)
			{
				Mode->AddPartyRecord(UTF8_TO_TCHAR(VM::text(Arg(A, 1)).c_str()), UTF8_TO_TCHAR(VM::text(Arg(A, 2)).c_str()));
			}
			else if (Mode && Name == "RemoveUnitFromParty")
			{
				Mode->RemoveFromParty(UTF8_TO_TCHAR(VM::text(Arg(A, 1)).c_str()));
			}
			return Value();
		}
		if (Name == "FixItems")
		{
			S.FixItems();
			return Value();
		}
		// Builtin 0xac SetScience(lever, id, value, f1, f2, f4, f8): the lever's
		// Use lock [flags, id, value] (ei::play::scriptScience); kept in saves.
		if (Name == "SetScience")
		{
			AEILever* L = S.Map.IsValid() && Arg(A, 0).kind == Value::Obj ? S.Map->FindLever(Arg(A, 0).obj) : nullptr;
			if (L && N >= 7)
			{
				const double Flags[4] = {Num(A, 3), Num(A, 4), Num(A, 5), Num(A, 6)};
				L->Rules.science = ei::play::scriptScience(Num(A, 1), Num(A, 2), Flags);
				++S.ScienceSets;
			}
			return Value();
		}
		// ---- magic traps (builtin 0x95 ActivateTrap: MagicTraps.set_active) and
		// casts by nobody (0xa8 CastSpellPoint, 0xa9 CastSpellUnit: Spells.cast_from
		// from (x0, y0) at height 0; a dead or missing unit gets nothing; a map object is cast at, PAR-60f6737)
		if (Name == "ActivateTrap")
		{
			UEITrapSubsystem* Traps = UEITrapSubsystem::Get(&S);
			if (Traps && N >= 2 && Arg(A, 0).kind == Value::Obj)
			{
				Traps->SetActive(Arg(A, 0).obj, Num(A, 1) != 0.0f);
			}
			return Value();
		}
		if (Name == "CastSpellPoint" || Name == "CastSpellUnit")
		{
			UEISpellSubsystem* Spells = UEISpellSubsystem::Get(&S);
			const FVector From(Num(A, 1) * 100.0f, -Num(A, 2) * 100.0f, 0.0f);
			AEIUnit* Tu = Name == "CastSpellUnit" && N >= 4 ? Unit(Arg(A, 3)) : nullptr;
			if (Spells && Name == "CastSpellPoint" && N >= 5)
			{
				Spells->CastFrom(Str(A, 0), From, nullptr, FVector(Num(A, 3) * 100.0f, -Num(A, 4) * 100.0f, 0.0f));
				++S.ScriptCastsFrom;
			}
			else if (Spells && Tu && Tu->IsAlive())
			{
				Spells->CastFrom(Str(A, 0), From, Tu, Tu->GetActorLocation());
				++S.ScriptCastsFrom;
			}
			else if (Spells && !Tu && Name == "CastSpellUnit" && N >= 4 && Arg(A, 3).kind == Value::Obj)
			{
				// script_exec.cpp:159-175 CastSpell: any map object is a target, cast at its position (LiA zone1's six
				// village fire pits take "campfire"); before, only a living unit was, and these casts were dropped.
				if (const auto* O = S.Objects.Find(Arg(A, 3).obj))
				{
					Spells->CastFrom(Str(A, 0), From, nullptr, FVector(O->Pos.X * 100.0f, -O->Pos.Y * 100.0f, 0.0f));
					++S.ScriptCastsFrom;
				}
			}
			return Value();
		}
		// ---- presentation: script sounds (GameSound._script_fx; EI positions)
		if (Name == "CreateFX")
		{
			// (x, y, z, min, max, wav): a one-shot.
			if (N >= 6)
			{
				const FVector At(Num(A, 0) * 100.0f, -Num(A, 1) * 100.0f, Num(A, 2) * 100.0f);
				UEIAudioSubsystem::ScriptFx(&S, Str(A, 5), At, Num(A, 3), Num(A, 4));
				EICoopBroadcast::ScriptSound(&S, Str(A, 5), At, Num(A, 3), Num(A, 4));  // every peer hears it
			}
			return Value();
		}
		if (Name == "CreateFXSource" || Name == "DeleteFXSource")
		{
			// (id, x, y, z, min, max, wav): a loop under its id; a negative id takes the
			// next automatic one, counting down from -2 (the original 0x4bd310: its own counter).
			int32 Id = FxId();
			if (Name == "DeleteFXSource")
			{
				S.TrackWorldFx(Name,A,Id);
				S.FxSounds.Remove(Id);
				UEIAudioSubsystem::DeleteScriptFxSource(&S, Id);
			}
			else if (N >= 7)
			{
				// A replayed command (a restore, a guest's presentation) carries the id it was given (AUD-78ae33b:
				// before, a replayed automatic loop took the next free id, so a later DeleteFXSource missed it).
				const bool bAllocate = Id < 0 && !S.bReplayingWorldFx;
				if (bAllocate && !ei::scriptworldfx::canAllocate(S.FxSoundAuto)) return Value();
				Id = bAllocate ? S.FxSoundAuto-- : Id;
				S.FxSounds.Add(Id, Str(A, 6));
				std::vector<Value> Numbered=A;Numbered[0]=Value::number(float(Id));
				S.TrackWorldFx(Name,Numbered,Id);
				UEIAudioSubsystem::ScriptFxSource(&S, Id, Str(A, 6), FVector(Num(A, 1) * 100.0f, -Num(A, 2) * 100.0f, Num(A, 3) * 100.0f), Num(A, 4), Num(A, 5));
			}
			return Value();
		}
		// ---- presentation: script point lights (ParticleFx.script_cmd)
		if (Name == "CreatePointLight")
		{
			S.TrackWorldFx(Name,A,FxId());
			// (id, x, y, z, radius, r, g, b[, flash ticks]); the same id replaces its light.
			if (N >= 8 && S.Map.IsValid())
			{
				const int32 Id = FxId();
				if (TWeakObjectPtr<UPointLightComponent>* Old = S.Lights.Find(Id); Old && Old->IsValid())
				{
					(*Old)->DestroyComponent();
				}
				const FLinearColor Color(Num(A, 5) / 255.0f, Num(A, 6) / 255.0f, Num(A, 7) / 255.0f);
				UPointLightComponent* Light = S.Map->AddPointLight(FVector(Num(A, 1), Num(A, 2), Num(A, 3)), Color,
					FMath::Max(FMath::Abs(Num(A, 4)), 0.1f), false, true);
				Light->ComponentTags.Add(ScriptPointLightTag);
				KeepScriptLightUnshadowed(*Light);
				S.Lights.Add(Id, Light);
				++S.LightsMade;
			}
			return Value();
		}
		if (Name == "MovePointLight" || Name == "DeletePointLight")
		{
			S.TrackWorldFx(Name,A,FxId());
			const int32 Id = FxId();
			UPointLightComponent* L = S.Lights.Contains(Id) ? S.Lights[Id].Get() : nullptr;
			if (L && Name == "MovePointLight" && N > 3)
			{
				L->SetWorldLocation(FVector(Num(A, 1) * 100.0f, -Num(A, 2) * 100.0f, Num(A, 3) * 100.0f));
			}
			else if (Name == "DeletePointLight")
			{
				if (L)
				{
					L->DestroyComponent();
				}
				S.Lights.Remove(Id);
			}
			return Value();
		}
		// ---- presentation: script particle sources (ParticleFx.script_cmd; EI positions)
		if (Name == "CreateParticleSource")
		{
			// (id, x, y, z, size, "Name"): FxTypes.NAMES; the same id replaces its source. The original (0x4bd9a0)
			// rounds the id, and a negative one of a known type takes the next free negative id, as the sound sources
			// do (AUD-54b8b19: before, every -1 replaced the previous -1).
			AEIParticles* P = AEIParticles::Find(&S);
			const int32 Type = N >= 6 ? ei::fx::typeByName(VM::text(Arg(A, 5))) : 0;
			int32 Id = FxId();
			// A replayed command (a restore, a guest's presentation) carries the id it was given.
			if (Type != 0 && Id < 0 && !S.bReplayingWorldFx)
			{
				if (!ei::scriptworldfx::canAllocate(S.FxAuto)) return Value();
				Id = S.FxAuto--;
			}
			{
				std::vector<Value> Numbered = A;
				if (!Numbered.empty()) Numbered[0] = Value::number(float(Id));
				S.TrackWorldFx(Name, Numbered, Id);
			}
			if (N >= 6 && Type == 0)
			{
				++S.ParticleSourcesUnknown;
			}
			if (P && Type != 0)
			{
				if (const int32* Old = S.ParticleSources.Find(Id))
				{
					P->StopEffect(*Old);
				}
				if (const int32 Fx = P->SpawnScript(Type, {Num(A, 1), Num(A, 2), Num(A, 3)}, Num(A, 4)))
				{
					S.ParticleSources.Add(Id, Fx);
					++S.ParticleSourcesMade;
				}
				else
				{
					S.ParticleSources.Remove(Id);
				}
			}
			return Value();
		}
		if (Name == "SetParticleSourceSize" || Name == "MoveParticleSource" || Name == "DeleteParticleSource" || Name == "AttachParticles" || Name == "AttachParticleSource")
		{
			// AttachParticleSource reads its carrier as a number, AttachParticles as an object; both are the unit's id
			// (game.exe 0x4b6760; AUD-8de60b6: before, a numeric carrier was dropped and the source stayed put).
			std::vector<Value> Carried;
			if (Name == "AttachParticleSource" && N > 1 && A[1].kind == Value::Num)
			{
				Carried = A;
				Carried[1] = Value::object(int64(A[1].num));
			}
			const std::vector<Value>& Args = Carried.empty() ? A : Carried;
			S.TrackWorldFx(Name,Args,FxId());
			AEIParticles* P = AEIParticles::Find(&S);
			const int32 Id = FxId();
			const int32* Fx = S.ParticleSources.Find(Id);
			if (!P || !Fx || !P->HasEffect(*Fx))
			{
				S.ParticleSources.Remove(Id);  // gone with its last particle
				return Value();
			}
			if (Name == "SetParticleSourceSize")
			{
				S.ParticleSizes += N > 1 && P->ResizeEffect(*Fx, Num(A, 1)) ? 1 : 0;
			}
			else if (Name == "MoveParticleSource")
			{
				// (id, x, y, z, ticks[, flag])
				S.ParticleMoves += N > 4 && P->MoveEffect(*Fx, {Num(A, 1), Num(A, 2), Num(A, 3)}, int32(Num(A, 4))) ? 1 : 0;
			}
			else if (Name == "DeleteParticleSource")
			{
				P->StopEffect(*Fx);
				S.ParticleSources.Remove(Id);
				++S.ParticleStops;
			}
			else
			{
				// (id, object): on the unit's point, ofs 0.
				S.ParticleAttaches += N > 1 && P->AttachEffect(*Fx, Unit(Arg(Args, 1))) ? 1 : 0;
			}
			return Value();
		}
		// ---- presentation: script lightning (ParticleFx.add_bolt until DeleteLightning)
		if (Name == "CreateLightning" || Name == "DeleteLightning")
		{
			S.TrackWorldFx(Name,A,FxId());
			const int32 Id = FxId();
			AEILightning* L = (Name == "DeleteLightning" || N >= 8) ? AEILightning::Get(S.GetWorld()) : nullptr;
			if (L)
			{
				if (const int32* Old = S.Bolts.Find(Id))
				{
					L->Remove(*Old);
					S.Bolts.Remove(Id);
					++S.BoltsRemoved;
				}
				if (Name == "CreateLightning")
				{
					// (id, x1, y1, z1, x2, y2, z2, param)
					S.Bolts.Add(Id, L->Add({Num(A, 1), Num(A, 2), Num(A, 3)}, {Num(A, 4), Num(A, 5), Num(A, 6)}, Num(A, 7)));
					++S.BoltsMade;
				}
			}
			return Value();
		}
		// ---- messages
		if (Name == "SendEvent")
		{
			return Value();  // the clients store the number; nothing reads it
		}
		if (Name == "SendStringEvent" || Name == "PlayMusic")
		{
			// The requests are counted by their command; "say" speaks, "tutorial"
			// asks the HUD for its hint card. PlayMusic plays its
			// track once in the zone mode (MusicSystem.play_forced).
			std::string Cmd = VM::text(Arg(A, 1));
			if (Name == "PlayMusic")
			{
				if (UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(&S))
				{
					Music->PlayForced(UTF8_TO_TCHAR(Cmd.c_str()));
					EICoopBroadcast::Music(&S, UTF8_TO_TCHAR(Cmd.c_str()));
				}
			}
			if (Name == "SendStringEvent")
			{
				// "say <id> [<unit name>]" / "say_block": the named unit speaks its
				// Scenario line <id>; the text window shows "<name>:" and
				// texts.res "say <id>" when the line exists and the text is there.
				const FString Full(UTF8_TO_TCHAR(Cmd.c_str()));
				TArray<FString> Parts;
				Full.ParseIntoArray(Parts, TEXT(" "));
				if (Parts.Num() >= 3 && (Parts[0].Equals(TEXT("say"), ESearchCase::IgnoreCase) || Parts[0].Equals(TEXT("say_block"), ESearchCase::IgnoreCase)))
				{
					if (AEIUnit* Who = Unit(ByName(TCHAR_TO_UTF8(*Parts[2]))))
					{
						const bool bBlock = Parts[0].Equals(TEXT("say_block"), ESearchCase::IgnoreCase);
						const FString Said = UEIAudioSubsystem::SayScenario(Who, Who, Who->Prototype, Parts[1], bBlock);
						if (auto* Session = UEICoopSessionSubsystem::Get(&S)) Session->GuestSay(*Who, Parts[1], bBlock);
						// Each guest shows its own text from the Speech event through the same function (CL-353).
						AEIPlayGameState::ShowSaid(&S, Who->DisplayName, Said);
					}
				}
				// "briefing <id>": the named conversation, on the village slot.
				if (Parts.Num() >= 2 && Parts[0].Equals(TEXT("briefing"), ESearchCase::IgnoreCase))
				{
					if (UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(&S))
					{
						Briefings->PlayNamed(Parts[1].ToLower());
					}
				}
				// "endofgame": the ordinary message box, frame frozen; its answers only close it.
				if (Parts.Num() >= 1 && Parts[0].Equals(TEXT("endofgame"), ESearchCase::IgnoreCase))
				{
					if (AEIPlayGameMode* Mode = S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
					{
						Mode->ShowEndOfGame();
					}
					EICoopBroadcast::EndOfGame(&S);
				}
				// "tutorial <id>" (vm.gd _string_event): the HUD's hint card for that topic.
				if (Parts.Num() >= 2 && Parts[0].Equals(TEXT("tutorial"), ESearchCase::IgnoreCase))
				{
					if (UWorld* W = S.GetWorld(); W && W->GetFirstPlayerController())
					{
						if (AEIHUD* Hud = Cast<AEIHUD>(W->GetFirstPlayerController()->GetHUD()))
						{
							Hud->RequestTutorial(Parts[1].ToLower());
						}
					}
					EICoopBroadcast::Tutorial(&S, Parts[1].ToLower());
				}
				Cmd = Cmd.substr(0, Cmd.find(' '));
			}
			S.StringEvents.FindOrAdd(FString(Name == "PlayMusic" ? TEXT("music") : UTF8_TO_TCHAR(Cmd.c_str())).ToLower())++;
			return Value();
		}
		// ---- diplomacy and alarms
		if (Name == "SetDiplomacy")
		{
			const int32 SideA = int32(Num(A, 0)), SideB = int32(Num(A, 1));
			if (S.Map.IsValid())
			{
				S.Map->SetRelation(SideA, SideB, ei::script::diplomacyFromScript(Num(A, 2)));
				++S.DiplomacyChanges;
			}
			if (Net)
			{
				Net->ForgetSide(SideA, SideB);
			}
			return Value();
		}
		if (Name == "GetDiplomacy")
		{
			return Value::number(float(ei::script::diplomacyToScript(AEIMapActor::ReadRelation(S.Map.Get(), int32(Num(A, 0)), int32(Num(A, 1))))));
		}
		if (Name == "InvokeAlarm")
		{
			if (Net)
			{
				Net->RaiseAlarm(int32(Num(A, 0)), N >= 3 ? Ground(Num(A, 1), Num(A, 2)) : FVector::ZeroVector, true);
				++S.AlarmsInvoked;
			}
			return Value();
		}
		if (Name == "IsAlarm")
		{
			return Bool(Net && Net->AlarmOn(ei::script::alarmQueryIndex(Num(A, 0))));
		}
		if (Name == "AlarmPosX" || Name == "AlarmPosY")
		{
			const FVector2D P = Net ? EIOf(Net->AlarmPoint(ei::script::alarmQueryIndex(Num(A, 0)))) : FVector2D::ZeroVector;
			return Value::number(float(Name == "AlarmPosX" ? P.X : P.Y));
		}
		// ---- items, quest items, money (single player: the party's bag and purse)
		// AUD-aede1e6: a grant names its player; one that is not in the game gets nothing, and nobody else does
		// (the original's absent-player fixture leaves bag and money alone). A seated co-op player shares the purse.
		const auto GrantReaches = [this](int32 Player) { return playerExists(Player); };
		if (Name == "GiveItem" || Name == "GiveQuestItem")
		{
			// Items.from_spec into the bag, with the "You picked up" lines (notify_got).
			if (!GrantReaches(int32(Num(A, 0)))) return Value();
			if (AEIPlayGameState* GS = Purse())
			{
				S.ItemsGiven += GS->Receive({UTF8_TO_TCHAR(VM::text(Arg(A, 1)).c_str())});
			}
			return Value();
		}
		if (Name == "GiveMoney")
		{
			const int32 Money = int32(Num(A, 1));
			if (!GrantReaches(int32(Num(A, 0)))) return Value();
			if (AEIPlayGameState* GS = Purse())
			{
				if (Money > 0)
				{
					GS->Receive({FString::Printf(TEXT("money [%d]"), Money)});  // "You picked up: Money (n)"
				}
				else
				{
					GS->Money += Money;  // no line for nothing gained
				}
				S.MoneyGiven += Money;
			}
			return Value();
		}
		if (Name == "EraseQuestItem")
		{
			if (int32(Num(A, 0)) == 0)
			{
				if (const FString* Id = BagQuestItem(QuestKey(QuestName(Arg(A, 1))));
					Id && Purse()->RemoveBagItems(*Id, 1))
				{
					++S.QuestItemsErased;
				}
			}
			return Value();
		}
		if (Name == "GiveUnitQuestItem")
		{
			// The unit carries it: it is found when the unit is looted or robbed.
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				const FString Item = UTF8_TO_TCHAR(QuestName(Arg(A, 1)).c_str());
				U->QuestItems.Add(Item);
				// Untouched pockets roll from the live belt and quest list when searched.
				if (U->HasPockets())
				{
					TArray<FString> Pockets = U->Pockets();
					Pockets.Add(Item);
					U->SetPockets(Pockets);
				}
				if (!U->IsAlive())
				{
					U->Loot.Add(Item);  // a body keeps its own copy of the pockets
				}
				++S.UnitQuestItemsGiven;
			}
			return Value();
		}
		if (Name == "RemoveQuestItem")
		{
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				RemoveCarried(U, QuestKey(QuestName(Arg(A, 1))));
			}
			return Value();
		}
		if (Name == "QuestComplete")
		{
			// _script_quest_complete. The active side quest: SideQuests.finish (once,
			// while active): done, q.<id>.<id>.1 = 2; its reward waits for the
			// village. Any other: _quest_complete, the quests.qdb
			// experience split over the living party like a kill's; no money,
			// var or line (the journal follows the q.* vars).
			const FString Quest = FString(UTF8_TO_TCHAR(VM::text(Arg(A, 1)).c_str())).ToLower();
			++S.QuestsCompleted;
			const ei::Database* QuestDb = Db();
			const bool bSideQuest = !S.SideQuestId.IsEmpty() && Quest == S.SideQuestId;
			// 0x4b6760 case 0x9f: no record (0x4c9c90), no award and no restock (AUD-f7f149f).
			if (!bSideQuest && !(QuestDb && ei::play::questKnown(*QuestDb, VM::text(Arg(A, 1)))))
			{
				++S.UnknownQuestsCompleted;
				return Value();
			}
			if (bSideQuest)
			{
				if (!S.bSideQuestDone)
				{
					S.bSideQuestDone = true;
					S.SetVar(TCHAR_TO_UTF8(*FString::Printf(TEXT("q.%s.%s.1"), *Quest, *Quest)), 2.0f);
					EISideQuests::Finish(&S, Quest);  // done: its reward waits in a village of its allod
					// PAR-2939828: in LMP the taken quest's own experience (quest.reg [quest] exp, what its objectives
					// show) is shared among the players' heroes at once: 0x4b6760 case 0x9f's network branch awards
					// the quest record's +0xc with no player (FUN_005911c0(0, ...); ei-rebuild AwardExperience(nullptr)
					// -> ShareAmongSoloPlayers). The briefing's reward still waits for the hand-in. A single-player
					// side quest keeps its briefing reward alone.
					const UGameInstance* Game = S.GetWorld() ? S.GetWorld()->GetGameInstance() : nullptr;
					const UEILmpSubsystem* Lmp = Game ? Game->GetSubsystem<UEILmpSubsystem>() : nullptr;
					if (Lmp && Lmp->Active())
						if (const ei::sidequests::Quest* Side = EISideQuests::Find(&S, Quest); Side && Side->objectiveExp != 0.0f)
						{
							S.GivePartyExperience(Side->objectiveExp, "quest");
							S.QuestExperience += Side->objectiveExp;
						}
				}
			}
			else
			{
				const float Exp = ei::play::questExperience(*QuestDb, VM::text(Arg(A, 1)));
				if (Exp != 0.0f)
				{
					S.GivePartyExperience(Exp);
					S.QuestExperience += Exp;
				}
			}
			// Session.restock_shops: every trader restocks the next time its screen opens (a record not made
			// yet starts flagged), except in the original multiplayer (ei::shops::questCompletionRestocks).
			if (AEIPlayGameState* GS = Purse())
			{
				GS->SmileParty();
				const UGameInstance* Game = S.GetWorld() ? S.GetWorld()->GetGameInstance() : nullptr;
				const UEILmpSubsystem* Lmp = Game ? Game->GetSubsystem<UEILmpSubsystem>() : nullptr;
				if (ei::shops::questCompletionRestocks(Lmp && Lmp->Active()))
				{
					for (TPair<int32, FEIShopRecord>& R : GS->Shops)
					{
						S.ShopRestocksFlagged += R.Value.bRestock ? 0 : 1;
						R.Value.bRestock = true;
					}
				}
				else ++S.ShopRestocksKept;
			}
			return Value();
		}
		// ---- orders and queries added with the game-over slice
		if (Name == "ResetTarget")
		{
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
				if (AI && AI->ScriptResetTarget())
				{
					S.NoMotivation.Remove(U);
				}
				else if (UEIScriptSubsystem::FOrder* Order = S.Orders.Find(U))
				{
					S.EndStoryFollow(U, *Order);
				}
				S.Orders.Remove(U);
				++S.TargetResets;
			}
			return Value();
		}
		if (Name == "Cast")
		{
			// vm.gd: the unit's first spell slot (a hero's spells, else its
			// prototype's) cast at the point; AI state 4 while the cast order lasts.
			AEIUnit* U = Unit(Arg(A, 0));
			if (U && U->IsAlive())
			{
				const TArray<FString>& Slots = U->HasTraining() ? U->Spells : U->Stats.ProtoSpells;
				const FString Spell = Slots.IsEmpty() ? FString() : Slots[0].TrimStartAndEnd().ToLower();
				UEIScriptSubsystem::FOrder& O = S.Orders.FindOrAdd(U);
				S.EndStoryFollow(U, O);
				if (O.ActiveImported.IsSet() || O.Steps.ContainsByPredicate([](const auto& Step) { return Step.ImportedCommand != 0; }))
				{
					O.Steps.Reset();
					O.ActiveImported.Reset();
				}
				O.State = 4;
				O.Target.Reset();
				const ei::Database* D = Db();
				AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
				if (AI && D && !Spell.IsEmpty() && ei::spells::parse(*D, TCHAR_TO_UTF8(*Spell)).proto)
				{
					AI->OrderCast(Spell, nullptr, Ground(Num(A, 1), Num(A, 2)));
					++S.ScriptCasts;
				}
				else
				{
					++S.ScriptCastsRefused;
				}
			}
			return Value();
		}
		if (Name == "AlarmTime")
		{
			return Value::number(Net ? float(Net->AlarmTime(ei::script::alarmQueryIndex(Num(A, 0)))) : 0.0f);
		}
		// GodMode(player, 0 | 1): the player's invulnerability (CampaignState.god_modes).
		if (Name == "GodMode")
		{
			AEIPlayGameMode* Mode = N >= 2 ? S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
			const int32 Player = int32(Num(A, 0)), On = N >= 2 ? int32(Num(A, 1)) : -1;
			if (Mode && Player == 0 && (On == 0 || On == 1))
			{
				Mode->GodMode = On;
				++S.GodModeCalls;
			}
			return Value();
		}
		if (Name == "SetPlayerAggression")
		{
			return Value();  // vm.gd: no effect (as Nop)
		}
		if (Name == "GetFutureX" || Name == "GetFutureY")
		{
			// Native script cases 0xbf/0xc0 round the absolute tick and ask
			// the moving actor's predictor. Recast uses the remaining waypoints.
			AEIUnit* U = Unit(Arg(A, 0));
			FVector2D P = FVector2D::ZeroVector;
			if (U)
			{
				P = EIOf(U->LogicLocation());
				const int32 Ahead = ei::script::futureTicks(S.Ticks, N > 1 ? Num(A, 1) : 0.0f);
				FVector Future;
				UEIGridNav* Grid = Ahead > 0 && EINavQuery::UsesGrid(U) ? UEIGridNav::Get(U) : nullptr;
				if (Grid && Grid->FuturePos(U, Ahead, Future))
				{
					P = EIOf(Future);
				}
				else if (Ahead > 0)
				{
					const AAIController* AI = Cast<AAIController>(U->GetController());
					const UPathFollowingComponent* PF = AI ? AI->GetPathFollowingComponent() : nullptr;
					if (PF && PF->GetStatus() == EPathFollowingStatus::Moving && PF->GetPath().IsValid())
					{
						std::vector<ei::script::Point2> Path;
						const TArray<FNavPathPoint>& Points = PF->GetPath()->GetPathPoints();
						for (int32 K = int32(PF->GetCurrentPathIndex()) + 1; K < Points.Num(); ++K)
						{
							const FVector2D Q = EIOf(Points[K].Location);
							Path.push_back({float(Q.X), float(Q.Y)});
						}
						const float Speed = U->GetCharacterMovement() ? U->GetCharacterMovement()->GetMaxSpeed() / 100.0f : 0.0f;
						const ei::script::Point2 F = ei::script::posAhead({float(P.X), float(P.Y)}, Path, Speed * float(Ahead) * ei::play::LogicTick);
						P = FVector2D(F.x, F.y);
					}
				}
				++S.FutureQueries;
			}
			else if (const UEIScriptSubsystem::FObject* O = Arg(A, 0).kind == Value::Obj ? S.Objects.Find(Arg(A, 0).obj) : nullptr)
			{
				P = FVector2D(O->Pos.X, O->Pos.Y);
			}
			return Value::number(float(Name == "GetFutureX" ? P.X : P.Y));
		}
		if (Name == "GameOver" || Name == "GameOverMsg" || Name == "GameOverMSG")
		{
			// Session.script_game_over: the story ends whatever the heroes'
			// health; the box shows the authored texts.res keys.
			if (AEIPlayGameMode* Mode = S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
			{
				const bool bMsg = Name != "GameOver";
				Mode->GameOver(bMsg ? UTF8_TO_TCHAR(VM::text(Arg(A, 0)).c_str()) : TEXT("game_over"),
					bMsg ? UTF8_TO_TCHAR(VM::text(Arg(A, 1)).c_str()) : TEXT("game_over_msg"), true);
			}
			return Value();
		}
		// ---- time
		if (Name == "FixWorldTime" || Name == "RunWorldTime")
		{
			S.WorldHour = FMath::Fmod(N > 0 ? Num(A, 0) : S.WorldHour, 24.0f);
			S.bTimeFixed = Name == "FixWorldTime";
			return Value();
		}
		bKnown = false;
		return Value();
	}
};

UEIScriptSubsystem* UEIScriptSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIScriptSubsystem>() : nullptr;
}

bool UEIScriptSubsystem::Start(AEIMapActor* InMap, const TArray<AEIUnit*>& InUnits, const TArray<AEIUnit*>& InParty,const TArray<AEIUnit*>& RetiringUnits)
{
	// Validate all IDs/world objects before changing any actor or lookup.
	if(!InitializeUnitIdentities(InMap,InUnits,InParty,RetiringUnits))return false;
	bSceneRestoreFailed = false;
	ClearWorldFxRuntime(); WorldFx.clear(); FxAuto=-2; FxSoundAuto=-2;
	bCatacombRecallSource = false;
	Map = InMap;
	// PAR-8347bb8: the party is the zone's whether or not it has a level script. Party experience, PartyNames and
	// PrisonActors read it; without a script it stayed empty and the heroes got no share (Godot's
	// XpRules._party_split needs no script).
	Party.Reset();
	for(auto* U:InParty)if(U)Party.Add(U);
	const ei::Mob* Mob = InMap ? InMap->MobData() : nullptr;
	if (!Mob || Mob->scriptText.empty())
	{
		return true;
	}
	for (const ei::MobObject& O : Mob->objects)
	{
		if (O.kind != "UNIT" && O.nid != 0)
		{
			FObject& Obj = Objects.Add(int64(O.nid));
			Obj.Pos = FVector(O.position.x, O.position.y, O.position.z);
			Obj.Name = UTF8_TO_TCHAR(O.name.c_str());
		}
	}
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	const std::string Zone = Mode ? TCHAR_TO_UTF8(*Mode->CurrentZone) : "";
	const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	ei::script::Program Program = ei::script::Program::parse(Mob->scriptText, Zone, Data && Data->IsOpen() && Data->CampaignId() == TEXT("lost_in_astral"));
	// GH-305: the base campaign's story checks on the host's hero are met by a co-op guest's hero too (Lost in
	// Astral's story roles have their own verified families). Merged side quests and AddMob files follow the flag.
	if (!(Data && Data->IsOpen() && Data->CampaignId() == TEXT("lost_in_astral")))
	{
		ei::script::admitCoopHeroChecks(Program);
	}
	// Verify once at script start, before unrelated side-quest/AddMob merging.
	PaidOffers.clear();
	if (UEIGameDataSubsystem* Game = UEIGameDataSubsystem::Get(this); Game && Game->IsOpen() && Game->CampaignId() == TEXT("lost_in_astral") && Game->Game().db)
	{
		const ei::Database& Db = *Game->Game().db;
		PaidOffers = ei::talkoffers::recognizePaidOffers(Program, Zone, [&Db](const std::string& Id) -> std::optional<double>
		{
			const ei::DbRow* Row = Db.find("briefings", Id);
			return Row ? std::optional<double>(ei::Database::number(*Row, "money")) : std::nullopt;
		});
	}
	const auto Lift=InMap->FindLever(2240358);
	bCatacombRecallSource = Program.officialPatch.recognized && Program.officialPatch.zone=="gz1d2"
		&& Program.errors.empty() && Mode && Lift
		&& ei::catacomb::recallSource(Data && Data->IsOpen() && Data->CampaignId()==TEXT("lost_in_astral"),Zone,
		 TCHAR_TO_UTF8(*Mode->LoadedMapName()),TCHAR_TO_UTF8(*Mode->LoadedMobName()),ei::astralscript::digest(Mob->scriptText),
		 Program.officialPatch.canonical,TCHAR_TO_UTF8(*Lift->Template))
		&& ei::astralscript::fingerprint(Program).value_or("")==Program.officialPatch.canonical;
	ParseErrors = int32(Program.errors.size());
	std::string QuestId;
	if (const std::string* QuestText = InMap->SideQuestScript(QuestId); QuestText && !QuestText->empty())
	{
		// vm.gd _merge_quest_script: clashing names get "_<quest>", its
		// WorldScript runs after the zone's.
		const std::vector<std::string> QuestErrors = ei::script::mergeScript(Program, *QuestText, QuestId, "q:" + QuestId);
		ParseErrors += int32(QuestErrors.size());
		Program.errors.insert(Program.errors.end(), QuestErrors.begin(), QuestErrors.end());
		SideQuestId = UTF8_TO_TCHAR(QuestId.c_str());
		bQuestLeversPending = InMap->QuestLeverStarts().Num() > 0;
	}
	// A loaded game's AddMob files (vm.gd world_bodies "m:<file>"): merged
	// with shared globals, their WorldScripts restarted with the zone's.
	for (const auto& [File, Text] : InMap->AddedScripts)
	{
		if (!Text.empty())
		{
			// The live AddMob's suffix: the file's base name, lower case (AUD-9bfc337).
			const std::string Suffix = TCHAR_TO_UTF8(*FPaths::GetBaseFilename(UTF8_TO_TCHAR(File.c_str())).ToLower());
			const std::vector<std::string> MobErrors = ei::script::mergeScript(Program, Text, Suffix, "m:" + File, true);
			ParseErrors += int32(MobErrors.size());
			Program.errors.insert(Program.errors.end(), MobErrors.begin(), MobErrors.end());
		}
	}
	Scripts = int32(Program.scripts.size());
	for (const std::string& E : Program.errors)
	{
		UE_LOG(LogEIScript, Warning, TEXT("script: %s"), UTF8_TO_TCHAR(E.c_str()));
	}
	Host = MakeShared<FEIScriptHost>(*this);
	Machine = MakeShared<VM>(std::move(Program), Host.Get());
	bStarted = false;
	Clock = 0.0f;
	return true;
}

bool UEIScriptSubsystem::IsCatacombRecallSwitch(const AEILever* Lever) const
{
 return bCatacombRecallSource && Machine.IsValid() && Map.IsValid() && Lever && Map->FindLever(1369841)==Lever && IsCatacombRecallShape(Lever);
}
bool UEIScriptSubsystem::IsCatacombRecallShape(const AEILever* Lever)
{
 UWorld* const World=Lever?Lever->GetWorld():nullptr;
 const auto Mode=World?World->GetAuthGameMode<AEIPlayGameMode>():nullptr;
 if(!Mode || !Mode->Map || Lever->Nid!=1369841 || Mode->Map->FindLever(1369841)!=Lever)return false;
 const auto Data=UEIGameDataSubsystem::Get(Lever);const auto Lift=Mode->Map->FindLever(2240358);
 return Mode->CurrentZone==TEXT("gz1d2") && Mode->LoadedMapName()==TEXT("zone1dun2") && Mode->LoadedMobName()==Mode->LoadedMapName()
  && Data && Data->IsOpen() && Data->CampaignId()==TEXT("lost_in_astral") && Lift && Lift->Template==TEXT("stbr6");
}
bool UEIScriptSubsystem::CatacombRecallAvailable(const AEILever* Lever) const
{
 if(!IsCatacombRecallSwitch(Lever))return false;
 const auto Up=Map->FindLever(338779),Down=Map->FindLever(1357456);const auto Lift=Objects.Find(2240358);
 if(!Up || !Down || !Lift)return false;
 bool InitialActive=false;
 for(const auto& Instance:Machine->instancesNow())
  if(Instance && Instance->name=="Lift#01" && (!Instance->killed || !Instance->frames.empty())){InitialActive=true;break;}
 return ei::catacomb::recallAvailable(true,Machine->program().scripts.count("Lift#11") && Machine->program().scripts.count("Lift#12"),
  InitialActive,Up->State(),Down->State(),float(Lift->Pos.Z));
}
void UEIScriptSubsystem::RecallCatacombLift(const AEILever* Lever)
{
 if(CatacombRecallAvailable(Lever))
  if(auto Up=Map->FindLever(338779)){Up->SetState(1);++LeverSwitches;}
}

void UEIScriptSubsystem::AddUnit(AEIUnit* U)
{
	if (U && U->ScriptId != 0)
	{
		ById.Add(U->ScriptId, U);
	}
}

void UEIScriptSubsystem::AddPartyMember(AEIUnit* U)
{
	Party.AddUnique(U);
	if (Machine.IsValid())
	{
		RefreshHeroes();
	}
}

void UEIScriptSubsystem::RemovePartyMember(AEIUnit* U)
{
	Party.Remove(U);
	if (Machine.IsValid())
	{
		RefreshHeroes();
	}
}

bool UEIScriptSubsystem::ReplaceParty(const TArray<AEIUnit*>& NewParty)
{
 std::vector<ei::scriptidentity::Request> Requests;TSet<AEIUnit*> Have;
 for(auto* U:NewParty)if(U) {
  if(Have.Contains(U))return false;Have.Add(U);
  const int64 Fallback=U->MercNumber>=0?ei::script::nameId(ei::training::mercName(U->MercNumber)):0;
  Requests.push_back({U->GetUniqueID(),U->ScriptId,Fallback,false,U->MercNumber<0});
 }
 if(!ApplyUnitIdentityPlan(Requests))return false;
 Party.Reset();bRosterAway=false;for(auto* U:NewParty)if(U)Party.Add(U);
 if(Machine.IsValid())RefreshHeroes();
 return true;
}

void UEIScriptSubsystem::AddControlled(AEIUnit* U)
{
	Controlled.AddUnique(U);
	if (Machine.IsValid())
	{
		RefreshHeroes();
	}
}

void UEIScriptSubsystem::RemoveControlled(AEIUnit* U)
{
	Controlled.Remove(U);
	if (Machine.IsValid())
	{
		RefreshHeroes();
	}
}

namespace
{
int32 FixWear(TArray<float>& Armor, TArray<float>& Weapon, TArray<FString>& QuickItems)
{
	int32 Fixed = 0;
	for (TArray<float>* Lost : {&Armor, &Weapon})
	{
		for (float& W : *Lost)
		{
			Fixed += W > 0.0f ? 1 : 0;
			W = 0.0f;
		}
	}
	std::vector<std::string> Quick;
	for (const FString& It : QuickItems)
	{
		Quick.push_back(TCHAR_TO_UTF8(*It));
	}
	if (const int32 N = ei::shops::fixItems(Quick))
	{
		Fixed += N;
		for (int32 I = 0; I < QuickItems.Num(); ++I)
		{
			QuickItems[I] = UTF8_TO_TCHAR(Quick[size_t(I)].c_str());
		}
	}
	return Fixed;
}
}

int32 UEIScriptSubsystem::FixUnit(AEIUnit& U)
{
	const int32 Fixed = FixWear(U.ArmorWear, U.WeaponWear, U.QuickItems);
	U.RefreshEquipment();  // session._refresh_hero
	return Fixed;
}

int32 UEIScriptSubsystem::FixRecord(FEISavedUnit& R)
{
	return FixWear(R.ArmorWear, R.WeaponWear, R.QuickItems);
}

int32 UEIScriptSubsystem::FixBag(TMap<FString, int32>& Bag)
{
	ei::shops::Goods Goods;
	for (const TPair<FString, int32>& P : Bag)
	{
		Goods.push_back({TCHAR_TO_UTF8(*P.Key), P.Value});
	}
	const int32 N = ei::shops::fixItems(Goods);
	if (N)
	{
		Bag.Reset();
		for (const auto& [Item, Count] : Goods)
		{
			Bag.FindOrAdd(UTF8_TO_TCHAR(Item.c_str())) += Count;
		}
	}
	return N;
}

int32 UEIScriptSubsystem::FixItems()
{
	++FixItemsCalls;
	int32 Fixed = 0;
	UWorld* World = GetWorld();
	if (AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
	{
		for (AEIUnit* U : Mode->Party)
		{
			if (U)
			{
				Fixed += FixUnit(*U);
			}
		}
		// CampaignState.fix_items (AUD-5851451): the incoming party SetCurrentParty staged, the parked parties
		// and their bags, and the companions' records.
		for (FEISavedUnit& R : Mode->SwappedRecords)
		{
			Fixed += FixRecord(R);
		}
		for (FEISavedParty& P : Mode->StoredParties)
		{
			for (FEISavedUnit& R : P.Members)
			{
				Fixed += FixRecord(R);
			}
			Fixed += FixBag(P.Bag);
		}
		for (FEISavedUnit& R : Mode->WaitingMercs)
		{
			Fixed += FixRecord(R);
		}
		for (FEISavedUnit& R : Mode->DismissedMercs)
		{
			Fixed += FixRecord(R);
		}
		// Every player's heroes and bags (Godot's heroes.values() and the owner bags).
		if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
		{
			Fixed += Session->FixGuestItems();
		}
	}
	if (AEIPlayGameState* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr)
	{
		ei::shops::Goods Bag;
		TArray<FString> Before;
		for (const TPair<FString, int32>& P : GS->Bag)
		{
			Bag.push_back({TCHAR_TO_UTF8(*P.Key), P.Value});
			Before.Add(FString::Printf(TEXT("%s x%d"), *P.Key, P.Value));
		}
		FixItemsBagBefore = FString::Join(Before, TEXT(","));
		if (const int32 N = ei::shops::fixItems(Bag))
		{
			Fixed += N;
			GS->Bag.Reset();
			for (const auto& [Item, Count] : Bag)
			{
				GS->Bag.Add(UTF8_TO_TCHAR(Item.c_str()), Count);
			}
		}
	}
	ItemsFixed += Fixed;
	return Fixed;
}

bool UEIScriptSubsystem::AddMob(const FString& File)
{
	AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	ei::Mob Added;
	TArray<AEIUnit*> NewUnits;
	if (File.IsEmpty() || !Mode || !Mode->AddMob(File, Added, NewUnits))
	{
		return false;
	}
	++MobsAdded;
	for (AEIUnit* U : NewUnits)
	{
		if (U->ScriptId != 0)
		{
			ById.Add(U->ScriptId, U);
			++MobUnitsAdded;
		}
	}
	int32 NewObjects = 0;
	for (const ei::MobObject& O : Added.objects)
	{
		if (O.kind != "UNIT" && O.nid != 0 && !Objects.Contains(int64(O.nid)) && !ById.Contains(int64(O.nid)))  // AUD-a192bc9
		{
			FObject& Obj = Objects.Add(int64(O.nid));
			Obj.Pos = FVector(O.position.x, O.position.y, O.position.z);
			Obj.Name = UTF8_TO_TCHAR(O.name.c_str());
			++NewObjects;
		}
	}
	MobObjectsAdded += NewObjects;
	// _merge_script(text, basename, true) and _start_world(body, "m:<file>").
	int32 Scripts0 = Scripts;
	if (Machine.IsValid() && !Added.scriptText.empty())
	{
		const std::vector<std::string> Errors = Machine->addWorld(Added.scriptText, TCHAR_TO_UTF8(*FPaths::GetBaseFilename(File).ToLower()), "m:" + std::string(TCHAR_TO_UTF8(*File.ToLower())));
		ParseErrors += int32(Errors.size());
		for (const std::string& E : Errors)
		{
			UE_LOG(LogEIScript, Warning, TEXT("AddMob %s: %s"), *File, UTF8_TO_TCHAR(E.c_str()));
		}
		Scripts = int32(Machine->program().scripts.size());
	}
	AddMobLog.Add(FString::Printf(TEXT("%s: %d units, %d objects, %d scripts"), *File, NewUnits.Num(), NewObjects, Scripts - Scripts0));
	return true;
}

void UEIScriptSubsystem::OnUnitRemoved(AEIUnit* Unit)
{
	if (Unit && ById.Contains(Unit->ScriptId) && ById.FindChecked(Unit->ScriptId).Get()==Unit)
	{
		FTomb& T = Tombs.Add(Unit->ScriptId);
		T.Pos = EIOf(Unit->LogicLocation());
		T.bLooted = Unit->bLooted;
		T.Merc = Unit->MercNumber;
		T.PetId = Unit->bPet ? Unit->PetId : FGuid();
		ById.Remove(Unit->ScriptId);
		Orders.Remove(Unit);
	}
}

void UEIScriptSubsystem::OrderStoryMove(AEIUnit* Unit, const FVector& To, bool bRun)
{
	if (!Unit || !Unit->IsAlive()) return;
	FOrder& O = Orders.FindOrAdd(Unit);
	O.Steps.Reset();  // Unit.command: not queued
	O.ActiveImported.Reset();
	EndStoryFollow(Unit, O);
	Unit->MoveTo(To, bRun);
	O.State = 1;  // ai_state 1: SleepUntilIdle waits until the AI has no move order
	O.Target.Reset();
}

bool UEIScriptSubsystem::IsScriptBusy(const AEIUnit* Unit) const
{
	const FOrder* O = Unit ? Orders.Find(TWeakObjectPtr<AEIUnit>(const_cast<AEIUnit*>(Unit))) : nullptr;
	if (!O || !Unit->IsAlive())
	{
		return false;
	}
	const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController());
	if (!AI)
	{
		return false;
	}
	if (O->Steps.ContainsByPredicate([](const auto& Step) { return Step.ImportedCommand != 0; }))
	{
		return true;
	}
	if (O->ActiveImported.IsSet())
	{
		return ImportedStepActive(*Unit, *O) || O->Steps.ContainsByPredicate([](const auto& Step) { return Step.bTurn; });
	}
	if (O->State == 0) return false;
	if (NoMotivation.Contains(TWeakObjectPtr<AEIUnit>(const_cast<AEIUnit*>(Unit))))
	{
		return true;  // the reset comes with the next AI tick: one more sleep
	}
	if (O->State == 1)
	{
		return AI->IsOrdered() || O->Steps.ContainsByPredicate([](const FOrder::FStep& Step) { return Step.bTurn; });
	}
	if (O->State == 4)
	{
		return AI->IsCasting();  // vm.gd ai_busy: "cast" among the orders
	}
	const AEIUnit* T = O->Target.Get();
	if (O->State == 6)
	{
		return T && T->IsAlive();
	}
	return O->State == 3 && T && T->IsAlive() && AI->CurrentTarget() == T;
}

bool UEIScriptSubsystem::StepsWait(const AEIUnit* Unit) const
{
	// unit.gd _tick: the queue moves once the current order is done and no clip locks the unit.
	if (const FOrder* O = Orders.Find(TWeakObjectPtr<AEIUnit>(const_cast<AEIUnit*>(Unit))); O && !O->Steps.IsEmpty())
	{
		return true;
	}
	const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController());
	return Unit->InAction() || (AI && (AI->IsOrdered() || AI->IsCasting() || AI->CurrentTarget()));
}

void UEIScriptSubsystem::TickSteps(float DeltaTime)
{
	for (const FRestoredMove& M : RestoredMoves)
	{
		if (AEIUnit* U = M.Unit.Get(); U && U->IsAlive() && Orders.Contains(M.Unit)) U->MoveTo(M.Goal, M.bRun);
	}
	RestoredMoves.Reset();
	for (auto It = Orders.CreateIterator(); It; ++It)
	{
		FOrder& O = It.Value();
		AEIUnit* U = It.Key().Get();
		const bool bAlive = U && U->IsAlive();
		if (!bAlive) O.Steps.Reset();
		if (O.ActiveImported.IsSet())
		{
			if (bAlive && ImportedStepActive(*U, O)) continue;

			// A completed import must never match a later ordinary command.
			// Restore the calm state and clear the wait owner before checking
			// the queue, even for a row retained only for its scripted gait.
			EndStoryFollow(U, O);
			O.ActiveImported.Reset();
			O.Target.Reset();
			O.State = O.Steps.ContainsByPredicate([](const auto& Step) { return Step.bTurn; }) ? 1 : 0;
			if (!O.bRun && O.Steps.IsEmpty())
			{
				It.RemoveCurrent();
				continue;
			}
		}
		if (O.Steps.IsEmpty()) continue;
		const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
		if (U->InAction() || (AI && (AI->IsOrdered() || AI->IsCasting() || AI->CurrentTarget())))
		{
			continue;
		}
		// CL-162: the conversation's cast holds its staged facing; a turn the script queues meanwhile waits for its end.
		if (const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this); Talk && Talk->HoldsCastMember(U))
		{
			++CastStepsHeld;
			continue;
		}
		FOrder::FStep& Step = O.Steps[0];
		if (Step.ImportedCommand)
		{
			FOrder::FStep Next = MoveTemp(Step);
			O.Steps.RemoveAt(0);
			if (StartImportedStep(*U, O, Next)) O.ActiveImported = MoveTemp(Next);
			continue;
		}
		if (!Step.bTurn)
		{
			(U->PlayScriptClip(Step.Clip) > 0.0f ? Animations : AnimationsMissing)++;
			++StepClips;
			O.Steps.RemoveAt(0);
			continue;
		}
		// _turn_to: the unit's turn rate. A calm look round may write the yaw too;
		// the longest honest turn plus a margin keeps SleepUntilIdle from hanging.
		O.State = 1;
		const float Rate = U->TurnRate;
		FRotator R = U->GetActorRotation();
		if (Step.Left < 0.0f)
		{
			Step.Left = Rate > 0.0f ? 180.0f / Rate + 1.0f : 0.0f;
			LastTurnFrom = float(R.Yaw);
			LastTurnSeconds = 0.0f;
		}
		Step.Left -= DeltaTime;
		LastTurnSeconds += DeltaTime;
		R.Yaw = Rate > 0.0f && Step.Left > 0.0f ? FMath::FixedTurn(R.Yaw, Step.Yaw, Rate * DeltaTime) : Step.Yaw;
		U->SetActorRotation(R);
		if (Step.Left <= 0.0f || FMath::Abs(FMath::FindDeltaAngleDegrees(float(R.Yaw), Step.Yaw)) < 0.1f)
		{
			LastTurnYaw = Step.Yaw;
			++TurnsDone;
			O.Steps.RemoveAt(0);
		}
	}
}

void UEIScriptSubsystem::BeginStoryFollow(AEIUnit& Unit, AEIUnitAI& AI, AEIUnit& Leader, FOrder& Order)
{
	if (Unit.bPlayerUnit)
	{
		AI.OrderFollow(&Leader);
	}
	else
	{
		if (!Order.bStoryFollow)
		{
			Order.bStoryFollow = true;
			Order.bCalmWasScript = AI.bScriptCalm;
			Order.CalmModel = AI.CalmModel();
			AI.CalmParams(Order.CalmRadius, Order.CalmHome, Order.CalmStay, Order.CalmRoute);
			Order.CalmTarget = AI.CalmLeader();
		}
		AI.ScriptCalm(6, Leader.GetActorLocation(), -1.0f, -1.0f, &Leader);
	}
	Order.State = 6;
	Order.Target = &Leader;
}

bool UEIScriptSubsystem::ImportedStepActive(const AEIUnit& Unit, const FOrder& Order) const
{
	if (!Order.ActiveImported.IsSet()) return false;
	const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit.GetController());
	if (!AI) return false;
	const AEIUnit* Target = Order.Target.Get();
	using ei::godotimport::StoryCommandKind;
	switch (StoryCommandKind(Order.ActiveImported->ImportedCommand))
	{
	case StoryCommandKind::Move: return AI->IsOrdered() && FVector::DistSquared2D(AI->ScriptMoveGoal(), Order.ActiveImported->Point) <= 0.01;
	case StoryCommandKind::Attack:
		return Target && Target->IsAlive() && Order.ImportedAttackOrder != 0 &&
			AI->ActiveAttackOrder == Order.ImportedAttackOrder &&
			(AI->CurrentTarget() == Target ||
				(AI->IsCasting() && AI->bAiCast && AI->AiCastFrom == AEIUnitAI::EAiFrom::Fight &&
					AI->AiCastAttackTarget.Get() == Target));
	case StoryCommandKind::Cast: return AI->IsCasting(); // Native state 4 waits on the command type.
	case StoryCommandKind::Follow: return Target && Target->IsAlive() &&
		(Order.bStoryFollow ? !AI->CurrentTarget() : AI->PartyLeaderUnit() == Target);
	default: return false;
	}
}

bool UEIScriptSubsystem::StartImportedStep(AEIUnit& Unit, FOrder& Order, const FOrder::FStep& Step)
{
	AEIUnitAI* AI = Cast<AEIUnitAI>(Unit.GetController());
	if (!AI) return false;
	using ei::godotimport::StoryCommandKind;
	const auto Kind = StoryCommandKind(Step.ImportedCommand);
	AEIUnit* Target = Step.Target ? ById.FindRef(Step.Target).Get() : nullptr;
	if ((Step.Target && (!Target || !Target->IsAlive())) ||
		((Kind == StoryCommandKind::Follow || Kind == StoryCommandKind::Attack) && (!Target || Target == &Unit)))
	{
		return false;
	}
	const auto Ground = [&]
	{
		FVector At = Step.Point;
		At.Z = Map.IsValid() ? Map->HeightAtEI(float(At.X / 100.0), float(-At.Y / 100.0)) * 100.0f : 0.0f;
		return At;
	};
	EndStoryFollow(&Unit, Order);
	Order.Target = Target;
	switch (Kind)
	{
	case StoryCommandKind::Move:
		Order.State = 1;
		Unit.MoveTo(Ground(), Step.bRun);
		return AI->IsOrdered();
	case StoryCommandKind::Follow:
		BeginStoryFollow(Unit, *AI, *Target, Order);
		return true;
	case StoryCommandKind::Attack:
	{
		const uint64 Previous = AI->ActiveAttackOrder;
		Order.State = 3;
		AI->OrderAttack(Target);
		Order.ImportedAttackOrder = AI->ActiveAttackOrder;
		return Order.ImportedAttackOrder != Previous && AI->CurrentTarget() == Target;
	}
	case StoryCommandKind::Cast:
	{
		const int32 Previous = AI->CastOrders;
		AI->OrderCast(Step.Spell, Target, Ground());
		if (AI->CastOrders == Previous) return false;
		Order.State = 4;
		Order.ImportedCastOrder = AI->CastOrders;
		return true;
	}
	default:
		return false;
	}
}

void UEIScriptSubsystem::EndStoryFollow(AEIUnit* Unit, FOrder& Order)
{
	if (!Order.bStoryFollow)
	{
		return;
	}
	Order.bStoryFollow = false;
	AEIUnitAI* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
	if (AI && Unit->IsAlive() && AI->CalmModel() == 6)
	{
		AI->ScriptCalm(Order.CalmModel, Order.CalmHome, Order.CalmRadius, Order.CalmStay, Order.CalmTarget.Get());
		if (!Order.CalmRoute.IsEmpty())
		{
			AI->Configure(Order.CalmModel, Order.CalmRadius, Order.CalmHome, &Order.CalmRoute);
		}
		AI->bScriptCalm = Order.bCalmWasScript;
		++FollowCalmRestores;
	}
}

void UEIScriptSubsystem::TickStoryRepairs()
{
	// story_compat.gd _recover_tomb_exit (GH #16): the LiA tomb's startup runs again once its water lever is
	// down and the Rift exit closed after the needle. Here rather than at the thread restore: the saved levers
	// are in place by the first tick. Its own guards keep it from running twice.
	if (Machine->program().tombStart && Map.IsValid())
	{
		if (const AEILever* Water = Map->FindLever(ei::script::TombWaterLever); Water && Machine->recoverTombExit(Water->State()))
		{
			UE_LOG(LogTemp, Display, TEXT("EI story: the tomb's startup runs again, reopening the Rift exit (GH #16)"));
		}
	}
	if (!Machine->program().wormfaceRiddle || !Map.IsValid())
	{
		return;
	}
	ei::script::LeverView Views[3];
	AEILever* Levers[3];
	for (int32 I = 0; I < 3; ++I)
	{
		Levers[I] = Map->FindLever(ei::script::WormfaceLevers[I]);
		Views[I].present = Levers[I] != nullptr;
		Views[I].enabled = Levers[I] && Levers[I]->Rules.enabled;
		Views[I].state = Levers[I] ? Levers[I]->State() : 0;
	}
	if (Machine->wormfaceReleases(Views))
	{
		for (AEILever* Lever : Levers)
		{
			Lever->Rules.enabled = true;
		}
		++WormfaceReleases;
	}
}

int32 UEIScriptSubsystem::ShelterWatchConditions() const
{
	if (!Machine.IsValid())
	{
		return -1;
	}
	const auto Found = Machine->program().scripts.find("HellManAlive");
	return Found == Machine->program().scripts.end() || Found->second.blocks.empty() ? -1 : int32(Found->second.blocks[0].conds.size());
}

bool UEIScriptSubsystem::WormfaceRecognized() const
{
	return Machine.IsValid() && Machine->program().wormfaceRiddle;
}

bool UEIScriptSubsystem::OriginalVillageStage(const AEIUnit* Hero, const AEIUnit* Partner, const FString& Topic) const
{
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	if (!Mode || !Machine.IsValid() || !Hero || !Partner || !Hero->IsAlive() || !Partner->IsAlive() || !Data || !Day)
	{
		return false;
	}
	const ei::script::AuthoredTalk Talk = ei::script::authoredTalk(Data->CampaignId() == TEXT("lost_in_astral"),
		TCHAR_TO_UTF8(*Mode->CurrentZone.ToLower()), TCHAR_TO_UTF8(*Mode->CurrentParty), Day->Zone.cage, TCHAR_TO_UTF8(*Partner->MobName), CampaignVars());
	if (Talk.name.empty() || !Topic.Equals(UTF8_TO_TCHAR(Talk.topic.c_str())))
	{
		return false;
	}
	const auto Var = CampaignVars().find(Talk.topic);
	const FVector2D At = EIOf(Partner->GetActorLocation());
	const float Reach = 2.2f;  // Session.TALK_REACH
	if (Var == CampaignVars().end() || Var->second != 1.0f || FVector2D::Distance(At, FVector2D(Talk.x, Talk.y)) > Talk.tolerance
		|| FVector::Dist2D(Hero->GetActorLocation(), Partner->GetActorLocation()) <= Reach * 100.0f || Partner->GetVelocity().Size2D() > 10.0f)
	{
		return false;
	}
	// Terrain and scenery alone, every live actor ignored: no route, or (the captive
	// pen, where the grid's relocated goal stands in for a partial route) one that
	// still ends out of conversation distance.
	EINavQuery::FPathOptions Options;
	Options.FlatCost = 1;
	Options.bLiftAllUnits = true;
	EINavQuery::FPath Path;
	if (!EINavQuery::FindPath(this, Hero, Hero->GetActorLocation(), Partner->GetActorLocation(), Options, Path))
	{
		return true;
	}
	return (EINavQuery::UsesGrid(this) ? Talk.captive : Path.bPartial) && FVector::Dist2D(Path.End, Partner->GetActorLocation()) > Reach * 100.0f;
}

void UEIScriptSubsystem::TickWater()
{
	// world.gd _tick_water: each moving entry steps; the map follows.
	if (WaterLevels.IsEmpty())
	{
		return;
	}
	ei::script::WaterLevels W = LevelsIn(WaterLevels);
	std::vector<int> Moving;
	for (const auto& [M, E] : W.levels)
	{
		if (E.ticks >= 1)
		{
			Moving.push_back(M);
		}
	}
	if (!W.tick())
	{
		return;
	}
	WaterLevels = LevelsOut(W);
	if (AEIMapActor* M = Map.Get())
	{
		for (const int Mat : Moving)
		{
			M->SetWaterOffset(Mat, W.offset(Mat), W.moving(Mat));
		}
		M->FlushWaterRebuild();
	}
}

void UEIScriptSubsystem::RestoreWater(const TMap<int32, FVector>& In)
{
	WaterLevels = In;
	if (AEIMapActor* M = Map.Get())
	{
		for (const TPair<int32, FVector>& P : In)
		{
			M->SetWaterOffset(P.Key, float(P.Value.Y), P.Value.X >= 1.0);
		}
		M->FlushWaterRebuild();
	}
}

TArray<FString> UEIScriptSubsystem::PartyNames() const
{
	TArray<FString> Out;
	for (const TWeakObjectPtr<AEIUnit>& U : bRosterAway ? TArray<TWeakObjectPtr<AEIUnit>>() : Party)
	{
		Out.Add(!U.IsValid() ? FString(TEXT("-")) : U->MobName.IsEmpty() ? FString(TEXT("Hero")) : U->MobName);
	}
	return Out;
}

FString UEIScriptSubsystem::HeroesGroup() const
{
	if (!Machine.IsValid())
	{
		return FString();
	}
	auto G = Machine->globals.find("Heroes");
	if (G == Machine->globals.end())
	{
		return TEXT("none");
	}
	TArray<FString> Ids;
	for (int64_t Id : G->second.group)
	{
		Ids.Add(FString::Printf(TEXT("%lld"), Id));
	}
	return FString::Join(Ids, TEXT(","));
}

bool UEIScriptSubsystem::CoopPartyRecovers() const
{
	const UWorld* World = GetWorld();
	const AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	const UEICoopSessionSubsystem* Session = Mode ? UEICoopSessionSubsystem::Get(this) : nullptr;
	return Session && Session->DefeatHasSurvivor(*Mode);
}

void UEIScriptSubsystem::RefreshHeroes()
{
	// The deployment group keeps its corpses (Every(Heroes, IsAlive) sees a death), except in a co-op campaign while
	// a player hero stands (CL-562: Lost in Astral's CheckFail killed Kir and ended the game when Kel fell, though the
	// guest could revive her).
	auto G = Machine->globals.find("Heroes");
	if (G == Machine->globals.end())
	{
		return;
	}
	const bool bRecovers = CoopPartyRecovers();
	std::vector<int64_t> Ids;
	for (const TWeakObjectPtr<AEIUnit>& W : Party)
	{
		if (const AEIUnit* U = W.Get(); U && (!bRecovers || U->IsAlive()))
		{
			Ids.push_back(U->ScriptId);
		}
	}
	// vm.gd _party_records: AddUnitUnderControl's units and every guest's hero join while alive and shown
	// (CL-147: an area step, Any(i, Heroes, IsInArea(...)), fires for a guest too), through the one list (ONE-heroes).
	for (const AEIUnit* U : PlayersHeroesHere())
	{
		if (std::find(Ids.begin(), Ids.end(), U->ScriptId) == Ids.end())
		{
			Ids.push_back(U->ScriptId);
		}
	}
	G->second = Value::groupOf(Ids);
}

TArray<AEIUnit*> UEIScriptSubsystem::PlayersHeroesHere() const
{
	TArray<AEIUnit*> Out;
	for (const TArray<TWeakObjectPtr<AEIUnit>>* List : {&Party, &Controlled})
		for (const TWeakObjectPtr<AEIUnit>& W : *List)
			if (AEIUnit* U = W.Get(); U && U->IsAlive() && !U->bScriptHidden) Out.AddUnique(U);
	for (AEIUnit* U : GuestHeroesHere()) Out.AddUnique(U);
	return Out;
}

std::vector<ei::script::Host::PrisonActor> UEIScriptSubsystem::PrisonActors() const
{
	std::vector<ei::script::Host::PrisonActor> Out;
	for (int32 Slot = 0; Slot < Party.Num(); ++Slot)
	{
		const AEIUnit* U = Party[Slot].Get();
		if (U && U->bPlayerUnit && !U->bPet)
		{
			const std::string Key = U->MercNumber >= 0 ? "m:" + std::to_string(U->MercNumber) : "h:" + std::to_string(Slot);
			Out.push_back({U->ScriptId, Key, bRosterAway ? -1 : Slot, U->IsAlive() && !U->bScriptHidden});
		}
	}
	for (const TWeakObjectPtr<AEIUnit>& Weak : Controlled)
	{
		const AEIUnit* U = Weak.Get();
		if (U && U->bScriptControlled && U->bPlayerUnit)
		{
			Out.push_back({U->ScriptId, "u:" + std::to_string(U->ScriptId), -1, U->IsAlive() && !U->bScriptHidden});
		}
	}
	// CL-323: a connected guest's hero is a party record too (vm.gd _party_records), keyed by its script identity.
	for (const AEIUnit* U : GuestHeroesHere())
	{
		if (std::none_of(Out.begin(), Out.end(), [U](const ei::script::Host::PrisonActor& A) { return A.id == U->ScriptId; }))
		{
			Out.push_back({U->ScriptId, "g:" + std::to_string(U->ScriptId), -1, true});
		}
	}
	return Out;
}

TArray<AEIUnit*> UEIScriptSubsystem::GuestHeroesHere() const
{
	TArray<AEIUnit*> Out;
	if (const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
	{
		for (AEIUnit* U : Session->ConnectedGuestHeroes())
		{
			if (U && U->GetWorld() == GetWorld() && U->IsAlive() && !U->bScriptHidden && U->ScriptId >= 0 && !Out.Contains(U))
			{
				Out.Add(U);
			}
		}
	}
	return Out;
}

void UEIScriptSubsystem::DropQueuedSteps(AEIUnit* Unit)
{
	FOrder* O = Unit ? Orders.Find(Unit) : nullptr;
	if (!O || O->Steps.IsEmpty()) return;
	QueuedStepsDropped += O->Steps.Num();
	O->Steps.Reset();
}

void UEIScriptSubsystem::RunEscapeGuest(AEIUnit* Guest, int32 Index)
{
	if (!Guest || !Guest->IsAlive()) return;
	const float X = 407.0f, Y = 78.5f - 1.5f * float(Index);
	const float H = Map.IsValid() ? Map->HeightAtEI(X, Y) : 0.0f;
	Guest->SetGait(3);
	FOrder& O = Orders.FindOrAdd(Guest);
	O.Steps.Reset();
	O.ActiveImported.Reset();
	EndStoryFollow(Guest, O);
	O.bRun = true;
	Guest->MoveTo(FVector(X * 100.0f, -Y * 100.0f, H * 100.0f), true);
	O.State = 1;
	O.Target.Reset();
	++EscapeGuestRuns;
}

bool UEIScriptSubsystem::EscapeGuestsReady()
{
	const TArray<AEIUnit*> Guests = GuestHeroesHere();
	bool bReady = true;
	for (int32 I = 0; I < Guests.Num(); ++I)
	{
		AEIUnit* Guest = Guests[I];
		if (-Guest->GetActorLocation().Y / 100.0f < 80.0f) continue;
		bReady = false;
		// A crowd can exhaust a route, and a guest can join after the single authored order: send an idle
		// guest again without replacing a player's command.
		const AEIUnitAI* AI = Cast<AEIUnitAI>(Guest->GetController());
		if (AI && !AI->IsOrdered() && !IsScriptBusy(Guest)) RunEscapeGuest(Guest, I);
	}
	return bReady;
}

int32 UEIScriptSubsystem::LeverChecksHeld() const { return Machine.IsValid() ? Machine->leverChecksHeld : 0; }

void UEIScriptSubsystem::PrepareQuestLevers()
{
	// side_quests.gd prepare_levers (vm.gd: when the quest's WorldScript starts, not on a save that ran it):
	// each lever enabled at the multiplayer map's state; a zone check already waiting for that state goes
	// back to its armer first. The host's levers replicate their rows to every guest.
	bQuestLeversPending = false;
	if (!Map.IsValid() || !Machine.IsValid()) return;
	for (const TPair<int64, int32>& Start : Map->QuestLeverStarts())
	{
		AEILever* Lever = Map->FindLever(Start.Key);
		if (!Lever) continue;
		const int32 States = FMath::Max(1, Lever->Rules.states);
		const int32 State = FMath::Clamp(Start.Value, 0, States - 1);
		// Whenever the quest puts the lever in an on state, even one its record already has (the merged LMP record):
		// a zone check waiting for it goes back to its armer, or is held (Q-59: zone19's q72h checks fired at once).
		// This runs before the VM starts, so the zone's own checks are held at their first poll (holdQuestLever).
		if (State > 0)
		{
			QuestLeverChecksRearmed += Machine->rearmLeverChecks(Start.Key, State);
			Machine->holdQuestLever(Start.Key, State);
		}
		Lever->Restore(State, States >= 2 ? float(State) / float(States - 1) : 0.0f, true);
		++QuestLeversPrepared;
	}
}

void UEIScriptSubsystem::RunDeploySteps()
{
	// game.exe places a party only through 0x590700; called with param_3 = 1 by the message-9 handler 0x671020,
	// which ends every zone entry (a fresh zone or a revisit, after any catch-up), a loaded save and a new game,
	// it runs the main script's step 0x4bf000 five times once the units stand: threads, triggers and the Sleep
	// counter, with no world tick, no second script and no clock (CL-610). The authority alone runs scripts.
	// GitHub #314: a frozen base's story waits, its entry steps too.
	if (bSceneRestoreFailed || bStoryFrozen || !Machine.IsValid() || AEIPlayGameMode::AbsenceRunning(this)) return;
	constexpr int32 DeploySteps = 5;
	for (int32 Step = 0; Step < DeploySteps; ++Step)
	{
		if (bQuestLeversPending) PrepareQuestLevers();
		if (!bStarted)
		{
			bStarted = true;
			StartTicks = Ticks;
			Machine->start();
		}
		RefreshHeroes();
		CampaignVars();
		SightMemo.Reset();
		bSightMemo = true;
		Machine->tick(ei::play::LogicTick);
		bSightMemo = false;
		SightMemo.Reset();
		++Ticks;
		++DeployStepsRun;
	}
}

void UEIScriptSubsystem::TickAuthority(float DeltaTime)
{
	if (bSceneRestoreFailed || bStoryFrozen) return;  // GitHub #314: a frozen base's story waits
	// One logic tick of the zone's scripts: the main script and the snippets (game.exe 0x58dcd0 runs 0x4bf000 on both).
	const auto ScriptTick = [this]()
	{
		if (bQuestLeversPending) PrepareQuestLevers();
		if (!bStarted)
		{
			bStarted = true;
			StartTicks = Ticks;
			Machine->start();
		}
		// Script orders the AI has finished are dropped (ai_busy's reset).
		for (auto It = Orders.CreateIterator(); It; ++It)
		{
			if (AEIUnit* Follower = It->Value.bStoryFollow ? It->Key.Get() : nullptr)
			{
				// A hostile ends a scripted Follow, as does the target's end.
				const AEIUnitAI* AI = Cast<AEIUnitAI>(Follower->GetController());
				const AEIUnit* T = It->Value.Target.Get();
				if (!T || !T->IsAlive() || (AI && AI->CurrentTarget()))
				{
					EndStoryFollow(Follower, It->Value);
					if (It->Value.ActiveImported.IsSet())
					{
						It->Value.ActiveImported.Reset();
						It->Value.Target.Reset();
						It->Value.State = 0;
					}
					else if (T && T->IsAlive() && AI && AI->CurrentTarget() && It->Value.State == 6)
					{
						// ai.gd _act "as rechoose" (AUD-a49206c): the scripted Follow (state 6) becomes the attack or
						// cast state on the AI's own target, so SleepUntilIdle ends with that fight, not with the leader.
						It->Value.State = AI->IsCasting() ? 4 : 3;
						It->Value.Target = AI->CurrentTarget();
					}
				}
			}
			if (!It->Key.IsValid() || (It->Value.State != 0 && (NoMotivation.Contains(It->Key) || !IsScriptBusy(It->Key.Get()))))
			{
				if (!It->Key.IsValid() || (!It->Value.bRun && It->Value.Steps.IsEmpty()))
				{
					It.RemoveCurrent();
				}
				else
				{
					It->Value.State = 0;
				}
			}
		}
		RefreshHeroes();
		TickStoryRepairs();
		CampaignVars();  // a held zone's script runs on the session's variables (CL-402)
		// The sight memo lives for this tick's polls only (vm.gd clears it at the start and end of every tick).
		SightMemo.Reset();
		bSightMemo = true;
		Machine->tick(ei::play::LogicTick);
		for (const TSharedPtr<VM>& Snippet : Snippets)
		{
			Snippet->tick(ei::play::LogicTick);
		}
		bSightMemo = false;
		SightMemo.Reset();
		Snippets.RemoveAll([this](const TSharedPtr<VM>& Snippet)
		{
			if (!Snippet->finished()) return false;
			for (const auto& C : Snippet->unknownCalls) RetiredUnknownCalls[C.first] += C.second;
			return true;
		});
		TickWater();
		++Ticks;
	};
	if (AEIPlayGameMode::AbsenceRunning(this))
	{
		// A revisit's catch-up (EIAbsence.cpp, one call per catch-up tick at LogicTick): game.exe runs the zone's
		// restored scripts once a tick through it (0x57a060 -> 0x58dcd0(1) -> 0x4bf000), so a Sleep counts each
		// tick and a trigger may fire, with the party out of the world (Host::playerExists, Unit). The clock stands:
		// 0x58d280 credits the players' elapsed ticks and there is none (ACC-53f4846). A zone whose saved
		// script was not restored starts no WorldScript here.
		if (Machine.IsValid() && bStarted)
		{
			LogUnknownCalls();
			ScriptTick();
		}
		else
		{
			TickWater();  // world.gd _tick_body: the water still runs
		}
		return;
	}
	LogUnknownCalls();  // what the last tick met (ACC-01144cb)
	if (!Machine.IsValid())
	{
		// No level script (-EINoScripts, or a zone without one): the clock still runs.
		if (!bTimeFixed)
		{
			WorldHour = ei::play::advanceSceneHour(WorldHourPrecise, WorldHour, double(DeltaTime) / double(HourSeconds));
			GameHours += DeltaTime / HourSeconds;
		}
		return;
	}
	PlayQuestSound();
	TickSteps(DeltaTime);
	Clock += DeltaTime;
	for (int32 Steps = 0; Clock >= ei::play::LogicTick && Steps < 10; ++Steps)
	{
		Clock -= ei::play::LogicTick;
		if (bQuestLeversPending) PrepareQuestLevers();
		if (!bStarted)
		{
			bStarted = true;
			StartTicks = Ticks;
			Machine->start();
		}
		if (!bTimeFixed)
		{
			WorldHour = ei::play::advanceSceneHour(WorldHourPrecise, WorldHour, ei::play::TickHours);  // AUD-6fb6bf7
			GameHours += ei::play::LogicTick / HourSeconds;
		}
		ScriptTick();
	}
	Clock = FMath::Min(Clock, ei::play::LogicTick);
}

namespace EIConsoleEval
{
bool Finite(const Value& V) { return V.kind != Value::Num || FMath::IsFinite(VM::num(V)); }
// ConsoleCommands._eval: each argument checked against the call's signature, then the call
// itself through the machine (VM::eval), its arguments as locals of a throwaway instance.
// bDefer: checking an @ line, which the script runs afterwards; nothing that may change the game runs now.
bool Run(VM& Machine, const ei::script::Node& E, Value& Out, bool bCall, bool bDefer = false, bool* bDeferred = nullptr)
{
	using ei::script::Node;
	if (E.kind == Node::Num || E.kind == Node::Str)
	{
		VM::Instance Plain;
		Out = Machine.eval(E, Plain);
		return Finite(Out);
	}
	const std::string* Sig = E.kind == Node::Call ? ei::console::signature(E.text) : nullptr;
	if (!Sig && E.kind == Node::Call)
	{
		// A builtin without a console signature runs through the machine as a whole, as the original console's
		// WorldScript (0x5dc620 -> 0x5785d0) does (CL-210); an @ line leaves it to the script.
		if (!bCall || bDefer)
		{
			if (bDeferred) *bDeferred = true;
			return true;
		}
		VM::Instance Plain;
		Out = Machine.eval(E, Plain);
		return Finite(Out);
	}
	if (!Sig || Sig->size() != E.args.size())
	{
		return false;
	}
	VM::Instance Inst;
	Node Call;
	Call.kind = Node::Call;
	Call.text = E.text;
	for (size_t I = 0; I < E.args.size(); ++I)
	{
		Value A;
		bool bArgDeferred = false;
		if (!Run(Machine, E.args[I], A, true, bDefer, &bArgDeferred))
		{
			return false;
		}
		if (bArgDeferred)
		{
			if (bDeferred) *bDeferred = true;
			continue;  // its value is the script's; the machine checks it when the line runs
		}
		const char Kind = (*Sig)[I];
		if ((Kind == 'n' && A.kind != Value::Num) || (Kind == 's' && A.kind != Value::Str) || (Kind == 'u' && A.kind != Value::Obj))
		{
			return false;
		}
		if (E.text == "Div" && I == 1 && VM::num(A) == 0.0f)
		{
			return false;
		}
		if (E.text == "GodMode" && ((I == 0 && VM::num(A) != float(int32(VM::num(A)))) || (I == 1 && VM::num(A) != 0.0f && VM::num(A) != 1.0f)))
		{
			return false;
		}
		const std::string Key = "console_argument_" + std::to_string(I);
		Inst.locals[Key] = A;
		Node Local;
		Local.kind = Node::Var;
		Local.text = Key;
		Call.args.push_back(std::move(Local));
	}
	if (!bCall)
	{
		return true;
	}
	Out = Machine.eval(Call, Inst);
	return Finite(Out);
}
}

bool UEIScriptSubsystem::ConsoleEval(const FString& Expression, bool bCallRoot, FString& OutText, int32& OutKind)
{
	OutKind = 0;
	if (!Machine.IsValid() || !Host.IsValid())
	{
		return false;
	}
	const ei::script::Program Parsed = ei::script::Program::parse("WorldScript\n(\n__console(" + std::string(TCHAR_TO_UTF8(*Expression)) + ")\n)\n");
	if (!Parsed.errors.empty() || Parsed.world.size() != 1 || Parsed.world[0].kind != ei::script::Stmt::Call || Parsed.world[0].args.size() != 1)
	{
		return false;
	}
	RefreshHeroes();
	Value Result;
	if (!EIConsoleEval::Run(*Machine, Parsed.world[0].args[0], Result, bCallRoot, !bCallRoot))
	{
		return false;
	}
	if (Result.kind == Value::Num)
	{
		OutKind = 1;
		OutText = FString::SanitizeFloat(VM::num(Result));
	}
	else if (Result.kind == Value::Str)
	{
		OutKind = 2;
		OutText = UTF8_TO_TCHAR(VM::text(Result).c_str());
	}
	return true;
}

namespace EIRecordedEval
{
// vm.gd PURE_CALLS without Random: a draw changes the stream, so it is no observation.
bool ReadOnly(const ei::script::Node& E, FString& OutError)
{
	using ei::script::Node;
	static const std::set<std::string> Pure = {"Not", "IsEqual", "IsLess", "IsGreater", "IsEqualString", "Add", "Sub", "Mul", "Div", "GSGetVar",
		"GetObject", "GetObjectByID", "GetObjectByName", "GetObjectID", "GroupSize", "GroupHas", "GroupCross", "UnitSee", "GroupSee", "PlayerSee",
		"GetUnitOfPlayer", "GetLeader", "GetMercsNumber", "GetX", "GetY", "GetZ", "GetZValue", "HP", "MaxHP", "GetMoney", "GetFutureX", "GetFutureY",
		"DistanceUnitUnit", "DistanceUnitPoint", "UnitInSquare", "IsDead", "IsAlive", "IsEnemy", "IsPlayerInDanger", "IsUnitVisible", "WasLooted",
		"IsUnitBlocked", "GetDiplomacy", "IsInArea", "GetLeverState", "HaveItem", "GetWorldTime", "Any", "Every"};
	if (E.kind != Node::Call)
	{
		return true;
	}
	if (!Pure.count(E.text))
	{
		OutError = TEXT("not a read-only query: ") + FString(UTF8_TO_TCHAR(E.text.c_str()));
		return false;
	}
	for (const Node& Arg : E.args)
	{
		if (!ReadOnly(Arg, OutError))
		{
			return false;
		}
	}
	return true;
}
}

bool UEIScriptSubsystem::RecordedEval(const FString& Expression, bool bReadOnly, double& OutNumber, FString& OutError)
{
	OutNumber = 0.0;
	if (!Machine.IsValid() || !Host.IsValid())
	{
		OutError = TEXT("no level script is running");
		return false;
	}
	const ei::script::Program Parsed = ei::script::Program::parse("WorldScript\n(\n__console(" + std::string(TCHAR_TO_UTF8(*Expression)) + ")\n)\n");
	if (!Parsed.errors.empty() || Parsed.world.size() != 1 || Parsed.world[0].kind != ei::script::Stmt::Call || Parsed.world[0].args.size() != 1)
	{
		OutError = TEXT("parse error");
		return false;
	}
	if (bReadOnly && !EIRecordedEval::ReadOnly(Parsed.world[0].args[0], OutError))
	{
		return false;
	}
	RefreshHeroes();
	// Unknown builtins only count: a misspelled or unsupported recording must not pass silently.
	const TMap<FString, int32> UnknownBefore = UnknownCalls();
	// A read-only query observes: its iterators stay its own (AUD-dfe71c1).
	VM::Instance Inst;
	const Value Result = bReadOnly ? Machine->probe(Parsed.world[0].args[0]) : Machine->eval(Parsed.world[0].args[0], Inst);
	const TMap<FString, int32> UnknownAfter = UnknownCalls();
	for (const TPair<FString, int32>& Call : UnknownAfter)
	{
		const int32* Was = UnknownBefore.Find(Call.Key);
		if (!Was || *Was != Call.Value)
		{
			OutError = TEXT("unknown builtin ") + Call.Key;
			return false;
		}
	}
	OutNumber = Result.kind == Value::Num ? double(VM::num(Result)) : 0.0;
	return true;
}

bool UEIScriptSubsystem::RunSnippet(const FString& Statements, FString* Errors, bool bNow)
{
	if (bStoryFrozen)
	{
		if (Errors) *Errors = TEXT("the zone's story is frozen");
		return false;
	}
	if (!Machine.IsValid() || !Host.IsValid())
	{
		if (Errors)
		{
			*Errors = TEXT("no level script is running");
		}
		return false;
	}
	ei::script::Program Program = ei::script::Program::parse("WorldScript\n(\n" + std::string(TCHAR_TO_UTF8(*Statements)) + "\n)\n");
	if (!Program.errors.empty())
	{
		if (Errors)
		{
			TArray<FString> Lines;
			for (const std::string& E : Program.errors)
			{
				Lines.Add(UTF8_TO_TCHAR(E.c_str()));
			}
			*Errors = FString::Join(Lines, TEXT("; "));
		}
		return false;
	}
	TSharedPtr<VM> Snippet = MakeShared<VM>(std::move(Program), Host.Get());
	Snippet->sharedVars = &CampaignVars();
	RefreshHeroes();
	Snippet->start();
	if (bNow)
	{
		Snippet->tick(0.0f);  // no script time passes; a Sleep or wait resumes on the ticks
		if (Snippet->finished())
		{
			for (const auto& Call : Snippet->unknownCalls) RetiredUnknownCalls[Call.first] += Call.second;
			return true;
		}
	}
	Snippets.Add(Snippet);
	return true;
}

ei::play::JournalEntries UEIScriptSubsystem::Journal() const
{
	// A co-op guest runs no script: the host's variables (JournalPanel on a client).
	return ei::play::journalEntries(Machine.IsValid() ? CampaignVars() : GuestVars);
}

const ei::play::QuestDoc& UEIScriptSubsystem::QuestDoc(const std::string& Id)
{
	auto It = Docs.find(Id);
	if (It == Docs.end())
	{
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const std::string Text = Data && Data->IsOpen() ? Data->Game().text("quest " + Id) : std::string();
		const ei::sidequests::Quest* Side = Text.empty() && Data && Data->IsOpen() ? EISideQuests::Find(this, UTF8_TO_TCHAR(Id.c_str())) : nullptr;
		It = Docs.emplace(Id, Side ? Side->document : ei::play::parseQuestDoc(Text)).first;
	}
	return It->second;
}

FDelegateHandle UEIScriptSubsystem::ObserveVariableAssignments(FEIOnVariableAssigned::FDelegate Observer)
{
	if (!Host.IsValid()) return {};
	const FDelegateHandle Handle = VariableAssignments.Add(MoveTemp(Observer));
	Host->variableAssigned = [WeakThis = TWeakObjectPtr<UEIScriptSubsystem>(this)](const std::string& Key, float Value)
	{
		if (UEIScriptSubsystem* Self = WeakThis.Get()) Self->VariableAssignments.Broadcast(Key, Value);
	};
	return Handle;
}

void UEIScriptSubsystem::RemoveVariableAssignmentObserver(FDelegateHandle Handle)
{
	VariableAssignments.Remove(Handle);
	if (!VariableAssignments.IsBound() && Host.IsValid()) Host->variableAssigned = {};
}

void UEIScriptSubsystem::OnVarChanged(const std::string& Key)
{
	// CampaignState.set_var: a "q." var set to 1 with three or more parts names the last quest.
	if (Key.rfind("q.", 0) == 0 && std::count(Key.begin(), Key.end(), '.') >= 2 && FMath::IsNearlyEqual(Var(Key), 1.0f))
	{
		const size_t A = Key.find('.', 2);
		const size_t B = Key.find('.', A + 1);
		LastQuest = UTF8_TO_TCHAR(Key.substr(A + 1, B == std::string::npos ? std::string::npos : B - A - 1).c_str());
	}
	// vm.gd _on_var_changed: apartyn<N> hires (>= 1) or dismisses mercenary N.
	if (const int N = ei::training::mercOfVar(Key); N >= 0)
	{
		float V = 0.0f;
		if (Machine.IsValid())
		{
			const auto It = CampaignVars().find(Key);
			V = It != CampaignVars().end() ? It->second : 0.0f;
		}
		if (AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
		{
			MercChanges += (V >= 1.0f ? Mode->HireMerc(N) : Mode->DismissMerc(N)) ? 1 : 0;
		}
		return;
	}
	const ei::play::QuestVar Q = ei::play::questVar(Key);
	if (!Q.valid || !Machine.IsValid())
	{
		return;
	}
	auto Get = [this](const std::string& K)
	{
		const auto It = CampaignVars().find(K);
		return It != CampaignVars().end() ? It->second : 0.0f;
	};
	AEIPlayGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	if (ei::smiles::recordCompletion(CompletedQuestIds, Q, Get(Key)) && GS)
	{
		GS->SmileParty();
	}
	// GameHUD._quest_flash: the quest lights named by the key's suffix.
	if (AEIQuestLights* QuestLights = AEIQuestLights::Find(this))
	{
		QuestLights->QuestChanged(Key, Get(Key));
	}
	// The field handler's network branch (AUD-3389430) skips the parent-quest check: the original's own multiplayer
	// maps (LMP). A co-op campaign runs the solo campaign's scripts, so it keeps the solo rule. CL-542 (GitHub #305):
	// zone1 presets the next zone's objectives (q.gz3g.q0g.1/.2, quest 0 until gz3g gives it); through the network
	// branch every co-op seat read them as a second "Leave the ruins / Go after the people who flee" pair.
	const bool bMultiplayer = EILmp::Active(this);
	// The authority's facts (the label, the sound, the bird for a whole quest at 2: GameHUD._send_bird); every seat
	// presents them through the one rule, AEICampaignViewController::FieldSeatQuestNote (CL-253).
	const std::string Label = ei::play::questNoteLabel(Q, Get(Key), Get("q." + Q.zone + "." + Q.quest), bMultiplayer);
	const FString NoteLabel = UTF8_TO_TCHAR(Label.c_str()), NoteQuest = UTF8_TO_TCHAR(Q.quest.c_str());
	const int32 Sound = int32(ei::play::questSoundPriority(Q, Get(Key)));
	const bool bBird = Q.objective < 0 && Get(Key) == 2.0f;
	if (auto* Session = UEICoopSessionSubsystem::Get(this))
	{
		Session->GuestQuestNote(NoteLabel, NoteQuest, Q.objective, Sound, bBird);
	}
	UGameInstance* Instance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	if (auto* Seat = Instance ? Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(GetWorld())) : nullptr)
	{
		Seat->FieldSeatQuestNote(NoteLabel, NoteQuest, Q.objective, Sound, bBird);
	}
}

void UEIScriptSubsystem::PlayQuestSound()
{
	if (QuestSoundPending <= 0) return;
	// GameHUD._play_quest_sound (deferred to the frame after the change).
	LastQuestSound = UTF8_TO_TCHAR(ei::play::questSound(QuestSoundPending).c_str());
	QuestSoundPending = 0;
	++QuestSounds;
	UEIAudioSubsystem::Ui(this, LastQuestSound);
}

void UEIScriptSubsystem::DelVar(const std::string& Key)
{
	if (Machine.IsValid())
	{
		CampaignVars().erase(Key);
	}
}

float UEIScriptSubsystem::Var(const std::string& Key) const
{
	if (!Machine.IsValid())
	{
		const auto Guest = GuestVars.find(Key);
		return Guest != GuestVars.end() ? Guest->second : 0.0f;
	}
	const auto It = CampaignVars().find(Key);
	return It != CampaignVars().end() ? It->second : 0.0f;
}

void UEIScriptSubsystem::ShareCampaignVars(UEIScriptSubsystem* Owner)
{
	CampaignOwner = Owner != this ? Owner : nullptr;
	if (Machine.IsValid()) CampaignVars();
}

std::map<std::string, float>& UEIScriptSubsystem::CampaignVars() const
{
	const UEIScriptSubsystem* Owner = CampaignOwner.Get();
	Machine->sharedVars = Owner && Owner != this && Owner->Machine.IsValid() ? &Owner->CampaignVars() : nullptr;
	return Machine->campaign();
}

std::vector<std::pair<std::string, float>> UEIScriptSubsystem::BriefingVars(const std::string& Prefix) const
{
	// A guest has only the host's values; its topics come from the host.
	return Machine.IsValid() ? Machine->gsVarList(Prefix, true) : VarList();
}

std::vector<std::pair<std::string, float>> UEIScriptSubsystem::VarList() const
{
	// By name (std::map); BriefingVars has the original's order for conversations.
	std::vector<std::pair<std::string, float>> Out;
	if (Machine.IsValid())
	{
		const auto& Table = CampaignVars();
		Out.assign(Table.begin(), Table.end());
	}
	else
	{
		Out.assign(GuestVars.begin(), GuestVars.end());
	}
	return Out;
}

void UEIScriptSubsystem::SetVar(const std::string& Key, float Value)
{
	if (Machine.IsValid())
	{
		CampaignVars()[Key] = Value;
		++VarChanges;
		OnVarChanged(Key);
	}
}

void UEIScriptSubsystem::FireEvent(const std::string& Name, float Player, const std::string& Text)
{
	if (Machine.IsValid() && !bStoryFrozen)
	{
		Machine->fireEvent(Name, {ei::script::Value::number(Player), ei::script::Value::string(Text)});
	}
}

void UEIScriptSubsystem::RunTicksNow(int32 Count)
{
	if (!Machine.IsValid() || !bStarted || bStoryFrozen)
	{
		return;
	}
	for (int32 I = 0; I < Count; ++I)
	{
		SightMemo.Reset();
		bSightMemo = true;
		Machine->tick(ei::play::LogicTick);
		bSightMemo = false;
		SightMemo.Reset();
		++FlushedTicks;
	}
}

void UEIScriptSubsystem::GivePartyExperience(float Amount, const char* Source, int64 Owner)
{
	// XpRules.give / the original world award (0x5911c0): nothing at all for zero, as a money-only side quest
	// (AUD-6be6819: before, every member's gain path ran and queued a 0 XP number).
	if (Amount == 0.0f)
	{
		return;
	}
	// XpRules.give: a formula mod's experience_reward over the whole amount first.
	if (EIMods::HasFormula("experience_reward")
		&& (!EIMods::Formula(this, "experience_reward", Amount, {}, Source) || Amount == 0.0f))
	{
		return;
	}
	const UWorld* World = GetWorld();
	if (const auto* Mode = World ? World->GetAuthGameMode<AEICoopSessionPlayGameMode>() : nullptr)
	{
		if (auto* Session = UEICoopSessionSubsystem::Get(this))
		{
			const bool bShared = FCStringAnsi::Strcmp(Source, "quest") == 0 || FCStringAnsi::Strcmp(Source, "kill") == 0;
			Session->AwardNetworkExperience(*Mode, Amount, bShared, Owner);
		}
		return;
	}
	// Heroes and mercenaries remain eligible while revivable.
	TArray<AEIUnit*> Members;
	for (const TWeakObjectPtr<AEIUnit>& W : Party)
	{
		if (AEIUnit* U = W.Get(); U && U->SharesExperience())
		{
			Members.Add(U);
		}
	}
	if (!EICoopSessionIdentity::MenuSession() && World && World->GetNetMode() == NM_Standalone && !EILmp::Active(this))
	{
		// XpRules._party_split uses the deployed solo party, including its pets.
		for (TActorIterator<AEIUnit> It(World); It; ++It)
		{
			if (It->bPet && It->SharesExperience()) Members.AddUnique(*It);
		}
		// ... and a unit a script put under the player's control (AddUnitUnderControl: gz3d1's
		// captive while q13oh pays), which XpRules.party_of counts by its controller and which a
		// kill's share (AEIUnit::AwardExperience) already counted here.
		for (const TWeakObjectPtr<AEIUnit>& W : Controlled)
		{
			if (AEIUnit* U = W.Get(); U && U->bScriptControlled && U->bPlayerUnit && U->SharesExperience()) Members.AddUnique(U);
		}
	}
	const int32 Option = UEIGameplaySettings::SpFullXpNow();
	const AEIUnit* Main = AEIPlayGameMode::MainHero(this);
	for (AEIUnit* U : Members)
	{
		U->GainExperience(ei::play::partyShareFor(Amount, Members.Num(), Option, U == Main));
	}
}

AEIUnit* UEIScriptSubsystem::FindScriptUnit(int64 Id) const
{
	return ById.FindRef(Id).Get();
}

TArray<AEIUnit*> UEIScriptSubsystem::ScriptUnits() const
{
	TArray<AEIUnit*> Out;
	for (const TPair<int64, TWeakObjectPtr<AEIUnit>>& P : ById)
	{
		if (AEIUnit* U = P.Value.Get())
		{
			Out.Add(U);
		}
	}
	return Out;
}

TMap<FString, float> UEIScriptSubsystem::Vars() const
{
	++VarTableCopies;
	TMap<FString, float> Out;
	if (Machine.IsValid())
	{
		for (const auto& V : CampaignVars())
		{
			Out.Add(UTF8_TO_TCHAR(V.first.c_str()), V.second);
		}
	}
	else
	{
		for (const auto& V : GuestVars)
		{
			Out.Add(UTF8_TO_TCHAR(V.first.c_str()), V.second);
		}
	}
	return Out;
}

TArray<FEISavedQuest> UEIScriptSubsystem::Quests(FString& Recording) const
{
	TArray<FEISavedQuest> Out;
	Recording.Reset();
	if (!Machine.IsValid())
	{
		return Out;
	}
	Recording = UTF8_TO_TCHAR(Machine->questRecording.c_str());
	for (const VM::RecordedQuest& Q : Machine->quests)
	{
		FEISavedQuest& S = Out.AddDefaulted_GetRef();
		S.Id = UTF8_TO_TCHAR(Q.id.c_str());
		for (const VM::QuestObjective& O : Q.objs)
		{
			S.Kinds.Add(UTF8_TO_TCHAR(O.kind.c_str()));
			S.Args.Add(UTF8_TO_TCHAR(O.arg.c_str()));
			S.Args2.Add(O.arg2);
			S.Done.Add(O.done);
		}
		S.bDefined = Q.defined;
		S.bFinished = Q.finished;
		S.Cur = Q.cur;
	}
	return Out;
}

void UEIScriptSubsystem::RestoreQuests(const TArray<FEISavedQuest>& In, const FString& Recording)
{
	if (!Machine.IsValid())
	{
		return;
	}
	Machine->quests.clear();
	for (const FEISavedQuest& S : In)
	{
		VM::RecordedQuest Q;
		Q.id = TCHAR_TO_UTF8(*S.Id);
		for (int32 I = 0; I < S.Kinds.Num() && I < S.Args.Num() && I < S.Args2.Num() && I < S.Done.Num(); ++I)
		{
			Q.objs.push_back({TCHAR_TO_UTF8(*S.Kinds[I]), TCHAR_TO_UTF8(*S.Args[I]), S.Args2[I], S.Done[I]});
		}
		Q.defined = S.bDefined;
		Q.finished = S.bFinished;
		Q.cur = S.Cur;
		Machine->quests.push_back(std::move(Q));
	}
	// A recording that is not a saved quest is dropped (vm.gd restore).
	const std::string R = TCHAR_TO_UTF8(*Recording);
	const bool bKnown = std::any_of(Machine->quests.begin(), Machine->quests.end(), [&R](const VM::RecordedQuest& Q) { return Q.id == R; });
	Machine->questRecording = bKnown ? R : std::string();
}

int32 UEIScriptSubsystem::QuestsRecorded() const { return Machine.IsValid() ? int32(Machine->quests.size()) : 0; }
int32 UEIScriptSubsystem::QuestObjectivesMet() const { return Machine.IsValid() ? Machine->questObjectivesMet : 0; }
int32 UEIScriptSubsystem::QuestsFinished() const { return Machine.IsValid() ? Machine->questsFinished : 0; }

FString UEIScriptSubsystem::QuestTrace() const
{
	TArray<FString> Out;
	if (Machine.IsValid())
	{
		for (const VM::RecordedQuest& Q : Machine->quests)
		{
			const int32 Met = int32(std::count_if(Q.objs.begin(), Q.objs.end(), [](const VM::QuestObjective& O) { return O.done; }));
			Out.Add(FString::Printf(TEXT("%s:%d/%d%s"), UTF8_TO_TCHAR(Q.id.c_str()), Met, int32(Q.objs.size()), Q.finished ? TEXT(" done") : TEXT("")));
		}
	}
	return FString::Join(Out, TEXT(", "));
}

TArray<FString> UEIScriptSubsystem::CompletedJournalQuests() const
{
	TArray<FString> Out;
	for (const std::string& Id : CompletedQuestIds)
	{
		Out.Add(UTF8_TO_TCHAR(Id.c_str()));
	}
	return Out;
}

void UEIScriptSubsystem::SaveNpcBehavior(const AEIUnit& U, FEISavedUnit& Out) const
{
	FEISavedNpcBehavior& Saved = Out.ScriptNpc;
	Saved = {};
	const AEIUnitAI* AI = Cast<AEIUnitAI>(U.GetController());
	if (!AI || U.bPlayerUnit || !U.IsAlive()) return;

	const TWeakObjectPtr<AEIUnit> Key(const_cast<AEIUnit*>(&U));
	const FOrder* Order = Orders.Find(Key);
	// Follow is a temporary order layered over a calm motivation. UMFollow is
	// itself a motivation and belongs in the unit's persistent record.
	const bool bTemporaryFollow = Order && Order->bStoryFollow;
	Saved.bCalm = bTemporaryFollow ? Order->bCalmWasScript : AI->bScriptCalm;
	if (Saved.bCalm)
	{
		Saved.Model = bTemporaryFollow ? Order->CalmModel : AI->LogicModel;
		Saved.Home = bTemporaryFollow ? Order->CalmHome : AI->Home;
		Saved.Radius = bTemporaryFollow ? Order->CalmRadius : AI->GuardRadius;
		Saved.Stay = bTemporaryFollow ? Order->CalmStay : AI->ScriptStay;
		Saved.bKeepAuthoredRoute = !(bTemporaryFollow ? Order->CalmRoute : AI->Route).IsEmpty();
		const AEIUnit* Target = bTemporaryFollow ? Order->CalmTarget.Get() : AI->FollowTarget.Get();
		if (Saved.Model == 6 && Target && Target->IsAlive())
		{
			Saved.FollowTarget = Target->ScriptId;
			Saved.bFollowParty = Target->bPlayerUnit;
		}
	}
	Saved.bNoMotivation = NoMotivation.Contains(Key);
	Saved.bMotivations = AI->bScriptMotivations;
	if (Saved.bMotivations)
	{
		const ei::play::Motivations& M = AI->Mots;
		Saved.bFight = M.fight;
		Saved.bSuspicion = M.suspicion;
		Saved.bCorpse = M.corpse;
		Saved.Fear = M.fear;
		Saved.bRevenge = M.revenge;
		Saved.bPlayer = M.player;
	}
}

void UEIScriptSubsystem::RestoreNpcBehavior(AEIUnit* U, const FEISavedUnit& In, bool bFreshParty)
{
	AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
	if (!AI || U->bPlayerUnit || !U->IsAlive()) return;

	// Keep the already restored action state and use no new random draw.
	const auto SetCalm = [AI](int32 Model, const FVector& Home, float Radius, float Stay, AEIUnit* Leader, bool bKeepAuthoredRoute = false)
	{
		AI->bScriptCalm = true;
		AI->LogicModel = Model;
		AI->Home = AI->ScriptPoint = Home;
		AI->GuardRadius = Radius >= 0.0f ? Radius : AI->AiReg("Logic", "GuardRadius", 10.0f) * 100.0f;
		AI->ScriptStay = Stay;
		AI->FollowTarget = Leader;
		if (!bKeepAuthoredRoute)
		{
			AI->Route.Reset();
			AI->RouteIndex = 0;
		}
	};
	const FEISavedNpcBehavior& Saved = In.ScriptNpc;
	if (Saved.bCalm || Saved.bMotivations || Saved.bNoMotivation)
	{
		if (Saved.bCalm)
		{
			AEIUnit* Leader = Saved.bFollowParty && bFreshParty ? nullptr : ById.FindRef(Saved.FollowTarget).Get();
			if (Leader == U || (Leader && (!Leader->IsAlive() || Leader->bPlayerUnit != Saved.bFollowParty))) Leader = nullptr;
			SetCalm(Saved.Model, Saved.Home, Saved.Radius, Saved.Stay, Leader, Saved.bKeepAuthoredRoute);
		}
		if (Saved.bMotivations)
		{
			AI->ScriptMotivations() = {Saved.bFight, Saved.bSuspicion, Saved.bCorpse, Saved.Fear, Saved.bRevenge, Saved.bPlayer};
		}
		if (Saved.bNoMotivation) NoMotivation.Add(U);
		else NoMotivation.Remove(U);
		return;
	}

	// Older imports keep their original fields. Applying them also marks the
	// native state for the next save, so a second reload can use the same logic.
	if (In.bImportUm || In.ImportMode == 6)
	{
		ei::play::Motivations M;
		if (In.bImportUm)
		{
			M.fight = In.ImportUmFight != 0;
			M.revenge = In.ImportUmFight == 2;
			M.suspicion = In.bImportUmSuspicion;
			M.corpse = In.bImportUmCorpse;
			M.fear = In.ImportUmFear;
		}
		AI->ScriptMotivations() = M;
	}
	if (In.ImportMode == 6)
	{
		SetCalm(0, U->GetActorLocation(), -1.0f, -1.0f, nullptr);
		NoMotivation.Add(U);
	}
	else if (In.ImportMode == 1 || In.ImportMode == 3)
	{
		const FVector2D P = In.ImportPoint;
		const float Height = Map.IsValid() ? Map->HeightAtEI(float(P.X), float(P.Y)) : 0.0f;
		const FVector Point(P.X * 100.0, -P.Y * 100.0, Height * 100.0);
		NoMotivation.Remove(U);
		SetCalm(In.ImportMode, Point, In.ImportMode == 1 && In.ImportRadius >= 0.0f ? In.ImportRadius * 100.0f : -1.0f, In.ImportMode == 1 ? In.ImportStay : -1.0f, nullptr);
	}
}

void UEIScriptSubsystem::RestoreVars(const TMap<FString, float>& In, const TArray<FString>& Completed)
{
	CompletedQuestIds.clear();
	for (const FString& Id : Completed)
	{
		CompletedQuestIds.insert(TCHAR_TO_UTF8(*Id));
	}
	if (Machine.IsValid())
	{
		for (const TPair<FString, float>& V : In)
		{
			const std::string Key = TCHAR_TO_UTF8(*V.Key);
			CampaignVars()[Key] = V.Value;
			// Older saves only have the q.* variables. Recover completions without replaying them.
			ei::smiles::recordCompletion(CompletedQuestIds, ei::play::questVar(Key), V.Value);
		}
	}
}

int32 UEIScriptSubsystem::ParticleSourcesNow() const
{
	const AEIParticles* P = AEIParticles::Find(this);
	int32 Live = 0;
	for (const TPair<int32, int32>& F : ParticleSources)
	{
		Live += P && P->HasEffect(F.Value) ? 1 : 0;
	}
	return Live;
}

int32 UEIScriptSubsystem::LightsNow() const
{
	int32 N = 0;
	for (const TPair<int32, TWeakObjectPtr<UPointLightComponent>>& L : Lights)
	{
		N += L.Value.IsValid() ? 1 : 0;
	}
	return N;
}

int32 UEIScriptSubsystem::Threads() const { return Machine.IsValid() ? Machine->threadsRun : 0; }
int32 UEIScriptSubsystem::Triggers() const { return Machine.IsValid() ? Machine->triggersFired : 0; }
int32 UEIScriptSubsystem::Spawned() const { return Machine.IsValid() ? Machine->spawned : 0; }
int32 UEIScriptSubsystem::Instances() const { return Machine.IsValid() ? int32(Machine->instancesNow().size()) : 0; }

TMap<FString, int32> UEIScriptSubsystem::Fired() const
{
	TMap<FString, int32> Out;
	if (Machine.IsValid())
	{
		for (const auto& C : Machine->fired)
		{
			Out.Add(UTF8_TO_TCHAR(C.first.c_str()), C.second);
		}
	}
	return Out;
}

void UEIScriptSubsystem::LogUnknownCalls()
{
	if (!Machine.IsValid()) return;
	size_t Total = Machine->unknownCalls.size() + RetiredUnknownCalls.size();
	for (const TSharedPtr<VM>& Snippet : Snippets) Total += Snippet.IsValid() ? Snippet->unknownCalls.size() : 0;
	if (Total == 0 || int32(Total) <= LoggedUnknownCalls.Num()) return;  // the common case: nothing new
	for (const TPair<FString, int32>& Call : UnknownCalls())
	{
		if (!LoggedUnknownCalls.Contains(Call.Key))
		{
			LoggedUnknownCalls.Add(Call.Key);
			UE_LOG(LogEIScript, Warning, TEXT("script: unknown builtin %s ignored (the original rejects it)"), *Call.Key);
		}
	}
}

TMap<FString, int32> UEIScriptSubsystem::UnknownCalls() const
{
	TMap<FString, int32> Out;
	if (Machine.IsValid())
	{
		for (const auto& C : Machine->unknownCalls)
		{
			Out.Add(UTF8_TO_TCHAR(C.first.c_str()), C.second);
		}
	}
	for (const TSharedPtr<VM>& Snippet : Snippets)
	{
		for (const auto& C : Snippet->unknownCalls)
		{
			Out.FindOrAdd(UTF8_TO_TCHAR(C.first.c_str())) += C.second;
		}
	}
	for (const auto& C : RetiredUnknownCalls) Out.FindOrAdd(UTF8_TO_TCHAR(C.first.c_str())) += C.second;
	return Out;
}

void UEIScriptSubsystem::TrackWorldFx(const std::string& Name,const std::vector<ei::script::Value>& Args,int32 Id)
{
 if (bReplayingWorldFx || Args.empty()) return;
 const size_t Required=ei::scriptworldfx::requiredArgs(Name);
 if (!Required || Args.size()<Required) return;
 auto Numbered=Args;Numbered[0]=ei::script::Value::number(float(Id));
 for(size_t I=1;I<Required;++I){
  if(Name=="AttachParticles"||Name=="AttachParticleSource"){
   if(Numbered[I].kind!=Value::Obj) Numbered[I]=Value(); // existing Unit(Value) no-op, not a guessed owner
  }else if(Name=="CreateParticleSource"&&I==5) Numbered[I]=Value::string(VM::text(Args[I]));
  else if(Name=="CreateFXSource"&&I==6) Numbered[I]=Value::string(Args[I].kind==Value::Str?Args[I].str:std::string());
  else Numbered[I]=Value::number(VM::num(Args[I])); // actual native numeric-string interpretation
 }
 WorldFx.track({Name,std::move(Numbered),Id});
}
void UEIScriptSubsystem::ReplayWorldFxCommand(const ei::scriptworldfx::Command& Command)
{
 if (!Host.IsValid() || !ei::scriptworldfx::family(Command.name)) return;
 bool Known=true;Host->call(Command.name,Command.args,Known);
}
void UEIScriptSubsystem::EnsureReplicaHost()
{
	if (!Host.IsValid()) Host = MakeShared<FEIScriptHost>(*this);  // the builtins' presentation only: no VM runs
}

void UEIScriptSubsystem::ClearWorldFxRuntime()
{
 if (AEIParticles* Particles=AEIParticles::Find(this))
  for (const auto& Source : ParticleSources) Particles->RemoveEffect(Source.Value);
 ParticleSources.Reset();
 for (const auto& Light : Lights) if (Light.Value.IsValid()) Light.Value->DestroyComponent();
 Lights.Reset();
 if (AEILightning* Lightning=Bolts.IsEmpty()?nullptr:AEILightning::Get(GetWorld()))
  for (const auto& Bolt : Bolts) Lightning->Remove(Bolt.Value);
 Bolts.Reset();
 for (const auto& Source : WorldFx.sources())
  if (Source.family=='s') UEIAudioSubsystem::DeleteScriptFxSource(this,Source.id);
 FxSounds.Reset();
}

void UEIScriptSubsystem::RelocateUnit(AEIUnit* U, float X, float Y, float PlacementZ)
{
	if (!U) return;
	if (FOrder* O = Orders.Find(U))
	{
		EndStoryFollow(U, *O);
	}
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
	{
		AI->ScriptStop();
	}
	Orders.Remove(U);
	U->ScriptPlacementZ = PlacementZ;
	const double Base = Map.IsValid() ? Map->StandableHeightAtEI(X, Y) : 0.0;
	const double CapsuleZ = (Base + U->ScriptPlacementZ) * 100.0 + U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0;
	const FVector At(double(X) * 100.0, -double(Y) * 100.0, CapsuleZ);
	U->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
	U->SetLogicSpot(At);
	U->NoteLogicDrawn(At);
	if (UEIGridNav* Grid = UEIGridNav::Get(U)) Grid->SyncPlacedUnit(U);
	++Teleports;
}
