#include "EIBaseStrip.h"

#include "EICamp.h"
#include "EICampScreen.h"
#include "EIFormats_camp.h"
#include "EIPlayerSwap.h"
#include "EIPortraits.h"
#include "EIUIFont.h"
#include "EICoopGuest.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "Engine/GameViewportClient.h"
#include "Engine/UserInterfaceSettings.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Widgets/Layout/SBox.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"

namespace EIBaseStrip
{
bool Wanted(const UObject* Context)
{
	if (!EIPlayerSwap::Session(Context) || !EIPlayerSwap::PlaceOk(Context))
	{
		return false;
	}
	for (const EIPlayerSwap::FPlayer& P : EIPlayerSwap::Players(Context))
	{
		if (EIPlayerSwap::ShowsFace(Context, P.Owner))
		{
			return true;  // _coop_swap, with a shared purse too (CL-181)
		}
	}
	return false;
}

FString SwapText(const UObject* Context, int64 Owner)
{
	const ei::swap::Table* T = EIPlayerSwap::Offers(Context);
	const int64 Me = EIPlayerSwap::Me(Context);
	if (!T || Owner == Me)
	{
		return FString();
	}
	if (ei::swap::theyOffer(*T, Me, Owner))
	{
		return EIPlayerSwap::LmpText(Context, TEXT("lmp_exch_they_offer"), FString(), TEXT("Swap?"));
	}
	if (ei::swap::weOffer(*T, Me, Owner))
	{
		return EIPlayerSwap::LmpText(Context, TEXT("lmp_exch_we_offer"), FString(), TEXT("Swap!"));
	}
	return FString();
}
}

int32 SEIBaseStrip::CellAt(const FVector2D& Local) const
{
	// Cell I spans the strip's right edge minus (I + 1) cells, 80 points high.
	const float W = Cell * K * float(Cells.Num());
	for (int32 I = 0; I < Cells.Num(); ++I)
	{
		const float X0 = W - Cell * K * float(I + 1);
		if (Local.X >= X0 && Local.X < X0 + Cell * K && Local.Y >= 0.0 && Local.Y < 80.0f * K)
		{
			return I;
		}
	}
	return -1;
}

void SEIBaseStrip::Press(int32 I)
{
	UObject* Ctx = Context.Get();
	if (!Ctx || !Cells.IsValidIndex(I))
	{
		return;
	}
	++Presses;
	if (UEICampSubsystem* Camp = UEICampSubsystem::Get(Ctx))
	{
		Camp->Sound(TEXT("buttons\\battle\\on_off.wav"));
	}
	const int64 Owner = Cells[I].Owner;
	if (Owner == EIPlayerSwap::Me(Ctx) || !EIPlayerSwap::CanSwapWith(Ctx, Owner))
	{
		return;
	}
	const ei::swap::Table* T = EIPlayerSwap::Offers(Ctx);
	if (T && ei::swap::weOffer(*T, EIPlayerSwap::Me(Ctx), Owner))
	{
		EIPlayerSwap::Send(Ctx, 1);
	}
	else
	{
		EIPlayerSwap::Send(Ctx, 0, Owner);
	}
}

FReply SEIBaseStrip::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (E.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	const int32 I = CellAt(G.AbsoluteToLocal(E.GetScreenSpacePosition()));
	if (I < 0)
	{
		return FReply::Unhandled();
	}
	Press(I);
	return FReply::Handled();
}

int32 SEIBaseStrip::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	constexpr float Inv = 1.0f;  // K is in the widget's own units
	const float W = Cell * K * float(Cells.Num());
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const int32 FontPx = FMath::Max(6, int32(ei::camp::fontPx(0, K)));
	for (int32 I = 0; I < Cells.Num(); ++I)
	{
		const FCellView& C = Cells[I];
		const float X0 = W - Cell * K * float(I + 1);
		if (C.bFace && C.FaceLive.IsValid())  // GitHub #197: a collected face is not painted
		{
			FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(FVector2f(Cell * K * Inv, TextY * K * Inv), FSlateLayoutTransform(FVector2f(X0 * Inv, 0.0f))),
				&C.Face, AEIPortraits::SlateEffect, FLinearColor::White);
		}
		// Line 1 the state, line 2 the swap state; a long state shrinks to stay inside the cell.
		int32 Line = 0;
		for (const FString* T : {&C.State, &C.Swap})
		{
			const float Y = (TextY + 15.0f * float(Line++)) * K;
			if (T->IsEmpty())
			{
				continue;
			}
			int32 Px = FontPx;
			float Tw = float(Measure->Measure(*T, EIUIFont::Info(Px)).X);
			if (Tw > Cell * K * 0.96f)
			{
				Px = FMath::Max(6, int32(float(Px) * Cell * K * 0.96f / Tw));
				Tw = float(Measure->Measure(*T, EIUIFont::Info(Px)).X);
			}
			const float Tx = X0 + (Cell * K - Tw) * 0.5f, Ty = Y + (15.0f * K - float(Px) * 1.2f) * 0.5f;
			for (const bool bShadow : {true, false})
			{
				const float D = bShadow ? K : 0.0f;
				FSlateDrawElement::MakeText(Out, Layer + (bShadow ? 1 : 2),
					G.ToPaintGeometry(FVector2f((Tw + 4.0f * float(Px)) * Inv, 2.0f * float(Px) * Inv), FSlateLayoutTransform(FVector2f((Tx + D) * Inv, (Ty + D) * Inv))),
					*T, EIUIFont::Info(Px), ESlateDrawEffect::None, bShadow ? EIUIFont::ShadowColor : FLinearColor::White);
			}
		}
	}
	return Layer + 2;
}

// ------------------------------------------------------------ the camp's side

void UEICampSubsystem::OpenSwap()
{
	// InventoryPanel.open_swap: no trader, the filters reset, swap_open.
	if (IsOpen())
	{
		Close();
	}
	Open();
	if (!Screen.IsValid())
	{
		return;
	}
	ShopId = 0;
	++SwapOpens;
	Screen->ResetFilters();
	Screen->SwapOpen();
}

void UEICampSubsystem::TickSwap()
{
	UWorld* World = GetWorld();
	if (!World || !EIPlayerSwap::Session(this))
	{
		HideStrip();
		return;
	}
	// BaseStrip._process: NetStatus.set_trading while a trader's screen is up.
	EIPlayerSwap::SetTrading(this, IsOpen() && ShopId != 0);
	// InventoryPanel._process: a pairing opens the swap screen, its end closes it.
	const ei::swap::Table* T = EIPlayerSwap::Offers(this);
	const bool bPaired = T && ei::swap::partner(*T, EIPlayerSwap::Me(this)) >= 0;
	if (bPaired && !IsOpen())
	{
		OpenSwap();
	}
	else if (!bPaired && IsOpen() && Screen.IsValid() && Screen->IsSwap())
	{
		Close();
	}
	UGameViewportClient* Viewport = World->GetGameViewport();
	if (IsOpen() || !Viewport || !FSlateApplication::IsInitialized() || !EIBaseStrip::Wanted(this))
	{
		HideStrip();
		return;
	}
	if (!StripBox.IsValid())
	{
		StripBox = SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Top).Visibility(EVisibility::SelfHitTestInvisible)
			[SAssignNew(Strip, SEIBaseStrip)];
		Strip->Context = this;
		Viewport->AddViewportWidgetContent(StripBox.ToSharedRef(), 40);
	}
	FVector2D Size = FVector2D::ZeroVector;
	Viewport->GetViewportSize(Size);
	if (Size.Y <= 0.0)
	{
		return;
	}
	const float Dpi = FMath::Max(0.1f, GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(int32(Size.X), int32(Size.Y))));
	const float PixelK = float(Size.Y) / 600.0f;
	Strip->K = PixelK / Dpi;
	const TArray<EIPlayerSwap::FPlayer> Players = EIPlayerSwap::Players(this);
	while (StripKeys.Num() < Players.Num())
	{
		FActorSpawnParameters P;
		P.ObjectFlags |= RF_Transient;
		StripKeys.Add(World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, P));
	}
	AEIPortraits* Stage = AEIPortraits::Get(World);
	UEICoopSessionSubsystem* Session = EIPlayerSwap::Hosting(this) ? UEICoopSessionSubsystem::Get(this) : nullptr;
	AEICoopSessionPlayerController* Guest = EICoopGuest::Guest(this);
	Strip->Cells.SetNum(Players.Num());
	for (int32 I = 0; I < Players.Num(); ++I)
	{
		const EIPlayerSwap::FPlayer& P = Players[I];
		SEIBaseStrip::FCellView& C = Strip->Cells[I];
		C.Owner = P.Owner;
		C.State = EIPlayerSwap::StateText(this, P.State);
		C.Swap = EIBaseStrip::SwapText(this, P.Owner);
		C.bFace = false;
		AActor* Key = StripKeys[I].Get();
		const ei::hud::Rect Face{SEIBaseStrip::FirstX - SEIBaseStrip::Cell * float(I), 0, SEIBaseStrip::Cell, SEIBaseStrip::TextY};
		UMaterialInstanceDynamic* M = nullptr;
		if (Stage && Key && P.Entity)
		{
			TOptional<ei::unitview::Record> Local;
			const ei::unitview::Record* View = nullptr;
			if (Session)
			{
				if (AEIUnit* U = Session->EntityUnit(P.Entity))
				{
					Local = EIUnitView::ReadNative(*U, {uint64(P.Entity), uint64(Session->WorldEpoch()), 1, P.Owner}, U->ReadNameSource(), true);
					View = &Local.GetValue();
				}
			}
			else if (Guest) View = Guest->HUDView(P.Entity);
			if (View)
			{
				M = Stage->FaceView(Key, *View, Face, PixelK, SEIBaseStrip::FaceScale, SEIBaseStrip::FaceY);
				if (M)
				{
					const bool bPaused = Guest ? Guest->SeatFieldPaused() : World->IsPaused();
					Stage->AnimateView(Key, *View, false, bPaused ? 0.0f : World->GetDeltaSeconds());
				}
			}
		}
		if (Stage && Key)
		{
			Stage->Pin(Key, M != nullptr);
		}
		if (M)
		{
			C.Face.SetResourceObject(M);
			C.FaceLive = M;
			C.Face.ImageSize = FVector2D(Face.w * PixelK, Face.h * PixelK);
			C.bFace = true;
		}
	}
	// AUD-968c2bf: a departed player's slot is no cell now; its portrait goes with it (base_strip.gd rebuilds the
	// strip from the current roster). Before, the slot stayed pinned, its capture kept until reuse or hide.
	if (Stage)
	{
		for (int32 I = Players.Num(); I < StripKeys.Num(); ++I)
		{
			Stage->Pin(StripKeys[I].Get(), false);
		}
	}
	StripBox->SetVisibility(EVisibility::SelfHitTestInvisible);
	Strip->Invalidate(EInvalidateWidgetReason::Layout);
}

void UEICampSubsystem::HideStrip()
{
	if (!StripBox.IsValid() || StripBox->GetVisibility() == EVisibility::Collapsed)
	{
		return;
	}
	StripBox->SetVisibility(EVisibility::Collapsed);
	if (AEIPortraits* Stage = AEIPortraits::Find(GetWorld()))
	{
		for (const TWeakObjectPtr<AActor>& Key : StripKeys)
		{
			Stage->Pin(Key.Get(), false);
		}
	}
}

bool UEICampSubsystem::StripShown() const
{
	return StripBox.IsValid() && StripBox->GetVisibility() != EVisibility::Collapsed && Strip.IsValid() && !Strip->Cells.IsEmpty();
}
