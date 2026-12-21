#include "EIQuestLights.h"
#include "EIRenderLighting.h"
#include "EIUnitView.h"

#include "EIGameMode.h"
#include "Components/PointLightComponent.h"
#include "EIBriefings.h"
#include "EICoopReplica.h"
#include "EICoopSessionSubsystem.h"
#include "EIDaylightSubsystem.h"
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIFormats_gfx.h"
#include "EIFormats_lights.h"
#include "EIMapActor.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EngineUtils.h"

namespace
{
const FVector QuestLightOffset(0.0, 0.0, ei::play::QuestLightHeight * 100.0);

FVector CarriedLightPosition(const AActor* Carrier)
{
	return EIUnitView::FeetOf(Carrier) + QuestLightOffset;
}

// Seat primitive: a body's shown figure, a unit's own or a guest's replica's (rebuilt with its look).
UEIFigureComponent* ShownFigure(AActor* Body)
{
	if (AEIUnit* U = Cast<AEIUnit>(Body)) return U->Figure;
	if (AEICoopReplica* R = Cast<AEICoopReplica>(Body)) return R->Figure;
	return nullptr;
}

// One reason's white over a list of bodies; the figures lit last time and not now lose it (CL-385).
void WhitenList(const TArray<AActor*>& Bodies, uint8 Reason, TArray<TWeakObjectPtr<UEIFigureComponent>>& Was)
{
	TArray<TWeakObjectPtr<UEIFigureComponent>> Now;
	for (AActor* Body : Bodies)
	{
		if (UEIFigureComponent* F = IsValid(Body) ? ShownFigure(Body) : nullptr)
		{
			F->SetLit(true, Reason);
			Now.AddUnique(F);
		}
	}
	for (const TWeakObjectPtr<UEIFigureComponent>& W : Was)
	{
		if (UEIFigureComponent* F = W.Get(); F && !Now.Contains(W)) F->SetLit(false, Reason);
	}
	Was = MoveTemp(Now);
}
}

AEIQuestLights::AEIQuestLights()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

AEIQuestLights* AEIQuestLights::Find(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (World)
	{
		for (TActorIterator<AEIQuestLights> It(World); It; ++It)
		{
			return *It;
		}
	}
	return nullptr;
}

void AEIQuestLights::Setup(AEIMapActor* InMap, const FString& Zone)
{
	Map = InMap;
	ZoneId = TCHAR_TO_UTF8(*Zone.ToLower());
	Rows.Reset();
	AddRows();
	Scan();
}

void AEIQuestLights::Refresh()
{
	AddRows();
	Scan();
}

bool AEIQuestLights::HasRow(int64 Nid) const
{
	return Rows.ContainsByPredicate([Nid](const FRow& R) { return R.Nid == Nid; });
}

void AEIQuestLights::AddRows()
{
	AEIMapActor* InMap = Map.Get();
	if (!InMap)
	{
		return;
	}
	const ei::Mob* Mob = InMap->MobData();
	TMap<int64, AEIUnit*> Units;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (It->ScriptId != 0)
		{
			Units.Add(It->ScriptId, *It);
		}
	}
	// The added .mobs' units carry quests the zone's mob does not list (zone1thief.mob's Feiruz, CL-175).
	for (const std::pair<int64_t, std::string>& Q : InMap->AddedQuestUnits)
	{
		AEIUnit* const* U = Units.Find(int64(Q.first));
		if (!U || HasRow(Q.first)) continue;
		FRow Row;
		Row.Nid = Q.first;
		Row.Info = Q.second;
		Row.bUnit = true;
		Row.Unit = *U;
		Rows.Add(MoveTemp(Row));
	}
	AddedRows = 0;
	for (const std::pair<int64_t, std::string>& Q : InMap->AddedQuestUnits) AddedRows += HasRow(Q.first) ? 1 : 0;
	if (!Mob)
	{
		return;
	}
	for (const ei::MobObject& O : Mob->objects)
	{
		if (O.questInfo.empty() || HasRow(int64(O.nid)))
		{
			continue;
		}
		FRow Row;
		Row.Nid = O.nid;
		Row.Info = O.questInfo;
		Row.bUnit = O.kind == "UNIT";
		if (Row.bUnit)
		{
			AEIUnit* const* U = Units.Find(int64(O.nid));
			if (!U)
			{
				continue;  // not spawned in this slice
			}
			Row.Unit = *U;
		}
		else
		{
			Row.Fixed = FVector(O.position.x * 100.0, -O.position.y * 100.0, (InMap->HeightAtEI(O.position.x, O.position.y) + O.position.z) * 100.0);
		}
		if (FirstInfo.IsEmpty())
		{
			FirstInfo = FString::Printf(TEXT("%s %s %u at %.1f %.1f"), UTF8_TO_TCHAR(O.kind.c_str()), UTF8_TO_TCHAR(O.questInfo.c_str()), O.nid, O.position.x, O.position.y);
		}
		Rows.Add(MoveTemp(Row));
	}
}

float AEIQuestLights::Value(const std::string& Info) const
{
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	return Script ? Script->Var("q." + ZoneId + "." + Info) : 0.0f;
}

bool AEIQuestLights::Current(const FRow& Row) const
{
	if (Row.bUnit)
	{
		return Row.Unit.IsValid();
	}
	// AUD-12f5fe4: a scenery carrier is the script's live object (quest_lights.gd follows the object registry):
	// RemoveObjectFromServer takes its light and its minimap dot away.
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	FVector Place;
	return !Script || !Script->HasObjectRecords() || Script->ObjectPlace(Row.Nid, Place);
}

FVector AEIQuestLights::Anchor(const FRow& Row) const
{
	FVector At = Row.Fixed;
	if (Row.bUnit && Row.Unit.IsValid())
	{
		return CarriedLightPosition(Row.Unit.Get());
	}
	else if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		// A SetCP'd carrier lights its new place, not the authored one (AUD-12f5fe4).
		FVector Place;
		if (const AEIMapActor* M = Map.Get(); M && !Row.bUnit && Script->ObjectPlace(Row.Nid, Place))
		{
			At = FVector(Place.X * 100.0, -Place.Y * 100.0, (M->HeightAtEI(float(Place.X), float(Place.Y)) + Place.Z) * 100.0);
		}
	}
	return At + QuestLightOffset;
}

void AEIQuestLights::Scan()
{
	for (FRow& Row : Rows)
	{
		if (!Current(Row))
		{
			Remove(Row);
			continue;
		}
		const float V = Value(Row.Info);
		if (Row.Last != V)
		{
			Row.Last = V;
			Switch(Row, V);
		}
	}
}

void AEIQuestLights::QuestChanged(const std::string& Key, float Value)
{
	const std::string Info = ei::play::questLightInfo(Key);
	if (Info.empty())
	{
		return;
	}
	for (FRow& Row : Rows)
	{
		if (Row.Info == Info)
		{
			Switch(Row, Value);
			// The current zone's value, so the poll does not undo another zone's match at once.
			Row.Last = this->Value(Row.Info);
		}
	}
}

void AEIQuestLights::Switch(FRow& Row, float Value)
{
	if (!Current(Row))
	{
		Remove(Row);
		return;
	}
	const ei::play::QuestLight Action = ei::play::questLightFor(Value);
	if (Action == ei::play::QuestLight::Keep)
	{
		return;
	}
	if (Action == ei::play::QuestLight::Remove)
	{
		Remove(Row);
		return;
	}
	if (Row.Light)
	{
		return;
	}
	UPointLightComponent* L = MakeLight();
	L->SetWorldLocation(Anchor(Row));
	Lights.Add(L);
	Row.Light = L;
	++Made;
}

FString AEIQuestLights::FirstLightState() const
{
	for (const UPointLightComponent* L : Lights)
		if (L)
		{
			const FVector P = L->GetComponentLocation();
			const FLinearColor C = L->GetLightColor();
			return FString::Printf(TEXT("%.0f %.0f %.0f r %.0f i %.3f vis %d reg %d units %d isq %d colour %.3f %.3f %.3f channels %d%d%d"), P.X, P.Y, P.Z,
				L->AttenuationRadius, L->Intensity, L->IsVisible(), L->IsRegistered(), int32(L->IntensityUnits), L->bUseInverseSquaredFalloff,
				C.R, C.G, C.B, L->LightingChannels.bChannel0, L->LightingChannels.bChannel1, L->LightingChannels.bChannel2);
		}
	return FString();
}

UPointLightComponent* AEIQuestLights::MakeLight()
{
	UPointLightComponent* L = NewObject<UPointLightComponent>(this);
	L->SetMobility(EComponentMobility::Movable);
	L->SetupAttachment(RootComponent);
	// The original falloff 1 - d^2 / r^2: a non-inverse-squared light with
	// exponent 1 at ei::play::QuestLightGain x the sun's intensity, the
	// additive pass's colour over a lit surface (GitHub #283).
	const UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this);
	L->bUseInverseSquaredFalloff = false;
	L->SetLightFalloffExponent(1.0f);
	L->SetIntensityUnits(ELightUnits::Unitless);
	// -EIQuestLightScale=<k>: development only, calibrates the brightness.
	float Scale = 1.0f;
	FParse::Value(FCommandLine::Get(), TEXT("EIQuestLightScale="), Scale);
	if (bSampledGain) Scale /= ei::play::QuestLightGain;
	L->SetIntensity(ei::play::QuestLightGain * Scale * (Daylight && Daylight->SunIntensity > 0.0f ? Daylight->SunIntensity : EIFullLight()));
	Intensity = L->Intensity;
	L->SetAttenuationRadius(ei::play::QuestLightRadius * 100.0f);
	const uint32 Rgb = ei::play::QuestLightRgb;
	L->SetLightColor(FLinearColor(ei::lights::srgbToLinear(((Rgb >> 16) & 255u) / 255.0f), ei::lights::srgbToLinear(((Rgb >> 8) & 255u) / 255.0f),
		ei::lights::srgbToLinear((Rgb & 255u) / 255.0f)));
	L->SetCastShadows(false);
	L->RegisterComponent();
	return L;
}

void AEIQuestLights::ShownRows(TArray<FVector>& Points, TArray<const AEIUnit*>& Carriers) const
{
	for (const FRow& Row : Rows)
		if (Row.Light)
		{
			Points.Add(Row.Light->GetComponentLocation());
			Carriers.Add(Row.bUnit ? Row.Unit.Get() : nullptr);
		}
}

void AEIQuestLights::ShowReplica(const TArray<FVector>& Points, const TArray<AActor*>& Carriers)
{
	// A guest runs only the following part of Tick (bReplica); its rows are the host's.
	if (!bReplica) {bReplica = true;SetActorTickEnabled(true);}
	ReplicaCarriers.Reset(Points.Num());
	for (int32 I = 0; I < Points.Num(); ++I) ReplicaCarriers.Add(Carriers.IsValidIndex(I) ? Carriers[I] : nullptr);
	while (ReplicaLights.Num() > Points.Num())
	{
		if (UPointLightComponent* L = ReplicaLights.Pop())
		{
			L->DestroyComponent();
		}
		++Removed;
	}
	while (ReplicaLights.Num() < Points.Num())
	{
		ReplicaLights.Add(MakeLight());
		++Made;
	}
	for (int32 I = 0; I < Points.Num(); ++I)
	{
		if (UPointLightComponent* L = ReplicaLights[I])
		{
			const AActor* Carrier = ReplicaCarriers[I].Get();
			L->SetWorldLocation(Carrier ? CarriedLightPosition(Carrier) : Points[I]);
		}
	}
}

void AEIQuestLights::ShowReplicaWhites(const TArray<AActor*>& Carriers, const TArray<AActor*>& Talk)
{
	if (!bReplica) {bReplica = true;SetActorTickEnabled(true);}
	ReplicaWhiteCarriers.Reset(Carriers.Num());
	for (AActor* A : Carriers) ReplicaWhiteCarriers.Add(A);
	ReplicaWhiteTalk.Reset(Talk.Num());
	for (AActor* A : Talk) ReplicaWhiteTalk.Add(A);
}

void AEIQuestLights::Whiten(const TArray<AActor*>& Carriers, const TArray<AActor*>& Talk)
{
	// CL-385: one step for the host's rows and a guest's replicas (white_units, quest_lights.gd on each peer; the talk
	// white, CBriefingScreen::Update's message 0x19). Before, the guest re-applied both from its own 0.25 s loop over
	// every replica (TickGuestPresentation) while this actor's replica branch whitened nothing.
	WhitenList(Carriers, UEIFigureComponent::LitQuest, WhiteCarriers);
	WhitenList(Talk, UEIFigureComponent::LitTalk, WhiteTalk);
}

void AEIQuestLights::WhitenRows()
{
	// The host's lists: the shown rows' unit carriers and its own player's talk white (TalkLit, ScanTalk).
	TArray<AActor*> Carriers, Talk;
	for (const FRow& Row : Rows)
		if (AEIUnit* U = Row.Light ? Row.Unit.Get() : nullptr) Carriers.Add(U);
	for (const TWeakObjectPtr<AEIUnit>& W : TalkLit)
		if (AEIUnit* U = W.Get()) Talk.Add(U);
	Whiten(Carriers, Talk);
}

void AEIQuestLights::ShownCarriers(TArray<const AEIUnit*>& Out) const
{
	for (const FRow& Row : Rows)
	{
		if (const AEIUnit* U = Row.Light ? Row.Unit.Get() : nullptr)
		{
			Out.Add(U);
		}
	}
}

void AEIQuestLights::TalkLitUnits(TArray<const AEIUnit*>& Out, int64 Player) const
{
	const TArray<TWeakObjectPtr<AEIUnit>>* List = Player > 0 ? GuestTalkLit.Find(Player) : &TalkLit;
	if (!List)
	{
		return;
	}
	for (const TWeakObjectPtr<AEIUnit>& W : *List)
	{
		if (const AEIUnit* U = W.Get())
		{
			Out.Add(U);
		}
	}
}

void AEIQuestLights::Remove(FRow& Row)
{
	if (Row.Light)
	{
		Lights.Remove(Row.Light);
		Row.Light->DestroyComponent();
		Row.Light = nullptr;
		++Removed;
	}
	// Its carrier's white goes with the next Whiten (CL-385), as on a guest.
}

void AEIQuestLights::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const bool bSampled = EIRenderLighting::DrawsSampledLighting();
	if (bSampled != bSampledGain)
	{
		// Sampled terrain draws the original additive pass itself. Keep only ordinary light on figures.
		const float Ratio = bSampled ? 1.0f / ei::play::QuestLightGain : ei::play::QuestLightGain;
		for (UPointLightComponent* Light : bReplica ? ReplicaLights : Lights)
		{
			if (Light) Light->SetIntensity(Light->Intensity * Ratio);
		}
		Intensity *= Ratio;
		bSampledGain = bSampled;
	}
	if (bReplica)
	{
		// The guest interpolates its own bodies between authority snapshots.
		for (int32 I = 0; I < ReplicaLights.Num() && I < ReplicaCarriers.Num(); ++I)
			if (const AActor* Carrier = ReplicaCarriers[I].Get(); Carrier && ReplicaLights[I])
				ReplicaLights[I]->SetWorldLocation(CarriedLightPosition(Carrier));
		// The host's whites on this seat's own bodies, through the host's step (CL-385).
		TArray<AActor*> Carriers, Talk;
		for (const TWeakObjectPtr<AActor>& W : ReplicaWhiteCarriers) if (AActor* A = W.Get()) Carriers.Add(A);
		for (const TWeakObjectPtr<AActor>& W : ReplicaWhiteTalk) if (AActor* A = W.Get()) Talk.Add(A);
		Whiten(Carriers, Talk);
		return;
	}
	ScanLeft -= DeltaSeconds;
	if (ScanLeft <= 0.0f)
	{
		ScanLeft = 0.25f;
		// A loaded save's added carriers spawn after Setup: take them on as they appear.
		if (const AEIMapActor* M = Map.Get(); M && AddedRows < int32(M->AddedQuestUnits.size())) AddRows();
		Scan();
		ScanTalk();
	}
	for (FRow& Row : Rows)
	{
		if (!Row.Light)
		{
			continue;
		}
		if (!Current(Row))
		{
			Remove(Row);
			continue;
		}
		Row.Light->SetWorldLocation(Anchor(Row));
	}
	// white_units (the carrier's figure stays lit while the light shows) and the talk white, re-applied every frame
	// (parts can be rebuilt) through the step a guest runs too (CL-385).
	WhitenRows();
}

void AEIQuestLights::ScanTalk()
{
	// CL-179: one rule for every seat, run per player as each peer's CBriefingScreen does (Godot: order_marks.gd
	// visible_for, get_pvar(my_index)). A companion talks to its hirer only and a guest's merc variables are its
	// own (Briefings.pending_for(player)), so a guest's hire is white on its seat and not on the host's.
	TalkLit = TalkWanted(0, TalkLit);
	// The white follows the new list at once (smokes read it right after a scan), through the shared step (CL-385).
	WhitenRows();
	TMap<int64, TArray<TWeakObjectPtr<AEIUnit>>> Guests;
	if (const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
	{
		for (const int64 Player : Session->ConnectedGuestOwners())
		{
			const TArray<TWeakObjectPtr<AEIUnit>>* Prev = GuestTalkLit.Find(Player);
			Guests.Add(Player, TalkWanted(Player, Prev ? *Prev : TArray<TWeakObjectPtr<AEIUnit>>()));
		}
	}
	GuestTalkLit = MoveTemp(Guests);
}

TArray<TWeakObjectPtr<AEIUnit>> AEIQuestLights::TalkWanted(int64 Player, const TArray<TWeakObjectPtr<AEIUnit>>& Prev)
{
	const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	TArray<TWeakObjectPtr<AEIUnit>> Want;
	const bool bVillage = Talk && UEIBriefingSubsystem::IsVillage(this);
	if (bVillage && Talk->IsActive() && !Talk->IsChoosingTopic())
	{
		// GitHub #229: CBriefingScreen::Update (0x604130) rescans only in its idle and topic-list states, so a chosen
		// topic (the walk-up and the phrases) leaves everyone's white as it was.
		Want = Prev;
		// GitHub #284: the phrases' #show (NextPhrase -> 0x605da0) adds each shown unit to the participants (+0x294) and
		// sends 0x19 code 1, the white on, the conversation's last topic or not; StartPhrases' own send is code 3, the
		// player's deselect. FinishDialogue (0x608410) clears the participants (code 2) and the idle rescan relights
		// whoever has a topic left. The player's own units are left out: the hero's white there is inferred only.
		if (Talk->IsTalking())
		{
			for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			{
				AEIUnit* U = *It;
				if (U->Figure && !U->IsHidden() && !U->bPlayerUnit && UEIBriefingSubsystem::IsCast(U))
				{
					Want.AddUnique(U);
				}
			}
		}
		TalkFrozenScans += Player == 0 ? 1 : 0;
	}
	// CBriefingScreen::Update scans pending topics in both idle and topic-list states.
	else if (bVillage)
	{
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			AEIUnit* U = *It;
			if (U->Figure && !U->IsHidden() && Talk->HasPendingTalk(U, Player))
			{
				Want.Add(U);
			}
		}
	}
	return Want;
}

TArray<FString> AEIQuestLights::TalkLitNames() const
{
	TArray<FString> Out;
	for (const TWeakObjectPtr<AEIUnit>& W : TalkLit)
	{
		if (const AEIUnit* U = W.Get(); U && U->Figure && U->Figure->LitBy(UEIFigureComponent::LitTalk))
		{
			Out.Add(U->MobName);
		}
	}
	return Out;
}

TArray<FVector> AEIQuestLights::ShownPoints() const
{
	TArray<FVector> Out;
	if (bReplica)
	{
		for (const UPointLightComponent* L : ReplicaLights) if (L) Out.Add(L->GetComponentLocation());
		return Out;
	}
	for (const FRow& Row : Rows)
	{
		if (Row.Light)
		{
			Out.Add(Row.Light->GetComponentLocation());
		}
	}
	return Out;
}

int32 AEIQuestLights::Shown() const
{
	int32 N = 0;
	for (const FRow& Row : Rows)
	{
		N += Row.Light ? 1 : 0;
	}
	return N;
}

int32 AEIQuestLights::LitParts() const
{
	int32 N = 0;
	for (const FRow& Row : Rows)
	{
		const AEIUnit* U = Row.Unit.Get();
		N += U && U->Figure ? U->Figure->LitParts() : 0;
	}
	return N;
}

int32 AEIQuestLights::LitUnits() const
{
	int32 N = 0;
	for (const FRow& Row : Rows)
	{
		const AEIUnit* U = Row.Unit.Get();
		N += U && U->Figure && U->Figure->IsLit() ? 1 : 0;
	}
	return N;
}
