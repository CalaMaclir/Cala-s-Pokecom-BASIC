#include "keyboard_i2c_fake.hpp"
#include "keyboard_i2c_read.hpp"
#include "input_hotkeys.hpp"

int main() {
    using namespace rmb::picocalc::keyboard;

    // ClockworkPi MCU Shift+arrow entries emit page codes (d6/d7). HOLD
    // events must reach the candidate owner, and release must stop the burst.
    for(int page:{0xd6,0xd7}) {
        reset_fake_hardware();init();assert(boot_until_ready());
        key_events.emplace_back(1,0xa2);key_events.emplace_back(1,page);
        assert(poll_for_key()==page && shift_held() && !last_key_repeat());
        assert(navigation_key_held(page));
        key_events.emplace_back(2,page);
        assert(poll_for_key()==page && last_key_repeat());
        key_events.emplace_back(3,page);key_events.emplace_back(3,0xa2);
        key_events.emplace_back(1,'x');assert(poll_for_key()=='x');
        assert(!navigation_key_held(page) && !shift_held());
    }

    // Ctrl+Space is a local command, including the MCU's state-1 HOLD
    // encoding. Its repeats must remain the same command until release.
    for (int control : {0xa5, 0x7e}) for (bool caps : {false, true}) {
        reset_fake_hardware(); init(); assert(boot_until_ready());
        set_caps_lock(caps);
        key_events.emplace_back(1, control);
        key_events.emplace_back(1, ' ');
        assert(poll_for_key() == rmb::input_hotkeys::ToggleKana);
        assert(!last_key_repeat());
        rmb::input_hotkeys::EventOwner owner;
        assert(!owner.begin(rmb::input_hotkeys::ToggleKana, last_key_repeat()));
        owner.consume(rmb::input_hotkeys::ToggleKana);
        for (int state : {1, 2}) {
            key_events.emplace_back(state, ' ');
            assert(poll_for_key() == rmb::input_hotkeys::ToggleKana);
            assert(last_key_repeat());
            assert(owner.begin(rmb::input_hotkeys::ToggleKana, last_key_repeat()));
        }
        key_events.emplace_back(3, ' ');
        key_events.emplace_back(1, ' ');
        assert(poll_for_key() == rmb::input_hotkeys::ToggleKana);
        assert(!last_key_repeat()); // An independent press with Ctrl held.
        key_events.emplace_back(3, control);
        key_events.emplace_back(1, ' ');
        assert(poll_for_key() == rmb::input_hotkeys::ToggleKana);
        assert(last_key_repeat()); // Ctrl release must not leak repeat text.
        key_events.emplace_back(3, ' ');
        key_events.emplace_back(1, ' ');
        assert(poll_for_key() == ' ' && !last_key_repeat());
        key_events.emplace_back(1, ' ');
        assert(poll_for_key() == ' '); // Ordinary MCU text repeat is preserved.
        key_events.emplace_back(3, ' ');
        key_events.emplace_back(1, control);
        key_events.emplace_back(1, 'a');
        assert(poll_for_key() == 1); // Existing control-letter contract.
        key_events.emplace_back(0, ' ');
        key_events.emplace_back(1, 0);
        key_events.emplace_back(1, '?');
        assert(poll_for_key() == '?'); // Empty/NUL is never a toggle.
        key_events.emplace_back(3, control);
    }

    // Execute actual MCU event decoding, including state-2 repeat suppression.
    reset_fake_hardware();init();assert(boot_until_ready());
    for (bool caps : {false,true}) for (bool shift : {false,true}) {
        set_caps_lock(caps);
        key_events.emplace_back(1,0xa1);
        key_events.emplace_back(shift?1:3,0xa2);
        for (char letter : {'e','E','r','R','c','C','m','M','u','U','s','S','p','P'}) {
            key_events.emplace_back(1,letter);
            assert(poll_for_key()==rmb::input_hotkeys::alt_letter(letter));
            key_events.emplace_back(2,letter);
            key_events.emplace_back(3,letter);
            key_events.emplace_back(1,'?');
            assert(poll_for_key()=='?');
        }
        key_events.emplace_back(3,0xa1);key_events.emplace_back(3,0xa2);
        key_events.emplace_back(1,0xd2);assert(poll_for_key()==0xd2);
        key_events.emplace_back(1,' ');assert(poll_for_key()==' ');
        assert(rmb::input_hotkeys::alt_letter('b')==-1);
    }

    // Cold boot must be electrically quiet and backlight writes are queued.
    reset_fake_hardware(); init();
    assert(diag().health == Health::Initializing);
    assert(diag().startup_phase == StartupPhase::BootQuiet);
    assert(i2c_init_calls == 0 && i2c_write_calls == 0);
    assert(set_lcd_backlight(160));
    assert(i2c_write_calls == 0);
    fake_us = 749000u; assert(read_key() == -1);
    assert(i2c_init_calls == 0 && i2c_write_calls == 0);
    fake_us = 750000u; assert(read_key() == -1);
    assert(boot_until_ready());
    assert(first_write_us >= 780000u);
    assert(diag().startup_attempts == 1);
    assert(diag().first_try_recorded && diag().first_ack_recorded);
    assert(diag().first_ack_ms >= diag().first_try_ms + 16u);
    assert(diag().ever_ready && diag().health == Health::Ok);
    for (int i = 0; i < 4; ++i) {
        assert(read_key() == -1); sleep_ms(4);
    }
    assert(last_write_register == 0x85 && last_write_value == 160);

    // Empty FIFO is healthy, and a real event remains available.
    const auto errors_after_boot = diag().total_errors;
    for (int i = 0; i < 100; ++i) { assert(read_key() == -1); sleep_ms(4); }
    assert(diag().total_errors == errors_after_boot);
    key_events.emplace_back(1, 13); assert(poll_for_key() == 13);

    // Lines must remain continuously high before I2C1 is initialized.
    reset_fake_hardware(); sda_forced_low = true; init();
    service_keyboard_ms(1400);
    assert(i2c_init_calls == 0 && i2c_write_calls == 0);
    assert(diag().startup_phase == StartupPhase::WaitBusIdle);
    assert(!diag().sda_high && diag().scl_high);
    sda_forced_low = false;
    assert(boot_until_ready());

    // Before first ACK, address NACKs are passive: no GPIO clock recovery and
    // no active recovery counter. A later MCU response becomes READY.
    reset_fake_hardware(); controller_missing = true;
    write_failure_code = PICO_ERROR_GENERIC; init();
    service_keyboard_ms(3000);
    assert(!diag().ever_ready && diag().health == Health::Waiting);
    assert(diag().last_error == I2cError::AddressNack);
    assert(diag().startup_attempts >= 3);
    assert(diag().recovery_attempts == 0 && scl_low_pulses == 0);
    controller_missing = false;
    assert(boot_until_ready(3000));
    assert(diag().ever_ready && diag().first_ack_recorded);

    // Auxiliary success must not hide repeated key-register failures.
    int battery_percent; bool battery_charging;
    assert(!read_battery(battery_percent, battery_charging));
    assert(battery_percent == -1 && !battery_charging);
    assert(read_key() == -1);
    sleep_ms(16); assert(read_key() == -1);
    assert(read_battery(battery_percent, battery_charging));
    assert(battery_percent == 80 && !battery_charging);
    for (unsigned failure = 1; failure <= 2; ++failure) {
        pointer_failures = 1;
        assert(read_key() == -1);
        sleep_ms(2000);
        assert(read_battery(battery_percent, battery_charging));
        assert(read_key() == -1 && selected_register == 0x0b);
        sleep_ms(16); assert(read_key() == -1); // Actual auxiliary I2C success.
        assert(diag().consecutive_errors == failure);
        assert(diag().health == Health::Degraded);
    }
    pointer_failures = 1;
    assert(read_key() == -1);
    assert(diag().health == Health::Lost);
    const auto recovery_deadline = fake_us + 300000u;
    while (diag().recoveries == 0 && fake_us < recovery_deadline) {
        assert(read_key() == -1); sleep_ms(4);
    }
    assert(diag().recoveries == 1 && diag().health == Health::Ok);

    // Runtime stuck SDA uses the active nine-clock recovery and backoff.
    pointer_failures = 3; sda_forced_low = true;
    for (int i = 0; i < 4; ++i) assert(read_key() == -1);
    assert(diag().health == Health::Lost);
    assert(diag().last_error == I2cError::SdaStuck && scl_low_pulses >= 9);
    const std::uint32_t recovery_attempts = diag().recovery_attempts;
    const auto backoff_start = fake_us;
    fake_us = backoff_start + 999000u;
    assert(read_key() == -1 && diag().recovery_attempts == recovery_attempts);
    fake_us = backoff_start + 1000000u;
    assert(read_key() == -1 && diag().recovery_attempts == recovery_attempts + 1);
    sda_forced_low = false; sleep_ms(1000);
    const auto second_recovery_deadline = fake_us + 300000u;
    while (diag().health != Health::Ok && fake_us < second_recovery_deadline) {
        assert(read_key() == -1); sleep_ms(4);
    }
    assert(diag().health == Health::Ok);

    // The SDK read preflight remains bounded with a full TX FIFO.
    tx_fifo_full = true;
    const auto before = fake_us; const int reads = i2c_read_calls;
    std::uint8_t data[2] = {};
    assert(detail::bounded_i2c_read(i2c1, 0x1f, data, 2, 5000)
        == PICO_ERROR_TIMEOUT);
    assert(fake_us - before == 5000u && i2c_read_calls == reads);
    tx_fifo_full = false;

    // Safe BIOS identification neither consumes FIFO nor clears key failures.
    key_events.emplace_back(1, 'v');
    unsigned char bios = 0xff;
    assert(read_bios_version(bios) && bios == 0x16);
    assert(selected_register == 0x01 && key_events.size() == 1);
    const int cached_writes = i2c_write_calls;
    assert(read_bios_version(bios) && i2c_write_calls == cached_writes);
    key_events.emplace_back(1, 'a'); assert(read_key() == -1);
    const int selected = selected_register;
    int percent; bool charging;
    assert(read_battery(percent, charging) && percent == 80 && !charging);
    unsigned char level; assert(!get_lcd_backlight(level));
    RtcDateTime rtc; assert(!read_rtc(rtc));
    assert(selected_register == selected);
    reconfigure_bus_clock(); assert(baud_calls == 1);
    assert(poll_for_key() == 'v');

    // Sampling while a key response is pending must preserve the dequeued key.
    // All other users must also leave a pending battery response untouched.
    reset_fake_hardware(); init();
    const int cold_writes = i2c_write_calls;
    assert(!read_battery(percent, charging) && percent == -1 && !charging);
    assert(i2c_write_calls == cold_writes); // No I2C during boot quiet.
    assert(boot_until_ready());
    battery_reply = 0x80 | 73;
    key_events.emplace_back(1, 'k');
    // The queued initial battery query is serviced without a blocking sleep.
    auto before_battery = fake_us;
    assert(read_key() == -1 && selected_register == 0x0b);
    assert(fake_us - before_battery <= 5000u && poll_pending());
    const int battery_writes = i2c_write_calls;
    unsigned char ignored_level = 0;
    unsigned char ignored_bios = 0;
    assert(!read_battery(percent, charging));
    assert(!get_lcd_backlight(ignored_level));
    assert(!read_bios_version(ignored_bios));
    assert(!read_rtc(rtc));
    assert(!write_rtc(rtc));
    assert(i2c_write_calls == battery_writes && selected_register == 0x0b);
    sleep_ms(16); assert(read_key() == -1);
    assert(read_battery(percent, charging) && percent == 73 && charging);
    assert(poll_for_key() == 'k');
    const int cached_reads = i2c_read_calls;
    for (int i = 0; i < 100; ++i)
        assert(read_battery(percent, charging) && percent == 73 && charging);
    assert(i2c_read_calls == cached_reads); // Cached reads do no I2C work.

    sleep_ms(2000);
    key_events.emplace_back(1, 'q');
    assert(read_key() == -1 && selected_register == 0x09);
    assert(read_battery(percent, charging) && percent == 73 && charging);
    assert(selected_register == 0x09); // Do not overwrite a queued key reply.
    sleep_ms(16); assert(read_key() == 'q');
    assert(read_key() == -1 && selected_register == 0x0b);
    const auto errors_before_battery = diag().total_errors;
    read_failures = 1;
    sleep_ms(16); assert(read_key() == -1);
    assert(read_battery(percent, charging) && percent == 73 && charging);
    assert(diag().total_errors == errors_before_battery + 1);
    assert(diag().health == Health::Degraded); // Retention must not hide errors.
    // Retain the sample through Lost and the recovery handshake as well.
    pointer_failures = 2;
    assert(read_key() == -1); assert(read_key() == -1);
    assert(diag().health == Health::Lost);
    assert(read_battery(percent, charging) && percent == 73 && charging);
    service_keyboard_ms(1500);
    assert(diag().health == Health::Ok);
    assert(read_battery(percent, charging) && percent == 73 && charging);
    battery_reply = 45;
    sleep_ms(2000); assert(read_battery(percent, charging));
    key_events.emplace_back(1, '!');
    assert(poll_for_key() == '!');
    assert(read_battery(percent, charging) && percent == 45 && !charging);
    // A genuine reinitialization has no known sample; never invent a percent.
    init(); assert(!read_battery(percent, charging) && percent == -1 && !charging);

    // Failed first sample remains unknown. A pointer fault never turns the
    // old MCU response into a battery reading, and retries are rate limited.
    reset_fake_hardware(); init(); assert(boot_until_ready());
    assert(!read_battery(percent, charging)); pointer_failures = 1;
    assert(read_key() == -1);
    assert(!read_battery(percent, charging) && percent == -1 && !charging);
    const auto errors_after_battery_pointer = diag().total_errors;
    key_events.emplace_back(1, '?'); assert(poll_for_key() == '?');
    assert(diag().total_errors == errors_after_battery_pointer);
    battery_reply = 0xff;
    sleep_ms(2000); assert(!read_battery(percent, charging));
    key_events.emplace_back(1, '?'); assert(poll_for_key() == '?');
    assert(read_battery(percent, charging) && percent == 100 && charging);

    // The two-second refresh interval must survive the 32-bit millisecond wrap.
    reset_fake_hardware(); fake_us = (std::uint64_t{0xffffffffu} - 1000u) * 1000u;
    init(); assert(boot_until_ready());
    assert(!read_battery(percent, charging));
    key_events.emplace_back(1, '?'); assert(poll_for_key() == '?');
    assert(read_battery(percent, charging) && percent == 80);
    sleep_ms(2000); battery_reply = 0;
    assert(read_battery(percent, charging) && percent == 80);
    key_events.emplace_back(1, '?'); assert(poll_for_key() == '?');
    assert(read_battery(percent, charging) && percent == 0 && !charging);

    // Startup failures reinitialize only the RP2350 controller. No clocks or
    // STOP are driven, and an unread MCU key survives until READY.
    for (bool scl_low : {false, true}) {
        reset_fake_hardware();
        sda_forced_low = !scl_low; scl_forced_low = scl_low; init();
        service_keyboard_ms(3000);
        assert(!diag().ever_ready && i2c_init_calls == 0 && scl_low_pulses == 0);
        sda_forced_low = scl_forced_low = false;
        key_events.emplace_back(1, 'l');
        assert(boot_until_ready() && poll_for_key() == 'l');
    }
    for (int fault = 0; fault < 4; ++fault) {
        reset_fake_hardware(); init();
        if (fault == 0) pointer_failures = 1;
        if (fault == 1) read_failures = 1;
        if (fault == 2) short_reads = 1;
        if (fault == 3) { service_keyboard_ms(800); tx_fifo_full = true; }
        service_keyboard_ms(950);
        assert(diag().total_errors >= 1);
        assert(diag().recovery_attempts == 0 && scl_low_pulses == 0);
        assert(i2c_deinit_calls >= 1);
        tx_fifo_full = false;
        assert(boot_until_ready());
    }
    reset_fake_hardware(); controller_missing = true;
    write_failure_code = PICO_ERROR_GENERIC; init();
    service_keyboard_ms(600000); // Ten simulated minutes, no wall-clock sleep.
    assert(!diag().ever_ready && scl_low_pulses == 0);
    assert(diag().startup_attempts > 500 && diag().startup_attempts < 700);
    assert(diag().total_errors == diag().startup_attempts);
    assert(i2c_deinit_calls > 500 && diag().recovery_attempts == 0);
    controller_missing = false;
    assert(boot_until_ready(2000));

    // LOST releases host repeat/modifiers immediately, even during failed
    // recovery. Repeated successful recovery never consumes the key FIFO.
    for (int cycle = 0; cycle < 3; ++cycle) {
        key_events.emplace_back(1, 0xa5); // Ctrl
        key_events.emplace_back(1, ' ');
        assert(poll_for_key() == rmb::input_hotkeys::ToggleKana);
        key_events.emplace_back(3, 0xa5);
        key_events.emplace_back(1, 0xa1); // Alt
        key_events.emplace_back(1, 0xa2); // Shift
        key_events.emplace_back(1, 0xb7); // Right
        assert(poll_for_key() == 0xb7);
        set_caps_lock(true);
        assert(navigation_key_held(0xb7) && shift_held());
        controller_missing = true; write_failure_code = PICO_ERROR_GENERIC;
        for (int i = 0; i < 3; ++i) assert(read_key() == -1);
        assert(diag().health == Health::Lost);
        assert(!navigation_key_held(0xb7) && !shift_held() && !caps_lock_enabled());
        service_keyboard_ms(1500);
        assert(diag().health == Health::Lost && !navigation_key_held(0xb7));
        controller_missing = false;
        key_events.emplace_back(1, ' ');
        key_events.emplace_back(3, ' ');
        key_events.emplace_back(1, 'e');
        assert(poll_for_key(600) == ' '); // no stale ToggleKana ownership
        assert(poll_for_key(600) == 'e'); // no stale Alt+E or Shift
        assert(diag().health == Health::Ok);
        assert(key_events.empty());
    }

    // Actual startup + runtime deadlines cross 32-bit millis rollover.
    reset_fake_hardware();
    fake_us = static_cast<std::uint64_t>(UINT32_MAX - 400u) * 1000u;
    init(); assert(boot_until_ready());
    fake_us = static_cast<std::uint64_t>(UINT32_MAX) * 1000u * 2u - 500000u;
    pointer_failures = 3;
    for (int i = 0; i < 3; ++i) assert(read_key() == -1);
    controller_missing = true; service_keyboard_ms(700);
    controller_missing = false; key_events.emplace_back(1, 'w');
    assert(poll_for_key(600) == 'w');

    // Reclocking at every supported CPU profile preserves pending responses.
    for (int mhz : {75, 100, 150, 200}) {
        (void)mhz; // fake i2c_set_baudrate checks the 10 kHz contract.
        key_events.emplace_back(1, 't'); assert(read_key() == -1);
        const auto pending_register = selected_register;
        reconfigure_bus_clock();
        assert(selected_register == pending_register && key_events.empty());
        assert(poll_for_key() == 't');
    }
    assert(baud_calls == 4);

    std::puts("keyboard cold-boot startup and bounded recovery passed");
}
