#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>

namespace rmb::kana_dictionary {
constexpr std::size_t kHeaderBytes=64, kIndexBytes=20, kReadingBytes=384, kCandidateBytes=192;
constexpr std::size_t kPageItems=8;
// A reading contains at most 128 three-byte kana. Search every nonempty
// stem/suffix boundary; recognized spelling aliases have deterministic order.
constexpr std::size_t kMaximumBoundaries=kReadingBytes/3-1;
constexpr std::size_t kMaximumPrefixes=3;
constexpr std::size_t kMaximumSources=1+kMaximumBoundaries*kMaximumPrefixes;
constexpr std::size_t kMaximumQueryCandidates=4096;
constexpr std::uint32_t kMaximumFileBytes=32u*1024*1024;
struct Reader {
    void* context=nullptr;
    std::uint32_t size=0;
    bool (*read)(void*,std::uint32_t,void*,std::size_t)=nullptr;
};
struct Page {
    std::uint32_t first=0,total=0;
    std::size_t count=0;
    char text[kPageItems][kCandidateBytes+1]{};
};
enum class Status : std::uint8_t { Ready, NotFound, Unavailable, Busy, Missing, Invalid, IoError, NoMemory, Limit, Cancelled };
inline const char* status_text(Status s) {
    switch(s) {
    case Status::Ready:return "CANDIDATES READY";
    case Status::NotFound:return "NO CANDIDATE - ENTER KANA / ESC CANCEL";
    case Status::Unavailable:return "SD / DICTIONARY UNAVAILABLE - READING KEPT";
    case Status::Busy:return "SD BUSY / USB STORAGE - READING KEPT";
    case Status::Missing:return "DICTIONARY MISSING - READING KEPT";
    case Status::Invalid:return "INVALID DICTIONARY - READING KEPT";
    case Status::IoError:return "DICTIONARY READ FAILED - READING KEPT";
    case Status::NoMemory:return "IME OUT OF MEMORY - READING KEPT";
    case Status::Limit:return "CANDIDATE LIMIT - READING KEPT";
    case Status::Cancelled:return "DICTIONARY CHECK CANCELLED - READING KEPT";
    }
    return "DICTIONARY ERROR";
}
enum class ValidationMode : std::uint8_t { AllowTrusted, Full };
enum class ValidationState : std::uint8_t { Working, Ready, Invalid, Cancelled, NoMemory };
enum class ValidationPhase : std::uint8_t { Header, Sha, Crc, Structure, Done };
// Budgets are clamped to one atomic unit: 512 bytes, one reader call and one
// candidate. Cache hits consume no reader quota; text checks consume candidate
// quota even without I/O. Progress counts are local to the reported phase.
struct ValidationBudget { std::uint32_t bytes=4096,reads=8,candidates=32; };
struct ValidationProgress {
    ValidationPhase phase=ValidationPhase::Header;
    std::uint32_t completed=0,total=0,records_done=0,records_total=0,candidates_checked=0;
    bool trusted_path=false;
};
class Validator;
struct TrustedDictionary;
class Dictionary {
public:
    Dictionary();
    ~Dictionary();
    Dictionary(const Dictionary&)=delete;
    Dictionary& operator=(const Dictionary&)=delete;
    Dictionary(Dictionary&&) noexcept;
    Dictionary& operator=(Dictionary&&) noexcept;
    bool validate(Reader reader);
    // Only a Reader that verifies every newly read block against firmware's
    // certified bytes may use this entry point. This is not a full-file proof.
    bool open_verified(Reader,const TrustedDictionary&);
    void discard_query();
    const unsigned char* checked_header() const { return header_; }
    Status search(Reader reader,const char* reading,std::uint32_t first,Page& result);
    bool matches(const unsigned char header[kHeaderBytes],std::uint32_t size) const;
    void invalidate();
    std::uint32_t entries() const { return count_; }
    bool has_okuri() const { return valid_ && has_okuri_; }
    std::size_t query_memory_bytes() const;
    static std::size_t maximum_query_memory_bytes();
    const char* error() const { return error_; }
private:
    friend class Validator;
    bool valid_=false,has_okuri_=false;
    std::uint32_t count_=0,keys_=0,key_size_=0,values_=0,value_size_=0,size_=0;
    const char* error_="NOT LOADED";
    unsigned char header_[kHeaderBytes]{}, scratch_[512]{};
    char key_[kReadingBytes+1]{},previous_[kReadingBytes+1]{};
    struct Record { std::uint32_t key=0,at=0,bytes=0; std::uint16_t length=0,count=0; };
    struct Query;
    std::unique_ptr<Query> query_;
    bool record(Reader,std::uint32_t,Record&);
    Status find(Reader,const char*,Record&);
    Status prepare_query(Reader,const char*,std::size_t);
    bool completed(Reader,const Query&,std::size_t,std::uint32_t,char*,bool&);
    bool key(Reader,const Record&);
    bool candidate(Reader,const Record&,std::uint32_t,char*);
    bool candidate_bounds(Reader,const Record&,std::uint32_t,std::uint32_t&,std::uint32_t&);
    bool read_header(Reader);
    bool valid_bounds(const Record&,std::uint32_t,std::uint32_t,std::uint32_t);
};
// The input Reader/context and target must outlive this operation. No target
// becomes valid before the final hash/full-structure result. Destruction of an
// unfinished operation cancels it and releases all temporary memory.
class Validator {
public:
    Validator(Dictionary&,Reader,ValidationMode=ValidationMode::AllowTrusted);
    ~Validator();
    Validator(const Validator&)=delete;
    Validator& operator=(const Validator&)=delete;
    ValidationState step(ValidationBudget={});
    void cancel();
    ValidationState state() const;
    ValidationProgress progress() const;
    static std::size_t state_memory_bytes();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
struct Service {
    Status (*search)(const char*,std::uint32_t,Page&)=nullptr;
    void (*select)(const char*)=nullptr;
};
inline Service service{};
inline Status search(const char* reading,std::uint32_t first,Page& page) {
    return service.search ? service.search(reading,first,page) : Status::Unavailable;
}
inline void select(const char* leaf) { if(service.select) service.select(leaf); }
void bind_sd_service();
} // namespace rmb::kana_dictionary
