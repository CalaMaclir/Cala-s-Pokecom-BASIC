cmake_minimum_required(VERSION 3.13)

if(NOT DEFINED PICO_BOARD)
    set(PICO_BOARD pico2_w CACHE STRING "Pico SDK board" FORCE)
endif()

if(NOT DEFINED ENV{PICO_SDK_PATH})
    message(FATAL_ERROR "PICO_SDK_PATH is not set")
endif()

include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)

# Embedded firmware is performance-sensitive (interpreter dispatch, RP2350 DCP
# double arithmetic, LCD transfers). Keep a normal Release build by default;
# developers can still override CMAKE_BUILD_TYPE explicitly.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

project(retrominibasic_picocalc C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# Keep VM float operations separately rounded, including always-inlined locals.
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-ffp-contract=off>")

set(RMB_VERSION "1.0" CACHE STRING "Cala's Pokecom BASIC version")
set(RMB_BUILD_NUMBER "local" CACHE STRING "Cala's Pokecom BASIC build number")
option(RMB_ENABLE_LTO "Enable link-time optimization for release benchmarking" OFF)
option(RMB_EDITOR_PERF "Enable editor latency counters and serial summary" OFF)

pico_sdk_init()

# PicoCalc's own SD boot code uses pico-vfs. Pin the same known-good revision
# instead of following the dependency's moving main branch.
include(FetchContent)
FetchContent_Declare(
    pico_vfs
    GIT_REPOSITORY https://github.com/oyama/pico-vfs.git
    GIT_TAG 4b71f274acae7de9a3696d3345992294fa9e034e
    GIT_SHALLOW FALSE
    GIT_SUBMODULES_RECURSE TRUE
)
FetchContent_GetProperties(pico_vfs)
if(NOT pico_vfs_POPULATED)
    FetchContent_Populate(pico_vfs)
    add_subdirectory(${pico_vfs_SOURCE_DIR} ${pico_vfs_BINARY_DIR} EXCLUDE_FROM_ALL)
endif()

add_executable(retrominibasic_picocalc
    src/main.cpp
    src/core/line_editor.cpp
    src/core/kana_dictionary.cpp
    src/core/font_cache.cpp
    src/core/editor_model.cpp
    src/core/psram_editor_history.cpp
    src/core/full_screen_editor.cpp
    src/core/file_management.cpp
    src/core/program_store.cpp
    src/core/il.cpp
    src/core/audio_engine.cpp
    src/core/bluetooth_hid_keyboard_core.cpp
    src/core/bluetooth_device_registry.cpp
    src/core/bluetooth_opp_core.cpp
    src/core/bluetooth_files_ui.cpp
    src/platform/picocalc/bluetooth_files.cpp
    src/core/basic_compiler.cpp
    src/core/compiled_cache.cpp
    src/core/vm.cpp
    src/core/graphics_text.cpp
    src/core/image_io.cpp
    src/core/development_crypto.cpp
    src/core/web_update_core.cpp
    src/core/firmware_signing_key.cpp
    third_party/monocypher/monocypher.c
    third_party/monocypher/monocypher-ed25519.c
    src/core/https_client.cpp
    src/core/firmware_download.cpp
    src/platform/picocalc/https_client.cpp
    src/platform/picocalc/web_firmware_update.cpp
    src/core/uf2_update.cpp
    src/platform/picocalc/firmware_update.cpp
    src/core/update_progress.cpp
    src/core/repl.cpp
    src/core/xmodem.cpp
    src/core/ymodem.cpp
    src/core/safe_file.cpp
    src/core/transfer_file.cpp
    src/platform/picocalc/platform.cpp
    src/platform/picocalc/psram.cpp
    src/platform/picocalc/audio.cpp
    src/platform/picocalc/external_i2c.cpp
    src/platform/picocalc/serial_transfer.cpp
    src/platform/picocalc/usb_device.cpp
    src/platform/picocalc/usb_descriptors.cpp
    src/platform/picocalc/usb_msc.cpp
    src/platform/picocalc/display.cpp
    src/platform/picocalc/keyboard.cpp
    src/platform/picocalc/network.cpp
    src/platform/picocalc/wireless.cpp
    src/platform/picocalc/bluetooth_manager.cpp
    src/platform/picocalc/bluetooth_hid_keyboard.cpp
    src/platform/picocalc/bluetooth_hid_ble_keyboard.cpp
    src/platform/picocalc/bluetooth_device_registry_storage.cpp
    src/platform/picocalc/unified_keyboard.cpp
    src/platform/picocalc/storage.cpp
    src/platform/picocalc/kana_dictionary_service.cpp
    src/platform/picocalc/font_service.cpp
)

# Pico SDK's compact printf intentionally limits floating conversion to nine
# significant digits. v0.97 Double PRINT and STR$ require the full 17 digits,
# so use the toolchain C library implementation for this firmware target.
pico_set_printf_implementation(retrominibasic_picocalc compiler)

target_include_directories(retrominibasic_picocalc PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/include
    ${CMAKE_CURRENT_LIST_DIR}/third_party/monocypher
    ${CMAKE_CURRENT_LIST_DIR}/third_party/minimp3
)

# Keep reproducible SRAM and static stack evidence in CI artifacts.
target_compile_options(retrominibasic_picocalc PRIVATE -fstack-usage)
target_link_options(retrominibasic_picocalc PRIVATE
    "-Wl,-Map=${CMAKE_BINARY_DIR}/retrominibasic_picocalc.map"
    "-Wl,-T,${CMAKE_CURRENT_LIST_DIR}/tools/firmware_flash_guard.ld")

if(RMB_ENABLE_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT RMB_IPO_SUPPORTED OUTPUT RMB_IPO_ERROR)
    if(RMB_IPO_SUPPORTED)
        set_property(
            TARGET retrominibasic_picocalc
            PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE
        )
    else()
        message(WARNING "LTO/IPO unavailable: ${RMB_IPO_ERROR}")
    endif()
endif()

set(CPB_UPDATE_CHANNEL "development" CACHE STRING "Firmware update channel identity: development or stable")
if(NOT CPB_UPDATE_CHANNEL MATCHES "^(development|stable)$")
    message(FATAL_ERROR "Invalid CPB_UPDATE_CHANNEL")
endif()
target_compile_definitions(retrominibasic_picocalc PRIVATE
    RMB_UPDATE_CHANNEL_STABLE=$<STREQUAL:${CPB_UPDATE_CHANNEL},stable>
    PICO_STACK_SIZE=0x1000
    PICO_VFS_MAX_FAT_VOLUME=1
    PICO_VFS_MAX_MOUNTPOINT=2
    RMB_VERSION="${RMB_VERSION}"
    RMB_BUILD_NUMBER="${RMB_BUILD_NUMBER}"
    $<$<BOOL:${RMB_EDITOR_PERF}>:RMB_EDITOR_PERF=1>
    # Keep the SDK's CDC driver, init, mutex and IRQ task. Only replace its
    # descriptors; tinyusb_device_unmarked remains owned by pico_stdio_usb.
    PICO_STDIO_USB_USE_DEFAULT_DESCRIPTORS=0
    PICO_STDIO_USB_ENABLE_TINYUSB_INIT=1
    PICO_STDIO_USB_ENABLE_IRQ_BACKGROUND_TASK=1
    # Expose the SDK reset interface so picotool -f can move a running CPB
    # directly into BOOTSEL and return it to the application after flashing.
    PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=1
    PICO_USB_RESET_INCLUDE_DEFAULT_APP_DRIVER_CB=1
    PICO_USB_RESET_SUPPORT_MS_OS_20_DESCRIPTOR=1
    PICO_USB_RESET_MS_OS_20_DESCRIPTOR_ITF=3
    CFG_TUD_MSC=1
    CFG_TUD_MSC_EP_BUFSIZE=512
)


target_link_libraries(retrominibasic_picocalc
    pico_stdlib
    pico_usb_reset
    pico_unique_id
    pico_low_power
    hardware_flash
    pico_multicore
    hardware_clocks
    hardware_spi
    hardware_i2c
    hardware_pwm
    hardware_pio
    hardware_dma
    pico_cyw43_arch_lwip_threadsafe_background
    pico_btstack_cyw43
    pico_btstack_classic
    pico_btstack_ble
    pico_rand
    pico_mbedtls
    blockdevice_sd
    filesystem_fat
    filesystem_vfs
)

pico_generate_pio_header(
    retrominibasic_picocalc
    ${CMAKE_CURRENT_LIST_DIR}/src/platform/picocalc/psram_spi.pio
)

# Keep USB/UART stdio enabled as a debug fallback during bring-up.
pico_enable_stdio_usb(retrominibasic_picocalc 1)
pico_enable_stdio_uart(retrominibasic_picocalc 1)

pico_add_extra_outputs(retrominibasic_picocalc)

# Keep the internal target stable for tooling while publishing product-facing
# filenames for users and the GitHub Actions artifact.
add_custom_command(TARGET retrominibasic_picocalc POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_BINARY_DIR}/retrominibasic_picocalc.uf2"
        "${CMAKE_CURRENT_BINARY_DIR}/CPokecombasic.uf2"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:retrominibasic_picocalc>"
        "${CMAKE_CURRENT_BINARY_DIR}/CPokecombasic.elf"
)


# Stage 5 research only: default OFF; no BASIC syntax or UI setting.
option(RMB_STAGE5_INTEGER_FOR_EXPERIMENT "EXPERIMENTAL integer FOR; NOT FOR RELEASE" OFF)
if(RMB_STAGE5_INTEGER_FOR_EXPERIMENT)
    target_compile_definitions(retrominibasic_picocalc PRIVATE RMB_STAGE5_INTEGER_FOR_EXPERIMENT=1)
endif()


# RAM updater loops must not be transformed into out-of-line libc calls.
set_source_files_properties(src/core/uf2_update.cpp src/core/update_progress.cpp src/platform/picocalc/firmware_update.cpp
    PROPERTIES COMPILE_OPTIONS "-fno-tree-loop-distribute-patterns")
