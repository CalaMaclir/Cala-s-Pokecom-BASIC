#include "font_service.hpp"
#include "picocalc_display.hpp"
#include "storage.hpp"
#include "psram.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <chrono>
namespace {
bool mounted=true,locked=false;
unsigned lock_calls=0;
rmb::Text16GlyphProvider provider=nullptr;
}
namespace rmb::storage {
bool available() { return mounted; }
bool firmware_owns_card() { return mounted; }
bool try_lock() { ++lock_calls;if(locked)return false;locked=true;return true; }
void unlock() { assert(locked);locked=false; }
std::size_t collect_directory_entries(const char* directory,bool,DirectoryEntry* out,
    std::size_t capacity,std::size_t skip,bool* more) {
    assert(std::strcmp(directory,"CPB/FONTS")==0);
    const char* names[]={"SHINOGO16.CPF","SHINOMIN16.CPF","BAD.CPF","NOT-A-FONT.TXT"};
    std::size_t used=0;
    while(skip<4 && used<capacity) { out[used]={};std::snprintf(out[used].name,80,"%s",names[skip]);++used;++skip; }
    if(more)*more=skip<4;
    return used;
}
}
namespace rmb::platform {
std::uint64_t monotonic_micros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}
namespace rmb::picocalc::display { void set_text16_glyph_provider(Text16GlyphProvider p) { provider=p; } }
namespace rmb::psram { void test_set_available(bool); }
extern "C" FILE* __real_fopen(const char*,const char*);
extern "C" FILE* __wrap_fopen(const char* path,const char* mode) {
    if(!std::strncmp(path,"/CPB/FONTS/",11)) {
        char relative[128];std::snprintf(relative,sizeof(relative),"fonts%s",path);
        return __real_fopen(relative,mode);
    }
    return __real_fopen(path,mode);
}
int main() {
    using namespace rmb;using namespace fonts;
    bind_sd_service();assert(provider);
    assert(snapshot().status==Status::NotLoaded);assert(lock_calls==0 && snapshot().sd_reads==0);
    std::uint16_t rows[16];assert(!provider(0x65e5,rows,2));assert(snapshot().sd_reads==0);
    assert(ensure_loaded());assert(!locked);assert(snapshot().mode==CacheMode::PsramFull);
    const auto reads=snapshot().sd_reads;const auto allocations=psram::used_bytes();
    mounted=false;
    for(int i=0;i<20;++i) {
        assert(runtime_screen::prepare_text16());
        assert(provider(0x65e5,rows,2));assert(provider(0x672c,rows,2));
        select("SHINOGO16.CPF");
    }
    assert(snapshot().sd_reads==reads && psram::used_bytes()==allocations);
    select("SHINOMIN16.CPF");assert(snapshot().status==Status::NotLoaded);
    assert(!psram::allocation(psram::Client::FontCache).active);
    assert(!ensure_loaded());assert(snapshot().status==Status::Missing);
    mounted=true;assert(ensure_loaded());assert(std::strcmp(snapshot().metadata.style,"Mincho")==0);
    // Catalog is an explicit operation. Invalid files remain visibly unselectable.
    CatalogEntry entries[2];bool more=false;
    assert(catalog(entries,2,0,more)==2 && more);
    assert(entries[0].valid && entries[1].valid);
    assert(catalog(entries,2,2,more)==1 && !more && !entries[0].valid);
    assert(!locked);
    select("MISSING.CPF");assert(!ensure_loaded());assert(snapshot().status==Status::Missing);
    select("../SHINOGO16.CPF");assert(std::strcmp(snapshot().filename,"MISSING.CPF")==0);
    // Lease failure never starts FAT IO or clears other storage clients.
    select("SHINOGO16.CPF");locked=true;const auto old_reads=snapshot().sd_reads;
    assert(!ensure_loaded());assert(snapshot().sd_reads==old_reads);locked=false;
    psram::test_set_available(false);assert(ensure_loaded());assert(snapshot().mode==CacheMode::SramLru);
    assert(provider(0x65e5,rows,2));const auto after=snapshot().sd_reads;
    mounted=false;assert(provider(0x65e5,rows,2));assert(snapshot().sd_reads==after);
    assert(!provider(0x672c,rows,2));
    mounted=true;assert(!provider(0x1f600,rows,2));const auto negative=snapshot().sd_reads;
    assert(!provider(0x1f600,rows,2));assert(snapshot().sd_reads==negative);
    select("SHINOMIN16.CPF");psram::test_set_available(true);
    assert(!psram::allocation(psram::Client::FontCache).active);
    std::puts("v0.96 production SD font service: lazy loading / zero SD redraw / removal / catalog / LRU PASS");
}
