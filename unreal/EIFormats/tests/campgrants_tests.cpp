#include <algorithm>
#include <map>
#include "../EIFormats_campgrants.h"
#include "ei_test.h"
using namespace ei::campgrants;

EI_TEST_CASE(testCampGrantsClerkChoice, "camp_grants.gd: the clerk's choice, receipts, intercepts and a late guest's catch-up") {
	std::map<std::string, float> vars{{"b.Clerk.brief_3d", 2.0f}, {"b.Clerk.brief_3a", 1.0f}};
	const auto var = [&vars](const std::string& k) { const auto it = vars.find(k); return it == vars.end() ? 0.0f : it->second; };
	CHECK(chosen(true, var) == 3 && chosen(false, var) == -1);
	vars["b.Clerk.brief_3b"] = 2.0f;
	CHECK(chosen(true, var) == -1);  // two answers: none
	vars.erase("b.Clerk.brief_3b");

	// Only VCheck#0#5 (branch d) in bz1h with the authored delta is the clerk's grant.
	Call c{true, false, "bz1h", "VCheck#0#5", "GiveStrength", "", 2, -4};
	CHECK(intercept(c, 3, Role::Hero) == "str" && intercept(c, 3, Role::Kel) == "str");
	CHECK(intercept(c, 2, Role::Hero).empty());                      // another branch chosen
	Call wrongAmount = c;
	wrongAmount.last = -5;
	CHECK(intercept(wrongAmount, 3, Role::Hero).empty());
	Call elsewhere = c;
	elsewhere.zone = "gz1g";
	CHECK(intercept(elsewhere, 3, Role::Hero).empty());
	Call lmp = c;
	lmp.lmp = true;
	CHECK(intercept(lmp, 3, Role::Hero).empty());
	Call skill{true, false, "bz1h", "VCheck#0#5", "GiveSkill", "Science", 3, 6};
	CHECK(intercept(skill, 3, Role::Hero) == "science" && intercept(skill, 3, Role::Kel).empty());  // Kel's d: archery
	Call kel{true, false, "bz1h", "VCheck#0#5", "GiveSkill", "ARCHERY", 3, 3};
	CHECK(intercept(kel, 3, Role::Kel) == "archery");
	CHECK(intercept(c, 3, Role::None).empty());

	// Receipts: once per effect and character; another branch or role is refused.
	Receipt r;
	CHECK(grant(r, 3, Role::Hero, "str") && !grant(r, 3, Role::Hero, "str"));
	CHECK(!grant(r, 2, Role::Hero, "dex") && !grant(r, 3, Role::Kel, "dex") && !grant(r, 3, Role::Hero, "melee"));
	CHECK(grant(r, 3, Role::Hero, "science"));
	CHECK(encode(r) == "d|hero|str,science|science");
	const Receipt back = sanitize(encode(r));
	CHECK(back.branch == 3 && back.role == Role::Hero && back.effects == r.effects && back.xp == r.xp);
	CHECK(sanitize("g|hero|str|").empty() && sanitize("d|boss|str|").empty() && sanitize("").empty());
	CHECK(sanitize("d|hero|str,melee,str,dex|str,dex,melee,science").effects == std::vector<std::string>({"str", "dex"}));

	// A guest who joins later: the missing effects, an untouched hero only without a receipt.
	Receipt fresh;
	CHECK(catchUp(1, 3, fresh, true) == std::vector<std::string>({"str", "dex", "science"}));
	CHECK(catchUp(1, 3, fresh, true).empty());                       // already given
	Receipt modified;
	CHECK(catchUp(2, 3, modified, false).empty() && modified.empty());
	Receipt partial = sanitize("d|hero|str|");
	CHECK(catchUp(2, 3, partial, false) == std::vector<std::string>({"dex", "science"}));
	Receipt host;
	CHECK(catchUp(0, 3, host, true).empty() && catchUp(1, -1, host, true).empty());
}
