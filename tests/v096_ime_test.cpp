#include "kana_ime.hpp"
#include "utf8_text_layout.hpp"
#include <cassert>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
bool fail_allocation=false;
std::vector<unsigned char> data;
rmb::kana_dictionary::Dictionary dictionary;
rmb::kana_dictionary::Status forced=rmb::kana_dictionary::Status::Ready;
std::size_t calls=0;
bool read(void*,std::uint32_t at,void* out,std::size_t n) {
    if(at>data.size() || n>data.size()-at) return false;
    std::memcpy(out,data.data()+at,n);return true;
}
}
void* operator new(std::size_t n,const std::nothrow_t&) noexcept {
    if(fail_allocation) return nullptr;
    try { return ::operator new(n); } catch(...) { return nullptr; }
}
namespace rmb::platform {
ConsoleMode get_console_mode(){return ConsoleMode::Lcd;}
bool terminal_console_enabled(){return false;}
void serial_put_string_raw(const char*){}
void fill_legacy_rect(int,int,int,int,std::uint32_t){}
void draw_legacy_text_rect(int,int,int,int,const char*,std::uint32_t,std::uint32_t){}
}
static void type(rmb::kana_input::Controller& c,const char* text) { for(;*text;++text) assert(c.append_ascii(*text)); }
int main() {
    using namespace rmb;using namespace kana_input;using namespace kana_dictionary;
    std::ifstream f("dictionaries/CPB/DICT/SKK_M.CPD",std::ios::binary);assert(f);
    data={std::istreambuf_iterator<char>(f),{}};
    Reader r{nullptr,static_cast<std::uint32_t>(data.size()),read};assert(dictionary.validate(r));
    service.search=[](const char* reading,std::uint32_t first,Page& output) {
        ++calls;if(forced!=Status::Ready) return forced;
        Page staging;const auto s=dictionary.search({nullptr,static_cast<std::uint32_t>(data.size()),read},reading,first,staging);
        if(s==Status::Ready) output=staging;
        return s;
    };
    Controller c;c.set_mode(Mode::KanaKanji);
    type(c,"NiHoNgO");const std::string raw=c.original(),reading=c.reading();
    const char* forms[]={"にほんご","ニホンゴ","ﾆﾎﾝｺﾞ","ＮｉＨｏＮｇＯ","NiHoNgO"};
    for(int pass=0;pass<3;++pass) for(int i=0;i<5;++i) {
        auto event=c.process(0x81+i);assert(event.consumed && !event.commit);
        assert(std::string(c.preview())==forms[i] && std::string(c.original())==raw && std::string(c.reading())==reading);
        assert(c.mode()==Mode::KanaKanji);
    }
    assert(c.process(' ').consumed && c.selecting() && std::string(c.preview())=="日本語");
    assert(c.process('\n').commit && c.selecting()); // Owner inserts before clear.
    for(int i=0;i<5;++i) {
        assert(c.process(0x81+i).consumed && !c.selecting());assert(std::string(c.preview())==forms[i]);
        c.process(' ');assert(c.selecting() && std::string(c.preview())=="日本語");
    }
    for(int key:{0x86,0x87,0x88,0x89,0x90}) { assert(c.process(key).consumed);assert(c.selecting()); }
    assert(input_hotkeys::normalize_function_key(0x81,true)==0x86);
    c.process(0xb1);assert(!c.selecting() && c.pending());
    c.process(0xb1);assert(!c.pending() && !c.process(0x81).consumed);
    c.clear();type(c,"kou");c.process(' ');assert(c.total()==93 && c.selected()==0);
    const auto original_calls=calls;
    for(int i=0;i<7;++i)c.process(' ');
    assert(calls==original_calls && c.selected()==7);
    c.process(' ');assert(c.selected()==8 && calls==original_calls+1);
    c.process(0xb5);assert(c.selected()==7);
    forced=Status::IoError;
    const auto selected_text=std::string(c.preview());
    c.process(0xb6);assert(c.selected()==7 && std::string(c.preview())==selected_text && c.notice());
    forced=Status::Ready;
    for(unsigned i=0;i<c.total();++i)c.process(' ');
    assert(c.selected()==7); // Complete cycle wraps.
    c.process(0x08);assert(!c.selecting() && std::string(c.reading())=="こう");
    c.process(0x08);assert(std::string(c.reading())=="こ" && std::string(c.original())=="ko");
    c.process(' ');assert(c.selecting());
    c.process('a');assert(!c.selecting() && std::string(c.reading())=="こあ" && std::string(c.original())=="koa");
    c.clear();type(c,"aaaaaa");c.process(' ');assert(!c.selecting() && c.pending() && c.notice());
    assert(c.process('\n').commit && std::string(c.finalized())=="ああああああ");
    for(auto status:{Status::Unavailable,Status::Busy,Status::Missing,Status::Invalid,Status::IoError,Status::NoMemory,Status::Limit}) {
        forced=status;c.clear();type(c,"nihongo");c.process(' ');assert(!c.selecting() && c.pending() && c.notice());
        assert(std::string(c.original())=="nihongo" && std::string(c.finalized())=="にほんご");
    }
    forced=Status::Ready;
    // Stage 3: keep the selected row, clamp on an incomplete last page, do
    // not wrap at boundaries, and never publish a failed replacement page.
    c.clear();type(c,"kou");c.process(' ');
    c.process(0xb6);c.process(0xb6);assert(c.selected()==2);
    c.process(0xb6,false,true);assert(c.selected()==10);
    c.process(0xb5,false,true);assert(c.selected()==2);
    const auto at_first=calls;c.process(0xb5,false,true);assert(c.selected()==2 && calls==at_first);
    forced=Status::IoError;const auto page_text=std::string(c.preview());
    c.process(0xb6,false,true);assert(c.selected()==2 && std::string(c.preview())==page_text);
    forced=Status::Ready;
    for(int i=0;i<11;++i)c.process(0xb6,true,true);
    assert(c.selected()==90);
    c.process(0xb6,false,true);assert(c.selected()==90);
    c.process(0xb5,false,true);assert(c.selected()==82);
    c.process(0xb1);assert(!c.selecting() && std::string(c.reading())=="こう");
    // The built-in MCU maps Shift+Up/Down to PageUp/PageDown, rather than
    // returning an arrow plus modifier. External/Serial page keys agree.
    c.clear();type(c,"kou");c.process(' ');c.process(0xb6);c.process(0xb6);
    assert(c.process(0xd7).consumed && c.selected()==10);
    assert(c.process(0xd6).consumed && c.selected()==2);
    const auto page_boundary_calls=calls;
    assert(c.process(0xd6,true).consumed && calls==page_boundary_calls);
    for(auto status:{Status::IoError,Status::Cancelled}) {
        forced=status;const auto kept=std::string(c.preview());
        assert(c.process(0xd7).consumed && c.selected()==2 && std::string(c.preview())==kept);
    }
    forced=Status::Ready;
    for(int i=0;i<11;++i) assert(c.process(0xd7,true).consumed);
    assert(c.selected()==90);
    assert(c.process(0xd7,true).consumed && c.selected()==90);
    c.process(0xb1);
    Controller allocation;allocation.set_mode(Mode::KanaKanji);type(allocation,"nihongo");
    fail_allocation=true;allocation.process(' ');assert(!allocation.selecting() && allocation.pending() && allocation.notice());
    fail_allocation=false;allocation.process(' ');assert(allocation.selecting());
    // Aliases/compound kana retain exact typed prefixes on code-point deletion.
    c.clear();type(c,"kya");c.process(0x85);c.process(0x08);
    assert(std::string(c.original())=="ky" && std::string(c.reading())=="き");
    c.process('u');assert(std::string(c.original())=="kyu" && std::string(c.reading())=="きう");
    c.clear();type(c,"kan'i");c.process(0x85);assert(std::string(c.preview())=="kan'i");
    c.process(0x08);assert(std::string(c.original())=="kan'" && std::string(c.reading())=="かん");
    c.clear();type(c,"nn");c.process(0x85);c.process(0x08);assert(!c.pending() && std::string(c.original()).empty());
    c.clear();type(c,"gappavu");c.process(0x83);assert(std::string(c.finalized())=="ｶﾞｯﾊﾟｳﾞ");
    assert(utf8::display_columns("ｶﾞ",6,TextScreenMode::Text16)==2);
    assert(utf8::display_columns("ガ",3,TextScreenMode::Text16)==2);
    assert(utf8::display_columns("Ａaﾊﾟ日本",16,TextScreenMode::Text16)==9);
    const auto wrap=utf8::visual_cursor("123456789012345678901234567890123456789ｶﾞ",45,45,40,TextScreenMode::Text16,false);
    assert(wrap.row==1 && wrap.column==1);
    c.clear();for(std::size_t i=0;i<Composition::kSourceBytes;++i)assert(c.append_ascii('Q'));
    const auto full=std::string(c.original());assert(!c.append_ascii('Q') && std::string(c.original())==full);
    c.process(0x84);assert(c.size()==Composition::kDisplayBytes && utf8::valid(c.preview(),c.size()));
    for(std::size_t i=0;i<Composition::kSourceBytes;++i)assert(c.backspace());
    assert(!c.pending());
    std::puts("v096 shared IME: five forms / retained reading+roman / real candidates / events / failure / bounds PASS");
}
