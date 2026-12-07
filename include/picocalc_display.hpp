#pragma once

#include <cstdint>
#include "runtime_screen.hpp"
#include "text16_console.hpp"

namespace rmb::picocalc::display {

constexpr int width = 320;
constexpr int height = 320;
constexpr int text_columns = 53;
constexpr int text_rows = 40;

void init();
bool set_screen_mode(TextScreenMode mode);
TextScreenMode screen_mode();
int runtime_columns();
int runtime_rows();
void set_text16_glyph_provider(Text16GlyphProvider provider);
void enter_standby();
void leave_standby();
void clear(uint32_t rgb = 0x000000);
void put_char(char c);
void put_string(const char* text);
void clear_to_eol();
void set_text_color(uint32_t foreground, uint32_t background);
void set_cursor_visible(bool visible);
void set_status_area_enabled(bool enabled);
bool status_area_enabled();
void set_function_key_bar_enabled(bool enabled);
bool function_key_bar_enabled();
bool begin_input_footer();
void draw_input_footer(const char* labels);
void end_input_footer();
void clear_normal_function_keys_for_execution();
void draw_text_row(
    int row,
    const char* text,
    uint32_t foreground,
    uint32_t background
);
void draw_legacy_text_row(
    int row,
    const char* text,
    uint32_t foreground,
    uint32_t background
);
void fill_legacy_rect(int x, int y, int width, int height, std::uint32_t rgb);
void draw_legacy_text_rect(
    int x, int y, int width, int height, const char* text,
    std::uint32_t foreground, std::uint32_t background
);
void draw_utf8_text_rect(int x,int y,int width,int height,const char* text,
                         std::uint32_t foreground,std::uint32_t background);
void restore_text_overlay(int x,int y,int width,int height);
bool capture_text_overlay(int x,int y,int width,int height);
void release_text_overlay();
void hide_input_prefix(int row,int columns);
void restore_input_prefix();
void draw_text_span(
    int row,
    int first_column,
    const char* text,
    int columns,
    uint32_t foreground,
    uint32_t background
);

int cursor_column();
int cursor_row();
void set_cursor_position(int column, int row);
void scroll_text_rows(int rows);
bool shift_text16_rows(int rows);

void set_graphics_color(uint32_t rgb);
uint32_t graphics_color();
void graphics_clear(uint32_t rgb = 0x000000);
void graphics_pixel(int x, int y);
void graphics_line(int x1, int y1, int x2, int y2);
void graphics_line_to(int x, int y);
void graphics_circle(int cx, int cy, int radius);
void graphics_box(int x1, int y1, int x2, int y2, bool filled);
bool graphics_paint(int x, int y);
void graphics_flush();
bool graphics_point_nonblack(int x, int y);
void graphics_draw_builtin8(int x, int y, char character, std::uint32_t color);
void graphics_draw_glyph8(
    int x,
    int y,
    const std::uint8_t pixels[64],
    const std::uint32_t palette[256],
    bool indexed,
    std::uint32_t mono_color
);

// Read one row of the currently visible LCD viewport as B,G,R bytes.
// x1/x2 are inclusive physical screen coordinates.
bool read_visible_row_bgr(int y, int x1, int x2, std::uint8_t* out);

} // namespace rmb::picocalc::display

