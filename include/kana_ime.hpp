#pragma once
#include "kana_dictionary.hpp"
#include "dictionary_preferences.hpp"
#include "kana_input.hpp"
#include "input_presentation.hpp"
#include "font_service.hpp"
#include "popup_menu.hpp"
#include <cstdio>
#include <memory>
#include <new>
#include <algorithm>

namespace rmb::kana_input {
struct EventResult { bool consumed=false,commit=false,own=false; const char* notice=nullptr; };
// Shared composition/candidate controller. Owners perform atomic insertion,
// source/history changes, CFG writes and view restoration after an event.
class Controller {
public:
    Mode mode() const { return composition_.mode(); }
    void set_mode(Mode mode) { composition_.set_mode(mode); }
    void switch_mode(Mode mode) { return_to_reading();composition_.switch_mode(mode); }
    bool pending() const { return composition_.pending(); }
    void clear() { composition_.clear();selecting_=false;notice_=nullptr; }
    const char* preview() const { return selecting_ ? selected_text() : composition_.preview(); }
    std::size_t size() const { return std::strlen(preview()); }
    const char* finalized() const { return selecting_ ? selected_text() : composition_.finalized(); }
    std::size_t finalized_size() const { return std::strlen(finalized()); }
    bool append_ascii(char c) {
        const bool added=composition_.append_ascii(c);
        if(added) { selecting_=false;notice_=nullptr; }
        return added;
    }
    bool backspace() { if(selecting_) { selecting_=false;return true; } return composition_.backspace(); }
    bool selecting() const { return selecting_; }
    void return_to_reading() { selecting_=false;notice_=nullptr;if(state_) state_->menu.close(); }
    const char* notice() const { return notice_; }
    const char* original() const { return composition_.original(); }
    const char* reading() const { return composition_.reading(); }
    Form form() const { return composition_.form(); }
    std::uint32_t selected() const { return selected_; }
    std::uint32_t total() const { return state_ ? state_->page.total : 0; }
    // Only normalized F1..F5 reach forms; callers retain raw-key repeat ownership.
    EventResult process(int key,bool repeat=false,bool shift=false) {
        if(!pending()) return {};
        Form requested_form;
        if(input_presentation::form_key(key,requested_form)) {
            if(!repeat) { selecting_=false;composition_.set_form(requested_form);notice_=nullptr; }
            return {true,false,true,nullptr};
        }
        if((key>=0x86 && key<=0x89) || key==0x90) return {true,false,true,nullptr};
        if(key==' ' && (mode()==Mode::KanaKanji || selecting_)) {
            if(!repeat) {
                if(selecting_) choose(selected_+1==total()?0:selected_+1);
                else search(0);
            }
            return {true,false,true,notice_};
        }
        if(key=='\n' || key=='\r') return {true,!repeat,true,nullptr};
        if(key==0xb1 || key==0x1b || key==0x03) {
            if(!repeat) { if(selecting_) selecting_=false;else clear(); }
            return {true,false,true,nullptr};
        }
        if(key==0x08) {
            const bool was_candidate=selecting_;
            if(!was_candidate || !repeat) backspace();
            return {true,false,was_candidate,nullptr};
        }
        if(selecting_ && (key==0xb5 || key==0xb6 || key==0xd6 || key==0xd7)) {
            // The PicoCalc MCU already translates Shift+Up/Down to page
            // keys. HID/terminal inputs can instead retain arrow + Shift.
            if(shift || key==0xd6 || key==0xd7) {
                const auto first=state_->page.first;
                const auto row=selected_-first;
                const bool up=key==0xb5 || key==0xd6;
                if(up && first) {
                    if(search(first-kana_dictionary::kPageItems))
                        choose(state_->page.first+std::min<std::uint32_t>(row,state_->page.count-1));
                } else if(!up && first+state_->page.count<total()) {
                    if(search(first+kana_dictionary::kPageItems))
                        choose(state_->page.first+std::min<std::uint32_t>(row,state_->page.count-1));
                }
                return {true,false,false,notice_};
            }
            const auto r=state_->menu.process({key,false,repeat});
            if(r.changed) selected_=state_->page.first+static_cast<std::uint32_t>(state_->menu.selected_index());
            else if(key==0xb5 && selected_) choose(selected_-1);
            else if(key==0xb6 && selected_+1<total()) choose(selected_+1);
            return {true,false,false,notice_};
        }
        if(is_kana(mode()) && key>=0x21 && key<=0x7e) {
            // Retain the chosen candidate if input capacity fails, and never
            // commit it implicitly when appending to the retained reading.
            const bool ok=append_ascii(static_cast<char>(key));
            return {true,false,false,ok?nullptr:"PENDING INPUT FULL - COMMIT OR CANCEL"};
        }
        return {};
    }
    void render_candidates(popup_menu::Rect rect) {
        if(!selecting_) return;
        if(!state_->font_attempted) {
            if(fonts::snapshot().status==fonts::Status::NotLoaded) wait_notice("LOADING JAPANESE FONT");
            (void)fonts::ensure_loaded();state_->font_attempted=true;
        }
        const auto current=state_->menu.rect();
        if(current.x!=rect.x || current.y!=rect.y || current.width!=rect.width || current.height!=rect.height) rebuild(rect);
        state_->menu.set_footer("SHIFT+UP/DOWN PAGE ENTER ESC");
        if(platform::get_console_mode()!=platform::ConsoleMode::Serial) state_->menu.render();
    }
    void invalidate_candidates() { if(state_) state_->menu.invalidate(); }
    // ANSI terminals already use saved/restored cursor positions for Line
    // Editor. Owners provide that cursor scope. Full-Screen Editor uses an
    // independent save/restore pair; console configuration is unchanged.
    void render_serial() const {
        if(!selecting_ || !platform::terminal_console_enabled()) return;
        platform::serial_put_string_raw("\r\n");
        platform::serial_put_string_raw(state_->title);
        for(std::size_t i=0;i<state_->page.count;++i) {
            char label[32];
            std::snprintf(label,sizeof(label),"\r\n%c%lu ",state_->page.first+i==selected_?'>':' ',
                          static_cast<unsigned long>(state_->page.first+i+1));
            platform::serial_put_string_raw(label);platform::serial_put_string_raw(state_->page.text[i]);
        }
        platform::serial_put_string_raw("\r\nSPACE/NEXT UP/DOWN SHIFT+UP/DOWN PAGE ENTER ESC F1-F5\r\n");
    }
private:
    struct State {
        kana_dictionary::Page page{},staging{};
        popup_menu::Item items[kana_dictionary::kPageItems]{};
        popup_menu::Menu menu;
        char title[80]{};
        bool font_attempted=false;
    };
    Composition composition_;
    std::unique_ptr<State> state_;
    bool selecting_=false;
    std::uint32_t selected_=0;
    const char* notice_=nullptr;
    const char* selected_text() const { return state_->page.text[selected_-state_->page.first]; }
    static void wait_notice(const char* text) {
        if(platform::get_console_mode()!=platform::ConsoleMode::Serial) {
            platform::fill_legacy_rect(32,56,256,48,0x102030);
            platform::draw_legacy_text_rect(40,76,240,8,text,0xffffff,0x102030);
        }
        if(platform::terminal_console_enabled()) {
            platform::serial_put_string_raw("\r\n");platform::serial_put_string_raw(text);platform::serial_put_string_raw("\r\n");
        }
    }
    bool search(std::uint32_t first) {
        if(kana_dictionary::validation_required()) {
            if(!kana_dictionary::validation_wait_callback) wait_notice("VALIDATING DICTIONARY");
            invalidate_candidates();
        }
        if(!state_) state_.reset(new(std::nothrow) State);
        if(!state_) { notice_=kana_dictionary::status_text(kana_dictionary::Status::NoMemory);return false; }
        const auto status=kana_dictionary::search(composition_.reading(),first,state_->staging);
        if(status!=kana_dictionary::Status::Ready) { notice_=kana_dictionary::status_text(status);return false; }
        if(!state_->staging.count || state_->staging.count>kana_dictionary::kPageItems || state_->staging.first!=first ||
           first>=state_->staging.total || state_->staging.count>state_->staging.total-first) {
            notice_=kana_dictionary::status_text(kana_dictionary::Status::Invalid);return false;
        }
        const bool was_selecting=selecting_;
        state_->page=state_->staging;
        selected_=first;selecting_=true;notice_=nullptr;
        if(!was_selecting) state_->font_attempted=false;
        rebuild({32,56,256,176},was_selecting);return true;
    }
    void choose(std::uint32_t index) {
        if(index>=state_->page.first && index<state_->page.first+state_->page.count) {
            selected_=index;notice_=nullptr;state_->menu.select_id(static_cast<int>(index));
        } else {
            const auto first=(index/kana_dictionary::kPageItems)*kana_dictionary::kPageItems;
            if(search(first)) { selected_=index;state_->menu.select_id(static_cast<int>(index)); }
        }
    }
    void rebuild(popup_menu::Rect rect,bool retain=false) {
        auto& s=*state_;
        std::snprintf(s.title,sizeof(s.title),"CANDIDATES %lu-%lu / %lu",static_cast<unsigned long>(s.page.first+1),
                      static_cast<unsigned long>(s.page.first+s.page.count),static_cast<unsigned long>(s.page.total));
        for(std::size_t i=0;i<s.page.count;++i) s.items[i]={static_cast<int>(s.page.first+i),s.page.text[i]};
        const auto previous=s.menu.rect();
        if(retain && previous.x==rect.x && previous.y==rect.y && previous.width==rect.width && previous.height==rect.height &&
           s.menu.replace(s.title,s.items,s.page.count,static_cast<int>(selected_))) return;
        (void)s.menu.open(rect,s.title,s.items,s.page.count,false,static_cast<int>(selected_),popup_menu::Layout::Utf8Text16);
    }
};
} // namespace rmb::kana_input
