#pragma once
#include <cstdint>
#include <cmath>
#include <map>
namespace ei::coop {
// Completion is a saved-package receipt, never a transport ACK. Peer identity,
// world and exact final sequence are fixed before departure can complete.
class Departure {
public:
    enum class State { Idle, Waiting, Complete, Failed };
private:
    struct Peer {uint64_t sequence=0,accepted=0;double activity=0;bool saved=false,failed=false;};
    uint64_t epoch_=0;
    double started_=0,timeout_=30;
    std::map<uint64_t,Peer> peers_;
public:
    void begin(uint64_t epoch,double now,double timeout=30) {epoch_=epoch;started_=now;timeout_=timeout;peers_.clear();}
    bool expect(uint64_t peer,uint64_t sequence) {
        if(!epoch_ || !peer || !sequence || peers_.size()>=64 || peers_.count(peer))return false;
        peers_.emplace(peer,Peer{sequence,0,started_});return true;
    }
    bool receipt(uint64_t peer,uint64_t epoch,uint64_t sequence,bool saved) {
        auto it=peers_.find(peer);
        if(epoch!=epoch_ || it==peers_.end() || it->second.sequence!=sequence)return false;
        auto& p=it->second;if(p.saved || p.failed)return false;
        p.saved=saved;p.failed=!saved;return true;
    }
    void progress(uint64_t peer,uint64_t accepted,double now) {
        auto it=peers_.find(peer);if(it==peers_.end() || !std::isfinite(now))return;
        auto& p=it->second;if(accepted>p.accepted){p.accepted=accepted;p.activity=now;}
    }
    void disconnected(uint64_t peer) {auto it=peers_.find(peer);if(it!=peers_.end() && !it->second.saved)it->second.failed=true;}
    State state(double now) const {
        if(!epoch_)return State::Idle;
        bool waiting=false;
        for(const auto& row:peers_){const auto& p=row.second;
            if(p.failed || (!p.saved && (!std::isfinite(now) || now<p.activity || now-p.activity>=timeout_)))return State::Failed;
            waiting|=!p.saved;
        }
        return waiting?State::Waiting:State::Complete;
    }
    uint64_t epoch() const{return epoch_;}
    void reset(){epoch_=0;peers_.clear();}
};
}
