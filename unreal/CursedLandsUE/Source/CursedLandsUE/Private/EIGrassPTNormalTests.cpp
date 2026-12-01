#if WITH_DEV_AUTOMATION_TESTS
#include "EIGrass.h"
#include "EIMapActor.h"
#include "EIRenderLighting.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGrassPTNormalLifecycleTest,"CursedLands.Rendering.Grass.PTNormalLifecycle",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)

bool FEIGrassPTNormalLifecycleTest::RunTest(const FString& Parameters)
{
    if(!TestNotNull(TEXT("actual engine world registry"),GEngine))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated material lifecycle world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT {World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    World->InitializeActorsForPlay(FURL());
    auto* Grass=World->SpawnActor<AEIGrass>();auto* Map=World->SpawnActor<AEIMapActor>();
    if(!TestTrue(TEXT("real initialized grass and map actors"),Grass && Map))return false;
    TestTrue(TEXT("no borrowed game instance"),World->GetGameInstance()==nullptr);
    // An empty map configures the real fast-path state without building any
    // foliage. The actual project material provides the exposed graph parameter.
    Grass->Setup(Map,TEXT("PTNormalLifecycle"));
    auto* Parent=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/EI/M_EIGrass.M_EIGrass"));
    if(!TestNotNull(TEXT("real authored grass base"),Parent))return false;
    Grass->Material=UMaterialInstanceDynamic::Create(Parent,Grass);
    auto* Original=Grass->Material.Get();
    Grass->bGroundNormalLaunchRead=true;Grass->bGroundNormalLaunchOverride=false;
    const uint32 Revision=Grass->GraphicsRevision;
    const auto Value=[&](){float V=-1;TestTrue(TEXT("real graph scalar remains available"),Grass->Material && Grass->Material->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("GroundNormal")),V));return V;};
    for(const auto Pair:{TPair<int32,float>(0,.8f),{2,1.f},{3,1.f},{1,.8f},{0,.8f},{2,1.f}})
    {
        // Explicit mode argument tests only the native MID update domain. It
        // does not fake renderer support or qualify a NullRHI PT image.
        Grass->ApplyMaterialLightingMode(Pair.Key);TestEqual(TEXT("actual MID follows sampled mode"),Value(),Pair.Value);
        Grass->ApplyMaterialLightingMode(Pair.Key);TestEqual(TEXT("same-mode cached value stable"),Value(),Pair.Value);
        TestTrue(TEXT("lighting preserves actual MID identity"),Grass->Material==Original);
        TestEqual(TEXT("lighting does not rebuild vegetation"),Grass->GraphicsRevision,Revision);
    }
    Grass->RefreshGraphics();
    const int32 Effective=EIRenderLighting::EffectiveMode();const float Desired=Effective==2 || Effective==3?1.f:.8f;
    TestEqual(TEXT("same-vegetation refresh rechecks actual effective renderer mode"),Value(),Desired);
    TestTrue(TEXT("fast path preserves MID"),Grass->Material==Original);
    TestEqual(TEXT("fast path does not retire/rebuild chunks"),Grass->GraphicsRevision,Revision);
    Grass->bGroundNormalLaunchOverride=true;Grass->GroundNormalLaunchValue=.17f;
    for(int32 Mode:{0,1,2,3}){Grass->ApplyMaterialLightingMode(Mode);TestEqual(TEXT("explicit launch value wins all modes"),Value(),.17f);}
    Grass->GroundNormalLaunchValue=-4;Grass->ApplyMaterialLightingMode(3);TestEqual(TEXT("launch lower bound"),Value(),0.f);
    Grass->GroundNormalLaunchValue=4;Grass->ApplyMaterialLightingMode(0);TestEqual(TEXT("launch upper bound"),Value(),1.f);
    Grass->bGroundNormalLaunchOverride=false;Grass->ApplyMaterialLightingMode(3);
    Grass->Tick(0);TestEqual(TEXT("early camera/field return still refreshes material lighting"),Value(),Desired);
    Grass->ApplyMaterialLightingMode(3); // same desired value across replacement
    Grass->RetireGraphics();TestTrue(TEXT("retire releases material"),Grass->Material==nullptr);TestEqual(TEXT("retire invalidates cached parameter"),Grass->AppliedGroundNormal,-1.f);
    Grass->Material=UMaterialInstanceDynamic::Create(Parent,Grass);Grass->ApplyMaterialLightingMode(3);TestEqual(TEXT("replacement MID gets current PT value"),Value(),1.f);Grass->ApplyMaterialLightingMode(1);TestEqual(TEXT("and follows the next mode"),Value(),.8f);
    TestFalse(TEXT("fixture does not fake BeginPlay"),World->HasBegunPlay());
    return !HasAnyErrors();
}
#endif
