// Exercise the production CFG parser/writer and the shared preferences owner.
// Rename only this fixture's unconditional storage writer so failures can be
// injected without weakening or modifying any existing test harness.
#define CPB_DATA_FILES_TEST 1
#define write_root_text preferences_fixture_write_root_text
#include "benchmark_platform.hpp"
#undef write_root_text

#include "editor_preferences.hpp"
#include <cstdio>

namespace {
bool fail_config_write = false;
int config_write_attempts = 0;
int backup_write_attempts = 0;
}

namespace rmb::storage {
bool write_root_text(const char* name, const char* text) {
    if (std::strcmp(name, "RMBASIC.CFG") == 0) {
        ++config_write_attempts;
        if (fail_config_write) return false;
    } else {
        ++backup_write_attempts;
    }
    return preferences_fixture_write_root_text(name, text);
}
}
namespace rmb::psram { void test_set_available(bool); }

namespace {
std::string first_row(rmb::ProgramStore& store) {
    std::int32_t number = 0;
    std::size_t length = 0;
    const char* text = nullptr;
    assert(store.read_line_text(0, number, text, length));
    return {text, length};
}
}

int main() {
    using namespace rmb;
    using kana_input::Mode;

    Repl repl;
    host_config_backup.clear();
    host_config = "[ui]\nruntime_screen=TEXT16\neditor_screen=LEGACY\n"
                  "text16_font=CUSTOM.CPF\n";
    repl.load_settings();
    assert(repl.settings_.input_mode == Mode::English);
    assert(repl.settings_.last_kana_mode == Mode::Hiragana);
    assert(repl.settings_.runtime_screen == TextScreenMode::Text16);
    assert(repl.settings_.editor_screen == TextScreenMode::Legacy);
    assert(std::strcmp(repl.settings_.text16_font, "CUSTOM.CPF") == 0);
    repl.apply_settings();
    assert(editor_preferences::input_mode == Mode::English);
    assert(editor_preferences::last_kana_mode == Mode::Hiragana);
    assert(editor_preferences::context == &repl);
    assert(runtime_screen::default_mode == TextScreenMode::Text16);
    assert(runtime_screen::current == TextScreenMode::Text16);
    assert(runtime_screen::editor_mode == TextScreenMode::Legacy);

    // Session application touches Editor preferences alone. Durable values
    // round trip through the real writer/parser, retaining the Runtime mode.
    for (const auto display : {TextScreenMode::Legacy, TextScreenMode::Text16}) {
        for (const auto input : {Mode::English, Mode::Hiragana, Mode::Katakana, Mode::KanaKanji}) {
            for (const auto last : {Mode::Hiragana, Mode::Katakana, Mode::KanaKanji}) {
                assert(editor_preferences::persist(display, input, last));
                assert(runtime_screen::default_mode == TextScreenMode::Text16);
                assert(runtime_screen::current == TextScreenMode::Text16);
                assert(runtime_screen::editor_mode == display);
                assert(editor_preferences::input_mode == input);
                assert(editor_preferences::last_kana_mode == last);
                assert(repl.settings_.runtime_screen == TextScreenMode::Text16);
                assert(host_config.find(std::string("input_mode=") +
                       kana_input::mode_setting(input) + "\n") != std::string::npos);
                assert(host_config.find(std::string("last_kana_mode=") +
                       kana_input::mode_setting(last) + "\n") != std::string::npos);
                repl.load_settings();
                assert(repl.settings_.editor_screen == display);
                assert(repl.settings_.input_mode == input);
                assert(repl.settings_.last_kana_mode == last);
                assert(repl.settings_.runtime_screen == TextScreenMode::Text16);
            }
        }
    }
    assert(editor_preferences::persist(TextScreenMode::Legacy, Mode::English, Mode::English));
    assert(editor_preferences::last_kana_mode == Mode::Hiragana);
    repl.load_settings();
    assert(repl.settings_.last_kana_mode == Mode::Hiragana);

    // Unknown settings retain the documented defaults; supported script
    // names are accepted in both persisted and UI spelling.
    for (const char* value : {"unknown", "english", "English", "KANJI", ""}) {
        host_config = std::string("[ui]\ninput_mode=") + value +
                      "\nlast_kana_mode=" + value + "\n";
        repl.load_settings();
        assert(repl.settings_.input_mode == Mode::English);
        assert(repl.settings_.last_kana_mode == Mode::Hiragana);
    }
    host_config = "[ui]\ninput_mode=Hiragana\nlast_kana_mode=Katakana\n";
    repl.load_settings();
    assert(repl.settings_.input_mode == Mode::Hiragana);
    assert(repl.settings_.last_kana_mode == Mode::Katakana);
    host_config_backup = "[ui]\neditor_screen=TEXT16\ninput_mode=katakana\n"
                         "last_kana_mode=katakana\n";
    host_config = "broken configuration without section\n";
    repl.load_settings();
    assert(repl.settings_.editor_screen == TextScreenMode::Text16);
    assert(repl.settings_.input_mode == Mode::Katakana);
    host_config.clear();
    host_config_backup.clear();
    repl.load_settings();
    assert(repl.settings_.runtime_screen == TextScreenMode::Legacy);
    assert(repl.settings_.editor_screen == TextScreenMode::Legacy);
    assert(repl.settings_.input_mode == Mode::English);
    assert(repl.settings_.last_kana_mode == Mode::Hiragana);
    assert(std::strcmp(repl.settings_.text16_font, fonts::kDefaultFont) == 0);

    // Persistence failures leave the current editing transaction untouched.
    // Session preferences still apply and are explicitly reported unsaved.
    char temporary[] = "/tmp/cpb-v096-preferences-XXXXXX";
    assert(mkdtemp(temporary));
    const std::string root = std::string(temporary) + "/";
    psram::test_set_available(false);
    repl.program_.set_root(root.c_str());
    assert(repl.program_.initialize(ProgramStorageMode::InternalRam));
    assert(repl.program_.new_program(ProgramSourceMode::Structured));
    const char* row = "PRINT \"existing\"";
    assert(repl.program_.replace_source_rows(0, 0, &row, 1));
    repl.set_current_filename("DRAFT.BAS", false);
    // As in the production Editor transaction, source replacement and
    // publishing the session's dirty state are explicit separate steps.
    row = "PRINT \"edited\"";
    assert(repl.program_.replace_source_rows(0, 1, &row, 1));
    assert(repl.program_.set_dirty(true));
    repl.program_dirty_ = true;
    const auto original = first_row(repl.program_);
    const auto revision = repl.program_.revision();
    assert(repl.program_.is_dirty());
    kana_input::Composition pending;
    pending.set_mode(Mode::Hiragana);
    for (const char letter : std::string("nihon")) assert(pending.append_ascii(letter));
    const std::string preedit = pending.preview();
    repl.apply_settings();
    assert(repl.save_settings());
    const std::string durable = host_config;
    const auto runtime = runtime_screen::current;

    fail_config_write = true;
    config_write_attempts = backup_write_attempts = 0;
    assert(!editor_preferences::persist(TextScreenMode::Text16, Mode::Katakana, Mode::Katakana));
    assert(config_write_attempts > 0 && backup_write_attempts == 1);
    assert(host_config == durable);
    assert(runtime_screen::current == runtime);
    assert(runtime_screen::default_mode == TextScreenMode::Legacy);
    assert(runtime_screen::editor_mode == TextScreenMode::Text16);
    assert(editor_preferences::input_mode == Mode::Katakana);
    assert(editor_preferences::last_kana_mode == Mode::Katakana);
    assert(first_row(repl.program_) == original);
    assert(repl.program_.revision() == revision && repl.program_.is_dirty());
    assert(repl.program_dirty_ && std::strcmp(repl.current_filename_, "DRAFT.BAS") == 0);
    assert(pending.pending() && pending.mode() == Mode::Hiragana);
    assert(std::string(pending.preview()) == preedit);

    storage::data_available = false;
    config_write_attempts = backup_write_attempts = 0;
    assert(!editor_preferences::persist(TextScreenMode::Legacy, Mode::Hiragana, Mode::Hiragana));
    assert(config_write_attempts == 0 && backup_write_attempts == 0);
    assert(editor_preferences::input_mode == Mode::Hiragana);
    assert(host_config == durable && first_row(repl.program_) == original);
    assert(repl.program_.revision() == revision && repl.program_.is_dirty());
    assert(repl.program_dirty_ && pending.pending());
    assert(std::string(pending.preview()) == preedit);
    storage::data_available = true;
    fail_config_write = false;
    assert(editor_preferences::persist(TextScreenMode::Legacy, Mode::Hiragana, Mode::Hiragana));
    repl.load_settings();
    assert(repl.settings_.input_mode == Mode::Hiragana);
    assert(repl.settings_.editor_screen == TextScreenMode::Legacy);

    // Old keys remain Editor-owned; new Program Input and dictionary keys
    // are independent and safely default when absent or unknown.
    host_config="[ui]\ninput_mode=katakana\nlast_kana_mode=katakana\n";
    repl.load_settings();repl.apply_settings();
    assert(editor_preferences::input_mode==Mode::Katakana);
    assert(program_input_preferences::input_mode==Mode::English);
    assert(!std::strcmp(repl.settings_.selected_dictionary,"SKK_M.CPD"));
    for(const auto mode:{Mode::English,Mode::Hiragana,Mode::Katakana,Mode::KanaKanji}) {
        assert(program_input_preferences::persist(mode,Mode::KanaKanji));
        assert(editor_preferences::input_mode==Mode::Katakana);
        repl.load_settings();repl.apply_settings();
        assert(program_input_preferences::input_mode==mode);
        assert(program_input_preferences::last_kana_mode==Mode::KanaKanji);
        assert(editor_preferences::input_mode==Mode::Katakana);
    }
    assert(kana_dictionary::preferences::persist("SKK_L.CPD"));
    repl.load_settings();
    assert(!std::strcmp(repl.settings_.selected_dictionary,"SKK_L.CPD"));
    host_config="[ui]\ninput_mode=hiragana\nprogram_input_mode=bad\nprogram_last_kana_mode=english\nselected_dictionary=../../bad\n";
    repl.load_settings();repl.apply_settings();
    assert(editor_preferences::input_mode==Mode::Hiragana);
    assert(program_input_preferences::input_mode==Mode::English);
    assert(program_input_preferences::last_kana_mode==Mode::Hiragana);
    assert(!std::strcmp(repl.settings_.selected_dictionary,"SKK_M.CPD"));
    assert(repl.save_settings());const auto saved_config=host_config;
    fail_config_write=true;
    assert(!program_input_preferences::persist(Mode::KanaKanji,Mode::KanaKanji));
    assert(program_input_preferences::input_mode==Mode::KanaKanji);
    assert(editor_preferences::input_mode==Mode::Hiragana && host_config==saved_config);
    assert(!kana_dictionary::preferences::persist("SKK_L.CPD"));
    assert(!std::strcmp(repl.settings_.selected_dictionary,"SKK_L.CPD") && host_config==saved_config);
    assert(first_row(repl.program_)==original && repl.program_.revision()==revision && repl.program_.is_dirty());
    fail_config_write=false;

    // The persistence callback cannot retain a destroyed REPL owner.
    {
        Repl temporary_owner;
        temporary_owner.load_settings();
        assert(editor_preferences::context == &temporary_owner);
    }
    assert(editor_preferences::context == nullptr && editor_preferences::save == nullptr);
    assert(program_input_preferences::context==nullptr && program_input_preferences::save==nullptr);
    assert(kana_dictionary::preferences::context==nullptr && kana_dictionary::preferences::save==nullptr);
    assert(!editor_preferences::persist(TextScreenMode::Text16, Mode::English, Mode::Katakana));
    assert(runtime_screen::editor_mode == TextScreenMode::Text16);
    assert(editor_preferences::input_mode == Mode::English);
    assert(editor_preferences::last_kana_mode == Mode::Katakana);
    std::filesystem::remove_all(temporary);
    std::puts("v0.96 CFG preferences/defaults/failure isolation PASS");
}
