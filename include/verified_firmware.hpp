#pragma once
#include "uf2_update.hpp"
#include <memory>
#include <cstring>

namespace rmb::web_update { class FirmwareDownload; }
namespace rmb::firmware_update {
// An in-memory, single-use result; never reconstruct one from a pathname.
// Its lifetime retains the original download's exclusive storage lock.
class VerifiedFirmware {
public:
    VerifiedFirmware()=default;
    VerifiedFirmware(const VerifiedFirmware&)=delete;
    VerifiedFirmware& operator=(const VerifiedFirmware&)=delete;
    ~VerifiedFirmware() {if(release_)release_();}
    const char* path() const {return path_;}
    std::uint32_t bytes() const {return bytes_;}
    const uf2_update::Plan& plan() const {return plan_;}
    const std::uint32_t* checksums() const {return checksums_.get();}
    // Called only while the downloading caller still owns the storage lock.
    bool retain_lock(void (*release)()) {
        if(!ready_ || release_ || !release)return false;
        release_=release;return true;
    }
    bool claim(const char* path) {
        if(!ready_ || claimed_ || !release_ || !path || std::strcmp(path,path_))return false;
        claimed_=true;return true;
    }
private:
    friend class rmb::web_update::FirmwareDownload;
    uf2_update::Plan plan_;
    std::unique_ptr<std::uint32_t[]> checksums_;
    std::uint32_t bytes_=0;
    char path_[32]{};
    bool ready_=false,claimed_=false;
    void (*release_)()=nullptr;
};
}
