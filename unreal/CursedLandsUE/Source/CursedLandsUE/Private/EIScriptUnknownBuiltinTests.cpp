#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIScriptSubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-01144cb: the original's script parser rejects an unknown builtin. Ours ignores the call, so the name is now
// logged once as a warning instead of disappearing silently.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptUnknownBuiltinTest, "CursedLands.Campaign.Quest.UnknownBuiltinLogged",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptUnknownBuiltinTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
    if (!TestTrue(TEXT("map and script"), Map && Script)) return false;

    ei::Bytes Header(38, 0);
    const auto Put = [&](int At, uint32_t Value) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
    Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
    ei::Mob Mob;
    Mob.scriptText = "WorldScript()";
    Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
    if (!TestTrue(TEXT("script started"), Script->Start(Map, {}, {}))) return false;

    AddExpectedMessage(TEXT("unknown builtin NoSuchBuiltin2026 ignored"), EAutomationExpectedMessageFlags::Contains, 1);
    TestTrue(TEXT("snippet runs"), Script->RunSnippet(TEXT("NoSuchBuiltin2026(1) NoSuchBuiltin2026(2)")));
    Script->Tick(0.055f);
    Script->Tick(0.055f);
    TestEqual(TEXT("both calls counted"), Script->UnknownCalls().FindRef(TEXT("NoSuchBuiltin2026")), 2);
    TestTrue(TEXT("the name is logged"), Script->LoggedUnknownCalls.Contains(TEXT("NoSuchBuiltin2026")));
    TestTrue(TEXT("a second snippet of the same name"), Script->RunSnippet(TEXT("NoSuchBuiltin2026(3)")));
    Script->Tick(0.055f);
    Script->Tick(0.055f);
    TestEqual(TEXT("logged once"), Script->LoggedUnknownCalls.Num(), 1);
    return true;
}
#endif
