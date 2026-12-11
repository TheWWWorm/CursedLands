#include "EIPadPanel.h"
#include "EIFormats_talk.h"
#include "Types/PaintArgs.h"

namespace
{
// CL-317: the list is never destroyed. As a function-local static its destructor ran in the C runtime's exit, after
// the engine had shut its allocator down; freeing the array there faulted, the engine's crash-reporting thread faulted
// in turn and ended the process with 777003 after a clean shutdown (about one exit in 13 after frame generation ran).
TArray<IEIPadPanel*>& Panels()
{
	static TArray<IEIPadPanel*>& List = *new TArray<IEIPadPanel*>();
	return List;
}
}

void IEIPadPanel::Register()
{
	Panels().Remove(this);
	Panels().Add(this);
}

void IEIPadPanel::Unregister()
{
	Panels().Remove(this);
}

IEIPadPanel* IEIPadPanel::Top()
{
	TArray<IEIPadPanel*>& List = Panels();
	for (int32 I = List.Num() - 1; I >= 0; --I)
	{
		if (List[I] && List[I]->PadActive())
		{
			return List[I];
		}
	}
	return nullptr;
}

int32 IEIPadPanel::Registered()
{
	return Panels().Num();
}

FGeometry IEIPadPanel::DesktopGeometry(const FPaintArgs& Args, const FGeometry& G)
{
	FGeometry Desktop = G;
	Desktop.AppendTransform(FSlateLayoutTransform(Args.GetWindowToDesktopTransform()));
	return Desktop;
}

FBox2D IEIPadPanel::FrameRect(const FGeometry& G, float X0, float Y0, float X1, float Y1)
{
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const auto Abs = [&](float X, float Y) { return FVector2D(G.LocalToAbsolute(FVector2f(F.x(X), F.y(Y)) / G.Scale)); };
	return FBox2D(Abs(X0, Y0), Abs(X1, Y1));
}

namespace
{
void CollectFocusable(SWidget& W, const FBox2D& Clip, TArray<FBox2D>& Out)
{
	FChildren* Children = W.GetChildren();
	for (int32 I = 0; Children && I < Children->Num(); ++I)
	{
		const TSharedRef<SWidget> C = Children->GetChildAt(I);
		if (!C->GetVisibility().IsVisible()) continue;
		const FGeometry& G = C->GetCachedGeometry();
		const FVector2D Size = FVector2D(G.GetLocalSize());
		if (IEIPadPanel::IsPadTarget(*C) && C->IsEnabled() && Size.X >= 1.0 && Size.Y >= 1.0)
		{
			const FBox2D Box(FVector2D(G.LocalToAbsolute(FVector2D::ZeroVector)), FVector2D(G.LocalToAbsolute(Size)));
			if (Clip.Intersect(Box)) Out.Add(Box);
			continue;  // a combo's own parts are not targets
		}
		CollectFocusable(*C, Clip, Out);
	}
}
}

bool IEIPadPanel::IsPadTarget(const SWidget& W)
{
	return W.SupportsKeyboardFocus() || W.GetMetaData<FEIPadTargetMeta>().IsValid();
}

void IEIPadPanel::FocusableTargets(const TSharedRef<SWidget>& Root, TArray<FBox2D>& Out)
{
	const FGeometry& G = Root->GetCachedGeometry();
	const FBox2D Clip(FVector2D(G.LocalToAbsolute(FVector2D::ZeroVector)), FVector2D(G.LocalToAbsolute(FVector2D(G.GetLocalSize()))));
	CollectFocusable(*Root, Clip, Out);
}

void SEIPadControls::Construct(const FArguments& Args)
{
	ChildSlot[Args._Content.Widget];
	Register();
}

void SEIPadControls::PadTargets(TArray<FBox2D>& Out) const
{
	FocusableTargets(ConstCastSharedRef<SWidget>(AsShared()), Out);
}

bool SEIPadControls::PadPress(const FString& Action, bool bDown)
{
	if (Action == TEXT("cancel") || Action == TEXT("menu"))
	{
		if (bDown && OnCancel) OnCancel();
		return true;
	}
	return false;
}
