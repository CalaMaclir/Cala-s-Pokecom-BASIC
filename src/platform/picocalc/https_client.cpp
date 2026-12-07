#include "https_client.hpp"
#include "tls_receive_queue.hpp"
#include "network.hpp"
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/dns.h"
#include "lwip/tcp.h"
#include "mbedtls/ssl.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/platform_time.h"
#include "tls_roots.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>
#include <atomic>
#include "wireless.hpp"

namespace {
rmb::web_update::TlsMemory memory;
rmb::web_update::TlsTransferMetrics transfer_metrics;
struct alignas(std::max_align_t) Allocation {std::size_t bytes;};
std::int64_t clock_epoch=0;
std::uint64_t clock_us=0;
}
extern "C" void* cpb_tls_calloc(std::size_t n,std::size_t size) {
    if(size && n>(SIZE_MAX-sizeof(Allocation))/size)return nullptr;
    const auto bytes=sizeof(Allocation)+n*size;
    if(bytes>memory.limit-memory.current)return nullptr;
    auto* allocation=static_cast<Allocation*>(std::calloc(1,bytes));
    if(!allocation)return nullptr;
    allocation->bytes=bytes;memory.current+=bytes;memory.peak=std::max(memory.peak,memory.current);
    return allocation+1;
}
extern "C" void cpb_tls_free(void* pointer) {
    if(!pointer)return;
    auto* allocation=static_cast<Allocation*>(pointer)-1;
    memory.current-=allocation->bytes;std::free(allocation);
}
extern "C" time_t cpb_tls_time(time_t* result) {
    const auto now=static_cast<time_t>(clock_epoch+(time_us_64()-clock_us)/1000000);
    if(result)*result=now;
    return now;
}
extern "C" mbedtls_ms_time_t mbedtls_ms_time(void) {
    return static_cast<mbedtls_ms_time_t>(time_us_64()/1000);
}
namespace rmb::web_update {
namespace {
struct Guard {bool held=wireless::initialized();Guard(){if(held)cyw43_arch_lwip_begin();}~Guard(){if(held)cyw43_arch_lwip_end();}};
class PicoTls;
PicoTls* active=nullptr;
std::uint32_t generation=0;
class PicoTls final:public SecureStream {
    tcp_pcb* pcb_=nullptr;
    TlsReceiveQueue<pbuf> pending_;
    std::atomic<bool> tcp_ready_{false},eof_{false},failed_{false};
    bool handshake_=false,initialized_=false,tls_closed_=false;
    std::uint32_t cookie_=0;
    std::int64_t utc_;
    std::uint64_t created_us_;
    std::atomic<const char*> error_{"TLS CONNECTION FAILED"};
    mbedtls_ssl_context ssl_{};
    mbedtls_ssl_config config_{};
    mbedtls_x509_crt roots_{};
    mbedtls_entropy_context entropy_{};
    mbedtls_ctr_drbg_context random_{};
    void failure(const char* reason) {error_=reason;failed_=true;}
    static err_t received(void* arg,tcp_pcb*,pbuf* data,err_t err) {
        auto& self=*static_cast<PicoTls*>(arg);
        if(err!=ERR_OK){self.failure("TCP RECEIVE FAILED");if(data)pbuf_free(data);return ERR_OK;}
        if(!data){self.eof_=true;return ERR_OK;}
        // Backpressure leaves the pbuf owned by lwIP until retried. No FAT,
        // malloc, TLS, display or user callback runs from the radio IRQ.
        if(!data->tot_len){pbuf_free(data);return ERR_OK;}
        if(!self.pending_.push(data,data->tot_len)){++transfer_metrics.backpressure;return ERR_MEM;}
        transfer_metrics.queue_peak=std::max(transfer_metrics.queue_peak,
            static_cast<std::uint32_t>(self.pending_.retained_bytes()));
        return ERR_OK;
    }
    static void tcp_error(void* arg,err_t) {
        auto& self=*static_cast<PicoTls*>(arg);self.pcb_=nullptr;self.failure("TCP DISCONNECTED");
    }
    static err_t connected(void* arg,tcp_pcb*,err_t err) {
        auto& self=*static_cast<PicoTls*>(arg);
        if(err!=ERR_OK)self.failure("TCP CONNECT FAILED");else self.tcp_ready_=true;
        return ERR_OK;
    }
    void connect(const ip_addr_t* address) {
        if(!address){failure("DNS LOOKUP FAILED");return;}
        if(tcp_connect(pcb_,address,443,connected)!=ERR_OK)failure("TCP CONNECT FAILED");
    }
    static void dns_found(const char*,const ip_addr_t* address,void* cookie) {
        if(active && active->cookie_==static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(cookie)))active->connect(address);
    }
    static int send(void* arg,const unsigned char* bytes,std::size_t size) {
        auto& self=*static_cast<PicoTls*>(arg);Guard guard;
        if(!self.pcb_ || self.failed_)return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        const auto count=static_cast<u16_t>(std::min<std::size_t>({size,tcp_sndbuf(self.pcb_),2048}));
        if(!count)return MBEDTLS_ERR_SSL_WANT_WRITE;
        const auto err=tcp_write(self.pcb_,bytes,count,TCP_WRITE_FLAG_COPY);
        if(err==ERR_MEM)return MBEDTLS_ERR_SSL_WANT_WRITE;
        if(err!=ERR_OK)return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        const auto output=tcp_output(self.pcb_);
        if(output!=ERR_OK && output!=ERR_MEM)return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        return count;
    }
    static int receive(void* arg,unsigned char* bytes,std::size_t size) {
        auto& self=*static_cast<PicoTls*>(arg);Guard guard;
        if(self.failed_)return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        if(!self.pending_.front())return self.eof_?0:MBEDTLS_ERR_SSL_WANT_READ;
        const auto count=static_cast<u16_t>(std::min<std::size_t>(size,self.pending_.remaining()));
        if(pbuf_copy_partial(self.pending_.front(),bytes,count,self.pending_.offset())!=count)
            return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        if(auto* consumed=self.pending_.consume(count))pbuf_free(consumed);
        if(self.pcb_)tcp_recved(self.pcb_,count);
        return count;
    }
public:
    explicit PicoTls(std::int64_t utc):utc_(utc),created_us_(time_us_64()) {memory.peak=memory.current;transfer_metrics={};}
    ~PicoTls() override {close();}
    bool open(const char* host) override {
        close();
        if(active || utc_<1704067200LL || utc_>4102444800LL) {failure("CLOCK INVALID - SYNC NTP");return false;}
        if(!network::connected() || network::operation_active()) {failure("WI-FI NOT READY");return false;}
        failed_=false;tcp_ready_=false;eof_=false;handshake_=false;tls_closed_=false;
        clock_epoch=utc_;clock_us=created_us_;
        mbedtls_ssl_init(&ssl_);mbedtls_ssl_config_init(&config_);mbedtls_x509_crt_init(&roots_);
        mbedtls_entropy_init(&entropy_);mbedtls_ctr_drbg_init(&random_);initialized_=true;
        static const unsigned char personal[]="CPB HTTPS firmware update";
        int rc=mbedtls_ctr_drbg_seed(&random_,mbedtls_entropy_func,&entropy_,personal,sizeof(personal)-1);
        if(!rc)rc=mbedtls_x509_crt_parse(&roots_,reinterpret_cast<const unsigned char*>(tls_roots),sizeof(tls_roots));
        if(!rc)rc=mbedtls_ssl_config_defaults(&config_,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT);
        if(rc){failure("TLS INIT / MEMORY FAILED");return false;}
        mbedtls_ssl_conf_authmode(&config_,MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&config_,&roots_,nullptr);
        mbedtls_ssl_conf_rng(&config_,mbedtls_ctr_drbg_random,&random_);
        rc=mbedtls_ssl_setup(&ssl_,&config_);
        if(!rc)rc=mbedtls_ssl_set_hostname(&ssl_,host); // SNI and X.509 hostname
        if(rc){failure("TLS SETUP / MEMORY FAILED");return false;}
        mbedtls_ssl_set_bio(&ssl_,this,send,receive,nullptr);
        Guard guard;
        pcb_=tcp_new_ip_type(IPADDR_TYPE_V4);
        if(!pcb_){failure("TCP MEMORY UNAVAILABLE");return false;}
        tcp_arg(pcb_,this);tcp_recv(pcb_,received);tcp_err(pcb_,tcp_error);
        cookie_=++generation;if(!cookie_)cookie_=++generation;
        active=this;
        ip_addr_t address;
        const auto err=dns_gethostbyname(host,&address,dns_found,reinterpret_cast<void*>(static_cast<std::uintptr_t>(cookie_)));
        if(err==ERR_OK)connect(&address);
        else if(err!=ERR_INPROGRESS)failure("DNS LOOKUP FAILED");
        return !failed_;
    }
    StreamState poll() override {
        if(!network::connected())failure("WI-FI DISCONNECTED");
        bool ready;
        {Guard guard;if(failed_)return StreamState::Failed;ready=tcp_ready_;}
        if(!ready)return StreamState::Connecting;
        if(!handshake_) {
            // Mbed TLS uses the nonblocking BIO and runs on the foreground
            // stack. Background lwIP callbacks only queue encrypted packets.
            const int rc=mbedtls_ssl_handshake(&ssl_);
            if(rc==MBEDTLS_ERR_SSL_WANT_READ || rc==MBEDTLS_ERR_SSL_WANT_WRITE)return StreamState::Connecting;
            if(rc || mbedtls_ssl_get_verify_result(&ssl_) || !mbedtls_ssl_get_peer_cert(&ssl_)) {
                failure("TLS CERTIFICATE / HANDSHAKE FAILED");return StreamState::Failed;
            }
            handshake_=true;
        }
        return tls_closed_?StreamState::Closed:StreamState::Ready;
    }
    int read(std::uint8_t* bytes,std::size_t size) override {
        if(tls_closed_)return 0;
        const auto started=time_us_64();
        const int rc=mbedtls_ssl_read(&ssl_,bytes,size);
        ++transfer_metrics.read_calls;
        transfer_metrics.read_us+=static_cast<std::uint32_t>(time_us_64()-started);
        if(rc==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY){tls_closed_=true;return 0;}
        if(rc==MBEDTLS_ERR_SSL_WANT_READ || rc==MBEDTLS_ERR_SSL_WANT_WRITE)return 0;
        if(rc<=0) {
            // Bare TCP EOF is not authenticated. HTTP EOF framing is accepted
            // only after TLS close_notify; framed bodies finish earlier.
            failure("TLS STREAM CLOSED / TRUNCATED");return -1;
        }
        return rc;
    }
    int write(const std::uint8_t* bytes,std::size_t size) override {
        const int rc=mbedtls_ssl_write(&ssl_,bytes,size);
        if(rc==MBEDTLS_ERR_SSL_WANT_READ || rc==MBEDTLS_ERR_SSL_WANT_WRITE)return 0;
        if(rc<=0){failure("TLS SEND FAILED");return -1;}
        return rc;
    }
    void close() override {
        {
            Guard guard;
            if(active==this)active=nullptr;
            cookie_=0;
            if(pcb_) {
                tcp_arg(pcb_,nullptr);tcp_recv(pcb_,nullptr);tcp_err(pcb_,nullptr);
                tcp_abort(pcb_);pcb_=nullptr;
            }
            pending_.clear([](pbuf* packet){pbuf_free(packet);});
        }
        if(initialized_) {
            mbedtls_ssl_free(&ssl_);mbedtls_ssl_config_free(&config_);mbedtls_x509_crt_free(&roots_);
            mbedtls_ctr_drbg_free(&random_);mbedtls_entropy_free(&entropy_);initialized_=false;
        }
    }
    const char* error() const override {return error_.load();}
};
}
std::unique_ptr<SecureStream> make_pico_tls_stream(std::int64_t utc) {
    return std::unique_ptr<SecureStream>(new(std::nothrow) PicoTls(utc));
}
TlsMemory tls_memory() {return memory;}
TlsTransferMetrics tls_transfer_metrics() {Guard guard;return transfer_metrics;}
}
