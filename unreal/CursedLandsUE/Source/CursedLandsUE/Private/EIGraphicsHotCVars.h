#pragma once

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

namespace EIGraphicsSettings { namespace detail {
// Two game-thread graphics handles only. Values and flags are never cached.
class FHotCVars
{
public:
 explicit FHotCVars(const TCHAR* Name0=TEXT("r.PathTracing"),const TCHAR* Name1=TEXT("ShowFlag.Decals"))
  :Manager(IConsoleManager::Get()),Names{Name0,Name1}
 {
  Unregistered=Manager.OnConsoleObjectUnregistered().AddRaw(this,&FHotCVars::Removed);
#if WITH_RELOAD
  ReloadComplete=FCoreUObjectDelegates::ReloadCompleteDelegate.AddRaw(this,&FHotCVars::Reloaded);
#endif
 }
 ~FHotCVars()
 {
  Manager.OnConsoleObjectUnregistered().Remove(Unregistered);
#if WITH_RELOAD
  FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(ReloadComplete);
#endif
 }
 FHotCVars(const FHotCVars&)=delete;
 FHotCVars& operator=(const FHotCVars&)=delete;
 IConsoleVariable* Get(int32 Index)
 {
  // Reload can replace even a registered object without the unregister event.
  // Never retain/dereference an old handle during reload; completion clears both.
  if(IsReloadActive()){Values[Index]=nullptr;return Usable(Lookup(Index));}
  if(auto* V=Usable(Values[Index]))return V;
  Values[Index]=nullptr;
  // A missing/ini placeholder is deliberately not cached: late registration retries.
  Values[Index]=Usable(Lookup(Index));return Values[Index];
 }
#if WITH_DEV_AUTOMATION_TESTS
 uint32 LookupCount(int32 Index)const{return Lookups[Index];}
 void InvalidateReloadForTest(){Reloaded(EReloadCompleteReason::None);}
#endif
private:
 static IConsoleVariable* Usable(IConsoleVariable* V)
 {return V && !V->TestFlags(ECVF_Unregistered) && !V->TestFlags(ECVF_CreatedFromIni)?V:nullptr;}
 IConsoleVariable* Lookup(int32 Index)
 {
#if WITH_DEV_AUTOMATION_TESTS
  ++Lookups[Index];
#endif
  return Manager.FindConsoleVariable(*Names[Index]);
 }
 void Removed(const TCHAR* Name,IConsoleObject* Object)
 {for(int32 I=0;I<2;++I)if(Values[I]==Object || FCString::Stricmp(Name,*Names[I])==0)Values[I]=nullptr;}
 void Reloaded(EReloadCompleteReason){Values[0]=Values[1]=nullptr;}
 IConsoleManager& Manager;FString Names[2];IConsoleVariable* Values[2]{nullptr,nullptr};
 FDelegateHandle Unregistered,ReloadComplete;
#if WITH_DEV_AUTOMATION_TESTS
 uint32 Lookups[2]{0,0};
#endif
};
}}
