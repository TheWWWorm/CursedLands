#if WITH_DEV_AUTOMATION_TESTS
// The co-op scenery stream (guest-parity-2026-11-16, AUD-42cb35c, AUD-15ef180, AUD-e127d00): a host map's
// levers, added .mob files and moved objects reach a guest's map built from the same zone.
#include "EIFormats_arena_terrain.h"
#include "EICoopGuest.h"
#include "EICoopSessionPlayerController.h"
#include "EIFormats_coop_snapshots.h"
#include "EIGameData.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIPlayGameMode.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Class.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopGuestSceneryTest, "CursedLands.Coop.Guest.Scenery",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopGuestSceneryTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World());
                Open && Open->IsOpen() && Open->CampaignId() == TEXT("cursed_lands"))
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("open base campaign supplies lever data"), Game && Data)) return false;
    const auto ChestSource = ei::Mob::load(Data->Game().readFile("maps/zone7chest.mob"));
    const auto Chest = std::find_if(ChestSource.objects.begin(), ChestSource.objects.end(), [](const ei::MobObject& Object)
    {
        return Object.kind == "LEVER" && Object.nid == 1000252;
    });
    if (!TestTrue(TEXT("stock authored chest is a real lever record"), Chest != ChestSource.objects.end())) return false;
    // Two copies of the chest under NIDs the stock file lacks; the stock one joins later by AddMob.
    constexpr int64 AddedId = 1000252, MovingId = 1000353, LockedId = 1000354;
    auto MovingSpec = *Chest;
    MovingSpec.nid = MovingId;
    MovingSpec.rotation = {};
    MovingSpec.position = {28, 28, 0};
    MovingSpec.leverState = 0;
    MovingSpec.leverStates = 2;
    MovingSpec.leverCycled = false;
    MovingSpec.leverScience = {1, 0, 0};
    auto LockedSpec = MovingSpec;
    LockedSpec.nid = LockedId;
    LockedSpec.position = {28, 34, 0};
    ei::Mob Fixture;
    Fixture.objects = {MovingSpec, LockedSpec};

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("campaign mode actor"), Mode)) return false;
    Mode->CurrentZone = TEXT("gz7g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone7");
    const auto Load = [&](AEIMapActor*& Out) -> bool
    {
        Out = World->SpawnActor<AEIMapActor>();
        if (!Out) return false;
        Out->SceneryFactory = [Fixture] { return Fixture; };
        Out->bCollision = true;
        Out->bWind = false;
        Out->TerrainFactory = [](const ei::ResArchive& Archive, const std::string& Name)
        {
            auto Terrain = ei::arena::courtyardHeader(Archive.read(ei::Terrain::resolvePrefix(Archive, Name) + ".mp"), false);
            if (Terrain)
            {
                Terrain->texturesCount = 0;
                Terrain->textureSize = Terrain->tileSize = 1;
                std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
                std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
            }
            return Terrain;
        };
        FString Error;
        if (!Out->LoadMap(Data->CampaignRoot(), TEXT("zone7"), TEXT("zone7"), false, false, Error))
        {
            AddError(Error);
            return false;
        }
        return true;
    };
    AEIMapActor *Host = nullptr, *Guest = nullptr;
    if (!Load(Host)) return false;
    Mode->Map = Host;
    if (!Load(Guest)) return false;
    AEILever *HostMoving = Host->FindLever(MovingId), *HostLocked = Host->FindLever(LockedId);
    AEILever *GuestMoving = Guest->FindLever(MovingId), *GuestLocked = Guest->FindLever(LockedId);
    if (!TestTrue(TEXT("both maps register both fixture levers"), HostMoving && HostLocked && GuestMoving && GuestLocked
        && HostMoving != GuestMoving && !Guest->FindLever(AddedId)))
        return false;
    TestNull(TEXT("scenery has no recurring reliable RPC"),
        AEICoopSessionPlayerController::StaticClass()->FindFunctionByName(TEXT("ClientGuestScenery")));
    const auto Ship = [this](const FEICoopGuestScenery& In)
    {
        const auto Packed=EICoopGuest::Pack(In);
        ei::coop::VisualSnapshotReceive Receiver;
        std::vector<uint8_t> Complete;
        constexpr size_t Chunk=ei::coop::VisualSnapshotSend::Chunk;
        const size_t Total=size_t(Packed.Num()), Count=(Total+Chunk-1)/Chunk;
        // Lose the first chunk. No partial state may be unpacked/applied.
        for(size_t I=1;I<Count;++I)
            TestFalse(TEXT("partial scenery stays hidden"),Receiver.accept(In.Epoch,In.Baseline,1,Total,I*Chunk,
                Packed.GetData()+I*Chunk,FMath::Min(Chunk,Total-I*Chunk),Complete));
        // An unchanged refresh with a newer serial repairs the loss, out of order.
        bool Ready=false;
        for(size_t I=Count;I>0;--I) {
            const size_t At=(I-1)*Chunk;
            Ready=Receiver.accept(In.Epoch,In.Baseline,2,Total,At,Packed.GetData()+At,FMath::Min(Chunk,Total-At),Complete);
            TestEqual(TEXT("scenery publishes only with its final missing chunk"),Ready,I==1);
        }
        TArray<uint8> Payload;Payload.Append(Complete.data(),int32(Complete.size()));
        FEICoopGuestScenery Out;
        TestTrue(TEXT("real scenery codec survives loss and reassembly"),Ready && EICoopGuest::Unpack(Out,Payload));
        return Out;
    };

    // The host's changes: a file added (AUD-15ef180), a switch under way, a locked lever, a moved object (SetCP).
    const uint32 LeversBefore = EICoopGuest::LeverSignature(*Host), ObjectsBefore = EICoopGuest::ObjectSignature(*Host);
    ei::Mob Added;
    TestTrue(TEXT("the stock chest file joins the host's zone"), Host->AddMob(TEXT("zone7chest.mob"), Added) != INDEX_NONE && Host->FindLever(AddedId));
    // AUD-c23426e: the same file again, in other letters, is refused before it is read.
    {
        const int32 Reads = Host->AddedMobReads, Spawns = Host->UnitSpawns.Num(), Files = Host->AddedMobs.Num();
        ei::Mob Again;
        TestEqual(TEXT("a repeated AddMob is refused"), Host->AddMob(TEXT("ZONE7CHEST.MOB"), Again), int32(INDEX_NONE));
        TestEqual(TEXT("a repeated AddMob reads no file (before: the whole file)"), Host->AddedMobReads, Reads);
        TestEqual(TEXT("and adds no units or files"), Host->UnitSpawns.Num() * 1000 + Host->AddedMobs.Num(), Spawns * 1000 + Files);
    }
    ei::Mob Repeat;
    TestTrue(TEXT("AddMobEx loads the same file again without its scripts"),
        Host->AddMob(TEXT("zone7chest.mob"), Repeat, EEIMobLoad::ObjectsOnly) != INDEX_NONE &&
        Host->AddedScripts.size() == 1);
    // CL-123: an added file's burning torch. The guest's presentation exists before the scenery arrives.
    ei::Mob Torches;
    TestTrue(TEXT("the stock quest file with torches joins the host's zone"), Host->AddMob(TEXT("z7q1.mob"), Torches) != INDEX_NONE);
    const int32 Burning = int32(std::count_if(Torches.objects.begin(), Torches.objects.end(), [](const ei::MobObject& O)
    {
        return O.kind == "TORCH" && O.torchStrength > 0.0f;
    }));
    TestTrue(TEXT("the added quest file has burning torches"), Burning > 0);
    auto* GuestParticles = World->SpawnActor<AEIParticles>();
    if (!TestNotNull(TEXT("guest presentation particles"), GuestParticles)) return false;
    HostMoving->SetState(1);
    HostLocked->Rules.enabled = false;
    HostLocked->Rules.science = {2, 5, 7};
    const ei::Vec3 Lifted{float(HostLocked->GetActorLocation().X / 100.0), float(-HostLocked->GetActorLocation().Y / 100.0), 2.0f};
    TestTrue(TEXT("the host moves an object as SetCP does"), Host->SetQueryObjectPosition(LockedId, Lifted));
    TestTrue(TEXT("a switch under way"), HostMoving->IsMoving() && HostMoving->State() == 1);
    TestTrue(TEXT("the levers' signature follows the change"), EICoopGuest::LeverSignature(*Host) != LeversBefore);
    TestTrue(TEXT("the objects' signature follows the move"), EICoopGuest::ObjectSignature(*Host) != ObjectsBefore);
    // PAR-65a6450: a switch sound alone (state and motion as sampled) changes the levers' signature, so its revision
    // carries the sound when it plays.
    {
        const uint32 Sampled = EICoopGuest::LeverSignature(*Host);
        const FString WasSound = HostLocked->SwitchSound;
        HostLocked->SwitchSound = TEXT("fixture-switch.wav");
        HostLocked->PlaySwitchSound();
        HostLocked->SwitchSound = WasSound;
        TestTrue(TEXT("a sounded switch changes the levers' signature (before: it waited for another change)"),
            EICoopGuest::LeverSignature(*Host) != Sampled);
    }

    bool bQuestApplied = false;
    const FEICoopGuestScenery First = Ship(EICoopGuest::CaptureScenery(*Host, 3, 7, 1, 1));
    TestTrue(TEXT("a whole snapshot is accepted from -1"), ei::coopguest::acceptScenery(First.Epoch, First.Baseline, 3, 7,
        First.LeverRevision, First.ObjectRevision, -1, -1, size_t(First.Levers.Num()), size_t(First.Objects.Num()), size_t(First.AddedMobs.Num())));
    TestTrue(TEXT("the guest takes the snapshot"), EICoopGuest::ApplyScenery(*Guest, First, true, bQuestApplied));
    TestTrue(TEXT("the added file's lever is on the guest map"), Guest->FindLever(AddedId) != nullptr);
    TestTrue(TEXT("the guest lists the host's added files"), Guest->AddedMobs == Host->AddedMobs);
    TestTrue(TEXT("guest receives the same AddMobEx modes"), Guest->AddedMobModes == Host->AddedMobModes);
    const int32 GuestReads = Guest->AddedMobReads;
    TestEqual(TEXT("each added burning torch has its fire and haze on the guest"), GuestParticles->NumHazes(), Burning);
    TestTrue(TEXT("the guest's switch is under way to the host's state"), GuestMoving->State() == 1 && GuestMoving->IsMoving());
    TestEqual(TEXT("the guest's collision takes the target at once"), GuestMoving->CollisionT(), HostMoving->CollisionT());
    TestFalse(TEXT("the locked lever cannot be used on the guest"), GuestLocked->IsUsable());
    TestTrue(TEXT("the science lock reaches the guest"), GuestLocked->Rules.science == HostLocked->Rules.science);
    TestTrue(TEXT("the moved object stands where the host's does"), GuestLocked->GetActorLocation().Equals(HostLocked->GetActorLocation(), 1.0));
    TestEqual(TEXT("the guest's scene changes are the host's"), int32(Guest->QuerySceneChanges().size()), int32(Host->QuerySceneChanges().size()));
    for (int32 I = 0; I < 400; ++I)
    {
        HostMoving->Tick(0.05f);
        GuestMoving->Tick(0.05f);
    }
    TestFalse(TEXT("both switches end"), HostMoving->IsMoving() || GuestMoving->IsMoving());
    TestEqual(TEXT("both end in the same pose"), GuestMoving->FigureT(), HostMoving->FigureT());

    // The same snapshot again changes nothing; a settled switch is taken as a settle.
    const int32 Switches = GuestMoving->Switches, Added0 = Guest->AddedSceneryParts;
    const FEICoopGuestScenery Again = Ship(EICoopGuest::CaptureScenery(*Host, 3, 7, 2, 2));
    TestTrue(TEXT("a repeated snapshot applies"), EICoopGuest::ApplyScenery(*Guest, Again, false, bQuestApplied));
    TestEqual(TEXT("no switch restarts"), GuestMoving->Switches, Switches);
    TestEqual(TEXT("replayed packet does not replay AddMobEx"), Guest->AddedMobReads, GuestReads);
    TestEqual(TEXT("no file is added twice"), Guest->AddedSceneryParts, Added0);
    TestEqual(TEXT("a repeated snapshot adds no second fire"), GuestParticles->NumHazes(), Burning);
    HostLocked->Restore(1, 1.0f, false);
    const FEICoopGuestScenery Settled = Ship(EICoopGuest::CaptureScenery(*Host, 3, 7, 3, -1));
    TestTrue(TEXT("a levers-only snapshot applies"), EICoopGuest::ApplyScenery(*Guest, Settled, false, bQuestApplied));
    TestTrue(TEXT("a settled lever settles at the host's pose"), GuestLocked->State() == 1 && !GuestLocked->IsMoving()
        && FMath::IsNearlyEqual(GuestLocked->FigureT(), HostLocked->FigureT()));

    {
        // CL-517: the guest sounds a switch through the host's own call (PlaySwitchSound) when the host's row counts
        // a switch it has not seen sounded (ei::coopguest::leverSounds); a fresh snapshot and a repeated row are silent
        // (before: the guest sounded whenever a row's state differed, a fresh join included).
        HostMoving->SwitchSound = GuestMoving->SwitchSound = TEXT("fixture-switch.wav");
        const int32 Played = GuestMoving->SwitchSoundsPlayed;
        TestEqual(TEXT("the fresh snapshot sounded no switch on the guest"), Played, 0);
        const int32 HostPlayed = HostMoving->SwitchSoundsPlayed;
        HostMoving->SetState(0);
        TestEqual(TEXT("the host's switch sounds"), HostMoving->SwitchSoundsPlayed, HostPlayed + 1);
        const FEICoopGuestScenery Sounded = Ship(EICoopGuest::CaptureScenery(*Host, 3, 7, 4, -1));
        TestTrue(TEXT("the switch's snapshot applies"), EICoopGuest::ApplyScenery(*Guest, Sounded, false, bQuestApplied));
        TestEqual(TEXT("the guest sounds the host's switch once"), GuestMoving->SwitchSoundsPlayed, Played + 1);
        TestEqual(TEXT("the guest has seen the host's count"), GuestMoving->SwitchSounds, HostMoving->SwitchSounds);
        const FEICoopGuestScenery Repeated = Ship(EICoopGuest::CaptureScenery(*Host, 3, 7, 5, -1));
        TestTrue(TEXT("the same rows again apply"), EICoopGuest::ApplyScenery(*Guest, Repeated, false, bQuestApplied));
        TestEqual(TEXT("a row already sounded stays silent"), GuestMoving->SwitchSoundsPlayed, Played + 1);
    }

    // AUD-d616d73: the lever AddMob brought in answers SetCP and a scripted removal like a zone lever (before: no
    // scenery binding; the actor stayed where it was and was never removed).
    if (AEILever* Brought = Host->FindLever(AddedId))
    {
        const FVector Was = Brought->GetActorLocation();
        const ei::Vec3 Moved{float(Was.X / 100.0) + 3.0f, float(-Was.Y / 100.0), 0.0f};
        TestTrue(TEXT("the host moves the added lever as SetCP does"), Host->SetQueryObjectPosition(AddedId, Moved));
        const FVector Now = Brought->GetActorLocation();
        TestTrue(FString::Printf(TEXT("the added lever's actor follows (%s -> %s)"), *Was.ToString(), *Now.ToString()),
            FMath::IsNearlyEqual(Now.X - Was.X, 300.0, 1.0) && FMath::IsNearlyEqual(Now.Y, Was.Y, 1.0));
        TestTrue(TEXT("a scripted removal is applied"), Host->RemoveQueryObject(AddedId));
        TestNull(TEXT("the removed lever is no longer registered"), Host->FindLever(AddedId));
        TestFalse(TEXT("and its actor is gone"), IsValid(Brought));
    }
    // Refusals: another world, an earlier baseline, a revision already taken, rows of an absent section.
    TestFalse(TEXT("another world's snapshot"), ei::coopguest::acceptScenery(2, 7, 3, 7, 4, -1, 3, 2, 1, 0, 0));
    TestFalse(TEXT("an earlier baseline's snapshot"), ei::coopguest::acceptScenery(3, 6, 3, 7, 4, -1, 3, 2, 1, 0, 0));
    TestFalse(TEXT("a revision already taken"), ei::coopguest::acceptScenery(3, 7, 3, 7, 3, -1, 3, 2, 1, 0, 0));
    TestFalse(TEXT("object rows without the section"), ei::coopguest::acceptScenery(3, 7, 3, 7, 4, -1, 3, 2, 1, 1, 0));
    return true;
}
#endif
