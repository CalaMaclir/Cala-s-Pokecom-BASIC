#pragma once
#include "runtime_screen.hpp"
#include "utf8.hpp"
#include <algorithm>

namespace rmb::utf8 {
// Byte positions stay authoritative for storage; visual positions are derived.
inline std::size_t boundary(const char* text, std::size_t size, std::size_t at) {
    at=std::min(at,size);
    if(!at || at==size || static_cast<unsigned char>(text[at])<128) return at;
    const auto before=previous(text,size,at);
    const auto end=next(text,size,before);
    if(end==at) return at;
    // Handles invalid bytes under Stage 2's one-byte consumption policy.
    std::size_t offset=0;
    while(offset<at) { const auto n=next(text,size,offset); if(n>at) break; offset=n; }
    return offset;
}
inline bool is_boundary(const char* text,std::size_t size,std::size_t at) {
    return at<=size && boundary(text,size,at)==at;
}
inline std::size_t display_columns(const char* s,std::size_t size,TextScreenMode mode) {
    if(!has_non_ascii(s,size)) return size;
    std::size_t total=0;
    for(std::size_t i=0;i<size;) {
        const auto c=decode(s+i,size-i);
        total+=mode==TextScreenMode::Text16 ? columns(c.codepoint) : 1;
        i+=c.bytes;
    }
    return total;
}
struct VisualCursor { std::size_t row=0,column=0; };
struct VisualSlice { std::size_t begin=0,end=0,columns=0; };
inline VisualCursor visual_cursor(const char* s,std::size_t size,std::size_t at,
                                 std::size_t width,TextScreenMode mode,bool clamp_end=true,
                                 std::size_t initial_column=0) {
    width=std::max<std::size_t>(width,1);at=std::min(at,size);
    if(!has_non_ascii(s,size)) {
        const auto linear=initial_column+at;
        if(clamp_end && at==size && linear && linear%width==0) return {linear/width-1,width-1};
        return {linear/width,linear%width};
    }
    VisualCursor result{0,initial_column};std::size_t last_column=initial_column;
    for(std::size_t i=0;i<size;) {
        const auto c=decode(s+i,size-i);
        const auto cells=std::min<std::size_t>(width,mode==TextScreenMode::Text16 ? columns(c.codepoint) : 1);
        if(result.column+cells>width) { ++result.row;result.column=0; }
        if(i>=at) return result;
        last_column=result.column;result.column+=cells;i+=c.bytes;
    }
    if(result.column==width) {
        if(clamp_end) result.column=last_column;
        else { ++result.row;result.column=0; }
    }
    return result;
}
inline VisualSlice visual_slice(const char* s,std::size_t size,std::size_t row,
                               std::size_t width,TextScreenMode mode) {
    width=std::max<std::size_t>(width,1);
    if(!has_non_ascii(s,size)) {
        const auto start=std::min(size,row*width),end=std::min(size,start+width);
        return {start,end,end-start};
    }
    VisualSlice slice{};std::size_t current=0,col=0;
    for(std::size_t i=0;i<size;) {
        const auto c=decode(s+i,size-i);
        const auto cells=std::min<std::size_t>(width,mode==TextScreenMode::Text16 ? columns(c.codepoint) : 1);
        if(col+cells>width) {
            if(current==row) { slice.end=i;slice.columns=col;return slice; }
            ++current;col=0;
        }
        if(current==row && col==0) slice.begin=i;
        col+=cells;i+=c.bytes;
        if(current==row) { slice.end=i;slice.columns=col; }
    }
    if(row>current) return {size,size,0};
    return slice;
}
inline std::size_t visual_offset(const char* s,std::size_t size,std::size_t row,std::size_t column,
                                 std::size_t width,TextScreenMode mode) {
    auto slice=visual_slice(s,size,row,width,mode);
    std::size_t col=0,i=slice.begin;
    while(i<slice.end) {
        const auto c=decode(s+i,size-i);
        const auto cells=mode==TextScreenMode::Text16 ? columns(c.codepoint) : 1;
        if(col+cells>column) return i;
        const auto n=i+c.bytes;
        if(n==slice.end && n<size) return i;
        col+=cells;i=n;
    }
    return i;
}
// Serial UTF-8 bytes are tagged outside the built-in keyboard key namespace.
constexpr int kSerialTextByte = 0x100;
inline bool text_byte_event(int event) { return event>=0x180 && event<=0x1ff; }
struct InputCharacter {
    char bytes[4] = {};
    unsigned used=0,expected=0;
    void reset() { used=expected=0; }
    // One complete codepoint per insertion, never exposing a partial sequence.
    bool feed(int event, const char*& text, std::size_t& size) {
        text=nullptr;size=0;
        if(event>=32 && event<=126) { reset();bytes[0]=char(event);text=bytes;size=1;return true; }
        if(!text_byte_event(event)) { reset();return false; }
        const auto b=static_cast<unsigned char>(event);
        if(used && (b&0xc0)!=0x80) reset();
        if(!used) {
            expected=b>=0xc2 && b<=0xdf ? 2 : b>=0xe0 && b<=0xef ? 3 : b>=0xf0 && b<=0xf4 ? 4 : 0;
            if(!expected) return false;
        }
        bytes[used++]=char(b);
        if(used<expected) return false;
        const auto c=decode(bytes,used);
        const auto count=used;reset();
        if(!c.valid) return false;
        text=bytes;size=count;return true;
    }
};
}
