#if WITH_DEV_AUTOMATION_TESTS
// AUD-a78cd8c: the Woodsfolk's dart and spell origin asked for the part "rh3_tube00" and Rick's spell origin for
// "rh3_staff00"; the rigs name them "rh3.tube00" and "rh3.staff00" and the lookups compare names literally, so the
// shot started in front of the capsule and the spell at a generic figure point. Both now ask for the rig's names.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMuzzlePartTest, "CursedLands.Campaign.Combat.MuzzleParts",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMuzzlePartTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("a prototype for the stats"), Stats.bFound)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

    struct FCase { const TCHAR* Template; const TCHAR* Part; FVector Extent; };
    for (const FCase& C : {FCase{TEXT("unmodr"), TEXT("rh3.tube00"), FVector(0, 1, 0)}, FCase{TEXT("unmori"), TEXT("rh3.staff00"), FVector(0, -1, 0)}})
    {
        auto* Unit = World->SpawnActor<AEIUnit>(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
        if (!TestNotNull(TEXT("a unit"), Unit)) return false;
        Unit->Prototype = TEXT("Human Hero");
        Unit->ApplyStats(Stats);
        FEIUnitSpawn Look;
        Look.Prototype = Unit->Prototype;
        Look.Template = C.Template;
        if (!Unit->SetupGear(Look) || !Unit->Figure || !Unit->Figure->Template().Equals(C.Template, ESearchCase::IgnoreCase))
        {
            AddError(FString::Printf(TEXT("%s: the figure did not load"), C.Template));
            continue;
        }
        FVector Part;
        if (!TestTrue(FString::Printf(TEXT("%s has the part %s"), C.Template, C.Part), Unit->PartPoint(C.Part, Part))) continue;
        FVector Want, Got;
        TestTrue(FString::Printf(TEXT("%s: its box point"), C.Template), Unit->Figure->PartBoxPoint(C.Part, C.Extent, Want));
        TestTrue(FString::Printf(TEXT("%s: a cast point"), C.Template), EIUnitView::CastPoint(Unit, Got));
        TestTrue(FString::Printf(TEXT("%s: the spell starts at the %s (before: a generic figure point)"), C.Template, C.Part),
            Got.Equals(Want, 0.5));
        Unit->Destroy();
    }

    // CL-546: the deer (Lost in Astral's undead stag, its Autochess caster) cast from its body's pivot on its back. Its
    // spells start at the top of its head, its antlers; and the table finds an expansion figure under its prefixed
    // template too.
    TestEqual(TEXT("an expansion figure's rig name drops its asset prefix"), EIUnitView::RigName(TEXT("arena-lia/UnAnWiDe")), FString(TEXT("unanwide")));
    TestEqual(TEXT("a base figure's rig name is its template"), EIUnitView::RigName(TEXT("UnMoDr")), FString(TEXT("unmodr")));
    if (auto* Deer = World->SpawnActor<AEIUnit>(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator))
    {
        Deer->Prototype = TEXT("Human Hero");
        Deer->ApplyStats(Stats);
        FEIUnitSpawn Look;
        Look.Prototype = Deer->Prototype;
        Look.Template = TEXT("unanwide");
        if (TestTrue(TEXT("the deer's figure loads"), Deer->SetupGear(Look) && Deer->Figure && Deer->Figure->Template().Equals(TEXT("unanwide"), ESearchCase::IgnoreCase)))
        {
            FVector Cast, Antlers, Head, Body;
            TestTrue(TEXT("the deer has a cast point"), EIUnitView::CastPoint(Deer, Cast));
            TestTrue(TEXT("the top of its head"), Deer->Figure->PartBoxPoint(TEXT("hd"), FVector(0, 0, 1), Antlers));
            Deer->Figure->PartBoxPoint(TEXT("hd"), FVector::ZeroVector, Head);
            Deer->Figure->PartBoxPoint(TEXT("bd"), FVector::ZeroVector, Body);
            AddInfo(FString::Printf(TEXT("deer cast %s, head top %s, head %s, body %s"), *Cast.ToString(), *Antlers.ToString(), *Head.ToString(), *Body.ToString()));
            TestTrue(TEXT("the deer casts from its antlers (before: its body's pivot)"), Cast.Equals(Antlers, 0.5));
            TestTrue(TEXT("above its head"), Cast.Z > Head.Z && Cast.Z > Body.Z);
            TestTrue(TEXT("and ahead of its body"), Cast.X > Body.X);
        }
        Deer->Destroy();
    }

    // The physical shot asks for the same part.
    FString Source;
    if (FFileHelper::LoadFileToString(Source, *FPaths::Combine(FPaths::GameSourceDir(), TEXT("CursedLandsUE/Private/EIUnitAI.cpp"))))
    {
        TestTrue(TEXT("the dart starts at the blowpipe"), Source.Contains(TEXT("Rig == TEXT(\"unmodr\") ? TEXT(\"rh3.tube00\")")));
        TestFalse(TEXT("not at a part the rig lacks"), Source.Contains(TEXT("rh3_tube00")));
    }
    return !HasAnyErrors();
}
#endif
