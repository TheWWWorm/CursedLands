#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <vector>

namespace ei::scriptidentity {
using Actor=uint64_t;
using Id=int64_t;
constexpr Id PartyBase=Id(1)<<32;
constexpr Id DynamicBase=PartyBase+4096;
// Origin-party records deploy fresh actors in a different world/party. Their
// numeric IDs are not destination identities; destination snapshot records are.
inline bool restorePartyIdentity(bool arrival,bool redeploy){return !arrival&&!redeploy;}
// A plain load restores the units saved. When the saved party holds rows and every one of
// them is the zone's own unit, a mercenary, a roster record or a pet (Zak handed over to the
// map's Hero in the Suslanger prison and Lost in Astral's), no default hero is spawned: he
// would take the Hero's record and hold the party's first script id.
struct PartyRow {bool hero=false,zoneUnit=false;};
inline bool loadKeepsDefaultHero(const std::vector<PartyRow>& rows) {
 if(rows.empty())return true;
 for(const auto& row:rows)if(row.hero&&!row.zoneUnit)return true;
 return false;
}
struct Request {Actor actor=0;Id id=0,fallback=0;bool saved=false,allocate=false;};
struct Occupied {Id id=0;Actor actor=0;}; // actor0: an unrelated non-unit world object/tomb
struct Assignment {Actor actor=0;Id id=0;};
struct Plan {std::vector<Assignment> assignments;Id next=DynamicBase;bool exhausted=false;};
// A copied plan only: failure changes no actor, lookup, caller plan or allocator.
// Repeated records for ONE actor must agree; distinct actors cannot share IDs.
inline bool plan(const std::vector<Request>& requests,const std::vector<Occupied>& current,
                 Id next,bool exhausted,Plan& output) {
 std::map<Actor,Request> actors;
 for(const auto& row:requests) {
  if(!row.actor || (row.saved&&!row.id))return false;
  auto [it,inserted]=actors.emplace(row.actor,row);
  if(!inserted) {
   auto& old=it->second;
   if(old.saved&&row.saved&&old.id!=row.id)return false;
   if(row.saved&&!old.saved)old=row;
   else if(!old.saved&&!row.saved) {
    if(old.id&&row.id&&old.id!=row.id)return false;
    if(!old.id&&!row.id&&old.fallback&&row.fallback&&old.fallback!=row.fallback)return false;
    if(!old.id)old.id=row.id;
    if(!old.fallback)old.fallback=row.fallback;
    old.allocate=old.allocate||row.allocate;
   }
  }
 }
 std::map<Id,Actor> live,used;
 for(const auto& row:current)if(row.id) {
  auto [it,inserted]=live.emplace(row.id,row.actor);
  if(!inserted&&it->second!=row.actor)return false;
 }
 for(const auto& [id,owner]:live)if(!owner||!actors.count(owner))used.emplace(id,owner);
 Plan result;result.next=std::max(next,DynamicBase);result.exhausted=exhausted;
 // Reserve every provided/fallback ID before allocating any new dynamic ID.
 // This is what prevents a preserved DynamicBase from being reused.
 for(const auto& [actor,row]:actors) {
  const Id wanted=row.id?row.id:row.fallback;
  if(!wanted)continue;
  if(!used.emplace(wanted,actor).second)return false;
  result.assignments.push_back({actor,wanted});
 }
 for(const auto& [actor,row]:actors)if(!row.id&&!row.fallback) {
  if(!row.allocate){result.assignments.push_back({actor,0});continue;}
  if(result.exhausted)return false;
  while(used.count(result.next)) {
   if(result.next==std::numeric_limits<Id>::max())return false;
   ++result.next;
  }
  const Id made=result.next;
  used.emplace(made,actor);result.assignments.push_back({actor,made});
  if(result.next==std::numeric_limits<Id>::max())result.exhausted=true;
  else ++result.next;
 }
 output=std::move(result);return true;
}
// On-disk alias descriptor: map-origin records retain their EXACT spawn index.
// No actor/name/appearance guessing: Unit[i] and at most ONE Party/Detached row
// may describe that same map actor. Legacy missing tags retain old behaviour.
enum class Role:uint8_t {Unit,Party,Detached};
struct Saved {Role role=Role::Unit;uint32_t row=0;bool active=true,tagged=false;Id id=0;int32_t spawn=-1;};
inline bool saved(const std::vector<Saved>& rows) {
 std::map<uint32_t,const Saved*> units;
 for(const auto& row:rows)if(row.role==Role::Unit&&row.active) {
  if(!units.emplace(row.row,&row).second)return false;
  if(row.tagged&&(row.id==0||row.spawn!=int64_t(row.row)))return false;
 }
 std::map<Id,std::pair<Role,uint32_t>> owners;
 std::set<std::pair<Role,int32_t>> aliases;
 for(const auto& row:rows)if(row.active&&row.tagged) {
  if(!row.id||row.spawn < -1)return false;
  std::pair<Role,uint32_t> token{row.role,row.row};
  if(row.role!=Role::Unit&&row.spawn>=0) {
   auto found=units.find(uint32_t(row.spawn));
   if(found==units.end()||!found->second->tagged||found->second->id!=row.id)return false;
   if(!aliases.emplace(row.role,row.spawn).second)return false;
   // One map actor cannot be both a deployed party unit AND a detached unit.
   const auto other=row.role==Role::Party?Role::Detached:Role::Party;
   if(aliases.count({other,row.spawn}))return false;
   token={Role::Unit,uint32_t(row.spawn)};
  }
  auto [it,inserted]=owners.emplace(row.id,token);
  if(!inserted&&it->second!=token)return false;
 }
 return true;
}
} // namespace ei::scriptidentity
