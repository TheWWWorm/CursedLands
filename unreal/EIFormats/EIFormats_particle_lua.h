#pragma once
#include "EIFormats_particle_data.h"
#include "EIFormats_missionlua.h"

namespace ei::effectdata {

// Calls back into EIFormats. The Unreal VM module cannot link against the game module.
struct HookAccess {
    decltype(&State::SetValue) setValue = &State::SetValue;
    decltype(&State::SetVector) setVector = &State::SetVector;
    decltype(&State::SetEnum) setEnum = &State::SetEnum;
    decltype(&State::SetList) setList = &State::SetList;
    decltype(&State::Fire) fire = &State::Fire;
    decltype(&Record::FindInput) findInput = &Record::FindInput;
    decltype(&FindSourceValue) findSource = &FindSourceValue;
    decltype(&IsaacRandom::Next) next = &IsaacRandom::Next;
};

// One runtime per presenting client. Sources share the per-tick particle
// budget and a script's closures, each with its own source table.
class EI_MISSION_API CosmeticLua {
public:
    explicit CosmeticLua(missionlua::Diagnostic report, HookAccess access = {});
    ~CosmeticLua();
    CosmeticLua(const CosmeticLua&) = delete;
    CosmeticLua& operator=(const CosmeticLua&) = delete;
    bool Load(const std::string& file, const std::string& text);
    std::unique_ptr<Hooks> Attach(const std::string& file);
    void NewTick();
    int BudgetLeft() const;

private:
    struct Vm;
    std::shared_ptr<Vm> vm;
};

} // namespace ei::effectdata
