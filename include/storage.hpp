#pragma once

#include <cstddef>
#include <cstdint>

#include "program_store.hpp"

namespace rmb::storage {

// Every firmware path capable of changing FAT content announces the mutation
// before it occurs. Read-only leases do not invalidate a paused hash prefix.
inline std::uint32_t content_epoch=0;
inline std::uint32_t dictionary_epochs[3]{};
// Paths may be SD-relative or physical paths rooted at a host test directory.
// Unknown mutations invalidate everything. Known non-dictionary writes do not.
inline unsigned dictionary_slot(const char* leaf) {
    auto same=[](const char* a,const char* b) {
        if(!a) return false;
        for(;*a && *b;++a,++b) {
            const char c=*a>='a' && *a<='z'?*a-('a'-'A'):*a;
            if(c!=*b) return false;
        }
        return !*a && !*b;
    };
    return same(leaf,"SKK_M.CPD")?0u:same(leaf,"SKK_L.CPD")?1u:2u;
}
inline unsigned dictionary_mutation_mask(const char* path) {
    if(!path || !*path) return 7;
    const char* p=path;
    while(*p=='/') ++p;
    bool cpb=false,dict=false;unsigned mask=0;
    for(;*p;) {
        char component[80]{};unsigned n=0;
        while(*p && *p!='/') {
            if(n+1>=sizeof(component) || *p=='\\' || static_cast<unsigned char>(*p)<32) return 7;
            component[n++]=*p>='a' && *p<='z'?*p-('a'-'A'):*p;++p;
        }
        if(!n || (component[0]=='.' && (!component[1] || (component[1]=='.' && !component[2])))) return 7;
        if(dict) { if(!mask) mask=(1u<<dictionary_slot(component))|4u; }
        else if(cpb && component[0]=='D' && component[1]=='I' && component[2]=='C' && component[3]=='T' && !component[4]) dict=true;
        else cpb=component[0]=='C' && component[1]=='P' && component[2]=='B' && !component[3];
        if(*p) ++p;
    }
    return mask?mask:cpb || dict?7u:0u;
}
inline void notify_content_write(const char* path=nullptr,const char* other=nullptr) {
    ++content_epoch;
    const auto mask=dictionary_mutation_mask(path)|(other?dictionary_mutation_mask(other):0u);
    for(unsigned i=0;i<3;++i) if(mask&(1u<<i)) ++dictionary_epochs[i];
}
inline std::uint32_t dictionary_generation(const char* leaf) { return dictionary_epochs[dictionary_slot(leaf)]; }
inline std::uint32_t content_generation() { return content_epoch; }
inline std::uint32_t media_epoch=0;
inline void (*before_media_handoff)()=nullptr;
inline std::uint32_t media_generation() { return media_epoch; }
inline void invalidate_media_cache() { ++media_epoch; }

struct DirectoryEntry {
    char name[80] = {};
    std::uint32_t size = 0;
    bool directory = false;
};

enum class Owner : std::uint8_t { Firmware, UsbHost, Transition, Unavailable };
enum class UsbEvent : std::uint8_t { None, ReturnedToFirmware, UnsafeDisconnect, CardRemoved, IoError };

Owner owner();
const char* owner_name();
bool firmware_owns_card();
bool begin_usb_host_ownership();
// Called by the foreground only. Return processing waits for every raw MSC
// operation to finish before syncing and remounting the card.
void poll();
UsbEvent take_usb_event();
bool recover_firmware_ownership();
// IRQ-safe transition requests; neither calls FatFs nor the SD driver.
// A normal return is accepted only after the host's START STOP UNIT eject.
bool request_usb_safe_return(bool host_ejected);
bool request_usb_force_return();
void notify_usb_disconnect();

std::uint32_t usb_block_count();
constexpr std::uint16_t usb_block_size() { return 512; }
bool usb_read_block(std::uint32_t lba, std::uint32_t offset, void* buffer, std::uint32_t size);
bool usb_write_block(std::uint32_t lba, std::uint32_t offset, const void* buffer, std::uint32_t size);

bool init();
bool available();
bool card_present();
// Nonblocking GPIO sample for an operation whose ordinary card_present()
// admission check has already configured and settled the detect pin. Does not
// initialize GPIO, settle the pull-up, mount, or change storage ownership.
bool card_present_fast();
bool remount();
const char* last_error();

// Foreground file transfers span many polls. This lease prevents BASIC,
// screenshots and settings writes from entering FAT during a transaction.
bool try_lock();
void unlock();
bool busy();

bool load_program(const char* name, ProgramStore& program);
bool save_program(const char* name, ProgramStore& program);
bool program_exists(const char* name);
bool list_directory(const char* directory, bool programs_only);

bool list_program_files();
// DIR view: all visible regular root files (not ProgramStore work/staging files).
bool list_root_files();
std::size_t collect_program_files(
    char* output,
    std::size_t max_files,
    std::size_t slot_size
);
std::size_t collect_transfer_files(
    char* output,
    std::size_t max_files,
    std::size_t slot_size
);
std::size_t collect_root_entries(
    DirectoryEntry* output,
    std::size_t max_entries
);
// Explicit directory API. Names in DirectoryEntry remain untruncated leaves;
// all file operations take complete canonical paths relative to the SD root.
std::size_t collect_directory_entries(const char* directory, bool programs_only,
    DirectoryEntry* output, std::size_t max_entries, std::size_t skip = 0,
    bool* more = nullptr);
bool create_directory(const char* path);
bool delete_directory(const char* path, const char* current_file);
bool rename_directory(const char* old_path, const char* new_path, const char* current_file);

bool root_entry_info(const char* name, DirectoryEntry& output);
bool rename_root_file(
    const char* old_name,
    const char* new_name,
    const char* current_file,
    bool recovery = false
);
bool delete_root_file(const char* name, const char* current_file);

bool read_root_text(
    const char* filename,
    char* output,
    std::size_t capacity
);
bool write_root_text(const char* filename, const char* text);

// SD-root-relative BMP paths, identical extension policy for load/save.
bool load_image(const char* name, int x = 0, int y = 0);
bool screenshot_exists(const char* name);
bool save_screenshot(
    const char* name,
    int x1 = 0,
    int y1 = 0,
    int x2 = 319,
    int y2 = 319
);

} // namespace rmb::storage
