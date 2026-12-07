#pragma once
#include "web_update_core.hpp"
#include "safe_file.hpp"
#include "verified_firmware.hpp"

namespace rmb::web_update {
// A downloaded file is published only after streamed AND disk-readback hashes,
// the shared UF2 validator and manifest/image identity all agree.
class FirmwareDownload {
public:
    using Clock=std::uint64_t (*)();
    struct Metrics {
        std::uint64_t hash_us=0,write_us=0,seal_us=0;
        std::uint32_t write_calls=0;
        std::uint64_t read_us=0,read_hash_us=0,scan_us=0;
        std::uint32_t read_calls=0;
    };
    static constexpr std::size_t batch_bytes=8192;
    explicit FirmwareDownload(const Manifest& manifest,Clock clock=nullptr)
        :manifest_(manifest),integrity_(manifest),clock_(clock) {}
    const Metrics& metrics() const {return metrics_;}
    bool open(const char* root,std::uint64_t free_bytes);
    bool write(const std::uint8_t*,std::size_t);
    // Progress returns false to cancel; it also lets the device check SD state.
    using Progress=bool (*)(void*,std::uint32_t,std::uint32_t);
    bool verify_and_commit(Progress,void*,firmware_update::VerifiedFirmware* result=nullptr);
    const char* error() const {return error_;}
    const char* path() const {return relative_;}
    std::uint32_t bytes() const {return integrity_.bytes();}
private:
    const Manifest& manifest_;Integrity integrity_;SafeFileWriter writer_;
    char relative_[32]{};
    const char* error_="DOWNLOAD NOT STARTED";
    bool opened_=false;
    Clock clock_;
    Metrics metrics_;
    // FirmwareDownload is heap-owned on the device; never put this on its stack.
    std::uint8_t batch_[batch_bytes];
    std::size_t pending_=0;
    std::uint64_t tick() const {return clock_?clock_():0;}
    bool flush_batch();
    bool fail(const char* reason) {error_=reason;opened_=false;pending_=0;writer_.abort();return false;}
};
}
