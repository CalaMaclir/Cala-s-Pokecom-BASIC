#include "bluetooth_files_ui.hpp"
#include "bluetooth_files.hpp"
#include "menu_window.hpp"
#include "firmware_update.hpp"
#include "file_path.hpp"
#include "path_compaction.hpp"
#include <cstdio>
#include <cstring>

namespace rmb::bluetooth_files_ui {
namespace {
bool back(int key) { return key==0xb1 || key==27 || key==8 || key==127; }
void line(int row,const char* text) { menu_window::row(row,text,0xffffff,0x102030); }
void choice(int row,const char* text,bool selected) { menu_window::row(row,text,selected?0x101010:0xffffff,selected?0xa0c0e0:0x102030,selected); }
void peer_text(const bluetooth_files::Peer& peer,char* row,std::size_t capacity) {
    if(peer.name[0]) std::snprintf(row,capacity,"%s",peer.name);
    else std::snprintf(row,capacity,"%02X:%02X:%02X:%02X:%02X:%02X",peer.address[0],peer.address[1],peer.address[2],peer.address[3],peer.address[4],peer.address[5]);
}
bool same_pairing(const bluetooth_files::Snapshot& first,const bluetooth_files::Snapshot& current) {
    return first.phase==bluetooth_files::Phase::Pairing && current.phase==bluetooth_files::Phase::Pairing &&
        first.code==current.code && !std::memcmp(first.peer.address,current.peer.address,sizeof(first.peer.address));
}
// Reuse the Stage 1 cancellation/repeat model. Every new confirmation starts
// at Cancel; selection cannot leak from the device selector or an earlier UI.
bool confirm(const char* title,const char* detail,const char* action,const char* extra="") {
    menu_window::Lease dialog(false,false);
    firmware_update::Confirmation decision;
    const bool session=bluetooth_files::active();
    const auto initial=bluetooth_files::snapshot();
    const auto ended=[&] {
        if(!bluetooth_files::active()) return session;
        const auto state=bluetooth_files::snapshot();
        return state.phase==bluetooth_files::Phase::Failed || state.phase==bluetooth_files::Phase::Cancelled ||
            (session && (state.phase!=initial.phase || (initial.phase==bluetooth_files::Phase::Pairing && !same_pairing(initial,state))));
    };
    while(true) {
        bluetooth_files::poll();
        if(ended()) return false;
        menu_window::header(title,"UP/DOWN SELECT  ENTER OK  ESC CANCEL");
        line(4,detail);line(5,extra);choice(7,"Cancel",!decision.update_selected());choice(8,action,decision.update_selected());
        const auto key=menu_window::get_char_timeout(100);
        // Waiting for a key can poll the platform and end/rearm this session.
        // Do not approve a stale code or object using the resulting Enter.
        if(ended()) return false;
        const auto result=decision.process(key,platform::shift_held(),platform::last_key_repeat());
        if(result==firmware_update::Decision::Update) return true;
        if(result==firmware_update::Decision::Cancel) return false;
    }
}
void result(const char* message) {
    menu_window::Lease dialog(false,false);
    menu_window::header("BLUETOOTH FILES","ENTER / ESC: FILES");line(4,message);
    while(true) {
        const auto key=menu_window::get_char_timeout(100);
        if(back(key) || key==10 || key==13) return;
    }
}
const char* phase_text(bluetooth_files::Phase phase,bool receive) {
    using P=bluetooth_files::Phase;
    switch(phase) {
    case P::KeyboardDisconnect:return "WAITING FOR KEYBOARD DISCONNECT";
    case P::Searching:return "SEARCHING CLASSIC DEVICES";
    case P::ServiceSearch:return "CHECKING OPP FILE PUSH SERVICE";
    case P::Connecting:return "CONNECTING / PEER RECEIVE WAIT";
    case P::Waiting:return "WAITING FOR FILE PUSH";
    case P::Finalizing:return receive?"SAVED - FINISHING PEER SESSION":"FILE SENT - CLOSING OBEX SESSION";
    case P::Sending:return "SENDING - WAIT FOR PEER CONFIRMATION";
    case P::Receiving:return "RECEIVING - SAVING TO STAGING FILE";
    default:return "BLUETOOTH FILE TRANSFER";
    }
}
}
bool run(bool receive,const char* path,const char* current_file) {
    menu_window::Lease window(false,false);
    char row[112]{};
    if(receive) {
        file_paths::format_root_path(path,row,sizeof(row));
        if(!confirm("BLUETOOTH RECEIVE?",row,"Wait for file push","32MiB max. ASCII names. Does not LOAD a program.")) return false;
    }
    const bool keyboard=bluetooth_files::keyboard_busy();
    if(keyboard && !confirm("DISCONNECT BLUETOOTH KEYBOARD?","The sole connection is needed for file transfer.",
                           "Disconnect temporarily","Use the built-in keyboard. Bonds are retained.")) return false;
    if(!bluetooth_files::begin(receive,path,current_file,keyboard)) { result(bluetooth_files::snapshot().message);return false; }
    struct Cleanup { ~Cleanup() { bluetooth_files::finish(); } } cleanup;
    bool changed=false;
    std::uint32_t painted=0;
    bluetooth_files::Phase previous=bluetooth_files::Phase::Idle;
    while(bluetooth_files::active()) {
        bluetooth_files::poll();const auto state=bluetooth_files::snapshot();
        using P=bluetooth_files::Phase;
        if(state.phase==P::Pairing) {
            char detail[80];std::snprintf(detail,sizeof(detail),"Does the peer show the same code: %06lu?",static_cast<unsigned long>(state.code));
            peer_text(state.peer,row,sizeof(row));
            const bool pair=confirm("CONFIRM BLUETOOTH PAIRING",detail,"Code matches - Pair",row);
            // A probe may close and another peer/code may already be pending.
            // Neither stale acceptance nor the stale dialog's false result
            // belongs to the replacement numeric-comparison request.
            if(same_pairing(state,bluetooth_files::snapshot())) bluetooth_files::confirm_pairing(pair,state);
            continue;
        }
        if(state.phase==P::Selecting) {
            bluetooth_files::Peer peers[8]{};const auto count=bluetooth_files::peers(peers,8);
            if(!count) { bluetooth_files::cancel("NO CLASSIC DEVICES FOUND");continue; }
            int selected=0;bool cancelled=false;
            while(true) {
                menu_window::header("SELECT FILE PUSH PEER","UP/DOWN SELECT  ENTER OK  ESC CANCEL");
                line(3,"PC must be discoverable. OPP checked after selection.");
                for(std::size_t i=0;i<count;++i) { peer_text(peers[i],row,sizeof(row));choice(5+i,row,selected==int(i)); }
                const auto key=menu_window::get_char_timeout(100);
                if(key==0xb5 && selected) --selected;
                else if(key==0xb6 && selected+1<int(count)) ++selected;
                else if(back(key)) { cancelled=true;break; }
                else if((key==10 || key==13) && !platform::last_key_repeat()) break;
                if(!bluetooth_files::active()) { cancelled=true;break; }
            }
            peer_text(peers[selected],row,sizeof(row));char detail[112];
            std::snprintf(detail,sizeof(detail),"%.79s  %lu bytes",state.object.name,static_cast<unsigned long>(state.object.size));
            if(cancelled || !confirm("SEND SAVED FILE?",detail,"Send",row)) bluetooth_files::cancel();
            else bluetooth_files::select_peer(peers[selected]);
            continue;
        }
        if(state.phase==P::ConfirmReceive) {
            bool allowed=!bluetooth_files::receive_protected();
            if(!allowed) { bluetooth_files::cancel("PROTECTED / IN-USE / TOO LONG FILE PATH");continue; }
            peer_text(state.peer,row,sizeof(row));char detail[112];
            if(state.object.size_known) std::snprintf(detail,sizeof(detail),"%s  %lu bytes",state.object.name,static_cast<unsigned long>(state.object.size));
            else std::snprintf(detail,sizeof(detail),"%s  Size unknown (32MiB max)",state.object.name);
            allowed=confirm("RECEIVE FILE?",detail,"Receive",row);bool overwrite=false;
            if(allowed && bluetooth_files::receive_exists()) overwrite=allowed=confirm("OVERWRITE EXISTING FILE?",state.object.name,"Overwrite","The original remains until successful commit.");
            bluetooth_files::confirm_receive(allowed,overwrite);continue;
        }
        if(state.phase==P::Complete || state.phase==P::Failed || state.phase==P::Cancelled) {
            // Let the final response leave the RFCOMM queue before teardown.
            bluetooth_files::poll();changed=receive && state.saved;
            result(state.message);break;
        }
        const auto now=platform::monotonic_millis();
        if(state.phase!=previous || std::uint32_t(now-painted)>=200) {
            painted=now;previous=state.phase;
            menu_window::header(receive?"BLUETOOTH RECEIVE":"BLUETOOTH SEND","ESC CANCEL  FINAL SUCCESS REQUIRED");
            line(3,phase_text(state.phase,receive));peer_text(state.peer,row,sizeof(row));line(5,row);
            line(6,state.object.name);
            if(state.phase==P::Sending || state.phase==P::Receiving) {
                if(state.object.size_known) {
                    const auto percent=state.object.size?std::uint32_t(std::uint64_t(state.bytes)*100/state.object.size):0;
                    char bar[21];for(unsigned i=0;i<20;++i)bar[i]=i<percent/5?'#':'.';bar[20]=0;
                    std::snprintf(row,sizeof(row),"[%s] %3lu%%",bar,static_cast<unsigned long>(percent));line(8,row);
                    std::snprintf(row,sizeof(row),"%lu / %lu bytes",static_cast<unsigned long>(state.bytes),static_cast<unsigned long>(state.object.size));line(9,row);
                } else {
                    const char spinner[]="|/-\\";
                    std::snprintf(row,sizeof(row),"[%c] %lu bytes - total unknown",spinner[(now/200)%4],static_cast<unsigned long>(state.bytes));line(8,row);
                }
                line(11,"100% bytes is not final confirmation / commit.");
            } else if(state.phase==P::Finalizing) {
                line(8,"Waiting for the peer to finish OBEX.");
                line(10,receive?"The file is saved. Keep this session open.":"Keep the peer's receive window open.");
                line(11,"Bytes sent alone do not mean peer success.");
            } else if(receive) {
                file_paths::format_root_path(path,row,sizeof(row));line(8,row);
                if(state.phase==P::Waiting) {
                    std::snprintf(row,sizeof(row),"Receive wait: %lu seconds remaining",static_cast<unsigned long>(state.waiting_seconds));line(9,row);
                }
                line(10,"Start Send file on your Windows / Mac peer.");
            }
            else line(8,"Start Receive file on the peer before Send.");
        }
        const auto key=menu_window::get_char_timeout(100);
        if(back(key)) bluetooth_files::cancel();
    }
    return changed;
}
}
