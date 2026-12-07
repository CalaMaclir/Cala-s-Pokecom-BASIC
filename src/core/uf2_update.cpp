#include "uf2_update.hpp"
#include <cstring>
#include <algorithm>
#if defined(PICO_ON_DEVICE)
#include "pico.h"
#define UF2_RAM(name) __no_inline_not_in_flash_func(name)
#else
#define UF2_RAM(name) name
#endif
namespace rmb::uf2_update {
namespace {
std::uint32_t word(const std::uint8_t* p) {
    return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
}
bool magic(const std::uint8_t* p) {
    return word(p)==0x0a324655 && word(p+4)==0x9e5d5157 && word(p+508)==0x0ab16f30;
}
bool safe_string(const char* text,std::size_t n) {
    for(std::size_t i=0;i<n;++i) {
        if(!text[i]) return i!=0;
        if(static_cast<unsigned char>(text[i])<32 || static_cast<unsigned char>(text[i])>126) return false;
    }
    return false;
}
bool contains(const std::uint8_t* bytes,std::size_t n,const char* marker) {
    const auto length=std::strlen(marker);
    for(std::size_t i=0;i+length<=n;++i) if(!std::memcmp(bytes+i,marker,length))return true;
    return false;
}
}
std::uint32_t UF2_RAM(checksum)(const std::uint8_t* bytes,std::size_t length) {
    std::uint32_t crc=0xffffffff;
    for(std::size_t i=0;i<length;++i) {
        crc^=bytes[i];for(int b=0;b<8;++b) crc=(crc>>1)^(0xedb88320u&-(crc&1u));
    }
    return ~crc;
}
const char* inspect(ReadBlock read,void* context,std::uint64_t size,Plan& output,
                    std::uint32_t* checksums,std::size_t capacity,InspectProgress progress) {
    output={};
    if(!read || !size || size%512 || size>std::uint64_t(max_blocks+1)*512) return "TRUNCATED / OVERSIZE UF2";
    std::uint8_t block[512],window[352]{};
    Plan plan;bool banner=false,copyright=false,board=false,identity=false;
    const auto physical_blocks=static_cast<std::uint32_t>(size/512);
    if(progress)progress(context,0,physical_blocks);
    for(std::uint32_t physical=0;physical<physical_blocks;++physical) {
        if(!read(context,physical,block)) return "UF2 READ ERROR";
        if(!magic(block)) return "BAD UF2 MAGIC";
        const auto flags=word(block+8),address=word(block+12),payload=word(block+16);
        const auto number=word(block+20),count=word(block+24),family=word(block+28);
        // The SDK's optional leading RISC-V ignore-family block is not part
        // of the ARM image or its block count. Never write its 0x10ffff00 address.
        if(physical==0 && flags==0xa000 && family==0xe48bff57) {
            if(address!=0x10ffff00 || payload!=256 || number!=0 || count!=2) return "BAD SDK UF2 METADATA";
            for(unsigned i=32;i<288;++i) if(block[i]!=0xef) return "BAD SDK UF2 METADATA";
            plan.file_first_block=1;
            if(progress && physical_blocks>1)progress(context,1,physical_blocks);
            continue;
        }
        if(flags!=0x2000 || family!=arm_family) return "WRONG UF2 FAMILY / FLAGS";
        if(payload!=payload_bytes) return "UNSUPPORTED UF2 PAYLOAD";
        const auto index=physical-plan.file_first_block;
        if(!index) {
            if(!count || count>max_blocks || count!=physical_blocks-plan.file_first_block) return "UF2 BLOCK COUNT / MISSING BLOCK";
            if(checksums && capacity<count) return "UF2 PLAN CAPACITY";
            plan.blocks=count;
            plan.erase_bytes=((count*payload_bytes+sector_bytes-1)/sector_bytes)*sector_bytes;
            if(plan.erase_bytes>firmware_flash::image_limit) return "UF2 OVERLAPS BLUETOOTH / RESERVED FLASH";
            const auto sp=word(block+32),reset=word(block+36);
            if(sp<0x20000000 || sp>0x20082000 || (sp&7) || !(reset&1) ||
               (reset&~1u)<flash_base || (reset&~1u)>=flash_base+count*payload_bytes) return "BAD CPB VECTOR TABLE";
        }
        if(count!=plan.blocks || number!=index) return "UF2 MISSING / DUPLICATE / REORDERED BLOCK";
        if(address!=flash_base+index*payload_bytes || address>flash_base+flash_bytes-payload_bytes) return "UF2 ADDRESS / CONFLICT / RANGE";
        if(checksums) checksums[index]=checksum(block,512);
        std::memcpy(window+96,block+32,256);
        banner|=contains(window,sizeof(window),"Cala's Pokecom BASIC");
        copyright|=contains(window,sizeof(window),"Copyright (C) 2026 Cala Maclir");
        board|=contains(window,sizeof(window),"PicoCalc / Raspberry Pi Pico 2 W");
        for(std::size_t at=0;at+sizeof(Identity)<=sizeof(window);++at) {
            if(std::memcmp(window+at,"CPB-SDUPDATE-V1",15))continue;
            Identity item;std::memcpy(&item,window+at,sizeof(item));
            // An identity fully in the 96-byte carry was checked last time.
            if(at+sizeof(item)<=96) continue;
            // The parser itself contains the marker string. A bare marker
            // without the structured product field is not image metadata.
            if(static_cast<unsigned char>(item.marker[15])!=0xa5 || !safe_string(item.product,sizeof(item.product)) || std::strcmp(item.product,"CPB-Pico2W"))continue;
            if(identity ||
               item.flash_limit!=flash_bytes || item.data_layout!=0 ||
               !safe_string(item.version,sizeof(item.version)) || !safe_string(item.build,sizeof(item.build))) return "INVALID CPB IDENTITY";
            std::memcpy(plan.version,item.version,16);std::memcpy(plan.build,item.build,16);identity=true;
        }
        std::memmove(window,window+256,96);
        if(progress && physical+1<physical_blocks)progress(context,physical+1,physical_blocks);
    }
    if(!plan.blocks || (!identity && !(banner&&copyright&&board))) return "NOT A CPB IMAGE";
    plan.explicit_identity=identity;output=plan;
    if(progress)progress(context,physical_blocks,physical_blocks);
    return nullptr;
}
WriteResult UF2_RAM(write)(const Plan& plan,const std::uint32_t* checksums,Workspace& work,Writer io) {
    // Only fixed 4KiB / 512-byte buffers. Fill every sector before erasing it;
    // subsequent writes never erase an earlier payload. The last gap is 0xff.
    if(!plan.blocks || plan.blocks>max_blocks || !checksums ||
       plan.erase_bytes!=((plan.blocks*payload_bytes+sector_bytes-1)/sector_bytes)*sector_bytes ||
       plan.erase_bytes>firmware_flash::image_limit) return WriteResult::InvalidPlan;
    if(io.progress)io.progress(io.context,0,0,plan.erase_bytes);
    for(std::uint32_t off=0;off<plan.erase_bytes;off+=sector_bytes) {
        for(auto& b:work.sector) b=0xff;
        for(std::uint32_t part=0;part<sector_bytes/payload_bytes;++part) {
            const auto index=off/payload_bytes+part;
            if(index>=plan.blocks) break;
            if(!io.read(io.context,index,work.block)) return WriteResult::ReadError;
            if(checksum(work.block,512)!=checksums[index]) return WriteResult::ChangedFile;
            for(unsigned at=0;at<payload_bytes;++at) work.sector[part*payload_bytes+at]=work.block[32+at];
        }
        if(!io.erase(io.context,off,sector_bytes)) return WriteResult::EraseError;
        if(!io.program(io.context,off,work.sector,sector_bytes)) return WriteResult::ProgramError;
        if(io.progress)io.progress(io.context,off+sector_bytes,off,plan.erase_bytes);
        if(!io.verify(io.context,off,work.sector,sector_bytes)) return WriteResult::VerifyError;
        if(io.progress)io.progress(io.context,off+sector_bytes,off+sector_bytes,plan.erase_bytes);
    }
    return WriteResult::Success;
}
}
