#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "EIFormats_rule_profiles.h"
#include "EIRulesProfiles.generated.h"
class UWorld;class UEISaveGame;struct FEIRulesProfileState;
UCLASS()
class CURSEDLANDSUE_API UEIRulesProfilesSubsystem:public UGameInstanceSubsystem {
 GENERATED_BODY()
public:
 virtual void Initialize(FSubsystemCollectionBase& Collection)override;
 virtual void Deinitialize()override;
 TSharedPtr<FEIRulesProfileState> State;
};
namespace EIRulesProfiles {
using Rules=ei::ruleprofiles::Rules;
void Bind(const UObject* Context,const FString& Campaign);
void SelectCampaign(const FString& Campaign);
bool Ready();bool IsDefaultProfile();bool Running();
FString NewId();
FString SelectedId();FString SelectedName();FString StorageSuffix(const FString& Campaign=FString());
const ei::ruleprofiles::Document& Document();
bool Create(const FString& Name,const Rules& Draft,FString& Error,bool bSandbox=false);
// Sandbox profiles (mod_store.gd): the profile in play, else the selected one, is a sandbox;
// SandboxRule its sandbox_invulnerable / sandbox_mana (0 outside a sandbox or in the original multiplayer game).
bool SandboxProfile();
int32 SandboxRule(const char* Key,const UObject* Context);
ei::ruleprofiles::Sandbox ActiveSandbox();
bool StoreSandbox(const ei::ruleprofiles::Sandbox& Sandbox,FString& Error);
// Session.sandbox_action: "heal" the living party, "gold" +1000; "" done, else the reason.
FString SandboxAction(UWorld* World,const FString& Action);
bool Select(const FString& Id,FString& Error);
bool Rename(const FString& Id,const FString& Name,FString& Error);
bool Delete(const FString& Id,FString& Error); // retains saves, never deletes a namespace
bool StoreRules(const Rules& Draft,FString& Error);
// Only difficulty belongs to a campaign, as in the original (saved with it); every other rule is the player's
// global setting, read from the options by every game, single-player and co-op alike (owner decision, board Q-4).
bool PerGame(const char* Name);
inline bool PerGame(const std::string& Name){return PerGame(Name.c_str());}
// A rules draft from a panel: its global rules go to the options, its difficulty to the running campaign.
bool ApplyRules(const Rules& Draft,UWorld* World);
bool BeginRun(const Rules& Draft,FString& Error);
void EndRun();
bool Override(const char* Name,int32& Value);
void Overlay(ei::options::Values& Values);
bool ChangeAllowed(const char* Name,UWorld* World);
bool ValidateRun(const Rules& Draft,UWorld* World);
bool ApplyRun(const Rules& Draft,UWorld* World);
Rules PreferenceRules();
FString Capture();
bool Restore(const UEISaveGame& Save,FString& Error); // preflight before mutating campaign/world
bool Compatible(const UEISaveGame& Save);
// Actual native load admission; snapshot-only Restore/Compatible remain usable independently.
bool RestoreReadableSave(const UEISaveGame& Save,FString& Error);
FString ErrorText();
}
