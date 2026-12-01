#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <vector>

namespace ei::coop {
// Bound reliable-channel occupancy even when the connection accepts writes but
// acknowledgements stop. Cumulative acknowledgements never grant unsent credit.
class DurableWindow {
    uint64_t epoch_=0,sent_=0,accepted_=0;
public:
    static constexpr uint64_t Capacity=16;
    bool begin(uint64_t epoch) {
        if(!epoch || epoch>uint64_t(INT64_MAX) || epoch<epoch_)return false;
        if(epoch!=epoch_){epoch_=epoch;sent_=accepted_=0;}
        return true;
    }
    bool ready() const {return epoch_ && sent_<uint64_t(INT64_MAX) && sent_-accepted_<Capacity;}
    bool idle() const {return sent_==accepted_;}
    uint64_t accepted() const {return accepted_;}
    uint64_t next() const {return ready()?sent_+1:0;}
    bool sent() {if(!ready())return false;++sent_;return true;}
    bool acknowledge(uint64_t epoch,uint64_t packet) {
        if(epoch!=epoch_ || packet<=accepted_ || packet>sent_)return false;
        accepted_=packet;return true;
    }
};
// Ordered durable messages are packetized before entering Unreal's reliable
// channel. Replaceable state may coalesce only before transmission and never
// across a transaction/event barrier. The caller owns byte and RPC admission.
class OutboundQueue {
public:
    static constexpr size_t Chunk=960, MaxDocument=4*1024*1024;
    static constexpr size_t MaxQueued=8*1024*1024, MaxMessages=128;
    enum class Result { Queued, Replaced, Invalid, Full };
private:
    struct Message {
        uint8_t kind=0;
        uint64_t key=0,serial=0;
        bool replaceable=false;
        size_t offset=0;
        std::vector<uint8_t> bytes;
    };
    std::deque<Message> messages_;
    size_t bytes_=0;
    uint64_t epoch_=0,serial_=0;
public:
    size_t bytes() const {return bytes_;}
    size_t messages() const {return messages_.size();}
    uint64_t epoch() const {return epoch_;}
    bool begin(uint64_t epoch) {
        if(!epoch || epoch>uint64_t(INT64_MAX) || epoch<epoch_)return false;
        if(epoch!=epoch_){messages_.clear();bytes_=0;serial_=0;epoch_=epoch;}
        return true;
    }
    Result enqueue(uint8_t kind,uint64_t key,std::vector<uint8_t> bytes,bool replaceable) {
        if(!epoch_ || bytes.empty() || bytes.size()>MaxDocument)return Result::Invalid;
        if(replaceable)for(auto it=messages_.rbegin();it!=messages_.rend();++it) {
            if(!it->replaceable || it->offset)break;
            if(it->kind!=kind || it->key!=key)continue;
            if(bytes_ - it->bytes.size() + bytes.size()>MaxQueued)return Result::Full;
            bytes_=bytes_ - it->bytes.size() + bytes.size();
            it->bytes=std::move(bytes);return Result::Replaced;
        }
        if(messages_.size()>=MaxMessages || bytes.size()>MaxQueued-bytes_)return Result::Full;
        bytes_+=bytes.size();messages_.push_back({kind,key,0,replaceable,0,std::move(bytes)});
        return Result::Queued;
    }
    template<class Ready,class Send> bool step(Ready ready,Send send) {
        if(messages_.empty())return false;
        auto& message=messages_.front();
        const size_t count=std::min(Chunk,message.bytes.size()-message.offset);
        if(!ready(count))return false;
        if(!message.serial && serial_==uint64_t(INT64_MAX))return false;
        const uint64_t serial=message.serial?message.serial:serial_+1;
        if(!send(epoch_,message.kind,serial,message.bytes.size(),message.offset,
            message.bytes.data()+message.offset,count))return false;
        if(!message.serial){message.serial=serial;serial_=serial;}
        message.offset+=count;
        if(message.offset==message.bytes.size()) {
            bytes_-=message.bytes.size();messages_.pop_front();
        }
        return true;
    }
};

// One ordered reliable channel. Unlike replaceable visuals, a missing durable
// message may never be skipped in favor of a newer serial. The world owner must
// explicitly begin the accepted epoch before any packet can allocate storage.
class OutboundReceive {
public:
    enum class Result { Pending, Complete, Stale, Refused };
private:
    uint64_t epoch_=0,completed_=0;
    uint8_t kind_=0;
    size_t total_=0;
    std::vector<uint8_t> bytes_;
public:
    size_t retained() const {return bytes_.size();}
    bool begin(uint64_t epoch) {
        if(!epoch || epoch>uint64_t(INT64_MAX) || epoch<epoch_)return false;
        if(epoch!=epoch_){epoch_=epoch;completed_=0;total_=0;bytes_.clear();}
        return true;
    }
    Result accept(uint64_t epoch,uint8_t kind,uint64_t serial,size_t total,size_t offset,
        const uint8_t* data,size_t count,uint8_t& outputKind,std::vector<uint8_t>& output) {
        if(!epoch_ || epoch>epoch_)return Result::Refused;
        if(epoch<epoch_)return Result::Stale;
        if(!serial || serial>uint64_t(INT64_MAX))return Result::Refused;
        if(serial<=completed_)return Result::Stale;
        if(serial!=completed_+1 || !total || total>OutboundQueue::MaxDocument || offset>=total
            || !data || count!=std::min(OutboundQueue::Chunk,total-offset)
            || offset%OutboundQueue::Chunk)return Result::Refused;
        if(total_) {
            if(kind!=kind_ || total!=total_)return Result::Refused;
            if(offset<bytes_.size())return Result::Stale;
        }
        if(offset!=bytes_.size())return Result::Refused;
        if(!total_){total_=total;kind_=kind;bytes_.reserve(total);}
        bytes_.insert(bytes_.end(),data,data+count);
        if(bytes_.size()!=total_)return Result::Pending;
        output=std::move(bytes_);outputKind=kind_;completed_=serial;
        bytes_.clear();total_=0;
        return Result::Complete;
    }
};
}
