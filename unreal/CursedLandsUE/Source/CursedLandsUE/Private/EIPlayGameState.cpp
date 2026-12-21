#include "EIPlayGameState.h"

#include "EIPortraits.h"
#include "EIOptions.h"
#include "EIScriptSubsystem.h"

#include "EIArenaHooks.h"
#include "EIAudioSubsystem.h"
#include "EIBriefings.h"
#include "EICampaignViewController.h"
#include "EIFormats.h"
#include "EIFormats_progression.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EICoopGuest.h"
#include "EITextKeyed.h"
#include "EILmp.h"
#include "EILmpHits.h"
#include "EICoopSessionSubsystem.h"
#include "Engine/World.h"

AEIPlayGameState::AEIPlayGameState()
{
	PrimaryActorTick.bCanEverTick = true;  // the smile_faces fight checks (world time)
}

void AEIPlayGameState::Smile(const AEIUnit* Unit)
{
	// SmileFaces.unit: the host decides who smiles; every seat shows it with its own faces and option (PAR-b83b28f:
	// before, only the host's faces smiled).
	if (!Unit || !Unit->bPlayerUnit || !Unit->IsAlive()) return;
	++SmileUnits;
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->SmileAll(GetWorld(), Unit);
}

void AEIPlayGameState::SmileParty(int64 Player)
{
	// SmileFaces.party: the party of Player (-1 every player's) on every seat.
	++SmileParties;
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->SmileAll(GetWorld(), nullptr, Player);
}

void AEIPlayGameState::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	if (!Mode)
	{
		return;
	}
	for (SmileClock += DeltaSeconds; SmileClock >= ei::smiles::Check; SmileClock -= ei::smiles::Check)
	{
		// SmileFaces.battle_tick: the hostiles engaged with the party now.
		bool bEngaged = false;
		TArray<const AEIUnit*> Members;
		for (AEIUnit* O : Mode->Units)
		{
			if (!O || !O->IsAlive())
			{
				continue;
			}
			if (O->bPlayerUnit)
			{
				Members.Add(O);
			}
			const AEIUnitAI* AI = Cast<AEIUnitAI>(O->GetController());
			AEIUnit* T = AI ? AI->ActTarget() : nullptr;
			if (!T || !T->IsAlive() || !AI->IsHostile(T))
			{
				continue;
			}
			if (!O->bPlayerUnit && T->bPlayerUnit && !AI->IsFleeing())
			{
				SmileFightUnits.Add(O);
				bEngaged = true;
			}
			else if (O->bPlayerUnit && !T->bPlayerUnit)
			{
				SmileFightUnits.Add(T);
				bEngaged = true;
			}
		}
		if (!SmileFights.tick(bEngaged))
		{
			continue;
		}
		// SmileFaces._won: a foe died, was removed or flees, none other still near.
		++FightsEnded;
		std::vector<ei::smiles::FoeState> Foes;
		for (const TWeakObjectPtr<AEIUnit>& WeakFoe : SmileFightUnits)
		{
			const AEIUnit* Foe = WeakFoe.Get();
			const AEIUnitAI* AI = Foe && Foe->IsAlive() ? Cast<AEIUnitAI>(Foe->GetController()) : nullptr;
			ei::smiles::FoeState S;
			S.beaten = !AI || AI->IsFleeing();
			for (const AEIUnit* M : Members)
			{
				if (!S.beaten && AI->IsHostile(M) && FVector::DistSquared2D(M->GetActorLocation(), Foe->GetActorLocation()) <= FMath::Square(ei::smiles::Near * 100.0f))
				{
					S.nearParty = true;
					break;
				}
			}
			Foes.push_back(S);
		}
		SmileFightUnits.Reset();
		if (ei::smiles::won(Foes, !Members.IsEmpty()))
		{
			++FightsWon;
			SmileParty();
		}
	}
}

bool AEIPlayGameState::TakeLoot(AEIUnit* Looter, AEIUnit* Corpse)
{
	if (!Corpse || Corpse->IsAlive())
	{
		return false;
	}
	// Session.loot_player: even while a companion is lent, its finds belong to the party that hired it.
	const int64 Player = Looter ? EILmp::HumanPlayerOf(*Looter) : 0;
	if (!ei::lmp::bodyLootable(Corpse->LmpBodyOwner, Player)) return false;
	// Personal effects are no new find. Give the entire pack through Receive, including its gold,
	// so this pickup has the same receipt and smile as any other.
	FEICoopPurseScope Purse(UEICoopSessionSubsystem::Get(this), Player, Corpse->LmpBodyOwner < 0);
	const TArray<FString> Loot = ei::progression::lootGives(Corpse->bLooted) ? Corpse->Loot : TArray<FString>();
	if (Corpse->LmpBodyOwner >= 0)
		if (auto* Lmp = UEILmpSubsystem::Get(this)) ++Lmp->BodiesLooted;
	Corpse->Loot.Reset();
	Corpse->bLooted = true;
	++CorpsesLooted;
	int32 LootMoney = 0;
	const int32 LootItems = Receive(Loot, &LootMoney);
	ItemsLooted += LootItems;
	if (LootItems > 0 || LootMoney > 0)
	{
		Smile(Looter);  // remake option smile_faces
	}
	// The body is gone at once (RemoveObjectFromServer), with its controller;
	// scripts still find it dead and looted.
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->OnUnitRemoved(Corpse);
	}
	if (AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
	{
		Mode->RemoveUnit(Corpse);
	}
	else
	{
		if (AController* C = Corpse->GetController())
		{
			C->Destroy();
		}
		Corpse->Destroy();
	}
	return true;
}

bool AEIPlayGameState::RemoveBagItems(const FString& Id, int32 Quantity)
{
	int32* Count = Bag.Find(Id);
	if (!Count || Quantity <= 0)
	{
		return false;
	}
	const bool bHadItems = *Count > 0;
	// A later pickup of gear that left the bag is loose again.
	const auto* World = GetWorld();
	if (auto* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr; Mode && Mode->LuaPartyLoot.Name == Mode->CurrentParty)
		if (int32* Held = Mode->LuaPartyLoot.Held.Find(Id))
			*Held = FMath::Min(*Held, *Count <= Quantity ? 0 : *Count - Quantity);
	if (*Count <= Quantity)
	{
		Bag.Remove(FString(Id));  // Id may refer to the key in the bag.
	}
	else
	{
		*Count -= Quantity;
	}
	return bHadItems;
}

int32 AEIPlayGameState::Receive(const TArray<FString>& Specs, int32* OutMoney)
{
	// Items.log_stacks: one line per item id with its whole count, in first-seen order.
	TArray<FString> Order;
	TMap<FString, int32> Counts;
	int32 Got = 0, Items = 0;
	for (const FString& Spec : Specs)
	{
		const ei::play::Stack St = ei::play::parseStack(TCHAR_TO_UTF8(*Spec));
		// CampaignState.add_item: a native "rune.<code>" find is the rune piece (AUD-e8c6166). Both seats take finds here.
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const FString Id = Data ? Data->CanonicalItem(UTF8_TO_TCHAR(St.id.c_str())) : FString(UTF8_TO_TCHAR(St.id.c_str()));
		if (Id == TEXT("money"))
		{
			Got += St.count;
			continue;
		}
		// CampaignState.add_item: quest items stay on the campaign's one list.
		if (auto* QuestSession = UEICoopSessionSubsystem::Get(this); !QuestSession || !QuestSession->TakeQuestItemToCampaign(Id, St.count))
		{
			Bag.FindOrAdd(Id) += St.count;
		}
		Items += St.count;
		if (!Counts.Contains(Id))
		{
			Order.Add(Id);
		}
		Counts.FindOrAdd(Id) += St.count;
	}
	Money += Got;
	TArray<int32> Numbers;
	for (const FString& Id : Order)
	{
		Numbers.Add(Counts[Id]);
	}
	// The purse owns the receipt. Each seat formats the same stacks for its own field log (CL-218, GH-363).
	FEICoopGuestEvent Receipt;
	Receipt.Kind = EEICoopGuestEvent::Received;
	Receipt.Names = MoveTemp(Order);
	Receipt.Numbers = MoveTemp(Numbers);
	Receipt.Number = Got;
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->RouteGuestReceived(Receipt);
	if (!Receipt.Names.IsEmpty() || Receipt.Number > 0)
	{
		UGameInstance* Instance = GetGameInstance();
		if (auto* Seat = Instance ? Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(GetWorld())) : nullptr)
		{
			Seat->FieldSeatPickedUp(Receipt.Names, Receipt.Numbers, Receipt.Number);
		}
	}
	if (OutMoney)
	{
		*OutMoney = Got;
	}
	return Items;
}

void AEIPlayGameState::TakeTheft(AEIUnit* Thief, AEIUnit* Target)
{
	if (!Thief || !Target || !Target->IsAlive())
	{
		return;
	}
	++TheftsTried;
	FEICoopPurseScope Purse(UEICoopSessionSubsystem::Get(this), EILmp::HumanPlayerOf(*Thief), true);  // Session.steal: with_purse, a find
	if (!ei::play::stealWorks(Thief->ScienceValue(), Target->ScienceValue()))
	{
		// No roll, no line on screen: the target's side turns on the thief's.
		++TheftsFailed;
		// Session.steal: the mark only; the target answers when its AI next looks.
		if (ei::progression::theftHates(Target->Side, Thief->Side, Target->RelationToSide(Thief->Side)))
		{
			if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
			{
				Net->Hate(Target, Thief->Side, true);
			}
		}
		return;
	}
	if (Target->bPlayerUnit)
	{
		return;  // a unit of a player gives nothing
	}
	std::vector<std::string> Pockets;
	for (const FString& P : Target->Pockets())
	{
		Pockets.push_back(TCHAR_TO_UTF8(*P));
	}
	std::vector<std::string> Quest, Belt;
	for (const FString& Q : Target->QuestItems)
	{
		Quest.push_back(TCHAR_TO_UTF8(*Q));
	}
	for (const FString& Q : Target->QuickItems)
	{
		Belt.push_back(TCHAR_TO_UTF8(*Q));
	}
	// ACC-3503977: one item per theft, a belt item drawn from the shared stream as game.exe's 0x531400.
	const ei::play::Theft T = ei::play::stealFrom(Pockets, Quest, Belt, Target->bLooted,
		[Target](int32 N) { return EIArenaHooks::RandomRange(Target, 0, N - 1); });
	TArray<FString> Left, Taken;
	for (const std::string& P : Pockets)
	{
		Left.Add(UTF8_TO_TCHAR(P.c_str()));
	}
	for (const std::string& P : T.taken)
	{
		Taken.Add(UTF8_TO_TCHAR(P.c_str()));
	}
	Target->SetPockets(Left);
	Target->bLooted |= T.emptied;
	// The full take empties the belt too: the original's collector clears the quick slots the pocket copy was rolled
	// from, so the robbed unit (hired later, say) does not keep the thief's potion (Port audit AUD-c071c0d).
	if (T.emptied)
	{
		Target->QuickItems.Reset();
	}
	else
	{
		for (const FString& Item : Taken) Target->QuickItems.RemoveSingle(Item);
	}
	int32 Got = 0;
	const int32 Items = Receive(Taken, &Got);
	if (Items == 0 && Got <= 0)
	{
		++TheftsEmpty;
		UEIAudioSubsystem::Ack(Thief, ei::acks::STEAL_EMPTY);  // StealEmp
		return;
	}
	++TheftsWorked;
	ItemsStolen += Items;
	MoneyStolen += Got;
	Smile(Thief);  // remake option smile_faces: a successful theft
}

void AEIPlayGameState::RechargeBag(float DeltaSeconds)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	int32 Steps = 0;
	for (BagClock += DeltaSeconds; BagClock >= 0.055f; BagClock -= 0.055f)
	{
		const int32 Moved = RechargeItems(*Data->Game().db, Bag);
		BagRecharges += Moved;
		// A recharge renames the live item. Its collected count must follow
		// that change without altering the pre-deployment party record.
		if (Moved)
		{
			auto* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
			if (Mode && Mode->LuaPartyLoot.bValid && Mode->LuaPartyLoot.Name == Mode->CurrentParty)
				RechargeItems(*Data->Game().db, Mode->LuaPartyLoot.Held);
		}
		++Steps;
	}
	// Session._recharge_items: every present player's own bag at the same rate (AUD-6b2e8c1).
	if (UEICoopSessionSubsystem* Session = Steps ? UEICoopSessionSubsystem::Get(this) : nullptr)
	{
		Session->RechargeGuestBags(Steps);
	}
}

int32 AEIPlayGameState::RechargeItems(const ei::Database& Db, TMap<FString, int32>& InBag)
{
	TArray<TPair<FString, int32>> Moved;
	for (auto It = InBag.CreateIterator(); It; ++It)
	{
		if (!It.Key().Contains(TEXT("~")))
		{
			continue;
		}
		const FString Next = UTF8_TO_TCHAR(ei::shops::recharge(Db, TCHAR_TO_UTF8(*It.Key())).c_str());
		if (Next != It.Key())
		{
			Moved.Emplace(Next, It.Value());
			It.RemoveCurrent();
		}
	}
	for (const TPair<FString, int32>& M : Moved)
	{
		InBag.FindOrAdd(M.Key) += M.Value;
	}
	return Moved.Num();
}

void AEIPlayGameState::AddMessage(const FString& Text, const FLinearColor& Color)
{
	// A host warning or the result of a player's order stays with its original recipients.
	// Only explicit campaign entries (speech, journal notes and finds) travel to a joining seat.
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->RouteGuestMessage(Text, Color);
	AddSeatMessage(Text, Color);
}

void AEIPlayGameState::AddOwnerMessage(const FString& Text, const FLinearColor& Color)
{
	if (auto* Session = UEICoopSessionSubsystem::Get(this); Session && Session->RouteGuestMessage(Text, Color))
	{
		return;
	}
	AddSeatMessage(Text, Color);
}

void AEIPlayGameState::AddSeatMessage(const FString& Line, const FLinearColor& Color, const FEIFieldSource& Source)
{
	const FString Text = EIText::Shown(Line);
	// GameHUD.log_msg: a running conversation shows the line too, in white.
	if (UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(this))
	{
		Briefings->Note(Text);
	}
	AddFieldMessage(Text, Color, Source);
}

FString AEIPlayGameState::ShowSaid(const UObject* Context, const FString& Speaker, const FString& Said)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	const FString Text = !Said.IsEmpty() && Data ? Data->TextLine(TEXT("say ") + Said) : FString();
	UWorld* World = Context ? Context->GetWorld() : nullptr;
	AEIPlayGameState* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
	if (Text.IsEmpty() || !GS) return FString();
	const FString Line = Speaker + TEXT(":\n") + Text;
	GS->AddSeatMessage(Line, EIFieldLogColor(), EEIFieldLine::Campaign);
	return Line;
}

void AEIPlayGameState::AddFieldMessage(const FString& Text, const FLinearColor& Color, const FEIFieldSource& Source)
{
	Messages.Add({Text, GetWorld()->GetRealTimeSeconds(), Color, Source});
	++MessagesAdded;
	if (Messages.Num() > MaxMessages)
	{
		Messages.RemoveAt(0, Messages.Num() - MaxMessages);
	}
}

void AEIPlayGameState::AddTrophy(const FString& Id, int32 Count)
{
	if (Id.IsEmpty() || Count <= 0)
	{
		return;
	}
	const int32 At = TrophyIds.IndexOfByKey(Id);
	if (At == INDEX_NONE)
	{
		TrophyIds.Add(Id);
		TrophyCounts.Add(Count);
	}
	else
	{
		TrophyCounts[At] += Count;
	}
	++TrophyRevision;
}

void AEIPlayGameState::RestoreLog(const UEISaveGame& Save)
{
	TArray<FEIMessage> Lines;
	for (int32 I = 0; I < Save.LogLines.Num(); ++I)
	{
		FEIMessage& Line = Lines.AddDefaulted_GetRef();
		Line.Text = Save.LogLines[I];
		if (Save.LogColors.IsValidIndex(I)) Line.Color = Save.LogColors[I];
		// Earlier saves have only rendered text. Never guess which of those lines were personal.
		if (Save.LogSources.IsValidIndex(I)) Line.Source = Save.LogSources[I];
	}
	RestoreLog(Lines, Save.TrophyIds, Save.TrophyCounts);
}

void AEIPlayGameState::RestoreLog(const TArray<FEIMessage>& Lines, const TArray<FString>& Ids, const TArray<int32>& Counts)
{
	Messages.Reset();
	for (const FEIMessage& Line : Lines)
	{
		// Replay silently. The trophies below already include these receipts, even ones scrolled out of history.
		const FString Local = Line.Source.Kind == EEIFieldLine::Pickup
			? AEICampaignViewController::FieldPickupText(this, Line.Source) : FString();
		AddFieldMessage(Local.IsEmpty() ? Line.Text : Local, Line.Color, Line.Source);
	}
	TrophyIds.Reset();
	TrophyCounts.Reset();
	for (int32 I = 0; I < Ids.Num() && I < Counts.Num(); ++I)
	{
		AddTrophy(Ids[I], Counts[I]);
	}
	++TrophyRevision;
}

FString AEIPlayGameState::MoneyText() const
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const FString Fmt = Data ? Data->TextLine(TEXT("string format_money")) : FString();
	return Fmt.Contains(TEXT("%d")) ? Fmt.Replace(TEXT("%d"), *FString::FromInt(Money)) : FString::FromInt(Money);
}
