// The CI generator inserts the actual platform.cpp command-input functions.
// This harness executes them with the actual keyboard + unified drivers.
#include "keyboard_i2c_fake.hpp"
#include "platform.hpp"
#include "dictionary_preferences.hpp"
#include "serial_crlf_filter.hpp"
#include "utf8_text_layout.hpp"
#include "unified_keyboard.hpp"
#include "bluetooth_hid_keyboard.hpp"
#include "bluetooth_hid_ble_keyboard.hpp"
#include <deque>
namespace { int idle_ticks_for_test=0; }

namespace rmb::bluetooth_hid {
int fake_key = -1;
int read_key() { const int v = fake_key; fake_key = -1; return v; }
void set_caps_lock(bool) {}
bool caps_lock_enabled() { return false; }
bool shift_held() { return false; }
bool last_key_repeat() { return false; }
bool last_key_shift() { return false; }
}
namespace rmb::bluetooth_hid_ble {
int fake_key = -1;
int read_key() { const int v = fake_key; fake_key = -1; return v; }
void set_caps_lock(bool) {}
bool caps_lock_enabled() { return false; }
bool shift_held() { return false; }
bool last_key_repeat() { return false; }
bool last_key_shift() { return false; }
}
namespace rmb::picocalc::display {
int cursor_shows=0,cursor_writes=0;
void set_cursor_visible(bool visible) { ++cursor_writes;if(visible) ++cursor_shows; }
}
namespace rmb::platform {
enum class CommandInputSource { None, Local, Serial };
CommandInputSource command_input_source = CommandInputSource::None;
bool command_input_active = false;
int pending_command_key = -1;
bool pending_command_shift=false,pending_command_repeat=false;
detail::SerialCrLfFilter serial_crlf_filter;
StatusRefreshCallback status_refresh_callback = nullptr;
void* status_refresh_context = nullptr;
ScreenshotCallback screenshot_callback = nullptr;
void* screenshot_context = nullptr;
ServiceCallback background_service_callback = nullptr;
void* background_service_context = nullptr;
std::deque<int> serial_queue;
int serial_polls = 0;
bool console_uses_serial() { return true; }
bool fake_lcd=false;
bool console_uses_lcd() { return fake_lcd; }
bool status_area_enabled() { return fake_lcd; }
bool get_battery_status(int& percent, bool& charging) {
    return rmb::picocalc::keyboard::read_battery(percent, charging);
}
bool serial_transfer_active() { return false; }
int console_serial_read(unsigned timeout, bool = false) {
    ++serial_polls;
    if (serial_queue.empty()) { fake_us += timeout; return -1; }
    const int v = serial_queue.front(); serial_queue.pop_front(); return v;
}
void console_local_input() {}
void audio_key_click() {}
bool shift_held() { return rmb::unified_keyboard::shift_held(); }
void enter_sleep_mode(bool) {}
// @PRODUCTION_FUNCTIONS@
}
void reset_input() {
    using namespace rmb::platform;
    serial_queue.clear(); serial_polls = 0;
    serial_crlf_filter = {}; end_command_input(); begin_command_input();
    background_service_callback = nullptr;
}
int main() {
    using namespace rmb::platform;
    using namespace rmb::picocalc::keyboard;

    reset_fake_hardware(); rmb::picocalc::keyboard::init(); reset_input();
    const auto before_timeout=fake_us;
    assert(get_char_timeout(100)==-1);
    assert(fake_us-before_timeout>=100000u&&fake_us-before_timeout<120000u);
    assert(!rmb::platform::last_key_repeat());

    // A cooperative validation tick polls once without the blocking loop's
    // four-millisecond sleep or changing serial/local press ownership.
    reset_fake_hardware(); rmb::picocalc::keyboard::init(); reset_input();
    const auto before_poll=fake_us;
    assert(poll_char()==-1 && fake_us==before_poll && serial_polls==1);
    serial_queue.push_back('X'); assert(poll_char()=='X');
    serial_queue.push_back(0x1b);const auto before_escape=fake_us;
    assert(poll_char()==0x1b && fake_us==before_escape);
    end_command_input(); begin_command_input();

    // Modal overlays suppress initial caret display, every 500-ms blink and
    // post-sleep reappearance in the production command loop.
    fake_lcd=true;command_input_cursor_enabled=false;
    rmb::picocalc::display::cursor_shows=0;rmb::picocalc::display::cursor_writes=0;
    assert(get_char_timeout(1100)==-1);
    assert(rmb::picocalc::display::cursor_shows==0 && rmb::picocalc::display::cursor_writes>0);
    pending_command_key=key_hotkey_sleep;
    assert(get_char_timeout(10)==-1);
    assert(rmb::picocalc::display::cursor_shows==0 && rmb::picocalc::display::cursor_writes>0);
    command_input_cursor_enabled=true;
    assert(get_char_timeout(1)==-1);
    assert(rmb::picocalc::display::cursor_shows>0);
    fake_lcd=false;reset_input();

    // During the 750 ms quiet window, serial wins without any I2C transfer.
    reset_fake_hardware(); rmb::picocalc::keyboard::init(); reset_input();
    int iterations = 0;
    background_service_callback = [](void* context) {
        auto& n = *static_cast<int*>(context);
        if (++n == 40) serial_queue.push_back(13);
    };
    background_service_context = &iterations;
    assert(get_char() == 13);
    assert(iterations == 40 && serial_polls >= 40);
    assert(i2c_write_calls == 0 && !diag().ever_ready);
    end_command_input();

    // Persistent cold-boot address NACK remains passive and serial progresses.
    reset_fake_hardware(); controller_missing = true;
    write_failure_code = PICO_ERROR_GENERIC;
    rmb::picocalc::keyboard::init(); reset_input();
    iterations = 0; background_service_context = &iterations;
    background_service_callback = [](void* context) {
        auto& n = *static_cast<int*>(context);
        if (++n == 300) serial_queue.push_back(13);
    };
    assert(get_char() == 13 && iterations == 300 && serial_polls >= 300);
    assert(diag().health == Health::Waiting);
    assert(diag().startup_attempts > 0 && diag().recovery_attempts == 0);
    end_command_input();

    // The MCU may appear later without restarting the BASIC application.
    controller_missing = false;
    assert(boot_until_ready(3000));
    key_events.emplace_back(1, 13);
    reset_input(); assert(get_char() == 13); end_command_input();

    // Once READY, perpetual read failure still cannot starve late serial input.
    read_failures = 1000; reset_input(); iterations = 0;
    background_service_context = &iterations;
    background_service_callback = [](void* context) {
        auto& n = *static_cast<int*>(context);
        if (++n == 40) serial_queue.push_back(13);
    };
    const auto started = fake_us;
    assert(get_char() == 13);
    assert(iterations == 40 && serial_polls >= 40);
    assert(fake_us - started < 1000000u);
    end_command_input(); read_failures = 0;

    // Ready USB/UART is checked before faulty local hardware, including FIFO full.
    reset_input(); tx_fifo_full = true; serial_queue.push_back(13);
    const int reads = i2c_read_calls;
    assert(get_char() == 13 && i2c_read_calls == reads);
    tx_fifo_full = false; end_command_input();

    // Runtime SDA stuck and LOST/backoff still deliver serial.
    pointer_failures = 3; sda_forced_low = true;
    for (int i = 0; i < 4; ++i) assert(read_key() == -1);
    reset_input(); serial_queue.push_back(13); assert(get_char() == 13);
    end_command_input();
    sda_forced_low = false; sleep_ms(1000);
    while (diag().health != Health::Ok) { assert(read_key() == -1); sleep_ms(4); }

    // Serial owns exactly one line; the next prompt accepts local input.
    reset_input(); serial_queue.push_back('X'); serial_queue.push_back(13);
    assert(get_char() == 'X');
    key_events.emplace_back(1, 'a');
    assert(get_char() == 13);
    end_command_input(); begin_command_input();
    assert(get_char() == 'a'); end_command_input();

    // Local partial line -> runtime LOST -> serial Enter may finish the line.
    begin_command_input(); key_events.emplace_back(1, 'z');
    assert(get_char() == 'z');
    pointer_failures = 3;
    for (int i = 0; i < 3; ++i) assert(read_key() == -1);
    serial_queue.push_back(13); assert(get_char() == 13);
    end_command_input();

    // Classic and BLE input remain usable while the built-in controller is LOST.
    controller_missing = true; reset_input();
    rmb::bluetooth_hid::fake_key = 'c'; assert(get_char() == 'c');
    end_command_input(); begin_command_input();
    rmb::bluetooth_hid_ble::fake_key = 'd'; assert(get_char() == 'd');
    reset_fake_hardware(); rmb::picocalc::keyboard::init();
    assert(boot_until_ready(3000));reset_input();
    key_events.emplace_back(1,0xb4);key_events.emplace_back(2,0xb4);
    assert(get_char()==0xb4&&!rmb::platform::last_key_repeat());
    assert(get_char()==0xb4&&rmb::platform::last_key_repeat());
    // Finish the local input transaction before checking Serial metadata.
    // A healthy local partial line intentionally retains input ownership.
    end_command_input();begin_command_input();
    key_events.emplace_back(3,0xb4);serial_queue.push_back(13);
    assert(get_char()==13&&!rmb::platform::last_key_repeat());
    // Exercise the production command input and unified adapter together.
    // MCU printable HOLD uses state 1, while older HOLD uses state 2.
    end_command_input(); begin_command_input();
    key_events.emplace_back(1, 0xa5);
    key_events.emplace_back(1, ' ');
    assert(get_char() == rmb::input_hotkeys::ToggleKana);
    assert(!rmb::platform::last_key_repeat());
    for (int state : {1, 2}) {
        key_events.emplace_back(state, ' ');
        assert(get_char() == rmb::input_hotkeys::ToggleKana);
        assert(rmb::platform::last_key_repeat());
    }
    key_events.emplace_back(3, 0xa5);
    key_events.emplace_back(1, ' ');
    assert(get_char() == rmb::input_hotkeys::ToggleKana);
    assert(rmb::platform::last_key_repeat());
    key_events.emplace_back(3, ' ');
    key_events.emplace_back(1, ' ');
    assert(get_char() == ' ' && !rmb::platform::last_key_repeat());
    end_command_input(); begin_command_input();
    serial_queue.push_back(0);
    assert(get_char() == 0 && !rmb::platform::last_key_repeat());
    // Explicit Serial modifiers belong to the returned event only.
    reset_input();
    for(int c : {27, 91, 49, 59, 50, 66}) serial_queue.push_back(c);
    assert(get_char()==0xb6 && last_key_shift());
    serial_queue.push_back('x');
    assert(get_char()=='x' && !last_key_shift());
    reset_input();
    pending_command_key=0xb5;pending_command_shift=true;pending_command_repeat=true;
    assert(get_char()==0xb5 && last_key_shift() && rmb::platform::last_key_repeat());
    // Idle preparation is admitted after input, never during poll or RUN.
    reset_input();
    rmb::kana_dictionary::preparation_service.tick=[] { ++idle_ticks_for_test; };
    {
        rmb::kana_dictionary::IdlePreparationScope scope(true);
        serial_queue.push_back('a');assert(get_char()=='a');
        assert(idle_ticks_for_test==0);
        assert(poll_char()==-1 && idle_ticks_for_test==0);
        program_execution_depth=1;
        assert(get_char_timeout(1)==-1 && idle_ticks_for_test==0);
        program_execution_depth=0;
        assert(get_char_timeout(10)==-1 && idle_ticks_for_test>0);
    }
    const int completed_ticks=idle_ticks_for_test;
    assert(get_char_timeout(1)==-1 && idle_ticks_for_test==completed_ticks);
    rmb::kana_dictionary::preparation_service={};
    // Serial NUL remains a byte, with no local modifier interpretation.
    unsigned char bios=123;
    const auto writes_before=i2c_write_calls;
    (void)cached_bios_version_value(bios);
    assert(i2c_write_calls==writes_before);
    // Idle input advances the deferred battery transaction and repaints only
    // on a changed good sample. Pending battery work must not delay Serial.
    reset_fake_hardware(); rmb::picocalc::keyboard::init(); reset_input();
    assert(boot_until_ready()); fake_lcd=true;
    int battery_refreshes=0;
    status_refresh_context=&battery_refreshes;
    status_refresh_callback=[](void* context) { ++*static_cast<int*>(context); };
    battery_reply=0x80 | 73;
    assert(get_char_timeout(80)==-1 && battery_refreshes==1);
    int percent=-1;bool charging=false;
    assert(get_battery_status(percent,charging) && percent==73 && charging);
    assert(get_char_timeout(80)==-1 && battery_refreshes==1);
    battery_reply=45;sleep_ms(2000);
    assert(get_char_timeout(80)==-1 && battery_refreshes==2);
    assert(get_battery_status(percent,charging) && percent==45 && !charging);
    // Runtime polling is throttled to 200 ms for ordinary keyboard work, but
    // a battery response in progress must continue in short cooperative steps.
    sleep_ms(2000);battery_reply=44;
    for(int i=0;i<60;++i) {
        const auto before=fake_us;
        assert(poll_char()==-1 && fake_us-before<=12000u);
        sleep_ms(4);
    }
    assert(battery_refreshes==3);
    assert(get_battery_status(percent,charging) && percent==44 && !charging);
    sleep_ms(2000);
    assert(get_battery_status(percent,charging));
    // Once a battery query is pending, a ready Serial byte still wins first.
    serial_queue.push_back(13);
    const auto before_serial=fake_us;
    const int before_serial_writes=i2c_write_calls;
    assert(get_char()==13 && fake_us==before_serial);
    assert(i2c_write_calls==before_serial_writes);
    status_refresh_callback=nullptr;fake_lcd=false;
    std::puts("production input progress with cold-boot deferral passed");
}
