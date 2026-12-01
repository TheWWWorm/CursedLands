#include "EIScriptIdentity.h"
#include "EIScriptSubsystem.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIMapActor.h"
#include "EIFormats_training.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace EIScriptIdentity {
bool ValidateArchive(const UEISaveGame& Save,bool bArrival) {
 using namespace ei::scriptidentity;
 std::vector<Saved> Rows;
 for(int32 I=0;I<Save.Units.Num();++I) {
  const auto& U=Save.Units[I];
  const bool Active=U.bPresent && !(bArrival&&(U.Merc>=0||(U.IsPet()&&!U.bDead)));
  Rows.push_back({Role::Unit,uint32(I),Active,U.bHasScriptIdentity,U.ScriptIdentity,U.ScriptIdentitySpawnIndex});
 }
 for(int32 I=0;I<Save.Party.Num();++I) {
  const auto& U=Save.Party[I];
  const bool Active=U.bPresent&&!U.bPending&&!U.bDismissedMerc &&
   ei::training::partyRecordOnField(U.bTravelWaiting,TCHAR_TO_UTF8(*U.TravelWaitingZone),TCHAR_TO_UTF8(*Save.Zone),
    U.bPetRecord,TCHAR_TO_UTF8(*U.PetParty),TCHAR_TO_UTF8(*Save.CurrentParty));  // the host's deploy rule (CL-319)
  Rows.push_back({Role::Party,uint32(I),Active,U.bHasScriptIdentity&&restorePartyIdentity(bArrival,Save.bRedeploy),U.ScriptIdentity,(bArrival||Save.bRedeploy||!U.bZoneUnit)?-1:U.ScriptIdentitySpawnIndex});
 }
 for(int32 I=0;I<Save.DetachedUnits.Num();++I) {
  const auto& U=Save.DetachedUnits[I];
  Rows.push_back({Role::Detached,uint32(I),U.bPresent,U.bHasScriptIdentity,U.ScriptIdentity,-1});
 }
 const bool Fine=saved(Rows);
 if(!Fine)for(const auto& Row:Rows)if(Row.active&&Row.tagged) {
  // A refused load only says "mismatch" to the player: the rows are the evidence.
  UE_LOG(LogTemp,Warning,TEXT("EI script identity refused: role %d row %u id %lld spawn %d"),int32(Row.role),Row.row,Row.id,Row.spawn);
 }
 return Fine;
}
}

bool UEIScriptSubsystem::ApplyUnitIdentityPlan(const std::vector<ei::scriptidentity::Request>& Requests,
                                             const std::vector<ei::scriptidentity::Occupied>& Extra,const TSet<uint64>& Retiring) {
 using namespace ei::scriptidentity;
 if(!IsInGameThread()||!GetWorld()||GetWorld()->bIsTearingDown)return false;
 TMap<uint64,AEIUnit*> Actors;
 std::vector<Occupied> Current=Extra;
 for(TActorIterator<AEIUnit> It(GetWorld());It;++It) {
  AEIUnit* U=*It;if(!IsValid(U)||U->IsActorBeingDestroyed())continue;
  const uint64 Token=U->GetUniqueID();Actors.Add(Token,U);
  if(U->ScriptId&&!Retiring.Contains(Token))Current.push_back({U->ScriptId,Token});
 }
 for(const auto& R:Requests)if(!Actors.Contains(R.actor)||Retiring.Contains(R.actor))return false;
 for(const auto& Entry:ById) {
  auto* U=Entry.Value.Get();
  if(U&&Retiring.Contains(U->GetUniqueID()))continue;
  Current.push_back({Entry.Key,U&&Actors.Contains(U->GetUniqueID())?uint64(U->GetUniqueID()):0});
 }
 for(const auto& Entry:Objects)Current.push_back({Entry.Key,0});
 TSet<int64> ReclaimMerc;
 for(const auto& Entry:Tombs) {
  bool Reclaim=false;
  for(const auto& R:Requests)if(const auto* U=Actors.Find(R.actor);U&&*U&&(*U)->MercNumber>=0&&Entry.Value.Merc==(*U)->MercNumber) {
   const int64 Named=ei::script::nameId(ei::training::mercName((*U)->MercNumber));
   if(Entry.Key==Named && (R.id==Named||(!R.id&&R.fallback==Named))){Reclaim=true;break;}
  }
  // The same pet redeployed takes its own id back from its tomb (session.gd: the persistent pet key; AUD-ed02822).
  for(const auto& R:Requests)if(const auto* U=Actors.Find(R.actor);!Reclaim&&U&&*U&&(*U)->bPet&&(*U)->PetId.IsValid()
      &&Entry.Value.PetId==(*U)->PetId&&R.id==Entry.Key){Reclaim=true;break;}
  if(Reclaim)ReclaimMerc.Add(Entry.Key);else Current.push_back({Entry.Key,0});
 }
 Plan Planned;
 if(!plan(Requests,Current,NextPartyScriptId,bPartyScriptIdExhausted,Planned)) {
  // Which holder stands in the way: the player only hears "mismatch".
  TMap<int64,uint64> Holders;TSet<uint64> Asking;
  for(const auto& R:Requests)Asking.Add(R.actor);
  const auto Name=[&Actors](uint64 Token){const auto* U=Actors.Find(Token);return U&&*U?(*U)->MobName:FString(TEXT("-"));};
  for(const auto& O:Current)if(O.id) {
   if(const uint64* Old=Holders.Find(O.id);Old&&*Old!=O.actor)UE_LOG(LogTemp,Warning,TEXT("EI script identity: id %lld held by %s (%llu) and %s (%llu)"),O.id,*Name(*Old),*Old,*Name(O.actor),O.actor);
   Holders.Add(O.id,O.actor);
  }
  TMap<int64,uint64> Wanted;
  for(const auto& R:Requests) {
   const int64 Id=R.id?R.id:R.fallback;if(!Id)continue;
   if(const uint64* Other=Wanted.Find(Id);Other&&*Other!=R.actor)UE_LOG(LogTemp,Warning,TEXT("EI script identity: id %lld wanted by %s and %s"),Id,*Name(*Other),*Name(R.actor));
   Wanted.Add(Id,R.actor);
   if(const uint64* Held=Holders.Find(Id);Held&&(!*Held||!Asking.Contains(*Held)))UE_LOG(LogTemp,Warning,TEXT("EI script identity: %s wants %lld, held by %s (%llu), tomb %d object %d"),*Name(R.actor),Id,*Name(*Held),*Held,Tombs.Contains(Id)?1:0,Objects.Contains(Id)?1:0);
  }
  return false;
 }
 // Copy the lookup first. Every value below was validated in this same game-thread call.
 auto Lookup=ById;TSet<uint64> Participants;for(const auto& R:Requests)Participants.Add(R.actor);
 for(auto It=Lookup.CreateIterator();It;++It)if(auto* U=It.Value().Get();U&&(Participants.Contains(U->GetUniqueID())||Retiring.Contains(U->GetUniqueID())))It.RemoveCurrent();
 for(const auto& A:Planned.assignments)if(A.id)Lookup.Add(A.id,Actors[A.actor]);
 for(const auto& A:Planned.assignments)Actors[A.actor]->ScriptId=A.id;
 ById=MoveTemp(Lookup);
 for(const int64 Id:ReclaimMerc)Tombs.Remove(Id);
 NextPartyScriptId=Planned.next;bPartyScriptIdExhausted=Planned.exhausted;
 return true;
}

bool UEIScriptSubsystem::InitializeUnitIdentities(AEIMapActor* InMap,const TArray<AEIUnit*>& InUnits,const TArray<AEIUnit*>& InParty,const TArray<AEIUnit*>& RetiringUnits) {
 using namespace ei::scriptidentity;
 if(!InMap||InMap->GetWorld()!=GetWorld())return false;
 std::vector<Request> Requests;std::vector<Occupied> Extra;TSet<uint64> Retiring;
 for(auto* U:RetiringUnits){if(!IsValid(U)||U->GetWorld()!=GetWorld()||InParty.Contains(U))return false;Retiring.Add(U->GetUniqueID());}
 if(const auto* Mob=InMap->MobData())for(const auto& O:Mob->objects)if(O.kind!="UNIT"&&O.nid)Extra.push_back({int64(O.nid),0});
 for(auto* U:InUnits)if(U&&!U->bPlayerUnit&&U->ScriptId&&!Retiring.Contains(U->GetUniqueID()))Requests.push_back({U->GetUniqueID(),U->ScriptId,0,false,false});
 TSet<AEIUnit*> Have;
 for(int32 I=0;I<InParty.Num();++I)if(auto* U=InParty[I]) {
  if(Have.Contains(U))return false;Have.Add(U);
  Requests.push_back({U->GetUniqueID(),U->ScriptId,PartyBase+I,false,false});
 }
 return ApplyUnitIdentityPlan(Requests,Extra,Retiring);
}

void UEIScriptSubsystem::ForgetRemovedUnit(AEIUnit* Unit) {
 if(Unit&&ById.Contains(Unit->ScriptId)&&ById.FindChecked(Unit->ScriptId).Get()==Unit){ById.Remove(Unit->ScriptId);Orders.Remove(Unit);}
}

bool UEIScriptSubsystem::RegisterGuestHero(AEIUnit* Unit)
{
 return IsValid(Unit) && Unit->GetWorld() == GetWorld()
     && ApplyUnitIdentityPlan({{Unit->GetUniqueID(), Unit->ScriptId, 0, false, true}});
}

bool UEIScriptSubsystem::RestoreUnitIdentities(const TArray<FEIScriptIdentityBinding>& Bindings,bool bArrival) {
 std::vector<ei::scriptidentity::Request> Requests;
 for(const auto& Binding:Bindings) {
  const auto* R=Binding.Record;auto* U=Binding.Unit;
  if(!R||!R->bHasScriptIdentity)continue; // older saves retain the established loader fallback
  if(!IsValid(U)||U->GetWorld()!=GetWorld()||U->IsActorBeingDestroyed()||!R->ScriptIdentity ||
      (!bArrival&&Binding.bMapOrigin&&R->ScriptIdentitySpawnIndex>=0&&U->SpawnIndex!=R->ScriptIdentitySpawnIndex)) {
   UE_LOG(LogTemp,Warning,TEXT("EI script identity refused: %s id %lld spawn %d / %d"),IsValid(U)?*U->MobName:TEXT("?"),R->ScriptIdentity,R->ScriptIdentitySpawnIndex,IsValid(U)?U->SpawnIndex:-1);
   return false;
  }
  Requests.push_back({U->GetUniqueID(),R->ScriptIdentity,0,true,false});
 }
 const bool Fine=Requests.empty()||ApplyUnitIdentityPlan(Requests);
 if(!Fine)for(const auto& R:Requests)UE_LOG(LogTemp,Warning,TEXT("EI script identity plan refused: actor %llu id %lld"),R.actor,R.id);
 return Fine;
}
