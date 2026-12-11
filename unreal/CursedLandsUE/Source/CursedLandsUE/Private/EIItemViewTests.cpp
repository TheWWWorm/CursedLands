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

// GitHub #328: turning the dressing screen's doll round and round walked it off the pedestal, out of the frame. Each
// turn step went round the torso as it stood in that frame; the idle's sway moved that point between the steps, so a
// full circle did not bring the feet back and every circle added to the drift. The doll is turned five full circles in
// small steps, its idle running between them; at every step its mean torso stands on the pedestal's point, and back at
// the first angle its feet stand where they stood.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDollTurnsWithoutDriftTest, "CursedLands.Camp.DollTurnsWithoutDrift",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)

bool FEIDollTurnsWithoutDriftTest::RunTest(const FString& Parameters)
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
    Unit->Weapons.Add(TEXT("battle axe.adamantium"));  // a weapon held out, as the report's dagger

    constexpr float Scale = 3.6f;
    if (!TestNotNull(TEXT("the dressing screen's doll"), Portraits->Doll(Unit, 0.0f, Scale))) return false;
    const auto& Doll = Portraits->CampDoll;
    FString Clip = Doll.Figure->CurrentClip();
    float Length = Doll.Figure->ClipLength();
    const float Rate = Doll.Figure->ClipRate();
    if (!TestTrue(TEXT("the doll idles"), !Clip.IsEmpty() && Length > 0.0f)) return false;
    const auto Torso = [&Doll]()
    {
        // The hips and body as drawn now, on the stage's floor.
        const TArray<FString> Names = Doll.Figure->PartNames();
        FBox Box(ForceInit);
        for (int32 I = 0; I < Doll.Figure->Parts().Num(); ++I)
            if (const UStaticMeshComponent* P = Doll.Figure->Parts()[I]; P && P->IsVisible() && Names.IsValidIndex(I) && (Names[I] == TEXT("hp") || Names[I] == TEXT("bd")))
                Box += P->CalcBounds(P->GetComponentTransform()).GetBox();
        return Box.IsValid ? FVector2D(Box.GetCenter().X, Box.GetCenter().Y) : FVector2D::ZeroVector;
    };
    const FVector Feet0 = Doll.Figure->GetComponentLocation();
    const FVector Anchor = Doll.Figure->GetComponentTransform().TransformPosition(Doll.Pivot);
    const FVector Pivot0 = Doll.Pivot;
    // Five full circles, 24 steps each, the idle moving on between the steps as it plays while the player turns.
    constexpr int32 Steps = 24, Circles = 5;
    double Sway = 0.0, AnchorOff = 0.0;
    // The fixture's idle sways: the torso over 48 even points of the clip at the first angle. (The five points the
    // circles below land on could all fall on near-still poses of a calm idle, 0.3 cm, a false failure.)
    const auto SwayOf = [&](const FString& Idle)
    {
        double Most = 0.0;
        FVector2D FirstTorso(0, 0);
        Doll.Figure->Resume(Idle, Rate, 0.0f);
        const float IdleLength = Doll.Figure->ClipLength();
        for (int32 I = 0; I < 48; ++I)
        {
            Doll.Figure->Resume(Idle, Rate, IdleLength * float(I) / 48.0f);
            Portraits->Doll(Unit, 0.0f, Scale);
            const FVector2D T = Torso();
            if (I == 0) FirstTorso = T;
            Most = FMath::Max(Most, (T - FirstTorso).Size());
        }
        return Most;
    };
    // CL-659: the doll's idle is a random pick by the adb's chances (PickDollIdle), and one of the hero's axe idles
    // sways 0.5 cm, so the precondition failed now and then (the package check of b81ae4278). The circles use the
    // pickable idle that sways most, whichever the doll drew.
    {
        TSet<FString> Idles{Clip};
        const int32 Bit = int32(ei::gear::weaponBit(TCHAR_TO_UTF8(*Doll.Figure->WeaponType())));
        for (int32 I = 0; I < 64; ++I)
            if (const FString Pick = Data->PickClip(Doll.Figure->Template(), TEXT("idle"), int32(ei::anim::ST_NEUTRAL), Bit); !Pick.IsEmpty())
                Idles.Add(Pick);
        for (const FString& Idle : Idles)
        {
            const double Of = SwayOf(Idle);
            AddInfo(FString::Printf(TEXT("idle %s sways %.2f cm"), *Idle, Of));
            if (Of > Sway) { Sway = Of; Clip = Idle; }
        }
        Doll.Figure->Resume(Clip, Rate, 0.0f);
        Length = Doll.Figure->ClipLength();
    }
    for (int32 I = 1; I <= Steps * Circles; ++I)
    {
        Doll.Figure->Resume(Clip, Rate, FMath::Fmod(0.11f * float(I), Length));
        const float Angle = float(I % Steps) * UE_TWO_PI / float(Steps);
        Portraits->Doll(Unit, Angle, Scale);
        AnchorOff = FMath::Max(AnchorOff, FVector::Dist2D(Doll.Figure->GetComponentTransform().TransformPosition(Doll.Pivot), Anchor));
    }
    // GitHub #329: the idle may pick again as it wraps; the pivot is still the one measured when the doll was built.
    TestTrue(TEXT("the pivot was not measured again"), Doll.Pivot.Equals(Pivot0, 0.001));
    // The idle's sway is what moved the turn's centre; without it the old rule did not drift either.
    TestTrue(FString::Printf(TEXT("the torso sways over the idle (%.1f cm at one angle)"), Sway), Sway > 0.5);
    TestTrue(FString::Printf(TEXT("the idle's mean torso stays on the pedestal's point at every angle (%.2f cm)"), AnchorOff), AnchorOff < 0.1);
    const double Drift = FVector::Dist2D(Doll.Figure->GetComponentLocation(), Feet0);
    TestTrue(FString::Printf(TEXT("five full circles bring the feet back where they stood (%.2f cm)"), Drift), Drift < 0.1);
    Portraits->ReleaseDoll();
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

// GitHub #329 (owner, Q-159): the dressing doll's idle picks again each time it wraps, by the chances and weapon of its
// first pick as a standing unit in the field (GitHub #232), and blends into the next. Before, one idle looped for as
// long as the screen was open. The doll is played through many wraps at two angles: it shows more than one idle, each
// one an idle variant for its weapon, every wrap counted; its pivot stays the build's, its feet do not move at a change
// of idle, and its idle's mean torso stays on the pedestal's point.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDollCyclesIdlesTest, "CursedLands.Camp.DollCyclesIdles",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)

bool FEIDollCyclesIdlesTest::RunTest(const FString& Parameters)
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
    for (const float Angle : {0.0f, 1.3f})
    {
        Portraits->ReleaseDoll();
        if (!TestNotNull(TEXT("the dressing screen's doll"), Portraits->Doll(Unit, Angle, Scale))) return false;
        const auto& Doll = Portraits->CampDoll;
        const FString First = Doll.Figure->CurrentClip();
        if (!TestTrue(TEXT("the doll idles"), !First.IsEmpty() && Doll.Figure->ClipLength() > 0.0f)) return false;
        const FVector Pivot0 = Doll.Pivot, Feet0 = Doll.Figure->GetComponentLocation();
        const FVector Anchor = Doll.Figure->GetComponentTransform().TransformPosition(Doll.Pivot);
        const int32 Repicks0 = Portraits->DollIdleRepicks, Changes0 = Portraits->DollIdleChanges;
        TSet<FString> Shown{First};
        constexpr int32 Wraps = 40;
        double FeetOff = 0.0, AnchorOff = 0.0;
        for (int32 W = 0; W < Wraps; ++W)
        {
            // The idle plays through its end as on screen: the figure's own tick advances the clock past the clip's
            // length, which never goes down by itself (the first version wound it back with Resume and so never
            // caught that the wrap was missed on a ticking doll), and the screen redraws the doll every step.
            const FString Clip = Doll.Figure->CurrentClip();
            const float Length = Doll.Figure->ClipLength(), Rate = Doll.Figure->ClipRate();
            const int32 Steps = FMath::CeilToInt(Length * 1.05f / 0.05f / FMath::Max(Rate, 0.05f)) + 1;
            for (int32 Step = 0; Step < Steps && Doll.Figure->CurrentClip() == Clip; ++Step)
            {
                Doll.Figure->TickComponent(0.05f, LEVELTICK_All, nullptr);
                Portraits->Doll(Unit, Angle, Scale);
            }
            Shown.Add(Doll.Figure->CurrentClip());
            FeetOff = FMath::Max(FeetOff, FVector::Dist2D(Doll.Figure->GetComponentLocation(), Feet0));
            AnchorOff = FMath::Max(AnchorOff, FVector::Dist2D(Doll.Figure->GetComponentTransform().TransformPosition(Doll.Pivot), Anchor));
        }
        const FString Where = FString::Printf(TEXT(" (angle %.1f)"), Angle);
        TestEqual(TEXT("every wrap picks again") + Where, Portraits->DollIdleRepicks - Repicks0, Wraps);
        TestTrue(FString::Printf(TEXT("the idle changes (%d of %d wraps)"), Portraits->DollIdleChanges - Changes0, Wraps) + Where,
            Portraits->DollIdleChanges - Changes0 > 0);
        TestTrue(FString::Printf(TEXT("more than one idle is shown (%d)"), Shown.Num()) + Where, Shown.Num() > 1);
        for (const FString& Clip : Shown)
            TestTrue(TEXT("an idle variant: ") + Clip + Where, Clip.Contains(TEXT("idle")));
        // Each idle shown, sampled over its length on the planted feet: its mean torso stays near the pedestal's point
        // (the idles differ in where their weight sits, not by a step off the pedestal).
        for (const FString& Clip : Shown)
        {
            const float Length = Doll.Figure->ClipLength(), Rate = Doll.Figure->ClipRate();
            FVector2D Sum(0, 0);
            int32 N = 0;
            for (int32 S = 0; S < 12; ++S)
            {
                Doll.Figure->Resume(Clip, Rate, Doll.Figure->ClipLength() * float(S) / 12.0f);
                const TArray<FString> Names = Doll.Figure->PartNames();
                FBox Box(ForceInit);
                for (int32 I = 0; I < Doll.Figure->Parts().Num(); ++I)
                    if (const UStaticMeshComponent* P = Doll.Figure->Parts()[I]; P && P->IsVisible() && Names.IsValidIndex(I) && (Names[I] == TEXT("hp") || Names[I] == TEXT("bd")))
                        Box += P->CalcBounds(P->GetComponentTransform()).GetBox();
                if (Box.IsValid) { Sum += FVector2D(Box.GetCenter().X, Box.GetCenter().Y); ++N; }
            }
            const double Off = N ? (Sum / double(N) - FVector2D(Anchor.X, Anchor.Y)).Size() : -1.0;
            AddInfo(FString::Printf(TEXT("%s mean torso %.2f cm off the pedestal's point%s"), *Clip, Off, *Where));
            TestTrue(FString::Printf(TEXT("%s stays centred (%.2f cm)"), *Clip, Off) + Where, Off >= 0.0 && Off < 15.0);
            (void)Length;
        }
        TestTrue(TEXT("the pivot stays the build's") + Where, Doll.Pivot.Equals(Pivot0, 0.001));
        TestTrue(FString::Printf(TEXT("the feet do not move at a change of idle (%.2f cm)"), FeetOff) + Where, FeetOff < 0.1);
        TestTrue(FString::Printf(TEXT("the mean torso stays on the pedestal's point (%.2f cm)"), AnchorOff) + Where, AnchorOff < 0.1);
    }
    Portraits->ReleaseDoll();
    return !HasAnyErrors();
}
#endif
