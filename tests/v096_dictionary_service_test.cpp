#include "kana_dictionary.hpp"
#include "dictionary_preferences.hpp"
#include "storage.hpp"
#include "kana_dictionary_blocks.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <memory>
#include <new>
#include <chrono>

namespace {
bool mounted=true,leased=false,usb=false,fail_alloc=false,fail_read=false,fail_validation_window=false;
// --wrap supplies these side effects at link time; volatile keeps optimized
// host builds from assuming a service call cannot reach the private counters.
volatile std::size_t opens=0,reads=0,bytes=0,seeks=0;
std::size_t validation_windows=0,validation_window_bytes=0;
std::string root;
}
void* operator new(std::size_t size,const std::nothrow_t&) noexcept {
    if(size>=6144 && size<7000) {
        ++validation_windows;validation_window_bytes=size;
        if(fail_validation_window) return nullptr;
    }
    if(fail_alloc) return nullptr;
    try { return ::operator new(size); } catch(...) { return nullptr; }
}
namespace rmb::storage {
bool available(){return mounted && !usb;}
bool firmware_owns_card(){return mounted && !usb;}
bool card_present(){return mounted;}
bool card_present_fast(){return mounted;}
Owner owner(){return usb ? Owner::UsbHost : mounted ? Owner::Firmware : Owner::Unavailable;}
bool try_lock(){if(leased || !available())return false;leased=true;return true;}
void unlock(){assert(leased);leased=false;}
}
extern "C" FILE* __real_fopen(const char*,const char*);
extern "C" std::size_t __real_fread(void*,std::size_t,std::size_t,FILE*);
extern "C" int __real_fseek(FILE*,long,int);
extern "C" int __wrap_fseek(FILE* file,long offset,int origin) {
    ++seeks;return __real_fseek(file,offset,origin);
}
extern "C" FILE* __wrap_fopen(const char* name,const char* mode) {
    ++opens;assert(leased);
    if(!std::strncmp(name,"/CPB/DICT/",10)) {
        const auto path=root+"/"+(name+10);return __real_fopen(path.c_str(),mode);
    }
    return __real_fopen(name,mode);
}
extern "C" std::size_t __wrap_fread(void* p,std::size_t size,std::size_t n,FILE* f) {
    ++reads;bytes+=size*n;
    if(fail_read) return 0;
    return __real_fread(p,size,n,f);
}
extern "C" std::size_t __wrap___fread_chk(void* p,std::size_t capacity,std::size_t size,std::size_t n,FILE* f) {
    assert(!size || n<=capacity/size);
    return __wrap_fread(p,size,n,f);
}
int main() {
    using namespace rmb;using namespace kana_dictionary;
    char directory[]="/tmp/cpb-ime-sd-XXXXXX";assert(mkdtemp(directory));root=directory;
    const auto source=std::filesystem::path("dictionaries/CPB/DICT/SKK_M.CPD");
    std::filesystem::copy_file(source,root+"/SKK_M.CPD");
    std::filesystem::copy_file("optional-dictionaries/CPB/DICT/SKK_L.CPD",root+"/SKK_L.CPD");
    bind_sd_service();Page page;std::strcpy(page.text[0],"OLD");
    assert(opens==0); // Binding/English boot performs no SD validation.
    fail_alloc=true;assert(search("にほんご",0,page)==Status::NoMemory && !leased && !opens);fail_alloc=false;
    usb=true;assert(search("にほんご",0,page)==Status::Busy && !leased && !opens);usb=false;
    mounted=false;assert(search("にほんご",0,page)==Status::Unavailable && !leased && !opens);mounted=true;
    leased=true;assert(search("にほんご",0,page)==Status::Busy && !opens);leased=false;
    const auto initial_start=std::chrono::steady_clock::now();
    assert(search("にほんご",0,page)==Status::Ready && !leased && !std::strcmp(page.text[0],"日本語"));
    assert(!validation_required());
    const auto initial_end=std::chrono::steady_clock::now();
    const auto cold_bytes=bytes,cold_reads=reads,cold_seeks=seeks;
    const auto before=bytes;
    const auto warm_start=std::chrono::steady_clock::now();
    assert(search("にほんご",0,page)==Status::Ready && !leased);
    const auto warm_end=std::chrono::steady_clock::now();
    assert(bytes-before<20000); // Warm lookup never rescans full dictionary.
    const auto page_start=std::chrono::steady_clock::now();
    assert(search("こう",8,page)==Status::Ready && page.first==8 && page.count==8 && !leased);
    const auto page_end=std::chrono::steady_clock::now();
    Page old=page;
    fail_read=true;assert(search("にほんご",0,page)==Status::IoError && !leased);fail_read=false;
    assert(validation_required());
    assert(!std::memcmp(&page,&old,sizeof(page)));
    select("MISSING.CPD");assert(search("にほんご",0,page)==Status::Missing && !leased);
    select("../SKK_M.CPD");assert(search("にほんご",0,page)==Status::Missing);
    select("SKK_L.CPD");assert(search("にほんご",0,page)==Status::Ready);
    select("SKK_M.CPD");assert(search("にほんご",0,page)==Status::Ready);
    const auto old_bytes=bytes;
    storage::invalidate_media_cache();assert(search("にほんご",0,page)==Status::Ready);
    std::fprintf(stderr,"CERTIFIED_M_REOPEN_BYTES %zu\n",bytes-old_bytes);
    assert(bytes-old_bytes<std::filesystem::file_size(source)); // Reopens the first certified block, not the whole file.
    {
        std::fstream corrupt(root+"/SKK_M.CPD",std::ios::in|std::ios::out|std::ios::binary);
        corrupt.seekp(100);corrupt.put('\xff');
    }
    storage::invalidate_media_cache();old=page;
    assert(search("にほんご",0,page)==Status::Invalid && !leased && !std::memcmp(&page,&old,sizeof(page)));
    std::filesystem::copy_file(source,root+"/SKK_M.CPD",std::filesystem::copy_options::overwrite_existing);
    assert(search("にほんご",0,page)==Status::Ready);
    CatalogEntry catalog_items[2];
    auto catalog_bytes=bytes;
    assert(catalog(catalog_items,2)==2 && catalog_items[0].selected);
    assert(bytes-catalog_bytes==2*kHeaderBytes); // Header-only catalog, no full scan.
    assert(catalog_items[0].availability==Availability::Checking);
    assert(catalog_items[1].availability==Availability::Unverified);
    usb=true;const auto old_opens=opens;
    assert(catalog(catalog_items,2)==2 && catalog_items[0].availability==Availability::Busy && opens==old_opens);
    assert(validation_required());
    assert(choose("SKK_L.CPD")==Status::Busy && !std::strcmp(selected_filename(),"SKK_M.CPD"));usb=false;
    // Even without a generation increment, observing host ownership clears
    // the validated state. Returning to firmware reopens the certified reader; no metadata is trusted across handoff.
    const auto after_host_bytes=bytes;
    assert(search("にほんご",0,page)==Status::Ready);
    assert(bytes-after_host_bytes<std::filesystem::file_size(source));
    mounted=false;
    assert(catalog(catalog_items,2)==2 && catalog_items[0].availability==Availability::Unavailable);
    mounted=true;const auto after_remount_bytes=bytes;
    assert(search("にほんご",0,page)==Status::Ready);
    assert(bytes-after_remount_bytes<std::filesystem::file_size(source));
    fail_alloc=true;assert(choose("SKK_L.CPD")==Status::NoMemory);fail_alloc=false;
    assert(!std::strcmp(selected_filename(),"SKK_M.CPD"));
    assert(choose("../SKK_L.CPD")==Status::Invalid);
    const auto before_large_bytes=bytes,before_large_reads=reads,before_large_seeks=seeks;
    const auto large_start=std::chrono::steady_clock::now();
    assert(choose("SKK_L.CPD")==Status::Ready && !leased);
    const auto large_end=std::chrono::steady_clock::now();
    assert(!std::strcmp(selected_filename(),"SKK_L.CPD"));
    std::printf("Production L select: reads=%zu seeks=%zu bytes=%zu\n",reads-before_large_reads,seeks-before_large_seeks,bytes-before_large_bytes);
    assert(seeks-before_large_seeks<5000 && reads-before_large_reads<10000);
    const auto before_large_search=bytes;
    assert(search("こう",0,page)==Status::Ready && page.total>200);
    std::fprintf(stderr,"CERTIFIED_L_LOOKUP_BYTES %zu\n",bytes-before_large_search);
    assert(bytes-before_large_search<262144); // Block authentication may amplify small reads; still bounded to <256 KiB. // Validated select has no duplicate full scan on first search.
    const auto before_same_large=bytes;
    assert(choose("SKK_L.CPD")==Status::Ready);
    assert(bytes-before_same_large>=std::filesystem::file_size("optional-dictionaries/CPB/DICT/SKK_L.CPD"));
    assert(search("こう",0,page)==Status::Ready && !validation_required());
    // Explicit reselection must detect in-place changes with an unchanged
    // header, length and generation. Failure keeps the selected leaf and page.
    { std::fstream bad(root+"/SKK_L.CPD",std::ios::in|std::ios::out|std::ios::binary);bad.seekp(100);bad.put('\xff'); }
    old=page;
    assert(choose("SKK_L.CPD")==Status::Invalid && !leased && !std::strcmp(selected_filename(),"SKK_L.CPD"));
    assert(!std::memcmp(&page,&old,sizeof(page)));
    assert(validation_required());
    assert(catalog(catalog_items,2)==2 && catalog_items[1].availability==Availability::Unverified);
    const auto after_bad_select_bytes=bytes;
    assert(search("こう",0,page)==Status::Invalid && !leased && !std::memcmp(&page,&old,sizeof(page)));
    assert(bytes-after_bad_select_bytes<=2*kTrustedBlockBytes); // Broken first block fails before publishing any candidate.
    std::filesystem::copy_file("optional-dictionaries/CPB/DICT/SKK_L.CPD",root+"/SKK_L.CPD",std::filesystem::copy_options::overwrite_existing);
    const auto after_restore_bytes=bytes;
    assert(search("こう",0,page)==Status::Ready && !validation_required());
    assert(bytes-after_restore_bytes<std::filesystem::file_size("optional-dictionaries/CPB/DICT/SKK_L.CPD"));
    assert(choose("SKK_M.CPD")==Status::Ready && !std::strcmp(selected_filename(),"SKK_M.CPD"));
    const auto before_fallback_bytes=bytes,before_fallback_reads=reads,before_fallback_seeks=seeks,old_windows=validation_windows;
    fail_validation_window=true;
    assert(choose("SKK_M.CPD")==Status::Ready && !leased);
    fail_validation_window=false;
    assert(validation_windows==old_windows+1 && bytes-before_fallback_bytes>=std::filesystem::file_size(source));
    std::printf("M temporary-window allocation fallback: reads=%zu seeks=%zu bytes=%zu; temporary=%zu bytes\n",
        reads-before_fallback_reads,seeks-before_fallback_seeks,bytes-before_fallback_bytes,validation_window_bytes);
    assert(search("にほんご",0,page)==Status::Ready && !std::strcmp(page.text[0],"日本語"));
    std::filesystem::rename(root+"/SKK_L.CPD",root+"/SAVED_L.CPD");
    old=page;assert(choose("SKK_L.CPD")==Status::Missing && !leased);
    assert(!std::strcmp(selected_filename(),"SKK_M.CPD") && !std::memcmp(&page,&old,sizeof(page)));
    assert(!validation_required()); // Another leaf's failure keeps valid M.
    assert(catalog(catalog_items,2)==2 && catalog_items[1].availability==Availability::Missing);
    std::filesystem::rename(root+"/SAVED_L.CPD",root+"/SKK_L.CPD");
    { std::fstream bad(root+"/SKK_L.CPD",std::ios::in|std::ios::out|std::ios::binary);bad.seekp(100);bad.put('\xff'); }
    assert(choose("SKK_L.CPD")==Status::Invalid && !leased && !std::strcmp(selected_filename(),"SKK_M.CPD"));
    assert(!validation_required());
    const auto after_other_failure=bytes;
    assert(search("にほんご",0,page)==Status::Ready);
    assert(bytes-after_other_failure<20000);
    std::printf("HOST_ONLY L initial select/payload verification=%lld us; hardware NOT_RUN\n",
        static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(large_end-large_start).count()));
    std::filesystem::remove_all(root);
    auto us=[](auto a,auto b){return std::chrono::duration_cast<std::chrono::microseconds>(b-a).count();};
    std::printf("HOST_ONLY sanitized stdio one trial: initial validate+search=%lld us, warm=%lld us, other-reading page=%lld us; no font load; hardware NOT_RUN\n",
        static_cast<long long>(us(initial_start,initial_end)),static_cast<long long>(us(warm_start,warm_end)),static_cast<long long>(us(page_start,page_end)));
    std::printf("Production dictionary service: M cold reads=%zu seeks=%zu bytes=%zu; lease / USB / media / failure / cache PASS\n",cold_reads,cold_seeks,cold_bytes);
}
