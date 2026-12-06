#include "EIQuestBird.h"

#include "Components/CapsuleComponent.h"
#include "EIFigureComponent.h"
#include "EICoopReplica.h"
#include "EIFormats_fog.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIUnrealConvert.h"
#include "EngineUtils.h"

AEIQuestBird::AEIQuestBird()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Random.Initialize(0x51b1d);
}

AEIQuestBird* AEIQuestBird::Find(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (World)
	{
		for (TActorIterator<AEIQuestBird> It(World); It; ++It)
		{
			return *It;
		}
	}
	return nullptr;
}

namespace
{
// The hero's stand height (EI metres): a unit's capsule bottom, a replica's feet origin.
float BirdHeroFeet(const AActor* A)
{
	const double Z = A->GetActorLocation().Z;
	const AEIUnit* U = Cast<AEIUnit>(A);
	return float((U && U->GetCapsuleComponent() ? Z - U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : Z) / 100.0);
}
}

bool AEIQuestBird::HeroTakesBird(const AActor* Hero)
{
	EIUnitView::Presentation Shown;
	return EIUnitView::ReadPresentation(const_cast<AActor*>(Hero), Shown) && Shown.Alive;
}

AEIQuestBird* AEIQuestBird::Prepare(UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	if (AEIQuestBird* Existing = Find(World))
	{
		return Existing;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIQuestBird* Bird = World->SpawnActor<AEIQuestBird>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (!Bird || !Bird->Build())
	{
		if (Bird)
		{
			Bird->Destroy();
		}
		return nullptr;
	}
	// As after a flight: hidden and still until a visit.
	Bird->SetActorHiddenInGame(true);
	Bird->SetActorTickEnabled(false);
	Bird->bPrepared = true;
	return Bird;
}

AEIQuestBird* AEIQuestBird::Visit(const UObject* WorldContext, AActor* Hero)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World || !HeroTakesBird(Hero))
	{
		return nullptr;
	}
	AEIQuestBird* Bird = Find(WorldContext);
	if (!Bird)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Bird = World->SpawnActor<AEIQuestBird>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!Bird || !Bird->Build())
		{
			if (Bird)
			{
				Bird->Destroy();
			}
			return nullptr;
		}
	}
	Bird->Hero = Hero;
	if (!Bird->Map.IsValid())
	{
		for (TActorIterator<AEIMapActor> It(World); It; ++It)
		{
			Bird->Map = *It;
			break;
		}
	}
	const TWeakObjectPtr<AEIMapActor> M = Bird->Map;
	const auto Ground = [M](float X, float Y) { return M.IsValid() ? M->HeightAtEI(X, Y) : 0.0f; };
	const auto Clear = [Ground](ei::Vec3 A, ei::Vec3 B) { return ei::fog::terrainClear({A, B}, Ground); };
	FRandomStream& R = Bird->Random;
	const auto Rnd = [&R] { return R.FRand(); };
	// _hero_pos: the hero's ground point; the start ray from its stand height.
	const ei::Vec3 P = EIUnreal::ToEI(Hero->GetActorLocation());
	const float Feet = BirdHeroFeet(Hero);
	Bird->Flight.visit({P.x, P.y, Ground(P.x, P.y)}, Feet, Bird->TicksNow(), Clear, Rnd);
	++Bird->Visits;
	Bird->PhaseMask |= 1;
	Bird->Holder->SetWorldLocation(EIUnreal::ToUnreal(Bird->Flight.position()));
	Bird->SetActorHiddenInGame(false);
	Bird->SetActorTickEnabled(true);
	// _start_swarm: the old swarm stops; a new one rides the bird.
	if (AEIParticles* Fx = AEIParticles::Find(Bird))
	{
		if (Bird->Swarm)
		{
			Fx->Release(Bird->Swarm);
		}
		Bird->Swarm = Fx->SpawnFollow(0x203c, Bird->Holder, 0.5f);
		Bird->LastSwarm = Bird->Swarm;
	}
	return Bird;
}

bool AEIQuestBird::Build()
{
	Holder = NewObject<USceneComponent>(this);
	Holder->SetupAttachment(RootComponent);
	Holder->RegisterComponent();
	AddInstanceComponent(Holder);
	Figure = NewObject<UEIFigureComponent>(this);
	Figure->SetupAttachment(Holder);
	Figure->RegisterComponent();
	AddInstanceComponent(Figure);
	bFigure = Figure->Setup(TEXT("unmobi"), TEXT("bird00"), FVector::ZeroVector, {});
	if (!bFigure)
	{
		return false;
	}
	const FString Clip = Figure->FindClip({TEXT("cflight")});
	if (!Clip.IsEmpty())
	{
		Figure->Play(Clip, 1.0f, 0.0f);
	}
	return true;
}

int32 AEIQuestBird::SwarmLeft() const
{
	const AEIParticles* Fx = AEIParticles::Find(this);
	return Fx && LastSwarm ? Fx->EffectParticles(LastSwarm) : 0;
}

double AEIQuestBird::TicksNow() const
{
	// world.time / TICK: the logic ticks of game time (paused with the game).
	return GetWorld() ? GetWorld()->GetTimeSeconds() / 0.055 : 0.0;
}

void AEIQuestBird::Stop()
{
	Flight.stop();
	SetActorHiddenInGame(true);
	SetActorTickEnabled(false);
	if (Swarm)
	{
		if (AEIParticles* Fx = AEIParticles::Find(this))
		{
			Fx->Release(Swarm);
		}
		Swarm = 0;
	}
}

void AEIQuestBird::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AActor* H = Hero.Get();
	if (!Flight.flying() || !HeroTakesBird(H))
	{
		Stop();
		return;
	}
	const TWeakObjectPtr<AEIMapActor> M = Map;
	const auto Ground = [M](float X, float Y) { return M.IsValid() ? M->HeightAtEI(X, Y) : 0.0f; };
	const auto Clear = [Ground](ei::Vec3 A, ei::Vec3 B) { return ei::fog::terrainClear({A, B}, Ground); };
	const auto Rnd = [this] { return Random.FRand(); };
	const ei::Vec3 P = EIUnreal::ToEI(H->GetActorLocation());
	const float Feet = BirdHeroFeet(H);
	const ei::Vec3 At{P.x, P.y, Ground(P.x, P.y)};
	ei::Vec3 Step;
	float Dt = 0.0f;
	const int32 Before = Flight.phase();
	if (!Flight.update(TicksNow(), At, Feet, Ground, Clear, Rnd, Step, Dt))
	{
		Stop();
		return;
	}
	++Frames;
	PhaseMask |= 1 << Flight.phase();
	Departures += Before != 2 && Flight.phase() == 2 ? 1 : 0;
	const ei::Vec3 B = Flight.position();
	NearestHero = FMath::Min(NearestHero, std::sqrt((B.x - At.x) * (B.x - At.x) + (B.y - At.y) * (B.y - At.y) + (B.z - At.z) * (B.z - At.z)));
	// _place: at its point, the figure turned onto its step.
	const FVector Dir = EIUnreal::ToUnreal(Step);
	if (Dir.SizeSquared() > 1.0e-6)
	{
		Holder->SetWorldLocationAndRotation(EIUnreal::ToUnreal(B), FRotationMatrix::MakeFromX(Dir.GetSafeNormal()).Rotator());
	}
	else
	{
		Holder->SetWorldLocation(EIUnreal::ToUnreal(B));
	}
	if (Swarm)
	{
		if (const AEIParticles* Fx = AEIParticles::Find(this))
		{
			PeakSwarm = FMath::Max(PeakSwarm, Fx->EffectParticles(Swarm));
		}
	}
}
