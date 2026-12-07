/* The shipped Pico 2 W / RP2350 A2 image ends before the SDK's two TLV
 * sectors and final erratum sector. firmware_flash_layout.hpp also compares
 * this contract to the SDK-derived bank offset at compile time. */
ASSERT(__flash_binary_end <= 0x103FD000,
       "CPB image overlaps Bluetooth TLV / reserved flash")
