#pragma once

#include "popup_menu.hpp"

namespace rmb::files_popup {

// Actions normalize to the established Files shortcut dispatcher. Root has
// no keyboard shortcut now that HOME belongs to the popup owner.
enum class Action { Open, Run, Edit, Rename, Delete, NewDirectory, Information,
    Refresh, ToggleMode, Parent, Root, PlayStop, PauseResume, System, Return,
    PreviewImage, UpdateFirmware, BluetoothSend, BluetoothReceive };
inline constexpr int root_key = 0xea;
inline constexpr int shortcut(Action action) {
    switch (action) {
    case Action::Open: return '\r';
    case Action::Run: return 'r';
    case Action::Edit: return 'e';
    case Action::Rename: return 'n';
    case Action::Delete: return 0xd4;
    case Action::NewDirectory: return 'm';
    case Action::Information: return 'i';
    case Action::Refresh: return 'f';
    case Action::ToggleMode: return 0xb4;
    case Action::Parent: return 8;
    case Action::Root: return root_key;
    case Action::PlayStop: return 'p';
    case Action::PauseResume: return ' ';
    case Action::System: return 's';
    case Action::Return: return -1;
    // Menu-only dispatcher tokens cannot collide with UTF-8 bytes or IME keys.
    case Action::PreviewImage: return 0x10001;
    case Action::UpdateFirmware: return 0x10002;
    case Action::BluetoothSend: return 0x10003;
    case Action::BluetoothReceive: return 0x10004;
    }
    return -1;
}
struct Context {
    bool selected=false, directory=false, basic=false, audio=false;
    bool storage_available=false, preview=false, paused=false;
    bool programs=true, at_root=true;
    bool bmp=false, uf2=false;
};
inline std::size_t catalog(popup_menu::Item* items, const Context& state) {
    std::size_t count=0;
    auto heading=[&](const char* label) { items[count++]={-1,label,nullptr,true,true}; };
    auto action=[&](Action id,const char* label,bool enabled=true,bool indented=true) {
        items[count++]={static_cast<int>(id),label,nullptr,enabled,false,indented};
    };
    const bool usable=state.selected && state.storage_available;
    heading("Program / Directory");
    action(Action::Open,state.directory?"Open Directory":"Load Program",usable&&(state.directory||state.basic));
    action(Action::Run,"Run Program",usable&&state.basic);
    action(Action::Edit,"Edit Program",usable&&state.basic);
    if(state.bmp) action(Action::PreviewImage,"Preview BMP",usable);
    if(state.uf2) action(Action::UpdateFirmware,"Update CPB",usable);
    heading("File Operations");
    action(Action::Rename,"Rename / Move",usable);
    action(Action::Delete,"Delete",usable);
    action(Action::NewDirectory,"New Directory",state.storage_available);
    action(Action::Information,"File Information",state.selected&&(state.storage_available||state.preview));
    heading("Bluetooth Files");
    action(Action::BluetoothSend,"Send via Bluetooth",usable&&!state.directory);
    action(Action::BluetoothReceive,"Receive via Bluetooth",state.storage_available);
    heading("Browser");
    action(Action::Refresh,"Refresh",state.storage_available);
    action(Action::ToggleMode,state.programs?"Show Directory":"Show Programs",state.storage_available);
    action(Action::Parent,"Go to Parent",!state.at_root&&state.storage_available);
    action(Action::Root,"Go to Root",!state.at_root&&state.storage_available);
    heading("Audio");
    action(Action::PlayStop,state.preview?"Stop Audio":"Play Audio",state.preview||(usable&&state.audio));
    action(Action::PauseResume,state.paused?"Resume Audio":"Pause Audio",state.preview);
    action(Action::System,"System Information",true,false);
    action(Action::Return,"Return to Files",true,false);
    return count;
}

} // namespace rmb::files_popup
