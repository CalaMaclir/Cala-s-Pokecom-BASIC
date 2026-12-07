#include "update_progress.hpp"
#if defined(PICO_ON_DEVICE)
#include "pico.h"
#define PROGRESS_RAM(name) __no_inline_not_in_flash_func(name)
#else
#define PROGRESS_RAM(name) name
#endif
namespace rmb::update_progress {
namespace {
bool PROGRESS_RAM(send)(Display& d,bool data,const std::uint8_t* bytes,std::size_t size) {
    if(!d.enabled || !d.send || !d.send(d.context,data,bytes,size)) {d.enabled=false;return false;}
    return true;
}
bool PROGRESS_RAM(window)(Display& d,int x,int y,int w,int h) {
    std::uint8_t command=0x2a;
    std::uint8_t bounds[4]={static_cast<std::uint8_t>(x>>8),static_cast<std::uint8_t>(x),
        static_cast<std::uint8_t>((x+w-1)>>8),static_cast<std::uint8_t>(x+w-1)};
    if(!send(d,false,&command,1) || !send(d,true,bounds,4))return false;
    command=0x2b;bounds[0]=static_cast<std::uint8_t>(y>>8);bounds[1]=static_cast<std::uint8_t>(y);
    bounds[2]=static_cast<std::uint8_t>((y+h-1)>>8);bounds[3]=static_cast<std::uint8_t>(y+h-1);
    if(!send(d,false,&command,1) || !send(d,true,bounds,4))return false;
    command=0x2c;return send(d,false,&command,1);
}
void PROGRESS_RAM(rectangle)(Display& d,int x,int y,int w,int h,std::uint8_t r,std::uint8_t g,std::uint8_t b) {
    if(w<=0 || !window(d,x,y,w,h))return;
    std::uint8_t row[272*3];
    for(int col=0;col<w;++col){row[col*3]=r;row[col*3+1]=g;row[col*3+2]=b;}
    for(int at=0;at<h && d.enabled;++at)send(d,true,row,static_cast<std::size_t>(w)*3);
}
void PROGRESS_RAM(paint)(Display& d,int percent,int& prior,int y,bool verified) {
    if(percent==prior || !d.enabled)return;
    const int old=prior<0?0:prior*272/100,next=percent*272/100;
    if(prior<0)rectangle(d,24,y+20,272,12,32,48,64);
    if(next>old)rectangle(d,24+old,y+20,next-old,12,verified?0:64,verified?224:160,verified?128:255);
    if(!window(d,260,y,18,7))return;
    const unsigned numbers[3]={static_cast<unsigned>(percent/100),static_cast<unsigned>((percent/10)%10),static_cast<unsigned>(percent%10)};
    std::uint8_t row[18*3];
    for(unsigned at=0;at<7 && d.enabled;++at) {
        for(unsigned col=0;col<18;++col) {
            const bool lit=col%6<5 && (d.digits[numbers[col/6]][at]&(16u>>(col%6)));
            for(unsigned component=0;component<3;++component)row[col*3+component]=lit?255:0;
        }
        send(d,true,row,sizeof(row));
    }
    prior=percent;
}
}
void initialize(Display& d,void* context,Send transport) {
    static constexpr std::uint8_t font[10][7]={
        {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
        {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},{14,17,17,15,1,1,14}};
    d.context=context;d.send=transport;d.written=d.verified=-1;d.enabled=true;
    for(unsigned digit=0;digit<10;++digit)for(unsigned row=0;row<7;++row)d.digits[digit][row]=font[digit][row];
}
void PROGRESS_RAM(render)(Display& d,std::uint32_t written,std::uint32_t verified,std::uint32_t total) {
    if(!total || total>4194304 || written>total || verified>written){d.enabled=false;return;}
    paint(d,static_cast<int>(written*100/total),d.written,112,false);
    paint(d,static_cast<int>(verified*100/total),d.verified,168,true);
}
}
