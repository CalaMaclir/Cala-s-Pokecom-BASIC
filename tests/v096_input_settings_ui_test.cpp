// Production REPL settings and FullScreenEditor popups; controllable catalog
// operations model only the service boundary, while candidates use the real
// CPBDICT reader and source/CFG changes use their production transactions.
#define CPB_DATA_FILES_TEST 1
#define write_root_text input_settings_fixture_write_root_text
#include "benchmark_platform.hpp"
#undef write_root_text
#include "ime_dictionary_fixture.hpp"
#include "editor_preferences.hpp"
#include "dictionary_preferences.hpp"
#include <cstdio>

namespace {
bool fail_cfg=false;
int cfg_attempts=0,choose_attempts=0,catalog_calls=0;
bool validation_drawn=false;
rmb::kana_dictionary::Status choose_status=rmb::kana_dictionary::Status::Ready;
char selected_leaf[80]="SKK_M.CPD";
char requested_leaf[80]{};
int async_steps=0,async_cancels=0;
rmb::kana_dictionary::ChooseProgress async_progress{};
rmb::kana_dictionary::Status (*original_search)(const char*,std::uint32_t,rmb::kana_dictionary::Page&)=nullptr;
int automatic_steps=0,captures=0,restores=0,releases=0;
bool capture_available=true;
}
namespace rmb::storage {
bool write_root_text(const char* name,const char* value) {
    if(!std::strcmp(name,"RMBASIC.CFG")) {
        ++cfg_attempts;
        if(fail_cfg) return false;
    }
    return input_settings_fixture_write_root_text(name,value);
}
}
namespace rmb::psram { void test_set_available(bool); }

namespace {
using namespace rmb;
constexpr int down=0xb6,escape=0xb1,home=0xd2,end=0xd5;
void keys(std::vector<int> input) {
    editor_keys=std::move(input);editor_key_index=0;editor_repeat_count=0;
    platform::host_key_repeats.clear();platform::host_key_shifts.clear();
    ui_popup_texts.clear();ui_popup_rects.clear();ui_before_key=nullptr;
}
std::string row(ProgramStore& source) {
    std::int32_t n=0;std::size_t length=0;const char* value=nullptr;
    assert(source.read_line_text(0,n,value,length));return {value,length};
}
void bind_catalog() {
    kana_dictionary::service.select=[](const char* leaf) {
        std::snprintf(selected_leaf,sizeof(selected_leaf),"%s",leaf);
    };
    kana_dictionary::catalog_service={
        [](kana_dictionary::CatalogEntry* result,std::size_t capacity) {
            ++catalog_calls;
            const char* names[]={"M (Standard)","L (Additional)"};
            const char* files[]={"SKK_M.CPD","SKK_L.CPD"};
            const auto count=std::min<std::size_t>(2,capacity);
            for(std::size_t i=0;i<count;++i) result[i]={names[i],files[i],kana_dictionary::Availability::Unverified,
                !std::strcmp(selected_leaf,files[i])};
            return count;
        },
        [](const char* leaf) {
            ++choose_attempts;
            for(const auto& text:ui_popup_texts)
                validation_drawn=validation_drawn || text.find("VALIDATING DICTIONARY")!=std::string::npos;
            if(choose_status==kana_dictionary::Status::Ready)
                std::snprintf(selected_leaf,sizeof(selected_leaf),"%s",leaf);
            return choose_status;
        },
        []()->const char* { return selected_leaf; }
    };
}
void bind_async_catalog() {
    bind_catalog();
    kana_dictionary::catalog_service.start_choose=[](const char* leaf) {
        ++choose_attempts;async_steps=async_cancels=0;
        std::snprintf(requested_leaf,sizeof(requested_leaf),"%s",leaf);
        for(const auto& text:ui_popup_texts)
            validation_drawn=validation_drawn || text.find("VALIDATING DICTIONARY")!=std::string::npos;
        async_progress={kana_dictionary::ChooseState::Running,kana_dictionary::Status::Busy,
            kana_dictionary::ChoosePhase::Hash,0,4,0,4};
        return async_progress;
    };
    kana_dictionary::catalog_service.step_choose=[] {
        ++async_steps;async_progress.completed=async_steps;
        if(async_steps==1) async_progress.phase=kana_dictionary::ChoosePhase::Checksum;
        if(async_steps==2) {
            async_progress.phase=kana_dictionary::ChoosePhase::Contents;async_progress.records_done=2;
        }
        if(async_steps==3) async_progress.records_done=3;
        if(async_steps==4) {
            async_progress.state=choose_status==kana_dictionary::Status::Ready
                ? kana_dictionary::ChooseState::Ready : kana_dictionary::ChooseState::Failed;
            async_progress.status=choose_status;async_progress.phase=kana_dictionary::ChoosePhase::Complete;
            if(choose_status==kana_dictionary::Status::Ready)
                std::snprintf(selected_leaf,sizeof(selected_leaf),"%s",requested_leaf);
        }
        return async_progress;
    };
    kana_dictionary::catalog_service.choose_progress=[] { return async_progress; };
    kana_dictionary::catalog_service.cancel_choose=[] {
        ++async_cancels;async_progress.state=kana_dictionary::ChooseState::Cancelled;
        async_progress.status=kana_dictionary::Status::Cancelled;
    };
}
void reset_settings(Repl& repl) {
    host_config="[ui]\ninput_mode=english\nprogram_input_mode=english\nselected_dictionary=SKK_M.CPD\n";
    host_config_backup.clear();fail_cfg=false;validation_drawn=false;cfg_attempts=choose_attempts=catalog_calls=0;
    choose_status=kana_dictionary::Status::Ready;
    repl.load_settings();repl.apply_settings();
}
void source_unchanged(Repl& repl,const std::string& text,std::uint32_t revision) {
    assert(row(repl.program_)==text && repl.program_.revision()==revision);
    assert(!repl.program_.is_dirty() && !repl.program_dirty_);
    assert(!std::strcmp(repl.current_filename_,"UI_TEST.BAS"));
}
}

int main() {
    using namespace rmb;
    using kana_input::Mode;
    using kana_dictionary::Status;
    char directory[]="/tmp/cpb-input-settings-ui-XXXXXX";assert(mkdtemp(directory));
    const auto root=std::string(directory)+"/";
    psram::test_set_available(false);
    Repl repl;repl.program_.set_root(root.c_str());
    assert(repl.program_.initialize(ProgramStorageMode::InternalRam));
    assert(repl.program_.new_program(ProgramSourceMode::Structured));
    const char* original="REM ";assert(repl.program_.replace_source_rows(0,0,&original,1));
    assert(repl.program_.set_dirty(false));repl.set_current_filename("UI_TEST.BAS",false);
    const auto initial=row(repl.program_);const auto revision=repl.program_.revision();
    ime_test_fixture::bind();bind_catalog();reset_settings(repl);

    // Real popup activation persists only the selected context's preference.
    keys({13,down,13,escape});repl.menu_input_settings();
    assert(editor_preferences::input_mode==Mode::Hiragana);
    assert(program_input_preferences::input_mode==Mode::English && cfg_attempts==1);
    source_unchanged(repl,initial,revision);
    keys({down,13,down,down,down,13,escape});repl.menu_input_settings();
    assert(program_input_preferences::input_mode==Mode::KanaKanji);
    assert(editor_preferences::input_mode==Mode::Hiragana && cfg_attempts==2);
    source_unchanged(repl,initial,revision);
    const auto durable=host_config;
    keys({13,down,escape,escape});repl.menu_input_settings();
    assert(host_config==durable && cfg_attempts==2 && editor_preferences::input_mode==Mode::Hiragana);

    bool prompt_hint=false;
    keys({down,down,down,escape});ui_before_key=[&] {
        for(const auto& text:ui_popup_texts) prompt_hint=prompt_hint || text.find("Ctrl+Space")!=std::string::npos;
    };
    repl.menu_input_settings();ui_before_key=nullptr;assert(prompt_hint);

    // Dictionary cancellation never validates or saves; unsuccessful choices
    // preserve the previous session/durable selection and actual source.
    bool names=false,filenames=false;
    keys({down,down,13,down,escape,escape,escape});
    platform::host_key_repeats.assign(editor_keys.size(),false);platform::host_key_repeats[5]=true;
    ui_before_key=[&] {
        for(const auto& text:ui_popup_texts) {
            names=names || text.find("M (Standard)")!=std::string::npos;
            filenames=filenames || text.find("SKK_M.CPD")!=std::string::npos;
        }
    };
    repl.menu_input_settings();ui_before_key=nullptr;
    assert(editor_key_index==editor_keys.size() && names && filenames);
    assert(choose_attempts==0 && !std::strcmp(selected_leaf,"SKK_M.CPD") && host_config==durable);
    for(const auto failure:{Status::Missing,Status::Invalid,Status::Busy,Status::Unavailable,Status::IoError,Status::NoMemory}) {
        reset_settings(repl);choose_status=failure;const auto saved=host_config;
        keys({down,down,13,down,13,escape,escape});repl.menu_input_settings();
        assert(validation_drawn && choose_attempts==1 && cfg_attempts==0 && !std::strcmp(selected_leaf,"SKK_M.CPD"));
        bool error_drawn=false;
        for(const auto& text:ui_popup_texts)
            error_drawn=error_drawn || text.find(kana_dictionary::status_text(failure))!=std::string::npos;
        assert(error_drawn);
        for(const auto& rect:ui_popup_rects)
            assert(rect[0]>=16 && rect[1]>=56 && rect[0]+rect[2]<=304 && rect[1]+rect[3]<=232);
        assert(host_config==saved && !std::strcmp(repl.settings_.selected_dictionary,"SKK_M.CPD"));
        source_unchanged(repl,initial,revision);
    }
    for(const bool failure:{false,true}) {
        reset_settings(repl);fail_cfg=failure;const auto saved=host_config;
        ui_rows[30]={};
        bool reported=false;
        keys({down,down,13,down,13,escape});ui_before_key=[&] {
            for(const auto& text:ui_popup_texts)
                reported=reported || text.find(failure?"CFG SAVE FAILED":"DICTIONARY SELECTED")!=std::string::npos;
        };
        repl.menu_input_settings();ui_before_key=nullptr;
        assert(reported && validation_drawn && choose_attempts==1 && cfg_attempts==(failure?2:1) && !std::strcmp(selected_leaf,"SKK_L.CPD"));
        assert(ui_rows[30].text.empty());
        for(const auto& rect:ui_popup_rects)
            assert(rect[0]>=16 && rect[1]>=56 && rect[0]+rect[2]<=304 && rect[1]+rect[3]<=232);
        assert(!std::strcmp(repl.settings_.selected_dictionary,"SKK_L.CPD"));
        assert(failure?host_config==saved:host_config.find("selected_dictionary=SKK_L.CPD")!=std::string::npos);
        source_unchanged(repl,initial,revision);
    }

    // Ordinary selection uses the fast operation; the explicit menu action
    // still starts FULL, can cancel, and never writes CFG or changes source.
    reset_settings(repl);bind_async_catalog();
    kana_dictionary::catalog_service.start_select=[](const char* leaf) {
        std::snprintf(selected_leaf,sizeof(selected_leaf),"%s",leaf);
        return kana_dictionary::ChooseProgress{kana_dictionary::ChooseState::Ready,Status::Ready};
    };
    keys({down,down,13,down,13,escape});repl.menu_input_settings();
    assert(choose_attempts==0 && cfg_attempts==1 && !std::strcmp(selected_leaf,"SKK_L.CPD"));
    for(const bool cancel:{false,true}) {
        reset_settings(repl);bind_async_catalog();const auto saved=host_config;
        keys(cancel?std::vector<int>{down,down,13,down,down,13,escape,escape,escape}
                   :std::vector<int>{down,down,13,down,down,13,-1,-1,-1,-1,escape});
        repl.menu_input_settings();
        assert(choose_attempts==1 && cfg_attempts==0 && host_config==saved && !std::strcmp(requested_leaf,"SKK_M.CPD"));
        assert(async_cancels==(cancel?1:0) && async_steps==(cancel?0:4));
        source_unchanged(repl,initial,revision);
    }

    // The production menu pumps separate validation steps, paints all progress
    // phases inside its rectangle, and applies the durable selection only when
    // the service reports Ready. A running or failed replacement stays private.
    for(const auto terminal:{Status::Ready,Status::IoError}) {
        reset_settings(repl);bind_async_catalog();choose_status=terminal;
        const auto saved=host_config;
        keys({down,down,13,down,13,-1,-1,-1,-1,escape});
        if(terminal!=Status::Ready) editor_keys.push_back(escape);
        ui_before_key=[&] {
            if(async_progress.state==kana_dictionary::ChooseState::Running) {
                assert(!std::strcmp(selected_leaf,"SKK_M.CPD") && host_config==saved);
                source_unchanged(repl,initial,revision);
            }
        };
        repl.menu_input_settings();ui_before_key=nullptr;
        assert(async_steps==4 && async_cancels==0 && choose_attempts==1 && validation_drawn);
        for(const char* phase:{"HASH 0%","CRC 25%","FULL CHECK 50%","FULL CHECK 75%"}) {
            bool drawn=false;for(const auto& text:ui_popup_texts) drawn=drawn || text.find(phase)!=std::string::npos;
            assert(drawn);
        }
        assert(cfg_attempts==(terminal==Status::Ready?1:0));
        assert(!std::strcmp(selected_leaf,terminal==Status::Ready?"SKK_L.CPD":"SKK_M.CPD"));
        for(const auto& rect:ui_popup_rects)
            assert(rect[0]>=16 && rect[1]>=56 && rect[0]+rect[2]<=304 && rect[1]+rect[3]<=232);
        source_unchanged(repl,initial,revision);
    }
    reset_settings(repl);bind_async_catalog();const auto before_cancel_cfg=host_config;
    keys({down,down,13,down,13,-1,escape,escape,escape,escape});
    platform::host_key_repeats.resize(editor_keys.size());platform::host_key_repeats[7]=true;
    repl.menu_input_settings();
    assert(editor_key_index==editor_keys.size() && async_steps==1 && async_cancels==1 && cfg_attempts==0);
    assert(!std::strcmp(selected_leaf,"SKK_M.CPD") && host_config==before_cancel_cfg);
    bool cancelled_drawn=false;
    for(const auto& text:ui_popup_texts) cancelled_drawn=cancelled_drawn || text=="DICTIONARY CHECK CANCELLED";
    assert(cancelled_drawn);source_unchanged(repl,initial,revision);

    // Cancelling a running Editor dictionary replacement retains the selected
    // candidate. The cancel key's repeat stays with that popup, and a fresh
    // Enter after leaving the menu commits exactly that original candidate.
    reset_settings(repl);bind_async_catalog();editor_preferences::input_mode=Mode::KanaKanji;
    runtime_screen::editor_mode=TextScreenMode::Text16;
    assert(repl.program_.new_program(ProgramSourceMode::Structured));
    assert(repl.program_.replace_source_rows(0,0,&original,1));assert(repl.program_.set_dirty(false));
    repl.set_current_filename("UI_TEST.BAS",false);
    const auto cancel_revision=repl.program_.revision();bool cancel_dirty=false;
    keys({end,'n','i','h','o','n','g','o',' ',home,down,down,13,down,13,-1,
          escape,escape,escape,escape,13,input_hotkeys::Run});
    platform::host_key_repeats.resize(editor_keys.size());platform::host_key_repeats[17]=true;
    bool selected_candidate_kept=false;
    ui_before_key=[&] {
        if(editor_key_index==20) {
            source_unchanged(repl,initial,cancel_revision);
            selected_candidate_kept=ui_text16_rows[0].text.find("日本語")!=std::string::npos;
        }
    };
    char cancel_filename[80]="UI_TEST.BAS";
    FullScreenEditor cancelling_editor(repl.program_,cancel_filename,sizeof(cancel_filename),cancel_dirty);
    assert(cancelling_editor.run().action==EditorExitAction::Run);ui_before_key=nullptr;
    assert(selected_candidate_kept && async_steps==1 && async_cancels==1 && cfg_attempts==0);
    assert(row(repl.program_)=="REM 日本語" && cancel_dirty && repl.program_.is_dirty());
    bind_catalog();

    // Automatic first conversion installs the same wait pump. Esc interrupts
    // validation without committing source or publishing candidates; its repeat
    // cannot cancel the retained reading. Snapshot failure restores via the
    // clipped shadow fallback and never releases a capture it did not own.
    original_search=kana_dictionary::service.search;
    const auto saved_overlay=platform::text_overlay;
    platform::text_overlay.capture=[](int x,int y,int w,int h) {
        assert(x==32 && y==56 && w==256 && h==176);++captures;return capture_available;
    };
    platform::text_overlay.restore=[](int x,int y,int w,int h) {
        assert(x==32 && y==56 && w==256 && h==176);++restores;
    };
    platform::text_overlay.release=[] { ++releases; };
    for(const int outcome:{0,1,2}) {
        reset_settings(repl);bind_catalog();automatic_steps=captures=restores=releases=0;
        capture_available=outcome!=2;const bool cancelled=outcome==1;
        editor_preferences::input_mode=Mode::KanaKanji;
        runtime_screen::editor_mode=TextScreenMode::Text16;
        assert(repl.program_.new_program(ProgramSourceMode::Structured));
        assert(repl.program_.replace_source_rows(0,0,&original,1));assert(repl.program_.set_dirty(false));
        repl.set_current_filename("UI_TEST.BAS",false);const auto before_auto=repl.program_.revision();
        kana_dictionary::catalog_service.validation_required=[] { return true; };
        kana_dictionary::service.search=[](const char* reading,std::uint32_t first,kana_dictionary::Page& page) {
            assert(kana_dictionary::validation_wait_callback);
            for(int i=0;i<3;++i) {
                ++automatic_steps;
                const kana_dictionary::ChooseProgress progress{kana_dictionary::ChooseState::Running,
                    Status::Busy,kana_dictionary::ChoosePhase::Hash,static_cast<std::uint32_t>(i),3};
                if(!kana_dictionary::validation_wait_callback(progress,kana_dictionary::validation_wait_context))
                    return Status::Cancelled;
            }
            return original_search(reading,first,page);
        };
        std::vector<int> automatic_events{end,'n','i','h','o','n','g','o',' ',-1};
        if(cancelled) automatic_events.insert(automatic_events.end(),{escape,escape});
        else automatic_events.insert(automatic_events.end(),{-1,-1});
        automatic_events.insert(automatic_events.end(),{13,input_hotkeys::Run});keys(std::move(automatic_events));
        if(cancelled) {
            platform::host_key_repeats.resize(editor_keys.size());platform::host_key_repeats[11]=true;
        }
        bool reading_kept=false;
        ui_before_key=[&] {
            if(editor_key_index==12) {
                source_unchanged(repl,initial,before_auto);
                reading_kept=ui_text16_rows[0].text.find(cancelled?"にほんご":"日本語")!=std::string::npos;
            }
        };
        char automatic_filename[80]="UI_TEST.BAS";bool automatic_dirty=false;
        FullScreenEditor automatic_editor(repl.program_,automatic_filename,sizeof(automatic_filename),automatic_dirty);
        assert(automatic_editor.run().action==EditorExitAction::Run);ui_before_key=nullptr;
        assert(reading_kept && automatic_steps==(cancelled?2:3));
        assert(captures==1 && restores==1 && releases==(capture_available?1:0));
        assert(cfg_attempts==0 && automatic_dirty && row(repl.program_)==std::string("REM ")+(cancelled?"にほんご":"日本語"));
        assert(!kana_dictionary::validation_wait_callback);
    }
    kana_dictionary::service.search=original_search;platform::text_overlay=saved_overlay;bind_catalog();

    // Editor menu choice uses real pending candidates. Successful selection
    // returns to retained kana before Enter, including CFG failure. Failure or
    // cancellation keeps the previous candidate; no source changes occur
    // during popup navigation. The next independent Enter commits once.
    for(const int outcome:{0,1,2,3}) {
        reset_settings(repl);
        editor_preferences::input_mode=Mode::KanaKanji;
        runtime_screen::editor_mode=TextScreenMode::Text16;
        choose_status=outcome==1?Status::Missing:Status::Ready;fail_cfg=outcome==3;
        assert(repl.program_.new_program(ProgramSourceMode::Structured));
        assert(repl.program_.replace_source_rows(0,0,&original,1));assert(repl.program_.set_dirty(false));
        repl.set_current_filename("UI_TEST.BAS",false);
        const auto before=repl.program_.revision();bool dirty=false;
        std::vector<int> events{end,'n','i','h','o','n','g','o',' ',home,down,down,13,down};
        if(outcome!=2) events.push_back(13);
        events.push_back(escape);
        if(outcome==1 || outcome==2) events.push_back(escape);
        events.insert(events.end(),{13,input_hotkeys::Run});keys(std::move(events));
        bool saw_candidate=false,saw_dict=false,retained_form=false;
        ui_before_key=[&] {
            saw_candidate=saw_candidate || ui_text16_rows[0].text.find("日本語")!=std::string::npos;
            for(const auto& text:ui_popup_texts) {
                saw_candidate=saw_candidate || text.find("日本語")!=std::string::npos;
                saw_dict=saw_dict || text=="DICTIONARY";
            }
            if(editor_key_index==editor_keys.size()-2) {
                source_unchanged(repl,initial,before);
                const auto expected=(outcome==0 || outcome==3)?"にほんご":"日本語";
                retained_form=ui_text16_rows[0].text.find(expected)!=std::string::npos;
            }
        };
        char filename[80]="UI_TEST.BAS";
        FullScreenEditor editor(repl.program_,filename,sizeof(filename),dirty);
        assert(editor.run().action==EditorExitAction::Run);ui_before_key=nullptr;
        assert(saw_candidate && saw_dict && retained_form && dirty);
        assert(row(repl.program_)==std::string("REM ")+((outcome==0 || outcome==3)?"にほんご":"日本語"));
        assert(repl.program_.is_dirty() && repl.program_.revision()>before);
        assert(choose_attempts==(outcome==2?0:1) && cfg_attempts==(outcome==0?1:outcome==3?2:0));
    }
    ime_test_fixture::unbind();kana_dictionary::catalog_service={};
    std::filesystem::remove_all(directory);
    std::puts("v0.96 production Input Settings / Editor dictionary choice / failure / cancellation / retained composition PASS");
}
