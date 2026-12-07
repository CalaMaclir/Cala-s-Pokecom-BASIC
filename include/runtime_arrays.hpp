#pragma once

#include "il.hpp"
#include <cstdlib>
#include <cstring>

namespace rmb {

// RUN-local SRAM ownership. Budgets count payload, not allocator overhead.
class RuntimeArrays {
public:
    static constexpr std::size_t kNumericBytes = 64u * 1024u;
    static constexpr std::size_t kStringBytes = 64u * 1024u;
    static constexpr std::size_t kStringLength = 128;
    static constexpr std::size_t cell_size(ValueType type) {
        return type == ValueType::String ? kStringLength : type == ValueType::Double
            ? sizeof(double) : type == ValueType::Integer ? sizeof(std::int32_t) : sizeof(BasicNumber);
    }
    struct Array {
        bool defined = false;
        std::uint8_t dims = 0;
        ValueType type = ValueType::Single;
        std::int32_t n1 = 0, n2 = 0;
        void* data = nullptr;
        // Derive cold-path accounting instead of growing every metadata slot.
        std::size_t payload_bytes() const {
            return defined ? std::size_t(n1) * std::size_t(n2) * cell_size(type) : 0;
        }
    };

    RuntimeArrays() = default;
    RuntimeArrays(const RuntimeArrays&) = delete;
    RuntimeArrays& operator=(const RuntimeArrays&) = delete;
    ~RuntimeArrays() { reset(); }

    Array& operator[](std::size_t slot) { return arrays_[slot]; }
    const Array& operator[](std::size_t slot) const { return arrays_[slot]; }
    std::size_t numeric_bytes() const { return numeric_bytes_; }
    std::size_t string_bytes() const { return string_bytes_; }

    const char* resize(std::size_t slot, ValueType type, int dims,
                       std::int32_t upper1, std::int32_t upper2 = 0) {
        if (slot >= kMaxSymbols) return "BAD ARRAY";
        if (dims < 1 || dims > 2 || upper1 < 0 || upper2 < 0)
            return "BAD DIMENSION";
        if (type != ValueType::Single && type != ValueType::Double &&
            type != ValueType::Integer && type != ValueType::String)
            return "TYPE MISMATCH";
        auto& a = arrays_[slot];
        if (a.defined && a.type != type) return "TYPE MISMATCH";
        const bool string = type == ValueType::String;
        const auto cell = cell_size(type);
        const auto limit = string ? kStringBytes : kNumericBytes;
        const auto max_cells = limit / cell;
        const auto n1 = std::size_t(upper1) + 1;
        const auto n2 = dims == 2 ? std::size_t(upper2) + 1 : 1;
        // Bound each factor before multiplying (also on 32-bit targets).
        if (n1 > max_cells || n2 > max_cells || n1 > max_cells / n2)
            return "ARRAY MEMORY FULL";
        const auto bytes = n1 * n2 * cell;
        const auto old_bytes = a.payload_bytes();
        auto& used = string ? string_bytes_ : numeric_bytes_;
        if (bytes > limit - (used - old_bytes)) return "ARRAY MEMORY FULL";
        void* data = a.data;
        if (bytes != old_bytes) {
            data = std::realloc(a.data, bytes);
            // realloc failure leaves the old allocation and metadata intact.
            if (!data) return "OUT OF MEMORY";
        }
        std::memset(data, 0, bytes);
        used = used - old_bytes + bytes;
        a.defined = true; a.dims = std::uint8_t(dims); a.type = type;
        a.n1 = std::int32_t(n1); a.n2 = std::int32_t(n2);
        a.data = data;
        return nullptr;
    }

    const char* erase(std::size_t slot) {
        if (slot >= kMaxSymbols) return "BAD ARRAY";
        auto& a = arrays_[slot];
        if (!a.defined) return "UNDEF'D ARRAY";
        auto& used = a.type == ValueType::String ? string_bytes_ : numeric_bytes_;
        used -= a.payload_bytes();
        std::free(a.data);
        a = Array{};
        return nullptr;
    }

    void reset() {
        for (auto& a : arrays_) {
            if (a.data) std::free(a.data);
            a = Array{};
        }
        numeric_bytes_ = string_bytes_ = 0;
    }

    class RunLease {
    public:
        explicit RunLease(RuntimeArrays& arrays) : arrays_(arrays) { arrays_.reset(); }
        ~RunLease() { arrays_.reset(); }
        RunLease(const RunLease&) = delete;
        RunLease& operator=(const RunLease&) = delete;
    private:
        RuntimeArrays& arrays_;
    };

private:
    Array arrays_[kMaxSymbols]{};
    std::size_t numeric_bytes_ = 0, string_bytes_ = 0;
};

} // namespace rmb
