#include "font_service.hpp"
#include "picocalc_display.hpp"
#include "file_path.hpp"
#include "platform.hpp"
#include "storage.hpp"
#include <algorithm>
#include <cstdio>
#include <memory>
#include <new>

namespace rmb::fonts {
namespace {
std::unique_ptr<FontCache> cache;
Snapshot state;
struct SdLease {
    bool locked=false;
    SdLease() { locked=storage::available() && storage::firmware_owns_card() && storage::try_lock(); }
    ~SdLease() { if(locked) storage::unlock(); }
};
struct File {
    FILE* handle=nullptr;
    Reader reader{};
    explicit File(const char* leaf) {
        char relative[80]={},physical[84]={};
        if(std::strchr(leaf,'/') || !file_paths::join(kDirectory,leaf,relative,sizeof(relative)) ||
            !file_paths::physical("/",relative,physical,sizeof(physical))) return;
        handle=std::fopen(physical,"rb");
        if(!handle) return;
        if(std::fseek(handle,0,SEEK_END)) return;
        const auto length=std::ftell(handle);
        if(length<0 || static_cast<unsigned long>(length)>kMaximumFileSize) return;
        reader={handle,static_cast<std::uint32_t>(length),read};
    }
    ~File() { if(handle) std::fclose(handle); }
    static bool read(void* context,std::uint32_t at,void* out,std::size_t size) {
        ++state.sd_reads;
        auto* fp=static_cast<FILE*>(context);
        return std::fseek(fp,static_cast<long>(at),SEEK_SET)==0 && std::fread(out,1,size,fp)==size;
    }
};
void select_font(const char* leaf) {
    if(!leaf || !file_paths::valid_relative(leaf) || std::strchr(leaf,'/') || std::strlen(leaf)+11>=80) return;
    if(file_paths::same(leaf,state.filename) && state.status==Status::Ready) return;
    cache.reset();state={};std::snprintf(state.filename,sizeof(state.filename),"%s",leaf);
}
bool ensure() {
    if(state.status==Status::Ready) return true;
    if(!storage::available() || !storage::firmware_owns_card()) {
        state.status=Status::Missing;state.error="FONT NOT FOUND / SD UNAVAILABLE";return false;
    }
    SdLease lease;
    if(!lease.locked) { state.error="SD BUSY";return false; }
    const auto started=platform::monotonic_micros();
    File file(state.filename);
    if(!file.handle) { state.status=Status::Missing;state.error="FONT NOT FOUND";return false; }
    if(!file.reader.read) { state.status=Status::Invalid;state.error="BAD FONT SIZE / READ ERROR";return false; }
    if(!cache) cache.reset(new(std::nothrow) FontCache);
    if(!cache) { state.status=Status::NoMemory;state.error="FONT CACHE OUT OF MEMORY";return false; }
    const bool loaded=cache->load(file.reader);
    state.load_us=static_cast<std::uint32_t>(platform::monotonic_micros()-started);
    state.status=cache->status();state.mode=cache->mode();state.metadata=cache->metadata();state.error=cache->error();
    state.cache_bytes=state.mode==CacheMode::PsramFull ? cache->allocated_bytes() :
        state.mode==CacheMode::SramLru ? sizeof(FontCache) : 0;
    return loaded;
}
bool glyph(std::uint32_t cp,std::uint16_t rows[16],int cells) {
    if(cp<128 || !cache || state.status!=Status::Ready) return false;
    if(cache->mode()==CacheMode::PsramFull) return cache->glyph(cp,rows,cells);
    if(cache->contains(cp,cells)) return cache->cached(cp,rows,cells);
    SdLease lease;
    if(!lease.locked) return false;
    File file(state.filename);
    if(!file.reader.read) return false;
    // Reject an externally replaced file before applying cached mapping offsets.
    unsigned char header[kHeaderSize];
    if(!File::read(file.handle,0,header,sizeof(header)) || file.reader.size!=cache->metadata().file_size ||
       std::memcmp(header,"CPF16\0\0\0",8)) return false;
    std::uint32_t crc=header[32] | std::uint32_t(header[33])<<8 |
        std::uint32_t(header[34])<<16 | std::uint32_t(header[35])<<24;
    if(crc!=cache->metadata().crc32) return false;
    return cache->glyph(cp,rows,cells,file.reader);
}
Snapshot snapshot_impl() {
    auto result=state;
    if(cache) { result.hits=cache->hits();result.misses=cache->misses(); }
    return result;
}
std::size_t catalog_impl(CatalogEntry* out,std::size_t capacity,std::size_t skip,bool& more) {
    more=false;if(!out || !capacity || !storage::available() || !storage::firmware_owns_card()) return 0;
    std::size_t used=0,matched=0,raw=0;
    storage::DirectoryEntry entries[8];bool remaining=false;
    do {
        const auto count=storage::collect_directory_entries(kDirectory,false,entries,8,raw,&remaining);
        if(!count) break;
        raw+=count;
        for(std::size_t i=0;i<count;++i) {
            const auto& item=entries[i];const auto length=std::strlen(item.name);
            if(item.directory || length<4 || !file_paths::same(item.name+length-4,".CPF")) continue;
            if(matched++<skip) continue;
            if(used==capacity) { more=true;return used; }
            auto& entry=out[used++];entry={};
            if(length>=sizeof(entry.filename)) { entry.error="FONT NAME TOO LONG";continue; }
            std::memcpy(entry.filename,item.name,length+1);
            SdLease lease;
            if(!lease.locked) { entry.error="SD BUSY";continue; }
            File file(entry.filename);
            if(!file.reader.read) { entry.error="FONT NOT FOUND / BAD SIZE";continue; }
            entry.valid=validate(file.reader,entry.metadata,entry.error);
        }
    } while(remaining);
    return used;
}
}
void bind_sd_service() {
    service={select_font,ensure,glyph,snapshot_impl,catalog_impl};
    runtime_screen::prepare_text16=ensure;
    picocalc::display::set_text16_glyph_provider(glyph);
}
}
