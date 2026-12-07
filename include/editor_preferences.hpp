#pragma once

#include "kana_input.hpp"
#include "runtime_screen.hpp"

namespace rmb::editor_preferences {
// Session state has one owner. The REPL installs persistence through RMBASIC.CFG.
inline kana_input::Mode input_mode = kana_input::Mode::English;
inline kana_input::Mode last_kana_mode = kana_input::Mode::Hiragana;
using Persist = bool (*)(TextScreenMode, kana_input::Mode, kana_input::Mode, void*);
inline Persist save = nullptr;
inline void* context = nullptr;

inline kana_input::Mode checked_mode(kana_input::Mode mode) {
    return mode >= kana_input::Mode::English && mode <= kana_input::Mode::KanaKanji
        ? mode : kana_input::Mode::English;
}
inline kana_input::Mode checked_last_mode(kana_input::Mode mode) {
    const auto checked=checked_mode(mode);
    return kana_input::is_kana(checked) ? checked : kana_input::Mode::Hiragana;
}

inline bool persist(TextScreenMode display, kana_input::Mode input, kana_input::Mode last) {
    runtime_screen::editor_mode = display;
    input_mode = checked_mode(input);
    last_kana_mode = checked_last_mode(last);
    return save && save(display, input_mode, last_kana_mode, context);
}
} // namespace rmb::editor_preferences

namespace rmb::program_input_preferences {
// Additive preference owner: old INPUTMODE/LASTKANAMODE remain Editor values.
// Composition/Form/candidate state is local to each LineEditor session.
inline kana_input::Mode input_mode = kana_input::Mode::English;
inline kana_input::Mode last_kana_mode = kana_input::Mode::Hiragana;
using Persist = bool (*)(kana_input::Mode, kana_input::Mode, void*);
inline Persist save = nullptr;
inline void* context = nullptr;
inline bool persist(kana_input::Mode input, kana_input::Mode last) {
    input_mode = editor_preferences::checked_mode(input);
    last_kana_mode = editor_preferences::checked_last_mode(last);
    return save && save(input_mode, last_kana_mode, context);
}
} // namespace rmb::program_input_preferences
