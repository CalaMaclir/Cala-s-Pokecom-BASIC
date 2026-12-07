#pragma once
#include <cstdint>

namespace rmb::web_update {
// Public trust anchor only. Test executables link a separate RFC 8032 key.
extern const std::uint8_t signing_public_key[32];
extern const char signing_key_id[];
}
