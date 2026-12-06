#include "EIArenaVolley.h"
#include "EIArenaGameMode.h"
#include "EIArenaUi.h"
#include "EIGameData.h"
#include "EIUnrealConvert.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"

namespace aui = ei::arena::ui;

void SEIArenaVolley::Construct(const FArguments& Args)
{
	Mode = Args._Mode;
	SetVisibility(EVisibility::HitTestInvisible);
}

void SEIArenaVolley::Present(const TArray<FVector2D>& Starts, TFunction<bool(FVector2D&)> Target, int32 Damage, bool bFriendly, float HudK, const FVector2D& View)
{
	if (Damage <= 0) return;
	const FTarget Follow = MakeShared<TFunction<bool(FVector2D&)>>(MoveTemp(Target));
	ViewPixels = View;
	float Delay = 0;
	for (const FVector2D& Start : Starts)
	{
		Events.Add({Delay, Start, float(aui::VolleyMissileSize) * HudK, Follow});
		Delay += float(aui::VolleyGap);
	}
	FVector2D To;
	if (!*Follow || !(*Follow)(To)) return;
	const aui::VolleyPoint At = aui::volleyPopupAt(To.X, To.Y, FString::FromInt(Damage).Len(), HudK, View.X, View.Y);
	Numbers.Add({Damage, bFriendly, 0.f, FVector2D(At.x, At.y)});
	Tail = FMath::Max(Tail, Delay + float(aui::VolleyTail));
}

void SEIArenaVolley::Clear()
{
	Events.Reset();
	Missiles.clear();
	Fading.clear();
	Numbers.Reset();
	Tail = 0;
	Accumulator = 0;
}

void SEIArenaVolley::Tick55()
{
	for (size_t I = Missiles.size(); I-- > 0;)
	{
		FMissile& M = Missiles[I];
		// Its own result's row, read each tick as the standings move.
		FVector2D Pixels;
		const bool bTarget = M.Target && *M.Target && (*M.Target)(Pixels);
		const aui::VolleyPoint To = bTarget ? aui::volleyMetres(Pixels.X, Pixels.Y) : aui::VolleyPoint{};
		// Its row is gone (the standings hidden or rebuilt without it): the bolt goes out where it is, no hit star
		// (AUD-614cba0; before, it counted as arrived and starred at its current point).
		if (!bTarget)
		{
			ei::fx::stop(M.E);
			Fading.push_back(std::move(M.E));
			Missiles.erase(Missiles.begin() + I);
			continue;
		}
		const bool bArrived = aui::volleyStep(M.At, To, M.Ticks);
		ei::fx::update(M.E, ei::Vec3{float(M.At.x), float(M.At.y), 1.f});
		if (!bArrived) continue;
		// The hit star where it lands; the bolt's own sparks finish on their own.
		ei::fx::stop(M.E);
		Fading.push_back(std::move(M.E));
		ei::fx::Emitter Star;
		Seed = Seed * 1664525u + 1013904223u;
		if (ei::fx::create(Star, 0x2041, Seed | 1u))
		{
			const float Size = M.Size * float(aui::VolleyStarSize);
			if (Star.k128 != 0.f && Size != Star.k128) ei::fx::scale(Star, Size / Star.k128);
			Star.ofs = Star.wp = ei::Vec3{float(M.At.x), float(M.At.y), 1.f};
			Fading.push_back(std::move(Star));
			++StarsSpawned;
		}
		Missiles.erase(Missiles.begin() + I);
	}
	for (size_t I = Fading.size(); I-- > 0;)
		if (!ei::fx::update(Fading[I], Fading[I].ofs)) Fading.erase(Fading.begin() + I);
}

bool SEIArenaVolley::FlightAt(int32 Index, FVector2D& Metres) const
{
	if (Index < 0 || Index >= int32(Missiles.size())) return false;
	Metres = FVector2D(Missiles[size_t(Index)].At.x, Missiles[size_t(Index)].At.y);
	return true;
}

FVector2D SEIArenaVolley::PaintedAt(const FVector2D& Metres, const FVector2D& Local) const
{
	if (ViewPixels.X <= 0 || ViewPixels.Y <= 0) return FVector2D::ZeroVector;
	const aui::VolleyPoint C = aui::volleyPixels(Metres.X, Metres.Y);
	return FVector2D(C.x * Local.X / ViewPixels.X, C.y * Local.Y / ViewPixels.Y);
}

void SEIArenaVolley::Advance(float Real, const FVector2D& View)
{
	if (Events.IsEmpty() && Missiles.empty() && Fading.empty() && Numbers.IsEmpty()) return;
	if (View.X > 0 && View.Y > 0) ViewPixels = View;
	for (int32 I = Events.Num() - 1; I >= 0; --I)
	{
		FEvent& Event = Events[I];
		Event.Left -= Real;
		if (Event.Left > 0) continue;
		FMissile Bolt;
		Seed = Seed * 1664525u + 1013904223u;
		if (ei::fx::create(Bolt.E, 0x2011, Seed | 1u))
		{
			if (Bolt.E.k128 != 0.f && Event.Size != Bolt.E.k128) ei::fx::scale(Bolt.E, Event.Size / Bolt.E.k128);
			Bolt.At = aui::volleyMetres(Event.Start.X, Event.Start.Y);
			Bolt.Size = Event.Size;
			Bolt.Target = Event.Target;
			Bolt.E.ofs = Bolt.E.wp = ei::Vec3{float(Bolt.At.x), float(Bolt.At.y), 1.f};
			Missiles.push_back(std::move(Bolt));
			++Launches;
		}
		Events.RemoveAt(I);
	}
	Accumulator += Real;
	int32 Steps = 0;
	while (Accumulator >= float(aui::VolleyTick) && Steps++ < 8)
	{
		Accumulator -= float(aui::VolleyTick);
		Tick55();
	}
	if (Accumulator > float(aui::VolleyTick)) Accumulator = 0;
	if (!Missiles.empty()) Tail = FMath::Max(Tail, .5f);
	for (int32 I = Numbers.Num() - 1; I >= 0; --I)
	{
		Numbers[I].Age += Real;
		if (Numbers[I].Age >= 3.f) Numbers.RemoveAt(I);
	}
	Tail -= Real;
	if (Tail <= 0 && Events.IsEmpty() && Numbers.IsEmpty() && Missiles.empty()) Clear();
}

int32 SEIArenaVolley::LiveParticles() const
{
	int32 Count = 0;
	for (const FMissile& M : Missiles) Count += int32(M.E.parts.size());
	for (const ei::fx::Emitter& E : Fading) Count += int32(E.parts.size());
	return Count;
}

const SEIArenaVolley::FArt* SEIArenaVolley::ArtFor(const ei::fx::Emitter& E) const
{
	const FString Name = UTF8_TO_TCHAR(E.texture.c_str());
	if (const TUniquePtr<FArt>* Found = Art.Find(Name)) return Found->Get();
	UEIGameDataSubsystem* Data = Mode.IsValid() ? UEIGameDataSubsystem::Get(Mode.Get()) : nullptr;
	if (!Data || !Data->IsOpen()) return nullptr;
	const ei::Image Atlas = Data->Game().loadImage(E.texture);
	if (!Atlas.valid()) return nullptr;
	ei::Image Shown;
	Shown.width = Atlas.width;
	Shown.height = Atlas.height;
	Shown.mips = {Atlas.rgba()};
	// The volley's composite: an additive atlas' opaque black quads gain their coverage from the colour.
	if (E.additive) aui::additiveToStraight(Shown.mips[0].data(), size_t(Shown.width) * Shown.height);
	TUniquePtr<FArt> Made = MakeUnique<FArt>();
	Made->Texture.Reset(EIUnreal::MakeTexture(Shown, true, true));
	Made->Brush.SetResourceObject(Made->Texture.Get());
	Made->Brush.ImageSize = FVector2D(Shown.width, Shown.height);
	return Art.Add(Name, MoveTemp(Made)).Get();
}

int32 SEIArenaVolley::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	if (ViewPixels.X <= 0 || ViewPixels.Y <= 0) return Layer;
	const FVector2D Local = G.GetLocalSize();
	const FVector2f Ratio(float(Local.X / ViewPixels.X), float(Local.Y / ViewPixels.Y));
	const auto Transform = G.GetAccumulatedRenderTransform();
	const float T = FMath::Clamp(Accumulator / float(aui::VolleyTick), 0.f, 1.f);
	const auto Draw = [&](const ei::fx::Emitter& E)
	{
		if (E.parts.empty()) return;
		const FArt* Picture = ArtFor(E);
		if (!Picture) return;
		TArray<FSlateVertex> V;
		TArray<SlateIndex> I;
		V.Reserve(int32(E.parts.size()) * 4);
		I.Reserve(int32(E.parts.size()) * 6);
		for (const ei::fx::Particle& P : E.parts)
		{
			const ei::fx::Sprite S = ei::fx::sprite(P, T);
			if (S.halfExtent <= 0.f || S.a <= 0.f) continue;
			const FVector2D C = PaintedAt(FVector2D(S.centre.x, S.centre.y), Local);
			const float Half = S.halfExtent * float(aui::VolleyPixelsPerMetre);
			const std::array<float, 4> Cell = ei::fx::atlasRect(S.frame);
			const FVector2f A(float(C.X) - Half * Ratio.X, float(C.Y) - Half * Ratio.Y), B(float(C.X) + Half * Ratio.X, float(C.Y) + Half * Ratio.Y);
			const FColor Tint = FLinearColor(FMath::Clamp(S.r, 0.f, 1.f), FMath::Clamp(S.g, 0.f, 1.f), FMath::Clamp(S.b, 0.f, 1.f), FMath::Clamp(S.a, 0.f, 1.f)).ToFColor(false);
			const SlateIndex First = SlateIndex(V.Num());
			V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, A, FVector2f(Cell[0], Cell[1]), Tint));
			V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(B.X, A.Y), FVector2f(Cell[2], Cell[1]), Tint));
			V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, B, FVector2f(Cell[2], Cell[3]), Tint));
			V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(A.X, B.Y), FVector2f(Cell[0], Cell[3]), Tint));
			I.Append({First, SlateIndex(First + 1), SlateIndex(First + 2), First, SlateIndex(First + 2), SlateIndex(First + 3)});
		}
		if (!I.IsEmpty()) FSlateDrawElement::MakeCustomVerts(Out, Layer, FSlateApplication::Get().GetRenderer()->GetResourceHandle(Picture->Brush), V, I, nullptr, 0, 0);
	};
	for (const FMissile& M : Missiles) Draw(M.E);
	for (const ei::fx::Emitter& E : Fading) Draw(E);
	for (const FPopup& Popup : Numbers)
		EIArenaUi::DrawFlyingNumber(Mode.Get(), G, Out, Layer + 1, Popup.At, ViewPixels, Popup.Number, 0, Popup.Age * 1000.f, Popup.bFriendly);
	return Layer + 2;
}
