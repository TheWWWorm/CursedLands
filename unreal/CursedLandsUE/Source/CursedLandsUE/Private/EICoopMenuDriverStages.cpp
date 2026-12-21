// Co-op menu driver: staging, sampling and state checks the commands share.
#include "EICoopMenuDriver.h"
#include "EICoopMenuDriverInternal.h"
#include "EICoopPlayerController.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EICoopReplica.h"
#include "EIShaderWarmup.h"
#include "EngineUtils.h"

namespace EICoopMenuDriver
{
FBox EnemyBarModelBounds(const UEIFigureComponent& Figure)
{
	FBox Bounds(ForceInit);
	Figure.PartBounds(FString(), Bounds);
	return Bounds;
}

void FocusEnemyBarPair(AEICameraPawn& Camera, const AActor& Left, const AActor& Right)
{
	Camera.Follow(nullptr);
	Camera.SetYaw(-135.0f);
	Camera.Focus((Left.GetActorLocation() + Right.GetActorLocation()) * 0.5);
	Camera.SetDistance(1700.0f);
}

bool StageEnemyBarPair(FEnemyBarPairSample& S, AEIPlayGameMode& Mode, AEICameraPawn& Camera)
{
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	auto* Host = AEIPlayGameMode::MainHero(&Mode);
	const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
	auto* Guest = Guests.Num() == 1 ? Guests[0] : nullptr;
	auto* HostAI = Host ? Cast<AEIUnitAI>(Host->GetController()) : nullptr;
	auto* GuestAI = Guest ? Cast<AEIUnitAI>(Guest->GetController()) : nullptr;
	if (!HostAI || !GuestAI || !Mode.Map || !Session) return false;
	for (AEIUnit* U : Mode.Units)
	{
		if (!U || U->bPlayerUnit || !U->IsAlive() || !U->Figure || U->Stats.RaceType != 0x32
			|| U->Stats.Altitude > 0.0f || !Cast<AEIUnitAI>(U->GetController())) continue;
		const FBox Model = EnemyBarModelBounds(*U->Figure);
		if (!Model.IsValid || Model.GetSize().Z < 90.0
			|| Model.Min.Z < U->FeetLocation().Z - 20.0)
		{
			continue;
		}
		const int64 Id = Session->EntityOf(U);
		if (Id <= 0) continue;
		S.HostActors.Add(U);
		S.Ids.Add(Id);
		if (S.Ids.Num() == 3) break;
	}
	if (S.Ids.Num() != 3) return false;

	// A dry strip in the stock opening zone. Its ground is level across the
	// figures' footprints and separated from the party's attack reach.
	FVector Sites[] = {
		FVector(6788.9, -11988.9, 0.0),
		FVector(7100.0, -12300.0, 0.0),
		FVector(7411.1, -12611.1, 0.0),
	};
	auto* Full = S.HostActors[1].Get();
	auto* EnemyAI = Cast<AEIUnitAI>(Full->GetController());
	if (!EnemyAI
		|| FVector::Dist2D(Host->FeetLocation(), Sites[1]) <= HostAI->OrderReach(Full) + 100.0f
		|| FVector::Dist2D(Guest->FeetLocation(), Sites[1]) <= EnemyAI->OrderReach(Guest) + 100.0f)
	{
		return false;
	}
	for (FVector& Site : Sites)
	{
		const double X = Site.X / 100.0, Y = -Site.Y / 100.0;
		const double Centre = Mode.Map->HeightAtEI(X, Y);
		double Low = Centre, High = Centre;
		for (const FVector2D Offset : {FVector2D(-1,-1), FVector2D(-1,1), FVector2D(1,-1), FVector2D(1,1)})
		{
			const double Height = Mode.Map->HeightAtEI(X + Offset.X, Y + Offset.Y);
			Low = FMath::Min(Low, Height);
			High = FMath::Max(High, Height);
		}
		if (High - Low > 0.35) return false;
		Site.Z = Centre * 100.0;
		FHitResult Ground;
		FCollisionObjectQueryParams Surfaces;
		Surfaces.AddObjectTypesToQuery(ECC_WorldStatic);
		if (!Mode.GetWorld()->LineTraceSingleByObjectType(Ground, Site + FVector(0, 0, 100),
			Site - FVector(0, 0, 100), Surfaces) || Ground.GetActor() != Mode.Map)
		{
			UE_LOG(LogTemp, Display, TEXT("Enemy bar fixture found no terrain floor at %s"), *Site.ToCompactString());
			return false;
		}
		Site.Z = FMath::Max(Site.Z, Ground.ImpactPoint.Z);
		S.GroundHeights.Add(Site.Z);
	}

	// Existing actors retain their entity IDs. Freeze AI so the engaged
	// target keeps full HP and the three head anchors stay separated.
	for (AEIUnit* U : Mode.Units)
	{
		if (!U) continue;
		if (auto* AI = Cast<AEIUnitAI>(U->GetController()))
		{
			AI->ScriptStop();
			AI->SetActorTickEnabled(false);
		}
		U->bAggressive = false;
		if (!U->bPlayerUnit) U->SetScriptHidden(true);
	}
	for (int32 I = 0; I < S.HostActors.Num(); ++I)
	{
		auto* U = S.HostActors[I].Get();
		U->SetSide(29);
		U->PeaceSides.Remove(Host->Side);
		U->PeaceSides.Remove(Guest->Side);
		U->GetCharacterMovement()->DisableMovement();
		if (auto* Grid = UEIGridNav::Get(U)) Grid->SetAbsent(U, true);
		FVector At = Sites[I];
		// The actor is script-hidden here, so its collision query returns zero.
		// Use the capsule geometry to place the root while collision is disabled.
		At.Z += U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0;
		U->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
		U->SetLogicSpot(At);
		U->NoteLogicDrawn(At);
		U->SetScriptHidden(false);
		U->SetFogged(false);
		U->Buffs.clear();
		U->Stats.HealthRegen = U->Stats.RegenHpPercent = 0.0f;
		// Use the unit's simple HP pool. Different authored body weights do
		// not always admit exactly half health with all limbs intact.
		U->Body = {};
		U->Stats.MaxHP = 100.0f;
		U->HP = I == 0 ? 50.0f : 100.0f;
	}
	for (AEIUnit* Hero : {Host, Guest})
	{
		Hero->PeaceSides.Remove(29);
		Mode.Map->SetRelation(Hero->Side, 29, 2);
		Mode.Map->SetRelation(29, Hero->Side, 2);
	}
	// Exercise outgoing combat on the host and incoming combat on the guest.
	// The NPC's order remains active outside weapon range.
	HostAI->OrderAttack(Full);
	EnemyAI->OrderAttack(Guest);
	S.HostAI = HostAI;
	S.EngagedEnemyAI = EnemyAI;
	S.GuestHero = Guest;
	FocusEnemyBarPair(Camera, *S.HostActors[0].Get(), *S.HostActors[2].Get());
	return HostAI->UICombatTarget() == Full && EnemyAI->UICombatTarget() == Guest;
}

bool ReadActorTrio(const TArray<TSharedPtr<FJsonValue>>& Chats, const FString& Prefix, TArray<int64>& Ids)
{
	Ids.Reset();
	for (int32 I = Chats.Num() - 1; I >= 0; --I)
	{
		const FString Line = Chats[I]->AsString();
		if (!Line.StartsWith(Prefix)) continue;
		TArray<FString> Words;
		Line.Mid(Prefix.Len()).ParseIntoArray(Words, TEXT(" "), true);
		if (Words.Num() != 3) return false;
		for (const FString& Word : Words)
		{
			const int64 Id = FCString::Atoi64(*Word);
			if (Id <= 0 || Ids.Contains(Id)) return false;
			Ids.Add(Id);
		}
		return true;
	}
	return false;
}

// GH-368. The original River and Islands shaman chooses its own spell, target and path.
// Leave one ally eligible on a clear stretch of ground and let the standing observer see it.
bool StageSupportCast(FCoopMenuDriverState& D, AEIPlayGameMode& Mode)
{
	auto* View = AEIPlayGameMode::MainHero(&Mode);
	auto* Grid = UEIGridNav::Get(&Mode);
	auto* Net = UEIHostilitySubsystem::Get(&Mode);
	AEIUnit* Caster = nullptr;
	AEIUnit* Ally = nullptr;
	for (AEIUnit* U : Mode.Units)
	{
		if (!U || U->bPlayerUnit || !U->IsAlive()) continue;
		if (!Caster && U->Prototype == TEXT("OrcFemaleRuneMM5")) Caster = U;
		else if (!Ally && U->Prototype == TEXT("OrcMaleF3")) Ally = U;
	}
	auto* AI = Caster ? Cast<AEIUnitAI>(Caster->GetController()) : nullptr;
	if (!View || !AI || !Ally || !Mode.Map || !Grid || !Net || Caster->RelationToSide(Ally->Side) != 0) return false;
	for (AEIUnit* U : Mode.Units)
	{
		if (!U || U == Caster || U == Ally || !U->IsAlive()) continue;
		if (U->bPlayerUnit) U->bAggressive = false;
		else U->SetScriptHidden(true);
	}
	// Exercise the alliance table with distinct sides, including the chooser's lookup.
	Ally->SetSide(27);
	Mode.Map->SetRelation(Caster->Side, Ally->Side, 0);
	Mode.Map->SetRelation(Ally->Side, Caster->Side, 0);
	Mode.Map->SetRelation(Caster->Side, View->Side, 1);
	Mode.Map->SetRelation(View->Side, Caster->Side, 1);
	FVector Start, End;
	auto Place = [&](AEIUnit* U, FVector At)
	{
		Net->RestoreMask(U, {});
		if (auto* Bot = Cast<AEIUnitAI>(U->GetController())) Bot->ScriptResetTarget();
		U->SetScriptHidden(false);
		At.Z = Mode.Map->HeightAtEI(At.X / 100, -At.Y / 100) * 100 + U->GetSimpleCollisionHalfHeight();
		U->SetActorLocationAndRotation(At, (End - Start).Rotation(), false, nullptr, ETeleportType::TeleportPhysics);
		U->SetLogicSpot(At);
		U->NoteLogicDrawn(At);
		Grid->SyncPlacedUnit(U);
	};
	bool bOpen = false;
	for (int32 I = 0; I < 24 && !bOpen; ++I)
	{
		const FVector Along = FRotator(0, I * 15, 0).Vector();
		const FVector Middle = View->LogicLocation() + FVector::CrossProduct(Along, FVector::UpVector) * 400;
		if (!Grid->NearestWalkable(Caster, Middle - Along * 1000, 1, Start)
			|| !Grid->NearestWalkable(Ally, Middle + Along * 1000, 1, End)) continue;
		Place(Caster, Start);
		bOpen = Grid->LineClear(Caster, End, false);
	}
	if (!bOpen)
	{
		D.Report->SetBoolField(TEXT("no_clear_route"), true);
		return false;
	}
	Place(Ally, End);
	FEISavedUnit Post;
	Post.bSupportPost = true;
	Post.SupportPostFrom = Post.SupportPostTo = FVector2D(Start.X / 100, -Start.Y / 100);
	AI->RestoreSupportPost(Post);
	ei::spells::Buff Effect;
	Effect.ticks = 1200;
	Caster->AddBuff("strength", Effect);
	Caster->Mana = Caster->Stats.MaxMana;
	Effect.stun = true;
	Ally->Buffs.erase("strength");
	Ally->AddBuff("stun", Effect);
	D.Shaman = Caster;
	D.SupportAlly = Ally;
	D.CalmBefore = AI->AiCalmCasts;
	D.SpellsBefore = AI->CastsStarted;
	return true;
}

// GH-367. Use all three real bodies and ids. Hold the orc in view while both clients see the
// changed health limits. The blow goes through TakeDamage, normal death and normal replication.
bool StageLethalParty(FCoopMenuDriverState& D, AEIPlayGameMode& Mode)
{
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
	AEIUnit* Host = AEIPlayGameMode::MainHero(&Mode);
	AEIUnit* Guest = Guests.IsEmpty() ? nullptr : Guests[0];
	AEIUnit* Orc = nullptr;
	for (AEIUnit* U : Mode.Units)
		if (U && U->IsAlive() && U->Prototype == TEXT("OgreGipatF7") && Session && Session->EntityOf(U) > 0) { Orc = U; break; }
	if (!Orc || !Host || !Guest || !Mode.Map) return false;
	D.LethalIds.Reset();
	for (AEIUnit* Unit : {Host, Guest, Orc})
	{
		if (!Unit->IsAlive() || Unit->Body.empty) return false;
		if (auto* AI = Cast<AEIUnitAI>(Unit->GetController())) AI->ScriptStop();
		Unit->bAggressive = false;
		D.LethalIds.Add(Session->EntityOf(Unit));
		ei::spells::Buff Effect;
		Effect.ticks = 1200;
		Effect.hpMul = Unit == Guest ? .75f : 1.5f;
		Unit->AddBuff(Unit == Guest ? "weakness" : "strength", Effect);
	}
	ei::spells::Buff Hold;
	Hold.ticks = 1200;
	Hold.stun = true;
	Orc->AddBuff("stun", Hold);
	FVector Spot = Guest->LogicLocation() + FVector(320, 100, 0);
	Spot.Z = Mode.Map->HeightAtEI(Spot.X / 100, -Spot.Y / 100) * 100 + Orc->GetSimpleCollisionHalfHeight();
	Orc->SetScriptHidden(false);
	Orc->SetActorLocation(Spot, false, nullptr, ETeleportType::TeleportPhysics);
	Orc->SetLogicSpot(Spot);
	Orc->NoteLogicDrawn(Spot);
	if (auto* Grid = UEIGridNav::Get(Orc)) Grid->SyncPlacedUnit(Orc);
	return true;
}

bool RecordLethalParty(FCoopMenuDriverState& D, UWorld* World, AEICoopSessionPlayerController* PC, const FString& Tag)
{
	auto* Session = UEICoopSessionSubsystem::Get(World);
	if (!Session || D.LethalIds.Num() != 3) return false;
	const TCHAR* Names[] = {TEXT("_host"), TEXT("_guest"), TEXT("_orc")};
	for (int32 I = 0; I < 3; ++I)
	{
		const int64 Entity = D.LethalIds[I];
		AActor* Actor = PC ? PC->HUDSubject(Entity) : Session->GameplaySubject(Entity);
		EIUnitView::Presentation Pose;
		if (!EIUnitView::ReadPresentation(Actor, Pose) || !Pose.Figure) return false;
		ei::unitview::Record Local;
		if (auto* Body = Cast<AEIUnit>(Actor)) Local = EIUnitView::ReadLocalPortrait(*Body);
		const auto* View = PC ? PC->HUDView(Entity) : &Local;
		if (!View) return false;
		const FString Label = Tag + Names[I];
		Record(D, Label + TEXT("_id"), double(Entity));
		Record(D, Label + TEXT("_hp"), View->health);
		Record(D, Label + TEXT("_max"), View->maxHealth);
		D.Report->SetBoolField(Label + TEXT("_alive"), View->alive);
		D.Report->SetBoolField(Label + TEXT("_standing"), Pose.Alive);
		D.Report->SetBoolField(Label + TEXT("_visible"), Pose.Visible);
		D.Report->SetStringField(Label + TEXT("_clip"), Pose.Figure->CurrentClip());
	}
	return true;
}

bool StageImmediateSpell(FCoopMenuDriverState& D, AEIPlayGameMode& Mode, const FString& Stage)
{
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	auto* Net = UEIHostilitySubsystem::Get(&Mode);
	const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
	auto* Caster = Stage == TEXT("host_padcast") ? AEIPlayGameMode::MainHero(&Mode) : Guests.IsEmpty() ? nullptr : Guests[0];
	if (Stage == TEXT("host_padcast"))
	{
		EIOptions::Keep("control_mode", 1);
		auto* Host = Cast<AEIPlayerController>(Mode.GetWorld()->GetFirstPlayerController());
		if (!Host || !Caster) return false;
		Host->SelectMember(0);
	}
	auto* CasterAI = Caster ? Cast<AEIUnitAI>(Caster->GetController()) : nullptr;
	auto* Target = D.ImmediateTarget.Get();
	auto* Decoy = D.ImmediateDecoy.Get();
	auto* Hidden = D.ImmediateHiddenTarget.Get();
	if (!CasterAI || !Mode.Map || !Net) return false;
	for (AEIUnit* Unit : Mode.Units)
	{
		auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
		if (!AI || Unit->bPlayerUnit || !Unit->IsAlive()) continue;
		if (!Target) Target = Unit;
		else if (!Decoy && Unit != Target) Decoy = Unit;
		else if (!Hidden && Unit != Target && Unit != Decoy) Hidden = Unit;
		AI->ScriptStop();
		AI->SetActorTickEnabled(false);
		Unit->SetScriptHidden(Unit != Target && Unit != Decoy);
	}
	const auto* Db = UEIGameDataSubsystem::Db(&Mode);
	if (!Target || !Decoy || !Hidden || !Db) return false;
	const auto Lightning = ei::spells::parse(*Db, "lightning");
	const auto Fireball = ei::spells::parse(*Db, "fireball");
	const auto Healing = ei::spells::parse(*Db, "healing");
	if (!Lightning.proto || !(Lightning.flags & 0x10000000u) || !ei::spells::offensive(*Db, "lightning")
		|| !Fireball.proto || !Fireball.point || !ei::spells::offensive(*Db, "fireball") || !Healing.proto) return false;

	const auto Place = [&](AEIUnit& Unit, const FVector& Offset)
	{
		Unit.GetCharacterMovement()->DisableMovement();
		if (auto* Grid = UEIGridNav::Get(&Unit)) Grid->SetAbsent(&Unit, true);
		FVector At = Caster->GetActorLocation() + Offset;
		At.Z = Mode.Map->HeightAtEI(At.X / 100.0, -At.Y / 100.0) * 100.0 + Unit.GetSimpleCollisionHalfHeight();
		Unit.SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
		Unit.SetLogicSpot(At);
		Unit.NoteLogicDrawn(At);
		Unit.SetFogged(false);
		Unit.Buffs.clear();
		Unit.Body = {};
		Unit.Stats.MaxHP = Unit.HP = 100.0f;
		Unit.Stats.HealthRegen = Unit.Stats.RegenHpPercent = 0.0f;
		Unit.Stats.Armour.Init(0.0f, 7);
		Unit.Armors.Reset();
	};
	Place(*Target, FVector(600, 0, 0));
	Place(*Decoy, FVector(0, Stage == TEXT("belt_far") ? 2000 : 250, 0));  // belt_far: past the 15 m wand, still in sight
	Place(*Hidden, FVector(-125, 0, 0));
	Target->SetSide(29);
	Decoy->SetSide(30);
	Hidden->SetSide(31);
	const bool bIncoming = Stage != TEXT("none") && Stage != TEXT("belt_none");
	Mode.Map->SetRelation(Caster->Side, Target->Side, 1);
	Mode.Map->SetRelation(Target->Side, Caster->Side, bIncoming ? 2 : 1);
	Mode.Map->SetRelation(Caster->Side, Decoy->Side, 2);
	Mode.Map->SetRelation(Decoy->Side, Caster->Side, 1);
	Mode.Map->SetRelation(Caster->Side, Hidden->Side, 2);
	Mode.Map->SetRelation(Hidden->Side, Caster->Side, 2);
	Net->RestoreMask(Caster, {});
	Net->RestoreMask(Target, {});
	Net->RestoreMask(Decoy, {});
	Net->RestoreMask(Hidden, {});
	const auto* TargetAI = CastChecked<AEIUnitAI>(Target->GetController());
	const auto* DecoyAI = CastChecked<AEIUnitAI>(Decoy->GetController());
	const auto* HiddenAI = CastChecked<AEIUnitAI>(Hidden->GetController());
	const auto Distance = [Caster](const AEIUnit* Unit)
	{
		return FVector::DistSquared2D(Caster->GetActorLocation(), Unit->GetActorLocation());
	};
	const bool bHiddenNearer = Hidden->bScriptHidden && HiddenAI->IsHostile(Caster) && CasterAI->IsHostile(Hidden)
		&& Distance(Hidden) < FMath::Min(Distance(Target), Distance(Decoy));
	if (TargetAI->IsHostile(Caster) != bIncoming || CasterAI->IsHostile(Target)
		|| DecoyAI->IsHostile(Caster) || !CasterAI->IsHostile(Decoy) || !bHiddenNearer) return false;

	CasterAI->ScriptStop();
	Caster->bAggressive = false;
	Caster->Buffs.clear();
	Caster->Spells = {TEXT("lightning"), TEXT("fireball"), TEXT("healing")};
	const int32 Skill = int32(FMath::Max3(Lightning.complex, Fireball.complex, Healing.complex)) + 1;
	for (int32& Rank : Caster->Skills) Rank = FMath::Max(Rank, Skill);
	Caster->Stats.Intel = 50.0f;
	Caster->Stats.MaxMana = 1000.0f;
	Caster->Mana = Stage == TEXT("dry") ? 0.0f : Caster->Stats.MaxMana;
	// A fixed pool: since GH-310 a new class hero starts with its campaign level's health (27 for the Thief at the
	// start), and the staged target's blow (its AI steps with the grid, not the actor tick) took the half left in one
	// hit, so the guest's hero died in the first stage and its spell bar was gone for the next (2026-12-03).
	Caster->Stats.MaxHP = FMath::Max(Caster->Stats.MaxHP, 200.0f);
	if (!Caster->Body.empty) ei::play::setBodyMaxHp(Caster->Body, Caster->Stats.MaxHP);  // the parts hold the pool
	Caster->Stats.HealthRegen = Caster->Stats.RegenHpPercent = 0.0f;
	Caster->Stats.ManaRegen = Caster->Stats.RegenManaPercent = 0.0f;
	if (!Caster->Body.empty) ei::play::riseBody(Caster->Body, Caster->Stats.MaxHP * 0.5f);
	Caster->HP = Caster->Body.empty ? Caster->Stats.MaxHP * 0.5f : ei::play::bodyHp(Caster->Body);
	for (const FString& Spell : Caster->Spells) if (!Caster->CanUseSpell(Spell)) return false;
	D.ImmediateStage = Stage;
	D.ImmediateCaster = Caster;
	D.ImmediateTarget = Target;
	D.ImmediateDecoy = Decoy;
	D.ImmediateHiddenTarget = Hidden;
	D.ImmediateOrders = CasterAI->CastOrders;
	D.ImmediateStarted = CasterAI->CastsStarted;
	D.ImmediateQuick = Caster->QuickUses;
	D.ImmediateOwnHP = Caster->HP;
	D.ImmediateMana = Caster->Mana;
	D.Report->SetBoolField(Stage + TEXT("_incoming"), bIncoming);
	D.Report->SetBoolField(Stage + TEXT("_hidden_nearer"), bHiddenNearer);
	return true;
}

static float FixtureTargetDistance(const FString& Stage)
{
    return Stage == TEXT("guest_melee") ? 110.f : ProjectileDistance;
}

int64 ProjectileTarget(AEICoopSessionPlayerController& PC, const FString& Stage)
{
	const int64 Owner = Stage.StartsWith(TEXT("guest_")) ? PC.HUDContext().player : 0;
	for (const int64 Id : PC.HUDParty())
	{
		const auto* Shooter = PC.HUDView(Id);
		if (!Shooter || Shooter->identity.owner != Owner) continue;
		const FVector Expected(Shooter->feet[0] + FixtureTargetDistance(Stage), Shooter->feet[1], Shooter->feet[2]);
		for (const int64 Candidate : PC.HUDSubjects())
		{
			const auto* View = PC.HUDView(Candidate);
			if (View && View->alive && View->visible && !View->party && FMath::IsNearlyEqual(View->health, 100.0f)
				&& FVector(View->feet[0], View->feet[1], View->feet[2]).Equals(Expected, 60.0))
			{
				return Candidate;
			}
		}
	}
	return 0;
}

void ObserveProjectile(FProjectilePairSample& Sample, UWorld& World, AEICoopSessionPlayerController* Guest)
{
	if (Sample.Stage.IsEmpty()) return;
	const bool bGuest = World.GetNetMode() == NM_Client;
	if (bGuest && Guest && Sample.DirectBefore >= 0 && Guest->GuestDirectSent[1] > Sample.DirectBefore)
	{
		Guest->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton, IE_Released, 0));
		Sample.DirectBefore = -1;
	}
	if (Sample.ArrowId == 0)
	{
		for (TActorIterator<AEIMissile> It(&World); It; ++It)
		{
			auto* Arrow = *It;
			if (Arrow->IsActorBeingDestroyed() || Arrow->IsReplicaVisual() != bGuest || Arrow->IsDirectShot() != Sample.IsDirect())
				continue;
			Sample.Arrow = Arrow;
			Sample.ArrowId = Arrow->GetUniqueID();
			Sample.First = Sample.Last = Arrow->GetActorLocation();
			Sample.Samples = 1;
			Sample.bVisualOnly = Arrow->IsReplicaVisual() && !Arrow->IsActorTickEnabled() && !Arrow->GetActorEnableCollision();
			// The ordered command would keep shooting. Leave its first in-flight arrow alone.
			if (!bGuest && !Sample.IsDirect())
				if (auto* AI = Sample.Shooter.IsValid() ? Cast<AEIUnitAI>(Sample.Shooter->GetController()) : nullptr) AI->ScriptStop();
			break;
		}
	}
	if (const AEIMissile* Arrow = Sample.Arrow.Get(); Arrow && !Arrow->IsActorBeingDestroyed())
	{
		const FVector At = Arrow->GetActorLocation();
		if (!At.Equals(Sample.Last, 1.0))
		{
			Sample.Last = At;
			++Sample.Samples;
		}
		Sample.bRendered |= Arrow->Shaft && Arrow->Shaft->GetStaticMesh() && Arrow->Shaft->WasRecentlyRendered(0.15f);
	}
}

bool StageProjectile(FProjectilePairSample& Sample, AEIPlayGameMode& Mode, const FString& Stage)
{
	const TOptional<FVector> Anchor = Sample.Anchor;
	Sample = {};
	Sample.Stage = Stage;
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
	auto* Host = AEIPlayGameMode::MainHero(&Mode);
	if (!Host || Guests.IsEmpty()) return false;
	auto* Shooter = Sample.GuestShoots() ? Guests[0] : Host;
	auto* Observer = Sample.GuestShoots() ? Host : Guests[0];
	auto* AI = Cast<AEIUnitAI>(Shooter->GetController());
	if (!AI || !Shooter->IsAlive()) return false;
	const bool Melee = Stage == TEXT("guest_melee");
	AEIUnit* Victim = nullptr;
	for (AEIUnit* U : Mode.Units)
	{
		if (!U || !U->IsAlive() || U->bPlayerUnit || U->GetSimpleCollisionHalfHeight() < 50) continue;
		if (Melee ? (U->GetSimpleCollisionHalfHeight() < 75.f || U->BodyRadius() > 55.f) : !AI->IsHostile(U)) continue;
		Victim = U;
		break;
	}
	if (!Victim) return false;
	const FVector Feet = Anchor.Get(Shooter->FeetLocation() + FVector(0, 0, 800));
	Sample.Anchor = Feet;
	const auto Place = [](AEIUnit& U, const FVector& At, float Yaw)
	{
		U.GetCharacterMovement()->DisableMovement();
		if (auto* Grid = UEIGridNav::Get(&U)) Grid->SetAbsent(&U, true);
		U.SetActorLocationAndRotation(At + FVector(0, 0, U.GetSimpleCollisionHalfHeight()),
			FRotator(0, Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
		U.SetLogicSpot(U.GetActorLocation());
		U.NoteLogicDrawn(U.GetActorLocation());
	};
	for (AEIUnit* U : Mode.Units)
	{
		if (auto* OtherAI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
		{
			OtherAI->ScriptStop();
			OtherAI->SetActorTickEnabled(U == Shooter);
		}
	}
	Place(*Shooter, Feet, 0);
	Place(*Observer, Feet + FVector(0, 1000, 0), 0);
	Victim->GetCapsuleComponent()->SetCapsuleHalfHeight(FMath::Max(
		Victim->GetSimpleCollisionHalfHeight(), Shooter->GetSimpleCollisionHalfHeight()));
	Place(*Victim, Feet + FVector(FixtureTargetDistance(Stage), 0, 0), 180);
	Shooter->Weapons = {Melee ? TEXT("mace.bronze") : TEXT("long bow.iron")};
	Shooter->WeaponSlots = Shooter->WeaponCells();
	Shooter->RefreshEquipment();
	if (Shooter->Stats.bRanged == Melee) return false;
	// An attack reaches by the weapon's range (PAR-38858e1), not by Stats.Reach.
	if (!Melee) Shooter->Stats.Reach = Shooter->Stats.Range = 3000.0f;
	Shooter->Stats.Sight = 10000.0f;
	Shooter->Stats.ToHit = 1000.0f;
	Shooter->Stats.HitRandom = 0.0f;
	Shooter->Stats.DamageMin = Shooter->Stats.DamageMax = ProjectileDamage / FMath::Max(0.01f, Shooter->BuffDamageMul());
	Shooter->Stats.DamageTypes = {0, 0, 1, 0, 0, 0, 0};
	Shooter->CoopDamageMul = 1.0f;
	Shooter->bAggressive = false;
	Victim->Stats.MaxHP = Victim->HP = 100.0f;
	Victim->Stats.HealthRegen = Victim->Stats.RegenHpPercent = 0;
	Victim->Stats.HeldWeaponType = 5;  // bows have zero defence
	Victim->Armors.Reset();
	Victim->Stats.Armour.Init(0, 7);
	Victim->Body = {};
	Victim->SetScriptHidden(false);
	Victim->SetFogged(false);
	const FVector Start = EIDirectAim::Muzzle(Shooter);
	const FVector End = Start + FVector(3000, 0, 0);
	float Fraction = EIDirectAim::SceneFraction(Mode.GetWorld(), Shooter, Start, End);
	if (EIDirectAim::RayBody(Mode.GetWorld(), Shooter, Start, End, Fraction) != Victim) return false;
	Sample.Shooter = Shooter;
	Sample.Victim = Victim;
	Sample.Launches = AEIMissile::Launched;
	Sample.Arrivals = AEIMissile::Arrived;
	Sample.Hits = AI->Hits;
	if (auto* Camera = Cast<AEICameraPawn>(Mode.GetWorld()->GetFirstPlayerController()->GetPawn()))
	{
		Camera->Follow(nullptr);
		Camera->Focus(Feet + FVector(ProjectileDistance * 0.5f, 0, 0));
		Camera->SetDistance(3400.0f);
	}
	return true;
}

TArray<FEISavedPool> CurrentPools(UWorld* World)
{
	TArray<FEISavedPool> All;
	for (TActorIterator<AEIGroundMarks> It(World); It; ++It)
	{
		TArray<FEISavedPool> Pools;
		It->SavePools(Pools);
		All.Append(Pools);
	}
	return All;
}

TOptional<FEISavedPool> PoolNear(UWorld* World, const FVector& At, double RadiusCm,
	TConstArrayView<FEISavedPool> Exclude)
{
	TOptional<FEISavedPool> Nearest;
	double Distance = FMath::Square(RadiusCm);
	for (const auto& Pool : CurrentPools(World))
	{
		if (Algo::AnyOf(Exclude, [&Pool](const FEISavedPool& Before)
		{
			return Pool.X == Before.X && Pool.Y == Before.Y;
		}))
		{
			continue;
		}
		const double Here = FMath::Square(Pool.X * 100.0 - At.X) + FMath::Square(-Pool.Y * 100.0 - At.Y);
		if (Here < Distance)
		{
			Distance = Here;
			Nearest = Pool;
		}
	}
	return Nearest;
}

int32 VisiblePoolDecals(UWorld* World, const FEISavedPool& Pool)
{
	int32 Count = 0;
	for (TActorIterator<AEIGroundMarks> It(World); It; ++It)
	{
		if (It->IsHidden()) continue;
		TInlineComponentArray<UDecalComponent*> Decals(*It);
		for (const auto* Decal : Decals)
		{
			const FVector At = Decal->GetComponentLocation();
			if (Decal->IsRegistered() && Decal->IsVisible() && !Decal->bHiddenInGame && Decal->GetDecalMaterial()
				&& Decal->DecalSize.Y > 0.0 && Decal->DecalSize.Z > 0.0
				&& FMath::IsNearlyEqual(At.X, Pool.X * 100.0, 0.1) && FMath::IsNearlyEqual(At.Y, -Pool.Y * 100.0, 0.1))
			{
				++Count;
			}
		}
	}
	return Count;
}

bool ReadHostPool(const FCoopMenuDriverState& D, const FString& Stage, FVector& At, int64& Entity)
{
	const FString Path = FPaths::Combine(FPaths::GetPath(D.ReportPath), TEXT(".."), TEXT("host"), TEXT("report.json"));
	FString Text;
	TSharedPtr<FJsonObject> Report;
	const TSharedPtr<FJsonObject>* Row = nullptr;
	if (!FFileHelper::LoadFileToString(Text, *Path)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report) || !Report
		|| !Report->TryGetObjectField(TEXT("pool_") + Stage, Row) || !Row->IsValid())
	{
		return false;
	}
	const auto& Pool = *Row;
	double X = 0, Y = 0, Id = 0;
	if (!Pool->TryGetNumberField(TEXT("x"), X) || !Pool->TryGetNumberField(TEXT("y"), Y)
		|| !Pool->TryGetNumberField(TEXT("entity"), Id) || Id <= 0)
	{
		return false;
	}
	At = FVector(X * 100.0, -Y * 100.0, 0);
	Entity = int64(Id);
	return true;
}

bool FindLivePoolSite(AEIPlayGameMode& Mode, const FEISavedPool& Initial, FVector& At, int32& OutGround)
{
	auto* Data = UEIGameDataSubsystem::Get(&Mode);
	const auto* Terrain = Mode.Map->TerrainData();
	if (!Data || !Data->IsOpen() || !Data->Game().db || !Terrain) return false;

	const auto Rows = ei::marks::printRows(*Data->Game().db, "blood_prints");
	const FVector Centre(Initial.X * 100.0, -Initial.Y * 100.0, 0.0);
	const auto GroundAt = [&](const FVector& Point)
	{
		const auto Local = Mode.Map->TerrainLocalEI(Point.X / 100.0, -Point.Y / 100.0);
		const auto X = float(std::round(Local.X)), Y = float(std::round(Local.Y));
		if (X < 0 || Y < 0 || X >= Terrain->sectorsX * ei::Terrain::SECTOR || Y >= Terrain->sectorsY * ei::Terrain::SECTOR)
		{
			return -1;
		}
		const int32 Ground = Terrain->markGround(Local.X, Local.Y);
		return Terrain->waterAt(X, Y) <= Terrain->heightAt(Local.X, Local.Y) ? Ground : -1;
	};
	const auto HasBloodRow = [&Rows](int32 Ground)
	{
		return Ground >= 0 && Ground < int32(Rows.size()) && Rows[size_t(Ground)].valid();
	};

	// Keep the entire death pose on dry ground with an authored blood row.
	for (const double Radius : {500.0, 700.0, 900.0, 1200.0})
	{
		for (int32 Bearing = 0; Bearing < 16; ++Bearing)
		{
			const double Angle = Bearing * UE_DOUBLE_PI / 8.0;
			const FVector Candidate = Centre + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * Radius;
			const int32 Ground = GroundAt(Candidate);
			bool bSuitable = HasBloodRow(Ground);
			for (int32 X = -1; X <= 1 && bSuitable; ++X)
			{
				for (int32 Y = -1; Y <= 1 && bSuitable; ++Y)
				{
					bSuitable = HasBloodRow(GroundAt(Candidate + FVector(X * 100.0, Y * 100.0, 0.0)));
				}
			}
			if (bSuitable && !PoolNear(Mode.GetWorld(), Candidate, 350.0))
			{
				At = Candidate;
				OutGround = Ground;
				return true;
			}
		}
	}
	return false;
}

bool KillPoolSubject(FCoopMenuDriverState& D, AEIPlayGameMode& Mode, bool bInitial)
{
	auto* Hero = AEIPlayGameMode::MainHero(&Mode);
	const auto* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
	auto* Session = UEICoopSessionSubsystem::Get(&Mode);
	if (!AI || !Session || !Mode.Map || !Session->GameplayReady() || (bInitial && Session->GameplayGuestCount() != 0))
	{
		return false;
	}
	AEIUnit* Target = nullptr;
	AEIUnit* SamePrototype = nullptr;
	const auto Distance = [Hero](const AEIUnit* Unit)
	{
		return FVector::DistSquared2D(Hero->GetActorLocation(), Unit->GetActorLocation());
	};
	for (AEIUnit* Unit : Mode.Units)
	{
		if (Unit && Unit->IsAlive() && !Unit->bPlayerUnit && !Unit->bScriptHidden && Unit->Figure
			&& Unit->Stats.BloodType >= 1 && Unit->Stats.BloodType <= 4 && AI->IsHostile(Unit))
		{
			if (!Target || Distance(Unit) < Distance(Target)) Target = Unit;
			if (Unit->Prototype == D.PoolInitialPrototype && (!SamePrototype || Distance(Unit) < Distance(SamePrototype)))
			{
				SamePrototype = Unit;
			}
		}
	}
	if (SamePrototype) Target = SamePrototype;
	if (!Target || Session->EntityOf(Target) <= 0) return false;

	FVector At = Hero->GetActorLocation() + FVector(450, 0, 0);
	if (bInitial)
	{
		D.PoolInitialPrototype = Target->Prototype;
	}
	else
	{
		const auto Initial = PoolNear(Mode.GetWorld(), D.PoolAt, 350.0, D.PoolsBeforeKill);
		int32 Ground = -1;
		if (!Initial || !FindLivePoolSite(Mode, *Initial, At, Ground)) return false;
		D.Report->SetNumberField(TEXT("pool_live_ground"), Ground);
	}
	D.PoolsBeforeKill = CurrentPools(Mode.GetWorld());
	D.Report->SetStringField(bInitial ? TEXT("pool_initial_prototype") : TEXT("pool_live_prototype"), Target->Prototype);
	D.Report->SetStringField(bInitial ? TEXT("pool_initial_site") : TEXT("pool_live_site"), At.ToCompactString());
	At.Z = Mode.Map->HeightAtEI(At.X / 100.0, -At.Y / 100.0) * 100.0 + Target->GetSimpleCollisionHalfHeight();
	Target->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
	Target->SetLogicSpot(At);
	Target->NoteLogicDrawn(At);
	D.PoolCorpse = Target;
	D.PoolEntity = Session->EntityOf(Target);
	D.PoolAt = At;
	Target->Kill(ei::anim::BlowSide::Front);
	return !Target->IsAlive();
}

void RecordPool(FCoopMenuDriverState& D, UWorld* World, const FString& Stage,
	const TOptional<FEISavedPool>& Pool, int64 Entity, bool bCorpse)
{
	const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetBoolField(TEXT("corpse"), bCorpse);
	Row->SetNumberField(TEXT("entity"), double(Entity));
	Row->SetNumberField(TEXT("observed_at"), FPlatformTime::Seconds());
	if (Pool)
	{
		Row->SetNumberField(TEXT("x"), Pool->X);
		Row->SetNumberField(TEXT("y"), Pool->Y);
		Row->SetNumberField(TEXT("r"), Pool->R);
		Row->SetNumberField(TEXT("life"), Pool->Life);
		Row->SetNumberField(TEXT("fade"), Pool->Fade);
		Row->SetNumberField(TEXT("alpha"), Pool->Alpha);
		Row->SetNumberField(TEXT("code"), Pool->Code);
		Row->SetNumberField(TEXT("turn"), Pool->Turn);
		Row->SetNumberField(TEXT("angle"), Pool->Angle);
		Row->SetNumberField(TEXT("age"), Pool->Age);
		Row->SetNumberField(TEXT("decals"), VisiblePoolDecals(World, *Pool));
	}
	else
	{
		Row->SetNumberField(TEXT("decals"), 0);
	}
	D.Report->SetObjectField(TEXT("pool_") + Stage, Row);
}

// Condition lines: true when the wait is over.
bool ChestPixel(const APlayerController& PC, const AEILever& Chest, FVector2D& Pixel)
{
	int32 W = 0, H = 0;
	PC.GetViewportSize(W, H);
	const FBox Bounds = Chest.GetComponentsBoundingBox(true);
	const FVector Origin = Chest.GetActorLocation() + FVector(0, 0, 60);
	for (const FVector& Aim : {Bounds.IsValid ? Bounds.GetCenter() : Origin, Origin})
		if (PC.ProjectWorldLocationToScreen(Aim, Pixel) && Pixel.X >= 0 && Pixel.Y >= 0 && Pixel.X < W && Pixel.Y < H
			&& EIPickLever(PC, Pixel.X, Pixel.Y) == &Chest) return true;
	return false;
}

bool Holds(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& What)
{
	UGameInstance* Instance = Fe->GetGameInstance();
	UWorld* World = Instance->GetWorld();
	TArray<FString> P;
	What.ParseIntoArray(P, TEXT(" "), true);
	if (P.IsEmpty()) return true;
	// "scripttrue EXPR" (the script host): an authored expression holds, read through the zone script's own
	// evaluator, e.g. "scripttrue Not(Any(i, Heroes, IsLess(84, GetY(i))))".
	if (P[0] == TEXT("scripttrue"))
	{
		auto* Script = World ? UEIScriptSubsystem::Get(World) : nullptr;
		double Number = 0;
		FString Error;
		return Script && Script->RecordedEval(What.RightChop(11).TrimStartAndEnd(), true, Number, Error) && Number != 0;
	}
	if (P[0] == TEXT("coverack")) return bool(D.CoverAck);
	if (P[0] == TEXT("lmpcast"))
	{
		// Once the guest has started the cast the AI can already be idle.
		// The enemy bar still knows exactly which unit the spell was paid for.
		auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		const auto* AI = !Guests.IsEmpty() && Guests[0] ? Cast<AEIUnitAI>(Guests[0]->GetController()) : nullptr;
		double Before = 0;
		if (!AI || !D.Report->TryGetNumberField(TEXT("armed_casts"), Before) || AI->CastsStarted <= Before) return false;
		const auto* Target = AI->UICombatTarget();
		if (!Target) return false;
		D.Report->SetNumberField(TEXT("lmpfog_cast_target"), Session->EntityOf(Target));
		D.Report->SetNumberField(TEXT("lmpfog_cast_x"), Target->LogicLocation().X);
		D.Report->SetNumberField(TEXT("lmpfog_cast_y"), Target->LogicLocation().Y);
		return true;
	}
	if (P[0] == TEXT("lmpnewseen"))
	{
		// CL-602 (guest): "lmpnewseen N": every body that was not among its subjects at "lmpfog mark", as its first
		// row showed it (polled each frame), until N of them have come.
		auto* PC = World ? Cast<AEICoopPlayerController>(Instance->GetFirstLocalPlayerController(World)) : nullptr;
		if (!PC) return false;
		for (const int64 Id : PC->HUDSubjects())
		{
			if (D.KnownSubjects.Contains(Id) || D.NewSubjects.Contains(Id)) continue;
			const auto* View = PC->HUDView(Id);
			if (!View || View->party) continue;
			D.NewSubjects.Add(Id, View->visible);
		}
		TArray<TSharedPtr<FJsonValue>> Shown;
		for (const auto& Pair : D.NewSubjects)
			if (Pair.Value) Shown.Add(MakeShared<FJsonValueNumber>(double(Pair.Key)));
		D.Report->SetArrayField(TEXT("lmpfog_first_visible_ids"), Shown);
		D.Report->SetNumberField(TEXT("lmpfog_spawn_seen"), D.NewSubjects.Num());
		D.Report->SetNumberField(TEXT("lmpfog_spawn_first_visible"), Shown.Num());
		return D.NewSubjects.Num() >= (P.Num() > 1 ? FCString::Atoi(*P[1]) : 1);
	}
	if (P[0] == TEXT("coverinterrupted"))
	{
		const FString Path = FPaths::Combine(FPaths::GetPath(D.ReportPath), TEXT(".."), TEXT("guest"), TEXT("report.json"));
		FString Text;
		TSharedPtr<FJsonObject> Report;
		return FFileHelper::LoadFileToString(Text, *Path)
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report)
			&& Report.IsValid() && Report->HasTypedField<EJson::Object>(TEXT("cover_interrupted_pending"));
	}
	if (P[0] == TEXT("poolprepared"))
	{
		FVector At;
		int64 Entity;
		return ReadHostPool(D, TEXT("prejoin"), At, Entity);
	}
	if (P[0] == TEXT("nearestseen"))
	{
		// SeatPadUnits checks visibility even while a fogged model is fading (CL-235, GH-128).
		return NearestProbeUnit(GuestPC(Instance, World), ENearProbe::Foe).Entity != 0;
	}
	if (P[0] == TEXT("poolaged"))
	{
		const auto Pool = PoolNear(World, D.PoolAt, 350.0, D.PoolsBeforeKill);
		return D.PoolEntity > 0 && Pool && Pool->Age >= 12;
	}
	if (P[0] == TEXT("poolrebaseline"))
	{
		auto* Guest = GuestPC(Instance, World);
		AActor* Current = Guest && Guest->HasGameplayBaseline() ? Guest->PresentationActor(Guest->GuestOwnEntity()) : nullptr;
		return Current && D.PoolBaselinesBefore >= 0 && Guest->BaselinesInstalled() > D.PoolBaselinesBefore;
	}
	if (P[0] == TEXT("enemybarready") || P[0] == TEXT("enemybarhidden"))
	{
		auto* Guest = GuestPC(Instance, World);
		const auto& Ids = D.EnemyBars.Ids;
		if (!Guest || Ids.Num() != 3) return false;
		for (int32 I = 0; I < Ids.Num(); ++I)
		{
			const auto* View = Guest->HUDView(Ids[I]);
			const auto* Actor = Cast<AEICoopReplica>(Guest->HUDSubject(Ids[I]));
			const bool bVisible = I != 0 || P[0] != TEXT("enemybarhidden");
			const float Fraction = I == 0 ? 0.5f : 1.0f;
			if (!View || !Actor || !View->alive || View->party || View->visible != bVisible
				|| Actor->IsHidden() == bVisible || View->maxHealth <= 0.0f
				|| !FMath::IsNearlyEqual(View->health / View->maxHealth, Fraction, 0.02f)) return false;
		}
		return true;
	}
	if (P[0] == TEXT("feedbackhidden") || P[0] == TEXT("feedbackshown") || P[0] == TEXT("feedbackwounded"))
	{
		auto* Guest = GuestPC(Instance, World);
		const auto& Sample = D.CombatFeedback;
		const auto* View = Guest ? Guest->HUDView(Sample.Entity) : nullptr;
		const auto* Replica = Guest ? Cast<AEICoopReplica>(Guest->HUDSubject(Sample.Entity)) : nullptr;
		if (!View || !Replica || !View->alive) return false;
		if (P[0] == TEXT("feedbackwounded")) return View->health < Sample.GuardHealth;
		const bool bWantVisible = P[0] == TEXT("feedbackshown");
		return View->visible == bWantVisible && Replica->IsHidden() != bWantVisible;
	}
	if (P[0] == TEXT("panelbuffexpired"))
	{
		const AEIUnit* Unit = D.PanelSubject.Get();
		return Unit && Unit->Buffs.find("strength") == Unit->Buffs.end();
	}
	if (P[0] == TEXT("panelwounded") || P[0] == TEXT("panelhidden"))
	{
		auto* Guest = GuestPC(Instance, World);
		const auto* View = Guest ? Guest->HUDView(D.PanelTarget) : nullptr;
		if (P[0] == TEXT("panelhidden")) return Guest && (!View || !View->visible);
		return View && View->health < D.PanelUnwoundedHP;
	}
	if (P[0] == TEXT("panelenemy"))
	{
		auto* Guest = GuestPC(Instance, World);
		const int64 Enemy = Guest ? PickEntity(D, Fe, TEXT("chat"), Guest) : 0;
		const auto* View = Guest ? Guest->HUDView(Enemy) : nullptr;
		return View && View->visible && View->alive && !View->party;
	}
	if (P[0] == TEXT("panelattack"))
	{
		// CL-441: the guest's pointer over the panel's unit offers the attack once the host's hate has reached it.
		auto* Guest = GuestPC(Instance, World);
		return Guest && D.PanelTarget > 0 && Guest->HUDContextCursor(D.PanelTarget) == ei::cursor::Attack;
	}
	if (P[0] == TEXT("immediaterawack"))
	{
		const auto* Guest = GuestPC(Instance, World);
		return Guest && D.ImmediateRawSequence > 0 && Guest->GuestRecord().Acknowledged >= D.ImmediateRawSequence;
	}
	if (P[0] == TEXT("immediatespells") || P[0] == TEXT("immediatebelt"))
	{
		const auto* Guest = GuestPC(Instance, World);
		const auto* Hud = Guest ? Cast<AEIHUD>(Guest->GetHUD()) : nullptr;
		const auto* Hero = Guest && Guest->GuestRecord().bHero ? &Guest->GuestRecord().Hero : nullptr;
		if (!Hud || !Hero) return false;
		if (P[0] == TEXT("immediatebelt"))
			return Hud->BeltFilled > 0 && !Hero->QuickItems.IsEmpty() && !Hero->QuickItems[0].Contains(TEXT("~"));
		// For a wait that fails: the bar as the guest last drew it.
		D.Report->SetStringField(TEXT("immediatespells_bar"), FString::Printf(TEXT("tiles %d dimmed %d cells %s"), Hud->SpellTiles,
			Hud->SpellDimmed, *FString::Join(Hud->SpellCells, TEXT(","))));
		return Hud->SpellTiles == 3 && Hud->SpellDimmed == 0
			&& Hud->SpellCells == TArray<FString>{TEXT("lightning"), TEXT("fireball"), TEXT("healing")};
	}
	if (P[0] == TEXT("companionfree"))
	{
		// The opening narration can occupy Zak for tens of seconds.
		// Wait for the same action that a HUD move will ask for.
		auto* Guest = GuestPC(Instance, World);
		if (!Guest) return false;
		const auto Context = Guest->HUDContext();
		for (const int64 Id : Guest->HUDParty())
		{
			if (Id == Guest->GuestOwnEntity()) continue;
			const auto* View = Guest->HUDView(Id);
			if (View && ei::unitview::canRequest(*View, Context.player, Context.epoch, ei::unitview::Action::Move)) return true;
		}
		return false;
	}
	if (P.Num() == 2 && P[0] == TEXT("spell_permission"))
	{
		auto* Guest = GuestPC(Instance, World);
		const auto* View = Guest ? Guest->HUDView(Guest->GuestOwnEntity()) : nullptr;
		const bool bExpected = P[1] == TEXT("1");
		return View && !View->spells.empty() && View->spells.back().code == "healing"
			&& ((View->enabledActions & ei::unitview::bit(ei::unitview::Action::Cast)) != 0) == bExpected;
	}
	if (P[0] == TEXT("gliding"))
	{
		auto* Guest = GuestPC(Instance, World);
		const int64 Entity = Guest ? Guest->GuestOwnEntity() : 0;
		const auto* View = Entity ? Guest->HUDView(Entity) : nullptr;
		const auto* Actor = Entity ? Guest->HUDSubject(Entity) : nullptr;
		if (!View || !Actor) return false;
		// For a failed wait: the most the drawn hero stood off its newest pose, and how far it
		// has gone from the mark (whether it walked at all), both in cm.
		const double Off = FVector::Dist2D(Actor->GetActorLocation(), FVector(View->feet[0], View->feet[1], View->feet[2]));
		const FVector* Mark = D.Marks.Find(TEXT("move"));
		double Max = 0;D.Report->TryGetNumberField(TEXT("gliding_max_cm"), Max);
		D.Report->SetNumberField(TEXT("gliding_max_cm"), FMath::Max(Max, Off));
		if (Mark) D.Report->SetNumberField(TEXT("gliding_walked_cm"), FVector::Dist2D(Actor->GetActorLocation(), *Mark));
		D.Report->SetBoolField(TEXT("gliding_ticking"), Actor->IsActorTickEnabled());
		if (const auto* Replica = Cast<AEICoopReplica>(Actor))
		{
			// Playback behind its newest pose (s, below zero: holding it) and the distance it keeps.
			double Lo = 1e9, Hi = -1e9;
			D.Report->TryGetNumberField(TEXT("gliding_lag_min"), Lo);D.Report->TryGetNumberField(TEXT("gliding_lag_max"), Hi);
			D.Report->SetNumberField(TEXT("gliding_lag_min"), FMath::Min(Lo, Replica->PlaybackLag()));
			D.Report->SetNumberField(TEXT("gliding_lag_max"), FMath::Max(Hi, Replica->PlaybackLag()));
			D.Report->SetNumberField(TEXT("gliding_delay"), Replica->PlaybackDelay());
			D.Report->SetNumberField(TEXT("gliding_serial"), double(Replica->MotionSerial()));
		}
		return Actor->IsActorTickEnabled() && Off > 1.;
	}
	if (P[0] == TEXT("weaponheld")) return D.HeldWeaponOrder.IsSet();
	if (P[0] == TEXT("weaponack") || (P.Num() == 2 && (P[0] == TEXT("weaponactive")
		|| P[0] == TEXT("weapontextchanged") || P[0] == TEXT("weaponidchanged") || P[0] == TEXT("equippedcell"))))
	{
		auto* Guest = GuestPC(Instance, World);
		const auto* Hero = Guest && Guest->GuestRecord().bHero ? &Guest->GuestRecord().Hero : nullptr;
		if (!Hero) return false;
        const auto Equipment=EIEquipmentView::Read(Guest);
		if (P[0] == TEXT("weaponack")) return D.SentWeaponSequence > 0 && Guest->GuestRecord().Acknowledged >= D.SentWeaponSequence;
		const int32 Cell = FCString::Atoi(*P[1]);
		if (P[0] == TEXT("equippedcell")) return Equipment.Ready && Equipment.Active == Cell;
		if (P[0] == TEXT("weaponactive"))
		{
			const auto* Hud = Cast<AEIHUD>(Guest->GetHUD());
			return Hud && Hud->WeaponCells == 3 && Hud->WeaponTiles >= 3
				&& Hud->WeaponActive == Cell && Equipment.Active == Cell;
		}
		const TArray<FString> Cells = Equipment.Weapons;
		if (!Cells.IsValidIndex(Cell) || !Equipment.Instances.IsValidIndex(Cell)) return false;
		if (P[0] == TEXT("weapontextchanged")) return Cells[Cell] != D.CachedWeaponText;
		return Equipment.Instances[Cell] != D.CachedWeaponId;
	}
	const FProjectilePairSample& Projectile = D.Projectile;
	if (P[0] == TEXT("projectileready"))
	{
		const AEIUnit* Shooter = Projectile.Shooter.Get();
		const auto* AI = Shooter ? Cast<AEIUnitAI>(Shooter->GetController()) : nullptr;
		return AI && Shooter->IsAlive() && !Shooter->bScriptBlocked && !AI->DirectInputBusy();
	}
	if (P[0] == TEXT("projectiletarget") && P.Num() == 2)
	{
		auto* Guest = GuestPC(Instance, World);
		return Guest && ProjectileTarget(*Guest, P[1]) > 0;
	}
    if (P[0] == TEXT("meleetapturned"))
    {
        const AEIUnit* Shooter = Projectile.Shooter.Get();
        const auto* AI = Shooter ? Cast<AEIUnitAI>(Shooter->GetController()) : nullptr;
        return AI && AI->DirectInputPending() && FMath::Abs(AI->DirectAimDirection().X) < .4f;
    }
	if (P[0] == TEXT("projectilefly"))
		return Projectile.Samples >= 3 && Projectile.Last.X - Projectile.First.X > 250.0 && Projectile.bRendered;
	if (P[0] == TEXT("projectilelanded")) return AEIMissile::Arrived > Projectile.Arrivals;
	if (P[0] == TEXT("projectileended")) return Projectile.ArrowId != 0 && !Projectile.Arrow.IsValid();
	if (P[0] == TEXT("projectilehp"))
	{
		auto* Guest = GuestPC(Instance, World);
		const auto* Target = Guest ? Guest->HUDView(Projectile.Target) : nullptr;
		return Target && FMath::IsNearlyEqual(Target->health, 100.0f - ProjectileDamage, 0.05f);
	}
	if (P[0] == TEXT("target")) {auto S = Fe->Screen();return S.IsValid() && S->HasTarget(P[1]);}
	if (P[0] == TEXT("players")) return Fe->Players().Num() >= FCString::Atoi(*P[1]);
	if (P[0] == TEXT("status")) return !Fe->Status.IsEmpty();
	if (P[0] == TEXT("dir"))
	{
		// Asks the directory again until the host's game is listed (the screen's Refresh).
		if (!Fe->Directory()) return false;
		if (Fe->Directory()->Listed().Num() >= 1) return true;
		if (!Fe->Directory()->Busy() && Fe->Screen().IsValid()) Fe->Screen()->PressTarget(TEXT("refresh"));
		return false;
	}
	if (P[0] == TEXT("loadedsolo"))
		if (const auto* Play = PlayMode(World)) return Play->IsLoadedFromSave();
	if (P[0] == TEXT("menu")) return World && Cast<AEIMenuGameMode>(World->GetAuthGameMode()) != nullptr;
	// "warm": a world plays and the first start's shader warmup cover is gone (a fresh package compiles first).
	if (P[0] == TEXT("warm")) return World && World->HasBegunPlay() && !EIShaderWarmup::Active();
	if (P[0] == TEXT("signpost"))
	{
		const auto* Menu = World ? Cast<AEIMenuGameMode>(World->GetAuthGameMode()) : nullptr;
		return Menu && !Menu->StartupScenePending() && Menu->MenuFree();
	}
	if (P[0] == TEXT("hosting")) return Fe->IsHosting();
	if (P[0] == TEXT("retrypaths"))
	{
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto Guests = Session ? Session->ConnectedGuestHeroes() : TArray<AEIUnit*>();
		auto* Host = World ? AEIPlayGameMode::MainHero(World) : nullptr;
		if (!Host || Guests.Num() != 1) return false;
		for (auto* U : {Host, Guests[0]})
		{
			const auto* AI = Cast<AEIUnitAI>(U->GetController());
			if (!AI || AI->GetMoveStatus() != EPathFollowingStatus::Moving) return false;
		}
		return true;
	}
	if (P[0] == TEXT("startready"))
	{
		const auto* Session = UEICoopSessionSubsystem::Get(World);
		return World && Session && Session->CanStart(World->GetFirstPlayerController());
	}
	if (P[0] == TEXT("lobby")) return Fe->IsHosting() && Fe->HostPort > 0 && Fe->Screen().IsValid() && Fe->Screen()->HasTarget(TEXT("ok"));
	if (P[0] == TEXT("ingame"))
	{
		if (D.bAutoHero && Fe->ChoosingHero() && !Fe->HeroPickTaken()) Fe->AnswerHero(nullptr);
		return Fe->InGame();
	}
	if (P[0] == TEXT("heroasked")) return Fe->ChoosingHero();
	if (P[0] == TEXT("chess-board"))
	{
		const auto* Arena = Cast<AEIArenaGameMode>(PlayMode(World));
		return Arena && Arena->OnlineSession() && Arena->Run();
	}
	// A guest in the host's lobby: connected, before the game (GitHub #187).
	if (P[0] == TEXT("guestlobby")) return World && World->GetNetMode() == NM_Client && !Fe->InGame();
	if (P[0] == TEXT("lan")) return Fe->Lan() && Fe->Lan()->Games().Num() >= 1;
	if (P[0] == TEXT("chat"))
	{
		// Any chat line since the last one matched, not only the overlay's last line: in a
		// long frame (a travel's load) a notice can follow the line before this is asked.
		const FString Want = What.RightChop(5);
		for (int32 I = D.ChatsSeen; I < D.Chats.Num(); ++I)
			if (D.Chats[I]->AsString().Contains(Want)) {D.ChatsSeen = I + 1;return true;}
		// A notice (no speaker) is only on the overlay.
		if (!Fe->Overlay().IsValid() || !Fe->Overlay()->LastLine().Contains(Want)) return false;
		D.ChatsSeen = D.Chats.Num();
		return true;
	}
	if (P[0] == TEXT("zone"))
	{
		if (auto* Mode = PlayMode(World)) return Mode->CurrentZone == P[1] && Fe->InGame();
		return Fe->CurrentGuestZone() == P[1];
	}
	if (P[0] == TEXT("chest_skill_seen"))
	{
		auto* Guest = GuestPC(Instance, World);
		const float* Skill = Guest ? Guest->GuestRecord().LeverSkills.Find(OwnHeroEntity(Guest)) : nullptr;
		return Skill && FMath::IsNearlyEqual(*Skill, FCString::Atof(*P[1]));
	}
	// The guest's view of its own hero says spell SLOT is unusable and carries what it lacks.
	if (P[0] == TEXT("spellunfit") && P.Num() == 2)
	{
		auto* Guest = GuestPC(Instance, World);
		const auto* Own = Guest ? Guest->HUDView(OwnHeroEntity(Guest)) : nullptr;
		const int32 Slot = FCString::Atoi(*P[1]);
		return Own && Slot >= 0 && Slot < int32(Own->spells.size()) && !Own->spells[size_t(Slot)].usable && !Own->spells[size_t(Slot)].needs.empty();
	}
	// gz1h RChest#3#0: the lock stays at spawn for rchest >= 15. Otherwise SetCP moves it after Sleep(5).
	if (P[0] == TEXT("gz1h_chest_placed"))
	{
		const auto* Map = AEIMapActor::Find(World);
		const auto* Chest = Map ? Map->FindLever(3340943) : nullptr;
		const auto* Script = UEIScriptSubsystem::Get(World);
		if (!Chest || !Script) return false;
		const double X = Script->Var("rchest") < 15 ? 22000.0 : 6700.0;
		return FVector::DistSquared2D(Chest->GetActorLocation(), FVector(X, -31600.0, 0.0)) < 1.0;
	}
	if (P[0] == TEXT("chest_still") && P.Num() == 2)
	{
		const auto* Map = AEIMapActor::Find(World);
		const auto* Chest = Map ? Map->FindLever(FCString::Atoi64(*P[1])) : nullptr;
		if (!Chest) return false;
		const double Now = FPlatformTime::Seconds();
		if (!Chest->GetActorLocation().Equals(D.ChestStillAt, 1.0)) {D.ChestStillAt = Chest->GetActorLocation(); D.ChestStillSince = Now; return false;}
		if (Now - D.ChestStillSince < 2.0) return false;
		D.ChestStillAt = FVector(TNumericLimits<double>::Max());
		return true;
	}
	if (P[0] == TEXT("chest_hovered") && P.Num() == 2)
	{
		auto* Guest = GuestPC(Instance, World);
		auto* Host = Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World));
		AEICampaignViewController* Controller = Guest ? static_cast<AEICampaignViewController*>(Guest) : Host;
		const auto* Map = AEIMapActor::Find(World);
		const auto* Chest = Map ? Map->FindLever(FCString::Atoi64(*P[1])) : nullptr;
		if (!Controller || !Chest) return false;
		float X = 0, Y = 0;
		if (PointingAtLever(*Controller, *Chest, X, Y) && !Controller->FieldPointerUnit())
		{
			const double Now = FPlatformTime::Seconds();
			if (D.ChestHoverSince == 0.0) D.ChestHoverSince = Now;
			if (Now - D.ChestHoverSince < 0.8) return false;
			D.ChestHoverSince = 0.0;
			return true;
		}
		D.ChestHoverSince = 0.0;
		FVector2D Pixel;
		if (ChestPixel(*Controller, *Chest, Pixel))
		{
			if (Host) Host->PlaceCursor(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
			else Controller->SetMouseLocation(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
			SlateMove(Instance, Pixel);
		}
		else if (Guest) Guest->FieldLookAt(Chest->GetActorLocation());
		return false;
	}
	if (P[0] == TEXT("noguesthero"))
	{
		// The guest's hero is gone from this world (it left for a base of its own).
		const auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
		return Session && Session->GuestHeroes().Num() == 0;
	}
	if (P[0] == TEXT("noguestpeer"))
	{
		// No guest connected any more (its hero may still stand here, kept for its return).
		const auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
		return Session && Session->GameplayGuestCount() == 0;
	}
	if (P[0] == TEXT("guesthero"))
	{
		const auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
		return Session && Session->GuestHeroes().Num() >= 1 && Session->GameplayGuestReady();
	}
	if (P[0] == TEXT("field_line") && P.Num() >= 2)
	{
		const auto* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
		const FString Needle = What.Mid(What.Find(TEXT(" ")) + 1);
		return GS && GS->Messages.ContainsByPredicate([&](const FEIMessage& M) { return M.Text.Contains(Needle); });
	}
	if (P[0] == TEXT("hudready"))
	{
		auto* PC = GuestPC(Instance, World);
		return PC && PC->HasGameplayBaseline() && OwnHeroEntity(PC) != 0;
	}
	{
		auto* DriverCamp = World ? UEICampSubsystem::Get(World) : nullptr;
		auto* DriverTalk = World ? UEIBriefingSubsystem::Get(World) : nullptr;
		auto* GuestSide = GuestPC(Instance, World);
		auto* HostMode = PlayMode(World);
		if (P[0] == TEXT("campopen")) return DriverCamp && DriverCamp->IsOpen();
		if (P[0] == TEXT("campclosed")) return DriverCamp && !DriverCamp->IsOpen();
		if (P[0] == TEXT("view")) return GuestSide && GuestSide->GuestRecord().bHero;
		if (P[0] == TEXT("village")) return GuestSide ? GuestSide->GuestRecord().bVillage : UEIBriefingSubsystem::IsVillage(World);
		if (P[0] == TEXT("topics")) return DriverTalk && DriverTalk->Box() && DriverTalk->Box()->Mode == SEIDialogBox::EMode::Topics;
		if (P[0] == TEXT("talking")) return DriverTalk && DriverTalk->IsTalking();
		if (P[0] == TEXT("talkphrase") && P.Num() == 2)
			return DriverTalk && DriverTalk->IsTalking() && DriverTalk->Box() && DriverTalk->Box()->Phrase == FCString::Atoi(*P[1]);
		if (P[0] == TEXT("talkdone")) return DriverTalk && !DriverTalk->IsActive();
		if (P[0] == TEXT("shop")) return DriverCamp && DriverCamp->IsOpen() && DriverCamp->ShopId != 0;
		const auto* ScreenSeat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
		if (P[0] == TEXT("map")) return ScreenSeat && ScreenSeat->SeatMapUp();
		if (P[0] == TEXT("nomap")) return !ScreenSeat || !ScreenSeat->SeatMapUp();
		if (P[0] == TEXT("merged")) return Fe->MergedCount >= FCString::Atoi(*P[1]);
		if (P[0] == TEXT("quicksaved")) return UGameplayStatics::DoesSaveGameExist(EISaves::StorageSlot(TEXT("quick")), 0);
		if (P[0] == TEXT("hostleavebox") || P[0] == TEXT("leavebox")) return ScreenSeat && ScreenSeat->IsLeaveBoxUp();
		if (P[0] == TEXT("corpseseen") && GuestSide) return PickEntity(D, Fe, TEXT("corpse"), GuestSide) != 0;
		if (P[0] == TEXT("guestproto"))
		{
			if (GuestSide) return GuestSide->GuestRecord().bHero && GuestSide->GuestRecord().Hero.Prototype.Contains(What.RightChop(11));
			auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
			const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			return !Guests.IsEmpty() && Guests[0]->Prototype.Contains(What.RightChop(11));
		}
		if (P[0] == TEXT("escmenu") || P[0] == TEXT("noescmenu"))
			return ScreenSeat && ScreenSeat->FieldEscMenuUp() == (P[0] == TEXT("escmenu"));
		if (P[0] == TEXT("objectives")) return ScreenSeat && ScreenSeat->FieldObjectives() && ScreenSeat->FieldObjectives()->IsUp();
		if (const auto* Hud = GuestSide ? Cast<AEIHUD>(GuestSide->GetHUD()) : nullptr)
		{
			if (P[0] == TEXT("tutorial") && P.Num() > 1)
				return Hud->TutorialHintShown() && Hud->Tutorial.current == TCHAR_TO_UTF8(*P[1]);
			if (P[0] == TEXT("tutorialexpanded")) return Hud->TutorialHintShown() && Hud->Tutorial.expanded;
			if (P[0] == TEXT("tutorialhidden")) return !Hud->TutorialHintShown();
			if (P[0] == TEXT("tutorialguide")) return Hud->IsGuideUp();
			if (P[0] == TEXT("notutorialguide")) return !Hud->IsGuideUp();
		}
		if (P[0] == TEXT("nearhost") && GuestSide)
		{
			return !GuestSide->GuestRecord().Hostile.IsEmpty();
		}
		if (P[0] == TEXT("sidequest"))
		{
			const auto* Campaign = World ? UEICampaignSubsystem::Get(World) : nullptr;
			const FString* State = Campaign ? Campaign->SideQuests.Find(P[1]) : nullptr;
			return State && *State == P[2];
		}
		if (P[0] == TEXT("herofree") && World)
		{
			// Host: no script holds its hero (a new game's opening does, for a while).
			const auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
			const AEIUnit* Hero = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr;
			return Hero && !Hero->bScriptBlocked;
		}
		if (P[0] == TEXT("fogfading") && World)
		{
			// Some body on this seat is drawn part-way through the fog's fade, a host's unit or a guest's replica.
			const auto Part = [](const AActor* A, float Shown) { return !A->IsHidden() && Shown > 0.02f && Shown < 0.98f; };
			for (TActorIterator<AEIUnit> It(World); It; ++It) if (Part(*It, It->FogShown)) return true;
			for (TActorIterator<AEICoopReplica> It(World); It; ++It) if (Part(*It, It->FogShown)) return true;
			return false;
		}
		if (P[0] == TEXT("clock") && GuestSide) return GuestSide->GuestRecord().Clock == FCString::Atoi(*P[1]);
		if (P[0] == TEXT("hostgait") || P[0] == TEXT("hostdefensive") || P[0] == TEXT("hostguestidle"))
		{
			auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
			const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			if (Guests.IsEmpty()) return false;
			if (P[0] == TEXT("hostguestidle"))
			{
				const auto* AI = Cast<AEIUnitAI>(Guests[0]->GetController());
				return Guests[0]->IsAlive() && AI && AI->IsIdle();
			}
			return P[0] == TEXT("hostgait") ? Guests[0]->Gait() == FCString::Atoi(*P[1]) : !Guests[0]->bAggressive;
		}
		if (P[0] == TEXT("trophy") && P.Num() > 1)
		{
			const auto* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
			return GS && GS->TrophyIds.Contains(P[1]);
		}
		if (P[0] == TEXT("hostlooted"))
		{
			// CL-218: the host's own hero has taken a body.
			const AEIUnit* Main = HostMode ? AEIPlayGameMode::MainHero(HostMode) : nullptr;
			const auto* AI = Main ? Cast<AEIUnitAI>(Main->GetController()) : nullptr;
			return AI && AI->LootsTaken > 0;
		}
		if (P[0] == TEXT("hosthit"))
		{
			const AEIUnit* T = D.HostTarget.Get();
			return !T || !T->IsAlive() || T->HP < T->Stats.MaxHP;
		}
		if (P[0] == TEXT("noway"))
		{
			auto* Data = World ? UEIGameDataSubsystem::Get(World) : nullptr;
			FString Line = Data && Data->IsOpen() ? Data->TextLine(TEXT("string no_way")) : FString();
			Line.TrimStartAndEndInline();
			if (Line.IsEmpty()) return false;
			D.Report->SetStringField(TEXT("exit_line"), Line);
			if (Fe->Overlay().IsValid() && Fe->Overlay()->LastLine().Contains(Line)) return true;
			// Observe the field log even while the player has folded it away.
			const auto* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
			return GS && GS->Messages.ContainsByPredicate([&Line](const FEIMessage& M) {return M.Text.Contains(Line);});
		}
		if (P[0] == TEXT("gameover")) return GuestSide ? GuestSide->SeatNoticeUp() : HostMode && HostMode->IsGameOver();
		if (P[0] == TEXT("ownedhireready") && GuestSide)
		{
			const auto Context = GuestSide->HUDContext();
			const auto& Followers = GuestSide->GuestRecord().FollowerEntities;
			const auto* View = Followers.IsEmpty() ? nullptr : GuestSide->HUDView(Followers[0]);
			return GuestSide->HasGameplayBaseline() && View && ei::unitview::canSelectOwned(*View, Context.player, Context.epoch);
		}
		if (P[0] == TEXT("hireblocked") && GuestSide)
		{
			const auto& Hires = GuestSide->GuestRecord().Followers;
			return !Hires.IsEmpty() && Hires[0].bScriptBlocked;
		}
		if (P[0] == TEXT("herodead"))
		{
			if (GuestSide) return GuestSide->GuestRecord().bHero && GuestSide->HasGameplayBaseline() && !GuestSide->GuestHeroAlive();
			const AEIUnit* Main = HostMode ? AEIPlayGameMode::MainHero(HostMode) : nullptr;
			return Main && !Main->IsAlive();
		}
		if (P[0] == TEXT("heroalive"))
		{
			if (GuestSide) return GuestSide->GuestRecord().bHero && GuestSide->GuestHeroAlive();
			const AEIUnit* Main = HostMode ? AEIPlayGameMode::MainHero(HostMode) : nullptr;
			return Main && Main->IsAlive();
		}
		if (P[0] == TEXT("guestsbelowy") && P.Num() > 1)
		{
			// The host's guest heroes all alive and south of the script's y (EIScriptSubsystem EIOf: -Y / 100), e.g.
			// past bz1h's escape line (CL-152).
			auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
			const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			const double Line = FCString::Atod(*P[1]);
			return !Guests.IsEmpty() && Guests.FilterByPredicate([Line](const AEIUnit* G)
				{ return !G || !G->IsAlive() || -G->GetActorLocation().Y / 100.0 >= Line; }).IsEmpty();
		}
		if (P[0] == TEXT("guestdead") || P[0] == TEXT("guestalive"))
		{
			auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
			const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			return !Guests.IsEmpty() && Guests[0]->IsAlive() == (P[0] == TEXT("guestalive"));
		}
		if (P[0] == TEXT("moneyat"))
		{
			const auto* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
			return GS && GS->Money >= FCString::Atoi(*P[1]);
		}
	}
	if (P[0] == TEXT("moved"))
	{
		const AActor* Hero = OwnHero(Instance, World);
		const FVector* Mark = D.Marks.Find(TEXT("move"));
		return Hero && Mark && FVector::Dist2D(Hero->GetActorLocation(), *Mark) >= FCString::Atof(*P[1]) * 100.0f;
	}
	return EINetDriver::Holds(Fe, P);
}
void Record(FCoopMenuDriverState& D, const FString& Key, double Value) {D.Report->SetNumberField(Key, Value);}

void RecordFieldLog(FCoopMenuDriverState& D, const FString& Pre, const AEIHUD& Hud)
{
	D.Report->SetBoolField(Pre + TEXT("log_visible"), Hud.IsFieldLogShown());
	D.Report->SetBoolField(Pre + TEXT("log_open"), Hud.MessageLog().open);
	Record(D, Pre + TEXT("log_mode"), Hud.MessageLog().mode);
	Record(D, Pre + TEXT("log_message_lines"), Hud.LogLines[0]);
	D.Report->SetStringField(Pre + TEXT("log_listing"), FString::Join(Hud.CollectedItemLines(), TEXT("\n")));
	if (const auto* GS = Hud.GetWorld()->GetGameState<AEIPlayGameState>())
	{
		TArray<FString> Messages, Colours, Trophies;
		for (const FEIMessage& Message : GS->Messages)
		{
			Messages.Add(Message.Text);
			Colours.Add(Message.Color.ToFColor(true).ToHex().Left(6));
		}
		for (int32 I = 0; I < GS->TrophyIds.Num(); ++I)
			Trophies.Add(FString::Printf(TEXT("%s[%d]"), *GS->TrophyIds[I], GS->TrophyCounts[I]));
		D.Report->SetStringField(Pre + TEXT("log_messages"), FString::Join(Messages, TEXT("\n")));
		D.Report->SetStringField(Pre + TEXT("log_colors"), FString::Join(Colours, TEXT("\n")));
		D.Report->SetStringField(Pre + TEXT("log_trophies"), FString::Join(Trophies, TEXT("\n")));
	}
}
// What this process's camp screen reads: the hero's copy on a guest, the hero on the host.
void HeroFields(FCoopMenuDriverState& D, const FString& Prefix, const AEIUnit* U, UWorld* World)
{
	if (!U) {D.Report->SetBoolField(Prefix + TEXT("none"), true);return;}
	D.Report->SetStringField(Prefix + TEXT("proto"), U->Prototype);
	D.Report->SetStringField(Prefix + TEXT("name"), U->DisplayName);
	D.Report->SetStringField(Prefix + TEXT("weapons"), FString::Join(U->Weapons, TEXT(",")));
	D.Report->SetStringField(Prefix + TEXT("armors"), FString::Join(U->Armors, TEXT(",")));
	D.Report->SetStringField(Prefix + TEXT("belt"), FString::Join(U->QuickItems, TEXT(",")));
	D.Report->SetStringField(Prefix + TEXT("spells"), FString::Join(U->Spells, TEXT(",")));
	Record(D, Prefix + TEXT("experience"), U->Experience);
	Record(D, Prefix + TEXT("gait"), U->Gait());
	D.Report->SetBoolField(Prefix + TEXT("aggressive"), U->bAggressive);
	TArray<FString> Skills;
	for (int32 V : U->Skills) Skills.Add(FString::FromInt(V));
	D.Report->SetStringField(Prefix + TEXT("skills"), FString::Join(Skills, TEXT(",")));
	if (const auto* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr)
	{
		Record(D, Prefix + TEXT("money"), GS->Money);
		int32 Count = 0;
		for (const auto& Pair : GS->Bag) Count += Pair.Value;
		Record(D, Prefix + TEXT("bag"), Count);
		TArray<FString> Keys;
		GS->Bag.GetKeys(Keys);
		D.Report->SetStringField(Prefix + TEXT("bag_items"), FString::Join(Keys, TEXT(",")));
	}
}
void CharacterFields(FCoopMenuDriverState& D, const FString& Prefix, const FEICharacterView* U, UWorld* World)
{
	if (!U) {D.Report->SetBoolField(Prefix + TEXT("none"), true);return;}
	Record(D, Prefix + TEXT("entity"), int64(U->Equipment.Entity));
	D.Report->SetStringField(Prefix + TEXT("proto"), U->Prototype);
	D.Report->SetStringField(Prefix + TEXT("name"), U->DisplayName);
	D.Report->SetStringField(Prefix + TEXT("weapons"), FString::Join(U->Weapons, TEXT(",")));
	D.Report->SetStringField(Prefix + TEXT("armors"), FString::Join(U->Armors, TEXT(",")));
	D.Report->SetStringField(Prefix + TEXT("belt"), FString::Join(U->QuickItems, TEXT(",")));
	D.Report->SetStringField(Prefix + TEXT("spells"), FString::Join(U->Spells, TEXT(",")));
	Record(D, Prefix + TEXT("experience"), U->Experience);
	int32 Gait=2;bool Aggressive=true;
    if(const auto* Native=U->Equipment.Native.Get()){Gait=Native->Gait();Aggressive=Native->bAggressive;}
    else if(auto* PC=World?Cast<AEICoopSessionPlayerController>(World->GetFirstPlayerController()):nullptr)
    {
        // A guest's unit: gait and mode are its view's (CL-36).
        if(const auto* View=PC->HUDView(int64(U->Equipment.Entity))){Gait=ei::unitview::gait(*View);Aggressive=View->aggressive;}
    }
    Record(D,Prefix+TEXT("gait"),Gait);D.Report->SetBoolField(Prefix+TEXT("aggressive"),Aggressive);
	TArray<FString> Skills;
	for (int32 V : U->Training.skills) Skills.Add(FString::FromInt(V));
	D.Report->SetStringField(Prefix + TEXT("skills"), FString::Join(Skills, TEXT(",")));
	if (const auto* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr)
	{
		Record(D, Prefix + TEXT("money"), GS->Money);
		int32 Count = 0;
		for (const auto& Pair : GS->Bag) Count += Pair.Value;
		Record(D, Prefix + TEXT("bag"), Count);
		TArray<FString> Keys;
		GS->Bag.GetKeys(Keys);
		D.Report->SetStringField(Prefix + TEXT("bag_items"), FString::Join(Keys, TEXT(",")));
	}
}
// CL-943/944/945. Read the same facts the field uses for the leader on this seat. The quick-cast
// list asks the reverse question (is the candidate hostile to the caster?).
FNearProbe NearestProbeUnit(APlayerController* Local, ENearProbe Kind)
{
	auto* Guest = Cast<AEICoopSessionPlayerController>(Local);
	FVector From = FVector::ZeroVector;
	TArray<FEISeatPadUnit> Units;
	if (Kind == ENearProbe::Approach)
	{
		// Guest transport setup for #128. The host already sent the hero's hostile IDs, including
		// nearby units still in fog. Only this walk into sight needs their pre-visibility positions.
		const AActor* Hero = Guest ? Guest->HUDSubject(Guest->GuestOwnEntity()) : nullptr;
		if (!Hero) return {};
		From = Hero->GetActorLocation();
		for (const int64 Id : Guest->GuestRecord().Hostile)
		{
			AActor* Body = Guest->HUDSubject(Id);
			const auto* View = Body ? Guest->HUDView(Id) : nullptr;
			if (!View) continue;
			auto& U = Units.AddDefaulted_GetRef();
			U.Unit = uint64(Id);
			U.Body = Body;
			U.At = Body->GetActorLocation();
			U.bAlive = View->alive;
			U.bPlayerUnit = View->party;
			U.bEnemy = true;
		}
	}
	else
	{
		const auto Read = [&](const auto* Seat)
		{
			return Seat && Seat->FieldPadUnits(Seat->FieldDirectLeader(), From, Units);
		};
		const bool bReady = Guest ? Read(Guest) : Read(Cast<AEIPlayerController>(Local));
		if (!bReady) return {};
	}

	FVector2D Size = FVector2D::ZeroVector;
	if (Kind == ENearProbe::ScreenFoe) Size = ViewportSize(Local->GetGameInstance());
	auto* Session = UEICoopSessionSubsystem::Get(Local);
	FNearProbe Best;
	double Distance = TNumericLimits<double>::Max();
	for (const FEISeatPadUnit& U : Units)
	{
		if (!U.Body || U.bPlayerUnit) continue;
		if (Kind == ENearProbe::Corpse ? !U.bLootable : !U.bAlive || !U.bEnemy) continue;
		const double D = FVector::DistSquared2D(From, U.At);
		if (D > Distance) continue;
		FVector2D Pixel = FVector2D::ZeroVector;
		if (Kind == ENearProbe::ScreenFoe && (!Local->ProjectWorldLocationToScreen(U.Body->GetActorLocation(), Pixel)
			|| Pixel.X < 0 || Pixel.X >= Size.X || Pixel.Y < 0 || Pixel.Y >= Size.Y)) continue;
		// Resolve the seat's key to the same network ID in both reports.
		const int64 Entity = Guest ? int64(U.Unit) : (Session ? Session->EntityOf(Cast<AEIUnit>(U.Body)) : 0);
		// Coincident bodies may arrive in different orders on the two seats.
		if (D == Distance && Entity >= Best.Entity) continue;
		Best = {U.Body, Entity, Pixel};
		Distance = D;
	}
	return Best;
}

// Who a world click is aimed at: a number, the last chat line's number, the own hero,
// the host's or the nearest hostile.
int64 PickEntity(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Spec, AEICoopSessionPlayerController* PC)
{
	if (Spec.IsNumeric()) return FCString::Atoi64(*Spec);
	if (Spec == TEXT("chat") && Fe->Overlay().IsValid())
	{
		TArray<FString> Words;
		Fe->Overlay()->LastLine().ParseIntoArray(Words, TEXT(" "), true);
		return Words.IsEmpty() ? 0 : FCString::Atoi64(*Words.Last());
	}
	if (!PC) return 0;
	if (Spec == TEXT("own")) return PC->GuestOwnEntity();
	if (Spec == TEXT("nearest")) return NearestProbeUnit(PC, ENearProbe::Foe).Entity;
	if (Spec == TEXT("corpse")) return NearestProbeUnit(PC, ENearProbe::Corpse).Entity;
	if (Spec == TEXT("otherhero"))
	{
		for (const int64 Id : PC->HUDSubjects()) if (Id != PC->GuestOwnEntity() && PC->HUDHero(Id)) return Id;
	}
	return 0;
}
// A unit's figure on the screen, where a player would point.
// Click the same shown part on either seat. A lying figure can be offset from its actor point
// (CL-311), or covered at the centre by a standing hero (CL-474).
bool ClickUnitPixel(const AEICampaignViewController* PC, const AActor* Body, uint64 Key, FVector2D& Out)
{
	if (!Key || !UnitPixel(PC, Body, Out)) return false;
	if (PC->FieldUnitAtScreen(Out) == Key) return true;
	if (const auto* Figure = Body->FindComponentByClass<UEIFigureComponent>())
	{
		TArray<TPair<FBox, FTransform>> Parts;
		Figure->ShownPartBoxes(Parts);
		for (const auto& Part : Parts)
		{
			FVector2D Pixel;
			if (PC->ProjectWorldLocationToScreen(Part.Value.TransformPosition(Part.Key.GetCenter()), Pixel)
				&& PC->FieldUnitAtScreen(Pixel) == Key) { Out = Pixel; return true; }
		}
	}
	for (int32 R = 6; R <= 60; R += 6)
		for (int32 Step = 0; Step < 16; ++Step)
		{
			const float Angle = Step * UE_TWO_PI / 16.0f;
			const FVector2D Try = Out + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * R;
			if (PC->FieldUnitAtScreen(Try) == Key) { Out = Try; return true; }
		}
	// Still exercise the original click when the target is entirely occluded.
	return true;
}

bool UnitPixel(const APlayerController* PC, const AActor* A, FVector2D& Out)
{
	if (!PC || !A) return false;
	FVector Center = A->GetActorLocation() + FVector(0, 0, 90);
	if (const auto* Figure = A->FindComponentByClass<UEIFigureComponent>())
	{
		FBox Box;
		if (Figure->PartBounds(FString(), Box)) Center = Box.GetCenter();
	}
	return PC->ProjectWorldLocationToScreen(Center, Out);
}
}  // namespace EICoopMenuDriver
