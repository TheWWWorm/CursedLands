#pragma once
#include "CoreMinimal.h"
class UEICoopFrontend;
class AActor;
class APlayerController;
struct FEICoopGuestOrder;
namespace ei::hud { struct Rect; }
// Test driver: -EICoopMenuScript=<file> plays lines through the same widgets a
// player's clicks reach (SEINetworkPanel's hit test, the overlay's chat line, the
// HUD's command dispatch) and writes -EICoopMenuReport=<file>. Off without the flag.
namespace EICoopMenuDriver
{
bool Enabled();
void PaintedHeroTag(APlayerController* Controller, const FString& Name, FVector2D BottomCenter, float Lift);
void Begin(UEICoopFrontend* Frontend);
void Tick(UEICoopFrontend* Frontend, float DeltaSeconds);
void Chat(const FString& Name, const FString& Text);
bool HoldInitialInputCover();
bool HoldGameplayAck(int64 Epoch, int64 Baseline, TFunction<void()> Send);
bool HoldWeaponOrder(const FEICoopGuestOrder& Order);
// Diagnostics at successful presentation, used only by the co-op fixture.
bool BeginCombatGlyphs(const AActor* Subject);
void CombatGlyph(int32 Number, uint8 Flags, const ei::hud::Rect& Bounds);
void EndCombatGlyphs(const AActor* Subject);
void CombatParticle(int32 Type);
}
