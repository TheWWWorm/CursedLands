#include "EIBriefings.h"
#include "EIServer.h"
#include "EIFigureComponent.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "EICamp.h"
#include "EICoopGuest.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EIAudioSubsystem.h"
#include "EIDaylightSubsystem.h"
#include "EIDialogBox.h"
#include "EIFormats.h"
#include "EIFormats_talk.h"
#include "EIFormats_talkoffers.h"
#include "EIFormats_training.h"
#include "EIPlayGameMode.h"
#include "EIRenderLighting.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIHUD.h"
#include "EIMapActor.h"
#include "EIMovieSubsystem.h"
#include "EIPlayGameState.h"
#include "EIScript.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "EIUnit.h"
#include "EICoopReplica.h"
#include "EIUnitAI.h"
#include "EIUnrealConvert.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "RHICommandList.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SlateViewportProvider.h"
#include <atomic>
#include "GameFramework/PlayerController.h"
#include "EISideQuests.h"
#include "EILmp.h"
#include "EICoopSessionIdentity.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
// The zone's id as the script's variables name it (map.txt's, lower case).
FString ZoneId(const UObject* Context)
{
	const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(Context);
	return D ? EIUnreal::Wide(D->Zone.id).ToLower() : FString();
}
}  // namespace

UEIBriefingSubsystem* UEIBriefingSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIBriefingSubsystem>() : nullptr;
}

bool UEIBriefingSubsystem::IsActive() const
{
	return !Active.IsEmpty() || (Panel.IsValid() && Panel->Mode != SEIDialogBox::EMode::Hidden);
}

bool UEIBriefingSubsystem::InConversation() const
{
	return !Active.IsEmpty() || (Panel.IsValid() && Panel->Mode != SEIDialogBox::EMode::Hidden && Panel->Mode != SEIDialogBox::EMode::Topics);
}

bool UEIBriefingSubsystem::IsTalking() const
{
	return Panel.IsValid() && (Panel->Mode == SEIDialogBox::EMode::Playing || Panel->Mode == SEIDialogBox::EMode::Last);
}

bool UEIBriefingSubsystem::IsChoosingTopic() const
{
	return Panel.IsValid() && Panel->Mode == SEIDialogBox::EMode::Topics;
}

bool UEIBriefingSubsystem::IsVillage(const UObject* WorldContext)
{
	const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(WorldContext);
	return D && D->Zone.type == "brief";
}

bool UEIBriefingSubsystem::IsCast(const AEIUnit* Unit)
{
	const UEIBriefingSubsystem* B = Unit ? Get(Unit) : nullptr;
	if (!B || B->Active.IsEmpty())
	{
		return false;
	}
	for (const TWeakObjectPtr<AEIUnit>& A : B->Actors)
	{
		if (A.Get() == Unit)
		{
			return true;
		}
	}
	return false;
}

void UEIBriefingSubsystem::Note(const FString& Text)
{
	if (Panel.IsValid())
	{
		Panel->Note(Text);
	}
}

namespace ShotHold
{
// CL-569 (owner, Q-116: an instant cut, like the original, with the path-traced shadows right): a cut drops the
// renderer's history (CL-485), and the path tracer's image then gathers over about eight frames (the shadows fill
// in; raster shows no such change). Under sampled lighting the render thread keeps a copy of each presented picture,
// and for HoldFrames presents from a cut it presents that last settled picture again while the new shot gathers
// unseen, so the new shot appears at once with its shadows. -EIBriefNoHold shows every gathering frame.
std::atomic<bool> Keep{false};
std::atomic<int32> Left{0};
std::atomic<uint64> From{0};
FTextureRHIRef Saved;  // render thread only
bool bSavedReadable = false;

void Apply(FRHITexture* Back)
{
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	const FIntPoint Size(int32(Back->GetSizeX()), int32(Back->GetSizeY()));
	const bool bFits = Saved.IsValid() && bSavedReadable && Saved->GetSizeXY() == Size && Saved->GetFormat() == Back->GetFormat();
	if (Left.load() > 0 && GFrameCounterRenderThread >= From.load())
	{
		--Left;
		if (!bFits) return;
		++UEIBriefingSubsystem::ShotHoldPresents;
		RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::Unknown, ERHIAccess::CopyDest));
		RHICmdList.CopyTexture(Saved, Back, FRHICopyTextureInfo());
		RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::CopyDest, ERHIAccess::RTV));
		return;
	}
	if (!Keep.load())
	{
		Saved.SafeRelease();
		bSavedReadable = false;
		return;
	}
	if (!Saved.IsValid() || Saved->GetSizeXY() != Size || Saved->GetFormat() != Back->GetFormat())
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("EIShotHold"), Size, Back->GetFormat())
			.SetFlags(ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::CopyDest);
		Saved = RHICreateTexture(Desc);
		bSavedReadable = false;
	}
	else if (bSavedReadable)
	{
		RHICmdList.Transition(FRHITransitionInfo(Saved, ERHIAccess::CopySrc, ERHIAccess::CopyDest));
	}
	RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::Unknown, ERHIAccess::CopySrc));
	RHICmdList.CopyTexture(Back, Saved, FRHICopyTextureInfo());
	RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::CopySrc, ERHIAccess::RTV));
	RHICmdList.Transition(FRHITransitionInfo(Saved, ERHIAccess::CopyDest, ERHIAccess::CopySrc));
	bSavedReadable = true;
}
}

namespace CutLumaPresent
{
// CL-558: the render thread's side. Armed for a cut's frames, it reads every back buffer as it is presented (the
// UI included) and leaves one row per frame for the game thread.
std::atomic<int32> Left{0}, Cut{0};
std::atomic<uint64> From{0};
FCriticalSection Lock;
TArray<FString> Rows;
bool bHooked = false;

void OnPresent(SWindow&, ISlateViewportProvider& Viewport)
{
	FRHITexture* Back = Viewport.GetBackBufferResource();
	if (!Back) return;
	ShotHold::Apply(Back);  // CL-569: first, so the rows read what is presented
	if (Left.load() <= 0) return;
	const uint64 Frame = GFrameCounterRenderThread;
	const uint64 Start = From.load();
	if (Frame < Start) return;  // the frame before the cut, still on its way to the screen
	// The present's number from the cut: a slow frame split into world steps advances the frame counter several
	// times (UEIGameEngine), so frame numbers skip while every present is read.
	const int32 Present = UEIBriefingSubsystem::CutLumaFrames - Left.load();
	--Left;
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	const FIntPoint Size(int32(Back->GetSizeX()), int32(Back->GetSizeY()));
	TArray<FColor> Pixels;
	RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::Unknown, ERHIAccess::CopySrc));
	RHICmdList.ReadSurfaceData(Back, FIntRect(FIntPoint::ZeroValue, Size), Pixels, FReadSurfaceDataFlags());
	RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::CopySrc, ERHIAccess::RTV));
	double Sum = 0.0;
	int64 Count = 0, Dark = 0;
	for (int32 I = 0; I < Pixels.Num(); I += 7)
	{
		const FColor& C = Pixels[I];
		const int32 L = (54 * C.R + 183 * C.G + 19 * C.B) >> 8;
		Sum += L;
		Dark += L < 8 ? 1 : 0;
		++Count;
	}
	FScopeLock Guard(&Lock);
	Rows.Add(FString::Printf(TEXT("%d.%d:%.1f:%d"), Cut.load(), Present, Count ? Sum / double(Count) : 0.0,
		Count ? int32(Dark * 1000 / Count) : 0));
}
}

static bool HookPresents()
{
	if (CutLumaPresent::bHooked) return true;
	if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetRenderer()) return false;
	FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddStatic(&CutLumaPresent::OnPresent);
	CutLumaPresent::bHooked = true;
	return true;
}

bool UEIBriefingSubsystem::ShotHoldWanted()
{
	static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("EIBriefNoHold"));
	return !bOff && EIRenderLighting::DrawsSampledLighting();
}

void UEIBriefingSubsystem::ArmShotHold()
{
	// CL-569: this game frame's picture is the new shot's first; the settled one before it is shown meanwhile.
	if (!ShotHoldWanted() || !HookPresents()) return;
	ShotHold::From = GFrameCounter;
	ShotHold::Left = ShotHoldFrames;
	++ShotHolds;
}

void UEIBriefingSubsystem::ArmCutLuma()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EICutLuma"));
	if (!bOn || !HookPresents()) return;
	++CutLumaPresent::Cut;
	CutLumaPresent::From = GFrameCounter;  // this game frame's picture is the cut's own
	CutLumaPresent::Left = CutLumaFrames;
}

void UEIBriefingSubsystem::Tick(float DeltaTime)
{
	{
		FScopeLock Guard(&CutLumaPresent::Lock);  // CL-558: the rows the render thread left
		CutLuma.Append(MoveTemp(CutLumaPresent::Rows));
		CutLumaPresent::Rows.Reset();
	}
	// CL-569: the render thread keeps the presented picture while a cut may come (sampled lighting only).
	ShotHold::Keep = ShotHoldWanted() && HookPresents();
	if (AEIPlayGameMode::AbsenceRunning(this))
	{
		return;  // vm.briefings: no VM yet
	}
	SmokeTick();
	UWorld* World = GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (Panel.IsValid() && Viewport)
	{
		// The box keeps real time (UiTime.real), paused or not.
		FVector2D Size = FVector2D::ZeroVector;
		Viewport->GetViewportSize(Size);
		Panel->TickPanel(float(FMath::Min(FApp::GetDeltaTime(), 0.25)), Size);
	}
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	if (!World || World->IsPaused() || !Script || !Script->IsRunning())
	{
		return;
	}
	TickRestores(DeltaTime);
	// Briefings.tick: nothing starts over a movie; the requests it held come first.
	if (const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this); Movie && Movie->IsPlaying())
	{
		return;
	}
	if (Active.IsEmpty() && !AfterMovie.IsEmpty())
	{
		const FString Next = AfterMovie[0];
		AfterMovie.RemoveAt(0);
		PlayNamed(Next);
	}
	// Every half second without a conversation: a side quest's reward, and after the party joined the zone, its first
	// b.<zone>.<id> == 1 (PAR-dffd762: 602c90 checks the zone briefings only on a join; Godot's Briefings.tick polled
	// them all the time, so one raised mid-visit played half a second later).
	if (bStaging)
	{
		// staging_tick: the first phrase once every mover is at its mark or has
		// stopped short of it (a blocked route); 20 s at most.
		StagingSeconds += DeltaTime;
		bool bDone = true;
		for (const FWalk& M : Movers)
		{
			const AEIUnit* U = M.Unit.Get();
			const AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			const bool bThere = U && FVector::Dist2D(U->GetActorLocation(), M.To) < 60.0;
			bDone &= !U || !U->IsAlive() || bThere || (StagingSeconds > 0.3f && (!AI || AI->IsIdle()));
		}
		if (bDone || StagingSeconds > 20.0f)
		{
			StartPhrases();
		}
	}
	Clock += DeltaTime;
	if (IsActive() || Clock < CheckAt)
	{
		return;
	}
	// CL-162: the original's zone entry (game.exe 590700) runs the script five times before the village registers
	// the hero and its briefing starts (602c90 -> 6064a0), so a Start's opening orders come before the cast is
	// staged: bz2h's SetCP / Sleep(5) / RotateTo(merc2) lands before Kel walks to her mark. Here Sleep(5) ends on the
	// sixth pass, so the zone's briefings wait for six.
	constexpr int32 OpeningPasses = 6;
	if (Script->PassesRun() < OpeningPasses)
	{
		bJoinPending = true;  // a load restarts the passes: the party joins again
		return;
	}
	CheckAt = Clock + 0.5f;
	// GitHub #314 stage 2: a frozen base plays no reward and no zone briefing (its script runs no pass either, so the
	// opening gate above holds it too); they wait for the party.
	if (Script->StoryFrozen())
	{
		return;
	}
	// SideQuests.check_rewards: a done side quest's reward plays first.
	if (EISideQuests::CheckRewards(this))
	{
		++SideQuestRewards;
		return;
	}
	if (!bJoinPending)
	{
		return;
	}
	bJoinPending = false;
	const FString Zone = ZoneId(this);
	const std::string Key = Zone.IsEmpty() ? std::string() : ei::talk::zoneBriefing(Script->BriefingVars("b." + EIUnreal::Utf8(Zone.ToLower())), EIUnreal::Utf8(Zone));
	if (!Key.empty())
	{
		++ZoneStarted;
		ZoneStartPass = Script->PassesRun();
		ZoneStartRotations = Script->Rotations;
		Play(EIUnreal::Wide(Key.substr(Zone.Len() + 3)), EIUnreal::Wide(Key), nullptr, true);
	}
}

FString UEIBriefingSubsystem::TalkHeroName() const
{
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	const AEIUnit* Hero = TalkingHero.IsValid() ? TalkingHero.Get() : Script ? Script->Hero() : nullptr;
	return Hero ? Hero->DisplayName : FString();
}

AEIUnit* UEIBriefingSubsystem::ActorUnit(const FString& Actor) const
{
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	if (!Script)
	{
		return nullptr;
	}
	if (Actor.Equals(TEXT("hero"), ESearchCase::IgnoreCase))
	{
		AEIUnit* Hero = TalkingHero.IsValid() ? TalkingHero.Get() : Script->Hero();
		return Hero && Hero->IsAlive() ? Hero : nullptr;
	}
	const int64 Id = ei::script::nameId(EIUnreal::Utf8(Actor));
	if (AEIUnit* Named = Script->FindScriptUnit(Id))
	{
		return Named->IsAlive() ? Named : nullptr;
	}
	for (AEIUnit* U : Script->ScriptUnits())
	{
		if (U->IsAlive() && U->MobName.Equals(Actor, ESearchCase::IgnoreCase))
		{
			return U;
		}
	}
	return nullptr;
}

bool UEIBriefingSubsystem::ReadBriefing(UEIGameDataSubsystem& Data, const FString& Id, ei::talk::Briefing& Out) const
{
	std::string Text = Data.Game().text("briefing " + EIUnreal::Utf8(Id));
	if (Text.empty()) Text = EISideQuests::BriefingText(this, Id);
	if (Text.empty()) return false;
	Out = ei::talk::parse(Text);
	return true;
}

namespace
{
TArray<FString> SpeakerNames(UEIGameDataSubsystem& Data, const ei::talk::Briefing& Briefing, const FString& HeroName)
{
	TArray<FString> Names;
	for (const auto& Phrase : Briefing.phrases)
	{
		const FString Speaker = EIUnreal::Wide(Phrase.speaker);
		if (!HeroName.IsEmpty() && Speaker.Equals(TEXT("hero"), ESearchCase::IgnoreCase))
		{
			Names.Add(HeroName);
			continue;
		}
		const FString Local = Data.TextLine(TEXT("pers ") + Speaker.ToLower());
		Names.Add(Local.IsEmpty() ? Speaker : Local);
	}
	return Names;
}
}

void UEIBriefingSubsystem::EnsurePanel()
{
	UWorld* World = GetWorld();
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (Panel.IsValid() || !Viewport || !FSlateApplication::IsInitialized())
	{
		return;
	}
	if (!bTexturesTried)
	{
		// DialogPanel._flipped("saveload") / ("Scrollbar"): kept unflipped here.
		bTexturesTried = true;
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this); Data && Data->IsOpen())
		{
			const ei::Image Frame = Data->Game().loadImage("saveload");
			const ei::Image Scroll = Data->Game().loadImage("Scrollbar");
			SaveloadTexture = Frame.valid() ? EIUnreal::MakeTexture(Frame, true, true) : nullptr;
			ScrollTexture = Scroll.valid() ? EIUnreal::MakeTexture(Scroll, true, true) : nullptr;
		}
	}
	Panel = SNew(SEIDialogBox);
	Panel->SetOwner(this);
	Panel->SetTextures(SaveloadTexture, ScrollTexture);
	Viewport->AddViewportWidgetContent(Panel.ToSharedRef(), 20);
}

void UEIBriefingSubsystem::Deinitialize()
{
	CutLumaPresent::Left = 0;
	if (Panel.IsValid())
	{
		if (UWorld* World = GetWorld(); World && World->GetGameViewport())
		{
			World->GetGameViewport()->RemoveViewportWidgetContent(Panel.ToSharedRef());
		}
		Panel->SetOwner(nullptr);
		Panel.Reset();
	}
	Super::Deinitialize();
}

namespace
{
// The buyer of a Lost in Astral paid offer: the talking player's own purse (AUD-0e355d3, AUD-e71d935). Both seats'
// topic lists and choices go through this one description (Topics and TopicBy).
ei::talkoffers::Buyer BuyerFor(const UObject* Ctx, const AEIUnit* Unit, int64 Owner)
{
	ei::talkoffers::Buyer B;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Ctx);
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Ctx);
	B.astral = Unit && Script && Data && Data->IsOpen() && Data->CampaignId() == TEXT("lost_in_astral") && Data->Game().db;
	if (!B.astral)
	{
		return B;
	}
	B.zone = EIUnreal::Utf8(ZoneId(Ctx));
	B.unitId = Unit->ScriptId;
	B.unitName = EIUnreal::Utf8(Unit->MobName);
	B.offers = &Script->PaidOfferRules();
	const ei::Database* Db = Data->Game().db.get();
	B.rewardMoney = [Db](const std::string& Id) -> std::optional<double>
	{
		const ei::DbRow* Row = Db ? Db->find("briefings", Id) : nullptr;
		return Row ? std::optional<double>(ei::Database::number(*Row, "money")) : std::nullopt;
	};
	B.hasText = [Data](const std::string& Key) { return !Data->TextLine(EIUnreal::Wide(Key)).IsEmpty(); };
	B.gsVar = [Script](const std::string& Key) { return Script->Var(Key); };
	// The buyer's purse: a co-op player's own (Session.coop.owner_money), else the party's.
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(Ctx);
	const UWorld* World = Ctx ? Ctx->GetWorld() : nullptr;
	const AEIPlayGameState* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
	if (Session && Session->GameplayReady())
	{
		int32 Money = 0;
		TMap<FString, int32> Bag;
		Session->GuestViewPurse(FMath::Max<int64>(Owner, 0), Money, Bag);
		B.money = Money;
	}
	else
	{
		B.money = GS ? GS->Money : 0;
	}
	return B;
}

std::vector<ei::talk::Topic> TopicsOf(const TArray<TPair<FString, FString>>& Rows)
{
	std::vector<ei::talk::Topic> Out;
	for (const TPair<FString, FString>& R : Rows)
	{
		FString Owner, Id;
		if (R.Key.RightChop(2).Split(TEXT("."), &Owner, &Id))
		{
			Out.push_back({EIUnreal::Utf8(Owner), EIUnreal::Utf8(Id)});
		}
	}
	return Out;
}
}  // namespace

TArray<TPair<FString, FString>> UEIBriefingSubsystem::Topics(const AEIUnit* Unit, int64 Owner, bool* bStoryWithheld) const
{
	TArray<TPair<FString, FString>> Out;
	if (bStoryWithheld) *bStoryWithheld = false;
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Unit || !Script || !Script->IsRunning() || !Data || !Data->IsOpen())
	{
		return Out;
	}
	// Briefings.pending_for: a recruited mercenary is one shared-world unit, owned by its hirer; another player
	// cannot dismiss it or talk to it as a village NPC (AUD-b3d62e4, AUD-d208692).
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	if (Unit->MercNumber >= 0 && FMath::Max<int64>(Owner, 0) != (Session && Unit->MercNumber >= 1 ? Session->MercOwner(Unit->MercNumber) : 0))
	{
		return Out;
	}
	// vm.gd recalc_merc_briefings writes each player's own merc variables (AUD-696bbe2).
	std::vector<std::pair<std::string, float>> Vars = Script->BriefingVars();
	if (Session && Owner > 0)
	{
		Session->OverlayMercVars(Owner, Vars);
	}
	// Briefings.visible_for: rows whose texts.res "briefing <id>" ("constr" for
	// the trader) has a title; the variable stays for the others.
	// A quest map's own conversation: the title rule every seat's list uses (TopicText, CL-398).
	const UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(this);
	const FTopicText Text = SeatTopicText(this);
	const auto TextOf = [&Text](const std::string& Key) { return TopicText(Text, Key); };
	// A network game sorts a speaker's topics by id (native 607320 when 57f440; Briefings.pending_for under
	// multiplayer_game): the base's conversations (intro_*) before the quests by their map (GitHub #190).
	const bool bNetwork = EICoopSessionIdentity::MenuSession() || (Lmp && Lmp->Active());
	std::string MapName = EIUnreal::Utf8(Unit->MobName);
	// The script binding owns this name when several map actors share it (Gipat's pigs).
	if (const AEIUnit* Named = Script->FindScriptUnit(ei::script::nameId(MapName)); Named && Named != Unit)
	{
		MapName.clear();
	}
	std::vector<ei::talk::Topic> Visible;
	for (const ei::talk::TopicRow& Row : ei::talk::visibleTopics(ei::talk::pending(Vars, MapName, Unit->ScriptId, bNetwork), TextOf))
	{
		Visible.push_back(Row.topic);
	}
	// Briefings.available_for + interact: a Lost in Astral paid offer as the buyer's purse decides it now.
	const ei::talkoffers::Buyer Buyer = BuyerFor(this, Unit, Owner);
	// GitHub #315: in the co-op campaign the story is the host's main hero's; a guest seat keeps trade, hire and paid
	// rows (ei::talkoffers::seatTopics). One rule for both seats: the guest's list and the host's check of its pick
	// (TopicBy) both come from here. A network quest game (LMP) keeps every player's topics.
	// The player commanding the main hero makes that hero's story choices
	// when there is no local host. The same check runs again at selection.
	const bool bGuestOfCampaign = Owner > 0 && Session && !(Lmp && Lmp->Active()) && Owner != Session->CampaignLeader();
	// GitHub #314 stage 2 (owner Q-93, Q-97): a base whose story is frozen while a guest visits it alone keeps only the
	// trader; every other row ends in a script handler that does not run there.
	const std::vector<ei::talk::Topic> Offered = ei::talkoffers::buyerTopics(Visible, Buyer);
	const std::vector<ei::talk::Topic> Taken = ei::talkoffers::seatTopics(Offered, Buyer, bGuestOfCampaign, Script->StoryFrozen());
	if (bStoryWithheld && Script->StoryFrozen())
		for (const ei::talk::Topic& T : Offered)
			if (!ei::talkoffers::frozenBaseMayTake(T) && !ei::talk::topicTitle(T.id, TextOf).empty()) *bStoryWithheld = true;
	for (const ei::talk::Topic& T : Taken)
	{
		const std::string Title = ei::talk::topicTitle(T.id, TextOf);
		if (!Title.empty())
		{
			Out.Emplace(FString::Printf(TEXT("b.%s.%s"), *EIUnreal::Wide(T.owner), *EIUnreal::Wide(T.id)), EIUnreal::Wide(Title));
		}
	}
	return Out;
}

bool UEIBriefingSubsystem::HasPendingTalk(const AEIUnit* Unit, int64 Owner) const
{
	if (!Unit || !Unit->IsAlive() || !IsVillage(this))
	{
		return false;
	}
	for (const TPair<FString, FString>& Row : Topics(Unit, Owner))
	{
		// b.<owner>.<topic>: the trader's constr* entries are not conversations.
		FString RowOwner, Topic;
		if (!Row.Key.RightChop(2).Split(TEXT("."), &RowOwner, &Topic) || !Topic.StartsWith(TEXT("constr"), ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

bool UEIBriefingSubsystem::VillageTalkReady(const AEIUnit* Unit)
{
	// _talk_command Stop or Rest with nothing posted: a walk, order, fight, loot or cast is not (a standing fighter
	// or looter was admitted before; AUD-0353595).
	if (!Unit || !Unit->IsAlive()) return false;
	const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController());
	return AI && Unit->GetVelocity().SizeSquared2D() < 1.0 && AI->HoldsTalkCommand();
}

bool UEIBriefingSubsystem::VillagePersonaReady(const AEIUnit* Unit, UEIGameDataSubsystem* Data)
{
	// pick_hover's unit (not hidden by the map or a script), living and village_talk_ready, with a persona title.
	return Unit && Data && !Unit->bPlayerUnit && !Unit->IsHidden() && !Unit->bScriptHidden && VillageTalkReady(Unit)
		&& Data->VillagePersona(Unit->ScriptId) != nullptr;
}

bool UEIBriefingSubsystem::CanTalkTo(const AEIUnit* Unit, int64 Owner) const
{
	return IsVillage(this) && VillageTalkReady(Unit) && !Topics(Unit, Owner).IsEmpty();
}

bool UEIBriefingSubsystem::Interact(AEIUnit* Unit)
{
	// Another click replaces this player's own list, as Briefings.interact re-sends it (AUD-e76070a).
	if (InConversation() || !Unit || !Unit->IsAlive())
	{
		return false;
	}
	// Nothing pending: the list does not open. CL-398: the list every seat shows (a guest's GuestTopics too).
	const TArray<TPair<FString, FString>> Rows = Topics(Unit);
	if (!ShowTopicList(Rows, SeatTopicText(this)))
	{
		return false;
	}
	TopicUnit = Unit;
	return true;
}

UEIBriefingSubsystem::FTopicText UEIBriefingSubsystem::SeatTopicText(const UObject* Context)
{
	// This process's install in its own language (AUD-307965f): the host's for its list, a guest's for the host's
	// rows. Used at once by the caller.
	FTopicText Out;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	const UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(Context);
	Out.Line = [Data](const FString& Key) { return Data && Data->IsOpen() ? Data->TextLine(Key) : FString(); };
	Out.QuestMap = [Lmp, Context](const FString& Id) { return Lmp ? Lmp->BriefingTitle(Context, Id) : FString(); };
	return Out;
}

std::string UEIBriefingSubsystem::TopicText(const FTopicText& Text, const std::string& Key)
{
	// briefings.gd interact: GameData.text("briefing " + id), else session.quest_text (a quest map's own
	// conversation, UEILmpSubsystem::BriefingTitle by the id after "briefing ").
	const FString Wanted = EIUnreal::Wide(Key);
	FString Title = Text.Line ? Text.Line(Wanted) : FString();
	if (Title.IsEmpty() && Text.QuestMap)
	{
		Title = Text.QuestMap(Wanted.RightChop(9));
	}
	return EIUnreal::Utf8(Title);
}

TArray<FString> UEIBriefingSubsystem::TopicListTitles(const FTopicText& Text, const TArray<TPair<FString, FString>>& Rows)
{
	TArray<FString> Titles;
	for (const TPair<FString, FString>& R : Rows)
	{
		FString Id;
		if (!R.Key.Split(TEXT("."), nullptr, &Id, ESearchCase::IgnoreCase, ESearchDir::FromEnd)) Id = R.Key;
		const std::string Local = ei::talk::topicTitle(EIUnreal::Utf8(Id), [&Text](const std::string& Key) { return TopicText(Text, Key); });
		// The authority's title only where this install has neither text (it decided the row from its own).
		Titles.Add(!Local.empty() ? EIUnreal::Wide(Local) : R.Value);
	}
	// dialog_panel.gd show_topics: this seat's "briefing goodbye", else the remake's Goodbye.
	const FString Bye = Text.Line ? Text.Line(TEXT("briefing goodbye")) : FString();
	Titles.Add(Bye.IsEmpty() ? EIText::T(TEXT("Goodbye")) : Bye);
	return Titles;
}

bool UEIBriefingSubsystem::ShowTopicList(const TArray<TPair<FString, FString>>& Rows, const FTopicText& Text)
{
	if (Rows.IsEmpty())
	{
		return false;
	}
	EnsurePanel();
	if (!Panel.IsValid())
	{
		return false;
	}
	TopicVars.Reset();
	for (const TPair<FString, FString>& R : Rows)
	{
		TopicVars.Add(R.Key);
	}
	Panel->ShowTopics(TopicListTitles(Text, Rows));
	return true;
}

void UEIBriefingSubsystem::TopicClick()
{
	++TalkClicks;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\base\\click1.wav"));
}

void UEIBriefingSubsystem::InteractFor(int64 Owner, AEIUnit* Hero, AEIUnit* Unit)
{
	// Briefings.interact: the "topics" event to that player alone.
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	if (!Session || InConversation() || !Hero || !Unit || !Unit->IsAlive())
	{
		return;
	}
	bool bWithheld = false;
	const TArray<TPair<FString, FString>> Rows = Topics(Unit, Owner, &bWithheld);
	if (bWithheld)
	{
		// GitHub #314 stage 2 (owner Q-93): the conversations this guest cannot have at the base, said, not silently gone.
		FEICoopGuestEvent Notice;
		Notice.Kind = EEICoopGuestEvent::Message;
		Notice.A = EIText::Keyed(TEXT("The story waits for the whole party: only trading works at the base until you rejoin it."));
		Session->BroadcastGuests(Notice, Owner);
		++FrozenTalkNotices;
	}
	if (Rows.IsEmpty())
	{
		return;
	}
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::Topics;
	Event.Entity = Session->EntityOf(Unit);
	for (const TPair<FString, FString>& R : Rows)
	{
		Event.Names.Add(R.Key);
		Event.Values.Add(R.Value);
	}
	Session->BroadcastGuests(Event, Owner);
}

void UEIBriefingSubsystem::TalkClick(int64 Owner, AEIUnit* Unit)
{
	UEICoopSessionSubsystem* Session = Owner > 0 ? UEICoopSessionSubsystem::Get(this) : nullptr;
	if (!Session)
	{
		TopicClick();
		return;
	}
	++TalkClicks;
	// The guest's machine plays it (its GuestTopics with no names): a click opens nothing there either.
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::Topics;
	Event.Entity = Unit ? Session->EntityOf(Unit) : 0;
	Session->BroadcastGuests(Event, Owner);
}

bool UEIBriefingSubsystem::TopicBy(int64 Owner, AEIUnit* Hero, AEIUnit* Partner, const FString& Var, int32& OutShop)
{
	OutShop = -1;
	if (InConversation() || !Hero || !Partner || !Partner->IsAlive())
	{
		return false;
	}
	// briefings.gd topic: the buyer may have spent or received money since the list opened; a paid offer plays its
	// authored response for the purse now (one path for the host's click and a guest's request).
	const TArray<TPair<FString, FString>> Rows = Topics(Partner, Owner);
	const auto Available = TopicsOf(Rows);
	const auto Buyer = BuyerFor(this, Partner, Owner);
	const FString Chosen = EIUnreal::Wide(ei::talkoffers::buyerSelection(Available, Buyer, EIUnreal::Utf8(Var)));
	const bool bRemapped = !Chosen.Equals(Var, ESearchCase::CaseSensitive);
	if (!Rows.ContainsByPredicate([&Chosen, bRemapped](const TPair<FString, FString>& R)
		{ return bRemapped ? R.Key.Equals(Chosen, ESearchCase::CaseSensitive) : R.Key == Chosen; }))
	{
		return false;
	}
	FString Id;
	Chosen.Split(TEXT("."), nullptr, &Id, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
	if (Id.StartsWith(TEXT("constr"), ESearchCase::IgnoreCase))
	{
		// atof(id.Mid(7)): "constr.current" and the trader's camp screen (Session.open_shop restocks the record).
		OutShop = int32(FCString::Atof(*Id.Mid(7)));
		return true;
	}
	const UEIScriptSubsystem* Story = UEIScriptSubsystem::Get(this);
	// GH-315, GH-354. Story and mercenary scenes use the campaign hero's
	// recorded lines. The player who chose the offer still owns the hire.
	if (const auto* Session = UEICoopSessionSubsystem::Get(this); Owner > 0 && Session)
	{
		const bool bMerc = !EILmp::Active(this) && ei::training::mercTopic(EIUnreal::Utf8(Chosen)).first > 0;
		for (const auto& T : Available)
		{
			if (EIUnreal::Wide("b." + T.owner + "." + T.id) != Chosen) continue;
			if (!bMerc && (Owner != Session->CampaignLeader() || ei::talkoffers::guestMayTake(T, Buyer))) break;
			Hero = Story ? Story->Hero() : nullptr;
			if (!Hero || !Hero->IsAlive()) return false;
			break;
		}
	}
	SpeakerOwner = Owner;
	bSpeakerChosen = true;
	TalkingHero = Hero;
	Play(Id, Chosen, Partner, Story && Story->OriginalVillageStage(Hero, Partner, Chosen));
	return true;
}

void UEIBriefingSubsystem::DoneBy(int64 Owner, const FString& Var)
{
	// Briefings.complete(player, var) for every player, the host's own close too (OnDone -> DoneBy(0), CL-392):
	// whoever closes it first ends it (var == active); the speaker keeps the credit.
	if (Active.IsEmpty() || Active != Var)
	{
		return;
	}
	if (Panel.IsValid())
	{
		Panel->Hide();
	}
	Complete(Var);
}

void UEIBriefingSubsystem::SkipBy(int64 Owner)
{
	if (!bSpeakerChosen || SpeakerOwner == Owner)
	{
		DoSkipStaging();
	}
}

void UEIBriefingSubsystem::GuestTopics(const FEICoopGuestEvent& Event)
{
	if (Event.Names.IsEmpty())
	{
		// GH-274: the host's TalkClick: a unit ready to talk with nothing to say only clicks.
		TopicClick();
		return;
	}
	// CL-398: the host's rows (its order, variables and titles) through the list every seat shows, titled in this
	// guest's own language with the host's fallbacks (AUD-307965f).
	TArray<TPair<FString, FString>> Rows;
	for (int32 I = 0; I < Event.Names.Num(); ++I)
	{
		Rows.Emplace(Event.Names[I], Event.Values.IsValidIndex(I) ? Event.Values[I] : FString());
	}
	if (!ShowTopicList(Rows, SeatTopicText(this)))
	{
		return;
	}
	GuestTopicEntity = Event.Entity;
	++GuestTopicsShown;
}

void UEIBriefingSubsystem::GuestStaging(const FEICoopGuestEvent& Event)
{
	EnsurePanel();
	if (Panel.IsValid())
	{
		if (bStaging && Active == Event.A && Panel->Mode == SEIDialogBox::EMode::Staging) return;  // a joiner's replay
		Active = Event.A;
		Brief = Event.B;
		bStaging = true;
		Panel->ShowStaging();
	}
}

void UEIBriefingSubsystem::GuestDialog(const FEICoopGuestEvent& Event)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	auto* PC = EICoopGuest::Guest(this);
	if (!Data || !Data->IsOpen() || !PC)
	{
		return;
	}
	// A replay of the conversation already on (ReplayStoryEvents) keeps its phrase.
	if (Panel.IsValid() && !bStaging && Active == Event.A && Brief == Event.B
		&& (Panel->Mode == SEIDialogBox::EMode::Playing || Panel->Mode == SEIDialogBox::EMode::Last)) return;
	ei::talk::Briefing B;
	if (!ReadBriefing(*Data, Event.B, B)) return;
	EnsurePanel();
	if (!Panel.IsValid()) return;
	for (int32 I = 0; I < 3; ++I)
	{
		CastBodies[I] = Event.Entities.IsValidIndex(I) && Event.Entities[I] > 0 ? PC->HUDSubject(Event.Entities[I]) : nullptr;
		GuestProto[I] = Event.Values.IsValidIndex(I) ? Event.Values[I] : FString();
	}
	Names.Reset();
	CastSlots.Reset();
	ShownSpeakers.Reset();
	for (int32 I = 0; I < Event.Names.Num() && I < Event.Slots.Num(); ++I)
	{
		const int32 Slot = Event.Slots[I];
		ShownSpeakers.Add(Event.Names[I]);
		if (Slot >= 0 && Slot < 3)
		{
			CastSlots.Add(Event.Names[I], Slot);
			Names.Add(Event.Names[I], CastBodies[Slot]);
		}
	}
	Active = Event.A;
	Brief = Event.B;
	bStaging = false;
	Panel->ShowBriefing(Active, Brief, B.phrases, SpeakerNames(*Data, B, Event.C));
	++GuestDialogsShown;
}

void UEIBriefingSubsystem::GuestClose(const FEICoopGuestEvent& Event)
{
	// "dialog_close": a peer finished it first.
	if (Panel.IsValid() && Panel->Mode != SEIDialogBox::EMode::Hidden && (Event.A.IsEmpty() || Panel->VarId == Event.A || Panel->Mode == SEIDialogBox::EMode::Staging))
	{
		Panel->Hide();
	}
	Active.Reset();
	Brief.Reset();
	bStaging = false;
}

void UEIBriefingSubsystem::OnTopic(int32 Row)
{
	if (!TopicVars.IsValidIndex(Row))
	{
		return;  // Goodbye
	}
	const FString Var = TopicVars[Row];
	if (EICoopGuest::IsGuest(this))
	{
		EICoopGuest::Send(this, ei::coopguest::Order::Topic, Var, FString(), FString(), TArray<FString>(), TArray<FString>(), false, GuestTopicEntity);
		return;
	}
	// The host's own pick through the one topic rule, as player 0 (ONE-topic).
	const UEIScriptSubsystem* Story = UEIScriptSubsystem::Get(this);
	int32 Shop = -1;
	if (TopicBy(0, Story ? Story->Hero() : nullptr, TopicUnit.Get(), Var, Shop) && Shop >= 0)
	{
		if (UEICampSubsystem* Camp = UEICampSubsystem::Get(this)) Camp->OpenShop(Shop);
	}
}

FString UEIBriefingSubsystem::NamedKey(const FString& Id) const
{
	// _named_key: the temporary b.* table's first b.<owner>.<id>.
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	for (const auto& V : Script ? Script->VarList() : std::vector<std::pair<std::string, float>>())
	{
		TArray<FString> Parts;
		EIUnreal::Wide(V.first).ParseIntoArray(Parts, TEXT("."), false);
		if (Parts.Num() == 3 && Parts[0] == TEXT("b") && Parts[2].Equals(Id, ESearchCase::IgnoreCase))
		{
			return EIUnreal::Wide(V.first);
		}
	}
	return FString();
}

void UEIBriefingSubsystem::PlayNamed(const FString& Id)
{
	++NamedRequests;
	if (const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this); Movie && Movie->IsPlaying())
	{
		AfterMovie.Add(Id);
		++NamedQueued;
		return;
	}
	Play(Id, FString(), nullptr, true);
}

void UEIBriefingSubsystem::Play(const FString& Id, const FString& VarName, AEIUnit* Partner, bool bInstant)
{
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Script || !Data || !Data->IsOpen())
	{
		return;
	}
	FString Var = VarName;
	NamedId = VarName.IsEmpty() ? Id : FString();
	if (Var.IsEmpty())
	{
		// _named_key: the b.<owner>.<id> that exists, else an event id for the
		// box only (Complete looks again and creates no variable).
		Var = NamedKey(Id);
		Var = Var.IsEmpty() ? FString::Printf(TEXT("b.%s.%s"), *ZoneId(this), *Id) : Var;
	}
	ei::talk::Briefing B;
	if (!ReadBriefing(*Data, Id, B))
	{
		// A missing text completes at once (and closes what is shown).
		++Missing;
		if (Panel.IsValid())
		{
			Panel->Hide();
		}
		Complete(Var);
		return;
	}
	if (!EIServer::Requested())
	{
		EnsurePanel();
		if (!Panel.IsValid()) return;
	}
	Names.Reset();
	for (const std::string& Actor : B.actors)
	{
		if (AEIUnit* U = ActorUnit(EIUnreal::Wide(Actor)))
		{
			Names.Add(EIUnreal::Wide(Actor), U);
		}
	}
	TMap<int64, AEIUnit*> Units;
	const ei::talk::Cast C = ei::talk::castOf(B.actors, [&](const std::string& Actor) -> int64_t
		{
			AEIUnit* U = ActorUnit(EIUnreal::Wide(Actor));
			if (U)
			{
				Units.Add(U->ScriptId, U);
			}
			return U ? U->ScriptId : -1;
		}, Partner ? Partner->ScriptId : -1);
	if (Partner)
	{
		Units.Add(Partner->ScriptId, Partner);
	}
	const int64 Ids[3] = {C.a, C.b, C.c};
	for (int32 I = 0; I < 3; ++I)
	{
		AEIUnit** U = Ids[I] >= 0 ? Units.Find(Ids[I]) : nullptr;
		Actors[I] = U ? *U : nullptr;
		CastBodies[I] = Actors[I].Get();
	}
	CastSlots.Reset();
	ShownSpeakers.Reset();
	for (const auto& Named : Names)
	{
		ShownSpeakers.Add(Named.Key);
		for (int32 I = 0; I < 3; ++I)
		{
			if (CastBodies[I].IsValid() && CastBodies[I] == Named.Value)
			{
				CastSlots.Add(Named.Key, I);
				break;
			}
		}
	}
	PendingPhrases = B.phrases;
	PendingSpeakers = SpeakerNames(*Data, B, TalkHeroName());
	Active = Var;
	Brief = Id;
	LastStarted = Var;
	++Started;
	StageCast(bInstant);
	if (Movers.IsEmpty())
	{
		StartPhrases();
	}
	else
	{
		// Mode STAGING: the box is up (the HUD hidden) while they walk.
		bStaging = true;
		StagingSeconds = 0.0f;
		++Staged;
		if (Panel.IsValid()) Panel->ShowStaging();
		if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
		{
			FEICoopGuestEvent Event;
			Event.Kind = EEICoopGuestEvent::Staging;
			Event.A = Active;
			Event.B = Brief;
			Session->BroadcastGuests(Event);
		}
	}
}

FVector UEIBriefingSubsystem::GroundAt(float X, float Y) const
{
	const AEIMapActor* Map = nullptr;
	for (TActorIterator<AEIMapActor> It(GetWorld()); It && !Map; ++It)
	{
		Map = *It;
	}
	return FVector(X * 100.0f, -Y * 100.0f, Map ? Map->StandableHeightAtEI(X, Y) * 100.0f : 0.0f);
}

bool UEIBriefingSubsystem::ResolvePlacement(AEIUnit* U, const FVector& Ground, bool bSkipWalk, FVector& At) const
{
	const UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this);
	const bool bCage = Daylight && Daylight->Zone.cage;
	FVector Candidate = Ground;
	if (bSkipWalk || bCage)
	{
		// Skip to the end of a walk the actor could make. The grid can return a
		// reachable endpoint short of the requested mark when scenery blocks it.
		EINavQuery::FPathOptions Options;
		Options.LimitM = FVector::Dist2D(U->GetActorLocation(), Ground) / 100.0 * 3.0 + 10.0;
		Options.bLiftAllUnits = bCage && !bSkipWalk;
		EINavQuery::FPath Path;
		if (!EINavQuery::FindPath(this, U, U->GetActorLocation(), Ground, Options, Path) || !Path.bFits)
		{
			return false;
		}
		// An instant cage scene keeps the actors on their own side if the
		// triangle mark cannot be reached.
		if (bCage && !bSkipWalk && (Path.bPartial || FVector::Dist2D(Path.End, Ground) > 25.0))
		{
			return false;
		}
		Candidate = Path.End;
	}

	FVector Walkable;
	if (!EINavQuery::Project(this, U, Candidate, 0.0f, Walkable, FVector(25.0, 25.0, 250.0)) ||
		FVector::Dist2D(Walkable, Candidate) > 25.0)
	{
		return false;
	}
	const UCapsuleComponent* Capsule = U->GetCapsuleComponent();
	At = Walkable + FVector(0.0, 0.0, Capsule->GetScaledCapsuleHalfHeight() + 2.0);
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(EIBriefingPlacement), false, U);
	const FCollisionResponseParams Response(Capsule->GetCollisionResponseToChannels());
	return !GetWorld()->OverlapBlockingTestByChannel(At, FQuat::Identity, Capsule->GetCollisionObjectType(),
		FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight()), Query, Response);
}

void UEIBriefingSubsystem::Place(AEIUnit* U, const FVector& Ground, float Angle, bool bSkipWalk)
{
	// World.dialog_place tries the mark, then always drops the order and faces.
	FVector At;
	const bool bCanPlace = ResolvePlacement(U, Ground, bSkipWalk, At);
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
	{
		AI->ScriptStop();
	}
	if (bCanPlace && U->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics))
	{
		U->SetLogicSpot(At);
		U->NoteLogicDrawn(At);
		if (UEIGridNav* Grid = UEIGridNav::Get(U))
		{
			Grid->SyncPlacedUnit(U);
		}
	}
	U->SetActorRotation(FRotator(0.0f, -FMath::RadiansToDegrees(Angle), 0.0f));
}

void UEIBriefingSubsystem::StageCast(bool bInstant)
{
	// Briefings._face: the marks of the cast's movers (ei::talk::stage).
	Movers.Reset();
	Returns.Reset();
	AEIUnit* A = Actors[0].Get();
	AEIUnit* B = Actors[1].Get();
	AEIUnit* C = Actors[2].Get();
	if (!A || !B)
	{
		return;
	}
	auto At = [](const AEIUnit* U, float* Out)
	{
		const FVector L = U->GetActorLocation();
		Out[0] = float(L.X / 100.0);
		Out[1] = float(-L.Y / 100.0);
	};
	auto Facing = [](const AEIUnit* U) { return -FMath::DegreesToRadians(float(U->GetActorRotation().Yaw)); };
	float Pa[2], Pb[2], Pc[2];
	At(A, Pa);
	At(B, Pb);
	if (C)
	{
		At(C, Pc);
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	const ei::DbRow* Row = Db ? Db->find("monster_prototypes", EIUnreal::Utf8(B->Prototype)) : nullptr;
	const UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this);
	const bool bCage = Daylight && Daylight->Zone.cage;
	const ei::talk::Stage S = ei::talk::stage(Pa, Facing(A), Pb, Facing(B), Row ? ei::Database::number(*Row, "dialog_cam_distance", 0.0f) : 0.0f,
		bCage, C ? Pc : nullptr);
	// The third actor (and a #cage partner) walk back afterwards. briefings.gd _remember_return (native 6064a0 /
	// LiA53fbb0): a walk back still under way from an earlier conversation keeps its spot and facing.
	auto Remember = [&](AEIUnit* U)
	{
		const int32 Earlier = Restores.IndexOfByPredicate([U](const FRestore& R) { return R.Walk.Unit.Get() == U; });
		if (Earlier != INDEX_NONE)
		{
			Returns.Add({U, Restores[Earlier].Walk.To, Restores[Earlier].Walk.Angle});
			return;
		}
		Returns.Add({U, U->GetActorLocation() - FVector(0.0f, 0.0f, U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()), Facing(U)});
	};
	if (C)
	{
		Remember(C);
	}
	if (bCage)
	{
		Remember(B);
	}
	// The cast is this conversation's now (world.gd: _stage replaces the unit's mover).
	Restores.RemoveAll([A, B, C](const FRestore& R)
	{
		const AEIUnit* U = R.Walk.Unit.Get();
		return !U || U == A || U == B || U == C;
	});
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	auto Stage = [&](AEIUnit* U, const float* Mark, float Angle)
	{
		// CL-162: the staging order takes the unit's order slot; a script turn queued before it does not run after.
		if (Script)
		{
			Script->DropQueuedSteps(U);
		}
		const FVector To = GroundAt(Mark[0], Mark[1]);
		if (bInstant)
		{
			Place(U, To, Angle);
		}
		else
		{
			// 6064a0 -> 608990: the ordinary AI move, which SleepUntilIdle waits on (CL-654).
			if (Script) Script->OrderStoryMove(U, To, false);
			else U->MoveTo(To, false);
			Movers.Add({U, To, Angle});
		}
	};
	if (S.moveA)
	{
		Stage(A, S.a, S.angleA);
	}
	if (S.moveB)
	{
		Stage(B, S.b, S.angleB);
	}
	if (C && S.moveC)
	{
		Stage(C, S.c, S.angleC);
	}
	if (bInstant)
	{
		FaceCast();
	}
}

bool UEIBriefingSubsystem::HoldsCastMember(const AEIUnit* Unit) const
{
	// -EITalkScriptTurnsRun: script turns run during a conversation, as before 2026-11-29 (a same-build control).
	static const bool bRun = FParse::Param(FCommandLine::Get(), TEXT("EITalkScriptTurnsRun"));
	if (bRun || !Unit || !(IsActive() || bStaging)) return false;
	for (const TWeakObjectPtr<AEIUnit>& A : Actors)
	{
		if (A.Get() == Unit) return true;
	}
	return false;
}

void UEIBriefingSubsystem::FaceCast()
{
	AEIUnit* A = Actors[0].Get();
	AEIUnit* B = Actors[1].Get();
	if (!A || !B)
	{
		return;
	}
	const FVector Pa = A->GetActorLocation(), Pb = B->GetActorLocation(), Mid = (Pa + Pb) * 0.5;
	auto Face = [](AEIUnit* U, const FVector& Toward)
	{
		const FVector D = Toward - U->GetActorLocation();
		if (!FMath::IsNearlyZero(D.X) || !FMath::IsNearlyZero(D.Y))
		{
			U->SetActorRotation(FRotator(0.0f, FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X)), 0.0f));
		}
	};
	Face(A, Pb);
	Face(B, Pa);
	if (AEIUnit* C = Actors[2].Get())
	{
		Face(C, Mid);
	}
}

void UEIBriefingSubsystem::TickRestores(float DeltaTime)
{
	// world.gd _tick_dialog_movers for the "restore" rows (ei::talk::returnStep).
	// -EITalkReturnNoTurn: the walk back as before 2026-11-14 (no turn at the spot), a same-build control.
	static const bool bNoTurn = FParse::Param(FCommandLine::Get(), TEXT("EITalkReturnNoTurn"));
	if (bNoTurn)
	{
		Restores.Reset();
		return;
	}
	for (int32 I = Restores.Num() - 1; I >= 0; --I)
	{
		FRestore& R = Restores[I];
		AEIUnit* U = R.Walk.Unit.Get();
		if (!U || !U->IsAlive())
		{
			Restores.RemoveAt(I);
			continue;
		}
		const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
		const float Distance = float(FVector::Dist2D(U->GetActorLocation(), R.Walk.To) / 100.0);
		const float TargetYaw = -FMath::RadiansToDegrees(R.Walk.Angle);
		const float Error = FMath::DegreesToRadians(FMath::FindDeltaAngleDegrees(float(U->GetActorRotation().Yaw), TargetYaw));
		switch (ei::talk::returnStep(R.State, DeltaTime, Distance, !AI || AI->IsIdle(), Error))
		{
		case ei::talk::ReturnAction::Walk:
			break;
		case ei::talk::ReturnAction::StartTurn:
		case ei::talk::ReturnAction::Turn:
		{
			FRotator Rot = U->GetActorRotation();
			Rot.Yaw = FMath::FixedTurn(float(Rot.Yaw), TargetYaw, FMath::RadiansToDegrees(ei::talk::ReturnTurnRate) * DeltaTime);
			U->SetActorRotation(Rot);
			break;
		}
		case ei::talk::ReturnAction::Done:
			U->SetActorRotation(FRotator(0.0f, TargetYaw, 0.0f));
			++ReturnTurns;
			Restores.RemoveAt(I);
			break;
		case ei::talk::ReturnAction::Place:
			Place(U, R.Walk.To, R.Walk.Angle);
			++ReturnPlaced;
			Restores.RemoveAt(I);
			break;
		}
	}
}

void UEIBriefingSubsystem::StartPhrases()
{
	// staging_tick's end: the walks over, the cast turned to each other.
	if (bStaging)
	{
		LastStagingSeconds = StagingSeconds;
		// GitHub #259: a walk that ended on its own is still the grid mover's (it stops within 60 cm and turns
		// the unit along its path to the mark). world.gd _tick_dialog_movers pins an arrived mover before it turns,
		// as dialog_place does for a skip: the walk is stopped here, so the cast's facing is kept.
		if (!FParse::Param(FCommandLine::Get(), TEXT("EITalkWalkKeepsMoving")))
		{
			for (const FWalk& M : Movers)
			{
				AEIUnit* U = M.Unit.Get();
				if (AEIUnitAI* AI = U && U->IsAlive() ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
				{
					AI->ScriptStop();
				}
			}
		}
		FaceCast();
	}
	bStaging = false;
	Movers.Reset();
	if (!Active.IsEmpty() && (Panel.IsValid() || EIServer::Requested()))
	{
		if (Panel.IsValid()) Panel->ShowBriefing(Active, Brief, PendingPhrases, PendingSpeakers);
		// Session.broadcast "dialog": every peer shows the conversation, with its
		// own language's text. The cast is named by the session's entities.
		if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
		{
			FEICoopGuestEvent Event;
			Event.Kind = EEICoopGuestEvent::Dialog;
			Event.A = Active;
			Event.B = Brief;
			Event.C = TalkHeroName();  // the host's own speaker name (CL-512)
			for (int32 I = 0; I < 3; ++I)
			{
				Event.Entities.Add(Session->EntityOf(Actors[I].Get()));
				Event.Values.Add(Actors[I].IsValid() ? Actors[I]->Prototype : FString());
			}
			// Every shown speaker: its cast slot, else ShownSpeaker (PAR-74d614e).
			for (const FString& Named : ShownSpeakers)
			{
				const int32* Slot = CastSlots.Find(Named);
				Event.Names.Add(Named);
				Event.Slots.Add(Slot ? *Slot : ei::talk::ShownSpeaker);
			}
			Session->BroadcastGuests(Event);
		}
	}
}

void UEIBriefingSubsystem::SkipStaging()
{
	// This seat's own skip: a guest asks the host, the host is player 0 (ONE-skip).
	if (EICoopGuest::Send(this, ei::coopguest::Order::DialogSkip))
	{
		return;
	}
	SkipBy(0);
}

void UEIBriefingSubsystem::DoSkipStaging()
{
	if (!bStaging)
	{
		return;
	}
	for (const FWalk& M : Movers)
	{
		if (AEIUnit* U = M.Unit.Get(); U && U->IsAlive())
		{
			Place(U, M.To, M.Angle, true);
		}
	}
	++StagingSkips;
	StartPhrases();
}

void UEIBriefingSubsystem::OnDone(const FString& VarName)
{
	// This seat's own close: a guest asks the host, the host is player 0 (Session "dialog_done", CL-392).
	if (EICoopGuest::Send(this, ei::coopguest::Order::DialogDone, VarName))
	{
		Active.Reset();
		Brief.Reset();
		return;
	}
	DoneBy(0, VarName);
}

void UEIBriefingSubsystem::Complete(const FString& InVarName)
{
	// Briefings.complete: the third actor (and a #cage partner) walk back, the
	// variable to 2, the rewards, then #OnBriefingComplete(player, key). A
	// script's request looks up its owner now; with none it only closes.
	const FString VarName = NamedId.IsEmpty() ? InVarName : NamedKey(NamedId);
	NamedId.Reset();
	const int64 TalkingOwner = SpeakerOwner;
	SpeakerOwner = 0;
	bSpeakerChosen = false;
	TalkingHero = nullptr;
	if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
	{
		FEICoopGuestEvent Event;
		Event.Kind = EEICoopGuestEvent::DialogClose;
		Event.A = Active;
		Session->BroadcastGuests(Event);
	}
	Active.Reset();
	Brief.Reset();
	bStaging = false;
	Movers.Reset();
	// 608410 / LiA53bd80: the third actor first, then a #cage partner, walking; each turns at its spot. 608990 is the
	// ordinary AI move, so a script's SleepUntilIdle waits for the walk back (CL-654: cz1h's door walk after brief_5).
	UEIScriptSubsystem* Walks = UEIScriptSubsystem::Get(this);
	for (const FWalk& R : Returns)
	{
		if (AEIUnit* U = R.Unit.Get(); U && U->IsAlive())
		{
			if (Walks) Walks->OrderStoryMove(U, R.To, false);
			else U->MoveTo(R.To, false);
			Restores.RemoveAll([U](const FRestore& Old) { return Old.Walk.Unit.Get() == U; });
			Restores.Add({R, ei::talk::ReturnWalk()});
			++ReturnWalks;
		}
	}
	Returns.Reset();
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	if (VarName.IsEmpty() || !Script)
	{
		return;
	}
	// merc_briefing_done runs first (hire / dismiss, the topics recalculated).
	if (AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
	{
		Mode->MercBriefingDone(VarName, TalkingOwner);
	}
	Script->SetVar(EIUnreal::Utf8(VarName), 2.0f);
	FString Id;
	if (!VarName.Split(TEXT("."), nullptr, &Id, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
	{
		Id = VarName;
	}
	{
		// Rewards go to the talking player's purse, a find for the others.
		FEICoopPurseScope Purse(UEICoopSessionSubsystem::Get(this), TalkingOwner, true);
		if (VarName.StartsWith(TEXT("sq."), ESearchCase::IgnoreCase))
		{
			EISideQuests::BriefingDone(this, VarName);  // a side quest's offer / reward
		}
		else if (UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(this); !Lmp || !Lmp->BriefingDone(this, VarName))  // SideQuests.lmp_briefing
		{
			GiveRewards(Id, TalkingOwner);
		}
	}
	// 592090 / briefings.gd complete: the speaker's player, even when another peer closed it (AUD-d1295da). The
	// original handlers pass it to GSSetVarMax only (one shared table); the seat is the original's player index.
	const UEICoopSessionSubsystem* Seats = UEICoopSessionSubsystem::Get(this);
	Script->FireEvent("#OnBriefingComplete", float(Seats ? Seats->SeatOfOwner(TalkingOwner) : 0), EIUnreal::Utf8(VarName));
	// The original queues the variable and the handler as a world script; in a base zone five script ticks run at once
	// (QueueBriefingScript), so the handler's effects are there before the next frame (ACC-2823a03: about 275 ms later).
	if (IsVillage(this))
	{
		Script->RunTicksNow(5);
	}
	LastCompleted = VarName;
	++Completed;
}

void UEIBriefingSubsystem::GiveRewards(const FString& Id, int64 Owner)
{
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIPlayGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	const ei::talk::Reward R = ei::talk::reward(Db ? Db->find("briefings", EIUnreal::Utf8(Id)) : nullptr);
	if (!R.found || !Script)
	{
		return;
	}
	// No text window lines: the box showed them at the last phrase.
	LastExperience = int32(R.experience);
	LastMoney = R.money;
	if (GS && R.grantsReward())
	{
		// briefings.gd: SmileFaces.party(vm.session, player), the talking player's party (PAR-b83b28f).
		const UEICoopSessionSubsystem* Seats = UEICoopSessionSubsystem::Get(this);
		GS->SmileParty(Seats ? Seats->SeatOfOwner(Owner) : 0);
	}
	if (R.experience != 0.0f)
	{
		Script->GivePartyExperience(R.experience, "talk", Owner);
	}
	if (GS && R.money != 0)
	{
		GS->Money += R.money;
	}
	for (const auto& S : R.sets)
	{
		if (S.second == 2 || Script->Var(S.first) < 1.0f)
		{
			Script->SetVar(S.first, float(S.second));
		}
	}
	if (!GS)
	{
		return;
	}
	// Briefings._rewards: in campaign co-op the quest items are the campaign's one list (LMP: the owner's bag), not
	// the private bag a guest's purse scope stands in (AUD-213f1a7).
	UEICoopSessionSubsystem* QuestSession = UEICoopSessionSubsystem::Get(this);
	for (const std::string& Spec : R.giveItems)
	{
		const ei::play::Stack St = ei::play::parseStack(Spec);
		const FString Item = EIUnreal::Wide(St.id);
		if (!QuestSession || !QuestSession->TakeQuestItemToCampaign(Item, St.count))
		{
			GS->Bag.FindOrAdd(Item) += St.count;
		}
	}
	for (const std::string& Spec : R.takeItems)
	{
		// The native briefing removes one copy for each quest item entry.
		const ei::play::Stack St = ei::play::parseStack(Spec);
		const FString Item = EIUnreal::Wide(St.id);
		const int32 Quantity = Db && ei::play::itemKind(*Db, St.id) == "quest" ? 1 : St.count;
		if (!QuestSession || !QuestSession->TakeQuestItemFromCampaign(Item, Quantity))
		{
			GS->RemoveBagItems(Item, Quantity);
		}
	}
}

TArray<FString> UEIBriefingSubsystem::RewardLines(const FString& BriefId) const
{
	// DialogPanel._reward_lines: "string brief_*" labels with the values, white.
	TArray<FString> Out;
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen())
	{
		return Out;
	}
	const ei::Database* Db = Data->Game().db.get();
	ei::talk::Reward R = ei::talk::reward(Db ? Db->find("briefings", EIUnreal::Utf8(BriefId)) : nullptr);
	if (!R.found)
	{
		// A quest map's briefing (z7q1_3): its quest.reg section, as the original builds it (AUD-6f14bd8: the
		// footer stayed empty while the hand-in paid).
		FString Quest, Part;
		if (BriefId.Split(TEXT("_"), &Quest, &Part, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
		{
			if (const ei::sidequests::Quest* Q = EISideQuests::Find(this, Quest.ToLower()))
			{
				R = ei::sidequests::questBriefingReward(*Q, EIUnreal::Utf8(BriefId));
			}
		}
	}
	if (!R.found)
	{
		return Out;
	}
	auto Label = [Data](const TCHAR* Key) { return Data->TextLine(FString(TEXT("string ")) + Key); };
	auto Item = [Data](const std::string& Spec) { return EIUnreal::Wide(ei::play::itemTitle(Data->Game(), ei::play::parseStack(Spec).id)); };
	if (R.experience > 0.0f)
	{
		Out.Add(Label(TEXT("brief_get_exp")) + TEXT(" ") + FString::FromInt(int32(R.experience)));
	}
	if (R.money > 0)
	{
		Out.Add(Label(TEXT("brief_get_money")) + TEXT(" ") + FString::FromInt(R.money));
	}
	for (const std::string& Spec : R.giveItems)
	{
		if (Spec.rfind("prototype.", 0) != 0)
		{
			Out.Add(Label(TEXT("brief_get_item")) + TEXT(" ") + Item(Spec));
		}
	}
	for (const std::string& Spec : R.takeItems)
	{
		Out.Add(Label(TEXT("brief_lost_item")) + TEXT(" ") + Item(Spec));
	}
	for (int32 Pass = 0; Pass < 2 && Script; ++Pass)
	{
		for (const std::string& Q : Pass == 0 ? R.giveQuests : R.completeQuests)
		{
			TArray<FString> Parts;
			EIUnreal::Wide(Q).ParseIntoArray(Parts, TEXT("."), false);
			if (Parts.Num() != 3)
			{
				continue;
			}
			const std::string Title = Script->QuestDoc(EIUnreal::Utf8(Parts[2])).title;
			if (!Title.empty())
			{
				Out.Add(Label(Pass == 0 ? TEXT("brief_get_quest") : TEXT("brief_complete_quest")) + TEXT(" ") + EIUnreal::Wide(Title));
			}
		}
	}
	if (R.bonus > 0)
	{
		Out.Add(Label(*FString::Printf(TEXT("brief_get_specials_%d"), R.bonus)));
	}
	return Out;
}

void UEIBriefingSubsystem::AimCamera(const ei::talk::Phrase& Phrase, bool bFirst)
{
	// DialogPanel._aim_camera: the shot from where the cast stands (no
	// staging walk yet), the HIDE actors out of view for the phrase.
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	// A guest frames the host's cast through its replicas, which stand on their feet.
	const bool bGuestShot = EICoopGuest::IsGuest(this);
	AActor* Shown[3];
	FString ShownProto[3];
	float ShownHalf[3];
	for (int32 I = 0; I < 3; ++I)
	{
		const AEIUnit* U = Actors[I].Get();
		Shown[I] = CastBodies[I].Get();
		ShownProto[I] = bGuestShot ? GuestProto[I] : U ? U->Prototype : FString();
		ShownHalf[I] = !bGuestShot && U ? U->GetSimpleCollisionHalfHeight() : 0.0f;
	}
	AActor* A = Shown[0];
	if (!PC || !A)
	{
		return;
	}
	ShowUnits();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	ei::talk::ShotCast C;
	C.hasB = Shown[1] != nullptr;
	C.hasC = Shown[2] != nullptr;
	for (int32 I = 0; I < 3; ++I)
	{
		const AActor* U = Shown[I] ? Shown[I] : A;
		const FVector L = U->GetActorLocation();
		C.pos[I][0] = float(L.X / 100.0);
		C.pos[I][1] = float(-L.Y / 100.0);
		C.z[I] = float((L.Z - (Shown[I] ? ShownHalf[I] : ShownHalf[0])) / 100.0);
		// The prototype's "dialog cam distance" / "dialog cam height".
		const ei::DbRow* Row = Db ? Db->find("monster_prototypes", EIUnreal::Utf8(Shown[I] ? ShownProto[I] : ShownProto[0])) : nullptr;
		C.camDistance[I] = Row ? ei::Database::number(*Row, "dialog_cam_distance", 0.0f) : 0.0f;
		C.camHeight[I] = Row ? ei::Database::number(*Row, "dialog_cam_height", 1.5f) : 1.5f;
	}
	C.facingA = -FMath::DegreesToRadians(float(A->GetActorRotation().Yaw));
	const int32* Slot = CastSlots.Find(EIUnreal::Wide(Phrase.actor));
	const int32 SpeakerSlot = Slot ? *Slot : ShownSpeakers.Contains(EIUnreal::Wide(Phrase.actor)) ? ei::talk::ShownSpeaker
		: ei::talk::NotShown;
	const ei::talk::Shot S = ei::talk::shot(C, Phrase.camera, Phrase.camArgs, SpeakerSlot, bFirst);
	const auto HideForShot = [this, bGuestShot](const std::string& Hide)
	{
		for (const char Who : Hide)
		{
			// A guest's replicas follow the host's own hidden actors with their poses.
			AEIUnit* U = !bGuestShot && Who >= 'a' && Who <= 'c' ? Actors[Who - 'a'].Get() : nullptr;
			// The shot's own reason (AUD-334cafd): a member already hidden by the script or the fog stays masked if
			// either lets go of it during the shot.
			MaskForShot(U);
		}
	};
	if (S.keep)
	{
		// PAR-74d614e: game.exe keeps the camera (no actor to view, or a speaker not among the shown ones).
		HideForShot(S.hide);
		ShotLog.Add(FString::Printf(TEXT("%d %d %s kept"), Phrase.camera, SpeakerSlot, UTF8_TO_TCHAR(S.hide.c_str())));
		++ShotsKept;
		return;
	}
	// DialogCamera._clear_shot: the first eye that sees the target past the
	// static scenery and the ground (line traces), else the authored one.
	auto ToUE = [](const float* P) { return FVector(P[0] * 100.0f, -P[1] * 100.0f, P[2] * 100.0f); };
	const AEIMapActor* Map = nullptr;
	for (TActorIterator<AEIMapActor> It(World); It && !Map; ++It)
	{
		Map = *It;
	}
	const FCollisionObjectQueryParams Static(ECC_WorldStatic);
	FVector Eye = ToUE(S.eye);
	int32 Tried = 0;
	bool bFound = false;
	const std::vector<std::array<float, 3>> Eyes = ei::talk::eyeCandidates(S.eye, S.target);
	std::vector<int> ClearProbes;
	std::vector<bool> AboveGround;
	for (const std::array<float, 3>& E : Eyes)
	{
		const bool bAbove = !Map || E[2] >= Map->HeightAtEI(E[0], E[1]) + 0.3f;
		int Clear = 0;
		const std::array<std::array<float, 3>, 3> Probes = ei::talk::probeTargets(E.data(), S.target);
		for (const std::array<float, 3>& P : Probes)
		{
			// Short of the target by the remake's 0.4 m ground step: a two-shot
			// looks at the ground between the actors.
			const FVector From = ToUE(E.data()), To = ToUE(P.data());
			const FVector End = To - (To - From).GetSafeNormal() * 40.0f;
			// A scenery panel can face away from the eye and still fill the shot.
			// Trace both directions so its collision winding cannot hide it.
			if (!World->LineTraceTestByObjectType(From, End, Static) && !World->LineTraceTestByObjectType(End, From, Static))
			{
				++Clear;
			}
		}
		++Tried;
		ClearProbes.push_back(Clear);
		AboveGround.push_back(bAbove);
		if (bAbove && Clear == int(Probes.size()))
		{
			Eye = ToUE(E.data());
			bFound = true;
			break;
		}
	}
	if (!bFound)
	{
		// CL-180: no clear eye; never the authored one unchecked (under the ground or inside scenery: a black view).
		const int Best = ei::talk::fallbackEye(ClearProbes, AboveGround);
		if (Best >= 0) Eye = ToUE(Eyes[Best].data());
		else if (Map) Eye.Z = FMath::Max(Eye.Z, double(Map->HeightAtEI(S.eye[0], S.eye[1]) + 0.3f) * 100.0);
		++ShotFallbacks;
		UE_LOG(LogTemp, Display, TEXT("EI talk shot: no clear eye after %d tries; %s"), Tried, Best >= 0 ? TEXT("best candidate") : TEXT("authored eye lifted"));
	}
	ShotTries += Tried - 1;
	const FVector Target = ToUE(S.target);
	if (!ShotCamera)
	{
		FActorSpawnParameters P;
		P.ObjectFlags |= RF_Transient;
		ShotCamera = World->SpawnActor<ACameraActor>(P);
		if (ShotCamera)
		{
			ShotCamera->GetCameraComponent()->bConstrainAspectRatio = false;
		}
	}
	if (!ShotCamera)
	{
		return;
	}
	// The game view's lens: CameraRig.hold_view keeps its field of view.
	AActor* View = PC->GetViewTarget();
	if (View != ShotCamera)
	{
		GameView = View;
		if (const UCameraComponent* Lens = View ? View->FindComponentByClass<UCameraComponent>() : nullptr)
		{
			ShotCamera->GetCameraComponent()->SetAspectRatio(Lens->AspectRatio);
			ShotCamera->GetCameraComponent()->SetFieldOfView(Lens->FieldOfView);
		}
	}
	{
		// CL-485: every new shot drops the renderer's history (-EIBriefNoCut: the old carried-over history).
		static const bool bNoCut = FParse::Param(FCommandLine::Get(), TEXT("EIBriefNoCut"));
		const float LE[3] = {float(LastEye.X / 100.0), float(-LastEye.Y / 100.0), float(LastEye.Z / 100.0)};
		const float LT[3] = {float(LastTarget.X / 100.0), float(-LastTarget.Y / 100.0), float(LastTarget.Z / 100.0)};
		const float NE[3] = {float(Eye.X / 100.0), float(-Eye.Y / 100.0), float(Eye.Z / 100.0)};
		const float NT[3] = {float(Target.X / 100.0), float(-Target.Y / 100.0), float(Target.Z / 100.0)};
		if (!bNoCut && PC->PlayerCameraManager && ei::talk::shotIsCut(LE, LT, NE, NT, View != ShotCamera))
		{
			PC->PlayerCameraManager->SetGameCameraCutThisFrame();
			++ShotCuts;
			ArmShotHold();
			ArmCutLuma();
		}
	}
	ShotCamera->SetActorLocationAndRotation(Eye, (Target - Eye).Rotation());
	if (View != ShotCamera)
	{
		PC->SetViewTarget(ShotCamera);
	}
	HideForShot(S.hide);
	FHitResult Hit;
	const bool bHit = World->LineTraceSingleByObjectType(Hit, ToUE(S.eye), ToUE(S.target), Static);
	ShotLog.Add(FString::Printf(TEXT("%d %d %s %d %s"), Phrase.camera, SpeakerSlot, UTF8_TO_TCHAR(S.hide.c_str()), Tried,
		bHit ? *FString::Printf(TEXT("%s/%s@%.0f"), *GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()), Hit.Distance) : TEXT("-")));
	LastEye = Eye;
	LastTarget = Target;
	++Shots;
}

void UEIBriefingSubsystem::MaskForShot(AEIUnit* U)
{
	if (!U || U->bShotHidden) return;
	ActorsHidden += U->IsHidden() ? 0 : 1;
	U->SetShotHidden(true);
	Hidden.Add(U);
}

void UEIBriefingSubsystem::ShowUnits()
{
	for (const TWeakObjectPtr<AEIUnit>& U : Hidden)
	{
		if (U.IsValid())
		{
			U->SetShotHidden(false);  // the script's and the fog's reasons decide again
		}
	}
	Hidden.Reset();
}

void UEIBriefingSubsystem::EndView()
{
	ShowUnits();
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (PC && ShotCamera && PC->GetViewTarget() == ShotCamera)
	{
		PC->SetViewTarget(GameView.IsValid() ? GameView.Get() : PC->GetPawn());
		// CL-485: back in the game's view, the dialogue's history goes too.
		if (PC->PlayerCameraManager && !FParse::Param(FCommandLine::Get(), TEXT("EIBriefNoCut")))
		{
			PC->PlayerCameraManager->SetGameCameraCutThisFrame();
			ArmShotHold();
		}
		ArmCutLuma();
	}
	GameView.Reset();
}

void UEIBriefingSubsystem::OnShown(bool bOn)
{
	// DialogPanel._hide_hud: the rest of the interface is hidden while the box is up.
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr)
	{
		Hud->SetConversationShown(bOn);
	}
	if (!bOn)
	{
		EndView();
	}
}

AActor* UEIBriefingSubsystem::PhraseSpeaker(const ei::talk::Phrase& Phrase) const
{
	return Names.FindRef(EIUnreal::Wide(Phrase.actor)).Get();
}

namespace
{
UEIFigureComponent* DialogueFigure(AActor* Body)
{
	if (AEIUnit* Unit = Cast<AEIUnit>(Body)) return Unit->Figure;
	if (AEICoopReplica* Replica = Cast<AEICoopReplica>(Body)) return Replica->Figure;
	return nullptr;
}
}

void UEIBriefingSubsystem::PoseActors(const ei::talk::Phrase& Phrase, bool bListening)
{
	const AActor* Speaker = bListening ? nullptr : PhraseSpeaker(Phrase);
	TArray<AActor*> Bodies;
	for (const auto& Named : Names) Bodies.AddUnique(Named.Value.Get());
	for (const auto& Body : CastBodies) Bodies.AddUnique(Body.Get());
	for (AActor* Body : Bodies)
	{
		UEIFigureComponent* Figure = DialogueFigure(Body);
		if (!Figure) continue;
		AEIUnit* Unit = ::Cast<AEIUnit>(Body);
		const auto* Replica = ::Cast<AEICoopReplica>(Body);
		if ((Unit && !Unit->IsAlive()) || (Replica && Replica->Dead)) continue;
		const bool bSpeaks = Body == Speaker;
		// Authority chooses body clips. Replicas play the clip in their motion stream.
		const bool bPosed = Unit && Unit->BeginDialogue(bSpeaks, bSpeaks ? Phrase.anim : 0);
		Figure->SetSpeaking(bSpeaks && !Phrase.nolips);
		if (bPosed || Figure->IsSpeaking()) Animated.AddUnique(Body);
	}
}

void UEIBriefingSubsystem::EndActorSpeech()
{
	for (const auto& Body : Animated)
		if (UEIFigureComponent* Figure = DialogueFigure(Body.Get())) Figure->SetSpeaking(false);
}

void UEIBriefingSubsystem::EndActorPoses()
{
	EndActorSpeech();
	for (const auto& Body : Animated)
		if (AEIUnit* Unit = ::Cast<AEIUnit>(Body.Get())) Unit->EndDialogue();
	Animated.Reset();
}

FString UEIBriefingSubsystem::SpeakingActor() const
{
	for (const auto& Body : Animated)
	{
		const UEIFigureComponent* Figure = DialogueFigure(Body.Get());
		if (!Figure || !Figure->IsSpeaking()) continue;
		if (const auto* Unit = ::Cast<AEIUnit>(Body.Get())) return Unit->Prototype;
		if (const auto* Replica = ::Cast<AEICoopReplica>(Body.Get()); Replica && Replica->ReadView())
			return UTF8_TO_TCHAR(Replica->ReadView()->appearance.prototype.c_str());
	}
	return FString();
}
