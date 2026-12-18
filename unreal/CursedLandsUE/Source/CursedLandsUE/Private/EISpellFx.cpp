// The spell cast visuals (game/fx/particle_system.gd ParticleFx.spell_cast,
// shown on the "spellfx" event as a spell is applied): the lightning bolts
// from the caster's cast point, sky lightning's two strikes and blast, the
// acid column, the fire wall and the lightning wall across the cast
// direction, the acid fog, and the healing streams on each unit healed. The
// strength is ei::spells::strength. The fireball's flame flies from the cast
// point at range / 15 m a tick (ei::spells::fireballStep) and bursts on its
// impact tick; the missiles (fire arrow, acid ray, rick magic) home on the
// target's middle at 0.6667 m a tick (ei::spells::missileFlight) and leave a
// hit star. At the cast's start the school's casting particles ride on the
// caster (cast_fx). The spell lights: a missile carries one to its target
// and a fireball's moves on by its level step until the impact; where an arrow,
// acid ray or fireball lands a light of 1.5 x the radius climbs for 37 / 38
// ticks; lightning, inv_lit, acid column, healing and the walls and fog leave
// SpellFx's stationary light (ei::spells::lightProfile). They are unshadowed
// point lights with the original's falloff (1 - d^2 / r^2), like the quest
// lights. Spells start at the caster's cast point (AEIUnit::CastPoint: the
// rig's CAST_PARTS part, else its point 0). Not ported yet: the spells of
// other codes (FxUnported) and the remake's torch halo billboards.

#include "EISpells.h"
#include "EISpellScriptCue.h"
#include "Dom/JsonObject.h"
#include "EIFormats_archives.h"
#include "EIUnitView.h"
#include "EICoopBroadcast.h"
#include "EIGraphicsSettings.h"
#include "EIArenaHooks.h"

#include "EIDaylightSubsystem.h"
#include "EIFormats_gfx.h"
#include "EIFormats_lights.h"
#include "EIGameMode.h"
#include "EILightning.h"
#include "Components/PointLightComponent.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIUnitFog.h"
#include "EICoopReplica.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"

namespace
{
// The middle of a unit (its feet + carrier_height / 2): its body box's centre, a unit's or a guest's replica's (CL-554).
ei::Vec3 UnitMiddle(const AActor* U)
{
	FVector Origin, Extent;
	EIUnitView::BodyBox(U, Origin, Extent);
	return EIUnreal::ToEI(Origin);
}
}  // namespace

void UEISpellSubsystem::CastStartFx(AEIUnit* Caster, const FString& Spell, float Seconds)
{
	const ei::Database* Data = UEIGameDataSubsystem::Db(this);
	if (!Caster || !Data) return;
	const auto P = ei::spells::parse(*Data, TCHAR_TO_UTF8(*Spell));
	const int32 Life = FMath::Max(4, FMath::RoundToInt(Seconds / ei::play::LogicTick));
	SendCue(CastStartCue, Caster, P, Caster->FeetLocation(), {}, nullptr, Life);
	ShowCastStart(Caster, P, Life);
}

void UEISpellSubsystem::ShowCastStart(AActor* Caster, const ei::spells::Spell& P, int32 Life, int32 Age)
{
	AEIParticles* Fx = AEIParticles::Find(this);
	if (!Caster || !Fx) return;
	// CAST_TYPES by the prototype's school (else the subtype); 0x200b otherwise.
	FString School = P.proto ? FString(UTF8_TO_TCHAR(ei::Database::text(*P.proto, "school").c_str())) : FString();
	if (School.IsEmpty())
	{
		School = UTF8_TO_TCHAR(P.subtype.c_str());
	}
	School = School.ToLower();
	static const TMap<FString, int32> Types = {{TEXT("fire"), 0x2027}, {TEXT("lightning"), 0x2028}, {TEXT("acid"), 0x2029},
		{TEXT("illusion"), 0x202b}, {TEXT("divination"), 0x202a}, {TEXT("enchantments"), 0x202d}, {TEXT("enchantment"), 0x202d},
		{TEXT("healing"), 0x202e}, {TEXT("domination"), 0x202c}};
	const int32* Found = Types.Find(School);
	const int32 Look = P.proto ? AEIParticles::ScriptType(ei::Database::text(*P.proto,"cast_look")) : 0;
	const int32 Type = Look ? Look : Found ? *Found : 0x200b;
	// A replayed one (a load mid-cast) runs the ticks it had shown and counts that age.
	if (Fx->SpawnOnOwn(Type, Caster, 1.0f, Life, FMath::Max(0, Age)))
	{
		++FxCastStarts;
		const int32 Id = Fx->LastEffectId();
		if (Age > 0) Fx->SetEffectAge(Id, Age);
		int32 Seen = 0, Left = 0;
		ShownCastFx.RemoveAll([Fx, &Seen, &Left](const FShownCastFx& C)
			{ return !C.Caster.IsValid() || !Fx->EffectAge(C.FxId, Seen, Left) || Left <= 0; });
		if (AEIUnit* Unit = Cast<AEIUnit>(Caster)) ShownCastFx.Add({Id, Unit, UTF8_TO_TCHAR(P.id.c_str())});
	}
}

void UEISpellSubsystem::SendCue(int32 Part, AEIUnit* Caster, const ei::spells::Spell& P, const FVector& At, const TArray<AEIUnit*>& Affected,
	AEIUnit* Target, int32 CastTicks)
{
	if (bPresentingCue || EIArenaHooks::IsArena(this) || P.id.empty())
	{
		return;
	}
	// The points the host's CastFx and CastSound start from: the caster's feet and cast point, else the source's.
	FVector Origin = bHasSource ? Source : At, CastPoint = bHasSource ? Source + FVector(0.0, 0.0, 100.0) : At;
	if (Caster)
	{
		Origin = Caster->FeetLocation();
		if (!Caster->CastPoint(CastPoint))
		{
			CastPoint = Origin + FVector(0.0, 0.0, 100.0);
		}
	}
	if (EICoopBroadcast::SpellCue(this, UTF8_TO_TCHAR(P.id.c_str()), Part, Origin, CastPoint, At, Affected, Caster, Target, CastTicks))
	{
		++CuesSent;
	}
}

// The packaged probe measures registered components on either seat.
void EIReportCastLights(UWorld* World, FJsonObject& Out)
{
	int32 Count = 0, MissileLights = 0;
	if (AEIParticles* Fx = AEIParticles::Find(World))
	{
		TInlineComponentArray<UPointLightComponent*> Lights(Fx);
		for (const auto* L : Lights)
		{
			if (!L->IsRegistered()) continue;
			if (L->ComponentHasTag(TEXT("EIMissileLight")))
			{
				++MissileLights;
				Out.SetNumberField(TEXT("missileRadius"), L->AttenuationRadius);
				continue;
			}
			if (!L->ComponentHasTag(TEXT("EICastLight"))) continue;
			++Count;
			Out.SetNumberField(TEXT("castRadius"), L->AttenuationRadius);
			Out.SetNumberField(TEXT("castZ"), L->GetComponentLocation().Z);
		}
	}
	Out.SetNumberField(TEXT("castLights"), Count);
	Out.SetNumberField(TEXT("missileLights"), MissileLights);
}

void UEISpellSubsystem::PresentCue(const FString& Spell, int32 Parts, const FVector& Origin, const FVector& CastPoint, const FVector& At,
	const TArray<AActor*>& Bodies, AActor* Caster, AActor* Target, int32 CastTicks)
{
	if (EISpellScriptCue::IsLight(Parts))
	{
		if (CastTicks <= 0 || CastTicks > 16777215) return;
		// Native lights use positive keys. Negative keys reserve the shared cast handle.
		const int32 Key = -CastTicks;
		if (Parts == EISpellScriptCue::LightVelocity)
		{
			SteerSpellLight(Key, EIUnreal::ToEI(Origin));
			return;
		}
		RemoveSpellLight(Key);
		if (Parts == EISpellScriptCue::DropLight) return;
		const float Radius = FCString::Atof(*Spell);
		if (!(Radius > 0 && Radius <= 10000)) return;
		const ei::spells::SpellLight Color{float(CastPoint.X),float(CastPoint.Y),float(CastPoint.Z),Radius};
		const bool bMissile = Parts == EISpellScriptCue::MissileLight;
		const int32 Local = AddSpellLight(Color,Radius,EIUnreal::ToEI(Origin),EIUnreal::ToEI(At),1,-1,-1);
		if (!bMissile) LastCastLight = LastLight;
		if (FSpellLight* Created = FindSpellLight(Local))
		{
			Created->Key = Key;
			Created->Kind = bMissile ? TEXT("missile") : TEXT("cast");
			if (auto* L = Created->L.Get()) L->ComponentTags.Add(bMissile ? TEXT("EIMissileLight") : TEXT("EICastLight"));
		}
		return;
	}
	if (EISpellScriptCue::IsParticle(Parts))
	{
		// Script particle cues carry the world handle in the integer slot,
		// and position/offset, size-alpha-param and per-tick velocity in the vectors.
		if (CastTicks <= 0 || CastTicks > 16777215) return;
		if (AEIParticles* Fx = AEIParticles::Find(this))
		{
			if (Parts == EISpellScriptCue::Drop) Fx->DropCastParticle(CastTicks);
			else if (EISpellScriptCue::IsControl(Parts)) Fx->ControlCastParticle(CastTicks,Parts,Spell,Origin);
			else Fx->CastParticle(Spell, CastTicks, Origin, CastPoint, At, Target, Parts);
		}
		return;
	}
	if (Parts == EISpellScriptCue::Sound || Parts == EISpellScriptCue::MovingSound || EISpellScriptCue::IsLoop(Parts))
	{
		PresentCastSound(Spell,Parts,Origin,CastPoint,At,CastTicks);
		return;
	}
	if (Parts == EISpellScriptCue::DropBolt)
	{
		if (AEILightning* Bolts = AEILightning::Get(GetWorld())) Bolts->SetCastBolt(CastTicks, 0);
		return;
	}
	if (Parts == EISpellScriptCue::Bolt)
	{
		if (CastTicks < 0 || CastTicks > 16777215) return;
		if (FMath::Abs(CastPoint.X) > 1000 || CastPoint.Y < 0 || CastPoint.Y > 3600) return;
		if (AEILightning* Bolts = AEILightning::Get(GetWorld()))
		{
			FVector A = Origin, B = At, Bone;
			if (Caster && EIUnitView::BonePoint(Caster, 0, Bone)) A = Bone;
			if (Target && EIUnitView::BonePoint(Target, 0, Bone)) B = Bone;
			// An owned arc lives until the authority sends its drop. Legacy cues time out locally.
			const float Duration = CastTicks > 0 ? -1.f : FMath::Max(1.f, float(CastPoint.Y)) * ei::play::LogicTick;
			const int32 Bolt = Bolts->Add(EIUnreal::ToEI(A), EIUnreal::ToEI(B), CastPoint.X, Duration, CastPoint.Z != 0, true);
			Bolts->Follow(Bolt, Caster, Target);
			if (CastTicks > 0) Bolts->SetCastBolt(CastTicks, Bolt);
			++FxBolts;
			++CuesPresented;
		}
		return;
	}
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	if (!D)
	{
		return;
	}
	const ei::spells::Spell P = ei::spells::parse(*D, TCHAR_TO_UTF8(*Spell));
	if (!P.proto)
	{
		return;
	}
	++CuesPresented;
	if (Parts == CastStartCue)
	{
		if (CastTicks >= 4) ShowCastStart(Caster, P, CastTicks);
		return;
	}
	TGuardValue<bool> Presenting(bPresentingCue, true);
	TGuardValue<bool> HasSource(bHasSource, true);
	TGuardValue<FVector> SourceAt(Source, Origin);
	CueCastPoint = CastPoint;
	CueBodies.Reset();
	for (AActor* Body : Bodies) CueBodies.Add(Body);
	ON_SCOPE_EXIT { CueBodies.Reset(); };
	// spells.gd "spellfx" a / tu: the seat's own caster and target bodies (null when gone or never sent).
	if (Parts & 1)
	{
		CastFx(Caster, P, Target, At);
	}
	if (Parts & 2)
	{
		CastSound(Caster, P, Target, At);
	}
	CueCastPoint.Reset();
}

void UEISpellSubsystem::PresentationTick(float DeltaTime)
{
	// Tick's visual parts only: no buffs, impacts, lasting damage, timed spells or pending casts.
	SoundLaterTick(DeltaTime);
	FireworkSoundTick(DeltaTime);
	Clock += DeltaTime;
	while (Clock >= ei::play::LogicTick)
	{
		Clock -= ei::play::LogicTick;
		EffectPresentationTick();  // the host's effect countdowns, on the replicas' magicfx (ONE-magicfx)
		BoltLaterTick();
		LightTick();
		FlightTick();
		SoundMoverTick();
		RingLaterTick();
	}
}

TArray<AEIUnit*> UEISpellSubsystem::HealVictims(const ei::spells::Spell& P, AEIUnit* Target, const FVector& At) const
{
	TArray<AEIUnit*> Victims;
	if (P.radius > 0.2)
	{
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			if (It->IsAlive() && FVector::Dist2D(It->LogicLocation(), At) <= float(P.radius) * 100.0f) Victims.Add(*It);
	}
	else if (Target)
	{
		Victims.Add(Target);
	}
	return Victims;
}

void UEISpellSubsystem::DrawHealing(AEIParticles* Fx, const TArray<AActor*>& Bodies, float Strength)
{
	for (AActor* Body : Bodies)
	{
		const bool bShown = Body && Fx->SpawnOnOwn(0x2006, Body, Strength, 60);
		FxSpawns += bShown ? 1 : 0;
		(bShown ? HealCarried : HealUncarried) += 1;
	}
}

void UEISpellSubsystem::CastFx(AActor* Caster, const ei::spells::Spell& P, AActor* Target, const FVector& At)
{
	// spells.gd "spellfx": every peer shows the cast. The authority decides who a heal reaches and sends their ids
	// (Godot's "sound_units"); every seat draws it through DrawHealing on its own bodies.
	const bool bHeal = P.code == "healing";
	TArray<AEIUnit*> Healed;
	if (bHeal && !bPresentingCue) Healed = HealVictims(P, Cast<AEIUnit>(Target), At);
	SendCue(1, Cast<AEIUnit>(Caster), P, At, Healed, Cast<AEIUnit>(Target));
	UWorld* World = GetWorld();
	AEIParticles* Fx = AEIParticles::Find(this);
	if (!World || !Fx)
	{
		return;
	}
	const AEIMapActor* Map = AEIMapActor::Find(World);
	auto Ground = [this, Map, &At](float X, float Y) { const auto Board = EIArenaHooks::MapAt(this,X,Y); const auto On = Board ? Board : Map; return On ? On->HeightAtEI(X, Y) : float(At.Z / 100.0); };
	const float S = ei::spells::strength(P);
	const ei::Vec3 A = EIUnreal::ToEI(At);
	float ImpactGround = Ground(A.x, A.y);
	if (P.point && !Target && A.z > ImpactGround)
	{
		const auto* Board = EIArenaHooks::MapAt(this, A.x, A.y);
		const auto* Surface = Board ? Board : Map;
		// The submitted point can be exactly on an authored floor. Do not
		// flatten its effect to the terrain or use an arbitrary scenery Z.
		const FVector Margin(0.0, 0.0, 1.0);
		if (Surface && Surface->AuthoredFloorRayFraction(At + Margin, At - Margin))
		{
			ImpactGround = A.z;
		}
	}
	const ei::Vec3 Gp{A.x, A.y, ImpactGround};
	FVector Src;
	// A cast with no caster (CastFrom) starts 1 m over the ground at its source ("fx", "fy").
	// ParticleFx.cast_point: a unit's own; a guest's replica takes the host's cast point the cue carries.
	const AEIUnit* CasterUnit = Cast<AEIUnit>(Caster);
	const bool bSrc = CasterUnit ? CasterUnit->CastPoint(Src) : bHasSource;
	if (!CasterUnit && bHasSource)
	{
		Src = bPresentingCue && CueCastPoint.IsSet() ? *CueCastPoint : Source + FVector(0.0, 0.0, 100.0);
	}
	// The wall direction: from the caster (or the source) to the point, the
	// caster's facing when they meet, east otherwise (EI space).
	ei::Vec3 Dir{1.0f, 0.0f, 0.0f};
	if (Caster)
	{
		const FVector D = At - Caster->GetActorLocation();
		const FVector F = D.Size2D() > 1.0 ? D.GetSafeNormal2D() : Caster->GetActorForwardVector().GetSafeNormal2D();
		Dir = {float(F.X), float(-F.Y), 0.0f};
	}
	else if (bHasSource && FVector::Dist2D(At, Source) > 1.0)
	{
		const FVector F = (At - Source).GetSafeNormal2D();
		Dir = {float(F.X), float(-F.Y), 0.0f};
	}
	const std::string& Code = P.code;
	LastFxCode = UTF8_TO_TCHAR(Code.c_str());
	LastFxDir = FVector2D(Dir.x, Dir.y);
	bLastFxCaster = Caster != nullptr;
	bLastFxTarget = Target != nullptr;
	const ei::spells::SpellLight Light = ei::spells::spellLight(P);
	if (Code == "arrow" || Code == "rick_magic" || Code == "acid_ray")
	{
		// _missile: its particles from the cast point, homing on the target.
		const int32 Type = Code == "arrow" ? 0x2011 : Code == "rick_magic" ? 0x204e : 0x2012;
		const ei::Vec3 Start = bSrc ? EIUnreal::ToEI(Src) : ei::Vec3();
		const int32 Id = bSrc ? Fx->SpawnScript(Type, Start, Code == "acid_ray" ? S * 0.4f : S, true) : 0;  // GH-268: a spell
		if (Id != 0)
		{
			const int32 Key = Light.on() ? AddSpellLight(Light, Light.radius, Start, {}, 1, 0, -1) : 0;
			LightsFlight += Key != 0 ? 1 : 0;
			FFlight& F = Flights.AddDefaulted_GetRef();
			F.LightKey = Key;
			F.Id = Id;
			F.Code = UTF8_TO_TCHAR(Code.c_str());
			F.Target = Target;
			F.Pos = Start;
			F.To = {Gp.x, Gp.y, Gp.z + 1.0f};
			F.S = S;
			F.Clearance = ei::spells::launchClearance(Start.z, Ground(Start.x, Start.y));
			++FxFlights;
		}
	}
	else if (Code == "fireball")
	{
		// _fireball: the flight time from the caster's feet, the flame from its
		// cast point, the blast at ground + 1 m on the impact tick.
		if (bSrc)
		{
			const FVector Feet = Caster ? EIUnitView::FeetOf(Caster) : Source;
			const ei::Vec3 From = EIUnreal::ToEI(Feet);
			const float Range = P.speed > 0.0 ? float(P.speed) : 5.0f;  // the prototype's speed, not the range (ACC-44540a3)
			const float Dx = Gp.x - From.x, Dy = Gp.y - From.y;
			const int32 N = ei::spells::fireballTicks(FMath::Sqrt(Dx * Dx + Dy * Dy), Range);
			const ei::Vec3 Start = EIUnreal::ToEI(Src);
			const int32 Id = Fx->SpawnScript(0x2000, Start, S * 0.3f, true);  // GH-268: a spell
			// Its light moves on by the level step from the cast point until the impact.
			const float Len = FMath::Sqrt(Dx * Dx + Dy * Dy);
			const float K = Len > 0.0f ? Range * 0.06666667f / Len : 0.0f;
			const int32 Key = Light.on() ? AddSpellLight(Light, Light.radius, Start, {Dx * K, Dy * K, 0.0f}, 1, N, N) : 0;
			LightsFlight += Key != 0 ? 1 : 0;
			FFlight& F = Flights.AddDefaulted_GetRef();
			F.LightKey = Key;
			F.Id = Id;
			F.bFireball = true;
			F.Code = TEXT("fireball");
			F.Pos = Start;
			F.To = {Gp.x, Gp.y, Gp.z + 1.0f};
			F.Speed = ei::spells::fireballSpeed(Dx, Dy, Range);
			F.Clearance = ei::spells::launchClearance(Start.z, Ground(Start.x, Start.y));
			F.Size = ei::spells::fireballSize(P.radius, P.proto ? ei::Database::number(*P.proto, "area", 0.0f) : 0.0, S);
			F.S = S;
			F.Impact = N;
			FxLastFlightTicks = N;
			++FxFlights;
		}
	}
	else if (Code == "lightning" || Code == "curse_magic")
	{
		if (bSrc)
		{
			FVector TP;
			const ei::Vec3 B = Target && EIUnitView::BonePoint(Target, 0, TP) ? EIUnreal::ToEI(TP) : ei::Vec3{Gp.x, Gp.y, Gp.z + 1.0f};
			if (AEILightning* Bolts = AEILightning::Get(World))
			{
				const int32 Bolt = Bolts->Add(EIUnreal::ToEI(Src), B, double(S) * 5.0, 8.0f * ei::play::LogicTick, Code == "curse_magic", true);
				Bolts->Follow(Bolt, Caster, Target);  // lightning.gd: the ends follow their units
				++FxBolts;
			}
		}
	}
	else if (Code == "inv_lit")
	{
		// Two strikes from 30 m up, three ticks apart, and the blast at its foot.
		const ei::Vec3 Top{A.x, A.y, Gp.z - 3.0f + 30.0f};
		const ei::Vec3 Bot{A.x, A.y, Gp.z - 3.0f};
		if (AEILightning* Bolts = AEILightning::Get(World))
		{
			Bolts->Add(Top, Bot, -7.0 * double(S), ei::play::LogicTick, false, true);
			++FxBolts;
			BoltsLater.Add({3, Top, Bot, -7.0});
		}
		const int32 Id = Fx->SpawnSpellAged(0x2030, Bot, float(P.radius), S, 60, 0);
		FxSpawns += Id ? 1 : 0;
		KeepShownFx(Id, UTF8_TO_TCHAR(P.id.c_str()), At);
	}
	else if (Code == "acid_column")
	{
		// game.exe 0x67f830 spawns the column (:548) with k118 1.0 (CL-649; before 0).
		const int32 Id = Fx->SpawnSpellAged(0x200c, Gp, 1.0f, 1.0f, 60, 0);
		FxSpawns += Id ? 1 : 0;
		KeepShownFx(Id, UTF8_TO_TCHAR(P.id.c_str()), At);
	}
	else if (Code == "firewall" || Code == "litnwall" || Code == "acid_fog")
	{
		LastingFx(P, At, Dir, FMath::RoundToInt(float(P.duration)));
	}
	else if (Code == "healing")
	{
		TArray<AActor*> Bodies;
		if (bPresentingCue)
		{
			for (const TWeakObjectPtr<AActor>& Body : CueBodies)
				if (AActor* B = Body.Get()) Bodies.Add(B);
		}
		else
		{
			for (AEIUnit* U : Healed) Bodies.Add(U);
		}
		DrawHealing(Fx, Bodies, S);
	}
	else if (Code == "fireworks" || Code == "clairvoyence" || Code == "teleport")
	{
		TimedFx(Caster, P, Gp, S);
	}
	else
	{
		++FxUnported;
	}
	// An automatic heal that fills the health has no light either.
	const AEIUnit* TargetUnit = Cast<AEIUnit>(Target);  // bAutoHeal is the host's own cast
	if (!(Code == "healing" && bAutoHeal && TargetUnit && int32(TargetUnit->HP) == int32(TargetUnit->Stats.MaxHP)))
	{
		StationaryLight(P, Target, At);
	}
}

int32 UEISpellSubsystem::AddSpellLight(const ei::spells::SpellLight& C, float Radius, const ei::Vec3& At, const ei::Vec3& Step, int32 MoveFrom, int32 Steps, int32 Life)
{
	AEIParticles* Fx = AEIParticles::Find(this);
	// -EINoSpellLights: development only, for comparisons without them.
	static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("EINoSpellLights"));
	// A host that draws none still tells its Autochess guests of them: each seat's own option decides there (CL-980).
	const bool bDraw = !bOff && EIGraphicsSettings::On("gfx_firelight");
	if (!Fx || Radius <= 0.0f || (!bDraw && !EIArenaHooks::IsArena(this)))
	{
		return 0;
	}
	UPointLightComponent* L = bDraw ? NewObject<UPointLightComponent>(Fx) : nullptr;
	if (L)
	{
	L->SetMobility(EComponentMobility::Movable);  // a runtime light (a stationary one renders nothing)
	// The original falloff 1 - d^2 / r^2 at the sun's level (as AEIQuestLights).
	const UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this);
	L->bUseInverseSquaredFalloff = false;
	L->SetLightFalloffExponent(1.0f);
	L->SetIntensityUnits(ELightUnits::Unitless);
	// -EISpellLightScale=<k>: development only, calibrates the brightness.
	static const float Scale = [] { float K = 1.0f; FParse::Value(FCommandLine::Get(), TEXT("EISpellLightScale="), K); return K; }();
	L->SetIntensity(ei::gfx::FlatLightGain * Scale * (Daylight && Daylight->SunIntensity > 0.0f ? Daylight->SunIntensity : EIFullLight()));
	L->SetAttenuationRadius(FMath::Max(Radius, 0.1f) * 100.0f);
	L->SetLightColor(FLinearColor(ei::lights::srgbToLinear(FMath::Clamp(C.r, 0.0f, 1.0f)), ei::lights::srgbToLinear(FMath::Clamp(C.g, 0.0f, 1.0f)),
		ei::lights::srgbToLinear(FMath::Clamp(C.b, 0.0f, 1.0f))));
	// _light_quality's distance fade, as AEIMapActor::AddPointLight.
	L->MaxDrawDistance = (ei::gfx::LightFadeBegin + ei::gfx::LightFadeLength) * 100.0f;
	L->MaxDistanceFadeRange = ei::gfx::LightFadeLength * 100.0f;
	L->SetCastShadows(false);
	// particle_system.gd add_light: a spell light glows in the mist as a fire does (gfx_torch_glow).
	L->SetVolumetricScatteringIntensity(ei::gfx::torchFog(AEIMapActor::TorchGlow()));
	L->RegisterComponent();
	L->SetWorldLocation(FVector(At.x * 100.0f, -At.y * 100.0f, At.z * 100.0f));
	}
	FSpellLight& S = SpellLights.AddDefaulted_GetRef();
	S.Key = NextLightKey++;
	S.L = L;
	S.Pos = At;
	S.Step = Step;
	S.MoveFrom = MoveFrom;
	S.StepsLeft = Steps;
	S.Life = Life;
	S.Radius = Radius;
	S.Z0 = At.z;
	S.Event = S.Key;
	EIArenaHooks::LightAdded(this, S.Event, C, Radius, At, Step, MoveFrom, Steps, Life);
	LightsPeak = FMath::Max(LightsPeak, SpellLights.Num());
	LastLight = FString::Printf(TEXT("%.2f,%.2f,%.2f@%.2f"), C.r, C.g, C.b, Radius);
	return S.Key;
}

UEISpellSubsystem::FSpellLight* UEISpellSubsystem::FindSpellLight(int32 Key)
{
	return Key != 0 ? SpellLights.FindByPredicate([Key](const FSpellLight& S) { return S.Key == Key; }) : nullptr;
}

void UEISpellSubsystem::RemoveSpellLight(int32 Key)
{
	const int32 I = Key != 0 ? SpellLights.IndexOfByPredicate([Key](const FSpellLight& S) { return S.Key == Key; }) : INDEX_NONE;
	if (I != INDEX_NONE)
	{
		const FSpellLight& S = SpellLights[I];
		if (LightLog.Num() < 16)
		{
			LightLog.Add(FString::Printf(TEXT("%s %.2f 0..%d z=%.3f..%.3f"), S.Kind, S.Radius, S.Age, S.Z0, S.Pos.z));
		}
		EIArenaHooks::LightChanged(this, S.Event, 1, {});
		if (UPointLightComponent* L = S.L.Get())
		{
			L->DestroyComponent();
		}
		SpellLights.RemoveAt(I);
	}
}

void UEISpellSubsystem::PlaceSpellLight(int32 Key, const ei::Vec3& At)
{
	FSpellLight* S = FindSpellLight(Key);
	if (!S) return;
	S->Pos = At;
	if (UPointLightComponent* L = S->L.Get()) L->SetWorldLocation(FVector(At.x * 100.0f, -At.y * 100.0f, At.z * 100.0f));
	EIArenaHooks::LightChanged(this, S->Event, 2, At);
}

void UEISpellSubsystem::SteerSpellLight(int32 Key, const ei::Vec3& Step)
{
	FSpellLight* S = FindSpellLight(Key);
	if (!S) return;
	S->Step = Step;
	EIArenaHooks::LightChanged(this, S->Event, 3, Step);
}

void UEISpellSubsystem::ShowSpellLights(bool bShow)
{
	bSpellLightsShown = bShow;
	for (const FSpellLight& S : SpellLights)
	{
		if (UPointLightComponent* L = S.L.Get())
		{
			L->SetVisibility(bShow);
		}
	}
}

void UEISpellSubsystem::LightTick()
{
	const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(this);
	for (int32 I = SpellLights.Num() - 1; I >= 0; --I)
	{
		FSpellLight& S = SpellLights[I];
		++S.Age;
		if (S.Age >= S.MoveFrom && S.StepsLeft != 0)
		{
			S.Pos = {S.Pos.x + S.Step.x, S.Pos.y + S.Step.y, S.Pos.z + S.Step.z};
			S.StepsLeft -= S.StepsLeft > 0 ? 1 : 0;
			if (UPointLightComponent* L = S.L.Get())
			{
				L->SetWorldLocation(FVector(S.Pos.x * 100.0f, -S.Pos.y * 100.0f, S.Pos.z * 100.0f));
			}
		}
		// GH-268: a spell's light where the party does not see is not shown.
		if (UPointLightComponent* L = S.L.Get())
		{
			const bool bShow = bSpellLightsShown && (!Fog || Fog->PointSeen(L->GetComponentLocation()));
			if (L->IsVisible() != bShow) L->SetVisibility(bShow);
		}
		if (S.Life >= 0 && S.Age >= S.Life)
		{
			RemoveSpellLight(S.Key);
		}
	}
}

void UEISpellSubsystem::HitLight(const FFlight& F)
{
	RemoveSpellLight(F.LightKey);
	const int32 Ticks = ei::spells::hitLightTicks(TCHAR_TO_UTF8(*F.Code));
	const ei::Database* D = nullptr;
	if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this); Data && Data->IsOpen())
	{
		D = Data->Game().db.get();
	}
	if (Ticks <= 0 || !D)
	{
		return;
	}
	const ei::spells::SpellLight C = ei::spells::spellLight(ei::spells::parse(*D, TCHAR_TO_UTF8(*F.Code)));
	if (FSpellLight* S = C.on() ? FindSpellLight(AddSpellLight(C, C.radius * 1.5f, F.To, {0.0f, 0.0f, C.rise * 1.5f}, 1, Ticks, Ticks)) : nullptr)
	{
		S->Kind = TEXT("hit");
		++LightsHit;
	}
}

void UEISpellSubsystem::StationaryLight(const ei::spells::Spell& P, AActor* Target, const FVector& At, int32 Age)
{
	const ei::spells::LightProfile Lp = ei::spells::lightProfile(P);
	const ei::spells::SpellLight C = ei::spells::spellLight(P);
	if (!Lp.valid() || !C.on() || Lp.radius == 0.0f || Age >= Lp.life)
	{
		return;
	}
	const AEIMapActor* Map = EIArenaHooks::MapAt(this,float(At.X/100),float(-At.Y/100));
	if (!Map) Map=AEIMapActor::Find(GetWorld());
	const ei::Vec3 A = EIUnreal::ToEI(At);
	ei::Vec3 Pt{A.x, A.y, 0.0f};
	FVector TP;
	if (Lp.centre)
	{
		// The target's point 0; none without a target.
		if (!Target || !EIUnitView::BonePoint(Target, 0, TP))
		{
			return;
		}
		Pt = EIUnreal::ToEI(TP);
	}
	else
	{
		const float Ground = Map ? Map->HeightAtEI(A.x, A.y) : A.z;
		Pt.z = Ground + (Lp.raw ? 0.3f : Lp.dz);
	}
	Pt.z = ei::spells::lightHeight(Lp, Pt.z, Age);
	const int32 Key = AddSpellLight(C, Lp.radius, Pt, {0.0f, 0.0f, Lp.speed}, Lp.move >= 0 ? FMath::Max(Lp.move, 1) : MAX_int32, -1, Lp.life);
	if (FSpellLight* S = FindSpellLight(Key))
	{
		S->Age = Age;
		S->Kind = TEXT("stationary");
		++LightsStationary;
	}
}

void UEISpellSubsystem::LastingFx(const ei::spells::Spell& P, const FVector& At, const ei::Vec3& Dir, int32 Ticks, int32 AgeTicks)
{
	UWorld* World = GetWorld();
	AEIParticles* Fx = AEIParticles::Find(this);
	if (!World || !Fx)
	{
		return;
	}
	const AEIMapActor* Map = AEIMapActor::Find(World);
	auto Ground = [this, Map, &At](float X, float Y) { const auto Board = EIArenaHooks::MapAt(this,X,Y); const auto On = Board ? Board : Map; return On ? On->HeightAtEI(X, Y) : float(At.Z / 100.0); };
	const float S = ei::spells::strength(P);
	const ei::Vec3 A = EIUnreal::ToEI(At);
	const ei::Vec3 Gp{A.x, A.y, Ground(A.x, A.y)};
	const int32 Life = FMath::Max(1, Ticks);  // "secs": max(ticks, 1) x TICK
	if (P.code == "firewall")
	{
		const float R = FMath::Max(float(P.radius), 0.5f);
		FxSpawns += Fx->SpawnWall(Gp, S, S, {-Dir.y * R, Dir.x * R, 0.0f}, Life, AgeTicks) ? 1 : 0;
	}
	else if (P.code == "litnwall")
	{
		// A bolt along the wall between its ends, 1 m over the ground.
		const float R = float(P.radius);
		ei::Vec3 A2{Gp.x + Dir.y * R, Gp.y - Dir.x * R, 0.0f};
		ei::Vec3 B2{Gp.x - Dir.y * R, Gp.y + Dir.x * R, 0.0f};
		A2.z = Ground(A2.x, A2.y) + 1.0f;
		B2.z = Ground(B2.x, B2.y) + 1.0f;
		AEILightning* Bolts = AEILightning::Get(World);
		if (Bolts && Ticks + 2 > 0)
		{
			Bolts->Add(A2, B2, 0.0, float(Ticks + 2) * ei::play::LogicTick, false, true);
			++FxBolts;
		}
	}
	else if (P.code == "acid_fog")
	{
		FxSpawns += Fx->SpawnSpell(0x2007, Gp, FMath::Max(float(P.radius), 1.0f), S, Life, AgeTicks) ? 1 : 0;
	}
}

void UEISpellSubsystem::FlightTick()
{
	AEIParticles* Fx = AEIParticles::Find(this);
	const AEIMapActor* Map = AEIMapActor::Find(GetWorld());
	const ei::spells::GroundFn Ground = [this, Map](float X, float Y) { const auto Board=EIArenaHooks::MapAt(this,X,Y); const auto On=Board?Board:Map; return On ? On->HeightAtEI(X, Y) : 0.0f; };
	for (int32 I = Flights.Num() - 1; I >= 0; --I)
	{
		FFlight& F = Flights[I];
		++F.Ticks;
		bool bLanded = false;
		if (F.bFireball)
		{
			if (F.Ticks >= F.Impact)
			{
				// The flame is gone; the blast at the hit point.
				if (Fx)
				{
					Fx->StopEffect(F.Id);
					FxSpawns += Fx->SpawnFireBlast(F.To, F.Size) ? 1 : 0;
				}
				bLanded = true;
				HitLight(F);
			}
			else
			{
				F.Pos = ei::spells::fireballStep(F.Pos, F.To, F.Speed, F.Clearance, Ground);
				if (Fx)
				{
					Fx->PlaceEffect(F.Id, F.Pos);
					// The flight particle drops a tick before the hit.
					if (F.Ticks >= F.Impact - 1)
					{
						Fx->StopEffect(F.Id);
					}
				}
			}
		}
		else
		{
			// A living or dead target still in the world: its middle.
			AActor* T = F.Target.Get();
			if (T)
			{
				F.To = UnitMiddle(T);
			}
			bool bExpired = false;
			F.Pos = ei::spells::missileFlight(F.Pos, F.To, F.Ticks, F.Clearance, Ground, bLanded, bExpired);
			if (bExpired)
			{
				// Gone where it is: no hit star or hit light (ACC-8375b38).
				if (Fx)
				{
					Fx->StopEffect(F.Id);
				}
				RemoveSpellLight(F.LightKey);
				FxLastFlightTicks = F.Ticks;
				++FxFlightsExpired;
				Flights.RemoveAt(I);
				continue;
			}
			PlaceSpellLight(F.LightKey, F.Pos);
			if (bLanded)
			{
				HitLight(F);
			}
			if (Fx)
			{
				Fx->PlaceEffect(F.Id, F.Pos);
				if (bLanded)
				{
					// The hit star on the target (or where it was).
					Fx->StopEffect(F.Id);
					const int32 Star = F.Code == TEXT("acid_ray") ? 0x2042 : 0x2041;
					const bool bStar = T ? Fx->SpawnOnOwn(Star, T, F.S * 0.7f, 60)
						: Fx->SpawnSpell(Star, F.To, F.S * 0.7f, 0.0f, 60);
					FxSpawns += bStar ? 1 : 0;
				}
			}
		}
		if (bLanded)
		{
			FxLastFlightTicks = F.Ticks;
			++FxFlightsLanded;
			Flights.RemoveAt(I);
		}
	}
}

void UEISpellSubsystem::BoltLaterTick()
{
	for (int32 I = BoltsLater.Num() - 1; I >= 0; --I)
	{
		if (--BoltsLater[I].Ticks > 0)
		{
			continue;
		}
		const FBoltLater Due = BoltsLater[I];
		BoltsLater.RemoveAt(I);
		if (AEILightning* Bolts = AEILightning::Get(GetWorld()))
		{
			Bolts->Add(Due.A, Due.B, Due.Param, ei::play::LogicTick, false, true);
			++FxBolts;
		}
	}
}
