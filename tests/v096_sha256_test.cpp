#include "sha256.hpp"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {
std::string digest(const std::string& input,std::size_t chunk) {
    rmb::Sha256 sha;
    for(std::size_t at=0;at<input.size();) {const auto n=std::min(chunk,input.size()-at);sha.update(input.data()+at,n);at+=n;}
    unsigned char bytes[32];sha.finish(bytes);char text[65];
    for(unsigned i=0;i<32;++i)std::snprintf(text+2*i,3,"%02x",bytes[i]);
    return text;
}
}
int main() {
    for(const auto& vector:std::vector<std::pair<std::string,std::string>>{
            {"","e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
            {"abc","ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
            {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq","248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
            {std::string(1000000,'a'),"cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"}})
        for(std::size_t chunk:{1u,55u,56u,63u,64u,65u,2048u,4096u}) assert(digest(vector.first,chunk)==vector.second);
    std::puts("SHA256 software: empty/abc/multiblock/million-a, chunk and padding boundaries PASS");
}
