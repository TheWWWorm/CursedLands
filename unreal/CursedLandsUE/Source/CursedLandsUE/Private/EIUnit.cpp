#include "EIUnit.h"
#include "EIHitFeedback.h"
#include "EICharacterView.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "EIFormats_marks.h"
#include "EIFormats_gait.h"
#include "EIEquipmentView.h"
#include "EIAuthoritySubsystem.h"
#include "EIMods.h"
#include "EIRulesProfiles.h"
#include "EIFormats_campgrants.h"
#include "EIFormats_talk.h"
#include "EIDaylightSubsystem.h"
#include "EITestRolls.h"
#include "EICoopGuest.h"
#include "EIFormats_astralrewards.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionSubsystem.h"
#include "EIOptions.h"
#include "EIFormats_nav.h"
#include "EIObjectActivity.h"
#include "EIHeroOrderObserver.h"
#include "EIUnitView.h"
#include "EIArenaHooks.h"
#include "EIFormats_options.h"
#include "EIFormats_spells.h"
#include "EIGameplaySettings.h"
#include "EIMusicSubsystem.h"
#include "EIPlayGameMode.h"
#include "EILmp.h"
#include "EILmpHits.h"
#include "EIPlayerController.h"
#include "EIFormats_training.h"
#include "EIScriptSubsystem.h"
#include "EIFormats_shops.h"
#include "EIFormats_camp.h"
#include "EISpells.h"
#include "EIBriefings.h"

static ei::play::Training TrainingOf(const class AEIUnit& U);

#include "EIAudioSubsystem.h"
#include "EIGroundMarks.h"
#include "EIOptions.h"
#include "EIParticles.h"

#include "EIHostilitySubsystem.h"

#include "AIController.h"
#include "Components/CapsuleComponent.h"
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIFormats_directpose.h"
#include "EIFormats_fog.h"
#include "EIUnitFog.h"
#include "EIFormats_hud.h"
#include "EIFormats_wounds.h"
#include "Engine/DamageEvents.h"
#include "EIGameData.h"
#include "EIText.h"
#include "EIPlayGameState.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EngineUtils.h"
#include "EIUnitAI.h"
#include "EINavAreas.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"
#include "EIUnrealConvert.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EIUnitMovement.h"
#include "Misc/CommandLine.h"
#include "NavigationInvokerComponent.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISense_Sight.h"
#include "EISavedEffects.h"

AEIUnit::AEIUnit(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UEIUnitMovement>(ACharacter::CharacterMovementComponentName))
{
	PrimaryActorTick.bCanEverTick = true;
	// Human Male race speeds (walk 0.16, run 0.4667) at tuning_move 1.
	WalkSpeed = ei::play::moveSpeed(0.160000011324883f, 1.0f) * 100.0f;
	RunSpeed = ei::play::moveSpeed(0.466666698455811f, 1.0f) * 100.0f;
	TurnRate = FMath::RadiansToDegrees(ei::play::turnRate(0.466666698455811f, 1.0f));
	// Characters: figure_radius 0.45 m (unit.gd).
	GetCapsuleComponent()->InitCapsuleSize(45.0f, 90.0f);
	GetCapsuleComponent()->SetCollisionProfileName(TEXT("Pawn"));
	Figure = CreateDefaultSubobject<UEIFigureComponent>(TEXT("Figure"));
	Figure->SetupWorldFigure(GetCapsuleComponent());  // one setup with a guest's replica (CL-397)
	Figure->SetRelativeLocation(FVector(0.0f, 0.0f, -90.0f));  // capsule centre -> ground
	NavInvoker = CreateDefaultSubobject<UNavigationInvokerComponent>(TEXT("NavInvoker"));
	NavInvoker->SetGenerationRadii(4000.0f, 6000.0f);
	NavInvoker->bAutoActivate = false;  // AEIUnitAI::OnPossess, in a world that generates a navmesh
	bUseControllerRotationYaw = false;
	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->bOrientRotationToMovement = true;
	// The original turns at the run base x RotateSpeedMult per tick: for a
	// human about 48 rad a tick, effectively at once (RefreshSpeeds).
	Move->RotationRate = FRotator(0.0f, TurnRate, 0.0f);
	Move->bUseControllerDesiredRotation = false;
	Move->MaxWalkSpeed = WalkSpeed;
	Move->MaxAcceleration = 4000.0f;
	Move->BrakingDecelerationWalking = 4000.0f;
	Move->bConstrainToPlane = false;
	// Slopes up to 40 degrees are open to standing humans (nav_grid.gd, class 3).
	Move->SetWalkableFloorAngle(40.0f);
	Move->MaxStepHeight = 42.0f;
	Move->NavAgentProps.bCanCrouch = false;
	Move->NavAgentProps.AgentRadius = 45.0f;
	Move->bUseRVOAvoidance = true;
	Move->AvoidanceConsiderationRadius = 300.0f;
	AIControllerClass = AEIUnitAI::StaticClass();
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
}

bool AEIUnit::SetupFigure(const FString& Template, const FString& Texture, const FVector& Complexion, const TArray<FString>& MobParts)
{
	return Figure->Setup(Template, Texture, Complexion, MobParts) && FinishFigure();
}

bool AEIUnit::SetupGear(const FEIUnitSpawn& Spawn)
{
	SpawnRecord = Spawn;
	if (bPlayerUnit && Stats.bFound)
	{
		Armors = Stats.Wears;
		Weapons.Reset();
		WeaponInstances.Reset();
		WeaponCellInstances.Reset();
		WeaponSlots.Reset();
		if (!Stats.Weapon.IsEmpty())
		{
			Weapons.Add(Stats.Weapon);
		}
		ArmorWear.Init(0.0f, Armors.Num());
		WeaponWear.Init(0.0f, Weapons.Num());
		EnsureWeaponCellInstances();
	}
	// The protagonist's portrait face (DetailedHead.attach preserve_face), with its authored complexion for a campaign
	// face. The view carries this figure's head fit to a guest's replica (Appearance::preserveFace, CL-394).
	Figure->SetupFace(bPlayerUnit, Spawn.bUsePrototypeFace && Stats.bFound ? TOptional<FVector>(Stats.Complexion) : TOptional<FVector>());
	ShownComplexion = Spawn.Complexion;
	bFigureOwnGear = false;
	Figure->bPeacefulGear = PeacefulGear();
	Figure->SkinOverride = Spawn.Skin;  // GitHub #311
	Figure->LookRace = Spawn.LookRace;  // CL-548
	return Figure->SetupGear(Spawn.Template, Spawn.Prototype, Spawn.Texture, Spawn.Complexion, Spawn.Parts,
		Spawn.bHasArmors ? &Spawn.Armors : nullptr, Spawn.bHasWeapons ? &Spawn.Weapons : nullptr) && FinishFigure();
}

bool AEIUnit::FinishFigure()
{
	BaseIdleClip = IdleClip = Figure->FindClip({TEXT("cidle"), TEXT("cidle01")});
	BaseWalkClip = WalkClip = Figure->FindClip({TEXT("cwalk"), TEXT("cwalk01")});
	BaseRunClip = RunClip = Figure->FindClip({TEXT("crun"), TEXT("crun01")});
	RefreshVillageIdle();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	bHasNeutral = Data && Data->HasNeutral(Figure->Template());
	bStandSnap = true;
	StandWeaponBit = -1;
	// The capsule follows the figure's height factor (a toad is small, an ogre tall).
	const float HalfHeight = ei::unitview::halfHeight(Figure->HeightK());
	GetCapsuleComponent()->SetCapsuleSize(FMath::Min(45.0f, HalfHeight), HalfHeight);
	Figure->SetRelativeLocation(FVector(0.0f, 0.0f, -HalfHeight));
	EIArenaHooks::Refit(this);
	return true;
}

void AEIUnit::RefreshVillageIdle()
{
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Figure || !Day || !Day->IsRunning() || !Data || !ei::anim::usesVillageIdle(Day->Zone.type, TCHAR_TO_UTF8(*Figure->Template())))
	{
		return;
	}
	VillageIdleClip = Data->SpecialClip(Figure->Template(), 2);
	if (!VillageIdleClip.IsEmpty())
	{
		const bool bWasIdle = Figure->CurrentClip() == IdleClip;
		IdleClip = VillageIdleClip;
		if (bWasIdle) Figure->Play(IdleClip, 1.0f, 0.0f);
	}
}

void AEIUnit::ApplyStats(const FEIUnitStats& InStats)
{
	Stats = InStats;
	std::array<ei::play::PartSpec, 6> Specs{};
	for (int32 I = 0; I < 6 && I < Stats.Parts.Num(); ++I)
	{
		const FEIPartSpec& P = Stats.Parts[I];
		Specs[I] = {P.Type, uint32(P.Sever), P.Size, P.Lethal};
	}
	Body = ei::play::makeBody(Specs, Stats.MaxHP);
	HP = Stats.MaxHP;
	Mana = Stats.MaxMana;
	Experience = 0.0f;
	TotalExperience = Stats.TotalExperience;
	ExperienceDebt = 0.0f;
	if (Stats.bFound)
	{
		WalkSpeed = Stats.WalkSpeed;
		RunSpeed = Stats.RunSpeed;
	}
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
	{
		AI->ApplySenses(SightCm(), Stats.VisionArc);
	}
}

ei::anim::BlowSide AEIUnit::BlowSideOf(const AEIUnit* Attacker) const
{
	if (!Attacker) return ei::anim::BlowSide::None;
	const FVector To = Attacker->GetActorLocation() - GetActorLocation();
	return ei::anim::blowSide(float(To | GetActorForwardVector()), float(To | GetActorRightVector()));
}

FString AEIUnit::PickActionClip(const FString& Action, ei::anim::BlowSide From) const
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	// Monsters only have combat-state clips; characters fight in that state too.
	const int32 WeaponBit = int32(ei::gear::weaponBit(TCHAR_TO_UTF8(*Figure->WeaponType())));
	if (Data && Action == TEXT("hit") && Stats.RaceType == 0x32)
	{
		// 0x550a80: a human's hit takes the clip of its posture and motion with that modifier exactly, so a
		// walking or running hero plays its moving hit (CL-223). Both seats show it: the guest mirrors the clip.
		const bool bMoving = HitWhileMoving();
		const uint32 State = ei::play::stanceState(Stance, StandState);
		const uint32 Code = ei::anim::humanHitCode(State, bMoving, bMoving && bRunning, uint32(WeaponBit));
		auto* Unit = const_cast<AEIUnit*>(this);
		FString Clip = EIArenaHooks::PickClipCode(Unit, Figure->Template(), Code);
		// The adult female's walking flinch is authored only in the raised-weapon row.
		if (Clip.IsEmpty() && bMoving && !bRunning && (State & ~ei::anim::ST_ATTACK) == ei::anim::ST_NEUTRAL
			&& Figure->Template().Equals(TEXT("unhufe"), ESearchCase::IgnoreCase))
			Clip = EIArenaHooks::PickClipCode(Unit, Figure->Template(), Code | ei::anim::ST_ATTACK);
		return Clip;
	}
	if (Data && Action == TEXT("death"))
	{
		// CL-969 (0x550a80): the posture's death, a standing human's by the side of the blow. Before, any of the figure's
		// deaths at random, the walking and running ones too.
		auto* Unit = const_cast<AEIUnit*>(this);
		const uint32 Code = ei::anim::deathCode(ei::play::stanceState(Stance, StandState), Stats.RaceType == 0x32, From, uint32(WeaponBit));
		FString Clip = EIArenaHooks::PickClipCode(Unit, Figure->Template(), Code);
		if (Clip.IsEmpty()) Clip = EIArenaHooks::PickClipCode(Unit, Figure->Template(), ei::anim::sidelessDeath(Code));
		if (!Clip.IsEmpty()) return Clip;
		// No such row (the goblin unmogo2 struck from a side, a mod's figure): the original shows no fall there; any death here.
	}
	return Data ? EIArenaHooks::PickClip(const_cast<AEIUnit*>(this), Figure->Template(), Action, 0x10000, WeaponBit) : FString();
}

float AEIUnit::PlayAction(const FString& Action)
{
	return PlayPickedAction(PickActionClip(Action), Action);
}

bool AEIUnit::ShownCasting() const
{
	if (!bCastClip)
	{
		return false;
	}
	if (ActionLeft > 0.0f)
	{
		return true;
	}
	const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
	return Net && Net->SimTimeNow() < CastNameUntil;
}

void AEIUnit::StartActionLock(float Seconds)
{
	ActionLeft = Seconds;
	MovingHitMove = FAIRequestID::InvalidRequest;
	bMovingHit = false;
}

bool AEIUnit::HitWhileMoving() const
{
	// 0x547890's moving flag: an order's step, or the remake's direct-control steer.
	const AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
	return AI && (AI->IsStepping() || (IsDirectSteering() && !DirectSteer.IsNearlyZero() && GetVelocity().SizeSquared2D() > 1.0f));
}

bool AEIUnit::BlocksOrderedMovement() const
{
	if (!InAction())
	{
		return false;
	}
	const auto* AI = Cast<AEIUnitAI>(GetController());
	return !MovingHitMove.IsValid() || !AI || MovingHitMove.GetID() != AI->OrdinaryMoveRequest().GetID();
}

bool AEIUnit::IsRedOnMinimap(const AEIUnit* Observer, const FString& Zone) const
{
	// Original minimap 0x643d80 paints the Curse red in its chamber independently of diplomacy.
	if (ScriptId == 666666 && Zone == TEXT("gz20g")) return true;
	const auto* AI = Cast<AEIUnitAI>(GetController());
	return Observer && AI && AI->IsHostile(Observer);
}

float AEIUnit::PlayPickedAction(const FString& Clip, const FString& Action)
{
	if (Clip.IsEmpty() || !Figure->Play(Clip, 1.0f, 0.1f, true))
	{
		return 0.0f;
	}
	StartActionLock(Figure->ClipLength());
	bCastClip = false;
	bCrossClip = false;
	bDirectCombatAction = Action == TEXT("attack") || Action.StartsWith(TEXT("cast"));
	bActionClip = !bDirectCombatAction && Action != TEXT("hit");
	return ActionLeft;
}

float AEIUnit::Heal(float Amount)
{
	Amount = EIArenaHooks::Heal(this, Amount);
	if (bDead)
	{
		return 0.0f;
	}
	const float Before = HP;
	if (Body.empty)
	{
		HP = FMath::Min(Stats.MaxHP, HP + Amount);
	}
	else
	{
		ei::play::healBody(Body, Amount);
		HP = ei::play::bodyHp(Body);
		RefreshSpeeds();
	}
	return HP - Before;
}

bool AEIUnit::CanUseSpell(const FString& Spell) const
{
	const int32 Slot = Spells.IndexOfByKey(Spell);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	return bPlayerUnit && HasTraining() && Slot >= 0 && Slot < 8 && Data && Data->IsOpen() && Data->Game().db
		&& ei::spells::usableBy(*Data->Game().db, TrainingOf(*this), Stats.Intel, Stats.MaxMana, TCHAR_TO_UTF8(*Spell), ScriptSchoolSkills);
}

FString AEIUnit::SpellLack(const FString& Spell) const
{
	return SpellNeedsText(this, SpellNeeds(Spell));
}

std::vector<ei::unitview::SpellNeed> AEIUnit::SpellNeeds(const FString& Spell) const
{
	std::vector<ei::unitview::SpellNeed> Out;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db) return Out;
	for (const ei::spells::Unmet& U : ei::spells::unmet(*Data->Game().db, TrainingOf(*this), Stats.Intel, Stats.MaxMana, TCHAR_TO_UTF8(*Spell), ScriptSchoolSkills))
		Out.push_back({U.skill, U.have, U.need});
	return Out;
}

FString AEIUnit::SpellNeedsText(const UObject* Context, const std::vector<ei::unitview::SpellNeed>& Needs)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen()) return FString();
	TArray<FString> Out;
	for (const ei::unitview::SpellNeed& U : Needs)
	{
		// Skills.title / the "perk mana" title: the text's first line, else the code capitalised / "Stamina".
		FString Name = Data->TextLine(TEXT("perk ") + FString(UTF8_TO_TCHAR((U.skill.empty() ? std::string("mana") : U.skill).c_str())));
		Name.Split(TEXT("\n"), &Name, nullptr);
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty()) Name = U.skill.empty() ? EIText::T(TEXT("Stamina")) : FString(UTF8_TO_TCHAR(U.skill.c_str())).Left(1).ToUpper() + FString(UTF8_TO_TCHAR(U.skill.c_str())).Mid(1);
		// "%s: %d of %d needed." in the reader's language, filled in order.
		FString Line = EIText::T(TEXT("%s: %d of %d needed."));
		Line = Line.Replace(TEXT("%s"), *Name);
		for (const int32 V : {U.have, U.need})
		{
			const int32 At = Line.Find(TEXT("%d"));
			if (At != INDEX_NONE) Line = Line.Left(At) + FString::FromInt(V) + Line.Mid(At + 2);
		}
		Out.Add(Line);
	}
	return FString::Join(Out, TEXT(" "));
}

float AEIUnit::PlayCast(int32& OutFrames, int32& OutHitFrame, bool bNoticed)
{
	OutFrames = OutHitFrame = -1;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	CastPreLeft = -1.0f;
	CastPreClip.Reset();
	CastBeforeClip = Figure->CurrentClip();
	CastBeforeTime = Figure->ClipTime();
	CastBeforeRate = Figure->ClipRate() > 0.0f ? Figure->ClipRate() : 1.0f;
	// action_clip: the action in the unit's pose state (neutral while calm)
	// with the held weapon's bits; the combat state's clip when it has none.
	const int32 State = int32(ei::play::stanceState(Stance, StandState));
	const int32 WeaponBit = int32(ei::gear::weaponBit(TCHAR_TO_UTF8(*Figure->WeaponType())));
	auto PlayIn = [&](const TCHAR* Action)
	{
		const FString Clip = Data ? EIArenaHooks::PickClip(this, Figure->Template(), Action, State, WeaponBit) : FString();
		if (Clip.IsEmpty() || !Figure->Play(Clip, 1.0f, 0.1f, true))
		{
			return PlayAction(Action);
		}
		StartActionLock(Figure->ClipLength());
		bDirectCombatAction = true;
		bCrossClip = false;  // a cast straight after its cross is no cross
		return ActionLeft;
	};
	float Len = PlayIn(TEXT("cast"));
	if (Len <= 0.0f)
	{
		Len = PlayIn(TEXT("attack"));
	}
	bCastClip = Len > 0.0f;
	bCastNoticed = bNoticed;
	if (const ei::anim::AdbClip* C = Len > 0.0f && Data ? Data->AdbRecord(Figure->Template(), Figure->CurrentClip()) : nullptr)
	{
		if (C->hitFrame >= 0)
		{
			OutFrames = C->frames;
			OutHitFrame = C->hitFrame;
		}
	}
	return Len;
}

void AEIUnit::RestoreCastHold(float At, float Left)
{
	if (bDead || !bCastClip || ActionLeft <= 0.0f || !FMath::IsFinite(At) || At < 0.0f || !FMath::IsFinite(Left))
	{
		return;
	}
	// The tick holds the clip at rate 0 once it reaches At, for Left seconds, then plays it on at 1.
	CastHoldAt = At;
	CastHoldLeft = FMath::Max(Left, 0.0f);
}

void AEIUnit::RestoreCastDelay(const FString& Clip, float Left)
{
	if (bDead || !bCastClip || ActionLeft <= 0.0f || Clip.IsEmpty() || !FMath::IsFinite(Left) || Left < 0.0f || !Figure)
	{
		return;
	}
	CastPreClip = Clip;
	CastPreLeft = Left;
	CastHoldAt = -1.0f;
}

void AEIUnit::HoldCast(int32 HoldTicks, float FireSeconds, float ClipSeconds, int32 HitFrame)
{
	bDirectCombatAction = true;
	constexpr float Tick = 0.055f;
	CastHoldAt = HoldTicks > 0 && ClipSeconds > 0.0f ? (HitFrame >= 0 ? float(HitFrame) / ei::anim::FPS : ClipSeconds * 0.5f) : -1.0f;
	CastHoldLeft = float(HoldTicks) * Tick;
	CastPreLeft = -1.0f;
	CastPreClip.Reset();
	if (CastHoldAt >= 0.0f && Stats.Locomotion == 2 && bCastClip && Figure)
	{
		// unit.gd _cast_anim: a flier's queue is [no clip, C - L ticks][clip, L ticks]: the clip it was playing goes on
		// and the cast clip starts the hold late, then plays through without standing on its hit frame.
		CastPreClip = Figure->CurrentClip();
		CastPreLeft = CastHoldLeft;
		CastHoldAt = -1.0f;
		CastHoldLeft = 0.0f;
		++CastDelays;
		if (!CastBeforeClip.IsEmpty() && CastBeforeClip != CastPreClip) Figure->Resume(CastBeforeClip, CastBeforeRate, CastBeforeTime);
	}
	CastHolds += CastHoldAt >= 0.0f ? 1 : 0;
	StartActionLock(FMath::Max(FMath::Max(ClipSeconds, 0.6f) + float(HoldTicks) * Tick, FireSeconds));
}

bool AEIUnit::PartPoint(const TCHAR* Name, FVector& OutLocation, FVector2D* OutExtentM) const
{
	float Radius = 0.0f;
	return Figure && Figure->PartPoint(Name, OutLocation, Radius, OutExtentM);
}

bool AEIUnit::CastPoint(FVector& OutLocation) const
{
    return EIUnitView::CastPoint(this, OutLocation);
}

bool AEIUnit::BonePoint(int32 Bone, FVector& OutLocation, float* OutRadiusM) const
{
	return EIUnitView::FigureBonePoint(Figure, Stats.RaceType, Bone, OutLocation, OutRadiusM);
}

bool EIUnitView::FigureBonePoint(const UEIFigureComponent* Figure, int32 RaceType, int32 Bone, FVector& OutLocation, float* OutRadiusM)
{
	static const TCHAR* Names[] = {TEXT("bd"), TEXT("hd"), TEXT("hd"), TEXT("lh2"), TEXT("rh2"), TEXT("ll2"), TEXT("rl2"), TEXT("bd")};
	// unit_point(0): a character's right hand, a 0x33 race's jaw tip.
	if (Bone == 0 && Figure)
	{
		float HandRadius = 0.0f;
		if (RaceType == 0x32 && Figure->PartPoint(TEXT("rh3"), OutLocation, HandRadius))
		{
			if (OutRadiusM)
			{
				*OutRadiusM = HandRadius;
			}
			return true;
		}
		if (RaceType == 0x33 && Figure->PartBoxPoint(TEXT("jaw-bone"), FVector(0, -1, 1), OutLocation))
		{
			if (OutRadiusM)
			{
				*OutRadiusM = 0.0f;
			}
			return true;
		}
		// Otherwise the figure box's centre added to the unit's place, not
		// turned with its facing (the remake adds the model-space centre).
		FVector Centre;
		if (Figure->FigureCentre(Centre))
		{
			float BodyR = 0.0f;
			FVector BodyAt;
			// particle_system.gd unit_point: the centre scaled with the figure, as an arena fit shrinks it (CL-196).
			OutLocation = Figure->GetComponentLocation() + Centre * Figure->GetComponentScale();
			if (OutRadiusM)
			{
				*OutRadiusM = Figure->PartPoint(TEXT("bd"), BodyAt, BodyR) ? BodyR : 0.0f;
			}
			return true;
		}
	}
	float Radius = 0.0f;
	if (!Figure || !Figure->PartPoint(Names[FMath::Clamp(Bone, 0, 7)], OutLocation, Radius))
	{
		if (!Figure || !Figure->PartPoint(TEXT("bd"), OutLocation, Radius))
		{
			return false;
		}
		Radius = 0.0f;
	}
	if (Bone == 2)
	{
		OutLocation.Z += 100.0f;
	}
	if (OutRadiusM)
	{
		*OutRadiusM = Radius;
	}
	return true;
}

namespace
{
// EIHitFeedback's host primitive (CL-326): the world's ground marks for a hit that drew blood. Transport: an online
// autochess guest shows the host's mark instead (MarkLocal), and the arena sends it (Mark).
AEIGroundMarks* HostHitMarks(AEIUnit& Unit, int32 Part, float LostFraction)
{
	AEIGroundMarks* Marks = Part >= 0 && LostFraction > 0.0f ? AEIGroundMarks::Find(&Unit) : nullptr;
	if (!Marks || !EIArenaHooks::MarkLocal(&Unit)) return nullptr;
	EIArenaHooks::Mark(&Unit, 1, Part, LostFraction);
	return Marks;
}
}

void AEIUnit::SprayBlood(int32 Part, float LostFraction)
{
	// One hit's blood alone, every seat's EIHitFeedback::PresentBlood (CL-326).
	FEIHitShown Hit;
	Hit.BloodPart = Part;
	Hit.BloodType = Stats.BloodType;
	Hit.BloodLoss = LostFraction;
	if (EIHitFeedback::PresentBlood(*this, Hit, AEIParticles::Find(this), HostHitMarks(*this, Part, LostFraction))) ++BloodSprays;
}

float AEIUnit::TakeDamage(float Damage, const FDamageEvent& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	// Native 554139: an invulnerable player's units reject the damage record
	// (script GodMode; spell effects keep their paths, a script's KillUnit checks it too, PAR-17c7a96).
	// Sandbox profiles: sandbox_invulnerable (unit.gd take_damage) rejects it the same way.
	// PAR-ab8744c: in LMP another human player's unit lands nothing (553f40 returns before the damage, the
	// hostility and the notice); co-op seats keep hurting each other (Q-163).
	if (bDead || Damage < 0.0f || Invulnerable()) return 0.0f;
	AEIUnit* Attacker = Cast<AEIUnit>(DamageCauser);
	const bool bSpared = EILmp::SparedFrom(*this, Attacker);
	float AllyScale = 1.0f;
	if (Attacker && Attacker != this && (EIMods::HasFormula("friendly_fire_allowed") || EIMods::HasFormula("friendly_fire_damage_multiplier"))
		&& (bSpared || (AttitudeToSide(Attacker->Side) == ETeamAttitude::Friendly && Attacker->AttitudeToSide(Side) == ETeamAttitude::Friendly)))
	{
		float Allowed = bSpared ? 0.f : 1.f;
		const int64 From = EILmp::HumanPlayerOf(*Attacker), To = EILmp::HumanPlayerOf(*this);
		const std::map<std::string, double> Input{{"attacker_player", double(From >= 0)}, {"target_player", double(To >= 0)},
			{"same_owner", double(From >= 0 && From == To)}, {"relation", double(RelationToSide(Attacker->Side))}};
		const char* Kind = DamageEvent.IsOfType(FEISpellDamageEvent::ClassID) ? "spell" :
			DamageEvent.IsOfType(FPointDamageEvent::ClassID) ? "physical" : "other";
		if (!EIMods::Formula(this, "friendly_fire_allowed", Allowed, Input, Kind) || Allowed == 0.f
			|| !EIMods::Formula(this, "friendly_fire_damage_multiplier", AllyScale, Input, Kind)) return 0.f;
	}
	else if (bSpared) return 0.f;
	// A blow that lands shows the health it took, 0 when the armour stopped
	// it; flag 2 for the head (the struck part rides in the point event).
	// It hurts the struck part (take_damage), other damage the whole body.
	const float Before = HP;
	const int32 Part = DamageEvent.IsOfType(FPointDamageEvent::ClassID) ? static_cast<const FPointDamageEvent&>(DamageEvent).HitInfo.Item : -1;
	const auto* SpellDamage = DamageEvent.IsOfType(FEISpellDamageEvent::ClassID)
		? &static_cast<const FEISpellDamageEvent&>(DamageEvent) : nullptr;
	if (EIArenaHooks::IsArena(this) && (!EIArenaHooks::Active(this) || (Cast<AEIUnit>(DamageCauser) && !EIArenaHooks::Scope(this, Cast<AEIUnit>(DamageCauser), true)))) return 0.0f;
	const float Incoming = Damage;
	const float AfterArena = EIArenaHooks::BeforeDamage(this, Cast<AEIUnit>(DamageCauser), Damage, Part, DamageEvent);
	Damage = AfterArena * AllyScale;
	if (const AEIUnit* Dealer = Cast<AEIUnit>(DamageCauser)) Damage *= Dealer->CoopDamageMul;
	const float DamageScale = Incoming > 0.0f ? Damage / Incoming : 1.0f;
	int32 BloodPart = INDEX_NONE;
	float BloodLoss = 0.0f;
	if (Body.empty)
	{
		HP = FMath::Max(0.0f, HP - Damage);
	}
	else
	{
		const int32 PreviouslySevered = ei::play::severedMask(Body);
		if (Part >= 0 && Part < 6)
		{
			std::array<float, 7> ScaledTypes{};
			const std::array<float, 7>* Types = DamageEvent.IsOfType(FEIHitDamageEvent::ClassID) ? &static_cast<const FEIHitDamageEvent&>(DamageEvent).Types : nullptr;
			if (Types && DamageScale != 1.0f)
			{
				ScaledTypes = *Types;
				for (float& V : ScaledTypes) V *= DamageScale;
				Types = &ScaledTypes;
			}
			const float PartBefore = Body.parts[size_t(Part)].cur;
			ei::play::hurtPart(Body, Part, Damage, Types);
			// ParticleFx.blood: drops from the struck part, as many as the part lost.
			const float Lost = PartBefore - Body.parts[size_t(Part)].cur;
			if (Lost > 0.0f)
			{
				BloodPart = Part;
				BloodLoss = Lost / FMath::Max(Body.parts[size_t(Part)].max, 0.001f);  // shown with the number below
			}
		}
		else if (SpellDamage)
		{
			if (SpellDamage->bParts)
			{
				// Worn layers have already accounted for the co-op multiplier.
				const float ArenaScale = Incoming > 0.0f ? AfterArena / Incoming : 1.0f;
				auto Parts = SpellDamage->Parts;
				for (float& V : Parts) V *= ArenaScale * AllyScale;
				ei::play::bodyDamageParts(Body, Parts, SpellDamage->Type);
			}
			else
			{
				ei::play::bodyDamage(Body, Damage, SpellDamage->Type);
			}
		}
		else
		{
			ei::play::bodyDamage(Body, Damage);
		}
		if (const int32 NewlySevered = ShowCutParts(PreviouslySevered))
		{
			for (int32 I = 0; I < int32(Body.parts.size()); ++I)
			{
				if (!(NewlySevered & (1 << I))) continue;
				// The original uses the authored part type, which can differ from the slot.
				const int Type = Body.parts[size_t(I)].type;
				if (Type == 2 || Type == 3)
				{
					UEIAudioSubsystem::Ack(this, Type == 2 ? ei::acks::ARM_CRIPPLED : ei::acks::LEG_CRIPPLED);
				}
			}
		}
		HP = FMath::Max(0.0f, ei::play::bodyHp(Body));
		RefreshSpeeds();
	}
	const uint8 HitFlags = DamageEvent.IsOfType(FEIHitDamageEvent::ClassID) ? static_cast<const FEIHitDamageEvent&>(DamageEvent).HitFlags : 0;
	const int32 Number = ei::play::shownHitNumber(Before, HP, Stats.MaxHP);  // GitHub #254
	const uint8 NumberFlags = (Part == 0 ? 2 : 0) | (HitFlags & 1);
	// Spells carry the original electrical damage school (5) through absorption.
	const bool bElectrical = (HitFlags & 4) || (SpellDamage && SpellDamage->Type == 5);
	// session.gd "hitnum" and "blood" on every seat (EIHitFeedback::Present, CL-326): the number, the spark and the
	// blood on this unit; a guest presents the same row (QueueHitFeedback) on its replica.
	FEIHitShown Shown;
	Shown.Number = Number;
	Shown.Flags = NumberFlags | (bElectrical ? 4 : 0);
	Shown.BloodPart = BloodPart;
	Shown.BloodType = Stats.BloodType;
	Shown.BloodLoss = BloodLoss;
	const int32 Presented = EIHitFeedback::Present(*this, Shown, FlyingNumbers, AEIParticles::Find(this), HostHitMarks(*this, BloodPart, BloodLoss));
	if (Presented & EIHitFeedback::Blood) ++BloodSprays;
	if (bElectrical) ++ElectricalHits;
	// Resolve the blow's material and sample once, while the attacker's equipment is current.
	const FString Impact = DamageEvent.IsOfType(FEIHitDamageEvent::ClassID)
		? UEIAudioSubsystem::Impact(this, Cast<AEIUnit>(DamageCauser), Part, Damage) : FString();
	if (auto* Session = UEICoopSessionSubsystem::Get(this))
	{
		Session->QueueHitFeedback(*this, Number, NumberFlags | (bElectrical ? 4 : 0), BloodPart, BloodLoss, Impact);
	}
	EIArenaHooks::HitFeedback(this, Number, NumberFlags | (bElectrical ? 4 : 0), BloodPart, BloodLoss, Impact);
	EIArenaHooks::AfterDamage(this, Cast<AEIUnit>(DamageCauser), FMath::Max(0.0f, Before - HP), DamageEvent);
	if (FEIHeroOrderObserver::Requested())
		if (auto AI = Cast<AEIUnitAI>(GetController()); AI && AI->HeroOrderTrace)
			AI->HeroOrderTrace->Damage(*AI, DamageCauser, Before, HP, Damage, Part);
	if (ei::play::dyingHp(HP))
	{
		AEIUnit* Killer = Cast<AEIUnit>(DamageCauser);
		Die(Killer, SpellDamage && (SpellDamage->bOwnerOnly || SpellDamage->bNoSide) ? ei::anim::BlowSide::None : BlowSideOf(Killer));
		return Damage;
	}
	// combat.cpp:480-493: Recompute after the hit landed (CL-650).
	if (Damage > 0.0f) ResizeKeyedPools();
	if (SpellDamage && SpellDamage->bOwnerOnly)
	{
		// take_damage(owner_only): a lasting spell's later strikes name no attacker,
		// so no hit clip, hate or answer; hit_hook(u, null) calls at the unit's spot.
		if (UEIHostilitySubsystem* Net = EIArenaHooks::IsArena(this) ? nullptr : UEIHostilitySubsystem::Get(this))
		{
			Net->CallForHelpHere(this);
		}
		return Damage;
	}
	// 553f40: an attacked unit joins the active set.
	if (UEIObjectActivity* Activity = UEIObjectActivity::Get(this))
	{
		Activity->WakeUnit(this);
	}
	// 553f40 enters the reaction aftermath only after positive post-armour damage.
	// A flinch lasts at most 0.6 s and may not delay the next standing strike.
	if (Damage > 0.0f && ActionLeft <= 0.0f)
	{
		// 553ac0 queues the reaction without a chance roll, for every race (PAR-6cd23eb: before, only humans; a
		// creature reacted on Godot's 50 % roll). The arena keeps Godot's roll on its seeded board generator, and the
		// exact Godot comparisons still drive reactions from their authored roll tables.
		const bool bReact = EITestRolls::On()
			? EITestRolls::Value(EITestRolls::EPurpose::Flinch, this) != 0.0
			: !EIArenaHooks::IsArena(this) || EIArenaHooks::RandomRange(this, 0, 1) == 0;
		const AEIUnitAI* ReactAI = Cast<AEIUnitAI>(GetController());
		// 0x550a80 builds no reaction rows for a moving non-human (race 0x32 only has moving-hit rows), so it
		// keeps walking with no clip and no lock (AUD-3e1d038).
		const bool bMoving = HitWhileMoving();
		const bool bMovingBeast = !ei::play::hitReacts(Stats.RaceType == 0x32, bMoving);
		// _hit_reaction_len: the guard asks about the clip this reaction plays, at most 0.6 s (549d00 compares the
		// next strike with the caller's interval); AUD-874d99e: a full 0.6 s was asked, refusing a short clip that fits.
		const FString HitClip = bReact && !bMovingBeast ? PickActionClip(TEXT("hit")) : FString();
		UEIGameDataSubsystem* ClipData = HitClip.IsEmpty() || !Figure ? nullptr : UEIGameDataSubsystem::Get(this);
		const ei::AnimClip* HitAnim = ClipData ? ClipData->Clip(Figure->Template(), HitClip.ToLower()) : nullptr;
		const float ReactSeconds = HitAnim ? FMath::Min(HitAnim->length, 0.6f) : 0.6f;
		if (bReact && !bMovingBeast && (!ReactAI || ReactAI->CanReactFor(ReactSeconds)) && PlayPickedAction(HitClip, TEXT("hit")) > 0.0f)
		{
			HoldActionAtMost(0.6f);
			// Original 0x547890 continues the current movement after adding the
			// human's moving-hit rows. A later request has its own lock.
			if (Stats.RaceType == 0x32 && bMoving)
			{
				// CL-223: a direct-control steer goes on under the moving hit as an ordered move does.
				bMovingHit = true;
				if (ReactAI) MovingHitMove = ReactAI->OrdinaryMoveRequest();
			}
			ActionSeen = ActionLeft;  // another unit's blow: it counts down on this unit's next tick
		}
	}
	// on_attacked: hate the attacker's side unless it is a diplomacy friend, and retaliate.
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
	{
		AI->HateAttacker(Attacker);
		AI->OnAttacked(Attacker);
	}
	// Damage passes a marked hostility on at once (553da9), not next tick.
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		Net->Propagate(this);
	}
	return Damage;
}

namespace
{
// AUD-17e9a12: one blow that breaks several armour pieces refreshes the equipment (and rebuilds the figure) once,
// after the last piece, instead of once per piece. Only the unit whose armour is being worn batches.
const AEIUnit* GEIWearBatchUnit = nullptr;
bool GEIWearBatchRefresh = false;
}

bool AEIUnit::WearItem(TArray<FString>& List, TArray<float>& Lost, int32 Index, float Amount, bool bWeapon)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db || !List.IsValidIndex(Index) || Amount <= 0.0f)
	{
		return false;
	}
	const ei::Database& Db = *Data->Game().db;
	const std::string Id = TCHAR_TO_UTF8(*List[Index]);
	const float Max = ei::play::itemMaxDurability(Db, Id);
	if (Max <= 0.0f)
	{
		return false;
	}
	const float Before = FMath::Max(0.0f, Max - Lost[Index]);
	Lost[Index] = FMath::Clamp(Lost[Index] + Amount, 0.0f, Max);
	WearTaken += Amount;
	const float After = FMath::Max(0.0f, Max - Lost[Index]);
	if (!ei::play::itemBroken(Db, Id, Lost[Index]))
	{
		const float Crit = Max * ei::play::tuning().itemDurabilityCritical;
		if (Before >= Crit && After < Crit)
		{
			// The owner warns (ack 0x25 armour / 0x26 weapon: timecrash.wav).
			++ItemsCritical;
			UEIAudioSubsystem::Ack(this, bWeapon ? ei::acks::WEAPON_CRITICAL : ei::acks::ARMOR_CRITICAL);
		}
		return false;
	}
	// Session._on_item_worn: to the bag with its wear ("<id>@<lost>", as the
	// hero record holds it; a repair or FixItems mends it), the window says what broke.
	const FString Item = List[Index];
	const FString Worn = UTF8_TO_TCHAR(ei::camp::withWear(Id, Lost[Index]).c_str());
	if (bWeapon)
	{
		RemoveEquippedWeapon(Index, false);
	}
	else
	{
		List.RemoveAt(Index);
		Lost.RemoveAt(Index);
	}
	++ItemsBroken;
	UEIAudioSubsystem::Ack(this, bWeapon ? ei::acks::WEAPON_BROKEN : ei::acks::ARMOR_BROKEN);
	if (AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
	{
		// Session._on_item_worn: the wearer's own bag and its owner's text window.
		FEICoopPurseScope Purse(this, this, false);
		GS->Bag.FindOrAdd(Worn)++;
		GS->AddOwnerMessage(Data->TextLine(TEXT("string combat_crippled")) + TEXT(" ") + Data->ItemLogText(Item));  // PAR-158e7c3
	}
	if (GEIWearBatchUnit == this) GEIWearBatchRefresh = true;
	else RefreshEquipment();
	return true;
}

bool AEIUnit::Invulnerable() const
{
	return AEIPlayGameMode::GodModeFor(*this) || (bPlayerUnit && EIRulesProfiles::SandboxRule("sandbox_invulnerable", this) == 1);
}

void AEIUnit::WearArmor(const ei::play::Wear& Wear)
{
	if (Invulnerable()) return;  // AUD-017aa7f: 553f40 wears nothing on an invulnerable victim
	// Indices refer to the list as it stood at the blow: wear from the last down.
	TArray<int32> Order;
	for (const auto& [Index, Amount] : Wear.armors)
	{
		Order.Add(Index);
	}
	Order.Sort([](int32 A, int32 B) { return A > B; });
	bool bBroke = false;
	{
		TGuardValue<const AEIUnit*> Batch(GEIWearBatchUnit, this);
		TGuardValue<bool> Pending(GEIWearBatchRefresh, false);
		for (const int32 I : Order)
		{
			WearItem(Armors, ArmorWear, I, Wear.armors.at(I), false);
		}
		bBroke = GEIWearBatchRefresh;
	}
	if (bBroke) RefreshEquipment();  // once for every piece this blow broke
}

void AEIUnit::WearWeapon(float Amount)
{
	if (!Weapons.IsEmpty())
	{
		WearItem(Weapons, WeaponWear, 0, Amount, true);
	}
}

namespace
{
bool ValidWeaponCellInstances(int32 Count, const TArray<FGuid>& Instances, const TArray<FGuid>& Cells)
{
    return EIEquipmentView::ValidInstances(Count,Instances,Cells);
}

TArray<int32> LegacyWeaponCellIndices(const TArray<FString>& Weapons, const TArray<FString>& Slots)
{
    return EIEquipmentView::CellOrder(Weapons,Slots,{},{});
}
}

void AEIUnit::EnsureWeaponCellInstances()
{
	if (!bPlayerUnit || ValidWeaponCellInstances(Weapons.Num(), WeaponInstances, WeaponCellInstances)) return;

	if (WeaponInstances.Num() != Weapons.Num()) WeaponInstances.Reset();
	WeaponInstances.SetNum(Weapons.Num());
	// Legacy saves may have only a launched weapon's ID. Keep unique existing
	// IDs so a projectile saved in flight can still find its launch weapon.
	const TArray<FGuid> Previous = WeaponInstances;
	for (int32 Index = 0; Index < Previous.Num(); ++Index)
	{
		const FGuid& Instance = Previous[Index];
		if (!Instance.IsValid() || Previous.IndexOfByKey(Instance) != Previous.FindLast(Instance))
		{
			WeaponInstances[Index] = FGuid::NewGuid();
		}
	}

	WeaponCellInstances.Reset(Weapons.Num());
	for (const int32 Index : LegacyWeaponCellIndices(Weapons, WeaponSlots))
	{
		WeaponCellInstances.Add(WeaponInstances[Index]);
	}
}

void AEIUnit::RestoreWeaponCellInstances(const FEISavedUnit& In)
{
	WeaponSlots = In.WeaponSlots;
	WeaponInstances = In.WeaponInstances;
	WeaponCellInstances = In.WeaponCellInstances;
	EnsureWeaponCellInstances();
	WeaponSlots = WeaponCells();
}

TArray<int32> AEIUnit::WeaponCellIndices() const
{
    return EIEquipmentView::CellOrder(Weapons,WeaponSlots,WeaponInstances,WeaponCellInstances);
}

TArray<FString> AEIUnit::WeaponCells() const
{
	TArray<FString> Out;
	for (const int32 Index : WeaponCellIndices())
	{
		if (Out.Num() == ei::hud::WeaponSlotCount) break;
		Out.Add(Weapons[Index]);
	}
	return Out;
}

int32 AEIUnit::WeaponActiveCell() const
{
	const int32 Active = WeaponCellIndices().IndexOfByKey(0);
	return Active < ei::hud::WeaponSlotCount ? Active : INDEX_NONE;
}

bool AEIUnit::SelectWeapon(const FString& Item)
{
	// ei::hud::selectWeaponIndex, the one rule for the host's click and a guest's order: the exact item, else the
	// same copy whose charge changed since the click (Port audit AUD-1beec69).
	std::vector<std::string> Carried;
	for (const FString& W : Weapons) Carried.push_back(TCHAR_TO_UTF8(*W));
	return SelectWeaponAt(ei::hud::selectWeaponIndex(Carried, TCHAR_TO_UTF8(*Item)));
}

bool AEIUnit::SelectWeaponInstance(FGuid Instance)
{
	EnsureWeaponCellInstances();
	if (!Instance.IsValid() || !ValidWeaponCellInstances(Weapons.Num(), WeaponInstances, WeaponCellInstances)) return false;
	const int32 Index = WeaponInstances.IndexOfByKey(Instance);
	if (Index <= 0 || Weapons[Index].IsEmpty() || !bPlayerUnit || bScriptBlocked || !IsAlive()) return false;
	return SelectWeaponAt(Index);
}

bool AEIUnit::SelectWeaponAt(int32 Index)
{
	if (!bPlayerUnit || bScriptBlocked || !IsAlive() || Index <= 0 || !Weapons.IsValidIndex(Index)) return false;

	EnsureWeaponCellInstances();
	WeaponSlots = WeaponCells();
	MoveWeaponToHand(Index);
	RefreshEquipment();
	++WeaponSelections;
	return true;
}

void AEIUnit::MoveWeaponToHand(int32 Index)
{
	if (Index <= 0) return;
	const FString Held = Weapons[Index];
	Weapons.RemoveAt(Index);
	Weapons.Insert(Held, 0);

	WeaponWear.SetNum(Weapons.Num());
	const float Wear = WeaponWear[Index];
	WeaponWear.RemoveAt(Index);
	WeaponWear.Insert(Wear, 0);

	if (WeaponInstances.Num() == Weapons.Num())
	{
		const FGuid Instance = WeaponInstances[Index];
		WeaponInstances.RemoveAt(Index);
		WeaponInstances.Insert(Instance, 0);
	}
}

void AEIUnit::GiveScriptArmor(const FString& Item, bool bOverride)
{
	const auto* Db = UEIGameDataSubsystem::Db(this);
	if (!Db || Item.IsEmpty()) return;
	const auto Id = ei::play::canonicalEquipment(*Db, ei::lower(TCHAR_TO_UTF8(*Item)));
	const auto Material = ei::gear::itemId(Id).second;
	const int32 Slot = ei::camp::armorType(*Db, Id);
	const float Lost = float(ei::shops::wearOf(Id));
	if (Slot < 0 || Slot >= 7 || (!Material.empty() && !Db->find("materials", Material)) ||
		ei::play::itemBroken(*Db, Id, Lost)) return;
	if (!HasTraining() && !bFigureOwnGear && Armors.IsEmpty() && Weapons.IsEmpty()) TakeSpawnKit();
	ArmorWear.SetNum(Armors.Num());
	const int32 Found = Armors.IndexOfByPredicate([&](const FString& Worn)
	{
		return ei::camp::armorType(*Db, TCHAR_TO_UTF8(*Worn)) == Slot;
	});
	const FString Piece = UTF8_TO_TCHAR(ei::shops::unworn(Id).c_str());
	if (Found == INDEX_NONE)
	{
		Armors.Add(Piece);
		ArmorWear.Add(Lost);
	}
	else
	{
		Armors[Found] = Piece;
		ArmorWear[Found] = Lost;
	}
	bLuaArmor = true;
	if (HasTraining()) RefreshEquipment();
	else
	{
		SpawnRecord.bHasArmors = true;
		SpawnRecord.Armors = Armors;
		RefreshLoad();
		RebuildFigure(true);
	}
	if (!bOverride || ScriptId >= 1000000000) return;
	const auto* Proto = Db->find("monster_prototypes", TCHAR_TO_UTF8(*Prototype));
	if (!Proto) return;
	ei::play::ScriptArmorSlots SlotLayers{};
	for (const FString& Worn : Armors)
	{
		const std::string Code = TCHAR_TO_UTF8(*Worn);
		const int32 Type = ei::camp::armorType(*Db, Code);
		if (Type >= 0 && Type < 7)
			SlotLayers[Type] = {ei::play::armorLayer(*Db, Code, 0), ei::play::armorLayer(*Db, Code, 1)};
	}
	const auto Protection = ei::play::scriptProtection(ei::Database::number(*Proto, "absorption", 0), SlotLayers);
	LuaProtection.Reset();
	LuaProtection.Append(Protection.data(), 7);
	Stats.Armour = LuaProtection;
}

void AEIUnit::GiveScriptWeapon(const FString& Item, bool bOverride)
{
	const auto* Db = UEIGameDataSubsystem::Db(this);
	if (!Db || Item.IsEmpty()) return;
	const auto Id = ei::play::canonicalEquipment(*Db, ei::lower(TCHAR_TO_UTF8(*Item)));
	const auto [Base, Material] = ei::gear::itemId(Id);
	if (!Db->find("weapons", Base) || (!Material.empty() && !Db->find("materials", Material))) return;
	if (!HasTraining() && !bFigureOwnGear && Armors.IsEmpty() && Weapons.IsEmpty()) TakeSpawnKit();
	if (Weapons.Num() >= ei::hud::WeaponSlotCount) return;
	AppendEquippedWeapon(UTF8_TO_TCHAR(ei::shops::unworn(Id).c_str()), float(ei::shops::wearOf(Id)));
	MoveWeaponToHand(Weapons.Num() - 1);
	bLuaWeapons = true;
	if (bOverride && ScriptId < 1000000000) LuaWeaponOverride = Weapons[0];
	RefreshScriptWeapon();
}

void AEIUnit::RefreshScriptWeapon()
{
	const auto* Db = UEIGameDataSubsystem::Db(this);
	if (!Db || Weapons.IsEmpty()) return;
	if (HasTraining()) RefreshEquipment();
	else
	{
		// Named NPC combat reads the current hand from the map kit.
		SpawnRecord.bHasWeapons = true;
		SpawnRecord.Weapons = Weapons;
		Stats.Weapon = Weapons[0];
		RefreshLoad();
		RebuildFigure(true);
	}
	if (!LuaWeaponOverride.IsEmpty() && ScriptId < 1000000000)
	{
		const std::string Id = TCHAR_TO_UTF8(*LuaWeaponOverride);
		const auto* Proto = Db->find("monster_prototypes", TCHAR_TO_UTF8(*Prototype));
		const auto* Row = Db->find("weapons", ei::gear::itemId(Id).first);
		float Types[7];
		if (Proto && Row && ei::play::heldItemDamage(*Db, Id, Stats.DamageMin, Stats.DamageMax, Types))
		{
			Stats.DamageTypes.Reset();
			Stats.DamageTypes.Append(Types, 7);
			Stats.ToHit = ei::Database::number(*Proto, "to_hit", 5) + ei::Database::number(*Row, "attack", 0);
			Stats.Parry = ei::Database::number(*Proto, "parry", 5) + ei::Database::number(*Row, "defence", 0);
			ei::play::UnitStats Held;
			Held.weaponTypeId = 8;
			const std::vector<std::string> Kit{Id};
			ei::play::heldWeapon(*Db, Held, &Kit);
			Stats.bArmed = Held.armed;
			Stats.WeaponActions = Held.weaponActions;
			Stats.HeldWeaponWeight = Held.heldWeaponWeight;
			Stats.HeldWeaponType = Stats.RealWeaponType = Held.heldWeaponType;
			Stats.Range = Held.range * 100.f;
			Stats.Reach = Held.reach * 100.f;
			Stats.bRanged = Held.ranged;
		}
	}
	if (auto* AI = Cast<AEIUnitAI>(GetController())) AI->ResetAiOptions();
}

bool AEIUnit::EquipWeapon(const FString& Item)
{
	if (!bPlayerUnit || Item.IsEmpty() || Weapons.Num() >= ei::hud::WeaponSlotCount)
	{
		return false;
	}
	AppendEquippedWeapon(Item, 0.0f);
	RefreshEquipment();
	return true;
}

void AEIUnit::AppendEquippedWeapon(const FString& Item, float Wear)
{
	EnsureWeaponCellInstances();
	WeaponSlots = WeaponCells();
	WeaponSlots.Add(Item);
	WeaponWear.SetNum(Weapons.Num());
	if (bPlayerUnit)
	{
		const FGuid Instance = FGuid::NewGuid();
		WeaponInstances.Add(Instance);
		WeaponCellInstances.Add(Instance);
	}
	else
	{
		WeaponInstances.Reset();
		WeaponCellInstances.Reset();
	}
	Weapons.Add(Item);
	WeaponWear.Add(Wear);
}

void AEIUnit::RemoveEquippedWeapon(int32 Index, bool bSelectCellNeighbour)
{
	if (!Weapons.IsValidIndex(Index)) return;

	EnsureWeaponCellInstances();
	const TArray<int32> Cells = WeaponCellIndices();
	const int32 Cell = Cells.IndexOfByKey(Index);
	WeaponSlots = WeaponCells();
	if (WeaponSlots.IsValidIndex(Cell)) WeaponSlots.RemoveAt(Cell);
	// Camp takes the next display cell (or the preceding one at the end)
	// when unequipping the active item. A combat break keeps combat order.
	int32 Next = INDEX_NONE;
	if (Index == 0 && bSelectCellNeighbour && Cells.Num() > 1 && Cell != INDEX_NONE)
	{
		Next = Cells[Cell + 1 < Cells.Num() ? Cell + 1 : Cell - 1];
	}

	if (ValidWeaponCellInstances(Weapons.Num(), WeaponInstances, WeaponCellInstances))
	{
		WeaponCellInstances.RemoveAt(Cell);
		WeaponInstances.RemoveAt(Index);
	}
	else
	{
		WeaponInstances.Reset();
		WeaponCellInstances.Reset();
	}
	WeaponWear.SetNum(Weapons.Num());
	Weapons.RemoveAt(Index);
	WeaponWear.RemoveAt(Index);
	if (Next != INDEX_NONE) MoveWeaponToHand(Next - (Next > Index ? 1 : 0));
	WeaponSlots = WeaponCells();
}

namespace
{
// AUD-7ec1c81: set while ApplyTraining refreshes the stats. Training changes no figure input (its template, parts,
// gear, peaceful gear and build: a script's GiveStrength / GiveDexterity changes the build before it, and that still
// rebuilds), so a held skill increase rebuilt the same figure on every step.
bool GEITrainingRefresh = false;
}

void AEIUnit::RefreshEquipment(bool bSameGear)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data)
	{
		return;
	}
	// _refresh_hero: the attack, defence and worn layers from what is left;
	// the pools and the wounds stay.
	const ei::play::Training T = TrainingOf(*this);
	FEIUnitStats S = Data->UnitStats(Prototype, true, nullptr, &Armors, &Weapons, HasTraining() ? &T : nullptr);
	S.MaxHP = Stats.MaxHP;
	S.MaxMana = Stats.MaxMana;
	S.TotalExperience = Stats.TotalExperience;
	S.Armour = Stats.Armour;  // hero_stats keeps the natural armour as it stands (cleared at deployment)
	Stats = S;
	// Equipment and training build a fresh base without active Lua modifiers.
	if (ScriptStatOps) RefreshScriptStats(true);
	RefreshLoad();
	RefreshSpeeds();
	if ((GEITrainingRefresh || bSameGear) && Figure && bFigureOwnGear && FigureComplexion().Equals(ShownComplexion, 1e-6)
		&& Figure->bPeacefulGear == PeacefulGear())
	{
		return;  // the figure shown is the one a rebuild would make
	}
	RebuildFigure(true);
}

bool AEIUnit::PeacefulGear() const
{
	return bPlayerUnit && !bPet && MercNumber < 0 && UEIBriefingSubsystem::IsVillage(this);
}

void AEIUnit::RefreshPeacefulGear()
{
	if (Figure && !Figure->Template().IsEmpty() && Figure->bPeacefulGear != PeacefulGear())
	{
		RebuildFigure(bPlayerUnit && !bPet);
	}
}

FVector AEIUnit::FigureComplexion() const
{
	const FVector& B = SpawnRecord.Complexion;
	const ei::Vec3 C = ScriptStatOps
		? ei::spells::effectComplexion({float(B.X), float(B.Y), float(B.Z)}, Stats.bCharacter, ScriptGirth, ScriptSize)
		: ei::spells::buffComplexion({float(B.X), float(B.Y), float(B.Z)}, Stats.bCharacter, Buffs);
	return FVector(C.x, C.y, C.z);
}

void AEIUnit::RebuildFigure(bool bOwnGear)
{
	const FVector C = FigureComplexion();
	// What survives the rebuild, the replica's list too (CL-395): the clip at its time and rate, the severed chains, the gait.
	const FEIFigureCarry Carry = Figure->CaptureCarry();
	const float OldHalf = GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight();
	const TArray<FString>* A = bOwnGear ? &Armors : SpawnRecord.bHasArmors ? &SpawnRecord.Armors : nullptr;
	const TArray<FString>* W = bOwnGear ? &Weapons : SpawnRecord.bHasWeapons ? &SpawnRecord.Weapons : nullptr;
	// unit.gd figure_info: a campaign party member other than a hire or an animal keeps its authored face when
	// training changes its build, also one a script joined to the party in play (CL-50).
	if (!Figure->FaceComplexionOverride.IsSet() && bPlayerUnit && !bPet && MercNumber < 0 && Stats.bFound
		&& GetWorld() && GetWorld()->GetAuthGameMode<AEIPlayGameMode>() && !EILmp::Active(this))
	{
		Figure->FaceComplexionOverride = Stats.Complexion;
	}
	Figure->bPeacefulGear = PeacefulGear();
	Figure->SkinOverride = SpawnRecord.Skin;  // GitHub #311
	Figure->LookRace = SpawnRecord.LookRace;  // CL-548
	if (!Figure->SetupGear(SpawnRecord.Template, SpawnRecord.Prototype, SpawnRecord.Texture, C, SpawnRecord.Parts, A, W))
	{
		return;
	}
	bFigureOwnGear = bOwnGear;
	FinishFigure();
	Figure->RestoreCarry(Carry);
	// The capsule's centre moves with its new half height: the feet stay.
	AddActorWorldOffset(FVector(0.0, 0.0, GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight() - OldHalf));
	ShownComplexion = C;
	++FigureRebuilds;
}

void AEIUnit::RefreshLoad()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	std::vector<std::string> Gear;
	for (const TArray<FString>* List : {&Weapons, &Armors, &QuickItems})
	{
		for (const FString& S : *List)
		{
			Gear.push_back(TCHAR_TO_UTF8(*S));
		}
	}
	Stats.Load = ei::play::equipmentWeight(*Data->Game().db, Gear, HeldSpellCount());
}

void AEIUnit::RefreshSpeeds()
{
	if (!Stats.bFound)
	{
		return;
	}
	// _move_base: the speed byte x the factor byte of tuning_move x the legs'
	// factor; a stance takes the race's sneak / crawl speed.
	const float Factor = MovementFactor();
	ei::play::UnitStats S;
	S.raceRun = Stats.RaceRun;
	S.raceWalk = Stats.RaceWalk;
	S.stanceSpeeds = Stats.bStanceSpeeds;
	S.raceSneak = Stats.RaceSneak;
	S.raceCrawl = Stats.RaceCrawl;
	WalkSpeed = ei::play::moveSpeed(ei::play::stanceRaceSpeed(S, Stance, false), Factor) * 100.0f;
	RunSpeed = ei::play::moveSpeed(ei::play::stanceRaceSpeed(S, Stance, true), Factor) * 100.0f;
	TurnRate = FMath::RadiansToDegrees(ei::play::turnRate(ei::play::stanceRaceSpeed(S, Stance, true), Factor));
	GetCharacterMovement()->RotationRate = FRotator(0.0f, TurnRate, 0.0f);
	// A party unit keeps a refused run until it walks (Tick: _walk_action's acknowledgement). Costly ground only
	// walks the run for now (UpdateSneak keeps the wish, moveMode2), so it does not cancel it.
	if (!CanRunIgnoringTerrain() && !(bPlayerUnit && RunRefusal() != 0))
	{
		bRunning = false;
	}
}

const TArray<FString>& AEIUnit::Pockets()
{
	if (!bPocketsRolled)
	{
		bPocketsRolled = true;
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this))
		{
			PocketItems = Data->RollLoot(Prototype, QuickItems, QuestItems);
		}
	}
	return PocketItems;
}

int32 AEIUnit::RestEntries = 0;
FString AEIUnit::LastRestClip;
FString AEIUnit::LastRestCross;
int32 AEIUnit::HiddenByStance = 0;
int32 AEIUnit::HiddenByDetect = 0;
int32 AEIUnit::PeripheralSights = 0;
int32 AEIUnit::CrownRays = 0;
int32 AEIUnit::CrownHidden = 0;
float AEIUnit::MinCrownRay = 1.0f;
int32 AEIUnit::LifeSights = 0;
int32 AEIUnit::SightChecks = 0;

void AEIUnit::TerrainGaitTick()
{
	// The cell the unit stands on, for its posture's class (fliers, class 0, are never on costly ground).
	bool bCheap = true;
	const int32 Class = MoveClass();
	const UEIGridNav* Nav = UEIGridNav::Get(this);
	if (Class != 0 && Nav && Nav->AppliesTo(this))
	{
		if (const ei::nav::Grid* View = Nav->View())
		{
			const FVector At = GetActorLocation();
			const ei::nav::CellPos Cell = ei::nav::cellOf({float(At.X / 100.0), float(-At.Y / 100.0)});
			if (View->in(Cell))
			{
				bCheap = ei::nav::runsOnCell(View->cellValue(View->indexOf(Cell), Class));
			}
		}
	}
	const bool bWants = bRunning && CanRunIgnoringTerrain();
	const bool bWasWalk = bTerrainWalk;
	bTerrainWalk = bWants && !ei::nav::terrainGaitStep(TerrainGait, bWants, bCheap);
	TerrainWalkTicks += bTerrainWalk ? 1 : 0;
	if (bWasWalk != bTerrainWalk)
	{
		UpdateLocomotionSpeed(false);
	}
}

int32 AEIUnit::MoveClass() const
{
	return Figure->PostureClass(Stance);
}

float AEIUnit::Noise() const
{
	const float Speed = GetVelocity().Size2D();
	const FString Action = Speed <= 10.0f ? TEXT("idle") : Stance == ei::play::StanceCrawl ? TEXT("crawl") : (bRunning && Stance == 0 ? TEXT("run") : TEXT("walk"));
	return ei::play::moveNoise(TCHAR_TO_UTF8(*Action), Stance, StepSound());
}

float AEIUnit::StepSound() const
{
	// Terrain.step_sound_at: the tiledesc.reg StepSound of the ground under the unit.
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::Terrain* T = Map.IsValid() ? Map->TerrainData() : nullptr;
	if (!Data || !Data->IsOpen() || !T)
	{
		return 1.0f;
	}
	const FVector P = GetActorLocation() / 100.0;
	return ei::play::stepSound(Data->Game().tiledesc, T->groundType(float(P.X), float(-P.Y)));
}

bool AEIUnit::SetStance(int32 NewStance, bool bCheck, bool bAnimate)
{
	NewStance = FMath::Clamp(NewStance, 0, 2);
	if (NewStance == Stance || bDead)
	{
		return NewStance == Stance;
	}
	// _posture_open: the new class must stand where the unit is (or a neighbour cell).
	bool bOpen = true;
	if (UEIGridNav* Grid = bCheck && EINavQuery::UsesGrid(this) ? UEIGridNav::Get(this) : nullptr)
	{
		bOpen = Grid->PostureOpen(this, Figure->PostureClass(NewStance));
	}
	else if (UNavigationSystemV1* Nav = bCheck ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) : nullptr)
	{
		if (const ANavigationData* NavData = Nav->GetDefaultNavDataInstance())
		{
			FNavLocation Out;
			const FSharedConstNavQueryFilter Filter = UNavigationQueryFilter::GetQueryFilter(*NavData, this, EINav::FilterFor(Figure->PostureClass(NewStance)));
			const FVector Ground = GetActorLocation() - FVector(0, 0, GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
			bOpen = Nav->ProjectPointToNavigation(Ground, Out, FVector(60.0f, 60.0f, 150.0f), NavData, Filter);
		}
	}
	if (!bOpen)
	{
		bRunning = bGaitRun = false;
		++StanceRefusals;
		return false;
	}
	const int32 OldStance = Stance;
	Stance = NewStance;
	if (Stance != ei::play::StanceStand)
	{
		bRunning = bGaitRun = false;
	}
	++StanceChanges;
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
	{
		AI->SetMoveClass(MoveClass());
	}
	// eye_z: the observer's eye drops with the posture (the capsule centre is at half height).
	const float Half = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	BaseEyeHeight = ei::play::eyeOffset(Half, Stance, false) - Half;
	RefreshSpeeds();
	RefreshStanceClips();
	if (bAnimate) PlayCross(OldStance);
	return true;
}

void AEIUnit::PlayCross(int32 OldStance)
{
	// GitHub #256: the original keeps one wanted posture (moveMode2) and changes it on its next tick, so a stance
	// ordered and taken back in a pause is never shown. A cross begun at this world time has not played a frame:
	// a later order replaces it, from the stance it left, and none plays when that is the stance wanted again.
	const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : -2.0;
	if (bCrossClip && InAction() && CrossStartedAt == WorldNow && CrossLeftStance != INDEX_NONE)
	{
		OldStance = CrossLeftStance;
		ActionLeft = 0.0f;
		bCrossClip = false;
		CrossStartedAt = -1.0;
		CrossLeftStance = PendingCrossFrom = INDEX_NONE;
		++CrossesReplaced;
	}
	// Preserve the posture the figure was showing when the first request arrived.
	if (PendingCrossFrom == INDEX_NONE) PendingCrossFrom = OldStance;
	if (InAction()) return;
	OldStance = PendingCrossFrom;
	PendingCrossFrom = INDEX_NONE;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Figure || bDead || OldStance == Stance || FParse::Param(FCommandLine::Get(), TEXT("EINoStanceCross")))
	{
		return;
	}
	AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
	const uint32 From = ei::play::stanceState(OldStance, StandState), To = ei::play::stanceState(Stance, StandState);
	// ChangeMoveMode 0x54a150 builds the transition only while the current order is not an attack (order kind 3,
	// 0x554b30): under an attack every posture change is instant, standing up from crawl or kneel included, and
	// a move or cast plays its clip even when the unit is moving (GitHub #120, owner decision Q-6; GitHub #257).
	const bool bAttackOrder = AI && AI->CurrentTarget();
	if (ei::anim::postureOf(From) == ei::anim::postureOf(To) || bAttackOrder)
	{
		return;
	}
	const uint32 WeaponBit = ei::gear::weaponBit(TCHAR_TO_UTF8(*Figure->WeaponType()));
	const FString Clip = Data->PickClipCode(Figure->Template(), ei::anim::crossCode(From, To, WeaponBit));
	if (Clip.IsEmpty() || !Figure->Play(Clip, 1.0f, 0.1f, true))
	{
		return;
	}
	StartActionLock(Figure->ClipLength());
	++StanceCrosses;
	CrossStartedAt = WorldNow;
	CrossLeftStance = OldStance;
	bCastClip = bActionClip = false;
	CastHoldAt = -1.0f;
	CastPreLeft = -1.0f;
	bCrossClip = true;
	bDirectCombatAction = false;
	LastCross = Clip;
	if (GetVelocity().Size2D() > 10.0f && AI)
	{
		// UE's path following holds the current move; it resumes when the clip ends.
		AI->PauseMove(AI->GetCurrentMoveRequestID());
		GetCharacterMovement()->StopMovementKeepPathing();  // GitHub #291: StopMovementImmediately aborts the paused order (MovementStop)
		bCrossHeld = true;
	}
}

bool AEIUnit::DropUnshownCross()
{
	const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : -2.0;
	if (!bCrossClip || !InAction() || CrossStartedAt != WorldNow)
	{
		return false;
	}
	StartActionLock(0.0f);
	ActionSeen = 0.0f;
	bCrossClip = false;
	CrossStartedAt = -1.0;
	CrossLeftStance = PendingCrossFrom = INDEX_NONE;
	if (bCrossHeld)
	{
		bCrossHeld = false;
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
		{
			if (AI->RefreshPostureRoute(this)) AI->ResumeMove(AI->GetCurrentMoveRequestID());
		}
	}
	bStandSnap = true;  // the new stance's idle at once
	StandWhileFrozen();
	++CrossesDropped;
	return true;
}

void AEIUnit::RestoreGait(const FEISavedUnit& Saved, bool bVillageEntry)
{
	const int32 Gait = bVillageEntry || Saved.bDead ? 2 : Saved.Gait;
	SetStance(ei::play::stanceOfGait(Gait), false, false);
	bGaitRun = Gait == 3;
	bRunning = !bVillageEntry && !Saved.bDead && Gait >= 2 && Saved.bRunning;
}

bool AEIUnit::SetGait(int32 InGait)
{
	InGait = FMath::Clamp(InGait, 0, 3);
	const int32 Target = ei::play::stanceOfGait(InGait);
	// set_gait's line checks the unit's own cell alone (_posture_open(st, false)); change_posture, which SetStance
	// runs, also takes a neighbour when the unit stands on a closed cell (AUD-8440791).
	bool bHere = Target == Stance || bDead;
	if (!bHere)
	{
		UEIGridNav* Grid = EINavQuery::UsesGrid(this) ? UEIGridNav::Get(this) : nullptr;
		bHere = !Grid || Grid->PostureOpen(this, Figure->PostureClass(Target), false);
	}
	const bool bOk = SetStance(Target);
	const int32 Said = ei::acks::gaitAck(bHere, bOk, InGait, RunRefusal());
	if (Said >= 0)
	{
		(Said == ei::acks::CHANGE_POSITION ? GaitAcks : PostureAcksRefused) += 1;
		UEIAudioSubsystem::Ack(this, Said);
	}
	bGaitRun = bOk && InGait == 3;
	if (bOk && InGait == 3)
	{
		bRunning = CanRunIgnoringTerrain() || (bPlayerUnit && RunRefusal() != 0);  // a refused run is said on the walk
	}
	else if (bOk && InGait == 2)
	{
		bRunning = false;
	}
	return bOk;
}

void AEIUnit::RefreshStandingClips()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const FString Template = Figure->Template();
	// code_for: the action in the standing state with the held weapon's bits.
	auto Pick = [&](const TCHAR* Action, const FString& Base, int32 PoseMod)
	{
		const FString Clip = Data ? EIArenaHooks::PickClip(this, Template, Action, int32(StandState), StandWeaponBit, PoseMod) : FString();
		return Clip.IsEmpty() ? Base : Clip;
	};
	const int32 Mod = Limp * int32(ei::anim::MOD_1);
	IdleClip = VillageIdleClip.IsEmpty() ? Pick(TEXT("idle"), BaseIdleClip, 0) : VillageIdleClip;
	WalkClip = Pick(TEXT("walk"), BaseWalkClip, Mod);
	RunClip = Pick(TEXT("run"), BaseRunClip, Mod);
}

FString AEIUnit::MoveStartFor(bool bRun)
{
	// The start uses the cycle's weapon, state and gait without its stage or limp bits: (code & 0x3fffff) | start.
	constexpr uint32 StageStart = 0x40000000u;
	if (Stats.RaceType != 0x32 || !Figure) return FString();
	const uint32 Cycle = ei::anim::adbCode(bRun ? "run" : "walk", uint32(StandState), uint32(StandWeaponBit), 0);
	const FString Clip = EIArenaHooks::PickClipCode(this, Figure->Template(), (Cycle & 0x003fffffu) | StageStart);
	return Clip.Len() && Figure->HasClip(Clip) ? Clip : FString();
}

bool AEIUnit::StandingCrossDue(float Speed) const
{
	const AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
	if (!Figure || bStandSnap || Stance != ei::play::StanceStand || Speed > 10.0f)
	{
		return false;
	}
	return ei::anim::crosses(StandState, ei::anim::standingState(AI && AI->IsAlert(), AI && AI->IsResting(), bHasNeutral), false);
}

bool AEIUnit::UpdateStanding(float Speed)
{
	const AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
	const uint32 Want = ei::anim::standingState(AI && AI->IsAlert(), AI && AI->IsResting(), bHasNeutral);
	const int32 WeaponBit = int32(ei::gear::weaponBit(TCHAR_TO_UTF8(*Figure->WeaponType())));
	const int32 WantLimp = ei::play::limpModifier(LegFactor(), bHasNeutral);
	if (Want == StandState && WeaponBit == StandWeaponBit && WantLimp == Limp && !bStandSnap)
	{
		if (bCrossDeferred && (Speed > 10.0f || Stance != ei::play::StanceStand))
		{
			bCrossDeferred = false;
		}
		if (!bCrossDeferred || (AI && AI->WillWalk()))
		{
			return false;
		}
		bCrossDeferred = false;
		return PlayStandingCross(CrossDeferredFrom, Want, WeaponBit, Speed);
	}
	// unit.gd: the idle that shows a fight's end comes on the tick after its order ended.
	if (Want != ei::anim::ST_ATTACK && StandState == ei::anim::ST_ATTACK && !bStandSnap && !bRelaxDue)
	{
		bRelaxDue = true;
		return false;
	}
	bRelaxDue = false;
	bCrossDeferred = false;
	if (WantLimp != Limp)
	{
		Limp = WantLimp;
		RefreshStanceClips();
	}
	const uint32 Old = StandState;
	const bool bSnap = bStandSnap;
	StandState = Want;
	StandWeaponBit = WeaponBit;
	bStandSnap = false;
	RefreshStandingClips();
	if (Want == ei::anim::ST_REST && Old != ei::anim::ST_REST)
	{
		++RestEntries;
		LastRestClip = IdleClip;
	}
	// _update_pose: only a unit that stays idle crosses; one about to walk (an attack
	// out of reach, a walk held by a clip) keeps going unless its posture changes.
	if (bSnap || Stance != ei::play::StanceStand || !ei::anim::crosses(Old, Want, Speed > 10.0f || (AI && AI->WillWalk())))
	{
		if (!bSnap && Stance == ei::play::StanceStand && Speed <= 10.0f && AI && AI->WillWalk() && ei::anim::crosses(Old, Want, false))
		{
			bCrossDeferred = true;
			CrossDeferredFrom = Old;
		}
		return false;
	}
	return PlayStandingCross(Old, Want, WeaponBit, Speed);
}

bool AEIUnit::PlayStandingCross(uint32 Old, uint32 Want, int32 WeaponBit, float Speed)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("EINoStanceCross")))
	{
		return false;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const FString Clip = Data ? Data->PickClipCode(Figure->Template(), ei::anim::crossCode(Old, Want, uint32(WeaponBit))) : FString();
	if (Clip.IsEmpty() || !Figure->Play(Clip, 1.0f, 0.1f, true))
	{
		return false;
	}
	StartActionLock(Figure->ClipLength());
	++StandingCrosses;
	bCrossClip = true;
	bDirectCombatAction = false;
	LastStandingCross = Clip;
	if (Old == ei::anim::ST_REST || Want == ei::anim::ST_REST)
	{
		LastRestCross = Clip;
	}
	if (Speed > 10.0f)
	{
		// A posture change while moving (rest -> standing): the remake stops,
		// crosses standing and re-plans; UE's path following holds the move.
		if (AEIUnitAI* Mover = Cast<AEIUnitAI>(GetController()))
		{
			Mover->PauseMove(Mover->GetCurrentMoveRequestID());
			GetCharacterMovement()->StopMovementKeepPathing();  // the paused order resumes after the cross (GitHub #291)
			bCrossHeld = true;
		}
	}
	return true;
}

void AEIUnit::RefreshStanceClips()
{
	StanceIdle.Reset();
	StanceMove.Reset();
	if (Stance == ei::play::StanceStand)
	{
		return;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data)
	{
		return;
	}
	// _update_pose: kneeling is the ADB's warry state, crawling lie; the crawl clip is a walk lying down.
	const int32 WeaponBit = int32(ei::gear::weaponBit(TCHAR_TO_UTF8(*Figure->WeaponType())));
	const int32 State = int32(ei::play::stanceState(Stance, 0x10000));
	StanceIdle = EIArenaHooks::PickClip(this, Figure->Template(), TEXT("idle"), State, WeaponBit);
	StanceMove = EIArenaHooks::PickClip(this, Figure->Template(), Stance == ei::play::StanceCrawl ? TEXT("crawl") : TEXT("walk"), State, WeaponBit,
		Limp * int32(ei::anim::MOD_1));
}

double AEIUnit::EyeZ(bool bPosture) const
{
	const float Half = Figure ? Figure->FigureHalfZ : 0.9f;
	const bool bDown = bPosture && (!IsAlive() || Stance == ei::play::StanceCrawl);
	const UEIGridNav* Nav = UEIGridNav::Get(this);
	// world._stand_z: the ground or a floor, not where the capsule has settled.
	const double Ground = Nav && Nav->AppliesTo(this) ? Nav->StandZ(LogicLocation()) : FeetLocation().Z;
	if (MoveClass() == 0 && Stats.Altitude >= 0.5f)
	{
		return Ground + 150.0 * double(Stats.HeadHeight);  // a flier's eye knows no posture
	}
	return Ground + 100.0 * double(ei::fog::eyeOffset(Half, bDown, bPosture && Stance == ei::play::StanceKneel));
}

void AEIUnit::CrossAtDraw()
{
	const AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
	if (!AI || LastTickFrame != GFrameCounter || ActionLeft > 0.0f || bDead || Stance != ei::play::StanceStand || GetVelocity().Size2D() > 10.0f)
	{
		return;
	}
	const uint32 Want = ei::anim::standingState(AI->IsAlert(), AI->IsResting(), bHasNeutral);
	if (Want == StandState || !ei::anim::crosses(StandState, Want, false))
	{
		return;
	}
	const uint32 Old = StandState;
	StandState = Want;
	bRelaxDue = false;
	RefreshStandingClips();
	if (PlayStandingCross(Old, Want, StandWeaponBit, 0.0f))
	{
		ActionSeen = ActionLeft;  // it counts down on this unit's next tick
	}
}

UAISense_Sight::EVisibilityResult AEIUnit::CanBeSeenFrom(const FCanBeSeenFromContext& Context, FVector& OutSeenLocation,
	int32& OutNumberOfLoSChecksPerformed, int32& OutNumberOfAsyncLosCheckRequested, float& OutSightStrength, int32* UserData,
	const FOnPendingVisibilityQueryProcessedDelegate* Delegate)
{
	if (const AEIUnit* Observer = Cast<AEIUnit>(Context.IgnoreActor); Observer && !EIArenaHooks::Scope(Observer, this, true)) return UAISense_Sight::EVisibilityResult::NotVisible;
	OutNumberOfLoSChecksPerformed = 0;
	OutNumberOfAsyncLosCheckRequested = 0;
	OutSightStrength = 1.0f;
	++SightChecks;
	if (bScriptHidden)
	{
		return UAISense_Sight::EVisibilityResult::NotVisible;
	}
	const FVector Target = LogicLocation();  // unit.gd pos
	// can_notice_with: sight within the observer's vision arc and its sight x its
	// sight factor (darkness, weather) x the target's vis_factor x its sight
	// detectability (invisibility; 1.05 to keep it), through a clear ray; where that
	// fails, peripheral vision in front within the observer's peripheral_skills,
	// with no ray at all (game.exe 5ca5a0 LAB_005ca794: no line-of-sight call on
	// that branch; ACC-8174a24, before: a clear ray was needed).
	// Life sense last: within the observer's life sense x the target's life
	// detectability, in any direction and through walls. (The perception's
	// own cone and radius cover all three: AEIUnitAI::ApplySenses.)
	const AEIUnitAI* AI = nullptr;
	const AEIUnit* Seer = nullptr;
	if (const APawn* Observer = Cast<APawn>(Context.IgnoreActor))
	{
		AI = Cast<AEIUnitAI>(Observer->GetController());
		Seer = Cast<AEIUnit>(Observer);
	}
	bool bSight = true, bPeripheral = false, bPeripheralAny = false;
	float DistM = 0.0f, SightAngle = 0.0f;
	if (AI && Seer)
	{
		const bool bWas = Context.bWasVisible && *Context.bWasVisible;
		const float Full = AI->SightRadius() * (bWas ? 1.05f : 1.0f);
		const float Radius = AI->NoticeRadius(this, bWas);
		const double D2 = FVector::DistSquared2D(Context.ObserverLocation, Target);  // can_notice_with's d is flat
		const FVector To = Target - Seer->LogicLocation();
		DistM = float(To.Size2D() / 100.0);
		const float Angle = FMath::Acos(FMath::Clamp(float(FVector::DotProduct(To.GetSafeNormal2D(),
			Seer->GetActorForwardVector().GetSafeNormal2D())), -1.0f, 1.0f));
		const bool bInArc = Angle <= FMath::DegreesToRadians(AI->VisionHalfArc());
		bSight = bInArc && D2 <= Radius * Radius;
		SightAngle = Angle;
		bPeripheralAny = ei::play::peripheralSees(DistM, Seer->Stats.Peripheral / 100.0f, Angle);
		bPeripheral = !bSight && bPeripheralAny;
		if (bInArc && !bSight && !bPeripheral)
		{
			const float Seen = Full * VisFactor();
			HiddenByStance += D2 <= Full * Full && D2 > Seen * Seen ? 1 : 0;
			HiddenByDetect += D2 <= Seen * Seen ? 1 : 0;
		}
	}
	// can_notice_with on a grid world: its ray is the only thing between the eyes, as NavGrid.ray is in Godot.
	const UEIGridNav* SightGrid = AI && Seer ? UEIGridNav::Get(this) : nullptr;
	if (SightGrid && SightGrid->AppliesTo(this))
	{
		const FVector Eye(Target.X, Target.Y, EyeZ(true));
		const FVector SeerEye(Context.ObserverLocation.X, Context.ObserverLocation.Y, Seer->EyeZ(false));
		if (bSight)
		{
			++OutNumberOfLoSChecksPerformed;
			const float Ray = SightGrid->SightRay(SeerEye, Eye);
			if (Ray < 1.0f)
			{
				++CrownRays;
				MinCrownRay = FMath::Min(MinCrownRay, Ray);
			}
			const float Radius = AI->NoticeRadius(this, Context.bWasVisible && *Context.bWasVisible);
			if (FVector::DistSquared2D(Context.ObserverLocation, Target) < FMath::Square(Ray * Radius))
			{
				OutSeenLocation = Target;
				return UAISense_Sight::EVisibilityResult::Visible;
			}
			CrownHidden += Ray < 1.0f && !bPeripheralAny ? 1 : 0;
		}
		if (bPeripheralAny)
		{
			++PeripheralSights;
			OutSeenLocation = Target;
			return UAISense_Sight::EVisibilityResult::Visible;
		}
	}
	else if (bSight || bPeripheral)
	{
		if (bPeripheral)
		{
			++PeripheralSights;
			OutSeenLocation = Target;
			return UAISense_Sight::EVisibilityResult::Visible;
		}
		FCollisionQueryParams Params(SCENE_QUERY_STAT(EISight), true, Context.IgnoreActor);
		Params.AddIgnoredActor(this);
		// Crowns are not in the trace: NavGrid.ray's 0.99 a crowned step scales
		// the sight radius (d < ray x r); peripheral sight needs ray > 0.0001.
		const AEIMapActor* Ground = AEIMapActor::Find(this);
		if (Ground)
		{
			Ground->IgnoreSightPass(Params);
		}
		FHitResult Hit;
		++OutNumberOfLoSChecksPerformed;
		// world.sight_ray: to the target's eye in its posture (a crawler's is near the ground), not its middle.
		const float HalfZ = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		const FVector TargetEye(Target.X, Target.Y, Target.Z - HalfZ + ei::play::eyeOffset(HalfZ, Stance, true));
		const float Ray = Ground ? Ground->SightRay(Context.ObserverLocation, TargetEye) : 1.0f;
		if (Ray < 1.0f && AI && Seer)
		{
			++CrownRays;
			const float Radius = AI->NoticeRadius(this, Context.bWasVisible && *Context.bWasVisible);
			const bool bRaySight = FVector::DistSquared2D(Context.ObserverLocation, Target) < FMath::Square(Ray * Radius);
			CrownHidden += !bRaySight && !bPeripheralAny ? 1 : 0;
			bSight = bRaySight;
			MinCrownRay = FMath::Min(MinCrownRay, Ray);
		}
		if (bSight && !GetWorld()->LineTraceSingleByChannel(Hit, Context.ObserverLocation, TargetEye, ECC_Visibility, Params))
		{
			OutSeenLocation = Target;
			return UAISense_Sight::EVisibilityResult::Visible;
		}
		// The sight's ray failed: peripheral vision in front, with no ray (5ca5a0).
		if (bPeripheralAny)
		{
			++PeripheralSights;
			OutSeenLocation = Target;
			return UAISense_Sight::EVisibilityResult::Visible;
		}
	}
	if (Seer && ei::fog::lifeSees(Seer->LifeSense(), LifeDetect(), DistM, !IsAlive()))
	{
		++LifeSights;
		OutSeenLocation = Target;
		return UAISense_Sight::EVisibilityResult::Visible;
	}
	return UAISense_Sight::EVisibilityResult::NotVisible;
}

void AEIUnit::AddFlyingNumber(int32 Number, uint8 Flags)
{
	// The shared admission (both seats' hit numbers use it too): dropped while the option is off.
	FlyingNumbersAdded += EIHitFeedback::AddNumber(GetWorld(), FlyingNumbers, Number, Flags) ? 1 : 0;
}

void AEIUnit::InitTraining()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	const ei::play::Training T = ei::play::heroTraining(*Data->Game().db, TCHAR_TO_UTF8(*Prototype));
	Skills.Reset();
	for (int32 S : T.skills)
	{
		Skills.Add(S);
	}
	TrainedPerks.Reset();
	for (const std::string& P : T.perks)
	{
		TrainedPerks.Add(UTF8_TO_TCHAR(P.c_str()));
	}
	Spells.Reset();
	for (const std::string& S : ei::play::heroSpells(*Data->Game().db, TCHAR_TO_UTF8(*Prototype)))
	{
		Spells.Add(UTF8_TO_TCHAR(S.c_str()));
	}
	RefreshLoad();  // each spell is a spell item (ACC-a21dc30)
}

static ei::play::Training TrainingOf(const AEIUnit& U)
{
	ei::play::Training T;
	for (int32 I = 0; I < ei::play::SkillCount && I < U.Skills.Num(); ++I)
	{
		T.skills[size_t(I)] = U.Skills[I];
	}
	for (const FString& P : U.TrainedPerks)
	{
		T.perks.push_back(TCHAR_TO_UTF8(*P));
	}
	T.str = U.GrantStr;
	T.dex = U.GrantDex;
	T.intel = U.GrantInt;
	T.refundCredit = U.TrainingRefundCredit;
	return T;
}

bool AEIUnit::EnsureNpcCharacter()
{
	if (!HasTraining())
	{
		// npc_character: the character carries the kit the NPC stands in (merc_kit). A clerk's or script's grant
		// rebuilt the figure from an empty own kit and drew Kel naked (2.0.0-experimental.11 playtest, CL-182);
		// hiring already took the kit first (make_merc).
		if (!bFigureOwnGear && Armors.IsEmpty() && Weapons.IsEmpty()) TakeSpawnKit();
		InitTraining();
		// npc_character: the npcs row's total experience; nothing unspent.
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const FEIUnitStats S = Data && Data->IsOpen() ? Data->UnitStats(Prototype, true) : FEIUnitStats();
		if (S.bFound)
		{
			TotalExperience = S.TotalExperience;
			Stats.TotalExperience = S.TotalExperience;
		}
	}
	if (!HasTraining()) return false;
	ApplyTraining(TrainingOf(*this), Experience);
	return true;
}

void AEIUnit::JoinAsHero()
{
	bPlayerUnit = true;
	EnsureNpcCharacter();
	RefreshSpeeds();
}

void AEIUnit::TakeSpawnKit()
{
	Armors = SpawnRecord.bHasArmors ? SpawnRecord.Armors : Stats.Wears;
	Weapons.Reset();
	if (SpawnRecord.bHasWeapons) Weapons = SpawnRecord.Weapons;
	else if (!Stats.Weapon.IsEmpty()) Weapons.Add(Stats.Weapon);
	WeaponInstances.Reset();
	WeaponCellInstances.Reset();
	WeaponSlots.Reset();
	ArmorWear.Init(0.0f, Armors.Num());
	WeaponWear.Init(0.0f, Weapons.Num());
	EnsureWeaponCellInstances();
}

void AEIUnit::LeaveAsHero()
{
	bPlayerUnit = false;
	RefreshSpeeds();
}

bool AEIUnit::ScriptGrant(const FString& Builtin, const FString& Skill, int32 N)
{
	// Unrecruited NPCs keep the character they receive with the first grant
	// (AUD-4551ef5). Monsters have skill bytes but no camp or attribute grants.
	ei::play::Training Row;
	if (!HasTraining() && StartingTraining(Row) && !EnsureNpcCharacter()) return false;
	ei::play::Training T = TrainingOf(*this);
	if (Builtin == TEXT("GiveSkill"))
	{
		ei::training::ScriptProgress Progress;
		Progress.debt = ExperienceDebt;
		if (!HasTraining() || ExtraSkills.Num() != 3)
		{
			const auto* Db = UEIGameDataSubsystem::Db(this);
			if (!Db || (!HasTraining() && !Db->find("monster_prototypes", TCHAR_TO_UTF8(*Prototype)))) return false;
			const auto Base = ei::training::scriptBase(*Db, TCHAR_TO_UTF8(*Prototype), Progress);
			if (!HasTraining())
			{
				T = Base;
				if (CreatureSkills.Num() == ei::play::SkillCount)
					for (int32 I = 0; I < CreatureSkills.Num(); ++I) T.skills[I] = CreatureSkills[I];
			}
		}
		if (ExtraSkills.Num() == 3)
			for (int32 I = 0; I < 3; ++I) Progress.hidden[I] = ExtraSkills[I];
		if (!ei::training::scriptTrain(T, TotalExperience, TCHAR_TO_UTF8(*Skill), N, &Progress)) return false;
		ExtraSkills.Reset();
		for (int Level : Progress.hidden) ExtraSkills.Add(uint8(Level));
		ExperienceDebt = Progress.debt;
		Stats.TotalExperience = TotalExperience;
		if (!HasTraining())
		{
			CreatureSkills.Reset();
			for (int Level : T.skills) CreatureSkills.Add(uint8(Level));
			if (!bDead) RefreshExperiencePools();
			++ScriptGrants;
			return true;
		}
	}
	else
	{
		if (!HasTraining()) return false;
		const FVector& B = SpawnRecord.Complexion;
		ei::Vec3 C{float(B.X), float(B.Y), float(B.Z)};
		if (!ei::training::scriptAttribute(T, C, TCHAR_TO_UTF8(*Builtin), N))
		{
			return false;
		}
		SpawnRecord.Complexion = FVector(C.x, C.y, C.z);
	}
	// PAR-d4ab858: RaiseSkill (0x528ab0) and RaiseDexterity write only the new maximum stamina; the current stays
	// where it was (before: scaled with the maximum, as AUD-8d0d10e fixed for experience awards).
	const float KeptStamina = Mana;
	ApplyTraining(T, Experience);
	Mana = KeptStamina;
	++ScriptGrants;
	return true;
}

bool AEIUnit::Train(bool bPerk, const FString& Target)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (bDead || !HasTraining() || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		return false;
	}
	ei::play::Training T = TrainingOf(*this);
	const std::string Code = TCHAR_TO_UTF8(*Target);
	float Exp = Experience;
	ei::training::Perks Perks(*Data->Game().db);
	// PAR-8a7f111: a perk whose Strength/Dexterity/Intelligence floor the hero misses is not learnable (0x5260a0).
	const std::array<float, 3> Attributes = ei::training::heroAttributes(*Data->Game().db, TCHAR_TO_UTF8(*Prototype), T);
	if (!(bPerk ? Perks.learn(T, Exp, Code, &Attributes) : ei::training::raiseSkill(T, Exp, ei::training::skillIndex(Code))))
	{
		return false;
	}
	ApplyTraining(T, Exp);
	return true;
}

bool AEIUnit::StartingTraining(ei::play::Training& Out) const
{
	return EICharacterView::ResetBaseline(this, Prototype, StartingSkills, StartingPerks, Out);
}

bool AEIUnit::Untrain(bool bPerk, const FString& Target)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (bDead || !HasTraining() || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		return false;
	}
	ei::play::Training T = TrainingOf(*this);
	float Exp = Experience;
	ei::training::Perks Perks(*Data->Game().db);
	if (!ei::training::unlearnRank(Perks, T, Exp, bPerk, TCHAR_TO_UTF8(*Target)))
	{
		return false;
	}
	ApplyTraining(T, Exp);
	return true;
}

bool AEIUnit::RefundTraining(bool bFull)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (bDead || !HasTraining() || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		return false;
	}
	ei::play::Training T = TrainingOf(*this), Start;
	const bool bStart = StartingTraining(Start);
	float Exp = Experience;
	ei::training::Perks Perks(*Data->Game().db);
	if (!ei::training::refund(Perks, T, Exp, bStart ? &Start : nullptr, bFull))
	{
		return false;
	}
	ApplyTraining(T, Exp);
	return true;
}

void AEIUnit::ApplyTraining(const ei::play::Training& T, float Exp)
{
	Experience = Exp;
	TrainingRefundCredit = T.refundCredit;
	for (int32 I = 0; I < ei::play::SkillCount; ++I)
	{
		Skills[I] = T.skills[size_t(I)];
	}
	TrainedPerks.Reset();
	for (const std::string& P : T.perks)
	{
		TrainedPerks.Add(UTF8_TO_TCHAR(P.c_str()));
	}
	GrantStr = T.str;
	GrantDex = T.dex;
	GrantInt = T.intel;
	RefitTraining();
}

void AEIUnit::RefitTraining()
{
	// Combat.hero_stats: the new attributes and perks, the pools at their fractions.
	const float HpFraction = Stats.MaxHP > 0.0f ? HP / Stats.MaxHP : 1.0f;
	const float MpFraction = Stats.MaxMana > 0.0f ? Mana / Stats.MaxMana : 1.0f;
	{
		TGuardValue<bool> Training(GEITrainingRefresh, true);
		RefreshEquipment();
	}
	// The strength / weakness effects' factor stays on the new maximum, and so does the co-op monster scaling, which
	// SetCoopScale divides out later (PAR-440befb: a companion hired with scaling on kept MaxHP / factor).
	Stats.MaxHP = HealthLimit(ei::play::experiencePool(TotalExperience, Stats.Str, Stats.HealthPerk));
	if (Body.empty)
	{
		HP = Stats.MaxHP * HpFraction;
	}
	else
	{
		ei::play::setBodyMaxHp(Body, Stats.MaxHP);
		HP = ei::play::bodyHp(Body);
	}
	SetManaLimit(ei::play::experiencePool(TotalExperience, Stats.Dex, Stats.ManaPerk, true));
	Mana = Stats.MaxMana * MpFraction;
	++Trainings;
}

float AEIUnit::ExperiencePool(bool bMana) const
{
	if (PetXp.bPresent)
		return ei::play::experiencePool(TotalExperience, bMana ? PetXp.Dexterity : PetXp.Strength,
			bMana ? PetXp.ManaPerk : PetXp.HealthPerk, bMana);
	return ei::play::experiencePool(TotalExperience, bMana ? Stats.Dex : Stats.Str,
		bMana ? Stats.ManaPerk : Stats.HealthPerk, bMana);
}

void AEIUnit::ResizeKeyedPools()
{
	if (!bKeyedPools || bDead) return;
	Stats.MaxHP = HealthLimit(ExperiencePool(false));
	if (Body.empty) HP = FMath::Min(HP, Stats.MaxHP);
	else
	{
		ei::play::setBodyMaxHp(Body, Stats.MaxHP);
		HP = ei::play::bodyHp(Body);
	}
	SetManaLimit(ExperiencePool(true));
	Mana = FMath::Min(Mana, Stats.MaxMana);
	++KeyedResizes;
	RefreshSpeeds();
}

void AEIUnit::RefreshExperiencePools()
{
	// XpRules._refresh_pools: only the experience-sized pools change.
	const float HpFraction = Stats.MaxHP > 0.0f ? HP / Stats.MaxHP : 1.0f;
	Stats.MaxHP = HealthLimit(ExperiencePool(false));  // PAR-440befb
	if (Body.empty)
	{
		HP = Stats.MaxHP * HpFraction;
	}
	else
	{
		// _set_max_hp: each part keeps its ratio; the wounds stay.
		ei::play::setBodyMaxHp(Body, Stats.MaxHP);
		HP = ei::play::bodyHp(Body);
	}
	// The original XP write (0x5239b0) stores the new maximum stamina only; the current stamina stays, so an award
	// grants none to spend (AUD-8d0d10e: before, it kept its fraction of the larger pool).
	SetManaLimit(ExperiencePool(true));
	Mana = FMath::Min(Mana, Stats.MaxMana);
}

void AEIUnit::AwardShare(float Share, float Total, int32 Count, const char* Source)
{
	if (EIMods::HasFormula("experience_share"))
	{
		Share = EIMods::ExperienceShare(this, EIMods::ToUtf8(Prototype), bPlayerUnit, MercNumber >= 0 || bPet, Share, Total, Count, Source);
		if (EIMods::FormulaStopped()) return;
	}
	GainExperience(Share);
}

float AEIUnit::GainExperience(float Share)
{
	ei::play::Experience E{Experience, TotalExperience, ExperienceDebt};
	float Gained = 0.0f;
	const float Added = ei::play::gainExperience(E, Share, PetXp.bPresent ? PetXp.Intelligence : Stats.Intel, &Gained);
	if (!FMath::IsFinite(Gained) || !FMath::IsFinite(E.total) || !FMath::IsFinite(E.exp)) return 0.f;
	Experience = E.exp;
	TotalExperience = E.total;
	ExperienceDebt = E.debt;
	++ExperienceGains;
	if (!bDead)
	{
		RefreshExperiencePools();
	}
	// The original client handler (0x66a560) stores the share as a float and FISTPs it, half to even: 2.5 shows 2
	// (AUD-f92c74a: before, RoundToInt showed 3).
	const int32 Number = int32(FMath::RoundHalfToEven(Gained));
	AddFlyingNumber(Number, 8);
	if (auto* Session = UEICoopSessionSubsystem::Get(this))
	{
		Session->QueueHitFeedback(*this, Number, 8);
	}
	return Added;
}

void AEIUnit::SetCoopScale(float HealthMul, float DamageMul)
{
	// GameUnit._set_max_hp: health keeps its fraction.
	CoopDamageMul = DamageMul;
	if (HealthMul == CoopHealthMul || HealthMul <= 0.0f) return;
	const float Ratio = HealthMul / CoopHealthMul;
	CoopHealthMul = HealthMul;
	Stats.MaxHP *= Ratio;
	if (Body.empty) HP *= Ratio;
	else
	{
		ei::play::setBodyMaxHp(Body, Stats.MaxHP);
		HP = ei::play::bodyHp(Body);
	}
}

bool AEIUnit::SharesExperience() const
{
	return ei::progression::sharesExperience(bPlayerUnit, bDead, UEIGameplaySettings::ReviveNow() == 1, IsPartyHero());
}

void AEIUnit::AwardKill(AEIUnit* Killer)
{
	if (!Killer || !Killer->bPlayerUnit || bPlayerUnit)
	{
		return;
	}
	AwardExperience(Stats.KillExperience);
}

void AEIUnit::AwardExperience(float Amount)
{
	if (Amount == 0.0f)
	{
		return;
	}
	// XpRules.give(..., "kill"): a formula mod's experience_reward over the whole amount.
	if (EIMods::HasFormula("experience_reward") && (!EIMods::Formula(this, "experience_reward", Amount, {}, "kill") || Amount == 0.0f))
	{
		return;
	}
	if (const auto* Mode = GetWorld()->GetAuthGameMode<AEICoopSessionPlayGameMode>())
	{
		if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->AwardNetworkExperience(*Mode, Amount, true);
		return;
	}
	TArray<AEIUnit*> Members;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (It->SharesExperience())
		{
			Members.Add(*It);
		}
	}
	// The remake's "sp_full_xp" option: the whole reward for everyone or the main hero.
	const int32 Option = UEIGameplaySettings::SpFullXpNow();
	const AEIUnit* Main = AEIPlayGameMode::MainHero(this);
	for (AEIUnit* M : Members)
	{
		M->AwardShare(ei::play::partyShareFor(Amount, Members.Num(), Option, M == Main), Amount, Members.Num(), "kill");
	}
	EIMods::CompanionExperience(this, "kill");
}

// AstralChallengeRewards.claim: the added loot joins this corpse; returns the added experience.
float AEIUnit::ClaimChallengeReward(AEIUnit* Killer)
{
	if (bPlayerUnit || !Killer || !Killer->bPlayerUnit)
	{
		return 0.0f;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	if (!Data || !Data->IsOpen() || !Script || !Mode || Data->CampaignId() != TEXT("lost_in_astral") || !Data->Game().db)
	{
		return 0.0f;
	}
	const std::string Zone = TCHAR_TO_UTF8(*Mode->CurrentZone.ToLower());
	const std::string Proto = TCHAR_TO_UTF8(*Prototype);
	ei::astralrewards::Victim Victim;
	Victim.astral = true;
	Victim.killerInParty = true;
	Victim.dead = true;
	Victim.id = ScriptId;
	const ei::astralrewards::Row* Row = ei::astralrewards::payable(Zone, Proto, Data->Game().db->find("monster_prototypes", Proto), Victim);
	if (!Row)
	{
		return 0.0f;
	}
	const std::string Flag = ei::astralrewards::claimVar(Zone, ScriptId);
	if (Script->Var(Flag) != 0.0f)
	{
		return 0.0f;
	}
	Script->SetVar(Flag, 1.0f);
	for (const std::string& Item : Row->reward)
	{
		Loot.Add(UTF8_TO_TCHAR(Item.c_str()));
	}
	return Row->xp;
}

void AEIUnit::Kill(ei::anim::BlowSide From)
{
	if (!bDead)
	{
		HP = 0.0f;
		Die(nullptr, From);
	}
}

void AEIUnit::KillBy(AEIUnit* Killer)
{
	if (!bDead)
	{
		HP = 0.0f;
		Die(Killer, BlowSideOf(Killer));
	}
}

bool AEIUnit::HoldStoryPose() const
{
	if (StoryClip.IsEmpty() || !Figure) return false;
	return ei::anim::holdStoryPose(UEIBriefingSubsystem::IsVillage(this), bPlayerUnit, Figure->CurrentClip() == StoryClip);
}

float AEIUnit::PlayScriptClip(const FString& Name)
{
	if (bDead || !Figure)
	{
		return 0.0f;
	}
	if (Figure->HasClip(Name))
	{
		if (!Figure->Play(Name, 1.0f, 0.1f, true))
		{
			return 0.0f;
		}
		StartActionLock(Figure->ClipLength());
		bActionClip = true;
		bCastClip = false;
		bDirectCombatAction = false;
		StoryClip = Figure->CurrentClip();
		LastScriptClip = StoryClip;
		bStoryClipSeen = true;
		return ActionLeft;
	}
	StoryClip.Reset();
	const float Length = PlayAction(Name);
	bDirectCombatAction = false;
	return Length;
}

void AEIUnit::SetScriptHidden(bool bHide)
{
	bScriptHidden = bHide;
	SetActorHiddenInGame(bHide || bShotHidden || FogDrawnOut());
	SetActorEnableCollision(!bHide);
}

void AEIUnit::SetShotHidden(bool bHide)
{
	bShotHidden = bHide;
	SetActorHiddenInGame(bHide || bScriptHidden || FogDrawnOut());
}

void AEIUnit::SetActorHiddenInGame(bool bNewHidden)
{
	// Also covers script, briefing and direct-view visibility changes. The
	// first visible frame must use the current clock, not the last shown pose.
	if (!bNewHidden && Figure) Figure->SynchronizePose();
	Super::SetActorHiddenInGame(bNewHidden);
}

bool AEIUnit::FoggedForPeers() const
{
	if (bFogged || bTalkRevealed) return true;
	const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(this);
	return Fog && Fog->Unsettled(this);
}

void AEIUnit::SetFogged(bool bFog, bool bInTalkRevealed)
{
	bTalkRevealed = bInTalkRevealed;
	// The fog only hides the drawing: collision and simulation stay. The minimap and the AI read bFogged at once; the
	// drawing fades (Tick) and is hidden once it has gone, and picking (IsHidden) follows the drawing.
	if (bFogged != bFog)
	{
		bFogged = bFog;
		EIUnitView::SetFogVisibility(*this, Figure, FogShown, bFogged, bScriptHidden || bShotHidden, !bFogged,
			IsActorTickEnabled(), ei::spells::figureStealth(Buffs));
	}
}

void AEIUnit::SnapFogFade()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIUnit_SnapFogFade);
	if (bFogged && EIUnitView::DrawAll(*this))
	{
		EIUnitView::SetFogVisibility(*this, Figure, FogShown, bFogged, bScriptHidden || bShotHidden, true,
			false, ei::spells::figureStealth(Buffs));
		return;
	}
	FogShown = bFogged ? 0.0f : 1.0f;
	// Showing again is SetFogged's (and the briefings'); here only the hide the fade would have ended with.
	if (bFogged && !IsHidden())
	{
		SetActorHiddenInGame(true);
	}
	EIUnitView::FogFadeStep(*this, Figure, FogShown, bFogged, ei::spells::figureStealth(Buffs), 0.f);
}

int32 AEIUnit::ShowCutParts(int32 Before)
{
	const int32 Severed = ei::play::severedMask(Body);
	const int32 Newly = Severed & ~Before;
	PartsSevered += FMath::CountBits(uint32(Newly));
	// _show_severed(mask, fly): hide each new chain and throw it when in view, outward from the body (CL-396).
	if (Figure && (Newly || Severed != Figure->SeveredMask())) LimbsThrown += Figure->ShowSevered(Severed, Newly != 0);
	return Newly;
}

void AEIUnit::SaveEffects(TArray<FEISavedEffect>& Out) const
{
	Out.Reset();
	for (const std::pair<const std::string, ei::spells::Buff>& It : Buffs)
	for (const ei::spells::Buff& B : ei::spells::buffCopies(It.second))
	{
		FEISavedEffect& E = Out.AddDefaulted_GetRef();
		E.Name = UTF8_TO_TCHAR(It.first.c_str());
		E.Ticks = B.ticks;
		E.DmgMul = B.dmgMul;
		E.HpMul = B.hpMul;
		E.ActionsAdd = B.actionsAdd;
		E.RegenMul = B.regenMul;
		E.Armor = B.armor;
		E.Resist = UTF8_TO_TCHAR(B.resist.c_str());
		E.bNoCast = B.noCast;
		E.Sense = B.sense;
		E.SenseAdd = B.senseAdd;
		E.Detect = B.detect;
		E.DetectAdd = B.detectAdd;
		E.Value = B.value;
		E.Strength = B.strength;
		E.bStun = B.stun;
		E.bEnding = B.ending;
		if (const TPair<FString, float>* Shown = BuffShown.Find(E.Name))
		{
			E.Code = Shown->Key;
			E.K = Shown->Value;
		}
		E.bQuiet = BuffQuiet.Contains(E.Name);
	}
}

void AEIUnit::TakeEffects(const TArray<FEISavedEffect>& In)
{
	Buffs.clear();
	BuffShown.Reset();
	BuffQuiet.Reset();
	for (const FEISavedEffect& E : In)
	{
		ei::spells::restoreBuffCopy(Buffs, TCHAR_TO_UTF8(*E.Name), EISavedEffects::Buff(E));
		if (E.K >= 0.0f && !E.Code.IsEmpty())
		{
			BuffShown.Add(E.Name, {E.Code, E.K});
		}
		if (E.bQuiet) BuffQuiet.Add(E.Name);
	}
	RefreshBuffs();
}

void AEIUnit::ShowStealth(float DeltaSeconds)
{
	EIUnitView::FogFadeStep(*this, Figure, FogShown, bFogged, ei::spells::figureStealth(Buffs), DeltaSeconds);
}

int32 AEIUnit::TakeDecidedBody(const TArray<float>& Health, const TArray<int32>& States)
{
	const int32 Before = ei::play::severedMask(Body);
	for (int32 I = 0; I < int32(Body.parts.size()) && I < Health.Num() && I < States.Num(); ++I)
	{
		ei::play::BodyPart& Part = Body.parts[size_t(I)];
		Part.cur = Health[I];
		Part.state = decltype(Part.state)(States[I]);
	}
	if (Figure) Figure->ShowWounds(Body);
	return ShowCutParts(Before);
}

void AEIUnit::Die(AEIUnit* Killer, ei::anim::BlowSide From)
{
	if (!bDead) DieInClip(PickActionClip(TEXT("death"), From), Killer);
}

void AEIUnit::DieInClip(const FString& Clip, AEIUnit* Killer)
{
	if (bDead) return;
	HP = 0.0f;
	if (FEIHeroOrderObserver::Requested())
		if (auto AI = Cast<AEIUnitAI>(GetController()); AI && AI->HeroOrderTrace)
			AI->HeroOrderTrace->Death(*AI, Killer);
	if (EIArenaHooks::IsArena(this)) { EnterDeath(false, Clip); EIArenaHooks::Died(this); return; }
	// seen_murder runs before the unit becomes a corpse.
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this); Net && Killer && Killer != this)
	{
		Net->SeenMurder(this, Killer);
	}
	EnterDeath(false, Clip);
	// World.on_death: a party killer gets ack 0x30; an AI killer says its kill line (NPC reaction 0x30) only when the
	// victim is a player's unit (PAR-c936bcf: 553ac0 calls 5aea60 only if the victim has a player; a guard killing a
	// monster or one monster side another stays silent).
	if (Killer && Killer != this && Killer->IsAlive())
	{
		if (Killer->bPlayerUnit)
		{
			UEIAudioSubsystem::Ack(Killer, ei::acks::NPC_KILL);
		}
		else if (bPlayerUnit)
		{
			UEIAudioSubsystem::React(Killer, ei::acks::NPC_KILL);
		}
	}
	// World.on_death: what was not stolen stays in its pockets; every body but a hero's (AUD-53514b3).
	if (!IsPartyHero())
	{
		Loot = Pockets();
	}
	const float ChallengeExperience = ClaimChallengeReward(Killer);
	AwardKill(Killer);
	AwardExperience(ChallengeExperience);
	// A hired mercenary's death: script adeadn<N> = 1 (the record is gone).
	if (MercNumber >= 0)
	{
		if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
		{
			Script->SetVar("adeadn" + std::to_string(MercNumber), 1.0f);
		}
	}
	// Session.hero_died -> check_party_defeat, once the death clip has played (GH-304). The original reports a
	// death from the dead unit's own tick when its death step is over (CUnitServer::RunTick 0x552300: the 0x18d
	// latch and an empty step queue, then OnLeaderDied 0x66f480 and the game-over box), not on the killing blow,
	// so the blow, its number and the fall show first. A unit raised before then reports nothing.
	if (AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
	{
		const float ClipLeft = Figure ? FMath::Max(0.0f, Figure->ClipLength() - Figure->ClipTime()) : 0.0f;
		if (bPlayerUnit)
		{
			// CL-599: when the fall is reported, and from which clip.
			UE_LOG(LogTemp, Display, TEXT("Hero falling: %s, reported in %.2f s (clip %s %.2f/%.2f)"), *GetName(), ClipLeft,
				Figure ? *Figure->CurrentClip() : TEXT("none"), Figure ? Figure->ClipTime() : 0.0f, Figure ? Figure->ClipLength() : 0.0f);
		}
		Mode->HeroFalling(this, ClipLeft);
		if (ClipLeft <= 0.0f)
		{
			Mode->HeroDied(this);
		}
		else
		{
			FTimerHandle Report;
			GetWorldTimerManager().SetTimer(Report, FTimerDelegate::CreateWeakLambda(this, [this]()
			{
				AEIPlayGameMode* Now = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
				if (Now && !IsAlive()) Now->HeroDied(this);
				else if (bPlayerUnit) UE_LOG(LogTemp, Display, TEXT("Hero fall not reported: %s (%s)"), *GetName(), Now ? TEXT("alive again") : TEXT("no mode"));
			}), ClipLeft, false);
		}
	}
}

FString AEIUnit::VoicePrototype() const
{
	return SpawnRecord.Voice.IsEmpty() ? Prototype : SpawnRecord.Voice;
}

void AEIUnit::SaveState(FEISavedUnit& Out) const
{
	Out.Voice = SpawnRecord.Voice;  // AUD-5a0db2b: every capture keeps the chosen voice
    EIUnitView::SetSavedName(Out, DisplayName, ReadNameSource());
	Out.bHasScriptIdentity = ScriptId != 0;
	Out.ScriptIdentity = ScriptId;
	Out.ScriptIdentitySpawnIndex = SpawnIndex;
	Out.bPresent = true;
	Out.bScriptHidden = bScriptHidden;
	const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this);
	Out.bScriptBlocked = bScriptBlocked && !(Audio && Audio->HoldsSpeechBlock(this));
	// AUD-8018328: where the grid has the unit (unit.gd pos, campaign_state.gd saves it), not the actor drawn up to a
	// tick behind it, so two saves within one logic tick agree.
	Out.Location = LogicLocation();
	Out.bHasScriptPlacementZ = true;
	Out.ScriptPlacementZ = ScriptPlacementZ;
	Out.Yaw = GetActorRotation().Yaw;
	Out.HP = bDead ? 0.0f : HP;  // zone "units": 0.0 if dead
	Out.Mana = Mana;
	Out.RegenClock = FMath::Clamp(RegenClock, 0.0f, ei::play::RegenSeconds);  // a held UI-shot clock saves as 0
	Out.bDead = bDead;
	Out.bLooted = bLooted;
	Out.bRunning = bRunning;
	Out.PoolLeft = bDead && GetWorldTimerManager().IsTimerActive(PoolTimer) ? GetWorldTimerManager().GetTimerRemaining(PoolTimer) : -1.0f;
	Out.Gait = Gait();
	Out.bAggressive = bAggressive;
	Out.Side = Side;
	Out.bControlled = bScriptControlled;
	Out.ScriptControlId = bScriptControlled ? ScriptControlId : FGuid();
	Out.TameStage = TameStage;
	Out.bHasPetState = true;
	Out.bPet = bPet;
	Out.PetId = PetId;
	Out.TameSide = TameSide;
	Out.TameOriginalSide = TameOriginalSide;
	Out.PeaceSides = PeaceSides;
	Out.Merc = MercNumber;
	Out.VillageSide = VillageSide;
	Out.PartFractions.Reset();
	Out.PartStates.Reset();
	if (!Body.empty)
	{
		const std::array<ei::play::SavedPart, 6> Saved = ei::play::bodyState(Body);
		for (const ei::play::SavedPart& P : Saved)
		{
			Out.PartFractions.Add(P.fraction);
			Out.PartStates.Add(P.state);
		}
	}
	Out.Loot = Loot;
	Out.bItems = true;
	Out.QuickItems = QuickItems;
	Out.QuestItems = QuestItems;
	// body_state's magic: every effect the unit carries and its shown visual. AUD-c8400f1: with its signed counter as
	// it stands; one at 0 or below is still present until the next countdown (the original decrements, then tests),
	// and a save made before that update kept it out (campaign_state.gd saves the signed rows).
	SaveEffects(Out.Effects);
	Out.bPocketsRolled = bPocketsRolled;
	Out.Pockets = PocketItems;
	Out.Experience = Experience;
	Out.TotalExperience = TotalExperience;
	Out.Skills = Skills;
	Out.ExtraSkills = ExtraSkills;
	Out.CreatureSkills = CreatureSkills;
	Out.StartingSkills = StartingSkills;
	Out.StartingPerks = StartingPerks;
	Out.TrainedPerks = TrainedPerks;
	Out.TrainingRefundCredit = TrainingRefundCredit;
	Out.Grants = {GrantStr, GrantDex, GrantInt};
	Out.CampChoice = CampChoice;
	Out.Build = SpawnRecord.Complexion;
	Out.Spells = Spells;
	Out.bSpells = HasTraining();
	if (!Out.bSpells && SpawnRecord.bImportSpells)
	{
		Out.bImportSpells = true;
		Out.ImportSpells = SpawnRecord.ImportSpells;
	}
	Out.ExperienceDebt = ExperienceDebt;
	Out.LuaPartyVars = LuaPartyVars;
	Out.bLuaServerUnit = bLuaServerUnit;
	Out.bLuaWeapons = bLuaWeapons;
	Out.LuaWeaponOverride = LuaWeaponOverride;
	Out.bLuaArmor = bLuaArmor;
	Out.LuaProtection = LuaProtection;
	Out.PetXp = PetXp;
	Out.MaxHP = Stats.MaxHP;
	const float WithoutScript = MaxHPWithoutScript();
	Out.MaxHPBeforeScript = WithoutScript != Stats.MaxHP ? WithoutScript : 0.f;
	Out.MaxMana = Stats.MaxMana;
	const float OriginalMana = MaxManaWithoutScript();
	Out.MaxManaBeforeScript = OriginalMana != Stats.MaxMana ? OriginalMana : -1.f;
	Out.Armors = Armors;
	Out.Weapons = Weapons;
	Out.ConstantCountdowns.Reset();
	for (const auto& [Key, Ticks] : ConstantCountdowns) Out.ConstantCountdowns.Add(UTF8_TO_TCHAR(Key.c_str()), Ticks);
	Out.WeaponSlots = WeaponCells();
	if (WeaponInstances.Num() == Weapons.Num()) Out.WeaponInstances = WeaponInstances;
	else Out.WeaponInstances.Reset();
	if (ValidWeaponCellInstances(Weapons.Num(), WeaponInstances, WeaponCellInstances)) Out.WeaponCellInstances = WeaponCellInstances;
	else Out.WeaponCellInstances.Reset();
	Out.ArmorWear = ArmorWear;
	Out.WeaponWear = WeaponWear;
	const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
	Out.Hostility = Net ? Net->Mask(this) : TArray<int32>();
	const AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
	Out.LogicIdx = AI ? AI->LogicIdx : 0;
	Out.bAlerted = Net && Net->IsAlerted(this);
	Out.AlarmLeft = Net ? Net->AlarmLeft(this) : 75;
	if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->SaveNpcBehavior(*this, Out);
	}
	if (AI && !bDead)
	{
		AI->SaveSuspicion(Out.Suspicion);
		AI->SaveSupportPost(Out);
		AI->SavePatrol(Out);
		AI->SaveActionState(Out);
		Out.StandState = int32(StandState);
		if (ActionLeft <= 0.0f && Figure && !IdleClip.IsEmpty() && Figure->CurrentClip() == IdleClip)
		{
			Out.StandClip = IdleClip;
			Out.StandClipTime = Figure->ClipTime();
			Out.StandClipRate = Figure->ClipRate() > 0.0f ? Figure->ClipRate() : 1.0f;
		}
		if (ActionLeft > 0.0f)
		{
			Out.PhaseLock = ActionLeft;
			Out.PhaseClip = Figure ? Figure->CurrentClip() : FString();
			Out.PhaseCrossFrom = PendingCrossFrom;
			Out.PhaseKind = (bDirectCombatAction ? 1 : 0) | (bCastClip ? 2 : 0) | (bActionClip ? 4 : 0) | (bCrossClip ? 8 : 0)
				| (bCastClip && !bCastNoticed ? 16 : 0);
			Out.PhaseClipTime = Figure && !Out.PhaseClip.IsEmpty() ? Figure->ClipTime() : -1.0f;
			Out.PhaseClipRate = Figure && !Out.PhaseClip.IsEmpty() ? Figure->ClipRate() : 1.0f;
			// A cast held on its hit frame stands at rate 0 and plays on at 1 after the hold; the hold itself goes with
			// it, so a load neither restarts the clip (a rate of 0 is no resumable rate) nor skips the hold (AUD-b8886c6).
			Out.PhaseCastHoldAt = CastHoldAt >= 0.0f ? CastHoldAt : -1.0f;
			Out.PhaseCastHoldLeft = CastHoldAt >= 0.0f ? FMath::Max(CastHoldLeft, 0.0f) : 0.0f;
			if (CastHoldAt >= 0.0f && Out.PhaseClipRate <= 0.0f) Out.PhaseClipRate = 1.0f;
			Out.PhaseCastPreClip = CastPreLeft >= 0.0f ? CastPreClip : FString();
			Out.PhaseCastPreLeft = CastPreLeft >= 0.0f ? CastPreLeft : -1.0f;
		}
	}
	if (bDead && Figure)
	{
		// AUD-c6a91b7: a body keeps its death clip (Godot's blood_pool_state "clip"); the load holds the same end pose,
		// where its pool lies, instead of a new random death clip. PhaseLock stays 0: no action resumes.
		Out.PhaseClip = Figure->CurrentClip();
	}
}

float AEIUnit::RiseBody(ei::play::Body& Risen, float MaxHealth, float Health)
{
	if (Risen.empty) return FMath::Clamp(Health, 0.0f, MaxHealth);
	if (Risen.maxHp != MaxHealth) ei::play::setBodyMaxHp(Risen, MaxHealth);
	ei::play::riseBody(Risen, Health);
	return ei::play::bodyHp(Risen);
}

void AEIUnit::RestoreActionPhase(float Lock, const FString& Clip, uint8 Kind, int32 CrossFrom, float ClipTime, float ClipRate)
{
	if (Lock <= 0.0f || bDead || !Figure)
	{
		return;
	}
	if (!Clip.IsEmpty())
	{
		// GH-251: the clip goes on from where it was saved (as the original's unit record streams its animation
		// state); an older record without the time restarts it.
		if (FMath::IsFinite(ClipTime) && ClipTime >= 0.0f && FMath::IsFinite(ClipRate) && ClipRate > 0.0f)
		{
			Figure->Resume(Clip, ClipRate, ClipTime);
		}
		else
		{
			Figure->Play(Clip, 1.0f, 0.0f, true);
		}
	}
	StartActionLock(Lock);
	ActionSeen = Lock;
	PendingCrossFrom = CrossFrom >= 0 && CrossFrom <= ei::play::StanceCrawl ? CrossFrom : INDEX_NONE;
	bDirectCombatAction = (Kind & 1) != 0;
	bCastClip = (Kind & 2) != 0;
	bCastNoticed = (Kind & 16) == 0;  // a sense cast stays unnoticed after a load (GitHub #319)
	bActionClip = (Kind & 4) != 0;
	bCrossClip = (Kind & 8) != 0;
}

void AEIUnit::RestoreState(const FEISavedUnit& In)
{
	PendingCrossFrom = INDEX_NONE;
    EIUnitView::RestoreName(*this, In);
	FVector SavedAt = In.Location;
	if (In.bImportGround)
	{
		// A Godot save holds XY and its signed placement offset.
		ScriptPlacementZ = In.ImportPlacement;
		const AEIMapActor* GroundMap = AEIMapActor::Find(GetWorld());
		SavedAt.Z = (GroundMap ? GroundMap->StandableHeightAtEI(float(In.Location.X / 100.0), float(-In.Location.Y / 100.0)) * 100.0 : 0.0)
			+ ScriptPlacementZ * 100.0 + GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0;
	}
	else if (In.bHasScriptPlacementZ)
	{
		ScriptPlacementZ = In.ScriptPlacementZ;
	}
	if (!In.bImportNoPosition)
	{
		SetActorLocationAndRotation(SavedAt, FRotator(0.0f, In.Yaw, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
	}
	if (In.bScriptHidden != bScriptHidden)
	{
		SetScriptHidden(In.bScriptHidden);
	}
	// BlockUnit as saved; a Scenario line still playing here keeps its hold until it ends.
	const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this);
	bScriptBlocked = In.bScriptBlocked || (Audio && Audio->HoldsSpeechBlock(this));
	if (!bPlayerUnit)
	{
		SetSide(In.Side);
	}
	bRunning = In.bRunning;
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		Net->RestoreMask(this, In.Hostility);
		Net->RestoreAlarmState(this, In.LogicIdx, In.bAlerted, In.AlarmLeft);
	}
	Loot = In.Loot;
	bLooted = In.bLooted;
	bPocketsRolled = In.bPocketsRolled;
	PocketItems = In.Pockets;
	if (In.bItems)
	{
		QuickItems = In.QuickItems;
		QuestItems = In.QuestItems;
	}
	// apply_body: the effects first (strength / weakness change the maximum
	// health), then the parts, so the health follows from them.
	TakeEffects(In.Effects);
	if (!Buffs.empty())
	{
		if (UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this))
		{
			SpellSystem->RestoreBuffs(this, !In.bDead);
		}
	}
	const bool bSavedPet = In.IsPet();
	PetXp = bSavedPet ? In.PetXp : FEISavedPetXp();
	// Dismissed companions carry their trained character while living as NPCs.
	const bool bSavedCharacter = !bSavedPet && (bPlayerUnit || In.Skills.Num() == 6);
	// Older converted pets and Godot pets that have never initialized their
	// XP-derived pools start with the prototype or authored MOB maxima.
	CreatureSkills = !bSavedCharacter && In.CreatureSkills.Num() == ei::play::SkillCount ? In.CreatureSkills : TArray<uint8>();
	const bool bRestoreSavedPools = bSavedCharacter || !CreatureSkills.IsEmpty() || (bSavedPet && In.MaxHP > 0.0f);
	ExtraSkills.Reset();
	EIUnitView::CarryCharacterFacts(*this, In, bSavedCharacter, bRestoreSavedPools || PetXp.bPresent, true);
	// Fractions below refer to the effective limits. Keep the unmodified
	// values separately so replay neither adds the bonus twice nor heals.
	if (In.MaxHPBeforeScript > 0.f && FMath::IsFinite(In.MaxHPBeforeScript))
		ScriptBaseHP = In.MaxHPBeforeScript / (BuffHpApplied * CoopHealthMul);
	if (In.MaxManaBeforeScript >= 0.f && FMath::IsFinite(In.MaxManaBeforeScript))
		ScriptBaseMana = In.MaxManaBeforeScript;
	if (bRestoreSavedPools || ScriptBaseHP.IsSet() || ScriptBaseMana.IsSet())
	{
		if (In.MaxHP > 0.0f)
		{
			Stats.MaxHP = In.MaxHP;
			ei::play::setBodyMaxHp(Body, In.MaxHP);
		}
		if (bRestoreSavedPools || ScriptBaseMana.IsSet()) Stats.MaxMana = In.MaxMana;
	}
	if (bSavedCharacter)
	{
		if (In.Grants.Num() == 3) SpawnRecord.Complexion = In.Build;  // GiveStrength / GiveDexterity's build
		Armors = In.Armors;
		Weapons = In.Weapons;
		// GH-313: an older save kept a unique item's raw '[spell {..}]' id; it is an enchanted item's now.
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		if (Data)
			for (TArray<FString>* Kit : {&Armors, &Weapons})
				for (FString& Id : *Kit) Id = Data->CanonicalItem(Id);
		ConstantCountdowns.clear();
		for (const TPair<FString, int32>& C : In.ConstantCountdowns)
		{
			// PAR-f2a069f: a countdown keyed "<item>#<copy>" follows its item to the canonical id (ei::shops::constantSpells
			// keys by the unworn id); before, the old key matched nothing and the constant spell fired again at once.
			std::string Key = TCHAR_TO_UTF8(*C.Key);
			const size_t Hash = Key.rfind('#');
			if (Data && Hash != std::string::npos && Key.find('[') < Hash)
				Key = ei::shops::unworn(TCHAR_TO_UTF8(*Data->CanonicalItem(UTF8_TO_TCHAR(Key.substr(0, Hash).c_str())))) + Key.substr(Hash);
			ConstantCountdowns[Key] = C.Value;
		}
		RestoreWeaponCellInstances(In);
		ArmorWear = In.ArmorWear;
		WeaponWear = In.WeaponWear;
		ArmorWear.SetNum(Armors.Num());
		WeaponWear.SetNum(Weapons.Num());
		RefreshEquipment();
	}
	if (In.bLuaArmor)
	{
		bLuaArmor = true;
		LuaProtection = In.LuaProtection;
		if (LuaProtection.Num() == 7 && ScriptId < 1000000000) Stats.Armour = LuaProtection;
		if (!bSavedCharacter)
		{
			SpawnRecord.bHasArmors = true;
			SpawnRecord.Armors = Armors = In.Armors;
			ArmorWear = In.ArmorWear;
			ArmorWear.SetNum(Armors.Num());
			RefreshLoad();
			RebuildFigure(true);
		}
	}
	if (In.bLuaWeapons)
	{
		bLuaWeapons = true;
		LuaWeaponOverride = In.LuaWeaponOverride;
		if (!bSavedCharacter)
		{
			Weapons = In.Weapons;
			WeaponWear = In.WeaponWear;
			WeaponWear.SetNum(Weapons.Num());
			RestoreWeaponCellInstances(In);
		}
		if (!bSavedCharacter || !LuaWeaponOverride.IsEmpty()) RefreshScriptWeapon();
	}
	// Map units can acquire a personal spell list after they were spawned.
	if (!HasTraining() && In.bImportSpells)
	{
		SpawnRecord.bImportSpells = true;
		SpawnRecord.ImportSpells = Stats.ProtoSpells = In.ImportSpells;
		Stats.bHasSpells = !Stats.ProtoSpells.IsEmpty();
		if (auto* AI = Cast<AEIUnitAI>(GetController())) AI->ResetAiOptions();
		RefreshLoad();
	}
	if (In.bImportPools && (bSavedCharacter || PetXp.bPresent))
	{
		// Combat.hero_stats / XpRules._refresh_pools: set the maxima before the saved wounds and mana.
		Stats.MaxHP = HealthLimit(ExperiencePool(false));  // PAR-440befb
		ei::play::setBodyMaxHp(Body, Stats.MaxHP);
		SetManaLimit(ExperiencePool(true));
	}
	Mana = FMath::Clamp(In.Mana, 0.0f, Stats.MaxMana);
	if (FMath::IsFinite(In.RegenClock) && In.RegenClock >= 0.0f)
	{
		RegenClock = FMath::Min(In.RegenClock, ei::play::RegenSeconds);  // the next pulse when it was due (AUD-b4bcf38)
	}
	std::array<ei::play::SavedPart, 6> Parts{};
	if (In.PartStates.Num() == 6 && In.PartFractions.Num() == 6)
	{
		for (int32 I = 0; I < 6; ++I)
		{
			Parts[I] = {In.PartFractions[I], In.PartStates[I]};
		}
	}
	if (In.PartStates.Num() == 6 && In.PartFractions.Num() == 6 && ei::play::applyBodyState(Body, Parts))
	{
		HP = ei::play::bodyHp(Body);
		Figure->SetSevered(ei::play::severedMask(Body), false);
	}
	else
	{
		HP = FMath::Min(In.HP, Stats.MaxHP);
		// A save with the total only (or incomplete part arrays): the body takes the missing health as damage, as
		// unit.gd _set_hp does, so the next update's body total does not heal the unit to full (Port audit AUD-7df2360).
		if (!Body.empty)
		{
			const float Whole = ei::play::bodyHp(Body);
			if (HP < Whole) ei::play::bodyDamage(Body, Whole - HP);
			HP = ei::play::bodyHp(Body);
		}
	}
	bAggressive = In.bAggressive;
	if (!In.bDead) RestoreGait(In, false);
	else bGaitRun = false;
	if (!In.bDead && Figure)
	{
		// restore_gait snaps the figure to its posture before apply_ai_state brings the combat flag back,
		// so a unit back in a fight crosses to its combat stance when it next can. GitHub #320: a record that kept
		// the standing state stands in it again (a unit saved in its combat stance does not cross into it twice).
		StandState = In.StandState >= 0 ? uint32(In.StandState) : ei::anim::standingState(false, false, bHasNeutral);
		StandWeaponBit = int32(ei::gear::weaponBit(TCHAR_TO_UTF8(*Figure->WeaponType())));
		bStandSnap = false;
		RefreshStandingClips();
		// GitHub #320: the idle shown at the save goes on from its frame, also while the game stays paused; before, a
		// paused load showed the combat stance and the game then started a new idle.
		if (!In.StandClip.IsEmpty() && In.StandClipTime >= 0.0f && VillageIdleClip.IsEmpty() && Figure->HasClip(In.StandClip))
		{
			IdleClip = In.StandClip;
			Figure->Resume(In.StandClip, In.StandClipRate, In.StandClipTime);
			IdleCycleFrame = Figure->ClipFrame();
			++StandClipsResumed;
		}
	}
	TameStage = In.TameStage;
	TameSide = In.TameSide;
	TameOriginalSide = In.TameOriginalSide;
	PeaceSides = In.PeaceSides;
	if (In.PetId.IsValid() || !bPet) PetId = In.PetId;
	ScriptControlId = In.bControlled ? In.ScriptControlId : FGuid();
	if (!In.bDead && In.IsPet())
	{
		BecomePet();  // CampaignState.is_pet: the tamer's player commands it again
	}
	RefreshSpeeds();
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()); AI && !In.bDead)
	{
		AI->RestoreSuspicion(In.Suspicion);
		AI->RestoreSupportPost(In);
		AI->RestorePatrol(In);
		AI->RestoreCalm(In);
	}
	if (In.bDead)
	{
		HP = 0.0f;
		// AUD-c6a91b7: the saved death clip's end pose, not a new pick (an older save has none).
		EnterDeath(true, Figure && !In.PhaseClip.IsEmpty() && Figure->HasClip(In.PhaseClip) ? In.PhaseClip : PickActionClip(TEXT("death")));
		// restore_blood_pool: a pool still to come follows (the body lies in its end pose).
		if (In.PoolLeft >= 0.0f && FMath::IsFinite(In.PoolLeft))
		{
			GetWorldTimerManager().SetTimer(PoolTimer, this, &AEIUnit::LayPool, FMath::Clamp(In.PoolLeft, 0.05f, 60.0f), false);
		}
	}
}

bool AEIUnit::GodRun() const
{
	return AEIPlayGameMode::GodModeFor(*this);  // free_running: native 548520 skips the stamina gate
}

bool AEIUnit::FreeRun() const
{
	if (!bPlayerUnit)
	{
		return false;
	}
	const bool bOption = EIOptions::Get("free_run") != 0;
	const UEIMusicSubsystem* Music = bOption ? UEIMusicSubsystem::Get(this) : nullptr;
	const AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
	const bool bCombat = !AI || !Music || Music->PlayerInCombat(*this) || AI->HostileAct() || AI->RecoveringFromAttack();
	return ei::options::freeRunning(GodRun(), IsPartyHero(), bOption, bCombat);
}

void AEIUnit::LayPool()
{
	if (AEIGroundMarks* Marks = AEIGroundMarks::Find(this))
	{
		Marks->Pool(this);
	}
}

void AEIUnit::EnterDeath(bool bHoldEnd, const FString& Clip)
{
	bDead = true;
	PendingCrossFrom = INDEX_NONE;
	// AUD-6e3f4fe: a cast cut short by death drops its hold on the hit frame, which would stop the death clip (and the
	// get-up clip after a revival) at that time.
	CastHoldAt = -1.0f;
	CastHoldLeft = 0.0f;
	CastPreLeft = -1.0f;  // nor does a flier's late cast clip start over it
	SetSelected(false);
	// MapObject::ClearEffects at death (decompile 0x553ac0 -> 0x50f5b0; rebuild combat_actions.cpp:277): every effect
	// ends with the death and the build and maximum follow, as at a rise. PAR-3dbcd8e: they ticked on the corpse
	// until they ran out (an invisible corpse stayed faded, a Strength corpse kept its larger maximum and figure) and
	// were saved with it. Their sounds and bursts already stop with the carrier (EffectPresentationTick).
	Buffs.clear();
	BuffShown.Reset();
	BuffQuiet.Reset();
	RefreshBuffs();
	if (Figure)
	{
		Figure->HoldTime(false);  // SetStunned(0): the death clip plays
	}
	PlayPickedAction(Clip, TEXT("death"));
	if (bHoldEnd)
	{
		Figure->HoldEnd();
	}
	StartActionLock(1e9f);  // the death clip holds its last key
	if (!bHoldEnd)
	{
		// GroundMarks.pool: the pool spreads once the death clip has ended.
		GetWorldTimerManager().SetTimer(PoolTimer, this, &AEIUnit::LayPool, FMath::Max(0.05f, Figure->ClipLength() - Figure->ClipTime()), false);
	}
	GetCharacterMovement()->StopMovementImmediately();
	GetCharacterMovement()->DisableMovement();
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
	{
		AI->OnDied();
	}
	if (UAIPerceptionSystem* Perception = UAIPerceptionSystem::GetCurrent(GetWorld()))
	{
		Perception->UnregisterSource(*this);
	}
}

void AEIUnit::SetSide(int32 InSide)
{
	Side = InSide;
	if (AAIController* AI = Cast<AAIController>(GetController()))
	{
		AI->SetGenericTeamId(GetGenericTeamId());
	}
}

FGenericTeamId AEIUnit::GetGenericTeamId() const
{
	return Side >= 0 && Side < 32 ? FGenericTeamId(uint8(Side)) : FGenericTeamId::NoTeam;
}

int32 AEIUnit::RelationToSide(int32 OtherSide) const
{
	return AEIMapActor::ReadRelation(AEIMapActor::Find(this), Side, OtherSide);
}

ETeamAttitude::Type AEIUnit::GetTeamAttitudeTowards(const AActor& Other) const
{
	const FGenericTeamId OtherTeam = FGenericTeamId::GetTeamIdentifier(&Other);
	if (GetWorld() != Other.GetWorld() || GetGenericTeamId() == FGenericTeamId::NoTeam || OtherTeam == FGenericTeamId::NoTeam)
		return ETeamAttitude::Neutral;
	return AttitudeToSide(OtherTeam.GetId());
}

ETeamAttitude::Type AEIUnit::AttitudeToSide(int32 OtherSide) const
{
	// A unit's allowed-side mask suppresses both its personal enemies and its faction's enemies.
	if (PeaceSides.Contains(OtherSide)) return ETeamAttitude::Neutral;
	const auto* Hostility = UEIHostilitySubsystem::Get(this);
	if (Hostility && Hostility->Hates(this, OtherSide)) return ETeamAttitude::Hostile;
	const int32 Value = RelationToSide(OtherSide);
	return Value == 2 ? ETeamAttitude::Hostile : Value == 0 ? ETeamAttitude::Friendly : ETeamAttitude::Neutral;
}

float AEIUnit::UseRadius() const
{
	return float(double(Figure ? Figure->FigureRadius : 0.5f) + 0.05000000074505806);
}

float AEIUnit::BodyRadius() const
{
	// Player-controlled units keep 0.2 m more room (body_radius), at most 2 m. The
	// base is the figure's own radius; the capsule is a fixed size for traces.
	if (Figure && Figure->FigureRadius > 0.0f && !EIArenaHooks::IsArena(this))
	{
		const bool bHigh = MoveClass() == 0 && Stats.Altitude > 1.5f;
		return ei::nav::bodyRadius(Figure->FigureRadius, bPlayerUnit, bHigh) * 100.0f;
	}
	return FMath::Min(200.0f, GetCapsuleComponent()->GetScaledCapsuleRadius() + (bPlayerUnit ? 20.0f : 0.0f));
}

void AEIUnit::SetSelected(bool bSelected)
{
	// The selection's marks: the white figure always (GH-273), and with option
	// select_type 1 the green triangle too (AEIOrderMarks::PresentSelection).
	bIsSelected = bSelected;
}

void AEIUnit::MoveTo(const FVector& Goal, bool bRun, TSharedPtr<const FEIGroupMove> Group)
{
	if (bRun && Stance != ei::play::StanceStand)
	{
		SetStance(ei::play::StanceStand);
	}
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
	{
		if (AI->HeroOrderTrace) AI->HeroOrderTrace->MoveCall(*AI, Goal, bRun);
		AI->OrderMove(Goal, bRun, MoveTemp(Group));
	}
}

int32 AEIUnit::FindQuick(const FString& Item, int32 Slot) const
{
    return EIEquipmentView::FindQuick(QuickItems,Item,Slot);
}

void AEIUnit::FillBelt()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	std::vector<std::string> Quick;
	for (const FString& Q : QuickItems)
	{
		Quick.push_back(TCHAR_TO_UTF8(*Q));
	}
	const std::vector<std::string> Full = ei::shops::fillBelt(*Data->Game().db, Quick);
	for (int32 I = 0; I < QuickItems.Num() && size_t(I) < Full.size(); ++I)
	{
		QuickItems[I] = UTF8_TO_TCHAR(Full[size_t(I)].c_str());
	}
}

bool AEIUnit::ConsumeQuick(const FString& Item, int32 Slot)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const int32 I = FindQuick(Item, Slot);
	if (I < 0 || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		return false;
	}
	const ei::Database& Db = *Data->Game().db;
	const std::string Id = TCHAR_TO_UTF8(*QuickItems[I]);
	if (ei::shops::isWand(Db, Id))
	{
		// use_charge: the spell's stamina from the charge, the wand stays.
		const std::string Spell = ei::shops::spellOf(Id);
		const float Cost = Spell.empty() ? 0.0f : float(ei::spells::parse(Db, Spell).mana);
		const float Charge = ei::shops::charge(Db, Id);
		if (Charge < Cost)
		{
			return false;
		}
		QuickItems[I] = UTF8_TO_TCHAR(ei::shops::withCharge(Db, Id, Charge - Cost).c_str());
	}
	else
	{
		QuickItems.RemoveAt(I);
		RefreshLoad();
	}
	++QuickUses;
	return true;
}

bool AEIUnit::UseQuick(const FString& Item, AEIUnit* Target, int32 Slot, const FVector* At)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const int32 I = FindQuick(Item, Slot);
	if (I < 0 || !IsAlive() || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		return false;
	}
	const FString Spell = UTF8_TO_TCHAR(ei::shops::beltSpell(*Data->Game().db, TCHAR_TO_UTF8(*QuickItems[I])).c_str());
	const bool bWand = ei::shops::isWand(*Data->Game().db, TCHAR_TO_UTF8(*QuickItems[I]));
	if (Spell.IsEmpty() || !ConsumeQuick(QuickItems[I], I))
	{
		return false;
	}
	LastQuickSpell = Spell;
	if (UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this))
	{
		AEIUnit* T = Target ? Target : this;
		SpellSystem->CastUnit(this, Spell, T, At ? *At : T->GetActorLocation());
		// GitHub #255: a wand's cast ends in 54ee10 with the cast's noise. A potion never reaches it: 554f50 / 554d00 cast
		// it and use it up at once, silently (PAR-391c819).
		if (bWand) SpellSystem->CastNoise(this, Spell);
	}
	return true;
}

void AEIUnit::RechargeQuick()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	EnsureWeaponCellInstances();
	bool bWeapons = false;
	for (TArray<FString>* List : {&QuickItems, &Armors, &Weapons})
	{
		for (FString& Q : *List)
		{
			if (Q.Contains(TEXT("~")))
			{
				Q = UTF8_TO_TCHAR(ei::shops::recharge(*Data->Game().db, TCHAR_TO_UTF8(*Q)).c_str());
				bWeapons |= List == &Weapons;
			}
		}
	}
	if (bWeapons)
	{
		WeaponSlots = WeaponCells();
	}
}

FGuid AEIUnit::RememberHeldWeapon()
{
	if (!bPlayerUnit || Weapons.IsEmpty()) return {};
	EnsureWeaponCellInstances();
	return WeaponInstances.IsValidIndex(0) ? WeaponInstances[0] : FGuid();
}

void AEIUnit::WeaponSpell(AEIUnit* Target)
{
	WeaponSpellAt(Target, 0);
}

void AEIUnit::WeaponSpellFromShot(AEIUnit* Target, const FGuid& Instance)
{
	if (!Instance.IsValid() || WeaponInstances.Num() != Weapons.Num()) return;
	const int32 Index = WeaponInstances.IndexOfByKey(Instance);
	if (Index != INDEX_NONE && WeaponInstances.FindLast(Instance) == Index) WeaponSpellAt(Target, Index);
}

bool AEIUnit::UsesItemSpells() const
{
	// Every campaign unit's enchanted items work (ACC-4c60a5c); the arena's boards keep their party-only rule.
	return bPlayerUnit || !EIArenaHooks::IsArena(this);
}

void AEIUnit::WeaponSpellAt(AEIUnit* Target, int32 Index)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this);
	// TriggerWeaponSpell runs for any unit holding the weapon (rebuild combat/combat_actions.cpp:127-137;
	// ACC-4c60a5c), not only for party units.
	if (!UsesItemSpells() || !Weapons.IsValidIndex(Index) || !Target || !SpellSystem || !Data || !Data->IsOpen() || !Data->Game().db
		|| UEIBriefingSubsystem::IsVillage(this))
	{
		return;
	}
	const ei::Database& Db = *Data->Game().db;
	std::string Id = TCHAR_TO_UTF8(*Weapons[Index]);
	const std::string Spell = ei::shops::chargedSpell(Db, Id);
	if (Spell.empty() || !ei::shops::spendCharge(Db, Id, float(ei::spells::parse(Db, Spell).mana)))
	{
		return;
	}
	EnsureWeaponCellInstances();
	Weapons[Index] = UTF8_TO_TCHAR(Id.c_str());
	WeaponSlots = WeaponCells();
	++WeaponSpellCasts;
	// A target the blow killed still gets the cast (the direct path has no life test).
	SpellSystem->CastUnit(this, UTF8_TO_TCHAR(Spell.c_str()), Target, Target->GetActorLocation());
}

// Gear lists ConstantSpells built for ei::shops::constantSpells, counted for
// CursedLands.Campaign.Spells.PlainGearSkipsConstantSpells (AUD-2f8aba7).
static int32 GEIConstantGearWalks = 0;
int32 EIUnitConstantGearWalks() { return GEIConstantGearWalks; }

void AEIUnit::ConstantSpells()
{
	// Every hero runs this each 55 ms tick. Gear without an enchantment ('|') and no countdown left from one has
	// nothing to cast or count down, and the walk would leave the countdowns empty as they are (AUD-2f8aba7).
	const auto Enchanted = [](const FString& I) { return I.Contains(TEXT("|")); };
	if (ConstantCountdowns.empty() && !Armors.ContainsByPredicate(Enchanted) && (Weapons.IsEmpty() || !Enchanted(Weapons[0]))
		&& !QuickItems.ContainsByPredicate(Enchanted))
	{
		return;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this);
	// cast_unit rejects village casts: no charge spent and no countdown there. TickItemSpells runs for any unit
	// (rebuild combat/combat_update.cpp:459; ACC-4c60a5c).
	if (!UsesItemSpells() || !IsAlive() || !SpellSystem || !Data || !Data->IsOpen() || !Data->Game().db
		|| UEIBriefingSubsystem::IsVillage(this))
	{
		return;
	}
	++GEIConstantGearWalks;
	std::vector<std::string> Gear;
	for (const FString& A : Armors)
	{
		Gear.push_back(TCHAR_TO_UTF8(*A));
	}
	const int32 HandAt = int32(Gear.size());
	if (!Weapons.IsEmpty())
	{
		Gear.push_back(TCHAR_TO_UTF8(*Weapons[0]));
	}
	// The belt counts as well (PAR-6aabdf2): CUnit::CollectItems 0x5316f0 lists the weapons, the armour, the 4 quick
	// items, the spell slots and the carried items for RefreshItemSpells 0x5528f0, so a wand or other belt item with
	// a constant ("ic") spell casts it on its countdown while it has charge, as armour does.
	const int32 BeltAt = int32(Gear.size());
	for (const FString& Q : QuickItems)
	{
		Gear.push_back(TCHAR_TO_UTF8(*Q));
	}
	ei::shops::constantSpells(*Data->Game().db, Gear, ConstantCountdowns, [this] { return int32(HP) != int32(Stats.MaxHP); },  // whole points, as shown (AUD-497e4c3)
		[&](int I, const std::string& Spell)
		{
			// The charge is paid before the cast, as Session.spend_charge.
			if (I < HandAt)
			{
				Armors[I] = UTF8_TO_TCHAR(Gear[I].c_str());
			}
			else if (I < BeltAt)
			{
				EnsureWeaponCellInstances();
				Weapons[0] = UTF8_TO_TCHAR(Gear[I].c_str());
				WeaponSlots = WeaponCells();
			}
			else if (QuickItems.IsValidIndex(I - BeltAt))
			{
				QuickItems[I - BeltAt] = UTF8_TO_TCHAR(Gear[I].c_str());
			}
			++ConstantSpellCasts;
			TGuardValue<bool> Auto(SpellSystem->bAutoHeal, true);
			SpellSystem->CastUnit(this, UTF8_TO_TCHAR(Spell.c_str()), this, GetActorLocation());
		});
}

void AEIUnit::ArmorSpells(bool bStruck)
{
	if (Invulnerable()) return;  // AUD-017aa7f: 553f40 runs no struck routine on an invulnerable victim
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this);
	// TriggerItemSpells runs for any wearer (rebuild combat/combat_actions.cpp:139-152; ACC-4c60a5c).
	if (!UsesItemSpells() || Armors.IsEmpty() || !SpellSystem || !Data || !Data->IsOpen() || !Data->Game().db
		|| UEIBriefingSubsystem::IsVillage(this))
	{
		return;
	}
	const ei::Database& Db = *Data->Game().db;
	for (int32 I = 0; I < Armors.Num(); ++I)
	{
		const std::string Spell = ei::shops::chargedSpell(Db, TCHAR_TO_UTF8(*Armors[I]));
		if (Spell.empty() || ei::shops::firesWhenStruck(Db, Spell) != bStruck)
		{
			continue;
		}
		std::string Id = TCHAR_TO_UTF8(*Armors[I]);
		if (!ei::shops::spendCharge(Db, Id, float(ei::spells::parse(Db, Spell).mana)))
		{
			continue;
		}
		Armors[I] = UTF8_TO_TCHAR(Id.c_str());
		++ArmorSpellCasts;
		// The same spell object and start sound as a manual cast, at the wearer.
		SpellSystem->CastUnit(this, UTF8_TO_TCHAR(Spell.c_str()), this, GetActorLocation());
	}
}

void AEIUnit::SpendRunStamina(float DeltaSeconds)
{
	// _tick: a running hero spends max MP / 150 per logic tick, before the tick's step: the step that
	// empties it is walked. It reads action == "run" as the last tick left it: the first step costs
	// nothing, the stop's does.
	if (bRanLastTick && FreeRun())
	{
		FreeRunSaved += ei::play::runStaminaDrain(Stats.MaxMana, DeltaSeconds);  // the remake's free_run: no drain
	}
	else if (bRanLastTick)
	{
		// 547890: the subtraction as stored; a small positive remainder runs on and only a negative crossing says
		// "out of stamina" (AUD-01a3052: a remainder up to 0.001 was snapped to 0 with the acknowledgement).
		const float Before = Mana;
		const ei::play::RunStaminaStep Step = ei::play::runStaminaStep(FMath::Max(Mana, 0.0f), Stats.MaxMana, DeltaSeconds);
		Mana = Step.mana;
		StaminaSpent += FMath::Max(Before - Mana, 0.0f);
		if (Step.exhausted)
		{
			++OutOfStamina;  // it walks on
			UEIAudioSubsystem::Ack(this, ei::acks::OUT_OF_STAMINA);
		}
		if (Step.walk)
		{
			UpdateLocomotionSpeed(false);  // an empty pool at entry ends the run without a word
		}
	}
}

void AEIUnit::Regenerate(float DeltaSeconds)
{
	// _ic_spells, then _recharge_items, after each world tick (the bag: AEIPlayGameState). The original's
	// TickItemSpells and Item::RunTick run for every unit's items, NPCs' too (ACC-4c60a5c).
	// An NPC enters only while an item carries a spell ("item|spell"); its charges do nothing otherwise.
	if (bDead)
	{
		// session.gd _recharge_items: a party hero's gear recharges dead or alive ("neither the owner's health ...
		// stops it"; the original's world item list holds the item itself), while _ic_spells skips the dead: no
		// periodic enchantment fires from a corpse (AUD-39f892e: the dead unit's tick returned before both).
		if (bPlayerUnit)
		{
			for (ChargeClock += DeltaSeconds; ChargeClock >= 0.055f; ChargeClock -= 0.055f)
			{
				RechargeQuick();
			}
		}
		return;
	}
	const auto Enchanted = [](const TArray<FString>& Items) { return Items.ContainsByPredicate([](const FString& I) { return I.Contains(TEXT("|")); }); };
	if (bPlayerUnit || (UsesItemSpells() && (Enchanted(Armors) || Enchanted(Weapons))))
	{
		for (ChargeClock += DeltaSeconds; ChargeClock >= 0.055f; ChargeClock -= 0.055f)
		{
			ConstantSpells();
			RechargeQuick();
		}
	}
	const float Speed = GetVelocity().Size2D();
	const AEIUnitAI* MovementAI = Cast<AEIUnitAI>(GetController());
    const bool bRunningNow = IsPartyHero() && Stats.MaxMana > 0.0f && bRunning && Stance == ei::play::StanceStand
        && ei::directpose::runningMotion(CanRun(), Speed);  // the motor's gait (UpdateLocomotionSpeed)
	if (!MovementAI)
	{
		RegenPulse(DeltaSeconds);  // the controller runs both, recovery first, for a unit it drives
		SpendRunStamina(DeltaSeconds);
	}
	bRanLastTick = bRunningNow;
}

void AEIUnit::RegenPulse(float DeltaSeconds)
{
	if (bDead) return;  // unit.gd _regenerate: if dead: return
	RegenClock += DeltaSeconds;
	while (RegenClock >= ei::play::RegenSeconds)
	{
		RegenClock -= ei::play::RegenSeconds;
		// Stamina recovers while the unit has no order: game.exe's unit tick (0x552300) passes 0x523740 "busy" = the
		// order kind != 0, so a clip with no order (a hit reaction, 0x553ac0) does not stop it (ACC-24b89a2; Godot's
		// _stamina_idle also asked for no clip and standing still). Held steering is not idle (unit.gd is_idle checks
		// direct_steering: a stick held into a wall moves nothing; Port audit AUD-9411666).
		const AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
		const bool bIdle = (!AI || AI->IsIdle() || AI->WaitingForCastStamina()) && !IsDirectSteering();
		// The regeneration effect multiplies the health regained.
		// The remake's stamina_regen: a party unit's stamina at the health rate while busy.
		const bool bContinuous = IsPartyHero() && EIOptions::Get("stamina_regen") != 0;
		ContinuousRegenSteps += bContinuous && !bIdle ? 1 : 0;
		const ei::play::Regen R = ei::play::regenStep(Stats.MaxHP, Stats.MaxMana, Stats.HealthRegen + ScriptHpRegen,
			Stats.ManaRegen + ScriptManaRegen, bIdle, bContinuous,
			ScriptStatOps ? ScriptRegenMul : ei::spells::buffRegenMul(Buffs),
			Stats.RegenHpPercent, Stats.RegenManaPercent);
		// unit.gd _regenerate: heal(health), the one healing path, so an Arena fighter's Venom (EIArenaHooks::Heal)
		// cuts its regeneration too (AUD-de215e4: the pulse wrote HP or healed the body past it). Heal also refreshes
		// healed legs' speeds.
		const float Before = HP;
		if ((Body.empty && R.health >= 0.f) || HP < Stats.MaxHP)
		{
			Heal(R.health);
		}
		RegenHealth += HP - Before;
		const float ManaBefore = Mana;
		// UnitVitals skips a full pool, even for a negative scripted share.
		if (Mana < Stats.MaxMana || ScriptManaRegen >= 0.f)
			Mana = FMath::Min(Stats.MaxMana, Mana + R.stamina);
		RegenStamina += Mana - ManaBefore;
		++RegenSteps;
		// combat_update.cpp:98-101: a tick that regenerated recomputes the pools (CL-650).
		if (HP != Before || Mana != ManaBefore) ResizeKeyedPools();
	}
}

bool AEIUnit::ApplyDirectSteering(AEIUnitAI& AI, const AEIPlayerController* Navigator, const FVector& Direction,
	bool bRun, TOptional<float> Heading, float DeltaTime)
{
	auto* Movement = GetCharacterMovement();
	const bool bStarting = !IsDirectSteering();
	if (bStarting)
	{
		if (!AI.DirectCombatTurning()) AI.ScriptStop();
		DirectSavedOrientation = Movement->bOrientRotationToMovement != 0;
		Movement->bOrientRotationToMovement = false;
	}
	bRunning = OrderRuns(bRun);
	if (Heading.IsSet()) AI.FaceDirectHeading(Heading.GetValue());
	DirectSteer = Navigator ? Navigator->VillageSteering(*this, Direction, DeltaTime) : FVector2D(Direction.X, Direction.Y);
	return bStarting;
}

void AEIUnit::StopDirectSteering()
{
	DirectSteer = FVector2D::ZeroVector;
	DirectSteerUntil = -1.0;
	if (!IsDirectSteering()) return;
	auto* Movement = GetCharacterMovement();
	Movement->bOrientRotationToMovement = DirectSavedOrientation.GetValue();
	DirectSavedOrientation.Reset();
	if (const auto* AI = Cast<AEIUnitAI>(GetController()); AI && AI->IsIdle())
		Movement->StopMovementImmediately();
}

float AEIUnit::DirectSteeringScale() const
{
    return ei::directpose::steeringFactor(!bDead && !bScriptBlocked, InAction() && !bMovingHit, bDirectCombatAction);
}

void AEIUnit::UpdateLocomotionSpeed(bool bDirect)
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	if (!Map.IsValid())
	{
		if (AEIMapActor* ArenaMap = EIArenaHooks::MapFor(this)) Map = ArenaMap;
		else { TActorIterator<AEIMapActor> It(GetWorld()); Map = It ? *It : nullptr; }
	}
	// Water slows the step (nav_grid.gd: speed 880 / 1024 shallow, 800 wading)
	// against the unit's class height; fliers (class 0) ignore it. On the grid the cell's own speed (its value's
	// table speed, Grid::stepFactor) already carries the water, as unit.gd speed() has none: the gait alone here
	// (AUD-3963a30: a direct step in shallow water was slowed twice, 880/1024 x the cell's factor).
	const int32 Class = MoveClass();
	const bool bGridSteps = EINavQuery::UsesGrid(this);
	const int32 Water = !bGridSteps && Map.IsValid() && Class != 0 ? Map->FeetWaterCellAt(FeetLocation(), ei::play::classWaterHeight(Class)) : 0;
	const float WaterFactor = Water == 0 ? 1.0f : (Water == 1 ? 880.0f : 800.0f) / 1024.0f;
	const float Speed = GetVelocity().Size2D();
	// _walk_action: a party unit walking with a run it cannot do says why and walks.
	if (bRunning && bPlayerUnit && Stance == ei::play::StanceStand && Speed > 10.0f)
	{
		const int32 Said = ei::acks::runRefusalAck(RunRefusal());
		if (Said >= 0)
		{
			bRunning = bGaitRun = false;  // the running gate drops the requested gait to the walk
			++RunRefusedAcks;
			UEIAudioSubsystem::Ack(this, Said);
		}
	}
	Move->MaxWalkSpeed = (bRunning && CanRun() ? RunSpeed : WalkSpeed) * WaterFactor * (bDirect ? DirectSteeringScale() : 1.0f);
}

void AEIUnit::EaseFigureYaw(float DeltaSeconds, bool bSnap)
{
	if (!Figure) return;
	const float Heading = float(GetActorRotation().Yaw);
	const FVector At = GetActorLocation();
	// A placement (a jump of over 2 m in a frame) or the first frame snaps, as the original's placement does.
	if (bSnap || !bFigureYawSet || FVector::DistSquared2D(At, FigureYawFrom) > FMath::Square(200.0))
	{
		FigureYaw = Heading;
	}
	else
	{
		FigureYaw = ei::play::figureYawStep(FigureYaw, Heading, DeltaSeconds);
	}
	bFigureYawSet = true;
	FigureYawFrom = At;
	// The authored pose faces UE +Y: the -90 basis change, plus what the figure has still to turn.
	Figure->SetRelativeRotation(FRotator(0.0f, -90.0f + FMath::FindDeltaAngleDegrees(Heading, FigureYaw), 0.0f));
}

void AEIUnit::UpdateDirectFigure(bool bDirect)
{
    if (!Figure) return;
    const bool Eligible = bDirect && !bDead && Stance == ei::play::StanceStand && (!InAction() || bDirectCombatAction);
    if (!Eligible) { Figure->SetDirectMotion(false,false,false,0,0,0);return; }
    const float Speed = GetVelocity().Size2D();
    const bool Running = bRunning && CanRun();
    const uint32 Weapon = uint32(ei::gear::weaponBit(TCHAR_TO_UTF8(*Figure->WeaponType())));
    const uint32 Code = ei::anim::adbCode(Running ? "run" : "walk", bHasNeutral ? ei::anim::ST_NEUTRAL : ei::anim::ST_ATTACK,
        Weapon, uint32(ei::play::limpModifier(LegFactor(), bHasNeutral)) * ei::anim::MOD_1);
    const float Angle = FMath::DegreesToRadians(FMath::FindDeltaAngleDegrees(GetActorRotation().Yaw, GetVelocity().Rotation().Yaw)) * -1.0f;
    Figure->SetDirectMotion(Eligible, Speed > .1f, Running, Angle, Speed / 100.0f, Code);
}

double AEIUnit::GridMoveBase(bool bForTurn) const
{
	ei::play::UnitStats S;
	S.raceRun = Stats.RaceRun;
	S.raceWalk = Stats.RaceWalk;
	S.stanceSpeeds = Stats.bStanceSpeeds;
	S.raceSneak = Stats.RaceSneak;
	S.raceCrawl = Stats.RaceCrawl;
	const bool bRun = bForTurn || (bRunning && CanRun());
	return ei::nav::moveBase(ei::play::stanceRaceSpeed(S, Stance, bRun), MovementFactor(), 1.0);
}

void AEIUnit::ForgetClipForCheck()
{
	PendingCrossFrom = INDEX_NONE;
	StartActionLock(0.0f);
	bCrossHeld = false;
	StandWhileFrozen();
	ActionSeen = 0.0f;
	bStandSnap = true;  // the state's idle at once: the clip held the standing state back
	UpdateStanding(0.0f);
}

bool AEIUnit::AbortCast()
{
	if (!bCastClip || ActionLeft <= 0.0f || bDead) return false;
	if (UEISpellSubsystem* Casts = UEISpellSubsystem::Get(this)) Casts->DropPending(this);
	StartActionLock(0.0f);
	ActionSeen = 0.0f;
	bCastClip = false;
	CastHoldAt = -1.0f;
	CastPreLeft = -1.0f;
	if (Figure) Figure->SetRate(1.0f);
	bStandSnap = true;
	StandWhileFrozen();
	++CastsAborted;
	return true;
}

void AEIUnit::StandWhileFrozen()
{
	// ObjectActivity.expire: only a walk stops; a clip under way keeps its lock for the wake.
	if (Figure && !bDead && ActionLeft <= 0.0f)
	{
		Figure->Play(Stance != ei::play::StanceStand && !StanceIdle.IsEmpty() ? StanceIdle : IdleClip, 1.0f, 0.3f);
	}
}

void AEIUnit::Tick(float DeltaSeconds)
{
	if (!UEIAuthoritySubsystem::HasSimulationAuthority(this)) return;
	Super::Tick(DeltaSeconds);
	LastTickFrame = GFrameCounter;
	ON_SCOPE_EXIT { ActionSeen = ActionLeft; };
	// unit.gd _tick: sandbox_mana keeps a player unit's mana (and so its stamina) full.
	if (bPlayerUnit && !bDead && EIRulesProfiles::SandboxRule("sandbox_mana", this) == 1)
	{
		Mana = Stats.MaxMana;
	}
	RefreshPeacefulGear();
	// UnitWounds.update: the figure follows the part health every frame (work
	// only when a level changes), corpses included.
	if (Figure && !Body.empty) Figure->ShowWounds(Body);
	// unit_model.gd set_invisible: the screen door while the effect lasts.
	if (Figure)
	{
		// GitHub #172: the fog's fade draws through the same screen door, the larger of the two.
		// One step for the host's units and every guest's replicas (ONE-fog-fade).
		ShowStealth(DeltaSeconds);
		// The selection's white figure: AEIOrderMarks::PresentSelection, the same for a guest's replicas (CL-212).
	}
	if (bDead)
	{
		UpdateDirectFigure(false);
		if (EIArenaHooks::Active(this)) Regenerate(DeltaSeconds);  // a fallen hero's gear still recharges (AUD-39f892e)
		return;
	}
	// The script clip stays the story clip while it is held (GitHub #230: until an order or another clip).
	if (!StoryClip.IsEmpty() && !HoldStoryPose()) StoryClip.Reset();
	if (DirectSteerUntil >= 0.0 && GetWorld()->GetRealTimeSeconds() > DirectSteerUntil)
	{
		// A guest's steering that was not renewed stops (session.gd: the steering's "until").
		StopDirectSteering();
	}
    const AEIUnitAI* DirectAI = Cast<AEIUnitAI>(GetController());
    const bool bDirect = DirectAI && DirectAI->bDirectControlled;
    if (bDirect) UpdateLocomotionSpeed(true);
    else if (bDirectLastTick) UpdateLocomotionSpeed(false);
    bDirectLastTick = bDirect;
    UpdateDirectFigure(bDirect);
    EaseFigureYaw(DeltaSeconds, bDirect);
    if (EIArenaHooks::Active(this)) Regenerate(DeltaSeconds);
	if (!InAction() && PendingCrossFrom != INDEX_NONE) PlayCross(PendingCrossFrom);
    if (ActionLeft > 0.0f)
	{
		SetSpeaking(false);  // _act: any action but idle shuts the lips
		if (CastPreLeft >= 0.0f)
		{
			// unit.gd _pre_cast: the flier's cast clip starts once its wait is over, if nothing else took the unit.
			CastPreLeft -= DeltaSeconds;
			if (CastPreLeft <= 0.0f)
			{
				CastPreLeft = -1.0f;
				if (bCastClip && !bDead && Figure->Play(CastPreClip, 1.0f, 0.05f, true)) ++CastDelaysDone;
			}
		}
		if (CastHoldAt >= 0.0f && Figure->ClipTime() >= CastHoldAt)
		{
			// _cast_anim's hold: the cast clip stands on its hit frame.
			if (CastHoldLeft > 0.0f)
			{
				Figure->SetRate(0.0f);
				CastHoldLeft -= DeltaSeconds;
			}
			else
			{
				Figure->SetRate(1.0f);
				CastHoldAt = -1.0f;
				++CastHoldsDone;
			}
		}
		// An attack / hit / stance change clip plays out. unit.gd _tick: a lock set later in a tick
		// holds the unit for all of it, and a strike or cast its AI has just started is that.
		if (ActionLeft == ActionSeen)
		{
			const bool bWasCasting = bCastClip && ActionLeft > 0.0f;
			ActionLeft -= DeltaSeconds;
			if (FMath::Abs(ActionLeft) <= LogicSumSlack)
			{
				ActionLeft = 0.0f;  // the sum of equal steps, not a tick's remainder
			}
			if (bWasCasting && ActionLeft <= 0.0f)
			{
				// unit.gd keeps the action's name until its next tick: this tick's later units still see a caster.
				const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
				CastNameUntil = Net ? Net->SimTimeNow() + 0.5 * double(ei::play::LogicTick) : -1.0;
			}
		}
		if (!InAction() && PendingCrossFrom != INDEX_NONE) PlayCross(PendingCrossFrom);
		if (ActionLeft <= 0.0f && bCrossHeld)
		{
			bCrossHeld = false;
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
			{
				if (AI->RefreshPostureRoute(this)) AI->ResumeMove(AI->GetCurrentMoveRequestID());
			}
		}
		return;
	}
	if (!bDirect) UpdateLocomotionSpeed(false);
	const float Speed = GetVelocity().Size2D();
	// A moment's stop on the way (a path corner, a blocked step) is not a new start (counted before any of the presentation's early returns).
	StillSeconds = Speed > 10.0f ? 0.0f : StillSeconds + DeltaSeconds;
	if (StillSeconds > 0.25f || Stance != ei::play::StanceStand)
	{
		bGaitBegun = false;
		MoveStartClip.Reset();
	}
	if (bDialogueActive && Figure)
	{
		// The conversation owns an idle actor's presentation (unit_model.gd _act "idle", _process): its special
		// plays, then listening ones. Any other action stops the lips (_act).
		if (Speed <= 10.0f && Stance == ei::play::StanceStand)
		{
			if (Figure->CurrentClip() != DialogueClipName || Figure->IsFinished())
			{
				ResumeDialoguePose();
			}
			if (bDialogueActive)
			{
				bStandSnap = true;  // the standing state is taken afresh, without a cross, once it ends
				return;
			}
		}
		else
		{
			SetSpeaking(false);
		}
	}
	// Zone1's three worshippers use an authored cycling prayer. Finishing
	// the script command frees the unit for new orders while the idle pose loops.
	if (const AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
		!bPlayerUnit && Speed <= 10.0f && Stance == ei::play::StanceStand
		&& (!AI || AI->IsIdle()) && Figure && Figure->CurrentClip() == TEXT("cspecial28"))
	{
		return;
	}
	// A village script's clip keeps its pose between its repeats (unit.gd: no idle while _story_clip is held).
	if (const AEIUnitAI* AI = Cast<AEIUnitAI>(GetController());
		Speed <= 10.0f && (!AI || AI->IsIdle()) && HoldStoryPose())
	{
		++StoryPoseHolds;
		return;
	}
	if (UpdateStanding(Speed))
	{
		return;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (Stance != ei::play::StanceStand && (StanceIdle.Len() || StanceMove.Len()))
	{
		// Sneaking and crawling: the stance's clips, the move clip at the stance speed.
		if (Speed > 10.0f && StanceMove.Len())
		{
			const float AdbSpeed = Data ? Data->AdbSpeed(Figure->Template(), StanceMove) : 0.0f;
			const float Rate = AdbSpeed > 0.0f ? ei::anim::moveRate(Speed / 100.0f, Figure->HeightK(), AdbSpeed) : Speed / FMath::Max(1.0f, WalkSpeed);
			Figure->Play(StanceMove, Rate, 0.15f);
			Figure->SetRate(Rate);
		}
		else
		{
			Figure->Play(StanceIdle.IsEmpty() ? IdleClip : StanceIdle, 1.0f, 0.3f);
		}
	}
	else if (Speed > 10.0f && (WalkClip.Len() || RunClip.Len()))
	{
		const bool bRun = ei::anim::moveClipRuns(Speed, WalkSpeed, RunSpeed, bRunning) && !RunClip.IsEmpty();
		const bool bUseRun = bRun || WalkClip.IsEmpty();
		const FString& Clip = bUseRun ? RunClip : WalkClip;
		// AUD-36eb748: from rest a humanoid plays the gait's start clip first (scross19 before cwalk01, scross18 before
		// crun02 for the unarmed neutral human), then the cycle; a gait change during it starts the other's pair.
		if (!bGaitBegun || (MoveStartClip.Len() && bMoveStartRun != bUseRun))
		{
			bGaitBegun = true;
			bMoveStartRun = bUseRun;
			MoveStartClip = MoveStartFor(bUseRun);
			if (MoveStartClip.Len() && Figure->Play(MoveStartClip, 1.0f, 0.15f, true))
			{
				++MoveStartsShown;
				LastMoveStart = MoveStartClip;
				LastMoveStartCycle.Reset();
				return;
			}
			MoveStartClip.Reset();
		}
		if (MoveStartClip.Len())
		{
			if (Figure->CurrentClip() == MoveStartClip && !Figure->IsFinished()) return;
			MoveStartClip.Reset();
			LastMoveStartCycle = Clip;
		}
		// rate = mps * 15 / (height_k * adb.speed * FPS) (unit_model.gd move_rate).
		const float AdbSpeed = Data ? Data->AdbSpeed(Figure->Template(), Clip) : 0.0f;
		const float Rate = AdbSpeed > 0.0f ? ei::anim::moveRate(Speed / 100.0f, Figure->HeightK(), AdbSpeed) : Speed / (bRun ? RunSpeed : WalkSpeed);
		Figure->PlayGait(Clip, Rate, bUseRun ? WalkClip : RunClip);
		Figure->SetRate(Rate);
	}
	else
	{
		// GitHub #232: a standing idle that wrapped round picks again among the idle variants by their adb chance
		// (unit_model.gd _process: "A cycle clip that wrapped around picks again"; the original client queues a new
		// random idle while its queue runs short). Before, the first pick looped for as long as the unit stood.
		if (VillageIdleClip.IsEmpty() && Figure->CurrentClip() == IdleClip)
		{
			const float Frame = Figure->ClipFrame();
			if (IdleCycleFrame >= 0.0f && Frame < IdleCycleFrame)
			{
				const FString Was = IdleClip;
				RefreshStandingClips();
				++IdleRepicks;
				IdleChanges += IdleClip != Was ? 1 : 0;
			}
			IdleCycleFrame = Figure->CurrentClip() == IdleClip ? Frame : -1.0f;
			IdleClipsShown.Add(IdleClip);
		}
		else
		{
			IdleCycleFrame = -1.0f;
		}
		Figure->Play(IdleClip, 1.0f, 0.3f);
		StoryIdleFrames += bStoryClipSeen ? 1 : 0;
	}
}

FString AEIUnit::PickDialogueClip(bool bSpeaking, int32 Special) const
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Figure)
	{
		return FString();
	}
	const int32 Modifier = ei::talk::dialogueSpecial(TCHAR_TO_UTF8(*Figure->Template()), bSpeaking, Special,
		EITestRolls::Roll(EITestRolls::EPurpose::Clip, nullptr, [] { return uint32(FMath::Rand()); }));
	return Data->SpecialClip(Figure->Template(), uint32(Modifier));
}

bool AEIUnit::BeginDialogue(bool bSpeaking, int32 Special)
{
	const FString Clip = bDead ? FString() : PickDialogueClip(bSpeaking, Special);
	if (Clip.IsEmpty() || !Figure)
	{
		EndDialogue();
		return false;
	}
	bDialogueActive = true;
	DialogueClipName = Clip;
	if (ActionLeft <= 0.0f && GetVelocity().Size2D() <= 10.0f && Stance == ei::play::StanceStand)
	{
		Figure->Play(Clip, 1.0f, 0.1f, true);
	}
	return true;
}

void AEIUnit::ResumeDialoguePose()
{
	// Native callback6023f0: a special that finished gives way to a listening one; the lips keep going.
	const FString Clip = PickDialogueClip(false, 0);
	if (Clip.IsEmpty())
	{
		bDialogueActive = false;
		DialogueClipName.Reset();
		return;
	}
	DialogueClipName = Clip;
	Figure->Play(Clip, 1.0f, 0.1f, true);
	++DialogueResumes;
}

void AEIUnit::SetSpeaking(bool bOn)
{
	if (Figure && (bOn || Figure->IsSpeaking()))
	{
		Figure->SetSpeaking(bOn);
	}
}

void AEIUnit::EndDialogue()
{
	const bool bHeld = bDialogueActive && Figure && Figure->CurrentClip() == DialogueClipName;
	bDialogueActive = false;
	DialogueClipName.Reset();
	SetSpeaking(false);
	if (bHeld && !bDead)
	{
		Figure->Play(IdleClip, 1.0f, 0.1f);
	}
}
