#include <cassert>
#include <cstdio>
#include <string>
namespace rmb::platform { void audio_service(){} }
#include "../src/platform/picocalc/display.cpp"
int main(){
 using namespace rmb;using namespace rmb::picocalc::display;
 clear();set_cursor_position(0,3);put_string("日本語ABC");assert(cursor_column()==6);
 assert(text_shadow[3][0]==1&&text_shadow[3][3]=='A');
 assert(set_screen_mode(TextScreenMode::Text16));assert(runtime_columns()==40&&runtime_rows()==18);
 assert(cursor_column()==0&&cursor_row()==0);assert(text16->top==24);
 put_string("日本語ABC");assert(cursor_column()==9);
 assert(text16->shadow[0][0]==0x65e5&&text16->shadow[0][1]==Text16Console::continuation&&text16->shadow[0][6]=='A');
 clear();put_string(std::string(39,'A').c_str());put_string("日");assert(cursor_row()==1&&cursor_column()==2);assert(text16->shadow[0][39]==' ');
 put_char('\b');assert(cursor_column()==0&&text16->shadow[1][0]==' '&&text16->shadow[1][1]==' ');
 set_cursor_position(0,0);put_string("日本語");set_cursor_position(3,0);assert(cursor_column()==2);put_string("A");assert(text16->shadow[0][3]==' ');
 clear_to_eol();assert(text16->shadow[0][4]==' ');
 graphics_clear(0);assert(cursor_column()==0&&cursor_row()==0&&text16->shadow[0][0]==' ');
 for(int i=0;i<100;++i){put_string("ABC日本語\n");assert(cursor_row()<18);}
 text16->redraw();assert(text_shadow[39][0]==' ');
 set_status_area_enabled(false);assert(text16->top==0&&runtime_rows()==19);
 set_function_key_bar_enabled(false);assert(runtime_rows()==20);
 set_status_area_enabled(true);set_function_key_bar_enabled(true);assert(runtime_rows()==18);
 // Footer restoration never clears completed program output. A real resize
 // preserves logical rows/cursor, scrolling only enough to keep the caret.
 clear();set_cursor_position(0,4);put_string("KEPT 日本語");
 const int kept_col=cursor_column(),kept_row=cursor_row();
 const auto kept_cp=text16->shadow[4][0];
 set_function_key_bar_enabled(true);
 assert(cursor_column()==kept_col&&cursor_row()==kept_row&&text16->shadow[4][0]==kept_cp);
 set_function_key_bar_enabled(false);assert(runtime_rows()==18); // 8px footer does not create a complete row.
 assert(cursor_column()==kept_col&&cursor_row()==kept_row&&text16->shadow[4][0]==kept_cp);
 set_status_area_enabled(false);assert(runtime_rows()==20);
 set_cursor_position(0,19);put_string("LAST OUTPUT");
 set_function_key_bar_enabled(true);assert(runtime_rows()==19&&cursor_row()==18);
 assert(text16->shadow[18][0]=='L'&&text16->shadow[3][0]==kept_cp);
 set_status_area_enabled(true);assert(runtime_rows()==18&&cursor_row()==17);
 assert(text16->shadow[17][0]=='L');
 for(int i=0;i<20;++i){assert(set_screen_mode(TextScreenMode::Legacy));put_string("日A");assert(cursor_column()==2);assert(set_screen_mode(TextScreenMode::Text16));put_string("日A");assert(cursor_column()==3);}
 clear();put_char(char(0xe3));put_char('A');assert(cursor_column()==3);
 clear();put_char(char(0xe6));put_char(char(0x97));put_char(char(0xa5));assert(cursor_column()==2);
 // Exercise production editor row rendering with a real glyph-provider seam.
 clear(); // The editor fixture starts empty; layout switches preserve output.
 static int glyph_calls=0;
 set_text16_glyph_provider([](std::uint32_t cp,std::uint16_t rows[16],int cells) {
  if(cp<128)return false;
  assert(cells==2);++glyph_calls;
  for(int y=0;y<16;++y)rows[y]=y==15?0xffff:0x8001;
  return true;
 });
 runtime_screen::editor_active=true;
 set_status_area_enabled(false);set_function_key_bar_enabled(false);
 assert(runtime_rows()==16&&text16->top==24);
 draw_legacy_text_row(0,"CPB EDITOR",0xffffff,0x203060);
 draw_legacy_text_row(2,"ARROWS HOME/END SHIFT+UP/DN PAGE ALT+R RUN ESC EXIT",0xa0a0a0,0);
 assert(text_shadow[0][0]=='C'&&text_shadow[2][50]=='T');
 assert(text16->shadow[0][0]==' '&&glyph_calls==0);
 draw_text_row(0,"日本語ABC",0x00ff80,0);
 assert(text16->shadow[0][0]==0x65e5&&text16->shadow[0][6]=='A'&&glyph_calls==3);
 const auto after_draw=glyph_calls;
 draw_text_row(0,"日本語ABC",0x00ff80,0);assert(glyph_calls==after_draw);
 set_cursor_position(2,0);set_cursor_visible(true);set_cursor_visible(false);
 assert(glyph_calls==after_draw+1); // Hiding underline restores the glyph tail.
 const auto after_hide=glyph_calls;
 set_cursor_visible(false);set_cursor_visible(false);
 assert(glyph_calls==after_hide);
 set_cursor_visible(true);set_cursor_position(6,1);set_cursor_visible(false);
 assert(glyph_calls==after_hide+1); // Movement restores the old Japanese cell.
 set_cursor_position(2,0);text16->column=3;
 set_cursor_visible(true);set_cursor_visible(false);
 assert(glyph_calls==after_hide+2); // Continuation restores the whole glyph.
 draw_text_row(0,"A日B",0x00ff80,0);
 assert(text16->shadow[0][0]=='A'&&text16->shadow[0][1]==0x65e5);
 assert(text16->shadow[0][2]==Text16Console::continuation&&text16->shadow[0][3]=='B');
 for(int x=4;x<40;++x)assert(text16->shadow[0][x]==' ');
 draw_text_row(15,"日本語 LAST SOURCE ROW",0x00ff80,0);
 assert(text16->shadow[15][0]==0x65e5);
 assert(text16->top+16*text16->rows<=36*8);
 const auto last_source=text16->shadow[15][0];
 draw_legacy_text_row(38,"F6 SAVE AS  F7 GOTO  F8 PREV  F9 REDO  F10 DELETE",0xffffff,0x203060);
 draw_legacy_text_row(39,"F1 SAVE  F2 FIND  F3 NEXT  F4 UNDO  F5 INSERT LINE",0xffffff,0x203060);
 assert(text_shadow[39][0]=='F'&&text_shadow[39][49]=='E');
 assert(text16->shadow[15][0]==last_source);
 const auto footer_fg=fg,footer_bg=bg;
 set_cursor_position(1,15);set_cursor_visible(false);
 assert(fg==footer_fg&&bg==footer_bg); // Cursor restoration preserves global colors.
 text16->scroll(1);
 assert(text_shadow[0][0]=='C'&&text_shadow[39][49]=='E');
 runtime_screen::editor_active=false;set_text16_glyph_provider(nullptr);
 assert(set_screen_mode(TextScreenMode::Text16));
 assert(runtime_rows()==20&&text16->top==0);
 set_status_area_enabled(true);set_function_key_bar_enabled(true);
 assert(runtime_rows()==18&&text16->top==24);
 assert(set_screen_mode(TextScreenMode::Legacy));assert(!text16);assert(runtime_columns()==53);
 std::puts("v0.96 display PASS");
}
