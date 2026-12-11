// The Godot save import's copy into the UObjects (EIGodotImport.cpp); the decoder and the
// mapping have native tests (EIFormats/tests/godotimport_tests.cpp).
#include "EIGodotImport.h"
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

#endif
