#include "font_cache.hpp"
#include "psram.hpp"
#include <algorithm>
#include <cstring>

namespace rmb::fonts {
namespace {
std::uint16_t u16(const unsigned char* p) { return p[0] | std::uint16_t(p[1]) << 8; }
std::uint32_t u32(const unsigned char* p) {
    return p[0] | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24;
}
bool bounded_read(Reader r, std::uint32_t at, void* out, std::size_t size) {
    return r.read && at <= r.size && size <= r.size - at && r.read(r.context, at, out, size);
}
bool scalar(std::uint32_t cp) { return cp <= 0x10ffff && (cp < 0xd800 || cp > 0xdfff); }
bool zeros(const unsigned char* p, std::size_t n) {
    for (std::size_t i=0; i<n; ++i) if (p[i]) return false;
    return true;
}
bool label(const unsigned char* p, std::size_t n) {
    // Format v1 metadata is printable ASCII, safe for menus and CFG/INFO.
    bool ended=false;
    for (std::size_t i=0; i<n; ++i) {
        if (!p[i]) ended=true;
        else if (ended || p[i]<32 || p[i]>126) return false;
    }
    return ended;
}
}
bool validate(Reader r, Metadata& m, const char*& error) {
    m={};
    auto fail=[&](const char* message) { error=message; return false; };
    unsigned char h[kHeaderSize];
    if (r.size<kHeaderSize || r.size>kMaximumFileSize) return fail("BAD FONT SIZE");
    if (!bounded_read(r,0,h,sizeof(h))) return fail("FONT READ ERROR");
    if (std::memcmp(h,"CPF16\0\0\0",8)) return fail("BAD FONT MAGIC");
    if (u16(h+8)!=1 || u16(h+10)!=kHeaderSize) return fail("UNSUPPORTED FONT VERSION");
    const auto count=u32(h+16), bitmap=u32(h+24);
    if (u32(h+12) || !count || count>65536 || u32(h+20)!=kHeaderSize ||
        bitmap!=kHeaderSize+count*kMappingSize || bitmap>r.size || u32(h+28)!=r.size ||
        h[36]!=8 || h[37]!=16 || h[38]!=16 || h[39] || !zeros(h+104,24) ||
        !h[40] || !label(h+40,48) || !label(h+88,16)) return fail("BAD FONT HEADER");
    std::uint32_t crc=0xffffffff;
    unsigned char block[512];
    for (std::uint32_t at=0; at<r.size;) {
        const auto n=std::min<std::uint32_t>(sizeof(block),r.size-at);
        if (!bounded_read(r,at,block,n)) return fail("FONT READ ERROR");
        for (std::uint32_t i=0; i<n; ++i) {
            crc ^= at+i>=32 && at+i<36 ? 0 : block[i];
            for (int bit=0; bit<8; ++bit) crc=(crc>>1)^((crc&1) ? 0xedb88320u : 0);
        }
        at+=n;
    }
    if ((crc^0xffffffff)!=u32(h+32)) return fail("FONT CRC ERROR");
    std::uint32_t last=0, expected=bitmap;
    // Read mapping in contiguous batches, avoiding thousands of FAT seeks.
    unsigned char mapping[42*kMappingSize];
    for (std::uint32_t first=0; first<count;) {
        const auto n=std::min<std::uint32_t>(42,count-first);
        if (!bounded_read(r,kHeaderSize+first*kMappingSize,mapping,n*kMappingSize)) return fail("FONT READ ERROR");
        for (std::uint32_t i=0; i<n; ++i) {
            const auto* p=mapping+i*kMappingSize;
            const auto cp=u32(p), offset=u32(p+4);
            if (!scalar(cp) || (first+i && cp<=last) || offset!=expected ||
                (p[8]!=8 && p[8]!=16) || !zeros(p+9,3) ||
                offset>r.size || std::uint32_t(p[8]*2)>r.size-offset) return fail("MALFORMED FONT MAPPING");
            last=cp; expected+=p[8]*2;
        }
        first+=n;
    }
    if (expected!=r.size) return fail("BAD FONT BITMAP SIZE");
    std::memcpy(m.name,h+40,sizeof(m.name)); std::memcpy(m.style,h+88,sizeof(m.style));
    m.glyph_count=count; m.bitmap_offset=bitmap; m.file_size=r.size; m.crc32=u32(h+32);
    error="OK"; return true;
}
void FontCache::invalidate() {
    if (allocated_) psram::release(psram::Client::FontCache);
    mode_=CacheMode::None; status_=Status::NotLoaded;
    base_=allocated_=age_=hits_=misses_=0; metadata_={};
    for (auto& entry:lru_) entry={};
    std::fill_n(pages_,257,0);
    error_="NOT LOADED";
}
bool FontCache::read(Reader r, std::uint32_t at, void* out, std::size_t n) {
    if (at>metadata_.file_size || n>metadata_.file_size-at) return false;
    return mode_==CacheMode::PsramFull ? psram::read(base_+at,out,n) : bounded_read(r,at,out,n);
}
bool FontCache::load(Reader r) {
    invalidate();
    if (!validate(r,metadata_,error_)) { status_=Status::Invalid; return false; }
    if (psram::claim(psram::Client::FontCache,r.size,base_,allocated_)) {
        bool good=true;
        unsigned char block[512];
        for (std::uint32_t at=0; at<r.size && good;) {
            const auto n=std::min<std::uint32_t>(sizeof(block),r.size-at);
            good=bounded_read(r,at,block,n) && psram::write(base_+at,block,n); at+=n;
        }
        if (good) mode_=CacheMode::PsramFull;
        else { psram::release(psram::Client::FontCache); base_=allocated_=0; }
    }
    if (mode_!=CacheMode::PsramFull) mode_=CacheMode::SramLru;
    // One pass builds a compact page index; normal lookup is binary, never linear.
    std::uint32_t page=0;
    unsigned char records[42*kMappingSize];
    for (std::uint32_t first=0; first<metadata_.glyph_count;) {
        const auto n=std::min<std::uint32_t>(42,metadata_.glyph_count-first);
        if (!read(r,kHeaderSize+first*kMappingSize,records,n*kMappingSize)) {
            invalidate();status_=Status::IoError;error_="FONT READ ERROR";return false;
        }
        for (std::uint32_t i=0; i<n; ++i) {
            const auto cp=u32(records+i*kMappingSize);
            while(page<=256 && page*256<=cp) pages_[page++]=first+i;
        }
        first+=n;
    }
    while(page<=256) pages_[page++]=metadata_.glyph_count;
    status_=Status::Ready; error_="OK"; return true;
}
bool FontCache::cached(std::uint32_t cp, std::uint16_t rows[16], int cells) {
    for (auto& e:lru_) if (e.age && e.codepoint==cp && e.cells==cells) {
        e.age=++age_; ++hits_;
        if (e.found) std::memcpy(rows,e.rows,sizeof(e.rows));
        return e.found;
    }
    return false;
}
bool FontCache::glyph(std::uint32_t cp, std::uint16_t rows[16], int cells, Reader fallback) {
    if (status_!=Status::Ready || (cells!=1 && cells!=2)) return false;
    for (auto& e:lru_) if (e.age && e.codepoint==cp && e.cells==cells) {
        e.age=++age_; ++hits_;
        if(e.found) std::memcpy(rows,e.rows,sizeof(e.rows));
        return e.found;
    }
    ++misses_;
    auto first=cp<65536 ? pages_[cp>>8] : pages_[256];
    auto end=cp<65536 ? pages_[(cp>>8)+1] : metadata_.glyph_count;
    unsigned char record[kMappingSize]={}; bool found=false;
    while (first<end) {
        const auto mid=first+(end-first)/2;
        if (!read(fallback,kHeaderSize+mid*kMappingSize,record,sizeof(record))) return false;
        const auto mapped=u32(record);
        if(mapped<cp) first=mid+1;
        else if(mapped>cp) end=mid;
        else { found=true; break; }
    }
    unsigned char pixels[32]={};
    if(found && !read(fallback,u32(record+4),pixels,record[8]*2)) return false;
    auto* victim=&lru_[0];
    for(auto& e:lru_) if(e.age<victim->age) victim=&e;
    *victim={}; victim->codepoint=cp; victim->age=++age_; victim->cells=static_cast<std::uint8_t>(cells);
    victim->found=found;
    if(found) for(int i=0; i<16; ++i) victim->rows[i]=record[8]==8 ?
        std::uint16_t(pixels[i])<<8 : (std::uint16_t(pixels[i*2])<<8)|pixels[i*2+1];
    if(found) std::memcpy(rows,victim->rows,sizeof(victim->rows));
    return found;
}
}
