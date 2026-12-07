#pragma once
#include <cstddef>
#include <cstdint>
namespace rmb::update_progress {
// This transport and all destructive-time callees must reside in SRAM/ROM.
using Send=bool (*)(void*,bool data,const std::uint8_t*,std::size_t);
struct Display {
    void* context=nullptr;
    Send send=nullptr;
    std::uint8_t digits[10][7]{};
    int written=-1,verified=-1;
    bool enabled=true;
};
// Copies the small digit font while the old CPB is still intact.
void initialize(Display& display,void* context,Send send);
// Direct ILI9488 windows, bounded RGB scanline and owned RAM digit font only.
// LCD transport failure disables progress and does not abort a valid update.
void render(Display& display,std::uint32_t written,std::uint32_t verified,std::uint32_t total);
}
