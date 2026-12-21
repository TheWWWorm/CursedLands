#include "EICamp.h"
#include "GameFramework/WorldSettings.h"
#include "EICharacterView.h"

#include "EIAudioSubsystem.h"
#include "EIBriefings.h"
#include "EICampScreen.h"
#include "EICoopGuest.h"
#include "EICoopSessionSubsystem.h"
#include "EIFormats.h"
#include "EIFormats_camp.h"
#include "EIFormats_progression.h"
#include "EIFormats_shops.h"
#include "EICoopSessionPlayerController.h"
#include "EILmp.h"
#include "EIMods.h"
#include "EIFormats_spells.h"
#include "EIScriptSubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EITravelMap.h"
#include "Engine/GameInstance.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"

namespace
{
template <typename Member, typename Allocator, typename Selection, typename Resolve>
Member ChooseCampMember(const TArray<Member, Allocator>& Party, Member Chosen, const Selection& Selected, Resolve ToMember)
{
	if (Party.Contains(Chosen)) return Chosen;
	for (const auto& Entry : Selected)
	{
		const Member Candidate = ToMember(Entry);
		if (Party.Contains(Candidate)) return Candidate;
	}
	return Party.IsEmpty() ? Member{} : Party[0];
}

ei::shops::Shop ShopFrom(const FEIShopRecord& R)
{
	ei::shops::Shop S;
	for (int32 I = 0; I < R.Goods.Num() && I < R.Counts.Num(); ++I)
	{
		S.goods.push_back({EIUnreal::Utf8(R.Goods[I]), R.Counts[I]});
	}
	for (const FString& Entry : R.Sold)
	{
		FString Table, Name;
		if (Entry.Split(TEXT(" "), &Table, &Name))
		{
			S.sold[EIUnreal::Utf8(Table)].push_back(EIUnreal::Utf8(Name));
		}
	}
	S.restock = R.bRestock;
	S.gipatInfusions = R.bGipatInfusions;
	return S;
}

FEIShopRecord RecordFrom(const ei::shops::Shop& S)
{
	FEIShopRecord R;
	for (const auto& [Id, N] : S.goods)
	{
		R.Goods.Add(EIUnreal::Wide(Id));
		R.Counts.Add(N);
	}
	for (const auto& [Table, Names] : S.sold)
	{
		for (const std::string& N : Names)
		{
			R.Sold.Add(EIUnreal::Wide(Table) + TEXT(" ") + EIUnreal::Wide(N));
		}
	}
	R.bRestock = S.restock;
	R.bGipatInfusions = S.gipatInfusions;
	return R;
}
}  // namespace

UEICampSubsystem* UEICampSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEICampSubsystem>() : nullptr;
}

void UEICampSubsystem::Deinitialize()
{
	if (Screen.IsValid())
	{
		if (UWorld* World = GetWorld(); World && World->GetGameViewport())
		{
			World->GetGameViewport()->RemoveViewportWidgetContent(Screen.ToSharedRef());
		}
		Screen->SetOwner(nullptr);
		Screen.Reset();
	}
	if (StripBox.IsValid())
	{
		if (UWorld* World = GetWorld(); World && World->GetGameViewport())
		{
			World->GetGameViewport()->RemoveViewportWidgetContent(StripBox.ToSharedRef());
		}
		StripBox.Reset();
		Strip.Reset();
	}
	Super::Deinitialize();
}

void UEICampSubsystem::EnsureScreen()
{
	UWorld* World = GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (Screen.IsValid() || !Viewport || !FSlateApplication::IsInitialized())
	{
		return;
	}
	if (!bTexturesTried)
	{
		// CampView._ready's sheets, kept unflipped (the screen counts v from the bottom).
		bTexturesTried = true;
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this); Data && Data->IsOpen())
		{
			for (const TCHAR* Name : {TEXT("campinfo"), TEXT("campslots"), TEXT("camp1"), TEXT("camp2"), TEXT("camp3"), TEXT("camp4"), TEXT("inventory01"),
				TEXT("saveload"), TEXT("inventory02"), TEXT("inventorym01"), TEXT("trade1"), TEXT("trade2"), TEXT("trade3"), TEXT("trade4"), TEXT("repair1"), TEXT("repair2"),
				TEXT("repair3"), TEXT("repair4"), TEXT("constritem1"), TEXT("constritem2"), TEXT("constritem3"), TEXT("constritem4"),
				TEXT("constrspell1"), TEXT("constrspell2"), TEXT("constrspell3"), TEXT("constrspell4"),
				TEXT("modifiers2")})  // GitHub #239: the spells' rune glyphs (game.exe 0x5edd80 loads it with campslots)
			{
				const ei::Image Img = Data->Game().loadImage(TCHAR_TO_UTF8(Name));
				if (Img.valid())
				{
					Textures.Add(Name, EIUnreal::MakeTexture(Img, true, true));
				}
			}
		}
	}
	Screen = SNew(SEICampScreen);
	Screen->SetOwner(this);
	Screen->SetShown(false);
	Viewport->AddViewportWidgetContent(Screen.ToSharedRef(), 30);
}

UTexture2D* UEICampSubsystem::Texture(const FString& Name) const
{
	const TObjectPtr<UTexture2D>* T = Textures.Find(Name);
	return T ? T->Get() : nullptr;
}

bool UEICampSubsystem::IsOpen() const
{
	return Screen.IsValid() && Screen->GetVisibility() == EVisibility::Visible;
}

void UEICampSubsystem::Toggle()
{
	if (IsOpen())
	{
		Close();
	}
	else
	{
		Open();
	}
}

UEICampSubsystem::FActing::FActing(UEICampSubsystem& InCamp, AEIUnit* Unit, int32 Shop) : Camp(InCamp), SavedShop(InCamp.ShopId)
{
	Camp.Acting = Unit;
	Camp.bActing = true;
	Camp.ShopId = Shop;
}

UEICampSubsystem::FActing::~FActing()
{
	Camp.Acting = nullptr;
	Camp.bActing = false;
	Camp.ShopId = SavedShop;
}

bool UEICampSubsystem::PresentShop(int32 Id)
{
	if (IsOpen())
	{
		Close();
	}
	Open();
	if (!Screen.IsValid())
	{
		return false;
	}
	ShopId = Id;
	Screen->SetMode(EIUnreal::Wide(ei::camp::firstMode(ItemGroup(), SpellGroup())));
	return true;
}

AEIPlayGameState* UEICampSubsystem::PlayState() const
{
	if (StandInState.IsValid())
	{
		return StandInState.Get();
	}
	// The purse and the actor's gear belong to the same party document.
	if (const auto* Guest = EICoopGuest::Guest(this); Guest && !Guest->GuestInventoryReady()) return nullptr;
	return GetWorld() ? GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
}

void UEICampSubsystem::OpenStandIn(AEIUnit* Unit, AEIPlayGameState* State, TFunction<void()> Closed)
{
	if (!Unit || !State)
	{
		return;
	}
	if (IsOpen())
	{
		Close();
	}
	StandInHero = Unit;
	StandInState = State;
	StandInClosed = MoveTemp(Closed);
	Chosen = Unit;
	ShopId = 0;
	Open();
	if (!IsOpen())
	{
		StandInHero = nullptr;
		StandInState = nullptr;
		StandInClosed = nullptr;
		return;
	}
	++StandInOpens;
	// CampView.refresh(unit) and set_mode("weapons") (Open); the screen takes the keys (Esc leaves).
	FSlateApplication::Get().SetKeyboardFocus(Screen, EFocusCause::SetDirectly);
}

void UEICampSubsystem::Open()
{
	EnsureScreen();
	if (!Screen.IsValid() || IsOpen())
	{
		return;
	}
	++Opens;
	// InventoryPanel.open: the filters reset, the first mode (dressing).
	Screen->ResetFilters();
	Screen->SetMode(TEXT("weapons"));
	Screen->SetShown(true);
	// The full-window camp covers the field and its interface.
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (AEIHUD* Hud = Cast<AEIHUD>(PC->GetHUD()))
		{
			bHudWasShown = Hud->bShowHUD;
			Hud->bShowHUD = false;
		}
	}
}

void UEICampSubsystem::Close()
{
	if (!IsOpen())
	{
		return;
	}
	++Closes;
	GuestDeal = 0;  // an answer after the camp closed changes no pile
	GuestDealKind = 0;
	Screen->DropTraining();
	Screen->ClearPiles();
	if (AEIPlayGameMode* StartViewMode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) StartViewMode->bStartViewPending = true;
	Screen->SetShown(false);
	ShopId = 0;
	// ui_camp.cpp Rejoin: leaving a trader's camp rejoins the zone, so its pending briefing plays (PAR-dffd762).
	if (UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this)) Talk->PartyJoined();
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (AEIHUD* Hud = Cast<AEIHUD>(PC->GetHUD()))
		{
			Hud->bShowHUD = bHudWasShown;
		}
	}
	if (IsStandIn() || StandInState.IsValid())
	{
		// _close_camp: the caller writes the record back and frees the stand-ins.
		++StandInCloses;
		TFunction<void()> Closed = MoveTemp(StandInClosed);
		StandInClosed = nullptr;
		StandInHero = nullptr;
		StandInState = nullptr;
		Chosen = nullptr;
		if (Closed)
		{
			Closed();
		}
	}
}

void UEICampSubsystem::Tick(float DeltaTime)
{
	if (AEIPlayGameMode::AbsenceRunning(this))
	{
		return;
	}
	SmokeTick();
	TickSwap();
	UWorld* World = GetWorld();
	if (IsOpen() && World && World->GetGameViewport())
	{
		FVector2D Size = FVector2D::ZeroVector;
		World->GetGameViewport()->GetViewportSize(Size);
		// camp_view.gd: the held scroll ignores the game speed (AUD-d5a7a8d).
		const AWorldSettings* Settings = World->GetWorldSettings();
		Screen->TickScreen(Size, DeltaTime / FMath::Max(Settings ? Settings->GetEffectiveTimeDilation() : 1.0f, 0.001f));
	}
}

TArray<AEIUnit*> UEICampSubsystem::Heroes() const
{
	TArray<AEIUnit*> Out;
	if (AEIUnit* Own = StandInHero.Get())  // MpCampHost.party_units: the one hero
	{
		Out.Add(Own);
		return Out;
	}
	if (!bActing && EICoopGuest::IsGuest(this)) return Out;
	if (bActing)
	{
		if (AEIUnit* Own = Hero())
		{
			Out.Add(Own);
		}
		return Out;
	}
	if (const AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits())
		{
			if (U.IsValid() && PC->CommandsUnit(U.Get()) && !U->bScriptControlled && U->IsAlive())
			{
				Out.Add(U.Get());
			}
		}
	}
	return Out;
}

TArray<AEIUnit*> UEICampSubsystem::Roster() const
{
	TArray<AEIUnit*> Out;
	if (AEIUnit* Own = StandInHero.Get())
	{
		Out.Add(Own);
		return Out;
	}
	if (EICoopGuest::IsGuest(this)) return Out;
	// Session.open_shop: every player's heroes (state.heroes) and the active parties' mercenaries (state.mercs), no
	// pets and no script-steered unit (spells::constrMember, the guest's projection's rule too: CL-508). Before, a
	// guest's hired companion was missing here (the host's controller does not command it).
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	if (Session)
	{
		Out = Session->GuestHeroes();
	}
	if (const AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits())
		{
			if (U.IsValid() && U->bPlayerUnit && ei::spells::constrMember(U->bPet, U->bScriptControlled))
			{
				Out.AddUnique(U.Get());
			}
		}
	}
	if (Session)
	{
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			if (Session->FollowerOwnerOf(*It) > 0 && It->bPlayerUnit && ei::spells::constrMember(It->bPet, It->bScriptControlled))
			{
				Out.AddUnique(*It);
			}
		}
	}
	return Out;
}

bool UEICampSubsystem::SelectWeapon(int32 Cell)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
    const FEICharacterView* View=Character();
    if(!View || !ei::camp::weaponCellSelects(Cell,View->Equipment.Weapons.Num()))return false;
    Sound(UTF8_TO_TCHAR(ei::camp::WeaponSelectSound));
    const bool bDone=EIEquipmentView::SelectIn(EICoopGuest::Guest(this),View->Equipment,View->Equipment,Cell);
    WeaponSelects+=bDone?1:0;
    return bDone;
}

int64 UEICampSubsystem::CharacterForOrder() const
{
    const auto* View=Character();const auto* Guest=EICoopGuest::Guest(this);
    return View && Guest && View->Equipment.Entity!=uint64(Guest->GuestOwnEntity())?int64(View->Equipment.Entity):0;
}
bool UEICampSubsystem::TrainCharacter(const FEICharacterView& Drawn,bool Perk,bool Unlearn,const FString& Target)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
    const auto* Current=Character();
    if(!Current || !Drawn.SameCharacter(*Current) || !Current->Alive || !Current->Trained || !CampAvailable())return false;
    if(auto* Unit=Current->Equipment.Native.Get())return Unlearn?Unit->Untrain(Perk,Target):Unit->Train(Perk,Target);
    return EICoopGuest::Send(this,Unlearn?ei::coopguest::Order::Untrain:ei::coopguest::Order::Train,Target,{},{},{},{},Perk);
}
bool UEICampSubsystem::RefundCharacter(const FEICharacterView& Drawn,bool bFull)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
    const auto* Current=Character();
    if(!Current || !Drawn.SameCharacter(*Current) || !Current->Alive || !Current->Trained || !CampAvailable())return false;
    if(auto* Unit=Current->Equipment.Native.Get())return Unit->RefundTraining(bFull);
    return EICoopGuest::Send(this,ei::coopguest::Order::Refund,{},{},{},{},{},bFull);
}
// CL-351: one stepping rule (ei::camp::stepMember, its sound and counter) for both seats; a seat supplies only its
// member list (the host's heroes, a guest's own units by entity) and how it marks the chosen one.
bool UEICampSubsystem::CanStepHero() const
{
    if(const auto* Guest=(!bActing && !StandInHero.IsValid())?EICoopGuest::Guest(this):nullptr)
        return ei::camp::canStepMember(const_cast<AEICoopSessionPlayerController*>(Guest)->GuestOwnUnits().Num());
    return ei::camp::canStepMember(Heroes().Num());
}

void UEICampSubsystem::StepHero(int32 Dir)
{
    TArray<int64> GuestIds;
    TArray<AEIUnit*> HostHeroes;
    const auto* Guest=(!bActing && !StandInHero.IsValid())?EICoopGuest::Guest(this):nullptr;
    int32 Count = 0, Current = INDEX_NONE;
    if (Guest)
    {
        GuestIds = const_cast<AEICoopSessionPlayerController*>(Guest)->GuestOwnUnits();
        const auto* Shown = Character();
        Count = GuestIds.Num();
        Current = GuestIds.IndexOfByKey(Shown ? int64(Shown->Equipment.Entity) : 0);
    }
    else
    {
        HostHeroes = Heroes();
        Count = HostHeroes.Num();
        Current = HostHeroes.IndexOfByKey(Hero());
    }
    const int32 Next = ei::camp::stepMember(Count, Current, Dir);
    if (Next < 0) return;
    Sound(TEXT("buttons\\camp\\hero.wav"));
    ++HeroSteps;
    if (Guest) ChosenEntity = GuestIds[Next];
    else Chosen = HostHeroes[Next];
}

const FEICharacterView* UEICampSubsystem::Character() const
{
    if(!CharacterCache)CharacterCache=MakeShared<FEICharacterView>();
    if(auto* Guest=(!bActing && !StandInHero.IsValid())?EICoopGuest::Guest(this):nullptr)
    {
        const auto* Party = Guest->GuestParty();
        if (!Party) return nullptr;
        const int64 Entity = ChooseCampMember(Guest->GuestOwnUnits(), int64(ChosenEntity),
            Guest->HUDSelection().selected(), [](uint64 Id) { return int64(Id); });
        const FEISavedUnit* Record = Party->PartyRecord(Entity);
        if(!Record)return nullptr;
        const auto* Look=Guest->HUDView(Entity);
        if(CharacterSerial!=Guest->GuestCharacterRevision() || CharacterEpoch!=Guest->GuestCharacterEpoch() || CharacterEntity!=Entity
            || !CharacterCache->MatchesField(Look))
        {
            *CharacterCache=EICharacterView::FromRecord(this,*Record,Entity,Guest->GuestCharacterEpoch(),Look,CharacterCache.Get());
            CharacterSerial=Guest->GuestCharacterRevision();CharacterEpoch=Guest->GuestCharacterEpoch();CharacterEntity=Entity;
        }
    }
    else
    {
        auto* Unit=Hero();
        if(CharacterFrame!=GFrameCounter || CharacterCache->Equipment.Native.Get()!=Unit)
        {*CharacterCache=EICharacterView::FromNative(Unit);CharacterFrame=GFrameCounter;CharacterSerial=-1;CharacterEntity=-1;}
    }
    return CharacterCache->Ready?CharacterCache.Get():nullptr;
}

AEIUnit* UEICampSubsystem::Hero() const
{
	if (AEIUnit* Own = StandInHero.Get())
	{
		return Own;
	}
	if (bActing)
	{
		return Acting.Get();
	}
	if (EICoopGuest::IsGuest(this))
	{
		return nullptr;
	}
	if (const AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		const auto Party = Heroes();
		if (!Party.IsEmpty() || !PC->PartyUnits().IsEmpty() || GetWorld()->GetNetMode() != NM_Standalone)
			return ChooseCampMember(Party, Chosen.Get(), PC->Selection(), [](const auto& U) { return U.Get(); });
	}
	// Standalone setup may query camp before the controller has its roster.
	if (GetWorld()->GetNetMode() != NM_Standalone) return nullptr;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (It->bPlayerUnit && It->IsAlive())
		{
			return *It;
		}
	}
	return nullptr;
}

namespace
{
bool CampAvailableAt(bool bVillage, const AEITravelMap* Map)
{
	// Session.camp_available. A route offer opens and closes independently of world snapshots.
	return ei::progression::campAvailable(bVillage, Map && Map->IsOpen());
}
}

bool AEICampaignViewController::FieldCampAvailable() const
{
	return CampAvailableAt(SeatVillage(), FieldTravelMap());
}

bool UEICampSubsystem::CampAvailable() const
{
	if (IsStandIn()) return true;  // MpCampHost.camp_available
	UWorld* World = GetWorld();
	const UGameInstance* Game = World ? World->GetGameInstance() : nullptr;
	const auto* Local = Game ? Cast<AEICampaignViewController>(Game->GetFirstLocalPlayerController(World)) : nullptr;
	if (Local && Local->GetWorld() == World) return Local->FieldCampAvailable();

	// A dedicated server also validates equipment and training, without a local controller.
	const auto* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return CampAvailableAt(UEIBriefingSubsystem::IsVillage(this), Mode ? Mode->TravelMap.Get() : nullptr);
}

FString UEICampSubsystem::Text(const FString& Key) const
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	FString S = Data && Data->IsOpen() ? Data->TextLine(TEXT("string ") + Key) : Key;
	S.Split(TEXT("\n"), &S, nullptr);
	return S.TrimStartAndEnd();
}

bool UEICampSubsystem::OpenShop(int32 Id)
{
	return PrepareShop(Id) && PresentShop(Id);
}

bool UEICampSubsystem::PrepareShop(int32 Id)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIPlayGameState* GS = PlayState();
	if (!ei::shops::record(Id, ShopEdition()) || !GS || !Data || !Data->IsOpen())
	{
		return false;
	}
	const ei::Database& Db = *Data->Game().db;
	ei::shops::Shop S = GS->Shops.Contains(Id) ? ShopFrom(GS->Shops[Id]) : ei::shops::Shop();
	if (S.restock)
	{
		// The party's best knowledge of each spell subtype (Skills.SCHOOL's keys).
		std::map<std::string, double> Best;
		for (const FEICharacterView& Character : PartyCharacters(false))
        {
            for (const char* Sub : {"fire", "lightning", "acid", "illusion", "divination", "enchantments", "healing", "domination"})
            {
                const double K=ei::spells::knowledge(Db,Character.Training,Character.Stats.Intel,Sub);
                auto It=Best.find(Sub);Best[Sub]=It==Best.end()?K:FMath::Max(It->second,K);
            }
        }
		int64 Seed = 0;
		const bool bSeeded = FParse::Value(FCommandLine::Get(), TEXT("EIShopSeed="), Seed);
		ei::shops::Pcg Rng(bSeeded ? uint64(Seed + Id) : (FPlatformTime::Cycles64() ^ uint64(FDateTime::UtcNow().GetTicks())));
		S.goods = ei::shops::generate(Db, Id, S.sold, Best, Rng, ShopEdition());
		S.restock = false;
		++Restocks;
	}
	ei::shops::migrateStock(Id, S, ShopEdition());
	GS->Shops.Add(Id, RecordFrom(S));
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->SetVar("constr.current", float(Id));
	}
	return true;
}

TArray<TPair<FString, int32>> UEICampSubsystem::ShopGoods() const
{
	TArray<TPair<FString, int32>> Out;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const AEIPlayGameState* GS = PlayState();
	const FEIShopRecord* R = GS ? GS->Shops.Find(ShopId) : nullptr;
	if (!R || !Data || !Data->IsOpen())
	{
		return Out;
	}
	for (int32 I = 0; I < R->Goods.Num() && I < R->Counts.Num(); ++I)
	{
		if (R->Counts[I] > 0 && ei::shops::tradeable(*Data->Game().db, EIUnreal::Utf8(R->Goods[I])))
		{
			Out.Add({R->Goods[I], R->Counts[I]});
		}
	}
	return Out;
}

namespace
{
TArray<FString> PackedPile(const TArray<FString>& Pile)
{
	std::vector<std::string> In;
	for (const FString& S : Pile) In.push_back(TCHAR_TO_UTF8(*S));
	TArray<FString> Out;
	for (const std::string& S : ei::coopguest::packPile(In)) Out.Add(UTF8_TO_TCHAR(S.c_str()));
	return Out;
}
}

bool UEICampSubsystem::SendGuestDeal(ei::coopguest::Order Kind, const FString& A, const FString& B, const TArray<FString>& List1, const TArray<FString>& List2, bool bFlag)
{
	auto* PC = EICoopGuest::Guest(this);
	if (!PC || GuestDealPending()) return false;
	const bool bPile = Kind == ei::coopguest::Order::Trade || Kind == ei::coopguest::Order::Repair;
	const TArray<FString> One = bPile ? PackedPile(List1) : List1, Two = bPile ? PackedPile(List2) : List2;
	if (One.Num() > int32(ei::coopguest::MaxPileEntries) || Two.Num() > int32(ei::coopguest::MaxPileEntries))
	{
		// More kinds than one order carries: refused at once, the pile stays to correct.
		++GuestDealsRefused;
		Sound(TEXT("buttons\\messbox\\cancel.wav"));
		return false;
	}
	if (!EICoopGuest::Send(this, Kind, A, B, FString(), One, Two, bFlag)) return false;
	GuestDeal = PC->LastGuestOrder();
	GuestDealKind = uint8(Kind);
	++GuestDealsSent;
	return false;
}

void UEICampSubsystem::SettleGuestDeal(int64 Acknowledged, int64 Sequence, bool bDone, const FString& Op, const TArray<FString>& Made)
{
	if (!GuestDealPending() || Acknowledged < GuestDeal) return;
	// The host answers every order it read; one it refused before settling has no deal of its own.
	const bool bOk = Sequence == GuestDeal && bDone;
	const uint8 Kind = GuestDealKind;
	GuestDeal = 0;
	GuestDealKind = 0;
	bOk ? ++GuestDealsSettled : ++GuestDealsRefused;
	if (ShowsOwnScreen()) Screen->GuestSettled(Kind, bOk, bOk ? Op : FString(), bOk ? Made : TArray<FString>());
}

bool UEICampSubsystem::Trade(const TArray<FString>& Buy, const TArray<FString>& Sell)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
	if (EICoopGuest::IsGuest(this)) return SendGuestDeal(ei::coopguest::Order::Trade, FString(), FString(), Buy, Sell, false);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIPlayGameState* GS = PlayState();
	FEIShopRecord* R = GS ? GS->Shops.Find(ShopId) : nullptr;
	if (!R || !Data || !Data->IsOpen())
	{
		++TradesRefused;
		return false;
	}
	ei::shops::Shop S = ShopFrom(*R);
	ei::shops::Goods Bag;
	for (const TPair<FString, int32>& P : GS->Bag)
	{
		Bag.push_back({EIUnreal::Utf8(P.Key), P.Value});
	}
	int Money = GS->Money;
	std::vector<std::string> B, Sl;
	for (const FString& It : Buy)
	{
		B.push_back(EIUnreal::Utf8(It));
	}
	for (const FString& It : Sell)
	{
		Sl.push_back(EIUnreal::Utf8(It));
	}
	if (!ei::shops::trade(*Data->Game().db, ShopId, B, Sl, S, Bag, Money, ShopEdition()))
	{
		++TradesRefused;
		return false;
	}
	*R = RecordFrom(S);
	GS->Money = Money;
	GS->Bag.Reset();
	for (const auto& [Id, N] : Bag)
	{
		GS->Bag.Add(EIUnreal::Wide(Id), N);
	}
	DealReceived.Reset();
	for (const FString& It : Buy)
	{
		DealReceived.Add(It.ToLower());
	}
	++Trades;
	return true;
}

bool UEICampSubsystem::Repair(const TArray<FString>& Items)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
	if (EICoopGuest::IsGuest(this)) return SendGuestDeal(ei::coopguest::Order::Repair, FString(), FString(), Items, TArray<FString>(), false);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIPlayGameState* GS = PlayState();
	if (!GS || !Data || !Data->IsOpen() || ShopId == 0)
	{
		++RepairsRefused;
		return false;
	}
	ei::shops::Goods Bag;
	for (const TPair<FString, int32>& P : GS->Bag)
	{
		Bag.push_back({EIUnreal::Utf8(P.Key), P.Value});
	}
	std::vector<std::string> List;
	for (const FString& It : Items)
	{
		List.push_back(EIUnreal::Utf8(It));
	}
	int Money = GS->Money;
	if (!ei::shops::repair(*Data->Game().db, ShopId, List, Bag, Money, ShopEdition()))
	{
		++RepairsRefused;
		return false;
	}
	GS->Money = Money;
	GS->Bag.Reset();
	for (const auto& [Id, N] : Bag)
	{
		GS->Bag.Add(EIUnreal::Wide(Id), N);
	}
	++Repairs;
	return true;
}

bool UEICampSubsystem::Construct(const FString& Bp, const FString& Mat, const FString& Spell, bool bPreferShopMaterials)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
	if (EICoopGuest::IsGuest(this))
	{
		TArray<FString> Enchant;
		if (!Spell.IsEmpty()) Enchant.Add(Spell);
		return SendGuestDeal(ei::coopguest::Order::Construct, Bp, Mat, Enchant, TArray<FString>(), bPreferShopMaterials);
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIPlayGameState* GS = PlayState();
	FEIShopRecord* R = GS ? GS->Shops.Find(ShopId) : nullptr;
	if (!R || !Data || !Data->IsOpen())
	{
		++ConstrRefused;
		return false;
	}
	AEIUnit* Who = Hero();
	ei::shops::Shop S = ShopFrom(*R);
	ei::shops::Goods Bag;
	for (const TPair<FString, int32>& P : GS->Bag)
	{
		Bag.push_back({EIUnreal::Utf8(P.Key), P.Value});
	}
	std::vector<std::string> Known;
	for (int32 I = 0; Who && I < Who->Spells.Num(); ++I)
	{
		Known.push_back(EIUnreal::Utf8(Who->Spells[I]));
	}
	int Money = GS->Money;
	if (!ei::shops::construct(*Data->Game().db, ShopId, EIUnreal::Utf8(Bp), EIUnreal::Utf8(Mat), EIUnreal::Utf8(Spell), S, Bag,
		Who ? &Known : nullptr, Money, ShopEdition(), bPreferShopMaterials))
	{
		++ConstrRefused;
		return false;
	}
	*R = RecordFrom(S);
	GS->Money = Money;
	GS->Bag.Reset();
	for (const auto& [Id, N] : Bag)
	{
		GS->Bag.Add(EIUnreal::Wide(Id), N);
	}
	if (Who)
	{
		Who->Spells.Reset();
		for (const std::string& Sp : Known)
		{
			Who->Spells.Add(EIUnreal::Wide(Sp));
		}
		Who->RefreshLoad();  // each spell is a spell item (ACC-a21dc30)
	}
	{
		FString Code = Spell.ToLower();
		Code.RemoveFromStart(TEXT("spell:"));
		DealReceived = {Bp.ToLower().Mid(3) + TEXT(".") + Mat.ToLower() + (Code.IsEmpty() ? FString() : TEXT("|") + Code)};
	}
	++Constructs;
	return true;
}

TArray<AEIUnit*> UEICampSubsystem::ConstrParty() const
{
	TArray<AEIUnit*> Out;
	if (AEIUnit* Own = StandInHero.Get())
	{
		Out.Add(Own);
		return Out;
	}
	if (bActing)
	{
		if (AEIUnit* Own = Acting.Get())
		{
			Out.Add(Own);
			// Session.party_units(player): its own companions too.
			if (const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
			{
				for (AEIUnit* F : Session->FollowersOf(Session->GuestOwnerOf(Own)))
				{
					if (F->bPlayerUnit && ei::spells::constrMember(F->bPet, F->bScriptControlled)) Out.Add(F);
				}
			}
		}
		return Out;
	}
	if (EICoopGuest::IsGuest(this)) return Out;
	if (const AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits())
		{
			if (U.IsValid() && U->bPlayerUnit && ei::spells::constrMember(U->bPet, U->bScriptControlled))
			{
				Out.Add(U.Get());
			}
		}
	}
	return Out;
}

TArray<FEICharacterView> UEICampSubsystem::PartyCharacters(bool Constructor) const
{
    TArray<FEICharacterView> Out;
    if(auto* Guest=(!bActing && !StandInHero.IsValid())?EICoopGuest::Guest(this):nullptr)
    {
        const auto* Party = Guest->GuestParty();
        if (!Party) return Out;
        const auto& View = *Party;
        if (!PartyCache || PartySerial != Guest->GuestCharacterRevision() || PartyEpoch != Guest->GuestCharacterEpoch()
            || PartyCache->ContainsByPredicate([&](const FEICharacterView& Character)
            {
                return !Character.MatchesField(Guest->HUDView(int64(Character.Equipment.Entity)));
            }))
        {
            const auto Previous=PartyCache;
            PartyCache=MakeShared<TArray<FEICharacterView>>();
            const auto Add=[&](const FEISavedUnit& Record,int64 Entity)
            {
                const auto* Old=Previous?Previous->FindByPredicate([&](const FEICharacterView& C){return C.Equipment.Entity==uint64(Entity);}):nullptr;
                PartyCache->Add(EICharacterView::FromRecord(this,Record,Entity,Guest->GuestCharacterEpoch(),Guest->HUDView(Entity),Old));
            };
            Add(View.Hero, View.TutorialHero);
            for(int32 I=0;I<View.Followers.Num() && I<View.FollowerEntities.Num();++I)
                Add(View.Followers[I],View.FollowerEntities[I]);
            PartySerial=Guest->GuestCharacterRevision();PartyEpoch=Guest->GuestCharacterEpoch();
        }
        for(const auto& Character:*PartyCache)
        {
            // The host's rule (ConstrParty, Roster) on this seat's records: the constructor's party (CL-350) and the
            // shop's best knowledge (CL-508: pets had counted here).
            // The field can release or transfer a follower before the next character revision.
            const int64 Entity = int64(Character.Equipment.Entity);
            if (!Guest->GuestOwnView(Entity)) continue;
            const int32 I=View.FollowerEntities.IndexOfByKey(Entity);
            if(Character.Ready && (I==INDEX_NONE
                || ei::spells::constrMember(View.Followers[I].IsPet(),View.Followers[I].bControlled)))Out.Add(Character);
        }
        return Out;
    }
    for(auto* Unit:Constructor?ConstrParty():Roster())Out.Add(EICharacterView::FromNative(Unit));
    return Out;
}

ei::spells::Limits UEICampSubsystem::PartyLimits(const FString& Spell) const
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		return {};
	}
	const ei::Database& Db = *Data->Game().db;
	const std::string Sub = ei::spells::parse(Db, EIUnreal::Utf8(Spell)).subtype;
	std::vector<ei::spells::PartyHero> Party;
    for (const FEICharacterView& Character : PartyCharacters(true))
        Party.push_back({ei::spells::knowledge(Db,Character.Training,Character.Stats.Intel,Sub),Character.Stats.MaxMana,float(Character.Stats.Intel)});
	return ei::spells::partyLimits(Party);
}

bool UEICampSubsystem::SpellConstr(const ei::camp::SpellPile& Pile, FString& Op, TArray<FString>& Made)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
	if (EICoopGuest::IsGuest(this))
	{
		TArray<FString> Runes, From;
		for (const std::string& R : Pile.runes) Runes.Add(EIUnreal::Wide(R));
		for (const std::string& R : Pile.runeFrom) From.Add(EIUnreal::Wide(R));
		return SendGuestDeal(ei::coopguest::Order::SpellConstr, EIUnreal::Wide(Pile.item()), EIUnreal::Wide(Pile.from), Runes, From, !Pile.ready);
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIPlayGameState* GS = PlayState();
	FEIShopRecord* R = GS ? GS->Shops.Find(ShopId) : nullptr;
	if (!R || !Data || !Data->IsOpen() || Pile.empty() || !SpellGroup() || NoConstr())
	{
		++SpellConstrRefused;
		return false;
	}
	AEIUnit* Who = Hero();
	std::vector<ei::shops::SpellPiece> Pieces = {{Pile.item(), Pile.from}};
	for (size_t I = 0; I < Pile.runes.size(); ++I)
	{
		Pieces.push_back({Pile.runes[I], Pile.runeFrom[I]});
	}
	ei::shops::Shop S = ShopFrom(*R);
	ei::shops::Goods Bag;
	for (const TPair<FString, int32>& P : GS->Bag)
	{
		Bag.push_back({EIUnreal::Utf8(P.Key), P.Value});
	}
	std::vector<std::string> Known;
	for (int32 I = 0; Who && I < Who->Spells.Num(); ++I)
	{
		Known.push_back(EIUnreal::Utf8(Who->Spells[I]));
	}
	int Money = GS->Money;
	ei::shops::SpellMade Result;
	const ei::spells::Limits Party = PartyLimits(EIUnreal::Wide(Pile.spell));
	if (!ei::shops::spellConstr(*Data->Game().db, ShopId, Pieces, Party, S, Bag, Who ? &Known : nullptr, Money, Result, ShopEdition()))
	{
		++SpellConstrRefused;
		return false;
	}
	*R = RecordFrom(S);
	GS->Money = Money;
	GS->Bag.Reset();
	for (const auto& [Id, N] : Bag)
	{
		GS->Bag.Add(EIUnreal::Wide(Id), N);
	}
	if (Who)
	{
		Who->Spells.Reset();
		for (const std::string& Sp : Known)
		{
			Who->Spells.Add(EIUnreal::Wide(Sp));
		}
		Who->RefreshLoad();  // each spell is a spell item (ACC-a21dc30)
	}
	Op = EIUnreal::Wide(Result.op);
	Made.Reset();
	for (const std::string& It : Result.items)
	{
		Made.Add(EIUnreal::Wide(It));
	}
	++SpellConstructs;
	return true;
}

bool UEICampSubsystem::Deconstruct(const FString& Item, bool bFromShop)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
	if (EICoopGuest::IsGuest(this)) return SendGuestDeal(ei::coopguest::Order::Deconstruct, Item, FString(), TArray<FString>(), TArray<FString>(), bFromShop);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIPlayGameState* GS = PlayState();
	if (!GS || !Data || !Data->IsOpen() || ShopId == 0)
	{
		++ConstrRefused;
		return false;
	}
	ei::shops::Goods Bag;
	for (const TPair<FString, int32>& P : GS->Bag)
	{
		Bag.push_back({EIUnreal::Utf8(P.Key), P.Value});
	}
	int Money = GS->Money;
	const ei::Database& Db = *Data->Game().db;
	FEIShopRecord* R = bFromShop ? GS->Shops.Find(ShopId) : nullptr;
	ei::shops::Shop S = R ? ShopFrom(*R) : ei::shops::Shop();
	if (bFromShop ? !R || !ei::shops::deconstructGoods(Db, ShopId, EIUnreal::Utf8(Item), S, Bag, Money, ShopEdition())
		: !ei::shops::deconstruct(Db, ShopId, EIUnreal::Utf8(Item), Bag, Money, ShopEdition()))
	{
		++ConstrRefused;
		return false;
	}
	if (R) *R = RecordFrom(S);
	GS->Money = Money;
	GS->Bag.Reset();
	for (const auto& [Id, N] : Bag)
	{
		GS->Bag.Add(EIUnreal::Wide(Id), N);
	}
	DealReceived = {EIUnreal::Wide(ei::shops::blueprintOf(Db, EIUnreal::Utf8(Item))),
		EIUnreal::Wide("material." + ei::shops::materialOf(Db, EIUnreal::Utf8(Item)))};
	if (const std::string Sp = ei::shops::spellOf(EIUnreal::Utf8(Item)); !Sp.empty())
	{
		DealReceived.Add(EIUnreal::Wide("spell:" + Sp));
	}
	++Deconstructs;
	return true;
}

TArray<FString> UEICampSubsystem::WornItems() const
{
	TArray<FString> Out;
	if (const FEICharacterView* U = Character())
	{
		for (int32 I = 0; I < U->Weapons.Num(); ++I)
		{
			// AUD-661b457: worn as stored, so the quote offers only what the settlement accepts.
			if (U->WeaponWear.IsValidIndex(I) && ei::camp::wornForRepair(U->WeaponWear[I]))
			{
				Out.Add(EIUnreal::Wide(ei::camp::withWear(EIUnreal::Utf8(U->Weapons[I]), U->WeaponWear[I])));
			}
		}
		for (int32 I = 0; I < U->Armors.Num(); ++I)
		{
			if (U->ArmorWear.IsValidIndex(I) && ei::camp::wornForRepair(U->ArmorWear[I]))
			{
				Out.Add(EIUnreal::Wide(ei::camp::withWear(EIUnreal::Utf8(U->Armors[I]), U->ArmorWear[I])));
			}
		}
	}
	return Out;
}

bool UEICampSubsystem::RepairAll(const TArray<FString>* Quoted)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
	// The guest sends the list its quote priced (Session: the exact items); the host settles only that list.
	if (EICoopGuest::IsGuest(this)) return SendGuestDeal(ei::coopguest::Order::RepairAll, FString(), FString(), WornItems(), TArray<FString>(), false);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIPlayGameState* GS = PlayState();
	AEIUnit* U = Hero();
	const TArray<FString> Worn = WornItems();
	if (!GS || !U || !Data || !Data->IsOpen() || ShopId == 0 || Worn.IsEmpty() || NoConstr() || (Quoted && *Quoted != Worn))
	{
		++RepairsRefused;
		return false;
	}
	// The hero's lists with their wear marks; repaired pieces lose theirs.
	auto Weapons = EIUnreal::PackWornItems(U->Weapons, U->WeaponWear);
	auto Armors = EIUnreal::PackWornItems(U->Armors, U->ArmorWear);
	std::vector<std::string> Items;
	for (const FString& It : Worn)
	{
		Items.push_back(EIUnreal::Utf8(It));
	}
	int Money = GS->Money;
	if (!ei::shops::repair(*Data->Game().db, ShopId, Items, {&Weapons, &Armors}, Money, ShopEdition()))
	{
		++RepairsRefused;
		return false;
	}
	GS->Money = Money;
	for (int32 I = 0; I < U->Weapons.Num() && size_t(I) < Weapons.size(); ++I)
	{
		if (U->WeaponWear.IsValidIndex(I))
		{
			U->WeaponWear[I] = ei::camp::wearOf(Weapons[size_t(I)]);
		}
	}
	for (int32 I = 0; I < U->Armors.Num() && size_t(I) < Armors.size(); ++I)
	{
		if (U->ArmorWear.IsValidIndex(I))
		{
			U->ArmorWear[I] = ei::camp::wearOf(Armors[size_t(I)]);
		}
	}
	// AUD-6cf7b87: only the wear changed; the stats and load follow, the figure that shows the same pieces stays (the
	// figure has no wear in it). Before: a whole new rig on every Repair All.
	U->RefreshEquipment(true);
	++Repairs;
	return true;
}

static float ScriptVar(const UObject* Context, const TCHAR* Name)
{
	// PAR-5c6eddb: one key read on either seat (Var reads the host's table or a guest's copy), not a copy of the
	// whole table each time; camp_view.gd's get_var reads the key the same way.
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Context);
	return Script ? Script->Var(TCHAR_TO_UTF8(Name)) : 0.0f;
}

bool UEICampSubsystem::ItemGroup() const
{
	return ShopId != 0 && ei::camp::groupOffered(ei::shops::sellsItems(ShopId, ShopEdition()), ScriptVar(this, TEXT("i.offitemconstr")), ScriptVar(this, TEXT("i.onitemconstr")));
}

bool UEICampSubsystem::SpellGroup() const
{
	return ShopId != 0 && ei::camp::groupOffered(ei::shops::sellsSpells(ShopId, ShopEdition()), ScriptVar(this, TEXT("i.offspellconstr")), ScriptVar(this, TEXT("i.onspellconstr")));
}

bool UEICampSubsystem::NoConstr() const
{
	return FMath::IsNearlyEqual(ScriptVar(this, TEXT("i.noconstr")), 1.0f);
}

TArray<TPair<FString, int32>> UEICampSubsystem::BagItems() const
{
	TArray<TPair<FString, int32>> Out;
	if (const AEIPlayGameState* GS = PlayState())
	{
		for (const TPair<FString, int32>& Item : GS->Bag)
		{
			if (Item.Value > 0)
			{
				Out.Add({Item.Key, Item.Value});
			}
		}
	}
	return Out;
}

void UEICampSubsystem::Sound(const FString& Wav)
{
	if (bActing)
	{
		return;  // the guest's screen makes its own sounds
	}
	FString File = Wav;
	File.Split(TEXT("\\"), nullptr, &File, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
	PressSounds.Add(File);
	if (PressSounds.Num() > 16)
	{
		PressSounds.RemoveAt(0);
	}
	UEIAudioSubsystem::Ui(this, Wav);
}

void UEICampSubsystem::AddToBag(const FString& Item)
{
	if (AEIPlayGameState* GS = PlayState())
	{
		GS->Bag.FindOrAdd(Item) += 1;
	}
	if (ShowsOwnScreen())
	{
		Screen->Received(Item);
	}
}

FString UEICampSubsystem::BagEntry(const FString& Item) const
{
	// Session.find_item: the bag's own string; a charge recharges every tick.
	const AEIPlayGameState* GS = PlayState();
	if (!GS || GS->Bag.Contains(Item))
	{
		return Item;
	}
	TArray<FString> Keys;
	GS->Bag.GetKeys(Keys);
	std::vector<std::string> List;
	for (const FString& K : Keys)
	{
		List.push_back(EIUnreal::Utf8(K));
	}
	const int Found = ei::camp::findEntry(List, EIUnreal::Utf8(Item));
	return Found >= 0 ? Keys[Found] : Item;
}

bool UEICampSubsystem::TakeFromBag(const FString& Item)
{
	AEIPlayGameState* GS = PlayState();
	const FString Entry = BagEntry(Item);
	int32* Count = GS ? GS->Bag.Find(Entry) : nullptr;
	if (!Count || *Count <= 0)
	{
		return false;
	}
	if (--*Count <= 0)
	{
		GS->Bag.Remove(Entry);
	}
	return true;
}

namespace
{
// Spells.usable_by for the hero's training, intelligence and mana; false for no spell.
bool SpellUsable(const ei::Database& Db,const FEICharacterView& U,const FString& Spell)
{
    return ei::spells::usableBy(Db,U.Training,U.Stats.Intel,U.Stats.MaxMana,EIUnreal::Utf8(Spell),U.SchoolSkills);  // as AEIUnit::CanUseSpell
}

}  // namespace

bool UEICampSubsystem::BagSpellRefused(const FString& Item) const
{
	const FEICharacterView* U = Character();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	if (Item.IsEmpty() || !U || !Db || !U->HasTraining())
	{
		return false;
	}
	// As PressSpell from the bag: not a spell the hero can use, or the eight hands full (CL-348: the same rule).
	const FString Spell = Item.StartsWith(TEXT("spell:")) ? Item.RightChop(6) : FString();
	return ei::camp::spellPress(true, SpellUsable(*Db, *U, Spell), U->Spells.Num()) != ei::camp::SpellPress::Learn;
}

void UEICampSubsystem::PressSpell(const FString& Item, bool bFromBag)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
	const auto* View=Character();
    AEIUnit* U=View?View->Equipment.Native.Get():nullptr;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	if (!View || !Db || !View->HasTraining())
	{
		return;
	}
	const FString Spell = Item.StartsWith(TEXT("spell:")) ? Item.RightChop(6) : FString();
	LastPress = FString::Printf(TEXT("%s %s -> "), bFromBag ? TEXT("bag") : TEXT("known"), *Item);
	// CL-348: one press rule and its sound for the host and a guest's screen (ei::camp::spellPress).
	ei::camp::SpellPress P = ei::camp::spellPress(bFromBag, !bFromBag || SpellUsable(*Db, *View, Spell), View->Spells.Num());
	if (!CampAvailable()) P = ei::camp::SpellPress::Refuse;
	Sound(UTF8_TO_TCHAR(ei::camp::spellPressSound(P)));
	if (P == ei::camp::SpellPress::Refuse)
	{
		++Refusals;
		LastPress += TEXT("refused");
		return;
	}
	if (P == ei::camp::SpellPress::Full)
	{
		// The put-on sound, then the eight hands keep it in the bag.
		++Full;
		LastPress += TEXT("full");
		return;
	}
    if(EICoopGuest::IsGuest(this))
    {
        if (!EICoopGuest::Send(this,ei::coopguest::Order::PressSpell,Item,{},{},{},{},bFromBag)) return;
        LastPress+=TEXT("pending");return;
    }
    if(!U)return;
	if (P == ei::camp::SpellPress::Learn)
	{
		if (TakeFromBag(Item))
		{
			U->Spells.Add(Spell.ToLower());
			U->RefreshLoad();  // each spell is a spell item (ACC-a21dc30)
			++SpellLearns;
			LastPress += TEXT("learn");
		}
		return;
	}
	const int32 Known = U->Spells.IndexOfByPredicate([&Spell](const FString& S) { return S.Equals(Spell, ESearchCase::IgnoreCase); });
	if (Known != INDEX_NONE)
	{
		U->Spells.RemoveAt(Known);
		U->RefreshLoad();
		AddToBag(TEXT("spell:") + Spell);
		++SpellUnlearns;
		LastPress += TEXT("unlearn");
	}
}

ei::camp::Press UEICampSubsystem::EquipmentPress(const ei::Database& Db, const FEICharacterView& View,
	const std::string& Id, const std::string& Kind, bool bFromBag, bool bBelt)
{
	const bool bBroken = bFromBag && ei::play::itemBroken(Db, Id, ei::camp::wearOf(Id));
	return ei::camp::press(Kind, bFromBag, bBroken, bBelt, View.Weapons.Num(), View.QuickItems.Num());
}

void UEICampSubsystem::Press(const FString& PressedItem, const FString& Where)
{
    CharacterFrame=MAX_uint64;
    ON_SCOPE_EXIT { CharacterFrame=MAX_uint64; };
	const FString Item = Where == TEXT("bag") ? BagEntry(PressedItem) : PressedItem;
	const auto* View=Character();
    AEIUnit* U=View?View->Equipment.Native.Get():nullptr;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	if (!View || !Db || Item.IsEmpty())
	{
		return;
	}
	if (!bActing && Screen.IsValid() && Screen->IsSkills())
	{
		PressSpell(Item, Where == TEXT("bag"));
		return;
	}
	const std::string Id = EIUnreal::Utf8(Item);
	const std::string Kind = ei::play::itemKind(*Db, Id);
	const ei::camp::Press P = EquipmentPress(*Db, *View, Id, Kind, Where == TEXT("bag"), Where == TEXT("belt"));
	LastPress = FString::Printf(TEXT("%s %s -> "), *Where, *Item);
	// CL-349: the press's sounds, one rule for the host and a guest's screen; an armour put on also takes the worn
	// piece of its slot off.
	bool bReplacesWorn = false;
	if (P == ei::camp::Press::Equip && Kind != "weapon")
	{
		const int32 Type = ei::camp::armorType(*Db, Id);
		for (const FString& Worn : View->Armors)
			bReplacesWorn = bReplacesWorn || ei::camp::armorType(*Db, EIUnreal::Utf8(Worn)) == Type;
	}
	const auto PressSound = [this, P, bReplacesWorn]
	{
		for (const char* Wav : ei::camp::pressSounds(P, bReplacesWorn)) Sound(UTF8_TO_TCHAR(Wav));
	};
	// _press: what the screen refuses, and everything outside a village or the map's camp.
	if (P == ei::camp::Press::Refuse || !CampAvailable())
	{
		++Refusals;
		LastPress += TEXT("refused");
		PressSound();
		return;
	}
    if(EICoopGuest::IsGuest(this))
    {
        if(P==ei::camp::Press::Full){++Full;LastPress+=TEXT("full");PressSound();return;}
        if (!EICoopGuest::Send(this,ei::coopguest::Order::Press,Item,Where)) return;
        PressSound();
        LastPress+=TEXT("pending");return;
    }
    if(!U)return;
	// The worn lists keep wear apart, the charge on the entry ("<id>@0~<spent>").
	const FString Plain = EIUnreal::Wide(ei::shops::repaired(Id));
	PressSound();
	switch (P)
	{
	case ei::camp::Press::Full:
		// The put-on sound, then the full weapon list or belt keeps it in the bag.
		++Full;
		LastPress += TEXT("full");
		return;
	case ei::camp::Press::Equip:
	{
		const float Lost = ei::camp::wearOf(Id);
		if (!TakeFromBag(Item))
		{
			return;
		}
		if (Kind == "weapon")
		{
			// Session "equip": appended to the cells and the carried list.
			U->AppendEquippedWeapon(Plain, Lost);
		}
		else
		{
			// The worn piece of the same slot goes to the bag.
			const int32 Type = ei::camp::armorType(*Db, Id);
			U->ArmorWear.SetNum(U->Armors.Num());
			for (int32 I = U->Armors.Num() - 1; I >= 0; --I)
			{
				if (ei::camp::armorType(*Db, EIUnreal::Utf8(U->Armors[I])) == Type)
				{
					AddToBag(EIUnreal::Wide(ei::camp::withWear(EIUnreal::Utf8(U->Armors[I]), U->ArmorWear[I])));
					U->Armors.RemoveAt(I);
					U->ArmorWear.RemoveAt(I);
				}
			}
			U->Armors.Add(Plain);
			U->ArmorWear.Add(Lost);
		}
		U->RefreshEquipment();
		++Equips;
		LastPress += TEXT("equip");
		return;
	}
	case ei::camp::Press::GiveQuick:
		if (TakeFromBag(Item))
		{
			U->QuickItems.Add(Item);
			U->RefreshLoad();
			++BeltGives;
			LastPress += TEXT("belt");
		}
		return;
	case ei::camp::Press::TakeQuick:
	{
		const int32 Q = U->FindQuick(Item);
		if (Q != INDEX_NONE)
		{
			AddToBag(U->QuickItems[Q]);
			U->QuickItems.RemoveAt(Q);
			U->RefreshLoad();
			++BeltTakes;
			LastPress += TEXT("bag");
		}
		return;
	}
	case ei::camp::Press::Unequip:
	{
		// Session.find_item on the worn entry the cell shows: the copy with that wear, else any copy (discharged gear is the
		// same piece whatever its charge). AUD-7c914c6: a plain match took the first copy.
		auto Find = [&Id](const TArray<FString>& List, const TArray<float>& Wear)
		{
			std::vector<std::string> Entries;
			for (const FString& S : List)
			{
				Entries.push_back(EIUnreal::Utf8(S));
			}
			const int Found = ei::camp::findWorn(Entries, std::vector<float>(Wear.GetData(), Wear.GetData() + Wear.Num()), Id);
			return Found >= 0 ? int32(Found) : int32(INDEX_NONE);
		};
		if (const int32 Wi = Find(U->Weapons, U->WeaponWear); Wi != INDEX_NONE)
		{
			const float Wear = U->WeaponWear.IsValidIndex(Wi) ? U->WeaponWear[Wi] : 0.0f;
			AddToBag(EIUnreal::Wide(ei::camp::withWear(EIUnreal::Utf8(U->Weapons[Wi]), Wear)));
			U->RemoveEquippedWeapon(Wi, true);
		}
		else if (const int32 Ai = Find(U->Armors, U->ArmorWear); Ai != INDEX_NONE)
		{
			U->ArmorWear.SetNum(U->Armors.Num());
			AddToBag(EIUnreal::Wide(ei::camp::withWear(EIUnreal::Utf8(U->Armors[Ai]), U->ArmorWear[Ai])));
			U->Armors.RemoveAt(Ai);
			U->ArmorWear.RemoveAt(Ai);
		}
		else
		{
			return;
		}
		U->RefreshEquipment();
		++Unequips;
		LastPress += TEXT("unequip");
		return;
	}
	default:
		return;
	}
}

ei::shops::Edition UEICampSubsystem::ShopEdition() const
{
	if (EILmp::Active(this) || EIMods::Current().fourMixedShops) return ei::shops::Edition::Network;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	return Data && Data->IsOpen() && Data->Game().officialAstral ? ei::shops::Edition::Astral : ei::shops::Edition::Campaign;
}
