#include "EIHUD.h"

#include "Dom/JsonObject.h"
#include "EIBriefings.h"
#include "EICameraPawn.h"
#include "EICoopGuest.h"
#include "EIDirectAim.h"
#include "EIDirectInput.h"
#include "EICoopReplica.h"
#include "EICoopSessionPlayerController.h"
#include "EIFigureComponent.h"
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Dom/JsonValue.h"

AActor* AEICampaignViewController::FieldEnemyBarAimed() const
{
	// CL-651: one aim for both seats' bars (before: the host's AimedEnemyBarTarget alone, a guest's always none).
	AActor* Actor = FieldDirectBody();
	const auto* Keys = SeatDirectBindings();
	const ei::enemybars::Aim Aim{FieldDirectView(), FieldDirectControlAllowed(), SeatDirectPointer(), Actor != nullptr,
		Keys && EIDirectInput::AttackHeld(*this, *Keys, !bAimWheelClickHeld && !FieldPressTaken()), SeatDirectCombatAction(), false};
	if (!ei::enemybars::wantsAimedTarget(Aim)) return nullptr;
	FVector Eye; FRotator Look;
	GetPlayerViewPoint(Eye, Look);
	return EIDirectAim::PickSpellTarget(*Actor, Eye, Look.Vector().GetSafeNormal()).Body;
}

bool AEIPlayerController::SeatDirectCombatAction() const
{
	const AEIUnit* Actor = DirectUnit.Get();
	const AEIUnitAI* AI = Actor ? Cast<AEIUnitAI>(Actor->GetController()) : nullptr;
	return AI && AI->UICombatAction();
}

bool AEICoopSessionPlayerController::SeatDirectCombatAction() const
{
	// The host's fact for this player's units (EnemyBarActing): a guest's replica plays no attack or cast action.
	const auto* Leader = Cast<AEICoopReplica>(FieldDirectBody());
	const FEICoopGuestView* View = GuestEnemyBarView();
	return Leader && View && View->EnemyBarActing.Contains(Leader->Entity);
}

AEIUnit* AEIPlayerController::AimedBarUnit(AEIUnit& Actor, const FVector& Eye, const FVector& Direction)
{
	// enemy_bars.gd aimed := game.pick_unit(centre, actor): a shown unit, not the raw first collision (a pawn ray took a
	// fogged or hidden body and kept the bar off the hostile the spell picker chose).
	return Cast<AEIUnit>(EIDirectAim::PickSpellTarget(Actor, Eye, Direction.GetSafeNormal()).Body);
}

void AEIHUD::EnemyBarHostility(const AEIUnit& Unit, const AEIUnit* Lead, bool& bPartyEnemyTo, bool& bEnemyToParty)
{
	bPartyEnemyTo = bEnemyToParty = false;
	if (!Lead) return;
	const AEIUnitAI* LeadAI = Cast<AEIUnitAI>(Lead->GetController());
	const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit.GetController());
	bPartyEnemyTo = LeadAI && LeadAI->IsHostile(&Unit);
	bEnemyToParty = AI && AI->IsHostile(Lead);
}

bool AEIHUD::EnemyBarMayShow(const ei::enemybars::View& View, ei::enemybars::Unit Candidate)
{
	// The selector's own rule with the relationship granted, so the gates never drift from it.
	Candidate.enemyToParty = true;
	return !ei::enemybars::entries(View, {Candidate}).empty();
}

static std::vector<ei::enemybars::PartyLink> EnemyBarLinks(const AEIUnit& Unit, const TArray<AEIUnit*>& Party)
{
	using namespace ei::enemybars;
	const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit.GetController());
	std::vector<PartyLink> Links;
	for (const AEIUnit* Member : Party)
	{
		if (!Member) continue;
		const AEIUnitAI* AllyAI = Cast<AEIUnitAI>(Member->GetController());
		const AEIUnit* Target = AllyAI ? AllyAI->UICombatTarget() : nullptr;
		Links.push_back({Id(Member->GetUniqueID()), Target ? Id(Target->GetUniqueID()) : -1, AllyAI && AllyAI->IsHostile(&Unit), AI && AI->IsHostile(Member)});
	}
	return Links;
}

bool AEIHUD::EnemyBarHostileToParty(const AEIUnit& Unit, const TArray<AEIUnit*>& Party)
{
	return ei::enemybars::hostileToParty(EnemyBarLinks(Unit, Party));
}

bool AEIHUD::EnemyBarFighting(AEIUnit& Unit, const TArray<AEIUnit*>& Party, const AEIUnit* Aimed)
{
	using namespace ei::enemybars;
	const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit.GetController());
	const std::vector<PartyLink> Links = EnemyBarLinks(Unit, Party);
	const AEIUnit* Target = AI ? AI->UICombatTarget() : nullptr;
	// The one rule of both seats' bars (CL-651): the guest's half comes as the host's facts (UpdateReplicaEnemyBars).
	return fighting(engaged(Id(Unit.GetUniqueID()), Target ? Id(Target->GetUniqueID()) : -1, Links), Aimed == &Unit, hostileToParty(Links));
}

ei::enemybars::Unit AEIHUD::EnemyBarActor(AActor& Subject)
{
	ei::enemybars::Unit Out;
	const uint32 Id = Subject.GetUniqueID();
	FEnemyBarActor& Actor = EnemyBarActors.FindOrAdd(Id);
	if (Actor.Subject.Get() != &Subject)
	{
		// A new object under this id (the engine reuses a dead object's id): the old unit's fading bar, health and
		// paint go with it, so they are never drawn on the newcomer (AUD-e8320de). Godot's ids are never reused.
		if (!Actor.Subject.IsExplicitlyNull())
		{
			EnemyBarState.eraseAlpha(ei::enemybars::Id(Id));
			EnemyBarState.health.erase(ei::enemybars::Id(Id));
			EnemyBarPaints.Remove(Id);
		}
		Actor.Subject = &Subject;
		Actor.Identity = ++EnemyBarIdentity;
	}
	Out.id = Id; Out.instance = Actor.Identity;
	const FVector At = Subject.GetActorLocation();
	Out.position = {At.X/100.0, At.Y/100.0};
	return Out;
}

ei::enemybars::Unit AEIHUD::EnemyBarUnit(AEIUnit* U)
{
	if (!U) return {};
	auto Out = EnemyBarActor(*U);
	Out.hp = U->HP; Out.maxHp = U->Stats.MaxHP;
	Out.controller = U->bPlayerUnit ? 0 : -1;
	Out.dead = !U->IsAlive(); Out.hidden = U->bScriptHidden;
	Out.visible = !U->bFogged && !U->IsHidden(); Out.model = U->Figure != nullptr;
	Out.inView = !U->Figure || EnemyBarInView(EnemyBarTop(U->FeetLocation(), *U->Figure));
	return Out;
}

FVector AEIHUD::EnemyBarTop(FVector Base, const UEIFigureComponent& Figure, bool* bOutBounds, bool* bOutHead)
{
	FBox Bounds(ForceInit); bool bHead = false; float AuthoredHeight = 180;
	const bool bBounds = Figure.RenderedHeadBounds(Bounds,bHead,AuthoredHeight);
	Base.Z = bBounds ? Bounds.Max.Z : Base.Z + AuthoredHeight;
	if (bOutBounds) *bOutBounds = bBounds;
	if (bOutHead) *bOutHead = bHead;
	return Base;
}

bool AEIHUD::EnemyBarInView(const FVector& Top) const
{
	using namespace ei::enemybars;
	const APlayerController* PC = PlayerOwner;
	int32 W = 0, H = 0;
	if (!PC) return true;
	PC->GetViewportSize(W, H);
	if (W <= 0 || H <= 0) return true;
	FVector Eye; FRotator Look; PC->GetPlayerViewPoint(Eye,Look);
	FVector2D Screen;
	if (!PC->ProjectWorldLocationToScreen(Top, Screen)) return false;
	const bool bFront = FVector::DotProduct(Top-Eye,Look.Vector()) > 0;
	const Geometry G = geometry({Screen.X,Screen.Y},1.0,W,H);
	return bFront && onScreen(G.frame,W,H);
}

ei::enemybars::Unit AEIHUD::EnemyBarReplica(AEICoopReplica& Replica, const ei::unitview::Record& View)
{
	auto Out = EnemyBarActor(Replica);
	Out.hp = View.health;
	Out.maxHp = View.maxHealth;
	Out.controller = View.party || View.identity.owner >= 0 ? 0 : -1;
	Out.dead = !View.alive;
	Out.visible = View.visible && !Replica.IsHidden();
	Out.model = Replica.Figure != nullptr;
	Out.inView = !Replica.Figure || EnemyBarInView(EnemyBarTop(Replica.GetActorLocation(), *Replica.Figure));
	return Out;
}

void AEIHUD::UpdateReplicaEnemyBars(AEICoopSessionPlayerController& PC, const FEICoopGuestView& Guest, float DeltaSeconds)
{
	using namespace ei::enemybars;
	View Local;
	const auto Context = PC.HUDContext();
	// enemy_bars.gd entries(): game.my_units() on either seat, any living own unit, not the hero alone (ONE-bars).
	Local.party = PC.SeatOwnLiving() > 0;
	// enemy_bars.gd entries() on either seat: a direct view lists every hurt or fighting unit round its leader,
	// and first person leaves the leader's own bar out.
	// The direct view is every seat's (FieldEnemyBarDirect, CL-449: a guest's had needed its leader drawn).
	const AActor* DirectLeader = nullptr;
	bool bFirstPerson = false;
	Local.direct = PC.FieldEnemyBarDirect(bFirstPerson, DirectLeader);
	Local.firstPerson = bFirstPerson;
	if (Local.direct && DirectLeader)
	{
		const FVector At = DirectLeader->GetActorLocation();
		Local.focus = Point{At.X/100.0, At.Y/100.0};
	}
	else if (const auto* Camera = PC.HUDCameraPawn())
	{
		const FVector At = Camera->GetActorLocation();
		Local.focus = Point{At.X/100.0, At.Y/100.0};
	}
	for (const uint64 Selected : PC.HUDSelection().selected())
	{
		if (const auto* Subject = PC.HUDSubject(int64(Selected)))
		{
			const FVector At = Subject->GetActorLocation();
			Local.selected.push_back({At.X/100.0, At.Y/100.0});
		}
	}

	// The host's EnemyBarHostility towards this seat's lead (CL-516).
	const TSet<int64> Outgoing(Guest.EnemyBarOutgoing);
	const TSet<int64> Incoming(Guest.EnemyBarIncoming);
	const TSet<int64> Engaged(Guest.EnemyBarEngaged);
	const TSet<int64> PartyHostile(Guest.EnemyBarPartyHostile);
	// enemy_bars.gd aimed on this seat too (CL-651: before, a guest's aimed unit never counted).
	const AActor* Aimed = PC.FieldEnemyBarAimed();
	std::vector<Unit> Candidates;
	for (const int64 Id : PC.HUDSubjects())
	{
		const auto* Record = PC.ReadView(Id);
		auto* Replica = Cast<AEICoopReplica>(PC.HUDSubject(Id));
		if (!Record || !Replica) continue;
		auto Candidate = EnemyBarReplica(*Replica, *Record);
		Candidate.partyEnemyTo = Outgoing.Contains(Id);
		Candidate.enemyToParty = Incoming.Contains(Id);
		Candidate.fighting = fighting(Engaged.Contains(Id), Replica == Aimed, PartyHostile.Contains(Id));
		Candidate.directLeader = Replica == DirectLeader;
		Candidates.push_back(Candidate);
	}
	EnemyBarState.step(entries(Local, Candidates), DeltaSeconds);
}

void AEIHUD::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (AEIPlayerController* PC = Cast<AEIPlayerController>(PlayerOwner)) PC->FlushInputDeviceMouse();
	EnemyBarSmoke(FApp::GetDeltaTime());
	UpdateEnemyBars(FApp::GetDeltaTime());
}

void AEIHUD::UpdateEnemyBars(float DeltaSeconds)
{
	using namespace ei::enemybars;
	AEIPlayerController* PC = Cast<AEIPlayerController>(PlayerOwner);
	AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	auto* Guest = EICoopGuest::Guest(PlayerOwner);
	const auto* GuestView = Guest ? Guest->GuestEnemyBarView() : nullptr;
	Context C;
	C.mode = EIOptions::Get("enemy_hp_bars");
	// enemy_bars.gd active(): the same on both seats, direct views included (they show bars with any input).
	C.session = (Mode && PC) || GuestView; C.world = GetWorld() != nullptr;
	// active()'s and entries()' direct := game.direct.active() on every seat (FieldEnemyBarDirect, CL-449: the host had
	// asked its chosen view, a guest also its drawn leader, so its bars went off in a direct view without one).
	auto* Seat = Cast<AEICampaignViewController>(PlayerOwner);
	bool bFirstPerson = false;
	const AActor* DirectBody = nullptr;
	if (Seat) C.direct = Seat->FieldEnemyBarDirect(bFirstPerson, DirectBody);
	// shows()'s input in use (PadInput.active, TouchInput.enabled): the seat's FieldInputUse on every seat (CL-440: the
	// host and a guest had a read of it each).
	if (Seat)
		if (const ei::enemybars::InputUse* Use = Seat->FieldInputUse()) { C.pad = Use->pad; C.touch = Use->touch; }
	C.village = GuestView ? GuestView->bVillage : UEIBriefingSubsystem::IsVillage(this);
	C.loading = Mode && Mode->bEscLoading;
	C.zoneHolding = GuestView ? GuestView->bMapOpen : Mode && Mode->HasPendingTravel();
	if (const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this)) C.movie = Movie->IsPlaying();
	bEnemyBarsActive = active(C);
	EnemyBarState.setWorld(GetWorld() ? GetWorld()->GetUniqueID() : 0);
	if (!bEnemyBarsActive) { EnemyBarState.clear(); EnemyBarPaints.Reset(); OverheadBarsDrawn = 0; return; }
	for (auto It = EnemyBarActors.CreateIterator(); It; ++It)
		if (!It.Value().Subject.IsValid() && !EnemyBarState.alpha.count(It.Key())) It.RemoveCurrent();
	if (GuestView)
	{
		UpdateReplicaEnemyBars(*Guest, *GuestView, DeltaSeconds);
		return;
	}

	TArray<AEIUnit*> Party;
	for (const TWeakObjectPtr<AEIUnit>& Member : PC->PartyUnits()) if (AEIUnit* U = Member.Get(); U && U->IsAlive()) Party.Add(U);
	View V; V.party = !Party.IsEmpty(); V.direct = C.direct; V.firstPerson = bFirstPerson;
	const AActor* DirectLeader = DirectBody;
	const AActor* Focus = V.direct && DirectLeader ? DirectLeader : PC->GetPawn();
	if (Focus) { const FVector At = Focus->GetActorLocation(); V.focus = Point{At.X/100.0, At.Y/100.0}; }
	for (const TWeakObjectPtr<AEIUnit>& Selected : PC->Selection()) if (const AEIUnit* U = Selected.Get())
	{
		const FVector At = U->GetActorLocation(); V.selected.push_back({At.X/100.0,At.Y/100.0});
	}
	const AEIUnit* Aimed = Cast<AEIUnit>(PC->FieldEnemyBarAimed());
	std::vector<Unit> Candidates;
	for (AEIUnit* U : Mode->Units)
	{
		if (!IsValid(U)) continue;
		Unit Candidate = EnemyBarUnit(U);
		Candidate.directLeader = U == DirectLeader;
		if (!EnemyBarMayShow(V, Candidate))
		{
			continue;  // entries() drops it whatever its relationship: no hostility or engagement queries
		}
		EnemyBarHostility(*U, Party.IsEmpty() ? nullptr : Party[0], Candidate.partyEnemyTo, Candidate.enemyToParty);
		Candidate.fighting = EnemyBarFighting(*U, Party, Aimed);
		Candidates.push_back(Candidate);
	}
	EnemyBarState.step(entries(V,Candidates), DeltaSeconds);
}

void AEIHUD::DrawEnemyBars(APlayerController* PC)
{
	using namespace ei::enemybars;
	OverheadBarsDrawn = 0; EnemyBarPaints.Reset();
	if (!bEnemyBarsActive || !Canvas) return;
	LoadAtlas();
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	const auto* Guest = EICoopGuest::Guest(PC);
	FVector Eye; FRotator Look; PC->GetPlayerViewPoint(Eye,Look);
	for (Id BarId : EnemyBarState.alphaOrder)
	{
		const FEnemyBarActor* Actor = EnemyBarActors.Find(uint32(BarId));
		AActor* Subject = Actor ? Actor->Subject.Get() : nullptr;
		UEIFigureComponent* Figure = nullptr;
		FVector Top;
		Unit Value;
		if (auto* U = Cast<AEIUnit>(Subject); U && Mode && Mode->Units.Contains(U))
		{
			Figure = U->Figure;
			Top = U->FeetLocation();
			Value = EnemyBarUnit(U);
		}
		else if (auto* Replica = Cast<AEICoopReplica>(Subject);
			Replica && Guest && Guest->PresentationActor(Replica->Entity) == Replica)
		{
			const auto* Record = Guest->ReadView(Replica->Entity);
			if (!Record) continue;
			Figure = Replica->Figure;
			Top = Replica->GetActorLocation();
			Value = EnemyBarReplica(*Replica, *Record);
		}
		if (!Figure || Value.dead || Value.hidden || !Value.visible || !Value.model) continue;
		const double Alpha = EnemyBarState.alpha.at(BarId);
		bool bBounds = false, bHead = false;
		Top = EnemyBarTop(Top, *Figure, &bBounds, &bHead);
		FVector2D Screen;
		if (!PC->ProjectWorldLocationToScreen(Top, Screen)) continue;
		const bool bFront = FVector::DotProduct(Top-Eye,Look.Vector()) > 0;
		const double Fraction = EnemyBarState.healthFraction(Value);
		const Geometry G = geometry({Screen.X,Screen.Y},Fraction,Canvas->ClipX,Canvas->ClipY);
		if (!drawable(Value,Alpha,bFront,G.frame,Canvas->ClipX,Canvas->ClipY)) continue;
		if (DialTexture != nullptr)
		{
			std::vector<ei::hud::Tri> Bars;
			auto Rect = [](const ei::enemybars::Rect& R) { return ei::hud::Rect{float(R.x),float(R.y),float(R.w),float(R.h)}; };
			ei::hud::quad(Bars,{},Rect(G.frame),Rect(FrameUv));
			if (Fraction > 0) ei::hud::quad(Bars,{},Rect(G.fill),Rect(G.source));
			DrawTris(Bars,nullptr,float(Alpha));
		}
		else
		{
			DrawRect(FLinearColor(.05f,.05f,.05f,float(Alpha)),float(G.frame.x),float(G.frame.y),float(G.frame.w),float(G.frame.h));
			if (Fraction > 0) DrawRect(FLinearColor(.25f,.8f,.2f,float(Alpha)),float(G.fill.x),float(G.fill.y),float(G.fill.w),float(G.fill.h));
		}
		EnemyBarPaints.Add(uint32(BarId), FEnemyBarPaint{Alpha,Fraction,Top.Z,G,bBounds ? bHead ? TEXT("head") : TEXT("figure") : TEXT("authored")});
		++OverheadBarsDrawn;
	}
}

void AEIHUD::EnemyBarFields(FJsonObject& J) const
{
	J.SetBoolField(TEXT("enemy_bars_active"), bEnemyBarsActive);
	J.SetNumberField(TEXT("option_enemy_hp_bars"), EIOptions::Get("enemy_hp_bars"));
	J.SetNumberField(TEXT("enemy_bar_candidates"), EnemyBarState.units.size());
	// The bars' input in use as UpdateEnemyBars reads it, the seat's FieldInputUse on every seat (CL-440).
	if (auto* Seat = Cast<AEICampaignViewController>(PlayerOwner.Get()))
		if (const ei::enemybars::InputUse* Use = Seat->FieldInputUse())
			J.SetStringField(TEXT("enemy_bar_input"), Use->pad ? TEXT("pad") : Use->touch ? TEXT("touch") : TEXT("kbm"));
}

bool AEIHUD::EnemyBarPaintFor(const AActor* Subject, FJsonObject& Row) const
{
	const auto* Paint = Subject ? EnemyBarPaints.Find(Subject->GetUniqueID()) : nullptr;
	if (!Paint) return false;
	const auto Box = [](const ei::enemybars::Rect& R)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const double Coordinate : {R.x, R.y, R.w, R.h})
		{
			Values.Add(MakeShared<FJsonValueNumber>(Coordinate));
		}
		return Values;
	};
	Row.SetArrayField(TEXT("frame"), Box(Paint->Geometry.frame));
	Row.SetArrayField(TEXT("fill"), Box(Paint->Geometry.fill));
	Row.SetNumberField(TEXT("fraction"), Paint->Fraction);
	Row.SetNumberField(TEXT("alpha"), Paint->Alpha);
	Row.SetStringField(TEXT("anchor"), Paint->HeadMode);
	return true;
}
