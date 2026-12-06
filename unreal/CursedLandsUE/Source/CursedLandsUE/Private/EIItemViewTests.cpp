#if WITH_DEV_AUTOMATION_TESTS
#include "EIFigureComponent.h"
#include "EIFormats_camp.h"
#include "EIGameData.h"
#include "EIPortraits.h"
#include "EIUnit.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// GitHub #139: the hadagan plate's inventory figure has an inner shell under its shoulder pads, painted black on its
// layer. The original draws figures with back faces culled (D3D cull mode 2), so the pads show their riveted plates;
// the port's item view drew two-sided and the black shell covered them. The item view now draws one-sided.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIItemViewOneSidedTest, "CursedLands.Camp.ItemViewOneSided",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)
bool FEIItemViewOneSidedTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    AEIPortraits* Portraits = World->SpawnActor<AEIPortraits>();
    if (!TestNotNull(TEXT("portraits actor"), Portraits)) return false;

    ei::hud::ItemPlace Place;
    Place.view = {0, 0, 64, 64};
    Portraits->ItemView(0, TEXT("hadagan highest plate.steel"), Place, 1.0f);
    const AEIPortraits::FItem* Item = Portraits->Items.FindByPredicate([](const AEIPortraits::FItem& I) { return I.Slot == 0; });
    if (!TestTrue(TEXT("the plate's item view is built"), Item && Item->Mesh)) return false;
    UMaterialInterface* Shown = Item->Mesh->GetMaterial(0);
    const UMaterial* Base = Shown ? Shown->GetMaterial() : nullptr;
    if (!TestNotNull(TEXT("its material"), Base)) return false;
    AddInfo(FString::Printf(TEXT("item view material %s"), *Base->GetPathName()));
    TestFalse(TEXT("the item view draws front faces only"), Shown->IsTwoSided());
    TestEqual(TEXT("from the item view's unlit material"), Base->GetName(), FString(TEXT("M_EIFigureItemUnlit")));

    // AUD-c6bebf1: a charge or wear change writes a new item string ("<id>@<wear>~<spent>") but not a new look, so the
    // slot keeps its built figure and capture; another item still rebuilds it.
    {
        const auto SlotMesh = [Portraits]() -> const UStaticMeshComponent*
        {
            const AEIPortraits::FItem* I = Portraits->Items.FindByPredicate([](const AEIPortraits::FItem& X) { return X.Slot == 7; });
            return I ? I->Mesh : nullptr;
        };
        Portraits->ItemView(7, TEXT("hadagan highest plate.steel@0~1"), Place, 1.0f);
        const UStaticMeshComponent* Built = SlotMesh();
        if (!TestNotNull(TEXT("the charged item's view is built"), Built)) return false;
        Portraits->ItemView(7, TEXT("hadagan highest plate.steel@0~2"), Place, 1.0f);
        TestTrue(TEXT("a recharge keeps the slot's figure"), SlotMesh() == Built);
        Portraits->ItemView(7, TEXT("hadagan highest plate.steel@12.5"), Place, 1.0f);
        TestTrue(TEXT("so does new wear"), SlotMesh() == Built);
        Portraits->ItemView(7, TEXT("uniquegipathadagan plate.adamantium"), Place, 1.0f);
        TestTrue(TEXT("another item builds its own"), SlotMesh() != nullptr && SlotMesh() != Built);
    }

    // The normal figure material still makes a two-sided HUD variant.
    UMaterialInterface* Lit = Data->LayeredMaterial(TEXT("unhuma"), {TEXT("pl_08.st.0")});
    UMaterialInterface* Hud = Portraits->Unlit(Lit);
    TestTrue(TEXT("the other HUD figures stay two-sided"), Hud && Hud->IsTwoSided());
    TestTrue(TEXT("the item and HUD variants are separate"), Hud != Shown);

    AActor* Stand = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("worn figure owner"), Stand)) return false;
    UEIFigureComponent* Figure = NewObject<UEIFigureComponent>(Stand);
    Stand->SetRootComponent(Figure);
    Figure->RegisterComponent();
    const TArray<FString> Armors{TEXT("uniquegipathadagan plate.adamantium")};
    if (!TestTrue(TEXT("the reported plate is worn"), Figure->SetupGear(TEXT("unhuma"), TEXT("Human Hero"),
        FString(), FVector(0.0, 0.55, 0.9), {}, &Armors))) return false;
    int32 CulledPads = 0;
    int32 TwoSidedParts = 0;
    for (UStaticMeshComponent* Mesh : Figure->Parts())
    {
        if (!Mesh || !Mesh->GetStaticMesh()) continue;
        UMaterialInterface* Material = Mesh->GetMaterial(0);
        if (!Material) continue;
        if (Material->IsTwoSided())
        {
            ++TwoSidedParts;
            continue;
        }
        ++CulledPads;
        UMaterialInterface* Doll = Portraits->Unlit(Material);
        TestTrue(TEXT("the equipped panel preserves shoulder culling"), Doll && !Doll->IsTwoSided());
    }
    TestEqual(TEXT("both worn pads cull back faces"), CulledPads, 2);
    TestTrue(TEXT("other worn parts stay two-sided"), TwoSidedParts > 8);

    // GitHub #297: the Hadagan reinforced leggings' hip part (hp.armor08) hangs a flap of two sheets on the same
    // points; drawn two-sided, the inner one (transparent at the belt) showed the skin at the groin. It is culled now,
    // found by its shape (ei::fig::hasBackSheet) and not by name; the legs (ll/rl.armor08) have no such sheet.
    const TArray<FString> Leggings{TEXT("hadagan highest leggins.steel")};
    if (!TestTrue(TEXT("the reported leggings are worn"), Figure->SetupGear(TEXT("unhuma"), TEXT("Human Hero"),
        FString(), FVector(0.0, 0.55, 0.9), {}, &Leggings))) return false;
    int32 CulledHips = 0;
    for (UStaticMeshComponent* Mesh : Figure->Parts())
        if (Mesh && Mesh->GetStaticMesh() && Mesh->GetMaterial(0) && !Mesh->GetMaterial(0)->IsTwoSided())
        {
            ++CulledHips;
            UMaterialInterface* Doll = Portraits->Unlit(Mesh->GetMaterial(0));
            TestTrue(TEXT("the unit panel keeps the flap culled"), Doll && !Doll->IsTwoSided());
        }
    TestEqual(TEXT("the leggings' flap culls its back faces (before: none did)"), CulledHips, 1);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDollContinuityTest, "CursedLands.Camp.DollContinuity",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)

bool FEIDollContinuityTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (UWorld* Active = Context.World(); Active && Active->GetGameInstance())
        {
            GI = Active->GetGameInstance();
            break;
        }
    }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original game data open"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("actual protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto* Unit = World->SpawnActor<AEIUnit>();
    auto* Portraits = World->SpawnActor<AEIPortraits>();
    if (!TestTrue(TEXT("native character and preview stage"), Unit && Portraits)) return false;
    Unit->bPlayerUnit = true;
    Unit->SpawnRecord.Template = Stats.Figure;
    Unit->SpawnRecord.Prototype = TEXT("Human Hero");
    Unit->SpawnRecord.Complexion = Stats.Complexion;

    constexpr float Scale = 3.6f;
    auto* Material = Portraits->Doll(Unit, 0.0f, Scale);
    if (!TestNotNull(TEXT("live new character preview"), Material)) return false;
    const auto& Doll = Portraits->CampDoll;
    auto* Target = Doll.Target;
    auto* Capture = Doll.Capture;
    // GitHub #276: the pivot is the torso's centre, measured at every placement, so a new outfit or physique moves the
    // pivot itself; what stays is the torso standing on the pedestal's point (the pivot through the figure's transform).
    const auto TorsoOnStage = [&Doll]() { return Doll.Figure->GetComponentTransform().TransformPosition(Doll.Pivot); };
    const FVector Anchor = TorsoOnStage();
    const FString Clip = Doll.Figure->CurrentClip();
    if (!TestFalse(TEXT("preview has original animation"), Clip.IsEmpty())) return false;
    TestEqual(TEXT("preview starts at display scale"), Target->SizeX, FMath::RoundToInt(ei::camp::DollRect.w * Scale));

    constexpr float Phase = 0.37f;
    constexpr float Rate = 0.73f;
    FString LastLook = Doll.Key;
    for (int32 Change = 0; Change < 5; ++Change)
    {
        UEIFigureComponent* OldFigure = Doll.Figure;
        OldFigure->Resume(Clip, Rate, Phase);
        const auto OldMeshes = Doll.Capture->ShowOnlyComponents;
        if (Change < 3)
        {
            // The same spawn complexion updated by the creation height and attribute controls.
            Unit->SpawnRecord.Complexion[Change] += 0.12;
        }
        else if (Change == 3)
        {
            Unit->Armors.Add(TEXT("hadagan highest plate.steel"));
        }
        else
        {
            Unit->bScriptControlled = true;
            Unit->Weapons.Add(TEXT("battle axe.adamantium"));
        }
        auto* Shown = Portraits->Doll(Unit, 0.0f, Scale);
        if (!TestNotNull(TEXT("edited character still draws"), Shown)) return false;
        TestTrue(TEXT("edit actually rebuilt the model"), Doll.Key != LastLook && Doll.Figure != OldFigure);
        LastLook = Doll.Key;
        if (Change < 4)
        {
            TestEqual(TEXT("edit keeps idle clip"), Doll.Figure->CurrentClip(), Clip);
            TestEqual(TEXT("edit keeps animation time"), Doll.Figure->ClipTime(), Phase);
        }
        else
        {
            TestEqual(TEXT("changed weapon is visible"), Doll.Figure->WeaponType(), FString(TEXT("axe")));
            const auto* OldIdle = Data->Clip(Doll.Figure->Template(), Clip);
            const auto* NewIdle = Data->Clip(Doll.Figure->Template(), Doll.Figure->CurrentClip());
            TestTrue(TEXT("weapon change keeps the position within the idle cycle"),
                OldIdle && NewIdle && OldIdle->length > 0.f && NewIdle->length > 0.f
                && FMath::IsNearlyEqual(Doll.Figure->ClipTime() / NewIdle->length, Phase / OldIdle->length));
        }
        TestEqual(TEXT("edit keeps playback speed"), Doll.Figure->ClipRate(), Rate);
        TestTrue(TEXT("outfit and physique changes keep the torso on the pedestal anchor"), TorsoOnStage().Equals(Anchor, 0.01));
        TestTrue(TEXT("first edited frame samples the existing target"), Shown == Material && Doll.Target == Target);
        TestTrue(TEXT("capture is retained with the new parts"), Doll.Capture == Capture
            && Doll.Capture->ShowOnlyComponents.Num() > 0
            && OldMeshes.Num() > 0 && !Doll.Capture->ShowOnlyComponents.Contains(OldMeshes[0]));
    }
    TestTrue(TEXT("turn plus resolution change retains material and resizes the target"),
        Portraits->Doll(Unit, 0.25f, 2.4f) == Material && Doll.Target == Target
        && Target->SizeX == FMath::RoundToInt(ei::camp::DollRect.w * 2.4f));
    Portraits->ReleaseDoll();
    TestNull(TEXT("closing the preview releases the capture"), Doll.Capture);
    TestNotNull(TEXT("the next preview opens normally"), Portraits->Doll(Unit, 0.0f, Scale));
    return !HasAnyErrors();
}

// GitHub #282: the equipment preview stood still when the camp was opened from the travel map, which pauses the world.
// The preview's idle runs on under a paused world.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDollIdlesPausedTest, "CursedLands.Camp.DollIdlesWhenPaused",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)

bool FEIDollIdlesPausedTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (UWorld* Active = Context.World(); Active && Active->GetGameInstance())
        {
            GI = Active->GetGameInstance();
            break;
        }
    }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original game data open"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("actual protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    World->InitializeActorsForPlay(FURL());
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Unit = World->SpawnActor<AEIUnit>();
    auto* Pauser = World->SpawnActor<APlayerState>();
    // The stage begins play, as in a game, so its figures' ticks are registered.
    World->SetBegunPlay(true);
    auto* Portraits = World->SpawnActor<AEIPortraits>();
    if (!TestTrue(TEXT("character, preview stage and pauser"), Unit && Portraits && Pauser)) return false;
    Unit->bPlayerUnit = true;
    Unit->SpawnRecord.Template = Stats.Figure;
    Unit->SpawnRecord.Prototype = TEXT("Human Hero");
    Unit->SpawnRecord.Complexion = Stats.Complexion;
    if (!TestNotNull(TEXT("the preview"), Portraits->Doll(Unit, 0.0f, 3.6f))) return false;
    // A tick function runs once per engine frame: each step below is a new frame, as in the engine loop.
    const float Start = Portraits->DollClipTime();
    for (int32 I = 0; I < 10; ++I) { ++GFrameCounter; World->Tick(LEVELTICK_All, 0.05f); }
    FString Ticks;
    TArray<UEIFigureComponent*> Figures;
    Portraits->GetComponents(Figures);
    for (const UEIFigureComponent* F : Figures)
        Ticks += FString::Printf(TEXT(" [clip %s rate %.3f registered %d enabled %d paused %d]"), *F->CurrentClip(), F->ClipRate(),
            F->PrimaryComponentTick.IsTickFunctionRegistered(), F->IsComponentTickEnabled(), F->PrimaryComponentTick.bTickEvenWhenPaused);
    if (!TestTrue(FString::Printf(TEXT("the idle runs in a running world (%.3f -> %.3f; world begun %d, stage begun %d;%s)"), Start,
        Portraits->DollClipTime(), World->HasBegunPlay(), Portraits->HasActorBegunPlay(), *Ticks), FMath::Abs(Portraits->DollClipTime() - Start) > 0.05f)) return false;
    World->GetWorldSettings()->SetPauserPlayerState(Pauser);
    if (!TestTrue(TEXT("the world is paused, as under the travel map"), World->IsPaused())) return false;
    const float Before = Portraits->DollClipTime();
    for (int32 I = 0; I < 10; ++I) { ++GFrameCounter; World->Tick(LEVELTICK_All, 0.05f); }
    TestTrue(TEXT("the idle runs on under the paused world"), FMath::Abs(Portraits->DollClipTime() - Before) > 0.05f);
    World->GetWorldSettings()->SetPauserPlayerState(nullptr);
    Portraits->ReleaseDoll();
    return !HasAnyErrors();
}

// CL-59, 19 November 2026: with path tracing on, the equipment preview stayed the unlit capture (texture colour, no
// light), so the armour showed none of the world's shading. Under path tracing the camp doll and the unit panel figure
// keep the figure's lit materials on lighting channel 2, lit by a key and a fill light of their own in a lit capture;
// without it they stay unlit, and a renderer change rebuilds the shown preview.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPathTracedDollTest, "CursedLands.Camp.PathTracedDoll",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)

bool FEIPathTracedDollTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (UWorld* Active = Context.World(); Active && Active->GetGameInstance())
        {
            GI = Active->GetGameInstance();
            break;
        }
    }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original game data open"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("actual protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto* Unit = World->SpawnActor<AEIUnit>();
    auto* Portraits = World->SpawnActor<AEIPortraits>();
    if (!TestTrue(TEXT("native character and preview stage"), Unit && Portraits)) return false;
    Unit->bPlayerUnit = true;
    Unit->SpawnRecord.Template = Stats.Figure;
    Unit->SpawnRecord.Prototype = TEXT("Human Hero");
    Unit->SpawnRecord.Complexion = Stats.Complexion;
    Unit->Armors.Add(TEXT("hadagan highest plate.steel"));

    const auto UnlitBase = [](const UMaterialInterface* M)
    {
        const UMaterial* Base = M ? M->GetMaterial_Concurrent() : nullptr;
        return Base && Base->GetName().Contains(TEXT("Unlit"));
    };
    const auto Check = [&](const AEIPortraits::FDollView& V, bool bLit, const TCHAR* What)
    {
        TestEqual(FString::Printf(TEXT("%s: the view's look follows the renderer"), What), V.bLit, bLit);
        if (!TestNotNull(FString::Printf(TEXT("%s: capture"), What), V.Capture)) return;
        if (bLit) TestTrue(FString::Printf(TEXT("%s: lit capture renders its own lighting"), What), bool(V.Capture->ShowFlags.Lighting));
        TestEqual(FString::Printf(TEXT("%s: only the lit capture leaves the main renderer"), What), V.Capture->bRenderInMainRenderer, !bLit);
        int32 Parts = 0, Lit = 0, Channel = 0;
        for (const TWeakObjectPtr<UPrimitiveComponent>& Shown : V.Capture->ShowOnlyComponents)
        {
            const UPrimitiveComponent* Part = Shown.Get();
            if (!Part) continue;
            ++Parts;
            bool bAllLit = Part->GetNumMaterials() > 0;
            for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot) bAllLit &= !UnlitBase(Part->GetMaterial(Slot));
            Lit += bAllLit;
            Channel += Part->LightingChannels.bChannel2 && !Part->LightingChannels.bChannel0;
        }
        TestTrue(FString::Printf(TEXT("%s: figure parts are shown"), What), Parts > 8);
        TestEqual(FString::Printf(TEXT("%s: parts keep the world's lit materials"), What), Lit, bLit ? Parts : 0);
        TestEqual(FString::Printf(TEXT("%s: parts are lit by the preview's channel only"), What), Channel, bLit ? Parts : 0);
        TestEqual(FString::Printf(TEXT("%s: key light"), What), V.KeyLight != nullptr, bLit);
        TestEqual(FString::Printf(TEXT("%s: fill light"), What), V.FillLight != nullptr, bLit);
        if (bLit && V.KeyLight && V.FillLight && V.Figure)
        {
            TestTrue(FString::Printf(TEXT("%s: the rig lights channel 2 only"), What), V.KeyLight->LightingChannels.bChannel2
                && !V.KeyLight->LightingChannels.bChannel0 && V.FillLight->LightingChannels.bChannel2 && !V.FillLight->LightingChannels.bChannel0);
            TestTrue(FString::Printf(TEXT("%s: the rig shines"), What), V.KeyLight->Intensity > 0.0f && V.FillLight->Intensity > 0.0f);
            const double Reach = FVector::Dist(V.KeyLight->GetComponentLocation(), V.Figure->GetComponentLocation());
            TestTrue(FString::Printf(TEXT("%s: the key light stands by the figure, %.0f cm"), What, Reach), Reach > 50.0 && Reach < 600.0);
            TestTrue(FString::Printf(TEXT("%s: its reach stays near the figure"), What), V.KeyLight->AttenuationRadius < 1000.0f);
            TestTrue(FString::Printf(TEXT("%s: the key light comes from the camera's side"), What),
                V.KeyLight->GetComponentLocation().X < V.Figure->Bounds.Origin.X);
        }
    };

    constexpr float Scale = 3.6f;
    Portraits->LitDollOverride = 0;
    if (!TestNotNull(TEXT("raster preview"), Portraits->Doll(Unit, 0.0f, Scale))) return false;
    Check(Portraits->CampDoll, false, TEXT("raster camp doll"));
    Portraits->LitDollOverride = 1;
    if (!TestNotNull(TEXT("path-traced preview"), Portraits->Doll(Unit, 0.0f, Scale))) return false;
    Check(Portraits->CampDoll, true, TEXT("path-traced camp doll"));
    if (!TestNotNull(TEXT("path-traced unit panel"), Portraits->PanelFigure(Unit, Scale, 1.0f))) return false;
    Check(Portraits->PanelDoll, true, TEXT("path-traced unit panel"));
    Portraits->LitDollOverride = 0;
    if (!TestNotNull(TEXT("raster unit panel again"), Portraits->PanelFigure(Unit, Scale, 1.0f))) return false;
    Check(Portraits->PanelDoll, false, TEXT("raster unit panel after path tracing"));
    Portraits->ReleaseDoll();
    Portraits->ReleasePanelFigure();
    return !HasAnyErrors();
}
// AUD-5e584f1: the camp and unit-panel doll is cached by a key that left out the texture, the part list and the
// effective build, and was built from the spawn build. Two same-prototype units with the same gear shared one doll,
// and a body effect (Enlarge) never showed on it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDollKeyTest, "CursedLands.Camp.DollKeyFollowsTheLook",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIDollKeyTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIUnit* A = World->SpawnActor<AEIUnit>();
    AEIUnit* B = World->SpawnActor<AEIUnit>();
    if (!TestTrue(TEXT("two units"), A && B)) return false;
    for (AEIUnit* U : {A, B})
    {
        U->SpawnRecord.Template = TEXT("unhuma");
        U->SpawnRecord.Prototype = TEXT("Human Hero");
        U->SpawnRecord.Texture = TEXT("default0");
        U->SpawnRecord.Complexion = FVector(0.5, 0.5, 0.5);
        U->Stats.bCharacter = true;
    }
    TestEqual(TEXT("the same look, the same doll"), AEIPortraits::DollLook(A), AEIPortraits::DollLook(B));
    B->SpawnRecord.Texture = TEXT("default1");
    TestNotEqual(TEXT("another texture, another doll"), AEIPortraits::DollLook(A), AEIPortraits::DollLook(B));
    B->SpawnRecord.Texture = A->SpawnRecord.Texture;
    B->SpawnRecord.Parts = {TEXT("hd"), TEXT("bd")};
    TestNotEqual(TEXT("another part list, another doll"), AEIPortraits::DollLook(A), AEIPortraits::DollLook(B));
    B->SpawnRecord.Parts.Reset();
    const FString Plain = AEIPortraits::DollLook(A);
    A->Buffs["enlarge"].ticks = 100;
    TestNotEqual(TEXT("a body effect changes the doll's build"), AEIPortraits::DollLook(A), Plain);
    A->Buffs.erase("enlarge");
    TestEqual(TEXT("and its end changes it back"), AEIPortraits::DollLook(A), Plain);
    return !HasAnyErrors();
}

#endif
