#pragma once
#include "kana_dictionary.hpp"
#include "kana_dictionary_blocks.hpp"
#include "sha256.hpp"
#include <algorithm>
#include <cstring>

namespace rmb::kana_dictionary {
// Two owned blocks keep alternating index/key reads from evicting each other.
// No decoded byte is returned until the whole block matches
// its immutable certificate. Cache identity never survives an operation lease.
class BlockReader {
public:
    Reader input{};
    const TrustedBlockDictionary* certificate=nullptr;
    unsigned char* coverage=nullptr;
    bool invalid=false,io_error=false;
    void reset(Reader reader,const TrustedBlockDictionary* known,unsigned char* checked=nullptr) {
        input=reader;certificate=known;coverage=checked;invalid=io_error=false;
        length_=filled_=last_length_=0;at_=0;hash_=Sha256{};
    }
    Reader reader() { return {this,input.size,read}; }
    // Background callers supply 4096 bytes per tick. Partial bytes and their
    // hash are retained only while the service's media/dictionary epochs agree.
    bool step(std::uint32_t block,std::uint32_t budget) {
        if(!certificate || input.size!=certificate->identity->bytes || block>=certificate->blocks || invalid || io_error) return false;
        const auto start=block*kTrustedBlockBytes;
        if(!length_ || at_!=start) {
            if(length_ && filled_==length_) {
                std::memcpy(last_,data_,length_);last_at_=at_;last_length_=length_;
            }
            at_=start;length_=std::min<std::uint32_t>(kTrustedBlockBytes,input.size-start);
            filled_=0;hash_=Sha256{};
        }
        if(filled_==length_) return true;
        const auto take=std::min<std::uint32_t>({4096u,budget,length_-filled_});
        if(!take) return false;
        if(!input.read || !input.read(input.context,start+filled_,data_+filled_,take)) {
            io_error=true;length_=filled_=0;return false;
        }
        hash_.update(data_+filled_,take);filled_+=take;
        if(filled_!=length_) return false;
        unsigned char digest[32];hash_.finish(digest);
        if(std::memcmp(digest,certificate->hashes[block],32)) {
            invalid=true;length_=filled_=0;return false;
        }
        if(coverage) coverage[block/8]|=static_cast<unsigned char>(1u<<(block%8));
        return true;
    }
    static bool read(void* context,std::uint32_t at,void* output,std::size_t n) {
        auto& self=*static_cast<BlockReader*>(context);
        if(!self.certificate || self.input.size!=self.certificate->identity->bytes ||
           at>self.input.size || n>self.input.size-at || self.invalid || self.io_error) return false;
        auto* out=static_cast<unsigned char*>(output);
        while(n) {
            const auto block=at/kTrustedBlockBytes;
            if(block>=self.certificate->blocks) return false;
            if(self.last_length_ && at>=self.last_at_ && at-self.last_at_<self.last_length_) {
                const auto offset=at-self.last_at_;
                const auto take=std::min<std::size_t>(n,self.last_length_-offset);
                std::memcpy(out,self.last_+offset,take);at+=static_cast<std::uint32_t>(take);out+=take;n-=take;
                continue;
            }
            while(!self.step(block,4096)) if(self.invalid || self.io_error) return false;
            const auto offset=at-self.at_;
            const auto take=std::min<std::size_t>(n,self.length_-offset);
            std::memcpy(out,self.data_+offset,take);at+=static_cast<std::uint32_t>(take);out+=take;n-=take;
        }
        return true;
    }
private:
    unsigned char data_[kTrustedBlockBytes]{};
    unsigned char last_[kTrustedBlockBytes]{};
    std::uint32_t last_at_=0,last_length_=0;
    std::uint32_t at_=0,length_=0,filled_=0;
    Sha256 hash_;
};
inline const TrustedBlockDictionary* block_certificate(const unsigned char* header,std::uint32_t bytes) {
    for(const auto& known:trusted_block_dictionaries)
        if(known.identity->bytes==bytes && !std::memcmp(header,known.header,kHeaderBytes)) return &known;
    return nullptr;
}
} // namespace rmb::kana_dictionary
