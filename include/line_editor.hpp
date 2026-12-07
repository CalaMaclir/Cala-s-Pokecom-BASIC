#pragma once
#define RMB_LINE_EDITOR_WORKFLOW_API 1

#include <cstddef>
#include "input_hotkeys.hpp"
#include "input_presentation.hpp"

namespace rmb {

class CommandHistory;
namespace input_hotkeys { class EventOwner; }

class LineEditor {
public:
    // Reads one editable console line and always NUL-terminates the buffer.
    // Returns UTF-8 bytes stored, excluding the terminator.
    static std::size_t read(
        char* buffer,
        std::size_t capacity,
        CommandHistory* history = nullptr,
        const char* initial = nullptr
    );
    // Only the BASIC prompt opts in; dialogs keep the existing four-arg API.
    static std::size_t read(
        char* buffer,
        std::size_t capacity,
        CommandHistory* history,
        const char* initial,
        bool workflow_shortcuts
    );
    // Console string INPUT uses Program Input preferences; numeric INPUT is
    // explicitly English. File LINE INPUT does not use this console API.
    static std::size_t read_input(char* buffer, std::size_t capacity);
    static std::size_t read_input(char* buffer, std::size_t capacity, InputContext context);
    static std::size_t read(
        char* buffer, std::size_t capacity, CommandHistory* history,
        const char* initial, InputPolicy policy
    );
    // Modal callers keep ownership across opening and closing the dialog so
    // repeats from its activation/dismissal press cannot reach another layer.
    static std::size_t read_dialog(
        char* buffer, std::size_t capacity, const char* initial,
        input_hotkeys::EventOwner& owner
    );
    struct DialogPresentation {
        void* context=nullptr;
        void (*paint)(void*,const char*,std::size_t,std::size_t)=nullptr;
        int (*key)(void*)=nullptr;
    };
    static std::size_t read_dialog(
        char* buffer, std::size_t capacity, const char* initial,
        input_hotkeys::EventOwner& owner, const DialogPresentation& presentation
    );
    static std::size_t read(
        char* buffer, std::size_t capacity, CommandHistory* history,
        const char* initial, bool workflow_shortcuts, bool kana_enabled
    );
    static int last_special_key();
    // The prompt owner supplies its configured footer renderer. Temporary
    // IME labels remain visible through Shift/status refreshes and are reset
    // on every exit, including cancellation and workflow handoff.
    using PromptRefresh = void (*)(void*);
    static void set_prompt_refresh_callback(PromptRefresh callback, void* context) {
        prompt_refresh_ = callback; prompt_refresh_context_ = context;
    }
    static const char* prompt_function_labels() {
        return prompt_ime_ ? input_presentation::forms : nullptr;
    }
    static const char* program_function_labels() { return program_labels_; }
    static bool repaint_program_footer() {
        if(!program_labels_) return false;
        if(platform_footer_draw_) platform_footer_draw_(program_labels_);
        return true;
    }
    // VM reads cancellation before assigning an INPUT destination. Pending
    // composition Escape alone is not cancellation of the answering session.
    static bool last_cancelled() { return cancelled_; }
private:
    inline static bool cancelled_ = false;
    inline static bool prompt_ime_ = false;
    inline static const char* program_labels_ = nullptr;
    inline static void (*platform_footer_draw_)(const char*) = nullptr;
    inline static PromptRefresh prompt_refresh_ = nullptr;
    inline static void* prompt_refresh_context_ = nullptr;
    static std::size_t read_impl(
        char* buffer, std::size_t capacity, CommandHistory* history,
        const char* initial, InputPolicy policy,
        input_hotkeys::EventOwner* shared_owner,
        const DialogPresentation* dialog=nullptr
    );
};

} // namespace rmb
