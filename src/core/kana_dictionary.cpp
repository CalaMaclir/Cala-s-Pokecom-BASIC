#include "kana_dictionary.hpp"
#include "utf8.hpp"
#include "sha256.hpp"
#include "kana_dictionary_trusted.hpp"
#include <algorithm>
#include <cstring>
#include <new>

namespace rmb::kana_dictionary {
namespace {
std::uint16_t u16(const unsigned char* p) { return p[0]|std::uint16_t(p[1])<<8; }
std::uint32_t u32(const unsigned char* p) { return p[0]|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24; }
// The same IEEE CRC32 polynomial as CPBDICT v1. A 64-byte read-only table
// replaces eight conditional bit steps with two nibble updates per byte.
constexpr std::uint32_t crc_nibbles[]={
    0x00000000u,0x1db71064u,0x3b6e20c8u,0x26d930acu,
    0x76dc4190u,0x6b6b51f4u,0x4db26158u,0x5005713cu,
    0xedb88320u,0xf00f9344u,0xd6d6a3e8u,0xcb61b38cu,
    0x9b64c2b0u,0x86d3d2d4u,0xa00ae278u,0xbdbdf21cu};
bool read(Reader r,std::uint32_t at,void* out,std::size_t n) {
    return r.read && at<=r.size && n<=r.size-at && r.read(r.context,at,out,n);
}
// Validation alternates three forward-only streams (index, key and value).
// These temporary windows reduce SD seeks without retaining any dictionary
// data after validation. Allocation failure keeps the same full checks using
// the underlying reader and its small service windows.
struct ValidationReader {
    Reader input;
    std::uint32_t keys,values,limit=2048;
    struct Block { std::uint32_t at=0,length=0;unsigned char data[2048]; } blocks[3];
    ValidationReader(Reader reader,std::uint32_t key_at,std::uint32_t value_at)
        : input(reader),keys(key_at),values(value_at) {}
    static std::uint32_t limit_for(const ValidationReader& self) { return self.limit; }
    static bool read(void* context,std::uint32_t at,void* out,std::size_t n) {
        auto& self=*static_cast<ValidationReader*>(context);
        if(at>self.input.size || n>self.input.size-at) return false;
        auto& block=self.blocks[at<self.keys?0:at<self.values?1:2];
        if(n>sizeof(block.data)) return kana_dictionary::read(self.input,at,out,n);
        if(!block.length || at<block.at || at-block.at>block.length || n>block.length-(at-block.at)) {
            block.at=at;block.length=std::min<std::uint32_t>(limit_for(self),self.input.size-at);
            if(!kana_dictionary::read(self.input,at,block.data,block.length)) { block.length=0;return false; }
        }
        std::memcpy(out,block.data+at-block.at,n);return true;
    }
};
bool text(const char* p,std::size_t n) {
    if(!n || !utf8::valid(p,n)) return false;
    for(std::size_t i=0;i<n;++i) if(static_cast<unsigned char>(p[i])<32 || p[i]==127) return false;
    return true;
}
// SKK uses kana-derived prefixes, independent of shi/si, chi/ti, fu/hu
// and ji/zi spellings. Alternate keys in shared dictionaries are searched in
// this order after the canonical key, with finished-string deduplication.
std::size_t prefixes(const char* suffix,std::size_t length,char output[kMaximumPrefixes]) {
    if(!length) return 0;
    const auto cp=utf8::decode(suffix,length).codepoint;
    char canonical=0,alternate=0;
    switch(cp) {
    case 0x3041:case 0x3043:case 0x3045:case 0x3047:case 0x3049:
    case 0x3083:case 0x3085:case 0x3087:case 0x308e:case 0x3095:case 0x3096:
        canonical='x';alternate='l';break;
    case 0x3042:canonical='a';break;case 0x3044:canonical='i';break;
    case 0x3046:canonical='u';break;case 0x3048:canonical='e';break;case 0x304a:canonical='o';break;
    case 0x304b:case 0x304d:case 0x304f:case 0x3051:case 0x3053:canonical='k';break;
    case 0x304c:case 0x304e:case 0x3050:case 0x3052:case 0x3054:canonical='g';break;
    case 0x3055:case 0x3057:case 0x3059:case 0x305b:case 0x305d:canonical='s';break;
    case 0x3056:case 0x305a:case 0x305c:case 0x305e:canonical='z';break;
    case 0x3058:canonical='z';alternate='j';break;
    case 0x305f:case 0x3064:case 0x3066:case 0x3068:canonical='t';break;
    case 0x3061:canonical='t';alternate='c';break;
    case 0x3060:case 0x3062:case 0x3065:case 0x3067:case 0x3069:canonical='d';break;
    case 0x3063: {
        // Geminate okuri keys include the following consonant and the shared
        // dictionary's c/t spellings. Never take the user's raw first byte.
        const auto next=utf8::next(suffix,length,0);
        char following[kMaximumPrefixes]{};
        const auto n=next<length && utf8::decode(suffix+next,length-next).codepoint!=0x3063
            ? prefixes(suffix+next,length-next,following) : 0;
        output[0]=n?following[0]:'t';
        std::size_t count=1;
        for(char c:{'t','c'}) {
            bool exists=false;for(std::size_t i=0;i<count;++i) exists|=output[i]==c;
            if(!exists) output[count++]=c;
        }
        return count;
    }
    case 0x306a:case 0x306b:case 0x306c:case 0x306d:case 0x306e:case 0x3093:canonical='n';break;
    case 0x306f:case 0x3072:case 0x3078:case 0x307b:canonical='h';break;
    case 0x3075:canonical='h';alternate='f';break;
    case 0x3070:case 0x3073:case 0x3076:case 0x3079:case 0x307c:canonical='b';break;
    case 0x3071:case 0x3074:case 0x3077:case 0x307a:case 0x307d:canonical='p';break;
    case 0x307e:case 0x307f:case 0x3080:case 0x3081:case 0x3082:canonical='m';break;
    case 0x3084:case 0x3086:case 0x3088:canonical='y';break;
    case 0x3089:case 0x308a:case 0x308b:case 0x308c:case 0x308d:canonical='r';break;
    case 0x308f:case 0x3090:case 0x3091:case 0x3092:canonical='w';break;
    case 0x3094:canonical='v';break;
    default:return 0;
    }
    output[0]=canonical;if(alternate) output[1]=alternate;
    return alternate?2:1;
}
std::uint32_t hash_text(const char* text) {
    std::uint32_t hash=2166136261u;
    for(;*text;++text) { hash^=static_cast<unsigned char>(*text);hash*=16777619u; }
    return hash;
}
}
struct Dictionary::Query {
    struct Source { Record record;std::uint16_t suffix=0; };
    struct Candidate { std::uint32_t hash=0;std::uint16_t source=0,index=0; };
    static_assert(sizeof(Candidate)==8,"bounded metadata contract");
    char reading[kReadingBytes+1]{};
    std::unique_ptr<Source[]> sources;
    std::unique_ptr<Candidate[]> candidates;
    std::size_t source_count=0,count=0,source_capacity=0,candidate_capacity=0;
    Page staging;
};
Dictionary::Dictionary()=default;
Dictionary::~Dictionary()=default;
Dictionary::Dictionary(Dictionary&&) noexcept=default;
Dictionary& Dictionary::operator=(Dictionary&&) noexcept=default;
void Dictionary::invalidate() { valid_=false;query_.reset(); }
std::size_t Dictionary::query_memory_bytes() const {
    return query_ ? sizeof(Query)+query_->source_capacity*sizeof(Query::Source)+query_->candidate_capacity*sizeof(Query::Candidate) : 0;
}
std::size_t Dictionary::maximum_query_memory_bytes() {
    return sizeof(Query)+kMaximumSources*sizeof(Query::Source)+kMaximumQueryCandidates*sizeof(Query::Candidate);
}
bool Dictionary::matches(const unsigned char* h,std::uint32_t size) const {
    return valid_ && size==size_ && !std::memcmp(h,header_,kHeaderBytes);
}
bool Dictionary::record(Reader r,std::uint32_t index,Record& out) {
    unsigned char e[kIndexBytes];
    if(index>=count_ || !read(r,kHeaderBytes+index*kIndexBytes,e,sizeof(e))) { error_="INDEX READ ERROR";return false; }
    out={u32(e),u32(e+8),u32(e+12),u16(e+4),u16(e+6)};
    if(u32(e+16) || !out.length || out.length>kReadingBytes || !out.count ||
       out.key>key_size_ || out.length>key_size_-out.key || out.at>value_size_ || out.bytes>value_size_-out.at ||
       std::uint32_t(out.count+1)*4>out.bytes) { error_="INVALID DICTIONARY RECORD";return false; }
    return true;
}
bool Dictionary::key(Reader r,const Record& rec) {
    if(!read(r,keys_+rec.key,key_,rec.length)) { error_="READING READ ERROR";return false; }
    key_[rec.length]=0;
    if(!text(key_,rec.length)) { error_="INVALID UTF-8 READING";return false; }
    return true;
}
bool Dictionary::valid_bounds(const Record& rec,std::uint32_t index,std::uint32_t a,std::uint32_t b) {
    const auto table=std::uint32_t(rec.count+1)*4;
    if(a<table || a>=b || b>rec.bytes || b-a>kCandidateBytes ||
       (!index && a!=table) || (index+1==rec.count && b!=rec.bytes)) { error_="INVALID CANDIDATE BOUNDS";return false; }
    return true;
}
bool Dictionary::candidate_bounds(Reader r,const Record& rec,std::uint32_t index,std::uint32_t& a,std::uint32_t& b) {
    unsigned char bounds[8];
    if(index>=rec.count || !read(r,values_+rec.at+index*4,bounds,8)) { error_="CANDIDATE INDEX READ ERROR";return false; }
    a=u32(bounds);b=u32(bounds+4);return valid_bounds(rec,index,a,b);
}
bool Dictionary::candidate(Reader r,const Record& rec,std::uint32_t index,char* output) {
    std::uint32_t a=0,b=0;
    if(!candidate_bounds(r,rec,index,a,b)) return false;
    if(!read(r,values_+rec.at+a,output,b-a)) { error_="CANDIDATE READ ERROR";return false; }
    output[b-a]=0;
    if(!text(output,b-a)) { error_="INVALID UTF-8 CANDIDATE";return false; }
    return true;
}
bool Dictionary::read_header(Reader reader) {
    auto bad=[this](const char* message) { error_=message;return false; };
    if(reader.size<kHeaderBytes || reader.size>kMaximumFileBytes) return bad("BAD DICTIONARY SIZE");
    if(!read(reader,0,header_,sizeof(header_))) return bad("HEADER READ ERROR");
    const auto* h=header_;
    if(std::memcmp(h,"CPBDICT\0",8) || u16(h+8)!=1 || u16(h+10)!=kHeaderBytes || u32(h+12)!=0x12345678)
        return bad("BAD DICTIONARY MAGIC / VERSION / ENDIAN");
    count_=u32(h+16);keys_=u32(h+28);key_size_=u32(h+32);values_=u32(h+36);value_size_=u32(h+40);size_=u32(h+44);
    if(!count_ || count_>262144 || u32(h+20)!=kHeaderBytes || u32(h+24)!=count_*kIndexBytes ||
       keys_!=kHeaderBytes+count_*kIndexBytes || keys_>reader.size || key_size_>reader.size-keys_ ||
       values_!=keys_+key_size_ || values_>reader.size || value_size_!=reader.size-values_ || size_!=reader.size ||
       u16(h+52)!=kReadingBytes || u16(h+54)!=kCandidateBytes) return bad("BAD DICTIONARY REGIONS");
    for(int i=56;i<64;++i) if(h[i]) return bad("BAD DICTIONARY RESERVED BYTES");
    return true;
}
void Dictionary::discard_query() { query_.reset(); }
bool Dictionary::open_verified(Reader reader,const TrustedDictionary& known) {
    invalidate();has_okuri_=false;
    if(!read_header(reader)) return false;
    if(reader.size!=known.bytes || u32(header_+48)!=known.crc32) { error_="UNKNOWN BLOCK IDENTITY";return false; }
    has_okuri_=known.has_okuri;valid_=true;error_="BLOCK VERIFIED";return true;
}
struct Validator::Impl {
    enum class Stage { Header,Hash,Crc,Record,Key,SmallLoad,SmallCheck,Bounds,Text,Finished };
    Dictionary& dictionary;
    Reader input;
    ValidationMode mode;
    ValidationState result=ValidationState::Working;
    Stage stage=Stage::Header;
    std::unique_ptr<ValidationReader> buffered;
    Sha256 sha;
    const TrustedDictionary* trusted=nullptr;
    Dictionary::Record current;
    std::uint32_t at=0,index=0,candidate_index=0,a=0,b=0,crc=0xffffffff,expected_key=0,expected_values=0,checked_candidates=0;
    ValidationBudget remaining{};
    bool paused=false;
    Impl(Dictionary& target,Reader reader,ValidationMode how):dictionary(target),input(reader),mode(how) {}
    static bool quota_read(void* context,std::uint32_t at,void* output,std::size_t n) {
        auto& self=*static_cast<Impl*>(context);
        if(!self.remaining.reads || n>self.remaining.bytes) { self.paused=true;return false; }
        --self.remaining.reads;self.remaining.bytes-=static_cast<std::uint32_t>(n);
        return read(self.input,at,output,n);
    }
    Reader raw() { return {this,input.size,quota_read}; }
    Reader semantic() { return buffered?Reader{buffered.get(),input.size,ValidationReader::read}:raw(); }
    ValidationState fail(const char* message) {
        dictionary.error_=message;dictionary.valid_=false;result=ValidationState::Invalid;
        stage=Stage::Finished;buffered.reset();return result;
    }
    ValidationState interrupted_read(const char* message) {
        if(paused) { dictionary.error_="VALIDATING";return ValidationState::Working; }
        return fail(message);
    }
    ValidationState ready() {
        dictionary.valid_=true;dictionary.error_="OK";result=ValidationState::Ready;
        stage=Stage::Finished;buffered.reset();return result;
    }
    void next_record() {
        expected_key+=current.length;expected_values+=current.bytes;++index;candidate_index=0;stage=Stage::Record;
    }
    ValidationState step(ValidationBudget budget) {
        if(result!=ValidationState::Working) return result;
        remaining={std::max<std::uint32_t>(512,budget.bytes),std::max<std::uint32_t>(1,budget.reads),std::max<std::uint32_t>(1,budget.candidates)};
        paused=false;
        if(buffered) { buffered->input=raw();buffered->limit=std::min<std::uint32_t>(2048,remaining.bytes); }
        auto& d=dictionary;
        for(;;) {
            switch(stage) {
            case Stage::Header: {
                if(!d.read_header(raw())) return interrupted_read(d.error_);
                if(mode==ValidationMode::AllowTrusted) for(const auto& known:trusted_dictionaries)
                    if(known.bytes==input.size && known.crc32==u32(d.header_+48)) { trusted=&known;break; }
                buffered.reset(new(std::nothrow) ValidationReader(raw(),d.keys_,d.values_));
                if(buffered) buffered->limit=std::min<std::uint32_t>(2048,remaining.bytes);
                stage=trusted?Stage::Hash:Stage::Crc;break;
            }
            case Stage::Hash:case Stage::Crc: {
                if(at==input.size) {
                    if(stage==Stage::Hash) {
                        unsigned char digest[32];sha.finish(digest);
                        if(!std::memcmp(digest,trusted->sha256,sizeof(digest))) { d.has_okuri_=trusted->has_okuri;return ready(); }
                        // A header/size match only selected a possible known asset.
                        // Unknown/custom bytes always receive the full validator.
                        trusted=nullptr;stage=Stage::Crc;at=0;crc=0xffffffff;break;
                    }
                    if((crc^0xffffffff)!=u32(d.header_+48)) return fail("DICTIONARY CRC ERROR");
                    d.previous_[0]=0;stage=Stage::Record;break;
                }
                if(!remaining.reads || !remaining.bytes) return result;
                auto* data=buffered?buffered->blocks[0].data:d.scratch_;
                const auto capacity=buffered?sizeof(buffered->blocks[0].data):sizeof(d.scratch_);
                const auto n=std::min<std::uint32_t>({static_cast<std::uint32_t>(capacity),remaining.bytes,input.size-at});
                if(!read(raw(),at,data,n)) return interrupted_read(stage==Stage::Hash?"SHA READ ERROR":"CRC READ ERROR");
                // Bind the decoded metadata to the actual bytes being hashed.
                // A changing reader must never certify a different first header.
                if(!at && (n<kHeaderBytes || std::memcmp(data,d.header_,kHeaderBytes)))
                    return fail("DICTIONARY CHANGED DURING VALIDATION");
                if(stage==Stage::Hash) sha.update(data,n);
                else for(std::uint32_t i=0;i<n;++i) {
                    crc^=at+i>=48 && at+i<52?0:data[i];
                    crc=(crc>>4)^crc_nibbles[crc&15];crc=(crc>>4)^crc_nibbles[crc&15];
                }
                at+=n;break;
            }
            case Stage::Record:
                if(index==d.count_) {
                    if(expected_key!=d.key_size_ || expected_values!=d.value_size_) return fail("UNREFERENCED DICTIONARY DATA");
                    return ready();
                }
                if(!d.record(semantic(),index,current)) return interrupted_read(d.error_);
                stage=Stage::Key;break;
            case Stage::Key:
                if(!d.key(semantic(),current)) return interrupted_read(d.error_);
                if(current.key!=expected_key || current.at!=expected_values || (index && std::strcmp(d.previous_,d.key_)>=0))
                    return fail("DICTIONARY INDEX NOT SORTED / CONTIGUOUS");
                std::memcpy(d.previous_,d.key_,current.length+1);
                if(d.key_[current.length-1]>='a' && d.key_[current.length-1]<='z') d.has_okuri_=true;
                stage=current.bytes<=sizeof(d.scratch_)?Stage::SmallLoad:Stage::Bounds;break;
            case Stage::SmallLoad:
                if(!read(semantic(),d.values_+current.at,d.scratch_,current.bytes)) return interrupted_read("CANDIDATE READ ERROR");
                stage=Stage::SmallCheck;break;
            case Stage::SmallCheck:
                if(!remaining.candidates) return result;
                a=u32(d.scratch_+candidate_index*4);b=u32(d.scratch_+(candidate_index+1)*4);
                if(!d.valid_bounds(current,candidate_index,a,b)) return fail(d.error_);
                if(!text(reinterpret_cast<const char*>(d.scratch_+a),b-a)) return fail("INVALID UTF-8 CANDIDATE");
                --remaining.candidates;++checked_candidates;
                if(++candidate_index==current.count) next_record();
                break;
            case Stage::Bounds:
                if(!remaining.candidates) return result;
                if(!d.candidate_bounds(semantic(),current,candidate_index,a,b)) return interrupted_read(d.error_);
                stage=Stage::Text;break;
            case Stage::Text:
                if(!remaining.candidates) return result;
                if(!read(semantic(),d.values_+current.at+a,d.scratch_,b-a)) return interrupted_read("CANDIDATE READ ERROR");
                if(!text(reinterpret_cast<const char*>(d.scratch_),b-a)) return fail("INVALID UTF-8 CANDIDATE");
                --remaining.candidates;++checked_candidates;
                if(++candidate_index==current.count) next_record();else stage=Stage::Bounds;
                break;
            case Stage::Finished:return result;
            }
        }
    }
    ValidationProgress progress() const {
        ValidationProgress p;p.records_done=index;p.records_total=dictionary.count_;p.candidates_checked=checked_candidates;p.trusted_path=trusted!=nullptr;
        switch(stage) {
        case Stage::Header:p.phase=ValidationPhase::Header;p.total=input.size;break;
        case Stage::Hash:p.phase=ValidationPhase::Sha;p.completed=at;p.total=input.size;break;
        case Stage::Crc:p.phase=ValidationPhase::Crc;p.completed=at;p.total=input.size;break;
        case Stage::Finished:p.phase=ValidationPhase::Done;p.completed=result==ValidationState::Ready?input.size:at;p.total=input.size;break;
        default:p.phase=ValidationPhase::Structure;p.completed=index;p.total=dictionary.count_;break;
        }
        return p;
    }
};
Validator::Validator(Dictionary& target,Reader reader,ValidationMode mode) {
    target.invalidate();target.has_okuri_=false;target.error_="VALIDATING";
    impl_.reset(new(std::nothrow) Impl(target,reader,mode));
    if(!impl_) target.error_="DICTIONARY VALIDATION OUT OF MEMORY";
}
Validator::~Validator() { cancel(); }
ValidationState Validator::step(ValidationBudget budget) { return impl_?impl_->step(budget):ValidationState::NoMemory; }
void Validator::cancel() {
    if(impl_ && impl_->result==ValidationState::Working) {
        impl_->dictionary.valid_=false;impl_->dictionary.error_="DICTIONARY CHECK CANCELLED";
        impl_->result=ValidationState::Cancelled;impl_->stage=Impl::Stage::Finished;impl_->buffered.reset();
    }
}
ValidationState Validator::state() const { return impl_?impl_->result:ValidationState::NoMemory; }
ValidationProgress Validator::progress() const { return impl_?impl_->progress():ValidationProgress{}; }
std::size_t Validator::state_memory_bytes() { return sizeof(Impl); }
bool Dictionary::validate(Reader reader) {
    Validator validation(*this,reader);
    while(validation.step()==ValidationState::Working) {}
    return validation.state()==ValidationState::Ready;
}
Status Dictionary::find(Reader r,const char* reading,Record& rec) {
    std::uint32_t low=0,high=count_;
    while(low<high) {
        const auto mid=low+(high-low)/2;
        if(!record(r,mid,rec) || !key(r,rec)) return Status::IoError;
        const auto order=std::strcmp(key_,reading);
        if(order<0) low=mid+1;
        else if(order>0) high=mid;
        else return Status::Ready;
    }
    return Status::NotFound;
}
bool Dictionary::completed(Reader r,const Query& query,std::size_t source,std::uint32_t index,char* output,bool& fits) {
    const auto& input=query.sources[source];
    if(!candidate(r,input.record,index,output)) return false;
    const auto raw=std::strlen(output),suffix=std::strlen(query.reading+input.suffix);
    fits=raw+suffix<=kCandidateBytes;
    if(fits) std::memcpy(output+raw,query.reading+input.suffix,suffix+1);
    return true;
}
Status Dictionary::prepare_query(Reader r,const char* reading,std::size_t length) {
    // Build a new, owned query transaction. The previous successful query and
    // the caller's page survive allocation or I/O failure without mutation.
    std::unique_ptr<Query> next(new(std::nothrow) Query);
    if(!next) return Status::NoMemory;
    std::memcpy(next->reading,reading,length+1);
    bool kana_reading=true;
    const auto points=utf8::count(reading,length);
    for(std::size_t at=0;at<length;) {
        const auto c=utf8::decode(reading+at,length-at);
        if(!((c.codepoint>=0x3041 && c.codepoint<=0x3096) || c.codepoint==0x30fc)) kana_reading=false;
        at+=c.bytes;
    }
    // A roman suffix is not a completed reading. In particular, "たべr"
    // must never expose the raw stem stored under the okuri dictionary key.
    if(has_okuri_ && !kana_reading) return Status::NotFound;
    const auto boundaries=has_okuri_ && kana_reading && points ? points-1 : 0;
    if(boundaries>kMaximumBoundaries) return Status::Limit;
    const auto capacity=1+boundaries*kMaximumPrefixes;
    next->source_capacity=capacity;
    next->sources.reset(new(std::nothrow) Query::Source[capacity]);
    if(!next->sources) return Status::NoMemory;
    std::size_t raw_count=0;
    auto add=[&](const char* lookup,std::size_t suffix) {
        Record found;
        const auto status=find(r,lookup,found);
        if(status!=Status::Ready) return status;
        if(found.count>kMaximumQueryCandidates-raw_count) return Status::Limit;
        next->sources[next->source_count++]={found,static_cast<std::uint16_t>(suffix)};
        raw_count+=found.count;
        return Status::Ready;
    };
    auto status=add(reading,length); // exact candidates always precede okuri
    if(status!=Status::Ready && status!=Status::NotFound) return status;
    // Inspect all UTF-8 stem/suffix boundaries from longest stem to shortest.
    // ASCII/unfinished roman suffixes do not become literal okuri completions.
    for(std::size_t at=boundaries ? utf8::previous(reading,length,length) : 0;at;at=utf8::previous(reading,length,at)) {
        char choices[kMaximumPrefixes]{};
        const auto choice_count=prefixes(reading+at,length-at,choices);
        std::memcpy(previous_,reading,at);
        for(std::size_t i=0;i<choice_count;++i) {
            previous_[at]=choices[i];previous_[at+1]=0;
            status=add(previous_,at);
            if(status!=Status::Ready && status!=Status::NotFound) return status;
        }
    }
    if(!raw_count) return Status::NotFound;
    next->candidate_capacity=raw_count;
    next->candidates.reset(new(std::nothrow) Query::Candidate[raw_count]);
    if(!next->candidates) return Status::NoMemory;
    // Store references and hashes only, never the dictionary or all strings.
    // Hash matches are verified against the completed UTF-8 text, so collisions
    // cannot remove a distinct candidate. Original order remains stable.
    char output[kCandidateBytes+1],comparison[kCandidateBytes+1];
    for(std::size_t source=0;source<next->source_count;++source) {
        for(std::uint32_t index=0;index<next->sources[source].record.count;++index) {
            bool fits=false;
            if(!completed(r,*next,source,index,output,fits)) return Status::IoError;
            if(!fits) continue; // Never clip an overlong completed string.
            const auto hash=hash_text(output);
            bool duplicate=false;
            for(std::size_t previous=0;previous<next->count;++previous) {
                const auto& candidate=next->candidates[previous];
                if(candidate.hash!=hash) continue;
                bool old_fits=false;
                if(!completed(r,*next,candidate.source,candidate.index,comparison,old_fits)) return Status::IoError;
                if(old_fits && !std::strcmp(comparison,output)) { duplicate=true;break; }
            }
            if(!duplicate) next->candidates[next->count++]={hash,static_cast<std::uint16_t>(source),static_cast<std::uint16_t>(index)};
        }
    }
    if(!next->count) return Status::NotFound;
    query_=std::move(next);
    return Status::Ready;
}
Status Dictionary::search(Reader r,const char* reading,std::uint32_t first,Page& page) {
    if(!valid_ || r.size!=size_ || !reading) return Status::Invalid;
    std::size_t length=0;
    while(length<=kReadingBytes && reading[length]) ++length;
    if(length>kReadingBytes || !text(reading,length)) return Status::NotFound;
    if(!query_ || std::strcmp(query_->reading,reading)) {
        const auto status=prepare_query(r,reading,length);
        if(status!=Status::Ready) return status;
    }
    if(first>=query_->count) return Status::NotFound;
    auto& staging=query_->staging;
    staging.first=first;staging.total=static_cast<std::uint32_t>(query_->count);
    staging.count=std::min<std::size_t>(kPageItems,query_->count-first);
    for(std::size_t i=0;i<staging.count;++i) {
        const auto& candidate=query_->candidates[first+i];
        bool fits=false;
        if(!completed(r,*query_,candidate.source,candidate.index,staging.text[i],fits) || !fits) return Status::IoError;
    }
    page=staging;
    return Status::Ready;
}
} // namespace rmb::kana_dictionary
