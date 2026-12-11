// -EIArenaUiShots=<dir>: every autochess state in order, one picture each, for the
// comparison with Godot's capture tool (same names, seed and steps). The pointer is
// injected into the screen; the owner's mouse is never moved.
#include "EIArenaScreen.h"
#include "EIOptionsScreen.h"
#include "EIArenaState.h"
#include "EIFigureComponent.h"
#include "EIFormats_arena_content.h"
#include "EIUnit.h"
#include "EILightning.h"
#include "EIUnitView.h"
#include "EIUnrealConvert.h"
#include "EIUnitAI.h"
#include "AIController.h"
#include "EIGridNav.h"
#include "Navigation/PathFollowingComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ShaderCompiler.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"

namespace
{
struct FEIArenaShots
{
	FString Dir;
	int32 Step = 0;
	double PhaseAt = 0;
	bool bWaitingShot = false;
	bool bHold = true, bStopAfter = false;
	int32 ReserveInspectorUid = 0;
	int32 DragUid = 0, DragTo = 0;
	int32 RealUid = 0;  // CL-482's real-mouse move
	TSet<int32> RealBefore;
	int32 RealTries = 0;
	ei::arena::Point RealFrom, RealTo;
	FVector2D RealPixel = FVector2D::ZeroVector;
	ei::arena::Value RealSaved;  // the run before the probe, put back after it
	FVector2D PanFrom = FVector2D::ZeroVector;  // the view before the measured pan
	double PanAt = 0;
	int32 Frame = 0;
	TArray<TSharedPtr<FJsonValue>> Frames;
	FString Log;
	TWeakObjectPtr<UWorld> World;
};
FEIArenaShots& Shots() { static FEIArenaShots S; return S; }

FVector2D FieldAbsolute(AEIArenaGameMode* M, const FVector2D& Pixels)
{
	auto View = M->GetWorld()->GetGameViewport();
	if (!View || !View->GetGameViewportWidget()) return FVector2D::ZeroVector;
	const auto& G = View->GetGameViewportWidget()->GetCachedGeometry();
	FVector2D Size;
	View->GetViewportSize(Size);
	return G.LocalToAbsolute(Pixels / Size * G.GetLocalSize());
}
AEIUnit* FirstOwn(AEIArenaGameMode* M, int32 Uid = 0)
{
	auto& S = *M->State();
	const auto It = S.Boards.find(0);
	if (It == S.Boards.end() || !It->second) return nullptr;
	for (auto& A : It->second->Actors)
		if (A->Placement.Core.team == 0 && (!Uid || A->Placement.Core.uid == Uid))
			if (auto U = A->Unit.Get()) return U;
	return nullptr;
}
}

// CL-476 tally (-EIArenaTally): a tournament plays itself, each round started as soon as its preparation opens, until
// the run ends; FinishBoard logs every board's result by role (EIArenaBoardResult).
// CL-550 (a white flash in a Lost in Astral fight under path tracing): -EIArenaTallyMode=2 plays the expansion's
// tournament (-EIAstralRoot= its data), -EIArenaTallyWatch follows a computer player's board through each fight, and
// -EIArenaTallyShots=DIR saves a picture every -EIArenaTallyShotEvery= seconds (0.1) while a board fights.
static void ArenaTallyTick(AEIArenaGameMode* M)
{
	auto S = M->State();
	if (!S || !S->Screen) return;
	if (GShaderCompilingManager && GShaderCompilingManager->GetNumRemainingJobs() > 0) return;
	static FString ShotDir;
	static const bool bShots = FParse::Value(FCommandLine::Get(), TEXT("EIArenaTallyShots="), ShotDir);
	static const double ShotEvery = [] { double V = .1; FParse::Value(FCommandLine::Get(), TEXT("EIArenaTallyShotEvery="), V); return V; }();
	static double ShotAt = 0;
	static int32 Shot = 0;
	const double Now = FPlatformTime::Seconds();
	if (bShots && M->Run() && M->Run()->stage == "fight" && Now - ShotAt >= ShotEvery)
	{
		ShotAt = Now;
		FScreenshotRequest::RequestScreenshot(FPaths::Combine(ShotDir, FString::Printf(TEXT("f%05d.png"), Shot)), false, false);
		UE_LOG(LogTemp, Display, TEXT("EIArenaTallyShot %05d round=%d watched=%d"), Shot, M->Run()->wave, S->Watched);
		++Shot;
	}
	static double At = 0;
	if (Now - At < .5) return;
	At = Now;
	static const int32 Mode = [] { int32 V = 1; FParse::Value(FCommandLine::Get(), TEXT("EIArenaTallyMode="), V); return V; }();
	if (S->bLanding || !M->Run())
	{
		int32 Seed = 7319;
		FParse::Value(FCommandLine::Get(), TEXT("EIArenaTallySeed="), Seed);
		M->SelectMode(Mode);
		FString Root;
		FParse::Value(FCommandLine::Get(), TEXT("EIAstralRoot="), Root);
		if (!M->BeginRun(Seed, 0, TEXT("hero"), Mode == 2 ? Root : FString(), false)) FPlatformMisc::RequestExit(true);
		return;
	}
	static const bool bWatch = FParse::Param(FCommandLine::Get(), TEXT("EIArenaTallyWatch"));
	if (bWatch && M->Run()->stage == "fight" && S->Watched == 0)
		for (int32 P = 1; P < 8; ++P)
			if (S->Boards.count(P)) { M->Watch(P, false, false); break; }
	// CL-548: -EIArenaTallyLooks builds the card previews of the Elementals (family 22) at each rank once and logs the
	// figure and skin each wears (★★ is the lava race's, not the ice prototype's).
	// -EIArenaTallyLookFamily=N picks another family, and its figures' part names are logged too (CL-546).
	static bool bLooksLogged = !FParse::Param(FCommandLine::Get(), TEXT("EIArenaTallyLooks"));
	if (!bLooksLogged)
	{
		bLooksLogged = true;
		int32 Family = 22;
		FParse::Value(FCommandLine::Get(), TEXT("EIArenaTallyLookFamily="), Family);
		for (int32 Rank = 0; Rank < 3; ++Rank)
		{
			const FString Prototype = UTF8_TO_TCHAR(ei::arena::prototype(Family, Rank).c_str());
			const AEIUnit* U = M->PreviewUnit(Prototype, Family, Rank);
			UE_LOG(LogTemp, Display, TEXT("EIArenaTallyLook rank=%d prototype=%s figure=%s layers=%s parts=%s"), Rank, *Prototype,
				U && U->Figure ? *U->Figure->Template() : TEXT("-"), U && U->Figure ? *FString::Join(U->Figure->Layers(), TEXT("+")) : TEXT("-"),
				U && U->Figure ? *FString::Join(U->Figure->PartNames(), TEXT(",")) : TEXT("-"));
			FVector Cast;
			if (U && EIUnitView::CastPoint(U, Cast))
				UE_LOG(LogTemp, Display, TEXT("EIArenaTallyLook rank=%d cast=%s from the actor"), Rank, *(Cast - U->GetActorLocation()).ToString());
		}
	}
	// CL-550: -EIArenaTallyStorm draws a storm item's bolt (EIArenaWorld's 2.5 / .3) between two fighters of the
	// watched board every half second, so the pictures show what a bolt in the Arena's orthographic view looks like.
	static const bool bStorm = FParse::Param(FCommandLine::Get(), TEXT("EIArenaTallyStorm"));
	if (bStorm && M->Run()->stage == "fight" && S->Boards.count(S->Watched))
	{
		TArray<AEIUnit*> Fighters;
		for (const auto& A : S->Boards.at(S->Watched)->Actors)
			if (A && A->Unit.IsValid() && Fighters.Num() < 2) Fighters.Add(A->Unit.Get());
		if (AEILightning* Bolts = Fighters.Num() == 2 ? AEILightning::Get(M->GetWorld()) : nullptr)
		{
			Bolts->Add(EIUnreal::ToEI(Fighters[0]->GetActorLocation()), EIUnreal::ToEI(Fighters[1]->GetActorLocation()), 2.5, .3f);
			UE_LOG(LogTemp, Display, TEXT("EIArenaTallyStorm bolt board=%d"), S->Watched);
		}
	}
	const std::string& Stage = M->Run()->stage;
	if (Stage == "prepare") M->Run()->preparationLeft = 0;  // the timer runs out: the round starts as when time is up
	else if (Stage == "won" || Stage == "lost") { UE_LOG(LogTemp, Display, TEXT("EIArenaTallyEnd stage=%hs round=%d"), Stage.c_str(), M->Run()->wave); FPlatformMisc::RequestExit(false); }
}

void EIArenaShotsTick(AEIArenaGameMode* M)
{
	static const bool bTally = FParse::Param(FCommandLine::Get(), TEXT("EIArenaTally"));
	if (bTally) { ArenaTallyTick(M); return; }
	auto& P = Shots();
	if (P.Dir.IsEmpty() && !FParse::Value(FCommandLine::Get(), TEXT("EIArenaUiShots="), P.Dir)) return;
	if (P.World.Get() != M->GetWorld()) { P.World = M->GetWorld(); P.PhaseAt = FPlatformTime::Seconds(); }
	auto S = M->State();
	if (!S || !S->Screen) return;
	TSharedPtr<SEIArenaScreen> Screen = S->Screen;
	if (P.bHold && M->Run())
	{
		if (M->Run()->stage == "prepare") M->Run()->preparationLeft = 58;
		if (M->Run()->stage == "result") S->ResultLeft = 3;
	}
	if (GShaderCompilingManager && GShaderCompilingManager->GetNumRemainingJobs() > 0) { P.PhaseAt = FPlatformTime::Seconds(); return; }
	const double Age = FPlatformTime::Seconds() - P.PhaseAt;
	if (P.bStopAfter && Age > .6) { FPlatformMisc::RequestExit(false); return; }
	const auto Next = [&](int32 To = -1) { P.Step = To >= 0 ? To : P.Step + 1; P.PhaseAt = FPlatformTime::Seconds(); };
	const auto Shot = [&](const TCHAR* Name, double Wait = .5)
	{
		if (Age < Wait) return false;
		FScreenshotRequest::RequestScreenshot(P.Dir / (FString(Name) + TEXT(".png")), true, false);
		auto Json = MakeShared<FJsonObject>();
		Screen->Fields(*Json);
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaGhostDiagnostics")))
		{
			FVector2D Pointer;
			const bool bPointer = Screen->PointerPixels(Pointer);
			Json->SetBoolField(TEXT("ghost_world_input"), Screen->AllowsWorldInput());
			Json->SetBoolField(TEXT("ghost_camera_input"), Screen->AllowsCameraInput());
			Json->SetBoolField(TEXT("ghost_hover_cached_unit"), Screen->HoverUnit() != nullptr);
			Json->SetBoolField(TEXT("ghost_pointer"), bPointer);
			if (const AActor* Ghost = S->GhostActor.Get())
			{
				Json->SetNumberField(TEXT("ghost_figure_yaw"), Ghost->GetActorRotation().Yaw);
			}
			if (const auto* Fighter = FirstOwn(M); Fighter && Fighter->Figure)
			{
				Json->SetNumberField(TEXT("ghost_pawn_yaw"), Fighter->GetActorRotation().Yaw);
				Json->SetNumberField(TEXT("ghost_pawn_figure_yaw"), Fighter->Figure->GetComponentRotation().Yaw);
			}
			if (bPointer)
			{
				Json->SetNumberField(TEXT("ghost_pointer_x"), Pointer.X);
				Json->SetNumberField(TEXT("ghost_pointer_y"), Pointer.Y);
				Json->SetBoolField(TEXT("ghost_hover_live_unit"), M->PickArenaUnit(Pointer.X, Pointer.Y) != nullptr);
				const auto* PC = M->GetWorld()->GetFirstPlayerController();
				FVector Origin, Direction;
				if (PC && PC->DeprojectScreenPositionToWorld(Pointer.X, Pointer.Y, Origin, Direction) && FMath::Abs(Direction.Z) > .01)
				{
					const FVector Ground = Origin + Direction * (-Origin.Z / Direction.Z);
					const auto Cell = ei::arena::boardLocal(0, {Ground.X / 100, -Ground.Y / 100});
					Json->SetNumberField(TEXT("ghost_cell_x"), Cell.x);
					Json->SetNumberField(TEXT("ghost_cell_y"), Cell.y);
				}
			}
		}
		FString Text;
		FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
		FFileHelper::SaveStringToFile(Text, *(P.Dir / (FString(Name) + TEXT(".json"))), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		FString StopAt;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIArenaUiShotsStop="), StopAt) && StopAt == Name) P.bStopAfter = true;
		P.Log += FString::Printf(TEXT("SHOT %s stage=%s wave=%d gold=%d\n"), Name, M->Run() ? UTF8_TO_TCHAR(M->Run()->stage.c_str()) : TEXT("none"), M->Run() ? M->Run()->wave : 0, M->Run() ? M->Run()->gold : 0);
		Next();
		return true;
	};
	const auto Point = [&](const TCHAR* Key) { if (auto At = Screen->WidgetCentre(Key)) Screen->SetTestPointer(*At); };
	const auto Away = [&] { Screen->SetTestPointer(FieldAbsolute(M, FVector2D(1300, 1000) * FMath::Max(1.0, M->GetWorld()->GetGameViewport() ? 1.0 : 1.0))); };
	const auto WorldPoint = [&](const FVector& World)
	{
		const auto* PC = M->GetWorld()->GetFirstPlayerController();
		FVector2D Pixels;
		if (!PC || !PC->ProjectWorldLocationToScreen(World, Pixels)) return false;
		Screen->SetTestPointer(FieldAbsolute(M, Pixels));
		return true;
	};
	const auto BoardPoint = [&](ei::arena::Point Local)
	{
		const auto World = ei::arena::boardWorld(0, Local);
		// UpdateGhost intersects the pointer ray with this ground plane. World
		// coordinates keep the test on the board across viewport projections.
		return WorldPoint(FVector(World.x * 100, -World.y * 100, 0));
	};
	// CL-482: a press at viewport pixels through Slate's platform entry points, as the OS mouse messages arrive (the
	// online pair's PressChessPixel): Slate finds the widget, the viewport hands the key to the controller.
	const auto RealPressAt = [&](const FVector2D& At) -> FString
	{
		UGameViewportClient* Client = M->GetWorld()->GetGameViewport();
		const TSharedPtr<SViewport> Viewport = Client ? Client->GetGameViewportWidget() : nullptr;
		if (!Viewport || !FSlateApplication::IsInitialized()) return TEXT("no viewport");
		auto& App = FSlateApplication::Get();
		FWidgetPath Owner;
		if (!App.GeneratePathToWidgetUnchecked(Viewport.ToSharedRef(), Owner)) return TEXT("no path");
		const auto Bubble = Owner.GetWindow()->GetHittestGrid().GetBubblePath(At, 0, false);
		FString Top;
		for (int32 I = Bubble.Num() - 1; I >= 0 && I >= Bubble.Num() - 3; --I) Top += (Top.IsEmpty() ? TEXT("") : TEXT("<")) + Bubble[I].Widget->GetTypeAsString();
		Screen->ClearTestPointer();
		App.SetCursorPos(At);
		App.OnMouseMove();
		const FString Blocker = Screen->WorldInputBlocker();
		App.OnMouseDown(nullptr, EMouseButtons::Left, At);
		App.OnMouseUp(EMouseButtons::Left, At);
		const auto* C = Cast<AEIArenaController>(M->GetWorld()->GetFirstPlayerController());
		return FString::Printf(TEXT("top=%s blocker=%s click=%s"), *Top, Blocker.IsEmpty() ? TEXT("-") : *Blocker, C ? *C->LastClick : TEXT("?"));
	};
	// The viewport pixel in Slate's absolute coordinates.
	const auto RealAbsolute = [&](const FVector2D& Pixel, FVector2D& At) -> bool
	{
		UGameViewportClient* Client = M->GetWorld()->GetGameViewport();
		const TSharedPtr<SViewport> Viewport = Client ? Client->GetGameViewportWidget() : nullptr;
		FVector2D Size;
		if (!Viewport) return false;
		Client->GetViewportSize(Size);
		const FGeometry& G = Viewport->GetCachedGeometry();
		if (Size.X <= 0 || G.GetLocalSize().IsNearlyZero()) return false;
		At = G.LocalToAbsolute(Pixel * (G.GetLocalSize() / Size));
		return true;
	};
	const auto RealPress = [&](const FVector2D& Pixel) -> FString
	{
		UGameViewportClient* Client = M->GetWorld()->GetGameViewport();
		const TSharedPtr<SViewport> Viewport = Client ? Client->GetGameViewportWidget() : nullptr;
		FVector2D Size;
		if (!Viewport) return TEXT("no viewport");
		Client->GetViewportSize(Size);
		const FGeometry& G = Viewport->GetCachedGeometry();
		if (Size.X <= 0 || G.GetLocalSize().IsNearlyZero()) return TEXT("no size");
		return RealPressAt(G.LocalToAbsolute(Pixel * (G.GetLocalSize() / Size)));
	};
	// A screen button pressed as the smoke presses one: routed pointer events on its hit-test path at its centre (the
	// platform entry points do not reach a button in an offscreen window). True when both events were handled.
	const auto RoutedPress = [&](const FString& Key) -> bool
	{
		const auto At = Screen->WidgetCentre(Key);
		const auto Button = Screen->TestButton(Key);
		if (!At || !Button || !FSlateApplication::IsInitialized()) return false;
		auto& App = FSlateApplication::Get();
		FWidgetPath Owner;
		if (!App.GeneratePathToWidgetUnchecked(Button.ToSharedRef(), Owner)) return false;
		auto Bubble = Owner.GetWindow()->GetHittestGrid().GetBubblePath(*At, 0, false);
		FWidgetPath Path(MakeArrayView(Bubble));
		TSet<FKey> Buttons;
		App.RoutePointerMoveEvent(Path, FPointerEvent(0, *At, *At, Buttons, EKeys::Invalid, 0, FModifierKeysState()), true);
		Buttons.Add(EKeys::LeftMouseButton);
		bool bPressed = App.RoutePointerDownEvent(Path, FPointerEvent(0, *At, *At, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState())).IsEventHandled();
		Buttons.Reset();
		bPressed &= App.RoutePointerUpEvent(Path, FPointerEvent(0, *At, *At, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState())).IsEventHandled();
		return bPressed;
	};
	auto L = S->Mode && M->Run() ? static_cast<ei::arena::Tournament*>(M->Run()) : nullptr;
	switch (P.Step)
	{
	case 0:
		Away();
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaMenuJumpProbe")))
		{
			// CL-183: the panels' rectangles on every frame around opening and closing the menu.
			if (Age < .5) break;
			M->SelectMode(1);
			if (!M->BeginRun(7319, 0, TEXT("hero"), FString(), false)) { FPlatformMisc::RequestExit(true); break; }
			Next(240);
			break;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaLandingJumpProbe")))
		{
			// CL-183: the landing's panels and buttons on every frame around clicking the selected mode again.
			if (S->Mode != 1) M->SelectMode(1);  // Autochess, as in the report
			if (Age >= 2.0) { P.Frame = 0; Next(250); }
			break;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaLandingFitProbe")))
		{
			if (Age >= 2.0) Next(220);
			break;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaCreatureHoverProbe")))
		{
			// CL-189: the creature hover panels on every frame from the pointer's arrival over a field creature.
			if (Age < .5) break;
			M->SelectMode(1);
			if (!M->BeginRun(7319, 0, TEXT("hero"), FString(), false)) { FPlatformMisc::RequestExit(true); break; }
			Next(260);
			break;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaTrainHoverProbe")))
		{
			// CL-585: the pointer rests on the level (buy XP) button; its company details open beside the standings.
			if (Age < .5) break;
			M->SelectMode(1);
			if (!M->BeginRun(7319, 0, TEXT("hero"), FString(), false)) { FPlatformMisc::RequestExit(true); break; }
			Next(295);
			break;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaEvolveProbe")))
		{
			// CL-582: three copies bought through the offer's own steps; the evolution notice opens and closes.
			if (Age < .5) break;
			M->SelectMode(1);
			if (!M->BeginRun(7319, 0, TEXT("hero"), FString(), false)) { FPlatformMisc::RequestExit(true); break; }
			Next(290);
			break;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaSpellRailProbe")))
		{
			// CL-584: a caster's and a plain fighter's offers, hovered in turn; the rail's text is in the dumps.
			if (Age < .5) break;
			M->SelectMode(1);
			if (!M->BeginRun(7319, 0, TEXT("hero"), FString(), false)) { FPlatformMisc::RequestExit(true); break; }
			Next(280);
			break;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaInspectorProbe")))
		{
			if (Age < .5) break;
			M->SelectMode(1);
			if (!M->BeginRun(7319, 0, TEXT("hero"), FString(), false)) { FPlatformMisc::RequestExit(true); break; }
			Next(210);
			break;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIArenaWispShopProbe")) ||
			FParse::Param(FCommandLine::Get(), TEXT("EIArenaShopKitProbe")))
		{
			if (Age < .5) break;
			M->SelectMode(2);
			if (!M->BeginRun(7319, 0, TEXT("hero"), S->AstralRoot, false)) { FPlatformMisc::RequestExit(true); break; }
			const bool bCheckGear = FParse::Param(FCommandLine::Get(), TEXT("EIArenaShopKitProbe"));
			M->Run()->shop[0] = {bCheckGear ? 37 : 21, 0, false};
			if (bCheckGear) M->Run()->shop[1] = {28, 0, false};
			M->RefreshScreen();
			Next(bCheckGear ? 206 : 205);
			break;
		}
		if (!FParse::Param(FCommandLine::Get(), TEXT("EIArenaUpgradeProbe")))
		{
			Shot(TEXT("01-landing-autochess"), 2.0);
			break;
		}
		if (Age < .5) break;
		M->SelectMode(1);
		if (!M->BeginRun(7319, 0, TEXT("hero"), FString(), false)) {FPlatformMisc::RequestExit(true);break;}
		{
			auto* Run = M->Run();
			const auto& Families = ei::arena::families();
			int32 Family = INDEX_NONE;
			for (int32 Candidate = 0; Candidate < int32(Families.size()); ++Candidate)
			{
				if (Families[Candidate].tier <= 3 && ei::arena::evolutionCopies(Candidate, 0) == 3)
				{
					Family = Candidate;
					break;
				}
			}
			if (Family == INDEX_NONE || Run->shop.size() < 3) {FPlatformMisc::RequestExit(true);break;}
			for (auto& Offer : Run->shop)
				if (Offer.family == Family) Offer = {};
			Run->shop[0] = {Family, 0, false};
			Run->gold = 30;
			M->RefreshScreen();
		}
		Next(200);
		break;
	case 200: Shot(TEXT("upgrade-zero"), 1.5); break;
	case 201: M->Run()->shop[1] = M->Run()->shop[0]; M->Action(TEXT("buy"), 1); Next(); break;
	case 202: Shot(TEXT("upgrade-one"), 1.5); break;
	case 203: M->Run()->shop[2] = M->Run()->shop[0]; M->Action(TEXT("buy"), 2); Next(); break;
	case 204: if (Shot(TEXT("upgrade-ready"), 1.5)) P.bStopAfter = true; break;
	case 205: if (Shot(TEXT("wisp-offer"), 2.0)) P.bStopAfter = true; break;
	case 206: if (Shot(TEXT("equipped-offers"), 2.0)) P.bStopAfter = true; break;
	case 295:
		if (Age < 2.5) break;
		if (const auto At = Screen->WidgetCentre(TEXT("train")))
		{
			Screen->ClearTestPointer();
			FSlateApplication::Get().SetCursorPos(*At);
			FSlateApplication::Get().OnMouseMove();
			P.Log += FString::Printf(TEXT("HOVER train at=%.0f,%.0f\n"), At->X, At->Y);
			Next();
		}
		else if (Age > 8.0) { P.Log += TEXT("HOVER none\n"); P.bStopAfter = true; }
		break;
	case 296: if (Age > 2.0 && Shot(TEXT("train-hover"))) P.bStopAfter = true; break;
	case 290:
		if (Age > .5)
		{
			auto* Run = M->Run();
			if (Run->shop.size() < 3) { FPlatformMisc::RequestExit(true); break; }
			Run->gold = 99;
			Run->shop[1] = Run->shop[0];
			Run->shop[2] = Run->shop[0];
			M->RefreshScreen();
			Next();
		}
		break;
	case 291: Shot(TEXT("evolve-before")); break;
	case 292:
		if (Age > .3)
		{
			// The offer button's steps (EIArenaScreenHud.cpp buy/N): the purchase, then the company's change presented.
			for (int32 Index = 0; Index < 3; ++Index)
			{
				const auto Ranks = M->CompanyRanks();
				M->Action(TEXT("buy"), Index);
				M->PresentCompanyChange(Ranks, 0, 0, false);
			}
			Next();
		}
		break;
	case 293: if (Age > 1.0) Shot(TEXT("evolve-notice")); break;
	case 294: if (Age > 3.5 && Shot(TEXT("evolve-after"))) P.bStopAfter = true; break;
	case 280:
		if (Age > .5)
		{
			int32 Caster = -1, Plain = -1;
			for (int32 F = 0; F < int32(ei::arena::families().size()); ++F)
			{
				if (ei::arena::families()[F].retired) continue;
				const bool Spells = !M->Rules()->rankSpells(F, {}, "")[0].empty();
				if (Spells && Caster < 0) Caster = F;
				if (!Spells && Plain < 0) Plain = F;
			}
			if (Caster < 0 || Plain < 0 || M->Run()->shop.size() < 2) { FPlatformMisc::RequestExit(true); break; }
			M->Run()->shop[0].family = Caster;
			M->Run()->shop[1].family = Plain;
			M->RefreshScreen();
			Next();
		}
		break;
	case 281: if (Age > .5) { Point(TEXT("buy/0")); Next(); } break;  // the refreshed shop is laid out first
	case 282: Shot(TEXT("spell-rail")); break;
	case 283: if (Age > .25) { Point(TEXT("buy/1")); Next(); } break;
	case 284: if (Shot(TEXT("plain-rail"))) P.bStopAfter = true; break;
	case 210: if (Age > .5) { Point(TEXT("buy/0")); Next(); } break;
	case 211: Shot(TEXT("inspector-offer")); break;
	case 212:
		// An action from outside the mouse (e.g. a network purchase acknowledgement)
		// can replace the hovered offer while the pointer holds its inspector open.
		{
			FJsonObject Fields;
			Screen->Fields(Fields);
			for (const auto& Panel : Fields.GetArrayField(TEXT("arena_panels")))
			{
				const auto& Row = Panel->AsObject();
				if (Row->GetStringField(TEXT("key")) != TEXT("rail")) continue;
				const double X = Row->GetNumberField(TEXT("x")) + Row->GetNumberField(TEXT("w")) * .5;
				const double Y = Row->GetNumberField(TEXT("y")) + 10 * Fields.GetNumberField(TEXT("arena_ui_scale"));
				Screen->SetTestPointer(FieldAbsolute(M, FVector2D(X, Y)));
				break;
			}
		}
		Next();
		break;
	case 213: if (Age > .1) { M->Action(TEXT("buy"), 0); Next(); } break;
	case 214: Shot(TEXT("inspector-recruited")); break;
	case 215: if (Age > .25) { Point(TEXT("buy/1")); Next(); } break;
	case 216: if (Shot(TEXT("inspector-next"))) P.bStopAfter = true; break;
	case 240: if (Age > 2.5) { P.Frame = 0; Next(); } break;
	case 241: case 242: case 243:
	{
		auto Json = MakeShared<FJsonObject>();
		Screen->Fields(*Json);
		Json->SetNumberField(TEXT("probe_frame"), P.Frame);
		Json->SetNumberField(TEXT("probe_step"), P.Step);
		P.Frames.Add(MakeShared<FJsonValueObject>(Json));
		if (++P.Frame % 12 != 0) break;
		if (P.Step == 243)
		{
			auto Out = MakeShared<FJsonObject>();
			Out->SetArrayField(TEXT("frames"), P.Frames);
			FString Text;
			FJsonSerializer::Serialize(Out, TJsonWriterFactory<>::Create(&Text));
			FFileHelper::SaveStringToFile(Text, *(P.Dir / TEXT("menu-jump.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			P.bStopAfter = true;
			P.Step = 244;
			break;
		}
		M->Action(TEXT("menu"));
		Next();
		break;
	}
	case 260:
		if (Age < 2.5) break;
		// A creature of the player's: the first offer bought onto the bench if none stands yet.
		if (!FirstOwn(M) && M->Run() && M->Run()->gold > 0 && P.DragUid == 0)
		{
			P.DragUid = -1;
			M->Action(TEXT("buy"), 0);
			break;
		}
		// The bought fighter walks to its preparation cell (since CL-575 the walk is followed): the pointer waits until
		// it stands, or it would rest where the creature was.
		if (const AEIUnit* Fighter = FirstOwn(M); Fighter && Fighter->GetVelocity().Size2D() < 1.0f
			&& (!Cast<AEIUnitAI>(Fighter->GetController()) || Cast<AEIUnitAI>(Fighter->GetController())->IsIdle())
			&& WorldPoint(Fighter->GetActorLocation()))
		{
			P.Log += FString::Printf(TEXT("HOVER %s\n"), *Fighter->GetName());
			P.Frame = 0;
			Next();
		}
		else if (Age > 12.0)
		{
			P.Log += TEXT("HOVER none\n");
			P.bStopAfter = true;
		}
		break;
	case 261:
	{
		auto Json = MakeShared<FJsonObject>();
		Screen->Fields(*Json);
		Json->SetNumberField(TEXT("probe_frame"), P.Frame);
		// Where the pointer rests and what it picks there, for a run whose panel never opens.
		FVector2D Pointer;
		if (Screen->PointerPixels(Pointer))
		{
			Json->SetNumberField(TEXT("probe_pointer_x"), Pointer.X);
			Json->SetNumberField(TEXT("probe_pointer_y"), Pointer.Y);
			Json->SetBoolField(TEXT("probe_pick"), M->PickArenaUnit(Pointer.X, Pointer.Y) != nullptr);
		}
		Json->SetBoolField(TEXT("probe_hover_unit"), Screen->HoverUnit() != nullptr);
		if (const AEIUnit* Fighter = FirstOwn(M))
		{
			FVector2D At;
			if (const auto* PC = M->GetWorld()->GetFirstPlayerController(); PC && PC->ProjectWorldLocationToScreen(Fighter->GetActorLocation(), At))
			{
				Json->SetNumberField(TEXT("probe_fighter_x"), At.X);
				Json->SetNumberField(TEXT("probe_fighter_y"), At.Y);
			}
			Json->SetNumberField(TEXT("probe_fighter_speed"), Fighter->GetVelocity().Size2D());
		}
		P.Frames.Add(MakeShared<FJsonValueObject>(Json));
		// At least 30 frames and 0.75 s, three times the hover delay: a package that runs past t.MaxFPS (about 120 fps
		// here) ended a 30-frame window before the panel was due.
		if (++P.Frame < 30 || Age < .75) break;
		auto Out = MakeShared<FJsonObject>();
		Out->SetArrayField(TEXT("frames"), P.Frames);
		FString Text;
		FJsonSerializer::Serialize(Out, TJsonWriterFactory<>::Create(&Text));
		FFileHelper::SaveStringToFile(Text, *(P.Dir / TEXT("creature-hover.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		P.bStopAfter = true;
		P.Step = 262;
		break;
	}
	case 250: case 251: case 252:
	{
		auto Json = MakeShared<FJsonObject>();
		Screen->Fields(*Json);
		Json->SetNumberField(TEXT("probe_frame"), P.Frame);
		Json->SetNumberField(TEXT("probe_step"), P.Step);
		Json->SetNumberField(TEXT("arena_mode"), S->Mode);
		P.Frames.Add(MakeShared<FJsonValueObject>(Json));
		if (++P.Frame % 12 != 0) break;
		if (P.Step == 252)
		{
			auto Out = MakeShared<FJsonObject>();
			Out->SetArrayField(TEXT("frames"), P.Frames);
			FString Text;
			FJsonSerializer::Serialize(Out, TJsonWriterFactory<>::Create(&Text));
			FFileHelper::SaveStringToFile(Text, *(P.Dir / TEXT("landing-jump.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			P.bStopAfter = true;
			P.Step = 253;
			break;
		}
		// The mode button's own action (TextButton mode/N): the selected mode once more.
		M->SelectMode(S->Mode);
		Next();
		break;
	}
	case 220: Shot(TEXT("landing-fit-new")); break;
	case 221:
		if (!M->BeginRun(7319, 0, S->Commander, S->AstralRoot, false)) { FPlatformMisc::RequestExit(true); break; }
		M->Run()->wave = 6;
		if (!M->SaveRun()) { FPlatformMisc::RequestExit(true); break; }
		M->Action(TEXT("new"));
		Next();
		break;
	case 222: if (Shot(TEXT("landing-fit-saved"), 1.5)) P.bStopAfter = true; break;
	case 1: if (Age > .1) { M->SelectMode(0); Next(); } break;
	case 2: Shot(TEXT("02-landing-expedition"), 1.0); break;
	case 3: M->SelectMode(1); S->SeedText = TEXT("7319"); M->BeginRun(7319, 0, TEXT("hero"), FString(), false); Next(); break;
	case 4: Shot(TEXT("03-prepare-empty"), 2.5); break;
	case 5: Point(TEXT("buy/0")); Next(); break;
	case 6: Shot(TEXT("04-offer-hover"), .8); break;
	case 7: Away(); Next(); break;
	case 8:
		if (Age > .4)
		{
			M->Run()->gold = 40;
			M->Action(TEXT("buy"), 0);
			P.ReserveInspectorUid = M->Run()->nextUid;
			M->Action(TEXT("buy"), 1);
			M->Action(TEXT("buy"), 2);
			Next();
		}
		break;
	case 9: Shot(TEXT("05-recruited"), 2.0); break;
	case 10: M->Action(TEXT("buy"), 3); M->Action(TEXT("buy"), 4); Next(); break;
	case 11:
		// The 708-pixel inspector layout was measured with this deployed
		// Lizard-tamer under the pointer. Select that actual hover target.
		if (auto U = FirstOwn(M, P.ReserveInspectorUid); U && U->Figure)
		{
			FBox Body(ForceInit);
			if (U->Figure->PartBounds(TEXT("bd"), Body)) WorldPoint(Body.GetCenter());
			else if (U->Figure->PartBounds(FString(), Body)) WorldPoint(Body.GetCenter());
		}
		Shot(TEXT("06-reserves"), 1.2);
		break;
	case 12:
		if (auto U = FirstOwn(M)) WorldPoint(U->GetActorLocation() + FVector(0, 0, 40));
		Next(); break;
	case 13: Shot(TEXT("07-body-hover"), .9); break;
	case 14: if (auto U = FirstOwn(M)) { const auto It = S->Boards.find(0); for (auto& A : It->second->Actors) if (A->Unit.Get() == U) M->Action(TEXT("select"), A->Placement.Core.uid); } Away(); Next(); break;
	case 15: Shot(TEXT("08-selected"), .7); break;
	// ArenaField.ghost, in the deployment zone and where nothing can stand.
	case 16: if (BoardPoint({24.5, 31.5})) Next(100); break;
	case 100: Shot(TEXT("40-ghost"), .8); break;
	case 101: if (BoardPoint({40.0, 38.0})) Next(); break;
	case 102: Shot(TEXT("41-ghost-invalid"), .8); break;
	// CL-482/CL-484: the offline board click is the online one. A deployed piece moved by a click just beside another
	// piece goes to the nearest clear point (ArenaPveScreen._place); before, the offline copy refused it.
	case 103:
	{
		const ei::arena::Entry* Moved = nullptr;
		const ei::arena::Entry* Beside = nullptr;
		for (const auto& E : M->Run()->army) if (E.deployed) { if (!Moved) Moved = &E; else if (!Beside) Beside = &E; }
		if (Moved && Beside)
		{
			const int32 Uid = Moved->uid;
			const ei::arena::Point From = Moved->point, Near{Beside->point.x + ei::arena::DeploySpacing * .5, Beside->point.y};
			M->Action(TEXT("select"), Uid);
			const auto World = ei::arena::boardWorld(0, Near);
			M->WorldClick(FVector(World.x * 100, -World.y * 100, 0), nullptr);
			const ei::arena::Entry* After = M->Run()->unit(Uid);
			P.Log += FString::Printf(TEXT("MOVE beside uid=%d from=%.2f,%.2f click=%.2f,%.2f to=%.2f,%.2f spacing=%.2f selected=%d message=%s\n"), Uid, From.x, From.y, Near.x, Near.y,
				After ? After->point.x : -1.0, After ? After->point.y : -1.0, After ? After->point.distance(Beside->point) : -1.0, S->Selected, *S->Message);
		}
		else P.Log += TEXT("MOVE beside none\n");
		S->Selected = 0;
		M->RefreshScreen();
		Next(140);
		break;
	}
	// CL-482 (owner 2026-12-01): a bought creature stands on the board; the player clicks it, then another place. Both
	// presses go the real mouse way. Before, the probe above called Action("select") and WorldClick itself.
	case 140:
		if (Age > .5)
		{
			// The purchase, pressed as a player does; it puts the creature on the board.
			P.RealSaved = M->Run()->snapshot();
			P.RealBefore.Reset();
			for (const auto& E : M->Run()->army) P.RealBefore.Add(E.uid);
			M->Run()->gold = FMath::Max(M->Run()->gold, 20);
			// An early round's board: one fighter out, room on the field, so the purchase stands on the board.
			{
				bool bKept = false;
				std::vector<int> Out;
				for (const auto& E : M->Run()->army) if (E.deployed) { if (bKept) Out.push_back(E.uid); bKept = true; }
				for (const int Uid : Out) M->Run()->bench(Uid);
				std::vector<int> Spare;
				for (const auto& E : M->Run()->army) if (!E.deployed) Spare.push_back(E.uid);
				// Free reserve slots too, so the shop's offer is not refused for a full company.
				for (const int Uid : Spare) if (M->Run()->army.size() > 3) M->Run()->sell(Uid);
				M->BuildBoard(0, false);
				P.RealBefore.Reset();
				for (const auto& E : M->Run()->army) P.RealBefore.Add(E.uid);
			}
			M->RefreshScreen();
			Next(1402);
		}
		break;

	case 1402:
		if (Age > .5)
		{
			// The first offer the shop shows; a closed shop is opened, an empty one refreshed, as a player would.
			TOptional<FVector2D> At;
			FString Key;
			for (int32 I = 0; I < 16 && !At; ++I) if ((At = Screen->WidgetCentre(FString::Printf(TEXT("buy/%d"), I)))) Key = FString::Printf(TEXT("buy/%d"), I);
			if (!At && P.RealTries < 4)
			{
				const TCHAR* Open = P.RealTries < 2 ? TEXT("shop") : TEXT("refresh");
				++P.RealTries;
				if (auto Toggle = Screen->WidgetCentre(Open)) P.Log += FString::Printf(TEXT("REAL %s %s\n"), Open, *RealPressAt(*Toggle));
				else P.Log += FString::Printf(TEXT("REAL %s no button\n"), Open);
				Next(1402);  // look again in a moment
				break;
			}
			const auto BuyButton = Screen->TestButton(Key);
			P.Log += FString::Printf(TEXT("REAL buy %s enabled=%d gold=%d clicks=%d "), *Key, BuyButton && BuyButton->IsEnabled() ? 1 : 0, M->Run()->gold, M->State()->RecruitClicks);
			const bool bPressed = At && BuyButton && RoutedPress(Key);
			P.Log += FString::Printf(TEXT("pressed=%d army=%d->"), bPressed ? 1 : 0, P.RealBefore.Num());
			Next(1403);
		}
		break;
	case 1403:
		if (Age > .6)
		{
			P.Log += FString::Printf(TEXT("%d stage=%s gold=%d clicks=%d message=%s\n"), int32(M->Run()->army.size()), UTF8_TO_TCHAR(M->Run()->stage.c_str()), M->Run()->gold,
				M->State()->RecruitClicks, *M->State()->Message);
			Next(1404);
		}
		break;
	case 1404:
		if (Age > .5)
		{
			P.RealUid = 0;
			const auto* PC = M->GetWorld()->GetFirstPlayerController();
			const auto It = S->Boards.find(0);
			for (const auto& E : M->Run()->army)
				if (E.deployed && !P.RealUid && !P.RealBefore.Contains(E.uid) && It != S->Boards.end() && It->second && PC)
					for (const auto& A : It->second->Actors)
					{
						AEIUnit* U = A && A->Placement.Core.team == 0 && A->Placement.Core.uid == E.uid ? A->Unit.Get() : nullptr;
						FBox2D Body(ForceInit);
						if (!U || !U->Figure || !AEIArenaGameMode::FigureScreenRect(PC, U->Figure, Body, nullptr, nullptr)) continue;
						for (int32 Ring = 0; Ring <= 40 && !P.RealUid; Ring += 2)
							for (int32 Dy = -Ring; Dy <= Ring && !P.RealUid; Dy += 2)
								for (int32 Dx = -Ring; Dx <= Ring && !P.RealUid; Dx += 2)
								{
									const FVector2D Try = Body.GetCenter() + FVector2D(Dx, Dy);
									if (FMath::Max(FMath::Abs(Dx), FMath::Abs(Dy)) == Ring && Body.IsInside(Try) && M->PickArenaUnit(float(Try.X), float(Try.Y)) == U)
									{
										P.RealUid = E.uid;
										P.RealFrom = E.point;
										P.Log += FString::Printf(TEXT("REAL select uid=%d at=%.0f,%.0f %s"), E.uid, Try.X, Try.Y, *RealPress(Try));
									}
								}
					}
			P.Log += FString::Printf(TEXT(" bought-deployed=%d\n"), P.RealUid);
			// The new creature as the run and the board hold it.
			for (const auto& E : M->Run()->army)
				if (!P.RealBefore.Contains(E.uid))
				{
					int32 Actors = 0, Figures = 0, Rects = 0, Picks = 0;
					if (It != S->Boards.end() && It->second)
						for (const auto& A : It->second->Actors)
							if (A && A->Placement.Core.uid == E.uid && A->Placement.Core.team == 0)
							{
								++Actors;
								AEIUnit* U = A->Unit.Get();
								FBox2D Body(ForceInit);
								if (U && U->Figure) ++Figures;
								if (U && U->Figure && PC && AEIArenaGameMode::FigureScreenRect(PC, U->Figure, Body, nullptr, nullptr))
								{
									++Rects;
									const AEIUnit* Hit = M->PickArenaUnit(float(Body.GetCenter().X), float(Body.GetCenter().Y));
									P.Log += FString::Printf(TEXT("REAL new rect=%.0f,%.0f-%.0f,%.0f pick=%s self=%s "), Body.Min.X, Body.Min.Y, Body.Max.X, Body.Max.Y,
										*GetNameSafe(Hit), *GetNameSafe(U));
									Picks += Hit == U ? 1 : 0;
								}
							}
					P.Log += FString::Printf(TEXT("REAL new uid=%d deployed=%d point=%.2f,%.2f bench=%d actors=%d figures=%d rects=%d picks=%d\n"), E.uid, E.deployed ? 1 : 0,
						E.point.x, E.point.y, E.benchSlot.value_or(-1), Actors, Figures, Rects, Picks);
				}
			Next(1405);
		}
		break;
	case 1405:
		if (Age > .5)
		{
			const auto* C = Cast<AEIArenaController>(M->GetWorld()->GetFirstPlayerController());
			P.Log += FString::Printf(TEXT("REAL after-select click=%s selected=%d message=%s\n"), C ? *C->LastClick : TEXT("?"), S->Selected, *S->Message);
			Next(141);
		}
		break;
	case 141:
		if (Age > .5)
		{
			// The nearest place 5 m off that the rules take, so a refused click is the input's doing, not the place's.
			ei::arena::Point To = P.RealFrom;
			bool bFree = false;
			for (const double Dx : {5.0, -5.0, 0.0, 8.0, -8.0})
				for (const double Dy : {0.0, 3.0, -3.0, 5.0, -5.0})
					if (!bFree && (Dx != 0 || Dy != 0) && M->PlacementError(0, P.RealUid, ei::arena::Point{P.RealFrom.x + Dx, P.RealFrom.y + Dy}).IsEmpty())
					{
						To = ei::arena::Point{P.RealFrom.x + Dx, P.RealFrom.y + Dy};
						bFree = true;
					}
			P.RealTo = To;
			const auto World = ei::arena::boardWorld(0, To);
			FVector2D Pixel;
			const auto* PC = M->GetWorld()->GetFirstPlayerController();
			FVector2D At;
			// The pointer moves there first and rests: the preview follows it, as under a player's hand.
			if (bFree && PC && PC->ProjectWorldLocationToScreen(FVector(World.x * 100, -World.y * 100, 0), Pixel) && RealAbsolute(Pixel, At))
			{
				P.RealPixel = Pixel;
				Screen->ClearTestPointer();
				FSlateApplication::Get().SetCursorPos(At);
				FSlateApplication::Get().OnMouseMove();
				P.Log += FString::Printf(TEXT("REAL hover to=%.2f,%.2f pixel=%.0f,%.0f"), To.x, To.y, Pixel.X, Pixel.Y);
				Next(1411);
			}
			else { P.Log += FString::Printf(TEXT("REAL place none free=%d\n"), bFree ? 1 : 0); Next(); }
		}
		break;
	case 1411:
		if (Age > .6)
		{
			P.Log += FString::Printf(TEXT(" ghost shown=%d valid=%d at=%.2f,%.2f\n"), int32(S->bGhostShown), int32(S->bGhostValid), S->GhostAt.X, S->GhostAt.Y);
			P.Log += FString::Printf(TEXT("REAL place %s\n"), *RealPress(P.RealPixel));
			Next(142);
		}
		break;
	case 142:
		if (Age > 2.5)
		{
			// Where the figure stands, beside where the run has it (CL-482: the run moved, the figure did not).
			FString Stands = TEXT("none");
			if (const auto Found = S->Boards.find(0); Found != S->Boards.end() && Found->second)
				for (const auto& A : Found->second->Actors)
					if (const AEIUnit* U = A->Unit.Get(); U && A->Placement.Core.team == 0 && A->Placement.Core.uid == P.RealUid)
					{
						const auto Feet = ei::arena::boardLocal(0, {U->FeetLocation().X / 100, -U->FeetLocation().Y / 100});
						Stands = FString::Printf(TEXT("%.2f,%.2f moving=%d paused=%d"), Feet.x, Feet.y, int32(Found->second->PreparationMoves.Contains(U)), int32(M->GetWorld()->IsPaused()));
						if (const FVector* Wanted = Found->second->PreparationMoves.Find(U))
						{
							const auto W = ei::arena::boardLocal(0, {Wanted->X / 100, -Wanted->Y / 100});
							Stands += FString::Printf(TEXT(" wanted=%.2f,%.2f"), W.x, W.y);
						}
						if (const auto* AI = Cast<AAIController>(U->GetController()))
						{
							const auto G = ei::arena::boardLocal(0, {Cast<AEIUnitAI>(U->GetController()) ? Cast<AEIUnitAI>(U->GetController())->ScriptMoveGoal().X / 100 : 0.0,
								Cast<AEIUnitAI>(U->GetController()) ? -Cast<AEIUnitAI>(U->GetController())->ScriptMoveGoal().Y / 100 : 0.0});
							Stands += FString::Printf(TEXT(" status=%d goal=%.2f,%.2f speed=%.0f dilation=%.2f tick=%d mode=%d"), int32(AI->GetMoveStatus()), G.x, G.y,
								U->GetVelocity().Size2D(), U->CustomTimeDilation, int32(U->IsActorTickEnabled()), int32(U->GetCharacterMovement()->MovementMode));
							const UPathFollowingComponent* Path = AI->GetPathFollowingComponent();
							const FNavPathSharedPtr Nav = Path ? Path->GetPath() : nullptr;
							Stands += FString::Printf(TEXT(" grid=%d path=%d points=%d segment=%d pftick=%d movetick=%d ai_state=%s motored=%d frozen=%d"), int32(EINavQuery::UsesGrid(U)),
								int32(Nav.IsValid() && Nav->IsValid()), Nav.IsValid() ? Nav->GetPathPoints().Num() : -1, Path ? int32(Path->GetCurrentPathIndex()) : -1,
								int32(Path && Path->IsComponentTickEnabled()), int32(U->GetCharacterMovement()->IsComponentTickEnabled()),
								Cast<AEIUnitAI>(U->GetController()) ? *Cast<AEIUnitAI>(U->GetController())->StateName() : TEXT("?"), int32(U->bGridMotored), int32(U->bActivityFrozen));
						}
					}
			P.Log += FString::Printf(TEXT("REAL figure stands=%s\n"), *Stands);
			const ei::arena::Entry* After = M->Run()->unit(P.RealUid);
			P.Log += FString::Printf(TEXT("REAL result uid=%d from=%.2f,%.2f to=%.2f,%.2f now=%.2f,%.2f selected=%d message=%s\n"), P.RealUid,
				P.RealFrom.x, P.RealFrom.y, P.RealTo.x, P.RealTo.y, After ? After->point.x : -1.0, After ? After->point.y : -1.0, S->Selected, *S->Message);
			// The rest of the tour sees the run it had.
			M->Run()->restore(P.RealSaved);
			S->Selected = 0;
			S->Message.Reset();
			M->BuildBoard(0, false);
			M->RefreshScreen();
			Next(120);
		}
		break;
	case 120: S->Selected = 0; M->RefreshScreen(); Screen->SetTestPointer(FieldAbsolute(M, FVector2D(1900, 1000))); Next(FParse::Param(FCommandLine::Get(), TEXT("EIArenaZoomProbe")) ? 130 : FParse::Param(FCommandLine::Get(), TEXT("EIArenaPanProbe")) ? 180 : 104); break;
	// CL-481: the wheel through the controller's own bindings, and what the picture does: the zoom value, the ortho
	// width and the screen distance between two deployed creatures (larger when the view comes closer).
	case 130: case 132: case 134:
	{
		if (Age < .6) break;
		const auto* PC = M->GetWorld()->GetFirstPlayerController();
		const ei::arena::Entry* First = nullptr;
		const ei::arena::Entry* Second = nullptr;
		for (const auto& E : M->Run()->army) if (E.deployed) { if (!First) First = &E; else if (!Second) Second = &E; }
		double Pixels = -1;
		if (PC && First && Second)
		{
			const auto A = ei::arena::boardWorld(0, First->point), B = ei::arena::boardWorld(0, Second->point);
			FVector2D Pa, Pb;
			if (PC->ProjectWorldLocationToScreen(FVector(A.x * 100, -A.y * 100, 0), Pa) && PC->ProjectWorldLocationToScreen(FVector(B.x * 100, -B.y * 100, 0), Pb)) Pixels = FVector2D::Distance(Pa, Pb);
		}
		const auto* Cam = PC && PC->PlayerCameraManager ? PC->PlayerCameraManager.Get() : nullptr;
		const TCHAR* Stage = P.Step == 130 ? TEXT("default") : P.Step == 132 ? TEXT("in") : TEXT("out");
		P.Log += FString::Printf(TEXT("ZOOM %s zoom=%.3f ortho=%.1f projection=%d pixels=%.2f\n"), Stage, S->CameraZoom,
			Cam ? Cam->GetCameraCacheView().OrthoWidth : -1.f, Cam ? int32(Cam->GetCameraCacheView().ProjectionMode) : -1, Pixels);
		UE_LOG(LogTemp, Display, TEXT("EIArenaZoom %s zoom=%.3f pixels=%.2f"), Stage, S->CameraZoom, Pixels);
		if (P.Step == 134) { P.bStopAfter = true; Next(104); break; }
		// The pointer over the board, then three wheel notches in (or six out), as the viewport sends them.
		BoardPoint({32, 32});
		if (auto* Controller = M->GetWorld()->GetFirstPlayerController())
			for (int32 I = 0; I < (P.Step == 130 ? 3 : 6); ++I)
				Controller->InputKey(FInputKeyEventArgs::CreateSimulated(P.Step == 130 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown, IE_Pressed, 1));
		Next();
		break;
	}
	case 131: case 133: if (Age > .1) Next(); break;
	// CL-578: W held through the controller's own input; the pan's speed once its start has eased out.
	case 180: case 181: case 182:
		if (Age < (P.Step == 180 ? .6 : .4)) break;
		if (auto* Controller = M->GetWorld()->GetFirstPlayerController())
		{
			if (P.Step == 181) { P.PanFrom = S->CameraPan; P.PanAt = FPlatformTime::Seconds(); }
			if (P.Step == 182)
				UE_LOG(LogTemp, Display, TEXT("EIArenaPan zoom=%.3f speed=%.2f"), S->CameraZoom, FVector2D::Distance(P.PanFrom, S->CameraPan) / (FPlatformTime::Seconds() - P.PanAt));
			if (P.Step != 181) Controller->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, P.Step == 180 ? IE_Pressed : IE_Released, P.Step == 180 ? 1.f : 0.f));
		}
		if (P.Step == 182) { P.bStopAfter = true; Next(104); break; }
		Next();
		break;
	// ArenaResultVolley and FlyingHP, by the same inputs in both engines.
	case 104: if (Age > .4) { Screen->TestVolley(1, 12, 0); Next(); } break;
	case 105: Shot(TEXT("42-volley"), .35); break;
	case 106: if (Age > 3.5) { if (auto U = FirstOwn(M)) { U->AddFlyingNumber(37, 0); U->AddFlyingNumber(128, 2); } Next(); } break;
	case 107: Shot(TEXT("43-hit-numbers"), .3); break;
	// ArenaCommanderPortrait: its reactions at their full blend, and a held glance.
	case 108: if (Age > 3.2) { M->Run()->lastResult = ei::arena::Value(ei::arena::Value::Object{{"winner", 0}, {"wave", 98}}); Next(); } break;
	case 109: Shot(TEXT("44-bust-smile"), .6); break;
	case 110: if (Age > 2.5) { M->Run()->lastResult = ei::arena::Value(ei::arena::Value::Object{{"winner", 1}, {"wave", 99}}); Next(); } break;
	case 111: Shot(TEXT("45-bust-frown"), .6); break;
	case 112: if (Age > 2.5) { M->Run()->lastResult = ei::arena::Value(ei::arena::Value::Object{}); Screen->TestGlance(.0, .2094); Next(); } break;
	case 113: Shot(TEXT("46-bust-glance"), .4); break;
	case 114: Screen->TestGlance(.0, .0); Next(17); break;
	case 17: if (Age > .1) { Point(TEXT("alliance/hunter")); Next(); } break;
	case 18: Shot(TEXT("09-alliance-hover"), .8); break;
	case 19: Away(); Next(); break;
	case 20: if (Age > 1.0) { Point(TEXT("train")); Next(); } break;
	case 21: Shot(TEXT("10-company-hover"), .8); break;
	case 22: Away(); Next(); break;
	case 23: if (Age > .5) { Point(TEXT("refresh")); Next(); } break;
	case 24: Shot(TEXT("11-refresh-tooltip"), .8); break;
	case 25: Screen->SetTestPointer(FieldAbsolute(M, FVector2D(1900, 1000))); Screen->bStandingsExpanded = true; M->RefreshScreen(); Next(); break;
	case 26: Shot(TEXT("12-standings-expanded"), .9); break;
	case 27: Screen->bStandingsExpanded = false; M->Action(TEXT("menu")); Next(); break;
	case 28: Shot(TEXT("13-menu"), .4); break;
	case 29: Screen->OpenGuide(); Next(); break;
	case 30: Shot(TEXT("14-guide"), .4); break;
	case 31: Screen->CloseModal(); Next(); break;
	case 32: if (Age > .2)
		{
			M->Run()->pendingItems = ei::arena::itemOffers(M->Run()->runSeed, 3);
			M->Run()->itemRewardRound = 3;
			Next();
		} break;
	case 33: if (Shot(TEXT("15-item-rewards"), .8)) Next(330); break;
	// CL-188: the whole reward card lights under the pointer.
	case 330: Point(TEXT("chooseitem/1")); Next(); break;
	case 331: if (Shot(TEXT("15b-item-hover"), .5)) Next(34); break;
	case 34:
		Screen->Modal = SEIArenaScreen::ModalNone;
		M->Action(TEXT("chooseitem"), 0);
		if (!M->Run()->items.empty()) M->Action(TEXT("item"), M->Run()->items.back().uid);
		Next(); break;
	case 35: Shot(TEXT("16-item-picked"), .6); break;
	case 36: for (const auto& E : M->Run()->army) if (E.deployed) { M->Action(TEXT("select"), E.uid); break; } Next(); break;
	case 37: Shot(TEXT("17-item-equipped"), .6); break;
	case 38: if (!M->Run()->army.empty()) Screen->TestNotice(M->Run()->army[0].uid); Next(); break;
	case 39: Shot(TEXT("18-evolution-notice"), .8); break;
	case 40: if (Age > 3.6) { if (L) M->Watch(L->alivePlayers()[1]); Next(); } break;
	case 41: Shot(TEXT("19-scout"), 1.0); break;
	case 42: M->Watch(0); M->Watch(0, true); Next(); break;
	case 43: Shot(TEXT("20-overview"), 1.0); break;
	case 44: M->Action(TEXT("menu")); Next(); break;
	case 45: Shot(TEXT("21-overview-menu"), .4); break;
	case 46: M->Action(TEXT("menu")); M->Watch(0); Next(); break;
	case 47: if (Age > .2) { P.bHold = false; M->Run()->preparationLeft = 7; Next(); } break;
	case 48: Shot(TEXT("22-clock-urgent"), .4); break;
	case 49:
		P.bHold = true;
		M->Run()->preparationLeft = 58;
		M->Action(TEXT("start"));
		if (M->Run()->stage != "fight")
		{
			UE_LOG(LogTemp, Error, TEXT("Autochess UI capture could not start the native fight"));
			FPlatformMisc::RequestExit(true);
			break;
		}
		// Keep the real fight active while its UI variants are captured, even if
		// shader work or window capture spends several seconds between frames.
		UGameplayStatics::SetGlobalTimeDilation(M, .001f);
		Next(51);
		break;
	case 51: Shot(TEXT("23-fight-start"), .3); break;
	case 52: Shot(TEXT("24-fight"), 3.0); break;
	case 53: Screen->bShopOpen = true; M->RefreshScreen(); Next(); break;
	case 54: Shot(TEXT("25-fight-shop-open"), .3); break;
	case 55: Screen->bShopOpen = false; M->Watch(0, true); Next(); break;
	case 56: Shot(TEXT("26-fight-overview"), .5); break;
	case 57: M->Watch(0); UGameplayStatics::SetGlobalTimeDilation(M, S->Speed); Next(); break;
	case 58: if (M->Run()->stage != "fight" || Age > 100) Next(); else if (Screen->BannerVisibleResult()) Next(59); break;
	case 59: Shot(TEXT("27-round-result-banner"), .05); break;
	case 60: if (M->Run()->stage != "fight" || Age > 100) Next(); break;
	case 61: Shot(TEXT("28-result"), .2); break;
	case 62:
		if (L)
		{
			L->stage = "lost"; L->placements[0] = 4;
			L->lastResult = ei::arena::Value(ei::arena::Value::Object{{"winner", 1}, {"gold", 0}, {"seconds", 31}, {"damage", ei::arena::Value::Array{120, 240}}, {"wave", L->wave}});
			M->RefreshScreen();
		}
		Next(); break;
	case 63: Shot(TEXT("29-eliminated"), .5); break;
	case 64:
		if (L)
		{
			L->stage = "won"; L->placements[0] = 1;
			L->lastResult = ei::arena::Value(ei::arena::Value::Object{{"winner", 0}, {"gold", 3}, {"seconds", 31}, {"damage", ei::arena::Value::Array{240, 120}}, {"wave", L->wave}});
			M->RefreshScreen();
		}
		Next(); break;
	case 65: Away(); Shot(TEXT("30-first-place"), .5); break;
	case 66: M->Action(TEXT("new")); Next(); break;
	case 67: if (Age > .3) { M->SelectMode(0); S->SeedText = TEXT("7319"); M->BeginRun(7319, 0, TEXT("hero"), FString(), false); Next(); } break;
	case 68: Shot(TEXT("31-expedition-prepare"), 1.5); break;
	case 69:
		// A camp follows a battle, which closed the shop.
		Screen->bShopOpen = false;
		M->Run()->stage = "reward"; M->Run()->wave = 5;
		M->Run()->rewards = {ei::arena::Value(ei::arena::Value::Object{{"kind", "purse"}}), ei::arena::Value(ei::arena::Value::Object{{"kind", "experience"}}), ei::arena::Value(ei::arena::Value::Object{{"kind", "life"}})};
		M->RefreshScreen(); Next(); break;
	case 70: Shot(TEXT("32-expedition-camp"), 1.0); break;
	case 71:
		M->Run()->rewards.clear(); M->Run()->stage = "lost"; M->Run()->lives = 0;
		M->Run()->lastResult = ei::arena::Value(ei::arena::Value::Object{{"winner", 1}, {"gold", 0}, {"seconds", 31}, {"damage", ei::arena::Value::Array{120, 240}}, {"wave", 5}});
		M->RefreshScreen(); Next(); break;
	case 72: Away(); Shot(TEXT("33-expedition-lost"), .5); break;
	case 73:
		M->Run()->stage = "won"; M->Run()->lives = 2;
		M->Run()->lastResult = ei::arena::Value(ei::arena::Value::Object{{"winner", 0}, {"gold", 3}, {"seconds", 31}, {"damage", ei::arena::Value::Array{240, 120}}, {"wave", 30}});
		M->RefreshScreen(); Next(); break;
	case 74: Away(); Shot(TEXT("34-expedition-won"), .5); break;
	// The drags, by the pointer: a reserve to an empty slot; an item onto a reserve.
	case 75: if (!L) { M->SelectMode(1); S->SeedText = TEXT("7319"); M->BeginRun(7319, 0, TEXT("hero"), FString(), false); Next(); } else Next(); break;
	case 76:
		if (Age > 2.0)
		{
			M->Run()->gold = 40;
			for (int32 I = 0; I < 5; ++I) if (M->Run()->shop[I].family >= 0) M->Action(TEXT("buy"), I);
			M->Run()->items.push_back(ei::arena::Item{901, 0, "vitality"});
			M->RefreshScreen();
			Next();
		}
		break;
	case 77:
		if (Age > .6)
		{
			const auto Slots = M->Run()->reserveSlots();
			P.DragUid = 0;
			for (int32 I = 0; I < int32(Slots.size()); ++I) if (Slots[I] > 0 && !P.DragUid) { P.DragUid = Slots[I]; Point(*FString::Printf(TEXT("reserve/%d"), I)); }
			for (int32 I = int32(Slots.size()) - 1; I >= 0; --I) if (Slots[I] == 0) { P.DragTo = I; break; }
			Screen->SetTestPressed(true);
			Next();
		}
		break;
	case 78:
		if (Age > .1) { if (auto At = Screen->WidgetCentre(FString::Printf(TEXT("reserve/%d"), P.DragTo))) Screen->SetTestPointer(*At + FVector2D(1, 1)); Next(); }
		break;
	case 79: if (Age > .1) { Screen->SetTestPressed(false); Next(); } break;
	case 80:
		if (Age > .2)
		{
			const auto* E = M->Run()->unit(P.DragUid);
			P.Log += FString::Printf(TEXT("DRAG reserve uid=%d to=%d now=%d\n"), P.DragUid, P.DragTo, E && E->benchSlot.has_value() ? *E->benchSlot : -1);
			Point(TEXT("item/901"));
			Screen->SetTestPressed(true);
			Next();
		}
		break;
	case 81:
		if (Age > .1) { if (auto At = Screen->WidgetCentre(FString::Printf(TEXT("reserve/%d"), P.DragTo))) Screen->SetTestPointer(*At + FVector2D(1, 1)); Next(); }
		break;
	case 82: Shot(TEXT("35-item-drag"), .2); break;
	case 83: Screen->SetTestPressed(false); Next(); break;
	case 84:
		if (Age > .2)
		{
			P.Log += FString::Printf(TEXT("DRAG item carrier=%d expected=%d picked=%d\n"), M->Run()->items.back().unitUid, P.DragUid, S->PickedItem);
			Next();
		}
		break;
	// CL-537: the Esc menu's Options, pressed as a player does (the campaign seat's open did nothing here).
	case 85: if (!S->bMenu) M->Action(TEXT("menu")); Next(851); break;
	case 851:
		if (Age > .5)
		{
			P.Log += FString::Printf(TEXT("OPTIONS press pressed=%d\n"), RoutedPress(TEXT("menu/options")) ? 1 : 0);
			Next(852);
		}
		break;
	case 852:
		if (Age > .5)
		{
			P.Log += FString::Printf(TEXT("OPTIONS open up=%d modal=%d menu=%d paused=%d\n"), int32(M->OptionsPanel.IsValid() && M->OptionsPanel->IsUp()),
				Screen->Modal, int32(S->bMenu), int32(UGameplayStatics::IsGamePaused(M)));
			Next(86);
		}
		break;
	case 86: Shot(TEXT("36-options"), 1.5); break;
	// _options_closed: closing returns to the board, not to a menu left open behind it.
	case 87: if (M->OptionsPanel.IsValid()) M->OptionsPanel->Close(); Next(); break;
	case 88:
		if (Age > .5)
		{
			P.Log += FString::Printf(TEXT("OPTIONS closed up=%d menu=%d paused=%d modal=%d\n"), int32(M->OptionsPanel.IsValid() && M->OptionsPanel->IsUp()),
				int32(S->bMenu), int32(UGameplayStatics::IsGamePaused(M)), Screen->Modal);
			Next();
		}
		break;
	case 89: Shot(TEXT("37-options-closed"), .3); break;
	case 90:
		if (Age > .5)
		{
			FFileHelper::SaveStringToFile(P.Log, *(P.Dir / TEXT("shots.log")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			FPlatformMisc::RequestExit(false);
			Next();
		}
		break;
	default: break;
	}
}
