#pragma once
// Native, no-package subset of ModStore: source mod_settings.json is never
// opened or overwritten. Unsupported requirements remain opaque and cannot
// become an effective profile. All mutations commit an entire validated draft.
#include "EIFormats_options.h"
#include <array>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <optional>
#include <sstream>
namespace ei::ruleprofiles {
// Transparent lookup keeps runtime const-char option reads allocation-free.
using Rules=std::map<std::string,int,std::less<>>;
constexpr size_t MaxBytes=1024*1024,MaxProfiles=128;
inline const std::array<const char*,8>& keys() {
 static const std::array<const char*,8> k{{"difficulty","start_zones","sp_full_xp","free_run","stamina_regen","armor_formula","revive","merc_travel"}};return k;
}
inline bool rule(const std::string& key) {return std::find(keys().begin(),keys().end(),key)!=keys().end();}
inline Rules defaults() {Rules r;for(auto k:keys())r[k]=options::find(k)->def;return r;}
inline bool rulesValid(const Rules& r) {
 if(r.size()!=keys().size())return false;
 for(const auto& [k,v]:r) {const auto* o=options::find(k);if(!rule(k)||!o||v<0||v>=o->max)return false;}
 return true;
}
inline bool campaign(const std::string& c) {return c=="cursed_lands"||c=="lost_in_astral";}
inline bool id(const std::string& s) {
 if(s=="default")return true;if(s.size()!=25||s[0]!='p')return false;
 return std::all_of(s.begin()+1,s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});
}
inline bool title(const std::string& s) {
 if(s.empty()||s.size()>320||s.front()==' '||s.back()==' ')return false;
 size_t count=0;
 for(size_t i=0;i<s.size();) {
  unsigned char c=s[i++];if(c<32||c==127)return false;uint32_t cp=c;int n=0;
  if(c>=0x80) {if(c>=0xc2&&c<=0xdf){n=1;cp=c&31;}else if(c>=0xe0&&c<=0xef){n=2;cp=c&15;}else if(c>=0xf0&&c<=0xf4){n=3;cp=c&7;}else return false;
   if(i+size_t(n)>s.size())return false;for(int j=0;j<n;++j){unsigned char d=s[i++];if((d&0xc0)!=0x80)return false;cp=(cp<<6)|(d&63);}
   if((n==1&&cp<0x80)||(n==2&&cp<0x800)||(n==3&&cp<0x10000)||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
  }
  if(++count>80)return false;
 }
 return true;
}
// ModStore sandbox profiles (mod_schema.gd RULES sandbox_*): only a profile
// created as a sandbox carries the invulnerable party and unlimited mana rules
// (0 off, 1 on); they apply at once, in single player and campaign co-op only.
struct Sandbox {bool on=false;int invulnerable=0,mana=0;bool operator==(const Sandbox&)const=default;};
inline bool sandboxValid(const Sandbox& b){return b.invulnerable>=0&&b.invulnerable<=1&&b.mana>=0&&b.mana<=1&&(b.on||(b.invulnerable==0&&b.mana==0));}
inline const std::array<const char*,2>& sandboxKeys(){static const std::array<const char*,2> k{{"sandbox_invulnerable","sandbox_mana"}};return k;}
struct Profile {std::string name;Rules rules=defaults();std::string unsupported;Sandbox sandbox;};
struct Document {std::map<std::string,Profile> profiles;std::map<std::string,std::string> selected;};
inline std::string selected(const Document& d,const std::string& c) {auto i=d.selected.find(c);return i==d.selected.end()?"default":i->second;}
inline bool supported(const Profile& p){return rulesValid(p.rules)&&p.unsupported.empty()&&sandboxValid(p.sandbox);}
inline bool valid(const Document& d) {
 if(d.profiles.size()>MaxProfiles)return false;
 for(const auto& [key,p]:d.profiles)if(!id(key)||key=="default"||!title(p.name)||p.unsupported.size()>MaxBytes)return false;
 for(const auto& [c,key]:d.selected)if(!campaign(c)||!id(key)||(key!="default"&&(!d.profiles.count(key)||!supported(d.profiles.at(key)))))return false;
 return true;
}
// Strict framed UTF-8 native schema. Quoted opaque requirements round-trip
// even when an inactive profile is unsupported. Unknown/truncated input never
// gets replaced with defaults. Counts and total bytes are bounded first.
inline std::string encode(const Document& d) {
 std::ostringstream o;o<<"EIRULEPROFILES 2\n"<<d.profiles.size()<<' '<<d.selected.size()<<'\n';
 for(const auto& [key,p]:d.profiles){o<<std::quoted(key)<<' '<<std::quoted(p.name)<<' '<<std::quoted(p.unsupported)<<' '<<int(p.sandbox.on)<<' '<<p.sandbox.invulnerable<<' '<<p.sandbox.mana<<' '<<p.rules.size()<<'\n';for(const auto& [k,v]:p.rules)o<<std::quoted(k)<<' '<<v<<'\n';}
 for(const auto& [c,key]:d.selected)o<<std::quoted(c)<<' '<<std::quoted(key)<<'\n';return o.str();
}
inline bool decode(const std::string& text,Document& output) {
 if(text.size()>MaxBytes)return false;std::istringstream in(text);std::string magic;int version=0;size_t np=0,ns=0;
 if(!(in>>magic>>version>>np>>ns)||magic!="EIRULEPROFILES"||(version!=1&&version!=2)||np>MaxProfiles||ns>2)return false;
 Document d;
 for(size_t i=0;i<np;++i){std::string key;Profile p;p.rules.clear();size_t nr=0;
  if(!(in>>std::quoted(key)>>std::quoted(p.name)>>std::quoted(p.unsupported)))return false;
  if(version>=2){int on=0;if(!(in>>on>>p.sandbox.invulnerable>>p.sandbox.mana)||on<0||on>1||!sandboxValid({on==1,p.sandbox.invulnerable,p.sandbox.mana}))return false;p.sandbox.on=on==1;}
  if(!(in>>nr)||nr>128||d.profiles.count(key))return false;
  for(size_t j=0;j<nr;++j){std::string k;int v=0;if(!(in>>std::quoted(k)>>v)||!p.rules.emplace(k,v).second)return false;}
  d.profiles.emplace(key,std::move(p));}
 for(size_t i=0;i<ns;++i){std::string c,key;if(!(in>>std::quoted(c)>>std::quoted(key))||!d.selected.emplace(c,key).second)return false;}
 in>>std::ws;if(!in.eof()||!valid(d))return false;output=std::move(d);return true;
}
// AUD-ee94da2: a run carries its sandbox toggles (mod_store.gd snapshot, session.gd save capture), so a save keeps
// the invulnerability and unlimited mana it was played with. A snapshot without them (version 1, older saves) reads
// the profile's current toggles as before.
struct Snapshot {std::string campaign,profile="default";Rules rules=defaults();std::optional<Sandbox> sandbox;};
inline bool valid(const Snapshot& s){return campaign(s.campaign)&&id(s.profile)&&rulesValid(s.rules)&&(!s.sandbox||sandboxValid(*s.sandbox));}
inline std::string encode(const Snapshot& s) {
 std::ostringstream o;o<<"EIRULESNAPSHOT "<<(s.sandbox?2:1)<<' '<<std::quoted(s.campaign)<<' '<<std::quoted(s.profile)<<' '<<s.rules.size()<<'\n';
 for(const auto& [k,v]:s.rules)o<<std::quoted(k)<<' '<<v<<'\n';
 if(s.sandbox)o<<"sandbox "<<int(s.sandbox->on)<<' '<<s.sandbox->invulnerable<<' '<<s.sandbox->mana<<'\n';
 return o.str();
}
inline bool decode(const std::string& text,Snapshot& output) {
 if(text.size()>4096)return false;std::istringstream in(text);std::string magic;int version=0;size_t count=0;Snapshot s;s.rules.clear();
 if(!(in>>magic>>version>>std::quoted(s.campaign)>>std::quoted(s.profile)>>count)||magic!="EIRULESNAPSHOT"||(version!=1&&version!=2)||count!=keys().size())return false;
 for(size_t i=0;i<count;++i){std::string k;int v=0;if(!(in>>std::quoted(k)>>v)||!s.rules.emplace(k,v).second)return false;}
 if(version==2){std::string tag;int on=0;Sandbox b;if(!(in>>tag>>on>>b.invulnerable>>b.mana)||tag!="sandbox"||on<0||on>1)return false;b.on=on==1;s.sandbox=b;}
 in>>std::ws;if(!in.eof()||!valid(s))return false;output=std::move(s);return true;
}
// The sandbox in force: the run's own when it carries one, otherwise the profile's (no run, or an older save).
inline Sandbox runSandbox(const Snapshot* run,const Document& d,const std::string& c) {
 if(run&&run->sandbox)return *run->sandbox;
 const std::string p=run?run->profile:selected(d,c);const auto i=d.profiles.find(p);return i==d.profiles.end()?Sandbox{}:i->second.sandbox;
}
inline bool compatible(const std::string& text,const std::string& c,const std::string& p,Snapshot& out) {
 if(!campaign(c)||!id(p))return false;
 if(text.empty())return p=="default";Snapshot s;if(!decode(text,s)||s.campaign!=c||s.profile!=p)return false;out=std::move(s);return true;
}
inline std::string subdirectory(const std::string& profile) {return id(profile)&&profile!="default"?"mods/"+profile:std::string{};}
// C++20 filesystem uses char8_t; retain UTF-8 bytes without locale conversion.
inline std::string pathUtf8(const std::filesystem::path& path){const auto bytes=path.u8string();return std::string(bytes.begin(),bytes.end());}
using Writer=std::function<bool(const std::filesystem::path&,const std::string&)>;
inline bool atomicWrite(const std::filesystem::path& path,const std::string& text) {
 std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);if(ec)return false;
 auto pending=path;pending+=".pending";
 {std::ofstream f(pending,std::ios::binary|std::ios::trunc);if(!f)return false;f.write(text.data(),std::streamsize(text.size()));f.flush();if(!f){f.close();std::filesystem::remove(pending,ec);return false;}}
 std::filesystem::rename(pending,path,ec);if(ec){std::filesystem::remove(pending,ec);return false;}return true;
}
// Explicit ownership token for profile save seeding. Existing folders are
// never owned or recursively deleted; failure removes only the new ID child.
class OwnedNamespace {
 std::filesystem::path root_,path_;std::string id_;bool owned_=false;
public:
 OwnedNamespace(const std::filesystem::path& root,const std::string& key):root_(root),id_(key) {
  if(!id(key)||key=="default")return;std::error_code ec;
  std::filesystem::create_directories(root_,ec);if(ec)return;
  root_=std::filesystem::weakly_canonical(root_,ec);if(ec)return;path_=root_/key;
  if(std::filesystem::exists(path_,ec)||ec)return;
  owned_=std::filesystem::create_directory(path_,ec)&&!ec;
 }
 OwnedNamespace(const OwnedNamespace&)=delete;OwnedNamespace& operator=(const OwnedNamespace&)=delete;
 ~OwnedNamespace(){if(!owned_)return;std::error_code ec;
  if(path_.filename()==id_&&std::filesystem::weakly_canonical(path_.parent_path(),ec)==root_&&!ec)std::filesystem::remove_all(path_,ec);}
 bool ready()const{return owned_;}const std::filesystem::path& path()const{return path_;}
 void keep(){owned_=false;}
};
class Store {
 std::filesystem::path path_;Document data_;bool ready_=true;Writer writer_;
 bool commit(Document next){if(!ready_||!valid(next))return false;auto bytes=encode(next);if(bytes.size()>MaxBytes||!writer_(path_,bytes))return false;data_=std::move(next);return true;}
public:
 explicit Store(std::filesystem::path path,Writer writer=atomicWrite):path_(std::move(path)),writer_(std::move(writer)) {
  std::error_code ec;if(!std::filesystem::exists(path_,ec)){ready_=!ec;return;}
  auto n=std::filesystem::file_size(path_,ec);if(ec||n>MaxBytes){ready_=false;return;}
  std::ifstream f(path_,std::ios::binary);std::string b(size_t(n),'\0');if(!f||!f.read(b.data(),std::streamsize(n))||!decode(b,data_))ready_=false;
 }
 bool ready()const{return ready_;}const Document& data()const{return data_;}
 bool create(const std::string& key,const std::string& name,const Rules& rules,const std::string& c) {
  return create(key,name,rules,c,Sandbox{});}
 bool create(const std::string& key,const std::string& name,const Rules& rules,const std::string& c,const Sandbox& sandbox) {
  if(!ready_||!id(key)||key=="default"||!title(name)||!rulesValid(rules)||!sandboxValid(sandbox)||!campaign(c)||data_.profiles.count(key))return false;
  auto d=data_;d.profiles[key]={name,rules,{},sandbox};d.selected[c]=key;return commit(std::move(d));}
 // The sandbox page's rules: only on a sandbox profile.
 bool applySandbox(const std::string& key,const Sandbox& sandbox) {
  const auto it=data_.profiles.find(key);if(it==data_.profiles.end()||!it->second.sandbox.on||!sandbox.on||!sandboxValid(sandbox)||!supported(it->second))return false;
  auto d=data_;d.profiles[key].sandbox=sandbox;return commit(std::move(d));}
 bool select(const std::string& c,const std::string& key) {
  if(!campaign(c)||!id(key)||(key!="default"&&(!data_.profiles.count(key)||!supported(data_.profiles.at(key)))))return false;
  auto d=data_;d.selected[c]=key;return commit(std::move(d));}
 bool rename(const std::string& key,const std::string& name) {if(!title(name)||!data_.profiles.count(key))return false;auto d=data_;d.profiles[key].name=name;return commit(std::move(d));}
 bool apply(const std::string& key,const Rules& rules) {if(!rulesValid(rules)||!data_.profiles.count(key)||!supported(data_.profiles.at(key)))return false;auto d=data_;d.profiles[key].rules=rules;return commit(std::move(d));}
 bool erase(const std::string& key) {if(!data_.profiles.count(key))return false;auto d=data_;d.profiles.erase(key);for(auto& [c,p]:d.selected)if(p==key)p="default";return commit(std::move(d));}
};
} // namespace ei::ruleprofiles
