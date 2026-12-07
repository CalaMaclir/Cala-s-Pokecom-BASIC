#pragma once
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
using uint=unsigned int;
struct spi_inst_t {};
inline spi_inst_t test_spi;
inline spi_inst_t* spi1=&test_spi;
constexpr int SPI_MSB_FIRST=0,SPI_CPOL_0=0,SPI_CPHA_0=0;
inline uint spi_init(spi_inst_t*,uint hz){return hz;}
inline uint spi_set_baudrate(spi_inst_t*,uint hz){return hz;}
inline void spi_set_format(spi_inst_t*,uint,int,int,int){}

// LCD GRAM exists only in this host SPI transport seam. Production rendering
// still emits its real bounded windows/pixels, not a copied test rasterizer.
namespace popup_display_test {
inline bool dc=true,cs=true;
inline std::uint8_t command=0;
inline int x0=0,y0=0,x1=0,y1=0,offset=0;
inline std::vector<std::uint32_t> gram(320*480,0);
inline int pixel_writes=0;
inline int scroll_top=0,scroll_area=480,scroll_start=0;
inline std::size_t spi_bytes=0,spi_calls=0,address_windows=0;
inline bool read_dummy=false;
inline bool fail_reads=false;
inline int spi_write(const std::uint8_t* data,std::size_t length) {
    if(cs) return static_cast<int>(length);
    spi_bytes+=length;++spi_calls;
    if(!dc) { if(length==1){command=data[0];if(command==0x2c){offset=0;++address_windows;}if(command==0x2e){offset=0;read_dummy=true;}} return static_cast<int>(length); }
    if((command==0x2a || command==0x2b) && length==4) {
        const int first=(int(data[0])<<8)|data[1],last=(int(data[2])<<8)|data[3];
        if(command==0x2a){x0=first;x1=last;}else{y0=first;y1=last;}
    } else if(command==0x33 && length==6) {
        scroll_top=(int(data[0])<<8)|data[1];scroll_area=(int(data[2])<<8)|data[3];
    } else if(command==0x37 && length==2) {
        scroll_start=(int(data[0])<<8)|data[1];
    } else if(command==0x2c) {
        assert(length%3==0);
        assert(x0>=0 && x1<320 && y0>=0 && y1<480 && x0<=x1 && y0<=y1);
        for(std::size_t i=0;i<length;i+=3) {
            const int x=x0+offset%(x1-x0+1),y=popup_display_test::y0+offset/(x1-x0+1);
            assert(y<=y1);
            gram[y*320+x]=(std::uint32_t(data[i])<<16)|(std::uint32_t(data[i+1])<<8)|data[i+2];
            ++offset;++pixel_writes;
        }
    }
    return static_cast<int>(length);
}
}
inline int spi_write_blocking(spi_inst_t*,const std::uint8_t* data,std::size_t length) {
    return popup_display_test::spi_write(data,length);
}
inline int spi_read_blocking(spi_inst_t*,std::uint8_t,std::uint8_t* out,std::size_t length) {
    using namespace popup_display_test;
    if(fail_reads) return 0;
    if(command==0x2e && !cs) {
        if(read_dummy) { assert(length==1);out[0]=0;read_dummy=false;return 1; }
        assert(length%3==0);
        for(std::size_t i=0;i<length;i+=3) {
            const int x=x0+offset%(x1-x0+1),y=popup_display_test::y0+offset/(x1-x0+1);
            assert(x>=0 && x<320 && y>=0 && y<=popup_display_test::y1 && y<480);
            const auto color=gram[y*320+x];++offset;
            out[i]=static_cast<std::uint8_t>(color>>16);
            out[i+1]=static_cast<std::uint8_t>(color>>8);out[i+2]=static_cast<std::uint8_t>(color);
        }
    } else std::memset(out,0,length);
    return static_cast<int>(length);
}
