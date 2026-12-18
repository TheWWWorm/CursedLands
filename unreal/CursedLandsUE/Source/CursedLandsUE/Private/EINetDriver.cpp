// What a test script can ask of the two modes. Nothing here changes game rules:
// lines call the same conversation, command and screen paths a player reaches,
// except "lmp_finish", which stands in for playing a quest's objectives out.
#include "EINetDriver.h"
#include "EIModDriver.h"
#include "Widgets/SViewport.h"
#include "EIArenaGameMode.h"
#include "EIArenaOnline.h"
#include "EIArenaState.h"
#include "EIFormats_arena_content.h"
#include "EIFormats_arena_terrain.h"
#include "EIGroundMarks.h"
#include "EIShaderWarmup.h"
#include "Misc/CoreDelegates.h"
#include "PipelineStateCache.h"
#include "EISeveredLimb.h"
#include "EIAudioSubsystem.h"
#include "EIMusicSubsystem.h"
#include "EIArenaSave.h"
#include "EIArenaScreen.h"
#include "EIArenaText.h"
#include "EIFigureComponent.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EIZoneObjectives.h"
#include "EICampScreen.h"
#include "EICampaignSubsystem.h"
#include "EICoopFrontend.h"
#include "EICoopGuest.h"
#include "EICoopReplica.h"
#include "EICoopSessionCharacter.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EIDialogBox.h"
#include "EIDeathNotice.h"
#include "EIDaylightSubsystem.h"
#include "EIGameplaySettings.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "EILmpWorlds.h"
#include "EILmpHits.h"
#include "EIMenuGameMode.h"
#include "EIMapActor.h"
#include "EIGridNav.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIPlayerSwap.h"
#include "EISaveGame.h"
#include "EIMissile.h"
#include "EISpells.h"
#include "EISaveScreens.h"
#include "EIScriptSubsystem.h"
#include "EISideQuests.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Dom/JsonObject.h"
#include "Containers/Ticker.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/HittestGrid.h"
#include "Kismet/GameplayStatics.h"
#include "Layout/WidgetPath.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Layout/Children.h"
#include "Widgets/SWindow.h"

namespace
{
AEIArenaGameMode* DriverArena(UEICoopFrontend* Fe) {return AEIArenaGameMode::Get(Fe->GetGameInstance()->GetWorld());}

AEIUnit* WatchedFighter(AEIArenaGameMode* Arena, const TCHAR* Prototype)
{
	if (!Arena || !Arena->State()) return nullptr;
	const auto& State = *Arena->State();
	const auto Board = State.Boards.find(State.Watched);
	if (Board == State.Boards.end() || !Board->second) return nullptr;
	for (const auto& Actor : Board->second->Actors)
		if (auto* Unit = Actor->Unit.Get(); Unit && Unit->Prototype.Equals(Prototype, ESearchCase::IgnoreCase))
			return Unit;
	return nullptr;
}

// chess_press_unit / chess_press_cell: a real left click through the player controller on the own board (CL-215: the
// host could not move its fighters; the pair only bought and arranged through actions, never through the mouse).
// The press goes down the window's hit-test path at that point, the way Slate routes a real mouse button, so a
// widget lying over the board takes it as it would take the player's click (chess_press_top names the topmost).
int32 ChessPressedUid = 0;
bool PressChessPixel(UWorld* World, const FVector2D& Pixel, FJsonObject& Report)
{
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	UGameViewportClient* Client = World ? World->GetGameViewport() : nullptr;
	const TSharedPtr<SViewport> Viewport = Client ? Client->GetGameViewportWidget() : nullptr;
	FVector2D Size;
	if (!PC || !Viewport || !FSlateApplication::IsInitialized()) return false;
	Client->GetViewportSize(Size);
	const FGeometry& Geometry = Viewport->GetCachedGeometry();
	if (Size.X <= 0 || Size.Y <= 0 || Geometry.GetLocalSize().IsNearlyZero()) return false;
	const FVector2D Point = Geometry.LocalToAbsolute(Pixel * (Geometry.GetLocalSize() / Size));
	auto& App = FSlateApplication::Get();
	FWidgetPath OwnerPath;
	if (!App.GeneratePathToWidgetUnchecked(Viewport.ToSharedRef(), OwnerPath)) return false;
	auto Bubble = OwnerPath.GetWindow()->GetHittestGrid().GetBubblePath(Point, 0, false);
	FString Top;
	for (int32 I = Bubble.Num() - 1; I >= 0 && I >= Bubble.Num() - 4; --I)
		Top += (Top.IsEmpty() ? TEXT("") : TEXT("<")) + Bubble[I].Widget->GetTypeAsString();
	Report.SetStringField(TEXT("chess_press_top"), Top);
	FWidgetPath Path(MakeArrayView(Bubble));
	const bool bReaches = Path.ContainsWidget(Viewport.Get());
	Report.SetBoolField(TEXT("chess_press_reaches_board"), bReaches);
	// Slate's platform entry points, as the OS mouse messages arrive: Slate builds the pointer event (its user and
	// input device) and finds the widget itself.
	App.SetCursorPos(Point);
	App.OnMouseMove();
	App.OnMouseDown(nullptr, EMouseButtons::Left, Point);
	App.OnMouseUp(EMouseButtons::Left, Point);
	float MouseX = -1, MouseY = -1;
	PC->GetMousePosition(MouseX, MouseY);
	Report.SetStringField(TEXT("chess_press_pixels"), FString::Printf(TEXT("aim %.0f,%.0f read %.0f,%.0f abs %.0f,%.0f"), Pixel.X, Pixel.Y, MouseX, MouseY, Point.X, Point.Y));
	if (auto* Arena = Cast<AEIArenaGameMode>(World->GetAuthGameMode()); Arena && Arena->State())
	{
		Report.SetNumberField(TEXT("chess_press_selected"), Arena->State()->Selected);
		// CL-215: what refused the world click there, if anything.
		App.SetCursorPos(Point);
		if (Arena->State()->Screen) Report.SetStringField(TEXT("chess_press_blocker"), Arena->State()->Screen->WorldInputBlocker());
	}
	return bReaches;
}
bool PressChessWorld(UWorld* World, const FVector& Where, FJsonObject& Report)
{
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	FVector2D Pixel;
	return PC && PC->ProjectWorldLocationToScreen(Where, Pixel, true) && PressChessPixel(World, Pixel, Report);
}
bool TargetChessUnit(AEIArenaGameMode* Arena, bool bDeployed, FJsonObject& Report, bool bWatched,
	FVector2D* HoverPixel = nullptr)
{
	if (!Arena || !Arena->State() || !Arena->Run()) return false;
	const int32 Player = bWatched ? Arena->State()->Watched : 0;
	const auto B = Arena->State()->Boards.find(Player);
	APlayerController* PC = Arena->GetWorld()->GetFirstPlayerController();
	if (B == Arena->State()->Boards.end() || !B->second || !PC) return false;
	const auto& Company = bWatched ? static_cast<ei::arena::Tournament*>(Arena->Run())->company(Player) : *Arena->Run();
	for (const ei::arena::Entry& E : Company.army)
	{
		if (E.deployed != bDeployed) continue;
		for (const auto& A : B->second->Actors)
		{
			AEIUnit* U = A && A->Placement.Core.team == 0 && A->Placement.Core.uid == E.uid ? A->Unit.Get() : nullptr;
			if (!U || !U->Figure) continue;
			// CL-215: a player clicks the fighter where the pick gives it. Zoomed out, a fighter's body is about 24 x 20 px
			// and the health marker strip of one standing in front (58 x 44 px, before any body, as ArenaField._pick)
			// can cover all of its middle, where a click selects the front one.
			FBox2D Body(ForceInit);
			FVector2D Spot;
			bool bFound = false;
			if (AEIArenaGameMode::FigureScreenRect(PC, U->Figure, Body, nullptr, nullptr))
			{
				const FVector2D Middle = Body.GetCenter();
				for (int32 Ring = 0; Ring <= 40 && !bFound; Ring += 2)
					for (int32 Dy = -Ring; Dy <= Ring && !bFound; Dy += 2)
						for (int32 Dx = -Ring; Dx <= Ring && !bFound; Dx += 2)
						{
							if (FMath::Max(FMath::Abs(Dx), FMath::Abs(Dy)) != Ring) continue;
							const FVector2D Try = Middle + FVector2D(Dx, Dy);
							if (Body.IsInside(Try) && Arena->PickArenaUnit(float(Try.X), float(Try.Y)) == U) { Spot = Try; bFound = true; }
						}
			}
			Report.SetBoolField(TEXT("chess_press_clear_spot"), bFound);
			if (HoverPixel)
			{
				if (!bFound) continue;
				*HoverPixel = Spot;
				return true;
			}
			if (!bFound && !PC->ProjectWorldLocationToScreen(U->GetActorLocation(), Spot, true)) continue;
			if (!PressChessPixel(Arena->GetWorld(), Spot, Report)) continue;
			ChessPressedUid = E.uid;
			Report.SetNumberField(TEXT("chess_pressed_uid"), E.uid);
			return true;
		}
	}
	return false;
}
// chess_hitch_begin / _mark / _report: every frame of 50 ms or more from the start of an online game, with what was
// going on in it, so a stutter can be traced to the work that caused it.
struct FDriverHitches
{
	struct FFrame {double At=0;float Ms=0;FString What;};
	TWeakObjectPtr<UEICoopFrontend> Fe;
	FDelegateHandle Handle;
	double Begun=0,Last=0;
	int32 Frames=0;
	double Total=0;
	TArray<FFrame> Slow;
	TArray<TPair<double,FString>> Marks;
	void Begin(UEICoopFrontend* In)
	{
		Fe=In;Slow.Reset();Marks.Reset();Frames=0;Total=0;Begun=Last=FPlatformTime::Seconds();
		if (!Handle.IsValid()) Handle=FCoreDelegates::OnEndFrame.AddLambda([this]{Frame();});
	}
	void Frame()
	{
		const double Now=FPlatformTime::Seconds();
		const float Ms=float((Now-Last)*1000.0);
		Last=Now;++Frames;Total+=Ms;
		if (Ms<50.f || Slow.Num()>=4000) return;
		FString What;
		UWorld* World=Fe.IsValid() ? Fe->GetGameInstance()->GetWorld() : nullptr;
		What+=World ? World->GetMapName() : TEXT("-");
		if (AEIArenaGameMode* Arena=World ? AEIArenaGameMode::Get(World) : nullptr)
		{
			What+=FString::Printf(TEXT(" boards=%d"),int32(Arena->State() ? Arena->State()->Boards.size() : 0));
			if (Arena->Run()) What+=TEXT(" stage=")+FString(UTF8_TO_TCHAR(Arena->Run()->stage.c_str()));
			if (Arena->State()) What+=FString::Printf(TEXT(" frames=%d"),Arena->State()->OnlineBoardsApplied);
		}
		What+=FString::Printf(TEXT(" async=%d precache=%d warmup=%d"),GetNumAsyncPackages(),int32(PipelineStateCache::NumActivePrecacheRequests()),EIShaderWarmup::Active()?1:0);
		Slow.Add({Now-Begun,Ms,What});
	}
};
FDriverHitches GHitches;
// CL-347: how an Autochess seat's shown countdown runs, frame by frame, against real time.
struct FDriverCountdown
{
	TWeakObjectPtr<UEICoopFrontend> Fe;
	FDelegateHandle Handle;
	std::string Stage;
	double Begun = 0, First = 0, Last = 0, MovedAt = 0, Longest = 0, Until = 0;
	int32 Frames = 0;
	bool Read(double& Left) const
	{
		UWorld* World = Fe.IsValid() ? Fe->GetGameInstance()->GetWorld() : nullptr;
		AEIArenaGameMode* Arena = World ? AEIArenaGameMode::Get(World) : nullptr;
		if (!Arena || !Arena->Run() || !Arena->State() || Arena->Run()->stage != Stage) return false;
		Left = Stage == "prepare" ? Arena->Run()->preparationLeft : double(Arena->State()->ResultLeft);
		return true;
	}
	bool Begin(UEICoopFrontend* In, const FString& InStage)
	{
		End();
		Fe = In;
		Stage = TCHAR_TO_UTF8(*InStage);
		if (!Read(First)) return false;
		Begun = MovedAt = Until = FPlatformTime::Seconds();
		Last = First;
		Longest = 0;
		Frames = 0;
		Handle = FCoreDelegates::OnEndFrame.AddLambda([this]
		{
			double Left = 0;
			if (!Read(Left)) return;
			const double Now = FPlatformTime::Seconds();
			++Frames;
			Until = Now;
			Longest = FMath::Max(Longest, Now - MovedAt);  // the time it has stood still
			if (Left != Last) { Last = Left; MovedAt = Now; }
		});
		return true;
	}
	void End()
	{
		if (Handle.IsValid()) FCoreDelegates::OnEndFrame.Remove(Handle);
		Handle.Reset();
	}
};
FDriverCountdown GCountdown;
AEIPlayGameMode* DriverPlay(UEICoopFrontend* Fe)
{
	UWorld* World = Fe->GetGameInstance()->GetWorld();
	return World ? Cast<AEIPlayGameMode>(World->GetAuthGameMode()) : nullptr;
}
}

namespace
{
// One of the giver's own topics, not another conversation that ends the same way.
TSharedPtr<SWidget> ChessButton(UEICoopFrontend* Fe, const FString& Key)
{
	auto* Arena = DriverArena(Fe);
	if (!Arena || !Arena->State() || !Arena->State()->Screen) return nullptr;
	auto Button = Arena->State()->Screen->TestButton(Key);
	return Button && Button->IsEnabled() && !Button->GetCachedGeometry().GetLocalSize().IsNearlyZero() ? Button : nullptr;
}

// CL-675: `Why`, when given, names the step a click failed at, so a missed driver click tells a stale hit-test
// grid (the button rebuilt since the last paint) from a widget really lying over the button.
bool ClickDriverWidget(const TSharedRef<SWidget>& Widget, const FVector2D& Point, bool bRequireRelease, FString* Why = nullptr)
{
	auto& App = FSlateApplication::Get();
	FWidgetPath OwnerPath;
	if (!App.GeneratePathToWidgetUnchecked(Widget, OwnerPath))
	{
		if (Why) *Why = TEXT("the widget is in no window");
		return false;
	}
	// RenderOffscreen uses the painted hit-test grid, as the native arena smoke does.
	auto Bubble = OwnerPath.GetWindow()->GetHittestGrid().GetBubblePath(Point, 0, false);
	FWidgetPath Path(MakeArrayView(Bubble));
	if (!Path.ContainsWidget(&Widget.Get()))
	{
		if (Why)
			*Why = FString::Printf(TEXT("the painted hit-test grid at (%.0f, %.0f) gives %s, not the button (frame %llu)"), Point.X, Point.Y,
				Bubble.Num() ? *Bubble.Last().Widget->GetTypeAsString() : TEXT("nothing"), (unsigned long long)GFrameCounter);
		return false;
	}
	TSet<FKey> Buttons;
	FPointerEvent Move(0, Point, Point, Buttons, EKeys::Invalid, 0, FModifierKeysState());
	App.RoutePointerMoveEvent(Path, Move, true);
	Buttons.Add(EKeys::LeftMouseButton);
	FPointerEvent Down(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState());
	const bool bPressed = App.RoutePointerDownEvent(Path, Down).IsEventHandled();
	Buttons.Reset();
	FPointerEvent Up(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState());
	const bool bReleased = App.RoutePointerUpEvent(Path, Up).IsEventHandled();
	if (Why && !bPressed) *Why = TEXT("the press was not handled");
	else if (Why && bRequireRelease && !bReleased) *Why = TEXT("the release was not handled");
	return bPressed && (!bRequireRelease || bReleased);
}

bool ClickChessButton(UEICoopFrontend* Fe, const FString& Key, FString* Why = nullptr)
{
	auto Button = ChessButton(Fe, Key);
	if (!Button)
	{
		if (Why) *Why = TEXT("no enabled, laid-out button");
		return false;
	}
	const auto& Geometry = Button->GetCachedGeometry();
	return ClickDriverWidget(Button.ToSharedRef(), Geometry.LocalToAbsolute(Geometry.GetLocalSize() * .5), true, Why);
}

bool CaptureChessSlot(const FString& Stage)
{
	if (Stage != TEXT("before") && Stage != TEXT("after")) return false;
	FString ReportPath;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EICoopMenuReport="), ReportPath)) return false;
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *EIArenaSave::Path(1)) || Bytes.IsEmpty()) return false;
	const FString Name = TEXT("arena-slot-") + Stage + TEXT(".json");
	return FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(FPaths::GetPath(ReportPath), Name));
}

// A real campaign swap with two independently stored bags.
const FString QuestSwapItem(TEXT("ogrekey1"));
const FString QuestSwapOrdinary(TEXT("hadagan low shirt.wool"));
constexpr int32 QuestSwapScriptId = 61;

int64 QuestSwapPeer(const UObject* Context)
{
	const int64 Me = EIPlayerSwap::Me(Context);
	for (const auto& Player : EIPlayerSwap::Players(Context))
		if (Player.Owner != Me) return Player.Owner;
	return INDEX_NONE;
}

SEICampScreen* QuestSwapScreen(UWorld* World)
{
	auto* Camp = UEICampSubsystem::Get(World);
	return Camp && Camp->IsOpen() && Camp->Screen && Camp->Screen->IsSwap() ? Camp->Screen.Get() : nullptr;
}

bool QuestSwapHolds(UWorld* World, const FString& Stage)
{
	if (!World) return false;
	if (Stage == TEXT("available"))
	{
		const int64 Peer = QuestSwapPeer(World);
		return Peer != INDEX_NONE && EIPlayerSwap::CanSwapWith(World, Peer);
	}
	if (Stage == TEXT("invited"))
	{
		const auto* Offers = EIPlayerSwap::Offers(World);
		const auto* PeerOffer = Offers ? ei::swap::find(*Offers, QuestSwapPeer(World)) : nullptr;
		return PeerOffer && PeerOffer->to == EIPlayerSwap::Me(World);
	}
	if (Stage == TEXT("settled"))
	{
		const auto* Offers = EIPlayerSwap::Offers(World);
		return Offers && Offers->empty() && !QuestSwapScreen(World);
	}
	if (Stage == TEXT("reloaded"))
	{
		const auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		const auto* Session = UEICoopSessionSubsystem::Get(World);
		return Mode && Mode->IsLoadedFromSave() && Session && !Session->GuestHeroes().IsEmpty();
	}
	if (auto* Screen = QuestSwapScreen(World))
	{
		if (Stage == TEXT("open")) return Screen->SwapMine() && Screen->SwapPartner();
		const auto* Offer = EIPlayerSwap::Hosting(World) ? Screen->SwapMine() : Screen->SwapPartner();
		return Stage == TEXT("ordinary") && Offer && Offer->items.size() == 1
			&& Offer->items.front() == TCHAR_TO_UTF8(*QuestSwapOrdinary);
	}
	return false;
}

bool SeedQuestSwap(UWorld* World)
{
	auto* Session = UEICoopSessionSubsystem::Get(World);
	auto* GS = World->GetGameState<AEIPlayGameState>();
	auto* Data = UEIGameDataSubsystem::Get(World);
	const auto* Other = Session ? Session->LiveBag(QuestSwapPeer(World)) : nullptr;
	if (!GS || !Other || !Data || !Data->IsOpen() || !Data->Game().db) return false;
	const auto& Db = *Data->Game().db;
	const std::string Item = ei::play::questItemByScriptId(Db, QuestSwapScriptId);
	if (Item != TCHAR_TO_UTF8(*QuestSwapItem) || ei::play::itemKind(Db, Item) != "quest"
		|| ei::play::itemKind(Db, TCHAR_TO_UTF8(*QuestSwapOrdinary)) != "armor"
		|| GS->Bag.FindRef(QuestSwapItem) != 0 || Other->FindRef(QuestSwapItem) != 0) return false;
	GS->Bag.Add(QuestSwapItem, 1);
	++GS->Bag.FindOrAdd(QuestSwapOrdinary);
	return true;
}

bool RecordQuestSwap(UWorld* World, const FString& Stage, FJsonObject& Report)
{
	auto* Session = UEICoopSessionSubsystem::Get(World);
	auto* GS = World->GetGameState<AEIPlayGameState>();
	const int64 Peer = QuestSwapPeer(World);
	const auto* Other = Session ? Session->LiveBag(Peer) : nullptr;
	if (!GS || !Other) return false;
	auto Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("quest_item"), QuestSwapItem);
	Row->SetNumberField(TEXT("script_id"), QuestSwapScriptId);
	Row->SetNumberField(TEXT("guest_owner"), double(Peer));
	Row->SetBoolField(TEXT("separate"), EIPlayerSwap::SeparateBags(World, 0, Peer));
	Row->SetNumberField(TEXT("campaign_quest"), GS->Bag.FindRef(QuestSwapItem));
	Row->SetNumberField(TEXT("guest_quest"), Other->FindRef(QuestSwapItem));
	Row->SetNumberField(TEXT("campaign_ordinary"), GS->Bag.FindRef(QuestSwapOrdinary));
	Row->SetNumberField(TEXT("guest_ordinary"), Other->FindRef(QuestSwapOrdinary));
	Row->SetNumberField(TEXT("commits"), Session->SwapCommits);
	double HaveItem = 0.0;
	FString Error;
	auto* Script = UEIScriptSubsystem::Get(World);
	const FString Expression = FString::Printf(TEXT("HaveItem(0,%d)"), QuestSwapScriptId);
	Row->SetBoolField(TEXT("predicate_ok"), Script && Script->RecordedEval(Expression, true, HaveItem, Error));
	Row->SetNumberField(TEXT("have_item"), HaveItem);
	if (!Error.IsEmpty()) Row->SetStringField(TEXT("predicate_error"), Error);

	const auto* Offers = Session->HostSwapOffers();
	const auto* Offer = Offers ? ei::swap::find(*Offers, 0) : nullptr;
	Row->SetBoolField(TEXT("paired"), Offer && Offer->paired);
	Row->SetNumberField(TEXT("offer_items"), Offer ? int32(Offer->items.size()) : -1);
	if (auto* Screen = QuestSwapScreen(World))
	{
		const auto List = Screen->BagList();
		Row->SetBoolField(TEXT("list_quest"), List.Contains(QuestSwapItem));
		Row->SetBoolField(TEXT("list_ordinary"), List.Contains(QuestSwapOrdinary));
		Row->SetBoolField(TEXT("local_quest"), Screen->SellPile.Contains(QuestSwapItem));
		Row->SetNumberField(TEXT("pile_refusals"), Screen->PileRefusals);
		Row->SetNumberField(TEXT("offer_sends"), Screen->SwapSends);
	}
	Report.SetObjectField(TEXT("quest_swap_") + Stage, Row);
	return true;
}

bool RecordSavedQuestSwap(FJsonObject& Report)
{
	const auto* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(EISaves::StorageSlot(UEISaveGame::QuickSlot), 0));
	if (!Save || Save->CoopGuests.Num() != 1) return false;
	const auto& Guest = Save->CoopGuests[0];
	auto Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("zone"), Save->Zone);
	Row->SetStringField(TEXT("guest"), Guest.Key);
	Row->SetNumberField(TEXT("campaign_quest"), Save->Bag.FindRef(QuestSwapItem));
	Row->SetNumberField(TEXT("guest_quest"), Guest.Bag.FindRef(QuestSwapItem));
	Row->SetNumberField(TEXT("campaign_ordinary"), Save->Bag.FindRef(QuestSwapOrdinary));
	Row->SetNumberField(TEXT("guest_ordinary"), Guest.Bag.FindRef(QuestSwapOrdinary));
	Report.SetObjectField(TEXT("quest_swap_saved"), Row);
	return true;
}

bool QuestSwapCommand(UWorld* World, const FString& Step, FJsonObject& Report)
{
	if (!World) return false;
	if (Step == TEXT("observe"))
	{
		auto Row = MakeShared<FJsonObject>();
		const int64 Me = EIPlayerSwap::Me(World);
		const int64 Peer = QuestSwapPeer(World);
		const auto* Offers = EIPlayerSwap::Offers(World);
		const auto* Camp = UEICampSubsystem::Get(World);
		Row->SetNumberField(TEXT("me"), double(Me));
		Row->SetNumberField(TEXT("peer"), double(Peer));
		Row->SetBoolField(TEXT("can_swap"), EIPlayerSwap::CanSwapWith(World, Peer));
		Row->SetNumberField(TEXT("offer_count"), Offers ? int32(Offers->size()) : -1);
		Row->SetBoolField(TEXT("own_offer"), Offers && ei::swap::find(*Offers, Me));
		Row->SetBoolField(TEXT("paired"), Offers && ei::swap::partner(*Offers, Me) == Peer);
		Row->SetBoolField(TEXT("camp_open"), Camp && Camp->IsOpen());
		Row->SetBoolField(TEXT("camp_swap"), QuestSwapScreen(World) != nullptr);
		if (auto* Session = UEICoopSessionSubsystem::Get(World)) Session->GuestFields(*Row);
		Report.SetObjectField(TEXT("quest_swap_observed"), Row);
		return true;
	}
	if (Step == TEXT("seed")) return EIPlayerSwap::Hosting(World) && SeedQuestSwap(World);
	if (Step == TEXT("request"))
	{
		const int64 Peer = QuestSwapPeer(World);
		if (Peer == INDEX_NONE || !EIPlayerSwap::CanSwapWith(World, Peer)) return false;
		EIPlayerSwap::Send(World, 0, Peer);
		return true;
	}
	if (Step == TEXT("agree"))
	{
		auto* Screen = QuestSwapScreen(World);
		const auto* Partner = Screen ? Screen->SwapPartner() : nullptr;
		if (!Partner) return false;
		EIPlayerSwap::Send(World, 3, Partner->rev);
		Report.SetBoolField(TEXT("quest_swap_agree"), true);
		return true;
	}
	if (Step == TEXT("guest_offered"))
	{
		const bool bOffered = !EIPlayerSwap::Hosting(World) && QuestSwapHolds(World, TEXT("ordinary"));
		Report.SetBoolField(TEXT("quest_swap_guest_offered"), bOffered);
		return bOffered;
	}
	if (Step == TEXT("guest_settled"))
	{
		const bool bSettled = !EIPlayerSwap::Hosting(World) && QuestSwapHolds(World, TEXT("settled"));
		Report.SetBoolField(TEXT("quest_swap_guest_settled"), bSettled);
		return bSettled;
	}
	if (!EIPlayerSwap::Hosting(World)) return false;
	if (Step == TEXT("saved")) return RecordSavedQuestSwap(Report);
	if (Step == TEXT("canceled") || Step == TEXT("committed") || Step == TEXT("reloaded"))
		return RecordQuestSwap(World, Step, Report);

	auto* Screen = QuestSwapScreen(World);
	if (!Screen || !Screen->SwapMine() || !Screen->SwapPartner()) return false;
	if (Step == TEXT("attempt"))
	{
		if (!RecordQuestSwap(World, TEXT("before"), Report)) return false;
		Screen->Move(QuestSwapItem, TEXT("bag"), false);
		if (!RecordQuestSwap(World, TEXT("ui"), Report)) return false;
		// Clear the local pile when running the historical UI control.
		if (Screen->SellPile.Contains(QuestSwapItem))
			Screen->Move(QuestSwapItem, TEXT("sell"), false);
		EIPlayerSwap::Send(World, 2, 0, {QuestSwapItem});
		if (!RecordQuestSwap(World, TEXT("authority"), Report)) return false;
		// Withdraw the pair, returning any escrowed item in the red control.
		EIPlayerSwap::Send(World, 1);
		return true;
	}
	if (Step == TEXT("ordinary"))
	{
		Screen->Move(QuestSwapOrdinary, TEXT("bag"), false);
		return QuestSwapHolds(World, TEXT("ordinary")) && RecordQuestSwap(World, TEXT("escrow"), Report);
	}
	return false;
}

const FString ExportQuestOgre(TEXT("ogrekey1"));
const FString ExportQuestGear(TEXT("cavegear00"));
const FString ExportQuestVariable(TEXT("q.gz1g.audit_export_step"));
FString ExportQuestFirstSlot, ExportQuestFinalSlot;

const UEISaveGame* ReadQuestExport(const FString& Slot)
{
	return Slot.IsEmpty() ? nullptr : Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(EISaves::StorageSlot(Slot), 0));
}

const TArray<uint8>* ExportQuestZone(const UEISaveGame& Save)
{
	const auto* Zone = Save.Zones.FindByPredicate([](const FEISavedZone& Row) {return Row.Id == TEXT("gz1g");});
	return Zone ? &Zone->Bytes : nullptr;
}

void ReportExportQuestZone(FJsonObject& Row, const TArray<uint8>* Zone)
{
	Row.SetNumberField(TEXT("zone_bytes"), Zone ? Zone->Num() : 0);
	Row.SetNumberField(TEXT("zone_crc"), Zone && !Zone->IsEmpty() ? double(FCrc::MemCrc32(Zone->GetData(), Zone->Num())) : 0);
}

bool ExportQuestHolds(UEICoopFrontend* Fe, const FString& Stage)
{
	if (Stage == TEXT("solo"))
	{
		const auto* Mode = DriverPlay(Fe);
		return Mode && Mode->GetNetMode() == NM_Standalone && Mode->CurrentZone == TEXT("gz1g")
			&& AEIPlayGameMode::MainHero(Mode) && UEIScriptSubsystem::Get(Mode);
	}
	if (Fe->MergedSlot.IsEmpty()) return false;
	static int32 ReadMergeCount = INDEX_NONE;
	static float Step = -1.0f;
	static bool bHasZone = false;
	if (ReadMergeCount != Fe->MergedCount)
	{
		ReadMergeCount = Fe->MergedCount;
		const auto* Save = ReadQuestExport(Fe->MergedSlot);
		Step = Save ? Save->ScriptVars.FindRef(ExportQuestVariable) : -1.0f;
		const auto* Zone = Save ? ExportQuestZone(*Save) : nullptr;
		bHasZone = Zone && !Zone->IsEmpty();
	}
	// Wait on the package's independent marker, so a wrong item reaches the report.
	if (Stage == TEXT("grant")) return Step == 1.0f;
	if (Stage == TEXT("first")) return Step == 1.0f && bHasZone;
	return Stage == TEXT("final") && Step == 2.0f && Fe->MergedSlot != ExportQuestFirstSlot;
}

bool ReportQuestExport(FJsonObject& Report, const FString& Stage, const FString& Slot)
{
	const auto* Save = ReadQuestExport(Slot);
	if (!Save) return false;
	auto Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("slot"), Slot);
	Row->SetStringField(TEXT("zone"), Save->Zone);
	Row->SetNumberField(TEXT("ogre"), Save->Bag.FindRef(ExportQuestOgre));
	Row->SetNumberField(TEXT("gear"), Save->Bag.FindRef(ExportQuestGear));
	Row->SetNumberField(TEXT("step"), Save->ScriptVars.FindRef(ExportQuestVariable));
	ReportExportQuestZone(*Row, ExportQuestZone(*Save));
	Row->SetNumberField(TEXT("applied"), Save->CoopApplied.Num());
	Report.SetObjectField(TEXT("quest_export_") + Stage, Row);
	return true;
}

bool ReportQuestExportScene(AEIPlayGameMode& Mode, FJsonObject& Report, const FString& Stage, FString& Error)
{
	auto* Script = UEIScriptSubsystem::Get(&Mode);
	const auto* GS = Mode.GetGameState<AEIPlayGameState>();
	if (!Script || !GS) return false;
	const FString Query = FString::Printf(TEXT("GSGetVar(0, \"%s\")"), *ExportQuestVariable);
	double Ogre = -1, Gear = -1, Step = -1;
	if (!Script->RecordedEval(TEXT("HaveItem(0,61)"), true, Ogre, Error)
		|| !Script->RecordedEval(TEXT("HaveItem(0,52)"), true, Gear, Error)
		|| !Script->RecordedEval(Query, true, Step, Error)) return false;
	auto Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("zone"), Mode.CurrentZone);
	Row->SetBoolField(TEXT("standalone"), Mode.GetNetMode() == NM_Standalone);
	Row->SetNumberField(TEXT("ogre"), Ogre);
	Row->SetNumberField(TEXT("gear"), Gear);
	Row->SetNumberField(TEXT("step"), Step);
	Row->SetNumberField(TEXT("ogre_count"), GS->Bag.FindRef(ExportQuestOgre));
	Row->SetNumberField(TEXT("gear_count"), GS->Bag.FindRef(ExportQuestGear));
	const auto* Campaign = UEICampaignSubsystem::Get(&Mode);
	const auto* Zone = Campaign ? Campaign->ZoneBytes(TEXT("gz1g")) : nullptr;
	ReportExportQuestZone(*Row, Zone);
	Report.SetObjectField(TEXT("quest_export_") + Stage, Row);
	return true;
}

bool ExportQuestCommand(UEICoopFrontend* Fe, const FString& Stage, FJsonObject& Report, FString& Error)
{
	if (Stage == TEXT("grant_report")) return ReportQuestExport(Report, TEXT("grant"), Fe->MergedSlot);
	if (Stage == TEXT("remember_first"))
	{
		ExportQuestFirstSlot = Fe->MergedSlot;
		return ReportQuestExport(Report, TEXT("first"), ExportQuestFirstSlot);
	}
	if (Stage == TEXT("remember_final"))
	{
		ExportQuestFinalSlot = Fe->MergedSlot;
		return ReportQuestExport(Report, TEXT("final"), ExportQuestFinalSlot)
			&& ReportQuestExport(Report, TEXT("original"), ExportQuestFirstSlot);
	}
	if (Stage == TEXT("solo_load"))
	{
		UWorld* World = Fe->GetGameInstance()->GetWorld();
		if (!World || World->GetNetMode() != NM_Standalone || !World->GetAuthGameMode<AEIMenuGameMode>()
			|| Fe->IsHosting() || Fe->IsJoining() || ExportQuestFinalSlot.IsEmpty()
			|| !EISaves::Readable(ExportQuestFinalSlot, &Error)) return false;
		const FString Options = FString::Printf(TEXT("game=play?EILoad=%s"), *ExportQuestFinalSlot);
		UGameplayStatics::OpenLevel(World, FName(*World->GetOutermost()->GetName()), true, Options);
		return true;
	}
	auto* Mode = DriverPlay(Fe);
	if (!Mode) return false;
	if (Stage == TEXT("solo_report"))
	{
		if (!ExportQuestHolds(Fe, TEXT("solo"))) return false;
		Report.SetStringField(TEXT("quest_export_solo_slot"), ExportQuestFinalSlot);
		return ReportQuestExportScene(*Mode, Report, TEXT("solo"), Error);
	}
	if ((Stage != TEXT("grant") && Stage != TEXT("consume")) || !Fe->IsHosting()) return false;
	auto* Script = UEIScriptSubsystem::Get(Mode);
	auto* Data = UEIGameDataSubsystem::Get(Mode);
	if (!Script || !Data || !Data->IsOpen() || !Data->Game().db) return false;
	const auto& Db = *Data->Game().db;
	if (ei::play::questItemByScriptId(Db, 61) != TCHAR_TO_UTF8(*ExportQuestOgre)
		|| ei::play::questItemByScriptId(Db, 52) != TCHAR_TO_UTF8(*ExportQuestGear)) return false;
	double Ignored;
	if (Stage == TEXT("grant"))
	{
		if (!ReportQuestExportScene(*Mode, Report, TEXT("before"), Error)
			|| !Script->RecordedEval(TEXT("GiveQuestItem(0, \"ogrekey1\")"), false, Ignored, Error)) return false;
	}
	else
	{
		if (!ReportQuestExportScene(*Mode, Report, TEXT("before_consume"), Error)) return false;
		auto* Session = UEICoopSessionSubsystem::Get(Mode);
		for (const auto& Peer : Fe->Players())
		{
			if (Peer.Owner <= 0) continue;
			const auto* Bag = Session ? Session->LiveBag(Peer.Owner) : nullptr;
			if (Bag) Report.SetNumberField(TEXT("quest_export_inherited_ogre"), Bag->FindRef(ExportQuestOgre));
			break;
		}
		if (!Script->RecordedEval(TEXT("EraseQuestItem(0, 61)"), false, Ignored, Error)
			|| !Script->RecordedEval(TEXT("GiveQuestItem(0, \"cavegear00\")"), false, Ignored, Error)) return false;
	}
	const int32 Step = Stage == TEXT("grant") ? 1 : 2;
	const FString SetStep = FString::Printf(TEXT("GSSetVar(0, \"%s\", %d)"), *ExportQuestVariable, Step);
	return Script->RecordedEval(SetStep, false, Ignored, Error) && ReportQuestExportScene(*Mode, Report, Stage, Error);
}

// The stock Gipat runner remains alive while its authored visibility changes.
constexpr int64 ExportSceneActorId = 699;
constexpr int64 ExportSceneColumnId = 477;

bool ExportSceneColumnRemoved(const AEIPlayGameMode& Mode)
{
	const auto* Map = AEIMapActor::Find(&Mode);
	if (!Map) return false;
	const auto Changes = Map->QuerySceneChanges();
	return std::any_of(Changes.begin(), Changes.end(), [](const auto& Change)
	{
		return Change.nid == ExportSceneColumnId && Change.removed;
	});
}

const AEIUnit* ExportSceneActor(const AEIPlayGameMode& Mode)
{
	for (const AEIUnit* Unit : Mode.Units)
		if (Unit && Unit->ScriptId == ExportSceneActorId && Unit->MobName == TEXT("Human_NPC_Male-699")) return Unit;
	return nullptr;
}

const FEISavedUnit* ExportSceneRecord(const UEISaveGame& Save)
{
	return Save.Units.FindByPredicate([](const FEISavedUnit& Row)
	{
		return Row.bHasScriptIdentity && Row.ScriptIdentity == ExportSceneActorId;
	});
}

bool ExportSceneReady(UEICoopFrontend* Fe)
{
	if (Fe->MergedSlot.IsEmpty()) return false;
	static int32 ReadMergeCount = INDEX_NONE;
	static bool bReady = false;
	if (ReadMergeCount != Fe->MergedCount)
	{
		ReadMergeCount = Fe->MergedCount;
		const auto* Save = ReadQuestExport(Fe->MergedSlot);
		const auto* Zone = Save ? ExportQuestZone(*Save) : nullptr;
		bReady = Save && Save->Zone == TEXT("gz1g") && Zone && !Zone->IsEmpty();
	}
	return bReady;
}

bool ExportSceneCommand(UEICoopFrontend* Fe, const FString& Stage, FJsonObject& Report, FString& Error)
{
	if (Stage == TEXT("remember"))
	{
		ExportQuestFinalSlot = Fe->MergedSlot;
		const auto* Save = ReadQuestExport(ExportQuestFinalSlot);
		const auto* Bytes = Save ? ExportQuestZone(*Save) : nullptr;
		const auto* Archive = Bytes ? Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(*Bytes)) : nullptr;
		const auto* Actor = Archive ? ExportSceneRecord(*Archive) : nullptr;
		if (!Save || !Archive || !Actor || Save->Party.IsEmpty()) return false;
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("slot"), ExportQuestFinalSlot);
		Row->SetStringField(TEXT("zone"), Save->Zone);
		Row->SetStringField(TEXT("archive_zone"), Archive->Zone);
		Row->SetStringField(TEXT("map"), Save->Map);
		Row->SetStringField(TEXT("mob"), Save->Mob);
		Row->SetStringField(TEXT("archive_map"), Archive->Map);
		Row->SetStringField(TEXT("archive_mob"), Archive->Mob);
		Row->SetNumberField(TEXT("actor_id"), double(Actor->ScriptIdentity));
		Row->SetNumberField(TEXT("spawn_index"), Actor->ScriptIdentitySpawnIndex);
		Row->SetBoolField(TEXT("present"), Actor->bPresent);
		Row->SetBoolField(TEXT("hidden"), Actor->bScriptHidden);
		Row->SetBoolField(TEXT("dead"), Actor->bDead);
		Row->SetBoolField(TEXT("scenery_removed"), Archive->bScriptSceneState
			&& Archive->ScriptSceneObjects.ContainsByPredicate([](const FEISavedScriptObject& Object)
			{
				return Object.Nid == ExportSceneColumnId && Object.bRemoved;
			}));
		const auto* Top = ExportSceneRecord(*Save);
		Row->SetBoolField(TEXT("top_level_record"), Top != nullptr);
		Row->SetBoolField(TEXT("top_level_hidden"), Top && Top->bScriptHidden);
		Row->SetNumberField(TEXT("archive_money"), Archive->Money);
		Row->SetNumberField(TEXT("solo_money"), Save->Money);
		Report.SetObjectField(TEXT("export_scene_archive"), Row);
		return true;
	}

	auto* Mode = DriverPlay(Fe);
	const auto* Unit = Mode ? ExportSceneActor(*Mode) : nullptr;
	const auto* GS = Mode ? Mode->GetGameState<AEIPlayGameState>() : nullptr;
	if (!Mode || !Unit || !GS || Mode->CurrentZone != TEXT("gz1g")) return false;
	if (Stage == TEXT("hide"))
	{
		auto* Script = UEIScriptSubsystem::Get(Mode);
		if (!Fe->IsHosting() || !Script || !Unit->IsAlive() || Unit->bScriptHidden || Unit->SpawnIndex < 0) return false;
		Report.SetBoolField(TEXT("export_scene_before_hidden"), Unit->bScriptHidden);
		Report.SetBoolField(TEXT("export_scene_before_scenery_removed"), ExportSceneColumnRemoved(*Mode));
		double Ignored;
		if (!Script->RecordedEval(TEXT("HideObject(GetObject(699), 1)"), false, Ignored, Error)
			|| !Script->RecordedEval(TEXT("RemoveObjectFromServer(GetObject(477))"), false, Ignored, Error))
			return false;
	}
	else if (Stage != TEXT("solo") || !ExportQuestHolds(Fe, TEXT("solo"))) return false;

	auto Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("zone"), Mode->CurrentZone);
	Row->SetStringField(TEXT("slot"), ExportQuestFinalSlot);
	Row->SetNumberField(TEXT("actor_id"), double(Unit->ScriptId));
	Row->SetNumberField(TEXT("spawn_index"), Unit->SpawnIndex);
	Row->SetBoolField(TEXT("alive"), Unit->IsAlive());
	Row->SetBoolField(TEXT("hidden"), Unit->bScriptHidden);
	Row->SetBoolField(TEXT("scenery_removed"), ExportSceneColumnRemoved(*Mode));
	Row->SetBoolField(TEXT("standalone"), Mode->GetNetMode() == NM_Standalone);
	Row->SetNumberField(TEXT("money"), GS->Money);
	Report.SetObjectField(TEXT("export_scene_") + Stage, Row);
	return true;
}

constexpr double ReconnectMinDistance = 500.0;
TWeakObjectPtr<AEIUnit> ReconnectOriginalBody;
FString ReconnectBodyName;

TSharedPtr<FJsonObject> ReadHostDriverRow(const FString& Name)
{
	FString ReportPath;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EICoopMenuReport="), ReportPath)) return nullptr;
	const FString HostPath = FPaths::Combine(FPaths::GetPath(ReportPath), TEXT(".."), TEXT("host"), TEXT("report.json"));
	FString Text;
	TSharedPtr<FJsonObject> Report;
	const TSharedPtr<FJsonObject>* Row = nullptr;
	if (!FFileHelper::LoadFileToString(Text, *HostPath)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report) || !Report
		|| !Report->TryGetObjectField(Name, Row) || !Row->IsValid())
	{
		return nullptr;
	}
	return *Row;
}

bool ReconnectDetachedReported()
{
	const auto Row = ReadHostDriverRow(TEXT("reconnect_detached"));
	double Peers = -1;
	return Row && Row->TryGetNumberField(TEXT("peers"), Peers) && Peers == 0;
}

bool ReconnectHolds(UEICoopFrontend* Fe, const FString& Stage)
{
	if (Stage == TEXT("detached")) return !Fe->InGame() && ReconnectDetachedReported();
	if (Stage != TEXT("positioned")) return false;
	auto* Mode = DriverPlay(Fe);
	const auto* Session = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr;
	const auto* Lead = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr;
	if (!Session || !Lead) return false;
	const auto Heroes = Session->ConnectedGuestHeroes();
	if (Heroes.Num() != 1 || !Heroes[0]->IsAlive()) return false;
	const auto* AI = Cast<AEIUnitAI>(Heroes[0]->GetController());
	return AI && !AI->IsOrdered()
		&& FVector::Dist2D(Heroes[0]->GetActorLocation(), Lead->GetActorLocation()) >= ReconnectMinDistance;
}

void ReconnectPosition(FJsonObject& Row, const AActor& Body)
{
	const FVector At = Body.GetActorLocation();
	Row.SetNumberField(TEXT("x"), At.X);
	Row.SetNumberField(TEXT("y"), At.Y);
	Row.SetNumberField(TEXT("z"), At.Z);
}

bool ReconnectCommand(UEICoopFrontend* Fe, const FString& Stage, FJsonObject& Report)
{
	UWorld* World = Fe->GetGameInstance()->GetWorld();
	if (!World) return false;
	auto Row = MakeShared<FJsonObject>();
	if (Stage == TEXT("menu"))
	{
		Row->SetBoolField(TEXT("disconnected"), World->GetNetMode() == NM_Standalone
			&& !Fe->InGame() && !Fe->IsJoining() && !EICoopGuest::Guest(World));
	}
	else if (auto* Mode = DriverPlay(Fe))
	{
		const auto* Session = UEICoopSessionSubsystem::Get(Mode);
		const auto* Lead = AEIPlayGameMode::MainHero(Mode);
		if (!Session || !Lead || !Fe->IsHosting()) return false;
		if (Stage != TEXT("before") && Stage != TEXT("detached") && Stage != TEXT("returned")) return false;
		const auto Heroes = Session->GuestHeroes();
		AEIUnit* Body = Heroes.Num() == 1 ? Heroes[0] : nullptr;
		if (Stage == TEXT("before"))
		{
			if (!IsValid(Body) || Body->MobName.IsEmpty()) return false;
			ReconnectOriginalBody = Body;
			ReconnectBodyName = Body->MobName;
		}
		int32 Bodies = 0;
		for (TActorIterator<AEIUnit> It(World); It; ++It)
		{
			if (!It->IsActorBeingDestroyed() && It->MobName == ReconnectBodyName)
				++Bodies;
		}
		Row->SetStringField(TEXT("epoch"), LexToString(Session->WorldEpoch()));
		Row->SetStringField(TEXT("zone"), Mode->CurrentZone);
		Row->SetNumberField(TEXT("peers"), Session->GameplayGuestCount());
		Row->SetNumberField(TEXT("connected"), Session->ConnectedGuestHeroes().Num());
		Row->SetNumberField(TEXT("tracked"), Heroes.Num());
		Row->SetNumberField(TEXT("bodies"), Bodies);
		Row->SetBoolField(TEXT("same_actor"), Body && ReconnectOriginalBody.Get() == Body);
		Row->SetBoolField(TEXT("alive"), IsValid(Body) && Body->IsAlive());
		if (IsValid(Body))
		{
			Row->SetStringField(TEXT("owner"), LexToString(Session->HeroOwner(Body)));
			Row->SetStringField(TEXT("entity"), LexToString(Session->EntityOf(Body)));
			Row->SetNumberField(TEXT("distance_from_lead"),
				FVector::Dist2D(Body->GetActorLocation(), Lead->GetActorLocation()));
			ReconnectPosition(*Row, *Body);
		}
	}
	else
	{
		auto* PC = EICoopGuest::Guest(World);
		if (!PC || (Stage != TEXT("before") && Stage != TEXT("returned"))) return false;
		const auto Context = PC->HUDContext();
		const int64 Entity = PC->GuestOwnEntity();
		const auto* Body = PC->HUDSubject(Entity);
		if (!Context.ready || !Body || Entity <= 0 || Context.player <= 0) return false;
		int32 OwnedHeroes = 0;
		for (const int64 Id : PC->HUDSubjects())
		{
			if (const auto* View = PC->HUDView(Id); View && View->identity.owner == Context.player && PC->HUDHero(Id))
				++OwnedHeroes;
		}
		Row->SetStringField(TEXT("epoch"), LexToString(Context.epoch));
		Row->SetStringField(TEXT("zone"), PC->GameplayZone());
		Row->SetStringField(TEXT("owner"), LexToString(Context.player));
		Row->SetStringField(TEXT("entity"), LexToString(Entity));
		Row->SetNumberField(TEXT("owned_heroes"), OwnedHeroes);
		ReconnectPosition(*Row, *Body);
	}
	Report.SetObjectField(TEXT("reconnect_") + Stage, Row);
	return true;
}

constexpr int32 DefeatGuestPurse = 2000;

TSharedPtr<SEIDeathNotice> FindDefeatNotice(SWidget& Widget)
{
	if (Widget.GetType() == TEXT("SEIDeathNotice"))
	{
		auto Notice = StaticCastSharedRef<SEIDeathNotice>(Widget.AsShared());
		if (Notice->IsUp() && Notice->GetVisibility().IsVisible()) return Notice;
	}
	if (FChildren* Children = Widget.GetChildren())
	{
		for (int32 Index = 0; Index < Children->Num(); ++Index)
			if (auto Notice = FindDefeatNotice(Children->GetChildAt(Index).Get())) return Notice;
	}
	return nullptr;
}

TSharedPtr<SEIDeathNotice> FindHostDefeatNotice()
{
	for (const auto& Window : FSlateApplication::Get().GetInteractiveTopLevelWindows())
		if (auto Notice = FindDefeatNotice(Window.Get())) return Notice;
	return nullptr;
}

bool DefeatHolds(UEICoopFrontend* Fe, const FString& Stage)
{
	if (Stage == TEXT("deadline")) return ReadHostDriverRow(TEXT("defeat_deadline")).IsValid();
	const auto* PC = EICoopGuest::Guest(Fe->GetGameInstance()->GetWorld());
	return Stage == TEXT("funded") && PC && PC->GuestRecord().bOwnPurse && PC->GuestRecord().Money == DefeatGuestPurse;
}

bool DefeatCommand(UEICoopFrontend* Fe, const FString& Stage, FJsonObject& Report)
{
	UWorld* World = Fe->GetGameInstance()->GetWorld();
	if (!World) return false;
	auto Row = MakeShared<FJsonObject>();
	Row->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds());
	auto ReadNotice = [&](const TSharedPtr<SEIDeathNotice>& Notice)
	{
		if (!Notice || !Notice->IsUp()) return;
		Row->SetStringField(TEXT("notice_title"), Notice->Title);
		Row->SetStringField(TEXT("notice_text"), Notice->Message);
	};
	if (auto* Mode = DriverPlay(Fe))
	{
		auto* Session = UEICoopSessionSubsystem::Get(Mode);
		auto* GS = World->GetGameState<AEIPlayGameState>();
		const auto* Lead = AEIPlayGameMode::MainHero(Mode);
		if (!Session || !GS || !Lead || !Fe->IsHosting()) return false;
		const auto Heroes = Session->GuestHeroes();
		const auto* Guest = Heroes.Num() == 1 ? Heroes[0] : nullptr;
		const int64 Owner = Guest ? Session->HeroOwner(Guest) : -1;
		if (Stage == TEXT("fund"))
		{
			if (Owner <= 0) return false;
			GS->Money = 1000;
			Session->AdoptLmpPurse(Owner, DefeatGuestPurse);
		}
		if (Stage == TEXT("script"))
			Mode->GameOver(TEXT("game_over"), TEXT("game_over_msg"), true);

		const auto Notice = FindHostDefeatNotice();
		ReadNotice(Notice);
		TArray<FBox2D> Targets;
		if (Notice) Notice->PadTargets(Targets);
		const bool bLoadVisible = Targets.IsValidIndex(SEIDeathNotice::Load)
			&& Targets[SEIDeathNotice::Load].GetArea() > 0.0;
		if (Stage == TEXT("load"))
		{
			Row->SetBoolField(TEXT("clicked"),
				bLoadVisible && ClickDriverWidget(Notice.ToSharedRef(), Targets[SEIDeathNotice::Load].GetCenter(), false));
		}
		Row->SetBoolField(TEXT("game_over"), Mode->IsGameOver());
		Row->SetBoolField(TEXT("load_visible"), bLoadVisible);
		Row->SetBoolField(TEXT("load_screen"), Mode->SaveLoad.IsValid() && Mode->SaveLoad->IsUp());
		Row->SetBoolField(TEXT("revive"), UEIGameplaySettings::ReviveNow() == 1);
		Row->SetNumberField(TEXT("peers"), Session->GameplayGuestCount());
		Row->SetNumberField(TEXT("connected"), Session->ConnectedGuestHeroes().Num());
		Row->SetNumberField(TEXT("retained"), Heroes.Num());
		Row->SetBoolField(TEXT("host_alive"), Lead->IsAlive());
		Row->SetBoolField(TEXT("guest_alive"), Guest && Guest->IsAlive());
		Row->SetNumberField(TEXT("host_money"), GS->Money);
		Row->SetNumberField(TEXT("host_debt"), Lead->ExperienceDebt);
		if (Guest)
		{
			const int32* Purse = Session->LiveMoney(Owner);
			Row->SetNumberField(TEXT("guest_money"), Purse ? *Purse : -1);
			Row->SetNumberField(TEXT("guest_debt"), Guest->ExperienceDebt);
		}
		FJsonObject Counters;
		Session->GuestFields(Counters);
		Row->SetNumberField(TEXT("respawns"), Counters.GetNumberField(TEXT("respawned")));
	}
	else if (auto* PC = EICoopGuest::Guest(World))
	{
		const auto& View = PC->GuestRecord();
		if (!PC->HasGameplayBaseline() || !View.bHero) return false;
		const auto Notice = PC->GuestDeathNotice();
		ReadNotice(Notice);
		Row->SetBoolField(TEXT("panel"), Notice && Notice->IsUp());
		Row->SetBoolField(TEXT("alive"), PC->GuestHeroAlive());
		Row->SetBoolField(TEXT("revive"), View.bRevive);
		Row->SetNumberField(TEXT("money"), View.bOwnPurse ? View.Money : -1);
		Row->SetNumberField(TEXT("debt"), View.Hero.ExperienceDebt);
	}
	else
	{
		Row->SetBoolField(TEXT("disconnected"), World->GetNetMode() == NM_Standalone
			&& !Fe->InGame() && !Fe->IsJoining());
	}
	Report.SetObjectField(TEXT("defeat_") + Stage, Row);
	return true;
}

const ei::unitview::Record* FallenLmpHost(AEICoopSessionPlayerController& PC)
{
	for (const int64 Id : PC.HUDSubjects())
	{
		const auto* View = PC.HUDView(Id);
		if (View && View->identity.owner == 0 && View->visible && !View->alive
			&& PC.HUDHero(Id) && PC.HUDSubject(Id)) return View;
	}
	return nullptr;
}

void LmpRevivalPools(FJsonObject& Row, bool bAlive, float HP, float MaxHP, float Mana, float MaxMana, float Debt)
{
	Row.SetBoolField(TEXT("alive"), bAlive);
	Row.SetNumberField(TEXT("hp"), HP);
	Row.SetNumberField(TEXT("max_hp"), MaxHP);
	Row.SetNumberField(TEXT("mana"), Mana);
	Row.SetNumberField(TEXT("max_mana"), MaxMana);
	Row.SetNumberField(TEXT("debt"), Debt);
}

bool LmpRevivalCommand(UEICoopFrontend* Fe, const FString& Stage, FJsonObject& Report)
{
	UWorld* World = Fe->GetGameInstance()->GetWorld();
	if (!World) return false;
	auto Row = MakeShared<FJsonObject>();
	if (auto* Mode = DriverPlay(Fe))
	{
		auto* Session = UEICoopSessionSubsystem::Get(Mode);
		auto* Lead = AEIPlayGameMode::MainHero(Mode);
		const auto Heroes = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		auto* Guest = Heroes.Num() == 1 ? Heroes[0] : nullptr;
		auto* PC = Cast<AEIPlayerController>(World->GetFirstPlayerController());
		auto* LeadAI = Lead ? Cast<AEIUnitAI>(Lead->GetController()) : nullptr;
		const auto* GuestAI = Guest ? Cast<AEIUnitAI>(Guest->GetController()) : nullptr;
		if (!EILmp::Active(Mode) || !Session || !LeadAI || !GuestAI || !PC) return false;
		const int64 Owner = Session->HeroOwner(Guest);
		const int32* Money = Session->LiveMoney(Owner);
		if (Stage == TEXT("weaken") || Stage == TEXT("departure"))
		{
			auto* Data = UEIGameDataSubsystem::Get(Mode);
			if (!Data || !Data->IsOpen() || !Data->Game().db || !Money) return false;
			const auto Spell = ei::spells::parse(*Data->Game().db, "weak");
			ei::spells::Buff Weak;
			std::string Key;
			if (!Spell.proto || !ei::spells::buffOf(Spell.code, float(Spell.effect), int32(Spell.duration),
				false, Key, Weak) || Weak.hpMul >= 1.0f || Weak.ticks <= 0) return false;
			if (Stage == TEXT("weaken"))
			{
				if (!Guest->IsAlive() || Guest->Stats.MaxMana <= 0.0f) return false;
				*Session->LiveMoney(Owner) = 2000;
				Row->SetNumberField(TEXT("unbuffed_max"), Guest->Stats.MaxHP);
			}
			else LeadAI->ScriptStop();
			Guest->AddBuff(Key, Weak);
			Guest->Mana = 0.0f;
			Row->SetBoolField(TEXT("weak"), Guest->Buffs.contains(Key));
			if (Stage == TEXT("departure") && Guest->IsAlive()) Guest->Kill(ei::anim::BlowSide::Front);
		}
		if (Stage == TEXT("hostclick"))
		{
			if (!Lead->IsAlive() || Guest->IsAlive()) return false;
			PC->SelectOnly(Lead);
			Row->SetBoolField(TEXT("target_allowed"), PC->ReviveTarget(Guest) == Guest);
			Row->SetBoolField(TEXT("order_allowed"), PC->OrderRevive(Guest, false));
		}
		LmpRevivalPools(*Row, Guest->IsAlive(), Guest->HP, Guest->Stats.MaxHP, Guest->Mana,
			Guest->Stats.MaxMana, Guest->ExperienceDebt);
		Row->SetNumberField(TEXT("money"), Money ? *Money : -1);
		Row->SetNumberField(TEXT("effects"), Guest->Buffs.size());
		Row->SetBoolField(TEXT("host_alive"), Lead->IsAlive());
		Row->SetStringField(TEXT("zone"), Mode->CurrentZone);
		Row->SetStringField(TEXT("host_entity"), LexToString(Session->EntityOf(Lead)));
		Row->SetNumberField(TEXT("host_revive_orders"), PC->RevivesOrdered);
		Row->SetNumberField(TEXT("guest_ai_revive_orders"), GuestAI->ReviveOrders);
		Row->SetNumberField(TEXT("revive_preference"), UEIGameplaySettings::ReviveNow());
		FJsonObject Counters;
		Session->GuestFields(Counters);
		Row->SetNumberField(TEXT("guest_orders"), Counters.GetNumberField(TEXT("guest_orders")));
		Row->SetNumberField(TEXT("guest_revive_orders"), Counters.GetNumberField(TEXT("revives_ordered")));
	}
	else if (auto* PC = EICoopGuest::Guest(World); PC && PC->HasGameplayBaseline())
	{
		const auto& View = PC->GuestRecord();
		if (!View.bLmp || !View.bHero) return false;
		if (Stage == TEXT("guestclick"))
		{
			const auto* Fallen = FallenLmpHost(*PC);
			if (!Fallen || !PC->GuestHeroAlive()) return false;
			const int64 Entity = int64(Fallen->identity.entity);
			Row->SetStringField(TEXT("clicked_entity"), LexToString(Entity));
			Row->SetBoolField(TEXT("clicked"), EICoopGuest::Send(PC, ei::coopguest::Order::Click,
				FString(), FString(), FString(), {}, {}, false, Entity));
		}
		// The hero's pools and life as the guest shows them: its view (CL-36).
		const auto* Own = PC->GuestOwnView(PC->GuestOwnEntity());
		if (!Own) return false;
		LmpRevivalPools(*Row, Own->alive, Own->health, Own->maxHealth, Own->stamina,
			Own->maxStamina, View.Hero.ExperienceDebt);
		Row->SetNumberField(TEXT("money"), View.bOwnPurse ? View.Money : -1);
		Row->SetBoolField(TEXT("revive"), View.bRevive);
		Row->SetStringField(TEXT("zone"), PC->GameplayZone());
	}
	else return false;
	Report.SetObjectField(TEXT("lmp_revival_") + Stage, Row);
	return true;
}

TWeakObjectPtr<AEIPlayGameMode> CheckpointBodyPreviousWorld;
int32 CheckpointGuestShots = 0;  // the most arrows of the guest's hero seen in the air since the last load

// CL-988, CL-990: the running spells and arrows whose caster is the guest's hero, in this world.
void CheckpointGuestMagic(AEIPlayGameMode& Mode, const AEIUnit& Guest, int32& Walls, int32& Casts, int32& Shots)
{
	Walls = Casts = Shots = 0;
	if (const auto* Spells = UEISpellSubsystem::Get(&Mode))
	{
		TArray<FEISavedSpell> Rows;
		Spells->SaveRunning(Rows, [&Guest](const AEIUnit* U) { return U == &Guest ? 1 : INDEX_NONE; });
		for (const FEISavedSpell& S : Rows) if (S.Caster == 1) ++(S.Kind == 0 ? Walls : S.Kind == 3 ? Casts : Shots);
	}
	Shots = 0;
	TArray<FEISavedPhysicalShot> Flying;
	AEIMissile::SaveRunning(Mode.GetWorld(), Flying, [&Guest](const AEIUnit* U)
		{ return U == &Guest ? FEISavedMissileActorRef{EISavedMissileActorKind::Guest, INDEX_NONE, TEXT("live")} : FEISavedMissileActorRef{}; });
	for (const FEISavedPhysicalShot& Shot : Flying) Shots += Shot.Source.Guest == TEXT("live");
}

// A wall far from everyone, a cast due on itself in ten minutes and an arrow into the sky, all the guest's hero's.
void CheckpointCastGuestMagic(AEIPlayGameMode& Mode, AEIUnit& Guest)
{
	auto* Spells = UEISpellSubsystem::Get(&Mode);
	if (!Spells) return;
	FEISavedSpell Wall, Due;
	Wall.Kind = 0;
	Wall.Spell = TEXT("firewall");
	Wall.Caster = Due.Caster = Due.Target = 1;
	Wall.Point = Guest.GetActorLocation() + FVector(4000.0, 0.0, 0.0);
	Wall.Dir = FVector2D(1.0, 0.0);
	Wall.Counter = 40000;
	Wall.Left = -1;
	Due.Kind = 3;
	Due.Spell = TEXT("healing");
	Due.Point = Guest.GetActorLocation();
	Due.Seconds = 600.0f;
	Due.bNeedsTarget = true;
	Spells->RestoreRunning({Wall, Due}, [&Guest](int32 Ref) { return Ref == 1 ? &Guest : nullptr; },
		[](const FGuid&) -> AEIUnit* { return nullptr; }, true);
	if (auto* Shot = Mode.GetWorld()->SpawnActor<AEIMissile>(Guest.GetActorLocation() + FVector(0.0, 0.0, 150.0), FRotator::ZeroRotator))
	{
		ei::direct::Shot Record;
		Record.raw = 1.0f;
		Record.types[2] = 1.0f;
		Shot->LaunchDirect(&Guest, FVector::UpVector, Record, 10000.0f);
	}
}

void FreezeCheckpointBodyRegen(AEIUnit& Body)
{
	Body.Stats.HealthRegen = Body.Stats.RegenHpPercent = 0.0f;
	Body.Stats.ManaRegen = Body.Stats.RegenManaPercent = 0.0f;
}

bool CheckpointBodyHolds(UEICoopFrontend* Fe, const FString& Stage)
{
	if (Stage == TEXT("loaded"))
	{
		auto* Mode = DriverPlay(Fe);
		auto* Session = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr;
		if (!Session || !Mode->IsLoadedFromSave() || CheckpointBodyPreviousWorld.Get() == Mode) return false;
		const auto Heroes = Session->GuestHeroes();
		if (Heroes.Num() != 1) return false;
		int32 Walls, Casts, Shots;
		CheckpointGuestMagic(*Mode, *Heroes[0], Walls, Casts, Shots);
		CheckpointGuestShots = FMath::Max(CheckpointGuestShots, Shots);
		// Observe a new body as soon as it appears. Ordinary field regeneration would change
		// the wound while the guest is still installing its baseline.
		FreezeCheckpointBodyRegen(*Heroes[0]);
		return Session->GameplayGuestReady();
	}
	if (Stage != TEXT("view")) return false;
	auto* PC = EICoopGuest::Guest(Fe->GetGameInstance()->GetWorld());
	if (!PC || !PC->HasGameplayBaseline() || !PC->GuestRecord().bHero) return false;
	const auto Context = PC->HUDContext();
	const int64 Entity = PC->GuestOwnEntity();
	const auto* View = PC->HUDView(Entity);
	return Context.ready && uint64(PC->GuestRecord().TutorialEpoch) == Context.epoch
		&& PC->GuestRecord().TutorialHero == Entity && View && View->hasBody
		&& Cast<AEICoopReplica>(PC->HUDSubject(Entity));
}

template<typename Array>
void CheckpointBodyArray(FJsonObject& Row, const TCHAR* Key, const Array& Values)
{
	TArray<TSharedPtr<FJsonValue>> Fields;
	for (const auto Value : Values) Fields.Add(MakeShared<FJsonValueNumber>(double(Value)));
	Row.SetArrayField(Key, MoveTemp(Fields));
}

void CheckpointBodyRecord(FJsonObject& Row, const FEISavedUnit& Body, int32 Money)
{
	Row.SetStringField(TEXT("prototype"), Body.Prototype);
	Row.SetBoolField(TEXT("dead"), Body.bDead);
	Row.SetNumberField(TEXT("hp"), Body.HP);
	Row.SetNumberField(TEXT("max_hp"), Body.MaxHP);
	Row.SetNumberField(TEXT("mana"), Body.Mana);
	Row.SetNumberField(TEXT("max_mana"), Body.MaxMana);
	Row.SetNumberField(TEXT("debt"), Body.ExperienceDebt);
	Row.SetNumberField(TEXT("money"), Money);
}

bool CheckpointBodyArchive(const FString& Stage, FJsonObject& Row)
{
	const FString Slot = EISaves::StorageSlot(TEXT("quick"));
	const auto* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
	if (!Save || Save->CoopGuests.Num() != 1) return false;
	const auto& Saved = Save->CoopGuests[0];
	if (!Saved.bHero || !Saved.Key.Equals(TEXT("guest"), ESearchCase::IgnoreCase)) return false;
	FString ReportPath;
	TArray<uint8> Bytes;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EICoopMenuReport="), ReportPath)
		|| !UGameplayStatics::LoadDataFromSlot(Bytes, Slot, 0) || Bytes.IsEmpty()
		|| !FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(FPaths::GetPath(ReportPath), Stage + TEXT(".sav"))))
		return false;
	Row.SetStringField(TEXT("key"), Saved.Key);
	Row.SetNumberField(TEXT("sequence"), double(Saved.Sequence));
	Row.SetStringField(TEXT("tally"), Saved.Tally);
	CheckpointBodyRecord(Row, Saved.Hero, Saved.Money);
	CheckpointBodyArray(Row, TEXT("fractions"), Saved.Hero.PartFractions);
	CheckpointBodyArray(Row, TEXT("states"), Saved.Hero.PartStates);
	int32 Spells = 0, Shots = 0;
	for (const FEISavedSpell& S : Save->RunningSpells) Spells += S.CasterParty == TEXT("guest:guest");
	for (const FEISavedPhysicalShot& S : Save->PhysicalShots) Shots += S.Source.Guest == TEXT("guest:guest");
	Row.SetNumberField(TEXT("guest_spells"), Spells);
	Row.SetNumberField(TEXT("guest_shots"), Shots);
	CheckpointGuestShots = 0;
	return true;
}

bool CheckpointBodyCommand(UEICoopFrontend* Fe, const FString& Stage, FJsonObject& Report)
{
	UWorld* World = Fe->GetGameInstance()->GetWorld();
	if (!World) return false;
	auto Row = MakeShared<FJsonObject>();
	if (Stage == TEXT("wound_archive") || Stage == TEXT("fallen_archive"))
	{
		if (!CheckpointBodyArchive(Stage, *Row)) return false;
	}
	else if (auto* Mode = DriverPlay(Fe))
	{
		auto* Session = UEICoopSessionSubsystem::Get(Mode);
		const auto Heroes = Session ? Session->ConnectedGuestHeroes() : TArray<AEIUnit*>();
		auto* Lead = AEIPlayGameMode::MainHero(Mode);
		if (!Session || !Lead || Heroes.Num() != 1 || EILmp::Active(Mode)) return false;
		auto& Guest = *Heroes[0];
		const int64 Owner = Session->HeroOwner(&Guest);
		int32* Money = Session->LiveMoney(Owner);
		if (!Money || Owner <= 0 || Guest.Body.empty || !Lead->IsAlive()) return false;
		if (Stage == TEXT("wound"))
		{
			if (!Guest.IsAlive() || Guest.Stats.MaxMana <= 0.0f) return false;
			CheckpointBodyPreviousWorld = Mode;
			FreezeCheckpointBodyRegen(Guest);
			ei::play::bodyDamage(Guest.Body, Guest.HP * 0.3f);
			Guest.HP = ei::play::bodyHp(Guest.Body);
			Guest.Mana = Guest.Stats.MaxMana * 0.25f;
			Guest.ExperienceDebt = 7.0f;
			*Money = 1234;
			CheckpointCastGuestMagic(*Mode, Guest);
		}
		else if (Stage == TEXT("changed"))
		{
			Guest.Heal(Guest.Stats.MaxHP);
			Guest.Mana = Guest.Stats.MaxMana;
			*Money += 500;
		}
		else if (Stage == TEXT("fallen"))
		{
			CheckpointBodyPreviousWorld = Mode;
			Guest.Mana = 0.0f;
			Guest.ExperienceDebt = 11.0f;
			*Money = 2345;
			Guest.Kill(ei::anim::BlowSide::Front);
		}
		FEISavedUnit Body;
		EICoopSessionCharacter::Snapshot(Guest, Body);
		CheckpointBodyRecord(*Row, Body, *Money);
		CheckpointBodyArray(*Row, TEXT("fractions"), Body.PartFractions);
		CheckpointBodyArray(*Row, TEXT("states"), Body.PartStates);
		int32 Walls, Casts, Shots;
		CheckpointGuestMagic(*Mode, Guest, Walls, Casts, Shots);
		Row->SetNumberField(TEXT("guest_walls"), Walls);
		Row->SetNumberField(TEXT("guest_casts"), Casts);
		Row->SetNumberField(TEXT("guest_shots"), FMath::Max(Shots, CheckpointGuestShots));
		Row->SetBoolField(TEXT("game_over"), Mode->IsGameOver());
		Row->SetBoolField(TEXT("loaded"), Mode->IsLoadedFromSave());
		Row->SetBoolField(TEXT("revive"), UEIGameplaySettings::ReviveNow() == 1);
		Row->SetStringField(TEXT("epoch"), LexToString(Session->WorldEpoch()));
		Row->SetStringField(TEXT("zone"), Mode->CurrentZone);
		Session->CheckpointFields(*Row, FString());
	}
	else
	{
		auto* PC = EICoopGuest::Guest(World);
		if (!PC || !CheckpointBodyHolds(Fe, TEXT("view"))) return false;
		const auto Context = PC->HUDContext();
		const auto& Guest = PC->GuestRecord();
		const auto* View = PC->HUDView(PC->GuestOwnEntity());
		CheckpointBodyRecord(*Row, Guest.Hero, Guest.bOwnPurse ? Guest.Money : -1);
		// CL-455: the character document carries no life, health or mana since CL-36 (the unit's own view row does), so
		// the seat's shown pools are its view of its hero, as in the fallen-host travel pair (CL-442).
		Row->SetBoolField(TEXT("dead"), !View->alive);
		Row->SetNumberField(TEXT("hp"), View->health);
		Row->SetNumberField(TEXT("mana"), View->stamina);
		Row->SetBoolField(TEXT("view_dead"), !PC->GuestHeroAlive());
		Row->SetBoolField(TEXT("replica_dead"), !View->alive);
		Row->SetNumberField(TEXT("replica_hp"), View->health);
		Row->SetNumberField(TEXT("replica_mana"), View->stamina);
		if (const auto* Spells = UEISpellSubsystem::Get(World)) Row->SetNumberField(TEXT("shown_spells"), Spells->RunningFxReplayed);
		Row->SetStringField(TEXT("epoch"), LexToString(Context.epoch));
		Row->SetStringField(TEXT("zone"), PC->GameplayZone());
		TArray<float> Fractions;
		TArray<int32> States;
		for (const auto& Part : View->body)
		{
			Fractions.Add(Part.maximum > 0.0f ? Part.current / Part.maximum : 1.0f);
			States.Add(Part.state);
		}
		CheckpointBodyArray(*Row, TEXT("fractions"), Fractions);
		CheckpointBodyArray(*Row, TEXT("states"), States);
	}
	Report.SetObjectField(TEXT("checkpoint_body_") + Stage, Row);
	return true;
}

const FString FallenTravelSource(TEXT("gz1g"));
const FString FallenTravelDestination(TEXT("gz3g"));
const FString FallenTravelSlot(TEXT("fallen-travel"));
int32 FallenTravelSourceSpawn = INDEX_NONE;

const ei::unitview::Record* FallenTravelHostView(AEICoopSessionPlayerController& PC)
{
	for (const int64 Id : PC.HUDSubjects())
	{
		const auto* View = PC.HUDView(Id);
		if (View && View->identity.owner == 0 && PC.HUDHero(Id) && Cast<AEICoopReplica>(PC.HUDSubject(Id)))
			return View;
	}
	return nullptr;
}

bool FallenTravelHolds(UEICoopFrontend* Fe, const FString& Stage)
{
	if (Stage == TEXT("outcome"))
	{
		auto* Mode = DriverPlay(Fe);
		const auto* Session = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr;
		return Mode && (Mode->IsGameOver()
			|| (Mode->CurrentZone == FallenTravelDestination && Session && Session->GameplayGuestReady()));
	}
	if (Stage != TEXT("view") || !CheckpointBodyHolds(Fe, TEXT("view"))) return false;
	auto* PC = EICoopGuest::Guest(Fe->GetGameInstance()->GetWorld());
	const auto Archive = ReadHostDriverRow(TEXT("fallen_travel_archive"));
	FString Zone;
	return PC && Archive && Archive->TryGetStringField(TEXT("zone"), Zone)
		&& PC->GameplayZone() == Zone && FallenTravelHostView(*PC);
}

bool FallenTravelSaveArchive(AEIPlayGameMode& Mode, UEICampaignSubsystem& Campaign, FJsonObject& Row)
{
	Row.SetStringField(TEXT("zone"), Mode.CurrentZone);
	Row.SetBoolField(TEXT("found"), Mode.CurrentZone == FallenTravelDestination);
	if (Mode.CurrentZone != FallenTravelDestination) return true; // Red: report the terminal source defeat.
	const auto* Source = Campaign.StoredZone(FallenTravelSource);
	const auto* SourceBytes = Campaign.ZoneBytes(FallenTravelSource);
	if (!Source || !SourceBytes || SourceBytes->IsEmpty() || Source->Party.IsEmpty() || !Mode.SaveToSlot(*FallenTravelSlot))
		return false;
	const FString Slot = EISaves::StorageSlot(FallenTravelSlot);
	const auto* Destination = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
	if (!Destination || Destination->Party.IsEmpty() || Destination->CoopGuests.Num() != 1 || !Destination->CoopGuests[0].bHero)
		return false;
	const auto* Embedded = Destination->Zones.FindByPredicate([](const FEISavedZone& Zone)
	{
		return Zone.Id.Equals(FallenTravelSource, ESearchCase::IgnoreCase);
	});
	FString ReportPath;
	TArray<uint8> Bytes;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EICoopMenuReport="), ReportPath)
		|| !UGameplayStatics::LoadDataFromSlot(Bytes, Slot, 0) || Bytes.IsEmpty())
		return false;
	const FString Directory = FPaths::GetPath(ReportPath);
	if (!FFileHelper::SaveArrayToFile(*SourceBytes, *FPaths::Combine(Directory, TEXT("fallen-travel-source.sav")))
		|| !FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(Directory, TEXT("fallen-travel-destination.sav"))))
		return false;
	Row.SetBoolField(TEXT("source_embedded"), Embedded && Embedded->Bytes == *SourceBytes);
	Row.SetStringField(TEXT("source_zone"), Source->Zone);
	Row.SetStringField(TEXT("destination_zone"), Destination->Zone);
	auto SourceHero = MakeShared<FJsonObject>();
	auto DestinationHero = MakeShared<FJsonObject>();
	auto SavedGuest = MakeShared<FJsonObject>();
	CheckpointBodyRecord(*SourceHero, Source->Party[0], Source->Money);
	CheckpointBodyRecord(*DestinationHero, Destination->Party[0], Destination->Money);
	CheckpointBodyRecord(*SavedGuest, Destination->CoopGuests[0].Hero, Destination->CoopGuests[0].Money);
	Row.SetObjectField(TEXT("source_host"), SourceHero);
	Row.SetObjectField(TEXT("destination_host"), DestinationHero);
	Row.SetObjectField(TEXT("destination_guest"), SavedGuest);
	Row.SetNumberField(TEXT("source_spawn"), FallenTravelSourceSpawn);
	if (Source->Units.IsValidIndex(FallenTravelSourceSpawn))
	{
		const auto& Unit = Source->Units[FallenTravelSourceSpawn];
		auto SourceUnit = MakeShared<FJsonObject>();
		CheckpointBodyRecord(*SourceUnit, Unit, Source->Money);
		SourceUnit->SetBoolField(TEXT("present"), Unit.bPresent);
		Row.SetObjectField(TEXT("source_unit"), SourceUnit);
	}
	return true;
}

bool FallenTravelCommand(UEICoopFrontend* Fe, const FString& Stage, FJsonObject& Report)
{
	UWorld* World = Fe->GetGameInstance()->GetWorld();
	if (!World) return false;
	auto Row = MakeShared<FJsonObject>();
	if (auto* Mode = DriverPlay(Fe))
	{
		auto* Campaign = UEICampaignSubsystem::Get(Mode);
		auto* Session = UEICoopSessionSubsystem::Get(Mode);
		auto* State = World->GetGameState<AEIPlayGameState>();
		auto* Lead = AEIPlayGameMode::MainHero(Mode);
		const auto Heroes = Session ? Session->ConnectedGuestHeroes() : TArray<AEIUnit*>();
		if (!Campaign || !State || !Lead || !Session || Heroes.Num() != 1 || EILmp::Active(Mode)) return false;
		auto& Guest = *Heroes[0];
		const int64 Owner = Session->HeroOwner(&Guest);
		if (Stage == TEXT("seed"))
		{
			auto* Data = UEIGameDataSubsystem::Get(Mode);
			if (!Data || !Data->IsOpen() || !Data->Game().db || Owner <= 0 || !Lead->IsAlive() || !Guest.IsAlive()
				|| Mode->CurrentZone != FallenTravelSource) return false;
			const auto Spell = ei::spells::parse(*Data->Game().db, "weak");
			ei::spells::Buff Weak;
			std::string Key;
			if (!Spell.proto || !ei::spells::buffOf(Spell.code, float(Spell.effect), int32(Spell.duration), false, Key, Weak)
				|| Weak.hpMul >= 1.0f || Weak.ticks <= 0) return false;
			State->Money = 1000;
			Session->AdoptLmpPurse(Owner, 2000);
			Lead->GainExperience(200.0f);
			Lead->ExperienceDebt = 11.0f;
			Row->SetNumberField(TEXT("unbuffed_max_hp"), Lead->Stats.MaxHP);
			Lead->AddBuff(Key, Weak);
			FreezeCheckpointBodyRegen(*Lead);
			Lead->Mana = 0.0f;
			Guest.Heal(Guest.Stats.MaxHP);
			Guest.Mana = Guest.Stats.MaxMana;
			FallenTravelSourceSpawn = Lead->SpawnIndex;
			const auto Toll = ei::coopguest::respawnToll(State->Money, Lead->TotalExperience,
				Data->Game().aiValue("LMP", "Lost Money", 0.05f), Data->Game().aiValue("LMP", "Lost XP", 0.05f));
			Row->SetNumberField(TEXT("toll_money"), Toll.money);
			Row->SetNumberField(TEXT("toll_debt"), Toll.debt);
		}
		if (Stage == TEXT("archive"))
		{
			if (!FallenTravelSaveArchive(*Mode, *Campaign, *Row)) return false;
		}
		else
		{
			const int32* Money = Session->LiveMoney(Owner);
			if (!Money) return false;
			FEISavedUnit HostBody, GuestBody;
			EICoopSessionCharacter::Snapshot(*Lead, HostBody);
			EICoopSessionCharacter::Snapshot(Guest, GuestBody);
			auto HostRow = MakeShared<FJsonObject>();
			auto GuestRow = MakeShared<FJsonObject>();
			CheckpointBodyRecord(*HostRow, HostBody, State->Money);
			CheckpointBodyRecord(*GuestRow, GuestBody, *Money);
			Row->SetObjectField(TEXT("host"), HostRow);
			Row->SetObjectField(TEXT("guest"), GuestRow);
			Row->SetNumberField(TEXT("host_effects"), Lead->Buffs.size());
			Row->SetBoolField(TEXT("game_over"), Mode->IsGameOver());
			Row->SetBoolField(TEXT("revive"), UEIGameplaySettings::ReviveNow() == 1);
			Row->SetStringField(TEXT("zone"), Mode->CurrentZone);
			Row->SetStringField(TEXT("epoch"), LexToString(Session->WorldEpoch()));
			Row->SetNumberField(TEXT("travels"), Campaign->Travels);
		}
	}
	else
	{
		auto* PC = EICoopGuest::Guest(World);
		const auto* Host = PC ? FallenTravelHostView(*PC) : nullptr;
		const auto* Guest = PC ? PC->HUDView(PC->GuestOwnEntity()) : nullptr;
		if (!Host || !Guest || !CheckpointBodyHolds(Fe, TEXT("view"))) return false;
		auto HostRow = MakeShared<FJsonObject>();
		HostRow->SetBoolField(TEXT("dead"), !Host->alive);
		HostRow->SetNumberField(TEXT("hp"), Host->health);
		HostRow->SetNumberField(TEXT("max_hp"), Host->maxHealth);
		HostRow->SetNumberField(TEXT("mana"), Host->stamina);
		HostRow->SetNumberField(TEXT("max_mana"), Host->maxStamina);
		auto GuestRow = MakeShared<FJsonObject>();
		const auto& GuestRecord = PC->GuestRecord();
		CheckpointBodyRecord(*GuestRow, GuestRecord.Hero, GuestRecord.bOwnPurse ? GuestRecord.Money : -1);
		// CL-442: the character document carries no life, health or mana since CL-36 (the unit's own view row does), so
		// the seat's shown pools are its view of its hero.
		GuestRow->SetBoolField(TEXT("dead"), !Guest->alive);
		GuestRow->SetNumberField(TEXT("hp"), Guest->health);
		GuestRow->SetNumberField(TEXT("mana"), Guest->stamina);
		GuestRow->SetBoolField(TEXT("replica_dead"), !Guest->alive);
		GuestRow->SetNumberField(TEXT("replica_hp"), Guest->health);
		GuestRow->SetNumberField(TEXT("replica_mana"), Guest->stamina);
		Row->SetObjectField(TEXT("host"), HostRow);
		Row->SetObjectField(TEXT("guest"), GuestRow);
		Row->SetStringField(TEXT("zone"), PC->GameplayZone());
		Row->SetStringField(TEXT("epoch"), LexToString(PC->HUDContext().epoch));
	}
	Report.SetObjectField(TEXT("fallen_travel_") + Stage, Row);
	return true;
}

bool DriverQuestTopic(const UEILmpSubsystem& Lmp, const FString& Key, const FString& Ending)
{
	if (Ending == TEXT("trader"))
	{
		const auto Config = Lmp.ConfigFor(UTF8_TO_TCHAR(Lmp.Cycle.base.c_str()));
		for (const auto& Trader : Config.traders)
			if (Key.Equals(UTF8_TO_TCHAR(Trader.c_str()), ESearchCase::IgnoreCase)) return true;
		return false;
	}
	if (!Key.EndsWith(Ending)) return false;
	for (const std::string& Topic : Lmp.Cycle.topics)
		if (Key.Equals(UTF8_TO_TCHAR(Topic.c_str()), ESearchCase::IgnoreCase)) return true;
	return false;
}
}

namespace EINetDriver
{
bool Holds(UEICoopFrontend* Fe, const TArray<FString>& P)
{
	UWorld* World = Fe->GetGameInstance()->GetWorld();
	const auto* Lmp = Fe->GetGameInstance()->GetSubsystem<UEILmpSubsystem>();
	auto* Chess = Fe->GetGameInstance()->GetSubsystem<UEIArenaOnline>();
	// PAR-dea99f9: a condition whose argument is missing (`until 30 chess_wave`) is malformed, no success (AUD-add1f97);
	// before, these read P[1] past the array and the bounds assert ended the run instead of failing the step.
	static const TSet<FString> NeedsArgument = {TEXT("lmp_topics"), TEXT("lmp_quest"), TEXT("lmp_left_or"), TEXT("lmp_done_or"),
		TEXT("chess_members"), TEXT("chess_stage"), TEXT("chess_wave"), TEXT("chess_army"), TEXT("chess_rival_army"),
		TEXT("chess_boards"), TEXT("chess_echoes"), TEXT("chess_frames"), TEXT("chess_speed")};
	if (P.IsEmpty() || (P.Num() < 2 && NeedsArgument.Contains(P[0])))
	{
		UE_LOG(LogTemp, Warning, TEXT("EINetDriver: wait condition '%s' needs an argument"), P.IsEmpty() ? TEXT("") : *P[0]);
		return false;
	}
	if (P[0] == TEXT("defeat")) return P.Num() == 2 && DefeatHolds(Fe, P[1]);
	if (P[0] == TEXT("lmprevive"))
	{
		auto* PC = EICoopGuest::Guest(World);
		return P.Num() == 2 && P[1] == TEXT("hostfallen") && PC && FallenLmpHost(*PC);
	}
	if (P[0] == TEXT("fallenhost")) return P.Num() == 2 && FallenTravelHolds(Fe, P[1]);
	if (P[0] == TEXT("checkpointbody")) return P.Num() == 2 && CheckpointBodyHolds(Fe, P[1]);
	if (P[0] == TEXT("reconnect")) return P.Num() == 2 && ReconnectHolds(Fe, P[1]);
	if (P[0] == TEXT("exportscene")) return ExportSceneReady(Fe);
	if (P[0] == TEXT("exportquest")) return P.Num() == 2 && ExportQuestHolds(Fe, P[1]);
	if (P[0] == TEXT("questswap")) return P.Num() == 2 && QuestSwapHolds(World, P[1]);
	if (P[0] == TEXT("lmp_topics"))
	{
		auto* Mode = DriverPlay(Fe);
		auto* Briefings = Mode ? UEIBriefingSubsystem::Get(Mode) : nullptr;
		if (!Briefings || !Lmp) return false;
		for (const AEIUnit* U : Mode->Units)
			for (const auto& T : Briefings->Topics(U))
				if (DriverQuestTopic(*Lmp, T.Key, P[1])) return true;
		return false;
	}
	if (P[0] == TEXT("lmp_quest")) return Lmp && Lmp->Cycle.quest == TCHAR_TO_UTF8(*P[1]);
	if (P[0] == TEXT("lmp_talk_done"))
	{
		auto* Mode = DriverPlay(Fe);
		auto* Briefings = Mode ? UEIBriefingSubsystem::Get(Mode) : nullptr;
		if (!Briefings) return false;
		if (!Briefings->IsActive()) return true;
		// The dialog's own skip, until the conversation has run out.
		Briefings->SkipStaging();
		if (Briefings->Box())
		{
			Briefings->Box()->Skip();
			Briefings->Box()->Next();
		}
		return false;
	}
	if (P[0] == TEXT("lmp_guest_knows_any")) return Lmp && !Lmp->KnownQuest.IsEmpty();
	if (P[0] == TEXT("lmp_guest_ready"))
	{
		const auto* Session = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
		return Session && Session->GameplayGuestReady();
	}
	if (P[0] == TEXT("lmp_recovered"))
		return P.Num() == 2 && Lmp && Lmp->PrivateBaseRestores >= FCString::Atoi(*P[1])
			&& Fe->InGame() && Fe->LocalOnly() && DriverPlay(Fe);
	if (P[0] == TEXT("lmp_zone_quest") || P[0] == TEXT("lmp_zone_base"))
	{
		if (!Lmp) return false;
		const FString Zone = DriverPlay(Fe) ? DriverPlay(Fe)->CurrentZone : Fe->CurrentGuestZone();
		const FString Want = P[0] == TEXT("lmp_zone_base") ? Lmp->LastBase : Lmp->Cycle.quest.empty() ? Lmp->KnownQuest : FString(UTF8_TO_TCHAR(Lmp->Cycle.quest.c_str()));
		return !Want.IsEmpty() && Zone == Want && Fe->InGame();
	}
	if (P[0] == TEXT("lmp_left_or"))
	{
		// The walk to the exit, or its limit in seconds: a map may have no open route.
		static double Since = 0;
		const double Now = FPlatformTime::Seconds();
		if (Since == 0) Since = Now;
		auto* Mode = DriverPlay(Fe);
		const bool bLeft = !Mode || Mode->HasPendingTravel() || Mode->GetWorld()->IsInSeamlessTravel() || (Lmp && Mode->CurrentZone != Lmp->LastBase);
		if (bLeft || Now - Since > FCString::Atof(*P[1])) {Since = 0;return true;}
		return false;
	}
	if (P[0] == TEXT("lmp_done_or"))
	{
		// The quest's own script reporting its objectives met, or its limit in seconds.
		static double Since = 0;
		const double Now = FPlatformTime::Seconds();
		if (Since == 0) Since = Now;
		auto* Mode = DriverPlay(Fe);
		const auto* Campaign = Mode ? UEICampaignSubsystem::Get(Mode) : nullptr;
		const FString* State = Campaign && Lmp ? Campaign->SideQuests.Find(UTF8_TO_TCHAR(Lmp->Cycle.quest.c_str())) : nullptr;
		if ((State && *State == TEXT("done")) || Now - Since > FCString::Atof(*P[1])) {Since = 0;return true;}
		return false;
	}
	if (P[0] == TEXT("chess_button")) return P.Num() == 2 && ChessButton(Fe, P[1]).IsValid();
	if (P[0] == TEXT("chess_music_decodes"))
	{
		const auto* Music = UEIMusicSubsystem::Get(DriverArena(Fe));
		return Music && P.Num() == 2 && Music->Decodes >= FCString::Atoi(*P[1]);
	}
	if (P[0] == TEXT("chess_lost"))
	{
		const auto* Arena = DriverArena(Fe);
		return Arena && Arena->State() && !Arena->OnlineSession() && !Arena->State()->OnlineClosedText.IsEmpty();
	}
	if (P[0] == TEXT("chess_alone")) return Chess && Chess->Members().Num() <= 1;
	if (P[0] == TEXT("chess_members")) return Chess && Chess->Members().Num() >= FCString::Atoi(*P[1]);
	if (P[0] == TEXT("chess_allready")) return Chess && Chess->AllReady();
	if (P[0] == TEXT("chess_admitted")) return Chess && Chess->Admitted();
	if (P[0] == TEXT("chess_board"))
	{
		auto* Arena = DriverArena(Fe);
		if (P.Num() > 1 && P[1] == TEXT("visible"))
		{
			auto* View = Arena ? Arena->GetWorld()->GetGameViewport() : nullptr;
			if (!View || View->bDisableWorldRendering || EIShaderWarmup::Active()) return false;
		}
		return Arena && Arena->Run() && !Arena->State()->bLanding && (!Arena->OnlineGuest() || Chess->HasState());
	}
	if (P[0] == TEXT("chess_stage"))
	{
		auto* Arena = DriverArena(Fe);
		return Arena && Arena->Run() && Arena->Run()->stage == TCHAR_TO_UTF8(*P[1]);
	}
	if (P[0] == TEXT("chess_speed"))
	{
		// The seat's shown battle speed, as its host sent it (the clock itself is what chess_facts reads).
		auto* Arena = DriverArena(Fe);
		return Arena && Arena->State() && P.Num() >= 2 && FMath::IsNearlyEqual(double(Arena->State()->Speed), FCString::Atod(*P[1]));
	}
	if (P[0] == TEXT("chess_damage"))
	{
		// The watched board's damage list has an entry.
		auto* Arena = DriverArena(Fe);
		const auto* Dealt = Arena && Arena->State() ? Arena->State()->DamageByPlayer.Find(Arena->State()->Watched) : nullptr;
		if (Dealt)
			for (const auto& Row : *Dealt)
				if (Row.Value > 0) return true;
		return false;
	}
	if (P[0] == TEXT("chess_wave"))
	{
		auto* Arena = DriverArena(Fe);
		return Arena && Arena->Run() && Arena->Run()->wave >= FCString::Atoi(*P[1]);
	}
	if (P[0] == TEXT("chess_dragon_charge"))
	{
		FVector Origin;
		int32 Particles = 0;
		return EIModDriver::CarrierEffect(WatchedFighter(DriverArena(Fe), TEXT("dragonbrownm16")), 0x2027, Origin, Particles) && Particles > 0;
	}
	if (P[0] == TEXT("chess_hare_fx") && P.Num() == 2)
	{
		const bool bBlast = P[1] == TEXT("blast");
		return (bBlast || P[1] == TEXT("fuse"))
			&& EIModDriver::HareEffectVisible(WatchedFighter(DriverArena(Fe), TEXT("arena-lia/popper1")), bBlast);
	}
	if (P[0] == TEXT("chess_rival_ready"))
	{
		const auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->State() || !Arena->State()->Room || P.Num() != 2) return false;
		for (int32 Local = 1; Local < ei::arena::PlayerCount; ++Local)
			if (!Arena->OnlineName(Local).IsEmpty())
				return Arena->State()->Room->isReady(Arena->OnlineServerSeat(Local)) == (P[1] == TEXT("yes"));
		return false;
	}
	if (P[0] == TEXT("chess_hoverable_fighter"))
	{
		FJsonObject Hit;
		FVector2D Pixel;
		return TargetChessUnit(DriverArena(Fe), true, Hit, true, &Pixel);
	}
	if (P[0] == TEXT("chess_selected"))
	{
		const auto* Arena = DriverArena(Fe);
		return Arena && Arena->State() && ChessPressedUid > 0 && Arena->State()->Selected == ChessPressedUid;
	}
	if (P[0] == TEXT("chess_moved_to") && P.Num() >= 3)
	{
		auto* Arena = DriverArena(Fe);
		const ei::arena::Entry* E = Arena && Arena->Run() ? Arena->Run()->unit(ChessPressedUid) : nullptr;
		const ei::arena::Point Want{FCString::Atod(*P[1]), FCString::Atod(*P[2])};
		return E && E->deployed && E->point.distance(Want) < 3.0;
	}
	if (P[0] == TEXT("chess_army"))
	{
		auto* Arena = DriverArena(Fe);
		return Arena && Arena->Run() && int32(Arena->Run()->army.size()) >= FCString::Atoi(*P[1]);
	}
	if (P[0] == TEXT("chess_picked_item"))
	{
		const auto* Arena = DriverArena(Fe);
		return Arena && Arena->State() && Arena->State()->PickedItem > 0;
	}
	if (P[0] == TEXT("chess_rival_army"))
	{
		// The other human's seat, as this process sees it.
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run()) return false;
		const auto* League = static_cast<const ei::arena::Tournament*>(Arena->Run());
		for (int32 Local = 1; Local < ei::arena::PlayerCount; ++Local)
			if (!Arena->OnlineName(Local).IsEmpty() && int32(League->company(Local).army.size()) >= FCString::Atoi(*P[1])) return true;
		return false;
	}
	if (P[0] == TEXT("chess_boards"))
	{
		// Courtyards built (a rival's waits in the queue during the preparation).
		auto* Arena = DriverArena(Fe);
		int32 Built = 0;
		if (Arena && Arena->State()) for (const auto& Pair : Arena->State()->Boards) Built += Pair.second && Pair.second->Map.IsValid() ? 1 : 0;
		return Built >= FCString::Atoi(*P[1]);
	}
	if (P[0] == TEXT("chess_echoes"))
	{
		// Spirit echoes: spawned by this host's fights, or copied by this guest from the host's rows.
		auto* Arena = DriverArena(Fe);
		return Arena && Arena->State() && FMath::Max(Arena->State()->EchoesSpawned, Arena->State()->OnlineEchoReplicas) >= FCString::Atoi(*P[1]);
	}
	if (P[0] == TEXT("chess_frames"))
	{
		auto* Arena = DriverArena(Fe);
		return Arena && Arena->State() && Arena->State()->OnlineBoardsApplied >= FCString::Atoi(*P[1]);
	}
	// AUD-add1f97: an unknown or malformed condition is no success; the wait times out and fails its step.
	UE_LOG(LogTemp, Warning, TEXT("EINetDriver: unknown wait condition '%s'"), P.IsEmpty() ? TEXT("") : *P[0]);
	return false;
}
bool Do(UEICoopFrontend* Fe, const FString& Cmd, const FString& Rest, FJsonObject& Report, FString& Result)
{
	UGameInstance* Instance = Fe->GetGameInstance();
	auto* Lmp = Instance->GetSubsystem<UEILmpSubsystem>();
	auto* Chess = Instance->GetSubsystem<UEIArenaOnline>();
	auto* Mode = DriverPlay(Fe);
	if (Cmd == TEXT("defeat"))
	{
		if (!DefeatCommand(Fe, Rest, Report)) Result = TEXT("defeat fixture step failed: ") + Rest;
		return true;
	}
	if (Cmd == TEXT("lmprevive"))
	{
		if (!LmpRevivalCommand(Fe, Rest, Report)) Result = TEXT("LMP revival fixture step failed: ") + Rest;
		return true;
	}
	if (Cmd == TEXT("fallenhost"))
	{
		if (!FallenTravelCommand(Fe, Rest, Report)) Result = TEXT("fallen-host travel fixture step failed: ") + Rest;
		return true;
	}
	if (Cmd == TEXT("checkpointbody"))
	{
		if (!CheckpointBodyCommand(Fe, Rest, Report)) Result = TEXT("checkpoint body fixture step failed: ") + Rest;
		return true;
	}
	if (Cmd == TEXT("reconnect"))
	{
		if (!ReconnectCommand(Fe, Rest, Report)) Result = TEXT("reconnect fixture step failed: ") + Rest;
		return true;
	}
	if (Cmd == TEXT("exportscene"))
	{
		FString Error;
		if (!ExportSceneCommand(Fe, Rest, Report, Error))
			Result = Error.IsEmpty() ? TEXT("same-zone export fixture step failed") : Error;
		return true;
	}
	if (Cmd == TEXT("exportquest"))
	{
		FString Error;
		if (!ExportQuestCommand(Fe, Rest, Report, Error))
			Result = Error.IsEmpty() ? TEXT("quest export fixture step failed") : Error;
		return true;
	}
	if (Cmd == TEXT("questswap"))
	{
		if (!QuestSwapCommand(Instance->GetWorld(), Rest, Report)) Result = TEXT("quest swap fixture step failed");
		return true;
	}
	// "lmp_quests open": the quest screen as Tab opens it; "lmp_quests <label>": what it shows, as <label>_quests_*,
	// then it closes (GitHub #189: no map, only a map, or no screen at the base).
	if (Cmd == TEXT("lmp_quests"))
	{
		// The same journal belongs to the local game mode or the guest controller.
		auto* GuestPC = Mode ? nullptr : Cast<AEICoopSessionPlayerController>(Instance->GetFirstLocalPlayerController());
		if (!Mode && !GuestPC) {Result = TEXT("no play mode");}
		else if (Rest == TEXT("open"))
		{
			if (Mode) Mode->OpenQuests();
			else GuestPC->GuestOpenQuests();
		}
		else
		{
			const TSharedPtr<SEIZoneObjectives> O = Mode ? Mode->Objectives : GuestPC->GuestObjectives();
			const bool bUp = O.IsValid() && O->IsUp();
			Report.SetBoolField(Rest + TEXT("_quests_up"), bUp);
			Report.SetStringField(Rest + TEXT("_quests_zone"), bUp ? O->Zone : FString());
			Report.SetStringField(Rest + TEXT("_quests_title"), bUp ? O->Title : FString());
			Report.SetBoolField(Rest + TEXT("_quests_picture"), bUp && O->HasPicture());
			Report.SetStringField(Rest + TEXT("_quests_rows"), bUp ? FString::Join(O->Quests, TEXT(",")) : FString());
			if (Mode) Report.SetStringField(Rest + TEXT("_quests_log"), Mode->ObjectivesLog.Right(160));
			if (bUp)
			{
				if (O->Quests.IsValidIndex(O->Sel))
					if (auto* LocalScript = UEIScriptSubsystem::Get(Instance))
					{
						const auto& Doc = LocalScript->QuestDoc(TCHAR_TO_UTF8(*O->Quests[O->Sel]));
						Report.SetStringField(Rest + TEXT("_quests_name"), UTF8_TO_TCHAR(Doc.title.c_str()));
						Report.SetStringField(Rest + TEXT("_quests_body"), UTF8_TO_TCHAR(Doc.text.c_str()));
					}
				O->Close();
				if (O->OnBack) O->OnBack();
			}
		}
		return true;
	}
	if (Cmd == TEXT("lmp_report"))
	{
		if (const auto* ExitSession = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr) ExitSession->GuestFields(Report);
		auto* GS = Mode ? Mode->GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
		auto* Script = Mode ? UEIScriptSubsystem::Get(Mode) : nullptr;
		Report.SetStringField(Rest + TEXT("_zone"), Mode ? Mode->CurrentZone : Fe->CurrentGuestZone());
		if (Mode)
		{
			Report.SetStringField(Rest + TEXT("_map"), Mode->LoadedMapName());
			if (const auto* Hero = AEIPlayGameMode::MainHero(Mode))
			{
				Report.SetNumberField(Rest + TEXT("_hero_x"), Hero->GetActorLocation().X);
				Report.SetNumberField(Rest + TEXT("_hero_y"), Hero->GetActorLocation().Y);
			}
			Report.SetNumberField(Rest + TEXT("_loads_refused"), Mode->LoadsRefusedCount());
			Report.SetNumberField(Rest + TEXT("_load_requests"), Mode->LoadRequestCount());
			Report.SetStringField(Rest + TEXT("_mob"), Mode->LoadedMobName());
		}
		Report.SetStringField(Rest + TEXT("_quest"), Lmp ? (Lmp->Cycle.quest.empty() ? Lmp->KnownQuest : FString(UTF8_TO_TCHAR(Lmp->Cycle.quest.c_str()))) : FString());
		Report.SetStringField(Rest + TEXT("_said"), Lmp ? Lmp->LastSaid : FString());
		Report.SetNumberField(Rest + TEXT("_taken"), Lmp ? Lmp->QuestsTaken : 0);
		Report.SetNumberField(Rest + TEXT("_completed"), Lmp ? Lmp->QuestsCompleted : 0);
		Report.SetNumberField(Rest + TEXT("_tolls"), Lmp ? Lmp->Tolls : 0);
		// PAR-81ec90a: heroes got up after a death in the zone, and how far each player's hero stands from the zone's
		// first exit (where OnLeaderDied redeploys it); -1 without a spot or a hero.
		Report.SetNumberField(Rest + TEXT("_leader_respawns"), Lmp ? Lmp->LeaderRespawns : 0);
		if (FVector Spot; Mode && Lmp && Lmp->Active() && EILmpWorlds::DeploySpot(*Mode, 1, Spot))
		{
			const AEIUnit* HostHero = Mode->Party.IsEmpty() ? nullptr : Mode->Party[0].Get();
			Report.SetNumberField(Rest + TEXT("_hero_from_exit"), HostHero ? FVector::Dist2D(HostHero->GetActorLocation(), Spot) / 100.0 : -1.0);
			const auto* Seats = UEICoopSessionSubsystem::Get(Mode);
			const AEIUnit* First = Seats && !Seats->GuestHeroes().IsEmpty() ? Seats->GuestHeroes()[0] : nullptr;
			Report.SetNumberField(Rest + TEXT("_guest_from_exit"), First ? FVector::Dist2D(First->GetActorLocation(), Spot) / 100.0 : -1.0);
		}
		Report.SetNumberField(Rest + TEXT("_sent"), Lmp ? Lmp->PartiesSent : 0);
		Report.SetNumberField(Rest + TEXT("_saved"), Lmp ? Lmp->PartiesSaved : 0);
		Report.SetBoolField(Rest + TEXT("_away"), Lmp && Lmp->IsAway());
		Report.SetNumberField(Rest + TEXT("_away_sent"), Lmp ? Lmp->AwaySent : 0);
		Report.SetNumberField(Rest + TEXT("_away_begun"), Lmp ? Lmp->AwayBegun : 0);
		Report.SetNumberField(Rest + TEXT("_rejoins"), Lmp ? Lmp->Rejoins : 0);
		Report.SetNumberField(Rest + TEXT("_host_refused"), Lmp ? Lmp->HostLeavesRefused : 0);
		// The guest heroes in this world, and those whose players are still connected (HostDeparture).
		if (const auto* Heroes = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr)
		{
			Report.SetNumberField(Rest + TEXT("_guest_heroes"), Heroes->GuestHeroes().Num());
			Report.SetNumberField(Rest + TEXT("_connected_guests"), Heroes->ConnectedGuestHeroes().Num());
			// PAR-94b7f79: the first guest's purse, and the last hand-in's gold (each player's share and in all).
			if (Lmp && !Heroes->GuestHeroes().IsEmpty()) Report.SetNumberField(Rest + TEXT("_guest_purse"), Lmp->PurseOf(Heroes->HeroOwner(Heroes->GuestHeroes()[0])));
			if (Lmp) Report.SetNumberField(Rest + TEXT("_handin_share"), Lmp->LastHandInShare);
			if (Lmp) Report.SetNumberField(Rest + TEXT("_handin_whole"), Lmp->LastHandInWhole);
			if (Lmp) Report.SetNumberField(Rest + TEXT("_handin_exp_share"), Lmp->LastHandInExpShare);
			if (Lmp) Report.SetNumberField(Rest + TEXT("_handin_exp_whole"), Lmp->LastHandInExpWhole);
		}
		Report.SetBoolField(Rest + TEXT("_local_only"), Fe->LocalOnly());
		Report.SetNumberField(Rest + TEXT("_direct_trips"), Fe->DirectAwayTrips);
		if (GS) Report.SetNumberField(Rest + TEXT("_money"), GS->Money);
		if (Script) Report.SetNumberField(Rest + TEXT("_exit"), Script->Var(ei::lmp::GameZoneVar));
		// The taken quest's own state (GitHub #205): its q.* vars, the side-quest record and the script's completions.
		if (const FString Q = Lmp ? (Lmp->Cycle.quest.empty() ? Lmp->KnownQuest : FString(UTF8_TO_TCHAR(Lmp->Cycle.quest.c_str()))).ToLower() : FString(); !Q.IsEmpty())
		{
			if (Script)
			{
				const std::string Key = "q." + std::string(TCHAR_TO_UTF8(*Q)) + "." + std::string(TCHAR_TO_UTF8(*Q));
				Report.SetNumberField(Rest + TEXT("_qvar"), Script->Var(Key));
				Report.SetNumberField(Rest + TEXT("_qvar1"), Script->Var(Key + ".1"));
				Report.SetStringField(Rest + TEXT("_script_quest"), Script->SideQuestId);
				Report.SetBoolField(Rest + TEXT("_script_quest_done"), Script->bSideQuestDone);
				Report.SetNumberField(Rest + TEXT("_script_completions"), Script->QuestsCompleted);
				// PAR-2939828: the experience quest completions paid, and this quest's own (quest.reg [quest] exp).
				Report.SetNumberField(Rest + TEXT("_quest_exp_paid"), Script->QuestExperience);
				float ObjExp = 0.0f, ObjMoney = 0.0f;
				EISideQuests::ObjectiveReward(Mode, Q, ObjExp, ObjMoney);
				Report.SetNumberField(Rest + TEXT("_objective_exp"), ObjExp);
			}
			const auto* Campaign = Mode ? UEICampaignSubsystem::Get(Mode) : nullptr;
			const FString* State = Campaign ? Campaign->SideQuests.Find(Q) : nullptr;
			Report.SetStringField(Rest + TEXT("_quest_state"), State ? *State : FString());
		}
		if (Mode)
		{
			int32 Alive = 0;
			for (const AEIUnit* U : Mode->Units) Alive += U && !U->bPlayerUnit && U->IsAlive() ? 1 : 0;
			Report.SetNumberField(Rest + TEXT("_monsters_alive"), Alive);
		}
		// Each speaker's conversations in the order the list shows them (GitHub #190), "unit: key, key | ...".
		if (const auto* Briefings = Mode ? UEIBriefingSubsystem::Get(Mode) : nullptr)
		{
			TArray<FString> Speakers;
			for (const AEIUnit* U : Mode->Units)
			{
				TArray<FString> Keys;
				for (const auto& T : Briefings->Topics(U)) Keys.Add(T.Key);
				if (!Keys.IsEmpty()) Speakers.Add(U->MobName + TEXT(": ") + FString::Join(Keys, TEXT(", ")));
			}
			Report.SetStringField(Rest + TEXT("_topics"), FString::Join(Speakers, TEXT(" | ")));
			// The base trader's record as the camp uses it, "id:items:spells:buy rate" (GitHub #188, #192).
			const UEICampSubsystem* Camp = UEICampSubsystem::Get(Mode);
			TArray<FString> Shops;
			for (const FString& Speaker : Speakers)
			{
				FString Head, Id;
				if (!Speaker.Split(TEXT(".constr_"), &Head, &Id) || !Camp) continue;
				const int32 N = FCString::Atoi(*Id);
				const ei::shops::Edition E = Camp->ShopEdition();
				Shops.Add(FString::Printf(TEXT("%d:%d:%d:%.2f"), N, ei::shops::sellsItems(N, E) ? 1 : 0, ei::shops::sellsSpells(N, E) ? 1 : 0,
					ei::shops::coef(N, E)[ei::shops::Buy]));
			}
			Report.SetStringField(Rest + TEXT("_shop"), FString::Join(Shops, TEXT(" ")));
			Report.SetNumberField(Rest + TEXT("_shop_edition"), Camp ? int32(Camp->ShopEdition()) : -1);
		}
		if (const auto* Map = Mode ? Mode->Map.Get() : AEIMapActor::Find(Instance->GetWorld()))
		{
			const double* Merged = Map->Stats.Find(TEXT("side_quest_merged"));
			const double* MergedUnits = Map->Stats.Find(TEXT("side_quest_units"));
			Report.SetNumberField(Rest + TEXT("_merged"), Merged ? *Merged : -1);
			Report.SetNumberField(Rest + TEXT("_merged_units"), MergedUnits ? *MergedUnits : -1);
		}
		if (AEIUnit* Hero = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr)
		{
			Report.SetStringField(Rest + TEXT("_hero"), Hero->Prototype);
			Report.SetStringField(Rest + TEXT("_hero_name"), Hero->DisplayName);
			Report.SetNumberField(Rest + TEXT("_hero_xp"), Hero->TotalExperience);
			Report.SetNumberField(Rest + TEXT("_hero_hp"), Hero->HP);
		}
		if (const auto* Session = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr)
			for (AEIUnit* Guest : Session->GuestHeroes())
				if (Guest)
				{
					Report.SetStringField(Rest + TEXT("_guest"), Guest->Prototype);
					Report.SetStringField(Rest + TEXT("_guest_name"), Guest->DisplayName);
					Report.SetNumberField(Rest + TEXT("_guest_xp"), Guest->TotalExperience);
					Report.SetNumberField(Rest + TEXT("_guest_money"), Lmp ? Lmp->PurseOf(Session->HeroOwner(Guest)) : -1);
				}
		ei::lmp::Character C;
		if (Lmp && Lmp->SelectedCharacter(C))
		{
			Report.SetNumberField(Rest + TEXT("_file_money"), C.money);
			Report.SetNumberField(Rest + TEXT("_file_xp"), C.expTotal);
		}
		return true;
	}
	if (Cmd == TEXT("lmp_talk"))
	{
		// The topic as a player's click on its giver reaches it: the same conversation,
		// its pages played to the end through the dialog's own Skip.
		auto* Briefings = Mode ? UEIBriefingSubsystem::Get(Mode) : nullptr;
		if (!Briefings) {Result = TEXT("no briefings");return true;}
		for (AEIUnit* U : Mode->Units)
			for (const auto& T : Briefings->Topics(U))
				if (Lmp && DriverQuestTopic(*Lmp, T.Key, Rest))
				{
					Report.SetStringField(TEXT("last_topic"), T.Key);
					Report.SetStringField(TEXT("last_topic_title"), T.Value);
					// The giver's list, then this row: Interact and PickTopic, as a click does.
					const auto Rows = Briefings->Topics(U);
					int32 Row = 0;
					for (int32 I = 0; I < Rows.Num(); ++I) if (Rows[I].Key == T.Key) Row = I;
					if (!Briefings->Interact(U) || !Briefings->Box()) {Result = TEXT("no list");return true;}
					Briefings->Box()->PickTopic(Row);
					return true;
				}
		Result = TEXT("no topic");
		return true;
	}
	if (Cmd == TEXT("lmp_walk_exit"))
	{
		// The hero walks to the zone's first exit; the controller's own exit check leaves.
		auto* Day = Mode ? UEIDaylightSubsystem::Get(Mode) : nullptr;
		AEIUnit* Hero = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr;
		auto* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
		if (!Day || !AI || Day->Zone.exits.empty()) {Result = TEXT("no exit");return true;}
		const auto& Exit = Day->Zone.exits[0];
		const FVector2D Centre = Exit.hasRemove ? FVector2D((Exit.removeRect[0] + Exit.removeRect[2]) * 0.5, (Exit.removeRect[1] + Exit.removeRect[3]) * 0.5) : FVector2D((Exit.x0 + Exit.x1) * 0.5, (Exit.y0 + Exit.y1) * 0.5);
		Report.SetStringField(TEXT("exit_to"), UTF8_TO_TCHAR(Day->Zone.exits[0].to.c_str()));
		AI->OrderMove(FVector(Centre.X * 100, -Centre.Y * 100, Hero->GetActorLocation().Z), true);
		return true;
	}
	if (Cmd == TEXT("lmp_leave"))
	{
		// Fallback when no walkable route: the exit's own record through LeaveToZone.
		auto* Day = Mode ? UEIDaylightSubsystem::Get(Mode) : nullptr;
		if (!Day || Day->Zone.exits.empty()) {Result = TEXT("no exit");return true;}
		Mode->LeaveToZone(UTF8_TO_TCHAR(Day->Zone.exits[0].to.c_str()), Day->Zone.exits[0].toExit);
		return true;
	}
	if (Cmd == TEXT("lmp_leave_if_still"))
	{
		// Says in the report whether the walk itself left the base.
		auto* Day = Mode ? UEIDaylightSubsystem::Get(Mode) : nullptr;
		const bool bStill = Mode && !Mode->HasPendingTravel() && !Mode->GetWorld()->IsInSeamlessTravel() && Lmp && Mode->CurrentZone == Lmp->LastBase;
		Report.SetBoolField(TEXT("walked_out"), !bStill);
		if (bStill && Day && !Day->Zone.exits.empty()) Mode->LeaveToZone(UTF8_TO_TCHAR(Day->Zone.exits[0].to.c_str()), Day->Zone.exits[0].toExit);
		return true;
	}
	if (Cmd == TEXT("lmp_note_moved")) return true;
	if (Cmd == TEXT("lmp_finish"))
	{
		// A shortcut, used when the script has not finished by itself: QuestComplete's own path.
		const FString Quest = Lmp ? FString(UTF8_TO_TCHAR(Lmp->Cycle.quest.c_str())) : FString();
		if (Quest.IsEmpty() || !Mode) {Result = TEXT("no quest");return true;}
		const auto* Campaign = UEICampaignSubsystem::Get(Mode);
		const FString* State = Campaign ? Campaign->SideQuests.Find(Quest) : nullptr;
		Report.SetBoolField(TEXT("script_finished_quest"), State && *State == TEXT("done"));
		EISideQuests::Finish(Mode, Quest);
		return true;
	}
	if (Cmd == TEXT("lmp_kill_monsters"))
	{
		// A shortcut for fighting: every hostile here dies, so a killing quest's own script can finish.
		int32 Killed = 0;
		if (Mode)
			for (AEIUnit* U : TArray<AEIUnit*>(Mode->Units))
				if (U && !U->bPlayerUnit && U->IsAlive() && U->Side != 0) {U->Kill(ei::anim::BlowSide::Front);++Killed;}
		Report.SetNumberField(TEXT("killed_monsters"), Killed);
		return true;
	}
	if (Cmd == TEXT("lmp_kill_hero"))
	{
		// A shortcut for dying: the toll at the next zone change is what is under test.
		if (AEIUnit* Hero = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr) Hero->Kill(ei::anim::BlowSide::Front);
		return true;
	}
	if (Cmd == TEXT("lmphits"))
	{
		// PAR-ab8744c: TakeDamage's 553f40 rule on the authority. The host's hero and the guest's hero strike each
		// other (a blow and a spell's damage, the other player's hero named as the source); a monster's blow is the
		// control. Each strike reports the health it took; the health is put back after every strike.
		const auto* Session = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr;
		AEIUnit* Host = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr;
		AEIUnit* Guest = nullptr;
		if (Session) for (AEIUnit* G : Session->GuestHeroes()) Guest = Guest ? Guest : G;
		AEIUnit* Monster = nullptr;
		if (Mode) for (AEIUnit* U : Mode->Units) if (U && U->IsAlive() && !U->bPlayerUnit && !Monster) Monster = U;
		if (!Host || !Guest || !Host->IsAlive() || !Guest->IsAlive()) {Result = TEXT("lmphits: both heroes alive");return true;}
		Report.SetNumberField(TEXT("lmphits_host_player"), double(EILmp::HumanPlayerOf(*Host)));
		Report.SetNumberField(TEXT("lmphits_guest_player"), double(EILmp::HumanPlayerOf(*Guest)));
		Report.SetBoolField(TEXT("lmphits_lmp"), EILmp::Active(Mode));
		Report.SetBoolField(TEXT("lmphits_monster"), Monster != nullptr);
		const auto Strike = [&Report](const TCHAR* Key, AEIUnit* Victim, AEIUnit* Source, bool bSpell)
		{
			const float Before = Victim->HP;
			const auto BodyBefore = Victim->Body; // Each strike starts with the same limb health.
			if (bSpell)
			{
				FEISpellDamageEvent Event;
				Victim->TakeDamage(5.0f, Event, Source ? Source->GetController() : nullptr, Source);
			}
			else Victim->TakeDamage(5.0f, FDamageEvent(), Source ? Source->GetController() : nullptr, Source);
			Report.SetNumberField(Key, double(Before - Victim->HP));
			if (Victim->IsAlive()) { Victim->Body = BodyBefore; Victim->HP = Before; }
		};
		Strike(TEXT("lmphits_guest_by_host_blow"), Guest, Host, false);
		Strike(TEXT("lmphits_guest_by_host_spell"), Guest, Host, true);
		Strike(TEXT("lmphits_host_by_guest_blow"), Host, Guest, false);
		Strike(TEXT("lmphits_host_by_guest_spell"), Host, Guest, true);
		Strike(TEXT("lmphits_guest_unsourced"), Guest, nullptr, false);
		if (Monster) Strike(TEXT("lmphits_guest_by_monster"), Guest, Monster, false);
		if (Monster) Strike(TEXT("lmphits_monster_by_host"), Monster, Host, false);
		return true;
	}
	if (Cmd == TEXT("lmp_kill_guest"))
	{
		if (const auto* Session = Mode ? UEICoopSessionSubsystem::Get(Mode) : nullptr)
			for (AEIUnit* Guest : Session->GuestHeroes()) if (Guest) Guest->Kill(ei::anim::BlowSide::Front);
		return true;
	}
	if (Cmd == TEXT("chess_hover_probe"))
	{
		auto* Arena = DriverArena(Fe);
		auto* Client = Arena ? Arena->GetWorld()->GetGameViewport() : nullptr;
		auto Screen = Arena && Arena->State() ? Arena->State()->Screen : nullptr;
		if (!Screen || !Client || !Client->GetGameViewportWidget()) { Result = TEXT("arena viewport unavailable"); return true; }
		if (Rest == TEXT("away")) { Screen->SetTestPointer(FVector2D(-10000, -10000)); return true; }
		TOptional<FVector2D> Point;
		if (Rest == TEXT("creature"))
		{
			FVector2D Pixel, Size;
			Client->GetViewportSize(Size);
			if (Size.X > 0 && Size.Y > 0 && TargetChessUnit(Arena, true, Report, true, &Pixel))
			{
				const auto& Geometry = Client->GetGameViewportWidget()->GetCachedGeometry();
				Point = Geometry.LocalToAbsolute(Pixel * (Geometry.GetLocalSize() / Size));
			}
		}
		else Point = Screen->WidgetCentre(Rest);
		if (!Point.IsSet() && Rest != TEXT("creature"))
		{
			// CL-675: a host tick rebuilds the guest's HUD buttons, and a new button has no
			// centre until it is painted. Wait for that paint, as chess_click does, then probe.
			// Report is GDriver's report, which lives for the process.
			UE_LOG(LogTemp, Display, TEXT("EICoopMenuDriver: chess_hover_probe %s -> not laid out yet; retrying until painted"), *Rest);
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[WeakFe = TWeakObjectPtr<UEICoopFrontend>(Fe), Key = Rest, Out = &Report, Frames = 0](float) mutable
				{
					if (!WeakFe.IsValid()) return false;
					auto* LiveArena = DriverArena(WeakFe.Get());
					auto LiveScreen = LiveArena && LiveArena->State() ? LiveArena->State()->Screen : nullptr;
					if (LiveScreen && LiveScreen->WidgetCentre(Key).IsSet())
					{
						FString Ignored;
						Do(WeakFe.Get(), TEXT("chess_hover_probe"), Key, *Out, Ignored);
						return false;
					}
					if (++Frames < 60) return true;
					UE_LOG(LogTemp, Display, TEXT("EICoopMenuDriver: chess_hover_probe %s -> hover target unavailable"), *Key);
					return false;
				}));
			return true;
		}
		if (!Point.IsSet()) { Result = TEXT("hover target unavailable"); return true; }
		auto Sample = MakeShared<FJsonObject>();
		const auto GeometryFrame = [](SEIArenaScreen& Hud)
		{
			FJsonObject Fields;
			Hud.Fields(Fields);
			auto Frame = MakeShared<FJsonObject>();
			Frame->SetArrayField(TEXT("arena_panels"), Fields.GetArrayField(TEXT("arena_panels")));
			Frame->SetNumberField(TEXT("probe_frame"), double(GFrameCounter));
			return Frame;
		};
		Sample->SetObjectField(TEXT("before"), GeometryFrame(*Screen));
		Report.SetObjectField(TEXT("hover_") + Rest, Sample);
		Screen->SetTestPointer(Point.GetValue());
		const FString Panel = Rest == TEXT("creature") ? TEXT("rail") : Rest == TEXT("refresh") ? TEXT("tooltip") : TEXT("");
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Weak = TWeakPtr<SEIArenaScreen>(Screen), Sample, GeometryFrame, Panel, VisibleFrames = 0,
				Frames = TArray<TSharedPtr<FJsonValue>>{}](float) mutable
			{
				auto Live = Weak.Pin();
				if (!Live) return false;
				auto Frame = GeometryFrame(*Live);
				Frames.Add(MakeShared<FJsonValueObject>(Frame));
				for (const auto& Value : Frame->GetArrayField(TEXT("arena_panels")))
				{
					const auto& Row = Value->AsObject();
					if (Row->GetStringField(TEXT("key")) == Panel && Row->GetBoolField(TEXT("measured"))) ++VisibleFrames;
				}
				// The hover delay runs in seconds. At high frame rates the first 30 frames can all be hidden.
				if (Frames.Num() < 30 || (!Panel.IsEmpty() && VisibleFrames < 12 && Frames.Num() < 500)) return true;
				Sample->SetArrayField(TEXT("frames"), Frames);
				return false;
			}));
		return true;
	}
	if (Cmd == TEXT("chess_press_unit"))
	{
		if (!TargetChessUnit(DriverArena(Fe), Rest != TEXT("bench"), Report, Rest == TEXT("watched"))) Result = TEXT("no Autochess fighter to click");
		return true;
	}
	if (Cmd == TEXT("chess_press_cell"))
	{
		TArray<FString> XY;
		Rest.ParseIntoArrayWS(XY);
		auto* Arena = DriverArena(Fe);
		const ei::arena::Point Local{XY.Num() > 0 ? FCString::Atod(*XY[0]) : 22.0, XY.Num() > 1 ? FCString::Atod(*XY[1]) : 32.0};
		const auto W = ei::arena::boardWorld(0, Local);
		if (!Arena || !PressChessWorld(Arena->GetWorld(), FVector(W.x * 100.0, -W.y * 100.0, 0.0), Report)) Result = TEXT("Autochess cell not clickable");
		return true;
	}
	if (Cmd == TEXT("chess_click"))
	{
		FString Why;
		const FString Field = TEXT("chess_clicked_") + Rest;
		const bool bClicked = ClickChessButton(Fe, Rest, &Why);
		Report.SetBoolField(Field, bClicked);
		if (bClicked) return true;
		// CL-675: a host tick rebuilds the guest's arena HUD (SEIArenaScreen::RefreshFromTick), and its new buttons have
		// no geometry and no hit-test entry until their first paint. A click in that gap found "no enabled, laid-out
		// button" although the button was there a frame before and the next paint shows it. A player clicks what was
		// painted; the driver now does the same, retrying each frame until the button is painted and takes the click
		// (at most ClickRetryFrames). The run's report lives as long as the process (GDriver).
		constexpr int32 ClickRetryFrames = 60;
		UE_LOG(LogTemp, Display, TEXT("EICoopMenuDriver: chess_click %s -> not clickable yet (%s); retrying until painted"), *Rest, *Why);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[WeakFe = TWeakObjectPtr<UEICoopFrontend>(Fe), Key = Rest, Field, Out = &Report, Frames = 0](float) mutable
			{
				if (!WeakFe.IsValid()) return false;
				FString Last;
				if (ClickChessButton(WeakFe.Get(), Key, &Last))
				{
					Out->SetBoolField(Field, true);
					Out->SetNumberField(Field + TEXT("_retries"), Frames + 1);
					UE_LOG(LogTemp, Display, TEXT("EICoopMenuDriver: chess_click %s -> clicked after %d frame(s)"), *Key, Frames + 1);
					return false;
				}
				if (++Frames < ClickRetryFrames) return true;
				UE_LOG(LogTemp, Display, TEXT("EICoopMenuDriver: chess_click %s -> arena button did not handle the click: %s"), *Key, *Last);
				return false;
			}));
		return true;
	}
	if (Cmd == TEXT("chess_seed"))
	{
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->State() || Arena->State()->Mode != 1 || !Arena->State()->bLanding
			|| Arena->OnlineSession() || !Arena->BeginRun(FCString::Atoi64(*Rest), 0, Arena->State()->Commander, FString(), false))
			Result = TEXT("offline Autochess seed failed");
		return true;
	}
	if (Cmd == TEXT("chess_slot"))
	{
		if (!CaptureChessSlot(Rest)) Result = TEXT("offline Autochess slot capture failed");
		return true;
	}
	if (Cmd == TEXT("chess_open_landing"))
	{
		UWorld* World = Instance->GetWorld();
		if (!World || !World->GetAuthGameMode<AEIMenuGameMode>()) Result = TEXT("main menu not reached");
		else UGameplayStatics::OpenLevel(World, FName(*World->GetOutermost()->GetName()), true, TEXT("game=arena?EIArenaMode=1"));
		return true;
	}
	if (Cmd == TEXT("chess_save_report"))
	{
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run() || !Arena->State())
		{
			Result = TEXT("no Autochess run to inspect");
			return true;
		}
		const auto& State = *Arena->State();
		const auto& Run = *Arena->Run();
		auto Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("seed"), double(Run.runSeed));
		Row->SetNumberField(TEXT("wave"), Run.wave);
		Row->SetNumberField(TEXT("army"), int32(Run.army.size()));
		Row->SetNumberField(TEXT("mode"), State.Mode);
		Row->SetNumberField(TEXT("continues"), State.Continues);
		Row->SetBoolField(TEXT("online"), Arena->OnlineSession());
		Row->SetBoolField(TEXT("guest"), Arena->OnlineGuest());
		Row->SetBoolField(TEXT("landing"), State.bLanding);
		Row->SetBoolField(TEXT("lost"), !State.OnlineClosedText.IsEmpty());
		Row->SetNumberField(TEXT("members"), Chess ? Chess->Members().Num() : 0);
		Report.SetObjectField(TEXT("chess_save_") + Rest, Row);
		return true;
	}
	if (Cmd == TEXT("chess_action"))
	{
		// What the screen's button runs when pressed.
		auto* Arena = DriverArena(Fe);
		if (!Arena) {Result = TEXT("no arena");return true;}
		FString Key, Arg;
		if (!Rest.Split(TEXT(" "), &Key, &Arg)) Key = Rest;
		Arena->Action(Key, Arg.IsEmpty() ? 0 : FCString::Atoi(*Arg));
		return true;
	}
	if (Cmd == TEXT("chess_buy_any"))
	{
		// The first offer this company can pay for.
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run()) {Result = TEXT("no run");return true;}
		const auto& Shop = Arena->Run()->shop;
		for (int32 I = 0; I < int32(Shop.size()); ++I)
			if (Shop[size_t(I)].family >= 0 && Arena->Run()->purchaseError(I).empty())
			{
				Arena->Action(TEXT("buy"), I);
				return true;
			}
		Result = TEXT("no offer");
		return true;
	}
	if (Cmd == TEXT("chess_buy_try"))
	{
		// As chess_buy_any, but having nothing to buy is recorded, no failure.
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run()) {Result = TEXT("no run");return true;}
		const auto& Shop = Arena->Run()->shop;
		int32 Pick = INDEX_NONE;
		for (int32 I = 0; I < int32(Shop.size()) && Pick == INDEX_NONE; ++I)
			if (Shop[size_t(I)].family >= 0 && Arena->Run()->purchaseError(I).empty()) Pick = I;
		Report.SetBoolField(Rest + TEXT("_offered"), Pick != INDEX_NONE);
		if (Pick != INDEX_NONE) Arena->Action(TEXT("buy"), Pick);
		return true;
	}
	if (Cmd == TEXT("chess_hitch_begin")) {GHitches.Begin(Fe);return true;}
	if (Cmd == TEXT("chess_countdown"))
	{
		// "chess_countdown prepare|result" begins; "chess_countdown end NAME" reports.
		FString Name;
		if (!Rest.Split(TEXT(" "), nullptr, &Name)) {if (!GCountdown.Begin(Fe, Rest)) Result = TEXT("not in that stage");return true;}
		GCountdown.End();
		Report.SetNumberField(Name + TEXT("_frames"), GCountdown.Frames);
		Report.SetNumberField(Name + TEXT("_real"), GCountdown.Until - GCountdown.Begun);
		Report.SetNumberField(Name + TEXT("_elapsed"), GCountdown.First - GCountdown.Last);
		Report.SetNumberField(Name + TEXT("_stood"), GCountdown.Longest);
		Report.SetNumberField(Name + TEXT("_left"), GCountdown.Last);
		return true;
	}
	if (Cmd == TEXT("chess_bench"))
	{
		// CL-491: this player's standing creature back to its reserve, as a press on it and on a free reserve slot does.
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run()) {Result = TEXT("no run");return true;}
		int32 Standing = 0, Free = INDEX_NONE;
		for (const auto& E : Arena->Run()->army) if (E.deployed) {Standing = E.uid;break;}
		const auto Slots = Arena->Run()->reserveSlots();
		for (int32 I = int32(Slots.size()) - 1; I >= 0; --I) if (!Slots[size_t(I)]) Free = I;
		if (!Standing || Free == INDEX_NONE) {Result = TEXT("no standing creature or no free slot");return true;}
		Arena->Action(TEXT("select"), Standing);
		Arena->Action(TEXT("reserve"), Free);
		return true;
	}
	if (Cmd == TEXT("chess_hitch_mark")) {GHitches.Marks.Add({FPlatformTime::Seconds()-GHitches.Begun,Rest});return true;}
	if (Cmd == TEXT("chess_hitch_report"))
	{
		// From the begin: the frames, how many were slow and the time they took, and each slow frame in order.
		int32 Over100=0,Over250=0;double Lost=0;float Worst=0;
		for (const auto& F : GHitches.Slow) {Over100+=F.Ms>=100;Over250+=F.Ms>=250;Lost+=F.Ms;Worst=FMath::Max(Worst,F.Ms);}
		Report.SetNumberField(Rest+TEXT("_hitch_frames"),GHitches.Frames);
		Report.SetNumberField(Rest+TEXT("_hitch_seconds"),FPlatformTime::Seconds()-GHitches.Begun);
		Report.SetNumberField(Rest+TEXT("_hitch_over50"),GHitches.Slow.Num());
		Report.SetNumberField(Rest+TEXT("_hitch_over100"),Over100);
		Report.SetNumberField(Rest+TEXT("_hitch_over250"),Over250);
		Report.SetNumberField(Rest+TEXT("_hitch_slow_ms"),Lost);
		Report.SetNumberField(Rest+TEXT("_hitch_worst_ms"),Worst);
		TArray<FString> Rows;
		for (const auto& M : GHitches.Marks) Rows.Add(FString::Printf(TEXT("%.2f MARK %s"),M.Key,*M.Value));
		for (const auto& F : GHitches.Slow) Rows.Add(FString::Printf(TEXT("%.2f %.0f %s"),F.At,F.Ms,*F.What));
		Rows.Sort([](const FString& A,const FString& B){return FCString::Atod(*A)<FCString::Atod(*B);});
		Report.SetStringField(Rest+TEXT("_hitch_rows"),FString::Join(Rows,TEXT("\n")));
		// CL-574: the shader preparation's counters (the Arena's precached fighter and effect materials).
		EIShaderWarmup::Fields(Report);
		return true;
	}
	if (Cmd == TEXT("chess_release_warmup_hold"))
	{
		EIShaderWarmup::ReleaseZoneHold();
		return true;
	}
	if (Cmd == TEXT("chess_retarget_wave"))
	{
		auto* Arena = DriverArena(Fe);
		if (!Arena || Arena->OnlineGuest() || !Arena->Run() || Arena->Run()->stage != "prepare")
		{ Result = TEXT("requires host preparation"); return true; }
		auto& Company = *Arena->Run();
		Company.wave = 2;
		Company.autoDeploy(Company.recruit(0, 0, 1));
		Arena->State()->OnlineDirty = true;
		return true;
	}
	if (Cmd == TEXT("chess_retarget_stage") || Cmd == TEXT("chess_path_sample"))
	{
		auto* Arena = DriverArena(Fe);
		auto* State = Arena ? Arena->State() : nullptr;
		if (!State) { Result = TEXT("arena unavailable"); return true; }
		const auto It = State->Boards.find(State->Watched);
		if (It == State->Boards.end() || !It->second) { Result = TEXT("watched board unavailable"); return true; }
		auto& Board = *It->second;
		if (Cmd == TEXT("chess_retarget_stage"))
		{
			// The authority positions the two neutral opponents. The guest observes the ordinary online fight.
			AEIUnit* Recruit = nullptr;
			TArray<AEIUnit*> Wolves;
			for (const auto& A : Board.Actors)
				if (auto* Unit = A->Unit.Get())
				{
					if (A->View.team == 0) Recruit = Unit;
					else Wolves.Add(Unit);
				}
			if (Arena->OnlineGuest() || !Board.bFighting || !Recruit || Wolves.Num() != 2 || !Board.Map.IsValid())
			{ Result = TEXT("requires a fighting host recruit and two wolves"); return true; }
			ArenaStageMeleeRetarget(Board, *Recruit, *Wolves[0], *Wolves[1]);
			return true;
		}
		auto Sample = MakeShared<FJsonObject>();
		Sample->SetNumberField(TEXT("server_board"), Arena->OnlineServerSeat(State->Watched));
		Sample->SetNumberField(TEXT("local_board"), Board.Player);
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (const auto& A : Board.Actors)
			if (auto* Unit = A->Unit.Get())
			{
				const auto Feet = Unit->FeetLocation();
				const auto Point = ei::arena::boardLocal(Board.Player, {Feet.X / 100, -Feet.Y / 100});
				auto Row = MakeShared<FJsonObject>();
				Row->SetNumberField(TEXT("team"), A->View.team);
				Row->SetNumberField(TEXT("id"), A->View.team ? A->Placement.EnemySlot : A->Placement.Core.uid);
				Row->SetNumberField(TEXT("x"), Point.x);
				Row->SetNumberField(TEXT("y"), Point.y);
				Row->SetBoolField(TEXT("alive"), Unit->IsAlive());
				Row->SetBoolField(TEXT("own_map"), Board.Map.IsValid() && Arena->MapAt(Feet) == Board.Map.Get());
				const auto* Grid = UEIGridNav::Get(Unit);
				FVector2D Logic;
				Row->SetBoolField(TEXT("grid"), Grid && Grid->AppliesTo(Unit) && Grid->LogicSpot(Unit, Logic) && Unit->bGridMotored);
				Rows.Add(MakeShared<FJsonValueObject>(Row));
			}
		Sample->SetArrayField(TEXT("fighters"), Rows);
		Report.SetObjectField(TEXT("path_") + Rest, Sample);
		return true;
	}
	if (Cmd == TEXT("chess_stage_dragon"))
	{
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run() || !Arena->OnlineSession() || Arena->OnlineGuest() || Arena->Run()->stage != "prepare")
		{Result = TEXT("requires an online host in preparation");return true;}
		auto& Company = *Arena->Run();
		const int Uid = Company.recruit(23, 2, 1);
		Company.autoDeploy(Uid);
		if (const auto* Entry = Company.unit(Uid); !Entry || !Entry->deployed) Result = TEXT("dragon did not deploy");
		Arena->State()->OnlineDirty = true;
		return true;
	}
	if (Cmd == TEXT("chess_dragon_report"))
	{
		auto* Arena = DriverArena(Fe);
		auto* Dragon = WatchedFighter(Arena, TEXT("dragonbrownm16"));
		FVector Origin, Mouth;
		int32 Particles = 0;
		if (!Dragon || !Dragon->Figure || !Dragon->Figure->PartBoxPoint(TEXT("hd"), FVector(0,-.25,1), Mouth)
			|| !EIModDriver::CarrierEffect(Dragon, 0x2027, Origin, Particles))
		{Result = TEXT("no charge on the watched dragon");return true;}
		Report.SetNumberField(Rest + TEXT("_mouth_cm"), FVector::Dist(Origin, Mouth));
		Report.SetNumberField(Rest + TEXT("_particles"), Particles);
		Report.SetNumberField(Rest + TEXT("_board"), Arena->OnlineServerSeat(Arena->State()->Watched));
		Report.SetBoolField(Rest + TEXT("_fitted"), Dragon->Figure->HasArenaFit());
		return true;
	}
	if (Cmd == TEXT("chess_eliminate_guest"))
	{
		// Resolve a PvP wave on the authority with the guest one loss from elimination.
		auto* Arena = DriverArena(Fe);
		if (Arena && Arena->OnlineSession() && !Arena->OnlineGuest() && Arena->Run())
		{
			auto* League = static_cast<ei::arena::Tournament*>(Arena->Run());
			for (int32 Player : League->humans)
			{
				if (Player <= 0 || Player >= ei::arena::PlayerCount) continue;
				League->wave = 4;
				League->rivalHealth[Player - 1] = 1;
				League->choosePairings();
				League->stage = "fight";
				for (int32 Seat : League->alivePlayers())
				{
					const int32 Winner = Seat == Player ? 1 : 0;
					if (Seat == 0) League->resolve(Winner, 10, {10, 10}, {2, 2});
					else League->recordBoard(Seat, Winner, {2, 2});
				}
				Arena->State()->OnlineDirty = true;
				return true;
			}
		}
		Result = TEXT("no connected Autochess guest to eliminate");
		return true;
	}
	if (Cmd == TEXT("chess_stage_spirits"))
	{
		// Test only, on the host before a round: each human company fields four spirit families that cast lightning,
		// Woodsfolk seers, Unicorns, Wormheads and Banshees, with the room to deploy them. Its earlier army waits on the bench.
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run() || !Arena->OnlineSession() || Arena->OnlineGuest()) {Result = TEXT("not an online Autochess host");return true;}
		auto* League = static_cast<ei::arena::Tournament*>(Arena->Run());
		int32 Deployed = 0;
		for (int32 Local = 0; Local < ei::arena::PlayerCount; ++Local)
		{
			if (Arena->OnlineName(Local).IsEmpty()) continue;
			ei::arena::Run& Company = League->company(Local);
			if (Company.stage != "prepare") continue;
			Company.training = FMath::Max(Company.training, 6);
			for (auto& E : Company.army) {E.deployed = false;E.benchSlot.reset();}
			for (const int Family : {29, 20, 26, 19})
			{
				const int Uid = Company.recruit(Family, 0, 1);
				Company.autoDeploy(Uid);
				Deployed += Company.unit(Uid) && Company.unit(Uid)->deployed ? 1 : 0;
			}
		}
		Arena->State()->OnlineDirty = true;
		Report.SetNumberField(TEXT("stage_spirits_deployed"), Deployed);
		if (Deployed < 8) Result = TEXT("the spirit armies did not deploy");
		return true;
	}
	if (Cmd == TEXT("chess_strike_spirit"))
	{
		// Test only, on the host in a fight: on each human board one of the company's spirits loses a limb to a blow
		// and dies to a second, through the fighters' own damage path (blood, the thrown limb, spirit aid, the echo).
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run() || !Arena->OnlineSession() || Arena->OnlineGuest()) {Result = TEXT("not an online Autochess host");return true;}
		int32 Severed = 0, Killed = 0;
		for (const auto& Pair : Arena->State()->Boards)
		{
			if (!Pair.second || !Pair.second->bFighting || Arena->OnlineName(Pair.first).IsEmpty()) continue;
			AEIUnit* Victim = nullptr;
			AEIUnit* Foe = nullptr;
			for (const auto& A : Pair.second->Actors)
			{
				AEIUnit* U = A->Unit.Get();
				if (!U || !U->IsAlive()) continue;
				const int Family = A->Placement.Core.family;
				const std::vector<std::string> Traits = Family >= 0 ? ei::arena::traits(Family) : std::vector<std::string>{};
				const bool bSpirit = !A->bOnlineEcho && !U->Body.empty && std::find(Traits.begin(), Traits.end(), "spirit") != Traits.end();
				if (A->Placement.Core.team == 0 && bSpirit && !Victim) Victim = U;
				else if (A->Placement.Core.team != 0 && !Foe) Foe = U;
			}
			if (!Victim || !Foe) continue;
			int32 Limb = -1;
			for (int32 I = 0; I < int32(Victim->Body.parts.size()); ++I)
				if ((Victim->Body.parts[size_t(I)].type == 2 || Victim->Body.parts[size_t(I)].type == 3) && Victim->Body.parts[size_t(I)].state >= 2) {Limb = I;break;}
			if (Limb >= 0)
			{
				FEIHitDamageEvent Blow;
				Blow.HitInfo.Item = Limb;
				Blow.HitInfo.Location = Victim->GetActorLocation();
				Blow.ShotDirection = (Victim->GetActorLocation() - Foe->GetActorLocation()).GetSafeNormal();
				Victim->TakeDamage(Victim->Body.parts[size_t(Limb)].max * 40.0f + 1000.0f, Blow, Foe->GetController(), Foe);
				Severed += (ei::play::severedMask(Victim->Body) >> Limb) & 1;
			}
			if (Victim->IsAlive()) Victim->TakeDamage(FMath::Max(Victim->Stats.MaxHP, 1.0f) * 4.0f, FDamageEvent(), Foe->GetController(), Foe);
			Killed += Victim->IsAlive() ? 0 : 1;
		}
		Report.SetNumberField(TEXT("strike_severed"), Severed);
		Report.SetNumberField(TEXT("strike_killed"), Killed);
		if (!Killed) Result = TEXT("no spirit was struck down");
		return true;
	}
	if (Cmd == TEXT("chess_watch"))
	{
		auto* Arena = DriverArena(Fe);
		// "overview": every board at once (a guest then receives every board's frames).
		if (Arena) Rest == TEXT("overview") ? Arena->Watch(Arena->State()->Watched, true) : Arena->Watch(FCString::Atoi(*Rest), false);
		return true;
	}
	if (Cmd == TEXT("chess_music_board"))
	{
		auto* Arena = DriverArena(Fe);
		const auto* Music = Arena ? UEIMusicSubsystem::Get(Arena) : nullptr;
		if (!Music || !Arena->State()) { Result = TEXT("no arena music"); return true; }
		auto& State = *Arena->State();
		// Sample both sides of board availability in the same frame, before the round or watched seat changes.
		Report.SetNumberField(TEXT("music_board_present"), Music->ComputeCombatFlag());
		auto Board = State.Boards.extract(State.Watched);
		if (Board.empty()) { Result = TEXT("watched board missing before sample"); return true; }
		Report.SetNumberField(TEXT("music_board_missing"), Music->ComputeCombatFlag());
		State.Boards.insert(std::move(Board));
		return true;
	}
	if (Cmd == TEXT("chess_hud"))
	{
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run() || !Arena->State()->Screen)
		{
			Result = TEXT("no Autochess HUD");
			return true;
		}
		// Records the HUD; false while it has no panel box yet: a panel measured once keeps its
		// last box, so only a HUD that was never laid out reports none. (An open menu hides
		// some panels on purpose, so a missing single panel is no reason to wait.)
		const auto Snapshot = [](AEIArenaGameMode* Live, const FString& Stage, FJsonObject& Out)
		{
			auto Hud = MakeShared<FJsonObject>();
			Live->State()->Screen->Fields(*Hud);
			Hud->SetBoolField(TEXT("ready"), Live->OnlineOwnReady());
			Hud->SetStringField(TEXT("stage"), UTF8_TO_TCHAR(Live->Run()->stage.c_str()));
			Out.SetObjectField(TEXT("chess_hud_") + Stage, Hud);
			return !Hud->GetArrayField(TEXT("arena_panels")).IsEmpty();
		};
		if (!Snapshot(Arena, Rest, Report))
		{
			// CL-675: the guest's HUD can be rebuilt just before this; record it once it is painted.
			// Report is GDriver's report, which lives for the process.
			UE_LOG(LogTemp, Display, TEXT("EICoopMenuDriver: chess_hud %s -> not laid out yet; retrying until painted"), *Rest);
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[WeakFe = TWeakObjectPtr<UEICoopFrontend>(Fe), Stage = Rest, Out = &Report, Snapshot, Frames = 0](float) mutable
				{
					auto* Live = WeakFe.IsValid() ? DriverArena(WeakFe.Get()) : nullptr;
					if (!Live || !Live->Run() || !Live->State()->Screen) return false;
					if (Snapshot(Live, Stage, *Out)) return false;
					return ++Frames < 60;
				}));
		}
		return true;
	}
	if (Cmd == TEXT("chess_force"))
	{
		// Authority only. "chess_force WAVE KIND": round WAVE is fought and settled through resolve (seat 0) and recordBoard
		// (the rest), as chess_eliminate_guest does, with the results KIND names:
		//   mirror  seat 0 draws, the guest wins; the first two computer seats are paired, the second draws, the first wins
		//   host    seat 0 loses its last life, everyone else wins
		//   win     every seat wins (nothing is lost)
		auto* Arena = DriverArena(Fe);
		TArray<FString> Args;
		Rest.ParseIntoArrayWS(Args);
		if (!Arena || !Arena->OnlineSession() || Arena->OnlineGuest() || !Arena->Run() || Args.Num() != 2) { Result = TEXT("chess_force WAVE mirror|host|win on the authority"); return true; }
		auto* League = static_cast<ei::arena::Tournament*>(Arena->Run());
		int32 Guest = 0;
		for (int32 Player : League->humans) if (Player > 0 && Player < ei::arena::PlayerCount) { Guest = Player; break; }
		if (!Guest || League->stage == "fight") { Result = TEXT("no guest company, or a fight is running"); return true; }
		const FString Kind = Args[1];
		League->wave = FCString::Atoi(*Args[0]);
		if (Kind == TEXT("host")) League->lives = 1;
		League->choosePairings();
		std::vector<int> Bots;
		for (int Seat : League->alivePlayers()) if (Seat != 0 && Seat != Guest) Bots.push_back(Seat);
		if (Kind == TEXT("mirror"))
		{
			League->pairings.clear();
			League->pairings.push_back({0, Guest, false});
			if (Bots.size() >= 2) League->pairings.push_back({Bots[0], Bots[1], false});
			Report.SetNumberField(TEXT("force_guest"), Guest);
			Report.SetNumberField(TEXT("force_bot_won"), Bots.size() >= 2 ? Bots[0] : -1);
			Report.SetNumberField(TEXT("force_bot_drew"), Bots.size() >= 2 ? Bots[1] : -1);
		}
		League->stage = "fight";
		for (int Seat : League->alivePlayers())
		{
			int Winner = 0;
			if (Kind == TEXT("mirror")) Winner = Seat == 0 || (Bots.size() >= 2 && Seat == Bots[1]) ? -1 : 0;
			else if (Kind == TEXT("host")) Winner = Seat == 0 ? 1 : 0;
			if (Seat == 0) League->resolve(Winner, 10, {10, 10}, {2, 2});
			else League->recordBoard(Seat, Winner, {2, 2});
		}
		Arena->State()->OnlineDirty = true;
		return true;
	}
	if (Cmd == TEXT("chess_standings"))
	{
		// "chess_standings NAME": the room as this seat reads it: the stage, the header's clock line and its two words, the
		// watched board, and per company the last recap's winner and health lost, health, and the standings' result.
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run() || !Arena->State() || !Arena->State()->Screen) { Result = TEXT("no arena"); return true; }
		const auto* League = static_cast<const ei::arena::Tournament*>(Arena->Run());
		Report.SetStringField(Rest + TEXT("_stage"), UTF8_TO_TCHAR(League->stage.c_str()));
		Report.SetStringField(Rest + TEXT("_clock"), Arena->State()->Screen->ShownClock());
		Report.SetStringField(Rest + TEXT("_first_word"), EIArenaText::T(TEXT("First place")));
		Report.SetStringField(Rest + TEXT("_out_word"), EIArenaText::T(TEXT("Eliminated")));
		Report.SetNumberField(Rest + TEXT("_watched"), Arena->State()->Watched);
		Report.SetNumberField(Rest + TEXT("_alive"), int32(League->alivePlayers().size()));
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (int32 Player = 0; Player < ei::arena::PlayerCount; ++Player)
		{
			const auto& Last = League->company(Player).lastResult;
			auto Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("health"), League->health(Player));
			Row->SetNumberField(TEXT("winner"), Last.get("winner").number(-9));
			Row->SetNumberField(TEXT("lost"), Last.get("health_lost").number(-1));
			Row->SetNumberField(TEXT("standing"), League->standingResult(Player, League->preparingBattle));
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
		Report.SetArrayField(Rest + TEXT("_companies"), Rows);
		return true;
	}
	if (Cmd == TEXT("chess_facts"))
	{
		// What this seat's board shows and allows (the test_chess_facts pair): the phase line, the clock's speed, Undo, and
		// whether the ground under its own first standing creature is refused to another.
		auto* Arena = DriverArena(Fe);
		if (!Arena || !Arena->Run() || !Arena->State() || !Arena->State()->Screen) {Result = TEXT("no arena");return true;}
		auto* League = static_cast<ei::arena::Tournament*>(Arena->Run());
		const auto* St = Arena->State();
		Report.SetStringField(Rest + TEXT("_phase"), St->Screen->ShownPhase());
		Report.SetStringField(Rest + TEXT("_battle_word"), EIArenaText::T(TEXT("Battle")));
		Report.SetNumberField(Rest + TEXT("_last_winner"), League->lastResult.get("winner").number(-9));
		Report.SetNumberField(Rest + TEXT("_speed"), St->Speed);
		Report.SetNumberField(Rest + TEXT("_dilation"), UGameplayStatics::GetGlobalTimeDilation(Arena));
		Report.SetBoolField(Rest + TEXT("_can_undo"), Arena->CanUndo());
		// CL-583: the shared pool as the unit tooltip counts it.
		int32 Families = 0, Least = MAX_int32;
		for (const auto& [Family, Left] : League->poolLeft()) {++Families; Least = FMath::Min(Least, Left);}
		Report.SetNumberField(Rest + TEXT("_pool_families"), Families);
		Report.SetNumberField(Rest + TEXT("_pool_least"), Families ? Least : -1);
		int32 Standing = 0, Refused = 0;
		for (const auto& E : League->army)
			if (E.deployed) {++Standing; Refused += Arena->PlacementTakes(E.point) ? 0 : 1;}
		Report.SetNumberField(Rest + TEXT("_standing"), Standing);
		Report.SetNumberField(Rest + TEXT("_occupied_refused"), Refused);
		int32 Free = 0;
		for (int32 X = 12; X <= 52; X += 2)
			for (int32 Y = 12; Y <= 52; Y += 2) Free += Arena->PlacementTakes(ei::arena::Point{double(X), double(Y)}) ? 1 : 0;
		Report.SetNumberField(Rest + TEXT("_free_points"), Free);
		// The damage list of the watched board, and the company it is shown for.
		double Dealt = 0.0;
		if (const auto* Rows = St->DamageByPlayer.Find(St->Watched))
			for (const auto& Row : *Rows) Dealt += Row.Value;
		Report.SetNumberField(Rest + TEXT("_damage_total"), Dealt);
		Report.SetNumberField(Rest + TEXT("_damage_roster"), int32(St->Screen->DamageArmy().size()));
		return true;
	}
	if (Cmd == TEXT("chess_report"))
	{
		auto* Arena = DriverArena(Fe);
		if (Arena && Arena->Run())
		{
			auto* League = static_cast<ei::arena::Tournament*>(Arena->Run());
			Report.SetStringField(Rest + TEXT("_stage"), UTF8_TO_TCHAR(League->stage.c_str()));
			Report.SetNumberField(Rest + TEXT("_wave"), League->wave);
			Report.SetNumberField(Rest + TEXT("_gold"), League->gold);
			Report.SetNumberField(Rest + TEXT("_level"), League->capacity());
			Report.SetNumberField(Rest + TEXT("_training"), League->training);
			Report.SetNumberField(Rest + TEXT("_army"), int32(League->army.size()));
			// CL-579: the seat still in its online match, or why it left.
			Report.SetBoolField(Rest + TEXT("_online"), bool(Arena->OnlineSession()));
			if (const auto* Closed = Arena->State()) Report.SetStringField(Rest + TEXT("_online_closed"), Closed->OnlineClosedText);
			// CL-215: what gates the seat's world clicks (AEIArenaController::Click).
			if (const auto* St = Arena->State(); St && St->Screen)
			{
				Report.SetBoolField(Rest + TEXT("_world_input"), St->Screen->AllowsWorldInput());
				Report.SetBoolField(Rest + TEXT("_camera_input"), St->Screen->AllowsCameraInput());
				Report.SetBoolField(Rest + TEXT("_paused"), St->bPaused);
				Report.SetBoolField(Rest + TEXT("_world_paused"), Arena->GetWorld()->IsPaused());
				Report.SetBoolField(Rest + TEXT("_shader_warmup"), EIShaderWarmup::Active());
				Report.SetNumberField(Rest + TEXT("_world_seconds"), Arena->GetWorld()->GetTimeSeconds());
				Report.SetNumberField(Rest + TEXT("_real_seconds"), Arena->GetWorld()->GetRealTimeSeconds());
				Report.SetBoolField(Rest + TEXT("_menu"), St->bMenu);
				Report.SetNumberField(Rest + TEXT("_modal"), St->Screen->Modal);
				Report.SetNumberField(Rest + TEXT("_watched"), St->Watched);
				Report.SetNumberField(Rest + TEXT("_selected_player"), St->SelectedPlayer);
				const TSharedPtr<SWidget> Focus = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetKeyboardFocusedWidget() : nullptr;
				Report.SetStringField(Rest + TEXT("_focus"), Focus ? Focus->GetTypeAsString() : FString());
				// A real click reaches the controller only through the game viewport client.
				if (UGameViewportClient* Client = Arena->GetWorld()->GetGameViewport())
				{
					Report.SetBoolField(Rest + TEXT("_viewport_ignores_input"), Client->IgnoreInput());
					Report.SetNumberField(Rest + TEXT("_viewport_capture"), int32(Client->GetMouseCaptureMode()));
				}
				if (APlayerController* PC = Arena->GetWorld()->GetFirstPlayerController())
					Report.SetStringField(Rest + TEXT("_controller"), PC->GetClass()->GetName());
			}
			Report.SetNumberField(Rest + TEXT("_items"), int32(League->items.size()));
			if (League->pendingItems.size() > 1) Report.SetStringField(Rest + TEXT("_offered_item"), UTF8_TO_TCHAR(League->pendingItems[1].c_str()));
			for (const auto& Item : League->items)
				if (Item.uid == Arena->State()->PickedItem) Report.SetStringField(Rest + TEXT("_held_item"), UTF8_TO_TCHAR(Item.kind.c_str()));
			Report.SetNumberField(Rest + TEXT("_lives"), League->lives);
			Report.SetNumberField(Rest + TEXT("_frames_applied"), Arena->State()->OnlineBoardsApplied);
			Report.SetNumberField(Rest + TEXT("_events_sent"), Arena->State()->OnlineEventsSent);
			Report.SetNumberField(Rest + TEXT("_events_shown"), Arena->State()->OnlineEventsShown);
			Report.SetNumberField(Rest + TEXT("_captured"), Arena->State()->OnlineCaptured);
			Report.SetNumberField(Rest + TEXT("_capture_dropped"), Arena->State()->OnlineCaptureDropped);
			Report.SetNumberField(Rest + TEXT("_replay_failed"), Arena->State()->OnlineReplayFailed);
			Report.SetNumberField(Rest + TEXT("_local_suppressed"), Arena->State()->OnlineLocalSuppressed);
			for (const auto* Kinds : {&Arena->State()->OnlineCapturedKinds, &Arena->State()->OnlineSentKinds, &Arena->State()->OnlineShownKinds})
			{
				TArray<FString> Rows;
				for (const auto& K : *Kinds) Rows.Add(FString::Printf(TEXT("%s:%d"), *K.Key, K.Value));
				Rows.Sort();
				const TCHAR* Name = Kinds == &Arena->State()->OnlineCapturedKinds ? TEXT("_captured_kinds") : Kinds == &Arena->State()->OnlineSentKinds ? TEXT("_sent_kinds") : TEXT("_shown_kinds");
				Report.SetStringField(Rest + Name, FString::Join(Rows, TEXT(",")));
			}
			Report.SetNumberField(Rest + TEXT("_replicas_spawned"), Arena->State()->OnlineReplicasSpawned);
			Report.SetNumberField(Rest + TEXT("_echoes_spawned"), Arena->State()->EchoesSpawned);
			Report.SetNumberField(Rest + TEXT("_spawn_failures"), Arena->State()->SpawnFailures);
			{
				int32 Built = 0;
				for (const auto& Pair : Arena->State()->Boards) Built += Pair.second && Pair.second->Map.IsValid() ? 1 : 0;
				Report.SetNumberField(Rest + TEXT("_boards_built"), Built);
				Report.SetNumberField(Rest + TEXT("_boards_pending"), Arena->State()->PendingBoards.Num());
				Report.SetNumberField(Rest + TEXT("_boards_queued"), Arena->State()->BoardsQueued);
			}
			Report.SetNumberField(Rest + TEXT("_echo_replicas"), Arena->State()->OnlineEchoReplicas);
			if (const auto* Magic = UEISpellSubsystem::Get(Arena)) Report.SetNumberField(Rest + TEXT("_lights_peak"), Magic->LightsPeak);  // CL-980
			Report.SetNumberField(Rest + TEXT("_severed_shown"), Arena->State()->OnlineSeveredShown);
			Report.SetNumberField(Rest + TEXT("_limbs_thrown"), AEISeveredLimb::Thrown);
			{
				// CL-970: each dead fighter's fall, by the key both seats know it by; the board is the room's seat.
				const auto SeatOf = [&](int32 Board) { return Arena->OnlineGuest() && Arena->State()->OnlineSeats.IsValidIndex(Board) ? Arena->State()->OnlineSeats[Board] : Board; };
				TArray<FString> Falls;
				for (const auto& Pair : Arena->State()->Boards)
					if (Pair.second)
						for (const auto& A : Pair.second->Actors)
							if (const AEIUnit* U = A->Unit.Get(); U && !U->IsAlive() && U->Figure)
								Falls.Add(FString::Printf(TEXT("%d/%d/%lld=%s"), SeatOf(Pair.first), A->Placement.Core.team, (long long)(A->OnlineKey ? A->OnlineKey : A->Placement.Core.team == 0 ? A->Placement.Core.uid : A->Placement.EnemySlot), *U->Figure->CurrentClip()));
				Falls.Sort();
				Report.SetStringField(Rest + TEXT("_falls"), FString::Join(Falls, TEXT(",")));
				Report.SetStringField(Rest + TEXT("_board_ends"), FString::Join(Arena->BoardEnds, TEXT(",")));  // CL-981
				TArray<FString> Results;  // CL-982
				for (int32 P = 0; League && P < ei::arena::PlayerCount; ++P) Results.Add(FString::FromInt(League->health(P)));
				Report.SetStringField(Rest + TEXT("_health"), FString::Join(Results, TEXT(",")));
			}
			{
				int32 Steps = 0, Prints = 0, Bloody = 0, Pools = 0, Splatters = 0;
				for (TActorIterator<AEIGroundMarks> It(Arena->GetWorld()); It; ++It) {Steps += It->Steps;Prints += It->Footprints;Bloody += It->BloodyFootprints;Pools += It->Pools;Splatters += It->Splatters;}
				Report.SetNumberField(Rest + TEXT("_steps"), Steps);
				Report.SetNumberField(Rest + TEXT("_footprints"), Prints);
				Report.SetNumberField(Rest + TEXT("_bloody_footprints"), Bloody);
				Report.SetNumberField(Rest + TEXT("_pools"), Pools);
				Report.SetNumberField(Rest + TEXT("_splatters"), Splatters);
			}
			if (const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(Arena))
			{
				Report.SetNumberField(Rest + TEXT("_unit_sounds"), Audio->UnitSteps + Audio->UnitVoices + Audio->UnitMisses + Audio->Impacts);
				Report.SetNumberField(Rest + TEXT("_unit_misses"), Audio->UnitMisses);
				Report.SetNumberField(Rest + TEXT("_impacts"), Audio->Impacts);
				Report.SetNumberField(Rest + TEXT("_spell_sounds"), Audio->SpellSoundsPlayed);
				Report.SetStringField(Rest + TEXT("_ui_log"), FString::Join(Audio->UiLog, TEXT("|")));
			}
			if (const UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(Arena))
			{
				Report.SetNumberField(Rest + TEXT("_music_tracks"), Music->TracksStarted);
				Report.SetNumberField(Rest + TEXT("_music_decodes"), Music->Decodes);
				Report.SetNumberField(Rest + TEXT("_music_combat"), Music->CombatFlag);
			}
			Report.SetStringField(Rest + TEXT("_message"), Arena->State()->Message);
			int32 Moving = 0;
			for (const auto& Pair : Arena->State()->Boards)
				if (Pair.second && Pair.first == Arena->State()->Watched)
					for (const auto& A : Pair.second->Actors) Moving += A->Unit.IsValid() ? 1 : 0;
			Report.SetNumberField(Rest + TEXT("_actors"), Moving);
			TArray<FString> Names;
			for (int32 Local = 0; Local < ei::arena::PlayerCount; ++Local) if (!Arena->OnlineName(Local).IsEmpty()) Names.Add(Arena->OnlineName(Local));
			Report.SetStringField(Rest + TEXT("_names"), FString::Join(Names, TEXT(",")));
		}
		if (Chess)
		{
			Report.SetNumberField(Rest + TEXT("_seat"), Chess->Seat());
			Report.SetNumberField(Rest + TEXT("_commands"), Chess->CommandsApplied);
			Report.SetNumberField(Rest + TEXT("_states"), Chess->StatesHeard);
			Report.SetNumberField(Rest + TEXT("_boards_heard"), Chess->BoardsHeard);
			Report.SetNumberField(Rest + TEXT("_boards_sent"), Chess->BoardsSent);
			Report.SetNumberField(Rest + TEXT("_refused"), Chess->Refused);
			Report.SetStringField(Rest + TEXT("_status"), Chess->Status);
		}
		return true;
	}
	return false;
}
}
