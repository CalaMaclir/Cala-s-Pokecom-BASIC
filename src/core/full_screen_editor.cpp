#include "path_compaction.hpp"
#include "full_screen_editor.hpp"
#include "input_hotkeys.hpp"
#include "firmware_version.hpp"
#include "editor_preferences.hpp"
#include "dictionary_selection_ui.hpp"
#include "input_presentation.hpp"

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "editor_perf.hpp"
#include "line_editor.hpp"
#include "menu_scroll.hpp"
#include "platform.hpp"
#include "storage.hpp"

namespace rmb {
namespace {

constexpr int kEnter = 0x0a;
constexpr int kCarriageReturn = 0x0d;
constexpr int kBackspace = 0x08;
constexpr int kTab = 0x09;
constexpr int kEscape = 0xb1;
constexpr int kLeft = 0xb4;
constexpr int kUp = 0xb5;
constexpr int kDown = 0xb6;
constexpr int kRight = 0xb7;
constexpr int kHome = 0xd2;
constexpr int kDelete = 0xd4;
constexpr int kEnd = 0xd5;
constexpr int kF1 = 0x81;
constexpr int kF2 = 0x82;
constexpr int kF3 = 0x83;
constexpr int kF4 = 0x84;
constexpr int kF5 = 0x85;
constexpr int kF6 = 0x86;
constexpr int kF7 = 0x87;
constexpr int kF8 = 0x88;
constexpr int kF9 = 0x89;
constexpr int kF10 = 0x90;

bool enter_key(int key) {
    return key == kEnter || key == kCarriageReturn;
}

bool same_text(const char* a, const char* b) {
    return a && b && std::strcmp(a, b) == 0;
}

} // namespace

FullScreenEditor::FullScreenEditor(
    ProgramStore& program,
    char* filename,
    std::size_t filename_capacity,
    bool& program_dirty
) :
    program_(program),
    filename_(filename),
    filename_capacity_(filename_capacity),
    program_dirty_(program_dirty),
    entry_dirty_(program_dirty || program.is_dirty()),
    document_(program),
    model_(document_, &history_) {
    model_.configure_viewport(visible_lines(), body_columns());
}

void FullScreenEditor::set_message(const char* text) {
    std::snprintf(message_, sizeof(message_), "%s", text ? text : "");
    platform::draw_legacy_text_row(message_row(), message_, 0xffff80, 0x000000);
}

void FullScreenEditor::set_model_error() {
    set_message(model_.error());
}

bool FullScreenEditor::effective_dirty() const {
    return entry_dirty_ || model_.changed() || model_.line_dirty();
}

bool FullScreenEditor::sync_committed_dirty() {
    const bool dirty = entry_dirty_ || model_.changed();
    if (!program_.set_dirty(dirty)) {
        program_dirty_ = true;
        set_message(program_.error());
        return false;
    }
    program_dirty_ = dirty;
    return true;
}

void FullScreenEditor::render_header() {
    char row[128] = {};
    const bool dirty = effective_dirty() || program_.is_dirty();
    char label[80]={};
    const bool named=filename_&&*filename_&&!file_paths::same(filename_,"UNTITLED");
    if(named)file_paths::compact_root_path(filename_,dirty?27:29,
        file_paths::CompactPathPolicy::ProgramName,label,sizeof(label));
    else std::snprintf(label,sizeof(label),"UNTITLED");
    std::snprintf(
        row, sizeof(row), "CPB v%s [%s] %s%s", RMB_VERSION,
        model_.structured() ? "STRUCTURED" : "CLASSIC",
        label,
        dirty ? " *" : "");
    platform::draw_legacy_text_row(0, row, 0xffffff, 0x203060);

    render_location();
    platform::draw_legacy_text_row(
        2,
        model_.structured()
            ? "TAB INDENT ALT+U OUTDENT ALT+M MATCH ALT+R RUN ESC"
            : "HOME MENU CTRL+A START END SHIFT+UP/DN ALT+R RUN ESC",
        0xa0a0a0,
        0x000000);
}

void FullScreenEditor::render_location(bool lower_row) {
    char row[80] = {};

    if (model_.has_line()) {
        std::snprintf(
            row, sizeof(row), model_.structured() ? "ROW:%ld Col:%lu INS %s U:%lu R:%lu" : "Ln:%ld Col:%lu INS %s U:%lu R:%lu",
            static_cast<long>(model_.structured()?model_.current_index()+1:model_.line_number()),
            static_cast<unsigned long>(utf8::count(model_.body(),model_.cursor()) + 1),
            program_.backend_type() == ProgramBackend::Sd ? "SD" : "RAM",
            static_cast<unsigned long>(model_.undo_count()),
            static_cast<unsigned long>(model_.redo_count()));
    } else {
        std::snprintf(
            row, sizeof(row), "(EMPTY PROGRAM)  INS  %s",
            program_.backend_type() == ProgramBackend::Sd ? "SD" : "RAM");
    }
    platform::draw_legacy_text_row(1, row, 0x00ff80, 0x000000);

    if (!lower_row) return;
    std::snprintf(
        row, sizeof(row), "Line %lu/%lu Wrap row %lu Input:%s%s",
        static_cast<unsigned long>(
            model_.has_line() ? model_.current_index() + 1 : 0),
        static_cast<unsigned long>(model_.line_count()),
        static_cast<unsigned long>(
            model_.has_line()
                ? model_.current_visual_position().subrow + 1 : 0),
        kana_input::mode_name(composition_.mode()),
        composition_.pending() ? " PENDING" : "");
    platform::draw_legacy_text_row(this->lower_row(), row, 0xa0a0a0, 0x000000);
}

void FullScreenEditor::render_visual_row(
    EditorVisualPosition position,
    int row_number
) {
    if (position.line >= model_.line_count()) {
        platform::draw_text_row(row_number, "", 0x00ff80, 0x000000);
        return;
    }

    std::int32_t number = 0;
    const char* body = nullptr;
    std::size_t length = 0;
    if (composition_.pending() && model_.has_line() &&
        position.line == model_.current_index()) {
        number = model_.line_number();
        body = composition_preview_;
        length = preview_length_;
    } else if (!model_.line_view(position.line, number, body, length)) {
        platform::draw_text_row(row_number, "?READ ERROR", 0xff8080, 0x000000);
        return;
    }

    render_visual_row_text(
        position, row_number, number, body, length);
}

void FullScreenEditor::render_visual_row_text(
    EditorVisualPosition position,
    int row_number,
    std::int32_t number,
    const char* body,
    std::size_t length
) {
    editor_perf::text_row_render();
    char row[224] = {};
    const auto slice=model_.visual_slice(body,length,position.subrow);
    const auto offset=slice.begin,shown=slice.end-slice.begin;
    int prefix = 0;
    if (model_.structured()) {
        // Display source ordinals only on the first visual row of each line.
        prefix = position.subrow == 0
            ? std::snprintf(row, sizeof(row), "%05lu  ",
                static_cast<unsigned long>(position.line + 1))
            : std::snprintf(row, sizeof(row), "%7s", "");
    } else {
        prefix = position.subrow == 0
            ? std::snprintf(row, sizeof(row), "%11ld ", static_cast<long>(number))
            : std::snprintf(row, sizeof(row), "%12s", "");
    }
    if (prefix > 0 && shown != 0) {
        std::memcpy(row + prefix, body + offset, shown);
        row[prefix + shown] = '\0';
    }
    platform::draw_text_row(
        row_number,
        row,
        0x00ff80,
        0x000000);
}

bool FullScreenEditor::render_viewport_line(
    std::size_t index,
    std::int32_t number,
    const char* body,
    std::size_t length,
    void* context
) {
    auto* state = static_cast<ViewportRenderContext*>(context);
    if (!state || !state->editor || !state->valid) return true;
    FullScreenEditor& editor = *state->editor;

    if (index == editor.model_.current_index() &&
        editor.model_.has_line()) {
        number = editor.model_.line_number();
        body = editor.model_.body();
        length = editor.model_.length();
    }

    while (state->valid &&
           state->row <= editor.body_last_row() &&
           state->position.line == index) {
        editor.render_visual_row_text(
            state->position, state->row, number, body, length);
        ++state->row;
        if (!editor.model_.next_visual_position(state->position)) {
            state->valid = false;
        }
    }
    return true;
}

void FullScreenEditor::position_cursor() {
    if (!model_.has_line()) {
        platform::set_cursor_position(0, body_first_row());
        return;
    }
    if (composition_.pending()) {
        platform::set_cursor_position(
            prefix_columns() + static_cast<int>(preview_cursor_column_),
            body_first_row() + static_cast<int>(preview_cursor_row_));
        return;
    }
    if (!model_.cursor_screen_row_valid()) {
        platform::set_cursor_position(0, body_first_row());
        return;
    }
    const std::size_t column = model_.cursor_visual_column();
    platform::set_cursor_position(
        prefix_columns() + static_cast<int>(column),
        body_first_row() + static_cast<int>(model_.cursor_screen_row()));
}

void FullScreenEditor::render_full() {
    editor_perf::full_render();
    render_header();

    ViewportRenderContext context;
    context.editor = this;
    context.position = model_.visual_top();
    context.row = body_first_row();
    context.valid = model_.line_count() != 0;

    if (composition_.pending() && model_.has_line()) {
        prepare_composition_preview();
        context.position = preview_top_;
        while (context.valid && context.row <= body_last_row()) {
            render_visual_row(context.position, context.row++);
            context.valid = next_render_position(context.position);
        }
    } else if (context.valid) {
        EditorVisualPosition last = context.position;
        for (int row = 1; row < visible_lines(); ++row) {
            if (!model_.next_visual_position(last)) break;
        }
        const std::size_t line_count =
            last.line - context.position.line + 1;
        if (!program_.visit_line_range(
                context.position.line,
                line_count,
                render_viewport_line,
                &context)) {
            platform::draw_text_row(
                context.row++, "?READ ERROR", 0xff8080, 0x000000);
            context.valid = false;
        }
    }
    while (context.row <= body_last_row()) {
        platform::draw_text_row(
            context.row++, "", 0x00ff80, 0x000000);
    }

    platform::draw_legacy_text_row(message_row(), message_, 0xffff80, 0x000000);
    platform::draw_legacy_text_row(
        upper_commands_row(), composition_.pending() ? "" : "F6 HIRA/KATA  F7 GOTO  F8 PREV  F9 REDO  F10 DELETE",
        0xffffff, 0x203060);
    platform::draw_legacy_text_row(
        lower_commands_row(), composition_.pending() ? input_presentation::forms : "F1 SAVE  F2 FIND  F3 NEXT  F4 UNDO  F5 INSERT LINE",
        0xffffff, 0x203060);
    position_cursor();
    if (popup_.is_open()) {
        platform::set_cursor_visible(false);
        popup_.invalidate();
        popup_.render();
    } else if(composition_.selecting()) {
        platform::set_cursor_visible(false);
        composition_.invalidate_candidates();
        composition_.render_candidates({32,56,256,176});
        if(platform::terminal_console_enabled()) {
            platform::serial_put_string_raw("\x1b[s");composition_.render_serial();platform::serial_put_string_raw("\x1b[u");
        }
    }
}

void FullScreenEditor::render_scrolled(EditorVisualPosition previous) {
    if(model_.screen_mode()!=TextScreenMode::Text16 || composition_.pending() || popup_.is_open() ||
       !platform::shift_text16_rows) {render_full();return;}
    const auto current=model_.visual_top();
    const bool forward=current.line>previous.line || (current.line==previous.line && current.subrow>previous.subrow);
    auto at=forward?previous:current;const auto end=forward?current:previous;
    int distance=0;
    while((at.line!=end.line || at.subrow!=end.subrow) && distance<visible_lines()) {
        if(!model_.next_visual_position(at)) {render_full();return;}++distance;
    }
    if(!distance || distance>=visible_lines() || !platform::shift_text16_rows(forward?distance:-distance)) {render_full();return;}
    render_header();
    at=current;
    for(int row=0;row<visible_lines();++row) {
        if((forward && row>=visible_lines()-distance) || (!forward && row<distance)) {
            if(at.line<model_.line_count()) render_visual_row(at,body_first_row()+row);
            else platform::draw_text_row(body_first_row()+row,"",0x00ff80,0);
        }
        if(at.line<model_.line_count() && !model_.next_visual_position(at)) at.line=model_.line_count();
    }
    position_cursor();
}

void FullScreenEditor::prepare_composition_preview() {
    const auto insertion = model_.cursor();
    const char* pending = composition_.preview();
    const auto pending_size = composition_.size();
    std::memcpy(composition_preview_, model_.body(), insertion);
    std::memcpy(composition_preview_ + insertion, pending, pending_size);
    std::memcpy(composition_preview_ + insertion + pending_size,
        model_.body() + insertion, model_.length() - insertion + 1);
    preview_length_ = model_.length() + pending_size;
    const auto caret = utf8::visual_cursor(composition_preview_, preview_length_,
        insertion + pending_size, body_columns(), model_.screen_mode());
    preview_top_ = model_.visual_top();
    const EditorVisualPosition cursor{model_.current_index(), caret.row};
    const auto before = [](EditorVisualPosition a, EditorVisualPosition b) {
        return a.line < b.line || (a.line == b.line && a.subrow < b.subrow);
    };
    if (before(cursor, preview_top_)) preview_top_ = cursor;
    // A temporary top follows the preedit caret without changing the model's
    // cursor, viewport, working source, history or source revision.
    while (true) {
        auto position = preview_top_;
        std::size_t screen_row = 0;
        while (screen_row < static_cast<std::size_t>(visible_lines()) &&
               before(position, cursor) && next_render_position(position)) ++screen_row;
        if (screen_row < static_cast<std::size_t>(visible_lines())) {
            preview_cursor_row_ = screen_row;
            preview_cursor_column_ = caret.column;
            break;
        }
        if (!next_render_position(preview_top_)) {
            preview_cursor_row_ = 0;
            preview_cursor_column_ = caret.column;
            break;
        }
    }
}

bool FullScreenEditor::next_render_position(EditorVisualPosition& position) const {
    if (composition_.pending() && position.line == model_.current_index()) {
        const auto end = utf8::visual_cursor(composition_preview_, preview_length_,
            preview_length_, body_columns(), model_.screen_mode());
        if (position.subrow < end.row) { ++position.subrow; return true; }
        if (position.line + 1 >= model_.line_count()) return false;
        ++position.line;
        position.subrow = 0;
        return true;
    }
    return model_.next_visual_position(position);
}

bool FullScreenEditor::commit_composition() {
    if (!composition_.pending()) return true;
    const char* text = composition_.finalized();
    const auto size = composition_.finalized_size();
    if (!model_.insert_text_atomic(text, size)) {
        set_model_error();
        return false;
    }
    composition_.clear();
    return true;
}

bool FullScreenEditor::set_input_mode(kana_input::Mode mode) {
    if (composition_.pending() && !commit_composition()) return false;
    composition_.set_mode(mode);
    auto last_kana = editor_preferences::last_kana_mode;
    if (mode != kana_input::Mode::English) last_kana = mode;
    const bool persisted = editor_preferences::persist(model_.screen_mode(), mode, last_kana);
    set_message(persisted ? "INPUT MODE SET" : "INPUT MODE APPLIED - CFG SAVE FAILED");
    return true;
}

bool FullScreenEditor::set_display_mode(TextScreenMode mode) {
    if (!runtime_screen::set(mode)) {
        set_message("DISPLAY SWITCH FAILED - SOURCE PRESERVED");
        return false;
    }
    model_.set_screen_mode(mode);
    model_.configure_viewport(visible_lines(), body_columns());
    const bool persisted = editor_preferences::persist(mode, composition_.mode(),
        editor_preferences::last_kana_mode);
    platform::clear_lcd_color(0x000000);
    set_message(persisted ? "EDITOR DISPLAY SET" : "DISPLAY APPLIED - CFG SAVE FAILED");
    return true;
}

void FullScreenEditor::open_popup(PopupPage page) {
    popup_page_ = page;
    const char* title = "EDITOR MENU";
    std::size_t count = 0;
    int initial = -1;
    if (page == PopupPage::Main) {
        popup_items_[count++] = {1, "Display", model_.screen_mode() == TextScreenMode::Text16 ? "TEXT16" : "LEGACY"};
        popup_items_[count++] = {2, "Input Mode", kana_input::mode_name(composition_.mode())};
        popup_items_[count++] = {7, "Dictionary",kana_dictionary::selected_filename()};
        popup_items_[count++] = {3, "Save"};
        popup_items_[count++] = {4, "Save As"};
        popup_items_[count++] = {5, model_.structured() ? "Goto Row" : "Goto Line"};
        popup_items_[count++] = {6, "Return to Editor"};
    } else if (page == PopupPage::Display) {
        title = "EDITOR DISPLAY";
        popup_items_[count++] = {10, "LEGACY", model_.screen_mode() == TextScreenMode::Legacy ? "Current" : nullptr};
        popup_items_[count++] = {11, "TEXT16", model_.screen_mode() == TextScreenMode::Text16 ? "Current" : nullptr};
        popup_items_[count++] = {12, "Back"};
        initial = model_.screen_mode() == TextScreenMode::Text16 ? 11 : 10;
    } else if (page == PopupPage::Input) {
        title = "INPUT MODE";
        popup_items_[count++] = {20, "English", composition_.mode() == kana_input::Mode::English ? "Current" : nullptr};
        popup_items_[count++] = {21, "Hiragana", composition_.mode() == kana_input::Mode::Hiragana ? "Current" : nullptr};
        popup_items_[count++] = {22, "Katakana", composition_.mode() == kana_input::Mode::Katakana ? "Current" : nullptr};
        popup_items_[count++] = {23, "Kana Kanji", composition_.mode() == kana_input::Mode::KanaKanji ? "Current" : nullptr};
        popup_items_[count++] = {24, "Back"};
        initial = 20 + static_cast<int>(composition_.mode());
    } else if(page==PopupPage::Dictionary) {
        title="DICTIONARY";
        count=kana_dictionary::catalog(dictionary_items_,2);
        for(std::size_t i=0;i<count;++i) {
            std::snprintf(dictionary_status_[i],sizeof(dictionary_status_[i]),"%s%s %s",dictionary_items_[i].selected?"* ":"",dictionary_items_[i].filename,
                kana_dictionary::availability_text(dictionary_items_[i].availability));
            popup_items_[i]={static_cast<int>(40+i),dictionary_items_[i].name,dictionary_status_[i]};
            if(dictionary_items_[i].selected) initial=static_cast<int>(40+i);
        }
        popup_items_[count++]={42,"Back"};
    } else {
        title = "PENDING INPUT";
        popup_items_[count++] = {30, "Commit Input"};
        popup_items_[count++] = {31, "Cancel Input"};
        popup_items_[count++] = {32, "Return to Editor"};
        initial = 32;
    }
    (void)popup_.open({32, 56, 256, 176}, title, popup_items_, count,
        page != PopupPage::Main, initial);
    render_full();
}

void FullScreenEditor::complete_pending_action(PendingAction action, bool& run) {
    popup_.close();
    pending_action_ = PendingAction::None;
    if (action == PendingAction::Save || action == PendingAction::SaveAs) {
        (void)save(action == PendingAction::SaveAs);
    } else if (action == PendingAction::InputMode) {
        (void)set_input_mode(pending_mode_);
    } else if (action == PendingAction::Run) {
        if (!model_.commit()) set_model_error();
        else run = sync_committed_dirty();
    }
    platform::set_cursor_visible(true);
    if (!run) render_full();
}

bool FullScreenEditor::handle_popup_event(int key, bool shift, bool repeat, bool& run) {
    const auto result = popup_.process({key, shift, repeat});
    if (!result.consumed) return false;
    if (result.kind == popup_menu::ResultKind::Back) {
        const bool return_to_editor = popup_page_ == PopupPage::Pending &&
                                      pending_action_ == PendingAction::Run;
        pending_action_ = PendingAction::None;
        if (return_to_editor) {
            popup_.close();
            render_full();
            platform::set_cursor_visible(true);
        } else {
            open_popup(PopupPage::Main);
        }
    } else if (result.kind == popup_menu::ResultKind::Close) {
        pending_action_ = PendingAction::None;
        render_full();
        platform::set_cursor_visible(true);
    } else if (result.kind == popup_menu::ResultKind::Action) {
        switch (result.id) {
        case 1: open_popup(PopupPage::Display); break;
        case 2: open_popup(PopupPage::Input); break;
        case 7: open_popup(PopupPage::Dictionary); break;
        case 3: case 4:
            pending_action_ = result.id == 3 ? PendingAction::Save : PendingAction::SaveAs;
            if (composition_.pending()) open_popup(PopupPage::Pending);
            else complete_pending_action(pending_action_, run);
            break;
        case 5:
            if (commit_composition()) {
                popup_.close();
                (void)goto_line();
                platform::set_cursor_visible(true);
            }
            render_full();
            break;
        case 6: case 32:
            popup_.close();
            pending_action_ = PendingAction::None;
            render_full();
            platform::set_cursor_visible(true);
            break;
        case 10: case 11:
            if (set_display_mode(result.id == 10 ? TextScreenMode::Legacy : TextScreenMode::Text16))
                open_popup(PopupPage::Main);
            else render_full();
            break;
        case 12: case 24: case 42: open_popup(PopupPage::Main); break;
        case 40: case 41: {
            const auto* leaf=dictionary_items_[result.id-40].filename;
            const auto progress=kana_dictionary::choose_in_menu(popup_,leaf);
            if(progress.state==kana_dictionary::ChooseState::Ready) {
                composition_.return_to_reading();
                const bool saved=kana_dictionary::preferences::persist(leaf);
                popup_.set_message(saved?"DICTIONARY SELECTED":"DICTIONARY APPLIED - CFG SAVE FAILED");
                open_popup(PopupPage::Main);
            } else {
                popup_.set_message(progress.state==kana_dictionary::ChooseState::Cancelled
                    ? "DICTIONARY CHECK CANCELLED" : kana_dictionary::status_text(progress.status));
                popup_.render();
            }
            break;
        }
        case 20: case 21: case 22: case 23:
            pending_mode_=static_cast<kana_input::Mode>(result.id-20);
            if(composition_.pending() && pending_mode_!=composition_.mode()) {
                pending_action_=PendingAction::InputMode;open_popup(PopupPage::Pending);
            } else if(!composition_.pending() && set_input_mode(pending_mode_)) open_popup(PopupPage::Main);
            else open_popup(PopupPage::Main);
            break;
        case 30:
            if (commit_composition()) complete_pending_action(pending_action_, run);
            else render_full();
            break;
        case 31:
            composition_.clear();
            complete_pending_action(pending_action_, run);
            break;
        default: break;
        }
    } else if (result.changed) {
        popup_.render();
    }
    return true;
}

bool FullScreenEditor::handle_composition_event(int key, int command_key, bool repeat) {
    if (input_owner_.begin(key, repeat)) return true;
    if(command_key==input_hotkeys::ToggleKana) {
        input_owner_.consume(key);
        if(repeat) return true;
        const auto mode=kana_input::toggle_kana_mode(composition_.mode());
        auto last=editor_preferences::checked_last_mode(editor_preferences::last_kana_mode);
        if(kana_input::is_kana(mode)) last=mode;
        composition_.switch_mode(mode);
        const bool persisted=editor_preferences::persist(model_.screen_mode(),mode,last);
        set_message(persisted ? kana_input::mode_name(mode) : "INPUT MODE APPLIED - CFG SAVE FAILED");
        render_full();return true;
    }
    const bool was_selecting=composition_.selecting();
    kana_input::EventResult ime;
    int validation_key=-1;
    {
        kana_dictionary::ValidationProgressUi validation_ui;
        kana_dictionary::ValidationWaitScope wait_scope(&kana_dictionary::ValidationProgressUi::wait,&validation_ui);
        ime=composition_.process(command_key,repeat,platform::last_key_shift());
        validation_key=validation_ui.consumed_key();
        if(validation_ui.shown()) composition_.invalidate_candidates();
    }
    if(ime.consumed) {
        if(ime.commit) (void)commit_composition();
        if(ime.notice) set_message(ime.notice);
        if(ime.own) input_owner_.consume(validation_key>=0?validation_key:key);
        if(was_selecting && composition_.selecting() && !ime.commit && !ime.notice) {
            composition_.render_candidates({32,56,256,176});
            if(platform::terminal_console_enabled()) {
                platform::serial_put_string_raw("\x1b[s");composition_.render_serial();platform::serial_put_string_raw("\x1b[u");
            }
        } else render_full();
        return true;
    }
    if (command_key == kF6) {
        // Switching and committing are commands, never repeatable typing.
        input_owner_.consume(key);
        if (repeat) return true;
        const auto last = composition_.mode() == kana_input::Mode::English
            ? editor_preferences::last_kana_mode : composition_.mode();
        const auto mode = last == kana_input::Mode::Katakana
            ? kana_input::Mode::Hiragana : kana_input::Mode::Katakana;
        if (composition_.mode() == kana_input::Mode::English) {
            const bool persisted = editor_preferences::persist(model_.screen_mode(),
                kana_input::Mode::English, mode);
            set_message(persisted ? "KANA SCRIPT SET" : "KANA SCRIPT APPLIED - CFG SAVE FAILED");
            render_full();
            return true;
        }
        (void)set_input_mode(mode);
        render_full();
        return true;
    }
    if (composition_.pending()) {
        if (key == kEscape || key == 0x1b) {
            composition_.clear();
            input_owner_.consume(key);
            render_full();
            return true;
        }
        if (enter_key(key) || key == ' ') {
            (void)commit_composition();
            input_owner_.consume(key);
            render_full();
            return true;
        }
        if (key == kBackspace) {
            (void)composition_.backspace();
            render_full();
            return true;
        }
        if (!(key >= 0x20 && key <= 0x7e) && !utf8::text_byte_event(key)) {
            // Navigation and ordinary editing commit first. Failure consumes
            // the entire command, preserving the composition and source.
            if (!commit_composition()) {
                input_owner_.consume(key);
                render_full();
                return true;
            }
            render_full();
        }
    }
    if (composition_.mode() != kana_input::Mode::English && key >= 0x21 && key <= 0x7e) {
        if (!model_.has_line()) set_message("PROGRAM EMPTY - INSERT LINE FIRST");
        else if (!composition_.append_ascii(static_cast<char>(key))) set_message("PENDING INPUT FULL - COMMIT OR CANCEL");
        render_full();
        return true;
    }
    return false;
}

void FullScreenEditor::render_edge_line_number(bool downward) {
    EditorVisualPosition position = model_.visual_top();
    const int row_number = downward ? body_last_row() : body_first_row();
    if (downward) {
        for (int i = 1; i < visible_lines(); ++i) {
            if (!model_.next_visual_position(position)) break;
        }
    }

    char prefix[kPrefixColumns + 1] = {};
    const int columns = prefix_columns();
    std::memset(prefix, ' ', columns);
    prefix[columns] = '\0';
    if (model_.structured() && position.line < model_.line_count()) {
        if (position.subrow == 0) {
            std::snprintf(prefix, static_cast<std::size_t>(columns + 1), "%05lu  ",
                static_cast<unsigned long>(position.line + 1));
        }
    } else if (!model_.structured() && position.line < model_.line_count() && position.subrow == 0) {
        std::int32_t number = 0;
        std::size_t length = 0;
        if (document_.line_metadata(position.line, number, length)) {
            std::snprintf(
                prefix, sizeof(prefix), "%11ld ",
                static_cast<long>(number));
        }
    }
    platform::draw_text_span(
        row_number, 0, prefix, columns, 0x00ff80, 0x000000);
}

void FullScreenEditor::navigation_burst_step(int key) {
    const EditorVisualPosition previous_top = model_.visual_top();
    const std::uint64_t model_started = platform::monotonic_micros();

    bool moved = false;
    switch (key) {
    case kLeft: moved = model_.move_left(); break;
    case kRight: moved = model_.move_right(); break;
    case kUp: moved = model_.move_up(); break;
    case kDown: moved = model_.move_down(); break;
    default: return;
    }
    if (!moved) return;
    editor_perf::navigation_step();
    editor_perf::model_time(
        platform::monotonic_micros() - model_started);
    if (navigation_burst_active_) editor_perf::repeat_event();

    const EditorVisualPosition current_top = model_.visual_top();
    const bool viewport_changed =
        current_top.line != previous_top.line ||
        current_top.subrow != previous_top.subrow;
    if (viewport_changed) {
        navigation_viewport_changed_ = true;
        if (key == kUp || key == kDown) {
            if(model_.screen_mode()!=TextScreenMode::Text16) render_edge_line_number(key == kDown);
        }
    }

    const std::uint32_t now = platform::monotonic_millis();
    if (!navigation_burst_active_ ||
        static_cast<std::uint32_t>(
            now - navigation_last_paint_ms_) >= 25u) {
        const std::uint64_t cursor_started = platform::monotonic_micros();
        platform::set_cursor_visible(false);
        position_cursor();
        platform::set_cursor_visible(true);
        editor_perf::cursor_time(
            platform::monotonic_micros() - cursor_started);
        navigation_last_paint_ms_ = now;
    }
}

void FullScreenEditor::navigation_burst_step_thunk(
    int key,
    void* context
) {
    if (!context) return;
    static_cast<FullScreenEditor*>(context)->navigation_burst_step(key);
}

void FullScreenEditor::render_navigation(
    EditorVisualPosition previous
) {
    const EditorVisualPosition current = model_.current_visual_position();
    // Cursor-only movement must stay ahead of the keyboard MCU repeat FIFO.
    // Left/right and movement between wrapped rows perform no text-row writes.
    // When the logical source line changes, refresh only the primary location
    // row; the lower Line/Wrap row is refreshed by the next full redraw.
    if (current.line != previous.line) render_location(false);
    position_cursor();
}

bool FullScreenEditor::prompt(
    const char* title,
    const char* label,
    char* output,
    std::size_t capacity,
    const char* initial
) {
    platform::clear_lcd_color(0x000000);
    platform::set_status_area_enabled(false);
    platform::set_function_key_bar_enabled(false);
    platform::draw_legacy_text_row(0, title ? title : "EDITOR", 0xffffff, 0x203060);
    platform::set_cursor_position(0, 3);
    platform::put_string(label ? label : "");
    // A popup's activation is still the same physical press when its modal
    // filename/Find/Goto prompt starts. Keep event ownership through the
    // dialog, and keep its terminating Enter/Esc owned on return.
    input_owner_.consume(last_editor_key_);
    const std::size_t length = LineEditor::read_dialog(
        output, capacity, initial, input_owner_);
    last_editor_key_ = input_owner_.consumed_key();
    platform::set_function_key_bar_enabled(false);
    platform::clear_lcd_color(0x000000);
    render_full();
    return length != 0;
}

bool FullScreenEditor::confirm_overwrite(const char* name) {
    input_owner_.consume(last_editor_key_);
    int selected = 0;
    while (true) {
        platform::clear_lcd_color(0x000000);
        platform::draw_legacy_text_row(0, "PROGRAM FILE EXISTS", 0xffffff, 0x203060);
        char path[file_paths::display_capacity]={},row[file_paths::display_capacity]={};
        file_paths::format_root_path(name,path,sizeof(path));
        for(std::size_t i=0;i<2;++i) {
            const auto slice=utf8::visual_slice(path,std::strlen(path),i,columns(),model_.screen_mode());
            std::memcpy(row,path+slice.begin,slice.end-slice.begin);
            row[slice.end-slice.begin]=0;
            platform::draw_text_row(3+static_cast<int>(i),row,0xffff80,0x000000);
        }
        platform::draw_text_row(
            6, selected == 0 ? "> Cancel" : "  Cancel",
            0xffffff, selected == 0 ? 0x204080 : 0x000000);
        platform::draw_text_row(
            7, selected == 1 ? "> Overwrite" : "  Overwrite",
            0xffffff, selected == 1 ? 0x204080 : 0x000000);
        const int key = platform::get_char();
        last_editor_key_ = key;
        if (input_owner_.begin(key, platform::last_key_repeat())) continue;
        if (key == kUp || key == kDown) selected = 1 - selected;
        else if (enter_key(key)) { input_owner_.consume(key); return selected == 1; }
        else if (key == kEscape || key == 0x1b) { input_owner_.consume(key); return false; }
    }
}

bool FullScreenEditor::save(bool save_as) {
    if (!commit_composition()) return false;
    if (!model_.commit()) {
        set_model_error();
        return false;
    }
    program_dirty_ = entry_dirty_ || model_.changed();

    char name[80] = {};
    const bool has_name = filename_ && *filename_ &&
        std::strcmp(filename_, "UNTITLED") != 0;
    if (!save_as && has_name) {
        std::snprintf(name, sizeof(name), "%s", filename_);
    } else {
        if (!prompt(
                "SAVE PROGRAM AS",
                "Filename: ",
                name,
                sizeof(name),
                has_name ? filename_ : nullptr)) {
            return false;
        }
        if (storage::program_exists(name) && !confirm_overwrite(name)) {
            platform::clear_lcd_color(0x000000);
            render_full();
            return false;
        }
    }

    if (!storage::save_program(name, program_)) {
        set_message(storage::last_error());
        return false;
    }
    std::snprintf(
        filename_, filename_capacity_, "%s", program_.filename());
    program_dirty_ = false;
    entry_dirty_ = false;
    model_.mark_saved();
    char saved[80] = {};
    char label[48]={};file_paths::compact_root_path(filename_,47,
        file_paths::CompactPathPolicy::FullName,label,sizeof(label));
    std::snprintf(saved,sizeof(saved),"SAVED %s",label);
    set_message(saved);
    return true;
}

bool FullScreenEditor::insert_line() {
    if(model_.structured()) { if(!model_.insert_line(0)){set_model_error();return false;}return true; }
    char text[16] = {};
    if (!prompt("INSERT LINE", "Line number: ", text, sizeof(text))) {
        return false;
    }
    char* end = nullptr;
    const long value = std::strtol(text, &end, 10);
    if (!end || *end != '\0' || value < 0 || value > INT32_MAX) {
        set_message("BAD LINE NUMBER");
        return false;
    }
    if (!model_.insert_line(static_cast<std::int32_t>(value))) {
        set_model_error();
        return false;
    }
    set_message("LINE INSERTED - TYPE SOURCE TEXT");
    return true;
}


bool FullScreenEditor::split_line() {
    if(model_.structured()) { if(!model_.split_line(0)){set_model_error();return false;}return true; }
    if (!model_.has_line()) return insert_line();

    // Enter at logical column zero inserts a blank numbered line before the
    // current line. This is the only editor gesture needed to create a new
    // first line (for example line 5 before an existing line 10). At every
    // other column Enter retains the normal split-after-current semantics.
    const bool insert_before = model_.cursor() == 0;
    std::int32_t boundary = 0;
    std::size_t ignored = 0;
    bool has_boundary = false;

    if (insert_before) {
        has_boundary = model_.current_index() != 0;
        if (has_boundary && !program_.read_line_metadata(
                model_.current_index() - 1u, boundary, ignored)) {
            set_message(program_.error());
            return false;
        }
        if (model_.line_number() == 0 ||
            (has_boundary && static_cast<std::int64_t>(model_.line_number()) -
                                 boundary <= 1)) {
            set_message("NO LINE NUMBER SPACE BEFORE - SOURCE UNCHANGED");
            return false;
        }
    } else {
        has_boundary = model_.current_index() + 1u < program_.size();
        if (has_boundary && !program_.read_line_metadata(
                model_.current_index() + 1u, boundary, ignored)) {
            set_message(program_.error());
            return false;
        }
        if (model_.line_number() == INT32_MAX ||
            (has_boundary && static_cast<std::int64_t>(boundary) -
                                 model_.line_number() <= 1)) {
            set_message("NO LINE NUMBER SPACE - SOURCE UNCHANGED");
            return false;
        }
    }

    if (program_.size() >= program_.line_capacity()) {
        set_message("PROGRAM FULL - SOURCE UNCHANGED");
        return false;
    }

    char label[80] = {};
    if (insert_before) {
        if (has_boundary) {
            std::snprintf(
                label, sizeof(label), "New number (> %ld, < %ld): ",
                static_cast<long>(boundary),
                static_cast<long>(model_.line_number()));
        } else {
            std::snprintf(
                label, sizeof(label), "New number (< %ld): ",
                static_cast<long>(model_.line_number()));
        }
    } else if (has_boundary) {
        std::snprintf(
            label, sizeof(label), "New number (> %ld, < %ld): ",
            static_cast<long>(model_.line_number()),
            static_cast<long>(boundary));
    } else {
        std::snprintf(
            label, sizeof(label), "New number (> %ld): ",
            static_cast<long>(model_.line_number()));
    }

    char text[16] = {};
    if (!prompt(
            insert_before ? "INSERT LINE BEFORE - MANUAL NUMBER"
                          : "SPLIT LINE - MANUAL NUMBER",
            label, text, sizeof(text))) {
        return false;
    }

    std::uint64_t number = 0;
    for (const char* p = text; *p; ++p) {
        if (*p < '0' || *p > '9' ||
            (number = number * 10u + (*p - '0')) > INT32_MAX) {
            set_message("BAD LINE NUMBER");
            return false;
        }
    }
    if (!model_.split_line(static_cast<std::int32_t>(number))) {
        set_model_error();
        return false;
    }
    set_message(insert_before
        ? "LINE INSERTED BEFORE CURRENT LINE"
        : "LINE SPLIT - SOURCE TEXT UNCHANGED");
    return true;
}

bool FullScreenEditor::confirm_delete_line() {
    if (!model_.has_line()) return false;
    input_owner_.consume(last_editor_key_);
    int selected = 0;
    while (true) {
        platform::clear_lcd_color(0x000000);
        char title[80] = {};
        std::snprintf(
            title, sizeof(title), model_.structured() ? "DELETE ROW %ld?" : "DELETE LINE %ld?",
            static_cast<long>(model_.structured()?model_.current_index()+1:model_.line_number()));
        platform::draw_legacy_text_row(0, title, 0xffffff, 0x203060);
        platform::draw_text_row(
            5, selected == 0 ? "> Cancel" : "  Cancel",
            0xffffff, selected == 0 ? 0x204080 : 0x000000);
        platform::draw_text_row(
            6, selected == 1 ? "> Delete" : "  Delete",
            0xffffff, selected == 1 ? 0x204080 : 0x000000);
        const int key = platform::get_char();
        last_editor_key_ = key;
        if (input_owner_.begin(key, platform::last_key_repeat())) continue;
        if (key == kUp || key == kDown) selected = 1 - selected;
        else if (enter_key(key)) {
            input_owner_.consume(key);
            platform::clear_lcd_color(0x000000);
            return selected == 1;
        } else if (key == kEscape || key == 0x1b) {
            input_owner_.consume(key);
            platform::clear_lcd_color(0x000000);
            return false;
        }
    }
}

bool FullScreenEditor::find(bool next, bool previous) {
    char term[EditorModel::kFindCapacity] = {};
    if (!next && !previous) {
        if (!prompt(
                "FIND", "Find: ", term, sizeof(term),
                *model_.find_term() ? model_.find_term() : nullptr)) {
            return false;
        }
    }
    const bool found = previous
        ? model_.find_previous()
        : model_.find(next ? nullptr : term, next);
    if (!found) {
        set_model_error();
        return false;
    }
    set_message(previous ? "PREVIOUS MATCH" :
        next ? "NEXT MATCH" : "MATCH FOUND");
    return true;
}

bool FullScreenEditor::goto_line() {
    char text[16] = {};
    if (!prompt(model_.structured()?"GO TO ROW":"GOTO LINE", model_.structured()?"Row: ":"Line: ", text, sizeof(text))) return false;
    char* end = nullptr;
    const long value = std::strtol(text, &end, 10);
    if (!end || *end != '\0' || value < 0 || value > INT32_MAX) {
        set_message("BAD LINE NUMBER");
        return false;
    }
    if (!model_.goto_line(static_cast<std::int32_t>(value))) {
        set_model_error();
        return false;
    }
    set_message("GOTO COMPLETE");
    return true;
}

int FullScreenEditor::confirm_exit() {
    input_owner_.consume(last_editor_key_);
    int selected = 2; // Cancel is the safe default.
    while (true) {
        platform::clear_lcd_color(0x000000);
        platform::draw_legacy_text_row(0, "UNSAVED CHANGES", 0xffffff, 0x203060);
        static const char* options[] = {
            "Save", "Keep Unsaved", "Cancel"
        };
        for (int i = 0; i < 3; ++i) {
            char row[40] = {};
            std::snprintf(row, sizeof(row), "%c %s", selected == i ? '>' : ' ', options[i]);
            platform::draw_text_row(
                5 + i, row, 0xffffff,
                selected == i ? 0x204080 : 0x000000);
        }
        const int key = platform::get_char();
        last_editor_key_ = key;
        if (input_owner_.begin(key, platform::last_key_repeat())) continue;
        if (key == kUp && selected > 0) --selected;
        else if (key == kDown && selected < 2) ++selected;
        else if (enter_key(key)) { input_owner_.consume(key); return selected; }
        else if (key == kEscape || key == 0x1b) { input_owner_.consume(key); return 2; }
    }
}

bool FullScreenEditor::exit_requested() {
    if (!model_.commit()) {
        set_model_error();
        return false;
    }
    if (!sync_committed_dirty()) return false;
    if (!program_dirty_) return true;
    const int action = confirm_exit();
    if (action == 0) return save(false);
    if (action == 1) return true;
    platform::clear_lcd_color(0x000000);
    render_full();
    return false;
}

EditorResult FullScreenEditor::run(std::int32_t initial_line, const char* error_type) {
    struct CursorLease {
        bool previous=platform::command_input_cursor_enabled;
        ~CursorLease() {
            platform::command_input_cursor_enabled=previous;
            if(platform::terminal_console_enabled()) platform::serial_put_string_raw(previous?"\x1b[?25h":"\x1b[?25l");
        }
    } cursor_lease;
    kana_dictionary::IdlePreparationScope preparation_scope(true);
    if (!program_.ready()) return {};
    composition_.clear();
    composition_.set_mode(editor_preferences::input_mode);
    popup_.close();
    input_owner_.reset();
    pending_action_ = PendingAction::None;
    struct ScreenLease {
        TextScreenMode previous=runtime_screen::current;
        bool old_editor_active=runtime_screen::editor_active;
        ScreenLease() { runtime_screen::editor_active=true; }
        ~ScreenLease() {
            runtime_screen::editor_active=old_editor_active;
            // Also restore the normal viewport when both modes are TEXT16.
            runtime_screen::set(previous);
        }
    } screen_lease;
    model_.set_screen_mode(runtime_screen::editor_mode);
    if(!runtime_screen::set(model_.screen_mode())) return {};
    // Layout is configured after the standard overlays have released their rows.
    editor_perf::reset();
    (void)history_.begin();
    model_.set_history(history_.ready() ? &history_ : nullptr);
    model_.configure_viewport(visible_lines(), body_columns());
    if (!model_.begin()) {
        history_.end();
        return {};
    }

    if (initial_line > 0 && model_.goto_line(initial_line)) {
        std::snprintf(message_, sizeof(message_), "%s AT %s %ld", error_type,
            model_.structured() ? "ROW" : "LINE", static_cast<long>(initial_line));
    }

    const platform::ConsoleMode previous_mode = platform::get_console_mode();
    platform::set_console_mode(platform::ConsoleMode::Both);
    platform::set_status_area_enabled(false);
    // The editor owns rows 38 and 39 as a two-line command bar. Disable the
    // normal one-line Quick Load overlay until the editor returns to REPL.
    platform::set_function_key_bar_enabled(false);
    platform::clear_lcd_color(0x000000);
    render_full();

    utf8::InputCharacter input_character;
    bool finished = false;
    EditorExitAction exit_action = EditorExitAction::Exit;
    while (!finished) {
        platform::command_input_cursor_enabled=cursor_lease.previous && !composition_.selecting() && !popup_.is_open();
        if(platform::terminal_console_enabled()) platform::serial_put_string_raw(platform::command_input_cursor_enabled?"\x1b[?25h":"\x1b[?25l");
        const int key = platform::get_char();
        last_editor_key_ = key;
        if(!utf8::text_byte_event(key)) input_character.reset();
        editor_perf::key_event();
        const bool shift = platform::last_key_shift();
        const bool repeat = platform::last_key_repeat();
        const int command_key = input_hotkeys::normalize_function_key(key, shift);
        const EditorVisualPosition previous_position =
            model_.current_visual_position();
        const EditorVisualPosition previous_top = model_.visual_top();
        bool redraw_all = false;
        bool redraw_navigation = false;

        bool popup_run = false;
        if (handle_popup_event(key, shift, repeat, popup_run)) {
            if (popup_run) {
                exit_action = EditorExitAction::Run;
                finished = true;
            }
            continue;
        }
        if (key == kHome || key == input_hotkeys::ControlCenter) {
            if (!repeat) {
                open_popup(PopupPage::Main);
                popup_.claim({key, shift, repeat});
            }
            continue;
        }

        if (key == input_hotkeys::Run) {
            if (repeat) continue;
            input_owner_.consume(key);
            if (composition_.pending()) {
                pending_action_ = PendingAction::Run;
                open_popup(PopupPage::Pending);
                popup_.claim({key, shift, repeat});
                continue;
            }
            if (!model_.commit()) {
                set_model_error();
                render_full();
            } else if (sync_committed_dirty()) {
                exit_action = EditorExitAction::Run;
                finished = true;
            } else {
                render_full();
            }
            continue;
        }
        if (handle_composition_event(key, command_key, repeat)) continue;
        if (key == input_hotkeys::Outdent || key == input_hotkeys::ShiftTab) {
            if (model_.structured()) {
                if (!model_.outdent()) set_model_error();
                render_full();
            }
            continue;
        }
        if (key == input_hotkeys::Match) {
            if (model_.structured()) {
                if (!model_.matching_block()) set_model_error();
                else set_message("MATCHING BLOCK");
                render_full();
            }
            continue;
        }
        if (input_hotkeys::workflow_event(key)) continue;

        if (!shift &&
            (key == kLeft || key == kRight ||
             key == kUp || key == kDown)) {
            const auto burst_top=model_.visual_top();
            navigation_viewport_changed_ = false;
            navigation_burst_active_ = false;
            navigation_burst_step(key);
            navigation_burst_active_ = true;
            const std::uint64_t burst_started = platform::monotonic_micros();
            platform::collect_navigation_burst(
                key, navigation_burst_step_thunk, this);
            editor_perf::burst_time(
                platform::monotonic_micros() - burst_started);
            navigation_burst_active_ = false;

            platform::set_cursor_visible(false);
            if (navigation_viewport_changed_) {
                render_scrolled(burst_top);
            } else {
                render_location();
                position_cursor();
            }
            platform::set_cursor_visible(true);
            continue;
        }

        menu_scroll::Move movement = menu_scroll::Move::Up;
        if (menu_scroll::decode_move_key(
                key, shift, movement)) {
            bool moved = false;
            switch (movement) {
            case menu_scroll::Move::Up: moved = model_.move_up(); break;
            case menu_scroll::Move::Down: moved = model_.move_down(); break;
            case menu_scroll::Move::PageUp:
                moved = model_.page_up();
                redraw_all = moved;
                break;
            case menu_scroll::Move::PageDown:
                moved = model_.page_down();
                redraw_all = moved;
                break;
            }
            if (movement == menu_scroll::Move::Up ||
                movement == menu_scroll::Move::Down) {
                redraw_navigation = moved;
            }
            if (!moved && !same_text(model_.error(), "OK")) set_model_error();
        } else if (key == kLeft) {
            redraw_navigation = model_.move_left();
        } else if (key == kRight) {
            redraw_navigation = model_.move_right();
        } else if (key == 0x01) { // Ctrl+A; Home now belongs to Editor MENU.
            redraw_navigation = model_.move_home();
        } else if (key == kEnd) {
            redraw_navigation = model_.move_end();
        } else if (key == kTab) {
            redraw_all = model_.insert_tab();
            if (!redraw_all) set_model_error();
        } else if (key == kBackspace) {
            if (!model_.backspace() && !same_text(model_.error(), "OK")) set_model_error();
            redraw_all = true;
        } else if (key == kDelete) {
            if (!model_.delete_char() && !same_text(model_.error(), "OK")) set_model_error();
            redraw_all = true;
        } else if ((key >= 0x20 && key <= 0x7e) || utf8::text_byte_event(key)) {
            const char* text=nullptr;std::size_t size=0;
            if(input_character.feed(key,text,size)) {
                if(composition_.pending()) {
                    const auto pending_bytes=composition_.finalized_size();
                    if(pending_bytes+size>document_.max_body_length()-model_.length()) {
                        set_message("INPUT TOO LONG - SOURCE / READING KEPT");redraw_all=true;
                    } else {
                        std::memcpy(composition_preview_,composition_.finalized(),pending_bytes);
                        std::memcpy(composition_preview_+pending_bytes,text,size);
                        const bool inserted=model_.insert_text_atomic(composition_preview_,pending_bytes+size);
                        if(inserted) composition_.clear();else set_model_error();
                        redraw_all=true;
                    }
                } else {
                    redraw_all=model_.insert_text(text,size);
                    if(!redraw_all) set_model_error();
                }
            }
        } else if (command_key == kF1) {
            input_owner_.consume(key);
            if (!repeat) (void)save(false);
            redraw_all = true;
        } else if (command_key == kF2) {
            (void)find(false);
            redraw_all = true;
        } else if (command_key == kF3) {
            (void)find(true);
            redraw_all = true;
        } else if (command_key == kF4) {
            if (!model_.undo()) {
                set_model_error();
            } else if (sync_committed_dirty()) {
                set_message("UNDO");
            }
            redraw_all = true;
        } else if (command_key == kF5) {
            (void)insert_line();
            redraw_all = true;
        } else if (command_key == kF7) {
            (void)goto_line();
            redraw_all = true;
        } else if (command_key == kF8) {
            (void)find(false, true);
            redraw_all = true;
        } else if (command_key == kF9) {
            if (!model_.redo()) {
                set_model_error();
            } else if (sync_committed_dirty()) {
                set_message("REDO");
            }
            redraw_all = true;
        } else if (command_key == kF10) {
            if (confirm_delete_line()) {
                if (!model_.delete_line()) set_model_error();
                else set_message("LINE DELETED");
            }
            redraw_all = true;
        } else if (key == kEscape || key == 0x1b) {
            input_owner_.consume(key);
            finished = exit_requested();
            redraw_all = !finished;
        } else if (enter_key(key)) {
            (void)split_line();
            redraw_all = true;
        }

        if (redraw_all) {
            if(shift && (key==kUp || key==kDown)) render_scrolled(previous_top);
            else render_full();
        } else if (redraw_navigation) {
            const EditorVisualPosition current_top = model_.visual_top();
            if (current_top.line != previous_top.line ||
                current_top.subrow != previous_top.subrow) {
                render_scrolled(previous_top);
            } else {
                render_navigation(previous_position);
            }
        }
    }

#ifdef RMB_EDITOR_PERF
    const editor_perf::Counters& perf = editor_perf::snapshot();
    char perf_row[192] = {};
    std::snprintf(
        perf_row, sizeof(perf_row),
        "[EDITOR PERF] KEYS=%llu STEPS=%llu MODEL_US=%llu CURSOR_US=%llu "
        "SCANS=%llu META_READS=%llu BODY_READS=%llu SD_OPENS=%llu\r\n",
        static_cast<unsigned long long>(perf.key_events),
        static_cast<unsigned long long>(perf.navigation_steps),
        static_cast<unsigned long long>(perf.model_us),
        static_cast<unsigned long long>(perf.cursor_us),
        static_cast<unsigned long long>(perf.viewport_scans),
        static_cast<unsigned long long>(perf.metadata_reads),
        static_cast<unsigned long long>(perf.body_reads),
        static_cast<unsigned long long>(perf.sd_opens));
    platform::serial_put_string_raw(perf_row);
    std::snprintf(
        perf_row, sizeof(perf_row),
        "[EDITOR PERF] FULL_RENDERS=%llu TEXT_ROWS=%llu BURST_US=%llu "
        "REPEATS=%llu MAX_STEP_US=%llu\r\n",
        static_cast<unsigned long long>(perf.full_renders),
        static_cast<unsigned long long>(perf.text_row_renders),
        static_cast<unsigned long long>(perf.burst_us),
        static_cast<unsigned long long>(perf.repeat_events),
        static_cast<unsigned long long>(perf.max_step_us));
    platform::serial_put_string_raw(perf_row);
#endif

    platform::set_console_mode(previous_mode);
    platform::set_status_area_enabled(true);
    platform::set_function_key_bar_enabled(true);
    platform::clear_lcd_color(0x000000);
    history_.end();
    return {exit_action};
}

} // namespace rmb

