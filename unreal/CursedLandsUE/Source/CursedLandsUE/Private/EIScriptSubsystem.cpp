#include "EIScriptSubsystem.h"
#include "EIFormats_godotimport.h"
#include "EIMods.h"
#include "EICampGrants.h"
#include "EICampaignViewController.h"
#include "EICoopBroadcast.h"
#include "EICoopGuest.h"
#include "EIFormats_console.h"
#include "EIFormats_camera.h"
#include "Camera/PlayerCameraManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "EIFormats_fog.h"
#include "EngineUtils.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionIdentity.h"
#include "EIPlayerController.h"
#include "EILmp.h"
#include "EIOptions.h"
#include "EIFormats_gipatarrival.h"
#include "EIFormats_catacomb.h"
#include "EIFormats_astralscript.h"
#include "EISideQuests.h"

#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "EIFormats.h"
#include "EIFormats_campaignai.h"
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
#include "EIRainSnow.h"
#include "EIFormats_particle_data.h"
#include "EIMusicSubsystem.h"
#include "EIHUD.h"
#include "EIMovieSubsystem.h"
#include "EIBriefings.h"
#include "EIDaylightSubsystem.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "EIPlayGameMode.h"
#include "EIGameplaySettings.h"
#include "EIGameMode.h"
#include "EIUnitPanelDetails.h"
#include "EIPlayGameState.h"
#include "EIQuestBird.h"
#include "EIQuestLights.h"
#include "EIScript.h"
#include "EIFormats_missionlua.h"
#include "EIFormats_script_queries.h"
#include "EIFormats_spellcast.h"
#include "EIUnit.h"
#include "EIUnitView.h"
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
// EI-Rebuild rounds motion operands to nearest, ties to even.
static int32 MotionInt(float N)
{
	return FMath::IsFinite(N) && N >= -2147483648.f && N < 2147483648.f ? int32(FMath::RoundHalfToEven(N)) : 0;
}

struct FEIScriptHost : public ei::script::Host, public ei::script::QueryFacts
{
	UEIScriptSubsystem& S;
	FRandomStream Rng;
	int32 PartySendTick = -1;
	TSet<int32> SentParties;
	explicit FEIScriptHost(UEIScriptSubsystem& In) : S(In), Rng(int32(FPlatformTime::Cycles())) {}

	AEIUnit* Unit(int64 Id) const
	{
		// During a revisit's catch-up the party is out of the world (0x5957e0, StoreUnits 0x590a40): a script that
		// kept a hero's id resolves nothing (ACC-53f4846). bAbsent is set for the catch-up alone (EIAbsence.cpp).
		AEIUnit* U = S.FindScriptUnit(Id);
		return U && U->bAbsent ? nullptr : U;
	}
	AEIUnit* Unit(const Value& V) const { return V.kind == Value::Obj ? Unit(V.obj) : nullptr; }
	static void StopOrders(UEIScriptSubsystem& Scripts, AEIUnit* U)
	{
		if (UEIScriptSubsystem::FOrder* O = Scripts.Orders.Find(U))
		{
			Scripts.EndStoryFollow(U, *O);
		}
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
		{
			AI->ScriptStop();
		}
		Scripts.Orders.Remove(U);
	}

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
			F.aiClass = U->MoveClass();  // GetAIClass follows the current posture, including crawl and lie.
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
	virtual bool hasQuestItem(const Value& Item) const override
	{
		// QObjGetItem polls through the VM even for a Lua quest.
		return BagQuestItem(Item) || (S.Mission && CarriedQuestItem(0, Item));
	}
	virtual float worldHour() const override { return S.WorldHour; }
	virtual float nightValue() const override
	{
		// IsNight reads the fractional darkness, not the boolean night flag.
		// FixWorldTime retains a signed remainder. Negative hours are before dawn.
		return S.WorldHour >= 0.f ? ei::fog::darkness(S.WorldHour) : 1.f;
	}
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

	TArray<AEIUnit*, TInlineAllocator<8>> LmpParty(int Player, bool bRosterOnly = false) const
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
		// GetParty()->members supplies permanent slots (including dead
		// records). An escort only joins the player's live unit list.
		for (const auto* List : {&S.Party, &S.Controlled})
		{
			if (bRosterOnly && List == &S.Controlled) continue;
			for (const auto& Entry : *List)
				if (auto* U = Entry.Get(); EICoopCommand::Commands(Owner, U))
					Records.AddUnique(U);
		}
		return Records;
	}

	virtual int64_t playerMember(int Player, int Slot) const override
	{
		if (!EILmp::Active(&S)) return partyMember(Slot);
		const auto Records = LmpParty(Player, true);
		return Records.IsValidIndex(Slot) ? Records[Slot]->ScriptId : 0;
	}

	virtual int livingMembers(int Player) const override
	{
		if (!EILmp::Active(&S)) return QueryFacts::livingMembers(Player);
		int Living = 0;
		for (const AEIUnit* U : LmpParty(Player, true)) Living += U->IsAlive() ? 1 : 0;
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
	// Player::HasLoot compares the script id, not the first name with that id.
	// Keep support for legacy scripts which pass a name instead of a number.
	bool QuestMatches(const std::string& Id, const Value& Item) const
	{
		const auto* D = Db();
		if (!UEIGameDataSubsystem::IsQuestItem(D, Id)) return false;
		const std::string Key = QuestKey(Id);
		if (Item.kind == Value::Str) return Key == QuestKey(QuestName(Item));
		const auto* Row = D->find("quest_items", Key);
		const float Number = VM::num(Item);
		return Row && Number >= -2147483648.f && Number < 2147483648.f &&
			ei::Database::number(*Row, "script_id", -1.f) == float(int32(Number));
	}
	bool CarriedQuestItem(int32 Seat, const Value& Item) const
	{
		for (AEIUnit* U : LmpParty(Seat))
		{
			if (U->bAbsent) continue;
			// A search must neither roll loot nor resurrect a stolen item.
			const auto& Carried = U->HasPockets() ? U->Pockets() : U->QuestItems;
			for (const FString& Spec : Carried)
				if (QuestMatches(ei::play::parseStack(TCHAR_TO_UTF8(*Spec)).id, Item)) return true;
		}
		return false;
	}
	const FString* BagQuestItem(const Value& Wanted) const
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
			if (Item.Value > 0 && QuestMatches(Id, Wanted))
			{
				return &Item.Key;
			}
		}
		return nullptr;
	}
	// The caller selects the purse. Both mission languages use the same bag,
	// counters, and pickup presentation, including co-op loot copying.
	void ChangeInventory(const std::string& Name, const Value& What)
	{
		auto* GS = Purse();
		if (!GS) return;
		if (Name == "EraseQuestItem")
		{
			if (const FString* Id = BagQuestItem(What); Id && GS->RemoveBagItems(*Id, 1))
				++S.QuestItemsErased;
		}
		else if (Name == "GiveMoney")
		{
			const float Amount = VM::num(What);
			if (!(Amount >= -2147483648.f && Amount < 2147483648.f)) return;
			const int32 Money = int32(Amount);
			const int64 Balance = int64(GS->Money) + Money;
			if (Balance < MIN_int32 || Balance > MAX_int32) return;
			if (Money > 0) GS->Receive({FString::Printf(TEXT("money [%d]"), Money)});
			else GS->Money += Money;
			S.MoneyGiven = int32(FMath::Clamp<int64>(int64(S.MoneyGiven) + Money, MIN_int32, MAX_int32));
		}
		else
		{
			S.ItemsGiven += GS->Receive({UTF8_TO_TCHAR(VM::text(What).c_str())});
		}
	}

	Value LuaInventory(const std::string& Name, int32 Seat, const Value& What)
	{
		const bool bHave = Name == "HaveItem";
		const bool bCount = Name == "GetLootItemsCount";
		const bool bMoney = Name == "GetMoney";
		const Value Missing = bHave || bCount || bMoney ? Value::number(0) : Value();
		auto* GS = Purse();
		if (Seat < 0 || !GS) return Missing;
		auto* Session = UEICoopSessionSubsystem::Get(&S);
		int64 Owner = 0;
		const bool bLmp = EILmp::Active(&S);
		if (Seat > 0)
		{
			// A seat number is not a durable owner id. Never fall through to
			// the host's purse if the guest has not deployed yet.
			if (!Session || !Session->GameplayReady() || !EICoopSessionIdentity::MenuSession()) return Missing;
			const auto Members = LmpParty(Seat);
			if (Members.IsEmpty()) return Missing;
			Owner = Session->HeroOwner(Members[0]);
			if (Owner <= 0 || (bLmp && !Session->LiveBag(Owner))) return Missing;
		}
		// In story co-op the quest list is common even with loot copies off.
		// In LMP an explicit grant belongs to the named player.
		const bool bSharedQuest = !bLmp && (bHave || Name == "EraseQuestItem");
		const bool bGive = Name == "GiveItem" || Name == "GiveQuestItem";
		const bool bFind = !bLmp && (bGive || (Name == "GiveMoney" && What.num > 0));
		FEICoopPurseScope Scope(Session, bSharedQuest ? 0 : Owner, bFind);
		if (bMoney) return Value::number(money());
		if (bHave)
		{
			++S.ItemChecks;
			return Value::number(BagQuestItem(What) || CarriedQuestItem(Seat, What));
		}
		if (bCount)
		{
			// Count current inventory, not cumulative corpse pickups. A
			// material stack is one object with an internal quantity.
			const auto* D = Db();
			const auto* Mode = S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
			const auto* Held = Mode && Mode->LuaPartyLoot.Name == Mode->CurrentParty ? &Mode->LuaPartyLoot.Held : nullptr;
			int64 Count = 0;
			for (const auto& Pair : GS->Bag)
			{
				const int64 Loose = int64(Pair.Value) - (Held ? Held->FindRef(Pair.Key) : 0);
				if (Loose > 0)
					Count += D && ei::play::itemKind(*D, TCHAR_TO_UTF8(*Pair.Key)) == "material" ? 1 : Loose;
			}
			return Value::number(float(Count));
		}
		if (bGive)
		{
			const auto* D = Db();
			const auto Stack = ei::play::parseStack(What.str);
			if (!D) return {};
			const std::string Id = ei::spells::canonicalRune(*D, Stack.id);
			const std::string Kind = ei::play::itemKind(*D, Id);
			if (Kind.empty() || (Kind == "spell" && !ei::spells::parse(*D, Id.substr(6)).proto)) return {};
			// In CreateItemNamed only materials accept a quantity in brackets.
			if (Kind != "material" && Stack.count != 1)
			{
				ChangeInventory(Name, Value::string(Stack.id));
				return {};
			}
		}
		ChangeInventory(Name, What);
		return {};
	}
	// _remove_carried_quest: the first match leaves each of the unit's views.
	void RemoveCarried(AEIUnit* U, const Value& Wanted) const
	{
		auto Drop = [&](TArray<FString>& Items)
		{
			for (int32 I = 0; I < Items.Num(); ++I)
			{
				if (QuestMatches(ei::play::parseStack(TCHAR_TO_UTF8(*Items[I])).id, Wanted))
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
	// EI-Rebuild AIMemory::MeasureExposure and PlayerServer::SendPartyState.
	// Use current logic positions even when a script has just moved a unit,
	// without advancing the AI's randomized neighbour refresh.
	bool EnemyNear(const AEIUnit& U) const
	{
		const auto* AI = Cast<AEIUnitAI>(U.GetController());
		if (!AI || !U.IsAlive() || U.bScriptHidden || U.bAbsent) return false;
		const auto Feet = [](const AEIUnit& Unit) {
			return Unit.LogicLocation() - FVector(0,0,Unit.GetSimpleCollisionHalfHeight());
		};
		const auto Eye = [&Feet](const AEIUnit& Unit) {
			return Feet(Unit) + FVector(0,0,ei::play::eyeOffset(Unit.GetSimpleCollisionHalfHeight(), Unit.Stance, false));
		};
		const auto* Grid = UEIGridNav::Get(&S);
		const FVector Here = Feet(U);
		const int X = ei::campaignai::noticeCell(Here.X / 100.);
		const int Y = ei::campaignai::noticeCell(-Here.Y / 100.);
		const double Reach = AEIUnitAI::SensesCm(U) / 1600.;
		// Combat movement factors exclude the terrain sound used by footsteps.
		const auto Running = [](const AEIUnit& Unit) { return Unit.bRunning && !Unit.Stance && Unit.GetVelocity().Size2D() > 10.; };
		const float Noise = U.GetVelocity().Size2D() > 10. ? ei::play::moveNoise(Running(U) ? "run" : "walk", U.Stance) : 0.f;
		const float Scent = U.Smell(true);
		for (const auto& Pair : S.ById)
		{
			const AEIUnit* Other = Pair.Value.Get();
			if (!Other || Other == &U || Other->bAbsent || Other->bScriptHidden || !Other->IsAlive()) continue;
			const FVector There = Feet(*Other);
			if (!ei::campaignai::noticeCellListed(Reach, ei::campaignai::noticeCell(There.X / 100.) - X,
				ei::campaignai::noticeCell(-There.Y / 100.) - Y) || !AI->IsHostile(Other)) continue;
			const float Distance = float(FVector::Dist(Here, There) / 100.);
			const auto Exposed = [Distance](float Range) { return Range > 0 && Distance / Range <= 2.f; };
			if (Exposed(Other->LifeSense() * U.LifeDetect())) return true;
			if (Noise && Exposed((Running(*Other) ? 0.5f : 1.f) * Noise * Other->HearingRange() * U.HearingDetect())) return true;
			const float Sight = Other->SightFactor() * U.VisFactor() * Other->SightCm() * 0.01f * U.SightDetect();
			if (Distance < Sight && Exposed((Grid ? Grid->SightRay(Eye(U), Eye(*Other)) : 1.f) * Sight)) return true;
			if (Scent && Exposed(Other->Smell(false) * Scent)) return true;
		}
		return false;
	}
	bool InDanger() const
	{
		// ACC-2457ef6: game.exe's IsPlayerInDanger reads the party state 2, the one party rule
		// (AEIUnitAI::InDangerAmong), here over every player's units (vm.gd _in_danger walks each controller; CL-1113:
		// only the host's were asked): the one list of the players' heroes, and what a guest commands beside its hero.
		const TArray<AEIUnit*> Mine = S.PlayersHeroesHere();
		return AEIUnitAI::InDangerAmong(S.GetWorld(), [&Mine](const AEIUnit* P)
		{
			return Mine.Contains(P) || (!P->bPet && !P->bScriptHidden && EICoopCommand::Commander(P) > 0);
		});
	}
	// EI-Rebuild mode commands address any living unit with a brain.
	// Keep the legacy mission interpreter's NPC-only behavior.
	bool bLuaMode = false;
	AEIUnitAI* ModeAI(AEIUnit* U) const
	{
		return U && (bLuaMode || !U->bPlayerUnit) && U->IsAlive() ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
	}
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
			// AddUnitToServer's dialogue name is independent of its lookup key.
			if (const AEIUnit* U = P.Value.Get(); U && !U->bLuaServerUnit && U->MobName.Equals(Want, ESearchCase::IgnoreCase))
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
			// Idle clears the modes and stops the brain action in Lua. The
			// legacy interpreter lets an order already under way run.
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				if (AEIUnitAI* AI = ModeAI(U))
				{
					if (bLuaMode) AI->ScriptStop();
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
		// ---- motivations (vm.gd _um_clear, _um_add, _mode)
		if (Name == "UMClear" || Name == "UMPlayer")
		{
			if (AEIUnitAI* AI = ModeAI(Unit(Arg(A, 0))))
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
			if (AEIUnitAI* AI = ModeAI(Unit(Arg(A, 0))))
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
			if (AEIUnitAI* AI = ModeAI(Unit(Arg(A, 0))))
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
			if (AEIUnitAI* AI = ModeAI(Unit(Arg(A, 0))))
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
				// Lua selects a post on the next decision. StandardGuard and
				// StandardSentry stop the old action above. UnitMode additions
				// alone leave an explicit walk or cast undisturbed.
				if (!bLuaMode)
				{
					if (AEIUnit* Mover = Unit(Arg(A, 0)))
					{
						Mover->MoveTo(Point, AI->bScriptRun);
						++S.Moves;
					}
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
			AEIUnitAI* AI = ModeAI(U);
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
				const float Amount = Num(A, bSkill ? 2 : 1);
				if (Amount >= -2147483648.f && Amount < 2147483648.f)
					S.ScriptGrants += U->ScriptGrant(UTF8_TO_TCHAR(Name.c_str()), bSkill ? Str(A, 1) : FString(), int32(Amount)) ? 1 : 0;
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
		if (Name == "AddMob" || Name == "AddMobEx")
		{
			const EEIMobLoad LoadMode = Name == "AddMob" ? EEIMobLoad::Once
				: N > 1 && FMath::IsNearlyEqual(float(Num(A, 1)), 1.f) ? EEIMobLoad::ObjectsOnly : EEIMobLoad::Repeat;
			S.AddMob(Str(A, 0), LoadMode);
			return Value();
		}
		// Legacy AddUnitUnderControl(player, unit): the unit joins the player's side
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
		// Legacy scripts pass just the unit (AUD-59d327e). Lua passes a player
		// first, which the release command ignores (EI-Rebuild script_exec.cpp).
		if (Name == "RemoveUnitFromControl")
		{
			if (AEIPlayGameMode* Mode = N >= 1 ? S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
			{
				Mode->ReleaseFromControl(Unit(Arg(A, N >= 2 ? 1 : 0)));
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
				// Builtin 0xb8 rounds material and ticks, preserving the fractional level.
				W.set(ei::script::roundEven(Num(A, 0)), Num(A, 1), ei::script::roundEven(Num(A, 2)));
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
		if (Name == "CreateRunPoint" || Name == "CreateRunPoint1" || Name == "CreateRunway")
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
		if (Name == "ActivateTrap")
		{
			UEITrapSubsystem* Traps = UEITrapSubsystem::Get(&S);
			if (Traps && N >= 2 && Arg(A, 0).kind == Value::Obj)
			{
				Traps->SetActive(Arg(A, 0).obj, Num(A, 1) != 0.0f);
			}
			return Value();
		}
		// Ownerless casts (0xa8/0xa9) start at (x0,y0,0). LiA zone1
		// kills the villagers before casting campfire on their bodies.
		// CastFrom handles recipient selection for multi-target spells.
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
			else if (Spells && Tu)
			{
				Spells->CastFrom(Str(A, 0), From, Tu, Tu->GetActorLocation());
				++S.ScriptCastsFrom;
			}
			else if (Spells && !Tu && Name == "CastSpellUnit" && N >= 4 && Arg(A, 3).kind == Value::Obj)
			{
				// A script can inspect this object on later ticks, even after a load.
				if (const auto* O = S.Objects.Find(Arg(A, 3).obj))
				{
					Spells->CastFrom(Str(A, 0), From, nullptr, FVector(O->Pos.X * 100.0f, -O->Pos.Y * 100.0f, 0.0f), false, Arg(A, 3).obj);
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
		if (Name == "CreateFXSource" || Name == "CreateRandomizedFXSource" || Name == "DeleteFXSource")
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
			else if (N >= (Name == "CreateRandomizedFXSource" ? 10 : 7))
			{
				// A replayed command (a restore, a guest's presentation) carries the id it was given (AUD-78ae33b:
				// before, a replayed automatic loop took the next free id, so a later DeleteFXSource missed it).
				const bool bAllocate = Id < 0 && !S.bReplayingWorldFx;
				if (bAllocate && !ei::scriptworldfx::canAllocate(S.FxSoundAuto)) return Value();
				Id = bAllocate ? S.FxSoundAuto-- : Id;
				std::vector<Value> Numbered=A;Numbered[0]=Value::number(float(Id));
				S.TrackWorldFx(Name,Numbered,Id);
				// EI-Rebuild CreateFxSource resets the old object and sets idle.
				// RespawnFxSources skips idle entries. Retain the numbered record
				// for saves and replicas, but no live audio component.
				if (Name == "CreateRandomizedFXSource")
				{
					S.FxSounds.Remove(Id);
					UEIAudioSubsystem::DeleteScriptFxSource(&S, Id);
					return Value();
				}
				S.FxSounds.Add(Id, Str(A, 6));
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
				S.LightMoves.Remove(Id);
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
				const FVector Target(Num(A, 1) * 100.0, -Num(A, 2) * 100.0, Num(A, 3) * 100.0);
				S.LightMoves.Remove(Id);
				const auto* Resume = S.ResumeMotion;
				if (Resume) L->SetWorldLocation(FVector(Resume->x * 100., -Resume->y * 100., Resume->z * 100.));
				if (N >= 6)
					S.LightMoves.Add(Id, UEIScriptSubsystem::FLightMove{Target, Resume ? Resume->left : FMath::Max(0, MotionInt(Num(A, 4))), MotionInt(Num(A, 5)) != 0});
				else L->SetWorldLocation(Target);
			}
			else if (Name == "DeletePointLight")
			{
				if (L)
				{
					L->DestroyComponent();
				}
				S.LightMoves.Remove(Id);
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
			const int32 Type = N >= 6 ? AEIParticles::ScriptType(VM::text(Arg(A, 5))) : 0;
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
				S.RemoveOnArrival.Remove(Id);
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
		if (ei::scriptworldfx::particleInput(Name))
		{
			const int32 Id = FxId();
			const int32* Fx = S.ParticleSources.Find(Id);
			auto* P = AEIParticles::Find(&S);
			auto* Source = P && Fx ? P->DataEffect(*Fx) : nullptr;
			if (!Source || N < 2) return Value();
			const std::string Input = VM::text(A[1]);
			std::vector<Value> Facts{Value::number(float(Id)),Value::string(Input)};
			if (Name == "FireParticleEvent")
			{
				// The authority increments the count. Restores and snapshots carry that decided count.
				const int32 Total = Source->FireEvent(Input,S.bReplayingWorldFx && N>=3 ? int32(Num(A,2)) : 0);
				if (!Total) return Value();
				Facts.push_back(Value::number(float(Total)));
			}
			else
			{
				if (N < 3) return Value();
				const ei::Vec3 V{Num(A,2), N>=5 ? Num(A,3) : 0.f, N>=5 ? Num(A,4) : 0.f};
				if (!Source->SetInput(Input,V,N>=5)) return Value();
				Facts.push_back(Value::number(V.x));
				if (N>=5)
				{
					Facts.push_back(Value::number(V.y));
					Facts.push_back(Value::number(V.z));
				}
			}
			S.TrackWorldFx(Name,Facts,Id);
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
			if (Name == "DeleteParticleSource") S.RemoveOnArrival.Remove(Id);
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
				const auto* Resume = S.ResumeMotion;
				const ei::Vec3 At = Resume ? ei::Vec3{Resume->x, Resume->y, Resume->z} : ei::Vec3{};
				if (N > 4 && P->MoveEffect(*Fx, {Num(A, 1), Num(A, 2), Num(A, 3)},
					Resume ? Resume->left : MotionInt(Num(A, 4)), Resume ? &At : nullptr, Resume || N >= 6))
				{
					++S.ParticleMoves;
					if (N >= 6 && MotionInt(Num(A, 5))) S.RemoveOnArrival.Add(Id);
					else S.RemoveOnArrival.Remove(Id);
				}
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
				if (N > 1 && P->AttachEffect(*Fx, Unit(Arg(Args, 1))))
				{
					S.RemoveOnArrival.Remove(Id);
					++S.ParticleAttaches;
				}
			}
			return Value();
		}
		// ---- presentation: script lightning (ParticleFx.add_bolt until DeleteLightning)
		if (Name == "CreateLightning" || Name == "CreateLuaLightning" || Name == "DeleteLightning")
		{
			S.TrackWorldFx(Name,A,FxId());
			const int32 Id = FxId();
			AEILightning* L = (Name == "DeleteLightning" || N >= 8) ? AEILightning::Get(S.GetWorld()) : nullptr;
			if (L)
			{
				if (Name != "CreateLuaLightning")
				{
					for (auto It = S.Bolts.CreateKeyIterator(Id); It; ++It)
					{
						L->Remove(It.Value());
						++S.BoltsRemoved;
					}
					S.Bolts.Remove(Id);
				}
				if (Name != "DeleteLightning")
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
			return Value();  // EI-Rebuild WorldValue (0x12) consumes five bytes without a game action.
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
				// The separate gameover command opens the scripted defeat dialog.
				// Each optional text key has its own default (Interface3D::OnStringEvent).
				if (!Parts.IsEmpty() && Parts[0].Equals(TEXT("gameover"), ESearchCase::IgnoreCase))
				{
					if (auto* Mode = S.GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
						Mode->GameOver(Parts.IsValidIndex(1) ? Parts[1] : TEXT("game_over"),
							Parts.IsValidIndex(2) ? Parts[2] : TEXT("game_over_msg"), true);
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
		// Legacy story scripts use the campaign purse for seated players.
		if (Name == "GiveItem" || Name == "GiveQuestItem" || Name == "GiveMoney" || Name == "EraseQuestItem")
		{
			const int32 Player = int32(Num(A, 0));
			if (Name == "EraseQuestItem" ? Player == 0 : playerExists(Player))
				ChangeInventory(Name, Arg(A, 1));
			return Value();
		}
		if (Name == "GiveUnitQuestItem")
		{
			// The unit carries it: it is found when the unit is looted or robbed.
			if (AEIUnit* U = Unit(Arg(A, 0)))
			{
				const FString Item = UTF8_TO_TCHAR(QuestName(Arg(A, 1)).c_str());
				if (!UEIGameDataSubsystem::IsQuestItem(U, Item)) return Value();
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
				RemoveCarried(U, Arg(A, 1));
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
				++S.TargetResets;
				if (AI && AI->ScriptResetTarget(bLuaMode))
				{
					S.NoMotivation.Remove(U);
				}
				else if (bLuaMode)
				{
					// No record to apply. Preserve the active order and its queue.
					return Value();
				}
				else if (UEIScriptSubsystem::FOrder* Order = S.Orders.Find(U))
				{
					S.EndStoryFollow(U, *Order);
				}
				S.Orders.Remove(U);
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
	Mission.Reset();
	MissionSources.Reset();
	const AEIPlayGameMode* MissionMode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	const bool bLuaZone = Mob && MissionMode && QueueMission(MissionMode->LoadedMobName());
	if (!Mob || (!bLuaZone && Mob->scriptText.empty() && EIMods::Current().missions.empty()))
	{
		return true;
	}
	for (const ei::MobObject& O : Mob->objects)
	{
		if (O.kind != "UNIT" && O.nid != 0)
		{
			FObject& Obj = Objects.Add(int64(O.nid));
			Obj.Init(O);
		}
	}
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	const std::string Zone = Mode ? TCHAR_TO_UTF8(*Mode->CurrentZone) : "";
	const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	ei::script::Program Program = bLuaZone ? ei::script::Program{} : ei::script::Program::parse(Mob->scriptText, Zone, Data && Data->IsOpen() && Data->CampaignId() == TEXT("lost_in_astral"));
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
	if (const std::string* QuestText = InMap->SideQuestScript(QuestId); QuestText && !QueueMission(UTF8_TO_TCHAR(QuestId.c_str())) && !QuestText->empty())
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
		if (!QueueMission(UTF8_TO_TCHAR(File.c_str())) && !Text.empty())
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
	if (!MissionSources.IsEmpty()) Machine->globals.try_emplace("Heroes", Value::groupOf({}));
	bStarted = false;
	Clock = 0.0f;
	return true;
}

bool UEIScriptSubsystem::QueueMission(const FString& File)
{
	const FString Stem = FPaths::GetBaseFilename(File).ToLower();
	if (!EIMods::Current().missions.count(TCHAR_TO_UTF8(*Stem))) return false;
	MissionSources.Add(Stem);
	return true;
}

void UEIScriptSubsystem::FObject::Init(const ei::MobObject& Record)
{
	Pos = FVector(Record.position.x, Record.position.y, Record.position.z);
	Name = UTF8_TO_TCHAR(Record.name.c_str());
	// MapObjectManager::NewObject takes MapObjectType. GetObjectTypeID
	// returns the resulting engine ClassId, a different numbering.
	switch (Record.type)
	{
	case 0x35: ClassId = 0x52; break; // tree
	case 0x36: ClassId = 0x54; break; // building
	case 0x37: ClassId = 0x53; break; // stone
	case 0x38: ClassId = 0x56; break; // stuff
	case 0x3a: ClassId = 0x57; break; // torch
	case 0x3b: ClassId = 0x61; break; // magic trap
	case 0x3c: ClassId = 0x5d; break; // lever
	case 0x3010: ClassId = 0x55; break; // trap
	default: ClassId = -1; break;
	}
}

bool UEIScriptSubsystem::MissionCamera(ei::Vec3& Position, ei::Quat& Rotation) const
{
	if (!CameraTrack || !CameraTrack->playing()) return false;
	Position = CameraTrack->pos;
	Rotation = CameraTrack->rot;
	return true;
}

Value UEIScriptSubsystem::CallLuaWorld(const std::string& Name, const std::vector<Value>& Args)
{
	if (!Machine.IsValid()) return {};
	// EI-Rebuild add-ons query the current world, including units outside
	// the story party. Use the same absent-unit exclusion as object lookup.
	if ((Name == "UnitSee" || Name == "GroupSee") && Args.size() == 1)
	{
		// InsertSeen reads brain.memory.visible. A fresh sensory scan would
		// reveal a moved target before the next think, even to a neutral NPC.
		TArray<AEIUnit*> Visible;
		for (const AEIUnit* Watcher : Host->Group(Args[0]))
			if (auto* AI = Cast<AEIUnitAI>(Watcher->GetController()))
				AI->NoticedUnits(Visible, true);
		std::vector<int64_t> Ids;
		for (const AEIUnit* Seen : Visible)
			if (!Seen->bAbsent) Ids.push_back(Seen->ScriptId);
		return Value::groupOf(Ids);  // the Lua group sorts and deduplicates
	}
	if (Name == "GetPlayerUnits" && Args.size() == 1)
	{
		std::vector<int64_t> Ids;
		for (const auto& Pair : ById)
			if (const AEIUnit* U = Pair.Value.Get(); U && !U->bAbsent && U->Side == Args[0].num)
				Ids.push_back(Pair.Key);
		return Value::groupOf(Ids);
	}
	if ((Name == "NearestUnit" || Name == "UnitsNearPoint") && Args.size() == 4)
	{
		const auto* Nav = UEIGridNav::Get(this);
		const float Filter = Args[3].num;
		const int32 Mask = Filter >= -2147483648.f && Filter < 2147483648.f ? int32(Filter) : 0;
		ei::spells::MissionUnitSearch Search(Args[0].num,Args[1].num,Args[2].num,Mask);
		for (const auto& Pair : ById)
		{
			const AEIUnit* U = Pair.Value.Get();
			if (!U || U->bAbsent) continue;
			const FVector2D P = EIOf(U->LogicLocation());
			Search.add(Pair.Key,float(P.X),float(P.Y),U->IsAlive(),Nav ? Nav->SectorEntry(U) : 0);
		}
		return Name == "NearestUnit" ? Value::object(Search.nearest()) : Value::groupOf(Search.search.ids());
	}
	// script_addon_units.cpp DataField reads current stats, including
	// wounds and haste in rate. The base rate precedes those modifiers.
	if (Args.size()==1 && (Name=="GetStrength" || Name=="GetDexterity" || Name=="GetIntelligence" ||
		Name=="GetActions" || Name=="GetActionsBase" || Name=="GetEncumbrance" || Name=="GetMaxEncumbrance"))
	{
		const AEIUnit* U = Host->Unit(Args[0]);
		if (!U) return Value::number(0);
		const auto& Stats = U->Stats;
		if (Name=="GetStrength") return Value::number(Stats.Str);
		if (Name=="GetDexterity") return Value::number(Stats.Dex);
		if (Name=="GetIntelligence") return Value::number(Stats.Intel);
		if (Name=="GetActions") return Value::number(U->Actions());
		if (Name=="GetEncumbrance") return Value::number(Stats.Load);
		const bool bKeyed = ei::play::namedUnit(U->ScriptId,U->bPlayerUnit);
		if (Name=="GetActionsBase") return Value::number(ei::play::rateBase(bKeyed,Stats.Dex));
		// UnitStats::Recompute uses 1e6 for unkeyed units. Named map
		// characters lack a camp record and start with no lift perk.
		return Value::number(!bKeyed ? 1000000.f : Stats.MaxLoad>0 ? Stats.MaxLoad : Stats.Str*12.f);
	}
	// Player arguments truncate toward zero. A missing player may still be
	// significant to the caller (GiveExperience shares an unaddressed award).
	const auto PlayerSeat = [this](float Number)
	{
		const int32 Seat = Number > -1.f && Number < 2147483648.f ? int32(Number) : -1;
		return Host->playerExists(Seat) ? Seat : -1;
	};
	if (((Name == "GetMoney" || Name == "GetLootItemsCount") && Args.size() == 1) ||
		((Name == "HaveItem" || Name == "EraseQuestItem" || Name == "GiveItem" ||
		  Name == "GiveQuestItem" || Name == "GiveMoney") && Args.size() == 2))
		return Host->LuaInventory(Name, PlayerSeat(Args[0].num), Args.size() == 2 ? Args[1] : Value());
	if ((Name == "AddUnitUnderControl" || Name == "GodMode") && Args.size() == 2)
	{
		// The Lua operand is a truncated seat, never a durable owner id.
		const int32 Seat = PlayerSeat(Args[0].num);
		if (Seat < 0) return {};
		auto* Session = UEICoopSessionSubsystem::Get(this);
		const int64 Owner = Seat == 0 ? 0 : Session ? Session->OwnerOfSeat(Seat) : -1;
		if (Seat > 0 && Owner <= 0) return {};
		auto* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
		if (!Mode) return {};
		if (Name == "AddUnitUnderControl")
		{
			Mode->TakeUnderControl(Host->Unit(Args[1]), Owner);
		}
		else
		{
			// script_exec / 004b6760 case 0x97 stores the truncated low byte.
			const float On = Args[1].num;
			if (!(On >= -2147483648.f && On < 2147483648.f)) return {};
			const uint8 Byte = uint8(int32(On));
			if (!Owner) Mode->GodMode = Byte;
			else if (!Session->SetGuestGodMode(Owner, Byte)) return {};
			++GodModeCalls;
		}
		return {};
	}
	if ((Name == "AddLoot" || Name == "CopyLoot") && Args.size() == 3)
	{
		// The player is only an existence check. The named records belong
		// to the campaign and must not read an acting guest's private bag.
		if (PlayerSeat(Args[0].num) < 0) return {};
		if (auto* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
		{
			FEICoopPurseScope CampaignPurse(UEICoopSessionSubsystem::Get(this), 0);
			Mode->MovePartyLoot(UTF8_TO_TCHAR(Args[1].str.c_str()), UTF8_TO_TCHAR(Args[2].str.c_str()), Name == "CopyLoot", true);
		}
		return {};
	}
	if (Name == "RemoveParty" && Args.size() == 2)
	{
		if (PlayerSeat(Args[0].num) >= 0)
			if (auto* PartyMode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
				PartyMode->RemoveStoredParty(UTF8_TO_TCHAR(Args[1].str.c_str()));
		return {};
	}
	if (Name == "SendCurrentParty" && Args.size() == 1)
	{
		const int32 Seat = PlayerSeat(Args[0].num);
		auto* Session = UEICoopSessionSubsystem::Get(this);
		if (Seat < 0 || !Session || !Session->GameplayReady()) return {};
		if (auto* Lmp = UEILmpSubsystem::Get(this); Lmp && Lmp->Active())
		{
			// ResendParty -> OnParty -> ReturnLocalParty writes the deployed
			// character. Only the game chooses the file. A loop in Lua must
			// not issue an unbounded stream of writes or reliable messages.
			if (Host->PartySendTick != Ticks)
			{
				Host->PartySendTick = Ticks;
				Host->SentParties.Reset();
			}
			if (Host->SentParties.Contains(Seat)) return {};
			const int64 Owner = Session->OwnerOfSeat(Seat);
			auto* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
			if (!Mode || Owner < 0 || Host->LmpParty(Seat, true).IsEmpty()) return {};
			Host->SentParties.Add(Seat);
			// SendParty reads the local purse from the game state, even
			// if a guest's spell is the caller. Guest purses resolve by id.
			FEICoopPurseScope HostPurse(Session, 0);
			Lmp->SendParty(*Mode, Owner);
		}
		Session->SendCurrentParty(Seat);
		return {};
	}
	if (Name == "Loot" && Args.size() == 2)
	{
		const int32 Seat = PlayerSeat(Args[0].num);
		AEIUnit* Corpse = Host->Unit(Args[1]);
		if (Seat < 0 || !Corpse || Corpse->IsAlive()) return {};
		// Script loot has no approach order. Use the party leader to select the purse.
		const auto Members = Host->LmpParty(Seat);
		if (Seat > 0 && Members.IsEmpty()) return {};
		if (AEIPlayGameState* GS = Host->Purse())
			GS->TakeLoot(Members.IsEmpty() ? nullptr : Members[0], Corpse);
		return {};
	}
	if (Name == "Say")
	{
		if (auto* Session = UEICoopSessionSubsystem::Get(this))
		{
			std::string Line;
			for (const Value& Part : Args) Line += Part.str;
			Session->ScriptSay(UTF8_TO_TCHAR(Line.c_str()));
		}
		return {};
	}
	if (Name == "StartCameraSave" && Args.size() == 1)
	{
		if (!CameraFiles) CameraFiles = MakeShared<ei::camera::Recordings>();
		CameraFiles->open(Args[0].str);
		return {};
	}
	if (Name == "StopCameraSave")
	{
		if (!CameraFiles || !CameraFiles->recording()) return {};
		const std::string File = CameraFiles->close();
		// Opt-in developer export only. A fresh folder per take keeps earlier
		// recordings intact and never exposes the host filesystem to Lua.
		if (FParse::Param(FCommandLine::Get(), TEXT("EIExportMissionCameras")))
		{
			const auto* Bytes = CameraFiles->find(File);
			if (!Bytes || Bytes->empty()) return {};
			const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MissionCameras"), FGuid::NewGuid().ToString());
			const FString Path = FPaths::Combine(Folder, UTF8_TO_TCHAR(File.c_str()));
			if (!IFileManager::Get().MakeDirectory(*Folder, true) ||
				!FFileHelper::SaveArrayToFile(TArrayView64<const uint8>(Bytes->data(), int64(Bytes->size())), *Path,
					&IFileManager::Get(), FILEWRITE_NoReplaceExisting))
				UE_LOG(LogEIScript, Warning, TEXT("Could not export camera recording to %s"), *Path);
		}
		return {};
	}
	if (Name == "IsCameraPlaying")
		return Value::number(CameraTrack && CameraTrack->playing() ? 32.f : 0.f);
	if (Name == "PlayCamera" && Args.size() == 1)
	{
		// The original calls g_clientWorld directly. A server mission changes its
		// local camera only and never orders another network player's view.
		const std::string& File = Args[0].str;
		if (!ei::camera::pathName(File)) return {};
		if (const auto* Recording = CameraFiles ? CameraFiles->find(File) : nullptr)
		{
			if (!CameraTrack) CameraTrack = MakeShared<ei::camera::MissionPath>();
			CameraTrack->start(*Recording);
			return {};
		}
		auto* Data = UEIGameDataSubsystem::Get(this);
		if (!Data || !Data->IsOpen()) return {};
		const auto Path = Data->Game().findFile("camera/" + File);
		ei::archives::FileSource Source(ei::archives::fromUtf8(Path));
		ei::Bytes Bytes;
		if (!Source.ok() || Source.size() > ei::camera::MissionPath::MaxBytes ||
			!Source.read(0, size_t(Source.size()), Bytes)) return {};
		if (!CameraTrack) CameraTrack = MakeShared<ei::camera::MissionPath>();
		CameraTrack->start(Bytes);
		return {};
	}
	if (Name == "PauseGame" && Args.size() == 1)
	{
		// EI-Rebuild ignores scripted pause requests in network games, even
		// when players may use the shared clock. Zero means pause.
		UWorld* World = GetWorld();
		if (World && World->GetNetMode() == NM_Standalone && !EICoopSessionIdentity::MenuSession() && !EILmp::Active(this))
		{
			if (AEIPlayerController* PC = Cast<AEIPlayerController>(World->GetFirstPlayerController()))
			{
				// Request a state through the existing dial without changing speed.
				if (PC->IsPaused() != (Args[0].num == 0.f) && PC->SeatClockAllowed(0))
					PC->ApplyClockSector(0);
			}
		}
		return {};
	}
	if (Name == "IsFileExists" && Args.size() == 1)
		return Value::number(ei::modstore::hasModFile(EIMods::Current(), Args[0].str));
	if (Name == "ShowAllUnits" && Args.size() == 1)
	{
		// In Battle zones the original filters drawing when drawVisibleOnly is nonzero.
		const auto* Day = UEIDaylightSubsystem::Get(this);
		const bool bShow = Day && Day->Zone.type == "game" && !FMath::IsNearlyZero(Args[0].num);
		if (bShow != bShowAllUnits)
		{
			ei::scriptworldfx::Command View{bShow ? "CreateUnitViewOverride" : "DeleteUnitViewOverride", {Value::number(0)}, 0};
			if (WorldFx.track(View)) ReplayWorldFxCommand(View);
		}
		return {};
	}
	if (Name == "SetBackGroundColor" && Args.size() == 3)
	{
		// The original sets the local scene renderer directly.
		if (auto* Daylight = UEIDaylightSubsystem::Get(this))
			Daylight->SetBackgroundColor(Args[0].num, Args[1].num, Args[2].num);
		return {};
	}
	if (Name == "SetWind" && Args.size() == 4)
	{
		// WorldServer::ChangeWind clamps only strength. Keep the unnormalised
		// direction and the explicit zero-strength override in the zone journal.
		const float Strength = Args[3].num > 0.f ? FMath::Min(Args[3].num, 1.f) : 0.f;
		ei::scriptworldfx::Command Wind{"CreateWorldWind",
			{Value::number(0), Args[0], Args[1], Args[2], Value::number(Strength)}, 0};
		if (WorldFx.track(Wind)) ReplayWorldFxCommand(Wind);
		return {};
	}
	if (Name == "SetWeather" && Args.size() == 1)
	{
		// EI-Rebuild script_addon_commands.cpp: case-sensitive, unknown means clear.
		const int32 Kind = Args[0].str == "snow" ? 2 : Args[0].str == "rain" ? 1 : 0;
		if (AEIRainSnow* Rain = AEIRainSnow::Find(this))
			Rain->SetMissionWeather(Kind, Kind == 2 ? 40.f : 20.f, 10);
		return {};
	}
	if (Name == "PlayerExists" && Args.size() == 1)
		return Value::number(PlayerSeat(Args[0].num) >= 0);
	if ((Name == "IsPlayerInSafety" || Name == "IsPlayerInDanger") && Args.size() == 1)
	{
		const int32 Seat = PlayerSeat(Args[0].num);
		if (Seat < 0) return Value::number(0);
		// Lua addresses one party. The legacy story VM still queries its combined roster.
		const auto Members = Host->LmpParty(Seat);
		const bool Fighting = AEIUnitAI::InDangerAmong(GetWorld(), [&Members](const AEIUnit* U) { return Members.Contains(U); });
		if (Name == "IsPlayerInDanger") return Value::number(Fighting);
		if (Fighting) return Value::number(0);
		for (const AEIUnit* U : Members)
			if (Host->EnemyNear(*U)) return Value::number(0);
		return Value::number(1);
	}
	if ((Name == "GSSetPlayerVar" && Args.size() == 3) || (Name == "GSGetPlayerVar" && Args.size() == 2)
		|| (Name == "GSListPlayerVars" && Args.size() == 1))
	{
		const bool bGet = Name == "GSGetPlayerVar";
		const bool bList = Name == "GSListPlayerVars";
		const int32 Seat = PlayerSeat(Args[0].num);
		const Value Missing = bGet ? Value::number(0) : Value();
		if (Seat < 0 || (!bList && Args[1].str.empty())) return Missing;
		if (!EICoopSessionIdentity::MenuSession() && GetWorld()->GetNetMode() == NM_Standalone && !EILmp::Active(this))
		{
			// In solo play GSSetVar and GSSetPlayerVar use the same party table.
			if (!bList) return CallLuaWorld(bGet ? "GSGetVar" : "GSSetVar", Args);
			for (const auto& Pair : CampaignVars())
				if (Pair.second != 0)
					UE_LOG(LogEIScript, Display, TEXT("%s = %f"), UTF8_TO_TCHAR(Pair.first.c_str()), Pair.second);
			return {};
		}
		const auto Members = Host->LmpParty(Seat);
		if (Members.IsEmpty()) return Missing;
		auto& Table = Members[0]->LuaPartyVars;
		if (bList)
		{
			for (const auto& Pair : Table)
				UE_LOG(LogEIScript, Display, TEXT("%s = %f"), *Pair.Key, Pair.Value);
			return {};
		}
		const FString Key = UTF8_TO_TCHAR(Args[1].str.c_str());
		if (bGet) return Value::number(Table.FindRef(Key));
		if (Args[2].num == 0) Table.Remove(Key);
		else Table.Add(Key, Args[2].num);
		return {};
	}
	// GetPlayerOfUnit is the party's seat, distinct from faction and durable owner.
	if ((Name == "GetPlayerOfUnit" || Name == "IsPlayer") && Args.size() == 1)
	{
		const AEIUnit* U = Host->Unit(Args[0]);
		const int64 Owner = EICoopCommand::Commander(U);
		const auto* Session = UEICoopSessionSubsystem::Get(this);
		const int32 Seat = Owner <= 0 ? int32(Owner) : Session ? Session->SeatOfOwner(Owner) : -1;
		const bool bPresent = (Owner <= 0 || Seat > 0) && Seat >= 0 && Host->playerExists(Seat);
		if (Name == "IsPlayer") return Value::number(bPresent && U && U->ScriptId >= 1000000000);
		return Value::number(bPresent ? Seat : -1);
	}
	if ((Name == "GetPrototype" || Name == "GetRace") && Args.size() == 1)
	{
		// The prototype row owns the spelling of both names. Its model
		// is the race key, distinct from the race's figure template.
		const AEIUnit* U = Host->Unit(Args[0]);
		const auto* Db = Host->Db();
		const auto* Row = U && Db ? Db->find("monster_prototypes", TCHAR_TO_UTF8(*U->Prototype)) : nullptr;
		return Value::string(Row ? ei::Database::text(*Row, Name == "GetPrototype" ? "name" : "base_race") : "");
	}
	if (Name == "GetObjectTypeID" || Name == "GetObjectsOnMap")
	{
		constexpr int32 UnitClass = 0x50;
		if (Name == "GetObjectTypeID")
		{
			if (Args.empty() || !Args[0].obj) return Value::number(-1);
			if (Host->Unit(Args[0])) return Value::number(UnitClass);
			const auto* Object = Objects.Find(Args[0].obj);
			return Value::number(Object ? Object->ClassId : -1);
		}
		const bool bAll = Args.size() == 1 && Args[0].num == -1;
		TSet<int32> Wanted;
		for (const Value& Arg : Args)
			if (Arg.num > -1.f && Arg.num < 2147483648.f) Wanted.Add(int32(Arg.num));
		std::vector<int64_t> Ids;
		if (bAll || Wanted.Contains(UnitClass))
			for (const auto& Pair : ById)
				if (Host->Unit(Pair.Key)) Ids.push_back(Pair.Key);
		for (const auto& Pair : Objects)
			if ((bAll || Wanted.Contains(Pair.Value.ClassId)) && !Host->Unit(Pair.Key))
				Ids.push_back(Pair.Key);
		return Value::groupOf(Ids);
	}
	if ((Name == "GetSkill" || Name == "GetPerk") && Args.size() == 2)
	{
		const AEIUnit* U = Host->Unit(Args[0]);
		const auto* Db = Host->Db();
		if (!U || !Db) return Value::number(0);
		const FString Key = UTF8_TO_TCHAR(Args[1].str.c_str());
		// The pinned reader exposes the six named skills only, even after
		// a grant to one of the three additional byte slots.
		ei::training::ScriptProgress Progress;
		const auto Base = U->HasTraining() ? ei::play::Training{} :
			ei::training::scriptBase(*Db, TCHAR_TO_UTF8(*U->Prototype), Progress);
		if (Name == "GetSkill")
		{
			for (int32 I = 0; I < ei::play::SkillCount; ++I)
				if (Key.Equals(UTF8_TO_TCHAR(ei::play::SkillList[I]), ESearchCase::IgnoreCase))
					return Value::number(U->HasTraining() ? U->Skills[I] :
						U->CreatureSkills.IsValidIndex(I) ? U->CreatureSkills[I] : Base.skills[I]);
			return Value::number(0);
		}
		// UnitStats::LearnSkill indexes the database in triples. The script
		// names describe those groups, even when codes differ (hammer vs bludgeon).
		static const TCHAR* const Families[] = {
			TEXT("sword"), TEXT("axe"), TEXT("dagger"), TEXT("spear"), TEXT("hammer"), TEXT("bow"), TEXT("crossbow"),
			TEXT("fire"), TEXT("lightning"), TEXT("acid"), TEXT("illusion"), TEXT("divination"), TEXT("enchantments"),
			TEXT("healing"), TEXT("domination"), TEXT("infra"), TEXT("health"), TEXT("mana"), TEXT("vitality"),
			TEXT("spirit"), TEXT("quickness"), TEXT("lift"), TEXT("backstab"), TEXT("strength"), TEXT("dexterity"), TEXT("intelligence")
		};
		const auto& Rows = Db->table("perks");
		for (int32 I = 0; I < UE_ARRAY_COUNT(Families); ++I)
		{
			if (!Key.Equals(Families[I], ESearchCase::IgnoreCase)) continue;
			for (int32 Rank = 3; Rank >= 1; --Rank)
			{
				const size_t Index = 3 * I + Rank - 1;
				if (Index >= Rows.size()) continue;
				const FString Code = UTF8_TO_TCHAR(ei::Database::text(Rows[Index], "code").c_str());
				if (Code.IsEmpty()) continue;
				if (U->HasTraining() && U->TrainedPerks.Contains(Code)) return Value::number(Rank);
				for (const auto& Known : Base.perks)
					if (Code.Equals(UTF8_TO_TCHAR(Known.c_str()), ESearchCase::IgnoreCase)) return Value::number(Rank);
			}
			break;
		}
		return Value::number(0);
	}
	if (Name == "GetUnitExp" && (Args.size() == 1 || Args.size() == 2))
	{
		const AEIUnit* U = Host->Unit(Args[0]);
		if (!U) return Value::number(0);
		const FString Key = Args.size() == 1 ? TEXT("max") : UTF8_TO_TCHAR(Args[1].str.c_str());
		// EI-Rebuild's pendingExperience is the negative of outstanding debt.
		if (Key.Equals(TEXT("max"), ESearchCase::IgnoreCase)) return Value::number(U->TotalExperience);
		if (Key.Equals(TEXT("spent"), ESearchCase::IgnoreCase)) return Value::number(U->TotalExperience - U->Experience);
		if (Key.Equals(TEXT("penalty"), ESearchCase::IgnoreCase)) return Value::number(-U->ExperienceDebt);
		if (Key.Equals(TEXT("real"), ESearchCase::IgnoreCase)) return Value::number(U->TotalExperience - U->ExperienceDebt);
		return Value::number(0);
	}
	if (Name == "GetArmor" && Args.size() == 3)
	{
		const AEIUnit* U = Host->Unit(Args[0]);
		const float Slot = Args[1].num, Channel = Args[2].num;
		if (!U || !(Channel > -1 && Channel < 7) || !(Slot < 6)) return Value::number(0);
		// Truncate toward zero. Negative indices below -1 also request the packed block.
		const int32 Part = Slot <= -1 ? -1 : int32(Slot);
		return Value::number(EIUnitArmor(*U, Part, U->ScriptId >= 1000000000, EIDifficultyLevel())[int32(Channel)]);
	}
	if (Name == "AddUnitToServer" && Args.size() == 6)
	{
		auto* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
		const auto* Db = Host->Db();
		if (!Mode || !Map.IsValid() || !Db || !Db->find("monster_prototypes", Args[1].str)) return {};
		FEIUnitSpawn Record;
		Record.Nid = ei::script::nameId(Args[0].str);
		Record.Name = UTF8_TO_TCHAR(Args[2].str.c_str());
		Record.Prototype = UTF8_TO_TCHAR(Args[1].str.c_str());
		Record.Side = 0;
		const FVector Point(Args[3].num * 100., -Args[4].num * 100., Args[5].num * 100.);
		if (!Record.Nid || Point.ContainsNaN() || Point.GetAbsMax() > HALF_WORLD_MAX) return {};
		Record.Location = Record.Home = Point;
		AEIUnit* Previous = Host->Unit(Record.Nid);
		// Do not evict a roster member or a non-unit from a live campaign.
		if ((Previous && Previous->bPlayerUnit) || Objects.Contains(Record.Nid)) return {};
		AEIUnit* Created = Mode->SpawnScriptUnit(Record);
		if (!Created) return {};
		TSet<uint64> Retiring;
		if (Previous) Retiring.Add(Previous->GetUniqueID());
		if (!ApplyUnitIdentityPlan({{Created->GetUniqueID(), Record.Nid, 0, true, false}}, {}, Retiring))
		{
			Mode->RemoveUnit(Created);
			return {};
		}
		if (Previous)
		{
			Orders.Remove(Previous);
			Mode->RemoveUnit(Previous);
		}
		if (auto* Grid = UEIGridNav::Get(this))
		{
			FVector Spot;
			if (Grid->NearestWalkable(Created, Point, 5.f, Spot))
			{
				Spot.Z += Created->GetSimpleCollisionHalfHeight() + 2.f;
				Created->SetActorLocation(Spot, false, nullptr, ETeleportType::TeleportPhysics);
				Grid->SyncPlacedUnit(Created);
			}
		}
		return {};
	}
	if (Name == "GiveUnitArmor" && Args.size() == 3)
	{
		if (auto* U = Host->Unit(Args[0]))
			U->GiveScriptArmor(UTF8_TO_TCHAR(Args[1].str.c_str()), FMath::IsNearlyEqual(Args[2].num, 1.f));
		return {};
	}
	if (Name == "GiveUnitWeapon" && Args.size() == 3)
	{
		if (auto* U = Host->Unit(Args[0]))
			U->GiveScriptWeapon(UTF8_TO_TCHAR(Args[1].str.c_str()), FMath::IsNearlyEqual(Args[2].num, 1.f));
		return {};
	}
	if (Name == "GiveUnitSpell" && Args.size() == 2)
	{
		AEIUnit* U = Host->Unit(Args[0]);
		const ei::Database* Db = Host->Db();
		if (!U || !Db) return {};
		const auto Spell = ei::spells::parse(*Db, Args[1].str);
		if (!Spell.proto) return {};
		// Each successful CreateSpellNamed makes a new item, even for the same spell.
		auto& Slots = U->HasTraining() ? U->Spells : U->Stats.ProtoSpells;
		int32 Slot = Slots.IndexOfByPredicate([](const FString& S) { return S.IsEmpty(); });
		if (Slot == INDEX_NONE) Slot = Slots.Num();
		if (Slot >= 8) return {};
		if (Slot == Slots.Num()) Slots.AddDefaulted();
		Slots[Slot] = UTF8_TO_TCHAR(Spell.id.c_str());
		if (!U->HasTraining())
		{
			U->Stats.bHasSpells = true;
			U->SpawnRecord.bImportSpells = true;
			U->SpawnRecord.ImportSpells = Slots;
			if (auto* AI = Cast<AEIUnitAI>(U->GetController())) AI->ResetAiOptions();
		}
		U->RefreshLoad();
		return {};
	}
	if (Name == "GiveExp" && Args.size() == 2)
	{
		// ScriptArgs truncates the seat. A missing player uses the world-wide
		// award, an explicit one goes to that party through the usual XP rules.
		if (AEIPlayGameMode::AbsenceRunning(this) || Args[1].num == 0) return {};
		const int32 Seat = PlayerSeat(Args[0].num);
		if (Seat < 0)
		{
			GivePartyExperience(Args[1].num,"quest");
			return {};
		}
		int64 Owner = 0;
		if (Seat > 0)
		{
			const auto Members = Host->LmpParty(Seat);
			if (Members.IsEmpty()) return {};
			Owner = EICoopCommand::Commander(Members[0]);
			if (Owner <= 0) return {};
		}
		GivePartyExperience(Args[1].num,"side",Owner);
		return {};
	}
	if (Name == "GiveUnitExp" && Args.size() == 2)
	{
		// UnitServer::AddExperience grants directly, outside the party split.
		if (AEIUnit* U = Host->Unit(Args[0])) U->GainExperience(Args[1].num);
		return {};
	}
	if (Name == "GetBSZValue" && Args.size() == 2)
	{
		// Terrain surface without platform decks. The remake samples a liquid
		// level per metre, independent of the renderer's animated vertices.
		const float X = Args[0].num, Y = Args[1].num;
		const FVector2D Size = Map.IsValid() ? Map->SizeEI() : FVector2D::ZeroVector;
		if (!(X >= 0 && Y >= 0 && X < Size.X && Y < Size.Y))
			return Value::number(0);
		return Value::number(FMath::Max(Map->HeightAtEI(X, Y), Map->WaterLevelAtEI(X, Y)));
	}
	if (Name == "IsUnitInWater" && Args.size() == 1)
	{
		const auto* Nav = UEIGridNav::Get(this);
		const auto* Grid = Nav ? Nav->View() : nullptr;
		float X, Y;
		if (!Grid || (!Host->Unit(Args[0]) && !Objects.Contains(Args[0].obj)) ||
			!Host->position(Args[0].obj, X, Y) || !(X >= 0 && Y >= 0 && X < Grid->width() * ei::nav::CellMetres && Y < Grid->height() * ei::nav::CellMetres))
			return Value::number(0);
		const auto Cell = ei::nav::cellOf({X, Y});
		if (!Grid->in(Cell)) return Value::number(0);
		// AIMap::InWaterAt counts liquid kinds 2/3 with a nonzero depth.
		// The live grid clears that depth under an authored bridge deck.
		const int32 Index = Grid->indexOf(Cell);
		return Value::number(Grid->depth()[Index] > 0 && Grid->liquidType()[Index] != 255);
	}
	TGuardValue<bool> LuaMode(Host->bLuaMode, Name.rfind("UM", 0) == 0 ||
		Name == "Guard" || Name == "Sentry" || Name == "Idle" || Name == "ResetTarget");
	if ((Name == "UMPatrol" && Args.size() == 1) || (Name == "UMPatrolClear" && Args.size() == 1)
		|| (Name == "UMPatrolAddPoint" && Args.size() == 3) || (Name == "UMPatrolAddPointLook" && Args.size() == 4))
	{
		AEIUnit* U = Host->Unit(Args[0]);
		AEIUnitAI* AI = Host->ModeAI(U);
		if (!AI) return {};
		if (Name == "UMPatrol")
		{
			NoMotivation.Remove(U);
			if (FOrder* O = Orders.Find(U)) O->bStoryFollow = false;
			AI->ScriptCalm(2, U->GetActorLocation());
			return {};
		}
		if (AI->CalmModel() != 2) return {};
		if (Name == "UMPatrolClear")
		{
			// PatrolMode keeps current when replacing its points. The next
			// decision advances once and wraps if the new route is shorter.
			AI->Route.Reset();
		}
		else if (Name == "UMPatrolAddPoint")
		{
			// PatrolMode::AppendPoint uses the centre of the nearest half-cell.
			const auto Cell = [](float V) { return (FMath::RoundHalfToEven(2.f * V) + 0.5f) * 0.5f; };
			AI->Route.AddDefaulted_GetRef().Location = Host->Ground(Cell(Args[1].num), Cell(Args[2].num));
		}
		else
		{
			if (AI->Route.IsEmpty()) return {};
			AI->Route.Last().Glances.Add(FEIGlance::FromPatrol(Args[1].num, Args[2].num, Args[3].num));
		}
		AI->bScriptCalm = true;
		return {};
	}
	if (Name == "Rest" && Args.size() == 1)
	{
		// StopQueued replaces the pending order. Leave the unit free for its next command.
		if (AEIUnit* U = Host->Unit(Args[0]); U && U->IsAlive())
			FEIScriptHost::StopOrders(*this, U);
		return {};
	}
	if (Name == "MoveToObject" && Args.size() == 2)
	{
		// EI-Rebuild snapshots the target's XY when the walk is issued.
		float X, Y;
		if (Args[1].kind == Value::Obj && Args[1].obj && Host->position(Args[1].obj,X,Y))
			return CallLuaWorld("MoveToPoint",{Args[0],Value::number(X),Value::number(Y)});
		return {};
	}
	// EI-Rebuild appends even when the id exists. Decide the handle once,
	// sharing the particle allocator. Legacy CreateLightning still replaces.
	if ((Name == "CreateLightning" || Name == "DeleteLightning") && !Args.empty())
	{
		const float Requested = Args[0].num;
		if (!FMath::IsFinite(Requested) || Requested < -2147483648.f || Requested >= 2147483648.f) return {};
		int32 Id = int32(Requested);
		const bool bCreate = Name == "CreateLightning";
		if (bCreate && Requested < 0.f)
		{
			if (!ei::scriptworldfx::canAllocate(FxAuto)) return {};
			Id = FxAuto--;
		}
		auto Numbered = Args;
		Numbered[0] = Value::number(float(Id));
		ReplayWorldFxCommand({bCreate ? "CreateLuaLightning" : "DeleteLightning", std::move(Numbered), Id});
		return {};
	}
	// Give the original interpreter typed arguments, including objects and groups.
	// World commands, quest decisions and co-op events stay on the existing authority path.
	VM::Instance Frame;
	Frame.name = "WorldScript";
	ei::script::Node Call;
	Call.kind = ei::script::Node::Call;
	Call.text = Name;
	for (const Value& V : Args)
	{
		ei::script::Node Arg;
		Arg.kind = ei::script::Node::Var;
		Arg.text = "~arg" + std::to_string(Call.args.size());
		// Lua source handles round to even. Leave the legacy interpreter's
		// rounding intact for non-Lua missions.
		const bool bHandle = Call.args.empty() && (Name == "CreatePointLight" || Name == "MovePointLight" ||
			Name == "DeletePointLight" || Name == "CreateParticleSource" || Name == "MoveParticleSource" ||
			Name == "DeleteParticleSource" || Name == "SetParticleSourceSize" || Name == "AttachParticleSource" ||
			Name == "SetParticleInput" || Name == "FireParticleEvent" || Name == "CreateFXSource" ||
			Name == "CreateRandomizedFXSource" || Name == "DeleteFXSource");
		const bool bStep = (Call.args.size() == 4 || Call.args.size() == 5) &&
			(Name == "MovePointLight" || Name == "MoveParticleSource");
		// Network GS variables address the game server. Only the personal
		// player-variable calls above require a deployed seat in multiplayer.
		const bool bServerVar = Call.args.empty() &&
			(Name == "GSSetVar" || Name == "GSGetVar" || Name == "GSSetVarMax" || Name == "GSDelVar") &&
			(EICoopSessionIdentity::MenuSession() || GetWorld()->GetNetMode() != NM_Standalone || EILmp::Active(this));
		Frame.locals.emplace(Arg.text, bServerVar ? Value::number(0) :
			bHandle || bStep ? Value::number(float(MotionInt(V.num))) : V);
		Call.args.push_back(std::move(Arg));
	}
	return Machine->eval(Call, Frame);
}

void UEIScriptSubsystem::EnsureMission()
{
	if (Mission) return;
	Mission = MakeShared<ei::missionlua::Runtime>(
		[this](const std::string& Name, const std::vector<Value>& Args) -> Value
		{
			if (Name == "~heroes")
			{
				Machine->globals.try_emplace("Heroes", Value::groupOf({}));
				RefreshHeroes();
				return Machine->globals.at("Heroes");
			}
			if (Name == "~busy") return Value::number(!Args.empty() && Host->busy(Args.front().obj) ? 1.f : 0.f);
			return CallLuaWorld(Name, Args);
		},
		[](const std::string& Message) { UE_LOG(LogEIScript, Display, TEXT("Mission Lua: %s"), UTF8_TO_TCHAR(Message.c_str())); });
}

void UEIScriptSubsystem::TickMission()
{
	// An AddMob from a rule appends to the next tick, never re-enters Lua on the same thread.
	if (!MissionSources.IsEmpty())
	{
		EnsureMission();
		TArray<FString> Pending = MoveTemp(MissionSources);
		for (const FString& File : Pending)
		{
			const std::string Stem = TCHAR_TO_UTF8(*File);
			const auto& Sources = EIMods::Current().missions;
			const auto Found = Sources.find(Stem);
			if (Found == Sources.end() || !Mission->load("@Maps/" + Stem + ".lua", Found->second)) ++ParseErrors;
		}
	}
	if (Mission && !Mission->tick())
		EIMods::StopFormulas(this, TEXT("Mission Lua cannot continue or checkpoint this zone"));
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
		// Repair also changes the bag key. Mirror it in the deployed
		// snapshot and collected counts without counting the item twice.
		if (Mode->LuaPartyLoot.bValid)
		{
			FixBag(Mode->LuaPartyLoot.Bag);
			FixBag(Mode->LuaPartyLoot.Held);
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

bool UEIScriptSubsystem::AddMob(const FString& File, EEIMobLoad LoadMode)
{
	AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	ei::Mob Added;
	TArray<AEIUnit*> NewUnits;
	if (File.IsEmpty() || !Mode || !Mode->AddMob(File, Added, NewUnits, LoadMode))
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
			Obj.Init(O);
			++NewObjects;
		}
	}
	MobObjectsAdded += NewObjects;
	// _merge_script(text, basename, true) and _start_world(body, "m:<file>").
	int32 Scripts0 = Scripts;
	if (LoadMode != EEIMobLoad::ObjectsOnly && Machine.IsValid() && !QueueMission(File) && !Added.scriptText.empty())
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
		TickMission();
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
		TickMission();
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
	if (CameraFiles && CameraFiles->recording())
	{
		// Inverse of AEICameraPawn's mission view. EI looks along +Z with -Y up.
		auto* PC = GetWorld()->GetFirstPlayerController();
		if (PC && PC->PlayerCameraManager)
		{
			const FVector Eye = PC->PlayerCameraManager->GetCameraLocation() * 0.01;
			const FQuat View = PC->PlayerCameraManager->GetCameraRotation().Quaternion();
			const FVector F = View.GetForwardVector(), U = View.GetUpVector();
			const FQuat Q = FRotationMatrix::MakeFromZY(FVector(F.X, -F.Y, F.Z), FVector(-U.X, U.Y, -U.Z)).ToQuat();
			CameraFiles->append(DeltaTime / ei::play::LogicTick, {float(Eye.X), float(-Eye.Y), float(Eye.Z)},
				{float(Q.W), float(Q.X), float(Q.Y), float(Q.Z)});
		}
	}
	if (CameraTrack) CameraTrack->advance(DeltaTime / ei::play::LogicTick);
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
		if (Mission) Mission->event(Name, {Value::number(Player), Value::string(Text)});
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
		TickMission();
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
			Session->AwardNetworkExperience(*Mode, Amount, bShared, Owner, Source);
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
		U->AwardShare(ei::play::partyShareFor(Amount, Members.Num(), Option, U == Main), Amount, Members.Num(), Source);
	}
	EIMods::CompanionExperience(this, Source);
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
	if (!AI || !U.IsAlive()) return;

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
		const auto& Route = bTemporaryFollow ? Order->CalmRoute : AI->Route;
		if (Saved.Model == 2) Saved.PatrolRoute = Route;
		else Saved.bKeepAuthoredRoute = !Route.IsEmpty();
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
	if (!AI || !U->IsAlive() || (U->bPlayerUnit && bFreshParty)) return;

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
			if (Saved.Model == 2 && !Saved.PatrolRoute.IsEmpty())
			{
				AI->Route = Saved.PatrolRoute;
				AI->RestorePatrol(In);
			}
		}
		if (Saved.bMotivations)
		{
			AI->ScriptMotivations() = {Saved.bFight, Saved.bSuspicion, Saved.bCorpse, Saved.Fear, Saved.bRevenge, Saved.bPlayer};
		}
		if (Saved.bNoMotivation) NoMotivation.Add(U);
		else NoMotivation.Remove(U);
		return;
	}

	if (U->bPlayerUnit) return;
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
  }else if((Name=="CreateParticleSource"&&I==5)||(ei::scriptworldfx::particleInput(Name)&&I==1)) Numbered[I]=Value::string(VM::text(Args[I]));
  else if((Name=="CreateFXSource"&&I==6)||(Name=="CreateRandomizedFXSource"&&I==9)) Numbered[I]=Value::string(Args[I].kind==Value::Str?Args[I].str:std::string());
  else Numbered[I]=Value::number(VM::num(Args[I])); // actual native numeric-string interpretation
 }
 WorldFx.track({Name,std::move(Numbered),Id});
}
void UEIScriptSubsystem::ReplayWorldFxCommand(const ei::scriptworldfx::Command& Command)
{
 if (!Host.IsValid() || !ei::scriptworldfx::family(Command.name)) return;
 if (ei::scriptworldfx::family(Command.name)=='v')
 {
  bShowAllUnits = Command.name == "CreateUnitViewOverride";
  EIUnitView::RefreshFogDrawing(GetWorld());
  return;
 }
 if (ei::scriptworldfx::family(Command.name)=='w')
 {
  AEIParticles* Particles=AEIParticles::Find(this);
  if (Command.name=="DeleteWorldWind")
  {
   if (Particles) Particles->ClearScriptWind();
   if (Map.IsValid()) Map->SetWaveWind({0,0,1},Map->DefaultWaveForce);
  }
  else
  {
   const auto& A=Command.args;
   const ei::Vec3 Direction{A[1].num,A[2].num,A[3].num};
   if (Particles) Particles->SetWind(Direction,A[4].num);
   if (Map.IsValid()) Map->SetWaveWind(Direction,A[4].num);
  }
  return;
 }
 const TGuardValue<const ei::scriptworldfx::Command*> Progress(ResumeMotion, Command.left >= 0 ? &Command : nullptr);
 bool Known=true;Host->call(Command.name,Command.args,Known);
}
void UEIScriptSubsystem::EnsureReplicaHost()
{
	if (!Host.IsValid()) Host = MakeShared<FEIScriptHost>(*this);  // the builtins' presentation only: no VM runs
}

// Step before particles advance. The first tick after arrival consumes the
// removal, including when a checkpoint was made on the final movement tick.
void UEIScriptSubsystem::StepWorldFx(AEIParticles& Particles)
{
	if (LightMoves.IsEmpty() && RemoveOnArrival.IsEmpty()) return;
	TArray<int32> Expired;
	for (auto It = LightMoves.CreateIterator(); It; ++It)
	{
		auto& Move = It.Value();
		auto* Light = Lights.FindRef(It.Key()).Get();
		if (Light && Move.Left > 0)
		{
			const FVector Start = Light->GetComponentLocation();
			Light->SetWorldLocation(Start + (Move.Target - Start) / double(Move.Left));
			--Move.Left;
		}
		else
		{
			if (Move.bRemove) Expired.Add(It.Key());
			It.RemoveCurrent();
		}
	}
	// A replica retains the last received journal until the authority deletes
	// the command. Receiving the same snapshot must not recreate the effect.
	const TGuardValue<bool> Guard(bReplayingWorldFx, bReplicaWorldFx);
	for (int32 Id : Expired) ReplayWorldFxCommand({"DeletePointLight", {Value::number(float(Id))}, Id});
	Expired.Reset();
	for (int32 Id : RemoveOnArrival)
	{
		ei::Vec3 At;
		int32 Left;
		if (!Particles.EffectMotion(ParticleSources.FindRef(Id), At, Left, true) || Left <= 0) Expired.Add(Id);
	}
	for (int32 Id : Expired) ReplayWorldFxCommand({"DeleteParticleSource", {Value::number(float(Id))}, Id});
}

void UEIScriptSubsystem::ClearWorldFxRuntime()
{
 LightMoves.Reset();
 RemoveOnArrival.Reset();
 bReplicaWorldFx = false;
 if (AEIParticles* Particles=AEIParticles::Find(this))
  for (const auto& Source : ParticleSources) Particles->RemoveEffect(Source.Value);
 for (const auto& Source : WorldFx.sources())
  if (Source.family=='w' || Source.family=='v') ReplayWorldFxCommand(ei::scriptworldfx::deleteOf(Source));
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
	FEIScriptHost::StopOrders(*this, U);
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
