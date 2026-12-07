#pragma once
#include <cstddef>
#include <cstdint>

namespace rmb::web_update {
// Caller holds the lwIP lock for every access. Packets retain their original
// chains; successful push transfers ownership, rejected push does not.
template<class Packet, std::size_t Slots=16, std::size_t ByteLimit=16384>
class TlsReceiveQueue {
    static_assert(Slots>0 && ByteLimit>0,"receive queue must be bounded and nonempty");
    struct Entry { Packet* packet=nullptr; std::uint16_t bytes=0; };
    Entry entries_[Slots]{};
    std::size_t head_=0,count_=0,retained_=0;
    std::uint16_t offset_=0;
public:
    TlsReceiveQueue()=default;
    TlsReceiveQueue(const TlsReceiveQueue&)=delete;
    TlsReceiveQueue& operator=(const TlsReceiveQueue&)=delete;
    bool push(Packet* packet,std::uint16_t bytes) {
        if(!packet || !bytes || count_==Slots || bytes>ByteLimit-retained_)return false;
        entries_[(head_+count_)%Slots]={packet,bytes};++count_;retained_+=bytes;return true;
    }
    Packet* front() const {return count_?entries_[head_].packet:nullptr;}
    std::uint16_t offset() const {return offset_;}
    std::uint16_t remaining() const {return count_?entries_[head_].bytes-offset_:0;}
    std::size_t retained_bytes() const {return retained_;}
    // Return a fully consumed packet to the caller for exactly one free.
    Packet* consume(std::uint16_t bytes) {
        if(!count_ || bytes>remaining())return nullptr;
        offset_+=bytes;if(offset_!=entries_[head_].bytes)return nullptr;
        auto entry=entries_[head_];entries_[head_]={};
        retained_-=entry.bytes;head_=(head_+1)%Slots;--count_;offset_=0;return entry.packet;
    }
    template<class Free> void clear(Free free_packet) {
        while(front())free_packet(consume(remaining()));
    }
};

// Cooperative burst: at most eight productive polls or eight milliseconds
// between yields. A stalled socket always yields immediately.
class TransferPacer {
    std::uint32_t start_=0;
    unsigned count_=0;
public:
    explicit TransferPacer(std::uint32_t now):start_(now) {}
    bool should_wait(bool progress,std::uint32_t now) {
        if(!progress || ++count_>=8 || now-start_>=8) {
            count_=0;start_=now;return true;
        }
        return false;
    }
};
}
