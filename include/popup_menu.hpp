#pragma once

#include <cstddef>
#include <cstdint>

#include "input_hotkeys.hpp"
#include "ime_overlay.hpp"
#include "utf8.hpp"
#include <cstring>
#include "menu_scroll.hpp"
#include "platform.hpp"

namespace rmb::popup_menu {

enum class Layout { Ascii, Utf8Text16 };

struct Rect { int x=0; int y=0; int width=0; int height=0; };
struct Item {
    int id = -1;
    const char* label = nullptr;
    const char* value = nullptr;
    bool enabled = true;
    bool heading = false;
    bool indented = false;
};
struct Event { int key=-1; bool shift=false; bool repeat=false; };
enum class ResultKind { None, Action, Back, Close };
struct Result {
    ResultKind kind = ResultKind::None;
    int id = -1;
    bool consumed = false;
    bool changed = false;
};
struct Theme {
    std::uint32_t foreground = 0xffffff;
    std::uint32_t background = 0x102030;
    std::uint32_t frame = 0x90b0d0;
    std::uint32_t selected_foreground = 0xffffff;
    std::uint32_t selected_background = 0x305070;
    std::uint32_t disabled = 0x808080;
};
// Drawing is independent from menu state. A Files owner can use the same
// bounded renderer and restore its existing directory view when Close/Back is
// returned; no source, storage, font scan, or framebuffer ownership is here.
struct Painter {
    void* context = nullptr;
    void (*fill)(void*, Rect, std::uint32_t) = nullptr;
    void (*text)(void*, Rect, const char*, std::uint32_t, std::uint32_t) = nullptr;
};

class Menu {
public:
    static constexpr std::size_t max_items = 48;
    static constexpr int max_columns = 52;

    bool open(Rect rect, const char* title, const Item* items,
              std::size_t count, bool nested = false, int initial_id = -1, Layout layout=Layout::Ascii) {
        // Explicit rejection keeps owners responsible for a usable viewport
        // and avoids rendering outside their supplied rectangle.
        if (!items || !count || count > max_items || rect.x < 0 || rect.y < 0 ||
            rect.width < 24 || rect.height < (layout==Layout::Ascii?48:56) || rect.x > 320-rect.width ||
            rect.y > 320-rect.height) return false;
        rect_ = rect; title_ = title; items_ = items; count_ = count;
        nested_ = nested; open_ = true; layout_=layout;
        invalidate();
        scroll_ = {}; scroll_.selected = -1;
        for (std::size_t i=0; i<count_; ++i) {
            if (!selectable(static_cast<int>(i))) continue;
            if (scroll_.selected < 0 || items_[i].id == initial_id)
                scroll_.selected = static_cast<int>(i);
            if (items_[i].id == initial_id) break;
        }
        normalize_scroll();
        return true;
    }
    bool is_open() const { return open_; }
    void close() { open_ = false;message_[0]=0;message_dirty_=true;invalidate(); }
    void claim(Event event) { owner_.consume(event.key); }
    int selected_id() const {
        return selectable(scroll_.selected) ? items_[scroll_.selected].id : -1;
    }
    bool select_id(int id) {
        for(std::size_t i=0;i<count_;++i) if(items_[i].id==id && selectable(static_cast<int>(i))) {
            scroll_.selected=static_cast<int>(i); normalize_scroll(); return true;
        }
        return false;
    }
    int selected_index() const { return scroll_.selected; }
    int offset() const { return scroll_.offset; }
    Rect rect() const { return rect_; }
    // A candidate page replaces borrowed content in the same open window.
    // Keep frame/background pixels and refresh the title/item rows only.
    bool replace(const char* title,const Item* items,std::size_t count,int initial_id) {
        if(!open_ || !items || !count || count>max_items) return false;
        title_=title;items_=items;count_=count;scroll_={};scroll_.selected=-1;
        for(std::size_t i=0;i<count_;++i) if(selectable(static_cast<int>(i))) {
            if(scroll_.selected<0 || items_[i].id==initial_id) scroll_.selected=static_cast<int>(i);
            if(items_[i].id==initial_id) break;
        }
        normalize_scroll();return true;
    }
    // Owners that redraw the covered source explicitly invalidate the overlay.
    // Borrowed item content is also checked, so changing a value cannot leave
    // stale text behind. Cursor movement normally paints only two rows.
    void invalidate() const { rendered_ = false; }
    void set_footer(const char* text) { if(footer_!=text) { footer_=text;invalidate(); } }
    void set_message(const char* text, std::uint32_t color = 0xffffff) {
        const bool had_message=has_message();
        copy_ascii(message_,text,static_cast<int>(sizeof(message_)-1));
        message_color_=color;
        if(had_message!=has_message()) { normalize_scroll();invalidate(); }
        message_dirty_=true;
    }

    // Call even while closed so the command that dismissed this owner cannot
    // repeat into the editor or Files. Repeatable navigation stays repeatable.
    Result process(Event event) {
        if (owner_.begin(event.key, event.repeat))
            return {ResultKind::None, -1, true, false};
        if (!open_) return {};
        Result result; result.consumed = true;
        menu_scroll::Move direction{};
        if (menu_scroll::decode_move_key(event.key, event.shift, direction)) {
            result.changed = move(direction); return result;
        }
        // Activation/back/toggle repeats are owned and never activate twice.
        if (event.repeat) return result;
        owner_.consume(event.key);
        if (event.key == 0xd2 || event.key == input_hotkeys::ControlCenter) {
            close(); result.kind = ResultKind::Close;
        } else if (event.key == 0x1b || event.key == 0xb1) {
            if(nested_) open_=false;else close();
            result.kind = nested_ ? ResultKind::Back : ResultKind::Close;
        } else if (event.key == '\n' || event.key == '\r') {
            if (selectable(scroll_.selected)) {
                result.kind = ResultKind::Action; result.id = selected_id();
            }
        }
        return result;
    }

    void render(Painter painter, const Theme& theme = {}) const {
        if (!open_ || !painter.fill || !painter.text) return;
        const auto signature=content_signature();
        const bool content_changed=signature!=rendered_signature_;
        const bool full=!rendered_ ||
            painter.context!=rendered_painter_.context || painter.fill!=rendered_painter_.fill ||
            painter.text!=rendered_painter_.text || !same_theme(theme,rendered_theme_);
        char line[max_columns*4+1] = {};
        if(full) {
            painter.fill(painter.context, rect_, theme.background);
            painter.fill(painter.context, {rect_.x,rect_.y,rect_.width,1},theme.frame);
            painter.fill(painter.context, {rect_.x,rect_.y+rect_.height-1,rect_.width,1},theme.frame);
            painter.fill(painter.context, {rect_.x,rect_.y,1,rect_.height},theme.frame);
            painter.fill(painter.context, {rect_.x+rect_.width-1,rect_.y,1,rect_.height},theme.frame);
        }
        if(full || content_changed) {
            copy_ascii(line,title_,columns());
            painter.text(painter.context,{rect_.x+8,rect_.y+8,rect_.width-16,8},
                         line,theme.foreground,theme.background);
        }
        const bool all_rows=full || content_changed || rendered_offset_!=scroll_.offset;
        for (int row=0; row<visible(); ++row) {
            const int index=scroll_.offset+row;
            if(index>=static_cast<int>(count_)) {
                if(all_rows && !full) painter.text(painter.context,{rect_.x+8,rect_.y+24+row*line_height(),rect_.width-16,line_height()},
                    "",theme.foreground,theme.background);
                continue;
            }
            if(!all_rows && index!=rendered_selected_ && index!=scroll_.selected) continue;
            if(!all_rows && rendered_selected_==scroll_.selected) continue;
            const Item& item=items_[index];
            const bool selected=index==scroll_.selected && selectable(index);
            if(layout_==Layout::Utf8Text16) format_utf8_item(line,item,selected);
            else format_item(line,item,selected);
            const auto foreground=(!item.enabled&&!item.heading) ? theme.disabled :
                selected ? theme.selected_foreground : theme.foreground;
            const auto background=selected ? theme.selected_background : theme.background;
            painter.text(painter.context,{rect_.x+8,rect_.y+24+row*line_height(),rect_.width-16,line_height()},
                         line,foreground,background);
        }
        if(has_message() && (full || message_dirty_)) {
            copy_ascii(line,message_,(rect_.width-16)/6);
            painter.text(painter.context,{rect_.x+8,rect_.y+rect_.height-28,rect_.width-16,8},
                         line,message_color_,theme.background);
        }
        if(full) {
            copy_ascii(line,footer_,columns());
            painter.text(painter.context,{rect_.x+8,rect_.y+rect_.height-16,rect_.width-16,8},
                         line,theme.foreground,theme.background);
        }
        rendered_=true;rendered_signature_=signature;rendered_painter_=painter;rendered_theme_=theme;
        rendered_selected_=scroll_.selected;rendered_offset_=scroll_.offset;message_dirty_=false;
    }
    void render(const Theme& theme = {}) const {
        render({nullptr,
            [](void*,Rect r,std::uint32_t color) {
                platform::fill_legacy_rect(r.x,r.y,r.width,r.height,color);
            },
            [](void*,Rect r,const char* text,std::uint32_t fg,std::uint32_t bg) {
                if(r.height==16 && platform::text_overlay.text) platform::text_overlay.text(r.x,r.y,r.width,r.height,text,fg,bg);
                else platform::draw_legacy_text_rect(r.x,r.y,r.width,r.height,text,fg,bg);
            }},theme);
    }

private:
    Rect rect_{};
    const char* title_ = nullptr;
    const char* footer_ = "UP/DOWN ENTER ESC BACK";
    const Item* items_ = nullptr;
    std::size_t count_ = 0;
    Layout layout_=Layout::Ascii;
    bool nested_ = false;
    bool open_ = false;
    menu_scroll::State scroll_{};
    input_hotkeys::EventOwner owner_{};
    char message_[80]{};
    std::uint32_t message_color_=0xffffff;
    mutable bool rendered_=false,message_dirty_=false;
    mutable int rendered_selected_=-1,rendered_offset_=0;
    mutable std::uint32_t rendered_signature_=0;
    mutable Painter rendered_painter_{};
    mutable Theme rendered_theme_{};

    bool has_message() const { return message_[0] && rect_.height>=64 && rect_.height>=52+line_height(); }
    static bool same_theme(const Theme& a,const Theme& b) {
        return a.foreground==b.foreground && a.background==b.background && a.frame==b.frame &&
            a.selected_foreground==b.selected_foreground && a.selected_background==b.selected_background &&
            a.disabled==b.disabled;
    }
    std::uint32_t content_signature() const {
        std::uint32_t hash=2166136261u^static_cast<std::uint32_t>(count_);
        auto add=[&](const char* text) {
            for(int i=0;text && text[i] && i<max_columns*4;++i) hash=(hash^static_cast<unsigned char>(text[i]))*16777619u;
            hash=(hash^0xffu)*16777619u;
        };
        add(title_);
        for(std::size_t i=0;i<count_;++i) {
            add(items_[i].label);add(items_[i].value);
            hash=(hash^static_cast<unsigned>(items_[i].enabled | (items_[i].heading<<1) | (items_[i].indented<<2)))*16777619u;
        }
        return hash;
    }

    int columns() const {
        const int available=(rect_.width-16)/(layout_==Layout::Ascii ? 6 : 8);
        return available < max_columns ? available : max_columns;
    }
    int line_height() const { return layout_==Layout::Ascii ? 8 : 16; }
    int visible() const { return (rect_.height-(has_message()?52:40))/line_height(); }
    bool selectable(int index) const {
        return index>=0 && index<static_cast<int>(count_) &&
            items_[index].enabled && !items_[index].heading;
    }
    void normalize_scroll() {
        if (scroll_.selected < 0) { scroll_.offset=0; return; }
        menu_scroll::normalize(scroll_,static_cast<int>(count_),visible());
    }
    bool move(menu_scroll::Move direction) {
        if (scroll_.selected < 0) return false;
        const int before=scroll_.selected;
        const bool up=direction==menu_scroll::Move::Up || direction==menu_scroll::Move::PageUp;
        const bool page=direction==menu_scroll::Move::PageUp || direction==menu_scroll::Move::PageDown;
        const int step=up ? -1 : 1;
        const int steps=page ? visible() : 1;
        for (int n=0;n<steps;++n) {
            int candidate=scroll_.selected+step;
            while (candidate>=0 && candidate<static_cast<int>(count_) && !selectable(candidate))
                candidate+=step;
            if (candidate<0 || candidate>=static_cast<int>(count_)) break;
            scroll_.selected=candidate;
        }
        normalize_scroll(); return before!=scroll_.selected;
    }
    static int copy_ascii(char* out,const char* in,int capacity) {
        int count=0;
        while(in && count<capacity && in[count]) {
            const auto ch=static_cast<unsigned char>(in[count]);
            out[count]=ch>=32 && ch<127 ? static_cast<char>(ch) : '?'; ++count;
        }
        out[count]='\0'; return count;
    }
    void format_utf8_item(char* out,const Item& item,bool selected) const {
        out[0]=selected ? '>' : ' ';out[1]=' ';std::size_t bytes=2;int used=2;
        if(item.indented) for(int i=0;i<2 && used<columns();++i) { out[bytes++]=' ';++used; }
        auto append=[&](const char* text) {
            if(!text) return;
            const auto length=std::strlen(text);
            for(std::size_t at=0;at<length;) {
                const auto ch=utf8::decode(text+at,length-at);
                const auto cells=utf8::columns(ch.codepoint);
                if(used+cells>columns() || !ch.valid) break;
                std::memcpy(out+bytes,text+at,ch.bytes);bytes+=ch.bytes;used+=cells;at+=ch.bytes;
            }
        };
        append(item.label);
        if(item.value && used<columns()) { out[bytes++]=' ';++used;append(item.value); }
        out[bytes]=0;
    }
    void format_item(char* out,const Item& item,bool selected) const {
        const int width=columns();
        for(int i=0;i<width;++i) out[i]=' ';
        out[width]='\0'; out[0]=selected ? '>' : ' ';
        char value[max_columns+1]={};
        const int prefix=item.indented?4:2;
        const int value_length=copy_ascii(value,item.value,width>prefix+1?width-prefix-1:0);
        const int label_limit=width-prefix-(value_length?value_length+1:0);
        char label[max_columns+1]={};
        const int label_length=copy_ascii(label,item.label,label_limit>0?label_limit:0);
        for(int i=0;i<label_length;++i) out[i+prefix]=label[i];
        for(int i=0;i<value_length;++i) out[width-value_length+i]=value[i];
    }
};

} // namespace rmb::popup_menu
