#include "storage.hpp"
#include "file_management.hpp"
#include "file_path.hpp"
#include "program_file_guard.hpp"
#include "safe_file.hpp"
#include "image_io.hpp"

#include <cctype>
#include <cerrno>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <dirent.h>
#include <sys/stat.h>

#include "blockdevice/sd.h"
#include "filesystem/fat.h"
#include "filesystem/vfs.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#include "platform.hpp"
#include "picocalc_display.hpp"

namespace rmb::storage {

namespace {

constexpr uint kSdSckPin = 18;
constexpr uint kSdMosiPin = 19;
constexpr uint kSdMisoPin = 16;
constexpr uint kSdCsPin = 17;
constexpr uint kSdDetectPin = 22;
constexpr uint32_t kSdSpiHz = 15625000;

bool mounted = false;
bool storage_locked = false;
std::atomic<Owner> storage_owner{Owner::Firmware};
enum class PendingReturn : std::uint8_t { None, SafeEject, Forced, UnsafeDisconnect };
std::atomic<PendingReturn> pending_return{PendingReturn::None};
std::atomic<UsbEvent> usb_event{UsbEvent::None};
std::atomic<std::uint32_t> raw_io_active{0};
static_assert(std::atomic<Owner>::is_always_lock_free,
              "USB ownership transitions must not block in IRQ context");
static_assert(std::atomic<UsbEvent>::is_always_lock_free,
              "USB event publication must not block in IRQ context");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "USB raw I/O accounting must not block in IRQ context");
std::uint32_t msc_blocks = 0;
blockdevice_t* sd_device = nullptr;
filesystem_t* fat_fs = nullptr;
char error_text[96] = "SD NOT INITIALIZED";
bool mount_device_init_failed = false;

int mount_firmware_fs() {
    // Called only in the foreground with our sole FAT root unmounted.
    // Initialize separately: a failure here never assigns the FAT context id,
    // so invoking FAT unmount in that case would index its volume table at -1.
    mount_device_init_failed = false;
    if (!sd_device->is_initialized) {
        const int error = sd_device->init(sd_device);
        if (error != 0) {
            mount_device_init_failed = true;
            errno = error < 0 ? -error : EIO;
            return -1;
        }
    }
    const int result = fs_mount("/", fat_fs, sd_device);
    if (result == -1) {
        const int original_error = errno;
        // Pinned pico-vfs reserves its FAT volume before f_mount and leaves it
        // reserved on failure. VFS has no root entry yet, so fs_unmount("/")
        // cannot release it. The device initialized above and the sole FAT
        // volume is ours; FAT mount therefore assigned a valid context id.
        (void)fat_fs->unmount(fat_fs);
        errno = original_error;
    }
    return result;
}

void set_error(const char* text) {
    std::snprintf(error_text, sizeof(error_text), "%s", text ? text : "SD ERROR");
}

bool regular_io_allowed() {
    const Owner current = storage_owner.load(std::memory_order_acquire);
    if (current != Owner::Firmware) {
        set_error(current == Owner::Unavailable
            ? "SD CARD NOT AVAILABLE - RECOVERY REQUIRED"
            : "SD CARD OWNED BY USB HOST");
        return false;
    }
    if (!storage_locked) return true;
    set_error("STORAGE BUSY");
    return false;
}

bool has_bas_extension(const char* name) {
    if (!name) return false;
    const std::size_t n = std::strlen(name);
    if (n < 4) return false;
    const char* p = name + n - 4;
    return p[0] == '.' &&
           (p[1] == 'B' || p[1] == 'b') &&
           (p[2] == 'A' || p[2] == 'a') &&
           (p[3] == 'S' || p[3] == 's');
}

bool make_path(const char* input, char* out, std::size_t capacity) {
    char name[80] = {};
    if (!out || capacity < 8 ||
        !file_management::normalize_program_name(input, name, sizeof(name))) {
        set_error("BAD FILENAME");
        return false;
    }
    if (std::snprintf(out, capacity, "/%s", name) >=
        static_cast<int>(capacity)) {
        set_error("FILENAME TOO LONG");
        return false;
    }
    return true;
}

bool make_bmp_path(const char* input, char* out, std::size_t capacity) {
    if (!input || !*input || !out || capacity < 8) {
        set_error("BAD FILENAME");
        return false;
    }

    while (*input == ' ' || *input == '\t') ++input;

    char name[80] = {};
    std::size_t n = 0;

    while (*input) {
        const unsigned char ch = static_cast<unsigned char>(*input++);
        if (n + 1 >= sizeof(name)) {
            set_error("FILENAME TOO LONG");
            return false;
        }
        name[n++] = static_cast<char>(ch);
    }
    name[n] = '\0';

    if (n == 0) {
        set_error("BAD FILENAME");
        return false;
    }

    char normalized[80] = {};
    if (!file_paths::normalize(name, normalized, sizeof(normalized))) {
        set_error("BAD FILENAME");
        return false;
    }
    std::strcpy(name, normalized);
    n = std::strlen(name);

    bool has_bmp = false;
    if (n >= 4) {
        const char* p = name + n - 4;
        has_bmp =
            p[0] == '.' &&
            (p[1] == 'B' || p[1] == 'b') &&
            (p[2] == 'M' || p[2] == 'm') &&
            (p[3] == 'P' || p[3] == 'p');
    }

    if (!has_bmp) {
        if (n + 4 >= sizeof(name)) {
            set_error("FILENAME TOO LONG");
            return false;
        }
        std::strcat(name, ".BMP");
    }

    if (std::snprintf(out, capacity, "/%s", name) >=
        static_cast<int>(capacity)) {
        set_error("FILENAME TOO LONG");
        return false;
    }

    return true;
}



} // namespace

Owner owner() { return storage_owner.load(std::memory_order_acquire); }
const char* owner_name() {
    switch (owner()) {
    case Owner::Firmware: return "CPB";
    case Owner::UsbHost: return "USB HOST";
    case Owner::Transition: return "TRANSITION";
    default: return "UNAVAILABLE";
    }
}
bool firmware_owns_card() { return owner() == Owner::Firmware; }

bool begin_usb_host_ownership() {
    if(before_media_handoff) before_media_handoff();
    if (storage_locked) { set_error("STORAGE BUSY"); return false; }
    if (!mounted || !card_present() || !sd_device) {
        set_error("SD CARD NOT AVAILABLE");
        return false;
    }
    Owner expected = Owner::Firmware;
    if (!storage_owner.compare_exchange_strong(expected, Owner::Transition,
            std::memory_order_acq_rel)) {
        set_error(expected == Owner::UsbHost ? "USB STORAGE ALREADY ACTIVE" : "STORAGE TRANSITION BUSY");
        return false;
    }
    pending_return.store(PendingReturn::None, std::memory_order_release);
    usb_event.store(UsbEvent::None, std::memory_order_release);
    if (fs_unmount("/") == -1) {
        storage_owner.store(Owner::Firmware, std::memory_order_release);
        set_error("SD UNMOUNT FAILED");
        return false;
    }
    mounted = false;
    invalidate_media_cache();
    const int synced = sd_device->sync ? sd_device->sync(sd_device) : 0;
    const std::uint64_t bytes = sd_device->size ? sd_device->size(sd_device) : 0;
    const std::uint64_t blocks = bytes / usb_block_size();
    if (synced != 0 || bytes == 0 || bytes % usb_block_size() != 0 ||
        blocks > std::numeric_limits<std::uint32_t>::max()) {
        if (mount_firmware_fs() != -1) {
            mounted = true;
    invalidate_media_cache();
            storage_owner.store(Owner::Firmware, std::memory_order_release);
        } else {
            storage_owner.store(Owner::Unavailable, std::memory_order_release);
        }
        set_error(synced != 0 ? "SD SYNC FAILED" : "SD CAPACITY UNSUPPORTED");
        return false;
    }
    msc_blocks = static_cast<std::uint32_t>(blocks);
    storage_owner.store(Owner::UsbHost, std::memory_order_release);
    set_error("USB HOST OWNS SD CARD");
    return true;
}

bool request_usb_safe_return(bool host_ejected) {
    if (!host_ejected) return false;
    Owner expected = Owner::UsbHost;
    if (storage_owner.compare_exchange_strong(expected, Owner::Transition,
            std::memory_order_acq_rel)) {
        pending_return.store(PendingReturn::SafeEject, std::memory_order_release);
        return true;
    }
    return expected == Owner::Transition &&
           pending_return.load(std::memory_order_acquire) == PendingReturn::SafeEject;
}

bool request_usb_force_return() {
    Owner expected = Owner::UsbHost;
    if (storage_owner.compare_exchange_strong(expected, Owner::Transition,
            std::memory_order_acq_rel)) {
        pending_return.store(PendingReturn::Forced, std::memory_order_release);
        return true;
    }
    return expected == Owner::Transition &&
           pending_return.load(std::memory_order_acquire) == PendingReturn::Forced;
}

void notify_usb_disconnect() {
    const PendingReturn pending = pending_return.load(std::memory_order_acquire);
    if (pending == PendingReturn::SafeEject || pending == PendingReturn::Forced) return;
    Owner value = storage_owner.load(std::memory_order_acquire);
    while ((value == Owner::UsbHost || value == Owner::Transition) &&
           !storage_owner.compare_exchange_weak(value, Owner::Unavailable,
               std::memory_order_acq_rel)) {}
    if (value == Owner::UsbHost || value == Owner::Transition) {
        pending_return.store(PendingReturn::UnsafeDisconnect, std::memory_order_release);
        usb_event.store(UsbEvent::UnsafeDisconnect, std::memory_order_release);
    }
}

void poll() {
    const Owner current = owner();
    if (current == Owner::UsbHost && !card_present()) {
        storage_owner.store(Owner::Unavailable, std::memory_order_release);
        pending_return.store(PendingReturn::None, std::memory_order_release);
        usb_event.store(UsbEvent::CardRemoved, std::memory_order_release);
        set_error("SD CARD REMOVED DURING USB STORAGE");
        return;
    }
    const PendingReturn pending = pending_return.load(std::memory_order_acquire);
    if (current != Owner::Transition ||
        (pending != PendingReturn::SafeEject && pending != PendingReturn::Forced) ||
        raw_io_active.load(std::memory_order_acquire) != 0) return;
    pending_return.store(PendingReturn::None, std::memory_order_release);
    if (!card_present()) {
        storage_owner.store(Owner::Unavailable, std::memory_order_release);
        usb_event.store(UsbEvent::CardRemoved, std::memory_order_release);
        set_error("SD CARD REMOVED DURING USB STORAGE");
        return;
    }
    if ((sd_device->sync && sd_device->sync(sd_device) != 0) ||
        mount_firmware_fs() == -1) {
        storage_owner.store(Owner::Unavailable, std::memory_order_release);
        usb_event.store(UsbEvent::IoError, std::memory_order_release);
        set_error("SD REMOUNT FAILED AFTER USB EJECT");
        return;
    }
    mounted = true;
    invalidate_media_cache();
    msc_blocks = 0;
    storage_owner.store(Owner::Firmware, std::memory_order_release);
    usb_event.store(UsbEvent::ReturnedToFirmware, std::memory_order_release);
    set_error("OK");
}

UsbEvent take_usb_event() {
    const UsbEvent event = usb_event.exchange(UsbEvent::None, std::memory_order_acq_rel);
    // Called only by the foreground. IRQ/raw callbacks publish enums and do
    // not enter snprintf or any other libc/FatFs path.
    if (event == UsbEvent::UnsafeDisconnect) set_error("USB STORAGE DISCONNECTED UNSAFELY");
    else if (event == UsbEvent::IoError) set_error("USB SD I/O ERROR - RECOVERY REQUIRED");
    else if (event == UsbEvent::CardRemoved) set_error("SD CARD REMOVED DURING USB STORAGE");
    else if (event == UsbEvent::ReturnedToFirmware) set_error("OK");
    return event;
}

bool recover_firmware_ownership() {
    Owner expected = Owner::Unavailable;
    if (!storage_owner.compare_exchange_strong(expected, Owner::Transition,
            std::memory_order_acq_rel)) {
        if (expected == Owner::Firmware) return true;
        set_error("USB HOST STILL OWNS SD CARD");
        return false;
    }
    // Unavailable may have been published by disconnect or an I/O failure
    // while a raw request is still inside the SD driver. Closing admission
    // is not equivalent to that request having finished.
    if (raw_io_active.load(std::memory_order_acquire) != 0) {
        storage_owner.store(Owner::Unavailable, std::memory_order_release);
        set_error("USB SD I/O STILL ACTIVE - RETRY RECOVERY");
        return false;
    }
    if (!card_present() || !sd_device ||
        (sd_device->sync && sd_device->sync(sd_device) != 0) ||
        mount_firmware_fs() == -1) {
        storage_owner.store(Owner::Unavailable, std::memory_order_release);
        set_error("SD RECOVERY FAILED");
        return false;
    }
    mounted = true;
    invalidate_media_cache();
    msc_blocks = 0;
    pending_return.store(PendingReturn::None, std::memory_order_release);
    storage_owner.store(Owner::Firmware, std::memory_order_release);
    usb_event.store(UsbEvent::ReturnedToFirmware, std::memory_order_release);
    set_error("OK");
    return true;
}

std::uint32_t usb_block_count() {
    // IRQ context: never touch GPIO or sleep here. Foreground poll() turns
    // removal into Unavailable; raw I/O errors close the remaining race.
    return owner() == Owner::UsbHost ? msc_blocks : 0;
}

bool usb_read_block(std::uint32_t lba, std::uint32_t offset, void* buffer, std::uint32_t size) {
    if (!buffer || offset != 0 || size != usb_block_size() ||
        lba >= msc_blocks || !sd_device || !sd_device->read) return false;
    raw_io_active.fetch_add(1, std::memory_order_acq_rel);
    if (owner() != Owner::UsbHost) {
        raw_io_active.fetch_sub(1, std::memory_order_acq_rel);
        return false;
    }
    const std::uint64_t address = static_cast<std::uint64_t>(lba) * usb_block_size();
    const bool ok = sd_device->read(sd_device, buffer, address, size) == 0;
    if (!ok) {
        storage_owner.store(Owner::Unavailable, std::memory_order_release);
        pending_return.store(PendingReturn::None, std::memory_order_release);
        usb_event.store(UsbEvent::IoError, std::memory_order_release);
    }
    raw_io_active.fetch_sub(1, std::memory_order_acq_rel);
    return ok;
}

bool usb_write_block(std::uint32_t lba, std::uint32_t offset, const void* buffer, std::uint32_t size) {
    if (!buffer || offset != 0 || size != usb_block_size() ||
        lba >= msc_blocks || !sd_device || !sd_device->program) return false;
    raw_io_active.fetch_add(1, std::memory_order_acq_rel);
    if (owner() != Owner::UsbHost) {
        raw_io_active.fetch_sub(1, std::memory_order_acq_rel);
        return false;
    }
    const std::uint64_t address = static_cast<std::uint64_t>(lba) * usb_block_size();
    const bool ok = sd_device->program(sd_device, buffer, address, size) == 0;
    if (!ok) {
        storage_owner.store(Owner::Unavailable, std::memory_order_release);
        pending_return.store(PendingReturn::None, std::memory_order_release);
        usb_event.store(UsbEvent::IoError, std::memory_order_release);
    }
    raw_io_active.fetch_sub(1, std::memory_order_acq_rel);
    return ok;
}

bool card_present() {
    gpio_init(kSdDetectPin);
    gpio_set_dir(kSdDetectPin, GPIO_IN);
    gpio_pull_up(kSdDetectPin);
    sleep_ms(2);
    return gpio_get(kSdDetectPin) == 0;
}
bool card_present_fast() {
    // Callers must first establish the detect pin through ordinary admission.
    // Cooperative dictionary ticks keep that operation's SD lease throughout.
    return gpio_get(kSdDetectPin) == 0;
}

bool init() {
    if (!regular_io_allowed()) return false;
    if (mounted) {
        if (!card_present()) {
            set_error("SD CARD REMOVED");
            return false;
        }
        return true;
    }

    gpio_init(kSdDetectPin);
    gpio_set_dir(kSdDetectPin, GPIO_IN);
    gpio_pull_up(kSdDetectPin);
    sleep_ms(20);

    // PicoCalc SD detect is active low.
    if (gpio_get(kSdDetectPin)) {
        set_error("SD CARD NOT FOUND");
        return false;
    }

    if (!sd_device) {
        sd_device = blockdevice_sd_create(
            spi0,
            kSdMosiPin,
            kSdMisoPin,
            kSdSckPin,
            kSdCsPin,
            kSdSpiHz,
            true
        );
    }

    if (!sd_device) {
        set_error("SD DRIVER INIT FAILED");
        return false;
    }

    if (!fat_fs) {
        fat_fs = filesystem_fat_create();
    }
    if (!fat_fs) {
        set_error("FAT INIT FAILED");
        return false;
    }

    const int result = mount_firmware_fs();
    if (result == -1) {
        std::snprintf(error_text, sizeof(error_text), "SD %s FAILED (%d)",
            mount_device_init_failed ? "INIT" : "MOUNT", errno);
        return false;
    }

    mounted = true;
    invalidate_media_cache();
    set_error("OK");
    return true;
}

bool remount() {
    if(before_media_handoff) before_media_handoff();
    if (!regular_io_allowed()) return false;
    if (mounted) {
        if (fs_unmount("/") == -1) {
            set_error("SD UNMOUNT FAILED");
            return false;
        }
        mounted = false;
    invalidate_media_cache();
    }

    sleep_ms(20);
    return init();
}

bool available() {
    return mounted && firmware_owns_card();
}

const char* last_error() {
    return error_text;
}

bool try_lock() {
    if (storage_locked || !mounted) {
        if (storage_locked) set_error("STORAGE BUSY");
        else set_error("SD NOT AVAILABLE");
        return false;
    }
    storage_locked = true;
    return true;
}

void unlock() { storage_locked = false; }
bool busy() { return storage_locked; }

bool program_exists(const char* name) {
    if (!init()) return false;

    char path[96] = {};
    if (!make_path(name, path, sizeof(path))) return false;

    FILE* fp = std::fopen(path, "r");
    if (!fp) {
        set_error("OK");
        return false;
    }

    std::fclose(fp);
    set_error("OK");
    return true;
}

bool save_program(const char* name, ProgramStore& program) {
    const bool ok = program.save(name);
    set_error(ok ? "OK" : program.error());
    return ok;
}

bool load_program(const char* name, ProgramStore& program) {
    const bool ok = program.load(name);
    set_error(ok ? "OK" : program.error());
    return ok;
}


bool list_directory(const char* directory, bool programs_only) {
    char normalized[80] = {};
    if (!file_paths::normalize(directory, normalized, sizeof(normalized), true)) {
        set_error("BAD DIRECTORY PATH"); return false;
    }
    DirectoryEntry items[16];
    std::size_t skip = 0;
    bool more = false;
    do {
        const std::size_t count = collect_directory_entries(normalized, programs_only,
            items, 16, skip, &more);
        if (std::strcmp(last_error(), "OK") != 0) return false;
        for (std::size_t i = 0; i < count; ++i) {
            if (platform::break_requested()) {
                platform::put_string("[LIST BREAK]\r\n");
                return true;
            }
            char row[112] = {};
            if (items[i].directory) std::snprintf(row, sizeof(row), "[DIR] %s\r\n", items[i].name);
            else std::snprintf(row, sizeof(row), "%s  %lu\r\n", items[i].name,
                               static_cast<unsigned long>(items[i].size));
            platform::put_string(row);
        }
        skip += count;
    } while (more);
    if (!skip) platform::put_string("(no files)\r\n");
    return true;
}

bool list_program_files() {
    if (!init()) return false;

    DIR* dir = opendir("/");
    if (!dir) {
        set_error("CANNOT OPEN SD DIRECTORY");
        return false;
    }

    std::size_t count = 0;
    while (dirent* ent = readdir(dir)) {
        if (!ent->d_name || ent->d_name[0] == '\0') continue;
        if (!has_bas_extension(ent->d_name) || program_files::reserved(ent->d_name)) continue;

        platform::put_string(ent->d_name);
        platform::put_string("\r\n");
        ++count;
    }

    closedir(dir);

    if (count == 0) {
        platform::put_string("(no .BAS files)\r\n");
    }

    set_error("OK");
    return true;
}

bool list_root_files() {
    if (!regular_io_allowed() || !init()) return false;

    DIR* dir = opendir("/");
    if (!dir) {
        set_error("CANNOT OPEN SD DIRECTORY");
        return false;
    }

    std::size_t count = 0;
    while (dirent* ent = readdir(dir)) {
        if (!ent->d_name || !program_files::visible_in_directory(ent->d_name) ||
            !SafeFileWriter::valid_root_name(ent->d_name)) continue;

        char path[96] = {};
        if (std::snprintf(path, sizeof(path), "/%s", ent->d_name) >=
            static_cast<int>(sizeof(path))) continue;
        struct stat value;
        if (stat(path, &value) != 0) continue;

        char row[96] = {};
        if (S_ISREG(value.st_mode)) {
            std::snprintf(row, sizeof(row), "%-38.38s %10lu\r\n",
                          ent->d_name,
                          static_cast<unsigned long>(value.st_size));
        } else if (S_ISDIR(value.st_mode)) {
            std::snprintf(row, sizeof(row), "%-46.46s <DIR>\r\n",
                          ent->d_name);
        } else {
            continue;
        }
        platform::put_string(row);
        ++count;
    }
    closedir(dir);

    if (count == 0) platform::put_string("(no files)\r\n");
    set_error("OK");
    return true;
}

std::size_t collect_program_files(
    char* output,
    std::size_t max_files,
    std::size_t slot_size
) {
    if (!regular_io_allowed()) return 0;
    if (!output || max_files == 0 || slot_size < 2) return 0;
    if (!init()) return 0;

    DIR* dir = opendir("/");
    if (!dir) {
        set_error("CANNOT OPEN SD DIRECTORY");
        return 0;
    }

    std::size_t count = 0;
    while (dirent* ent = readdir(dir)) {
        if (count >= max_files) break;
        if (!ent->d_name || ent->d_name[0] == '\0') continue;
        if (!has_bas_extension(ent->d_name) || program_files::reserved(ent->d_name)) continue;

        char* slot = output + count * slot_size;
        std::snprintf(slot, slot_size, "%s", ent->d_name);
        ++count;
    }

    closedir(dir);
    set_error("OK");
    return count;
}

std::size_t collect_transfer_files(
    char* output,
    std::size_t max_files,
    std::size_t slot_size
) {
    if (!regular_io_allowed()) return 0;
    if (!output || max_files == 0 || slot_size < 2) return 0;
    if (!init()) return 0;

    DIR* dir = opendir("/");
    if (!dir) {
        set_error("CANNOT OPEN SD DIRECTORY");
        return 0;
    }

    std::size_t count = 0;
    while (dirent* ent = readdir(dir)) {
        if (count >= max_files) break;
        if (!ent->d_name || !program_files::visible_for_transfer(ent->d_name) ||
            !SafeFileWriter::valid_root_name(ent->d_name)) continue;

        char path[96] = {};
        if (std::snprintf(path, sizeof(path), "/%s", ent->d_name) >=
            static_cast<int>(sizeof(path))) continue;
        struct stat value;
        if (stat(path, &value) != 0 || !S_ISREG(value.st_mode)) continue;

        char* slot = output + count * slot_size;
        std::snprintf(slot, slot_size, "%s", ent->d_name);
        ++count;
    }

    closedir(dir);
    set_error("OK");
    return count;
}

std::size_t collect_root_entries(
    DirectoryEntry* output,
    std::size_t max_entries
) {
    if (!regular_io_allowed()) return 0;
    if (!output || max_entries == 0) return 0;
    if (!init()) return 0;

    DIR* dir = opendir("/");
    if (!dir) {
        set_error("CANNOT OPEN SD DIRECTORY");
        return 0;
    }

    std::size_t count = 0;
    while (dirent* ent = readdir(dir)) {
        if (count >= max_entries) break;
        if (!ent->d_name || !program_files::visible_in_directory(ent->d_name) ||
            !SafeFileWriter::valid_root_name(ent->d_name)) continue;

        char path[96] = {};
        if (std::snprintf(path, sizeof(path), "/%s", ent->d_name) >=
            static_cast<int>(sizeof(path))) continue;
        struct stat value = {};
        if (stat(path, &value) != 0) continue;
        if (!S_ISREG(value.st_mode) && !S_ISDIR(value.st_mode)) continue;

        DirectoryEntry& item = output[count++];
        item = DirectoryEntry{};
        std::snprintf(item.name, sizeof(item.name), "%s", ent->d_name);
        item.directory = S_ISDIR(value.st_mode);
        item.size = item.directory ? 0u : static_cast<std::uint32_t>(value.st_size);
    }

    closedir(dir);
    set_error("OK");
    return count;
}


std::size_t collect_directory_entries(
    const char* directory, bool programs_only, DirectoryEntry* output,
    std::size_t max_entries, std::size_t skip, bool* more
) {
    if (more) *more = false;
    if (!output || !max_entries || !file_paths::valid_relative(directory, true)) {
        set_error("BAD DIRECTORY PATH");
        return 0;
    }
    if (!regular_io_allowed() || !init() || !try_lock()) return 0;
    struct Unlock { ~Unlock() { unlock(); } } unlock_on_exit;
    char path[192] = {};
    if (!file_paths::physical("/", directory, path, sizeof(path), true)) {
        set_error("BAD DIRECTORY PATH");
        return 0;
    }
    DIR* dir = opendir(path);
    if (!dir) { set_error("DIRECTORY NOT FOUND - HOME RETURNS TO ROOT"); return 0; }
    std::size_t eligible = 0, count = 0;
    bool ok = true;
    while (true) {
        errno = 0;
        dirent* ent = readdir(dir);
        if (!ent) { if (errno) ok = false; break; }
        const char* name = ent->d_name;
        if (!SafeFileWriter::valid_root_name(name) || !program_files::visible_in_directory(name)) continue;
        char relative[80] = {}, physical[192] = {};
        if (!file_paths::join(directory, name, relative, sizeof(relative)) ||
            !file_paths::physical("/", relative, physical, sizeof(physical))) continue;
        struct stat value = {};
        if (stat(physical, &value) != 0) { ok = false; break; }
        const bool is_directory = S_ISDIR(value.st_mode);
        if (!is_directory && (!S_ISREG(value.st_mode) || (programs_only && !has_bas_extension(name)))) continue;
        if (eligible++ < skip) continue;
        if (count == max_entries) { if (more) *more = true; break; }
        DirectoryEntry& item = output[count++];
        item = {};
        std::memcpy(item.name, name, std::strlen(name) + 1u);
        item.directory = is_directory;
        item.size = is_directory ? 0u : static_cast<std::uint32_t>(value.st_size);
    }
    if (closedir(dir) != 0) ok = false;
    set_error(ok ? "OK" : "DIRECTORY READ FAILED");
    return ok ? count : 0;
}

bool create_directory(const char* path) {
    if (!regular_io_allowed() || !init() || !try_lock()) return false;
    const auto result = file_management::create_directory("/", path);
    unlock();
    set_error(file_management::message(result));
    return result == file_management::Result::Success;
}
bool delete_directory(const char* path, const char* current_file) {
    if (!regular_io_allowed() || !init() || !try_lock()) return false;
    const auto result = file_management::delete_directory("/", path, current_file);
    unlock();
    set_error(file_management::message(result));
    return result == file_management::Result::Success;
}
bool rename_directory(const char* old_path, const char* new_path, const char* current_file) {
    if (!regular_io_allowed() || !init() || !try_lock()) return false;
    const auto result = file_management::rename_directory("/", old_path, new_path, current_file);
    unlock();
    set_error(file_management::message(result));
    return result == file_management::Result::Success;
}

bool root_entry_info(const char* name, DirectoryEntry& output) {
    output = DirectoryEntry{};
    if (!regular_io_allowed() || !init()) return false;
    if (!file_paths::valid_relative(name) ||
        !program_files::visible_in_directory(name)) {
        set_error("BAD FILENAME");
        return false;
    }
    char path[96] = {};
    if (std::snprintf(path, sizeof(path), "/%s", name) >=
        static_cast<int>(sizeof(path))) {
        set_error("FILENAME TOO LONG");
        return false;
    }
    struct stat value = {};
    if (stat(path, &value) != 0 ||
        (!S_ISREG(value.st_mode) && !S_ISDIR(value.st_mode))) {
        set_error("FILE NOT FOUND");
        return false;
    }
    std::snprintf(output.name, sizeof(output.name), "%s", name);
    output.directory = S_ISDIR(value.st_mode);
    output.size = output.directory ? 0u : static_cast<std::uint32_t>(value.st_size);
    set_error("OK");
    return true;
}

bool rename_root_file(
    const char* old_name,
    const char* new_name,
    const char* current_file,
    bool recovery
) {
    if (!regular_io_allowed() || !init()) return false;
    const auto result = file_management::rename_file(
        "/", old_name, new_name, current_file,
        file_management::Access::Allowed, recovery);
    set_error(file_management::message(result));
    return result == file_management::Result::Success;
}

bool delete_root_file(const char* name, const char* current_file) {
    if (!regular_io_allowed() || !init()) return false;
    const auto result = file_management::delete_file(
        "/", name, current_file);
    set_error(file_management::message(result));
    return result == file_management::Result::Success;
}

bool read_root_text(
    const char* filename,
    char* output,
    std::size_t capacity
) {
    if (!regular_io_allowed()) return false;
    if (!filename || !*filename || !output || capacity == 0) return false;
    output[0] = '\0';
    if (!init()) return false;

    char path[96] = {};
    if (std::snprintf(path, sizeof(path), "/%s", filename) >=
        static_cast<int>(sizeof(path))) {
        set_error("FILENAME TOO LONG");
        return false;
    }

    FILE* fp = std::fopen(path, "rb");
    if (!fp) {
        set_error("FILE NOT FOUND");
        return false;
    }

    const std::size_t n = std::fread(output, 1, capacity - 1, fp);
    output[n] = '\0';
    const bool ok = !std::ferror(fp) && std::feof(fp);
    std::fclose(fp);

    if (!ok) {
        set_error(n + 1 >= capacity ? "FILE TOO LARGE" : "READ ERROR");
        return false;
    }

    set_error("OK");
    return true;
}

bool write_root_text(const char* filename, const char* text) {
    if (!filename || !*filename || !text) return false;
    if (program_files::in_use(filename)) { set_error("FILE IN USE"); return false; }
    if (!init()) return false;

    char path[96] = {};
    if (std::snprintf(path, sizeof(path), "/%s", filename) >=
        static_cast<int>(sizeof(path))) {
        set_error("FILENAME TOO LONG");
        return false;
    }

    notify_content_write(path);
    FILE* fp = std::fopen(path, "wb");
    if (!fp) {
        set_error("CANNOT OPEN FILE");
        return false;
    }

    const std::size_t len = std::strlen(text);
    bool ok = std::fwrite(text, 1, len, fp) == len;
    if (std::fclose(fp) != 0) ok = false;

    if (!ok) {
        set_error("WRITE ERROR");
        return false;
    }

    set_error("OK");
    return true;
}

bool screenshot_exists(const char* name) {
    if (!init()) return false;

    char path[96] = {};
    if (!make_bmp_path(name, path, sizeof(path))) return false;

    FILE* fp = std::fopen(path, "rb");
    if (!fp) {
        set_error("OK");
        return false;
    }

    std::fclose(fp);
    set_error("OK");
    return true;
}

bool save_screenshot(
    const char* name,
    int x1,
    int y1,
    int x2,
    int y2
) {
    if (!init()) return false;

    if (x1 > x2) {
        const int t = x1; x1 = x2; x2 = t;
    }
    if (y1 > y2) {
        const int t = y1; y1 = y2; y2 = t;
    }

    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > 319) x2 = 319;
    if (y2 > 319) y2 = 319;

    if (x1 > x2 || y1 > y2) {
        set_error("BAD SCREENSHOT REGION");
        return false;
    }

    char path[96] = {};
    if (!make_bmp_path(name, path, sizeof(path))) return false;

    notify_content_write(path);
    FILE* fp = std::fopen(path, "wb");
    if (!fp) {
        set_error("CANNOT OPEN FILE");
        return false;
    }

    const char* error = image_io::save_bmp(fp, x1, y1, x2, y2,
        [](void*, int y, int left, int right, std::uint8_t* row) {
            return picocalc::display::read_visible_row_bgr(y, left, right, row);
        });
    bool ok = error == nullptr;

    if (std::fclose(fp) != 0) ok = false;

    if (!ok) {
        set_error("SCREENSHOT WRITE ERROR");
        return false;
    }

    set_error("OK");
    return true;
}

bool load_image(const char* name, int x, int y) {
    // init() enforces the existing SD owner/HTTP transaction policy.
    if (!init()) return false;
    char path[96] = {};
    if (!make_bmp_path(name, path, sizeof(path))) return false;
    FILE* fp = std::fopen(path, "rb");
    if (!fp) {
        set_error(errno == ENOENT ? "IMAGE FILE NOT FOUND" : "CANNOT OPEN IMAGE FILE");
        return false;
    }
    const auto previous_color = platform::graphics_color();
    const char* error = image_io::load_bmp(fp, x, y,
        [](void*, int left, int row, const std::uint8_t* bgr, int pixels) {
            for (int i = 0; i < pixels; ++i) {
                const auto* p = bgr + i * 3;
                platform::set_graphics_color((std::uint32_t(p[2]) << 16) |
                    (std::uint32_t(p[1]) << 8) | p[0]);
                platform::graphics_pixel(left + i, row);
            }
            // Uses the existing LCD pixel stream and POINT occupancy map.
            platform::graphics_flush();
        });
    platform::graphics_flush();
    platform::set_graphics_color(previous_color);
    if (std::fclose(fp) != 0 && !error) error = "IMAGE READ ERROR";
    set_error(error ? error : "OK");
    return error == nullptr;
}

} // namespace rmb::storage
