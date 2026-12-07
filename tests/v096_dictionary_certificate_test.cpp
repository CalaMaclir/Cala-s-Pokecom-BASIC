#include "kana_dictionary.hpp"
#include "kana_dictionary_trusted.hpp"
#include "sha256.hpp"
#include "kana_dictionary_test_fixture.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <cstring>

int main(int argc,char** argv) {
    using namespace rmb::kana_dictionary;
    const bool emit=argc==2 && !std::strcmp(argv[1],"--emit");
    assert(argc==1 || emit);
    const char* paths[]={"dictionaries/CPB/DICT/SKK_M.CPD","optional-dictionaries/CPB/DICT/SKK_L.CPD"};
    std::printf("{\"assets\":[");
    for(unsigned i=0;i<2;++i) {
        std::ifstream file(paths[i],std::ios::binary);assert(file);
        dictionary_test_fixture::Input input{{std::istreambuf_iterator<char>(file),{}}};
        Dictionary dictionary;Validator full(dictionary,input.reader(),ValidationMode::Full);
        bool structure=false;
        while(full.state()==ValidationState::Working) {
            full.step();structure|=full.progress().phase==ValidationPhase::Structure;
            assert(!full.progress().trusted_path);
        }
        assert(full.state()==ValidationState::Ready && structure);
        rmb::Sha256 sha;sha.update(input.bytes.data(),input.bytes.size());unsigned char hash[32];sha.finish(hash);
        const auto* p=input.bytes.data()+48;
        const auto crc=p[0]|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24;
        if(!emit) {
            assert(input.bytes.size()==trusted_dictionaries[i].bytes && crc==trusted_dictionaries[i].crc32);
            assert(dictionary.has_okuri()==trusted_dictionaries[i].has_okuri);
            assert(!std::memcmp(hash,trusted_dictionaries[i].sha256,sizeof(hash)));
        }
        std::printf("%s{\"dictionary\":\"%c\",\"bytes\":%zu,\"crc32\":%u,\"entries\":%u,\"has_okuri\":%s,\"sha256\":\"",
                    i?",":"",i?'L':'M',input.bytes.size(),crc,dictionary.entries(),dictionary.has_okuri()?"true":"false");
        for(auto byte:hash)std::printf("%02x",byte);
        std::printf("\",\"full_production_validation\":\"PASS\"}");
    }
    std::puts("]}");
}
