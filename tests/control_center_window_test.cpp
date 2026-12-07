// Production Control Center, UTF-8 dialog editor and LCD raster/snapshot path.
#include "../src/platform/picocalc/display.cpp"
#define CPB_PRODUCTION_DISPLAY_FIXTURE 1
#define CPB_REAL_LINE_EDITOR 1
#include "benchmark_platform.hpp"
#include "ime_dictionary_fixture.hpp"
#include "menu_window.hpp"
#include "web_firmware_update.hpp"
#include "firmware_update.hpp"
namespace rmb::platform {
void begin_command_input() {} void end_command_input() {}
void screen_put_char(char c) { picocalc::display::put_char(c); }
void serial_put_char_raw(char) {}
}
namespace rmb::psram { void test_set_available(bool);void test_fail_write_after(int);void test_set_exclusive_observer(void (*)()); }
namespace {
using namespace rmb;
using namespace rmb::picocalc::display;
unsigned web_channels=0,web_verified_calls=0,sd_update_calls=0;
std::vector<std::uint32_t> screen_pixels() {
    std::vector<std::uint32_t> result(320*320);
    for(int y=0;y<320;++y) for(int x=0;x<320;++x)
        result[y*320+x]=popup_display_test::gram[text_physical_y(y)*320+x];
    return result;
}
void outside(const std::vector<std::uint32_t>& before) {
    const auto after=screen_pixels();
    for(int y=0;y<320;++y) for(int x=0;x<320;++x)
        if(x<8 || x>=312 || y<24 || y>=304) assert(before[y*320+x]==after[y*320+x]);
}
// The root uses ASCII cells in both console modes. Compare the visible glyph
// origin, so losing the caller's indentation metadata fails this real-LCD test.
int root_label_x(int row) {
    const int top=24+24+row*8;
    for(int x=16;x<304;++x) for(int y=top;y<top+8;++y)
        if(popup_display_test::gram[text_physical_y(y)*320+x]==0xffffff) return x;
    return -1;
}
void keys(std::initializer_list<int> values) {
    editor_keys=values;editor_key_index=0;platform::host_key_repeats.clear();platform::host_key_shifts.clear();
    runtime_keys={{platform::RuntimeKeyType::Key,0xb1}};runtime_key_index=0;
}
}
int main() {
    using namespace rmb;
    platform::text_overlay={draw_utf8_text_rect,restore_text_overlay,capture_text_overlay,release_text_overlay};
    platform::erase_input_cursor=[] {set_cursor_visible(false);};
    platform::overlay_storage={
        [](std::uint32_t n,std::uint32_t& address,std::uint32_t& allocated){return psram::claim(psram::Client::TextOverlay,n,address,allocated);},
        psram::read,psram::write,[](){psram::release(psram::Client::TextOverlay);}};
    ime_test_fixture::bind();runtime_screen::apply=set_screen_mode;
    auto repl=std::make_unique<Repl>();
    char temporary[]="/tmp/cpb-control-window-XXXXXX";assert(mkdtemp(temporary));
    repl->program_.set_root((std::string(temporary)+"/").c_str());
    assert(repl->program_.initialize(ProgramStorageMode::InternalRam));
    // No menu owns input here: neither Tab nor Shift+Tab is a global shortcut.
    assert(menu_window::own_key('\t')=='\t');
    assert(menu_window::own_key(input_hotkeys::ShiftTab)==input_hotkeys::ShiftTab);
    { menu_window::Lease text_dialog(false,false);
      assert(menu_window::own_key('\t')=='\t');
    }
    for(auto mode:{TextScreenMode::Legacy,TextScreenMode::Text16}) {
        for(bool available:{true,false}) {
            psram::test_set_available(available);assert(runtime_screen::set(mode));
            set_status_area_enabled(true);set_function_key_bar_enabled(true);clear();
            draw_text_row(5,"RETAINED CONSOLE",0xffffff,0);
            fill_legacy_rect(100,120,80,80,0x246880);
            set_cursor_position(4,5);const auto before=screen_pixels();
            const int old_col=cursor_column(),old_row=cursor_row();
            int waits=0;
            ui_before_key=[&] {
                ++waits;outside(before);assert(runtime_screen::current==mode);
                if(waits==1) {
                    assert(root_label_x(3)==28); // Program heading: two prefix cells.
                    assert(root_label_x(4)==40); // Save Program: one level deeper.
                    assert(root_label_x(5)==40); // Save Program As: same hierarchy.
                    assert(root_label_x(2)==40); // New Program under Editor.
                }
                assert(!platform::command_input_cursor_enabled);
                if(available) assert(psram::allocation(psram::Client::TextOverlay).active);
            };
            // Home/Menu and Tab take the same path. Their held repeats cannot
            // close the parent after returning from Display; navigation works.
            for(int menu_key:{0xd2,0x09,input_hotkeys::ControlCenter}) {
                waits=0;
                keys({0xb6,0xb6,0xb6,0xb6,0xb6,0xb6,0xb6,0xb6,0xb6,0xb6,'\r',menu_key,menu_key,0xd7,0xd6,0xb1});
                platform::host_key_repeats.resize(editor_keys.size());platform::host_key_repeats[12]=true;
                repl->show_system_menu();
                assert(waits>=15);
            }
            // A new Tab press also closes the root and restores the console.
            waits=0;keys({'\t'});repl->show_system_menu();assert(waits==1);ui_before_key=nullptr;
            assert(!menu_window::active() && !psram::allocation(psram::Client::TextOverlay).active);
            assert(platform::command_input_cursor_enabled && cursor_column()==old_col && cursor_row()==old_row);
            outside(before);if(available) assert(screen_pixels()==before);
            // Every common settings family remains bounded with no mode switch.
            for(auto menu:{&Repl::menu_display,&Repl::menu_audio,&Repl::menu_sd,&Repl::menu_usb_storage,
                &Repl::menu_quick_keys,&Repl::menu_input_settings,&Repl::menu_console,&Repl::menu_datetime,
                &Repl::menu_power,&Repl::menu_board_led,&Repl::menu_firmware,&Repl::menu_program_storage,&Repl::menu_execution_engine,
                &Repl::menu_bluetooth,&Repl::menu_bluetooth_devices,
                &Repl::menu_bluetooth_keyboard,&Repl::menu_transfer_performance,&Repl::menu_file_transfer}) {
                keys({0xb1});ui_before_key=[&]{outside(before);assert(!platform::command_input_cursor_enabled);};
                (repl.get()->*menu)();ui_before_key=nullptr;outside(before);
                assert(!psram::allocation(psram::Client::TextOverlay).active);
            }
            // Both Web channel entries dispatch through the real Firmware
            // menu. A cancelled download never invokes the SD Flash writer.
            web_channels=0;web_verified_calls=0;sd_update_calls=0;
            firmware_update::service=[](const char*){++sd_update_calls;};
            firmware_update::verified_service=[](firmware_update::VerifiedFirmware&){++web_verified_calls;};
            web_update::service=[](web_update::Channel channel,int,const char*,std::unique_ptr<firmware_update::VerifiedFirmware>&) {
                web_channels|=channel==web_update::Channel::Stable?1u:2u;return false;
            };
            keys({'\r','\r',0xb6,'\r',0xb1,0xb1});repl->menu_firmware();
            if(web_channels!=3)std::fprintf(stderr,"web dispatch channels=%u consumed=%zu\n",web_channels,editor_key_index);
            assert(web_channels==3 && web_verified_calls==0 && sd_update_calls==0);outside(before);
            web_channels=0;keys({'\r',0xb1,0xb1});repl->menu_firmware();assert(web_channels==0);
            // A successful Web handoff dispatches once through the verified
            // path, never back through the ordinary SD Check UF2 path.
            web_update::service=[](web_update::Channel,int,const char*,std::unique_ptr<firmware_update::VerifiedFirmware>& out) {
                out=std::make_unique<firmware_update::VerifiedFirmware>();return true;
            };
            keys({'\r','\r',0xb1,0xb1});repl->menu_firmware();
            assert(web_verified_calls==1 && sd_update_calls==0);outside(before);
            // The SRAM/Native candidate must retain the Web updater through
            // the actual root menu, independently of the selected engine.
            web_update::service=[](web_update::Channel channel,int,const char*,std::unique_ptr<firmware_update::VerifiedFirmware>&) {
                web_channels|=channel==web_update::Channel::Stable?1u:2u;return false;
            };
            for(auto engine:{ExecutionEngine::VM,ExecutionEngine::Native}) {
                if(repl->settings_.execution_engine==engine)keys({'\r'});
                else keys({0xb6,'\r'});
                repl->menu_execution_engine();assert(repl->settings_.execution_engine==engine);web_channels=0;
                keys({});editor_keys.assign(21,0xb6); // Files -> Firmware, skipping headings.
                const int open_development[]={'\r','\r',0xb6,'\r',0xb1,0xb1,0xb1};
                editor_keys.insert(editor_keys.end(),std::begin(open_development),std::end(open_development));
                repl->show_system_menu();
                assert(web_channels==2 && web_verified_calls==1 && sd_update_calls==0);
                assert(repl->settings_.execution_engine==engine);outside(before);
            }
            keys({0xb5,'\r'});repl->menu_execution_engine();assert(repl->settings_.execution_engine==ExecutionEngine::VM);
            web_update::service=nullptr;firmware_update::service=nullptr;firmware_update::verified_service=nullptr;
            // Existing editor handles insertion, Home/End, UTF-8, deletion and
            // cancellation; source and backing console are never edited.
            keys({'a','b',0xb4,'X',0xd2,'Z',0xd5,'\r'});char value[80]{};
            assert(repl->prompt_text("Filename:",value,sizeof(value)) && !std::strcmp(value,"ZaXb"));
            keys({'x',0xb1});assert(!repl->prompt_text("Filename:",value,sizeof(value)) && !*value);
            const std::string initial(70,'x');keys({0xd2,'Z',0xd5,'Y','\r'});
            assert(repl->prompt_text("Long filename:",value,sizeof(value),initial.c_str()));
            assert(std::string(value)=="Z"+initial+"Y");outside(before);
            keys({'a','a','a','\r'});platform::host_key_repeats={false,true,true,false};
            assert(repl->prompt_text("Held text key:",value,sizeof(value)) && !std::strcmp(value,"aaa"));
            // The existing LineEditor contract ignores Tab inside a text
            // field; it must never cancel the field or discard retained text.
            keys({'a','\t','\t','b','\r'});platform::host_key_repeats={false,false,true,false,false};
            assert(repl->prompt_text("Tab in filename:",value,sizeof(value)) && !std::strcmp(value,"ab"));
            assert(!LineEditor::last_cancelled() && LineEditor::last_special_key()==0);
            // Wi-Fi Add shows typed passwords so small-keyboard typos can be
            // corrected. The dialog still clears its rows when dismissed.
            keys({'s','e','c','r','e','t','\r'});char password[64]{};
            ui_before_key=[&] {
                assert(std::string(menu_window::rows[6].text)==std::string("secret").substr(0,editor_key_index));
            };
            assert(repl->prompt_wifi_password(password));ui_before_key=nullptr;assert(!std::strcmp(password,"secret"));
            assert(!std::strstr(menu_window::rows[6].text,"secret"));
            keys({'a','c',0xb4,'b',0xd2,'Z',0xd5,'\r'});
            ui_before_key=[&] {
                if(editor_key_index==7) assert(!std::strcmp(menu_window::rows[6].text,"Zabc"));
            };
            assert(repl->prompt_wifi_password(password));ui_before_key=nullptr;assert(!std::strcmp(password,"Zabc"));
            keys({'x',0xb1});assert(!repl->prompt_wifi_password(password) && !std::strcmp(password,"Zabc"));
            assert(!*menu_window::rows[6].text);
            // An empty answer remains valid for an open network.
            keys({'\r'});assert(repl->prompt_wifi_password(password) && !*password);
            // Read-only collector works within the same viewport.
            keys({0xb7,0xb4,0xb1});repl->menu_system_info();outside(before);
            if(available) assert(screen_pixels()==before);
        }
    }
    // BASIC prompt and running INPUT bypass menu remapping, including when a
    // dedicated screen temporarily suspends a Control Center parent window.
    for(auto context:{InputContext::BasicPrompt,InputContext::ProgramText,InputContext::ProgramNumber}) {
        menu_window::Lease parent(true);
        menu_window::Suspend screen;
        assert(!menu_window::active() && menu_window::own_key('\t')=='\t');
        keys({'\t','A','\t','B','\r'});char value[80]{};
        assert(LineEditor::read(value,sizeof(value),nullptr,nullptr,InputPolicy::for_context(context))==2);
        assert(!std::strcmp(value,"AB") && LineEditor::last_special_key()==0 && !LineEditor::last_cancelled());
    }
    // Actual Editor Tab remains a four-space indentation edit, even when
    // entered from a Control Center with a suspended overlay owner.
    assert(repl->program_.new_program(ProgramSourceMode::Structured));
    const char* editor_rows[]={"PRINT 1"};
    assert(repl->program_.replace_source_rows(0,0,editor_rows,1));
    char editor_filename[80]="UNTITLED";bool editor_dirty=false;
    { menu_window::Lease parent(true);menu_window::Suspend screen;
      keys({'\t',input_hotkeys::Run});
      FullScreenEditor editor(repl->program_,editor_filename,sizeof(editor_filename),editor_dirty);
      const auto result=editor.run();assert(result.action==EditorExitAction::Run);
    }
    std::int32_t editor_number=0;std::size_t editor_length=0;const char* editor_text=nullptr;
    assert(repl->program_.read_line_text(0,editor_number,editor_text,editor_length));
    assert(std::string(editor_text,editor_length)=="    PRINT 1" && editor_dirty);
    // Snapshot allocation/write failure releases the lease and falls back.
    psram::test_set_available(true);psram::test_fail_write_after(1);keys({0xb1});repl->menu_audio();
    assert(!psram::allocation(psram::Client::TextOverlay).active);
    static int exclusive_calls=0;
    psram::test_set_exclusive_observer([] {
        ++exclusive_calls;assert(!menu_window::active());
        assert(!psram::allocation(psram::Client::TextOverlay).active);
        assert(platform::command_input_cursor_enabled);
    });
    keys({0xb6,0xb6,0xb6,'\r',0xb1});repl->menu_psram_diagnostics();
    assert(exclusive_calls==1);
    keys({'\r','\r',0xb1,0xb1});repl->menu_psram_diagnostics();assert(exclusive_calls==2);
    psram::test_set_exclusive_observer(nullptr);
    // A nested child borrows a single allocation and restores parent offset.
    { menu_window::Lease parent;menu_window::header("PARENT","");parent.offset=7;
      const auto allocation=psram::allocation(psram::Client::TextOverlay);
      { menu_window::Lease child;menu_window::header("CHILD","");
        assert(psram::allocation(psram::Client::TextOverlay).base_address==allocation.base_address);
        {menu_window::Suspend suspend;assert(platform::command_input_cursor_enabled);}
        assert(!platform::command_input_cursor_enabled);
      }
      menu_window::header("PARENT","");assert(parent.offset==7);
      menu_window::row(4,"First",0xffffff,0x305070,true);
      menu_window::row(5,"Second",0xffffff,0x102030);menu_window::flush();
      const auto spi_before=popup_display_test::spi_bytes;
      menu_window::header("PARENT","");
      menu_window::row(4,"First",0xffffff,0x102030);
      menu_window::row(5,"Second",0xffffff,0x305070,true);menu_window::flush();
      assert(popup_display_test::spi_bytes-spi_before<50000); // Changed rows, no full redraw.
      {menu_window::Suspend suspend;assert(!psram::allocation(psram::Client::TextOverlay).active);}
      assert(psram::allocation(psram::Client::TextOverlay).active);
    }
    std::puts("Control Center bounded root/children, input, ownership, PSRAM snapshot/fallback and background PASS");
}

