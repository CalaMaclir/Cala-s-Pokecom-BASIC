#pragma once
#include <cstddef>
#include <cstdint>
#include "firmware_flash_layout.hpp"
namespace rmb::uf2_update {
constexpr std::uint32_t flash_base=0x10000000, flash_bytes=4*1024*1024;
constexpr std::uint32_t payload_bytes=256, sector_bytes=4096;
constexpr std::uint32_t max_blocks=flash_bytes/payload_bytes;
constexpr std::uint32_t arm_family=0xe48bff59;
using ReadBlock=bool (*)(void*,std::uint32_t,std::uint8_t[512]);
// Pre-write callback uses the reader context. A completed count of total is
// emitted only after the entire file and its product identity pass validation.
using InspectProgress=void (*)(void*,std::uint32_t completed,std::uint32_t total);
struct Identity {
    char marker[16], product[16], version[16], build[16];
    std::uint32_t flash_limit, data_layout;
};
struct Plan {
    std::uint32_t blocks=0, file_first_block=0, erase_bytes=0;
    char version[16]="UNKNOWN",build[16]="UNKNOWN";
    bool explicit_identity=false;
};
// A plan contains offsets/checksums only. Neither this parser nor its tests
// have a hardware flash dependency. Only sequential normal SDK images qualify.
const char* inspect(ReadBlock read,void* context,std::uint64_t file_bytes,
                    Plan& plan,std::uint32_t* checksums,std::size_t capacity,
                    InspectProgress progress=nullptr);
std::uint32_t checksum(const std::uint8_t* bytes,std::size_t length);
enum class WriteResult { Success, ReadError, ChangedFile, EraseError, ProgramError, VerifyError, InvalidPlan };
struct alignas(4) Workspace { std::uint8_t sector[4096],block[512]; };
struct Writer {
    void* context;
    ReadBlock read;
    bool (*erase)(void*,std::uint32_t,std::size_t);
    bool (*program)(void*,std::uint32_t,const std::uint8_t*,std::size_t);
    bool (*verify)(void*,std::uint32_t,const std::uint8_t*,std::size_t);
    // Optional RAM/ROM-only callback. Counts advance only after successful
    // program/readback operations; no UI or flash dependency in host tests.
    void (*progress)(void*,std::uint32_t written,std::uint32_t verified,std::uint32_t total)=nullptr;
};
WriteResult write(const Plan&,const std::uint32_t* checksums,Workspace&,Writer);
}
