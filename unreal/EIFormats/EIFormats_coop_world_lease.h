#pragma once
// Loading lifecycle only. No owner, command, simulation or connection policy.
#include <cstdint>
namespace ei::coopworld {
enum class Phase:uint8_t {Lobby,Loading,Loaded,Failed};
class Lease {
    Phase phase_=Phase::Lobby;
    Phase beforeLoading_=Phase::Lobby;
    uint64_t source_=0,target_=0,transaction_=0;
public:
    Phase phase()const{return phase_;}
    Phase sourcePhase()const{return beforeLoading_;}
    bool adopted()const{return target_!=0;}
    bool begin(uint64_t source,uint64_t transaction) {
        if(phase_!=Phase::Lobby || !source || !transaction)return false;
        beforeLoading_=phase_;source_=source;transaction_=transaction;phase_=Phase::Loading;return true;
    }
    // A loaded world hands over to the next zone's (Session.leave_zone).
    bool beginTravel(uint64_t source,uint64_t transaction) {
        if(phase_!=Phase::Loaded || source!=target_ || !source || !transaction)return false;
        beforeLoading_=phase_;source_=source;target_=0;transaction_=transaction;phase_=Phase::Loading;return true;
    }
    bool adopt(uint64_t transaction,uint64_t source,uint64_t target) {
        if(phase_!=Phase::Loading || target_ || transaction!=transaction_ || source!=source_ || !target || target==source)return false;
        target_=target;return true;
    }
    bool complete(uint64_t target) {
        if(phase_!=Phase::Loading || !target_ || target!=target_)return false;
        phase_=Phase::Loaded;return true;
    }
    bool holdSource(uint64_t source)const{return phase_==Phase::Loading && source==source_;}
    bool abort(bool sourceStillActive) {
        if(phase_!=Phase::Loading)return false;
        if(!target_ && sourceStillActive){phase_=beforeLoading_;target_=phase_==Phase::Loaded?source_:0;source_=transaction_=0;return true;}
        phase_=Phase::Failed;return false;
    }
};
}
