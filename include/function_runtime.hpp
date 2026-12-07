#pragma once
#include "il.hpp"
namespace rmb {
// One active SRAM allocation: header, numeric slots, then 128-byte string slots.
// Stored separately from globals and the native C++ call stack.
struct alignas(double) UserCallFrame {
    UserCallFrame* previous=nullptr;
    const FunctionInfo* function=nullptr; // SRAM hot metadata, fixed at CALL; never serialized

    std::int32_t return_pc=0, function_id=0, call_pc=0;
    std::size_t expression_base=0, for_base=0, return_base=0;
    std::size_t allocated_bytes=0;
    BasicNumber* numbers() { return reinterpret_cast<BasicNumber*>(this+1); }
    double* doubles(const FunctionInfo& fn) {
        return reinterpret_cast<double*>(reinterpret_cast<char*>(this+1)+fn.double_offset());
    }
    std::int32_t* integers(const FunctionInfo& fn) {
        return reinterpret_cast<std::int32_t*>(reinterpret_cast<char*>(this+1)+fn.integer_offset());
    }
    char* strings(const FunctionInfo& fn) {
        return reinterpret_cast<char*>(this+1)+fn.string_offset();
    }
};
} // namespace rmb
