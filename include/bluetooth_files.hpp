#pragma once
#include <cstddef>
#include <cstdint>
#include "bluetooth_opp_core.hpp"
namespace rmb::bluetooth_files {
struct Peer { std::uint8_t address[6]{}; char name[32]{}; };
enum class Phase { Idle, KeyboardDisconnect, Searching, Selecting, ServiceSearch,
    Connecting, Waiting, Finalizing, Pairing, ConfirmReceive, Sending, Receiving, Complete, Failed, Cancelled };
struct Snapshot {
    Phase phase=Phase::Idle;
    Peer peer{};
    bluetooth_opp::Object object{};
    std::uint32_t bytes=0,code=0,waiting_seconds=0;
    char message[96]{};
    bool saved=false;
};
// Foreground lifecycle. begin refuses ownership conflicts and never saves or
// replaces BASIC state. disconnect_keyboard is an explicit UI consent.
// filesystem_root is borrowed and must remain valid through finish().
bool begin(bool receive,const char* path,const char* current_file,bool disconnect_keyboard,const char* filesystem_root="/");
void poll();
Snapshot snapshot();
std::size_t peers(Peer*,std::size_t);
bool select_peer(const Peer&);
void confirm_pairing(bool);
// Match the displayed numeric code/peer while holding the Bluetooth lock.
// Returns false if that request was replaced or its transport already closed.
bool confirm_pairing(bool,const Snapshot& expected);
void confirm_receive(bool,bool overwrite);
bool receive_exists();
bool receive_protected();
void cancel(const char* reason="CANCELLED");
void finish();
bool active();
bool keyboard_busy();
// Called under the shared CYW43 lock; no filesystem or UI calls.
void stack_init_locked();
void on_bluetooth_disabled_locked();
bool handle_confirmation_locked(const std::uint8_t address[6],std::uint32_t code);
}
