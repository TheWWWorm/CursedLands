#include "EIParticles.h"
#include "EIFormats_particle_lua.h"
#include "EILightRadius.h"
#include "EIParticleUpload.h"
#include "EIGrass.h"
#include "EICoopMenuDriver.h"
#include "EIFormats_arena_ui.h"
#include "EIGraphicsSettings.h"
#include "EIArenaHooks.h"

#include "EIGameMode.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "EIGameData.h"
#include "EIArtUpscale.h"
#include "EIMods.h"
#include "EISpellScriptCue.h"
#include "EISpells.h"
#include "EIOptions.h"
#include "Components/StaticMeshComponent.h"
#include "EIDaylightSubsystem.h"
#include "EILmp.h"
#include "EICampaignViewController.h"
#include "EIScriptSubsystem.h"
#include "EIRenderLighting.h"
#include "EIFormats_gfx.h"
#include "EIFormats_lights.h"
#include "EIMapActor.h"
#include "EICameraShake.h"
#include "EIGroundMarks.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIUnitFog.h"
#include "EIFigureComponent.h"
#include "EngineUtils.h"
#include "EIUnrealConvert.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"

namespace
{
bool IsCastCharge(int32 Type, int32 Bone)
{
	return Bone == 0 && (Type == 0x2027 || Type == 0x2028 || Type == 0x2029);
}

// A carrier's point on its shown body: a unit or a guest's replica by one rule (ONE-fx-bone).
bool ParticleCarrierPoint(AActor* Carrier, int32 Type, int32 Bone, FVector& OutPoint)
{
	if (Carrier && ei::effectdata::IsDataId(Type))
	{
		if (Bone < 0)
		{
			OutPoint = Carrier->GetActorLocation();
			return true;
		}
		if (Bone >= 8 && Bone <= 12)
		{
			EIUnitView::Presentation Body;
			float Radius;
			if (EIUnitView::ReadPresentation(Carrier, Body) && Body.Figure &&
				Body.Figure->PartPoint(FString::Printf(TEXT("body%02d"), Bone-8), OutPoint, Radius)) return true;
			Bone = 7;
		}
	}
	if (IsCastCharge(Type, Bone))
		return EIUnitView::CastPoint(Carrier, OutPoint);
	return Carrier && EIUnitView::BonePoint(Carrier, Bone, OutPoint);
}

bool DrawnChargeOrigin(const AActor* Carrier, const ei::fx::Emitter& E, FVector& Origin)
{
	if (!E.hasCarrier || !IsCastCharge(E.type, E.bone) || !EIUnitView::CastPoint(Carrier, Origin)) return false;
	Origin += EIUnreal::ToUnreal(E.ofs);
	return true;
}

const TCHAR* BlendPath = TEXT("/Game/EI/M_EIParticle.M_EIParticle");
const TCHAR* AddPath = TEXT("/Game/EI/M_EIParticleAdd.M_EIParticleAdd");
// Remake option path_through: the move path dots and target marks without the depth test.
const TCHAR* ThroughPath = TEXT("/Game/EI/M_EIParticleThrough.M_EIParticleThrough");
// A 100 cm square in XY, its normal +Z.
const TCHAR* QuadPath = TEXT("/Engine/BasicShapes/Plane.Plane");
constexpr int32 MaxTicksPerFrame = 8;  // ParticleFx catch-up limit
constexpr int32 MaxMarkTicksPerFrame = 40;  // the real-time order marks' (ParticleFx._advance_effects)
bool IsOrderMark(int32 Type) { return Type == 0x2039 || Type == 0x203a || Type == 0x203b; }
}  // namespace

AEIParticles::AEIParticles()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;  // after the camera moved
	PrimaryActorTick.bTickEvenWhenPaused = true;  // for the order marks alone (Tick)
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

int32 AEIParticles::FireEffects(float* MaxWind, ei::Vec3* First) const
{
	int32 N = 0;
	float Wind = 0.0f;
	for (const FEffect& F : Effects)
	{
		if (F.Emitter.type == 0x2001)
		{
			if (First && N == 0)
			{
				*First = F.Emitter.wp;
			}
			++N;
			Wind = FMath::Max(Wind, F.Emitter.windS);
		}
	}
	if (MaxWind)
	{
		*MaxWind = Wind;
	}
	return N;
}

void AEIParticles::SetWind(const ei::Vec3& Wind, float Strength)
{
	bScriptWind = true;
	WorldWind = Wind;
	WindStrength = Strength;
	for (FEffect& F : Effects)
	{
		F.Emitter.wind = Wind;
		F.Emitter.windS = Strength;
	}
}

void AEIParticles::ClearScriptWind()
{
	if (bScriptWind) SetWind({}, 0.f);
	bScriptWind = false;
}

bool AEIParticles::ScriptDrift(FLinearColor& Drift) const
{
	if (!bScriptWind) return false;
	Drift = FLinearColor(WorldWind.x * WindStrength, WorldWind.y * WindStrength, WorldWind.z * WindStrength, 0.f);
	return true;
}

AEIParticles* AEIParticles::Find(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AEIParticles> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

bool AEIParticles::Spawn(int32 Type, const ei::Vec3& AtEI, float Size)
{
	return SpawnAt(Type, AtEI, Size) != 0;
}

int32 AEIParticles::SpawnAt(int32 Type, const ei::Vec3& AtEI, float Size)
{
	FEIFxRecipe R;
	R.Type = Type;
	R.Size = Size;
	R.At = R.Ofs = R.Wp = AtEI;
	return SpawnRecipe(R, nullptr, nullptr);
}

bool AEIParticles::SpawnSpell(int32 Type, const ei::Vec3& AtEI, float Size, float K118, int32 LifeTicks, int32 AgeTicks)
{
	FEIFxRecipe R;
	R.Type = Type;
	R.Size = Size;
	R.At = R.Ofs = R.Wp = AtEI;
	R.K118 = K118;
	R.Life = LifeTicks;
	R.bSpell = true;
	if (AgeTicks > 0)
	{
		// Only k118 is the spell's: k11c stays the type's, scaled as Add scales it.
		ei::fx::Emitter Own;
		if (K118 != 0.0f && ei::fx::create(Own, Type, 1u))
		{
			if (Own.k128 != 0.0f && Size != Own.k128) ei::fx::scale(Own, Size / Own.k128);
			R.K11C = Own.k11c;
		}
		return SpawnAged(R, AgeTicks) != 0;
	}
	// Only k118 is the spell's: k11c stays the type's, scaled as Add scales it.
	ei::fx::Emitter Own;
	if (K118 != 0.0f && ei::fx::create(Own, Type, 1u))
	{
		if (Own.k128 != 0.0f && Size != Own.k128)
		{
			ei::fx::scale(Own, Size / Own.k128);
		}
		R.K11C = Own.k11c;
	}
	return SpawnRecipe(R, nullptr, nullptr) != 0;
}

bool AEIParticles::SpawnFireBlast(const ei::Vec3& AtEI, float Size)
{
	return SpawnSpell(0x2002, AtEI, Size, 1.0f, 60);
}

int32 AEIParticles::SpawnSpellAged(int32 Type, const ei::Vec3& AtEI, float Size, float K118, int32 LifeTicks, int32 AgeTicks)
{
	FEIFxRecipe R;
	R.Type = Type;
	R.Size = Size;
	R.At = R.Ofs = R.Wp = AtEI;
	R.K118 = K118;
	R.Life = LifeTicks;
	R.bSpell = true;
	const int32 Age = FMath::Max(0, AgeTicks);
	const int32 Id = SpawnRecipe(R, nullptr, nullptr, float(Age) * TickSeconds);
	if (FEffect* Made = Id ? EffectById(Id) : nullptr) Made->Born = Ticks - Age;
	return Id;
}

bool AEIParticles::SetEffectAge(int32 Id, int32 AgeTicks)
{
	FEffect* Made = Id ? EffectById(Id) : nullptr;
	if (!Made) return false;
	Made->Born = Ticks - FMath::Max(0, AgeTicks);
	return true;
}

bool AEIParticles::EffectAge(int32 Id, int32& OutAge, int32& OutLeft) const
{
	for (const FEffect& F : Effects)
	{
		if (F.Id != Id) continue;
		OutAge = Ticks - F.Born;
		OutLeft = F.StopTick > 0 ? FMath::Max(0, F.StopTick - Ticks) : 0;
		return true;
	}
	return false;
}

int32 AEIParticles::LiveOrderMarks() const
{
	int32 N = 0;
	for (const FEffect& F : Effects) N += F.Emitter.type == 0x2039 || F.Emitter.type == 0x203a || F.Emitter.type == 0x203b ? 1 : 0;
	return N;
}

int32 AEIParticles::OrderMarkHeights(int32 Type, float X, float Y, float Radius, float& Lo, float& Hi, int32& MinAlpha) const
{
	int32 N = 0;
	Lo = 1e9f;
	Hi = -1e9f;
	MinAlpha = 255;
	for (const FEffect& F : Effects)
	{
		if (F.Emitter.type != Type) continue;
		for (const ei::fx::Particle& P : F.Emitter.parts)
		{
			if ((P.pos.x - X) * (P.pos.x - X) + (P.pos.y - Y) * (P.pos.y - Y) > Radius * Radius) continue;
			++N;
			Lo = FMath::Min(Lo, P.pos.z);
			Hi = FMath::Max(Hi, P.pos.z);
			MinAlpha = FMath::Min(MinAlpha, int32(P.color >> 24));
		}
	}
	return N;
}

void AEIParticles::ForEachOrderMarkParticle(int32 Type, TFunctionRef<void(const ei::Vec3&)> Visit) const
{
	for (const FEffect& F : Effects)
	{
		if (F.Emitter.type != Type) continue;
		for (const ei::fx::Particle& P : F.Emitter.parts) Visit(P.pos);
	}
}

bool AEIParticles::LastOrderMarkAt(int32 Type, ei::Vec3& At) const
{
	for (int32 I = Effects.Num() - 1; I >= 0; --I)
	{
		if (Effects[I].Emitter.type == Type)
		{
			At = Effects[I].Emitter.wp;
			return true;
		}
	}
	return false;
}

int32 AEIParticles::SpawnOrderMark(int32 Type, const ei::Vec3& AtEI, float K118, const std::vector<ei::Vec3>& Path)
{
	if (Type != 0x2039 && Type != 0x203a && Type != 0x203b)
	{
		return 0;
	}
	FEffect F;
	F.At = AtEI;
	F.Emitter.ofs = AtEI;
	F.Emitter.wp = AtEI;
	if (!Add(MoveTemp(F), Type, 1.0f))
	{
		return 0;
	}
	// The options after create (Add keeps a k118 of 0 as the type's own).
	FEffect& Made = Effects.Last();
	// Depth tested as in the original: hidden behind what stands in front (GitHub #129). The remake option
	// path_through (drawn over everything) is retired; a stored value of it is not read, as every options file
	// holds its old default 1. The dots and the target mark lie on the walked surface (a bridge deck, not the
	// ground beneath it); under the water they are hidden, as in the original.
	Made.Emitter.through = false;
	Made.Emitter.pathHasSurfaceHeights = true;
	ThroughMarks += Made.Emitter.through ? 1 : 0;
	if (Type == 0x2039)
	{
		Made.Emitter.k118 = K118;
		Made.Emitter.k11c = float(int32(Path.size()) - 1);
		Made.Emitter.path = Path;
	}
	++OrderMarks;
	// prime_order_mark: while paused the mark emits and takes its first alpha
	// at once and is drawn (no other effect or clock advances).
	if (GetWorld()->IsPaused())
	{
		BindGround();
		Made.Emitter.ground = Ground;
		Made.Emitter.water = Water;
		ei::fx::update(Made.Emitter, Made.At);
		ei::fx::update(Made.Emitter, Made.At);
		Made.Emitter.ground = nullptr;
		Made.Emitter.water = nullptr;
		++PrimedMarks;
		const int32 Id = Made.Id;
		Draw(1.0f);
		return Id;
	}
	return Made.Id;
}

bool AEIParticles::RemoveEffect(int32 Id)
{
	const int32 I = Effects.IndexOfByPredicate([Id](const FEffect& F) { return F.Id == Id; });
	if (I == INDEX_NONE)
	{
		return false;
	}
	Effects.RemoveAt(I);
	EIArenaHooks::FxChanged(this, Id, 3, {}, 0.0f, 0, nullptr);
	return true;
}

void AEIParticles::FinishArenaOwner(const FEIArenaFxOwner& BirthOwner)
{
    if(!BirthOwner.HasIdentity())return;
    for(auto& F:Effects){
        if(!F.ArenaOwner.Matches(BirthOwner)||F.Emitter.type==0x204d)continue;
        // Source spawn bounds one-shots by default; script sources explicitly
        // clear that bound. Native StopTick alone loses this birth distinction.
        if(ei::fx::oneShot(F.Emitter.type)&&(!F.bPersistentScript||F.StopTick>0))continue;
        ei::fx::stop(F.Emitter);
        // Source until calls delete (mark+stop), not a hard particle clear.
        // StopTick also retains an exhausted native emitter until this tick.
        const int32 Until=Ticks+24;
        F.StopTick=F.StopTick>0?FMath::Min(F.StopTick,Until):Until;
    }
}

void AEIParticles::RetireArenaOwner(const FEIArenaFxOwner& BirthOwner)
{
    if(!BirthOwner.HasIdentity())return;
    TSet<int32> Removed;
    Effects.RemoveAll([&](const FEffect& F){if(!F.ArenaOwner.Matches(BirthOwner))return false;Removed.Add(F.Id);return true;});
    for(auto It=Wisps.CreateIterator();It;++It)if(Removed.Contains(It.Value()))It.RemoveCurrent();
    bool RemovedHaze=false;
    for(int32 I=Hazes.Num()-1;I>=0;--I){
        auto Q=Hazes[I].Get();const TObjectKey<UStaticMeshComponent> Key(Q);auto Birth=HazeOwners.Find(Key);
        if(Birth&&Birth->Matches(BirthOwner)){if(Q)Q->DestroyComponent();HazeOwners.Remove(Key);Hazes.RemoveAt(I);RemovedHaze=true;}
    }
    if(Removed.IsEmpty()&&!RemovedHaze)return;
    // Clear cached instances/lights even while paused or without a camera.
    // A live view is then redrawn from the untouched foreign emitters.
    for(auto& Group:Groups)if(IsValid(Group.Mesh))Group.Mesh->ClearInstances();
    for(auto& Slot:SpellSlots)if(IsValid(Slot.Value))Slot.Value->SetVisibility(false);
    SpellSlots.Reset();SpellLights=0;DrawnEffects=0;DrawnParticles=0;LiveParticles=0;
    for(const auto& F:Effects)for(const auto& P:F.Emitter.parts)LiveParticles+=!P.dead;
    Draw(FMath::Clamp(Accumulator/TickSeconds,0.f,1.f));
}

void AEIParticles::BindGround()
{
	if (Ground)
	{
		return;
	}
	TWeakObjectPtr<AEIMapActor> Map;
	for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
	{
		Map = *It;
		break;
	}
	Ground = [this, Map](float X, float Y) { if (auto Board=EIArenaHooks::MapAt(this,X,Y)) return Board->HeightAtEI(X,Y); return Map.IsValid() ? Map->HeightAtEI(X, Y) : 0.0f; };
	Water = [this, Map](float X, float Y) { if (auto Board=EIArenaHooks::MapAt(this,X,Y)) return Board->WaterLevelAtEI(X,Y); return Map.IsValid() ? Map->WaterLevelAtEI(X, Y) : -INFINITY; };
}

bool AEIParticles::PlaceEffect(int32 Id, const ei::Vec3& AtEI)
{
	FEffect* F = EffectById(Id);
	if (!F || F->Follow.IsValid() || F->Carrier.IsValid() || F->Emitter.hasCarrier)
	{
		return false;
	}
	F->At = AtEI;
	F->Emitter.ofs = AtEI;
	EIArenaHooks::FxChanged(this, Id, 6, AtEI, 0.0f, 0, nullptr);
	return true;
}

bool AEIParticles::SpawnOnOwn(int32 Type, AActor* Carrier, float Size, int32 LifeTicks, int32 Prewarm)
{
	ei::fx::Emitter Own;
	if (Carrier && ei::effectdata::IsDataId(Type))
	{
		for (const auto& Pair : EIMods::Current().effects)
			if (Pair.second->id == Type)
			{
				FEIFxRecipe Data;
				Data.Type = Type;
				Data.Size = Size;
				Data.Bone = Pair.second->part;
				Data.Life = LifeTicks;
				Data.Prewarm = FMath::Clamp(Prewarm,0,30);
				Data.bSpell = true;
				return SpawnRecipe(Data, Carrier, nullptr) != 0;
			}
		return false;
	}
	if (!Carrier || !ei::fx::create(Own, Type, 1u))
	{
		return false;
	}
	if (Own.k128 != 0.0f && Size != Own.k128)
	{
		ei::fx::scale(Own, Size / Own.k128);
	}
	FEIFxRecipe R;
	R.Type = Type;
	R.Size = Size;
	R.Bone = (Own.flags & ei::fx::FromBone) != 0 ? Own.bone : INDEX_NONE;
	R.K118 = Own.k118;
	R.K11C = Own.k11c;
	R.Life = LifeTicks;
	// The prewarm updates at the carrier's point now; the shakes they ask for are dropped.
	R.Prewarm = Prewarm;
	R.bClearShakes = true;
	return SpawnRecipe(R, Carrier, nullptr) != 0;
}

int32 AEIParticles::DefaultBone(int32 Type)
{
	ei::fx::Emitter E;
	return ei::fx::create(E, Type, 1u) ? E.bone : 0;
}

int32 AEIParticles::SpawnDeployGuide(const ei::Vec3& AtEI, float Size, const ei::Vec3& HalfEI)
{
	using Guide = ei::arena::ui::DeployGuide;
	FEffect F;
	F.At = AtEI;
	F.bRooted = true;
	F.bPersistentScript = true;
	F.Emitter.ofs = AtEI;
	F.Emitter.wp = AtEI;
	F.Emitter.v130 = HalfEI;
	if (!Add(MoveTemp(F), 0x2010, Size)) return 0;
	FEffect& Made = Effects.Last();
	// The original atlas and animation, a low rise and slower frames. No lights, sound or damage.
	Made.Emitter.d8 = Guide::MaxParticles;
	Made.Emitter.e4 = Guide::EmitEvery;
	Made.Emitter.a110 = float(Guide::Rise);
	Made.Emitter.m114 = float(Guide::Damping);
	Prewarm(Made, Guide::PrewarmTicks);
	return Made.Id;
}

float AEIParticles::ExitShown(int32 Exit) const
{
	// GH-314: the local seat's rule (AEICampaignViewController::FieldExitShown); without a campaign seat (a menu or
	// test world), the story's rule on this world.
	if (const auto* Seat = Cast<AEICampaignViewController>(GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
		return float(Seat->FieldExitShown(Exit));
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	return Day && !EILmp::ExitOpen(this, Day->Zone, Exit) ? 1.0f : 0.0f;
}

int32 AEIParticles::SpawnZoneExit(const ei::Vec3& AtEI, float HalfX, float HalfY, int32 ExitIndex)
{
	FEffect F;
	F.At = AtEI;
	F.bPersistentScript = true;
	F.Emitter.ofs = AtEI;
	F.Emitter.wp = AtEI;
	F.Emitter.k118 = HalfX;
	F.Emitter.k11c = HalfY;
	if (!Add(MoveTemp(F), 0x2038, 1.0f)) return 0;
	FEffect& Made = Effects.Last();
	Made.Emitter.k120 = 1.0f;
	Made.Emitter.k124 = 0.0f;
	Made.Emitter.v130 = {ExitShown(ExitIndex), 0.0f, 0.0f};
	Prewarm(Made, 20);
	ZoneExits.Add({Made.Id, ExitIndex});
	return Made.Id;
}

void AEIParticles::Prewarm(FEffect& Made, int32 Steps, bool bShow)
{
	// GitHub #320: the prewarm runs the emitter's ticks with the ground bound, as a frame's tick does (Godot's
	// spawn prewarm reads its ground too). Unbound, a star stood at the ground of height 0, under a zone's terrain:
	// after a load made while paused the exit's stars were missing until the game ran, and the new ones rising then
	// looked like a first visit's fade-in.
	BindGround();
	Made.Emitter.ground = Ground;
	Made.Emitter.water = Water;
	for (int32 I = 0; I < Steps; ++I) ei::fx::update(Made.Emitter, Made.At);
	Made.Emitter.ground = nullptr;
	Made.Emitter.water = nullptr;
	// While paused no tick draws them: the prewarmed particles show at once (prime_order_mark does the same).
	if (bShow) ShowIfPaused();
}

void AEIParticles::ShowIfPaused()
{
	if (GetWorld() && GetWorld()->IsPaused()) Draw(1.0f);
}

int32 AEIParticles::SpawnLasting(int32 Type, const ei::Vec3& AtEI, float Size)
{
	const int32 Id = SpawnAt(Type, AtEI, Size);
	if (FEffect* Made = Id ? EffectById(Id) : nullptr) Prewarm(*Made, LastingPrewarmTicks, false);
	return Id;
}

int32 AEIParticles::SpawnAged(const FEIFxRecipe& R, int32 AgeTicks)
{
	const int32 Age = FMath::Max(0, AgeTicks);
	const int32 Id = SpawnRecipe(R, nullptr, nullptr);
	FEffect* Made = Id ? EffectById(Id) : nullptr;
	if (!Made || Age == 0) return Id;
	// The ticks it ran before the save, as a frame's ticks run them (the zone's ground bound); an effect whose
	// emission and particles are all over by then is not made.
	BindGround();
	Made->Emitter.ground = Ground;
	Made->Emitter.water = Water;
	bool bAlive = true;
	for (int32 I = 0; I < Age && bAlive; ++I) bAlive = ei::fx::update(Made->Emitter, Made->Emitter.hasCarrier ? &Made->At : nullptr);
	Made->Emitter.ground = nullptr;
	Made->Emitter.water = nullptr;
	if (!bAlive)
	{
		RemoveEffect(Id);
		return 0;
	}
	Made->Born = Ticks - Age;
	ShowIfPaused();
	return Id;
}

int32 AEIParticles::DeployGuideParticles(int32 Id) const
{
	const FEffect* Found = Effects.FindByPredicate([Id](const FEffect& E) { return E.Id == Id; });
	return Found ? int32(Found->Emitter.parts.size()) : 0;
}

bool AEIParticles::SpawnWall(const ei::Vec3& AtEI, float Size, float K118, const ei::Vec3& HalfEI, int32 LifeTicks, int32 AgeTicks)
{
	FEIFxRecipe R;
	R.Type = 0x2010;
	R.Size = Size;
	R.At = R.Ofs = R.Wp = AtEI;
	R.V130 = HalfEI;
	R.K118 = K118;
	R.Life = LifeTicks;
	R.bSpell = true;
	return (AgeTicks > 0 ? SpawnAged(R, AgeTicks) : SpawnRecipe(R, nullptr, nullptr)) != 0;
}

void AEIParticles::MarkSpell(int32 Id)
{
	for (FEffect& F : Effects) if (F.Id == Id) { F.bSpell = true; return; }
}

bool AEIParticles::FogHides(const FEffect& F) const
{
	// AUD-dcf2a6d: a hidden carrier (a script's HideObject, a replica its seat's fog hides) takes its sprites with it,
	// as the spell lights already did (Godot omits both); before, only its fog verdict hid the sprites.
	if (F.Carrier.IsValid() && F.Carrier->IsHidden()) return true;
	if (const AEIUnit* Unit = Cast<AEIUnit>(F.Carrier.Get())) return Unit->FogDrawnOut();
	if (F.Carrier.IsValid()) return false;  // a replica is hidden by its own fog verdict (Tick's IsHidden)
	if (const AEIUnit* Body = F.Follow.IsValid() ? Cast<AEIUnit>(F.Follow->GetOwner()) : nullptr) return Body->FogDrawnOut();
	if (!F.bSpell) return false;
	const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(this);
	return Fog && !Fog->PointSeen(EIUnreal::ToUnreal(F.Emitter.wp));
}

bool AEIParticles::AddWisp(AEIUnit* Unit)
{
	FVector Point, Origin, Extent;
	// AUD-69e80ab: a Wisp's stars count only while they still emit; its death stops them (the emitter drains while
	// the actor stays registered), so the same actor alive again gets new stars, as Godot's lifecycle replaces them.
	if (const int32* Had = Unit ? Wisps.Find(Unit) : nullptr)
	{
		const FEffect* Stars = EffectById(*Had);
		if (Stars && (Stars->Emitter.flags & ei::fx::Emit)) return false;
		Wisps.Remove(Unit);
	}
	if (!Unit || !Unit->IsAlive() || !Unit->BonePoint(0, Point))
	{
		return false;
	}
	// Selector 0: the whole figure's centre, above the body point.
	Unit->GetActorBounds(true, Origin, Extent);
	if (!SpawnOn(0x204d, Unit, 0, {0.0f, 0.0f, float((Origin.Z - Point.Z) / 100.0)}, 0.05f, 0.0f, 0.0f))
	{
		return false;
	}
	Wisps.Add(Unit, Effects.Last().Id);
	return true;
}

void AEIParticles::ScanWisps()
{
	// _sync_creature_fx: new willowisps get their stars; a dead one's stars
	// stop by themselves (carrierDead); removed units leave the registry.
	for (auto It = Wisps.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (It->Figure && It->IsAlive() && It->Figure->Template().Equals(TEXT("unmowi"), ESearchCase::IgnoreCase))
		{
			AddWisp(*It);
		}
	}
}

bool AEIParticles::CarrierGeometry(AActor* Unit, int32 Bone, ei::fx::Emitter& E, FVector& OutPoint)
{
	if (!ParticleCarrierPoint(Unit, E.type, Bone, OutPoint))
	{
		return false;
	}
	BodyGeometry(*Unit, OutPoint, E);
	return true;
}

void AEIParticles::BodyGeometry(const AActor& Body, const FVector& Point, ei::fx::Emitter& E)
{
	// The centre's height above the carrier point, half the box diagonal, its height.
	FVector Origin, Extent;
	EIUnitView::BodyBox(&Body, Origin, Extent);  // one body box for a unit and a guest's replica (CL-554)
	E.carrierCentre = float((Origin.Z - Point.Z) / 100.0);
	E.carrierRadius = FMath::Max(0.1f, float(Extent.Size() / 100.0));
	E.carrierHeight = FMath::Max(0.1f, float(Extent.Z * 2.0 / 100.0));
}

bool AEIParticles::SpawnOn(int32 Type, AActor* Carrier, int32 Bone, const ei::Vec3& OfsEI, float Size, float K118, float K11C, int32 LifeTicks,
	float AgeSeconds)
{
	if (!Carrier)
	{
		return false;
	}
	FEIFxRecipe R;
	R.Type = Type;
	R.Size = Size;
	R.Ofs = OfsEI;
	R.K118 = K118;
	R.K11C = K11C;
	R.Bone = Bone;
	R.Life = LifeTicks;
	return SpawnRecipe(R, Carrier, nullptr, AgeSeconds) != 0;
}

int32 AEIParticles::SpawnRecipe(const FEIFxRecipe& R, AActor* Carrier, USceneComponent* Follow, float AgeSeconds)
{
	FEffect F;
	F.bPersistentScript = R.bPersistent;
	F.bRooted = R.bRooted;
	F.bSpell = R.bSpell;
	F.StopTick = R.Life > 0 ? Ticks + R.Life : 0;
	F.Emitter.v130 = R.V130;
	F.Emitter.k118 = R.K118;
	F.Emitter.k11c = R.K11C;
	F.Emitter.bone = R.Bone;
	if (Carrier)
	{
		// On the carrier's bone point (or its feet) + ofs while the emitter holds it.
		FVector Point;
		F.Emitter.type = R.Type;
		if (!CarrierGeometry(Carrier, R.Bone, F.Emitter, Point))
		{
			return 0;
		}
		F.Carrier = Carrier;
		const ei::Vec3 P = EIUnreal::ToEI(Point);
		F.At = {P.x + R.Ofs.x, P.y + R.Ofs.y, P.z + R.Ofs.z};
		F.Emitter.ofs = R.Ofs;
		F.Emitter.wp = F.At;
	}
	else if (Follow)
	{
		F.Follow = Follow;
		if (R.bFitOwner && Follow->GetOwner()) BodyGeometry(*Follow->GetOwner(), Follow->GetComponentLocation(), F.Emitter);
		F.At = EIUnreal::ToEI(Follow->GetComponentLocation());
		F.Emitter.ofs = R.Ofs;
		F.Emitter.wp = F.At;
	}
	else
	{
		F.At = R.At;
		F.Emitter.ofs = R.Ofs;
		F.Emitter.wp = R.Wp;
	}
	if (!Add(MoveTemp(F), R.Type, R.Size, &R))
	{
		return 0;
	}
	FEffect& Made = Effects.Last();
	// A late-heard effect (a guest's hit feedback): the ticks it missed, as it would have run on the carrier.
	for (int32 I = 0, Missed = FMath::FloorToInt(FMath::Max(0.0f, AgeSeconds) / TickSeconds); I < Missed; ++I)
		if (!(Made.DataSource ? TickData(Made, Made.At) :
			ei::fx::update(Made.Emitter, Made.Emitter.hasCarrier ? &Made.At : nullptr)))
		{
			Effects.Pop();
			return 0;
		}
	for (int32 I = 0; I < R.Prewarm; ++I)
	{
		if (Made.DataSource) TickData(Made, Made.At);
		else ei::fx::update(Made.Emitter, Made.Emitter.hasCarrier ? &Made.At : nullptr);
		++PrewarmUpdates;
	}
	if (R.bClearShakes)
	{
		Made.Emitter.shakes.clear();
	}
	return Made.Id;
}

int32 AEIParticles::SpawnFollow(int32 Type, USceneComponent* Follow, float Size, int32 LifeTicks, bool bFitOwner)
{
	if (!Follow)
	{
		return 0;
	}
	FEIFxRecipe R;
	R.Type = Type;
	R.Size = Size;
	R.Life = LifeTicks;
	R.bFitOwner = bFitOwner;
	return SpawnRecipe(R, nullptr, Follow);
}

void AEIParticles::Release(int32 Id)
{
	for (FEffect& F : Effects)
	{
		if (F.Id == Id)
		{
			if (F.Follow.IsValid())
			{
				F.At = EIUnreal::ToEI(F.Follow->GetComponentLocation());
			}
			ei::fx::stop(F.Emitter);
			ei::fx::attach(F.Emitter, false);
			F.Follow = nullptr;
			EIArenaHooks::FxChanged(this, Id, 1, {}, 0.0f, 0, nullptr);
			return;
		}
	}
}

AEIParticles::FEffect* AEIParticles::EffectById(int32 Id)
{
	for (FEffect& F : Effects)
	{
		if (F.Id == Id)
		{
			return &F;
		}
	}
	return nullptr;
}

const ei::effectdata::ParticleSource* AEIParticles::DataByName(const std::string& Name) const
{
	for (const auto& Effect : Effects)
		if (Effect.DataSource && Effect.DataSource->data.record->name == Name) return Effect.DataSource.get();
	return nullptr;
}

ei::effectdata::ParticleSource* AEIParticles::DataEffect(int32 Id)
{
	FEffect* F = EffectById(Id);
	return F ? F->DataSource.get() : nullptr;
}

int32 AEIParticles::ScriptType(const std::string& Name)
{
	const int32 Original = ei::fx::typeByName(Name);
	if (Original) return Original;
	const auto& Records = EIMods::Current().effects;
	const auto It = Records.find(TCHAR_TO_UTF8(*EIMods::ToF(Name).ToLower()));
	return It == Records.end() ? 0 : It->second->id;
}

bool AEIParticles::StartData(FEffect& F, int32 Type, float Size)
{
	const auto& Mounted = EIMods::Current();
	const auto It = std::find_if(Mounted.effects.begin(), Mounted.effects.end(),
		[Type](const auto& Pair){ return Pair.second->id == Type; });
	if (It == Mounted.effects.end() || !(Size > 0) || !FMath::IsFinite(Size)) return false;
	// Bound simultaneous simulation and sprite buffers across all data sources.
	int32 Remaining = 65536;
	for (const auto& Effect : Effects)
		if (Effect.DataSource) Remaining -= Effect.DataSource->maxParticles;
	if (Remaining <= 0) return false;
	const auto& Record = *It->second;
	auto& E = F.Emitter;
	E.type = Type;
	E.texture = Record.texture;
	E.additive = Record.additive;
	E.bone = Record.part;
	E.k128 = Size;
	uint32 SourceSeed = Seed | 1u;
#if !UE_BUILD_SHIPPING
	// A visual regression can replay the same cosmetic draws independently of
	// unrelated sources created earlier on each seat. Gameplay RNG is separate.
	static const uint32 ProbeSeed = [] {
		uint32 Value = 0;
		FParse::Value(FCommandLine::Get(), TEXT("EIDataParticleSeed="), Value);
		return Value;
	}();
	if (ProbeSeed) SourceSeed = ProbeSeed;
#endif
	F.DataSource = std::make_shared<ei::effectdata::ParticleSource>(It->second, SourceSeed, F.At);
	auto& Source = *F.DataSource;
	Source.maxParticles = FMath::Min(Source.maxParticles, Remaining);
	Source.Resize(Size);
	if (F.bSpell && !F.bPersistentScript)
	{
		Source.alpha = E.k118;
		Source.typeParam = E.k11c;
	}
	Source.attached = F.Carrier.IsValid() || F.Follow.IsValid();
	if (F.bPersistentScript && Record.scriptLifetime > 0)
		F.StopTick = Ticks + FMath::Min(Record.scriptLifetime, MAX_int32 - Ticks);
	if (!Record.script.empty())
	{
		if (!CosmeticVm || CosmeticRevision != EIMods::MountRevision())
		{
			CosmeticRevision = EIMods::MountRevision();
			CosmeticVm = std::make_shared<ei::effectdata::CosmeticLua>([this](const std::string& Error) {
				++HookErrors;
				UE_LOG(LogTemp, Warning, TEXT("Effect Lua: %s"), UTF8_TO_TCHAR(Error.c_str()));
			});
			for (const auto& Script : Mounted.effectScripts) CosmeticVm->Load(Script.first, Script.second);
		}
		Source.hooks = CosmeticVm->Attach(TCHAR_TO_UTF8(*EIMods::ToF(Record.script).ToLower()));
	}
	Source.windDirection = WorldWind;
	Source.windStrength = WindStrength;
	Source.Spawned();
	return true;
}

bool AEIParticles::TickData(FEffect& F, const ei::Vec3& Point)
{
	auto& Source = *F.DataSource;
	auto& E = F.Emitter;
	if (!(E.flags & ei::fx::Emit)) Source.Stop();
	Source.windDirection = E.wind;
	Source.windStrength = E.windS;
	Source.carrier.unit = F.Carrier.IsValid();
	Source.carrier.dead = E.carrierDead;
	Source.carrier.radius = Source.carrier.boundsRadius = Source.carrier.unitRadius = E.carrierRadius;
	Source.carrier.z = E.carrierCentre;
	const int32 Before = CosmeticVm ? CosmeticVm->BudgetLeft() : 0;
	Source.data.ground = Ground;
	const bool bAlive = Source.Tick(Point);
	Source.data.ground = nullptr;
	if (CosmeticVm && HookCalls < MAX_int32 - 2000) HookCalls += Before - CosmeticVm->BudgetLeft();
	Source.CopySprites(E.parts);
	if (F.CastHandle && !E.parts.empty())
	{
		auto& Peak = PeakCastParticles.FindOrAdd(EIMods::ToF(Source.data.record->name).ToLower());
		Peak = FMath::Max(Peak,int32(E.parts.size()));
	}
	E.wp = Point;
	if (!Source.emitting) E.flags &= ~ei::fx::Emit;
	if (Source.data.ended) F.bPersistentScript = false;
	return bAlive;
}

int32 AEIParticles::OwnedParticles(bool bIncludeLooks) const
{
	int32 Count = 0;
	for (const auto& Effect : Effects) if (Effect.CastHandle && (bIncludeLooks || Effect.bCastOwned)) ++Count;
	return Count;
}

void AEIParticles::ControlCastParticle(int32 Handle, int32 Part, const FString& Key, const FVector& Value)
{
	if (Value.ContainsNaN()) return;
	for (auto& F : Effects)
	{
		if (F.CastHandle != Handle || !F.bCastOwned) continue;
		if (Part == EISpellScriptCue::Velocity)
		{
			F.MoveStep = EIUnreal::ToEI(Value);
			F.MoveTicks = Value.IsZero() ? 0 : MAX_int32;
		}
		else if (F.DataSource)
		{
			const std::string Name = TCHAR_TO_UTF8(*Key);
			if (Part == EISpellScriptCue::Fire)
			{
				if (Value.X >= 1 && Value.X <= 16777216) F.DataSource->FireEvent(Name,int32(Value.X));
			}
			else F.DataSource->SetInput(Name,{float(Value.X),float(Value.Y),float(Value.Z)},Part == EISpellScriptCue::Vector);
		}
		return;
	}
}

void AEIParticles::DropCastParticle(int32 Handle)
{
	for (auto& Effect : Effects)
		if (Effect.CastHandle == Handle)
		{
			Effect.CastHandle = 0;
			Effect.FlightStep = 0;
			StopEffect(Effect.Id);
			return;
		}
}

void AEIParticles::CastParticle(const FString& Name, int32 Handle, const FVector& Origin, const FVector& Params,
	const FVector& Velocity, AActor* Carrier, int32 Part)
{
	const bool bMissile = Part == EISpellScriptCue::Missile;
	FEIFxRecipe R;
	R.Type = ScriptType(TCHAR_TO_UTF8(*Name));
	if (!R.Type || Params.X <= 0 || Params.X > 10000 || Origin.ContainsNaN() || Params.ContainsNaN() || Velocity.ContainsNaN()) return;
	R.Size = float(Params.X);
	R.K118 = bMissile ? 1.f : float(Params.Y);
	R.K11C = float(Params.Z);
	R.At = R.Ofs = R.Wp = EIUnreal::ToEI(Origin);
	R.bSpell = true;
	if (ei::effectdata::IsDataId(R.Type))
	{
		for (const auto& Pair : EIMods::Current().effects)
			if (Pair.second->id == R.Type)
			{
				R.Bone = Pair.second->part;
				R.Life = Pair.second->oneShot;
				break;
			}
	}
	DropCastParticle(Handle);
	const int32 Local = SpawnRecipe(R, bMissile ? nullptr : Carrier, nullptr);
	if (FEffect* Made = Local ? EffectById(Local) : nullptr)
	{
		if (Part != EISpellScriptCue::FreeParticle) Made->CastHandle = Handle;
		Made->bCastOwned = Part == EISpellScriptCue::Particle;
		if (Carrier && Made->DataSource && Made->bCastOwned) ++AttachedCasts;
		if (bMissile)
		{
			Made->Aim = Carrier;
			Made->AimPoint = Velocity;
			Made->FlightStep = float(Params.Y);
		}
		else if (!Velocity.IsZero())
		{
			Made->MoveStep = EIUnreal::ToEI(Velocity);
			Made->MoveTicks = MAX_int32;
		}
	}
}

int32 AEIParticles::SpawnScript(int32 Type, const ei::Vec3& AtEI, float Size, bool bSpell)
{
	FEIFxRecipe R;
	R.Type = Type;
	R.Size = Size;
	R.At = R.Ofs = R.Wp = AtEI;
	R.bPersistent = true;
	R.bSpell = bSpell;
	return Type != 0 ? SpawnRecipe(R, nullptr, nullptr) : 0;
}

bool AEIParticles::HasEffect(int32 Id) const
{
	return const_cast<AEIParticles*>(this)->EffectById(Id) != nullptr;
}

bool AEIParticles::ResizeEffect(int32 Id, float Size)
{
	FEffect* F = EffectById(Id);
	if (!F || F->Emitter.k128 == 0.0f)
	{
		return false;
	}
	if (F->DataSource)
	{
		F->DataSource->Resize(Size);
		F->Emitter.k128 = F->DataSource->baseSize;
	}
	else ei::fx::scale(F->Emitter, Size / F->Emitter.k128);
	EIArenaHooks::FxChanged(this, Id, 4, {}, Size, 0, nullptr);
	return true;
}

bool AEIParticles::MoveEffect(int32 Id, const ei::Vec3& ToEI, int32 MoveTicks, const ei::Vec3* Resume, bool bExact)
{
	FEffect* F = EffectById(Id);
	if (!F || F->Follow.IsValid())
	{
		return false;
	}
	// From e.ofs: the point itself, or the offset from a carrier.
	const bool bHeld = F->Carrier.IsValid() || F->Emitter.hasCarrier;
	if (Resume) (bHeld ? F->Emitter.ofs : F->At) = *Resume;
	if (bExact && MoveTicks <= 0)
	{
		F->MoveTicks = 0;
		return true;
	}
	F->MoveStep = ei::fx::moveStep(bHeld ? F->Emitter.ofs : F->At, ToEI, MoveTicks, F->MoveTicks);
	EIArenaHooks::FxChanged(this, Id, 5, ToEI, 0.0f, MoveTicks, nullptr);
	return true;
}

bool AEIParticles::EffectMotion(int32 Id, ei::Vec3& AtEI, int32& MoveTicks, bool bAllowOffset) const
{
	const FEffect* F = const_cast<AEIParticles*>(this)->EffectById(Id);
	if (!F || F->Follow.IsValid()) return false;
	const bool bHeld = F->Carrier.IsValid() || F->Emitter.hasCarrier;
	if (bHeld && !bAllowOffset) return false;
	AtEI = bHeld ? F->Emitter.ofs : F->At;
	MoveTicks = F->MoveTicks;
	return true;
}

void AEIParticles::StopEffect(int32 Id)
{
	// ParticleFx.delete: the emission stops; a carrier still holds the rest.
	if (FEffect* F = EffectById(Id))
	{
		ei::fx::stop(F->Emitter);
		if (F->DataSource) F->bPersistentScript = false;
		F->MoveTicks = 0;
		EIArenaHooks::FxChanged(this, Id, 2, {}, 0.0f, 0, nullptr);
	}
}

bool AEIParticles::AttachEffect(int32 Id, AEIUnit* Unit)
{
	FEffect* F = EffectById(Id);
	FVector Point;
	if (!F || F->Follow.IsValid() || !CarrierGeometry(Unit, F->Emitter.bone, F->Emitter, Point))
	{
		return false;
	}
	F->Carrier = Unit;
	if (F->DataSource) F->DataSource->attached = true;
	F->Emitter.ofs = {};
	F->MoveTicks = 0;
	ei::fx::attach(F->Emitter, true);
	EIArenaHooks::FxChanged(this, Id, 7, {}, 0.0f, 0, Unit);
	return true;
}

int32 AEIParticles::EffectParticles(int32 Id) const
{
	for (const FEffect& F : Effects)
	{
		if (F.Id == Id)
		{
			int32 N = 0;
			for (const ei::fx::Particle& P : F.Emitter.parts)
			{
				N += P.dead ? 0 : 1;
			}
			return N;
		}
	}
	return 0;
}

int32 AEIParticles::AttachedVisibleParticles(int32 Type, const USceneComponent* Component) const
{
	int32 Count = 0;
	for (const FEffect& Effect : Effects)
	{
		if (Component && Effect.Emitter.type == Type && (Effect.Follow.Get() == Component
			|| (Effect.Carrier.IsValid() && Effect.Carrier->GetRootComponent() == Component)))
		{
			for (const ei::fx::Particle& Particle : Effect.Emitter.parts)
			{
				const ei::fx::Sprite Sprite = ei::fx::sprite(Particle, 1.0f);
				Count += Sprite.halfExtent > 0.0f && Sprite.a > 0.0f ? 1 : 0;
			}
		}
	}
	return Count;
}

bool AEIParticles::Add(FEffect&& F, int32 Type, float Size, const FEIFxRecipe* Made)
{
	// Online autochess: a guest's own copy of a host effect is off while its room fights; the host's arrives instead.
	const AEIUnit* Holder = Cast<AEIUnit>(F.Carrier.Get());
	if (!Holder && F.Follow.IsValid()) Holder = Cast<AEIUnit>(F.Follow->GetOwner());
	if (!EIArenaHooks::FxLocal(this, Type, Holder, F.At.x, F.At.y, F.bRooted))
	{
		return false;
	}
	FEIFxRecipe Recipe;
	Recipe.Type = Type;
	Recipe.Size = Size;
	Recipe.At = F.At;
	Recipe.Ofs = F.Emitter.ofs;
	Recipe.Wp = F.Emitter.wp;
	Recipe.V130 = F.Emitter.v130;
	Recipe.K118 = F.Emitter.k118;
	Recipe.K11C = F.Emitter.k11c;
	Recipe.Bone = F.Emitter.bone;
	Recipe.Life = F.StopTick > 0 ? F.StopTick - Ticks : 0;
	Recipe.bPersistent = F.bPersistentScript;
	Recipe.bRooted = F.bRooted;
	Recipe.bSpell = F.bSpell;
	if (Made)
	{
		Recipe.bFitOwner = Made->bFitOwner;
		Recipe.bClearShakes = Made->bClearShakes;
		Recipe.Prewarm = Made->Prewarm;
	}
    if(EIArenaHooks::IsArena(this)){
        const AEIUnit* Carrier=Cast<AEIUnit>(F.Carrier.Get());
        if(!Carrier&&F.Follow.IsValid())Carrier=Cast<AEIUnit>(F.Follow->GetOwner());
        F.ArenaOwner=EIArenaFx::Capture(this,F.At,Carrier);
        if(!F.ArenaOwner.IsLive())return false;
    }
	// ParticleFx.spawn: create, scale to the size, then the options and the place.
	const ei::fx::Emitter Placed = F.Emitter;
	Seed = Seed * 1664525u + 1013904223u;
	if (ei::effectdata::IsDataId(Type))
	{
		if (!StartData(F, Type, Size)) return false;
	}
	else if (!ei::fx::create(F.Emitter, Type, Seed | 1u))
	{
		return false;
	}
	if (!F.DataSource && F.Emitter.k128 != 0.0f && Size != F.Emitter.k128)
	{
		ei::fx::scale(F.Emitter, Size / F.Emitter.k128);
	}
	F.Emitter.ofs = Placed.ofs;
	F.Emitter.wp = Placed.wp;
	F.Emitter.v130 = Placed.v130;
	F.Emitter.carrierCentre = Placed.carrierCentre;
	F.Emitter.carrierRadius = Placed.carrierRadius;
	F.Emitter.carrierHeight = Placed.carrierHeight;
	if (F.Carrier.IsValid() || Placed.k118 != 0.0f || Placed.k11c != 0.0f)
	{
		F.Emitter.k118 = Placed.k118;
		F.Emitter.k11c = Placed.k11c;
	}
	if (F.Carrier.IsValid())
	{
		if (!F.DataSource) F.Emitter.bone = Placed.bone;
		ei::fx::attach(F.Emitter, true);
	}
	else if (F.Follow.IsValid())
	{
		ei::fx::attach(F.Emitter, true);
	}
	F.Emitter.wind = WorldWind;
	F.Emitter.windS = WindStrength;
	F.Group = GroupFor(F.Emitter, F.bRooted);
	if (F.Group < 0)
	{
		return false;
	}
	F.Id = NextId++;
	F.Born = Ticks;
	// _ground_marks on creation: FireBlast and LightningBlast scorch the ground
	// (a = b = k11c / size, strength min(k118 x 0.6, 1)); the blast shakes the camera.
	if (Type == 0x2002 || Type == 0x2030)
	{
		const ei::Vec3 P = F.Emitter.wp;
		const float Strength = FMath::Min(F.Emitter.k118 * 0.6f, 1.0f);
		const float Half = Type == 0x2002 ? F.Emitter.k11c : Size;
		if (AEIGroundMarks* Marks = AEIGroundMarks::FindAt(this,P.x,P.y))
		{
			Marks->AddScorch(P.x, P.y, Half, Half, ei::burn::scorchAngle(P.x, P.y), Strength);  // CL-551: the same turn on every seat
		}
		if (Type == 0x2030)
		{
			UEICameraShakeModifier::ShakeAt(this, P.x, P.y, Size, 2.0f, 0.25f);
		}
		// CL-549: a fire blast burns the grass under its scorch for the rest of the zone (both seats, this event).
		else if (AEIGrass* Grass = AEIGrass::Find(this))
		{
			Grass->Burn(ei::burn::blast(P.x, P.y, Half));
		}
	}
	else if (Type == 0x2010 && !F.bPersistentScript)
	{
		// FireWall: one long scorch along the wall (a = |v| + h, b = h).
		const ei::marks::ScorchShape S = ei::marks::wallScorch(F.Emitter.v130, Size);
		if (AEIGroundMarks* Marks = AEIGroundMarks::FindAt(this,F.Emitter.wp.x,F.Emitter.wp.y))
		{
			Marks->AddScorch(F.Emitter.wp.x, F.Emitter.wp.y, S.a, S.b, S.angle, FMath::Min(F.Emitter.k118 * 0.6f, 1.0f));
		}
		// CL-549: and burns the grass along it.
		if (AEIGrass* Grass = AEIGrass::Find(this))
		{
			Grass->Burn(ei::burn::wall(F.Emitter.wp.x, F.Emitter.wp.y, S));
		}
	}
	Effects.Add(MoveTemp(F));
	++Spawned;
	EICoopMenuDriver::CombatParticle(Type);
	LastRecipe = Recipe;
	EIArenaHooks::FxAdded(this, Effects.Last().Id, Recipe, Cast<AEIUnit>(Effects.Last().Carrier.Get()), Effects.Last().Follow.Get());
	return true;
}



FVector AEIParticles::EffectLocation(int32 Index) const
{
	return Effects.IsValidIndex(Index) ? EIUnreal::ToUnreal(Effects[Index].At) : FVector::ZeroVector;
}

namespace
{
// Load audit LDP: an effect atlas decoded at its first use in each level. It is kept across levels while it comes
// from the same archives under the same mod mount (EIMods::MountRevision), held so a freed archive cannot match.
// Sharper art resolves its picture as the upscale cache fills, so with it on each level decodes as before.
UTexture2D* EffectAtlas(const ei::GameData& Game, const std::string& Name)
{
	if (EIArtUpscale::Enabled()) return EIUnreal::MakeTexture(Game.loadImage(Name), true, true);
	struct FKept
	{
		UTexture2D* Texture = nullptr;
		std::shared_ptr<ei::ResArchive> Textures, Menus;
		uint64 Revision = 0;
	};
	static TMap<FString, FKept> Kept;
	const FString Key = FString(UTF8_TO_TCHAR(Name.c_str())).ToLower();
	const uint64 Revision = EIMods::MountRevision();
	if (FKept* Found = Kept.Find(Key))
	{
		if (Found->Texture && Found->Textures == Game.textures && Found->Menus == Game.menus && Found->Revision == Revision)
			return Found->Texture;
		if (Found->Texture) Found->Texture->RemoveFromRoot();
		Kept.Remove(Key);
	}
	UTexture2D* Texture = EIUnreal::MakeTexture(Game.loadImage(Name), true, true);
	if (Texture)
	{
		Texture->AddToRoot();
		Kept.Add(Key, {Texture, Game.textures, Game.menus, Revision});
	}
	return Texture;
}
}

int32 AEIParticles::GroupFor(const ei::fx::Emitter& E, bool bRooted)
{
	const FString Texture = UTF8_TO_TCHAR(E.texture.c_str());
	for (int32 I = 0; I < Groups.Num(); ++I)
	{
		if (Groups[I].bRooted == bRooted && Groups[I].Texture == Texture && Groups[I].bAdditive == E.additive && Groups[I].bThrough == (E.through && !E.additive))
		{
			return I;
		}
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UStaticMesh* Quad = LoadObject<UStaticMesh>(nullptr, QuadPath);
	const bool bThrough = E.through && !E.additive;
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(bRooted ? TEXT("/Game/EI/M_EIDeployFlame.M_EIDeployFlame") : E.additive ? AddPath : bThrough ? ThroughPath : BlendPath);
	if (!Data || !Data->IsOpen() || !Quad || !Base)
	{
		return -1;
	}
	// Groups split one atlas by rooting and blending: the texture another group made from it is reused (load audit
	// LDP: each group decoded the atlas again on the game thread).
	UTexture2D* Tex = nullptr;
	for (int32 I = 0; I < Groups.Num() && !Tex; ++I)
	{
		UTexture* Shared = nullptr;
		if (Groups[I].Texture == Texture && Materials.IsValidIndex(I) && Materials[I]
			&& Materials[I]->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Shared))
		{
			Tex = Cast<UTexture2D>(Shared);
		}
	}
	const bool bDecoded = !Tex;
	if (!Tex) Tex = EffectAtlas(Data->Game(), E.texture);
	if (!Tex && ei::effectdata::IsDataId(E.type)) return -1;
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Base, this);
	if (Tex)
	{
		Material->SetTextureParameterValue(TEXT("Tex"), Tex);
		if (bDecoded) Textures.Add(Tex);
	}
	static const float Brightness = []
	{
		float Value = 1.0f;
		FParse::Value(FCommandLine::Get(), TEXT("EIParticleBrightness="), Value);
		return Value;
	}();
	// DeploymentFire: "retain the atlas' orange tongues", boost 0.5.
	Material->SetScalarParameterValue(TEXT("Brightness"), bRooted ? 0.5f : Brightness);
	Materials.Add(Material);

	UInstancedStaticMeshComponent* Mesh = NewObject<UInstancedStaticMeshComponent>(this);
	Mesh->SetStaticMesh(Quad);
	Mesh->SetMaterial(0, Material);
	Mesh->NumCustomDataFloats = bRooted ? 10 : 9;
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(false);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->bAffectDistanceFieldLighting = false;
	Mesh->SetVisibleInRayTracing(false);
	Mesh->SetupAttachment(RootComponent);
	if (bThrough)
	{
		Mesh->SetTranslucentSortPriority(100);  // after the water, the particles and the lightning
	}
	Mesh->RegisterComponent();
	// -EIHazeOnly (test_unreal_heat_haze_bend.py): the particles hidden, so a picture shows the heat haze's bend of
	// the scene alone (CL-149).
	static const bool bHazeOnly = FParse::Param(FCommandLine::Get(), TEXT("EIHazeOnly"));
	if (bHazeOnly)
	{
		Mesh->SetVisibility(false);
	}
	Meshes.Add(Mesh);

	FGroup G;
	G.Texture = Texture;
	G.bAdditive = E.additive;
	G.bThrough = bThrough;
	G.bRooted = bRooted;
	G.Mesh = Mesh;
	return Groups.Add(G);
}

void AEIParticles::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (ZoneExits.Num() > 0)
	{
		// ParticleFx.exit_colours.
		const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
		for (const TPair<int32, int32>& Exit : ZoneExits)
		{
			if (FEffect* Found = Effects.FindByPredicate([&Exit](const FEffect& E) { return E.Id == Exit.Key; }))
			{
				Found->Emitter.v130.x = ExitShown(Exit.Value);
			}
		}
	}
	// The order marks first, on the real clock (issue 185: in a pause they were drawn once and stayed for ever).
	const double Now = FPlatformTime::Seconds();
	MarkAccumulator += MarkClock > 0.0 ? FMath::Min(float(Now - MarkClock), 2.0f) : 0.0f;
	MarkClock = Now;
	for (int32 M = 0; MarkAccumulator >= TickSeconds && M < MaxMarkTicksPerFrame; ++M)
	{
		MarkAccumulator -= TickSeconds;
		TickOrderMarks();
	}
	if (MarkAccumulator >= TickSeconds)
	{
		MarkAccumulator = FMath::Fmod(MarkAccumulator, TickSeconds);
	}
	// Every other effect stands still in a pause: this actor ticks in it for the marks.
	if (!GetWorld()->IsPaused())
	{
		Accumulator += DeltaSeconds;
	}
	int32 N = 0;
	while (Accumulator >= TickSeconds && N < MaxTicksPerFrame)
	{
		Accumulator -= TickSeconds;
		++N;
		++Ticks;
		if (CosmeticVm) CosmeticVm->NewTick();
		if (auto* Script = UEIScriptSubsystem::Get(this)) Script->StepWorldFx(*this);
		LiveParticles = 0;
		// FxEmitter.ground (the clay ring): the terrain under the effect. Bound
		// only during the update: TArray relocates effects bitwise, which a
		// stored std::function does not survive.
		BindGround();
		// FxEmitter.view_dir (the modifiers 0x201f-0x2022): the camera's forward, EI space.
		ei::Vec3 ViewDir{0.0f, 0.0f, 1.0f};
		if (const APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager)
			{
				const FVector F = PC->PlayerCameraManager->GetCameraRotation().Vector();
				ViewDir = {float(F.X), float(-F.Y), float(F.Z)};
			}
		}
		if (Ticks % 20 == 1)
		{
			ScanWisps();
		}
		for (int32 I = Effects.Num() - 1; I >= 0; --I)
		{
			FEffect& F = Effects[I];
			if (IsOrderMark(F.Emitter.type))
			{
				LiveParticles += int32(F.Emitter.parts.size());  // advanced by TickOrderMarks
				continue;
			}
			// sp_wisp reads its unit's gait (a host unit's own); death and the feet come from the shown body, a
			// unit's or a replica's (ONE-fx-bone).
			EIUnitView::Presentation Body;
			if (F.Carrier.IsValid() && EIUnitView::ReadPresentation(F.Carrier.Get(), Body))
			{
				if (const AEIUnit* U = Cast<AEIUnit>(Body.Actor)) F.Emitter.carrierGait = U->Gait();
				F.Emitter.carrierDead = !Body.Alive;
				// ParticleFx tick: an effect a dead unit carries is deleted
				// unless it is a one-shot burst (which ends by itself).
				if (F.Emitter.carrierDead && (F.Emitter.flags & ei::fx::Emit) && !ei::fx::oneShot(F.Emitter.type))
				{
					ei::fx::stop(F.Emitter);
					F.MoveTicks = 0;
					++CarrierDeathStops;
				}
				// ct_feet: the feet clouds follow the carrier's "ll3" / "rl3".
				if (F.Emitter.type == 0x204a || F.Emitter.type == 0x204b)
				{
					FVector L, R;
					float Radius;
					F.Emitter.hasFeet = Body.Figure && Body.Figure->PartPoint(TEXT("ll3"), L, Radius) && Body.Figure->PartPoint(TEXT("rl3"), R, Radius);
					if (F.Emitter.hasFeet)
					{
						F.Emitter.feet[0] = EIUnreal::ToEI(L);
						F.Emitter.feet[1] = EIUnreal::ToEI(R);
						++FeetUpdates;
					}
				}
			}
			if (F.StopTick > 0 && Ticks >= F.StopTick)
			{
				F.Emitter.flags &= ~ei::fx::Emit;
			}
			// One visual trajectory for every seat. Only the authority decides
			// arrival and dispatches OnHit or cancellation.
			if (F.FlightStep > 0)
			{
				if (AActor* Aim = F.Aim.Get())
				{
					FVector Extent;
					EIUnitView::BodyBox(Aim,F.AimPoint,Extent);
				}
				const FVector Start = EIUnreal::ToUnreal(F.At);
				const FVector Delta = (F.AimPoint-Start).GetClampedToMaxSize(F.FlightStep);
				F.At = F.Emitter.ofs = EIUnreal::ToEI(Start+Delta);
				FlightDistance += float(Delta.Size()/100.);
				if (auto* Spells = GetWorld()->GetSubsystem<UEISpellSubsystem>())
					Spells->MoveScriptMissile(F.CastHandle, Start + Delta);
			}
			// MoveParticleSource: e.ofs += move_step (the offset while carried).
			if (F.MoveTicks > 0)
			{
				--F.MoveTicks;
				++ScriptMoveSteps;
				ei::Vec3& P = F.Carrier.IsValid() || F.Emitter.hasCarrier ? F.Emitter.ofs : F.At;
				P = {P.x + F.MoveStep.x, P.y + F.MoveStep.y, P.z + F.MoveStep.z};
			}
			// The clay ring's heads never die (their life resets each tick);
			// the remake's 60-tick one-shot expiry ends it.
			if (F.Emitter.type == 0x2018 && Ticks - F.Born > 60)
			{
				Effects.RemoveAtSwap(I);
				continue;
			}
			bool bAlive;
			F.Emitter.ground = Ground;
			const bool bOrderMark = F.Emitter.type == 0x2039 || F.Emitter.type == 0x203a || F.Emitter.type == 0x203b;
			F.Emitter.water = bOrderMark ? Water : nullptr;
			F.Emitter.viewDir = ViewDir;
			if (F.DataSource)
			{
				FVector Point;
				if (F.Follow.IsValid()) F.At = EIUnreal::ToEI(F.Follow->GetComponentLocation());
				else if (F.Emitter.hasCarrier && CarrierGeometry(F.Carrier.Get(), F.Emitter.bone, F.Emitter, Point))
				{
					const auto P = EIUnreal::ToEI(Point);
					F.At = {P.x+F.Emitter.ofs.x,P.y+F.Emitter.ofs.y,P.z+F.Emitter.ofs.z};
				}
				else if (F.Emitter.hasCarrier)
				{
					F.Emitter.hasCarrier = false;
					F.DataSource->attached = false;
				}
				bAlive = TickData(F, F.At);
			}
			else if (F.Follow.IsValid())
			{
				// A scene node carrier (the quest bird): its location while held.
				F.At = EIUnreal::ToEI(F.Follow->GetComponentLocation());
				bAlive = ei::fx::update(F.Emitter, F.Emitter.hasCarrier ? &F.At : nullptr);
			}
			else if (F.Carrier.IsValid() || F.Emitter.hasCarrier)
			{
				// Sample the same attachment used at spawn, including while the unit animates.
				FVector Point;
				const bool bHeld = F.Emitter.hasCarrier && ParticleCarrierPoint(F.Carrier.Get(), F.Emitter.type, F.Emitter.bone, Point);
				const ei::Vec3 P = bHeld ? EIUnreal::ToEI(Point) : ei::Vec3();
				if (bHeld && IsCastCharge(F.Emitter.type, F.Emitter.bone))
				{
					// updateCastEl stores radial motion in world coordinates. Bring the old end
					// of each radius to this tick's attachment before update saves its previous pose.
					const ei::Vec3 Shift{P.x + F.Emitter.ofs.x - F.Emitter.wp.x,
						P.y + F.Emitter.ofs.y - F.Emitter.wp.y, P.z + F.Emitter.ofs.z - F.Emitter.wp.z};
					for (auto& Part : F.Emitter.parts)
					{
						Part.pos.x += Shift.x;
						Part.pos.y += Shift.y;
						Part.pos.z += Shift.z;
					}
				}
				bAlive = ei::fx::update(F.Emitter, bHeld ? &P : nullptr);
			}
			else
			{
				bAlive = ei::fx::update(F.Emitter, F.At);
			}
			F.Emitter.ground = nullptr;
			F.Emitter.water = nullptr;
			// _flush_shakes: the camera shakes the update asked for (ct_mushroom).
			for (const ei::fx::Shake& Sh : F.Emitter.shakes)
			{
				UEICameraShakeModifier::ShakeAt(this, Sh.x, Sh.y, Sh.p2, Sh.amp, Sh.decay);
			}
			F.Emitter.shakes.clear();
			// The remake drops an effect once it is deleted (its scheduled stop)
			// and its update is done: poison fog returns false until its cloud
			// has spawned (a 50 % chance per tick), so it is kept until then.
			// AUD-957596d: a script's persistent source that was never deleted stays (particle_system.gd removes only a
			// deleted effect whose update is done); before, a first missed 50 % roll removed a scripted poison fog.
			if (!bAlive && !(F.StopTick > 0 && Ticks < F.StopTick) && !(F.bPersistentScript && F.StopTick == 0))
			{
				Effects.RemoveAtSwap(I);
				continue;
			}
			LiveParticles += int32(F.Emitter.parts.size());
		}
	}
	if (Accumulator >= TickSeconds)
	{
		Accumulator = FMath::Fmod(Accumulator, TickSeconds);
	}
	Draw(Accumulator / TickSeconds);
}

void AEIParticles::TickOrderMarks()
{
	++MarkTicks;
	BindGround();
	for (int32 I = Effects.Num() - 1; I >= 0; --I)
	{
		FEffect& F = Effects[I];
		if (!IsOrderMark(F.Emitter.type))
		{
			continue;
		}
		F.Emitter.ground = Ground;
		F.Emitter.water = Water;
		const bool bAlive = ei::fx::update(F.Emitter, F.At);
		F.Emitter.ground = nullptr;
		F.Emitter.water = nullptr;
		if (!bAlive)
		{
			Effects.RemoveAtSwap(I);
		}
	}
}

UStaticMeshComponent* AEIParticles::AddHaze(const ei::Vec3& AtEI, float FireSize)
{
    const auto BirthOwner=EIArenaFx::Capture(this,AtEI);
    if(EIArenaHooks::IsArena(this)&&!BirthOwner.IsLive())return nullptr;
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIHeatHaze.M_EIHeatHaze"));
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (!Base || !Plane)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, this);
	M->SetScalarParameterValue(TEXT("Width"), ei::gfx::hazeWidth(FireSize));
	// CL-414: the highest water within the haze's reach, so the bend never samples under it (M_EIHeatHaze).
	BindGround();
	float Level = -INFINITY;
	const float Reach = 2.0f + 2.0f * FMath::Max(1.0f, ei::gfx::hazeWidth(FireSize));
	for (float DX = -Reach; DX <= Reach; DX += 1.0f)
		for (float DY = -Reach; DY <= Reach; DY += 1.0f)
			Level = FMath::Max(Level, Water(AtEI.x + DX, AtEI.y + DY));
	M->SetScalarParameterValue(TEXT("WaterLevel"), FMath::IsFinite(Level) ? Level * 100.0f : -1.0e6f);
	UStaticMeshComponent* Q = NewObject<UStaticMeshComponent>(this);
	Q->SetStaticMesh(Plane);
	Q->SetMaterial(0, M);
	Q->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Q->SetCastShadow(false);
	Q->bReceivesDecals = false;
	// Sample the opaque scene before painting the flames and smoke over it.
	Q->SetTranslucentSortPriority(-50);
	Q->SetVisibility(EIGraphicsSettings::On("gfx_heat_haze"));
	// The material raises the quad 2 x its width from the flame and turns it.
	Q->SetBoundsScale(4.0f * FMath::Max(1.0f, ei::gfx::hazeWidth(FireSize)));
	Q->SetupAttachment(RootComponent);
	Q->RegisterComponent();
	Q->SetWorldLocation(EIUnreal::ToUnreal({AtEI.x, AtEI.y, AtEI.z + 0.3f}));
	Hazes.Add(Q);
    if(BirthOwner.HasIdentity())HazeOwners.Add(TObjectKey<UStaticMeshComponent>(Q),BirthOwner);
	return Q;
}

void AEIParticles::PlaceHaze(UStaticMeshComponent* Haze, const ei::Vec3* AtEI)
{
	if (!IsValid(Haze) || !Hazes.Contains(Haze)) return;
	if (AtEI)
	{
		Haze->SetWorldLocation(EIUnreal::ToUnreal({AtEI->x, AtEI->y, AtEI->z + 0.3f}));
		return;
	}
	Hazes.Remove(Haze);
	HazeOwners.Remove(TObjectKey<UStaticMeshComponent>(Haze));
	Haze->DestroyComponent();
}

void AEIParticles::Draw(float T)
{
	const bool bShowHaze = EIGraphicsSettings::On("gfx_heat_haze");
	for (UStaticMeshComponent* Haze : Hazes)
	{
		if (IsValid(Haze) && Haze->IsVisible() != bShowHaze) Haze->SetVisibility(bShowHaze);
	}
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC || !PC->PlayerCameraManager)
	{
		return;
	}
	const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
	const FRotationMatrix View(PC->PlayerCameraManager->GetCameraRotation());
	const FVector Forward = View.GetUnitAxis(EAxis::X);
	const FVector Right = View.GetUnitAxis(EAxis::Y);
	const FVector Up = View.GetUnitAxis(EAxis::Z);
	// The quad's +X is the screen's right and +Y its down (texture v), so the
	// atlas cell's top row is drawn at the top; +Z faces the eye.
	const FQuat Facing = FMatrix(Right, -Up, -Forward, FVector::ZeroVector).ToQuat();

	struct FQuad
	{
		float Depth;
		FTransform Transform;
		float Data[10];
	};
	TArray<TArray<FQuad>> PerGroup;
	PerGroup.SetNum(Groups.Num());
	DrawnEffects = 0;
	DataQuads.Reset();
	FogHidden = 0;
	const float Reach = DrawDistanceM * 100.0f;
	// gfx_lit_particles: the matter types take the zone light, min(1, ambient + sun).
	std::array<float, 3> Lit = {1.0f, 1.0f, 1.0f};
	if (const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this); D && D->IsRunning())
	{
		Lit = ei::gfx::particleTint({D->AmbientColor.r, D->AmbientColor.g, D->AmbientColor.b}, {D->SunColor.r, D->SunColor.g, D->SunColor.b});
	}
	// gfx_soft_particles: -EINoSoftParticles draws the hard edges.
	const bool bSoft = !FParse::Param(FCommandLine::Get(), TEXT("EINoSoftParticles")) && EIGraphicsSettings::On("gfx_soft_particles");
	const bool bLitOption = EIGraphicsSettings::On("gfx_lit_particles");
	const bool bBloomOption = EIGraphicsSettings::On("gfx_bloom"), bFirelightOption = EIGraphicsSettings::On("gfx_firelight");
	bShownSoft = bSoft;
	bShownLit = bLitOption;
	for (const FEffect& F : Effects)
	{
		if (FogHides(F))
		{
			++FogHidden;
			continue;
		}
		// The move path dots are drawn at any distance (ParticleFx._draw: e.type != 0x2039).
		if (F.Emitter.parts.empty() || (F.Emitter.type != 0x2039 && FVector::DistSquared(EIUnreal::ToUnreal(F.Emitter.wp), Eye) > Reach * Reach))
		{
			continue;
		}
		++DrawnEffects;
		// The self-lit glow types feed the bloom a little more (GLOW_BOOST).
		const bool bLit = bLitOption && ei::gfx::litParticle(F.Emitter.type);
		const float Glow = ei::gfx::particleGain(F.Emitter.type, bBloomOption, bFirelightOption);
		if (F.Emitter.type == 0x2001)
		{
			LastFireGain = Glow;
		}
		TArray<FQuad>& Out = PerGroup[F.Group];
		const int32 FirstQuad = Out.Num();
		// An order mark is between its own ticks (TickOrderMarks), not the world's.
		const float Phase = IsOrderMark(F.Emitter.type) ? FMath::Clamp(MarkAccumulator / TickSeconds, 0.0f, 1.0f) : T;
		FVector Attachment;
		const bool bAttachedCharge = DrawnChargeOrigin(F.Carrier.Get(), F.Emitter, Attachment);
		const FVector ChargeOffset = bAttachedCharge ? Attachment - EIUnreal::ToUnreal(F.Emitter.wp) : FVector::ZeroVector;
		static const bool bTraceCharge = FParse::Param(FCommandLine::Get(), TEXT("EITraceCharge"));
		const auto* Dragon = bTraceCharge && F.Emitter.type == 0x2027 ? Cast<AEIUnit>(F.Carrier.Get()) : nullptr;
		FVector ExpectedMouth;
		const bool bMeasure = Dragon && Dragon->Prototype.Equals(TEXT("dragonbrownm16"), ESearchCase::IgnoreCase)
			&& Dragon->Figure && Dragon->Figure->PartBoxPoint(TEXT("hd"), FVector(0, -.25, 1), ExpectedMouth);
		double MaxOriginError = 0;
		int32 Measured = 0;
		for (const ei::fx::Particle& P : F.Emitter.parts)
		{
			const ei::fx::Sprite S = ei::fx::sprite(P, Phase);
			if (S.halfExtent <= 0.0f || S.a <= 0.0f)
			{
				continue;
			}
			const FVector At = EIUnreal::ToUnreal(S.centre) + ChargeOffset;
			const std::array<float, 4> Cell = F.DataSource ? F.DataSource->Cell(P.prevFrame) : ei::fx::atlasRect(S.frame);
			FQuad Q;
			Q.Depth = float(FVector::DotProduct(At - Eye, Forward));
			// The plane is 1 m across: scale 2 x the half-extent in metres.
			const float Side = 2.0f * S.halfExtent;
			if (F.bRooted)
			{
				// DeploymentFire._rooted_shader: faces the camera about the vertical, its foot on the snow.
				using Guide = ei::arena::ui::DeployGuide;
				FVector Across(Right.X, Right.Y, 0.0);
				Across = Across.GetSafeNormal();
				const FVector Toward = FVector::CrossProduct(Across, FVector(0, 0, -1));
				const FQuat Upright = FMatrix(Across, FVector(0, 0, -1), Toward, FVector::ZeroVector).ToQuat();
				Q.Transform = FTransform(Upright, At + FVector(0, 0, Guide::centreLift(S.halfExtent) * 100.0),
					FVector(2.0 * Guide::halfWidth(S.halfExtent), Guide::height(S.halfExtent), 1.0));
				Q.Data[9] = float(Guide::phase(S.centre.x, -S.centre.y));
			}
			else
			{
				Q.Transform = FTransform(Facing, At, FVector(Side, Side, 1.0f));
				Q.Data[9] = 0.0f;
			}
			Q.Data[0] = Cell[0];
			Q.Data[1] = Cell[1];
			Q.Data[2] = Cell[2];
			Q.Data[3] = Cell[3];
			Q.Data[4] = S.r * (bLit ? Lit[0] : Glow);
			Q.Data[5] = S.g * (bLit ? Lit[1] : Glow);
			Q.Data[6] = S.b * (bLit ? Lit[2] : Glow);
			if (F.bRooted)
			{
				// DeploymentFire: "rather than receiving the HDR boost used for damaging spell impacts".
				Q.Data[4] = S.r * ei::arena::ui::DeployGuide::TintR;
				Q.Data[5] = S.g * ei::arena::ui::DeployGuide::TintG;
				Q.Data[6] = S.b * ei::arena::ui::DeployGuide::TintB;
			}
			Q.Data[7] = S.a;
			Q.Data[8] = ei::fx::softRange(F.Emitter.type, S.halfExtent, bSoft) * 100.0f;  // cm
			if (bMeasure && P.tag == 0)
			{
				// up_castel shortens a living fire sprite's radius once per tick. Birth and
				// death retain the current radius. Recover the origin from the submitted quad.
				const float Radius = P.ext.x + (P.life == 13 || P.dead ? 0.f : (1.f - Phase) * P.ext.y);
				const FVector Origin = Q.Transform.GetLocation() - EIUnreal::ToUnreal(P.vel) * Radius;
				MaxOriginError = FMath::Max(MaxOriginError, FVector::Dist(Origin, ExpectedMouth));
				++Measured;
			}
			if (EIParticleUpload::BehindEye(float(FVector::DotProduct(Q.Transform.GetLocation() - Eye, Forward)), Q.Transform.GetScale3D()))
			{
				continue;
			}
			Out.Add(Q);
		}
		if (F.DataSource) DataQuads.FindOrAdd(EIMods::ToF(F.DataSource->data.record->name)) += Out.Num()-FirstQuad;
		if (Measured) UE_LOG(LogTemp, Display, TEXT("EIChargeFrame particles=%d origin_cm=%.3f"), Measured, MaxOriginError);
	}
	DrawnParticles = 0;
	TArray<FTransform> Transforms;
	for (int32 G = 0; G < Groups.Num(); ++G)
	{
		TArray<FQuad>& Quads = PerGroup[G];
		if (!Groups[G].bAdditive)
		{
			// Back to front within one draw (instances render in index order).
			Quads.Sort([](const FQuad& A, const FQuad& B) { return A.Depth > B.Depth; });
		}
		UInstancedStaticMeshComponent* Mesh = Groups[G].Mesh;
		Transforms.Reset(Quads.Num());
		for (const FQuad& Q : Quads)
		{
			Transforms.Add(Q.Transform);
		}
		const int32 Floats = Groups[G].bRooted ? 10 : 9;
		EIParticleUpload::Write(*Mesh, Transforms, [&](int32 I) { Mesh->SetCustomData(I, TArrayView<const float>(Quads[I].Data, Floats), false); });
		DrawnParticles += Quads.Num();
	}
	UpdateSpellLights(T, Eye);
}

void AEIParticles::UpdateSpellLights(float T, const FVector& Eye)
{
	// spell_lighting.gd update: one light per (carrier or effect, type) for the
	// magic emitters with a profile, at the alpha-weighted mean of up to 12 of
	// its particles; recasts on one carrier keep the brightest row; beyond 24
	// the brightest by energy / (1 + d^2) stay; none beyond 65 m. Lights use the
	// lava pool's units (8 cd x range x energy); no volumetric glow, the sparks
	// already show it.
	const ei::Vec3 EyeEI = EIUnreal::ToEI(Eye);
	TMap<TPair<int32, int32>, ei::lights::SpellSample> Rows;
	std::vector<ei::lights::SpellParticle> Parts;
	// They are gfx_firelight's, as in Godot: off, no row is sampled and the lights shown go out (GitHub #184).
	const bool bOn = EIGraphicsSettings::On("gfx_firelight");
	for (const FEffect& F : Effects)
	{
		if (!bOn)
		{
			break;
		}
		const ei::lights::SpellProfile* Profile = ei::lights::spellProfile(uint32_t(F.Emitter.type));
		if (!Profile || F.Emitter.parts.empty())
		{
			continue;
		}
		if (FogHides(F))  // the sprites' own admission: a hidden or fogged carrier, an unseen spell
		{
			continue;
		}
		Parts.clear();
		for (const ei::fx::Particle& P : F.Emitter.parts)
		{
			// ei::lights carries its own vector type.
			Parts.push_back({{P.prevPos.x, P.prevPos.y, P.prevPos.z}, {P.pos.x, P.pos.y, P.pos.z}, float(P.prevColor >> 24), float(P.color >> 24), P.size});
		}
		ei::lights::SpellSample Row = ei::lights::sampleSpell(*Profile, Parts, T);
		if (!Row.valid)
		{
			continue;
		}
		FVector Attachment;
		if (DrawnChargeOrigin(F.Carrier.Get(), F.Emitter, Attachment))
		{
			const auto Offset = EIUnreal::ToEI(Attachment - EIUnreal::ToUnreal(F.Emitter.wp));
			Row.position.x += Offset.x;
			Row.position.y += Offset.y;
			Row.position.z += Offset.z;
		}
		const TPair<int32, int32> Key(F.Carrier.IsValid() ? int32(F.Carrier->GetUniqueID()) : -F.Id, F.Emitter.type);
		const ei::lights::SpellSample* Have = Rows.Find(Key);
		if (!Have || Row.energy > Have->energy)
		{
			Rows.Add(Key, Row);
		}
	}
	// limitSpellLights' rule on the keyed rows (EI metres keep the distances).
	auto D2 = [&EyeEI](const ei::lights::SpellSample& R)
	{
		const float X = R.position.x - EyeEI.x, Y = R.position.y - EyeEI.y, Z = R.position.z - EyeEI.z;
		return X * X + Y * Y + Z * Z;
	};
	TArray<TPair<int32, int32>> Keys;
	for (const auto& [Key, Row] : Rows)
	{
		if (D2(Row) <= ei::lights::SpellDistance * ei::lights::SpellDistance)
		{
			Keys.Add(Key);
		}
	}
	if (Keys.Num() > ei::lights::SpellLimit)
	{
		Keys.Sort([&](const TPair<int32, int32>& A, const TPair<int32, int32>& B)
		{
			const ei::lights::SpellSample &X = Rows[A], &Y = Rows[B];
			return X.energy / (1.0f + D2(X)) > Y.energy / (1.0f + D2(Y));
		});
		Keys.SetNum(ei::lights::SpellLimit);
	}
	TMap<TPair<int32, int32>, ei::lights::SpellSample> Shown;
	for (const TPair<int32, int32>& Key : Keys)
	{
		Shown.Add(Key, Rows[Key]);
	}
	for (auto It = SpellSlots.CreateIterator(); It; ++It)
	{
		if (!Shown.Contains(It.Key()))
		{
			It.Value()->SetVisibility(false);
			It.RemoveCurrent();
		}
	}
	for (const auto& [Key, Row] : Shown)
	{
		UPointLightComponent* L = SpellSlots.FindRef(Key);
		if (!L)
		{
			for (UPointLightComponent* Spare : SpellPool)
			{
				if (!Spare->IsVisible())
				{
					L = Spare;
					break;
				}
			}
			if (!L)
			{
				L = NewObject<UPointLightComponent>(this);
				L->SetMobility(EComponentMobility::Movable);
				L->SetupAttachment(RootComponent);
				L->SetIntensityUnits(ELightUnits::Candelas);
				// _light_quality's distance fade, as AEIMapActor::AddPointLight.
				L->MaxDrawDistance = (ei::gfx::LightFadeBegin + ei::gfx::LightFadeLength) * 100.0f;
				L->MaxDistanceFadeRange = ei::gfx::LightFadeLength * 100.0f;
				L->SetCastShadows(false);
				L->SetLightingChannels(true, EIRenderLighting::EffectiveMode() == 0, false);  // grass is on channel 1 alone under Lumen
				L->SetVolumetricScatteringIntensity(0.0f);
				L->RegisterComponent();
				SpellPool.Add(L);
			}
			SpellSlots.Add(Key, L);
		}
		L->SetWorldLocation(EIUnreal::ToUnreal({Row.position.x, Row.position.y, Row.position.z}));
		L->SetLightColor(FLinearColor(ei::lights::srgbToLinear(Row.color.r), ei::lights::srgbToLinear(Row.color.g), ei::lights::srgbToLinear(Row.color.b)));
		EISetLightRadius(*L, Row.radius * 100.0f);  // a pooled light takes another spell's radius
		L->SetIntensity(EIFullLight() * Row.radius * Row.energy);
		L->SetVisibility(true);
	}
	SpellLights = Shown.Num();
	PeakSpellLights = FMath::Max(PeakSpellLights, SpellLights);
}
