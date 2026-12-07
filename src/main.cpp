#include "platform.hpp"
#include "firmware_update.hpp"
#include "web_firmware_update.hpp"
#include "psram.hpp"
#include "repl.hpp"
#include "font_service.hpp"
#include "kana_dictionary.hpp"

int main() {
    rmb::platform::init();
    rmb::firmware_update::bind();
    rmb::web_update::bind();
    // Optional carrier PSRAM must never block normal SRAM-only startup.
    (void)rmb::psram::init();
    rmb::fonts::bind_sd_service();
    rmb::kana_dictionary::bind_sd_service();

    // Keep the program store in static storage (BSS), not on the small
    // embedded runtime stack.
    static rmb::Repl repl;
    repl.run();

    return 0;
}
