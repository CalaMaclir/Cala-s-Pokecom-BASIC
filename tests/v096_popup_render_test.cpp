#include "picocalc_display.hpp"
#include "popup_menu.hpp"

#include <cassert>
#include <climits>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace rmb::platform {
void audio_service() {}
void fill_legacy_rect(int x,int y,int width,int height,std::uint32_t rgb) {
    picocalc::display::fill_legacy_rect(x,y,width,height,rgb);
}
void draw_legacy_text_rect(int x,int y,int width,int height,const char* text,
                           std::uint32_t fg,std::uint32_t bg) {
    picocalc::display::draw_legacy_text_rect(x,y,width,height,text,fg,bg);
}
}
#include "../src/platform/picocalc/display.cpp"

namespace {
using namespace rmb;
using namespace rmb::picocalc::display;
std::vector<std::uint32_t> visible_pixels() {
    std::vector<std::uint32_t> pixels(320*320);
    for(int y=0;y<320;++y)
        for(int x=0;x<320;++x)
            pixels[y*320+x]=popup_display_test::gram[text_physical_y(y)*320+x];
    return pixels;
}
void unchanged_outside(const std::vector<std::uint32_t>& before,popup_menu::Rect rect) {
    const auto after=visible_pixels();
    int changed=0;
    for(int y=0;y<320;++y) for(int x=0;x<320;++x) {
        const bool inside=x>=rect.x && x<rect.x+rect.width && y>=rect.y && y<rect.y+rect.height;
        if(!inside) assert(before[y*320+x]==after[y*320+x]);
        else if(before[y*320+x]!=after[y*320+x]) ++changed;
    }
    assert(changed>0);
}
struct Transfer {
    std::size_t bytes=popup_display_test::spi_bytes,calls=popup_display_test::spi_calls,windows=popup_display_test::address_windows;
    int pixels=popup_display_test::pixel_writes;
    Transfer delta() const {
        return {popup_display_test::spi_bytes-bytes,popup_display_test::spi_calls-calls,
                popup_display_test::address_windows-windows,popup_display_test::pixel_writes-pixels};
    }
    void report(const char* name) const {
        // Wire time alone is a lower bound; window/call limits also constrain
        // GPIO/address overhead which dominates many tiny LCD transfers.
        std::fprintf(stderr,"LCD %s: %zu bytes, %zu calls, %zu windows, %d pixels, %.3f ms at 25MHz\n",
            name,bytes,calls,windows,pixels,double(bytes)*8/25000);
    }
};
}

int main() {
    using namespace rmb;
    using namespace rmb::picocalc::display;
    using namespace rmb::popup_menu;
    runtime_screen::editor_active=true;
    assert(set_screen_mode(TextScreenMode::Text16));
    set_status_area_enabled(false); set_function_key_bar_enabled(false);
    clear();
    assert(runtime_rows()==16 && text16->top==24);
    static int glyph_calls=0;
    set_text16_glyph_provider([](std::uint32_t cp,std::uint16_t rows[16],int cells) {
        if(cp<128) return false;
        assert(cells==1 || cells==2); ++glyph_calls;
        for(int y=0;y<16;++y) rows[y]=y==15?0xffff:0x8001;
        return true;
    });
    for(int row=0;row<3;++row) draw_legacy_text_row(row,"EDITOR CHROME",0xffffff,0x203060);
    for(int row=36;row<40;++row) draw_legacy_text_row(row,"FKEY CHROME 53 COLUMNS",0xffffff,0x203060);
    const char* source="A日本語 B SOURCE BACKGROUND";
    for(int row=0;row<16;++row) draw_text_row(row,source,0x00ff80,0);
    set_cursor_position(2,3); // Inside a fullwidth continuation, normalized by renderer.
    const int cursor_col=cursor_column(),cursor_line=cursor_row();
    const auto fg_before=fg,bg_before=bg;
    const auto snapshot=visible_pixels();
    std::vector<std::uint32_t> shadow_before(Text16Console::max_rows*Text16Console::columns);
    std::memcpy(shadow_before.data(),text16->shadow,shadow_before.size()*sizeof(std::uint32_t));
    const std::string legacy_before(&text_shadow[0][0],text_rows*text_columns);
    const int calls_before=glyph_calls;
    Item items[]={{1,"Display","TEXT16"},{2,"Input Mode","Hiragana"},{3,"Save"},
                  {4,"Save As"},{5,"Goto Row"},{6,"Return to Editor"}};
    Menu menu;
    const Rect rect{32,56,256,176};
    assert(menu.open(rect,"EDITOR MENU",items,6));
    const Transfer ascii_open;
    menu.render();
    ascii_open.delta().report("ASCII open");
    unchanged_outside(snapshot,rect);
    assert(screen_mode()==TextScreenMode::Text16 && runtime_rows()==16 && text16->top==24);
    assert(cursor_column()==cursor_col && cursor_row()==cursor_line);
    assert(fg==fg_before && bg==bg_before && glyph_calls==calls_before);
    assert(std::memcmp(shadow_before.data(),text16->shadow,shadow_before.size()*sizeof(std::uint32_t))==0);
    assert(std::memcmp(legacy_before.data(),text_shadow,legacy_before.size())==0);
    assert(text16->row_style[0] && text16->row_style[1]);
    assert(!text16->row_style[2] && !text16->row_style[12]);
    assert(text16->row_style[13] && text16->row_style[15]);
    assert(text_row_style_valid[0] && text_row_style_valid[38] && text_row_style_valid[39]);
    const auto menu_pixels=visible_pixels();
    const Transfer ascii_move;
    assert(menu.process({0xb6,false,false}).changed);menu.render();
    const auto ascii_cost=ascii_move.delta();ascii_cost.report("ASCII cursor");
    assert(ascii_cost.bytes<13000 && ascii_cost.calls<500 && ascii_cost.windows<=80);
    // Exactly the two selected rows may change; frame/title/footer/source are
    // held, and a repeated no-change render emits no LCD transaction.
    unchanged_outside(menu_pixels,{40,80,240,16});
    const Transfer ascii_idle;menu.render();assert(ascii_idle.delta().bytes==0);
    assert(menu.process({0xb1,false,false}).kind==ResultKind::Close);
    // The owner's ordinary production cached source repaint restores every
    // pixel, including Japanese glyph tails and fullwidth continuation cells.
    for(int row=0;row<16;++row) draw_text_row(row,source,0x00ff80,0);
    assert(glyph_calls>calls_before);
    assert(visible_pixels()==snapshot);
    set_cursor_visible(true); set_cursor_visible(false);
    assert(visible_pixels()==snapshot);

    // UTF-8 candidate rows are 16px tall and use the same popup rectangle,
    // scroll/selection and owner restoration, with no console mode changes.
    platform::text_overlay={draw_utf8_text_rect,restore_text_overlay};
    Item candidates[]={{1,"日本語"},{2,"ﾆﾎﾝｺﾞ"},{3,"日本語日本語日本語日本語日本語日本語日本語"}};
    assert(menu.open(rect,"CANDIDATES 1-3 / 3",candidates,3,false,2,Layout::Utf8Text16));
    menu.render();unchanged_outside(snapshot,rect);
    assert(menu.selected_id()==2 && glyph_calls>calls_before);
    assert(screen_mode()==TextScreenMode::Text16 && cursor_column()==cursor_col && cursor_row()==cursor_line);
    assert(std::memcmp(shadow_before.data(),text16->shadow,shadow_before.size()*sizeof(std::uint32_t))==0);
    assert(std::memcmp(legacy_before.data(),text_shadow,legacy_before.size())==0);
    assert(text_row_style_valid[0] && text_row_style_valid[38] && text_row_style_valid[39]);
    const auto candidate_pixels=visible_pixels();
    const Transfer candidate_move;
    assert(menu.process({0xb5,false,false}).changed);menu.render();
    const auto candidate_cost=candidate_move.delta();candidate_cost.report("candidate cursor");
    assert(candidate_cost.bytes<25000 && candidate_cost.windows<32 && candidate_cost.calls<250);
    unchanged_outside(candidate_pixels,{40,80,240,32});
    const Transfer candidate_idle;menu.render();assert(candidate_idle.delta().bytes==0);
    // Fixed notifications remain within the popup, never cover its footer,
    // survive a parent reopen, and change independently of selected items.
    menu.set_message("VALIDATING DICTIONARY");menu.render();
    const auto notification_pixels=visible_pixels();
    const Transfer notice_change;
    menu.set_message("BAD DICTIONARY",0xff8080);menu.render();
    assert(notice_change.delta().bytes<12000);
    unchanged_outside(notification_pixels,{40,204,240,8});
    menu.set_message(nullptr);
    menu.close();restore_text_overlay(rect.x,rect.y,rect.width,rect.height);
    assert(visible_pixels()==snapshot && fg==fg_before && bg==bg_before);
    // A final wide candidate is clipped at its cell boundary, leaving all
    // neighboring source pixels and both text shadows unchanged.
    const Rect utf8_clip{31,57,19,13};
    draw_utf8_text_rect(utf8_clip.x,utf8_clip.y,utf8_clip.width,utf8_clip.height,"日本語",0xffffff,0x456789);
    unchanged_outside(snapshot,utf8_clip);
    restore_text_overlay(utf8_clip.x,utf8_clip.y,utf8_clip.width,utf8_clip.height);
    assert(visible_pixels()==snapshot);
    // A negative origin skips only the partial initial UTF-8 cell. Clearing
    // that prefix must never erase the following complete glyphs.
    draw_utf8_text_rect(-1,57,32,13,"AB日C",0xffffff,0x456789);
    const auto negative=visible_pixels();
    unchanged_outside(snapshot,{0,57,31,13});
    for(int y=57;y<70;++y) for(int x=0;x<7;++x) assert(negative[y*320+x]==0x456789);
    restore_text_overlay(0,57,31,13);assert(visible_pixels()==snapshot);
    draw_utf8_text_rect(7,57,24,13,"B日",0xffffff,0x456789);
    const auto complete=visible_pixels();
    for(int y=57;y<70;++y) for(int x=7;x<31;++x) assert(negative[y*320+x]==complete[y*320+x]);
    restore_text_overlay(7,57,24,13);assert(visible_pixels()==snapshot);
    draw_utf8_text_rect(31,57,40,13,"日",0xffffff,0x456789);
    const auto trailing=visible_pixels();
    for(int y=57;y<70;++y) for(int x=47;x<71;++x) assert(trailing[y*320+x]==0x456789);
    restore_text_overlay(31,57,40,13);assert(visible_pixels()==snapshot);

    // A 13-pixel text rectangle clips its final partial 6x8 cell. The actual
    // SPI raster captures prove that long labels never alter surrounding code.
    const Rect clipped{31,57,13,5};
    draw_legacy_text_rect(clipped.x,clipped.y,clipped.width,clipped.height,
                         "ABCDEFGHIJKLMNOPQRSTUVWXYZ",0xffffff,0x456789);
    unchanged_outside(snapshot,clipped);
    for(int row=0;row<16;++row) draw_text_row(row,source,0x00ff80,0);
    assert(visible_pixels()==snapshot);
    const int writes=popup_display_test::pixel_writes;
    fill_legacy_rect(INT_MIN,INT_MIN,1,1,0xffffff);
    draw_legacy_text_rect(319,319,0,INT_MAX,"INVALID",0,0);
    assert(popup_display_test::pixel_writes==writes);

    // Legacy popup rendering preserves its shadow and respects the ILI9488
    // hardware scroll ring, including a rectangle crossing the 480-row wrap.
    assert(set_screen_mode(TextScreenMode::Legacy));
    runtime_screen::editor_active=false;
    set_status_area_enabled(true); set_function_key_bar_enabled(true); clear();
    text_scroll_y=448; set_hw_scroll_start(text_scroll_y);
    for(int row=0;row<40;++row) draw_legacy_text_row(row,"LEGACY SOURCE BACKGROUND",0x00ff80,0);
    const auto legacy_snapshot=visible_pixels();
    const std::string legacy_shadow(&text_shadow[0][0],text_rows*text_columns);
    const Rect wrapped{10,24,13,41};
    draw_legacy_text_rect(wrapped.x,wrapped.y,wrapped.width,wrapped.height,
                         "ABCDE",0xffffff,0x203040);
    unchanged_outside(legacy_snapshot,wrapped);
    assert(text_scroll_y==448);
    assert(std::memcmp(legacy_shadow.data(),text_shadow,legacy_shadow.size())==0);
    for(int row=0;row<40;++row) draw_legacy_text_row(row,"LEGACY SOURCE BACKGROUND",0x00ff80,0);
    assert(visible_pixels()==legacy_snapshot);
    const Rect glyph_wrap{32,25,32,16};
    const Transfer wrapping_glyphs;
    draw_utf8_text_rect(glyph_wrap.x,glyph_wrap.y,glyph_wrap.width,glyph_wrap.height,"日本",0xffffff,0x203040);
    assert(wrapping_glyphs.delta().windows==4); // Two glyphs, two physical runs each.
    unchanged_outside(legacy_snapshot,glyph_wrap);
    restore_text_overlay(glyph_wrap.x,glyph_wrap.y,glyph_wrap.width,glyph_wrap.height);
    assert(visible_pixels()==legacy_snapshot && text_scroll_y==448);
    const Rect utf8_legacy{32,56,256,176};
    assert(menu.open(utf8_legacy,"CANDIDATES",candidates,3,false,1,Layout::Utf8Text16));
    menu.render();unchanged_outside(legacy_snapshot,utf8_legacy);
    assert(screen_mode()==TextScreenMode::Legacy && text_scroll_y==448);
    assert(std::memcmp(legacy_shadow.data(),text_shadow,legacy_shadow.size())==0);
    menu.close();restore_text_overlay(utf8_legacy.x,utf8_legacy.y,utf8_legacy.width,utf8_legacy.height);
    assert(visible_pixels()==legacy_snapshot);
    std::puts("v0.96 ASCII/UTF-8 popup production renderer bounds/cache/restoration PASS");
}
