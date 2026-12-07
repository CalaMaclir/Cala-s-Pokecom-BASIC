// Exercise production REPL, editor, compiler and VM, with host hardware stubs.
#define CPB_REAL_LINE_EDITOR 1
#define CPB_SERIAL_CONSOLE_FIXTURE 1
#include "benchmark_platform.hpp"
#include "ime_dictionary_fixture.hpp"
#include "input_hotkeys.hpp"
#include "firmware_version.hpp"
#include "editor_preferences.hpp"
#include <cstdio>
#include <sstream>

namespace rmb::platform {
bool ime_terminal=false;
std::string ime_serial;
void begin_command_input() {}
void end_command_input() {}
bool terminal_console_enabled() { return ime_terminal; }
void screen_put_char(char c) { output += c; }
void serial_put_char_raw(char c) { ime_serial+=c; }
void serial_put_string_raw(const char* text) { ime_serial+=text; }
}
namespace rmb::psram { void test_set_available(bool); }
std::string contents(const std::string& name) {
    std::ifstream file(name);return {(std::istreambuf_iterator<char>(file)),{}};
}
void keys(std::vector<int> input) {
    editor_keys=std::move(input);editor_key_index=0;editor_repeat_count=0;
    rmb::platform::host_key_repeats.clear();rmb::platform::host_key_shifts.clear();
    ui_popup_texts.clear();ui_popup_rects.clear();
    ui_before_key=nullptr;
}

void stage7_editor_tests(const std::string& root) {
    using namespace rmb;
    using namespace rmb::input_hotkeys;
    struct SavedPreference {
        editor_preferences::Persist save = editor_preferences::save;
        void* context = editor_preferences::context;
        ~SavedPreference() {
            editor_preferences::save = save;
            editor_preferences::context = context;
            editor_preferences::input_mode = kana_input::Mode::English;
            editor_preferences::last_kana_mode = kana_input::Mode::Hiragana;
            runtime_screen::editor_mode = runtime_screen::default_mode = TextScreenMode::Legacy;
        }
    } saved;
    struct Persistence { bool allowed=true; int calls=0; } persistence;
    editor_preferences::save = [](TextScreenMode, kana_input::Mode, kana_input::Mode, void* context) {
        auto& settings = *static_cast<Persistence*>(context);
        ++settings.calls;
        return settings.allowed;
    };
    editor_preferences::context = &persistence;
    const auto configure = [&] {
        editor_preferences::input_mode = kana_input::Mode::English;
        editor_preferences::last_kana_mode = kana_input::Mode::Hiragana;
        runtime_screen::default_mode = TextScreenMode::Legacy;
        runtime_screen::editor_mode = TextScreenMode::Text16;
        assert(runtime_screen::set(TextScreenMode::Legacy));
        persistence.allowed = true;
        persistence.calls = 0;
    };
    const auto text_at = [](ProgramStore& source) {
        std::int32_t number=0;const char* body=nullptr;std::size_t size=0;
        assert(source.read_line_text(0,number,body,size));
        return std::string(body,size);
    };
    for (bool structured : {false,true}) {
        for (bool psram_available : {false,true}) {
            configure();psram::test_set_available(psram_available);
            ProgramStore source;source.set_root(root.c_str());
            assert(source.initialize(ProgramStorageMode::InternalRam));
            assert(source.new_program(structured ? ProgramSourceMode::Structured : ProgramSourceMode::ClassicNumbered));
            const char* initial="REM ";
            if(structured)assert(source.replace_source_rows(0,0,&initial,1));
            else assert(source.set_line(10,initial));
            assert(source.set_dirty(false));
            const auto revision=source.revision();
            char name[80]="STAGE7.BAS";bool dirty=false;
            // While pending, program/revision/dirty/history stay unchanged.
            // HOME freezes the exact preedit and cursor; ESC repeat remains
            // owned by the popup rather than cancelling the composition.
            keys({0xd5,input_hotkeys::ToggleKana,'n','i',0xd2,0xd2,0xb1,0xb1,0x08,'i',13,Run});
            platform::host_key_repeats.resize(editor_keys.size());
            platform::host_key_repeats[5]=platform::host_key_repeats[7]=true;
            bool pending=false,restored=false;
            int before_column=-1,before_row=-1;
            ui_before_key=[&] {
                const auto index=editor_key_index;
                const bool preedit=ui_rows[36].text.find("PENDING")!=std::string::npos;
                assert(ui_rows[38].text==(preedit ? "" : "F6 HIRA/KATA  F7 GOTO  F8 PREV  F9 REDO  F10 DELETE"));
                assert(ui_rows[39].text==(preedit ? "F1 HIRA F2 KATA F3 H-KANA F4 F-ALPHA F5 H-ALPHA" : "F1 SAVE  F2 FIND  F3 NEXT  F4 UNDO  F5 INSERT LINE"));
                assert(ui_rows[38].text.size()<=53&&ui_rows[39].text.size()<=53);
                if(index==4) {
                    pending=ui_text16_rows[0].text.find("REM に")!=std::string::npos;
                    before_column=editor_last_cursor_column;before_row=editor_last_cursor_row;
                }
                if(index>=4&&index<=8) {
                    assert(source.revision()==revision&&!source.is_dirty()&&!dirty);
                    assert(text_at(source)==initial);
                    assert(ui_rows[1].text.find("U:0 R:0")!=std::string::npos);
                }
                if(index==8) {
                    restored=ui_text16_rows[0].text.find("REM に")!=std::string::npos;
                    assert(editor_last_cursor_column==before_column&&editor_last_cursor_row==before_row);
                }
            };
            FullScreenEditor editor(source,name,sizeof(name),dirty);
            assert(editor.run().action==EditorExitAction::Run);
            ui_before_key=nullptr;
            assert(pending&&restored&&text_at(source)=="REM い"&&source.size()==1);
            assert(dirty&&source.is_dirty());
            assert(runtime_screen::current==TextScreenMode::Legacy&&!runtime_screen::editor_active);
            for(const auto& rect:ui_popup_rects)assert(rect[1]>=24&&rect[1]+rect[3]<=288);

            // One confirmed string is one Undo. An English neighbour is a
            // separate edit and never joins the atomic kana history unit.
            if(psram_available) {
                assert(source.new_program(structured ? ProgramSourceMode::Structured : ProgramSourceMode::ClassicNumbered));
                if(structured)assert(source.replace_source_rows(0,0,&initial,1));
                else assert(source.set_line(10,initial));
                assert(source.set_dirty(false));dirty=false;configure();
                keys({0xd5,input_hotkeys::ToggleKana,'n','i','h','o','n','g','o',13,input_hotkeys::ToggleKana,'X',0x84,0x84,0x89,Run});
                FullScreenEditor undo(source,name,sizeof(name),dirty);
                assert(undo.run().action==EditorExitAction::Run);
                assert(text_at(source)=="REM にほんご");
            }
        }
    }

    // All Runtime/Editor combinations preserve working source/Undo while a
    // submenu changes only the editor viewport in place, including preedit.
    for(auto runtime:{TextScreenMode::Legacy,TextScreenMode::Text16}) {
        for(auto display:{TextScreenMode::Legacy,TextScreenMode::Text16}) {
          for(bool structured:{false,true}) {
            configure();psram::test_set_available(true);
            runtime_screen::default_mode=runtime;runtime_screen::editor_mode=display;
            assert(runtime_screen::set(runtime));
            ProgramStore source;source.set_root(root.c_str());assert(source.initialize(ProgramStorageMode::InternalRam));
            assert(source.new_program(structured?ProgramSourceMode::Structured:ProgramSourceMode::ClassicNumbered));
            const char* rows[]={"REM A","REM B"};
            if(structured)assert(source.replace_source_rows(0,0,rows,2));
            else {assert(source.set_line(10,rows[0]));assert(source.set_line(20,rows[1]));}
            assert(source.set_dirty(false));const auto revision=source.revision();
            char name[80]="SWITCH.BAS";bool dirty=false;
            keys({0xd5,input_hotkeys::ToggleKana,'n','i',0xd2,13,display==TextScreenMode::Legacy?0xb6:0xb5,13,0xb1,0xb1,Run});
            bool preview_kept=false;
            ui_before_key=[&] {
                if(editor_key_index==8) {
                    const auto changed_display=display==TextScreenMode::Legacy?TextScreenMode::Text16:TextScreenMode::Legacy;
                    assert(runtime_screen::current==changed_display);
                    const auto& row=changed_display==TextScreenMode::Text16?ui_text16_rows[0]:ui_rows[3];
                    preview_kept=row.text.find("REM Aに")!=std::string::npos;
                    assert(source.revision()==revision&&!source.is_dirty());
                    assert(editor_last_cursor_column==(structured?7:12)+5+
                        (changed_display==TextScreenMode::Text16?2:1));
                }
            };
            FullScreenEditor switching(source,name,sizeof(name),dirty);
            assert(switching.run().action==EditorExitAction::Run);ui_before_key=nullptr;
            assert(preview_kept&&text_at(source)=="REM A"&&!dirty&&!source.is_dirty());
            assert(runtime_screen::current==runtime);
          }
        }
    }

    // RUN must offer a transaction choice, with Return retaining preedit.
    configure();ProgramStore source;source.set_root(root.c_str());
    assert(source.initialize(ProgramStorageMode::InternalRam));
    assert(source.new_program(ProgramSourceMode::Structured));const char* initial="REM ";
    assert(source.replace_source_rows(0,0,&initial,1));assert(source.set_dirty(false));
    char name[80]="PENDING.BAS";bool dirty=false;
    keys({0xd5,input_hotkeys::ToggleKana,'k','a',Run,13,Run,0xb5,0xb5,13});
    bool guard=false,return_kept=false;
    ui_before_key=[&] {
        if(editor_key_index==5) {
            guard=std::find(ui_popup_texts.begin(),ui_popup_texts.end(),"PENDING INPUT")!=ui_popup_texts.end();
            assert(text_at(source)==initial);
        }
        if(editor_key_index==6)return_kept=ui_text16_rows[0].text.find("REM か")!=std::string::npos;
    };
    FullScreenEditor guarded(source,name,sizeof(name),dirty);
    assert(guarded.run().action==EditorExitAction::Run);ui_before_key=nullptr;
    assert(guard&&return_kept&&text_at(source)=="REM か"&&dirty);

    // RUN opens the guard directly: Esc returns to its editor owner, and an
    // Esc repeat cannot cancel preedit or exit that owner. The next Enter
    // commits once and an independent RUN can then execute it.
    configure();assert(source.new_program(ProgramSourceMode::Structured));
    assert(source.replace_source_rows(0,0,&initial,1));assert(source.set_dirty(false));dirty=false;
    keys({0xd5,input_hotkeys::ToggleKana,'k','a',Run,0xb1,0xb1,13,Run});
    platform::host_key_repeats.resize(editor_keys.size());
    platform::host_key_repeats[6]=true;
    std::size_t guard_draw_count=0;
    ui_before_key=[&] {
        if(editor_key_index==5)guard_draw_count=ui_popup_texts.size();
        if(editor_key_index==6||editor_key_index==7) {
            assert(ui_popup_texts.size()==guard_draw_count);
            assert(ui_text16_rows[0].text.find("REM か")!=std::string::npos);
            assert(text_at(source)==initial&&!dirty&&!source.is_dirty());
        }
    };
    FullScreenEditor run_back(source,name,sizeof(name),dirty);
    assert(run_back.run().action==EditorExitAction::Run);ui_before_key=nullptr;
    assert(text_at(source)=="REM か"&&dirty);

    // A popup activation and a filename dialog share physical event ownership.
    // The opening Enter repeat cannot accept a name; cancelling Esc repeat
    // cannot leave the editor or steal the next independent MENU press.
    configure();assert(source.new_program(ProgramSourceMode::Structured));
    assert(source.replace_source_rows(0,0,&initial,1));assert(source.set_dirty(false));dirty=false;
    const auto dialog_revision=source.revision();
    keys({0xd2,0xb6,0xb6,0xb6,0xb6,13,13,'Z',0xb1,0xb1,0xd2,0xb1,Run});
    platform::host_key_repeats.resize(editor_keys.size());
    platform::host_key_repeats[6]=platform::host_key_repeats[9]=true;
    bool repeat_stayed_in_dialog=false,cancel_stayed_in_editor=false,fresh_menu=false;
    std::size_t menu_restore_draw_count=0;
    ui_before_key=[&] {
        if(editor_key_index==7)repeat_stayed_in_dialog=ui_rows[0].text=="SAVE PROGRAM AS";
        if(editor_key_index==10) {
            cancel_stayed_in_editor=ui_rows[0].text.find("CPB v")==0;
            menu_restore_draw_count=ui_popup_texts.size();
        }
        if(editor_key_index==11) {
            // Incremental rendering paints the footer before item rows. Both
            // title and footer must belong to this newly opened menu.
            const auto first=ui_popup_texts.begin()+menu_restore_draw_count;
            fresh_menu=std::find(first,ui_popup_texts.end(),"EDITOR MENU")!=ui_popup_texts.end() &&
                std::find(first,ui_popup_texts.end(),"UP/DOWN ENTER ESC BACK")!=ui_popup_texts.end();
        }
    };
    FullScreenEditor dialog_handoff(source,name,sizeof(name),dirty);
    assert(dialog_handoff.run().action==EditorExitAction::Run);ui_before_key=nullptr;
    assert(repeat_stayed_in_dialog);
    assert(cancel_stayed_in_editor);
    assert(fresh_menu);
    assert(source.revision()==dialog_revision&&!dirty&&std::string(name)=="PENDING.BAS");

    // Save also uses the pending guard: Return preserves preedit, Commit saves
    // one atomic insertion, and Cancel Input saves the original source.
    for(int choice:{30,31}) {
        configure();assert(source.new_program(ProgramSourceMode::Structured));
        assert(source.replace_source_rows(0,0,&initial,1));
        const char* basename=choice==30?"SAVECOMMIT":"SAVECANCEL";
        assert(source.save(basename));std::snprintf(name,sizeof(name),"%s.BAS",basename);dirty=false;
        keys({0xd5,input_hotkeys::ToggleKana,'k','a',0xd2,0xb6,0xb6,0xb6,13,13,0xd2,0xb6,0xb6,0xb6,13,0xb5});
        if(choice==30)editor_keys.push_back(0xb5);
        editor_keys.insert(editor_keys.end(),{13,Run});
        FullScreenEditor pending_save(source,name,sizeof(name),dirty);
        assert(pending_save.run().action==EditorExitAction::Run);
        assert(text_at(source)==(choice==30?"REM か":"REM ")&&!dirty&&!source.is_dirty());
        assert(source.load(basename)&&text_at(source)==(choice==30?"REM か":"REM "));
    }

    // A genuinely empty document has no insertion position: reject typing
    // visibly, then allow the existing Insert Line workflow to create one.
    for(bool structured:{false,true}) {
        configure();assert(source.new_program(structured?ProgramSourceMode::Structured:ProgramSourceMode::ClassicNumbered));
        assert(source.set_dirty(false));dirty=false;const auto empty_revision=source.revision();
        std::vector<int> empty={input_hotkeys::ToggleKana,'a',Run};keys(empty);bool rejected=false;
        ui_before_key=[&] {
            if(editor_key_index==2) {
                rejected=ui_rows[37].text=="PROGRAM EMPTY - INSERT LINE FIRST";
                assert(source.size()==0&&source.revision()==empty_revision&&!source.is_dirty());
            }
        };
        FullScreenEditor empty_editor(source,name,sizeof(name),dirty);
        assert(empty_editor.run().action==EditorExitAction::Run);ui_before_key=nullptr;
        assert(rejected&&!dirty&&source.size()==0);
        configure();std::vector<int> insert={0x85};
        if(!structured)insert.insert(insert.end(),{'1','0',13});
        insert.insert(insert.end(),{input_hotkeys::ToggleKana,'a',13,Run});keys(std::move(insert));
        FullScreenEditor new_row(source,name,sizeof(name),dirty);
        assert(new_row.run().action==EditorExitAction::Run);
        assert(source.size()==1&&text_at(source)=="あ"&&dirty);
    }

    // Failed byte-capacity commit never executes the following navigation
    // command, never loses preedit, and never writes a partial codepoint.
    configure();assert(source.new_program(ProgramSourceMode::Structured));
    const auto capacity=source.line_length_capacity();const std::string full="REM "+std::string(capacity-6,'A');
    const char* full_row=full.c_str();assert(source.replace_source_rows(0,0,&full_row,1));assert(source.set_dirty(false));dirty=false;
    const auto revision=source.revision();
    keys({0xd5,input_hotkeys::ToggleKana,'n','i',0xb4,0x81,0xb1,Run});
    bool failed=false;
    ui_before_key=[&] {
        if(editor_key_index==5||editor_key_index==6) {
            failed=ui_rows[37].text.find("LINE TOO LONG")!=std::string::npos;
            assert(source.revision()==revision&&!source.is_dirty()&&!dirty);
            assert(ui_rows[36].text.find("Kana Kanji PENDING")!=std::string::npos);
            assert(ui_rows[1].text.find("Col:"+std::to_string(full.size()+1))!=std::string::npos);
        }
    };
    FullScreenEditor failed_insert(source,name,sizeof(name),dirty);
    assert(failed_insert.run().action==EditorExitAction::Run);ui_before_key=nullptr;
    assert(failed&&text_at(source)==full&&!dirty);

    // Ordinary F1 saves through the same transaction as the Editor menu.
    // Repeats cannot save twice, and a saved source keeps its input mode.
    configure();assert(source.new_program(ProgramSourceMode::Structured));
    assert(source.replace_source_rows(0,0,&initial,1));assert(source.save("F1SAVE"));
    std::strcpy(name,"F1SAVE.BAS");dirty=false;
    keys({0xd5,'X',0x81,0x81,Run});
    platform::host_key_repeats.resize(editor_keys.size());platform::host_key_repeats[3]=true;
    bool save_bar=false;
    ui_before_key=[&] {
        save_bar=save_bar || ui_rows[39].text=="F1 SAVE  F2 FIND  F3 NEXT  F4 UNDO  F5 INSERT LINE";
        if(editor_key_index==3) storage_save_allowed=false;
        if(editor_key_index>=3) {
            assert(ui_rows[37].text.find("SAVED")!=std::string::npos);
            assert(!dirty&&!source.is_dirty());
        }
    };
    FullScreenEditor f1_save(source,name,sizeof(name),dirty);
    assert(f1_save.run().action==EditorExitAction::Run);ui_before_key=nullptr;storage_save_allowed=true;
    assert(save_bar&&text_at(source)=="REM X"&&!dirty&&!source.is_dirty());
    assert(contents(root+"F1SAVE.BAS").find("REM X")!=std::string::npos);
    assert(editor_preferences::input_mode==kana_input::Mode::English);

    // Save failure retains the current edit, filename and dirty state.
    configure();assert(source.new_program(ProgramSourceMode::Structured));
    assert(source.replace_source_rows(0,0,&initial,1));assert(source.save("F1FAIL"));
    std::strcpy(name,"F1FAIL.BAS");dirty=false;storage_save_allowed=false;
    keys({0xd5,'X',0x81,Run});
    FullScreenEditor f1_fail(source,name,sizeof(name),dirty);
    assert(f1_fail.run().action==EditorExitAction::Run);storage_save_allowed=true;
    assert(text_at(source)=="REM X"&&dirty&&source.is_dirty());
    assert(std::string(name)=="F1FAIL.BAS"&&contents(root+"F1FAIL.BAS").find("REM X")==std::string::npos);

    // An unnamed document uses the existing filename dialog. Its opening F1
    // repeat cannot enter text, and cancellation keeps source and filename.
    configure();assert(source.new_program(ProgramSourceMode::Structured));
    assert(source.replace_source_rows(0,0,&initial,1));assert(source.set_dirty(false));
    std::strcpy(name,"UNTITLED");dirty=false;
    keys({0xd5,'X',0x81,0x81,0xb1,0xb1,Run});
    platform::host_key_repeats.resize(editor_keys.size());
    platform::host_key_repeats[3]=platform::host_key_repeats[5]=true;
    bool f1_dialog=false;
    ui_before_key=[&] { if(editor_key_index==4) f1_dialog=ui_rows[0].text=="SAVE PROGRAM AS"; };
    FullScreenEditor f1_cancel(source,name,sizeof(name),dirty);
    assert(f1_cancel.run().action==EditorExitAction::Run);ui_before_key=nullptr;
    assert(f1_dialog&&text_at(source)=="REM X"&&dirty&&std::string(name)=="UNTITLED");

    // F6 protocol normalization, CFG failure, and an independent F6 code do
    // not change the display or source. English keeps the selected script.
    configure();persistence.allowed=false;
    keys({0x81,input_hotkeys::ToggleKana,0x86,Run});platform::host_key_shifts={true,false,true,false};
    bool cfg_failure=false;
    ui_before_key=[&] {
        cfg_failure=cfg_failure||ui_rows[37].text.find("CFG SAVE FAILED")!=std::string::npos;
        if(editor_key_index==1) {
            assert(editor_preferences::input_mode==kana_input::Mode::English);
            assert(editor_preferences::last_kana_mode==kana_input::Mode::Katakana);
        }
    };
    FullScreenEditor function_keys(source,name,sizeof(name),dirty);
    assert(function_keys.run().action==EditorExitAction::Run);ui_before_key=nullptr;
    assert(cfg_failure&&persistence.calls==3&&editor_preferences::input_mode==kana_input::Mode::Katakana);
}
static void stage8_tests(const std::string& root) {
    using namespace rmb;using namespace input_hotkeys;
    ime_test_fixture::bind();
    // Earlier REPL run fixtures retain the optional compiled cache after their
    // owner goes out of scope. Release that test-only cache before absence tests.
    psram::release(psram::Client::CompiledCache);
    assert(psram::active_client_count()==0);
    editor_preferences::save=[](TextScreenMode,kana_input::Mode,kana_input::Mode,void*){return true;};
    for(auto runtime:{TextScreenMode::Legacy,TextScreenMode::Text16})
    for(auto display:{TextScreenMode::Legacy,TextScreenMode::Text16})
    for(bool structured:{false,true}) for(bool memory:{false,true}) {
        psram::test_set_available(memory);assert(psram::info().available==memory);runtime_screen::default_mode=runtime;runtime_screen::editor_mode=display;
        assert(runtime_screen::set(runtime));editor_preferences::input_mode=editor_preferences::last_kana_mode=kana_input::Mode::KanaKanji;
        ProgramStore source;source.set_root(root.c_str());assert(source.initialize(ProgramStorageMode::InternalRam));
        assert(source.new_program(structured?ProgramSourceMode::Structured:ProgramSourceMode::ClassicNumbered));
        const char* initial="REM ";
        if(structured)assert(source.replace_source_rows(0,0,&initial,1));else assert(source.set_line(10,initial));
        assert(source.set_dirty(false));const auto revision=source.revision();
        char name[80]="STAGE8.BAS";bool dirty=false;
        std::vector<int> events={0xd5,'n','i','h','o','n','g','o',0x82,0x83,0x84,0x85,0x81,' ',0x86,' ',13,13,0x84,0x89,Run};
        keys(events);platform::host_key_repeats.resize(events.size());platform::host_key_repeats[17]=true;
        bool candidate_seen=false,one_undo=false;
        int candidate_body_draws=0,candidate_status_draws=0;
        platform::ime_terminal=true;platform::ime_serial.clear();
        ui_before_key=[&] {
            const auto index=editor_key_index;
            if(index<=16) {
                assert(source.revision()==revision && !source.is_dirty() && !dirty);
                std::int32_t line;const char* text;std::size_t n;assert(source.read_line_text(0,line,text,n));assert(std::string(text,n)==initial);
            }
            if(index==14) {
                for(const auto& label:ui_popup_texts) if(label.find("日本語")!=std::string::npos)candidate_seen=true;
                assert(ui_rows[38].text.empty() && ui_rows[39].text=="F1 HIRA F2 KATA F3 H-KANA F4 F-ALPHA F5 H-ALPHA");
                candidate_body_draws=editor_body_row_draws;
                candidate_status_draws=editor_status_row_draws;
            }
            if(index==15 || index==16) {
                // Candidate-only events keep the source viewport and status
                // rows; a full Editor render would redraw both.
                assert(editor_body_row_draws==candidate_body_draws);
                assert(editor_status_row_draws==candidate_status_draws);
            }
            if(index==18) one_undo=ui_rows[1].text.find(memory?"U:1 R:0":"U:0 R:0")!=std::string::npos;
        };
        FullScreenEditor editor(source,name,sizeof(name),dirty);assert(editor.run().action==EditorExitAction::Run);ui_before_key=nullptr;
        std::int32_t line;const char* text;std::size_t n;assert(source.read_line_text(0,line,text,n));assert(std::string(text,n)=="REM 日本語");
        assert(candidate_seen && one_undo && dirty && source.is_dirty());
        assert(platform::ime_serial.find(">1 日本語")!=std::string::npos);
        assert(editor_preferences::input_mode==kana_input::Mode::KanaKanji && editor_preferences::last_kana_mode==kana_input::Mode::KanaKanji);
        assert(runtime_screen::current==runtime);
    }
    // Real Editor event routing consumes MCU page codes before source
    // navigation. Candidate movement leaves source/dirty/undo unchanged.
    for(bool structured:{false,true}) {
        editor_preferences::input_mode=kana_input::Mode::KanaKanji;
        ProgramStore page_source;page_source.set_root(root.c_str());assert(page_source.initialize(ProgramStorageMode::InternalRam));
        assert(page_source.new_program(structured?ProgramSourceMode::Structured:ProgramSourceMode::ClassicNumbered));
        const char* row="REM ";
        if(structured) assert(page_source.replace_source_rows(0,0,&row,1));else assert(page_source.set_line(10,row));
        page_source.set_dirty(false);const auto revision=page_source.revision();
        char filename[80]="PAGE.BAS";bool changed=false;
        keys({0xd5,'k','o','u',' ',0xd7,0xd6,13,Run});
        platform::ime_terminal=true;platform::ime_serial.clear();
        ui_before_key=[&] {
            if(editor_key_index<=7) assert(page_source.revision()==revision && !page_source.is_dirty() && !changed);
        };
        FullScreenEditor page_editor(page_source,filename,sizeof(filename),changed);
        assert(page_editor.run().action==EditorExitAction::Run);ui_before_key=nullptr;
        assert(platform::ime_serial.find("CANDIDATES 9-16 / 93")!=std::string::npos);
        std::int32_t number;const char* text;std::size_t bytes;
        assert(page_source.read_line_text(0,number,text,bytes));
        kana_dictionary::Page first;assert(kana_dictionary::search("こう",0,first)==kana_dictionary::Status::Ready);
        assert(std::string(text,bytes)==std::string("REM ")+first.text[0] && changed);
    }
    // MENU freezes selected candidate; choosing a new input mode explicitly
    // asks Commit/Cancel/Return. Commit is one undo operation before settings.
    psram::test_set_available(true);runtime_screen::editor_mode=TextScreenMode::Text16;
    ProgramStore source;source.set_root(root.c_str());assert(source.initialize(ProgramStorageMode::InternalRam));
    assert(source.new_program(ProgramSourceMode::Structured));const char* initial="REM ";assert(source.replace_source_rows(0,0,&initial,1));
    char name[80]="MODE.BAS";bool dirty=false;editor_preferences::input_mode=kana_input::Mode::KanaKanji;
    keys({0xd5,'n','i','h','o','n','g','o',' ',0xd2,0xb6,13,0xb5,0xb5,0xb5,13,0xb5,0xb5,13,Run});
    FullScreenEditor change(source,name,sizeof(name),dirty);assert(change.run().action==EditorExitAction::Run);
    std::int32_t line;const char* text;std::size_t n;assert(source.read_line_text(0,line,text,n));assert(std::string(text,n)=="REM 日本語");
    assert(editor_preferences::input_mode==kana_input::Mode::English);
    // Guarded Save/Save As commits the selected candidate once; Cancel keeps
    // the original source. Reload checks the actual persisted UTF-8 bytes.
    for(bool save_as:{false,true}) for(bool commit:{false,true}) {
        assert(source.new_program(ProgramSourceMode::Structured));
        assert(source.replace_source_rows(0,0,&initial,1));
        const char* basename=save_as?"IME_AS_OLD":"IME_SAVE";
        assert(source.save(basename));std::snprintf(name,sizeof(name),"%s.BAS",basename);dirty=false;
        editor_preferences::input_mode=kana_input::Mode::KanaKanji;
        std::vector<int> events={0xd5,'n','i','h','o','n','g','o',' ',0xd2,0xb6,0xb6,0xb6};
        if(save_as)events.push_back(0xb6);
        events.insert(events.end(),{13,0xb5});if(commit)events.push_back(0xb5);
        events.push_back(13);
        if(save_as)events.insert(events.end(),{0xb7,'I','M','E','_','A','S','_',commit?'C':'X',13});
        events.push_back(Run);keys(std::move(events));
        FullScreenEditor saved(source,name,sizeof(name),dirty);assert(saved.run().action==EditorExitAction::Run);
        assert(!dirty&&!source.is_dirty());
        assert(source.load(name));assert(source.read_line_text(0,line,text,n));
        assert(std::string(text,n)==(commit?"REM 日本語":"REM "));
    }
    platform::ime_terminal=false;
    ime_test_fixture::unbind();editor_preferences::input_mode=kana_input::Mode::English;editor_preferences::last_kana_mode=kana_input::Mode::Hiragana;
    editor_preferences::save=nullptr;
    std::puts("Stage 8 production Editor / display+language+PSRAM matrix / undo / menu mode guard PASS");
}

void stage9_input_context_tests(const std::string& root) {
    using namespace rmb;
    using kana_input::Mode;
    ime_test_fixture::bind();
    const auto prompt=[&] {
        char input[224]{};
        keys({'L','I','S','T',13});
        assert(LineEditor::read(input,sizeof(input),nullptr,nullptr,
            InputPolicy::for_context(InputContext::BasicPrompt))==4);
        assert(std::string(input)=="LIST");
        assert(editor_preferences::input_mode==Mode::KanaKanji);
        assert(program_input_preferences::input_mode==Mode::Katakana);
    };
    for(auto runtime:{TextScreenMode::Legacy,TextScreenMode::Text16})
    for(auto display:{TextScreenMode::Legacy,TextScreenMode::Text16})
    for(bool classic:{false,true}) {
        psram::test_set_available(true);
        Repl repl;repl.program_.set_root(root.c_str());
        assert(repl.program_.initialize(ProgramStorageMode::InternalRam));
        repl.settings_.runtime_screen=runtime;repl.settings_.editor_screen=display;
        repl.settings_.input_mode=repl.settings_.last_kana_mode=Mode::KanaKanji;
        repl.settings_.program_input_mode=Mode::Katakana;
        repl.settings_.program_last_kana_mode=Mode::Katakana;
        repl.apply_settings();
        const auto set_program=[&](const std::vector<std::string>& lines) {
            assert(repl.program_.new_program(classic?ProgramSourceMode::ClassicNumbered:ProgramSourceMode::Structured));
            int number=10;
            for(const auto& line:lines) {
                if(classic)assert(repl.program_.set_line(number,line.c_str()));
                else {const char* text=line.c_str();assert(repl.program_.replace_source_rows(repl.program_.size(),0,&text,1));}
                number+=10;
            }
        };
        set_program({"REM "});assert(repl.program_.set_dirty(false));
        char filename[80]="INPUT_CONTEXT.BAS";bool dirty=false;
        keys({0xd5,'a',0x84,13,input_hotkeys::Run});
        FullScreenEditor editor(repl.program_,filename,sizeof(filename),dirty);
        assert(editor.run().action==EditorExitAction::Run);
        std::int32_t number;const char* text;std::size_t length;
        assert(repl.program_.read_line_text(0,number,text,length));assert(std::string(text,length)=="REM ａ");
        prompt();
        // Reopening starts a fresh Hiragana form while retaining Kana Kanji.
        keys({0xd5,'a',13,input_hotkeys::Run});
        FullScreenEditor reopening(repl.program_,filename,sizeof(filename),dirty);
        assert(reopening.run().action==EditorExitAction::Run);
        assert(repl.program_.read_line_text(0,number,text,length));assert(std::string(text,length)=="REM ａあ");
        prompt();
        // Completed stem+okuri is a single actual Editor insertion/Undo item.
        set_program({"REM "});assert(repl.program_.set_dirty(false));dirty=false;
        keys({0xd5,'t','a','b','e','r','u',' ',13,0x84,0x89,input_hotkeys::Run});
        bool undo_ok=false,redo_ok=false;
        ui_before_key=[&] {
            if(editor_key_index==10 || editor_key_index==11) {
                assert(repl.program_.read_line_text(0,number,text,length));
                if(editor_key_index==10)undo_ok=std::string(text,length)=="REM ";
                else redo_ok=std::string(text,length)=="REM 食べる";
            }
        };
        FullScreenEditor okuri(repl.program_,filename,sizeof(filename),dirty);
        assert(okuri.run().action==EditorExitAction::Run);ui_before_key=nullptr;
        assert(undo_ok && redo_ok);prompt();

        set_program({"INPUT A$","INPUT N#","PRINT A$;\":\";N#","END"});
        keys({'a',13,13,'-','1','.','2','5','E','+','2',13});output.clear();repl.run_program();
        assert(output.find("ア:-125\r\n")!=std::string::npos);prompt();
        set_program({"INPUT A$","END"});keys({0xb1});output.clear();repl.run_program();
        assert(output.find("BREAK")!=std::string::npos);prompt();
        set_program({"INPUT N#","END"});keys({0xb1});output.clear();repl.run_program();
        assert(output.find("BREAK")!=std::string::npos);prompt();
        set_program({"END"});keys({});repl.run_program();prompt();
        set_program({"STOP"});keys({});repl.run_program();prompt();
        set_program({"A=1/0"});keys({});output.clear();repl.run_program();
        assert(output.find("ZERO")!=std::string::npos);prompt();
        set_program({"GOTO 10"});
        if(!classic)set_program({"DO","LOOP"});
        interrupt_run=true;repl.run_program();interrupt_run=false;prompt();
        if(classic)set_program({"ON ERROR GOTO 50","A=1/0","PRINT \"HANDLED\"","END","RESUME NEXT"});
        else set_program({"TRY","A=1/0","CATCH","PRINT \"CAUGHT\"","END TRY","END"});
        output.clear();repl.run_program();
        assert(output.find(classic?"HANDLED":"CAUGHT")!=std::string::npos);prompt();

        // Cancelling real INPUT does not publish a blank answer or a partial
        // numeric response into the transactional Direct variable state.
        char assign[]="A$=\"KEPT\"";repl.process_line(assign);
        keys({0xb1});char answer[]="INPUT A$";output.clear();repl.process_line(answer);
        assert(output.find("BREAK")!=std::string::npos);
        char show[]="PRINT A$";output.clear();repl.process_line(show);
        assert(output.find("KEPT\r\n")!=std::string::npos);prompt();

        // Hardware feedback adds Ctrl+Space independently of saved initial
        // modes. Exercise actual Editor and compiler/VM INPUT owners across
        // both BASIC modes and every Runtime/Editor display combination.
        editor_preferences::input_mode=Mode::English;
        set_program({"REM "});assert(repl.program_.set_dirty(false));dirty=false;
        const auto revision=repl.program_.revision();
        constexpr int toggle=input_hotkeys::ToggleKana;
        keys({0xd5,toggle,'t','a','b','e','r','u',' ',toggle,toggle,toggle,' ',13,0x84,0x89,input_hotkeys::Run});
        platform::host_key_repeats.resize(editor_keys.size());
        platform::host_key_repeats[10]=true;
        bool english_reading_kept=false,repeat_kept=false,toggle_undo=false,toggle_redo=false;
        ui_before_key=[&] {
            if(editor_key_index==10 || editor_key_index==11 || editor_key_index==12) {
                assert(repl.program_.read_line_text(0,number,text,length));
                assert(std::string(text,length)=="REM " && repl.program_.revision()==revision);
                assert(!dirty && !repl.program_.is_dirty());
                if(editor_key_index==10) english_reading_kept=editor_preferences::input_mode==Mode::English;
                if(editor_key_index==11) repeat_kept=editor_preferences::input_mode==Mode::English;
                if(editor_key_index==12) assert(editor_preferences::input_mode==Mode::KanaKanji);
            }
            if(editor_key_index==15 || editor_key_index==16) {
                assert(repl.program_.read_line_text(0,number,text,length));
                if(editor_key_index==15)toggle_undo=std::string(text,length)=="REM ";
                else toggle_redo=std::string(text,length)=="REM 食べる";
            }
        };
        FullScreenEditor toggled(repl.program_,filename,sizeof(filename),dirty);
        assert(toggled.run().action==EditorExitAction::Run);ui_before_key=nullptr;
        assert(english_reading_kept && repeat_kept && toggle_undo && toggle_redo);
        assert(editor_preferences::input_mode==Mode::KanaKanji);
        assert(program_input_preferences::input_mode==Mode::Katakana);
        prompt();

        program_input_preferences::input_mode=Mode::English;
        set_program({"INPUT A$","INPUT N#","PRINT A$;\":\";N#","END"});
        keys({toggle,'t','a','b','e','r','u',' ',13,13,toggle,'-','1','.','2','5','E','+','2',13});
        output.clear();repl.run_program();
        assert(output.find("食べる:-125\r\n")!=std::string::npos);
        assert(program_input_preferences::input_mode==Mode::KanaKanji);
        assert(editor_preferences::input_mode==Mode::KanaKanji);
        // The numeric INPUT did not change the text INPUT owner's saved mode.
        repl.settings_.program_input_mode=repl.settings_.program_last_kana_mode=Mode::Katakana;
        repl.apply_settings();prompt();

        // Direct BASIC INPUT uses the same typed input policy and hotkey.
        program_input_preferences::input_mode=Mode::English;
        keys({toggle,'t','a','b','e','r','u',' ',13,13});
        char direct_answer[]="INPUT A$";output.clear();repl.process_line(direct_answer);
        output.clear();repl.process_line(show);
        assert(output.find("食べる\r\n")!=std::string::npos);
        repl.settings_.program_input_mode=repl.settings_.program_last_kana_mode=Mode::Katakana;
        repl.apply_settings();prompt();
        assert(runtime_screen::current==runtime);
    }
    editor_preferences::input_mode=program_input_preferences::input_mode=Mode::English;
    editor_preferences::last_kana_mode=program_input_preferences::last_kana_mode=Mode::Hiragana;
    ime_test_fixture::unbind();
    std::puts("Stage 9 production Editor / INPUT / VM return paths / English-start prompt + Ctrl+Space: PASS");
}

int main() {
    using namespace rmb;
    using namespace rmb::input_hotkeys;
    char temp[]="/tmp/cpb-editor-workflow-XXXXXX";assert(mkdtemp(temp));
    const std::string root=std::string(temp)+"/";
    for (int backend=0;backend<3;++backend) {
        psram::test_set_available(backend!=0);
        Repl repl;repl.program_.set_root(root.c_str());
        assert(repl.program_.initialize(backend==2?ProgramStorageMode::SdCard:ProgramStorageMode::InternalRam));
        assert(repl.program_.new_program(ProgramSourceMode::Structured));
        const char* rows[]={"PRINT 123"};assert(repl.program_.replace_source_rows(0,0,rows,1));
        assert(repl.program_.save("EDITOR"));repl.set_current_filename("EDITOR.BAS",false);
        const auto file=contents(root+"EDITOR.BAS");
        char filename[80]="EDITOR.BAS";bool dirty=false;
        keys({0xd5,'4',Run});storage_save_allowed=false;
        FullScreenEditor editor(repl.program_,filename,sizeof(filename),dirty);
        const auto result=editor.run();assert(result.action==EditorExitAction::Run);
        assert(dirty&&repl.program_.is_dirty());assert(contents(root+"EDITOR.BAS")==file);
        std::int32_t number=0;std::size_t length=0;const char* text=nullptr;
        assert(repl.program_.read_line_text(0,number,text,length));assert(std::string(text)=="PRINT 1234");
        // Prompt Run uses the same run_program route as the RUN command.
        keys({Run});char input[224]={};output.clear();
        assert(LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==0);
        assert(repl.handle_prompt_special(LineEditor::last_special_key()));
        assert(output.find("1234\r\n")!=std::string::npos);
        char run[]="RUN";output.clear();repl.process_line(run);assert(output.find("1234\r\n")!=std::string::npos);
        repl.program_dirty_=true;
        // Actual REPL editor exit action is consumed only after menu cleanup.
        keys({Editor,0xd5,'5',Run});output.clear();
        assert(LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==0);
        assert(repl.handle_prompt_special(LineEditor::last_special_key()));
        assert(output.find("12345\r\n")!=std::string::npos);
        assert(repl.program_dirty_&&repl.program_.is_dirty());
        assert(contents(root+"EDITOR.BAS")==file);
        storage_save_allowed=true;

        // Real compile error and its existing revision/mode guarded location.
        assert(repl.program_.new_program(ProgramSourceMode::Structured));
        const char* bad[]={"PRINT 1","PRINT ("};assert(repl.program_.replace_source_rows(0,0,bad,2));
        repl.set_current_filename("UNTITLED",false);
        keys({Run});output.clear();char edit[]="EDIT";repl.process_line(edit);
        assert(repl.compile_error_location_==2);
        assert(repl.compile_error_revision_==repl.program_.revision());
        bool focused=false,header=false,help=false;
        keys({0xb1});ui_before_key=[&] {
            focused=focused||ui_rows[1].text.find("ROW:2 ")==0;
            header=header||ui_rows[0].text.find("CPB v" RMB_VERSION)==0;
            help=help||(ui_rows[2].text.size()<=53&&ui_rows[2].text.find("ALT+R RUN")!=std::string::npos);
        };
        assert(repl.handle_prompt_special(Editor));assert(focused&&header&&help);
        ui_before_key=nullptr;
        // Stale locations are discarded by the same EDIT path.
        assert(repl.program_.new_program(ProgramSourceMode::ClassicNumbered));
        assert(repl.program_.set_line(10,"PRINT 7"));repl.set_current_filename("UNTITLED",false);
        keys({Run});output.clear();assert(repl.handle_prompt_special(Editor));
        assert(repl.compile_error_location_==0&&output.find("7\r\n")!=std::string::npos);

        bool menu=false;keys({ControlCenter,0xb1});
        assert(LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==0);
        ui_before_key=[&] {
            for (const auto& row : ui_rows)
                menu=menu||row.text.find("CONTROL CENTER")!=std::string::npos;
        };
        assert(repl.handle_prompt_special(LineEditor::last_special_key()));assert(menu);ui_before_key=nullptr;
        keys({0xb1});char command[]="MENU";repl.process_line(command);
        assert(!repl.handle_prompt_special(Match));
        assert(!repl.handle_prompt_special(Outdent));
        // Model-level Outdent/match also execute against each real backend.
        assert(repl.program_.new_program(ProgramSourceMode::Structured));
        const char* block[]={"    IF 1 THEN","    PRINT 1","END IF"};
        for (std::size_t i=0;i<3;++i) assert(repl.program_.replace_source_rows(i,0,block+i,1));
        ProgramStoreEditorDocument doc(repl.program_);EditorModel model(doc);
        assert(model.begin());assert(model.outdent());assert(model.matching_block());
        assert(model.current_index()==2);assert(model.matching_block()&&model.current_index()==0);

        // Page navigation runs the real System Information menu and preserves
        // source/dirty state. Every required diagnostic fits the LCD body.
        const auto revision = repl.program_.revision();
        const auto source_dirty = repl.program_.is_dirty();
        bool resources=false,hardware=false,uptime=false,owner=false,usb=false;
        bool msc=false,program_backend=false,keyboard_timing=false;
        keys({0xb7,0xb7,0xb7,0xb7,0xb4,13});
        ui_before_key=[&] {
            for (std::size_t row=0;row<ui_rows.size();++row) {
                const auto& text=ui_rows[row].text;
                resources=resources||text.find("SYSTEM INFORMATION 1/")!=std::string::npos;
                hardware=hardware||text.find("SYSTEM INFORMATION 2/")!=std::string::npos;
                uptime=uptime||text.find("Uptime")!=std::string::npos;
                owner=owner||text.find("SD owner")!=std::string::npos;
                usb=usb||text.find("USB device")!=std::string::npos;
                msc=msc||text.find("USB MSC")!=std::string::npos;
                program_backend=program_backend||text.find("Program Storage")!=std::string::npos;
                keyboard_timing=keyboard_timing||text.find("First key ACK")!=std::string::npos;
                if(text.find("First key ACK")!=std::string::npos) assert(row<38);
            }
        };
        repl.menu_system_info();ui_before_key=nullptr;
        assert(resources&&hardware&&uptime&&owner&&usb&&msc&&program_backend&&keyboard_timing);
        assert(repl.program_.revision()==revision&&repl.program_.is_dirty()==source_dirty);
    }
    // The source viewport and legacy chrome coexist in both languages and
    // all four Runtime/Editor mode combinations, including a scrolled body.
    for(auto runtime : {TextScreenMode::Legacy,TextScreenMode::Text16}) {
        for(auto editor_mode : {TextScreenMode::Legacy,TextScreenMode::Text16}) {
            for(bool structured : {false,true}) {
                psram::test_set_available(true);
                runtime_screen::default_mode=runtime;
                runtime_screen::editor_mode=editor_mode;
                assert(runtime_screen::set(runtime));
                ProgramStore source;source.set_root(root.c_str());
                assert(source.initialize(ProgramStorageMode::InternalRam));
                assert(source.new_program(structured ? ProgramSourceMode::Structured : ProgramSourceMode::ClassicNumbered));
                const char* body="PRINT \"日本語\"";
                for(int i=0;i<24;++i) {
                    if(structured)assert(source.replace_source_rows(i,0,&body,1));
                    else assert(source.set_line((i+1)*10,body));
                }
                assert(source.set_dirty(false));
                const auto revision=source.revision();
                char name[80]="LAYOUT.BAS";bool changed=false,scrolled=false;
                std::vector<int> navigation(20,0xb6);navigation.push_back(Run);
                keys(std::move(navigation));
                ui_before_key=[&] {
                    assert(ui_rows[0].text.find("CPB v" RMB_VERSION)==0);
                    assert(ui_rows[2].text.find("ALT+R RUN")!=std::string::npos);
                    assert(ui_rows[39].text=="F1 SAVE  F2 FIND  F3 NEXT  F4 UNDO  F5 INSERT LINE");
                    if(editor_mode==TextScreenMode::Text16) {
                        assert(ui_text16_rows[0].text.find("日本語")!=std::string::npos);
                        assert(ui_text16_rows[15].text.find("日本語")!=std::string::npos);
                        if(editor_key_index==20) {
                            assert(editor_last_cursor_row==15);
                            scrolled=true;
                        }
                    } else assert(ui_rows[3].text.find("日本語")!=std::string::npos);
                };
                FullScreenEditor editor(source,name,sizeof(name),changed);
                assert(editor.run().action==EditorExitAction::Run);
                ui_before_key=nullptr;
                assert(runtime_screen::current==runtime&&!runtime_screen::editor_active);
                assert(source.revision()==revision&&!source.is_dirty()&&!changed);
                if(editor_mode==TextScreenMode::Text16)assert(scrolled);
            }
        }
    }
    // Actual source backends preserve UTF-8 and untouched invalid bytes across
    // LOAD -> full-screen edit -> SAVE -> LOAD, in independent editor mode.
    runtime_screen::default_mode=TextScreenMode::Legacy;
    runtime_screen::editor_mode=TextScreenMode::Text16;
    assert(runtime_screen::set(TextScreenMode::Legacy));
    for(int backend=0;backend<3;++backend) {
        psram::test_set_available(backend!=0);
        ProgramStore source;source.set_root(root.c_str());
        assert(source.initialize(backend==2 ? ProgramStorageMode::SdCard : ProgramStorageMode::InternalRam));
        assert(source.new_program(ProgramSourceMode::Structured));
        const char* body="PRINT \"ABC日本語XYZ\"";const char* utf8_rows[]={body};
        assert(source.replace_source_rows(0,0,utf8_rows,1));assert(source.save("UTF8EDIT"));assert(source.load("UTF8EDIT"));
        char name[80]="UTF8EDIT.BAS";bool changed=false;
        keys({0xd5,0xb4,0xb4,0xb4,0xb4,0xb4,0x08,0xd4,Run});
        ui_before_key=[] {
            assert(runtime_screen::current==TextScreenMode::Text16);
            assert(ui_rows[0].text.find("CPB v" RMB_VERSION)==0);
            assert(ui_rows[1].text.find("ROW:1 ")==0);
            assert(ui_rows[2].text=="TAB INDENT ALT+U OUTDENT ALT+M MATCH ALT+R RUN ESC");
            assert(ui_rows[38].text=="F6 HIRA/KATA  F7 GOTO  F8 PREV  F9 REDO  F10 DELETE");
            assert(ui_rows[39].text=="F1 SAVE  F2 FIND  F3 NEXT  F4 UNDO  F5 INSERT LINE");
            assert(ui_text16_rows[0].text.find("00001  PRINT ")==0);
            assert(ui_text16_rows[15].text.empty());
            assert(editor_last_cursor_row==0);
        };
        FullScreenEditor utf8_editor(source,name,sizeof(name),changed);
        assert(utf8_editor.run().action==EditorExitAction::Run);ui_before_key=nullptr;
        assert(runtime_screen::current==TextScreenMode::Legacy);
        assert(source.save("UTF8EDIT"));assert(source.load("UTF8EDIT"));
        std::int32_t n=0;std::size_t size=0;const char* result=nullptr;
        assert(source.read_line_text(0,n,result,size));assert(std::string(result)=="PRINT \"ABC日XYZ\"");
        const char invalid[]="REM \xff\xe3\x81 preserved";const char* invalid_rows[]={invalid};
        assert(source.replace_source_rows(0,1,invalid_rows,1));assert(source.save("INVALID"));
        const auto before=contents(root+"INVALID.BAS");
        keys({0xb7,0xb4,Run});FullScreenEditor untouched(source,name,sizeof(name),changed);
        assert(untouched.run().action==EditorExitAction::Run);
        assert(source.save("INVALID"));assert(contents(root+"INVALID.BAS")==before);
    }
    // Configuration round-trip and old/invalid keys preserve safe defaults.
    {
        host_config="[ui]\nstatus=off\n";host_config_backup.clear();
        Repl settings;settings.load_settings();
        assert(settings.settings_.runtime_screen==TextScreenMode::Legacy);
        assert(settings.settings_.editor_screen==TextScreenMode::Legacy);
        settings.settings_.runtime_screen=TextScreenMode::Text16;
        settings.settings_.editor_screen=TextScreenMode::Legacy;
        std::strcpy(settings.settings_.text16_font,"SHINOMIN16.CPF");settings.save_settings();
        Repl restored;restored.load_settings();
        assert(restored.settings_.runtime_screen==TextScreenMode::Text16);
        assert(restored.settings_.editor_screen==TextScreenMode::Legacy);
        assert(std::string(restored.settings_.text16_font)=="SHINOMIN16.CPF");
        restored.apply_settings();
        assert(runtime_screen::current==TextScreenMode::Text16 && runtime_screen::editor_mode==TextScreenMode::Legacy);
        runtime_screen::set(TextScreenMode::Legacy);
        { runtime_screen::Lease run; } // END/error restore the configured mode.
        assert(runtime_screen::current==TextScreenMode::Text16);
        host_config="runtime_screen=UNKNOWN\neditor_screen=UNKNOWN\ntext16_font=../BAD.CPF\n";
        Repl invalid;invalid.load_settings();
        assert(invalid.settings_.runtime_screen==TextScreenMode::Legacy && invalid.settings_.editor_screen==TextScreenMode::Legacy);
        assert(std::string(invalid.settings_.text16_font)=="SHINOGO16.CPF");
        invalid.apply_settings();
    }
    stage7_editor_tests(root);
    stage8_tests(root);
    stage9_input_context_tests(root);
    // One portable hardware sample covers every accepted Stage 3 feature.
    Repl regression; regression.program_.set_root(root.c_str());
    assert(regression.program_.initialize(ProgramStorageMode::InternalRam));
    assert(regression.program_.new_program(ProgramSourceMode::Structured));
    std::istringstream sample(contents("examples/v093/hardware-regression.bas"));
    std::string row;
    while (std::getline(sample,row)) {
        const char* rows[]={row.c_str()};
        assert(regression.program_.replace_source_rows(regression.program_.size(),0,rows,1));
    }
    assert(regression.program_.size()>20);
    for (int run=0;run<2;++run) {
        output.clear();regression.run_program();
        assert(output.find("STAGE3 PASS\r\n")!=std::string::npos);
        assert(output.find("STAGE3 FAIL")==std::string::npos);
    }
    // Suspended storage reports Error, distinct from ESC Exit and Run.
    ProgramStore suspended;suspended.set_root(root.c_str());
    assert(suspended.initialize(ProgramStorageMode::SdCard));assert(suspended.set_dirty(false));
    assert(suspended.suspend_for_usb());char name[80]="UNTITLED";bool dirty=false;
    FullScreenEditor editor(suspended,name,sizeof(name),dirty);
    assert(editor.run().action==EditorExitAction::Error);
    ui_before_key=nullptr;std::filesystem::remove_all(root);
    std::puts("REPL shortcut/editor Run/dirty/no save/error location/backends: PASS");
}
