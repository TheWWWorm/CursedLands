#include "EIFormats_astralscript.h"
#include "EIFormats_transitions.h"
#include <cmath>
#include <cstring>
#include <limits>
#include "thirdparty/grisu2/grisu2.h"

namespace ei::astralscript {
namespace {
using script::Node;
using script::Stmt;
#include "thirdparty/grisu2/godot_strtod.inl"
void AstralQuote(std::string& out,const std::string& text) {
    out+='"';
    for(char c:text) {
        switch(c) {
        case '\\':out+="\\\\";break;case '"':out+="\\\"";break;
        case '\b':out+="\\b";break;case '\f':out+="\\f";break;
        case '\n':out+="\\n";break;case '\r':out+="\\r";break;
        case '\t':out+="\\t";break;case '\v':out+="\\v";break;
        default:out+=c;break;
        }
    }
    out+='"';
}
void AstralJson(std::string& out,const Data& value) {
    switch(value.kind) {
    case Data::Null:out+="null";break;
    case Data::Integer:out+=std::to_string(value.integer);break;
    case Data::Real: {
        const double number=value.real;
        if(number==0){out+="0.0";break;}
        if(!std::isfinite(number)){out+=std::isnan(number)?"null":number<0?"-1e99999":"1e99999";break;}
        char buffer[256];char* end=grisu2::to_chars(buffer,number);
        const std::string encoded(buffer,end);out+=encoded;
        if(encoded.find('.')==std::string::npos&&encoded.find('e')==std::string::npos)out+=".0";
        break;
    }
    case Data::String:AstralQuote(out,value.string);break;
    case Data::Array:
        out+='[';for(size_t i=0;i<value.array.size();++i){if(i)out+=',';AstralJson(out,value.array[i]);}out+=']';break;
    case Data::Object: {
        out+='{';bool first=true;
        for(const auto& pair:value.object){if(!first)out+=',';first=false;AstralQuote(out,pair.first);out+=':';AstralJson(out,pair.second);}
        out+='}';break;
    }
    }
}
Data AstralStrings(const std::vector<std::string>& strings) {
    std::vector<Data> out;for(const auto& text:strings)out.push_back(Data::s(text));return Data::a(std::move(out));
}
Data AstralNode(const Node& node,bool& valid) {
    if(node.kind==Node::Num) {
        const double precise=node.hasAstNumber?node.astNumber:double(node.num);
        const float rounded=float(precise);
        // A caller editing gameplay num without updating its source metadata
        // must never retain the old official fingerprint.
        if(node.hasAstNumber&&std::memcmp(&rounded,&node.num,sizeof(float))!=0)valid=false;
        return Data::a({Data::i(0),Data::f(precise)});
    }
    if(node.kind==Node::Str||node.kind==Node::Var)return Data::a({Data::i(node.kind==Node::Str?1:2),Data::s(node.text)});
    std::vector<Data> args;for(const auto& arg:node.args)args.push_back(AstralNode(arg,valid));
    return Data::a({Data::i(3),Data::s(node.text),Data::a(std::move(args))});
}
Data AstralStatements(const std::vector<Stmt>& statements,bool& valid) {
    std::vector<Data> out;
    for(const auto& statement:statements) {
        if(statement.kind==Stmt::Set)out.push_back(Data::a({Data::i(4),Data::s(statement.name),AstralNode(statement.expr,valid)}));
        else if(statement.kind==Stmt::For)out.push_back(Data::a({Data::i(5),Data::s(statement.name),AstralNode(statement.expr,valid),AstralStatements(statement.body,valid)}));
        else {
            std::vector<Data> args;for(const auto& arg:statement.args)args.push_back(AstralNode(arg,valid));
            out.push_back(Data::a({Data::i(6),Data::s(statement.name),Data::a(std::move(args))}));
        }
    }
    return Data::a(std::move(out));
}
const Data* AstralMember(const Data& object,const char* key) {
    if(object.kind!=Data::Object)return nullptr;
    const auto found=object.object.find(key);return found==object.object.end()?nullptr:&found->second;
}
bool AstralReadStrings(const Data& data,std::vector<std::string>& out) {
    if(data.kind!=Data::Array)return false;
    out.clear();for(const auto& item:data.array){if(item.kind!=Data::String)return false;out.push_back(item.string);}return true;
}
bool AstralReadNode(const Data& data,Node& out) {
    if(data.kind!=Data::Array||data.array.size()<2||data.array[0].kind!=Data::Integer)return false;
    const auto tag=data.array[0].integer;const auto& value=data.array[1];
    if(tag==0) {
        if(data.array.size()!=2||(value.kind!=Data::Real&&value.kind!=Data::Integer))return false;
        out.kind=Node::Num;out.astNumber=value.kind==Data::Real?value.real:double(value.integer);out.hasAstNumber=true;out.num=float(out.astNumber);return true;
    }
    if(value.kind!=Data::String)return false;
    out.text=value.string;
    if(tag==1||tag==2){out.kind=tag==1?Node::Str:Node::Var;return data.array.size()==2;}
    if(tag!=3||data.array.size()!=3||data.array[2].kind!=Data::Array)return false;
    out.kind=Node::Call;
    for(const auto& item:data.array[2].array){Node child;if(!AstralReadNode(item,child))return false;out.args.push_back(std::move(child));}
    return true;
}
bool AstralReadStatements(const Data& data,std::vector<Stmt>& out) {
    if(data.kind!=Data::Array)return false;
    out.clear();
    for(const auto& row:data.array) {
        if(row.kind!=Data::Array||row.array.size()<3||row.array[0].kind!=Data::Integer||row.array[1].kind!=Data::String)return false;
        const auto tag=row.array[0].integer;Stmt statement;statement.name=row.array[1].string;
        if(tag==4||tag==5) {
            statement.kind=tag==4?Stmt::Set:Stmt::For;
            if(row.array.size()!=size_t(tag==4?3:4)||!AstralReadNode(row.array[2],statement.expr))return false;
            if(tag==5&&!AstralReadStatements(row.array[3],statement.body))return false;
        } else if(tag==6) {
            statement.kind=Stmt::Call;if(row.array.size()!=3||row.array[2].kind!=Data::Array)return false;
            for(const auto& arg:row.array[2].array){Node node;if(!AstralReadNode(arg,node))return false;statement.args.push_back(std::move(node));}
        } else return false;
        out.push_back(std::move(statement));
    }
    return true;
}
Data* AstralChild(Data& parent,const Data& key) {
    if(parent.kind==Data::Object&&key.kind==Data::String){auto found=parent.object.find(key.string);return found==parent.object.end()?nullptr:&found->second;}
    if(parent.kind==Data::Array&&key.kind==Data::Integer&&key.integer>=0&&uint64_t(key.integer)<parent.array.size())return &parent.array[size_t(key.integer)];
    return nullptr;
}
bool AstralEdit(Data& root,const Edit& edit) {
    if(edit.operation!="splice"&&edit.path.empty())return false;
    Data* parent=&root;
    const size_t limit=edit.operation=="splice"?edit.path.size():edit.path.size()-1;
    for(size_t i=0;i<limit;++i){parent=AstralChild(*parent,edit.path[i]);if(!parent)return false;}
    if(edit.operation=="splice") {
        if(parent->kind!=Data::Array||edit.value.kind!=Data::Array||edit.at>parent->array.size()||edit.remove>parent->array.size()-edit.at)return false;
        auto& array=parent->array;array.erase(array.begin()+edit.at,array.begin()+edit.at+edit.remove);
        array.insert(array.begin()+edit.at,edit.value.array.begin(),edit.value.array.end());return true;
    }
    const auto& key=edit.path.back();
    if(edit.operation=="erase")return parent->kind==Data::Object&&key.kind==Data::String&&parent->object.erase(key.string)==1;
    if(edit.operation!="set")return false;
    if(parent->kind==Data::Object&&key.kind==Data::String){parent->object[key.string]=edit.value;return true;}
    if(Data* child=AstralChild(*parent,key)){*child=edit.value;return true;}
    return false;
}
size_t AstralPosition(const BodyMap& body,size_t position,bool& valid) {
    if(body.positions.empty()){valid=false;return 0;}
    return body.positions[std::min(position,body.positions.size()-1)];
}
#include "EIFormats_astralscript_data.inl"
}

std::string json(const Data& value){std::string out;AstralJson(out,value);return out;}
double parseNumber(const std::string& source){return AstralGodotStrtod(source.c_str());}
std::string digest(const std::string& bytes) {
    const auto hash=transitions::sha256(reinterpret_cast<const uint8_t*>(bytes.data()),bytes.size());
    constexpr char Hex[]="0123456789abcdef";std::string out;out.reserve(64);
    for(auto byte:hash){out+=Hex[byte>>4];out+=Hex[byte&15];}return out;
}
bool portalCellarSources(const std::string& cellarScript, const std::string& portalScript) {
    return digest(cellarScript)=="78ae064ad6e60b696b09c836de9a8837bcfd7a44a7f84a57a7bdbb1551f107d2"
        && digest(portalScript)=="56c682a2d9df4a81d2a18cde60bf59e60c69e6576ee648b7564a3ba084770020";
}
std::optional<Data> snapshot(const script::Program& program) {
    bool valid=program.errors.empty();std::map<std::string,Data> globals,declares,scripts;
    for(const auto& row:program.globals)globals.emplace(row.first,Data::s(row.second));
    for(const auto& row:program.declares)declares.emplace(row.first,AstralStrings(row.second));
    for(const auto& row:program.scripts) {
        std::vector<Data> blocks;
        for(const auto& block:row.second.blocks) {
            std::vector<Data> conditions;for(const auto& node:block.conds)conditions.push_back(AstralNode(node,valid));
            blocks.push_back(Data::o({{"body",AstralStatements(block.body,valid)},{"conds",Data::a(std::move(conditions))}}));
        }
        scripts.emplace(row.first,Data::o({{"blocks",Data::a(std::move(blocks))},{"params",AstralStrings(row.second.params)}}));
    }
    Data result=Data::o({{"declares",Data::o(std::move(declares))},{"globals",Data::o(std::move(globals))},
                        {"scripts",Data::o(std::move(scripts))},{"world",AstralStatements(program.world,valid)}});
    return valid?std::optional<Data>(std::move(result)):std::nullopt;
}
std::optional<std::string> fingerprint(const script::Program& program){const auto value=snapshot(program);return value?std::optional<std::string>(digest(json(*value))):std::nullopt;}
bool restoreProgram(const Data& data,script::Program& output) {
    const auto* globals=AstralMember(data,"globals");const auto* declares=AstralMember(data,"declares");
    const auto* scripts=AstralMember(data,"scripts");const auto* world=AstralMember(data,"world");
    if(!globals||!declares||!scripts||!world||globals->kind!=Data::Object||declares->kind!=Data::Object||scripts->kind!=Data::Object)return false;
    script::Program candidate=output;candidate.globals.clear();candidate.declares.clear();candidate.scripts.clear();
    for(const auto& row:globals->object){if(row.second.kind!=Data::String)return false;candidate.globals.emplace(row.first,row.second.string);}
    for(const auto& row:declares->object)if(!AstralReadStrings(row.second,candidate.declares[row.first]))return false;
    for(const auto& row:scripts->object) {
        const auto* params=AstralMember(row.second,"params");const auto* blocks=AstralMember(row.second,"blocks");
        if(!params||!blocks||blocks->kind!=Data::Array)return false;
        script::ScriptDef def;if(!AstralReadStrings(*params,def.params))return false;
        for(const auto& block:blocks->array) {
            const auto* conditions=AstralMember(block,"conds");const auto* body=AstralMember(block,"body");
            if(!conditions||!body||conditions->kind!=Data::Array)return false;
            script::Block result;for(const auto& item:conditions->array){Node node;if(!AstralReadNode(item,node))return false;result.conds.push_back(std::move(node));}
            if(!AstralReadStatements(*body,result.body))return false;def.blocks.push_back(std::move(result));
        }
        candidate.scripts.emplace(row.first,std::move(def));
    }
    if(!AstralReadStatements(*world,candidate.world))return false;
    output=std::move(candidate);return true;
}
Status apply(script::Program& program,const std::string& zone,const Catalog& catalog) {
    const auto recipe=catalog.scripts.find(zone);if(recipe==catalog.scripts.end())return Status::Unrecognized;
    if(program.officialPatch.recognized)return Status::AlreadyCanonical;
    const auto source=snapshot(program);if(!source)return Status::Rejected;
    const auto hash=digest(json(*source));bool changed=false;
    script::Program result=program;
    if(hash!=recipe->second.canonical) {
        const auto variant=recipe->second.variants.find(hash);if(variant==recipe->second.variants.end())return Status::Unrecognized;
        Data candidate=*source;
        for(const auto& edit:variant->second.edits)if(!AstralEdit(candidate,edit))return Status::Rejected;
        if(digest(json(candidate))!=recipe->second.canonical||!restoreProgram(candidate,result))return Status::Rejected;
        const auto verified=fingerprint(result);if(!verified||*verified!=recipe->second.canonical)return Status::Rejected;
        changed=true;
    }
    result.officialPatch={true,catalog.revision,zone,hash,recipe->second.canonical};program=std::move(result);
    return changed?Status::Applied:Status::AlreadyCanonical;
}
const Catalog& official(){static const Catalog result=AstralScriptMakeCatalog();return result;}
Status apply(script::Program& program,const std::string& zone){return apply(program,zone,official());}

std::optional<script::VM::SavedState> migrate(const script::Program& program,const script::VM::SavedState& saved,const Catalog& catalog) {
    if(!program.officialPatch.recognized||saved.hasLiaPatch)return std::nullopt;
    const auto recipe=catalog.scripts.find(program.officialPatch.zone);if(recipe==catalog.scripts.end())return std::nullopt;
    const auto variant=recipe->second.variants.find(program.officialPatch.source);if(variant==recipe->second.variants.end())return std::nullopt;
    auto out=saved;size_t worlds=0;bool valid=true;
    for(auto& instance:out.instances) {
        if(instance.name=="WorldScript"){const bool root=instance.sourcePresent?instance.source.empty():worlds==0;++worlds;if(!root)continue;}
        const auto script=variant->second.continuations.find(instance.name);if(script==variant->second.continuations.end())continue;
        const int oldBlock=instance.name=="WorldScript"?0:instance.blockIndex;
        const auto mapping=script->second.find(oldBlock);if(mapping==script->second.end())continue;
        if(mapping->second.target<0){instance.killed=true;instance.blockIndex=-1;instance.frames.clear();instance.legacyIndex=0;continue;}
        if(instance.name!="WorldScript")instance.blockIndex=mapping->second.target;
        const BodyMap* body=&mapping->second.body;
        if(instance.frames.empty()){instance.legacyIndex=AstralPosition(*body,instance.legacyIndex.value_or(0),valid);continue;}
        std::vector<script::VM::SavedFrame> frames;
        for(const auto& old:instance.frames) {
            auto frame=old;frame.i=AstralPosition(*body,old.i,valid);frames.push_back(std::move(frame));
            const auto loop=old.i>0?body->loops.find(old.i-1):body->loops.end();if(loop==body->loops.end())break;
            body=&loop->second.second;
        }
        instance.frames=std::move(frames);instance.legacyIndex=instance.frames.empty()?0:instance.frames[0].i;
    }
    return valid?std::optional<script::VM::SavedState>(std::move(out)):std::nullopt;
}
std::optional<script::VM::SavedState> migrate(const script::Program& program,const script::VM::SavedState& saved){return migrate(program,saved,official());}

namespace {
float AstralFlag(script::VM& vm,const std::string& name){const auto found=vm.campaign().find(name);return found==vm.campaign().end()?0.f:found->second;}
void AstralSetFlag(script::VM& vm,const std::string& name,float value) {
    script::VM::Instance temporary;
    vm.eval({Node::Call,0,"GSSetVar",{{Node::Num,0,{},{}},{Node::Str,0,name,{}},{Node::Num,value,{},{}}}},temporary);
}
bool AstralPending(const script::VM& vm,const std::string& name) {
    for(const auto& instance:vm.instancesNow()) {
        if(instance->name==name&&(!instance->killed||!instance->frames.empty()))return true;
        for(const auto& frame:instance->frames)if(frame.body)
            for(size_t i=frame.i;i<frame.body->size();++i)if((*frame.body)[i].kind==Stmt::Call&&(*frame.body)[i].name==name)return true;
    }
    return false;
}
void AstralEnsure(script::VM& vm,const std::string& name){if(!AstralPending(vm,name))vm.spawn(name,{script::Value()});}
void AstralEnable(script::Host* host,int64_t id,bool enabled=true) {
    bool old=false;if(!host||!host->leverEnabled(id,old))return;bool known=true;
    host->call("EnableLever",{script::Value::object(id),script::Value::number(enabled?1.f:0.f)},known);
}
void AstralRearm(script::VM& vm,script::Host* host,const std::string& script,const std::string& briefing,const std::string& quest,const std::vector<int64_t>& ids) {
    if(AstralFlag(vm,briefing)!=2||AstralFlag(vm,quest)>=2)return;
    for(const auto id:ids){bool enabled=true;if(host&&host->leverEnabled(id,enabled)&&!enabled){AstralEnsure(vm,script);return;}}
}
}
void prepare(script::VM& vm,script::Host* host) {
    const auto& patch=vm.program().officialPatch;if(!patch.recognized)return;
    if(patch.zone=="gz32j"&&host&&host->currentParty()=="Jigran1"&&AstralFlag(vm,"b.BSon.brief_318")==2)AstralSetFlag(vm,"b.BSon.brief_318",3);
}
void recover(script::VM& vm,script::Host* host,const script::VM::SavedState& saved) {
    const auto& patch=vm.program().officialPatch;if(!patch.recognized||saved.hasLiaPatch)return;prepare(vm,host);
    const auto& zone=patch.zone;
    if(zone=="gz13g") {
        if(AstralFlag(vm,"start_zone13")==0&&AstralFlag(vm,"q.gz13g.q17g.1")==0)
            for(const auto* name:{"LeverL","LeverF"}){const auto value=vm.globals.find(name);if(value!=vm.globals.end()&&value->second.kind==script::Value::Obj)AstralEnable(host,value->second.obj,false);}
        AstralSetFlag(vm,"start_zone13",std::max(1.f,AstralFlag(vm,"start_zone13")));
        if(AstralFlag(vm,"q.gz13g.q17g.1")>=1&&AstralFlag(vm,"q.gz13g.q17g")<2)
            for(const auto* name:{"VCheck#0#3","VCheck#0#4","VCheck#0#5","VCheck#0#6"})AstralEnsure(vm,name);
    } else if(zone=="gz14g")AstralEnsure(vm,"VCheck#0#6");
    else if(zone=="gz1d2")AstralEnsure(vm,"Barell#4");
    else if(zone=="gz16g") {
        if(AstralFlag(vm,"q.gz16g.q22g.1")>=1&&AstralFlag(vm,"q.gz16g.q22g")<2){AstralEnable(host,4948);if(AstralFlag(vm,"q.gz16g.q22g.2")<2)AstralEnsure(vm,"VCheck#1#3");}
        AstralRearm(vm,host,"VCheck#3#1","b.shava.fq10","q.gz16g.fq10",{4955});
        AstralRearm(vm,host,"VCheck#4#1","b.shava.fq12","q.gz16g.fq12",{3398867,2139693});
    } else if(zone=="gz21k")AstralRearm(vm,host,"VCheck#8#1","b.Haburu.fq16","q.gz21k.fq16",{2016001});
    else if(zone=="gz23k")AstralRearm(vm,host,"VCheck#5#1","b.Haburu.fq15","q.gz23k.fq15",{4216});
    else if(zone=="gz31j") {
        if(AstralFlag(vm,"q.gz31j.q8j.1")>=1&&AstralFlag(vm,"q.gz31j.q8j.2")<2&&AstralFlag(vm,"q.gz31j.q8j")<2)AstralEnsure(vm,"VCheck#3#3");
    } else if(zone=="bz31j") {
        if(AstralFlag(vm,"b.merc2.brief_317")==1&&AstralFlag(vm,"q.gz31j.q6j")!=2)AstralSetFlag(vm,"b.merc2.brief_317",0);
        AstralEnsure(vm,"VCheck#0#9");
    } else if(zone=="bz32j") {
        if(AstralFlag(vm,"b.merc2.brief_317")==2&&AstralFlag(vm,"b.BSon.brief_318")==0)AstralSetFlag(vm,"b.BSon.brief_318",1);
    } else if(zone=="gz32j")AstralEnsure(vm,"VCheck#2#4");
}
}
