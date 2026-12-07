#include <cassert>
#include <cstdio>
#include <vector>
#include <chrono>
namespace rmb::platform { void audio_service(){} }
#include "../src/platform/picocalc/display.cpp"
using namespace rmb;
using namespace rmb::picocalc::display;
namespace {
std::size_t glyph_requests=0;
std::vector<std::uint32_t> visible() {
    using namespace popup_display_test;
    std::vector<std::uint32_t> pixels(320*320);
    for(int y=0;y<320;++y) {
        const int physical=y<scroll_top || y>=scroll_top+scroll_area ? y :
            scroll_top+(y-scroll_top+scroll_start-scroll_top+scroll_area)%scroll_area;
        for(int x=0;x<320;++x)pixels[y*320+x]=gram[physical*320+x];
    }
    return pixels;
}
void setup(bool editor=false) {
    set_text16_glyph_provider([](std::uint32_t,std::uint16_t[16],int){++glyph_requests;return false;});
    set_screen_mode(TextScreenMode::Legacy);runtime_screen::editor_active=editor;
    set_status_area_enabled(!editor);set_function_key_bar_enabled(!editor);
    set_screen_mode(TextScreenMode::Text16);set_text_color(0x00ff80,0);
    for(int row=0;row<3;++row)draw_legacy_text_row(row,"STATUS / EDITOR HEADER",0xffffff,0x102030);
    for(int row=36;row<40;++row)draw_legacy_text_row(row,"FIXED F1-F5 / F6-F10",0xffffff,0x203060);
    for(int row=0;row<text16->rows;++row) {
        if(editor)draw_text_row(row,"日本語 ASCII ﾊﾝｶｸ カナ",0x00ff80,0);
        else {set_cursor_position(0,row);put_string("日本語 ASCII ﾊﾝｶｸ カナ");}
    }
}
}
int main() {
    for(bool editor:{false,true}) {
        setup(editor);
        for(int trial=0;trial<70;++trial) {
            const auto before=visible();const int top=text16->top,bottom=top+text16->rows*16;
            set_cursor_position(6,3);set_cursor_visible(true);set_cursor_visible(false);
            text16->scroll(1);const auto after=visible();
            for(int y=0;y<320;++y)for(int x=0;x<320;++x) {
                const auto expected=y<top || y>=bottom ? before[y*320+x] :
                    y<bottom-16 ? before[(y+16)*320+x] : 0;
                assert(after[y*320+x]==expected);
            }
        }
        setup(editor);const auto before=visible();const int top=text16->top,bottom=top+text16->rows*16;
        assert(shift_text16_rows(-2));const auto after=visible();
        for(int y=0;y<320;++y)for(int x=0;x<320;++x) {
            const auto expected=y<top || y>=bottom ? before[y*320+x] : y<top+32 ? 0 : before[(y-32)*320+x];
            assert(after[y*320+x]==expected);
        }
        set_cursor_position(2,4);const auto clean=visible();set_cursor_visible(true);set_cursor_visible(false);assert(visible()==clean);
        // Graphics normalization must keep the shifted viewport and chrome.
        normalize_scroll_for_graphics();assert(visible()==clean);
        // A styled Editor row survives the full-redraw fallback too.
        setup(true);draw_text_row(2,"SELECTED 日本語",0x112233,0x8899aa);
        set_cursor_position(2,2);const auto selected=visible();
        set_cursor_visible(true);set_cursor_visible(false);assert(visible()==selected);
        const auto styled=visible();text16->move=nullptr;text16->scroll(1);const auto restored=visible();
        for(int y=text16->top;y<text16->top+(text16->rows-1)*16;++y)
            for(int x=0;x<320;++x)assert(restored[y*320+x]==styled[(y+16)*320+x]);
    }
    // Same content, transport and work count; timings are advisory host proxy.
    std::printf("{\"scope\":\"host LCD SPI stub\",\"trials\":[");
    for(int trial=0;trial<9;++trial) {
        double us[2];std::size_t bytes[2],calls[2],glyphs[2];std::vector<std::uint32_t> result[2];
        for(int turn=0;turn<2;++turn) {
            const int mode=(trial+turn)%2;setup(false);if(!mode)text16->move=nullptr;
            const auto start=std::chrono::steady_clock::now();
            const auto start_bytes=popup_display_test::spi_bytes,start_calls=popup_display_test::address_windows;
            const auto start_glyphs=glyph_requests;
            for(int step=0;step<20;++step) {text16->scroll(1);set_cursor_position(0,text16->rows-1);put_string("日本語 ABC ﾊﾝｶｸ");}
            us[mode]=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
            bytes[mode]=popup_display_test::spi_bytes-start_bytes;calls[mode]=popup_display_test::address_windows-start_calls;result[mode]=visible();
            glyphs[mode]=glyph_requests-start_glyphs;
        }
        assert(result[0]==result[1]);
        std::printf("%s{\"redraw_us\":%.3f,\"move_us\":%.3f,\"redraw_bytes\":%zu,\"move_bytes\":%zu,\"redraw_windows\":%zu,\"move_windows\":%zu,\"redraw_glyph_requests\":%zu,\"move_glyph_requests\":%zu}",
            trial?",":"",us[0],us[1],bytes[0],bytes[1],calls[0],calls[1],glyphs[0],glyphs[1]);
    }
    std::puts("],\"correctness\":\"PASS\",\"hardware\":\"NOT_RUN\"}");
}
