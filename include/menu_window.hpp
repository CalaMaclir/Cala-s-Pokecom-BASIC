#pragma once

#include <algorithm>
#include <cstdio>
#include <cstring>
#include "popup_menu.hpp"
#include "line_editor.hpp"

// A foreground-only window session. All children borrow one PSRAM snapshot;
// no framebuffer or per-layer text buffer is allocated on the main stack.
namespace rmb::menu_window {
inline constexpr popup_menu::Rect bounds{8,24,304,280};
inline constexpr int columns=48, capacity=48, visible_rows=29;
struct Row { char text[112]{}; std::uint32_t fg=0xffffff,bg=0x102030; bool selected=false; };
inline Row rows[capacity]{};
inline char title[96]{},help[128]{};
inline int first=capacity,last=-1,selected=-1,stream_row=0,stream_col=0;
inline bool dirty=false,captured=false;
inline int row_y[capacity]{};
struct Painted { char text[columns+1]{};std::uint32_t fg=0,bg=0; };
inline Painted painted[visible_rows]{};
inline popup_menu::Rect painted_rect{};
inline char painted_title[96]{},painted_help[128]{};
inline bool painted_valid=false;
inline int force_row=-1;
class Lease;
inline Lease* current=nullptr;
inline input_hotkeys::EventOwner key_owner;
inline int remapped_press=-1;

inline void restore() {
    painted_valid=false;
    if(platform::text_overlay.restore) platform::text_overlay.restore(bounds.x,bounds.y,bounds.width,bounds.height);
}
inline void release() {
    restore();
    if(captured && platform::text_overlay.release) platform::text_overlay.release();
    captured=false;
}
inline void capture() {
    if(platform::erase_input_cursor) platform::erase_input_cursor();
    platform::command_input_cursor_enabled=false;
    if(platform::terminal_console_enabled()) platform::serial_put_string_raw("\x1b[?25l");
    captured=platform::text_overlay.capture && platform::text_overlay.capture(bounds.x,bounds.y,bounds.width,bounds.height);
}
inline void reset_rows() {
    for(auto& row:rows) row={};
    for(auto& y:row_y) y=-1;
    first=capacity;last=selected=-1;stream_row=0;stream_col=0;dirty=true;
}
class Lease {
public:
    Lease* parent;
    int offset=0;
    char identity[96]{};
    bool external;
    bool home_closes;
    bool previous_cursor;
    int cursor_col,cursor_row;
    explicit Lease(bool externally_rendered=false,bool close_on_home=true)
        :parent(current),external(externally_rendered),home_closes(close_on_home),
         previous_cursor(platform::command_input_cursor_enabled),
         cursor_col(platform::cursor_column()),cursor_row(platform::cursor_row()) {
        if(!parent) capture(); else restore();
        current=this;title[0]=help[0]=0;reset_rows();
    }
    ~Lease() {
        if(!parent) release(); else restore();
        current=parent;reset_rows();title[0]=help[0]=0;
        platform::set_cursor_position(cursor_col,cursor_row);
        platform::command_input_cursor_enabled=previous_cursor;
        if(platform::terminal_console_enabled()) platform::serial_put_string_raw(previous_cursor?"\x1b[?25h":"\x1b[?25l");
    }
    Lease(const Lease&)=delete;
    Lease& operator=(const Lease&)=delete;
};
// Dedicated Files/Editor surfaces and destructive PSRAM operations must never
// run while TextOverlay owns memory. Resume captures their resulting screen.
class Suspend {
    Lease* saved_;
    bool cursor_;
public:
    Suspend():saved_(current),cursor_(platform::command_input_cursor_enabled) {
        if(saved_) {
            auto* root=saved_;while(root->parent) root=root->parent;
            release();current=nullptr;platform::command_input_cursor_enabled=root->previous_cursor;
            if(platform::terminal_console_enabled()) platform::serial_put_string_raw(root->previous_cursor?"\x1b[?25h":"\x1b[?25l");
        }
    }
    ~Suspend() {
        if(saved_) { current=saved_;capture();reset_rows();platform::command_input_cursor_enabled=cursor_; }
    }
    Suspend(const Suspend&)=delete;
    Suspend& operator=(const Suspend&)=delete;
};
inline bool active() { return current!=nullptr; }
inline void header(const char* name,const char* hint) {
    if(!current) return;
    const char* actual=name?name:"";
    if(std::strcmp(current->identity,actual)) { restore();current->offset=0; }
    std::snprintf(current->identity,sizeof(current->identity),"%s",actual);
    std::snprintf(title,sizeof(title),"%s",actual);
    std::snprintf(help,sizeof(help),"%s",hint?hint:"");
    reset_rows();
}
inline void row(int at,const char* text,std::uint32_t fg,std::uint32_t bg,bool chosen=false) {
    if(!current) { platform::draw_text_row(at,text,fg,bg);return; }
    if(at<0 || at>=capacity) return;
    auto& target=rows[at];
    std::snprintf(target.text,sizeof(target.text),"%s",text?text:"");
    target.fg=fg;target.bg=bg;target.selected=chosen;
    if(target.text[0]) { first=std::min(first,at);last=std::max(last,at); }
    if(chosen) selected=at;
    dirty=true;
}
inline void text(popup_menu::Rect rect,const char* value,std::uint32_t fg=0xffffff,std::uint32_t bg=0x102030) {
    // Pixel primitives retain both Legacy and TEXT16 console shadows.
    platform::draw_legacy_text_rect(rect.x,rect.y,rect.width,rect.height,value,fg,bg);
}
inline void fill(popup_menu::Rect rect,std::uint32_t color) {
    platform::fill_legacy_rect(rect.x,rect.y,rect.width,rect.height,color);
}
inline void flush() {
    if(!current || current->external || !dirty) return;
    dirty=false;
    const int begin=first==capacity?0:first;
    struct Line { int row; int offset; };
    Line lines[capacity*3]{};
    int count=0,chosen_line=-1;
    for(int at=begin;at<=std::max(begin,last);++at) {
        const int length=static_cast<int>(std::strlen(rows[at].text));
        if(at==selected) chosen_line=count;
        for(int offset=0;offset<std::max(1,length);offset+=columns) lines[count++]={at,offset};
    }
    const int shown=std::min(visible_rows,count);
    int& offset=current->offset;
    if(chosen_line>=0) {
        if(chosen_line<offset) offset=chosen_line;
        if(chosen_line>=offset+shown) offset=chosen_line-shown+1;
    }
    offset=std::max(0,std::min(offset,count-shown));
    const int height=std::max(104,shown*8+48);
    const popup_menu::Rect rect{8,24+(280-height)/2,304,height};
    bool full=!painted_valid || painted_rect.y!=rect.y || painted_rect.height!=rect.height;
    if(full) {
        restore();
        fill(rect,0x90b0d0);fill({rect.x+1,rect.y+1,rect.width-2,rect.height-2},0x102030);
    }
    if(full || std::strcmp(painted_title,title)) text({rect.x+6,rect.y+5,rect.width-12,8},title);
    if(full || std::strcmp(painted_help,help)) text({rect.x+6,rect.y+17,rect.width-12,8},help,0xb0c0d0);
    for(int i=0;i<shown;++i) {
        const auto& line=lines[offset+i];
        const auto& item=rows[line.row];
        if(line.offset==0) row_y[line.row]=rect.y+29+i*8;
        char value[columns+1]{};
        std::snprintf(value,sizeof(value),"%.*s",columns,item.text+line.offset);
        auto& prior=painted[i];
        if(full || line.row==force_row || std::strcmp(prior.text,value) || prior.fg!=item.fg || prior.bg!=item.bg)
            text({rect.x+6,rect.y+29+i*8,rect.width-12,8},value,item.fg,item.bg);
        std::snprintf(prior.text,sizeof(prior.text),"%s",value);prior.fg=item.fg;prior.bg=item.bg;
    }
    char footer[64];
    if(count>shown) std::snprintf(footer,sizeof(footer),"%d-%d / %d  SHIFT+UP/DN PAGE  ESC BACK",offset+1,offset+shown,count);
    else std::snprintf(footer,sizeof(footer),current->home_closes?"ESC BACK  HOME/TAB CLOSE":"ENTER OK  ESC CANCEL");
    text({rect.x+6,rect.y+height-11,rect.width-12,8},footer,0xb0c0d0);
    painted_rect=rect;painted_valid=true;force_row=-1;
    std::snprintf(painted_title,sizeof(painted_title),"%s",title);
    std::snprintf(painted_help,sizeof(painted_help),"%s",help);
}
inline int own_key(int key) {
    if(!current || key<0) return key;
    if(platform::last_key_repeat() && key==remapped_press) return -1;
    if(!platform::last_key_repeat()) remapped_press=-1;
    if(key_owner.begin(key,platform::last_key_repeat())) return -1;
    const int raw=key;
    // Tab is a Menu alias only for a foreground menu window. Text fields
    // read raw keys, and Editor/BASIC/INPUT retain their own Tab semantics.
    if(key==input_hotkeys::ControlCenter || ((key==0xd2 || key=='\t') && current->home_closes)) { remapped_press=raw;key=0xb1; }
    if(!current->external && selected<0) {
        menu_scroll::Move direction;
        if(menu_scroll::decode_move_key(key,platform::shift_held(),direction)) {
            current->offset+=direction==menu_scroll::Move::Up?-1:direction==menu_scroll::Move::Down?1:
                direction==menu_scroll::Move::PageUp?-visible_rows:visible_rows;
            dirty=true;flush();return -1;
        }
    }
    // Movement remains repeatable; every action press owns its repeats across
    // a child opening/closing, even in menus without a local EventOwner.
    if(key!=0xb5 && key!=0xb6 && key!=0xb4 && key!=0xb7 && key!=0xd6 && key!=0xd7)
        key_owner.consume(raw);
    return key;
}
inline int get_char() { flush();return own_key(platform::get_char()); }
inline int get_char_timeout(std::uint32_t ms) { flush();return own_key(platform::get_char_timeout(ms)); }
inline void sleep_millis(std::uint32_t ms) { flush();platform::sleep_millis(ms); }
inline void put_string(const char* value) {
    if(!current) { platform::put_string(value);return; }
    if(!value) return;
    // The platform's terminal gate already excludes an owned binary transfer.
    if(platform::terminal_console_enabled()) platform::serial_put_string_raw(value);
    if(stream_row==0) stream_row=last>=0?last+1:4;
    for(const char* p=value;*p;++p) {
        if(*p=='\r') continue;
        if(*p=='\n') { ++stream_row;stream_col=0;continue; }
        if(stream_row>=capacity) { stream_row=capacity-1;stream_col=0;rows[stream_row]={}; }
        if(stream_col>=columns) { ++stream_row;stream_col=0;if(stream_row>=capacity)stream_row=capacity-1; }
        auto& target=rows[stream_row];target.text[stream_col++]=*p;target.text[stream_col]=0;
        first=std::min(first,stream_row);last=std::max(last,stream_row);dirty=true;
    }
    flush();
}
inline void put_char(char c) { char value[2]{c,0};put_string(value); }
struct TextField {
    bool secret=false;
    std::size_t offset=0;
    bool serial_started=false;
    static void paint(void* context,const char* buffer,std::size_t length,std::size_t cursor) {
        auto& field=*static_cast<TextField*>(context);
        // Settings fields are English; offsets remain UTF-8 boundaries.
        if(cursor<field.offset) field.offset=cursor;
        if(cursor-field.offset>=static_cast<std::size_t>(columns-1)) field.offset=cursor-(columns-2);
        while(field.offset<length && (static_cast<unsigned char>(buffer[field.offset])&0xc0)==0x80) ++field.offset;
        char shown[112]{};
        const std::size_t size=std::min(length-field.offset,static_cast<std::size_t>(columns-1));
        if(field.secret) std::memset(shown,'*',size);
        else std::memcpy(shown,buffer+field.offset,size);
        if(platform::terminal_console_enabled()) {
            if(!field.serial_started) { platform::serial_put_string_raw("\r\n\x1b[s");field.serial_started=true; }
            platform::serial_put_string_raw("\x1b[?25h");
            platform::serial_put_string_raw("\x1b[u\x1b[K");platform::serial_put_string_raw(shown);
            char caret[24];std::snprintf(caret,sizeof(caret),"\x1b[u\x1b[%uC",static_cast<unsigned>(cursor-field.offset));
            if(cursor>field.offset) platform::serial_put_string_raw(caret);
            else platform::serial_put_string_raw("\x1b[u");
        }
        row(6,shown,0xffffff,0x203040);first=std::min(first,6);last=std::max(last,6);force_row=6;flush();
        // Paint the caret inside the window; the normal console cursor stays
        // disabled and cannot reveal a cell beneath an overlay.
        const int col=static_cast<int>(cursor-field.offset);
        if(row_y[6]>=0) fill({14+std::min(col,columns-2)*6,row_y[6]+7,5,1},0xffffff);
    }
    // LineEditor owns text/repeat semantics. Menu action filtering must not
    // swallow held printable keys or Backspace inside an editable field.
    static int key(void*) { flush();return platform::get_char(); }
    LineEditor::DialogPresentation presentation() { return {this,paint,key}; }
};
} // namespace rmb::menu_window
