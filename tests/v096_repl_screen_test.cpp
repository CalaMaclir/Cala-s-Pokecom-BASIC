// Real REPL/compiler/VM output must survive the transition back to the prompt.
// Only LCD SPI/GPIO and unrelated hardware services are stubbed. Assertions
// inspect the production renderer's retained cells, not the serial transcript.
#include "../src/platform/picocalc/display.cpp"
#define CPB_PRODUCTION_DISPLAY_FIXTURE 1
#include "benchmark_platform.hpp"
#include <sstream>

namespace {
std::string visible_text() {
    using namespace rmb::picocalc::display;
    std::string result;
    if (screen_mode() == rmb::TextScreenMode::Text16) {
        for (int row = 0; row < text16->rows; ++row) {
            for (auto cp : text16->shadow[row]) {
                if (cp == rmb::Text16Console::continuation) continue;
                char bytes[4];
                result.append(bytes, rmb::utf8::encode(cp, bytes));
            }
            result += '\n';
        }
    } else {
        for (int row = fixed_status_area ? status_rows : 0;
             row < text_rows - (fixed_function_key_bar ? 1 : 0); ++row) {
            result.append(text_shadow[row], text_columns);
            result += '\n';
        }
    }
    return result;
}

void store_source(rmb::Repl& repl, bool structured, const std::string& source) {
    using namespace rmb;
    assert(repl.program_.new_program(structured ? ProgramSourceMode::Structured
                                               : ProgramSourceMode::ClassicNumbered));
    std::istringstream input(source);
    std::string row;
    int line = 10;
    while (std::getline(input, row)) {
        if (structured) {
            const char* rows[] = {row.c_str()};
            assert(repl.program_.replace_source_rows(repl.program_.size(), 0, rows, 1));
        } else {
            assert(repl.program_.set_line(line, row.c_str()));
            line += 10;
        }
    }
}
}

int main() {
    using namespace rmb;
    char temporary[] = "/tmp/cpb-v096-repl-screen-XXXXXX";
    assert(mkdtemp(temporary));
    const std::string root = std::string(temporary) + "/";
    auto repl = std::make_unique<Repl>();
    repl->program_.set_root(root.c_str());
    assert(repl->program_.initialize(ProgramStorageMode::InternalRam));
    runtime_screen::apply = picocalc::display::set_screen_mode;
    runtime_screen::editor_active = false;
    {
        runtime_screen::PreserveOutput outer;
        { runtime_screen::PreserveOutput inner; }
        assert(runtime_screen::preserve_output);
    }
    assert(!runtime_screen::preserve_output);

    // Follow the boot config/apply/clear/banner path with the real display.
    // Legacy cursor rows include the status area; TEXT16 rows already start
    // below it. The first body row must contain the banner in either layout.
    for (auto mode : {TextScreenMode::Legacy, TextScreenMode::Text16}) {
        for (bool status : {false, true}) {
            host_config = std::string("[ui]\nruntime_screen=") +
                (mode == TextScreenMode::Text16 ? "TEXT16" : "LEGACY") +
                "\nstatus=" + (status ? "on\n" : "off\n");
            repl->load_settings();
            repl->apply_settings();
            platform::clear_lcd();
            output.clear();
            repl->print_banner();
            const auto banner = visible_text();
            assert(banner.rfind("----------------------------------------", 0) == 0);
            assert(banner.find("Cala's Pokecom BASIC") != std::string::npos);
            assert(output.rfind("--------------------------------------------\r\n", 0) == 0);
            repl->print_prompt();
            assert(visible_text().find("BASIC> ") != std::string::npos);
            assert(runtime_screen::current == mode);
            assert(runtime_screen::default_mode == mode);

            // A fresh console prompt obeys the same body coordinate rule.
            platform::clear_lcd();
            repl->print_prompt();
            assert(visible_text().rfind("BASIC> ", 0) == 0);
            assert(platform::cursor_row() ==
                (mode == TextScreenMode::Legacy && status ? 3 : 0));
        }
    }
    host_config.clear();
    repl->settings_.status_enabled = true;

    for (auto mode : {TextScreenMode::Legacy, TextScreenMode::Text16}) {
      for (auto default_mode : {TextScreenMode::Legacy, TextScreenMode::Text16}) {
        for (bool structured : {false, true}) {
            for (const char* ending : {"END\n", "STOP\n", "A=1/0\n",
                                      "SLEEP 20\nGOTO 20\n", "HANDLER"}) {
                runtime_screen::default_mode = default_mode;
                assert(runtime_screen::set(default_mode));
                platform::set_status_area_enabled(true);
                platform::set_function_key_bar_enabled(true);
                platform::clear_lcd();
                platform::set_cursor_position(0, default_mode == TextScreenMode::Text16 ? 0 : 3);
                output.clear();
                sleep_calls = 0;
                break_after_sleep_calls = -1;
                const bool changes_mode = mode != default_mode;
                std::string source = changes_mode
                    ? (mode == TextScreenMode::Text16 ? "SCREENMODE TEXT16\n" : "SCREENMODE LEGACY\n")
                    : "";
                source += "PRINT \"OUTPUT-KEEP日本語\"\n";
                const bool handler = std::strcmp(ending, "HANDLER") == 0;
                const bool breaking = std::strstr(ending, "SLEEP") != nullptr;
                const bool error = std::strstr(ending, "1/0") != nullptr;
                if (handler) {
                    if (structured)
                        source += "TRY\nA=1/0\nCATCH\nPRINT \"HANDLER-KEEP\"\nEND TRY\nEND\n";
                    else source += changes_mode
                        ? "ON ERROR GOTO 60\nA=1/0\nEND\nPRINT \"HANDLER-KEEP\"\nRESUME 50\n"
                        : "ON ERROR GOTO 50\nA=1/0\nEND\nPRINT \"HANDLER-KEEP\"\nRESUME 40\n";
                } else if (breaking && structured) {
                    source += "DO\nSLEEP 20\nLOOP\n";
                } else source += ending;
                if (breaking) break_after_sleep_calls = 1;
                store_source(*repl, structured, source);
                const auto revision = repl->program_.revision();
                repl->run_program();
                break_after_sleep_calls = -1;
                repl->print_prompt();
                const auto screen = visible_text();
                assert(screen.find("OUTPUT-KEEP") != std::string::npos);
                if (mode == TextScreenMode::Text16)
                    assert(screen.find("日本語") != std::string::npos);
                assert(screen.find("[RUN]") != std::string::npos);
                assert(screen.find("BASIC> ") != std::string::npos);
                if (handler) assert(screen.find("HANDLER-KEEP") != std::string::npos);
                if (error) assert(screen.find("DIVISION BY ZERO") != std::string::npos);
                if (breaking) assert(screen.find("BREAK") != std::string::npos);
                assert(repl->program_.revision() == revision);
                assert(picocalc::display::screen_mode() == mode);
                assert(runtime_screen::current == mode);
                assert(runtime_screen::default_mode == default_mode);
                assert(!runtime_screen::preserve_output);
                repl->print_prompt();
                assert(visible_text().find("OUTPUT-KEEP") != std::string::npos);

                // A new RUN starts in the configured mode without changing it.
                store_source(*repl, structured, "PRINT \"DEFAULT-RUN\"\nEND\n");
                repl->run_program();
                repl->print_prompt();
                assert(runtime_screen::current == default_mode);
                assert(picocalc::display::screen_mode() == default_mode);
                assert(visible_text().find("DEFAULT-RUN") != std::string::npos);
            }
        }
      }

        // Direct execution uses the same VM cleanup and prompt rendering path.
        const auto direct_default = mode == TextScreenMode::Text16
            ? TextScreenMode::Legacy : TextScreenMode::Text16;
        runtime_screen::default_mode = direct_default;
        assert(runtime_screen::set(mode));
        platform::clear_lcd();
        platform::set_cursor_position(0, mode == TextScreenMode::Text16 ? 0 : 3);
        repl->run_direct_line("PRINT \"DIRECT-KEEP\"");
        repl->print_prompt();
        assert(visible_text().find("DIRECT-KEEP") != std::string::npos);
        assert(visible_text().find("BASIC> ") != std::string::npos);
        assert(runtime_screen::current == mode);
        assert(runtime_screen::default_mode == direct_default);
        repl->run_direct_line(mode == TextScreenMode::Text16
            ? "SCREENMODE TEXT16:PRINT \"DIRECT-MODE-KEEP\""
            : "SCREENMODE LEGACY:PRINT \"DIRECT-MODE-KEEP\"");
        repl->print_prompt();
        assert(visible_text().find("DIRECT-MODE-KEEP") != std::string::npos);
        assert(runtime_screen::current == mode);

        // An explicit CLS still clears previous output through the real display.
        repl->run_direct_line("CLS");
        repl->print_prompt();
        assert(visible_text().find("DIRECT-KEEP") == std::string::npos);
        assert(visible_text().find("DIRECT-MODE-KEEP") == std::string::npos);
        assert(visible_text().find("BASIC> ") != std::string::npos);
    }

    runtime_screen::apply = nullptr;
    std::filesystem::remove_all(root);
    std::puts("v0.96 real REPL/VM/display output retention PASS");
}
