#pragma once

#include <cstddef>
#include <cstdint>

#include "editor_model.hpp"
#include "console_layout.hpp"
#include "psram_editor_history.hpp"
#include "program_store.hpp"
#include "kana_ime.hpp"
#include "popup_menu.hpp"
#include "dictionary_preferences.hpp"

namespace rmb {

class ProgramStoreEditorDocument final : public EditorDocument {
public:
    explicit ProgramStoreEditorDocument(ProgramStore& program)
        : program_(program) {}

    ProgramSourceMode source_mode() const override { return program_.source_mode(); }
    bool replace_source_rows(std::size_t first,std::size_t remove,const char* const* rows,std::size_t insert) override {
        return program_.replace_source_rows(first,remove,rows,insert);
    }
    std::size_t line_count() const override { return program_.size(); }
    std::size_t max_body_length() const override {
        return program_.line_length_capacity();
    }
    bool line_metadata(
        std::size_t index,
        std::int32_t& number,
        std::size_t& length
    ) const override {
        return program_.read_line_metadata(index, number, length);
    }
    bool read_line(
        std::size_t index,
        std::int32_t& number,
        const char*& body,
        std::size_t& length
    ) const override {
        return program_.read_line_text(index, number, body, length);
    }
    bool set_line(std::int32_t number, const char* body) override {
        return program_.set_line(number, body);
    }
    bool erase_line(std::int32_t number) override {
        return program_.erase_line(number);
    }
    const char* error() const override { return program_.error(); }
    bool replace_line_pair(std::int32_t a, const char* at,
                           std::int32_t b, const char* bt) override {
        return program_.replace_line_pair(a, at, b, bt);
    }

private:
    ProgramStore& program_;
};

enum class EditorExitAction { Error, Exit, Run };
struct EditorResult {
    EditorExitAction action = EditorExitAction::Error;
    explicit operator bool() const { return action != EditorExitAction::Error; }
};

class FullScreenEditor {
public:
    FullScreenEditor(
        ProgramStore& program,
        char* filename,
        std::size_t filename_capacity,
        bool& program_dirty
    );

    // Runs synchronously and returns when the user exits the editor.
    // initial_line is a Classic line number or Structured one-based source row.
    EditorResult run(std::int32_t initial_line = 0, const char* error_type = "COMPILE ERROR");

private:
    static constexpr int kColumns = 53;
    static constexpr int kBodyFirstRow = editor_layout::header_rows;
    static constexpr int kBodyLastRow = 35;
    static constexpr int kVisibleLines =
        kBodyLastRow - kBodyFirstRow + 1;
    // Signed 32-bit BASIC line numbers need 11 characters plus a separator.
    static constexpr int kPrefixColumns = 12;
    // Five display-only logical-row digits plus two source separators.
    static constexpr int kStructuredPrefixColumns = 7;

    int prefix_columns() const {
        return model_.structured() ? kStructuredPrefixColumns : kPrefixColumns;
    }
    int columns() const { return model_.screen_mode()==TextScreenMode::Text16 ? 40 : kColumns; }
    int body_columns() const { return columns() - prefix_columns(); }
    int body_first_row() const { return model_.screen_mode()==TextScreenMode::Text16 ? 0 : kBodyFirstRow; }
    int body_last_row() const { return model_.screen_mode()==TextScreenMode::Text16 ? editor_layout::text16_rows-1 : kBodyLastRow; }
    int visible_lines() const { return body_last_row()-body_first_row()+1; }
    int lower_row() const { return editor_layout::footer_first_row; }
    int message_row() const { return lower_row()+1; }
    int upper_commands_row() const { return lower_row()+2; }
    int lower_commands_row() const { return lower_row()+3; }

    ProgramStore& program_;
    char* filename_;
    std::size_t filename_capacity_;
    bool& program_dirty_;
    bool entry_dirty_ = false;
    ProgramStoreEditorDocument document_;
    PsramEditorHistory history_;
    EditorModel model_;
    char message_[80] = {};
    bool navigation_burst_active_ = false;
    bool navigation_viewport_changed_ = false;
    std::uint32_t navigation_last_paint_ms_ = 0;
    kana_input::Controller composition_;
    popup_menu::Menu popup_;
    input_hotkeys::EventOwner input_owner_;
    int last_editor_key_ = -1;
    enum class PopupPage { Main, Display, Input, Dictionary, Pending };
    enum class PendingAction { None, Save, SaveAs, Run, InputMode };
    kana_input::Mode pending_mode_=kana_input::Mode::English;
    PopupPage popup_page_ = PopupPage::Main;
    PendingAction pending_action_ = PendingAction::None;
    popup_menu::Item popup_items_[7]{};
    kana_dictionary::CatalogEntry dictionary_items_[2]{};
    char dictionary_status_[2][32]{};
    // One bounded working-line preview; ProgramStore/model remain untouched.
    char composition_preview_[EditorModel::kWorkingCapacity + kana_input::Composition::kDisplayBytes]{};
    std::size_t preview_length_ = 0;
    EditorVisualPosition preview_top_{};
    std::size_t preview_cursor_row_ = 0;
    std::size_t preview_cursor_column_ = 0;

    void render_full();
    void render_scrolled(EditorVisualPosition previous);
    void render_header();
    void render_location(bool lower_row = true);
    struct ViewportRenderContext {
        FullScreenEditor* editor = nullptr;
        EditorVisualPosition position{};
        int row = kBodyFirstRow;
        bool valid = false;
    };

    void render_navigation(EditorVisualPosition previous);
    void render_edge_line_number(bool downward);
    void navigation_burst_step(int key);
    static void navigation_burst_step_thunk(int key, void* context);
    void render_visual_row(EditorVisualPosition position, int row);
    void render_visual_row_text(
        EditorVisualPosition position,
        int row,
        std::int32_t number,
        const char* body,
        std::size_t length
    );
    static bool render_viewport_line(
        std::size_t index,
        std::int32_t number,
        const char* body,
        std::size_t length,
        void* context
    );
    void position_cursor();
    void set_message(const char* text);
    void set_model_error();
    bool effective_dirty() const;
    bool sync_committed_dirty();
    bool prompt(
        const char* title,
        const char* label,
        char* output,
        std::size_t capacity,
        const char* initial = nullptr
    );
    bool confirm_delete_line();
    int confirm_exit();
    bool confirm_overwrite(const char* filename);
    bool save(bool save_as);
    bool insert_line();
    bool split_line();
    bool find(bool next, bool previous = false);
    bool goto_line();
    bool exit_requested();
    void prepare_composition_preview();
    bool next_render_position(EditorVisualPosition& position) const;
    bool commit_composition();
    bool set_input_mode(kana_input::Mode mode);
    bool set_display_mode(TextScreenMode mode);
    void open_popup(PopupPage page);
    bool handle_popup_event(int key, bool shift, bool repeat, bool& run);
    void complete_pending_action(PendingAction action, bool& run);
    bool handle_composition_event(int key, int command_key, bool repeat);
};

} // namespace rmb
