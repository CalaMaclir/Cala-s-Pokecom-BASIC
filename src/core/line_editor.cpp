#include "utf8_text_layout.hpp"
#include "line_editor.hpp"
#include "input_hotkeys.hpp"
#include "kana_ime.hpp"
#include "editor_preferences.hpp"
#include "dictionary_selection_ui.hpp"
#include "input_presentation.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "command_history.hpp"
#include "platform.hpp"

namespace rmb {

namespace {

constexpr int kBackspace = 0x08;
constexpr int kEnter = 0x0a;
constexpr int kCarriageReturn = 0x0d;
constexpr int kLeft = 0xb4;
constexpr int kRight = 0xb7;
constexpr int kUp = 0xb5;
constexpr int kDown = 0xb6;
constexpr int kHome = 0xd2;
constexpr int kDelete = 0xd4;
constexpr int kEnd = 0xd5;
constexpr int kEscape = 0xb1;

int special_key = 0;

bool is_function_key(int c) {
    return (c >= 0x81 && c <= 0x89) || c == 0x90;
}

bool lcd_console_enabled() {
    return platform::get_console_mode() != platform::ConsoleMode::Serial;
}

bool serial_console_enabled() {
    return platform::terminal_console_enabled();
}

void serial_position(std::size_t index) {
    if (!serial_console_enabled()) return;

    platform::serial_put_string_raw("\x1b[u");

    if (index != 0) {
        char seq[24] = {};
        std::snprintf(
            seq,
            sizeof(seq),
            "\x1b[%luC",
            static_cast<unsigned long>(index)
        );
        platform::serial_put_string_raw(seq);
    }
}

void ensure_visible(
    int origin_col,
    int& origin_row,
    std::size_t index
) {
    if (!lcd_console_enabled()) return;

    const int cols = platform::text_columns();
    const int rows = platform::text_rows();
    const int linear = origin_col + static_cast<int>(index);
    const int target_row = origin_row + linear / cols;

    if (target_row >= rows) {
        const int scroll = target_row - rows + 1;
        platform::scroll_text_rows(scroll);
        origin_row -= scroll;
        if (origin_row < 0) origin_row = 0;
    }
}

void position_cursor(
    const char* buffer, std::size_t length, std::size_t cursor,
    int origin_col, int origin_row
) {
    if(lcd_console_enabled()) {
        const auto pos=utf8::visual_cursor(buffer,length,cursor,platform::text_columns(),
            runtime_screen::current,false,origin_col);
        platform::set_cursor_position(static_cast<int>(pos.column),origin_row+static_cast<int>(pos.row));
    }
    serial_position(utf8::display_columns(buffer,cursor,TextScreenMode::Text16));
}

std::size_t render_extent(const char* buffer,std::size_t length,int origin_col) {
    const auto columns=platform::text_columns();
    const auto pos=utf8::visual_cursor(buffer,length,length,columns,runtime_screen::current,false,origin_col);
    return pos.row*columns+pos.column-origin_col;
}

// Composition is drawn between source slices. No source copy or variable-size
// screen buffer is needed, even for callers with a large INPUT destination.
template<class Emit>
void composed_segments(const char* buffer, std::size_t length, std::size_t cursor,
                       const kana_input::Controller& composition, Emit emit) {
    emit(buffer,cursor);
    emit(composition.preview(),composition.size());
    emit(buffer+cursor,length-cursor);
}

std::size_t composition_extent(const char* buffer, std::size_t length,
                              std::size_t cursor, int origin_col,
                              const kana_input::Controller& composition) {
    std::size_t row=0,col=static_cast<std::size_t>(origin_col);
    const auto columns=static_cast<std::size_t>(platform::text_columns());
    composed_segments(buffer,length,cursor,composition,[&](const char* text,std::size_t bytes) {
        for(std::size_t at=0;at<bytes;) {
            const auto c=utf8::decode(text+at,bytes-at);
            const auto width=runtime_screen::current==TextScreenMode::Text16 ? utf8::columns(c.codepoint) : 1;
            if(col+width>columns) { ++row;col=0; }
            col+=width;at+=c.bytes;
        }
    });
    return row*columns+col-static_cast<std::size_t>(origin_col);
}

void redraw_serial_composition(const char* buffer,std::size_t length,std::size_t cursor,
                               const kana_input::Controller& composition) {
    if(!serial_console_enabled()) return;
    platform::serial_put_string_raw("\x1b[u");
    composed_segments(buffer,length,cursor,composition,[](const char* text,std::size_t bytes) {
        for(std::size_t i=0;i<bytes;++i) platform::serial_put_char_raw(text[i]);
    });
    platform::serial_put_string_raw("\x1b[J");
    serial_position(utf8::display_columns(buffer,cursor,TextScreenMode::Text16)+
        utf8::display_columns(composition.preview(),composition.size(),TextScreenMode::Text16));
}

void redraw_composition(const char* buffer, std::size_t length, std::size_t previous_extent,
                        std::size_t cursor, int origin_col, int& origin_row,
                        const kana_input::Controller& composition) {
    const auto extent=composition_extent(buffer,length,cursor,origin_col,composition);
    ensure_visible(origin_col,origin_row,std::max(extent,previous_extent));
    if(lcd_console_enabled()) {
        platform::set_cursor_position(origin_col,origin_row);
        std::size_t col=origin_col;
        composed_segments(buffer,length,cursor,composition,[&](const char* text,std::size_t bytes) {
            for(std::size_t at=0;at<bytes;) {
                const auto c=utf8::decode(text+at,bytes-at);
                const auto width=runtime_screen::current==TextScreenMode::Text16 ? utf8::columns(c.codepoint) : 1;
                if(col+width>static_cast<std::size_t>(platform::text_columns())) {
                    if(col<static_cast<std::size_t>(platform::text_columns())) platform::screen_put_char(' ');
                    col=0;
                }
                if(c.valid) for(std::size_t byte=0;byte<c.bytes;++byte) platform::screen_put_char(text[at+byte]);
                else { char replacement[4];const auto n=utf8::encode(0xfffd,replacement);
                    for(std::size_t byte=0;byte<n;++byte) platform::screen_put_char(replacement[byte]); }
                col+=width;at+=c.bytes;
            }
        });
        for(std::size_t i=extent;i<previous_extent;++i) platform::screen_put_char(' ');
        const auto prefix=utf8::visual_cursor(buffer,length,cursor,platform::text_columns(),runtime_screen::current,false,origin_col);
        const auto suffix=utf8::visual_cursor(composition.preview(),composition.size(),composition.size(),
            platform::text_columns(),runtime_screen::current,false,prefix.column);
        platform::set_cursor_position(static_cast<int>(suffix.column),
            origin_row+static_cast<int>(prefix.row+suffix.row));
    }
    redraw_serial_composition(buffer,length,cursor,composition);
}

void redraw(
    const char* buffer, std::size_t length, std::size_t previous_extent,
    std::size_t cursor, int origin_col, int& origin_row
) {
    const auto extent=render_extent(buffer,length,origin_col);
    ensure_visible(origin_col,origin_row,std::max(extent,previous_extent));
    if(lcd_console_enabled()) {
        platform::set_cursor_position(origin_col,origin_row);
        std::size_t col=origin_col;
        for(std::size_t i=0;i<length;) {
            const auto c=utf8::decode(buffer+i,length-i);
            const auto width=runtime_screen::current==TextScreenMode::Text16 ? utf8::columns(c.codepoint) : 1;
            if(col+width>static_cast<std::size_t>(platform::text_columns())) {
                if(col<static_cast<std::size_t>(platform::text_columns())) platform::screen_put_char(' ');
                col=0;
            }
            if(c.valid) for(std::size_t j=0;j<c.bytes;++j) platform::screen_put_char(buffer[i+j]);
            else { char replacement[4]; const auto n=utf8::encode(0xfffd,replacement);
                for(std::size_t j=0;j<n;++j) platform::screen_put_char(replacement[j]); }
            col+=width;i+=c.bytes;
        }
        for(std::size_t i=extent;i<previous_extent;++i) platform::screen_put_char(' ');
    }
    if(serial_console_enabled()) {
        platform::serial_put_string_raw("\x1b[u");
        for(std::size_t i=0;i<length;++i) platform::serial_put_char_raw(buffer[i]);
        platform::serial_put_string_raw("\x1b[J");
    }
    position_cursor(buffer,length,cursor,origin_col,origin_row);
}

} // namespace

int LineEditor::last_special_key() {
    return special_key;
}

class CommandInputLease { public: CommandInputLease(){platform::begin_command_input();} ~CommandInputLease(){platform::end_command_input();} };

std::size_t LineEditor::read(
    char* buffer, std::size_t capacity, CommandHistory* history, const char* initial
) {
    return read(buffer, capacity, history, initial, false);
}

std::size_t LineEditor::read(
    char* buffer,
    std::size_t capacity,
    CommandHistory* history,
    const char* initial,
    bool workflow_shortcuts
) {
    return read(buffer,capacity,history,initial,InputPolicy::for_context(
        workflow_shortcuts ? InputContext::BasicPrompt : InputContext::SettingsTextDialog));
}

std::size_t LineEditor::read_input(char* buffer,std::size_t capacity) {
    return read_input(buffer,capacity,InputContext::ProgramText);
}

std::size_t LineEditor::read_input(char* buffer,std::size_t capacity,InputContext context) {
    // Only actual console INPUT destinations opt in to these policies.
    return read(buffer,capacity,nullptr,nullptr,InputPolicy::for_context(
        context==InputContext::ProgramText ? context : InputContext::ProgramNumber));
}

std::size_t LineEditor::read(char* buffer,std::size_t capacity,CommandHistory* history,
                             const char* initial,InputPolicy policy) {
    return read_impl(buffer,capacity,history,initial,policy,nullptr);
}

std::size_t LineEditor::read_dialog(char* buffer,std::size_t capacity,const char* initial,
                                  input_hotkeys::EventOwner& owner) {
    return read_impl(buffer,capacity,nullptr,initial,
        InputPolicy::for_context(InputContext::SettingsTextDialog),&owner);
}

std::size_t LineEditor::read(
    char* buffer, std::size_t capacity, CommandHistory* history, const char* initial,
    bool workflow_shortcuts, bool kana_enabled
) {
    // Compatibility entry point: workflow callers are always BASIC prompts;
    // the former optional IME bool never overrides the prompt's policy.
    auto policy=InputPolicy::for_context(workflow_shortcuts ? InputContext::BasicPrompt :
        kana_enabled ? InputContext::ProgramText : InputContext::SettingsTextDialog);
    return read_impl(buffer,capacity,history,initial,policy,nullptr);
}

std::size_t LineEditor::read_dialog(char* buffer,std::size_t capacity,const char* initial,
    input_hotkeys::EventOwner& owner,const DialogPresentation& presentation) {
    return read_impl(buffer,capacity,nullptr,initial,
        InputPolicy::for_context(InputContext::SettingsTextDialog),&owner,&presentation);
}

std::size_t LineEditor::read_impl(
    char* buffer, std::size_t capacity, CommandHistory* history, const char* initial,
    InputPolicy policy, input_hotkeys::EventOwner* shared_owner, const DialogPresentation* dialog
) {
    CommandInputLease input_lease;
    special_key = 0;
    cancelled_ = false;

    if (!buffer || capacity == 0) {
        return 0;
    }

    if (initial) {
        utf8::copy(buffer, capacity, initial);
    } else {
        buffer[0] = '\0';
    }
    if (history) history->reset_navigation();

    if (!dialog && serial_console_enabled()) {
        // Prompt has already been printed. Save the terminal cursor position
        // so redraws can restore this input origin without knowing prompt text.
        platform::serial_put_string_raw("\x1b[s");
    }

    int origin_col = platform::cursor_column();
    int origin_row = platform::cursor_row();

    // The editor scrolls the console only when the typed text actually wraps
    // past the last console row, so the REPL no longer has to reserve four
    // blank rows below every prompt.
    const std::size_t max_length = capacity - 1;

    std::size_t length = std::strlen(buffer);
    std::size_t cursor = length;
    std::size_t rendered_length = render_extent(buffer,length,origin_col);
    utf8::InputCharacter input_character;
    kana_input::Controller composition;
    // Each BASIC prompt starts English and can opt in through Ctrl+Space.
    // Numeric/dialog contexts remain English even with a custom IME policy.
    const bool basic_prompt=policy.context==InputContext::BasicPrompt;
    kana_dictionary::IdlePreparationScope preparation_scope(basic_prompt);
    const bool kana_enabled=policy.ime_allowed &&
        (basic_prompt || policy.context==InputContext::Editor || policy.context==InputContext::ProgramText);
    const bool workflow_shortcuts=policy.workflow_shortcuts;
    const bool program_input=policy.context==InputContext::ProgramText;
    composition.set_mode(kana_enabled && !basic_prompt ? editor_preferences::checked_mode(program_input ?
        program_input_preferences::input_mode : editor_preferences::input_mode) : kana_input::Mode::English);
    input_hotkeys::EventOwner local_owner;
    auto& event_owner=shared_owner ? *shared_owner : local_owner;
    bool candidate_overlay=false,serial_candidates=false,candidate_capture_owned=false;
    struct PresentationLease {
        bool basic;
        bool program;
        bool& overlay;
        bool& capture;
        bool footer_owned=false;
        bool prefix_hidden=false;
        bool serial_prefix_available=basic;
        bool previous_cursor=platform::command_input_cursor_enabled;
        ~PresentationLease() {
            if(overlay && platform::text_overlay.restore) platform::text_overlay.restore(32,56,256,176);
            if(capture && platform::text_overlay.release) platform::text_overlay.release();
            if(prefix_hidden && platform::input_prefix_overlay.restore) platform::input_prefix_overlay.restore();
            if(prefix_hidden && serial_prefix_available && platform::terminal_console_enabled()) platform::serial_put_string_raw("\x1b[u\x1b[7DBASIC> \x1b[u");
            if(platform::terminal_console_enabled()) platform::serial_put_string_raw(previous_cursor?"\x1b[?25h":"\x1b[?25l");
            platform::command_input_cursor_enabled=previous_cursor;
            if(program) {
                LineEditor::program_labels_=nullptr;
                LineEditor::platform_footer_draw_=nullptr;
                if(footer_owned && platform::input_footer.end) platform::input_footer.end();
            }
            if(basic) {
                LineEditor::prompt_ime_=false;
                if(LineEditor::prompt_refresh_) LineEditor::prompt_refresh_(LineEditor::prompt_refresh_context_);
            }
        }
    } presentation{basic_prompt,program_input,candidate_overlay,candidate_capture_owned};
    if(program_input && lcd_console_enabled()) {
        presentation.footer_owned=platform::input_footer.begin && platform::input_footer.begin();
        platform_footer_draw_=presentation.footer_owned ? platform::input_footer.draw : nullptr;
        // Reservation may naturally scroll a bottom-row input. Re-anchor only
        // once, before displaying any answer, never by changing normal layout.
        origin_col=platform::cursor_column();origin_row=platform::cursor_row();
        rendered_length=render_extent(buffer,length,origin_col);
    }
    auto refresh_footer=[&] {
        const char* labels=input_presentation::labels(policy.context,composition.mode(),
            composition.pending(),composition.selecting());
        if(program_input) {
            if(labels!=program_labels_) {
                program_labels_=labels;
                if(platform_footer_draw_) platform_footer_draw_(labels);
            }
        } else if(basic_prompt) {
            const bool ime=labels!=nullptr;
            if(ime!=prompt_ime_) {
                prompt_ime_=ime;
                if(prompt_refresh_) prompt_refresh_(prompt_refresh_context_);
            }
        }
    };
    refresh_footer(); // Saved kana preferences are visible before get_char().
    auto position = [&](const char* value,std::size_t size,std::size_t caret,int col,int row) {
        if(dialog && dialog->paint) dialog->paint(dialog->context,value,size,caret);
        else position_cursor(value,size,caret,col,row);
    };
    auto repaint = [&](const char* value,std::size_t size,std::size_t old,std::size_t caret,int& col,int& row) {
        if(dialog && dialog->paint) dialog->paint(dialog->context,value,size,caret);
        else redraw(value,size,old,caret,col,row);
    };
    auto refresh = [&]() {
        if(dialog && dialog->paint) { dialog->paint(dialog->context,buffer,length,cursor);return; }
        refresh_footer();
        // Erase the already painted cursor before any background capture.
        if(composition.selecting() && platform::erase_input_cursor) platform::erase_input_cursor();
        platform::command_input_cursor_enabled=presentation.previous_cursor && !composition.selecting();
        if(composition.selecting() && basic_prompt && !presentation.prefix_hidden &&
           (origin_col==7 || (serial_console_enabled() && presentation.serial_prefix_available))) {
            if(lcd_console_enabled() && origin_col==7 && platform::input_prefix_overlay.hide)
                platform::input_prefix_overlay.hide(origin_row,origin_col);
            if(serial_console_enabled() && presentation.serial_prefix_available) platform::serial_put_string_raw("\x1b[u\x1b[7D       \x1b[u\x1b[?25l");
            presentation.prefix_hidden=true;
        }
        // Retain the background while selecting. Closing/committing restores
        // it below; a candidate move needs only the menu's changed rows.
        if(candidate_overlay && composition.selecting()) {
            composition.render_candidates({32,56,256,176});
            if(serial_console_enabled()) platform::serial_put_string_raw("\x1b[u\x1b[J");
            composition.render_serial();serial_candidates=serial_console_enabled();
            serial_position(0);
            return;
        }
        if(candidate_overlay && platform::text_overlay.restore) platform::text_overlay.restore(32,56,256,176);
        if(candidate_capture_owned && platform::text_overlay.release) platform::text_overlay.release();
        candidate_capture_owned=false;candidate_overlay=false;
        if(!composition.selecting() && presentation.prefix_hidden) {
            if(platform::input_prefix_overlay.restore) platform::input_prefix_overlay.restore();
            if(serial_console_enabled() && presentation.serial_prefix_available) platform::serial_put_string_raw("\x1b[u\x1b[7DBASIC> \x1b[u");
            presentation.prefix_hidden=false;
        }
        if(serial_console_enabled()) platform::serial_put_string_raw(composition.selecting()?"\x1b[?25l":
            presentation.previous_cursor?"\x1b[?25h":"\x1b[?25l");
        if(serial_candidates && serial_console_enabled()) platform::serial_put_string_raw("\x1b[u\x1b[J");
        serial_candidates=false;
        if(composition.selecting()) {
            // Hide exactly the last painted editable span, including wraps,
            // before capture. The source and retained reading remain owned
            // by the editor and are redrawn after every dismissal path.
            // INPUT's preceding question and past console output stay intact.
            if(lcd_console_enabled()) {
                platform::set_cursor_position(origin_col,origin_row);
                for(std::size_t i=0;i<rendered_length;++i) platform::screen_put_char(' ');
                platform::set_cursor_position(origin_col,origin_row);
            }
            if(serial_console_enabled()) platform::serial_put_string_raw("\x1b[u\x1b[J");
        } else if(composition.pending()) {
            redraw_composition(buffer,length,rendered_length,cursor,origin_col,origin_row,composition);
            rendered_length=composition_extent(buffer,length,cursor,origin_col,composition);
        } else {
            repaint(buffer,length,rendered_length,cursor,origin_col,origin_row);
            rendered_length=render_extent(buffer,length,origin_col);
        }
        if(composition.selecting()) {
            if(lcd_console_enabled() && platform::text_overlay.capture)
                candidate_capture_owned=platform::text_overlay.capture(32,56,256,176);
            composition.invalidate_candidates();
            composition.render_candidates({32,56,256,176});
            candidate_overlay=lcd_console_enabled();
            composition.render_serial();serial_candidates=serial_console_enabled();
            serial_position(0);
        }
    };
    auto commit = [&](std::size_t reserve=0) {
        const auto bytes=composition.finalized_size();
        if(bytes>max_length-length || reserve>max_length-length-bytes) return false;
        if(bytes) {
            const auto* text=composition.finalized();
            std::memmove(buffer+cursor+bytes,buffer+cursor,length-cursor+1);
            std::memcpy(buffer+cursor,text,bytes);
            cursor+=bytes;length+=bytes;composition.clear();
            refresh();
        }
        return true;
    };

    if (length != 0 || dialog) {
        repaint(
            buffer,
            length,
            0,
            cursor,
            origin_col,
            origin_row
        );
    }

    auto persist_mode = [&](kana_input::Mode mode,kana_input::Mode last) {
        if(basic_prompt) return;
        const bool persisted=program_input ? program_input_preferences::persist(mode,last) :
            editor_preferences::persist(runtime_screen::editor_mode,mode,last);
        if(!persisted) {
            platform::put_string("\r\nInput mode applied; CFG save failed.\r\n");
            // Re-anchor only the display; the live mode and retained reading
            // remain applied when persistence fails.
            origin_col=platform::cursor_column();origin_row=platform::cursor_row();
            rendered_length=0;
            if(serial_console_enabled()) platform::serial_put_string_raw("\x1b[s");
        }
    };

    while (true) {
        const int raw_key = dialog && dialog->key ? dialog->key(dialog->context) : platform::get_char();
        const int c = input_hotkeys::normalize_function_key(raw_key,platform::last_key_shift());
        if(event_owner.begin(raw_key,platform::last_key_repeat())) continue;
        if(!utf8::text_byte_event(c)) input_character.reset();

        if(c==input_hotkeys::ToggleKana) {
            event_owner.consume(raw_key);
            if(!kana_enabled || platform::last_key_repeat()) continue;
            const auto mode=kana_input::toggle_kana_mode(composition.mode());
            auto last=editor_preferences::checked_last_mode(program_input ?
                program_input_preferences::last_kana_mode : editor_preferences::last_kana_mode);
            if(kana_input::is_kana(mode)) last=mode;
            composition.switch_mode(mode);
            persist_mode(mode,last);
            refresh();continue;
        }

        kana_input::EventResult ime;
        int validation_key=-1;bool validation_shown=false;
        {
            // Progress owns its overlay only while the cooperative service
            // runs; restore it before painting the newly returned candidate.
            kana_dictionary::ValidationProgressUi validation_ui;
            kana_dictionary::ValidationWaitScope wait_scope(
                &kana_dictionary::ValidationProgressUi::wait,&validation_ui);
            ime=composition.process(c,platform::last_key_repeat(),platform::last_key_shift());
            validation_key=validation_ui.consumed_key();validation_shown=validation_ui.shown();
        }
        if(validation_shown) composition.invalidate_candidates();
        if(ime.consumed) {
            const char* notice=ime.notice;
            if(ime.commit && !commit()) notice="INPUT BUFFER FULL - READING KEPT";
            else refresh();
            if(notice) {
                if(candidate_overlay && platform::text_overlay.restore) platform::text_overlay.restore(32,56,256,176);
                if(candidate_capture_owned && platform::text_overlay.release) platform::text_overlay.release();
                candidate_capture_owned=false;candidate_overlay=false;
                if(presentation.prefix_hidden) {
                    if(platform::input_prefix_overlay.restore) platform::input_prefix_overlay.restore();
                    if(serial_console_enabled() && presentation.serial_prefix_available) platform::serial_put_string_raw("\x1b[u\x1b[7DBASIC> \x1b[u");
                    presentation.prefix_hidden=false;
                }
                if(!dialog) { platform::put_string("\r\n"); }platform::put_string(notice);if(!dialog) { platform::put_string("\r\n"); }
                presentation.serial_prefix_available=false; // Notice moved the active input origin.
                origin_col=platform::cursor_column();origin_row=platform::cursor_row();rendered_length=0;
                if(serial_console_enabled()) platform::serial_put_string_raw("\x1b[s");
                refresh();
            }
            if(ime.own) event_owner.consume(validation_key>=0 ? validation_key : raw_key);
            continue;
        }

        // English prompt F1..F10 remain Quick Load. Empty Program INPUT/Editor fields
        // use F1/F6 for their own independently saved input mode.
        if(kana_enabled && !basic_prompt && input_presentation::program_mode_key(c) &&
           (!workflow_shortcuts || length!=0 || composition.pending())) {
            auto mode=composition.mode();
            auto last=editor_preferences::checked_last_mode(program_input ?
                program_input_preferences::last_kana_mode : editor_preferences::last_kana_mode);
            if(c==0x81) {
                if(kana_input::is_kana(mode) && !commit()) { event_owner.consume(raw_key);continue; }
                mode=kana_input::is_kana(mode) ? kana_input::Mode::English : last;
            } else {
                last=last==kana_input::Mode::Katakana ? kana_input::Mode::Hiragana : kana_input::Mode::Katakana;
                if(kana_input::is_kana(mode)) mode=last;
            }
            composition.set_mode(mode);
            persist_mode(mode,last);
            refresh();event_owner.consume(raw_key);continue;
        }

        if(composition.pending()) {
            if(c==kEnter || c==kCarriageReturn || c==' ') {
                commit();event_owner.consume(raw_key);continue;
            }
            if(c==kEscape || c==0x1b || c==0x03) {
                composition.clear();refresh();event_owner.consume(raw_key);continue;
            }
            if(c==kBackspace) { composition.backspace();refresh();continue; }
            const bool editing_command=c==kLeft || c==kRight || c==kUp || c==kDown ||
                c==kHome || c==kEnd || c==kDelete || is_function_key(c);
            if(editing_command && !commit()) { event_owner.consume(raw_key);continue; }
        }

        // The active IME footer owns function keys even before a reading
        // starts. Never load a Program behind its advertised form keys.
        if(basic_prompt && kana_input::is_kana(composition.mode()) && is_function_key(c)) {
            event_owner.consume(raw_key); continue;
        }
        if (input_hotkeys::workflow_event(c)) {
            if (workflow_shortcuts && length == 0 && !composition.pending() &&
                input_hotkeys::prompt_action(c)) {
                special_key = c;
                event_owner.consume(raw_key);
                buffer[0] = '\0';
                if(!dialog) { platform::put_string("\r\n"); }
                return 0;
            }
            // Dialogs and partially entered commands keep all input intact.
            continue;
        }

        if (c == kEnter || c == kCarriageReturn) {
            event_owner.consume(raw_key);
            position(buffer,length,length,origin_col,origin_row);
            if(!dialog) { platform::put_string("\r\n"); }
            buffer[length] = '\0';
            if (history) history->append(buffer);
            return length;
        }

        if (c == kEscape || c == 0x1b || c == 0x03) {
            event_owner.consume(raw_key);
            special_key = c;
            cancelled_ = true;
            const std::size_t old_length = rendered_length;
            length = 0;
            cursor = 0;
            buffer[0] = '\0';
            repaint(
                buffer,
                length,
                old_length,
                cursor,
                origin_col,
                origin_row
            );
            if(!dialog) { platform::put_string("\r\n"); }
            return 0;
        }

        if (c == kLeft) {
            if (cursor > 0) {
                cursor=utf8::previous(buffer,length,cursor);
                position(buffer,length,cursor,origin_col,origin_row);
            }
            continue;
        }

        if (c == kRight) {
            if (cursor < length) {
                cursor=utf8::next(buffer,length,cursor);
                position(buffer,length,cursor,origin_col,origin_row);
            }
            continue;
        }

        if ((c == kUp || c == kDown) && history) {
            const std::size_t old_length = rendered_length;
            const bool changed = c == kUp
                ? history->previous(buffer, buffer, capacity)
                : history->next(buffer, capacity);
            if (changed) {
                length = std::strlen(buffer);
                cursor = length;
                repaint(
                    buffer,
                    length,
                    old_length,
                    cursor,
                    origin_col,
                    origin_row
                );
                rendered_length = render_extent(buffer,length,origin_col);
            }
            continue;
        }

        if (c == kHome) {
            if (length == 0) {
                special_key = c;
                event_owner.consume(raw_key);
                buffer[0] = '\0';
                // Menus repaint only the LCD. End the serial prompt too, so
                // returning without a command cannot append another BASIC>.
                if(!dialog) { platform::put_string("\r\n"); }
                return 0;
            }

            cursor = 0;
            position(buffer,length,cursor,origin_col,origin_row);
            continue;
        }

        if (is_function_key(c) && length == 0) {
            special_key = c;
            event_owner.consume(raw_key);
            buffer[0] = '\0';
            return 0;
        }

        if (c == kEnd) {
            cursor = length;
            position(buffer,length,cursor,origin_col,origin_row);
            continue;
        }


        if (c == kBackspace) {
            if (cursor == 0) {
                continue;
            }

            const std::size_t old_length = rendered_length;
            const auto before=utf8::previous(buffer,length,cursor);
            std::memmove(buffer+before,buffer+cursor,length-cursor+1);
            length-=cursor-before;cursor=before;
            repaint(
                buffer,
                length,
                old_length,
                cursor,
                origin_col,
                origin_row
            );
            rendered_length = render_extent(buffer,length,origin_col);
            continue;
        }

        if (c == kDelete) {
            if (cursor >= length) {
                continue;
            }

            const std::size_t old_length = rendered_length;
            const auto after=utf8::next(buffer,length,cursor);
            std::memmove(buffer+cursor,buffer+after,length-after+1);
            length-=after-cursor;
            repaint(
                buffer,
                length,
                old_length,
                cursor,
                origin_col,
                origin_row
            );
            rendered_length = render_extent(buffer,length,origin_col);
            continue;
        }

        const char* inserted=nullptr;std::size_t inserted_size=0;
        if(kana_enabled && kana_input::is_kana(composition.mode()) && c>=33 && c<=126) {
            if(composition.append_ascii(static_cast<char>(c))) refresh();
            continue;
        }
        if(!input_character.feed(c,inserted,inserted_size) || inserted_size>max_length-length) continue;
        // Completed Serial UTF-8 codepoints bypass romaji conversion; any pending
        // composition and this complete codepoint must both fit before mutation.
        if(composition.pending() && !commit(inserted_size)) continue;
        const std::size_t old_length=rendered_length;
        std::memmove(buffer+cursor+inserted_size,buffer+cursor,length-cursor+1);
        std::memcpy(buffer+cursor,inserted,inserted_size);
        cursor+=inserted_size;length+=inserted_size;

        repaint(
            buffer,
            length,
            old_length,
            cursor,
            origin_col,
            origin_row
        );
        rendered_length = render_extent(buffer,length,origin_col);
    }
}

} // namespace rmb
