#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rmb::utf8 {
struct Character { std::uint32_t codepoint; std::size_t bytes; bool valid; };
// Invalid bytes consume exactly one byte. This also preserves legacy CHR$(128..255)
// strings: character operations are bounded, while the original bytes survive.
inline Character decode(const char* s, std::size_t available) {
    if (!available) return {0,0,true};
    const auto c=static_cast<unsigned char>(s[0]);
    if(c<128)return {c,1,true};
    unsigned n=c>=0xc2&&c<=0xdf?2:c>=0xe0&&c<=0xef?3:c>=0xf0&&c<=0xf4?4:0;
    if(!n||available<n)return {0xfffd,1,false};
    std::uint32_t cp=c&((1u<<(7-n))-1);
    for(unsigned i=1;i<n;++i) {
        const auto b=static_cast<unsigned char>(s[i]);
        if((b&0xc0)!=0x80)return {0xfffd,1,false};
        cp=(cp<<6)|(b&63);
    }
    if(cp<(n==2?0x80u:n==3?0x800u:0x10000u)||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return {0xfffd,1,false};
    return {cp,n,true};
}
inline std::size_t encode(std::uint32_t cp,char out[4]) {
    if(cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))cp=0xfffd;
    if(cp<128){out[0]=char(cp);return 1;}
    unsigned n=cp<0x800?2:cp<0x10000?3:4;
    auto v=cp;for(unsigned i=n-1;i>0;--i){out[i]=char(0x80|(v&63));v>>=6;}
    out[0]=char((n==2?0xc0:n==3?0xe0:0xf0)|v);return n;
}
inline bool has_non_ascii(const char* s,std::size_t size) {
    std::size_t i=0;
    std::uint64_t high=0;
    for(;size-i>=sizeof(std::uint64_t);i+=sizeof(std::uint64_t)) {
        std::uint64_t word;std::memcpy(&word,s+i,sizeof(word));
        high|=word;
    }
    if(high&UINT64_C(0x8080808080808080))return true;
    for(;i<size;++i)if(static_cast<unsigned char>(s[i])>=128)return true;
    return false;
}
inline bool has_non_ascii(const char* s){return s&&has_non_ascii(s,std::strlen(s));}
inline std::size_t next(const char* s,std::size_t size,std::size_t offset) {
    return offset>=size?size:offset+decode(s+offset,size-offset).bytes;
}
inline std::size_t previous(const char* s,std::size_t size,std::size_t offset) {
    if(offset>size)offset=size;
    if(!offset)return 0;
    std::size_t start=offset-1;
    for(unsigned i=0;i<3&&start&&((static_cast<unsigned char>(s[start])&0xc0)==0x80);++i)--start;
    auto c=decode(s+start,offset-start);
    return c.valid&&start+c.bytes==offset?start:offset-1;
}
inline std::size_t count(const char* s,std::size_t size) {
    if(!has_non_ascii(s,size))return size;
    std::size_t n=0;for(std::size_t i=0;i<size;++n)i=next(s,size,i);return n;
}
inline std::size_t count(const char* s){return count(s,std::strlen(s));}
inline std::size_t offset(const char* s,std::size_t size,std::size_t index) {
    if(!has_non_ascii(s,size))return index<size?index:size;
    std::size_t i=0;while(index--&&i<size)i=next(s,size,i);return i;
}
inline bool valid(const char* s,std::size_t size) {
    for(std::size_t i=0;i<size;) {auto c=decode(s+i,size-i);if(!c.valid)return false;i+=c.bytes;}return true;
}
inline std::size_t prefix(const char* s,std::size_t size,std::size_t capacity) {
    if(size<=capacity)return size; // The ordinary ASCII/string-copy path needs no decoding.
    std::size_t i=0;while(i<size){auto end=next(s,size,i);if(end>capacity)break;i=end;}return i;
}
inline void copy(char* dst,std::size_t capacity,const char* src) {
    if(!capacity)return;
    const auto size=std::strlen(src),n=prefix(src,size,capacity-1);
    std::memcpy(dst,src,n);dst[n]=0;
}
// Future East Asian Width policy plugs in here. Combining sequences remain
// separate code points in Stage 2/3 (not grapheme clusters).
inline int columns(std::uint32_t cp){return cp<128 || (cp>=0xff61 && cp<=0xff9f) ? 1 : 2;}
// Streaming decoder for put_char, including bytes split across PRINT calls.
struct Stream {
    char buffer[4]{};unsigned used=0,expected=0;
    void reset(){used=expected=0;}
    template<class Emit> void feed(unsigned char byte,Emit emit) {
        if(used&&(byte&0xc0)!=0x80){emit(0xfffd);reset();}
        if(!used) {
            if(byte<128){emit(byte);return;}
            expected=byte>=0xc2&&byte<=0xdf?2:byte>=0xe0&&byte<=0xef?3:byte>=0xf0&&byte<=0xf4?4:0;
            if(!expected){emit(0xfffd);return;}
        }
        buffer[used++]=char(byte);
        if(used==expected){emit(decode(buffer,used).codepoint);reset();}
    }
};
}
