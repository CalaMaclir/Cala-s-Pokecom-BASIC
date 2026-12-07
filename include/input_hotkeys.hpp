#pragma once

namespace rmb {
// Input purpose is independent from workflow shortcuts and saved preferences.
// Dialogs deliberately keep the existing English keyboard input contract.
enum class InputContext {
    BasicPrompt, Editor, ProgramText, ProgramNumber,
    NumericDialog, FileNameDialog, SearchDialog, SettingsTextDialog
};
struct InputPolicy {
    InputContext context;
    bool workflow_shortcuts;
    bool ime_allowed;
    static constexpr InputPolicy for_context(InputContext context) {
        return {context, context == InputContext::BasicPrompt,
                context == InputContext::BasicPrompt || context == InputContext::Editor ||
                context == InputContext::ProgramText};
    }
};
} // namespace rmb

namespace rmb::input_hotkeys {
// Local key events, outside printable ASCII. System values stay compatible.
inline constexpr int Screenshot = 0xe2;
inline constexpr int Sleep = 0xe3;
inline constexpr int Editor = 0xe4;
inline constexpr int Run = 0xe5;
inline constexpr int ControlCenter = 0xe6;
inline constexpr int Match = 0xe7;
inline constexpr int Outdent = 0xe8;
inline constexpr int ShiftTab = 0xe9;
// 0xea belongs to the Files popup's Go to Root action.
inline constexpr int ToggleKana = 0xeb;

// Physical keyboards supply modifier state. Serial NUL has no such state and
// retains its existing byte semantics instead of becoming an IME command.
inline constexpr int control_space(bool control, int key) {
    return control && key == ' ' ? ToggleKana : key;
}

// The internal keyboard already emits F6..F10 for Shift+F1..F5. External
// keyboards can emit F1..F5 plus Shift; normalize only those base codes.
// F10 is 0x90 in the PicoCalc protocol, not the consecutive value 0x8a.
inline constexpr int normalize_function_key(int key, bool shift) {
    if (!shift || key < 0x81 || key > 0x85) return key;
    return key == 0x85 ? 0x90 : key + 5;
}

// Shared across UI layers and transitions. A handled command press owns its
// repeats until the next independent press. Navigation callers intentionally
// do not claim their repeatable Up/Down events. Serial bytes have no repeat
// metadata and are consequently treated as independent presses.
// Preserve handled presses through a change of UI owner (Editor/Files/INPUT
// back to the prompt). This stores one raw event identity, never IME state.
inline int transition_claimed_key = -1;
class EventOwner {
public:
    bool begin(int key, bool repeat) {
        if (key < 0) return false;
        if (!repeat) { claimed_key_ = transition_claimed_key = -1; return false; }
        // Only the latest shared claim is live. Another UI's independent
        // press must also release an old owner's local diagnostic identity.
        return transition_claimed_key >= 0 && key == transition_claimed_key;
    }
    void consume(int key) { claimed_key_ = transition_claimed_key = key; }
    int consumed_key() const { return claimed_key_; }
    void reset() { claimed_key_ = -1; }
private:
    int claimed_key_ = -1;
};

inline int alt_letter(int letter) {
    if (letter >= 'A' && letter <= 'Z') letter += 'a' - 'A';
    switch (letter) {
    case 's': return Screenshot;
    case 'p': return Sleep;
    case 'e': return Editor;
    case 'r': return Run;
    case 'c': return ControlCenter;
    case 'm': return Match;
    case 'u': return Outdent;
    default: return -1;
    }
}
inline bool prompt_action(int key) {
    return key == Editor || key == Run || key == ControlCenter;
}
inline bool workflow_event(int key) {
    return key >= Editor && key <= ShiftTab;
}
} // namespace rmb::input_hotkeys
