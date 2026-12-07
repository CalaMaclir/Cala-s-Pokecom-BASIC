#include "file_list_layout.hpp"
#include "files_playback_input.hpp"
#include "files_popup.hpp"
#include "bluetooth_files.hpp"
#include "bluetooth_files_ui.hpp"
#include "image_io.hpp"
#include "firmware_update.hpp"
#include "web_firmware_update.hpp"
#include "popup_menu.hpp"
#include "menu_window.hpp"
#include "dictionary_selection_ui.hpp"
#include "system_information.hpp"
#include <memory>
#include <array>
#include "path_compaction.hpp"
#include "repl.hpp"
#include "input_hotkeys.hpp"
#include "firmware_version.hpp"
#include "psram.hpp"
#include "session_notice.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <initializer_list>

#include "audio_file_policy.hpp"
#include "basic_compiler.hpp"
#include "bluetooth_manager.hpp"
#include "bluetooth_hid_keyboard.hpp"
#include "bluetooth_hid_ble_keyboard.hpp"
#include "bluetooth_device_registry.hpp"
#include "console_layout.hpp"
#include "line_editor.hpp"
#include "menu_scroll.hpp"
#include "network.hpp"
#include "file_management.hpp"
#include "file_path.hpp"
#include "full_screen_editor.hpp"
#include "platform.hpp"
#include "program_file_guard.hpp"
#include "storage.hpp"
#include "storage_recovery.hpp"
#include "vm.hpp"
#include "serial_transfer.hpp"
#include "transfer_file.hpp"
#include "usb_device.hpp"
#include "usb_msc.hpp"
#include "usb_storage_menu.hpp"
#include "wireless.hpp"
#include "system_controls.hpp"
#include "xmodem.hpp"
#include "ymodem.hpp"

#ifndef RMB_BUILD_NUMBER
#define RMB_BUILD_NUMBER "local"
#endif

namespace rmb {

namespace {

// Only the foreground REPL starts BASIC. Service/status/screenshot callbacks
// do not compile or run BASIC. Guard that invariant against future reentrancy,
// and reset the shared workspace on every exit (including errors and BREAK).
void handle_runtime_result(const VmResult& result) {
    if (result.interrupted) platform::audio_stop();
}

class SerialTransferLease {
public:
    SerialTransferLease() = default;
    ~SerialTransferLease() { close(); }
    void close() {
        if (!active_) return;
        platform::end_serial_transfer();
        active_ = false;
    }
    SerialTransferLease(const SerialTransferLease&) = delete;
    SerialTransferLease& operator=(const SerialTransferLease&) = delete;
private:
    bool active_ = true;
};

class CompileWorkspaceLease {
public:
    CompileWorkspaceLease(CompiledProgram*& active, bool& busy)
        : active_(active), busy_(busy) {
        if (busy_) return;
        busy_ = true;

        void* memory = std::malloc(sizeof(CompiledProgram));
        if (!memory) {
            allocation_failed_ = true;
            busy_ = false;
            return;
        }

        compiled_ = new (memory) CompiledProgram();
        active_ = compiled_;
        acquired_ = true;
    }

    ~CompileWorkspaceLease() {
        if (!acquired_) return;
        compiled_->~CompiledProgram();
        std::free(compiled_);
        compiled_ = nullptr;
        active_ = nullptr;
        busy_ = false;
    }

    explicit operator bool() const { return acquired_; }
    bool allocation_failed() const { return allocation_failed_; }
    CompiledProgram& program() { return *compiled_; }

    CompileWorkspaceLease(const CompileWorkspaceLease&) = delete;
    CompileWorkspaceLease& operator=(const CompileWorkspaceLease&) = delete;

private:
    CompiledProgram*& active_;
    bool& busy_;
    CompiledProgram* compiled_ = nullptr;
    bool acquired_ = false;
    bool allocation_failed_ = false;
};

constexpr std::size_t kInputBufferSize = 224;
constexpr std::size_t kMenuFileCount = 128;
constexpr std::size_t kMenuFilenameSize = 80;

// File pickers are foreground-only and never nested. Keep one shared BSS union
// so the PROGRAMS name list and DIRECTORY metadata never occupy SRAM together.
union MenuFileScratch {
    char names[kMenuFileCount][kMenuFilenameSize];
    storage::DirectoryEntry entries[kMenuFileCount];
};
MenuFileScratch menu_file_scratch = {};

constexpr int kKeyEnter = 0x0a;
constexpr int kKeyCarriageReturn = 0x0d;
constexpr int kKeyEscape = 0xb1;
constexpr int kKeyLeft = 0xb4;
constexpr int kKeyUp = 0xb5;
constexpr int kKeyDown = 0xb6;
constexpr int kKeyRight = 0xb7;
constexpr int kKeyHome = 0xd2;
constexpr int kKeyDelete = 0xd4;

char ascii_upper(char c) {
    if (c >= 'a' && c <= 'z') {
        return static_cast<char>(c - 'a' + 'A');
    }
    return c;
}

char* skip_spaces(char* p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

const char* skip_spaces(const char* p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

void trim_right(char* text) {
    std::size_t n = std::strlen(text);
    while (n > 0 &&
           (text[n - 1] == ' ' ||
            text[n - 1] == '\t' ||
            text[n - 1] == '\r' ||
            text[n - 1] == '\n')) {
        text[--n] = '\0';
    }
}

bool command_equals(const char* input, const char* command) {
    while (*input == ' ' || *input == '\t') ++input;

    while (*input && *command) {
        if (ascii_upper(*input) != *command) return false;
        ++input;
        ++command;
    }

    if (*command != '\0') return false;

    while (*input == ' ' || *input == '\t') ++input;
    return *input == '\0';
}

bool ci_equal(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (ascii_upper(*a) != ascii_upper(*b)) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

std::size_t basic_name_stem_length(const char* name) {
    if (!name) return 0;
    std::size_t length = std::strlen(name);
    if (length >= 4 && audio::has_extension_ci(name, ".BAS")) {
        length -= 4;
    }
    return length;
}

void put_root_path(const char* path) {
    char display[file_paths::display_capacity]={};file_paths::format_root_path(path,display,sizeof(display));
    menu_window::put_string(display);
}

void format_status_filename(const char* path,bool dirty,char* output,std::size_t capacity) {
    if(!output||!capacity)return;
    const std::size_t width=19-(dirty?1u:0u);
    char label[80]={};
    if(path&&*path&&!file_paths::same(path,"UNTITLED"))
        file_paths::compact_root_path(path,width,file_paths::CompactPathPolicy::ProgramName,label,sizeof(label));
    else file_paths::compact_path("UNTITLED",width,file_paths::CompactPathPolicy::ProgramName,label,sizeof(label));
    std::snprintf(output,capacity,"%s%s",label,dirty?"*":"");
}

void format_quick_filename(
    const char* path,
    char* output,
    std::size_t capacity
) {
    if (!output || capacity == 0) return;
    std::snprintf(output, capacity, "-");
    if (!path || !*path) return;

    // The bottom F-key bar identifies the executable file, so directory
    // components never consume its nine-character label.
    const char* base = file_paths::basename(path);
    std::size_t length = basic_name_stem_length(base);
    if (length > 9u) length = 9u;
    if (length == 0) return;
    if (length >= capacity) length = capacity - 1u;
    std::memcpy(output, base, length);
    output[length] = '\0';
}

char* command_argument(char* input, const char* command) {
    input = skip_spaces(input);

    char* p = input;
    const char* c = command;

    while (*p && *c && ascii_upper(*p) == *c) {
        ++p;
        ++c;
    }

    if (*c != '\0') return nullptr;
    if (*p != '\0' && *p != ' ' && *p != '\t') return nullptr;

    return skip_spaces(p);
}

bool parse_filename_argument(char* arg, char* out, std::size_t capacity) {
    if (!arg || !out || capacity == 0) return false;

    arg = skip_spaces(arg);
    if (*arg == '\0') return false;

    std::size_t n = 0;

    if (*arg == '"') {
        ++arg;
        while (*arg && *arg != '"') {
            if (n + 1 >= capacity) return false;
            out[n++] = *arg++;
        }
        if (*arg != '"') return false;
        ++arg;
    } else {
        while (*arg && *arg != ' ' && *arg != '\t') {
            if (n + 1 >= capacity) return false;
            out[n++] = *arg++;
        }
    }

    out[n] = '\0';
    arg = skip_spaces(arg);
    return n > 0 && *arg == '\0';
}

bool parse_line_number(
    char* input,
    std::int32_t& number,
    char*& body
) {
    char* p = skip_spaces(input);

    if (*p < '0' || *p > '9') return false;

    std::int64_t value = 0;
    while (*p >= '0' && *p <= '9') {
        value = value * 10 + (*p - '0');
        if (value > INT32_MAX) return false;
        ++p;
    }

    number = static_cast<std::int32_t>(value);
    body = skip_spaces(p);
    trim_right(body);
    return true;
}

void print_storage_error() {
    menu_window::put_char('?');
    menu_window::put_string(storage::last_error());
    menu_window::put_string("\r\n");
}

bool key_is_enter(int key) {
    return key == kKeyEnter || key == kKeyCarriageReturn;
}

bool handle_menu_scroll_key(
    int key,
    menu_scroll::State& state,
    int count,
    int visible
) {
    menu_scroll::Move direction = menu_scroll::Move::Up;
    if (!menu_scroll::decode_move_key(
            key, platform::shift_held(), direction)) {
        return false;
    }
    (void)menu_scroll::move(state, direction, count, visible);
    return true;
}

int poll_menu_key(std::uint32_t timeout_ms) {
    menu_window::flush();
    const std::uint32_t start = platform::monotonic_millis();
    while (static_cast<std::uint32_t>(
               platform::monotonic_millis() - start) < timeout_ms) {
        const auto result = platform::poll_runtime_key();
        if (result.type == platform::RuntimeKeyType::Key) {
            platform::audio_key_click();
            return menu_window::own_key(result.code);
        }
        if (result.type == platform::RuntimeKeyType::Break) {
            return kKeyEscape;
        }
        menu_window::sleep_millis(10);
    }
    return -1;
}

bool is_leap_year(int year) {
    return (year % 4 == 0 && year % 100 != 0) ||
           (year % 400 == 0);
}

int days_in_month(int year, int month) {
    static const int days[] = {
        31, 28, 31, 30, 31, 30,
        31, 31, 30, 31, 30, 31
    };

    if (month < 1 || month > 12) return 0;
    if (month == 2 && is_leap_year(year)) return 29;
    return days[month - 1];
}

bool valid_datetime(const platform::DateTime& dt) {
    if (dt.year < 2000 || dt.year > 2099) return false;
    if (dt.month < 1 || dt.month > 12) return false;
    if (dt.day < 1 || dt.day > days_in_month(dt.year, dt.month)) {
        return false;
    }
    return dt.hour >= 0 && dt.hour <= 23 &&
           dt.minute >= 0 && dt.minute <= 59 &&
           dt.second >= 0 && dt.second <= 59;
}

bool parse_date_value(const char* text, platform::DateTime& dt) {
    int y = 0;
    int m = 0;
    int d = 0;
    if (!text || std::sscanf(text, "%d-%d-%d", &y, &m, &d) != 3) {
        return false;
    }

    dt.year = y;
    dt.month = m;
    dt.day = d;
    return valid_datetime(dt);
}

bool parse_time_value(const char* text, platform::DateTime& dt) {
    int h = 0;
    int m = 0;
    int s = 0;
    if (!text || std::sscanf(text, "%d:%d:%d", &h, &m, &s) != 3) {
        return false;
    }

    dt.hour = h;
    dt.minute = m;
    dt.second = s;
    return valid_datetime(dt);
}

bool parse_datetime_value(const char* text, platform::DateTime& dt) {
    if (!text || std::strlen(text) != 14) return false;

    for (int i = 0; i < 14; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(text[i]))) {
            return false;
        }
    }

    auto digits = [text](int offset, int count) {
        int value = 0;
        for (int i = 0; i < count; ++i) {
            value = value * 10 + (text[offset + i] - '0');
        }
        return value;
    };

    dt.year = digits(0, 4);
    dt.month = digits(4, 2);
    dt.day = digits(6, 2);
    dt.hour = digits(8, 2);
    dt.minute = digits(10, 2);
    dt.second = digits(12, 2);
    return valid_datetime(dt);
}

const char* console_name(platform::ConsoleMode mode) {
    switch (mode) {
        case platform::ConsoleMode::Lcd: return "LCD";
        case platform::ConsoleMode::Serial: return "SERIAL";
        case platform::ConsoleMode::Both: return "BOTH";
    }
    return "?";
}

const char* theme_name(std::uint8_t theme) {
    switch (theme % 3) {
        case 0: return "BLUE";
        case 1: return "GREEN";
        default: return "AMBER";
    }
}

std::uint32_t theme_status_bg(std::uint8_t theme) {
    switch (theme % 3) {
        case 0: return 0x002040;
        case 1: return 0x003020;
        default: return 0x402000;
    }
}

std::uint32_t theme_status_fg(std::uint8_t theme) {
    switch (theme % 3) {
        case 0: return 0xb0e8ff;
        case 1: return 0xb8ffb8;
        default: return 0xffe0a0;
    }
}

std::uint32_t theme_selected_bg(std::uint8_t theme) {
    switch (theme % 3) {
        case 0: return 0x104878;
        case 1: return 0x185820;
        default: return 0x704000;
    }
}

struct ConsoleThemeEntry {
    const char* name;
    std::uint32_t foreground;
    std::uint32_t background;
};

constexpr ConsoleThemeEntry kConsoleThemes[] = {
    {"CLASSIC",   0xffffff, 0x000000},
    {"GREEN CRT", 0x80ff80, 0x001008},
    {"AMBER CRT", 0xffc060, 0x100800},
    {"ICE BLUE",  0xe0f8ff, 0x001830},
    {"BLUE",      0xffffff, 0x001848},
    {"PAPER",     0x202020, 0xfff0d0},
    {"MONO",      0xc0c0c0, 0x202020}
};

constexpr int kConsoleThemeCount =
    static_cast<int>(sizeof(kConsoleThemes) / sizeof(kConsoleThemes[0]));

int console_theme_index(
    std::uint32_t foreground,
    std::uint32_t background
) {
    foreground &= 0x00ffffffu;
    background &= 0x00ffffffu;

    for (int i = 0; i < kConsoleThemeCount; ++i) {
        if (kConsoleThemes[i].foreground == foreground &&
            kConsoleThemes[i].background == background) {
            return i;
        }
    }
    return -1;
}

const char* console_theme_name(
    std::uint32_t foreground,
    std::uint32_t background
) {
    const int index = console_theme_index(foreground, background);
    return index >= 0 ? kConsoleThemes[index].name : "CUSTOM";
}

void cycle_console_theme(
    std::uint32_t& foreground,
    std::uint32_t& background,
    int direction
) {
    int index = console_theme_index(foreground, background);

    if (index < 0) {
        index = direction < 0 ? kConsoleThemeCount - 1 : 0;
    } else {
        index += direction < 0 ? -1 : 1;
        if (index < 0) index = kConsoleThemeCount - 1;
        if (index >= kConsoleThemeCount) index = 0;
    }

    foreground = kConsoleThemes[index].foreground;
    background = kConsoleThemes[index].background;
}

std::uint32_t parse_rgb_setting(const char* text, std::uint32_t fallback) {
    if (!text || !*text) return fallback;
    if (*text == '#') ++text;
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text += 2;

    char* end = nullptr;
    const unsigned long value = std::strtoul(text, &end, 16);
    if (!end || *end != '\0') return fallback;
    return static_cast<std::uint32_t>(value & 0x00ffffffu);
}

void sort_file_names(
    char files[][kMenuFilenameSize],
    std::size_t count
) {
    char temp[kMenuFilenameSize] = {};

    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t j = i + 1; j < count; ++j) {
            if (std::strcmp(files[j], files[i]) < 0) {
                std::snprintf(temp, sizeof(temp), "%s", files[i]);
                std::snprintf(files[i], kMenuFilenameSize, "%s", files[j]);
                std::snprintf(files[j], kMenuFilenameSize, "%s", temp);
            }
        }
    }
}

void sort_directory_entries(
    storage::DirectoryEntry* entries,
    std::size_t count
) {
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t j = i + 1; j < count; ++j) {
            if (std::strcmp(entries[j].name, entries[i].name) < 0) {
                const storage::DirectoryEntry temp = entries[i];
                entries[i] = entries[j];
                entries[j] = temp;
            }
        }
    }
}

} // namespace

void Repl::set_current_filename(const char* filename, bool dirty) {
    std::snprintf(
        current_filename_,
        sizeof(current_filename_),
        "%s",
        filename && *filename ? filename : "UNTITLED"
    );
    program_dirty_ = dirty;
    program_.set_dirty(dirty);
}

bool Repl::has_current_filename() const {
    const char* filename = program_.filename();
    return filename && *filename && !ci_equal(filename, "UNTITLED");
}

bool Repl::save_program_as(const char* filename) {
    if (!filename || !*filename) return false;
    if (!storage::save_program(filename, program_)) return false;
    // ProgramStore owns filename normalization. Keep the status display and
    // the next argument-free SAVE tied to that same canonical name.
    set_current_filename(program_.filename(), false);
    return true;
}

bool Repl::save_current_program() {
    if (!has_current_filename()) return false;
    char filename[kFilenameSize] = {};
    std::snprintf(filename, sizeof(filename), "%s", program_.filename());
    return save_program_as(filename);
}

bool Repl::confirm_unsaved_changes() {
    menu_window::Lease dialog;
    if (!program_modified()) return true;
    draw_menu_header("UNSAVED CHANGES", "S SAVE  D DISCARD  ESC CANCEL");
    const int top = settings_.status_enabled ? console_layout::status_rows : 0;
    char name[54] = {};
    file_paths::compact_root_path(current_filename_, 50,
        file_paths::CompactPathPolicy::ProgramName, name, sizeof(name));
    draw_menu_message(top + 4, name);
    draw_menu_message(top + 6, "[S] Save");
    draw_menu_message(top + 7, "[D] Discard changes and continue");
    draw_menu_message(top + 8, "[ESC] Cancel");
    // Also make this usable from the USB/UART REPL in SERIAL-only mode.
    menu_window::put_string("Unsaved changes: [S] Save / [D] Discard / [ESC] Cancel\r\n");
    input_hotkeys::EventOwner guard_owner;
    while (true) {
        const int key = menu_window::get_char();
        if(key<0 || guard_owner.begin(key,platform::last_key_repeat()) || platform::last_key_repeat()) continue;
        if (key == kKeyEscape || key == 0x1b) { guard_owner.consume(key);return false; }
        // Discard authorizes only the upcoming transaction. Do not mark clean
        // or clear the source before LOAD / NEW has actually succeeded.
        if (key == 'd' || key == 'D') { guard_owner.consume(key);return true; }
        if (key != 's' && key != 'S') continue;
        guard_owner.consume(key);
        bool saved = false;
        if (has_current_filename()) saved = save_current_program();
        else {
            char filename[80] = {};
            if (!prompt_text("SAVE AS (SD-relative path): ", filename, sizeof(filename), nullptr, &guard_owner)) return false;
            if (storage::program_exists(filename) && !confirm_program_overwrite(filename)) return false;
            saved = save_program_as(filename);
        }
        if (!saved) {
            menu_window::put_string("?SAVE FAILED - PROGRAM KEPT\r\n");
            print_storage_error();
            wait_message("SAVE FAILED - PROGRAM KEPT", storage::last_error());
        }
        return saved;
    }
}

void Repl::load_settings() {
    settings_ = Settings{};
    editor_preferences::save = &Repl::persist_editor_preferences;
    editor_preferences::context = this;
    program_input_preferences::save = &Repl::persist_program_input_preferences;
    program_input_preferences::context = this;
    kana_dictionary::preferences::save = &Repl::persist_dictionary_preferences;
    kana_dictionary::preferences::context = this;

    char text[3072] = {};
    bool loaded = storage::read_root_text(
        "RMBASIC.CFG",
        text,
        sizeof(text)
    );

    // A truncated FAT write can still produce a readable but empty/partial
    // file. Treat a config without its [ui] section as invalid and fall back
    // to the last known-good backup when available.
    if (!loaded || std::strstr(text, "[ui]") == nullptr) {
        text[0] = '\0';
        loaded = storage::read_root_text(
            "RMBASIC.BAK",
            text,
            sizeof(text)
        );
    }

    if (!loaded || std::strstr(text, "[ui]") == nullptr) {
        return;
    }

    char legacy_ssid[33] = {}, legacy_password[64] = {};
    bool has_profile_keys = false;
    char* cursor = text;
    while (*cursor) {
        char* line = cursor;

        while (*cursor && *cursor != '\r' && *cursor != '\n') {
            ++cursor;
        }

        if (*cursor) {
            *cursor++ = '\0';
            while (*cursor == '\r' || *cursor == '\n') {
                ++cursor;
            }
        }

        line = skip_spaces(line);
        if (wifi_profiles::parse_line(settings_.wifi_profiles, line)) {
            has_profile_keys = true;
            continue;
        }
        trim_right(line);

        if (*line == '\0' ||
            *line == '#' ||
            *line == ';' ||
            *line == '[') {
            continue;
        }

        char* eq = std::strchr(line, '=');
        if (!eq) continue;

        *eq++ = '\0';
        trim_right(line);
        eq = skip_spaces(eq);
        trim_right(eq);

        if (ci_equal(line, "execution_engine")) {
            settings_.execution_engine=ci_equal(eq,"NATIVE")?ExecutionEngine::Native:ExecutionEngine::VM;
            continue;
        }
        if (ci_equal(line, "program_storage")) {
            if (ci_equal(eq,"SD")) settings_.storage_mode=ProgramStorageMode::SdCard;
            else if (ci_equal(eq,"RAM")) settings_.storage_mode=ProgramStorageMode::InternalRam;
            else settings_.storage_mode=ProgramStorageMode::Auto;
            continue;
        }
        if (ci_equal(line, "status")) {
            settings_.status_enabled =
                ci_equal(eq, "on") ||
                ci_equal(eq, "yes") ||
                ci_equal(eq, "true") ||
                std::strcmp(eq, "1") == 0;
            continue;
        }

        if (ci_equal(line, "backlight")) {
            int value = std::atoi(eq);
            if (value < 16) value = 16;
            if (value > 255) value = 255;
            settings_.backlight = static_cast<std::uint8_t>(value);
            continue;
        }

        if (ci_equal(line, "cpu_mhz")) {
            // CPU profiles are session-only. Ignore legacy persisted values so
            // every reboot has a guaranteed 150 MHz recovery path.
            settings_.cpu_mhz = system_controls::safe_boot_cpu_mhz(
                static_cast<std::uint32_t>(std::strtoul(eq, nullptr, 10)));
            continue;
        }

        if (ci_equal(line, "board_led")) {
            settings_.board_led =
                system_controls::board_led_mode_from_setting(eq);
            continue;
        }

        if (ci_equal(line, "theme")) {
            int value = std::atoi(eq);
            if (value < 0) value = 0;
            settings_.theme = static_cast<std::uint8_t>(value % 3);
            continue;
        }

        if (ci_equal(line, "console_fg")) {
            settings_.console_foreground =
                parse_rgb_setting(eq, settings_.console_foreground);
            continue;
        }

        if (ci_equal(line, "console_bg")) {
            settings_.console_background =
                parse_rgb_setting(eq, settings_.console_background);
            continue;
        }

        if (ci_equal(line, "console")) {
            if (ci_equal(eq, "lcd")) {
                settings_.console_mode = platform::ConsoleMode::Lcd;
            } else if (ci_equal(eq, "serial")) {
                settings_.console_mode = platform::ConsoleMode::Serial;
            } else {
                settings_.console_mode = platform::ConsoleMode::Both;
            }
            continue;
        }

        if (ci_equal(line, "rtc_source")) { if(ci_equal(eq,"EXTERNAL"))platform::set_rtc_source(platform::RtcSource::External);else if(ci_equal(eq,"INTERNAL"))platform::set_rtc_source(platform::RtcSource::Internal);else if(ci_equal(eq,"OFF"))platform::set_rtc_source(platform::RtcSource::Off);else platform::set_rtc_source(platform::RtcSource::Auto);continue; }
        if (ci_equal(line, "rtc_address")) { char* end=nullptr;long v=std::strtol(eq,&end,0);if(end!=eq)platform::set_rtc_address(static_cast<std::uint8_t>(v));continue; }
        if (ci_equal(line, "audio_volume")) {
            int value = std::atoi(eq);
            if (value < 0) value = 0;
            if (value > 100) value = 100;
            settings_.audio_volume = static_cast<std::uint8_t>(value);
            continue;
        }
        if (ci_equal(line, "wav_volume")) {
            int value = std::atoi(eq);
            value = std::max(10, std::min(100, value));
            value = ((value + 5) / 10) * 10;
            settings_.wav_volume = static_cast<std::uint8_t>(value);
            continue;
        }
        if (ci_equal(line, "play_volume")) {
            int value = std::atoi(eq);
            value = std::max(0, std::min(100, value));
            value = ((value + 5) / 10) * 10;
            settings_.play_volume = static_cast<std::uint8_t>(value);
            continue;
        }
        if (ci_equal(line, "key_click")) {
            settings_.key_click = audio::key_click_from_setting(eq);
            continue;
        }
        if (ci_equal(line, "startup_wav")) {
            settings_.startup_wav =
                ci_equal(eq, "on") || ci_equal(eq, "yes") ||
                ci_equal(eq, "true") || std::strcmp(eq, "1") == 0;
            continue;
        }
        if (ci_equal(line, "keyboard_layout")) {
            settings_.bluetooth_keyboard_layout = ci_equal(eq, "US")
                ? bluetooth_hid::KeyboardLayout::Us
                : bluetooth_hid::KeyboardLayout::Jis;
            continue;
        }

        if (ci_equal(line, "wifi_enabled")) {
            // Wi-Fi is intentionally session-only. Always start disconnected
            // after boot even if an older configuration persisted "on".
            settings_.wifi_enabled = false;
            continue;
        }

        if (ci_equal(line, "wifi_auto_rtc")) {
            settings_.wifi_auto_rtc =
                ci_equal(eq, "on") ||
                ci_equal(eq, "yes") ||
                ci_equal(eq, "true") ||
                std::strcmp(eq, "1") == 0;
            continue;
        }

        if (ci_equal(line, "wifi_timezone_minutes")) {
            int value = std::atoi(eq);
            if (value < -720) value = -720;
            if (value > 840) value = 840;
            settings_.wifi_timezone_minutes = value;
            continue;
        }

        if (ci_equal(line, "wifi_ntp_server")) {
            std::snprintf(
                settings_.wifi_ntp_server,
                sizeof(settings_.wifi_ntp_server),
                "%s",
                *eq ? eq : "pool.ntp.org"
            );
            continue;
        }

        if (ci_equal(line,"program_input_mode")) {
            settings_.program_input_mode=kana_input::mode_from_setting(eq);continue;
        }
        if (ci_equal(line,"program_last_kana_mode")) {
            const auto mode=kana_input::mode_from_setting(eq);
            settings_.program_last_kana_mode=kana_input::is_kana(mode)?mode:kana_input::Mode::Hiragana;continue;
        }
        if (ci_equal(line,"selected_dictionary")) {
            if(ci_equal(eq,"SKK_L.CPD")) std::strcpy(settings_.selected_dictionary,"SKK_L.CPD");
            else std::strcpy(settings_.selected_dictionary,"SKK_M.CPD");
            continue;
        }
        if (ci_equal(line,"input_mode")) {
            settings_.input_mode = kana_input::mode_from_setting(eq);
            continue;
        }
        if (ci_equal(line,"last_kana_mode")) {
            const auto mode = kana_input::mode_from_setting(eq);
            settings_.last_kana_mode = kana_input::is_kana(mode) ? mode : kana_input::Mode::Hiragana;
            continue;
        }
        if (ci_equal(line,"runtime_screen") || ci_equal(line,"editor_screen")) {
            const auto mode=ci_equal(eq,"TEXT16") ? TextScreenMode::Text16 : TextScreenMode::Legacy;
            if(ci_equal(line,"runtime_screen")) settings_.runtime_screen=mode;
            else settings_.editor_screen=mode;
            continue;
        }
        if(ci_equal(line,"text16_font")) {
            if(file_paths::valid_relative(eq) && !std::strchr(eq,'/') && std::strlen(eq)+11<80)
                std::snprintf(settings_.text16_font,sizeof(settings_.text16_font),"%s",eq);
            continue;
        }

        if (ci_equal(line, "wifi_ssid")) {
            std::snprintf(
                legacy_ssid,
                sizeof(legacy_ssid),
                "%s",
                eq
            );
            continue;
        }

        if (ci_equal(line, "wifi_password")) {
            std::snprintf(
                legacy_password,
                sizeof(legacy_password),
                "%s",
                eq
            );
            continue;
        }

        if (ascii_upper(line[0]) == 'F' &&
            std::isdigit(static_cast<unsigned char>(line[1]))) {
            const int index = std::atoi(line + 1) - 1;
            if (index < 0 || index >= kQuickKeyCount) continue;

            char* comma = std::strchr(eq, ',');
            if (comma) {
                *comma++ = '\0';
                comma = skip_spaces(comma);
                trim_right(comma);
            }

            trim_right(eq);
            std::snprintf(
                settings_.quick[index].filename,
                sizeof(settings_.quick[index].filename),
                "%s",
                eq
            );
            settings_.quick[index].run =
                !comma || ci_equal(comma, "run");
        }
    }
    wifi_profiles::migrate(settings_.wifi_profiles, has_profile_keys, legacy_ssid, legacy_password);
}

bool Repl::save_settings() {
    if (!storage::available()) return false;

    char text[3072] = {};
    std::size_t used = 0;

    int n = std::snprintf(
        text,
        sizeof(text),
        "[ui]\n"
        "runtime_screen=%s\n"
        "editor_screen=%s\n"
        "input_mode=%s\n"
        "last_kana_mode=%s\n"
        "program_input_mode=%s\n"
        "program_last_kana_mode=%s\n"
        "selected_dictionary=%s\n"
        "text16_font=%s\n"
        "program_storage=%s\n"
        "execution_engine=%s\n"
        "status=%s\n"
        "backlight=%u\n"
        "board_led=%s\n"
        "theme=%u\n"
        "console_fg=%06lX\n"
        "console_bg=%06lX\n"
        "console=%s\n"
        "\n[rtc]\n"
        "rtc_source=%s\n"
        "rtc_address=0x%02X\n"
        "\n[audio]\n"
        "audio_volume=%u\n"
        "wav_volume=%u\n"
        "play_volume=%u\n"
        "key_click=%s\n"
        "startup_wav=%s\n"
        "\n[bluetooth]\n"
        "keyboard_layout=%s\n"
        "\n[wifi]\n"
        "wifi_enabled=%s\n"
        "wifi_auto_rtc=%s\n"
        "wifi_timezone_minutes=%d\n"
        "wifi_ntp_server=%s\n"
        "\n[fkeys]\n",
        fonts::screen_name(settings_.runtime_screen),
        fonts::screen_name(settings_.editor_screen),
        kana_input::mode_setting(settings_.input_mode),
        kana_input::mode_setting(settings_.last_kana_mode),
        kana_input::mode_setting(settings_.program_input_mode),
        kana_input::mode_setting(settings_.program_last_kana_mode),
        settings_.selected_dictionary,
        settings_.text16_font,
        settings_.storage_mode == ProgramStorageMode::SdCard ? "SD" :
            settings_.storage_mode == ProgramStorageMode::InternalRam ? "RAM" : "AUTO",
        settings_.execution_engine==ExecutionEngine::Native?"NATIVE":"VM",
        settings_.status_enabled ? "on" : "off",
        static_cast<unsigned>(settings_.backlight),
        system_controls::board_led_mode_setting(settings_.board_led),
        static_cast<unsigned>(settings_.theme),
        static_cast<unsigned long>(settings_.console_foreground),
        static_cast<unsigned long>(settings_.console_background),
        console_name(settings_.console_mode),
        platform::rtc_source_name(),
        static_cast<unsigned>(platform::rtc_address()),
        static_cast<unsigned>(settings_.audio_volume),
        static_cast<unsigned>(settings_.wav_volume),
        static_cast<unsigned>(settings_.play_volume),
        audio::key_click_name(settings_.key_click),
        settings_.startup_wav ? "on" : "off",
        bluetooth_hid::keyboard_layout_name(
            settings_.bluetooth_keyboard_layout),
        "off",
        settings_.wifi_auto_rtc ? "on" : "off",
        settings_.wifi_timezone_minutes,
        settings_.wifi_ntp_server
    );

    if (n < 0) return false;
    used = static_cast<std::size_t>(n);
    if (used >= sizeof(text)) return false;

    n = wifi_profiles::serialize(settings_.wifi_profiles, text + used, sizeof(text) - used);
    if (n < 0) return false; // No writes at all on buffer overflow.
    used += static_cast<std::size_t>(n);

    for (int i = 0; i < kQuickKeyCount; ++i) {
        const QuickKey& key = settings_.quick[i];
        if (key.filename[0] == '\0') continue;

        n = std::snprintf(
            text + used,
            sizeof(text) - used,
            "F%d=%s,%s\n",
            i + 1,
            key.filename,
            key.run ? "RUN" : "LOAD"
        );

        if (n < 0) return false;
        const std::size_t wrote = static_cast<std::size_t>(n);
        if (wrote >= sizeof(text) - used) return false;
        used += wrote;
    }

    // Preserve the previous valid config before replacing it. This gives the
    // next boot a recovery source if power loss or an unstable experiment
    // interrupts a FAT write.
    char previous[3072] = {};
    const bool have_previous =
        storage::read_root_text(
            "RMBASIC.CFG",
            previous,
            sizeof(previous)
        ) &&
        std::strstr(previous, "[ui]") != nullptr;

    if (have_previous) {
        storage::write_root_text("RMBASIC.BAK", previous);
    }

    const bool saved = storage::write_root_text("RMBASIC.CFG", text);
    if (!saved && have_previous) {
        storage::write_root_text("RMBASIC.CFG", previous);
    }
    return saved;
}

bool Repl::persist_editor_preferences(TextScreenMode display, kana_input::Mode input,
                                      kana_input::Mode last, void* context) {
    auto* repl = static_cast<Repl*>(context);
    if (!repl) return false;
    repl->settings_.editor_screen = display;
    repl->settings_.input_mode = input;
    repl->settings_.last_kana_mode = last;
    return repl->save_settings();
}

bool Repl::persist_program_input_preferences(kana_input::Mode input, kana_input::Mode last, void* context) {
    auto* repl=static_cast<Repl*>(context);
    if(!repl) return false;
    repl->settings_.program_input_mode=input;
    repl->settings_.program_last_kana_mode=last;
    return repl->save_settings();
}
bool Repl::persist_dictionary_preferences(const char* leaf, void* context) {
    auto* repl=static_cast<Repl*>(context);
    if(!repl || !leaf || (std::strcmp(leaf,"SKK_M.CPD") && std::strcmp(leaf,"SKK_L.CPD"))) return false;
    std::snprintf(repl->settings_.selected_dictionary,sizeof(repl->settings_.selected_dictionary),"%s",leaf);
    return repl->save_settings();
}

void Repl::apply_settings() {
    vm_.set_execution_engine(settings_.execution_engine);
    runtime_screen::default_mode=settings_.runtime_screen;
    runtime_screen::editor_mode=settings_.editor_screen;
    editor_preferences::input_mode=settings_.input_mode;
    editor_preferences::last_kana_mode=settings_.last_kana_mode;
    editor_preferences::save=&Repl::persist_editor_preferences;
    editor_preferences::context=this;
    program_input_preferences::input_mode=settings_.program_input_mode;
    program_input_preferences::last_kana_mode=settings_.program_last_kana_mode;
    program_input_preferences::save=&Repl::persist_program_input_preferences;
    program_input_preferences::context=this;
    kana_dictionary::preferences::save=&Repl::persist_dictionary_preferences;
    kana_dictionary::preferences::context=this;
    kana_dictionary::select(settings_.selected_dictionary);
    fonts::select(settings_.text16_font);
    if(!runtime_screen::editor_active && runtime_screen::current!=runtime_screen::default_mode)
        (void)runtime_screen::set(runtime_screen::default_mode);
    platform::set_status_area_enabled(settings_.status_enabled);
    platform::set_lcd_backlight(settings_.backlight);
    if (!platform::set_cpu_clock_mhz(settings_.cpu_mhz)) {
        settings_.cpu_mhz = 150;
        platform::set_cpu_clock_mhz(settings_.cpu_mhz);
    }
    platform::set_text_color(
        settings_.console_foreground,
        settings_.console_background
    );
    platform::set_console_mode(settings_.console_mode);
    platform::audio_set_volume(settings_.audio_volume);
    platform::audio_set_wav_volume(settings_.wav_volume);
    platform::audio_set_play_volume(settings_.play_volume);
    platform::audio_set_key_click(settings_.key_click);
    if (!wireless::set_board_led_mode(settings_.board_led)) {
        settings_.board_led = system_controls::BoardLedMode::Off;
    }
    bluetooth_hid::set_layout(settings_.bluetooth_keyboard_layout);
}

void Repl::render_status() {
    platform::set_status_area_enabled(settings_.status_enabled);
    if (!settings_.status_enabled) return;

    const storage::Owner sd_owner = storage::owner();
    const bool firmware_owner = sd_owner == storage::Owner::Firmware;
    const bool present = firmware_owner && storage::card_present();
    const bool mounted = firmware_owner && storage::available();
    if (firmware_owner) program_.ready();
    const char* sd =
        (sd_owner == storage::Owner::UsbHost || sd_owner == storage::Owner::Transition)
            ? "USB"
            : (sd_owner == storage::Owner::Unavailable || program_.suspended())
                ? "ERR"
                : present ? (mounted ? "OK" : "ERR") : "NO";

    int battery = -1;
    bool charging = false;
    const bool battery_ok =
        platform::get_battery_status(battery, charging);

    char filename[24] = {};
    format_status_filename(
        current_filename_, program_modified(), filename, sizeof(filename));

    char line1[80] = {};
    if (battery_ok) {
        std::snprintf(
            line1,
            sizeof(line1),
            "CPB v%s %-19.19s SD:%-3s BAT:%3d%%%c",
            RMB_VERSION,
            filename,
            sd,
            battery,
            charging ? '+' : ' '
        );
    } else {
        std::snprintf(
            line1,
            sizeof(line1),
            "CPB v%s %-19.19s SD:%-3s BAT: --",
            RMB_VERSION,
            filename,
            sd
        );
    }

    char run_text[20] = {};
    if (last_run_ms_ == 0) {
        std::snprintf(run_text, sizeof(run_text), "RUN:--");
    } else {
        const std::uint32_t minutes = last_run_ms_ / 60000u;
        const std::uint32_t seconds = (last_run_ms_ / 1000u) % 60u;
        if (minutes > 0) {
            std::snprintf(
                run_text,
                sizeof(run_text),
                "RUN:%lu:%02lu.%03lus",
                static_cast<unsigned long>(minutes),
                static_cast<unsigned long>(seconds),
                static_cast<unsigned long>(last_run_ms_ % 1000u)
            );
        } else {
            std::snprintf(
                run_text,
                sizeof(run_text),
                "RUN:%lu.%03lus",
                static_cast<unsigned long>(seconds),
                static_cast<unsigned long>(last_run_ms_ % 1000u)
            );
        }
    }

    platform::DateTime dt;
    char line2[80] = {};
    if (platform::get_datetime(dt)) {
        std::snprintf(
            line2,
            sizeof(line2),
            "%04d-%02d-%02d %02d:%02d:%02d WiFi:%c CAPS:%c",
            dt.year,
            dt.month,
            dt.day,
            dt.hour,
            dt.minute,
            dt.second,
            network::connected() ? '+' : (settings_.wifi_enabled ? '*' : '-'),
            platform::caps_lock_enabled() ? 'A' : 'a'
        );
    } else {
        std::snprintf(
            line2,
            sizeof(line2),
            "---- -- -- --:--:-- WiFi:%c CAPS:%c",
            network::connected() ? '+' : (settings_.wifi_enabled ? '*' : '-'),
            platform::caps_lock_enabled() ? 'A' : 'a'
        );
    }

    // Read the actual clock: a failed profile switch must not mislabel it.
    const auto cpu_mhz = platform::system_clock_hz() / 1000000u;
    const char* profile =
        system_controls::cpu_profile_status_name(cpu_mhz);
    char line3[80] = {};
    std::snprintf(
        line3, sizeof(line3), "CPU:%s %luMHz CON:%s %s",
        profile, static_cast<unsigned long>(cpu_mhz),
        console_name(settings_.console_mode), run_text
    );
    // The status area always uses 53 legacy cells, including in TEXT16 mode.
    // Show the selected RUN engine at a fixed right edge; the RUN report still
    // identifies the actual engine and any Native -> VM fallback.
    constexpr std::size_t status_columns = 53;
    constexpr std::size_t engine_columns = 6; // "Native"
    const char* engine = settings_.execution_engine == ExecutionEngine::Native
        ? "Native" : "VM";
    const auto prefix_size = std::min(
        std::strlen(line3), status_columns - engine_columns - 1);
    std::memset(line3 + prefix_size, ' ', status_columns - prefix_size);
    const auto engine_size = std::strlen(engine);
    std::memcpy(line3 + status_columns - engine_size, engine, engine_size);
    line3[status_columns] = '\0';

    const std::uint32_t bg = theme_status_bg(settings_.theme);
    const std::uint32_t fg = theme_status_fg(settings_.theme);

    const auto draw_status_row = [fg, bg](int row, const char* text) {
        platform::draw_text_row(row, text, fg, bg);
    };
    draw_status_row(0, line1);
    draw_status_row(1, line2);
    draw_status_row(2, line3);
}

void Repl::render_function_keys() {
    if(LineEditor::repaint_program_footer()) return;
    if(platform::program_execution_depth) return;
    if (!platform::function_key_bar_enabled()) return;

    if(const char* ime=LineEditor::prompt_function_labels()) {
        platform::draw_legacy_text_row(39,ime,0xffffff,theme_status_bg(settings_.theme));
        return;
    }

    const int first = platform::shift_held() ? 5 : 0;
    char line[80] = {};
    std::size_t used = 0;

    for (int i = 0; i < 5; ++i) {
        const int index = first + i;
        const char* filename = settings_.quick[index].filename;

        char short_name[10] = "-";
        format_quick_filename(filename, short_name, sizeof(short_name));

        const int written = std::snprintf(
            line + used,
            sizeof(line) - used,
            i < 4 ? "%-9.9s  " : "%-9.9s",
            short_name
        );
        if (written <= 0) break;
        used += static_cast<std::size_t>(written);
        if (used >= sizeof(line)) {
            line[sizeof(line) - 1] = '\0';
            break;
        }
    }

    const std::uint32_t bg = theme_status_bg(settings_.theme);
    platform::draw_text_row(
        39,
        line,
        0xffffff,
        bg
    );
}

void Repl::capture_hotkey_screenshot() {
    char base[24] = {};
    bool found = false;

    for (int number = 1; number <= 9999; ++number) {
        std::snprintf(
            base,
            sizeof(base),
            "SCREEN%04d",
            number
        );
        if (!storage::screenshot_exists(base)) {
            found = true;
            break;
        }
    }

    if (!found) {
        if (platform::function_key_bar_enabled()) {
            platform::draw_text_row(
                39,
                "SCREENSHOT: NO FREE SCREEN0001..9999 NAME",
                0xff8080,
                theme_status_bg(settings_.theme)
            );
            platform::sleep_millis(700);
            render_function_keys();
        }
        return;
    }

    const bool ok = storage::save_screenshot(base);

    char filename[32] = {};
    std::snprintf(filename, sizeof(filename), "%s.BMP", base);

    if (platform::function_key_bar_enabled()) {
        char message[80] = {};
        std::snprintf(
            message,
            sizeof(message),
            ok ? "SAVED %s" : "SCREENSHOT ERROR: %s",
            ok ? filename : storage::last_error()
        );
        platform::draw_text_row(
            39,
            message,
            ok ? 0xffffff : 0xff8080,
            theme_status_bg(settings_.theme)
        );
        platform::sleep_millis(500);
        render_function_keys();
    }

    platform::serial_put_string_raw(
        ok ? "SCREENSHOT SAVED " : "SCREENSHOT ERROR "
    );
    platform::serial_put_string_raw(
        ok ? filename : storage::last_error()
    );
    platform::serial_put_string_raw("\r\n");
}

void Repl::ensure_body_cursor() {
    // TEXT16 cursor rows are relative to its body below the status area.
    // Only the Legacy console includes the status rows in cursor positions.
    if (runtime_screen::current == TextScreenMode::Legacy &&
        settings_.status_enabled &&
        platform::cursor_row() < console_layout::status_rows) {
        platform::set_cursor_position(0, console_layout::status_rows);
    }
}

void Repl::print_banner() {
    render_status();
    ensure_body_cursor();

    char version_line[96] = {};
    std::snprintf(
        version_line,
        sizeof(version_line),
        " Version %s  Build %s\r\n",
        RMB_VERSION,
        RMB_BUILD_NUMBER
    );

    platform::set_function_key_bar_enabled(true);
    render_function_keys();

    platform::put_string("--------------------------------------------\r\n");
    platform::put_string(" Cala's Pokecom BASIC\r\n");
    platform::put_string(version_line);
    platform::put_string(" Copyright (C) 2026 Cala Maclir\r\n");
    platform::put_string(" PicoCalc / Raspberry Pi Pico 2 W\r\n");
    platform::put_string("--------------------------------------------\r\n");

    char capacity_line[96] = {};
    std::snprintf(
        capacity_line,
        sizeof(capacity_line),
        " Program: INTERNAL 1024x2047* / SD 1024x2047\r\n"
    );
    platform::put_string(capacity_line);
    platform::put_string(
        " *PSRAM; SRAM fallback 256x191\r\n");

    if (storage::available()) {
        platform::put_string(" SD: READY\r\n\r\n");
    } else {
        platform::put_string(" SD: ");
        platform::put_string(storage::last_error());
        platform::put_string("\r\n\r\n");
    }
}

void Repl::print_prompt() {
    platform::set_function_key_bar_enabled(true);
    render_status();
    render_function_keys();

    if (platform::get_console_mode() != platform::ConsoleMode::Serial) {
        ensure_body_cursor();
    }

    // The line editor now scrolls only when typed input actually wraps below
    // the visible console. Use the full body through row 38 and clear any
    // stale pixels left by a previous scrolled line before drawing the prompt.
    platform::clear_to_eol();
    platform::put_string("BASIC> ");
}

void Repl::print_program_error() {
    menu_window::put_char('?'); menu_window::put_string(program_.error()); menu_window::put_string("\r\n");
}

void Repl::list_program() {
    if (!program_.ready()) { print_program_error(); return; }
    if (program_.size() == 0) {
        platform::put_string("(empty)\r\n");
        return;
    }

    platform::reset_runtime_input();

    auto interrupted = []() {
        const auto key = platform::poll_runtime_key();
        return key.type == platform::RuntimeKeyType::Break;
    };

    char number[24] = {};
    char chunk[129] = {};
    for (std::size_t i = 0; i < program_.size(); ++i) {
        if (interrupted()) {
            platform::put_string("[LIST BREAK]\r\n");
            return;
        }

        std::int32_t line_number=0;
        const char* text=nullptr;
        std::size_t length=0;
        if(!program_.read_line_text(i,line_number,text,length)) {
            print_program_error();return;
        }
        std::snprintf(
            number,sizeof(number),"%ld ",static_cast<long>(line_number));
        if(program_.source_mode()==ProgramSourceMode::ClassicNumbered)platform::put_string(number);

        std::size_t offset=0;
        while(offset<length) {
            const std::size_t remaining=length-offset;
            const std::size_t bytes=remaining<sizeof(chunk)-1
                ? remaining : sizeof(chunk)-1;
            std::memcpy(chunk,text+offset,bytes);
            chunk[bytes]='\0';
            platform::put_string(chunk);
            offset+=bytes;
            if(interrupted()) {
                platform::put_string("\r\n[LIST BREAK]\r\n");
                return;
            }
        }
        platform::put_string("\r\n");
    }
}

bool Repl::load_named_program(
    const char* filename,
    bool run_after_load
) {
    if (!filename || !*filename) return false;
    if (program_modified()) {
        const bool proceed = confirm_unsaved_changes();
        leave_menu_screen();
        if (!proceed) return false;
    }

    platform::put_string("LOADING... (");
    put_root_path(filename);
    platform::put_string(")\r\n");

    vm_.close_direct_files();
    if (!storage::load_program(filename, program_)) {
        print_storage_error();
        return false;
    }

    set_current_filename(program_.filename(), false);

    platform::put_string("LOADED ");
    put_root_path(program_.filename());
    platform::put_string("\r\n");

    if (run_after_load) {
        run_program();
    }

    return true;
}

void Repl::command_profile(char* argument) {
    argument = skip_spaces(argument ? argument : const_cast<char*>(""));

    if (*argument == '\0') {
        const char* mode = "OFF";
        if (vm_.profile_mode() == VmProfileMode::Counts) {
            mode = "ON";
        } else if (vm_.profile_mode() == VmProfileMode::Timed) {
            mode = "TIME";
        }

        platform::put_string("PROFILE: ");
        platform::put_string(mode);
        platform::put_string(
            "\r\nPROFILE ON    = LOW-OVERHEAD OPCODE COUNTS"
            "\r\nPROFILE TIME  = PER-OPCODE TIMING (SLOWER)"
            "\r\nPROFILE SHOW  = SHOW LAST RUN"
            "\r\nPROFILE RESET = CLEAR LAST RUN"
            "\r\nPROFILE OFF   = DISABLE PROFILING\r\n"
        );
        return;
    }

    if (ci_equal(argument, "ON") || ci_equal(argument, "COUNT")) {
        vm_.set_profile_mode(VmProfileMode::Counts);
        vm_.reset_profile();
        platform::put_string(
            "PROFILE COUNT ON - RUN, THEN PROFILE SHOW\r\n"
        );
        return;
    }

    if (ci_equal(argument, "TIME") || ci_equal(argument, "TIMED")) {
        vm_.set_profile_mode(VmProfileMode::Timed);
        vm_.reset_profile();
        platform::put_string(
            "PROFILE TIME ON - TIMING OVERHEAD IS EXPECTED\r\n"
            "RUN, THEN PROFILE SHOW\r\n"
        );
        return;
    }

    if (ci_equal(argument, "OFF")) {
        vm_.set_profile_mode(VmProfileMode::Off);
        platform::put_string("PROFILE OFF\r\n");
        return;
    }

    if (ci_equal(argument, "SHOW")) {
        vm_.print_profile_report();
        return;
    }

    if (ci_equal(argument, "RESET")) {
        vm_.reset_profile();
        platform::put_string("PROFILE RESET\r\n");
        return;
    }

    platform::put_string(
        "?PROFILE ON/TIME/OFF/SHOW/RESET\r\n"
    );
}

void Repl::process_numbered_line(char* input) {
    std::int32_t line_number = 0;
    char* body = nullptr;
        if(program_.source_mode()==ProgramSourceMode::Structured) {
            platform::put_string("?STRUCTURED PROGRAM - USE EDITOR\r\n");return;
        }
        if (!parse_line_number(input, line_number, body)) {
            platform::put_string("?BAD LINE NUMBER\r\n");
            return;
        }

        if (*body == '\0') {
            if (!program_.erase_line(line_number)) print_program_error();
            else program_dirty_ = program_.is_dirty();
            return;
        }

        if (std::strlen(body) >= kMaxProgramLineLength) {
            platform::put_string("?LINE TOO LONG\r\n");
            return;
        }

        if (!program_.set_line(line_number, body)) {
            print_program_error();
        } else {
            program_dirty_ = program_.is_dirty();
        }
        return;
}

void Repl::process_line(char* line) {
    trim_right(line);
    char* input = skip_spaces(line);

    if (*input == '\0') return;

    if (*input >= '0' && *input <= '9') {
        process_numbered_line(input);
        return;
    }

    if (command_equals(input, "LIST")) {
        list_program();
        return;
    }

    if (command_equals(input, "RUN")) {
        run_program();
        return;
    }

    if (command_equals(input, "EDIT")) {
        open_full_screen_editor();
        return;
    }

    if (char* arg = command_argument(input, "PROFILE")) {
        command_profile(arg);
        return;
    }

    if (command_equals(input, "MENU")) {
        show_system_menu();
        return;
    }

    if (command_equals(input, "NEW")) {
        if (program_modified()) {
            const bool proceed = confirm_unsaved_changes();
            leave_menu_screen();
            if (!proceed) return;
        }
        vm_.close_direct_files();
        if (!program_.new_program(ProgramSourceMode::ClassicNumbered)) { print_program_error(); return; }
        vm_.clear_direct_state();
        set_current_filename("UNTITLED", false);
        platform::put_string("OK\r\n");
        return;
    }

    if (command_equals(input, "CLEAR")) {
        vm_.clear_direct_state();
        platform::put_string("OK (DIRECT VARIABLES CLEARED)\r\n");
        return;
    }

    if (command_equals(input, "CLS")) {
        platform::clear_screen();
        return;
    }

    if (command_equals(input, "STANDBY")) {
        if (!storage::firmware_owns_card()) {
            platform::put_string("?EJECT USB STORAGE BEFORE STANDBY\r\n");
            return;
        }
        platform::put_string("STANDBY - PRESS ANY KEY TO WAKE\r\n");
        platform::enter_sleep_mode();
        return;
    }

    for (const char* command : {"FILES", "DIR"}) {
        if (char* arg = command_argument(input, command)) {
            char directory[80] = {};
            if (*arg && !parse_filename_argument(arg, directory, sizeof(directory))) {
                platform::put_string("?BAD DIRECTORY PATH\r\n");
            } else if (!storage::list_directory(directory, command[0] == 'F')) {
                print_storage_error();
            }
            return;
        }
    }

    if (char* arg = command_argument(input, "XRECV")) {
        command_xmodem(arg, true);
        return;
    }
    if (char* arg = command_argument(input, "XSEND")) {
        command_xmodem(arg, false);
        return;
    }
    if (command_equals(input, "YRECV")) {
        command_ymodem(nullptr, true);
        return;
    }
    if (char* arg = command_argument(input, "YSEND")) {
        command_ymodem(arg, false);
        return;
    }
    if (char* arg = command_argument(input, "LOAD")) {
        char filename[80] = {};
        if (!parse_filename_argument(arg, filename, sizeof(filename))) {
            platform::put_string("?FILENAME REQUIRED\r\n");
            return;
        }

        load_named_program(filename, false);
        return;
    }

    if (char* arg = command_argument(input, "SAVE")) {
        if (command_argument(arg, "IMAGE")) {
            run_direct_line(input);
            return;
        }
        char filename[80] = {};
        const bool has_argument = *skip_spaces(arg) != '\0';
        if (has_argument &&
            !parse_filename_argument(arg, filename, sizeof(filename))) {
            platform::put_string("?FILENAME REQUIRED\r\n");
            return;
        }
        if (!has_argument && !has_current_filename()) {
            platform::put_string("?FILENAME REQUIRED\r\n");
            return;
        }

        const bool saved = has_argument
            ? save_program_as(filename)
            : save_current_program();
        if (!saved) {
            print_storage_error();
            return;
        }

        platform::put_string("SAVED ");
        put_root_path(program_.filename());
        platform::put_string("\r\n");
        return;
    }

    if (char* arg = command_argument(input, "SD")) {
        command_sd(arg);
        return;
    }

    if (char* arg = command_argument(input, "DATETIME")) {
        command_datetime(arg);
        return;
    }

    if (char* arg = command_argument(input, "DATE")) {
        command_date(arg);
        return;
    }

    if (char* arg = command_argument(input, "TIME")) {
        command_time(arg);
        return;
    }

    if (command_equals(input, "SCREENSHOT")) {
        if (!storage::save_screenshot("SCREEN")) {
            print_storage_error();
            return;
        }
        platform::put_string("SAVED SCREEN.BMP\r\n");
        return;
    }

    if (char* arg = command_argument(input, "SCREENSHOT")) {
        char filename[80] = {};
        if (!parse_filename_argument(arg, filename, sizeof(filename))) {
            platform::put_string("?FILENAME REQUIRED\r\n");
            return;
        }

        if (!storage::save_screenshot(filename)) {
            print_storage_error();
            return;
        }

        platform::put_string("SAVED ");
        put_root_path(filename);
        platform::put_string(".BMP\r\n");
        return;
    }

    if (char* arg = command_argument(input, "SERIAL")) {
        if (*arg == '\0') {
            platform::put_string(
                "SERIAL: USB CDC + UART0 115200 8N1\r\n"
                "SERIAL ON   = LCD + SERIAL\r\n"
                "SERIAL OFF  = LCD ONLY\r\n"
                "SERIAL ONLY = SERIAL ONLY\r\n"
                "MODE: "
            );
            platform::put_string(console_name(settings_.console_mode));
            platform::put_string("\r\n");
            return;
        }

        if (command_equals(arg, "ON") ||
            command_equals(arg, "BOTH")) {
            settings_.console_mode = platform::ConsoleMode::Both;
        } else if (command_equals(arg, "OFF")) {
            settings_.console_mode = platform::ConsoleMode::Lcd;
        } else if (command_equals(arg, "ONLY")) {
            settings_.console_mode = platform::ConsoleMode::Serial;
        } else {
            platform::put_string("?SERIAL ON/OFF/ONLY\r\n");
            return;
        }

        platform::set_console_mode(settings_.console_mode);
        save_settings();
        platform::put_string("CONSOLE: ");
        platform::put_string(console_name(settings_.console_mode));
        platform::put_string("\r\n");
        return;
    }

    if (char* arg = command_argument(input, "CONSOLE")) {
        if (command_equals(arg, "LCD")) {
            settings_.console_mode = platform::ConsoleMode::Lcd;
        } else if (command_equals(arg, "BOTH")) {
            settings_.console_mode = platform::ConsoleMode::Both;
        } else if (command_equals(arg, "SERIAL")) {
            settings_.console_mode = platform::ConsoleMode::Serial;
        } else {
            platform::put_string("?CONSOLE LCD/BOTH/SERIAL\r\n");
            return;
        }

        platform::set_console_mode(settings_.console_mode);
        save_settings();
        platform::put_string("CONSOLE: ");
        platform::put_string(console_name(settings_.console_mode));
        platform::put_string("\r\n");
        return;
    }

    if (command_equals(input, "INFO")) { command_info(); return; }
    if (command_equals(input, "LASTERROR")) { command_last_error(); return; }
    if (command_equals(input, "DIAGNOSTICS")) { menu_system_info(true); return; }
    if (command_equals(input, "HELP")) {
        platform::put_string("HOME (SHIFT+TAB) - system menu\r\n");
        platform::put_string("F1-F10 - configured quick LOAD/RUN (empty prompt)\r\n");
        platform::put_string("New BASIC prompt: English; CTRL+SPACE toggles Kana Kanji\r\n");
        platform::put_string("CTRL+SPACE: English->Kana Kanji / Kana->English (Editor/string INPUT)\r\n");
        platform::put_string("System / Input Settings: Editor, Program Input, Dictionary\r\n");
        platform::put_string("Editor: HOME/ALT+C menu; CTRL+A line start; END line end\r\n");
        platform::put_string("Dictionary M standard / L additional; okuri word candidates\r\n");
        platform::put_string("Files HOME/TAB/ALT+C: menu; Go to Root / Go to Parent\r\n");
        platform::put_string("Ctrl+Space: English/Kana Kanji in Editor, string INPUT and prompt\r\n");
        platform::put_string("Editor F1 SAVE; PicoCalc F6-F10 = SHIFT+F1-F5\r\n");
        platform::put_string("Kana: ENTER commit, SPACE Kanji/next (Kana Kanji); ESC back/cancel\r\n");
        platform::put_string("String INPUT idle: F1 EN/KANA, F6 HIRA/KATA; temporary footer\r\n");
        platform::put_string("INPUT footer also visible after graphics; restored on every exit\r\n");
        platform::put_string("Dictionary: block-checked lookup; explicit full check / ESC\r\n");
        platform::put_string("Candidates: Shift+Up/Down page; arrows select; Enter confirm; Esc reading\r\n");
        platform::put_string("Preedit: F1 HIRA F2 KATA F3 H-KANA F4 F-ALPHA F5 H-ALPHA\r\n");
        platform::put_string("ALT+S - automatic BMP screenshot\r\n");
        platform::put_string("ALT+E - Editor (empty prompt)\r\n");
        platform::put_string("ALT+R - Run current program (empty prompt)\r\n");
        platform::put_string("ALT+C - Control Center (empty prompt)\r\n");
        platform::put_string("Control Center: TAB, HOME, ALT+C return/close; text-input TAB stays unchanged\r\n");
        platform::put_string("Execution Engine: Control Center > Program > Execution Engine: VM / Native\r\n");
        platform::put_string("Native: compiled kernels and shared VM services in one RUN\r\n");
        platform::put_string("ALT+, / ALT+. - LCD brightness down/up\r\n");
        platform::put_string("ALT+SPACE - keyboard backlight cycle\r\n");
        platform::put_string("POWER or ALT+P - standby / any key wake\r\n");
        platform::put_string("LIST / NEW / RUN / EDIT / CLS / MENU / STANDBY\r\n");
        platform::put_string("PAUSE - wait for a key / INKEY - poll key code\r\n");
        platform::put_string("FILES - list BASIC programs\r\n");
        platform::put_string("DIR   - list SD card files\r\n");
        platform::put_string("LOAD HELLO - load BASIC program (REPL)\r\n");
        platform::put_string("SAVE - save current BASIC program (REPL)\r\n");
        platform::put_string("SAVE TEST - save as TEST.BAS\r\n");
        platform::put_string("NEW / LOAD / quick keys / Files: S Save, D Discard, ESC Cancel\r\n");
        platform::put_string("INFO - current system snapshot (REPL)\r\n");
        platform::put_string("LASTERROR - recorded Compile / Runtime / Direct error (REPL)\r\n");
        platform::put_string("DATE$() / TIME$() - read configured RTC / software clock\r\n");
        platform::put_string("TRIM$ / LTRIM$ / RTRIM$ / REPLACE$ / SPACE$ - string functions\r\n");
        platform::put_string("LOADIMAGE file$[,x,y] - load 24-bit BMP (BASIC)\r\n");
        platform::put_string("SAVEIMAGE file$[,x1,y1,x2,y2] - save BMP (BASIC)\r\n");
        platform::put_string("SAVE IMAGE - compatibility; use SAVEIMAGE in new programs\r\n");
        platform::put_string("XRECV \"FILE\" / XSEND \"FILE\" - XMODEM CRC\r\n");
        platform::put_string("YRECV / YSEND \"FILE\" - YMODEM exact size\r\n");
        platform::put_string("Files: Show Directory > BMP > MENU > Preview BMP; UF2 > Update CPB\r\n");
        platform::put_string("CPB update: Cancel/Check UF2 > 3 check bars > Cancel/Update CPB. Cancel is default twice.\r\n");
        platform::put_string("ESC cancels checking. After Update: WRITE/VERIFY bars, no cancel, then restart.\r\n");
        platform::put_string("SD [STATUS|REMOUNT]\r\n");
        platform::put_string("DATE [YYYY-MM-DD]\r\n");
        platform::put_string("TIME [HH:MM:SS]\r\n");
        platform::put_string("DATETIME [YYYYMMDDHHMMSS]\r\n");
        platform::put_string("SCREENSHOT [name] - save LCD as BMP\r\n");
        platform::put_string("SERIAL [ON|OFF|ONLY]\r\n");
        platform::put_string("CONSOLE LCD|BOTH|SERIAL\r\n");
        platform::put_string("Bluetooth Keyboard: Control Center -> Bluetooth\r\n");
        platform::put_string("Files MENU -> Bluetooth Files: saved-file OPP send / receive, 32MiB\r\n");
        platform::put_string("Bluetooth receive: 5-minute wait; transfer success includes OBEX session close\r\n");
        platform::put_string("ASCII names; Cancel-default confirmations; keyboard disconnect by consent\r\n");
        platform::put_string("CLEAR - clear direct-mode variables\r\n");
        platform::put_string("PROFILE [ON|OFF|TIME|SHOW|RESET] - VM profiling (REPL)\r\n");
        platform::put_string("BASIC common: LET, PRINT, INPUT, DIM, IF, FOR/NEXT, WHILE/WEND, DO/LOOP\r\n");
        platform::put_string("Classic only: GOTO, GOSUB, RETURN, ON ... GOTO/GOSUB\r\n");
        platform::put_string("PRINT USING picture$;value / FORMAT$(number,picture$)\r\n");
        platform::put_string("REDIM / ERASE / LBOUND / UBOUND - array management\r\n");
        platform::put_string("Arrays: declared-size SRAM; numeric total 64 KiB, strings separate 64 KiB\r\n");
        platform::put_string("Stored BASIC: CONST / OPTION EXPLICIT / scalar DIM\r\n");
        platform::put_string("OPEN file$ FOR INPUT|OUTPUT|APPEND AS #1 (handles 1-4)\r\n");
        platform::put_string("CLOSE [#n] / PRINT #n,values / INPUT #n,variables\r\n");
        platform::put_string("LINE INPUT #n,string$ / EOF(n) - -1 at end, else 0\r\n");
        platform::put_string("Types: A Single, A# Double, A% Integer, A$ String\r\n");
        platform::put_string("Literals: 1.25# Double, 16777217% Integer; CDBL / CSNG / CINT\r\n");
        platform::put_string("Structured only: block IF/ELSEIF/ELSE/END IF, FUNCTION, GLOBAL, LOCAL\r\n");
        platform::put_string("Structured only: SELECT CASE/CASE/CASE ELSE/END SELECT, EXIT FOR/DO\r\n");
        platform::put_string("Stored BASIC common: DATA/READ/RESTORE; Direct mode unsupported\r\n");
        platform::put_string("Graphics: SCREEN, CLS, COLOR/HSV, PSET, LINE, BOX, CIRCLE, PAINT, FLUSH\r\n");
        platform::put_string("PCG: GDEF, GPALETTE, GLOCATE, GPRINT; I2C: SCAN, I2CREAD, I2CWRITE\r\n");
        platform::put_string("Audio: BEEP, PLAY, WAVPLAY, WAVPAUSE, WAVRESUME, WAVSTOP, PLAYING\r\n");
        platform::put_string("Other: END, STOP, SLEEP, REM, RANDOMIZE; keys: INKEY, TIMER\r\n");
        platform::put_string("Math: ABS, INT, VAL, RND, RNDI, SIN/COS/TAN, SQR, ATN, EXP\r\n");
        platform::put_string("Math: LOG/LN, ASIN/ACOS/ATAN2, PI, RAD/DEG, SGN, MIN/MAX/CLAMP\r\n");
        platform::put_string("Errors: ON ERROR GOTO, RESUME, ERR/ERL; Structured TRY/CATCH/END TRY\r\n");
        platform::put_string("Text: SCREENMODE LEGACY/TEXT16; UTF-8 LEN/LEFT$/RIGHT$/MID$/INSTR\r\n");
        platform::put_string("Display: Control Center > Display; separate Runtime/Editor modes\r\n");
        platform::put_string("TEXT16: SD /CPB/FONTS/*.CPF; Japanese font, PSRAM FULL / SRAM LRU\r\n");
        platform::put_string("Editor: UTF-8 edit; SD /CPB/DICT/SKK_M.CPD Kanji; serial UTF-8 input\r\n");
        platform::put_string("String: STR$, LEN, CHR$, ASC, LEFT$/RIGHT$/MID$, INSTR, STRING$, SPC, TAB\r\n");
        platform::put_string("Operators: integer division, shifts, XOR; POINT reads pixel color\r\n");
        platform::put_string("Errors: type, row/line, source; EDIT opens unchanged error row\r\n");
        platform::put_string("Structured Editor: Enter indents 4 spaces; typed closers align on Enter\r\n");
        platform::put_string("DIAGNOSTICS - Last Error / system snapshot; R refresh, S USB Serial\r\n");
        return;
    }

    run_direct_line(input);
}

void Repl::run_direct_line(const char* line) {
    if (!line || !*line) return;

    CompileWorkspaceLease workspace(active_compiled_, workspace_busy_);
    if (!workspace) {
        platform::put_string(
            workspace.allocation_failed()
                ? "?OUT OF MEMORY\r\n"
                : "?BASIC BUSY\r\n");
        return;
    }

    CompiledProgram& compiled = workspace.program();
    const CompileResult cr =
        compiler_.compile_direct(line, compiled);

    if (!cr.ok) {
        vm_.close_direct_files();
        last_error_.capture(ErrorPhase::Compile, cr.message, program_, current_filename_, 0,
                            platform::monotonic_millis(), line);
        compile_error_location_ = 0;
        platform::put_char('?');
        platform::put_string(cr.message);
        platform::put_string("\r\n");
        print_error_context();
        return;
    }

    runtime_screen::PreserveOutput screen_output;
    const VmResult vr = vm_.run_direct(compiled);
    capture_runtime_error(vr, line);
    handle_runtime_result(vr);
    if (!vr.ok) {
        ensure_body_cursor();
        platform::put_char('?');
        platform::put_string(vr.message);
        platform::put_string("\r\n");
        if(vr.function_name[0]) {
            platform::put_string("IN FUNCTION ");platform::put_string(vr.function_name);
            char location[64];std::snprintf(location,sizeof(location),"\r\nCALLED FROM ROW %ld (DEPTH %u)\r\n",
                static_cast<long>(vr.call_source_row),vr.call_depth);
            platform::put_string(location);
        }
        if (!vr.interrupted) print_error_context();
    }
}

void Repl::capture_runtime_error(const VmResult& result, const char* direct_text) {
    if (result.ok || result.interrupted) return;
    const auto location = program_.source_mode() == ProgramSourceMode::Structured
        ? result.source_row : result.source_line;
    last_error_.capture(ErrorPhase::Runtime, *result.detail ? result.detail : result.message,
                        program_, current_filename_, location, platform::monotonic_millis(), direct_text);
    last_error_.pc = result.pc;
    std::snprintf(last_error_.function, sizeof(last_error_.function), "%s", result.function_name);
    last_error_.call_depth = result.call_depth;
    last_error_.trace_count = result.trace_count;
    last_error_.trace_truncated = result.trace_truncated;
    std::copy(std::begin(result.trace), std::end(result.trace), std::begin(last_error_.trace));
}

void Repl::print_error_context() const {
    if (!last_error_.valid) return;
    platform::put_string(last_error_.type_name());
    char text[64] = {};
    if (!last_error_.direct && last_error_.location > 0) {
        std::snprintf(text, sizeof(text), " - %s %ld", last_error_.mode == ProgramSourceMode::Structured
                      ? "Row" : "Line", static_cast<long>(last_error_.location));
        platform::put_string(text);
    }
    platform::put_string("\r\n");
    if (last_error_.source_available) {
        platform::put_string(last_error_.source);
        platform::put_string(last_error_.source_truncated ? "... [source truncated]\r\n" : "\r\n");
    }
    if (last_error_.can_edit(program_, current_filename_))
        platform::put_string("EDIT: OPEN AT ERROR (unchanged source)\r\n");
    platform::put_string("DIAGNOSTICS: LAST ERROR / S SEND TO USB SERIAL\r\n");
}

void Repl::run_autorun() {
    if (!storage::available()) return;
    if (!storage::program_exists("AUTORUN")) return;

    platform::put_string("[AUTORUN] AUTORUN.BAS\r\n");

    if (!storage::load_program("AUTORUN", program_)) {
        print_storage_error();
        return;
    }

    set_current_filename("AUTORUN.BAS", false);
    run_program();
}

void Repl::run_program() {
    vm_.close_direct_files();
    compile_error_location_ = 0;
    // Keep the previous RUN visible through the prompt; apply the configured
    // runtime mode only when starting another RUN.
    if (runtime_screen::current != runtime_screen::default_mode)
        (void)runtime_screen::set(runtime_screen::default_mode);
    // Text output keeps the footer. Graphics APIs release it when needed.
    platform::put_string("RUN...\r\n");
    CompileWorkspaceLease workspace(active_compiled_, workspace_busy_);
    if (!workspace) {
        platform::put_string(
            workspace.allocation_failed()
                ? "?OUT OF MEMORY\r\n"
                : "?BASIC BUSY\r\n");
        return;
    }

    CompiledProgram& compiled = workspace.program();
    const std::uint64_t source_revision = program_.revision();
    const bool cache_hit =
        compiled_cache_.restore(source_revision, compiled,program_.source_mode());

    CompileResult cr;
    if (cache_hit) {
        cr.ok = true;
    } else {
        cr = compiler_.compile(program_, compiled);
        if (cr.ok) {
            // Cache failure is non-fatal; execution always uses the SRAM
            // workspace and never fetches VM opcodes directly from PSRAM.
            (void)compiled_cache_.store(source_revision, compiled);
        }
    }

    if (!cr.ok) {
        compile_error_revision_ = source_revision;
        compile_error_mode_ = cr.source_mode;
        compile_error_location_ = cr.source_mode == ProgramSourceMode::Structured
            ? cr.row : cr.line;
        char message[160] = {};
        if(cr.source_mode==ProgramSourceMode::Structured && cr.row>0) {
            std::snprintf(message,sizeof(message),"?%s AT ROW %ld\r\n",
                          cr.message,static_cast<long>(cr.row));
        } else if (cr.line > 0) {
            std::snprintf(
                message,
                sizeof(message),
                "?%s IN %ld\r\n",
                cr.message,
                static_cast<long>(cr.line)
            );
        } else {
            std::snprintf(
                message,
                sizeof(message),
                "?%s\r\n",
                cr.message
            );
        }
        platform::set_function_key_bar_enabled(true);
        render_function_keys();
        ensure_body_cursor();
        platform::put_string(message);
        last_error_.capture(ErrorPhase::Compile, cr.message, program_, current_filename_,
                            compile_error_location_, platform::monotonic_millis());
        if (compile_error_location_ > 0) platform::put_string("EDIT: OPEN AT COMPILE ERROR\r\n");
        print_error_context();
        return;
    }

    const std::uint32_t run_start_ms = platform::monotonic_millis();
    runtime_screen::PreserveOutput screen_output;
    vm_.set_execution_engine(settings_.execution_engine);
    const VmResult vr = vm_.run(compiled);
    capture_runtime_error(vr);
    handle_runtime_result(vr);
    const std::uint32_t run_end_ms = platform::monotonic_millis();
    const auto& engine=vm_.engine_report();
    // The same execution-only interval for both engines; generation is separate.
    const std::uint32_t elapsed_ms=static_cast<std::uint32_t>(engine.execute_us/1000u);
    (void)run_start_ms;(void)run_end_ms;
    last_run_ms_ = elapsed_ms;

    platform::set_function_key_bar_enabled(true);
    render_status();
    render_function_keys();
    ensure_body_cursor();
    if (platform::cursor_column() != 0) platform::put_string("\r\n");

    if (!vr.ok) {
        platform::put_char('?');
        platform::put_string(vr.message);
        platform::put_string("\r\n");
        if(vr.function_name[0]) {
            platform::put_string("IN FUNCTION ");platform::put_string(vr.function_name);
            char location[64];std::snprintf(location,sizeof(location),"\r\nCALLED FROM ROW %ld (DEPTH %u)\r\n",
                static_cast<long>(vr.call_source_row),vr.call_depth);
            platform::put_string(location);
        }
        if (!vr.interrupted) print_error_context();
    }

    const std::uint32_t minutes = elapsed_ms / 60000u;
    const std::uint32_t seconds = (elapsed_ms / 1000u) % 60u;
    const std::uint32_t millis = elapsed_ms % 1000u;

    char timing[64] = {};
    std::snprintf(
        timing,
        sizeof(timing),
        "[RUN] %lum %lu.%03lus\r\n",
        static_cast<unsigned long>(minutes),
        static_cast<unsigned long>(seconds),
        static_cast<unsigned long>(millis)
    );
    platform::put_string(timing);
    if(settings_.execution_engine==ExecutionEngine::Native) {
        char engine_text[192];
        std::snprintf(engine_text,sizeof(engine_text),
            "Engine: %s%s%s\r\n[Native compile] %lu.%03lu ms  Code: %lu bytes\r\n",
            engine.actual==ExecutionEngine::Native?(engine.vm_ops?"Hybrid":"Native"):"VM",
            engine.fallback?" - ":"",engine.fallback?engine.fallback:"",
            static_cast<unsigned long>(engine.compile_us/1000u),
            static_cast<unsigned long>(engine.compile_us%1000u),
            static_cast<unsigned long>(engine.code_bytes));
        platform::put_string(engine_text);
        if(engine.code_bytes) {
            std::snprintf(engine_text,sizeof(engine_text),
                "[IL] Native %llu  Helper %llu  VM %llu\r\nCompiled %lu IL%s%s\r\n",
                static_cast<unsigned long long>(engine.native_ops),
                static_cast<unsigned long long>(engine.helper_ops),
                static_cast<unsigned long long>(engine.vm_ops),
                static_cast<unsigned long>(engine.compiled_ops),
                engine.partial?" (partial)":"",
                engine.reclaimed?" (SRAM reclaimed)":"");
            platform::put_string(engine_text);
        }
    } else platform::put_string("Engine: VM\r\n");
}

int Repl::function_key_index(int key) {
    if (key >= 0x81 && key <= 0x89) {
        return key - 0x81;
    }
    if (key == 0x90) {
        return 9;
    }
    return -1;
}

void Repl::assign_quick_key(
    int index,
    const char* filename,
    bool run
) {
    if (index < 0 || index >= kQuickKeyCount) return;

    std::snprintf(
        settings_.quick[index].filename,
        sizeof(settings_.quick[index].filename),
        "%s",
        filename ? filename : ""
    );
    settings_.quick[index].run = run;
    save_settings();
    render_function_keys();
}

void Repl::handle_quick_key(int key) {
    const int index = function_key_index(key);
    if (index < 0) return;

    platform::put_string("\r\n");

    const QuickKey& quick = settings_.quick[index];
    if (quick.filename[0] == '\0') {
        char message[48] = {};
        std::snprintf(
            message,
            sizeof(message),
            "F%d: NOT ASSIGNED (HOME -> QUICK LOAD KEYS)\r\n",
            index + 1
        );
        platform::put_string(message);
        return;
    }

    char message[32] = {};
    std::snprintf(
        message,
        sizeof(message),
        "F%d: %s ",
        index + 1,
        quick.run ? "RUN" : "LOAD"
    );
    platform::put_string(message);
    put_root_path(quick.filename);
    platform::put_string("\r\n");
    load_named_program(quick.filename, quick.run);
}

void Repl::draw_menu_header(
    const char* title,
    const char* help
) {
    if(menu_window::active()) { menu_window::header(title,help);return; }
    // MENU loops call this function on every key press.  Clearing the whole
    // LCD here made even a one-line cursor move flash the complete screen.
    // Cache the current screen identity and only rebuild the screen when the
    // title/help, status-bar mode, or theme actually changes.
    static bool valid = false;
    static bool cached_status_enabled = false;
    static std::uint8_t cached_theme = 0xff;
    static char cached_title[64] = {};
    static char cached_help[128] = {};

    // Internal invalidation hook used after text-entry screens or when leaving
    // the control center.
    if (!title && !help) {
        valid = false;
        return;
    }

    const char* actual_title = title ? title : "SYSTEM MENU";
    const char* actual_help = help ? help : "";

    const bool same_screen =
        valid &&
        cached_status_enabled == settings_.status_enabled &&
        cached_theme == settings_.theme &&
        std::strcmp(cached_title, actual_title) == 0 &&
        std::strcmp(cached_help, actual_help) == 0;

    if (same_screen) {
        return;
    }

    platform::set_function_key_bar_enabled(true);
    platform::clear_lcd_color(0x000000);
    platform::set_status_area_enabled(settings_.status_enabled);
    render_status();
    render_function_keys();

    const int top = settings_.status_enabled ? console_layout::status_rows : 0;
    const std::uint32_t bg = theme_status_bg(settings_.theme);

    menu_window::row(
        top,
        actual_title,
        0xffffff,
        bg
    );
    menu_window::row(
        top + 1,
        actual_help,
        0xa0a0a0,
        0x000000
    );

    std::snprintf(cached_title, sizeof(cached_title), "%s", actual_title);
    std::snprintf(cached_help, sizeof(cached_help), "%s", actual_help);
    cached_status_enabled = settings_.status_enabled;
    cached_theme = settings_.theme;
    valid = true;
}

void Repl::draw_menu_option(
    int row,
    const char* text,
    bool selected
) {
    menu_window::row(
        row,
        text ? text : "",
        selected ? 0xffffff : 0x00ff80,
        selected ? theme_selected_bg(settings_.theme) : menu_window::active()?0x102030:0x000000,selected
    );
}

void Repl::draw_file_option(int row,const storage::DirectoryEntry* entry,bool selected,
                            bool show_size,const char* empty) {
    const std::size_t columns=menu_window::active()?menu_window::columns:53;
    char text[54]={};file_list::format_row(entry,show_size,text,sizeof(text),columns,empty);
    const bool directory=entry&&entry->directory;
    menu_window::row(row,text,
        selected?0xffffff:directory?theme_status_fg(settings_.theme):0x00ff80,
        selected?theme_selected_bg(settings_.theme):directory?theme_status_bg(settings_.theme):menu_window::active()?0x102030:0x000000,selected);
}

void Repl::draw_menu_message(int row, const char* text) {
    menu_window::row(
        row,
        text ? text : "",
        0xffff80,
        menu_window::active()?0x102030:0x000000
    );
}

void Repl::leave_menu_screen() {
    if(menu_window::active()) { menu_window::header(nullptr,nullptr);return; }
    draw_menu_header(nullptr, nullptr);
    platform::set_function_key_bar_enabled(true);
    platform::clear_lcd();
    platform::set_status_area_enabled(settings_.status_enabled);
    render_status();
    render_function_keys();
    platform::set_cursor_position(
        0,
        settings_.status_enabled ? console_layout::status_rows : 0
    );
}

bool Repl::choose_quick_mode(bool& run) {
    menu_window::Lease dialog;
    int selected = run ? 1 : 0;

    input_hotkeys::EventOwner quick_owner;
    while (true) {
        draw_menu_header(
            "QUICK KEY ACTION",
            "UP/DOWN SELECT  ENTER OK  ESC CANCEL"
        );

        const int top = settings_.status_enabled ? console_layout::status_rows : 0;
        draw_menu_option(top + 4, "LOAD ONLY", selected == 0);
        draw_menu_option(top + 5, "LOAD & RUN", selected == 1);

        const int key = menu_window::get_char();
        if(key<0 || quick_owner.begin(key,platform::last_key_repeat())) continue;
        if (key == kKeyUp || key == kKeyDown) {
            selected = 1 - selected;
        } else if (key_is_enter(key)) {
            run = selected == 1;
            quick_owner.consume(key);return true;
        } else if (key == kKeyEscape || key == 0x1b) {
            quick_owner.consume(key);return false;
        }
    }
}

bool Repl::pick_program_file(char* output, std::size_t capacity) {
    return pick_path_file(output, capacity, "SELECT BASIC FILE", true);
}

bool Repl::pick_transfer_file(char* output, std::size_t capacity, const char* title) {
    return pick_path_file(output, capacity, title, false);
}


bool Repl::pick_path_file(char* output, std::size_t capacity,
                          const char* title, bool programs_only) {
    menu_window::Lease dialog(false,false);
    if (!output || capacity == 0) return false;
    output[0] = '\0';
    char directory[80] = {};
    std::size_t batch = 0, count = 0;
    bool more = false, refresh = true;
    menu_scroll::State scroll;
    constexpr int visible = 25;
    input_hotkeys::EventOwner picker_owner;
    while (true) {
        auto& entries = menu_file_scratch.entries;
        if (refresh) {
            count = storage::collect_directory_entries(directory, programs_only,
                entries, kMenuFileCount, batch, &more);
            sort_directory_entries(entries, count);
            refresh = false;
        }
        menu_scroll::normalize(scroll, static_cast<int>(count), visible);
        draw_menu_header(title, "ENTER OPEN/USE  ESC PARENT/BACK  HOME ROOT");
        const int first = (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
        char row[96] = {};
        file_paths::compact_root_path(directory,menu_window::columns,
            file_paths::CompactPathPolicy::FullName,row,sizeof(row),true);
        draw_menu_message(first - 1, row);
        for (int r = 0; r < visible; ++r) {
            const int index = scroll.offset + r;
            const auto* entry=index<static_cast<int>(count)?&entries[index]:nullptr;
            const char* empty=r==0?(std::strcmp(storage::last_error(),"OK")
                ?storage::last_error():"(EMPTY DIRECTORY)"):nullptr;
            draw_file_option(first+r,entry,index==scroll.selected&&count!=0,false,empty);
        }
        std::snprintf(row, sizeof(row), "Batch %u  %u items%s  F refresh",
                      static_cast<unsigned>(batch / kMenuFileCount + 1u),
                      static_cast<unsigned>(count), more ? " +" : "");
        draw_menu_message(first + visible, row);
        draw_menu_message(first + visible + 1, "UP/DN + SHIFT: scroll; at edge: next batch");
        const int key = menu_window::get_char();
        if(key<0 || picker_owner.begin(key,platform::last_key_repeat())) continue;
        if (key == kKeyHome) {
            picker_owner.consume(key);
            directory[0] = '\0'; batch = 0; scroll = {}; refresh = true; continue;
        }
        if (key == kKeyEscape || key == 0x1b || key == 8 || key == 127) {
            picker_owner.consume(key);
            if (!*directory) return false;
            (void)file_paths::parent(directory, directory, sizeof(directory));
            batch = 0; scroll = {}; refresh = true; continue;
        }
        if (key == 'f' || key == 'F') { picker_owner.consume(key);batch = 0; scroll = {}; refresh = true; continue; }
        if (key == kKeyDown && more && count && scroll.selected == static_cast<int>(count - 1u)) {
            batch += count; scroll = {}; refresh = true; continue;
        }
        if (key == kKeyUp && batch && scroll.selected == 0) {
            batch = batch >= kMenuFileCount ? batch - kMenuFileCount : 0;
            scroll.selected = static_cast<int>(kMenuFileCount - 1u);
            refresh = true; continue;
        }
        if (handle_menu_scroll_key(key, scroll, static_cast<int>(count), visible)) continue;
        if (!key_is_enter(key) || count == 0) continue;
        picker_owner.consume(key);
        char full[80] = {};
        if (!file_paths::join(directory, entries[scroll.selected].name, full, sizeof(full))) continue;
        if (entries[scroll.selected].directory) {
            std::memcpy(directory, full, std::strlen(full) + 1u);
            batch = 0; scroll = {}; refresh = true; continue;
        }
        if (std::strlen(full) >= capacity) return false;
        std::memcpy(output, full, std::strlen(full) + 1u);
        return true;
    }
}

bool Repl::menu_files() {
    menu_window::Suspend windows;
    runtime_screen::MenuLease screen_lease;
    enum class Mode { Programs, Directory };
    Mode mode = Mode::Programs;
    constexpr int visible = 22;
    menu_scroll::State scroll;
    // The browser directory is not the process/HTTP working directory. All
    // persisted names, Quick Keys and current-file saves are root-relative.
    static char directory[80] = {};
    char restore_selection[80] = {};
    char playing_name[80] = {};
    files_input::PlaybackInput playback_input;
    input_hotkeys::EventOwner browser_owner;
    popup_menu::Menu popup;
    popup_menu::Item popup_items[popup_menu::Menu::max_items] = {};
    bool popup_redraw = false;
    bool preview_paused = false;
    char info_path[80] = {};
    storage::DirectoryEntry inline_info;
    bool info_visible = false, scan_ok = true, refresh = true, more = false;
    std::size_t count = 0, batch = 0;
    bool redraw = true, playback_redraw = true;
    auto stop_preview = [&]() {
        if (*playing_name) platform::audio_stop();
        playing_name[0] = '\0';
        preview_paused = false;
        playback_redraw = true;
    };
    auto show_error = [&](const char* title, const char* message) {
        menu_window::Lease dialog;
        draw_menu_header(title, "PRESS ANY KEY");
        const int top = settings_.status_enabled ? console_layout::status_rows : 0;
        draw_menu_message(top + 5, message ? message : "FILE OPERATION FAILED");
        int key = -1;
        do { key = menu_window::get_char(); }
        while (browser_owner.begin(key, platform::last_key_repeat()));
        browser_owner.consume(key);
        draw_menu_header(nullptr, nullptr);
    };
    auto confirm_delete = [&](const char* name, bool is_directory, std::uint32_t size) {
        menu_window::Lease dialog;
        int selected = 0;
        while (true) {
            draw_menu_header(is_directory ? "DELETE EMPTY DIRECTORY?" : "DELETE FILE?",
                             "UP/DOWN SELECT  ENTER OK  ESC CANCEL");
            const int top = settings_.status_enabled ? console_layout::status_rows : 0;
            char row[54] = {};
            char path[file_paths::display_capacity]={};
            file_paths::format_root_path(name,path,sizeof(path));
            std::snprintf(row,sizeof(row),"%.53s",path);
            draw_menu_message(top+4,row);
            draw_menu_message(top+5,std::strlen(path)>53?path+53:"");
            if (is_directory) std::snprintf(row,sizeof(row),"Only empty directories can be deleted");
            else std::snprintf(row,sizeof(row),"%lu bytes",static_cast<unsigned long>(size));
            draw_menu_message(top+6,row);
            draw_menu_option(top + 7, "Cancel", selected == 0);
            draw_menu_option(top + 8, "Delete", selected == 1);
            const int key = menu_window::get_char();
            if (browser_owner.begin(key, platform::last_key_repeat())) continue;
            if (platform::last_key_repeat() && key_is_enter(key)) continue;
            if (key == kKeyUp || key == kKeyDown) selected = 1 - selected;
            else if (key_is_enter(key)) { browser_owner.consume(key); return selected == 1; }
            else if (key == kKeyEscape || key == 0x1b) { browser_owner.consume(key); return false; }
        }
    };
    auto reset_view = [&]() {
        batch = 0; scroll = {}; info_visible = false; refresh = true;
    };
    auto refresh_view = [&](const char* selected = nullptr) {
        if (selected) std::snprintf(restore_selection, sizeof(restore_selection), "%s", selected);
        else if (count) std::snprintf(restore_selection, sizeof(restore_selection), "%s",
                                    menu_file_scratch.entries[scroll.selected].name);
        info_visible = false; refresh = true;
    };
    auto open_popup = [&](int activating_key) {
        files_popup::Context state;
        state.selected = count != 0;
        if (state.selected) {
            const auto& selected = menu_file_scratch.entries[scroll.selected];
            state.directory = selected.directory;
            state.basic = !selected.directory && audio::has_extension_ci(selected.name, ".BAS");
            state.audio = !selected.directory && audio::playable_audio_filename(selected.name);
            state.bmp = !selected.directory && audio::has_extension_ci(selected.name, ".BMP");
            state.uf2 = !selected.directory && audio::has_extension_ci(selected.name, ".UF2");
        }
        state.storage_available = storage::owner() == storage::Owner::Firmware &&
                                  storage::available() && !storage::busy();
        state.preview = *playing_name != 0; state.paused = preview_paused;
        state.programs = mode == Mode::Programs; state.at_root = !*directory;
        const auto item_count = files_popup::catalog(popup_items, state);
        const auto initial=state.selected && state.storage_available ?
            (state.bmp?files_popup::Action::PreviewImage:state.uf2?files_popup::Action::UpdateFirmware:
             (state.directory || state.basic)?files_popup::Action::Open:files_popup::Action::Return):files_popup::Action::Return;
        const bool opened = popup.open({16, 56, 288, 224}, "FILES MENU", popup_items, item_count,
            false, static_cast<int>(initial));
        if (opened) {
            popup.set_footer("UP/DN ENTER ESC/HOME/TAB/ALT+C BACK");
            if (activating_key >= 0)
                popup.claim({activating_key, platform::shift_held(), platform::last_key_repeat()});
            popup_redraw = true;
        }
    };
    while (true) {
        if (*playing_name && !platform::audio_diagnostics().file_active) {
            playing_name[0] = '\0'; preview_paused = false; playback_redraw = true;
            // Update capability labels after natural EOF without storage IO.
            if (popup.is_open()) {
                const int selected = popup.selected_id();
                open_popup(-1); (void)popup.select_id(selected);
            }
        }
        auto& entries = menu_file_scratch.entries;
        if (refresh) {
            count = storage::collect_directory_entries(directory, mode == Mode::Programs,
                entries, kMenuFileCount, batch, &more);
            sort_directory_entries(entries, count);
            scan_ok = std::strcmp(storage::last_error(), "OK") == 0;
            if (*restore_selection) {
                for (std::size_t i = 0; i < count; ++i)
                    if (file_paths::same(entries[i].name, restore_selection))
                        scroll.selected = static_cast<int>(i);
                restore_selection[0] = '\0';
            }
            refresh = false;
        }
        menu_scroll::normalize(scroll, static_cast<int>(count), visible);
        if (redraw) {
        if(popup.is_open()) { popup.invalidate();popup_redraw=true; }
        draw_menu_header(mode == Mode::Programs ? "FILES [PROGRAMS]" : "FILES [DIRECTORY]",
                         "UP/DN SELECT  SHIFT+UP/DN PAGE  LEFT/RIGHT MODE");
        const int first = (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
        char row[112] = {};
        file_paths::compact_root_path(directory,53,
            file_paths::CompactPathPolicy::FullName,row,sizeof(row),true);
        draw_menu_message(first - 1, row);
        for (int r = 0; r < visible; ++r) {
            const int at = scroll.offset + r;
            const auto* entry=at<static_cast<int>(count)?&entries[at]:nullptr;
            draw_file_option(first+r,entry,count&&at==scroll.selected,true,
                r==0?(scan_ok?"(EMPTY DIRECTORY)":storage::last_error()):nullptr);
        }
        std::snprintf(row, sizeof(row), "Batch %u  %u items%s  M mkdir  HOME/TAB/ALT+C MENU",
                      static_cast<unsigned>(batch / kMenuFileCount + 1u),
                      static_cast<unsigned>(count), more ? " +" : "");
        draw_menu_message(first + visible, row);
        draw_menu_message(first + visible + 1, "ENTER OPEN/LOAD  R RUN  E EDIT  N RENAME");
        draw_menu_message(first + visible + 2, "DEL DELETE  I INFO  S SYSTEM  F REFRESH  P PLAY/STOP");
        draw_menu_message(first + visible + 3, "ESC STOP/PARENT/BACK  SPACE PAUSE/RESUME");
        if (info_visible) {
            char path[file_paths::display_capacity]={};
            file_paths::format_root_path(info_path,path,sizeof(path));
            std::snprintf(row,sizeof(row),"%.53s",path);
            draw_menu_message(first+visible+4,row);
            draw_menu_message(first+visible+5,std::strlen(path)>53?path+53:"");
            std::snprintf(row, sizeof(row), "%s  %lu bytes",
                          inline_info.directory ? "DIRECTORY" : "FILE",
                          static_cast<unsigned long>(inline_info.size));
            draw_menu_message(first + visible + 6, row);
        } else {
            draw_menu_message(first + visible + 4, "");
            if (count) {
                const auto& selected = entries[scroll.selected];
                std::snprintf(row, sizeof(row), "Selected: %.43s", selected.name);
                draw_menu_message(first + visible + 5, row);
                std::snprintf(row, sizeof(row), "%s  %lu bytes", selected.directory ? "Directory" : "File", static_cast<unsigned long>(selected.size));
                draw_menu_message(first + visible + 6, row);
            } else {
                draw_menu_message(first + visible + 5, "");
                draw_menu_message(first + visible + 6, "");
            }
        }
        redraw = false;
        playback_redraw = true;
        }
        if (playback_redraw) {
        char row[112] = {};
        const int first = (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
        char preview_label[80] = {};
        file_paths::compact_root_path(playing_name, 44, file_paths::CompactPathPolicy::FullName,
            preview_label, sizeof(preview_label));
        std::snprintf(row, sizeof(row), "%s%s", *playing_name ? (preview_paused ? "Paused: " : "Playing: ") : "", preview_label);
        draw_menu_message(first + visible + 7, row);
        playback_redraw = false;
        }
        if (popup.is_open() && (popup_redraw || redraw)) {
            popup.render(); popup_redraw = false;
        }
        const int physical_key = menu_window::get_char_timeout(100);
        if (physical_key < 0) continue;
        const bool repeat = platform::last_key_repeat();
        if (browser_owner.begin(physical_key, repeat)) continue;
        // Only the Files browser owns this Tab alias. Dialog text input and
        // Editor/BASIC keep raw Tab; repeat ownership retains the physical key.
        int key = physical_key == '\t' ? kKeyHome : physical_key;
        const bool menu_key = key == kKeyHome || key == input_hotkeys::ControlCenter;
        if (popup.is_open()) {
            // Audio owns the first ESC, even over an open popup. Its repeats
            // cannot cancel the popup or move the browser to its parent.
            if (key == kKeyEscape || key == 0x1b) {
                const auto audio_result = playback_input.handle(key, repeat, *playing_name != 0);
                if (audio_result == files_input::Result::Consumed) continue;
                if (audio_result == files_input::Result::Stop) {
                    browser_owner.consume(physical_key); stop_preview();
                    const int selected = popup.selected_id();
                    open_popup(-1); (void)popup.select_id(selected); continue;
                }
            }
            const auto event = popup.process({key, platform::shift_held(), repeat});
            if (event.changed) popup_redraw = true;
            if (event.kind == popup_menu::ResultKind::Close || event.kind == popup_menu::ResultKind::Back) {
                browser_owner.consume(physical_key); redraw = true; continue;
            }
            if (event.kind != popup_menu::ResultKind::Action) continue;
            browser_owner.consume(physical_key);
            popup.close(); redraw = true;
            key = files_popup::shortcut(static_cast<files_popup::Action>(event.id));
            if (key < 0) continue;
        } else {
            // Keep the common popup's repeat ownership alive after dismissal.
            if (popup.process({key, platform::shift_held(), repeat}).consumed) continue;
            if (menu_key) {
                if (!repeat) { browser_owner.consume(physical_key); open_popup(physical_key); }
                continue;
            }
        }
        const bool batch_change =
            (key == kKeyDown && more && count && scroll.selected == static_cast<int>(count - 1u)) ||
            (key == kKeyUp && batch && scroll.selected == 0);
        const auto result = playback_input.handle(key, repeat, *playing_name != 0,
                                                  batch_change || key == files_popup::root_key);
        if (result == files_input::Result::Consumed) continue;
        if (result == files_input::Result::Stop) { browser_owner.consume(physical_key); stop_preview(); continue; }
        if (result == files_input::Result::TogglePause) {
            browser_owner.consume(physical_key);
            preview_paused = !preview_paused;
            playback_redraw = true;
            if (preview_paused) platform::audio_pause(); else platform::audio_resume();
            continue;
        }
        redraw = true;
        if (key == kKeyLeft || key == kKeyRight) {
            browser_owner.consume(physical_key);
            mode = mode == Mode::Programs ? Mode::Directory : Mode::Programs;
            reset_view(); continue;
        }
        if (key == files_popup::root_key) {
            browser_owner.consume(physical_key);
            directory[0] = '\0'; reset_view(); continue;
        }
        if (key == kKeyEscape || key == 0x1b || key == 8 || key == 127) {
            browser_owner.consume(physical_key);
            if (!*directory) return false;
            std::snprintf(restore_selection, sizeof(restore_selection), "%s", file_paths::basename(directory));
            (void)file_paths::parent(directory, directory, sizeof(directory));
            reset_view(); continue;
        }
        if (key == kKeyDown && more && count && scroll.selected == static_cast<int>(count - 1u)) {
            batch += count; scroll = {}; refresh = true; info_visible = false; continue;
        }
        if (key == kKeyUp && batch && scroll.selected == 0) {
            batch = batch >= kMenuFileCount ? batch - kMenuFileCount : 0;
            scroll.selected = static_cast<int>(kMenuFileCount - 1u);
            refresh = true; info_visible = false; continue;
        }
        if (handle_menu_scroll_key(key, scroll, static_cast<int>(count), visible)) {
            info_visible = false; continue;
        }
        if (key == 's' || key == 'S') {
            browser_owner.consume(physical_key);
            menu_system_info(); draw_menu_header(nullptr, nullptr);
            continue;
        }
        if (key == 'f' || key == 'F') { browser_owner.consume(physical_key); refresh_view(); continue; }
        if (key == 'm' || key == 'M') {
            browser_owner.consume(physical_key);
            char name[80] = {}, path[80] = {};
            if (prompt_text("NEW DIRECTORY (name or /path): ", name, sizeof(name), nullptr, &browser_owner)) {
                if (!file_paths::join(directory, name, path, sizeof(path))) show_error("MKDIR", "BAD OR TOO LONG PATH");
                else if (!storage::create_directory(path)) show_error("MKDIR", storage::last_error());
                else refresh_view(file_paths::basename(path));
            }
            continue;
        }
        if (key == files_popup::shortcut(files_popup::Action::BluetoothReceive)) {
            browser_owner.consume(physical_key);
            if(bluetooth_files_ui::run(true,directory,current_filename_)) refresh_view();
            draw_menu_header(nullptr,nullptr);continue;
        }
        if (!count) continue;
        const auto entry = entries[scroll.selected]; // dialogs may reuse screen/scratch
        char selected_path[80] = {};
        if (!file_paths::join(directory, entry.name, selected_path, sizeof(selected_path))) {
            show_error("FILES", "PATH TOO LONG"); continue;
        }
        if (key == files_popup::shortcut(files_popup::Action::BluetoothSend) && !entry.directory) {
            browser_owner.consume(physical_key);
            bluetooth_files_ui::run(false,selected_path,current_filename_);
            draw_menu_header(nullptr,nullptr);continue;
        }
        if (key == files_popup::shortcut(files_popup::Action::PreviewImage) && !entry.directory) {
            browser_owner.consume(physical_key);stop_preview();
            if(!storage::try_lock()) { show_error("BMP PREVIEW",storage::last_error());continue; }
            char path[96];std::snprintf(path,sizeof(path),"/%s",selected_path);
            FILE* file=std::fopen(path,"rb");
            image_io::BmpInfo image;
            const char* error=file?image_io::inspect_bmp(file,image):"CANNOT OPEN IMAGE FILE";
            if(!error) {
                platform::set_cursor_visible(false);platform::clear_lcd_color(0);
                platform::draw_legacy_text_row(0,"BMP PREVIEW  ESC / BACK: FILES",0xffffff,0x203060);
                platform::draw_legacy_text_row(2,entry.name,0xffff80,0);
                char description[80];std::snprintf(description,sizeof(description),"%lu x %lu  24bit BI_RGB %s  DIB%lu",
                    static_cast<unsigned long>(image.width),static_cast<unsigned long>(image.height),
                    image.top_down?"TOP-DOWN":"BOTTOM-UP",static_cast<unsigned long>(image.dib));
                platform::draw_legacy_text_row(4,description,0xffffff,0);
                const auto old_color=platform::graphics_color();
                error=image_io::preview_bmp(file,0,56,320,256,
                    [](void*,int x,int y,const std::uint8_t* row,int pixels) {
                        for(int i=0;i<pixels;++i) {
                            platform::set_graphics_color((std::uint32_t(row[i*3+2])<<16)|(std::uint32_t(row[i*3+1])<<8)|row[i*3]);
                            platform::graphics_pixel(x+i,y);
                        }
                        platform::graphics_flush();
                    });
                platform::graphics_flush();platform::set_graphics_color(old_color);
            }
            if(file && std::fclose(file)!=0 && !error) error="IMAGE READ ERROR";
            storage::unlock();
            if(error) show_error("BMP PREVIEW",error);
            else while(true) {
                const int back=menu_window::get_char();
                if(back<0 || browser_owner.begin(back,platform::last_key_repeat())) continue;
                if(back==kKeyEscape || back==0x1b || back==8 || back==127) {
                    browser_owner.consume(back);break;
                }
            }
            draw_menu_header(nullptr,nullptr);continue;
        }
        if(key == files_popup::shortcut(files_popup::Action::UpdateFirmware) && !entry.directory) {
            browser_owner.consume(physical_key);stop_preview();
            if(!confirm_unsaved_changes()) continue;
            firmware_update::run(selected_path);draw_menu_header(nullptr,nullptr);continue;
        }
        if (key_is_enter(key) && entry.directory) {
            browser_owner.consume(physical_key);
            std::memcpy(directory, selected_path, std::strlen(selected_path) + 1u);
            reset_view(); continue;
        }
        if ((key == 'p' || key == 'P') && !entry.directory) {
            browser_owner.consume(physical_key);
            if (!audio::playable_audio_filename(entry.name)) {
                show_error("AUDIO", "SELECT A WAV OR MP3 FILE"); continue;
            }
            {
                if (platform::audio_wavplay(selected_path))
                    std::memcpy(playing_name, selected_path, std::strlen(selected_path) + 1u);
                else show_error("AUDIO", platform::audio_last_error());
            }
            info_visible = false; continue;
        }
        const bool basic = !entry.directory && audio::has_extension_ci(entry.name, ".BAS");
        const bool run = key == 'r' || key == 'R';
        const bool edit = key == 'e' || key == 'E';
        if (basic && (key_is_enter(key) || run || edit)) {
            browser_owner.consume(physical_key);
            if (!confirm_unsaved_changes()) continue;
            draw_menu_header("LOADING", "READING PROGRAM");
            draw_menu_message((settings_.status_enabled ? console_layout::status_rows : 0) + 4, selected_path);
            vm_.close_direct_files();
            if (!storage::load_program(selected_path, program_)) {
                show_error("LOAD FAILED", storage::last_error()); continue;
            }
            set_current_filename(program_.filename(), false);
            leave_menu_screen();
            if (edit) open_full_screen_editor();
            else if (run) run_program();
            return true;
        }
        if (key == 'i' || key == 'I') {
            browser_owner.consume(physical_key);
            if (*playing_name) inline_info = entry; // preserve streaming lease
            else if (!storage::root_entry_info(selected_path, inline_info)) {
                show_error("INFO", storage::last_error()); continue;
            }
            std::memcpy(info_path, selected_path, std::strlen(selected_path) + 1u);
            info_visible = true; continue;
        }
        if (key == 'n' || key == 'N') {
            browser_owner.consume(physical_key);
            char new_name[80] = {}, target[80] = {}, normalized[80] = {};
            if (!prompt_text("RENAME / MOVE (name or /path): ", new_name, sizeof(new_name), entry.name, &browser_owner)) continue;
            if (!file_paths::join(directory, new_name, target, sizeof(target))) {
                show_error("RENAME", "BAD OR TOO LONG PATH"); continue;
            }
            if (basic) {
                if (!file_management::normalize_program_name(target, normalized, sizeof(normalized))) {
                    show_error("RENAME", "BAD PROGRAM PATH"); continue;
                }
                std::memcpy(target, normalized, std::strlen(normalized) + 1u);
            }
            const bool affects_current = file_paths::same_or_child(program_.filename(), selected_path);
            const bool renamed = entry.directory
                ? storage::rename_directory(selected_path, target, current_filename_)
                : storage::rename_root_file(selected_path, target, current_filename_);
            bool restored_name = false;
            if (!renamed) show_error("RENAME FAILED", storage::last_error());
            else if (affects_current && !program_.note_source_renamed(selected_path, target)) {
                const bool rolled_back = entry.directory
                    ? storage::rename_directory(target, selected_path, current_filename_)
                    : storage::rename_root_file(target, selected_path, selected_path, true);
                restored_name = rolled_back;
                show_error(rolled_back ? "RENAME CANCELLED" : "RENAME RECOVERY REQUIRED",
                           rolled_back ? "SESSION UPDATE FAILED - ORIGINAL NAME RESTORED"
                                       : "CHECK SAVED FILE AND SESSION PATH");
            } else if (affects_current) {
                set_current_filename(program_.filename(), program_.is_dirty());
            }
            if (renamed) refresh_view(restored_name ? entry.name : file_paths::basename(target));
            continue;
        }
        if (key == kKeyDelete) {
            browser_owner.consume(physical_key);
            if (!confirm_delete(selected_path, entry.directory, entry.size)) continue;
            const bool deleted = entry.directory
                ? storage::delete_directory(selected_path, current_filename_)
                : storage::delete_root_file(selected_path, current_filename_);
            if (!deleted) show_error("DELETE FAILED", storage::last_error());
            if (deleted) refresh_view();
            continue;
        }
        const int quick = basic ? function_key_index(key) : -1;
        if (quick >= 0) {
            browser_owner.consume(physical_key);
            bool quick_run = true;
            if (choose_quick_mode(quick_run)) assign_quick_key(quick, selected_path, quick_run);
        }
    }
}

void Repl::menu_quick_keys() {
    menu_window::Lease screen_lease;
    int selected = 0;

    while (true) {
        draw_menu_header(
            "QUICK LOAD KEYS",
            "ENTER ASSIGN  R TOGGLE LOAD/RUN  DEL CLEAR  ESC BACK"
        );

        const int top = settings_.status_enabled ? console_layout::status_rows : 0;
        const int first_row = top + 3;

        for (int i = 0; i < kQuickKeyCount; ++i) {
            const QuickKey& key = settings_.quick[i];
            char row[96] = {},label[36]={};
            if(key.filename[0])file_paths::compact_root_path(key.filename,35,
                file_paths::CompactPathPolicy::FullName,label,sizeof(label));
            std::snprintf(
                row,
                sizeof(row),
                "F%-2d %-35.35s %s",
                i + 1,
                key.filename[0] ? label : "<not assigned>",
                key.filename[0]
                    ? (key.run ? "RUN" : "LOAD")
                    : ""
            );
            draw_menu_option(first_row + i, row, i == selected);
        }

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) {
            --selected;
        } else if (key == kKeyDown &&
                   selected + 1 < kQuickKeyCount) {
            ++selected;
        } else if (key == kKeyEscape || key == 0x1b) {
            return;
        } else if (key == kKeyDelete) {
            settings_.quick[selected] = QuickKey{};
            save_settings();
        } else if ((key == 'r' || key == 'R') &&
                   settings_.quick[selected].filename[0]) {
            settings_.quick[selected].run =
                !settings_.quick[selected].run;
            save_settings();
        } else if (key_is_enter(key)) {
            char filename[kFilenameSize] = {};
            if (pick_program_file(filename, sizeof(filename))) {
                bool run = true;
                if (choose_quick_mode(run)) {
                    assign_quick_key(selected, filename, run);
                }
            }
        } else {
            const int quick = function_key_index(key);
            if (quick >= 0) selected = quick;
        }
    }
}

void Repl::menu_input_settings() {
    menu_window::Lease screen_lease(true);
    enum class Page { Main, Editor, Program, Dictionary };
    Page page=Page::Main;
    popup_menu::Menu menu;
    popup_menu::Item items[6]{};
    kana_dictionary::CatalogEntry dictionaries[2]{};
    char status[2][32]{};
    auto open=[&]() {
        std::size_t count=0;const char* title="INPUT SETTINGS";int initial=-1;
        if(page==Page::Main) {
            items[count++]={1,"Editor Input Mode",kana_input::mode_name(editor_preferences::input_mode)};
            items[count++]={2,"Program Input Mode",kana_input::mode_name(program_input_preferences::input_mode)};
            items[count++]={3,"Dictionary",kana_dictionary::selected_filename()};
            items[count++]={4,"BASIC prompt","English / Ctrl+Space",false,true};
            items[count++]={5,"Return to Control Center"};
        } else if(page==Page::Dictionary) {
            title="DICTIONARY";
            count=kana_dictionary::catalog(dictionaries,2);
            for(std::size_t i=0;i<count;++i) {
                std::snprintf(status[i],sizeof(status[i]),"%s%s %s",dictionaries[i].selected?"* ":"",dictionaries[i].filename,
                    kana_dictionary::availability_text(dictionaries[i].availability));
                items[i]={static_cast<int>(30+i),dictionaries[i].name,status[i]};
                if(dictionaries[i].selected) initial=static_cast<int>(30+i);
            }
            items[count++]={34,"Check Selected Dictionary","Full check"};
            items[count++]={35,"Back"};
        } else {
            title=page==Page::Editor?"EDITOR INPUT MODE":"PROGRAM INPUT MODE";
            const auto mode=page==Page::Editor?editor_preferences::input_mode:program_input_preferences::input_mode;
            for(int i=0;i<4;++i) items[count++]={10+i,kana_input::mode_name(static_cast<kana_input::Mode>(i)),
                mode==static_cast<kana_input::Mode>(i)?"Current":nullptr};
            items[count++]={15,"Back"};initial=10+static_cast<int>(mode);
        }
        (void)menu.open({16,56,288,176},title,items,count,page!=Page::Main,initial);
        menu.render();
    };
    open();
    while(true) {
        const int key=menu_window::get_char();
        if(key<0) continue;
        const auto result=menu.process({key,platform::shift_held(),platform::last_key_repeat()});
        if(result.kind==popup_menu::ResultKind::Close) return;
        if(result.kind==popup_menu::ResultKind::Back) { page=Page::Main;open();continue; }
        if(result.kind==popup_menu::ResultKind::Action) {
            if(result.id==5) { menu.close();return; }
            if(page==Page::Main) {
                page=result.id==1?Page::Editor:result.id==2?Page::Program:Page::Dictionary;open();
            } else if(result.id==15 || result.id==35) { page=Page::Main;open(); }
            else if(page==Page::Dictionary && ((result.id>=30 && result.id<32) || result.id==34)) {
                const auto* filename=result.id==34?kana_dictionary::selected_filename():dictionaries[result.id-30].filename;
                const auto progress=kana_dictionary::choose_in_menu(menu,filename,result.id==34);
                if(progress.state!=kana_dictionary::ChooseState::Ready) {
                    menu.set_message(progress.state==kana_dictionary::ChooseState::Cancelled
                        ? "DICTIONARY CHECK CANCELLED" : kana_dictionary::status_text(progress.status),0xffa040);
                    menu.render();
                } else {
                    const bool saved=result.id==34 || kana_dictionary::preferences::persist(filename);
                    menu.set_message(saved?(result.id==34?"DICTIONARY CHECK COMPLETE":"DICTIONARY SELECTED"):"DICTIONARY APPLIED - CFG SAVE FAILED",saved?0xffffff:0xffa040);
                    page=Page::Main;open();
                }
            } else if(result.id>=10 && result.id<14) {
                const auto mode=static_cast<kana_input::Mode>(result.id-10);
                bool saved=false;
                if(page==Page::Editor) {
                    const auto last=kana_input::is_kana(mode)?mode:editor_preferences::last_kana_mode;
                    saved=editor_preferences::persist(runtime_screen::editor_mode,mode,last);
                } else {
                    const auto last=kana_input::is_kana(mode)?mode:program_input_preferences::last_kana_mode;
                    saved=program_input_preferences::persist(mode,last);
                }
                menu.set_message(saved?"INPUT MODE SET":"INPUT APPLIED - CFG SAVE FAILED",saved?0xffffff:0xffa040);
                page=Page::Main;open();
            }
        } else if(result.changed) menu.render();
    }
}

void Repl::menu_display() {
    menu_window::Lease screen_lease;
    // ALT+, / ALT+. are handled inside the PicoCalc keyboard MCU and do not
    // appear in the host key FIFO. Sync the menu with the real hardware level.
    std::uint8_t hardware_backlight = 0;
    if (platform::get_lcd_backlight(hardware_backlight)) {
        settings_.backlight = hardware_backlight;
    }

    int selected = 0;

    while (true) {
        draw_menu_header(
            "DISPLAY",
            "LEFT/RIGHT CHANGE  ENTER ACTION  ESC BACK"
        );

        const int top = settings_.status_enabled ? console_layout::status_rows : 0;
        const int first_row = top + 4;

        char row[96] = {};
        std::snprintf(
            row,
            sizeof(row),
            "Status bar          %s",
            settings_.status_enabled ? "ON" : "OFF"
        );
        draw_menu_option(first_row, row, selected == 0);

        std::snprintf(
            row,
            sizeof(row),
            "LCD backlight       %3u / 255",
            static_cast<unsigned>(settings_.backlight)
        );
        draw_menu_option(first_row + 1, row, selected == 1);

        std::snprintf(
            row,
            sizeof(row),
            "Status theme        %s",
            theme_name(settings_.theme)
        );
        draw_menu_option(first_row + 2, row, selected == 2);

        std::snprintf(
            row,
            sizeof(row),
            "Console theme       %s",
            console_theme_name(
                settings_.console_foreground,
                settings_.console_background
            )
        );
        draw_menu_option(first_row + 3, row, selected == 3);

        draw_menu_option(
            first_row + 4,
            "Advanced console RGB",
            selected == 4
        );

        std::snprintf(row,sizeof(row),"Runtime Screen Mode %s",fonts::screen_name(settings_.runtime_screen));
        draw_menu_option(first_row+5,row,selected==5);
        std::snprintf(row,sizeof(row),"Editor Screen Mode  %s",fonts::screen_name(settings_.editor_screen));
        draw_menu_option(first_row+6,row,selected==6);
        std::snprintf(row,sizeof(row),"TEXT16 Font         %.32s",settings_.text16_font);
        draw_menu_option(first_row+7,row,selected==7);
        const auto font=fonts::snapshot();
        std::snprintf(row,sizeof(row),"Input Mode          %s",kana_input::mode_name(settings_.input_mode));
        draw_menu_option(first_row+8,row,selected==8);
        draw_menu_message(first_row+9,font.status==fonts::Status::Missing ? "FONT NOT FOUND" : font.error);

        draw_menu_message(
            first_row + 11,
            "Console theme changes BASIC text and background together."
        );
        draw_menu_message(
            first_row + 12,
            "Advanced RGB is optional; themes are recommended."
        );

        draw_menu_message(
            first_row + 14,
            "Console preview:"
        );
        menu_window::row(
            first_row + 15,
            "Cala's Pokecom BASIC READY.",
            settings_.console_foreground,
            settings_.console_background
        );
        menu_window::row(
            first_row + 16,
            "10 PRINT \"Hello, PicoCalc!\"",
            settings_.console_foreground,
            settings_.console_background
        );

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) {
            --selected;
        } else if (key == kKeyDown && selected < 8) {
            ++selected;
        } else if (key == kKeyEscape || key == 0x1b) {
            save_settings();
            platform::set_text_color(
                settings_.console_foreground,
                settings_.console_background
            );
            return;
        } else if ((selected==5 || selected==6) &&
                   (key_is_enter(key) || key==kKeyLeft || key==kKeyRight)) {
            auto& mode=selected==5 ? settings_.runtime_screen : settings_.editor_screen;
            mode=mode==TextScreenMode::Legacy ? TextScreenMode::Text16 : TextScreenMode::Legacy;
            runtime_screen::default_mode=settings_.runtime_screen;
            runtime_screen::editor_mode=settings_.editor_screen;
            save_settings();
        } else if(selected==8 && (key_is_enter(key) || key==kKeyLeft || key==kKeyRight)) {
            const auto next=settings_.input_mode==kana_input::Mode::English ? kana_input::Mode::Hiragana :
                settings_.input_mode==kana_input::Mode::Hiragana ? kana_input::Mode::Katakana :
                settings_.input_mode==kana_input::Mode::Katakana ? kana_input::Mode::KanaKanji : kana_input::Mode::English;
            const auto last=kana_input::is_kana(next) ? next : settings_.last_kana_mode;
            if (!editor_preferences::persist(settings_.editor_screen,next,last)) {
                draw_menu_message(first_row+10,"CFG NOT SAVED - SESSION APPLIED");
            }
        } else if(selected==7 && key_is_enter(key)) {
            menu_fonts();
        } else if (selected == 0 &&
                   (key_is_enter(key) ||
                    key == kKeyLeft ||
                    key == kKeyRight)) {
            settings_.status_enabled = !settings_.status_enabled;
            { menu_window::Suspend windows;
              platform::set_status_area_enabled(settings_.status_enabled);render_status();
            }
            save_settings();
            draw_menu_header(nullptr, nullptr);
        } else if (selected == 1 &&
                   (key == kKeyLeft ||
                    key == kKeyRight ||
                    key_is_enter(key))) {
            int value = settings_.backlight;
            value += key == kKeyLeft ? -16 : 16;
            if (value < 16) value = 16;
            if (value > 255) value = 255;
            settings_.backlight = static_cast<std::uint8_t>(value);
            platform::set_lcd_backlight(settings_.backlight);
            save_settings();
        } else if (selected == 2 &&
                   (key == kKeyLeft ||
                    key == kKeyRight ||
                    key_is_enter(key))) {
            int theme = settings_.theme;
            theme += key == kKeyLeft ? -1 : 1;
            if (theme < 0) theme = 2;
            if (theme > 2) theme = 0;
            settings_.theme = static_cast<std::uint8_t>(theme);
            save_settings();
            draw_menu_header(nullptr, nullptr);
        } else if (selected == 3 &&
                   (key == kKeyLeft ||
                    key == kKeyRight ||
                    key_is_enter(key))) {
            const int direction = key == kKeyLeft ? -1 : 1;
            cycle_console_theme(
                settings_.console_foreground,
                settings_.console_background,
                direction
            );
            platform::set_text_color(
                settings_.console_foreground,
                settings_.console_background
            );
            save_settings();
        } else if (selected == 4 && key_is_enter(key)) {
            char foreground[24] = {};
            char background[24] = {};

            if (!prompt_text(
                    "TEXT RGB HEX (RRGGBB): ",
                    foreground,
                    sizeof(foreground))) {
                continue;
            }
            if (!prompt_text(
                    "BACKGROUND RGB HEX (RRGGBB): ",
                    background,
                    sizeof(background))) {
                continue;
            }

            const std::uint32_t old_foreground =
                settings_.console_foreground;
            const std::uint32_t old_background =
                settings_.console_background;

            settings_.console_foreground =
                parse_rgb_setting(foreground, old_foreground);
            settings_.console_background =
                parse_rgb_setting(background, old_background);

            if (settings_.console_foreground ==
                settings_.console_background) {
                settings_.console_foreground = old_foreground;
                settings_.console_background = old_background;
            }

            platform::set_text_color(
                settings_.console_foreground,
                settings_.console_background
            );
            save_settings();
            draw_menu_header(nullptr, nullptr);
        }
    }
}

void Repl::menu_fonts() {
    menu_window::Lease screen_lease;
    constexpr std::size_t page_size=8;
    auto entries=std::unique_ptr<fonts::CatalogEntry[]>(new(std::nothrow) fonts::CatalogEntry[page_size]);
    if(!entries) { wait_message("FONTS","OUT OF MEMORY");return; }
    std::size_t skip=0,count=0,selected=0;bool more=false;
    auto scan=[&]() { count=fonts::catalog(entries.get(),page_size,skip,more);selected=0; };
    scan();
    while(true) {
        draw_menu_header("TEXT16 FONTS","UP/DOWN SELECT  ENTER APPLY  R RESCAN  ESC BACK");
        const int top=settings_.status_enabled ? console_layout::status_rows : 0;
        draw_menu_message(top+3,"/CPB/FONTS/  LEFT/RIGHT: PREVIOUS/NEXT PAGE");
        if(!count) draw_menu_message(top+5,"NO CPF FONTS / SD UNAVAILABLE");
        for(std::size_t i=0;i<count;++i) {
            char row[96];std::snprintf(row,sizeof(row),"%.30s %s",entries[i].filename,
                entries[i].valid ? "" : "INVALID");
            draw_menu_option(top+5+static_cast<int>(i),row,i==selected);
        }
        if(count) {
            draw_menu_message(top+15,entries[selected].valid ? entries[selected].metadata.name : entries[selected].error);
            draw_menu_message(top+17,"Valid CPF: header, mapping and CRC checked.");
        }
        const auto key=menu_window::get_char();
        if(key==kKeyEscape || key==0x1b) return;
        if(key==kKeyUp && selected) --selected;
        else if(key==kKeyDown && selected+1<count) ++selected;
        else if(key=='r' || key=='R') scan();
        else if(key==kKeyRight && more) { skip+=page_size;scan(); }
        else if(key==kKeyLeft && skip) { skip-=page_size;scan(); }
        else if(key_is_enter(key) && count) {
            if(!entries[selected].valid) { wait_message("INVALID FONT",entries[selected].error);continue; }
            std::snprintf(settings_.text16_font,sizeof(settings_.text16_font),"%s",entries[selected].filename);
            fonts::select(settings_.text16_font);
            // Selection stays lazy when both preferences use LEGACY.
            if(settings_.runtime_screen==TextScreenMode::Text16 || settings_.editor_screen==TextScreenMode::Text16)
                (void)fonts::ensure_loaded();
            save_settings();return;
        }
    }
}

void Repl::menu_firmware() {
    menu_window::Lease screen_lease;
    static const char* items[] = {
        "Update via Web",
        "Update from SD",
        "Enter BOOTSEL",
        "Reboot",
        "Back"
    };

    int selected = 0;
    while (true) {
        draw_menu_header(
            "FIRMWARE",
            "UP/DOWN SELECT  ENTER ACTION  ESC BACK"
        );

        const int first_row =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 4;

        for (int i = 0; i < 5; ++i) {
            draw_menu_option(first_row + i, items[i], selected == i);
        }

        draw_menu_message(
            first_row + 5,
            "BOOTSEL: enter RP2350 USB firmware update mode."
        );
        draw_menu_message(
            first_row + 6,
            "Reboot: restart Cala's Pokecom BASIC from flash."
        );

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) {
            --selected;
            continue;
        }
        if (key == kKeyDown && selected < 4) {
            ++selected;
            continue;
        }
        if (key == kKeyEscape || key == 0x1b ||
            (key_is_enter(key) && selected == 4)) {
            return;
        }
        if (!key_is_enter(key)) continue;

        const storage::Owner owner = storage::owner();
        if (owner == storage::Owner::UsbHost ||
            owner == storage::Owner::Transition) {
            draw_menu_header("FIRMWARE", "PRESS ANY KEY");
            draw_menu_message(
                first_row + 2,
                "RETURN / EJECT USB STORAGE BEFORE FIRMWARE ACTION"
            );
            menu_window::get_char();
            draw_menu_header(nullptr, nullptr);
            continue;
        }

        if(selected==0) {
            menu_window::Lease channel_window(true);
            static const popup_menu::Item channels[]={
                {0,"Stable Release",nullptr,true,false,false},
                {1,"Development Build",nullptr,true,false,false}};
            std::unique_ptr<popup_menu::Menu> chooser(new(std::nothrow) popup_menu::Menu);
            if(!chooser) {
                draw_menu_header("FIRMWARE","PRESS ANY KEY");
                draw_menu_message(first_row,"MENU MEMORY UNAVAILABLE");
                menu_window::get_char();continue;
            }
            (void)chooser->open(menu_window::bounds,"UPDATE VIA WEB",channels,2);
            while(true) {
                chooser->render();const int channel_key=menu_window::get_char();
                if(channel_key<0)continue;
                const auto event=chooser->process({channel_key,platform::shift_held(),platform::last_key_repeat()});
                if(event.kind==popup_menu::ResultKind::Close || event.kind==popup_menu::ResultKind::Back)break;
                if(event.kind!=popup_menu::ResultKind::Action)continue;
                if(confirm_unsaved_changes()) {
                    vm_.close_direct_files();
                    std::unique_ptr<firmware_update::VerifiedFirmware> verified;
                    if(web_update::download(event.id==0?web_update::Channel::Stable:web_update::Channel::Development,
                        settings_.wifi_timezone_minutes,settings_.wifi_ntp_server,verified) && verified)
                        firmware_update::run_verified(*verified);
                    // The result releases the download's storage lock on every
                    // cancellation/error return, without an unlocked handoff.
                }
                chooser->invalidate();
            }
            continue;
        }
        if(selected==1) {
            char path[80];
            if(prompt_text("SD UF2 PATH: ",path,sizeof(path)) && confirm_unsaved_changes()) {
                vm_.close_direct_files();firmware_update::run(path);
            }
            continue;
        }

        const bool bootsel = selected == 2;
        draw_menu_header(
            bootsel ? "ENTER BOOTSEL?" : "REBOOT CPB?",
            "ENTER CONFIRM  ESC CANCEL"
        );
        draw_menu_message(
            first_row + 1,
            bootsel
                ? "CPB will stop and reconnect as the RP2350 boot device."
                : "CPB will restart immediately from flash."
        );
        draw_menu_message(
            first_row + 2,
            "Unsaved runtime state will be lost."
        );

        const int confirm = menu_window::get_char();
        if (!key_is_enter(confirm)) {
            draw_menu_header(nullptr, nullptr);
            continue;
        }

        draw_menu_header(
            "FIRMWARE",
            bootsel ? "ENTERING BOOTSEL..." : "REBOOTING..."
        );
        menu_window::sleep_millis(120);

        if (bootsel) {
            platform::enter_bootsel();
        } else {
            platform::reboot_system();
        }
    }
}

void Repl::menu_power() {
    menu_window::Lease screen_lease;
    static const std::uint16_t profiles[] = {200, 150, 100, 75};
    static const char* names[] = {
        "EXP     200 MHz  [EXPERIMENTAL]",
        "FULL    150 MHz",
        "NORMAL  100 MHz",
        "ECO      75 MHz"
    };

    int selected = 1;
    const auto current_mhz =
        platform::system_clock_hz() / 1000000u;
    for (int i = 0; i < 4; ++i) {
        if (current_mhz == profiles[i]) {
            selected = i;
            break;
        }
    }

    const auto apply_cpu_profile = [&](std::uint16_t requested) {
        const bool pll_transition =
            (requested == 200u &&
             platform::full_cpu_clock_hz() < 200000000u) ||
            (requested != 200u &&
             platform::full_cpu_clock_hz() > 150000000u);
        if (!pll_transition || !wireless::initialized()) {
            return platform::set_cpu_clock_mhz(requested);
        }

        // Reprogramming PLL_SYS while CYW43 PIO is live is unsafe. Stop and
        // restore the affected services internally so the user does not need
        // to reboot or manually disable the board LED and radios.
        const bool wifi_initialized = network::initialized();
        const bool wifi_connected = network::connected();
        const int wifi_slot = wifi_profiles::find(settings_.wifi_profiles, network::current_ssid());
        const bool bluetooth_enabled = bluetooth_manager::enabled();
        const auto led_mode = wireless::board_led_mode();

        if (bluetooth_enabled) bluetooth_manager::disable();
        if (wifi_initialized) network::shutdown();
        wireless::deinit();

        const bool changed = platform::set_cpu_clock_mhz(requested);

        bool wifi_restored = true;
        if (wifi_initialized) {
            wifi_restored = network::init();
            settings_.wifi_enabled = wifi_restored;
        }
        if (bluetooth_enabled) {
            (void)bluetooth_manager::enable();
        }
        if (led_mode != system_controls::BoardLedMode::Off) {
            (void)wireless::set_board_led_mode(led_mode);
        }
        if (wifi_initialized && wifi_restored && wifi_connected) {
            wifi_restored = connect_wifi_profile(wifi_slot, nullptr, true);
        }
        return changed;
    };

    while (true) {
        draw_menu_header(
            "POWER / CPU",
            "UP/DOWN SELECT  ENTER APPLY  ESC BACK"
        );

        const int top = settings_.status_enabled ? console_layout::status_rows : 0;
        const int first_row = top + 4;

        char row[96] = {};
        std::snprintf(
            row,
            sizeof(row),
            "Current CPU        %lu MHz",
            static_cast<unsigned long>(
                platform::system_clock_hz() / 1000000u
            )
        );
        draw_menu_message(first_row, row);

        for (int i = 0; i < 4; ++i) {
            char option[64] = {};
            std::snprintf(
                option,
                sizeof(option),
                "%s%s",
                names[i],
                (platform::system_clock_hz() / 1000000u) == profiles[i]
                    ? "  *" : ""
            );
            draw_menu_option(first_row + 2 + i, option, selected == i);
        }

        draw_menu_option(first_row + 7, "STANDBY NOW", selected == 4);
        draw_menu_message(
            first_row + 10,
            "200 MHz is session-only and applies immediately."
        );
        draw_menu_message(
            first_row + 11,
            "Wi-Fi/Bluetooth are restarted automatically if needed."
        );

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) {
            --selected;
        } else if (key == kKeyDown && selected < 4) {
            ++selected;
        } else if (key == kKeyEscape || key == 0x1b) {
            return;
        } else if (key_is_enter(key)) {
            if (selected < 4) {
                const std::uint16_t requested = profiles[selected];
                if (usb_msc::active()) {
                    draw_menu_message(
                        first_row + 13,
                        "EJECT USB STORAGE BEFORE CPU CHANGE"
                    );
                    menu_window::sleep_millis(1000);
                    continue;
                }

                if (apply_cpu_profile(requested)) {
                    settings_.cpu_mhz = requested;
                } else {
                    draw_menu_message(
                        first_row + 13,
                        "CPU CLOCK CHANGE FAILED"
                    );
                    menu_window::sleep_millis(900);
                }
            } else {
                if (!storage::firmware_owns_card()) {
                    draw_menu_message(
                        first_row + 13,
                        "EJECT USB STORAGE BEFORE STANDBY"
                    );
                    menu_window::sleep_millis(900);
                } else {
                    platform::enter_sleep_mode();
                }
                draw_menu_header(nullptr, nullptr);
            }
        }
    }
}

void Repl::menu_console() {
    menu_window::Lease screen_lease;
    int selected = 1;
    if (settings_.console_mode == platform::ConsoleMode::Lcd) {
        selected = 0;
    } else if (settings_.console_mode == platform::ConsoleMode::Serial) {
        selected = 2;
    }

    while (true) {
        draw_menu_header(
            "CONSOLE",
            "UP/DOWN SELECT  ENTER APPLY  ESC BACK"
        );

        const int top = settings_.status_enabled ? console_layout::status_rows : 0;
        const int first_row = top + 4;

        draw_menu_option(first_row, "LCD ONLY", selected == 0);
        draw_menu_option(first_row + 1, "LCD + SERIAL", selected == 1);
        draw_menu_option(first_row + 2, "SERIAL ONLY", selected == 2);
        draw_menu_message(
            first_row + 5,
            "Physical HOME remains active in SERIAL ONLY mode."
        );

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) {
            --selected;
        } else if (key == kKeyDown && selected < 2) {
            ++selected;
        } else if (key == kKeyEscape || key == 0x1b) {
            return;
        } else if (key_is_enter(key)) {
            settings_.console_mode =
                selected == 0 ? platform::ConsoleMode::Lcd :
                selected == 2 ? platform::ConsoleMode::Serial :
                platform::ConsoleMode::Both;
            save_settings();
            return;
        }
    }
}

bool Repl::prompt_text(
    const char* prompt,
    char* output,
    std::size_t capacity,
    const char* initial,
    input_hotkeys::EventOwner* owner
) {
    if (!output || capacity == 0) return false;

    menu_window::Lease dialog(false,false);
    draw_menu_header("TEXT INPUT","ENTER OK  ESC CANCEL  HOME/END MOVE");
    char label[112]{};
    std::snprintf(label,sizeof(label),"%s",prompt?prompt:"");
    for(char* p=label;*p;++p) if(*p=='\r' || *p=='\n') *p=' ';
    draw_menu_message(4,label);
    menu_window::TextField field;
    auto presentation=field.presentation();
    input_hotkeys::EventOwner local_owner;
    const std::size_t length=LineEditor::read_dialog(output,capacity,initial,
        owner?*owner:local_owner,presentation);

    trim_right(output);
    return length > 0;
}

bool Repl::pick_wifi_network(
    char* ssid,
    std::size_t capacity,
    bool& secure
) {
    menu_window::Lease dialog;
    if (!ssid || capacity == 0) return false;

    draw_menu_header("WIRELESS LAN", "SCANNING...");
    draw_menu_message(
        (settings_.status_enabled ? console_layout::status_rows : 0) + 5,
        "Searching for access points..."
    );

    network::AccessPoint access_points[24];
    if (!wait_wifi_radio_ready()) return false;
    if (!network::scan_start()) { wait_message("WIRELESS LAN", network::last_error()); return false; }
    if (!wait_network_operation("Scanning for access points")) {
        if (network::operation_state() != network::OperationState::Cancelled)
            wait_message("WIRELESS LAN", network::last_error());
        return false;
    }
    const int count = network::scan_result(access_points, 24);
    if (count <= 0) {
        draw_menu_header("WIRELESS LAN", "PRESS ANY KEY");
        draw_menu_message(
            (settings_.status_enabled ? console_layout::status_rows : 0) + 5,
            network::last_error()
        );
        menu_window::get_char();
        return false;
    }

    constexpr int visible = 18;
    menu_scroll::State scroll;
    menu_scroll::normalize(scroll, count, visible);

    while (true) {
        draw_menu_header(
            "SELECT WIRELESS NETWORK",
            "UP/DN SELECT  SHIFT+UP/DN PAGE  ENTER USE  ESC"
        );

        const int first_row =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 3;
        menu_scroll::normalize(scroll, count, visible);

        for (int row_index = 0; row_index < visible; ++row_index) {
            const int i = scroll.offset + row_index;
            char row[96] = {};
            if (i < count) {
                std::snprintf(
                    row,
                    sizeof(row),
                    "%c%c %-32.32s %4d dBm",
                    wifi_profiles::find(settings_.wifi_profiles, access_points[i].ssid) >= 0 ? 'K' : ' ',
                    access_points[i].secure ? '*' : ' ',
                    access_points[i].ssid,
                    access_points[i].rssi
                );
            }
            draw_menu_option(
                first_row + row_index,
                row,
                i == scroll.selected
            );
        }

        char position[64] = {};
        std::snprintf(
            position, sizeof(position),
            "K=known  *=secured   %d-%d / %d",
            scroll.offset + 1,
            menu_scroll::last_exclusive(scroll, count, visible),
            count
        );
        draw_menu_message(first_row + visible + 1, position);

        const int key = poll_menu_key(100);
        if (handle_menu_scroll_key(key, scroll, count, visible)) {
            continue;
        }
        if (key == kKeyEscape || key == 0x1b) {
            return false;
        }
        if (key_is_enter(key)) {
            std::snprintf(
                ssid,
                capacity,
                "%s",
                access_points[scroll.selected].ssid
            );
            secure = access_points[scroll.selected].secure;
            return true;
        }
    }
}

bool Repl::sync_rtc_from_network(bool show_result) {
    network::NetworkDateTime ntp;
    char context[80];
    std::snprintf(context, sizeof(context), "Server: %s", settings_.wifi_ntp_server);
    std::snprintf(ntp_sync_server_, sizeof(ntp_sync_server_), "%s", settings_.wifi_ntp_server);
    const bool started = network::ntp_start(settings_.wifi_timezone_minutes, settings_.wifi_ntp_server);
    if (!started || !wait_network_operation(context) || !network::ntp_result(ntp)) {
        std::snprintf(ntp_sync_status_, sizeof(ntp_sync_status_), "%s: %.65s",
            network::operation_state() == network::OperationState::Cancelled ? "Cancelled" : "Failed", network::last_error());
        if (show_result) {
            menu_window::put_string("NTP: ");
            menu_window::put_string(network::last_error());
            menu_window::put_string("\r\n");
        } else if (!started || network::operation_state() != network::OperationState::Cancelled) {
            // Automatic time sync is advisory: report its failure without
            // changing a successful Wi-Fi connection or trying another AP.
            draw_menu_header("NTP SYNC FAILED", "PRESS ANY KEY");
            const int row = (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
            draw_menu_message(row, network::last_error());
            draw_menu_message(row + 2, context);
            draw_menu_message(row + 4, network::connected() ?
                "WI-FI STILL CONNECTED" : "WI-FI NOT CONNECTED");
            menu_window::get_char();
        }
        return false;
    }

    platform::DateTime value;
    value.year = ntp.year;
    value.month = ntp.month;
    value.day = ntp.day;
    value.hour = ntp.hour;
    value.minute = ntp.minute;
    value.second = ntp.second;

    const bool rtc_set = platform::set_datetime(value);
    std::snprintf(ntp_sync_status_, sizeof(ntp_sync_status_), "%s",
        rtc_set ? "Synced (RTC updated)" : "NTP received; RTC update failed");

    if (show_result) {
        char line[128] = {};
        std::snprintf(
            line,
            sizeof(line),
            "NTP: %04d-%02d-%02d %02d:%02d:%02d\r\n",
            value.year,
            value.month,
            value.day,
            value.hour,
            value.minute,
            value.second
        );
        menu_window::put_string(line);
    }

    return true;
}

bool Repl::wait_network_operation(const char* context) {
    menu_window::Lease dialog;
    auto drawn = network::OperationState::Idle;
    std::uint32_t scan_started = 0;
    std::uint32_t next_scan_redraw = 0;
    while (network::operation_active()) {
        menu_window::flush();
        auto input = platform::poll_runtime_key();
        if(input.type==platform::RuntimeKeyType::Key) input.code=menu_window::own_key(input.code);
        if (input.type == platform::RuntimeKeyType::Break ||
            (input.type == platform::RuntimeKeyType::Key &&
             (input.code == kKeyEscape || input.code == 0x1b))) {
            menu_window::key_owner.consume(input.type==platform::RuntimeKeyType::Break?kKeyEscape:input.code);
            network::operation_cancel();
            return false;
        }
        const auto state = network::operation_state();
        const std::uint32_t now = platform::monotonic_millis();
        const bool scan_redraw = state == network::OperationState::Scanning &&
            (state != drawn || static_cast<std::int32_t>(now - next_scan_redraw) >= 0);
        if (state != drawn || scan_redraw) {
            if (state == network::OperationState::Scanning && state != drawn) {
                scan_started = now;
            }
            drawn = state;
            const char* phase = state == network::OperationState::Scanning ? "SCANNING..." :
                state == network::OperationState::DrainingScan ? "FINISHING WIFI SCAN..." :
                state == network::OperationState::Disassociating ? "WAITING FOR WIFI RADIO..." :
                state == network::OperationState::Associating ? "CONNECTING..." :
                state == network::OperationState::WaitingForIp ? "WAITING FOR IP..." : "SYNCING TIME...";
            draw_menu_header("WIRELESS LAN", "ESC / BREAK CANCEL");
            const int row = (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
            if (state == network::OperationState::Scanning) {
                const std::uint32_t elapsed = std::min(
                    now - scan_started,
                    network::kScanObservationMs
                );
                char progress[64];
                std::snprintf(
                    progress,
                    sizeof(progress),
                    "SCANNING... %lu.%lu / 5.0 sec",
                    static_cast<unsigned long>(elapsed / 1000),
                    static_cast<unsigned long>((elapsed % 1000) / 100)
                );
                draw_menu_message(row, progress);
                char found[64];
                std::snprintf(found, sizeof(found), "Networks: %d", network::scan_observed_count());
                draw_menu_message(row + 1, found);
                draw_menu_message(row + 2, context ? context : "");
                next_scan_redraw = now + 250;
            } else {
                draw_menu_message(row, phase);
                draw_menu_message(row + 1, "");
                draw_menu_message(row + 2, context ? context : "");
            }
        }
        menu_window::flush();
        network::operation_poll();
        service_background();
        menu_window::sleep_millis(10);
    }
    return network::operation_state() == network::OperationState::Succeeded;
}

void Repl::wait_message(const char* title, const char* message) {
    menu_window::Lease dialog;
    draw_menu_header(title, "PRESS ANY KEY");
    draw_menu_message(
        (settings_.status_enabled ? console_layout::status_rows : 0) + 5,
        message ? message : ""
    );
    input_hotkeys::EventOwner message_owner;
    while(true) {
        const int key=menu_window::get_char();
        if(key<0 || message_owner.begin(key,platform::last_key_repeat())) continue;
        message_owner.consume(key);return;
    }
}

bool Repl::wait_wifi_radio_ready() {
    network::operation_poll();
    if (network::operation_state() == network::OperationState::Disassociating) {
        const bool ok = wait_network_operation("PREPARING WIFI RADIO");
        if (!ok && (network::operation_active() ||
                    network::operation_state() == network::OperationState::Cancelled)) return false;
    }
    if (network::radio_ready()) return true;
    wait_message("WIRELESS LAN", "WIFI RADIO NOT READY");
    return false;
}

bool Repl::connect_wifi_profile(int slot, const char* context, bool restore_active) {
    if (!settings_.wifi_enabled || !network::initialized()) return false;
    if (slot < 0 || slot >= wifi_profiles::kCount) return false;
    const auto& p = settings_.wifi_profiles[slot];
    if (!p.used || (!p.enabled && !restore_active)) return false;
    char message[80];
    std::snprintf(message, sizeof(message), "CONNECTING: %s", p.ssid);
    return wait_wifi_radio_ready() && network::connect_start(p.ssid, p.password) &&
        wait_network_operation(context ? context : message);
}

bool Repl::auto_connect_wifi() {
    if (!settings_.wifi_enabled || !network::initialized()) {
        wait_message("WIRELESS LAN", "WIFI DISABLED"); return false;
    }
    if (wifi_profiles::count(settings_.wifi_profiles, true) == 0) {
        wait_message("WIRELESS LAN", "NO ENABLED WIFI PROFILES"); return false;
    }
    if (!wait_wifi_radio_ready()) return false;
    if (!network::scan_start()) {
        wait_message("WIRELESS LAN", network::last_error()); return false;
    }
    if (!wait_network_operation("SEARCHING KNOWN NETWORKS")) {
        if (network::operation_state() != network::OperationState::Cancelled)
            wait_message("WIRELESS LAN", network::last_error());
        return false;
    }
    network::AccessPoint aps[24];
    const int found = network::scan_result(aps, 24);
    auto plan = wifi_profiles::make_plan(settings_.wifi_profiles, aps, found);
    if (plan.count == 0) {
        wait_message("WIRELESS LAN", "NO KNOWN NETWORK FOUND"); return false;
    }
    wifi_profiles::Candidate candidate{};
    while (wifi_profiles::next_candidate(plan, candidate)) {
        char context[80];
        std::snprintf(context, sizeof(context), "TRYING %d/%d: %s", plan.next, plan.count,
            settings_.wifi_profiles[candidate.slot].ssid);
        if (connect_wifi_profile(candidate.slot, context)) {
            if (settings_.wifi_auto_rtc) (void)sync_rtc_from_network(false);
            return true; // NTP cancel/failure preserves a successful Wi-Fi link.
        }
        if (network::operation_state() == network::OperationState::Cancelled) return false;
        // A cancelled physical scan or another owner is never a candidate failure.
        if (network::operation_active()) return false;
        // A start/radio ownership failure is not a failed AP candidate.
        if (!network::radio_ready() ||
            network::operation_state() != network::OperationState::Failed) {
            wait_message("WIRELESS LAN", network::last_error());
            return false;
        }
    }
    wait_message("NO KNOWN NETWORK CONNECTED", network::last_error());
    return false;
}

bool Repl::prompt_wifi_password(char (&output)[64]) {
    menu_window::Lease dialog;
    char pending[64] = {};
    draw_menu_header("WIFI PASSWORD","ENTER OK  ESC CANCEL  HOME/END MOVE");
    draw_menu_message(4,"Password (empty for an open network):");
    menu_window::TextField field;field.secret=false; // Visible entry helps catch small-keyboard typos.
    auto presentation=field.presentation();
    input_hotkeys::EventOwner owner;
    (void)LineEditor::read_dialog(pending,sizeof(pending),nullptr,owner,presentation);
    const int special=LineEditor::last_special_key();
    const bool cancelled=special==kKeyEscape || special==0x1b || special==0x03;
    if(!cancelled) std::memcpy(output,pending,sizeof(pending));
    std::memset(pending,0,sizeof(pending));
    if(cancelled) return false;
    return true;
}

void Repl::add_wifi_network() {
    if (!settings_.wifi_enabled) { wait_message("WIRELESS LAN", "WIFI DISABLED"); return; }
    char ssid[33]; bool secure = true;
    if (!pick_wifi_network(ssid, sizeof(ssid), secure)) return;
    if (wifi_profiles::available_slot(settings_.wifi_profiles, ssid) < 0) {
        wait_message("WIRELESS LAN", "WIFI PROFILE LIST FULL"); return;
    }
    char password[64] = {};
    auto clear_password = [&]() { std::memset(password, 0, sizeof(password)); };
    bool need_password = secure;
    char context[80];
    std::snprintf(context, sizeof(context), "CONNECTING: %s", ssid);
    for (;;) {
        if (!wait_wifi_radio_ready() || (need_password && !prompt_wifi_password(password))) {
            clear_password(); return;
        }
        const bool started = network::connect_start(ssid, password);
        const bool ok = started && wait_network_operation(context);
        if (ok) break;
        if (!started && network::operation_active()) {
            (void)wait_network_operation(context);
            if (network::operation_active()) { clear_password(); return; }
        }
        if (network::operation_state() == network::OperationState::Cancelled ||
            (started && network::operation_active())) { clear_password(); return; }
        char error[96];
        std::snprintf(error, sizeof(error), "%s", network::last_error());
        const bool retry_password = secure && started &&
            (std::strcmp(error, "WIFI PASSWORD INCORRECT") == 0 ||
             std::strcmp(error, "WIFI CONNECT FAILED") == 0 ||
             std::strcmp(error, "WIFI CONNECT TIMEOUT") == 0);
        // DHCP/start/radio failures retry the same credentials; association
        // failures offer password re-entry without rescanning the SSID.
        if (retry_password) clear_password();
        menu_scroll::State retry;
        for (;;) {
            draw_menu_header(error, "UP/DN  ENTER  ESC CANCEL");
            const int first = (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
            draw_menu_message(first, ssid);
            draw_menu_option(first + 2, retry_password ? "Retry Password" : "Retry", retry.selected == 0);
            draw_menu_option(first + 3, "Cancel", retry.selected == 1);
            service_background();
            const int key = poll_menu_key(100);
            if (handle_menu_scroll_key(key, retry, 2, 2)) continue;
            if (key == kKeyEscape || key == 0x1b) { clear_password(); return; }
            if (key_is_enter(key)) {
                if (retry.selected == 1) { clear_password(); return; }
                break;
            }
        }
        need_password = retry_password;
    }
    // Both secured and open APs must complete DHCP/IP before a profile is
    // committed. Keep the successful link, including an explicit Add/update
    // of a Disabled profile; its future auto-connect eligibility is unchanged.
    (void)wifi_profiles::upsert(settings_.wifi_profiles, ssid, password);
    clear_password();
    save_settings();
    wait_message("WIRELESS LAN", "CONNECTED - PROFILE SAVED");
}

void Repl::menu_wifi_profile(int slot) {
    menu_window::Lease screen_lease;
    auto& p = settings_.wifi_profiles[slot];
    if (!p.used) { wait_message("KNOWN NETWORKS", "EMPTY - USE SCAN & ADD NETWORK"); return; }
    menu_scroll::State scroll;
    while (p.used) {
        draw_menu_header("WIFI PROFILE", "UP/DN  SHIFT+UP/DN PAGE  ENTER  ESC BACK");
        const int first = (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
        draw_menu_message(first, p.ssid);
        const char* options[] = {p.enabled ? "Connect Now" : "Connect Now (Disabled)",
            p.enabled ? "Disable Profile" : "Enable Profile", "Delete", "Back"};
        for (int i = 0; i < wifi_profiles::kProfileActionCount; ++i)
            draw_menu_option(first + 2 + i, options[i], scroll.selected == i);
        const int key = poll_menu_key(100);
        if (handle_menu_scroll_key(key, scroll, wifi_profiles::kProfileActionCount,
                                  wifi_profiles::kProfileActionCount)) continue;
        if (key == kKeyEscape || key == 0x1b) return;
        if (!key_is_enter(key)) continue;
        const auto action = static_cast<wifi_profiles::ProfileAction>(scroll.selected);
        if (action == wifi_profiles::ProfileAction::Back) return;
        if (action == wifi_profiles::ProfileAction::ConnectNow) {
            if (!p.enabled) { wait_message("WIRELESS LAN", "PROFILE DISABLED"); continue; }
            if (!settings_.wifi_enabled) { wait_message("WIRELESS LAN", "WIFI DISABLED"); continue; }
            const bool ok = connect_wifi_profile(slot);
            if (ok && settings_.wifi_auto_rtc) (void)sync_rtc_from_network(false);
            if (!ok && network::operation_state() != network::OperationState::Cancelled)
                wait_message("WIRELESS LAN", network::last_error());
        } else if (action == wifi_profiles::ProfileAction::ToggleEnabled) {
            if (p.enabled && std::strcmp(network::current_ssid(), p.ssid) == 0) network::disconnect();
            p.enabled = !p.enabled;
            save_settings();
        } else if (action == wifi_profiles::ProfileAction::Delete) {
            // Cancel is the first selected choice; ENTER cannot delete accidentally.
            menu_scroll::State confirm;
            bool remove = false;
            while (true) {
                draw_menu_header("DELETE WIFI PROFILE?", "UP/DN  ENTER  ESC CANCEL");
                draw_menu_message(first, p.ssid);
                draw_menu_option(first + 2, "Cancel", confirm.selected == 0);
                draw_menu_option(first + 3, "Delete", confirm.selected == 1);
                const int answer = poll_menu_key(100);
                if (handle_menu_scroll_key(answer, confirm, 2, 2)) continue;
                if (answer == kKeyEscape || answer == 0x1b) break;
                if (key_is_enter(answer)) { remove = confirm.selected == 1; break; }
            }
            if (remove) {
                if (std::strcmp(network::current_ssid(), p.ssid) == 0) network::disconnect();
                wifi_profiles::erase(settings_.wifi_profiles, slot); save_settings(); return;
            }
        }
    }
}

void Repl::menu_known_networks() {
    menu_window::Lease screen_lease;
    menu_scroll::State scroll;
    while (true) {
        draw_menu_header("KNOWN NETWORKS", "UP/DN  SHIFT+UP/DN PAGE  ENTER  ESC BACK");
        const int first = (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
        for (int i = 0; i < wifi_profiles::kCount; ++i) {
            const auto& p = settings_.wifi_profiles[i];
            char row[64];
            std::snprintf(row, sizeof(row), "%d [%s] %s%s", i + 1,
                p.used ? p.enabled ? "ON " : "OFF" : "---", p.used ? p.ssid : "Empty",
                p.used && std::strcmp(network::current_ssid(), p.ssid) == 0 ? " *" : "");
            draw_menu_option(first + i, row, scroll.selected == i);
        }
        const int key = poll_menu_key(100);
        if (handle_menu_scroll_key(key, scroll, wifi_profiles::kCount, wifi_profiles::kCount)) continue;
        if (key == kKeyEscape || key == 0x1b) return;
        if (key_is_enter(key)) menu_wifi_profile(scroll.selected);
    }
}

void Repl::apply_network_settings() {
    // Master state is session-only; boot must never scan or initialize STA.
    if (!settings_.wifi_enabled) { if (network::initialized()) network::shutdown(); return; }
    if (network::init()) (void)auto_connect_wifi();
}

void Repl::menu_wifi() {
    menu_window::Lease screen_lease;
    menu_scroll::State scroll;
    while (true) {
        service_background();
        draw_menu_header("WIRELESS LAN", "UP/DN  SHIFT+UP/DN PAGE  ENTER  ESC BACK");
        const int first = (settings_.status_enabled ? console_layout::status_rows : 0) + 3;
        char row[96], ip[32] = {};
        std::snprintf(row, sizeof(row), "Wi-Fi: %s  %s", settings_.wifi_enabled ? "ON" : "OFF",
            network::connected() ? "CONNECTED" : "DISCONNECTED");
        draw_menu_message(first, row);
        std::snprintf(row, sizeof(row), "SSID: %s", network::connected() ? network::current_ssid() : "-");
        draw_menu_message(first + 1, row);
        std::snprintf(row, sizeof(row), "IP: %s", network::get_ip(ip, sizeof(ip)) ? ip : "-");
        draw_menu_message(first + 2, row);
        std::snprintf(row, sizeof(row), "Profiles: %d/5  Enabled: %d",
            wifi_profiles::count(settings_.wifi_profiles), wifi_profiles::count(settings_.wifi_profiles, true));
        draw_menu_message(first + 3, row);
        std::snprintf(row, sizeof(row), "NTP: %.48s", settings_.wifi_ntp_server);
        draw_menu_message(first + 4, row);
        const char* options[] = {settings_.wifi_enabled ? "Disable Wi-Fi" : "Enable Wi-Fi",
            "Known Networks", "Scan & Add Network", "Auto Connect Now",
            settings_.wifi_auto_rtc ? "Auto Time: ON" : "Auto Time: OFF",
            "Set NTP Server", "Sync Time Now", "Back"};
        const int visible = std::max(1, std::min(8, platform::text_rows() - (first + 7) - 2));
        menu_scroll::normalize(scroll, 8, visible);
        for (int i = 0; i < visible; ++i)
            draw_menu_option(first + 7 + i, options[scroll.offset + i], scroll.selected == scroll.offset + i);
        const int key = poll_menu_key(100);
        if (handle_menu_scroll_key(key, scroll, 8, visible)) continue;
        if (key == kKeyEscape || key == 0x1b) return;
        if (!key_is_enter(key)) continue;
        switch (scroll.selected) {
        case 0:
            if (settings_.wifi_enabled) { network::shutdown(); settings_.wifi_enabled = false; }
            else if (network::init()) { settings_.wifi_enabled = true; (void)auto_connect_wifi(); }
            else wait_message("WIRELESS LAN", network::last_error());
            break;
        case 1: menu_known_networks(); break;
        case 2: add_wifi_network(); break;
        case 3: (void)auto_connect_wifi(); break;
        case 4: settings_.wifi_auto_rtc = !settings_.wifi_auto_rtc; save_settings(); break;
        case 5: {
            char server[64];
            if (prompt_text("NTP SERVER\r\nServer: ", server, sizeof(server))) {
                std::snprintf(settings_.wifi_ntp_server, sizeof(settings_.wifi_ntp_server), "%s", server);
                save_settings();
            }
            break;
        }
        case 6:
            (void)sync_rtc_from_network(false);
            break;
        case 7: return;
        }
    }
}

void Repl::menu_datetime() {
    menu_window::Lease screen_lease;
    int selected = 0;
    while (true) {
        platform::DateTime dt;
        platform::get_datetime(dt);

        draw_menu_header(
            "RTC SETTINGS",
            "UP/DOWN SELECT  ENTER CHANGE  ESC BACK"
        );
        const int first =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 3;
        char row[80] = {};

        std::snprintf(
            row, sizeof(row), "Source        %s",
            platform::rtc_source_name());
        draw_menu_option(first, row, selected == 0);

        std::snprintf(
            row, sizeof(row), "Type          %s",
            platform::rtc_device_name());
        draw_menu_message(first + 1, row);

        std::snprintf(
            row, sizeof(row), "Target        0x%02X",
            static_cast<unsigned>(platform::rtc_address()));
        draw_menu_option(first + 2, row, selected == 1);

        std::snprintf(
            row, sizeof(row), "Active        %s 0x%02X",
            platform::rtc_location(),
            static_cast<unsigned>(platform::rtc_active_address()));
        draw_menu_message(first + 3, row);

        draw_menu_message(first + 5, "External SDA  GP4");
        draw_menu_message(first + 6, "External SCL  GP5");
        draw_menu_message(first + 7, "I2C Speed     100 kHz");
        draw_menu_option(first + 9, "Probe RTC", selected == 2);
        draw_menu_option(first + 10, "Set date & time", selected == 3);
        draw_menu_option(first + 11, "Back", selected == 4);

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) {
            --selected;
            continue;
        }
        if (key == kKeyDown && selected < 4) {
            ++selected;
            continue;
        }
        if (key == kKeyEscape || key == 0x1b ||
            (key_is_enter(key) && selected == 4)) {
            return;
        }
        if (!key_is_enter(key)) continue;

        if (selected == 0) {
            const int current =
                platform::rtc_source() == platform::RtcSource::Auto ? 0 :
                platform::rtc_source() == platform::RtcSource::External ? 1 :
                platform::rtc_source() == platform::RtcSource::Internal ? 2 : 3;
            platform::set_rtc_source(
                static_cast<platform::RtcSource>((current + 1) % 4));
            save_settings();
        } else if (selected == 1) {
            char input[16] = {};
            if (prompt_text(
                    "RTC target address (08-77 hex): ",
                    input, sizeof(input))) {
                char* parse_end = nullptr;
                const long address = std::strtol(input, &parse_end, 16);
                if (!platform::set_rtc_address(
                        static_cast<std::uint8_t>(address))) {
                    menu_window::put_string("BAD I2C ADDRESS\r\n");
                } else {
                    save_settings();
                }
            }
        } else if (selected == 2) {
            const bool found = platform::probe_rtc();
            draw_menu_header("RTC PROBE", "PRESS ANY KEY");
            if (found) {
                std::snprintf(
                    row, sizeof(row), "%s FOUND %s 0x%02X",
                    platform::rtc_device_name(),
                    platform::rtc_location(),
                    static_cast<unsigned>(platform::rtc_active_address()));
                draw_menu_message(first + 4, row);
            } else {
                draw_menu_message(first + 4, "RTC NOT FOUND");
            }
            menu_window::get_char();
        } else {
            char input[48] = {};
            if (prompt_text(
                    "SET YYYYMMDDHHMMSS: ", input, sizeof(input))) {
                platform::DateTime value;
                if (parse_datetime_value(input, value) &&
                    platform::set_datetime(value)) {
                    menu_window::put_string("CLOCK UPDATED\r\n");
                } else {
                    menu_window::put_string("INVALID DATE/TIME\r\n");
                }
            }
        }
    }
}

void Repl::menu_audio() {
    menu_window::Lease screen_lease;
    int selected = 0;
    while (true) {
        draw_menu_header(
            "AUDIO SETTINGS",
            "UP/DOWN SELECT  ENTER CHANGE  ESC BACK"
        );
        const int first =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
        char row[64] = {};
        if (settings_.audio_volume == 0) {
            std::snprintf(row, sizeof(row), "Master       OFF");
        } else {
            std::snprintf(
                row, sizeof(row), "Master       %u%%",
                static_cast<unsigned>(settings_.audio_volume)
            );
        }
        draw_menu_option(first, row, selected == 0);
        std::snprintf(
            row, sizeof(row), "WAV/MP3      %u%%",
            static_cast<unsigned>(settings_.wav_volume)
        );
        draw_menu_option(first + 1, row, selected == 1);
        if (settings_.play_volume == 0) {
            std::snprintf(row, sizeof(row), "PLAY         OFF");
        } else {
            std::snprintf(
                row, sizeof(row), "PLAY         %u%%",
                static_cast<unsigned>(settings_.play_volume)
            );
        }
        draw_menu_option(first + 2, row, selected == 2);
        std::snprintf(
            row, sizeof(row), "Startup WAV  %s",
            settings_.startup_wav ? "ON" : "OFF"
        );
        draw_menu_option(first + 3, row, selected == 3);
        std::snprintf(row, sizeof(row), "Key Click    %s",
                      audio::key_click_name(settings_.key_click));
        draw_menu_option(first + 4, row, selected == 4);
        draw_menu_option(first + 6, "Back", selected == 5);

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) {
            --selected;
        } else if (key == kKeyDown && selected < 5) {
            ++selected;
        } else if (key == kKeyEscape || key == 0x1b ||
                   (key_is_enter(key) && selected == 5)) {
            return;
        } else if (key_is_enter(key) && selected == 0) {
            settings_.audio_volume =
                static_cast<std::uint8_t>(
                    settings_.audio_volume >= 100
                        ? 0 : settings_.audio_volume + 10
                );
            platform::audio_set_volume(settings_.audio_volume);
            save_settings();
        } else if (key_is_enter(key) && selected == 1) {
            settings_.wav_volume =
                static_cast<std::uint8_t>(
                    settings_.wav_volume >= 100
                        ? 10 : settings_.wav_volume + 10
                );
            platform::audio_set_wav_volume(settings_.wav_volume);
            save_settings();
        } else if (key_is_enter(key) && selected == 2) {
            settings_.play_volume =
                static_cast<std::uint8_t>(
                    settings_.play_volume >= 100
                        ? 0 : settings_.play_volume + 10
                );
            platform::audio_set_play_volume(settings_.play_volume);
            save_settings();
        } else if (key_is_enter(key) && selected == 3) {
            settings_.startup_wav = !settings_.startup_wav;
            save_settings();
        } else if (key_is_enter(key) && selected == 4) {
            settings_.key_click = static_cast<audio::KeyClickMode>(
                (static_cast<unsigned>(settings_.key_click) + 1u) % 4u);
            platform::audio_set_key_click(settings_.key_click);
            save_settings();
        }
    }
}

bool Repl::recover_after_sd_remount() {
    const bool remounted = storage::remount();
    if (!storage_recovery::reload_after_remount(remounted)) return false;

    // A successful remount follows the normal boot recovery order.
    load_settings();
    apply_settings();
    apply_network_settings();

    const auto action = storage_recovery::program_action(
        true, settings_.storage_mode, program_.backend_type(), program_.is_dirty());

    if (action == storage_recovery::ProgramAction::UseInternalRam) {
        if (!program_.switch_mode(ProgramStorageMode::InternalRam, false))
            return false;
    } else if (action == storage_recovery::ProgramAction::AskDirtyRam) {
        int selected = 0; // Keep is deliberately the safe default.
        while (true) {
            draw_menu_header(
                "SD SESSION FOUND",
                "UP/DOWN SELECT  ENTER  ESC CANCEL"
            );
            const int top =
                (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
            draw_menu_message(top, "Current RAM program is modified.");
            draw_menu_option(top + 3, "Keep current program", selected == 0);
            draw_menu_option(top + 4, "Restore SD session", selected == 1);
            draw_menu_option(top + 5, "Cancel", selected == 2);
            const int key = platform::get_char();
            if (key == kKeyUp && selected > 0) --selected;
            else if (key == kKeyDown && selected < 2) ++selected;
            else if (key == kKeyEscape || key == 0x1b) return true;
            else if (key_is_enter(key)) {
                if (selected == 2) return true;
                if (selected == 0) {
                    if (!program_.switch_mode(settings_.storage_mode, false))
                        return false;
                } else {
                    if (!confirm_unsaved_changes()) return true;
                    if (!program_.recover_session(settings_.storage_mode, true)) return false;
                }
                break;
            }
        }
    } else if (action == storage_recovery::ProgramAction::RecoverSession) {
        if (!program_.recover_session(settings_.storage_mode, true)) {
            // No valid session is normal on a fresh card. Preserve the current
            // clean program while creating a new transactional SD workspace.
            if (program_.backend_type() == ProgramBackend::Ram) {
                if (!program_.switch_mode(settings_.storage_mode, false))
                    return false;
            } else if (!program_.resume()) {
                return false;
            }
        }
    }

    set_current_filename(
        *program_.filename() ? program_.filename() : "UNTITLED",
        program_.is_dirty()
    );
    render_status();
    render_function_keys();
    return true;
}

void Repl::menu_sd() {
    menu_window::Lease screen_lease;
    int selected = 0;

    while (true) {
        draw_menu_header(
            "SD CARD",
            "UP/DOWN SELECT  ENTER ACTION  ESC BACK"
        );

        const int top = settings_.status_enabled ? console_layout::status_rows : 0;
        const int first_row = top + 3;

        char row[96] = {};
        std::snprintf(
            row,
            sizeof(row),
            "Card detect : %s",
            storage::card_present() ? "PRESENT" : "NOT PRESENT"
        );
        draw_menu_message(first_row, row);

        std::snprintf(
            row,
            sizeof(row),
            "Mounted     : %s",
            storage::available() ? "YES" : "NO"
        );
        draw_menu_message(first_row + 1, row);

        std::snprintf(
            row,
            sizeof(row),
            "Last status : %s",
            storage::last_error()
        );
        draw_menu_message(first_row + 2, row);

        draw_menu_option(first_row + 5, "Refresh status", selected == 0);
        draw_menu_option(first_row + 6, "Remount SD card", selected == 1);
        draw_menu_option(first_row + 7, "Reload RMBASIC.CFG", selected == 2);

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) {
            --selected;
        } else if (key == kKeyDown && selected < 2) {
            ++selected;
        } else if (key == kKeyEscape || key == 0x1b) {
            return;
        } else if (key_is_enter(key)) {
            if (selected == 0) {
                storage::init();
            } else if (selected == 1) {
                recover_after_sd_remount();
            } else {
                load_settings();
                apply_settings();
                apply_network_settings();
                render_status();
                render_function_keys();
            }
        }
    }
}



void Repl::menu_execution_engine() {
    menu_window::Lease screen_lease;
    int selected=settings_.execution_engine==ExecutionEngine::Native?1:0;
    bool save_failed=false;
    input_hotkeys::EventOwner owner;
    for(;;) {
        draw_menu_header("EXECUTION ENGINE","UP/DOWN SELECT  ENTER APPLY  ESC BACK");
        const int row=(settings_.status_enabled?console_layout::status_rows:0)+4;
        draw_menu_option(row,settings_.execution_engine==ExecutionEngine::VM?"VM *":"VM",selected==0);
        draw_menu_option(row+1,settings_.execution_engine==ExecutionEngine::Native?"Native (ARM) *":"Native (ARM)",selected==1);
        draw_menu_message(row+3,"Integer/Single + shared typed runtime.");
        draw_menu_message(row+4,"Unsupported programs use VM before RUN.");
        draw_menu_message(row+5,"Applies to next RUN. Direct input uses VM.");
        if(save_failed)draw_menu_message(row+7,"Save failed; setting unchanged.");
        const int key=menu_window::get_char();
        if(key<0||owner.begin(key,platform::last_key_repeat()))continue;
        if(key==kKeyEscape||key==0x1b){owner.consume(key);return;}
        if(key==kKeyUp||key==kKeyDown)selected=1-selected;
        if(key_is_enter(key)) {
            owner.consume(key);
            const auto before=settings_.execution_engine;
            settings_.execution_engine=selected?ExecutionEngine::Native:ExecutionEngine::VM;
            if(!save_settings()) {
                settings_.execution_engine=before;
                save_failed=true;
                continue;
            }
            vm_.set_execution_engine(settings_.execution_engine);
            return;
        }
    }
}

void Repl::menu_board_led() {
    menu_window::Lease screen_lease;
    using system_controls::BoardLedMode;
    static const BoardLedMode modes[] = {
        BoardLedMode::Off,
        BoardLedMode::On,
        BoardLedMode::Heartbeat
    };
    static const char* names[] = {"OFF", "ON", "HEARTBEAT"};

    int selected = static_cast<int>(settings_.board_led);
    while (true) {
        draw_menu_header(
            "BOARD LED",
            "UP/DOWN SELECT  ENTER APPLY  ESC BACK"
        );
        const int top =
            settings_.status_enabled ? console_layout::status_rows : 0;
        const int first_row = top + 4;

        for (int i = 0; i < 3; ++i) {
            char option[48] = {};
            std::snprintf(
                option,
                sizeof(option),
                "%-12s%s",
                names[i],
                settings_.board_led == modes[i] ? "*" : ""
            );
            draw_menu_option(first_row + i, option, selected == i);
        }
        draw_menu_message(
            first_row + 6,
            "Pico 2 W LED uses the shared CYW43 device."
        );
        draw_menu_message(
            first_row + 7,
            "HEARTBEAT: 120 ms pulse every second."
        );

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) {
            --selected;
        } else if (key == kKeyDown && selected < 2) {
            ++selected;
        } else if (key == kKeyEscape || key == 0x1b) {
            return;
        } else if (key_is_enter(key)) {
            if (wireless::set_board_led_mode(modes[selected])) {
                settings_.board_led = modes[selected];
                // Persist immediately: Firmware -> Reboot can leave the
                // Control Center without reaching its normal exit save.
                save_settings();
            } else {
                draw_menu_message(first_row + 10, wireless::last_error());
                menu_window::sleep_millis(900);
            }
        }
    }
}

void Repl::command_info() {
    std::unique_ptr<SystemInformation> info(new (std::nothrow) SystemInformation);
    if (!info) { platform::put_string("?OUT OF MEMORY\r\n"); return; }
    collect_system_information(*info);
    platform::put_string("CPB "); platform::put_string(info->value("Version"));
    platform::put_string("\r\n");
    for (const char* label : {"Mode", "Program", "Free RAM / Heap", "Program Storage",
            "SD Card", "Connection", "Playback state", "Audio power"}) {
        if (const char* value = info->value(label)) {
            platform::put_string(label); platform::put_string(" : ");
            platform::put_string(value); platform::put_string("\r\n");
        }
    }
}

void Repl::command_last_error() {
    if (!last_error_.valid) { platform::put_string("No error recorded.\r\n"); return; }
    std::unique_ptr<SystemInformation> info(new (std::nothrow) SystemInformation);
    if (!info) { platform::put_string("?OUT OF MEMORY\r\n"); return; }
    last_error_.append_report(*info);
    for (std::size_t i = 0; i < info->count; ++i) {
        if (info->rows[i].heading) continue;
        platform::put_string(info->rows[i].text); platform::put_string("\r\n");
    }
}

void Repl::collect_system_information(SystemInformation& info) const {
    info.clear();
    info.section("Firmware");
    info.add("Version", "v%s", RMB_VERSION);
    info.add("Mode", "%s", program_.source_mode() == ProgramSourceMode::Structured ? "Structured" : "Classic");
    info.add("Build", "%s", RMB_BUILD_NUMBER);
    info.add("Compiled", "%s %s", __DATE__, __TIME__);
    info.add("Uptime", "%lu sec", static_cast<unsigned long>(platform::monotonic_millis()/1000u));
    info.section("Hardware");
    info.add("MCU", "RP2350");
#ifdef PICO_BOARD
    info.add("Board", "PicoCalc / %s", PICO_BOARD);
#else
    info.add("Board", "PicoCalc / Pico 2 W");
#endif
    info.add("CPU Clock", "%lu MHz", static_cast<unsigned long>(platform::system_clock_hz()/1000000u));
    info.section("Memory");
    info.add("Free RAM / Heap", "N/A (no reliable allocator metric)");
    const auto& ps = psram::info();
    if (ps.available) info.add("PSRAM", "%lu KiB / PIO1 SM%d / %lu MHz",
        static_cast<unsigned long>(ps.size_bytes/1024u), ps.pio_state_machine,
        static_cast<unsigned long>(ps.bus_clock_hz/1000000u));
    else info.add("PSRAM", "Unavailable: %s", ps.error);
    info.add("PSRAM used", "%lu KiB / %lu clients", static_cast<unsigned long>(psram::used_bytes()/1024u),
        static_cast<unsigned long>(psram::active_client_count()));
    for (const auto client : {psram::Client::EditorHistory, psram::Client::ProgramStore,
            psram::Client::SdCache, psram::Client::DirectState, psram::Client::CompiledCache,
            psram::Client::AudioCache, psram::Client::FontCache, psram::Client::TextOverlay}) {
        const auto allocation = psram::allocation(client);
        info.add(psram::client_name(client), "%lu KiB", static_cast<unsigned long>(allocation.allocated_bytes/1024u));
    }
    info.add("Program lines", "%lu / %lu", static_cast<unsigned long>(program_.size()),
        static_cast<unsigned long>(program_.line_capacity()));
    info.add("Line capacity", "%lu chars", static_cast<unsigned long>(program_.line_length_capacity()));
    info.add("SD cache", "%lu KiB H:%lu M:%lu", static_cast<unsigned long>(program_.sd_cache_bytes()/1024u),
        static_cast<unsigned long>(program_.sd_cache_hits()), static_cast<unsigned long>(program_.sd_cache_misses()));
    info.add("Compile cache", "%s %lu KiB H:%lu M:%lu",
        compiled_cache_.valid() && compiled_cache_.revision() == program_.revision() ? "Valid" : "Empty",
        static_cast<unsigned long>(compiled_cache_.allocated_bytes()/1024u),
        static_cast<unsigned long>(compiled_cache_.hits()), static_cast<unsigned long>(compiled_cache_.misses()));
    info.add("Direct state", "%s %lu KiB", vm_.direct_state_bytes() == 0 ? "Empty" :
        vm_.direct_state_in_psram() ? "PSRAM" : "SRAM", static_cast<unsigned long>(vm_.direct_state_bytes()/1024u));
    info.section("Display / Fonts");
    info.add("Runtime Screen","%s",fonts::screen_name(runtime_screen::default_mode));
    info.add("Editor Screen","%s",fonts::screen_name(runtime_screen::editor_mode));
    const auto font=fonts::snapshot();
    info.add("TEXT16 Font","%s",*font.metadata.name ? font.metadata.name : font.filename);
    info.add("Font Source","%s",font.status==fonts::Status::Ready ? "SD" : "Built-in fallback");
    info.add("Font Cache","%s",fonts::cache_name(font.mode));
    info.add("Font Cache KB","%lu",static_cast<unsigned long>(font.cache_bytes/1024));
    info.add("Glyph Count","%lu",static_cast<unsigned long>(font.metadata.glyph_count));
    info.add("Font Status","%s / %s",fonts::status_name(font.status),font.error);
    info.add("Font Load us","%lu",static_cast<unsigned long>(font.load_us));
    info.add("Font hits/misses","%lu / %lu",static_cast<unsigned long>(font.hits),static_cast<unsigned long>(font.misses));
    info.add("Font SD reads","%lu",static_cast<unsigned long>(font.sd_reads));
    info.section("Storage");
    info.add("Internal", "RAM program store (no internal filesystem)");
    // available/owner/busy are cached; card_present() reconfigures GPIO, so do not call it.
    info.add("SD Card", "%s", storage::available() ? "Ready" : "Not mounted / unavailable to firmware");
    info.add("SD owner", "%s", storage::owner_name());
    info.add("SD access", "%s", storage::busy() ? "Busy" : "Idle");
    info.add("Program Storage", "%s / %s", program_.backend_type() == ProgramBackend::Sd ? "SD" : "Internal RAM",
        program_.suspended() ? "Suspended" : "Ready");
    info.add("Program", "%s%s", *current_filename_ ? current_filename_ : "(unsaved)", program_modified() ? " *" : "");
    info.add("USB device", "%s", usb_device::usb_connected() ? "Mounted" : "Not mounted");
    info.add("USB MSC", "%s / %s", usb_msc::active() ? "Active" : "Inactive",
        usb_msc::host_ejected() ? "Ejected" : usb_msc::media_present() ? "Present" : "Withdrawn");
    info.section("Network");
    info.add("Wi-Fi setting", "%s", settings_.wifi_enabled ? "Enabled" : "Disabled");
    const bool connected = network::connected();
    info.add("Connection", "%s", connected ? "Connected" : "Disconnected");
    char ip[32] = {};
    const bool ip_available = connected && network::get_ip(ip, sizeof(ip));
    info.add("SSID", "%s", connected && ip_available ? network::current_ssid() : "-");
    info.add("IP Address", "%s", ip_available ? ip : "-");
    info.add("NTP Server", "%s", settings_.wifi_ntp_server);
    info.add("NTP last result", "%s", ntp_sync_status_);
    info.add("NTP last server", "%s", *ntp_sync_server_ ? ntp_sync_server_ : "-");
    info.section("Serial");
    info.add("USB CDC", "%s", platform::usb_cdc_ready() ? "Ready (host open)" : "Not open / disconnected");
    info.add("Serial transfer", "%s", platform::serial_transfer_active() ? "Busy" : "Idle");
    info.add("Console", "%s", console_name(settings_.console_mode));
    const auto serial = platform::serial_transfer_performance();
    info.add("USB setting", "CDC virtual serial / bulk %s", serial.usb_cdc_bulk ? "On" : "Off");
    info.add("UART transfer", "%lu bps / %s", static_cast<unsigned long>(serial.uart_baud),
        platform::uart_rx_mode_name(serial.uart_rx_mode));
    info.section("Audio");
    const auto audio = platform::audio_diagnostics();
    info.add("Playback state", "%s", audio.state);
    info.add("Audio power", "%s", audio.power_state);
    info.add("Source", "%s", audio.source);
    info.add("Current file", "%s", audio.file_active ? audio.file : "-");
    info.add("Volumes", "Master:%d PLAY:%d WAV/MP3:%d", platform::audio_volume(),
        platform::audio_play_volume(), platform::audio_wav_volume());
    info.add("Underruns", "%lu", static_cast<unsigned long>(platform::audio_underruns()));
    info.add("Last audio error", "%s", platform::audio_last_error());
    info.section("Keyboard");
    const auto keyboard = platform::get_internal_keyboard_diagnostics(false);
    info.add("Internal", "%s", keyboard.status);
    if (!keyboard.bios_reply_received) info.add("BIOS", "Unavailable (cached)");
    else if (!keyboard.bios_version) info.add("BIOS", "Unreported");
    else info.add("BIOS", "0x%02X", static_cast<unsigned>(keyboard.bios_version));
    info.add("I2C", "%s", keyboard.last_error);
    info.add("Error / recovery", "E:%lu C:%lu R:%lu/%lu", static_cast<unsigned long>(keyboard.total_errors),
        static_cast<unsigned long>(keyboard.consecutive_errors), static_cast<unsigned long>(keyboard.recoveries),
        static_cast<unsigned long>(keyboard.recovery_attempts));
    info.add("Boot phase", "%s A:%lu", keyboard.startup_phase, static_cast<unsigned long>(keyboard.startup_attempts));
    info.add("Cached bus lines", "SDA:%d SCL:%d ever ready:%s", keyboard.sda_high ? 1 : 0,
        keyboard.scl_high ? 1 : 0, keyboard.ever_ready ? "Yes" : "No");
    info.add("First key try", "%s %lu ms", keyboard.first_try_recorded ? "At" : "Not recorded",
        static_cast<unsigned long>(keyboard.first_try_ms));
    info.add("First key ACK", "%s %lu ms", keyboard.first_ack_recorded ? "At" : "Not recorded",
        static_cast<unsigned long>(keyboard.first_ack_ms));
    info.add("Last RUN", "%lu ms", static_cast<unsigned long>(last_run_ms_));
    last_error_.append_report(info);
}

void Repl::menu_system_info(bool diagnostics) {
    menu_window::Lease screen_lease;
    // Avoid putting a multi-KiB snapshot on the RP2350 foreground stack.
    std::unique_ptr<SystemInformation> info(new (std::nothrow) SystemInformation);
    if (!info) {
        draw_menu_header("SYSTEM INFORMATION", "ESC BACK");
        draw_menu_message(5, "NOT ENOUGH MEMORY FOR DIAGNOSTICS");
        input_hotkeys::EventOwner allocation_owner;
        while(true) {
            const int key=menu_window::get_char();
            if(key<0 || allocation_owner.begin(key,platform::last_key_repeat())) continue;
            allocation_owner.consume(key);return;
        }
    }
    collect_system_information(*info);
    constexpr std::size_t page_rows = 26;
    constexpr std::size_t page_columns = menu_window::columns;
    std::size_t page = 0;
    if (diagnostics) {
        for (std::size_t i=0, lines=0; i<info->count; ++i) {
            if (!std::strcmp(info->rows[i].text, "Runtime / Last Error")) { page=lines/page_rows; break; }
            lines += std::max<std::size_t>(1, (std::strlen(info->rows[i].text)+page_columns-1)/page_columns);
        }
    }
    const char* notice = "Snapshot captured; R refresh";
    input_hotkeys::EventOwner info_owner;
    while (true) {
        const std::size_t pages = (info->screen_line_count(page_columns) + page_rows - 1)/page_rows;
        if (page >= pages) page = pages-1;
        char title[64];
        std::snprintf(title, sizeof(title), "%s %u/%u", diagnostics ? "DIAGNOSTICS" : "SYSTEM INFORMATION", static_cast<unsigned>(page+1), static_cast<unsigned>(pages));
        draw_menu_header(title, "LEFT/RIGHT PAGE  R REFRESH  S SEND  ESC BACK");
        const int first = (settings_.status_enabled ? console_layout::status_rows : 0) + 3;
        for (std::size_t i=0; i<page_rows; ++i) {
            const auto at = page*page_rows+i;
            char text[54] = {};
            info->screen_line(at, text, sizeof(text),page_columns);
            draw_menu_message(first+static_cast<int>(i), text);
        }
        draw_menu_message(first+static_cast<int>(page_rows)+1, notice);
        const int key = menu_window::get_char();
        if(key<0 || info_owner.begin(key,platform::last_key_repeat())) continue;
        if (key == kKeyLeft) page = page ? page-1 : pages-1;
        else if (key == kKeyRight) page = (page+1)%pages;
        else if (key == 'r' || key == 'R') { info_owner.consume(key);collect_system_information(*info); notice = "Snapshot refreshed"; }
        else if (key == 's' || key == 'S') {
            info_owner.consume(key);
            const auto result = platform::begin_usb_diagnostic();
            if (result == platform::DiagnosticSerialResult::Busy) notice = "Serial busy - report not sent";
            else if (result == platform::DiagnosticSerialResult::Unavailable) notice = "USB CDC not open - report not sent";
            else {
                const bool ok = info->render_serial([](const char* text, void*) {
                    return platform::write_usb_diagnostic(text);
                }, nullptr);
                platform::end_usb_diagnostic();
                notice = ok ? "Snapshot sent to USB Serial" : "USB disconnected - report may be incomplete";
            }
        } else if (key_is_enter(key) || key == kKeyEscape || key == 0x1b || key == kKeyHome) { info_owner.consume(key);return; }
    }
}

void Repl::menu_psram_diagnostics() {
    menu_window::Lease screen_lease;
    static const char* items[] = {
        "Quick test (1 MiB)",
        "Full detected capacity",
        "Full stress (3 passes)",
        "Re-run hardware probe",
        "Back"
    };
    int selected = 0;
    while (true) {
        draw_menu_header(
            "PICOCALC PSRAM DIAGNOSTICS",
            "UP/DOWN SELECT  ENTER RUN  ESC BACK"
        );
        const int top = settings_.status_enabled
            ? console_layout::status_rows : 0;
        const int first_row = top + 4;
        const auto& device = psram::info();
        char text[80] = {};
        if (device.available) {
            std::snprintf(
                text, sizeof(text),
                "%lu KiB, profile %d, ID %02X %02X %02X, %lu MHz",
                static_cast<unsigned long>(device.size_bytes / 1024u),
                device.selected_probe_attempt + 1,
                device.manufacturer_id,
                device.known_good_die,
                device.electronic_id,
                static_cast<unsigned long>(device.bus_clock_hz / 1000000u));
        } else {
            std::snprintf(text, sizeof(text), "Unavailable: %s", device.error);
        }
        draw_menu_message(first_row, text);
        draw_menu_message(
            first_row + 1, "Probe: F=falling/fudge, N=normal, read=0B/03");
        for (std::size_t i = 0; i < psram::kMaximumProbeAttempts; ++i) {
            if (i >= device.probe_attempt_count) {
                draw_menu_message(
                    first_row + 2 + static_cast<int>(i), "");
                continue;
            }
            const auto& attempt = device.probe_attempts[i];
            std::snprintf(
                text, sizeof(text),
                "%c%lu %2luM %c %s I:%02X%02X%02X R:%02X%02X%02X%02X %s",
                device.selected_probe_attempt == static_cast<int>(i) ? '*' : ' ',
                static_cast<unsigned long>(i + 1),
                static_cast<unsigned long>(attempt.bus_clock_hz / 1000000u),
                attempt.falling_edge_fudge ? 'F' : 'N',
                attempt.fast_read ? "0B" : "03",
                attempt.manufacturer_id,
                attempt.known_good_die,
                attempt.electronic_id,
                attempt.readback[0],
                attempt.readback[1],
                attempt.readback[2],
                attempt.readback[3],
                attempt.passed ? "PASS" : "FAIL");
            draw_menu_message(
                first_row + 2 + static_cast<int>(i), text);
        }
        const int option_row = first_row + 11;
        for (int i = 0; i < 5; ++i)
            draw_menu_option(option_row + i, items[i], selected == i);
        draw_menu_message(
            option_row + 6,
            "Probe touches only the final 16 PSRAM bytes and restores them."
        );

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) { --selected; continue; }
        if (key == kKeyDown && selected < 4) { ++selected; continue; }
        if (key == kKeyEscape || key == 0x1b ||
            (key_is_enter(key) && selected == 4)) return;
        if (!key_is_enter(key)) continue;
        if (selected == 3) {
            // The SD read cache is disposable. Release it so a hardware
            // reprobe is not blocked by a transient PSRAM client.
            program_.release_sd_cache();
            compiled_cache_.invalidate();
            draw_menu_message(option_row + 7, "Probing PicoCalc PSRAM...");
            { menu_window::Suspend windows;(void)psram::reprobe(); }
            continue;
        }
        if (!device.available) {
            draw_menu_message(option_row + 7, device.error);
            menu_window::get_char();
            continue;
        }

        draw_menu_header(
            selected == 0 ? "RUN QUICK PSRAM TEST?" :
            selected == 1 ? "RUN FULL PSRAM TEST?" :
                            "RUN 3-PASS PSRAM STRESS?",
            "ENTER CONFIRM  ESC CANCEL"
        );
        draw_menu_message(
            first_row + 1,
            "PSRAM contents will be overwritten with test patterns."
        );
        draw_menu_message(
            first_row + 2,
            selected == 0
                ? "Range: first 1 MiB."
                : "Range: all detected PSRAM; this can take a while."
        );
        if (!key_is_enter(menu_window::get_char())) continue;

        // Diagnostics are destructive and exclusive. The SD cache is
        // reconstructable, so release it before claiming the full device.
        program_.release_sd_cache();
        compiled_cache_.invalidate();
        psram::DiagnosticResult result;
        int completed_passes = 0;
        {
        menu_window::Suspend windows;
        platform::clear_lcd_color(0x000000);
        menu_window::row(
            0, "PSRAM DIAGNOSTIC RUNNING", 0xffffff, 0x203060);
        auto progress = [](
            const char* stage,
            std::uint32_t completed,
            std::uint32_t total,
            void*
        ) {
            char line[80] = {};
            const unsigned percent = total == 0 ? 0 :
                static_cast<unsigned>((
                    static_cast<std::uint64_t>(completed) * 100u) / total);
            std::snprintf(
                line, sizeof(line), "%-20s %3u%%", stage, percent);
            menu_window::row(5, line, 0xffff80, 0x000000);
        };
        const std::uint32_t requested = selected == 0
            ? 1024u * 1024u : device.size_bytes;
        const int requested_passes = selected == 2 ? 3 : 1;
        for (; completed_passes < requested_passes; ++completed_passes) {
            if (!psram::run_diagnostic(
                    requested, result, progress, nullptr)) break;
        }

        }
        const int requested_passes = selected == 2 ? 3 : 1;
        draw_menu_header("PSRAM DIAGNOSTIC RESULT","PRESS ANY KEY");
        menu_window::row(
            0,
            result.passed ? "PSRAM DIAGNOSTIC: PASS"
                          : "PSRAM DIAGNOSTIC: FAIL",
            result.passed ? 0x80ff80 : 0xff8080,
            0x203060);
        std::snprintf(
            text, sizeof(text), "Range           %lu KiB",
            static_cast<unsigned long>(result.tested_bytes / 1024u));
        menu_window::row(4, text, 0xffffff, 0x000000);
        std::snprintf(
            text, sizeof(text), "Passes          %d / %d",
            completed_passes, requested_passes);
        menu_window::row(5, text, 0xffffff, 0x000000);
        std::snprintf(
            text, sizeof(text), "Write           %lu KiB/s (%lu us)",
            static_cast<unsigned long>(result.write_bytes_per_second / 1024u),
            static_cast<unsigned long>(result.write_microseconds));
        menu_window::row(6, text, 0xffffff, 0x000000);
        std::snprintf(
            text, sizeof(text), "Read            %lu KiB/s (%lu us)",
            static_cast<unsigned long>(result.read_bytes_per_second / 1024u),
            static_cast<unsigned long>(result.read_microseconds));
        menu_window::row(7, text, 0xffffff, 0x000000);
        std::snprintf(
            text, sizeof(text), "CRC32           %08lX / %08lX",
            static_cast<unsigned long>(result.expected_crc32),
            static_cast<unsigned long>(result.actual_crc32));
        menu_window::row(8, text, 0xffffff, 0x000000);
        std::snprintf(
            text, sizeof(text), "Errors          %lu  Stage: %s",
            static_cast<unsigned long>(result.error_count),
            result.failed_stage);
        menu_window::row(9, text, 0xffffff, 0x000000);
        if (!result.passed && result.error_count != 0) {
            std::snprintf(
                text, sizeof(text), "First failure   0x%06lX",
                static_cast<unsigned long>(result.first_failure));
            menu_window::row(10, text, 0xffffff, 0x000000);
        }
        menu_window::row(
            11, "Sequential benchmark (KiB/s):", 0xa0a0a0, 0x000000);
        for (std::size_t i = 0; i < result.benchmark_count; ++i) {
            const auto& sample = result.benchmarks[i];
            std::snprintf(
                text, sizeof(text), "%4lu KiB  W %7lu  R %7lu",
                static_cast<unsigned long>(sample.bytes / 1024u),
                static_cast<unsigned long>(
                    sample.sequential_write_bytes_per_second / 1024u),
                static_cast<unsigned long>(
                    sample.sequential_read_bytes_per_second / 1024u));
            menu_window::row(
                12 + static_cast<int>(i), text, 0xffffff, 0x000000);
        }
        if (result.benchmark_count != 0) {
            const auto& sample =
                result.benchmarks[result.benchmark_count - 1];
            std::snprintf(
                text, sizeof(text), "Random 4B ops/s  W %lu  R %lu",
                static_cast<unsigned long>(
                    sample.random_write_operations_per_second),
                static_cast<unsigned long>(
                    sample.random_read_operations_per_second));
            menu_window::row(18, text, 0xffffff, 0x000000);
        }
        menu_window::row(
            21, "PRESS ANY KEY", 0xa0a0a0, 0x000000);
        menu_window::get_char();
    }
}

void Repl::menu_program_storage() {
    menu_window::Lease screen_lease;
    auto message = [&](const char* text) {
        menu_window::Lease dialog;
        draw_menu_header("PROGRAM STORAGE", "ENTER / ESC BACK");
        draw_menu_message((settings_.status_enabled ? console_layout::status_rows : 0)+4,text);
        while (true) { int k=menu_window::get_char(); if(key_is_enter(k)||k==kKeyEscape||k==0x1b) break; }
    };
    auto save_as = [&]() {
        char name[80] = {};
        if(!prompt_text("SAVE AS (BAS filename)",name,sizeof(name))) return false;
        if(storage::program_exists(name) && !confirm_program_overwrite(name)) return false;
        if(!save_program_as(name)) {message(storage::last_error());return false;}
        return true;
    };
    auto discard_confirm = [&]() {
        menu_window::Lease dialog;
        draw_menu_header("DISCARD CURRENT PROGRAM?", "D DISCARD   ESC CANCEL");
        draw_menu_message((settings_.status_enabled ? console_layout::status_rows : 0)+4,
                          "Saved BAS files will be kept.");
        while(true) {int k=menu_window::get_char(); if(k=='d'||k=='D') return true; if(k==kKeyEscape||k==0x1b) return false;}
    };
    int selected=0;
    const char* items[]={"Storage Mode","Save As","New Program","Resume SD Storage","Back"};
    while(true) {
        program_.ready();
        draw_menu_header("PROGRAM STORAGE", "UP/DOWN SELECT   ENTER   ESC BACK");
        int top=(settings_.status_enabled ? console_layout::status_rows : 0)+3;
        char row[96];
        std::snprintf(row,sizeof(row),"Mode : %s",ProgramStore::mode_name(program_.mode()));draw_menu_message(top,row);
        const char* active_backend =
            program_.backend_type()==ProgramBackend::Sd
                ? "SD CARD"
                : (program_.internal_psram_extended()
                    ? "INTERNAL PSRAM" : "INTERNAL SRAM FALLBACK");
        std::snprintf(
            row,sizeof(row),"Active : %s%s",
            active_backend,
            program_.suspended()?" (SUSPENDED)":"");
        draw_menu_message(top+1,row);
        std::snprintf(row,sizeof(row),"SD : %s",storage::card_present()?(storage::available()?"READY":"NOT MOUNTED"):"NOT AVAILABLE");draw_menu_message(top+2,row);
        char program_label[80]={};
        if(has_current_filename())file_paths::compact_root_path(current_filename_,44-(program_modified()?1u:0u),
            file_paths::CompactPathPolicy::ProgramName,program_label,sizeof(program_label));
        else std::snprintf(program_label,sizeof(program_label),"UNTITLED");
        std::snprintf(row,sizeof(row),"Program: %s%s",program_label,program_modified()?"*":"");draw_menu_message(top+3,row);
        std::snprintf(
            row,sizeof(row),
            "Lines: %lu/%lu  Max body: %lu",
            static_cast<unsigned long>(program_.size()),
            static_cast<unsigned long>(program_.line_capacity()),
            static_cast<unsigned long>(program_.line_length_capacity()));
        draw_menu_message(top+4,row);
        for(int i=0;i<5;++i) draw_menu_option(top+7+i,items[i],selected==i);
        int k=menu_window::get_char();
        if(k==kKeyEscape||k==0x1b||k==kKeyHome) return;
        if(k==kKeyUp&&selected>0) --selected;
        if(k==kKeyDown&&selected<4) ++selected;
        if(!key_is_enter(k)) continue;
        if(selected==4) return;
        if(selected==1) {save_as();continue;}
        if(selected==2) {
            if(!confirm_unsaved_changes()) continue;
            if(!program_.clear()) message(program_.error());
            else {vm_.clear_direct_state();set_current_filename("UNTITLED",false);}
            continue;
        }
        if(selected==3) {message(program_.resume()?"PROGRAM STORAGE READY":program_.error());continue;}
        int choice=static_cast<int>(program_.mode());bool cancelled=false;
        while(true) {
            draw_menu_header("STORAGE MODE", "UP/DOWN SELECT   ENTER   ESC CANCEL");
            for(int i=0;i<3;++i) draw_menu_option(top+i,ProgramStore::mode_name(static_cast<ProgramStorageMode>(i)),choice==i);
            k=menu_window::get_char();
            if(k==kKeyEscape||k==0x1b) {cancelled=true;break;}
            if(k==kKeyUp&&choice>0) --choice;
            if(k==kKeyDown&&choice<2) ++choice;
            if(key_is_enter(k)) break;
        }
        if(cancelled) continue;
        auto mode=static_cast<ProgramStorageMode>(choice);
        bool to_sd=mode==ProgramStorageMode::SdCard || (mode==ProgramStorageMode::Auto&&storage::available()&&storage::card_present());
        if(to_sd && (!storage::available()||!storage::card_present())) {message("SD CARD NOT AVAILABLE");continue;}
        bool discard=false;
        if(program_.suspended()) {
            if(to_sd) {message("Reinsert card; select Resume SD Storage.");continue;}
            if(!discard_confirm()) continue;
            discard=true;
        } else if(to_sd&&program_.backend_type()==ProgramBackend::Ram&&program_modified()) {
            draw_menu_header("RAM PROGRAM HAS BEEN MODIFIED", "S SAVE   D DISCARD   ESC CANCEL");
            draw_menu_message(top,"Save to SD card before switching?");
            while(true) {
                k=menu_window::get_char();
                if(k=='s'||k=='S') {cancelled=!save_as();break;}
                if(k=='d'||k=='D') {discard=true;break;}
                if(k==kKeyEscape||k==0x1b) {cancelled=true;break;}
            }
            if(cancelled) continue;
        }
        if(!program_.switch_mode(mode,discard)) {message(program_.error());continue;}
        settings_.storage_mode=mode;
        if(discard) {set_current_filename("UNTITLED",false);vm_.clear_direct_state();}
        save_settings();
    }
}

bool Repl::confirm_program_overwrite(const char* filename) {
    menu_window::Lease dialog;
    int selected = 0; // Cancel is intentionally the safe default.
    input_hotkeys::EventOwner overwrite_owner;
    while (true) {
        draw_menu_header(
            "PROGRAM FILE ALREADY EXISTS",
            "UP/DOWN SELECT   ENTER OK   ESC CANCEL"
        );
        const int top =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 3;
        char text[96] = {};
        char path[file_paths::display_capacity]={};file_paths::format_root_path(filename,path,sizeof(path));
        std::snprintf(text,sizeof(text),"%.53s",path);draw_menu_message(top,text);
        draw_menu_message(top+1,std::strlen(path)>53?path+53:"");
        draw_menu_option(top + 2, "Cancel", selected == 0);
        draw_menu_option(top + 3, "Overwrite", selected == 1);

        const int key = menu_window::get_char();
        if(key<0 || overwrite_owner.begin(key,platform::last_key_repeat())) continue;
        if (key == kKeyUp || key == kKeyDown) {
            selected = 1 - selected;
        } else if (key_is_enter(key)) {
            overwrite_owner.consume(key);return selected == 1;
        } else if (key == kKeyEscape || key == 0x1b || key == kKeyHome) {
            overwrite_owner.consume(key);return false;
        }
    }
}

void Repl::menu_save_program(bool save_as) {
    menu_window::Lease screen_lease;
    auto wait_message = [&](const char* title, const char* text) {
        menu_window::Lease dialog;
        draw_menu_header(title, "ENTER / ESC BACK");
        draw_menu_message(
            (settings_.status_enabled ? console_layout::status_rows : 0) + 4,
            text
        );
        input_hotkeys::EventOwner save_notice_owner;
        while (true) {
            const int key = menu_window::get_char();
            if(key<0 || save_notice_owner.begin(key,platform::last_key_repeat())) continue;
            if (key_is_enter(key) || key == kKeyEscape ||
                key == 0x1b || key == kKeyHome) { save_notice_owner.consume(key);return; }
        }
    };

    if (!save_as && has_current_filename()) {
        if (!save_current_program()) {
            wait_message("SAVE PROGRAM", storage::last_error());
            return;
        }
        char text[96] = {};
        char label[80];file_paths::compact_root_path(program_.filename(),47,
            file_paths::CompactPathPolicy::FullName,label,sizeof(label));
        std::snprintf(text, sizeof(text), "SAVED %s", label);
        wait_message("SAVE PROGRAM", text);
        return;
    }

    char filename[kFilenameSize] = {};
    if (!prompt_text(
            "SAVE PROGRAM AS\r\nFilename: ",
            filename,
            sizeof(filename))) return;

    if (storage::program_exists(filename) &&
        !confirm_program_overwrite(filename)) return;

    if (!save_program_as(filename)) {
        wait_message("SAVE PROGRAM AS", storage::last_error());
        return;
    }

    char text[96] = {};
    char label[80];file_paths::compact_root_path(program_.filename(),47,
            file_paths::CompactPathPolicy::FullName,label,sizeof(label));
        std::snprintf(text, sizeof(text), "SAVED %s", label);
    wait_message("SAVE PROGRAM AS", text);
}

void Repl::service_background() {
    platform::audio_service();
    wireless::service_board_led();
    network::operation_poll();
    bluetooth_manager::service();
    bluetooth_files::poll();

    if (compiled_cache_.valid() &&
        compiled_cache_.revision() != program_.revision()) {
        compiled_cache_.invalidate();
    }

    storage::poll();

    switch (storage::take_usb_event()) {
    case storage::UsbEvent::ReturnedToFirmware:
        usb_msc::set_media_present(false);
        if (program_.backend_type() == ProgramBackend::Sd && program_.suspended()) {
            if (program_.resume_after_usb()) {
                program_dirty_ = false;
                program_.set_dirty(false);
            }
        }
        break;
    case storage::UsbEvent::UnsafeDisconnect:
    case storage::UsbEvent::CardRemoved:
    case storage::UsbEvent::IoError:
        usb_msc::set_media_present(false);
        break;
    case storage::UsbEvent::None:
        break;
    }
}

void Repl::menu_usb_storage() {
    menu_window::Lease screen_lease;
    auto wait_message = [&](const char* text) {
        menu_window::Lease dialog;
        draw_menu_header("USB STORAGE", "ENTER / ESC BACK");
        const int row =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 7;
        draw_menu_message(row, text);
        while (true) {
            const int key = menu_window::get_char();
            if (key_is_enter(key) || key == kKeyEscape || key == 0x1b) return;
        }
    };

    auto draw_options = [&](int first_row,
                            const usb_storage_menu::Model& model,
                            std::size_t selected) {
        // Always repaint every option slot. State changes must not leave an
        // old Enable/Back row behind on the cached Control Center screen.
        for (std::size_t i = 0; i < 3; ++i) {
            draw_menu_option(first_row + static_cast<int>(i),
                             i < model.count ? model.items[i] : "",
                             i < model.count && i == selected);
        }
    };

    auto confirm_force_disconnect = [&]() {
        menu_window::Lease dialog;
        draw_menu_header("FORCE USB STORAGE DISCONNECT?",
                         "UP/DOWN SELECT  ENTER  ESC CANCEL");
        const int top =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 3;
        draw_menu_message(top, "The host may have pending writes.");
        draw_menu_message(top + 1, "Filesystem data may be lost.");
        const auto model = usb_storage_menu::force_confirmation();
        std::size_t selected = model.default_selection; // Cancel
        while (true) {
            draw_options(top + 5, model, selected);
            const int key = menu_window::get_char();
            if (key == kKeyEscape || key == 0x1b || key == kKeyHome) return false;
            if (key == kKeyDown || key == kKeyUp)
                selected = selected == 0 ? 1 : 0;
            if (key_is_enter(key)) return selected == 1;
        }
    };

    while (true) {
        service_background();
        const int top =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 3;
        const int option_row = top + 9;
        draw_menu_header("USB STORAGE", "UP/DOWN SELECT  ENTER  ESC BACK");

        char row[96] = {};
        std::snprintf(row, sizeof(row), "USB CDC       %s",
                      usb_device::usb_connected() ? "CONNECTED" : "NOT CONNECTED");
        draw_menu_message(top, row);

        const storage::Owner owner = storage::owner();
        const char* mass_storage = owner == storage::Owner::UsbHost ? "ACTIVE" :
                                   owner == storage::Owner::Transition ? "STOPPING" :
                                   owner == storage::Owner::Unavailable ? "ERROR" : "OFF";
        std::snprintf(row, sizeof(row), "Mass Storage  %s", mass_storage);
        draw_menu_message(top + 1, row);
        std::snprintf(row, sizeof(row), "SD Card       %s", storage::owner_name());
        draw_menu_message(top + 2, row);
        draw_menu_message(top + 5, "");
        draw_menu_message(top + 6, "");

        usb_storage_menu::State state = usb_storage_menu::State::Off;
        if (owner == storage::Owner::UsbHost) state = usb_storage_menu::State::Active;
        else if (owner == storage::Owner::Transition) state = usb_storage_menu::State::Transition;
        else if (owner == storage::Owner::Unavailable) state = usb_storage_menu::State::Unavailable;
        const auto model = usb_storage_menu::model(state);
        std::size_t selected = model.default_selection;

        if (state == usb_storage_menu::State::Active) {
            draw_menu_message(top + 5, usb_msc::host_ejected()
                ? "USB disk ejected. Return is safe."
                : "Eject the USB disk on the host before Return.");
            while (true) {
                draw_options(option_row, model, selected);
                const int key = menu_window::get_char();
                if (key == kKeyEscape || key == 0x1b || key == kKeyHome) return;
                if (key == kKeyDown) selected = (selected + 1) % model.count;
                if (key == kKeyUp) selected = (selected + model.count - 1) % model.count;
                if (!key_is_enter(key)) continue;
                if (selected == 2) return;
                if (selected == 0) {
                    if (!usb_msc::host_ejected()) {
                        wait_message("PLEASE EJECT USB DISK ON HOST FIRST");
                        break;
                    }
                    usb_msc::set_media_present(false);
                    if (!storage::request_usb_safe_return(true)) {
                        wait_message("USB STORAGE RETURN FAILED");
                        break;
                    }
                    service_background();
                    wait_message(program_.suspended()
                        ? program_.error() : "SD CARD RETURNED TO CPB");
                    break;
                }
                if (!confirm_force_disconnect()) break;
                // Only the MSC medium is withdrawn. The composite USB device
                // and CDC console remain mounted and enumerated.
                usb_msc::set_media_present(false);
                if (!storage::request_usb_force_return()) {
                    wait_message("USB STORAGE DISCONNECT FAILED");
                    break;
                }
                service_background();
                wait_message(program_.suspended()
                    ? program_.error() : "SD CARD RETURNED TO CPB");
                break;
            }
            continue;
        }

        if (state == usb_storage_menu::State::Transition) {
            draw_menu_message(top + 5, "Finishing USB storage return...");
            draw_options(option_row, model, selected);
            const int key = menu_window::get_char();
            if (key_is_enter(key) || key == kKeyEscape || key == 0x1b || key == kKeyHome) return;
            continue;
        }

        if (state == usb_storage_menu::State::Unavailable) {
            draw_menu_message(top + 5, storage::last_error());
            draw_menu_message(top + 6, "Check/reinsert the SD card, then recover.");
            while (true) {
                draw_options(option_row, model, selected);
                const int key = menu_window::get_char();
                if (key == kKeyEscape || key == 0x1b || key == kKeyHome) return;
                if (key == kKeyDown || key == kKeyUp) selected = selected == 0 ? 1 : 0;
                if (!key_is_enter(key)) continue;
                if (selected == 1) return;
                if (!storage::recover_firmware_ownership()) {
                    wait_message(storage::last_error());
                } else {
                    service_background();
                    wait_message(program_.suspended() ? program_.error() : "SD CARD RETURNED TO CPB");
                }
                break;
            }
            continue;
        }

        draw_menu_message(top + 5, "Expose the complete SD card to the computer.");
        draw_menu_message(top + 6, "CPB SD access is disabled until returned.");
        while (true) {
            draw_options(option_row, model, selected);
            const int key = menu_window::get_char();
            if (key == kKeyEscape || key == 0x1b || key == kKeyHome) return;
            if (key == kKeyDown || key == kKeyUp) selected = selected == 0 ? 1 : 0;
            if (!key_is_enter(key)) continue;
            if (selected == 1) return;

            bool cancelled = false;
            if (program_.backend_type() == ProgramBackend::Sd &&
                (program_dirty_ || program_.is_dirty())) {
                draw_menu_header("SD PROGRAM MODIFIED", "S SAVE  D DISCARD  ESC CANCEL");
                draw_menu_message(top + 3, "Resolve changes before USB host ownership.");
                while (true) {
                    const int choice = menu_window::get_char();
                    if (choice == kKeyEscape || choice == 0x1b) {
                        cancelled = true;
                        break;
                    }
                    if (choice == 's' || choice == 'S') {
                        char name[80] = {};
                        const char* target = program_.filename();
                        if (!target || !*target) {
                            if (!prompt_text("SAVE AS (BAS filename)", name, sizeof(name))) {
                                cancelled = true;
                                break;
                            }
                            target = name;
                        }
                        if (!storage::save_program(target, program_)) {
                            wait_message(storage::last_error());
                            cancelled = true;
                        } else {
                            set_current_filename(program_.filename(), false);
                        }
                        break;
                    }
                    if (choice == 'd' || choice == 'D') {
                        const char* backing = program_.filename();
                        if (backing && *backing) {
                            char saved_name[80] = {};
                            std::snprintf(saved_name, sizeof(saved_name), "%s", backing);
                            vm_.close_direct_files();
                            if (!storage::load_program(saved_name, program_)) {
                                wait_message(storage::last_error());
                                cancelled = true;
                            } else {
                                set_current_filename(program_.filename(), false);
                            }
                        } else if (!program_.clear()) {
                            wait_message(program_.error());
                            cancelled = true;
                        } else {
                            set_current_filename("UNTITLED", false);
                        }
                        break;
                    }
                }
            }
            if (cancelled) break;

            platform::audio_stop();
            bool suspended = false;
            if (program_.backend_type() == ProgramBackend::Sd) {
                if (!program_.suspend_for_usb()) {
                    wait_message(program_.error());
                    break;
                }
                suspended = true;
            }
            if (!storage::begin_usb_host_ownership()) {
                if (suspended) program_.cancel_usb_suspend();
                wait_message(storage::last_error());
                break;
            }
            if (!usb_msc::set_media_present(true)) {
                storage::request_usb_force_return();
                storage::poll();
                service_background();
                wait_message("USB MEDIA START FAILED");
                break;
            }
            break;
        }
    }
}


void Repl::menu_bluetooth_devices() {
    menu_window::Lease screen_lease;
    // Reused by list/actions; keep 32-entry snapshots off the embedded stack.
    static bluetooth_manager::PairedDeviceInfo current[32];
    if (!bluetooth_manager::enabled()) {
        draw_menu_header("PAIRED BLUETOOTH DEVICES", "ENTER / ESC BACK");
        const int row =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 5;
        draw_menu_message(row, "Enable Bluetooth first.");
        while (true) {
            const int key = menu_window::get_char();
            if (key_is_enter(key) || key == kKeyEscape ||
                key == 0x1b || key == kKeyHome) return;
        }
    }

    auto format_address = [](const std::uint8_t address[6],
                             char* output, std::size_t capacity) {
        std::snprintf(
            output, capacity,
            "%02X:%02X:%02X:%02X:%02X:%02X",
            static_cast<unsigned>(address[0]),
            static_cast<unsigned>(address[1]),
            static_cast<unsigned>(address[2]),
            static_cast<unsigned>(address[3]),
            static_cast<unsigned>(address[4]),
            static_cast<unsigned>(address[5])
        );
    };

    auto confirm_forget = [&](const bluetooth_manager::PairedDeviceInfo& device) {
        menu_window::Lease dialog;
        char address[24] = {};
        format_address(device.address, address, sizeof(address));
        int selected = 0; // Cancel by default.
        while (true) {
            draw_menu_header(
                "FORGET BLUETOOTH DEVICE?",
                "UP/DOWN SELECT  ENTER  ESC CANCEL"
            );
            const int top =
                (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
            draw_menu_message(top, address);
            draw_menu_message(
                top + 1,
                "This device must be paired again."
            );
            draw_menu_option(top + 4, "Cancel", selected == 0);
            draw_menu_option(top + 5, "Forget this device", selected == 1);

            const int key = menu_window::get_char();
            if (key == kKeyEscape || key == 0x1b || key == kKeyHome) {
                return false;
            }
            if (key == kKeyUp || key == kKeyDown) {
                selected = 1 - selected;
                continue;
            }
            if (key_is_enter(key)) return selected == 1;
        }
    };


    auto forget = [&](const bluetooth_manager::PairedDeviceInfo& device) {
        return device.profile == bluetooth::Profile::BleKeyboard
            ? bluetooth_hid_ble::forget_paired_keyboard(device.address, device.address_type)
            : bluetooth_manager::forget_paired_device(device.address);
    };

    auto wait_for_connect = [&](const bluetooth_manager::PairedDeviceInfo& device) {
        menu_window::Lease dialog;
        const bool ble = device.profile == bluetooth::Profile::BleKeyboard;
        const bool started = ble
            ? bluetooth_hid_ble::connect_paired_keyboard(device.address, device.address_type, device.name)
            : bluetooth_hid::connect_paired_keyboard(device.address);
        if (!started) {
            draw_menu_header("BLUETOOTH CONNECT", "ENTER / ESC BACK");
            const int top =
                (settings_.status_enabled ? console_layout::status_rows : 0) + 5;
            draw_menu_message(
                top,
                ble ? bluetooth_hid_ble::last_error()
                    : bluetooth_hid::last_error()
            );
            while (true) {
                const int key = menu_window::get_char();
                if (key_is_enter(key) || key == kKeyEscape ||
                    key == 0x1b || key == kKeyHome) return false;
            }
        }

        while (true) {
            service_background();

            const std::size_t count =
                bluetooth_manager::paired_devices(current, 32);
            bool connected_now = false;
            for (std::size_t i = 0; i < count; ++i) {
                if (current[i].address_type == device.address_type && std::memcmp(
                        current[i].address,
                        device.address,
                        sizeof(device.address)) == 0) {
                    connected_now = current[i].connected;
                    break;
                }
            }

            draw_menu_header("BLUETOOTH CONNECT", "ESC CANCEL");
            const int top =
                (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
            char name[80] = {};
            std::snprintf(
                name, sizeof(name),
                "Device: %s",
                device.name[0] ? device.name : "(name unknown)"
            );
            draw_menu_message(top, name);
            draw_menu_message(
                top + 2,
                connected_now ? "CONNECTED" :
                                "WAITING FOR SELECTED DEVICE..."
            );
            if (!connected_now) {
                draw_menu_message(
                    top + 3,
                    "Waiting for the keyboard HID link."
                );
            }

            if (connected_now) {
                menu_window::sleep_millis(500);
                return true;
            }

            if (ble && bluetooth_hid_ble::pairing_code_available()) {
                char code[64];
                std::snprintf(code, sizeof(code), "TYPE ON KEYBOARD: %06lu THEN ENTER",
                              static_cast<unsigned long>(bluetooth_hid_ble::pairing_code()));
                draw_menu_message(top + 4, code);
            }
            const bool active = ble ? bluetooth_hid_ble::connect_active()
                                    : bluetooth_hid::connect_active();
            if (!active) {
                draw_menu_message(top + 2, "CONNECT WAIT ENDED");
                draw_menu_message(
                    top + 3,
                    ble ? bluetooth_hid_ble::last_error()
                        : bluetooth_hid::last_error()
                );
                (void)menu_window::get_char();
                return false;
            }

            const int key = poll_menu_key(200);
            if (key == kKeyEscape || key == 0x1b || key == kKeyHome) {
                if (ble) bluetooth_hid_ble::cancel_connect();
                else bluetooth_hid::cancel_connect();
                return false;
            }
        }
    };

    constexpr std::size_t capacity = 32;
    constexpr int visible = 20;
    static bluetooth_manager::PairedDeviceInfo devices[capacity];
    menu_scroll::State scroll;

    while (true) {
        service_background();
        std::memset(devices, 0, sizeof(devices));
        const std::size_t count =
            bluetooth_manager::paired_devices(devices, capacity);

        draw_menu_header(
            "PAIRED BLUETOOTH DEVICES",
            "UP/DN SELECT  SHIFT+UP/DN PAGE  ENTER ACTION"
        );
        const int first_row =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 3;

        if (count == 0) {
            draw_menu_message(first_row + 2, "(NO STORED PAIRINGS)");
            draw_menu_message(
                first_row + 4,
                "Use Bluetooth -> Pair Keyboard first."
            );
            draw_menu_message(
                first_row + 5,
                "ESC/HOME: back"
            );
            const int key = menu_window::get_char();
            if (key == kKeyEscape || key == 0x1b || key == kKeyHome) return;
            continue;
        }

        menu_scroll::normalize(
            scroll, static_cast<int>(count), visible);

        for (int row_index = 0; row_index < visible; ++row_index) {
            const int index = scroll.offset + row_index;
            if (index >= static_cast<int>(count)) {
                draw_menu_option(first_row + row_index, "", false);
                continue;
            }

            char address[24] = {};
            format_address(
                devices[index].address, address, sizeof(address));
            const char* name = devices[index].name[0]
                ? devices[index].name : "(name unknown)";
            char row[96] = {};
            std::snprintf(
                row, sizeof(row),
                "%2d %-18.18s %-8s %-17s %s",
                index + 1,
                name,
                bluetooth::profile_name(devices[index].profile),
                address,
                devices[index].connected ? "ON" : "OFF"
            );
            draw_menu_option(
                first_row + row_index,
                row,
                index == scroll.selected
            );
        }

        char position[64] = {};
        std::snprintf(
            position, sizeof(position),
            "%d-%d / %u   Stored Pairings",
            scroll.offset + 1,
            menu_scroll::last_exclusive(
                scroll, static_cast<int>(count), visible),
            static_cast<unsigned>(count)
        );
        draw_menu_message(first_row + visible + 1, position);

        const int key = poll_menu_key(500);
        if (handle_menu_scroll_key(
                key, scroll, static_cast<int>(count), visible)) {
            continue;
        }
        if (key == kKeyEscape || key == 0x1b || key == kKeyHome) return;

        auto& device = devices[scroll.selected];

        if (key == kKeyDelete) {
            if (confirm_forget(device)) {
                forget(device);
                scroll.selected = 0;
                scroll.offset = 0;
            }
            continue;
        }

        if (!key_is_enter(key)) continue;

        char address[24] = {};
        format_address(device.address, address, sizeof(address));
        int action = 0;
        while (true) {
            service_background();
            const auto current_count = bluetooth_manager::paired_devices(current, capacity);
            device.connected = false;
            for (std::size_t i = 0; i < current_count; ++i) {
                if (current[i].address_type == device.address_type &&
                    std::memcmp(current[i].address, device.address, sizeof(device.address)) == 0) {
                    device.connected = current[i].connected;
                    break;
                }
            }
            draw_menu_header(
                "BLUETOOTH DEVICE",
                "UP/DOWN SELECT  ENTER ACTION  ESC BACK"
            );
            const int top =
                (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
            char name_row[80] = {};
            std::snprintf(
                name_row, sizeof(name_row),
                "Name   : %s",
                device.name[0] ? device.name : "(name unknown)"
            );
            draw_menu_message(top, name_row);
            char address_row[80] = {};
            std::snprintf(
                address_row, sizeof(address_row),
                "Address: %s", address
            );
            draw_menu_message(top + 1, address_row);
            draw_menu_message(
                top + 2,
                device.connected ? "Connection: ON" :
                                   "Connection: OFF"
            );
            char profile_row[48] = {};
            std::snprintf(
                profile_row, sizeof(profile_row),
                "Profile: %s", bluetooth::profile_name(device.profile));
            draw_menu_message(top + 3, profile_row);
            if (!device.connected) {
                draw_menu_message(
                    top + 4,
                    device.profile==bluetooth::Profile::FilePush ? "Use Files to send / receive files." : "CPB will connect to this keyboard."
                );
                draw_menu_option(
                    top + 6,
                    device.profile==bluetooth::Profile::FilePush ? "Back to device list" : "Connect Keyboard",
                    action == 0);
                draw_menu_option(
                    top + 7, "Forget this device", action == 1);
                draw_menu_option(top + 8, "Back", action == 2);
            } else {
                draw_menu_option(
                    top + 6, "Disconnect", action == 0);
                draw_menu_option(
                    top + 7, "Forget this device", action == 1);
                draw_menu_option(top + 8, "Back", action == 2);
            }

            const int action_count = 3;
            const int action_key = poll_menu_key(500);
            if (action_key == kKeyUp && action > 0) {
                --action;
                continue;
            }
            if (action_key == kKeyDown && action + 1 < action_count) {
                ++action;
                continue;
            }
            if (action_key == kKeyEscape || action_key == 0x1b ||
                action_key == kKeyHome) {
                break;
            }
            if (!key_is_enter(action_key)) continue;

            if (device.connected) {
                if (action == 0) {
                    if (device.profile == bluetooth::Profile::BleKeyboard) {
                        bluetooth_hid_ble::disconnect();
                    } else if (device.profile == bluetooth::Profile::HidKeyboard) {
                        bluetooth_hid::disconnect();
                    }
                    break;
                }
                if (action == 1) {
                    if (confirm_forget(device)) {
                        forget(device);
                        scroll.selected = 0;
                        scroll.offset = 0;
                    }
                    break;
                }
                break;
            }

            if (action == 0) {
                if(device.profile!=bluetooth::Profile::FilePush) wait_for_connect(device);
                break;
            }
            if (action == 1) {
                if (confirm_forget(device)) {
                    forget(device);
                    scroll.selected = 0;
                    scroll.offset = 0;
                }
                break;
            }
            break;
        }
    }
}


void Repl::menu_bluetooth_keyboard() {
    menu_window::Lease screen_lease;
    if (!bluetooth_manager::enabled()) {
        draw_menu_header("PAIR KEYBOARD", "ENTER / ESC BACK");
        const int row =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 5;
        draw_menu_message(row, "Bluetooth is OFF.");
        draw_menu_message(row + 1, "Enable Bluetooth first.");
        (void)menu_window::get_char();
        return;
    }

    auto format_address = [](const std::uint8_t address[6],
                             char* output, std::size_t capacity) {
        std::snprintf(
            output, capacity,
            "%02X:%02X:%02X:%02X:%02X:%02X",
            static_cast<unsigned>(address[0]),
            static_cast<unsigned>(address[1]),
            static_cast<unsigned>(address[2]),
            static_cast<unsigned>(address[3]),
            static_cast<unsigned>(address[4]),
            static_cast<unsigned>(address[5])
        );
    };

    auto wait_for_keyboard = [&]() {
        menu_window::Lease dialog;
        while (true) {
            service_background();
            draw_menu_header(
                "PAIRING KEYBOARD",
                "TYPE CODE ON KEYBOARD / ESC CANCEL"
            );
            const int top =
                (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
            char row[96] = {};
            std::snprintf(
                row, sizeof(row), "Status: %s", bluetooth_hid::status());
            draw_menu_message(top, row);
            const char* name = bluetooth_hid::connected_name();
            std::snprintf(
                row, sizeof(row), "Device: %s",
                name && *name ? name : "(discovering)"
            );
            draw_menu_message(top + 1, row);

            if (bluetooth_hid::pairing_code_available()) {
                std::snprintf(
                    row, sizeof(row),
                    "Enter this code on keyboard: %06lu",
                    static_cast<unsigned long>(
                        bluetooth_hid::pairing_code())
                );
                draw_menu_message(top + 3, row);
                draw_menu_message(top + 4, "Then press ENTER on the keyboard.");
            } else {
                draw_menu_message(top + 3, bluetooth_hid::last_error());
            }

            if (bluetooth_hid::connected()) {
                draw_menu_message(top + 6, "KEYBOARD CONNECTED");
                menu_window::sleep_millis(700);
                return true;
            }
            if (!bluetooth_hid::connect_active()) {
                draw_menu_message(top + 6, "CONNECTION ENDED");
                draw_menu_message(top + 7, bluetooth_hid::last_error());
                (void)menu_window::get_char();
                return false;
            }

            const int key = poll_menu_key(200);
            if (key == kKeyEscape || key == 0x1b || key == kKeyHome) {
                bluetooth_hid::cancel_connect();
                return false;
            }
        }
    };

    // 0: back/cancel, 1: connected, 2: rescan after a completed failure.
    auto wait_for_ble_keyboard = [&]() {
        menu_window::Lease dialog;
        while (true) {
            service_background();
            draw_menu_header(
                "PAIRING BLE KEYBOARD",
                bluetooth_hid_ble::pairing_code_available()
                    ? "TYPE CODE ON KEYBOARD / ESC CANCEL" : "ESC CANCEL"
            );
            const int top =
                (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
            char row[96] = {};
            std::snprintf(
                row, sizeof(row), "Status: %s",
                bluetooth_hid_ble::status());
            draw_menu_message(top, row);
            const char* name = bluetooth_hid_ble::connected_name();
            std::snprintf(
                row, sizeof(row), "Device: %s",
                name && *name ? name : "(selected BLE device)"
            );
            draw_menu_message(top + 1, row);

            if (bluetooth_hid_ble::pairing_code_available()) {
                std::snprintf(
                    row, sizeof(row),
                    "Enter this code on keyboard: %06lu",
                    static_cast<unsigned long>(
                        bluetooth_hid_ble::pairing_code())
                );
                draw_menu_message(top + 3, row);
                draw_menu_message(top + 4, "Then press ENTER on the keyboard.");
            } else {
                draw_menu_message(
                    top + 3, bluetooth_hid_ble::last_error());
            }

            if (bluetooth_hid_ble::connected()) {
                draw_menu_message(top + 6, "BLE KEYBOARD CONNECTED");
                menu_window::sleep_millis(700);
                return 1;
            }
            if (!bluetooth_hid_ble::connect_active()) {
                draw_menu_message(top + 6, "CONNECTION ENDED");
                draw_menu_message(
                    top + 7, bluetooth_hid_ble::last_error());
                draw_menu_message(top + 9, "Put keyboard back in pairing mode.");
                draw_menu_message(top + 10, "No advertisement? Restart keyboard.");
                draw_menu_message(top + 12, "ENTER RESCAN / ESC BACK");
                while (true) {
                    service_background();
                    const int key = poll_menu_key(150);
                    if (key_is_enter(key)) return 2;
                    if (key == kKeyEscape || key == 0x1b ||
                        key == kKeyHome) return 0;
                }
            }

            const int key = poll_menu_key(200);
            if (key == kKeyEscape || key == 0x1b || key == kKeyHome) {
                bluetooth_hid_ble::cancel_connect();
                return 0;
            }
        }
    };

    auto scan_and_pair = [&]() {
        menu_window::Lease dialog;
        const bool ble_scan = bluetooth_hid_ble::start_scan();
        const bool classic_scan = bluetooth_hid::start_scan();
        if (!ble_scan && !classic_scan) {
            draw_menu_header("PAIR KEYBOARD", "ENTER / ESC BACK");
            const int top =
                (settings_.status_enabled ? console_layout::status_rows : 0) + 5;
            draw_menu_message(top, "COULD NOT START KEYBOARD SCAN");
            draw_menu_message(
                top + 2, bluetooth_hid_ble::last_error());
            (void)menu_window::get_char();
            return;
        }

        auto same_identity = [](
            const bluetooth_hid_ble::DiscoveredDevice& lhs,
            const bluetooth_hid_ble::DiscoveredDevice& rhs
        ) {
            return lhs.address_type == rhs.address_type &&
                   std::memcmp(lhs.address, rhs.address, 6) == 0;
        };
        auto same_display_data = [&](
            const bluetooth_hid_ble::DiscoveredDevice& lhs,
            const bluetooth_hid_ble::DiscoveredDevice& rhs
        ) {
            // RSSI changes on nearly every advertisement. Do not repaint a
            // row for RSSI alone; repaint when its name or HID classification
            // becomes known.
            return same_identity(lhs, rhs) &&
                   lhs.hid_hint == rhs.hid_hint &&
                   std::strcmp(lhs.name, rhs.name) == 0;
        };
        auto draw_device_row = [&](
            int row,
            const bluetooth_hid_ble::DiscoveredDevice* device,
            bool selected
        ) {
            if (!device) {
                draw_menu_option(row, "", false);
                return;
            }
            char address[24] = {};
            format_address(device->address, address, sizeof(address));
            char text[96] = {};
            std::snprintf(
                text, sizeof(text),
                "%-20.20s %-6s %4d %s %s",
                device->name[0]
                    ? device->name : "(name unknown)",
                device->address_type == 0xff ? "CLASSIC" : "BLE",
                static_cast<int>(device->rssi),
                device->address_type == 0xff ? "BT" : device->address_type == 0 ? "PUB" : "RND",
                address
            );
            draw_menu_option(row, text, selected);
        };

        constexpr std::size_t combined_capacity =
            bluetooth_hid_ble::kMaxDiscoveredDevices + bluetooth_hid::kMaxDiscoveredDevices;
        static bluetooth_hid::DiscoveredDevice classic_found[bluetooth_hid::kMaxDiscoveredDevices];
        auto collect = [&](bluetooth_hid_ble::DiscoveredDevice* output) {
            std::size_t count = bluetooth_hid_ble::discovered_devices(output, bluetooth_hid_ble::kMaxDiscoveredDevices);
            const auto classic_count = bluetooth_hid::discovered_devices(classic_found, bluetooth_hid::kMaxDiscoveredDevices);
            for (std::size_t i = 0; i < classic_count && count < combined_capacity; ++i) {
                auto& entry = output[count++];
                entry = bluetooth_hid_ble::DiscoveredDevice{};
                std::memcpy(entry.address, classic_found[i].address, sizeof(entry.address));
                entry.address_type = 0xff;
                std::snprintf(entry.name, sizeof(entry.name), "%s", classic_found[i].name);
                entry.hid_hint = classic_found[i].keyboard_hint;
                entry.rssi = classic_found[i].rssi;
            }
            return count;
        };
        auto stop_scans = [&]() {
            bluetooth_hid_ble::cancel_scan();
            bluetooth_hid::cancel_scan();
        };
        menu_scroll::State scroll;
        constexpr int visible = 18;
        static bluetooth_hid_ble::DiscoveredDevice
            shown[combined_capacity];
        static bluetooth_hid_ble::DiscoveredDevice
            found[combined_capacity];
        std::memset(shown, 0, sizeof(shown));
        std::memset(found, 0, sizeof(found));
        std::size_t shown_count = 0;
        int shown_selected = -1;
        int shown_offset = -1;
        bool shown_full = false;
        bool first_draw = true;

        draw_menu_header(
            "KEYBOARDS / LIVE SCAN",
            "UP/DN SELECT  SHIFT+UP/DN PAGE  ENTER CONNECT"
        );
        const int first =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 3;

        while (bluetooth_hid_ble::scanning() || bluetooth_hid::scanning()) {
            service_background();

            // Keep selection on the same address/type when the visible list changes.
            bluetooth_hid_ble::DiscoveredDevice selected_before = {};
            const bool had_selection =
                shown_count > 0 &&
                scroll.selected >= 0 &&
                scroll.selected < static_cast<int>(shown_count);
            if (had_selection) {
                selected_before = shown[scroll.selected];
            }

            std::memset(found, 0, sizeof(found));
            const std::size_t count = collect(found);
            const bool capacity_reached =
                bluetooth_hid_ble::discovery_capacity_reached();

            if (had_selection) {
                for (std::size_t i = 0; i < count; ++i) {
                    if (same_identity(selected_before, found[i])) {
                        scroll.selected = static_cast<int>(i);
                        break;
                    }
                }
            }
            menu_scroll::normalize(
                scroll, static_cast<int>(count), visible);

            bool full_redraw =
                first_draw ||
                shown_count != count ||
                shown_offset != scroll.offset;
            if (!full_redraw) {
                for (std::size_t i = 0; i < count; ++i) {
                    if (!same_identity(shown[i], found[i])) {
                        full_redraw = true;
                        break;
                    }
                }
            }

            for (int row_index = 0; row_index < visible; ++row_index) {
                const int index = scroll.offset + row_index;
                const bool selected =
                    index < static_cast<int>(count) &&
                    index == scroll.selected;
                bool redraw = full_redraw ||
                    (shown_selected != scroll.selected &&
                     (index == shown_selected || index == scroll.selected));
                if (!redraw &&
                    index < static_cast<int>(count) &&
                    index < static_cast<int>(shown_count)) {
                    redraw = !same_display_data(
                        shown[index], found[index]);
                }
                if (!redraw) continue;

                if (index < static_cast<int>(count)) {
                    draw_device_row(
                        first + row_index, &found[index], selected);
                } else if (count == 0 && row_index == 0) {
                    draw_menu_option(
                        first + row_index,
                        "(scanning... no keyboards yet)",
                        false
                    );
                } else {
                    draw_device_row(
                        first + row_index, nullptr, false);
                }
            }

            if (first_draw ||
                shown_count != count ||
                shown_offset != scroll.offset ||
                shown_full != capacity_reached) {
                char status[80] = {};
                if (count > static_cast<std::size_t>(visible)) {
                    std::snprintf(
                        status, sizeof(status),
                        "Scanning: %u%s keyboards  %d-%d / %u",
                        static_cast<unsigned>(count),
                        capacity_reached ? "+" : "",
                        scroll.offset + 1,
                        menu_scroll::last_exclusive(
                            scroll,
                            static_cast<int>(count),
                            visible
                        ),
                        static_cast<unsigned>(count)
                    );
                } else {
                    std::snprintf(
                        status, sizeof(status),
                        "Scanning: %u%s keyboard(s)",
                        static_cast<unsigned>(count),
                        capacity_reached ? "+" : ""
                    );
                }
                draw_menu_message(first + visible, status);
                draw_menu_message(
                    first + visible + 1,
                    capacity_reached
                        ? "BLE list full; Classic scan continues."
                        : "Put keyboard in pairing mode before ENTER."
                );
            }

            std::memcpy(shown, found, sizeof(shown));
            shown_count = count;
            shown_selected =
                count > 0 ? scroll.selected : -1;
            shown_offset = scroll.offset;
            shown_full = capacity_reached;
            first_draw = false;

            const int key = poll_menu_key(150);
            if (handle_menu_scroll_key(
                    key, scroll, static_cast<int>(count), visible)) {
                continue;
            }
            if (key == kKeyEscape || key == 0x1b || key == kKeyHome) {
                stop_scans();
                return;
            }
            if (!key_is_enter(key) || count == 0) continue;

            const auto selected_device = found[scroll.selected];
            stop_scans();
            if (selected_device.address_type == 0xff) {
                if (bluetooth_hid::connect_keyboard(selected_device.address)) wait_for_keyboard();
                return;
            }
            if (bluetooth_hid_ble::connect_keyboard(
                    selected_device.address,
                    selected_device.address_type,
                    selected_device.name)) {
                const int outcome = wait_for_ble_keyboard();
                if (outcome != 2) return;
                // Failure UI is reached only after the pending ACL teardown.
                const bool restarted_ble = bluetooth_hid_ble::start_scan();
                const bool restarted_classic = bluetooth_hid::start_scan();
                if (!restarted_ble && !restarted_classic) {
                    draw_menu_message(first + visible,
                                      bluetooth_hid_ble::last_error());
                    (void)menu_window::get_char();
                    return;
                }
                shown_count = 0;
                shown_selected = -1;
                shown_offset = -1;
                first_draw = true;
                draw_menu_header(
                    "KEYBOARDS / LIVE SCAN",
                    "UP/DOWN SELECT  ENTER CONNECT  ESC STOP");
                continue;
            }
            draw_menu_message(first + visible,
                              bluetooth_hid_ble::last_error());
            (void)menu_window::get_char();
            return;
        }
    };

    scan_and_pair();
}

void Repl::menu_bluetooth() {
    menu_window::Lease screen_lease;
    auto confirm_forget_pairings = [&]() {
        menu_window::Lease dialog;
        int confirm_selected = 0;
        while (true) {
            service_background();
            draw_menu_header(
                "FORGET ALL BLUETOOTH PAIRINGS?",
                "UP/DOWN SELECT  ENTER  ESC CANCEL"
            );
            const int top =
                (settings_.status_enabled ? console_layout::status_rows : 0) + 3;
            draw_menu_message(top, "Deletes all saved Bluetooth link keys.");
            draw_menu_message(top + 1, "Each device must be paired again.");
            draw_menu_option(top + 4, "Cancel", confirm_selected == 0);
            draw_menu_option(
                top + 5, "Forget all pairings", confirm_selected == 1);

            const int key = menu_window::get_char();
            if (key == kKeyEscape || key == 0x1b || key == kKeyHome)
                return false;
            if (key == kKeyUp || key == kKeyDown) {
                confirm_selected = confirm_selected == 0 ? 1 : 0;
                continue;
            }
            if (key_is_enter(key)) return confirm_selected == 1;
        }
    };

    int selected = 0;
    while (true) {
        service_background();

        draw_menu_header(
            "BLUETOOTH",
            "UP/DOWN SELECT  ENTER ACTION  ESC BACK"
        );
        const int first =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 3;
        char row[96] = {};
        std::snprintf(
            row, sizeof(row), "Enabled     %s",
            bluetooth_manager::enabled() ? "ON" : "OFF");
        draw_menu_message(first, row);
        std::snprintf(
            row, sizeof(row), "Keyboard C  %s",
            bluetooth_hid::status());
        draw_menu_message(first + 1, row);
        std::snprintf(
            row, sizeof(row), "Keyboard LE %s",
            bluetooth_hid_ble::status());
        draw_menu_message(first + 2, row);

        draw_menu_option(
            first + 5,
            bluetooth_manager::enabled()
                ? "Disable Bluetooth" : "Enable Bluetooth",
            selected == 0
        );
        draw_menu_option(
            first + 6, "Pair Keyboard", selected == 1);
        draw_menu_option(
            first + 7, "Paired Devices", selected == 2);
        std::snprintf(
            row, sizeof(row), "Keyboard Layout: %s",
            bluetooth_hid::keyboard_layout_name(
                settings_.bluetooth_keyboard_layout)
        );
        draw_menu_option(first + 8, row, selected == 3);
        draw_menu_option(
            first + 9, "Forget All Paired Devices", selected == 4);
        draw_menu_option(first + 10, "Back", selected == 5);

        const int key = menu_window::get_char();
        if (key < 0) continue;
        if (key == kKeyUp && selected > 0) --selected;
        else if (key == kKeyDown && selected < 5) ++selected;
        else if (key == kKeyEscape || key == 0x1b ||
                 (key_is_enter(key) && selected == 5)) {
            return;
        } else if (key_is_enter(key) && selected == 0) {
            if (bluetooth_manager::enabled()) {
                bluetooth_manager::disable();
            } else {
                bluetooth_manager::enable();
            }
        } else if (key_is_enter(key) && selected == 1) {
            menu_bluetooth_keyboard();
        } else if (key_is_enter(key) && selected == 2) {
            menu_bluetooth_devices();
        } else if (key_is_enter(key) && selected == 3) {
            settings_.bluetooth_keyboard_layout =
                settings_.bluetooth_keyboard_layout ==
                    bluetooth_hid::KeyboardLayout::Jis
                ? bluetooth_hid::KeyboardLayout::Us
                : bluetooth_hid::KeyboardLayout::Jis;
            bluetooth_hid::set_layout(
                settings_.bluetooth_keyboard_layout);
            bluetooth_hid_ble::set_layout(
                settings_.bluetooth_keyboard_layout);
        } else if (key_is_enter(key) && selected == 4) {
            if (confirm_forget_pairings()) {
                bluetooth_manager::forget_paired_devices();
            }
        }
    }
}
void Repl::show_system_menu() {
    menu_window::Lease screen_lease(true);
    platform::set_console_mode(platform::ConsoleMode::Both);

    enum class ControlAction {
        None,
        Files,
        Editor,
        NewProgram,
        SaveProgram,
        SaveProgramAs,
        QuickLoadKeys,
        ProgramStorage,
        ExecutionEngine,
        SdCard,
        UsbStorage,
        Display,
        Audio,
        WirelessLan,
        Bluetooth,
        Console,
        SerialConfig,
        FileTransfer,
        DateTime,
        InputSettings,
        PowerCpu,
        BoardLed,
        Firmware,
        SystemInformation,
        Diagnostics,
        PsramDiagnostics,
        Exit
    };

    struct ControlItem {
        const char* label;
        ControlAction action;
        bool indented;
    };
    static constexpr ControlItem items[] = {
        {"Files", ControlAction::Files, false},
        {"Editor", ControlAction::Editor, false},
        {"New Program", ControlAction::NewProgram, true},
        {"Program", ControlAction::None, false},
        {"Save Program", ControlAction::SaveProgram, true},
        {"Save Program As", ControlAction::SaveProgramAs, true},
        {"Quick Load Keys", ControlAction::QuickLoadKeys, true},
        {"Program Storage", ControlAction::ProgramStorage, true},
        {"Execution Engine", ControlAction::ExecutionEngine, true},
        {"Storage", ControlAction::None, false},
        {"SD Card", ControlAction::SdCard, true},
        {"USB Storage", ControlAction::UsbStorage, true},
        {"Display & Audio", ControlAction::None, false},
        {"Display", ControlAction::Display, true},
        {"Audio", ControlAction::Audio, true},
        {"Network", ControlAction::None, false},
        {"Wireless LAN", ControlAction::WirelessLan, true},
        {"Bluetooth", ControlAction::Bluetooth, true},
        {"Serial", ControlAction::None, false},
        {"Console", ControlAction::Console, true},
        {"Serial Config", ControlAction::SerialConfig, true},
        {"File Transfer", ControlAction::FileTransfer, true},
        {"System", ControlAction::None, false},
        {"Date / Time", ControlAction::DateTime, true},
        {"Input Settings", ControlAction::InputSettings, true},
        {"Power / CPU", ControlAction::PowerCpu, true},
        {"Board LED", ControlAction::BoardLed, true},
        {"Firmware", ControlAction::Firmware, true},
        {"System Information", ControlAction::SystemInformation, true},
        {"Diagnostics", ControlAction::None, false},
        {"Last Error / System", ControlAction::Diagnostics, true},
        {"PSRAM Diagnostics", ControlAction::PsramDiagnostics, true},
        {"Exit", ControlAction::Exit, false}
    };

    constexpr int item_count =
        static_cast<int>(sizeof(items) / sizeof(items[0]));
    static_assert(item_count<=static_cast<int>(popup_menu::Menu::max_items));
    // The immutable root table stays in Flash, leaving the foreground stack
    // available for nested Web/TLS verification and the existing SD updater.
    static constexpr auto popup_items=[] {
        std::array<popup_menu::Item,item_count> result{};
        for(int i=0;i<item_count;++i) result[i]={i,items[i].label,nullptr,
            items[i].action!=ControlAction::None,items[i].action==ControlAction::None,items[i].indented};
        return result;
    }();
    std::unique_ptr<popup_menu::Menu> root_storage(new(std::nothrow) popup_menu::Menu);
    if(!root_storage) {
        menu_window::Lease error_window;
        draw_menu_header("CONTROL CENTER","PRESS ANY KEY");
        draw_menu_message(4,"MENU MEMORY UNAVAILABLE");menu_window::get_char();
        platform::set_console_mode(settings_.console_mode);return;
    }
    auto& root=*root_storage;
    (void)root.open(menu_window::bounds,"CONTROL CENTER",popup_items.data(),item_count);
    while(true) {
        root.render();
        const int key=menu_window::get_char();
        if(key<0) continue;
        const auto event=root.process({key,platform::shift_held(),platform::last_key_repeat()});
        if(event.kind==popup_menu::ResultKind::Close || event.kind==popup_menu::ResultKind::Back) break;
        if(event.kind!=popup_menu::ResultKind::Action) continue;
        const ControlAction action=items[event.id].action;
        root.invalidate();
        if (action == ControlAction::Exit) break;
        if (action == ControlAction::Files) {
            if (menu_files()) {
                platform::set_console_mode(settings_.console_mode);
                return;
            }
        } else if (action == ControlAction::Editor) {
            open_full_screen_editor();
        } else if (action == ControlAction::NewProgram) {
            menu_window::Lease new_window;
            int selected=0; bool cancel=false;
            input_hotkeys::EventOwner new_owner;
            while(true) {
                draw_menu_header("EDITOR - NEW PROGRAM","UP/DOWN SELECT  ENTER  ESC BACK");
                draw_menu_option(6,"Classic BASIC",selected==0);
                draw_menu_option(7,"Structured BASIC",selected==1);
                if(program_.is_dirty()||program_dirty_)draw_menu_message(9,"Current changes: save before replacing.");
                const int key=menu_window::get_char();
                if(key<0 || new_owner.begin(key,platform::last_key_repeat())) continue;
                if(key==kKeyEscape||key==0x1b){new_owner.consume(key);cancel=true;break;}
                if(key==kKeyUp||key==kKeyDown)selected=1-selected;
                if(key_is_enter(key)){new_owner.consume(key);break;}
            }
            if(!cancel) {
                const bool replace=confirm_unsaved_changes();
                if(replace) {
                    vm_.close_direct_files();
                    if(program_.new_program(selected?ProgramSourceMode::Structured:ProgramSourceMode::ClassicNumbered)) {
                        vm_.clear_direct_state();set_current_filename("UNTITLED",false);
                        open_full_screen_editor();
                    } else print_program_error();
                }
            }
        } else if (action == ControlAction::SaveProgram) menu_save_program(false);
        else if (action == ControlAction::SaveProgramAs) menu_save_program(true);
        else if (action == ControlAction::QuickLoadKeys) menu_quick_keys();
        else if (action == ControlAction::ProgramStorage) menu_program_storage();
        else if (action == ControlAction::ExecutionEngine) menu_execution_engine();
        else if (action == ControlAction::SdCard) menu_sd();
        else if (action == ControlAction::UsbStorage) menu_usb_storage();
        else if (action == ControlAction::Display) menu_display();
        else if (action == ControlAction::Audio) menu_audio();
        else if (action == ControlAction::WirelessLan) menu_wifi();
        else if (action == ControlAction::Bluetooth) menu_bluetooth();
        else if (action == ControlAction::Console) menu_console();
        else if (action == ControlAction::SerialConfig) menu_transfer_performance();
        else if (action == ControlAction::FileTransfer) menu_file_transfer();
        else if (action == ControlAction::InputSettings) menu_input_settings();
        else if (action == ControlAction::DateTime) menu_datetime();
        else if (action == ControlAction::PowerCpu) menu_power();
        else if (action == ControlAction::BoardLed) menu_board_led();
        else if (action == ControlAction::Firmware) menu_firmware();
        else if (action == ControlAction::SystemInformation) menu_system_info();
        else if (action == ControlAction::Diagnostics) menu_system_info(true);
        else if (action == ControlAction::PsramDiagnostics) menu_psram_diagnostics();
    }

    save_settings();
    leave_menu_screen();
    platform::set_console_mode(settings_.console_mode);
    // Runtime font changes take effect after the overlay has been restored.
    // A dedicated screen transition already applies its own selected mode.
}

void Repl::open_full_screen_editor() {
    menu_window::Suspend windows;
    if (!program_.ready()) {
        print_program_error();
        return;
    }
    // Loading, editing, NEW or changing mode invalidates the old source position.
    if (compile_error_revision_ != program_.revision() ||
        compile_error_mode_ != program_.source_mode()) {
        compile_error_location_ = 0;
    }
    void* memory = std::malloc(sizeof(FullScreenEditor));
    if (!memory) {
        platform::put_string("?OUT OF MEMORY\r\n");
        return;
    }
    auto* editor = new(memory) FullScreenEditor(
        program_, current_filename_, sizeof(current_filename_), program_dirty_);
    full_screen_editor_active_ = true;
    const std::int32_t error_line = last_error_.valid
        ? (last_error_.can_edit(program_, current_filename_) && program_.saved_source_present() ? last_error_.location : 0)
        : compile_error_location_;
    const EditorResult result = editor->run(error_line,
        last_error_.valid && last_error_.phase == ErrorPhase::Runtime ? "RUNTIME ERROR" : "COMPILE ERROR");
    full_screen_editor_active_ = false;
    editor->~FullScreenEditor();
    std::free(memory);
    if (!result) {
        platform::put_char('?');
        platform::put_string(program_.error());
        platform::put_string("\r\n");
    }
    leave_menu_screen();
    if (result.action == EditorExitAction::Run) run_program();
}

void Repl::menu_file_transfer() {
    menu_window::Lease screen_lease;
    static const char* items[] = {
        "Receive via YMODEM",
        "Send via YMODEM",
        "Receive via XMODEM",
        "Send via XMODEM",
        "Back"
    };
    auto route_label = [](platform::SerialTransferRoute route) {
        switch (route) {
        case platform::SerialTransferRoute::Auto: return "AUTO";
        case platform::SerialTransferRoute::Usb:
            return "Micro-USB (USB CDC)";
        case platform::SerialTransferRoute::Uart:
            return "USB-C (UART0)";
        }
        return "AUTO";
    };
    auto cycle_route = [](platform::SerialTransferRoute route, int direction) {
        int value = static_cast<int>(route);
        value = (value + direction + 3) % 3;
        return static_cast<platform::SerialTransferRoute>(value);
    };

    // This selection intentionally lives only for this menu invocation.
    platform::SerialTransferRoute transfer_route =
        platform::SerialTransferRoute::Auto;
    int selected = 0;
    while (true) {
        draw_menu_header(
            "FILE TRANSFER",
            "UP/DOWN SELECT  LEFT/RIGHT CHANGE  ENTER OPEN"
        );
        const int first_row =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
        char transport[48];
        std::snprintf(
            transport,
            sizeof(transport),
            "Transport: %s",
            route_label(transfer_route)
        );
        draw_menu_option(first_row, transport, selected == 0);
        for (int i = 0; i < 5; ++i) {
            draw_menu_option(first_row + i + 1, items[i], selected == i + 1);
        }
        draw_menu_message(first_row + 9, "YMODEM: exact size / recommended");
        draw_menu_message(first_row + 10, "XMODEM: compatibility / emergency");

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) { --selected; continue; }
        if (key == kKeyDown && selected < 5) { ++selected; continue; }
        if (selected == 0 && (key == kKeyLeft || key == kKeyRight)) {
            transfer_route = cycle_route(
                transfer_route,
                key == kKeyLeft ? -1 : 1
            );
            continue;
        }
        if (key == kKeyEscape || key == 0x1b || key == kKeyHome ||
            (key_is_enter(key) && selected == 5)) return;
        if (!key_is_enter(key)) continue;
        if (selected == 0) {
            transfer_route = cycle_route(transfer_route, 1);
            continue;
        }
        char filename[kFilenameSize] = {};
        if (selected == 2 || selected == 4) {
            if (!pick_transfer_file(filename, sizeof(filename),
                    selected == 2 ? "YMODEM SEND" : "XMODEM SEND")) continue;
        } else if (selected == 3) {
            if (!prompt_text(
                    "XMODEM RECEIVE\r\nFilename: ",
                    filename,
                    sizeof(filename))) continue;
        }

        menu_window::Lease transfer_window;
        draw_menu_header(selected<3?"YMODEM TRANSFER":"XMODEM TRANSFER","ESC CANCEL");
        if (selected < 3) {
            run_ymodem_transfer(
                filename,
                selected == 1,
                true,
                transfer_route
            );
        } else {
            run_xmodem_transfer(
                filename,
                selected == 3,
                transfer_route
            );
        }
        menu_window::put_string("\r\nENTER: CONTROL CENTER\r\n");
        while (true) {
            const int done = menu_window::get_char();
            if (key_is_enter(done) || done == kKeyEscape ||
                done == 0x1b || done == kKeyHome) break;
        }
        draw_menu_header(nullptr, nullptr);
    }
}

void Repl::menu_transfer_performance() {
    menu_window::Lease screen_lease;
    static const std::uint32_t baud_rates[] = {
        115200, 230400, 460800, 921600
    };
    int selected = 0;
    while (true) {
        const auto& perf = platform::serial_transfer_performance();
        draw_menu_header(
            "SERIAL CONFIG",
            "UP/DOWN SELECT  LEFT/RIGHT CHANGE  ENTER TOGGLE"
        );
        const int first =
            (settings_.status_enabled ? console_layout::status_rows : 0) + 4;
        char row[72];
        std::snprintf(row, sizeof(row), "YMODEM RX Bulk: %s",
            perf.ymodem_rx_bulk ? "ON" : "OFF");
        draw_menu_option(first, row, selected == 0);
        std::snprintf(row, sizeof(row), "TX Packet Coalesce: %s",
            perf.tx_packet_coalesce ? "ON" : "OFF");
        draw_menu_option(first + 1, row, selected == 1);
        std::snprintf(row, sizeof(row), "Micro-USB CDC Bulk: %s",
            perf.usb_cdc_bulk ? "ON" : "OFF");
        draw_menu_option(first + 2, row, selected == 2);
        std::snprintf(row, sizeof(row), "UART Transfer Baud: %lu",
            static_cast<unsigned long>(perf.uart_baud));
        draw_menu_option(first + 3, row, selected == 3);
        std::snprintf(row, sizeof(row), "UART RX Mode: %s",
            platform::uart_rx_mode_name(perf.uart_rx_mode));
        draw_menu_option(first + 4, row, selected == 4);
        draw_menu_option(first + 5, "Back", selected == 5);
        draw_menu_message(first + 8, "Micro-USB: USB CDC (baud ignored)");
        draw_menu_message(first + 9, "USB-C: UART0 (PC baud must match)");
        draw_menu_message(first + 10, "UART DMA is RX only / session only");

        const int key = menu_window::get_char();
        if (key == kKeyUp && selected > 0) { --selected; continue; }
        if (key == kKeyDown && selected < 5) { ++selected; continue; }
        if (key == kKeyEscape || key == 0x1b || key == kKeyHome ||
            (key_is_enter(key) && selected == 5)) return;
        const int direction = key == kKeyLeft ? -1 :
                              key == kKeyRight ? 1 : 0;
        if (!direction && !key_is_enter(key)) continue;

        if (selected == 0) {
            platform::set_ymodem_rx_bulk(!perf.ymodem_rx_bulk);
        } else if (selected == 1) {
            platform::set_tx_packet_coalesce(!perf.tx_packet_coalesce);
        } else if (selected == 2) {
            platform::set_usb_cdc_bulk(!perf.usb_cdc_bulk);
        } else if (selected == 3) {
            int current = 0;
            for (int i = 0; i < 4; ++i)
                if (baud_rates[i] == perf.uart_baud) current = i;
            const int step = direction < 0 ? -1 : 1;
            current = (current + step + 4) % 4;
            platform::set_uart_transfer_baud(baud_rates[current]);
        } else if (selected == 4) {
            platform::set_uart_rx_mode(
                perf.uart_rx_mode == platform::UartRxMode::Irq
                    ? platform::UartRxMode::Dma
                    : platform::UartRxMode::Irq
            );
        }
    }
}

void Repl::command_xmodem(char* argument, bool receive) {
    char filename[kFilenameSize] = {};
    if (!parse_filename_argument(argument, filename, sizeof(filename))) {
        platform::put_string("?BAD FILENAME\r\n");
        return;
    }
    run_xmodem_transfer(filename, receive);
}

void Repl::run_xmodem_transfer(
    const char* filename,
    bool receive,
    platform::SerialTransferRoute route
) {
    if (!storage::init()) {
        print_storage_error();
        return;
    }
    if (!storage::try_lock()) { print_storage_error(); return; }
    struct StorageLease { ~StorageLease() { storage::unlock(); } } storage_lease;
    TransferFile file;
    if (!file.open(filename, receive)) {
        menu_window::put_string(file.error());
        menu_window::put_string("\r\n");
        return;
    }
    menu_window::put_string(receive ? "XMODEM RECEIVE: " : "XMODEM SEND: ");
    put_root_path(filename);
    menu_window::put_string(receive ? "\r\nWAITING FOR SENDER...\r\n" :
                                   "\r\nWAITING FOR RECEIVER...\r\n");
    menu_window::put_string(receive ?
        "TERA TERM: FILE > TRANSFER > XMODEM > SEND\r\n" :
        "TERA TERM: FILE > TRANSFER > XMODEM > RECEIVE\r\n");
    menu_window::put_string("ESC: CANCEL\r\n");
    menu_window::put_string("TRANSPORT: ");
    menu_window::put_string(platform::serial_transfer_route_name(route));
    menu_window::put_string("\r\n");
    if (std::strcmp(platform::serial_transfer_route_name(route), "UART0") == 0) {
        const auto& perf = platform::serial_transfer_performance();
        char uart_status[64];
        std::snprintf(uart_status, sizeof(uart_status),
            "UART: %lu BAUD / %s RX (PC MUST MATCH)\r\n",
            static_cast<unsigned long>(perf.uart_baud),
            platform::uart_rx_mode_name(perf.uart_rx_mode));
        menu_window::put_string(uart_status);
    }
    if (!platform::begin_serial_transfer(route)) {
        menu_window::put_string(platform::serial_transfer_error());
        menu_window::put_string("\r\n");
        return;
    }
    SerialTransferLease transfer_lease;
    xmodem::IO io {
        &file,
        [](void*, unsigned ms) { return platform::serial_transfer_read(ms); },
        [](void*, const std::uint8_t* p, std::size_t n) { return platform::serial_transfer_write(p, n); },
        [](void* p, std::uint8_t* b, std::size_t n) { return static_cast<TransferFile*>(p)->read(b, n); },
        [](void* p, const std::uint8_t* b, std::size_t n) { return static_cast<TransferFile*>(p)->write(b, n); },
        [](void* p) { return static_cast<TransferFile*>(p)->commit(); },
        [](void*, std::uint8_t* p, std::size_t n, unsigned ms) {
            return platform::serial_transfer_read_exact(p, n, ms);
        },
        true
    };
    auto result = receive ? xmodem::receive(io) : xmodem::send(io);
    file.abort();
    transfer_lease.close();
    // No textual output or status callbacks occur on the XMODEM transport.
    menu_window::put_string("\r\n");
    menu_window::put_string(result.error == xmodem::Error::Write ? file.error() :
                         result.error == xmodem::Error::Disconnected ? platform::serial_transfer_error() :
                         xmodem::error_text(result.error));
    menu_window::put_string("\r\n");
    if (result.error == xmodem::Error::None) {
        char text[96];
        std::snprintf(text, sizeof(text), "%s %lu BYTES\r\n",
            receive ? "RECEIVED" : "SENT",
            static_cast<unsigned long>(receive ? file.bytes() : result.bytes));
        menu_window::put_string(text);
        if (receive && std::strcmp(file.error(), "TRANSFER COMPLETE") != 0) {
            menu_window::put_string(file.error());
            menu_window::put_string("\r\n");
        }
    }
}

void Repl::command_ymodem(char* argument,bool receive) {
    char filename[kFilenameSize]={};
    if(!receive&&!parse_filename_argument(argument,filename,sizeof(filename))){
        platform::put_string("?BAD FILENAME\r\n");return;
    }
    run_ymodem_transfer(filename,receive);
}

void Repl::run_ymodem_transfer(
    const char* filename,
    bool receive,
    bool menu_ui,
    platform::SerialTransferRoute route
) {
    if(!storage::init()){
        print_storage_error();return;
    }
    if(!storage::try_lock()){print_storage_error();return;}
    struct StorageLease{~StorageLease(){storage::unlock();}} storage_lease;
    struct Context {
        TransferFile file;
        std::uint32_t expected=0;
        bool menu_ui=false;
        int info_row=0;
    } context;
    context.menu_ui=menu_ui;
    context.info_row=(settings_.status_enabled ? console_layout::status_rows : 0)+10;
    if(!receive&&!context.file.open(filename,false,"/","YMODEM")){
        menu_window::put_string(context.file.error());menu_window::put_string("\r\n");return;
    }
    menu_window::put_string(receive?"YMODEM RECEIVE\r\nWAITING FOR SENDER...\r\n":"YMODEM SEND: ");
    if(!receive){
        put_root_path(filename);char size[64];
        std::snprintf(size,sizeof(size),"\r\nSIZE: %lu BYTES\r\nWAITING FOR RECEIVER...\r\n",
            static_cast<unsigned long>(context.file.size()));menu_window::put_string(size);
    }
    menu_window::put_string(receive?
        "TERA TERM: FILE > TRANSFER > YMODEM > SEND\r\n":
        "TERA TERM: FILE > TRANSFER > YMODEM > RECEIVE\r\n");
    menu_window::put_string("ESC: CANCEL\r\n");
    menu_window::put_string("TRANSPORT: ");menu_window::put_string(platform::serial_transfer_route_name(route));menu_window::put_string("\r\n");
    if(std::strcmp(platform::serial_transfer_route_name(route),"UART0")==0){
        const auto& perf=platform::serial_transfer_performance();char status[64];
        std::snprintf(status,sizeof(status),"UART: %lu BAUD / %s RX (PC MUST MATCH)\r\n",
            static_cast<unsigned long>(perf.uart_baud),
            platform::uart_rx_mode_name(perf.uart_rx_mode));
        menu_window::put_string(status);
    }
    if(!platform::begin_serial_transfer(route)){
        menu_window::put_string(platform::serial_transfer_error());menu_window::put_string("\r\n");return;
    }
    SerialTransferLease transfer_lease;
    ymodem::IO io{
        &context,
        [](void*,unsigned ms){return platform::serial_transfer_read(ms);},
        [](void*,const std::uint8_t* p,std::size_t n){return platform::serial_transfer_write(p,n);},
        [](void* p,std::uint8_t* b,std::size_t n){return static_cast<Context*>(p)->file.read(b,n);},
        [](void* p,const std::uint8_t* b,std::size_t n){
            return static_cast<Context*>(p)->file.write_exact(b,n);
        },
        [](void* p){
            auto* c=static_cast<Context*>(p);
            return c->file.commit_exact(c->expected);
        },
        [](void* p,const char* name,std::uint32_t size){
            auto* c=static_cast<Context*>(p);
            c->expected=size;
            if(c->menu_ui){
                char line[96];
                std::snprintf(line,sizeof(line),"File: %.46s",name);
                menu_window::row(c->info_row,line,0xffff80,0x000000);
                std::snprintf(line,sizeof(line),"Size: %lu bytes",static_cast<unsigned long>(size));
                menu_window::row(c->info_row+1,line,0xffff80,0x000000);
                menu_window::flush();
            }
            return c->file.open(name,true,"/","YMODEM");
        },
        [](void*,std::uint8_t* p,std::size_t n,unsigned ms){
            return platform::serial_transfer_read_exact(p,n,ms);
        },
        platform::serial_transfer_performance().ymodem_rx_bulk,
        platform::serial_transfer_performance().tx_packet_coalesce
    };
    auto result=receive?ymodem::receive(io):ymodem::send(io,filename,context.file.size());
    context.file.abort();transfer_lease.close();
    menu_window::put_string("\r\n");
    if(receive&&result.filename[0]){
        menu_window::put_string(result.files>1?"LAST FILE: ":"FILE: ");put_root_path(result.filename);
        char size[48];std::snprintf(size,sizeof(size),"\r\nSIZE: %lu BYTES\r\n",static_cast<unsigned long>(context.expected));
        menu_window::put_string(size);
    }
    if(result.error==ymodem::Error::None){
        char text[96];
        if(receive&&result.files>1)
            std::snprintf(text,sizeof(text),
                "RECEIVED %lu FILES\r\nTOTAL %lu BYTES\r\n",
                static_cast<unsigned long>(result.files),
                static_cast<unsigned long>(result.bytes));
        else
            std::snprintf(text,sizeof(text),"%s %lu BYTES\r\n",
                receive?"RECEIVED":"SENT",
                static_cast<unsigned long>(result.bytes));
        menu_window::put_string(text);
        menu_window::put_string("TRANSFER COMPLETE\r\n");
        if(receive&&std::strcmp(context.file.error(),"TRANSFER COMPLETE")!=0){
            menu_window::put_string(context.file.error());menu_window::put_string("\r\n");
        }
    }else{
        menu_window::put_string(result.error==ymodem::Error::Write?context.file.error():
            result.error==ymodem::Error::Disconnected?platform::serial_transfer_error():ymodem::error_text(result.error));
        menu_window::put_string("\r\n");
    }
}

void Repl::command_sd(char* argument) {
    argument = skip_spaces(argument);

    if (*argument == '\0' || command_equals(argument, "STATUS")) {
        char line[128] = {};
        std::snprintf(
            line,
            sizeof(line),
            "SD: CARD=%s MOUNTED=%s STATUS=%s\r\n",
            storage::card_present() ? "YES" : "NO",
            storage::available() ? "YES" : "NO",
            storage::last_error()
        );
        platform::put_string(line);
        return;
    }

    if (command_equals(argument, "REMOUNT")) {
        if (storage::remount()) {
            platform::put_string("SD: READY\r\n");
        } else {
            print_storage_error();
        }
        return;
    }

    platform::put_string("?SD STATUS/REMOUNT\r\n");
}

void Repl::command_date(char* argument) {
    argument = skip_spaces(argument);
    platform::DateTime dt;

    if (*argument == '\0') {
        if (!platform::get_datetime(dt)) {
            platform::put_string("?RTC NOT AVAILABLE\r\n");
            return;
        }

        char line[32] = {};
        std::snprintf(
            line,
            sizeof(line),
            "%04d-%02d-%02d\r\n",
            dt.year,
            dt.month,
            dt.day
        );
        platform::put_string(line);
        return;
    }

    if (!platform::get_datetime(dt)) {
        platform::put_string(
            "?RTC NOT INITIALIZED - USE DATETIME YYYYMMDDHHMMSS\r\n"
        );
        return;
    }

    if (!parse_date_value(argument, dt)) {
        platform::put_string("?BAD DATE\r\n");
        return;
    }

    const bool hardware_ok = platform::set_datetime(dt);
    if (hardware_ok) {
        platform::put_string("OK\r\n");
    } else {
        platform::put_string("OK - SOFTWARE CLOCK; ");
        platform::put_string(platform::datetime_last_error());
        platform::put_string("\r\n");
    }
}

void Repl::command_time(char* argument) {
    argument = skip_spaces(argument);
    platform::DateTime dt;

    if (*argument == '\0') {
        if (!platform::get_datetime(dt)) {
            platform::put_string("?RTC NOT AVAILABLE\r\n");
            return;
        }

        char line[32] = {};
        std::snprintf(
            line,
            sizeof(line),
            "%02d:%02d:%02d\r\n",
            dt.hour,
            dt.minute,
            dt.second
        );
        platform::put_string(line);
        return;
    }

    if (!platform::get_datetime(dt)) {
        platform::put_string(
            "?RTC NOT INITIALIZED - USE DATETIME YYYYMMDDHHMMSS\r\n"
        );
        return;
    }

    if (!parse_time_value(argument, dt)) {
        platform::put_string("?BAD TIME\r\n");
        return;
    }

    const bool hardware_ok = platform::set_datetime(dt);
    if (hardware_ok) {
        platform::put_string("OK\r\n");
    } else {
        platform::put_string("OK - SOFTWARE CLOCK; ");
        platform::put_string(platform::datetime_last_error());
        platform::put_string("\r\n");
    }
}

void Repl::command_datetime(char* argument) {
    argument = skip_spaces(argument);
    platform::DateTime dt;

    if (*argument == '\0') {
        if (!platform::get_datetime(dt)) {
            platform::put_string("?RTC NOT AVAILABLE\r\n");
            return;
        }

        char line[48] = {};
        std::snprintf(
            line,
            sizeof(line),
            "%04d-%02d-%02d %02d:%02d:%02d\r\n",
            dt.year,
            dt.month,
            dt.day,
            dt.hour,
            dt.minute,
            dt.second
        );
        platform::put_string(line);
        return;
    }

    if (!parse_datetime_value(argument, dt)) {
        platform::put_string("?BAD DATETIME - USE YYYYMMDDHHMMSS\r\n");
        return;
    }

    const bool hardware_ok = platform::set_datetime(dt);
    if (hardware_ok) {
        platform::put_string("OK\r\n");
    } else {
        platform::put_string("OK - SOFTWARE CLOCK; ");
        platform::put_string(platform::datetime_last_error());
        platform::put_string("\r\n");
    }
}

bool Repl::handle_prompt_special(int key) {
    if (key == kKeyHome || key == input_hotkeys::ControlCenter) {
        show_system_menu();
        return true;
    }
    if (key == input_hotkeys::Editor) {
        open_full_screen_editor();
        return true;
    }
    if (key == input_hotkeys::Run) {
        run_program();
        return true;
    }
    if (function_key_index(key) >= 0) {
        handle_quick_key(key);
        return true;
    }
    return false;
}

void Repl::run() {
    LineEditor::set_prompt_refresh_callback(
        [](void* context) { static_cast<Repl*>(context)->render_function_keys(); },this
    );
    platform::set_status_refresh_callback(
        [](void* context) {
            auto* repl = static_cast<Repl*>(context);
            if (repl->full_screen_editor_active_) return;
            repl->render_status();
            repl->render_function_keys();
        },
        this
    );
    platform::set_screenshot_callback(
        [](void* context) {
            static_cast<Repl*>(context)->capture_hotkey_screenshot();
        },
        this
    );
    platform::set_background_service_callback(
        [](void* context) { static_cast<Repl*>(context)->service_background(); }, this
    );
    platform::set_sleep_prepare_callback(
        [](void*) {
            kana_dictionary::suspend_preparation();
            kana_dictionary::cancel_choose();
            platform::audio_stop();
            bluetooth_manager::disable();
        },
        nullptr
    );

    bluetooth_manager::init(); // Lazy: leaves CYW43 Bluetooth powered OFF.
    storage::init();
    load_settings();
    apply_settings();

    platform::clear_lcd();
    print_banner();
    if (!program_.initialize(settings_.storage_mode)) {
        print_program_error();
    } else {
        set_current_filename(
            *program_.filename() ? program_.filename() : "UNTITLED",
            program_.is_dirty()
        );
        if (show_restored_editing_session(
                program_.session_recovered(), program_.is_dirty())) {
            platform::put_string("[RESTORED EDITING SESSION]\r\n");
        }
    }
    apply_network_settings();
    // Unsaved recovered edits take precedence over AUTORUN.BAS.
    if (!(program_.session_recovered() && program_.is_dirty())) run_autorun();
    if (settings_.startup_wav) {
        // Start after ProgramStore/AUTORUN.BAS have finished using SD, but
        // before the first READY prompt. Missing/invalid WAV never stops boot.
        platform::audio_wavplay("AUTORUN.WAV");
    }

    char input[kInputBufferSize] = {};

    while (true) {
        print_prompt();
        LineEditor::read(input, sizeof(input), &command_history_, nullptr,
            InputPolicy::for_context(InputContext::BasicPrompt));

        const int special = LineEditor::last_special_key();
        if (handle_prompt_special(special)) continue;

        process_line(input);
    }
}

} // namespace rmb

