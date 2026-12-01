#pragma once
#include "SceneViewExtension.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "RHIResources.h"
#endif

class AEIGrass;
class UMaterialInstanceDynamic;
class UMaterialParameterCollection;
class UTexture2D;
struct FEIGrassHistoryRenderState;
#if WITH_DEV_AUTOMATION_TESTS
// Fixed-size observer payload only. No ledger, resource ownership or history policy.
struct FEIGrassStatePairFixtureCpu {
    struct FHistory {
        uint64 Tick=0;
        uint32 SceneFrame=0;
        bool bInitialized=false,bValid=false,bCommitted=false;
    };
    FLinearColor Incoming[4]={FLinearColor::Transparent,FLinearColor::Transparent,FLinearColor::Transparent,FLinearColor::Transparent};
    FLinearColor PreviousLatched[4]={FLinearColor::Transparent,FLinearColor::Transparent,FLinearColor::Transparent,FLinearColor::Transparent};
    uint64 IncomingTick=0,PreviousLatchedTick=0;
    uint32 IncomingSceneFrame=0,PreviousLatchedSceneFrame=0;
    bool bHasPreviousLatched=false;
    FHistory BeforeResourceReset,BeforeBegin;
    bool bResourceChanged=false,bCameraCut=false,bSizeChanged=false,bResetArgument=false;
    bool bPlanLatch=false,bPlanSeedPrevious=false,bPlanPromoteState=false,bPlanPromotePressure=false,bPlanUploadPressure=false;
};
#endif

// Near-grass deformation inputs only. No world UObject is read on RT.
class FEIGrassRenderHistory final : public FWorldSceneViewExtension
{
public:
    FEIGrassRenderHistory(const FAutoRegister& AutoReg, AEIGrass* Owner,
        UMaterialInstanceDynamic* Material, UTexture2D* LivePressure,
        const TArray<TObjectPtr<UTexture2D>>& Textures);
    void Stop();
    void Fields(class FJsonObject& Out) const;
    virtual void SetupView(FSceneViewFamily& Family,FSceneView& View) override;
    virtual void PostCreateSceneRenderer(const FSceneViewFamily& Family, ISceneRenderer* Renderer) override;
    virtual void PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& Family) override;
protected:
    virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override;
private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FEIGrassTemporalVelocityFixture;
    // Only the opt-in fixture may obtain these exact captured-family RHI leases.
    // This observes existing resources; it never flushes, uploads or advances history.
    bool ReadbackStatePairForFixture_RenderThread(const FSceneViewFamily& Family,
        FTextureRHIRef& Current,FTextureRHIRef& Previous,
        uint64& LatchTick,uint32& LatchSceneFrame,
        uint64& CommittedTick,uint32& CommittedSceneFrame,FEIGrassStatePairFixtureCpu& Cpu) const;
#endif
    bool OwnsViewportSetup(const FSceneViewFamily& Family) const;
    bool Owns(const FSceneViewFamily& Family) const;
    bool bStopped=false; // GT only; retirement of RHI references is queued.
    TWeakObjectPtr<AEIGrass> Owner;
    TWeakObjectPtr<UMaterialInstanceDynamic> Material;
    TWeakObjectPtr<UMaterialParameterCollection> WindCollection;
    TWeakObjectPtr<UTexture2D> LivePressure;
    TArray<TWeakObjectPtr<UTexture2D>> Textures;
    TSharedPtr<FEIGrassHistoryRenderState,ESPMode::ThreadSafe> RenderState;
};
