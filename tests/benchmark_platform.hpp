// Exercises the actual REPL -> compiler -> VM path with host hardware stubs.
#include <cassert>
#include <cstring>
#include <string>
#include <fstream>
#include <filesystem>
#include <cstdlib>
#include <vector>
#include <array>
#include <functional>
#ifdef CPB_PRODUCTION_NETWORK
#include "mock_network.hpp"
#endif
#define private public
#include "repl.hpp"
#undef private
#include "full_screen_editor.hpp"
#include "line_editor.hpp"
#include "storage.hpp"
#include "psram.hpp"

namespace {
struct UiRow { std::string text;std::uint32_t fg=0,bg=0; };
std::array<UiRow,40> ui_rows;
std::array<UiRow,20> ui_text16_rows;
std::vector<std::string> ui_popup_texts;
std::vector<std::array<int,4>> ui_popup_rects;
std::function<void()> ui_before_key;
#ifdef CPB_PRODUCTION_NETWORK
std::function<rmb::platform::RuntimeKeyResult()> wifi_key;
#endif
std::string output;
bool interrupt_run = false;
unsigned pixels = 0;
std::uint32_t graphics_hash=2166136261u, current_color=0;
void hash_graphic(std::uint32_t n){graphics_hash^=n;graphics_hash*=16777619u;}
int col = 0;
std::vector<rmb::platform::RuntimeKeyResult> runtime_keys;
std::size_t runtime_key_index = 0;
std::uint32_t host_clock_ms = 0;
int sleep_calls = 0;
int break_after_sleep_calls = -1;
int runtime_reset_count = 0;
bool storage_save_allowed = true;
std::string host_config;
std::string host_config_backup;
rmb::audio::KeyClickMode host_key_click = rmb::audio::KeyClickMode::Low;
rmb::platform::I2cResult host_i2c_result = rmb::platform::I2cResult::Ok;
std::uint8_t host_i2c_value = 0x42;
int graphics_text_x = -1;
int graphics_text_y = -1;
std::string graphics_text_output;
int graphics_define_calls = 0;
int graphics_palette_calls = 0;
std::vector<std::uint8_t> host_i2c_scan_addresses = {0x51};
bool host_audio_active = false;
bool host_audio_paused = false;
bool host_audio_wav_allowed = true;
int host_audio_volume = 70;
int host_wav_volume = 50;
int host_play_volume = 100;
int host_audio_service_countdown = -1;
int host_audio_voice_count = 0;
std::size_t host_audio_voice_length[3] = {};
char host_audio_voice_last[3] = {};
int host_audio_stop_count = 0;
char host_audio_error[48] = "OK";

std::vector<int> editor_keys;
std::size_t editor_key_index = 0;
int editor_repeat_count = 0;
bool editor_in_burst = false;
int editor_body_row_draws = 0;
int editor_body_row_draws_in_burst = 0;
int editor_status_row_draws = 0;
int editor_span_draws_in_burst = 0;
int editor_cursor_position_calls = 0;
int editor_cursor_positions_before_burst = 0;
int editor_cursor_visibility_calls = 0;
int editor_last_cursor_row = -1;
bool capture_editor_text=false;
std::vector<std::string> editor_text_rows;
std::vector<std::pair<int, std::string>> editor_screen_rows;
int editor_last_cursor_column = -1;
std::string editor_last_span;
int editor_last_span_columns = 0;

void reset_editor_draw_counters() {
    editor_body_row_draws = 0;
    editor_body_row_draws_in_burst = 0;
    editor_status_row_draws = 0;
    editor_span_draws_in_burst = 0;
    editor_cursor_position_calls = 0;
    editor_cursor_positions_before_burst = 0;
    editor_cursor_visibility_calls = 0;
    editor_last_cursor_row = -1;
}
}
namespace rmb::platform {
#ifdef CPB_PRODUCTION_DISPLAY_FIXTURE
void put_char(char c) { output += c; picocalc::display::put_char(c); }
void put_string(const char* s) { while (*s) put_char(*s++); }
int cursor_column() { return picocalc::display::cursor_column(); }
int cursor_row() { return picocalc::display::cursor_row(); }
void set_cursor_visible(bool visible) { picocalc::display::set_cursor_visible(visible); }
void set_cursor_position(int c, int row) { picocalc::display::set_cursor_position(c,row); }
int text_rows() { return picocalc::display::runtime_rows(); }
int text_columns() { return picocalc::display::runtime_columns(); }
void scroll_text_rows(int rows) { picocalc::display::scroll_text_rows(rows); }
#else
void put_char(char c) { output += c; col = c == '\n' || c == '\r' ? 0 : col + 1; }
void put_string(const char* s) { while (*s) put_char(*s++); }
int cursor_column() { return col; }
int cursor_row() { return 3; }
void set_cursor_visible(bool) { ++editor_cursor_visibility_calls; }
void set_cursor_position(int c, int row) {
    col = c;
    editor_last_cursor_row = row;
    editor_last_cursor_column = c;
    ++editor_cursor_position_calls;
}
int text_rows() { return 40; }
int text_columns() { return 53; }
void scroll_text_rows(int) {}
#endif
void collect_navigation_burst(
    int key,
    NavigationStepCallback callback,
    void* context
) {
    editor_cursor_positions_before_burst = editor_cursor_position_calls;
    editor_in_burst = true;
    for (int i = 0; i < editor_repeat_count; ++i) {
        host_clock_ms += 25;
        callback(key, context);
    }
    editor_in_burst = false;
}
std::vector<bool> host_key_repeats;
std::vector<bool> host_key_shifts;
bool host_key_repeat = false;
bool host_key_shift = false;
bool last_key_repeat() { return host_key_repeat; }
int get_char_timeout(std::uint32_t) { return get_char(); }
int poll_char() { return get_char(); }
int get_char() {
    if(ui_before_key)ui_before_key();
    if (editor_key_index == 0) reset_editor_draw_counters();
    if (editor_key_index < editor_keys.size()) {
        host_key_repeat = editor_key_index < host_key_repeats.size() && host_key_repeats[editor_key_index];
        host_key_shift = editor_key_index < host_key_shifts.size() && host_key_shifts[editor_key_index];
        return editor_keys[editor_key_index++];
    }
    host_key_repeat = host_key_shift = false;
    return 0xb1;
}
#ifdef CPB_PRODUCTION_DISPLAY_FIXTURE
void clear_to_eol() { picocalc::display::clear_to_eol(); }
#else
void clear_to_eol() {}
#endif
ConsoleMode get_console_mode() { return ConsoleMode::Both; }
#ifndef CPB_SERIAL_CONSOLE_FIXTURE
// Ordinary runtime fixtures capture LCD output without a serial terminal.
bool terminal_console_enabled() { return false; }
void serial_put_string_raw(const char*) {}
#endif
#ifdef CPB_PRODUCTION_DISPLAY_FIXTURE
void set_status_area_enabled(bool enabled) { picocalc::display::set_status_area_enabled(enabled); }
#else
void set_status_area_enabled(bool) {}
#endif
void set_rtc_source(RtcSource) {}
bool set_rtc_address(std::uint8_t) { return true; }
std::uint8_t rtc_address() { return 0x51; }
const char* rtc_source_name() { return "AUTO"; }
bool set_lcd_backlight(std::uint8_t) { return true; }
bool set_cpu_clock_mhz(std::uint32_t) { return true; }
void set_console_mode(ConsoleMode) {}
#ifdef CPB_PRODUCTION_DISPLAY_FIXTURE
void set_text_color(std::uint32_t fg,std::uint32_t bg) { picocalc::display::set_text_color(fg,bg); }
void clear_lcd() { picocalc::display::clear(); }
void clear_lcd_color(std::uint32_t bg) { picocalc::display::clear(bg); }
bool status_area_enabled() { return picocalc::display::status_area_enabled(); }
void set_function_key_bar_enabled(bool enabled) { picocalc::display::set_function_key_bar_enabled(enabled); }
bool function_key_bar_enabled() { return picocalc::display::function_key_bar_enabled(); }
#else
void set_text_color(std::uint32_t,std::uint32_t) {}
void clear_lcd() { ui_rows={};ui_text16_rows={}; }
void clear_lcd_color(std::uint32_t) { ui_rows={};ui_text16_rows={}; }
bool status_area_enabled() { return true; }
void set_function_key_bar_enabled(bool) {}
bool function_key_bar_enabled() { return true; }
#endif
bool shift_held() { return host_key_shift; }
bool caps_lock_enabled() { return false; }
bool get_battery_status(int&, bool&) { return false; }
bool host_keyboard_query = false;
InternalKeyboardDiagnostics get_internal_keyboard_diagnostics(bool query) {
    host_keyboard_query = query;
    return {"OK", "NONE", 0, 0, 0, 0};
}
bool host_datetime_available = false;
DateTime host_datetime;
bool get_datetime(DateTime& value) {
    if (!host_datetime_available) return false;
    value = host_datetime; return true;
}
std::uint32_t system_clock_hz() { return 150000000; }
std::uint32_t monotonic_millis() { return host_clock_ms; }
std::uint64_t monotonic_micros() {
    return static_cast<std::uint64_t>(host_clock_ms) * 1000u;
}
void sleep_millis(std::uint32_t ms) {
    host_clock_ms += ms; ++sleep_calls;
#ifdef CPB_PRODUCTION_NETWORK
    mock_network::now = host_clock_ms;
    mock_network::service_radio();
#endif
}
#ifdef CPB_PRODUCTION_DISPLAY_FIXTURE
void draw_text_row(int row,const char* text,std::uint32_t fg,std::uint32_t bg) {
    picocalc::display::draw_text_row(row,text,fg,bg);
}
void draw_legacy_text_row(int row,const char* text,std::uint32_t fg,std::uint32_t bg) {
    picocalc::display::draw_legacy_text_row(row,text,fg,bg);
}
void fill_legacy_rect(int x,int y,int width,int height,std::uint32_t color) {
    picocalc::display::fill_legacy_rect(x,y,width,height,color);
}
void draw_legacy_text_rect(int x,int y,int width,int height,const char* text,
                           std::uint32_t fg,std::uint32_t bg) {
    picocalc::display::draw_legacy_text_rect(x,y,width,height,text,fg,bg);
}
void draw_text_span(int row,int column,const char* text,int columns,
                    std::uint32_t fg,std::uint32_t bg) {
    picocalc::display::draw_text_span(row,column,text,columns,fg,bg);
}
#else
void draw_text_row(
    int row,
    const char* text,
    std::uint32_t fg,
    std::uint32_t bg
) {
    if(runtime_screen::editor_active && runtime_screen::current==TextScreenMode::Text16) {
        assert(row>=0&&row<editor_layout::text16_rows);
        ui_text16_rows[row]={text?text:"",fg,bg};
    } else {
        assert(row>=0&&row<40);ui_rows[row]={text?text:"",fg,bg};
    }
    if(capture_editor_text) {
        editor_text_rows.emplace_back(text?text:"");
        editor_screen_rows.emplace_back(row, text?text:"");
    }
    if (row >= 3 && row <= 35) {
        ++editor_body_row_draws;
        if (editor_in_burst) ++editor_body_row_draws_in_burst;
    }
    if (row == 1 || row == 36) ++editor_status_row_draws;
}
void draw_legacy_text_row(int row,const char* text,std::uint32_t fg,std::uint32_t bg) {
    assert(row>=0&&row<40);ui_rows[row]={text?text:"",fg,bg};
    if(capture_editor_text) {
        editor_text_rows.emplace_back(text?text:"");
        editor_screen_rows.emplace_back(row,text?text:"");
    }
    if(row==1||row==36)++editor_status_row_draws;
}
void fill_legacy_rect(int x,int y,int width,int height,std::uint32_t) {
    assert(x>=0&&y>=0&&width>0&&height>0&&x+width<=320&&y+height<=320);
    ui_popup_rects.push_back({x,y,width,height});
    for(int row=(y+7)/8;row<40 && row*8+8<=y+height;++row) ui_rows[row]={};
}
void draw_legacy_text_rect(int x,int y,int width,int height,const char* text,
                           std::uint32_t fg,std::uint32_t bg) {
    assert(x>=0&&y>=0&&width>0&&height>0&&x+width<=320&&y+height<=320);
    ui_popup_rects.push_back({x,y,width,height});
    ui_popup_texts.emplace_back(text?text:"");
    if(y/8<40) ui_rows[y/8]={std::string(text?text:"").substr(0,width/6),fg,bg};
}
void draw_text_span(
    int,
    int,
    const char* text,
    int columns,
    std::uint32_t,
    std::uint32_t
) {
    if (capture_editor_text) {
        editor_last_span = text ? text : "";
        editor_last_span_columns = columns;
    }
    if (editor_in_burst) ++editor_span_draws_in_burst;
}
#endif
void set_graphics_color(std::uint32_t n) { current_color=n; }
std::uint32_t graphics_color() { return current_color; }
void graphics_clear(std::uint32_t n) {
    current_color=n; hash_graphic(n);
#ifdef CPB_PRODUCTION_DISPLAY_FIXTURE
    picocalc::display::graphics_clear(n);
#endif
}
void graphics_pixel(int x,int y) { ++pixels; hash_graphic(x);hash_graphic(y);hash_graphic(current_color); }
void graphics_line(int,int,int,int) {}
void graphics_line_to(int,int) {}
void graphics_circle(int,int,int) {}
void graphics_box(int,int,int,int,bool) {}
bool graphics_paint(int,int) { return true; }
void graphics_flush() {}
bool graphics_point_nonblack(int,int) { return false; }
void graphics_text_locate(int x, int y) { graphics_text_x=x; graphics_text_y=y; }
void graphics_text_print(const char* text) { graphics_text_output += text ? text : ""; }
bool graphics_define(char, const char*) { ++graphics_define_calls; return true; }
void graphics_define_clear() { ++graphics_define_calls; }
bool graphics_palette_rgb(int, int, int, int) { ++graphics_palette_calls; return true; }
bool graphics_palette_rgb24(int, std::uint32_t) { ++graphics_palette_calls; return true; }
void graphics_palette_reset() { ++graphics_palette_calls; }
RuntimeKeyResult poll_runtime_key() {
#ifdef CPB_PRODUCTION_NETWORK
    if(wifi_key)return wifi_key();
#endif
    if (runtime_key_index < runtime_keys.size()) {
        return runtime_keys[runtime_key_index++];
    }
    return {};
}
RuntimeKeyResult wait_runtime_key() {
    for (;;) {
        RuntimeKeyResult result = poll_runtime_key();
        if (result.type != RuntimeKeyType::None) return result;
        sleep_millis(10);
    }
}
void reset_runtime_input() { ++runtime_reset_count; }
I2cResult external_i2c_read(std::uint8_t address, std::uint8_t reg, std::uint8_t& value) { (void)address; (void)reg; value=host_i2c_value; return host_i2c_result; }
I2cResult external_i2c_write(std::uint8_t address, std::uint8_t reg, std::uint8_t value) { (void)address; (void)reg; (void)value; return host_i2c_result; }
int external_i2c_scan(std::uint8_t* addresses, int capacity) { const int count=static_cast<int>(host_i2c_scan_addresses.size()); for(int i=0;i<count&&i<capacity;++i) addresses[i]=host_i2c_scan_addresses[static_cast<std::size_t>(i)]; return count; }
const char* i2c_result_text(I2cResult result) { return result==I2cResult::Nack?"I2C NACK":result==I2cResult::Timeout?"I2C TIMEOUT":"I2C ERROR"; }
void audio_init() {}
void audio_reconfigure_clock() {}
void audio_service() {
    if (host_audio_service_countdown > 0 &&
        --host_audio_service_countdown == 0) {
        host_audio_active = false;
    }
}
char host_audio_file[80] = {};
void audio_stop() { ++host_audio_stop_count; host_audio_active=false; host_audio_paused=false; host_audio_file[0]=0; }
void audio_pause() { if(host_audio_active) host_audio_paused=true; }
void audio_resume() { if(host_audio_active) host_audio_paused=false; }
bool audio_playing() { return host_audio_active; }
#ifndef CPB_LEGACY_AUDIO_DIAGNOSTICS
AudioDiagnostics audio_diagnostics() {
    AudioDiagnostics info; info.state = host_audio_active ? (host_audio_paused ? "Paused" : "Playing") : "Stopped";
    info.file_active = host_audio_active && *host_audio_file;
    info.source = info.file_active ? "WAV/MP3" : host_audio_active ? "PLAY/BEEP" : "None";
    if(info.file_active) std::snprintf(info.file,sizeof(info.file),"%s",host_audio_file);
    return info;
}
#endif
bool audio_beep(int frequency,int duration) {
    if(frequency<20||frequency>20000) {
        std::snprintf(host_audio_error,sizeof(host_audio_error),"BAD BEEP FREQUENCY");
        return false;
    }
    if(duration<1||duration>60000) {
        std::snprintf(host_audio_error,sizeof(host_audio_error),"BAD BEEP DURATION");
        return false;
    }
    host_audio_active=true; host_audio_paused=false; return true;
}
bool audio_play_mml(const char* const* voices,int count) {
    if(count<1||count>3||!voices) {
        std::snprintf(host_audio_error,sizeof(host_audio_error),"BAD MML");
        return false;
    }
    for(int i=0;i<count;++i) if(!voices[i]||!*voices[i]) {
        std::snprintf(host_audio_error,sizeof(host_audio_error),"BAD MML");
        return false;
    }
    host_audio_voice_count=count;
    for(int i=0;i<3;++i) {
        host_audio_voice_length[i]=0;
        host_audio_voice_last[i]=0;
    }
    for(int i=0;i<count;++i) {
        host_audio_voice_length[i]=std::strlen(voices[i]);
        if(host_audio_voice_length[i])
            host_audio_voice_last[i]=voices[i][host_audio_voice_length[i]-1];
    }
    host_audio_active=true;
    host_audio_paused=false; return true;
}
bool audio_wavplay(const char* filename) {
    if(!host_audio_wav_allowed) {
        std::snprintf(host_audio_error,sizeof(host_audio_error),"SD CARD NOT AVAILABLE");
        return false;
    }
    if(!filename||!*filename) {
        std::snprintf(host_audio_error,sizeof(host_audio_error),"BAD WAV FILENAME");
        return false;
    }
    std::snprintf(host_audio_file,sizeof(host_audio_file),"%s",filename);
    host_audio_active=true; host_audio_paused=false; return true;
}
void audio_set_volume(int percent) { host_audio_volume=percent; }
void audio_set_play_volume(int percent) { host_play_volume=percent; }
void audio_set_wav_volume(int percent) { host_wav_volume=percent; }
void audio_set_key_click(rmb::audio::KeyClickMode mode) { host_key_click=mode; }
void audio_key_click() {}
int audio_volume() { return host_audio_volume; }
int audio_play_volume() { return host_play_volume; }
int audio_wav_volume() { return host_wav_volume; }
const char* audio_last_error() { return host_audio_error; }
std::uint32_t audio_underruns() { return 0; }
bool break_requested() {
#ifdef RMB_OPTIMIZER_TEST
    extern int stage3_break_polls;
    if(stage3_break_polls>0&&--stage3_break_polls==0)return true;
#endif
    return interrupt_run ||
        (break_after_sleep_calls >= 0 &&
         sleep_calls >= break_after_sleep_calls);
}
}
namespace rmb::storage {
const char* host_storage_error = "OK";
#ifdef CPB_DATA_FILES_TEST
Owner data_owner = Owner::Firmware;
bool data_available = true, data_locked = false;
Owner owner() { return data_owner; }
bool available() { return data_available; }
bool init() { return data_available; }
bool try_lock() { if(data_locked)return false; data_locked=true; return true; }
void unlock() { assert(data_locked);data_locked=false; }
#else
Owner owner() { return Owner::Firmware; }
bool available() { return true; }
bool init() { return true; }
bool try_lock() { return true; }
void unlock() {}
#endif
bool card_present() { return true; }
const char* last_error() { return host_storage_error; }
bool save_program(const char* name, ProgramStore& program) {
    return storage_save_allowed && program.save(name);
}
bool program_exists(const char*) { return false; }
bool load_program(const char* name, ProgramStore& program) {
    return program.load(name);
}
#ifdef CPB_IMAGE_IO_TEST
std::function<bool(const char*,int,int,int,int)> image_save;
std::function<bool(const char*,int,int)> image_load;
bool save_screenshot(const char* name,int x1,int y1,int x2,int y2) { return image_save(name,x1,y1,x2,y2); }
bool load_image(const char* name,int x,int y) { return image_load(name,x,y); }
#else
bool save_screenshot(const char*,int,int,int,int) { return true; }
bool load_image(const char*,int,int) { return true; }
#endif
bool read_root_text(const char* name,char* output,std::size_t capacity) {
    const std::string& value=std::strcmp(name,"RMBASIC.CFG")==0 ? host_config : host_config_backup;
    if(value.empty() || value.size()+1>capacity) return false;
    std::memcpy(output,value.c_str(),value.size()+1); return true;
}
bool write_root_text(const char* name,const char* text) {
    (std::strcmp(name,"RMBASIC.CFG")==0 ? host_config : host_config_backup)=text;
    return true;
}
}
#ifndef CPB_PRODUCTION_NETWORK
namespace rmb::network {
bool init() { return true; }
void shutdown() {}
bool initialized() { return false; }
bool connect(const char*, const char*) { return true; }
bool connected() { return false; }
}
#endif
#ifndef CPB_REAL_LINE_EDITOR
namespace rmb { std::size_t LineEditor::read_input(char* b, std::size_t n) { return read(b,n); }
std::size_t LineEditor::read_input(char* b, std::size_t n, InputContext) { return read_input(b,n); }
std::size_t LineEditor::read(char* b,std::size_t n,CommandHistory* h,const char* s,InputPolicy) {return read(b,n,h,s);}
std::size_t LineEditor::read_dialog(char* b,std::size_t n,const char* initial,
    input_hotkeys::EventOwner&) { return read(b,n,nullptr,initial); }
std::size_t LineEditor::read_dialog(char* b,std::size_t n,const char* initial,
    input_hotkeys::EventOwner& owner,const DialogPresentation&) { return read_dialog(b,n,initial,owner); }
std::size_t LineEditor::read(char* b, std::size_t, CommandHistory*, const char*) { b[0]=0; return 0; }
#ifdef RMB_LINE_EDITOR_WORKFLOW_API
std::size_t LineEditor::read(char* b, std::size_t n, CommandHistory* h, const char* s, bool) {return read(b,n,h,s);}
#endif
}
#endif
