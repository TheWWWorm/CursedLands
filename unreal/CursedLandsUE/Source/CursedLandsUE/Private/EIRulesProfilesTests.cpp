#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "EIRulesProfiles.h"
#include "EIGameSetup.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIOptions.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "Framework/Application/SlateApplication.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRulesProfileAcceptance,"CursedLands.Development.Campaign.RulesProfileAcceptance",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEIRulesProfileAcceptance::RunTest(const FString& Parameters) {
 UWorld* World=nullptr;
 if(GEngine)for(const auto& C:GEngine->GetWorldContexts())if(C.World()&&C.World()->GetGameInstance()){World=C.World();break;}
 if(!TestNotNull(TEXT("real initialized game world"),World))return false;
 auto* Data=UEIGameDataSubsystem::Get(World);
 if(!TestTrue(TEXT("actual data and profile subsystem"),Data&&Data->IsOpen()&&World->GetGameInstance()->GetSubsystem<UEIRulesProfilesSubsystem>()))return false;
 EIRulesProfiles::Bind(World,Data->CampaignId());
 if(!TestTrue(TEXT("isolated native test profile uses Current defaults"),EIRulesProfiles::Ready()&&EIRulesProfiles::IsDefaultProfile()))return false;
 TSharedPtr<SWidget> PriorFocus=FSlateApplication::IsInitialized()?FSlateApplication::Get().GetKeyboardFocusedWidget():nullptr;
 const auto PriorPreferences=EIOptions::Values();const FString PriorRun=EIRulesProfiles::Capture();
 const FString OptionsPath=EIOptions::Path();TArray<uint8> PriorBytes;const bool HadOptions=FFileHelper::LoadFileToArray(PriorBytes,*OptionsPath);
 const FString Unique=TEXT("RulesProfiles-")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
 const FString Directory=FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("Tests"),Unique);
 const FString Slot=FPaths::Combine(TEXT("Tests"),Unique,TEXT("native"));
 if(!TestFalse(TEXT("owned test destination was absent"),IFileManager::Get().DirectoryExists(*Directory)))return false;
 if(!TestTrue(TEXT("owned fixture directory created"),IFileManager::Get().MakeDirectory(*Directory,true)))return false;
 // Q-4: a run writes its global rules to the options, so the player's settings and file are put back.
 auto RestorePreferences=[&]{EIOptions::Commit(PriorPreferences);
  if(HadOptions)FFileHelper::SaveArrayToFile(PriorBytes,*OptionsPath);else IFileManager::Get().Delete(*OptionsPath,false,true,true);};
 ON_SCOPE_EXIT {
  RestorePreferences();
  if(PriorRun.IsEmpty())EIRulesProfiles::EndRun();else {auto* Old=NewObject<UEISaveGame>();Old->RulesSnapshot=PriorRun;Old->CampaignId=Data->CampaignId();FString Error;EIRulesProfiles::Restore(*Old,Error);}
  if(FSlateApplication::IsInitialized()){if(PriorFocus)FSlateApplication::Get().SetKeyboardFocus(PriorFocus);else FSlateApplication::Get().ClearKeyboardFocus();}
  UGameplayStatics::DeleteGameInSlot(Slot,0);
  const FString SaveDirectory=FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("SaveGames/Tests"),Unique);
  if(FPaths::GetCleanFilename(Directory)==Unique)IFileManager::Get().DeleteDirectory(*Directory,false,true);
  if(FPaths::GetCleanFilename(SaveDirectory)==Unique)IFileManager::Get().DeleteDirectory(*SaveDirectory,false,true);
 };
 TSet<FString> ProfileFixtureIds;for(int32 I=0;I<32;++I){const FString ProfileFixtureId=EIRulesProfiles::NewId();TestTrue(TEXT("actual native GUID recipe yields valid source-style ID"),ei::ruleprofiles::id(TCHAR_TO_UTF8(*ProfileFixtureId)));ProfileFixtureIds.Add(ProfileFixtureId);}
 TestEqual(TEXT("actual generated stable identifiers are distinct"),ProfileFixtureIds.Num(),32);
 const std::string A="p0123456789abcdef01234567",B="pfedcba9876543210fedcba98";
 const auto File=std::filesystem::u8path(TCHAR_TO_UTF8(*FPaths::Combine(Directory,TEXT("profiles üЖ.cfg"))));
 auto Rules=ei::ruleprofiles::defaults();Rules["free_run"]=1;Rules["armor_formula"]=1;
 ei::ruleprofiles::Store ProfileFixtureStore(File);
 if(!TestTrue(TEXT("real named profile persisted"),ProfileFixtureStore.create(A,"Мой профиль üЖ",Rules,"cursed_lands")))return false;
 TestTrue(TEXT("real rename retains ID"),ProfileFixtureStore.rename(A,"Söldner"));
 if(!TestTrue(TEXT("campaign B selection separate"),ProfileFixtureStore.create(B,"Other",ei::ruleprofiles::defaults(),"lost_in_astral")))return false;
 ei::ruleprofiles::Store Reload(File);
 TestTrue(TEXT("actual native file roundtrip"),Reload.ready()&&Reload.data().profiles.at(A).name=="Söldner"&&ei::ruleprofiles::selected(Reload.data(),"cursed_lands")==A);
 const auto Before=ei::ruleprofiles::encode(Reload.data());
 ei::ruleprofiles::Store Fail(File,[](const auto&,const auto&){return false;});
 TestFalse(TEXT("failed atomic replace refuses selection"),Fail.select("cursed_lands","default"));
 ei::ruleprofiles::Store Unchanged(File);TestTrue(TEXT("failed write preserves exact prior state"),ei::ruleprofiles::encode(Unchanged.data())==Before);
 TestTrue(TEXT("default slots unchanged, named slots isolated"),ei::ruleprofiles::subdirectory("default").empty()&&ei::ruleprofiles::subdirectory(A)!=ei::ruleprofiles::subdirectory(B));
 FString Error;
 if(!TestTrue(TEXT("validated complete run applies atomically"),EIRulesProfiles::BeginRun(Rules,Error)))return false;
 TestEqual(TEXT("actual EIOptions runtime free_run consumer"),EIOptions::Get("free_run"),1);
 // Q-4: the new game's rules are the player's settings; the run keeps only the campaign's difficulty.
 TestEqual(TEXT("a new game's rule is written to the player's settings"),EIOptions::Preference("free_run"),1);
 int32 Armor=0;TestFalse(TEXT("a global rule has no per-game override"),EIRulesProfiles::Override("armor_formula",Armor));
 int32 Level=-1;TestTrue(TEXT("the campaign's difficulty is held by the run"),EIRulesProfiles::Override("difficulty",Level)&&Level==Rules.at("difficulty"));
 int32 EffectiveArmor=1;FParse::Value(FCommandLine::Get(),TEXT("EIArmorFormula="),EffectiveArmor);
 TestEqual(TEXT("actual settings getter keeps explicit diagnostic precedence"),UEIGameplaySettings::ArmorFormulaNow(),FMath::Clamp(EffectiveArmor,0,1));
 auto* Save=NewObject<UEISaveGame>();Save->RulesSnapshot=EIRulesProfiles::Capture();Save->CampaignId=Data->CampaignId();
 if(!TestTrue(TEXT("actual native save file written"),UGameplayStatics::SaveGameToSlot(Save,Slot,0)))return false;
 EIRulesProfiles::EndRun();auto NewRules=ei::ruleprofiles::defaults();TestTrue(TEXT("another fresh game starts at shipped defaults"),EIRulesProfiles::BeginRun(NewRules,Error));
 auto* Saved=Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(Slot,0));
 if(!TestNotNull(TEXT("actual native disk save read"),Saved))return false;
 TestTrue(TEXT("load restores the saved campaign"),EIRulesProfiles::Restore(*Saved,Error));
 TestEqual(TEXT("a loaded save follows the current settings, not its own copy"),EIOptions::Get("free_run"),0);
 auto* Bad=NewObject<UEISaveGame>();Bad->CampaignId=Data->CampaignId();Bad->RulesSnapshot=TEXT("EIRULESNAPSHOT 999 packages unsupported");const auto Run=EIRulesProfiles::Capture();
 TestFalse(TEXT("unsupported snapshot preflight rejected"),EIRulesProfiles::Restore(*Bad,Error));
 TestEqual(TEXT("refusal preserves current run"),EIRulesProfiles::Capture(),Run);
 // Native archive admission is distinct from a map-independent rules snapshot.
 // This synthetic nonempty map tests the existing envelope predicate, not asset readability.
 auto* Envelope=NewObject<UEISaveGame>();Envelope->CampaignId=Data->CampaignId();Envelope->Map=TEXT("rules-profile-envelope-fixture");
 auto EnvelopeRules=Rules;EnvelopeRules["free_run"]=0;EnvelopeRules["difficulty"]=1;
 const auto EnvelopeText=ei::ruleprofiles::encode(ei::ruleprofiles::Snapshot{TCHAR_TO_UTF8(*Data->CampaignId()),TCHAR_TO_UTF8(*EIRulesProfiles::SelectedId()),EnvelopeRules});
 Envelope->RulesSnapshot=UTF8_TO_TCHAR(EnvelopeText.c_str());
 for(const int32 UnsupportedVersion:{0,UEISaveGame::CurrentVersion+1}){  // LDP-4ab7259: every version from 1 up is read
  Envelope->Version=UnsupportedVersion;
  TestFalse(TEXT("native old/future version cannot apply valid rules"),EIRulesProfiles::RestoreReadableSave(*Envelope,Error));
  TestEqual(TEXT("discarded old/future archive preserves active run"),EIRulesProfiles::Capture(),Run);
 }
 Envelope->Version=UEISaveGame::CurrentVersion;Envelope->Map.Reset();
 TestFalse(TEXT("native empty-map archive cannot apply valid rules"),EIRulesProfiles::RestoreReadableSave(*Envelope,Error));
 TestEqual(TEXT("discarded empty-map archive preserves active run"),EIRulesProfiles::Capture(),Run);
 Envelope->Map=TEXT("rules-profile-envelope-fixture");
 TestTrue(TEXT("readable native envelope still restores its campaign"),EIRulesProfiles::RestoreReadableSave(*Envelope,Error));
 int32 EnvelopeLevel=-1;TestTrue(TEXT("the envelope's difficulty is restored"),EIRulesProfiles::Override("difficulty",EnvelopeLevel)&&EnvelopeLevel==1);
 TestEqual(TEXT("the envelope's other rules stay the player's"),EIOptions::Get("free_run"),0);
 TestTrue(TEXT("restore fixture prior snapshot before adjacent checks"),EIRulesProfiles::Restore(*Saved,Error));
 auto* Legacy=NewObject<UEISaveGame>();Legacy->CampaignId=Data->CampaignId();TestTrue(TEXT("legacy Current defaults remains readable"),EIRulesProfiles::Compatible(*Legacy));
 RestorePreferences();
 TSharedRef<SEIGameSetup> Setup=SNew(SEIGameSetup);Setup->Open();
 TestTrue(TEXT("ordinary setup starts from the player's settings"),Setup->Draft==EIRulesProfiles::PreferenceRules());Setup->Press(1);
 TestEqual(TEXT("ordinary Easy control updates same draft"),Setup->Draft.at("difficulty"),1);
 bool ProfilesOpened=false;Setup->OnProfiles=[&]{ProfilesOpened=true;};
 Setup->OnKeyDown(FGeometry(),FKeyEvent(EKeys::Up,FModifierKeysState(),0,false,0,0));
 Setup->OnKeyDown(FGeometry(),FKeyEvent(EKeys::Enter,FModifierKeysState(),0,false,0,0));
 TestTrue(TEXT("keyboard and translated controller arrows can open profiles"),ProfilesOpened&&Setup->bProfilesOpen);
 Setup->Press(3);TestTrue(TEXT("modal profile editor protects setup below it"),Setup->IsUp());Setup->bProfilesOpen=false;
 bool Cancelled=false;Setup->OnCancel=[&]{Cancelled=true;};Setup->Press(2);
 TestTrue(TEXT("Back cancels without applying a run"),Cancelled&&EIRulesProfiles::Capture()==Run);
 TestTrue(TEXT("all player preferences unchanged"),EIOptions::Values()==PriorPreferences);
 TArray<uint8> AfterBytes;const bool HasOptions=FFileHelper::LoadFileToArray(AfterBytes,*OptionsPath);
 TestTrue(TEXT("player settings file byte-identical"),HasOptions==HadOptions&&AfterBytes==PriorBytes);
 return true;
}
// LDP-51690aa: each interface sheet is made once while the archives and mounted mods are unchanged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIInterfaceSheetsKeptTest,"CursedLands.Menu.InterfaceSheetsAreKept",
 EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FEIInterfaceSheetsKeptTest::RunTest(const FString& Parameters) {
 UGameInstance* GI=nullptr;
 if(GEngine)for(const auto& Context:GEngine->GetWorldContexts())
  if(UWorld* W=Context.World();W&&W->GetGameInstance()&&UEIGameDataSubsystem::Get(W)&&UEIGameDataSubsystem::Get(W)->IsOpen()){GI=W->GetGameInstance();break;}
 if(!TestNotNull(TEXT("a game instance with open data"),GI))return false;
 const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
 UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
 if(!TestNotNull(TEXT("isolated world"),World))return false;
 GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
 World->SetGameInstance(GI);
 ON_SCOPE_EXIT{World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
 const int32 Sharper=EIOptions::Get("sharper_art");
 EIOptions::Set("sharper_art",0);  // upscaled art is made per call by design
 ON_SCOPE_EXIT{EIOptions::Set("sharper_art",Sharper);};
 UTexture2D* First=EIInterfaceTexture(World,"saveload");
 if(!TestNotNull(TEXT("the saveload sheet"),First))return false;
 UTexture2D* Again=EIInterfaceTexture(World,"saveload");
 TestTrue(TEXT("a second ask returns the same sheet (before: a new texture)"),First==Again);
 TestTrue(TEXT("it is kept rooted"),First->IsRooted());
 UTexture2D* Other=EIInterfaceTexture(World,"campinfo");
 if(!TestNotNull(TEXT("the campinfo sheet"),Other))return false;
 TestTrue(TEXT("another sheet is its own texture"),Other!=First);
 TestTrue(TEXT("and kept too"),EIInterfaceTexture(World,"campinfo")==Other);
 return !HasAnyErrors();
}

#endif
