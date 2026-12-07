#include "bluetooth_hid_keyboard_core.hpp"
#include "input_hotkeys.hpp"

#include <cassert>
#include <cstdint>
#include <initializer_list>

using rmb::bluetooth_hid::KeyboardCore;
using rmb::bluetooth_hid::KeyboardLayout;

int main() {
    using namespace rmb::input_hotkeys;
    for (auto layout : {KeyboardLayout::Us, KeyboardLayout::Jis}) {
        for (bool caps : {false,true}) for (std::uint8_t modifiers : {0x04,0x40,0x06,0x60}) {
            for (char letter : {'e','r','c','m','u','s','p'}) {
                const auto usage=static_cast<std::uint8_t>(0x04+letter-'a');
                assert(KeyboardCore::translate_usage(layout,usage,modifiers,caps)==alt_letter(letter));
                KeyboardCore hotkey;hotkey.set_layout(layout);hotkey.set_caps_lock(caps);
                hotkey.handle_report(modifiers,&usage,1,0);
                assert(hotkey.read_key(0)==alt_letter(letter));
                hotkey.handle_report(modifiers,&usage,1,1000);
                assert(hotkey.read_key(1000)==-1&&!KeyboardCore::repeatable(alt_letter(letter)));
                hotkey.handle_report(0,nullptr,0,1001);
                hotkey.handle_report(modifiers,&usage,1,1002);
                assert(hotkey.read_key(1002)==alt_letter(letter));
            }
            assert(KeyboardCore::translate_usage(layout,0x2b,modifiers|0x02,caps)==ShiftTab);
            assert(KeyboardCore::translate_usage(layout,0x2c,modifiers,caps)==' ');
            assert(KeyboardCore::translate_usage(layout,0x05,modifiers,caps)==
                (caps != ((modifiers & 0x22) != 0) ? 'B' : 'b'));
        }
    }
    for (auto layout : {KeyboardLayout::Us, KeyboardLayout::Jis}) {
        for (bool caps : {false, true}) {
            // Both Ctrl keys and either Shift combination normalize through
            // the same dedicated event; HID report repetition is not a press.
            for (std::uint8_t modifiers : {0x01, 0x10, 0x03, 0x12, 0x21, 0x30}) {
                const std::uint8_t space = 0x2c;
                assert(KeyboardCore::translate_usage(layout, space, modifiers, caps)
                    == ToggleKana);
                KeyboardCore hotkey;
                hotkey.set_layout(layout); hotkey.set_caps_lock(caps);
                hotkey.handle_report(modifiers, &space, 1, 0);
                assert(hotkey.read_key(0) == ToggleKana);
                assert(!hotkey.last_key_repeat());
                hotkey.handle_report(modifiers, &space, 1, 1000);
                assert(hotkey.read_key(1000) == -1);
                assert(!KeyboardCore::repeatable(ToggleKana));
                hotkey.handle_report(0, &space, 1, 1001);
                assert(hotkey.read_key(1001) == -1); // Release Ctrl first.
                hotkey.handle_report(0, nullptr, 0, 1002);
                hotkey.handle_report(modifiers, &space, 1, 1003);
                assert(hotkey.read_key(1003) == ToggleKana);
                assert(!hotkey.last_key_repeat());
            }
        }
    }
    KeyboardCore plain_space;
    const std::uint8_t space = 0x2c;
    plain_space.handle_report(0, &space, 1, 0);
    assert(plain_space.read_key(0) == ' ' && !plain_space.last_key_repeat());
    assert(plain_space.read_key(400) == ' ' && plain_space.last_key_repeat());
    plain_space.handle_report(0, nullptr, 0, 401);
    assert(plain_space.read_key(1000) == -1);

    KeyboardCore core;

    const std::uint8_t a[] = {0x04};
    core.handle_report(0, a, 1, 0);
    assert(core.read_key(0) == 'a');
    assert(core.read_key(399) == -1);
    assert(core.read_key(400) == 'a');
    assert(core.last_key_repeat());
    assert(core.read_key(449) == -1);
    assert(core.read_key(450) == 'a');

    core.handle_report(0, nullptr, 0, 451);
    assert(core.read_key(1000) == -1);

    core.handle_report(0x02, a, 1, 1100);
    assert(core.read_key(1100) == 'A');
    assert(!core.last_key_repeat());
    core.handle_report(0, nullptr, 0, 1101);

    const std::uint8_t caps[] = {0x39};
    core.handle_report(0, caps, 1, 1200);
    assert(core.read_key(1200) == 0xc1);
    core.handle_report(0, nullptr, 0, 1201);
    core.handle_report(0, a, 1, 1202);
    assert(core.read_key(1202) == 'A');
    core.handle_report(0, nullptr, 0, 1203);
    core.handle_report(0x02, a, 1, 1204);
    assert(core.read_key(1204) == 'a');
    core.handle_report(0, nullptr, 0, 1205);

    core.set_caps_lock(false);
    core.handle_report(0x01, a, 1, 1300);
    assert(core.read_key(1300) == 1);
    core.handle_report(0, nullptr, 0, 1301);

    const std::uint8_t s[] = {0x16};
    core.handle_report(0x04, s, 1, 1400);
    assert(core.read_key(1400) == 0xe2);
    assert(core.read_key(2000) == -1);
    core.handle_report(0, nullptr, 0, 2001);

    const std::uint8_t f10[] = {0x43};
    core.handle_report(0, f10, 1, 2100);
    assert(core.read_key(2100) == 0x90);
    assert(core.read_key(3000) == -1);
    core.handle_report(0, nullptr, 0, 3001);

    const std::uint8_t left[] = {0x50};
    core.handle_report(0, left, 1, 3100);
    assert(core.read_key(3100) == 0xb4);
    assert(core.read_key(3500) == 0xb4);
    core.handle_report(0, nullptr, 0, 3501);

    core.set_layout(KeyboardLayout::Us);
    const std::uint8_t usage2[] = {0x1f};
    core.handle_report(0x02, usage2, 1, 3600);
    assert(core.read_key(3600) == '@');
    core.handle_report(0, nullptr, 0, 3601);

    core.set_layout(KeyboardLayout::Jis);
    core.handle_report(0x02, usage2, 1, 3700);
    assert(core.read_key(3700) == '"');
    core.handle_report(0, nullptr, 0, 3701);

    const std::uint8_t jis_at[] = {0x2f};
    core.handle_report(0, jis_at, 1, 3800);
    assert(core.read_key(3800) == '@');
    core.handle_report(0, nullptr, 0, 3801);

    const std::uint8_t jis_ro[] = {0x87};
    core.handle_report(0x02, jis_ro, 1, 3900);
    assert(core.read_key(3900) == '_');

    core.reset();
    const std::uint8_t down[] = {0x51};
    core.handle_report(0x02, down, 1, 4000);
    core.handle_report(0, nullptr, 0, 4001); // Release precedes queue drain.
    assert(!core.shift_held());
    assert(core.read_key(4002) == 0xb6);
    assert(core.last_key_shift());
    core.handle_report(0, down, 1, 4003);
    core.handle_report(0x02, down, 1, 4004); // Later Shift must not alter event.
    assert(core.read_key(4005) == 0xb6);
    assert(!core.last_key_shift());
    core.reset();
    assert(!core.last_key_shift());
    return 0;
}
