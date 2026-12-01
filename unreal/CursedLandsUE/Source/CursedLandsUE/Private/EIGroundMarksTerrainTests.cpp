#if WITH_DEV_AUTOMATION_TESTS
#include "EIGroundMarks.h"
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGroundMarksTerrainCoordinatesTest,"CursedLands.Arena.GroundMarks.TerrainCoordinates",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGroundMarksTerrainCoordinatesTest::RunTest(const FString& Parameters)
{
    if(!TestNotNull(TEXT("engine context registry"),GEngine))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(World)GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT{if(World){World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);}};
    if(!TestNotNull(TEXT("isolated world"),World))return false;
    TestTrue(TEXT("owned world context"),GEngine->GetWorldContextFromWorld(World)!=nullptr);
    TestNull(TEXT("no shared game instance"),World->GetGameInstance());
    auto Map=World->SpawnActor<AEIMapActor>();auto Marks=World->SpawnActor<AEIGroundMarks>();
    if(!TestTrue(TEXT("real terrain and mark actors"),Map&&Marks))return false;
    ei::Bytes Header(38,0);auto Put=[&](int At,uint32_t V){for(int I=0;I<4;++I)Header[At+I]=uint8_t(V>>(I*8));};
    Put(0,ei::Terrain::MP_MAGIC);Put(16,2);Put(20,256);Put(28,64);
    auto Terrain=ei::arena::courtyardHeader(std::move(Header),false);
    if(!TestNotNull(TEXT("decoded synthetic64m terrain"),Terrain.get()))return false;
    auto Raw=Terrain.get();Raw->ground.assign(4096,3);Raw->liquidGround.assign(4096,255);Raw->water.assign(4096,-INFINITY);
    Raw->ground[32*64+21]=9;Raw->ground[32*64+22]=12;
    Raw->ground[3*64+2]=5;Raw->ground[3*64+3]=10;Raw->liquidGround[3*64+3]=13;Raw->water[3*64+3]=100;
    Map->InitializeQueryFixture(std::move(Terrain),ei::Mob{},{});Map->bArenaCoordinates=true;Marks->Map=Map;
    Marks->TrackTexture=UTexture2D::CreateTransient(Marks->TrackTexels,Marks->TrackTexels,PF_FloatRGBA);
    if(!TestNotNull(TEXT("owned snow track texture"),Marks->TrackTexture.Get()))return false;
    Marks->TrackTexture->UpdateResource();
    for(int Player=0;Player<9;++Player){
        const auto Origin=ei::arena::boardOrigin(Player);Map->SetActorLocation(FVector(Origin.x*100,-Origin.y*100,0));
        const float X=float(Origin.x+21.95437622070312),Y=float(Origin.y+32.1624755859375);
        TestEqual(TEXT("each translated board reads its own raw floor cell"),Marks->SnowGroundAt(X,Y),9);
        TestEqual(TEXT("mark rounds rather than flooring the same local sole"),Marks->MarkGroundAt(X,Y),12);
        TestEqual(TEXT("floor ground ignores the overlying liquid material"),Marks->SnowGroundAt(float(Origin.x+2.75),float(Origin.y+3.1)),5);
        TestEqual(TEXT("mark retains rounded liquid-over-land semantics"),Marks->MarkGroundAt(float(Origin.x+2.75),float(Origin.y+3.1)),13);
        TestEqual(TEXT("negative local raw cell rejected, never clamped"),Marks->SnowGroundAt(float(Origin.x-.1),float(Origin.y+3)),-1);
        TestEqual(TEXT("rounded negative half-cell keeps original row"),Marks->MarkGroundAt(float(Origin.x-.1),float(Origin.y+3)),3);
        TestEqual(TEXT("exact right boundary is off this board"),Marks->SnowGroundAt(float(Origin.x+64),float(Origin.y+32)),-1);
        TestEqual(TEXT("mark off-map fallback stays unnamed row8"),Marks->MarkGroundAt(float(Origin.x+64),float(Origin.y+32)),8);
        TestTrue(TEXT("source snow contact eligibility unchanged"),Marks->SnowAllowed(X,Y,Map->HeightAtEI(X,Y)));
        // Real StampSnow consumes the new query and retains world coordinates
        // for its track. The old direct read at(85,160) indexed10325/4096.
        Marks->TrackOrigin=FIntPoint(int32(Origin.x),int32(Origin.y));
        Marks->Track.Init(FFloat16Color(FLinearColor(0,0,-1000,0)),Marks->TrackTexels*Marks->TrackTexels);
        ei::marks::Sole Sole;Sole.valid=true;Sole.x=X;Sole.y=Y;Sole.w=.1f;Sole.h=.2f;Sole.height=Map->HeightAtEI(X,Y);
        const int Before=Marks->SnowStamps;Marks->StampSnow(Sole,Player);
        TestEqual(TEXT("real translated snow contact stamps once"),Marks->SnowStamps,Before+1);
        const int32 TX=FMath::FloorToInt((X-Marks->TrackOrigin.X)*Marks->TrackPerMetre),TY=FMath::FloorToInt((Y-Marks->TrackOrigin.Y)*Marks->TrackPerMetre);
        TestTrue(TEXT("world-positioned track receives the source pressure"),Marks->Track[TY*Marks->TrackTexels+TX].GetFloats().R>0);
    }
    const float Nan=std::numeric_limits<float>::quiet_NaN();
    TestEqual(TEXT("NaN raw lookup rejected before integer conversion"),Marks->SnowGroundAt(Nan,0),-1);
    TestEqual(TEXT("NaN mark preserves safe off-map row"),Marks->MarkGroundAt(Nan,0),8);
    Raw->ground.resize(1);TestEqual(TEXT("short backing store cannot be read"),Marks->SnowGroundAt(float(Map->GetActorLocation().X/100+21),float(-Map->GetActorLocation().Y/100+32)),-1);
    // Campaign maps ignore actor placement, retaining their pre-port coordinates.
    Map->bArenaCoordinates=false;Raw->ground.assign(4096,3);Raw->ground[32*64+21]=9;Raw->ground[32*64+22]=12;
    TestEqual(TEXT("campaign raw floor lookup unchanged"),Marks->SnowGroundAt(21.954376f,32.162476f),9);
    TestEqual(TEXT("campaign rounded mark lookup unchanged"),Marks->MarkGroundAt(21.954376f,32.162476f),12);
    Marks->Map.Reset();TestEqual(TEXT("no terrain rejects snow"),Marks->SnowGroundAt(0,0),-1);TestEqual(TEXT("no terrain has no material row"),Marks->MarkGroundAt(0,0),-1);
    return true;
}
#endif


#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGroundMarksOwnRandomTest,"CursedLands.Development.GroundMarks.OwnRandom",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGroundMarksOwnRandomTest::RunTest(const FString& Parameters)
{
    // Port audit AUD-f699228: the marks' draws must leave the engine's shared random state (campaign hit parts and
    // damage) as it was, so the blood option and the feet in view do not change later combat rolls.
    AEIGroundMarks* Marks=NewObject<AEIGroundMarks>(GetTransientPackage());
    if(!TestNotNull(TEXT("a ground marks actor"),Marks))return false;
    FMath::RandInit(4242);
    const int32 A=FMath::Rand(),B=FMath::Rand();
    FMath::RandInit(4242);
    uint32 Seen=0;
    for(int32 I=0;I<16;++I)Seen|=Marks->MarkRandom();
    const int32 C=FMath::Rand(),D=FMath::Rand();
    TestTrue(TEXT("the marks drew numbers"),Seen!=0);
    TestEqual(TEXT("the shared stream's next draw is unchanged"),C,A);
    TestEqual(TEXT("and the one after"),D,B);
    // Every draw in EIGroundMarks.cpp goes through MarkRandom.
    FString Source;
    const FString Path=FPaths::Combine(FPaths::GameSourceDir(),TEXT("CursedLandsUE/Private/EIGroundMarks.cpp"));
    if(FFileHelper::LoadFileToString(Source,*Path)){
        for(const TCHAR* Shared:{TEXT("FMath::Rand"),TEXT("FMath::FRand"),TEXT("FMath::RandRange"),TEXT("FMath::RandBool"),TEXT("FMath::VRand")})
            TestFalse(FString::Printf(TEXT("no %s in the marks"),Shared),Source.Contains(Shared));
    }
    else AddInfo(TEXT("no source tree here: the source check is skipped"));
    Marks->MarkAsGarbage();
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnit.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGroundMarksWalkerSweepTest,"CursedLands.Development.GroundMarks.WalkerSweep",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGroundMarksWalkerSweepTest::RunTest(const FString& Parameters)
{
    // Port audit AUD-8785dda: a removed unit's snow walker entries are dropped with its step state; a live one's stay.
    AEIGroundMarks* Marks=NewObject<AEIGroundMarks>(GetTransientPackage());
    AEIUnit* Gone=NewObject<AEIUnit>(GetTransientPackage());
    AEIUnit* Live=NewObject<AEIUnit>(GetTransientPackage());
    if(!TestTrue(TEXT("marks and units"),Marks&&Gone&&Live))return false;
    for(AEIUnit* U:{Gone,Live}){
        AEIGroundMarks::FStep& S=Marks->StepStates.FindOrAdd(U);
        S.FootParts={TEXT("lfoot"),TEXT("rfoot")};S.FootGrounded={true,true};S.UnitId=U->GetUniqueID();
        for(int32 I=0;I<2;++I)Marks->Walkers.Add(int32(HashCombine(U->GetUniqueID(),uint32(I+1))));
    }
    TestEqual(TEXT("four walker entries"),Marks->Walkers.Num(),4);
    Gone->MarkAsGarbage();
    Marks->SweepStepStates();
    TestEqual(TEXT("the gone unit's state is dropped"),Marks->StepStates.Num(),1);
    TestEqual(TEXT("its two walker entries go with it, the live unit's stay"),Marks->Walkers.Num(),2);
    // A dead unit's contacts clear on the scan (source: the dead skip calls ClearDeformContacts).
    Marks->ClearDeformContacts(Live,Marks->StepStates.FindChecked(Live));
    TestEqual(TEXT("a cleared unit leaves no walker entry"),Marks->Walkers.Num(),0);
    Marks->StepStates.Reset();
    Live->MarkAsGarbage();Marks->MarkAsGarbage();
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopReplica.h"
#include "EICoopViewWire.h"
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "Engine/GameInstance.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGroundMarksSharedPresentationTest,"CursedLands.Coop.Architecture.GroundPresentation",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIGroundMarksSharedPresentationTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI=nullptr;
    if(GEngine)for(const auto& C:GEngine->GetWorldContexts())if(auto* W=C.World();W && W->GetGameInstance()){GI=W->GetGameInstance();break;}
    if(!TestNotNull(TEXT("native instance"),GI))return false;
    auto* Data=GI->GetSubsystem<UEIGameDataSubsystem>();
    if(!TestTrue(TEXT("original game data"),Data && Data->IsOpen()))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated presentation world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);World->SetGameInstance(GI);
    ON_SCOPE_EXIT{World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    auto* Native=World->SpawnActor<AEIUnit>();auto* Mirror=World->SpawnActor<AEIUnit>();
    auto* Replica=World->SpawnActor<AEICoopReplica>();auto* Marks=World->SpawnActor<AEIGroundMarks>();
    if(!TestTrue(TEXT("real actors"),Native && Mirror && Replica && Marks))return false;
    Native->Stats=Data->UnitStats(TEXT("Human Hero"));Native->HP=Native->Stats.MaxHP;Native->Prototype=TEXT("Human Hero");
    Native->Stats.LegSegment=2;Native->Stats.FootprintType=1;Native->Stats.bFirstStepRight=true;Native->Stance=1;
    Native->SetActorLocation(FVector(100,200,300));Mirror->SetActorHiddenInGame(true);Mirror->bScriptHidden=true;
    FEICoopSpawn Spawn;Spawn.View=EICoopViewWire::Capture(*Native,99,1);
    Spawn.View.Look.Template=Native->Stats.Figure;Spawn.Motion=EICoopViewWire::CaptureMotion(*Native,99,1);
    if(!TestTrue(TEXT("replica receives real metadata and figure"),Replica->Initialize(Spawn)))return false;
    EIUnitView::Presentation Local,Remote;
    TestTrue(TEXT("native presentation adapter"),EIUnitView::ReadPresentation(Native,Local));
    TestTrue(TEXT("replica presentation adapter"),EIUnitView::ReadPresentation(Replica,Remote));
    TestTrue(TEXT("stance and foot policy are shared"),Local.Stance==Remote.Stance && Local.Ground.legSegment==Remote.Ground.legSegment && Local.Ground.footprintType==Remote.Ground.footprintType && Local.Ground.firstStepRight==Remote.Ground.firstStepRight);
    Replica->SetActorLocation(FVector(700,800,900));EIUnitView::ReadPresentation(Replica,Remote);
    TestEqual(TEXT("ground renderer uses shown feet, not received location or capsule offset"),Remote.Feet,FVector(700,800,900));
    Marks->Setup(nullptr,true);
    TestTrue(TEXT("guest loads the same print rows"),!Marks->FootRows.empty());
    Marks->Tick(.016f);
    TestTrue(TEXT("guest tick scans actual native and replica entities"),Marks->StepStates.Contains(Native) && Marks->StepStates.Contains(Replica));
    TestFalse(TEXT("a hidden unit never becomes a ground entity"),Marks->StepStates.Contains(Mirror));
    auto& State=Marks->StepStates.FindChecked(Replica);
    Marks->Step(Remote,0,State);Marks->Step(Local,0,Marks->StepStates.FindChecked(Native));
    TestEqual(TEXT("both adapters execute the same foot policy"),Marks->Steps,2);
    State.FootParts={TEXT("ll2")};State.FootGrounded={true};State.UnitId=Replica->GetUniqueID();
    Marks->Walkers.Add(int32(HashCombine(State.UnitId,1u)));
    Replica->Destroy();Marks->SweepStepStates();
    TestEqual(TEXT("replica destruction retires snow contacts too"),Marks->Walkers.Num(),0);
    return true;
}
#endif
