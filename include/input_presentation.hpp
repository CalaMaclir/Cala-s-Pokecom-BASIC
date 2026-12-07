#pragma once
#include "input_hotkeys.hpp"
#include "kana_input.hpp"

namespace rmb::input_presentation {
inline constexpr const char* forms = "F1 HIRA F2 KATA F3 H-KANA F4 F-ALPHA F5 H-ALPHA";
inline constexpr const char* program_idle = "F1 EN/KANA F6 HIRA/KATA";
inline bool form_key(int key, kana_input::Form& form) {
    if(key<0x81 || key>0x85) return false;
    form=static_cast<kana_input::Form>(key-0x81);
    return true;
}
// Purpose owns shortcuts/preferences; the transient composition owns forms.
inline const char* labels(InputContext context, kana_input::Mode mode,
                          bool pending, bool selecting) {
    if(context==InputContext::ProgramText) return pending || selecting ? forms : program_idle;
    if(context==InputContext::BasicPrompt && (kana_input::is_kana(mode) || pending || selecting)) return forms;
    if(context==InputContext::Editor && (pending || selecting)) return forms;
    return nullptr;
}
inline bool program_mode_key(int key) { return key==0x81 || key==0x86; }
} // namespace rmb::input_presentation
