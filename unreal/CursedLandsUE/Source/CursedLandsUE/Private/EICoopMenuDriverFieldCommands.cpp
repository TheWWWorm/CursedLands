// Co-op menu driver: chest, talk, village, list, exit and companion commands.
#include "EICoopMenuDriver.h"
#include "EICoopMenuDriverInternal.h"
#include "EngineUtils.h"
#include "EIQuestLights.h"
#include "EIBaseStrip.h"
#include "EIPlayerSwap.h"
#include "EIGamepadRing.h"
#include "EIUnitFog.h"
#include "EICoopPlayerController.h"
#include "EIHUD.h"
#include "EIFigureComponent.h"
#include "EIUnitView.h"
#include "EIControlGuide.h"
#include "EICoopSessionPlayGameMode.h"

namespace EICoopMenuDriver
{
bool RunLmpWriteCommand(FCoopMenuDriverState& D, UEICoopFrontend* Fe, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd != TEXT("lmp_block_write") || !Mode) return false;
	// Only the isolated harness profile may be used for a real OS write failure.
	FString OptionFile;
	const FString Folder = FPaths::GetPath(D.ReportPath);
	const FString Temp = FPaths::Combine(Folder, TEXT("mp"), TEXT("temp.tmp"));
	auto& Files = IFileManager::Get();
	if (!Fe->LocalOnly() || !FParse::Value(FCommandLine::Get(), TEXT("EIOptionsFile="), OptionFile)
		|| !FPaths::IsSamePath(FPaths::GetPath(OptionFile), Folder)) Result = TEXT("isolated private base required");
	else if (Rest == TEXT("on") && !Files.DirectoryExists(*Temp) && !Files.FileExists(*Temp) && Files.MakeDirectory(*Temp))
		D.BlockedCharacterWrite = Temp;
	else if (Rest == TEXT("off") && D.BlockedCharacterWrite == Temp && Files.DeleteDirectory(*Temp, false, false))
		D.BlockedCharacterWrite.Reset();
	else Result = TEXT("could not change character write fixture");
	D.Report->SetBoolField(TEXT("lmp_write_blocked_") + Rest, !D.BlockedCharacterWrite.IsEmpty());
	return true;
}

// "padpage TAG KIND PAGE" / "padlabels TAG" (CL-457, CL-469, CL-470, CL-458, CL-471; Q-94): on either seat, a pad
// wheel page as the shared FieldPadPageState and EIGamepadRing::BuildPage make it (the state's aggression and gait,
// each entry's label, command, caption and whether it is lit), and the shared FieldPadWorldLabels (each label's text).
bool RunPadPageCommand(FCoopMenuDriverState& D, UGameInstance* Instance, const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd != TEXT("padpage") && Cmd != TEXT("padlabels")) return false;
	auto* Field = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(Instance->GetWorld()));
	TArray<FString> P;
	Rest.ParseIntoArray(P, TEXT(" "), true);
	if (!Field || P.IsEmpty()) { Result = TEXT("no field seat"); return true; }
	const FString Tag = P[0];
	const auto Strings = [&](const FString& Key, const TArray<FString>& Values)
	{
		TArray<TSharedPtr<FJsonValue>> Array;
		for (const FString& V : Values) Array.Add(MakeShared<FJsonValueString>(V));
		D.Report->SetArrayField(Tag + Key, Array);
	};
	if (Cmd == TEXT("padlabels"))
	{
		TArray<FEIPadWorldLabel> Labels;
		Field->FieldPadWorldLabels(Labels);
		TArray<FString> Texts, Colours, Cursors;
		for (const FEIPadWorldLabel& L : Labels)
		{
			Texts.Add(L.Text);
			Colours.Add(L.Colour.ToFColor(true).ToHex());
			Cursors.Add(FString::FromInt(L.Cursor));  // CL-995: the talk or use icon beside the name
		}
		Strings(TEXT("_labels"), Texts);
		Strings(TEXT("_colours"), Colours);
		Strings(TEXT("_cursors"), Cursors);
		// The guest's records near its own hero, as the label rule receives them (name, visible, alive, party).
		if (auto* Guest = Cast<AEICoopSessionPlayerController>(Field))
		{
			TArray<FString> Near;
			const AActor* Mine = Guest->HUDSubject(OwnHeroEntity(Guest));
			for (const int64 Id : Guest->HUDSubjects())
				if (const auto* V = Guest->HUDView(Id); V && Mine
					&& (FVector::Dist2D(FVector(V->feet[0], V->feet[1], V->feet[2]), Mine->GetActorLocation()) < 3000.0
						|| EIUnitView::LocalizedName(*V, Guest).StartsWith(TEXT("Praying"))))
				{
					const AActor* Body = Guest->HUDSubject(Id);
					const auto* Rep = Cast<AEICoopReplica>(Body);
					Near.Add(FString::Printf(TEXT("%s v%d a%d p%d feet %.0f,%.0f body %.0f,%.0f id %lld meta %llu serial %llu"),
						*EIUnitView::LocalizedName(*V, Guest), V->visible ? 1 : 0, V->alive ? 1 : 0, V->party ? 1 : 0,
						V->feet[0] / 100, V->feet[1] / 100, Body ? Body->GetActorLocation().X / 100 : 0.0,
						Body ? Body->GetActorLocation().Y / 100 : 0.0, Id, Rep ? Rep->MetadataVersion() : 0ull, Rep ? Rep->MotionSerial() : 0ull));
				}
			Strings(TEXT("_near"), Near);
			// Rows the guest holds back (a newer metadata version than it has, View.pending) and the records it has.
			int32 Pending = 0, Held = 0;
			for (const int64 Id : Guest->HUDSubjects())
				if (const auto* R = Cast<AEICoopReplica>(Guest->HUDSubject(Id)); R && R->PendingViewMotions() > 0) { ++Pending; Held += R->PendingViewMotions(); }
			D.Report->SetNumberField(Tag + TEXT("_records"), Guest->HUDSubjects().Num());
			D.Report->SetNumberField(Tag + TEXT("_pending_units"), Pending);
			D.Report->SetNumberField(Tag + TEXT("_pending_rows"), Held);
		}
		else if (auto* Mode = PlayMode(Instance->GetWorld()))
		{
			// The host's units near its hero with the fog facts a guest's record is made from (FoggedForPeers).
			TArray<FString> Near;
			const AEIUnit* Mine = AEIPlayGameMode::MainHero(Mode);
			const auto* Fog = UEIUnitFogSubsystem::Get(Mode);
			const auto* Session = UEICoopSessionSubsystem::Get(Mode);
			const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			const int64 GuestPlayer = Guests.IsEmpty() ? -1 : Session->GuestOwnerOf(Guests[0]);
			D.Report->SetBoolField(Tag + TEXT("_lmp_fog"), Fog && Fog->LmpFog());
			if (Fog && GuestPlayer > 0)
			{
				TArray<FVector> Circles;
				Fog->SightCirclesFor(GuestPlayer, Circles);
				TArray<FString> Eyes;
				for (const FVector& C : Circles) Eyes.Add(FString::Printf(TEXT("%.0f,%.0f r%.0f"), C.X / 100, C.Y / 100, C.Z / 100));
				Strings(TEXT("_guest_eyes"), Eyes);
				if (!Guests.IsEmpty()) D.Report->SetStringField(Tag + TEXT("_guest_at"), FString::Printf(TEXT("%.0f,%.0f"),
					Guests[0]->GetActorLocation().X / 100, Guests[0]->GetActorLocation().Y / 100));
			}
			for (const AEIUnit* U : Mode->Units)
				if (U && Mine && FVector::Dist2D(U->GetActorLocation(), Mine->GetActorLocation()) < 3000.0)
					Near.Add(FString::Printf(TEXT("%s fog%d talk%d unsettled%d hidden%d script%d peers%d"), *U->DisplayName,
						U->bFogged ? 1 : 0, U->bTalkRevealed ? 1 : 0, Fog && Fog->Unsettled(U) ? 1 : 0, U->IsHidden() ? 1 : 0,
						U->bScriptHidden ? 1 : 0, U->FoggedForPeers() ? 1 : 0) + FString::Printf(TEXT(" forguest%d at %.0f,%.0f id %lld"),
						Fog && GuestPlayer > 0 && Fog->FoggedFor(U, GuestPlayer) ? 1 : 0, U->GetActorLocation().X / 100, U->GetActorLocation().Y / 100,
						Session ? Session->EntityOf(U) : 0ll));
			Strings(TEXT("_near"), Near);
			D.Report->SetNumberField(Tag + TEXT("_units"), Mode->Units.Num());
		}
		return true;
	}
	if (P.Num() < 3) { Result = TEXT("padpage TAG KIND PAGE"); return true; }
	EIGamepadRing::FPageState State;
	Field->FieldPadPageState(P[1], FCString::Atoi(*P[2]), State);
	TArray<FString> Labels, Commands;
	TArray<int32> Indices;
	TArray<AEIPlayerController::FPadEntryInfo> Info;
	EIGamepadRing::BuildPage(*Field, P[1], FCString::Atoi(*P[2]), State, Labels, Commands, Indices, &Info);
	TArray<FString> Shorts, Lit;
	for (int32 I = 0; I < Info.Num(); ++I)
	{
		Shorts.Add(Info[I].Short);
		if (Info[I].bOn) Lit.Add(Labels.IsValidIndex(I) ? Labels[I] : FString());
	}
	Strings(TEXT("_labels"), Labels);
	Strings(TEXT("_commands"), Commands);
	Strings(TEXT("_shorts"), Shorts);
	Strings(TEXT("_lit"), Lit);
	D.Report->SetNumberField(Tag + TEXT("_aggression"), State.Aggression);
	D.Report->SetNumberField(Tag + TEXT("_gait"), State.Gait);
	D.Report->SetBoolField(Tag + TEXT("_hero_leads"), State.bHeroLeads);
	return true;
}

// "padtarget TAG" (Q-94: CL-429, CL-332, CL-339, CL-439, CL-354, CL-446, CL-459, CL-460): on either seat, the shared pad
// target functions as the seat answers them: the soft-target candidates ahead of its leader (each unit's shown name, the
// leader flagged), the marker, the context choice, the ring's click facts and title, the pointer pick's skipped unit, the
// crosshair unit, the pad verb and the picked spell.
bool RunPadTargetCommand(FCoopMenuDriverState& D, UGameInstance* Instance, AEICoopSessionPlayerController* PC, const FString& Cmd,
	const FString& Rest, FString& Result)
{
	if (Cmd != TEXT("padtarget") && Cmd != TEXT("padcycle") && Cmd != TEXT("padring") && Cmd != TEXT("padcast")
		&& Cmd != TEXT("padinteract") && Cmd != TEXT("padforced") && Cmd != TEXT("padexamine")
		&& Cmd != TEXT("padbelt")) return false;
	auto* Field = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(Instance->GetWorld()));
	if (!Field) { Result = TEXT("no field seat"); return true; }
	if (Cmd == TEXT("padcast") || Cmd == TEXT("padinteract"))
	{
		// The pad's A: the picked choice at the soft target (FieldPadCastPending, CL-501), or in a direct view the shared
		// FieldPadInteract (CL-493: a friendly pick casts on the leader).
		if (Cmd == TEXT("padcast")) D.Report->SetBoolField(TEXT("padcast_") + Rest, Field->FieldPadCastPending());
		else Field->FieldPadInteract();
		return true;
	}
	if (Cmd == TEXT("padbelt"))
	{
		// A pick of belt cell N through the shared FieldBeltUse (not used at once), as the belt key does (CL-354).
		Field->FieldBeltUse(FCString::Atoi(*Rest), false);
		return true;
	}
	if (Cmd == TEXT("padexamine"))
	{
		// The pad's examine (D-pad down) through the shared FieldPadExamine, then what the seat examines and the unit
		// panel's page: the host's HUD examination, a guest's inspected unit.
		Field->FieldPadExamine();
		bool bExamined = false;
		if (const auto* Guest = Cast<AEICoopPlayerController>(Field)) bExamined = Guest->HUDSelection().inspected() != 0;
		else if (const AEIHUD* Hud = Cast<AEIHUD>(Field->GetHUD())) bExamined = Hud->ExaminedUnit() != nullptr;
		D.Report->SetBoolField(TEXT("padexamine_") + Rest + TEXT("_examined"), bExamined);
		if (const AEIHUD* Hud = Cast<AEIHUD>(Field->GetHUD()))
			D.Report->SetNumberField(TEXT("padexamine_") + Rest + TEXT("_view"), int32(Hud->UnitPanelState().view));
		return true;
	}
	if (Cmd == TEXT("padforced"))
	{
		// The pad's forced action (pad_field.gd _forced) through the shared FieldPadForced: the soft target if alive.
		FVector Ahead = FVector(1, 0, 0);
		if (const AActor* Body = Field->FieldDirectBody()) Ahead = Body->GetActorForwardVector().GetSafeNormal2D();
		Field->FieldPadForced(false, Ahead);
		return true;
	}
	if (Cmd == TEXT("padring"))
	{
		// The ring's target (the pad's ring button) through the shared FieldPadOpenRing, the ground ahead of the leader.
		FVector Ahead = FVector(1, 0, 0);
		if (const AActor* Body = Field->FieldDirectBody()) Ahead = Body->GetActorForwardVector().GetSafeNormal2D();
		Field->FieldPadOpenRing(Ahead);
		return true;
	}
	if (Cmd == TEXT("padcycle"))
	{
		// The pad's next soft target (RB), through the shared FieldCyclePadTarget.
		Field->FieldCyclePadTarget(1);
		return true;
	}
	const FString& Tag = Rest;
	const uint64 Leader = Field->FieldDirectLeader();
	const auto NameOf = [PC](uint64 Unit, const AActor* Body) -> FString
	{
		if (const auto* U = Cast<AEIUnit>(Body)) return U->DisplayName;
		if (const auto* V = PC ? PC->HUDView(int64(Unit)) : nullptr) return EIUnitView::LocalizedName(*V, PC);
		return Body ? Body->GetName() : FString();
	};
	TArray<FEIPadCandidate> List;
	FVector Ahead = FVector(1, 0, 0);
	if (const AActor* Body = Field->FieldDirectBody()) Ahead = Body->GetActorForwardVector().GetSafeNormal2D();
	Field->FieldPadCandidates(Ahead, List);
	TArray<TSharedPtr<FJsonValue>> Names;
	bool bLeaderOffered = false;
	for (const FEIPadCandidate& C : List)
	{
		if (C.Lever.IsValid()) { Names.Add(MakeShared<FJsonValueString>(TEXT("lever"))); continue; }
		bLeaderOffered |= C.Unit == Leader;
		Names.Add(MakeShared<FJsonValueString>(NameOf(C.Unit, C.Body.Get()) + (C.Unit == Leader ? TEXT(" (leader)") : TEXT(""))));
	}
	D.Report->SetArrayField(Tag + TEXT("_candidates"), Names);
	D.Report->SetBoolField(Tag + TEXT("_leader_offered"), bLeaderOffered);
	FVector Feet, Head;
	FString MarkName;
	int32 MarkCursor = 0;
	const bool bMark = Field->FieldPadMarker(Feet, Head, MarkName, MarkCursor);
	D.Report->SetStringField(Tag + TEXT("_marker"), bMark ? MarkName : FString());
	D.Report->SetNumberField(Tag + TEXT("_marker_cursor"), bMark ? MarkCursor : -1);
	// AUD-f04611e: the mark's head over its feet, and the enemy bar's anchor (AEIHUD::EnemyBarTop) of the figure standing
	// at those feet as this seat shows it (a host unit, a guest replica), both in metres.
	D.Report->SetNumberField(Tag + TEXT("_marker_head_m"), bMark ? (Head.Z - Feet.Z) / 100.0 : -1.0);
	{
		const UEIFigureComponent* Near = nullptr;
		double Best = 100.0;
		for (TActorIterator<AActor> It(Instance->GetWorld()); bMark && It; ++It)
			if (const auto* Fig = It->FindComponentByClass<UEIFigureComponent>())
				if (const double M = FVector::Dist2D(It->GetActorLocation(), Feet); M < Best) {Best = M; Near = Fig;}
		bool bBounds = false;
		const double Bar = Near ? (AEIHUD::EnemyBarTop(Feet, *Near, &bBounds).Z - Feet.Z) / 100.0 : -1.0;
		D.Report->SetNumberField(Tag + TEXT("_bar_head_m"), Bar);
		D.Report->SetBoolField(Tag + TEXT("_bar_bounds"), bBounds);
	}
	D.Report->SetNumberField(Tag + TEXT("_context"), int32(Field->FieldPadContextChoice(false)));
	ei::controls::Click Click;
	FString Title;
	bool bHeroLeads = false;
	Field->FieldRingClick(Click, Title, bHeroLeads);
	D.Report->SetStringField(Tag + TEXT("_ring_title"), Title);
	D.Report->SetStringField(Tag + TEXT("_ring_click"), FString::Printf(TEXT("unit%d alive%d own%d hostile%d talk%d loot%d revive%d lever%d"),
		Click.unit, Click.alive, Click.own, Click.hostile, Click.talkable, Click.lootable, Click.revivable, Click.lever));
	D.Report->SetBoolField(Tag + TEXT("_ring_hero_leads"), bHeroLeads);
	const uint64 Skip = Field->FieldPointerPickSkip();
	D.Report->SetStringField(Tag + TEXT("_pick_skip"), Skip == 0 ? TEXT("none") : Skip == Leader ? TEXT("leader") : TEXT("other"));
	FEISeatInteractUnit Cross;
	D.Report->SetStringField(Tag + TEXT("_crosshair"), Field->FieldCrosshairUnit(Cross) ? NameOf(Cross.Unit, Cross.Body) : FString());
	D.Report->SetStringField(Tag + TEXT("_verb"), Field->FieldPadVerb());
	D.Report->SetBoolField(Tag + TEXT("_direct_view"), Field->FieldDirectView());
	{
		// CL-357: belt cell 0 as the seat's shared FieldBeltItem resolves it (its item and whether a holder may use it).
		FString BeltItem;
		uint64 BeltHolder = 0;
		const bool bBelt = Field->FieldBeltItem(0, BeltItem, BeltHolder);
		D.Report->SetStringField(Tag + TEXT("_belt0"), bBelt ? BeltItem : FString());
		D.Report->SetBoolField(Tag + TEXT("_belt0_leader"), bBelt && BeltHolder == Field->FieldDirectLeader());
	}
	if (const AEIHUD* JournalHud = Cast<AEIHUD>(Field->GetHUD()))
		D.Report->SetBoolField(Tag + TEXT("_journal_open"), JournalHud->IsJournalOpen());  // CL-462: a panel over the field
	{
		// CL-430: the direct view's guide frame (FieldControlGuide), one per seat over its primitives.
		const FEIControlGuideFrame& G = Field->FieldControlGuide();
		D.Report->SetNumberField(Tag + TEXT("_guide_kind"), int32(G.Kind));
		D.Report->SetStringField(Tag + TEXT("_guide_status"), G.Status);
		D.Report->SetStringField(Tag + TEXT("_guide_interaction"), G.Interaction);
		D.Report->SetStringField(Tag + TEXT("_guide_verb"), G.InteractionVerb);
		D.Report->SetBoolField(Tag + TEXT("_guide_ready"), G.Ready);
		D.Report->SetBoolField(Tag + TEXT("_guide_enabled"), G.InteractionEnabled);
		D.Report->SetBoolField(Tag + TEXT("_guide_followed"), G.CameraFollowed);
		D.Report->SetBoolField(Tag + TEXT("_guide_village"), G.Village);
	}
	{
		// CL-449: the enemy bars' direct flag (FieldEnemyBarDirect): direct, first person, and whether a leader is named.
		bool bFirst = false;
		const AActor* BarLeader = nullptr;
		D.Report->SetBoolField(Tag + TEXT("_bars_direct"), Field->FieldEnemyBarDirect(bFirst, BarLeader));
		D.Report->SetBoolField(Tag + TEXT("_bars_first"), bFirst);
		D.Report->SetBoolField(Tag + TEXT("_bars_leader"), BarLeader != nullptr);
	}
	// The leader's mana as the seat shows it (a cast on it spends some): the host's unit, a guest's replica.
	const AActor* LeaderBody = Field->FieldDirectBody();
	const double Mana = Cast<AEIUnit>(LeaderBody) ? double(Cast<AEIUnit>(LeaderBody)->Mana)
		: Cast<AEICoopReplica>(LeaderBody) ? double(Cast<AEICoopReplica>(LeaderBody)->Mana) : -1.0;
	D.Report->SetNumberField(Tag + TEXT("_leader_mana"), Mana);
	const double Hp = Cast<AEIUnit>(LeaderBody) ? double(Cast<AEIUnit>(LeaderBody)->HP)
		: Cast<AEICoopReplica>(LeaderBody) ? double(Cast<AEICoopReplica>(LeaderBody)->HP) : -1.0;
	D.Report->SetNumberField(Tag + TEXT("_leader_hp"), Hp);
	// The shared pad counters: casts tried and made (FieldPadCastPending) and A's last route (FieldPadInteract).
	D.Report->SetNumberField(Tag + TEXT("_casts_made"), Field->FieldPadCastsMade);
	D.Report->SetNumberField(Tag + TEXT("_interact_route"), Field->FieldPadInteractRoute);
	return true;
}

// "sciencechoice TAG" / "sciencesteal" (CL-343, Q-94): the shared FieldScienceChoice on this seat for its own hero, the
// partner's hero and the nearest living unit not of the players, each named by the seat's own id and body; and the
// Use/Steal click on that unit through the shared FieldScienceOn. On the host, TAG_npc_state is its leader's AI state
// and TAG_guest_state the guest hero's.
bool RunScienceCommand(FCoopMenuDriverState& D, UGameInstance* Instance, AEIPlayGameMode* Mode,
	AEICoopSessionPlayerController* PC, const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd != TEXT("sciencechoice") && Cmd != TEXT("sciencesteal") && Cmd != TEXT("sciencenear")) return false;
	UWorld* World = Instance->GetWorld();
	auto* Field = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World));
	struct FPick { uint64 Id = 0; AActor* Body = nullptr; };
	FPick Own, Partner, Npc;
	if (Mode)
	{
		const auto* Session = UEICoopSessionSubsystem::Get(World);
		AEIUnit* Main = AEIPlayGameMode::MainHero(Mode);
		const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIUnit* Near = nullptr;
		for (AEIUnit* U : Mode->Units)
			if (U && Main && U->IsAlive() && !U->bPlayerUnit && !U->bScriptHidden && (!Near || FVector::DistSquared(U->GetActorLocation(), Main->GetActorLocation())
				< FVector::DistSquared(Near->GetActorLocation(), Main->GetActorLocation()))) Near = U;
		const auto Pick = [Session](AEIUnit* U) { return FPick{U && Session ? uint64(Session->EntityOf(U)) : 0, U}; };
		Own = Pick(Main);
		Partner = Pick(Guests.IsEmpty() ? nullptr : Guests[0]);
		Npc = Pick(Near);
	}
	else if (PC)
	{
		const int64 Mine = OwnHeroEntity(PC);
		const AActor* MineBody = PC->HUDSubject(Mine);
		Own = FPick{uint64(Mine), PC->HUDSubject(Mine)};
		double Best = -1;
		for (const int64 Id : PC->HUDSubjects())
		{
			const auto* V = PC->HUDView(Id);
			AActor* Body = PC->HUDSubject(Id);
			if (!V || !Body || Id == Mine) continue;
			if (V->party && PC->HUDHero(Id) && V->identity.owner != PC->HUDContext().player) Partner = FPick{uint64(Id), Body};
			const double Dist = MineBody ? FVector::DistSquared(Body->GetActorLocation(), MineBody->GetActorLocation()) : 0;
			if (V->alive && !V->party && (Best < 0 || Dist < Best)) { Best = Dist; Npc = FPick{uint64(Id), Body}; }
		}
	}
	if (Cmd == TEXT("sciencenear"))
	{
		// The host's fixture: both heroes stand a few metres from the nearest living unit, so it is in their sight
		// (a unit out of sight is hidden, and neither the pointer nor the steal order takes it).
		AEIUnit* Target = Cast<AEIUnit>(Npc.Body);
		const auto* Map = AEIMapActor::Find(World);
		if (!Mode || !Target || !Map) Result = TEXT("no living unit");
		else
		{
			int32 Side = 0;
			for (AEIUnit* Hero : {Cast<AEIUnit>(Own.Body), Cast<AEIUnit>(Partner.Body)})
			{
				if (!Hero) continue;
				FVector Feet = Target->GetActorLocation() + FVector(Side++ ? -400.0 : 400.0, 0, 0);
				Feet.Z = Map->HeightAtEI(Feet.X / 100, -Feet.Y / 100) * 100 + Hero->GetSimpleCollisionHalfHeight();
				if (auto* AI = Cast<AEIUnitAI>(Hero->GetController())) AI->ScriptResetTarget();
				Hero->SetActorLocationAndRotation(Feet, (Target->GetActorLocation() - Feet).GetSafeNormal2D().Rotation(),
					false, nullptr, ETeleportType::TeleportPhysics);
				Hero->SetLogicSpot(Hero->GetActorLocation());
				Hero->NoteLogicDrawn(Hero->GetActorLocation());
			}
		}
	}
	else if (!Field) Result = TEXT("no field seat");
	else if (Cmd == TEXT("sciencesteal"))
	{
		if (!Npc.Id) Result = TEXT("no living unit");
		else Field->FieldScienceOn(Npc.Id, Npc.Body, false, nullptr, false);
	}
	else
	{
		const auto Choice = [Field](const FPick& P) { return P.Id ? int32(Field->FieldScienceChoice(P.Id, P.Body)) : -1; };
		D.Report->SetNumberField(Rest + TEXT("_own"), Choice(Own));
		D.Report->SetNumberField(Rest + TEXT("_partner"), Choice(Partner));
		D.Report->SetNumberField(Rest + TEXT("_npc"), Choice(Npc));
		if (Mode)
		{
			const AEIUnit* Main = AEIPlayGameMode::MainHero(Mode);
			const auto* AI = Main ? Cast<AEIUnitAI>(Main->GetController()) : nullptr;
			D.Report->SetStringField(Rest + TEXT("_npc_state"), AI ? AI->StateName() : FString());
			D.Report->SetBoolField(Rest + TEXT("_village"), Main && UEIBriefingSubsystem::IsVillage(Main));
			D.Report->SetBoolField(Rest + TEXT("_npc_hidden"), Npc.Body && Npc.Body->IsHidden());
			D.Report->SetBoolField(Rest + TEXT("_obeys"), Main && AEIPlayerController::Obeys(Main, "steal"));
			D.Report->SetStringField(Rest + TEXT("_npc_proto"), Npc.Body ? Cast<AEIUnit>(Npc.Body)->Prototype : FString());
			D.Report->SetNumberField(Rest + TEXT("_npc_m"), Npc.Body && Main ? FVector::Dist2D(Npc.Body->GetActorLocation(), Main->GetActorLocation()) / 100.0 : -1.0);
			// The guest's steal arrives as an order to its hero here, on the authority.
			const auto* GuestAI = Partner.Body ? Cast<AEIUnitAI>(Cast<AEIUnit>(Partner.Body)->GetController()) : nullptr;
			D.Report->SetStringField(Rest + TEXT("_guest_state"), GuestAI ? GuestAI->StateName() : FString());
		}
	}
	return true;
}

bool RunChestCommand(FCoopMenuDriverState& D, UGameInstance* Instance, AEIPlayGameMode* Mode,
	AEICoopSessionPlayerController* PC, const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd != TEXT("chest_skill") && Cmd != TEXT("chest_hire_skill") && Cmd != TEXT("chest_look")
		&& Cmd != TEXT("chest_click") && Cmd != TEXT("chest_report") && Cmd != TEXT("chest_host_skill")
		&& Cmd != TEXT("chest_host_hire")) return false;
	UWorld* World = Instance->GetWorld();
	FString Id, Value;
	if (!Rest.Split(TEXT(" "), &Id, &Value)) Id = Rest;
	const auto* Map = AEIMapActor::Find(World);
	const auto* Chest = Map ? Map->FindLever(FCString::Atoi64(*Id)) : nullptr;
	auto* Host = Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World));
	if (!Chest) Result = TEXT("authored chest missing");
	else if (Cmd == TEXT("chest_host_skill"))
	{
		// The host's own leader: a partner's Use value must not open the guest's lock.
		if (Mode && !Mode->Party.IsEmpty() && Mode->Party[0]) Mode->Party[0]->Stats.StealValue = FCString::Atof(*Value);
		else Result = TEXT("host hero missing");
	}
	else if ((Cmd == TEXT("chest_skill") || Cmd == TEXT("chest_hire_skill") || Cmd == TEXT("chest_host_hire")) && Mode)
	{
		const auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		const bool HostHire = Cmd == TEXT("chest_host_hire");
		auto* Hero = HostHire ? AEIPlayGameMode::MainHero(Mode) : (Guests.IsEmpty() ? nullptr : Guests[0]);
		if ((HostHire || Cmd == TEXT("chest_hire_skill")) && Hero)
		{
			// Leave Kel's story slot (2) alone. Give each seat its own companion through normal ownership.
			const int32 Slot = HostHire ? 3 : 1;
			if (!Mode->PartyMerc(Slot))
			{
				FEIUnitSpawn Spawn = Hero->SpawnRecord;
				Spawn.Name = FString::Printf(TEXT("merc%d"), Slot);
				Spawn.Nid = 0;
				Spawn.Location = HostHire ? Hero->GetActorLocation() : Chest->GetActorLocation();
				if (AEIUnit* Hire = AEIPlayGameMode::SpawnUnitIn(World, Spawn, false))
				{
					Mode->Units.Add(Hire);
					Mode->HireUnit(Hire, Slot, HostHire ? 0 : 1);
				}
			}
			Hero = Mode->PartyMerc(Slot);
		}
		if (HostHire)
		{
			if (!Hero) Result = TEXT("host companion missing");
			return true;
		}
		auto* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
		if (!AI) Result = TEXT("guest hero missing");
		else
		{
			AI->ScriptResetTarget();
			Hero->bAggressive = false;
			// "real" keeps the hero's own Use value (dex - 25 + skill).
			if (Value != TEXT("real")) Hero->Stats.StealValue = FCString::Atof(*Value);
			FVector Feet = Chest->GetActorLocation() - FVector(AI->OrderUseReach(Chest) * .8f, 0, 0);
			Feet.Z = Map->HeightAtEI(Feet.X / 100, -Feet.Y / 100) * 100;
			Hero->SetActorLocationAndRotation(Feet + FVector(0, 0, Hero->GetSimpleCollisionHalfHeight()), FRotator::ZeroRotator,
				false, nullptr, ETeleportType::TeleportPhysics);
			Hero->SetLogicSpot(Hero->GetActorLocation());
			Hero->NoteLogicDrawn(Hero->GetActorLocation());
		}
	}
	else if (Cmd == TEXT("chest_report"))
	{
		const FString Prefix = TEXT("chest_") + Value + TEXT("_");
		if (Host && Value == TEXT("group"))
		{
			float X = 0, Y = 0;
			const bool Pointer = Host->CursorPosition(X, Y);
			Record(D, Prefix + TEXT("selected"), Host->Selection().Num());
			Record(D, Prefix + TEXT("mouse_x"), X);
			Record(D, Prefix + TEXT("mouse_y"), Y);
			D.Report->SetBoolField(Prefix + TEXT("picked"), Pointer && EIPickLever(*Host, X, Y) == Chest);
			Host->CursorFields(*D.Report);
		}
		Record(D, Prefix + TEXT("chest_x"), Chest->GetActorLocation().X);
		Record(D, Prefix + TEXT("chest_y"), Chest->GetActorLocation().Y);
		Record(D, Prefix + TEXT("need"), ei::controls::leverSkillRequired(Chest->Rules.science));
		Record(D, Prefix + TEXT("state"), Chest->State());
		if (Mode)
		{
			if (const auto* Script = UEIScriptSubsystem::Get(World)) Record(D, Prefix + TEXT("rchest"), Script->Var("rchest"));
			if (!Mode->Party.IsEmpty() && Mode->Party[0])
			{
				Record(D, Prefix + TEXT("host_skill"), Mode->Party[0]->Stats.StealValue);
				// Q-94 (CL-472): the trained Use/Steal (science) skill the strip's tip reads, as each seat's level.
				Record(D, Prefix + TEXT("host_science"), Mode->Party[0]->HasTraining() ? Mode->Party[0]->Skills[2] : 0);
				if (const auto* AI = Cast<AEIUnitAI>(Mode->Party[0]->GetController()))
				{
					Record(D, Prefix + TEXT("host_used"), AI->LeverUses);
					Record(D, Prefix + TEXT("host_refused"), AI->LeverUsesFailed);
					Record(D, Prefix + TEXT("host_distance"), FVector::Dist2D(Mode->Party[0]->LogicLocation(), Chest->GetActorLocation()));
					D.Report->SetStringField(Prefix + TEXT("host_ai"), AI->StateName());
				}
			}
			const auto* Session = UEICoopSessionSubsystem::Get(World);
			const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			if (const auto* Hire = Mode->PartyMerc(1))
			{
				Record(D, Prefix + TEXT("hire_science"), Hire->HasTraining() ? Hire->Skills[2] : 0);
				if (const auto* AI = Cast<AEIUnitAI>(Hire->GetController()))
				{
					Record(D, Prefix + TEXT("hire_used"), AI->LeverUses);
					Record(D, Prefix + TEXT("hire_refused"), AI->LeverUsesFailed);
					Record(D, Prefix + TEXT("hire_distance"), FVector::Dist2D(Hire->LogicLocation(), Chest->GetActorLocation()));
					Record(D, Prefix + TEXT("hire_actor_distance"), FVector::Dist2D(Hire->GetActorLocation(), Chest->GetActorLocation()));
					Record(D, Prefix + TEXT("hire_reach"), AI->OrderUseReach(Chest));
					D.Report->SetStringField(Prefix + TEXT("hire_ai"), AI->StateName());
				}
			}
			if (const auto* AI = Guests.IsEmpty() ? nullptr : Cast<AEIUnitAI>(Guests[0]->GetController()))
			{
				Record(D, Prefix + TEXT("skill"), Guests[0]->Stats.StealValue);
				Record(D, Prefix + TEXT("used"), AI->LeverUses);
				Record(D, Prefix + TEXT("refused"), AI->LeverUsesFailed);
				Record(D, Prefix + TEXT("distance"), FVector::Dist2D(Guests[0]->LogicLocation(), Chest->GetActorLocation()));
				Record(D, Prefix + TEXT("actor_x"), Guests[0]->GetActorLocation().X);
				Record(D, Prefix + TEXT("actor_y"), Guests[0]->GetActorLocation().Y);
				Record(D, Prefix + TEXT("actor_distance"), FVector::Dist2D(Guests[0]->GetActorLocation(), Chest->GetActorLocation()));
				D.Report->SetStringField(Prefix + TEXT("hero_ai"), AI->StateName());
			}
		}
		if (PC)
		{
			float X = 0, Y = 0;
			const bool Pointer = PC->HUDPointer(X, Y);
			Record(D, Prefix + TEXT("lever_orders"), PC->IssuedLeverOrders());
			D.Report->SetBoolField(Prefix + TEXT("picked"), Pointer && EIPickLever(*PC, X, Y) == Chest);
			D.Report->SetBoolField(Prefix + TEXT("blocked"), PC->HUDFieldBlocked());
			Record(D, Prefix + TEXT("mouse_x"), X);
			Record(D, Prefix + TEXT("mouse_y"), Y);
			Record(D, Prefix + TEXT("under_cursor"), PC->HUDUnderCursor());
			const auto* Hud = Cast<AEIHUD>(PC->GetHUD());
			D.Report->SetStringField(Prefix + TEXT("tip"), Hud ? FString::Join(Hud->HoverTipForDiagnostics(), TEXT("\n")) : FString());
		}
	}
	else if (Cmd == TEXT("chest_look") && Host && Host->CameraPawn())
	{
		Host->CameraPawn()->Follow(nullptr);
		Host->CameraPawn()->Focus(Chest->GetComponentsBoundingBox().GetCenter());
	}
	else if (Cmd == TEXT("chest_click") && !PC && Host)
	{
		// The host seat's own click on the chest under its cursor (CL-343, Q-94: the steal pick on both seats).
		float X = 0, Y = 0;
		if (Host->CursorPosition(X, Y) && EIPickLever(*Host, X, Y) == Chest) SlateClick(Instance, FVector2D(X, Y));
		else Result = TEXT("pointer is off the chest");
	}
	else if (!PC) Result = TEXT("guest controller missing");
	// The chest's middle, not its origin: the origin is the mesh's lower edge, where the pick at the
	// screen's centre flipped between frames as the eased camera settled.
	else if (Cmd == TEXT("chest_look")) PC->GuestLookAt(Chest->GetComponentsBoundingBox().GetCenter());
	else if (Cmd == TEXT("chest_click"))
	{
		float X = 0, Y = 0;
		if (PC->HUDPointer(X, Y) && EIPickLever(*PC, X, Y) == Chest) SlateClick(Instance, FVector2D(X, Y));
		else Result = TEXT("pointer is off the chest");
	}
	return true;
}

// "basestrip_report NAME" (CL-181): the base face strip on this seat, from its own rules: NAME_place (the camp
// rule, PlayerSwap.place_ok), NAME_wanted (EIBaseStrip::Wanted), and the other players' owners whose face shows
// (NAME_faces, EIPlayerSwap::ShowsFace) and who can be pressed to trade (NAME_trade, CanSwapWith: separate bags).
bool RunBaseStripCommand(FCoopMenuDriverState& D, UWorld* World, const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd != TEXT("basestrip_report")) return false;
	if (!World)
	{
		Result = TEXT("no world");
		return true;
	}
	const FString Name = Rest.IsEmpty() ? FString(TEXT("strip")) : Rest;
	TArray<FString> Faces, Trade;
	for (const EIPlayerSwap::FPlayer& P : EIPlayerSwap::Players(World))
	{
		if (EIPlayerSwap::ShowsFace(World, P.Owner)) Faces.Add(FString::Printf(TEXT("%lld"), P.Owner));
		if (EIPlayerSwap::CanSwapWith(World, P.Owner)) Trade.Add(FString::Printf(TEXT("%lld"), P.Owner));
	}
	D.Report->SetBoolField(Name + TEXT("_place"), EIPlayerSwap::PlaceOk(World));
	D.Report->SetBoolField(Name + TEXT("_wanted"), EIBaseStrip::Wanted(World));
	D.Report->SetStringField(Name + TEXT("_faces"), FString::Join(Faces, TEXT(",")));
	D.Report->SetStringField(Name + TEXT("_trade"), FString::Join(Trade, TEXT(",")));
	D.Report->SetNumberField(Name + TEXT("_me"), double(EIPlayerSwap::Me(World)));
	return true;
}

// "talklit_report": the figures drawn with the talk white on this seat, the host's units or a guest's replicas
// (CL-179), as talk_lit (count) and talk_lit_names, with talk_village whether this seat is in a village.
bool RunTalkLitCommand(FCoopMenuDriverState& D, UWorld* World, AEIPlayGameMode* Mode, AEICoopSessionPlayerController* Guest,
	const FString& Cmd, FString& Result)
{
	if (Cmd != TEXT("talklit_report") && Cmd != TEXT("selection_report") && Cmd != TEXT("bored_report")) return false;
	if (!World)
	{
		Result = TEXT("no world");
		return true;
	}
	if (Cmd == TEXT("bored_report"))
	{
		// CL-131: this seat's Bored lines: said here, sent to a guest (host), received from the host (guest), and
		// the acknowledgements that reached a voice.
		const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
		if (!Audio)
		{
			Result = TEXT("no audio subsystem");
			return true;
		}
		Record(D, TEXT("bored_said"), Audio->BoredSaid);
		Record(D, TEXT("bored_routed"), Audio->BoredRouted);
		Record(D, TEXT("bored_ticks"), Audio->BoredTicks);
		Record(D, TEXT("bored_received"), Audio->AcksByCode.FindRef(ei::acks::BORED));
		Record(D, TEXT("acks_played"), Audio->AcksPlayed);
		Record(D, TEXT("acks_silent"), Audio->AcksSilent);
		return true;
	}
	if (Cmd == TEXT("selection_report"))
	{
		// CL-212: the figures drawn with the selection white on this seat (host units or guest replicas), the
		// shared AEIOrderMarks counts, and for a guest whether its own hero's replica is among the white ones.
		int32 Lit = 0, OwnLit = 0;
		const int64 Own = Guest ? Guest->GuestOwnEntity() : 0;
		for (TActorIterator<AEIUnit> It(World); It; ++It)
		{
			Lit += It->Figure && It->Figure->LitBy(UEIFigureComponent::LitSelected) ? 1 : 0;
		}
		for (TActorIterator<AEICoopReplica> It(World); It; ++It)
		{
			const bool bLit = It->Figure && It->Figure->LitBy(UEIFigureComponent::LitSelected);
			Lit += bLit ? 1 : 0;
			OwnLit += bLit && Own != 0 && It->Entity == Own ? 1 : 0;
		}
		const AEIOrderMarks* Marks = AEIOrderMarks::Find(World);
		Record(D, TEXT("sel_lit"), Lit);
		Record(D, TEXT("sel_own_lit"), OwnLit);
		Record(D, TEXT("sel_marks"), Marks ? 1 : 0);
		Record(D, TEXT("sel_white"), Marks ? Marks->WhiteUnits : -1);
		Record(D, TEXT("sel_triangles"), Marks ? Marks->TriangleUnits : -1);
		Record(D, TEXT("sel_selected"), Guest ? double(Guest->HUDSelection().selected().size()) : -1.0);
		return true;
	}
	TArray<FString> Names;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		if (It->Figure && It->Figure->LitBy(UEIFigureComponent::LitTalk)) Names.Add(It->MobName.IsEmpty() ? It->DisplayName : It->MobName);
	}
	for (TActorIterator<AEICoopReplica> It(World); It; ++It)
	{
		if (It->Figure && It->Figure->LitBy(UEIFigureComponent::LitTalk)) Names.Add(FString::Printf(TEXT("e%lld"), It->Entity));
	}
	Names.Sort();
	// The units with any topic on this seat's world (the host's: the briefing subsystem's own rows).
	TArray<FString> Talkers;
	if (const UEIBriefingSubsystem* Talk = Mode ? UEIBriefingSubsystem::Get(Mode) : nullptr)
	{
		for (TActorIterator<AEIUnit> It(World); It; ++It)
		{
			if (!Talk->Topics(*It).IsEmpty()) Talkers.Add((It->MobName.IsEmpty() ? It->DisplayName : It->MobName) + (Talk->HasPendingTalk(*It) ? TEXT("*") : TEXT("")));
		}
	}
	Talkers.Sort();
	// CL-179: the same for the first guest's topics (Briefings.pending_for(1)), and that guest's merc variables.
	TArray<FString> GuestTalkers;
	if (const UEIBriefingSubsystem* Talk = Mode ? UEIBriefingSubsystem::Get(Mode) : nullptr)
	{
		for (TActorIterator<AEIUnit> It(World); It; ++It)
		{
			const auto Rows = Talk->Topics(*It, 1);
			TArray<FString> Keys;
			for (const auto& Row : Rows) Keys.Add(Row.Key);
			const UEICoopSessionSubsystem* S = UEICoopSessionSubsystem::Get(World);
			if (!Rows.IsEmpty()) GuestTalkers.Add((It->MobName.IsEmpty() ? It->DisplayName : It->MobName) + (Talk->HasPendingTalk(*It, 1) ? TEXT("*") : TEXT(""))
				+ FString::Printf(TEXT("(e%lld m%d o%lld%s%s%s)"), S ? S->EntityOf(*It) : 0, It->MercNumber, S && It->MercNumber >= 1 ? S->MercOwner(It->MercNumber) : -1,
					It->IsHidden() ? TEXT(" hidden") : TEXT(""), It->Figure ? TEXT("") : TEXT(" nofigure"), It->IsAlive() ? TEXT("") : TEXT(" dead"))
				+ TEXT("[") + FString::Join(Keys, TEXT(";")) + TEXT("]"));
		}
	}
	GuestTalkers.Sort();
	D.Report->SetStringField(TEXT("talk_topics_owner1"), FString::Join(GuestTalkers, TEXT(",")));
	// CL-179: the host's white for its first guest (sent in that guest's view).
	if (const AEIQuestLights* Lights = Mode ? AEIQuestLights::Find(Mode) : nullptr)
	{
		TArray<const AEIUnit*> Owned;
		Lights->TalkLitUnits(Owned, 1);
		Record(D, TEXT("talk_lit_owner1"), Owned.Num());
		// The same units by co-op entity, as the guest's replicas name them ("e<entity>"), and the host's own.
		const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(World);
		const auto Entities = [Session](const TArray<const AEIUnit*>& List)
		{
			TArray<FString> Out;
			for (const AEIUnit* U : List) Out.Add(FString::Printf(TEXT("e%lld"), Session ? Session->EntityOf(U) : 0));
			Out.Sort();
			return FString::Join(Out, TEXT(","));
		};
		D.Report->SetStringField(TEXT("talk_lit_owner1_entities"), Entities(Owned));
		TArray<const AEIUnit*> Own;
		Lights->TalkLitUnits(Own, 0);
		D.Report->SetStringField(TEXT("talk_lit_owner0_entities"), Entities(Own));
	}
	D.Report->SetStringField(TEXT("talk_topics"), FString::Join(Talkers, TEXT(",")));
	Record(D, TEXT("talk_lit"), Names.Num());
	D.Report->SetStringField(TEXT("talk_lit_names"), FString::Join(Names, TEXT(",")));
	Record(D, TEXT("talk_village"), Mode ? (UEIBriefingSubsystem::IsVillage(Mode) ? 1 : 0) : (Guest && Guest->HUDVillage() ? 1 : 0));
	return true;
}

bool RunVillageNameCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UEICoopFrontend* Fe,
	AEIPlayGameMode* Mode, AEICoopSessionPlayerController* Guest, const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd != TEXT("village_name_focus") && Cmd != TEXT("village_name_hover") && Cmd != TEXT("village_name_report")) return false;
	auto* Host = Mode ? Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(Mode->GetWorld())) : nullptr;
	APlayerController* PC = Host ? static_cast<APlayerController*>(Host) : Guest;
	if (!PC || !(Host ? UEIBriefingSubsystem::IsVillage(Mode) : Guest->HUDVillage()))
	{
		Result = TEXT("outside the village");
		return true;
	}
	if (Cmd == TEXT("village_name_focus") && Host)
	{
		D.HostTarget.Reset();
		for (AEIUnit* Unit : Mode->Units)
		{
			if (!Unit || Unit->ScriptId != FCString::Atoi64(*Rest) || !Unit->IsAlive() || Unit->bScriptHidden) continue;
			D.HostTarget = Unit;
			if (auto* Camera = Cast<AEICameraPawn>(Host->GetPawn())) {Camera->Follow(nullptr);Camera->Focus(Unit->GetActorLocation());}
			auto* Data = UEIGameDataSubsystem::Get(Mode);
			D.Report->SetStringField(TEXT("village_mob_name"), Unit->MobName);
			D.Report->SetStringField(TEXT("village_expected"), Data ? Data->TextLine(TEXT("pers sergant")) : FString());
			Record(D, TEXT("village_authored_id"), double(Unit->ScriptId));
			auto* Session = UEICoopSessionSubsystem::Get(Mode);
			Session->HostSay(FString::Printf(TEXT("npc %lld"), Session->EntityOf(Unit)));
			return true;
		}
		Result = TEXT("missing authored villager");
		return true;
	}
	if (Cmd == TEXT("village_name_hover"))
	{
		FVector2D Pixel = FVector2D::ZeroVector;
		const int64 Target = Guest ? PickEntity(D, Fe, Rest, Guest) : 0;
		const AActor* Actor = Host ? D.HostTarget.Get() : Guest->HUDSubject(Target);
		if (Rest == TEXT("off")) Pixel = FVector2D(20.0, 20.0);
		if (Rest == TEXT("off") || UnitPixel(PC, Actor, Pixel))
		{
			PC->SetMouseLocation(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
			SlateMove(Instance, Pixel);
			if (Rest != TEXT("off")) Record(D, TEXT("village_name_target"), double(Target));
		}
		else Result = TEXT("village target off screen");
	}
	else
	{
		const auto* Hud = Cast<AEIHUD>(PC->GetHUD());
		D.Report->SetStringField(TEXT("village_name_") + Rest, Hud ? Hud->VillageNameShown : FString());
		if (Guest) Record(D, TEXT("village_hovered_") + Rest, double(Guest->HUDUnderCursor()));
		else D.Report->SetBoolField(TEXT("village_hovered_") + Rest, Host->HoveredUnit() == D.HostTarget.Get());
	}
	return true;
}
// The menu's list arrows (GitHub #186): a press with Shift; a press whose button stays down until "release";
// "report charscroll:<label>", the character screens' list tops as charscroll_<label>_<list>.
bool RunListScrollCommand(FCoopMenuDriverState& D, const TSharedPtr<SEINetworkPanel>& Screen, const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd == TEXT("shiftclick")) {if (!Screen.IsValid() || !Screen->PressTargetShift(Rest)) Result = TEXT("missing");}
	else if (Cmd == TEXT("hover"))
	{
		// The real pointer over a target (a press's hover is replaced by Slate's next synthetic move).
		FVector2D At;
		if (!Screen.IsValid() || !Screen->TargetAbsolute(Rest, At)) Result = TEXT("missing");
		else
		{
			FSlateApplication& App = FSlateApplication::Get();
			const FVector2f Abs(At);
			App.SetCursorPos(At);
			App.ProcessMouseMoveEvent(FPointerEvent(0, Abs, Abs - FVector2f(1, 1), TSet<FKey>(), EKeys::Invalid, 0, FModifierKeysState()));
		}
	}
	else if (Cmd == TEXT("holdclick"))
	{
		if (Screen.IsValid()) Screen->bTestHeld = true;
		if (!Screen.IsValid() || !Screen->PressTarget(Rest)) Result = TEXT("missing");
	}
	else if (Cmd == TEXT("release")) {if (Screen.IsValid()) Screen->bTestHeld = false;}
	// "report music:<label>": the music-group audio components now, in any world, as music_<label> (GitHub #187).
	else if (Cmd == TEXT("report") && Rest.StartsWith(TEXT("music:"))) Record(D, TEXT("music_") + Rest.Mid(6), AEIMenuGameMode::MusicVoices());
	else if (Cmd == TEXT("report") && Rest.StartsWith(TEXT("charscroll:")))
	{
		if (!Screen.IsValid()) {Result = TEXT("missing");return true;}
		TMap<FString, int32> Lists;
		Screen->CharScrollReport(Lists);
		for (const auto& It : Lists) D.Report->SetNumberField(TEXT("charscroll_") + Rest.Mid(11) + TEXT("_") + It.Key, It.Value);
	}
	else return false;
	return true;
}
// Place the test party at an authored exit. The ordinary move, exit watcher and
// confirmation must still accept the exit before the session can change zones.
bool RunCampaignExitCommand(FCoopMenuDriverState& D, UWorld* World, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result)
{
	if ((Cmd == TEXT("horrorfall") || Cmd == TEXT("horrormemory")) && Mode && Mode->CurrentZone == TEXT("gz1h"))
	{
		AEIUnit* Horror = nullptr;
		for (AEIUnit* U : Mode->Units) if (U && U->ScriptId == 666666 && U->IsAlive()) { Horror = U; break; }
		auto* Kir = AEIPlayGameMode::MainHero(Mode);
		auto* Kel = Mode->PartyMerc(2);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		if (!Horror || !Kir || !Kel || !Session || Session->GuestOwnerOf(Kel) > 0)
		{
			Result = TEXT("requires the living Horror and host-owned Kir and Kel");
			return true;
		}
		if (Cmd == TEXT("horrorfall"))
		{
			// Both bodies remember the same living attacker when they fall. The guest must raise each by clicking it.
			for (auto* Body : {Kir, Kel})
			{
				auto* AI = CastChecked<AEIUnitAI>(Body->GetController());
				Body->bAggressive = true;
				AI->HateAttacker(Horror);
				AI->NoticeThreat(Horror);
				if (!Body->IsAlive() || !AI->HasNoticed(Horror)) { Result = TEXT("missing pre-death threat"); return true; }
				Body->KillBy(Horror);
			}
			Session->HostSay(FString::Printf(TEXT("fallen Kel %lld"), Session->EntityOf(Kel)));
		}
		for (auto* Body : {Kir, Kel})
		{
			auto* AI = CastChecked<AEIUnitAI>(Body->GetController());
			const FString Key = Rest + (Body == Kir ? TEXT("_kir_") : TEXT("_kel_"));
			const auto Guests = Session->GuestHeroes();
			if (!Guests.IsEmpty())
			{
				D.Report->SetBoolField(Key + TEXT("guest_can_help"), Guests[0]->CanHelpUp(Body));
				D.Report->SetBoolField(Key + TEXT("guest_hidden"), Guests[0]->IsHidden());
			}
			D.Report->SetBoolField(Key + TEXT("alive"), Body->IsAlive());
			D.Report->SetBoolField(Key + TEXT("noticed"), AI->HasNoticed(Horror));
			D.Report->SetBoolField(Key + TEXT("senses"), AI->SensesNow(Horror));
			D.Report->SetBoolField(Key + TEXT("pursuing"), AI->ActTarget() == Horror);
			D.Report->SetNumberField(Key + TEXT("distance_m"), FVector::Dist2D(Body->LogicLocation(), Horror->LogicLocation()) / 100.);
		}
		return true;
	}
	if (Cmd == TEXT("maprelation") && Mode)
	{
		auto* Unit = D.PanelSubject.Get();
		const auto Guests = UEICoopSessionSubsystem::Get(World)->GuestHeroes();
		auto* Host = AEIPlayGameMode::MainHero(Mode);
		if (!Unit || !Host || Guests.IsEmpty() || !Mode->Map)
		{ Result = TEXT("missing marker or observer"); return true; }
		auto* AI = CastChecked<AEIUnitAI>(Unit->GetController());
		// Isolate this marker's incoming attitude from the ordinary enemies left on the map.
		Unit->SetSide(23);
		// The marker is an ordinary enemy that may already have fought the party: its personal mask then holds the
		// host's side before any stage sets it. The first stage starts it calm, with no hate or waiting claim left.
		if (Rest == TEXT("neutral"))
		{
			AI->ScriptResetTarget();
			AI->ScriptStop();
			// CL-467: the party's own fight with it ends too, or a blow still on its way gives the marker the host's
			// side again between the neutral and the faction reading (faction_before_mask).
			for (AEIUnit* Member : Mode->Units)
				if (auto* MemberAI = Member && Member != Unit ? Cast<AEIUnitAI>(Member->GetController()) : nullptr;
					MemberAI && (Member->bPlayerUnit || Member == Host || Guests.Contains(Member) || MemberAI->ActTarget() == Unit))
				{
					MemberAI->ScriptResetTarget();
					MemberAI->ScriptStop();
				}
			if (auto* Net = UEIHostilitySubsystem::Get(World)) Net->NewFaction(Unit);
		}
		D.Report->SetBoolField(Rest + TEXT("_before_mask"), AI->HatesSide(Host->Side));
		for (auto* Observer : {Host, Guests[0]})
		{
			Mode->Map->SetRelation(Unit->Side, Observer->Side, Rest == TEXT("faction") ? 2 : 1);
			if (Rest == TEXT("personal")) AI->HateAttacker(Observer);
			if (Rest == TEXT("peace")) Unit->PeaceSides.AddUnique(Observer->Side);
		}
		D.Report->SetBoolField(Rest + TEXT("_mask"), AI->HatesSide(Host->Side));
		D.Report->SetBoolField(Rest + TEXT("_hostile"), AI->IsHostile(Host) && AI->IsHostile(Guests[0]));
		return true;
	}
	if (Cmd == TEXT("cursemap") && Mode && (Mode->CurrentZone == TEXT("gz20g") || Mode->CurrentZone == TEXT("gz1h")))
	{
		const auto Guests = UEICoopSessionSubsystem::Get(World)->GuestHeroes();
		AEIUnit* Hero = AEIPlayGameMode::MainHero(Mode);
		for (AEIUnit* Unit : Mode->Units)
		{
			if (!Unit || Unit->ScriptId != 666666 || !Unit->IsAlive() || !Hero || Guests.IsEmpty()) continue;
			auto* AI = Cast<AEIUnitAI>(Unit->GetController());
			if (!AI) break;
			AI->ScriptStop();
			AI->SetActorTickEnabled(false);
			Unit->PeaceSides.AddUnique(Hero->Side);
			Unit->PeaceSides.AddUnique(Guests[0]->Side);
			const FVector Spot = Guests[0]->GetActorLocation() + FVector(300, 0, 0);
			Unit->SetActorLocation(Spot, false, nullptr, ETeleportType::TeleportPhysics);
			Unit->SetLogicSpot(Spot);
			Unit->NoteLogicDrawn(Spot);
			Unit->SetScriptHidden(Rest == TEXT("hide"));
			Unit->SetFogged(false);
			Record(D, TEXT("curse_authored_id"), double(Unit->ScriptId));
			D.Report->SetBoolField(TEXT("curse_neutral"), !AI->IsHostile(Hero) && !AI->IsHostile(Guests[0]));
			return true;
		}
		Result = TEXT("missing living Curse or party");
		return true;
	}
	if (Cmd == TEXT("mapcount"))
	{
		auto* Local = World->GetFirstPlayerController();
		const auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		if (Hud) Record(D, Rest + TEXT("_map_hostile"), Hud->MapHostile);
		else Result = TEXT("missing minimap");
		return true;
	}
	if (Cmd == TEXT("sethour") && Mode)
	{
		// CL-160 pairs: the host's scene hour, as a script's SetTime would leave it.
		const float Hour = FCString::Atof(*Rest);
		UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Mode);
		if (!Script || Rest.IsEmpty() || Hour < 0.0f || Hour >= 24.0f) { Result = TEXT("bad hour"); return true; }
		Script->WorldHour = Hour;
		Result = TEXT("ok");
		return true;
	}
	if (Cmd != TEXT("partyexit") && Cmd != TEXT("confirmexit") && Cmd != TEXT("arrivalreport")) return false;
	auto* Local = World->GetFirstPlayerController();
	auto* Host = Cast<AEIPlayerController>(Local);
	const auto* Day = UEIDaylightSubsystem::Get(World);
	if (Cmd == TEXT("arrivalreport"))
	{
		const auto* Map = AEIMapActor::Find(World);
		const auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		const FString Prefix = Rest + TEXT("_");
		D.Report->SetStringField(Prefix + TEXT("zone"), Day ? UTF8_TO_TCHAR(Day->Zone.id.c_str()) : FString());
		D.Report->SetBoolField(Prefix + TEXT("terrain"), Map && Map->TerrainData() && Map->GetTerrainMaterial());
		D.Report->SetBoolField(Prefix + TEXT("field"), Hud && Hud->FieldWidgetsVisible());
		D.Report->SetBoolField(Prefix + TEXT("tactical_view"), Local && Cast<AEICameraPawn>(Local->GetViewTarget()));
		if (Local && Local->GetViewTarget())
		{
			FVector Eye;
			FRotator Rotation;
			Local->GetPlayerViewPoint(Eye, Rotation);
			const FVector Focus = Local->GetViewTarget()->GetActorLocation();
			const auto* Hero = OwnHero(World->GetGameInstance(), World);
			D.Report->SetStringField(Prefix + TEXT("eye"), Eye.ToString());
			D.Report->SetStringField(Prefix + TEXT("rotation"), Rotation.ToString());
			D.Report->SetStringField(Prefix + TEXT("focus"), Focus.ToString());
			D.Report->SetNumberField(Prefix + TEXT("eye_distance"), FVector::Distance(Eye, Focus));
			D.Report->SetBoolField(Prefix + TEXT("paused"), World->IsPaused());
			if (Hero)
			{
				D.Report->SetStringField(Prefix + TEXT("hero"), Hero->GetActorLocation().ToString());
				D.Report->SetNumberField(Prefix + TEXT("focus_distance"), FVector::Dist2D(Focus, Hero->GetActorLocation()));
			}
			if (const auto* Guest = Cast<AEICoopSessionPlayerController>(Local))
				D.Report->SetBoolField(Prefix + TEXT("inventory_ready"), Guest->GuestInventoryReady());
			if (const auto* Loading = UEILoadingScreen::Get(World))
				D.Report->SetBoolField(Prefix + TEXT("cover"), Loading->IsUp());
			if (Day) D.Report->SetNumberField(Prefix + TEXT("shown_hour"), Day->ShownHour);
		}
		D.Report->SetBoolField(Prefix + TEXT("ray_selector"), AEIRayShadows::Find(Local) != nullptr);
		for (TActorIterator<APostProcessVolume> It(World); It; ++It)
			if (It->bUnbound && It->Settings.bOverride_DynamicGlobalIlluminationMethod)
				D.Report->SetBoolField(Prefix + TEXT("raster"), It->Settings.DynamicGlobalIlluminationMethod == EDynamicGlobalIlluminationMethod::None);
		return true;
	}
	if (!Mode || !Host || !Day || !Mode->Map) { Result = TEXT("no campaign host"); return true; }
	if (Cmd == TEXT("confirmexit"))
	{
		if (Host->IsLeaveBoxUp()) Host->AnswerLeaveBox(true);
		else Result = TEXT("no exit confirmation");
		return true;
	}
	for (const auto& Exit : Day->Zone.exits)
	{
		if (!Exit.hasRemove || Exit.to != TCHAR_TO_UTF8(*Rest)) continue;
		const float X = (Exit.removeRect[0] + Exit.removeRect[2]) * .5f;
		const float Y = (Exit.removeRect[1] + Exit.removeRect[3]) * .5f;
		const FVector At(X * 100, -Y * 100, Mode->Map->HeightAtEI(X, Y) * 100);
		if (Host->OpenExitAt(At) < 0) { Result = TEXT("authored exit is closed"); return true; }
		TArray<AEIUnit*> Party = UEICoopSessionSubsystem::Get(World)->GuestHeroes();
		for (AEIUnit* Member : Mode->Party) Party.AddUnique(Member);
		for (AEIUnit* Unit : Party)
		{
			if (!Unit || !Unit->IsAlive()) continue;
			if (auto* AI = Cast<AEIUnitAI>(Unit->GetController())) AI->ScriptStop();
			Unit->SetActorLocation(At + FVector(0, 0, Unit->GetSimpleCollisionHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
		}
		Host->SelectOnly(AEIPlayGameMode::MainHero(Mode));
		Host->SmokeOrderMove(At, true);
		D.Report->SetStringField(Rest + TEXT("_from"), UTF8_TO_TCHAR(Day->Zone.id.c_str()));
		return true;
	}
	Result = TEXT("no authored exit");
	return true;
}

// "journal open|close": this process's journal; "report overlay:<label>": the chat and notice lines held and drawn,
// as overlay_<label>_lines and overlay_<label>_drawn (GitHub #191: none drawn under the journal, all back after).
// CL-25: a companion in the host's party and the guest's face strip (kept out of
// RunCommand's else-if chain, which MSVC caps at 128 nested blocks).
bool RunCompanionCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World, AEIPlayGameMode* Mode,
	AEICoopSessionPlayerController* PC, const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd == TEXT("groupretry"))
	{
		if (!Mode && PC)
		{
			const auto* View = PC->HUDView(PC->GuestOwnEntity());
			if (!View) { Result = TEXT("missing guest hero"); return true; }
			Record(D, Rest + TEXT("_x"), View->feet[0]);
			Record(D, Rest + TEXT("_y"), View->feet[1]);
			return true;
		}
		auto* Session = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr;
		const auto Guests = Session ? Session->ConnectedGuestHeroes() : TArray<AEIUnit*>();
		auto* Host = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr;
		auto* Hire = Mode ? Mode->PartyMerc(2) : nullptr;
		auto* Controller = World ? Cast<AEIPlayerController>(World->GetFirstPlayerController()) : nullptr;
		if (!Host || !Hire || !Controller || Guests.Num() != 1) { Result = TEXT("missing party"); return true; }
		auto* Hero = Guests[0];
		auto Place = [](AEIUnit* U, const FVector& At)
		{
			U->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
			U->SetLogicSpot(At);
			U->NoteLogicDrawn(At);
			if (auto* Grid = UEIGridNav::Get(U)) Grid->SyncPlacedUnit(U);
		};
		if (Rest == TEXT("setup"))
		{
			const FVector At = Hero->GetActorLocation();
			Record(D, TEXT("start_x"), At.X);
			Record(D, TEXT("start_y"), At.Y);
			Record(D, TEXT("start_z"), At.Z);
			CastChecked<AEIUnitAI>(Hire->GetController())->ScriptResetTarget();
			// A member waiting for its current action clip still owns the same walk.
			Hire->HoldActionAtLeast(30.f);
			Place(Hire, At + FVector(0,160,0));
			return true;
		}
		if (Rest == TEXT("begin"))
		{
			const FVector Start(D.Report->GetNumberField(TEXT("start_x")), D.Report->GetNumberField(TEXT("start_y")),
				D.Report->GetNumberField(TEXT("start_z")));
			auto* AI = CastChecked<AEIUnitAI>(Host->GetController());
			AI->ScriptResetTarget();
			// Reuse the cell the guest just walked out of; an arbitrary offset may sit inside scenery.
			Place(Host, Start);
			for (const FVector Offset : {FVector(800,0,0), FVector(0,800,0), FVector(-800,0,0), FVector(0,-800,0)})
			{
				EINavQuery::FPath Path;
				if (!EINavQuery::FindPath(AI, Host, Start, Start + Offset, {}, Path)
					|| FVector::Dist2D(Start, Path.End) < 200) continue;
				Controller->ApplyGroundSelection({Host}, Path.End, false, false, {}, 0);
				return true;
			}
			Result = TEXT("no walkable host control route");
			return true;
		}
		// Both paths are live now. Place the two obstructing bodies at the short leg
		// so network and planner timing cannot carry either beyond the six-metre check.
		const FVector Here = Hero->LogicLocation();
		const FVector SoloGoal = CastChecked<AEIUnitAI>(Host->GetController())->ScriptMoveGoal();
		Place(Host, Here + FVector(Here.X < SoloGoal.X ? -250.f : 250.f, 0, 0));
		Place(Hire, Here + FVector(0,250,0));
		Record(D, TEXT("party_distance"), FVector::Dist2D(Host->LogicLocation(), Here));
		Record(D, TEXT("hire_distance"), FVector::Dist2D(Hire->LogicLocation(), Here));
		D.Report->SetBoolField(TEXT("hire_ordered"), CastChecked<AEIUnitAI>(Hire->GetController())->IsOrdered());
		for (AEIUnit* U : {Host, Hero})
		{
			const FString Label = U == Host ? TEXT("solo") : TEXT("group");
			auto* AI = CastChecked<AEIUnitAI>(U->GetController());
			auto* Path = CastChecked<UEIPathFollowingComponent>(AI->GetPathFollowingComponent());
			Record(D, Label + TEXT("_remaining"), FVector::Dist2D(U->GetActorLocation(), AI->ScriptMoveGoal()));
			D.Report->SetBoolField(Label + TEXT("_walking"), Path->GetStatus() == EPathFollowingStatus::Moving);
			const int32 Before = AI->GroupMoveRetries;
			Path->FinishGridMove(true);
			Record(D, Label + TEXT("_retries"), AI->GroupMoveRetries - Before);
			D.Report->SetBoolField(Label + TEXT("_ordered"), AI->IsOrdered());
		}
		return true;
	}
	if (Cmd == TEXT("swarmfollow"))
	{
		if (!Mode && PC)
		{
			Record(D, Rest + TEXT("_acks"), PC->GuestAcks);
			return true;
		}
		auto* Session = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr;
		const auto Guests = Session ? Session->ConnectedGuestHeroes() : TArray<AEIUnit*>();
		auto* Host = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr;
		auto* Hire = Mode ? Mode->PartyMerc(2) : nullptr;
		if (!Host || !Hire || Guests.Num() != 1) { Result = TEXT("missing parties"); return true; }
		auto* Leader = Guests[0];
		auto* Follower = Rest == TEXT("foreign") ? Host : Hire;
		auto* LeadAI = CastChecked<AEIUnitAI>(Leader->GetController());
		auto* FollowAI = CastChecked<AEIUnitAI>(Follower->GetController());
		for (AEIUnit* Unit : {Host, Hire, Leader}) CastChecked<AEIUnitAI>(Unit->GetController())->ScriptResetTarget();
		const FVector Start = Leader->GetActorLocation();
		const FVector Goal = Start + FVector(600, 0, 0);
		LeadAI->OrderSwarm(Goal, Goal, false);
		constexpr float Step = ei::play::LogicTick + .001f;
		static_cast<AActor*>(LeadAI)->Tick(Step);  // AEIUnitAI::Tick is protected; same virtual call
		D.Report->SetBoolField(Rest + TEXT("_walking"), LeadAI->IsSwarming());
		const int32 Before = LeadAI->SwarmWaits;
		const int32 Sent = Session->GuestAcksSent;
		const FVector Previous = Follower->GetActorLocation();
		auto Place = [&](const FVector& At)
		{
			Follower->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
			if (auto* Grid = UEIGridNav::Get(Follower)) Grid->SyncPlacedUnit(Follower);
			Follower->SetLogicSpot(At);
			Follower->NoteLogicDrawn(At);
		};
		Place(Start + FVector(-1500, 0, 0));
		FollowAI->OrderFollow(Leader);
		static_cast<AActor*>(LeadAI)->Tick(Step);  // AEIUnitAI::Tick is protected; same virtual call
		Record(D, Rest + TEXT("_waits"), LeadAI->SwarmWaits - Before);
		Record(D, Rest + TEXT("_sent"), Session->GuestAcksSent - Sent);
		D.Report->SetBoolField(Rest + TEXT("_following"), FollowAI->PartyLeaderUnit() == Leader);
		FollowAI->ScriptResetTarget();
		LeadAI->ScriptResetTarget();
		Place(Previous);
		return true;
	}
	if ((Cmd == TEXT("lmp_roster") || Cmd == TEXT("party_sight")) && Mode)
	{
		auto* Script = UEIScriptSubsystem::Get(World);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto Guests = Session ? Session->ConnectedGuestHeroes() : TArray<AEIUnit*>();
		const auto* Host = AEIPlayGameMode::MainHero(Mode);
		if (!Script || !Host || Guests.Num() != 1) { Result = TEXT("missing party"); return true; }
		const int32 Seat = Session->SeatOfOwner(Session->HeroOwner(Guests[0]));
		Record(D, Rest + TEXT("_seat"), Seat);
		auto Read = [&](const FString& Name, const FString& Expression)
		{
			double Value = 0;
			if (Script->RecordedEval(Expression, true, Value, Result)) Record(D, Rest + TEXT("_") + Name, Value);
		};
		if (Cmd == TEXT("party_sight"))
		{
			const FString HostBody = FString::Printf(TEXT("GetObjectByID(\"%lld\")"), int64(Host->ScriptId));
			const FString GuestBody = FString::Printf(TEXT("GetObjectByID(\"%lld\")"), int64(Guests[0]->ScriptId));
			D.Report->SetBoolField(Rest + TEXT("_distinct_bodies"), Host->ScriptId != Guests[0]->ScriptId
				&& Script->FindScriptUnit(Host->ScriptId) == Host && Script->FindScriptUnit(Guests[0]->ScriptId) == Guests[0]);
			for (const int32 Player : {0, Seat, 99})
			{
				const FString Sight = FString::Printf(TEXT("PlayerSee(%d)"), Player);
				const FString Prefix = FString::FromInt(Player);
				Read(Prefix + TEXT("_count"), TEXT("GroupSize(") + Sight + TEXT(")"));
				Read(Prefix + TEXT("_host"), TEXT("GroupHas(") + Sight + TEXT(",") + HostBody + TEXT(")"));
				Read(Prefix + TEXT("_guest"), TEXT("GroupHas(") + Sight + TEXT(",") + GuestBody + TEXT(")"));
				Read(Prefix + TEXT("_sees_hire"), FString::Printf(TEXT("GroupHas(%s,GetUnitOfPlayer(%d,1))"), *Sight, Seat));
			}
			Read(TEXT("host_notices_guest"), TEXT("GroupHas(UnitSee(") + HostBody + TEXT("),") + GuestBody + TEXT(")"));
			Read(TEXT("guest_notices_host"), TEXT("GroupHas(UnitSee(") + GuestBody + TEXT("),") + HostBody + TEXT(")"));
			Read(TEXT("shared_count"), FString::Printf(TEXT("GroupSize(GroupCross(PlayerSee(0),PlayerSee(%d)))"), Seat));
			return true;
		}
		for (const int32 Player : {0, Seat, 99})
		{
			const FString Member = FString::Printf(TEXT("GetUnitOfPlayer(%d,0)"), Player);
			const FString Prefix = FString::FromInt(Player);
			Read(Prefix + TEXT("_alive"), TEXT("IsAlive(") + Member + TEXT(")"));
			Read(Prefix + TEXT("_mercs"), FString::Printf(TEXT("GetMercsNumber(%d)"), Player));
			Read(Prefix + TEXT("_hire_alive"), FString::Printf(TEXT("IsAlive(GetUnitOfPlayer(%d,1))"), Player));
			Read(Prefix + TEXT("_hire_dead"), FString::Printf(TEXT("IsDead(GetUnitOfPlayer(%d,1))"), Player));
			if (Player == 99) continue;
			const FVector P = (Player == 0 ? Host : Guests[0])->GetActorLocation();
			Record(D, Rest + TEXT("_") + Prefix + TEXT("_actual_x"), P.X / 100.);
			Record(D, Rest + TEXT("_") + Prefix + TEXT("_actual_y"), -P.Y / 100.);
			Read(Prefix + TEXT("_x"), TEXT("GetX(") + Member + TEXT(")"));
			Read(Prefix + TEXT("_y"), TEXT("GetY(") + Member + TEXT(")"));
		}
		Read(TEXT("same"), FString::Printf(TEXT("IsEqual(GetUnitOfPlayer(0,0),GetUnitOfPlayer(%d,0))"), Seat));
		return true;
	}
	if (Cmd == TEXT("dragonhate"))
	{
		constexpr auto Quest = "q.gz3g.q0g.1";
		auto* Script = UEIScriptSubsystem::Get(World);
		if (!Script) { Result = TEXT("missing campaign script subsystem"); return true; }
		if (!Mode)
		{
			if (PC) Record(D, Rest + TEXT("_quest"), Script->Var(Quest));
			return true;
		}
		auto* Victim = Script->FindScriptUnit(702);
		auto* Other = Script->FindScriptUnit(1884);
		double DragonId = 0;
		if (!Script->RecordedEval(TEXT("GetObjectID(DgunDragon)"), true, DragonId, Result)) return true;
		Record(D, Rest + TEXT("_dragon_id"), DragonId);
		const auto Guests = UEICoopSessionSubsystem::Get(World)->GuestHeroes();
		auto* Hero = AEIPlayGameMode::MainHero(Mode);
		if (!Hero || Guests.IsEmpty() || !Victim || !Other || DragonId != 1873 || !Mode->Map)
		{ Result = TEXT("missing starting-zone dragon, peasants or co-op heroes"); return true; }
		auto* AI = CastChecked<AEIUnitAI>(Victim->GetController());
		if (Rest == TEXT("neutral"))
		{
			Mode->Map->SetRelation(Victim->Side, 0, 1);
			// The villagers start within the dragon trigger's radius. Move them out
			// before provoking one, so only its later approach can fire that trigger.
			int32 X = 95;
			for (const int32 Id : {702, 1884, 699})
			{
				const FString Place = FString::Printf(TEXT("SetCPFast(GetObject(%d),%d,120,0)"), Id, X);
				double Ignored = 0;
				if (!Script->RecordedEval(Place, false, Ignored, Result)) return true;
				X += 2;
			}
		}
		if (Rest == TEXT("provoked")) AI->HateAttacker(Guests[0]);
		if (Rest == TEXT("peace"))
		{
			Mode->Map->SetRelation(Victim->Side, 0, 2);
			Victim->PeaceSides.AddUnique(0);
		}
		if (Rest == TEXT("approach"))
		{
			Mode->Map->SetRelation(Victim->Side, 0, 1);
			Victim->PeaceSides.Remove(0);
			// Satisfy VCheck#0#137's distance condition through the authored placement command.
			double Ignored = 0;
			if (!Script->RecordedEval(TEXT("SetCPFast(GetObject(702), GetX(DgunDragon), GetY(DgunDragon), 0)"), false, Ignored, Result)) return true;
		}
		for (const auto& Query : {TPair<FString,FString>(TEXT("victim"), TEXT("IsEnemy(GetObject(702),0)")),
			TPair<FString,FString>(TEXT("other"), TEXT("IsEnemy(GetObject(1884),0)")),
			TPair<FString,FString>(TEXT("group"), TEXT("Any(i,Peasans,IsEnemy(i,0))")),
			TPair<FString,FString>(TEXT("near"), TEXT("Any(i,Peasans,IsLess(DistanceUnitUnit(i,DgunDragon),12))"))})
		{
			double Number = 0;
			if (!Script->RecordedEval(Query.Value, true, Number, Result)) return true;
			Record(D, Rest + TEXT("_") + Query.Key, Number);
		}
		D.Report->SetBoolField(Rest + TEXT("_vs_host"), AI->IsHostile(Hero));
		D.Report->SetBoolField(Rest + TEXT("_vs_guest"), AI->IsHostile(Guests[0]));
		Record(D, Rest + TEXT("_quest"), Script->Var(Quest));
		return true;
	}
	if (Cmd == TEXT("partyhate"))
	{
		if (Mode)
		{
			const auto Guests = UEICoopSessionSubsystem::Get(World)->GuestHeroes();
			auto* Guest = Guests.IsEmpty() ? nullptr : Guests[0];
			auto* Host = AEIPlayGameMode::MainHero(Mode);
			auto* HostHire = Mode->PartyMerc(1);
			auto* GuestHire = Mode->PartyMerc(2);
			auto* Target = D.PanelSubject.Get();
			if (!Host || !Guest || !HostHire || !GuestHire || !Target || !Mode->Map)
			{ Result = TEXT("missing co-op party or neutral subject"); return true; }
			if (Rest == TEXT("neutral"))
			{
				Target->SetSide(23);
				Target->HP = Target->Stats.MaxHP = 10000.f;
				Target->SetLogicSpot(Target->GetActorLocation());
				Target->NoteLogicDrawn(Target->GetActorLocation());
				// CL-441: the picked enemy may already be fighting a party member. A calm neutral strikes no one, or each
				// blow gives the struck party the target's side (and the claim trade carries it to every friend nearby).
				auto* TargetAI = CastChecked<AEIUnitAI>(Target->GetController());
				TargetAI->ScriptResetTarget();
				TargetAI->ScriptStop();
				for (auto* Unit : {Host, HostHire, Guest, GuestHire})
				{
					Unit->bAggressive = false;
					// Nor does the party go on striking it (each blow would make it strike back).
					auto* AI = CastChecked<AEIUnitAI>(Unit->GetController());
					AI->ScriptResetTarget();
					AI->ScriptStop();
					Mode->Map->SetRelation(Unit->Side, Target->Side, 1);
					Mode->Map->SetRelation(Target->Side, Unit->Side, 1);
				}
				// No personal hate or waiting claim from the fight before survives into the check. The scenario runs this
				// stage twice, so a swing already under way when the first one stopped the fight lands before the second.
				if (auto* Net = UEIHostilitySubsystem::Get(World))
					for (auto* Unit : {Host, HostHire, Guest, GuestHire, Target}) Net->NewFaction(Unit);
			}
			if (Rest == TEXT("automatic"))
			{
				// Give all four eligible observers the same sighting before the ordinary party AI reacts.
				// The target is fighting the guest; a calm neutral is not an automatic combat candidate.
				auto* EnemyAI = CastChecked<AEIUnitAI>(Target->GetController());
				EnemyAI->SetMotivations(1, 0, false);
				// CL-443: it hates the guest it noticed, as an attacker does. A script's Attack on a unit it does not hate
				// leaves it out of Aggression for every party (InAggression, the original's 0x5d4170; CL-153).
				EnemyAI->HateAttacker(Guest);
				EnemyAI->RestoreNoticed(Guest);
				EnemyAI->OrderAttack(Guest);
				int32 Index = 0;
				const FVector Offset[] = {FVector(100, 0, 0), FVector(-100, 0, 0), FVector(0, 100, 0), FVector(0, -100, 0)};
				for (auto* Member : {Host, HostHire, Guest, GuestHire})
				{
					const FVector At = Target->GetActorLocation() + Offset[Index++];
					Member->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
					Member->SetLogicSpot(At);
					Member->NoteLogicDrawn(At);
					Member->bAggressive = true;
					auto* AI = CastChecked<AEIUnitAI>(Member->GetController());
					AI->ScriptResetTarget();
					AI->RestoreNoticed(Target);
				}
			}
			if (Rest == TEXT("provoked") || Rest == TEXT("automatic"))
			{
				// CL-441: what the host's party already held before the guest's hate.
				D.Report->SetBoolField(Rest + TEXT("_before_host_mask"), CastChecked<AEIUnitAI>(Host->GetController())->HatesSide(Target->Side));
				D.Report->SetBoolField(Rest + TEXT("_before_guest_mask"), CastChecked<AEIUnitAI>(Guest->GetController())->HatesSide(Target->Side));
				CastChecked<AEIUnitAI>(Guest->GetController())->HateAttacker(Target);
			}
			if (Rest == TEXT("call_setup") || Rest == TEXT("call_reset"))
			{
				// Keep the target calm and both parties in calling range, irrespective of faction hate.
				Target->Body = {};
				CastChecked<AEIUnitAI>(Target->GetController())->SetMotivations(4, 0, false);
				const FVector Offset[] = {FVector(125, 0, 0), FVector(-125, 0, 0), FVector(0, 125, 0), FVector(0, -125, 0)};
				int32 Index = 0;
				for (auto* Member : {Host, HostHire, Guest, GuestHire})
				{
					Mode->Map->SetRelation(Member->Side, Target->Side, 2);
					auto* AI = CastChecked<AEIUnitAI>(Member->GetController());
					// A player's attack order holds its target until a walk order (game.exe CommandAttack 0x5d3c30,
					// released by CommandWalk 0x5d39e0; ACC-9bf084d): a script stop does not end it. The reset gives
					// the player's walk first, so the host's first call does not carry over (CL-116), then stops it.
					AI->OrderMove(Member->GetActorLocation(), false);
					AI->ScriptResetTarget();
					AI->ScriptStop();
					const FVector At = Target->GetActorLocation() + Offset[Index++];
					Member->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
					if (auto* Grid = UEIGridNav::Get(Member)) Grid->SyncPlacedUnit(Member);
					Member->SetLogicSpot(At);
					Member->NoteLogicDrawn(At);
					Member->bAggressive = true;
				}
			}
			if (Rest == TEXT("host_orders"))
				AEIPlayerController::IssueAttackOrder(*Host, *CastChecked<AEIUnitAI>(Host->GetController()), *Target, -1, false, true);
			auto Read = [&](AEIUnit* Unit, const TCHAR* Name)
			{
				auto* AI = CastChecked<AEIUnitAI>(Unit->GetController());
				const FString Prefix = Rest + TEXT("_") + Name;
				D.Report->SetBoolField(Prefix + TEXT("_mask"), AI->HatesSide(Target->Side));
				D.Report->SetBoolField(Prefix + TEXT("_attack"), EICoopCommand::UnitClick(World, Target, Unit, EICoopCommand::Commander(Unit)).hostile);
				D.Report->SetBoolField(Prefix + TEXT("_target"), AI->CurrentTarget() == Target);
				D.Report->SetBoolField(Prefix + TEXT("_commanded"), AI->CommandedTargetUnit() == Target);
				D.Report->SetStringField(Prefix + TEXT("_state"), AI->StateName());
				Record(D, Prefix + TEXT("_calls"), AI->PartyCallJoins);
				// CL-441: the hostility owner each unit shares its personal mask with (Hostility::hate partyOwner).
				Record(D, Prefix + TEXT("_owner"), double(EICoopCommand::Commander(Unit)));
			};
			Read(Host, TEXT("host"));
			Read(HostHire, TEXT("host_hire"));
			Read(Guest, TEXT("guest"));
			Read(GuestHire, TEXT("guest_hire"));
			// CL-441: which other units hold the target's side, so a hate that arrives without the provocation is traced.
			TArray<TSharedPtr<FJsonValue>> Haters;
			for (TActorIterator<AEIUnit> It(World); It; ++It)
				if (auto* AI = Cast<AEIUnitAI>(It->GetController()); AI && *It != Target && AI->HatesSide(Target->Side))
					Haters.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s side %d player %d at %.0f m"), *It->Prototype,
						It->Side, It->bPlayerUnit ? 1 : 0, FVector::Dist2D(It->GetActorLocation(), Target->GetActorLocation()) / 100.0)));
			D.Report->SetArrayField(Rest + TEXT("_haters"), Haters);
			D.Report->SetNumberField(Rest + TEXT("_target_side"), Target->Side);
			if (const auto* TargetAI = Cast<AEIUnitAI>(Target->GetController()))
				D.Report->SetStringField(Rest + TEXT("_target_fights"), TargetAI->CurrentTarget() ? TargetAI->CurrentTarget()->Prototype : FString());
		}
		else if (PC)
		{
			if (Rest == TEXT("neutral")) D.PanelTarget = PickEntity(D, UEICoopFrontend::Get(World), TEXT("chat"), PC);
			if (Rest == TEXT("select_caller"))
			{
				const auto& Hires = PC->GuestRecord().FollowerEntities;
				if (Hires.IsEmpty() || !PC->SelectHUD(Hires[0])) { Result = TEXT("guest hire unavailable"); return true; }
			}
			const auto* View = PC->HUDView(D.PanelTarget);
			D.Report->SetBoolField(Rest + TEXT("_visible"), View && View->alive && View->visible);
			D.Report->SetBoolField(Rest + TEXT("_attack_cursor"), PC->HUDContextCursor(D.PanelTarget) == ei::cursor::Attack);
		}
		return true;
	}
	if (Cmd == TEXT("blockedfollow") && Mode)
	{
		AEIUnit* Hire = Mode->PartyMerc(2);
		auto* AI = Hire ? Cast<AEIUnitAI>(Hire->GetController()) : nullptr;
		const auto Guests = UEICoopSessionSubsystem::Get(World)->GuestHeroes();
		if (!AI || Guests.IsEmpty()) { Result = TEXT("missing guest party"); return true; }
		if (Rest == TEXT("start"))
		{
			AI->ScriptResetTarget();
			Hire->bScriptBlocked = true;
		}
		D.Report->SetBoolField(Rest + TEXT("_blocked"), Hire->bScriptBlocked);
		D.Report->SetBoolField(Rest + TEXT("_follows_guest"), AI->PartyLeaderUnit() == Guests[0]);
		D.Report->SetBoolField(Rest + TEXT("_own_follow"), AI->FollowsOwnPartyLeader(Guests[0]));
		if (Rest == TEXT("formation"))
		{
			AEIUnit* Host = AEIPlayGameMode::MainHero(Mode);
			AI->OrderFollow(Host);
			D.Report->SetBoolField(TEXT("foreign_follow_set"), Host && AI->PartyLeaderUnit() == Host);
			D.Report->SetBoolField(TEXT("foreign_follow_grace"), AI->FollowsOwnPartyLeader(Host));
			AI->OrderFollow(Guests[0]);
		}
		// A second Follow must reach the authority even with the first order cleared.
		if (Rest == TEXT("explicit")) AI->ScriptResetTarget();
		return true;
	}
	if (Cmd == TEXT("groupenemy") && Mode && D.PanelSubject.IsValid())
	{
		const auto Guests = UEICoopSessionSubsystem::Get(World)->GuestHeroes();
		if (Guests.IsEmpty() || !Mode->Map) { Result = TEXT("missing guest hero or map"); return true; }
		auto* Enemy = D.PanelSubject.Get();
		auto* Hero = Guests[0];
		auto* AI = Cast<AEIUnitAI>(Hero->GetController());
		auto* Marks = AEIOrderMarks::Find(World);
		if (!AI || !Marks) { Result = TEXT("missing attacker or path preview"); return true; }
		Enemy->Body = {};
		Enemy->HP = Enemy->Stats.MaxHP = 10000.f;
		// An in-range attack correctly draws only its target. Pick a reachable approach
		// that the campaign would show as a dotted path for this imported weapon.
		const float Reach = AI->OrderReach(Enemy);
		for (const FVector Direction : {FVector::ForwardVector, FVector::RightVector, -FVector::ForwardVector, -FVector::RightVector})
		{
			FVector At = Hero->GetActorLocation() + Direction * (Reach + 700.f);
			At.Z = Mode->Map->HeightAtEI(At.X / 100., -At.Y / 100.) * 100. + Enemy->GetSimpleCollisionHalfHeight();
			FEIOrderNotice Preview;
			if (!Marks->BuildOrder(Hero, At, ei::marks::Attack, Reach, Preview) || Preview.Ticks.IsEmpty() || Preview.bCross) continue;
			Enemy->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
			Enemy->SetLogicSpot(At);
			Enemy->NoteLogicDrawn(At);
			Record(D, TEXT("expected_hero_path_dots"), Preview.Ticks.Num());
			return true;
		}
		Result = TEXT("no reachable target beyond weapon range");
		return true;
	}
	if (Cmd == TEXT("groupmarks") && PC)
	{
		const auto* Fx = AEIParticles::Find(PC);
		if (!Fx) { Result = TEXT("missing order particles"); return true; }
		Record(D, Rest + TEXT("_marks"), Fx->OrderMarks);
		Record(D, Rest + TEXT("_paths"), PC->PresentedOrderPaths());
		Record(D, Rest + TEXT("_follow_orders"), PC->GuestFollowOrders);
		return true;
	}
	if (Cmd == TEXT("grouporder") && PC)
	{
		const auto& Followers = PC->GuestRecord().FollowerEntities;
		const int64 Hero = PC->GuestOwnEntity();
		const bool Swarm = Rest == TEXT("swarm");
		const auto* View = PC->HUDView(Hero);
		if (!View || Followers.IsEmpty() || !PC->SelectHUD(Swarm ? Followers[0] : Hero)
			|| !PC->SelectHUD(Swarm ? Hero : Followers[0], true))
		{ Result = TEXT("could not select the guest party"); return true; }
		const float Distance = Rest == TEXT("far") ? 2000.f : (Swarm ? -600.f : 600.f);
		PC->GuestRingGround = FVector(View->feet[0] + Distance, View->feet[1], View->feet[2]);
		Record(D, Rest + TEXT("_x"), PC->GuestRingGround.X);
		Record(D, Rest + TEXT("_y"), PC->GuestRingGround.Y);
		PC->RingPick(TEXT("ring"), Swarm ? EIGamepadRing::RingSwarmMove : EIGamepadRing::RingRun);
		return true;
	}
	if (Cmd == TEXT("hostgroupmove") && Mode)
	{
		// CL-389: the host's own selection (its leader and its own companion) moved by the ring's Run through the shared
		// RingPick, which reaches GroundGroup / GroundMemberOrder as a guest's MoveGroup does; TAG_hero / TAG_merc goals.
		auto* Host = Cast<AEIPlayerController>(World->GetFirstPlayerController());
		AEIUnit* Hero = AEIPlayGameMode::MainHero(Mode);
		AEIUnit* Merc = Mode->PartyMerc(1);
		if (!Host || !Hero || !Merc) { Result = TEXT("missing host party"); return true; }
		Host->SelectOnly(Hero);
		Host->SelectAllTouch();
		D.Report->SetNumberField(Rest + TEXT("_selected"), Host->Selection().Num());
		Host->FieldPadOpenRing(Hero->GetActorForwardVector().GetSafeNormal2D());
		Host->RingPick(TEXT("ring"), EIGamepadRing::RingRun);
		for (AEIUnit* Unit : {Hero, Merc})
			if (const auto* AI = Cast<AEIUnitAI>(Unit->GetController()))
			{
				const FString Prefix = Rest + (Unit == Merc ? TEXT("_merc") : TEXT("_hero"));
				Record(D, Prefix + TEXT("_x"), AI->ScriptMoveGoal().X);
				Record(D, Prefix + TEXT("_y"), AI->ScriptMoveGoal().Y);
				Record(D, Prefix + TEXT("_from_x"), Unit->GetActorLocation().X);
				Record(D, Prefix + TEXT("_from_y"), Unit->GetActorLocation().Y);
			}
		return true;
	}
	if (Cmd == TEXT("groupgoals") && Mode)
	{
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		auto* Merc = Mode->PartyMerc(2);
		if (Guests.IsEmpty() || !Merc) { Result = TEXT("missing guest party"); return true; }
		for (auto* Unit : {Guests[0], Merc})
		{
			auto* AI = Cast<AEIUnitAI>(Unit->GetController());
			if (!AI) { Result = TEXT("missing unit controller"); return true; }
			const FString Prefix = Rest + (Unit == Merc ? TEXT("_merc") : TEXT("_hero"));
			if (Rest == TEXT("attack"))
			{
				D.Report->SetBoolField(Prefix, D.PanelSubject.IsValid() && AI->CurrentTarget()==D.PanelSubject.Get());
				continue;
			}
			Record(D, Prefix + TEXT("_x"), AI->ScriptMoveGoal().X);
			Record(D, Prefix + TEXT("_y"), AI->ScriptMoveGoal().Y);
			if (Rest == TEXT("swarm"))
			{
				Unit->bAggressive = false;
				AI->ScriptStop();
			}
		}
		return true;
	}
	if (Cmd == TEXT("hoverpart") && PC)
	{
		if (Rest == TEXT("again"))
		{
			double X, Y;
			if (!D.Report->TryGetNumberField(TEXT("hoverpart_x"), X) || !D.Report->TryGetNumberField(TEXT("hoverpart_y"), Y))
				Result = TEXT("no prior part under cursor");
			else
			{
				PC->SetMouseLocation(FMath::RoundToInt(X), FMath::RoundToInt(Y));
				SlateMove(Instance, FVector2D(X, Y));
			}
			return true;
		}
		const int64 Id = PickEntity(D, UEICoopFrontend::Get(World), Rest, PC);
		const AActor* Actor = PC->HUDSubject(Id);
		auto* Figure = Actor ? Actor->FindComponentByClass<UEIFigureComponent>() : nullptr;
		TArray<TPair<FBox, FTransform>> Parts;
		if (Figure) Figure->ShownPartBoxes(Parts);
		Record(D, TEXT("hoverpart_entity"), double(Id));
		Record(D, TEXT("hoverpart_count"), Parts.Num());
		Result = TEXT("no pickable part");
		for (const auto& Part : Parts)
		{
			FVector2D Pixel;
			if (!PC->ProjectWorldLocationToScreen(Part.Value.TransformPosition(Part.Key.GetCenter()), Pixel)
				|| !Id || PC->HUDUnitAt(Pixel.X, Pixel.Y, int64(PC->FieldPointerPickSkip())) != Id) continue;  // the cursor's (CL-459)
			PC->SetMouseLocation(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
			SlateMove(Instance, Pixel);
			Record(D, TEXT("hoverpart_x"), Pixel.X);
			Record(D, TEXT("hoverpart_y"), Pixel.Y);
			Result = TEXT("ok");
			break;
		}
		return true;
	}
	if (Cmd == TEXT("hoverunit") && PC)
	{
		FVector2D Pixel(20, 20);
		if (Rest != TEXT("off") && !UnitPixel(PC, PC->HUDSubject(PickEntity(D, UEICoopFrontend::Get(World), Rest, PC)), Pixel))
			Result = TEXT("off screen");
		else
		{
			PC->SetMouseLocation(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
			SlateMove(Instance, Pixel);
		}
		return true;
	}
	if (Cmd == TEXT("revivereport") && PC)
	{
		if (const auto* Hud = Cast<AEIHUD>(PC->GetHUD()))
		{
			float X = 0, Y = 0;
			PC->GetMousePosition(X, Y);
			Record(D, Rest + TEXT("_mouse_x"), X);
			Record(D, Rest + TEXT("_mouse_y"), Y);
			D.Report->SetStringField(Rest + TEXT("_prompt"), Hud->ReviveLabel);
			Record(D, Rest + TEXT("_hover"), double(PC->HUDUnderCursor()));
			Record(D, Rest + TEXT("_bars_max"), Hud->ReviveBarsMax);
		}
		return true;
	}
	if (Cmd == TEXT("stall"))
	{
		// "stall S": one frame S seconds long, as a screenshot or a load hitch makes (the world
		// clamps its DeltaSeconds to MaxUndilatedFrameTime; real time goes on).
		FPlatformProcess::Sleep(FMath::Clamp(FCString::Atof(*Rest), 0.0f, 5.0f));
		return true;
	}
	if (Cmd == TEXT("approach") && PC)
	{
		// "approach SPEC M": the guest's hero walks toward a unit and stops M metres short, as
		// a player does to bring a foe into sight (units show within the party's perception
		// reach since GitHub #128, not out to the server's send radius).
		FString Spec, Metres;
		if (!Rest.Split(TEXT(" "), &Spec, &Metres)) {Spec = Rest;Metres = TEXT("8");}
		const int64 Self = OwnHeroEntity(PC);
		const AActor* Hero = PC->HUDSubject(Self);
		const int64 Target = Spec == TEXT("nearest") ? NearestProbeUnit(PC, ENearProbe::Approach).Entity : PickEntity(D, nullptr, Spec, PC);
		const AActor* Unit = PC->HUDSubject(Target);
		if (!Hero || !Unit) {Result = TEXT("no unit");return true;}
		const FVector From = Hero->GetActorLocation(), To = Unit->GetActorLocation();
		const double Short = FMath::Max(0.0, FCString::Atod(*Metres)) * 100;
		const double Length = FVector::Dist2D(From, To);
		const FVector Goal = Length > Short ? To + (From - To).GetSafeNormal2D() * Short : From;
		PC->SelectHUD(Self);
		ei::coop::Command Command;
		Command.action = ei::coop::Action::Move;
		Command.actor = uint64(Self);
		Command.x = Goal.X / 100;
		Command.y = -Goal.Y / 100;
		Command.run = true;
		if (!PC->SubmitHUD(Command)) Result = TEXT("refused");
		return true;
	}
	if (Cmd == TEXT("hostrevivereport") && Mode)
	{
		// CL-330: Game.revive_target (ReviveTarget, the rule every seat runs) on the host for its fallen companion and its
		// living leader, and the revive label, beside the guest's revivereport.
		auto* Host = Cast<AEIPlayerController>(World->GetFirstPlayerController());
		AEIUnit* Fallen = nullptr;
		for (AEIUnit* U : Mode->Party) if (U && !U->IsAlive() && U->MercNumber >= 0) {Fallen = U; break;}
		if (!Host || !Fallen) { Result = TEXT("no fallen companion"); return true; }
		// "hostrevivereport TAG [say]"; say: then name the body in the chat (as downmerc does), for the guest's turn.
		TArray<FString> Args;
		Rest.ParseIntoArrayWS(Args);
		const FString Tag = Args.IsEmpty() ? FString(TEXT("host")) : Args[0];
		// The shared rule asked about the body itself (the one desktop cursor both seats share cannot be the host's
		// alone), and the label the host's HUD draws for its target (EIRevive.cpp: RevivePrompt of its ReadNative).
		AEIUnit* Target = Host->ReviveTarget(Fallen);
		D.Report->SetStringField(Tag + TEXT("_prompt"), Target
			? EIUnitView::RevivePrompt(EIUnitView::ReadNative(*Target, {}, Target->ReadNameSource(), true), Host->GetHUD()) : FString());
		D.Report->SetBoolField(Tag + TEXT("_target_fallen"), Target == Fallen);
		D.Report->SetBoolField(Tag + TEXT("_alive_refused"), Host->ReviveTarget(AEIPlayGameMode::MainHero(Mode)) == nullptr);
		if (Args.Num() > 1 && Args[1] == TEXT("say"))
			if (auto* Session = UEICoopSessionSubsystem::Get(World))
				Session->HostSay(FString::Printf(TEXT("fallen companion %lld"), Session->EntityOf(Fallen)));
		return true;
	}
	if ((Cmd == TEXT("hiremerc") || Cmd == TEXT("hurtmerc") || Cmd == TEXT("placeguesthire") || Cmd == TEXT("downmerc") || Cmd == TEXT("mercreport")) && Mode)
	{
		// CL-25: a companion in the host's party. "hiremerc N" hires companion N as the
		// story would; "hurtmerc F" leaves it at F of its health; "mercreport NAME".
		if (Cmd == TEXT("hiremerc"))
		{
			TArray<FString> Args;
			Rest.ParseIntoArrayWS(Args);
			if (Args.IsEmpty() || !Mode->HireMerc(FCString::Atoi(*Args[0]), Args.Num() > 1 ? FCString::Atoi64(*Args[1]) : 0)) Result = TEXT("not hired");
		}
		AEIUnit* Merc = nullptr;
		for (AEIUnit* U : Mode->Party) if (U && U->IsAlive() && U->MercNumber >= 0) {Merc = U;break;}
		if (!Merc) {if (Result.IsEmpty() || Result == TEXT("ok")) Result = TEXT("no companion");}
		else if (Cmd == TEXT("placeguesthire"))
		{
			auto* Session = UEICoopSessionSubsystem::Get(World);
			const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			if (Guests.IsEmpty() || !Session->FollowersOf(1).Contains(Merc)) { Result = TEXT("missing guest companion"); return true; }
			// Some village recruits are hidden by the arrival script. This fixture needs a companion on the field.
			Merc->SetActorLocation(Guests[0]->GetActorLocation() + FVector(0, 120, 0));
			Merc->SetScriptHidden(false);
			Merc->SetFogged(false);
		}
		else if (Cmd == TEXT("downmerc"))
		{
			auto* Session = UEICoopSessionSubsystem::Get(World);
			const auto Guests = Session->GuestHeroes();
			if (Guests.IsEmpty()) { Result = TEXT("no guest"); return true; }
			const FVector Offset(270, 0, 0);
			Merc->SetActorLocation(Guests[0]->GetActorLocation() + Offset);
			Merc->Kill(ei::anim::BlowSide::Front);
			const int64 Id = Session->EntityOf(Merc);
			Record(D, TEXT("fallen_entity"), double(Id));
			// "downmerc quiet": the body falls unannounced (hostrevivereport TAG say names it later).
			if (Rest != TEXT("quiet")) Session->HostSay(FString::Printf(TEXT("fallen companion %lld"), Id));
		}
		else if (Cmd == TEXT("hurtmerc")) Merc->HP = FMath::Max(1.0f, Merc->HP * FCString::Atof(*Rest));
		else if (Cmd == TEXT("mercreport"))
		{
			D.Report->SetNumberField(Rest + TEXT("_merc_hp"), Merc->HP);
			if (const auto* AI = Cast<AEIUnitAI>(Merc->GetController())) Record(D, Rest + TEXT("_merc_moves"), AI->MoveOrderSerial());
			D.Report->SetStringField(Rest + TEXT("_merc_name"), Merc->MobName);
			if (auto* Session = UEICoopSessionSubsystem::Get(World)) D.Report->SetNumberField(Rest + TEXT("_merc_entity"), double(Session->EntityOf(Merc)));
		}
		return true;
	}
	if (Cmd == TEXT("mercgear") && Mode)
	{
		auto* Merc = Mode->PartyMerc(2);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		if (!Merc || Guests.IsEmpty()) { Result = TEXT("missing party"); return true; }
		if (Rest == TEXT("seed"))
		{
			Merc->AppendEquippedWeapon(TEXT("stone axe.rock"), 0);
			Merc->RefreshEquipment();
			Merc->EnsureWeaponCellInstances();
			Merc->QuickItems.Insert(TEXT("tiny potion 1"), 0);
			Merc->RefreshLoad();
		}
		D.Report->SetNumberField(Rest + TEXT("_merc_active"), Merc->WeaponActiveCell());
		D.Report->SetNumberField(Rest + TEXT("_merc_belt"), Merc->QuickItems.Num());
		D.Report->SetStringField(Rest + TEXT("_primary_gear"), FString::Join(Guests[0]->Weapons, TEXT("|")) + TEXT("/") + FString::Join(Guests[0]->QuickItems, TEXT("|")));
		return true;
	}
	if (Cmd == TEXT("mercwheel") && PC)
	{
		const auto& State = PC->GuestRecord();
		if (State.FollowerEntities.IsEmpty() || !PC->SelectHUD(State.FollowerEntities[0]))
		{
			Result = TEXT("owned companion unavailable");
			return true;
		}
		if (Rest == TEXT("select"))
		{
			PC->SetGuestDirectMode(1);
			D.Report->SetNumberField(TEXT("selected_merc_entity"), double(State.FollowerEntities[0]));
			return true;
		}
		else
		{
			TArray<FString> Labels, Commands;
			TArray<int32> Indices;
			TArray<AEIPlayerController::FPadEntryInfo> Info;
			PC->GuestPadEntries(TEXT("gait"), 0, Labels, Commands, Indices, &Info);
			D.Report->SetNumberField(TEXT("merc_wheel_gait"), Indices.IsValidIndex(PC->GuestPadPreselect) ? Indices[PC->GuestPadPreselect] : -1);
			const auto* HeroView = PC->HUDView(PC->GuestOwnEntity());  // the hero's gait is its view's (CL-36)
			D.Report->SetNumberField(TEXT("primary_gait"), HeroView ? ei::unitview::gait(*HeroView) : -1);
			Labels.Reset(); Commands.Reset(); Indices.Reset(); Info.Reset();
			PC->GuestPadEntries(TEXT("actions"), 1, Labels, Commands, Indices, &Info);
			const int32 Science = Commands.IndexOfByKey(TEXT("science"));
			D.Report->SetBoolField(TEXT("merc_wheel_science"), Info.IsValidIndex(Science) && Info[Science].bEnabled);
			const auto Equipment = EIEquipmentView::Read(PC);
			D.Report->SetNumberField(TEXT("merc_equipment_entity"), double(Equipment.Entity));
			D.Report->SetNumberField(TEXT("selected_merc_entity"), double(State.FollowerEntities[0]));
			const int32 Cell = Equipment.Weapons.Num() - 1;
			D.Report->SetNumberField(TEXT("merc_chosen_cell"), Cell);
			PC->GuestPadAction(TEXT("weapon"), Cell, false);
			PC->GuestPadAction(TEXT("belt"), 0, true);
		}
		return true;
	}
	if (Cmd == TEXT("aimtrace") && Mode)
	{
		if (Rest == TEXT("stop"))
		{
			D.Report->SetArrayField(D.AimTraceRole + TEXT("_aim_trace"), D.AimTrace);
			D.AimTraceAI.Reset();
			return true;
		}
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		auto* Subject = Rest == TEXT("host") ? AEIPlayGameMode::MainHero(Mode) : Guests.IsEmpty() ? nullptr : Guests[0];
		D.AimTraceAI = Subject ? Cast<AEIUnitAI>(Subject->GetController()) : nullptr;
		if (!D.AimTraceAI.IsValid()) Result = TEXT("missing direct aim subject");
		D.AimTraceRole = Rest;
		D.LastAimDirection = FVector::ZeroVector;
		D.AimTrace.Reset();
		return true;
	}
	if (Cmd == TEXT("fieldpadstate"))
	{
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		const auto* Host = Cast<AEIPlayerController>(Local);
		if (!Local || (!Host && !PC)) { Result = TEXT("no field player"); return true; }
		const auto* Hud = Cast<AEIHUD>(Local->GetHUD());
		D.Report->SetNumberField(Rest + TEXT("_mode"), Host ? Host->DirectViewMode() : PC->GuestDirectMode());
		D.Report->SetBoolField(Rest + TEXT("_pointer"), CastChecked<AEICampaignViewController>(Local)->GamepadPointer());
		D.Report->SetBoolField(Rest + TEXT("_cursor"), Local->bShowMouseCursor);
		D.Report->SetBoolField(Rest + TEXT("_direct"), Host ? Host->DirectSelected() : PC->GuestPadDirect());
		auto* Pad = UEIGamepadSubsystem::Get(Local);
		D.Report->SetBoolField(Rest + TEXT("_field"), Pad && Pad->Field());
		FJsonObject Fields;
		if (Pad) Pad->Fields(Fields);
		if (Pad)
		{
			D.Report->SetArrayField(Rest + TEXT("_prompts"), Fields.GetArrayField(TEXT("pad_prompt_labels")));
			D.Report->SetStringField(Rest + TEXT("_spell"), Host ? Host->PendingSpell : FString(UTF8_TO_TCHAR(PC->HUDSelection().pendingSpell().c_str())));
			const AEIUnit* Leader = Host ? Host->DirectLeader() : nullptr;
			const auto* AI = Leader ? Cast<AEIUnitAI>(Leader->GetController()) : nullptr;
			D.Report->SetNumberField(Rest + TEXT("_walks"), PC ? PC->GuestPadMoves : AI ? AI->MoveOrderSerial() : 0);
			D.Report->SetNumberField(Rest + TEXT("_strikes"), PC ? PC->GuestDirectSent[1] : AI ? AI->DirectAttackRequests : 0);
			D.Report->SetNumberField(Rest + TEXT("_sample_time"), World->GetRealTimeSeconds());
			if (PC)
			{
				D.Report->SetNumberField(Rest + TEXT("_steer_sends"), PC->GuestDirectSent[0]);
				D.Report->SetNumberField(Rest + TEXT("_look_sends"), PC->GuestLookSent);
			}
			if (const auto* Session = Host ? UEICoopSessionSubsystem::Get(World) : nullptr)
			{
				D.Report->SetNumberField(Rest + TEXT("_swings"), AI ? AI->DirectSwings : 0);
				D.Report->SetBoolField(Rest + TEXT("_script_blocked"), Leader && Leader->bScriptBlocked);
				// CL-35: how often the core ticker served the session while the host's world was paused.
				if (const auto* Play = World->GetAuthGameMode<AEICoopSessionPlayGameMode>())
					D.Report->SetNumberField(Rest + TEXT("_paused_service"), Play->PausedGameplayTicks());
				D.Report->SetBoolField(Rest + TEXT("_strike_allowed"), Host->FieldDirectStrikeAllowed());
				int32 GuestStrikes = 0, GuestSwings = 0;
				for (const auto* Guest : Session->GuestHeroes())
					if (const auto* GuestAI = Guest ? Cast<AEIUnitAI>(Guest->GetController()) : nullptr)
					{
						GuestStrikes += GuestAI->DirectAttackRequests;
						GuestSwings += GuestAI->DirectSwings;
					}
				D.Report->SetNumberField(Rest + TEXT("_guest_strikes"), GuestStrikes);
				D.Report->SetNumberField(Rest + TEXT("_guest_swings"), GuestSwings);
			}
			const auto* View = PC ? PC->GuestPadLeader() : nullptr;
			if (Leader || View)
			{
				D.Report->SetNumberField(Rest + TEXT("_x"), Leader ? Leader->GetActorLocation().X : View->feet[0]);
				D.Report->SetNumberField(Rest + TEXT("_y"), Leader ? Leader->GetActorLocation().Y : View->feet[1]);
			}
			double Value;
			if (Fields.TryGetNumberField(TEXT("pad_reticle_x"), Value))
			{
				D.Report->SetNumberField(Rest + TEXT("_reticle_x"), Value);
				D.Report->SetNumberField(Rest + TEXT("_reticle_y"), Fields.GetNumberField(TEXT("pad_reticle_y")));
			}
		}
		D.Report->SetBoolField(Rest + TEXT("_cursor_hidden_by_pad"), Pad && Fields.GetBoolField(TEXT("pad_cursor_hidden")));
		D.Report->SetNumberField(Rest + TEXT("_labels"), Hud ? Hud->WorldLabelTexts.Num() : 0);
		return true;
	}
	if (Cmd == TEXT("fieldpadsteer"))
	{
		auto* Pad = UEIGamepadSubsystem::Get(World);
		auto* Host = Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World));
		auto* Leader = Host ? Host->DirectLeader() : nullptr;
		auto* AI = Leader ? Cast<AEIUnitAI>(Leader->GetController()) : nullptr;
		if (!Pad || (!PC && !AI)) { Result = TEXT("no tactical pad leader"); return true; }
		auto Count = [&] { return PC ? int64(PC->GuestPadMoves) : int64(AI->MoveOrderSerial()); };
		auto Sample = [&](const TCHAR* Stage, float X) {
			Pad->Axis(EKeys::Gamepad_LeftX, X, 0, true);
			Pad->Tick(0);
			D.Report->SetNumberField(Stage, Count());
		};
		Sample(TEXT("neutral"), 0);
		const double Start = FPlatformTime::Seconds();
		Sample(TEXT("press"), 1);
		Sample(TEXT("held"), 1);
		Sample(TEXT("reverse"), -1);
		Sample(TEXT("release"), 0);
		Sample(TEXT("restart"), -1);
		Pad->Keyboard();
		D.Report->SetNumberField(TEXT("keyboard"), Count());
		Sample(TEXT("after_keyboard"), -1);
		Pad->SuspendForLoading();
		D.Report->SetNumberField(TEXT("suspended"), Count());
		Sample(TEXT("after_loading"), -1);
		Sample(TEXT("done"), 0);
		D.Report->SetNumberField(TEXT("gesture_seconds"), FPlatformTime::Seconds() - Start);
		return true;
	}
	if (Cmd == TEXT("fieldpad"))
	{
		TArray<FString> Args;
		Rest.ParseIntoArrayWS(Args);
		auto* Pad = UEIGamepadSubsystem::Get(World);
		if (!Pad || Args.Num() != 2) { Result = TEXT("expected key and down/up"); return true; }
		const bool bDown = Args[1] == TEXT("down");
		const FKey Key(*Args[0]);
		if (Args[0] == TEXT("LT")) Pad->Axis(EKeys::Gamepad_LeftTriggerAxis, bDown ? 1.f : 0.f, 0, true);
		else if (Key.IsGamepadKey() && Key.IsAxis1D() && Args[1].IsNumeric()) Pad->Axis(Key, FCString::Atof(*Args[1]), 0, true);
		else if (Key.IsGamepadKey() && (bDown || Args[1] == TEXT("up"))) Pad->Key(Key, bDown, 0, true);
		else Result = TEXT("unknown gamepad key");
		return true;
	}
	if (Cmd == TEXT("villagewheel") && PC && PC->HUDVillage())
	{
		const int64 Villager = PickEntity(D, UEICoopFrontend::Get(World), Rest, PC);
		auto* Pad = UEIGamepadSubsystem::Get(PC);
		if (!Pad || !Villager || !PC->HUDSubject(Villager)) { Result = TEXT("missing village ring target"); return true; }
		PC->GuestPadTarget = {};
		PC->GuestPadTarget.Unit = Villager;
		Pad->Key(EKeys::Gamepad_FaceButton_Left, true, 0, true);
		D.Report->SetBoolField(TEXT("village_ring_open"), Pad->WheelOpen());
		D.Report->SetNumberField(TEXT("village_ring_target"), double(PC->GuestRingTarget.Unit));
		TArray<FString> Labels, Commands;
		TArray<int32> Indices;
		TArray<AEIPlayerController::FPadEntryInfo> Info;
		PC->GuestPadEntries(TEXT("context"), 0, Labels, Commands, Indices, &Info);
		TArray<TSharedPtr<FJsonValue>> Actions, Enabled;
		for (int32 I = 0; I < Indices.Num(); ++I)
		{
			Actions.Add(MakeShared<FJsonValueNumber>(Indices[I]));
			if (Info.IsValidIndex(I) && Info[I].bEnabled) Enabled.Add(MakeShared<FJsonValueNumber>(Indices[I]));
		}
		D.Report->SetArrayField(TEXT("village_ring_actions"), Actions);
		D.Report->SetArrayField(TEXT("village_ring_enabled"), Enabled);
		Record(D, TEXT("village_ring_preselect"), PC->GuestPadPreselect);
		return true;
	}
	if (Cmd == TEXT("companionwheel") && PC)
	{
		auto* Pad = UEIGamepadSubsystem::Get(PC);
		const bool bOpen = Rest == TEXT("open");
		if (!Pad) { Result = TEXT("no pad"); return true; }
		if (bOpen)
		{
			for (const int64 Id : PC->HUDParty())
				if (const auto* View = PC->HUDView(Id); View && View->party && View->identity.owner < 0)
				{
					PC->GuestPadTarget = {};
					PC->GuestPadTarget.Unit = Id;
					break;
				}
		}
		// Releasing X without steering leaves the ring open. B cancels it.
		Pad->Key(EKeys::Gamepad_FaceButton_Left, bOpen, 0, true);
		if (!bOpen)
		{
			D.Report->SetBoolField(TEXT("companion_wheel_after_release"), Pad->WheelOpen());
			Pad->Key(EKeys::Gamepad_FaceButton_Right, true, 0, true);
			Pad->Key(EKeys::Gamepad_FaceButton_Right, false, 0, true);
		}
		D.Report->SetBoolField(TEXT("companion_wheel_") + Rest, Pad->WheelOpen());
		return true;
	}
	if ((Cmd == TEXT("facesreport") || Cmd == TEXT("clickcompanion")) && PC)
	{
		// CL-25: the guest's face strip as drawn ("facesreport NAME": entity, owner, own a face),
		// and a real click on the first face of the host's companions ("clickcompanion").
		std::vector<ei::coophud::Subject> Subjects;
		int32 Order = 0;
		for (const int64 Id : PC->HUDParty()) Subjects.push_back({PC->HUDView(Id), PC->HUDShownFace(Id), Order++});
		const FVector2D Size = ViewportSize(Instance);
		TArray<TSharedPtr<FJsonValue>> Rows;
		bool bHit = false;
		for (const auto& Face : ei::coophud::faces(std::move(Subjects), PC->HUDContext(), AEIHUD::CoopFaceRoom(float(Size.X), float(Size.Y))))
		{
			const auto* View = PC->HUDView(int64(Face.entity));
			const int64 Owner = View ? int64(View->identity.owner) : -2;
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("entity"), double(Face.entity));
			Row->SetNumberField(TEXT("owner"), double(Owner));
			Row->SetBoolField(TEXT("own"), Face.own);
			Row->SetNumberField(TEXT("w"), Face.cell.w);
			if (Cmd == TEXT("facesreport"))
			{
				if (const AActor* Body = PC->HUDSubject(Face.entity))
				{
					const FVector At = Body->GetActorLocation();
					Row->SetNumberField(TEXT("x"), At.X / 100.);
					Row->SetNumberField(TEXT("y"), -At.Y / 100.);
				}
				TGuardValue TargetGuard(PC->GuestRingTarget, AEICoopSessionPlayerController::FGuestPadTarget{});
				TGuardValue PreselectGuard(PC->GuestPadPreselect, PC->GuestPadPreselect);
				TGuardValue TitleGuard(PC->GuestPadRingTitle, PC->GuestPadRingTitle);
				PC->GuestRingTarget.Unit = Face.entity;
				TArray<FString> Labels, Commands;
				TArray<int32> Indices;
				TArray<AEIPlayerController::FPadEntryInfo> Info;
				PC->GuestPadEntries(TEXT("context"), 0, Labels, Commands, Indices, &Info);
				TArray<TSharedPtr<FJsonValue>> Actions;
				for (int32 Action : Indices) Actions.Add(MakeShared<FJsonValueNumber>(Action));
				Row->SetArrayField(TEXT("ring"), Actions);
				Row->SetNumberField(TEXT("preselect"), PC->GuestPadPreselect);
			}
			Rows.Add(MakeShared<FJsonValueObject>(Row));
			if (Cmd == TEXT("clickcompanion") && !bHit && Owner < 0 && Owner != -2)
			{
				const auto R = ei::coophud::pixels(Face.cell, float(Size.X), float(Size.Y));
				SlateClick(Instance, FVector2D(R.x + R.w * 0.5f, R.y + R.h * 0.5f));
				bHit = true;
			}
		}
		if (Cmd == TEXT("facesreport")) D.Report->SetArrayField(TEXT("faces_") + Rest, Rows);
		else if (!bHit) Result = TEXT("no companion face");
		return true;
	}
	return false;
}

}  // namespace EICoopMenuDriver
