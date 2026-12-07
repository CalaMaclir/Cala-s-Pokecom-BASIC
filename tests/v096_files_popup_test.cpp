// Production Files dispatcher + popup renderer + real owned text dialogs.
#define CPB_REAL_LINE_EDITOR 1
#define CPB_SERIAL_CONSOLE_FIXTURE 1
#define CPB_DATA_FILES_TEST 1
#include "benchmark_platform.hpp"
#include "files_popup.hpp"
#include "audio_file_policy.hpp"
#include "usb_device.hpp"
#include "usb_msc.hpp"
#include "image_io.hpp"
#include "firmware_update.hpp"
#include <algorithm>
#include <map>
#include <memory>

namespace rmb::bluetooth_files_ui { extern bool (*host_run)(bool,const char*,const char*); }
namespace {
using Entry=rmb::storage::DirectoryEntry;
std::map<std::string,std::vector<Entry>> listings;
struct Scan { std::string path; bool programs; std::size_t skip; };
std::vector<Scan> scans;
std::vector<std::array<UiRow,40>> frames;
std::vector<std::string> deleted,created,renamed;
bool mutation_allowed=true;
std::string image_root,updated_path;
unsigned update_calls=0,bt_calls=0;
bool bt_receive=false,bt_saved=false;
std::string bt_path,bt_current;
bool bluetooth_dialog(bool receive,const char* path,const char* current) {
    ++bt_calls;bt_receive=receive;bt_path=path;bt_current=current;
    return receive && bt_saved;
}
Entry entry(const char* name,bool directory=false) {
    Entry result{};std::snprintf(result.name,sizeof(result.name),"%s",name);
    result.directory=directory;result.size=123;return result;
}
void keys(std::vector<int> events,std::vector<bool> repeats={}) {
    editor_keys=std::move(events);editor_key_index=0;
    rmb::platform::host_key_repeats=std::move(repeats);
    rmb::platform::host_key_shifts.clear();
    ui_popup_texts.clear();ui_popup_rects.clear();frames.clear();scans.clear();
    ui_before_key=[&] { frames.push_back(ui_rows); };
    rmb::input_hotkeys::EventOwner clear;clear.begin(0,false);
}
bool label_seen(const char* label) {
    return std::any_of(ui_popup_texts.begin(),ui_popup_texts.end(),[&](const auto& text){
        return text.find(label)!=std::string::npos;
    });
}
std::string source(rmb::Repl& repl) {
    std::string result;
    for(std::size_t i=0;i<repl.program_.size();++i) {
        std::int32_t number=0;const char* text=nullptr;std::size_t size=0;
        assert(repl.program_.read_line_text(i,number,text,size));result.append(text,size);result+='\n';
    }
    return result;
}
}
extern "C" FILE* __real_fopen(const char*,const char*);
extern "C" FILE* __wrap_fopen(const char* path,const char* mode) {
    const char prefix[]="/v098-fixture";
    if(std::strncmp(path,prefix,sizeof(prefix)-1)==0)
        return __real_fopen((image_root+(path+sizeof(prefix)-1)).c_str(),mode);
    return __real_fopen(path,mode);
}
namespace rmb::storage {
std::size_t collect_directory_entries(const char* path,bool programs,DirectoryEntry* output,
        std::size_t capacity,std::size_t skip,bool* more) {
    scans.push_back({path,programs,skip});
    if(data_owner!=Owner::Firmware||!data_available||data_locked) {
        host_storage_error="SD BUSY";if(more)*more=false;return 0;
    }
    host_storage_error="OK";
    std::vector<Entry> found;
    for(const auto& item:listings[path])if(!programs||item.directory||rmb::audio::has_extension_ci(item.name,".BAS"))found.push_back(item);
    const auto count=skip<found.size()?std::min(capacity,found.size()-skip):0;
    if(count)std::copy_n(found.begin()+skip,count,output);
    if(more)*more=skip+count<found.size();return count;
}
bool create_directory(const char* path) { if(!mutation_allowed)return false;created.emplace_back(path);return true; }
bool delete_directory(const char* path,const char*) { if(!mutation_allowed)return false;deleted.emplace_back(path);return true; }
bool delete_root_file(const char* path,const char*) { if(!mutation_allowed)return false;deleted.emplace_back(path);return true; }
bool rename_directory(const char* from,const char* to,const char*) { if(!mutation_allowed)return false;renamed.emplace_back(std::string(from)+">"+to);return true; }
bool rename_root_file(const char* from,const char* to,const char*,bool) { if(!mutation_allowed)return false;renamed.emplace_back(std::string(from)+">"+to);return true; }
bool root_entry_info(const char*,DirectoryEntry& output) { output=entry("information.bas");return true; }
bool busy() { return data_locked||host_audio_active; }
const char* owner_name() { return "Firmware"; }
}
namespace rmb::platform {
void begin_command_input() {}
void end_command_input() {}
void screen_put_char(char c) { output+=c; }
void serial_put_char_raw(char) {}
bool terminal_console_enabled() { return false; }
void serial_put_string_raw(const char*) {}
bool usb_cdc_ready() { return true; }
bool serial_transfer_active() { return false; }
DiagnosticSerialResult begin_usb_diagnostic() { return DiagnosticSerialResult::Ready; }
bool write_usb_diagnostic(const char* text) { put_string(text);return true; }
void end_usb_diagnostic() {}
const SerialTransferPerformance& serial_transfer_performance() { static SerialTransferPerformance info;return info; }
const char* uart_rx_mode_name(UartRxMode) { return "IRQ"; }
}
namespace rmb::network {
bool get_ip(char*,std::size_t) { return false; }
const char* current_ssid() { return ""; }
}
namespace rmb::usb_device { bool usb_connected() { return true; } }
namespace rmb::usb_msc {
bool active() { return false; }
bool host_ejected() { return false; }
bool media_present() { return true; }
}
int main() {
    using namespace rmb;
    constexpr int home=0xd2,down=0xb6,up=0xb5,escape=0xb1,del=0xd4;
    // Capability decisions are production catalog data, also used by the
    // real menu below; no independent test dispatcher implements actions.
    popup_menu::Item capabilities[popup_menu::Menu::max_items]{};
    files_popup::Context capability_state;
    capability_state.selected=true;capability_state.basic=true;capability_state.storage_available=true;
    const auto capability_count=files_popup::catalog(capabilities,capability_state);
    assert(capability_count<=popup_menu::Menu::max_items);
    for(std::size_t i=0;i<capability_count;++i) {
        const auto& item=capabilities[i];
        const bool standalone=item.id==static_cast<int>(files_popup::Action::System)||item.id==static_cast<int>(files_popup::Action::Return);
        assert(item.indented==(!item.heading && !standalone));
    }
    auto enabled=[&](files_popup::Action id) {
        for(std::size_t i=0;i<capability_count;++i)
            if(capabilities[i].id==static_cast<int>(id))return capabilities[i].enabled;
        assert(false);return false;
    };
    assert(enabled(files_popup::Action::Open)&&enabled(files_popup::Action::Run)&&enabled(files_popup::Action::Edit));
    assert(!enabled(files_popup::Action::Root)&&!enabled(files_popup::Action::PlayStop));
    assert(enabled(files_popup::Action::BluetoothSend)&&enabled(files_popup::Action::BluetoothReceive));
    capability_state.basic=false;capability_state.directory=true;
    files_popup::catalog(capabilities,capability_state);
    assert(enabled(files_popup::Action::Open)&&!enabled(files_popup::Action::Run));
    assert(!enabled(files_popup::Action::BluetoothSend)&&enabled(files_popup::Action::BluetoothReceive));
    capability_state.storage_available=false;
    files_popup::catalog(capabilities,capability_state);
    assert(!enabled(files_popup::Action::Delete)&&!enabled(files_popup::Action::NewDirectory)&&enabled(files_popup::Action::Return));
    assert(!enabled(files_popup::Action::BluetoothSend)&&!enabled(files_popup::Action::BluetoothReceive));
    char temporary[]="/tmp/cpb-stage9-files-XXXXXX";assert(mkdtemp(temporary));
    const std::string program_root=std::string(temporary)+"/";
    Repl repl;repl.program_.set_root(program_root.c_str());
    assert(repl.program_.initialize(ProgramStorageMode::InternalRam));
    assert(repl.program_.set_line(10,"PRINT 42"));
    assert(repl.program_.save("ORIGINAL"));repl.set_current_filename("ORIGINAL.BAS",false);
    const auto initial_revision=repl.program_.revision();
    std::ofstream(std::string(temporary)+"/OTHER.BAS")<<"10 PRINT 99\n";

    // The dedicated Files browser owns HOME, Alt+C and Tab locally. Each
    // alias toggles the popup; its repeats cannot re-toggle or leave Files.
    // Directory, selection, scroll, mode and Quick Keys remain unchanged.
    listings[""]={entry("sandbox",true)};
    for(int i=0;i<40;++i) {
        char name[20];std::snprintf(name,sizeof(name),"F%02d.BAS",i);
        listings["sandbox"].push_back(entry(name));
    }
    std::vector<int> sequence;
    std::vector<bool> repeats;
    for(auto mode:{TextScreenMode::Legacy,TextScreenMode::Text16}) {
        assert(runtime_screen::set(mode));
        for(int menu_key:{home,input_hotkeys::ControlCenter,0x09}) {
            // Retain the original mixed Home -> Alt+C transition as well
            // as independent Alt+C and Tab toggle/repeat cases.
            const int reopening_key=menu_key==home?input_hotkeys::ControlCenter:menu_key;
            sequence={13};sequence.insert(sequence.end(),25,down);
            sequence.insert(sequence.end(),{menu_key,menu_key,down,escape,escape,
                                            reopening_key,reopening_key,reopening_key,escape,escape});
            repeats.assign(sequence.size(),false);repeats[27]=true;repeats[30]=true;repeats[33]=true;
            keys(sequence,repeats);assert(!repl.menu_files());
            assert(editor_key_index==sequence.size()&&scans.size()==3);
            assert(scans[0].path.empty()&&scans[1].path=="sandbox"&&scans[2].path.empty());
            assert(frames[26][6].text=="/sandbox");
            assert(frames[31][6].text=="/sandbox"&&frames[31][28].text.find("F25.BAS")!=std::string::npos);
            assert(label_seen("Go to Root")&&label_seen("FILES MENU")&&label_seen("HOME/TAB/ALT+C"));
            assert(frames[26][29].text.find("HOME/TAB/ALT+C MENU")!=std::string::npos);
            for(const auto& text:ui_popup_texts) {
                if(text.find("Program / Directory")!=std::string::npos)assert(text.find("Program / Directory")==2);
                if(text.find("Load Program")!=std::string::npos)assert(text.find("Load Program")==4);
                if(text.find("Go to Root")!=std::string::npos)assert(text.find("Go to Root")==4);
                if(text.find("System Information")!=std::string::npos)assert(text.find("System Information")==2);
            }
            for(const auto& rect:ui_popup_rects)assert(rect[0]>=16&&rect[1]>=56&&rect[0]+rect[2]<=304&&rect[1]+rect[3]<=280);
            for(const auto& label:ui_popup_texts)assert(label.find("...")==std::string::npos);
            for(const auto& key:repl.settings_.quick)assert(!*key.filename);
            assert(repl.program_.revision()==initial_revision&&!repl.program_.is_dirty()&&source(repl)=="PRINT 42\n");
            assert(runtime_screen::current==mode);
        }
    }

    listings["sandbox"].clear();
    for(int i=0;i<140;++i) {
        char name[20];std::snprintf(name,sizeof(name),"F%03d.BAS",i);
        listings["sandbox"].push_back(entry(name));
    }
    sequence={13};sequence.insert(sequence.end(),128,down);
    sequence.insert(sequence.end(),{home,home,escape,escape,escape,escape});
    repeats.assign(sequence.size(),false);repeats[130]=true;repeats[132]=true;
    keys(sequence,repeats);assert(!repl.menu_files());
    assert(scans.size()==4&&scans[2].skip==128&&scans[2].path=="sandbox");
    assert(frames[133][7].text.find("F128.BAS")!=std::string::npos&&frames[133][29].text.find("Batch 2")!=std::string::npos);

    sequence={13};sequence.insert(sequence.end(),128,down);
    sequence.insert(sequence.end(),{'\t','\t','\t','\t',escape,escape});
    repeats.assign(sequence.size(),false);repeats[130]=true;repeats[132]=true;
    keys(sequence,repeats);assert(!repl.menu_files());
    assert(editor_key_index==sequence.size()&&scans.size()==4&&scans[2].skip==128&&scans[2].path=="sandbox");
    assert(frames[133][7].text.find("F128.BAS")!=std::string::npos&&frames[133][29].text.find("Batch 2")!=std::string::npos);

    // HOME now opens a menu. Root and parent use the same browser path logic.
    listings["sandbox"]={entry("sub",true)};listings["sandbox/sub"]={entry("OTHER.BAS")};
    auto browser_action=[&](files_popup::Action action) {
        files_popup::Context context;context.selected=context.basic=context.storage_available=true;context.at_root=false;
        popup_menu::Item items[popup_menu::Menu::max_items]{};const auto count=files_popup::catalog(items,context);
        std::vector<int> sequence{13,13,home};
        for(std::size_t i=0;i<count;++i) {
            if(items[i].heading || !items[i].enabled)continue;
            if(items[i].id==static_cast<int>(action))break;
            sequence.push_back(down);
        }
        sequence.push_back(13);return sequence;
    };
    sequence=browser_action(files_popup::Action::Root);sequence.push_back(escape);keys(sequence);
    assert(!repl.menu_files());assert(scans.size()==4&&scans.back().path.empty());
    sequence=browser_action(files_popup::Action::Parent);sequence.insert(sequence.end(),{escape,escape});keys(sequence);
    assert(!repl.menu_files());assert(scans.size()==5&&scans[3].path=="sandbox");

    // Cancel and activation repeats cannot approve Delete, escape Files, or
    // rescan. One independent confirmation is the only mutation boundary.
    listings[""]={entry("OTHER.BAS")};
    keys({home,down,down,down,down,13,13,escape,escape,escape},
         {false,false,false,false,false,false,true,false,true,false});
    assert(!repl.menu_files());assert(deleted.empty()&&scans.size()==1&&editor_key_index==10);
    keys({home,down,down,down,down,13,13,down,13,13,escape},
         {false,false,false,false,false,false,true,false,false,true,false});
    assert(!repl.menu_files());assert(deleted.size()==1&&deleted.back()=="OTHER.BAS"&&scans.size()==2);
    keys({del,13,escape});assert(!repl.menu_files());assert(deleted.size()==1&&scans.size()==1);
    mutation_allowed=false;
    keys({del,down,13,13,escape});assert(!repl.menu_files());assert(deleted.size()==1&&scans.size()==1);
    mutation_allowed=true;

    // New Directory / Rename use real LineEditor dialogs and preserve the
    // original directory, selected row, inline info, and scan on cancellation.
    keys({'i',home,down,down,down,down,down,13,13,escape,escape,escape},
         {false,false,false,false,false,false,false,false,true,false,true,false});
    assert(!repl.menu_files());assert(created.empty()&&scans.size()==1);
    assert(frames.back()[33].text=="/OTHER.BAS");
    keys({'n',escape,escape,escape},{false,false,true,false});
    assert(!repl.menu_files());assert(renamed.empty()&&scans.size()==1);
    // Tab remains ignored by the real name-input LineEditor, including a
    // held Tab. It must not open a browser popup or cancel the entered name.
    keys({'m','x','\t','\t',13,13,escape},{false,false,false,true,false,true,false});
    assert(!repl.menu_files());assert(created.size()==1&&created.back()=="x"&&scans.size()==2);
    keys({'n',home,del,del,del,del,del,del,del,del,del,'N','E','W',13,escape});
    assert(!repl.menu_files());assert(renamed.size()==1&&renamed.back()=="OTHER.BAS>NEW.BAS"&&scans.size()==2);

    // Refresh preserves selection/scroll, and old function keys still assign
    // Quick Load through the existing registration route.
    listings[""]={entry("A.BAS"),entry("OTHER.BAS")};
    keys({down,home,down,down,down,down,down,down,down,down,down,13,0x81,up,13,escape});
    assert(!repl.menu_files());assert(scans.size()==2);
    assert(std::string(repl.settings_.quick[0].filename)=="OTHER.BAS"&&!repl.settings_.quick[0].run);
    keys({0x82,escape,escape,escape},{false,false,true,false});
    assert(!repl.menu_files());assert(!*repl.settings_.quick[1].filename&&editor_key_index==4&&scans.size()==1);

    // Popup Load/Run/Edit normalize to existing transaction/unsaved guards.
    listings[""]={entry("OTHER.BAS")};
    assert(repl.program_.set_line(10,"PRINT 43"));const auto before=source(repl);
    keys({home,13,escape,escape,escape},{false,false,false,true,false});
    assert(!repl.menu_files());assert(source(repl)==before&&repl.program_.is_dirty());
    keys({home,13,'d'});
    const bool loaded=repl.menu_files();
    if(!loaded)std::fprintf(stderr,"Files load failed: key=%zu storage=%s program=%s output=%s\n",
        editor_key_index,storage::last_error(),repl.program_.error(),output.c_str());
    assert(loaded);assert(source(repl)=="PRINT 99\n");
    output.clear();keys({home,down,13});assert(repl.menu_files());assert(output.find("99")!=std::string::npos);
    keys({home,down,down,13,escape});assert(repl.menu_files());assert(source(repl)=="PRINT 99\n");
    listings[""]={entry("MISSING.BAS")};
    const auto revision=repl.program_.revision();keys({home,13,13,escape});assert(!repl.menu_files());
    assert(repl.program_.revision()==revision&&source(repl)=="PRINT 99\n"&&scans.size()==1);

    // Directory rename keeps the existing session rollback path. Relocating
    // a child's filename past the canonical bound forces rollback, and the
    // original selection/name/dirty source survive that failure.
    std::filesystem::create_directory(std::string(temporary)+"/a");
    const auto saved_path=std::string("a/")+std::string(60,'L')+".BAS";
    assert(repl.program_.save(saved_path.c_str()));repl.set_current_filename(saved_path.c_str(),false);
    listings[""]={entry("a",true)};
    sequence={'n',8};sequence.insert(sequence.end(),70,'q');sequence.insert(sequence.end(),{13,13,escape});
    const auto rename_before=renamed.size();keys(sequence);assert(!repl.menu_files());
    assert(renamed.size()==rename_before+2&&renamed.back()==std::string(70,'q')+">a");
    assert(repl.program_.filename()==saved_path&&source(repl)=="PRINT 99\n"&&scans.size()==2);

    // Audio menu opening / labels / diagnostics are read-only. First ESC
    // stops audio; repeated ESC is consumed, next press cancels only popup.
    listings[""]={entry("song.wav")};
    for(int menu_key:{home,input_hotkeys::ControlCenter,0x09}) {
        keys({0xb7,'p',menu_key,menu_key,menu_key,menu_key,menu_key,
              escape,escape,escape,escape},
             {false,false,false,true,false,true,false,false,true,false,false});
        const int stops=host_audio_stop_count;
        bool playing_menu=false,stop_owned=false,tab_toggle_keeps_audio=false;
        ui_before_key=[&] {
            if(editor_key_index==3) { assert(host_audio_active);playing_menu=label_seen("Stop Audio"); }
            if(editor_key_index==6) {
                assert(host_audio_active&&host_audio_stop_count==stops);
                tab_toggle_keeps_audio=true;
            }
            if(editor_key_index==9) { assert(!host_audio_active);stop_owned=label_seen("FILES MENU"); }
        };
        assert(!repl.menu_files());
        assert(playing_menu&&stop_owned&&tab_toggle_keeps_audio&&host_audio_stop_count==stops+1&&scans.size()==2);
    }
    keys({0xb7,home,up,up,13,home,up,up,13,home,up,up,13,home,up,13,'s',escape,'p',escape});
    output.clear();const int diagnostic_stops=host_audio_stop_count;
    ui_before_key=[&] {
        if(editor_key_index==9)assert(host_audio_active&&host_audio_paused);
        if(editor_key_index==13)assert(host_audio_active&&!host_audio_paused);
        if(editor_key_index==16)assert(host_audio_active&&host_audio_stop_count==diagnostic_stops);
    };
    assert(!repl.menu_files());assert(host_audio_stop_count==diagnostic_stops+1);
    assert(output.find("song.wav")!=std::string::npos&&!platform::host_keyboard_query&&scans.size()==2&&label_seen("Resume Audio"));
    keys({0xb7,'p',home,-1,escape,escape});
    const int eof_stops=host_audio_stop_count;
    ui_before_key=[&] {
        if(editor_key_index==3)host_audio_active=false;
        if(editor_key_index==4)assert(label_seen("Play Audio"));
    };
    assert(!repl.menu_files());assert(scans.size()==2&&host_audio_stop_count==eof_stops);

    // USB ownership / unavailable media disables all file actions while the
    // read-only information screen and Return remain usable.
    storage::data_owner=storage::Owner::UsbHost;
    keys({home,up,13,escape,escape});assert(!repl.menu_files());
    assert(scans.size()==1&&created.size()==1&&deleted.size()==1);
    storage::data_owner=storage::Owner::Firmware;
    listings[""].clear();keys({home,13,escape});assert(!repl.menu_files());assert(scans.size()==1);
    // Stage 1/2 actions use this same real Files dispatcher and save guard.
    firmware_update::service=[](const char* path){++update_calls;updated_path=path;};
    image_root=std::string(temporary)+"/preview";std::filesystem::create_directory(image_root);
    listings[""]={entry("v098-fixture",true)};listings["v098-fixture"].clear();
    for(int i=0;i<30;++i) {
        char name[20];std::snprintf(name,sizeof(name),"F%02d.BMP",i);
        listings["v098-fixture"].push_back(entry(name));
    }
    FILE* image=std::fopen((image_root+"/F25.BMP").c_str(),"wb");assert(image);
    assert(!image_io::save_bmp(image,0,0,2,1,[](void*,int,int,int,std::uint8_t* out) {
        std::memset(out,0x80,9);return true;
    }));assert(!std::fclose(image));
    const auto preview_source=source(repl);const std::string preview_name=repl.program_.filename();
    const auto preview_revision=repl.program_.revision();const auto preview_dirty=repl.program_.is_dirty();
    for(auto mode:{TextScreenMode::Legacy,TextScreenMode::Text16}) {
        assert(runtime_screen::set(mode));
        sequence={13,0xb7};sequence.insert(sequence.end(),25,down);
        sequence.insert(sequence.end(),{home,13,escape,escape,escape,escape});
        repeats.assign(sequence.size(),false);repeats[30]=true;
        keys(sequence,repeats);const auto prior_pixels=pixels;
        assert(!repl.menu_files());assert(label_seen("Preview BMP")&&pixels==prior_pixels+6);
        assert(scans.size()==4&&scans[2].path=="v098-fixture"&&scans[3].path.empty());
        assert(frames[30][6].text=="/v098-fixture"&&frames[30][28].text.find("F25.BMP")!=std::string::npos);
        assert(source(repl)==preview_source&&repl.program_.revision()==preview_revision&&repl.program_.is_dirty()==preview_dirty);
        assert(repl.program_.filename()==preview_name&&runtime_screen::current==mode&&!storage::data_locked);
    }
    listings["v098-fixture"]={entry("CANDIDATE.UF2")};
    assert(repl.program_.set_line(10,"PRINT 101"));const auto dirty_source=source(repl);
    keys({13,0xb7,home,13,escape,escape,escape});assert(!repl.menu_files());
    assert(label_seen("Update CPB")&&!update_calls&&source(repl)==dirty_source&&repl.program_.is_dirty());
    keys({13,0xb7,home,13,'d',escape,escape});assert(!repl.menu_files());
    assert(update_calls==1&&updated_path=="v098-fixture/CANDIDATE.UF2"&&source(repl)==dirty_source);
    firmware_update::service=nullptr;
    // Production dispatcher preserves dirty BASIC/direct variables and browser
    // anchor in both screen modes. A receive commit alone requests a rescan.
    bluetooth_files_ui::host_run=bluetooth_dialog;
    auto direct=std::make_unique<CompiledProgram>();
    assert(repl.compiler_.compile_direct("KEEP%=12345",*direct).ok);
    assert(repl.vm_.run_direct(*direct).ok);
    const auto bt_revision=repl.program_.revision();const auto bt_source=source(repl);
    const std::string bt_filename=repl.program_.filename();
    listings[""]={entry("sandbox",true)};
    listings["sandbox"]={entry("sub",true)};listings["sandbox/sub"]={entry("OTHER.BAS")};
    for(auto mode:{TextScreenMode::Legacy,TextScreenMode::Text16}) {
        assert(runtime_screen::set(mode));
        for(auto action:{files_popup::Action::BluetoothSend,files_popup::Action::BluetoothReceive}) {
            // The VM probe below has its own display lifecycle. Set the
            // requested browser mode independently before each action.
            assert(runtime_screen::set(mode));
            bt_saved=action==files_popup::Action::BluetoothReceive;
            const auto calls=bt_calls;sequence=browser_action(action);sequence.insert(sequence.end(),{escape,escape,escape});keys(sequence);
            assert(!repl.menu_files());assert(bt_calls==calls+1);
            assert(bt_receive==bt_saved && bt_path==(bt_receive?"sandbox/sub":"sandbox/sub/OTHER.BAS") && bt_current==bt_filename);
            assert(scans.size()==(bt_saved?6:5));
            assert(source(repl)==bt_source&&repl.program_.revision()==bt_revision&&repl.program_.is_dirty());
            assert(repl.program_.filename()==bt_filename&&runtime_screen::current==mode);
            output.clear();assert(repl.compiler_.compile_direct("PRINT KEEP%",*direct).ok);
            assert(repl.vm_.run_direct(*direct).ok);assert(output.find("12345")!=std::string::npos);
        }
    }
    bluetooth_files_ui::host_run=nullptr;
    ui_before_key=nullptr;std::filesystem::remove_all(temporary);
    std::puts("Stage9 production Files popup actions/state/ownership/failure/shortcuts PASS");
}
