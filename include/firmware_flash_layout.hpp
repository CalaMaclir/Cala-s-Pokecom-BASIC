#pragma once
#include <cstdint>
#if defined(PICO_ON_DEVICE)
#include "pico/btstack_flash_bank.h"
#endif
namespace rmb::firmware_flash {
// Host fixtures model the shipped Pico 2 W / SDK 2.3.1 configuration. Device
// builds obtain the authoritative boundary from the SDK, including A2 errata.
#if defined(PICO_ON_DEVICE)
inline constexpr std::uint32_t image_limit=PICO_FLASH_BANK_STORAGE_OFFSET;
#else
inline constexpr std::uint32_t image_limit=0x003fd000;
#endif
static_assert(image_limit==0x003fd000,"Update linker flash guard for a changed SDK layout");
static_assert(image_limit%4096==0,"Bluetooth bank must be sector aligned");
}
