#include "kana_ime.hpp"
#include "kana_dictionary_test_fixture.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
bool fail_allocation=false;
int allocation_fail_after=-1;
bool allocation_failure() {
    if(fail_allocation || allocation_fail_after==0) return true;
    if(allocation_fail_after>0) --allocation_fail_after;
    return false;
}
dictionary_test_fixture::Input* service_input=nullptr;
rmb::kana_dictionary::Dictionary* service_dictionary=nullptr;
std::size_t calls=0;
bool fail_page=false;
}
void* operator new(std::size_t n,const std::nothrow_t&) noexcept {
    if(allocation_failure()) return nullptr;
    try {return ::operator new(n);}catch(...){return nullptr;}
}
void* operator new[](std::size_t n,const std::nothrow_t&) noexcept {
    if(allocation_failure()) return nullptr;
    try {return ::operator new[](n);}catch(...){return nullptr;}
}
namespace rmb::platform {
ConsoleMode get_console_mode(){return ConsoleMode::Lcd;}
bool terminal_console_enabled(){return false;}
void serial_put_string_raw(const char*){}
void fill_legacy_rect(int,int,int,int,std::uint32_t){}
void draw_legacy_text_rect(int,int,int,int,const char*,std::uint32_t,std::uint32_t){}
}
namespace {
using namespace rmb::kana_dictionary;
using dictionary_test_fixture::Input;
std::vector<std::string> all(Dictionary& dictionary,Input& input,const char* reading) {
    Page page;std::vector<std::string> results;
    for(std::uint32_t first=0;;first+=kPageItems) {
        assert(dictionary.search(input.reader(),reading,first,page)==Status::Ready);
        assert(page.first==first && page.count<=kPageItems);
        for(std::size_t i=0;i<page.count;++i) results.emplace_back(page.text[i]);
        if(first+page.count==page.total) break;
    }
    return results;
}
void type(rmb::kana_input::Controller& c,const char* roman) {for(;*roman;++roman)assert(c.append_ascii(*roman));}
void bind(Dictionary& dictionary,Input& input) {
    service_dictionary=&dictionary;service_input=&input;
    service.search=[](const char* reading,std::uint32_t first,Page& output) {
        ++calls;
        if(fail_page) {
            output.first=999;output.total=1000;output.count=1;std::strcpy(output.text[0],"BROKEN");
            return Status::IoError;
        }
        return service_dictionary->search(service_input->reader(),reading,first,output);
    };
}
}
int main() {
    using namespace rmb;using namespace kana_input;using namespace kana_dictionary;
    Input input{dictionary_test_fixture::build({
        {"かく",{"角","書く"}}, {"かk",{"書","描","角"}},
        {"たべる",{"食べる"}}, {"たべr",{"食べ","他辺"}}, {"たb",{"食","賜"}},
        {"よm",{"読","呼","詠"}},
        {"はなs",{"話"}}, {"まt",{"待"}}, {"まc",{"持"}},
        {"あそh",{"遊"}}, {"あそf",{"游"}},
        {"とz",{"閉"}}, {"とj",{"綴"}},
        {"もt",{"持"}}, {"もc",{"盛"}},
        {"はk",{"発"}}, {"はc",{"撥"}},
        {"くg",{"潜"}}, {"てb",{"手"}}, {"おp",{"追"}},
        {"のn",{"飲"}}, {"にk",{"似"}}, {"にx",{"新"}}, {"にl",{"仁"}}
    })};
    Dictionary dictionary;assert(dictionary.validate(input.reader()));
    assert((all(dictionary,input,"かく")==std::vector<std::string>{"角","書く","描く","角く"}));
    assert((all(dictionary,input,"たべる")==std::vector<std::string>{"食べる","他辺る","賜べる"}));
    assert((all(dictionary,input,"よむ")==std::vector<std::string>{"読む","呼む","詠む"}));
    bind(dictionary,input);Controller c;c.set_mode(Mode::KanaKanji);
    for(const auto& example:std::vector<std::pair<std::string,std::string>>{
        {"hanashi","話し"},{"hanasi","話し"},{"machi","待ち"},{"mati","待ち"},
        {"asofu","遊ふ"},{"asohu","遊ふ"},{"toji","閉じ"},{"tozi","閉じ"},
        {"motta","持った"},{"moltuta","持った"},{"hakkaku","発っかく"},
        {"kuguru","潜ぐる"},{"teberu","手べる"},{"oppu","追っぷ"},
        {"nonn","飲ん"},{"non'","飲ん"},{"nikyu","似きゅ"},{"nixyu","新ゅ"}
    }) {
        c.clear();type(c,example.first.c_str());c.process(' ');
        if(!c.selecting() || std::string(c.finalized())!=example.second) std::fprintf(stderr,"roman=%s reading=%s actual=%s expected=%s\n",example.first.c_str(),c.reading(),c.finalized(),example.second.c_str());
        assert(c.selecting() && std::string(c.finalized())==example.second);
    }
    c.clear();type(c,"taber");c.process(' ');assert(!c.selecting() && std::string(c.reading())=="たべr");
    c.clear();type(c,"taberu");c.process(' ');assert(c.selecting());
    const std::string original=c.original(),reading=c.reading();
    c.return_to_reading();assert(!c.selecting() && std::string(c.original())==original && std::string(c.reading())==reading);
    c.process(' ');assert(c.selecting());
    assert(c.process('\n').commit && std::string(c.finalized())=="食べる");
    c.process(0x1b);assert(!c.selecting() && c.pending());c.process(0x1b);assert(!c.pending());
    // Exact-first stable order, cross-source duplicates, and every result page.
    std::vector<std::string> exact,raw,expected;
    for(int i=0;i<20;++i) {char s[32];std::snprintf(s,sizeof(s),"exact%02d",i);exact.emplace_back(s);expected.emplace_back(s);}
    raw.push_back("exact00"); // becomes exact00る, distinct after completion
    for(int i=0;i<25;++i) {char s[32];std::snprintf(s,sizeof(s),"stem%02d",i);raw.emplace_back(s);}
    expected.emplace_back("exact00る");for(std::size_t i=1;i<raw.size();++i)expected.push_back(raw[i]+"る");
    exact.emplace_back("stem03る");expected.insert(expected.begin()+20,"stem03る");
    expected.erase(expected.begin()+25); // same finished string appears only once, exact priority
    Input pages{dictionary_test_fixture::build({{"たべる",exact},{"たべr",raw}})};
    Dictionary paging;assert(paging.validate(pages.reader()));
    auto results=all(paging,pages,"たべる");
    assert(results.size()==exact.size()+raw.size()-1);
    assert(results==expected);
    // Cached pages need only the candidates on the requested page, not rescans.
    Page page;const auto before=pages.reads;
    assert(paging.search(pages.reader(),"たべる",32,page)==Status::Ready && pages.reads-before<=2*kPageItems);
    const Page retained=page;pages.fail_at=0;
    assert(paging.search(pages.reader(),"たべる",0,page)==Status::IoError && !std::memcmp(&page,&retained,sizeof(page)));
    pages.fail_at=0xffffffff;
    bind(paging,pages);c.clear();type(c,"taberu");c.process(' ');
    for(int i=0;i<7;++i)c.process(' ');
    assert(c.selected()==7);
    const auto selected=std::string(c.preview());fail_page=true;c.process(' ');
    assert(c.selected()==7 && c.selecting() && std::string(c.preview())==selected && c.notice());
    fail_page=false;c.process(' ');assert(c.selected()==8);
    // Completed bytes, not raw bytes, determine retention. No UTF-8 truncation.
    std::string kanji;for(int i=0;i<63;++i)kanji+="漢";
    Input capacity{dictionary_test_fixture::build({{"たべr",{kanji,kanji+"a"}},{"たb",{kanji.substr(0,186)}}})};
    Dictionary bounded;assert(bounded.validate(capacity.reader()));
    const auto completion=all(bounded,capacity,"たべる");
    assert(completion.size()==2 && completion[0].size()==192 && completion[1].size()==192);
    assert(utf8::valid(completion[0].c_str(),completion[0].size()));
    // Any allocation failure leaves the successful old query and page intact.
    page=retained;fail_allocation=true;
    assert(paging.search(pages.reader(),"よむ",0,page)==Status::NoMemory && !std::memcmp(&page,&retained,sizeof(page)));
    fail_allocation=false;assert(paging.search(pages.reader(),"たべる",32,page)==Status::Ready);
    assert(dictionary.search(input.reader(),"かく",0,page)==Status::Ready);
    const Page allocation_retained=page;
    for(int failure=0;failure<3;++failure) {
        allocation_fail_after=failure;
        assert(dictionary.search(input.reader(),"よむ",0,page)==Status::NoMemory);
        assert(!std::memcmp(&page,&allocation_retained,sizeof(page)));
        allocation_fail_after=-1;
        assert(dictionary.search(input.reader(),"かく",0,page)==Status::Ready);
    }
    // Query bound rejects the entire result instead of silently losing pages.
    std::vector<std::string> excessive;for(std::size_t i=0;i<=kMaximumQueryCandidates;++i)excessive.push_back("candidate"+std::to_string(i));
    Input limit{dictionary_test_fixture::build({{"かく",excessive}})};Dictionary limited;assert(limited.validate(limit.reader()));
    assert(limited.search(limit.reader(),"かく",0,page)==Status::Limit);
    // Exact-only Stage8 dictionaries remain usable with their original bytes.
    Input old{dictionary_test_fixture::build({{"かく",{"角","画"}},{"にほんご",{"日本語"}}})};
    Dictionary legacy;assert(legacy.validate(old.reader()));assert((all(legacy,old,"かく")==std::vector<std::string>{"角","画"}));
    // Maximum reading boundary count and byte length stay bounded.
    std::string long_reading;for(int i=0;i<128;++i)long_reading+="あ";
    Input longest{dictionary_test_fixture::build({{long_reading,{"長"}},{"あa",{"亜"}}})};
    Dictionary long_dictionary;assert(long_dictionary.validate(longest.reader()));
    const auto long_results=all(long_dictionary,longest,long_reading.c_str());assert(long_results[0]=="長");
    assert(long_dictionary.search(longest.reader(),(long_reading+"あ").c_str(),0,page)==Status::NotFound);
    // Real, pinned M and L both use the very same reader and search path.
    for(const char* path:{"dictionaries/CPB/DICT/SKK_M.CPD","optional-dictionaries/CPB/DICT/SKK_L.CPD"}) {
        std::ifstream f(path,std::ios::binary);assert(f);Input actual;actual.bytes={std::istreambuf_iterator<char>(f),{}};
        Dictionary real;
        auto clock=std::chrono::steady_clock::now();
        assert(real.validate(actual.reader()));
        const auto validation_reads=actual.reads;
        auto elapsed=[&] {return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-clock).count();};
        const auto validation_us=elapsed();
        auto previous_reads=actual.reads;clock=std::chrono::steady_clock::now();
        assert(real.search(actual.reader(),"たべる",0,page)==Status::Ready);
        const auto cold_us=elapsed();const auto cold_reads=actual.reads-previous_reads;
        previous_reads=actual.reads;clock=std::chrono::steady_clock::now();
        assert(real.search(actual.reader(),"たべる",0,page)==Status::Ready);
        const auto warm_us=elapsed();const auto warm_reads=actual.reads-previous_reads;
        std::printf("HOST_ONLY %s validate=%lldns/%zucallbacks okuri-cold=%lldns/%zureads warm=%lldns/%zureads\n",path,
                    static_cast<long long>(validation_us),validation_reads,static_cast<long long>(cold_us),static_cast<std::size_t>(cold_reads),
                    static_cast<long long>(warm_us),static_cast<std::size_t>(warm_reads));
        for(const auto& word:std::vector<std::pair<std::string,std::string>>{{"たべる","食べる"},{"かく","書く"},{"よむ","読む"}}) {
            const auto candidates=all(real,actual,word.first.c_str());
            assert(std::find(candidates.begin(),candidates.end(),word.second)!=candidates.end());
        }
        const auto candidates=all(real,actual,"こう");assert(candidates.size()>kPageItems);
        previous_reads=actual.reads;clock=std::chrono::steady_clock::now();
        assert(real.search(actual.reader(),"こう",8,page)==Status::Ready);
        std::printf("HOST_ONLY page8=%lldns/%zureads\n",static_cast<long long>(elapsed()),actual.reads-previous_reads);
        assert(std::find(candidates.begin(),candidates.end(),"乞う")!=candidates.end());
        std::printf("HOST_ONLY %s entries=%lu reads=%zu completed kou=%zu queryheap=%zu maximumqueryheap=%zu\n",path,static_cast<unsigned long>(real.entries()),actual.reads,candidates.size(),real.query_memory_bytes(),Dictionary::maximum_query_memory_bytes());
    }
    service={};std::puts("v096 okurigana: real M/L, exact-first/boundaries/aliases/dedup/paging/UTF8/capacity/failures PASS");
}
