#if WITH_DEV_AUTOMATION_TESTS
#include "EIDirectAim.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_controlguide.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIMissile.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitView.h"
#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectSceneryFoliageTest, "CursedLands.Campaign.Combat.DirectSceneryFoliage",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDirectSceneryFoliageTest::RunTest(const FString& Parameters)
{
    FString Root;
    ei::MobObject Tree;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
            {
                Root = Data->CampaignRoot();
                const auto Stock = ei::Mob::load(Data->Game().readFile("maps/zone1.mob"));
                for (const auto& Object : Stock.objects)
                    if (Object.nid == 851 && Object.templ == "nafltr56")
                    {
                        Tree = Object;
                        break;
                    }
                break;
            }
    if (!TestTrue(TEXT("installed base game supplies stock zone1 tree 851, nafltr56"), !Root.IsEmpty() && Tree.nid == 851))
        return false;
    Tree.rotation = {};
    Tree.position = {28, 28, 0};
    ei::Mob Fixture;
    Fixture.objects.push_back(Tree);

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native collision world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("production map actor"), Map)) return false;
    Map->bCollision = true;
    Map->bWind = false;
    Map->SceneryFactory = [Fixture] { return Fixture; };
    Map->TerrainFactory = [](const ei::ResArchive& Archive, const std::string& Name)
    {
        auto Terrain = ei::arena::courtyardHeader(Archive.read(ei::Terrain::resolvePrefix(Archive, Name) + ".mp"), false);
        if (Terrain)
        {
            Terrain->texturesCount = 0;
            Terrain->textureSize = Terrain->tileSize = 1;
            std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
            std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), uint16(0));
        }
        return Terrain;
    };
    FString Failure;
    if (!Map->LoadMap(Root, TEXT("zone1"), TEXT("zone1"), false, false, Failure))
    {
        AddError(Failure);
        return false;
    }

    struct FRay { FVector Start, End; };
    const FVector Origin(2800, -2800, 0);
    const FVector Shift(0, -1200, 0);
    FCollisionObjectQueryParams Objects;
    Objects.AddObjectTypesToQuery(ECC_WorldStatic);
    Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Shooter = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Target = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("native shooter, victim and attack controller"), Shooter && Target && AI)) return false;
    AI->Possess(Shooter);
    Shooter->HP = Target->HP = 100.0f;
    Shooter->Stats.MaxHP = Target->Stats.MaxHP = 100.0f;
    Shooter->Side = 1;
    Target->Side = 2;
    Shooter->Stats.ToHit = 10000.0f;
    Shooter->Stats.bRanged = true;
    Target->Stats.Parry = 0.0f;
    Target->Body.empty = true;
    Target->Stats.Armour.Init(0.0f, 7);

    const auto RawHit = [&](const FRay& Ray)
    {
        FHitResult Hit;
        FCollisionQueryParams Params(SCENE_QUERY_STAT(EIDirectFoliageControl), false, Shooter);
        Params.AddIgnoredActor(Target);
        World->LineTraceSingleByObjectType(Hit, Ray.Start, Ray.End, Objects, Params);
        return Hit;
    };
    const auto IsCrown = [Map](const FHitResult& Hit)
    {
        return Hit.GetActor() == Map && Hit.GetComponent() &&
            Map->SightPass.ContainsByPredicate([&](const auto& Component) { return Component.Get() == Hit.GetComponent(); });
    };

    FRay Crown{FVector::ZeroVector, FVector::ZeroVector};
    const UPrimitiveComponent* OriginalCrown = nullptr;
    // The stock trunk is within 51 cm of centre. Sweep through the off-axis
    // crown cards until we have a raw Chaos hit on its actual component.
    for (double Y = -250; Y <= 250 && !OriginalCrown; Y += 25)
    {
        if (FMath::Abs(Y) < 100) continue;
        for (double Z = 250; Z <= 700 && !OriginalCrown; Z += 25)
        {
            const FRay Candidate{Origin + FVector(-500, Y, Z), Origin + FVector(500, Y, Z)};
            const FHitResult Hit = RawHit(Candidate);
            if (IsCrown(Hit))
            {
                Crown = Candidate;
                OriginalCrown = Hit.GetComponent();
            }
        }
    }
    if (!TestNotNull(TEXT("generic collision hits the stock crown outside the trunk"), OriginalCrown)) return false;

    const FRay Trunk{Origin + FVector(-500, 0, 100), Origin + FVector(500, 0, 100)};
    const FHitResult TrunkHit = RawHit(Trunk);
    if (!TestTrue(TEXT("low ray physically hits a different solid trunk component"),
        TrunkHit.GetActor() == Map && TrunkHit.GetComponent() && !IsCrown(TrunkHit))) return false;

    const auto CheckShot = [&](const TCHAR* Name, const FRay& Ray, bool bPasses)
    {
        const FString Label(Name);
        Shooter->SetActorLocation(Shooter->GetActorLocation() + Ray.Start - EIDirectAim::Muzzle(Shooter));
        Target->SetActorLocation(Ray.End - FVector(30, 0, 0));
        const FVector From = EIDirectAim::Muzzle(Shooter);
        TestTrue(Label + TEXT(" starts at the same muzzle for preview and release"), From.Equals(Ray.Start, 0.1));

        const float Wall = EIDirectAim::SceneFraction(World, Shooter, From, Ray.End);
        float Fraction = Wall;
        auto* Recipient = EIDirectAim::RayBody(World, Shooter, From, Ray.End, Fraction);
        ei::controlguide::PreviewIn Preview;
        Preview.ranged = true;
        Preview.target = Preview.targetShown = Recipient == Target;
        Preview.enemy = true;
        Preview.wallBefore = Wall < 1.0f;
        TestEqual(Label + TEXT(" gives the reticle's ranged target or obstruction verdict"),
            int32(ei::controlguide::preview(Preview).kind),
            int32(bPasses ? ei::controlguide::Kind::Reach : ei::controlguide::Kind::Blocked));

        const int32 Blocked = AEIMissile::DirectBlocked;
        const int32 Arrived = AEIMissile::DirectArrived;
        const int32 Contacts = AI->DirectContacts;
        auto* Missile = World->SpawnActor<AEIMissile>(From, FRotator::ZeroRotator, Spawn);
        if (!TestNotNull(Label + TEXT(" launched a native direct missile"), Missile)) return;
        ei::direct::Shot Prepared;
        Prepared.raw = 1.0f;
        Prepared.types[2] = 1.0f;
        Prepared.aim = 1;
        Missile->LaunchDirect(Shooter, FVector::ForwardVector, Prepared, 2000.0f);
        Missile->Tick(0.2857143f);  // 8 m, beyond the tree and short of the recipient.
        TestEqual(Label + TEXT(" only blocks flight on solid geometry"), AEIMissile::DirectBlocked, Blocked + (bPasses ? 0 : 1));
        if (bPasses && TestFalse(Label + TEXT(" leaves the shaft in flight past the crown"), Missile->IsActorBeingDestroyed()))
        {
            TestTrue(Label + TEXT(" has reached the far side of the tree"), Missile->GetActorLocation().Equals(From + FVector(800, 0, 0), 0.5));
            Missile->Tick(0.1f);
        }
        TestEqual(Label + TEXT(" only reaches the body through non-solid foliage"), AEIMissile::DirectArrived, Arrived + (bPasses ? 1 : 0));
        TestEqual(Label + TEXT(" sends exactly the expected authoritative body contact"), AI->DirectContacts, Contacts + (bPasses ? 1 : 0));
        if (!Missile->IsActorBeingDestroyed()) Missile->Destroy();
    };
    CheckShot(TEXT("merged crown"), Crown, true);
    CheckShot(TEXT("merged trunk"), Trunk, false);

    // PAR-6b00257 / CL-655: a direct-view blow through the crown lands, as the reticle and Godot's melee_target
    // (scene_fraction == 1) say; through the trunk it does not. The authority's strike and the shown preview are
    // the one MeleePick. A short segment of the crown ray, within a 3 m weapon's reach.
    {
        FRay Short{FVector::ZeroVector, FVector::ZeroVector};
        for (double X = -500; X <= 300 && Short.End.IsZero(); X += 20)
        {
            const FRay Candidate{Origin + FVector(X, Crown.Start.Y - Origin.Y, Crown.Start.Z), Origin + FVector(X + 200, Crown.Start.Y - Origin.Y, Crown.Start.Z)};
            if (IsCrown(RawHit(Candidate))) Short = Candidate;
        }
        if (!TestFalse(TEXT("a 2 m segment of the crown ray meets the crown"), Short.End.IsZero())) return false;
        const FRay ShortTrunk{Origin + FVector(-100, 0, 100), Origin + FVector(100, 0, 100)};
        if (!TestTrue(TEXT("a 2 m trunk segment meets the trunk"), RawHit(ShortTrunk).bBlockingHit && !IsCrown(RawHit(ShortTrunk)))) return false;
        Shooter->Stats.bRanged = false;
        Shooter->Stats.Range = 300.0f;  // a 3 m polearm: the reach covers the 2 m
        const auto Melee = [&](const FRay& Ray, AEIUnit*& Strike, AActor*& Preview)
        {
            Shooter->SetActorLocation(Shooter->GetActorLocation() + Ray.Start - EIDirectAim::Muzzle(Shooter));
            Target->SetActorLocation(Target->GetActorLocation() + Ray.End - EIDirectAim::Muzzle(Target));
            Strike = AI->DirectMeleeTarget(FVector::ForwardVector, 300.0f);
            EIUnitView::Presentation Source;
            Preview = EIUnitView::ReadPresentation(Shooter, Source) ? EIDirectAim::ShownMelee(World, Source, FVector::ForwardVector) : nullptr;
        };
        AEIUnit* Strike = nullptr;
        AActor* Preview = nullptr;
        Melee(Short, Strike, Preview);
        TestTrue(TEXT("a blow through the crown reaches the foe (before: blocked)"), Strike == Target);
        TestTrue(TEXT("the reticle shows the same foe"), Preview == Target);
        Melee(ShortTrunk, Strike, Preview);
        TestNull(TEXT("a blow through the trunk is blocked"), Strike);
        TestNull(TEXT("and the reticle agrees"), Preview);
        Shooter->Stats.bRanged = true;
        Shooter->Stats.Range = 0.0f;
    }
    TestTrue(TEXT("ordinary scenery trace still hits the crown after the direct shot"), IsCrown(RawHit(Crown)));

    if (!TestTrue(TEXT("script position update promotes the same stock object"),
        Map->SetQueryObjectPosition(Tree.nid, {28, 40, 0}))) return false;
    TestFalse(TEXT("old location no longer has a crown collider"), RawHit(Crown).bBlockingHit);
    const FRay MovedCrown{Crown.Start + Shift, Crown.End + Shift};
    const FRay MovedTrunk{Trunk.Start + Shift, Trunk.End + Shift};
    const FHitResult NewCrown = RawHit(MovedCrown);
    if (!TestTrue(TEXT("ordinary trace hits the newly registered crown component at its scripted position"),
        IsCrown(NewCrown) && NewCrown.GetComponent() != OriginalCrown)) return false;
    const FHitResult NewTrunk = RawHit(MovedTrunk);
    if (!TestTrue(TEXT("the promoted trunk also retains ordinary collision"), NewTrunk.GetActor() == Map && !IsCrown(NewTrunk)))
        return false;
    CheckShot(TEXT("promoted crown"), MovedCrown, true);
    CheckShot(TEXT("promoted trunk"), MovedTrunk, false);
    TestTrue(TEXT("ordinary collision still hits the promoted crown after direct shots"), IsCrown(RawHit(MovedCrown)));
    return !HasAnyErrors();
}
#endif
