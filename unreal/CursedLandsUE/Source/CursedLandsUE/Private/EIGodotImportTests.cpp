// The Godot save import's copy into the UObjects (EIGodotImport.cpp); the decoder and the
// mapping have native tests (EIFormats/tests/godotimport_tests.cpp).
#include "EIGodotImport.h"
#include "EITornadoes.h"
#include <algorithm>
#include <stdexcept>
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "EIText.h"
#include "EISaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportFillTest, "CursedLands.GodotImport.Fill",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FEIGodotImportFillTest::RunTest(const FString& Parameters)
{
    using namespace ei::godotimport;
    Archive A;
    A.campaignId = "lost_in_astral";
    A.money = 77;
    A.gameHours = 33.5;
    A.worldHour = 9.5;
    A.vars = {{"q.gz1g.q0g", 2.0f}};
    A.bag = {{"apple", 2}, {"knife", 1}};
    A.currentParty = "Shaina";
    A.camera = true;
    A.cameraAt[0] = 21.5f; A.cameraAt[1] = 5.5f; A.cameraAt[2] = -138.5f;
    A.cameraYawRad = FMath::DegreesToRadians(-30.0f);
    A.cameraDistanceM = 24.0f;
    Unit Hero;
    Hero.x = 149.5f; Hero.y = 184.75f; Hero.yaw = -57.0f; Hero.prototype = "Human Hero"; Hero.recomputePools = true;
    Hero.armors = {"shirt.wool"}; Hero.armorWear = {1.5f}; Hero.skills = {1, 2, 3, 4, 5, 6}; Hero.grants = {3, 0, 0};
    Hero.campChoice = "a|hero|str,dex,science|science";  // AUD-c4f7d0d
    A.party = {Hero};
    A.current.id = "gz1g"; A.current.map = "zone1"; A.current.mob = "zone1";
    Unit Guard;
    Guard.present = true; Guard.x = 10.0f; Guard.y = 20.0f; Guard.scriptHidden = true; Guard.placement = 0.25f;
    Guard.phaseBlowIn = 0.1f;
    Guard.phaseBlowParty = 0;
    Guard.phaseBlowReach2 = 4.0f;
    Guard.phaseBlowLands = Guard.phaseBlowBackstab = true;
    Unit Gone;
    Gone.present = false; Gone.looted = true;
    Unit Left;
    Left.untouched = true;
    A.current.units = {Guard, Gone, Left};
    Unit Body;  // AUD-37e8e0c: the host's LMP body
    Body.prototype = "Human Hero"; Body.dead = true; Body.lmpOwner = 0; Body.loot = {"money[5]", "potion.a[2]"}; Body.x = 5.0f; Body.y = 6.0f;
    A.current.lmpBodies = {Body};
    A.current.diplomacy.assign(1024, 1);
    SceneObject Hidden;
    Hidden.nid = 5; Hidden.hidden = true;
    Hidden.hasPosition = true; Hidden.x = 1.0f; Hidden.y = 2.0f; Hidden.z = 3.0f;
    A.current.sceneObjects = {Hidden};
    A.current.sceneState = true;
    // AUD-00afbe9: the zone's script sources come over to the save's world-effect journal.
    FxCommand Fire;
    Fire.name = "CreatePointLight"; Fire.id = 5;
    for (int I = 0; I < 8; ++I) { ScriptValue V; V.kind = 1; V.num = float(I == 0 ? 5 : I); Fire.args.push_back(V); }
    A.current.fx = {Fire};
    A.current.fxState = true;
    A.current.fxAuto = -4;
    Zone Other;
    Other.id = "bz1g"; Other.map = "basegipat"; Other.mob = "basecam"; Other.left = 12.25;
    Other.units = {Guard};
    A.zones = {Other};
    UEISaveGame* Save = NewObject<UEISaveGame>();
    EIGodotImport::FillSave(*Save, A, TEXT("C:/Spiel Ordner/Игра"));
    TestTrue(TEXT("marked imported"), Save->bImportedGodot);
    TestTrue(TEXT("script world effects restore"), Save->bScriptWorldFx && Save->ScriptFxAuto == -4 && Save->ScriptWorldFx.Num() == 1
        && Save->ScriptWorldFx[0].Name == TEXT("CreatePointLight") && Save->ScriptWorldFx[0].Id == 5 && Save->ScriptWorldFx[0].Args.Num() == 8
        && Save->ScriptWorldFx[0].Args[0].Kind == 1 && Save->ScriptWorldFx[0].Args[0].Num == 5.0f);
    TestEqual(TEXT("campaign"), Save->CampaignId, FString(TEXT("lost_in_astral")));
    TestEqual(TEXT("root keeps a path with spaces and non-ASCII"), Save->CampaignRoot, FString(TEXT("C:/Spiel Ordner/Игра")));
    TestEqual(TEXT("money"), Save->Money, 77);
    TestEqual(TEXT("clock"), Save->GameHours, 33.5);
    TestEqual(TEXT("bag counts"), Save->Bag.FindRef(TEXT("apple")), 2);
    TestEqual(TEXT("var"), Save->ScriptVars.FindRef(TEXT("q.gz1g.q0g")), 2.0f);
    TestEqual(TEXT("current party"), Save->CurrentParty, FString(TEXT("Shaina")));
    TestTrue(TEXT("quest bags on"), Save->bQuestBags);
    TestEqual(TEXT("zone map"), Save->Map, FString(TEXT("zone1")));
    TestTrue(TEXT("camera x and y"), FVector::Dist(Save->CameraAt, FVector(2150.0, -13850.0, 550.0)) < 0.1);
    TestEqual(TEXT("camera yaw: CameraRig's -30 is Unreal's -60"), Save->CameraYaw, -60.0f, 0.001f);
    TestEqual(TEXT("camera distance"), Save->CameraDistance, 2400.0f, 0.001f);
    TestEqual(TEXT("party"), Save->Party.Num(), 1);
    TestTrue(TEXT("x and y in centimetres, Unreal's y flipped"), FVector::Dist(Save->Party[0].Location, FVector(14950.0, -18475.0, 0.0)) < 0.1);
    TestTrue(TEXT("the ground is left to the load"), Save->Party[0].bImportGround);
    TestTrue(TEXT("pools left to the load"), Save->Party[0].bImportPools);
    TestEqual(TEXT("yaw"), Save->Party[0].Yaw, -57.0f, 0.001f);
    TestEqual(TEXT("the LiA clerk receipt (AUD-c4f7d0d)"), Save->Party[0].CampChoice, FString(TEXT("a|hero|str,dex,science|science")));
    TestEqual(TEXT("wear stays apart"), Save->Party[0].ArmorWear.Num(), 1);
    TestEqual(TEXT("record list"), Save->Units.Num(), 3);
    TestTrue(TEXT("the host's LMP body lies dead, its to loot (AUD-37e8e0c)"), Save->LmpBodies.Num() == 1 && Save->LmpBodies[0].bDead
        && Save->LmpBodies[0].LmpBodyOwner == 0 && Save->LmpBodies[0].Loot == TArray<FString>({TEXT("money[5]"), TEXT("potion.a[2]")}));
    TestTrue(TEXT("hidden"), Save->Units[0].bScriptHidden);
    TestEqual(TEXT("pending blow reach squared in centimetres"), Save->Units[0].PhaseBlowReach2, 40000.0f);
    TestTrue(TEXT("imported backstab belongs to the pending hit"), Save->Units[0].bPhaseBlowBackstab);
    TestEqual(TEXT("missing reach stays unset"), Save->Units[1].PhaseBlowReach2, -1.0f);
    TestEqual(TEXT("placement"), Save->Units[0].ImportPlacement, 0.25f, 0.0001f);
    TestTrue(TEXT("looted"), !Save->Units[1].bPresent && Save->Units[1].bLooted);
    TestTrue(TEXT("untouched"), Save->Units[2].bImportUntouched);
    TestEqual(TEXT("diplomacy"), Save->Diplomacy.Num(), 1024);
    TestTrue(TEXT("hidden scenery"), Save->ScriptSceneObjects.Num() == 1 && Save->ScriptSceneObjects[0].bImportHidden && Save->ScriptSceneObjects[0].bHasPosition);
    // Audit 2026-11-10 P2: a moved object's point stays in original coordinates (SetCP (1, 2, 3)), as a
    // native save keeps it for AEIMapActor's object API, not Unreal centimetres ((100, -200, 300)).
    if (Save->ScriptSceneObjects.Num() == 1)
        TestEqual(TEXT("moved object in original coordinates"), Save->ScriptSceneObjects[0].Position, FVector(1.0, 2.0, 3.0));
    // A visited zone is a whole snapshot, as UEICampaignSubsystem::RestoreZones reads it.
    TestEqual(TEXT("zones"), Save->Zones.Num(), 1);
    if (Save->Zones.Num() == 1)
    {
        const UEISaveGame* Stored = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Save->Zones[0].Bytes));
        TestTrue(TEXT("zone snapshot reads back"), Stored != nullptr);
        if (Stored)
        {
            TestEqual(TEXT("zone campaign"), Stored->CampaignId, FString(TEXT("lost_in_astral")));
            TestEqual(TEXT("zone id"), Stored->Zone, FString(TEXT("bz1g")));
            TestEqual(TEXT("zone left: its absence clock"), Stored->GameHours, 12.25);
            TestEqual(TEXT("zone units"), Stored->Units.Num(), 1);
        }
    }
    // The whole save survives the engine's own serialization.
    TArray<uint8> Bytes;
    TestTrue(TEXT("serializes"), UGameplayStatics::SaveGameToMemory(Save, Bytes));
    const UEISaveGame* Back = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    TestTrue(TEXT("reads back"), Back && Back->bImportedGodot && Back->Units.Num() == 3 && Back->Units[0].bScriptHidden && Back->Zones.Num() == 1);
    // The notice: nothing to say, imported only, and a refusal with its reason.
    EIGodotImport::FReport Report;
    TestTrue(TEXT("no notice for nothing"), EIGodotImport::NoticeText(Report).IsEmpty());
    Report.Imported = 3;
    TestTrue(TEXT("count shown"), EIGodotImport::NoticeText(Report).Contains(TEXT("3")));
    Report.Refused = 1;
    Report.Reasons = {TEXT("Reason one.")};
    TestTrue(TEXT("refusal shown with its reason"), EIGodotImport::NoticeText(Report).Contains(TEXT("Reason one.")));
    Archive Pets;
    Pets.campaignId = "cursed_lands";
    Pets.current.id = "gz1g";
    Unit TamedNpc;
    TamedNpc.tameStage = 3;
    TamedNpc.side = 7;
    Unit Pet = TamedNpc;
    Pet.petRecord = true;
    Pet.prototype = "Human Hero";
    Pets.party = {Hero, Pet};
    Pets.current.units = {TamedNpc};
    UEISaveGame* PetSave = NewObject<UEISaveGame>();
    EIGodotImport::FillSave(*PetSave, Pets, TEXT("C:/reference"));
    TestTrue(TEXT("Godot's explicit pet roster supplies pet ownership"), PetSave->Party[1].IsPet());
    TestFalse(TEXT("Godot zone stage alone cannot supply pet ownership"), PetSave->Units[0].IsPet());
    Bytes.Reset();
    TestTrue(TEXT("imported ownership serializes into native save"), UGameplayStatics::SaveGameToMemory(PetSave, Bytes));
    const UEISaveGame* PetBack = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    TestTrue(TEXT("Godot pet survives a subsequent native save"), PetBack && PetBack->Party[1].IsPet() && !PetBack->Units[0].IsPet());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportPetProgressTest, "CursedLands.GodotImport.PetProgressAndStats",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGodotImportPetProgressTest::RunTest(const FString& Parameters)
{
    using namespace ei::godotimport;
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
            {
                Game = Open->GetGameInstance();
                break;
            }
    auto* Data = Game ? Game->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
    if (!TestTrue(TEXT("base campaign data is open"), Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated pet fixture world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    auto* Mode = World->SpawnActor<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("native campaign game mode"), Mode)) return false;

    Unit Pet;
    Pet.prototype = "Human Hero";
    Pet.lookTemplate = "unhuma";
    Pet.lookTexture = "default0";
    Pet.petRecord = Pet.noPosition = Pet.recomputePools = true;
    Pet.side = Pet.tameSide = 0;
    Pet.tameStage = 3;
    Pet.experience = 120.5f;
    Pet.totalExperience = 500.25f;
    Pet.experienceDebt = 7.5f;
    Pet.petXp = {true, 19, 27, 35, 11, 13};
    Pet.importStats.resize(42);
    Pet.importStats[0] = Pet.importStats[1] = 61;
    Pet.importStats[2] = Pet.importStats[3] = 39;
    Pet.importStats[4] = 0x3f800000;  // nonzero movement tuning
    Pet.importStats[6] = Pet.importStats[7] = Pet.importStats[8] = Pet.importStats[9] = 0x3f800000;
    Pet.importStats[41] = 37 << 16;   // authored tame skill
    Pet.partFractions = {1, 0.5f, 1, 1, 1, 1};
    Pet.partStates = {3, 3, 3, 3, 3, 3};
    Pet.hp = 20.0f;
    Pet.mana = 3.25f;
    Unit Uninitialized = Pet;
    Uninitialized.recomputePools = false;
    Unit Legacy = Uninitialized;
    Legacy.petXp = {};
    Legacy.experience = Legacy.totalExperience = Legacy.experienceDebt = 0.0f;
    Archive Import;
    Import.campaignId = "cursed_lands";
    Import.current.id = "gz1g";
    Import.party = {Pet, Uninitialized, Legacy};
    auto* Save = NewObject<UEISaveGame>();
    EIGodotImport::FillSave(*Save, Import, TEXT("C:/reference"));
    const auto RoundTrip = [&](UEISaveGame* Value)
    {
        TArray<uint8> Bytes;
        TestTrue(TEXT("pet archive serializes"), UGameplayStatics::SaveGameToMemory(Value, Bytes));
        return Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    };
    const UEISaveGame* Imported = RoundTrip(Save);
    if (!TestTrue(TEXT("the converted file contains all three pets"), Imported && Imported->Party.Num() == 3)) return false;
    const FEISavedUnit& ImportedPet = Imported->Party[0];
    TestTrue(TEXT("MOB block and progression inputs survived native serialization"),
        ImportedPet.ImportStats.Num() == 42 && ImportedPet.PetXp.bPresent && ImportedPet.bImportPools);

    auto* Grown = Mode->DeployPet(ImportedPet, FVector(2000, 0, 0), true);
    auto* Fresh = Mode->DeployPet(Imported->Party[1], FVector(3000, 0, 0), true);
    auto* Older = Mode->DeployPet(Imported->Party[2], FVector(4000, 0, 0), true);
    if (!TestTrue(TEXT("three imported pets deploy"), Grown && Fresh && Older)) return false;
    const float MaxHP = ei::play::experiencePool(Pet.totalExperience, Pet.petXp.strength, Pet.petXp.healthPerk);
    const float MaxMana = ei::play::experiencePool(Pet.totalExperience, Pet.petXp.dexterity, Pet.petXp.manaPerk, true);
    TestTrue(TEXT("the spawned pet uses the authored MOB ratings"), Grown->bMobImported && Grown->Stats.TameSkills == 37);
    TestEqual(TEXT("XP calculation does not overwrite the creature's combat intelligence"), Grown->Stats.Intel, 25.0f);
    TestEqual(TEXT("XP-derived maximum health"), Grown->Stats.MaxHP, MaxHP);
    TestEqual(TEXT("XP-derived maximum mana"), Grown->Stats.MaxMana, MaxMana);
    TestEqual(TEXT("wounded torso is restored against the grown maximum"), Grown->Body.parts[1].cur, Grown->Body.parts[1].max * 0.5f);
    TestEqual(TEXT("partly spent mana"), Grown->Mana, Pet.mana);
    TestEqual(TEXT("spendable XP"), Grown->Experience, Pet.experience);
    TestEqual(TEXT("lifetime XP"), Grown->TotalExperience, Pet.totalExperience);
    TestEqual(TEXT("XP debt"), Grown->ExperienceDebt, Pet.experienceDebt);
    TestEqual(TEXT("uninitialized XP remains recorded"), Fresh->TotalExperience, Pet.totalExperience);
    TestEqual(TEXT("uninitialized record keeps authored health"), Fresh->Stats.MaxHP, 61.0f);
    TestEqual(TEXT("uninitialized record keeps authored mana"), Fresh->Stats.MaxMana, 39.0f);
    TestEqual(TEXT("legacy pet keeps authored health"), Older->Stats.MaxHP, 61.0f);
    TestEqual(TEXT("legacy pet keeps authored mana"), Older->Stats.MaxMana, 39.0f);

    auto* Native = NewObject<UEISaveGame>();
    Mode->AppendPetRecords(Native->Party);
    const UEISaveGame* NativeBack = RoundTrip(Native);
    if (!TestTrue(TEXT("native resave carries all three pet records"), NativeBack && NativeBack->Party.Num() == 3)) return false;
    auto* Arrived = Mode->DeployPet(NativeBack->Party[0], FVector(5000, 0, 0), true);
    if (!TestNotNull(TEXT("pet deploys from a subsequent native save"), Arrived)) return false;
    TestEqual(TEXT("custom rating survives native travel"), Arrived->Stats.TameSkills, 37.0f);
    TestEqual(TEXT("grown maximum survives native travel"), Arrived->Stats.MaxHP, MaxHP);
    TestEqual(TEXT("spent mana survives native travel"), Arrived->Mana, Pet.mana);
    ei::play::Experience Next{Pet.experience, Pet.totalExperience, Pet.experienceDebt};
    const float Expected = ei::play::gainExperience(Next, 50.0f, Pet.petXp.intelligence);
    TestEqual(TEXT("next award uses the imported XP intelligence"), Arrived->GainExperience(50.0f), Expected);
    TestEqual(TEXT("next pool growth uses the imported strength and perk"), Arrived->Stats.MaxHP,
        ei::play::experiencePool(Next.total, Pet.petXp.strength, Pet.petXp.healthPerk));
    // CL-638: a record's own spells come back with the pet (before: the prototype's after each load or journey).
    FEISavedUnit CastingRecord = Imported->Party[2];
    CastingRecord.bImportSpells = true;
    CastingRecord.ImportSpells = {TEXT("lightning{e2}")};
    auto* Casting = Mode->DeployPet(CastingRecord, FVector(6000, 0, 0), true);
    if (!TestNotNull(TEXT("a pet with its own spells deploys"), Casting)) return false;
    TestTrue(TEXT("it casts its record's spells"), Casting->Stats.ProtoSpells == CastingRecord.ImportSpells);
    TArray<FEISavedUnit> PetRecords;
    Mode->AppendPetRecords(PetRecords);
    const FEISavedUnit* CastingSaved = PetRecords.FindByPredicate([](const FEISavedUnit& S) {return S.bImportSpells;});
    TestTrue(TEXT("its save keeps them"), CastingSaved && CastingSaved->ImportSpells == CastingRecord.ImportSpells);
    TestTrue(TEXT("an older record keeps the prototype's"), Older->Stats.ProtoSpells != CastingRecord.ImportSpells);
    return !HasAnyErrors();
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-12c6fd9: Godot's save has no owner link from a trigger body to its watcher; the import gives a
// sleeping body its script's one live watcher, so the body's KillScript stops the watcher after the load
// (EIScript.cpp VM::kill through Instance::owner, rebound from FEIScriptThread::Owner).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportTriggerOwnerTest, "CursedLands.GodotImport.TriggerOwner",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FEIGodotImportTriggerOwnerTest::RunTest(const FString& Parameters)
{
    using namespace ei::godotimport;
    Archive A;
    A.campaignId = "cursed_lands";
    Unit Hero;
    Hero.prototype = "Human Hero";
    A.party = {Hero};
    A.current.id = "gz1g"; A.current.map = "zone1"; A.current.mob = "zone1";
    A.current.scriptState = true;
    auto Thread = [](const char* Name, bool bKilled, bool bSleeping, int Block)
    {
        ScriptThread T;
        T.name = Name;
        T.killed = bKilled;
        T.sleeping = bSleeping;
        T.blockIndex = Block;
        if (bKilled) T.frames.push_back(ScriptFrame{2});
        return T;
    };
    A.current.threads = {
        Thread("WorldScript", false, false, -1),
        Thread("Gate", false, false, 0),    // the watcher, polling
        Thread("Other", true, true, 1),     // a body whose watcher already ended: no owner
        Thread("Gate", true, true, 1),      // its sleeping body, KillScript next
        Thread("Twin", false, false, 0), Thread("Twin", false, false, 0), Thread("Twin", true, true, 0)};  // two watchers
    UEISaveGame* Save = NewObject<UEISaveGame>();
    EIGodotImport::FillSave(*Save, A, TEXT("C:/Game"));
    if (!TestEqual(TEXT("every thread imported"), Save->ScriptThreads.Num(), 7)) return false;
    TestEqual(TEXT("the body's owner is its watcher"), Save->ScriptThreads[3].Owner, 1);
    TestEqual(TEXT("a body without a live watcher has none"), Save->ScriptThreads[2].Owner, -1);
    TestEqual(TEXT("two candidate watchers leave it unknown"), Save->ScriptThreads[6].Owner, -1);
    TestEqual(TEXT("a watcher has no owner"), Save->ScriptThreads[1].Owner, -1);
    TestEqual(TEXT("WorldScript has no owner"), Save->ScriptThreads[0].Owner, -1);
    TArray<uint8> Bytes;
    const UEISaveGame* Back = UGameplayStatics::SaveGameToMemory(Save, Bytes) ? Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes)) : nullptr;
    TestTrue(TEXT("the owner survives the save"), Back && Back->ScriptThreads.Num() == 7 && Back->ScriptThreads[3].Owner == 1);
    return !HasAnyErrors();
}

// Port audit AUD-3dd57d6: Godot saves a running wall's normal in game axes. The native spell uses Unreal axes
// (EISpells.cpp keeps L.Dir so and EISpellSave.cpp's replay negates its Y), so the import flips Y as for the point.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportWallNormalTest, "CursedLands.GodotImport.WallNormal",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FEIGodotImportWallNormalTest::RunTest(const FString& Parameters)
{
    using namespace ei::godotimport;
    Archive A;
    A.campaignId = "cursed_lands";
    Unit Hero;
    Hero.prototype = "Human Hero";
    A.party = {Hero};
    A.current.id = "gz1g"; A.current.map = "zone1"; A.current.mob = "zone1";
    const auto Wall = [](float DX, float DY)
    {
        Spell S;
        S.spell = "fire_wall";
        S.wall = true;
        S.pointX = 40.0f; S.pointY = 60.0f;
        S.dirX = DX; S.dirY = DY;
        return S;
    };
    A.current.runningSpells = {Wall(0.7071f, 0.7071f), Wall(0.7071f, -0.7071f), Wall(1.0f, 0.0f), Wall(0.0f, 1.0f)};
    UEISaveGame* Save = NewObject<UEISaveGame>();
    EIGodotImport::FillSave(*Save, A, TEXT("C:/Game"));
    if (!TestEqual(TEXT("every wall imported"), Save->RunningSpells.Num(), 4)) return false;
    const FVector2D Want[4] = {{0.7071, -0.7071}, {0.7071, 0.7071}, {1.0, 0.0}, {0.0, -1.0}};
    for (int32 I = 0; I < 4; ++I)
    {
        TestTrue(FString::Printf(TEXT("wall %d's normal in Unreal axes"), I), Save->RunningSpells[I].Dir.Equals(Want[I], 1e-4));
    }
    TestTrue(TEXT("the point in Unreal axes"), Save->RunningSpells[0].Point.Equals(FVector(4000.0, -6000.0, 0.0), 1e-3));
    return !HasAnyErrors();
}
// PAR-9a45d29: a Godot quick or auto save moved to a new slot keeps its shown name, written into its .info.sav. Before,
// a save of the campaign that is not open, or any save while the game data was closed, got the English literal
// ("QUICK SAVE", "Autosave (when entering)") whatever the player's language. Now the open game's own line names it
// (both campaigns' archives are one language edition), else the remake's translation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportProtectedNameTest, "CursedLands.GodotImport.ProtectedNameTranslated",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIGodotImportProtectedNameTest::RunTest(const FString& Parameters)
{
    const FString Was = EIText::Language();
    ON_SCOPE_EXIT {EIText::SetLanguage(Was);};
    EIText::SetLanguage(TEXT("ru"));
    TestEqual(TEXT("no game data: the quick save is named in the player's language (before: English)"),
        EIGodotImport::ProtectedSlotName(TEXT("quick"), TEXT("lost_in_astral"), nullptr), EIText::T(TEXT("QUICK SAVE")));
    TestNotEqual(TEXT("the Russian name is not the English literal"), EIText::T(TEXT("QUICK SAVE")), FString(TEXT("QUICK SAVE")));
    TestEqual(TEXT("no game data: the auto save too"),
        EIGodotImport::ProtectedSlotName(TEXT("autosave"), TEXT("lost_in_astral"), nullptr), EIText::T(TEXT("Autosave (when entering)")));
    TestTrue(TEXT("another slot keeps no protected name"), EIGodotImport::ProtectedSlotName(TEXT("save3"), TEXT("lost_in_astral"), nullptr).IsEmpty());
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UGameInstance* GI = Context.OwningGameInstance; GI && (Data = GI->GetSubsystem<UEIGameDataSubsystem>())) break;
    if (Data && Data->IsOpen())
    {
        const FString Line = Data->TextLine(TEXT("string save_quick"));
        const FString Other = Data->CampaignId() == TEXT("lost_in_astral") ? TEXT("evil_islands") : TEXT("lost_in_astral");
        if (!Line.IsEmpty())
            TestEqual(TEXT("the other campaign's save takes the open game's line (before: the literal)"),
                EIGodotImport::ProtectedSlotName(TEXT("quick"), Other, Data), Line);
    }
    else
    {
        AddWarning(TEXT("no open game data: only the translated fallback is checked"));
    }
    return !HasAnyErrors();
}

// PAR-c15fd71: the Load screen's "look again for Godot saves" button shows when the import run would find a save. A
// rules profile keeps its saves in saves[/lost_in_astral]/mods/<id>/ (mod_store.gd save_directory), which the run reads
// (FindSources) but the button's check did not, so a player whose Godot saves were all in a profile never got it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportProfileSavesFoundTest, "CursedLands.GodotImport.ProfileSavesFound",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIGodotImportProfileSavesFoundTest::RunTest(const FString& Parameters)
{
    const FString User = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("GodotProfileSaves"));
    IFileManager& Files = IFileManager::Get();
    Files.DeleteDirectory(*User, false, true);
    ON_SCOPE_EXIT {IFileManager::Get().DeleteDirectory(*User, false, true);};
    Files.MakeDirectory(*FPaths::Combine(User, TEXT("saves")), true);
    TestFalse(TEXT("an empty saves folder: no button"), EIGodotImport::GodotSavesFound({User}));
    const FString Profile = FPaths::Combine(User, TEXT("saves"), TEXT("lost_in_astral"), TEXT("mods"), TEXT("hardcore"));
    Files.MakeDirectory(*Profile, true);
    if (!TestTrue(TEXT("a profile's save written"), FFileHelper::SaveStringToFile(TEXT("save"), *FPaths::Combine(Profile, TEXT("save1.sav"))))) return false;
    TestTrue(TEXT("saves only in a rules profile: the button shows (before: hidden)"), EIGodotImport::GodotSavesFound({User}));
    Files.Delete(*FPaths::Combine(Profile, TEXT("save1.sav")));
    FFileHelper::SaveStringToFile(TEXT("info"), *FPaths::Combine(Profile, TEXT("save1.info.sav")));
    TestFalse(TEXT("only a save's info file: none"), EIGodotImport::GodotSavesFound({User}));
    FFileHelper::SaveStringToFile(TEXT("save"), *FPaths::Combine(User, TEXT("saves"), TEXT("quick.sav")));
    TestTrue(TEXT("a plain save still shows it"), EIGodotImport::GodotSavesFound({User}));
    return !HasAnyErrors();
}

namespace EIGodotRowsTest
{
using ei::godotvariant::Type;
using ei::godotvariant::Value;
Value GText(const std::string& S) { Value V; V.type = Type::String; V.s = S; return V; }
Value GNum(double D) { Value V; V.type = Type::Float; V.f = D; return V; }
Value GInt(int64_t N) { Value V; V.type = Type::Int; V.i = N; return V; }
Value GBool(bool B) { Value V; V.type = Type::Bool; V.i = B; return V; }
Value GVec2(double X, double Y) { Value V; V.type = Type::Vector2; V.nums = {X, Y}; return V; }
Value GVec3(double X, double Y, double Z) { Value V; V.type = Type::Vector3; V.nums = {X, Y, Z}; return V; }
Value GList(std::vector<Value> Items = {}) { Value V; V.type = Type::Array; V.items = std::move(Items); return V; }
Value GDict(std::vector<std::pair<std::string, Value>> Rows = {})
{
	Value V;
	V.type = Type::Dictionary;
	for (auto& [K, X] : Rows) V.entries.emplace_back(GText(K), std::move(X));
	return V;
}
Value GHero()
{
	return GDict({{"prototype", GText("Human Hero")}, {"name", GText("Zak")}, {"level", GInt(1)}, {"exp", GNum(186)}, {"exp_total", GNum(457)},
		{"exp_debt", GNum(3)}, {"skills", GDict({{"melee", GInt(10)}, {"sense", GInt(12)}})}, {"str", GNum(23)}, {"dex", GNum(30)}, {"int", GNum(25)},
		{"hp", GNum(42.5)}, {"mana", GNum(50)}, {"complexion", GVec3(0.2, 0.35, 0.9)}, {"armors", GList()}, {"weapons", GList()}, {"quick", GList()},
		{"spells", GList()}, {"perks", GList()}, {"pos", GVec2(149.5, 184.75)}, {"gait", GInt(3)}, {"facing", GNum(1.0)}, {"follow_live", GList()}});
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportLiveRowsTest, "CursedLands.GodotImport.LiveRowsCrossOver",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGodotImportLiveRowsTest::RunTest(const FString& Parameters)
{
	using namespace ei::godotimport;
	using namespace EIGodotRowsTest;
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) { Game = Open->GetGameInstance(); break; }
	auto* Data = Game ? Game->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
	if (!TestTrue(TEXT("base campaign data is open"), Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))) return false;
	const std::unique_ptr<ei::godotimport::Context> Ctx = gameDataContext(Data->Game(), "cursed_lands");
	const ZoneInfo Zone = Ctx->zone("gz1g", 0.0f);
	std::vector<MobUnit> Records;
	if (!TestTrue(TEXT("the real zone 1 and its unit records"), Zone.found && Ctx->mobUnits(Zone.mob + ".mob", Records) && Records.size() >= 2)) return false;
	const MobUnit& Victim = Records[0];  // robbed, still standing
	const int32 VictimIndex = 0;
	const Value Parts = GList({GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)})});

	Value Units = GDict();
	Units.entries.emplace_back(GInt(Victim.nid), GList({GNum(10.5), GNum(20.5), GNum(30), GInt(6), GBool(false),
		GDict({{"parts", Parts}, {"magic", GList()}, {"mana", GNum(19)}, {"gait", GInt(2)}}), GNum(-1.5), GNum(0.25)}));
	Value Carried = GDict();
	Carried.entries.emplace_back(GInt(Victim.nid), GDict({{"quest_items", GList()}, {"pockets", GList({GText("coin")})}, {"looted", GBool(true)}}));  // AUD-974a661
	const Value Caster = GList({GText("uid"), GInt(Victim.nid)});
	const Value Instances = GList({  // AUD-088fad8: two WorldScript rows without "src", and one with it
		GDict({{"s", GText("WorldScript")}, {"l", GDict()}, {"k", GBool(false)}, {"b", GInt(-1)}, {"i", GInt(2)}}),
		GDict({{"s", GText("WorldScript")}, {"l", GDict()}, {"k", GBool(false)}, {"b", GInt(-1)}, {"i", GInt(3)}}),
		GDict({{"s", GText("WorldScript")}, {"src", GText("q:quest")}, {"l", GDict()}, {"k", GBool(false)}, {"b", GInt(-1)}, {"i", GInt(1)}})});
	Value Row = GDict({{"dead", GList()}, {"removed", GList()}, {"units", Units}, {"levers", GDict()}, {"loot", GDict()}, {"carried", Carried},
		{"blood_pools", GDict()}, {"added", GList()}, {"detached", GList()}, {"left", GNum(9.25)}, {"traps", GDict()}, {"water", GDict()},
		{"tornado", GList({GList({GNum(1), GNum(2), GNum(0.5), GNum(-0.5), GInt(30), GInt(4)}), GList({GNum(3), GNum(4), GNum(0), GNum(1), GInt(20)})})},
		{"vm", GDict({{"globals", GDict()}, {"instances", Instances}})},
		{"lasting", GList({  // AUD-6982b0c: a teleport before its move, fireworks and clairvoyance partway
			GDict({{"k", GText("teleport")}, {"caster", Caster}, {"at", GList({GNum(5), GNum(6)})}, {"counter", GInt(31)}, {"duration", GInt(1)}, {"light_id", GText("")}}),
			GDict({{"k", GText("fireworks")}, {"at", GList({GNum(7), GNum(8)})}, {"radius", GNum(10)}, {"duration", GInt(40)}, {"counter", GInt(19)}}),
			GDict({{"k", GText("clairvoyance")}, {"caster", Caster}, {"at", GList({GNum(9), GNum(10)})}, {"radius", GNum(28)}, {"counter", GInt(14)}})})}});
	Value Heroes = GDict();
	Heroes.entries.emplace_back(GInt(0), GList({GHero()}));
	Value Shops = GDict();  // AUD-846625d: the real save's shape, table -> learned names
	Shops.entries.emplace_back(GInt(2), GDict({{"restock", GBool(true)}, {"goods", GDict({{"apple", GInt(1)}})},
		{"sold", GDict({{"weapons", GList({GText("axe"), GText("bow")})}, {"spell_modifiers", GList({GText("rune1")})}})}}));
	// PAR-a924f65: the host's hero, then a guest's hero slot 0 and a guest hero of the same name.
	const auto Pose = [](Value Actor, double X, double Y) { return GDict({{"actor", std::move(Actor)}, {"pos", GVec2(X, Y)}, {"facing", GNum(0)}}); };
	const Value Returns = GDict({{"gipat", GDict({{"zone", GText("gz2g")}, {"entrance", GInt(2)}, {"poses", GList({
		Pose(GList({GText("hero_slot"), GInt(0), GInt(0)}), 40.5, 60.25),
		Pose(GList({GText("hero_slot"), GInt(1), GInt(0)}), 1, 2),
		Pose(GList({GText("hero"), GText("Zak"), GInt(1)}), 3, 4)})}})}});
	const Value Save = GDict({{"version", GInt(2)}, {"campaign_id", GText("cursed_lands")}, {"heroes", Heroes},
		{"zones", GDict({{"gz1g", Row}})}, {"money", GInt(89)}, {"items", GList()}, {"quest_items", GDict()}, {"party_quest_items", GDict()},
		{"quest_party", GText("")}, {"parties", GDict()}, {"current_party", GText("")}, {"party_bags", GDict()}, {"mercs", GDict()},
		{"dismissed_mercs", GDict()}, {"pets", GList()}, {"side_quests", GDict()}, {"shops", Shops}, {"current_zone", GText("gz1g")},
		{"world_time", GNum(9.5)}, {"day", GInt(2)}, {"campaign_time", GNum(33.5)}, {"coop", GDict()},
		{"play_clock", GDict({{"paused", GBool(false)}, {"speed", GInt(1)}})}, {"god_modes", GDict()}, {"island_returns", Returns}});

	const Result Mapped = mapCampaign(Save, *Ctx);
	if (!TestTrue(*FString::Printf(TEXT("the save maps (%hs)"), Mapped.detail.c_str()), Mapped.ok())) return false;
	UEISaveGame* Imported = NewObject<UEISaveGame>();
	EIGodotImport::FillSave(*Imported, Mapped.archive, TEXT("C:/reference"));
	if (!TestTrue(TEXT("the zone's units came over"), Imported->Units.Num() >= int32(Records.size()))) return false;

	// PAR-a924f65: the island return keeps the host's hero's spot alone
	if (TestEqual(TEXT("one island return"), Imported->IslandReturns.Num(), 1)
		&& TestEqual(TEXT("only the host's hero's pose comes over (before: both guests' too)"), Imported->IslandReturns[0].Poses.Num(), 1))
	{
		const FEIIslandPose& Kept = Imported->IslandReturns[0].Poses[0];
		TestEqual(TEXT("it is the host's hero's"), Kept.Unit, FString(TEXT("Zak")));
		TestTrue(TEXT("at its own spot"), FVector2D::Distance(Kept.Pos, FVector2D(40.5, 60.25)) < 0.01);
	}

	// AUD-974a661
	const FEISavedUnit& Robbed = Imported->Units[VictimIndex];
	TestTrue(TEXT("the robbed unit is still in the world"), Robbed.bPresent);
	TestTrue(TEXT("its pockets are rolled"), Robbed.bPocketsRolled);
	TestTrue(TEXT("and it is still robbed (before: looted false, so WasLooted read 0)"), Robbed.bLooted);

	// AUD-49c2477: the rows, then the production actor restores them
	TestEqual(TEXT("both tornado rows came over, the five-field one at age 0 (before: none)"), Imported->Tornadoes,
		TArray<float>({1, 2, 0.5f, -0.5f, 30, 4, 3, 4, 0, 1, 20, 0}));
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("isolated world"), World)) return false;
		ON_SCOPE_EXIT { World->DestroyWorld(false); };
		auto* Tornadoes = World->SpawnActor<AEITornadoes>();
		if (!TestNotNull(TEXT("the tornado actor"), Tornadoes)) return false;
		Tornadoes->Setup(false, true);
		TestEqual(TEXT("the actor restores both"), Tornadoes->Restore(Imported->Tornadoes), 2);
		TArray<float> Back;
		Tornadoes->Save(Back);
		TestEqual(TEXT("and saves them again unchanged (position, step, life, age)"), Back, Imported->Tornadoes);
	}

	// AUD-846625d: the camp reads "table name"
	const FEIShopRecord* Trader = Imported->Shops.Find(2);
	if (TestNotNull(TEXT("the trader's record"), Trader))
	{
		TestEqual(TEXT("each learned name is 'table name' (before: only the table keys)"), Trader->Sold,
			TArray<FString>({TEXT("weapons axe"), TEXT("weapons bow"), TEXT("spell_modifiers rune1")}));
		for (const FString& Entry : Trader->Sold)
		{
			FString Table, Name;
			TestTrue(*FString::Printf(TEXT("'%s' splits at the space as EICamp's ShopFrom splits it"), *Entry), Entry.Split(TEXT(" "), &Table, &Name) && !Name.IsEmpty());
		}
	}

	// AUD-6982b0c
	const auto Find = [&](const TCHAR* Code) { return Imported->RunningSpells.FindByPredicate([Code](const FEISavedSpell& S) { return S.Spell == Code; }); };
	const FEISavedSpell* Teleport = Find(TEXT("teleport"));
	const FEISavedSpell* Fireworks = Find(TEXT("fireworks"));
	const FEISavedSpell* Clairvoyance = Find(TEXT("clairvoyence"));  // the port's spelling
	if (TestTrue(TEXT("teleport, fireworks and clairvoyance all came over as timed spells (before: dropped)"), Teleport && Fireworks && Clairvoyance))
	{
		TestTrue(TEXT("the teleport still stands before its move"), Teleport->Kind == 5 && Teleport->Counter == 31 && Teleport->Ticks == 1 && Teleport->Caster >= 0);
		TestTrue(TEXT("fireworks keep their remaining run"), Fireworks->Kind == 5 && Fireworks->Counter == 20 && Fireworks->Ticks == 40 && FMath::IsNearlyEqual(Fireworks->Radius, 10.0f));
		TestTrue(TEXT("clairvoyance keeps its caster and radius"), Clairvoyance->Kind == 5 && Clairvoyance->Counter == 15 && Clairvoyance->Caster == Teleport->Caster
			&& FMath::IsNearlyEqual(Clairvoyance->Radius, 28.0f));
	}

	// AUD-088fad8
	if (TestEqual(TEXT("three script rows"), Imported->ScriptThreads.Num(), 3))
	{
		TestFalse(TEXT("a row with no src is not a known source (before: known, bound to the base body)"), Imported->ScriptThreads[0].bSourceKnown);
		TestFalse(TEXT("nor the second"), Imported->ScriptThreads[1].bSourceKnown);
		TestTrue(TEXT("a named source is known"), Imported->ScriptThreads[2].bSourceKnown && Imported->ScriptThreads[2].Source == TEXT("q:quest"));
	}
	return !HasAnyErrors();
}

// AUD-f227646: an older Godot save holds an effect's seconds left, not its ticks. Every tick the time reaches into counts.
// Before, the time went to the nearest tick, so an effect with less than half of one left was dropped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportEffectSecondsTest, "CursedLands.GodotImport.OldEffectSecondsRoundUp",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIGodotImportEffectSecondsTest::RunTest(const FString& Parameters)
{
	using namespace ei::godotimport;
	using namespace EIGodotRowsTest;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& C : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(C.World()); Open && Open->IsOpen() && Open->CampaignId() == TEXT("cursed_lands")) { Data = Open; break; }
	if (!TestNotNull(TEXT("base campaign data is open"), Data)) return false;
	const std::unique_ptr<ei::godotimport::Context> Ctx = gameDataContext(Data->Game(), "cursed_lands");
	const Value Part = GList({GNum(1), GInt(3)});
	const Value Parts = GList({Part, Part, Part, Part, Part, Part});
	const Value Row = GDict({{"dead", GList()}, {"removed", GList()}, {"units", GDict()}, {"levers", GDict()}, {"loot", GDict()}, {"carried", GDict()},
		{"blood_pools", GDict()}, {"added", GList()}, {"detached", GList()}, {"left", GNum(9.25)}, {"traps", GDict()}, {"water", GDict()},
		{"vm", GDict({{"globals", GDict()}, {"instances", GList()}})}});
	struct FCase { double Left; int32 Ticks; const TCHAR* What; };
	for (const FCase& Case : {FCase{0.02, 1, TEXT("under half a tick (before: dropped)")}, FCase{0.055, 1, TEXT("one tick")}, FCase{0.11, 2, TEXT("two ticks")},
		FCase{0.08, 2, TEXT("a part of the second tick (before: 1)")}, FCase{5.5, 100, TEXT("a hundred ticks")}, FCase{0.0, -1, TEXT("nothing left")}})
	{
		Value Hero = GHero();
		Hero.entries.emplace_back(GText("body"), GDict({{"parts", Parts},
			{"magic", GList({GList({GText("feeblemind"), GNum(Case.Left), GDict({{"no_cast", GBool(true)}})})})}}));
		Value Heroes = GDict();
		Heroes.entries.emplace_back(GInt(0), GList({Hero}));
		const Value Save = GDict({{"version", GInt(2)}, {"campaign_id", GText("cursed_lands")}, {"heroes", Heroes}, {"zones", GDict({{"gz1g", Row}})},
			{"money", GInt(89)}, {"items", GList()}, {"quest_items", GDict()}, {"party_quest_items", GDict()}, {"quest_party", GText("")}, {"parties", GDict()},
			{"current_party", GText("")}, {"party_bags", GDict()}, {"mercs", GDict()}, {"dismissed_mercs", GDict()}, {"pets", GList()}, {"side_quests", GDict()},
			{"shops", GDict()}, {"current_zone", GText("gz1g")}, {"world_time", GNum(9.5)}, {"day", GInt(2)}, {"campaign_time", GNum(33.5)}, {"coop", GDict()},
			{"play_clock", GDict({{"paused", GBool(false)}, {"speed", GInt(1)}})}, {"god_modes", GDict()}, {"island_returns", GDict()}});
		const Result Mapped = mapCampaign(Save, *Ctx);
		if (!TestTrue(*FString::Printf(TEXT("the save maps (%hs)"), Mapped.detail.c_str()), Mapped.ok())) return false;
		UEISaveGame* Out = NewObject<UEISaveGame>();
		EIGodotImport::FillSave(*Out, Mapped.archive, TEXT("C:/reference"));
		if (!TestEqual(TEXT("the hero came over"), Out->Party.Num(), 1)) return false;
		const TArray<FEISavedEffect>& Effects = Out->Party[0].Effects;
		TestEqual(*FString::Printf(TEXT("%.3f s: %s"), Case.Left, Case.What), Effects.IsEmpty() ? -1 : Effects[0].Ticks, Case.Ticks);
		TestTrue(TEXT("and it is the effect that was saved"), Effects.IsEmpty() || (Effects[0].Name == TEXT("feeblemind") && Effects[0].bNoCast));
	}
	return !HasAnyErrors();
}

// PAR-382dd6f: a save whose preparation threw (a game drive gone, access denied) was recorded as undecodable, so it was
// never offered again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportThrownTest, "CursedLands.GodotImport.AThrownErrorIsTriedAgain",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIGodotImportThrownTest::RunTest(const FString& Parameters)
{
	using ei::godotimport::DamageCause;
	DamageCause Cause = DamageCause::Undecodable;  // what a prepared save starts with
	FString Error;
	TestTrue(TEXT("work that ends is prepared"), EIGodotImport::PrepareGuarded([]() {}, Cause, Error));
	TestTrue(TEXT("and keeps its cause"), Cause == DamageCause::Undecodable && Error.IsEmpty());
	TestFalse(TEXT("work that throws is not"), EIGodotImport::PrepareGuarded([]() { throw std::runtime_error("access denied"); }, Cause, Error));
	TestEqual(TEXT("its reason is kept"), Error, FString(TEXT("access denied")));
	TestFalse(TEXT("and the save is tried again (before: recorded as done)"), ei::godotimport::damageFinal(Cause));
	Cause = DamageCause::Undecodable;
	TestFalse(TEXT("any other thrown value too"), EIGodotImport::PrepareGuarded([]() { throw 1; }, Cause, Error));
	TestFalse(TEXT("is tried again"), ei::godotimport::damageFinal(Cause));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGodotImportGlancesAndBodiesTest, "CursedLands.GodotImport.GlancesBodiesAndPools",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIGodotImportGlancesAndBodiesTest::RunTest(const FString& Parameters)
{
	using namespace ei::godotimport;
	using namespace EIGodotRowsTest;
	UGameInstance* Game = nullptr;
	if (GEngine) for (const FWorldContext& C : GEngine->GetWorldContexts()) if (UWorld* W = C.World(); W && W->GetGameInstance()) { Game = W->GetGameInstance(); break; }
	auto* Data = Game ? Game->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
	if (!TestTrue(TEXT("base campaign data is open"), Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))) return false;
	const std::unique_ptr<ei::godotimport::Context> Ctx = gameDataContext(Data->Game(), "cursed_lands");
	const ZoneInfo Zone = Ctx->zone("gz1g", 0.0f);
	std::vector<MobUnit> Records;
	if (!TestTrue(TEXT("the real zone 1 and its unit records"), Zone.found && Ctx->mobUnits(Zone.mob + ".mob", Records) && Records.size() >= 1)) return false;
	const int64_t Guard = Records[0].nid;
	const Value Parts = GList({GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)}), GList({GNum(1), GInt(3)})});
	Value Units = GDict();
	Units.entries.emplace_back(GInt(Guard), GList({GNum(10.5), GNum(20.5), GNum(30), GInt(6), GBool(false), GDict({{"parts", Parts}, {"magic", GList()}, {"mana", GNum(19)}, {"gait", GInt(2)}}), GNum(-1.5), GNum(0.25)}));
	Units.entries.emplace_back(GInt(800), GList({GNum(3), GNum(4), GNum(0), GInt(3), GBool(false), GDict(), GNum(0), GNum(0)}));   // the dead hireling's row (hp 0)
	Value Ai = GDict();
	Ai.entries.emplace_back(GInt(Guard), GDict({{"calm", GDict({{"busy", GBool(true)}, {"until", GNum(3.5)},
		{"look", GList({GList({GNum(0.5), GInt(16), GBool(true), GNum(0.25)})})}})}}));                                                  // PAR-51f014a
	Value Loot = GDict(), Pools = GDict(), Carried = GDict();
	Loot.entries.emplace_back(GInt(800), GList({GText("sword.iron")}));
	Pools.entries.emplace_back(GInt(800), GDict({{"left", GNum(2)}}));
	Carried.entries.emplace_back(GInt(800), GDict({{"quest_items", GList({GText("key")})}}));
	const Value Controller = GDict({{"unit", GList({GInt(Guard), GList()})}, {"noticed", GList()}, {"corpses", GList()}, {"pending", GList()},
		{"suspicion", GDict({{"pos", GVec2(5, 6)}, {"look", GList({GList({GNum(1), GInt(16)})})}, {"t0", GNum(0.55)}, {"last", GNum(0.11)}, {"l0", GNum(1000)}, {"d", GNum(-2)}, {"m", GNum(900)}, {"active", GBool(true)}})},
		{"investigation_order", GDict({{"type", GText("wait")}, {"t", GNum(0.825)}, {"face", GNum(1.0)}, {"calm", GBool(true)}, {"susp", GBool(true)}})}});   // PAR-8059286
	Value Row = GDict({{"dead", GList({GInt(800)})}, {"removed", GList()}, {"units", Units}, {"levers", GDict()}, {"loot", Loot}, {"carried", Carried},
		{"blood_pools", Pools}, {"added", GList()}, {"left", GNum(9.25)}, {"ai", Ai}, {"looted", GList({GInt(801)})}, {"traps", GDict()}, {"water", GDict()},
		{"vm", GDict({{"globals", GDict()}, {"instances", GList()}})},
		{"detached", GList({GDict({{"prototype", GText("Human Hero")}, {"name", GText("merc4")}, {"nid", GInt(800)}, {"position", GVec3(3, 4, 0)}}),
			GDict({{"prototype", GText("Human Hero")}, {"nid", GInt(801)}, {"position", GVec3(5, 6, 0)}})})},                        // PAR-0dd0c93: a dead hireling and a looted pet's body
		{"bodies", GList({GDict({{"rec", GDict({{"prototype", GText("Human Hero")}, {"name", GText("Zak")}, {"nid", GInt(77)}, {"position", GVec3(5, 6, 0)}})},
			{"facing", GNum(1.0)}, {"loot", GList()}, {"owner", GInt(0)}, {"conn", GInt(0)}, {"blood_pool", GDict({{"left", GNum(2.5)}, {"sent", GBool(false)}})}})})},   // PAR-1c0f2f3
		{"pool_membership", GDict({{"members", GList()}, {"pools", GList()}, {"controllers", GList({Controller})}})}});
	Value Heroes = GDict();
	Heroes.entries.emplace_back(GInt(0), GList({GHero()}));
	const Value Save = GDict({{"version", GInt(2)}, {"campaign_id", GText("cursed_lands")}, {"heroes", Heroes}, {"zones", GDict({{"gz1g", Row}})},
		{"money", GInt(89)}, {"items", GList()}, {"quest_items", GDict()}, {"party_quest_items", GDict()}, {"quest_party", GText("")}, {"parties", GDict()},
		{"current_party", GText("")}, {"party_bags", GDict()}, {"mercs", GDict()}, {"dismissed_mercs", GDict()}, {"pets", GList()}, {"side_quests", GDict()},
		{"shops", GDict()}, {"current_zone", GText("gz1g")}, {"world_time", GNum(9.5)}, {"day", GInt(2)}, {"campaign_time", GNum(33.5)}, {"coop", GDict()},
		{"play_clock", GDict({{"paused", GBool(false)}, {"speed", GInt(1)}})}, {"god_modes", GDict()}, {"island_returns", GDict()}});
	const Result Mapped = mapCampaign(Save, *Ctx);
	if (!TestTrue(*FString::Printf(TEXT("the save maps (%hs)"), Mapped.detail.c_str()), Mapped.ok())) return false;
	UEISaveGame* Out = NewObject<UEISaveGame>();
	EIGodotImport::FillSave(*Out, Mapped.archive, TEXT("C:/reference"));

	if (!TestTrue(TEXT("the zone's units came over"), Out->Units.Num() >= 1)) return false;
	const FEISavedUnit& G = Out->Units[0];
	if (TestEqual(TEXT("one planned glance"), G.CalmLook.Num(), 1))
	{
		TestTrue(TEXT("yaw is -28.65 degrees in Unreal's axes (before: 0.5)"), FMath::IsNearlyEqual(G.CalmLook[0].Yaw, -28.64789f, 1e-2f));
		TestTrue(TEXT("hold is 16 ticks of 0.055 s = 0.88 s (before: 16 s)"), FMath::IsNearlyEqual(G.CalmLook[0].Hold, 0.88f, 1e-3f));
		TestTrue(TEXT("turn rate is 0.25 rad per tick in degrees per second (before: 0.25)"), FMath::IsNearlyEqual(G.CalmLook[0].TurnRate, 260.4354f, 0.5f));
		TestTrue(TEXT("and it is a rest look"), G.CalmLook[0].bRest);
	}
	TestEqual(TEXT("the suspicion glance is the wait order (kind 3)"), int32(G.Suspicion.OrderKind), 3);
	TestTrue(TEXT("facing the saved radian turned to Unreal degrees (before: 0)"), FMath::IsNearlyEqual(G.Suspicion.GlanceYaw, -57.29578f, 1e-2f));
	TestTrue(TEXT("holding the saved seconds (before: 0)"), FMath::IsNearlyEqual(G.Suspicion.GlanceLeft, 0.825f, 1e-3f));
	if (TestEqual(TEXT("one detached body: the looted pet's is dropped (before: 2)"), Out->DetachedUnits.Num(), 1))
		TestTrue(TEXT("the hireling is dead (before: alive with 0 health)"), Out->DetachedUnits[0].bDead);
	if (TestEqual(TEXT("the network hero's body"), Out->LmpBodies.Num(), 1))
		TestTrue(TEXT("keeps its blood pool still to come (before: -1)"), FMath::IsNearlyEqual(Out->LmpBodies[0].PoolLeft, 2.5f, 1e-3f));
	return !HasAnyErrors();
}

#endif
