#pragma once
#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class UMaterialInstanceDynamic;
class UWorld;
struct FSlateBrush;

// A Slate screen's hold on a portrait-stage material (AEIPortraits makes it in its world: boards, faces, dolls,
// item cells). A Slate brush does not keep its material, so the screen holds it, as a TStrongObjectPtr did; but a
// screen can stay open while its world goes away (the co-op host's Esc menu does not pause, so the guest can start
// a travel under it), and a strong hold then kept the old world alive into seamless travel's leak check, a fatal
// error (CL-309). This hold ends when the material's world is cleaned up, before that check, and the brush it was
// bound to stops showing the material. Movable (a screen's TArray of item cells); not copyable.
class FEIStageMaterial
{
public:
	explicit FEIStageMaterial(UMaterialInstanceDynamic* Material = nullptr, FSlateBrush* Brush = nullptr);
	~FEIStageMaterial();
	FEIStageMaterial(FEIStageMaterial&&) = default;
	FEIStageMaterial& operator=(FEIStageMaterial&&) = default;
	FEIStageMaterial(const FEIStageMaterial&) = delete;
	FEIStageMaterial& operator=(const FEIStageMaterial&) = delete;

	// The brush that shows this material: cleared with the hold when its world is cleaned up.
	void Bind(FSlateBrush* Brush);
	void Reset(UMaterialInstanceDynamic* Material = nullptr);
	UMaterialInstanceDynamic* Get() const;
	bool IsValid() const { return Get() != nullptr; }
	// World cleanup (FWorldDelegates::OnWorldCleanup): a material made in World is let go. Public for the test.
	void WorldCleanedUp(UWorld* World);

private:
	struct FState;
	TSharedPtr<FState> State;
};
