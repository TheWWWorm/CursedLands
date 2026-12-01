#pragma once
#include <array>
#include <cctype>
#include <map>
#include <string>
#include <vector>

namespace ei::arena {
struct Appearance { std::string texture,lookRace,titlePrototype; };
// ArenaAppearance.info/name_prototype. Expansion textures are supplied by the
// immutable ContentView; the logical asset namespace is applied by the host.
// canonical means id == ArenaRules.prototype(family, rank), not merely a family
// tag on a custom/modded prototype.
inline Appearance appearance(const std::string& id,int family=-1,int rank=0,bool canonical=false){
    Appearance a;a.titlePrototype=id;std::string lower=id;for(char& c:lower)c=char(std::tolower(static_cast<unsigned char>(c)));
    static const std::vector<std::pair<std::string,std::string>> palettes{
        {"boarred","boar00"},{"boardark","boar01"},{"wolfgrey","wolf00"},{"wolfwhite","wolf01"},{"tigerred","tiger00"},{"tigerwhite","tiger01"},{"doggrey","dog00"},{"dogred","dog01"},{"goblin","goblin00"},{"dragonbrown","dragon02"},{"dragonblue","dragon01"},{"dragongreen","dragon00"},{"driadsnow","driad01"},{"driadgreen","driad00"},{"driaddark","driad02"},{"succubred","succubus00"},{"succubblue","succubus01"},{"succubgrey","succubus02"},{"bansheedark","banshee01"},{"bansheelight","banshee00"},{"scrabmotherpoisoned","crab02"},{"evileyesimple","beholder02"},{"evileyegreen","beholder01"},{"evileyered","beholder00"},{"unicornwhite","unicorn00"},{"unicornblack","unicorn01"}
    };
    for(const auto& p:palettes)if(lower.rfind(p.first,0)==0){a.texture=p.second;if(p.first.rfind("driad",0)==0&&lower.substr(p.first.size()).find('m')!=std::string::npos)a.texture+='l';break;}
    if(!canonical||rank<0||rank>=3)return a;
    static const std::map<int,std::array<std::string,3>> ranked{
        {0,{"boar00","boar00","boar01"}},{1,{"wolf00","wolf00","wolf01"}},{3,{"bat00","bat02","bat01"}},{4,{"goblin00","goblin00","goblin00l"}},{6,{"skeleton00","skeleton00","skeleton01"}},{7,{"tiger00","tiger00","tiger01"}},{9,{"crab01","crab00","crab02"}},{10,{"lizardman00","lizardman01","lizardman02"}},{11,{"driad00","driad01","driad02"}},{14,{"troll01","troll00","troll02"}},{15,{"ogre00","ogre01","ogre02"}},{16,{"succubus00","succubus01","succubus02"}},{18,{"beholder02","beholder02","beholder01"}},{19,{"banshee00","banshee00","banshee01"}},{20,{"unicorn00","unicorn00","unicorn01"}},{23,{"dragon00","dragon01","dragon02"}},{29,{"driad00l","driad01l","driad02l"}}
    };
    if(auto p=ranked.find(family);p!=ranked.end())a.texture=p->second[rank];
    if(family==15&&rank==2){a.lookRace="OgreHadagan";}
    if(family==22&&rank<2){a.lookRace=rank==0?"Elemental Earth":"Elemental Lava";}
    static const std::map<int,std::array<std::string,3>> names{
        {0,{"","","boardarkf6"}},{1,{"","","wolfwhitef6"}},{3,{"","batlightm7","batdarkm12"}},{7,{"","","tigerwhitef10"}},{11,{"","driadsnowa9","driaddarka11"}},{14,{"trollgreenf10","","trollblackslowf16"}},{15,{"","","ogrehadaganf17"}},{16,{"","succubbluem10","succubgreym13"}},{18,{"","","evileyegreenm17"}},{19,{"bansheelightm5","bansheelightm7",""}},{20,{"","","unicornblackm15"}},{22,{"elementalearthf8","elementallavaf12",""}},{23,{"dragongreenm12","dragonbluem14",""}}
    };
    if(auto p=names.find(family);p!=names.end()&&!p->second[rank].empty()){a.titlePrototype=p->second[rank];}
    return a;
}
// ArenaAppearance.RANK_PALETTES: a colour the Trials give their higher ranks (WikiCut._trials_palette).
inline bool isRankPalette(const std::string& texture){
    for(int family=0;family<64;++family)for(int rank=0;rank<3;++rank)if(appearance("",family,rank,true).texture==texture)return true;
    return false;
}
} // namespace ei::arena
