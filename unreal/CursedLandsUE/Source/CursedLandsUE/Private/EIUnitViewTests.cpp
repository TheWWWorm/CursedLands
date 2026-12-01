#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnitView.h"
#include "EIFormats_coop_hud.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUnitViewNativeTest, "CursedLands.Coop.Player.UnitReadModel",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEIUnitViewNativeTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("real native game instance"), GI))
        return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("real isolated world"), World))
        return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto Unit = World->SpawnActor<AEIUnit>(FVector(10, 20, 300), FRotator(0, 25, 0), Spawn);
    if (!TestNotNull(TEXT("actual gameplay actor, not replica shell"), Unit))
        return false;
    // Optional actual older binary archive comparison. Its external runner
    // pins the untouched save and old DLL receipt and requires this marker;
    // ordinary UnitReadModel runs make no legacy-archive acceptance claim.
    FString LegacyArchive;
    if (FParse::Value(FCommandLine::Get(), TEXT("EILegacyNameArchive="), LegacyArchive))
    {
        TArray<uint8> ArchiveBytes;
        if (!TestTrue(TEXT("actual older save bytes read without writing archive"), FFileHelper::LoadFileToArray(ArchiveBytes, *LegacyArchive))) return false;
        if (!TestTrue(TEXT("bounded actual old binary archive"), ArchiveBytes.Num() > 4 && ArchiveBytes.Num() <= 4 * 1024 * 1024)) return false;
        auto OldSave = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(ArchiveBytes));
        if (!TestTrue(TEXT("actual older UE archive loads through current reflected serializer"), OldSave && !OldSave->Party.IsEmpty())) return false;
        int32 Named = 0, Checked = 0;
        auto CheckRecord = [&](const FEISavedUnit& Record)
        {
            ++Checked;
            TestFalse(TEXT("absent old archive provenance marker defaults false"), Record.bHasNameSource);
            TestEqual(TEXT("absent old archive name kind retains default"), Record.NameSourceKind, uint8(2));
            TestTrue(TEXT("absent old archive source value defaults empty"), Record.NameSourceValue.IsEmpty());
            const auto Expected = EIUnitView::SavedName(Record);
            const auto Kind = Record.DisplayName.IsEmpty() ? ei::unitview::NameKind::PrototypeTitle : ei::unitview::NameKind::Literal;
            const std::string Value = TCHAR_TO_UTF8(*(Record.DisplayName.IsEmpty() ? Record.Prototype : Record.DisplayName));
            TestTrue(TEXT("actual old name conservatively preserves provenance fallback"), Expected.kind == Kind && Expected.value == Value);
            Unit->SetNameSource(TEXT("spawn default"), {ei::unitview::NameKind::PrototypeTitle, TCHAR_TO_UTF8(*Record.Prototype)});
            EIUnitView::RestoreName(*Unit, Record);
            const auto Restored = Unit->ReadNameSource();
            TestTrue(TEXT("actual old name restores on a real unit without translated-name guessing"), Restored.kind == Kind && Restored.value == Value);
            if (!Record.DisplayName.IsEmpty())
            {
                ++Named;
                TestEqual(TEXT("actual old shown name is preserved exactly"), Unit->DisplayName, Record.DisplayName);
            }
            FEISavedUnit Upgraded;
            Unit->SaveState(Upgraded);
            TestTrue(TEXT("actual old restored unit writes explicit current provenance"), Upgraded.bHasNameSource &&
                Upgraded.NameSourceKind == uint8(Kind) && Upgraded.NameSourceValue == UTF8_TO_TCHAR(Value.c_str()));
        };
        for (const auto& Record : OldSave->Party) CheckRecord(Record);
        for (const auto& Record : OldSave->Units) CheckRecord(Record);
        TestTrue(TEXT("actual older archive contains a named record"), Named > 0);
        AddInfo(FString::Printf(TEXT("legacy_name_archive_checked: bytes=%d party=%d units=%d checked=%d named=%d"),
            ArchiveBytes.Num(), OldSave->Party.Num(), OldSave->Units.Num(), Checked, Named));
    }
    Unit->SetNameSource(TEXT("Zak"), {ei::unitview::NameKind::PrototypeTitle, "source_hero"});
    TestTrue(TEXT("prototype name origin remains explicit"), Unit->ReadNameSource().kind == ei::unitview::NameKind::PrototypeTitle && Unit->ReadNameSource().value == "source_hero");
    FEISavedUnit Named;
    Unit->SaveState(Named);
    TestTrue(TEXT("actual save retains explicit name source"), Named.bHasNameSource && Named.NameSourceKind == 0 && Named.NameSourceValue == TEXT("source_hero"));
    Unit->SetNameSource(TEXT("Alice"), {ei::unitview::NameKind::Literal, "Alice"});
    EIUnitView::RestoreName(*Unit, Named);
    TestTrue(TEXT("saved origin roundtrips without guessing shown text"), Unit->DisplayName == TEXT("Zak") && Unit->ReadNameSource().value == "source_hero");
    FEISavedUnit Legacy;
    Legacy.DisplayName = TEXT("Zak");
    auto Save = NewObject<UEISaveGame>();
    Save->Party = {Named, Legacy};
    TArray<uint8> Bytes;
    TestTrue(TEXT("actual generic save serializer writes name provenance"), UGameplayStatics::SaveGameToMemory(Save, Bytes));
    auto Reloaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("actual generic save serializer restores both records"), Reloaded && Reloaded->Party.Num() == 2)) return false;
    TestTrue(TEXT("reflected provenance survives actual save bytes"), Reloaded->Party[0].bHasNameSource && Reloaded->Party[0].NameSourceKind == 0 && Reloaded->Party[0].NameSourceValue == TEXT("source_hero"));
    TestFalse(TEXT("legacy fallback marker remains explicit"), Reloaded->Party[1].bHasNameSource);
    EIUnitView::RestoreName(*Unit, Legacy);
    TestTrue(TEXT("legacy identical shown name is explicitly literal"), Unit->ReadNameSource().kind == ei::unitview::NameKind::Literal && Unit->ReadNameSource().value == "Zak");
    Unit->DisplayName = TEXT("Direct legacy edit");
    TestTrue(TEXT("untracked runtime edit conservatively becomes literal"), Unit->ReadNameSource().kind == ei::unitview::NameKind::Literal && Unit->ReadNameSource().value == "Direct legacy edit");
    Unit->SetNameSource(TEXT("Zak"), {ei::unitview::NameKind::Literal, "Zak"});
    TestTrue(TEXT("literal equal to prototype translation is never inferred as key"), Unit->ReadNameSource().kind == ei::unitview::NameKind::Literal);
    const auto NameData = UEIGameDataSubsystem::Get(World);
    if (!TestTrue(TEXT("actual client-local title archive open"), NameData && NameData->IsOpen())) return false;
    const FString OwnTitle = NameData->UnitTitle(TEXT("Human Hero"));
    if (!TestFalse(TEXT("actual localized source title exists"), OwnTitle.IsEmpty())) return false;
    ei::unitview::Record NameView;
    NameView.name = {ei::unitview::NameKind::PrototypeTitle, "Human Hero"};
    NameView.appearance.prototype = "different_target_look";
    TestEqual(TEXT("copied source name resolves through own local archive"), EIUnitView::LocalizedName(NameView, World), OwnTitle);
    // Production default-label helper on an actual actor/local archive; identity
    // stays independent of the character label and explicit saved names win.
    const auto BeforeMobName=Unit->MobName;const auto BeforeScriptId=Unit->ScriptId;
    const auto BeforeTransform=Unit->GetActorTransform();
    Unit->MobName=TEXT("Stable internal üЖ");Unit->ScriptId=917;
    const auto BeforePrototype=Unit->Prototype;const auto BeforeActor=Unit->GetUniqueID();
    TestTrue(TEXT("actual primary character default resolved"),EIUnitView::SetCampaignHeroName(*Unit,World));
    const bool Astral=NameData->CampaignId()==TEXT("lost_in_astral");
    const FString ExpectedHero=Astral?NameData->TextLine(TEXT("pers Hero")):OwnTitle;
    TestEqual(TEXT("actual primary character uses selected campaign title"),Unit->DisplayName,ExpectedHero);
    TestEqual(TEXT("name policy never changes internal map identity"),Unit->MobName,FString(TEXT("Stable internal üЖ")));
    TestEqual(TEXT("name policy never changes script identity"),Unit->ScriptId,int64(917));
    TestEqual(TEXT("name policy never changes actor identity"),Unit->GetUniqueID(),BeforeActor);
    TestEqual(TEXT("name policy never changes prototype"),Unit->Prototype,BeforePrototype);
    TestTrue(TEXT("name policy never changes formation transform"),Unit->GetActorTransform().Equals(BeforeTransform));
    FEISavedUnit FreshHero;FreshHero.MobName=TEXT("Hero");
    TestTrue(TEXT("new scripted Hero record receives campaign default"),EIUnitView::SetCampaignHeroName(FreshHero,World));
    TestEqual(TEXT("scripted Hero internal alias retained"),FreshHero.MobName,FString(TEXT("Hero")));
    TestEqual(TEXT("scripted Hero default is same as primary"),FreshHero.DisplayName,Unit->DisplayName);
    const auto FreshName=EIUnitView::SavedName(FreshHero);
    TestTrue(TEXT("new default provenance remains explicit"),FreshHero.bHasNameSource && FreshName.kind==(Astral?ei::unitview::NameKind::TextKey:ei::unitview::NameKind::PrototypeTitle));
    FEISavedUnit Custom;Custom.DisplayName=TEXT("Guest üЖ");
    TestFalse(TEXT("legacy explicit custom name is not replaced"),EIUnitView::SetCampaignHeroName(Custom,World));
    TestEqual(TEXT("legacy custom characters preserved"),Custom.DisplayName,FString(TEXT("Guest üЖ")));
    Custom={};EIUnitView::SetSavedName(Custom,TEXT("Zak"),{ei::unitview::NameKind::Literal,"Zak"});
    TestFalse(TEXT("explicit literal equal to old default is not guessed"),EIUnitView::SetCampaignHeroName(Custom,World));
    EIUnitView::RestoreName(*Unit,Custom);
    TestTrue(TEXT("saved custom literal restores over new default"),Unit->DisplayName==TEXT("Zak") && Unit->ReadNameSource().kind==ei::unitview::NameKind::Literal);
    Unit->MobName=BeforeMobName;Unit->ScriptId=BeforeScriptId;
    NameView.name = {ei::unitview::NameKind::TextKey, "missing_internal_name"};
    TestFalse(TEXT("missing localized title never reveals internal text key"), EIUnitView::LocalizedName(NameView, World).Contains(TEXT("missing_internal_name")));
    Unit->bPlayerUnit = true;
    Unit->Prototype = TEXT("Human Hero");
    Unit->HP = 30;
    Unit->Stats.MaxHP = 60;
    Unit->Mana = 12;
    Unit->Stats.MaxMana = 24;
    Unit->Stats.InfoScale = 1.37f;
    Unit->Stats.Altitude = .42f;
    Unit->Body.empty = false;
    Unit->Body.parts[2] = {2, 7, 1, .1f, -6, 5, 2};
    Unit->Weapons = {TEXT("weapon value")};
    Unit->SpawnRecord.Template = TEXT("model value");
    auto CountUnits = [&]() { int32 Count = 0; for (TActorIterator<AEIUnit> It(World); It; ++It) ++Count; return Count; };
    const int32 Before = CountUnits();
    const FVector Feet = Unit->FeetLocation();
    const FVector ActorLocation = Unit->GetActorLocation();
    auto Read = [&](ei::unitview::Identity Identity, ei::unitview::Name Name, bool Visible)
    {
        const FTransform Transform = Unit->GetActorTransform();
        const FVector CurrentFeet = Unit->FeetLocation();
        const bool Collision = Unit->GetActorEnableCollision();
        const float Health = Unit->HP, Stamina = Unit->Mana;
        const auto Result = EIUnitView::ReadNative(*Unit, Identity, MoveTemp(Name), Visible);
        TestTrue(TEXT("each read preserves actor transform"), Unit->GetActorTransform().Equals(Transform));
        TestEqual(TEXT("each read preserves current shape-derived feet"), Unit->FeetLocation(), CurrentFeet);
        TestEqual(TEXT("each read preserves current collision policy"), Unit->GetActorEnableCollision(), Collision);
        TestEqual(TEXT("each read preserves health"), Unit->HP, Health);
        TestEqual(TEXT("each read preserves stamina"), Unit->Mana, Stamina);
        return Result;
    };
    const auto View = Read({50, 3, 1, 1},
        {ei::unitview::NameKind::Literal, "Guest üЖ"}, true);
    TestTrue(TEXT("finite actual native view"), ei::unitview::valid(View));
    TestTrue(TEXT("owned hero selectable"), ei::unitview::canSelectOwned(View, 1, 3));
    TestFalse(TEXT("other player's hero not selectable"), ei::unitview::canSelectOwned(View, 0, 3));
    TestEqual(TEXT("registry identity preserved"), View.identity.entity, uint64_t(50));
    TestEqual(TEXT("actual pool"), View.health, 30.f);
    TestTrue(TEXT("actual runtime display scale is explicit readonly data"),View.hasPanelScale && View.infoScale==1.37f && View.altitude==.42f);
    TestEqual(TEXT("actual native feet, cm"), View.feet[2], Feet.Z);
    TestEqual(TEXT("disabled body part retains signed HP"), View.body[2].current, -6.f);
    TestEqual(TEXT("disabled body state"), View.body[2].state, 2);
    TestTrue(TEXT("weapons copied"), View.appearance.weapons == std::vector<std::string>{"weapon value"});
    TestTrue(TEXT("party gear is an explicit override"), View.appearance.ownWeapons);
    Unit->HP = 10;
    Unit->Weapons.Reset();
    TestEqual(TEXT("published value independent of subsequent actor mutation"), View.health, 30.f);
    TestEqual(TEXT("copied equipment not shared storage"), View.appearance.weapons.size(), size_t(1));
    Unit->bScriptBlocked = true;
    auto Blocked = Read({50, 3, 2, 1}, {}, true);
    TestFalse(TEXT("normal script block reflected in Move availability"),
        ei::unitview::canRequest(Blocked, 1, 3, ei::unitview::Action::Move));
    ei::coophud::Selection Guest;
    Guest.prepare({3, 1, true});
    TestTrue(TEXT("guest selects its script-blocked unit"), Guest.select(Blocked));
    auto Leader = View;
    Leader.identity.entity = 51;
    TestTrue(TEXT("script block permits an explicit guest Follow"), Guest.request(Blocked, ei::coop::Action::Follow, &Leader).has_value());
    TestTrue(TEXT("script block permits a guest formation follower"), Guest.request(Blocked, ei::coop::Action::FormationFollow, &Leader).has_value());
    Unit->bScriptControlled = true;
    Unit->SpawnRecord.bHasWeapons = false;
    TestTrue(TEXT("a script-controlled party hero still shows its own empty loadout"),
        Read({50, 3, 3, 1}, {}, true).appearance.ownWeapons);
    Unit->bPlayerUnit = false;
    auto PrototypeGear = Read({50, 3, 3, 1}, {}, true);
    TestFalse(TEXT("NPC look preserves prototype fallback"), PrototypeGear.appearance.ownWeapons);
    Unit->SpawnRecord.bHasWeapons = true;
    auto ExplicitBare = Read({50, 3, 4, 1}, {}, true);
    TestTrue(TEXT("explicitly empty gear must remain bare"), ExplicitBare.appearance.ownWeapons);
    TestTrue(TEXT("explicitly empty gear stays empty"), ExplicitBare.appearance.weapons.empty());
    Unit->bPlayerUnit = true;
    Unit->SetActorHiddenInGame(true);
    auto CameraHidden = Read({50, 3, 5, 1}, {}, true);
    TestTrue(TEXT("render-only camera hiding keeps the owned HUD hero"),
        ei::unitview::canSelectOwned(CameraHidden, 1, 3));
    Unit->bFogged = true;
    auto Fogged = Read({50, 3, 6, 1}, {}, true);
    TestFalse(TEXT("fog-hidden actor cannot be inspected"), ei::unitview::canInspect(Fogged, 3));
    Unit->bFogged = false;
    Unit->SetScriptHidden(true);
    auto Hidden = Read({50, 3, 7, 1}, {}, true);
    TestFalse(TEXT("script-hidden actor cannot be inspected"), ei::unitview::canInspect(Hidden, 3));
    TestEqual(TEXT("reads spawn no fake gameplay actors"), CountUnits(), Before);
    // SetScriptHidden above deliberately disables collision, which changes
    // GetSimpleCollisionHalfHeight/FeetLocation in UE5.8. Actor translation is
    // stable; each read's shape-derived feet are checked at its own call site.
    TestEqual(TEXT("reads do not move the actor"), Unit->GetActorLocation(), ActorLocation);
    TestEqual(TEXT("reads do not damage or heal"), Unit->HP, 10.f);
    return true;
}
#endif
