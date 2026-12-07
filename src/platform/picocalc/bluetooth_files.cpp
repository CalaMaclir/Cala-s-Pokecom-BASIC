#include "bluetooth_files.hpp"
#include "bluetooth_manager.hpp"
#include "bluetooth_hid_keyboard.hpp"
#include "bluetooth_hid_ble_keyboard.hpp"
#include "bluetooth_device_registry.hpp"
#include "storage.hpp"
#include "safe_file.hpp"
#include "file_path.hpp"
#include "file_management.hpp"
#include "program_file_guard.hpp"
#include "platform.hpp"
#include "btstack.h"
#include "classic/sdp_client_rfcomm.h"
#include "pico/cyw43_arch.h"
#include "wireless.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

namespace rmb::bluetooth_files {
namespace {
constexpr std::uint8_t server_channel=10;
constexpr std::size_t peer_capacity=8;
constexpr std::uint32_t receive_wait_ms=300000;
constexpr std::uint32_t peer_close_grace_ms=250;
bluetooth_opp::Core core;
bluetooth_opp::Frames frames;
SafeFileWriter writer;
FILE* source=nullptr;
const char* filesystem_root="/";
Peer discovered[peer_capacity]{},target{};
bluetooth_manager::PairedDeviceInfo previous_keyboard{};
std::size_t discovered_count=0;
char directory[80]{},current[80]{},receive_path[80]{},error[48]="READY";
std::uint8_t record[160]{};
btstack_packet_callback_registration_t events{};
hci_con_handle_t connection=HCI_CON_HANDLE_INVALID;
std::uint16_t cid=0,mtu=1024,tx_offset=0,tx_length=0;
std::uint8_t remote_channel=0;
std::uint32_t started=0,activity=0,pair_code=0,record_handle=0,peer_closed_at=0;
bool owns=false,receiver=false,lease=false,registered=false,inquiry=false,query=false;
bool target_valid=false,pair_pending=false,bond_pending=false,opened=false,closed=false;
bool queue_error=false,tx_done=false,in_poll=false,overwrite_allowed=false,saved=false,pending_release=false;
bool closing=false,setup_closed=false,peer_closing=false;
Phase phase=Phase::Idle;
void message(const char* text) { std::snprintf(error,sizeof(error),"%s",text); }
bool same(const std::uint8_t* address) { return target_valid && !std::memcmp(target.address,address,6); }
void clean_name(char* out,const std::uint8_t* name,std::size_t size) {
    size=std::min<std::size_t>(size,sizeof(target.name)-1);
    for(std::size_t i=0;i<size;++i) out[i]=name[i]>=32 && name[i]<=126?char(name[i]):'?';
    out[size]=0;
}
void disconnect_locked() {
    tx_length=0;
    if(closing) {
        // BTstack reports peer DISC before sending its UA. Give that reply a
        // bounded opportunity to leave; unrelated traffic cannot extend it.
        if(peer_closing && std::uint32_t(platform::monotonic_millis()-peer_closed_at)>=peer_close_grace_ms) {
            peer_closing=false;
            if(connection!=HCI_CON_HANDLE_INVALID) gap_disconnect(connection);
        }
        return;
    }
    closing=true;
    // Deliver OBEX's final response before closing its bearer. Only after
    // RFCOMM acknowledges closure may the sole underlying ACL be released.
    if(cid) {
        // A connecting channel cannot send DISC yet. Cancel its ACL instead
        // and retain ownership until the late OPENED/failure event retires it.
        if(rfcomm_disconnect(cid) && connection!=HCI_CON_HANDLE_INVALID) gap_disconnect(connection);
    }
    else if(connection!=HCI_CON_HANDLE_INVALID) gap_disconnect(connection);
}
void make_record() {
    de_create_sequence(record);
    de_add_number(record,DE_UINT,DE_SIZE_16,0x0000);
    record_handle=sdp_create_service_record_handle();
    de_add_number(record,DE_UINT,DE_SIZE_32,record_handle);
    de_add_number(record,DE_UINT,DE_SIZE_16,0x0001);
    auto* classes=de_push_sequence(record);
    de_add_number(classes,DE_UUID,DE_SIZE_16,0x1105);de_pop_sequence(record,classes);
    de_add_number(record,DE_UINT,DE_SIZE_16,0x0004);
    auto* protocols=de_push_sequence(record);
    auto* item=de_push_sequence(protocols);de_add_number(item,DE_UUID,DE_SIZE_16,0x0100);de_pop_sequence(protocols,item);
    item=de_push_sequence(protocols);de_add_number(item,DE_UUID,DE_SIZE_16,0x0003);
    de_add_number(item,DE_UINT,DE_SIZE_8,server_channel);de_pop_sequence(protocols,item);
    item=de_push_sequence(protocols);de_add_number(item,DE_UUID,DE_SIZE_16,0x0008);de_pop_sequence(protocols,item);
    de_pop_sequence(record,protocols);
    de_add_number(record,DE_UINT,DE_SIZE_16,0x0005);
    item=de_push_sequence(record);de_add_number(item,DE_UUID,DE_SIZE_16,0x1002);de_pop_sequence(record,item);
    de_add_number(record,DE_UINT,DE_SIZE_16,0x0009);
    auto* profiles=de_push_sequence(record);item=de_push_sequence(profiles);
    de_add_number(item,DE_UUID,DE_SIZE_16,0x1105);de_add_number(item,DE_UINT,DE_SIZE_16,0x0100);
    de_pop_sequence(profiles,item);de_pop_sequence(record,profiles);
    de_add_number(record,DE_UINT,DE_SIZE_16,0x0303);
    item=de_push_sequence(record);de_add_number(item,DE_UINT,DE_SIZE_8,0xff);de_pop_sequence(record,item);
    de_add_number(record,DE_UINT,DE_SIZE_16,0x0100);
    char name[]="CPB File Push";de_add_data(record,DE_STRING,std::strlen(name),reinterpret_cast<std::uint8_t*>(name));
    btstack_assert(de_get_len(record)<=sizeof(record));
}
void handler(std::uint8_t type,std::uint16_t channel,std::uint8_t* packet,std::uint16_t size) {
    if(type==RFCOMM_DATA_PACKET) {
        if(owns && channel==cid && (setup_closed || !frames.push(packet,size))) queue_error=true;
        activity=platform::monotonic_millis();return;
    }
    if(type!=HCI_EVENT_PACKET) return;
    bd_addr_t address{};
    switch(hci_event_packet_get_type(packet)) {
    case GAP_EVENT_INQUIRY_RESULT:
        if(!owns || !inquiry) break;
        gap_event_inquiry_result_get_bd_addr(packet,address);
        {
            std::size_t i=0;for(;i<discovered_count;++i) if(!std::memcmp(discovered[i].address,address,6)) break;
            if(i==discovered_count) { if(i==peer_capacity) break; ++discovered_count;std::memcpy(discovered[i].address,address,6); }
            if(gap_event_inquiry_result_get_name_available(packet))
                clean_name(discovered[i].name,gap_event_inquiry_result_get_name(packet),gap_event_inquiry_result_get_name_len(packet));
        }
        break;
    case GAP_EVENT_INQUIRY_COMPLETE: if(owns && inquiry) { inquiry=false;phase=Phase::Selecting; } break;
    case HCI_EVENT_CONNECTION_COMPLETE:
        if((!owns && !pending_release) || hci_event_connection_complete_get_status(packet)) break;
        hci_event_connection_complete_get_bd_addr(packet,address);
        if(same(address) || (owns && receiver && phase==Phase::Waiting && !target_valid)) {
            std::memcpy(target.address,address,6);target_valid=true;
            connection=hci_event_connection_complete_get_connection_handle(packet);
            if(closing || setup_closed || pending_release) {
                if(!cid || rfcomm_disconnect(cid)) gap_disconnect(connection);
            }
        }
        break;
    case HCI_EVENT_LINK_KEY_NOTIFICATION:
        hci_event_link_key_request_get_bd_addr(packet,address);
        if(owns && same(address)) bond_pending=true;
        break;
    case RFCOMM_EVENT_INCOMING_CONNECTION:
        rfcomm_event_incoming_connection_get_bd_addr(packet,address);
        {
            auto incoming=rfcomm_event_incoming_connection_get_rfcomm_cid(packet);
            if(!owns || !receiver || cid || closing || setup_closed || (target_valid && !same(address)) || core.terminal()) {
                rfcomm_decline_connection(incoming);break;
            }
            std::memcpy(target.address,address,6);target_valid=true;cid=incoming;
            connection=rfcomm_event_incoming_connection_get_con_handle(packet);
            // Level 3 requires authenticated, encrypted SSP bonding. The UI
            // numeric decision is routed to this session's exact peer only.
            rfcomm_accept_connection(cid);
        }
        break;
    case RFCOMM_EVENT_CHANNEL_OPENED:
        if((!owns && !pending_release) || rfcomm_event_channel_opened_get_rfcomm_cid(packet)!=cid) break;
        if(rfcomm_event_channel_opened_get_status(packet)) {
            // BTstack finalizes a never-opened channel with OPENED failure,
            // not CHANNEL_CLOSED. Do not keep its CID/keyboard owner forever.
            cid=0;closed=true;tx_length=0;
            if(owns) queue_error=true;
            if(closing && connection!=HCI_CON_HANDLE_INVALID) gap_disconnect(connection);
            break;
        }
        connection=rfcomm_event_channel_opened_get_con_handle(packet);
        if(closing || setup_closed || pending_release) {
            if(rfcomm_disconnect(cid)) gap_disconnect(connection);
            break;
        }
        mtu=std::min<std::uint16_t>(1024,rfcomm_event_channel_opened_get_max_frame_size(packet));
        if(!mtu) { queue_error=true;break; } opened=true;activity=platform::monotonic_millis();
        break;
    case RFCOMM_EVENT_CHANNEL_CLOSED:
        if(rfcomm_event_channel_closed_get_rfcomm_cid(packet)==cid) {
            cid=0;closed=true;tx_length=0;
            if(connection!=HCI_CON_HANDLE_INVALID) {
                if(closing) gap_disconnect(connection); // our DISC's UA arrived
                else { closing=peer_closing=true;peer_closed_at=platform::monotonic_millis(); }
            }
        }
        break;
    case HCI_EVENT_DISCONNECTION_COMPLETE:
        if(hci_event_disconnection_complete_get_connection_handle(packet)==connection) {
            connection=HCI_CON_HANDLE_INVALID;closed=true;tx_length=0;peer_closing=false;
        }
        break;
    case RFCOMM_EVENT_CAN_SEND_NOW:
        if(!owns || rfcomm_event_can_send_now_get_rfcomm_cid(packet)!=cid || !tx_length) break;
        {
            const auto n=std::min<std::uint16_t>(mtu,tx_length-tx_offset);
            if(rfcomm_send(cid,const_cast<std::uint8_t*>(core.output())+tx_offset,n)) { queue_error=true;break; }
            tx_offset+=n;activity=platform::monotonic_millis();
            if(tx_offset==tx_length) { tx_length=0;tx_done=true; }
            else rfcomm_request_can_send_now_event(cid);
        }
        break;
    case SDP_EVENT_QUERY_RFCOMM_SERVICE:
        if(owns && query && !remote_channel) remote_channel=sdp_event_query_rfcomm_service_get_rfcomm_channel(packet);
        break;
    case SDP_EVENT_QUERY_COMPLETE:
        if(!query) break;
        query=false;
        if(!owns) break;
        if(sdp_event_query_complete_get_status(packet) || !remote_channel) { queue_error=true;break; }
        phase=Phase::Connecting;
        if(rfcomm_create_channel_with_initial_credits(handler,target.address,remote_channel,1,&cid)) queue_error=true;
        break;
    default: break;
    }
}
bool open_file(void*,const bluetooth_opp::Object& object) {
    if(!file_paths::join(directory,object.name,receive_path,sizeof(receive_path)) ||
       file_management::protected_name(receive_path,current)) { message("PROTECTED / TOO LONG PATH");return false; }
    struct stat info{};char physical[96]{};file_paths::physical(filesystem_root,receive_path,physical,sizeof(physical));
    if(stat(physical,&info)==0 && (!overwrite_allowed || !S_ISREG(info.st_mode))) { message("OVERWRITE NOT CONFIRMED / NOT A FILE");return false; }
    if(!writer.open(receive_path,"BTOPP",filesystem_root)) { message(writer.error());return false; }
    return true;
}
bool write_file(void*,const std::uint8_t* data,std::size_t size) {
    if(!storage::firmware_owns_card() || !storage::available()) { message("SD UNAVAILABLE");return false; }
    const bool ok=writer.write(data,size);if(!ok)message(writer.error());return ok;
}
bool commit_file(void*) { const bool ok=writer.commit();saved=ok;message(writer.error());return ok; }
void abort_file(void*) { writer.abort(); }
bool read_file(void*,std::uint8_t* data,std::size_t size) {
    return storage::firmware_owns_card() && storage::available() && source && std::fread(data,1,size,source)==size;
}
bluetooth_opp::Files files() { return {nullptr,open_file,write_file,commit_file,abort_file,read_file}; }
void ready_locked() {
    gap_set_bondable_mode(1);
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_DISPLAY_YES_NO);
    gap_ssp_set_authentication_requirement(SSP_IO_AUTHREQ_MITM_PROTECTION_REQUIRED_GENERAL_BONDING);
    gap_set_security_level(LEVEL_3);
    if(receiver) {
        // Advertise the Object Transfer service class only while Files waits
        // for a push. The manager restores CPB's idle class after closure.
        gap_set_class_of_device(0x101f00);
        make_record();
        if(sdp_register_service(record)) { queue_error=true;return; }
        registered=true;gap_discoverable_control(1);gap_connectable_control(1);phase=Phase::Waiting;
        // The five-minute offer window begins when reception is armed,
        // excluding Bluetooth startup and keyboard-disconnection time.
        started=platform::monotonic_millis();
    } else {
        phase=Phase::Searching;inquiry=true;
        if(gap_inquiry_start(5)) { inquiry=false;queue_error=true; }
    }
    activity=platform::monotonic_millis();
}
}
void stack_init_locked() {
    rfcomm_init();
    rfcomm_set_required_security_level(LEVEL_3);
    rfcomm_register_service_with_initial_credits(handler,server_channel,1024,1);
    events.callback=handler;hci_add_event_handler(&events);
}
void on_bluetooth_disabled_locked() {
    pending_release=false;closing=setup_closed=peer_closing=false;query=false;cid=0;connection=HCI_CON_HANDLE_INVALID;
    frames.clear();tx_length=0;previous_keyboard={};
    bluetooth_manager::claim_file_session(false);
}
bool handle_confirmation_locked(const std::uint8_t address[6],std::uint32_t code) {
    if(!owns || closing || setup_closed || core.terminal() || (receiver && phase!=Phase::Waiting && !target_valid)) return false;
    if(!target_valid && receiver && phase==Phase::Waiting) { std::memcpy(target.address,address,6);target_valid=true; }
    if(!same(address)) return false;
    pair_code=code;pair_pending=true;activity=platform::monotonic_millis();return true;
}
bool active() { return owns; }
bool keyboard_busy() {
    if(!wireless::initialized()) return false;
    cyw43_arch_lwip_begin();bool busy=bluetooth_hid::busy_locked() || bluetooth_hid_ble::busy_locked();cyw43_arch_lwip_end();return busy;
}
bool begin(bool receive,const char* path,const char* current_file,bool disconnect_keyboard,const char* root) {
    if(owns || query || pending_release) { message("BLUETOOTH TRANSFER BUSY");return false; }
    if(!storage::firmware_owns_card() || !storage::available()) { message("SD UNAVAILABLE / USB STORAGE");return false; }
    if(platform::audio_diagnostics().file_active || platform::audio_playing()) { message("STOP AUDIO FIRST");return false; }
    if(!path || !file_paths::valid_relative(path,receive)) { message("BAD PATH");return false; }
    if(keyboard_busy() && !disconnect_keyboard) { message("KEYBOARD DISCONNECT NOT CONFIRMED");return false; }
    if(!root || !*root) { message("BAD FILESYSTEM ROOT");return false; }
    filesystem_root=root;
    if(!storage::try_lock()) { message("SD BUSY");return false; } lease=true;
    previous_keyboard={};
    // Filter through the existing collector into one record; a 32-entry
    // temporary bond table would consume unnecessary foreground stack.
    bluetooth_manager::paired_devices(&previous_keyboard,1,true);
    receiver=receive;target={};target_valid=false;discovered_count=0;receive_path[0]=0;
    std::snprintf(current,sizeof(current),"%s",current_file?current_file:"");
    if(receive) { std::strcpy(directory,path);core.receive(files()); }
    else {
        char physical[96]{};struct stat st{};
        if(!file_paths::physical(filesystem_root,path,physical,sizeof(physical)) || stat(physical,&st) ||
           !S_ISREG(st.st_mode) || st.st_size<0 || std::uint64_t(st.st_size)>bluetooth_opp::file_limit ||
           !program_files::visible_for_transfer(path)) { storage::unlock();lease=false;message("BAD FILE / OVER 32MiB");return false; }
        source=std::fopen(physical,"rb");
        if(!source || !core.send(files(),file_paths::basename(path),st.st_size)) {
            if(source)std::fclose(source);source=nullptr;storage::unlock();lease=false;message("CANNOT OPEN SEND FILE");return false;
        }
    }
    frames.clear();cid=0;connection=HCI_CON_HANDLE_INVALID;remote_channel=0;tx_length=0;
    pair_pending=bond_pending=opened=closed=queue_error=tx_done=overwrite_allowed=saved=closing=setup_closed=peer_closing=false;
    started=activity=platform::monotonic_millis();core.activity(started);message("PREPARING BLUETOOTH");
    // Claim before powering HCI on: its WORKING event must not auto-reconnect
    // a keyboard into the slot reserved by this explicit transfer operation.
    if(wireless::initialized())cyw43_arch_lwip_begin();
    owns=true;bluetooth_manager::claim_file_session(true);
    if(wireless::initialized())cyw43_arch_lwip_end();
    if(!bluetooth_manager::enable()) {
        owns=false;bluetooth_manager::claim_file_session(false);
        if(source)std::fclose(source);source=nullptr;
        storage::unlock();lease=false;message(bluetooth_manager::last_error());return false;
    }
    // Public cancellation APIs retain their existing query/disconnection owner.
    bluetooth_hid::cancel_scan();bluetooth_hid_ble::cancel_scan();
    bluetooth_hid::cancel_connect();bluetooth_hid_ble::cancel_connect();
    bluetooth_hid::disconnect();bluetooth_hid_ble::disconnect();
    phase=Phase::KeyboardDisconnect;return true;
}
void poll() {
    if(in_poll) return;
    if(!owns) {
        if(pending_release && wireless::initialized()) {
            cyw43_arch_lwip_begin();
            disconnect_locked();
            const bool released=!query && connection==HCI_CON_HANDLE_INVALID && !cid;
            if(released) { bluetooth_manager::claim_file_session(false);bluetooth_manager::restore_idle_classic_security_locked();pending_release=false; }
            cyw43_arch_lwip_end();
            if(released) {
                if(previous_keyboard.profile==bluetooth::Profile::HidKeyboard) bluetooth_hid::connect_paired_keyboard(previous_keyboard.address);
                else if(previous_keyboard.profile==bluetooth::Profile::BleKeyboard)
                    bluetooth_hid_ble::connect_paired_keyboard(previous_keyboard.address,previous_keyboard.address_type,previous_keyboard.name);
                previous_keyboard={};
            }
        }
        return;
    }
    in_poll=true;
    cyw43_arch_lwip_begin();
    if(phase==Phase::KeyboardDisconnect) {
        if(hci_get_state()==HCI_STATE_WORKING && !bluetooth_hid::busy_locked() && !bluetooth_hid_ble::busy_locked()) ready_locked();
        else if(std::uint32_t(platform::monotonic_millis()-started)>10000) queue_error=true;
    }
    const bool overflow=queue_error;queue_error=false;
    const bool disconnected=closed;closed=false;
    const bool connected=opened;opened=false;
    const bool sent=tx_done;tx_done=false;
    const bool bond=bond_pending;bond_pending=false;
    cyw43_arch_lwip_end();
    if(bond) {
        cyw43_arch_lwip_begin();bluetooth::remember_device(target.address,target.name,bluetooth::Profile::FilePush);cyw43_arch_lwip_end();
    }
    if(sent) core.sent();
    if(overflow && (!core.terminal() || core.output_size() || setup_closed)) { setup_closed=false;core.sent();core.fail(saved?"SAVED - PEER COMPLETION UNCONFIRMED":"BLUETOOTH / QUEUE / OPP SERVICE ERROR"); }
    if(connected && !core.terminal()) { core.connected();phase=receiver?Phase::Waiting:Phase::Connecting; }
    // A peer's last response and bearer closure can arrive before one poll.
    // Consume borrowed bytes copied by the IRQ before interpreting closure.
    // Four bounded queue slots cover all currently available wire fragments.
    for(unsigned step=0;step<4 && !core.blocked();++step) {
        cyw43_arch_lwip_begin();const auto* data=frames.data();const auto size=frames.size();cyw43_arch_lwip_end();
        if(!size) break;
        const auto consumed=core.feed(data,size);
        cyw43_arch_lwip_begin();
        const bool drained=frames.consume(consumed);
        if(drained && cid && !core.terminal()) rfcomm_grant_credits(cid,1);
        cyw43_arch_lwip_end();
    }
    cyw43_arch_lwip_begin();const bool empty_queue=!frames.size();cyw43_arch_lwip_end();
    const bool setup_only=receiver && !saved && !core.receive_started() && empty_queue &&
        (!core.terminal() || (core.state()==bluetooth_opp::State::Cancelled && !std::strcmp(core.error(),"PEER DISCONNECTED")));
    if(disconnected) {
        if(setup_only) { core.sent();setup_closed=true; }
        else core.peer_closed();
    }
    // Windows may pair or probe the service, close it, then offer the file on
    // a new connection. Such setup closure keeps this explicitly armed wait.
    // User Cancel, peer ABORT, malformed data and a started PUT are excluded.
    if(setup_only && core.state()==bluetooth_opp::State::Cancelled) setup_closed=true;
    // Refresh the timestamp after draining frames. An IRQ may have queued a
    // new response or pairing request after the first event snapshot above.
    cyw43_arch_lwip_begin();const auto now_activity=activity;const bool awaiting_pair=pair_pending;cyw43_arch_lwip_end();
    core.activity(now_activity);
    const auto now=platform::monotonic_millis();
    if(core.state()==bluetooth_opp::State::Complete && core.output_size() &&
       std::uint32_t(now-now_activity)>=30000) {
        cyw43_arch_lwip_begin();tx_length=0;cyw43_arch_lwip_end();
        core.sent();core.fail("SAVED - PEER COMPLETION UNCONFIRMED");
    } else if(receiver && !core.receive_started() && (!core.terminal() || setup_closed) &&
              std::uint32_t(now-started)>=receive_wait_ms) {
        setup_closed=false;core.sent();core.fail("RECEIVE WAIT TIMEOUT");
    } else if(awaiting_pair) {
        // Pairing has its own confirmation deadline in both directions; do
        // not let the ordinary 30-second protocol timer expire underneath it.
        if(std::uint32_t(now-now_activity)>=60000) { setup_closed=false;core.sent();core.fail("PAIRING TIMEOUT"); }
    } else if(receiver && !core.receive_started() && (!core.terminal() || setup_closed)) {
        // Paired idle/setup links may remain open while the PC chooses a file.
    } else if(phase!=Phase::Searching && phase!=Phase::Selecting) core.tick(now);
    if(!storage::available() || !storage::firmware_owns_card()) { setup_closed=false;core.sent();core.fail("SD REMOVED / UNAVAILABLE"); }
    if(setup_closed) phase=Phase::Waiting;
    else if(core.state()==bluetooth_opp::State::ConfirmReceive) {
        file_paths::join(directory,core.object().name,receive_path,sizeof(receive_path));phase=Phase::ConfirmReceive;
    } else if(core.state()==bluetooth_opp::State::Sending) phase=Phase::Sending;
    else if(core.state()==bluetooth_opp::State::Receiving) phase=Phase::Receiving;
    else if(core.state()==bluetooth_opp::State::Disconnecting) phase=Phase::Finalizing;
    else if(core.state()==bluetooth_opp::State::Complete) phase=core.output_size()?Phase::Finalizing:Phase::Complete;
    else if(core.state()==bluetooth_opp::State::Failed) phase=Phase::Failed;
    else if(core.state()==bluetooth_opp::State::Cancelled) phase=Phase::Cancelled;
    cyw43_arch_lwip_begin();
    if(core.terminal() && pair_pending) {
        gap_ssp_confirmation_negative(target.address);pair_pending=false;
    }
    if(core.output_size() && !tx_length && !tx_done && cid) {
        tx_offset=0;tx_length=core.output_size();rfcomm_request_can_send_now_event(cid);
    }
    if(core.terminal() && !core.output_size()) tx_length=0;
    if(setup_closed) {
        if(!core.output_size() && !tx_length) disconnect_locked();
        if(!cid && connection==HCI_CON_HANDLE_INVALID) {
            // receive_started()==false guarantees no open writer/callback I/O
            // during this reset. Hold the event lock through the whole rearm
            // so late old-peer events cannot overwrite a new connection.
            frames.clear();tx_length=tx_offset=0;tx_done=opened=closed=pair_pending=overwrite_allowed=false;
            target={};target_valid=false;closing=setup_closed=peer_closing=false;
            core.receive(files());activity=now;core.activity(now);phase=Phase::Waiting;
            message("WAITING FOR FILE PUSH");
        }
    } else if(core.terminal() && !core.output_size() && !tx_length) disconnect_locked();
    cyw43_arch_lwip_end();
    in_poll=false;
}
Snapshot snapshot() {
    Snapshot out;
    if(wireless::initialized()) cyw43_arch_lwip_begin();
    out.phase=pair_pending?Phase::Pairing:phase;out.peer=target;out.code=pair_code;
    if(wireless::initialized()) cyw43_arch_lwip_end();
    out.object=core.object();out.bytes=core.bytes();out.saved=saved;
    if(owns && receiver && phase==Phase::Waiting) {
        const auto elapsed=std::uint32_t(platform::monotonic_millis()-started);
        if(elapsed<receive_wait_ms) out.waiting_seconds=(receive_wait_ms-elapsed+999)/1000;
    }
    std::snprintf(out.message,sizeof(out.message),"%s",owns && core.terminal()?core.error():error);return out;
}
std::size_t peers(Peer* out,std::size_t capacity) {
    cyw43_arch_lwip_begin();const auto n=std::min(capacity,discovered_count);
    for(std::size_t i=0;i<n;++i)out[i]=discovered[i];cyw43_arch_lwip_end();return n;
}
bool select_peer(const Peer& peer) {
    if(!owns || receiver || phase!=Phase::Selecting) return false;
    cyw43_arch_lwip_begin();target=peer;target_valid=true;remote_channel=0;query=true;
    phase=Phase::ServiceSearch;activity=platform::monotonic_millis();
    const auto status=sdp_client_query_rfcomm_channel_and_name_for_service_class_uuid(handler,target.address,0x1105);
    if(status) { query=false;queue_error=true; }
    cyw43_arch_lwip_end();return status==0;
}
namespace {
bool confirm_pairing_checked(bool yes,const Snapshot* expected) {
    bool declined=false,matched=false;
    cyw43_arch_lwip_begin();
    if(owns && pair_pending && !closed && !closing && !setup_closed && !core.terminal() &&
       (!expected || (pair_code==expected->code && !std::memcmp(target.address,expected->peer.address,6)))) {
        if(yes) gap_ssp_confirmation_response(target.address);else gap_ssp_confirmation_negative(target.address);
        declined=!yes;matched=true;pair_pending=false;activity=platform::monotonic_millis();
    }
    cyw43_arch_lwip_end();
    if(declined)cancel("PAIRING DECLINED");
    return matched;
}
}
void confirm_pairing(bool yes) { confirm_pairing_checked(yes,nullptr); }
bool confirm_pairing(bool yes,const Snapshot& expected) { return confirm_pairing_checked(yes,&expected); }
bool receive_protected() {
    return !file_paths::join(directory,core.object().name,receive_path,sizeof(receive_path)) || file_management::protected_name(receive_path,current);
}
bool receive_exists() {
    char path[96]{};struct stat info{};
    return file_paths::physical(filesystem_root,receive_path,path,sizeof(path)) && stat(path,&info)==0;
}
void confirm_receive(bool yes,bool overwrite) {
    overwrite_allowed=overwrite;
    core.approve(yes);core.activity(platform::monotonic_millis());
    cyw43_arch_lwip_begin();activity=platform::monotonic_millis();cyw43_arch_lwip_end();
}
void cancel(const char* reason) {
    if(!owns) return;setup_closed=false;core.cancel(reason);phase=Phase::Cancelled;
    cyw43_arch_lwip_begin();
    if(pair_pending)gap_ssp_confirmation_negative(target.address);pair_pending=false;
    if(inquiry)gap_inquiry_stop();inquiry=false;disconnect_locked();
    cyw43_arch_lwip_end();
}
void finish() {
    if(!owns) return;
    if(!core.terminal())cancel();
    writer.abort();if(source)std::fclose(source);source=nullptr;
    if(lease)storage::unlock();lease=false;
    cyw43_arch_lwip_begin();
    if(inquiry)gap_inquiry_stop();inquiry=false;
    if(registered)sdp_unregister_service(record_handle);registered=false;
    gap_discoverable_control(0);disconnect_locked();frames.clear();owns=false;
    pending_release=true;gap_set_bondable_mode(0);gap_set_security_level(LEVEL_2);
    bluetooth_manager::restore_idle_classic_security_locked();
    cyw43_arch_lwip_end();phase=Phase::Idle;
    // Keep keyboard/query ownership until late closure; do not make a busy
    // sole HCI slot available merely because the Files window has closed.
    poll();
}
}
