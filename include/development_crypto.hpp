#pragma once
#include "web_update_core.hpp"
#include "monocypher.h"
namespace rmb::web_update {
constexpr std::size_t development_chunk=8192, development_recipients=16;
constexpr const char* development_suite="HPKE-X25519-HKDF-SHA256-ChaCha20Poly1305-v1";
struct EncryptedMetadata {
    bool enabled=false;
    std::uint32_t bytes=0;
    std::uint8_t digest[32]{},nonce[4]{},recipients[112*development_recipients]{};
    std::size_t recipients_size=0;
};
// RFC 9180 base mode, DHKEM(X25519,HKDF-SHA256), HKDF-SHA256, ChaCha20Poly1305.
// Caller owns the output; authentication failure never releases plaintext.
bool hpke_open(std::uint8_t* out,const std::uint8_t secret[32],const std::uint8_t enc[32],
    const std::uint8_t* info,std::size_t info_size,const std::uint8_t* aad,std::size_t aad_size,
    const std::uint8_t* ciphertext,std::size_t size,const std::uint8_t tag[16]);
class DevelopmentDecoder {
public:
    DevelopmentDecoder()=default;
    ~DevelopmentDecoder();
    DevelopmentDecoder(const DevelopmentDecoder&)=delete;
    DevelopmentDecoder& operator=(const DevelopmentDecoder&)=delete;
    bool open(const Manifest&,const EncryptedMetadata&,const std::uint8_t keyfile[72]);
    bool feed(const std::uint8_t*,std::size_t,Sink,void*);
    const char* finish();
    const char* error() const {return error_;}
private:
    std::uint8_t key_[32]{},buffer_[development_chunk+16]{},digest_[32]{},cipher_digest_[32]{},prefix_[4]{};
    Sha256 sha_;
    std::uint32_t total_=0,produced_=0,wire_=0,expected_wire_=0,index_=0;
    std::size_t used_=0;
    bool opened_=false,finished_=false;
    const char* error_=nullptr;
    bool fail(const char*);
};
}
