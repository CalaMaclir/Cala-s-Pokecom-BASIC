#include "web_firmware_update.hpp"
#include "development_crypto.hpp"
#include "https_client.hpp"
#include "tls_receive_queue.hpp"
#include "firmware_download.hpp"
#include "firmware_update.hpp"
#include "firmware_version.hpp"
#include "storage.hpp"
#include "network.hpp"
#include "platform.hpp"
#include "menu_window.hpp"
#include "bluetooth_files.hpp"
#include "ff.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#ifndef RMB_BUILD_NUMBER
#define RMB_BUILD_NUMBER "local"
#endif
namespace rmb::web_update {
namespace {
std::uint32_t now() {return platform::monotonic_millis();}
bool cancelled() {
    const auto key=menu_window::own_key(platform::poll_char());
    if(firmware_update::is_back(key)){menu_window::key_owner.consume(key);return true;}
    return false;
}
void message(const char* text) {
    menu_window::header("CPB WEB UPDATE","ESC: BACK");
    menu_window::row(4,text,0xffff80,0);
    while(true) {
        if(firmware_update::is_back(menu_window::get_char()))break;
    }
}
struct Lease {
    bool held=false;
    ~Lease(){release();}
    void release() {if(held){storage::unlock();held=false;}}
    bool acquire() {held=storage::try_lock();return held;}
};
// Key material and FatFs object stay off the retained foreground stack.
__attribute__((noinline)) const char* unlock_development(const Manifest& manifest,
        const EncryptedMetadata& encrypted,DevelopmentDecoder& decoder) {
    if(storage::owner()!=storage::Owner::Firmware || !storage::available() || !storage::card_present())return "SD NOT OWNED BY CPB";
    Lease lease;if(!lease.acquire())return "STORAGE BUSY";
    struct KeyFile {
        FIL file;std::uint8_t bytes[72]{};
        ~KeyFile(){crypto_wipe(this,sizeof(*this));}
    };
    std::unique_ptr<KeyFile> key(new(std::nothrow) KeyFile);
    if(!key)return "KEY MEMORY UNAVAILABLE";
    if(f_open(&key->file,"0:/CPB/KEYS/DEVKEY.BIN",FA_READ)!=FR_OK)return "DEVELOPMENT KEY REQUIRED";
    UINT got=0;const bool valid=f_size(&key->file)==sizeof(key->bytes) &&
        f_read(&key->file,key->bytes,sizeof(key->bytes),&got)==FR_OK && got==sizeof(key->bytes);
    const auto closed=f_close(&key->file);
    if(!valid || closed!=FR_OK)return "INVALID DEVELOPMENT KEY FILE";
    return decoder.open(manifest,encrypted,key->bytes)?nullptr:decoder.error();
}
struct UiProgress {
    std::uint32_t drawn=0;
    bool stopped=false;
    const char* failure=nullptr;
    const char* title;
    explicit UiProgress(const char* name):title(name) {
        menu_window::header(title,"ESC/TAB: CANCEL");
        menu_window::row(3,"FLASH IS NOT MODIFIED",0xffff80,0);
        menu_window::flush();
    }
    bool update(const TransferStats& stats,bool require_card) {
        if(cancelled()){stopped=true;failure="CANCELLED";}
        if(require_card && (storage::owner()!=storage::Owner::Firmware || !storage::card_present_fast())) {
            stopped=true;failure="SD REMOVED / OWNERSHIP LOST";
        }
        const auto time=now();
        if(time-drawn>=100 || (stats.length && stats.bytes==stats.length)) {
            drawn=time;char row[96];
            if(stats.length)std::snprintf(row,sizeof(row),"%lu / %lu bytes  %lu%%",static_cast<unsigned long>(stats.bytes),
                static_cast<unsigned long>(stats.length),static_cast<unsigned long>(std::uint64_t(stats.bytes)*100/stats.length));
            else std::snprintf(row,sizeof(row),"%lu bytes",static_cast<unsigned long>(stats.bytes));
            menu_window::row(5,row,0xffffff,0);
            const auto transfer=stats.elapsed_ms>stats.connection_ms?stats.elapsed_ms-stats.connection_ms:0;
            std::snprintf(row,sizeof(row),"%lu bytes/s  elapsed %lu.%lus",static_cast<unsigned long>(transfer?std::uint64_t(stats.bytes)*1000/transfer:0),
                static_cast<unsigned long>(stats.elapsed_ms/1000),static_cast<unsigned long>((stats.elapsed_ms%1000)/100));
            menu_window::row(7,row,0x80d0ff,0);menu_window::flush();
        }
        return !stopped;
    }
};
std::int64_t clock(int timezone,const char* server) {
    platform::DateTime dt;
    if(platform::get_datetime(dt)) {
        const auto value=utc_epoch(dt.year,dt.month,dt.day,dt.hour,dt.minute,dt.second,timezone);
        if(value>=0)return value;
    }
    menu_window::header("CPB WEB UPDATE","SYNC CLOCK - ESC: CANCEL");
    menu_window::row(4,"Valid time is required for certificates.",0xffff80,0);menu_window::flush();
    if(!network::ntp_start(0,server))return -1;
    while(network::operation_active()) {
        if(cancelled()){network::operation_cancel();return -1;}
        network::operation_poll();platform::sleep_millis(1);
    }
    network::NetworkDateTime result;
    if(!network::ntp_result(result))return -1;
    return utc_epoch(result.year,result.month,result.day,result.hour,result.minute,result.second,0);
}
std::uint32_t current_build() {
    std::uint32_t value=0;
    for(const char* p=RMB_BUILD_NUMBER;*p;++p) {
        if(*p<'0'||*p>'9'||value>(UINT32_MAX-9)/10)return 0;
        value=value*10+*p-'0';
    }
    return value;
}
bool confirm(const Manifest& target,Availability availability) {
    menu_window::header("CPB WEB UPDATE","UP/DOWN: SELECT  ENTER: OK  ESC: CANCEL");
    char row[96];
    std::snprintf(row,sizeof(row),"Channel : %s",channel_name(target.channel));menu_window::row(3,row,0xffffff,0);
    std::snprintf(row,sizeof(row),"Current : v%s Build %s",RMB_VERSION,RMB_BUILD_NUMBER);menu_window::row(5,row,0xffffff,0);
    std::snprintf(row,sizeof(row),"Latest  : v%s Build %lu",target.version,static_cast<unsigned long>(target.build));menu_window::row(6,row,0xffffff,0);
    menu_window::row(7,"Signature: VERIFIED",0x80ff80,0);
    menu_window::row(8,availability_name(availability),0xffff80,0);
    if(target.channel==Channel::Development)menu_window::row(9,"DEVELOPMENT: MAY NOT BE HARDWARE ACCEPTED",0xff8080,0);
    if(availability==Availability::Downgrade || availability==Availability::ChannelSwitch)
        menu_window::row(10,"Saved data may not work. Back up SD first.",0xff8080,0);
    menu_window::row(12,"Download and check?",0xffffff,0);
    firmware_update::Confirmation choice;
    while(true) {
        const bool selected=choice.update_selected();
        menu_window::row(14,selected?"  Cancel":"> Cancel",0xffffff,selected?0:0x305070,!selected);
        menu_window::row(15,selected?"> Download":"  Download",0xffffff,selected?0x305070:0,selected);
        const auto result=choice.process(menu_window::get_char(),platform::shift_held(),platform::last_key_repeat());
        if(result==firmware_update::Decision::Cancel)return false;
        if(result==firmware_update::Decision::Update)return true;
    }
}
bool fetch(std::int64_t epoch,const char* url,Sink sink,void* context,std::uint32_t limit,
           UiProgress& ui,bool card,TransferStats& stats,TransferWaitMetrics& waits,const char*& error) {
    error=nullptr;waits={};
    auto stream=make_pico_tls_stream(epoch);
    if(!stream){error="TLS MEMORY UNAVAILABLE";return false;}
    std::unique_ptr<HttpsTransfer> transfer(new(std::nothrow) HttpsTransfer(*stream,sink,context,limit,now()));
    if(!transfer){error="HTTP MEMORY UNAVAILABLE";return false;}
    if(transfer->begin(url,now())) {
        TransferPacer pacer(now());
        while(true) {
            auto display=transfer->stats();if(card && !display.length)display.length=limit;
            if(!transfer->poll(now(),!ui.update(display,card)))break;
            const bool productive=transfer->made_progress();
            if(pacer.should_wait(productive,now())) {
                const auto start=platform::monotonic_micros();platform::sleep_millis(1);
                const auto elapsed=platform::monotonic_micros()-start;
                if(productive){waits.burst_us+=elapsed;++waits.burst_calls;}
                else {waits.idle_us+=elapsed;++waits.idle_calls;}
            }
        }
    }
    stats=transfer->stats();
    if(!transfer->succeeded()){error=ui.failure?ui.failure:transfer->error()?transfer->error():"HTTPS FAILED";return false;}
    return true;
}
// Keep the diagnostic formatting buffer off the retained download frame.
// This runs after TLS teardown; it is not part of the handshake call chain.
__attribute__((noinline)) void report_stats(const TransferStats& stats,std::uint32_t write_ms,std::uint32_t verification,
        const FirmwareDownload::Metrics& io,const TransferWaitMetrics& waits) {
    if(platform::terminal_console_enabled()) {
        char report[192];const auto memory=tls_memory();
        std::snprintf(report,sizeof(report),"WEB UPDATE bytes=%lu connect_ms=%lu total_ms=%lu sd_write_ms=%lu verify_ms=%lu tls_peak=%lu tls_live=%lu\r\n",
            static_cast<unsigned long>(stats.bytes),static_cast<unsigned long>(stats.connection_ms),static_cast<unsigned long>(stats.elapsed_ms),
            static_cast<unsigned long>(write_ms),static_cast<unsigned long>(verification),static_cast<unsigned long>(memory.peak),static_cast<unsigned long>(memory.current));
        platform::serial_put_string_raw(report);
        const auto metrics=tls_transfer_metrics();
        std::snprintf(report,sizeof(report),"WEB RX polls=%lu empty_reads=%lu tls_reads=%lu tls_read_us=%lu queue_peak=%lu backpressure=%lu\r\n",
            static_cast<unsigned long>(stats.polls),static_cast<unsigned long>(stats.empty_reads),
            static_cast<unsigned long>(metrics.read_calls),static_cast<unsigned long>(metrics.read_us),
            static_cast<unsigned long>(metrics.queue_peak),static_cast<unsigned long>(metrics.backpressure));
        platform::serial_put_string_raw(report);
        std::snprintf(report,sizeof(report),"WEB IO hash_us=%llu write_us=%llu seal_us=%llu write_calls=%lu batch_bytes=%lu\r\n",
            static_cast<unsigned long long>(io.hash_us),static_cast<unsigned long long>(io.write_us),
            static_cast<unsigned long long>(io.seal_us),static_cast<unsigned long>(io.write_calls),
            static_cast<unsigned long>(FirmwareDownload::batch_bytes));
        platform::serial_put_string_raw(report);
        std::snprintf(report,sizeof(report),"WEB WAIT idle_us=%llu burst_us=%llu idle_calls=%lu burst_calls=%lu\r\n",
            static_cast<unsigned long long>(waits.idle_us),static_cast<unsigned long long>(waits.burst_us),
            static_cast<unsigned long>(waits.idle_calls),static_cast<unsigned long>(waits.burst_calls));
        platform::serial_put_string_raw(report);
        std::snprintf(report,sizeof(report),"WEB VERIFY read_us=%llu hash_us=%llu scan_us=%llu read_calls=%lu\r\n",
            static_cast<unsigned long long>(io.read_us),static_cast<unsigned long long>(io.read_hash_us),
            static_cast<unsigned long long>(io.scan_us),static_cast<unsigned long>(io.read_calls));
        platform::serial_put_string_raw(report);
    }
}
bool download_impl(Channel channel,int timezone,const char* ntp,std::unique_ptr<firmware_update::VerifiedFirmware>& output) {
    menu_window::Lease window;
    output.reset();
    if(!network::connected() || network::operation_active()){message("CONNECT WI-FI FIRST");return false;}
    if(bluetooth_files::active() || platform::audio_diagnostics().file_active || platform::audio_playing()) {message("STOP FILE TRANSFER / AUDIO FIRST");return false;}
    const auto epoch=clock(timezone,ntp);
    const auto epoch_time=now();
    if(epoch<0){message("CLOCK INVALID - CHECK RTC / NTP");return false;}
    // Bound the manifest buffer and release it before the multi-MB transfer.
    struct ManifestInput {
        char data[max_manifest+1]{};std::size_t size=0;
    };
    struct Target { Manifest manifest;TransferStats stats;TransferWaitMetrics waits;EncryptedMetadata encryption;std::unique_ptr<DevelopmentDecoder> decoder; };
    std::unique_ptr<Target> target_storage(new(std::nothrow) Target);
    if(!target_storage){message("MANIFEST MEMORY UNAVAILABLE");return false;}
    auto& target=target_storage->manifest;auto& stats=target_storage->stats;const char* transfer_error=nullptr;
    {
        std::unique_ptr<ManifestInput> input(new(std::nothrow) ManifestInput);
        if(!input){message("MANIFEST MEMORY UNAVAILABLE");return false;}
        UiProgress progress("GETTING UPDATE INFORMATION");
        if(!fetch(epoch,manifest_url(channel),[](void* context,const std::uint8_t* bytes,std::size_t count) {
            auto& in=*static_cast<ManifestInput*>(context);
            if(count>max_manifest-in.size)return false;
            std::memcpy(in.data+in.size,bytes,count);in.size+=count;return true;
        },input.get(),max_manifest,progress,false,stats,target_storage->waits,transfer_error)){message(transfer_error);return false;}
        if(const auto* error=parse_manifest(input->data,input->size,channel,target,&target_storage->encryption)){message(error);return false;}
    }
    if(channel==Channel::Development) {
        if(!target_storage->encryption.enabled){message("ENCRYPTED DEVELOPMENT REQUIRED");return false;}
        target_storage->decoder.reset(new(std::nothrow) DevelopmentDecoder);
        if(!target_storage->decoder){message("DECRYPTION MEMORY UNAVAILABLE");return false;}
        if(const auto* error=unlock_development(target,target_storage->encryption,*target_storage->decoder)){message(error);return false;}
    }
    const auto available=assess(target,RMB_VERSION,current_build(),
#if RMB_UPDATE_CHANNEL_STABLE
        Channel::Stable
#else
        Channel::Development
#endif
    );
    if(available==Availability::Incompatible || available==Availability::Current) {
        // Still show what was found even when installation is blocked.
        char row[96];std::snprintf(row,sizeof(row),"v%s Build %lu: %s",target.version,
            static_cast<unsigned long>(target.build),availability_name(available));message(row);return false;
    }
    if(!confirm(target,available))return false;
    if(storage::owner()!=storage::Owner::Firmware || !storage::available() || !storage::card_present()) {message("SD NOT OWNED BY CPB");return false;}
    Lease lease;if(!lease.acquire()){message("STORAGE BUSY");return false;}
    DWORD clusters=0;FATFS* volume=nullptr;
    if(f_getfree("0:",&clusters,&volume)!=FR_OK || !volume){message("CANNOT READ SD FREE SPACE");return false;}
    const std::uint64_t free_bytes=std::uint64_t(clusters)*volume->csize*512;
    std::unique_ptr<FirmwareDownload> file(new(std::nothrow) FirmwareDownload(target,platform::monotonic_micros));
    if(!file){message("DOWNLOAD MEMORY UNAVAILABLE");return false;}
    if(!file->open("/",free_bytes)){message(file->error());return false;}
    struct SinkContext {FirmwareDownload* file;DevelopmentDecoder* decoder;std::uint64_t write_us=0;} sink{file.get(),target_storage->decoder.get()};
    UiProgress progress("DOWNLOADING CPB UF2");
    if(!fetch(epoch+(now()-epoch_time)/1000,target.url,[](void* context,const std::uint8_t* bytes,std::size_t count) {
        auto& sink=*static_cast<SinkContext*>(context);
        if(storage::owner()!=storage::Owner::Firmware || !storage::card_present_fast())return false;
        const auto write=[](void* destination,const std::uint8_t* plain,std::size_t size) {
            auto& output=*static_cast<SinkContext*>(destination);
            const auto start=platform::monotonic_micros();const bool ok=output.file->write(plain,size);
            output.write_us+=platform::monotonic_micros()-start;return ok;
        };
        return sink.decoder?sink.decoder->feed(bytes,count,write,&sink):write(&sink,bytes,count);
    },&sink,target_storage->encryption.enabled?target_storage->encryption.bytes:target.bytes,progress,true,stats,target_storage->waits,transfer_error)){
        file.reset();lease.release();message(sink.decoder && sink.decoder->error()?sink.decoder->error():transfer_error);return false;
    }
    if(target_storage->decoder) {
        if(const auto* error=target_storage->decoder->finish()){message(error);return false;}
        target_storage->decoder.reset();
    }
    // fetch destroys TLS/HTTP buffers before SD validation and the Flash plan.
    std::unique_ptr<firmware_update::VerifiedFirmware> verified(new(std::nothrow) firmware_update::VerifiedFirmware);
    if(!verified){message("UPDATE PLAN MEMORY UNAVAILABLE");return false;}
    const auto started=now();UiProgress verify("VERIFYING SAVED UF2");
    if(!file->verify_and_commit([](void* context,std::uint32_t bytes,std::uint32_t total) {
        TransferStats current;current.bytes=bytes;current.length=total;
        return static_cast<UiProgress*>(context)->update(current,true);
    },&verify,verified.get())){message(file->error());return false;}
    const auto verification=now()-started;
    report_stats(stats,static_cast<std::uint32_t>(sink.write_us/1000),verification,file->metrics(),target_storage->waits);
    if(!verified->retain_lock(storage::unlock)){message("UPDATE LOCK HANDOFF FAILED");return false;}
    lease.held=false;output=std::move(verified);return true;
}
}
void bind() {service=download_impl;}
}

