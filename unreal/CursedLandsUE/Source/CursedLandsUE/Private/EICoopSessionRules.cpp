#include "EIEquipmentView.h"
// The session's host rules: chat, joins and leaves, kick and ban, permissions,
// monster scaling and the player names (game/net_status.gd, game/mob_scaling.gd,
// game/coop_permissions.gd, ui/players_panel.gd, ui/player_names.gd).
#include "EICoopFrontend.h"
#include "EIServer.h"
#include "EILmp.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopBroadcast.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIFormats_coop_v4.h"
#include "EIFormats_progression.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "EIUnit.h"
#include "EIMods.h"
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "EICamp.h"
#include "EICoopGuest.h"
#include "EIDaylightSubsystem.h"
#include "EIHUD.h"
#include "EIFormats_controls.h"
#include "EIPlayerController.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "GenericPlatform/GenericPlatformHttp.h"

namespace
{
FString NameKey(const FString& Name) {return Name.TrimStartAndEnd().ToLower();}
FEICoopSessionAuthority::FPeer* RulesPeer(FEICoopSessionAuthority& State, int64 Owner)
{
	for (const auto& Peer : State.Peers)
		if (Peer->Admitted && Peer->Owner.value == Owner) return Peer.Get();
	return nullptr;
}
}

int64 UEICoopSessionSubsystem::HeroOwner(const AEIUnit* Hero) const
{
	if (!Hero || !Authority || !Authority->Gameplay) return -1;
	for (const auto& Pair : Authority->Gameplay->OwnerEntity)
		if (Authority->Gameplay->Entities.FindRef(Pair.Value).Get() == Hero) return Pair.Key;
	return -1;
}

namespace EICoopSessionIdentity
{
void CheckLogin(const UObject* Context, const FString& Options, const FString& Address, FString& Error)
{
	if (!MenuSession()) return;
	const auto* Frontend = UEICoopFrontend::Get(Context);
	const auto* Session = UEICoopSessionSubsystem::Get(Context);
	if (Session && Session->IsBanned(Address)) {Error = RefusalError(uint8(EEICoopSessionReply::Banned));return;}
	const FString Wanted = Frontend ? Frontend->HostPasswordValue() : FString();
	const FString Given = UGameplayStatics::ParseOption(Options, TEXT("EIPassword"));
	if (!Wanted.IsEmpty() && FGenericPlatformHttp::UrlDecode(Given) != Wanted) Error = RefusalError(uint8(EEICoopSessionReply::Password));
}
FString RefusalError(uint8 Reason)
{
	return FString::Printf(TEXT("EIRefused=%u"), unsigned(Reason));
}
bool ParseRefusal(const FString& Error, uint8& Reason)
{
	const int32 At = Error.Find(TEXT("EIRefused="));
	if (At == INDEX_NONE) return false;
	const int32 N = FCString::Atoi(*Error.Mid(At + 10));
	if (N <= 0 || N > int32(EEICoopSessionReply::Mods)) return false;
	Reason = uint8(N);
	return true;
}
FString RefusalText(uint8 Reason)
{
	// The ban's text is NetStatus' lmp_you_are_banned_msg, the same whether the address, the name or a kick refused it.
	switch (EEICoopSessionReply(Reason))
	{
	case EEICoopSessionReply::Banned: return EIText::T(TEXT("Your computer's IP address has been disconnected from the game currently being played on this server."));
	case EEICoopSessionReply::Password: return EIText::T(TEXT("Wrong password."));
	case EEICoopSessionReply::Capacity: return EIText::T(TEXT("The game is full."));
	case EEICoopSessionReply::InvalidName: return EIText::T(TEXT("Type your name first."));
	case EEICoopSessionReply::Compatibility:
	case EEICoopSessionReply::Protocol: return EIText::T(TEXT("The host's Evil Islands maps differ from yours: another edition of the game."));
	default: return EIText::T(TEXT("Could not connect to that address."));
	}
}
}

void UEICoopSessionSubsystem::BroadcastMagicFx(const AEIUnit& Unit, const FString& Code, float Secs, float K, bool bWarn, bool bNamed)
{
	if (!Authority || !EICoopSessionIdentity::MenuSession() || !GameplayReady() || Code.IsEmpty() || Code.Len() > 64) return;
	const int64 Entity = EntityOf(&Unit);
	if (!Entity || !FMath::IsFinite(Secs) || !FMath::IsFinite(K)) return;
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::MagicFx;
	Event.Entity = WorldEpoch();
	Event.Entities = {Entity};
	Event.A = Code;
	Event.Hours = {Secs, K};
	Event.Numbers = {bWarn ? 1 : 0, bNamed ? 1 : 0};
	BroadcastGuests(Event);
}
void UEICoopSessionSubsystem::BroadcastChat(int32 Seat, const FString& Name, const FString& Text)
{
	// Every sender's line (the host's own and each guest's relayed one) passes the one budget (AUD-594f826).
	if (!ChatFlood.admit(Seat, FPlatformTime::Seconds())) return;
	if (auto* Frontend = GetGameInstance()->GetSubsystem<UEICoopFrontend>()) Frontend->ChatReceived(Seat, Name, Text);
	if (!Authority) return;
	for (const auto& Peer : Authority->Peers)
		if (Peer->Admitted && !Peer->Closing)
			if (auto* PC = Peer->Controller.Get()) PC->ClientSessionChat(Seat, Name, Text);
}
void UEICoopSessionSubsystem::ScriptSay(const FString& Text)
{
	// Only a live network authority announces mission text. Solo missions stay silent.
	if (!Authority) return;
	BroadcastChat(ScriptSender, FString(), Text);
}
void UEICoopSessionSubsystem::HostSay(const FString& Text)
{
	// Every sender's seat and name from one source (ONE-chat): SeatOfOwner and OwnerLabelOf, a guest's too.
	BroadcastChat(SeatOfOwner(0), OwnerLabelOf(0), Text);
}
void UEICoopSessionSubsystem::Chat(AEICoopSessionPlayerController* Controller, const FString& Text)
{
	if (!Authority) return;
	int64 Owner = -1;
	if (!ReadOwner(Controller, Owner) || Owner <= 0) return;
	const std::string Clean = ei::netmenu::cleanChat(TCHAR_TO_UTF8(*Text));
	if (Clean.empty()) return;
	const FString Name = OwnerLabelOf(Owner);
	BroadcastChat(FMath::Max(1, SeatOfOwner(Owner)), !Name.IsEmpty() ? Name : Controller->SessionDisplayName(), UTF8_TO_TCHAR(Clean.c_str()));
}
int32 UEICoopSessionSubsystem::SeatOfOwner(int64 Owner) const
{
	if (!Authority || Owner <= 0) return 0;
	for (const auto& P : Authority->HostProjection.players())
		if (P.owner.value == Owner) return int32(P.seat.value);
	return 0;
}
bool UEICoopSessionSubsystem::HasSeat(int32 Seat) const
{
	return OwnerOfSeat(Seat) >= 0;
}
int64 UEICoopSessionSubsystem::OwnerOfSeat(int32 Seat) const
{
	if (Seat == 0) return 0;
	if (!Authority || Seat < 0) return -1;
	for (const auto& P : Authority->HostProjection.players())
		if (int32(P.seat.value) == Seat) return P.owner.value;
	return -1;
}
void UEICoopSessionSubsystem::AnnouncePlayer(const FString& Name, ei::netmenu::PlayerNotice Notice)
{
	if (!EICoopSessionIdentity::MenuSession() || !Authority) return;
	// NetStatus.joined_text / gone_text: textslmp's lines, sent as notices to every player.
	NoticeAll(EIText::Keyed(UTF8_TO_TCHAR(ei::netmenu::playerNoticeLine(Notice)), Name));
}
void UEICoopSessionSubsystem::NoticeAll(const FString& Line, int64 Traveller)
{
	NoticePlayers(Line, INDEX_NONE, Traveller);
}
void UEICoopSessionSubsystem::NoticeBlockedExit(int64 Recipient)
{
	// Session.message -> GameHUD.log_msg for both a blocked host departure and a guest at a party exit.
	auto* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen()) return;
	const FString Line = Data->TextLine(TEXT("string no_way")).TrimStartAndEnd();
	if (Line.IsEmpty()) return;
	NoticePlayers(Line, Recipient);
	if (Recipient > 0 && Authority) ++Authority->NoWayLines;
}
void UEICoopSessionSubsystem::NoticePlayers(const FString& Line, int64 Recipient, int64 Traveller)
{
	const auto Addressed = [Recipient](int64 Owner) { return Recipient == INDEX_NONE || Recipient == Owner; };
	if (Addressed(0))
		if (auto* Frontend = GetGameInstance()->GetSubsystem<UEICoopFrontend>()) Frontend->Notice(Line);
	if (!Authority) return;
	if (Traveller > 0 && Addressed(Traveller)) Authority->Guests.FindOrAdd(Traveller).AfterBaseline.Add(Line);
	for (const auto& Peer : Authority->Peers)
		if (Peer->Admitted && !Peer->Closing && Addressed(Peer->Owner.value) && (Traveller <= 0 || Peer->Owner.value != Traveller))
			if (auto* PC = Peer->Controller.Get()) DeliverNotice(*PC, Line);
}
void UEICoopSessionSubsystem::DeliverNotice(AEICoopSessionPlayerController& Peer, const FString& Line) const
{
	// A chat RPC can overtake the queued field history, which replaces the log on arrival.
	// Keep every gameplay notice in that same ordered stream. Only the lobby has no field.
	if (Authority && Authority->Gameplay) Peer.ClientGuestEvent(EICoopGuest::FieldLine(Line));
	else Peer.ClientSessionChat(-1, FString(), Line);
}
void UEICoopSessionSubsystem::SmileAll(UWorld* World, const AEIUnit* Unit, int64 Player)
{
	// The host's own seat presents it as a guest does: each seat's faces and option (SmileFaces.show).
	if (auto* Seat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr)
		Unit ? Seat->FieldSeatSmile(Unit) : Seat->FieldSeatSmileParty(Player);
	if (!Authority || !EICoopSessionIdentity::MenuSession() || !GameplayReady()) return;
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::Smile;
	Event.Entity = WorldEpoch();
	Event.Number = int32(Player);
	if (Unit)
	{
		const int64 Entity = EntityOf(Unit);
		if (!Entity) return;
		Event.Entities = {Entity};
	}
	BroadcastGuests(Event);
}
void UEICoopSessionSubsystem::KickPlayer(int64 Owner, bool bBan)
{
	if (!Authority || Owner <= 0) return;
	auto* Peer = RulesPeer(*Authority, Owner);
	if (!Peer || Peer->Closing) return;
	auto* Connection = Peer->Transport.Get();
	if (bBan)
	{
		Authority->BannedNames.Add(NameKey(Authority->KnownLabel(Owner)));
		if (Connection) Authority->BannedAddresses.Add(Connection->LowLevelGetRemoteAddress(false));
	}
	if (auto* PC = Peer->Controller.Get()) PC->ClientSessionKicked(bBan);
	Peer->Departure = bBan ? ei::netmenu::PlayerNotice::Banned : ei::netmenu::PlayerNotice::Kicked;
	Peer->Closing = true;
	if (Connection) Connection->Close();
}
bool UEICoopSessionSubsystem::IsBanned(const FString& Address) const
{
	if (!Authority) return false;
	FString Ip = Address;
	int32 Colon = INDEX_NONE;
	if (Ip.FindLastChar(TEXT(':'), Colon) && !Ip.Contains(TEXT("["))) Ip = Ip.Left(Colon);
	return Authority->BannedAddresses.Contains(Ip);
}
FEIQuickFacts UEICoopSessionSubsystem::QuickFacts(const UObject* Context, int64 Owner)
{
	const auto* Session = Get(Context);
	FEIQuickFacts Facts;
	Facts.Permissions = Session && (Owner > 0 || Session->Authority) ? Session->PermissionMask(Owner) : int32(ei::netmenu::PermAll);
	Facts.bLmp = EILmp::Active(Context);
	Facts.bSplit = Session && !Session->AwayAtBase().IsEmpty();
	return Facts;
}
int32 UEICoopSessionSubsystem::PermissionMask(int64 Owner) const
{
	if (!Authority) return 0;
	const auto* Mode = Authority->Gameplay ? Authority->Gameplay->Mode.Get() : nullptr;
	return Authority->Permissions.mask(Owner, TCHAR_TO_UTF8(*NameKey(Authority->KnownLabel(Owner))), Mode && Mode->IsGameOver());
}

bool UEICoopSessionSubsystem::RetryServerCampaign(AEIPlayGameMode& Mode, FEISaveReply* Reply)
{
	if (!Authority || !Authority->Permissions.dedicated ||
		AEICampaignViewController::FieldQuickRefusal(false, QuickFacts(&Mode, 0))) return false;
	// StartSlot is the operator's starting point until the first successful
	// server save. Never search the machine's personal quick and auto slots.
	const FString Slot = Authority->StartSlot;
	const bool bStarted = Slot.IsEmpty() ? Mode.OpenCampaignLevel(TEXT("EIDifficulty=0")) : Mode.LoadSlot(Slot, Reply);
	if (bStarted) EIServer::Log(Slot.IsEmpty() ? TEXT("restarting campaign") : TEXT("restoring checkpoint"));
	else EIServer::Log(TEXT("could not restore campaign"));
	return bStarted;
}
void UEICoopSessionSubsystem::TogglePermission(int64 Owner, int32 Permission)
{
	if (!Authority || Owner <= 0) return;
	const std::string Key = TCHAR_TO_UTF8(*NameKey(Authority->KnownLabel(Owner)));
	const int32 Current = Authority->Permissions.mask(Owner, Key);
	Authority->Permissions.set(Key, Current, Permission, (Current & Permission) == 0);
}
int32 UEICoopSessionSubsystem::PeerPing(int64 Owner) const
{
	if (!Authority || Owner <= 0) return -1;
	auto* Peer = RulesPeer(*Authority, Owner);
	const auto* PC = Peer ? Peer->Controller.Get() : nullptr;
	return PC && PC->PlayerState ? FMath::RoundToInt(PC->PlayerState->GetPingInMilliseconds()) : -1;
}
void UEICoopSessionSubsystem::HoldWorldForGuests(AEIPlayGameMode& Mode)
{
	// Nobody's hero stands defenceless while its player still loads the zone: the
	// world waits for every admitted guest, at most 30 s. Late joiners do not stop it.
	bool bAny = false;
	for (const auto& Peer : Authority->Peers) bAny = bAny || Peer->Admitted;
	auto* Host = Mode.GetWorld()->GetFirstPlayerController();
	if (!bAny || !Host || HoldTicker.IsValid()) return;
	Mode.bSessionHold = true;
	const bool bHeld = Host->SetPause(true);
	Mode.bSessionHold = false;
	if (!bHeld) return;
	HoldStart = FPlatformTime::Seconds();
	HoldDeadline = HoldStart + 30.0;
	HoldTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEICoopSessionSubsystem::TickWorldHold));
}
bool UEICoopSessionSubsystem::TickWorldHold(float DeltaSeconds)
{
	auto Finish = [this]
	{
		HoldTicker.Reset();
		// CL-139: the host's cover held under the wait goes now, also on a failed or abandoned session.
		if (bHostCoverHeld)
		{
			bHostCoverHeld = false;
			++HeldCoverEnds;
			if (auto* Host = Authority ? Cast<AEICoopSessionPlayerController>(Authority->Host.Get()) : nullptr) EICoopBroadcast::GuestLoadEnd(*Host);
		}
		return false;
	};
	if (!GameplayReady()) return Finish();
	auto& Game = *Authority->Gameplay;
	AEIPlayGameMode* Mode = Game.Mode.Get();
	if (!Mode) return Finish();
	TickGameplay(Mode, DeltaSeconds);
	if (!GameplayReady()) return Finish();
	bool bWaiting = false;
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		const auto* Delivery = Authority->Gameplay->Peers.Find(Peer->Handle.value);
		bWaiting = bWaiting || !Delivery || !Delivery->Ready;
	}
	const double Now = FPlatformTime::Seconds();
	if (bWaiting && Now < HoldDeadline) return true;
	// A film or the ending that began under the hold keeps its own pause (AUD-21db16f).
	if (auto* Host = Mode->GetWorld()->GetFirstPlayerController(); Host && !Mode->PresentationHoldsWorld()) Host->SetPause(false);
	UE_LOG(LogTemp, Display, TEXT("Session world held for its guests %.1f s"), Now - HoldStart);
	return Finish();
}
TArray<AEIUnit*> UEICoopSessionSubsystem::GuestHeroes(const FString& HeldZone) const
{
	TArray<AEIUnit*> Out;
	if (!Authority || !Authority->Gameplay) return Out;
	const auto Context = HeldZone.IsEmpty() ? Authority->Gameplay : Authority->HeldGameplay.FindRef(HeldZone.ToLower());
	if (!Context) return Out;
	const auto& Game = *Context;
	for (const auto& Pair : Game.OwnerEntity)
		if (Pair.Key > 0)
			if (auto* Unit = Game.Entities.FindRef(Pair.Value).Get()) Out.Add(Unit);
	return Out;
}
TArray<AEIUnit*> UEICoopSessionSubsystem::ConnectedGuestHeroes() const
{
    TArray<AEIUnit*> Out;
    if (!Authority || !Authority->Gameplay) return Out;
    const auto& Game = *Authority->Gameplay;
    for (const auto& Peer : Authority->Peers)
        if (Peer && Peer->Admitted && !Peer->Closing && Peer->Owner.value > 0)
            if (auto* Unit = Game.Entities.FindRef(Game.OwnerEntity.FindRef(Peer->Owner.value)).Get()) Out.Add(Unit);
    return Out;
}
TArray<int64> UEICoopSessionSubsystem::ConnectedGuestOwners() const
{
    TArray<int64> Out;
    if (!Authority) return Out;
    for (const auto& Peer : Authority->Peers)
        if (Peer && Peer->Admitted && !Peer->Closing && Peer->Owner.value > 0) Out.AddUnique(Peer->Owner.value);
    return Out;
}
int32 UEICoopSessionSubsystem::PlayingCount() const
{
    // A connection still in its hello or already closing is no player
    // (AUD-811b882). Nor is a dedicated server's empty authority seat.
    return Authority ? ConnectedGuestOwners().Num() + (Authority->Permissions.dedicated ? 0 : 1) : 0;
}
void UEICoopSessionSubsystem::AwardNetworkExperience(const AEIPlayGameMode& Mode, float Amount, bool bSharedReward, int64 Recipient, const char* Source)
{
	const UWorld* World = Mode.GetWorld();
	if (!GameplayReady() || Authority->World.Get() != World || Authority->Gameplay->Mode.Get() != &Mode) return;
	const auto& Game = *Authority->Gameplay;
	if (!Game.Core) return;
	const auto GuestHero = [&](int64 Owner) -> AEIUnit*
	{
		AEIUnit* Hero = Game.Entities.FindRef(Game.OwnerEntity.FindRef(Owner)).Get();
		return Hero && Hero->GetWorld() == World && Hero->IsPartyHero() ? Hero : nullptr;
	};

	TSet<const AEIUnit*> GuestActors;
	for (const auto& Owner : Game.OwnerEntity)
		if (Owner.Key > 0)
			if (const AEIUnit* Unit = Game.Entities.FindRef(Owner.Value).Get()) GuestActors.Add(Unit);
	TArray<AEIUnit*> HostParty;
	for (AEIUnit* Unit : Mode.Party)
		if (IsValid(Unit) && Unit->GetWorld() == World && Unit->IsPartyHero() && !GuestActors.Contains(Unit)) HostParty.AddUnique(Unit);

	TMap<int64, AEIUnit*> Guests;
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer || !Peer->Admitted || Peer->Closing || !Peer->Controller.IsValid() || Peer->Owner.value <= 0
			|| !Game.Peers.Contains(Peer->Handle.value) || !Game.Core->currentPeer(Peer->Handle.value, Peer->Owner.value)) continue;
		if (AEIUnit* Hero = GuestHero(Peer->Owner.value)) Guests.Add(Peer->Owner.value, Hero);
	}

	const int32 Option = EIServer::Requested() ? int32(EIServer::Settings().bFullXP)
		: EILmp::Active(&Mode) ? 0 : EIOptions::Get("coop_full_xp");
	if (Option == 1)
	{
		// XpRules._full: connected protagonists count even while dead.
		TArray<AEIUnit*> All;
		for (AEIUnit* Unit : HostParty)
			if (Unit->MercNumber < 0 || Unit->SharesExperience()) All.Add(Unit);
		for (const auto& Guest : Guests) All.Add(Guest.Value);
		for (AEIUnit* Unit : All) Unit->AwardShare(Amount, Amount, All.Num(), Source);
		return;
	}

	if (Option == 0 && bSharedReward)
	{
		// Original network branch (0x5911c0): one protagonist per player,
		// weighted by the square root of lifetime experience after debt.
		TArray<AEIUnit*> HostHeroes;
		for (AEIUnit* Unit : HostParty)
			if (Unit->MercNumber < 0) HostHeroes.Add(Unit);
		TArray<AEIUnit*> Heroes;
		std::vector<float> Weights;
		const auto Weigh = [&](AEIUnit* Hero)
		{
			Heroes.Add(Hero);
			Weights.push_back(ei::progression::networkWeight(Hero->TotalExperience, Hero->ExperienceDebt));
		};
		if (HostHeroes.Num() == 1) Weigh(HostHeroes[0]);
		for (const auto& Guest : Guests) Weigh(Guest.Value);
		const std::vector<float> Shares = ei::progression::networkShares(Amount, Weights);
		for (int32 I = 0; I < Heroes.Num(); ++I) Heroes[I]->AwardShare(Shares[I], Amount, Heroes.Num(), Source);
		return;
	}

	// CL-511: XpRules._party_split, one split for whichever player's party: its hero (the host's party list, or a
	// guest's one deployed hero, retained while away as orphan_of keeps it) and the companions and pets it hired or
	// tamed (FollowerOwnerOf; the host's are those no guest owns), living or revivable. Before, a guest's explicit
	// reward went whole to its hero and its companions got nothing, while the host's party shared one.
	const auto SplitParty = [&](int64 Owner)
	{
		TArray<AEIUnit*> Members;
		const auto Follows = [&](const AEIUnit* Unit) { return FMath::Max<int64>(FollowerOwnerOf(Unit), 0) == Owner; };
		AEIUnit* Lead = Owner == 0 ? Game.Entities.FindRef(Game.OwnerEntity.FindRef(0)).Get() : GuestHero(Owner);
		if (Owner == 0)
		{
			for (AEIUnit* Unit : HostParty)
				if (Follows(Unit) && Unit->SharesExperience()) Members.Add(Unit);
		}
		else if (Lead && Lead->SharesExperience()) Members.Add(Lead);
		for (TActorIterator<AEIUnit> It(World); It; ++It)
			if ((It->bPet || (Owner > 0 && It->MercNumber >= 1 && It->bPlayerUnit)) && Follows(*It) && It->SharesExperience())
				Members.AddUnique(*It);
		for (AEIUnit* Unit : Members) Unit->AwardShare(ei::play::partyShareFor(Amount, Members.Num(), Option, Unit == Lead), Amount, Members.Num(), Source);
	};
	if (Option == 2)
	{
		// Full for each player's main hero: every player's party, the host's and each admitted guest's.
		SplitParty(0);
		for (const auto& Guest : Guests) SplitParty(Guest.Key);
	}
	else SplitParty(Recipient > 0 ? Recipient : 0);  // an explicit reward follows the speaker's party
}

int32 UEICoopSessionSubsystem::GameplayGuestCount() const {return Authority ? Authority->Peers.Num() : 0;}
bool UEICoopSessionSubsystem::GameplayGuestReady() const
{
	if (!Authority || !Authority->Gameplay) return false;
	for (const auto& Pair : Authority->Gameplay->Peers)
		if (Pair.Value.Ready) return true;
	return false;
}
void UEICoopSessionSubsystem::ApplyMobScaling(AEIPlayGameMode& Mode)
{
	// MobScaling.apply: at spawn and every second, so joins, leaves and new units follow.
	if (!Authority || !EICoopSessionIdentity::MenuSession() || EILmp::Active(this)) return;  // LMP maps bring their own monsters
	const double Now = Mode.GetWorld()->GetRealTimeSeconds();
	if (Now < Authority->NextScaling) return;
	Authority->NextScaling = Now + 1;
	const int32 Players = PlayingCount();
	if (!Players) return;
	const ei::netmenu::Scale Factors = ei::netmenu::mobScale(EIOptions::Get("coop_scale"), Players);
	for (AEIUnit* Unit : Mode.Units)
	{
		if (!Unit || !Unit->IsAlive()) continue;
		// MobScaling.apply: a party member (a tamed creature, a controlled unit too) is back at 1 (AUD-311c693).
		if (Unit->bPlayerUnit) Unit->SetCoopScale(1.0f, 1.0f);
		else
		{
			float Health = Factors.health, Damage = Factors.damage;
			if (EIMods::HasFormula("coop_health_multiplier") || EIMods::HasFormula("coop_damage_multiplier"))
			{
				const std::map<std::string, double> Input{{"player_count", double(Players)},
					{"coop_scale", double(EIOptions::Get("coop_scale"))}, {"side", double(Unit->Side)}};
				const auto Prototype = EIMods::ToUtf8(Unit->Prototype);
				if (!EIMods::Formula(Unit, "coop_health_multiplier", Health, Input, nullptr, Prototype)
					|| !EIMods::Formula(Unit, "coop_damage_multiplier", Damage, Input, nullptr, Prototype)) return;
			}
			Unit->SetCoopScale(Health, Damage);
		}
	}
}
// A hero's name tag is drawn over a living, shown body, but not over the body this seat looks out of in first person
// (CL-572: the own name sat over the camera and blinked as the head moved). The eye view is on only for the local
// seat's own figure (AEICameraPawn::SetEyeFigure), on the host and on a guest alike.
bool EICoopHeroTagShown(const EIUnitView::Presentation& Body)
{
    return Body.Alive && Body.Visible && Body.Figure && Body.Figure->IsVisible() && !Body.Figure->EyeViewOn();
}

TArray<FEICoopHeroTag> UEICoopSessionSubsystem::HeroTags(APlayerController* Local) const
{
	TArray<FEICoopHeroTag> Out;
	const auto* Frontend = UEICoopFrontend::Get(Local);
	if (!Frontend) return Out;
	TMap<int64, AActor*> Bodies;
	if (Authority && Authority->Gameplay)
	{
		const auto& Game = *Authority->Gameplay;
		for (const auto& Pair : Game.OwnerEntity)
			Bodies.Add(Pair.Key, Game.Entities.FindRef(Pair.Value).Get());
	}
	else if (auto* Guest = Cast<AEICoopSessionPlayerController>(Local); Guest && Guest->HasGameplayBaseline())
	{
		for (const int64 Id : Guest->HUDSubjects())
			if (const auto* View = Guest->HUDView(Id); View && Guest->HUDHero(Id))
				Bodies.Add(View->identity.owner, Guest->HUDSubject(Id));
	}
	for (const FEICoopPlayerLine& Player : Frontend->Players())
	{
		EIUnitView::Presentation Body;
		if (Player.Name.IsEmpty() || !EIUnitView::ReadPresentation(Bodies.FindRef(Player.Owner), Body)
			|| !EICoopHeroTagShown(Body)) continue;
		// player_names.gd::_head_top follows the rendered head, then the figure, then a 1.9 m fallback.
		FBox Bounds(ForceInit);
		bool HasHead = false;
		float AuthoredHeight = 0;
		Body.Figure->RenderedHeadBounds(Bounds, HasHead, AuthoredHeight);
		if (!Bounds.IsValid && HasHead) Body.Figure->PartBounds(FString(), Bounds);
		FVector Top = Body.Feet + FVector(0, 0, 190);
		if (Bounds.IsValid)
		{
			Top = Bounds.GetCenter();
			Top.Z = Bounds.Max.Z;
		}
		Out.Add({Top, Player.Name, Player.Seat});
	}
	return Out;
}
bool UEICoopSessionSubsystem::RunGuestCommand(AEICoopSessionPlayerController* Controller, uint8 Command)
{
	AEIPlayGameMode* Mode = Authority && Authority->Gameplay ? Authority->Gameplay->Mode.Get() : nullptr;
	return Mode && IsValid(Controller) && Controller->GetWorld() == Mode->GetWorld() && IssueQuick(*Mode, Command, Controller);
}

bool UEICoopSessionSubsystem::IssueQuick(AEIPlayGameMode& Mode, uint8 Command, AEICoopSessionPlayerController* Sender)
{
	const int32 Permission = ei::netmenu::commandPermission(Command);
	if (!Permission) return false;
	UEICoopSessionSubsystem* Session = Get(&Mode);
	int64 Owner = 0;
	if (Sender && (!Session || !Session->ReadOwner(Sender, Owner) || Owner <= 0)) return false;

	const bool bSave = Permission == ei::netmenu::PermSave;
	const TCHAR* Refusal = AEICampaignViewController::FieldQuickRefusal(bSave, QuickFacts(&Mode, Owner));
	if (Sender) UE_LOG(LogTemp, Display, TEXT("Session guest command %u: %s"), unsigned(Command), Refusal ? TEXT("refused") : TEXT("allowed"));
	FEISaveReply Reply;
	bool bDone = false;
	if (Refusal) Reply.Line = EIText::Keyed(Refusal);
	else if (bSave) bDone = Mode.QuickSave(&Reply);
	else if (Session && Session->Authority && Session->Authority->Permissions.dedicated)
		bDone = Session->RetryServerCampaign(Mode, &Reply);
	else if (Command == ei::netmenu::GuestLoadLatest) bDone = Mode.LoadLatest(&Reply);
	else bDone = Mode.QuickLoad(&Reply);

	// Session._guest_quick. Preserve a specific error (including a missing quick slot) and
	// a successful save's metadata warning. A movie will report its queued save when it writes.
	if (!bDone && !Reply.bDeferred && Reply.Line.IsEmpty())
		Reply.Line = EIText::Keyed(bSave ? TEXT("Could not save the game.") : TEXT("Could not load the game."));
	if (!Reply.Line.IsEmpty())
	{
		if (Sender) Session->DeliverNotice(*Sender, Reply.Line);
		else UEICoopFrontend::FieldNotice(Mode.GetWorld(), Reply.Line);
	}
	return bDone;
}

void AEICoopSessionPlayerController::ServerSessionChat_Implementation(const FString& Text)
{
	if (Text.Len() > ei::netmenu::ChatMax * 2) return;
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->Chat(this, Text);
}
void AEICoopSessionPlayerController::ClientSessionChat_Implementation(int32 Seat, const FString& Name, const FString& Text)
{
	auto* Frontend = UEICoopFrontend::Get(this);
	if (!Frontend) return;
	if (Seat == -1) Frontend->Notice(Text);  // a keyed line is shown in this seat's language (Notice: EIText::Shown)
	else Frontend->ChatReceived(Seat, Name, Text);
}
void AEICoopSessionPlayerController::ServerSessionCommand_Implementation(uint8 Command)
{
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->RunGuestCommand(this, Command);
}
void AEICoopSessionPlayerController::ClientSessionKicked_Implementation(bool bBanned)
{
	if (auto* Frontend = UEICoopFrontend::Get(this))
		Frontend->SessionClosed(bBanned ? EICoopSessionIdentity::RefusalText(uint8(EEICoopSessionReply::Banned)) : EIText::T(TEXT("You've been disconnected from the game.")));
}
