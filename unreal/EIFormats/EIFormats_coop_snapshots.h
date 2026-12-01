#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <utility>

namespace ei::coop {
// Motion has its own share of the connection, leaving capacity for durable
// state/commands. Accumulated credit is bounded: a hitch cannot cause a burst
// of obsolete samples. Callers charge encoded bytes plus transport allowance.
class MotionBudget {
    double last_ = -1, credit_ = 0;
public:
    static constexpr size_t Burst = 4096;
    static constexpr size_t Header = 128;
    static constexpr size_t Packet = 1200;
    void reset() { last_ = -1; credit_ = 0; }
    bool ready(double now, size_t bytes, double connectionBytesPerSecond) {
        if (!std::isfinite(now) || now < 0 || !std::isfinite(connectionBytesPerSecond) ||
            connectionBytesPerSecond <= 0 || !bytes || bytes > Burst) return false;
        if (last_ < 0) { last_ = now; credit_ = Packet; }
        if (now < last_) return false;
        // The cap is the larger of Burst and 125 ms of this lane: rows are captured when sent, so the credit a
        // slow host frame earns goes out as current poses; a 4 KB cap dropped most of a 100 ms frame's share.
        const double cap = std::max(double(Burst), connectionBytesPerSecond*.6*.125);
        credit_ = std::min(cap, credit_ + (now-last_)*connectionBytesPerSecond*.6);
        last_ = now;
        return credit_ + 1e-6 >= double(bytes);
    }
    void sent(size_t bytes) { credit_ = std::max(0.0, credit_-double(bytes)); }
};

// One transient-traffic policy with reserved lanes: motion cannot consume the
// credit needed to finish a visual document on a slow connection. Total steady
// allowance is 60% (40% motion + 20% visual), leaving room for durable traffic.
class TransientBudget {
    MotionBudget motion_,visual_;
public:
    void reset(){motion_.reset();visual_.reset();}
    bool motionReady(double now,size_t bytes,double rate){return motion_.ready(now,bytes,rate*(2./3));}
    bool visualReady(double now,size_t bytes,double rate){return visual_.ready(now,bytes,rate*(1./3));}
    void motionSent(size_t bytes){motion_.sent(bytes);}
    void visualSent(size_t bytes){visual_.sent(bytes);}
};

// Complete connection allocation: 40% motion, 20% visuals, 32% interactive
// durable state, 8% bulk. Separate credits prevent a checkpoint from occupying
// the interactive lane, and prevent an always-dirty UI from starving saves.
class ReliableBudget {
    MotionBudget interactive_,bulk_;
public:
    void reset(){interactive_.reset();bulk_.reset();}
    bool ready(bool bulk,double now,size_t bytes,double rate) {
        return (bulk?bulk_:interactive_).ready(now,bytes,rate*(bulk?(.08/.6):(.32/.6)));
    }
    void sent(bool bulk,size_t bytes){(bulk?bulk_:interactive_).sent(bytes);}
};

inline bool motionDue(double now, double last, bool hero, bool nearby, bool changed) {
    if (!std::isfinite(now) || now < 0) return false;
    if (last < 0) return true;
    // Idle animation advances locally. Heartbeats repair lost final poses;
    // active changes near the party receive priority over distant activity.
    const double period = hero ? 1./30 : changed ? (nearby ? .05 : .2) : (nearby ? .5 : 2.);
    return now-last+1e-6 >= period;
}

// Periodic durable state is a latest-value stream, not an event history.
// Wait for acceptance before constructing another periodic document. Explicit
// transaction results may publish immediately to preserve state-before-result
// ordering; an older acknowledgement never releases a newer document.
class LatestStateWindow {
    uint64_t epoch_ = 0, serial_ = 0, waiting_ = 0;
public:
    void reset() { epoch_ = serial_ = waiting_ = 0; }
    uint64_t epoch() const { return epoch_; }
    uint64_t waiting() const { return waiting_; }
    bool begin(uint64_t epoch) {
        if (!epoch || epoch < epoch_) return false;
        if (epoch != epoch_) {reset();epoch_ = epoch;}
        return true;
    }
    bool canPublish(bool transaction = false) const {
        return epoch_ && serial_ < uint64_t(INT64_MAX) && (transaction || !waiting_);
    }
    uint64_t published() {
        if (!epoch_ || serial_ == uint64_t(INT64_MAX)) return 0;
        return waiting_ = ++serial_;
    }
    bool acknowledge(uint64_t epoch, uint64_t serial) {
        if (epoch != epoch_ || !serial || serial != waiting_) return false;
        waiting_ = 0;return true;
    }
};
// Replaceable visual documents use bounded unreliable packets. There is only
// one partially transmitted document, never a history of obsolete snapshots.
// A completed cycle is refreshed even when unchanged, repairing a lost stop or
// empty-set packet. Capture is deferred until byte admission is possible.
class VisualSnapshotSend {
    std::vector<uint8_t> bytes_;
    size_t offset_ = 0;
    uint64_t serial_ = 0;
    int64_t revision_ = -1;
    double refresh_ = 0;
public:
    static constexpr size_t Chunk = 960, MaxDocument = 4*1024*1024;
    void reset() { bytes_.clear();offset_=0;serial_=0;revision_=-1;refresh_=0; }
    size_t pending() const { return bytes_.size()-offset_; }
    template<class Capture,class Ready,class Send>
    bool step(double now,int64_t revision,Capture capture,Ready ready,Send send,double refreshPeriod=.5) {
        if(!std::isfinite(now) || now<0 || !std::isfinite(refreshPeriod) || refreshPeriod<=0 || revision<0)return false;
        if(!offset_ && !bytes_.empty() && revision!=revision_)bytes_.clear();
        if(bytes_.empty()) {
            if((revision==revision_ && now<refresh_) || serial_==uint64_t(INT64_MAX) || !ready(Chunk+MotionBudget::Header))return false;
            auto value=capture();
            if(value.empty() || value.size()>MaxDocument)return false;
            bytes_=std::move(value);offset_=0;revision_=revision;++serial_;
        }
        const size_t count=std::min(Chunk,pending());
        if(!ready(count+MotionBudget::Header))return false;
        if(!send(serial_,bytes_.size(),offset_,bytes_.data()+offset_,count))return false;
        offset_+=count;
        if(offset_==bytes_.size()){bytes_.clear();offset_=0;refresh_=now+refreshPeriod;}
        return true;
    }
};

class VisualSnapshotReceive {
    uint64_t epoch_=0,baseline_=0,serial_=0,completed_=0;
    std::vector<uint8_t> bytes_,seen_;
    size_t received_=0;
public:
    void reset() {epoch_=baseline_=serial_=completed_=0;bytes_.clear();seen_.clear();received_=0;}
    size_t pendingBytes() const {return bytes_.size();}
    // Caller checks the current accepted world fence before passing a packet.
    // Output is populated only after every chunk of exactly one document exists.
    bool accept(uint64_t epoch,uint64_t baseline,uint64_t serial,size_t total,size_t offset,
                const uint8_t* data,size_t count,std::vector<uint8_t>& out) {
        out.clear();
        if(!epoch || !baseline || !serial || serial>uint64_t(INT64_MAX) || !total ||
           total>VisualSnapshotSend::MaxDocument || offset>=total || offset%VisualSnapshotSend::Chunk ||
           count!=std::min(VisualSnapshotSend::Chunk,total-offset) || !data)return false;
        if(epoch<epoch_ || (epoch==epoch_ && baseline<baseline_))return false;
        if(epoch!=epoch_ || baseline!=baseline_){reset();epoch_=epoch;baseline_=baseline;}
        if(serial<=completed_ || serial<serial_)return false;
        if(serial!=serial_) {
            serial_=serial;bytes_.assign(total,0);seen_.assign((total+VisualSnapshotSend::Chunk-1)/VisualSnapshotSend::Chunk,0);received_=0;
        }
        if(total!=bytes_.size())return false;
        const size_t index=offset/VisualSnapshotSend::Chunk;
        if(seen_[index])return false;
        std::copy(data,data+count,bytes_.begin()+offset);seen_[index]=1;received_+=count;
        if(received_!=total)return false;
        completed_=serial_;out=std::move(bytes_);bytes_.clear();seen_.clear();received_=0;return true;
    }
};
// One pump per admitted peer. A cycle keeps IDs, never stale poses: the sender
// reads current authority state only when that chunk can actually be queued.
// The retained vector reuses storage; chunks are non-owning slices of its IDs.
class SnapshotPump {
    uint64_t epoch_ = 0;
    double due_ = 0;
    std::vector<uint64_t> ids_;
    size_t cursor_ = 0;
public:
    void reset() { epoch_ = 0; due_ = 0; ids_.clear(); cursor_ = 0; }
    size_t pending() const { return ids_.size() - cursor_; }
    template<class Roster, class Ready, class Send>
    size_t step(uint64_t epoch, double now, Roster roster, Ready ready, Send send,
                double period = .1, size_t rows = 8, size_t maxChunks = 2) {
        return drain(epoch,now,roster,ready,[&](const uint64_t* ids,size_t count) {
            return send(ids,count)?count:size_t(0);
        },period,rows,maxChunks);
    }
    // Variable byte-sized packets may consume only a prefix of a row group.
    // Never advance past an unqueued row; unchanged/deleted rows can explicitly
    // be consumed without a packet. The callback returns the consumed prefix.
    // `offered`: the IDs one send may look through (at least `rows`). A sender that skips IDs not yet due
    // looks past them to fill its packet with `rows` rows; offering only `rows` IDs left a big crowd's
    // packets a third empty, and the frame's few motion calls then carried too few rows.
    template<class Roster, class Ready, class Send>
    size_t drain(uint64_t epoch, double now, Roster roster, Ready ready, Send send,
                double period = .1, size_t rows = 8, size_t maxChunks = 2, size_t offered = 0) {
        if (!epoch || epoch < epoch_ || !std::isfinite(now) || now < 0 ||
            !std::isfinite(period) || period <= 0 || !rows || rows > 8 || !maxChunks) return 0;
        offered = std::max(offered, rows);
        if (epoch != epoch_) { reset(); epoch_ = epoch; }
        if (!pending()) {
            if (now < due_) return 0;
            ids_.clear(); cursor_ = 0;
            roster(ids_);
            due_ = now + period;
        }
        size_t chunks = 0;
        while (pending() && chunks < maxChunks) {
            if (!ready()) break;
            const size_t count = std::min(offered, pending());
            const size_t consumed=send(ids_.data() + cursor_, count);
            if (!consumed || consumed>count) break;
            cursor_ += consumed;
            ++chunks;
        }
        return chunks;
    }
};
} // namespace ei::coop
