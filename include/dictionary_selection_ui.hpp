#pragma once

#include "dictionary_preferences.hpp"
#include "popup_menu.hpp"
#include <cstdio>
#include <cstdint>

namespace rmb::kana_dictionary {

inline int choose_percent(const ChooseProgress& progress) {
    const auto total = progress.phase == ChoosePhase::Contents
        ? progress.records_total : progress.total;
    const auto completed = progress.phase == ChoosePhase::Contents
        ? progress.records_done : progress.completed;
    const auto percent = total ? (static_cast<std::uint64_t>(completed) * 100u) / total : 0;
    return static_cast<int>(percent > 100 ? 100 : percent);
}
inline void draw_choose_progress(popup_menu::Menu& menu, const ChooseProgress& progress,
                                int& last_phase, int& last_percent) {
    const int phase = static_cast<int>(progress.phase), percent = choose_percent(progress);
    if (phase == last_phase && percent == last_percent) return;
    char message[64]{};
    std::snprintf(message, sizeof(message), "%s %d%% - ESC CANCEL",
        choose_phase_text(progress.phase), percent);
    menu.set_message(message);menu.render();
    last_phase = phase;last_percent = percent;
}
inline bool poll_choose_cancel(input_hotkeys::EventOwner& owner, popup_menu::Menu& menu) {
    const int key = platform::poll_char();
    if (key < 0) return false;
    const bool repeat = platform::last_key_repeat();
    const bool consumed = owner.begin(key, repeat);
    owner.consume(key);menu.claim({key, platform::shift_held(), repeat});
    return !consumed && !repeat && (key == 0x1b || key == 0xb1);
}

// Automatic first conversion uses the same service job and progress renderer.
// A temporary raster capture protects graphics outside the text shadow. When
// capture is unavailable, the platform's clipped text restoration is retained.
class ValidationProgressUi {
public:
    explicit ValidationProgressUi(popup_menu::Rect rect = {32,56,256,176}) : rect_(rect) {}
    ~ValidationProgressUi() {
        if (shown_ && platform::text_overlay.restore)
            platform::text_overlay.restore(rect_.x,rect_.y,rect_.width,rect_.height);
        if (capture_owned_ && platform::text_overlay.release) platform::text_overlay.release();
    }
    ValidationProgressUi(const ValidationProgressUi&)=delete;
    ValidationProgressUi& operator=(const ValidationProgressUi&)=delete;
    bool shown() const { return shown_; }
    int consumed_key() const { return owner_.consumed_key(); }
    static bool wait(const ChooseProgress& progress, void* context) {
        return static_cast<ValidationProgressUi*>(context)->update(progress);
    }
private:
    popup_menu::Rect rect_;
    popup_menu::Menu menu_;
    popup_menu::Item item_{};
    input_hotkeys::EventOwner owner_;
    int last_phase_=-1,last_percent_=-1;
    bool shown_=false,capture_owned_=false;
    bool update(const ChooseProgress& progress) {
        if (!shown_ && platform::get_console_mode()!=platform::ConsoleMode::Serial) {
            if (platform::text_overlay.capture)
                capture_owned_=platform::text_overlay.capture(rect_.x,rect_.y,rect_.width,rect_.height);
            item_={0,"Dictionary",selected_filename(),false,true};
            shown_=menu_.open(rect_,"DICTIONARY CHECK",&item_,1);
        }
        if (shown_) draw_choose_progress(menu_,progress,last_phase_,last_percent_);
        return !poll_choose_cancel(owner_,menu_);
    }
};

// The validation service owns its replacement, file and SD lease. Both menu
// owners use this pump so cancellation and progress never escape the popup.
inline ChooseProgress choose_in_menu(popup_menu::Menu& menu, const char* leaf,bool full_check=false) {
    menu.set_message("VALIDATING DICTIONARY - ESC CANCEL");
    menu.render();
    auto progress = full_check ? start_choose(leaf) : start_select(leaf);
    struct CancelOnExit {
        bool owned;
        ~CancelOnExit() {
            if (owned && choose_progress().state == ChooseState::Running) cancel_choose();
        }
    } cancel_on_exit{progress.state == ChooseState::Running};
    input_hotkeys::EventOwner owner;
    int last_phase = -1, last_percent = -1;
    while (progress.state == ChooseState::Running) {
        draw_choose_progress(menu,progress,last_phase,last_percent);
        if (poll_choose_cancel(owner,menu)) {
            cancel_choose();progress=choose_progress();break;
        }
        progress = step_choose();
    }
    return progress;
}

} // namespace rmb::kana_dictionary
