// Production LineEditor + REPL footer + LCD renderer. Only transport and
// unrelated hardware are replaced; real M CPD drives conversion candidates.
#include "../src/platform/picocalc/display.cpp"
#define CPB_PRODUCTION_DISPLAY_FIXTURE 1
#define CPB_REAL_LINE_EDITOR 1
#include "benchmark_platform.hpp"
#include "ime_dictionary_fixture.hpp"
#include "editor_preferences.hpp"
#include "kana_ime.hpp"
#include "dictionary_selection_ui.hpp"

namespace rmb::platform {
void begin_command_input() {}
void end_command_input() {}
void screen_put_char(char c) { picocalc::display::put_char(c); }
void serial_put_char_raw(char) {}
}
namespace rmb::psram { void test_set_available(bool);void test_fail_write_after(int); }
namespace {
using namespace rmb;
using namespace rmb::picocalc::display;
decltype(kana_dictionary::service.search) warm_search=nullptr;
std::vector<std::uint32_t>* attempted_pages=nullptr;
std::uint32_t pixel(int x,int y) {
    return popup_display_test::gram[text_physical_y(y)*320+x];
}
void bind_overlay() {
    platform::input_prefix_overlay={hide_input_prefix,restore_input_prefix};
    platform::erase_input_cursor=[] { set_cursor_visible(false); };
    platform::text_overlay={draw_utf8_text_rect,restore_text_overlay,capture_text_overlay,release_text_overlay};
    platform::overlay_storage={
        [](std::uint32_t bytes,std::uint32_t& address,std::uint32_t& allocated) {
            return psram::claim(psram::Client::TextOverlay,bytes,address,allocated);
        },psram::read,psram::write,[](){psram::release(psram::Client::TextOverlay);}
    };
}
}
int main() {
    using namespace rmb;using namespace rmb::picocalc::display;
    bind_overlay();ime_test_fixture::bind();
    auto repl=std::make_unique<Repl>();
    std::strcpy(repl->settings_.quick[0].filename,"FIRST.BAS");
    LineEditor::set_prompt_refresh_callback([](void* context){static_cast<Repl*>(context)->render_function_keys();},repl.get());
    runtime_screen::apply=set_screen_mode;runtime_screen::editor_active=false;
    for(auto mode:{TextScreenMode::Legacy,TextScreenMode::Text16}) {
        for(bool psram_available:{true,false}) {
            psram::test_set_available(psram_available);
            assert(runtime_screen::set(mode));
            platform::set_status_area_enabled(true);platform::set_function_key_bar_enabled(true);
            clear();set_text_color(0xffffff,0);
            set_cursor_position(0,mode==TextScreenMode::Legacy?3:0);
            for(int row=0;row<4;++row) put_string("PREVIOUS OUTPUT\r\n");
            repl->print_prompt(); // Prompt/caret lies inside the candidate viewport.
            // Graphics have no console shadow. Include sentinels both inside
            // and outside the popup, including partial first/last glyph cells.
            set_graphics_color(0x36a4c8);graphics_box(0,80,31,191,true);
            graphics_box(288,80,319,191,true);graphics_box(96,120,127,151,true);
            const auto outside_left=pixel(8,120),outside_right=pixel(310,120),inside=pixel(112,136);
            const auto old_mode=runtime_screen::current;
            editor_keys={'P','R','I','N','T',' ','"',input_hotkeys::ToggleKana,
                         't','a','b','e','r','u',' ',0xb6,0xb5,13,input_hotkeys::ToggleKana,'"',13};
            editor_key_index=0;platform::host_key_repeats.clear();platform::host_key_shifts.clear();
            bool saw_candidate=false,saw_restored=false,saw_kana_footer=false,saw_english_footer=false;
            ui_before_key=[&] {
                assert(pixel(8,120)==outside_left && pixel(310,120)==outside_right);
                assert(runtime_screen::current==old_mode && screen_mode()==old_mode);
                const std::string footer(text_shadow[39],text_columns);
                if(LineEditor::prompt_function_labels()) {
                    assert(footer.find("F1 HIRA F2 KATA")!=std::string::npos);saw_kana_footer=true;
                } else {assert(footer.find("FIRST")!=std::string::npos);saw_english_footer=true;}
                if(!platform::command_input_cursor_enabled) {
                    const int row=prefix_mask.row;
                    if(mode==TextScreenMode::Legacy) assert(std::string(text_shadow[row],7)=="       ");
                    else for(int i=0;i<7;++i)assert(text16->shadow[row][i]==' ');
                    assert(editor_key_index>=15 && editor_key_index<=17);saw_candidate=true;
                    if(psram_available) assert(psram::allocation(psram::Client::TextOverlay).active);
                } else if(saw_candidate) {
                    assert(!psram::allocation(psram::Client::TextOverlay).active);
                    if(psram_available) assert(pixel(112,136)==inside);
                    saw_restored=true;
                }
            };
            char input[96]{};
            assert(LineEditor::read(input,sizeof(input),nullptr,nullptr,
                InputPolicy::for_context(InputContext::BasicPrompt))==std::strlen("PRINT \"食べる\""));
            assert(std::string(input)=="PRINT \"食べる\"");ui_before_key=nullptr;
            assert(saw_candidate && saw_restored && saw_kana_footer && saw_english_footer);
            assert(platform::command_input_cursor_enabled && !LineEditor::prompt_function_labels());
            assert(!psram::allocation(psram::Client::TextOverlay).active);
            assert(pixel(8,120)==outside_left && pixel(310,120)==outside_right);
            assert(std::string(text_shadow[39],text_columns).find("FIRST")!=std::string::npos);
        }
    }
    // Active input lies above the popup: hide committed text + reading as
    // well as BASIC>, including refreshes and all candidate dismissal paths.
    const auto source_search=kana_dictionary::service.search;
    for(auto mode:{TextScreenMode::Legacy,TextScreenMode::Text16})
    for(bool psram_available:{true,false}) for(int dismiss:{13,0xb1,0x82}) {
        psram::test_set_available(psram_available);assert(runtime_screen::set(mode));
        clear();set_text_color(0xffffff,0);set_cursor_position(0,mode==TextScreenMode::Legacy?3:0);
        put_string("PREVIOUS OUTPUT\r\n");repl->print_prompt();
        const int prompt_row=cursor_row();
        const auto previous_pixels=popup_display_test::gram;
        const std::string initial=std::string("PRINT ")+std::string(60,'X')+"日本語";
        const auto last=utf8::visual_cursor((initial+"こう").c_str(),initial.size()+6,initial.size()+6,
            runtime_columns(),mode,false,7);
        const std::size_t extent=last.row*runtime_columns()+last.column-7;
        std::vector<std::uint32_t> pages;
        attempted_pages=&pages;warm_search=source_search;
        kana_dictionary::service.search=[](const char* reading,std::uint32_t first,kana_dictionary::Page& page) {
            attempted_pages->push_back(first);return warm_search(reading,first,page);
        };
        editor_keys={input_hotkeys::ToggleKana,'k','o','u',' ',0xd7,0xd7,0xd6,0xd6,dismiss,13,13};
        editor_key_index=0;platform::host_key_shifts.clear();platform::host_key_repeats.assign(editor_keys.size(),false);
        platform::host_key_repeats[6]=true;
        bool hidden=false,restored=false;
        ui_before_key=[&] {
            if(!platform::command_input_cursor_enabled) {
                const auto window=popup_display_test::gram;
                const auto writes=popup_display_test::spi_bytes;
                for(int i=0;i<8;++i) set_cursor_visible(false);
                assert(popup_display_test::gram==window && popup_display_test::spi_bytes==writes);
                hidden=true;
                if(mode==TextScreenMode::Legacy) {
                    for(char glyph:text_shadow[prompt_row]) assert(glyph==' ');
                } else for(auto glyph:text16->shadow[prompt_row]) assert(glyph==' ');
                for(std::size_t i=0;i<extent;++i) {
                    const auto row=prompt_row+(7+i)/runtime_columns(),col=(7+i)%runtime_columns();
                    assert((mode==TextScreenMode::Legacy?text_shadow[row][col]:text16->shadow[row][col])==' ');
                }
                const int y=mode==TextScreenMode::Legacy?prompt_row*cell_h:text16->top+prompt_row*16;
                for(int row=y;row<y+(mode==TextScreenMode::Legacy?cell_h:16);++row)
                    for(int x=0;x<width;++x) assert(pixel(x,row)==0);
            } else if(hidden) {
                restored=true;
                if(mode==TextScreenMode::Legacy) assert(std::string(text_shadow[prompt_row],7)=="BASIC> ");
                else assert(text16->shadow[prompt_row][0]=='B');
            }
            // The preceding output is outside both active input and popup.
            const int y=mode==TextScreenMode::Legacy?(prompt_row-1)*cell_h:text16->top+(prompt_row-1)*16;
            for(int row=y;row<y+(mode==TextScreenMode::Legacy?cell_h:16);++row)
                for(int x=0;x<width;++x) assert(pixel(x,row)==previous_pixels[text_physical_y(row)*width+x]);
        };
        kana_dictionary::Page first;assert(source_search("こう",0,first)==kana_dictionary::Status::Ready);
        const std::string expected=initial+(dismiss==13?first.text[0]:dismiss==0x82?"コウ":"こう");
        char input[160]{};
        assert(LineEditor::read(input,sizeof(input),nullptr,initial.c_str(),
            InputPolicy::for_context(InputContext::BasicPrompt))==expected.size());
        assert(std::string(input)==expected && hidden && restored);
        assert((pages==std::vector<std::uint32_t>{0,8,16,8,0}));
        ui_before_key=nullptr;kana_dictionary::service.search=source_search;
    }
    // Capture failure releases its region and keeps the popup functional via
    // a strictly clipped restoration, with no allocation or whole-row erase.
    psram::test_set_available(true);psram::test_fail_write_after(1);
    assert(!capture_text_overlay(32,56,256,176));
    assert(!psram::allocation(psram::Client::TextOverlay).active);
    psram::test_fail_write_after(0);
    assert(capture_text_overlay(32,56,256,176));
    const auto captured_read=platform::overlay_storage.read;
    platform::overlay_storage.read=[](std::uint32_t,void*,std::size_t){return false;};
    const auto failed_restore_left=pixel(8,120),failed_restore_right=pixel(310,120);
    fill_legacy_rect(32,56,256,176,0x203040);restore_text_overlay(32,56,256,176);
    assert(pixel(8,120)==failed_restore_left && pixel(310,120)==failed_restore_right);
    assert(psram::allocation(psram::Client::TextOverlay).active);
    release_text_overlay();assert(!psram::allocation(psram::Client::TextOverlay).active);
    platform::overlay_storage.read=captured_read;
    // A nested validation progress popup during candidate page replacement
    // borrows the existing raster capture. Success and Esc cancellation both
    // leave that capture owned by the candidate until its own dismissal.
    warm_search=kana_dictionary::service.search;
    for(bool cancel:{false,true}) {
        assert(runtime_screen::set(TextScreenMode::Text16));clear();
        set_graphics_color(0x4488cc);graphics_box(0,0,319,319,true);
        const auto background=popup_display_test::gram;
        assert(capture_text_overlay(32,56,256,176));
        kana_input::Controller composition;composition.set_mode(kana_input::Mode::KanaKanji);
        for(char c:std::string("kou")) assert(composition.append_ascii(c));
        assert(composition.process(' ').consumed && composition.selecting());
        composition.render_candidates({32,56,256,176});
        for(int i=0;i<7;++i) { composition.process(0xb6);composition.render_candidates({32,56,256,176}); }
        assert(composition.selected()==7);
        const auto original=std::string(composition.original()),reading=std::string(composition.reading());
        kana_dictionary::service.search=[](const char* text,std::uint32_t first,kana_dictionary::Page& page) {
            kana_dictionary::ChooseProgress progress;
            progress.state=kana_dictionary::ChooseState::Running;progress.phase=kana_dictionary::ChoosePhase::Hash;
            progress.completed=4096;progress.total=8486398;
            assert(kana_dictionary::validation_wait_callback);
            if(!kana_dictionary::validation_wait_callback(progress,kana_dictionary::validation_wait_context))
                return kana_dictionary::Status::Cancelled;
            return warm_search(text,first,page);
        };
        editor_keys={cancel?0xb1:-1};editor_key_index=0;
        {
            kana_dictionary::ValidationProgressUi progress_ui;
            kana_dictionary::ValidationWaitScope wait(&kana_dictionary::ValidationProgressUi::wait,&progress_ui);
            assert(composition.process(0xb6).consumed && progress_ui.shown());
        }
        assert(psram::allocation(psram::Client::TextOverlay).active);
        assert(composition.selecting() && composition.selected()==(cancel?7u:8u));
        assert(std::string(composition.original())==original && std::string(composition.reading())==reading);
        composition.invalidate_candidates();composition.render_candidates({32,56,256,176});
        assert(psram::allocation(psram::Client::TextOverlay).active);
        assert(composition.process(0x1b).consumed && !composition.selecting());
        restore_text_overlay(32,56,256,176);
        assert(psram::allocation(psram::Client::TextOverlay).active); // Restore is read-only ownership.
        release_text_overlay();assert(!psram::allocation(psram::Client::TextOverlay).active);
        assert(popup_display_test::gram==background);
        kana_dictionary::service.search=warm_search;
    }
    // Non-cell-aligned regions restore glyph fragments without spilling into
    // an unrelated source/graphics cell on either side in either text mode.
    for(auto mode:{TextScreenMode::Legacy,TextScreenMode::Text16}) {
        assert(runtime_screen::set(mode));clear();
        set_graphics_color(0x84b460);graphics_box(0,0,319,319,true);
        const auto left=pixel(30,83),right=pixel(78,83),top=pixel(44,69),bottom=pixel(44,100);
        fill_legacy_rect(31,70,47,30,0x102030);restore_text_overlay(31,70,47,30);
        assert(pixel(30,83)==left && pixel(78,83)==right && pixel(44,69)==top && pixel(44,100)==bottom);
    }
    LineEditor::set_prompt_refresh_callback(nullptr,nullptr);
    platform::text_overlay={};platform::overlay_storage={};platform::input_prefix_overlay={};platform::erase_input_cursor=nullptr;runtime_screen::apply=nullptr;
    ime_test_fixture::unbind();
    std::puts("v096 BASIC prompt IME real footer/LCD, PSRAM snapshot and clipped fallback PASS");
}
