#pragma once
// Exact official LiA AST corrections and continuation migration. Does not
// change the VM's float32 values, original archive files or unrelated mods.
#include "EIScript.h"
#include <optional>

namespace ei::astralscript {
// story_compat.gd _portal_cellar_sources_match: both installed scripts are the inspected originals.
bool portalCellarSources(const std::string& cellarScript, const std::string& portalScript);
struct Data {
    enum Kind { Null, Integer, Real, String, Array, Object } kind=Null;
    int64_t integer=0;
    double real=0;
    std::string string;
    std::vector<Data> array;
    std::map<std::string,Data> object;
    static Data i(int64_t value){Data d;d.kind=Integer;d.integer=value;return d;}
    static Data f(double value){Data d;d.kind=Real;d.real=value;return d;}
    static Data s(std::string value){Data d;d.kind=String;d.string=std::move(value);return d;}
    static Data a(std::vector<Data> value){Data d;d.kind=Array;d.array=std::move(value);return d;}
    static Data o(std::map<std::string,Data> value){Data d;d.kind=Object;d.object=std::move(value);return d;}
};
struct Edit {
    std::string operation;
    std::vector<Data> path;
    Data value;
    size_t at=0, remove=0;
};
struct BodyMap {
    std::vector<size_t> positions;
    // The old For instruction -> corresponding new loop and its body map.
    std::map<size_t,std::pair<size_t,BodyMap>> loops;
};
struct BlockMap { int target=-1; BodyMap body; };
struct Variant {
    std::string edition;
    std::vector<Edit> edits;
    std::map<std::string,std::map<int,BlockMap>> continuations;
};
struct Recipe { std::string canonical; std::map<std::string,Variant> variants; };
struct Catalog { unsigned revision=1; std::map<std::string,Recipe> scripts; };
enum class Status { Unrecognized, AlreadyCanonical, Applied, Rejected };
std::string json(const Data& value);
double parseNumber(const std::string& source);
std::string digest(const std::string& bytes);
std::optional<Data> snapshot(const script::Program& program);
std::optional<std::string> fingerprint(const script::Program& program);
bool restoreProgram(const Data& snapshot,script::Program& output);
Status apply(script::Program& program,const std::string& zone,const Catalog& catalog);
const Catalog& official();
Status apply(script::Program& program,const std::string& zone);
std::optional<script::VM::SavedState> migrate(const script::Program& program,
    const script::VM::SavedState& saved,const Catalog& catalog);
std::optional<script::VM::SavedState> migrate(const script::Program& program,
    const script::VM::SavedState& saved);
void prepare(script::VM& vm,script::Host* host);
void recover(script::VM& vm,script::Host* host,const script::VM::SavedState& saved);
}
