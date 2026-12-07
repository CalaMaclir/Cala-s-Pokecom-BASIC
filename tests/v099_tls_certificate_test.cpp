#include "mbedtls/x509_crt.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/platform_time.h"
#include "tls_roots.hpp"
#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/random.h>

// Use the exact firmware configuration and pinned SDK library. The fixtures
// contain only certificates; the disposable signing keys were not retained.
static time_t clock_value=1767225600; // 2026-01-01 UTC
static unsigned allocations=0;
extern "C" void* cpb_tls_calloc(size_t n,size_t size) {
    void* p=std::calloc(n,size);if(p)++allocations;return p;
}
extern "C" void cpb_tls_free(void* p) {if(p){--allocations;std::free(p);}}
extern "C" time_t cpb_tls_time(time_t* p) {if(p)*p=clock_value;return clock_value;}
extern "C" mbedtls_ms_time_t mbedtls_ms_time(void) {return clock_value*1000;}
extern "C" int mbedtls_hardware_poll(void*,unsigned char* out,size_t n,size_t* used) {
    const auto result=getrandom(out,n,0);
    *used=result>0?static_cast<size_t>(result):0;return result<0?-1:0;
}
static void load(mbedtls_x509_crt& crt,const char* file) {
    std::ifstream input(file);assert(input);
    std::string pem((std::istreambuf_iterator<char>(input)),{});pem.push_back(0);
    assert(mbedtls_x509_crt_parse(&crt,reinterpret_cast<const unsigned char*>(pem.data()),pem.size())==0);
}
int main() {
    mbedtls_x509_crt ca,leaf,public_roots;
    mbedtls_x509_crt_init(&ca);mbedtls_x509_crt_init(&leaf);mbedtls_x509_crt_init(&public_roots);
    load(ca,"tests/fixtures/tls/ca.pem");load(leaf,"tests/fixtures/tls/leaf.pem");
    assert(mbedtls_x509_crt_parse(&public_roots,reinterpret_cast<const unsigned char*>(rmb::web_update::tls_roots),sizeof(rmb::web_update::tls_roots))==0);
    std::uint32_t flags=0;
    auto verify=[&](mbedtls_x509_crt* trust,const char* host) {
        flags=0;return mbedtls_x509_crt_verify(&leaf,trust,nullptr,host,&flags,nullptr,nullptr);
    };
    assert(verify(&ca,"github.com")==0 && flags==0);
    assert(verify(&ca,"raw.githubusercontent.com")!=0 && (flags&MBEDTLS_X509_BADCERT_CN_MISMATCH));
    assert(verify(&public_roots,"github.com")!=0 && (flags&MBEDTLS_X509_BADCERT_NOT_TRUSTED));
    clock_value=1924992000; // 2031: expired
    assert(verify(&ca,"github.com")!=0 && (flags&MBEDTLS_X509_BADCERT_EXPIRED));
    clock_value=1672531200; // 2023: not yet valid
    assert(verify(&ca,"github.com")!=0 && (flags&MBEDTLS_X509_BADCERT_FUTURE));
    mbedtls_ssl_config config;mbedtls_ssl_config_init(&config);
    mbedtls_entropy_context entropy;mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_context rng;mbedtls_ctr_drbg_init(&rng);
    assert(mbedtls_ctr_drbg_seed(&rng,mbedtls_entropy_func,&entropy,nullptr,0)==0);
    assert(mbedtls_ssl_config_defaults(&config,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)==0);
    mbedtls_ssl_conf_authmode(&config,MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_rng(&config,mbedtls_ctr_drbg_random,&rng);
    mbedtls_ssl_context session;mbedtls_ssl_init(&session);
    assert(mbedtls_ssl_setup(&session,&config)==0);
    assert(mbedtls_ssl_set_hostname(&session,"github.com")==0);
    mbedtls_ssl_free(&session);mbedtls_ssl_config_free(&config);
    mbedtls_ctr_drbg_free(&rng);mbedtls_entropy_free(&entropy);
    mbedtls_x509_crt_free(&ca);mbedtls_x509_crt_free(&leaf);mbedtls_x509_crt_free(&public_roots);
    assert(allocations==0);
}
