#include "kana_ime.hpp"
#include "picocalc_display.hpp"
#include "psram.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace rmb::platform {
void audio_service() {}
ConsoleMode get_console_mode() { return ConsoleMode::Lcd; }
bool terminal_console_enabled() { return false; }
void serial_put_string_raw(const char*) {}
void fill_legacy_rect(int x,int y,int w,int h,std::uint32_t color) {
    picocalc::display::fill_legacy_rect(x,y,w,h,color);
}
void draw_legacy_text_rect(int x,int y,int w,int h,const char* text,std::uint32_t fg,std::uint32_t bg) {
    picocalc::display::draw_legacy_text_rect(x,y,w,h,text,fg,bg);
}
}
#include "../src/platform/picocalc/display.cpp"
namespace rmb::psram { void test_set_available(bool); }
namespace {
struct Source {
    std::vector<unsigned char> data;
    std::size_t reads=0;
    explicit Source(const char* path) {
        std::ifstream input(path,std::ios::binary);assert(input);
        data.assign(std::istreambuf_iterator<char>(input),{});
    }
    static bool read(void* context,std::uint32_t at,void* out,std::size_t n) {
        auto& self=*static_cast<Source*>(context);++self.reads;
        if(at>self.data.size() || n>self.data.size()-at) return false;
        std::memcpy(out,self.data.data()+at,n);return true;
    }
};
Source font("fonts/CPB/FONTS/SHINOGO16.CPF"),dict("dictionaries/CPB/DICT/SKK_M.CPD");
rmb::fonts::FontCache cache;
rmb::kana_dictionary::Dictionary dictionary;
std::size_t ensures=0,queries=0,glyphs=0;
bool fail_page=false;
struct Cost {
    std::size_t bytes=popup_display_test::spi_bytes,calls=popup_display_test::spi_calls,
        windows=popup_display_test::address_windows,font_reads=font.reads,dict_reads=dict.reads,
        font_ensures=ensures,dict_queries=queries,font_glyphs=glyphs;
    Cost delta() const {
        return {popup_display_test::spi_bytes-bytes,popup_display_test::spi_calls-calls,
            popup_display_test::address_windows-windows,font.reads-font_reads,dict.reads-dict_reads,
            ensures-font_ensures,queries-dict_queries,glyphs-font_glyphs};
    }
    void report(const char* mode,const char* operation) const {
        std::fprintf(stderr,"IME %s %s: LCD %zu bytes/%zu calls/%zu windows (%.3f ms@25MHz), font %zu reads/%zu ensure/%zu glyph, dictionary %zu reads/%zu query\n",
            mode,operation,bytes,calls,windows,double(bytes)*8/25000,font_reads,font_ensures,font_glyphs,dict_reads,dict_queries);
    }
};
std::vector<std::uint32_t> pixels() { return popup_display_test::gram; }
}
int main() {
    using namespace rmb;using namespace picocalc::display;
    assert(dictionary.validate({&dict,static_cast<std::uint32_t>(dict.data.size()),Source::read}));
    kana_dictionary::service.search=[](const char* reading,std::uint32_t first,kana_dictionary::Page& page) {
        ++queries;
        if(fail_page) return kana_dictionary::Status::IoError;
        return dictionary.search({&dict,static_cast<std::uint32_t>(dict.data.size()),Source::read},reading,first,page);
    };
    fonts::service.ensure=[]() {
        ++ensures;
        return cache.status()==fonts::Status::Ready || cache.load({&font,static_cast<std::uint32_t>(font.data.size()),Source::read});
    };
    fonts::service.snapshot=[]() { fonts::Snapshot s;s.status=cache.status();s.mode=cache.mode();return s; };
    set_text16_glyph_provider([](std::uint32_t cp,std::uint16_t rows[16],int cells) {
        if(cp<128) return false;
        ++glyphs;
        return cache.glyph(cp,rows,cells,{&font,static_cast<std::uint32_t>(font.data.size()),Source::read});
    });
    platform::text_overlay={draw_utf8_text_rect,restore_text_overlay};
    for(bool psram:{true,false}) {
        cache.invalidate();psram::test_set_available(psram);
        const char* mode=psram?"PSRAM":"SRAM LRU";
        assert(fonts::ensure_loaded());
        assert(cache.mode()==(psram?fonts::CacheMode::PsramFull:fonts::CacheMode::SramLru));
        runtime_screen::editor_active=true;assert(set_screen_mode(TextScreenMode::Text16));
        set_status_area_enabled(false);set_function_key_bar_enabled(false);clear();
        for(int row=0;row<runtime_rows();++row) draw_text_row(row,"A日本語 SOURCE",0x00ff80,0);
        draw_text_row(4,"AAAAAAAA日本語 SOURCE",0x00ff80,0);
        set_cursor_position(8,4);set_cursor_visible(true);set_cursor_visible(false);
        const auto background=pixels();
        kana_input::Controller c;c.set_mode(kana_input::Mode::KanaKanji);
        for(char ch:std::string("kou")) assert(c.append_ascii(ch));
        const auto original=std::string(c.original()),reading=std::string(c.reading());
        const Cost first;assert(c.process(' ').consumed && c.selecting());c.render_candidates({32,56,256,176});
        first.delta().report(mode,"first");
        // The input loop hides an already hidden caret on entry, timeout and
        // wake. Its source cell (including either half of a wide glyph) must
        // never be repainted over the candidate window.
        auto hide_over_candidates=[&] {
            const auto window=pixels();const Cost hidden;
            for(int column:{8,9,12}) {
                text16->column=column;text16->row=4;
                for(int i=0;i<8;++i) set_cursor_visible(false);
            }
            assert(pixels()==window && hidden.delta().bytes==0);
        };
        hide_over_candidates();
        const Cost move;assert(c.process(0xb6).consumed && c.selected()==1);c.render_candidates({32,56,256,176});
        const auto moved=move.delta();moved.report(mode,"same page");
        assert(moved.bytes<25000 && moved.windows<64 && moved.calls<400);
        assert(moved.font_reads==0 && moved.dict_reads==0 && moved.font_ensures==0 && moved.dict_queries==0);
        hide_over_candidates();
        const Cost idle;c.render_candidates({32,56,256,176});assert(idle.delta().bytes==0 && idle.delta().font_glyphs==0);
        for(int i=0;i<6;++i) { c.process(0xb6);c.render_candidates({32,56,256,176}); }
        assert(c.selected()==7);
        const Cost boundary;c.process(0xb6);c.render_candidates({32,56,256,176});
        const auto paged=boundary.delta();paged.report(mode,"page boundary");
        assert(c.selected()==8 && paged.dict_queries==1 && paged.font_ensures==0);
        assert(paged.bytes<105000 && paged.windows<250); // Item area, no frame/full-window fill.
        hide_over_candidates();
        c.process(0xb5);c.render_candidates({32,56,256,176});assert(c.selected()==7);
        fail_page=true;const auto chosen=std::string(c.preview());
        const Cost failed;c.process(0xb6);c.render_candidates({32,56,256,176});
        assert(c.selected()==7 && std::string(c.preview())==chosen && c.notice());
        assert(failed.delta().bytes==0);fail_page=false;
        const Cost cancel;assert(c.process(0x1b).consumed && !c.selecting());
        restore_text_overlay(32,56,256,176);cancel.delta().report(mode,"cancel restore");
        assert(pixels()==background && std::string(c.original())==original && std::string(c.reading())==reading);
        c.process(' ');c.render_candidates({32,56,256,176});
        const Cost enter;assert(c.process('\n').commit);const auto inserted=std::string(c.finalized());
        assert(!inserted.empty());c.clear();restore_text_overlay(32,56,256,176);
        enter.delta().report(mode,"enter restore");assert(pixels()==background && !c.pending());
    }
    // Cursor lifecycle uses the production LCD pixel fixture in both modes.
     for(auto mode:{TextScreenMode::Legacy,TextScreenMode::Text16}) {
      assert(set_screen_mode(mode));clear();
      set_cursor_position(8,4);put_string("日本語A");set_cursor_position(8,4);
      const auto source_pixels=popup_display_test::gram;
      set_cursor_visible(true);set_cursor_position(12,5);set_cursor_visible(false);
      assert(popup_display_test::gram==source_pixels);
      set_cursor_position(8,4);set_cursor_visible(true);set_cursor_visible(false);
      fill_legacy_rect(32,56,256,176,0x203040);
      const auto overlay_pixels=popup_display_test::gram;
      const auto overlay_bytes=popup_display_test::spi_bytes;
      for(int i=0;i<8;++i)set_cursor_visible(false);
      enter_standby();leave_standby();set_cursor_visible(false);
      assert(popup_display_test::gram==overlay_pixels);
      // Standby command traffic is allowed, but no address window or pixel write.
      assert(popup_display_test::spi_bytes==overlay_bytes+4);
      set_cursor_visible(true);clear();
      const auto cleared_bytes=popup_display_test::spi_bytes;
      set_cursor_visible(false);assert(popup_display_test::spi_bytes==cleared_bytes);
      set_cursor_visible(true);assert(set_screen_mode(mode));
      const auto switched_bytes=popup_display_test::spi_bytes;
      set_cursor_visible(false);assert(popup_display_test::spi_bytes==switched_bytes);
     }
    std::puts("v096 production IME/LCD SPI budget, dictionary/font cache, page failure and restoration PASS");
}
