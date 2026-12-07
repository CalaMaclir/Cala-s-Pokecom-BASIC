#include "line_editor.hpp"
#include "platform.hpp"
#include "input_hotkeys.hpp"
#include "command_history.hpp"
#include "utf8_text_layout.hpp"
#include "editor_preferences.hpp"
#include "ime_dictionary_fixture.hpp"
#include <cassert>
#include <string>
#include <vector>
namespace {std::string output;std::string screen;std::string serial;int key=0;int column=7,row=38,cols=53,rows=39;std::vector<int> keys;std::size_t position=0;std::vector<std::pair<int,int>> cursors;
std::vector<bool> repeats,shifts;char* observed=nullptr;std::vector<std::string> snapshots;
bool inspect_candidates=false;}
namespace rmb::platform {
ConsoleMode console_mode=ConsoleMode::Both;
ConsoleMode get_console_mode(){return console_mode;}
bool terminal_console_enabled(){return true;}
void fill_legacy_rect(int,int,int,int,std::uint32_t){}
void draw_legacy_text_rect(int,int,int,int,const char*,std::uint32_t,std::uint32_t){}
void begin_command_input(){}
void end_command_input(){}
int poll_char(){return -1;}
int get_char(){
 if(inspect_candidates && position>=5 && position<=7) {
  assert(!command_input_cursor_enabled);
  const auto hidden=serial.find("\x1b[u\x1b[7D       \x1b[u");assert(hidden!=std::string::npos);
  assert(serial.find("VISIBLE_EDIT_TEXT",hidden)==std::string::npos);
 }
 if(observed)snapshots.emplace_back(observed);return position<keys.size()?keys[position++]:key;
}
bool shift_held(){return position && position-1<shifts.size()?shifts[position-1]:false;}
bool last_key_repeat(){return position && position-1<repeats.size()?repeats[position-1]:false;}
int cursor_column(){return column;} int cursor_row(){return row;}
int text_columns(){return cols;} int text_rows(){return rows;}
void set_cursor_position(int c,int r){cursors.emplace_back(c,r);} void scroll_text_rows(int){}
void screen_put_char(char c){screen+=c;} void serial_put_char_raw(char c){serial+=c;}
void serial_put_string_raw(const char* text){serial+=text;}
void put_string(const char* s){output+=s;}
}
int main(){
 char input[224];
 using namespace rmb::input_hotkeys;
 for (int shortcut : {Editor,Run,ControlCenter}) {
  keys={shortcut};position=0;output="BASIC> ";key='\n';
  assert(rmb::LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==0);
  assert(rmb::LineEditor::last_special_key()==shortcut&&output=="BASIC> \r\n");
  keys={'P','R','I','N','T',' ','1',shortcut,'2','\n'};position=0;
  assert(rmb::LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==8);
  assert(std::string(input)=="PRINT 12"&&rmb::LineEditor::last_special_key()==0);
  // Empty modal prompts explicitly do not opt in to BASIC workflow actions.
  keys={shortcut,'X','\n'};position=0;
  assert(rmb::LineEditor::read(input,sizeof(input))==1);
  assert(std::string(input)=="X"&&rmb::LineEditor::last_special_key()==0);
 }
 keys={'A',Outdent,Match,ShiftTab,'B','\n'};position=0;
 assert(rmb::LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==2);
 assert(std::string(input)=="AB");
 rmb::CommandHistory history;history.append("PRINT 9");
 keys={0xb5,'\n'};position=0;
 assert(rmb::LineEditor::read(input,sizeof(input),&history,nullptr,true)==7);
 assert(std::string(input)=="PRINT 9");
 keys={'X',0xb1};position=0;
 assert(rmb::LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==0);
 assert(rmb::LineEditor::last_special_key()==0xb1);
 // Wi-Fi passwords use the ordinary visible LineEditor path: cursor edits,
 // backspace, cancellation, Enter, and the 63-character field limit.
 screen.clear();keys={'a','b','c',0xb4,0x08,'Z','\n'};position=0;
 assert(rmb::LineEditor::read(input,64)==3 && std::string(input)=="aZc");
 assert(screen.find("abc")!=std::string::npos && screen.find("aZc")!=std::string::npos);
 keys.assign(70,'x');keys.push_back('\n');position=0;
 assert(rmb::LineEditor::read(input,64)==63 && std::strlen(input)==63);
 keys.clear();position=0;
 for(int i=0;i<10;++i){
  output="BASIC> ";key=0xd2;
  assert(rmb::LineEditor::read(input,sizeof(input))==0);
  assert(rmb::LineEditor::last_special_key()==key);
  output+="BASIC> ";assert(output=="BASIC> \r\nBASIC> ");
 }
 // F1-F10 already terminate the prompt in Repl::handle_quick_key. The
 // editor must not add an extra blank line (especially at the bottom row).
 for(int f:{0x81,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x90}){
  output="BASIC> ";key=f;rmb::LineEditor::read(input,sizeof(input));
  assert(rmb::LineEditor::last_special_key()==f);assert(output=="BASIC> ");
 }

 // Rename-style text entry starts with editable text already in the buffer.
 output="New: ";key=0x0a;
 assert(rmb::LineEditor::read(input,sizeof(input),nullptr,"OLD.BAS")==7);
 assert(std::string(input)=="OLD.BAS");
 assert(output=="New: \r\n");
 // The production serial adapter tags UTF-8 bytes outside keyboard key IDs.
 auto input_text=[](const char* text) {
  keys.clear();position=0;
  for(const unsigned char* p=reinterpret_cast<const unsigned char*>(text);*p;++p)
   keys.push_back(*p<128 ? *p : 0x100|*p);
 };
 rmb::runtime_screen::current=rmb::TextScreenMode::Text16;
 cols=40;rows=20;row=19;column=7;cursors.clear();
 input_text("ABC日本語XYZ");keys.insert(keys.end(),{0xb4,0xb4,0xb4,0xb4,0x08,0xd4,'\n'});
 assert(rmb::LineEditor::read(input,sizeof(input))==9);
 assert(std::string(input)=="ABC日XYZ" && rmb::utf8::valid(input,std::strlen(input)));
 history.append("PRINT \"日本語\"");keys={0xb5,0xb4,0x08,'\n'};position=0;
 rmb::LineEditor::read(input,sizeof(input),&history);
 assert(std::string(input)=="PRINT \"日本\"");
 keys={'\n'};position=0;
 assert(rmb::LineEditor::read(input,5,nullptr,"日本")==3 && std::string(input)=="日");
 input_text("日本");keys.push_back('\n');
 assert(rmb::LineEditor::read(input,5)==3 && std::string(input)=="日");
 keys={0x1e3,0x180,'A',0x1ff,'B','\n'};position=0;
 assert(rmb::LineEditor::read(input,sizeof(input))==2 && std::string(input)=="AB");
 column=39;screen.clear();input_text("日本語");keys.push_back('\n');
 assert(rmb::LineEditor::read(input,sizeof(input))==9 && std::string(input)=="日本語");
 assert(screen.find(" 日本語")!=std::string::npos);
 for(const auto& cursor:cursors) assert(cursor.first>=0 && cursor.first<cols && cursor.second>=0 && cursor.second<rows);
 rmb::runtime_screen::current=rmb::TextScreenMode::Legacy;

 // INPUT composition is visible without changing the destination until commit.
 using rmb::kana_input::Mode;
 rmb::program_input_preferences::save=[](Mode,Mode,void*){return true;};
 rmb::program_input_preferences::input_mode=Mode::Hiragana;
 cols=53;rows=39;row=0;column=7;
 auto roman=[](const char* text){keys.clear();position=0;repeats.clear();shifts.clear();
  for(const char* p=text;*p;++p)keys.push_back(*p);};
 roman("nihongo");keys.insert(keys.end(),{'\n','\n'});screen.clear();observed=input;snapshots.clear();
 assert(rmb::LineEditor::read_input(input,sizeof(input))==12);
 assert(std::string(input)=="にほんご" && screen.find("にほんご")!=std::string::npos);
 for(std::size_t i=1;i<=7;++i)assert(snapshots[i].empty());
 observed=nullptr;
 // First Enter commits only; an autorepeat from that same press cannot submit INPUT.
 roman("a");keys.insert(keys.end(),{'\n','\n','\n'});repeats={false,false,true,false};
 assert(rmb::LineEditor::read_input(input,sizeof(input))==3 && position==4 && std::string(input)=="あ");
 // Escape cancels just composition and owns its repeat; input remains active.
 roman("a");keys.insert(keys.end(),{0xb1,0xb1,'b','\n','\n'});repeats={false,false,true,false,false,false};
 assert(rmb::LineEditor::read_input(input,sizeof(input))==1 && position==6 && std::string(input)=="b");
 // Failed atomic insertion retains source and composition, allowing Backspace retry.
 roman("ai");keys.insert(keys.end(),{'\n',0x08,'\n','\n'});observed=input;snapshots.clear();
 assert(rmb::LineEditor::read_input(input,4)==3 && std::string(input)=="あ");
 assert(snapshots[3].empty());observed=nullptr;
 // F1 changes the pending form; failed commit cannot end kana mode.
 roman("ai");keys.insert(keys.end(),{'\n',0x08,'\n',0x81,'Z','\n'});
 assert(rmb::LineEditor::read_input(input,5)==4 && std::string(input)=="あZ");
 assert(rmb::program_input_preferences::input_mode==Mode::English);
 // Shift+F1 metadata and an independent F6 select the same script command.
 for(bool external:{true,false}) {
  rmb::program_input_preferences::input_mode=Mode::Hiragana;rmb::program_input_preferences::last_kana_mode=Mode::Hiragana;
  keys={external?0x81:0x86,'a','\n','\n'};position=0;repeats.clear();shifts={external,false,false,false};
  assert(rmb::LineEditor::read_input(input,sizeof(input))==3 && std::string(input)=="ア");
  assert(rmb::program_input_preferences::input_mode==Mode::Katakana);
 }
 rmb::program_input_preferences::input_mode=Mode::Hiragana;
 shifts.clear();input_text("日本語");keys.push_back('\n');repeats.clear();
 assert(rmb::LineEditor::read_input(input,sizeof(input))==9 && std::string(input)=="日本語");
 keys={'a',0x1e6,0x197,0x1a5,'\n'};position=0;
 assert(rmb::LineEditor::read_input(input,sizeof(input))==6 && std::string(input)=="あ日");
 // Moving commits first, then ordinary UTF-8 cursor movement applies.
 roman("ai");keys.insert(keys.end(),{0xb4,0x08,'\n'});
 assert(rmb::LineEditor::read_input(input,sizeof(input))==3 && std::string(input)=="い");
 // Modal fields remain English even when the stored BASIC input preference is kana.
 roman("nihongo");keys.push_back('\n');
 assert(rmb::LineEditor::read(input,sizeof(input))==7 && std::string(input)=="nihongo");
 keys={0x81};position=0;key='\n';
 assert(rmb::LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==0 &&
        rmb::LineEditor::last_special_key()==0x81);
 // CFG failure reports on the normal LCD+serial path without losing input.
 rmb::program_input_preferences::input_mode=Mode::English;
 rmb::program_input_preferences::last_kana_mode=Mode::Hiragana;
 rmb::program_input_preferences::save=[](Mode,Mode,void*){return false;};
 keys={'X',0x81,'a',0x82,'\n','\n'};position=0;output.clear();screen.clear();
 assert(rmb::LineEditor::read_input(input,sizeof(input))==4 && std::string(input)=="Xア");
 assert(output.find("Input mode applied; CFG save failed.")!=std::string::npos);
 assert(rmb::program_input_preferences::input_mode==Mode::Hiragana && screen.find("Xア")!=std::string::npos);
 // Dialogs inherit the activation press and return ownership of dismissal.
 rmb::input_hotkeys::EventOwner dialog_owner;dialog_owner.consume('\n');
 keys={'\n','X','\n'};position=0;repeats={true,false,false};shifts.clear();
 assert(rmb::LineEditor::read_dialog(input,sizeof(input),nullptr,dialog_owner)==1 &&
        std::string(input)=="X" && position==3);
 assert(dialog_owner.begin('\n',true));
 keys={0xb1};position=0;repeats={false};
 assert(rmb::LineEditor::read_dialog(input,sizeof(input),"OLD.BAS",dialog_owner)==0 &&
        rmb::LineEditor::last_special_key()==0xb1);
 assert(dialog_owner.begin(0xb1,true));
 keys={0xb1,'Y','\n'};position=0;repeats={true,false,false};
 assert(rmb::LineEditor::read_dialog(input,sizeof(input),nullptr,dialog_owner)==1 &&
        std::string(input)=="Y" && position==3);
 // Releasing Shift during the same F1 press cannot turn its F6 repeat into F1.
 rmb::program_input_preferences::save=[](Mode,Mode,void*){return true;};
 rmb::program_input_preferences::input_mode=Mode::Hiragana;rmb::program_input_preferences::last_kana_mode=Mode::Hiragana;
 keys={0x81,0x81,'a','\n','\n'};position=0;
 shifts={true,false,false,false,false};repeats={false,true,false,false,false};
 assert(rmb::LineEditor::read_input(input,sizeof(input))==3 && std::string(input)=="ア");
 // Space first commits composition; a new Space press inserts an ordinary space.
 rmb::program_input_preferences::input_mode=Mode::Hiragana;
 roman("a");keys.insert(keys.end(),{' ',' ','\n'});
 assert(rmb::LineEditor::read_input(input,5)==4 && std::string(input)=="あ ");
 // Empty BASIC INPUT F1 resumes the stored script while empty REPL remains Quick Load.
 rmb::program_input_preferences::input_mode=Mode::English;rmb::program_input_preferences::last_kana_mode=Mode::Katakana;
 keys={0x81,'a','\n','\n'};position=0;repeats.clear();shifts.clear();
 assert(rmb::LineEditor::read_input(input,4)==3 && std::string(input)=="ア");

 // Real M candidates reach the actual REPL/INPUT editor, including atomic
 // capacity failure, repeat ownership, serial direct UTF-8 and mode retention.
 ime_test_fixture::bind();rmb::program_input_preferences::save=[](Mode,Mode,void*){return true;};
 rmb::program_input_preferences::input_mode=rmb::program_input_preferences::last_kana_mode=Mode::KanaKanji;
 for(auto mode:{rmb::TextScreenMode::Legacy,rmb::TextScreenMode::Text16}) {
  rmb::runtime_screen::current=mode;cols=mode==rmb::TextScreenMode::Text16?40:53;
  serial.clear();roman("nihongo");keys.insert(keys.end(),{' ',0x86,13,13,13});repeats.resize(keys.size());repeats[keys.size()-2]=true;
  assert(rmb::LineEditor::read_input(input,sizeof(input))==9 && std::string(input)=="日本語" && position==keys.size());
  assert(serial.find("CANDIDATES 1-")!=std::string::npos && serial.find(">1 日本語")!=std::string::npos);
  assert(serial.find("SPACE/NEXT UP/DOWN SHIFT+UP/DOWN PAGE ENTER ESC F1-F5")!=std::string::npos);
  roman("nihongo");keys.insert(keys.end(),{' ',13,0x85,13,13});
  assert(rmb::LineEditor::read_input(input,9)==7 && std::string(input)=="nihongo");
  roman("nihongo");keys.insert(keys.end(),{' ',0xb1,0xb1,0xb1,'a',13,13});
  repeats.resize(keys.size());repeats[10]=true;
  assert(rmb::LineEditor::read_input(input,sizeof(input))==3 && std::string(input)=="あ");
  // F2/F3/F4/F5 are forms rather than ordinary editing while pending.
  for(auto pair: {std::pair<int,const char*>{0x81,"にほんご"},{0x82,"ニホンゴ"},{0x83,"ﾆﾎﾝｺﾞ"},{0x84,"ｎｉｈｏｎｇｏ"},{0x85,"nihongo"}}) {
   roman("nihongo");keys.insert(keys.end(),{pair.first,13,13});
   assert(rmb::LineEditor::read_input(input,sizeof(input))==std::strlen(pair.second) && std::string(input)==pair.second);
  }
  roman("a");keys.insert(keys.end(),{0x1e6,0x197,0x1a5,13});
  assert(rmb::LineEditor::read_input(input,7)==6 && std::string(input)=="あ日");
  roman("a");keys.insert(keys.end(),{0x1e6,0x197,0x1a5,13,13});
  assert(rmb::LineEditor::read_input(input,6)==3 && std::string(input)=="あ");
 }
 rmb::runtime_screen::current=rmb::TextScreenMode::Legacy;cols=53;
 keys={0x81};position=0;repeats.clear();shifts.clear();
 assert(rmb::LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==0 && rmb::LineEditor::last_special_key()==0x81);
 // Serial-only BASIC prompt has no corresponding LCD cursor origin.
 rmb::platform::console_mode=rmb::platform::ConsoleMode::Serial;column=0;
 for(bool enabled:{true,false}) {
  rmb::platform::command_input_cursor_enabled=enabled;
  serial.clear();roman("nihongo");keys.insert(keys.begin(),ToggleKana);
  keys.insert(keys.end(),{' ',13,13});repeats.clear();shifts.clear();
  assert(rmb::LineEditor::read(input,sizeof(input),nullptr,nullptr,true)==9 && std::string(input)=="日本語");
  assert(serial.find("\x1b[u\x1b[7D       \x1b[u")!=std::string::npos);
  assert(serial.find("\x1b[u\x1b[7DBASIC> \x1b[u")!=std::string::npos);
  assert(serial.find("\x1b[?25l")!=std::string::npos);
  assert(rmb::platform::command_input_cursor_enabled==enabled);
  if(!enabled) assert(serial.find("\x1b[?25h")==std::string::npos);
 }
 rmb::platform::command_input_cursor_enabled=true;
 rmb::platform::console_mode=rmb::platform::ConsoleMode::Both;column=7;

 // Serial candidate refreshes must not echo editable source at the saved
 // input origin. Native page events are consumed before prompt shortcuts.
 rmb::platform::console_mode=rmb::platform::ConsoleMode::Serial;column=0;
 serial.clear();keys={ToggleKana,'k','o','u',' ',0xd7,0xd6,0xb1,13,13};position=0;
 repeats.clear();shifts.clear();inspect_candidates=true;
 const std::string serial_expected="VISIBLE_EDIT_TEXTこう";
 assert(rmb::LineEditor::read(input,sizeof(input),nullptr,"VISIBLE_EDIT_TEXT",true)==serial_expected.size());
 assert(std::string(input)==serial_expected);
 inspect_candidates=false;rmb::platform::console_mode=rmb::platform::ConsoleMode::Both;column=7;

 ime_test_fixture::unbind();
 rmb::program_input_preferences::input_mode=Mode::English;
 rmb::program_input_preferences::last_kana_mode=Mode::Hiragana;rmb::program_input_preferences::save=nullptr;
}
