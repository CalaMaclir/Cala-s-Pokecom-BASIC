#include "font_cache.hpp"
#include "psram.hpp"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
namespace rmb::psram { void test_set_available(bool);void test_fail_write_after(int); }
namespace {
struct Source {
    std::vector<unsigned char> data;
    unsigned reads=0;
    bool available=true;
    explicit Source(const char* file) {
        std::ifstream input(file,std::ios::binary);assert(input.good());
        data.assign(std::istreambuf_iterator<char>(input),{});
    }
    rmb::fonts::Reader reader() { return {this,static_cast<std::uint32_t>(data.size()),read}; }
    static bool read(void* self,std::uint32_t at,void* out,std::size_t n) {
        auto& source=*static_cast<Source*>(self);++source.reads;
        if(!source.available || at>source.data.size() || n>source.data.size()-at) return false;
        std::memcpy(out,source.data.data()+at,n);return true;
    }
};
void crc(std::vector<unsigned char>& data) {
    std::fill(data.begin()+32,data.begin()+36,0);
    std::uint32_t value=0xffffffff;
    for(auto b:data) { value^=b;for(int i=0;i<8;++i) value=(value>>1)^((value&1)?0xedb88320:0); }
    value^=0xffffffff;for(int i=0;i<4;++i)data[32+i]=static_cast<unsigned char>(value>>(8*i));
}
std::uint32_t u32(const unsigned char* p) {
    return p[0]|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24;
}
}
int main() {
    using namespace rmb;using namespace fonts;
    Source source("fonts/CPB/FONTS/SHINOGO16.CPF");
    const auto original=source.data;
    Metadata metadata;const char* error;
    assert(validate(source.reader(),metadata,error));assert(metadata.glyph_count==7068);
    // Header, version, flags, dimensions, count, bounds, label controls,
    // unsorted/duplicate/surrogate mappings and wrong bitmap offsets.
    for(auto at:{0u,8u,10u,12u,16u,20u,24u,28u,36u,37u,38u,39u,104u,128u,140u,132u,136u,137u}) {
        source.data=original;source.data[at]^=0xff;crc(source.data);
        assert(!validate(source.reader(),metadata,error));
    }
    source.data=original;source.data.back()^=1;
    assert(!validate(source.reader(),metadata,error));assert(std::strcmp(error,"FONT CRC ERROR")==0);
    for(auto size:{0u,127u,128u,308095u}) {
        source.data=original;source.data.resize(size);assert(!validate(source.reader(),metadata,error));
    }
    source.data=original;source.available=false;
    assert(!validate(source.reader(),metadata,error));source.available=true;
    std::vector<psram::Client> clients={psram::Client::ProgramStore,psram::Client::EditorHistory,
        psram::Client::SdCache,psram::Client::DirectState,psram::Client::CompiledCache,psram::Client::AudioCache};
    for(auto client:clients) { std::uint32_t at=0,n=0;assert(psram::claim(client,128*1024,at,n)); }
    FontCache cache;
    auto began=std::chrono::steady_clock::now();assert(cache.load(source.reader()));
    auto elapsed=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-began).count();
    assert(cache.mode()==CacheMode::PsramFull);assert(cache.allocated_bytes()==308096);
    clients.push_back(psram::Client::FontCache);
    for(auto a:clients) for(auto b:clients) if(a!=b) {
        const auto x=psram::allocation(a),y=psram::allocation(b);
        assert(x.active && y.active);
        assert(x.base_address+x.allocated_bytes<=y.base_address || y.base_address+y.allocated_bytes<=x.base_address);
    }
    source.reads=0;source.available=false;
    std::uint16_t rows[16];
    // Covers actual bitmap bytes, not only successful lookups.
    for(const auto cp:{0x3042u,0x3044u,0x30a2u,0x65e5u,0x672cu,0x8a9eu,0x6f22u,0x5b57u,0x3001u,0x300cu}) {
        assert(cache.glyph(cp,rows,2));
        const unsigned char* match=nullptr;
        for(std::uint32_t i=0;i<7068;++i) if(u32(original.data()+128+i*12)==cp) match=original.data()+128+i*12;
        assert(match);const auto* pixels=original.data()+u32(match+4);
        for(int i=0;i<16;++i) assert(rows[i]==((std::uint16_t(pixels[i*2])<<8)|pixels[i*2+1]));
    }
    auto start=std::chrono::steady_clock::now();
    for(int i=0;i<1000;++i) assert(cache.glyph(0x65e5,rows,2));
    auto lookup=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
    assert(!cache.glyph(0x1f600,rows,2));assert(!cache.glyph(0x1f600,rows,2));
    assert(source.reads==0); // All draws after SD removal, including cache misses.
    cache.invalidate();assert(!psram::allocation(psram::Client::FontCache).active);
    for(auto client:clients) psram::release(client);
    // PSRAM absent: 64 entry SRAM LRU, then zero SD reads on cached redraws.
    psram::test_set_available(false);source.available=true;
    assert(cache.load(source.reader()));assert(cache.mode()==CacheMode::SramLru);
    source.reads=0;assert(cache.glyph(0x65e5,rows,2,source.reader()));assert(source.reads>0);
    source.reads=0;source.available=false;assert(cache.glyph(0x65e5,rows,2));assert(source.reads==0);
    assert(!cache.glyph(0x672c,rows,2,source.reader())); // Uncached glyph with no SD.
    source.available=true;
    unsigned inserted=0;
    for(std::uint32_t i=0;i<7068 && inserted<80;++i) {
        const auto cp=u32(original.data()+128+i*12);
        if(cp<128 || cp==0x65e5) continue;
        assert(cache.glyph(cp,rows,2,source.reader()));++inserted;
    }
    assert(inserted==80 && !cache.contains(0x65e5,2));
    cache.invalidate();psram::test_set_available(true);
    // PSRAM write failure and allocation exhaustion both fall back safely.
    psram::test_fail_write_after(1);assert(cache.load(source.reader()));assert(cache.mode()==CacheMode::SramLru);
    cache.invalidate();std::uint32_t at,n;
    assert(psram::claim(psram::Client::ProgramStore,8*1024*1024-16,at,n));
    assert(cache.load(source.reader()));assert(cache.mode()==CacheMode::SramLru);
    cache.invalidate();psram::release(psram::Client::ProgramStore);
    source.data.back()^=1;assert(!cache.load(source.reader()));assert(cache.status()==Status::Invalid);
    assert(psram::active_client_count()==0);
    std::printf("Font cache PASS: bytes=308096; host memory-reader load=%lld us; 1000 cached lookups=%lld us; cache SRAM=%zu bytes\n",
        static_cast<long long>(elapsed),static_cast<long long>(lookup),sizeof(FontCache));
}
