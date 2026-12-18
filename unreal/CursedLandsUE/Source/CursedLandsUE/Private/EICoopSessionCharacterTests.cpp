#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionCharacter.h"
#include "EISavedEffects.h"
#include "EIFormats_coopcharacter.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EICharacterView.h"
#include "EIFormats.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopCharacterFactoryTest,"CursedLands.Coop.Session.CharacterFactory",
    (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|
     EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEICoopCharacterFactoryTest::RunTest(const FString& Parameters) {
    UGameInstance* GI=nullptr;
    if(GEngine)for(const auto& C:GEngine->GetWorldContexts())if(C.World()&&C.World()->GetGameInstance()) {
        GI=C.World()->GetGameInstance();break;
    }
    if(!TestNotNull(TEXT("actual native game instance"),GI))return false;
    auto* Data=GI->GetSubsystem<UEIGameDataSubsystem>();
    if(!TestTrue(TEXT("original campaign database open"),Data&&Data->IsOpen()&&Data->Game().db&&Data->CampaignId()==TEXT("cursed_lands")))return false;
    const FString PriorRoot=Data->CampaignRoot(),PriorCampaign=Data->CampaignId();
    const auto* PriorDb=Data->Game().db.get();
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(true);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated actor world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);World->SetGameInstance(GI);
    ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);
        if(GEngine->GetWorldContextFromWorld(World))GEngine->DestroyWorldContext(World); };
    FActorSpawnParameters P;P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Mode=World->SpawnActor<AEIPlayGameMode>(FVector::ZeroVector,FRotator::ZeroRotator,P);
    if(!TestNotNull(TEXT("proper spawned mode actor"),Mode))return false;
    const FString Prototype=TEXT("Human Mercenary Shaivar"),Name=TEXT("Guest üЖ");
    FEISavedUnit R;FString Error;
    if(!TestTrue(TEXT("actual installed NPC character constructor"),EICoopSessionCharacter::BuildNew(*Data,Prototype,Name,R,Error)))return false;
    TestEqual(TEXT("literal player name"),R.DisplayName,Name);
    TestEqual(TEXT("literal name provenance"),int32(R.NameSourceKind),int32(ei::unitview::NameKind::Literal));
    // GH-310 (owner, 2026-12-03): a new class hero starts balanced. Before: the story NPC's 777 experience, skills
    // {4,0,0,23,0,20}, four spells and three potions.
    const ei::DbRow* HeroRow=Data->Game().db->find("npcs","Human Hero");
    const float HeroExperience=HeroRow?ei::coopcharacter::number(*HeroRow,"experience",0):-1.0f;
    AddInfo(FString::Printf(TEXT("the campaign hero's starting experience: %.0f"),HeroExperience));
    TestTrue(TEXT("the campaign hero's starting experience"),HeroExperience>=0.0f&&R.TotalExperience==HeroExperience);
    TestTrue(TEXT("the unspent rest"),R.Experience>=0.0f&&R.Experience<=HeroExperience);
    TestTrue(TEXT("a Gipat mage: the fire arrow and a stone dagger (CL-591)"),R.Spells==TArray<FString>{TEXT("arrow")}&&R.Weapons==TArray<FString>{TEXT("stone dagger.rock")});
    TestTrue(TEXT("thin Gipat leather"),R.Armors==TArray<FString>{TEXT("gipat low plate.thin"),TEXT("gipat low leggins.thin")});
    TestTrue(TEXT("only the skills of its specialization"),R.Skills.Num()==6&&R.Skills[1]==0&&R.Skills[2]==0&&R.Skills[4]==0);
    TestTrue(TEXT("an empty belt"),R.QuickItems.IsEmpty());
    // Every class: the same experience as the campaign hero, no later-game gear, a real figure and stats.
    for(const char* Class:ei::coopcharacter::classes())
    {
        FEISavedUnit C;FString ClassError;
        if(!TestTrue(FString::Printf(TEXT("%hs builds (%s)"),Class,*ClassError),EICoopSessionCharacter::BuildNew(*Data,UTF8_TO_TCHAR(Class),Name,C,ClassError)))continue;
        FString Gear=FString::Join(C.Armors,TEXT(", "))+TEXT(" | ")+FString::Join(C.Weapons,TEXT(", "))+TEXT(" | ")+FString::Join(C.Spells,TEXT(", "));
        AddInfo(FString::Printf(TEXT("%hs: skills %d %d %d %d %d %d, unspent %.0f; %s"),Class,C.Skills[0],C.Skills[1],C.Skills[2],C.Skills[3],C.Skills[4],C.Skills[5],C.Experience,*Gear));
        TestEqual(FString::Printf(TEXT("%hs: the campaign hero's experience (before: its NPC's)"),Class),C.TotalExperience,HeroExperience);
        TestFalse(FString::Printf(TEXT("%hs: no mithril or adamantine (before: Fairakh, Sahilia, Harad)"),Class),Gear.Contains(TEXT("mithril"))||Gear.Contains(TEXT("adamant")));
        // CL-591 (Q-124): every class holds a weapon (before: Naya, the Gipat Thief, held none).
        TestTrue(FString::Printf(TEXT("%hs: armour and a weapon"),Class),!C.Armors.IsEmpty()&&C.Weapons.Num()==1);
        if(FCStringAnsi::Strcmp(Class,"Human Mercenary Thief")==0)
            TestTrue(TEXT("Naya: the fire arrow and a stone short bow"),C.Spells==TArray<FString>{TEXT("arrow")}&&C.Weapons==TArray<FString>{TEXT("stone short bow.rock")});
        TArray<FString> Items=C.Armors;Items.Append(C.Weapons);for(const FString& Item:Items){const std::string Id=TCHAR_TO_UTF8(*Item);const std::string Title=ei::play::itemTitle(Data->Game(),Id);TestTrue(FString::Printf(TEXT("%hs: %s is an item of the data"),Class,*Item),!Title.empty()&&Title!=Id);}
    }
    {
        // AUD-743698a: a fresh campaign hero (CoopProgress.fresh_state) has the new game's prototype kit, not the NPC's.
        FEISavedUnit Hero;FString HeroError;
        if(!TestTrue(TEXT("fresh campaign hero builds"),EICoopSessionCharacter::BuildNew(*Data,TEXT("Human Hero"),Name,Hero,HeroError,true,false,true)))return false;
        TArray<FString> Kit;for(const std::string& S:ei::play::heroSpells(*Data->Game().db,"Human Hero"))Kit.Add(UTF8_TO_TCHAR(S.c_str()));
        TestTrue(TEXT("the prototype's spells (before: the NPC row's four)"),!Kit.IsEmpty()&&Hero.Spells==Kit);
        TestTrue(TEXT("an empty belt (before: three potions)"),Hero.QuickItems.IsEmpty());
        FEISavedUnit Npc;
        TestTrue(TEXT("without the kit flag the NPC kit stays (roles, classes)"),EICoopSessionCharacter::BuildNew(*Data,TEXT("Human Hero"),Name,Npc,HeroError,true)&&Npc.Spells!=Kit);
    }
    FEIUnitSpawn Spawn;Spawn.Prototype=Prototype;Spawn.Name=R.MobName;Spawn.Template=R.LookTemplate;
    Spawn.Complexion=R.LookComplexion;Spawn.Location=FVector(500,500,500);
    Spawn.bHasArmors=Spawn.bHasWeapons=true;Spawn.Armors=R.Armors;Spawn.Weapons=R.Weapons;Spawn.QuickItems=R.QuickItems;
    bool Failed=false;AEIUnit* Unit=AEIPlayGameMode::SpawnUnitIn(World,Spawn,true,&Failed);
    if(!TestTrue(TEXT("real native figure and fresh body spawned"),Unit&&!Failed))return false;
    // Existing host-oriented InitTraining is a genuine negative control: these
    // prototype spells differ from the source guest NPC spells above.
    TestTrue(TEXT("unadapted source primitive differs from guest spell oracle"),Unit->Spells!=R.Spells);
    Mode->ApplyRecord(Unit,R);Unit->RefreshLoad();
    TestTrue(TEXT("actual deployed guest knows healing"),Unit->Spells==R.Spells);
    TestTrue(TEXT("training applied to actual native unit"),Unit->Skills==R.Skills&&Unit->TrainedPerks==R.TrainedPerks);
    // CL-743: a guest reads the captured character, while the host sees the native unit.
    {
        FEISavedUnit Captured;
        EICharacterView::CaptureRecord(*Unit,Captured);
        const auto HostView=EICharacterView::FromNative(Unit);
        const auto GuestView=EICharacterView::FromRecord(Unit,Captured,1,1);
        ei::play::Training Actual,HostStart,GuestStart;
        TestTrue(TEXT("reset preview matches the deployed preset on both seats"),
            Unit->StartingTraining(Actual)&&HostView.StartingTraining(Unit,HostStart)&&GuestView.StartingTraining(Unit,GuestStart)
            &&Actual.skills==HostStart.skills&&Actual.skills==GuestStart.skills
            &&Actual.perks==HostStart.perks&&Actual.perks==GuestStart.perks);
    }
    {
        // CL-971: a guest's camp worked the attributes out of the training again, without what a script changed on the
        // host's unit: other rows and another carrying limit, and a spell the host taught was refused.
        const FEIUnitStats Trained=Unit->Stats;const auto NoSkills=Unit->ScriptSchoolSkills;
        Unit->Stats.Str+=7;Unit->Stats.Dex-=5;Unit->Stats.Intel+=11;Unit->Stats.Actions+=3;Unit->Stats.MaxLoad*=2;
        Unit->Stats.ToHit+=9;Unit->Stats.Parry-=2;Unit->Stats.DamageMax+=4;Unit->ScriptSchoolSkills={5,0,12};
        FEISavedUnit Document;
        EICharacterView::CaptureRecord(*Unit,Document);
        const auto Host=EICharacterView::FromNative(Unit),Guest=EICharacterView::FromRecord(Unit,Document,1,1);
        const auto Read=[](const FEICharacterView& V){return TArray<float>{V.Stats.Str,V.Stats.Dex,V.Stats.Intel,V.Stats.Actions,V.Stats.Load,
            V.Stats.MaxLoad,V.Stats.MaxHP,V.Stats.MaxMana,V.Stats.ToHit,V.Stats.Parry,V.Stats.DamageMin,V.Stats.DamageMax,
            V.SchoolSkills[0],V.SchoolSkills[1],V.SchoolSkills[2]};};
        const auto A=Read(Host),B=Read(Guest);
        for(int32 I=0;I<A.Num();++I)TestEqual(FString::Printf(TEXT("camp number %d is the host's on a guest"),I),B[I],A[I]);
        TestEqual(TEXT("the scripted intelligence"),Guest.Stats.Intel,Trained.Intel+11);
        TestTrue(TEXT("knowledge and damage types"),Host.Stats.Knowledge==Guest.Stats.Knowledge&&Host.Stats.DamageTypes==Guest.Stats.DamageTypes);
        Unit->Stats=Trained;Unit->ScriptSchoolSkills=NoSkills;
    }
    {
        // CL-973: a load gave the host's hero its magic effects back and a guest's hero none.
        ei::spells::Buff Strong;
        Strong.ticks = 500;Strong.hpMul = 1.5f;
        const float Plain=Unit->Stats.MaxHP;
        Unit->Buffs["strength"]=Strong;Unit->RefreshBuffs();
        const float Raised=Unit->Stats.MaxHP;
        FEISavedUnit Saved,Back;
        EICoopSessionCharacter::Snapshot(*Unit,Saved);
        Unit->Buffs.clear();Unit->RefreshBuffs();
        EICoopSessionCharacter::RestoreBody(*Unit,Saved,Back);
        TestTrue(TEXT("the loaded guest hero keeps its effect"),Unit->Buffs.count("strength")==1&&Back.Effects.Num()==1);
        TestTrue(TEXT("with its maximum health"),Raised>Plain&&FMath::IsNearlyEqual(Unit->Stats.MaxHP,Raised,.01f));
        EISavedEffects::Drop(Saved);
        Unit->Buffs.clear();Unit->RefreshBuffs();
        EICoopSessionCharacter::RestoreBody(*Unit,Saved,Back);
        TestTrue(TEXT("a trip's record brings none"),Unit->Buffs.empty()&&FMath::IsNearlyEqual(Unit->Stats.MaxHP,Plain,.01f));
        // A script's share of the maximum belongs to its cast, which a load does not resume for a guest's hero.
        Saved.MaxHPBeforeScript=Saved.MaxHP;Saved.MaxHP+=20.f;
        FEISavedUnit Carried;EICoopSessionCharacter::Snapshot(*Unit,Carried);
        EISavedEffects::Carry(Saved,Carried);
        TestTrue(TEXT("a scripted maximum never becomes the hero's own (PAR-4dc5180)"),FMath::IsNearlyEqual(Carried.MaxHP,Plain,.01f)&&Carried.MaxHPBeforeScript<=0.f);
        // CL-975: a deployed record keeps the clerk's receipt, as a loaded one.
        const FString Receipt=TEXT("a|hero|str,dex,science|science"),Kept=Unit->CampChoice;
        FEISavedUnit Clerk;EICoopSessionCharacter::Snapshot(*Unit,Clerk);Clerk.CampChoice=Receipt;
        EIUnitView::ApplyCharacterRecord(*Unit,Clerk,false);
        const FString Deployed=Unit->CampChoice;
        Unit->CampChoice.Reset();Unit->RestoreState(Clerk);
        TestTrue(TEXT("the clerk's receipt is kept on both ways"),!Deployed.IsEmpty()&&Deployed==Unit->CampChoice);
        Unit->CampChoice=Kept;
        // CL-974: a departure's written respawn is the living hero's.
        Unit->Kill();
        FEISavedUnit Written;EICoopSessionCharacter::Snapshot(*Unit,Written);
        EICoopSessionCharacter::ProjectFullRespawn(*Unit,0.f,Written);
        Unit->Respawn();
        FEISavedUnit Lived;EICoopSessionCharacter::Snapshot(*Unit,Lived);
        TestTrue(TEXT("the same pools"),FMath::IsNearlyEqual(Written.HP,Lived.HP,.01f)&&Written.MaxHP==Lived.MaxHP&&Written.Mana==Lived.Mana&&Written.MaxMana==Lived.MaxMana);
        TestTrue(TEXT("the same parts"),Written.PartStates==Lived.PartStates&&Written.PartFractions==Lived.PartFractions&&!Written.bDead&&!Lived.bDead);
    }
    // CL-592: the preset is the hero's reset baseline. A point trained above it comes back by "Reset skills" with its
    // cost (before: the reset went to the NPC row's skills, raising them and charging experience).
    TestTrue(TEXT("the preset's skills are the record's starting skills"),R.StartingSkills==R.Skills&&Unit->StartingSkills==R.Skills);
    {
        std::array<int,ei::play::SkillCount> Preset{};
        TestTrue(TEXT("the host recomputes the same preset"),ei::coopcharacter::presetSkills(*Data->Game().db,TCHAR_TO_UTF8(*Prototype),Preset));
        bool bSame=R.Skills.Num()==ei::play::SkillCount;for(int32 I=0;bSame&&I<ei::play::SkillCount;++I)bSame=Preset[size_t(I)]==R.Skills[I];
        TestTrue(TEXT("presetSkills matches BuildNew's preset"),bSame);
        const TArray<int32> Before=Unit->Skills;const float ExpBefore=Unit->Experience;
        int32 Main=0;for(int32 I=1;I<Before.Num();++I)if(Before[I]>Before[Main])Main=I;
        ei::play::Training Was;for(int32 I=0;I<ei::play::SkillCount;++I)Was.skills[size_t(I)]=Before[I];
        const float Cost=float(ei::training::skillCost(Was,Main));
        Unit->Skills[Main]+=1;Unit->Experience-=Cost;
        TestTrue(TEXT("reset to the starting skills"),Unit->RefundTraining(false));
        TestTrue(TEXT("the reset returns the preset's skills"),Unit->Skills==Before);
        TestTrue(TEXT("the reset pays back the trained point"),FMath::IsNearlyEqual(Unit->Experience,ExpBefore,0.01f));
    }
    TestTrue(TEXT("native source attributes"),Unit->Stats.Str==18&&Unit->Stats.Dex==30&&Unit->Stats.Intel==24);
    TestTrue(TEXT("fresh full healthy body"),!Unit->Body.empty&&Unit->IsAlive()&&FMath::IsNearlyEqual(Unit->HP,Unit->Stats.MaxHP)&&FMath::IsNearlyEqual(Unit->Mana,Unit->Stats.MaxMana));
    TestTrue(TEXT("actual equipment retained"),Unit->Weapons==R.Weapons&&Unit->Armors==R.Armors);
    TestTrue(TEXT("durable owner never replaces source faction or script id"),Unit->Side==0&&Unit->ScriptId==0);
    Unit->SaveState(R);
    auto* Save=NewObject<UEISaveGame>();Save->Party.Add(R);
    TArray<uint8> Bytes;FMemoryWriter Writer(Bytes);Save->Serialize(Writer);
    auto* Restored=NewObject<UEISaveGame>();FMemoryReader Reader(Bytes);Restored->Serialize(Reader);
    if(!TestEqual(TEXT("actual save record roundtrip"),Restored->Party.Num(),1))return false;
    const auto& Saved=Restored->Party[0];
    TestTrue(TEXT("body name training spells and source identity durable"),Saved.Prototype==Prototype&&Saved.DisplayName==Name&&
        Saved.NameSourceValue==Name&&Saved.Skills==R.Skills&&Saved.Spells==R.Spells&&Saved.PartFractions==R.PartFractions&&Saved.PartStates==R.PartStates);
    TestTrue(TEXT("the reset baseline is saved (CL-592)"),Saved.StartingSkills==R.Skills);
    FEISavedUnit Sentinel;Sentinel.MobName=TEXT("sentinel");
    TestNull(TEXT("invalid durable owner refused"),EICoopSessionCharacter::DeployNew(*Mode,0,Prototype,Name,Sentinel,Error));
    TestEqual(TEXT("owner refusal explicit"),Error,FString(TEXT("character_owner_invalid")));
    TestNull(TEXT("positive int64 owner cannot bypass actual world authority"),EICoopSessionCharacter::DeployNew(*Mode,INT64_MAX,Prototype,Name,Sentinel,Error));
    TestEqual(TEXT("authority refusal explicit"),Error,FString(TEXT("character_authority_missing")));
    TestEqual(TEXT("no partial output on refusal"),Sentinel.MobName,FString(TEXT("sentinel")));
    TestTrue(TEXT("invalid class has no silent host fallback"),!EICoopSessionCharacter::BuildNew(*Data,TEXT("Human Mercenary Wizard"),Name,Sentinel,Error));
    TestEqual(TEXT("invalid class keeps prior output"),Sentinel.MobName,FString(TEXT("sentinel")));
    TestTrue(TEXT("original data context preserved"),Data->CampaignRoot()==PriorRoot&&Data->CampaignId()==PriorCampaign&&Data->Game().db.get()==PriorDb);
    {
        // CL-988: a guest hero whose scripted effect resumes keeps its wounds against the raised maximum; without the
        // cast the raise stays out (PAR-4dc5180).
        FEISavedUnit Plain,Raised,Back;
        EICoopSessionCharacter::Snapshot(*Unit,Plain);
        Raised=Plain;Raised.MaxHPBeforeScript=Plain.MaxHP;Raised.MaxHP=Plain.MaxHP*2.f;
        for(float& Part:Raised.PartFractions)Part=.95f;
        EICoopSessionCharacter::RestoreBody(*Unit,Raised,Back);
        TestTrue(TEXT("no cast: the hero's own maximum"),FMath::IsNearlyEqual(Unit->Stats.MaxHP,Plain.MaxHP,.1f));
        const float Share=Unit->HP/Unit->Stats.MaxHP;
        TestTrue(TEXT("a wounded hero"),Share>.1f&&Share<.95f);
        EICoopSessionCharacter::RestoreBody(*Unit,Raised,Back,true);
        TestEqual(TEXT("with its cast: the raised maximum"),Unit->Stats.MaxHP,Raised.MaxHP,.1f);
        TestEqual(TEXT("and the same wounds"),Unit->HP/Unit->Stats.MaxHP,Share,.01f);
    }
    {
        // CL-990: the deployed body made new weapon instances, so a saved free-aim shot lost its launch weapon's spell.
        const FGuid Launched=Unit->RememberHeldWeapon();
        FEISavedUnit Armed,Back;
        EICoopSessionCharacter::Snapshot(*Unit,Armed);
        Unit->WeaponInstances.Reset();Unit->WeaponCellInstances.Reset();Unit->EnsureWeaponCellInstances();
        TestTrue(TEXT("a fresh body has weapon instances of its own"),Launched.IsValid()&&!Unit->WeaponInstances.Contains(Launched));
        EICoopSessionCharacter::RestoreBody(*Unit,Armed,Back);
        TestTrue(TEXT("the loaded guest hero holds the weapon it shot with"),Unit->RememberHeldWeapon()==Launched&&Back.WeaponInstances==Armed.WeaponInstances);
    }
    Unit->Destroy();Mode->Destroy();return true;
}
#endif
