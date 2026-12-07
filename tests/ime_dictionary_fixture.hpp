#pragma once
#include "kana_dictionary.hpp"
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <vector>

namespace ime_test_fixture {
inline std::vector<unsigned char> bytes;
inline std::unique_ptr<rmb::kana_dictionary::Dictionary> dictionary;
inline rmb::kana_dictionary::Status forced=rmb::kana_dictionary::Status::Ready;
inline bool read(void*,std::uint32_t at,void* output,std::size_t n) {
    if(at>bytes.size() || n>bytes.size()-at) return false;
    std::memcpy(output,bytes.data()+at,n);return true;
}
inline void bind() {
    using namespace rmb::kana_dictionary;
    std::ifstream f("dictionaries/CPB/DICT/SKK_M.CPD",std::ios::binary);assert(f);
    bytes={std::istreambuf_iterator<char>(f),{}};dictionary=std::make_unique<Dictionary>();
    assert(dictionary->validate({nullptr,static_cast<std::uint32_t>(bytes.size()),read}));
    forced=Status::Ready;
    service.search=[](const char* reading,std::uint32_t first,Page& output) {
        if(forced!=Status::Ready) return forced;
        Page staging;
        const auto result=dictionary->search({nullptr,static_cast<std::uint32_t>(bytes.size()),read},reading,first,staging);
        if(result==Status::Ready) output=staging;
        return result;
    };
}
inline void unbind() { rmb::kana_dictionary::service={};dictionary.reset();bytes.clear(); }
} // namespace ime_test_fixture
