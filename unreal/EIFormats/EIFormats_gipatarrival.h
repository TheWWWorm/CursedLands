#pragma once
// One source-admitted presentation hook from story_coop_effects._gipat_arrival.
// Original IDs, statements, Sleep/quest timing and saved instruction indices stay.
#include "EIScript.h"
#include <algorithm>

namespace ei::gipatarrival {
struct Participant {
    int64_t owner=-1;
    bool controlled=false,humanHero=false,mercenary=false,pet=false,covered=false,alive=false,shown=false;
};
inline bool eligible(const Participant& P) {
    return P.controlled && P.owner>0 && P.humanHero && !P.mercenary && !P.pet && !P.covered && P.alive && P.shown;
}
inline const char* sourceFixture() {
    return R"(
DeclareScript VCheck#0#1(this:object)
Script VCheck#0#1
(if(IsEqual(GSGetVar(0,"q.gz7g.q1g"),1)) then(
 KillScript()
 AddRoundToArea(1,129.5,270,5)
 AddRectToArea(2,204,304,217,318)
 SetCP(GetUnitOfPlayer(0,1),14.4,208,0)
 CreateParticleSource(1,GetX(GetUnitOfPlayer(0,0)),GetY(GetUnitOfPlayer(0,0)),8,1,"teleport")
 CreateParticleSource(2,GetX(GetUnitOfPlayer(0,1)),GetY(GetUnitOfPlayer(0,1)),7.5,1,"teleport")
 Sleep(20)
 GSSetVarMax(0,"q.gz7g.q1g.1",1)
 VCheck#0#2(this)
))
WorldScript(VCheck#0#1(NULL))
)";
}
inline bool sameNode(const script::Node& A,const script::Node& B) {
    if(A.kind!=B.kind || A.text!=B.text || A.args.size()!=B.args.size())return false;
    if(A.kind==script::Node::Num) {
        if((A.hasAstNumber && float(A.astNumber)!=A.num) || (B.hasAstNumber && float(B.astNumber)!=B.num))return false;
        if((A.hasAstNumber?A.astNumber:double(A.num))!=(B.hasAstNumber?B.astNumber:double(B.num)))return false;
    }
    for(size_t I=0;I<A.args.size();++I)if(!sameNode(A.args[I],B.args[I]))return false;
    return true;
}
inline bool sameStatement(const script::Stmt& A,const script::Stmt& B) {
    if(A.kind!=B.kind || A.name!=B.name || !sameNode(A.expr,B.expr) || A.args.size()!=B.args.size() || A.body.size()!=B.body.size())return false;
    for(size_t I=0;I<A.args.size();++I)if(!sameNode(A.args[I],B.args[I]))return false;
    for(size_t I=0;I<A.body.size();++I)if(!sameStatement(A.body[I],B.body[I]))return false;
    return true;
}
inline bool apply(script::Program& Program,std::string_view Zone,bool OfficialAstral) {
    if(Program.gipatArrival || !OfficialAstral || Zone!="gz7g" || !Program.errors.empty())return false;
    // Parsing this fixture has no profile/zone adaptations, so cannot recurse.
    static const script::Program Expected=script::Program::parse(sourceFixture());
    const auto It=Program.scripts.find("VCheck#0#1");
    if(It==Program.scripts.end())return false;
    const auto& Actual=It->second;const auto& Wanted=Expected.scripts.at("VCheck#0#1");
    if(Actual.params!=Wanted.params || Actual.blocks.size()!=1)return false;
    const auto& A=Actual.blocks[0];const auto& B=Wanted.blocks[0];
    if(A.conds.size()!=B.conds.size() || A.body.size()!=B.body.size())return false;
    for(size_t I=0;I<A.conds.size();++I)if(!sameNode(A.conds[I],B.conds[I]))return false;
    for(size_t I=0;I<A.body.size();++I)if(!sameStatement(A.body[I],B.body[I]))return false;
    int Calls=0,Exact=0;
    for(const auto& Statement:Program.world)if(Statement.kind==script::Stmt::Call && Statement.name=="VCheck#0#1")
    {++Calls;if(sameStatement(Statement,Expected.world.at(0)))++Exact;}
    if(Calls!=1 || Exact!=1)return false;
    Program.scripts.at("VCheck#0#1").blocks[0].body[5].name="RemakeGipatArrivalParticles";
    Program.gipatArrival=true;return true;
}
}
