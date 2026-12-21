#include "../EIFormats_rule_profiles.h"
#include "ei_test.h"
#include <chrono>
#include <stdexcept>
namespace {
struct RulesDirectory {
 static std::filesystem::path create() {
  static int serial=0;
  const auto name=std::filesystem::u8path("EI rules üЖ "+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(++serial));
  const auto folder=std::filesystem::temp_directory_path()/name;
  if(!std::filesystem::create_directory(folder)) throw std::runtime_error("rules fixture directory already exists");
  return folder;
 }
 // Only own a freshly created directory. Comparing parent_path() with the Windows temp
 // path loses its trailing separator and can silently skip cleanup.
 const std::filesystem::path path=create();
 RulesDirectory()=default;
 RulesDirectory(const RulesDirectory&)=delete;
 RulesDirectory& operator=(const RulesDirectory&)=delete;
 ~RulesDirectory() {
  std::error_code ec;
  std::filesystem::remove_all(path,ec);
 }
};
std::string rulesFile(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
const std::string A="p0123456789abcdef01234567",B="pfedcba9876543210fedcba98";
}
EI_TEST_CASE(testRulesProfilesCleanup,"rules profile fixtures remove their own temporary tree on exit") {
 std::filesystem::path folder;
 {
  RulesDirectory dir;
  folder=dir.path;
  const auto nested=folder/"campaign";
  CHECK(std::filesystem::create_directory(nested));
  CHECK(ei::ruleprofiles::atomicWrite(nested/"profiles.cfg","temporary"));
  CHECK(std::filesystem::is_regular_file(nested/"profiles.cfg"));
 }
 CHECK(!std::filesystem::exists(folder));
}
EI_TEST_CASE(testRulesProfilesValidation,"rules profiles validate complete supported schema and path identities") {
 using namespace ei::ruleprofiles;auto r=defaults();CHECK(r.size()==8&&r["revive"]==1&&r["start_zones"]==1);
 CHECK(rulesValid(r));r["sp_full_xp"]=3;CHECK(!rulesValid(r));r=defaults();r.erase("difficulty");CHECK(!rulesValid(r));
 r=defaults();r["sandbox_mana"]=0;CHECK(!rulesValid(r));CHECK(id(A)&&id("default")&&!id("../x")&&!id("p1")&&!id("P0123456789abcdef01234567"));
 CHECK(title("Guest üЖ")&&title("Профиль Söldner"));CHECK(!title("")&&!title(" bad")&&!title("bad\nname")&&!title(std::string(81,'x'))&&!title(std::string("\xc0\xaf",2)));
 CHECK(subdirectory("default").empty());CHECK(subdirectory(A)=="mods/"+A);
}
EI_TEST_CASE(testRulesProfilesSnapshot,"rules snapshots restore saved rules and reject cross profile campaign and legacy adoption") {
 using namespace ei::ruleprofiles;Snapshot s{"cursed_lands",A,defaults()};s.rules["free_run"]=1;auto text=encode(s);Snapshot out;out.profile="sentinel";
 CHECK(decode(text,out)&&out.rules==s.rules);out.profile="sentinel";
 CHECK(!compatible(text,"cursed_lands",B,out)&&out.profile=="sentinel");CHECK(!compatible(text,"lost_in_astral",A,out));
 CHECK(!compatible("","cursed_lands",A,out));CHECK(compatible("","cursed_lands","default",out));CHECK(!compatible("","unknown","default",out));
 CHECK(compatible(text,"cursed_lands",A,out)&&out.rules["free_run"]==1);
 auto invalid=text;auto pos=invalid.find("\"free_run\" 1");CHECK(pos!=std::string::npos);invalid.replace(pos,12,"\"free_run\" 1.5");CHECK(!decode(invalid,out));
 CHECK(!decode(text+"packages 1",out));CHECK(!decode("EIRULESNAPSHOT 99",out));
}
EI_TEST_CASE(testRulesSnapshotKeepsItsSandbox,"a save keeps the sandbox toggles it was played with, an older save reads the profile's (AUD-ee94da2)") {
 using namespace ei::ruleprofiles;
 Document d;Profile p;p.name="Sandbox";p.sandbox={true,0,0};d.profiles[A]=p;d.selected["cursed_lands"]=A;
 // A new game takes the profile's toggles; save A is made with invulnerability off.
 Snapshot run{"cursed_lands",A,defaults()};run.sandbox=runSandbox(nullptr,d,"cursed_lands");
 CHECK(run.sandbox&&run.sandbox->on&&run.sandbox->invulnerable==0);
 const std::string saveA=encode(run);
 // In play the panel turns invulnerability on (profile and run), and save B is made.
 d.profiles[A].sandbox.invulnerable=1;run.sandbox->invulnerable=1;
 const std::string saveB=encode(run);
 CHECK(runSandbox(&run,d,"cursed_lands").invulnerable==1);
 // Reloading save A plays as it was saved, though the profile now says on.
 Snapshot loaded;CHECK(decode(saveA,loaded));
 CHECK(loaded.sandbox&&runSandbox(&loaded,d,"cursed_lands")==(Sandbox{true,0,0}));
 Snapshot loadedB;CHECK(decode(saveB,loadedB)&&runSandbox(&loadedB,d,"cursed_lands")==(Sandbox{true,1,0}));
 CHECK(encode(loaded)==saveA&&saveA.rfind("EIRULESNAPSHOT 2 ",0)==0);
 // An older snapshot (version 1, no toggles) still loads and reads the profile, as before.
 Snapshot plain{"cursed_lands",A,defaults()};const std::string v1=encode(plain);
 CHECK(v1.rfind("EIRULESNAPSHOT 1 ",0)==0&&v1.find("sandbox")==std::string::npos);
 Snapshot old;CHECK(decode(v1,old)&&!old.sandbox&&runSandbox(&old,d,"cursed_lands")==(Sandbox{true,1,0}));
 // Without a run the selected profile's toggles apply.
 CHECK(runSandbox(nullptr,d,"cursed_lands")==(Sandbox{true,1,0}));
 // Invalid toggles in a save are refused.
 std::string bad=saveA;bad.replace(bad.find("sandbox 1 0 0"),13,"sandbox 0 1 0");Snapshot rejected;CHECK(!decode(bad,rejected));
 std::string cut=saveA.substr(0,saveA.find("sandbox"));Snapshot truncated;CHECK(!decode(cut,truncated));
}
EI_TEST_CASE(testRulesProfilesDiskCrud,"rules profiles real atomic disk CRUD stable IDs and campaign selection") {
 using namespace ei::ruleprofiles;RulesDirectory dir;auto path=dir.path/std::filesystem::u8path("profiles üЖ.cfg");auto r=defaults();r["armor_formula"]=1;
 Store s(path);CHECK(s.ready());CHECK(s.create(A,"Мой профиль",r,"cursed_lands"));CHECK(s.select("lost_in_astral","default"));
 Store second(path);CHECK(second.ready()&&selected(second.data(),"cursed_lands")==A);CHECK(second.data().profiles.at(A).rules==r);
 CHECK(second.rename(A,"Söldner üЖ"));CHECK(second.data().profiles.at(A).name=="Söldner üЖ");
 CHECK(second.create(B,"Other",defaults(),"lost_in_astral"));CHECK(selected(second.data(),"cursed_lands")==A&&selected(second.data(),"lost_in_astral")==B);
 CHECK(second.erase(A));Store last(path);CHECK(last.ready()&&selected(last.data(),"cursed_lands")=="default"&&selected(last.data(),"lost_in_astral")==B);
 CHECK(last.data().profiles.count(B)==1);auto pending=path;pending+=".pending";CHECK(!std::filesystem::exists(pending));
}
EI_TEST_CASE(testRulesProfilesAtomicFailure,"rules profile failed writes and invalid state preserve previous file and selection") {
 using namespace ei::ruleprofiles;RulesDirectory dir;auto path=dir.path/"profiles.cfg";Store good(path);CHECK(good.create(A,"Original",defaults(),"cursed_lands"));auto bytes=rulesFile(path);
 Store failure(path,[](const auto&,const auto&){return false;});CHECK(!failure.create(B,"New",defaults(),"cursed_lands"));CHECK(!failure.rename(A,"Changed"));CHECK(!failure.select("cursed_lands","default"));
 CHECK(rulesFile(path)==bytes&&selected(failure.data(),"cursed_lands")==A&&failure.data().profiles.at(A).name=="Original");
 auto broken=defaults();broken["revive"]=-1;CHECK(!failure.apply(A,broken));CHECK(rulesFile(path)==bytes);
 {std::ofstream f(path,std::ios::trunc);f<<"future unsupported source profile data";}
 bytes=rulesFile(path);Store bad(path);CHECK(!bad.ready());CHECK(!bad.create(B,"New",defaults(),"cursed_lands"));CHECK(rulesFile(path)==bytes);
}
EI_TEST_CASE(testRulesProfilesOpaqueUnsupported,"rules profiles preserve inactive opaque requirements and refuse effective adoption") {
 using namespace ei::ruleprofiles;Document d;d.profiles[A]={"Package requires",defaults(),"{\"packages\":[\"custom@1\"],\"values\":{},\"sandbox\":false}"};
 RulesDirectory dir;auto path=dir.path/"profiles.cfg";CHECK(atomicWrite(path,encode(d)));Store s(path);CHECK(s.ready());const auto bytes=rulesFile(path);
 CHECK(!s.select("cursed_lands",A));CHECK(rulesFile(path)==bytes);CHECK(s.rename(A,"Retained opaque"));Store next(path);CHECK(next.data().profiles.at(A).unsupported==d.profiles.at(A).unsupported);
 CHECK(!s.apply(A,defaults()));Document sentinel;sentinel.selected["cursed_lands"]="default";
 CHECK(!decode(encode(d)+"unknown trailing",sentinel));CHECK(selected(sentinel,"cursed_lands")=="default");
}

EI_TEST_CASE(testRulesProfileOwnedNamespace,"rules profile seed ownership preserves existing folders and rolls back only new destinations") {
 using namespace ei::ruleprofiles;RulesDirectory dir;auto root=dir.path/"mods";
 std::filesystem::create_directories(root/A);{std::ofstream f(root/A/"save.sav");f<<"original";}
 {OwnedNamespace existing(root,A);CHECK(!existing.ready());}CHECK(rulesFile(root/A/"save.sav")=="original");
 {OwnedNamespace fresh(root,B);CHECK(fresh.ready());std::ofstream f(fresh.path()/"copy.sav");f<<"copy";}
 CHECK(!std::filesystem::exists(root/B)&&rulesFile(root/A/"save.sav")=="original");
 {OwnedNamespace kept(root,B);CHECK(kept.ready());kept.keep();}CHECK(std::filesystem::exists(root/B));
 {OwnedNamespace invalid(root,"../unsafe");CHECK(!invalid.ready());}CHECK(!std::filesystem::exists(dir.path/"unsafe"));
}
EI_TEST_CASE(testRulesProfilesSandbox,"mod_store.gd sandbox profiles: their own rules, refused elsewhere, version 1 still read") {
 using namespace ei::ruleprofiles;RulesDirectory dir;auto path=dir.path/std::filesystem::u8path("sandbox.cfg");
 CHECK(sandboxValid({})&&sandboxValid({true,1,1})&&!sandboxValid({false,1,0})&&!sandboxValid({true,2,0}));
 {Store s(path);CHECK(s.create(A,"Plain",defaults(),"cursed_lands"));CHECK(s.create(B,"Test bed",defaults(),"cursed_lands",Sandbox{true,0,0}));
  CHECK(!s.applySandbox(A,{true,1,0}));CHECK(s.applySandbox(B,{true,1,1}));CHECK(!s.applySandbox(B,{false,0,0}));
  CHECK(!s.create("p00000000000000000000000c","Bad",defaults(),"cursed_lands",Sandbox{false,1,0}));}
 Store again(path);CHECK(again.ready());CHECK(again.data().profiles.at(B).sandbox==Sandbox({true,1,1})&&!again.data().profiles.at(A).sandbox.on);
 CHECK(rulesFile(path).rfind("EIRULEPROFILES 2\n",0)==0);
 Document old;CHECK(decode("EIRULEPROFILES 1\n0 0\n",old)&&old.profiles.empty());
 Document v1;Document src;src.profiles[A]={"Old",defaults(),{}};auto text=encode(src);auto p2=text.find("2\n");text.replace(p2,1,"1");
 auto line=text.find("\"\" 0 0 0 ");CHECK(line!=std::string::npos);text.replace(line,9,"\"\" ");CHECK(decode(text,v1)&&!v1.profiles.at(A).sandbox.on);
}
