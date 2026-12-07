#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace rmb {

// Transactional writer for a canonical SD-relative file. Staging stays in
// the target directory; publication follows flush/close and rename.
class SafeFileWriter {
public:
    ~SafeFileWriter();
    static bool valid_root_name(const char* name);
    bool open(const char* name, const char* staging, const char* root = "/");
    bool write(const std::uint8_t* data, std::size_t size);
    // Close/flush staging for read-only verification before publication.
    bool seal();
    const char* staging_path() const { return temp_; }
    bool commit();
    void abort();
    const char* error() const { return error_; }
    std::uint32_t bytes() const { return bytes_; }

private:
    FILE* file_ = nullptr;
    bool owns_temp_ = false;
    bool sealed_ = false;
    char target_[192] = {};
    char temp_[192] = {};
    char backup_[192] = {};
    std::uint32_t bytes_ = 0;
    const char* error_ = "SD WRITE ERROR";
};

} // namespace rmb
