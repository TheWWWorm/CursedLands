#include "EICampaignSubsystem.h"
#include "EIFormats_campaignprofile.h"

#include "EISaveGame.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

UEICampaignSubsystem* UEICampaignSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UEICampaignSubsystem>() : nullptr;
}

void UEICampaignSubsystem::StoreZone(const FString& Zone, UEISaveGame* Snapshot)
{
	TArray<uint8> Bytes;
	if (!Zone.IsEmpty() && Snapshot && Snapshot->CampaignId == ActiveCampaign && UGameplayStatics::SaveGameToMemory(Snapshot, Bytes))
	{
		Zones.Add(Zone.ToLower(), MoveTemp(Bytes));
	}
}

namespace EICampaignZones
{
namespace
{
// An FString as the save archive writes a name or an ANSI string: int32 length with the NUL, the characters, NUL.
TArray<uint8> SerializedName(const FString& Text)
{
	TArray<uint8> Out;
	const FTCHARToUTF8 Utf8(*Text);
	const int32 Length = Utf8.Length() + 1;
	Out.Append(reinterpret_cast<const uint8*>(&Length), sizeof(Length));
	Out.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	Out.Add(0);
	return Out;
}

int32 FindBytes(const TArray<uint8>& Bytes, const TArray<uint8>& Needle, int32 From, int32 To)
{
	To = FMath::Min(To, Bytes.Num() - Needle.Num());
	for (int32 I = FMath::Max(0, From); I <= To; ++I)
	{
		if (FMemory::Memcmp(Bytes.GetData() + I, Needle.GetData(), Needle.Num()) == 0) return I;
	}
	return INDEX_NONE;
}
}

int32 PeekCampaign(const TArray<uint8>& Bytes, const FString& Active)
{
	// UEISaveGame's first properties are Version, bImportedGodot, Diplomacy (32 x 32 ints), then CampaignId: its tag
	// lies in the first few kilobytes. Tagged saves leave out a value equal to the class default (cursed_lands).
	static const FString Known[] = {TEXT("cursed_lands"), TEXT("lost_in_astral")};
	const int32 Window = FMath::Min(Bytes.Num(), 64 * 1024);
	const int32 MapTag = FindBytes(Bytes, SerializedName(TEXT("Map")), 0, Window);
	if (MapTag == INDEX_NONE) return -1;  // not a recognisable snapshot head: decode it
	const int32 Tag = FindBytes(Bytes, SerializedName(TEXT("CampaignId")), 0, MapTag);
	const FString Default = GetDefault<UEISaveGame>()->CampaignId;
	if (Tag == INDEX_NONE) return Default == Active ? 1 : 0;
	int32 Best = INDEX_NONE;
	FString Found;
	for (const FString& Id : Known)
	{
		const int32 At = FindBytes(Bytes, SerializedName(Id), Tag, FMath::Min(Tag + 256, MapTag));
		if (At != INDEX_NONE && (Best == INDEX_NONE || At < Best)) { Best = At; Found = Id; }
	}
	if (Best == INDEX_NONE) return -1;  // another identity: decode it
	return Found == Active ? 1 : 0;
}
}

UEISaveGame* UEICampaignSubsystem::StoredZone(const FString& Zone)
{
	const TArray<uint8>* Bytes = Zones.Find(Zone.ToLower());
	UEISaveGame* Save = Bytes ? Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(*Bytes)) : nullptr;
	return Save && Save->CampaignId == ActiveCampaign ? Save : nullptr;
}

void UEICampaignSubsystem::SaveZones(TArray<FEISavedZone>& Out, const FString& Except) const
{
	for (const TPair<FString, TArray<uint8>>& Z : Zones)
	{
		if (!Z.Key.Equals(Except, ESearchCase::IgnoreCase))
		{
			FEISavedZone& S = Out.AddDefaulted_GetRef();
			S.Id = Z.Key;
			S.Bytes = Z.Value;
		}
	}
}

void UEICampaignSubsystem::RestoreZones(const TArray<FEISavedZone>& In)
{
	// Only this campaign's snapshots (a foreign one never restores). Decoding every snapshot to read its campaign
	// id was the largest part of a late-game load (load audit LDP): the tagged CampaignId is read where it lies,
	// and a snapshot the peek cannot place is decoded as before. StoredZone checks the campaign again on arrival.
	Zones.Reset();
	for (const FEISavedZone& S : In)
	{
		if (S.Id.IsEmpty() || S.Bytes.IsEmpty()) continue;
		int32 Same = EICampaignZones::PeekCampaign(S.Bytes, ActiveCampaign);
		if (Same < 0)
		{
			const UEISaveGame* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(S.Bytes));
			Same = Save && Save->CampaignId == ActiveCampaign ? 1 : 0;
		}
		if (Same == 1) Zones.Add(S.Id.ToLower(), S.Bytes);
	}
}

void UEICampaignSubsystem::SaveIslands(TArray<FEIIslandReturn>& Out) const
{
	for (const TPair<FString, FEIIslandReturn>& R : IslandReturns)
	{
		Out.Add(R.Value);
	}
}

void UEICampaignSubsystem::RestoreIslands(const TArray<FEIIslandReturn>& In)
{
	IslandReturns.Reset();
	bPendingResume = false;
	for (const FEIIslandReturn& R : In)
	{
		IslandReturns.Add(R.Allod.ToLower(), R);
	}
}

bool UEICampaignSubsystem::BeginTravel(const FString& From, const FString& To, int32 Entrance, UEISaveGame* Party,
	TFunction<bool()> Dispatch)
{
	TArray<uint8> Bytes;
	if (bTrip || From.IsEmpty() || To.IsEmpty() || !Party || Party->CampaignId != ActiveCampaign)
	{
		return false;
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (bFailTravelSerialization) return false;
#endif
	if (!UGameplayStatics::SaveGameToMemory(Party, Bytes))
	{
		return false;
	}
	const FString Source = From.ToLower();
	const TArray<uint8>* Stored = Zones.Find(Source);
	const TOptional<TArray<uint8>> PreviousZone = Stored ? TOptional<TArray<uint8>>(*Stored) : TOptional<TArray<uint8>>();
	const FString PreviousFrom = TripFrom, PreviousTo = TripTo;
	const int32 PreviousEntrance = TripEntrance;
	TArray<uint8> PreviousParty = MoveTemp(TripParty);
	TripParty = Bytes;
	Zones.Add(Source, MoveTemp(Bytes));
	bTrip = true;
	TripFrom = From.ToLower();
	TripTo = To.ToLower();
	TripEntrance = Entrance;
	if (Dispatch && !Dispatch())
	{
		if (PreviousZone.IsSet()) Zones.Add(Source, PreviousZone.GetValue()); else Zones.Remove(Source);
		bTrip = false;
		TripFrom = PreviousFrom;
		TripTo = PreviousTo;
		TripEntrance = PreviousEntrance;
		TripParty = MoveTemp(PreviousParty);
		return false;
	}
	++Travels;
	TravelLog.Add(FString::Printf(TEXT("%s -> %s:%d"), *TripFrom, *TripTo, TripEntrance));
	return true;
}

bool UEICampaignSubsystem::TakeTravel(FString& From, FString& To, int32& Entrance, UEISaveGame*& Party)
{
	if (!bTrip)
	{
		return false;
	}
	bTrip = false;
	From = TripFrom;
	To = TripTo;
	Entrance = TripEntrance;
	const double DecodeStart = FPlatformTime::Seconds();
	Party = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(TripParty));
	UE_LOG(LogTemp, Log, TEXT("EI travel snapshot decoded: %d bytes in %.1f ms"), TripParty.Num(),
		(FPlatformTime::Seconds() - DecodeStart) * 1000.0);  // load audit: the arrival's decode of the departure
	TripParty.Reset();
	if (Party && Party->CampaignId != ActiveCampaign) Party = nullptr;
	return Party != nullptr;
}

bool UEICampaignSubsystem::SelectCampaign(const FString& Id)
{
	const std::string Stored = TCHAR_TO_UTF8(*Id);
	if (!ei::campaignprofile::matches(Stored, ei::campaignprofile::Id::Original)
		&& !ei::campaignprofile::matches(Stored, ei::campaignprofile::Id::Astral)) return false;
	if (Id == ActiveCampaign) return true;
	ActiveCampaign = Id;
	ClearStoryState();
	return true;
}

bool UEICampaignSubsystem::BeginNewCampaign(const FString& Id)
{
	if (!SelectCampaign(Id)) return false;
	ClearStoryState();
	Travels = 0; TravelLog.Reset(); SmokeLegs = 0; TravelMapLog.Reset();
	IslandTrips = 0; IslandLog.Reset();
	FieldSpeed = 0;  // Session.new_campaign
	return true;
}

void UEICampaignSubsystem::ClearStoryState()
{
	Zones.Reset(); TripParty.Reset(); bTrip = false;
	TripFrom.Reset(); TripTo.Reset(); TripEntrance = 0;
	IslandReturns.Reset(); SideQuests.Reset();
	PendingResume = {}; ArrivalResume = {};
	bPendingResume = false; bArrivalResume = false;
}
