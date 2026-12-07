#pragma once
#include <cstdint>
#include <cstddef>

namespace rmb::platform {
// Production platform binds these raster operations; host owners can bind
// painters independently. They never change console route/mode or shadows.
struct TextOverlay {
    void (*text)(int,int,int,int,const char*,std::uint32_t,std::uint32_t)=nullptr;
    void (*restore)(int,int,int,int)=nullptr;
    // Optional bounded raster snapshot preserves graphics as well as text.
    // A failed capture leaves the clipped text-shadow fallback available.
    bool (*capture)(int,int,int,int)=nullptr;
    void (*release)()=nullptr;
};
inline TextOverlay text_overlay{};
// The renderer borrows a transient PSRAM region through this platform seam.
// No framebuffer is reserved in SRAM, including on PSRAM-absent machines.
struct OverlayStorage {
    bool (*claim)(std::uint32_t,std::uint32_t&,std::uint32_t&)=nullptr;
    bool (*read)(std::uint32_t,void*,std::size_t)=nullptr;
    bool (*write)(std::uint32_t,const void*,std::size_t)=nullptr;
    void (*release)()=nullptr;
};
inline OverlayStorage overlay_storage{};
} // namespace rmb::platform
