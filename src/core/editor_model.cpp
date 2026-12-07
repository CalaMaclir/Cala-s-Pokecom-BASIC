#include "utf8.hpp"
#include "editor_model.hpp"
#include "editor_perf.hpp"
#include "basic_lexical.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <memory>

namespace rmb {
namespace {

enum class BlockKind : std::uint8_t { None, If, For, While, Do, Function, Sub, Select };
enum class BoundaryAction : std::uint8_t { None, Open, Close, Branch, Else };
struct BlockBoundary {
    BlockKind kind = BlockKind::None;
    BoundaryAction action = BoundaryAction::None;
};

BlockBoundary classify_boundary(const char* start, const char* end) {
    using basic_lexical::match_word;
    const char* p = start;
    if (match_word(p, "IF")) {
        // The compiler opens a multiline IF only when THEN ends the entire
        // logical row. IF ... THEN statement / comment is an inline branch.
        const char* last_word = nullptr;
        bool quoted = false;
        while (p < end) {
            if (*p == '"') { quoted = !quoted; last_word = nullptr; ++p; }
            else if (!quoted && basic_lexical::identifier_char(*p)) {
                last_word = p;
                while (p < end && basic_lexical::identifier_char(*p)) ++p;
            } else {
                if (*p != ' ' && *p != '\t') last_word = nullptr;
                ++p;
            }
        }
        if (!quoted && *end == '\0' && last_word) {
            p = last_word;
            if (match_word(p, "THEN")) {
                basic_lexical::skip_spaces(p);
                if (p == end) return {BlockKind::If, BoundaryAction::Open};
            }
        }
        return {};
    }
    p = start;
    if (match_word(p, "ELSEIF")) return {BlockKind::If, BoundaryAction::Branch};
    p = start;
    if (match_word(p, "ELSE")) return {BlockKind::If, BoundaryAction::Else};
    p = start;
    if (match_word(p, "END")) {
        if (match_word(p, "IF")) return {BlockKind::If, BoundaryAction::Close};
        if (match_word(p, "FUNCTION")) return {BlockKind::Function, BoundaryAction::Close};
        if (match_word(p, "SUB")) return {BlockKind::Sub, BoundaryAction::Close};
        if (match_word(p, "SELECT")) return {BlockKind::Select, BoundaryAction::Close};
        return {};
    }
    p=start;
    if(match_word(p,"SELECT")&&match_word(p,"CASE"))return {BlockKind::Select,BoundaryAction::Open};
    p=start;
    if(match_word(p,"CASE"))return {BlockKind::Select,
        match_word(p,"ELSE")?BoundaryAction::Else:BoundaryAction::Branch};
    struct Pair { const char* open; const char* close; BlockKind kind; };
    static constexpr Pair pairs[] = {
        {"FOR", "NEXT", BlockKind::For}, {"WHILE", "WEND", BlockKind::While},
        {"DO", "LOOP", BlockKind::Do}, {"FUNCTION", "", BlockKind::Function},
        {"SUB", "", BlockKind::Sub}
    };
    for (const auto& pair : pairs) {
        p = start;
        if (match_word(p, pair.open)) return {pair.kind, BoundaryAction::Open};
        p = start;
        if (*pair.close && match_word(p, pair.close)) return {pair.kind, BoundaryAction::Close};
    }
    return {};
}

std::size_t leading_space(const char* text) {
    std::size_t n = 0;
    while (text[n]==' ' || text[n]=='\t') ++n;
    return n;
}

BlockBoundary row_boundary(const char* text) {
    const char* p=text;
    basic_lexical::skip_spaces(p);
    const char* comment=p;
    if (*p=='\'' || basic_lexical::match_word(comment,"REM")) return {};
    const char* end=p;
    bool quoted=false;
    while (*end) {
        if (*end=='"') quoted=!quoted;
        if (!quoted && (*end==':' || *end=='\'')) break;
        ++end;
    }
    // Auto-indent complete rows only. Colon rows keep the existing indent.
    if (*end==':') return {};
    return classify_boundary(p,end);
}

bool position_before(
    EditorVisualPosition left,
    EditorVisualPosition right
) {
    return left.line < right.line ||
        (left.line == right.line && left.subrow < right.subrow);
}

} // namespace

EditorModel::EditorModel(
    EditorDocument& document,
    EditorHistory* history
) : document_(document), history_(history) {}

bool EditorModel::fail(const char* message) {
    error_ = message ? message : "EDITOR ERROR";
    return false;
}

void EditorModel::configure_viewport(
    std::size_t visible_lines,
    std::size_t visible_body_columns
) {
    visible_lines_ = visible_lines ? visible_lines : 1;
    visible_body_columns_ = visible_body_columns ? visible_body_columns : 1;
    preferred_visual_column_ = std::min(
        preferred_visual_column_, visible_body_columns_ - 1);
    ensure_visual_cursor_visible();
}

bool EditorModel::begin() {
    for(auto& entry:row_layouts_) entry.valid=false;
    index_ = 0;
    number_ = 0;
    length_ = 0;
    cursor_ = 0;
    preferred_visual_column_ = 0;
    visual_top_ = {};
    cursor_screen_row_ = 0;
    cursor_screen_row_valid_ = false;
    has_line_ = false;
    line_dirty_ = false;
    state_id_ = 0;
    saved_state_id_ = 0;
    next_state_id_ = 1;
    edit_group_ = EditGroup::None;
    history_fault_ = false;
    if (history_ready()) history_->clear();
    find_term_[0] = '\0';
    body_[0] = '\0';body_non_ascii_=false;
    error_ = "OK";
    if (document_.line_count() == 0) return true;
    return load_index(0, false);
}

bool EditorModel::read_visible_line(
    std::size_t index,
    std::int32_t& number,
    char* body,
    std::size_t capacity,
    std::size_t& length
) const {
    const char* source = nullptr;
    if (!line_view(index, number, source, length)) return false;
    if (!body || !source || capacity <= length) return false;
    std::memcpy(body, source, length + 1);
    return true;
}

bool EditorModel::line_view(
    std::size_t index,
    std::int32_t& number,
    const char*& body,
    std::size_t& length
) const {
    if (index == index_ && has_line_) {
        number = number_;
        body = body_;
        length = length_;
        return true;
    }
    editor_perf::body_read();
    return document_.read_line(index, number, body, length);
}

bool EditorModel::load_index(
    std::size_t index,
    bool preserve_visual_column,
    bool synchronize_viewport
) {
    if(has_line_) remember_layout(index_,body_,length_);
    if (index >= document_.line_count()) return fail("BAD LINE INDEX");
    std::int32_t number = 0;
    std::size_t length = 0;
    const char* source = nullptr;
    editor_perf::body_read();
    if (!document_.read_line(index, number, source, length)) {
        return fail(document_.error());
    }
    if (length >= sizeof(body_)) return fail("SD LINE TOO LONG");
    std::memcpy(body_, source, length + 1);
    body_non_ascii_=utf8::has_non_ascii(body_,length);
    index_ = index;
    number_ = number;
    length_ = length;
    remember_layout(index_,body_,length_);
    has_line_ = true;
    line_dirty_ = false;
    if (preserve_visual_column) {
        cursor_ = cursor_for_visual_row(0, preferred_visual_column_);
    } else {
        cursor_ = 0;
        preferred_visual_column_ = 0;
    }
    if (synchronize_viewport) ensure_visual_cursor_visible();
    error_ = "OK";
    return true;
}

std::size_t EditorModel::visual_row_count(std::size_t index) const {
    if(index==index_ && has_line_) {
        if(!body_non_ascii_) return std::max<std::size_t>(1,(length_+visible_body_columns_-1)/visible_body_columns_);
        return utf8::visual_cursor(body_,length_,length_,visible_body_columns_,screen_mode_).row+1;
    }
    std::int32_t number=0;std::size_t length=0;
    editor_perf::metadata_read();
    if(!document_.line_metadata(index,number,length)) return 1;
    for(const auto& entry:row_layouts_)
        if(entry.valid && entry.index==index && entry.length==length && entry.width==visible_body_columns_ && entry.mode==screen_mode_) return entry.rows;
    const char* text=nullptr;
    if(!line_view(index,number,text,length)) return 1;
    remember_layout(index,text,length);
    return utf8::visual_cursor(text,length,length,visible_body_columns_,screen_mode_).row+1;
}

void EditorModel::remember_layout(std::size_t index,const char* text,std::size_t length) const {
    auto& entry=row_layouts_[index%32];
    entry={index,length,visible_body_columns_,
        utf8::visual_cursor(text,length,length,visible_body_columns_,screen_mode_).row+1,screen_mode_,true};
}

EditorVisualPosition EditorModel::current_visual_position() const {
    if(!has_line_) return {};
    if(!body_non_ascii_) {
        if(cursor_==length_ && length_ && length_%visible_body_columns_==0)
            return {index_,length_/visible_body_columns_-1};
        return {index_,cursor_/visible_body_columns_};
    }
    return {index_,utf8::visual_cursor(body_,length_,cursor_,visible_body_columns_,screen_mode_).row};
}

std::size_t EditorModel::cursor_visual_column() const {
    if(!has_line_) return 0;
    if(!body_non_ascii_) {
        if(cursor_==length_ && length_ && length_%visible_body_columns_==0)
            return visible_body_columns_-1;
        return cursor_%visible_body_columns_;
    }
    return utf8::visual_cursor(body_,length_,cursor_,visible_body_columns_,screen_mode_).column;
}

bool EditorModel::next_visual_position(
    EditorVisualPosition& position
) const {
    const std::size_t count = document_.line_count();
    if (position.line >= count) return false;
    const std::size_t rows = visual_row_count(position.line);
    if (position.subrow + 1 < rows) {
        ++position.subrow;
        return true;
    }
    if (position.line + 1 >= count) return false;
    ++position.line;
    position.subrow = 0;
    return true;
}

bool EditorModel::previous_visual_position(
    EditorVisualPosition& position
) const {
    if (position.line >= document_.line_count()) return false;
    if (position.subrow != 0) {
        --position.subrow;
        return true;
    }
    if (position.line == 0) return false;
    --position.line;
    position.subrow = visual_row_count(position.line) - 1;
    return true;
}

bool EditorModel::visual_screen_row(
    EditorVisualPosition position,
    std::size_t& screen_row
) const {
    editor_perf::viewport_scan();
    if (position_before(position, visual_top_)) return false;
    EditorVisualPosition scan = visual_top_;
    for (std::size_t row = 0; row < visible_lines_; ++row) {
        if (scan.line == position.line && scan.subrow == position.subrow) {
            screen_row = row;
            return true;
        }
        if (!next_visual_position(scan)) break;
    }
    return false;
}

std::size_t EditorModel::cursor_for_visual_row(
    std::size_t subrow,
    std::size_t visual_column
) const {
    return utf8::visual_offset(body_,length_,subrow,visual_column,visible_body_columns_,screen_mode_);
}

void EditorModel::normalize_visual_top() {
    const std::size_t count = document_.line_count();
    if (!has_line_ || count == 0) {
        visual_top_ = {};
        cursor_screen_row_ = 0;
        cursor_screen_row_valid_ = false;
        return;
    }
    if (visual_top_.line >= count) visual_top_.line = count - 1;
    const std::size_t rows = visual_row_count(visual_top_.line);
    if (visual_top_.subrow >= rows) visual_top_.subrow = rows - 1;
}

void EditorModel::ensure_visual_cursor_visible() {
    normalize_visual_top();
    if (!has_line_) return;
    const EditorVisualPosition current = current_visual_position();
    if (position_before(current, visual_top_)) {
        visual_top_ = current;
        cursor_screen_row_ = 0;
        cursor_screen_row_valid_ = true;
        return;
    }
    std::size_t row = 0;
    if (visual_screen_row(current, row)) {
        cursor_screen_row_ = row;
        cursor_screen_row_valid_ = true;
        return;
    }
    visual_top_ = current;
    cursor_screen_row_ = 0;
    for (std::size_t i = 1; i < visible_lines_; ++i) {
        if (!previous_visual_position(visual_top_)) break;
        ++cursor_screen_row_;
    }
    cursor_screen_row_valid_ = true;
}

void EditorModel::update_navigation_view(
    EditorVisualPosition previous,
    EditorVisualPosition current
) {
    if (!cursor_screen_row_valid_) {
        ensure_visual_cursor_visible();
        return;
    }
    if (previous.line == current.line &&
        previous.subrow == current.subrow) return;

    if (position_before(current, previous)) {
        if (cursor_screen_row_ != 0) {
            --cursor_screen_row_;
        } else {
            visual_top_ = current;
        }
        return;
    }

    if (cursor_screen_row_ + 1 < visible_lines_) {
        ++cursor_screen_row_;
        return;
    }
    EditorVisualPosition next_top = visual_top_;
    if (next_visual_position(next_top)) visual_top_ = next_top;
    cursor_screen_row_ = visible_lines_ - 1;
}

bool EditorModel::move_left() {
    history_boundary();
    if (!has_line_ || cursor_ == 0) return false;
    const EditorVisualPosition previous = current_visual_position();
    cursor_ = body_non_ascii_ ? utf8::previous(body_,length_,cursor_) : cursor_-1;
    preferred_visual_column_ = cursor_visual_column();
    update_navigation_view(previous, current_visual_position());
    return true;
}

bool EditorModel::move_right() {
    history_boundary();
    if (!has_line_ || cursor_ >= length_) return false;
    const EditorVisualPosition previous = current_visual_position();
    cursor_ = body_non_ascii_ ? utf8::next(body_,length_,cursor_) : cursor_+1;
    preferred_visual_column_ = cursor_visual_column();
    update_navigation_view(previous, current_visual_position());
    return true;
}

bool EditorModel::move_home() {
    history_boundary();
    if (!has_line_) return false;
    cursor_ = preferred_visual_column_ = 0;
    ensure_visual_cursor_visible();
    return true;
}

bool EditorModel::move_end() {
    history_boundary();
    if (!has_line_) return false;
    cursor_ = length_;
    preferred_visual_column_ = cursor_visual_column();
    ensure_visual_cursor_visible();
    return true;
}

bool EditorModel::move_to_visual(
    EditorVisualPosition position,
    bool incremental_navigation
) {
    if (!has_line_) return false;
    const EditorVisualPosition previous = current_visual_position();
    const std::size_t desired_column = preferred_visual_column_;
    if (position.line != index_) {
        if (!commit()) return false;
        if (!load_index(position.line, false, false)) return false;
    }
    preferred_visual_column_ = desired_column;
    cursor_ = cursor_for_visual_row(
        position.subrow, preferred_visual_column_);
    if (incremental_navigation) {
        update_navigation_view(previous, current_visual_position());
    } else {
        ensure_visual_cursor_visible();
    }
    error_ = "OK";
    return true;
}

bool EditorModel::move_vertical(int direction, std::size_t rows) {
    history_boundary();
    if (!has_line_ || rows == 0) return false;
    const bool incremental_navigation = rows == 1;
    EditorVisualPosition target = current_visual_position();
    bool moved = false;
    while (rows-- != 0) {
        const bool step = direction < 0
            ? previous_visual_position(target)
            : next_visual_position(target);
        if (!step) break;
        moved = true;
    }
    return moved && move_to_visual(target, incremental_navigation);
}

bool EditorModel::move_up() {
    return move_vertical(-1, 1);
}

bool EditorModel::move_down() {
    return move_vertical(1, 1);
}

bool EditorModel::page_up() {
    return move_page(-1);
}

bool EditorModel::page_down() {
    return move_page(1);
}

bool EditorModel::move_page(int direction) {
    history_boundary();
    if (!has_line_ || direction == 0) return false;

    const EditorVisualPosition current = current_visual_position();
    std::size_t screen_row = 0;
    if (!visual_screen_row(current, screen_row)) screen_row = 0;

    EditorVisualPosition new_top = visual_top_;
    bool shifted = false;
    for (std::size_t i = 0; i < visible_lines_; ++i) {
        const bool step = direction < 0
            ? previous_visual_position(new_top)
            : next_visual_position(new_top);
        if (!step) break;
        shifted = true;
    }
    if (!shifted) return false;

    EditorVisualPosition target = new_top;
    for (std::size_t i = 0; i < screen_row; ++i) {
        if (!next_visual_position(target)) break;
    }

    if (!move_to_visual(target, false)) return false;
    // Page movement scrolls the document while keeping the cursor on the same
    // screen row whenever enough document rows remain.
    visual_top_ = new_top;
    ensure_visual_cursor_visible();
    return true;
}

bool EditorModel::insert_char(char value) {
    if(value<32 || value>126) return false;
    return insert_text(&value,1);
}

bool EditorModel::insert_text(const char* text, std::size_t size) {
    return insert_text_impl(text, size, false);
}

bool EditorModel::insert_text_atomic(const char* text, std::size_t size) {
    return insert_text_impl(text, size, true);
}

bool EditorModel::insert_text_impl(const char* text, std::size_t size, bool atomic) {
    if(!has_line_) return fail("PROGRAM EMPTY - INSERT LINE FIRST");
    if(!text || !size || !utf8::valid(text,size)) return fail("INVALID UTF-8 INPUT");
    for(std::size_t i=0;i<size;++i)
        if(static_cast<unsigned char>(text[i])<32 || text[i]==127) return fail("INVALID TEXT INPUT");
    if(size>document_.max_body_length()-length_) return fail(document_.max_body_length()<2047
        ? "LINE TOO LONG FOR RAM PROGRAM STORAGE" : "SD LINE TOO LONG");
    // Failure above leaves history grouping and every source byte untouched.
    if(atomic) history_boundary();
    const bool new_group=!history_group_matches(EditGroup::Insert);
    if(new_group) capture_current(history_snapshot_);
    std::memmove(body_+cursor_+size,body_+cursor_,length_-cursor_+1);
    std::memcpy(body_+cursor_,text,size);cursor_+=size;length_+=size;
    body_non_ascii_=body_non_ascii_ || utf8::has_non_ascii(text,size);
    preferred_visual_column_=cursor_visual_column();line_dirty_=true;
    if(new_group) record_edit(history_snapshot_,EditGroup::Insert);
    else edit_group_cursor_=cursor_;
    if(atomic) history_boundary();
    ensure_visual_cursor_visible();error_="OK";return true;
}

bool EditorModel::insert_tab() {
    if (!has_line_) return fail("PROGRAM EMPTY - INSERT LINE FIRST");
    constexpr std::size_t kTabWidth = 4;
    const std::size_t spaces = kTabWidth - utf8::display_columns(body_,cursor_,screen_mode_) % kTabWidth;
    if (length_ + spaces > document_.max_body_length()) {
        return fail(document_.max_body_length() < 2047
            ? "LINE TOO LONG FOR RAM PROGRAM STORAGE"
            : "SD LINE TOO LONG");
    }
    // Tab is one edit, independent of adjacent typing and other Tab presses.
    history_boundary();
    capture_current(history_snapshot_);
    std::memmove(body_ + cursor_ + spaces, body_ + cursor_, length_ - cursor_ + 1);
    std::memset(body_ + cursor_, ' ', spaces);
    cursor_ += spaces;
    length_ += spaces;
    preferred_visual_column_ = cursor_visual_column();
    line_dirty_ = true;
    record_edit(history_snapshot_, EditGroup::None);
    ensure_visual_cursor_visible();
    error_ = "OK";
    return true;
}

bool EditorModel::outdent() {
    if (!structured() || !has_line_) return fail("STRUCTURED ROW REQUIRED");
    std::size_t spaces = 0;
    while (spaces < 4 && spaces < length_ && body_[spaces] == ' ') ++spaces;
    if (!spaces) { error_ = "OK"; return true; }
    history_boundary();
    capture_current(history_snapshot_);
    std::memmove(body_, body_ + spaces, length_ - spaces + 1);
    length_ -= spaces;
    cursor_ = cursor_ > spaces ? cursor_ - spaces : 0;
    preferred_visual_column_ = cursor_visual_column();
    line_dirty_ = true;
    record_edit(history_snapshot_, EditGroup::None);
    ensure_visual_cursor_visible();
    error_ = "OK";
    return true;
}

bool EditorModel::matching_block() {
    if (!structured() || !has_line_) return fail("STRUCTURED ROW REQUIRED");
    // Compiler permits 16 each of IF/FOR/WHILE/DO/SELECT plus one FUNCTION. A
    // small transient stack stores row IDs only, never a copy of the source.
    struct OpenBlock { std::size_t row; BlockKind kind; bool seen_else; };
    OpenBlock stack[81] = {};
    std::size_t depth = 0;
    const std::size_t no_row = document_.line_count();
    std::size_t target = no_row;
    unsigned current_boundaries = 0;
    for (std::size_t row = 0; row < document_.line_count(); ++row) {
        std::int32_t number = 0;
        const char* text = nullptr;
        std::size_t length = 0;
        // line_view uses the uncommitted working row at the current index.
        if (!line_view(row, number, text, length)) return fail(document_.error());
        const char* statement = text;
        while (*statement) {
            basic_lexical::skip_spaces(statement);
            const char* comment = statement;
            if (*statement == '\'' || basic_lexical::match_word(comment, "REM")) break;
            const char* end = statement;
            bool quoted = false;
            while (*end) {
                if (*end == '"') quoted = !quoted;
                if (!quoted && (*end == ':' || *end == '\'')) break;
                ++end;
            }
            const auto boundary = classify_boundary(statement, end);
            if (boundary.action != BoundaryAction::None) {
                if (row == index_) ++current_boundaries;
                if (boundary.action == BoundaryAction::Open) {
                    if (depth == 81 || (boundary.kind == BlockKind::Function && depth != 0))
                        return fail("STRUCTURE ERROR");
                    stack[depth++] = {row, boundary.kind, false};
                } else {
                    if (depth == 0 || stack[depth - 1].kind != boundary.kind)
                        return fail("STRUCTURE ERROR");
                    auto& opening = stack[depth - 1];
                    if (boundary.action == BoundaryAction::Close) {
                        if (opening.row == index_) target = row;
                        if (row == index_) target = opening.row;
                        --depth;
                    } else {
                        if (opening.seen_else) return fail("STRUCTURE ERROR");
                        if (boundary.action == BoundaryAction::Else) opening.seen_else = true;
                        if (row == index_) target = opening.row;
                    }
                }
            }
            if (*end != ':') break;
            statement = end + 1;
        }
    }
    if (depth) return fail("STRUCTURE ERROR");
    if (current_boundaries != 1 || target == no_row) return fail("NO MATCHING BLOCK");
    // Publish pending edits only after a successful match, exactly like Goto.
    if (!commit()) return false;
    history_boundary();
    preferred_visual_column_ = 0;
    return load_index(target, true);
}

bool EditorModel::backspace() {
    if (!has_line_) return false;
    if (cursor_ == 0) return join_line(true);
    const bool new_group = !history_group_matches(EditGroup::Backspace);
    if (new_group) capture_current(history_snapshot_);
    const auto before=body_non_ascii_ ? utf8::previous(body_,length_,cursor_) : cursor_-1;
    std::memmove(body_+before,body_+cursor_,length_-cursor_+1);
    length_-=cursor_-before;cursor_=before;
    body_non_ascii_=utf8::has_non_ascii(body_,length_);
    preferred_visual_column_ = cursor_visual_column();
    line_dirty_ = true;
    if (new_group) record_edit(history_snapshot_, EditGroup::Backspace);
    else edit_group_cursor_ = cursor_;
    ensure_visual_cursor_visible();
    error_ = "OK";
    return true;
}

bool EditorModel::delete_char() {
    if (!has_line_) return false;
    if (cursor_ >= length_) return join_line(false);
    const bool new_group = !history_group_matches(EditGroup::Delete);
    if (new_group) capture_current(history_snapshot_);
    const auto after=body_non_ascii_ ? utf8::next(body_,length_,cursor_) : cursor_+1;
    std::memmove(body_+cursor_,body_+after,length_-after+1);
    length_-=after-cursor_;
    body_non_ascii_=utf8::has_non_ascii(body_,length_);
    preferred_visual_column_ = cursor_visual_column();
    line_dirty_ = true;
    if (new_group) record_edit(history_snapshot_, EditGroup::Delete);
    else edit_group_cursor_ = cursor_;
    ensure_visual_cursor_visible();
    error_ = "OK";
    return true;
}


bool EditorModel::capture_other(std::int32_t number, EditorHistorySnapshot& snapshot) {
    snapshot.pair = true;
    snapshot.other_number = number;
    snapshot.other_length = 0;
    snapshot.other_existed = false;
    snapshot.other_body[0] = '\0';
    snapshot.focus_number = number_;
    snapshot.focus_cursor = static_cast<std::uint16_t>(cursor_);
    std::size_t at = 0;
    bool exact = false;
    if (!locate_line(number, at, exact)) return false;
    if (!exact) return true;
    const char* body = nullptr;
    std::size_t length = 0;
    std::int32_t found = 0;
    if (!line_view(at, found, body, length)) return fail(document_.error());
    if (length >= sizeof(snapshot.other_body)) return fail("LINE TOO LONG");
    snapshot.other_existed = true;
    snapshot.other_length = static_cast<std::uint16_t>(length);
    std::memcpy(snapshot.other_body, body, length + 1u);
    return true;
}

bool EditorModel::split_line(std::int32_t new_number) {
    history_boundary();
    if(structured()) {
        if(!has_line_)return insert_line(0);
        if(cursor_==0) { const char* rows[]={"",body_};
            return structured_replace(index_,1,rows,2,index_,0); }
        using Buffer=std::unique_ptr<char,decltype(&std::free)>;
        Buffer left(static_cast<char*>(std::malloc(kWorkingCapacity)),&std::free);
        if(!left)return fail("OUT OF MEMORY");
        std::memcpy(left.get(),body_,cursor_);left.get()[cursor_]=0;
        if (cursor_ == length_) {
            const auto boundary = row_boundary(left.get());
            auto indent = leading_space(left.get());
            if (line_dirty_ && (boundary.action == BoundaryAction::Close ||
                boundary.action == BoundaryAction::Branch || boundary.action == BoundaryAction::Else)) {
                std::size_t aligned=0;
                if (matching_indent(left.get(), aligned)) {
                    const auto tail=length_-indent;
                    if (aligned+tail > document_.max_body_length()) return fail("LINE TOO LONG");
                    std::memmove(left.get()+aligned,left.get()+indent,tail+1);
                    std::memset(left.get(),' ',aligned);
                    indent=aligned;
                }
            }
            if (boundary.action == BoundaryAction::Open || boundary.action == BoundaryAction::Branch ||
                boundary.action == BoundaryAction::Else) indent+=4;
            if (indent > document_.max_body_length()) return fail("LINE TOO LONG");
            Buffer right(static_cast<char*>(std::malloc(indent+1)),&std::free);
            if (!right) return fail("OUT OF MEMORY");
            std::memset(right.get(),' ',indent);right.get()[indent]=0;
            const char* rows[]={left.get(),right.get()};
            return structured_replace(index_,1,rows,2,index_+1,indent);
        }
        const char* rows[]={left.get(),body_+cursor_};
        return structured_replace(index_,1,rows,2,index_+1,0);
    }
    if (!has_line_) return fail("PROGRAM EMPTY - INSERT LINE FIRST");
    if (new_number < 0) return fail("BAD LINE NUMBER");

    const bool insert_before = cursor_ == 0;
    if (insert_before) {
        if (new_number >= number_) {
            return fail("NEW NUMBER MUST PRECEDE CURRENT LINE");
        }
        if (index_ != 0) {
            std::int32_t previous = 0;
            std::size_t previous_length = 0;
            if (!document_.line_metadata(
                    index_ - 1u, previous, previous_length)) {
                return fail(document_.error());
            }
            if (new_number <= previous) {
                return fail("NUMBER MUST FOLLOW PREVIOUS LINE");
            }
        }
    } else {
        if (new_number <= number_) {
            return fail("NEW NUMBER MUST FOLLOW CURRENT LINE");
        }
        if (index_ + 1u < document_.line_count()) {
            std::int32_t next = 0;
            std::size_t next_length = 0;
            if (!document_.line_metadata(
                    index_ + 1u, next, next_length)) {
                return fail(document_.error());
            }
            if (new_number >= next) {
                return fail("NUMBER MUST BE BEFORE NEXT LINE");
            }
        }
    }

    capture_current(history_snapshot_);
    if (!capture_other(new_number, history_snapshot_)) return false;
    if (history_snapshot_.other_existed) return fail("LINE ALREADY EXISTS");

    if (insert_before) {
        // Keep the current numbered line and its exact body. Publish one new
        // empty line before it and focus that line so source can be typed
        // immediately. The pair transaction makes failure non-destructive.
        if (!document_.replace_line_pair(
                number_, body_, new_number, "")) {
            return fail(document_.error());
        }
        body_[0] = '\0';body_non_ascii_=false;
        length_ = 0;
        number_ = new_number;
        // The new line occupies the old index; the existing line shifts down.
    } else {
        using Buffer = std::unique_ptr<char, decltype(&std::free)>;
        Buffer first(
            static_cast<char*>(std::malloc(kWorkingCapacity)), &std::free);
        if (!first) return fail("OUT OF MEMORY");
        std::memcpy(first.get(), body_, cursor_);
        first.get()[cursor_] = '\0';
        const std::size_t tail_length = length_ - cursor_;
        if (!document_.replace_line_pair(
                number_, first.get(), new_number, body_ + cursor_)) {
            return fail(document_.error());
        }
        std::memmove(body_, body_ + cursor_, tail_length + 1u);
        length_ = tail_length;
        number_ = new_number;
        ++index_;
    }

    body_non_ascii_=utf8::has_non_ascii(body_,length_);
    cursor_ = preferred_visual_column_ = 0;
    line_dirty_ = false;
    record_edit(history_snapshot_, EditGroup::None);
    ensure_visual_cursor_visible();
    error_ = "OK";
    return true;
}

bool EditorModel::matching_indent(const char* current, std::size_t& indent) const {
    const auto wanted=row_boundary(current);
    struct Entry { BlockKind kind; std::size_t indent; };
    Entry stack[81] = {};
    std::size_t depth=0;
    // Only Enter on newly typed boundaries scans preceding source. Nothing is
    // rewritten when a file is opened, navigated, saved, or split mid-line.
    for (std::size_t row=0; row<index_; ++row) {
        std::int32_t number=0;const char* text=nullptr;std::size_t length=0;
        if (!line_view(row,number,text,length)) return false;
        const auto space=leading_space(text);
        const char* statement=text;
        while (*statement) {
            basic_lexical::skip_spaces(statement);
            const char* comment=statement;
            if (*statement=='\'' || basic_lexical::match_word(comment,"REM")) break;
            const char* end=statement;bool quoted=false;
            while (*end) {
                if (*end=='"') quoted=!quoted;
                if (!quoted && (*end==':' || *end=='\'')) break;
                ++end;
            }
            const auto boundary=classify_boundary(statement,end);
            if (boundary.action==BoundaryAction::Open) {
                if (depth==81) return false;
                stack[depth++]={boundary.kind,space};
            } else if (boundary.action!=BoundaryAction::None) {
                if (!depth || stack[depth-1].kind!=boundary.kind) return false;
                if (boundary.action==BoundaryAction::Close) --depth;
            }
            if (*end!=':') break;
            statement=end+1;
        }
    }
    if (!depth || stack[depth-1].kind!=wanted.kind) return false;
    indent=stack[depth-1].indent;
    if (wanted.kind==BlockKind::Select && wanted.action!=BoundaryAction::Close) indent+=4;
    return true;
}

bool EditorModel::join_line(bool previous) {
    history_boundary();
    error_ = "OK";
    if (!has_line_ || (previous ? index_ == 0 : index_ + 1u >= document_.line_count()))
        return false;
    const std::size_t other_index = previous ? index_ - 1u : index_ + 1u;
    std::int32_t other_number = 0;
    std::size_t other_length = 0;
    if (!document_.line_metadata(other_index, other_number, other_length))
        return fail(document_.error());
    const std::size_t limit = std::min(document_.max_body_length(), kWorkingCapacity - 1u);
    if (length_ > limit || other_length > limit - length_)
        return fail("JOIN TOO LONG - BOTH LINES KEPT");
    capture_current(history_snapshot_);
    if (!capture_other(other_number, history_snapshot_)) return false;
    using Buffer = std::unique_ptr<char, decltype(&std::free)>;
    Buffer combined(static_cast<char*>(std::malloc(kWorkingCapacity)), &std::free);
    if (!combined) return fail("OUT OF MEMORY");
    const std::size_t seam = previous ? other_length : length_;
    const char* left = previous ? history_snapshot_.other_body : body_;
    const char* right = previous ? body_ : history_snapshot_.other_body;
    std::memcpy(combined.get(), left, seam);
    std::memcpy(combined.get() + seam, right, length_ + other_length - seam + 1u);
    if(structured()) {
        const char* rows[]={combined.get()};
        return structured_replace(previous?index_-1:index_,2,rows,1,
                                  previous?index_-1:index_,seam);
    }
    const std::int32_t kept = previous ? other_number : number_;
    const std::int32_t removed = previous ? number_ : other_number;
    if (!document_.replace_line_pair(kept, combined.get(), removed, nullptr))
        return fail(document_.error());
    length_ += other_length;
    std::memcpy(body_, combined.get(), length_ + 1u);
    if (previous) --index_;
    number_ = kept;
    cursor_ = utf8::boundary(body_,length_,seam);
    body_non_ascii_=utf8::has_non_ascii(body_,length_);
    preferred_visual_column_ = cursor_visual_column();
    line_dirty_ = false;
    record_edit(history_snapshot_, EditGroup::None);
    ensure_visual_cursor_visible();
    error_ = "OK";
    return true;
}

bool EditorModel::commit() {
    if (!line_dirty_) return true;
    if (!document_.set_line(number_, body_)) return fail(document_.error());
    line_dirty_ = false;
    error_ = "OK";
    return true;
}

void EditorModel::history_boundary() {
    edit_group_ = EditGroup::None;
}

bool EditorModel::history_group_matches(EditGroup group) const {
    return edit_group_ == group && has_line_ &&
        edit_group_line_ == number_ && edit_group_cursor_ == cursor_;
}

void EditorModel::capture_current(EditorHistorySnapshot& snapshot) const {
    snapshot = {};
    snapshot.state_id = state_id_;
    snapshot.line_number = number_;
    snapshot.line_index = static_cast<std::uint32_t>(index_);
    snapshot.length = static_cast<std::uint16_t>(length_);
    snapshot.cursor = static_cast<std::uint16_t>(
        std::min(cursor_, length_));
    snapshot.existed = has_line_;
    if (has_line_) std::memcpy(snapshot.body, body_, length_ + 1);
}

bool EditorModel::capture_line(
    std::int32_t line_number,
    EditorHistorySnapshot& snapshot
) {
    snapshot = {};
    snapshot.state_id = state_id_;
    snapshot.line_number = line_number;
    const std::size_t count = document_.line_count();
    for (std::size_t i = 0; i < count; ++i) {
        std::int32_t number = 0;
        std::size_t length = 0;
        const char* source = nullptr;
        editor_perf::body_read();
        if (!document_.read_line(i, number, source, length)) {
            return fail(document_.error());
        }
        if (number < line_number) continue;
        snapshot.line_index = static_cast<std::uint32_t>(i);
        if (number != line_number) return true;
        if (length >= sizeof(snapshot.body)) return fail("SD LINE TOO LONG");
        snapshot.existed = true;
        snapshot.length = static_cast<std::uint16_t>(length);
        snapshot.cursor = static_cast<std::uint16_t>(
            has_line_ && number_ == line_number
                ? std::min(cursor_, length) : 0);
        std::memcpy(snapshot.body, source, length + 1);
        return true;
    }
    snapshot.line_index = static_cast<std::uint32_t>(count);
    return true;
}

void EditorModel::record_edit(
    const EditorHistorySnapshot& before,
    EditGroup group
) {
    for(auto& entry:row_layouts_) entry.valid=false;
    // Allocate a new identity even after Undo. This prevents a divergent
    // edit from colliding with an older saved state at the same history depth.
    state_id_ = next_state_id_++;
    if (history_ready()) {
        history_->clear_redo();
        if (!history_->push_undo(before)) {
            history_fault_ = true;
            history_ = nullptr;
        }
    }
    edit_group_ = group;
    edit_group_line_ = number_;
    edit_group_cursor_ = cursor_;
}

bool EditorModel::restore_snapshot(
    const EditorHistorySnapshot& snapshot
) {
    for(auto& entry:row_layouts_) entry.valid=false;
    if(snapshot.row_edit) {
        const char* rows[]={snapshot.body,snapshot.other_body};
        if(!document_.replace_source_rows(snapshot.line_index,snapshot.replace_rows,
                    rows,snapshot.restore_rows))return fail(document_.error());
        if(document_.line_count()==0) {
            has_line_=false;line_dirty_=false;body_[0]=0;body_non_ascii_=false;length_=cursor_=index_=0;
            visual_top_={};cursor_screen_row_=0;cursor_screen_row_valid_=false;
            return true;
        }
        if(!load_index(std::min<std::size_t>(snapshot.focus_index,document_.line_count()-1),false))
            return false;
        cursor_=utf8::boundary(body_,length_,snapshot.focus_cursor);
        preferred_visual_column_=cursor_visual_column();ensure_visual_cursor_visible();
        return true;
    }
    if (snapshot.pair) {
        if (!document_.replace_line_pair(
                snapshot.line_number, snapshot.existed ? snapshot.body : nullptr,
                snapshot.other_number, snapshot.other_existed ? snapshot.other_body : nullptr))
            return fail(document_.error());
        std::size_t target = 0;
        bool exact = false;
        if (!locate_line(snapshot.focus_number, target, exact) || !exact)
            return fail("UNDO FOCUS LINE NOT FOUND");
        if (!load_index(target, false)) return false;
        cursor_ = utf8::boundary(body_,length_,snapshot.focus_cursor);
        preferred_visual_column_ = cursor_visual_column();
        ensure_visual_cursor_visible();
        error_ = "OK";
        return true;
    }
    std::size_t existing_index = 0;
    bool exact = false;
    if (!locate_line(snapshot.line_number, existing_index, exact)) return false;
    if (snapshot.existed) {
        if (!document_.set_line(snapshot.line_number, snapshot.body)) {
            return fail(document_.error());
        }
    } else if (exact) {
        if (!document_.erase_line(snapshot.line_number)) {
            return fail(document_.error());
        }
    }

    const std::size_t count = document_.line_count();
    if (count == 0) {
        has_line_ = false;
        line_dirty_ = false;
        body_[0] = '\0';body_non_ascii_=false;
        length_ = cursor_ = preferred_visual_column_ = 0;
        index_ = 0;
        visual_top_ = {};
        cursor_screen_row_ = 0;
        cursor_screen_row_valid_ = false;
        error_ = "OK";
        return true;
    }

    std::size_t target = std::min<std::size_t>(snapshot.line_index, count - 1);
    if (snapshot.existed) {
        if (!locate_line(snapshot.line_number, target, exact) || !exact) {
            return fail("UNDO LINE NOT FOUND");
        }
    }
    if (!load_index(target, false)) return false;
    if (snapshot.existed && number_ == snapshot.line_number) {
        cursor_ = utf8::boundary(body_,length_,snapshot.cursor);
        preferred_visual_column_ = cursor_visual_column();
        ensure_visual_cursor_visible();
    }
    error_ = "OK";
    return true;
}

bool EditorModel::apply_history(bool redo_action) {
    history_boundary();
    if (!history_ready()) return fail(history_fault_
        ? "UNDO DISABLED: PSRAM ERROR" : "UNDO REQUIRES PICOCALC PSRAM");
    if ((redo_action ? history_->redo_count() : history_->undo_count()) == 0)
        return fail(redo_action ? "NOTHING TO REDO" : "NOTHING TO UNDO");
    if (!commit()) return false;
    const bool popped = redo_action ? history_->pop_redo(history_snapshot_)
                                    : history_->pop_undo(history_snapshot_);
    if (!popped) {
        history_fault_ = true;
        history_ = nullptr;
        return fail("UNDO DISABLED: PSRAM ERROR");
    }
    auto put_back = [&]() {
        const bool ok = redo_action ? history_->push_redo(history_snapshot_)
                                   : history_->push_undo(history_snapshot_);
        if (!ok) { history_fault_ = true; history_ = nullptr; }
    };
    if(history_snapshot_.row_edit) {
        if(!capture_rows(history_snapshot_.line_index,history_snapshot_.replace_rows,history_swap_)) {
            put_back();return false;
        }
        history_swap_.replace_rows=history_snapshot_.restore_rows;
        history_swap_.restore_rows=history_snapshot_.replace_rows;
    } else if (!capture_line(history_snapshot_.line_number, history_swap_) ||
        (history_snapshot_.pair && !capture_other(history_snapshot_.other_number, history_swap_))) {
        put_back();
        return false;
    }
    // Do not move a record to the opposite stack until the source transaction
    // has succeeded. A rejected write can be retried without losing Undo.
    if (!restore_snapshot(history_snapshot_)) {
        put_back();
        return false;
    }
    const bool saved = redo_action ? history_->push_undo(history_swap_)
                                   : history_->push_redo(history_swap_);
    if (!saved) { history_fault_ = true; history_ = nullptr; }
    state_id_ = history_snapshot_.state_id;
    error_ = "OK";
    return true;
}

bool EditorModel::undo() {
    return apply_history(false);
}

bool EditorModel::redo() {
    return apply_history(true);
}

void EditorModel::mark_saved() {
    history_boundary();
    saved_state_id_ = state_id_;
}

bool EditorModel::locate_line(
    std::int32_t requested,
    std::size_t& index,
    bool& exact
) {
    const std::size_t count = document_.line_count();
    if (count == 0) {
        index = 0;
        exact = false;
        return true;
    }
    std::size_t length = 0;
    std::int32_t number = 0;
    for (std::size_t i = 0; i < count; ++i) {
        editor_perf::metadata_read();
        if (!document_.line_metadata(i, number, length)) {
            return fail(document_.error());
        }
        if (number >= requested) {
            index = i;
            exact = number == requested;
            return true;
        }
    }
    index = count - 1;
    exact = false;
    return true;
}

bool EditorModel::insert_line(std::int32_t number) {
    history_boundary();
    if(structured()) {
        if(!commit())return false;
        const char* rows[]={""};
        return structured_replace(has_line_?index_:0,0,rows,1,has_line_?index_:0,0);
    }
    if (number < 0) return fail("BAD LINE NUMBER");
    if (!commit()) return false;
    std::size_t target = 0;
    bool exact = false;
    if (!locate_line(number, target, exact)) return false;
    if (exact) return fail("LINE ALREADY EXISTS");
    history_snapshot_ = {};
    history_snapshot_.state_id = state_id_;
    history_snapshot_.line_number = number;
    history_snapshot_.line_index = static_cast<std::uint32_t>(target);
    history_snapshot_.existed = false;
    if (!document_.set_line(number, "")) return fail(document_.error());
    record_edit(history_snapshot_, EditGroup::None);
    if (!locate_line(number, target, exact) || !exact) {
        return fail("INSERTED LINE NOT FOUND");
    }
    preferred_visual_column_ = 0;
    return load_index(target, true);
}

bool EditorModel::delete_line() {
    history_boundary();
    if(structured()) {
        if(!has_line_)return false;
        if(!commit())return false;
        return structured_replace(index_,1,nullptr,0,index_,0);
    }
    if (!has_line_) return false;
    if (!commit()) return false;
    capture_current(history_snapshot_);
    const std::int32_t removed = number_;
    const std::size_t old_index = index_;
    if (!document_.erase_line(removed)) return fail(document_.error());
    record_edit(history_snapshot_, EditGroup::None);
    if (document_.line_count() == 0) {
        has_line_ = false;
        line_dirty_ = false;
        body_[0] = '\0';body_non_ascii_=false;
        length_ = cursor_ = preferred_visual_column_ = 0;
        index_ = 0;
        visual_top_ = {};
        cursor_screen_row_ = 0;
        cursor_screen_row_valid_ = false;
        error_ = "OK";
        return true;
    }
    const std::size_t next = std::min(old_index, document_.line_count() - 1);
    preferred_visual_column_ = 0;
    return load_index(next, true);
}

const char* EditorModel::find_case_insensitive(
    const char* text,
    std::size_t length,
    const char* term,
    std::size_t start
) {
    if (!text || !term || !*term || start > length) return nullptr;
    const std::size_t needle = std::strlen(term);
    if (needle > length) return nullptr;
    for (std::size_t i = start; i + needle <= length; ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle; ++j) {
            const auto a = static_cast<unsigned char>(text[i + j]);
            const auto b = static_cast<unsigned char>(term[j]);
            if (std::toupper(a) != std::toupper(b)) {
                match = false;
                break;
            }
        }
        if (match && utf8::is_boundary(text,length,i) && utf8::is_boundary(text,length,i+needle)) return text + i;
    }
    return nullptr;
}

const char* EditorModel::rfind_case_insensitive(
    const char* text,
    std::size_t length,
    const char* term,
    std::size_t end
) {
    if (!text || !term || !*term) return nullptr;
    const std::size_t needle = std::strlen(term);
    if (needle > length) return nullptr;
    const std::size_t limit = std::min(end, length);
    if (needle > limit) return nullptr;
    for (std::size_t i = limit - needle + 1; i-- != 0;) {
        bool match = true;
        for (std::size_t j = 0; j < needle; ++j) {
            const auto a = static_cast<unsigned char>(text[i + j]);
            const auto b = static_cast<unsigned char>(term[j]);
            if (std::toupper(a) != std::toupper(b)) {
                match = false;
                break;
            }
        }
        if (match && utf8::is_boundary(text,length,i) && utf8::is_boundary(text,length,i+needle)) return text + i;
    }
    return nullptr;
}

bool EditorModel::find(const char* term, bool next) {
    history_boundary();
    if (!has_line_) return fail("PROGRAM EMPTY");
    if (!commit()) return false;
    if (!next) {
        if (!term || !*term) return fail("EMPTY SEARCH");
        utf8::copy(find_term_, sizeof(find_term_), term);
    } else if (!*find_term_) {
        return fail("NO PREVIOUS SEARCH");
    }

    const std::size_t count = document_.line_count();
    for (std::size_t i = index_; i < count; ++i) {
        std::int32_t number = 0;
        std::size_t length = 0;
        const char* source = nullptr;
        editor_perf::body_read();
        if (!document_.read_line(i, number, source, length)) {
            return fail(document_.error());
        }
        const std::size_t start = i == index_
            ? (next ? utf8::next(source,length,cursor_) : cursor_)
            : 0;
        const char* match = find_case_insensitive(
            source, length, find_term_, start);
        if (!match) continue;
        const std::size_t found = static_cast<std::size_t>(match - source);
        if (!load_index(i, false)) return false;
        cursor_ = found;
        preferred_visual_column_ = cursor_visual_column();
        ensure_visual_cursor_visible();
        error_ = "OK";
        return true;
    }
    return fail("NOT FOUND");
}

bool EditorModel::find_previous() {
    history_boundary();
    if (!has_line_) return fail("PROGRAM EMPTY");
    if (!commit()) return false;
    if (!*find_term_) return fail("NO PREVIOUS SEARCH");

    for (std::size_t reverse = index_ + 1; reverse-- != 0;) {
        std::int32_t number = 0;
        std::size_t length = 0;
        const char* source = nullptr;
        editor_perf::body_read();
        if (!document_.read_line(reverse, number, source, length)) {
            return fail(document_.error());
        }
        const std::size_t end = reverse == index_
            ? std::min(cursor_, length)
            : length;
        const char* match = rfind_case_insensitive(
            source, length, find_term_, end);
        if (!match) continue;
        const std::size_t found = static_cast<std::size_t>(match - source);
        if (!load_index(reverse, false)) return false;
        cursor_ = found;
        preferred_visual_column_ = cursor_visual_column();
        ensure_visual_cursor_visible();
        error_ = "OK";
        return true;
    }
    return fail("NOT FOUND");
}

bool EditorModel::goto_line(std::int32_t requested) {
    history_boundary();
    if (!commit()) return false;
    if (document_.line_count() == 0) return fail("PROGRAM EMPTY");
    std::size_t target = 0;
    bool exact = false;
    if (!locate_line(requested, target, exact)) return false;
    preferred_visual_column_ = 0;
    return load_index(target, true);
}

bool EditorModel::capture_rows(std::size_t first,std::size_t count,EditorHistorySnapshot& snapshot) {
    snapshot={};snapshot.row_edit=true;snapshot.state_id=state_id_;
    snapshot.line_index=static_cast<std::uint32_t>(first);
    snapshot.focus_index=static_cast<std::uint32_t>(index_);
    snapshot.focus_cursor=static_cast<std::uint16_t>(cursor_);
    for(std::size_t j=0;j<count;++j) {
        const char* body=nullptr;std::size_t length=0;std::int32_t id=0;
        if(!line_view(first+j,id,body,length))return fail(document_.error());
        // History records the logical editor text, including pending typed edits.
        if(has_line_&&first+j==index_){body=body_;length=length_;}
        std::memcpy(j?snapshot.other_body:snapshot.body,body,length+1);
        if(j)snapshot.other_length=static_cast<std::uint16_t>(length);
        else snapshot.length=static_cast<std::uint16_t>(length);
    }
    return true;
}
bool EditorModel::structured_replace(std::size_t first,std::size_t remove,
    const char* const* rows,std::size_t insert,std::size_t focus,std::size_t cursor) {
    if(!capture_rows(first,remove,history_snapshot_))return false;
    history_snapshot_.replace_rows=static_cast<std::uint8_t>(insert);
    history_snapshot_.restore_rows=static_cast<std::uint8_t>(remove);
    if(!document_.replace_source_rows(first,remove,rows,insert))return fail(document_.error());
    record_edit(history_snapshot_,EditGroup::None);
    if(document_.line_count()==0) {
        has_line_=false;line_dirty_=false;body_[0]=0;body_non_ascii_=false;length_=cursor_=index_=0;
        visual_top_={};cursor_screen_row_=0;cursor_screen_row_valid_=false;
    } else {
        if(!load_index(std::min(focus,document_.line_count()-1),false))return false;
        cursor_=utf8::boundary(body_,length_,cursor);preferred_visual_column_=cursor_visual_column();
        ensure_visual_cursor_visible();
    }
    error_="OK";return true;
}
} // namespace rmb
