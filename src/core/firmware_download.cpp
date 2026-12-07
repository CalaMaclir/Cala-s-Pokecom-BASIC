#include "firmware_download.hpp"
#include "uf2_update.hpp"
#include "file_path.hpp"
#include <cerrno>
#include <algorithm>
#include <initializer_list>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <new>

namespace rmb::web_update {
bool FirmwareDownload::open(const char* root,std::uint64_t free_bytes) {
    if(opened_)return fail("DOWNLOAD ALREADY STARTED");
    if(free_bytes<std::uint64_t(manifest_.bytes)+65536)return fail("NOT ENOUGH SD SPACE");
    // Only newly absent paths are used. Existing user programs, staging files
    // and interrupted downloads are never overwritten or auto-deleted.
    for(unsigned i=0;i<100;++i) {
        char stem[24],path[192];struct stat st{};bool vacant=true;
        std::snprintf(stem,sizeof(stem),"CPBWEB%02u",i);
        for(const char* extension:{"UF2","TMP","BAK"}) {
            std::snprintf(relative_,sizeof(relative_),"%s.%s",stem,extension);
            if(!file_paths::physical(root,relative_,path,sizeof(path)))return fail("BAD DOWNLOAD PATH");
            if(stat(path,&st)==0){vacant=false;break;}
            if(errno!=ENOENT)return fail("SD PATH ACCESS ERROR");
        }
        if(!vacant)continue;
        std::snprintf(relative_,sizeof(relative_),"%s.UF2",stem);
        if(!writer_.open(relative_,stem,root))return fail(writer_.error());
        opened_=true;return true;
    }
    return fail("REMOVE OLD CPBWEB FILES FIRST");
}
bool FirmwareDownload::flush_batch() {
    if(!pending_)return true;
    const auto start=tick();
    const bool ok=writer_.write(batch_,pending_);
    metrics_.write_us+=tick()-start;++metrics_.write_calls;
    if(!ok)return fail(writer_.error());
    pending_=0;return true;
}
bool FirmwareDownload::write(const std::uint8_t* bytes,std::size_t count) {
    if(!opened_)return fail("DOWNLOAD NOT STARTED");
    if(!bytes && count)return fail("INVALID DOWNLOAD DATA");
    const auto start=tick();const bool valid=integrity_.feed(bytes,count);
    metrics_.hash_us+=tick()-start;
    if(!valid)return fail("UF2 SIZE LIMIT");
    while(count) {
        const auto take=std::min(count,batch_bytes-pending_);
        std::memcpy(batch_+pending_,bytes,take);pending_+=take;bytes+=take;count-=take;
        if(pending_==batch_bytes && !flush_batch())return false;
    }
    return true;
}
bool FirmwareDownload::verify_and_commit(Progress progress,void* context,firmware_update::VerifiedFirmware* result) {
    if(result && (result->ready_ || result->release_))return fail("VERIFICATION RESULT ALREADY USED");
    if(!opened_)return fail("DOWNLOAD NOT STARTED");
    if(progress && !progress(context,0,manifest_.bytes))return fail("CANCELLED / SD REMOVED");
    const auto hash_start=tick();const auto* hash_error=integrity_.finish();
    metrics_.hash_us+=tick()-hash_start;
    if(hash_error)return fail(hash_error);
    if(!flush_batch())return false;
    const auto seal_start=tick();const bool sealed=writer_.seal();
    metrics_.seal_us+=tick()-seal_start;
    if(!sealed)return fail(writer_.error());
    if(result) {
        result->checksums_.reset(new(std::nothrow) std::uint32_t[manifest_.bytes/512]);
        if(!result->checksums_)return fail("UPDATE PLAN MEMORY UNAVAILABLE");
    }
    FILE* file=std::fopen(writer_.staging_path(),"rb");
    if(!file)return fail("CANNOT VERIFY SD FILE");
    struct Reader {
        FILE* file;Integrity disk_hash;Progress progress;void* context;
        FirmwareDownload* owner;
        std::uint32_t bytes,offset=0;std::size_t available=0,used=0;
        bool cancelled=false;
    } reader{file,Integrity(manifest_),progress,context,this,manifest_.bytes};
    uf2_update::Plan plan;
    const auto scan_start=tick();
    const char* error=uf2_update::inspect([](void* p,std::uint32_t block,std::uint8_t out[512]) {
        auto& r=*static_cast<Reader*>(p);auto& owner=*r.owner;
        // Shared inspector visits physical blocks sequentially, including SDK
        // metadata. Reuse the now-empty write buffer for 8 KiB readback batches.
        if(block*512!=r.offset || r.cancelled)return false;
        if(r.used==r.available) {
            if(r.progress && !r.progress(r.context,r.offset,r.bytes)){r.cancelled=true;return false;}
            r.available=std::min<std::size_t>(batch_bytes,r.bytes-r.offset);r.used=0;
            const auto read_start=owner.tick();
            const auto got=std::fread(owner.batch_,1,r.available,r.file);
            owner.metrics_.read_us+=owner.tick()-read_start;++owner.metrics_.read_calls;
            if(got!=r.available)return false;
            const auto hash_start=owner.tick();const bool ok=r.disk_hash.feed(owner.batch_,got);
            owner.metrics_.read_hash_us+=owner.tick()-hash_start;
            if(!ok)return false;
        }
        if(r.available-r.used<512)return false;
        std::memcpy(out,owner.batch_+r.used,512);r.used+=512;r.offset+=512;return true;
    },&reader,manifest_.bytes,plan,result?result->checksums_.get():nullptr,manifest_.bytes/512);
    metrics_.scan_us+=tick()-scan_start;
    if(!error && std::fgetc(file)!=EOF)error="SD FILE SIZE CHANGED";
    if(std::fclose(file)!=0 && !error)error="SD READBACK FAILED";
    if(reader.cancelled)return fail("CANCELLED / SD REMOVED");
    if(error)return fail(error);
    const auto disk_finish=tick();error=reader.disk_hash.finish();
    metrics_.read_hash_us+=tick()-disk_finish;
    if(error)return fail(error);
    char build[16];std::snprintf(build,sizeof(build),"%lu",static_cast<unsigned long>(manifest_.build));
    if(!plan.explicit_identity || std::strcmp(plan.version,manifest_.version) || std::strcmp(plan.build,build))return fail("MANIFEST / UF2 IDENTITY MISMATCH");
    if(progress && !progress(context,manifest_.bytes,manifest_.bytes))return fail("CANCELLED / SD REMOVED");
    if(!writer_.commit())return fail(writer_.error());
    if(result) {
        result->plan_=plan;result->bytes_=manifest_.bytes;
        std::snprintf(result->path_,sizeof(result->path_),"%s",relative_);result->ready_=true;
    }
    opened_=false;error_=nullptr;return true;
}
}
