#include "line_editor.hpp"
#include "command_history.hpp"
#include "editor_preferences.hpp"
#include "platform.hpp"
#include "ime_dictionary_fixture.hpp"
#include "kana_ime.hpp"
#include <cassert>
#include <cstring>
#include <string>
#include <vector>

namespace {
struct Key { int value; bool repeat=false,shift=false; };
std::vector<Key> keys;
std::size_t position=0;
std::string notices;
char* observed=nullptr;
std::vector<std::string> snapshots;
int editor_saves=0,program_saves=0;
bool save_ok=true;
void queue(const char* text,std::initializer_list<Key> suffix={{13}}) {
    keys.clear();position=0;
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(text);*p;++p)
        keys.push_back({*p<128?*p:0x100|*p});
    keys.insert(keys.end(),suffix);
}
std::string read(rmb::InputContext context,const char* initial=nullptr,rmb::CommandHistory* history=nullptr) {
    char input[224]{};
    rmb::LineEditor::read(input,sizeof(input),history,initial,rmb::InputPolicy::for_context(context));
    return input;
}
}
namespace rmb::platform {
ConsoleMode get_console_mode(){return ConsoleMode::Both;}
bool terminal_console_enabled(){return true;}
void fill_legacy_rect(int,int,int,int,std::uint32_t){}
void draw_legacy_text_rect(int,int,int,int,const char*,std::uint32_t,std::uint32_t){}
void begin_command_input(){}
void end_command_input(){}
int get_char(){assert(position<keys.size());if(observed)snapshots.emplace_back(observed);return keys[position++].value;}
int poll_char(){return -1;}
bool shift_held(){return position && keys[position-1].shift;}
bool last_key_repeat(){return position && keys[position-1].repeat;}
int cursor_column(){return 7;}int cursor_row(){return 0;}
int text_columns(){return 53;}int text_rows(){return 39;}
void set_cursor_position(int,int){}void scroll_text_rows(int){}
void screen_put_char(char){}void serial_put_char_raw(char){}
void serial_put_string_raw(const char*){}
void put_string(const char* text){notices+=text;}
}
int main() {
    using namespace rmb;
    using kana_input::Mode;
    using C=InputContext;
    editor_preferences::save=[](TextScreenMode,Mode,Mode,void*){++editor_saves;return save_ok;};
    program_input_preferences::save=[](Mode,Mode,void*){++program_saves;return save_ok;};
    ime_test_fixture::bind();

    // Every new prompt derives English from purpose; no restoration path has
    // to overwrite either saved preference, display mode or temporary Form.
    for(auto display:{TextScreenMode::Legacy,TextScreenMode::Text16})
    for(auto editor_mode:{Mode::English,Mode::Hiragana,Mode::Katakana,Mode::KanaKanji})
    for(auto program_mode:{Mode::English,Mode::Hiragana,Mode::Katakana,Mode::KanaKanji}) {
        runtime_screen::current=display;
        editor_preferences::input_mode=editor_mode;
        program_input_preferences::input_mode=program_mode;
        for(const char* command:{"RUN","LIST","EDIT","SAVE"}) {
            queue(command);assert(read(C::BasicPrompt)==command);
            assert(editor_preferences::input_mode==editor_mode);
            assert(program_input_preferences::input_mode==program_mode);
            assert(runtime_screen::current==display);
        }
    }
    assert(editor_saves==0 && program_saves==0);

    // Use the regenerated real M dictionary through the production
    // Controller -> Dictionary -> owner insertion path. Completed okuri is
    // atomic at exactly the available UTF-8 byte capacity and one byte short.
    program_input_preferences::input_mode=Mode::KanaKanji;
    char exact[11]{};
    queue("taberu",{{' '},{13},{13}});
    assert(LineEditor::read(exact,sizeof(exact),nullptr,"X",InputPolicy::for_context(C::ProgramText))==10);
    assert(std::string(exact)=="X食べる");
    char short_buffer[10]{};snapshots.clear();observed=short_buffer;
    queue("taberu",{{' '},{13},{0x85},{13},{13}});
    assert(LineEditor::read(short_buffer,sizeof(short_buffer),nullptr,"X",InputPolicy::for_context(C::ProgramText))==7);
    observed=nullptr;
    assert(snapshots[8]=="X" && std::string(short_buffer)=="Xtaberu");
    assert(notices.find("INPUT BUFFER FULL - READING KEPT")!=std::string::npos);

    editor_preferences::input_mode=Mode::KanaKanji;
    program_input_preferences::input_mode=Mode::Katakana;
    queue("a",{{0x84},{13},{13}});assert(read(C::Editor)=="ａ");
    queue("LIST");assert(read(C::BasicPrompt)=="LIST");
    queue("a",{{13},{13}});assert(read(C::Editor)=="あ");
    queue("a",{{13},{13}});assert(read(C::ProgramText)=="ア");
    assert(editor_preferences::input_mode==Mode::KanaKanji);

    // Complete UTF-8 and recalled data remain unchanged in the English-start prompt.
    queue("PRINT \"日本語\"");assert(read(C::BasicPrompt)=="PRINT \"日本語\"");
    queue("",{{13}});assert(read(C::BasicPrompt,"PRINT \"Ａｶﾞ\"")=="PRINT \"Ａｶﾞ\"");
    CommandHistory history;history.append("PRINT \"日本語\"");
    queue("",{{0xb5},{13}});assert(read(C::BasicPrompt,nullptr,&history)=="PRINT \"日本語\"");
    for(int f:{0x81,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x90}) {
        queue("",{{f}});assert(read(C::BasicPrompt).empty());
        assert(LineEditor::last_special_key()==f);
        queue("X",{{f},{'Y'},{13}});assert(read(C::BasicPrompt)=="XY");
    }
    for(int action:{input_hotkeys::Editor,input_hotkeys::Run,input_hotkeys::ControlCenter}) {
        queue("",{{action}});assert(read(C::BasicPrompt).empty());
        assert(LineEditor::last_special_key()==action);
    }

    // Numeric destinations and dialogs explicitly preserve signed/exponent
    // ASCII even when both saved input owners use Kana Kanji.
    program_input_preferences::input_mode=Mode::KanaKanji;
    for(auto context:{C::ProgramNumber,C::NumericDialog,C::FileNameDialog,C::SearchDialog,C::SettingsTextDialog}) {
        queue("-1.25E+3,2");assert(read(context)=="-1.25E+3,2");
    }
    queue("-1.25E+3");char number[32]{};
    LineEditor::read_input(number,sizeof(number),C::ProgramNumber);assert(std::string(number)=="-1.25E+3");
    // IME permission never changes the new prompt's English initial mode.
    queue("RUN");char prompt[32]{};
    LineEditor::read(prompt,sizeof(prompt),nullptr,nullptr,{C::BasicPrompt,true,true});
    assert(std::string(prompt)=="RUN");

    // Failure applies the chosen session preference and reports persistence
    // failure without modifying the other owner's saved setting.
    save_ok=false;notices.clear();
    program_input_preferences::input_mode=Mode::English;
    program_input_preferences::last_kana_mode=Mode::Katakana;
    queue("",{{0x81},{'a'},{13},{13}});assert(read(C::ProgramText)=="ア");
    assert(program_input_preferences::input_mode==Mode::Katakana);
    assert(editor_preferences::input_mode==Mode::KanaKanji);
    assert(editor_saves==0 && program_saves==1);
    assert(notices.find("CFG save failed")!=std::string::npos);
    queue("RUN");assert(read(C::BasicPrompt)=="RUN");

    // Different owners share only consumed press identity. Repeat dismissal
    // and F-key events cannot submit/Quick Load the next fresh prompt.
    input_hotkeys::EventOwner editor_owner;editor_owner.consume(0x81);
    queue("",{{0x81,true},{'R'},{'U'},{'N'},{13}});
    assert(read(C::BasicPrompt)=="RUN" && position==keys.size());
    queue("X");assert(read(C::BasicPrompt)=="X");
    queue("",{{13,true},{'L'},{'I'},{'S'},{'T'},{13}});
    assert(read(C::BasicPrompt)=="LIST" && position==keys.size());
    // Normal independent press restores ordinary Quick Load immediately.
    queue("",{{0x81}});assert(read(C::BasicPrompt).empty());
    assert(LineEditor::last_special_key()==0x81);

    // Unknown preferences have a bounded safe default and pending text never
    // crosses cancellation/session boundaries.
    program_input_preferences::input_mode=static_cast<Mode>(99);
    queue("abc");assert(read(C::ProgramText)=="abc");
    program_input_preferences::input_mode=Mode::KanaKanji;
    queue("a",{{0xb1},{0xb1}});assert(read(C::ProgramText).empty());
    assert(LineEditor::last_cancelled());
    queue("RUN");assert(read(C::BasicPrompt)=="RUN");
    assert(!LineEditor::last_cancelled());
    queue("a",{{13},{13}});assert(read(C::ProgramText)=="あ");

    // Hardware feedback explicitly adds prompt IME opt-in. Ctrl+Space goes
    // directly to Kana Kanji, while each new prompt still starts English and
    // never writes either independently saved input preference.
    constexpr int toggle=input_hotkeys::ToggleKana;
    static_assert(input_hotkeys::control_space(true,' ')==toggle);
    static_assert(input_hotkeys::control_space(false,' ')==' ');
    static_assert(input_hotkeys::control_space(true,0)==0); // Serial NUL unchanged.
    const auto saved_editor=editor_preferences::input_mode;
    const auto saved_program=program_input_preferences::input_mode;
    const int saved_editor_writes=editor_saves,saved_program_writes=program_saves;
    queue("PRINT \"",{{toggle},{'t'},{'a'},{'b'},{'e'},{'r'},{'u'},{' '},{13},
        {toggle},{'\"'},{13}});
    assert(read(C::BasicPrompt)=="PRINT \"食べる\"");
    queue("RUN");assert(read(C::BasicPrompt)=="RUN");
    assert(editor_preferences::input_mode==saved_editor && program_input_preferences::input_mode==saved_program);
    assert(editor_saves==saved_editor_writes && program_saves==saved_program_writes);
    for(int f:{0x81,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x90}) {
        // Kana's dedicated footer owns function keys even with no reading;
        // only switching back to English enables Quick Load again.
        queue("",{{toggle},{f},{toggle},{f}});assert(read(C::BasicPrompt).empty());
        assert(position==keys.size() && LineEditor::last_special_key()==f);
    }

    // Retained reading/Form survive a mode switch. A new English character
    // atomically commits that reading plus its neighbour instead of vanishing.
    queue("",{{toggle},{'a'},{toggle},{toggle,true},{'X'},{13}});
    assert(read(C::BasicPrompt)=="あX" && position==keys.size());
    queue("",{{toggle},{'a'},{0x84},{toggle},{toggle},{13},{13}});
    assert(read(C::BasicPrompt)=="ａ");
    char retained[16]{};observed=retained;snapshots.clear();
    queue("",{{toggle},{'a'},{toggle},{toggle,true},{toggle},{0xb1},{0xb1}});
    assert(LineEditor::read(retained,sizeof(retained),nullptr,"KEPT",InputPolicy::for_context(C::BasicPrompt))==0);
    observed=nullptr;
    assert(std::string(retained).empty() && LineEditor::last_cancelled());
    for(const auto& source:snapshots) assert(source=="KEPT");
    queue("RUN");assert(read(C::BasicPrompt)=="RUN");
    // One byte short for retained kana plus the new English neighbour keeps
    // both source and reading intact; a later kana commit fits exactly.
    char capacity_boundary[5]{};observed=capacity_boundary;snapshots.clear();
    queue("",{{toggle},{'a'},{toggle},{'Z'},{toggle},{13},{13}});
    assert(LineEditor::read(capacity_boundary,sizeof(capacity_boundary),nullptr,"X",
        InputPolicy::for_context(C::BasicPrompt))==4);
    observed=nullptr;
    assert(snapshots[4]=="X" && snapshots[5]=="X");
    assert(std::string(capacity_boundary)=="Xあ");
    queue("P",{{0},{'R'},{'I'},{'N'},{'T'},{13}});
    assert(read(C::BasicPrompt)=="PRINT");

    kana_input::Controller retained_candidate;
    retained_candidate.set_mode(Mode::KanaKanji);
    for(char c:std::string("taberu")) assert(retained_candidate.append_ascii(c));
    assert(retained_candidate.process(' ').consumed && retained_candidate.selecting());
    assert(std::string(retained_candidate.preview())=="食べる");
    retained_candidate.switch_mode(Mode::English);
    assert(!retained_candidate.selecting() && retained_candidate.pending());
    assert(std::string(retained_candidate.original())=="taberu");
    assert(std::string(retained_candidate.reading())=="たべる");
    assert(std::string(retained_candidate.preview())=="たべる");
    assert(!retained_candidate.process('X').consumed);
    assert(retained_candidate.process(0x84).consumed);
    retained_candidate.switch_mode(Mode::KanaKanji);
    assert(retained_candidate.form()==kana_input::Form::FullAlpha);
    assert(std::string(retained_candidate.preview())=="ｔａｂｅｒｕ");
    assert(std::string(retained_candidate.reading())=="たべる");
    assert(retained_candidate.process(' ').consumed && retained_candidate.selecting());
    assert(std::string(retained_candidate.preview())=="食べる");

    // Program INPUT starts from its own saved English setting, then the new
    // hotkey enables actual dictionary conversion without an Editor change.
    save_ok=true;program_input_preferences::input_mode=Mode::English;
    program_input_preferences::last_kana_mode=Mode::Katakana;
    queue("",{{toggle},{toggle,true},{'t'},{'a'},{'b'},{'e'},{'r'},{'u'},{' '},{13},{13}});
    assert(read(C::ProgramText)=="食べる");
    assert(program_input_preferences::input_mode==Mode::KanaKanji);
    assert(program_input_preferences::last_kana_mode==Mode::KanaKanji);
    assert(editor_preferences::input_mode==saved_editor && editor_saves==saved_editor_writes);
    for(auto mode:{Mode::Hiragana,Mode::Katakana,Mode::KanaKanji}) {
        program_input_preferences::input_mode=mode;
        queue("",{{toggle},{'R'},{'U'},{'N'},{13}});
        assert(read(C::ProgramText)=="RUN" && program_input_preferences::input_mode==Mode::English);
    }
    save_ok=false;notices.clear();program_input_preferences::input_mode=Mode::English;
    queue("",{{toggle},{'a'},{toggle},{'X'},{13}});
    assert(read(C::ProgramText)=="あX");
    assert(program_input_preferences::input_mode==Mode::English);
    assert(notices.find("CFG save failed")!=std::string::npos);
    assert(editor_preferences::input_mode==saved_editor);

    // Numeric and explicitly English dialogs consume the dedicated event and
    // its repeats without conversion or changing saved owner settings.
    const int writes_before_numeric=editor_saves+program_saves;
    for(auto context:{C::ProgramNumber,C::NumericDialog,C::FileNameDialog,C::SearchDialog,C::SettingsTextDialog}) {
        queue("",{{toggle},{toggle,true},{'-'},{'1'},{'.'},{'2'},{'5'},{'E'},{'+'},{'3'},{13}});
        assert(read(context)=="-1.25E+3");
    }
    assert(editor_saves+program_saves==writes_before_numeric);
    queue("",{{toggle,true},{'L'},{'I'},{'S'},{'T'},{13}});
    assert(read(C::BasicPrompt)=="LIST");
    ime_test_fixture::unbind();
    std::puts("v0.96 input context / production LineEditor: PASS");
}
