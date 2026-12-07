#include "development_crypto.hpp"
#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
namespace rmb::web_update {
namespace {
struct Hmac {
    Sha256 sha;std::uint8_t pad[64]{};
    Hmac(const std::uint8_t* key,std::size_t size) {
        // All HPKE suite keys are <=32 bytes. No long-key path is needed.
        if(size)std::memcpy(pad,key,size);
        for(auto& b:pad)b^=0x36;
        sha.update(pad,64);
    }
    void add(const void* p,std::size_t n){if(n)sha.update(p,n);}
    void end(std::uint8_t out[32]) {
        std::uint8_t inner[32];sha.finish(inner);
        for(auto& b:pad)b^=0x36^0x5c;
        Sha256 outer;outer.update(pad,64);outer.update(inner,32);outer.finish(out);
        crypto_wipe(inner,sizeof(inner));crypto_wipe(&outer,sizeof(outer));
    }
    ~Hmac(){crypto_wipe(this,sizeof(*this));}
};
constexpr std::uint8_t suite[]={'H','P','K','E',0,32,0,1,0,3};
constexpr std::uint8_t kem[]={'K','E','M',0,32};
void label(Hmac& h,const char* name,bool is_kem) {
    h.add("HPKE-v1",7);h.add(is_kem?kem:suite,is_kem?sizeof(kem):sizeof(suite));h.add(name,std::strlen(name));
}
void extract(std::uint8_t out[32],const std::uint8_t* salt,std::size_t salt_size,
             const char* name,const void* input,std::size_t size,bool is_kem=false) {
    Hmac h(salt,salt_size);label(h,name,is_kem);h.add(input,size);h.end(out);
}
void expand(std::uint8_t* out,std::size_t size,const std::uint8_t prk[32],const char* name,
            const void* input,std::size_t n,bool is_kem=false) {
    Hmac h(prk,32);const std::uint8_t len[]={0,static_cast<std::uint8_t>(size)},one=1;
    h.add(len,2);label(h,name,is_kem);h.add(input,n);h.add(&one,1);
    std::uint8_t full[32];h.end(full);std::memcpy(out,full,size);crypto_wipe(full,sizeof(full));
}
void big64(std::uint8_t* out,std::uint64_t n){for(int i=7;i>=0;--i){out[i]=n&255;n>>=8;}}
}
bool hpke_open(std::uint8_t* out,const std::uint8_t secret[32],const std::uint8_t enc[32],
    const std::uint8_t* info,std::size_t info_size,const std::uint8_t* aad,std::size_t aad_size,
    const std::uint8_t* ciphertext,std::size_t size,const std::uint8_t tag[16]) {
    struct Work {
        std::uint8_t dh[32],prk[32],shared[32],context[65]{},kem_context[64],key[32],nonce[12];
        crypto_aead_ctx aead;
        ~Work(){crypto_wipe(this,sizeof(*this));}
    };
    std::unique_ptr<Work> w(new(std::nothrow) Work);
    if(!w)return false;
    crypto_x25519(w->dh,secret,enc);
    const std::uint8_t zero[32]{};
    if(!crypto_verify32(w->dh,zero))return false;
    std::memcpy(w->kem_context,enc,32);crypto_x25519_public_key(w->kem_context+32,secret);
    extract(w->prk,nullptr,0,"eae_prk",w->dh,32,true);
    expand(w->shared,32,w->prk,"shared_secret",w->kem_context,64,true);
    extract(w->context+1,nullptr,0,"psk_id_hash",nullptr,0);
    extract(w->context+33,nullptr,0,"info_hash",info,info_size);
    extract(w->prk,w->shared,32,"secret",nullptr,0);
    expand(w->key,32,w->prk,"key",w->context,65);
    expand(w->nonce,12,w->prk,"base_nonce",w->context,65);
    crypto_aead_init_ietf(&w->aead,w->key,w->nonce);
    return crypto_aead_read(&w->aead,out,tag,aad,aad_size,ciphertext,size)==0;
}
DevelopmentDecoder::~DevelopmentDecoder(){crypto_wipe(this,sizeof(*this));}
bool DevelopmentDecoder::fail(const char* s){error_=s;crypto_wipe(key_,sizeof(key_));return false;}
bool DevelopmentDecoder::open(const Manifest& m,const EncryptedMetadata& e,const std::uint8_t keyfile[72]) {
    if(opened_||finished_||error_)return fail("DEVELOPMENT DECODER ALREADY USED");
    if(!e.enabled||!m.bytes||m.bytes>max_uf2||e.bytes!=m.bytes+16*((m.bytes+development_chunk-1)/development_chunk)||
       !e.recipients_size||e.recipients_size>sizeof(e.recipients)||e.recipients_size%112)
        return fail("INVALID ENCRYPTED METADATA");
    if(std::memcmp(keyfile,"CPBKEY1\0",8))return fail("INVALID DEVELOPMENT KEY");
    std::uint8_t pub[32];crypto_x25519_public_key(pub,keyfile+8);
    if(crypto_verify32(pub,keyfile+40))return fail("INVALID DEVELOPMENT KEY");
    const std::uint8_t* entry=nullptr;
    for(std::size_t i=0;i<e.recipients_size;i+=112)if(!crypto_verify32(pub,e.recipients+i))entry=e.recipients+i;
    if(!entry)return fail("DEVELOPMENT KEY NOT AUTHORIZED");
    std::uint8_t info[sizeof("CPB-DEV-KEY-v1")-1+32];
    constexpr auto prefix_size=sizeof("CPB-DEV-KEY-v1")-1;
    std::memcpy(info,"CPB-DEV-KEY-v1",prefix_size);std::memcpy(info+prefix_size,m.digest,32);
    if(!hpke_open(key_,keyfile+8,entry+32,info,sizeof(info),m.digest,32,entry+64,32,entry+96))
        return fail("DEVELOPMENT KEY DECRYPTION FAILED");
    total_=m.bytes;expected_wire_=e.bytes;std::memcpy(digest_,m.digest,32);
    std::memcpy(cipher_digest_,e.digest,32);std::memcpy(prefix_,e.nonce,4);opened_=true;return true;
}
bool DevelopmentDecoder::feed(const std::uint8_t* data,std::size_t size,Sink sink,void* context) {
    if(!opened_||finished_||error_||size>expected_wire_-wire_)return fail("INVALID ENCRYPTED STREAM");
    sha_.update(data,size);wire_+=static_cast<std::uint32_t>(size);
    while(size) {
        const auto plain=std::min<std::uint32_t>(development_chunk,total_-produced_);
        if(!plain)return fail("EXTRA ENCRYPTED DATA");
        const auto take=std::min<std::size_t>(size,plain+16-used_);std::memcpy(buffer_+used_,data,take);
        used_+=take;data+=take;size-=take;
        if(used_==plain+16) {
            std::uint8_t nonce[12],ad[60];std::memcpy(nonce,prefix_,4);big64(nonce+4,index_);
            std::memcpy(ad,"CPB-DATA-v1",11);std::memcpy(ad+11,digest_,32);
            big64(ad+43,total_);big64(ad+51,index_);ad[59]=produced_+plain==total_;
            crypto_aead_ctx aead;crypto_aead_init_ietf(&aead,key_,nonce);
            const bool ok=crypto_aead_read(&aead,buffer_,buffer_+plain,ad,sizeof(ad),buffer_,plain)==0;
            crypto_wipe(&aead,sizeof(aead));
            if(!ok)return fail("ENCRYPTED BLOCK AUTHENTICATION FAILED");
            if(!sink||!sink(context,buffer_,plain))return fail("RECEIVER / SD WRITE ERROR");
            produced_+=plain;++index_;used_=0;
        }
    }
    return true;
}
const char* DevelopmentDecoder::finish() {
    if(finished_)return "ENCRYPTED STREAM ALREADY FINALIZED";
    finished_=true;crypto_wipe(key_,sizeof(key_));
    if(error_)return error_;
    if(!opened_||wire_!=expected_wire_||produced_!=total_||used_){fail("TRUNCATED ENCRYPTED STREAM");return error_;}
    std::uint8_t actual[32];sha_.finish(actual);
    if(crypto_verify32(actual,cipher_digest_)){fail("ENCRYPTED SHA256 MISMATCH");return error_;}
    return nullptr;
}
}
