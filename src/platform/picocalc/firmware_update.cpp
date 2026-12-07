#include "firmware_update.hpp"
#include "uf2_update.hpp"
#include "update_progress.hpp"
#include "firmware_version.hpp"
#include "storage.hpp"
#include "platform.hpp"
#include "menu_window.hpp"
#include "file_path.hpp"
#include "ff.h"
#include "pico/bootrom.h"
#include "boot/picoboot_constants.h"
#include "pico/multicore.h"
#include "hardware/flash.h"
#include "hardware/dma.h"
#include "hardware/spi.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include <memory>
#include <new>
#include <cstdio>
#include <cstring>

#ifndef RMB_BUILD_NUMBER
#define RMB_BUILD_NUMBER "local"
#endif
namespace rmb::firmware_update {
namespace {
// Kept in every normal UF2. This is identification, not an electronic signature.
const uf2_update::Identity image_identity __attribute__((used)) = {
    {'C','P','B','-','S','D','U','P','D','A','T','E','-','V','1','\xA5'},
    "CPB-Pico2W",RMB_VERSION,RMB_BUILD_NUMBER,
    uf2_update::flash_bytes,0 // current CPB persists CFG/user data on SD, not flash
};
struct RawContext {
    const std::uint32_t* sectors;bool high_capacity;
    rom_connect_internal_flash_fn connect;
    rom_flash_exit_xip_fn exit_xip;
    rom_flash_range_erase_fn erase;
    rom_flash_range_program_fn program;
    rom_flash_flush_cache_fn flush;
    rom_flash_enter_cmd_xip_fn enter_xip;
    update_progress::Display* progress=nullptr;
};
bool __no_inline_not_in_flash_func(exchange)(std::uint8_t value,std::uint8_t& received) {
    auto* spi=spi_get_hw(spi0);
    unsigned timeout=1000000;
    while(!(spi->sr & SPI_SSPSR_TNF_BITS)) if(!--timeout)return false;
    spi->dr=value;timeout=1000000;
    while(!(spi->sr & SPI_SSPSR_RNE_BITS)) if(!--timeout)return false;
    received=static_cast<std::uint8_t>(spi->dr);return true;
}
void __no_inline_not_in_flash_func(deselect)() {
    gpio_put(17,1);std::uint8_t ignored;exchange(0xff,ignored);
}
bool __no_inline_not_in_flash_func(command)(unsigned cmd,std::uint32_t arg,std::uint8_t& response) {
    std::uint8_t bytes[6]={static_cast<std::uint8_t>(0x40|cmd),
        static_cast<std::uint8_t>(arg>>24),static_cast<std::uint8_t>(arg>>16),
        static_cast<std::uint8_t>(arg>>8),static_cast<std::uint8_t>(arg),0};
    unsigned crc=0;
    for(unsigned i=0;i<5;++i)for(int bit=7;bit>=0;--bit) {
        const bool toggle=((crc>>6)&1)!=((bytes[i]>>bit)&1);
        crc=(crc<<1)&0x7f;if(toggle)crc^=9;
    }
    bytes[5]=static_cast<std::uint8_t>((crc<<1)|1);
    gpio_put(17,0);std::uint8_t value=0;unsigned wait=200000;
    do { if(!exchange(0xff,value))return false; }while(value!=0xff && --wait);
    if(!wait)return false;
    for(auto byte:bytes) if(!exchange(byte,value))return false;
    for(unsigned i=0;i<16;++i) {
        if(!exchange(0xff,response))return false;
        if(!(response&0x80))return true;
    }
    return false;
}
bool __no_inline_not_in_flash_func(raw_read)(void* context,std::uint32_t index,std::uint8_t out[512]) {
    auto& raw=*static_cast<RawContext*>(context);
    const auto lba=raw.sectors[index];
    if(!raw.high_capacity && lba>UINT32_MAX/512)return false;
    std::uint8_t response=0;bool ok=command(17,raw.high_capacity?lba:lba*512,response)&&response==0;
    unsigned timeout=200000;
    while(ok && timeout--) {ok=exchange(0xff,response);if(response==0xfe)break;if(response!=0xff){ok=false;break;}}
    ok=ok && response==0xfe;
    for(unsigned i=0;ok && i<512;++i)ok=exchange(0xff,out[i]);
    if(ok)ok=exchange(0xff,response)&&exchange(0xff,response); // CRC32 below covers the UF2 block
    deselect();return ok;
}
bool __no_inline_not_in_flash_func(erase)(void* context,std::uint32_t offset,std::size_t size) {
    auto& raw=*static_cast<RawContext*>(context);
    raw.connect();raw.exit_xip();raw.erase(offset,size,4096,0x20);raw.flush();raw.enter_xip();return true;
}
bool __no_inline_not_in_flash_func(program)(void* context,std::uint32_t offset,const std::uint8_t* data,std::size_t size) {
    auto& raw=*static_cast<RawContext*>(context);
    raw.connect();raw.exit_xip();raw.program(offset,data,size);raw.flush();raw.enter_xip();return true;
}
bool __no_inline_not_in_flash_func(verify)(void*,std::uint32_t offset,const std::uint8_t* data,std::size_t size) {
    const auto* flash=reinterpret_cast<const volatile std::uint8_t*>(uf2_update::flash_base+offset);
    for(std::size_t i=0;i<size;++i) if(flash[i]!=data[i])return false;
    return true;
}
bool __no_inline_not_in_flash_func(lcd_send)(void*,bool data,const std::uint8_t* bytes,std::size_t size) {
    // SPI1 / GP13 CS / GP14 DC match the existing PicoCalc LCD transport.
    // Do not call the normal display driver, SDK SPI helpers or font services.
    auto* spi=spi_get_hw(spi1);
    gpio_put(14,data);gpio_put(13,0);bool ok=true;
    for(std::size_t at=0;ok && at<size;++at) {
        unsigned timeout=1000000;
        while(!(spi->sr&SPI_SSPSR_TNF_BITS))if(!--timeout){ok=false;break;}
        if(!ok)break;
        spi->dr=bytes[at];timeout=1000000;
        while(!(spi->sr&SPI_SSPSR_RNE_BITS))if(!--timeout){ok=false;break;}
        if(ok)(void)spi->dr;
    }
    unsigned timeout=1000000;
    while(spi->sr&SPI_SSPSR_BSY_BITS)if(!--timeout){ok=false;break;}
    gpio_put(13,1);return ok;
}
void __no_inline_not_in_flash_func(report_progress)(void* context,std::uint32_t written,std::uint32_t verified,std::uint32_t total) {
    auto& raw=*static_cast<RawContext*>(context);
    update_progress::render(*raw.progress,written,verified,total);
}
using RomReboot=int (*)(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t);
[[noreturn]] void __no_inline_not_in_flash_func(commit_update)(const uf2_update::Plan* plan,
    const std::uint32_t* checksums,uf2_update::Workspace* work,RawContext* context,RomReboot reboot) {
    uf2_update::Writer io{context,raw_read,erase,program,verify,report_progress};
    const auto result=uf2_update::write(*plan,checksums,*work,io);
    // Never return to overwritten CPB code, including on late SD/flash failure.
    // Both destinations are ROM-controlled; failure enters USB BOOTSEL.
    reboot((result==uf2_update::WriteResult::Success?REBOOT2_FLAG_REBOOT_TYPE_FLASH_UPDATE:REBOOT2_FLAG_REBOOT_TYPE_BOOTSEL)|REBOOT2_FLAG_NO_RETURN_ON_SUCCESS,10,
        result==uf2_update::WriteResult::Success?uf2_update::flash_base:0,0);
    while(true) __asm volatile("nop");
}
struct StorageLease { bool held;explicit StorageLease(bool acquire):held(acquire && storage::try_lock()){}~StorageLease(){if(held)storage::unlock();} };
void message(const char* text) {
    menu_window::header("CPB UPDATE","ESC: BACK");
    menu_window::row(4,text,0xffff80,0);
    while(true) {const int key=menu_window::get_char();if(is_back(key)){menu_window::key_owner.consume(key);break;}}
}
bool confirm(const char* title,const char* filename,const char* details,bool checked) {
    menu_window::header(title,"UP/DOWN: SELECT  ENTER: OK  ESC: CANCEL");
    menu_window::row(4,filename,0xffff80,0);
    menu_window::row(6,details,0xffffff,0);
    menu_window::row(8,checked?"Do not disconnect power or remove SD.":"No flash writes during checking.",0xff8080,0);
    menu_window::row(10,checked?"After start: no cancel. USB BOOTSEL recovery.":"Confirm Update again after the check.",0xff8080,0);
    Confirmation confirmation; // each dialog starts with Cancel, never inherited
    while(true) {
        const bool selected=confirmation.update_selected();
        menu_window::row(12,selected?"  Cancel":"> Cancel",0xffffff,selected?0:0x305070,!selected);
        menu_window::row(14,checked?(selected?"> Update CPB":"  Update CPB"):(selected?"> Check UF2":"  Check UF2"),
            selected?0xffffff:0xff8080,selected?0x305070:0,selected);
        const int key=menu_window::get_char();
        const auto decision=confirmation.process(key,platform::shift_held(),platform::last_key_repeat());
        if(decision==Decision::Cancel)return false;
        if(decision==Decision::Update)return true;
    }
}
struct CheckUi {
    CheckProgress progress;
    bool cancelled=false;
    explicit CheckUi(const char* filename,bool verified=false) {
        menu_window::header("CHECKING CPB UF2","ESC: CANCEL  -  FLASH IS NOT MODIFIED");
        menu_window::row(4,filename,0xffff80,0);
        menu_window::row(10,"After checking: Cancel / Update confirmation.",0xffffff,0);
        advance(verified?CheckStage::Map:CheckStage::Contents,0,1);
    }
    void advance(CheckStage stage,std::uint32_t done,std::uint32_t total) {
        if(!progress.advance(stage,done,total))return;
        char bar[32];progress.bar(bar,sizeof(bar));
        menu_window::row(6,progress.label(),0xffffff,0);
        menu_window::row(8,bar,0x80d0ff,0);
        // Nonblocking polling, limited to percentage changes, keeps checking
        // cancellable without an I2C keyboard transaction for every UF2 block.
        menu_window::flush();
        const int key=menu_window::own_key(platform::poll_char());
        if(is_back(key))cancelled=true;
    }
};
struct FileSource { FILE* file;CheckUi* ui; };
void update(const char* input,VerifiedFirmware* verified=nullptr) {
    menu_window::Lease dialog;
    if(storage::owner()!=storage::Owner::Firmware || !storage::available()) {message("SD IS NOT OWNED BY CPB");return;}
    // A Web result owns the original lock, not a cached filename/boolean.
    if(verified && (!storage::busy() || !verified->claim(input))) {message("INVALID WEB UPDATE HANDOFF");return;}
    StorageLease lease(!verified);if(!verified && !lease.held){message("STORAGE BUSY");return;}
    char relative[80],path[96];
    if(!file_paths::normalize(input,relative,sizeof(relative))) {message("BAD PATH");return;}
    if(!verified && !confirm("UPDATE CPB?",relative,"Check this UF2 before deciding to update.",false))return;
    CheckUi check(relative,verified!=nullptr);if(check.cancelled)return;
    const auto prep_start=platform::monotonic_millis();
    long bytes=verified?static_cast<long>(verified->bytes()):0;
    FILE* file=nullptr;
    if(!verified) {
        std::snprintf(path,sizeof(path),"/%s",relative);
        file=std::fopen(path,"rb");if(!file){message("CANNOT OPEN UF2");return;}
        const bool sized=std::fseek(file,0,SEEK_END)==0;bytes=sized?std::ftell(file):-1;
    }
    if(bytes<=0 || bytes%512 || std::uint64_t(bytes)>std::uint64_t(uf2_update::max_blocks+1)*512) {
        if(file)std::fclose(file);message("TRUNCATED / OVERSIZE UF2");return;
    }
    const auto physical=static_cast<std::uint32_t>(bytes/512);
    std::unique_ptr<std::uint32_t[]> tables(new(std::nothrow) std::uint32_t[physical*(verified?1:2)]);
    std::unique_ptr<uf2_update::Workspace> work(new(std::nothrow) uf2_update::Workspace);
    if(!tables || !work){if(file)std::fclose(file);message("UPDATE MEMORY UNAVAILABLE");return;}
    auto* lbas=tables.get();
    const auto* crcs=verified?verified->checksums():lbas+physical;
    uf2_update::Plan plan;
    if(verified)plan=verified->plan();
    else {
        FileSource source{file,&check};
        const char* error=uf2_update::inspect([](void* source,std::uint32_t block,std::uint8_t out[512]) {
            auto& input=*static_cast<FileSource*>(source);
            return !input.ui->cancelled && storage::card_present_fast() &&
                std::fseek(input.file,static_cast<long>(block)*512,SEEK_SET)==0 && std::fread(out,1,512,input.file)==512;
        },&source,bytes,plan,lbas+physical,physical,[](void* source,std::uint32_t done,std::uint32_t total) {
            static_cast<FileSource*>(source)->ui->advance(CheckStage::Contents,done,total);
        });
        if(std::fclose(file)!=0 && !error)error="UF2 READ ERROR";
        if(check.cancelled)return;
        if(error){message(error);return;}
    }
    const auto map_start=platform::monotonic_millis();
    // FatFs maps each 512-byte file block into its physical SD LBA BEFORE
    // erasing. No FAT/libc/device-driver code is called by the RAM worker.
    // .sect is the pinned FatFs R0.15 sector containing its single-byte read.
    std::unique_ptr<FIL> mapped_file(new(std::nothrow) FIL{});
    if(!mapped_file){message("UPDATE MAP MEMORY UNAVAILABLE");return;}
    auto& fat=*mapped_file;std::snprintf(path,sizeof(path),"0:/%s",relative);
    check.advance(CheckStage::Map,0,plan.blocks);if(check.cancelled)return;
    if(f_open(&fat,path,FA_READ)!=FR_OK){message("CANNOT MAP UF2 SECTORS");return;}
    bool mapped=f_size(&fat)==static_cast<FSIZE_t>(bytes);
    for(std::uint32_t i=0;mapped && !check.cancelled && i<plan.blocks;++i) {
        std::uint8_t one;UINT got=0;
        mapped=storage::card_present_fast() && f_lseek(&fat,FSIZE_t(i+plan.file_first_block)*512)==FR_OK &&
            f_read(&fat,&one,1,&got)==FR_OK && got==1 && fat.sect>0 && fat.sect<=UINT32_MAX;
        lbas[i]=static_cast<std::uint32_t>(fat.sect);
        if(mapped)check.advance(CheckStage::Map,i+1,plan.blocks);
    }
    if(f_close(&fat)!=FR_OK)mapped=false;
    if(check.cancelled)return;
    if(!mapped){message("UF2 SECTOR MAP / SD ERROR");return;}
    // Read OCR without changing the mounted card's mode, speed or CRC policy.
    std::uint8_t r1=0,ocr[4];bool ocr_ok=command(58,0,r1)&&r1==0;
    for(auto& value:ocr) if(ocr_ok)ocr_ok=exchange(0xff,value);
    deselect();if(!ocr_ok){message("SD CARD OCR ERROR");return;}
    RawContext raw{lbas,(ocr[0]&0x40)!=0,
        reinterpret_cast<rom_connect_internal_flash_fn>(rom_func_lookup_inline(ROM_FUNC_CONNECT_INTERNAL_FLASH)),
        reinterpret_cast<rom_flash_exit_xip_fn>(rom_func_lookup_inline(ROM_FUNC_FLASH_EXIT_XIP)),
        reinterpret_cast<rom_flash_range_erase_fn>(rom_func_lookup_inline(ROM_FUNC_FLASH_RANGE_ERASE)),
        reinterpret_cast<rom_flash_range_program_fn>(rom_func_lookup_inline(ROM_FUNC_FLASH_RANGE_PROGRAM)),
        reinterpret_cast<rom_flash_flush_cache_fn>(rom_func_lookup_inline(ROM_FUNC_FLASH_FLUSH_CACHE)),
        reinterpret_cast<rom_flash_enter_cmd_xip_fn>(rom_func_lookup_inline(ROM_FUNC_FLASH_ENTER_CMD_XIP))};
    if(!raw.connect || !raw.exit_xip || !raw.erase || !raw.program || !raw.flush || !raw.enter_xip) {message("ROM FLASH API UNAVAILABLE");return;}
    const auto raw_start=platform::monotonic_millis();
    check.advance(CheckStage::Readback,0,plan.blocks);if(check.cancelled)return;
    for(std::uint32_t i=0;i<plan.blocks;++i) {
        if(!raw_read(&raw,i,work->block) || uf2_update::checksum(work->block,512)!=crcs[i]) {message("UF2 RAW READ / FILE CHANGED");return;}
        check.advance(CheckStage::Readback,i+1,plan.blocks);if(check.cancelled)return;
    }
    if(verified && platform::terminal_console_enabled()) {
        char timing[144];const auto finished=platform::monotonic_millis();
        std::snprintf(timing,sizeof(timing),"WEB PREP map_ms=%lu raw_ms=%lu total_ms=%lu reused_contents=1\r\n",
            static_cast<unsigned long>(raw_start-map_start),static_cast<unsigned long>(finished-raw_start),
            static_cast<unsigned long>(finished-prep_start));
        platform::serial_put_string_raw(timing);
    }
    char details[112];std::snprintf(details,sizeof(details),"%ld bytes  Version %s  Build %s",bytes,plan.version,plan.build);
    if(!confirm("CHECK COMPLETE - UPDATE CPB?",relative,details,true))return;
    if(storage::owner()!=storage::Owner::Firmware || !storage::card_present_fast()){message("SD NO LONGER AVAILABLE");return;}
    // Resolve ROM entry while CPB is intact. Destructive execution has no
    // normal display, FatFs, heap, IRQ, other-core or asynchronous DMA dependency.
    auto reboot=reinterpret_cast<RomReboot>(rom_func_lookup_inline(ROM_FUNC_REBOOT));
    if(!reboot){message("ROM REBOOT UNAVAILABLE");return;}
    platform::audio_stop();platform::set_cursor_visible(false);
    update_progress::Display progress;
    update_progress::initialize(progress,nullptr,lcd_send);raw.progress=&progress;
    // Normalize the scroll origin and finish pending SPI1 streams while the
    // old code is intact. Afterwards all progress pixels come from SRAM.
    menu_window::release();platform::graphics_clear(0);
    platform::draw_legacy_text_rect(24,32,272,8,"UPDATING CPB",0xffffff,0);
    platform::draw_legacy_text_rect(24,56,272,16,relative,0xffff80,0);
    platform::draw_legacy_text_rect(24,80,272,16,details,0xffffff,0);
    platform::draw_legacy_text_rect(24,112,180,8,"WRITE",0xffffff,0);
    platform::draw_legacy_text_rect(282,112,12,8,"%",0xffffff,0);
    platform::draw_legacy_text_rect(24,168,180,8,"VERIFY",0xffffff,0);
    platform::draw_legacy_text_rect(282,168,12,8,"%",0xffffff,0);
    platform::draw_legacy_text_rect(24,224,272,16,"DO NOT DISCONNECT POWER OR REMOVE SD",0xff8080,0);
    platform::draw_legacy_text_rect(24,256,272,16,"NO CANCEL. RESTARTS AFTER VERIFICATION.",0xffffff,0);
    platform::graphics_flush();
    multicore_reset_core1();
    for(unsigned channel=0;channel<NUM_DMA_CHANNELS;++channel) dma_channel_abort(channel);
    watchdog_hw->ctrl=0;
    (void)save_and_disable_interrupts();
    commit_update(&plan,crcs,work.get(),&raw,reboot);
}
}
void bind() {
    // Keep the identity through both compiler and linker section collection.
    __asm volatile("" : : "r"(&image_identity) : "memory");
    service=[](const char* path){update(path);};
    verified_service=[](VerifiedFirmware& verified){update(verified.path(),&verified);};
}
}
