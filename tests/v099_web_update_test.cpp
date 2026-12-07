#include "web_update_core.hpp"
#include "firmware_signing_key.hpp"
#include "monocypher-ed25519.h"
#include "https_client.hpp"
#include "tls_receive_queue.hpp"
#include "firmware_download.hpp"
#include "uf2_update.hpp"
#include "firmware_update.hpp"
#include <array>
#include <algorithm>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <unistd.h>
#include <csignal>
#include <sys/resource.h>
using namespace rmb::web_update;
namespace {
unsigned cases=0,lock_releases=0;
void release_test_lock(){++lock_releases;}
bool sink(void* context,const std::uint8_t* data,std::size_t n) {
    static_cast<std::string*>(context)->append(reinterpret_cast<const char*>(data),n);return true;
}
void response(const std::string& wire,const char* wanted,bool success,unsigned limit=64) {
    // Fragment at every possible offset, plus byte-by-byte framing.
    for(std::size_t cut=0;cut<=wire.size();++cut) {
        std::string body;Response decoder(sink,&body,limit);
        bool ok=decoder.feed(reinterpret_cast<const std::uint8_t*>(wire.data()),cut);
        if(ok)ok=decoder.feed(reinterpret_cast<const std::uint8_t*>(wire.data()+cut),wire.size()-cut);
        if(ok)ok=decoder.eof();
        assert(ok==success);if(ok)assert(body==wanted);
    }
    ++cases;
}
void fragmented_response(const std::string& wire,const char* wanted,bool success) {
    for(const std::size_t chunk:{1u,7u,137u,2048u}) {
        std::string body;Response decoder(sink,&body,64);bool ok=true;
        for(std::size_t i=0;ok&&i<wire.size();i+=chunk)
            ok=decoder.feed(reinterpret_cast<const std::uint8_t*>(wire.data()+i),std::min(chunk,wire.size()-i));
        if(ok)ok=decoder.eof();
        assert(ok==success);if(ok)assert(body==wanted);
    }
    ++cases;
}
std::string manifest() {
    return R"({"schema":"cpb-update-v2","channel":"development","board":"pico2_w","version":"0.99","build":1040,"prerelease":true,"hardware_acceptance":"NOT_VERIFIED_BY_THIS_PUBLICATION","source_sha":"1234567890123456789012345678901234567890","uf2":{"name":"firmware.uf2","url":"https://github.com/CalaMaclir/Cala-s-Pokecom-BASIC-Dev-Builds/releases/download/dev-v0.99-build1040/firmware.uf2","bytes":1536,"sha256":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},"algorithm":"Ed25519","key_id":"cpb-ed25519-2026-01","signature":"f40a194f879a728bd2bad6980b8f07b226fe37ae48b9a7f616a2236654fe0109cf473f02bfb9fce3d68d87194ec8cbfcefc2a1a2007603ecab81072fc81e7605"})";
}
std::string replace(std::string value,const char* from,const char* to) {
    const auto at=value.find(from);assert(at!=std::string::npos);value.replace(at,std::strlen(from),to);return value;
}
void bad_manifest(std::string value) {
    Manifest output;assert(parse_manifest(value.data(),value.size(),Channel::Development,output));++cases;
}
struct Mock final:SecureStream {
    std::vector<std::string> responses;std::string request;
    std::size_t index=0,offset=0,chunk=7;int opened=0,closed=0;
    bool fail_open=false,fail_tls=false,stall=false,disconnect=false,ready=false;
    const char* reason="TLS CERTIFICATE INVALID";
    bool open(const char*) override {++opened;ready=true;offset=0;request.clear();return !fail_open;}
    StreamState poll() override {
        if(fail_tls)return StreamState::Failed;
        if(stall)return StreamState::Connecting;
        if(disconnect || (index<responses.size() && offset==responses[index].size()))return StreamState::Closed;
        return StreamState::Ready;
    }
    int write(const std::uint8_t* data,std::size_t count) override {
        const auto size=std::min(count,chunk);request.append(reinterpret_cast<const char*>(data),size);return int(size);
    }
    int read(std::uint8_t* data,std::size_t count) override {
        if(disconnect || index>=responses.size())return 0;
        const auto size=std::min({count,chunk,responses[index].size()-offset});
        std::memcpy(data,responses[index].data()+offset,size);offset+=size;return int(size);
    }
    void close() override {if(ready){++closed;++index;ready=false;}}
    const char* error() const override {return reason;}
};
void transfer(Mock& mock,bool expected,unsigned cancel_at=0) {
    std::string body;
    HttpsTransfer client(mock,sink,&body,100,100);
    if(client.begin(manifest_url(Channel::Development),100))
        for(unsigned at=101;client.poll(at,cancel_at&&at>=cancel_at);at+=100)assert(at<650000);
    assert(client.succeeded()==expected);assert(mock.closed==mock.opened);++cases;
}
std::vector<std::uint8_t> uf2(unsigned blocks=3) {
    std::vector<std::uint8_t> data(blocks*512);
    auto word=[&](unsigned block,unsigned offset,std::uint32_t value) {for(unsigned b=0;b<4;++b)data[block*512+offset+b]=value>>(b*8);};
    for(unsigned i=0;i<blocks;++i) {
        word(i,0,0x0a324655);word(i,4,0x9e5d5157);word(i,8,0x2000);word(i,12,0x10000000+i*256);
        word(i,16,256);word(i,20,i);word(i,24,blocks);word(i,28,rmb::uf2_update::arm_family);word(i,508,0x0ab16f30);
    }
    word(0,32,0x20082000);word(0,36,0x10000101);
    rmb::uf2_update::Identity identity{"CPB-SDUPDATE-V1","CPB-Pico2W","0.99","1040",4*1024*1024,0};
    identity.marker[15]=static_cast<char>(0xa5);std::memcpy(data.data()+512+32,&identity,sizeof(identity));
    return data;
}
void hash(Manifest& value,const std::vector<std::uint8_t>& bytes) {
    rmb::Sha256 sha;sha.update(bytes.data(),bytes.size());sha.finish(value.digest);value.bytes=bytes.size();
}
}
int main() {
    // Packet ownership is retained through partial reads. Rejection leaves
    // the caller's packet untouched, and cancellation frees each queued one.
    {
        TlsReceiveQueue<int,3,12> q;int packets[6]{};
        assert(!q.push(nullptr,1) && !q.push(&packets[0],0));
        assert(q.push(&packets[0],8) && q.push(&packets[1],4));
        assert(!q.push(&packets[2],1) && q.retained_bytes()==12);
        assert(q.consume(3)==nullptr && q.offset()==3 && q.remaining()==5);
        assert(!q.push(&packets[2],1)); // Partially read buffers still occupy memory.
        assert(q.consume(6)==nullptr && q.offset()==3);
        assert(q.consume(5)==&packets[0] && q.front()==&packets[1]);
        assert(q.push(&packets[2],2) && q.push(&packets[3],2));
        assert(!q.push(&packets[4],1)); // Slot cap, distinct from byte cap.
        assert(q.consume(4)==&packets[1]);
        assert(q.push(&packets[4],1)); // Wrap around the ring.
        assert(q.consume(1)==nullptr);
        std::vector<int*> freed;q.clear([&](int* p){freed.push_back(p);});
        assert((freed==std::vector<int*>{&packets[2],&packets[3],&packets[4]}));
        assert(!q.front() && !q.retained_bytes() && !q.remaining());
        q.clear([&](int*){assert(false);});
        assert(q.push(&packets[5],12) && q.consume(12)==&packets[5]);++cases;
    }
    {
        TransferPacer pacer(100);
        for(unsigned i=1;i<8;++i)assert(!pacer.should_wait(true,100));
        assert(pacer.should_wait(true,100));
        assert(!pacer.should_wait(true,101) && pacer.should_wait(false,102));
        assert(pacer.should_wait(true,110));
        TransferPacer wrapping(UINT32_MAX-3);assert(wrapping.should_wait(true,4));++cases;
    }
    Url parsed,next;
    assert(parse_url(manifest_url(Channel::Development),parsed));
    assert(resolve_redirect(parsed,"/next",next));assert(!std::strcmp(next.path,"/next"));
    for(const char* url:{"http://github.com/x","https://evil.com/x","https://github.com.evil.com/x","https://github.com@evil.com/x",
        "https://github.com:443/x","https://github.com/x\r\nBad: x","https://github.com/x#fragment","https://github.com\\evil.com/x","https://github.com"}) {
        assert(!parse_url(url,next));++cases;
    }
    assert(!resolve_redirect(parsed,"//evil.com/x",next));
    response("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello","hello",true);
    response("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2;ext=1\r\nhe\r\n3\r\nllo\r\n0\r\nX-Digest: ignored\r\n\r\n","hello",true);
    response("HTTP/1.0 200 OK\r\n\r\nhello","hello",true);
    for(const char* wire:{"HTTP/1.1 404 Missing\r\nContent-Length: 0\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 6\r\n\r\nhello",
        "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nhello",
        "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: 5\r\n\r\nhello",
        "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 42949672960\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nx\n0\r\n\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nfffffffff\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n",
        "HTTP/1.1 200 OK\nContent-Length: 0\n\n","HTTP/1.1 302 Found\r\n\r\n"})response(wire,"",false);
    response("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello","",false,4);
    // GitHub GET /releases/download returns a 3,682-byte CSP line. Browser
    // policy is irrelevant to this client; exercise generic long headers at
    // every split and byte-by-byte without relaxing framing or URL limits.
    const std::string long_policy="Content-Security-Policy: default-src 'none'; "+std::string(4000,'x')+"\r\n";
    const std::string redirect="HTTP/1.1 302 Found\r\n"+long_policy+
        "Location: https://release-assets.githubusercontent.com/asset\r\nContent-Length: 0\r\n\r\n";
    response(redirect,"",true);fragmented_response(redirect,"",true);
    fragmented_response("HTTP/1.1 302 Found\r\nLocation: /asset\r\n"+long_policy+"\r\n","",true);
    const std::string long_ok="HTTP/1.1 200 OK\r\n"+long_policy+"Content-Length: 5\r\n\r\nhello";
    fragmented_response(long_ok,"hello",true);
    fragmented_response("HTTP/1.1 200 OK\r\n"+long_policy+
        "Transfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n","hello",true);
    for(const char* name:{"Content-Length","tRaNsFeR-EnCoDiNg","Content-Encoding","Location"})
        fragmented_response(std::string("HTTP/1.1 200 OK\r\n")+name+": "+std::string(4000,'x')+"\r\n\r\n","",false);
    for(const char* name:{" Folded","Invalid Name","","MissingColon"})
        fragmented_response(std::string("HTTP/1.1 200 OK\r\n")+name+
            (std::strcmp(name,"MissingColon")?": ":" ")+std::string(4000,'x')+"\r\n\r\n","",false);
    fragmented_response("HTTP/1.1 200 OK\r\n"+long_policy+"Content-Length: 5\r\nContent-Length: 5\r\n\r\nhello","",false);
    fragmented_response("HTTP/1.1 302 Found\r\n"+long_policy+"\r\n","",false);
    for(char invalid:{'\0','\n','\x01','\x7f'}) {
        const std::string broken="HTTP/1.1 200 OK\r\nX-Long: "+std::string(3000,'x')+invalid+"tail\r\n\r\n";
        fragmented_response(broken,"",false);
    }
    fragmented_response("HTTP/1.1 200 OK\r\nX-Long: "+std::string(3000,'x')+"\rX\r\n\r\n","",false);
    fragmented_response("HTTP/1.1 200 OK\r\nX-Long: "+std::string(3000,'x'),"",false);
    // The 16 KiB aggregate header cap includes discarded bytes and CRLF.
    const std::string bounded_prefix="HTTP/1.1 200 OK\r\nContent-Length: 5\r\nX-Long: ";
    const std::string boundary=bounded_prefix+std::string(16384-bounded_prefix.size()-4,'x');
    fragmented_response(boundary+"\r\n\r\nhello","hello",true);
    fragmented_response(boundary+"x\r\n\r\nhello","",false);
    // RFC 8032 section 7.1 test vector 1, independently specified signature.
    const char* rfc="e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555f"
                    "b8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b";
    std::uint8_t signature[64];
    for(unsigned i=0;i<64;++i){unsigned byte=0;assert(std::sscanf(rfc+2*i,"%2x",&byte)==1);signature[i]=byte;}
    assert(crypto_ed25519_check(signature,signing_public_key,nullptr,0)==0);++cases;
    const std::uint8_t wrong_message=1;
    assert(crypto_ed25519_check(signature,signing_public_key,&wrong_message,1)!=0);++cases;
    signature[63]|=0x80; // Non-canonical S must not be reduced modulo L.
    assert(crypto_ed25519_check(signature,signing_public_key,nullptr,0)!=0);++cases;
    std::memset(signature,0,sizeof(signature));
    assert(crypto_ed25519_check(signature,signing_public_key,nullptr,0)!=0);++cases;
    const auto text=manifest();Manifest value;
    if(const auto* error=parse_manifest(text.data(),text.size(),Channel::Development,value)){std::fprintf(stderr,"manifest: %s\n",error);assert(false);}
    ++cases;
    assert(parse_manifest(text.data(),text.size(),Channel::Stable,value));
    bad_manifest("{\"unknown\":[[[[[[1]]]]]]}");bad_manifest("{");bad_manifest(text+"false");bad_manifest(std::string(max_manifest+1,' '));
    for(const auto& pair:std::vector<std::pair<const char*,const char*>>{
        {"pico2_w","pico_w"},{"cpb-update-v2","other"},{"0.99","0.99x"},{"1040","-1"},{"1040","1e3"},
        {"1040","4294967296"},{"1536","8389120"},{"1536","513"},{"prerelease\":true","prerelease\":false"},
        {"\"board\":","\"other\":"},{"\"build\":1040","\"build\":1040,\"build\":1040"},
        {"\"build\":1040","\"build\":1040,\"buil\\u0064\":1041"},
        {"https://github.com/","http://github.com/"},{"CalaMaclir/","evil/"},
        {"\"schema\":","\"signature_required\":true,\"schema\":"}})bad_manifest(replace(text,pair.first,pair.second));
    // Every decision-bearing field is authenticated, not only the UF2 hash.
    for(const auto& pair:std::vector<std::pair<const char*,const char*>>{
        {"cpb-update-v2","cpb-update-v1"},{"Ed25519","X25519"},
        {"cpb-ed25519-2026-01","unknown-key"},{"0.99","0.100"},{"1040","1041"},
        {"1536","2048"},{"firmware.uf2","other.uf2"},
        {"1234567890123456789012345678901234567890","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},
        {"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
         "1123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
        {"\"signature\":","\"ignored_signature\":"}})bad_manifest(replace(text,pair.first,pair.second));
    const auto sig_at=text.find("\"signature\":\"")+13;
    for(unsigned i=0;i<128;i+=2){auto corrupt=text;corrupt[sig_at+i]=corrupt[sig_at+i]=='0'?'1':'0';bad_manifest(corrupt);}
    Manifest sentinel;sentinel.build=42;
    const auto corrupt=replace(text,"1040","1041");
    assert(parse_manifest(corrupt.data(),corrupt.size(),Channel::Development,sentinel));
    assert(sentinel.build==42);
    Version a,b;assert(parse_version("0.100",a)&&parse_version("0.99",b)&&compare_version(a,b)>0);
    assert(parse_version("0.99.0",a)&&compare_version(a,b)==0);
    for(const char* version:{"0.09","0.99.","1","1.2.3.4","0.-1","0.4294967296"})assert(!parse_version(version,a));
    assert(assess(value,"0.98",1036,Channel::Development)==Availability::Update);
    assert(assess(value,"0.99",1040,Channel::Development)==Availability::Current);
    assert(assess(value,"0.99",1041,Channel::Development)==Availability::Downgrade);
    assert(assess(value,"0.99",9999,Channel::Stable)==Availability::ChannelSwitch);
    std::strcpy(value.version,"0.94");assert(assess(value,"0.99",1040,Channel::Development)==Availability::Incompatible);
    std::strcpy(value.version,"0.99");
    assert(utc_epoch(2024,1,1,9,0,0,540)==1704067200);
    assert(utc_epoch(2024,2,29,0,0,0,0)>0 && utc_epoch(2025,2,29,0,0,0,0)<0);
    assert(utc_epoch(2000,1,1,0,0,0,0)<0 && utc_epoch(2026,4,31,0,0,0,0)<0);
    Deadline deadline(UINT32_MAX-100);assert(!deadline.expired(200));assert(deadline.expired(30100));
    const std::string ok="HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello";
    // Reuse the production pacer and transfer to compare waiting frequency
    // with the old once-per-poll wait, without claiming hardware throughput.
    {
        Mock m;m.chunk=2048;const std::string payload(65536,'z');
        m.responses={"HTTP/1.1 200 OK\r\nContent-Length: 65536\r\n\r\n"+payload};
        std::string body;HttpsTransfer client(m,sink,&body,payload.size(),0);
        assert(client.begin(manifest_url(Channel::Development),0));
        TransferPacer pacer(0);unsigned waits=0,polls=0;
        while(client.poll(waits)) {++polls;if(pacer.should_wait(client.made_progress(),waits))++waits;}
        assert(client.succeeded() && body==payload && m.closed==m.opened);
        assert(waits>0 && waits<polls/2 && client.stats().empty_reads==0);
        assert(client.stats().polls==polls+1);
        std::printf("Web burst scheduling: %u productive polls, %u yields (old path %u yields); hardware speed NOT_RUN\n",polls,waits,polls);
        ++cases;
    }
    {
        Mock m;m.chunk=2048;std::string body;HttpsTransfer client(m,sink,&body,100,0);
        assert(client.begin(manifest_url(Channel::Development),0));
        assert(client.poll(1) && client.made_progress()); // request sent, response pending
        assert(client.poll(2) && !client.made_progress() && client.stats().empty_reads==2);
        assert(!client.poll(3,true) && !client.succeeded() && m.closed==m.opened);++cases;
    }
    {Mock m;m.responses={ok};transfer(m,true);}
    {Mock m;m.responses={"HTTP/1.1 302 Found\r\nLocation: https://release-assets.githubusercontent.com/asset\r\n\r\n",ok};transfer(m,true);assert(m.opened==2);}
    {Mock m;m.responses={redirect,ok};transfer(m,true);assert(m.opened==2 && m.request.find("GET /asset HTTP/1.1\r\n")==0);}
    {Mock m;m.responses=std::vector<std::string>(6,"HTTP/1.1 302 Found\r\nLocation: /again\r\n\r\n");transfer(m,false);assert(m.opened==5);}
    for(const char* location:{"http://github.com/x","https://evil.com/x","//evil.com/x"}) {
        Mock m;m.responses={std::string("HTTP/1.1 302 Found\r\nLocation: ")+location+"\r\n\r\n"};transfer(m,false);
    }
    {Mock m;m.fail_open=true;m.reason="DNS FAILED";transfer(m,false);}
    {Mock m;m.fail_tls=true;transfer(m,false);}
    {Mock m;m.stall=true;transfer(m,false);}
    {Mock m;m.responses={ok};transfer(m,false,201);}
    {Mock m;m.disconnect=true;transfer(m,false);}
    {Mock m;m.responses={"HTTP/1.1 200 OK\r\nContent-Length: 6\r\n\r\nhello"};transfer(m,false);}
    {std::string body;Response decoder([](void*,const std::uint8_t*,std::size_t){return false;},nullptr,10);
     assert(!decoder.feed(reinterpret_cast<const std::uint8_t*>(ok.data()),ok.size()));++cases;}
    char directory[]="/tmp/cpb-web-XXXXXX";assert(mkdtemp(directory));const std::filesystem::path root=directory;
    const auto good=uf2();hash(value,good);
    {FirmwareDownload file(value);assert(!file.open(directory,value.bytes));++cases;}
    {FirmwareDownload file(value);assert(file.open(directory,100000));assert(file.write(good.data(),512));} // cancel
    assert(!std::filesystem::exists(root/"CPBWEB00.TMP"));
    {std::ofstream(root/"CPBWEB00.UF2")<<"USER FILE";std::ofstream(root/"CPBWEB01.TMP")<<"INTERRUPTED";
     FirmwareDownload file(value);assert(file.open(directory,100000));assert(!std::strcmp(file.path(),"CPBWEB02.UF2"));
     for(std::size_t i=0;i<good.size();i+=17)assert(file.write(good.data()+i,std::min<std::size_t>(17,good.size()-i)));
     assert(file.verify_and_commit(nullptr,nullptr));assert(std::filesystem::file_size(root/file.path())==good.size());++cases;}
    assert(std::filesystem::file_size(root/"CPBWEB00.UF2")==9 && std::filesystem::file_size(root/"CPBWEB01.TMP")==11);
    for(unsigned failure=0;failure<7;++failure) {
        auto bytes=good;Manifest broken=value;
        if(failure==0)broken.digest[0]^=1;
        if(failure==1)bytes.resize(512);
        if(failure==2){bytes[0]^=1;hash(broken,bytes);}
        if(failure==3){bytes[28]=0;hash(broken,bytes);}
        if(failure==4)broken.build=1041;
        if(failure==6){bytes[12]=0xff;hash(broken,bytes);}
        FirmwareDownload file(broken);assert(file.open(directory,100000));const auto path=file.path();
        assert(file.write(bytes.data(),bytes.size()));
        assert(!file.verify_and_commit(failure==5?+[](void*,std::uint32_t,std::uint32_t){return false;}:nullptr,nullptr));
        assert(!std::filesystem::exists(root/path));++cases;
    }
    {Integrity digest(value);assert(!digest.feed(good.data(),good.size()+1));assert(digest.finish());++cases;}
    // Multi-megabyte hashing is incremental and bounded, independent oracle.
    {std::vector<std::uint8_t> large(3*1024*1024,0xa5);Manifest m=value;hash(m,large);Integrity digest(m);
     for(std::size_t i=0;i<large.size();i+=512)assert(digest.feed(large.data()+i,512));
     assert(!digest.finish());++cases;}
    // A full multi-MB UF2 traverses SD staging, readback hash, the shared UF2
    // inspector and atomic publication, not just the hash accumulator.
    {const auto large=uf2(6144);Manifest m=value;hash(m,large);
     FirmwareDownload file(m);assert(file.open(directory,large.size()+65536));
     for(std::size_t i=0;i<large.size();i+=1024)assert(file.write(large.data()+i,1024));
     assert(file.verify_and_commit(nullptr,nullptr));
     assert(std::filesystem::file_size(root/file.path())==large.size());++cases;}
    // Fragment sizes crossing 8 KiB boundaries, exact batches and a final tail.
    // Independent readback compares every byte, not just the file size.
    for(unsigned blocks:{16u,17u,33u}) {
        const auto payload=uf2(blocks);Manifest m=value;hash(m,payload);
        FirmwareDownload file(m,+[]()->std::uint64_t {static std::uint64_t t=0;return ++t;});
        assert(file.open(directory,payload.size()+65536));
        std::size_t calls=0;
        for(std::size_t i=0;i<payload.size();) {
            const auto n=std::min<std::size_t>((i%3)?137:2049,payload.size()-i);
            assert(file.write(payload.data()+i,n));i+=n;++calls;
        }
        assert(file.metrics().write_calls==payload.size()/FirmwareDownload::batch_bytes);
        assert(file.verify_and_commit(nullptr,nullptr));
        assert(file.metrics().write_calls==(payload.size()+8191)/8192);
        assert(file.metrics().hash_us==calls+1 && file.metrics().seal_us==1);
        assert(file.metrics().write_us==file.metrics().write_calls);
        std::ifstream in(root/file.path(),std::ios::binary);
        const std::vector<std::uint8_t> saved((std::istreambuf_iterator<char>(in)),{});
        assert(saved==payload);++cases;
    }
    // Cancel before flushing the final buffered tail: no writes/publication.
    {FirmwareDownload file(value);assert(file.open(directory,100000));
     assert(file.write(good.data(),good.size()));assert(file.metrics().write_calls==0);
     const std::string path=file.path();
     assert(!file.verify_and_commit(+[](void*,std::uint32_t,std::uint32_t){return false;},nullptr));
     assert(file.metrics().write_calls==0 && !std::filesystem::exists(root/path));++cases;}
    // Real short-write failure at the file layer, after admission into a batch.
    {const auto payload=uf2(32);Manifest m=value;hash(m,payload);
     FirmwareDownload file(m);assert(file.open(directory,100000));const std::string path=file.path();
     struct rlimit old_limit;assert(getrlimit(RLIMIT_FSIZE,&old_limit)==0);
     auto limited=old_limit;limited.rlim_cur=4096;
     const auto old_signal=std::signal(SIGXFSZ,SIG_IGN);assert(old_signal!=SIG_ERR);
     assert(setrlimit(RLIMIT_FSIZE,&limited)==0);
     const bool accepted=file.write(payload.data(),payload.size());
     assert(setrlimit(RLIMIT_FSIZE,&old_limit)==0);std::signal(SIGXFSZ,old_signal);
     assert(!accepted);assert(!file.write(payload.data(),1));
     assert(!file.verify_and_commit(nullptr,nullptr));
     assert(!std::filesystem::exists(root/path));
     assert(!std::filesystem::exists(root/(path.substr(0,path.size()-3)+"TMP")));++cases;}
    // Only a fully validated disk image can hand off a one-shot locked plan.
    {rmb::firmware_update::VerifiedFirmware empty;
     assert(!empty.retain_lock(release_test_lock));assert(!empty.claim("CPBWEB00.UF2"));++cases;}
    for(unsigned blocks:{16u,17u,33u}) {
        auto payload=uf2(blocks);
        if(blocks==33) {
            std::vector<std::uint8_t> metadata(512);
            auto word=[&](unsigned offset,std::uint32_t value){for(unsigned b=0;b<4;++b)metadata[offset+b]=value>>(8*b);};
            word(0,0x0a324655);word(4,0x9e5d5157);word(8,0xa000);word(12,0x10ffff00);
            word(16,256);word(20,0);word(24,2);word(28,0xe48bff57);word(508,0x0ab16f30);
            std::fill(metadata.begin()+32,metadata.begin()+288,0xef);
            payload.insert(payload.begin(),metadata.begin(),metadata.end());
        }
        Manifest m=value;hash(m,payload);
        const auto released=lock_releases;
        {
            FirmwareDownload file(m,+[]()->std::uint64_t {static std::uint64_t t=0;return ++t;});
            rmb::firmware_update::VerifiedFirmware result;
            assert(file.open(directory,payload.size()+65536));
            assert(file.write(payload.data(),payload.size()));
            unsigned progress_calls=0;
            assert(file.verify_and_commit(+[](void* p,std::uint32_t,std::uint32_t){++*static_cast<unsigned*>(p);return true;},&progress_calls,&result));
            const auto chunks=(payload.size()+8191)/8192;
            assert(file.metrics().read_calls==chunks && file.metrics().read_us==chunks);
            assert(file.metrics().read_hash_us==chunks+1);
            assert(progress_calls==chunks+2); // pre-flush, each batch, validated completion
            assert(result.bytes()==payload.size() && result.plan().blocks==blocks);
            for(unsigned i=0;i<blocks;++i)
                assert(result.checksums()[i]==rmb::uf2_update::checksum(payload.data()+(i+result.plan().file_first_block)*512,512));
            assert(!result.claim(result.path())); // no retained lock yet
            assert(!result.retain_lock(nullptr));assert(result.retain_lock(release_test_lock));
            assert(!result.retain_lock(release_test_lock));assert(!result.claim("OTHER.UF2"));
            assert(result.claim(result.path()));assert(!result.claim(result.path()));
            assert(lock_releases==released);
        }
        assert(lock_releases==released+1);++cases;
    }
    // Invalid/cancelled images cannot mint a reusable result or retain a lock.
    for(bool cancel:{false,true}) {
        Manifest m=value;if(!cancel)m.digest[0]^=1;
        FirmwareDownload file(m);rmb::firmware_update::VerifiedFirmware result;
        assert(file.open(directory,100000));assert(file.write(good.data(),good.size()));
        assert(!file.verify_and_commit(cancel?+[](void*,std::uint32_t,std::uint32_t){return false;}:nullptr,nullptr,&result));
        assert(!result.retain_lock(release_test_lock) && !result.claim(file.path()));++cases;
    }
    {rmb::firmware_update::Confirmation first,second;using rmb::firmware_update::Decision;
     assert(first.process(13,false,false)==Decision::Cancel);
     assert(second.process(13,false,true)==Decision::Pending);assert(!second.update_selected());++cases;}
    std::filesystem::remove_all(root);
    std::printf("v0.99 protocol/manifest/download cases: %u PASS (plus all fragmentation offsets)\n",cases);
}
