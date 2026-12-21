// The Multiplayer screen's state and the normal player route into a session:
// MainMenu's _host / _join / _start_coop / _leave_net / _stop_net.
#include "EICoopFrontend.h"
#include "EIServer.h"
#include "EICoopSessionCharacter.h"
#include "EIAtomicFile.h"
#include "Misc/ScopeExit.h"
#include "EIMods.h"
#include "EIMessageBox.h"
#include "EIArenaOnline.h"
#include "EILmp.h"
#include "EICoopGuest.h"
#include "EICoopMenuDriver.h"
#include "EICoopNetServices.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EIGameData.h"
#include "EIMenuGameMode.h"
#include "EICredits.h"
#include "EIPlayGameState.h"
#include "Components/AudioComponent.h"
#include "GameFramework/GameStateBase.h"
#include "EINetworkPanel.h"
#include "EIOptions.h"
#include "EIRulesProfiles.h"
#include "EISaveScreens.h"
#include "EISaveGame.h"
#include "EIFormats_campaignprofile.h"
#include "EIFormats_coopguest.h"
#include "EIUnitView.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "IPAddress.h"
#include "Kismet/GameplayStatics.h"
#include "EngineLogs.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "SocketSubsystem.h"

// Enter opens the chat line, Backspace clears the chat lines: only over the game
// view, so a dialog's own keys and fields keep working.
class FEICoopInput : public IInputProcessor
{
public:
	explicit FEICoopInput(UEICoopFrontend* InFrontend) : Frontend(InFrontend) {}
	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	virtual bool HandleKeyDownEvent(FSlateApplication& App, const FKeyEvent& E) override
	{
		auto* Fe = Frontend.Get();
		if (!Fe) return false;
		// Over the game view only: a focused panel (the conversation, the camp) asks the same rule in its own key
		// order, and a dialog's own fields keep their keys.
		const TSharedPtr<SWidget> Focus = App.GetKeyboardFocusedWidget();
		const bool bGameView = !Focus.IsValid() || Focus->GetTypeAsString() == TEXT("SViewport");
		return bGameView && Fe->HandleChatKey(E);
	}
	virtual bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent& E) override
	{
		auto* Fe = Frontend.Get();
		if (!Fe || !Fe->InGame() || !Fe->Overlay().IsValid() || E.GetEffectingButton() != EKeys::LeftMouseButton) return false;
		const auto Overlay = Fe->Overlay();
		// direct_control.gd _input: "Captured clicks must not activate a HUD widget under the screen centre." In
		// mouse look (first or third person) each seat hides its pointer and a left press strikes; the hidden
		// pointer's last spot could sit on the plate, and the list then took the keys (CL-221).
		const APlayerController* Seat = Fe->GetGameInstance() ? Fe->GetGameInstance()->GetFirstLocalPlayerController() : nullptr;
		if (Seat && !Seat->ShouldShowMouseCursor()) return false;
		if (Overlay->PlayersOpen() || !Overlay->PlayersPlateAt(E.GetScreenSpacePosition())) return false;
		Overlay->OpenPlayers();
		return true;
	}
private:
	TWeakObjectPtr<UEICoopFrontend> Frontend;
};

namespace
{
FString ProfilePath() {return FPaths::GetPath(EIOptions::Path()) / TEXT("EINetwork.cfg");}
UWorld* CurrentWorld(const UGameInstance* Instance) {return Instance ? Instance->GetWorld() : nullptr;}
APlayerController* LocalController(const UGameInstance* Instance) {return Instance ? Instance->GetFirstLocalPlayerController(Instance->GetWorld()) : nullptr;}
}

UEICoopFrontend* UEICoopFrontend::Get(const UObject* Context)
{
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UEICoopFrontend>() : nullptr;
}
void UEICoopFrontend::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LanDiscovery = MakeShared<FEICoopLan>(this);
	if (!EIServer::Requested())
	{
		LoadProfile();
		DirectoryClient = MakeShared<FEICoopDirectory>(this);
		UpnpClient = MakeShared<FEICoopUpnp>(this);
	}
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEICoopFrontend::Tick));
	if (GEngine)
	{
		NetFailureHandle = GEngine->OnNetworkFailure().AddUObject(this, &UEICoopFrontend::NetworkFailure);
		TravelFailureHandle = GEngine->OnTravelFailure().AddUObject(this, &UEICoopFrontend::TravelFailure);
	}
	if (!EIServer::Requested() && FSlateApplication::IsInitialized())
	{
		Input = MakeShared<FEICoopInput>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(Input);
	}
}
void UEICoopFrontend::Deinitialize()
{
	LoginLog.Reset();
	FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	if (GEngine)
	{
		GEngine->OnNetworkFailure().Remove(NetFailureHandle);
		GEngine->OnTravelFailure().Remove(TravelFailureHandle);
	}
	if (Input.IsValid() && FSlateApplication::IsInitialized()) FSlateApplication::Get().UnregisterInputPreProcessor(Input);
	if (DirectoryClient.IsValid()) DirectoryClient->Release();
	if (UpnpClient.IsValid()) UpnpClient->Stop();
	LanDiscovery.Reset();
	Super::Deinitialize();
}
void UEICoopFrontend::LoadProfile()
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *ProfilePath())) return;
	for (const FString& Line : Lines)
	{
		FString Key, Value;
		if (!Line.Split(TEXT("="), &Key, &Value)) continue;
		if (Key == TEXT("name")) PlayerName = Value;
		else if (Key == TEXT("address")) Book.Add(Value);
		else if (Key == TEXT("directory_url")) DirectoryUrl = Value;
		else if (Key == TEXT("directory_address")) DirectoryAddress = Value;
		else if (Key == TEXT("directory_public")) bDirectoryPublic = Value == TEXT("1");
		else if (Key == TEXT("class")) SavedHeroClass = Value;
	}
	if (!Book.IsEmpty()) Address = Book[0];
}
void UEICoopFrontend::SaveProfile() const
{
	TArray<FString> Lines;
	Lines.Add(TEXT("name=") + PlayerName);
	for (const FString& A : Book) Lines.Add(TEXT("address=") + A);
	Lines.Add(TEXT("directory_url=") + DirectoryUrl);
	Lines.Add(TEXT("directory_address=") + DirectoryAddress);
	Lines.Add(FString(TEXT("directory_public=")) + (bDirectoryPublic ? TEXT("1") : TEXT("0")));
	if (!SavedHeroClass.IsEmpty()) Lines.Add(TEXT("class=") + SavedHeroClass);
	FFileHelper::SaveStringArrayToFile(Lines, *ProfilePath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
void UEICoopFrontend::RememberAddress(const FString& Value)
{
	std::vector<std::string> List;
	for (const FString& A : Book) List.push_back(TCHAR_TO_UTF8(*A));
	ei::netmenu::remember(List, TCHAR_TO_UTF8(*Value));
	Book.Reset();
	for (const auto& A : List) Book.Add(UTF8_TO_TCHAR(A.c_str()));
	SaveProfile();
}
void UEICoopFrontend::RemoveAddress(int32 Index)
{
	if (Book.IsValidIndex(Index)) {Book.RemoveAt(Index);SaveProfile();}
}
TArray<FString> UEICoopFrontend::ClassChoices() const
{
	// Session.coop_classes: those the open edition's database has.
	TArray<FString> Out;
	const UWorld* World = CurrentWorld(GetGameInstance());
	auto* Data = World ? UEIGameDataSubsystem::Get(World) : nullptr;
	for (const auto& Entry : EICoopSessionCharacter::Classes(Data)) Out.Add(Entry.Key);
	if (Out.IsEmpty()) Out.Add(TEXT("Human Hero"));  // Session.coop_classes' fallback
	return Out;
}
bool UEICoopFrontend::CampaignOnly() const
{
	const UWorld* World = CurrentWorld(GetGameInstance());
	const auto* Data = World ? UEIGameDataSubsystem::Get(World) : nullptr;
	return Data && Data->IsOpen() && Data->CampaignId() == TEXT("lost_in_astral");
}
FString UEICoopFrontend::ModeError(ei::netmenu::Page P) const
{
	// NetworkPanel._mode_off: LmpMode.unavailable_reason.
	FString Why;
	if (ei::netmenu::lmpPage(P))
		if (const auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>()) Lmp->Available(&Why);
	return Why;
}
FString UEICoopFrontend::HeroClass() const
{
	const TArray<FString> Choices = ClassChoices();
	return Choices.IsEmpty() ? FString() : Choices[FMath::Clamp(Hero, 0, Choices.Num() - 1)];
}
void UEICoopFrontend::StepHeroClass(int32 Step)
{
	const int32 N = ClassChoices().Num();
	if (N <= 0) return;
	Hero = ((Hero + Step) % N + N) % N;
	SavedHeroClass = HeroClass();
	SaveProfile();
}
void UEICoopFrontend::ResolveHeroClass()
{
	std::vector<std::string> Choices;
	for (const FString& C : ClassChoices()) Choices.push_back(TCHAR_TO_UTF8(*C));
	Hero = ei::netmenu::classIndex(Choices, TCHAR_TO_UTF8(*SavedHeroClass));
}
FString UEICoopFrontend::ClassTitle(const FString& Prototype) const
{
	const UWorld* World = CurrentWorld(GetGameInstance());
	auto* Data = World ? UEIGameDataSubsystem::Get(World) : nullptr;
	const FString Title = Data && Data->IsOpen() ? Data->UnitTitle(Prototype) : FString();
	return Title.IsEmpty() ? Prototype.Replace(TEXT("Human Mercenary "), TEXT("")) : Title;
}
FString UEICoopFrontend::PendingCharacter() const
{
	if (!bJoining) return FString();
	if (const auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>(); Lmp && Lmp->Active())
	{
		ei::lmp::Character C;
		return Lmp->SelectedCharacter(C) ? FString(UTF8_TO_TCHAR(C.prototype.c_str())) : FString();
	}
	return HeroClass();
}
const TCHAR* UEICoopFrontend::NewHeroSlot = TEXT("new");
TArray<FString> UEICoopFrontend::BringChoices() const
{
	TArray<FString> Out;
	Out.Add(FString());
	Out.Add(NewHeroSlot);
	for (const FString& Slot : StartSlots) if (!Slot.IsEmpty()) Out.Add(Slot);
	return Out;
}
FString UEICoopFrontend::BringTitle() const {return BringTitleOf(BringSlot);}
FString UEICoopFrontend::BringTitleOf(const FString& Slot) const
{
	// NetworkPanel._bring_title.
	if (Slot.IsEmpty()) return EIText::T(TEXT("A co-op hero (nothing kept)"));
	if (Slot == NewHeroSlot)
	{
		// CampaignState.hero_name: Kir in Lost in Astral (CL-216: the list said "a new Zak" there).
		const UWorld* World = CurrentWorld(GetGameInstance());
		const FString HeroTitle = World ? EIUnitView::CampaignHeroName(World) : FString();
		return EIText::T(TEXT("A new %s (start fresh)")).Replace(TEXT("%s"), HeroTitle.IsEmpty() ? TEXT("Zak") : *HeroTitle);
	}
	const int32 At = StartSlots.IndexOfByKey(Slot);
	return EIText::T(TEXT("Hero from the save “%s”")).Replace(TEXT("%s"), StartTitles.IsValidIndex(At) ? *StartTitles[At] : *Slot);
}
FString UEICoopFrontend::BringHint() const
{
	if (BringSlot.IsEmpty()) return EIText::T(TEXT("A hero of the class below, made for this game; nothing is kept afterwards."));
	if (BringSlot == NewHeroSlot) return EIText::T(TEXT("A new hero at the start of this story. Progress returns in a new save “Co-op: <host>”."));
	return EIText::T(TEXT("Bring this save's hero and equipment. New progress returns in a separate save “Co-op: <host>”; this save stays unchanged."));
}
void UEICoopFrontend::ReceiveHeroOffers(const TArray<FEICoopHeroOffer>& Offers, bool bRefused)
{
	HeroOffers = Offers;
	if (bRefused)
	{
		bHeroAnswered = false;
		bHeroRefused = true;
		Status = EIText::T(TEXT("Another player took that hero. Choose again."));
	}
	const TArray<FString> Choices = HeroChoices();
	if (Choices.Contains(HeroPick) && !HeroPickTaken()) return;
	// The hero of this player's name, else the first free one, else a new hero.
	HeroPick = TEXT("new");
	const FString Mine = PlayerName.TrimStartAndEnd().ToLower();
	for (const FEICoopHeroOffer& O : HeroOffers)
		if (!O.bOccupied && O.Key == Mine) {HeroPick = TEXT("offer:") + O.Key;return;}
	for (const FEICoopHeroOffer& O : HeroOffers)
		if (!O.bOccupied) {HeroPick = TEXT("offer:") + O.Key;return;}
}
TArray<FString> UEICoopFrontend::HeroChoices() const
{
	TArray<FString> Out;
	for (const FEICoopHeroOffer& O : HeroOffers) Out.Add(TEXT("offer:") + O.Key);
	Out.Add(TEXT("new"));
	for (const FString& Slot : StartSlots) if (!Slot.IsEmpty()) Out.Add(TEXT("import:") + Slot);
	return Out;
}
FString UEICoopFrontend::HeroTitleOf(const FString& Choice) const
{
	if (Choice.StartsWith(TEXT("offer:")))
	{
		const FString Key = Choice.Mid(6);
		for (const FEICoopHeroOffer& O : HeroOffers)
			if (O.Key == Key)
				return EIText::T(O.bOccupied ? TEXT("%s (another player is this hero)") : TEXT("Continue as %s")).Replace(TEXT("%s"), *O.Name);
		return FString();
	}
	if (Choice == TEXT("new")) return EIText::T(TEXT("Create a new hero"));
	const FString Slot = Choice.Mid(7);
	const int32 At = StartSlots.IndexOfByKey(Slot);
	return EIText::T(TEXT("Import the hero from your save “%s”")).Replace(TEXT("%s"), StartTitles.IsValidIndex(At) ? *StartTitles[At] : *Slot);
}
FString UEICoopFrontend::HeroHint() const
{
	if (HeroPick.StartsWith(TEXT("offer:")))
	{
		const FString Key = HeroPick.Mid(6);
		for (const FEICoopHeroOffer& O : HeroOffers)
		{
			if (O.Key != Key) continue;
			// Its class, experience and gear by their shown names, never the items' ids.
			const UWorld* World = CurrentWorld(GetGameInstance());
			auto* Data = World ? UEIGameDataSubsystem::Get(World) : nullptr;
			TArray<FString> Items;
			for (const FString& Item : O.Gear)
			{
				const std::string Title = Data && Data->IsOpen() ? ei::play::itemTitle(Data->Game(), TCHAR_TO_UTF8(*Item)) : std::string();
				if (!Title.empty()) Items.Add(UTF8_TO_TCHAR(Title.c_str()));
			}
			FString Out = EIText::T(TEXT("%s, %d experience.")).Replace(TEXT("%s"), *ClassTitle(O.Prototype))
				.Replace(TEXT("%d"), *FString::FromInt(FMath::RoundToInt(O.Experience)));
			Out += TEXT(" ") + (Items.IsEmpty() ? EIText::T(TEXT("No equipment.")) : EIText::T(TEXT("Equipment: %s.")).Replace(TEXT("%s"), *FString::Join(Items, TEXT(", "))));
			if (O.bOccupied) Out += TEXT(" ") + EIText::T(TEXT("Another player is playing this hero."));
			return Out;
		}
		return FString();
	}
	if (HeroPick == TEXT("new")) return EIText::T(TEXT("A new hero of the class below, made for this game."));
	return EIText::T(TEXT("Bring this save's hero and equipment. New progress returns in a separate save “Co-op: <host>”; this save stays unchanged."));
}
bool UEICoopFrontend::HeroPickTaken() const
{
	if (!HeroPick.StartsWith(TEXT("offer:"))) return false;
	const FString Key = HeroPick.Mid(6);
	for (const FEICoopHeroOffer& O : HeroOffers) if (O.Key == Key) return O.bOccupied;
	return true;
}
void UEICoopFrontend::StepHeroPick(int32 Step)
{
	const TArray<FString> Choices = HeroChoices();
	const int32 N = Choices.Num();
	if (N > 0) HeroPick = Choices[(FMath::Max(0, Choices.IndexOfByKey(HeroPick)) + Step + N) % N];
}
bool UEICoopFrontend::AnswerHero(const UObject* Context)
{
	const UWorld* World = Context ? Context->GetWorld() : CurrentWorld(GetGameInstance());
	auto* PC = World ? Cast<AEICoopSessionPlayerController>(World->GetFirstPlayerController()) : nullptr;
	if (!ChoosingHero() || HeroPickTaken() || !PC) return false;
	bHeroRefused = false;
	if (HeroPick.StartsWith(TEXT("offer:")))
		PC->ServerSessionClaimHero(uint8(ei::coopguest::HeroClaim::Continue), HeroPick.Mid(6));
	else if (HeroPick == TEXT("new"))
	{
		BringSlot.Reset();
		PC->ServerSessionClaimHero(uint8(ei::coopguest::HeroClaim::New), HeroClass());
	}
	else
	{
		BringSlot = HeroPick.Mid(7);
		FEICoopGuestBring Bring;
		if (!TakeBring(PC, Bring)) {Status = EIText::T(TEXT("The source save cannot be read."));return false;}
		PC->ServerGuestBring(EICoopGuest::Pack(Bring));
		PC->ServerSessionClaimHero(uint8(ei::coopguest::HeroClaim::Import), FString());
	}
	bHeroAnswered = true;
	Status.Reset();
	return true;
}
bool UEICoopFrontend::TakeBring(const UObject* Context, FEICoopGuestBring& Out)
{
	if (BringSlot.IsEmpty()) return false;
	UEISaveGame* Brought = nullptr;
	if (EICoopGuest::ReadBring(Context, BringSlot, PlayerName, Out, &Brought))
	{
		// The merges' base, decoded here while the guest joins rather than at the first package (CL-222).
		MergeBase.Reset();
		MergeBaseSlot.Reset();
		if (Brought && UGameplayStatics::SaveGameToMemory(Brought, MergeBase))
		{
			MergeBaseSlot = BringSlot;
			++MergeBaseReads;
		}
		return true;
	}
	Notice(EIText::T(TEXT("Save '%s' not found: joining with a co-op hero.")).Replace(TEXT("%s"), *BringSlot));
	return false;
}
void UEICoopFrontend::MergeProgress(const UObject* Context, const FEICoopGuestProgress& P, TFunction<void(bool)> Saved)
{
	// CoopProgress._rpc_package: a copy of the save it brought, never that save.
	if (BringSlot.IsEmpty()) {if (Saved) Saved(false);return;}
	const double Began = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		const double Took = FPlatformTime::Seconds() - Began;
		MergeSecondsMax = FMath::Max(MergeSecondsMax, Took);
		MergeSecondsTotal += Took;
	};
	double StepAt = Began;
	const auto Step = [this, &StepAt](int32 Index)
	{
		const double Now = FPlatformTime::Seconds();
		MergeStepSecondsMax[Index] = FMath::Max(MergeStepSecondsMax[Index], Now - StepAt);
		StepAt = Now;
	};
	UEISaveGame* Save = nullptr;
	if (BringSlot == NewHeroSlot)
	{
		// fresh_state: a new campaign's opening zone, this hero.
		auto* Data = UEIGameDataSubsystem::Get(Context);
		Save = NewObject<UEISaveGame>();
		if (Data && Data->IsOpen())
		{
			const auto Start = ei::campaignprofile::newCampaignStart(ei::daylight::parseCampaign(Data->Game().text("map.txt")));
			Save->CampaignId = Data->CampaignId();
			Save->Zone = UTF8_TO_TCHAR(Start.zone.c_str());
			Save->Map = UTF8_TO_TCHAR(Start.map.c_str());
			Save->Mob = UTF8_TO_TCHAR(Start.mob.c_str());
		}
		Save->Party.AddDefaulted();
	}
	else
	{
		// CoopProgress._rpc_package reads the brought save for every package (CampaignState.load_from), so each
		// merge is that save plus the newest package. CL-222: a long campaign's save (30 MB, its zones in the
		// older per-property form) took a second to decode on the game thread at every package, a guest stutter
		// each 15 s. Its file is decoded once a session and kept as the current format's bytes, whose raw zone
		// section decodes quickly; every package still starts from the brought save as it was.
		if (MergeBaseSlot != BringSlot || MergeBase.IsEmpty())
		{
			MergeBase.Reset();
			MergeBaseSlot = BringSlot;
			++MergeBaseReads;
			if (USaveGame* Read = EISaves::LoadWorld(BringSlot))
				UGameplayStatics::SaveGameToMemory(Read, MergeBase);
		}
		Save = MergeBase.IsEmpty() ? nullptr : Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(MergeBase));
	}
	Step(0);
	// The main party's hero and purse: a LiA substitute playing now keeps its own (Bring read the same party).
	if (!Save || Save->CampaignId != P.CampaignId || !EICoopGuest::MergeInto(*Save, P, this))
	{
		if (Saved) Saved(false);
		return;
	}
	EICoopGuest::StampCheckpoint(this, *Save, P);
	const bool bFirst = MergedSlot.IsEmpty();
	if (bFirst)
	{
		const FDateTime Now = FDateTime::Now();
		// The host's name in the file name, with the characters no file system takes (a host "<3") as "_".
		const FString Safe = FPaths::MakeValidFileName(P.HostName.ToLower().Replace(TEXT(" "), TEXT("_")), TEXT('_'));
		MergedSlot = FString::Printf(TEXT("coop_%s_%s"), *Safe.Left(16), *Now.ToString(TEXT("%Y%m%d_%H%M%S")));
	}
	const FString Name = EIText::T(TEXT("Co-op: %s")).Replace(TEXT("%s"), *P.HostName);
	if (EIMods::FormulaStopped()) {if (Saved) Saved(false);return;}  // CoopProgress: no record after a formula mod failed
	Step(1);
	// CL-222: the 30 MB write and its flush go to a worker; the receipt the host waits for follows them.
	const float* Hours = Save->ScriptVars.Find(TEXT("gtime"));
	const double Queued = FPlatformTime::Seconds();
	EISaves::WriteSaveLater(MergedSlot, Save, Hours ? *Hours : 0.0f, FString(), Save->Zone, Name,
		[Weak = TWeakObjectPtr<UEICoopFrontend>(this), bFirst, Name, Queued, Saved = MoveTemp(Saved)](bool bWritten)
		{
			if (UEICoopFrontend* Self = Weak.Get())
			{
				Self->MergeStepSecondsMax[3] = FMath::Max(Self->MergeStepSecondsMax[3], FPlatformTime::Seconds() - Queued);
				if (!bWritten) Self->Notice(EIText::T(TEXT("Co-op progress could not be saved (%d).")).Replace(TEXT("%d"), TEXT("1")));
				else
				{
					if (bFirst) Self->Notice(EIText::T(TEXT("Your progress is saved as \"%s\".")).Replace(TEXT("%s"), *Name));
					++Self->MergedCount;
				}
			}
			if (Saved) Saved(bWritten);
		});
	Step(2);
}
void UEICoopFrontend::RefreshStartSaves()
{
	StartSlots.Reset();
	StartTitles.Reset();
	StartSlots.Add(FString());
	StartTitles.Add(FString());
	for (const FEISaveEntry& E : EISaves::List())
	{
		StartSlots.Add(E.Slot);
		StartTitles.Add(E.Name.IsEmpty() ? E.Slot : E.Name);
	}
	if (!StartSlots.Contains(StartSlot)) StartSlot.Reset();
}
TArray<TPair<FString, FString>> UEICoopFrontend::ShareAddresses() const
{
	TArray<TPair<FString, FString>> Out;
	const int32 Port = HostPort > 0 ? HostPort : ei::netmenu::GamePort;
	if (UpnpClient.IsValid() && UpnpClient->Mapped() && ei::upnp::publicAddress(TCHAR_TO_UTF8(*UpnpClient->ExternalIp())))
		Out.Add({FString::Printf(TEXT("%s:%d"), *UpnpClient->ExternalIp(), UpnpClient->ExternalPort() > 0 ? UpnpClient->ExternalPort() : Port), EIText::T(TEXT("Internet"))});
	TArray<TSharedPtr<FInternetAddr>> Addresses;
	FString Lan, V6;
	if (auto* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM); Sockets && Sockets->GetLocalAdapterAddresses(Addresses))
		for (const auto& A : Addresses)
		{
			const FString Ip = A->ToString(false);
			if (A->GetProtocolType() == FNetworkProtocolTypes::IPv4 && !Ip.StartsWith(TEXT("127.")) && !Ip.StartsWith(TEXT("169.254.")) && Lan.IsEmpty()) Lan = Ip;
			else if (A->GetProtocolType() == FNetworkProtocolTypes::IPv6 && (Ip.StartsWith(TEXT("2")) || Ip.StartsWith(TEXT("3"))) && V6.IsEmpty()) V6 = Ip;
		}
	FString Multihome;
	if (FParse::Value(FCommandLine::Get(), TEXT("MULTIHOME="), Multihome)) Lan = Multihome;
	if (!Lan.IsEmpty()) Out.Add({FString::Printf(TEXT("%s:%d"), *Lan, Port), EIText::T(TEXT("LAN / VPN"))});
	if (!V6.IsEmpty()) Out.Add({FString::Printf(TEXT("[%s]:%d"), *V6, Port), TEXT("IPv6")});
	return Out;
}
ei::netmenu::Game UEICoopFrontend::HostInfo() const
{
	ei::netmenu::Game G;
	G.name = TCHAR_TO_UTF8(*PlayerName);
	G.players = Players().Num();
	G.max = MaxPlayers;
	G.pw = !HostPassword.IsEmpty();
	G.port = HostPort > 0 ? HostPort : ei::netmenu::GamePort;
	G.inGame = bInGame;
	if (const auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>(); Lmp && Lmp->Active())
	{
		G.mode = "lmp";
		G.base = Lmp->Cycle.base;
		G.quest = Lmp->Cycle.quest;
	}
	if (const auto* Chess = GetGameInstance()->GetSubsystem<UEIArenaOnline>(); Chess && Chess->IsHost())
	{
		G.mode = "autochess";
		G.players = Chess->Members().Num();
		G.max = ei::arena::online::Seats;
		G.pw = !Chess->Password.IsEmpty();
		G.port = Chess->HostPort;
		G.inGame = Chess->Started();
	}
	return G;
}

// ------------------------------------------------------------ the screen
void UEICoopFrontend::Attach()
{
	if (EIServer::Requested()) return;
	UGameViewportClient* Viewport = GetGameInstance() ? GetGameInstance()->GetGameViewportClient() : nullptr;
	if (!Viewport || !FSlateApplication::IsInitialized()) return;
	if (!Panel.IsValid())
	{
		Panel = SNew(SEINetworkPanel);
		Panel->Setup(this);
	}
	if (!OverlayWidget.IsValid())
	{
		OverlayWidget = SNew(SEICoopOverlay);
		OverlayWidget->Setup(this);
	}
	const UWorld* World = CurrentWorld(GetGameInstance());
	if (World && (!Saveload || !Scrollbar))
	{
		Saveload = EIInterfaceTexture(World, "saveload");
		Scrollbar = EIInterfaceTexture(World, "Scrollbar");
		Panel->Refresh(Saveload, Scrollbar);
		OverlayWidget->Refresh();
	}
	// A level change removes every viewport widget; these survive it.
	if (!Panel->GetParentWidget().IsValid()) Viewport->AddViewportWidgetContent(Panel.ToSharedRef(), 1001);
	if (!OverlayWidget->GetParentWidget().IsValid()) Viewport->AddViewportWidgetContent(OverlayWidget.ToSharedRef(), 900);
}
void UEICoopFrontend::OpenFromMenu(AEIMenuGameMode* Menu, bool bChess)
{
	Status.Reset();
	Attach();
	if (!Panel.IsValid()) return;
	bChessOnly = bChess;
	// NetworkPanel.open: the frame under the screen, frozen and greyed. ArenaOnlineLobby has none.
	Frame.Reset();
	if (!bChess)
	{
		Frame = MakeShared<FEIFrozenFrame>();
		FEIFrozenFrame::Request(Frame);
	}
	Hero = FMath::Max(0, Hero);
	MaxPlayers = ei::netmenu::MaxPlayers;
	Panel->Open(Frame);
	Panel->ShowPage(ei::netmenu::Page::Modes);
	EICoopMenuDriver::Begin(this);
}
void UEICoopFrontend::CloseScreen()
{
	if (Panel.IsValid()) Panel->Close();
	if (LanDiscovery.IsValid()) LanDiscovery->Scan(false);
	if (const UWorld* World = CurrentWorld(GetGameInstance()))
		if (auto* Menu = Cast<AEIMenuGameMode>(World->GetAuthGameMode())) Menu->NetworkScreenClosed();
}
bool UEICoopFrontend::ScreenUp() const {return Panel.IsValid() && Panel->IsUp();}
void UEICoopFrontend::EndSessionState()
{
	LoginLog.Reset();
	bHosting = bJoining = bInGame = false;
	HeroOffers.Reset();
	HeroPick.Reset();
	bHeroAnswered = bHeroRefused = false;
	GuestResumeFile.Reset();
	GuestResumeKey.Invalidate();
	bLocalOnly = bAutoStart = false;
	MergedSlot.Reset();
	MergeBase.Empty();
	MergeBaseSlot.Reset();
	Guest.Reset();
	if (auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>()) Lmp->Leave();
	EICoopSessionIdentity::SetMenuSession(false);
	if (LanDiscovery.IsValid()) LanDiscovery->Stop();
	if (DirectoryClient.IsValid()) DirectoryClient->Release();
	if (UpnpClient.IsValid()) UpnpClient->Stop();
	UpnpText.Reset();
	HostPort = 0;
	if (OverlayWidget.IsValid()) {OverlayWidget->CloseChat();OverlayWidget->ClosePlayers();OverlayWidget->Clear();}
}
void UEICoopFrontend::MenuEntered(AEIMenuGameMode* Menu)
{
	const bool bBack = bReturnToScreen;
	const ei::netmenu::Page Previous = Page;
	const FString Reason = Status;
	if (bHosting || bJoining) EndSessionState();
	bReturnToScreen = false;
	if (Menu && bBack)
	{
		Menu->OpenMultiplayer();
		if (Panel.IsValid()) Panel->ShowPage(Previous);
		Status = Reason;
		FrameDelay = 1.0f;
		if (!PendingHostMods.IsEmpty()) OfferHostMods();
		if (HostModsStep == EHostMods::Fetch) FinishHostMods(Status);
	}
	PendingHostMods.Reset();
}
// Use the manifest's profile policy before leaving the front end (issue 164).
FString UEICoopFrontend::SessionRefusal() const
{
	if (!EIMods::AllowsMultiplayer(ei::netmenu::lmpPage(Page)))
	{
		// GH-307: a mod's own reason when a mod refuses (a package that does not support the mode).
		const FString Problem = EIMods::MultiplayerProblem(ei::netmenu::lmpPage(Page));
		return !Problem.IsEmpty() ? Problem :
			EIText::T(TEXT("Multiplayer uses the original rules. Choose Current defaults under Mods and rules, then try again."));
	}
	return FString();
}
void UEICoopFrontend::StartHosting()
{
	UWorld* World = CurrentWorld(GetGameInstance());
	if (!World || bHosting) return;
	const std::string Clean = ei::netmenu::cleanName(TCHAR_TO_UTF8(*PlayerName));
	if (Clean.empty()) {Status = EIText::T(TEXT("Type your name first."));return;}
	if (const FString Why = SessionRefusal(); !Why.IsEmpty()) {Status = Why;return;}
	PlayerName = UTF8_TO_TCHAR(Clean.c_str());
	HostPassword = UTF8_TO_TCHAR(ei::netmenu::clean(TCHAR_TO_UTF8(*HostPassword), ei::netmenu::PasswordMax).c_str());
	SaveProfile();
	auto* Session = UEICoopSessionSubsystem::Get(World);
	if (!Session || !Session->SetLocalIdentity(GetGameInstance()->GetFirstGamePlayer(), PlayerName))
	{
		Status = EIText::T(TEXT("Could not start hosting."));
		return;
	}
	if (!BeginHosting(World, Status)) return;
	// Session.host: the listen server on the lobby level. The screen stays up.
	const FString Options = FString::Printf(TEXT("game=/Script/CursedLandsUE.EICoopSessionGameMode?listen?EICoopCapacity=%d"), MaxPlayers);
	UGameplayStatics::OpenLevel(World, FName(*World->GetOutermost()->GetName()), true, Options);
}
bool UEICoopFrontend::PrepareServer(UWorld* World, FString& Error)
{
	if (!EIServer::Load(Error)) return false;
	const auto& Server = EIServer::Settings();
	auto* Data = UEIGameDataSubsystem::Get(World);
	if (!Data || !Data->EnsureOpen(UEIGameDataSubsystem::DefaultRoot(), Error)) return false;
	EIRulesProfiles::Bind(World, Data->CampaignId());
	if (!(Error = EIMods::ModeError(Server.bCampaign ? "campaign_coop" : "original_multiplayer")).IsEmpty()) return false;
	PlayerName = Server.Name;
	HostPassword = Server.Password;
	MaxPlayers = Server.MaxPlayers;
	Page = Server.bCampaign ? ei::netmenu::Page::HostCoop : ei::netmenu::Page::HostLmp;
	if (!(Error = SessionRefusal()).IsEmpty()) return false;
	if (Server.bCampaign)
	{
		StartSlot = Server.Save;
		if (StartSlot.IsEmpty() && Server.bAllowSaves && IFileManager::Get().FileExists(*EISaves::SlotPath(EIServer::CheckpointSlot())))
			StartSlot = EIServer::CheckpointSlot();
		if (!StartSlot.IsEmpty() && !EISaves::Readable(StartSlot, &Error)) return false;
	}
	else if (auto* Lmp = UEILmpSubsystem::Get(World))
	{
		if (!Lmp->Bases().Contains(Server.Base)) {Error = TEXT("unknown multiplayer base");return false;}
		Lmp->BaseChoice = Server.Base;
	}
	return BeginHosting(World, Error);
}
bool UEICoopFrontend::BeginHosting(UWorld* World, FString& Error)
{
	auto* Session = UEICoopSessionSubsystem::Get(World);
	if (!Session) {Error = TEXT("session subsystem unavailable");return false;}
	if (ei::netmenu::lmpPage(Page))
	{
		// Session.new_lmp_game: every peer on the multiplayer database, this host's character.
		auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>();
		FString Why;
		if (!Lmp || !Lmp->BeginGame(Lmp->BaseChoice, Why))
		{
			Error = Why.IsEmpty() ? EIText::T(TEXT("Could not start hosting.")) : Why;
			if (Lmp) Lmp->Leave();
			return false;
		}
	}
	bHosting = true;
#if !NO_LOGGING
	// World.cpp prints login options before PreLogin gets a chance to see
	// them. Keep warnings and errors, and restore the old level on leave.
	if ((EIServer::Requested() || !HostPassword.IsEmpty()) && LogNet.GetVerbosity() > ELogVerbosity::Warning)
		LoginLog = MakeShared<FLogScopedVerbosityOverride>(&LogNet, ELogVerbosity::Warning);
#endif
	EICoopSessionIdentity::SetMenuSession(true);
	Status.Reset();
	Session->SetMenuStart(ei::netmenu::lmpPage(Page) ? FString() : StartSlot);
	return true;
}
void UEICoopFrontend::LobbyWorldBegan(UWorld* World)
{
	if (!bHosting || !World) return;
	Attach();
	if (const auto* Session = UEICoopSessionSubsystem::Get(World); !Session || !Session->HostRoster())
	{
		// The lobby could not take its authority (another edition's data, a mod profile).
		const FString Why = SessionRefusal();
		FEICoopManifest Manifest;
		FString Error;
		if (!EICoopSessionIdentity::Manifest(World, Manifest, Error)) UE_LOG(LogTemp, Warning, TEXT("Multiplayer session refused: %s"), *Error);
		Leave();
		Status = Why.IsEmpty() ? EIText::T(TEXT("Could not start hosting.")) : Why;
		return;
	}
	HostPort = World->URL.Port;
	if (auto* NetDriver = World->GetNetDriver())
		if (const TSharedPtr<const FInternetAddr> Local = NetDriver->GetLocalAddr(); Local.IsValid()) HostPort = Local->GetPort();
	if (EIServer::Requested())
	{
		if (HostPort != EIServer::Settings().Port) {EIServer::Fail(TEXT("requested port unavailable"));return;}
		EIServer::Log(FString::Printf(TEXT("listening on port %d, capacity %d"), HostPort, MaxPlayers));
	}
	// A guest's own base is not offered to anyone.
	if (LanDiscovery.IsValid() && !bLocalOnly) LanDiscovery->Listen();
	if (DirectoryClient.IsValid() && !bLocalOnly) DirectoryClient->ReloadPublishing();
	if (UpnpClient.IsValid() && !bLocalOnly && EIOptions::Get("net_upnp") == 1) {UpnpClient->Start(HostPort);UpnpText = UpnpClient->StatusText();}
	if (Panel.IsValid() && !Panel->IsUp()) Panel->Open(Frame);
	if (Panel.IsValid()) Panel->ShowPage(ei::netmenu::lmpPage(Page) ? Page : ei::netmenu::Page::HostCoop);
}
void UEICoopFrontend::StartGame()
{
	const UWorld* World = CurrentWorld(GetGameInstance());
	auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
	APlayerController* Controller = LocalController(GetGameInstance());
	if (!Session || !Controller) return;
	FString Error;
	if (const auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>(); Lmp && Lmp->Active())
	{
		// Session.lmp_characters_ready.
		FString Missing;
		if (!Lmp->CharactersReady(CurrentWorld(GetGameInstance()), Missing))
		{
			Status = EIText::T(TEXT("No character selected")) + TEXT(": ") + Missing;
			return;
		}
	}
	if (!Session->RequestStart(Controller, Error))
	{
		Status = EIText::T(TEXT("Waiting for friends to join…"));
		UE_LOG(LogTemp, Display, TEXT("Multiplayer Start refused: %s"), *Error);
		return;
	}
	WorldStatus(uint8(EEICoopSessionWorldPhase::Loading));
}
FString UEICoopFrontend::HostRunsText(const UObject* Context, const FString& Lobby)
{
	// PAR-fc398c1: from the host's mode, not the joiner's own page.
	if (Lobby.StartsWith(TEXT("lmp:")))
	{
		const auto* Lmp = UEILmpSubsystem::Get(Context);
		const FString Base = Lobby.Mid(4);
		return EIText::T(TEXT("The host runs: multiplayer game, base %s.")).Replace(TEXT("%s"), *(Lmp ? Lmp->BaseTitle(Base) : Base));
	}
	return Lobby.IsEmpty() ? FString() : EIText::T(TEXT("The host runs: co-op campaign."));
}

void UEICoopFrontend::Join()
{
	UWorld* World = CurrentWorld(GetGameInstance());
	if (!World || bJoining) return;
	HostLobby.Reset();
	const std::string Clean = ei::netmenu::cleanName(TCHAR_TO_UTF8(*PlayerName));
	if (Clean.empty()) {Status = EIText::T(TEXT("Type your name first."));return;}
	if (const FString Why = SessionRefusal(); !Why.IsEmpty()) {Status = Why;return;}
	PlayerName = UTF8_TO_TCHAR(Clean.c_str());
	const auto Parsed = ei::netmenu::parseAddress(TCHAR_TO_UTF8(*Address));
	if (!Parsed.valid)
	{
		Status = EIText::T(TEXT("Could not connect to that address."));
		return;
	}
	auto* Session = UEICoopSessionSubsystem::Get(World);
	if (!Session || !Session->SetLocalIdentity(GetGameInstance()->GetFirstGamePlayer(), PlayerName)) return;
	if (ei::netmenu::lmpPage(Page))
	{
		auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>();
		FString Why;
		ei::lmp::Character C;
		if (!Lmp || !Lmp->SelectedCharacter(C)) {Status = EIText::T(TEXT("No character selected"));return;}
		if (!Lmp->Enter(Why)) {Status = Why;return;}
	}
	RememberAddress(Address);
	bJoining = true;
	EICoopSessionIdentity::SetMenuSession(true);
	Status.Reset();
	const FString Host = UTF8_TO_TCHAR(Parsed.host.c_str());
	FString Url = Host.Contains(TEXT(":")) ? FString::Printf(TEXT("[%s]:%d"), *Host, Parsed.port) : FString::Printf(TEXT("%s:%d"), *Host, Parsed.port);
	// Read the last key issued by this host for this player. Keep it out of the travel URL.
	const FTCHARToUTF8 ResumeScope(*(Url.ToLower() + TEXT("\n") + PlayerName.ToLower()));
	const FString File = FMD5::HashBytes(reinterpret_cast<const uint8*>(ResumeScope.Get()), ResumeScope.Length());
	GuestResumeFile = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("CoopResume"), File);
	GuestResumeKey.Invalidate();
	FString Key;
	if (IFileManager::Get().FileSize(*GuestResumeFile) == 32 && FFileHelper::LoadFileToString(Key, *GuestResumeFile))
		FGuid::ParseExact(Key, EGuidFormats::Digits, GuestResumeKey);
	GEngine->SetClientTravel(World, *Url, TRAVEL_Absolute);
}
void UEICoopFrontend::RememberResumeKey(const FGuid& Key)
{
	if (!bJoining || GuestResumeFile.IsEmpty() || !Key.IsValid() || Key == GuestResumeKey) return;
	GuestResumeKey = Key;
	EIAtomicFile::WriteString(GuestResumeFile, Key.ToString(EGuidFormats::Digits));
}
void UEICoopFrontend::Leave()
{
	if (bReturningToHost)
	{
		bReturningToHost = false;
		ReturnFailure.Reset();
	}
	UWorld* World = CurrentWorld(GetGameInstance());
	bReturnToScreen = true;
    if(bHosting && World)if(auto* Session=UEICoopSessionSubsystem::Get(World);Session && Session->RequestHostLeave(World))return;
	Status.Reset();
	if (bJoining && World && World->GetNetMode() != NM_Client)
	{
		// Still connecting from the menu world: a new level drops the pending connection.
	}
	if (World) UGameplayStatics::OpenLevel(World, FName(*World->GetOutermost()->GetName()), true, TEXT("game=menu"));
}
void UEICoopFrontend::BeginAwayBase()
{
	AwayStep = EAwayStep::LocalBase;
	// LDP-7c071dd: a joined guest goes from the session's world straight to its base's lobby. The menu world it
	// passed through was built only to be left (its island, about 0.3 s, and a settle wait). What the way through the
	// menu ended is ended here, in the same calls: the session's state (MenuEntered) and the run (the menu's
	// StartPlay). A host keeps the way through the menu (its guests' departure, RequestHostLeave), as does a failure
	// to host, which lands at the menu as before.
	UWorld* World = CurrentWorld(GetGameInstance());
	if (!bJoining || bHosting || bReturningToHost || !World)
	{
		Leave();
		return;
	}
	EndSessionState();
	AEIMenuGameMode::EndRunState();
	AwayStep = EAwayStep::None;
	StartLocalBase();
	if (!bHosting)
	{
		AwayStep = EAwayStep::LocalBase;
		Leave();
	}
	else
	{
		++DirectAwayTrips;
	}
}
void UEICoopFrontend::StartLocalBase()
{
	Page = ei::netmenu::Page::HostLmp;
	bLocalOnly = bAutoStart = true;
	StartHosting();
	if (!bHosting)
	{
		bLocalOnly = bAutoStart = false;
		if (auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>()) Lmp->Leave();
	}
}
void UEICoopFrontend::BeginRejoin(const FString& HostAddress, const FString& Password)
{
	Address = HostAddress;
	JoinPassword = Password;
	AwayStep = EAwayStep::Rejoin;
	Leave();
}
void UEICoopFrontend::RecoverPrivateBase()
{
	if (!bReturningToHost) return;
	bReturningToHost = false;
	ReturnFailure = Status.IsEmpty() ? EIText::T(TEXT("Could not connect to that address.")) : Status;
	AwayStep = EAwayStep::LocalBase;
}
namespace { constexpr float AwayMenuSettleSeconds = 0.25f; }
void UEICoopFrontend::TickAway()
{
	// The menu is back and the old session over: host the base alone, or join the host again.
	UWorld* World = CurrentWorld(GetGameInstance());
	// The menu world settles a moment (its first frames) before the next level opens. FrameDelay times the Esc
	// backdrop's frozen frame (1 s) and held this step for that whole second (load audit LDP).
	const bool bMenuSettled = World && World->HasBegunPlay() && World->GetRealTimeSeconds() >= AwayMenuSettleSeconds;
	if (AwayStep != EAwayStep::None && !bHosting && !bJoining && World && Cast<AEIMenuGameMode>(World->GetAuthGameMode()) && bMenuSettled)
	{
		const EAwayStep Step = AwayStep;
		AwayStep = EAwayStep::None;
		if (Step == EAwayStep::LocalBase)
		{
			StartLocalBase();
		}
		else
		{
			Page = ei::netmenu::Page::JoinLmp;
			bReturningToHost = true;
			Join();
			if (!bJoining) RecoverPrivateBase();
		}
	}
	// The local base starts as soon as its lobby can: no one else is coming.
	if (bAutoStart && bHosting && !bInGame && World)
	{
		const auto* Session = UEICoopSessionSubsystem::Get(World);
		APlayerController* Controller = LocalController(GetGameInstance());
		if (Session && Controller && Session->CanStart(Controller))
		{
			bAutoStart = false;
			StartGame();
		}
	}
}
void UEICoopFrontend::LeaveToMenu()
{
	AwayStep = EAwayStep::None;
	bReturningToHost = false;
	ReturnFailure.Reset();
	bReturnToScreen = false;
	if (UWorld* World = CurrentWorld(GetGameInstance()))
	{
		if(bHosting)if(auto* Session=UEICoopSessionSubsystem::Get(World);Session && Session->RequestHostLeave(World))return;
		UGameplayStatics::OpenLevel(World, FName(*World->GetOutermost()->GetName()), true, TEXT("game=menu"));
	}
}
void UEICoopFrontend::GuestWorldBegan(AEICoopSessionPlayerController* Controller)
{
	Guest = Controller;
	Attach();
	if (!bJoining) {bJoining = true;EICoopSessionIdentity::SetMenuSession(true);}
	if (bInGame) return;  // A zone change: the HUD returns with the new baseline.
	if (Panel.IsValid() && !Panel->IsUp()) Panel->Open(Frame);
	if (Panel.IsValid() && !ei::netmenu::joinPage(Page)) Panel->ShowPage(ei::netmenu::Page::JoinCoop);
}
void UEICoopFrontend::SetGuestController(AEICoopSessionPlayerController* Controller) {Guest = Controller;}
void UEICoopFrontend::WorldStatus(uint8 Phase)
{
	const FString Loading = EIText::T(TEXT("Loading…"));
	if (Phase == uint8(EEICoopSessionWorldPhase::Loading)) Status = Loading;
	else if (Phase != uint8(EEICoopSessionWorldPhase::Loaded) && Status == Loading) Status.Reset();
}
void UEICoopFrontend::GameplayActive(AEICoopSessionPlayerController* Controller)
{
	// The seat's own steps: a guest finishes an LMP rejoin and stops browsing; the host shows a failed return.
	if (Controller)
	{
		if (bReturningToHost)
		{
			bReturningToHost = false;
			if (auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>()) Lmp->CompleteRejoin();
		}
		Guest = Controller;
		if (LanDiscovery.IsValid()) LanDiscovery->Scan(false);
	}
	else if (!bHosting) return;
	bInGame = true;
	if (EIServer::Requested()) EIServer::Log(FString::Printf(TEXT("world ready, players %d"), ConnectedPlayers()));
	Status.Reset();
	if (Panel.IsValid()) Panel->Close();
	Attach();
	if (!Controller && bLocalOnly && !ReturnFailure.IsEmpty())
	{
		Notice(ReturnFailure);
		ReturnFailure.Reset();
	}
	if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetAllUserFocusToGameViewport();
}
void UEICoopFrontend::SessionRefused(const FString& Reason)
{
	Status = Reason;
	RecoverPrivateBase();
	bReturnToScreen = true;
}
void UEICoopFrontend::ModsRefused(const FString& Reason, const FString& HostMods)
{
	SessionRefused(Reason);
	PendingHostMods = HostMods;
}
void UEICoopFrontend::OfferHostMods()
{
	const FString HostMods = MoveTemp(PendingHostMods);
	PendingHostMods.Reset();
	bool bDownloads = false;
	const FString Question = EIMods::HostSetupQuestion(HostMods, &bDownloads);
	UGameViewportClient* Viewport = GetGameInstance() ? GetGameInstance()->GetGameViewportClient() : nullptr;
	UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
	if (Question.IsEmpty() || !Viewport || !World) return;
	if (!Saveload) Saveload = EIInterfaceTexture(World, "saveload");
	// A new box on every return to the screen: the menu's travel took the last one off the viewport.
	if (ModsBox.IsValid()) Viewport->RemoveViewportWidgetContent(ModsBox.ToSharedRef());
	ModsBox = SNew(SEIMessageBox);
	ModsBox->SetTexture(Saveload);
	Viewport->AddViewportWidgetContent(ModsBox.ToSharedRef(), 1002);
	TWeakObjectPtr<UEICoopFrontend> Self(this);
	ModsBox->Ask(EIText::T(TEXT("Mods")), Question, false, [Self, HostMods, bDownloads](bool bYes)
	{
		UEICoopFrontend* Frontend = Self.Get();
		if (!bYes || !Frontend) return;
		FString Error;
		if (!bDownloads)
		{
			if (EIMods::AdoptHostSetup(HostMods, Error)) EIMods::Restart();
			else Frontend->Status = Error;
			return;
		}
		// The catalog's copies first, then the host's for the rest; the box shows the progress and its check stops it.
		bool bStarted = false;
		Error = EIMods::StartHostSetupDownloads(HostMods, bStarted);
		if (!Error.IsEmpty())
		{
			Frontend->Status = Error;
			return;
		}
		Frontend->DownloadingHostMods = HostMods;
		Frontend->HostModsStep = bStarted ? EHostMods::Catalog : EHostMods::Fetch;
		Frontend->ModsBox->Ask(EIText::T(TEXT("Mods")), EIMods::HostSetupDownloadProgress(true), false, [Self](bool bStop)
		{
			UEICoopFrontend* Stopping = Self.Get();
			if (!bStop || !Stopping) return;
			if (Stopping->HostModsStep == EHostMods::Fetch) Stopping->bFetchStop = true;
			else EIMods::PackageJobs().Cancel();
		});
		if (!bStarted) Frontend->FetchFromHost();
	});
}
const TArray<FString>& UEICoopFrontend::HostFetchKeys() const
{
	static const TArray<FString> None;
	return HostModsStep == EHostMods::Fetch && bJoining ? FetchKeys : None;
}
// GH-307: what the catalog does not offer, the host sends: this seat connects again and asks for it instead of its hello.
void UEICoopFrontend::FetchFromHost()
{
	EIMods::HostTransferKeys(DownloadingHostMods, FetchKeys, FetchDigests);
	if (FetchKeys.IsEmpty())
	{
		FinishHostMods(FString());
		return;
	}
	HostModsStep = EHostMods::Fetch;
	bFetchStop = false;
	FetchProgress = EIMods::HostTransferProgress(0, FetchKeys.Num(), 0.0f, false);
	Status.Reset();
	Join();
	if (!bJoining) FinishHostMods(Status);
}
void UEICoopFrontend::HostModsFetchProgress(int32 Package, int32 Count, float Fraction)
{
	FetchProgress = EIMods::HostTransferProgress(Package, Count, Fraction, false);
}
void UEICoopFrontend::HostModsFetched(const TArray<FString>& Files, const FString& Folder)
{
	if (HostModsStep != EHostMods::Fetch) return;
	FetchFolder = Folder;
	HostModsStep = EHostMods::Install;
	if (const FString Error = EIMods::PackageJobs().StartJoinImports(Files, FetchKeys, FetchDigests); !Error.IsEmpty()) FinishHostMods(Error);
}
void UEICoopFrontend::HostModsFetchFailed(const FString& Reason)
{
	if (HostModsStep == EHostMods::Fetch) FinishHostMods(Reason);
}
// The end of the steps: the host's setup and a restart, or the reason on the screen; the host's archives go.
void UEICoopFrontend::FinishHostMods(const FString& Error)
{
	const FString HostMods = MoveTemp(DownloadingHostMods);
	DownloadingHostMods.Reset();
	HostModsStep = EHostMods::None;
	FetchKeys.Reset();
	FetchDigests.Reset();
	bFetchStop = false;
	if (!FetchFolder.IsEmpty()) IFileManager::Get().DeleteDirectory(*FetchFolder, false, true);
	FetchFolder.Reset();
	if (ModsBox.IsValid() && ModsBox->IsUp()) ModsBox->Dismiss();
	FString Problem = Error;
	if (Problem.IsEmpty() && EIMods::AdoptHostSetup(HostMods, Problem)) EIMods::Restart();
	else Status = Problem;
}
// GH-307: the steps' progress on the screen; each ends in the next step, or in FinishHostMods.
void UEICoopFrontend::TickHostModsDownload()
{
	if (HostModsStep == EHostMods::None) return;
	FString Line, Ask;
	if (HostModsStep == EHostMods::Fetch)
	{
		Line = FetchProgress;
		Ask = FetchProgress + TEXT(" ") + EIText::T(TEXT("Stop the download?"));
	}
	else
	{
		// The host's setup is taken in the standalone menu only (EIRulesProfiles::Create): after the host sent its
		// packages, the fetch connection's world goes first. A shipping build installs them before that return.
		UWorld* World = CurrentWorld(GetGameInstance());
		const bool bMenu = !bJoining && World && World->GetNetMode() == NM_Standalone && Cast<AEIMenuGameMode>(World->GetAuthGameMode()) &&
			World->HasBegunPlay() && World->GetRealTimeSeconds() >= AwayMenuSettleSeconds;
		FString Error;
		if (bMenu && EIMods::PackageJobs().TakeJoinResult(Error))
		{
			if (Error.IsEmpty() && HostModsStep == EHostMods::Catalog) FetchFromHost();
			else FinishHostMods(Error);
			return;
		}
		Line = HostModsStep == EHostMods::Install ? FetchProgress : EIMods::HostSetupDownloadProgress(false);
		Ask = HostModsStep == EHostMods::Install ? FetchProgress : EIMods::HostSetupDownloadProgress(true);
	}
	Status = Line;
	if (ModsBox.IsValid() && ModsBox->IsUp() && ModsBox->Message != Ask)
	{
		ModsBox->Message = Ask;
		ModsBox->FrameK = 0.0f;
	}
}
void UEICoopFrontend::SessionClosed(const FString& Reason)
{
	Status = Reason;
	RecoverPrivateBase();
	bReturnToScreen = true;
}
void UEICoopFrontend::NetworkFailure(UWorld* World, UNetDriver*, ENetworkFailure::Type Kind, const FString& Text)
{
	if (!MenuSession()) return;
	UE_LOG(LogTemp, Display, TEXT("Multiplayer network failure %d: %s"), int32(Kind), *Text);
	uint8 Refusal = 0;
	if (Status.IsEmpty() || Status == EIText::T(TEXT("Loading…")))
		Status = EICoopSessionIdentity::ParseRefusal(Text, Refusal) ? EICoopSessionIdentity::RefusalText(Refusal) :
			bInGame ? EIText::T(TEXT("The connection to the host was lost.")) : EIText::T(TEXT("Could not connect to that address."));
	RecoverPrivateBase();
	bReturnToScreen = true;
}
void UEICoopFrontend::TravelFailure(UWorld* World, ETravelFailure::Type Kind, const FString& Text)
{
	if (!MenuSession()) return;
	UE_LOG(LogTemp, Display, TEXT("Multiplayer travel failure %d: %s"), int32(Kind), *Text);
	uint8 Refusal = 0;
	Status = EICoopSessionIdentity::ParseRefusal(Text, Refusal) ? EICoopSessionIdentity::RefusalText(Refusal) : EIText::T(TEXT("Could not connect to that address."));
	RecoverPrivateBase();
	bReturnToScreen = true;
}
bool UEICoopFrontend::Tick(float DeltaSeconds)
{
	if (LanDiscovery.IsValid()) LanDiscovery->Tick(DeltaSeconds);
	if (DirectoryClient.IsValid()) DirectoryClient->Tick(DeltaSeconds);
	if (UpnpClient.IsValid()) UpnpClient->Tick(DeltaSeconds);
	if (!EIServer::Requested())
	{
		if (MenuSession() || ScreenUp()) Attach();
		TickLobbyMusic(CurrentWorld(GetGameInstance()));
		if (FrameDelay > 0 && (FrameDelay -= DeltaSeconds) <= 0 && Frame.IsValid()) FEIFrozenFrame::Request(Frame);
	}
	if (auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>()) Lmp->TickFrame(CurrentWorld(GetGameInstance()));
	if (EIServer::Requested()) return true;
	TickAway();
	TickHostModsDownload();
	EICoopMenuDriver::Tick(this, DeltaSeconds);
	return true;
}

void UEICoopFrontend::TickLobbyMusic(UWorld* World)
{
	// The lobby: a menu session before its game, on a level that is neither the menu (its own theme) nor a game
	// (AEIPlayGameState on the host and the guests alike; the zone's music).
	const AGameStateBase* State = World ? World->GetGameState() : nullptr;
	const bool bLobby = MenuSession() && !bInGame && State && !State->IsA<AEIPlayGameState>() && !World->GetAuthGameMode<AEIMenuGameMode>();
	UAudioComponent* Theme = LobbyMusic.Get();
	if (!bLobby)
	{
		if (Theme)
		{
			Theme->Stop();
			Theme->DestroyComponent();
		}
		LobbyMusic.Reset();
		LobbyMusicWorld.Reset();
		return;
	}
	// The theme starts over at its end, as the menu's does (not while the mixer has yet to start it).
	const bool bEnded = Theme && !Theme->IsPlaying() && FPlatformTime::Seconds() - LobbyMusicAt >= LobbyMusicSeconds;
	if (LobbyMusicWorld.Get() == World && !bEnded) return;
	if (Theme) Theme->DestroyComponent();
	LobbyMusicWorld = World;
	// music.reg common MainMenu ("main" without one), at -8 dB.
	LobbyMusic = EIPlayTrack(World, EIMusicTrack(World, "MainMenu", TEXT("main")), FMath::Pow(10.0f, -8.0f / 20.0f), &LobbyMusicSeconds);
	LobbyMusicAt = FPlatformTime::Seconds();
	LobbyMusicStarts += LobbyMusic.IsValid() ? 1 : 0;
}

// ------------------------------------------------------------ session side
TArray<FEICoopPlayerLine> UEICoopFrontend::Players() const
{
	// players_panel.gd: one session.players list on every seat (ONE-players); each seat supplies its roster (the
	// host's projection, a guest's received copy). The host's line is the roster's owner 0; the host, before its
	// roster is ready, names itself.
	TArray<FEICoopPlayerLine> Out;
	const ei::coopv4::State* Roster = nullptr;
	if (bHosting)
	{
		if (const UWorld* World = CurrentWorld(GetGameInstance()))
			if (auto* Session = UEICoopSessionSubsystem::Get(World)) Roster = Session->HostRoster();
	}
	else if (const auto* Controller = Guest.Get()) Roster = &Controller->ReadSessionRoster();
	const bool bReady = Roster && Roster->ready();
	if (bReady)
		for (const auto& Row : Roster->owners())
			if (Row.owner.value == 0 && !Row.label.empty()) Out.Add({UTF8_TO_TCHAR(Row.label.c_str()), 0, 0});
	if (bHosting && Out.IsEmpty() && !EIServer::Requested()) Out.Add({PlayerName, 0, 0});
	if (!bReady) return Out;
	for (const auto& P : Roster->players())
		if (P.owner.value != 0) Out.Add({UTF8_TO_TCHAR(P.label.c_str()), P.owner.value, int32(P.seat.value)});
	return Out;
}
int32 UEICoopFrontend::ConnectedPlayers() const {return Players().Num();}
void UEICoopFrontend::Say(const FString& Text)
{
	const std::string Clean = ei::netmenu::cleanChat(TCHAR_TO_UTF8(*Text));
	if (Clean.empty()) return;
	const FString Line = UTF8_TO_TCHAR(Clean.c_str());
	if (bHosting)
	{
		if (const UWorld* World = CurrentWorld(GetGameInstance()))
			if (auto* Session = UEICoopSessionSubsystem::Get(World)) Session->HostSay(Line);
	}
	else if (auto* Controller = Guest.Get()) Controller->ServerSessionChat(Line);
}
void UEICoopFrontend::ChatReceived(int32 Seat, const FString& Name, const FString& Text)
{
	// ChatOverlay shows server lines verbatim, without a name or field-log copy.
	if (Seat == UEICoopSessionSubsystem::ScriptSender)
	{
		OverlayNotice(Text);
		return;
	}
	if (OverlayWidget.IsValid()) OverlayWidget->AddChat(Seat, Name, Text);
	EICoopMenuDriver::Chat(Name, Text);
}
void UEICoopFrontend::Notice(const FString& Line)
{
	// PAR-1f92ad9: the host's own notice and a guest's received one, each in its seat's language.
	if (FieldNotice(GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr, Line)) return;
	OverlayNotice(EIText::Shown(Line));
}
void UEICoopFrontend::OverlayNotice(const FString& Text)
{
	if (OverlayWidget.IsValid()) OverlayWidget->AddNotice(Text);
}
bool UEICoopFrontend::FieldNotice(UWorld* World, const FString& Text, const FLinearColor& Color)
{
	AEIPlayGameState* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
	if (!GS || Text.IsEmpty()) return false;
	GS->AddSeatMessage(Text, Color);
	return true;
}
FString UEICoopFrontend::CurrentGuestZone() const
{
	const auto* Controller = Guest.Get();
	return Controller ? Controller->GameplayZone() : FString();
}
bool UEICoopFrontend::ChatKey(const UObject* Context, const FKeyEvent& E)
{
	UEICoopFrontend* Fe = Context ? Get(Context) : nullptr;
	return Fe && Fe->HandleChatKey(E);
}

bool UEICoopFrontend::HandleChatKey(const FKeyEvent& E)
{
	if (!InGame() || !OverlayWidget.IsValid() || E.IsRepeat()) return false;
	if (OverlayWidget->ChatOpen() || OverlayWidget->PlayersOpen()) return false;
	if (E.GetKey() == EKeys::Enter) {OverlayWidget->OpenChat();return true;}
	if (E.GetKey() == EKeys::BackSpace) {OverlayWidget->Clear();return true;}
	return false;
}

void UEICoopFrontend::ClearChat()
{
	if (OverlayWidget.IsValid()) OverlayWidget->Clear();
}
void UEICoopFrontend::OpenCoopSettings()
{
	if (const UWorld* World = CurrentWorld(GetGameInstance()))
		if (auto* Menu = Cast<AEIMenuGameMode>(World->GetAuthGameMode())) Menu->OpenCoopOptions();
}
