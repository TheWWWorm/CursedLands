#include "EIPlayerSwap.h"

#include "EIBriefings.h"
#include "EICamp.h"
#include "EICoopFrontend.h"
#include "EILmp.h"
#include "EICoopGuest.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "EITravelMap.h"
#include "EIUnit.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "CoreGlobals.h"

namespace
{
UEICoopSessionSubsystem* HostSession(const UObject* Context)
{
	if (!Context || EICoopGuest::IsGuest(Context)) return nullptr;
	const auto* Fe = UEICoopFrontend::Get(Context);
	if (!Fe || !Fe->IsHosting()) return nullptr;
	auto* S = UEICoopSessionSubsystem::Get(Context);
	return S && S->GameplayReady() ? S : nullptr;
}
std::string SwapNarrow(const FString& S) {return TCHAR_TO_UTF8(*S);}
FString SwapWide(const std::string& S) {return UTF8_TO_TCHAR(S.c_str());}

ei::swap::PurseId SwapPurseIdentity(const FEICoopSessionAuthority& A, int64 Key, const FString& CampaignParty)
{
	if (Key >= 0)
		if (const auto* Guest = A.Guests.Find(Key)) return {Key, SwapNarrow(Guest->RoleParty)};
	return {-1, SwapNarrow(CampaignParty)};
}
}

namespace EIPlayerSwap
{
bool Hosting(const UObject* Context) {return HostSession(Context) != nullptr;}
bool Session(const UObject* Context) {return Hosting(Context) || EICoopGuest::IsGuest(Context);}
int64 Me(const UObject* Context)
{
	if (const auto* PC = EICoopGuest::Guest(Context)) return PC->GuestOwnerId;
	return 0;
}
const ei::swap::Table* Offers(const UObject* Context)
{
	if (const auto* PC = EICoopGuest::Guest(Context)) return &PC->GuestSwap;
	if (const auto* S = HostSession(Context)) return S->HostSwapOffers();
	return nullptr;
}
static const TMap<int64, int64>* Keys(const UObject* Context)
{
	if (const auto* PC = EICoopGuest::Guest(Context)) return &PC->GuestSwapKeys;
	if (const auto* S = HostSession(Context)) return &S->SwapKeys;
	return nullptr;
}
bool SeparateBags(const UObject* Context, int64 A, int64 B)
{
	if (A == B) return false;
	const auto* K = Keys(Context);
	// LMP: every player keeps its own purse.
	if (!K) return false;
	const int64* KA = K->Find(A);
	const int64* KB = K->Find(B);
	return KA && KB && *KA != *KB;
}
bool PlaceOk(const UObject* Context)
{
	// PlayerSwap.place_ok -> Session.camp_available on every peer: the one camp rule (ONE-swap).
	if (!EICoopGuest::Guest(Context) && !HostSession(Context)) return false;
	const auto* Camp = UEICampSubsystem::Get(Context);
	return Camp && Camp->CampAvailable();
}
ei::netstatus::State StateOf(const UObject* Context, int64 Owner)
{
	const TMap<int64, uint8>* States = nullptr;
	if (const auto* PC = EICoopGuest::Guest(Context)) States = &PC->GuestStates;
	else if (const auto* S = HostSession(Context)) States = &S->PlayerStates;
	const uint8* V = States ? States->Find(Owner) : nullptr;
	return V ? ei::netstatus::State(*V) : ei::netstatus::State::Connect;
}
int32 PingOf(const UObject* Context, int64 Owner)
{
	if (const auto* PC = EICoopGuest::Guest(Context)) {const int32* P = PC->GuestPings.Find(Owner);return P ? *P : -1;}
	const auto* S = HostSession(Context);
	// The host's shown ping is the guests' (ei::netstatus::shownPing: -1 while connecting or unknown, capped), CL-375.
	return S && Owner != 0 ? ei::netstatus::shownPing(StateOf(Context, Owner), S->PeerPing(Owner)) : -1;
}
bool CanSwapWith(const UObject* Context, int64 Owner)
{
	const int64 MeNow = Me(Context);
	return Owner != MeNow && PlaceOk(Context) && StateOf(Context, Owner) != ei::netstatus::State::Connect && SeparateBags(Context, MeNow, Owner);
}
bool ShowsFace(const UObject* Context, int64 Owner)
{
	return Owner != Me(Context) && PlaceOk(Context) && StateOf(Context, Owner) != ei::netstatus::State::Connect;
}
TArray<FString> PackItems(const TArray<FString>& Items)
{
	std::vector<std::string> Copies;
	for (const FString& It : Items) Copies.push_back(SwapNarrow(It));
	TArray<FString> Out;
	for (const std::string& S : ei::swap::packPile(Copies)) Out.Add(SwapWide(S));
	return Out;
}
bool UnpackItems(const TArray<FString>& Stacks, TArray<FString>& Items)
{
	std::vector<std::string> In, Copies;
	for (const FString& S : Stacks) In.push_back(SwapNarrow(S));
	Items.Reset();
	if (!ei::swap::unpackPile(In, Copies)) return false;
	for (const std::string& It : Copies) Items.Add(SwapWide(It));
	return true;
}
void Send(const UObject* Context, int32 Sub, int64 Arg, const TArray<FString>& Items, int64 Money)
{
	if (auto* S = HostSession(Context))
	{
		S->SwapCommand(0, Sub, Arg, Items, Money);
		return;
	}
	if (auto* PC = EICoopGuest::Guest(Context))
	{
		FEICoopGuestOrder O;
		O.Kind = uint8(ei::coopguest::Order::Swap);
		O.Number = Sub;
		O.Entity = Arg;
		O.List1 = PackItems(Items);  // AUD-b558b52: stacks, unpacked by the host's GuestOrder
		O.A = FString::Printf(TEXT("%lld"), Money);
		PC->SendGuestOrder(O);
	}
}
void SetTrading(const UObject* Context, bool bOn)
{
	if (auto* S = HostSession(Context))
	{
		S->SetTrading(0, bOn);
		return;
	}
	if (auto* PC = EICoopGuest::Guest(Context))
	{
		if (PC->bGuestTradingSent == bOn) return;
		PC->bGuestTradingSent = bOn;
		FEICoopGuestOrder O;
		O.Kind = uint8(ei::coopguest::Order::Trading);
		O.bFlag = bOn;
		PC->SendGuestOrder(O);
	}
}
TArray<FPlayer> Players(const UObject* Context)
{
	TArray<FPlayer> Out;
	const auto* Fe = UEICoopFrontend::Get(Context);
	if (!Fe || !Session(Context)) return Out;
	const TMap<int64, int64>* Heroes = nullptr;
	if (const auto* PC = EICoopGuest::Guest(Context)) Heroes = &PC->GuestHeroEntities;
	else if (const auto* S = HostSession(Context)) Heroes = &S->HeroEntities;
	const int64 MeNow = Me(Context);
	for (const FEICoopPlayerLine& L : Fe->Players())
	{
		FPlayer P;
		P.Owner = L.Owner;
		P.Name = L.Name;
		P.State = StateOf(Context, L.Owner);
		const int64* E = Heroes ? Heroes->Find(L.Owner) : nullptr;
		P.Entity = E ? *E : 0;
		Out.Add(P);
	}
	// BaseStrip.players: this computer's first, then by player slot.
	Out.StableSort([MeNow](const FPlayer& A, const FPlayer& B)
	{
		if (A.Owner == MeNow || B.Owner == MeNow) return A.Owner == MeNow && B.Owner != MeNow;
		return A.Owner < B.Owner;
	});
	return Out;
}
FString LmpText(const UObject* Context, const FString& Key, const FString& Arg, const TCHAR* Fallback)
{
	FString T;
	if (auto* Data = UEIGameDataSubsystem::Get(Context); Data && Data->IsOpen() && !Key.IsEmpty())
	{
		T = UTF8_TO_TCHAR(Data->Game().text("string " + SwapNarrow(Key)).c_str());
		T.ReplaceInline(TEXT("\r"), TEXT(""));
		T.TrimStartAndEndInline();
	}
	if (T.IsEmpty() || T == Key) T = EIText::T(Fallback);
	return T.Contains(TEXT("%s")) ? T.Replace(TEXT("%s"), *Arg) : T;
}
FString StateText(const UObject* Context, ei::netstatus::State State)
{
	return LmpText(Context, UTF8_TO_TCHAR(ei::netstatus::key(State)), FString(), UTF8_TO_TCHAR(ei::netstatus::fallback(State)));
}
void WriteSwap(const ei::swap::Table& Offers, int64 To, FEICoopGuestEvent& Out)
{
	Out.Kind = EEICoopGuestEvent::Swap;
	Out.Entity = To;
	for (const auto& [Who, O] : Offers)
	{
		Out.Names.Add(FString::Printf(TEXT("%lld,%lld,%d,%d,%d,%d,%d"), Who, O.to, O.money, O.agreed ? 1 : 0, O.rev, O.ack, O.paired ? 1 : 0));
		TArray<FString> Items;
		for (const std::string& It : ei::swap::packPile(O.items)) Items.Add(SwapWide(It));
		Out.Values.Add(FString::Join(Items, TEXT("\n")));  // AUD-b558b52: the offer's stacks
	}
}
void WriteStates(const TMap<int64, int64>& Keys, const TMap<int64, uint8>& States, const TMap<int64, int64>& Heroes, const TMap<int64, int32>& Pings, int64 To, FEICoopGuestEvent& Out)
{
	Out.Kind = EEICoopGuestEvent::States;
	Out.Entity = To;
	for (const auto& Pair : Keys)
	{
		const uint8* St = States.Find(Pair.Key);
		const int64* H = Heroes.Find(Pair.Key);
		const int32* P = Pings.Find(Pair.Key);
		// NetStatus sends the status and the round trip together.
		const int32 Shown = ei::netstatus::shownPing(ei::netstatus::State(St ? *St : 0), P ? *P : -1);
		Out.Names2.Add(FString::Printf(TEXT("%lld,%lld,%d,%lld,%d"), Pair.Key, Pair.Value, St ? int32(*St) : 0, H ? *H : 0, Shown));
	}
}
void ReadEvent(AEICoopSessionPlayerController& PC, const FEICoopGuestEvent& Event)
{
	PC.GuestOwnerId = Event.Entity;
	if (Event.Kind == EEICoopGuestEvent::Swap)
	{
		ei::swap::Table T;
		for (int32 I = 0; I < Event.Names.Num(); ++I)
		{
			TArray<FString> F;
			Event.Names[I].ParseIntoArray(F, TEXT(","), false);
			if (F.Num() != 7) continue;
			ei::swap::Offer O;
			O.to = FCString::Atoi64(*F[1]);
			O.money = FCString::Atoi(*F[2]);
			O.agreed = F[3] == TEXT("1");
			O.rev = FCString::Atoi(*F[4]);
			O.ack = FCString::Atoi(*F[5]);
			O.paired = F[6] == TEXT("1");
			TArray<FString> Stacks, Items;
			if (Event.Values.IsValidIndex(I)) Event.Values[I].ParseIntoArray(Stacks, TEXT("\n"), true);
			if (!UnpackItems(Stacks, Items)) continue;
			for (const FString& It : Items) O.items.push_back(SwapNarrow(It));
			T[FCString::Atoi64(*F[0])] = O;
		}
		PC.GuestSwap = MoveTemp(T);
		return;
	}
	PC.GuestSwapKeys.Reset();
	PC.GuestStates.Reset();
	PC.GuestHeroEntities.Reset();
	PC.GuestPings.Reset();
	for (const FString& Row : Event.Names2)
	{
		TArray<FString> F;
		Row.ParseIntoArray(F, TEXT(","), false);
		if (F.Num() != 5) continue;
		const int64 Owner = FCString::Atoi64(*F[0]);
		PC.GuestSwapKeys.Add(Owner, FCString::Atoi64(*F[1]));
		PC.GuestStates.Add(Owner, uint8(FMath::Clamp(FCString::Atoi(*F[2]), 0, 4)));
		PC.GuestHeroEntities.Add(Owner, FCString::Atoi64(*F[3]));
		PC.GuestPings.Add(Owner, FMath::Clamp(FCString::Atoi(*F[4]), -1, 9999));
	}
}
}  // namespace EIPlayerSwap

// ------------------------------------------------------------------ the host

namespace
{
// The purses as PlayerSwap sees them: a player's purse key (-1 the campaign's),
// its bag and money wherever they stand (the game state holds the active one).
struct FSwapPurses
{
	UEICoopSessionSubsystem& S;
	FEICoopSessionAuthority& A;
	AEIPlayGameMode* Mode;
	AEIPlayGameState* GS;
	TFunction<int64(int64)> KeyOf;
	TFunction<bool(int64)> Present;
	std::map<ei::swap::PurseId, ei::swap::Bag> Bags;

	ei::swap::PurseId Identity(int64 Who) const
	{
		return SwapPurseIdentity(A, KeyOf(Who), Mode ? Mode->CurrentParty : FString());
	}

	TMap<FString, int32>* Source(const ei::swap::PurseId& Id, int32*& Money)
	{
		Money = nullptr;
		const FString Party = SwapWide(Id.party);
		if (Id.account < 0)
		{
			if (!Mode) return nullptr;
			if (Party == Mode->CurrentParty)
			{
				if (A.ActivePurse < 0)
				{
					if (!IsValid(GS)) return nullptr;
					Money = &GS->Money;
					return &GS->Bag;
				}
				Money = &A.CampaignMoney;
				return &A.CampaignBag;
			}
			if (auto* Stored = Mode->StoredParties.FindByPredicate([&](const FEISavedParty& Row) {return Row.Name == Party;}))
			{
				Money = &Stored->Money;
				return &Stored->Bag;
			}
		}
		else if (auto* Guest = A.Guests.Find(Id.account))
		{
			if (Guest->RoleParty == Party)
			{
				if (A.ActivePurse == Id.account)
				{
					if (!IsValid(GS)) return nullptr;
					Money = &GS->Money;
					return &GS->Bag;
				}
				Money = &Guest->Money;
				return &Guest->Bag;
			}
			if (Party.IsEmpty()) {Money = &Guest->NormalMoney;return &Guest->NormalBag;}
			Money = Guest->RoleMoney.Find(Party);
			return Guest->RoleBags.Find(Party);
		}
		return nullptr;
	}

	ei::swap::Bag* Read(const ei::swap::PurseId& Id)
	{
		if (auto It = Bags.find(Id); It != Bags.end()) return &It->second;
		int32* Money = nullptr;
		const TMap<FString, int32>* Bag = Source(Id, Money);
		if (!Bag) return nullptr;
		ei::swap::Bag Copy;
		for (const auto& Pair : *Bag) Copy[SwapNarrow(Pair.Key)] = Pair.Value;
		return &Bags.emplace(Id, std::move(Copy)).first->second;
	}
	ei::swap::Purses Make()
	{
		ei::swap::Purses P;
		P.identity = [this](int64 Who) {return Identity(Who);};
		P.bagFor = [this](const ei::swap::PurseId& Id) {return Read(Id);};
		// The current identity always has storage in the authority or game state.
		P.bag = [this](int64 Who) -> ei::swap::Bag& {return *Read(Identity(Who));};
		P.money = [this](int64 Who) {int32* M = nullptr;Source(Identity(Who), M);return M ? int(*M) : 0;};
		P.setMoney = [this](int64 Who, int V) {int32* M = nullptr;Source(Identity(Who), M);if (M) *M = V;};
		P.separate = [this](int64 X, int64 Y) {return X != Y && KeyOf(X) != KeyOf(Y);};
		P.present = Present;
		P.questItem = [this](const std::string& Id)
		{
			return UEIGameDataSubsystem::IsQuestItem(UEIGameDataSubsystem::Db(&S), Id);
		};
		return P;
	}
	void WriteBack()
	{
		for (const auto& [Key, M] : Bags)
		{
			int32* Money = nullptr;
			TMap<FString, int32>* Bag = Source(Key, Money);
			if (!Bag) continue;
			Bag->Reset();
			for (const auto& [Id, N] : M)
				if (N > 0) Bag->Add(SwapWide(Id), N);
		}
	}
};
}

void UEICoopSessionSubsystem::ResetSwapPresentation()
{
	SwapKeys.Reset();
	PlayerStates.Reset();
	HeroEntities.Reset();
	bHostTrading = false;
	NextStatus = 0;
}

void UEICoopSessionSubsystem::SetTrading(int64 Owner, bool bOn)
{
	if (!Authority) return;
	bool& Trading = Owner == 0 ? bHostTrading : Authority->Guests.FindOrAdd(Owner).bTrading;
	if (Trading == bOn) return;
	Trading = bOn;
	// net_status._set_trading: the original's message 4 returns the party on entering a trader, message 5 saves it on
	// leaving, for the host's own screen and a guest's alike (GitHub #277: a purchase was saved only by the 50-99 s
	// resend, so leaving to the menu right after it lost it).
	auto* Mode = Authority->Gameplay ? Authority->Gameplay->Mode.Get() : nullptr;
	if (auto* Lmp = Mode ? UEILmpSubsystem::Get(Mode) : nullptr; Lmp && Lmp->Active()) Lmp->SendParty(*Mode, Owner);
}

void UEICoopSessionSubsystem::SwapCommand(int64 Owner, int32 Sub, int64 Arg, const TArray<FString>& Items, int64 Money)
{
	if (!Authority || !Authority->Gameplay || (!GameplayReady() && !(Sub == 6 && SourceTravelActive()))) return;
	auto& A = *Authority;
	auto* Mode = A.Gameplay->Mode.Get();
	auto* GS = Mode ? Mode->GetGameState<AEIPlayGameState>() : nullptr;
	if (!IsValid(GS)) return;
	auto& SwapOffers = A.SwapOffers;
	FSwapPurses Purses{*this, A, Mode, GS};
	Purses.KeyOf = [this](int64 Who) {return PurseKey(Who);};
	// PAR-d63a308: player_swap.gd _place_for(player) is the player's own world (lmp_travel.owner_world): an LMP
	// party in a held zone trades by its own place, not the host's. Outside LMP every player's context is the
	// session's world, as before.
	const auto PlaceFor = [&A](int64 Who)
	{
		const auto Context = EICoopOwnerContext(A, Who);
		const AEIPlayGameMode* At = Context ? Context->Mode.Get() : nullptr;
		return At && (UEIBriefingSubsystem::IsVillage(At) || (At->TravelMap && At->TravelMap->IsOpen()));
	};
	Purses.Present = [this, PlaceFor](int64 Who)
	{
		if (Who == 0) return PlaceFor(0);
		const uint8* St = PlayerStates.Find(Who);
		return PlaceFor(Who) && St && *St != uint8(ei::netstatus::State::Connect);
	};
	const ei::swap::Purses P = Purses.Make();
	ei::swap::Result R;
	switch (Sub)
	{
	case 0:
		// _request: players_same_zone(player, to); a request to a player in another zone is ignored.
		if (EICoopOwnerContext(A, Owner) != EICoopOwnerContext(A, Arg)) return;
		R = ei::swap::request(SwapOffers, P, Owner, Arg);
		break;
	case 1: R = ei::swap::withdraw(SwapOffers, P, Owner); break;
	case 2:
	{
		std::vector<std::string> List;
		for (const FString& It : Items) List.push_back(SwapNarrow(It));
		R = ei::swap::set(SwapOffers, P, Owner, List, Money);
		break;
	}
	case 3: R = ei::swap::agree(SwapOffers, P, Owner, int(Arg)); break;
	case 4: R = ei::swap::disagree(SwapOffers, Owner); break;
	case 5: R = ei::swap::dropAbsent(SwapOffers, P); break;
	case 6: R = ei::swap::cancelAll(SwapOffers, P); break;
	default: return;
	}
	Purses.WriteBack();
	if (R.refundBlocked) UE_LOG(LogTemp, Warning, TEXT("Session swap refund deferred because the source purse is unavailable"));
	if (R.committed)
	{
		++SwapCommits;
		UE_LOG(LogTemp, Display, TEXT("Session swap committed by %lld"), Owner);
	}
	for (const ei::swap::Note& N : R.notes)
	{
		++SwapNotes;
		const FString Who = N.who >= 0 ? OwnerLabelOf(N.who) : FString();
		const FString Text = N.key == "lmp_trade_requested" ? EIPlayerSwap::LmpText(this, TEXT("lmp_trade_requested"), Who, TEXT("Player %s is offering you a swap"))
			: N.key == "lmp_trade_canceled" ? EIPlayerSwap::LmpText(this, TEXT("lmp_trade_canceled"), Who, TEXT("Player %s refused to swap"))
			: EIText::Keyed(TEXT("The swap was cancelled."));
		if (N.to == 0)
		{
			if (auto* Fe = UEICoopFrontend::Get(this)) Fe->Notice(Text);  // Notice shows a keyed line (EIText::Shown)
		}
		else
		{
			FEICoopGuestEvent E;
			E.Kind = EEICoopGuestEvent::Message;
			E.A = Text;
			BroadcastGuests(E, N.to);
		}
	}
	if (R.changed) PublishSwapChanges();
}

AEIUnit* UEICoopSessionSubsystem::EntityUnit(int64 Entity) const
{
	return Authority && Authority->Gameplay && Entity ? Authority->Gameplay->Entities.FindRef(Entity).Get() : nullptr;
}

const ei::swap::Table* UEICoopSessionSubsystem::HostSwapOffers() const
{
	return Authority ? &Authority->SwapOffers : nullptr;
}

bool UEICoopSessionSubsystem::ResolveSwapRefunds()
{
	if (!Authority || Authority->SwapRefunds.IsEmpty()) return false;
	auto& A = *Authority;
	auto* Mode = A.Gameplay ? A.Gameplay->Mode.Get() : nullptr;
	FSwapPurses Purses{*this, A, Mode, Mode ? Mode->GetGameState<AEIPlayGameState>() : nullptr};
	bool bChanged = false;
	for (int32 Index = A.SwapRefunds.Num() - 1; Index >= 0; --Index)
	{
		const auto& Row = A.SwapRefunds[Index];
		if (Row.Offer.source)
		{
			if (auto* Bag = Purses.Read(*Row.Offer.source))
			{
				ei::swap::refundItems(Bag, Row.Offer);
				A.SwapRefunds.RemoveAtSwap(Index);
				bChanged = true;
			}
		}
	}
	Purses.WriteBack();
	return bChanged;
}

bool UEICoopSessionSubsystem::RefundSessionSwaps(TOptional<int64> Departing)
{
	if (!Authority) return false;
	auto& A = *Authority;
	auto* Mode = A.Gameplay ? A.Gameplay->Mode.Get() : nullptr;
	auto& Offers = A.SwapOffers;
	bool bRemoved = false;
	for (auto It = Offers.begin(); It != Offers.end();)
	{
		const int64 Owner = It->first;
		auto& Offer = It->second;
		if (Departing.IsSet() && Owner != Departing.GetValue() && Offer.to != Departing.GetValue())
		{
			++It;
			continue;
		}
		// Session cancellation ends both trade directions immediately. Retain
		// only escrow whose exact source is temporarily unavailable.
		if (!Offer.items.empty())
		{
			if (!Offer.source && Mode) Offer.source = SwapPurseIdentity(A, PurseKey(Owner), Mode->CurrentParty);
			A.SwapRefunds.Add({Owner, std::move(Offer)});
		}
		It = Offers.erase(It);
		bRemoved = true;
	}
	const bool bRefunded = ResolveSwapRefunds();
	if (bRemoved && !A.SwapRefunds.IsEmpty())
		UE_LOG(LogTemp, Warning, TEXT("Session retained %d swap refund rows for unavailable source purses"), A.SwapRefunds.Num());
	return bRemoved || bRefunded;
}

void UEICoopSessionSubsystem::PublishSwapChanges()
{
	if (!GameplayReady() || !Authority->World.IsValid() || Authority->World->bIsTearingDown || IsEngineExitRequested()) return;
	auto& A = *Authority;
	if (auto* Mode = A.Gameplay->Mode.Get())
	{
		for (const auto& Peer : A.Peers)
			if (Peer->Admitted && !Peer->Closing) PublishGuest(*Peer, true);
		TickStatus(*Mode, true);
	}
}

void UEICoopSessionSubsystem::CancelSwaps()
{
	if ((GameplayReady() || SourceTravelActive()) && RefundSessionSwaps()) PublishSwapChanges();
}

void UEICoopSessionSubsystem::CancelSwapsForDeparture(int64 Owner)
{
	if (RefundSessionSwaps(Owner)) PublishSwapChanges();
}

void UEICoopSessionSubsystem::PrepareHostLeave(UWorld* World)
{
	if (!Authority || !World || Authority->World.Get() != World || Authority->WorldLease.holdSource(EICoopWorldKey(World))) return;
	if (RefundSessionSwaps()) PublishSwapChanges();
	FlushGuestProgress(true);  // CoopProgress.flush: the guests keep this session's latest progress
}

bool UEICoopSessionSubsystem::CancelCampaignPurseSwaps(const AEIPlayGameMode& Mode)
{
	if (!Authority || !Authority->Gameplay || Authority->Gameplay->Mode.Get() != &Mode) return true;
	const auto& SwapOffers = Authority->SwapOffers;
	const auto Campaign = SwapPurseIdentity(*Authority, -1, Mode.CurrentParty);
	const auto IsCampaign = [this, &Campaign](int64 Owner, const ei::swap::Offer& Offer)
	{
		return Offer.source ? *Offer.source == Campaign : PurseKey(Owner) < 0;
	};
	TArray<int64> Owners;
	for (const auto& [Owner, Offer] : SwapOffers)
		if (IsCampaign(Owner, Offer)) Owners.Add(Owner);
	for (int64 Owner : Owners)
	{
		SwapCommand(Owner, 1, 0, {}, 0);
		if (ei::swap::find(SwapOffers, Owner)) return false;
	}
	return true;
}

void UEICoopSessionSubsystem::AddSwapReturnsForPurse(const ei::swap::PurseId& Purse, TMap<FString, int32>& Bag, bool bCurrentPurse) const
{
	const auto AddOffer = [&](int64 Owner, const ei::swap::Offer& Offer)
	{
		if (Offer.source ? !(*Offer.source == Purse) : (!bCurrentPurse || PurseKey(Owner) != Purse.account)) return;
		for (const std::string& Item : Offer.items) ++Bag.FindOrAdd(SwapWide(Item));
	};
	for (const auto& [Owner, Offer] : Authority->SwapOffers) AddOffer(Owner, Offer);
	for (const auto& Row : Authority->SwapRefunds)
		if (Row.Offer.source) AddOffer(Row.Owner, Row.Offer);
}

void UEICoopSessionSubsystem::AddSwapReturnsToSave(UEISaveGame& Save) const
{
	if (!Authority) return;
	AddSwapReturnsForPurse(SwapPurseIdentity(*Authority, Authority->ActivePurse, Save.CurrentParty), Save.Bag);
	for (FEISavedParty& Party : Save.Parties)
		AddSwapReturnsForPurse({-1, SwapNarrow(Party.Name)}, Party.Bag, false);
}

void UEICoopSessionSubsystem::AddSwapReturnsToBag(int64 Owner, TMap<FString, int32>& Bag) const
{
	if (!Authority) return;
	const auto* Mode = Authority->Gameplay ? Authority->Gameplay->Mode.Get() : nullptr;
	AddSwapReturnsForPurse(SwapPurseIdentity(*Authority, PurseKey(Owner), Mode ? Mode->CurrentParty : FString()), Bag);
}

void UEICoopSessionSubsystem::TickStatus(AEIPlayGameMode& Mode, bool bForce)
{
	if (!Authority || !Authority->Gameplay || !GameplayReady()) return;
	auto& A = *Authority;
	const double Now = FPlatformTime::Seconds();
	if (!bForce && Now < NextStatus) return;
	NextStatus = Now + ei::netstatus::Every;
	if (!bForce && ResolveSwapRefunds())
		for (const auto& Peer : A.Peers)
			if (Peer->Admitted && !Peer->Closing) PublishGuest(*Peer, true);
	const auto& SwapOffers = A.SwapOffers;
	auto& Game = *A.Gameplay;
	// PAR-d63a308: net_status.gd per player: base or zone by the player's own zone (player_zone), "connect" only
	// while the peer has not loaded its own; its context's delivery (EICoopOwnerContext). Before: the host's zone and
	// the session world's peers for everyone, so a guest playing in a held LMP zone showed as connecting.
	const auto BriefFor = [&A](int64 Owner)
	{
		const auto Context = EICoopOwnerContext(A, Owner);
		const AEIPlayGameMode* At = Context ? Context->Mode.Get() : nullptr;
		return At && UEIBriefingSubsystem::IsVillage(At);
	};
	TMap<int64, uint8> States;
	TMap<int64, int64> Keys;
	TMap<int64, int64> Heroes;
	// The host's trading is SetTrading's, as each guest's is (CL-374: BaseStrip._process through the shared TickSwap).
	States.Add(0, uint8(ei::netstatus::state(true, BriefFor(0), true, true, 0, bHostTrading)));
	Keys.Add(0, PurseKey(0));
	Heroes.Add(0, Game.OwnerEntity.FindRef(0));
	for (const auto& Peer : A.Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		const int64 Owner = Peer->Owner.value;
		const auto Context = EICoopOwnerContext(A, Owner);
		const auto* Delivery = Context ? Context->Peers.Find(Peer->Handle.value) : nullptr;
		const auto* G = A.Guests.Find(Owner);
		States.Add(Owner, uint8(ei::netstatus::state(false, BriefFor(Owner), true, Delivery && Delivery->Ready, PeerPing(Owner), G && G->bTrading)));
		Keys.Add(Owner, PurseKey(Owner));
		Heroes.Add(Owner, Game.OwnerEntity.FindRef(Owner));
	}
	PlayerStates = States;
	SwapKeys = Keys;
	HeroEntities = Heroes;
	// _on_players_changed: offers of players who left, or to them, go.
	if (!bForce && !SwapOffers.empty())
	{
		bool bGone = false;
		for (const auto& [Who, O] : SwapOffers)
			bGone |= !States.Contains(Who) || !States.Contains(O.to);
		if (bGone) SwapCommand(0, 5, 0, {}, 0);
	}
	for (const auto& Peer : A.Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		auto* PC = Peer->Controller.Get();
		if (!PC) continue;
		FEICoopGuestEvent S, O;
		TMap<int64, int32> Pings;
		for (const auto& Key : SwapKeys) Pings.Add(Key.Key, Key.Key == 0 ? -1 : PeerPing(Key.Key));
		EIPlayerSwap::WriteStates(SwapKeys, PlayerStates, HeroEntities, Pings, Peer->Owner.value, S);
		EIPlayerSwap::WriteSwap(SwapOffers, Peer->Owner.value, O);
		PC->ClientGuestEvent(S);
		PC->ClientGuestEvent(O);
		++StatusSends;
	}
}
