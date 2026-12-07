#include "popup_menu.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
using namespace rmb;
using namespace popup_menu;
struct PaintRecord {
    Rect outer{};
    std::vector<std::string> lines;
    int selected_rows=0;
};
void check_rect(Rect inside,Rect outside) {
    assert(inside.x>=outside.x && inside.y>=outside.y);
    assert(inside.x+inside.width<=outside.x+outside.width);
    assert(inside.y+inside.height<=outside.y+outside.height);
}
void fill(void* context,Rect rect,std::uint32_t) {
    check_rect(rect,static_cast<PaintRecord*>(context)->outer);
}
void text(void* context,Rect rect,const char* value,std::uint32_t,std::uint32_t bg) {
    auto& state=*static_cast<PaintRecord*>(context);
    check_rect(rect,state.outer);
    assert(std::strlen(value)<=Menu::max_columns);
    state.lines.emplace_back(value);
    if(bg==Theme{}.selected_background) ++state.selected_rows;
}
}

int main() {
    using namespace rmb;
    using namespace popup_menu;
    // Both internal BIOS shifted codes and external Shift modifiers resolve
    // to one command, preserving independently encoded F6..F10.
    const int plain[]={0x81,0x82,0x83,0x84,0x85};
    const int shifted[]={0x86,0x87,0x88,0x89,0x90};
    for(int i=0;i<5;++i) {
        assert(input_hotkeys::normalize_function_key(plain[i],false)==plain[i]);
        assert(input_hotkeys::normalize_function_key(plain[i],true)==shifted[i]);
        assert(input_hotkeys::normalize_function_key(shifted[i],true)==shifted[i]);
    }
    assert(input_hotkeys::normalize_function_key('A',true)=='A');
    input_hotkeys::EventOwner ime_owner;
    assert(!ime_owner.begin('\n',false)); ime_owner.consume('\n');
    assert(ime_owner.begin('\n',true));
    assert(!ime_owner.begin('a',false)); assert(!ime_owner.begin('\n',true));

    Item items[]={
        {10,"Category",nullptr,true,true},
        {11,"Unavailable",nullptr,false,false},
        {12,"Display","TEXT16"},
        {13,"Input Mode","Hiragana"},
        {14,"Save"},
        {15,"Return to Editor"}
    };
    Menu menu;
    const Rect rect{32,56,256,176};
    assert(!menu.open({32,56,400,176},"BAD",items,6));
    assert(!menu.open(rect,"BAD",items,Menu::max_items+1));
    assert(menu.open(rect,"EDITOR MENU",items,6));
    assert(menu.selected_id()==12); // Skip headings and disabled entries.
    menu.claim({0xd2,false,false});
    assert(menu.process({0xd2,false,true}).consumed && menu.is_open());
    auto result=menu.process({0xb6,false,false});
    assert(result.consumed && result.changed && menu.selected_id()==13);
    result=menu.process({0xb6,false,true});
    assert(result.consumed && result.changed && menu.selected_id()==14);
    result=menu.process({'\n',false,false});
    assert(result.kind==ResultKind::Action && result.id==14 && result.consumed);
    result=menu.process({'\n',false,true});
    assert(result.kind==ResultKind::None && result.consumed);
    PaintRecord paint{rect,{},0};
    menu.render({&paint,fill,text});
    assert(paint.selected_rows==1);
    bool current=false;
    for(const auto& line:paint.lines) {
        if(line.find("Display")!=std::string::npos && line.find("TEXT16")!=std::string::npos)
            current=true;
        assert(line.find("...")==std::string::npos);
    }
    assert(current);
    result=menu.process({0xb1,false,false});
    assert(result.kind==ResultKind::Close && result.consumed && !menu.is_open());
    result=menu.process({0xb1,false,true});
    assert(result.consumed && result.kind==ResultKind::None);
    assert(!menu.process({0xb1,false,false}).consumed); // Fresh press belongs below.
    assert(menu.open(rect,"SUBMENU",items,6,true,13));
    assert(menu.selected_id()==13);
    assert(menu.process({0x1b,false,false}).kind==ResultKind::Back);
    assert(menu.open(rect,"SUBMENU",items,6,true));
    assert(menu.process({input_hotkeys::ControlCenter,false,false}).kind==ResultKind::Close);

    // Hierarchy indentation survives selection in either renderer. A borrowed
    // item's presentation change also invalidates the cached row content.
    Item hierarchy[]={{1,"Program",nullptr,true,true},
        {2,"Save Program",nullptr,true,false,true},
        {3,"Save Program As",nullptr,true,false,true},{4,"Exit"}};
    for(auto layout:{Layout::Ascii,Layout::Utf8Text16}) {
        assert(menu.open(rect,"CONTROL CENTER",hierarchy,4,false,2,layout));
        PaintRecord hierarchy_paint{rect,{},0};menu.render({&hierarchy_paint,fill,text});
        assert(hierarchy_paint.lines[1].rfind("  Program",0)==0);
        assert(hierarchy_paint.lines[2].rfind(">   Save Program",0)==0);
        assert(hierarchy_paint.lines[3].rfind("    Save Program As",0)==0);
        assert(hierarchy_paint.lines[4].rfind("  Exit",0)==0);
        assert(menu.selected_id()==2 && hierarchy_paint.selected_rows==1);
        assert(menu.process({0xb6,false,false}).changed && menu.selected_id()==3);
        hierarchy_paint.lines.clear();menu.render({&hierarchy_paint,fill,text});
        assert(hierarchy_paint.lines.size()==2);
        assert(hierarchy_paint.lines[0].rfind("    Save Program",0)==0);
        assert(hierarchy_paint.lines[1].rfind(">   Save Program As",0)==0);
        hierarchy[1].indented=false;
        hierarchy_paint.lines.clear();menu.render({&hierarchy_paint,fill,text});
        assert(hierarchy_paint.lines[2].rfind("  Save Program",0)==0);
        assert(menu.selected_id()==3);
        hierarchy[1].indented=true;
    }

    Item many[Menu::max_items]={};
    for(int i=0;i<static_cast<int>(Menu::max_items);++i)
        many[i]={i,"Bounded borrowed label",nullptr,i%3==0,false};
    assert(menu.open({16,48,200,64},"SCROLL",many,Menu::max_items));
    for(int i=0;i<30;++i) menu.process({0xb6,false,i>0});
    assert(menu.selected_id()==static_cast<int>(Menu::max_items)-3 && menu.offset()>0);
    for(int i=0;i<30;++i) menu.process({0xb5,false,i>0});
    assert(menu.selected_id()==0 && menu.offset()==0);
    Item disabled[]={{1,"Disabled",nullptr,false},{2,"Heading",nullptr,true,true}};
    assert(menu.open(rect,"EMPTY",disabled,2)); assert(menu.selected_id()==-1);
    result=menu.process({'\n',false,false});
    assert(result.consumed && result.kind==ResultKind::None);
    Item long_label[]={{1,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyzLONG", "VALUE",true,false,true}};
    assert(menu.open({20,40,64,56},"BOUND",long_label,1));
    PaintRecord small{{20,40,64,56},{},0}; menu.render({&small,fill,text});
    for(const auto& line:small.lines) assert(line.size()<=8);
    // Small UTF-8 windows always retain one candidate row. Notifications
    // reserve space only when a row plus title/footer can still fit.
    assert(!menu.open({20,40,64,48},"UTF8",long_label,1,false,1,Layout::Utf8Text16));
    assert(menu.open({20,40,64,64},"UTF8",long_label,1,false,1,Layout::Utf8Text16));
    menu.set_message("NOTICE");
    PaintRecord compact{{20,40,64,64},{},0};menu.render({&compact,fill,text});
    assert(compact.selected_rows==1);
    for(const auto& line:compact.lines) assert(line!="NOTICE");
    assert(menu.open({20,40,64,68},"UTF8",long_label,1,false,1,Layout::Utf8Text16));
    PaintRecord status{{20,40,64,68},{},0};menu.render({&status,fill,text});
    assert(status.selected_rows==1);
    bool notice=false;for(const auto& line:status.lines) if(line=="NOTICE") notice=true;
    assert(notice);
    menu.close();
    assert(menu.open({20,40,64,68},"UTF8",long_label,1,false,1,Layout::Utf8Text16));
    PaintRecord fresh{{20,40,64,68},{},0};menu.render({&fresh,fill,text});
    for(const auto& line:fresh.lines) assert(line!="NOTICE");

    // A second owner keeps directory/selection/scroll and redraws its own
    // cached view. Popup state never scans or modifies this owner's data.
    struct FilesOwner {
        const char* directory="/BASIC/";
        int selected=7,offset=3,scans=0,redraws=0;
        void restore(Result result) {
            if(result.kind==ResultKind::Close || result.kind==ResultKind::Back) ++redraws;
        }
    } files;
    assert(menu.open(rect,"FILES",items,6));
    files.restore(menu.process({0xb1,false,false}));
    assert(std::strcmp(files.directory,"/BASIC/")==0 && files.selected==7 &&
           files.offset==3 && files.scans==0 && files.redraws==1);
    std::puts("popup menu state/ownership/normalization PASS");
}
