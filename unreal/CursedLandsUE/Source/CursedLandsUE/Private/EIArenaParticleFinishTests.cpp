#if WITH_DEV_AUTOMATION_TESTS
#include "EIParticles.h"
#include "EIMapActor.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaParticleFinishTest,"CursedLands.Arena.Particles.FinishExistingEmitters",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIArenaParticleFinishTest::RunTest(const FString& Parameters)
{
    if(!TestNotNull(TEXT("engine context registry"),GEngine))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(World)GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT{if(World){
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    }};
    if(!TestNotNull(TEXT("isolated world"),World))return false;
    TestTrue(TEXT("particle fixture owns its engine world context"),GEngine->GetWorldContextFromWorld(World)!=nullptr);
    TestNull(TEXT("particle fixture remains detached from shared GI"),World->GetGameInstance());
    auto Map=World->SpawnActor<AEIMapActor>(),ForeignMap=World->SpawnActor<AEIMapActor>();auto FX=World->SpawnActor<AEIParticles>();
    if(!TestTrue(TEXT("real map and particle actors"),Map&&ForeignMap&&FX))return false;
    const FEIArenaFxOwner Own(World,Map,7,0),Fresh(World,Map,8,0),Foreign(World,ForeignMap,7,1),Empty;
    FX->Ticks=100;FX->Effects.Reserve(8);
    auto Add=[&](const FEIArenaFxOwner& Birth,int32 Type,bool Persistent,int32 Until=0){
        AEIParticles::FEffect F;F.ArenaOwner=Birth;F.bPersistentScript=Persistent;F.StopTick=Until;F.Id=FX->Effects.Num()+1;
        ei::fx::create(F.Emitter,Type,1);F.Emitter.flags|=ei::fx::Emit|ei::fx::Keep;F.Emitter.parts.resize(3);
        return FX->Effects.Add(MoveTemp(F));
    };
    const int32 Fire=Add(Own,0x2003,true),Early=Add(Own,0x2003,true,104),Burst=Add(Own,0x2002,false);
    const int32 ScriptBurst=Add(Own,0x2002,true),Wisp=Add(Own,0x204d,false);
    const int32 Other=Add(Foreign,0x2003,true),Next=Add(Fresh,0x2003,true),Campaign=Add(Empty,0x2003,true);
    FX->FinishArenaOwner(Empty);
    TestTrue(TEXT("empty campaign owner cannot stop an emitter"),(FX->Effects[Campaign].Emitter.flags&ei::fx::Emit)!=0);
    FX->FinishArenaOwner(Own);
    for(int32 I:{Fire,Early,ScriptBurst}){
        TestFalse(TEXT("matching ordinary or persistent script emission stops"),(FX->Effects[I].Emitter.flags&ei::fx::Emit)!=0);
        TestEqual(TEXT("existing particles are retained, never hard-cleared"),int32(FX->Effects[I].Emitter.parts.size()),3);
    }
    TestEqual(TEXT("ordinary source schedules at most24ticks"),FX->Effects[Fire].StopTick,124);
    TestEqual(TEXT("earlier authored lifetime is never extended"),FX->Effects[Early].StopTick,104);
    TestEqual(TEXT("persistent script one-shot receives normal finish cap"),FX->Effects[ScriptBurst].StopTick,124);
    for(int32 I:{Burst,Wisp,Other,Next,Campaign}){
        TestTrue(TEXT("bounded burst, wisp, foreign, fresh or campaign emission survives"),(FX->Effects[I].Emitter.flags&ei::fx::Emit)!=0);
        TestEqual(TEXT("untouched expiry remains unchanged"),FX->Effects[I].StopTick,0);
        TestEqual(TEXT("untouched particles survive"),int32(FX->Effects[I].Emitter.parts.size()),3);
    }
    FX->Ticks=110;FX->FinishArenaOwner(Own);
    TestEqual(TEXT("repeating finish cannot extend the first cap"),FX->Effects[Fire].StopTick,124);
    TestEqual(TEXT("a one-shot's resolving first ticks remain emitting"),FX->Effects[Burst].Emitter.flags&(ei::fx::Emit|ei::fx::Keep),ei::fx::Emit|ei::fx::Keep);
    return true;
}
#endif
