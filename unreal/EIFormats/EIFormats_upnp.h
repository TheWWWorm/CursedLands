#pragma once
// Router port forwarding rules (game/upnp_port.gd): UPnP IGD text exchange,
// NAT-PMP (RFC 6886) and PCP (RFC 6887) packets. No sockets here.
#include "EIFormats_netmenu.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ei::upnp {
constexpr const char* Description="Evil Islands remake co-op";
// UpnpPort.default_gateway: the routing table's IPv4 rows (addresses as a.b.c.d -> a<<24|b<<16|c<<8|d).
struct Route { uint32_t destination=0,mask=0,gateway=0,metric=0; bool viaGateway=true; };
inline std::string dotted(uint32_t a) {
    return std::to_string(a>>24)+"."+std::to_string((a>>16)&255)+"."+std::to_string((a>>8)&255)+"."+std::to_string(a&255);
}
// The default route (destination and mask 0) through a gateway with the lowest metric; "" when there is none.
inline std::string defaultGateway(const std::vector<Route>& routes) {
    const Route* best=nullptr;
    for(const Route& r:routes)
        if(r.destination==0 && r.mask==0 && r.gateway!=0 && r.viaGateway && (!best || r.metric<best->metric))best=&r;
    return best?dotted(best->gateway):std::string();
}
// /proc/net/route: tab-separated, a header line, little-endian hex addresses, flag 2 = RTF_GATEWAY.
inline std::vector<Route> procRoutes(const std::string& text) {
    std::vector<Route> out;
    size_t at=text.find('\n');
    while(at!=std::string::npos && at+1<text.size()) {
        const size_t end=text.find('\n',at+1);
        const std::string line=text.substr(at+1,end==std::string::npos?std::string::npos:end-at-1);
        at=end;
        std::vector<std::string> c;
        for(size_t i=0;i<line.size();) {
            while(i<line.size() && (line[i]=='\t' || line[i]==' '))++i;
            const size_t j=line.find_first_of("\t ",i);
            if(i<line.size())c.push_back(line.substr(i,j==std::string::npos?std::string::npos:j-i));
            i=j==std::string::npos?line.size():j;
        }
        if(c.size()<8)continue;
        const auto hex=[](const std::string& s){uint32_t v=0;for(char ch:s){v<<=4;v|=uint32_t(ch>='a'?ch-'a'+10:ch>='A'?ch-'A'+10:ch-'0');}return v;};
        const auto host=[](uint32_t le){return (le&255)<<24|((le>>8)&255)<<16|((le>>16)&255)<<8|(le>>24);};
        Route r;
        r.destination=host(hex(c[1]));r.gateway=host(hex(c[2]));r.viaGateway=(hex(c[3])&2)!=0;
        uint32_t m=0;for(char ch:c[6])if(ch>='0' && ch<='9')m=m*10+uint32_t(ch-'0');
        r.metric=m;r.mask=host(hex(c[7]));
        out.push_back(r);
    }
    return out;
}
// UpnpPort.lan_ipv4: the first private IPv4 LAN address, 192.168 first (172.16/12 is often a container bridge),
// then 10/8, then 172.16/12; "" when none.
inline std::string lanIpv4(const std::vector<std::string>& locals) {
    std::string lan;int rank=9;
    for(const std::string& a:locals) {
        int b[4];
        if(!ei::netmenu::ipv4(a,b))continue;
        const int r=b[0]==192 && b[1]==168?0:b[0]==10?1:b[0]==172 && b[1]>=16 && b[1]<=31?2:9;
        if(r<rank){rank=r;lan=a;}
    }
    return lan;
}
// default_gateway's fallback: the LAN address with .1.
inline std::string fallbackGateway(const std::vector<std::string>& locals) {
    const std::string lan=lanIpv4(locals);
    const size_t dot=lan.rfind('.');
    return dot==std::string::npos?std::string():lan.substr(0,dot)+".1";
}
// UpnpPort._local_ip_for: this computer's address in the gateway's /24, else the LAN one, else 127.0.0.1.
inline std::string localFor(const std::string& gateway,const std::vector<std::string>& locals) {
    const size_t dot=gateway.rfind('.');
    if(dot!=std::string::npos) {
        const std::string net=gateway.substr(0,dot+1);
        for(const std::string& a:locals) {
            int b[4];
            if(ei::netmenu::ipv4(a,b) && a.rfind(net,0)==0)return a;
        }
    }
    const std::string lan=lanIpv4(locals);
    return lan.empty()?std::string("127.0.0.1"):lan;
}
constexpr int PmpPort=5351,Lifetime=7200;
inline std::string search() {
    return "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
}
inline std::string lower(std::string s){for(char& c:s)if(c>='A' && c<='Z')c=char(c+32);return s;}
// The LOCATION header of an SSDP answer ("" none).
inline std::string location(const std::string& answer) {
    const std::string low=lower(answer);size_t at=low.find("location:");
    if(at==std::string::npos || (at>0 && low[at-1]!='\n'))return {};
    at+=9;size_t end=answer.find_first_of("\r\n",at);if(end==std::string::npos)end=answer.size();
    while(at<end && (answer[at]==' ' || answer[at]=='\t'))++at;
    return answer.substr(at,end-at);
}
struct Control {std::string url,service;bool valid()const{return !url.empty() && !service.empty();}};
inline std::string tagged(const std::string& xml,const std::string& tag,size_t from=0) {
    const std::string open="<"+tag+">",close="</"+tag+">";
    const size_t a=xml.find(open,from);if(a==std::string::npos)return {};
    const size_t b=xml.find(close,a);return b==std::string::npos?std::string():xml.substr(a+open.size(),b-a-open.size());
}
// The first WANIPConnection / WANPPPConnection service's control URL, resolved
// against the description's address.
inline Control control(const std::string& xml,const std::string& descriptionUrl) {
    for(const char* kind:{"urn:schemas-upnp-org:service:WANIPConnection:","urn:schemas-upnp-org:service:WANPPPConnection:"}) {
        const size_t at=xml.find(kind);if(at==std::string::npos)continue;
        const std::string service=tagged(xml.substr(at>16?at-16:0),"serviceType");
        std::string url=tagged(xml,"controlURL",at);
        if(service.empty() || url.empty())continue;
        if(url.rfind("http://",0)!=0) {
            const size_t scheme=descriptionUrl.find("://");if(scheme==std::string::npos)continue;
            const size_t slash=descriptionUrl.find('/',scheme+3);
            url=descriptionUrl.substr(0,slash)+(url[0]=='/'?"":"/")+url;
        }
        return {url,service};
    }
    return {};
}
inline std::string soapBody(const std::string& service,const std::string& action,const std::string& arguments) {
    return "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:"+
        action+" xmlns:u=\""+service+"\">"+arguments+"</u:"+action+"></s:Body></s:Envelope>\r\n";
}
inline std::string mapArguments(int port,const std::string& client) {
    const std::string p=std::to_string(port);
    return "<NewRemoteHost></NewRemoteHost><NewExternalPort>"+p+"</NewExternalPort><NewProtocol>UDP</NewProtocol><NewInternalPort>"+p+
        "</NewInternalPort><NewInternalClient>"+client+"</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>"+Description+"</NewPortMappingDescription><NewLeaseDuration>0</NewLeaseDuration>";
}
inline std::string removeArguments(int port) {
    return "<NewRemoteHost></NewRemoteHost><NewExternalPort>"+std::to_string(port)+"</NewExternalPort><NewProtocol>UDP</NewProtocol>";
}
// UpnpPort.public_address: not private, carrier NAT, loopback or link local.
// upnp_port.gd _why: the UPnP error code of a refused SOAP action (<errorCode>), 0 when there is none.
inline int soapErrorCode(const std::string& body) {
    const std::string c=tagged(body,"errorCode");
    int v=0; bool any=false;
    for(char ch:c){ if(ch>='0' && ch<='9'){v=v*10+(ch-'0');any=true;} else if(ch!=' ' && ch!='\t' && ch!='\r' && ch!='\n') return 0; }
    return any?v:0;
}
// The English key naming a refusal (the caller translates it), or nullptr for an unknown code ("error %d").
inline const char* refusalKey(int code) {
    switch(code){
    case 718: return "the port is mapped to another computer";  // ConflictInMappingEntry
    case 606: return "not authorised";                          // Action not authorized
    case 501: return "action failed";
    case 729: return "conflict";                                // ConflictWithOtherMechanisms
    default: return nullptr;
    }
}
inline bool publicAddress(const std::string& ip) {
    int v[4];if(!netmenu::ipv4(ip,v))return false;
    const int a=v[0],b=v[1];
    return a>0 && a<224 && a!=10 && a!=127 && !(a==100 && b>=64 && b<=127) && !(a==169 && b==254) && !(a==172 && b>=16 && b<=31) && !(a==192 && b==168);
}
// RFC 6886.
inline std::vector<uint8_t> pmpExternal(){return {0,0};}
inline std::vector<uint8_t> pmpMap(int port,int lifetime) {
    const int ext=lifetime>0?port:0;
    return {0,1,0,0,uint8_t(port>>8),uint8_t(port),uint8_t(ext>>8),uint8_t(ext),uint8_t(lifetime>>24),uint8_t(lifetime>>16),uint8_t(lifetime>>8),uint8_t(lifetime)};
}
inline bool pmpExternalAnswer(const std::vector<uint8_t>& p,std::string& ip) {
    if(p.size()<12 || p[1]!=128 || p[2] || p[3])return false;
    ip=std::to_string(p[8])+"."+std::to_string(p[9])+"."+std::to_string(p[10])+"."+std::to_string(p[11]);return true;
}
inline bool pmpMapAnswer(const std::vector<uint8_t>& p,int& external) {
    // Version 0 only: a PCP answer (version 2) has the same opcode byte (AUD-e9453db).
    if(p.size()<16 || p[0]!=0 || p[1]!=129 || p[2] || p[3])return false;
    external=(p[10]<<8)|p[11];return true;
}
// RFC 6887: a 60 byte MAP request for UDP.
inline std::vector<uint8_t> pcpMap(int port,int lifetime,const std::array<uint8_t,4>& client,const std::array<uint8_t,12>& nonce) {
    std::vector<uint8_t> b{2,1,0,0,uint8_t(lifetime>>24),uint8_t(lifetime>>16),uint8_t(lifetime>>8),uint8_t(lifetime)};
    auto mapped=[&](const std::array<uint8_t,4>& v4){for(int i=0;i<10;++i)b.push_back(0);b.push_back(0xff);b.push_back(0xff);for(uint8_t v:v4)b.push_back(v);};
    mapped(client);for(uint8_t v:nonce)b.push_back(v);
    b.push_back(17);b.push_back(0);b.push_back(0);b.push_back(0);
    b.push_back(uint8_t(port>>8));b.push_back(uint8_t(port));
    const int ext=lifetime>0?port:0;b.push_back(uint8_t(ext>>8));b.push_back(uint8_t(ext));
    mapped({0,0,0,0});
    return b;
}
// The router lease a mapping answer created, and its removal: a lifetime-0 PCP MAP with the same client and nonce
// for a PCP lease (RFC 6887 15), else a NAT-PMP one (RFC 6886 3.4). UpnpPort keeps the protocol and nonce (AUD-e9453db).
struct RouterLease { bool pcp=false; std::array<uint8_t,4> client{}; std::array<uint8_t,12> nonce{}; };
inline std::vector<uint8_t> leaseRemoval(const RouterLease& lease,int port) {
    return lease.pcp ? pcpMap(port,0,lease.client,lease.nonce) : pmpMap(port,0);
}
inline bool pcpAnswer(const std::vector<uint8_t>& p,int& external,std::string& ip) {
    if(p.size()<60 || p[0]!=2 || p[1]!=0x81 || p[3]!=0)return false;
    external=(p[42]<<8)|p[43];
    bool v4=true;for(int i=0;i<10;++i)v4=v4 && p[44+i]==0;
    if(v4 && p[54]==0xff && p[55]==0xff)ip=std::to_string(p[56])+"."+std::to_string(p[57])+"."+std::to_string(p[58])+"."+std::to_string(p[59]);
    return true;
}
}
