#pragma once

// Supply the SDK annotation only while parsing the real SDK reset header.
// A command-line __unused macro also rewrites glibc's struct_mutex field.
#include <cstdlib>
#include "tusb.h"

#pragma push_macro("__unused")
#undef __unused
#define __unused __attribute__((unused))
#include_next "pico/usb_reset.h"
#pragma pop_macro("__unused")
