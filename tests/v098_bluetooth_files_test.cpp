#include "bluetooth_files.hpp"
#include "bluetooth_manager.hpp"
#include "bluetooth_hid_keyboard.hpp"
#include "bluetooth_hid_ble_keyboard.hpp"
#include "storage.hpp"
#include "platform.hpp"
#include "wireless.hpp"
#include "btstack.h"
#include "pico/cyw43_arch.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>
#include <unistd.h>
namespace {
int locks=0,credits=0,remembered=0,disconnects=0,reconnects=0,rfcomm_closes=0,acl_closes=0,sdp_regs=0;
int pairing_yes=0,pairing_no=0;
bool mounted=true,leased=false,host_audio=false,keyboard=false,claimed=false,bt=true,fail_write=false,fail_rename=false;
bool rfcomm_open=false;
std::uint32_t now=100;
btstack_packet_handler_t packets=nullptr,rfcomm_packets=nullptr;
std::vector<std::uint8_t> outgoing;
void io() { assert(locks==0); }
void event(std::vector<std::uint8_t> packet) {
    assert(packets);
    if(packet[0]==RFCOMM_EVENT_CHANNEL_OPENED) rfcomm_open=packet[2]==0;
    if(packet[0]==RFCOMM_EVENT_CHANNEL_CLOSED || packet[0]==HCI_EVENT_DISCONNECTION_COMPLETE) rfcomm_open=false;
    cyw43_arch_lwip_begin();packets(HCI_EVENT_PACKET,0,packet.data(),packet.size());cyw43_arch_lwip_end();
}
void data(std::vector<std::uint8_t> packet) { cyw43_arch_lwip_begin();rfcomm_packets(RFCOMM_DATA_PACKET,42,packet.data(),packet.size());cyw43_arch_lwip_end(); }
void open_peer() {
    // Generated accessors use little-endian connection IDs and reverse BD_ADDR.
    event({RFCOMM_EVENT_INCOMING_CONNECTION,11,6,5,4,3,2,1,10,42,0,77,0});
    event({RFCOMM_EVENT_CHANNEL_OPENED,15,0,6,5,4,3,2,1,77,0,10,42,0,0,4,1});
    rmb::bluetooth_files::poll();
}
void send_ready() { event({RFCOMM_EVENT_CAN_SEND_NOW,2,42,0});rmb::bluetooth_files::poll(); }
void close_link() {
    event({RFCOMM_EVENT_CHANNEL_CLOSED,2,42,0});rmb::bluetooth_files::poll();
    event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});rmb::bluetooth_files::poll();
}
void finish_receive() {
    using namespace rmb::bluetooth_files;
    assert(snapshot().phase==Phase::Finalizing && snapshot().saved);
    send_ready();assert(outgoing[0]==0xa0);
    data({0x81,0,8,0xcb,0,0,0,1});poll();assert(snapshot().phase==Phase::Finalizing);
    const auto acl_before=acl_closes,rfcomm_before=rfcomm_closes;
    send_ready();assert(outgoing[0]==0xa0 && snapshot().phase==Phase::Complete);
    assert(rfcomm_closes==rfcomm_before+1 && acl_closes==acl_before);
}
void put() {
    data({0x82,0,33,1,0,21,0,'T',0,'E',0,'S',0,'T',0,'.',0,'B',0,'A',0,'S',0,0,0xc3,0,0,0,1,0x49,0,4,123});
    // Correct length includes 3+19+5+4=31 bytes.
}
std::vector<std::uint8_t> read(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary);return {std::istreambuf_iterator<char>(file),{}};
}
}
void cyw43_arch_lwip_begin() { ++locks; }
void cyw43_arch_lwip_end() { assert(locks>0);--locks; }
extern "C" {
void hci_add_event_handler(btstack_packet_callback_registration_t* handler) { packets=handler->callback; }
HCI_STATE hci_get_state() { return HCI_STATE_WORKING; }
void rfcomm_init() {}
void rfcomm_set_required_security_level(gap_security_level_t level) { assert(level==LEVEL_3); }
std::uint8_t rfcomm_register_service_with_initial_credits(btstack_packet_handler_t h,std::uint8_t,std::uint16_t mtu,std::uint8_t credit) { assert(mtu==1024 && credit==1);rfcomm_packets=h;return 0; }
std::uint8_t rfcomm_disconnect(std::uint16_t) {
    // Match pinned BTstack: DISC is unavailable until the channel is OPEN.
    if(!rfcomm_open)return ERROR_CODE_COMMAND_DISALLOWED;
    rfcomm_open=false;++disconnects;++rfcomm_closes;return 0;
}
std::uint8_t gap_disconnect(hci_con_handle_t) { ++disconnects;++acl_closes;return 0; }
std::uint8_t rfcomm_accept_connection(std::uint16_t) { rfcomm_open=false;return 0; }
std::uint8_t rfcomm_decline_connection(std::uint16_t) { return 0; }
std::uint8_t rfcomm_grant_credits(std::uint16_t,std::uint8_t count) { credits+=count;return 0; }
std::uint8_t rfcomm_request_can_send_now_event(std::uint16_t) { return 0; }
std::uint8_t rfcomm_send(std::uint16_t,std::uint8_t* data,std::uint16_t size) { outgoing.assign(data,data+size);return 0; }
std::uint8_t rfcomm_create_channel_with_initial_credits(btstack_packet_handler_t,bd_addr_t,std::uint8_t,std::uint8_t,std::uint16_t* cid) { rfcomm_open=false;*cid=42;return 0; }
std::uint8_t sdp_client_query_rfcomm_channel_and_name_for_service_class_uuid(btstack_packet_handler_t,bd_addr_t,std::uint16_t uuid) { assert(uuid==0x1105);return 0; }
std::uint32_t sdp_create_service_record_handle() { return 0x10001; }
std::uint8_t sdp_register_service(const std::uint8_t*) { ++sdp_regs;return 0; }
void sdp_unregister_service(std::uint32_t handle) { assert(handle==0x10001); }
int gap_inquiry_start(std::uint8_t) { return 0; }
int gap_inquiry_stop() { return 0; }
void gap_set_bondable_mode(int) {}
void gap_ssp_set_io_capability(int) {}
void gap_ssp_set_authentication_requirement(int) {}
void gap_set_security_level(gap_security_level_t) {}
void gap_set_class_of_device(std::uint32_t value) { assert(value==0x101f00); }
void gap_discoverable_control(std::uint8_t) {}
void gap_connectable_control(std::uint8_t) {}
int gap_ssp_confirmation_response(const bd_addr_t) { assert(locks);++pairing_yes;return 0; }
int gap_ssp_confirmation_negative(const bd_addr_t) { assert(locks);++pairing_no;return 0; }
void btstack_assert_failed(const char*,std::uint16_t) { assert(false); }
std::size_t __real_fwrite(const void*,std::size_t,std::size_t,FILE*);
std::size_t __wrap_fwrite(const void* data,std::size_t size,std::size_t count,FILE* file) { io();return fail_write?0:__real_fwrite(data,size,count,file); }
int __real_rename(const char*,const char*);
int __wrap_rename(const char* a,const char* b) { io();return fail_rename?-1:__real_rename(a,b); }
}
namespace rmb::wireless { bool initialized() { return true; } }
namespace rmb::platform {
std::uint32_t monotonic_millis() { return now; }
void sleep_millis(std::uint32_t ms) { now+=ms; }
bool audio_playing() { return host_audio; }
AudioDiagnostics audio_diagnostics() { return {}; }
}
namespace rmb::storage {
bool firmware_owns_card() { return mounted; }
bool available() { return mounted; }
bool try_lock() { io();if(!mounted || leased)return false;leased=true;return true; }
void unlock() { io();assert(leased);leased=false; }
void notify_content_write(const char*) { io(); }
}
namespace rmb::bluetooth_manager {
bool enable() { bt=true;return true; }
bool enabled() { return bt; }
const char* last_error() { return "ERROR"; }
void claim_file_session(bool value) { claimed=value; }
void restore_idle_classic_security_locked() {}
std::size_t paired_devices(PairedDeviceInfo* out,std::size_t capacity,bool connected_only) {
    assert(capacity==1 && connected_only);
    if(!keyboard)return 0;out[0]={};out[0].connected=true;out[0].profile=bluetooth::Profile::HidKeyboard;return 1;
}
}
namespace rmb::bluetooth {
bool remember_device(const std::uint8_t*,const char*,Profile profile,std::uint8_t) { assert(locks && profile==Profile::FilePush);++remembered;return true; }
}
namespace rmb::bluetooth_hid {
bool busy_locked() { return keyboard; }
void cancel_scan() {}
void cancel_connect() {}
bool disconnect() { keyboard=false;return true; }
bool connect_paired_keyboard(const std::uint8_t*) { ++reconnects;return true; }
}
namespace rmb::bluetooth_hid_ble {
bool busy_locked() { return false; }
void cancel_scan() {}
void cancel_connect() {}
bool disconnect() { return false; }
bool connect_paired_keyboard(const std::uint8_t*,std::uint8_t,const char*) { ++reconnects;return true; }
}
int main() {
    using namespace rmb::bluetooth_files;
    char temp[]="/tmp/cpb-opp-XXXXXX";assert(mkdtemp(temp));
    const auto previous=std::filesystem::current_path();
    // The production backend receives an explicit fixture filesystem root.
    const std::filesystem::path root=temp;
    stack_init_locked();
    mounted=false;assert(!begin(true,"","",false,temp));assert(!leased);mounted=true;
    host_audio=true;assert(!begin(true,"","",false,temp));host_audio=false;
    keyboard=true;assert(!begin(true,"","",false,temp));keyboard=false;
    for(int failure=0;failure<4;++failure) {
        std::ofstream(root/"TEST.BAS",std::ios::binary)<<"old";
        keyboard=true;assert(begin(true,"","INUSE.BAS",true,temp));assert(leased && claimed);
        poll();assert(snapshot().phase==Phase::Waiting);open_peer();
        data({0x80,0,7,0x10,0,4,0});poll();assert(outgoing.empty());send_ready();assert(outgoing[0]==0xa0);outgoing.clear();
        put();poll();assert(snapshot().phase==Phase::ConfirmReceive);assert(!std::filesystem::exists(root/"BTOPP.TMP"));
        assert(receive_exists() && !receive_protected());
        fail_write=failure==2;fail_rename=failure==3;
        confirm_receive(failure!=0,true);poll();send_ready();
        assert(snapshot().saved==(failure==1));
        if(failure==1) {
            assert(read(root/"TEST.BAS")==std::vector<std::uint8_t>{123});
            // The final PUT response was sent above; the client now closes
            // its OBEX session, and ACL shutdown follows RFCOMM closure.
            data({0x81,0,3});poll();assert(snapshot().phase==Phase::Finalizing);
            const auto acl_before=acl_closes;send_ready();
            assert(snapshot().phase==Phase::Complete && acl_closes==acl_before);
        }
        else assert(read(root/"TEST.BAS")==std::vector<std::uint8_t>({'o','l','d'}));
        cancel();finish();assert(!leased && !active());assert(!std::filesystem::exists(root/"BTOPP.TMP"));
        // Keyboard ownership is held until both the channel and ACL close.
        assert(claimed);event({RFCOMM_EVENT_CHANNEL_CLOSED,2,42,0});poll();assert(claimed);
        event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});poll();assert(!claimed);
        fail_write=fail_rename=false;outgoing.clear();
    }
    assert(reconnects==4);
    // A committed file survives final-response timeout; never hang at 100%.
    assert(begin(true,"","",false,temp));poll();open_peer();
    data({0x80,0,7,0x10,0,4,0});poll();send_ready();put();poll();
    confirm_receive(true,true);poll();assert(snapshot().phase==Phase::Finalizing && snapshot().saved);
    now+=30001;poll();assert(snapshot().phase==Phase::Failed && snapshot().saved);
    assert(read(root/"TEST.BAS")==std::vector<std::uint8_t>{123});finish();
    event({RFCOMM_EVENT_CHANNEL_CLOSED,2,42,0});event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});poll();
    assert(begin(true,"","TEST.BAS",false,temp));poll();open_peer();data({0x80,0,7,0x10,0,4,0});poll();send_ready();put();poll();assert(receive_protected());
    cancel("SLEEP");finish();assert(!leased);
    event({RFCOMM_EVENT_CHANNEL_CLOSED,2,42,0});event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});poll();
    assert(begin(true,"","",false,temp));poll();assert(snapshot().waiting_seconds==300);
    now+=120001;poll();assert(snapshot().phase==Phase::Waiting && snapshot().waiting_seconds==180);
    now+=180000;poll();assert(snapshot().phase==Phase::Failed);finish();assert(!leased && !claimed);
    // Pairing/setup can use an ACL or OBEX probe before the PC offers a file.
    // Keep the same SD/keyboard ownership and deadline across those closures.
    assert(begin(true,"","",false,temp));poll();const auto registrations=sdp_regs;
    event({HCI_EVENT_CONNECTION_COMPLETE,11,0,77,0,6,5,4,3,2,1,1,1});poll();
    const std::uint8_t paired_address[6]{1,2,3,4,5,6};
    cyw43_arch_lwip_begin();assert(handle_confirmation_locked(paired_address,123456));cyw43_arch_lwip_end();
    confirm_pairing(true);
    std::vector<std::uint8_t> bond{HCI_EVENT_LINK_KEY_NOTIFICATION,23,6,5,4,3,2,1};bond.resize(25);
    const auto remembered_before=remembered;event(bond);poll();assert(remembered==remembered_before+1);
    now+=30001;poll();assert(snapshot().phase==Phase::Waiting && snapshot().waiting_seconds==270);
    event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});poll();
    assert(snapshot().phase==Phase::Waiting && leased && claimed && sdp_regs==registrations);
    open_peer();data({0x80,0,7,0x10,0,4,0});poll();send_ready();
    now+=30001;poll();assert(snapshot().phase==Phase::Waiting && snapshot().waiting_seconds==240);
    data({0x81,0,3});poll();assert(snapshot().phase==Phase::Waiting);
    send_ready();assert(outgoing[0]==0xa0 && snapshot().phase==Phase::Waiting);
    close_link();assert(snapshot().phase==Phase::Waiting && leased && claimed && sdp_regs==registrations);
    assert(snapshot().waiting_seconds==240); // probes do not reset five minutes
    // ACL closure can precede the delayed RFCOMM closure notification; keep
    // ownership and reject a late old-channel OPENED until both are gone.
    open_peer();data({0x80,0,7,0x10,0,4,0});poll();send_ready();
    event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});poll();
    assert(snapshot().phase==Phase::Waiting && claimed && leased);
    event({RFCOMM_EVENT_CHANNEL_CLOSED,2,42,0});poll();
    event({RFCOMM_EVENT_CHANNEL_OPENED,15,0,6,5,4,3,2,1,77,0,10,42,0,0,4,1});poll();
    assert(snapshot().phase==Phase::Waiting && sdp_regs==registrations);
    open_peer();data({0x80,0,7,0x10,0,4,0});poll();send_ready();put();poll();
    assert(snapshot().phase==Phase::ConfirmReceive);confirm_receive(true,true);poll();
    finish_receive();finish();close_link();assert(!leased && !claimed);
    // Explicit cancellation is never converted into a fresh receive wait.
    assert(begin(true,"","",false,temp));poll();open_peer();cancel();close_link();
    assert(snapshot().phase==Phase::Cancelled && leased && claimed);finish();assert(!leased && !claimed);
    // A queued/partial PUT plus bearer closure is not a setup probe, and must
    // not open a writer without confirmation or silently resume reception.
    assert(begin(true,"","",false,temp));poll();open_peer();
    data({0x80,0,7,0x10,0,4,0});poll();send_ready();
    data({0x02});event({RFCOMM_EVENT_CHANNEL_CLOSED,2,42,0});
    event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});poll();
    assert(snapshot().phase==Phase::Failed && !snapshot().saved && leased);
    assert(!std::filesystem::exists(root/"BTOPP.TMP"));finish();assert(!claimed);
    // A receiver can also finish after the peer consumes PUT Success and
    // directly closes RFCOMM. Its already committed file remains intact.
    assert(begin(true,"","",false,temp));poll();open_peer();
    data({0x80,0,7,0x10,0,4,0});poll();send_ready();put();poll();confirm_receive(true,true);poll();send_ready();
    const auto before_peer_close=acl_closes;
    event({RFCOMM_EVENT_CHANNEL_CLOSED,2,42,0});poll();
    assert(snapshot().phase==Phase::Complete && snapshot().saved && acl_closes==before_peer_close);
    finish();assert(!leased && claimed);
    now+=100;data({0});poll(); // unrelated traffic cannot postpone UA grace
    now+=149;poll();assert(acl_closes==before_peer_close && claimed);
    now+=1;poll();assert(acl_closes==before_peer_close+1 && claimed);
    event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});poll();assert(!claimed);
    // Actual outgoing adapter: SDP -> RFCOMM -> CONNECT/PUT/DISCONNECT.
    std::ofstream(root/"SEND.BAS",std::ios::binary)<<"saved";
    assert(begin(false,"SEND.BAS","DIRTY.BAS",false,temp));poll();
    event({GAP_EVENT_INQUIRY_COMPLETE,1,0});Peer peer{{1,2,3,4,5,6},"PC"};
    assert(select_peer(peer));event({SDP_EVENT_QUERY_RFCOMM_SERVICE,2,10,0});event({SDP_EVENT_QUERY_COMPLETE,1,0});
    event({RFCOMM_EVENT_CHANNEL_OPENED,15,0,6,5,4,3,2,1,77,0,10,42,0,255,0,0});poll();send_ready();assert(outgoing[0]==0x80);
    data({0xa0,0,7,0x10,0,0,255});poll();send_ready();assert(outgoing[0]==2);
    data({0x90,0,3});poll();send_ready();assert(outgoing[0]==0x82);
    assert(std::vector<std::uint8_t>(outgoing.end()-5,outgoing.end())==std::vector<std::uint8_t>({'s','a','v','e','d'}));
    assert(snapshot().phase==Phase::Sending);data({0xa0,0,3});poll();assert(snapshot().phase==Phase::Finalizing);
    send_ready();assert(outgoing==std::vector<std::uint8_t>({0x81,0,3}));
    // Fragmented DISCONNECT Success and closure before one foreground poll
    // must process the queued response before interpreting link loss.
    data({0xa0});data({0,3});event({RFCOMM_EVENT_CHANNEL_CLOSED,2,42,0});
    event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});poll();
    assert(snapshot().phase==Phase::Complete);finish();
    assert(!leased && !claimed && read(root/"SEND.BAS")==std::vector<std::uint8_t>({'s','a','v','e','d'}));
    // The sender's pairing confirmation also has sixty seconds, rather than
    // being interrupted by its usual thirty-second protocol-response timer.
    assert(begin(false,"SEND.BAS","",false,temp));poll();event({GAP_EVENT_INQUIRY_COMPLETE,1,0});
    assert(select_peer(peer));event({SDP_EVENT_QUERY_RFCOMM_SERVICE,2,10,0});event({SDP_EVENT_QUERY_COMPLETE,1,0});
    const std::uint8_t sender_pair_address[6]{1,2,3,4,5,6};
    cyw43_arch_lwip_begin();assert(handle_confirmation_locked(sender_pair_address,123456));cyw43_arch_lwip_end();
    now+=30001;poll();assert(snapshot().phase==Phase::Pairing);
    now+=30000;poll();assert(snapshot().phase==Phase::Failed);
    confirm_pairing(false);assert(snapshot().phase==Phase::Failed);
    finish();close_link();assert(!leased && !claimed);
    assert(begin(true,"","",false,temp));poll();
    std::uint8_t address[6]{1,2,3,4,5,6},stranger[6]{9,8,7,6,5,4};
    cyw43_arch_lwip_begin();assert(handle_confirmation_locked(address,123456));assert(!handle_confirmation_locked(stranger,1));cyw43_arch_lwip_end();
    assert(snapshot().phase==Phase::Pairing && snapshot().code==123456);confirm_pairing(false);finish();assert(!leased && !claimed);
    assert(begin(true,"","",false,temp));poll();
    cyw43_arch_lwip_begin();assert(handle_confirmation_locked(address,123456));cyw43_arch_lwip_end();
    now+=30001;poll();assert(snapshot().phase==Phase::Pairing);
    now+=30000;poll();assert(snapshot().phase==Phase::Failed);
    const auto timeout_message=std::string(snapshot().message);
    confirm_pairing(false);assert(snapshot().phase==Phase::Failed && timeout_message==snapshot().message);
    finish();assert(!leased && !claimed);
    // Numeric UI consent is compared with the current request under the same
    // lock as the response, closing the last code/peer replacement IRQ race.
    assert(begin(true,"","",false,temp));poll();
    cyw43_arch_lwip_begin();assert(handle_confirmation_locked(address,123456));cyw43_arch_lwip_end();
    const auto displayed=snapshot();auto wrong_code=displayed;wrong_code.code++;
    auto wrong_peer=displayed;wrong_peer.peer.address[0]^=0xff;
    const auto before_yes=pairing_yes,before_no=pairing_no;
    assert(!confirm_pairing(true,wrong_code) && !confirm_pairing(false,wrong_peer));
    assert(pairing_yes==before_yes && pairing_no==before_no && snapshot().phase==Phase::Pairing);
    cyw43_arch_lwip_begin();assert(handle_confirmation_locked(address,654321));cyw43_arch_lwip_end();
    assert(!confirm_pairing(false,displayed) && pairing_no==before_no);
    assert(confirm_pairing(true,snapshot()) && pairing_yes==before_yes+1);cancel();finish();assert(!claimed);
    assert(begin(true,"","",false,temp));poll();
    event({HCI_EVENT_CONNECTION_COMPLETE,11,0,77,0,6,5,4,3,2,1,1,1});
    cyw43_arch_lwip_begin();assert(handle_confirmation_locked(address,123456));cyw43_arch_lwip_end();
    const auto closed_display=snapshot();const auto closed_no=pairing_no;
    event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});
    assert(!confirm_pairing(false,closed_display) && pairing_no==closed_no);
    poll();assert(snapshot().phase==Phase::Waiting);cancel();finish();assert(!claimed && !leased);
    // Pairing just before the five-minute limit cannot extend reception's
    // original deadline by its separate sixty-second confirmation allowance.
    assert(begin(true,"","",false,temp));poll();now+=299000;
    cyw43_arch_lwip_begin();assert(handle_confirmation_locked(address,123456));cyw43_arch_lwip_end();
    now+=999;poll();assert(snapshot().phase==Phase::Pairing);
    now+=1;poll();assert(snapshot().phase==Phase::Failed && std::string(snapshot().message)=="RECEIVE WAIT TIMEOUT");
    confirm_pairing(false);assert(snapshot().phase==Phase::Failed);finish();assert(!leased && !claimed);
    // A connecting channel rejects RFCOMM DISC. Cancel its known ACL and keep
    // the owner until BTstack's OPENED failure retires the pending channel.
    assert(begin(false,"SEND.BAS","",false,temp));poll();event({GAP_EVENT_INQUIRY_COMPLETE,1,0});
    assert(select_peer(peer));event({SDP_EVENT_QUERY_RFCOMM_SERVICE,2,10,0});event({SDP_EVENT_QUERY_COMPLETE,1,0});
    event({HCI_EVENT_CONNECTION_COMPLETE,11,0,77,0,6,5,4,3,2,1,1,1});
    const auto before_connect_cancel=acl_closes;cancel();assert(acl_closes==before_connect_cancel+1);
    finish();assert(!leased && claimed);
    event({RFCOMM_EVENT_CHANNEL_OPENED,15,ERROR_CODE_CONNECTION_TIMEOUT,6,5,4,3,2,1,77,0,10,42,0,0,4,1});poll();assert(claimed);
    event({HCI_EVENT_DISCONNECTION_COMPLETE,4,0,77,0,0x13});poll();assert(!claimed);
    // Cancellation may happen before the ACL handle is known. Track and close
    // late success events even after Files has released the SD lease/UI.
    assert(begin(false,"SEND.BAS","",false,temp));poll();event({GAP_EVENT_INQUIRY_COMPLETE,1,0});
    assert(select_peer(peer));event({SDP_EVENT_QUERY_RFCOMM_SERVICE,2,10,0});event({SDP_EVENT_QUERY_COMPLETE,1,0});
    cancel();finish();assert(!leased && claimed);
    const auto before_late_acl=acl_closes,before_late_rfcomm=rfcomm_closes;
    event({HCI_EVENT_CONNECTION_COMPLETE,11,0,77,0,6,5,4,3,2,1,1,1});poll();assert(acl_closes==before_late_acl+1 && claimed);
    event({RFCOMM_EVENT_CHANNEL_OPENED,15,0,6,5,4,3,2,1,77,0,10,42,0,0,4,1});poll();
    assert(rfcomm_closes==before_late_rfcomm+1 && claimed);
    close_link();assert(!claimed && !leased);
    // A never-opened channel reports failure rather than CHANNEL_CLOSED.
    assert(begin(false,"SEND.BAS","",false,temp));poll();event({GAP_EVENT_INQUIRY_COMPLETE,1,0});
    assert(select_peer(peer));event({SDP_EVENT_QUERY_RFCOMM_SERVICE,2,10,0});event({SDP_EVENT_QUERY_COMPLETE,1,0});
    event({RFCOMM_EVENT_CHANNEL_OPENED,15,ERROR_CODE_CONNECTION_TIMEOUT,6,5,4,3,2,1,77,0,10,42,0,0,4,1});poll();
    assert(snapshot().phase==Phase::Failed);finish();assert(!leased && !claimed);
    std::filesystem::remove_all(root);
    std::puts("OPP real backend ownership/credits/SD transaction/fault/closure tests PASS");
}
