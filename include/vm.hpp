#pragma once

#include <cstddef>
#include <cstdint>

#include "il.hpp"
#include "runtime_arrays.hpp"
#include "native_integer.hpp"

namespace rmb {

enum class VmProfileMode : std::uint8_t {
    Off = 0,
    Counts,
    Timed
};

constexpr std::size_t kVmProfileOpcodeSlots = 160;
static_assert(
    static_cast<std::size_t>(OpCode::LAST) < kVmProfileOpcodeSlots,
    "Increase kVmProfileOpcodeSlots for new VM opcodes"
);

struct VmProfileReport {
    bool valid = false;
    bool timed = false;
    bool run_ok = false;
    std::uint64_t wall_us = 0;
    std::uint32_t dispatches = 0;
    std::uint32_t logical_ops = 0;
    std::uint16_t max_stack = 0;
    std::uint16_t max_for_depth = 0;
    std::uint32_t op_count[kVmProfileOpcodeSlots] = {};
    std::uint64_t op_time_us[kVmProfileOpcodeSlots] = {};
};

struct VmResult {
    static constexpr std::size_t kTraceCapacity = 4;
    struct CallSite {
        char name[kSymbolNameLength] = {};
        std::int32_t caller_row = 0;
    };
    bool ok = false;
    bool interrupted = false;
    std::int32_t error_code = 0;
    std::int32_t pc = 0;
    std::int32_t source_row = 0, call_source_row = 0;
    std::uint16_t call_depth = 0;
    char function_name[kSymbolNameLength] = {};
    std::int32_t source_line = 0;
    char detail[96] = {}; // Unadorned cause; message retains its legacy format.
    CallSite trace[kTraceCapacity] = {}; // Innermost first; captured only on error.
    std::uint8_t trace_count = 0;
    bool trace_truncated = false;
    char message[96] = {};
};

class BasicDataFiles;
class VM {
public:
    ~VM();
    void close_direct_files();
    VmResult run(const CompiledProgram& program);
    VmResult run_direct(const CompiledProgram& program);
    void set_execution_engine(ExecutionEngine engine) { requested_engine_=engine; }
    const EngineReport& engine_report() const { return engine_report_; }
    void clear_direct_state();
    std::uint32_t direct_state_bytes() const;
    bool direct_state_in_psram() const;

    void set_profile_mode(VmProfileMode mode);
    VmProfileMode profile_mode() const;
    void reset_profile();
    const VmProfileReport& profile_report() const;
    void print_profile_report() const;

private:
    static constexpr std::size_t kRuntimeStringLength = 128;
    static constexpr std::size_t kArrayCells = RuntimeArrays::kNumericBytes / sizeof(BasicNumber);
    static constexpr std::size_t kStringArrayCells = 512;

    struct DirectScalar {
        bool used = false;
        bool is_string = false;
        ValueType type = ValueType::Single;
        char name[kSymbolNameLength] = {};
        BasicNumber number = 0.0;
        double double_number = 0.0;
        std::int32_t integer = 0;
        char string[kRuntimeStringLength] = {};
    };

    using ArrayMeta = RuntimeArrays::Array;

    BasicDataFiles* direct_files_=nullptr;
    BasicNumber numbers_[kMaxSymbols] = {};
    // Borrowed only during run_impl; ownership and cleanup are RUN-local.
    double* doubles_ = nullptr;
    std::int32_t* integers_ = nullptr;
    char strings_[kMaxSymbols][kRuntimeStringLength] = {};
    // Each array owns only its declared payload during one RUN/direct command.
    RuntimeArrays arrays_;
    std::uint32_t random_state_ = 0x4d595df4u;

    // Direct-mode scalars persist across statements, but they are not part of
    // the VM hot working set. Prefer one PSRAM snapshot; fall back to a
    // dynamically allocated SRAM snapshot when PSRAM is unavailable.
    DirectScalar* direct_state_sram_ = nullptr;
    std::uint32_t direct_state_psram_base_ = 0;
    std::uint32_t direct_state_psram_bytes_ = 0;
    bool direct_state_psram_ = false;
    bool direct_state_valid_ = false;

    VmProfileMode profile_mode_ = VmProfileMode::Off;
    ExecutionEngine requested_engine_ = ExecutionEngine::VM;
    EngineReport engine_report_{};
    VmProfileReport profile_ = {};

    template<bool UserFunctions>
    VmResult run_impl(const CompiledProgram& program, bool direct_mode, native::Code* native_code=nullptr);
    bool load_direct_state(DirectScalar* state);
    bool store_direct_state(const DirectScalar* state);
    void release_direct_state();
    void restore_direct_scalars(
        const CompiledProgram& program,
        const DirectScalar* state
    );
    void save_direct_scalars(
        const CompiledProgram& program,
        DirectScalar* state
    );
};

} // namespace rmb

