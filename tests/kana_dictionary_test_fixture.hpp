#pragma once
#include "kana_dictionary.hpp"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// CPBDICT binary fixtures, not an alternate search or conversion model.
namespace dictionary_test_fixture {
using Entries=std::vector<std::pair<std::string,std::vector<std::string>>>;
inline void put16(std::vector<unsigned char>& data,std::size_t at,std::uint16_t v) {
    data[at]=static_cast<unsigned char>(v);data[at+1]=static_cast<unsigned char>(v>>8);
}
inline void put32(std::vector<unsigned char>& data,std::size_t at,std::uint32_t v) {
    for(int i=0;i<4;++i) data[at+i]=static_cast<unsigned char>(v>>(8*i));
}
inline void checksum(std::vector<unsigned char>& data) {
    put32(data,48,0);std::uint32_t crc=0xffffffff;
    for(auto c:data) {crc^=c;for(int bit=0;bit<8;++bit)crc=(crc>>1)^((crc&1)?0xedb88320u:0);}
    put32(data,48,crc^0xffffffff);
}
inline std::vector<unsigned char> build(Entries entries) {
    using namespace rmb::kana_dictionary;
    std::sort(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.first<b.first;});
    std::vector<unsigned char> header(kHeaderBytes),index(entries.size()*kIndexBytes),keys,values;
    for(std::size_t i=0;i<entries.size();++i) {
        const auto& entry=entries[i];const auto at=i*kIndexBytes;
        assert(!entry.first.empty() && !entry.second.empty() && entry.second.size()<=65535);
        std::vector<unsigned char> block((entry.second.size()+1)*4);
        put32(block,0,block.size());
        for(std::size_t j=0;j<entry.second.size();++j) {
            const auto& candidate=entry.second[j];block.insert(block.end(),candidate.begin(),candidate.end());
            put32(block,(j+1)*4,block.size());
        }
        put32(index,at,keys.size());put16(index,at+4,entry.first.size());put16(index,at+6,entry.second.size());
        put32(index,at+8,values.size());put32(index,at+12,block.size());
        keys.insert(keys.end(),entry.first.begin(),entry.first.end());values.insert(values.end(),block.begin(),block.end());
    }
    std::memcpy(header.data(),"CPBDICT\0",8);put16(header,8,1);put16(header,10,kHeaderBytes);
    put32(header,12,0x12345678);put32(header,16,entries.size());put32(header,20,kHeaderBytes);
    put32(header,24,index.size());put32(header,28,kHeaderBytes+index.size());put32(header,32,keys.size());
    put32(header,36,kHeaderBytes+index.size()+keys.size());put32(header,40,values.size());
    put32(header,44,kHeaderBytes+index.size()+keys.size()+values.size());
    put16(header,52,kReadingBytes);put16(header,54,kCandidateBytes);
    header.insert(header.end(),index.begin(),index.end());header.insert(header.end(),keys.begin(),keys.end());
    header.insert(header.end(),values.begin(),values.end());checksum(header);return header;
}
struct Input {
    std::vector<unsigned char> bytes;
    std::size_t reads=0;
    std::uint32_t fail_at=0xffffffff;
    static bool read(void* context,std::uint32_t at,void* output,std::size_t n) {
        auto& self=*static_cast<Input*>(context);++self.reads;
        if(at>=self.fail_at || at>self.bytes.size() || n>self.bytes.size()-at)return false;
        std::memcpy(output,self.bytes.data()+at,n);return true;
    }
    rmb::kana_dictionary::Reader reader() {return {this,static_cast<std::uint32_t>(bytes.size()),read};}
};
} // namespace dictionary_test_fixture
