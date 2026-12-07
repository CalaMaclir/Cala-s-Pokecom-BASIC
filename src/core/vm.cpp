#include "utf8.hpp"
#include "runtime_error.hpp"
#include "runtime_screen.hpp"
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
#include "for_runtime.hpp"
#endif
#include "local_numeric_fusion.hpp"
#include "vm.hpp"
#include "integer_numeric.hpp"
#include "typed_numeric.hpp"
#include "native_numeric.hpp"
#ifdef RMB_NATIVE_TRACE_TEST
#include "native_trace_test.hpp"
#endif
#include "numeric_format.hpp"
#include "basic_data_files.hpp"
#include "extended_numeric_math.hpp"
#include "function_runtime.hpp"
#include <new>

#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "line_editor.hpp"
#include "pico/stdlib.h"
#include "platform.hpp"
#include "psram.hpp"
#include "storage.hpp"

namespace rmb {
#ifdef RMB_OPTIMIZER_TEST
bool vm_test_generic=false;
bool vm_test_unverified=false;
#endif

namespace {

#ifndef RMB_BREAK_DISPATCH_INTERVAL
#define RMB_BREAK_DISPATCH_INTERVAL 2048u
#endif

constexpr std::uint32_t kBreakDispatchInterval =
    RMB_BREAK_DISPATCH_INTERVAL;
static_assert(kBreakDispatchInterval > 0u,
              "BREAK dispatch interval must be positive");

constexpr std::size_t kStackSize = 192;
constexpr std::size_t kReturnStackSize = 64;
constexpr std::size_t kForStackSize = 32;
constexpr std::size_t kScratchCount = 12;
constexpr std::size_t kScratchSize = 192;

struct Value {
    bool is_string = false;
    ValueType type=ValueType::Single;
    union {
        BasicNumber number;
        std::int32_t integer;
        const double* double_number;
        const char* string;
    };

    Value() : number(0.0) {}

    static Value num(BasicNumber value) {
        Value v;
        v.number = value;
        return v;
    }

    static Value db(const double* value) { Value v;v.type=ValueType::Double;v.double_number=value;return v; }
    static Value in(std::int32_t value) { Value v;v.type=ValueType::Integer;v.integer=value;return v; }
    NumericValue numeric() const {
        return type==ValueType::Double?NumericValue::db(*double_number):
            type==ValueType::Integer?NumericValue::in(integer):NumericValue::sn(number);
    }
    BasicNumber single() const { return numeric().as_single(); }
    double real() const { return numeric().as_double(); }
    bool subscript(std::int32_t& result) const {
        if(type==ValueType::Integer){result=integer;return true;}
        if(type==ValueType::Single) {
            // INT32_MAX is not exactly representable in binary32. Use the
            // exclusive 2^31 upper limit so the cast cannot overflow.
            if(!(number>=-2147483648.f&&number<2147483648.f))return false;
            result=static_cast<std::int32_t>(number);return true;
        }
        return numeric_int32(real(),result);
    }
    static Value str(const char* value) {
        Value v;
        v.is_string = true;v.type=ValueType::String;
        v.string = value ? value : "";
        return v;
    }
};

// Firmware uses 32-bit pointers. Host regressions may use a 64-bit ABI.
static_assert(sizeof(void*) != 4 || sizeof(Value) == 8,
              "Fastfloat VM Value must stay compact on 32-bit targets");





#ifndef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
struct ForFrame {
    int slot = -1;
    BasicNumber end = 0.0;
    BasicNumber step = 1.0;
    std::int32_t check_pc = 0;
    std::int32_t body_pc = 0;
};

#else
using ForFrame = rmb::ForFrame;
#endif

// Local gray uses precisely one rounded single-precision product before INT.
[[gnu::noinline,gnu::optimize("fp-contract=off")]] BasicNumber evaluate_local_gray(BasicNumber lhs,BasicNumber rhs) {
    const BasicNumber product=lhs*rhs;
    return std::floor(product);
}

struct UserCallRuntime {
    UserCallFrame* top=nullptr;
    std::size_t depth=0;
    char** return_strings=nullptr;
    ~UserCallRuntime() {
        while(top) {auto* prior=top->previous;std::free(top);top=prior;}
        if(return_strings){for(std::size_t i=0;i<kStackSize;++i)std::free(return_strings[i]);std::free(return_strings);}
    }
    char* string_slot(std::size_t slot) {
        if(slot>=kStackSize)return nullptr;
        if(!return_strings)return_strings=static_cast<char**>(std::calloc(kStackSize,sizeof(char*)));
        if(!return_strings)return nullptr;
        if(!return_strings[slot])return_strings[slot]=static_cast<char*>(std::malloc(128));
        return return_strings[slot];
    }
};

std::int32_t source_line_for_pc(
    const CompiledProgram& program,
    std::int32_t pc
) {
    std::int32_t line = 0;

    for (std::size_t i = 0; i < program.line_count; ++i) {
        if (program.line_at(i).pc > pc) break;
        line = program.line_at(i).line;
    }

    return line;
}

VmResult make_error(
    const CompiledProgram& program,
    std::int32_t pc,
    const char* message
) {
    VmResult result;
    result.ok = false;
    result.error_code=static_cast<std::int32_t>(runtime_error_code(message?message:"ERROR"));
    result.interrupted = message && std::strcmp(message, "BREAK") == 0;
    result.pc = pc;
    std::snprintf(result.detail, sizeof(result.detail), "%s", message ? message : "ERROR");

    if(program.source_mode==ProgramSourceMode::Structured) {
        int row=0;
        for(std::size_t i=0;i<program.source_row_count;++i) {
            if(program.source_rows[i].pc>pc)break;
            row=program.source_rows[i].row;
        }
        result.source_row = row;
        std::snprintf(result.message,sizeof(result.message),"%s AT ROW %d",message,row);
        return result;
    }
    const std::int32_t line = source_line_for_pc(program, pc);
    result.source_line = line;

    if (line > 0) {
        std::snprintf(
            result.message,
            sizeof(result.message),
            "%s IN %ld",
            message,
            static_cast<long>(line)
        );
    } else {
        std::snprintf(
            result.message,
            sizeof(result.message),
            "%s",
            message
        );
    }

    return result;
}

std::uint32_t palette(int n) {
    static const std::uint32_t colors[16] = {
        0x000000, 0x000080, 0x008000, 0x008080,
        0x800000, 0x800080, 0x808000, 0xc0c0c0,
        0x808080, 0x0000ff, 0x00ff00, 0x00ffff,
        0xff0000, 0xff00ff, 0xffff00, 0xffffff
    };

    if (n < 0) n = 0;
    if (n > 15) n = 15;
    return colors[n];
}

void format_number(BasicNumber value, char* out, std::size_t size) {
    const BasicNumber nearest = std::round(value);

    if (std::isfinite(value) &&
        std::fabs(value - nearest) < 1e-6f &&
        std::fabs(nearest) < 1.0e7f) {
        std::snprintf(out, size, "%.0f", nearest);
        return;
    }

    std::snprintf(out, size, "%.7g", value);
}

void format_number(const Value& value,char* out,std::size_t size) {
    if(value.type==ValueType::Double)std::snprintf(out,size,"%.17g",value.real());
    else if(value.type==ValueType::Integer)std::snprintf(out,size,"%ld",static_cast<long>(value.integer));
    else format_number(value.number,out,size);
}
struct TypedForState { NumericValue end{},step{};ValueType type=ValueType::Single;bool local=false; };

bool advance_integer_for(std::int32_t& value,const TypedForState& loop,
                         bool increment,bool& continues) {
    auto next=value;
    if(increment && __builtin_add_overflow(value,loop.step.integer,&next))return false;
    value=next;
    continues=loop.step.integer>0?next<=loop.end.integer:next>=loop.end.integer;
    return true;
}

#if (defined(__ARM_ARCH_8M_MAIN__) && defined(__thumb__)) || defined(RMB_NATIVE_BRIDGE_TEST)
struct NativeContext {
    const CompiledProgram& program;
    double* double_stack;
    double* double_globals;
    UserCallFrame* call;
    ForFrame* loops;
    TypedForState* typed_loops;
    std::size_t& loop_depth;
    RuntimeArrays& arrays;
};

// All fallible checks precede the commit. A rejected operation returns the
// original PC and operands to the VM, which owns errors and allocations.
bool execute_native_helper(const NativeContext& ctx,std::uint32_t pc,
                           Value* begin,Value*& top,Value* end,
                           std::int32_t* globals,std::int32_t* locals,
                           std::uint32_t& next_pc) {
    const auto& op=ctx.program.code[pc];
    auto put=[&](Value* dst,const NumericValue& result)->std::uint32_t {
        if(dst>=end)return 0;
        if(result.type==ValueType::Double) {
            if(!ctx.double_stack)return 0;
            auto* owned=ctx.double_stack+(dst-begin);
            *owned=result.real;*dst=Value::db(owned);
        } else *dst=result.type==ValueType::Integer?Value::in(result.integer):Value::num(result.single);
        top=dst+1;
        return 1;
    };
    switch(op.code) {
    case OpCode::FOR_TYPED_CHECK:case OpCode::FOR_TYPED_INCR: {
        const auto base=ctx.call?ctx.call->for_base:0;
        if(!ctx.typed_loops||ctx.loop_depth<=base)return 0;
        const int slot=op.s?-op.a-1:op.a;
        auto& loop=ctx.loops[ctx.loop_depth-1];
        const auto& typed=ctx.typed_loops[ctx.loop_depth-1];
        if(loop.slot!=slot||typed.type!=ValueType::Integer||typed.local!=(op.s!=0))return 0;
        auto* values=op.s?locals:globals;
        if(!values)return 0;
        const bool increment=op.code==OpCode::FOR_TYPED_INCR;
        const auto body=increment?loop.body_pc:op.b;
        if(body<0||std::size_t(body)>=ctx.program.code_count||pc+1>=ctx.program.code_count)return 0;
        bool continues=false;
        if(!advance_integer_for(values[op.a],typed,increment,continues))return 0;
        loop.body_pc=body;
        if(!continues)--ctx.loop_depth;
        next_pc=continues?std::uint32_t(body):pc+1;
        return 1;
    }
    case OpCode::PUSH_TYPED:
        if(op.flags!=unsigned(ValueType::Double))return false;
        return put(top,NumericValue::db(ctx.program.double_pool[op.a]));
    case OpCode::LOAD_TYPED:case OpCode::STORE_TYPED: {
        if(op.flags!=unsigned(ValueType::Double))return false;
        auto* values=op.s?(ctx.call?ctx.call->doubles(*ctx.call->function):nullptr):ctx.double_globals;
        if(!values)return 0;
        if(op.code==OpCode::LOAD_TYPED)return put(top,NumericValue::db(values[op.a]));
        if(top==begin||top[-1].is_string)return 0;
        NumericValue converted;
        if(convert_numeric(top[-1].numeric(),ValueType::Double,converted))return 0;
        values[op.a]=converted.real;--top;
        return 1;
    }
    case OpCode::LOAD_ARR:case OpCode::STORE_ARR: {
        const bool store=op.code==OpCode::STORE_ARR;
        const int argc=op.b+(store?1:0);
        if(top-begin<argc)return 0;
        auto* dst=top-argc;
        auto& array=ctx.arrays[op.a];
        if(!array.defined||array.dims!=op.b||array.type==ValueType::String)return false;
        std::int32_t i=0,j=0;
        if(dst[0].is_string||!dst[0].subscript(i)||
            (op.b==2&&(dst[1].is_string||!dst[1].subscript(j))))return 0;
        if(i<0||i>=array.n1||j<0||j>=array.n2)return 0;
        const auto index=std::size_t(i)*std::size_t(array.n2)+std::size_t(j);
        if(!store) {
            if(array.type==ValueType::Single)return put(dst,NumericValue::sn(static_cast<BasicNumber*>(array.data)[index]));
            if(array.type==ValueType::Integer)return put(dst,NumericValue::in(static_cast<std::int32_t*>(array.data)[index]));
            return put(dst,NumericValue::db(static_cast<double*>(array.data)[index]));
        }
        if(top[-1].is_string)return 0;
        if(array.type==ValueType::Single)static_cast<BasicNumber*>(array.data)[index]=top[-1].single();
        else {
            NumericValue value;
            if(convert_numeric(top[-1].numeric(),array.type,value))return 0;
            if(array.type==ValueType::Integer)static_cast<std::int32_t*>(array.data)[index]=value.integer;
            else static_cast<double*>(array.data)[index]=value.real;
        }
        top=dst;
        return 1;
    }
    case OpCode::NUMERIC_BINARY:case OpCode::NUMERIC_UNARY:case OpCode::CALL_TYPED: {
        const int argc=op.code==OpCode::NUMERIC_BINARY?2:op.code==OpCode::NUMERIC_UNARY?1:op.b;
        if(argc<0||argc>3||top-begin<argc)return 0;
        NumericValue args[3],result;
        for(int i=0;i<argc;++i) {
            if(top[i-argc].is_string)return 0;
            args[i]=top[i-argc].numeric();
        }
        if(native::evaluate_numeric(op,args,argc,result))return 0;
        return put(top-argc,result);
    }
    default:return false;
    }
}

[[maybe_unused]] std::uint32_t native_helper(native::Frame* frame,std::uint32_t pc) {
    const auto& ctx=*reinterpret_cast<const NativeContext*>(std::uintptr_t(frame->context));
    auto* top=reinterpret_cast<Value*>(std::uintptr_t(frame->top));
    auto next=pc+1;
    if(!execute_native_helper(ctx,pc,reinterpret_cast<Value*>(std::uintptr_t(frame->begin)),
        top,reinterpret_cast<Value*>(std::uintptr_t(frame->end)),
        reinterpret_cast<std::int32_t*>(std::uintptr_t(frame->integers)),
        reinterpret_cast<std::int32_t*>(std::uintptr_t(frame->integer_locals)),next))return 0;
    frame->top=std::uint32_t(reinterpret_cast<std::uintptr_t>(top));
    frame->next_pc=next;
    return 1;
}
#endif


const char* opcode_name(OpCode code) {
#define RMB_OPCODE_NAME(name) case OpCode::name: return #name
    switch (code) {
        RMB_OPCODE_NAME(LOCAL_NUM_FUSED);
        RMB_OPCODE_NAME(LOCAL_GRAY_PSET_MUL_INT);
        RMB_OPCODE_NAME(LOAD_LOCAL_NUM);RMB_OPCODE_NAME(STORE_LOCAL_NUM);
        RMB_OPCODE_NAME(LOAD_LOCAL_STR);RMB_OPCODE_NAME(STORE_LOCAL_STR);
        RMB_OPCODE_NAME(CALL_USER);RMB_OPCODE_NAME(RETURN_USER);
        RMB_OPCODE_NAME(FUNCTION_FALLTHROUGH);RMB_OPCODE_NAME(INPUT_LOCAL);
        RMB_OPCODE_NAME(FOR_LOCAL_INIT);RMB_OPCODE_NAME(FOR_LOCAL_CHECK);RMB_OPCODE_NAME(FOR_LOCAL_INCR);
        RMB_OPCODE_NAME(PUSH_NUM);
        RMB_OPCODE_NAME(PUSH_STR);
        RMB_OPCODE_NAME(LOAD);
        RMB_OPCODE_NAME(STORE);
        RMB_OPCODE_NAME(LOAD_NUM);
        RMB_OPCODE_NAME(LOAD_STR);
        RMB_OPCODE_NAME(STORE_NUM);
        RMB_OPCODE_NAME(STORE_STR);
        RMB_OPCODE_NAME(LOAD_ARR);
        RMB_OPCODE_NAME(STORE_ARR);
        RMB_OPCODE_NAME(DIM_ARR);
        RMB_OPCODE_NAME(LOAD_IND);
        RMB_OPCODE_NAME(STORE_IND);
        RMB_OPCODE_NAME(LOAD_ARR_IND);
        RMB_OPCODE_NAME(STORE_ARR_IND);
        RMB_OPCODE_NAME(ADD);
        RMB_OPCODE_NAME(SUB);
        RMB_OPCODE_NAME(MUL);
        RMB_OPCODE_NAME(DIV);
        RMB_OPCODE_NAME(POW);
        RMB_OPCODE_NAME(NEG);
        RMB_OPCODE_NAME(MOD);
        RMB_OPCODE_NAME(ADD_NUM);
        RMB_OPCODE_NAME(SUB_NUM);
        RMB_OPCODE_NAME(MUL_NUM);
        RMB_OPCODE_NAME(DIV_NUM);
        RMB_OPCODE_NAME(POW_NUM);
        RMB_OPCODE_NAME(NEG_NUM);
        RMB_OPCODE_NAME(MOD_NUM);
        RMB_OPCODE_NAME(CEQ);
        RMB_OPCODE_NAME(CNE);
        RMB_OPCODE_NAME(CLT);
        RMB_OPCODE_NAME(CLE);
        RMB_OPCODE_NAME(CGT);
        RMB_OPCODE_NAME(CGE);
        RMB_OPCODE_NAME(CEQ_NUM);
        RMB_OPCODE_NAME(CNE_NUM);
        RMB_OPCODE_NAME(CLT_NUM);
        RMB_OPCODE_NAME(CLE_NUM);
        RMB_OPCODE_NAME(CGT_NUM);
        RMB_OPCODE_NAME(CGE_NUM);
        RMB_OPCODE_NAME(CEQ_NUM_JZ);
        RMB_OPCODE_NAME(CNE_NUM_JZ);
        RMB_OPCODE_NAME(CLT_NUM_JZ);
        RMB_OPCODE_NAME(CLE_NUM_JZ);
        RMB_OPCODE_NAME(CGT_NUM_JZ);
        RMB_OPCODE_NAME(CGE_NUM_JZ);
        RMB_OPCODE_NAME(NOT);
        RMB_OPCODE_NAME(AND);
        RMB_OPCODE_NAME(OR);
        RMB_OPCODE_NAME(NOT_NUM);
        RMB_OPCODE_NAME(AND_NUM);
        RMB_OPCODE_NAME(OR_NUM);
        RMB_OPCODE_NAME(NOT_NUM_JZ);
        RMB_OPCODE_NAME(AND_NUM_JZ);
        RMB_OPCODE_NAME(OR_NUM_JZ);
        RMB_OPCODE_NAME(CALLFN);
        RMB_OPCODE_NAME(PRINT);
        RMB_OPCODE_NAME(PRINT_SPC);
        RMB_OPCODE_NAME(PRINT_SUPPRESS_NL);
        RMB_OPCODE_NAME(PRINT_NL);
        RMB_OPCODE_NAME(JMP);
        RMB_OPCODE_NAME(JZ);
        RMB_OPCODE_NAME(FOR_INIT);
        RMB_OPCODE_NAME(FOR_CHECK);
        RMB_OPCODE_NAME(FOR_INCR);
        RMB_OPCODE_NAME(EXIT_LOOP);
        RMB_OPCODE_NAME(READ_DATA_NUM);
        RMB_OPCODE_NAME(READ_DATA_STR);
        RMB_OPCODE_NAME(RESTORE_DATA);
        RMB_OPCODE_NAME(GOSUB);
        RMB_OPCODE_NAME(RETSUB);
        RMB_OPCODE_NAME(ON_GOTO);
        RMB_OPCODE_NAME(ON_GOSUB);
        RMB_OPCODE_NAME(DUP);
        RMB_OPCODE_NAME(DROP);
        RMB_OPCODE_NAME(SWAP);
        RMB_OPCODE_NAME(OVER);
        RMB_OPCODE_NAME(ROT);
        RMB_OPCODE_NAME(PRINT_STACK);
        RMB_OPCODE_NAME(PRINT_CR);
        RMB_OPCODE_NAME(EMIT_CHAR);
        RMB_OPCODE_NAME(BAND);
        RMB_OPCODE_NAME(BOR);
        RMB_OPCODE_NAME(BXOR);
        RMB_OPCODE_NAME(MOV_NUM);
        RMB_OPCODE_NAME(ADD_VV_PUSH);
        RMB_OPCODE_NAME(SUB_VV_PUSH);
        RMB_OPCODE_NAME(MUL_VV_PUSH);
        RMB_OPCODE_NAME(MUL_CV_PUSH);
        RMB_OPCODE_NAME(ADD_VV_STORE);
        RMB_OPCODE_NAME(SUB_VV_STORE);
        RMB_OPCODE_NAME(MUL_VV_STORE);
        RMB_OPCODE_NAME(RGB_PSET_VV);
        RMB_OPCODE_NAME(MULADD_VVV_STORE);
        RMB_OPCODE_NAME(MULSUBADD_VVVVV_STORE);
        RMB_OPCODE_NAME(MUL_CVV_ADD_V_STORE);
        RMB_OPCODE_NAME(SQ2_GT_CONST_OR_JZ);
        RMB_OPCODE_NAME(SUMSQ_GT_CONST_JZ);
        RMB_OPCODE_NAME(COMPLEX_ITER_OR_JZ);
        RMB_OPCODE_NAME(COMPLEX_ITER_SUMSQ_JZ);
        RMB_OPCODE_NAME(GRAY_PSET_MUL_INT);
        RMB_OPCODE_NAME(GRAY_PSET_INT_STACK);
        RMB_OPCODE_NAME(RGB_PSET_MINMUL);
        RMB_OPCODE_NAME(FN0_NUM);
        RMB_OPCODE_NAME(FN1_NUM);
        RMB_OPCODE_NAME(FN2_NUM);
        RMB_OPCODE_NAME(FN3_NUM);
        RMB_OPCODE_NAME(STORE_CONST_NUM);
        RMB_OPCODE_NAME(ADD_VC_PUSH);
        RMB_OPCODE_NAME(SUB_VC_PUSH);
        RMB_OPCODE_NAME(DIV_VC_PUSH);
        RMB_OPCODE_NAME(IDIV_NUM);
        RMB_OPCODE_NAME(SHL_NUM);
        RMB_OPCODE_NAME(SHR_NUM);
        RMB_OPCODE_NAME(BXOR_NUM);
        RMB_OPCODE_NAME(HALT);
        RMB_OPCODE_NAME(PUSH_TYPED);RMB_OPCODE_NAME(LOAD_TYPED);RMB_OPCODE_NAME(STORE_TYPED);
        RMB_OPCODE_NAME(PRINT_FORMAT);RMB_OPCODE_NAME(REDIM_ARR);RMB_OPCODE_NAME(ERASE_ARR);RMB_OPCODE_NAME(ARRAY_BOUND);
        RMB_OPCODE_NAME(FILE_OPEN);RMB_OPCODE_NAME(FILE_CLOSE);RMB_OPCODE_NAME(FILE_PRINT);RMB_OPCODE_NAME(FILE_INPUT);
        RMB_OPCODE_NAME(FILE_LINE_INPUT);RMB_OPCODE_NAME(FILE_EOF);RMB_OPCODE_NAME(SNAPSHOT_STR);
        RMB_OPCODE_NAME(NUMERIC_BINARY);RMB_OPCODE_NAME(NUMERIC_UNARY);RMB_OPCODE_NAME(CALL_TYPED);
        RMB_OPCODE_NAME(FOR_TYPED_INIT);RMB_OPCODE_NAME(FOR_TYPED_CHECK);RMB_OPCODE_NAME(FOR_TYPED_INCR);RMB_OPCODE_NAME(INPUT_TYPED);
    }
#undef RMB_OPCODE_NAME
    return "?";
}

struct ProfileOpTimer {
    std::uint64_t* accumulator = nullptr;
    std::uint64_t start_us = 0;

    explicit ProfileOpTimer(std::uint64_t* target)
        : accumulator(target),
          start_us(target ? time_us_64() : 0) {}

    ~ProfileOpTimer() {
        if (accumulator) {
            *accumulator += time_us_64() - start_us;
        }
    }
};

struct ProfileRunTimer {
    VmProfileReport* report = nullptr;
    const std::uint32_t* logical_ops = nullptr;
    std::uint64_t start_us = 0;

    ProfileRunTimer(
        VmProfileReport* target,
        const std::uint32_t* logical
    ) : report(target),
        logical_ops(logical),
        start_us(target ? time_us_64() : 0) {}

    ~ProfileRunTimer() {
        if (!report) return;
        report->wall_us = time_us_64() - start_us;
        report->logical_ops = logical_ops ? *logical_ops : 0;
        report->valid = true;
    }
};

} // namespace

VM::~VM(){close_direct_files();release_direct_state();}
void VM::close_direct_files(){delete direct_files_;direct_files_=nullptr;}
VmResult VM::run(const CompiledProgram& program) {
    close_direct_files();
    engine_report_=EngineReport{};
    native::Code code;
    native::Code* active_native=nullptr;
    if(requested_engine_==ExecutionEngine::Native) {
        const auto started=time_us_64();
        engine_report_.fallback=profile_mode_!=VmProfileMode::Off?"PROFILE requires VM":code.prepare(program);
#if defined(__ARM_ARCH_8M_MAIN__) && defined(__thumb__)
        if(!engine_report_.fallback) {
            active_native=&code;
            engine_report_.code_bytes=static_cast<std::uint32_t>(code.bytes());
            engine_report_.compiled_ops=static_cast<std::uint32_t>(code.compiled_ops());
            engine_report_.partial=code.partial();
        }
#else
#ifdef RMB_NATIVE_TRACE_TEST
        if(!engine_report_.fallback&&native::test_helpers_enabled) {
            active_native=&code;
            engine_report_.code_bytes=std::uint32_t(code.bytes());
            engine_report_.compiled_ops=std::uint32_t(code.compiled_ops());
            engine_report_.partial=code.partial();
        } else
#endif
        if(!engine_report_.fallback)engine_report_.fallback="Native requires ARM target";
#endif
        if(engine_report_.fallback)code.clear();
        engine_report_.compile_us=time_us_64()-started;
    }
    bool user_runtime=program.function_count!=0;
#ifdef RMB_OPTIMIZER_TEST
    user_runtime=user_runtime||vm_test_generic;
#endif
    const auto started=time_us_64();
    const auto result=user_runtime?run_impl<true>(program,false,active_native):run_impl<false>(program,false,active_native);
    engine_report_.execute_us=time_us_64()-started;
    if(engine_report_.native_ops||engine_report_.helper_ops)
        engine_report_.actual=ExecutionEngine::Native;
    else if(active_native)
        engine_report_.fallback=engine_report_.reclaimed?"Native SRAM reclaimed":"no Native instructions executed";
    return result;
}

VmResult VM::run_direct(const CompiledProgram& program) {
    return program.function_count?run_impl<true>(program,true):run_impl<false>(program,true);
}

void VM::release_direct_state() {
    if (direct_state_psram_)
        psram::release(psram::Client::DirectState);
    direct_state_psram_ = false;
    direct_state_psram_base_ = 0;
    direct_state_psram_bytes_ = 0;
    std::free(direct_state_sram_);
    direct_state_sram_ = nullptr;
    direct_state_valid_ = false;
}

void VM::clear_direct_state() {
    close_direct_files();
    release_direct_state();
}

std::uint32_t VM::direct_state_bytes() const {
    if (!direct_state_valid_) return 0;
    return direct_state_psram_
        ? direct_state_psram_bytes_
        : static_cast<std::uint32_t>(
              sizeof(DirectScalar) * kMaxSymbols);
}

bool VM::direct_state_in_psram() const {
    return direct_state_valid_ && direct_state_psram_;
}

bool VM::load_direct_state(DirectScalar* state) {
    if (!state) return false;
    const std::size_t bytes = sizeof(DirectScalar) * kMaxSymbols;
    std::memset(state, 0, bytes);
    if (!direct_state_valid_) return true;

    if (direct_state_psram_) {
        return psram::read(
            direct_state_psram_base_,
            state,
            bytes);
    }

    if (!direct_state_sram_) return false;
    std::memcpy(state, direct_state_sram_, bytes);
    return true;
}

bool VM::store_direct_state(const DirectScalar* state) {
    if (!state) return false;
    const std::size_t bytes = sizeof(DirectScalar) * kMaxSymbols;

    if (direct_state_psram_) {
        if (psram::write(direct_state_psram_base_, state, bytes)) {
            direct_state_valid_ = true;
            return true;
        }
        psram::release(psram::Client::DirectState);
        direct_state_psram_ = false;
        direct_state_psram_base_ = 0;
        direct_state_psram_bytes_ = 0;
    }

    if (!direct_state_sram_ && psram::init()) {
        std::uint32_t base = 0;
        std::uint32_t allocated = 0;
        if (psram::claim(
                psram::Client::DirectState,
                static_cast<std::uint32_t>(bytes),
                base,
                allocated) &&
            allocated >= bytes) {
            if (psram::write(base, state, bytes)) {
                direct_state_psram_ = true;
                direct_state_psram_base_ = base;
                direct_state_psram_bytes_ = allocated;
                direct_state_valid_ = true;
                return true;
            }
            psram::release(psram::Client::DirectState);
        }
    }

    if (!direct_state_sram_) {
        direct_state_sram_ = static_cast<DirectScalar*>(
            std::malloc(bytes));
        if (!direct_state_sram_) return false;
    }
    std::memcpy(direct_state_sram_, state, bytes);
    direct_state_valid_ = true;
    return true;
}

void VM::set_profile_mode(VmProfileMode mode) {
    profile_mode_ = mode;
}

VmProfileMode VM::profile_mode() const {
    return profile_mode_;
}

void VM::reset_profile() {
    profile_ = VmProfileReport{};
}

const VmProfileReport& VM::profile_report() const {
    return profile_;
}

void VM::print_profile_report() const {
    if (!profile_.valid) {
        platform::put_string("[PROFILE] NO DATA\r\n");
        return;
    }

    char line[128] = {};

    const char* mode = profile_.timed ? "TIME" : "COUNT";
    const unsigned long long wall_ms =
        static_cast<unsigned long long>(profile_.wall_us / 1000u);
    const unsigned long wall_us =
        static_cast<unsigned long>(profile_.wall_us % 1000u);

    std::snprintf(
        line,
        sizeof(line),
        "[PROFILE] %s  VM=%llu.%03lums  %s\r\n",
        mode,
        wall_ms,
        wall_us,
        profile_.run_ok ? "OK" : "ERROR/BREAK"
    );
    platform::put_string(line);

    const std::uint64_t fusion_x100 =
        profile_.dispatches > 0
            ? (static_cast<std::uint64_t>(profile_.logical_ops) * 100u) /
                  profile_.dispatches
            : 0;

    std::snprintf(
        line,
        sizeof(line),
        "DISPATCH=%lu  IL-EQUIV=%lu  FUSION=%llu.%02llux\r\n",
        static_cast<unsigned long>(profile_.dispatches),
        static_cast<unsigned long>(profile_.logical_ops),
        static_cast<unsigned long long>(fusion_x100 / 100u),
        static_cast<unsigned long long>(fusion_x100 % 100u)
    );
    platform::put_string(line);

    std::snprintf(
        line,
        sizeof(line),
        "MAX STACK=%u  MAX FOR=%u\r\n",
        static_cast<unsigned>(profile_.max_stack),
        static_cast<unsigned>(profile_.max_for_depth)
    );
    platform::put_string(line);

    constexpr int kTop = 20;
    int top[kTop] = {};
    for (int& item : top) item = -1;

    auto metric = [&](std::size_t index) -> std::uint64_t {
        return profile_.timed
            ? profile_.op_time_us[index]
            : static_cast<std::uint64_t>(profile_.op_count[index]);
    };

    for (std::size_t i = 0; i < kVmProfileOpcodeSlots; ++i) {
        if (profile_.op_count[i] == 0) continue;

        const std::uint64_t value = metric(i);
        int insert_at = -1;

        for (int j = 0; j < kTop; ++j) {
            if (top[j] < 0 ||
                value > metric(static_cast<std::size_t>(top[j]))) {
                insert_at = j;
                break;
            }
        }

        if (insert_at < 0) continue;

        for (int j = kTop - 1; j > insert_at; --j) {
            top[j] = top[j - 1];
        }
        top[insert_at] = static_cast<int>(i);
    }

    platform::put_string(
        profile_.timed
            ? "OPCODE                 COUNT    SHARE    TIME      SHARE\r\n"
            : "OPCODE                 COUNT    SHARE\r\n"
    );

    for (int rank = 0; rank < kTop; ++rank) {
        const int index = top[rank];
        if (index < 0) break;

        const std::uint32_t count =
            profile_.op_count[static_cast<std::size_t>(index)];
        const std::uint64_t count_pct10 =
            profile_.dispatches > 0
                ? (static_cast<std::uint64_t>(count) * 1000u) /
                      profile_.dispatches
                : 0;

        if (profile_.timed) {
            const std::uint64_t time =
                profile_.op_time_us[static_cast<std::size_t>(index)];
            const std::uint64_t time_pct10 =
                profile_.wall_us > 0
                    ? (time * 1000u) / profile_.wall_us
                    : 0;

            std::snprintf(
                line,
                sizeof(line),
                "%-21.21s %8lu %3llu.%1llu%% %6llu.%03llums %3llu.%1llu%%\r\n",
                opcode_name(static_cast<OpCode>(index)),
                static_cast<unsigned long>(count),
                static_cast<unsigned long long>(count_pct10 / 10u),
                static_cast<unsigned long long>(count_pct10 % 10u),
                static_cast<unsigned long long>(time / 1000u),
                static_cast<unsigned long long>(time % 1000u),
                static_cast<unsigned long long>(time_pct10 / 10u),
                static_cast<unsigned long long>(time_pct10 % 10u)
            );
        } else {
            std::snprintf(
                line,
                sizeof(line),
                "%-21.21s %8lu %3llu.%1llu%%\r\n",
                opcode_name(static_cast<OpCode>(index)),
                static_cast<unsigned long>(count),
                static_cast<unsigned long long>(count_pct10 / 10u),
                static_cast<unsigned long long>(count_pct10 % 10u)
            );
        }

        platform::put_string(line);
    }
}

void VM::restore_direct_scalars(
    const CompiledProgram& program,
    const DirectScalar* state
) {
    if (!state) return;
    for (std::size_t i = 0; i < program.symbol_count; ++i) {
        const Symbol& sym = program.symbols[i];

        for (std::size_t j = 0; j < kMaxSymbols; ++j) {
            const DirectScalar& saved = state[j];
            if (!saved.used) continue;
            if (saved.type != sym.type) continue;
            if (std::strcmp(saved.name, sym.name) != 0) continue;

            if (sym.is_string) {
                std::strncpy(strings_[i], saved.string, kRuntimeStringLength - 1);
                strings_[i][kRuntimeStringLength - 1] = '\0';
            } else if(sym.type==ValueType::Double) {
                doubles_[i]=saved.double_number;
            } else if(sym.type==ValueType::Integer) {
                integers_[i]=saved.integer;
            } else {
                numbers_[i] = saved.number;
            }
            break;
        }
    }
}

void VM::save_direct_scalars(
    const CompiledProgram& program,
    DirectScalar* state
) {
    if (!state) return;
    for (std::size_t i = 0; i < program.symbol_count; ++i) {
        const Symbol& sym = program.symbols[i];
        DirectScalar* exact = nullptr;
        DirectScalar* free_slot = nullptr;

        for (std::size_t j = 0; j < kMaxSymbols; ++j) {
            DirectScalar& saved = state[j];

            if (!saved.used && !free_slot) {
                free_slot = &saved;
            }

            if (saved.used &&
                saved.type == sym.type &&
                std::strcmp(saved.name, sym.name) == 0) {
                exact = &saved;
                break;
            }
        }

        DirectScalar* target = exact ? exact : free_slot;
        if (!target) continue;

        target->used = true;
        target->is_string = sym.is_string;target->type=sym.type;
        std::strncpy(target->name, sym.name, kSymbolNameLength - 1);
        target->name[kSymbolNameLength - 1] = '\0';

        if (sym.is_string) {
            std::strncpy(target->string, strings_[i], kRuntimeStringLength - 1);
            target->string[kRuntimeStringLength - 1] = '\0';
        } else if(sym.type==ValueType::Double) {
            target->double_number=doubles_[i];
        } else if(sym.type==ValueType::Integer) {
            target->integer=integers_[i];
        } else {
            target->number = numbers_[i];
        }
    }
}

template<bool UserFunctions>
VmResult VM::run_impl(
    const CompiledProgram& program,
    bool direct_mode,
    native::Code* native_code
) {
    platform::ProgramExecutionLease execution_lease;
    runtime_screen::Lease screen_lease;
    UserCallRuntime calls;
    // Reclaim only after generated code has returned. Retry the failed
    // allocation at its call site, with RUN state and I/O ownership intact.
    auto reclaim_native=[&]() {
        if(!native_code||!native_code->bytes())return false;
        native_code->clear();engine_report_.reclaimed=true;
        return true;
    };
    auto allocate=[&](auto acquire) {
        auto* ptr=acquire();
        return !ptr&&reclaim_native()?acquire():ptr;
    };
    std::unique_ptr<BasicDataFiles> run_files;
    std::unique_ptr<char[]> file_record;
    const char* file_cursor=nullptr;
    auto file_access=[&]()->BasicDataFiles* {
        if(direct_mode) {
            if(!direct_files_)direct_files_=new(std::nothrow) BasicDataFiles;
            return direct_files_;
        }
        if(!run_files)run_files.reset(allocate([]{return new(std::nothrow) BasicDataFiles;}));
        return run_files.get();
    };
    auto file_buffer=[&]()->char* {
        if(!file_record)file_record.reset(allocate([]{return new(std::nothrow) char[2064];}));
        return file_record.get();
    };
    // Public IL can be mutated by tests. Revalidate this immutable borrow once
    // per RUN instead of keeping a stale/serialized trust bit in the program.
    bool local_il_verified=false;
    if constexpr(UserFunctions) {
        local_il_verified=validate_compiled_program(program);
#ifdef RMB_OPTIMIZER_TEST
        if(vm_test_unverified)local_il_verified=false;
#endif
    }

    auto runtime_error=[&](const CompiledProgram& source,std::int32_t pc,const char* message) {
        auto result=make_error(source,pc,message);

        result.call_depth=UserFunctions?static_cast<std::uint16_t>(calls.depth):0;
        if constexpr(UserFunctions) if(calls.top) {
            std::strcpy(result.function_name,source.functions[calls.top->function_id].name);
            for(std::size_t i=0;i<source.source_row_count;++i) {
                if(source.source_rows[i].pc>calls.top->call_pc)break;
                result.call_source_row=source.source_rows[i].row;
            }
            const auto* frame = calls.top;
            while (frame && result.trace_count < VmResult::kTraceCapacity) {
                auto& site = result.trace[result.trace_count++];
                if (frame->function_id >= 0 &&
                    static_cast<std::size_t>(frame->function_id) < source.function_count)
                    std::snprintf(site.name, sizeof(site.name), "%s", source.functions[frame->function_id].name);
                for (std::size_t i=0; i<source.source_row_count; ++i) {
                    if (source.source_rows[i].pc > frame->call_pc) break;
                    site.caller_row = source.source_rows[i].row;
                }
                frame = frame->previous;
            }
            result.trace_truncated = frame != nullptr;
        }
        return result;
    };
    // Discard runtime-only keys left by a previous RUN. This does not drain
    // the hardware/serial source, so a key pressed after RUN starts is kept.
    platform::reset_runtime_input();
    std::memset(numbers_, 0, sizeof(numbers_));
    std::memset(strings_, 0, sizeof(strings_));
    RuntimeArrays::RunLease array_lease(arrays_);

    std::unique_ptr<double,decltype(&std::free)> double_scalars(nullptr,&std::free);
    std::unique_ptr<std::int32_t,decltype(&std::free)> integer_scalars(nullptr,&std::free);
    // Reset borrowed pointers before their owned RUN allocations are freed.
    struct NumericLease { double*& d;std::int32_t*& i;~NumericLease(){d=nullptr;i=nullptr;} } lease{doubles_,integers_};
    for(std::size_t i=0;i<program.symbol_count;++i) {
        if(program.symbols[i].type==ValueType::Double&&!double_scalars) {
            double_scalars.reset(static_cast<double*>(allocate([]{return std::calloc(kMaxSymbols,sizeof(double));})));
            if(!double_scalars)return runtime_error(program,0,"OUT OF MEMORY");
        }
        if(program.symbols[i].type==ValueType::Integer&&!integer_scalars) {
            integer_scalars.reset(static_cast<std::int32_t*>(allocate([]{return std::calloc(kMaxSymbols,sizeof(std::int32_t));})));
            if(!integer_scalars)return runtime_error(program,0,"OUT OF MEMORY");
        }
    }
    doubles_=double_scalars.get();integers_=integer_scalars.get();

    std::unique_ptr<DirectScalar, decltype(&std::free)> direct_state(
        nullptr, &std::free);
    if (direct_mode && program.symbol_count != 0) {
        direct_state.reset(static_cast<DirectScalar*>(
            std::calloc(kMaxSymbols, sizeof(DirectScalar))));
        if (!direct_state)
            return runtime_error(program, 0, "OUT OF MEMORY");
        if (!load_direct_state(direct_state.get()))
            return runtime_error(program, 0, "DIRECT STATE READ ERROR");
        restore_direct_scalars(program, direct_state.get());
    }

    std::unique_ptr<double,decltype(&std::free)> double_stack(nullptr,&std::free);
    std::unique_ptr<TypedForState,decltype(&std::free)> typed_for(nullptr,&std::free);
    BasicFileValues file_values;
    Value stack[kStackSize] = {};
    std::size_t sp = 0;
    // RUN-local scalar facts; writes invalidate them. Value retains its 8-byte
    // firmware layout, and repeated ASCII functions do not rescan a variable.
    std::uint8_t string_class[kMaxSymbols] = {};
    auto string_non_ascii = [&](const char* text,std::size_t bytes) {
        const auto offset=reinterpret_cast<std::uintptr_t>(text)-reinterpret_cast<std::uintptr_t>(strings_);
        if(offset<sizeof(strings_)&&offset%kRuntimeStringLength==0) {
            auto& kind=string_class[offset/kRuntimeStringLength];
            if(!kind)kind=utf8::has_non_ascii(text,bytes)?2:1;
            return kind==2;
        }
        return utf8::has_non_ascii(text,bytes);
    };

    std::int32_t return_stack[kReturnStackSize] = {};
    std::size_t return_sp = 0;

    ForFrame for_stack[kForStackSize] = {};
    std::size_t for_sp = 0;
    std::size_t data_index = 0; // RUN-local: never serialized or retained after error/BREAK

    RuntimeErrorContext error_context;
    struct TryHandler { int catch_pc=0,end_pc=0;std::size_t call_depth=0,sp=0,for_sp=0,return_sp=0;bool caught=false; };
    std::unique_ptr<TryHandler[]> try_handlers;
    std::size_t try_depth=0;
    std::int32_t statement_pc=0,statement_next=0;
    std::size_t statement_sp=0,statement_for=0,statement_return=0;
    VmResult pending_error;

    char scratch[kScratchCount][kScratchSize] = {};
    std::size_t scratch_index = 0;

    auto scratch_buffer = [&]() -> char* {
        char* result = scratch[scratch_index++ % kScratchCount];
        result[0] = '\0';
        return result;
    };

    auto push = [&](const Value& value) -> bool {
        if (sp >= kStackSize) return false;
        Value owned=value;
        if(value.type==ValueType::Double&&!value.is_string) {
            if(!double_stack)double_stack.reset(static_cast<double*>(allocate([]{return std::calloc(kStackSize,sizeof(double));})));
            if(!double_stack)return false;
            double_stack.get()[sp]=*value.double_number;owned.double_number=double_stack.get()+sp;
        }
        stack[sp++] = owned;
        return true;
    };
    // Single-producing opcodes already prove the type. Keep their tiny push
    // independent of the cold Double allocation/copy path and easy to inline.
    auto push_single=[&](BasicNumber n)->bool {
        if(sp>=kStackSize)return false;
        stack[sp++]=Value::num(n);return true;
    };
    auto push_numeric=[&](const NumericValue& n) {
        return n.type==ValueType::Double?push(Value::db(&n.real)):
            n.type==ValueType::Integer?push(Value::in(n.integer)):push_single(n.single);
    };
    auto push_error=[&]() { return sp>=kStackSize?"STACK OVERFLOW":"OUT OF MEMORY"; };

    auto pop = [&](Value& value) -> bool {
        if (sp == 0) return false;
        value = stack[--sp];
        return true;
    };

    auto value_text = [&](const Value& value, char* buffer, std::size_t size) -> const char* {
        if (value.is_string) return value.string ? value.string : "";
        format_number(value, buffer, size);
        return buffer;
    };

    auto truth = [&](bool value) -> Value {
        return Value::num(value ? -1.0 : 0.0);
    };

    auto next_random = [&]() -> std::uint32_t {
        std::uint32_t x = random_state_;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        random_state_ = x ? x : 0x4d595df4u;
        return random_state_;
    };

    auto random_unit = [&]() -> BasicNumber {
        return static_cast<BasicNumber>(next_random()) /
               static_cast<BasicNumber>(0xffffffffu);
    };

    auto push_string = [&](const char* text) -> bool {
        return push(Value::str(text));
    };

    auto require_number = [&](const Value& value, BasicNumber& number) -> bool {
        if (value.is_string) return false;
        number = value.single();
        return true;
    };

    auto typed_address=[&](const Op& op,ValueType type)->void* {
        if(type!=ValueType::Double&&type!=ValueType::Integer)return nullptr;
        if(op.a<0)return nullptr;
        if(op.s) {
            if(!UserFunctions||!calls.top)return nullptr;
            const auto& fn=*calls.top->function;
            if(static_cast<std::size_t>(op.a)>=fn.slots(type))return nullptr;
            if(type==ValueType::Double)return calls.top->doubles(fn)+op.a;
            return calls.top->integers(fn)+op.a;
        }
        if(static_cast<std::size_t>(op.a)>=program.symbol_count||program.symbols[op.a].type!=type)return nullptr;
        if(type==ValueType::Double)return doubles_?doubles_+op.a:nullptr;
        return integers_?integers_+op.a:nullptr;
    };
    auto read_typed=[&](void* address,ValueType type) {
        return type==ValueType::Double?NumericValue::db(*static_cast<double*>(address)):
               NumericValue::in(*static_cast<std::int32_t*>(address));
    };
    auto write_typed=[&](void* address,ValueType type,const NumericValue& source)->const char* {
        NumericValue target;
        if(auto error=convert_numeric(source,type,target))return error;
        if(type==ValueType::Double)*static_cast<double*>(address)=target.real;
        else *static_cast<std::int32_t*>(address)=target.integer;
        return nullptr;
    };

    int virtual_screen_width = 320;
    int virtual_screen_height = 320;
    int viewport_x = 0;
    int viewport_y = 0;
    int viewport_width = 320;
    int viewport_height = 320;
    BasicNumber viewport_scale_x = 1.0;
    BasicNumber viewport_scale_y = 1.0;
    bool viewport_identity = true;

    auto configure_virtual_screen = [&](int w, int h) {
        if (w <= 0) w = 320;
        if (h <= 0) h = 320;

        virtual_screen_width = w;
        virtual_screen_height = h;

        const BasicNumber sx = 320.0 / static_cast<BasicNumber>(w);
        const BasicNumber sy = 320.0 / static_cast<BasicNumber>(h);
        const BasicNumber scale = sx < sy ? sx : sy;

        viewport_width =
            static_cast<int>(std::round(static_cast<BasicNumber>(w) * scale));
        viewport_height =
            static_cast<int>(std::round(static_cast<BasicNumber>(h) * scale));

        if (viewport_width < 1) viewport_width = 1;
        if (viewport_height < 1) viewport_height = 1;
        if (viewport_width > 320) viewport_width = 320;
        if (viewport_height > 320) viewport_height = 320;

        viewport_x = (320 - viewport_width) / 2;
        viewport_y = (320 - viewport_height) / 2;

        viewport_scale_x =
            (virtual_screen_width > 1 && viewport_width > 1)
                ? static_cast<BasicNumber>(viewport_width - 1) /
                      static_cast<BasicNumber>(virtual_screen_width - 1)
                : 0.0;
        viewport_scale_y =
            (virtual_screen_height > 1 && viewport_height > 1)
                ? static_cast<BasicNumber>(viewport_height - 1) /
                      static_cast<BasicNumber>(virtual_screen_height - 1)
                : 0.0;

        viewport_identity =
            viewport_x == 0 && viewport_y == 0 &&
            virtual_screen_width == 320 &&
            virtual_screen_height == 320 &&
            viewport_width == 320 &&
            viewport_height == 320;
    };

    auto map_graphics_x = [&](BasicNumber x) -> int {
        if (virtual_screen_width <= 1 || viewport_width <= 1)
            return viewport_x;
        if (viewport_identity)
            return static_cast<int>(std::round(x));

        return viewport_x +
               static_cast<int>(std::round(x * viewport_scale_x));
    };

    auto map_graphics_y = [&](BasicNumber y) -> int {
        if (virtual_screen_height <= 1 || viewport_height <= 1)
            return viewport_y;
        if (viewport_identity)
            return static_cast<int>(std::round(y));

        return viewport_y +
               static_cast<int>(std::round(y * viewport_scale_y));
    };

    auto map_graphics_radius = [&](BasicNumber radius) -> int {
        BasicNumber sx = 1.0;
        BasicNumber sy = 1.0;

        if (virtual_screen_width > 1 && viewport_width > 1) {
            sx = viewport_scale_x;
        }
        if (virtual_screen_height > 1 && viewport_height > 1) {
            sy = viewport_scale_y;
        }

        const BasicNumber scale = sx < sy ? sx : sy;
        int result = static_cast<int>(std::round(std::fabs(radius) * scale));
        if (result < 0) result = 0;
        return result;
    };

    std::int32_t pc = 0;
    std::uint32_t dispatch_count = 0;
    std::uint32_t next_break_dispatch = 0;
    struct NativeAccounting {
        EngineReport* report;
        const std::uint32_t& dispatch;
        std::uint32_t checkpoint=0, attempted=0;
        void flush() {
            if(report)report->vm_ops+=std::uint32_t(dispatch-checkpoint)-attempted;
            checkpoint=dispatch;attempted=0;
        }
        ~NativeAccounting(){flush();}
    } native_accounting{native_code?&engine_report_:nullptr,dispatch_count};

    const bool profile_run =
        !direct_mode && profile_mode_ != VmProfileMode::Off;

    if (profile_run) {
        reset_profile();
        profile_.timed = profile_mode_ == VmProfileMode::Timed;
    }

    ProfileRunTimer profile_run_timer(
        profile_run ? &profile_ : nullptr,
        &dispatch_count
    );

#define VM_ERROR(source, location, cause) do { pending_error=runtime_error(source,location,cause); goto handle_runtime_error; } while(false)
    while (pc >= 0 && static_cast<std::size_t>(pc) < program.code_count) {
#ifdef RMB_NATIVE_TRACE_TEST
        {
            native::TraceCell observed[kStackSize];
            for(std::size_t i=0;i<sp;++i) {
                observed[i].string=stack[i].is_string;
                if(!observed[i].string)observed[i].number=stack[i].numeric();
            }
            native::trace_test(pc,observed,sp,numbers_,integers_,
                calls.top?calls.top->numbers():nullptr,
                calls.top?calls.top->function->numeric_local_count:0,
                calls.top?calls.top->integers(*calls.top->function):nullptr,
                calls.top?calls.top->function->integer_local_count:0,arrays_);
        }
#endif
        // A modulo deadline also works when the counter wraps or a fused
        // opcode accounts for several logical operations at once.
        // The platform still throttles the 10 kHz I2C keyboard to 200 ms.
        const bool break_due=std::uint32_t(dispatch_count-next_break_dispatch)<0x80000000u;
        if (break_due &&
            platform::break_requested()) {
            if(direct_mode)close_direct_files();
            return runtime_error(program,pc,"BREAK");
        }
        if (break_due) {
            native_accounting.flush();
            next_break_dispatch = dispatch_count + kBreakDispatchInterval;
        }
#if (defined(__ARM_ARCH_8M_MAIN__) && defined(__thumb__)) || defined(RMB_NATIVE_BRIDGE_TEST)
#if defined(__ARM_ARCH_8M_MAIN__) && defined(__thumb__)
        static_assert(sizeof(Value)==8 && offsetof(Value,integer)==4 && offsetof(Value,type)==1);
        static_assert(sizeof(RuntimeArrays::Array)==16 && offsetof(RuntimeArrays::Array,data)==12);
#endif
#ifdef RMB_NATIVE_TRACE_TEST
        if(native::test_helpers_enabled&&native_code&&native_code->has(pc)) {
            const NativeContext context{program,double_stack.get(),doubles_,calls.top,
                for_stack,typed_for.get(),for_sp,arrays_};
            auto* top=stack+sp;
            auto next=std::uint32_t(pc+1);
            const bool completed=execute_native_helper(context,pc,stack,top,stack+kStackSize,
                integers_,calls.top?calls.top->integers(*calls.top->function):nullptr,next);
            native::trace_helper(completed);
            if(completed) {
                sp=top-stack;pc=std::int32_t(next);
                ++dispatch_count;++native_accounting.attempted;++engine_report_.helper_ops;
                continue;
            }
        }
#else
        if(native_code && native_code->has(pc)) {
            const auto budget=next_break_dispatch-dispatch_count;
            const NativeContext context{program,double_stack.get(),doubles_,calls.top,
                for_stack,typed_for.get(),for_sp,arrays_};
            native::Frame frame{
                std::uint32_t(reinterpret_cast<std::uintptr_t>(stack+sp)),
                std::uint32_t(reinterpret_cast<std::uintptr_t>(integers_)),
                std::uint32_t(reinterpret_cast<std::uintptr_t>(&arrays_[0])),
                std::uint32_t(reinterpret_cast<std::uintptr_t>(stack)),
                std::uint32_t(reinterpret_cast<std::uintptr_t>(stack+kStackSize)),budget,0,
                std::uint32_t(reinterpret_cast<std::uintptr_t>(numbers_)),
                std::uint32_t(reinterpret_cast<std::uintptr_t>(UserFunctions&&calls.top?calls.top->numbers():nullptr)),
                std::uint32_t(reinterpret_cast<std::uintptr_t>(&native_helper)),
                std::uint32_t(reinterpret_cast<std::uintptr_t>(&context)),0,0,
                std::uint32_t(reinterpret_cast<std::uintptr_t>(UserFunctions&&calls.top?
                    calls.top->integers(*calls.top->function):nullptr)),0,0};
            pc=native_code->execute(frame,pc);
            sp=(frame.top-reinterpret_cast<std::uintptr_t>(stack))/sizeof(Value);
            const auto attempted=budget-frame.budget;
            dispatch_count+=attempted;
            native_accounting.attempted+=attempted;
            const bool valid_pc=pc>=0&&std::size_t(pc)<program.code_count;
            const auto failed=frame.runtime==unsigned(native::Exit::Guard)&&valid_pc?
                (program.code[pc].code==OpCode::LOCAL_NUM_FUSED?program.code[pc].s:1u):0u;
            engine_report_.native_ops+=attempted-failed-frame.helper_ops;
            engine_report_.helper_ops+=frame.helper_ops;
            if(!frame.runtime)continue;
            // Runtime services own calls, string lifetimes and handlers. The
            // next entry rebuilds local pointers after RETURN or unwinding.
            if(pc<0 || std::size_t(pc)>=program.code_count)return runtime_error(program,pc,"BAD NATIVE TARGET");
        }
#endif
#else
        (void)native_code;
#endif
        ++dispatch_count;

        const std::int32_t op_pc = pc;
        const Op& op = program.code[pc++];

        const std::size_t profile_index =
            static_cast<std::size_t>(op.code);
        std::uint64_t* profile_time = nullptr;

        if (profile_run && profile_index < kVmProfileOpcodeSlots) {
            ++profile_.dispatches;
            ++profile_.op_count[profile_index];

            if (profile_.timed) {
                profile_time = &profile_.op_time_us[profile_index];
            }
        }

        ProfileOpTimer profile_op_timer(profile_time);

        switch (op.code) {
            case OpCode::ERROR_MARK:
                if(op.a<=op_pc||static_cast<std::size_t>(op.a)>program.code_count||op.b||op.s||op.flags)VM_ERROR(program,op_pc,"BAD ERROR MARK");
                statement_pc=op_pc;statement_next=op.a;
                statement_sp=sp;statement_for=for_sp;statement_return=return_sp;
                break;
            case OpCode::ERROR_ON:
                if(op.a<-1||static_cast<std::size_t>(op.a>=0?op.a:0)>=program.code_count||op.b||op.s||op.flags)VM_ERROR(program,op_pc,"BAD ERROR HANDLER");
                error_context.handler_pc=op.a;
                if(op.a<0)error_context.handling=false;
                break;
            case OpCode::ERROR_RESUME: {
                if(op.b||op.flags||op.s>1||op.a<-1||op.a>=int(program.code_count))VM_ERROR(program,op_pc,"BAD RESUME TARGET");
                if(!error_context.handling)VM_ERROR(program,op_pc,"RESUME WITHOUT ERROR");
                sp=error_context.expression_base;for_sp=error_context.for_depth;return_sp=error_context.return_depth;
                file_values.release_from(sp);file_cursor=nullptr;
                pc=op.a>=0?op.a:op.s?error_context.next_pc:error_context.resume_pc;
                error_context.handling=false;break;
            }
            case OpCode::ERROR_TRY:
                if(op.a<=op_pc||op.b<op.a||op.b>=int(program.code_count)||op.s||op.flags)VM_ERROR(program,op_pc,"BAD TRY TARGET");
                if(try_depth==16)VM_ERROR(program,op_pc,"TRY STACK OVERFLOW");
                if(!try_handlers)try_handlers.reset(allocate([]{return new(std::nothrow) TryHandler[16];}));
                if(!try_handlers)VM_ERROR(program,op_pc,"OUT OF MEMORY");
                try_handlers[try_depth++]={op.a,op.b,calls.depth,sp,for_sp,return_sp,false};break;
            case OpCode::ERROR_CATCH:
                if(!try_depth||try_handlers[try_depth-1].call_depth!=calls.depth||op.a!=try_handlers[try_depth-1].end_pc)VM_ERROR(program,op_pc,"BAD CATCH TARGET");
                pc=op.a;break;
            case OpCode::ERROR_END_TRY:
                if(!try_depth||try_handlers[try_depth-1].end_pc!=op_pc||try_handlers[try_depth-1].call_depth!=calls.depth)VM_ERROR(program,op_pc,"END TRY WITHOUT TRY");
                --try_depth;break;
            case OpCode::SCREENMODE:
                if(op.a<0||op.a>1||op.b||op.s||op.flags)VM_ERROR(program,op_pc,"BAD SCREEN MODE");
                if(!runtime_screen::set(static_cast<TextScreenMode>(op.a)))VM_ERROR(program,op_pc,"OUT OF MEMORY");
                break;
            case OpCode::PUSH_TYPED: {
                if(op.a<0||op.b||op.s)VM_ERROR(program,op_pc,"BAD NUMBER");
                NumericValue n;
                if(op.flags==static_cast<unsigned>(ValueType::Double)) {
                    if(static_cast<std::size_t>(op.a)>=program.double_count||!program.double_pool)VM_ERROR(program,op_pc,"BAD NUMBER");
                    n=NumericValue::db(program.double_pool[op.a]);
                } else if(op.flags==static_cast<unsigned>(ValueType::Integer)) {
                    if(static_cast<std::size_t>(op.a)>=program.integer_count||!program.integer_pool)VM_ERROR(program,op_pc,"BAD NUMBER");
                    n=NumericValue::in(program.integer_pool[op.a]);
                } else VM_ERROR(program,op_pc,"BAD NUMBER TYPE");
                if(!push_numeric(n))VM_ERROR(program,op_pc,push_error());
                break;
            }
            case OpCode::LOAD_TYPED:case OpCode::STORE_TYPED:case OpCode::INPUT_TYPED: {
                const auto type=static_cast<ValueType>(op.flags);
                if(op.s>1||op.b)VM_ERROR(program,op_pc,"BAD TYPED OPERAND");
                void* address=typed_address(op,type);
                if(!address)VM_ERROR(program,op_pc,"BAD TYPED VARIABLE");
                if(op.code==OpCode::LOAD_TYPED) {
                    if(!push_numeric(read_typed(address,type)))VM_ERROR(program,op_pc,push_error());
                } else {
                    NumericValue n;
                    if(op.code==OpCode::INPUT_TYPED) {
                        char input[192]={};LineEditor::read_input(input,sizeof(input),InputContext::ProgramNumber);
                        if(LineEditor::last_cancelled())VM_ERROR(program,op_pc,"BREAK");
                        char* end=nullptr;
                        const double value=std::strtod(input,&end);
                        while(end&&(*end==' '||*end=='\t'))++end;
                        if(end==input||!end||*end)VM_ERROR(program,op_pc,"REDO FROM START");
                        n=NumericValue::db(value);
                    } else {
                        Value value;if(!pop(value))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                        if(value.is_string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                        n=value.numeric();
                    }
                    if(auto error=write_typed(address,type,n))VM_ERROR(program,op_pc,error);
                }
                break;
            }
            case OpCode::NUMERIC_BINARY:case OpCode::NUMERIC_UNARY: {
                if(op.flags>1||op.s||op.b||op.a<0||op.a>static_cast<int>(OpCode::LAST))VM_ERROR(program,op_pc,"BAD NUMERIC OPERAND");
                Value a,b;NumericValue result;const char* error=nullptr;
                if(op.code==OpCode::NUMERIC_BINARY) {
                    if(!pop(b)||!pop(a))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                    if(a.is_string||b.is_string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                    error=evaluate_typed_binary(static_cast<OpCode>(op.a),a.numeric(),b.numeric(),op.flags!=0,result);
                } else {
                    if(!pop(a))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                    if(a.is_string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                    error=evaluate_typed_unary(static_cast<OpCode>(op.a),a.numeric(),op.flags!=0,result);
                }
                if(error)VM_ERROR(program,op_pc,error);
                if(!push_numeric(result))VM_ERROR(program,op_pc,push_error());
                break;
            }
            case OpCode::FOR_TYPED_INIT:case OpCode::FOR_TYPED_CHECK:case OpCode::FOR_TYPED_INCR: {
                const auto type=static_cast<ValueType>(op.flags);
                if(op.s>1)VM_ERROR(program,op_pc,"BAD FOR VARIABLE");
                void* address=typed_address(op,type);
                if(!address)VM_ERROR(program,op_pc,"BAD FOR VARIABLE");
                const auto loop_base=(UserFunctions&&calls.top)?calls.top->for_base:0;
                const int slot=op.s?-op.a-1:op.a;
                if(op.code==OpCode::FOR_TYPED_INIT) {
                    if(for_sp>=kForStackSize)VM_ERROR(program,op_pc,"FOR STACK OVERFLOW");
                    Value step,end;
                    if(!pop(step)||!pop(end))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                    if(step.is_string||end.is_string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                    NumericValue typed_step,typed_end;
                    if(auto error=convert_numeric(step.numeric(),type,typed_step))VM_ERROR(program,op_pc,error);
                    if(auto error=convert_numeric(end.numeric(),type,typed_end))VM_ERROR(program,op_pc,error);
                    if(typed_step.as_double()==0)VM_ERROR(program,op_pc,"STEP CANNOT BE ZERO");
                    if(!std::isfinite(typed_step.as_double())||!std::isfinite(typed_end.as_double())||
                       !std::isfinite(read_typed(address,type).as_double()))VM_ERROR(program,op_pc,"BAD FOR RANGE");
                    if(!typed_for) {
                        typed_for.reset(static_cast<TypedForState*>(allocate([]{return std::malloc(kForStackSize*sizeof(TypedForState));})));
                        if(!typed_for)VM_ERROR(program,op_pc,"OUT OF MEMORY");
                        for(std::size_t i=0;i<kForStackSize;++i)new(typed_for.get()+i) TypedForState{};
                    }
                    auto& frame=for_stack[for_sp];frame.slot=slot;frame.check_pc=pc;frame.body_pc=0;
                    typed_for.get()[for_sp]={typed_end,typed_step,type,op.s!=0};++for_sp;
                    break;
                }
                if(op.code==OpCode::FOR_TYPED_INCR) {
                    while(for_sp>loop_base&&for_stack[for_sp-1].slot!=slot)--for_sp;
                }
                if(for_sp<=loop_base||!typed_for)VM_ERROR(program,op_pc,"NEXT WITHOUT FOR");
                auto& frame=for_stack[for_sp-1];const auto& typed=typed_for.get()[for_sp-1];
                if(frame.slot!=slot||typed.type!=type||typed.local!=(op.s!=0))VM_ERROR(program,op_pc,"BAD FOR VARIABLE");
                if(op.code==OpCode::FOR_TYPED_CHECK) {
                    if(op.b<0||static_cast<std::size_t>(op.b)>=program.code_count)VM_ERROR(program,op_pc,"BAD FOR TARGET");
                    frame.body_pc=op.b;
                }
                const bool increment=op.code==OpCode::FOR_TYPED_INCR;
                bool cont=false;
                if(type==ValueType::Integer) {
                    if(!advance_integer_for(*static_cast<std::int32_t*>(address),typed,increment,cont))
                        VM_ERROR(program,op_pc,"INTEGER OVERFLOW");
                } else {
                    if(increment) {
                        NumericValue next;
                        if(auto error=evaluate_typed_binary(OpCode::ADD_NUM,read_typed(address,type),typed.step,type==ValueType::Double,next))VM_ERROR(program,op_pc,error);
                        if(auto error=write_typed(address,type,next))VM_ERROR(program,op_pc,error);
                    }
                    const auto current=read_typed(address,type).as_double();
                    cont=typed.step.as_double()>0?current<=typed.end.as_double():current>=typed.end.as_double();
                }
                if(cont)pc=frame.body_pc;else --for_sp;
                break;
            }
            case OpCode::CALL_USER: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"BAD USER FUNCTION"); } else {
                    if(op.a<0||static_cast<std::size_t>(op.a)>=program.function_count)
                        VM_ERROR(program,op_pc,"BAD USER FUNCTION");
                    if(calls.depth>=kMaxFunctionCallDepth)
                        VM_ERROR(program,op_pc,"FUNCTION CALL DEPTH");
                    const auto& fn=program.functions[op.a];
                    // Unverified/corrupt metadata must not size an unsafe allocation.
                    if(!local_il_verified&&(fn.local_count>kMaxFunctionLocals||fn.parameter_count>kMaxFunctionParameters||
                       fn.parameter_count>fn.local_count||fn.numeric_local_count+fn.double_local_count+fn.integer_local_count+fn.string_local_count!=fn.local_count||
                       (fn.local_count&&!fn.locals)||!std::memchr(fn.name,0,sizeof(fn.name))))
                        VM_ERROR(program,op_pc,"BAD USER FUNCTION");
                    if(op.b!=fn.parameter_count||sp<fn.parameter_count)
                        VM_ERROR(program,op_pc,"FUNCTION ARGUMENT COUNT");
                    const std::size_t base=sp-fn.parameter_count;
                    const std::size_t bytes=sizeof(UserCallFrame)+fn.frame_bytes();
                    void* frame_storage=allocate([&]{return std::calloc(1,bytes);});
                    if(!frame_storage)VM_ERROR(program,op_pc,"OUT OF MEMORY");
                    auto* frame=new(frame_storage) UserCallFrame{};
                    frame->previous=calls.top;frame->function=&fn;frame->return_pc=pc;frame->function_id=op.a;
                    frame->call_pc=op_pc;frame->expression_base=base;frame->for_base=for_sp;
                    frame->return_base=return_sp;frame->allocated_bytes=bytes;
                    for(std::size_t i=0;i<fn.parameter_count;++i) {
                        const auto& local=fn.locals[i];const auto& value=stack[base+i];
                        if(!local_il_verified&&local.slot>=fn.slots(local.symbol.type)) {
                            std::free(frame);VM_ERROR(program,op_pc,"BAD LOCAL SLOT");
                        }
                        if(value.is_string!=local.symbol.is_string) {
                            std::free(frame);VM_ERROR(program,op_pc,"FUNCTION ARGUMENT TYPE MISMATCH");
                        }
                        if(local.symbol.is_string)
                            utf8::copy(frame->strings(fn)+local.slot*kRuntimeStringLength,kRuntimeStringLength,value.string?value.string:"");
                        else if(local.symbol.type==ValueType::Single)frame->numbers()[local.slot]=value.single();
                        else {
                            NumericValue converted;
                            if(auto error=convert_numeric(value.numeric(),local.symbol.type,converted)) {
                                std::free(frame);VM_ERROR(program,op_pc,error);
                            }
                            if(local.symbol.type==ValueType::Double)frame->doubles(fn)[local.slot]=converted.real;
                            else frame->integers(fn)[local.slot]=converted.integer;
                        }
                    }
                    calls.top=frame;++calls.depth;sp=base;pc=fn.entry_pc;
                    break;
                }
            }
            case OpCode::RETURN_USER: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"RETURN OUTSIDE FUNCTION"); } else {
                    if(!calls.top)VM_ERROR(program,op_pc,"RETURN OUTSIDE FUNCTION");
                    auto* frame=calls.top;const auto& fn=*frame->function;
                    if(sp<=frame->expression_base)VM_ERROR(program,op_pc,"FUNCTION RETURN MISSING");
                    const Value value=stack[sp-1];
                    if(value.is_string!=fn.returns_string)VM_ERROR(program,op_pc,"FUNCTION RETURN TYPE MISMATCH");
                    Value result=value;NumericValue numeric_result;
                    // Single RETURN needs only assignment rounding. Avoid
                    // constructing/dispatching a generic NumericValue in the
                    // existing numeric function path; native returns retain
                    // their conversion and overflow checks below.
                    const bool single_return=!value.is_string&&fn.return_type()==ValueType::Single;
                    if(!value.is_string&&!single_return) {
                        if(auto error=convert_numeric(value.numeric(),fn.return_type(),numeric_result))VM_ERROR(program,op_pc,error);
                    }
                    if(value.is_string) {
                        char* buffer=allocate([&]{return calls.string_slot(frame->expression_base);});
                        if(!buffer)VM_ERROR(program,op_pc,"OUT OF MEMORY");
                        utf8::copy(buffer,kRuntimeStringLength,value.string?value.string:"");
                        result=Value::str(buffer);
                    }
                    pc=frame->return_pc;sp=frame->expression_base;
                    for_sp=frame->for_base;return_sp=frame->return_base;
                    while(try_depth&&try_handlers[try_depth-1].call_depth>=calls.depth)--try_depth;
                    calls.top=frame->previous;--calls.depth;std::free(frame);
                    if(!(value.is_string?push(result):single_return?push_single(value.single()):push_numeric(numeric_result)))VM_ERROR(program,op_pc,push_error());
                    break;
                }
            }
            case OpCode::FUNCTION_FALLTHROUGH:
                VM_ERROR(program,op_pc,"FUNCTION RETURN MISSING");
            case OpCode::LOCAL_GRAY_PSET_MUL_INT: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION"); } else {
                    if(!calls.top)VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION");
                    const auto& fn=*calls.top->function;
                    const bool in_verified_frame=local_il_verified&&
                        static_cast<unsigned>(op_pc-fn.entry_pc)<static_cast<unsigned>(fn.end_pc-fn.entry_pc);
                    if(!in_verified_frame&&
                       (!valid_local_gray(op,fn.numeric_local_count)||
                        static_cast<std::size_t>(op_pc)+op.s>program.code_count||
                        !valid_local_gray_span(program,op_pc,fn.numeric_local_count,fn.end_pc)))
                        VM_ERROR(program,op_pc,"BAD LOCAL GRAPHICS FUSION");
                    auto* n=calls.top->numbers();
                    const auto gray=local_operand(op,0),lhs=local_operand(op,1),rhs=local_operand(op,2),xs=local_operand(op,3);
                    // Near overflow, run the untouched tail after the original first LOAD.
                    // This preserves partial assignment, COLOR side effects and exact PCs.
                    if(sp>kStackSize-3) {
                        if(!push_single(n[lhs]))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                        break;
                    }
                    const BasicNumber value=evaluate_local_gray(n[lhs],n[rhs]);
                    n[gray]=value;
                    int g=static_cast<int>(value);
                    if(g<0)g=0;else if(g>255)g=255;
                    const auto color=(static_cast<std::uint32_t>(g)<<16)|(static_cast<std::uint32_t>(g)<<8)|static_cast<std::uint32_t>(g);
                    platform::set_graphics_color(color);
                    platform::graphics_pixel(map_graphics_x(n[xs]),map_graphics_y(n[op.b]));
                    dispatch_count+=11;pc+=11;break;
                }
            }
            case OpCode::LOCAL_NUM_FUSED: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION"); } else {
                    if(!calls.top)VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION");
                    const auto& fn=*calls.top->function;
                    // Static control edges are validated, while this cheap interval
                    // check also protects against a corrupt fused skip into another
                    // FUNCTION. Raw/test-mutated IL keeps the fully checked path.
                    const bool in_verified_frame=local_il_verified&&
                        static_cast<unsigned>(op_pc-fn.entry_pc)<static_cast<unsigned>(fn.end_pc-fn.entry_pc);
                    if(!in_verified_frame&&(!valid_local_numeric(op,fn.numeric_local_count,program.number_count)||
                       static_cast<std::size_t>(op_pc)+op.s>program.code_count))
                        VM_ERROR(program,op_pc,"BAD LOCAL FUSION");
                    // Preserve the unfused stack-overflow PC, including across source rows.
                    // These numeric templates need at most three temporary values.
                    if(sp>kStackSize-3) {
                        auto depth=sp;
                        for(unsigned j=0;j<op.s;++j) {
                            const auto code=program.code[op_pc+j].code;
                            if(j==0||code==OpCode::LOAD_LOCAL_NUM||code==OpCode::PUSH_NUM) {
                                if(depth>=kStackSize)VM_ERROR(program,op_pc+j,"STACK OVERFLOW");
                                ++depth;
                            } else if(code==OpCode::ADD_NUM||code==OpCode::SUB_NUM||code==OpCode::MUL_NUM||code==OpCode::STORE_LOCAL_NUM) --depth;
                        }
                    }
                    auto* n=calls.top->numbers();
                    const auto operand=[&](unsigned index){return local_operand(op,index);};
                    const auto push_result=[&](BasicNumber result) {
                        stack[sp].is_string=false;stack[sp].type=ValueType::Single;stack[sp].number=result;++sp;
                    };
                    switch(static_cast<LocalNumericPattern>(op.flags)) {
                    case LocalNumericPattern::Move:
                        n[operand(0)]=n[operand(1)];break;
                    case LocalNumericPattern::Constant:
                        n[operand(0)]=program.number_pool[op.b];break;
                    case LocalNumericPattern::AddPush:
                        push_result(n[operand(0)]+n[operand(1)]);break;
                    case LocalNumericPattern::SubPush:
                        push_result(n[operand(0)]-n[operand(1)]);break;
                    case LocalNumericPattern::MulPush:
                        push_result(n[operand(0)]*n[operand(1)]);break;
                    case LocalNumericPattern::AddStore:
                        n[operand(0)]=n[operand(1)]+n[operand(2)];break;
                    case LocalNumericPattern::SubStore:
                        n[operand(0)]=n[operand(1)]-n[operand(2)];break;
                    case LocalNumericPattern::MulStore:
                        n[operand(0)]=n[operand(1)]*n[operand(2)];break;
                    case LocalNumericPattern::AddProduct: {
                        const BasicNumber product=n[operand(2)]*n[operand(3)];
                        n[operand(0)]=n[operand(1)]+product;break;
                    }
                    case LocalNumericPattern::ProductAdd: {
                        const BasicNumber product=n[operand(2)]*n[operand(3)];
                        n[operand(0)]=product+n[operand(1)];break;
                    }
                    case LocalNumericPattern::ProductsDifferenceAdd: {
                        const BasicNumber left=n[operand(1)]*n[operand(2)];
                        const BasicNumber right=n[operand(3)]*n[operand(4)];
                        const BasicNumber difference=left-right;
                        n[operand(0)]=difference+n[operand(5)];break;
                    }
                    case LocalNumericPattern::ConstantProductAdd: {
                        const BasicNumber left=program.number_pool[op.b]*n[operand(1)];
                        const BasicNumber product=left*n[operand(2)];
                        n[operand(0)]=product+n[operand(3)];break;
                    }
                    case LocalNumericPattern::AddConstant:
                        push_result(n[operand(0)]+program.number_pool[op.b]);break;
                    case LocalNumericPattern::SubConstant:
                        push_result(n[operand(0)]-program.number_pool[op.b]);break;
                    case LocalNumericPattern::MulConstant:
                        push_result(n[operand(0)]*program.number_pool[op.b]);break;
                    case LocalNumericPattern::ConstantMul:
                        push_result(program.number_pool[op.b]*n[operand(0)]);break;
                    case LocalNumericPattern::AddConstantProduct: {
                        const BasicNumber product=n[operand(2)]*program.number_pool[op.b];
                        n[operand(0)]=n[operand(1)]+product;break;
                    }
                    default:
                        VM_ERROR(program,op_pc,"BAD LOCAL FUSION");
                    }
                    dispatch_count+=op.s-1;pc+=op.s-1;
                    break;
                }
            }
            case OpCode::LOAD_LOCAL_NUM: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION"); } else {
                    if(!calls.top)VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION");
                    const auto& fn=*calls.top->function;
                    if(!local_il_verified&&(op.a<0||static_cast<std::size_t>(op.a)>=fn.numeric_local_count))
                        VM_ERROR(program,op_pc,"BAD LOCAL SLOT");
                    if(!push_single(calls.top->numbers()[op.a]))
                        VM_ERROR(program,op_pc,"STACK OVERFLOW");
                    break;
                }
            }
            case OpCode::STORE_LOCAL_NUM: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION"); } else {
                    if(!calls.top)VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION");
                    const auto& fn=*calls.top->function;
                    if(!local_il_verified&&(op.a<0||static_cast<std::size_t>(op.a)>=fn.numeric_local_count))
                        VM_ERROR(program,op_pc,"BAD LOCAL SLOT");
                    Value value;if(!pop(value))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                    if(value.is_string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                    calls.top->numbers()[op.a]=value.single();break;
                }
            }
            case OpCode::LOAD_LOCAL_STR:
            case OpCode::STORE_LOCAL_STR:
            case OpCode::INPUT_LOCAL: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION"); } else {
                    if(!calls.top)VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION");
                    const auto& fn=*calls.top->function;
                    const bool string=op.code==OpCode::LOAD_LOCAL_STR||op.code==OpCode::STORE_LOCAL_STR||
                                      (op.code==OpCode::INPUT_LOCAL&&op.b!=0);
                    const auto count=string?fn.string_local_count:fn.numeric_local_count;
                    if(!local_il_verified&&(op.a<0||static_cast<std::size_t>(op.a)>=count))
                        VM_ERROR(program,op_pc,"BAD LOCAL SLOT");
                    char* text=string?calls.top->strings(fn)+op.a*kRuntimeStringLength:nullptr;
                    BasicNumber* number=string?nullptr:calls.top->numbers()+op.a;
                    if(op.code==OpCode::LOAD_LOCAL_NUM||op.code==OpCode::LOAD_LOCAL_STR) {
                        if(!push(string?Value::str(text):Value::num(*number)))
                            VM_ERROR(program,op_pc,"STACK OVERFLOW");
                    } else if(op.code==OpCode::INPUT_LOCAL) {
                        char input[192]={};LineEditor::read_input(input,sizeof(input),
                            string ? InputContext::ProgramText : InputContext::ProgramNumber);
                        if(LineEditor::last_cancelled())VM_ERROR(program,op_pc,"BREAK");
                        if(string)utf8::copy(text,kRuntimeStringLength,input);
                        else {
                            char* end=nullptr;const auto value=std::strtof(input,&end);
                            while(end&&(*end==' '||*end=='\t'))++end;
                            if(!end||end==input||*end)VM_ERROR(program,op_pc,"REDO FROM START");
                            *number=value;
                        }
                    } else {
                        Value value;if(!pop(value))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                        if(value.is_string!=string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                        if(string) {
                            char copy[kRuntimeStringLength]{};utf8::copy(copy,sizeof(copy),value.string?value.string:"");
                            std::memcpy(text,copy,sizeof(copy));
                        } else *number=value.single();
                    }
                    break;
                }
            }
            case OpCode::PUSH_NUM: {
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.number_count) {
                    VM_ERROR(program, op_pc, "BAD NUMBER REFERENCE");
                }
                const BasicNumber constant = program.number_pool[op.a];

                // Runtime fallback superinstruction for patterns not folded by
                // the compiler (for example when a protected jump target lies
                // inside the sequence).
                if (static_cast<std::size_t>(pc + 1) < program.code_count &&
                    program.code[pc].code == OpCode::LOAD &&
                    program.code[pc + 1].code == OpCode::MUL) {
                    const int slot = program.code[pc].a;
                    if (slot >= 0 &&
                        static_cast<std::size_t>(slot) < program.symbol_count &&
                        !program.symbols[slot].is_string) {
                        if (!push_single(constant * numbers_[slot]))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        dispatch_count += 2;
                        pc += 2;
                        break;
                    }
                }

                if (!push_single(constant))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");
                break;
            }

            case OpCode::PUSH_STR:
                if (op.s >= program.string_used)
                    VM_ERROR(program, op_pc, "BAD STRING REFERENCE");
                if (!push_string(program.string_pool + op.s))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");
                break;

            case OpCode::STORE_CONST_NUM: {
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.symbol_count ||
                    op.b < 0 ||
                    static_cast<std::size_t>(op.b) >= program.number_count) {
                    VM_ERROR(program, op_pc, "BAD CONSTANT STORE");
                }

                numbers_[op.a] = program.number_pool[op.b];
                ++dispatch_count;
                ++pc;
                break;
            }

            case OpCode::ADD_VC_PUSH:
            case OpCode::SUB_VC_PUSH:
            case OpCode::DIV_VC_PUSH: {
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.symbol_count ||
                    op.b < 0 ||
                    static_cast<std::size_t>(op.b) >= program.number_count) {
                    VM_ERROR(program, op_pc, "BAD FUSED OPCODE");
                }

                const BasicNumber lhs = numbers_[op.a];
                const BasicNumber rhs = program.number_pool[op.b];
                BasicNumber result = 0.0;

                if (op.code == OpCode::ADD_VC_PUSH) {
                    result = lhs + rhs;
                } else if (op.code == OpCode::SUB_VC_PUSH) {
                    result = lhs - rhs;
                } else {
                    if (rhs == 0.0)
                        VM_ERROR(
                            program,
                            op_pc,
                            "DIVISION BY ZERO"
                        );
                    result = lhs / rhs;
                }

                dispatch_count += 2;
                pc += 2;

                if (static_cast<std::size_t>(pc) < program.code_count &&
                    program.code[pc].code == OpCode::STORE_NUM) {
                    const int dst = program.code[pc].a;
                    if (dst >= 0 &&
                        static_cast<std::size_t>(dst) <
                            program.symbol_count) {
                        numbers_[dst] = result;
                        ++dispatch_count;
                        ++pc;
                        break;
                    }
                }

                if (!push_single(result))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");
                break;
            }

            case OpCode::MOV_NUM: {
                if (static_cast<std::size_t>(op_pc + 2) > program.code_count)
                    VM_ERROR(program, op_pc, "BAD FUSED OPCODE");

                const int dst = op.a;
                const int src = op.b;
                if (dst < 0 || src < 0 ||
                    static_cast<std::size_t>(dst) >= program.symbol_count ||
                    static_cast<std::size_t>(src) >= program.symbol_count ||
                    program.symbols[dst].is_string ||
                    program.symbols[src].is_string) {
                    VM_ERROR(program, op_pc, "BAD VARIABLE SLOT");
                }

                numbers_[dst] = numbers_[src];
                ++dispatch_count;
                ++pc; // skip the covered STORE
                break;
            }

            case OpCode::ADD_VV_PUSH:
            case OpCode::SUB_VV_PUSH:
            case OpCode::MUL_VV_PUSH: {
                const BasicNumber lhs = numbers_[op.a];
                const BasicNumber rhs = numbers_[op.b];
                BasicNumber result = 0.0;

                if (op.code == OpCode::ADD_VV_PUSH) result = lhs + rhs;
                else if (op.code == OpCode::SUB_VV_PUSH) result = lhs - rhs;
                else result = lhs * rhs;

                if (!push_single(result))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");

                dispatch_count += 2;

                pc += 2; // skip LOAD rhs and arithmetic opcode
                break;
            }

            case OpCode::MUL_CV_PUSH: {
                const BasicNumber result =
                    program.number_pool[op.a] * numbers_[op.b];

                if (!push_single(result))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");

                dispatch_count += 2;

                pc += 2; // skip the second operand and MUL
                break;
            }

            case OpCode::RGB_PSET_VV: {
                const std::uint32_t packed =
                    static_cast<std::uint32_t>(op.a);
                const int rs = static_cast<int>(packed & 0x3fu);
                const int gs = static_cast<int>((packed >> 6) & 0x3fu);
                const int bs = static_cast<int>((packed >> 12) & 0x3fu);
                const int xs = static_cast<int>((packed >> 18) & 0x3fu);
                const int ys = static_cast<int>((packed >> 24) & 0x3fu);

                int red = static_cast<int>(numbers_[rs]);
                int green = static_cast<int>(numbers_[gs]);
                int blue = static_cast<int>(numbers_[bs]);
                if (red < 0) red = 0; else if (red > 255) red = 255;
                if (green < 0) green = 0; else if (green > 255) green = 255;
                if (blue < 0) blue = 0; else if (blue > 255) blue = 255;

                platform::set_graphics_color(
                    (static_cast<std::uint32_t>(red) << 16) |
                    (static_cast<std::uint32_t>(green) << 8) |
                    static_cast<std::uint32_t>(blue)
                );
                platform::graphics_pixel(
                    map_graphics_x(numbers_[xs]),
                    map_graphics_y(numbers_[ys])
                );

                dispatch_count += 6;

                pc += 6; // skip G,B,COLOR,X,Y,PSET tail operations
                break;
            }

            case OpCode::MULADD_VVV_STORE: {
                const std::uint32_t packed =
                    static_cast<std::uint32_t>(op.a);
                const int dst = static_cast<int>(packed & 0x3fu);
                const int addend = static_cast<int>((packed >> 6) & 0x3fu);
                const int lhs = static_cast<int>((packed >> 12) & 0x3fu);
                const int rhs = static_cast<int>((packed >> 18) & 0x3fu);

                const BasicNumber product = numbers_[lhs] * numbers_[rhs];
                numbers_[dst] =
                    (op.flags & 1u) != 0
                        ? product + numbers_[addend]
                        : numbers_[addend] + product;

                dispatch_count += 5;
                pc += 5;
                break;
            }

            case OpCode::MULSUBADD_VVVVV_STORE: {
                const std::uint32_t packed =
                    static_cast<std::uint32_t>(op.a);
                const int dst = static_cast<int>(packed & 0x3fu);
                const int a = static_cast<int>((packed >> 6) & 0x3fu);
                const int b = static_cast<int>((packed >> 12) & 0x3fu);
                const int c = static_cast<int>((packed >> 18) & 0x3fu);
                const int d = static_cast<int>((packed >> 24) & 0x3fu);
                const int e = op.b & 0x3f;

                const BasicNumber ab = numbers_[a] * numbers_[b];
                const BasicNumber cd = numbers_[c] * numbers_[d];
                numbers_[dst] = (ab - cd) + numbers_[e];

                dispatch_count += 9;
                pc += 9;
                break;
            }

            case OpCode::MUL_CVV_ADD_V_STORE: {
                const std::uint32_t packed =
                    static_cast<std::uint32_t>(op.a);
                const int dst = static_cast<int>(packed & 0x3fu);
                const int a = static_cast<int>((packed >> 6) & 0x3fu);
                const int b = static_cast<int>((packed >> 12) & 0x3fu);
                const int c = static_cast<int>((packed >> 18) & 0x3fu);

                const BasicNumber left =
                    program.number_pool[op.b] * numbers_[a];
                numbers_[dst] = (left * numbers_[b]) + numbers_[c];

                dispatch_count += 7;
                pc += 7;
                break;
            }

            case OpCode::SQ2_GT_CONST_OR_JZ: {
                const int x = op.s & 0x3f;
                const int y = (op.s >> 6) & 0x3f;
                const BasicNumber constant = program.number_pool[op.b];

                const BasicNumber xx = numbers_[x] * numbers_[x];
                const BasicNumber yy = numbers_[y] * numbers_[y];
                const bool left = xx > constant;
                const bool right = yy > constant;
                const bool result = left || right;

                dispatch_count += 11;
                if (!result) {
                    if (op.a < 0 ||
                        static_cast<std::size_t>(op.a) >= program.code_count) {
                        VM_ERROR(program, op_pc, "BAD JUMP TARGET");
                    }
                    pc = op.a;
                } else {
                    pc += 11;
                }
                break;
            }

            case OpCode::SUMSQ_GT_CONST_JZ: {
                const int x = op.s & 0x3f;
                const int y = (op.s >> 6) & 0x3f;
                const BasicNumber constant = program.number_pool[op.b];

                const BasicNumber xx = numbers_[x] * numbers_[x];
                const BasicNumber yy = numbers_[y] * numbers_[y];
                const bool result = (xx + yy) > constant;

                dispatch_count += 9;
                if (!result) {
                    if (op.a < 0 ||
                        static_cast<std::size_t>(op.a) >= program.code_count) {
                        VM_ERROR(program, op_pc, "BAD JUMP TARGET");
                    }
                    pc = op.a;
                } else {
                    pc += 9;
                }
                break;
            }

            case OpCode::GRAY_PSET_MUL_INT: {
                const std::uint32_t packed =
                    static_cast<std::uint32_t>(op.a);
                const int gray = static_cast<int>(packed & 0x3fu);
                const int lhs = static_cast<int>((packed >> 6) & 0x3fu);
                const int rhs = static_cast<int>((packed >> 12) & 0x3fu);
                const int xs = static_cast<int>((packed >> 18) & 0x3fu);
                const int ys = static_cast<int>((packed >> 24) & 0x3fu);

                const BasicNumber value =
                    std::floor(numbers_[lhs] * numbers_[rhs]);
                numbers_[gray] = value;

                int g = static_cast<int>(value);
                if (g < 0) g = 0;
                else if (g > 255) g = 255;

                const std::uint32_t color =
                    (static_cast<std::uint32_t>(g) << 16) |
                    (static_cast<std::uint32_t>(g) << 8) |
                    static_cast<std::uint32_t>(g);

                platform::set_graphics_color(color);
                platform::graphics_pixel(
                    map_graphics_x(numbers_[xs]),
                    map_graphics_y(numbers_[ys])
                );

                dispatch_count += 11;
                pc += 11;
                break;
            }

            case OpCode::GRAY_PSET_INT_STACK: {
                if (sp == 0)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (stack[sp - 1].is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");

                const std::uint32_t packed =
                    static_cast<std::uint32_t>(op.a);
                const int gray = static_cast<int>(packed & 0x3fu);
                const int xs = static_cast<int>((packed >> 6) & 0x3fu);
                const int ys = static_cast<int>((packed >> 12) & 0x3fu);

                const BasicNumber value =
                    std::floor(stack[sp - 1].number);
                --sp;
                numbers_[gray] = value;

                int g = static_cast<int>(value);
                if (g < 0) g = 0;
                else if (g > 255) g = 255;

                const std::uint32_t color =
                    (static_cast<std::uint32_t>(g) << 16) |
                    (static_cast<std::uint32_t>(g) << 8) |
                    static_cast<std::uint32_t>(g);

                platform::set_graphics_color(color);
                platform::graphics_pixel(
                    map_graphics_x(numbers_[xs]),
                    map_graphics_y(numbers_[ys])
                );

                // Covered tail: STORE G, LOAD G*3, COLOR, LOAD X/Y, PSET.
                dispatch_count += 8;
                pc += 8;
                break;
            }

            case OpCode::RGB_PSET_MINMUL: {
                const std::uint32_t packed =
                    static_cast<std::uint32_t>(op.a);
                const int src = static_cast<int>(packed & 0x3fu);
                const int rs = static_cast<int>((packed >> 6) & 0x3fu);
                const int gs = static_cast<int>((packed >> 12) & 0x3fu);
                const int bs = static_cast<int>((packed >> 18) & 0x3fu);
                const int xs = static_cast<int>((packed >> 24) & 0x3fu);
                const int ys = op.s & 0x3f;

                const std::uint32_t params =
                    static_cast<std::uint32_t>(op.b);
                const int kr = static_cast<int>(params & 0xffu);
                const int kg = static_cast<int>((params >> 8) & 0xffu);
                const int kb = static_cast<int>((params >> 16) & 0xffu);
                const int cap = static_cast<int>((params >> 24) & 0xffu);

                const BasicNumber source = numbers_[src];
                BasicNumber rv = source * static_cast<BasicNumber>(kr);
                BasicNumber gv = source * static_cast<BasicNumber>(kg);
                BasicNumber bv = source * static_cast<BasicNumber>(kb);

                if (rv > static_cast<BasicNumber>(cap)) rv = cap;
                if (gv > static_cast<BasicNumber>(cap)) gv = cap;
                if (bv > static_cast<BasicNumber>(cap)) bv = cap;

                numbers_[rs] = rv;
                numbers_[gs] = gv;
                numbers_[bs] = bv;

                int red = static_cast<int>(rv);
                int green = static_cast<int>(gv);
                int blue = static_cast<int>(bv);
                if (red < 0) red = 0; else if (red > 255) red = 255;
                if (green < 0) green = 0; else if (green > 255) green = 255;
                if (blue < 0) blue = 0; else if (blue > 255) blue = 255;

                platform::set_graphics_color(
                    (static_cast<std::uint32_t>(red) << 16) |
                    (static_cast<std::uint32_t>(green) << 8) |
                    static_cast<std::uint32_t>(blue)
                );
                platform::graphics_pixel(
                    map_graphics_x(numbers_[xs]),
                    map_graphics_y(numbers_[ys])
                );

                dispatch_count += 24;
                pc += 24;
                break;
            }

            case OpCode::COMPLEX_ITER_OR_JZ:
            case OpCode::COMPLEX_ITER_SUMSQ_JZ: {
                const std::uint32_t packed =
                    static_cast<std::uint32_t>(op.a);
                const int x = static_cast<int>(packed & 0x3fu);
                const int y = static_cast<int>((packed >> 6) & 0x3fu);
                const int real_add =
                    static_cast<int>((packed >> 12) & 0x3fu);
                const int imag_add =
                    static_cast<int>((packed >> 18) & 0x3fu);
                const int temp =
                    static_cast<int>((packed >> 24) & 0x3fu);

                const int false_target = op.b & 0x0fff;
                const int threshold_index = (op.b >> 12) & 0x0fff;
                const bool has_extra_move = (op.flags & 1u) != 0;
                const bool fuse_next = (op.flags & 2u) != 0;

                // Preserve the exact Stage-3 floating-point evaluation order:
                //   T = (X*X - Y*Y) + CR
                //   Y = ((2*X)*Y) + CI
                // The Y expression must use the old X/Y values.
                const BasicNumber old_x = numbers_[x];
                const BasicNumber old_y = numbers_[y];

                const BasicNumber xx0 = old_x * old_x;
                const BasicNumber yy0 = old_y * old_y;
                const BasicNumber new_x =
                    (xx0 - yy0) + numbers_[real_add];

                const BasicNumber twice_x = 2.0 * old_x;
                const BasicNumber new_y =
                    (twice_x * old_y) + numbers_[imag_add];

                numbers_[temp] = new_x;
                numbers_[y] = new_y;
                numbers_[x] = new_x;

                if (has_extra_move) {
                    const int move_dst = op.s & 0x3f;
                    const int move_src = (op.s >> 6) & 0x3f;
                    numbers_[move_dst] = numbers_[move_src];
                }

                const BasicNumber xx = new_x * new_x;
                const BasicNumber yy = new_y * new_y;
                const BasicNumber threshold =
                    program.number_pool[threshold_index];

                const bool escape =
                    op.code == OpCode::COMPLEX_ITER_OR_JZ
                        ? (xx > threshold || yy > threshold)
                        : ((xx + yy) > threshold);

                const std::int32_t condition_slots =
                    op.code == OpCode::COMPLEX_ITER_OR_JZ ? 12 : 10;
                const std::int32_t total_slots =
                    20 + (has_extra_move ? 2 : 0) + condition_slots;

                dispatch_count +=
                    static_cast<std::uint32_t>(total_slots - 1);

                if (!escape) {
                    if (false_target < 0 ||
                        static_cast<std::size_t>(false_target) >=
                            program.code_count) {
                        VM_ERROR(
                            program,
                            op_pc,
                            "BAD JUMP TARGET"
                        );
                    }
                    if (fuse_next &&
                        program.code[false_target].code ==
                            OpCode::FOR_INCR) {
                        const Op& next_op = program.code[false_target];

                        const auto loop_base=(UserFunctions&&calls.top)?calls.top->for_base:0;
                        if (for_sp <= loop_base) {
                            VM_ERROR(
                                program,
                                false_target,
                                "NEXT WITHOUT FOR"
                            );
                        }

                        if (next_op.a >= 0) {
                            while (for_sp > loop_base &&
                                   for_stack[for_sp - 1].slot !=
                                       next_op.a) {
                                --for_sp;
                            }

                            if (for_sp <= loop_base) {
                                VM_ERROR(
                                    program,
                                    false_target,
                                    "NEXT WITHOUT FOR"
                                );
                            }
                        }

                        ForFrame& frame = for_stack[for_sp - 1];
                        #ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                        if(!increment_integer_for(frame,numbers_[frame.slot]))
                            VM_ERROR(program,false_target,"INTEGER FOR OVERFLOW");
#else
                        numbers_[frame.slot] += frame.step;
#endif

                        const BasicNumber current = numbers_[frame.slot];
                        const bool cont =
                            
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                    integer_for_continues(frame,current);
#else
                    frame.step >= 0.0 ? current <= frame.end : current >= frame.end;
#endif

                        ++dispatch_count; // account for covered FOR_INCR

                        if (cont) {
                            pc = frame.body_pc;
                        } else {
                            --for_sp;
                            pc = false_target + 1;
                        }
                    } else {
                        pc = false_target;
                    }
                } else {
                    // Land on the statement immediately after the original
                    // condition/JZ sequence. For IF ... THEN GOTO this is the
                    // existing JMP, which remains untouched.
                    pc += total_slots - 1;
                }
                break;
            }

            case OpCode::ADD_VV_STORE:
            case OpCode::SUB_VV_STORE:
            case OpCode::MUL_VV_STORE: {
                if (static_cast<std::size_t>(op_pc + 4) > program.code_count)
                    VM_ERROR(program, op_pc, "BAD FUSED OPCODE");

                const int dst = op.a;
                const int lhs = op.b & 0xff;
                const int rhs = (op.b >> 8) & 0xff;

                if (dst < 0 ||
                    static_cast<std::size_t>(dst) >= program.symbol_count ||
                    static_cast<std::size_t>(lhs) >= program.symbol_count ||
                    static_cast<std::size_t>(rhs) >= program.symbol_count ||
                    program.symbols[dst].is_string ||
                    program.symbols[lhs].is_string ||
                    program.symbols[rhs].is_string) {
                    VM_ERROR(program, op_pc, "BAD VARIABLE SLOT");
                }

                if (op.code == OpCode::ADD_VV_STORE) {
                    numbers_[dst] = numbers_[lhs] + numbers_[rhs];
                } else if (op.code == OpCode::SUB_VV_STORE) {
                    numbers_[dst] = numbers_[lhs] - numbers_[rhs];
                } else {
                    numbers_[dst] = numbers_[lhs] * numbers_[rhs];
                }

                dispatch_count += 3;

                pc += 3; // skip LOAD rhs, arithmetic opcode, STORE
                break;
            }

            case OpCode::LOAD_NUM:
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.symbol_count ||
                    sp >= kStackSize) {
                    VM_ERROR(
                        program, op_pc,
                        sp >= kStackSize ? "STACK OVERFLOW" : "BAD VARIABLE SLOT"
                    );
                }
                stack[sp].is_string = false;stack[sp].type=ValueType::Single;
                stack[sp].number = numbers_[op.a];
                ++sp;
                break;

            case OpCode::LOAD_STR:
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.symbol_count ||
                    sp >= kStackSize) {
                    VM_ERROR(
                        program, op_pc,
                        sp >= kStackSize ? "STACK OVERFLOW" : "BAD VARIABLE SLOT"
                    );
                }
                stack[sp].is_string = true;stack[sp].type=ValueType::String;
                stack[sp].string = strings_[op.a];
                ++sp;
                break;

            case OpCode::STORE_NUM:
                if (sp == 0)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.symbol_count) {
                    VM_ERROR(program, op_pc, "BAD VARIABLE SLOT");
                }
                numbers_[op.a] = stack[--sp].single();
                break;

            case OpCode::STORE_STR:
                if (sp == 0)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.symbol_count) {
                    VM_ERROR(program, op_pc, "BAD VARIABLE SLOT");
                }
                --sp;
                utf8::copy(strings_[op.a],sizeof(strings_[op.a]),stack[sp].string?stack[sp].string:"");
                string_class[op.a]=0;
                break;

            case OpCode::LOAD:
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.symbol_count) {
                    VM_ERROR(program, op_pc, "BAD VARIABLE SLOT");
                }

                if (!program.symbols[op.a].is_string) {
                    // Graphics hot-path superinstruction:
                    //   LOAD R, LOAD G, LOAD B, COLOR,
                    //   LOAD X, LOAD Y, PSET
                    // becomes one VM dispatch. This pattern dominates the
                    // inner pixel loop of Mandelbrot/Julia programs.
                    if (static_cast<std::size_t>(pc + 5) <
                            program.code_count &&
                        program.code[pc].code == OpCode::LOAD &&
                        program.code[pc + 1].code == OpCode::LOAD &&
                        program.code[pc + 2].code == OpCode::CALLFN &&
                        program.code[pc + 2].a == FnId::GCOLOR &&
                        program.code[pc + 2].b == 3 &&
                        program.code[pc + 3].code == OpCode::LOAD &&
                        program.code[pc + 4].code == OpCode::LOAD &&
                        program.code[pc + 5].code == OpCode::CALLFN &&
                        program.code[pc + 5].a == FnId::GPSET &&
                        program.code[pc + 5].b == 2) {
                        const int gs = program.code[pc].a;
                        const int bs = program.code[pc + 1].a;
                        const int xs = program.code[pc + 3].a;
                        const int ys = program.code[pc + 4].a;

                        const bool slots_ok =
                            gs >= 0 && bs >= 0 && xs >= 0 && ys >= 0 &&
                            static_cast<std::size_t>(gs) <
                                program.symbol_count &&
                            static_cast<std::size_t>(bs) <
                                program.symbol_count &&
                            static_cast<std::size_t>(xs) <
                                program.symbol_count &&
                            static_cast<std::size_t>(ys) <
                                program.symbol_count &&
                            !program.symbols[gs].is_string &&
                            !program.symbols[bs].is_string &&
                            !program.symbols[xs].is_string &&
                            !program.symbols[ys].is_string;

                        if (slots_ok) {
                            int r = static_cast<int>(numbers_[op.a]);
                            int g = static_cast<int>(numbers_[gs]);
                            int b = static_cast<int>(numbers_[bs]);
                            if (r < 0) r = 0; else if (r > 255) r = 255;
                            if (g < 0) g = 0; else if (g > 255) g = 255;
                            if (b < 0) b = 0; else if (b > 255) b = 255;

                            platform::set_graphics_color(
                                (static_cast<std::uint32_t>(r) << 16) |
                                (static_cast<std::uint32_t>(g) << 8) |
                                static_cast<std::uint32_t>(b)
                            );
                            platform::graphics_pixel(
                                map_graphics_x(numbers_[xs]),
                                map_graphics_y(numbers_[ys])
                            );

                            dispatch_count += 6;

                            pc += 6;
                            break;
                        }
                    }

                    // Runtime superinstructions for the most common numeric
                    // expression patterns. Three IL operations become one VM
                    // dispatch while bytecode PCs remain unchanged.
                    if (static_cast<std::size_t>(pc + 1) < program.code_count &&
                        program.code[pc].code == OpCode::LOAD) {
                        const int rhs_slot = program.code[pc].a;
                        const OpCode fused_op = program.code[pc + 1].code;

                        if (rhs_slot >= 0 &&
                            static_cast<std::size_t>(rhs_slot) <
                                program.symbol_count &&
                            !program.symbols[rhs_slot].is_string &&
                            (fused_op == OpCode::MUL ||
                             fused_op == OpCode::ADD ||
                             fused_op == OpCode::SUB)) {
                            const BasicNumber lhs = numbers_[op.a];
                            const BasicNumber rhs = numbers_[rhs_slot];
                            BasicNumber result = 0.0;

                            if (fused_op == OpCode::MUL) result = lhs * rhs;
                            else if (fused_op == OpCode::ADD) result = lhs + rhs;
                            else result = lhs - rhs;

                            if (!push_single(result))
                                VM_ERROR(
                                    program, op_pc, "STACK OVERFLOW"
                                );

                            dispatch_count += 2;

                            pc += 2;
                            break;
                        }
                    }

                    // LOAD src, STORE dst is a common assignment/copy pattern.
                    if (static_cast<std::size_t>(pc) < program.code_count &&
                        program.code[pc].code == OpCode::STORE) {
                        const int dst = program.code[pc].a;
                        if (dst >= 0 &&
                            static_cast<std::size_t>(dst) <
                                program.symbol_count &&
                            !program.symbols[dst].is_string) {
                            numbers_[dst] = numbers_[op.a];
                            ++dispatch_count;
                            ++pc;
                            break;
                        }
                    }

                    if (!push_single(numbers_[op.a]))
                        VM_ERROR(program, op_pc, "STACK OVERFLOW");
                } else {
                    if (!push_string(strings_[op.a]))
                        VM_ERROR(program, op_pc, "STACK OVERFLOW");
                }
                break;

            case OpCode::STORE: {
                Value value;
                if (!pop(value))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");

                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.symbol_count) {
                    VM_ERROR(program, op_pc, "BAD VARIABLE SLOT");
                }

                if (program.symbols[op.a].is_string) {
                    if (!value.is_string)
                        VM_ERROR(program, op_pc, "TYPE MISMATCH");

                    utf8::copy(strings_[op.a],sizeof(strings_[op.a]),value.string?value.string:"");
                    string_class[op.a]=0;
                } else {
                    if (value.is_string)
                        VM_ERROR(program, op_pc, "TYPE MISMATCH");

                    numbers_[op.a] = value.single();
                }
                break;
            }

            case OpCode::SNAPSHOT_STR:
                if(op.a||op.b||op.s||op.flags||!sp)VM_ERROR(program,op_pc,"BAD STRING SNAPSHOT");
                if(stack[sp-1].is_string) {
                    const auto* text=allocate([&]{return file_values.save(sp-1,stack[sp-1].string);});
                    if(!text)VM_ERROR(program,op_pc,"OUT OF MEMORY");
                    stack[sp-1].string=text;
                }
                break;
            case OpCode::FILE_OPEN:
            case OpCode::FILE_CLOSE:
            case OpCode::FILE_PRINT:
            case OpCode::FILE_INPUT:
            case OpCode::FILE_LINE_INPUT:
            case OpCode::FILE_EOF: {
                if(op.b||op.s||(op.code!=OpCode::FILE_INPUT&&op.code!=OpCode::FILE_LINE_INPUT&&op.flags)||
                   ((op.code==OpCode::FILE_INPUT||op.code==OpCode::FILE_LINE_INPUT)&&
                    (op.a<0||op.a>3||op.flags>3||(op.code==OpCode::FILE_LINE_INPUT&&(op.a!=3||op.flags!=3))))||
                   (op.code==OpCode::FILE_CLOSE&&(op.a<0||op.a>1)))
                    VM_ERROR(program,op_pc,"BAD FILE OPCODE");
                auto* files=file_access();
                if(!files)VM_ERROR(program,op_pc,"OUT OF MEMORY");
                if(op.code==OpCode::FILE_CLOSE&&!op.a) {
                    if(!files->finish(true))VM_ERROR(program,op_pc,files->error());
                    break;
                }
                Value fields[8];
                if(op.code==OpCode::FILE_PRINT) {
                    if(op.a<1||op.a>8)VM_ERROR(program,op_pc,"BAD FILE FIELD COUNT");
                    for(int i=op.a-1;i>=0;--i)if(!pop(fields[i]))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                }
                Value handle;
                const bool input=op.code==OpCode::FILE_INPUT||op.code==OpCode::FILE_LINE_INPUT;
                if(input) {if(!sp)VM_ERROR(program,op_pc,"STACK UNDERFLOW");handle=stack[sp-1];}
                else if(!pop(handle))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                std::int32_t number=0;
                if(handle.is_string||!numeric_int32(handle.real(),number)||handle.real()!=number||number<1||number>4)
                    VM_ERROR(program,op_pc,"BAD FILE NUMBER");
                if(op.code==OpCode::FILE_OPEN) {
                    Value name;if(!pop(name)||!name.is_string)VM_ERROR(program,op_pc,"FILENAME MUST BE STRING");
                    if(!files->open(name.string,op.a,number))VM_ERROR(program,op_pc,files->error());
                } else if(op.code==OpCode::FILE_CLOSE) {
                    if(!files->close(number))VM_ERROR(program,op_pc,files->error());
                } else if(op.code==OpCode::FILE_EOF) {
                    bool eof=false;
                    if(!files->eof(number,eof))VM_ERROR(program,op_pc,files->error());
                    if(!push_single(eof?-1:0))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                } else if(op.code==OpCode::FILE_PRINT) {
                    char* buffer=file_buffer();if(!buffer)VM_ERROR(program,op_pc,"OUT OF MEMORY");
                    std::size_t used=0;
                    auto append=[&](char c){if(used>=2063)return false;buffer[used++]=c;return true;};
                    for(int i=0;i<op.a;++i) {
                        if(i&&!append(','))VM_ERROR(program,op_pc,"FILE LINE TOO LONG");
                        const auto& field=fields[i];
                        char temp[48];const char* text=nullptr;
                        if(field.is_string) {
                            text=field.string?field.string:"";
                            if(std::strlen(text)>=kRuntimeStringLength)VM_ERROR(program,op_pc,"FILE FIELD TOO LONG");
                            if(!append('"'))VM_ERROR(program,op_pc,"FILE LINE TOO LONG");
                            for(const char* p=text;*p;++p) {
                                if(*p=='\r'||*p=='\n')VM_ERROR(program,op_pc,"MULTILINE CSV NOT SUPPORTED");
                                if(*p=='"'&&!append('"'))VM_ERROR(program,op_pc,"FILE LINE TOO LONG");
                                if(!append(*p))VM_ERROR(program,op_pc,"FILE LINE TOO LONG");
                            }
                            if(!append('"'))VM_ERROR(program,op_pc,"FILE LINE TOO LONG");
                        } else {
                            if(!std::isfinite(field.real()))VM_ERROR(program,op_pc,"NONFINITE FILE VALUE");
                            if(field.type==ValueType::Integer)std::snprintf(temp,sizeof(temp),"%ld",long(field.integer));
                            else std::snprintf(temp,sizeof(temp),field.type==ValueType::Double?"%.17g":"%.9g",field.real());
                            for(const char* p=temp;*p;++p)if(!append(*p))VM_ERROR(program,op_pc,"FILE LINE TOO LONG");
                        }
                    }
                    if(!append('\n'))VM_ERROR(program,op_pc,"FILE LINE TOO LONG");
                    if(!files->write(number,buffer,used))VM_ERROR(program,op_pc,files->error());
                    file_values.release_from(sp);
                } else {
                    char* buffer=file_buffer();if(!buffer)VM_ERROR(program,op_pc,"OUT OF MEMORY");
                    if(op.flags&1) {
                        if(!files->line(number,buffer,2064))VM_ERROR(program,op_pc,files->error());
                        file_cursor=buffer;
                    }
                    if(op.code==OpCode::FILE_LINE_INPUT) {
                        if(std::strlen(buffer)>=kRuntimeStringLength)VM_ERROR(program,op_pc,"FILE FIELD TOO LONG");
                        if(!push_string(buffer))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                    } else {
                        if(!file_cursor)VM_ERROR(program,op_pc,"BAD FILE INPUT SEQUENCE");
                        char field[kRuntimeStringLength];bool more=false;
                        if(auto error=csv_field(file_cursor,field,sizeof(field),more))VM_ERROR(program,op_pc,error);
                        if(more==(bool(op.flags&2)))VM_ERROR(program,op_pc,"FILE FIELD COUNT MISMATCH");
                        const auto type=static_cast<ValueType>(op.a);
                        if(type==ValueType::String) {
                            char* dst=scratch_buffer();std::strcpy(dst,field);
                            if(!push_string(dst))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                        } else {
                            NumericValue value;
                            if(auto error=parse_file_number(field,type,value))VM_ERROR(program,op_pc,error);
                            if(!push_numeric(value))VM_ERROR(program,op_pc,push_error());
                        }
                    }
                }
                break;
            }

            case OpCode::PRINT_FORMAT: {
                Value value,picture;
                if(!pop(value)||!pop(picture))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                if(value.is_string||!picture.is_string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                char* dst=scratch_buffer();
                if(auto error=format_numeric(value.numeric(),picture.string,dst,kScratchSize))VM_ERROR(program,op_pc,error);
                platform::put_string(dst);break;
            }

            case OpCode::ARRAY_BOUND: {
                if(op.b<0||op.b>1||op.s||op.flags)VM_ERROR(program,op_pc,"BAD ARRAY OPCODE");
                Value dimension;std::int32_t index=0;
                if(op.a<0||std::size_t(op.a)>=program.symbol_count||!pop(dimension)||dimension.is_string)
                    VM_ERROR(program,op_pc,"BAD ARRAY");
                const auto& meta=arrays_[op.a];
                if(!meta.defined)VM_ERROR(program,op_pc,"UNDEF'D ARRAY");
                if(!numeric_int32(dimension.real(),index)||dimension.real()!=index||index<1||index>meta.dims)
                    VM_ERROR(program,op_pc,"BAD DIMENSION NUMBER");
                if(!push_single(op.b?(index==1?meta.n1:meta.n2)-1:0))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                break;
            }
            case OpCode::ERASE_ARR:
            case OpCode::REDIM_ARR:
            case OpCode::DIM_ARR: {
                if(op.a<0||std::size_t(op.a)>=program.symbol_count)VM_ERROR(program,op_pc,"BAD ARRAY");
                const auto type=program.symbols[op.a].type;
                if(op.code==OpCode::ERASE_ARR) {
                    if(auto error=arrays_.erase(op.a))VM_ERROR(program,op_pc,error);
                } else {
                    Value v1,v2;std::int32_t n1=0,n2=0;
                    if(op.b<1||op.b>2)VM_ERROR(program,op_pc,"BAD DIMENSION");
                    if(op.b==2 && (!pop(v2)||v2.is_string||!numeric_int32(v2.real(),n2)))VM_ERROR(program,op_pc,"BAD DIMENSION");
                    if(!pop(v1)||v1.is_string||!numeric_int32(v1.real(),n1)||n1<0||n2<0)VM_ERROR(program,op_pc,"BAD DIMENSION");
                    const char* error=arrays_.resize(op.a,type,op.b,n1,n2);
                    if(error&&std::strcmp(error,"OUT OF MEMORY")==0&&reclaim_native())
                        error=arrays_.resize(op.a,type,op.b,n1,n2);
                    if(error)VM_ERROR(program,op_pc,error);
                }
                break;
            }

            case OpCode::LOAD_ARR:
            case OpCode::STORE_ARR: {
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.symbol_count) {
                    VM_ERROR(program, op_pc, "BAD ARRAY");
                }

                ArrayMeta& meta = arrays_[op.a];
                if (!meta.defined || meta.dims != op.b)
                    VM_ERROR(program, op_pc, "UNDEF'D ARRAY");

                const bool string_array = program.symbols[op.a].is_string;

                Value value;
                if (op.code == OpCode::STORE_ARR) {
                    if (!pop(value))
                        VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                    if (value.is_string != string_array)
                        VM_ERROR(program, op_pc, "TYPE MISMATCH");
                }

                std::int32_t i = 0;
                std::int32_t j = 0;

                if (op.b == 2) {
                    Value index2;
                    if (!pop(index2) || index2.is_string)
                        VM_ERROR(program, op_pc, "BAD SUBSCRIPT");
                    if(!index2.subscript(j))VM_ERROR(program,op_pc,"BAD SUBSCRIPT");
                }

                Value index1;
                if (!pop(index1) || index1.is_string)
                    VM_ERROR(program, op_pc, "BAD SUBSCRIPT");
                if(!index1.subscript(i))VM_ERROR(program,op_pc,"BAD SUBSCRIPT");

                if (i < 0 || i >= meta.n1 ||
                    j < 0 || j >= meta.n2) {
                    VM_ERROR(
                        program,
                        op_pc,
                        "SUBSCRIPT OUT OF RANGE"
                    );
                }

                const std::size_t relative =
                    static_cast<std::size_t>(i) *
                        static_cast<std::size_t>(meta.n2) +
                    static_cast<std::size_t>(j);
                const std::size_t index = relative;

                if (string_array) {
                    if (index >= kStringArrayCells)
                        VM_ERROR(program, op_pc, "BAD ARRAY");

                    if (op.code == OpCode::LOAD_ARR) {
                        if (!push_string(static_cast<char*>(meta.data) + index * kRuntimeStringLength))
                            VM_ERROR(
                                program,
                                op_pc,
                                "STACK OVERFLOW"
                            );
                    } else {
                        utf8::copy(static_cast<char*>(meta.data)+index*kRuntimeStringLength,kRuntimeStringLength,value.string?value.string:"");
                    }
                } else if(program.symbols[op.a].type==ValueType::Double||program.symbols[op.a].type==ValueType::Integer) {
                    const auto type=program.symbols[op.a].type;
                    void* address=type==ValueType::Double?static_cast<void*>(static_cast<double*>(meta.data)+index):
                        static_cast<void*>(static_cast<std::int32_t*>(meta.data)+index);
                    if(op.code==OpCode::LOAD_ARR) {
                        if(!push_numeric(read_typed(address,type)))VM_ERROR(program,op_pc,push_error());
                    } else if(auto error=write_typed(address,type,value.numeric()))VM_ERROR(program,op_pc,error);
                } else {
                    if (index >= kArrayCells)
                        VM_ERROR(program, op_pc, "BAD ARRAY");

                    if (op.code == OpCode::LOAD_ARR) {
                        if (!push_single(static_cast<BasicNumber*>(meta.data)[index]))
                            VM_ERROR(
                                program,
                                op_pc,
                                "STACK OVERFLOW"
                            );
                    } else {
                        static_cast<BasicNumber*>(meta.data)[index] = value.single();
                    }
                }
                break;
            }

            case OpCode::ADD_NUM:
            case OpCode::SUB_NUM:
            case OpCode::MUL_NUM:
            case OpCode::DIV_NUM:
            case OpCode::MOD_NUM:
            case OpCode::POW_NUM: {
                if (sp < 2)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");

                const BasicNumber rhs = stack[sp - 1].number;
                const BasicNumber lhs = stack[sp - 2].number;
                BasicNumber result = 0.0;

                if (op.code == OpCode::ADD_NUM) {
                    result = lhs + rhs;
                } else if (op.code == OpCode::SUB_NUM) {
                    result = lhs - rhs;
                } else if (op.code == OpCode::MUL_NUM) {
                    result = lhs * rhs;
                } else if (op.code == OpCode::POW_NUM) {
                    result = std::pow(lhs, rhs);
                } else if (op.code == OpCode::MOD_NUM) {
                    if (rhs == 0.0)
                        VM_ERROR(program, op_pc, "DIVISION BY ZERO");
                    result = std::fmod(lhs, rhs);
                } else {
                    if (rhs == 0.0)
                        VM_ERROR(program, op_pc, "DIVISION BY ZERO");
                    result = lhs / rhs;
                }

                // Assignment is the overwhelmingly common terminal use of a
                // numeric expression. Consume STORE_NUM here without rebuilding
                // a temporary stack value.
                if (static_cast<std::size_t>(pc) < program.code_count &&
                    program.code[pc].code == OpCode::STORE_NUM) {
                    const int dst = program.code[pc].a;
                    if (dst >= 0 &&
                        static_cast<std::size_t>(dst) < program.symbol_count) {
                        numbers_[dst] = result;
                        sp -= 2;
                        ++dispatch_count;
                        ++pc;
                        break;
                    }
                }

                stack[sp - 2].is_string = false;stack[sp - 2].type=ValueType::Single;
                stack[sp - 2].number = result;
                --sp;
                break;
            }

            case OpCode::NEG_NUM:
                if (sp == 0)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                stack[sp - 1].number = -stack[sp - 1].number;
                break;

            case OpCode::ADD: {
                Value b;
                Value a;
                if (!pop(b) || !pop(a))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");

                if (a.is_string || b.is_string) {
                    char an[48] = {};
                    char bn[48] = {};
                    const char* as = value_text(a, an, sizeof(an));
                    const char* bs = value_text(b, bn, sizeof(bn));
                    char* dst = scratch_buffer();

                    utf8::copy(dst,kScratchSize,as);
                    utf8::copy(dst+std::strlen(dst),kScratchSize-std::strlen(dst),bs);

                    if (!push_string(dst))
                        VM_ERROR(program, op_pc, "STACK OVERFLOW");
                } else {
                    const BasicNumber result = a.number + b.number;

                    if (static_cast<std::size_t>(pc) < program.code_count &&
                        program.code[pc].code == OpCode::STORE) {
                        const int dst = program.code[pc].a;
                        if (dst >= 0 &&
                            static_cast<std::size_t>(dst) <
                                program.symbol_count &&
                            !program.symbols[dst].is_string) {
                            numbers_[dst] = result;
                            ++dispatch_count;
                            ++pc;
                            break;
                        }
                    }

                    if (!push_single(result))
                        VM_ERROR(program, op_pc, "STACK OVERFLOW");
                }
                break;
            }

            case OpCode::SUB:
            case OpCode::MUL:
            case OpCode::DIV:
            case OpCode::MOD:
            case OpCode::POW: {
                Value b;
                Value a;

                if (!pop(b) || !pop(a))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (a.is_string || b.is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");

                BasicNumber result = 0.0;

                if (op.code == OpCode::SUB) {
                    result = a.number - b.number;
                } else if (op.code == OpCode::MUL) {
                    result = a.number * b.number;
                } else if (op.code == OpCode::POW) {
                    result = std::pow(a.number, b.number);
                } else if (op.code == OpCode::MOD) {
                    if (b.number == 0.0)
                        VM_ERROR(program, op_pc, "DIVISION BY ZERO");
                    result = std::fmod(a.number, b.number);
                } else {
                    if (b.number == 0.0)
                        VM_ERROR(program, op_pc, "DIVISION BY ZERO");
                    result = a.number / b.number;
                }

                if (static_cast<std::size_t>(pc) < program.code_count &&
                    program.code[pc].code == OpCode::STORE) {
                    const int dst = program.code[pc].a;
                    if (dst >= 0 &&
                        static_cast<std::size_t>(dst) <
                            program.symbol_count &&
                        !program.symbols[dst].is_string) {
                        numbers_[dst] = result;
                        ++dispatch_count;
                        ++pc;
                        break;
                    }
                }

                if (!push_single(result))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");
                break;
            }

            case OpCode::NEG: {
                Value value;
                if (!pop(value))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (value.is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");
                if (!push_single(-value.number))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");
                break;
            }

            case OpCode::CEQ_NUM:
            case OpCode::CNE_NUM:
            case OpCode::CLT_NUM:
            case OpCode::CLE_NUM:
            case OpCode::CGT_NUM:
            case OpCode::CGE_NUM: {
                if (sp < 2)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");

                const BasicNumber lhs = stack[sp - 2].number;
                const BasicNumber rhs = stack[sp - 1].number;
                bool result = false;

                if (op.code == OpCode::CEQ_NUM) result = lhs == rhs;
                else if (op.code == OpCode::CNE_NUM) result = lhs != rhs;
                else if (op.code == OpCode::CLT_NUM) result = lhs < rhs;
                else if (op.code == OpCode::CLE_NUM) result = lhs <= rhs;
                else if (op.code == OpCode::CGT_NUM) result = lhs > rhs;
                else result = lhs >= rhs;

                stack[sp - 2].is_string = false;stack[sp - 2].type=ValueType::Single;
                stack[sp - 2].number = result ? -1.0 : 0.0;
                --sp;
                break;
            }

            case OpCode::CEQ_NUM_JZ:
            case OpCode::CNE_NUM_JZ:
            case OpCode::CLT_NUM_JZ:
            case OpCode::CLE_NUM_JZ:
            case OpCode::CGT_NUM_JZ:
            case OpCode::CGE_NUM_JZ: {
                if (sp < 2)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");

                const BasicNumber lhs = stack[sp - 2].number;
                const BasicNumber rhs = stack[sp - 1].number;
                bool result = false;

                if (op.code == OpCode::CEQ_NUM_JZ) result = lhs == rhs;
                else if (op.code == OpCode::CNE_NUM_JZ) result = lhs != rhs;
                else if (op.code == OpCode::CLT_NUM_JZ) result = lhs < rhs;
                else if (op.code == OpCode::CLE_NUM_JZ) result = lhs <= rhs;
                else if (op.code == OpCode::CGT_NUM_JZ) result = lhs > rhs;
                else result = lhs >= rhs;

                sp -= 2;
                ++dispatch_count; // account for the covered JZ
                if (!result) {
                    if (op.a < 0 ||
                        static_cast<std::size_t>(op.a) >= program.code_count) {
                        VM_ERROR(program, op_pc, "BAD JUMP TARGET");
                    }
                    pc = op.a;
                } else {
                    ++pc;
                }
                break;
            }

            case OpCode::NOT_NUM:
                if (sp == 0)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                stack[sp - 1].is_string = false;stack[sp - 1].type=ValueType::Single;
                stack[sp - 1].number =
                    stack[sp - 1].number == 0.0 ? -1.0 : 0.0;
                break;

            case OpCode::AND_NUM:
            case OpCode::OR_NUM:
                if (sp < 2)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                stack[sp - 2].is_string = false;stack[sp - 2].type=ValueType::Single;
                stack[sp - 2].number =
                    (op.code == OpCode::AND_NUM
                        ? (stack[sp - 2].number != 0.0 &&
                           stack[sp - 1].number != 0.0)
                        : (stack[sp - 2].number != 0.0 ||
                           stack[sp - 1].number != 0.0))
                    ? -1.0 : 0.0;
                --sp;
                break;

            case OpCode::NOT_NUM_JZ: {
                if (sp == 0)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                const bool result = stack[--sp].number == 0.0;
                ++dispatch_count;
                if (!result) {
                    if (op.a < 0 ||
                        static_cast<std::size_t>(op.a) >= program.code_count) {
                        VM_ERROR(program, op_pc, "BAD JUMP TARGET");
                    }
                    pc = op.a;
                } else {
                    ++pc;
                }
                break;
            }

            case OpCode::AND_NUM_JZ:
            case OpCode::OR_NUM_JZ: {
                if (sp < 2)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");

                const bool lhs = stack[sp - 2].number != 0.0;
                const bool rhs = stack[sp - 1].number != 0.0;
                const bool result =
                    op.code == OpCode::AND_NUM_JZ
                        ? (lhs && rhs)
                        : (lhs || rhs);

                sp -= 2;
                ++dispatch_count;
                if (!result) {
                    if (op.a < 0 ||
                        static_cast<std::size_t>(op.a) >= program.code_count) {
                        VM_ERROR(program, op_pc, "BAD JUMP TARGET");
                    }
                    pc = op.a;
                } else {
                    ++pc;
                }
                break;
            }

            case OpCode::CEQ:
            case OpCode::CNE:
            case OpCode::CLT:
            case OpCode::CLE:
            case OpCode::CGT:
            case OpCode::CGE: {
                Value b;
                Value a;

                if (!pop(b) || !pop(a))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");

                int cmp = 0;

                if (!a.is_string && !b.is_string) {
                    if (a.number < b.number) cmp = -1;
                    else if (a.number > b.number) cmp = 1;
                } else {
                    char an[48] = {};
                    char bn[48] = {};
                    cmp = std::strcmp(
                        value_text(a, an, sizeof(an)),
                        value_text(b, bn, sizeof(bn))
                    );
                }

                bool result = false;

                if (op.code == OpCode::CEQ) result = cmp == 0;
                else if (op.code == OpCode::CNE) result = cmp != 0;
                else if (op.code == OpCode::CLT) result = cmp < 0;
                else if (op.code == OpCode::CLE) result = cmp <= 0;
                else if (op.code == OpCode::CGT) result = cmp > 0;
                else if (op.code == OpCode::CGE) result = cmp >= 0;

                if (static_cast<std::size_t>(pc) < program.code_count &&
                    program.code[pc].code == OpCode::JZ) {
                    const Op& jz = program.code[pc];

                    if (!result) {
                        if (jz.a < 0 ||
                            static_cast<std::size_t>(jz.a) >=
                                program.code_count) {
                            VM_ERROR(
                                program, op_pc, "BAD JUMP TARGET"
                            );
                        }
                        pc = jz.a;
                    } else {
                        ++dispatch_count;
                        ++pc;
                    }
                    break;
                }

                if (!push(truth(result)))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");
                break;
            }

            case OpCode::NOT: {
                Value value;
                if (!pop(value))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (value.is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");

                const bool result = value.number == 0.0;

                if (static_cast<std::size_t>(pc) < program.code_count &&
                    program.code[pc].code == OpCode::JZ) {
                    const Op& jz = program.code[pc];
                    if (!result) {
                        if (jz.a < 0 ||
                            static_cast<std::size_t>(jz.a) >= program.code_count)
                            VM_ERROR(program, op_pc, "BAD JUMP TARGET");
                        pc = jz.a;
                    } else {
                        ++dispatch_count;
                        ++pc;
                    }
                    break;
                }

                if (!push(truth(result)))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");
                break;
            }

            case OpCode::AND:
            case OpCode::OR: {
                Value b;
                Value a;

                if (!pop(b) || !pop(a))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (a.is_string || b.is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");

                const bool av = a.number != 0.0;
                const bool bv = b.number != 0.0;
                const bool result =
                    op.code == OpCode::AND ? (av && bv) : (av || bv);

                if (static_cast<std::size_t>(pc) < program.code_count &&
                    program.code[pc].code == OpCode::JZ) {
                    const Op& jz = program.code[pc];

                    if (!result) {
                        if (jz.a < 0 ||
                            static_cast<std::size_t>(jz.a) >= program.code_count)
                            VM_ERROR(program, op_pc, "BAD JUMP TARGET");
                        pc = jz.a;
                    } else {
                        ++dispatch_count;
                        ++pc;
                    }
                    break;
                }

                if (!push(truth(result)))
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");
                break;
            }

            case OpCode::IDIV_NUM:
            case OpCode::SHL_NUM:
            case OpCode::SHR_NUM:
            case OpCode::BXOR_NUM: {
                if (sp < 2)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (stack[sp - 2].is_string || stack[sp - 1].is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");
                BasicNumber result = 0.0f;
                if (const char* error = evaluate_integer_numeric(
                        op.code, stack[sp - 2].number, stack[sp - 1].number, result))
                    VM_ERROR(program, op_pc, error);
                --sp;
                stack[sp - 1].number = result;
                break;
            }

            case OpCode::FN0_NUM: {
                BasicNumber result = 0.0;

                if (op.a == FnId::PI) {
                    result = 3.14159265358979323846;
                } else if (op.a == FnId::RND) {
                    result = random_unit();
                } else if (op.a == FnId::TIMER) {
                    result =
                        static_cast<BasicNumber>(
                            to_ms_since_boot(get_absolute_time())
                        ) / 1000.0;
                } else {
                    VM_ERROR(
                        program,
                        op_pc,
                        "BAD NUMERIC FUNCTION"
                    );
                }

                if (!push_single(result)) {
                    VM_ERROR(program, op_pc, "STACK OVERFLOW");
                }
                break;
            }

            case OpCode::FN1_NUM: {
                if (sp == 0)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (stack[sp - 1].is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");

                const BasicNumber x = stack[sp - 1].number;
                BasicNumber result = 0.0;

                switch (op.a) {
                    case FnId::ABS:
                        result = std::fabs(x);
                        break;
                    case FnId::INT:
                        result = std::floor(x);
                        break;
                    case FnId::SIN:
                        result = std::sin(x);
                        break;
                    case FnId::COS:
                        result = std::cos(x);
                        break;
                    case FnId::TAN:
                        result = std::tan(x);
                        break;
                    case FnId::SQR:
                        if (x < 0.0)
                            VM_ERROR(
                                program,
                                op_pc,
                                "DOMAIN ERROR"
                            );
                        result = std::sqrt(x);
                        break;
                    case FnId::ATN:
                        result = std::atan(x);
                        break;
                    case FnId::LOG:
                    case FnId::LN:
                    case FnId::ASIN:
                    case FnId::ACOS:
                        if (!evaluate_extended_unary(op.a, x, result))
                            VM_ERROR(program, op_pc, "DOMAIN ERROR");
                        break;
                    case FnId::EXP:
                        result = std::exp(x);
                        break;
                    case FnId::RAD:
                        result = x * 3.14159265358979323846 / 180.0;
                        break;
                    case FnId::DEG:
                        result = x * 180.0 / 3.14159265358979323846;
                        break;
                    case FnId::SGN:
                        result = x > 0.0 ? 1.0 : (x < 0.0 ? -1.0 : 0.0);
                        break;
                    case FnId::RNDI: {
                        int n = static_cast<int>(x);
                        if (n < 0) n = 0;
                        result =
                            n == 0
                                ? 0.0
                                : static_cast<BasicNumber>(
                                      next_random() %
                                      (static_cast<std::uint32_t>(n) + 1u)
                                  );
                        break;
                    }
                    default:
                        VM_ERROR(
                            program,
                            op_pc,
                            "BAD NUMERIC FUNCTION"
                        );
                }

                stack[sp - 1].number = result;
                break;
            }

            case OpCode::FN2_NUM: {
                if (sp < 2)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (stack[sp - 2].is_string || stack[sp - 1].is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");

                const BasicNumber a = stack[sp - 2].number;
                const BasicNumber b = stack[sp - 1].number;
                BasicNumber result = 0.0;

                if (op.a == FnId::MIN) {
                    result = a < b ? a : b;
                } else if (op.a == FnId::MAX) {
                    result = a > b ? a : b;
                } else if (op.a == FnId::ATAN2) {
                    if (!evaluate_atan2(a, b, result))
                        VM_ERROR(program, op_pc, "DOMAIN ERROR");
                } else {
                    VM_ERROR(
                        program,
                        op_pc,
                        "BAD NUMERIC FUNCTION"
                    );
                }

                --sp;
                stack[sp - 1].is_string = false;stack[sp - 1].type=ValueType::Single;
                stack[sp - 1].number = result;
                break;
            }

            case OpCode::FN3_NUM: {
                if (sp < 3)
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (stack[sp - 3].is_string ||
                    stack[sp - 2].is_string ||
                    stack[sp - 1].is_string) {
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");
                }

                if (op.a != FnId::CLAMP) {
                    VM_ERROR(
                        program,
                        op_pc,
                        "BAD NUMERIC FUNCTION"
                    );
                }

                BasicNumber x = stack[sp - 3].number;
                const BasicNumber lo = stack[sp - 2].number;
                const BasicNumber hi = stack[sp - 1].number;
                if (x < lo) x = lo;
                if (x > hi) x = hi;

                sp -= 2;
                stack[sp - 1].is_string = false;stack[sp - 1].type=ValueType::Single;
                stack[sp - 1].number = x;
                break;
            }

            case OpCode::CALL_TYPED:
            case OpCode::CALLFN: {
                if (op.a == FnId::INPUT) {
                    const int slot = op.b;

                    if (slot < 0 ||
                        static_cast<std::size_t>(slot) >= program.symbol_count) {
                        VM_ERROR(program, op_pc, "BAD INPUT VARIABLE");
                    }

                    char input[192] = {};
                    LineEditor::read_input(input, sizeof(input),program.symbols[slot].is_string ?
                        InputContext::ProgramText : InputContext::ProgramNumber);
                    if(LineEditor::last_cancelled())VM_ERROR(program,op_pc,"BREAK");

                    if (program.symbols[slot].is_string) {
                        utf8::copy(strings_[slot],sizeof(strings_[slot]),input);
                        string_class[slot]=0;
                    } else {
                        char* end = nullptr;
                        const BasicNumber value = std::strtof(input, &end);

                        while (end && (*end == ' ' || *end == '\t')) ++end;

                        if (!end || end == input || *end != '\0') {
                            VM_ERROR(program, op_pc, "REDO FROM START");
                        }

                        numbers_[slot] = value;
                    }
                    break;
                }

                int argc = op.b;
                const bool line_shorthand =
                    op.a == FnId::GLINE && (argc & (1 << 30)) != 0;
                if (line_shorthand) argc &= ~(1 << 30);

                if (argc < 0 || argc > 8)
                    VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                Value args[8] = {};
                for (int i = argc - 1; i >= 0; --i) {
                    if (!pop(args[i]))
                        VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                }

                if(op.a==FnId::FORMATS) {
                    if(argc!=2)VM_ERROR(program,op_pc,"ARGUMENT COUNT");
                    if(args[0].is_string||!args[1].is_string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                    char* dst=scratch_buffer();
                    if(auto error=format_numeric(args[0].numeric(),args[1].string,dst,kScratchSize))VM_ERROR(program,op_pc,error);
                    if(!push_string(dst))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                    break;
                }
                bool typed=op.code==OpCode::CALL_TYPED;
                for(int i=0;i<argc;++i)typed=typed||args[i].type==ValueType::Double||args[i].type==ValueType::Integer;
                if(typed&&(typed_math_function(op.a)||op.a==FnId::CDBL||op.a==FnId::CSNG||op.a==FnId::CINT)) {
                    NumericValue numeric_args[8];
                    for(int i=0;i<argc;++i) {
                        if(args[i].is_string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                        numeric_args[i]=args[i].numeric();
                    }
                    NumericValue result;const char* error=nullptr;
                    if(op.a==FnId::CDBL||op.a==FnId::CSNG||op.a==FnId::CINT) {
                        if(argc!=1)VM_ERROR(program,op_pc,"ARGUMENT COUNT");
                        error=convert_numeric(numeric_args[0],op.a==FnId::CDBL?ValueType::Double:
                            op.a==FnId::CSNG?ValueType::Single:ValueType::Integer,result);
                    } else error=evaluate_typed_math(op.a,numeric_args,argc,op.code==OpCode::CALL_TYPED&&op.flags,numeric_args[0]);
                    if(error)VM_ERROR(program,op_pc,error);
                    if(typed_math_function(op.a))result=numeric_args[0];
                    if(!push_numeric(result))VM_ERROR(program,op_pc,push_error());
                    break;
                }
                // Preserve typed formatting before the legacy platform/string
                // argument adapter narrows numeric inputs to its Single API.
                if(typed&&op.a==FnId::STRS) {
                    if(argc!=1)VM_ERROR(program,op_pc,"ARGUMENT COUNT");
                    char temp[48];char* dst=scratch_buffer();
                    std::snprintf(dst,kScratchSize,"%s",value_text(args[0],temp,sizeof(temp)));
                    if(!push_string(dst))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                    break;
                }
                if(op.code==OpCode::CALL_TYPED&&op.flags&&op.a==FnId::VAL) {
                    if(argc!=1)VM_ERROR(program,op_pc,"ARGUMENT COUNT");
                    char temp[48];const char* text=value_text(args[0],temp,sizeof(temp));
                    char* end=nullptr;const double n=std::strtod(text,&end);
                    if(end==text)VM_ERROR(program,op_pc,"BAD NUMBER");
                    if(!push_numeric(NumericValue::db(n)))VM_ERROR(program,op_pc,push_error());
                    break;
                }
                for(int i=0;i<argc;++i)if(!args[i].is_string&&args[i].type!=ValueType::Single) {
                    const auto n=args[i].single();std::int32_t checked=0;
                    if(!basic_to_int32(n,checked))VM_ERROR(program,op_pc,"INTEGER RANGE ERROR");
                    args[i]=Value::num(n);
                }

                auto arg_num = [&](int i, BasicNumber& value) -> bool {
                    if (i < 0 || i >= argc || args[i].is_string) return false;
                    value = args[i].number;
                    return true;
                };

                auto arg_text = [&](int i, char* temp, std::size_t size) -> const char* {
                    if (i < 0 || i >= argc) return "";
                    return value_text(args[i], temp, size);
                };

                switch (op.a) {
                    case FnId::ABS:
                    case FnId::INT:
                    case FnId::SIN:
                    case FnId::COS:
                    case FnId::TAN:
                    case FnId::SQR:
                    case FnId::ATN:
                    case FnId::LOG:
                    case FnId::LN:
                    case FnId::ASIN:
                    case FnId::ACOS:
                    case FnId::EXP:
                    case FnId::RAD:
                    case FnId::DEG:
                    case FnId::SGN: {
                        if (argc != 1 || args[0].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        const BasicNumber x = args[0].number;
                        BasicNumber result = 0.0;

                        if (op.a == FnId::ABS) result = std::fabs(x);
                        else if (op.a == FnId::INT) result = std::floor(x);
                        else if (op.a == FnId::SIN) result = std::sin(x);
                        else if (op.a == FnId::COS) result = std::cos(x);
                        else if (op.a == FnId::TAN) result = std::tan(x);
                        else if (op.a == FnId::SQR) {
                            if (x < 0.0)
                                VM_ERROR(program, op_pc, "DOMAIN ERROR");
                            result = std::sqrt(x);
                        } else if (op.a == FnId::ATN) result = std::atan(x);
                        else if (op.a == FnId::LOG || op.a == FnId::LN ||
                                 op.a == FnId::ASIN || op.a == FnId::ACOS) {
                            if (!evaluate_extended_unary(op.a, x, result))
                                VM_ERROR(program, op_pc, "DOMAIN ERROR");
                        } else if (op.a == FnId::EXP) result = std::exp(x);
                        else if (op.a == FnId::RAD) result = x * 3.14159265358979323846 / 180.0;
                        else if (op.a == FnId::DEG) result = x * 180.0 / 3.14159265358979323846;
                        else result = x > 0.0 ? 1.0 : (x < 0.0 ? -1.0 : 0.0);

                        if (!push_single(result))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::ATAN2: {
                        if (argc != 2 || args[0].is_string || args[1].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        BasicNumber result = 0.0f;
                        if (!evaluate_atan2(args[0].number, args[1].number, result))
                            VM_ERROR(program, op_pc, "DOMAIN ERROR");
                        if (!push_single(result))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::MIN:
                    case FnId::MAX: {
                        if (argc != 2 || args[0].is_string || args[1].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        const BasicNumber result =
                            op.a == FnId::MIN
                                ? (args[0].number < args[1].number ? args[0].number : args[1].number)
                                : (args[0].number > args[1].number ? args[0].number : args[1].number);

                        if (!push_single(result))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::CLAMP: {
                        if (argc != 3 ||
                            args[0].is_string ||
                            args[1].is_string ||
                            args[2].is_string) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        BasicNumber x = args[0].number;
                        if (x < args[1].number) x = args[1].number;
                        if (x > args[2].number) x = args[2].number;

                        if (!push_single(x))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::PI:
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        if (!push_single(3.14159265358979323846))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;

                    case FnId::RND:
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        if (!push_single(random_unit()))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;

                    case FnId::RNDI: {
                        if (argc != 1 || args[0].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        int n = static_cast<int>(args[0].number);
                        if (n < 0) n = 0;

                        const int result =
                            n == 0 ? 0 :
                            static_cast<int>(next_random() % (static_cast<std::uint32_t>(n) + 1u));

                        if (!push_single(result))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::TIMER:
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        if (!push_single(
                                static_cast<BasicNumber>(to_ms_since_boot(get_absolute_time())) / 1000.0
                            )) {
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        }
                        break;

                    case FnId::INKEY: {
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        const platform::RuntimeKeyResult key =
                            platform::poll_runtime_key();
                        if (key.type == platform::RuntimeKeyType::Break) {
                            VM_ERROR(program, op_pc, "BREAK");
                        }
                        const BasicNumber value =
                            key.type == platform::RuntimeKeyType::Key
                                ? static_cast<BasicNumber>(key.code)
                                : 0.0;
                        if (!push_single(value))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::I2CREAD: { if(argc!=2||args[0].is_string||args[1].is_string)VM_ERROR(program,op_pc,"ARGUMENT COUNT");const int a=static_cast<int>(args[0].number),r=static_cast<int>(args[1].number);if(a<8||a>0x77)VM_ERROR(program,op_pc,"BAD I2C ADDRESS");if(r<0||r>255)VM_ERROR(program,op_pc,"BAD I2C REGISTER");std::uint8_t v=0;const auto e=platform::external_i2c_read(static_cast<std::uint8_t>(a),static_cast<std::uint8_t>(r),v);if(e!=platform::I2cResult::Ok)VM_ERROR(program,op_pc,platform::i2c_result_text(e));if(!push_single(static_cast<BasicNumber>(v)))VM_ERROR(program,op_pc,"STACK OVERFLOW");break; }
                    case FnId::I2CWRITE: { if(argc!=3||args[0].is_string||args[1].is_string||args[2].is_string)VM_ERROR(program,op_pc,"ARGUMENT COUNT");const int a=static_cast<int>(args[0].number),r=static_cast<int>(args[1].number),v=static_cast<int>(args[2].number);if(a<8||a>0x77)VM_ERROR(program,op_pc,"BAD I2C ADDRESS");if(r<0||r>255||v<0||v>255)VM_ERROR(program,op_pc,"BAD I2C VALUE");const auto e=platform::external_i2c_write(static_cast<std::uint8_t>(a),static_cast<std::uint8_t>(r),static_cast<std::uint8_t>(v));if(e!=platform::I2cResult::Ok)VM_ERROR(program,op_pc,platform::i2c_result_text(e));break; }
                    case FnId::I2CSCAN: {
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        std::uint8_t addresses[112] = {};
                        const int count =
                            platform::external_i2c_scan(addresses, 112);
                        platform::put_string("I2C0 GP4/GP5 100kHz\r\n");
                        for (int i = 0; i < count; ++i) {
                            char address[8] = {};
                            std::snprintf(
                                address,
                                sizeof(address),
                                "%02X\r\n",
                                static_cast<unsigned>(addresses[i])
                            );
                            platform::put_string(address);
                        }
                        char summary[24] = {};
                        std::snprintf(
                            summary,
                            sizeof(summary),
                            "%d DEVICE(S)\r\n",
                            count
                        );
                        platform::put_string(summary);
                        break;
                    }
                    case FnId::BEEP: {
                        if (argc != 2 || args[0].is_string || args[1].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        if (!platform::audio_beep(
                                static_cast<int>(args[0].number),
                                static_cast<int>(args[1].number))) {
                            VM_ERROR(
                                program, op_pc, platform::audio_last_error());
                        }
                        break;
                    }

                    case FnId::PLAY: {
                        if (argc < 1 || argc > 3)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        const char* voices[3] = {};
                        for (int i = 0; i < argc; ++i) {
                            if (!args[i].is_string)
                                VM_ERROR(program, op_pc, "TYPE MISMATCH");
                            voices[i] = args[i].string;
                        }
                        if (!platform::audio_play_mml(voices, argc))
                            VM_ERROR(
                                program, op_pc, platform::audio_last_error());
                        break;
                    }

                    case FnId::PLAYSTOP:
                    case FnId::WAVSTOP:
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        platform::audio_stop();
                        break;

                    case FnId::PLAYPAUSE:
                    case FnId::WAVPAUSE:
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        platform::audio_pause();
                        break;

                    case FnId::PLAYRESUME:
                    case FnId::WAVRESUME:
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        platform::audio_resume();
                        break;

                    case FnId::PLAYWAIT:
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        while (platform::audio_playing()) {
                            platform::audio_service();
                            if (platform::break_requested())
                                VM_ERROR(program, op_pc, "BREAK");
                            platform::sleep_millis(1);
                        }
                        break;

                    case FnId::PLAYING:
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        if (!push_single(
                                platform::audio_playing() ? 1.0f : 0.0f)) {
                            VM_ERROR(
                                program, op_pc, "STACK OVERFLOW");
                        }
                        break;

                    case FnId::WAVPLAY:
                        if (argc != 1 || !args[0].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        if (!platform::audio_wavplay(args[0].string))
                            VM_ERROR(
                                program, op_pc, platform::audio_last_error());
                        break;

                    case FnId::RANDOMIZE:
                        if (argc > 1 || (argc == 1 && args[0].is_string))
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        if (argc == 1) {
                            random_state_ =
                                static_cast<std::uint32_t>(args[0].number);
                        } else {
                            random_state_ =
                                static_cast<std::uint32_t>(
                                    to_us_since_boot(get_absolute_time())
                                );
                        }

                        if (random_state_ == 0) random_state_ = 1;
                        break;

                    case FnId::STRS: {
                        if (argc != 1)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        char temp[48] = {};
                        const char* text = arg_text(0, temp, sizeof(temp));
                        char* dst = scratch_buffer();
                        std::snprintf(dst, kScratchSize, "%s", text);

                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::VAL: {
                        if (argc != 1)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        char temp[48] = {};
                        const char* text = arg_text(0, temp, sizeof(temp));
                        char* end = nullptr;
                        const BasicNumber value = std::strtof(text, &end);

                        if (end == text) {
                            if (!push_single(0.0))
                                VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        } else if (!push_single(value)) {
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        }
                        break;
                    }

                    case FnId::ERR:
                    case FnId::ERL:
                        if(argc)VM_ERROR(program,op_pc,"ARGUMENT COUNT");
                        if(!push(Value::in(op.a==FnId::ERR?static_cast<int>(error_context.code):error_context.line)))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                        break;
                    case FnId::LEN:
                    case FnId::ASC: {
                        if (argc != 1)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        char temp[48] = {};
                        const char* text = arg_text(0, temp, sizeof(temp));
                        const auto bytes=std::strlen(text);
                        const auto first=op.a==FnId::ASC?utf8::decode(text,bytes):utf8::Character{0,0,true};
                        if(op.a==FnId::ASC&&first.valid&&first.bytes>1)VM_ERROR(program,op_pc,"ASC REQUIRES 8BIT CHARACTER");
                        const BasicNumber result =
                            op.a == FnId::LEN
                                ? static_cast<BasicNumber>(string_non_ascii(text,bytes)?utf8::count(text,bytes):bytes)
                                : static_cast<BasicNumber>(
                                    *text ? static_cast<unsigned char>(*text) : 0
                                );

                        if (!push_single(result))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::CHRS: {
                        if (argc != 1 || args[0].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        char* dst = scratch_buffer();
                        std::int32_t code=0;
                        if(!args[0].subscript(code))VM_ERROR(program,op_pc,"BAD STRING POSITION");
                        dst[0]=static_cast<char>(code&0xff);
                        dst[1] = '\0';

                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::LEFTS:
                    case FnId::RIGHTS: {
                        if (argc != 2 || args[1].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        char temp[48] = {};
                        const char* text = arg_text(0, temp, sizeof(temp));
                        const std::size_t bytes=std::strlen(text);
                        const bool unicode=string_non_ascii(text,bytes);
                        const auto len=unicode?utf8::count(text,bytes):bytes;
                        std::int32_t count=0;if(!args[1].subscript(count))VM_ERROR(program,op_pc,"BAD STRING POSITION");
                        if(count<0)count=0;
                        const auto take=std::min(std::size_t(count),len);
                        const auto start=op.a==FnId::LEFTS?0:unicode?utf8::offset(text,bytes,len-take):len-take;
                        const auto end=(unicode?utf8::offset(text+start,bytes-start,take):take)+start;
                        char* dst=scratch_buffer();const auto n=utf8::prefix(text+start,end-start,kScratchSize-1);
                        std::memcpy(dst,text+start,n);dst[n]=0;

                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::MIDS: {
                        if ((argc != 2 && argc != 3) ||
                            args[1].is_string ||
                            (argc == 3 && args[2].is_string)) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        char temp[48] = {};
                        const char* text = arg_text(0, temp, sizeof(temp));
                        const auto bytes=std::strlen(text);
                        const bool unicode=string_non_ascii(text,bytes);
                        const auto len=unicode?utf8::count(text,bytes):bytes;
                        std::int32_t start=0,count=static_cast<std::int32_t>(len);
                        if(!args[1].subscript(start)||(argc==3&&!args[2].subscript(count)))VM_ERROR(program,op_pc,"BAD STRING POSITION");
                        if(start<1)start=1;
                        if(count<0)count=0;
                        const auto begin=unicode?utf8::offset(text,bytes,std::size_t(start-1)):std::min(bytes,std::size_t(start-1));
                        const auto end=(unicode?utf8::offset(text+begin,bytes-begin,std::size_t(count)):std::min(bytes-begin,std::size_t(count)))+begin;
                        char* dst=scratch_buffer();const auto n=utf8::prefix(text+begin,end-begin,kScratchSize-1);
                        std::memcpy(dst,text+begin,n);dst[n]=0;

                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::SPC:
                    case FnId::TAB: {
                        if (argc != 1 || args[0].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        int count = 0;

                        if (op.a == FnId::SPC) {
                            count = static_cast<int>(args[0].number);
                        } else {
                            const int target = static_cast<int>(args[0].number);
                            const int current = platform::cursor_column() + 1;
                            count = target > current ? target - current : 0;
                        }

                        if (count < 0) count = 0;
                        if (count >= static_cast<int>(kScratchSize))
                            count = static_cast<int>(kScratchSize) - 1;

                        char* dst = scratch_buffer();
                        std::memset(dst, ' ', static_cast<std::size_t>(count));
                        dst[count] = '\0';

                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }
                    case FnId::DATES:
                    case FnId::TIMES: {
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        platform::DateTime value;
                        if (!platform::get_datetime(value))
                            VM_ERROR(program, op_pc, "RTC NOT AVAILABLE");
                        char* dst = scratch_buffer();
                        if (op.a == FnId::DATES)
                            std::snprintf(dst, kScratchSize, "%04d-%02d-%02d",
                                value.year, value.month, value.day);
                        else
                            std::snprintf(dst, kScratchSize, "%02d:%02d:%02d",
                                value.hour, value.minute, value.second);
                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }
                    case FnId::TRIMS:
                    case FnId::LTRIMS:
                    case FnId::RTRIMS: {
                        if (argc != 1)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        if (!args[0].is_string)
                            VM_ERROR(program, op_pc, "TYPE MISMATCH");
                        const char* first = args[0].string ? args[0].string : "";
                        const char* last = first + std::strlen(first);
                        if (op.a != FnId::RTRIMS)
                            while (first < last && std::isspace(static_cast<unsigned char>(*first))) ++first;
                        if (op.a != FnId::LTRIMS)
                            while (last > first && std::isspace(static_cast<unsigned char>(last[-1]))) --last;
                        const auto length = static_cast<std::size_t>(last - first);
                        if (length >= kScratchSize)
                            VM_ERROR(program, op_pc, "STRING TOO LONG");
                        // Construct before rotating scratch; an argument may own
                        // the slot that the next scratch_buffer() will reuse.
                        char result[kScratchSize];
                        std::memcpy(result, first, length); result[length] = 0;
                        char* dst = scratch_buffer();
                        std::memcpy(dst, result, length + 1);
                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }
                    case FnId::REPLACES: {
                        if (argc != 3)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        if (!args[0].is_string || !args[1].is_string || !args[2].is_string)
                            VM_ERROR(program, op_pc, "TYPE MISMATCH");
                        const char* source = args[0].string ? args[0].string : "";
                        const char* find = args[1].string ? args[1].string : "";
                        const char* replacement = args[2].string ? args[2].string : "";
                        const auto find_length = std::strlen(find);
                        const auto replacement_length = std::strlen(replacement);
                        char result[kScratchSize]; std::size_t used = 0;
                        while (*source) {
                            const bool match = find_length && std::strncmp(source, find, find_length) == 0;
                            const auto take = match ? replacement_length : 1u;
                            if (take > kScratchSize - 1 - used)
                                VM_ERROR(program, op_pc, "STRING TOO LONG");
                            std::memcpy(result + used, match ? replacement : source, take);
                            used += take; source += match ? find_length : 1u;
                        }
                        result[used] = 0;
                        char* dst = scratch_buffer(); std::memcpy(dst, result, used + 1);
                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }
                    case FnId::SPACES: {
                        if (argc != 1)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        if (args[0].is_string)
                            VM_ERROR(program, op_pc, "TYPE MISMATCH");
                        const auto count = args[0].number;
                        if (!std::isfinite(count) || count < 0 || count >= kScratchSize)
                            VM_ERROR(program, op_pc, "BAD COUNT");
                        const auto length = static_cast<std::size_t>(count);
                        char* dst = scratch_buffer();
                        std::memset(dst, ' ', length); dst[length] = 0;
                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }
                    case FnId::STRINGS: {
                        if ((argc != 1 && argc != 2) ||
                            args[0].is_string) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        int count = static_cast<int>(args[0].number);
                        if (count < 0) count = 0;
                        if (count >= static_cast<int>(kScratchSize))
                            count = static_cast<int>(kScratchSize) - 1;

                        char ch = ' ';

                        if (argc == 2) {
                            if (args[1].is_string) {
                                ch = (args[1].string && args[1].string[0])
                                    ? args[1].string[0]
                                    : ' ';
                            } else {
                                ch = static_cast<char>(
                                    static_cast<int>(args[1].number) & 0xff
                                );
                            }
                        }

                        char* dst = scratch_buffer();
                        std::memset(dst, ch, static_cast<std::size_t>(count));
                        dst[count] = '\0';

                        if (!push_string(dst))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::INSTR: {
                        if (argc != 2 && argc != 3)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        std::int32_t start = 1;
                        int hay_index = 0;
                        int needle_index = 1;

                        if (argc == 3) {
                            if (args[0].is_string)
                                VM_ERROR(program, op_pc, "TYPE MISMATCH");
                            if(!args[0].subscript(start))VM_ERROR(program,op_pc,"BAD STRING POSITION");
                            hay_index = 1;
                            needle_index = 2;
                        }

                        char hay_temp[48] = {};
                        char needle_temp[48] = {};
                        const char* hay =
                            arg_text(hay_index, hay_temp, sizeof(hay_temp));
                        const char* needle =
                            arg_text(needle_index, needle_temp, sizeof(needle_temp));

                        if (start < 1) start = 1;

                        const std::size_t hay_len=std::strlen(hay),needle_len=std::strlen(needle);
                        const bool unicode=string_non_ascii(hay,hay_len);
                        const auto chars=unicode?utf8::count(hay,hay_len):hay_len;
                        BasicNumber result=0;
                        if(!unicode) {
                            if(std::size_t(start-1)<=hay_len) {
                                const char* found=std::strstr(hay+start-1,needle);
                                if(found)result=static_cast<BasicNumber>(found-hay+1);
                            }
                        } else if(std::size_t(start-1)<=chars) {
                            auto pos=utf8::offset(hay,hay_len,std::size_t(start-1));
                            auto index=std::size_t(start);
                            for(;;) {
                                if(needle_len<=hay_len-pos&&!std::memcmp(hay+pos,needle,needle_len)) {
                                    // A substring must finish on a character boundary.
                                    auto end=pos;while(end<pos+needle_len)end=utf8::next(hay,hay_len,end);
                                    if(end==pos+needle_len){result=static_cast<BasicNumber>(index);break;}
                                }
                                if(pos==hay_len)break;
                                pos=utf8::next(hay,hay_len,pos);++index;
                            }
                        }

                        if (!push_single(result))
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        break;
                    }

                    case FnId::LOCATE: {
                        if (argc != 2 ||
                            args[0].is_string ||
                            args[1].is_string) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        int col = static_cast<int>(args[0].number) - 1;
                        int row = static_cast<int>(args[1].number) - 1;
                        platform::set_cursor_position(col, row);
                        break;
                    }

                    case FnId::SCREEN: {
                        int w = 640;
                        int h = 480;

                        if (argc == 2 &&
                            !args[0].is_string &&
                            !args[1].is_string) {
                            w = static_cast<int>(args[0].number);
                            h = static_cast<int>(args[1].number);
                        } else if (argc != 0) {
                            VM_ERROR(
                                program,
                                op_pc,
                                "SCREEN: ARGUMENT COUNT"
                            );
                        }

                        if (w <= 0 || h <= 0) {
                            VM_ERROR(
                                program,
                                op_pc,
                                "SCREEN: BAD SIZE"
                            );
                        }

                        configure_virtual_screen(w, h);
                        break;
                    }

                    case FnId::GCLS:
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        platform::graphics_clear(0x000000);
                        break;

                    case FnId::GCOLOR: {
                        std::uint32_t color = 0xffffff;

                        if (argc == 1 && !args[0].is_string) {
                            color = palette(static_cast<int>(args[0].number));
                        } else if (argc == 3 &&
                                   !args[0].is_string &&
                                   !args[1].is_string &&
                                   !args[2].is_string) {
                            int r = static_cast<int>(args[0].number);
                            int g = static_cast<int>(args[1].number);
                            int b = static_cast<int>(args[2].number);
                            if (r < 0) r = 0; if (r > 255) r = 255;
                            if (g < 0) g = 0; if (g > 255) g = 255;
                            if (b < 0) b = 0; if (b > 255) b = 255;
                            color =
                                (static_cast<std::uint32_t>(r) << 16) |
                                (static_cast<std::uint32_t>(g) << 8) |
                                static_cast<std::uint32_t>(b);
                        } else {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        platform::set_graphics_color(color);
                        break;
                    }

                    case FnId::GCOLORHSV: {
                        if (argc != 3 ||
                            args[0].is_string ||
                            args[1].is_string ||
                            args[2].is_string) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        BasicNumber h = std::fmod(args[0].number, 360.0);
                        if (h < 0.0) h += 360.0;
                        BasicNumber s = args[1].number;
                        BasicNumber v = args[2].number;
                        if (s < 0.0) s = 0.0; if (s > 1.0) s = 1.0;
                        if (v < 0.0) v = 0.0; if (v > 1.0) v = 1.0;

                        const BasicNumber c = v * s;
                        const BasicNumber x =
                            c * (1.0 - std::fabs(std::fmod(h / 60.0, 2.0) - 1.0));
                        const BasicNumber m = v - c;

                        BasicNumber r = 0.0;
                        BasicNumber g = 0.0;
                        BasicNumber b = 0.0;

                        if (h < 60.0) { r = c; g = x; }
                        else if (h < 120.0) { r = x; g = c; }
                        else if (h < 180.0) { g = c; b = x; }
                        else if (h < 240.0) { g = x; b = c; }
                        else if (h < 300.0) { r = x; b = c; }
                        else { r = c; b = x; }

                        const int ri = static_cast<int>(std::round((r + m) * 255.0));
                        const int gi = static_cast<int>(std::round((g + m) * 255.0));
                        const int bi = static_cast<int>(std::round((b + m) * 255.0));

                        platform::set_graphics_color(
                            (static_cast<std::uint32_t>(ri) << 16) |
                            (static_cast<std::uint32_t>(gi) << 8) |
                            static_cast<std::uint32_t>(bi)
                        );
                        break;
                    }

                    case FnId::GPSET: {
                        if ((argc != 2 && argc != 3) ||
                            args[0].is_string ||
                            args[1].is_string ||
                            (argc == 3 && args[2].is_string)) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        const std::uint32_t old = platform::graphics_color();
                        if (argc == 3) {
                            platform::set_graphics_color(
                                palette(static_cast<int>(args[2].number))
                            );
                        }

                        platform::graphics_pixel(
                            map_graphics_x(args[0].number),
                            map_graphics_y(args[1].number)
                        );

                        if (argc == 3) platform::set_graphics_color(old);
                        break;
                    }

                    case FnId::GLINE: {
                        const bool has_color =
                            (!line_shorthand && argc == 5) ||
                            (line_shorthand && argc == 3);

                        if ((!line_shorthand && argc != 4 && argc != 5) ||
                            (line_shorthand && argc != 2 && argc != 3)) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        for (int i = 0; i < argc; ++i) {
                            if (args[i].is_string)
                                VM_ERROR(program, op_pc, "TYPE MISMATCH");
                        }

                        const std::uint32_t old = platform::graphics_color();
                        if (has_color) {
                            platform::set_graphics_color(
                                palette(static_cast<int>(args[argc - 1].number))
                            );
                        }

                        if (line_shorthand) {
                            platform::graphics_line_to(
                                map_graphics_x(args[0].number),
                                map_graphics_y(args[1].number)
                            );
                        } else {
                            platform::graphics_line(
                                map_graphics_x(args[0].number),
                                map_graphics_y(args[1].number),
                                map_graphics_x(args[2].number),
                                map_graphics_y(args[3].number)
                            );
                        }

                        if (has_color) platform::set_graphics_color(old);
                        break;
                    }

                    case FnId::GCIRCLE: {
                        if ((argc != 3 && argc != 4) ||
                            args[0].is_string ||
                            args[1].is_string ||
                            args[2].is_string ||
                            (argc == 4 && args[3].is_string)) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        const std::uint32_t old = platform::graphics_color();
                        if (argc == 4) {
                            platform::set_graphics_color(
                                palette(static_cast<int>(args[3].number))
                            );
                        }

                        platform::graphics_circle(
                            map_graphics_x(args[0].number),
                            map_graphics_y(args[1].number),
                            map_graphics_radius(args[2].number)
                        );

                        if (argc == 4) platform::set_graphics_color(old);
                        break;
                    }

                    case FnId::GBOX: {
                        if (argc < 4 || argc > 6)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");

                        for (int i = 0; i < argc; ++i) {
                            if (args[i].is_string)
                                VM_ERROR(program, op_pc, "TYPE MISMATCH");
                        }

                        bool filled = false;
                        bool has_color = false;

                        if (argc >= 5) filled = args[4].number != 0.0;
                        if (argc == 6) has_color = true;

                        const std::uint32_t old = platform::graphics_color();
                        if (has_color) {
                            platform::set_graphics_color(
                                palette(static_cast<int>(args[5].number))
                            );
                        }

                        platform::graphics_box(
                            map_graphics_x(args[0].number),
                            map_graphics_y(args[1].number),
                            map_graphics_x(args[2].number),
                            map_graphics_y(args[3].number),
                            filled
                        );

                        if (has_color) platform::set_graphics_color(old);
                        break;
                    }

                    case FnId::GPAINT: {
                        if ((argc != 2 && argc != 3) ||
                            args[0].is_string ||
                            args[1].is_string ||
                            (argc == 3 && args[2].is_string)) {
                            VM_ERROR(
                                program,
                                op_pc,
                                "PAINT: ARGUMENT COUNT"
                            );
                        }

                        const std::uint32_t old = platform::graphics_color();
                        if (argc == 3) {
                            platform::set_graphics_color(
                                palette(static_cast<int>(args[2].number))
                            );
                        }

                        const bool ok = platform::graphics_paint(
                            map_graphics_x(args[0].number),
                            map_graphics_y(args[1].number)
                        );

                        if (argc == 3) {
                            platform::set_graphics_color(old);
                        }

                        if (!ok) {
                            VM_ERROR(
                                program,
                                op_pc,
                                "PAINT FAILED"
                            );
                        }
                        break;
                    }

                    case FnId::GPOINT: {
                        if (argc != 2 ||
                            args[0].is_string ||
                            args[1].is_string) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }

                        if (!push(truth(
                                platform::graphics_point_nonblack(
                                    map_graphics_x(args[0].number),
                                    map_graphics_y(args[1].number)
                                )
                            ))) {
                            VM_ERROR(program, op_pc, "STACK OVERFLOW");
                        }
                        break;
                    }

                    case FnId::GFLUSH:
                        platform::graphics_flush();
                        break;

                    case FnId::GLOAD: {
                        if (argc != 1 && argc != 3)
                            VM_ERROR(program, op_pc, "LOADIMAGE: ARGUMENT COUNT");
                        if (!args[0].is_string)
                            VM_ERROR(program, op_pc, "LOADIMAGE: FILENAME REQUIRED");
                        int x = 0, y = 0;
                        if (argc == 3) {
                            for (int i = 1; i < 3; ++i) {
                                const double value = args[i].number;
                                if (args[i].is_string || !std::isfinite(value) ||
                                    value < -2147483648.0 || value > 2147483647.0)
                                    VM_ERROR(program, op_pc, "LOADIMAGE: BAD COORDINATE");
                            }
                            // Image I/O uses physical LCD pixels, like GSAVE;
                            // SCREEN virtual-coordinate scaling does not resize a BMP.
                            x = static_cast<int>(args[1].number);
                            y = static_cast<int>(args[2].number);
                        }
                        platform::graphics_flush();
                        if (!storage::load_image(args[0].string, x, y))
                            VM_ERROR(program, op_pc, storage::last_error());
                        break;
                    }

                    case FnId::GSAVE: {
                        if (argc != 1 && argc != 5) {
                            VM_ERROR(
                                program,
                                op_pc,
                                "SAVEIMAGE: ARGUMENT COUNT"
                            );
                        }
                        if (!args[0].is_string) {
                            VM_ERROR(
                                program,
                                op_pc,
                                "SAVEIMAGE: FILENAME REQUIRED"
                            );
                        }

                        int x1 = 0;
                        int y1 = 0;
                        int x2 = 319;
                        int y2 = 319;

                        if (argc == 5) {
                            for (int i = 1; i < 5; ++i) {
                                if (args[i].is_string || !std::isfinite(args[i].number) ||
                                    static_cast<double>(args[i].number) < -2147483648.0 ||
                                    static_cast<double>(args[i].number) > 2147483647.0) {
                                    VM_ERROR(
                                        program,
                                        op_pc,
                                        "SAVEIMAGE: BAD REGION"
                                    );
                                }
                            }
                            x1 = static_cast<int>(args[1].number);
                            y1 = static_cast<int>(args[2].number);
                            x2 = static_cast<int>(args[3].number);
                            y2 = static_cast<int>(args[4].number);
                        }

                        platform::graphics_flush();

                        if (!storage::save_screenshot(
                                args[0].string,
                                x1, y1, x2, y2
                            )) {
                            VM_ERROR(
                                program,
                                op_pc,
                                storage::last_error()
                            );
                        }
                        break;
                    }

                    case FnId::GSLEEP:
                        if (argc != 1 || args[0].is_string)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        {
                            const std::uint32_t duration =
                                args[0].number < 0.0
                                    ? 0u
                                    : static_cast<std::uint32_t>(args[0].number);
                            const std::uint32_t start =
                                platform::monotonic_millis();
                            while (static_cast<std::uint32_t>(
                                       platform::monotonic_millis() - start
                                   ) < duration) {
                                if (platform::break_requested()) {
                                    VM_ERROR(program, op_pc, "BREAK");
                                }
                                const std::uint32_t elapsed =
                                    platform::monotonic_millis() - start;
                                const std::uint32_t remaining =
                                    elapsed < duration ? duration - elapsed : 0u;
                                platform::sleep_millis(
                                    remaining < 10u ? remaining : 10u
                                );
                            }
                        }
                        break;

                    case FnId::PAUSE: {
                        if (argc != 0)
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        const platform::RuntimeKeyResult key =
                            platform::wait_runtime_key();
                        if (key.type == platform::RuntimeKeyType::Break) {
                            VM_ERROR(program, op_pc, "BREAK");
                        }
                        break;
                    }

                    case FnId::GLOCATE:
                        if (argc != 2 ||
                            args[0].is_string ||
                            args[1].is_string) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }
                        platform::graphics_text_locate(
                            map_graphics_x(args[0].number),
                            map_graphics_y(args[1].number)
                        );
                        break;

                    case FnId::GPRINT:
                        for (int i = 0; i < argc; ++i) {
                            char temp[48] = {};
                            platform::graphics_text_print(
                                arg_text(i, temp, sizeof(temp))
                            );
                        }
                        break;

                    case FnId::GDEF:
                        if (argc == 0) {
                            platform::graphics_define_clear();
                            break;
                        }
                        if (argc != 2 || !args[0].is_string || !args[1].is_string) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }
                        if (!args[0].string || std::strlen(args[0].string) != 1 ||
                            static_cast<unsigned char>(args[0].string[0]) < 0x20 ||
                            static_cast<unsigned char>(args[0].string[0]) > 0x7e) {
                            VM_ERROR(program, op_pc, "BAD GDEF CHARACTER");
                        }
                        if (!platform::graphics_define(
                                args[0].string[0],
                                args[1].string ? args[1].string : "")) {
                            VM_ERROR(program, op_pc, "BAD GDEF DATA");
                        }
                        break;

                    case FnId::GPALETTE:
                        if (argc == 0) {
                            platform::graphics_palette_reset();
                            break;
                        }
                        if ((argc != 2 && argc != 4)) {
                            VM_ERROR(program, op_pc, "ARGUMENT COUNT");
                        }
                        for (int i = 0; i < argc; ++i) {
                            if (args[i].is_string) {
                                VM_ERROR(program, op_pc, "TYPE MISMATCH");
                            }
                        }
                        {
                            const int index = static_cast<int>(args[0].number);
                            if (index < 1 || index > 255 ||
                                args[0].number != static_cast<BasicNumber>(index)) {
                                VM_ERROR(program, op_pc, "BAD PALETTE INDEX");
                            }
                            bool ok = false;
                            if (argc == 2) {
                                const std::int64_t rgb =
                                    static_cast<std::int64_t>(args[1].number);
                                ok = args[1].number == static_cast<BasicNumber>(rgb) &&
                                    rgb >= 0 && rgb <= 0xffffff &&
                                    platform::graphics_palette_rgb24(
                                        index, static_cast<std::uint32_t>(rgb));
                            } else {
                                const int red = static_cast<int>(args[1].number);
                                const int green = static_cast<int>(args[2].number);
                                const int blue = static_cast<int>(args[3].number);
                                ok = args[1].number == static_cast<BasicNumber>(red) &&
                                    args[2].number == static_cast<BasicNumber>(green) &&
                                    args[3].number == static_cast<BasicNumber>(blue) &&
                                    platform::graphics_palette_rgb(
                                        index, red, green, blue);
                            }
                            if (!ok) {
                                VM_ERROR(program, op_pc, "BAD PALETTE COLOR");
                            }
                        }
                        break;

                    default:
                        VM_ERROR(program, op_pc, "UNDEF'D FUNCTION");
                }

                break;
            }

            case OpCode::DUP:
                if(op.flags||op.s||op.a||op.b)VM_ERROR(program,op_pc,"BAD STACK OPERAND");
                if(!sp)VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                if(!push(stack[sp-1]))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                break;
            case OpCode::DROP:
                if(op.flags||op.s||op.a||op.b)VM_ERROR(program,op_pc,"BAD STACK OPERAND");
                if(!sp)VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                --sp;file_values.release_from(sp);
                break;

            case OpCode::PRINT: {
                Value value;
                if (!pop(value))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");

                if (value.is_string) {
                    platform::put_string(value.string ? value.string : "");
                } else {
                    char number[48] = {};
                    format_number(value, number, sizeof(number));
                    platform::put_string(number);
                }
                break;
            }

            case OpCode::PRINT_NL:
                platform::put_string("\r\n");
                break;

            case OpCode::PRINT_SPC: {
                const int zone = 14;
                const int col = platform::cursor_column();
                int spaces = zone - (col % zone);
                if (spaces <= 0) spaces = zone;
                for (int i = 0; i < spaces; ++i) {
                    platform::put_char(' ');
                }
                break;
            }

            case OpCode::PRINT_SUPPRESS_NL:
                break;

            case OpCode::READ_DATA_NUM:
            case OpCode::READ_DATA_STR: {
                if(direct_mode)VM_ERROR(program,op_pc,"DATA/READ/RESTORE REQUIRE STORED PROGRAM");
                if(op.flags||op.s||op.a||op.b||program.data_count>kMaxDataItems||
                   program.data_count>program.data_capacity||(program.data_count&&!program.data_items))
                    VM_ERROR(program,op_pc,"BAD DATA TABLE");
                if(data_index>=program.data_count)VM_ERROR(program,op_pc,"OUT OF DATA");
                const auto item=program.data_items[data_index];
                if(item.type()>3)VM_ERROR(program,op_pc,"BAD DATA ITEM");
                const bool string=op.code==OpCode::READ_DATA_STR;
                if(string!=(item.type()==1))VM_ERROR(program,op_pc,"READ TYPE MISMATCH");
                if(string) {
                    if(item.index()>=program.string_used||program.string_used>kStringPoolSize||
                       !std::memchr(program.string_pool+item.index(),0,program.string_used-item.index()))
                        VM_ERROR(program,op_pc,"BAD DATA ITEM");
                    if(!push_string(program.string_pool+item.index()))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                } else if(item.type()==2||item.type()==3) {
                    if(item.index()>=(item.type()==2?program.double_count:program.integer_count))VM_ERROR(program,op_pc,"BAD DATA ITEM");
                    const auto value=item.type()==2?NumericValue::db(program.double_pool[item.index()]):NumericValue::in(program.integer_pool[item.index()]);
                    if(!push_numeric(value))VM_ERROR(program,op_pc,push_error());
                } else {
                    if(item.index()>=program.number_count||program.number_count>kNumberPoolSize)
                        VM_ERROR(program,op_pc,"BAD DATA ITEM");
                    if(!push_single(program.number_pool[item.index()]))VM_ERROR(program,op_pc,"STACK OVERFLOW");
                }
                ++data_index;
                break;
            }
            case OpCode::RESTORE_DATA:
                if(direct_mode)VM_ERROR(program,op_pc,"DATA/READ/RESTORE REQUIRE STORED PROGRAM");
                if(op.flags||op.s||op.a||op.b)VM_ERROR(program,op_pc,"BAD RESTORE OPERAND");
                data_index=0;
                break;

            case OpCode::EXIT_LOOP: {
                const auto base=(UserFunctions&&calls.top)?calls.top->for_base:0;
                if(program.source_mode!=ProgramSourceMode::Structured||op.flags||op.s>16||
                   op.b<0||op.b>op.s||for_sp<base||for_sp-base!=op.s||
                   static_cast<std::size_t>(op.b)>for_sp-base)
                    VM_ERROR(program,op_pc,"FOR STACK UNDERFLOW");
                if(op.a<0||static_cast<std::size_t>(op.a)>=program.code_count)
                    VM_ERROR(program,op_pc,"BAD EXIT TARGET");
                if constexpr(UserFunctions) {
                    const auto owner=[&](int target) {
                        for(std::size_t f=0;f<program.function_count;++f)
                            if(target>=program.functions[f].entry_pc&&target<program.functions[f].end_pc)
                                return static_cast<int>(f);
                        return -1;
                    };
                    if(owner(op.a)!=(calls.top?calls.top->function_id:-1))
                        VM_ERROR(program,op_pc,"BAD EXIT TARGET");
                }
                for_sp-=static_cast<std::size_t>(op.b);
                while(try_depth&&try_handlers[try_depth-1].call_depth==calls.depth&&op.a>try_handlers[try_depth-1].end_pc)--try_depth;
                pc=op.a;
                break;
            }

            case OpCode::JMP:
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.code_count) {
                    VM_ERROR(program, op_pc, "BAD JUMP TARGET");
                }
                pc = op.a;
                break;

            case OpCode::JZ: {
                Value value;
                if (!pop(value))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (value.is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");

                if (value.real() == 0.0) {
                    if (op.a < 0 ||
                        static_cast<std::size_t>(op.a) >= program.code_count) {
                        VM_ERROR(program, op_pc, "BAD JUMP TARGET");
                    }
                    pc = op.a;
                }
                break;
            }

            case OpCode::GOSUB:
                if (return_sp >= kReturnStackSize)
                    VM_ERROR(program, op_pc, "GOSUB STACK OVERFLOW");
                if (op.a < 0 ||
                    static_cast<std::size_t>(op.a) >= program.code_count) {
                    VM_ERROR(program, op_pc, "BAD GOSUB TARGET");
                }
                return_stack[return_sp++] = pc;
                pc = op.a;
                break;

            case OpCode::RETSUB:
                if (return_sp == 0)
                    VM_ERROR(program, op_pc, "RETURN WITHOUT GOSUB");
                pc = return_stack[--return_sp];
                break;

            case OpCode::ON_GOTO:
            case OpCode::ON_GOSUB: {
                Value selector;
                if (!pop(selector))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (selector.is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");

                const int count = op.a;
                if (count <= 0 ||
                    pc < 0 ||
                    static_cast<std::size_t>(pc + count) >
                        program.code_count) {
                    VM_ERROR(program, op_pc, "BAD ON TABLE");
                }

                std::int32_t selected=0;
                if(!numeric_int32(selector.real(),selected))VM_ERROR(program,op_pc,"INTEGER RANGE ERROR");
                const std::int32_t after_table = pc + count;

                if (selected < 1 || selected > count) {
                    pc = after_table;
                    break;
                }

                const Op& entry = program.code[
                    pc + static_cast<std::int32_t>(selected - 1)
                ];
                if (entry.code != OpCode::JMP ||
                    entry.a < 0 ||
                    static_cast<std::size_t>(entry.a) >=
                        program.code_count) {
                    VM_ERROR(program, op_pc, "BAD ON TARGET");
                }

                if (op.code == OpCode::ON_GOSUB) {
                    if (return_sp >= kReturnStackSize) {
                        VM_ERROR(
                            program,
                            op_pc,
                            "GOSUB STACK OVERFLOW"
                        );
                    }
                    return_stack[return_sp++] = after_table;
                }

                pc = entry.a;
                break;
            }

            case OpCode::FOR_LOCAL_INIT: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION"); } else {
                    if(!calls.top)VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION");
                    const auto& fn=*calls.top->function;
                    if(!local_il_verified&&(op.a<0||static_cast<std::size_t>(op.a)>=fn.numeric_local_count))
                        VM_ERROR(program,op_pc,"BAD FOR VARIABLE");
                    Value step,end;
                    if(!pop(step)||!pop(end))VM_ERROR(program,op_pc,"STACK UNDERFLOW");
                    if(step.is_string||end.is_string)VM_ERROR(program,op_pc,"TYPE MISMATCH");
                    if(step.real()==0)VM_ERROR(program,op_pc,"STEP CANNOT BE ZERO");
                    if(for_sp>=kForStackSize)VM_ERROR(program,op_pc,"FOR STACK OVERFLOW");
                    auto& frame=for_stack[for_sp++];
                    frame.slot=-op.a-1;frame.end=end.single();frame.step=step.single();
                    frame.check_pc=pc;frame.body_pc=0;
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                    initialize_integer_for(frame,calls.top->numbers()[op.a]);
#endif
                    break;
                }
            }
            case OpCode::FOR_LOCAL_CHECK: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"FOR STACK UNDERFLOW"); } else {
                    if(!calls.top||for_sp<=calls.top->for_base)
                        VM_ERROR(program,op_pc,"FOR STACK UNDERFLOW");
                    auto& frame=for_stack[for_sp-1];
                    const int slot=-frame.slot-1;
                    const auto& fn=*calls.top->function;
                    if(frame.slot>=0||slot<0||
                       (!local_il_verified&&static_cast<std::size_t>(slot)>=fn.numeric_local_count))
                        VM_ERROR(program,op_pc,"BAD FOR VARIABLE");
                    frame.body_pc=op.b;
                    const auto current=calls.top->numbers()[slot];
                    if(
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                       integer_for_continues(frame,current)
#else
                       frame.step>=0?current<=frame.end:current>=frame.end
#endif
                    )pc=frame.body_pc;
                    else --for_sp;
                    break;
                }
            }
            case OpCode::FOR_LOCAL_INCR: {
                if constexpr(!UserFunctions) { VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION"); } else {
                    if(!calls.top)VM_ERROR(program,op_pc,"LOCAL WITHOUT FUNCTION");
                    const auto loop_base=calls.top->for_base;
                    if(op.a>=0)while(for_sp>loop_base&&for_stack[for_sp-1].slot!=-op.a-1)--for_sp;
                    if(for_sp<=loop_base)VM_ERROR(program,op_pc,"NEXT WITHOUT FOR");
                    auto& frame=for_stack[for_sp-1];const int slot=-frame.slot-1;
                    const auto& fn=*calls.top->function;
                    if(frame.slot>=0||slot<0||
                       (!local_il_verified&&static_cast<std::size_t>(slot)>=fn.numeric_local_count))
                        VM_ERROR(program,op_pc,"BAD FOR VARIABLE");
                    auto& current=calls.top->numbers()[slot];
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                    if(!increment_integer_for(frame,current))VM_ERROR(program,op_pc,"INTEGER FOR OVERFLOW");
#else
                    current+=frame.step;
#endif
                    if(
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                       integer_for_continues(frame,current)
#else
                       frame.step>=0?current<=frame.end:current>=frame.end
#endif
                    )pc=frame.body_pc;
                    else --for_sp;
                    break;
                }
            }

            case OpCode::FOR_INIT: {
                Value step;
                Value end;

                if (!pop(step) || !pop(end))
                    VM_ERROR(program, op_pc, "STACK UNDERFLOW");
                if (step.is_string || end.is_string)
                    VM_ERROR(program, op_pc, "TYPE MISMATCH");
                if (step.real() == 0.0)
                    VM_ERROR(program, op_pc, "STEP CANNOT BE ZERO");
                if (for_sp >= kForStackSize)
                    VM_ERROR(program, op_pc, "FOR STACK OVERFLOW");

                ForFrame& frame = for_stack[for_sp++];
                frame.slot = op.a;
                frame.end = end.single();
                frame.step = step.single();
                frame.check_pc = pc;
                frame.body_pc = 0;
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                if(frame.slot<0||static_cast<std::size_t>(frame.slot)>=kMaxSymbols)
                    VM_ERROR(program,op_pc,"BAD FOR VARIABLE");
                initialize_integer_for(frame,numbers_[frame.slot]);
#endif
                break;
            }

            case OpCode::FOR_CHECK: {
                if (for_sp == 0)
                    VM_ERROR(program, op_pc, "FOR STACK UNDERFLOW");

                ForFrame& frame = for_stack[for_sp - 1];
                frame.body_pc = op.b;

                if (frame.slot < 0 ||
                    static_cast<std::size_t>(frame.slot) >= kMaxSymbols) {
                    VM_ERROR(program, op_pc, "BAD FOR VARIABLE");
                }

                const BasicNumber current = numbers_[frame.slot];
                const bool cont =
                    
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                    integer_for_continues(frame,current);
#else
                    frame.step >= 0.0 ? current <= frame.end : current >= frame.end;
#endif

                if (cont) {
                    pc = frame.body_pc;
                } else {
                    --for_sp;
                }
                break;
            }

            case OpCode::FOR_INCR: {
                const auto loop_base=(UserFunctions&&calls.top)?calls.top->for_base:0;
                if (for_sp <= loop_base)
                    VM_ERROR(program, op_pc, "NEXT WITHOUT FOR");

                // Match the original RetroMiniBASIC VM semantics:
                // NEXT <var> searches downward for that FOR frame and drops
                // abandoned inner loops. This is important for classic BASIC
                // programs that GOTO out of an inner FOR and later execute
                // NEXT on an outer variable.
                if (op.a >= 0) {
                    while (for_sp > loop_base &&
                           for_stack[for_sp - 1].slot != op.a) {
                        --for_sp;
                    }

                    if (for_sp <= loop_base)
                        VM_ERROR(program, op_pc, "NEXT WITHOUT FOR");
                }

                ForFrame& frame = for_stack[for_sp - 1];
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                if(!increment_integer_for(frame,numbers_[frame.slot]))
                    VM_ERROR(program,op_pc,"INTEGER FOR OVERFLOW");
#else
                numbers_[frame.slot] += frame.step;
#endif

                const BasicNumber current = numbers_[frame.slot];
                const bool cont =
                    
#ifdef RMB_STAGE5_INTEGER_FOR_EXPERIMENT
                    integer_for_continues(frame,current);
#else
                    frame.step >= 0.0 ? current <= frame.end : current >= frame.end;
#endif

                if (cont) {
                    // FOR_INCR has already performed the continuation test,
                    // so skip redispatching FOR_CHECK on every subsequent
                    // iteration and jump directly to the loop body.
                    pc = frame.body_pc;
                } else {
                    --for_sp;
                }
                break;
            }

            case OpCode::HALT: {
                if(!direct_mode&&run_files&&!run_files->finish(true))VM_ERROR(program,op_pc,run_files->error());
                platform::graphics_flush();

                if (direct_mode && direct_state) {
                    save_direct_scalars(program, direct_state.get());
                    if (!store_direct_state(direct_state.get()))
                        VM_ERROR(
                            program, op_pc, "DIRECT STATE SAVE ERROR");
                }

                if (profile_run) {
                    profile_.run_ok = true;
                }

                VmResult result;
                result.ok = true;
                result.pc = pc;
                return result;
            }

            default:
                VM_ERROR(program, op_pc, "UNIMPLEMENTED IL OPCODE");
        }

        if (profile_run) {
            if (sp > profile_.max_stack) {
                profile_.max_stack = static_cast<std::uint16_t>(sp);
            }
            if (for_sp > profile_.max_for_depth) {
                profile_.max_for_depth =
                    static_cast<std::uint16_t>(for_sp);
            }
        }

        continue;
handle_runtime_error:
        error_context.code=static_cast<RuntimeErrorCode>(pending_error.error_code);
        error_context.pc=pending_error.pc;error_context.line=pending_error.source_line;error_context.row=pending_error.source_row;
        // Corrupt IL and unsafe VM invariants are never resumable.
        if(!pending_error.interrupted&&error_context.code!=RuntimeErrorCode::Internal) {
            while(try_depth) {
                auto& handler=try_handlers[try_depth-1];
                if(handler.caught){--try_depth;continue;}
                while(calls.depth>handler.call_depth) {
                    auto* frame=calls.top;calls.top=frame->previous;--calls.depth;std::free(frame);
                }
                sp=handler.sp;for_sp=handler.for_sp;return_sp=handler.return_sp;
                file_values.release_from(sp);file_cursor=nullptr;
                handler.caught=true;pc=handler.catch_pc;
                goto error_handled;
            }
            if(error_context.handler_pc>=0&&!error_context.handling) {
                error_context.resume_pc=statement_pc;error_context.next_pc=statement_next;
                error_context.expression_base=statement_sp;error_context.for_depth=statement_for;error_context.return_depth=statement_return;
                sp=statement_sp;for_sp=statement_for;return_sp=statement_return;
                file_values.release_from(sp);file_cursor=nullptr;
                error_context.handling=true;pc=error_context.handler_pc;
                goto error_handled;
            }
        }
        if(direct_mode)close_direct_files();
        return pending_error;
error_handled:
        continue;
    }

#undef VM_ERROR

    return runtime_error(program, pc, "PC OUT OF RANGE");
}

} // namespace rmb

