#include "image_io.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
#include <cstring>
#include <cstdint>
#include <cerrno>
namespace {
void word(std::vector<std::uint8_t>& b,unsigned at,std::uint32_t value) {for(unsigned i=0;i<4;++i)b[at+i]=static_cast<std::uint8_t>(value>>(8*i));}
std::vector<std::uint8_t> bmp(unsigned w,unsigned h,bool top=false,unsigned dib=40) {
    const auto stride=(w*3+3)&~3u;std::vector<std::uint8_t> b(14+dib+stride*h);
    b[0]='B';b[1]='M';word(b,2,b.size());word(b,10,14+dib);word(b,14,dib);word(b,18,w);word(b,22,top?-h:h);
    b[26]=1;b[28]=24;word(b,34,stride*h);
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
        const auto at=14+dib+(top?y:h-1-y)*stride+x*3;b[at]=x;b[at+1]=y;b[at+2]=x+y;
    }
    return b;
}
FILE* file(const std::vector<std::uint8_t>& b) {
    FILE* f=std::tmpfile();assert(f);assert(std::fwrite(b.data(),1,b.size(),f)==b.size());std::rewind(f);return f;
}
struct Drawn {int rows=0,x=-1,y=-1,w=0;std::vector<std::uint8_t> first,last;};
void draw(void* context,int x,int y,const std::uint8_t* bgr,int n) {
    auto& d=*static_cast<Drawn*>(context);
    if(!d.rows){d.x=x;d.y=y;d.w=n;d.first.assign(bgr,bgr+n*3);}
    assert(d.x==x&&d.y+d.rows==y&&d.w==n);d.last.assign(bgr,bgr+n*3);++d.rows;
}
struct FailedSd { std::vector<std::uint8_t> bytes=bmp(3,2);off64_t position=0;unsigned fail_at=54; };
ssize_t failed_read(void* context,char* out,std::size_t count) {
    auto& card=*static_cast<FailedSd*>(context);
    if(card.position>=card.fail_at){errno=EIO;return -1;}
    count=std::min<std::size_t>(count,card.fail_at-card.position);
    std::memcpy(out,card.bytes.data()+card.position,count);card.position+=count;return count;
}
int failed_seek(void* context,off64_t* offset,int origin) {
    auto& card=*static_cast<FailedSd*>(context);
    const off64_t position=*offset+(origin==SEEK_END?static_cast<off64_t>(card.bytes.size()):origin==SEEK_CUR?card.position:0);
    if(position<0 || position>static_cast<off64_t>(card.bytes.size()))return -1;
    card.position=position;*offset=position;return 0;
}
}
int main() {
    using namespace rmb::image_io;
    for(bool top:{false,true})for(unsigned dib:{40u,108u,124u}) {
        for(auto size:std::vector<std::pair<unsigned,unsigned>>{{640,480},{3,2},{1,600},{800,1}}) {
            auto b=bmp(size.first,size.second,top,dib);auto* f=file(b);BmpInfo info;
            assert(!inspect_bmp(f,info)&&info.width==size.first&&info.height==size.second&&info.top_down==top&&info.dib==dib);
            Drawn d;assert(!preview_bmp(f,0,56,320,256,draw,&d));assert(d.rows>0&&d.rows<=256&&d.w>0&&d.w<=320);
            assert(d.first[0]==0&&d.first[1]==0);
            const auto source_last_x=(std::uint64_t(d.w-1)*size.first/d.w)&255;
            const auto source_last_y=(std::uint64_t(d.rows-1)*size.second/d.rows)&255;
            assert(d.last[(d.w-1)*3]==source_last_x&&d.last[1]==source_last_y);
            if(size.first==3)assert(d.w==3&&d.rows==2&&d.x==158&&d.y==183);
            std::fclose(f);
        }
    }
    auto rejects=[&](std::vector<std::uint8_t> bytes) {
        auto* f=file(bytes);Drawn d;assert(preview_bmp(f,0,56,320,256,draw,&d));assert(!d.rows);std::fclose(f);
    };
    for(auto field:std::vector<std::pair<unsigned,std::uint32_t>>{{14,39},{18,0},{22,0x80000000},{18,0x7fffffff},{10,1},{2,4},{30,1}}) {
        auto b=bmp(3,2);word(b,field.first,field.second);rejects(b);
    }
    auto wrong=bmp(3,2);wrong[28]=32;rejects(wrong);
    auto short_header=bmp(3,2);short_header.resize(30);rejects(short_header);
    auto short_pixels=bmp(640,480);short_pixels.pop_back();rejects(short_pixels);
    // Reported length is valid but the actual medium fails during pixel read.
    for(unsigned at:{0u,54u}) {
        FailedSd card;card.fail_at=at;
        cookie_io_functions_t callbacks{};callbacks.read=failed_read;callbacks.seek=failed_seek;
        FILE* f=fopencookie(&card,"rb",callbacks);assert(f);assert(!setvbuf(f,nullptr,_IONBF,0));
        Drawn d;const char* error=preview_bmp(f,0,56,320,256,draw,&d);
        assert(error&&std::ferror(f)&&!d.rows);std::fclose(f);
    }
    std::puts("BMP fit / 24bit DIB40/108/124 top-down/bottom-up / bounds PASS");
}
