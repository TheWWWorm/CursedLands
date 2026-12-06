#include "EITornadoes.h"

#include "Components/AudioComponent.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_nav.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Async/Async.h"

DEFINE_LOG_CATEGORY_STATIC(LogEITornado, Log, All);

namespace
{
constexpr float TornadoTick = 0.055f;
const TCHAR* TornadoSound = TEXT("nature\\tornado\\circle.wav");
}

AEITornadoes::AEITornadoes()
{
	PrimaryActorTick.bCanEverTick = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

AEITornadoes* AEITornadoes::Find(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AEITornadoes> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

void AEITornadoes::Setup(bool bOn, bool bInGameZone)
{
	State.on = bOn;
	bGameZone = bInGameZone;
}

void AEITornadoes::Save(TArray<float>& Out) const
{
	Out.Reset();
	for (const ei::weather::tornado::One& T : State.list)
	{
		Out.Append({T.p.x, T.p.y, T.v.x, T.v.y, float(T.life), float(T.age)});
	}
}

void AEITornadoes::SaveReplica(TArray<float>& Out) const
{
	Out.Reset();
	for (const ei::weather::tornado::One& T : State.list)
	{
		Out.Append({float(T.id), T.p.x, T.p.y, T.v.x, T.v.y, float(T.life), float(T.age)});
	}
}

bool AEITornadoes::ApplyReplica(const TArray<float>& Rows)
{
	const std::vector<float> In(Rows.GetData(), Rows.GetData() + Rows.Num());
	if (!bReplica || !ei::weather::tornado::validReplica(In))
	{
		return false;
	}
	++ReplicaApplied;
	const ei::weather::tornado::ReplicaStep Step = ei::weather::tornado::applyReplica(State, In);
	for (const int32 Id : Step.removed)
	{
		Hide(Id);
	}
	AEIParticles* Fx = AEIParticles::Find(this);
	for (const ei::weather::tornado::One& T : State.list)
	{
		if (std::find(Step.added.begin(), Step.added.end(), T.id) != Step.added.end())
		{
			Show(T);
			continue;
		}
		// The host's place: the funnel heads again for the end of its life from where it is drawn.
		if (FShown* S = Shown.Find(T.id))
		{
			if (Fx && S->Effect > 0 && S->StopAt != INT32_MAX)
			{
				Fx->MoveEffect(S->Effect, ei::Vec3{T.p.x + T.v.x * float(T.life), T.p.y + T.v.y * float(T.life), 0.0f}, T.life);
				S->StopAt = State.tick + FMath::Max(T.life - ei::weather::tornado::StopEmitting, 0);
			}
		}
	}
	return true;
}

int32 AEITornadoes::Restore(const TArray<float>& In)
{
	TArray<int32> Old;
	Shown.GetKeys(Old);
	for (const int32 Id : Old)
	{
		Hide(Id);
	}
	State.list.clear();
	for (int32 I = 0; I + 6 <= In.Num(); I += 6)
	{
		ei::weather::tornado::add(State, ei::Vec2{In[I], In[I + 1]}, ei::Vec2{In[I + 2], In[I + 3]}, int32(In[I + 4]), FMath::Max(int32(In[I + 5]), 0));
		Show(State.list.back());
	}
	return int32(State.list.size());
}

int32 AEITornadoes::Start(const ei::Vec2& At, const ei::Vec2& Step, int32 Life)
{
	const int32 Id = ei::weather::tornado::add(State, At, Step, FMath::Max(Life, 0));
	++Started;
	Show(State.list.back());
	return Id;
}

void AEITornadoes::Show(const ei::weather::tornado::One& T)
{
	FShown S;
	const int32 Now = State.tick;
	if (AEIParticles* Fx = AEIParticles::Find(this))
	{
		// ParticleFx.tornado: 0x200a, size 1, z 0 (the control callback lifts the funnel
		// to the ground), moved by its step for its life, emission off at life < 111.
		// A restored or replayed tornado's funnel is as old as the tornado: particle_system.gd spawns it with its age,
		// min(age, 30) - 1 updates at once (67ded0), so a reload does not start a mature funnel from nothing
		// (AUD-5a4765f). A new one (age 0) runs none.
		FEIFxRecipe R;
		R.Type = 0x200a;
		R.Size = 1.0f;
		R.At = R.Ofs = R.Wp = ei::Vec3{T.p.x, T.p.y, 0.0f};
		R.bPersistent = true;
		R.Prewarm = FMath::Max(FMath::Min(T.age, 30) - 1, 0);
		S.Effect = Fx->SpawnRecipe(R, nullptr, nullptr);
		if (S.Effect > 0)
		{
			Fx->MoveEffect(S.Effect, ei::Vec3{T.p.x + T.v.x * float(T.life), T.p.y + T.v.y * float(T.life), 0.0f}, T.life);
		}
	}
	S.StopAt = Now + FMath::Max(T.life - ei::weather::tornado::StopEmitting, 0);
	const AEIMapActor* Map = nullptr;
	for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
	{
		Map = *It;
		break;
	}
	const float Z = Map ? Map->HeightAtEI(T.p.x, T.p.y) : 0.0f;
	S.Sound = UEIAudioSubsystem::WeatherLoop(this, TornadoSound, EIUnreal::ToUnreal(ei::Vec3{T.p.x, T.p.y, Z}), 10.0f, 40.0f);
	Shown.Add(T.id, S);
	++ShownRevision;
}

void AEITornadoes::Hide(int32 Id)
{
	FShown S;
	if (!Shown.RemoveAndCopyValue(Id, S))
	{
		return;
	}
	++ShownRevision;
	if (AEIParticles* Fx = S.Effect > 0 ? AEIParticles::Find(this) : nullptr)
	{
		Fx->RemoveEffect(S.Effect);
	}
	if (UAudioComponent* Sound = S.Sound.Get())
	{
		Sound->Stop();
		Sound->DestroyComponent();
	}
}

void AEITornadoes::HitAt(const ei::Vec2& At)
{
	// Tornadoes._hit: each living unit of a player within 5 m (2D) takes the hit record
	// {type 6 factor 1, to-hit 100, damage 5, part 1} without an attacker.
	++Hits;
	std::array<float, 7> Types{};
	Types[ei::weather::tornado::HitType] = 1.0f;
	const float R2 = ei::weather::tornado::HitRadius * ei::weather::tornado::HitRadius;
	TArray<AEIUnit*> Near;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		AEIUnit* U = *It;
		// A party still absent in a revisit's catch-up is not deployed yet (port audit AUD-bae217a).
		if (!U || !U->IsAlive() || !U->bPlayerUnit || U->bAbsent)
		{
			continue;
		}
		// Where the grid has the unit (tornado.gd tests unit.pos; the original's collector reads the object's world
		// coordinates): the drawn actor can trail it by up to a tick (AUD-c5c8d84).
		const FVector F = U->LogicLocation();
		const float DX = float(F.X / 100.0) - At.x, DY = float(-F.Y / 100.0) - At.y;
		if (DX * DX + DY * DY < R2)
		{
			Near.Add(U);
		}
	}
	for (AEIUnit* U : Near)
	{
		++Struck;
		Damage += U->LogicHit(Types, ei::weather::tornado::HitToHit, ei::weather::tornado::HitDamage, ei::weather::tornado::HitPart);
	}
}

void AEITornadoes::TickReplica(float DeltaSeconds)
{
	Accumulator += DeltaSeconds;
	int32 N = 0;
	while (Accumulator >= TornadoTick && N < MaxCatchUp)
	{
		Accumulator -= TornadoTick;
		++N;
		ei::weather::tornado::advanceReplica(State);
		for (auto& [Id, S] : Shown)
		{
			if (S.Effect > 0 && S.StopAt <= State.tick)
			{
				if (AEIParticles* Fx = AEIParticles::Find(this))
				{
					Fx->StopEffect(S.Effect);
				}
				S.StopAt = INT32_MAX;
			}
		}
	}
	if (Accumulator >= TornadoTick)
	{
		Accumulator = FMath::Fmod(Accumulator, TornadoTick);
	}
	FollowSounds();
}

void AEITornadoes::FollowSounds()
{
	// Weather._tornado_tick: the loop follows the tornado.
	for (const ei::weather::tornado::One& T : State.list)
	{
		if (const FShown* S = Shown.Find(T.id))
		{
			if (UAudioComponent* Sound = S->Sound.Get())
			{
				Sound->SetWorldLocation(EIUnreal::ToUnreal(ei::Vec3{T.p.x, T.p.y, float(Sound->GetComponentLocation().Z / 100.0)}));
			}
		}
	}
}

void AEITornadoes::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bReplica)
	{
		TickReplica(DeltaSeconds);
		return;
	}
	if (!State.on && State.list.empty())
	{
		return;
	}
	// Development: -EITornadoNear starts one 6 m east of the first party unit, drifting west for 82 s.
	static bool bNearDone = false;
	if (!bNearDone && FParse::Param(FCommandLine::Get(), TEXT("EITornadoNear")))
	{
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			if (It->bPlayerUnit && It->IsAlive())
			{
				const FVector F = It->FeetLocation();
				Start(ei::Vec2{float(F.X / 100.0) + 6.0f, float(-F.Y / 100.0)}, ei::Vec2{-0.004f, 0.0f}, 1500);
				bNearDone = true;
				UE_LOG(LogEITornado, Log, TEXT("EITornadoNear: started at %.1f %.1f"), F.X / 100.0 + 6.0, -F.Y / 100.0);
				break;
			}
		}
	}
	Accumulator += DeltaSeconds;
	const ei::weather::tornado::Probe Probe = SpawnProbe();
	int32 N = 0;
	while (Accumulator >= TornadoTick && N < MaxCatchUp)
	{
		Accumulator -= TornadoTick;
		++N;
		const ei::weather::tornado::Step Step = ei::weather::tornado::tick(State, bGameZone, Probe, [] { return FMath::Rand32(); });
		for (const int32 Id : Step.added)
		{
			++Started;
			for (const ei::weather::tornado::One& T : State.list)
			{
				if (T.id == Id)
				{
					Show(T);
					UE_LOG(LogEITornado, Log, TEXT("tornado %d at %.1f %.1f for %d ticks"), Id, T.p.x, T.p.y, T.life);
				}
			}
		}
		for (const ei::Vec2& At : Step.hits)
		{
			HitAt(At);
		}
		for (const int32 Id : Step.removed)
		{
			++Ended;
			Hide(Id);
		}
		for (auto& [Id, S] : Shown)
		{
			if (S.Effect > 0 && S.StopAt <= State.tick)
			{
				if (AEIParticles* Fx = AEIParticles::Find(this))
				{
					Fx->StopEffect(S.Effect);
				}
				S.StopAt = INT32_MAX;
			}
		}
	}
	if (Accumulator >= TornadoTick)
	{
		Accumulator = FMath::Fmod(Accumulator, TornadoTick);
	}
	FollowSounds();
}

ei::weather::tornado::Probe AEITornadoes::SpawnProbe()
{
	ei::weather::tornado::Probe Probe;
	const ei::nav::Grid* Grid = nullptr;
	UEIGridNav* Nav = UEIGridNav::Get(this);
	if (Nav) Grid = Nav->View();
	// Only a zone that can start one asks (EnsureReady joins a grid still building, as a unit's query would).
	if (!Grid && State.on && bGameZone && (!Nav || !Nav->Applies() || (Nav->EnsureReady() && !Nav->View())))
	{
		// The original's weather update asks the world's ground, water and height map whatever moves the units
		// (AUD-579531f): the terrain's cells without the objects, as the grid builds them.
		if (!TerrainGrid && !bTerrainFailed)
		{
			const AEIMapActor* Map = AEIMapActor::Find(this);
			const ei::Terrain* Terrain = Map ? Map->TerrainData() : nullptr;
			if (!Terrain)
			{
				bTerrainFailed = true;
			}
			else
			{
				TSharedPtr<ei::nav::Grid> Built = MakeShared<ei::nav::Grid>();
				TerrainGrid = Built;
				TerrainBuild = Async(EAsyncExecution::ThreadPool, [Built, Cells = ei::nav::cellSource(*Terrain, ei::reg::File{})]()
				{
					return Built->build(Cells, {}, 1);
				});
			}
		}
		if (TerrainBuild.IsValid() && TerrainBuild.IsReady())
		{
			bTerrainReady = TerrainBuild.Get();
			bTerrainFailed = !bTerrainReady;
			TerrainBuild.Reset();
			if (bTerrainFailed) TerrainGrid.Reset();
			UE_LOG(LogEITornado, Log, TEXT("EITornado: no navigation grid; the terrain's own %s"), bTerrainReady ? TEXT("is ready") : TEXT("failed"));
		}
		if (bTerrainReady) Grid = TerrainGrid.Get();
	}
	if (Grid)
	{
		Probe.ground = [Grid](ei::Vec2 P) { return Grid->cellGround(P); };
		Probe.wet = [Grid](ei::Vec2 P) { return Grid->cellWet(P); };
		Probe.maxStep = [Grid](ei::Vec2 A, ei::Vec2 B) { return Grid->maxStep(A, B); };
	}
	return Probe;
}

void AEITornadoes::EndPlay(const EEndPlayReason::Type Reason)
{
	TArray<int32> Ids;
	Shown.GetKeys(Ids);
	for (const int32 Id : Ids)
	{
		Hide(Id);
	}
	Super::EndPlay(Reason);
}
