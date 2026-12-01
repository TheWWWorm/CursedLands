#include "../EIFormats_script_identity.h"
#include "ei_test.h"
#include <limits>
using namespace ei::scriptidentity;
namespace {bool sentinel(const Plan& p){return p.assignments.size()==1&&p.assignments[0].actor==99&&p.assignments[0].id==123&&p.next==456;}}
EI_TEST_CASE(scriptIdentityLegacy,"legacy missing identity preserves fallback and unaddressed map objects") {
 Plan p;CHECK(plan({{1,0,PartyBase,false,false},{2,17,0,false,false},{3,0,0,false,false}}, {},DynamicBase,false,p));
 std::map<Actor,Id> ids;for(const auto& a:p.assignments)ids[a.actor]=a.id;
 CHECK(ids[1]==PartyBase&&ids[2]==17&&ids[3]==0);
 CHECK(saved({{Role::Unit,0,true,false,999,99},{Role::Party,0,true,false,999,99}}));
}
EI_TEST_CASE(scriptIdentitySaved64,"saved dynamic and MAXint64 identities survive actor reorder without narrowing") {
 Plan p;const Id high=std::numeric_limits<Id>::max();
 CHECK(plan({{2,high,0,true,false},{1,DynamicBase,0,true,false}},{{PartyBase,1},{PartyBase+1,2}},DynamicBase,false,p));
 std::map<Id,Actor> lookup;for(const auto& a:p.assignments)lookup[a.id]=a.actor;
 CHECK(lookup[DynamicBase]==1&&lookup[high]==2&&lookup.count(PartyBase)==0);
 CHECK(plan({{1,DynamicBase,0,false,false},{2,high,0,false,false}},{{DynamicBase,1},{high,2}},p.next,p.exhausted,p));
 CHECK(p.assignments.size()==2&&p.assignments[1].id==high);
}
EI_TEST_CASE(scriptIdentityConflicts,"duplicate source and existing world identity refuse before any transaction mutation") {
 Plan p;p.assignments={{99,123}};p.next=456;
 CHECK(!plan({{1,7,0,true,false},{2,7,0,true,false}}, {},DynamicBase,false,p)&&sentinel(p));
 CHECK(!plan({{1,7,0,true,false}},{{7,3}},DynamicBase,false,p)&&sentinel(p));
 CHECK(!plan({{1,7,0,true,false}},{{7,0}},DynamicBase,false,p)&&sentinel(p));
 CHECK(!plan({{1,7,0,true,false},{1,8,0,true,false}}, {},DynamicBase,false,p)&&sentinel(p));
 CHECK(!plan({{1,0,0,true,false}}, {},DynamicBase,false,p)&&sentinel(p));
 CHECK(!plan({{1,9,0,true,false}},{{7,2},{7,3}},DynamicBase,false,p)&&sentinel(p));
 // A deliberate complete restore can swap participating actors; outsiders cannot be displaced.
 CHECK(plan({{1,8,0,true,false},{2,7,0,true,false}},{{7,1},{8,2}},DynamicBase,false,p));
}
EI_TEST_CASE(scriptIdentityAllocator,"dynamic allocation reserves provided IDs and never wraps signed64") {
 Plan p;CHECK(plan({{1,DynamicBase,0,true,false},{2,0,0,false,true}}, {},DynamicBase,false,p));
 CHECK(p.assignments.size()==2&&p.assignments[0].id==DynamicBase&&p.assignments[1].id==DynamicBase+1);
 const Id high=std::numeric_limits<Id>::max();
 CHECK(plan({{1,0,0,false,true}}, {},high,false,p)&&p.assignments[0].id==high&&p.exhausted);
 Plan old;old.assignments={{99,123}};old.next=456;
 CHECK(!plan({{2,0,0,false,true}}, {},p.next,p.exhausted,old)&&sentinel(old));
 CHECK(plan({{1,high,0,true,false},{2,0,0,false,true}}, {},DynamicBase,false,p));
 CHECK(p.assignments[1].id==DynamicBase&&!p.exhausted);
}
EI_TEST_CASE(scriptIdentityAliases,"only exact tagged map-record aliases may share a saved ID") {
 const std::vector<Saved> good={{Role::Unit,3,true,true,77,3},{Role::Party,0,true,true,77,3}};
 CHECK(saved(good));auto rows=good;rows.back().id=78;CHECK(!saved(rows));
 rows=good;rows.push_back({Role::Party,1,true,true,77,3});CHECK(!saved(rows));
 rows=good;rows.push_back({Role::Detached,0,true,true,77,3});CHECK(!saved(rows));
 rows=good;rows.back().spawn=-1;CHECK(!saved(rows));
 rows=good;rows[0].spawn=4;CHECK(!saved(rows));
 rows=good;rows.back().spawn=9;CHECK(!saved(rows));
 rows=good;rows.back().id=0;CHECK(!saved(rows));
 rows=good;rows.push_back({Role::Party,9,false,true,77,-1});CHECK(saved(rows));
}
EI_TEST_CASE(scriptIdentityRepeatedBindings,"one actor repeated in native map and party bindings must agree") {
 Plan p;CHECK(!plan({{1,0,77,false,false},{1,0,78,false,false}},{},DynamicBase,false,p));CHECK(plan({{1,77,0,true,false},{1,77,0,true,false}},{{19,1}},DynamicBase,false,p));
 CHECK(p.assignments.size()==1&&p.assignments[0].id==77);
 Plan old;old.assignments={{99,123}};old.next=456;
 CHECK(!plan({{1,77,0,true,false},{1,78,0,true,false}},{{19,1}},DynamicBase,false,old)&&sentinel(old));
}

EI_TEST_CASE(scriptIdentityFreshPartyScope,"arrival and redeploy keep destination IDs instead of origin pet merc NIDs") {
 CHECK(restorePartyIdentity(false,false));
 for(const bool arrival:{false,true})for(const bool redeploy:{false,true}) {
  const bool restore=restorePartyIdentity(arrival,redeploy);
  CHECK(restore==(!arrival&&!redeploy));
  if(!arrival&&!redeploy)continue;
  // The source tamed NPC or hired merc kept NID77; an unrelated destination
  // NPC legitimately has the same map-local NID. A detached destination owner
  // also remains exact. Origin party records never alias either destination.
  std::vector<Saved> records={{Role::Unit,0,true,true,77,0},{Role::Detached,0,true,true,88,-1},
   {Role::Party,0,true,restore,77,-1},{Role::Party,1,true,restore,88,-1}};
  CHECK(saved(records));
  std::vector<Request> requests={{1,77,0,true,false},{4,88,0,true,false}};
  if(restore){requests.push_back({2,77,0,true,false});requests.push_back({3,88,0,true,false});}
  Plan p;const Id namedMerc=-12345;
  CHECK(plan(requests,{{77,1},{PartyBase,2},{namedMerc,3},{88,4}},DynamicBase,false,p));
  std::map<Id,Actor> lookup={{77,1},{PartyBase,2},{namedMerc,3},{88,4}};
  for(const auto& row:p.assignments)lookup[row.id]=row.actor;
  CHECK(lookup[77]==1&&lookup[88]==4&&lookup[PartyBase]==2&&lookup[namedMerc]==3);
  // Even without a numeric collision, a fresh party must keep its Start ID.
  Plan fresh;requests={{1,79,0,true,false}};
  if(restore)requests.push_back({2,900,0,true,false});
  CHECK(plan(requests,{{77,1},{PartyBase,2}},DynamicBase,false,fresh));
  bool originPartyApplied=false;
  for(const auto& row:fresh.assignments)if(row.actor==2)originPartyApplied=true;
  CHECK(!originPartyApplied&&fresh.assignments[0].id==79); // cached destination VM Obj79 remains correct
 }
 // Ordinary same-world map/party alias and dynamic load keep their exact ID.
 CHECK(saved({{Role::Unit,0,true,true,77,0},{Role::Party,0,true,restorePartyIdentity(false,false),77,0}}));
 Plan ordinary;CHECK(plan({{2,DynamicBase,0,true,false}},{{PartyBase,2}},DynamicBase,false,ordinary));
 CHECK(ordinary.assignments[0].id==DynamicBase);
}

EI_TEST_CASE(testLoadWithoutDefaultHero, "a party of the zone's own units loads without a default hero") {
	using namespace ei::scriptidentity;
	CHECK(loadKeepsDefaultHero({}));  // no rows: the established default hero
	CHECK(loadKeepsDefaultHero({{true, false}}));  // Zak's own record
	CHECK(loadKeepsDefaultHero({{true, false}, {false, true}}));  // Zak and a hired unit of the zone
	CHECK(!loadKeepsDefaultHero({{true, true}}));  // the map's Hero took over
	CHECK(!loadKeepsDefaultHero({{true, true}, {false, false}}));  // Hero and a mercenary, Lost in Astral's prison
}
