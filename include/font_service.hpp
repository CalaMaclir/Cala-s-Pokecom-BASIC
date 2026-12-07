#pragma once
#include "font_cache.hpp"
#include "runtime_screen.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rmb::fonts {
constexpr const char* kDirectory = "CPB/FONTS";
constexpr const char* kDefaultFont = "SHINOGO16.CPF";
struct Snapshot {
    Metadata metadata{};
    Status status=Status::NotLoaded;
    CacheMode mode=CacheMode::None;
    std::uint32_t cache_bytes=0, load_us=0, hits=0, misses=0, sd_reads=0;
    char filename[80] = "SHINOGO16.CPF";
    const char* error="NOT LOADED";
};
struct CatalogEntry { char filename[80]={}; Metadata metadata{}; bool valid=false; const char* error="INVALID"; };
// Production service is bound at startup. Host UI tests can bind a deterministic
// service without hardware, filesystem, or hidden startup side effects.
struct Service {
    void (*select)(const char*)=nullptr;
    bool (*ensure)()=nullptr;
    bool (*glyph)(std::uint32_t,std::uint16_t[16],int)=nullptr;
    Snapshot (*snapshot)()=nullptr;
    std::size_t (*catalog)(CatalogEntry*,std::size_t,std::size_t,bool&)=nullptr;
};
inline Service service{};
inline const char* screen_name(TextScreenMode mode) { return mode==TextScreenMode::Text16 ? "TEXT16" : "LEGACY"; }
inline void select(const char* filename) { if(service.select) service.select(filename); }
inline bool ensure_loaded() { return service.ensure && service.ensure(); }
inline Snapshot snapshot() { return service.snapshot ? service.snapshot() : Snapshot{}; }
inline std::size_t catalog(CatalogEntry* out,std::size_t capacity,std::size_t skip,bool& more) {
    more=false; return service.catalog ? service.catalog(out,capacity,skip,more) : 0;
}
void bind_sd_service();
}
