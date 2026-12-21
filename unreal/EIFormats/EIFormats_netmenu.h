#pragma once
// The Multiplayer screen's and the co-op session's rules (ui/network_panel.gd,
// game/lan_discovery.gd, game/internet_directory.gd, game/mob_scaling.gd,
// game/coop_permissions.gd, ui/chat_overlay.gd, game/net_status.gd). No engine.
#include "EIFormats_coopcharacter.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ei::netmenu {
constexpr int GamePort=27015,LanPort=27016,MaxPlayers=6,NameMax=24,BookMax=12,AddressMax=256,PasswordMax=32,ChatMax=200;  // NetStatus.CHAT_MAX; the original's edit buffer holds 200 (AUD-49e999b: 120)
// LanDiscovery.EVERY / FORGET_MS / NO_PING.
constexpr int LanEveryMs=500,LanForgetMs=3000,NoPing=9999;
// NetStatus.PROTOCOL's role. Unreal's wire differs from Godot's ENet RPCs, so a
// listed game of the other engine must show "another protocol" and not connect.
// Co-op 1046 carries the cast stage, typed log receipts and self-cast feedback.
constexpr int Protocol=1046;  // 1045: a pose says whether a stick may walk its unit (CL-976). 1044: a guest's character data carries the host unit's current values (CL-971). 1043, 2.2.1: complete effect ledgers through each seat's fog and early effects kept, shared arrivals wait for every player. 1042, 2.2.0: matching gameplay mods and their transfer, and a guest's own trip to the base. 1041, 2.1.0: a guest's hero choice when joining a loaded game and each network-game player's own fog. 1040, 2.0.0: the stable release keeps the previews apart. 1039, experimental.14: one shared path for the panel, strips, trades, copies and talk names (CL-494 to CL-524), chat lines of 200 characters (AUD-49e999b)
enum class Page:uint8_t {Modes,HostCoop,JoinCoop,HostLmp,JoinLmp,HostChess,JoinChess};
inline bool hostPage(Page p){return p==Page::HostCoop||p==Page::HostLmp||p==Page::HostChess;}
inline bool joinPage(Page p){return p==Page::JoinCoop||p==Page::JoinLmp||p==Page::JoinChess;}
inline bool lmpPage(Page p){return p==Page::HostLmp||p==Page::JoinLmp;}
inline bool chessPage(Page p){return p==Page::HostChess||p==Page::JoinChess;}
// A page's game in the LAN and directory lists.
inline const char* pageMode(Page p){return lmpPage(p)?"lmp":chessPage(p)?"autochess":"coop";}

// The UTF-8 code points of s; malformed bytes are dropped.
inline std::u32string decode(const std::string& s) {
    std::u32string out;
    for(size_t i=0;i<s.size();) {
        const unsigned char c=s[i];const int n=c<0x80?0:(c>>5)==6?1:(c>>4)==14?2:(c>>3)==30?3:-1;
        if(n<0 || i+n>=s.size()+(n==0?1:0)){++i;continue;}
        char32_t v=n==0?c:n==1?c&31:n==2?c&15:c&7;bool ok=true;
        for(int k=1;k<=n;++k){const unsigned char t=s[i+k];if((t>>6)!=2){ok=false;break;}v=(v<<6)|(t&63);}
        if(ok)out.push_back(v);
        i+=ok?n+1:1;
    }
    return out;
}
inline std::string encode(const std::u32string& s) {
    std::string out;
    for(char32_t c:s) {
        if(c<0x80)out+=char(c);
        else if(c<0x800){out+=char(0xC0|(c>>6));out+=char(0x80|(c&63));}
        else if(c<0x10000){out+=char(0xE0|(c>>12));out+=char(0x80|((c>>6)&63));out+=char(0x80|(c&63));}
        else {out+=char(0xF0|(c>>18));out+=char(0x80|((c>>12)&63));out+=char(0x80|((c>>6)&63));out+=char(0x80|(c&63));}
    }
    return out;
}
inline std::string strip(const std::string& s) {
    auto b=s.find_first_not_of(" \t\r\n"),e=s.find_last_not_of(" \t\r\n");
    return b==std::string::npos?std::string():s.substr(b,e-b+1);
}
// NetStatus.clean / ArenaOnlineSession.clean_name: stripped, no control
// characters, at most `limit` characters. Empty when nothing is left.
inline std::string clean(const std::string& text,size_t limit) {
    std::u32string out;
    for(char32_t c:decode(strip(text)))if(c>=32 && c!=127)out.push_back(c);
    if(out.size()>limit)out.resize(limit);
    return strip(encode(out));
}
inline std::string cleanName(const std::string& s){return clean(s,NameMax);}
inline std::string cleanChat(const std::string& s){return clean(s,ChatMax);}
// NetStatus.joined_text / gone_text: textslmp's player lines (lmp_player_connected, _disconnected, _kicked, _banned,
// _lost_connection). A kicked or banned player's departure says so to everyone (AUD-826afd6).
enum class PlayerNotice { Joined, Left, Kicked, Banned, Lost };
inline const char* playerNoticeLine(PlayerNotice n){
    switch(n){
    case PlayerNotice::Joined: return "Player %s connected to the game";
    case PlayerNotice::Kicked: return "Player %s has been expelled from the game";
    case PlayerNotice::Banned: return "Player %s is forbidden to join the game";
    case PlayerNotice::Lost: return "Player %s lost connection with the server";
    default: return "Player %s left the game";
    }
}
// NetStatus._relay's flood limit (a remake rule, no original one): a sender's line is relayed only while it has had
// fewer than six accepted lines in the last 4 s. One sender's burst leaves the others' lines alone (AUD-594f826).
struct ChatBudget {
    static constexpr int Lines=6; static constexpr double Window=4.0;
    std::map<int,std::vector<double>> said;
    bool admit(int sender,double now){
        auto& recent=said[sender];
        std::vector<double> keep;for(double t:recent)if(now-t<Window)keep.push_back(t);
        recent=std::move(keep);
        if(int(recent.size())>=Lines)return false;
        recent.push_back(now);return true;
    }
};

struct Address {std::string host;int port=GamePort;bool valid=false;};
// Session.parse_address: host, host:port or [IPv6]:port. A ws:// address needs
// the Godot WebSocket peer; UE's net driver is UDP only.
inline Address parseAddress(const std::string& raw,int defaultPort=GamePort) {
    Address out;out.port=defaultPort;std::string a=strip(raw);
    if(a.empty() || a.size()>AddressMax || a.rfind("ws://",0)==0 || a.rfind("wss://",0)==0)return out;
    auto number=[](const std::string& t,int& v) {
        if(t.empty() || t.size()>5 || t.find_first_not_of("0123456789")!=std::string::npos)return false;
        v=std::stoi(t);return v>=1 && v<=65535;
    };
    if(a[0]=='[') {
        const auto close=a.find(']');if(close==std::string::npos || close<2)return out;
        const std::string rest=a.substr(close+1);out.host=a.substr(1,close-1);
        if(!rest.empty() && (rest[0]!=':' || !number(rest.substr(1),out.port)))return Address{{},defaultPort,false};
    }
    else if(std::count(a.begin(),a.end(),':')==1) {
        const auto colon=a.find(':');out.host=a.substr(0,colon);
        if(!number(a.substr(colon+1),out.port))return Address{{},defaultPort,false};
    }
    else out.host=a;
    if(out.host.empty())return out;
    for(unsigned char c:out.host)if(c<=32 || c=='?' || c=='/' || c=='#' || c=='@')return Address{{},defaultPort,false};
    out.valid=true;return out;
}
// NetworkPanel._remember: the address joined first, at most BookMax, no blanks.
inline void remember(std::vector<std::string>& book,const std::string& raw) {
    const std::string a=strip(raw);if(a.empty() || a=="ws://" || a=="wss://")return;
    book.erase(std::remove(book.begin(),book.end(),a),book.end());
    book.insert(book.begin(),a);
    if(book.size()>size_t(BookMax))book.resize(BookMax);
}

inline bool ipv4(const std::string& ip,int (&out)[4]) {
    size_t at=0;
    for(int i=0;i<4;++i) {
        const size_t end=i<3?ip.find('.',at):ip.size();
        if(end==std::string::npos || end==at || end-at>3)return false;
        int v=0;
        for(size_t k=at;k<end;++k){if(ip[k]<'0' || ip[k]>'9')return false;v=v*10+(ip[k]-'0');}
        if(v>255)return false;
        out[i]=v;at=end+1;
    }
    return true;
}
// LanDiscovery.targets: the limited broadcast, the loopback, each private IPv4
// address's classful broadcast, the address book's hosts.
inline std::vector<std::string> lanTargets(const std::vector<std::string>& locals,const std::vector<std::string>& direct={}) {
    std::vector<std::string> out{"255.255.255.255","127.0.0.1"};
    auto add=[&](const std::string& a){if(!a.empty() && std::find(out.begin(),out.end(),a)==out.end())out.push_back(a);};
    for(const auto& ip:locals) {
        int b[4];
        if(!ipv4(ip,b) || b[0]==127 || (b[0]==169 && b[1]==254))continue;
        const std::string s0=std::to_string(b[0]),s1=std::to_string(b[1]),s2=std::to_string(b[2]);
        if(b[0]<128)add(s0+".255.255.255");else if(b[0]<192)add(s0+"."+s1+".255.255");else if(b[0]<224)add(s0+"."+s1+"."+s2+".255");
    }
    for(const auto& ip:direct)add(ip);
    return out;
}

struct Game {
    std::string name,mode="coop",base,quest,id,ip,address;
    int players=0,max=0,ping=0,protocol=0,port=GamePort;
    bool pw=false,inGame=false,local=false;
    int64_t seen=0;
};
inline std::vector<uint8_t> bytes(const std::string& s){return std::vector<uint8_t>(s.begin(),s.end());}
// Godot's packets are var_to_bytes dictionaries an Unreal host could not
// answer with a joinable game; the wire keeps the scheme under its own tag.
constexpr const char* QueryTag="EIq4";
constexpr const char* AnswerTag="EIa4";
inline std::vector<uint8_t> encodeQuery(int64_t t,int n){return bytes(std::string(QueryTag)+"|"+std::to_string(t)+"|"+std::to_string(n));}
inline std::vector<std::string> fields(const std::string& s) {
    std::vector<std::string> out;size_t at=0;
    for(;;){const auto next=s.find('\x1f',at);out.push_back(s.substr(at,next==std::string::npos?next:next-at));if(next==std::string::npos)break;at=next+1;}
    return out;
}
inline bool decodeQuery(const std::vector<uint8_t>& p,int64_t& t,int& n) {
    if(p.size()<8 || p.size()>512)return false;
    std::string s(p.begin(),p.end());if(s.compare(0,5,std::string(QueryTag)+"|")!=0)return false;
    const auto bar=s.find('|',5);if(bar==std::string::npos)return false;
    const std::string a=s.substr(5,bar-5),b=s.substr(bar+1);
    if(a.empty() || b.empty() || a.size()>18 || b.size()>9 || a.find_first_not_of("0123456789")!=std::string::npos || b.find_first_not_of("0123456789")!=std::string::npos)return false;
    t=std::stoll(a);n=std::stoi(b);return true;
}
inline std::vector<uint8_t> encodeAnswer(const Game& g,int64_t t,int n,const std::string& token) {
    const char sep='\x1f';std::string s=AnswerTag;
    auto put=[&](const std::string& v){s+=sep;s+=v;};
    put(std::to_string(t));put(std::to_string(n));put(token);put(std::to_string(Protocol));put(cleanName(g.name));put(g.mode);put(g.base);put(g.quest);
    put(std::to_string(g.players));put(std::to_string(g.max));put(g.pw?"1":"0");put(g.inGame?"1":"0");put(std::to_string(g.port));
    return bytes(s);
}
// LanDiscovery._hear: the answer of a query this client sent, every value bounded.
inline std::optional<Game> decodeAnswer(const std::vector<uint8_t>& p,const std::string& ip,int64_t now,const std::map<int,int64_t>& sent) {
    if(p.size()<8 || p.size()>2048)return std::nullopt;
    const auto f=fields(std::string(p.begin(),p.end()));
    if(f.size()!=14 || f[0]!=AnswerTag)return std::nullopt;
    auto number=[](const std::string& v,int64_t& out) {
        if(v.empty() || v.size()>18 || v.find_first_not_of("0123456789")!=std::string::npos)return false;
        out=std::stoll(v);return true;
    };
    int64_t t=0,n=0,proto=0,players=0,max=0,port=0;
    if(!number(f[1],t) || !number(f[2],n) || !number(f[4],proto) || !number(f[9],players) || !number(f[10],max) || !number(f[13],port))return std::nullopt;
    if(!sent.count(int(n)) || port<1 || port>65535 || (f[6]!="coop" && f[6]!="lmp" && f[6]!="autochess"))return std::nullopt;
    Game g;g.id=clean(f[3],16);g.protocol=int(proto);g.name=cleanName(f[5]);g.mode=f[6];g.base=clean(f[7],16);g.quest=clean(f[8],32);
    g.players=int(std::min<int64_t>(players,99));g.max=int(std::min<int64_t>(max,99));g.pw=f[11]=="1";g.inGame=f[12]=="1";g.port=int(port);
    g.ping=int(std::clamp<int64_t>(now-t,0,NoPing));g.ip=ip;g.seen=now;g.local=ip.rfind("127.",0)==0;
    g.address=ip.find(':')!=std::string::npos?"["+ip+"]:"+std::to_string(port):ip+":"+std::to_string(port);
    return g;
}
// LanDiscovery.games: one line per host, the address that answered first keeps
// its line and ping; a host silent for FORGET_MS leaves.
class LanList {
    std::map<std::string,Game> games_;
public:
    void hear(const Game& g,int64_t now) {
        const std::string key=!g.id.empty()?g.id:g.address;
        const auto it=games_.find(key);
        if(it!=games_.end() && it->second.ip!=g.ip && now-it->second.seen<LanForgetMs){it->second.seen=now;return;}
        games_[key]=g;games_[key].seen=now;
    }
    void forget(int64_t now){for(auto it=games_.begin();it!=games_.end();)it=now-it->second.seen>LanForgetMs?games_.erase(it):std::next(it);}
    void clear(){games_.clear();}
    std::vector<Game> list(int column=0,bool descending=false,const std::vector<std::string>& bases={"bz1mpg","bz2mpg","bz3mpg","bz4mpg"}) const {
        std::vector<Game> out;for(const auto& p:games_)out.push_back(p.second);
        // NetworkPanel._sort_before: name / players / base number / ping.
        auto base=[&](const Game& g){
            return g.mode=="lmp" ? int(std::find(bases.begin(),bases.end(),g.base)-bases.begin()) : int(bases.size());
        };
        std::sort(out.begin(),out.end(),[&](const Game& a,const Game& b) {
            int order=0;
            if(column==0)order=a.name.compare(b.name);
            else if(column==1)order=a.players-b.players;
            else if(column==2)order=base(a)-base(b);
            else order=a.ping-b.ping;
            if(order==0)return a.address<b.address;
            return descending?order>0:order<0;
        });
        return out;
    }
    const Game* at(const std::string& ip,int port) const {
        for(const auto& p:games_)if(p.second.ip==ip && p.second.port==port)return &p.second;
        return nullptr;
    }
    size_t size() const {return games_.size();}
};

// InternetDirectory.clean_url: http(s) with a host and no credentials, query,
// fragment or control characters. Empty when refused. No built-in service.
inline std::string cleanUrl(const std::string& raw) {
    std::string url=strip(raw);if(!url.empty() && url.back()=='/')url.pop_back();
    if((url.rfind("https://",0)!=0 && url.rfind("http://",0)!=0) || url.size()>256)return {};
    const auto scheme=url.find("://")+3;const auto slash=url.find('/',scheme);
    if((slash==std::string::npos?url.size():slash)==scheme)return {};
    if(url.find_first_of("@?#")!=std::string::npos)return {};
    for(unsigned char c:url)if(c<=32)return {};
    return url;
}
struct DirectoryRecord {std::string address,name,mode,base,quest;double players=0,max=0,protocol=0;bool pw=false;};
// InternetDirectory._game: one listed record, refused when malformed.
inline std::optional<Game> directoryGame(const DirectoryRecord& r) {
    for(double v:{r.players,r.max,r.protocol})if(!(v>=-65535 && v<=65535))return std::nullopt;
    std::string a=strip(r.address);{auto u=decode(a);if(u.size()>size_t(AddressMax)){u.resize(AddressMax);a=encode(u);}}
    if(a.empty() || a.find('@')!=std::string::npos)return std::nullopt;
    const auto scheme=a.find("://");
    if(scheme!=std::string::npos && a.rfind("ws://",0)!=0 && a.rfind("wss://",0)!=0)return std::nullopt;
    for(unsigned char c:a)if(c<=32)return std::nullopt;
    Game g;g.address=a;g.name=cleanName(r.name);g.mode=r.mode=="lmp"?"lmp":r.mode=="autochess"?"autochess":"coop";g.base=clean(r.base,16);g.quest=clean(r.quest,32);
    g.players=std::clamp(int(r.players),0,99);g.max=std::clamp(int(r.max),0,99);g.pw=r.pw;g.protocol=int(r.protocol);
    return g;
}
inline bool canJoin(const Game& g){return g.protocol==Protocol && parseAddress(g.address).valid;}
// network_panel.gd / internet_panel.gd: a list's first shown row after a wheel notch or an arrow, clamped to its items
// (PAR-8c65a74: before, no upper bound, so the list ran on past its end and needed as many notches back).
inline int listTop(int top, int step, int count, int rows){
    const int last = count > rows ? count - rows : 0;
    const int t = top + step;
    return t < 0 ? 0 : t > last ? last : t;
}
// InternetDirectory: one browse and one publication request are current at a time. Replacing or cancelling one
// (a new refresh, publishing turned off, another directory) makes a late reply to the old one stale, so it can
// restore neither the rows nor the lease (Port audit AUD-cde3260; Godot cancels the outstanding HTTPRequest).
struct RequestSlot {
    uint64_t serial=0;
    uint64_t begin(){return ++serial;}
    void cancel(){++serial;}
    bool current(uint64_t ticket)const{return ticket!=0 && ticket==serial;}
};
// InternetDirectory._published: the lease's identifiers.
inline bool hexId(const std::string& s,size_t length) {
    if(s.size()!=length)return false;
    for(char c:s)if(!((c>='0' && c<='9') || (c>='a' && c<='f')))return false;
    return true;
}

// MobScaling.factors: {health, damage} of a unit outside the players' parties.
struct Scale {float health=1,damage=1;};
inline Scale mobScale(int option,int players) {
    static constexpr float Strength[4]={0.f,.25f,.5f,1.f};
    const float s=Strength[std::clamp(option,0,3)];const float extra=float(std::max(players,1)-1);
    return {1.f+s*extra,1.f+.5f*s*extra};
}

// CoopPermissions: masks by the player's name key; the host always has all.
enum Permission:int {PermPause=1,PermSpeed=2,PermSave=4,PermLoad=8,PermAll=15};
// A guest's session commands are its permission bits; LoadLatest is the death notice's and the Esc menu's Load
// (the newest of the quick save and the autosave), under PermLoad (owner decision 2026-11-21, CL-172).
enum GuestCommand:int {GuestLoadLatest=16};
inline int quickCommand(bool save, bool latest) {
    if (save) return PermSave;
    return latest ? int(GuestLoadLatest) : int(PermLoad);
}
inline int commandPermission(int command) {
    switch (command) {
    case PermSave: return PermSave;
    case PermLoad: case GuestLoadLatest: return PermLoad;
    default: return 0;
    }
}
struct Permissions {
    int defaultMask=0;std::map<std::string,int> players;
    bool dedicated=false;
    static Permissions defaults(int guestClock,int guestSaves){Permissions p;p.defaultMask=std::clamp(guestClock,0,3)|(std::clamp(guestSaves,0,3)<<2);return p;}
    static Permissions server(bool pause,bool saves) {
        Permissions p=defaults(pause?1:0,saves?1:0);
        p.dedicated=true;
        return p;
    }
    int mask(int64_t owner,const std::string& key,bool defeated=false) const {
        // A server has no human host with unrestricted saves. After defeat
        // everyone may restore the last good world, nobody may overwrite it.
        if(dedicated) {
            if(owner<0 || (owner!=0 && key.empty()))return 0;
            return defeated?(defaultMask & ~PermSave) | PermLoad:defaultMask;
        }
        if(owner==0)return PermAll;if(key.empty())return 0;
        const auto it=players.find(key);return (it==players.end()?defaultMask:it->second)&PermAll;
    }
    bool allows(int64_t owner,const std::string& key,int permission) const {return (mask(owner,key)&permission)!=0;}
    void set(const std::string& key,int current,int permission,bool on){if(!key.empty())players[key]=on?(current|permission):(current&~permission);}
};

// ChatOverlay: at most 12 lines (the oldest dropped), each gone after 20 s.
constexpr int ChatLines=12,ChatLifeMs=20000;
// The chat rows' left edge in view pixels: the 800x600 frame's x 10, moved right of the unit panel (228 / 720 of the
// view's height), and the wrap width there in frame units: the original's 780 (0x30c), or what is left of the view
// right of that edge with the same 10-unit margin (AUD-3868a0b: rows wrapped at 780 ran off a narrow view).
inline float chatLeft(float viewW,float viewH) {
    const float k=std::min(std::max(viewW,1.0f)/800.0f,std::max(viewH,1.0f)/600.0f);
    return std::max(viewW*0.5f-400.0f*k+10.0f*k,228.0f*viewH/720.0f);
}
inline float chatWrapWidth(float viewW,float viewH) {
    const float k=std::min(std::max(viewW,1.0f)/800.0f,std::max(viewH,1.0f)/600.0f);
    return std::clamp((viewW-chatLeft(viewW,viewH))/k-10.0f,80.0f,780.0f);
}
struct ChatLine {int64_t at=0;std::string text;size_t head=0;int colour=7;};
class ChatLog {
    std::vector<ChatLine> lines_;
public:
    // `rows`: "name: text" already wrapped; `headChars` of it are the name.
    void add(int64_t now,const std::vector<std::string>& rows,size_t headChars,int colour) {
        size_t left=headChars;
        for(const auto& r:rows) {
            lines_.push_back({now,r,std::min(left,decode(r).size()),colour});
            const size_t used=decode(r).size()+1;left=left>used?left-used:0;
        }
        while(lines_.size()>size_t(ChatLines))lines_.erase(lines_.begin());
    }
    void tick(int64_t now){lines_.erase(std::remove_if(lines_.begin(),lines_.end(),[&](const ChatLine& l){return now-l.at>ChatLifeMs;}),lines_.end());}
    void clear(){lines_.clear();}
    const std::vector<ChatLine>& lines() const {return lines_;}
};
// NetStatus.colour: the code's bits are red, green and blue (seat + 1).
inline std::array<float,3> colour(int seat) {
    const int code=seat+1;return {float((code&1)!=0),float((code&2)!=0),float((code&4)!=0)};
}
// Session.COOP_CLASSES.
inline const std::vector<std::string>& coopClasses() {
    const auto& stock = coopcharacter::classes();
    static const std::vector<std::string> classes(stock.begin(),stock.end());
    return classes;
}
// NetworkPanel.open: hero = maxi(0, Session.coop_classes().find(GameData.hero_class)). The saved class is a
// prototype, looked up in the open edition's list, so a class the edition lacks falls back to the first one rather
// than to whatever prototype holds the old index (AUD-891073e).
inline int classIndex(const std::vector<std::string>& choices,const std::string& saved) {
    for (size_t i=0;i<choices.size();++i) if (choices[i]==saved) return int(i);
    return 0;
}
}
