#include "kana_dictionary.hpp"
#include "kana_dictionary_test_fixture.hpp"
#include "utf8.hpp"
#include <cassert>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#include <cstdio>

namespace {
struct Input {
    std::vector<unsigned char> bytes;
    std::size_t reads=0;
    std::uint32_t fail_at=0xffffffff;
};
bool read(void* context,std::uint32_t at,void* output,std::size_t n) {
    auto& input=*static_cast<Input*>(context);++input.reads;
    if(at>=input.fail_at || at>input.bytes.size() || n>input.bytes.size()-at) return false;
    std::memcpy(output,input.bytes.data()+at,n);return true;
}
rmb::kana_dictionary::Reader reader(Input& input) { return {&input,static_cast<std::uint32_t>(input.bytes.size()),read}; }
void put32(std::vector<unsigned char>& data,std::size_t at,std::uint32_t v) { for(int i=0;i<4;++i) data[at+i]=static_cast<unsigned char>(v>>(i*8)); }
void checksum(std::vector<unsigned char>& data) {
    put32(data,48,0);std::uint32_t crc=0xffffffff;
    for(auto byte:data) { crc^=byte;for(int bit=0;bit<8;++bit) crc=(crc>>1)^((crc&1)?0xedb88320u:0); }
    put32(data,48,crc^0xffffffff);
}
}
int main() {
    using namespace rmb::kana_dictionary;
    std::ifstream f("dictionaries/CPB/DICT/SKK_M.CPD",std::ios::binary);
    assert(f);Input input;input.bytes={std::istreambuf_iterator<char>(f),{}};
    Dictionary dictionary;
    const auto started=std::chrono::steady_clock::now();
    assert(dictionary.validate(reader(input)) && dictionary.entries()==7886);
    const auto validation_reads=input.reads;
    const auto validation_us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-started).count();
    assert(dictionary.matches(input.bytes.data(),input.bytes.size()));
    Page page;
    auto previous=input.reads;
    assert(dictionary.search(reader(input),"にほんご",0,page)==Status::Ready);
    assert(page.total==1 && page.count==1 && !std::strcmp(page.text[0],"日本語"));
    assert(input.reads-previous<120); // Exact plus bounded okuri binary lookups, never whole-file scanning.
    assert(dictionary.search(reader(input),"かんじ",0,page)==Status::Ready);
    assert(page.total==5 && !std::strcmp(page.text[0],"漢字") && !std::strcmp(page.text[1],"幹事"));
    assert(dictionary.search(reader(input),"こう",0,page)==Status::Ready && page.total>kPageItems);
    const auto total=page.total;
    assert(dictionary.search(reader(input),"こう",8,page)==Status::Ready && page.first==8 && page.count==8 && page.total==total);
    assert(dictionary.search(reader(input),"こう",total-1,page)==Status::Ready && page.count==1);
    assert(dictionary.search(reader(input),"こう",total,page)==Status::NotFound);
    assert(dictionary.search(reader(input),"ああああああああああ",0,page)==Status::NotFound);
    assert(dictionary.search(reader(input),"\xff",0,page)==Status::NotFound);
    input.fail_at=0;assert(dictionary.search(reader(input),"にほんご",0,page)==Status::IoError);input.fail_at=0xffffffff;
    const auto original=input.bytes;
    for(std::size_t at:{0u,8u,10u,12u,16u,20u,24u,28u,32u,36u,40u,44u,48u,52u,54u,56u,64u}) {
        input.bytes=original;input.bytes[at]^=0xff;
        assert(!dictionary.validate(reader(input)));
        if(at!=48) { checksum(input.bytes);assert(!dictionary.validate(reader(input))); }
    }
    input.bytes=original;
    put32(input.bytes,64+8,0xfffffff0);checksum(input.bytes);assert(!dictionary.validate(reader(input)));
    input.bytes=original;
    auto u32=[&](std::size_t at){const auto* p=input.bytes.data()+at;return p[0]|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24;};
    const auto keys=u32(28),values=u32(36);
    input.bytes[keys]=0xff;checksum(input.bytes);assert(!dictionary.validate(reader(input)));
    input.bytes=original;put32(input.bytes,values,0xffffffff);checksum(input.bytes);assert(!dictionary.validate(reader(input)));
    input.bytes=original;const auto first=u32(values);input.bytes[values+first]=0xff;checksum(input.bytes);assert(!dictionary.validate(reader(input)));
    input.bytes=original;input.bytes.resize(input.bytes.size()-1);assert(!dictionary.validate(reader(input)));
    input.bytes=original;input.fail_at=512;assert(!dictionary.validate(reader(input)));input.fail_at=0xffffffff;
    assert(dictionary.validate(reader(input)));
    // The one-read small-entry path and the larger-entry fallback both retain
    // every offset/text check, even when a corrupt file has a corrected CRC.
    std::string full;for(int i=0;i<64;++i) full+="漢";
    for(const auto& candidates:std::vector<std::vector<std::string>>{{"漢","字","かな"},{full,full,full}}) {
        Input fixture{dictionary_test_fixture::build({{"あ",candidates},{"い",{"伊"}}})};
        const auto clean=fixture.bytes;
        auto value=[&](std::size_t at) {const auto* p=fixture.bytes.data()+at;return p[0]|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24;};
        const auto at=value(36),table=value(at),end=value(at+12);
        assert(dictionary.validate(reader(fixture)));
        for(auto offset:std::vector<std::pair<std::size_t,std::uint32_t>>{
                {at,table+1},{at+4,table},{at+8,end+1},{at+12,end-1}}) {
            fixture.bytes=clean;put32(fixture.bytes,offset.first,offset.second);checksum(fixture.bytes);
            assert(!dictionary.validate(reader(fixture)));
        }
        fixture.bytes=clean;put32(fixture.bytes,at+4,table+1);checksum(fixture.bytes);
        assert(!dictionary.validate(reader(fixture))); // Interior UTF-8 boundary.
        for(unsigned char invalid:{static_cast<unsigned char>(0),static_cast<unsigned char>(31),static_cast<unsigned char>(127),static_cast<unsigned char>(255)}) {
            fixture.bytes=clean;fixture.bytes[at+table]=invalid;checksum(fixture.bytes);
            assert(!dictionary.validate(reader(fixture)));
        }
        fixture.bytes=clean;assert(dictionary.validate(reader(fixture)));
    }
    std::puts("v096 dictionary: real M / binary index / paging / corruption / UTF-8 / short reads PASS");
    std::printf("HOST_ONLY initial validation=%lld us callbacks=%zu; dictionary object=%zu bytes; page=%zu bytes\n",static_cast<long long>(validation_us),validation_reads,sizeof(Dictionary),sizeof(Page));
}
