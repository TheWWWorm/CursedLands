#include "EIStageMaterial.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Styling/SlateBrush.h"

struct FEIStageMaterial::FState
{
	TStrongObjectPtr<UMaterialInstanceDynamic> Held;
	FSlateBrush* Brush = nullptr;
	FDelegateHandle Cleanup;

	void Drop(UWorld* World)
	{
		if (!Held.IsValid() || (World && !Held->IsIn(World))) return;
		if (Brush && Brush->GetResourceObject() == Held.Get()) Brush->SetResourceObject(nullptr);
		Held.Reset();
	}
};

FEIStageMaterial::FEIStageMaterial(UMaterialInstanceDynamic* Material, FSlateBrush* Brush) : State(MakeShared<FState>())
{
	State->Brush = Brush;
	Reset(Material);
}

FEIStageMaterial::~FEIStageMaterial()
{
	// A moved-from hold has no state. At exit the delegate list may already be gone; a registration left behind
	// holds only a weak pointer and does nothing.
	if (State.IsValid() && State->Cleanup.IsValid() && !IsEngineExitRequested())
		FWorldDelegates::OnWorldCleanup.Remove(State->Cleanup);
}

void FEIStageMaterial::Bind(FSlateBrush* Brush)
{
	State->Brush = Brush;
}

void FEIStageMaterial::Reset(UMaterialInstanceDynamic* Material)
{
	// CL-413: the bound brush lets go of a material this hold drops, as Drop does. A closed Esc menu (Close: Reset())
	// kept BoardBrush on its old board; reopened covered behind the Load screen after a death, its Tick never re-pointed
	// it and OnPaint drew the collected material (FUObjectArray::IndexToObject "Index >= 0" in MakeBox's ShouldCull).
	if (UMaterialInstanceDynamic* Old = State->Held.Get(); Old && Old != Material && State->Brush
		&& State->Brush->GetResourceObject() == Old)
		State->Brush->SetResourceObject(nullptr);
	State->Held.Reset(Material);
	if (Material && !State->Cleanup.IsValid())
	{
		TWeakPtr<FState> Weak = State;
		State->Cleanup = FWorldDelegates::OnWorldCleanup.AddLambda([Weak](UWorld* World, bool, bool)
		{
			if (const TSharedPtr<FState> S = Weak.Pin()) S->Drop(World);
		});
	}
}

UMaterialInstanceDynamic* FEIStageMaterial::Get() const
{
	return State.IsValid() ? State->Held.Get() : nullptr;
}

void FEIStageMaterial::WorldCleanedUp(UWorld* World)
{
	if (State.IsValid()) State->Drop(World);
}
