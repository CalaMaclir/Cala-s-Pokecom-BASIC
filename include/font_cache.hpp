#pragma once
#include <cstddef>
#include <cstdint>

namespace rmb::fonts {
constexpr std::uint32_t kHeaderSize = 128, kMappingSize = 12;
constexpr std::uint32_t kMaximumFileSize = 3u * 1024u * 1024u;
struct Reader {
    void* context = nullptr;
    std::uint32_t size = 0;
    bool (*read)(void*, std::uint32_t, void*, std::size_t) = nullptr;
};
struct Metadata {
    char name[48] = {}, style[16] = {};
    std::uint32_t glyph_count = 0, bitmap_offset = 0, file_size = 0, crc32 = 0;
};
enum class Status { NotLoaded, Ready, Missing, Invalid, NoMemory, IoError };
enum class CacheMode { None, PsramFull, SramLru };
inline const char* status_name(Status status) {
    switch(status) {
    case Status::NotLoaded: return "NOT LOADED";
    case Status::Ready: return "READY";
    case Status::Missing: return "MISSING";
    case Status::Invalid: return "INVALID";
    case Status::NoMemory: return "NO MEMORY";
    case Status::IoError: return "I/O ERROR";
    }
    return "INVALID";
}
inline const char* cache_name(CacheMode mode) {
    return mode==CacheMode::PsramFull ? "PSRAM FULL" : mode==CacheMode::SramLru ? "SRAM LRU" : "NONE";
}
// Validates all header/mapping bounds and the entire-file CRC. No allocations.
bool validate(Reader source, Metadata& metadata, const char*& error);
class FontCache {
public:
    static constexpr std::size_t kLruEntries = 64;
    ~FontCache() { invalidate(); }
    FontCache() = default;
    FontCache(const FontCache&) = delete;
    FontCache& operator=(const FontCache&) = delete;
    void invalidate();
    bool load(Reader source);
    // Reader is used only on SRAM LRU misses. PSRAM hits/misses never use SD.
    bool glyph(std::uint32_t codepoint, std::uint16_t rows[16], int cells,
               Reader fallback = {});
    bool cached(std::uint32_t codepoint, std::uint16_t rows[16], int cells);
    bool contains(std::uint32_t codepoint,int cells) const {
        for(const auto& entry:lru_) if(entry.age && entry.codepoint==codepoint && entry.cells==cells) return true;
        return false;
    }
    Status status() const { return status_; }
    CacheMode mode() const { return mode_; }
    const Metadata& metadata() const { return metadata_; }
    const char* error() const { return error_; }
    std::uint32_t allocated_bytes() const { return allocated_; }
    std::uint32_t hits() const { return hits_; }
    std::uint32_t misses() const { return misses_; }
private:
    struct Entry {
        std::uint32_t codepoint = 0, age = 0;
        std::uint16_t rows[16] = {};
        std::uint8_t cells = 0;
        bool found = false;
    };
    Entry lru_[kLruEntries] = {};
    // BMP page boundaries. Supplementary codepoints use full binary search.
    std::uint32_t pages_[257] = {};
    Metadata metadata_{};
    Status status_ = Status::NotLoaded;
    CacheMode mode_ = CacheMode::None;
    std::uint32_t base_ = 0, allocated_ = 0, age_ = 0, hits_ = 0, misses_ = 0;
    const char* error_ = "NOT LOADED";
    bool read(Reader source, std::uint32_t offset, void* out, std::size_t size);
};
}
