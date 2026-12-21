#if WITH_DEV_AUTOMATION_TESTS
#include "EIPortraits.h"
#include "EIUnit.h"
#include "EICoopReplica.h"
#include "EIUnitView.h"
#include "EICharacterView.h"
#include "EISaveGame.h"
#include "EIFigureComponent.h"
#include "EIGraphicsSettings.h"
#include "EIOptions.h"
#include "ProceduralMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Materials/MaterialInstanceDynamic.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopPortraitViewTest, "CursedLands.Coop.Player.ReadOnlyPortrait",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopPortraitViewTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("real native instance"), GI)) return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("real base campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("actual protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("actual isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto Unit = World->SpawnActor<AEIUnit>();
    auto Subject = World->SpawnActor<AActor>();
    auto Portraits = World->SpawnActor<AEIPortraits>();
    if (!TestTrue(TEXT("actual native source and plain presentation actor"), Unit && Subject && Portraits)) return false;
    Unit->bPlayerUnit = true;
    Unit->Prototype = TEXT("Human Hero");
    Unit->DisplayName = TEXT("Portrait fixture");
    Unit->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Unit->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("real original gear/model setup"), Unit->SetupGear(Look))) return false;
    auto View = EIUnitView::ReadNative(*Unit, {50, 1, 1, 1},
        {ei::unitview::NameKind::Literal, "Portrait fixture"}, true);
    auto Count = [&]() { int32 N = 0; for (TActorIterator<AEIUnit> It(World); It; ++It) ++N; return N; };
    const int32 UnitsBefore = Count();
    // AUD-79333a8: the stage's kept meshes (a released face's static mesh stayed in Keep).
    const auto KeptMeshes = [&Portraits] { int32 N = 0; for (const TObjectPtr<UObject>& O : Portraits->Keep) N += Cast<UStaticMesh>(O) ? 1 : 0; return N; };
    const int32 MeshesBefore = KeptMeshes();
    const ei::hud::Rect Cell{0, 0, 32, 32};
    TestNotNull(TEXT("normal native wrapper renders through shared view"), Portraits->Face(Unit, Cell, 1));
    auto Invalid = View;
    Invalid.feet[0] = std::numeric_limits<double>::quiet_NaN();
    TestNull(TEXT("invalid host values never publish a portrait"), Portraits->FaceView(Subject, Invalid, Cell, 1));
    TestEqual(TEXT("invalid record does not allocate a cache subject"), Portraits->NumFaces(), 1);
    TestNotNull(TEXT("plain actor renders identical copied look without a fake unit"), Portraits->FaceView(Subject, View, Cell, 1));
    TestEqual(TEXT("native and plain subjects retain separate caches"), Portraits->NumFaces(), 2);
    TestEqual(TEXT("presentation path constructs no gameplay units"), Count(), UnitsBefore);
    for(const float Scale:{1.f,2.4f,3.6f})
    {
        const ei::hud::Rect Foreign{400,525,34,57};
        TestNotNull(TEXT("foreign hero uses the same readonly face renderer at actual resolution"),Portraits->FaceView(Subject,View,Foreign,Scale,.2f,557.f));
        const auto Face=Portraits->Faces.FindByPredicate([Subject](const auto& Value){return Value.Subject.Get()==Subject;});
        if(!TestNotNull(TEXT("actual generic face cache exists"),Face))return false;
        TestEqual(TEXT("foreign portrait keeps source model scale"),Face->ModelScale,.2f);
        TestEqual(TEXT("foreign portrait uses source center Y"),Face->CenterY,557.f);
        TestTrue(TEXT("actual render target rasterizes at displayed width"),Face->Target && Face->Target->SizeX==FMath::RoundToInt(Foreign.w*Scale));
    }
    TestNotNull(TEXT("native defaults restore own placement on same subject"),Portraits->FaceView(Subject,View,Cell,1));
    const auto OwnFace=Portraits->Faces.FindByPredicate([Subject](const auto& Value){return Value.Subject.Get()==Subject;});
    TestTrue(TEXT("foreign cache cannot leak its scale into own portraits"),OwnFace && OwnFace->ModelScale==.3f && OwnFace->CenterY==548.f);
    // Campaign save8 from Suslanger. The body was trained across the thin-face threshold.
    Look.bUsePrototypeFace = true;
    if (!TestTrue(TEXT("campaign hero starts with the authored prototype"), Unit->SetupGear(Look))) return false;
    FEISavedUnit Agility;
    Unit->SaveState(Agility);
    Agility.Grants = {0, 0, 0};
    Agility.Build = FVector(0.0, 0.55, 0.90);
    Unit->RestoreState(Agility);
    const auto Trained = EIUnitView::ReadNative(*Unit, {50, 1, 1, 1},
        {ei::unitview::NameKind::Literal, "Portrait fixture"}, true);
    TestTrue(TEXT("restoring the Agility save keeps its trained body"), Unit->SpawnRecord.Complexion.Equals(Agility.Build));
    TestEqual(TEXT("trained campaign Zak still uses the original normal face"), Unit->Figure->PortraitFigure, FString(TEXT("infaunhumame2face")));
    TestTrue(TEXT("campaign face keeps the prototype morph values"), Unit->Figure->PortraitComplexion.Equals(Stats.Complexion));
    TestTrue(TEXT("read-only co-op portrait receives the same authored face"), Trained.appearance.portraitModel == "infaunhumame2face");
    TestTrue(TEXT("published body complexion stays independent of the face"), FMath::IsNearlyEqual(Trained.appearance.complexion[0], 0.0f)
        && FMath::IsNearlyEqual(Trained.appearance.complexion[1], 0.55f));
    for (const float Scale : {2.4f, 3.6f})
    {
        const auto Rect = ei::hud::faceRect(ei::hud::faceCell(0, 1));
        if (!TestNotNull(TEXT("campaign portrait draws"), Portraits->FaceView(Subject, Trained, Rect, Scale))) return false;
        const auto* Face = Portraits->Faces.FindByPredicate([Subject](const auto& Value) { return Value.Subject.Get() == Subject; });
        TestEqual(TEXT("normal face uses the authored projection at both resolutions"), Face->Capture->CustomProjectionMatrix.M[1][1],
            double(ei::hud::frustum(Rect).sy));
    }
    Look.bUsePrototypeFace = false;
    Look.Complexion = Agility.Build;
    if (!TestTrue(TEXT("noncampaign thin figure builds"), Unit->SetupGear(Look))) return false;
    TestEqual(TEXT("noncampaign thin figure retains its authored face"), Unit->Figure->PortraitFigure, FString(TEXT("infaunhumath2face")));
    TestTrue(TEXT("noncampaign face retains its chosen complexion"), Unit->Figure->PortraitComplexion.Equals(Look.Complexion));
    {
        // Same actor, body and outfit. A campaign face may be replaced by a custom multiplayer face.
        auto Sheet = EICharacterView::FromNative(Unit);
        auto& Face = Sheet.Look.appearance;
        Face.portraitModel = Trained.appearance.portraitModel;
        Face.portraitComplexion = Trained.appearance.portraitComplexion;
        if (!TestNotNull(TEXT("character doll with the campaign face"), Portraits->DollCharacter(&Sheet, 0, 2.4f))) return false;
        TestTrue(TEXT("authored face on the doll"), Portraits->CampDoll.Figure->PortraitComplexion.Equals(Stats.Complexion, 1.e-4));
        const int32 CountBefore = Portraits->DollsBuilt;
        Sheet.Look = EIUnitView::ReadLocalPortrait(*Unit);
        if (!TestNotNull(TEXT("same character with a chosen face"), Portraits->DollCharacter(&Sheet, 0, 2.4f))) return false;
        TestTrue(TEXT("the doll refreshes the face without a body change"),
            Portraits->CampDoll.Figure->PortraitComplexion.Equals(Agility.Build, 1.e-4));
        TestEqual(TEXT("the face alone rebuilds the doll once"), Portraits->DollsBuilt, CountBefore + 1);
        auto Display = Sheet.Look;
        Display.appearance.portraitComplexion = Trained.appearance.portraitComplexion;
        if (!TestNotNull(TEXT("inspecting the authored face"), Portraits->PanelFigureView(Subject, Display, Unit->Figure, 2.4f, 1))) return false;
        if (!TestNotNull(TEXT("inspecting the chosen face"), Portraits->PanelFigureView(Subject, Sheet.Look, Unit->Figure, 2.4f, 1))) return false;
        TestTrue(TEXT("the panel refreshes the face without a body change"),
            Portraits->PanelDoll.Figure->PortraitComplexion.Equals(Agility.Build, 1.e-4));
        Portraits->ReleaseDoll();
        Portraits->ReleasePanelFigure();
    }
    TestNotNull(TEXT("restore the native portrait before animation checks"), Portraits->FaceView(Subject, View, Cell, 1));
    auto PanelView=View;PanelView.hasPanelScale=true;PanelView.infoScale=1.37f;PanelView.altitude=.42f;
    PanelView.appearance.ownArmors=false;PanelView.appearance.armors.clear();PanelView.appearance.ownWeapons=false;PanelView.appearance.weapons.clear();
    PanelView.hasBody=true;PanelView.body[2]={-4,10,.1f,2,2,7};
    const auto BeforePanelTransform=Unit->GetActorTransform();const auto BeforePanelHP=Unit->HP;
    Unit->Figure->SetSpeaking(true);
    if (!TestNotNull(TEXT("host inspector draws the selected unit"), Portraits->PanelFigure(Unit, 2.4f, 1))) return false;
    TestTrue(TEXT("host preview copies the speaking unit's pose and mouth"),
        Portraits->PanelDoll.Figure->FollowsPose() && Portraits->PanelDoll.Figure->IsSpeaking());
    {
        // GAP-93e7eb4: a strike while running under direct control: the attack above, the gait's own clip below. Every part
        // of the panel's figure stands as the unit's does (before: the clip and its time alone, so the legs stood still).
        UEIFigureComponent* Shown = Unit->Figure;
        const FString Idle = Shown->CurrentClip();
        const FString Run = Shown->FindClip({TEXT("crun"), TEXT("crun01")});
        if (!TestTrue(TEXT("the hero strikes and runs"), Unit->PlayAction(TEXT("attack")) > 0.0f && !Run.IsEmpty())) return false;
        const FString Strike = Shown->CurrentClip();
        Shown->Resume(Strike, 1.0f, Shown->ClipLength() * 0.5f);
        FEIFigureGait Gait;
        Gait.Clip = Run;Gait.Pose.weight = 1;Gait.Pose.phase = .2f;Gait.Moving = Gait.Running = true;Gait.Speed = 3;
        Shown->RestoreDirectGait(Gait);
        // GAP-7899f8c: wounds and a cut limb taken on the field show on the panel's figure too, in single play as well.
        const int32 OldSevered = EIOptions::Get("gfx_severed_limbs");
        EIOptions::Set("gfx_severed_limbs", 1);
        ON_SCOPE_EXIT { EIOptions::Set("gfx_severed_limbs", OldSevered); };
        if (!TestTrue(TEXT("severed limbs are shown"), EIGraphicsSettings::On("gfx_severed_limbs"))) return false;
        const uint8 Hurt[6] = {1, 0, 3, 0, 2, 0}, Whole[6] = {0, 0, 0, 0, 0, 0};
        constexpr int32 Cut = 1 << 2;
        Shown->SetWounds(Hurt);
        Shown->SetSevered(Cut, false);
        if (!TestNotNull(TEXT("the panel draws the striking unit"), Portraits->PanelFigure(Unit, 2.4f, 1))) return false;
        const UEIFigureComponent* Doll = Portraits->PanelDoll.Figure;
        int32 Legs = 0;
        for (const FString& Name : Shown->PartNames())
        {
            FQuat Authored, Drawn;
            if (Shown->AuthoredPartRotation(Name, Authored) && Shown->ShownPartRotation(Name, Drawn)) Legs += Authored.Equals(Drawn, 1e-3f) ? 0 : 1;
        }
        TestTrue(TEXT("the run moves parts the strike's clip does not"), Legs > 0);
        const auto& Ours = Doll->Parts();
        const auto& Theirs = Shown->Parts();
        int32 Apart = 0;
        for (int32 I = 0; I < FMath::Min(Ours.Num(), Theirs.Num()); ++I)
            Apart += Ours[I]->GetRelativeLocation().Equals(Theirs[I]->GetRelativeLocation(), 0.01)
                && Ours[I]->GetRelativeRotation().Quaternion().Equals(Theirs[I]->GetRelativeRotation().Quaternion(), 1e-3) ? 0 : 1;
        TestTrue(TEXT("the panel's figure has the unit's parts"), Ours.Num() > 0 && Ours.Num() == Theirs.Num());
        TestEqual(TEXT("and each stands as the unit's does"), Apart, 0);
        TestTrue(TEXT("the panel's figure shows the unit's wounds"), FMemory::Memcmp(Doll->WoundLevelsShown(), Hurt, sizeof(Hurt)) == 0);
        // GH-352: copying the six levels alone can leave a clean preview. Check the actual capture materials.
        TestTrue(TEXT("the field figure paints the wound layer"), Shown->WoundedParts() > 0);
        TestTrue(TEXT("the panel paints the wound layer"), Doll->WoundedParts() > 0);
        for (const auto& Skin : Portraits->UnlitSkins)
        {
            float On = 0;
            if (Skin.Value && Skin.Value->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("WoundOn")), On))
                TestEqual(TEXT("the wound did not stain a shared skin"), On, 0.0f);
        }
        TestEqual(TEXT("and its cut limb"), Doll->SeveredMask(), Cut);
        Shown->SetWounds(Whole);
        Shown->SetSevered(0, false);
        Shown->RestoreDirectGait(FEIFigureGait());
        if (!Idle.IsEmpty()) Shown->Resume(Idle, 1.0f, 0.0f);
        Portraits->PanelFigure(Unit, 2.4f, 1);
        TestTrue(TEXT("a healed unit's panel figure is whole again"),
            FMemory::Memcmp(Portraits->PanelDoll.Figure->WoundLevelsShown(), Whole, sizeof(Whole)) == 0 && Portraits->PanelDoll.Figure->SeveredMask() == 0);
        TestEqual(TEXT("healing clears the painted layer"), Portraits->PanelDoll.Figure->WoundedParts(), 0);
    }
    {
        // GAP-60bc08f: the stage captures the parts drawn as morph meshes (a Will-o'-wisp's are all such).
        const FEIUnitStats WispStats = Data->UnitStats(TEXT("willowispm1"));
        auto* Wisp = World->SpawnActor<AEIUnit>();
        if (!TestTrue(TEXT("a Will-o'-wisp"), Wisp && WispStats.bFound)) return false;
        Wisp->Prototype = TEXT("willowispm1");
        Wisp->ApplyStats(WispStats);
        FEIUnitSpawn WispLook;
        WispLook.Prototype = Wisp->Prototype;
        WispLook.Template = WispStats.Figure;
        WispLook.Complexion = WispStats.Complexion;
        if (!TestTrue(TEXT("its figure has morph parts"), Wisp->SetupGear(WispLook) && Wisp->Figure->MorphPartCount() > 0)) return false;
        if (!TestNotNull(TEXT("the panel draws the wisp"), Portraits->PanelFigure(Wisp, 2.4f, 1))) return false;
        int32 Captured = 0;
        for (const auto& Part : Portraits->PanelDoll.Capture->ShowOnlyComponents) Captured += Cast<UProceduralMeshComponent>(Part.Get()) ? 1 : 0;
        TestEqual(TEXT("the capture shows every morph part"), Captured, Portraits->PanelDoll.Figure->MorphPartCount());
        Wisp->Destroy();
        Portraits->PanelFigure(Unit, 2.4f, 1);
    }
    {
        // GH-364: the same body, equipment and prototype with only the story face changed.
        auto* Naya = World->SpawnActor<AEIUnit>();
        Naya->Prototype = TEXT("Human Mercenary Thief");
        const auto NayaStats = Data->UnitStats(Naya->Prototype);
        Naya->ApplyStats(NayaStats);
        FEIUnitSpawn Twin;
        Twin.Prototype = Naya->Prototype;
        Twin.Template = NayaStats.Figure;
        Twin.Complexion = NayaStats.Complexion;
        if (!TestTrue(TEXT("Naya's own model"), Naya->SetupGear(Twin))) return false;
        auto Shown = EIUnitView::ReadLocalPortrait(*Naya);
        if (!TestNotNull(TEXT("Naya in the panel"), Portraits->PanelFigure(Naya, 2.4f, 1))) return false;
        const FString Named = Naya->Figure->PortraitTexture;
        TestEqual(TEXT("original face on the unit panel"), Portraits->PanelDoll.Figure->PortraitTexture, Named);
        auto Sheet = EICharacterView::FromNative(Naya);
        if (!TestNotNull(TEXT("original face on the camp doll"), Portraits->DollCharacter(&Sheet, 0, 2.4f))) return false;
        const int32 OriginalDolls = Portraits->DollsBuilt;
        Portraits->DollCharacter(&Sheet, 0.1f, 2.4f);
        TestEqual(TEXT("turning reuses the same doll"), Portraits->DollsBuilt, OriginalDolls);
        Sheet.Look.appearance.skin = ei::gear::PlainSkin;
        if (!TestNotNull(TEXT("same character with a plain face"), Portraits->DollCharacter(&Sheet, 0, 2.4f))) return false;
        TestTrue(TEXT("doll shows the race's plain face"), Portraits->CampDoll.Figure->PortraitTexture.EndsWith(TEXT("15")));
        TestEqual(TEXT("changing the skin rebuilds exactly one doll"), Portraits->DollsBuilt, OriginalDolls + 1);
        Shown.appearance.skin = ei::gear::PlainSkin;
        if (!TestNotNull(TEXT("story face in the same slot"), Portraits->PanelFigureView(Naya, Shown, Naya->Figure, 2.4f, 1))) return false;
        TestTrue(TEXT("panel shows the race's plain face"), Portraits->PanelDoll.Figure->PortraitTexture.EndsWith(TEXT("15")));
        Shown.appearance.skin = -1;
        Portraits->PanelFigureView(Naya, Shown, Naya->Figure, 2.4f, 1);
        TestEqual(TEXT("switching only the face invalidates the cached panel"), Portraits->PanelDoll.Figure->PortraitTexture, Named);
        Sheet.Look.appearance.skin = -1;
        Portraits->DollCharacter(&Sheet, 0.2f, 2.4f);
        TestEqual(TEXT("the named face comes back"), Portraits->CampDoll.Figure->PortraitTexture, Named);
        Portraits->ReleaseDoll();
        Naya->Destroy();
    }
    auto* Replica = World->SpawnActor<AEICoopReplica>();
    if (!TestNotNull(TEXT("guest has a displayed replica"), Replica)) return false;
    if (!TestTrue(TEXT("replica has the same figure as the published look"), Replica->Figure->SetupGear(
        Look.Template, Look.Prototype, Look.Texture, Look.Complexion, Look.Parts))) return false;
    Replica->Figure->SetSpeaking(true);
    const uint8 ShownWounds[6] = {0, 2, 0, 0, 0, 0};
    Replica->Figure->SetWounds(ShownWounds);
    if (!TestNotNull(TEXT("guest inspector draws the displayed replica"),
        Portraits->PanelFigureView(Replica, PanelView, Replica->Figure, 2.4f, 1))) return false;
    TestTrue(TEXT("the guest inspector follows the shown body's per-part pose"), Portraits->PanelDoll.Figure->FollowsPose());
    TestTrue(TEXT("guest preview copies speech"), Portraits->PanelDoll.Figure->IsSpeaking());
    TestEqual(TEXT("guest preview copies the displayed wound"), Portraits->PanelDoll.Figure->WoundLevelsShown()[1], uint8(2));
    TestTrue(TEXT("the guest preview paints the wound layer"), Portraits->PanelDoll.Figure->WoundedParts() > 0);
    Replica->Figure->SetSpeaking(false);
    Portraits->PanelFigureView(Replica, PanelView, Replica->Figure, 2.4f, 1);
    TestFalse(TEXT("guest preview ends speech with its source"), Portraits->PanelDoll.Figure->IsSpeaking());
    TestTrue(TEXT("actual runtime ruler/altitude used without prototype inference"),Portraits->PanelViewInfo==1.37f && Portraits->PanelViewAltitude==.42f);
    const int32 PanelBuilt=Portraits->PanelFiguresBuilt;
    PanelView.appearance.ownArmors=true;PanelView.appearance.armors.clear();PanelView.appearance.ownWeapons=true;PanelView.appearance.weapons.clear();
    TestNotNull(TEXT("explicitly bare panel look is supported"),Portraits->PanelFigureView(Subject,PanelView,Unit->Figure,3.6f,.5f));
    TestTrue(TEXT("display resize updates actual panel target without gameplay mutation"),Portraits->PanelDoll.K==3.6f && Unit->GetActorTransform().Equals(BeforePanelTransform) && Unit->HP==BeforePanelHP);
    TestEqual(TEXT("gear-semantic panel cache cannot reuse prototype equipment"),Portraits->PanelFiguresBuilt,PanelBuilt+1);
    // The exact plate from the Suslanger replay spends regeneration charges while worn.
    // Its read-only equipment panel must keep the render target as the host sends those updates.
    PanelView.appearance.armors = {"uniquegipathadagan plate.adamantium|regeneration{ic;e2;e2;e2}@0~198.0"};
    PanelView.appearance.weapons = {"spiked club.meteoric@3186.375"};
    auto* Equipped = Portraits->PanelFigureView(Subject, PanelView, Unit->Figure, 3.6f, 1.0f);
    if (!TestNotNull(TEXT("equipped guest preview builds"), Equipped)) return false;
    const auto* EquippedTarget = Portraits->PanelDoll.Target;
    const int32 EquippedBuilds = Portraits->PanelFiguresBuilt;
    FEICharacterView EquippedSheet;
    EquippedSheet.Ready = true;
    EquippedSheet.Equipment.Entity = PanelView.identity.entity;
    EquippedSheet.Equipment.Epoch = PanelView.identity.epoch;
    EquippedSheet.Look = PanelView;
    if (!TestNotNull(TEXT("guest's equipped camp doll"), Portraits->DollCharacter(&EquippedSheet, 0, 3.6f))) return false;
    const int32 EquippedDolls = Portraits->DollsBuilt;
    PanelView.appearance.armors[0] = "uniquegipathadagan plate.adamantium|regeneration{ic;e2;e2;e2}@0~196.5";
    PanelView.appearance.weapons[0] = "spiked club.meteoric@3192.125";
    TestTrue(TEXT("wear and spent charges keep the live preview and render target"),
        Portraits->PanelFigureView(Subject, PanelView, Unit->Figure, 3.6f, 1.0f) == Equipped
            && Portraits->PanelDoll.Target == EquippedTarget);
    TestEqual(TEXT("equipment state updates do not rebuild the guest preview"), Portraits->PanelFiguresBuilt, EquippedBuilds);
    EquippedSheet.Look = PanelView;
    Portraits->DollCharacter(&EquippedSheet, 0, 3.6f);
    TestEqual(TEXT("wear and spent charges keep the guest's camp doll"), Portraits->DollsBuilt, EquippedDolls);
    const int32 BeforeReplacement = Portraits->PanelFiguresBuilt;
    PanelView.appearance.armors[0] = "hadagan highest plate.steel";
    TestNotNull(TEXT("changing layers still draws the updated preview"),
        Portraits->PanelFigureView(Subject, PanelView, Unit->Figure, 3.6f, 1.0f));
    TestEqual(TEXT("changing the worn plate rebuilds the guest preview"), Portraits->PanelFiguresBuilt, BeforeReplacement + 1);
    EquippedSheet.Look = PanelView;
    Portraits->DollCharacter(&EquippedSheet, 0, 3.6f);
    TestEqual(TEXT("the new plate rebuilds the doll once"), Portraits->DollsBuilt, EquippedDolls + 1);
    Portraits->ReleaseDoll();
    PanelView.hasPanelScale=false;
    TestNull(TEXT("missing host display metadata cannot invent a prototype ruler"),Portraits->PanelFigureView(Subject,PanelView,nullptr,1,1));
    TestNull(TEXT("unavailable panel releases its actual capture"),Portraits->PanelDoll.Figure);
    Portraits->AnimateView(Subject, View, true, .016f);
    const int32 Nods = Portraits->MotionsBegun[0];
    Portraits->AcknowledgeView(Subject, 1);
    TestEqual(TEXT("read-only subject uses normal acknowledgement motion"), Portraits->MotionsBegun[0], Nods + 1);
    TestTrue(TEXT("no HP mutation from portrait expression"), Unit->HP == View.health);
    // Body fallback keys must preserve explicit gear/fallback semantics too.
    View.appearance.portraitModel.clear();
    View.appearance.portraitTexture.clear();
    View.appearance.ownWeapons = false;
    View.appearance.weapons.clear();
    TestNotNull(TEXT("actual full body portrait fallback"), Portraits->FaceView(Subject, View, Cell, 1));
    const int32 Built = Portraits->BodyFacesBuilt;
    View.appearance.ownWeapons = true;
    TestNotNull(TEXT("explicitly bare look rebuilds"), Portraits->FaceView(Subject, View, Cell, 1));
    TestEqual(TEXT("empty override does not reuse prototype gear portrait"), Portraits->BodyFacesBuilt, Built + 1);
    Portraits->RetainViews({Subject});
    TestEqual(TEXT("generic retain drops only unshown subject"), Portraits->NumFaces(), 1);
    Subject->Destroy();
    Portraits->RetainViews({});
    TestEqual(TEXT("dead presentation actor cache released"), Portraits->NumFaces(), 0);
    TestEqual(TEXT("released faces leave no kept mesh behind (before: one per face built)"), KeptMeshes(), MeshesBefore);
    TestEqual(TEXT("all view-only operations avoid gameplay spawning"), Count(), UnitsBefore);
    return true;
}
// CL-520: the revive prompt names a unit as its view does on every seat. The host read the actor's DisplayName, the
// guest LocalizedName of its view; a unit named from its prototype (DisplayName the anchor of that source, as at spawn)
// is now named by the same LocalizedName on both: the host through ReadNative of its unit, the guest through the record
// the wire sends (EICoopViewWire ReadNative with the same name source).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopRevivePromptNameTest, "CursedLands.Coop.Architecture.RevivePromptName",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopRevivePromptNameTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("real native instance"), GI)) return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("real base campaign database"), Data && Data->IsOpen())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    AEIUnit* Unit = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("a unit"), Unit)) return false;
    Unit->Prototype = TEXT("Human Hero");
    // Named from its prototype; the shown text is the anchor the spawn wrote (here not the title itself).
    Unit->SetNameSource(TEXT("stale label"), {ei::unitview::NameKind::PrototypeTitle, "Human Hero"});
    const FString Title = Data->UnitTitle(TEXT("Human Hero"));
    if (!TestFalse(TEXT("the title is known"), Title.IsEmpty())) return false;
    const FString Host = EIUnitView::RevivePrompt(EIUnitView::ReadNative(*Unit, {}, Unit->ReadNameSource(), true), World);
    const FString Guest = EIUnitView::RevivePrompt(EIUnitView::ReadNative(*Unit, {7, 1, 1, 1}, Unit->ReadNameSource(), true), World);
    TestEqual(TEXT("host and guest prompts name the unit alike"), Host, Guest);
    TestTrue(TEXT("by the unit's localized title"), Host.Contains(Title));
    TestFalse(TEXT("not the actor's stale DisplayName (before: the host's prompt)"), Host.Contains(TEXT("stale label")));
    // A name the unit was given (DisplayName moved off its anchor) is a literal on both seats.
    Unit->DisplayName = TEXT("Given name");
    TestTrue(TEXT("a given name shows on both"), EIUnitView::RevivePrompt(EIUnitView::ReadNative(*Unit, {}, Unit->ReadNameSource(), true), World).Contains(TEXT("Given name")));
    return !HasAnyErrors();
}

// PAR-d822105: an Arena commander bust (SlotFigure with bBust) gives its face its own skins (SlotSkin with bFace, not
// cached) and keeps them in the stage's Keep; the view's release let the figure, capture and target go but not those
// skins, so each time a bust left the screen and came back Keep grew by them for the world's life.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBustFaceSkinReleasedTest, "CursedLands.Coop.Player.BustFaceSkinReleased",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIBustFaceSkinReleasedTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("real native instance"), GI)) return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("real base campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("actual protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto Unit = World->SpawnActor<AEIUnit>();
    auto Portraits = World->SpawnActor<AEIPortraits>();
    if (!TestTrue(TEXT("a unit and the stage"), Unit && Portraits)) return false;
    Unit->bPlayerUnit = true;
    Unit->Prototype = TEXT("Human Hero");
    Unit->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Unit->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("the hero's model"), Unit->SetupGear(Look))) return false;
    const auto KeptSkins = [&Portraits] { int32 N = 0; for (const TObjectPtr<UObject>& O : Portraits->Keep) N += Cast<UMaterialInstanceDynamic>(O) ? 1 : 0; return N; };
    const auto ShowAndRelease = [&] {
        Portraits->SlotFigure(TEXT("commander0"), Unit, FIntPoint(96, 96), 0.0f, true, FLinearColor::Transparent);
        const auto* View = Portraits->SlotViews.Find(TEXT("commander0"));
        const int32 Faces = View ? View->FaceSkins.Num() : -1;
        Portraits->RetainSlotFigures({});
        return Faces;
    };
    const int32 Faces = ShowAndRelease();
    if (!TestTrue(TEXT("the bust has its own face skins"), Faces > 0)) return false;
    const int32 After1 = KeptSkins();
    ShowAndRelease();
    ShowAndRelease();
    TestEqual(TEXT("showing the bust again keeps no more skins (before: its face skins piled up)"), KeptSkins(), After1);
    return !HasAnyErrors();
}

#endif
