#include "EIArenaEntry.h"
#include "EIDataFolder.h"
#include "EIFormats_gamepad.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EIMenuGameMode.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
bool AEIMenuGameMode::GamepadNavigate(FKey Key)
{
    // MenuScene.pad_targets + MainMenu.campaign_pad_targets under PadUI: the boards, the campaign stones, Mods and
    // the arena entry are snap targets; the D-pad moves spatially (ei::pad::snap) and A presses the focused one
    // (nothing focused: the one nearest the pointer). Only while no screen is over the signpost (pad_menu_free).
    if (!MenuFree() || (DataFolder.IsValid() && DataFolder->GetVisibility().IsVisible()))
        return false;
    APlayerController* PC = GetWorld()->GetFirstPlayerController();
    if (!PC || !GEngine || !GEngine->GameViewport)
        return false;
    int32 W = 0, H = 0;
    PC->GetViewportSize(W, H);
    // A widget's rectangle in viewport pixels (the boards' own space).
    const TSharedPtr<SWidget> View = GEngine->GameViewport->GetGameViewportWidget();
    const auto Pixels = [&View](const FGeometry& G, ei::pad::SnapRect& Out)
    {
        if (!View.IsValid() || G.GetLocalSize().X < 1.0) return false;
        const FGeometry& V = View->GetCachedGeometry();
        const FVector2D A = V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)) * V.Scale;
        const FVector2D B = V.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize())) * V.Scale;
        Out = {float(A.X), float(A.Y), float(B.X), float(B.Y)};
        return true;
    };
    struct FTarget { FString Id; ei::pad::SnapRect Rect; TFunction<void()> Press; int32 Board = -1; };
    TArray<FTarget> Targets;
    // menu_scene.gd: the snap targets are the boards the pointer tests (BoardAt: the projected ones when there are),
    // placed by the pointer's own transform. Before: 800 x 600 letterboxed, so in a square or portrait window the
    // cursor landed on another board or in a gap (AUD-abe3887).
    const std::vector<std::array<float, 4>>& Hit = ProjectedBoards.empty() ? Rects : ProjectedBoards;
    for (int32 I = 0; I < int32(Hit.size()); ++I)
    {
        const auto R = ei::menu::windowRect(Hit[size_t(I)], float(W), float(H));
        Targets.Add({FString::Printf(TEXT("board %d"), I), {R[0], R[1], R[2], R[3]}, [this, I] { Act(I); }, I});
    }
    for (const FPadStone& S : PadStones)
    {
        const TSharedPtr<SWidget> Widget = S.Widget.Pin();
        ei::pad::SnapRect R;
        if (Widget.IsValid() && Widget->GetVisibility().IsVisible() && Pixels(Widget->GetCachedGeometry(), R))
            Targets.Add({S.Id, R, [Press = S.Press] { Press.ExecuteIfBound(); }});
    }
    if (ArenaEntry.IsValid() && ArenaEntry->Button().IsValid())
    {
        ei::pad::SnapRect R;
        if (ArenaEntry->Button()->GetVisibility().IsVisible() && Pixels(ArenaEntry->Button()->GetCachedGeometry(), R))
            Targets.Add({TEXT("arena"), R, [this] { OpenArena(); }});
    }
    if (Targets.IsEmpty())
        return false;
    const int32 Dir = Key == EKeys::Up ? 1 : Key == EKeys::Down ? 2 : Key == EKeys::Left ? 3 : Key == EKeys::Right ? 4 : 0;
    if (!Dir && Key != EKeys::Enter)
        return false;
    std::vector<ei::pad::SnapRect> Rs;
    int32 Current = -1;
    for (int32 I = 0; I < Targets.Num(); ++I)
    {
        Rs.push_back(Targets[I].Rect);
        if (Targets[I].Id == PadFocus) Current = I;
    }
    float MX = W * .5f, MY = H * .5f;
    PC->GetMousePosition(MX, MY);
    const int32 Next = ei::pad::snap(Rs, Current, Dir, MX, MY);
    if (FParse::Param(FCommandLine::Get(), TEXT("EIMenuPadRects")))
        for (const FTarget& T : Targets) PadPathLog += FString::Printf(TEXT("[%s %.0f,%.0f-%.0f,%.0f]"), *T.Id.Left(12), T.Rect.x0, T.Rect.y0, T.Rect.x1, T.Rect.y1);
    if (Next < 0)
        return false;
    const FTarget& T = Targets[Next];
    PadFocus = T.Id;
    GamepadMenuTarget = Next;
    SetHover(T.Board);
    PC->SetMouseLocation(FMath::RoundToInt((T.Rect.x0 + T.Rect.x1) * .5f), FMath::RoundToInt((T.Rect.y0 + T.Rect.y1) * .5f));
    if (Key == EKeys::Enter)
        T.Press();
    return true;
}

void AEIMenuGameMode::PadPathSmoke()
{
    FString Path;
    if (!FParse::Value(FCommandLine::Get(), TEXT("EIMenuPadPath="), Path, false))
        return;
    TArray<FString> Steps;
    Path.ParseIntoArray(Steps, TEXT(","));
    // On the smoke's own clock, before it writes the result (0.6 of the run): from 10 % to 55 %.
    if (PadPathStep >= Steps.Num() || Elapsed < PlaySeconds * (0.1f + 0.45f * PadPathStep / FMath::Max(1, Steps.Num())))
        return;
    // The first step snaps from the pointer; the smoke starts it at the window's centre, so the desktop cursor's
    // place (over the offscreen window's corner, its footer button) does not decide the run.
    if (PadPathStep == 0)
        if (APlayerController* Start = GetWorld()->GetFirstPlayerController())
        {
            int32 W = 0, H = 0;
            Start->GetViewportSize(W, H);
            Start->SetMouseLocation(W / 2, H / 2);
        }
    const FString Step = Steps[PadPathStep++].ToLower();
    const FKey Key = Step == TEXT("up") ? EKeys::Up : Step == TEXT("down") ? EKeys::Down : Step == TEXT("left") ? EKeys::Left
        : Step == TEXT("right") ? EKeys::Right : Step == TEXT("shot") ? EKeys::Invalid : EKeys::Enter;
    if (Step == TEXT("shot"))
    {
        FString Log;
        if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), Log) || FParse::Value(FCommandLine::Get(), TEXT("abslog="), Log))
            FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(Log, false) + FString::Printf(TEXT("-pad%d.png"), PadPathStep), true, false);
        PadPathLog += TEXT("shot ");
        return;
    }
    const bool bTaken = GamepadNavigate(Key);
    // The board under the cursor the snap placed (the pointer's hover test), "@-1" for none.
    float CX = 0.f, CY = 0.f;
    const APlayerController* PC = GetWorld()->GetFirstPlayerController();
    const int32 Under = PC && PC->GetMousePosition(CX, CY) ? BoardAt(CX, CY) : -1;
    PadPathLog += FString::Printf(TEXT("%s>%s@%d%s "), *Step, *PadFocus, Under, bTaken ? TEXT("") : TEXT("(refused)"));
}

