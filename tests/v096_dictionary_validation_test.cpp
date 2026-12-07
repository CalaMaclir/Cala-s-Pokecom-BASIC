#include "kana_dictionary.hpp"
#include "kana_dictionary_test_fixture.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <new>
#include <string>
#include <vector>

namespace {
bool fail_state=false,fail_buffer=false;
struct Input {
    std::vector<unsigned char> bytes;
    std::size_t reads=0,requested=0,fail_after=static_cast<std::size_t>(-1);
    static bool read(void* context,std::uint32_t at,void* output,std::size_t n) {
        auto& self=*static_cast<Input*>(context);++self.reads;self.requested+=n;
        if(self.reads>self.fail_after || at>self.bytes.size() || n>self.bytes.size()-at)return false;
        std::memcpy(output,self.bytes.data()+at,n);return true;
    }
    rmb::kana_dictionary::Reader reader(){return {this,static_cast<std::uint32_t>(bytes.size()),read};}
};
std::uint32_t get32(const std::vector<unsigned char>& data,std::size_t at) {
    const auto* p=data.data()+at;return p[0]|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24;
}
std::uint32_t crc(const std::vector<unsigned char>& data) {
    std::uint32_t sum=0xffffffff;
    for(std::size_t i=0;i<data.size();++i) {
        sum^=i>=48 && i<52?0:data[i];
        for(int bit=0;bit<8;++bit)sum=(sum>>1)^((sum&1)?0xedb88320u:0);
    }
    return sum^0xffffffff;
}
// Build a malformed file with the original standard header+CRC. The SHA
// mismatch must fall through to full semantic validation, never header trust.
void restore_crc(std::vector<unsigned char>& bytes,std::uint32_t expected) {
    const auto baseline=crc(bytes);const auto at=bytes.size()-4;
    std::uint32_t basis[32]{},masks[32]{};
    for(unsigned column=0;column<32;++column) {
        bytes[at+column/8]^=static_cast<unsigned char>(1u<<(column%8));
        auto value=crc(bytes)^baseline;auto mask=std::uint32_t(1)<<column;
        bytes[at+column/8]^=static_cast<unsigned char>(1u<<(column%8));
        for(int bit=31;bit>=0;--bit) if(value&(std::uint32_t(1)<<bit)) {
            if(basis[bit]) {value^=basis[bit];mask^=masks[bit];}
            else {basis[bit]=value;masks[bit]=mask;break;}
        }
    }
    auto wanted=baseline^expected;std::uint32_t patch=0;
    for(int bit=31;bit>=0;--bit)if(wanted&(std::uint32_t(1)<<bit)){assert(basis[bit]);wanted^=basis[bit];patch^=masks[bit];}
    assert(!wanted);
    for(unsigned i=0;i<4;++i)bytes[at+i]^=static_cast<unsigned char>(patch>>(8*i));
    assert(crc(bytes)==expected);
}
struct Observed {bool sha=false,crc=false,structure=false;std::size_t ticks=0;};
rmb::kana_dictionary::ValidationState drain(rmb::kana_dictionary::Validator& validation,Input& input,
                                          rmb::kana_dictionary::ValidationBudget budget,Observed& observed) {
    using namespace rmb::kana_dictionary;
    while(validation.state()==ValidationState::Working) {
        auto p=validation.progress();observed.sha|=p.phase==ValidationPhase::Sha;
        observed.crc|=p.phase==ValidationPhase::Crc;observed.structure|=p.phase==ValidationPhase::Structure;
        const auto reads=input.reads,bytes=input.requested;const auto candidates=p.candidates_checked;
        validation.step(budget);p=validation.progress();
        observed.sha|=p.phase==ValidationPhase::Sha;observed.crc|=p.phase==ValidationPhase::Crc;
        observed.structure|=p.phase==ValidationPhase::Structure;
        assert(input.reads-reads<=std::max<std::uint32_t>(1,budget.reads));
        assert(input.requested-bytes<=std::max<std::uint32_t>(512,budget.bytes));
        assert(p.candidates_checked-candidates<=std::max<std::uint32_t>(1,budget.candidates));
        assert(++observed.ticks<2000000);
    }
    return validation.state();
}
}
void* operator new(std::size_t n,const std::nothrow_t&) noexcept {
    if(fail_state && n==rmb::kana_dictionary::Validator::state_memory_bytes())return nullptr;
    if(fail_buffer && n>=6144 && n<7000)return nullptr;
    try{return ::operator new(n);}catch(...){return nullptr;}
}
int main() {
    using namespace rmb::kana_dictionary;
    std::vector<unsigned char> standard;
    for(const char* path:{"dictionaries/CPB/DICT/SKK_M.CPD","optional-dictionaries/CPB/DICT/SKK_L.CPD"}) {
        std::ifstream f(path,std::ios::binary);assert(f);Input input{{std::istreambuf_iterator<char>(f),{}}};
        if(standard.empty())standard=input.bytes;
        Dictionary dictionary;Validator trusted(dictionary,input.reader());assert(!input.reads);
        Observed observation;const auto clock=std::chrono::steady_clock::now();
        assert(drain(trusted,input,{},observation)==ValidationState::Ready);
        assert(observation.sha && !observation.crc && !observation.structure && trusted.progress().trusted_path);
        assert(input.requested==input.bytes.size()+kHeaderBytes);
        assert(trusted.progress().candidates_checked==0 && dictionary.has_okuri());
        Page page;assert(dictionary.search(input.reader(),"たべる",0,page)==Status::Ready && !std::strcmp(page.text[0],"食べる"));
        std::printf("HOST_ONLY %s SHA one-pass ticks=%zu elapsed_us=%lld dictionary=%zu validator_state=%zu software; hardware NOT_RUN\n",path,observation.ticks,
            static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-clock).count()),sizeof(Dictionary),Validator::state_memory_bytes());
        input.reads=input.requested=0;Validator full(dictionary,input.reader(),ValidationMode::Full);observation={};
        assert(drain(full,input,{},observation)==ValidationState::Ready && observation.crc && observation.structure && !observation.sha);
        assert(!full.progress().trusted_path && full.progress().candidates_checked>10000);
    }
    // A CRC collision cannot grant structural trust: SHA mismatch receives the
    // full parser, which rejects the malformed UTF-8 even with the original CRC.
    Input collision{standard};const auto values=get32(collision.bytes,36),first=get32(collision.bytes,values);
    collision.bytes[values+first]=0xff;restore_crc(collision.bytes,get32(collision.bytes,48));
    Dictionary rejected;Validator collision_check(rejected,collision.reader());Observed observation;
    assert(drain(collision_check,collision,{},observation)==ValidationState::Invalid && observation.sha && observation.crc);
    assert(std::strstr(rejected.error(),"UTF-8") && !collision_check.progress().trusted_path);
    Input standard_fallback{standard};Dictionary fallback_target;fail_buffer=true;
    Validator fallback_hash(fallback_target,standard_fallback.reader());observation={};
    assert(drain(fallback_hash,standard_fallback,{512,1,1},observation)==ValidationState::Ready);
    fail_buffer=false;assert(observation.sha && !observation.crc && fallback_hash.progress().trusted_path);
    assert(standard_fallback.requested==standard.size()+kHeaderBytes);
    for(auto mode:{ValidationMode::AllowTrusted,ValidationMode::Full}) {
        Input changed{standard};
        struct FirstHeader {
            Input* input;unsigned char bytes[kHeaderBytes];
            static bool read(void* context,std::uint32_t at,void* output,std::size_t n) {
                auto& self=*static_cast<FirstHeader*>(context);const bool first=!self.input->reads;
                if(!Input::read(self.input,at,output,n))return false;
                if(first && !at && n==kHeaderBytes)std::memcpy(output,self.bytes,n);
                return true;
            }
        } changing{&changed,{}};
        std::memcpy(changing.bytes,standard.data(),kHeaderBytes);
        auto put=[&](unsigned at,std::uint32_t value){for(unsigned i=0;i<4;++i)changing.bytes[at+i]=static_cast<unsigned char>(value>>(8*i));};
        // Valid region arithmetic, original stored CRC, wrong decoded metadata;
        // every later read returns the original certified file bytes.
        put(16,1);put(24,kIndexBytes);put(28,kHeaderBytes+kIndexBytes);put(32,3);
        put(36,kHeaderBytes+kIndexBytes+3);put(40,standard.size()-kHeaderBytes-kIndexBytes-3);
        Dictionary target;Validator check(target,{&changing,static_cast<std::uint32_t>(standard.size()),FirstHeader::read},mode);observation={};
        assert(drain(check,changed,{},observation)==ValidationState::Invalid);
        assert(std::strstr(target.error(),"CHANGED DURING VALIDATION") && !target.matches(standard.data(),standard.size()));
    }
    // Unknown and exact-only old dictionaries remain the same full-validator
    // route. Tight one-call budgets also progress with buffer allocation failure.
    Input custom{dictionary_test_fixture::build({{"かく",{"角","画"}},{"にほんご",{"日本語"}}})};
    Dictionary legacy;fail_buffer=true;Validator tiny(legacy,custom.reader());observation={};
    assert(drain(tiny,custom,{512,1,1},observation)==ValidationState::Ready && observation.crc && !observation.sha);
    fail_buffer=false;assert(!legacy.has_okuri());Page page;
    assert(legacy.search(custom.reader(),"かく",0,page)==Status::Ready && page.total==2);
    std::vector<std::string> candidates(1000,"漢");
    Input large{dictionary_test_fixture::build({{"あ",candidates}})};Dictionary bounded;
    fail_buffer=true;Validator entries(bounded,large.reader(),ValidationMode::Full);observation={};
    assert(drain(entries,large,{512,1,1},observation)==ValidationState::Ready);
    fail_buffer=false;assert(entries.progress().candidates_checked==1000 && observation.ticks>=1000);
    fail_state=true;Validator no_memory(bounded,large.reader());assert(no_memory.state()==ValidationState::NoMemory);fail_state=false;
    assert(!bounded.matches(large.bytes.data(),large.bytes.size()));
    // Cancel/destruction in every long phase leaves an invalid replacement;
    // later operations start from a fresh state and complete normally.
    for(auto phase:{ValidationPhase::Header,ValidationPhase::Sha,ValidationPhase::Crc,ValidationPhase::Structure}) {
        Input input{standard};Dictionary target;
        {
            Validator cancelled(target,input.reader(),phase==ValidationPhase::Sha?ValidationMode::AllowTrusted:ValidationMode::Full);
            while(cancelled.progress().phase!=phase)assert(cancelled.step({512,1,1})==ValidationState::Working);
            const auto before=input.reads;cancelled.cancel();
            assert(cancelled.state()==ValidationState::Cancelled && cancelled.step()==ValidationState::Cancelled && input.reads==before);
            assert(!target.matches(input.bytes.data(),input.bytes.size()));
        }
        assert(target.validate(input.reader()));
    }
    {
        Input input{standard};Dictionary target;{Validator abandoned(target,input.reader());abandoned.step();}
        assert(!target.matches(input.bytes.data(),input.bytes.size()));assert(target.validate(input.reader()));
    }
    Input unreadable{standard};unreadable.fail_after=2;Dictionary failed;Validator error(failed,unreadable.reader());observation={};
    assert(drain(error,unreadable,{},observation)==ValidationState::Invalid);
    std::puts("Resumable dictionary: trusted/full proof/custom/old/CRC-collision/budgets/cancel/read-failure/allocation PASS");
}
