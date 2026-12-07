#pragma once

#include <cstddef>
#include <cstdint>

#include "basic_compiler.hpp"
#include "bluetooth_hid_keyboard_core.hpp"
#include "command_history.hpp"
#include "compiled_cache.hpp"
#include "error_context.hpp"
#include "platform.hpp"
#include "program_store.hpp"
#include "serial_transfer.hpp"
#include "system_controls.hpp"
#include "vm.hpp"
#include "wifi_profiles.hpp"
#include "font_service.hpp"
#include "editor_preferences.hpp"
#include "input_hotkeys.hpp"
#include "dictionary_preferences.hpp"

namespace rmb {
namespace storage { struct DirectoryEntry; }
struct SystemInformation;

class Repl {
public:
    void run();
    ~Repl() {
        if (editor_preferences::context == this) {
            editor_preferences::save = nullptr;
            editor_preferences::context = nullptr;
        }
        if (program_input_preferences::context == this) {
            program_input_preferences::save = nullptr;
            program_input_preferences::context = nullptr;
        }
        if (kana_dictionary::preferences::context == this) {
            kana_dictionary::preferences::save = nullptr;
            kana_dictionary::preferences::context = nullptr;
        }
    }

private:
    bool handle_prompt_special(int key);
    static constexpr int kQuickKeyCount = 10;
    static constexpr int kFilenameSize = 80;

    struct QuickKey {
        char filename[kFilenameSize] = {};
        bool run = true;
    };

    struct Settings {
        TextScreenMode runtime_screen = TextScreenMode::Legacy;
        TextScreenMode editor_screen = TextScreenMode::Legacy;
        kana_input::Mode input_mode = kana_input::Mode::English;
        kana_input::Mode last_kana_mode = kana_input::Mode::Hiragana;
        kana_input::Mode program_input_mode = kana_input::Mode::English;
        kana_input::Mode program_last_kana_mode = kana_input::Mode::Hiragana;
        char selected_dictionary[80] = "SKK_M.CPD";
        char text16_font[80] = "SHINOGO16.CPF";
        bool status_enabled = true;
        ExecutionEngine execution_engine = ExecutionEngine::VM;
        ProgramStorageMode storage_mode = ProgramStorageMode::Auto;
        std::uint8_t backlight = 160;
        std::uint8_t theme = 0;
        std::uint16_t cpu_mhz = system_controls::safe_boot_cpu_mhz();
        system_controls::BoardLedMode board_led =
            system_controls::BoardLedMode::Off;
        std::uint32_t console_foreground = 0xffffff;
        std::uint32_t console_background = 0x000000;
        platform::ConsoleMode console_mode = platform::ConsoleMode::Both;
        std::uint8_t audio_volume = 70;
        std::uint8_t wav_volume = 50;
        std::uint8_t play_volume = 100;
        audio::KeyClickMode key_click = audio::KeyClickMode::Low;
        bool startup_wav = true;
        bluetooth_hid::KeyboardLayout bluetooth_keyboard_layout =
            bluetooth_hid::KeyboardLayout::Jis;
        bool wifi_enabled = false;
        bool wifi_auto_rtc = true;
        int wifi_timezone_minutes = 540;
        char wifi_ntp_server[64] = "pool.ntp.org";
        wifi_profiles::Profiles wifi_profiles = {};
        QuickKey quick[kQuickKeyCount] = {};
    };

    // Persistent saved source. Direct statements must never modify this store.
    ProgramStore program_;
    // CompiledProgram is a transient SRAM working set. It exists only while
    // RUN or one direct statement owns the compile workspace.
    CompiledProgram* active_compiled_ = nullptr;
    bool workspace_busy_ = false;
    BasicCompiler compiler_;
    // Stored-program RUN results may persist in PSRAM between executions.
    CompiledProgramCache compiled_cache_;
    // Execution stacks are already shared by VM::run_impl; only direct scalar
    // snapshots persist separately, as required by the existing direct mode.
    VM vm_;
    CommandHistory command_history_;

    Settings settings_;
    char current_filename_[kFilenameSize] = "UNTITLED";
    bool program_dirty_ = false;
    bool full_screen_editor_active_ = false;
    std::uint32_t last_run_ms_ = 0;
    // Compile diagnostics are only valid for this exact source revision/mode.
    std::uint64_t compile_error_revision_ = 0;
    std::int32_t compile_error_location_ = 0;
    ProgramSourceMode compile_error_mode_ = ProgramSourceMode::ClassicNumbered;
    ErrorContext last_error_;
    void capture_runtime_error(const VmResult& result, const char* direct_text = nullptr);
    void print_error_context() const;

    void print_banner();
    void print_prompt();
    void process_line(char* line);
    void process_numbered_line(char* input);
    void list_program();
    void run_program();
    void run_direct_line(const char* line);
    void run_autorun();

    void load_settings();
    bool save_settings();
    static bool persist_editor_preferences(TextScreenMode, kana_input::Mode, kana_input::Mode, void*);
    static bool persist_program_input_preferences(kana_input::Mode, kana_input::Mode, void*);
    static bool persist_dictionary_preferences(const char*, void*);
    void menu_input_settings();
    void apply_settings();
    void menu_fonts();
    void render_status();
    void command_xmodem(char* argument, bool receive);
    void command_ymodem(char* argument, bool receive);
    void run_xmodem_transfer(
        const char* filename,
        bool receive,
        platform::SerialTransferRoute route =
            platform::SerialTransferRoute::Auto
    );
    void run_ymodem_transfer(
        const char* filename,
        bool receive,
        bool menu_ui = false,
        platform::SerialTransferRoute route =
            platform::SerialTransferRoute::Auto
    );
    void render_function_keys();
    void capture_hotkey_screenshot();
    void ensure_body_cursor();

    void show_system_menu();
    void open_full_screen_editor();
    bool menu_files();
    void menu_quick_keys();
    void menu_display();
    void menu_console();
    void menu_datetime();
    void menu_audio();
    void menu_wifi();
    void menu_known_networks();
    void menu_wifi_profile(int slot);
    void add_wifi_network();
    bool prompt_wifi_password(char (&output)[64]);
    bool wait_wifi_radio_ready();
    bool wait_network_operation(const char* context = nullptr);
    void wait_message(const char* title, const char* message);
    bool connect_wifi_profile(int slot, const char* context = nullptr, bool restore_active = false);
    bool auto_connect_wifi();
    void menu_bluetooth();
    void menu_bluetooth_keyboard();
    void menu_bluetooth_devices();
    void menu_file_transfer();
    void menu_transfer_performance();
    void menu_usb_storage();
    void menu_sd();
    void menu_firmware();
    bool recover_after_sd_remount();
    void menu_program_storage();
    void menu_execution_engine();
    void service_background();
    void print_program_error();
    void menu_power();
    void menu_board_led();
    void menu_system_info(bool diagnostics = false);
    void collect_system_information(SystemInformation& info) const;
    void menu_psram_diagnostics();

    bool pick_program_file(char* output, std::size_t capacity);
    bool pick_path_file(char* output, std::size_t capacity, const char* title, bool programs_only);
    bool pick_transfer_file(char* output, std::size_t capacity, const char* title);
    bool choose_quick_mode(bool& run);
    bool pick_wifi_network(char* ssid, std::size_t capacity, bool& secure);
    bool sync_rtc_from_network(bool show_result);
    char ntp_sync_status_[80] = "Not attempted";
    char ntp_sync_server_[64] = {};
    void apply_network_settings();
    void assign_quick_key(int index, const char* filename, bool run);
    void handle_quick_key(int key);
    static int function_key_index(int key);

    bool load_named_program(const char* filename, bool run_after_load);
    void set_current_filename(const char* filename, bool dirty = false);
    bool has_current_filename() const;
    bool save_current_program();
    bool save_program_as(const char* filename);
    void menu_save_program(bool save_as);
    bool confirm_program_overwrite(const char* filename);
    bool confirm_unsaved_changes();
    bool program_modified() const { return program_dirty_ || program_.is_dirty(); }
    void command_info();
    void command_last_error();

    void draw_menu_header(const char* title, const char* help);
    void draw_menu_option(int row, const char* text, bool selected);
    void draw_file_option(int row,const storage::DirectoryEntry* entry,bool selected,
                          bool show_size,const char* empty=nullptr);
    void draw_menu_message(int row, const char* text);
    void leave_menu_screen();

    bool prompt_text(
        const char* prompt,
        char* output,
        std::size_t capacity,
        const char* initial = nullptr,
        input_hotkeys::EventOwner* owner = nullptr
    );
    void command_sd(char* argument);
    void command_date(char* argument);
    void command_time(char* argument);
    void command_datetime(char* argument);
    void command_profile(char* argument);
};

} // namespace rmb

