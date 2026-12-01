#include "EIRulesProfiles.h"
#include "EINativePath.h"
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "EILmp.h"
#include "EIMods.h"
#include "EIOptions.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "EIGameplaySettings.h"
#include "EIPlayGameMode.h"
#include "EIMenuGameMode.h"
#include "EIBriefings.h"
#include "EICampaignSubsystem.h"
#include "EIMovieSubsystem.h"
#include "EIText.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"

struct FEIRulesProfileState {
 TUniquePtr<ei::ruleprofiles::Store> Store;
 std::string Campaign="cursed_lands";
 std::optional<ei::ruleprofiles::Snapshot> Run;
};
namespace {
TWeakObjectPtr<UEIRulesProfilesSubsystem> GIRulesProfilesActive;
FEIRulesProfileState* RulesProfilesState(){return GIRulesProfilesActive.IsValid()?GIRulesProfilesActive->State.Get():nullptr;}
std::string RulesProfilesUtf8(const FString& S){return TCHAR_TO_UTF8(*S);}
FString RulesProfilesFString(const std::string& S){return UTF8_TO_TCHAR(S.c_str());}
void RulesProfilesResetCampaign(){if(auto* C=UEICampaignSubsystem::Get(GIRulesProfilesActive.Get()))C->BeginNewCampaign(UTF8_TO_TCHAR(RulesProfilesState()->Campaign.c_str()));}
bool RulesProfilesInMenu(){auto* GI=GIRulesProfilesActive.IsValid()?GIRulesProfilesActive->GetGameInstance():nullptr;auto* W=GI?GI->GetWorld():nullptr;
 if(!W||W->GetNetMode()!=NM_Standalone||!W->GetAuthGameMode<AEIMenuGameMode>())return false;const auto* Movie=UEIMovieSubsystem::Get(W);return !Movie||!Movie->IsPlaying();}
bool RulesProfilesRefuse(FString& Error){Error=EIRulesProfiles::ErrorText();return false;}
// The draft's global rules into the player's options, when any differs (Q-4: no per-game copies).
bool RulesProfilesCommitGlobal(const EIRulesProfiles::Rules& Draft){
 const EIRulesProfiles::Rules Now=EIRulesProfiles::PreferenceRules();ei::options::Values Values=EIOptions::Values();bool bChanged=false;
 for(const auto& [K,V]:Draft)if(!EIRulesProfiles::PerGame(K)){const auto I=Now.find(K);if(I==Now.end()||I->second!=V){Values[K]=V;bChanged=true;}}
 return !bChanged||EIOptions::Commit(Values);
}
FString RulesProfilesCampaignDirectory(){auto* S=RulesProfilesState();return S&&S->Campaign=="lost_in_astral"?FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("SaveGames/lost_in_astral")):FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("SaveGames"));}
// Destination is a NEW validated ID child of this campaign's mods directory.
// Rollback never touches an existing namespace or source save/sidecar.
bool RulesProfilesSeedDefaultSaves(const std::string& Id,const EIRulesProfiles::Rules& Rules,const FString& Destination) {
 if(!ei::ruleprofiles::id(Id)||Id=="default"||!RulesProfilesState())return false;
 const FString Base=RulesProfilesCampaignDirectory();
 TArray<FString> Files;IFileManager::Get().FindFiles(Files,*FPaths::Combine(Base,TEXT("*.sav")),true,false);
 for(const FString& File:Files) {
  if(File.EndsWith(TEXT(".info.sav")))continue;
  const FString Slot=FPaths::GetBaseFilename(File);
  const FString SourceSlot=RulesProfilesState()->Campaign=="lost_in_astral"?FPaths::Combine(TEXT("lost_in_astral"),Slot):Slot;
  auto* Save=Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(SourceSlot,0));
  if(!Save||Save->Version!=UEISaveGame::CurrentVersion||Save->Map.IsEmpty()||RulesProfilesUtf8(Save->CampaignId)!=RulesProfilesState()->Campaign)continue;
  ei::ruleprofiles::Snapshot Snapshot;
  if(!ei::ruleprofiles::compatible(RulesProfilesUtf8(Save->RulesSnapshot),RulesProfilesState()->Campaign,"default",Snapshot))continue;
  if(Save->RulesSnapshot.IsEmpty()){Snapshot={RulesProfilesState()->Campaign,"default",Rules};Snapshot.rules["difficulty"]=FMath::Clamp(Save->Difficulty,0,1);}
  Snapshot.profile=Id;Save->RulesSnapshot=RulesProfilesFString(ei::ruleprofiles::encode(Snapshot));
  Save->ModConfig=EIMods::ConfigForNewProfile(RulesProfilesFString(Id));
  const FString TargetSlot=FPaths::Combine(RulesProfilesState()->Campaign=="lost_in_astral"?TEXT("lost_in_astral"):TEXT(""),TEXT("mods"),RulesProfilesFString(Id),Slot);
  if(!UGameplayStatics::SaveGameToSlot(Save,TargetSlot,0))return false;
  for(const TCHAR* Extension:{TEXT(".info.sav"),TEXT(".shot.png")}) {
   const FString Source=FPaths::Combine(Base,Slot+Extension),Target=FPaths::Combine(Destination,Slot+Extension);
   if(IFileManager::Get().FileExists(*Source)&&IFileManager::Get().Copy(*Target,*Source,false)!=COPY_OK)return false;
  }
 }
 return true;
}
}
void UEIRulesProfilesSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
 Super::Initialize(Collection);State=MakeShared<FEIRulesProfileState>();
 FString File=FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("EIRuleProfiles.cfg"));
 FParse::Value(FCommandLine::Get(),TEXT("EIRulesProfilesFile="),File);
 State->Store=MakeUnique<ei::ruleprofiles::Store>(std::filesystem::u8path(RulesProfilesUtf8(EINativePath(File))));
 if(!GIRulesProfilesActive.IsValid())GIRulesProfilesActive=this;
}
void UEIRulesProfilesSubsystem::Deinitialize(){if(GIRulesProfilesActive.Get()==this)GIRulesProfilesActive.Reset();State.Reset();Super::Deinitialize();}
namespace EIRulesProfiles {
void Bind(const UObject* Context,const FString& Campaign) {
 UWorld* W=Context?Context->GetWorld():nullptr;
 if(auto* GI=W?W->GetGameInstance():nullptr)if(auto* S=GI->GetSubsystem<UEIRulesProfilesSubsystem>())GIRulesProfilesActive=S;
 SelectCampaign(Campaign);
}
void SelectCampaign(const FString& Campaign){if(auto* ProfileState=RulesProfilesState();ProfileState&&ei::ruleprofiles::campaign(RulesProfilesUtf8(Campaign))){const auto Id=RulesProfilesUtf8(Campaign);if(ProfileState->Campaign!=Id){ProfileState->Campaign=Id;ProfileState->Run.reset();}}}
bool Ready(){return !RulesProfilesState()||RulesProfilesState()->Store->ready();}
const ei::ruleprofiles::Document& Document(){static const ei::ruleprofiles::Document Empty;return RulesProfilesState()?RulesProfilesState()->Store->data():Empty;}
FString NewId(){return TEXT("p")+FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(24).ToLower();}
FString SelectedId(){return RulesProfilesState()?RulesProfilesFString(ei::ruleprofiles::selected(Document(),RulesProfilesState()->Campaign)):TEXT("default");}
bool IsDefaultProfile(){return Ready()&&SelectedId()==TEXT("default");}
FString SelectedName(){if(!Ready())return EIText::T(TEXT("Unavailable profile"));auto i=Document().profiles.find(RulesProfilesUtf8(SelectedId()));return i==Document().profiles.end()?EIText::T(TEXT("Current defaults")):RulesProfilesFString(i->second.name);}
FString StorageSuffix(const FString& Campaign){if(!Ready())return TEXT("invalid-profile");
 const auto C=Campaign.IsEmpty()?(RulesProfilesState()?RulesProfilesState()->Campaign:std::string("cursed_lands")):RulesProfilesUtf8(Campaign);
 return RulesProfilesFString(ei::ruleprofiles::subdirectory(ei::ruleprofiles::selected(Document(),C)));}
bool Running(){return RulesProfilesState()&&RulesProfilesState()->Run.has_value();}
FString ErrorText(){return EIText::T(TEXT("The rules profile could not be applied. Check its name, supported rules and storage file."));}
Rules PreferenceRules(){Rules R=ei::ruleprofiles::defaults();for(auto& [K,V]:R)V=EIOptions::Preference(K.c_str());
 const auto* G=GetDefault<UEIGameplaySettings>();
 for(const auto& P:std::array<std::pair<const char*,int32>,4>{{{"armor_formula",G->ArmorFormula},{"sp_full_xp",G->SpFullXp},{"revive",G->Revive},{"merc_travel",G->MercTravel}}})if(!EIOptions::IsSet(P.first))R[P.first]=P.second;
 // Preserve the existing runtime getters' clamp of developer-setting fallbacks.
 for(auto& [K,V]:R)V=ei::options::clampValue(*ei::options::find(K),V);
 return R;
}
bool Create(const FString& Name,const Rules& Draft,FString& Error,bool bSandbox) {
 Error.Reset();
 if(!RulesProfilesState()||Running()||!RulesProfilesInMenu()||!Ready()||Document().profiles.size()>=ei::ruleprofiles::MaxProfiles||!ei::ruleprofiles::title(RulesProfilesUtf8(Name.TrimStartAndEnd()))||!ei::ruleprofiles::rulesValid(Draft))return RulesProfilesRefuse(Error);
 const std::string Id=RulesProfilesUtf8(NewId());
 if(Document().profiles.count(Id))return RulesProfilesRefuse(Error);
 ei::ruleprofiles::OwnedNamespace Destination(std::filesystem::u8path(RulesProfilesUtf8(EINativePath(FPaths::Combine(RulesProfilesCampaignDirectory(),TEXT("mods"))))),Id);
 if(!Destination.ready()||!RulesProfilesSeedDefaultSaves(Id,Draft,RulesProfilesFString(ei::ruleprofiles::pathUtf8(Destination.path()))))return RulesProfilesRefuse(Error);
 // AUD-07558f2: the mod packages are written before the profile is published; on a failed write the folder goes
 // (OwnedNamespace) and the selection, saves and campaign stay as they were.
 if(!EIMods::RecordNewProfile(RulesProfilesFString(Id),Error))return false;
 if(!RulesProfilesState()->Store->create(Id,RulesProfilesUtf8(Name.TrimStartAndEnd()),Draft,RulesProfilesState()->Campaign,ei::ruleprofiles::Sandbox{bSandbox,0,0}))return RulesProfilesRefuse(Error);
 Destination.keep();RulesProfilesResetCampaign();return true;
}
bool Select(const FString& Id,FString& Error){Error.Reset();if(!RulesProfilesState()||Running()||!RulesProfilesInMenu())return RulesProfilesRefuse(Error);const auto Before=SelectedId();
 if(!RulesProfilesState()->Store->select(RulesProfilesState()->Campaign,RulesProfilesUtf8(Id)))return RulesProfilesRefuse(Error);if(Before!=Id)RulesProfilesResetCampaign();return true;}
bool Rename(const FString& Id,const FString& Name,FString& Error){Error.Reset();return RulesProfilesState()&&!Running()&&RulesProfilesInMenu()&&RulesProfilesState()->Store->rename(RulesProfilesUtf8(Id),RulesProfilesUtf8(Name.TrimStartAndEnd()))?true:RulesProfilesRefuse(Error);}
bool Delete(const FString& Id,FString& Error){Error.Reset();if(!RulesProfilesState()||Running()||!RulesProfilesInMenu())return RulesProfilesRefuse(Error);const auto Before=SelectedId();
 if(!RulesProfilesState()->Store->erase(RulesProfilesUtf8(Id)))return RulesProfilesRefuse(Error);if(Before!=SelectedId())RulesProfilesResetCampaign();return true;}
bool PerGame(const char* Name){return Name&&std::string(Name)=="difficulty";}
// A profile's rules are the player's settings now (Q-4): storing them writes the options.
bool StoreRules(const Rules& Draft,FString& Error){Error.Reset();return RulesProfilesState()&&!Running()&&RulesProfilesInMenu()&&ei::ruleprofiles::rulesValid(Draft)&&RulesProfilesCommitGlobal(Draft)?true:RulesProfilesRefuse(Error);}
bool BeginRun(const Rules& Draft,FString& Error){Error.Reset();if(!RulesProfilesState()||!Ready()||!ei::ruleprofiles::rulesValid(Draft)||!RulesProfilesCommitGlobal(Draft))return RulesProfilesRefuse(Error);RulesProfilesState()->Run=ei::ruleprofiles::Snapshot{RulesProfilesState()->Campaign,RulesProfilesUtf8(SelectedId()),Draft};
 // AUD-ee94da2: the new game takes the profile's sandbox toggles with it; its saves keep them.
 RulesProfilesState()->Run->sandbox=ei::ruleprofiles::runSandbox(nullptr,Document(),RulesProfilesState()->Campaign);return true;}
void EndRun(){if(RulesProfilesState())RulesProfilesState()->Run.reset();EIMods::EndRun();}
bool Override(const char* Name,int32& Value){const auto* ProfileState=RulesProfilesState();if(!ProfileState||!ProfileState->Run||!PerGame(Name))return false;const auto& RunRules=ProfileState->Run->rules;auto i=RunRules.find(Name);if(i==RunRules.end())return false;Value=i->second;return true;}
void Overlay(ei::options::Values& Values){if(Running())for(const auto& [K,V]:RulesProfilesState()->Run->rules)if(PerGame(K))Values[K]=V;}
bool ChangeAllowed(const char* Name,UWorld* World) {
 // A global rule changes any time; the campaign's difficulty in a standalone game outside a movie or travel.
 if(!Running()||!PerGame(Name))return true;
 if(!World||World->GetNetMode()!=NM_Standalone)return false;
 if(auto* Movie=UEIMovieSubsystem::Get(World);Movie&&Movie->IsPlaying())return false;
 const auto* Mode=World->GetAuthGameMode<AEIPlayGameMode>();if(!Mode||Mode->HasPendingTravel()||Mode->IsGameOver())return false;
 return true;
}
bool ValidateRun(const Rules& Draft,UWorld* World){if(!Running()||!ei::ruleprofiles::rulesValid(Draft))return false;
 for(const auto& [K,V]:Draft)if(V!=RulesProfilesState()->Run->rules.at(K)&&!ChangeAllowed(K.c_str(),World))return false;
 return true;
}
bool ApplyRun(const Rules& Draft,UWorld* World){if(!ValidateRun(Draft,World))return false;
 for(const auto& [K,V]:Draft)if(PerGame(K))RulesProfilesState()->Run->rules[K]=V;
 return true;
}
bool ApplyRules(const Rules& Draft,UWorld* World){
 if(!ei::ruleprofiles::rulesValid(Draft))return false;
 if(Running()&&!ValidateRun(Draft,World))return false;
 if(!RulesProfilesCommitGlobal(Draft))return false;
 return !Running()||ApplyRun(Draft,World);
}
ei::ruleprofiles::Sandbox ActiveSandbox(){
 const auto* S=RulesProfilesState();if(!S||!Ready())return {};
 return ei::ruleprofiles::runSandbox(S->Run?&*S->Run:nullptr,Document(),S->Campaign);
}
bool SandboxProfile(){return ActiveSandbox().on;}
int32 SandboxRule(const char* Key,const UObject* Context){
 const auto B=ActiveSandbox();if(!B.on||EILmp::Active(Context))return 0;
 return std::string(Key)=="sandbox_invulnerable"?B.invulnerable:std::string(Key)=="sandbox_mana"?B.mana:0;
}
bool StoreSandbox(const ei::ruleprofiles::Sandbox& Sandbox,FString& Error){Error.Reset();
 auto* S=RulesProfilesState();if(!S||!Ready())return RulesProfilesRefuse(Error);
 const std::string Id=S->Run?S->Run->profile:ei::ruleprofiles::selected(Document(),S->Campaign);
 if(!SandboxProfile()){Error=EIText::T(TEXT("Available only in a sandbox profile."));return false;}
 if(!S->Store->applySandbox(Id,Sandbox))return RulesProfilesRefuse(Error);
 // The game in play follows the edit too; a save made before it keeps its own toggles (AUD-ee94da2).
 if(S->Run&&ei::ruleprofiles::sandboxValid(Sandbox))S->Run->sandbox=Sandbox;
 return true;
}
FString SandboxAction(UWorld* World,const FString& Action){
 if(!World||World->GetNetMode()==NM_Client||!SandboxProfile())return EIText::T(TEXT("Sandbox actions require a sandbox host."));
 auto* Mode=World->GetAuthGameMode<AEIPlayGameMode>();const auto* Movie=UEIMovieSubsystem::Get(World);
 if(!Mode||(Movie&&Movie->IsPlaying())||EILmp::Active(World))return EIText::T(TEXT("Sandbox actions are unavailable here."));
 if(Action==TEXT("heal")){for(AEIUnit* U:Mode->Units)if(U&&U->bPlayerUnit&&U->IsAlive()){U->Heal(U->Stats.MaxHP);U->Mana=U->Stats.MaxMana;}}
 else if(Action==TEXT("gold")){if(auto* GS=World->GetGameState<AEIPlayGameState>())GS->Money=int32(FMath::Min<int64>(int64(GS->Money)+1000,99999999));}
 else return EIText::T(TEXT("Unknown sandbox action."));
 return FString();
}
// A save keeps the campaign, profile and difficulty; its other rules are the settings in force (informational).
FString Capture(){if(!Running())return FString();ei::ruleprofiles::Snapshot S=*RulesProfilesState()->Run;
 for(const auto& [K,V]:PreferenceRules())if(!PerGame(K))S.rules[K]=V;
 return RulesProfilesFString(ei::ruleprofiles::encode(S));}
bool Compatible(const UEISaveGame& Save){if(!RulesProfilesState()||!Ready()||RulesProfilesUtf8(Save.CampaignId)!=RulesProfilesState()->Campaign)return false;ei::ruleprofiles::Snapshot S;if(!ei::ruleprofiles::compatible(RulesProfilesUtf8(Save.RulesSnapshot),RulesProfilesState()->Campaign,RulesProfilesUtf8(SelectedId()),S))return false;
 const FString ModProblem=EIMods::SavedError(Save.ModConfig);if(!ModProblem.IsEmpty()){EIMods::KeepSaveError(ModProblem);return false;}return true;}
bool RestoreReadableSave(const UEISaveGame& Save,FString& Error){
 Error.Reset();
 if(Save.Version!=UEISaveGame::CurrentVersion||Save.Map.IsEmpty())return RulesProfilesRefuse(Error);
 return Restore(Save,Error);
}
bool Restore(const UEISaveGame& Save,FString& Error){Error.Reset();if(!Compatible(Save))return RulesProfilesRefuse(Error);ei::ruleprofiles::Snapshot S;
 if(Save.RulesSnapshot.IsEmpty()){S={RulesProfilesState()->Campaign,"default",PreferenceRules()};S.rules["difficulty"]=FMath::Clamp(Save.Difficulty,0,1);}
 else if(!ei::ruleprofiles::decode(RulesProfilesUtf8(Save.RulesSnapshot),S))return RulesProfilesRefuse(Error);
 if(!ei::ruleprofiles::valid(S))return RulesProfilesRefuse(Error);
 RulesProfilesState()->Run=std::move(S);EIMods::RestoreRun(Save.ModConfig);return true;
}
}
