#include "benchmark_platform.hpp"
#include "bluetooth_files.hpp"
#include "bluetooth_files_ui.hpp"
#include "menu_window.hpp"
namespace {
rmb::bluetooth_files::Snapshot state;
bool session=false,keyboard=false,save=false,overwrite=false;
bool send_closing=false;
int begins=0,finishes=0,approvals=0,pairings=0,pair_approvals=0,pair_declines=0;
std::function<void()> poll_hook;
void keys(std::initializer_list<int> value) {
    editor_keys=value;editor_key_index=0;rmb::platform::host_key_repeats.clear();ui_popup_texts.clear();ui_before_key={};
    rmb::menu_window::key_owner.reset();rmb::input_hotkeys::transition_claimed_key=-1;
    poll_hook={};
}
bool saw(const char* text) { for(auto& s:ui_popup_texts)if(s.find(text)!=std::string::npos)return true;return false; }
}
namespace rmb::bluetooth_files {
bool begin(bool receive,const char*,const char*,bool consent,const char*) {
    assert(!keyboard || consent);++begins;session=true;
    if(!receive) state.phase=Phase::Selecting;
    return true;
}
void poll() { if(poll_hook)poll_hook(); }
Snapshot snapshot() { return state; }
std::size_t peers(Peer* peers,std::size_t) { peers[0]={};std::strcpy(peers[0].name,"TEST PC");return 1; }
bool select_peer(const Peer&) { state.phase=send_closing?Phase::Finalizing:Phase::Complete;std::strcpy(state.message,"PEER CONFIRMED");return true; }
void confirm_pairing(bool yes) { if(yes)++pair_approvals;else ++pair_declines;if(state.phase!=Phase::Pairing)return;++pairings;if(!yes)cancel();else state.phase=Phase::ConfirmReceive; }
bool confirm_pairing(bool yes,const Snapshot& expected) {
    if(expected.phase!=Phase::Pairing || state.phase!=Phase::Pairing || expected.code!=state.code ||
        std::memcmp(expected.peer.address,state.peer.address,sizeof(state.peer.address))) return false;
    confirm_pairing(yes);return true;
}
void confirm_receive(bool yes,bool replace) { ++approvals;overwrite=replace;state.phase=yes?Phase::Complete:Phase::Cancelled;state.saved=yes; }
bool receive_exists() { return save; }
bool receive_protected() { return false; }
void cancel(const char* reason) { state.phase=Phase::Cancelled;std::snprintf(state.message,sizeof(state.message),"%s",reason); }
void finish() { ++finishes;session=false; }
bool active() { return session; }
bool keyboard_busy() { return keyboard; }
}
int main() {
    using namespace rmb;
    platform::command_input_cursor_enabled=true;
    keys({13});assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));assert(!begins);
    state={};state.phase=bluetooth_files::Phase::ConfirmReceive;std::strcpy(state.object.name,"NEW.BAS");
    state.object.size_known=true;state.object.size=42;
    keys({0xb6,13,13,13});assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));
    assert(approvals==1 && !overwrite && finishes==1 && platform::command_input_cursor_enabled);
    // Receive approval and overwrite are independent cancel-default dialogs.
    state.phase=bluetooth_files::Phase::ConfirmReceive;state.saved=false;save=true;
    keys({0xb6,13,0xb6,13,13,13});assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));
    assert(approvals==2 && !overwrite && finishes==2);
    state.phase=bluetooth_files::Phase::ConfirmReceive;state.saved=false;
    keys({0xb6,13,0xb6,13,0xb6,13,13});assert(bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));assert(overwrite);
    // Numeric comparison cannot inherit the receive-wait confirmation.
    state.phase=bluetooth_files::Phase::Pairing;state.saved=false;state.code=123456;
    keys({0xb6,13,13,13});assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));assert(pairings==1);
    assert(saw("123456"));
    keyboard=true;const int old=begins;keys({0xb6,13,13});
    assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS") && begins==old);keyboard=false;
    // Selecting a peer alone does not approve sending; Enter defaults Cancel.
    state={};std::strcpy(state.object.name,"SAVED.BAS");state.object.size=99;
    keys({13,13,13});assert(!bluetooth_files_ui::run(false,"SAVED.BAS","DIRTY.BAS"));assert(saw("SEND SAVED FILE?"));
    state.phase=bluetooth_files::Phase::Receiving;state.bytes=21;state.object.size=42;state.object.size_known=true;
    save=false;keys({0xb6,13,0xb1,13});assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));
    assert(saw("[##########..........]  50%"));
    state.phase=bluetooth_files::Phase::Receiving;state.object.size_known=false;
    keys({0xb6,13,0xb1,13});assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));assert(saw("total unknown"));
    // The receive window shows the bounded setup wait rather than silently
    // cancelling while the PC is pairing or its file chooser is open.
    state={};state.phase=bluetooth_files::Phase::Waiting;state.waiting_seconds=299;
    keys({0xb6,13,0xb1,13});assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));
    assert(saw("299 seconds remaining") && saw("Start Send file"));
    // A committed receive and an outgoing PUT use distinct close descriptions;
    // neither is reported as complete while the peer session is unfinished.
    state={};state.phase=bluetooth_files::Phase::Finalizing;state.saved=true;
    keys({0xb6,13,0xb1,13});assert(bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));
    assert(saw("SAVED - FINISHING PEER SESSION") && saw("Waiting for the peer to finish OBEX"));
    state={};send_closing=true;std::strcpy(state.object.name,"SAVED.BAS");
    keys({13,0xb6,13,0xb1,13});assert(!bluetooth_files_ui::run(false,"SAVED.BAS","DIRTY.BAS"));
    assert(saw("FILE SENT - CLOSING OBEX SESSION") && !saw("SAVED - FINISHING"));send_closing=false;
    // A closed pairing/service probe may return to receive wait. Drop the
    // obsolete numeric confirmation without requiring another key to leave it.
    state={};state.phase=bluetooth_files::Phase::Pairing;state.code=654321;
    keys({0xb6,13,0xb6,27,27,13});int probe_polls=0;const auto probe_pairings=pairings;
    poll_hook=[&] {
        if(session && state.phase==bluetooth_files::Phase::Pairing && ++probe_polls==3) {
            state.phase=bluetooth_files::Phase::Waiting;state.waiting_seconds=295;
        }
    };
    assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));poll_hook={};
    assert(pairings==probe_pairings && saw("295 seconds remaining") && editor_key_index==5);
    // A transport failure after selecting Pair must escape the confirmation
    // before Enter can accept it and must remain a failure in the result view.
    state={};state.phase=bluetooth_files::Phase::Pairing;state.code=654321;
    keys({0xb6,13,0xb6,13});int pairing_polls=0;const auto old_pairings=pairings;
    poll_hook=[&] {
        if(session && state.phase==bluetooth_files::Phase::Pairing && ++pairing_polls==3) {
            state.phase=bluetooth_files::Phase::Failed;std::strcpy(state.message,"PAIRING TRANSPORT FAILED");
        }
    };
    assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));poll_hook={};
    assert(pairings==old_pairings && state.phase==bluetooth_files::Phase::Failed && saw("PAIRING TRANSPORT FAILED"));
    // Platform work while waiting for Enter can fail or rearm the pairing
    // session too. Selected Pair must not approve the old code in either case.
    state={};state.phase=bluetooth_files::Phase::Pairing;
    keys({0xb6,13,0xb6,13,13});const auto failed_approvals=pair_approvals;
    ui_before_key=[&] {
        if(session && state.phase==bluetooth_files::Phase::Pairing && editor_key_index==3) {
            state.phase=bluetooth_files::Phase::Failed;std::strcpy(state.message,"CONNECTION FAILED WHILE WAITING FOR ENTER");
        }
    };
    assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));
    assert(pair_approvals==failed_approvals && state.phase==bluetooth_files::Phase::Failed && saw("CONNECTION FAILED WHILE WAITING"));
    state={};state.phase=bluetooth_files::Phase::Pairing;
    keys({0xb6,13,0xb6,13,27,13});const auto rearmed_approvals=pair_approvals;
    ui_before_key=[&] {
        if(session && state.phase==bluetooth_files::Phase::Pairing && editor_key_index==3) {
            state.phase=bluetooth_files::Phase::Waiting;state.waiting_seconds=294;
        }
    };
    assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));
    assert(pair_approvals==rearmed_approvals && saw("294 seconds remaining"));ui_before_key={};
    // The same Pairing phase is insufficient ownership: a replacement code
    // on the same peer must not inherit either the old approval or its false
    // return. The new dialog waits for a new cancel-default decision.
    state={};state.phase=bluetooth_files::Phase::Pairing;state.code=111111;state.peer.address[0]=1;
    keys({0xb6,13,0xb6,13,13,13});const auto code_approvals=pair_approvals,code_declines=pair_declines;
    bool new_code_waited=false;
    ui_before_key=[&] {
        if(session && state.phase==bluetooth_files::Phase::Pairing && editor_key_index==3) state.code=222222;
        if(session && state.phase==bluetooth_files::Phase::Pairing && editor_key_index==4) {
            assert(pair_approvals==code_approvals && pair_declines==code_declines && saw("222222"));
            new_code_waited=true;
        }
    };
    assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));
    assert(new_code_waited && pair_approvals==code_approvals && pair_declines==code_declines+1);
    // A replacement address must also get its own comparison even if it
    // happens to present the same number. Only the explicit new Pair is sent.
    state={};state.phase=bluetooth_files::Phase::Pairing;state.code=333333;state.peer.address[0]=1;
    keys({0xb6,13,0xb6,13,0xb6,13,13,13});const auto peer_approvals=pair_approvals,peer_declines=pair_declines;
    bool new_peer_waited=false;
    ui_before_key=[&] {
        if(session && state.phase==bluetooth_files::Phase::Pairing && editor_key_index==3) {
            state.peer.address[0]=2;std::strcpy(state.peer.name,"NEW PEER");
        }
        if(session && state.phase==bluetooth_files::Phase::Pairing && editor_key_index==4) {
            assert(pair_approvals==peer_approvals && pair_declines==peer_declines && saw("NEW PEER"));
            new_peer_waited=true;
        }
    };
    assert(!bluetooth_files_ui::run(true,"FOLDER","DIRTY.BAS"));
    assert(new_peer_waited && pair_approvals==peer_approvals+1 && pair_declines==peer_declines);ui_before_key={};
    assert(platform::command_input_cursor_enabled && !bluetooth_files::active());
    assert(input_hotkeys::transition_claimed_key==13);
    std::puts("Bluetooth UI default Cancel, pairing failure, wait countdown, session close, progress, cursor PASS");
}
