#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopInternal.h"
#include "EIBeltCast.h"
#include "EICoopGameMode.h"
#include "EICoopReplica.h"
#include "EICoopViewWire.h"
#include "EIGameData.h"
#include "Dom/JsonObject.h"
#include "EIArenaState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Navigation/PathFollowingComponent.h"
#include "EICoopState.h"
#include "EIAudioSubsystem.h"
#include "EIFigureComponent.h"
#include "EIGraphicsSettings.h"
#include "EIOptions.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopCombatTargetScopeTest, "CursedLands.Coop.Combat.TargetScope",
                                 (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
                                  EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
                                     EAutomationTestFlags::EngineFilter)
bool FEICoopCombatTargetScopeTest::RunTest(const FString &Parameters)
{
    UGameInstance *GI = nullptr;
    if (GEngine)
        for (const FWorldContext &Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("native data game instance"), GI))
        return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("real database already open"), Data && Data->IsOpen() && Data->Game().db))
        return false;
    const auto Init = UWorld::InitializationValues()
                          .AllowAudioPlayback(false)
                          .CreatePhysicsScene(true)
                          .CreateNavigation(false)
                          .CreateAISystem(true);
    UWorld *World =
        UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    UWorld *ForeignWorld =
        UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestTrue(TEXT("two actual worlds"), World && ForeignWorld))
        return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
        ForeignWorld->DestroyWorld(false);
    };
    // An actual failed startup has no party body. Reporting it must not
    // dereference Party[1] or overwrite the caller's precise startup error.
    ForeignWorld->SetGameInstance(GI);
    auto EmptyMode = ForeignWorld->SpawnActor<AEICoopGameMode>();
    if (!TestNotNull(TEXT("actual empty co-op mode"), EmptyMode))
        return false;
    auto Report = MakeShared<FJsonObject>();
    Report->SetStringField(TEXT("error"), TEXT("precise startup failure"));
    EmptyMode->AppendCombatResult(Report);
    EmptyMode->AppendLiveDiagnostics(Report);
    TestFalse(TEXT("empty report raw guest absent"), Report->GetObjectField(TEXT("live"))->GetObjectField(TEXT("guest"))->GetBoolField(TEXT("present")));
    TestEqual(TEXT("empty report raw distance absent"), Report->GetObjectField(TEXT("live"))->GetNumberField(TEXT("distance_cm")), -1.0);
    TestEqual(TEXT("startup error preserved in empty report"), Report->GetStringField(TEXT("error")),
              FString(TEXT("precise startup failure")));
    TestEqual(TEXT("absent actor has no invented cast count"), Report->GetNumberField(TEXT("casts_started")), -1.0);
    TestFalse(TEXT("missing actor not reported present"), Report->GetBoolField(TEXT("guest_actor_present")));
    TestFalse(TEXT("missing actor not reported dead"), Report->GetBoolField(TEXT("guest_actor_dead")));
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto Actor = [&]() { return World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn); };
    auto Caster = Actor(), Target = Actor(), OtherBoard = Actor(), Dead = Actor();
    auto Foreign = ForeignWorld->SpawnActor<AEIUnit>();
    auto AI = World->SpawnActor<AEIUnitAI>();
    auto DeadAI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("real combat actors"), Caster && Target && OtherBoard && Dead && Foreign && AI && DeadAI))
        return false;
    EmptyMode->Party.Add(Foreign);
    auto Partial = MakeShared<FJsonObject>();
    Partial->SetStringField(TEXT("error"), TEXT("guest body missing"));
    EmptyMode->AppendCombatResult(Partial);
    TestEqual(TEXT("one-body report preserves error"), Partial->GetStringField(TEXT("error")),
              FString(TEXT("guest body missing")));
    TestFalse(TEXT("one-body report has no guest"), Partial->GetBoolField(TEXT("guest_actor_present")));
    AI->Possess(Caster);
    DeadAI->Possess(Dead);
    Caster->bPlayerUnit = Dead->bPlayerUnit = true;
    Caster->Skills.Init(100, 6);
    Caster->Spells = {TEXT("healing")};
    Caster->Stats.Intel = 25;
    Caster->Stats.MaxMana = 1000;
    Caster->Mana = 1000;
    Caster->SetActorLocation(FVector(0, 0, 200));
    Target->SetActorLocation(FVector(300, 0, 200));
    OtherBoard->SetActorLocation(FVector(300, 0, 200));
    // Read-only probe diagnostics must survive a real world without nav data
    // and preserve the actual moving-actor reach test (request success is not completion).
    auto ProbeMode = World->SpawnActor<AEICoopGameMode>();
    if (!TestNotNull(TEXT("actual paired diagnostic mode"), ProbeMode)) return false;
    ProbeMode->Party = {Target, Caster};
    ProbeMode->ObserveCombatMoves(AI);
    ProbeMode->ObserveCombatMoves(AI); // serial probe setup must never double-register
    const auto Following = AI->GetPathFollowingComponent();
    if (!TestNotNull(TEXT("actual native following component"), Following)) return false;
    Following->RequestMoveWithImmediateFinish(EPathFollowingResult::Blocked);
    TestEqual(TEXT("real native failed completion observed once"), ProbeMode->CoopAuthority->MoveCompletions, 1);
    TestEqual(TEXT("actual completion distinct from request-success enum"), ProbeMode->CoopAuthority->LastMoveCompletionCode, int32(EPathFollowingResult::Blocked));
    Following->RequestMoveWithImmediateFinish(EPathFollowingResult::Success);
    TestEqual(TEXT("next actual native completion counted"), ProbeMode->CoopAuthority->MoveCompletions, 2);
    TestEqual(TEXT("actual success completion retained"), ProbeMode->CoopAuthority->LastMoveCompletionCode, int32(EPathFollowingResult::Success));

    auto Diagnostic = MakeShared<FJsonObject>();
    ProbeMode->AppendLiveDiagnostics(Diagnostic);
    const auto ActorDiagnostic = Diagnostic->GetObjectField(TEXT("live"))->GetObjectField(TEXT("guest"));
    const auto Navigation = ActorDiagnostic->GetObjectField(TEXT("navigation_query"));
    TestFalse(TEXT("absent real nav data is explicit"), Navigation->GetBoolField(TEXT("available")));
    TestFalse(TEXT("300cm target not silently reported within 190cm melee approach"), Navigation->GetBoolField(TEXT("current_actor_goal_reached")));
    TestEqual(TEXT("request result type explicit"), ActorDiagnostic->GetStringField(TEXT("last_move_result_kind")), FString(TEXT("EPathFollowingRequestResult, not completion")));
    Target->SetActorLocation(Caster->GetActorLocation() + FVector(100, 0, 0));
    auto NearDiagnostic = MakeShared<FJsonObject>();
    ProbeMode->AppendLiveDiagnostics(NearDiagnostic);
    TestTrue(TEXT("actual nearby actor passes same moving-goal reach test"), NearDiagnostic->GetObjectField(TEXT("live"))->GetObjectField(TEXT("guest"))->GetObjectField(TEXT("navigation_query"))->GetBoolField(TEXT("current_actor_goal_reached")));
    Target->SetActorLocation(FVector(300, 0, 200));
    ei::coop::Command Attack;
    Attack.action = ei::coop::Action::Attack;
    Attack.actor = 1;
    Attack.target = 2;
    ei::coop::Command Spell;
    Spell.action = ei::coop::Action::Cast;
    Spell.actor = 1;
    Spell.target = 2;
    Spell.spell = "healing";
    TestTrue(TEXT("ordinary actual same-world target"), EICoopBridge::TargetScope(Caster, Target));
    TestTrue(TEXT("owned living Attack can enter real AI"), EICoopBridge::CanCombatCommand(Caster, Target, Attack));
    TestTrue(TEXT("known usable Healing can enter real AI"), EICoopBridge::CanCombatCommand(Caster, Target, Spell));
    TestFalse(TEXT("foreign world target refused"), EICoopBridge::CanCombatCommand(Caster, Foreign, Attack));
    TestFalse(TEXT("foreign world spell refused"), EICoopBridge::CanCombatCommand(Caster, Foreign, Spell));
    TestFalse(TEXT("missing requested target is no point-cast fallback"),
              EICoopBridge::CanCombatCommand(Caster, nullptr, Spell));
    auto Unknown = Spell;
    Unknown.spell = "fireworks";
    TestFalse(TEXT("unknown spell refused"), EICoopBridge::CanCombatCommand(Caster, Target, Unknown));
    Caster->bScriptBlocked = true;
    TestFalse(TEXT("authored cast block preserved"), EICoopBridge::CanCombatCommand(Caster, Target, Spell));
    Caster->bScriptBlocked = false;
    // CL-387: a guest's cast passes the host's own gate (EIBeltCast::OrderSpell). A feebleminded caster's command is
    // the order's refusal (OrderCast's "can't cast" on every seat), not a silent gate refusal of the guest's own.
    ei::spells::Buff Feeble;
    Feeble.ticks = 1;
    Feeble.noCast = true;
    Caster->AddBuff("feeblemind", Feeble);
    TestTrue(TEXT("CL-387 feebleminded caster reaches the order as on the host"),
             Caster->CannotCast() && EICoopBridge::CanCombatCommand(Caster, Target, Spell));
    Caster->Buffs.erase("feeblemind");
    TestEqual(TEXT("CL-387 guest gate is the host's"), EICoopBridge::CanCombatCommand(Caster, Target, Spell),
              EIBeltCast::OrderSpell(*Caster, TEXT("healing"), Target, nullptr, false, true).bOk);
    // CL-388: the aimed belt use (the host's CastOn and a guest's GuestAimedBelt both run EIBeltCast::OrderBelt) obeys the
    // holder's script block in the shared order; before, only the host's caller asked Obeys.
    const FString Potion = TEXT("tiny potion 1");
    Caster->QuickItems = {Potion};
    if (TestTrue(TEXT("CL-388 the holder's potion on itself passes the shared belt gate"),
                 EIBeltCast::OrderBelt(*Caster, Potion, Caster, nullptr, false, true).bOk))
    {
        Caster->bScriptBlocked = true;
        TestFalse(TEXT("CL-388 a script-held holder's aimed belt use is refused by the shared order"),
                  EIBeltCast::OrderBelt(*Caster, Potion, Caster, nullptr, false, true).bOk);
        Caster->bScriptBlocked = false;
    }
    Caster->QuickItems.Reset();
    auto InPlace = Spell;
    InPlace.inPlace = true;
    Target->SetActorLocation(FVector(1000000, 0, 200));
    TestFalse(TEXT("CL-387 in place out of range refused"), EICoopBridge::CanCombatCommand(Caster, Target, InPlace));
    Target->SetActorLocation(FVector(300, 0, 200));
    Dead->Skills = Caster->Skills;
    Dead->Spells = Caster->Spells;
    Dead->Stats.Intel = 25;
    Dead->Stats.MaxMana = 1000;
    Dead->Kill();
    TestFalse(TEXT("actual dead owner Attack refused"), EICoopBridge::CanCombatCommand(Dead, Target, Attack));
    TestFalse(TEXT("actual dead owner Cast refused"), EICoopBridge::CanCombatCommand(Dead, Target, Spell));
    TestFalse(TEXT("dead requested target refused"), EICoopBridge::CanCombatCommand(Caster, Dead, Spell));
    FURL URL;
    URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("actual arena board policy"), World->SetGameMode(URL)))
        return false;
    auto Mode = World->GetAuthGameMode<AEIArenaGameMode>();
    if (!TestNotNull(TEXT("isolated arena mode"), Mode))
        return false;
    Mode->Arena.Reset(new FEIArenaState());
    auto &Board = Mode->Arena->Boards[0];
    Board = std::make_unique<FEIArenaBoard>();
    Board->bFighting = true;
    auto &Other = Mode->Arena->Boards[1];
    Other = std::make_unique<FEIArenaBoard>();
    Other->Player = 1;
    Other->bFighting = true;
    Mode->Arena->Membership.Add(Caster, Board.get());
    Mode->Arena->Membership.Add(Target, Board.get());
    Mode->Arena->Membership.Add(OtherBoard, Other.get());
    TestTrue(TEXT("actual same active board Attack allowed"), EICoopBridge::CanCombatCommand(Caster, Target, Attack));
    TestFalse(TEXT("foreign actual board Attack refused"), EICoopBridge::CanCombatCommand(Caster, OtherBoard, Attack));
    TestFalse(TEXT("foreign actual board Cast refused"), EICoopBridge::CanCombatCommand(Caster, OtherBoard, Spell));
    Board->bFighting = false;
    TestFalse(TEXT("noncombat board refuses Attack"), EICoopBridge::CanCombatCommand(Caster, Target, Attack));
    return true;
}

// GH-367. Ending Strength or Weakness at death rescales all six body parts. Their combined
// damage can exceed the old maximum. The actual death row must still reach a living replica.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopLethalBuffTest, "CursedLands.Coop.Combat.LethalBuff",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopLethalBuffTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) { Game = Open->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance with original stats"), Game)) return false;
    auto* Data = Game->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("base campaign data"), Data && Data->IsOpen())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    using Decision = ei::coopview::Decision;
    int64 Id = 40;
    for (int32 Owner : {0, 1, -1, -2})
    {
        ++Id;
        const FString Case = FString::Printf(TEXT("player %d "), Owner);
        const FString Prototype = Owner >= 0 ? TEXT("Human Hero") : TEXT("OgreGipatF7");
        const auto Stats = Data->UnitStats(Prototype);
        auto* Target = World->SpawnActor<AEIUnit>(FVector(Id * 300, 0, 100), FRotator::ZeroRotator);
        auto* Replica = World->SpawnActor<AEICoopReplica>();
        if (!TestTrue(*(Case + TEXT("actors and stats")), Target && Replica && Stats.bFound)) return false;
        Target->Prototype = Prototype;
        Target->bPlayerUnit = Owner >= 0;
        Target->ApplyStats(Stats);
        Target->SpawnRecord.Template = Stats.Figure;
        Target->SpawnRecord.Complexion = Stats.Complexion;
        if (!TestTrue(*(Case + TEXT("original body and figure")), !Target->Body.empty &&
            Target->SetupFigure(Stats.Figure, TEXT("default0"), Stats.Complexion, {}))) return false;
        ei::spells::Buff Buff;
        Buff.ticks = 100;
        Buff.hpMul = Owner == 1 ? .75f : 1.5f;
        Target->AddBuff(Owner == 1 ? "weakness" : "strength", Buff);
        const float Boosted = Target->Stats.MaxHP;
        TestFalse(*(Case + TEXT("the effect changed the maximum")), FMath::IsNearlyEqual(Boosted, Stats.MaxHP));
        const int32 Player = FMath::Max(Owner, -1);
        FEICoopSpawn First;
        First.View = EICoopViewWire::Capture(*Target, Id, Player);
        First.Motion = EICoopViewWire::CaptureMotion(*Target, Id, 1);
        if (!TestTrue(*(Case + TEXT("initial live view")), Replica->Initialize(First, 3, 1) &&
            Replica->ReadView() && Replica->ReadView()->alive)) return false;
        if (Owner == -2) Target->Kill(ei::anim::BlowSide::Front);
        else Target->TakeDamage(Boosted * 1.5f, FDamageEvent(), nullptr, nullptr);
        TestFalse(*(Case + TEXT("lethal blow on the authority")), Target->IsAlive());
        TestTrue(*(Case + TEXT("the maximum returned")), FMath::IsNearlyEqual(Target->Stats.MaxHP, Stats.MaxHP));
        TestEqual(*(Case + TEXT("dead unit health")), Target->HP, 0.f);
        auto Meta = EICoopViewWire::Capture(*Target, Id, Player);
        Meta.Version = 2;
        const FEICoopMotion Lethal = EICoopViewWire::CaptureMotion(*Target, Id, 2);
        TestTrue(*(Case + TEXT("valid death pose")), Lethal.Dead && !Lethal.Clip.IsEmpty() && EICoopViewWire::ValidPose(Lethal));
        // The last hit can arrive before or after the change to the maximum.
        if (Owner >= 0)
            TestTrue(*(Case + TEXT("death buffered")), Replica->ApplyViewMotion(3, 2, Lethal) == Decision::QueuedFutureMetadata);
        TestTrue(*(Case + TEXT("new maximum received")), Replica->ApplyViewMetadata(3, Meta) == Decision::Accepted);
        if (Owner < 0)
            TestTrue(*(Case + TEXT("death accepted")), Replica->ApplyViewMotion(3, 2, Lethal) == Decision::Accepted);
        const auto* View = Replica->ReadView();
        TestTrue(*(Case + TEXT("dead for selection and interaction")), View && !View->alive && View->health == 0.f);
        TestTrue(*(Case + TEXT("the shown figure fell")), Replica->Dead && Replica->HP == 0.f &&
            Replica->Figure && Replica->Figure->CurrentClip() == Lethal.Clip);
        Target->SetCoopScale(1.25f, 1.f);
        TestEqual(*(Case + TEXT("still dead after a scale change")), Target->HP, 0.f);
        if (Owner >= 0)
        {
            Target->Rise(Target->Stats.MaxHP);
            TestTrue(*(Case + TEXT("revival restores health")), Target->IsAlive() &&
                FMath::IsNearlyEqual(Target->HP, Target->Stats.MaxHP, .01f));
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBodySeveringTest, "CursedLands.Campaign.Combat.BodySevering",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIBodySeveringTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
            {
                Game = Open->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with reference data"), Game)) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    const int32 OldSevered = EIOptions::Get("gfx_severed_limbs");
    EIOptions::Set("gfx_severed_limbs", 1);
    ON_SCOPE_EXIT { EIOptions::Set("gfx_severed_limbs", OldSevered); };
    if (!TestTrue(TEXT("figure detachment enabled"), EIGraphicsSettings::On("gfx_severed_limbs"))) return false;

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Target = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    AEIUnit* Source = World->SpawnActor<AEIUnit>(FVector(200, 0, 0), FRotator::ZeroRotator, Spawn);
    UEIAudioSubsystem* Audio = World->GetSubsystem<UEIAudioSubsystem>();
    if (!TestTrue(TEXT("real combat actors and acknowledgement subsystem"), Target && Source && Audio)) return false;
    if (!TestTrue(TEXT("original human figure loaded"),
        Target->Figure->Setup(TEXT("unhuma"), TEXT("default0"), FVector::ZeroVector, {}))) return false;
    const auto VisibleParts = [&]
    {
        int32 Count = 0;
        for (const UStaticMeshComponent* Part : Target->Figure->Parts())
            if (Part->IsVisible()) ++Count;
        return Count;
    };
    const int32 AttachedParts = VisibleParts();
    if (!TestTrue(TEXT("attached figure starts with visible mesh parts"), AttachedParts > 0)) return false;
    Target->bPlayerUnit = true;
    Target->Stats.MaxHP = 100;
    const ei::play::Body Initial = ei::play::makeBody({
        ei::play::PartSpec{}, {1, 0, 1, 0.75f}, {3, (1u << 3) | 1u, 0.2f, 0.25f}, {}, {}, {}
    }, 100);
    const auto ResetTarget = [&]
    {
        Target->Body = Initial;
        Target->HP = 100;
        Target->PartsSevered = 0;
        Target->Figure->SetSevered(0, false);
    };
    const int32 LegBefore = Audio->AcksByCode.FindRef(ei::acks::LEG_CRIPPLED);
    const int32 ArmBefore = Audio->AcksByCode.FindRef(ei::acks::ARM_CRIPPLED);
    FEISpellDamageEvent Spell;
    Spell.bOwnerOnly = Spell.bParts = true;
    Spell.Parts[2] = 100;
    Spell.Type = 4;
    ResetTarget();
    Target->TakeDamage(100, Spell, nullptr, nullptr);
    TestEqual(TEXT("same-sized non-severing spell disables the part"), Target->Body.parts[2].state, 2);
    TestEqual(TEXT("disabled part stays on the figure"), Target->Figure->SeveredMask(), 0);
    ei::play::healBody(Target->Body, 25);
    TestEqual(TEXT("disabled part can heal"), Target->Body.parts[2].state, 3);

    Spell.Type = 3;
    ResetTarget();
    Target->TakeDamage(100, Spell, nullptr, nullptr);
    TestTrue(TEXT("layered spell victim survives"), Target->IsAlive() && Target->HP == 75);
    TestEqual(TEXT("post-layer fire share at the part maximum severs"), Target->Body.parts[2].state, 1);
    TestEqual(TEXT("whole-body hit updates the figure"), Target->Figure->SeveredMask(), 1 << 2);
    TestEqual(TEXT("one part counted once"), Target->PartsSevered, 1);
    TestEqual(TEXT("acknowledgement follows the authored leg type"), Audio->AcksByCode.FindRef(ei::acks::LEG_CRIPPLED), LegBefore + 1);
    TestEqual(TEXT("arm slot does not trigger an arm acknowledgement for a leg"), Audio->AcksByCode.FindRef(ei::acks::ARM_CRIPPLED), ArmBefore);
    ei::play::healBody(Target->Body, 25);
    TestEqual(TEXT("severed part cannot heal"), Target->Body.parts[2].state, 1);
    UEISaveGame* Save = NewObject<UEISaveGame>();
    Target->SaveState(Save->Party.AddDefaulted_GetRef());
    TArray<uint8> Bytes;
    TestTrue(TEXT("part state serializes"), UGameplayStatics::SaveGameToMemory(Save, Bytes));
    const UEISaveGame* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("serialized part state reloads"), Loaded && Loaded->Party.Num() == 1)) return false;
    ResetTarget();
    Target->RestoreState(Loaded->Party[0]);
    TestEqual(TEXT("severed part survives save/reload"), Target->Body.parts[2].state, 1);
    TestEqual(TEXT("restored figure shows the same detachment"), Target->Figure->SeveredMask(), 1 << 2);
    TestTrue(TEXT("restored figure hides a mesh part"), VisibleParts() < AttachedParts);

    ResetTarget();
    Spell.Type = INDEX_NONE;
    Spell.Parts[2] = 610;
    Target->TakeDamage(610, Spell, nullptr, nullptr);
    TestEqual(TEXT("accumulated overkill still severs without a typed event"), Target->Body.parts[2].state, 1);
    TestTrue(TEXT("untyped whole-body severing also hides the mesh"), VisibleParts() < AttachedParts);

    FEIHitDamageEvent Point;
    Point.HitInfo.Item = 2;
    Point.Types[0] = 24;
    ResetTarget();
    Target->TakeDamage(24, Point, nullptr, Source);
    TestEqual(TEXT("ordinary 24-point cutting blow severs"), Target->Body.parts[2].state, 1);
    ResetTarget();
    Source->CoopDamageMul = 1.5f;
    Point.Types[0] = 16;
    Target->TakeDamage(16, Point, nullptr, Source);
    TestEqual(TEXT("co-op scaling applies to the cutting threshold as well as HP"), Target->Body.parts[2].state, 1);
    ResetTarget();
    Point.Types[0] = Point.Types[3] = 8;
    Target->TakeDamage(16, Point, nullptr, Source);
    TestEqual(TEXT("same total split across two damage types disables without severing"), Target->Body.parts[2].state, 2);
    return !HasAnyErrors();
}
#endif
