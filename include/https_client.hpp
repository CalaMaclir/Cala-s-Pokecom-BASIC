#pragma once
#include "web_update_core.hpp"
#include <memory>

namespace rmb::web_update {
enum class StreamState { Connecting, Ready, Closed, Failed };
// Only this adapter touches lwIP/Mbed TLS; the HTTP lifecycle is host-testable.
class SecureStream {
public:
    virtual ~SecureStream()=default;
    virtual bool open(const char* hostname)=0;
    virtual StreamState poll()=0;
    // >0 bytes, 0 retry, -1 terminal error. Certificate and hostname MUST be
    // verified before Ready; plaintext and certificate-less streams forbidden.
    virtual int read(std::uint8_t*,std::size_t)=0;
    virtual int write(const std::uint8_t*,std::size_t)=0;
    virtual void close()=0;
    virtual const char* error() const=0;
};
struct TransferWaitMetrics {
    std::uint64_t idle_us=0,burst_us=0;
    std::uint32_t idle_calls=0,burst_calls=0;
};
struct TransferStats {
    std::uint32_t bytes=0,length=0,connection_ms=0,elapsed_ms=0;
    unsigned redirects=0;
    std::uint32_t polls=0,empty_reads=0;
};
class HttpsTransfer {
public:
    HttpsTransfer(SecureStream&,Sink,void*,std::uint32_t limit,std::uint32_t now);
    ~HttpsTransfer();
    bool begin(const char* url,std::uint32_t now);
    // Returns true while work remains. Every terminal path closes transport.
    bool poll(std::uint32_t now,bool cancel=false);
    bool succeeded() const {return done_ && !error_;}
    const char* error() const {return error_;}
    const TransferStats& stats() const {return stats_;}
    bool made_progress() const {return progress_;}
private:
    SecureStream& stream_; Sink sink_;void* context_;std::uint32_t limit_;
    Url url_,next_;
    char request_[max_url+192]{};
    std::uint8_t buffer_[2048]{};
    std::unique_ptr<Response> response_;
    Deadline deadline_; TransferStats stats_;
    std::uint32_t start_,connect_start_;
    std::size_t sent_=0,request_size_=0;
    bool ready_=false,done_=false,begun_=false;
    bool progress_=false;
    const char* error_=nullptr;
    bool open(std::uint32_t now);
    bool finish(const char* error);
};
// Foreground crypto adapter: never execute TLS or FAT writes in radio IRQs.
std::unique_ptr<SecureStream> make_pico_tls_stream(std::int64_t utc_seconds);
struct TlsMemory {std::size_t current=0,peak=0,limit=128*1024;};
TlsMemory tls_memory();
struct TlsTransferMetrics {
    std::uint32_t queue_peak=0,backpressure=0,read_calls=0,read_us=0;
};
TlsTransferMetrics tls_transfer_metrics();
}
