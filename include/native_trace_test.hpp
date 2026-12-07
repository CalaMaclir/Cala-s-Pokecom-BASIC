#pragma once
// Test-only observation hook; absent from production firmware.
#include "typed_numeric.hpp"
#include "runtime_arrays.hpp"
namespace rmb::native {
struct TraceCell { bool string; NumericValue number; };
void trace_test(std::int32_t pc,const TraceCell* stack,std::size_t count,
    const BasicNumber* singles,const std::int32_t* integers,
    const BasicNumber* locals,std::size_t local_count,const std::int32_t* integer_locals,
    std::size_t integer_local_count,const RuntimeArrays& arrays);
extern bool test_helpers_enabled;
void trace_helper(bool completed);
}
