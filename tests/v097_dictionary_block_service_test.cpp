#include "kana_dictionary.hpp"
#include "kana_dictionary_block_reader.hpp"
#include "dictionary_preferences.hpp"
#include "kana_dictionary_test_fixture.hpp"
#include "storage.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <new>
#include <string>
#include <vector>

namespace {
bool leased=false,usb=false,present=true,fail_block_once=false,mutate_read=false;
std::size_t bytes=0,reads=0,handles=0,last_at=0;
std::string root;
using namespace rmb::kana_dictionary;
std::vector<unsigned char> asset(const char* path) {
    std::ifstream f(path,std::ios::binary);assert(f);
    return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
void flip(const char* leaf,std::size_t at) {
    std::fstream f(root+"/"+leaf,std::ios::binary|std::ios::in|std::ios::out);assert(f);
    f.seekg(at);const int c=f.get();assert(c>=0);f.seekp(at);f.put(static_cast<char>(c^0x80));
}
struct Memory {
    std::vector<unsigned char> data;std::size_t bytes=0,reads=0;bool fail=false;
    static bool read(void* ctx,std::uint32_t at,void* out,std::size_t n) {
        auto& m=*static_cast<Memory*>(ctx);++m.reads;m.bytes+=n;
        if(m.fail || at>m.data.size() || n>m.data.size()-at) return false;
        std::memcpy(out,m.data.data()+at,n);return true;
    }
    Reader reader() { return {this,static_cast<std::uint32_t>(data.size()),read}; }
};
}
void* operator new(std::size_t n,const std::nothrow_t&) noexcept {
    if(fail_block_once && n==sizeof(BlockReader)) { fail_block_once=false;return nullptr; }
    try { return ::operator new(n); } catch(...) { return nullptr; }
}
namespace rmb::storage {
bool available(){return present && !usb;}
bool firmware_owns_card(){return present && !usb;}
bool card_present(){return present;}
bool card_present_fast(){return present;}
Owner owner(){return usb?Owner::UsbHost:present?Owner::Firmware:Owner::Unavailable;}
bool try_lock(){if(leased || !available())return false;leased=true;return true;}
void unlock(){assert(leased && !handles);leased=false;}
}
extern "C" FILE* __real_fopen(const char*,const char*);
extern "C" int __real_fclose(FILE*);
extern "C" std::size_t __real_fread(void*,std::size_t,std::size_t,FILE*);
extern "C" FILE* __wrap_fopen(const char* path,const char* mode) {
    if(std::strncmp(path,"/CPB/DICT/",10)) return __real_fopen(path,mode);
    assert(leased);auto* f=__real_fopen((root+"/"+(path+10)).c_str(),mode);
    if(f) ++handles;
    return f;
}
extern "C" int __wrap_fclose(FILE* f) { assert(leased && handles);--handles;return __real_fclose(f); }
extern "C" std::size_t __wrap_fread(void* out,std::size_t size,std::size_t n,FILE* f) {
    bytes+=size*n;++reads;last_at=static_cast<std::size_t>(std::ftell(f));
    const auto got=__real_fread(out,size,n,f);
    if(mutate_read) { mutate_read=false;rmb::storage::notify_content_write("CPB/DICT/SKK_L.CPD"); }
    return got;
}
extern "C" std::size_t __wrap___fread_chk(void* p,std::size_t capacity,std::size_t size,std::size_t n,FILE* f) {
    assert(!size || n<=capacity/size);return __wrap_fread(p,size,n,f);
}
int main() {
    using namespace rmb;
    // Independent expected bytes; every block is checked, including final short
    // blocks, cross-block reads, I/O failure, and corruption with unchanged header.
    for(unsigned i=0;i<2;++i) {
        Memory memory{asset(i?"optional-dictionaries/CPB/DICT/SKK_L.CPD":"dictionaries/CPB/DICT/SKK_M.CPD")};
        const auto& known=trusted_block_dictionaries[i];
        std::vector<unsigned char> coverage((known.blocks+7)/8);
        BlockReader reader;reader.reset(memory.reader(),&known,coverage.data());
        Dictionary dictionary;assert(dictionary.open_verified(reader.reader(),*known.identity));
        for(std::uint32_t block=0;block<known.blocks;++block) {
            bool done=false;while(!done) {
                const auto before=memory.bytes,reads_before=memory.reads;
                done=reader.step(block,4096);
                assert(memory.bytes-before<=4096 && memory.reads-reads_before<=1);
                assert(!reader.invalid && !reader.io_error);
            }
            assert(coverage[block/8]&(1u<<(block%8)));
        }
        unsigned char sample[12]{};
        reader.reset(memory.reader(),&known);
        assert(reader.reader().read(reader.reader().context,kTrustedBlockBytes-6,sample,sizeof(sample)));
        assert(!std::memcmp(sample,memory.data.data()+kTrustedBlockBytes-6,sizeof(sample)));
        const auto bad_at=3*kTrustedBlockBytes+100;
        memory.data[bad_at]^=0x80;reader.reset(memory.reader(),&known);
        std::memset(sample,0xa5,sizeof(sample));
        assert(!reader.reader().read(reader.reader().context,bad_at-20,sample,sizeof(sample)) && reader.invalid);
        for(auto c:sample) assert(c==0xa5);
        memory.data[bad_at]^=0x80;memory.fail=true;reader.reset(memory.reader(),&known);
        assert(!reader.reader().read(reader.reader().context,0,sample,sizeof(sample)) && reader.io_error);
    }
    const auto gm=storage::dictionary_generation("SKK_M.CPD"),gl=storage::dictionary_generation("SKK_L.CPD");
    storage::notify_content_write("PROGRAM.BAS");storage::notify_content_write("/SCREEN0001.BMP");
    assert(storage::dictionary_generation("SKK_M.CPD")==gm && storage::dictionary_generation("SKK_L.CPD")==gl);
    storage::notify_content_write("cpb/dict/skk_m.cpd");
    assert(storage::dictionary_generation("SKK_M.CPD")==gm+1 && storage::dictionary_generation("SKK_L.CPD")==gl);
    storage::notify_content_write("CPB/DICT/SKK_M.CPD","CPB/DICT/SKK_L.CPD");
    assert(storage::dictionary_generation("SKK_M.CPD")==gm+2 && storage::dictionary_generation("SKK_L.CPD")==gl+1);
    assert(storage::dictionary_mutation_mask("CPB/DICT/sub/../SKK_M.CPD")==7);
    storage::notify_content_write("CPB/DICT");storage::notify_content_write();
    assert(storage::dictionary_generation("SKK_M.CPD")==gm+4 && storage::dictionary_generation("SKK_L.CPD")==gl+3);
    char temp[]="/tmp/cpb-blocks-XXXXXX";assert(mkdtemp(temp));root=temp;
    const char* m="dictionaries/CPB/DICT/SKK_M.CPD",*l="optional-dictionaries/CPB/DICT/SKK_L.CPD";
    std::filesystem::copy_file(m,root+"/SKK_M.CPD");std::filesystem::copy_file(l,root+"/SKK_L.CPD");
    bind_sd_service();Page page;
    fail_block_once=true;assert(search("にほんご",0,page)==Status::Ready);
    assert(bytes>=std::filesystem::file_size(m)); // Allocation failure retains FULL fallback.
    auto before=bytes;assert(start_select("SKK_L.CPD").state==ChooseState::Ready);
    assert(bytes-before<=kTrustedBlockBytes+kHeaderBytes);
    before=bytes;assert(search("にほんご",0,page)==Status::Ready && !std::strcmp(page.text[0],"日本語"));
    const auto cold_l=bytes-before;assert(cold_l<std::filesystem::file_size(l)/4);
    CatalogEntry catalog_items[2];assert(catalog(catalog_items,2)==2 && catalog_items[1].availability==Availability::Checking);
    before=bytes;assert(start_select("SKK_M.CPD").state==ChooseState::Ready);
    assert(start_select("SKK_L.CPD").state==ChooseState::Ready);
    assert(bytes-before<=2*(kTrustedBlockBytes+kHeaderBytes));
    storage::notify_content_write("SAVED.BAS");assert(!validation_required());
    storage::notify_content_write("CPB/DICT/SKK_M.CPD");assert(!validation_required());
    storage::notify_content_write("CPB/DICT/SKK_L.CPD");assert(validation_required());
    assert(search("にほんご",0,page)==Status::Ready);const auto corrupt_at=last_at;
    const Page retained=page;flip("SKK_L.CPD",corrupt_at);
    assert(search("にほんご",0,page)==Status::Invalid && !std::memcmp(&page,&retained,sizeof(page)));
    std::filesystem::copy_file(l,root+"/SKK_L.CPD",std::filesystem::copy_options::overwrite_existing);
    storage::notify_content_write("CPB/DICT/SKK_L.CPD");assert(start_select("SKK_L.CPD").state==ChooseState::Ready);
    flip("SKK_L.CPD",std::filesystem::file_size(l)-1);idle_preparation_allowed=true;
    for(unsigned tick=0;tick<10000 && preparation_state()!=PreparationState::Unavailable;++tick) {
        before=bytes;const auto reads_before=reads;prepare_idle();
        assert(bytes-before<=4096 && reads-reads_before<=1 && !leased && !handles);
    }
    assert(preparation_state()==PreparationState::Unavailable && validation_required());
    std::filesystem::copy_file(l,root+"/SKK_L.CPD",std::filesystem::copy_options::overwrite_existing);
    storage::notify_content_write("CPB/DICT/SKK_L.CPD");assert(start_select("SKK_L.CPD").state==ChooseState::Ready);
    for(unsigned tick=0;tick<10000 && preparation_state()!=PreparationState::Ready;++tick) { before=bytes;prepare_idle();assert(bytes-before<=4096); }
    assert(preparation_state()==PreparationState::Ready);
    before=bytes;prepare_idle();assert(bytes==before); // No second scan after completion.
    usb=true;assert(search("にほんご",0,page)==Status::Busy);usb=false;assert(validation_required());
    storage::invalidate_media_cache();assert(start_select("SKK_L.CPD").state==ChooseState::Ready);
    mutate_read=true;const Page before_mutation=page;
    assert(search("にほんご",0,page)==Status::Unavailable && !std::memcmp(&page,&before_mutation,sizeof(page)));
    assert(!leased && !handles);idle_preparation_allowed=false;
    std::filesystem::remove_all(root);
    std::printf("CERTIFIED_BLOCK_METRIC {\"block_bytes\":%u,\"reader_bytes\":%zu,\"hash_table_bytes\":%zu,\"cold_l_lookup_bytes\":%zu,\"hardware\":\"NOT_RUN\"}\n",kTrustedBlockBytes,sizeof(BlockReader),sizeof(trusted_hashes_M)+sizeof(trusted_hashes_L),cold_l);
    std::puts("Certified block oracle/bounds/corruption/allocation/scoped epochs/selection/background/USB/mutation PASS");
}
