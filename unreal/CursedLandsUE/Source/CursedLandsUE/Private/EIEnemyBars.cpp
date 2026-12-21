#include "EIHUD.h"

#include "Dom/JsonObject.h"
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
#include "EIUnitView.h"
#include "EIUnitAI.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Dom/JsonValue.h"

AActor* AEICampaignViewController::FieldEnemyBarAimed() const
{
	// CL-651: one aim for both seats' bars (before: the host's AimedEnemyBarTarget alone, a guest's always none).
	AActor* Actor = nullptr;
	const bool bActing = SeatDirectCombatAction(Actor);
	const auto* Keys = SeatDirectBindings();
	const ei::enemybars::Aim Aim{FieldDirectView(), FieldDirectControlAllowed(), SeatDirectPointer(), Actor != nullptr,
		Keys && EIDirectInput::AttackHeld(*this, *Keys, !bAimWheelClickHeld && !FieldPressTaken()), bActing, false};
	if (!ei::enemybars::wantsAimedTarget(Aim)) return nullptr;
	FVector Eye; FRotator Look;
	GetPlayerViewPoint(Eye, Look);
	return EIDirectAim::PickSpellTarget(*Actor, Eye, Look.Vector().GetSafeNormal()).Body;
}

bool AEIHUD::EnemyBarActing(const AEIUnit* Leader)
{
	const AEIUnitAI* AI = Leader ? Cast<AEIUnitAI>(Leader->GetController()) : nullptr;
	return AI && AI->UICombatAction();
}

bool AEICampaignViewController::SeatDirectCombatAction(AActor*& Leader) const
{
	// An outgoing camera body can still be attacking after the player changes leaders.
	Leader = FieldDirectBody();
	if (const auto* Unit = Cast<AEIUnit>(Leader)) return AEIHUD::EnemyBarActing(Unit);
	const auto* Replica = Cast<AEICoopReplica>(Leader);
	const auto* Guest = Cast<AEICoopSessionPlayerController>(this);
	const auto* View = Guest ? Guest->GuestEnemyBarView() : nullptr;
	return Replica && View && View->EnemyBarActing.Contains(Replica->Entity);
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

AEIHUD::FEnemyBarRelations AEIHUD::EnemyBarRelations(const AEIUnit& Unit, const TArray<const AEIUnit*>& Party)
{
	using namespace ei::enemybars;
	std::vector<PartyLink> Links;
	Links.reserve(Party.Num());
	for (const AEIUnit* Member : Party)
	{
		if (!IsValid(Member) || !Member->IsAlive() || !Member->bPlayerUnit || Member->bScriptHidden) continue;
		const auto* AllyAI = Cast<AEIUnitAI>(Member->GetController());
		const AEIUnit* Target = AllyAI ? AllyAI->UICombatTarget() : nullptr;
		auto& Link = Links.emplace_back();
		Link.id = Id(Member->GetUniqueID());
		Link.target = Target ? Id(Target->GetUniqueID()) : -1;
		EnemyBarHostility(Unit, Member, Link.enemyToUnit, Link.unitEnemyTo);
	}
	FEnemyBarRelations Result;
	if (Links.empty()) return Result;
	// Tactical bars use the first living member. Combat can involve any of them (enemy_bars.gd).
	Result.bOutgoing = Links.front().enemyToUnit;
	Result.bIncoming = Links.front().unitEnemyTo;
	const auto* AI = Cast<AEIUnitAI>(Unit.GetController());
	const AEIUnit* Target = AI ? AI->UICombatTarget() : nullptr;
	Result.bEngaged = engaged(Id(Unit.GetUniqueID()), Target ? Id(Target->GetUniqueID()) : -1, Links);
	Result.bPartyHostile = hostileToParty(Links);
	return Result;
}

void AEIHUD::FEnemyBarRelations::Publish(FEICoopGuestView& View, int64 Entity) const
{
	if (bOutgoing) View.EnemyBarOutgoing.Add(Entity);
	if (bIncoming) View.EnemyBarIncoming.Add(Entity);
	if (bEngaged) View.EnemyBarEngaged.Add(Entity);
	if (bPartyHostile) View.EnemyBarPartyHostile.Add(Entity);
}

TMap<int64, AEIHUD::FEnemyBarRelations> AEIHUD::FEnemyBarRelations::Read(const FEICoopGuestView& View)
{
	TMap<int64, FEnemyBarRelations> Remote;
	for (int64 Id : View.EnemyBarOutgoing) Remote.FindOrAdd(Id).bOutgoing = true;
	for (int64 Id : View.EnemyBarIncoming) Remote.FindOrAdd(Id).bIncoming = true;
	for (int64 Id : View.EnemyBarEngaged) Remote.FindOrAdd(Id).bEngaged = true;
	for (int64 Id : View.EnemyBarPartyHostile) Remote.FindOrAdd(Id).bPartyHostile = true;
	return Remote;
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

ei::enemybars::Unit AEIHUD::EnemyBarUnit(AActor* Subject, EIUnitView::Presentation* Shown)
{
	EIUnitView::Presentation Scratch;
	auto& Body = Shown ? *Shown : Scratch;
	if (!EIUnitView::ReadPresentation(Subject, Body, EIUnitView::EDetail::Body)) return {};
	auto Out = EnemyBarActor(*Subject);
	Out.hp = Body.Health; Out.maxHp = Body.MaxHealth;
	Out.controller = Body.PlayerUnit ? 0 : -1;
	Out.dead = !Body.Alive; Out.visible = Body.Visible;
	Out.model = Body.Figure != nullptr;
	Out.inView = !Body.Figure || EnemyBarInView(EnemyBarTop(Body.Feet, *Body.Figure));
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

ei::enemybars::View AEIHUD::EnemyBarView(AEICampaignViewController& Seat, bool bDirect, bool bFirstPerson,
	const AActor* DirectLeader, TArray<const AEIUnit*>& NativeParty)
{
	using namespace ei::enemybars;
	View V;
	TArray<uint64> Own;
	Seat.SeatOwnLivingUnits(Own);
	V.party = !Own.IsEmpty();
	V.direct = bDirect;
	V.firstPerson = bFirstPerson;
	NativeParty.Reset();
	for (uint64 Key : Own)
		if (auto* Member = Cast<AEIUnit>(Seat.SeatMemberBody(Key))) NativeParty.Add(Member);
	const AActor* Focus = bDirect && DirectLeader ? DirectLeader : Seat.SeatCamera();
	auto Position = [](const AActor& Actor)
	{
		const FVector At = Actor.GetActorLocation();
		return Point{At.X/100.0, At.Y/100.0};
	};
	if (Focus) V.focus = Position(*Focus);
	TArray<uint64> Selected;
	Seat.SeatOwnSelectedLiving(Selected);
	for (uint64 Key : Selected)
		if (const auto* Body = Seat.SeatMemberBody(Key)) V.selected.push_back(Position(*Body));
	return V;
}

void AEIHUD::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (auto* Seat = Cast<AEICampaignViewController>(PlayerOwner)) Seat->FlushInputDeviceMouse();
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
	C.village = Seat && Seat->SeatVillage();
	C.loading = Mode && Mode->bEscLoading;
	C.zoneHolding = Seat && Seat->FieldZoneHolding();
	if (const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this)) C.movie = Movie->IsPlaying();
	bEnemyBarsActive = active(C);
	EnemyBarState.setWorld(GetWorld() ? GetWorld()->GetUniqueID() : 0);
	if (!bEnemyBarsActive) { EnemyBarState.clear(); EnemyBarPaints.Reset(); OverheadBarsDrawn = 0; return; }
	for (auto It = EnemyBarActors.CreateIterator(); It; ++It)
		if (!It.Value().Subject.IsValid() && !EnemyBarState.alpha.count(It.Key())) It.RemoveCurrent();
	TArray<const AEIUnit*> Party;
	const View V = EnemyBarView(*Seat, C.direct, bFirstPerson, DirectBody, Party);
	const AActor* Aimed = Seat->FieldEnemyBarAimed();
	const auto Remote = GuestView ? FEnemyBarRelations::Read(*GuestView) : TMap<int64, FEnemyBarRelations>{};
	std::vector<Unit> Candidates;
	auto ConsiderBar = [&](AActor* Body, int64 Entity)
	{
		Unit Candidate = EnemyBarUnit(Body);
		Candidate.directLeader = Body == DirectBody;
		if (Candidate.id < 0 || !EnemyBarMayShow(V, Candidate)) return;
		const auto* Local = Cast<AEIUnit>(Body);
		const auto Relations = Local ? EnemyBarRelations(*Local, Party) : Remote.FindRef(Entity);
		Candidate.partyEnemyTo = Relations.bOutgoing;
		Candidate.enemyToParty = Relations.bIncoming;
		Candidate.fighting = Relations.Fighting(Body == Aimed);
		Candidates.push_back(Candidate);
	};
	if (GuestView)
	{
		for (int64 Id : Guest->HUDSubjects()) ConsiderBar(Guest->PresentationActor(Id), Id);
	}
	else
	{
		for (AEIUnit* U : Mode->Units) ConsiderBar(U, 0);
	}
	EnemyBarState.step(entries(V, Candidates), DeltaSeconds);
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
		if (const auto* U = Cast<AEIUnit>(Subject))
		{
			if (!Mode || !Mode->Units.Contains(U)) continue;
		}
		else if (const auto* Replica = Cast<AEICoopReplica>(Subject);
			!Replica || !Guest || Guest->PresentationActor(Replica->Entity) != Replica) continue;
		EIUnitView::Presentation Shown;
		const Unit Value = EnemyBarUnit(Subject, &Shown);
		UEIFigureComponent* Figure = Shown.Figure;
		FVector Top = Shown.Feet;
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
