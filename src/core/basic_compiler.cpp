#include "local_numeric_fusion.hpp"
#include "basic_compiler.hpp"
#include "basic_lexical.hpp"
#include "typed_numeric.hpp"

#include <cctype>
#include <initializer_list>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rmb {
#ifdef RMB_OPTIMIZER_TEST
bool optimizer_test_disabled=false;
#endif

namespace {

enum class ExprType {
    Number,
    Double,
    Integer,
    String,
    Invalid
};

bool numeric(ExprType type) { return type==ExprType::Number||type==ExprType::Double||type==ExprType::Integer; }
bool compatible(ExprType a,ExprType b) { return a==b||(numeric(a)&&numeric(b)); }
ExprType expression_type(ValueType type) {
    return type==ValueType::Double?ExprType::Double:type==ValueType::Integer?ExprType::Integer:
           type==ValueType::String?ExprType::String:ExprType::Number;
}
ExprType promoted(ExprType a,ExprType b,bool dbl=false) {
    return dbl||a==ExprType::Double||b==ExprType::Double?ExprType::Double:
           a==ExprType::Number||b==ExprType::Number?ExprType::Number:ExprType::Integer;
}

int function_id(const char* name) {
    if(!std::strcmp(name, "ERR"))return FnId::ERR;
    if(!std::strcmp(name, "ERL"))return FnId::ERL;
    if(!std::strcmp(name, "LBOUND"))return FnId::LBOUND;
    if(!std::strcmp(name, "UBOUND"))return FnId::UBOUND;
    if(!std::strcmp(name, "EOF"))return FnId::EOF_FILE;
    if (!std::strcmp(name, "FORMAT$")) return FnId::FORMATS;
    if (!std::strcmp(name, "CDBL")) return FnId::CDBL;
    if (!std::strcmp(name, "CSNG")) return FnId::CSNG;
    if (!std::strcmp(name, "CINT")) return FnId::CINT;
    if (std::strcmp(name, "ABS") == 0) return FnId::ABS;
    if (std::strcmp(name, "INT") == 0) return FnId::INT;
    if (std::strcmp(name, "VAL") == 0) return FnId::VAL;
    if (std::strcmp(name, "STR$") == 0) return FnId::STRS;
    if (std::strcmp(name, "LEN") == 0) return FnId::LEN;
    if (std::strcmp(name, "CHR$") == 0) return FnId::CHRS;
    if (std::strcmp(name, "ASC") == 0) return FnId::ASC;
    if (std::strcmp(name, "LEFT$") == 0) return FnId::LEFTS;
    if (std::strcmp(name, "RIGHT$") == 0) return FnId::RIGHTS;
    if (std::strcmp(name, "MID$") == 0) return FnId::MIDS;
    if (std::strcmp(name, "RND") == 0) return FnId::RND;
    if (std::strcmp(name, "SPC") == 0) return FnId::SPC;
    if (std::strcmp(name, "TAB") == 0) return FnId::TAB;
    if (std::strcmp(name, "INSTR") == 0) return FnId::INSTR;
    if (std::strcmp(name, "STRING$") == 0) return FnId::STRINGS;
    if (std::strcmp(name, "TRIM$") == 0) return FnId::TRIMS;
    if (std::strcmp(name, "LTRIM$") == 0) return FnId::LTRIMS;
    if (std::strcmp(name, "RTRIM$") == 0) return FnId::RTRIMS;
    if (std::strcmp(name, "REPLACE$") == 0) return FnId::REPLACES;
    if (std::strcmp(name, "SPACE$") == 0) return FnId::SPACES;
    if (std::strcmp(name, "DATE$") == 0) return FnId::DATES;
    if (std::strcmp(name, "TIME$") == 0) return FnId::TIMES;

    if (std::strcmp(name, "SIN") == 0) return FnId::SIN;
    if (std::strcmp(name, "COS") == 0) return FnId::COS;
    if (std::strcmp(name, "TAN") == 0) return FnId::TAN;
    if (std::strcmp(name, "SQR") == 0) return FnId::SQR;
    if (std::strcmp(name, "ATN") == 0) return FnId::ATN;
    if (std::strcmp(name, "LOG") == 0) return FnId::LOG;

    if (std::strcmp(name, "EXP") == 0) return FnId::EXP;
    if (std::strcmp(name, "PI") == 0) return FnId::PI;
    if (std::strcmp(name, "RAD") == 0) return FnId::RAD;
    if (std::strcmp(name, "DEG") == 0) return FnId::DEG;
    if (std::strcmp(name, "SGN") == 0) return FnId::SGN;
    if (std::strcmp(name, "MIN") == 0) return FnId::MIN;
    if (std::strcmp(name, "MAX") == 0) return FnId::MAX;
    if (std::strcmp(name, "CLAMP") == 0) return FnId::CLAMP;
    if (std::strcmp(name, "RNDI") == 0) return FnId::RNDI;
    if (std::strcmp(name, "TIMER") == 0) return FnId::TIMER;
    if (std::strcmp(name, "INKEY") == 0) return FnId::INKEY;
    if (std::strcmp(name, "I2CREAD") == 0) return FnId::I2CREAD;
    if (std::strcmp(name, "PLAYING") == 0) return FnId::PLAYING;

    if (std::strcmp(name, "POINT") == 0) return FnId::GPOINT;
    // New names avoid extra strcmp calls for the usual one-letter variables.
    if (name[0] == 'L' && name[1] == 'N' && name[2] == '\0') return FnId::LN;
    if (name[0] == 'A' && name[1] != '\0') {
        if (name[1] == 'S' && std::strcmp(name, "ASIN") == 0) return FnId::ASIN;
        if (name[1] == 'C' && std::strcmp(name, "ACOS") == 0) return FnId::ACOS;
        if (name[1] == 'T' && std::strcmp(name, "ATAN2") == 0) return FnId::ATAN2;
    }
    return -1;
}

OpCode numeric_compare_opcode(OpCode op) {
    switch (op) {
        case OpCode::CEQ: return OpCode::CEQ_NUM;
        case OpCode::CNE: return OpCode::CNE_NUM;
        case OpCode::CLT: return OpCode::CLT_NUM;
        case OpCode::CLE: return OpCode::CLE_NUM;
        case OpCode::CGT: return OpCode::CGT_NUM;
        case OpCode::CGE: return OpCode::CGE_NUM;
        default: return op;
    }
}

bool function_returns_string(int id) {
    return id == FnId::FORMATS || id == FnId::STRS ||
           id == FnId::CHRS ||
           id == FnId::LEFTS ||
           id == FnId::RIGHTS ||
           id == FnId::MIDS ||
           id == FnId::SPC ||
           id == FnId::TAB ||
           id == FnId::STRINGS || id == FnId::TRIMS || id == FnId::LTRIMS ||
           id == FnId::RTRIMS || id == FnId::REPLACES || id == FnId::SPACES ||
           id == FnId::DATES || id == FnId::TIMES;
}

bool zero_arg_function(int id) {
    return id == FnId::ERR || id == FnId::ERL || id == FnId::RND || id == FnId::PI || id == FnId::TIMER ||
           id == FnId::INKEY;
}

struct CompileControl {
    struct Constant {
        char name[kSymbolNameLength]={};
        int scope=-1;
        NumericValue number{};
        std::uint16_t text=0;
        bool string=false;
    };
    Constant* constants=nullptr;
    std::size_t constant_count=0;
    bool explicit_variables=false, statement_seen=false;
    std::uint64_t declared_scalars=0,declared_arrays=0;
    ~CompileControl(){std::free(constants);}

    struct Depths {
        std::uint8_t for_depth=0, while_depth=0, do_depth=0, if_depth=0;
        std::uint8_t select_depth=0, try_depth=0;
    };
    struct ForEntry {
        int slot = -1;
        std::size_t skip_jump = 0;
        int exits = -1;
        Depths opening{};
    };
    struct WhileEntry {
        std::size_t start_pc = 0;
        std::size_t jz_pc = 0;
        Depths opening{};
    };

    ForEntry for_stack[16] = {};
    std::size_t for_depth = 0;

    WhileEntry while_stack[16] = {};
    std::size_t while_depth = 0;

    struct DoEntry {
        std::size_t start=0;
        int exit=-1, exits=-1;
        Depths opening{};
    };
    struct IfEntry {
        int pending=-1,end=-1; bool seen_else=false;
        Depths opening{};
    };
    IfEntry if_stack[16]={};
    std::size_t if_depth=0;
    DoEntry do_stack[16] = {};
    std::size_t do_depth = 0;
    struct SelectEntry {
        ExprType type=ExprType::Invalid;
        int pending=-1,end=-1;
        bool seen_case=false,seen_else=false;
        Depths opening{};
    };
    SelectEntry select_stack[16]={};
    std::size_t select_depth=0;
    struct TryEntry { int start=-1,normal=-1; bool caught=false; Depths opening{}; };
    TryEntry try_stack[16]={};
    std::size_t try_depth=0;
    bool error_tracking=false;
    Depths depths() const {
        return {static_cast<std::uint8_t>(for_depth),static_cast<std::uint8_t>(while_depth),
                static_cast<std::uint8_t>(do_depth),static_cast<std::uint8_t>(if_depth),
                static_cast<std::uint8_t>(select_depth),static_cast<std::uint8_t>(try_depth)};
    }
    bool at_boundary(Depths opening, char kind) const {
        if(kind=='F')++opening.for_depth;
        if(kind=='W')++opening.while_depth;
        if(kind=='D')++opening.do_depth;
        if(kind=='I')++opening.if_depth;
        if(kind=='S')++opening.select_depth;
        if(kind=='T')++opening.try_depth;
        return for_depth==opening.for_depth&&while_depth==opening.while_depth&&
               do_depth==opening.do_depth&&if_depth==opening.if_depth&&select_depth==opening.select_depth&&try_depth==opening.try_depth;
    }
};

bool numeric_slot(const CompiledProgram& program, int slot) {
    return slot >= 0 &&
           static_cast<std::size_t>(slot) < program.symbol_count &&
           program.symbols[slot].type==ValueType::Single;
}

// Keep FUNCTION-only pattern growth out of the top-level optimizer code.
[[gnu::noinline]] void optimize_function_locals(CompiledProgram& program,const std::uint8_t* target) {
    auto tail_is_straight=[&](std::size_t start,std::size_t length) {
        if(start+length>program.code_count)return false;
        for(std::size_t i=start+1;i<start+length;++i)if(target[i])return false;
        return true;
    };
    // Function numeric expressions use separate 7-bit local operands.
    // No DIV/domain functions/string operations are folded here.
    for(std::size_t f=0;f<program.function_count;++f) {
        const auto& fn=program.functions[f];
        for(std::size_t i=fn.entry_pc;i<static_cast<std::size_t>(fn.end_pc);++i) {
            auto code=[&](unsigned j,OpCode wanted) {
                return i+j<program.code_count&&program.code[i+j].code==wanted;
            };
            auto fold=[&](LocalNumericPattern pattern,unsigned length,
                          std::initializer_list<int> slots,int constant=-1) {
                if(!tail_is_straight(i,length))return false;
                Op fused;fused.code=OpCode::LOCAL_NUM_FUSED;
                fused.flags=static_cast<std::uint8_t>(pattern);fused.s=length;
                unsigned index=0;
                for(int slot:slots) {
                    if(slot<0||static_cast<unsigned>(slot)>=fn.numeric_local_count)return false;
                    if(index<4)fused.a|=slot<<(index*7);else fused.b|=slot<<((index-4)*7);
                    ++index;
                }
                if(constant>=0)fused.b=constant;
                if(!valid_local_numeric(fused,fn.numeric_local_count,program.number_count))return false;
                program.code[i]=fused;i+=length-1;return true;
            };
            auto a=[&](unsigned j){return program.code[i+j].a;};
            // Same gray pipeline as the global fusion, with separate 7-bit locals.
            // Check real control entries, not diagnostic physical source rows.
            if(i+12<=static_cast<std::size_t>(fn.end_pc)&&tail_is_straight(i,12)&&
               code(0,OpCode::LOAD_LOCAL_NUM)&&code(1,OpCode::LOAD_LOCAL_NUM)&&code(2,OpCode::MUL_NUM)&&
               ((code(3,OpCode::CALLFN)&&a(3)==FnId::INT&&program.code[i+3].b==1)||
                (code(3,OpCode::FN1_NUM)&&a(3)==FnId::INT))&&
               code(4,OpCode::STORE_LOCAL_NUM)&&code(5,OpCode::LOAD_LOCAL_NUM)&&
               code(6,OpCode::LOAD_LOCAL_NUM)&&code(7,OpCode::LOAD_LOCAL_NUM)&&
               a(5)==a(4)&&a(6)==a(4)&&a(7)==a(4)&&
               code(8,OpCode::CALLFN)&&a(8)==FnId::GCOLOR&&program.code[i+8].b==3&&
               code(9,OpCode::LOAD_LOCAL_NUM)&&code(10,OpCode::LOAD_LOCAL_NUM)&&
               code(11,OpCode::CALLFN)&&a(11)==FnId::GPSET&&program.code[i+11].b==2) {
                Op fused;fused.code=OpCode::LOCAL_GRAY_PSET_MUL_INT;fused.s=12;
                fused.a=a(4)|(a(0)<<7)|(a(1)<<14)|(a(9)<<21);fused.b=a(10);
                if(valid_local_gray(fused,fn.numeric_local_count)) {
                    program.code[i]=fused;i+=11;continue;
                }
            }
            if(code(0,OpCode::LOAD_LOCAL_NUM)) {
                if(code(1,OpCode::LOAD_LOCAL_NUM)&&code(2,OpCode::MUL_NUM)&&
                   code(3,OpCode::LOAD_LOCAL_NUM)&&code(4,OpCode::LOAD_LOCAL_NUM)&&
                   code(5,OpCode::MUL_NUM)&&code(6,OpCode::SUB_NUM)&&
                   code(7,OpCode::LOAD_LOCAL_NUM)&&code(8,OpCode::ADD_NUM)&&code(9,OpCode::STORE_LOCAL_NUM)&&
                   fold(LocalNumericPattern::ProductsDifferenceAdd,10,{a(9),a(0),a(1),a(3),a(4),a(7)}))continue;
                if(code(1,OpCode::LOAD_LOCAL_NUM)&&code(2,OpCode::LOAD_LOCAL_NUM)&&
                   code(3,OpCode::MUL_NUM)&&code(4,OpCode::ADD_NUM)&&code(5,OpCode::STORE_LOCAL_NUM)&&
                   fold(LocalNumericPattern::AddProduct,6,{a(5),a(0),a(1),a(2)}))continue;
                if(code(1,OpCode::LOAD_LOCAL_NUM)&&code(2,OpCode::MUL_NUM)&&code(3,OpCode::LOAD_LOCAL_NUM)&&
                   code(4,OpCode::ADD_NUM)&&code(5,OpCode::STORE_LOCAL_NUM)&&
                   fold(LocalNumericPattern::ProductAdd,6,{a(5),a(3),a(0),a(1)}))continue;
                if(code(1,OpCode::LOAD_LOCAL_NUM)&&code(2,OpCode::PUSH_NUM)&&code(3,OpCode::MUL_NUM)&&
                   code(4,OpCode::ADD_NUM)&&code(5,OpCode::STORE_LOCAL_NUM)&&
                   fold(LocalNumericPattern::AddConstantProduct,6,{a(5),a(0),a(1)},a(2)))continue;
                if(code(1,OpCode::LOAD_LOCAL_NUM)&&i+2<program.code_count) {
                    const auto arith=program.code[i+2].code;
                    if(arith==OpCode::ADD_NUM||arith==OpCode::SUB_NUM||arith==OpCode::MUL_NUM) {
                        const auto kind=arith==OpCode::ADD_NUM?LocalNumericPattern::AddPush:
                            arith==OpCode::SUB_NUM?LocalNumericPattern::SubPush:LocalNumericPattern::MulPush;
                        if(code(3,OpCode::STORE_LOCAL_NUM)&&fold(static_cast<LocalNumericPattern>(
                            static_cast<unsigned>(kind)+3),4,{a(3),a(0),a(1)}))continue;
                        if(fold(kind,3,{a(0),a(1)}))continue;
                    }
                }
                if(code(1,OpCode::PUSH_NUM)&&i+2<program.code_count) {
                    const auto arith=program.code[i+2].code;
                    if(arith==OpCode::ADD_NUM||arith==OpCode::SUB_NUM||arith==OpCode::MUL_NUM) {
                        const auto kind=arith==OpCode::ADD_NUM?LocalNumericPattern::AddConstant:
                            arith==OpCode::SUB_NUM?LocalNumericPattern::SubConstant:LocalNumericPattern::MulConstant;
                        if(fold(kind,3,{a(0)},a(1)))continue;
                    }
                }
                if(code(1,OpCode::STORE_LOCAL_NUM)&&fold(LocalNumericPattern::Move,2,{a(1),a(0)}))continue;
            }
            if(code(0,OpCode::PUSH_NUM)) {
                if(code(1,OpCode::LOAD_LOCAL_NUM)&&code(2,OpCode::MUL_NUM)&&code(3,OpCode::LOAD_LOCAL_NUM)&&
                   code(4,OpCode::MUL_NUM)&&code(5,OpCode::LOAD_LOCAL_NUM)&&code(6,OpCode::ADD_NUM)&&
                   code(7,OpCode::STORE_LOCAL_NUM)&&
                   fold(LocalNumericPattern::ConstantProductAdd,8,{a(7),a(1),a(3),a(5)},a(0)))continue;
                if(code(1,OpCode::LOAD_LOCAL_NUM)&&code(2,OpCode::MUL_NUM)&&
                   fold(LocalNumericPattern::ConstantMul,3,{a(1)},a(0)))continue;
                if(code(1,OpCode::STORE_LOCAL_NUM)&&fold(LocalNumericPattern::Constant,2,{a(1)},a(0)))continue;
            }
        }
    }

}

void optimize_program(CompiledProgram& program) {
    std::uint8_t target[kMaxOps] = {};

    // bit 1: Classic independently addressable line; bit 2: real flow entry.
    // Structured source_rows are diagnostic locations, not executable entries.
    auto mark=[&](int pc,unsigned bits=2u) {
        if(pc>=0&&static_cast<std::size_t>(pc)<program.code_count)target[pc]|=bits;
    };
    for(std::size_t i=0;i<program.line_count;++i)mark(program.line_at(i).pc,1u);
    for(std::size_t i=0;i<program.function_count;++i) {
        mark(program.functions[i].entry_pc);mark(program.functions[i].end_pc);
    }
    for(std::size_t i=0;i<program.code_count;++i) {
        const auto& op=program.code[i];
        switch(op.code) {
        case OpCode::ERROR_MARK:
            mark(static_cast<int>(i));mark(op.a);mark(static_cast<int>(i+1));break;
        case OpCode::ERROR_ON:case OpCode::ERROR_RESUME:case OpCode::ERROR_CATCH:
            mark(static_cast<int>(i));mark(op.a);mark(static_cast<int>(i+1));break;
        case OpCode::ERROR_TRY:
            mark(static_cast<int>(i));mark(op.a);mark(op.b);mark(static_cast<int>(i+1));break;
        case OpCode::ERROR_END_TRY:
            mark(static_cast<int>(i));mark(static_cast<int>(i+1));break;
        case OpCode::EXIT_LOOP:
            mark(static_cast<int>(i));mark(op.a);mark(static_cast<int>(i+1));break;
        case OpCode::JMP:case OpCode::JZ:case OpCode::GOSUB:
        case OpCode::CEQ_NUM_JZ:case OpCode::CNE_NUM_JZ:case OpCode::CLT_NUM_JZ:
        case OpCode::CLE_NUM_JZ:case OpCode::CGT_NUM_JZ:case OpCode::CGE_NUM_JZ:
        case OpCode::NOT_NUM_JZ:case OpCode::AND_NUM_JZ:case OpCode::OR_NUM_JZ:
        case OpCode::SQ2_GT_CONST_OR_JZ:case OpCode::SUMSQ_GT_CONST_JZ:
            mark(op.a);mark(static_cast<int>(i+1));break;
        case OpCode::COMPLEX_ITER_OR_JZ:case OpCode::COMPLEX_ITER_SUMSQ_JZ:
            mark(op.b&0xfff);break;
        case OpCode::FOR_CHECK:case OpCode::FOR_LOCAL_CHECK:case OpCode::FOR_TYPED_CHECK:
            mark(op.b);mark(static_cast<int>(i));mark(static_cast<int>(i+1));break;
        case OpCode::FOR_INIT:case OpCode::FOR_LOCAL_INIT:case OpCode::FOR_TYPED_INIT:
        case OpCode::FOR_INCR:case OpCode::FOR_LOCAL_INCR:case OpCode::FOR_TYPED_INCR:
        case OpCode::CALL_USER:case OpCode::RETURN_USER:
        case OpCode::FUNCTION_FALLTHROUGH:case OpCode::RETSUB:case OpCode::HALT:
            mark(static_cast<int>(i));mark(static_cast<int>(i+1));break;
        case OpCode::ON_GOTO:case OpCode::ON_GOSUB:
            mark(static_cast<int>(i));mark(static_cast<int>(i+1+op.a));break;
        default:break;
        }
    }

    auto tail_is_straight = [&](std::size_t start, std::size_t length) {
        if (start + length > program.code_count) return false;
        for (std::size_t i = start + 1; i < start + length; ++i) {
            if (target[i]) return false;
        }
        return true;
    };

    auto flow_is_straight=[&](std::size_t start,std::size_t length) {
        if(start+length>program.code_count)return false;
        for(std::size_t i=start+1;i<start+length;++i)if(target[i]&2u)return false;
        return true;
    };

    if(program.function_count)optimize_function_locals(program,target);

    for (std::size_t i = 0; i < program.code_count; ++i) {
        Op& first = program.code[i];

        // A*B - C*D + E -> DST
        // This is the dominant ZXNEXT expression in Mandelbrot/Julia loops.
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 10) &&
            program.code[i + 1].code == OpCode::LOAD_NUM &&
            program.code[i + 2].code == OpCode::MUL_NUM &&
            program.code[i + 3].code == OpCode::LOAD_NUM &&
            program.code[i + 4].code == OpCode::LOAD_NUM &&
            program.code[i + 5].code == OpCode::MUL_NUM &&
            program.code[i + 6].code == OpCode::SUB_NUM &&
            program.code[i + 7].code == OpCode::LOAD_NUM &&
            program.code[i + 8].code == OpCode::ADD_NUM &&
            program.code[i + 9].code == OpCode::STORE_NUM) {
            const int a = first.a;
            const int b = program.code[i + 1].a;
            const int c = program.code[i + 3].a;
            const int d = program.code[i + 4].a;
            const int e = program.code[i + 7].a;
            const int dst = program.code[i + 9].a;

            if (numeric_slot(program, a) &&
                numeric_slot(program, b) &&
                numeric_slot(program, c) &&
                numeric_slot(program, d) &&
                numeric_slot(program, e) &&
                numeric_slot(program, dst)) {
                first.code = OpCode::MULSUBADD_VVVVV_STORE;
                first.a =
                    (dst & 0x3f) |
                    ((a & 0x3f) << 6) |
                    ((b & 0x3f) << 12) |
                    ((c & 0x3f) << 18) |
                    ((d & 0x3f) << 24);
                first.b = e & 0x3f;
                first.s = 0;
                first.flags = 0;
                i += 9;
                continue;
            }
        }

        // ADDEND + LHS*RHS -> DST
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 6) &&
            program.code[i + 1].code == OpCode::LOAD_NUM &&
            program.code[i + 2].code == OpCode::LOAD_NUM &&
            program.code[i + 3].code == OpCode::MUL_NUM &&
            program.code[i + 4].code == OpCode::ADD_NUM &&
            program.code[i + 5].code == OpCode::STORE_NUM) {
            const int addend = first.a;
            const int lhs = program.code[i + 1].a;
            const int rhs = program.code[i + 2].a;
            const int dst = program.code[i + 5].a;

            if (numeric_slot(program, addend) &&
                numeric_slot(program, lhs) &&
                numeric_slot(program, rhs) &&
                numeric_slot(program, dst)) {
                first.code = OpCode::MULADD_VVV_STORE;
                first.a =
                    (dst & 0x3f) |
                    ((addend & 0x3f) << 6) |
                    ((lhs & 0x3f) << 12) |
                    ((rhs & 0x3f) << 18);
                first.b = 0;
                first.s = 0;
                first.flags = 0;
                i += 5;
                continue;
            }
        }

        // LHS*RHS + ADDEND -> DST (same execution opcode).
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 6) &&
            program.code[i + 1].code == OpCode::LOAD_NUM &&
            program.code[i + 2].code == OpCode::MUL_NUM &&
            program.code[i + 3].code == OpCode::LOAD_NUM &&
            program.code[i + 4].code == OpCode::ADD_NUM &&
            program.code[i + 5].code == OpCode::STORE_NUM) {
            const int lhs = first.a;
            const int rhs = program.code[i + 1].a;
            const int addend = program.code[i + 3].a;
            const int dst = program.code[i + 5].a;

            if (numeric_slot(program, addend) &&
                numeric_slot(program, lhs) &&
                numeric_slot(program, rhs) &&
                numeric_slot(program, dst)) {
                first.code = OpCode::MULADD_VVV_STORE;
                first.a =
                    (dst & 0x3f) |
                    ((addend & 0x3f) << 6) |
                    ((lhs & 0x3f) << 12) |
                    ((rhs & 0x3f) << 18);
                first.b = 0;
                first.s = 0;
                first.flags = 1; // product + addend evaluation order
                i += 5;
                continue;
            }
        }

        // (CONST*A)*B + C -> DST. Keep left-associative FP evaluation order.
        if (first.code == OpCode::PUSH_NUM &&
            tail_is_straight(i, 8) &&
            program.code[i + 1].code == OpCode::LOAD_NUM &&
            program.code[i + 2].code == OpCode::MUL_NUM &&
            program.code[i + 3].code == OpCode::LOAD_NUM &&
            program.code[i + 4].code == OpCode::MUL_NUM &&
            program.code[i + 5].code == OpCode::LOAD_NUM &&
            program.code[i + 6].code == OpCode::ADD_NUM &&
            program.code[i + 7].code == OpCode::STORE_NUM) {
            const int constant = first.a;
            const int a = program.code[i + 1].a;
            const int b = program.code[i + 3].a;
            const int c = program.code[i + 5].a;
            const int dst = program.code[i + 7].a;

            if (constant >= 0 &&
                static_cast<std::size_t>(constant) < program.number_count &&
                numeric_slot(program, a) &&
                numeric_slot(program, b) &&
                numeric_slot(program, c) &&
                numeric_slot(program, dst)) {
                first.code = OpCode::MUL_CVV_ADD_V_STORE;
                first.a =
                    (dst & 0x3f) |
                    ((a & 0x3f) << 6) |
                    ((b & 0x3f) << 12) |
                    ((c & 0x3f) << 18);
                first.b = constant;
                first.s = 0;
                first.flags = 0;
                i += 7;
                continue;
            }
        }

        // X*X>C OR Y*Y>C, immediately consumed by JZ.
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 12) &&
            program.code[i + 1].code == OpCode::LOAD_NUM &&
            program.code[i + 2].code == OpCode::MUL_NUM &&
            program.code[i + 3].code == OpCode::PUSH_NUM &&
            program.code[i + 4].code == OpCode::CGT_NUM &&
            program.code[i + 5].code == OpCode::LOAD_NUM &&
            program.code[i + 6].code == OpCode::LOAD_NUM &&
            program.code[i + 7].code == OpCode::MUL_NUM &&
            program.code[i + 8].code == OpCode::PUSH_NUM &&
            program.code[i + 9].code == OpCode::CGT_NUM &&
            program.code[i + 10].code == OpCode::OR_NUM &&
            program.code[i + 11].code == OpCode::JZ) {
            const int x = first.a;
            const int x2 = program.code[i + 1].a;
            const int c1 = program.code[i + 3].a;
            const int y = program.code[i + 5].a;
            const int y2 = program.code[i + 6].a;
            const int c2 = program.code[i + 8].a;

            if (x == x2 && y == y2 && c1 == c2 &&
                numeric_slot(program, x) &&
                numeric_slot(program, y) &&
                c1 >= 0 &&
                static_cast<std::size_t>(c1) < program.number_count) {
                first.code = OpCode::SQ2_GT_CONST_OR_JZ;
                first.a = program.code[i + 11].a;
                first.b = c1;
                first.s = static_cast<std::uint16_t>(
                    (x & 0x3f) | ((y & 0x3f) << 6)
                );
                first.flags = 0;
                i += 11;
                continue;
            }
        }

        // X*X + Y*Y > C, immediately consumed by JZ.
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 10) &&
            program.code[i + 1].code == OpCode::LOAD_NUM &&
            program.code[i + 2].code == OpCode::MUL_NUM &&
            program.code[i + 3].code == OpCode::LOAD_NUM &&
            program.code[i + 4].code == OpCode::LOAD_NUM &&
            program.code[i + 5].code == OpCode::MUL_NUM &&
            program.code[i + 6].code == OpCode::ADD_NUM &&
            program.code[i + 7].code == OpCode::PUSH_NUM &&
            program.code[i + 8].code == OpCode::CGT_NUM &&
            program.code[i + 9].code == OpCode::JZ) {
            const int x = first.a;
            const int x2 = program.code[i + 1].a;
            const int y = program.code[i + 3].a;
            const int y2 = program.code[i + 4].a;
            const int constant = program.code[i + 7].a;

            if (x == x2 && y == y2 &&
                numeric_slot(program, x) &&
                numeric_slot(program, y) &&
                constant >= 0 &&
                static_cast<std::size_t>(constant) < program.number_count) {
                first.code = OpCode::SUMSQ_GT_CONST_JZ;
                first.a = program.code[i + 9].a;
                first.b = constant;
                first.s = static_cast<std::uint16_t>(
                    (x & 0x3f) | ((y & 0x3f) << 6)
                );
                first.flags = 0;
                i += 9;
                continue;
            }
        }

        // Numeric compare/logical result consumed immediately by JZ.
        // Keep the JZ slot in place and have the fused opcode skip it.
        if (tail_is_straight(i, 2) &&
            program.code[i + 1].code == OpCode::JZ) {
            OpCode fused = OpCode::HALT;
            switch (first.code) {
                case OpCode::CEQ_NUM: fused = OpCode::CEQ_NUM_JZ; break;
                case OpCode::CNE_NUM: fused = OpCode::CNE_NUM_JZ; break;
                case OpCode::CLT_NUM: fused = OpCode::CLT_NUM_JZ; break;
                case OpCode::CLE_NUM: fused = OpCode::CLE_NUM_JZ; break;
                case OpCode::CGT_NUM: fused = OpCode::CGT_NUM_JZ; break;
                case OpCode::CGE_NUM: fused = OpCode::CGE_NUM_JZ; break;
                case OpCode::NOT_NUM: fused = OpCode::NOT_NUM_JZ; break;
                case OpCode::AND_NUM: fused = OpCode::AND_NUM_JZ; break;
                case OpCode::OR_NUM: fused = OpCode::OR_NUM_JZ; break;
                default: break;
            }

            if (fused != OpCode::HALT) {
                first.code = fused;
                first.a = program.code[i + 1].a;
                first.b = 0;
                first.s = 0;
                first.flags = 0;
                ++i;
                continue;
            }
        }

        // LOAD R,G,B / COLOR / LOAD X,Y / PSET
        // -> one dispatch. Slots fit in 6 bits because kMaxSymbols == 64.
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 7) &&
            program.code[i + 1].code == OpCode::LOAD_NUM &&
            program.code[i + 2].code == OpCode::LOAD_NUM &&
            program.code[i + 3].code == OpCode::CALLFN &&
            program.code[i + 3].a == FnId::GCOLOR &&
            program.code[i + 3].b == 3 &&
            program.code[i + 4].code == OpCode::LOAD_NUM &&
            program.code[i + 5].code == OpCode::LOAD_NUM &&
            program.code[i + 6].code == OpCode::CALLFN &&
            program.code[i + 6].a == FnId::GPSET &&
            program.code[i + 6].b == 2) {
            const int rs = first.a;
            const int gs = program.code[i + 1].a;
            const int bs = program.code[i + 2].a;
            const int xs = program.code[i + 4].a;
            const int ys = program.code[i + 5].a;

            if (numeric_slot(program, rs) &&
                numeric_slot(program, gs) &&
                numeric_slot(program, bs) &&
                numeric_slot(program, xs) &&
                numeric_slot(program, ys)) {
                first.code = OpCode::RGB_PSET_VV;
                first.a =
                    (rs & 0x3f) |
                    ((gs & 0x3f) << 6) |
                    ((bs & 0x3f) << 12) |
                    ((xs & 0x3f) << 18) |
                    ((ys & 0x3f) << 24);
                first.b = 0;
                first.s = 0;
                first.flags = 0;
                i += 6;
                continue;
            }
        }

        // LOAD lhs, LOAD rhs, ADD/SUB/MUL, STORE dst
        // -> one dispatch and no VM stack traffic.
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 4) &&
            program.code[i + 1].code == OpCode::LOAD_NUM &&
            program.code[i + 3].code == OpCode::STORE_NUM) {
            const int lhs = first.a;
            const int rhs = program.code[i + 1].a;
            const int dst = program.code[i + 3].a;
            const OpCode arith = program.code[i + 2].code;

            if (numeric_slot(program, lhs) &&
                numeric_slot(program, rhs) &&
                numeric_slot(program, dst) &&
                (arith == OpCode::ADD_NUM ||
                 arith == OpCode::SUB_NUM ||
                 arith == OpCode::MUL_NUM)) {
                if (arith == OpCode::ADD_NUM) first.code = OpCode::ADD_VV_STORE;
                else if (arith == OpCode::SUB_NUM) first.code = OpCode::SUB_VV_STORE;
                else first.code = OpCode::MUL_VV_STORE;

                first.a = dst;
                first.b = (lhs & 0xff) | ((rhs & 0xff) << 8);
                first.s = 0;
                first.flags = 0;
                i += 3;
                continue;
            }
        }

        // PUSH_NUM c, LOAD v, MUL or LOAD v, PUSH_NUM c, MUL.
        // Multiplication is commutative, so both map to the same opcode.
        if (tail_is_straight(i, 3) &&
            program.code[i + 2].code == OpCode::MUL_NUM) {
            int constant = -1;
            int slot = -1;

            if (first.code == OpCode::PUSH_NUM &&
                program.code[i + 1].code == OpCode::LOAD_NUM) {
                constant = first.a;
                slot = program.code[i + 1].a;
            } else if (first.code == OpCode::LOAD_NUM &&
                       program.code[i + 1].code == OpCode::PUSH_NUM) {
                slot = first.a;
                constant = program.code[i + 1].a;
            }

            if (constant >= 0 &&
                static_cast<std::size_t>(constant) < program.number_count &&
                numeric_slot(program, slot)) {
                first.code = OpCode::MUL_CV_PUSH;
                first.a = constant;
                first.b = slot;
                first.s = 0;
                first.flags = 0;
                i += 2;
                continue;
            }
        }

        // LOAD lhs, LOAD rhs, ADD/SUB/MUL -> direct push of the result.
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 3) &&
            program.code[i + 1].code == OpCode::LOAD_NUM) {
            const int lhs = first.a;
            const int rhs = program.code[i + 1].a;
            const OpCode arith = program.code[i + 2].code;

            if (numeric_slot(program, lhs) &&
                numeric_slot(program, rhs) &&
                (arith == OpCode::ADD_NUM ||
                 arith == OpCode::SUB_NUM ||
                 arith == OpCode::MUL_NUM)) {
                if (arith == OpCode::ADD_NUM) first.code = OpCode::ADD_VV_PUSH;
                else if (arith == OpCode::SUB_NUM) first.code = OpCode::SUB_VV_PUSH;
                else first.code = OpCode::MUL_VV_PUSH;

                first.a = lhs;
                first.b = rhs;
                first.s = 0;
                first.flags = 0;
                i += 2;
                continue;
            }
        }

        // LOAD src, STORE dst -> direct numeric move.
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 2) &&
            program.code[i + 1].code == OpCode::STORE_NUM) {
            const int src = first.a;
            const int dst = program.code[i + 1].a;

            if (numeric_slot(program, src) && numeric_slot(program, dst)) {
                first.code = OpCode::MOV_NUM;
                first.a = dst;
                first.b = src;
                first.s = 0;
                first.flags = 0;
                ++i;
            }
        }
    }

    // Stage 4A cross-line fusion.
    //
    // Stage 3 intentionally stops at BASIC line boundaries so every line
    // remains a valid GOTO destination. Here we only replace the first line's
    // opcode and leave every following line-start opcode intact. Normal
    // fall-through executes the combined operation and skips the covered
    // slots; a GOTO into any covered BASIC line still executes its original
    // Stage-3 opcode, preserving classic BASIC control-flow semantics.
    //
    // Recognized core:
    //   T = X*X - Y*Y + CR
    //   Y = 2*X*Y + CI
    //   X = T
    //   [optional scalar move, e.g. I=J]
    //   IF X*X + Y*Y > C ...      or
    //   IF X*X > C OR Y*Y > C ...
    for (std::size_t i = 0; i < program.code_count; ++i) {
        if (i + 20 >= program.code_count) break;

        Op& first = program.code[i];
        if (first.code != OpCode::MULSUBADD_VVVVV_STORE) {
            continue;
        }

        const std::uint32_t p0 =
            static_cast<std::uint32_t>(first.a);
        const int temp = static_cast<int>(p0 & 0x3fu);
        const int x0 = static_cast<int>((p0 >> 6) & 0x3fu);
        const int x1 = static_cast<int>((p0 >> 12) & 0x3fu);
        const int y0 = static_cast<int>((p0 >> 18) & 0x3fu);
        const int y1 = static_cast<int>((p0 >> 24) & 0x3fu);
        const int real_add = first.b & 0x3f;

        // MULSUBADD covers 10 original IL slots.
        const std::size_t second_pc = i + 10;
        if (second_pc >= program.code_count ||
            program.code[second_pc].code !=
                OpCode::MUL_CVV_ADD_V_STORE) {
            continue;
        }

        const Op& second = program.code[second_pc];
        const std::uint32_t p1 =
            static_cast<std::uint32_t>(second.a);
        const int y_dst = static_cast<int>(p1 & 0x3fu);
        const int x2 = static_cast<int>((p1 >> 6) & 0x3fu);
        const int y2 = static_cast<int>((p1 >> 12) & 0x3fu);
        const int imag_add = static_cast<int>((p1 >> 18) & 0x3fu);

        if (second.b < 0 ||
            static_cast<std::size_t>(second.b) >= program.number_count ||
            program.number_pool[second.b] != 2.0) {
            continue;
        }

        // MUL_CVV_ADD covers 8 slots, then X=T must be the direct move.
        const std::size_t move_x_pc = i + 18;
        if (move_x_pc >= program.code_count ||
            program.code[move_x_pc].code != OpCode::MOV_NUM) {
            continue;
        }

        const Op& move_x = program.code[move_x_pc];

        if (x0 != x1 ||
            y0 != y1 ||
            y_dst != y0 ||
            x2 != x0 ||
            y2 != y0 ||
            move_x.a != x0 ||
            move_x.b != temp) {
            continue;
        }

        if (!numeric_slot(program, temp) ||
            !numeric_slot(program, x0) ||
            !numeric_slot(program, y0) ||
            !numeric_slot(program, real_add) ||
            !numeric_slot(program, imag_add)) {
            continue;
        }

        std::size_t condition_pc = i + 20;
        bool has_extra_move = false;
        int move_dst = 0;
        int move_src = 0;

        if (condition_pc < program.code_count &&
            program.code[condition_pc].code == OpCode::MOV_NUM) {
            const Op& move = program.code[condition_pc];
            if (!numeric_slot(program, move.a) ||
                !numeric_slot(program, move.b)) {
                continue;
            }
            has_extra_move = true;
            move_dst = move.a;
            move_src = move.b;
            condition_pc += 2; // MOV_NUM covers LOAD+STORE.
        }

        if (condition_pc >= program.code_count) continue;

        const Op& condition = program.code[condition_pc];
        bool or_escape = false;
        std::size_t condition_slots = 0;

        if (condition.code == OpCode::SQ2_GT_CONST_OR_JZ) {
            or_escape = true;
            condition_slots = 12;
        } else if (condition.code == OpCode::SUMSQ_GT_CONST_JZ) {
            condition_slots = 10;
        } else {
            continue;
        }

        const int cond_x = condition.s & 0x3f;
        const int cond_y = (condition.s >> 6) & 0x3f;
        if (cond_x != x0 || cond_y != y0) {
            continue;
        }

        if (condition.b < 0 ||
            static_cast<std::size_t>(condition.b) >= program.number_count ||
            condition.a < 0 ||
            static_cast<std::size_t>(condition.a) >= program.code_count) {
            continue;
        }

        // 12-bit packing is comfortably above current kMaxOps/number-pool
        // limits, but keep the format self-checking.
        if (condition.a > 0x0fff || condition.b > 0x0fff) {
            continue;
        }

        if(!flow_is_straight(i,20+(has_extra_move?2:0)+condition_slots))continue;

        first.code = or_escape
            ? OpCode::COMPLEX_ITER_OR_JZ
            : OpCode::COMPLEX_ITER_SUMSQ_JZ;

        first.a =
            (x0 & 0x3f) |
            ((y0 & 0x3f) << 6) |
            ((real_add & 0x3f) << 12) |
            ((imag_add & 0x3f) << 18) |
            ((temp & 0x3f) << 24);

        first.b =
            (condition.a & 0x0fff) |
            ((condition.b & 0x0fff) << 12);

        first.s = static_cast<std::uint16_t>(
            (move_dst & 0x3f) |
            ((move_src & 0x3f) << 6)
        );

        const bool fuse_next =
            static_cast<std::size_t>(condition.a) < program.code_count &&
            program.code[condition.a].code == OpCode::FOR_INCR;

        first.flags =
            (has_extra_move ? 1u : 0u) |
            (fuse_next ? 2u : 0u);

        const std::size_t total_slots =
            20 + (has_extra_move ? 2 : 0) + condition_slots;

        // All covered opcodes remain intact for direct GOTO entry.
        i += total_slots - 1;
    }

    // Stage 4C cross-line graphics fusion. As with Stage 4A, covered BASIC
    // line starts stay intact so direct GOTO entry preserves normal semantics.
    for (std::size_t i = 0; i < program.code_count; ++i) {
        Op& first = program.code[i];

        // G=INT(A*B) / COLOR G,G,G / PSET X,Y
        // Raw slot layout remains 5 + 4 + 3 = 12 slots even when the first
        // multiplication has already become MUL_VV_PUSH.
        if (i + 11 < program.code_count && flow_is_straight(i,12)) {
            int lhs = -1;
            int rhs = -1;

            if (first.code == OpCode::MUL_VV_PUSH) {
                lhs = first.a;
                rhs = first.b;
            } else if (first.code == OpCode::LOAD_NUM &&
                       program.code[i + 1].code == OpCode::LOAD_NUM &&
                       program.code[i + 2].code == OpCode::MUL_NUM) {
                lhs = first.a;
                rhs = program.code[i + 1].a;
            }

            if (lhs >= 0 &&
                program.code[i + 3].code == OpCode::CALLFN &&
                program.code[i + 3].a == FnId::INT &&
                program.code[i + 3].b == 1 &&
                program.code[i + 4].code == OpCode::STORE_NUM) {
                const int gray = program.code[i + 4].a;

                // RGB fusion retains raw tail slots; compose it into the larger
                // gray pipeline instead of letting first-pass order block fusion.
                const auto& color=program.code[i+5];
                const auto packed=static_cast<std::uint32_t>(color.a);
                const bool color_start=(color.code==OpCode::LOAD_NUM&&color.a==gray)||
                    (color.code==OpCode::RGB_PSET_VV&&(packed&63u)==static_cast<unsigned>(gray)&&
                     ((packed>>6)&63u)==static_cast<unsigned>(gray)&&
                     ((packed>>12)&63u)==static_cast<unsigned>(gray)&&
                     ((packed>>18)&63u)==static_cast<unsigned>(program.code[i+9].a)&&
                     ((packed>>24)&63u)==static_cast<unsigned>(program.code[i+10].a));
                if (color_start &&
                    program.code[i + 6].code == OpCode::LOAD_NUM &&
                    program.code[i + 7].code == OpCode::LOAD_NUM &&
                    program.code[i + 6].a == gray &&
                    program.code[i + 7].a == gray &&
                    program.code[i + 8].code == OpCode::CALLFN &&
                    program.code[i + 8].a == FnId::GCOLOR &&
                    program.code[i + 8].b == 3 &&
                    program.code[i + 9].code == OpCode::LOAD_NUM &&
                    program.code[i + 10].code == OpCode::LOAD_NUM &&
                    program.code[i + 11].code == OpCode::CALLFN &&
                    program.code[i + 11].a == FnId::GPSET &&
                    program.code[i + 11].b == 2) {
                    const int x = program.code[i + 9].a;
                    const int y = program.code[i + 10].a;

                    if (numeric_slot(program, lhs) &&
                        numeric_slot(program, rhs) &&
                        numeric_slot(program, gray) &&
                        numeric_slot(program, x) &&
                        numeric_slot(program, y)) {
                        first.code = OpCode::GRAY_PSET_MUL_INT;
                        first.a =
                            (gray & 0x3f) |
                            ((lhs & 0x3f) << 6) |
                            ((rhs & 0x3f) << 12) |
                            ((x & 0x3f) << 18) |
                            ((y & 0x3f) << 24);
                        first.b = 0;
                        first.s = 0;
                        first.flags = 0;
                        i += 11;
                        continue;
                    }
                }
            }
        }

        // R=MIN(CAP,I*KR), G=MIN(CAP,I*KG), B=MIN(CAP,I*KB),
        // COLOR R,G,B, PSET X,Y.
        // Each color assignment occupies six original IL slots.
        if (i + 24 < program.code_count && flow_is_straight(i,25)) {
            int source_slot = -1;
            int dst[3] = {-1, -1, -1};
            int mul[3] = {0, 0, 0};
            int cap = -1;
            bool ok = true;

            for (int channel = 0; channel < 3 && ok; ++channel) {
                const std::size_t p = i + static_cast<std::size_t>(channel * 6);

                if (program.code[p].code != OpCode::PUSH_NUM ||
                    program.code[p].a < 0 ||
                    static_cast<std::size_t>(program.code[p].a) >=
                        program.number_count) {
                    ok = false;
                    break;
                }

                const BasicNumber cap_value =
                    program.number_pool[program.code[p].a];
                const int cap_int = static_cast<int>(cap_value);
                if (cap_value != static_cast<BasicNumber>(cap_int) ||
                    cap_int < 0 || cap_int > 255) {
                    ok = false;
                    break;
                }

                if (channel == 0) cap = cap_int;
                else if (cap != cap_int) {
                    ok = false;
                    break;
                }

                int src = -1;
                int mul_index = -1;

                if (program.code[p + 1].code == OpCode::MUL_CV_PUSH) {
                    mul_index = program.code[p + 1].a;
                    src = program.code[p + 1].b;
                } else if (program.code[p + 1].code == OpCode::LOAD_NUM &&
                           program.code[p + 2].code == OpCode::PUSH_NUM &&
                           program.code[p + 3].code == OpCode::MUL_NUM) {
                    src = program.code[p + 1].a;
                    mul_index = program.code[p + 2].a;
                } else {
                    ok = false;
                    break;
                }

                if (mul_index < 0 ||
                    static_cast<std::size_t>(mul_index) >=
                        program.number_count) {
                    ok = false;
                    break;
                }

                const BasicNumber mul_value = program.number_pool[mul_index];
                const int mul_int = static_cast<int>(mul_value);
                if (mul_value != static_cast<BasicNumber>(mul_int) ||
                    mul_int < 0 || mul_int > 255) {
                    ok = false;
                    break;
                }

                if (channel == 0) source_slot = src;
                else if (source_slot != src) {
                    ok = false;
                    break;
                }

                if (program.code[p + 4].code != OpCode::CALLFN ||
                    program.code[p + 4].a != FnId::MIN ||
                    program.code[p + 4].b != 2 ||
                    program.code[p + 5].code != OpCode::STORE_NUM) {
                    ok = false;
                    break;
                }

                dst[channel] = program.code[p + 5].a;
                mul[channel] = mul_int;
            }

            if (ok) {
                const std::size_t color_pc = i + 18;
                const std::size_t pset_pc = i + 22;

                ok =
                    program.code[color_pc].code == OpCode::LOAD_NUM &&
                    program.code[color_pc + 1].code == OpCode::LOAD_NUM &&
                    program.code[color_pc + 2].code == OpCode::LOAD_NUM &&
                    program.code[color_pc].a == dst[0] &&
                    program.code[color_pc + 1].a == dst[1] &&
                    program.code[color_pc + 2].a == dst[2] &&
                    program.code[color_pc + 3].code == OpCode::CALLFN &&
                    program.code[color_pc + 3].a == FnId::GCOLOR &&
                    program.code[color_pc + 3].b == 3 &&
                    program.code[pset_pc].code == OpCode::LOAD_NUM &&
                    program.code[pset_pc + 1].code == OpCode::LOAD_NUM &&
                    program.code[pset_pc + 2].code == OpCode::CALLFN &&
                    program.code[pset_pc + 2].a == FnId::GPSET &&
                    program.code[pset_pc + 2].b == 2;
            }

            if (ok) {
                const int x = program.code[i + 22].a;
                const int y = program.code[i + 23].a;

                if (numeric_slot(program, source_slot) &&
                    numeric_slot(program, dst[0]) &&
                    numeric_slot(program, dst[1]) &&
                    numeric_slot(program, dst[2]) &&
                    numeric_slot(program, x) &&
                    numeric_slot(program, y)) {
                    first.code = OpCode::RGB_PSET_MINMUL;
                    first.a =
                        (source_slot & 0x3f) |
                        ((dst[0] & 0x3f) << 6) |
                        ((dst[1] & 0x3f) << 12) |
                        ((dst[2] & 0x3f) << 18) |
                        ((x & 0x3f) << 24);
                    first.b =
                        (mul[0] & 0xff) |
                        ((mul[1] & 0xff) << 8) |
                        ((mul[2] & 0xff) << 16) |
                        ((cap & 0xff) << 24);
                    first.s = static_cast<std::uint16_t>(y & 0x3f);
                    first.flags = 0;
                    i += 24;
                    continue;
                }
            }
        }
    }

    // Stage 5: specialize remaining purely numeric function calls after the
    // cross-line pixel fusions have had a chance to consume INT/MIN patterns.
    for (std::size_t i = 0; i < program.code_count; ++i) {
        Op& op = program.code[i];
        if (op.code != OpCode::CALLFN) continue;

        switch (op.a) {
            case FnId::PI:
            case FnId::RND:
            case FnId::TIMER:
                if (op.b == 0) op.code = OpCode::FN0_NUM;
                break;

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
            case FnId::SGN:
            case FnId::RNDI:
                if (op.b == 1) op.code = OpCode::FN1_NUM;
                break;

            case FnId::ATAN2:
            case FnId::MIN:
            case FnId::MAX:
                if (op.b == 2) op.code = OpCode::FN2_NUM;
                break;

            case FnId::CLAMP:
                if (op.b == 3) op.code = OpCode::FN3_NUM;
                break;

            default:
                break;
        }
    }

    // Stage 4C fallback after Stage 5.
    // If the initial cross-line pass missed the grayscale path, INT has now
    // become FN1_NUM. Re-match the same 12-slot pixel pipeline here so the
    // specialization still collapses to one dispatch.
    for (std::size_t i = 0; i < program.code_count; ++i) {
        if (i + 11 >= program.code_count) break;
        if(!flow_is_straight(i,12))continue;

        Op& first = program.code[i];

        int lhs = -1;
        int rhs = -1;

        if (first.code == OpCode::MUL_VV_PUSH) {
            lhs = first.a;
            rhs = first.b;
        } else if (first.code == OpCode::LOAD_NUM &&
                   program.code[i + 1].code == OpCode::LOAD_NUM &&
                   program.code[i + 2].code == OpCode::MUL_NUM) {
            lhs = first.a;
            rhs = program.code[i + 1].a;
        } else {
            continue;
        }

        const Op& int_op = program.code[i + 3];
        const bool is_int =
            (int_op.code == OpCode::CALLFN &&
             int_op.a == FnId::INT &&
             int_op.b == 1) ||
            (int_op.code == OpCode::FN1_NUM &&
             int_op.a == FnId::INT);

        if (!is_int ||
            program.code[i + 4].code != OpCode::STORE_NUM) {
            continue;
        }

        const int gray = program.code[i + 4].a;

        if (program.code[i + 5].code != OpCode::LOAD_NUM ||
            program.code[i + 6].code != OpCode::LOAD_NUM ||
            program.code[i + 7].code != OpCode::LOAD_NUM ||
            program.code[i + 5].a != gray ||
            program.code[i + 6].a != gray ||
            program.code[i + 7].a != gray ||
            program.code[i + 8].code != OpCode::CALLFN ||
            program.code[i + 8].a != FnId::GCOLOR ||
            program.code[i + 8].b != 3 ||
            program.code[i + 9].code != OpCode::LOAD_NUM ||
            program.code[i + 10].code != OpCode::LOAD_NUM ||
            program.code[i + 11].code != OpCode::CALLFN ||
            program.code[i + 11].a != FnId::GPSET ||
            program.code[i + 11].b != 2) {
            continue;
        }

        const int x = program.code[i + 9].a;
        const int y = program.code[i + 10].a;

        if (!numeric_slot(program, lhs) ||
            !numeric_slot(program, rhs) ||
            !numeric_slot(program, gray) ||
            !numeric_slot(program, x) ||
            !numeric_slot(program, y)) {
            continue;
        }

        first.code = OpCode::GRAY_PSET_MUL_INT;
        first.a =
            (gray & 0x3f) |
            ((lhs & 0x3f) << 6) |
            ((rhs & 0x3f) << 12) |
            ((x & 0x3f) << 18) |
            ((y & 0x3f) << 24);
        first.b = 0;
        first.s = 0;
        first.flags = 0;

        i += 11;
    }

    // Stage 4C robust fallback: once Stage 5 has specialized INT as
    // FN1_NUM, consume the already-computed numeric TOS and fuse the remainder
    // of G=INT(...), COLOR G,G,G, PSET X,Y. This is independent of how the
    // preceding multiplication was represented.
    for (std::size_t i = 0; i < program.code_count; ++i) {
        if (i + 8 >= program.code_count) break;
        if(!flow_is_straight(i,9))continue;

        Op& first = program.code[i];
        if (first.code != OpCode::FN1_NUM ||
            first.a != FnId::INT ||
            program.code[i + 1].code != OpCode::STORE_NUM) {
            continue;
        }

        const int gray = program.code[i + 1].a;

        if (program.code[i + 2].code != OpCode::LOAD_NUM ||
            program.code[i + 3].code != OpCode::LOAD_NUM ||
            program.code[i + 4].code != OpCode::LOAD_NUM ||
            program.code[i + 2].a != gray ||
            program.code[i + 3].a != gray ||
            program.code[i + 4].a != gray ||
            program.code[i + 5].code != OpCode::CALLFN ||
            program.code[i + 5].a != FnId::GCOLOR ||
            program.code[i + 5].b != 3 ||
            program.code[i + 6].code != OpCode::LOAD_NUM ||
            program.code[i + 7].code != OpCode::LOAD_NUM ||
            program.code[i + 8].code != OpCode::CALLFN ||
            program.code[i + 8].a != FnId::GPSET ||
            program.code[i + 8].b != 2) {
            continue;
        }

        const int x = program.code[i + 6].a;
        const int y = program.code[i + 7].a;

        if (!numeric_slot(program, gray) ||
            !numeric_slot(program, x) ||
            !numeric_slot(program, y)) {
            continue;
        }

        first.code = OpCode::GRAY_PSET_INT_STACK;
        first.a =
            (gray & 0x3f) |
            ((x & 0x3f) << 6) |
            ((y & 0x3f) << 12);
        first.b = 0;
        first.s = 0;
        first.flags = 0;

        i += 8;
    }

    // Stage 8: a late residual pass catches simple numeric patterns that were
    // skipped by an earlier fusion or exposed by the cross-line passes.
    for (std::size_t i = 0; i < program.code_count; ++i) {
        Op& first = program.code[i];

        // Retry A + B*C -> DST after the earlier passes.
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 6) &&
            program.code[i + 1].code == OpCode::LOAD_NUM &&
            program.code[i + 2].code == OpCode::LOAD_NUM &&
            program.code[i + 3].code == OpCode::MUL_NUM &&
            program.code[i + 4].code == OpCode::ADD_NUM &&
            program.code[i + 5].code == OpCode::STORE_NUM) {
            const int addend = first.a;
            const int lhs = program.code[i + 1].a;
            const int rhs = program.code[i + 2].a;
            const int dst = program.code[i + 5].a;

            if (numeric_slot(program, addend) &&
                numeric_slot(program, lhs) &&
                numeric_slot(program, rhs) &&
                numeric_slot(program, dst)) {
                first.code = OpCode::MULADD_VVV_STORE;
                first.a =
                    (dst & 0x3f) |
                    ((addend & 0x3f) << 6) |
                    ((lhs & 0x3f) << 12) |
                    ((rhs & 0x3f) << 18);
                first.b = 0;
                first.s = 0;
                first.flags = 0;
                i += 5;
                continue;
            }
        }

        // Constant assignment.
        if (first.code == OpCode::PUSH_NUM &&
            tail_is_straight(i, 2) &&
            program.code[i + 1].code == OpCode::STORE_NUM &&
            first.a >= 0 &&
            static_cast<std::size_t>(first.a) < program.number_count &&
            numeric_slot(program, program.code[i + 1].a)) {
            first.code = OpCode::STORE_CONST_NUM;
            first.b = first.a;
            first.a = program.code[i + 1].a;
            first.s = 0;
            first.flags = 0;
            ++i;
            continue;
        }

        // Variable op constant. The VM can also consume a following STORE_NUM.
        if (first.code == OpCode::LOAD_NUM &&
            tail_is_straight(i, 3) &&
            program.code[i + 1].code == OpCode::PUSH_NUM &&
            program.code[i + 1].a >= 0 &&
            static_cast<std::size_t>(program.code[i + 1].a) <
                program.number_count &&
            numeric_slot(program, first.a)) {
            OpCode fused = OpCode::HALT;
            switch (program.code[i + 2].code) {
                case OpCode::ADD_NUM:
                    fused = OpCode::ADD_VC_PUSH;
                    break;
                case OpCode::SUB_NUM:
                    fused = OpCode::SUB_VC_PUSH;
                    break;
                case OpCode::DIV_NUM:
                    fused = OpCode::DIV_VC_PUSH;
                    break;
                case OpCode::MUL_NUM:
                    fused = OpCode::MUL_CV_PUSH;
                    break;
                default:
                    break;
            }

            if (fused != OpCode::HALT) {
                const int slot = first.a;
                const int constant = program.code[i + 1].a;
                first.code = fused;
                if (fused == OpCode::MUL_CV_PUSH) {
                    first.a = constant;
                    first.b = slot;
                } else {
                    first.a = slot;
                    first.b = constant;
                }
                first.s = 0;
                first.flags = 0;
                i += 2;
                continue;
            }
        }
    }
}

struct Parser {
    const char* p = nullptr;
    CompiledProgram* out = nullptr;
    CompileControl* control = nullptr;
    std::int32_t line = 0;
    int scope=-1;
    bool stored_program=false;
    bool double_context=false, saw_double=false;
    char error[96] = {};

    const CompileControl::Constant* constant(const char* name) const {
        if(!control)return nullptr;
        for(std::size_t i=control->constant_count;i>0;--i) {
            const auto& c=control->constants[i-1];
            if((c.scope==scope||c.scope==-1)&&!std::strcmp(c.name,name))return &c;
        }
        return nullptr;
    }
    int resolve_symbol(const char* name, bool declaration=false, bool array=false) {
        if(constant(name)){set_error("CONST IS READ ONLY");return -1;}

        if(out->source_mode==ProgramSourceMode::Structured && out->find_function(name,true)>=0) {
            set_error("FUNCTION / SCALAR NAME COLLISION");return -1;
        }
        if(scope>=0) {
            const auto& fn=out->functions[scope];
            for(std::size_t i=0;i<out->symbol_count;++i)
                if((fn.global_mask&(std::uint64_t{1}<<i))&&!std::strcmp(name,out->symbols[i].name))
                    return static_cast<int>(i);
            if(control&&control->explicit_variables&&!declaration) {
                for(std::size_t i=0;i<fn.local_count;++i)
                    if(!std::strcmp(fn.locals[i].symbol.name,name))return static_cast<int>(kMaxSymbols+i);
                set_error("UNDECLARED VARIABLE");return -1;
            }
            const int local=out->add_local(scope,name);
            if(local<0){set_error("FUNCTION LOCAL LIMIT / OUT OF MEMORY");return -1;}
            return static_cast<int>(kMaxSymbols)+local;
        }
        if(control&&control->explicit_variables&&!declaration) {
            for(std::size_t i=0;i<out->symbol_count;++i)
                if(!std::strcmp(name,out->symbols[i].name)) {
                    const auto declared=array?control->declared_arrays:control->declared_scalars;
                    if(declared&(std::uint64_t{1}<<i))return static_cast<int>(i);
                    break;
                }
            set_error("UNDECLARED VARIABLE");return -1;
        }
        const int slot=out->find_or_add_symbol(name);
        if(slot>=0&&declaration&&control) {
            auto& declared=array?control->declared_arrays:control->declared_scalars;
            declared|=std::uint64_t{1}<<slot;
        }
        return slot;
    }
    const Symbol& symbol(int slot) const {
        return slot>=static_cast<int>(kMaxSymbols)
            ?out->functions[scope].locals[slot-kMaxSymbols].symbol:out->symbols[slot];
    }
    static char upper(char c) {
        return (c >= 'a' && c <= 'z')
            ? static_cast<char>(c - 'a' + 'A')
            : c;
    }

    void set_error(const char* message) {
        if (error[0] == '\0') {
            std::snprintf(error, sizeof(error), "%s", message);
        }
    }

    void skip_spaces() {
        while (*p == ' ' || *p == '\t') ++p;
    }

    bool match_char(char c) {
        skip_spaces();
        if (*p != c) return false;
        ++p;
        return true;
    }

    bool peek_char(char c) {skip_spaces();return *p==c;}
    bool expect_char(char c) {
        if (match_char(c)) return true;
        set_error("SYNTAX ERROR");
        return false;
    }

    bool match_word(const char* word) {
        return basic_lexical::match_word(p, word);
    }

    bool peek_word(const char* word) {
        const char* save = p;
        const bool ok = match_word(word);
        p = save;
        return ok;
    }

    bool parse_identifier(char* name, std::size_t capacity) {
        skip_spaces();

        if (!(std::isalpha(static_cast<unsigned char>(*p)) || *p == '_')) {
            return false;
        }

        std::size_t n = 0;bool overflow=false;
        while (std::isalnum(static_cast<unsigned char>(*p)) ||
               *p == '_' || *p == '$') {
            if (n + 1 < capacity) name[n++] = upper(*p);else overflow=true;
            ++p;
        }

        if(*p=='#'||*p=='%') {if(n+1<capacity)name[n++]=*p;else overflow=true;++p;}
        name[n] = '\0';
        if(overflow&&out&&out->source_mode==ProgramSourceMode::Structured){set_error("IDENTIFIER TOO LONG");return false;}
        return n != 0;
    }

    bool emit(
        OpCode code,
        std::int32_t a = 0,
        std::int32_t b = 0,
        BasicNumber d = 0.0,
        std::uint16_t s = 0
    ) {
        Op op;
        op.code = code;
        op.a = a;
        op.b = b;
        op.s = s;
        int typed_slot=a;
        if(code==OpCode::FOR_INCR&&typed_slot<0&&control&&control->for_depth)
            typed_slot=control->for_stack[control->for_depth-1].slot;
        if((code==OpCode::LOAD_NUM||code==OpCode::STORE_NUM||code==OpCode::FOR_INIT||
            code==OpCode::FOR_CHECK||code==OpCode::FOR_INCR)&&typed_slot>=0) {
            const auto type=symbol(typed_slot).type;
            if(type==ValueType::Double||type==ValueType::Integer) {
                op.code=code==OpCode::LOAD_NUM?OpCode::LOAD_TYPED:code==OpCode::STORE_NUM?OpCode::STORE_TYPED:
                    code==OpCode::FOR_INIT?OpCode::FOR_TYPED_INIT:code==OpCode::FOR_CHECK?OpCode::FOR_TYPED_CHECK:OpCode::FOR_TYPED_INCR;
                op.flags=static_cast<std::uint8_t>(type);
                op.s=typed_slot>=static_cast<int>(kMaxSymbols)?1:0;
                op.a=op.s?out->functions[scope].locals[typed_slot-kMaxSymbols].slot:typed_slot;
                if(!out->emit(op)){set_error("PROGRAM TOO COMPLEX");return false;}return true;
            }
        }
        if(code==OpCode::CALLFN&&a==FnId::INPUT) {
            const auto type=symbol(b).type;
            if(type==ValueType::Double||type==ValueType::Integer) {
                op.code=OpCode::INPUT_TYPED;op.flags=static_cast<std::uint8_t>(type);
                op.s=b>=static_cast<int>(kMaxSymbols)?1:0;
                op.a=op.s?out->functions[scope].locals[b-kMaxSymbols].slot:b;op.b=0;
                if(!out->emit(op)){set_error("PROGRAM TOO COMPLEX");return false;}return true;
            }
        }
        if(scope>=0) {
        if(code==OpCode::FOR_INCR && a<0 && control->for_depth &&
           control->for_stack[control->for_depth-1].slot>=static_cast<int>(kMaxSymbols))
            op.code=OpCode::FOR_LOCAL_INCR;
        const bool local=a>=static_cast<int>(kMaxSymbols);
        if(local) {
            OpCode converted=code;
            switch(code) {
                case OpCode::LOAD_NUM:converted=OpCode::LOAD_LOCAL_NUM;break;
                case OpCode::STORE_NUM:converted=OpCode::STORE_LOCAL_NUM;break;
                case OpCode::LOAD_STR:converted=OpCode::LOAD_LOCAL_STR;break;
                case OpCode::STORE_STR:converted=OpCode::STORE_LOCAL_STR;break;
                case OpCode::FOR_INIT:converted=OpCode::FOR_LOCAL_INIT;break;
                case OpCode::FOR_CHECK:converted=OpCode::FOR_LOCAL_CHECK;break;
                case OpCode::FOR_INCR:converted=OpCode::FOR_LOCAL_INCR;break;
                default:break;
            }
            if(converted!=code) {
                op.code=converted;op.a=out->functions[scope].locals[a-kMaxSymbols].slot;
            }
        }
        if(code==OpCode::CALLFN && a==FnId::INPUT && b>=static_cast<int>(kMaxSymbols)) {
            const auto& local_symbol=out->functions[scope].locals[b-kMaxSymbols];
            op.code=OpCode::INPUT_LOCAL;op.a=local_symbol.slot;op.b=local_symbol.symbol.is_string?1:0;
        }

        }
        if (code == OpCode::PUSH_NUM) {
            const std::int32_t index = out->intern_number(d);
            if (index < 0) {
                set_error("NUMBER POOL FULL");
                return false;
            }
            op.a = index;
        }

        if (!out->emit(op)) {
            set_error("PROGRAM TOO COMPLEX");
            return false;
        }
        return true;
    }

    bool emit_line_jump(OpCode code, std::int32_t target) {
        if(out->source_mode==ProgramSourceMode::Structured) {
            set_error("LINE BRANCH NOT ALLOWED IN STRUCTURED");return false;
        }
        // b=1 identifies a BASIC line target that is resolved after compile.
        return emit(code, target, 1);
    }

    bool parse_line_target(std::int32_t& target) {
        skip_spaces();
        char* end = nullptr;
        const long value = std::strtol(p, &end, 10);

        if (end == p || value < 0 || value > INT32_MAX) return false;

        p = end;
        target = static_cast<std::int32_t>(value);
        return true;
    }

    bool emit_typed_constant(const NumericValue& value) {
        if(value.type==ValueType::Single)return emit(OpCode::PUSH_NUM,0,0,value.single);
        const auto index=value.type==ValueType::Double?out->intern_double(value.real):out->intern_integer(value.integer);
        if(index<0){set_error("NUMBER POOL FULL / OUT OF MEMORY");return false;}
        Op op;op.code=OpCode::PUSH_TYPED;op.a=index;op.flags=static_cast<std::uint8_t>(value.type);
        if(value.type==ValueType::Double)saw_double=true;
        if(!out->emit(op)){set_error("PROGRAM TOO COMPLEX");return false;}return true;
    }
    bool emit_numeric(OpCode code,ExprType a,ExprType b=ExprType::Number,bool unary=false) {
        if(!double_context&&a==ExprType::Number&&(unary||b==ExprType::Number))return emit(code);
        Op op;op.code=unary?OpCode::NUMERIC_UNARY:OpCode::NUMERIC_BINARY;
        op.a=static_cast<std::int32_t>(code);op.flags=double_context?1:0;
        if(!out->emit(op)){set_error("PROGRAM TOO COMPLEX");return false;}return true;
    }
    ExprType parse_expression(ValueType context=ValueType::Single) {
        const bool prior_context=double_context, prior_saw=saw_double;
        double_context=prior_context||context==ValueType::Double;saw_double=false;
        const char* start=p;
        const auto first=out->code_count, singles=out->number_count,
            doubles=out->double_count, integers=out->integer_count, strings=out->string_used;
        auto type=parse_or();
        // Recompile the whole expression when a later Double operand reveals
        // its context. No earlier multiply/add may have rounded to Single.
        if(type!=ExprType::Invalid&&saw_double&&!double_context) {
            p=start;out->code_count=first;out->number_count=singles;
            out->double_count=doubles;out->integer_count=integers;out->string_used=strings;
            double_context=true;type=parse_or();
        }
        saw_double=prior_saw||saw_double;double_context=prior_context;
        return type;
    }

    ExprType parse_or() {
        ExprType type = parse_xor();
        if (type == ExprType::Invalid) return type;

        while (match_word("OR")) {
            ExprType rhs = parse_xor();
            if (!numeric(type) || !numeric(rhs)) {
                set_error("TYPE MISMATCH");
                return ExprType::Invalid;
            }
            if (!emit_numeric(OpCode::OR_NUM,type,rhs)) return ExprType::Invalid;
            type = ExprType::Number;
        }

        return type;
    }

    ExprType parse_xor() {
        ExprType type = parse_and();
        if (type == ExprType::Invalid) return type;

        while (match_word("XOR")) {
            ExprType rhs = parse_and();
            if (!numeric(type) || !numeric(rhs)) {
                set_error("TYPE MISMATCH");
                return ExprType::Invalid;
            }
            if (!emit_numeric(OpCode::BXOR_NUM,type,rhs)) return ExprType::Invalid;
            type = promoted(type,rhs,double_context);
        }

        return type;
    }

    ExprType parse_and() {
        ExprType type = parse_relation();
        if (type == ExprType::Invalid) return type;

        while (match_word("AND")) {
            ExprType rhs = parse_relation();
            if (!numeric(type) || !numeric(rhs)) {
                set_error("TYPE MISMATCH");
                return ExprType::Invalid;
            }
            if (!emit_numeric(OpCode::AND_NUM,type,rhs)) return ExprType::Invalid;
            type = ExprType::Number;
        }

        return type;
    }

    ExprType parse_relation() {
        ExprType left = parse_shift();
        if (left == ExprType::Invalid) return left;

        skip_spaces();

        OpCode op = OpCode::HALT;
        bool found = true;

        if (p[0] == '<' && p[1] == '>') {
            op = OpCode::CNE; p += 2;
        } else if (p[0] == '<' && p[1] == '=') {
            op = OpCode::CLE; p += 2;
        } else if (p[0] == '>' && p[1] == '=') {
            op = OpCode::CGE; p += 2;
        } else if (p[0] == '=') {
            op = OpCode::CEQ; ++p;
        } else if (p[0] == '<') {
            op = OpCode::CLT; ++p;
        } else if (p[0] == '>') {
            op = OpCode::CGT; ++p;
        } else {
            found = false;
        }

        if (!found) return left;

        ExprType right = parse_shift();
        if (right == ExprType::Invalid) return right;

        if (numeric(left) && numeric(right)) {
            op = numeric_compare_opcode(op);
        }

        if (!(numeric(left)&&numeric(right)?emit_numeric(op,left,right):emit(op))) return ExprType::Invalid;
        return ExprType::Number;
    }

    ExprType parse_shift() {
        ExprType type = parse_add_sub();
        if (type == ExprType::Invalid) return type;
        while (true) {
            skip_spaces();
            if (!((p[0] == '<' && p[1] == '<') ||
                  (p[0] == '>' && p[1] == '>'))) break;
            const OpCode op = p[0] == '<' ? OpCode::SHL_NUM : OpCode::SHR_NUM;
            p += 2;
            const ExprType rhs = parse_add_sub();
            if (!numeric(type) || !numeric(rhs)) {
                set_error("TYPE MISMATCH");
                return ExprType::Invalid;
            }
            if (!emit_numeric(op,type,rhs)) return ExprType::Invalid;
            type=promoted(type,rhs,double_context);
            if((op==OpCode::DIV_NUM||op==OpCode::POW_NUM)&&type==ExprType::Integer)type=ExprType::Number;
        }
        return type;
    }

    ExprType parse_add_sub() {
        ExprType type = parse_mul_div();
        if (type == ExprType::Invalid) return type;

        while (true) {
            skip_spaces();
            const char op = *p;
            if (op != '+' && op != '-') break;
            ++p;

            ExprType rhs = parse_mul_div();
            if (rhs == ExprType::Invalid) return rhs;

            if (op == '+') {
                if (numeric(type) && numeric(rhs)) {
                    if (!emit_numeric(OpCode::ADD_NUM,type,rhs)) return ExprType::Invalid;
                    type = promoted(type,rhs,double_context);
                } else {
                    if (!emit(OpCode::ADD)) return ExprType::Invalid;
                    type = ExprType::String;
                }
            } else {
                if (!numeric(type) || !numeric(rhs)) {
                    set_error("TYPE MISMATCH");
                    return ExprType::Invalid;
                }
                if (!emit_numeric(OpCode::SUB_NUM,type,rhs)) return ExprType::Invalid;
                type=promoted(type,rhs,double_context);
            }
        }

        return type;
    }

    ExprType parse_mul_div() {
        ExprType type = parse_pow();
        if (type == ExprType::Invalid) return type;

        while (true) {
            skip_spaces();

            OpCode op = OpCode::HALT;
            bool found = true;

            if (*p == '*') {
                op = OpCode::MUL; ++p;
            } else if (*p == '/') {
                op = OpCode::DIV; ++p;
            } else if (*p == '\\') {
                op = OpCode::IDIV_NUM; ++p;
            } else if (match_word("MOD")) {
                op = OpCode::MOD;
            } else {
                found = false;
            }

            if (!found) break;

            ExprType rhs = parse_pow();
            if (!numeric(type) || !numeric(rhs)) {
                set_error("TYPE MISMATCH");
                return ExprType::Invalid;
            }

            if (op == OpCode::MUL) op = OpCode::MUL_NUM;
            else if (op == OpCode::DIV) op = OpCode::DIV_NUM;
            else if (op == OpCode::MOD) op = OpCode::MOD_NUM;

            if (!emit_numeric(op,type,rhs)) return ExprType::Invalid;
            type=promoted(type,rhs,double_context);
            if((op==OpCode::DIV_NUM||op==OpCode::POW_NUM)&&type==ExprType::Integer)type=ExprType::Number;
        }

        return type;
    }

    ExprType parse_pow() {
        ExprType type = parse_unary();
        if (type == ExprType::Invalid) return type;

        while (true) {
            skip_spaces();
            if (*p != '^') break;
            ++p;

            ExprType rhs = parse_unary();
            if (!numeric(type) || !numeric(rhs)) {
                set_error("TYPE MISMATCH");
                return ExprType::Invalid;
            }

            if (!emit_numeric(OpCode::POW_NUM,type,rhs)) return ExprType::Invalid;
            type=promoted(type,rhs,double_context);if(type==ExprType::Integer)type=ExprType::Number;
        }

        return type;
    }

    ExprType parse_unary() {
        skip_spaces();

        if (*p == '+') {
            ++p;
            return parse_unary();
        }

        if (*p == '-') {
            const char* token=p;char* end=nullptr;std::strtod(p,&end);
            if(end!=p&&*end=='%') {
                NumericValue value;
                if(auto error=parse_numeric_literal(token,false,value)){set_error(error);return ExprType::Invalid;}
                p=token;if(!emit_typed_constant(value))return ExprType::Invalid;return ExprType::Integer;
            }
            ++p;
            ExprType type = parse_unary();
            if (!numeric(type)) {
                set_error("TYPE MISMATCH");
                return ExprType::Invalid;
            }
            if (!emit_numeric(OpCode::NEG_NUM,type,ExprType::Number,true)) return ExprType::Invalid;
            return double_context?ExprType::Double:type;
        }

        if (match_word("NOT")) {
            ExprType type = parse_unary();
            if (!numeric(type)) {
                set_error("TYPE MISMATCH");
                return ExprType::Invalid;
            }
            if (!emit_numeric(OpCode::NOT_NUM,type,ExprType::Number,true)) return ExprType::Invalid;
            return ExprType::Number;
        }

        return parse_primary();
    }

    ExprType parse_function_call(int id, bool parenthesized) {
        int argc = 0;ExprType arguments=ExprType::Integer;bool typed=false;
        const bool parent_context=double_context;
        const bool parent_saw_double=saw_double;
        if(id==FnId::CSNG||id==FnId::CINT)double_context=false;

        if (parenthesized) {
            if (!match_char(')')) {
                while (true) {
                    const auto argument=parse_expression(id==FnId::CDBL?ValueType::Double:ValueType::Single);
                    if(argument==ExprType::Invalid)return argument;
                    typed=typed||argument==ExprType::Double||argument==ExprType::Integer;
                    if(numeric(argument))arguments=promoted(arguments,argument);
                    ++argc;

                    if (match_char(',')) continue;
                    if (!expect_char(')')) return ExprType::Invalid;
                    break;
                }
            }
        } else if (!zero_arg_function(id)) {
            set_error("FUNCTION REQUIRES ()");
            return ExprType::Invalid;
        }

        double_context=parent_context;
        // Arguments do not promote an enclosing expression; the return type does.
        saw_double=parent_saw_double;
        const bool conversion=id==FnId::CDBL||id==FnId::CSNG||id==FnId::CINT;
        if(conversion&&argc!=1){set_error("ARGUMENT COUNT");return ExprType::Invalid;}
        if(typed||double_context||conversion) {
            Op op;op.code=OpCode::CALL_TYPED;op.a=id;op.b=argc;op.flags=double_context?1:0;
            if(!out->emit(op)){set_error("PROGRAM TOO COMPLEX");return ExprType::Invalid;}
        } else if (!emit(OpCode::CALLFN, id, argc)) {
            return ExprType::Invalid;
        }

        if(id==FnId::CDBL){saw_double=true;return ExprType::Double;}
        if(id==FnId::CSNG)return ExprType::Number;
        if(id==FnId::CINT||id==FnId::ERR||id==FnId::ERL)return ExprType::Integer;
        if(function_returns_string(id))return ExprType::String;
        const bool math=id==FnId::ABS||id==FnId::INT||(id>=FnId::SIN&&id<=FnId::ATAN2&&id!=FnId::RNDI);
        if(math&&(double_context||arguments==ExprType::Double)){saw_double=true;return ExprType::Double;}
        if((id==FnId::ABS||id==FnId::INT||id==FnId::MIN||id==FnId::MAX||id==FnId::CLAMP)&&typed&&arguments==ExprType::Integer)
            return ExprType::Integer;
        return ExprType::Number;
    }

    ExprType parse_primary() {
        skip_spaces();

        if (*p == '(') {
            ++p;
            ExprType type = parse_expression();
            if (!expect_char(')')) return ExprType::Invalid;
            return type;
        }

        if (*p == '"') {
            ++p;
            const char* start = p;
            while (*p && *p != '"') ++p;

            if (*p != '"') {
                set_error("UNTERMINATED STRING");
                return ExprType::Invalid;
            }

            const std::size_t length =
                static_cast<std::size_t>(p - start);
            const std::uint16_t offset =
                out->intern_string(start, length);
            ++p;

            if (offset == 0xffffu) {
                set_error("STRING POOL FULL");
                return ExprType::Invalid;
            }

            if (!emit(OpCode::PUSH_STR, 0, 0, 0.0, offset)) {
                return ExprType::Invalid;
            }

            return ExprType::String;
        }

        if ((p[0]=='&'&&(p[1]=='H'||p[1]=='h'))||std::isdigit(static_cast<unsigned char>(*p))||
            (*p=='.'&&std::isdigit(static_cast<unsigned char>(p[1])))) {
            NumericValue value;
            if(auto error=parse_numeric_literal(p,double_context,value)){set_error(error);return ExprType::Invalid;}
            if(!emit_typed_constant(value))return ExprType::Invalid;
            return expression_type(value.type);
        }

        char name[kSymbolNameLength] = {};
        if (!parse_identifier(name, sizeof(name))) {
            set_error("EXPECTED EXPRESSION");
            return ExprType::Invalid;
        }

        if(const auto* c=constant(name)) {
            if(c->string) {
                if(!emit(OpCode::PUSH_STR,0,0,0,c->text))return ExprType::Invalid;
                return ExprType::String;
            }
            if(!emit_typed_constant(c->number))return ExprType::Invalid;
            return expression_type(c->number.type);
        }
        if(!std::strcmp(name, "EOF")&&peek_char('(')) {
            if(!expect_char('(')||!numeric(parse_expression())||!expect_char(')')||!emit(OpCode::FILE_EOF))return ExprType::Invalid;
            return ExprType::Number;
        }
        if((!std::strcmp(name, "LBOUND")||!std::strcmp(name, "UBOUND"))&&peek_char('(')) {
            if(scope>=0){set_error("ARRAYS NOT SUPPORTED IN FUNCTION");return ExprType::Invalid;}
            if(!expect_char('('))return ExprType::Invalid;
            char array[kSymbolNameLength]={};
            if(!parse_identifier(array,sizeof(array))){set_error("EXPECTED ARRAY NAME");return ExprType::Invalid;}
            const int slot=resolve_symbol(array,false,true);
            if(slot<0)return ExprType::Invalid;
            if(match_char(',')) {
                if(!numeric(parse_expression())){set_error("DIMENSION MUST BE NUMERIC");return ExprType::Invalid;}
            } else if(!emit(OpCode::PUSH_NUM,0,0,1))return ExprType::Invalid;
            if(!expect_char(')')||!emit(OpCode::ARRAY_BOUND,slot,!std::strcmp(name, "UBOUND")))return ExprType::Invalid;
            return ExprType::Number;
        }
        const int fid = function_id(name);
        skip_spaces();
        if (*p == '(') {
            ++p;

            if(out->function_count) {
                const int user_id=out->find_function(name);
                if(user_id>=0)return parse_user_call(user_id);
            }
            if (fid >= 0) return parse_function_call(fid,true);
            if(scope>=0){set_error("ARRAYS NOT SUPPORTED IN FUNCTION");return ExprType::Invalid;}

            const int slot = resolve_symbol(name,false,true);
            if (slot < 0) {
                set_error("TOO MANY VARIABLES");
                return ExprType::Invalid;
            }
            const bool index_parent_saw=saw_double;
            int dims = 0;
            if (parse_expression() == ExprType::Invalid) return ExprType::Invalid;
            ++dims;

            if (match_char(',')) {
                if (parse_expression() == ExprType::Invalid) return ExprType::Invalid;
                ++dims;
            }

            if (!expect_char(')')) return ExprType::Invalid;

            saw_double=index_parent_saw;
            if (!emit(OpCode::LOAD_ARR, slot, dims)) {
                return ExprType::Invalid;
            }
            if(symbol(slot).type==ValueType::Double)saw_double=true;
            return expression_type(symbol(slot).type);
        }

        // Names such as MAX, MIN, ABS, etc. are valid BASIC
        // variable names when no argument list follows. Only true zero-arg
        // functions (RND, PI, TIMER) are recognized without parentheses.
        if (fid >= 0 && zero_arg_function(fid)) {
            return parse_function_call(fid, false);
        }

        skip_spaces();
        const int slot = resolve_symbol(name,false,*p=='(');
        if (slot < 0) {
            set_error("TOO MANY VARIABLES");
            return ExprType::Invalid;
        }

        const bool is_string = symbol(slot).is_string;
        if (!emit(is_string ? OpCode::LOAD_STR : OpCode::LOAD_NUM, slot)) {
            return ExprType::Invalid;
        }

        if(symbol(slot).type==ValueType::Double)saw_double=true;
        return expression_type(symbol(slot).type);
    }

    ExprType parse_user_call(int id) {
        const bool parent_saw=saw_double;
        const auto& fn=out->functions[id];
        std::size_t argc=0;
        if(!match_char(')')) {
            do {
                if(argc>=fn.parameter_count){set_error("FUNCTION ARGUMENT COUNT");return ExprType::Invalid;}
                const auto type=parse_expression(fn.locals[argc].symbol.type);
                if(type==ExprType::Invalid)return type;
                if(argc>=fn.parameter_count){set_error("FUNCTION ARGUMENT COUNT");return ExprType::Invalid;}
                const bool string=fn.locals[argc].symbol.is_string;
                if(!compatible(type,string?ExprType::String:ExprType::Number)) {
                    set_error("FUNCTION ARGUMENT TYPE MISMATCH");return ExprType::Invalid;
                }
                ++argc;
            } while(match_char(','));
            if(!expect_char(')'))return ExprType::Invalid;
        }
        if(argc!=fn.parameter_count){set_error("FUNCTION ARGUMENT COUNT");return ExprType::Invalid;}
        if(!emit(OpCode::CALL_USER,id,static_cast<int>(argc)))return ExprType::Invalid;
        saw_double=parent_saw;
        if(fn.return_type()==ValueType::Double)saw_double=true;
        return expression_type(fn.return_type());
    }
    bool compile_local() {
        if(scope<0){set_error("LOCAL OUTSIDE FUNCTION");return false;}
        auto& fn=out->functions[scope];
        if(fn.body_started){set_error("LOCAL AFTER STATEMENT");return false;}
        do {
            char name[kSymbolNameLength]={};
            if(!parse_identifier(name,sizeof(name))){set_error("EXPECTED LOCAL VARIABLE");return false;}
            const auto slot=resolve_symbol(name,true);
            if(slot<static_cast<int>(kMaxSymbols)){set_error("GLOBAL / LOCAL NAME COLLISION");return false;}
        } while(match_char(','));
        return true;
    }
    bool compile_global() {
        if(scope<0){set_error("GLOBAL OUTSIDE FUNCTION");return false;}
        auto& fn=out->functions[scope];
        if(fn.body_started){set_error("GLOBAL AFTER STATEMENT");return false;}
        do {
            char name[kSymbolNameLength]={};
            if(!parse_identifier(name,sizeof(name))){set_error("EXPECTED GLOBAL VARIABLE");return false;}
            if(out->find_function(name,true)>=0){set_error("FUNCTION / SCALAR NAME COLLISION");return false;}
            for(std::size_t i=0;i<fn.local_count;++i)
                if(!std::strcmp(fn.locals[i].symbol.name,name)){set_error("GLOBAL / LOCAL NAME COLLISION");return false;}
            int slot=-1;
            if(control->explicit_variables) {
                for(std::size_t i=0;i<out->symbol_count;++i)
                    if(!std::strcmp(out->symbols[i].name,name)&&(control->declared_scalars&(std::uint64_t{1}<<i)))slot=static_cast<int>(i);
                if(slot<0){set_error("UNDECLARED GLOBAL VARIABLE");return false;}
            } else slot=out->find_or_add_symbol(name);
            if(slot<0){set_error("TOO MANY VARIABLES");return false;}
            fn.global_mask|=std::uint64_t{1}<<slot;
        } while(match_char(','));
        return true;
    }
    bool compile_function_return() {
        if(scope<0){set_error("RETURN OUTSIDE FUNCTION");return false;}
        skip_spaces();if(!*p||*p==':'){set_error("FUNCTION RETURN EXPRESSION REQUIRED");return false;}
        const auto type=parse_expression(out->functions[scope].return_type());
        const auto wanted=out->functions[scope].returns_string?ExprType::String:ExprType::Number;
        if(!compatible(type,wanted)){set_error("FUNCTION RETURN TYPE MISMATCH");return false;}
        out->functions[scope].has_return=true;return emit(OpCode::RETURN_USER);
    }
    bool compile_print() {
        skip_spaces();
        if(match_char('#')) {
            if(!numeric(parse_expression())||!expect_char(','))return false;
            int count=0;
            do {
                if(++count>8){set_error("FILE FIELD LIMIT");return false;}
                if(parse_expression()==ExprType::Invalid||!emit(OpCode::SNAPSHOT_STR))return false;
            } while(match_char(','));
            return emit(OpCode::FILE_PRINT,count);
        }
        if(match_word("USING")) {
            if(parse_expression()!=ExprType::String){set_error("FORMAT MUST BE STRING");return false;}
            if(!emit(OpCode::SNAPSHOT_STR)||!expect_char(';'))return false;
            bool trailing=false;
            do {
                if(!emit(OpCode::DUP))return false;
                if(!numeric(parse_expression())){set_error("FORMAT VALUE MUST BE NUMERIC");return false;}
                if(!emit(OpCode::PRINT_FORMAT))return false;
                skip_spaces();trailing=false;
                if(*p!=';'&&*p!=',')break;
                const bool comma=*p++==',';skip_spaces();
                if(statement_end()){trailing=!comma;break;}
                if(comma&&!emit(OpCode::PRINT_SPC))return false;
            } while(true);
            return emit(OpCode::DROP)&&(trailing||emit(OpCode::PRINT_NL));
        }

        if (*p == '\0' || *p == ':') {
            return emit(OpCode::PRINT_NL);
        }

        bool trailing_semicolon = false;

        while (true) {
            ExprType type = parse_expression();
            if (type == ExprType::Invalid) return false;

            if (!emit(OpCode::PRINT)) return false;

            skip_spaces();

            if (*p == ';') {
                ++p;
                trailing_semicolon = true;
                skip_spaces();

                if (*p == '\0' || *p == ':' || peek_word("ELSE")) break;

                trailing_semicolon = false;
                continue;
            }

            if (*p == ',') {
                ++p;
                if (!emit(OpCode::PRINT_SPC)) return false;
                trailing_semicolon = false;
                continue;
            }

            break;
        }

        if (!trailing_semicolon) return emit(OpCode::PRINT_NL);
        return true;
    }

    ExprType parse_literal(DataItem& item) {
        skip_spaces();
        if(*p!='"'&&*p!='+'&&*p!='-'&&*p!='.'&&*p!='&'&&(*p<'0'||*p>'9')) {
            set_error("EXPECTED LITERAL");return ExprType::Invalid;
        }
        if(*p=='"') {
            const char* start=++p;
            while(*p&&*p!='"')++p;
            if(*p!='"'){set_error("UNTERMINATED STRING");return ExprType::Invalid;}
            const auto offset=out->intern_string(start,static_cast<std::size_t>(p-start));
            ++p;
            if(offset==0xffffu){set_error("STRING POOL FULL");return ExprType::Invalid;}
            item.reference=DataItem::kStringTag|offset;return ExprType::String;
        }
        NumericValue value;
        const char* sign=p;
        if(*p=='+'||*p=='-') {
            const bool negative=*p++=='-';skip_spaces();
            // Preserve DATA - &H... and signed whitespace without using float.
            if(sign+1!=p||(*p=='&')) {
                if(auto error=parse_numeric_literal(p,false,value)){set_error(error);return ExprType::Invalid;}
                if(negative) {
                    NumericValue neg;
                    if(auto error=evaluate_typed_unary(OpCode::NEG_NUM,value,false,neg)){set_error(error);return ExprType::Invalid;}
                    value=neg;
                }
            } else {
                p=sign;if(auto error=parse_numeric_literal(p,false,value)){set_error(error);return ExprType::Invalid;}
            }
        } else if(auto error=parse_numeric_literal(p,false,value)){set_error(error);return ExprType::Invalid;}
        const auto index=value.type==ValueType::Double?out->intern_double(value.real):
            value.type==ValueType::Integer?out->intern_integer(value.integer):out->intern_number(value.single);
        if(index<0){set_error("NUMBER POOL FULL / OUT OF MEMORY");return ExprType::Invalid;}
        item.reference=static_cast<std::uint16_t>(index)|
            (value.type==ValueType::Double?DataItem::kDoubleTag:value.type==ValueType::Integer?DataItem::kIntegerTag:0);
        return expression_type(value.type);
    }
    bool data_statement_allowed() {
        if(stored_program)return true;
        set_error("DATA/READ/RESTORE REQUIRE STORED PROGRAM");return false;
    }
    bool statement_end() {
        skip_spaces();return !*p||*p==':'||peek_word("ELSE");
    }
    bool compile_data() {
        if(!data_statement_allowed())return false;
        if(scope>=0){set_error("DATA NOT ALLOWED IN FUNCTION");return false;}
        do {
            DataItem item;
            if(parse_literal(item)==ExprType::Invalid)return false;
            if(!out->append_data(item)) {
                set_error(out->data_count==kMaxDataItems?"TOO MANY DATA ITEMS":"OUT OF MEMORY");return false;
            }
        } while(match_char(','));
        if(!statement_end()){set_error("DATA REQUIRES LITERALS");return false;}
        return true;
    }
    bool compile_read() {
        if(!data_statement_allowed())return false;
        do {
            char name[kSymbolNameLength]={};
            if(!parse_identifier(name,sizeof(name))){set_error("EXPECTED READ VARIABLE");return false;}
            skip_spaces();
            const int slot=resolve_symbol(name,false,*p=='(');
            if(slot<0){set_error("TOO MANY VARIABLES");return false;}
            int dims=0;
            if(match_char('(')) {
                if(scope>=0){set_error("ARRAYS NOT SUPPORTED IN FUNCTION");return false;}
                do {
                    if(++dims>2||!numeric(parse_expression())){set_error("BAD ARRAY INDEX");return false;}
                } while(match_char(','));
                if(!expect_char(')'))return false;
            }
            const bool string=symbol(slot).is_string;
            if(!emit(string?OpCode::READ_DATA_STR:OpCode::READ_DATA_NUM))return false;
            if(!emit(dims?OpCode::STORE_ARR:string?OpCode::STORE_STR:OpCode::STORE_NUM,slot,dims))return false;
        } while(match_char(','));
        return true;
    }
    bool compile_restore() {
        if(!data_statement_allowed())return false;
        if(!statement_end()){set_error("RESTORE TAKES NO ARGUMENT");return false;}
        return emit(OpCode::RESTORE_DATA);
    }

    bool compile_assignment() {
        char name[kSymbolNameLength] = {};
        if (!parse_identifier(name, sizeof(name))) {
            set_error("EXPECTED VARIABLE");
            return false;
        }

        skip_spaces();
        const int slot = resolve_symbol(name,false,*p=='(');
        if (slot < 0) {
            set_error("TOO MANY VARIABLES");
            return false;
        }

        skip_spaces();

        int dims = 0;
        if (*p == '(') {
            if(scope>=0){set_error("ARRAYS NOT SUPPORTED IN FUNCTION");return false;}
            ++p;

            if (parse_expression() == ExprType::Invalid) return false;
            ++dims;

            if (match_char(',')) {
                if (parse_expression() == ExprType::Invalid) return false;
                ++dims;
            }

            if (!expect_char(')')) return false;
        }

        if (!expect_char('=')) {
            set_error("EXPECTED =");
            return false;
        }

        const ExprType rhs = parse_expression(symbol(slot).type);
        if (rhs == ExprType::Invalid) return false;

        if (dims != 0) {
            const ExprType wanted =
                symbol(slot).is_string
                    ? ExprType::String
                    : ExprType::Number;
            if (!compatible(rhs,wanted)) {
                set_error("TYPE MISMATCH");
                return false;
            }
            return emit(OpCode::STORE_ARR, slot, dims);
        }

        const ExprType wanted =
            symbol(slot).is_string ? ExprType::String : ExprType::Number;

        if (!compatible(rhs,wanted)) {
            set_error("TYPE MISMATCH");
            return false;
        }

        return emit(
            wanted == ExprType::String ? OpCode::STORE_STR : OpCode::STORE_NUM,
            slot
        );
    }

    bool compile_input() {
        skip_spaces();
        if(match_char('#'))return compile_file_input(false);


        if (*p == '"') {
            if (parse_expression() != ExprType::String) return false;
            if (!emit(OpCode::PRINT)) return false;

            skip_spaces();
            if (*p == ';' || *p == ',') {
                ++p;
            } else {
                set_error("EXPECTED ; OR ,");
                return false;
            }
        } else {
            const std::uint16_t prompt = out->intern_string("? ");
            if (prompt == 0xffffu) {
                set_error("STRING POOL FULL");
                return false;
            }
            if (!emit(OpCode::PUSH_STR, 0, 0, 0.0, prompt) ||
                !emit(OpCode::PRINT)) {
                return false;
            }
        }

        char name[kSymbolNameLength] = {};
        if (!parse_identifier(name, sizeof(name))) {
            set_error("EXPECTED INPUT VARIABLE");
            return false;
        }

        const int slot = resolve_symbol(name);
        if (slot < 0) {
            set_error("TOO MANY VARIABLES");
            return false;
        }

        return emit(OpCode::CALLFN, FnId::INPUT, slot);
    }

    bool compile_dim(bool redim=false) {
        while (true) {
            char name[kSymbolNameLength] = {};
            if (!parse_identifier(name, sizeof(name))) {
                set_error("EXPECTED ARRAY NAME");
                return false;
            }

            skip_spaces();
            const bool array=*p=='(';
            if(scope>=0&&array){set_error("ARRAYS NOT SUPPORTED IN FUNCTION");return false;}
            if(redim&&!array){set_error("EXPECTED ARRAY DIMENSIONS");return false;}
            const int slot = resolve_symbol(name,true,array);
            if (slot < 0) {
                set_error("TOO MANY VARIABLES");
                return false;
            }
            if(!array) {
                if(!match_char(','))break;
                continue;
            }
            if (!expect_char('(')) return false;

            int dims = 0;
            if (!numeric(parse_expression())) {
                set_error("DIM SIZE MUST BE NUMERIC");
                return false;
            }
            ++dims;

            if (match_char(',')) {
                if (!numeric(parse_expression())) {
                    set_error("DIM SIZE MUST BE NUMERIC");
                    return false;
                }
                ++dims;
            }

            if (!expect_char(')')) return false;

            if (!emit(redim?OpCode::REDIM_ARR:OpCode::DIM_ARR, slot, dims)) return false;

            if (!match_char(',')) break;
        }

        return true;
    }

    bool compile_play() {
        if (match_word("STOP"))
            return emit(OpCode::CALLFN, FnId::PLAYSTOP, 0);
        if (match_word("PAUSE"))
            return emit(OpCode::CALLFN, FnId::PLAYPAUSE, 0);
        if (match_word("RESUME"))
            return emit(OpCode::CALLFN, FnId::PLAYRESUME, 0);
        if (match_word("WAIT"))
            return emit(OpCode::CALLFN, FnId::PLAYWAIT, 0);
        return compile_call_statement(FnId::PLAY);
    }

    bool compile_gdef() {
        if (match_word("CLEAR")) {
            return emit(OpCode::CALLFN, FnId::GDEF, 0);
        }

        // Parse the left side without consuming the GDEF assignment '=' as a
        // comparison operator. Expressions are still allowed on both sides.
        if (parse_add_sub() != ExprType::String) {
            set_error("GDEF CHARACTER MUST BE STRING");
            return false;
        }
        if (!expect_char('=')) return false;
        if (parse_expression() != ExprType::String) {
            set_error("GDEF DATA MUST BE STRING");
            return false;
        }
        return emit(OpCode::CALLFN, FnId::GDEF, 2);
    }

    bool compile_gpalette() {
        if (match_word("RESET")) {
            return emit(OpCode::CALLFN, FnId::GPALETTE, 0);
        }
        return compile_call_statement(FnId::GPALETTE);
    }

    bool compile_call_statement(int id) {
        int argc = 0;

        skip_spaces();

        if (*p == '(') {
            ++p;
            if (!match_char(')')) {
                while (true) {
                    if (parse_expression() == ExprType::Invalid) return false;
                    ++argc;
                    if (match_char(',')) continue;
                    if (!expect_char(')')) return false;
                    break;
                }
            }
        } else if (*p != '\0' && *p != ':') {
            while (true) {
                if (parse_expression() == ExprType::Invalid) return false;
                ++argc;
                if (!match_char(',')) break;
            }
        }

        return emit(OpCode::CALLFN, id, argc);
    }

    bool compile_line_graphics() {
        skip_spaces();

        bool shorthand = false;
        int argc = 0;

        if (*p == '-') {
            ++p;
            shorthand = true;

            if (!expect_char('(')) return false;
            if (parse_expression() == ExprType::Invalid) return false;
            ++argc;
            if (!expect_char(',')) return false;
            if (parse_expression() == ExprType::Invalid) return false;
            ++argc;
            if (!expect_char(')')) return false;
        } else if (*p == '(') {
            ++p;
            if (parse_expression() == ExprType::Invalid) return false;
            ++argc;
            if (!expect_char(',')) return false;
            if (parse_expression() == ExprType::Invalid) return false;
            ++argc;
            if (!expect_char(')')) return false;

            skip_spaces();
            if (*p != '-') {
                set_error("EXPECTED -");
                return false;
            }
            ++p;

            if (!expect_char('(')) return false;
            if (parse_expression() == ExprType::Invalid) return false;
            ++argc;
            if (!expect_char(',')) return false;
            if (parse_expression() == ExprType::Invalid) return false;
            ++argc;
            if (!expect_char(')')) return false;
        } else {
            for (int i = 0; i < 4; ++i) {
                if (parse_expression() == ExprType::Invalid) return false;
                ++argc;
                if (i != 3 && !expect_char(',')) return false;
            }
        }

        if (match_char(',')) {
            if (parse_expression() == ExprType::Invalid) return false;
            ++argc;
        }

        std::int32_t encoded = argc;
        if (shorthand) encoded |= (1 << 30);

        return emit(OpCode::CALLFN, FnId::GLINE, encoded);
    }

    bool compile_inline_branch() {
        skip_spaces();

        if (std::isdigit(static_cast<unsigned char>(*p))) {
            std::int32_t target = 0;
            if (!parse_line_target(target)) {
                set_error("BAD LINE TARGET");
                return false;
            }
            return emit_line_jump(OpCode::JMP, target);
        }

        return compile_statement();
    }

    bool compile_if() {
        if (!numeric(parse_expression())) {
            set_error("IF CONDITION MUST BE NUMERIC");
            return false;
        }

        if (!match_word("THEN")) {
            set_error("EXPECTED THEN");
            return false;
        }

        const std::size_t jz_pos = out->code_count;
        if (!emit(OpCode::JZ, -1)) return false;

        skip_spaces();
        if(*p=='\0' && out->source_mode==ProgramSourceMode::Structured) {
            if(control->if_depth>=16){set_error("IF NESTING TOO DEEP");return false;}
            const auto opening=control->depths();
            control->if_stack[control->if_depth++]={static_cast<int>(jz_pos),-1,false,
                opening};
            return true;
        }
        if (!compile_inline_branch()) return false;

        skip_spaces();

        if (match_word("ELSE")) {
            const std::size_t end_jump = out->code_count;
            if (!emit(OpCode::JMP, -1, 0)) return false;

            out->code[jz_pos].a =
                static_cast<std::int32_t>(out->code_count);

            if (!compile_inline_branch()) return false;

            out->code[end_jump].a =
                static_cast<std::int32_t>(out->code_count);
        } else {
            out->code[jz_pos].a =
                static_cast<std::int32_t>(out->code_count);
        }

        return true;
    }

    bool compile_on_branch() {
        if(match_word("ERROR")) {
            if(out->source_mode!=ProgramSourceMode::ClassicNumbered||!stored_program){set_error("ON ERROR REQUIRES CLASSIC PROGRAM");return false;}
            std::int32_t target=0;
            if(!match_word("GOTO")||!parse_line_target(target)){set_error("BAD ON ERROR TARGET");return false;}
            return target==0?emit(OpCode::ERROR_ON,-1):emit_line_jump(OpCode::ERROR_ON,target);
        }
        if(out->source_mode==ProgramSourceMode::Structured){set_error("LINE BRANCH NOT ALLOWED IN STRUCTURED");return false;}
        if (!numeric(parse_expression())) {
            set_error("ON SELECTOR MUST BE NUMERIC");
            return false;
        }

        OpCode code = OpCode::HALT;
        if (match_word("GOTO")) {
            code = OpCode::ON_GOTO;
        } else if (match_word("GOSUB")) {
            code = OpCode::ON_GOSUB;
        } else {
            set_error("EXPECTED GOTO OR GOSUB");
            return false;
        }

        const std::size_t on_pc = out->code_count;
        if (!emit(code, 0)) return false;

        int count = 0;
        while (true) {
            std::int32_t target = 0;
            if (!parse_line_target(target)) {
                set_error("BAD ON TARGET");
                return false;
            }

            // Following JMP entries are a compact branch table. They are
            // resolved from BASIC line numbers after the complete program is
            // compiled, but are never dispatched directly on the normal path.
            if (!emit_line_jump(OpCode::JMP, target)) return false;
            ++count;

            if (!match_char(',')) break;
        }

        if (count <= 0) {
            set_error("ON REQUIRES TARGETS");
            return false;
        }

        out->code[on_pc].a = count;
        return true;
    }

    bool compile_for() {
        if (!control || control->for_depth >= 16) {
            set_error("FOR NESTING TOO DEEP");
            return false;
        }

        char name[kSymbolNameLength] = {};
        if (!parse_identifier(name, sizeof(name))) {
            set_error("EXPECTED FOR VARIABLE");
            return false;
        }

        const int slot = resolve_symbol(name);
        if (slot < 0 || symbol(slot).is_string) {
            set_error("BAD FOR VARIABLE");
            return false;
        }

        if (!expect_char('=')) return false;

        if (!numeric(parse_expression(symbol(slot).type))) return false;
        if (!emit(OpCode::STORE_NUM, slot)) return false;

        if (!match_word("TO")) {
            set_error("EXPECTED TO");
            return false;
        }

        if (!numeric(parse_expression(symbol(slot).type))) return false;

        if (match_word("STEP")) {
            if (!numeric(parse_expression(symbol(slot).type))) return false;
        } else {
            if (!emit(OpCode::PUSH_NUM, 0, 0, 1.0)) return false;
        }

        if (!emit(OpCode::FOR_INIT, slot)) return false;

        const std::size_t check_pc = out->code_count;
        if (!emit(OpCode::FOR_CHECK, slot, -1)) return false;

        const std::size_t skip_jump = out->code_count;
        if (!emit(OpCode::JMP, -1)) return false;

        out->code[check_pc].b =
            static_cast<std::int32_t>(out->code_count);

        const auto opening=control->depths();
        control->for_stack[control->for_depth++] = {slot,skip_jump,-1,opening};

        return true;
    }

    bool compile_next() {
        if (!control || control->for_depth == 0) {
            set_error("NEXT WITHOUT FOR");
            return false;
        }

        int requested_slot = -1;
        const char* save = p;
        char name[kSymbolNameLength] = {};

        if (parse_identifier(name, sizeof(name))) {
            requested_slot = resolve_symbol(name);
        } else {
            p = save;
        }

        const auto entry =
            control->for_stack[control->for_depth - 1];

        if(out->source_mode==ProgramSourceMode::Structured&&!control->at_boundary(entry.opening,'F')) {
            set_error("CROSSED CONTROL BLOCK");return false;
        }

        if (requested_slot >= 0 && requested_slot != entry.slot) {
            set_error("NEXT VARIABLE MISMATCH");
            return false;
        }

        if (!emit(OpCode::FOR_INCR, requested_slot)) return false;

        out->code[entry.skip_jump].a =
            static_cast<std::int32_t>(out->code_count);
        patch_exits(entry.exits);

        --control->for_depth;
        return true;
    }

    bool compile_while() {
        if (!control || control->while_depth >= 16) {
            set_error("WHILE NESTING TOO DEEP");
            return false;
        }

        const std::size_t start_pc = out->code_count;

        if (!numeric(parse_expression())) return false;

        const std::size_t jz_pc = out->code_count;
        if (!emit(OpCode::JZ, -1)) return false;

        const auto opening=control->depths();
        control->while_stack[control->while_depth++] = {start_pc,jz_pc,opening};

        return true;
    }

    bool compile_wend() {
        if (!control || control->while_depth == 0) {
            set_error("WEND WITHOUT WHILE");
            return false;
        }

        const auto entry = control->while_stack[control->while_depth-1];
        if(out->source_mode==ProgramSourceMode::Structured&&!control->at_boundary(entry.opening,'W')) {
            set_error("CROSSED CONTROL BLOCK");return false;
        }
        --control->while_depth;

        if (!emit(
                OpCode::JMP,
                static_cast<std::int32_t>(entry.start_pc)
            )) {
            return false;
        }

        out->code[entry.jz_pc].a =
            static_cast<std::int32_t>(out->code_count);

        return true;
    }

    bool compile_do() {
        if(!control||control->do_depth>=16){set_error("DO NESTING TOO DEEP");return false;}
        CompileControl::DoEntry entry{out->code_count,-1,-1,control->depths()};
        if(match_word("WHILE")) {
            if(!numeric(parse_expression()))return false;
            entry.exit=static_cast<int>(out->code_count);
            if(!emit(OpCode::JZ,-1))return false;
        }
        control->do_stack[control->do_depth++]=entry;return true;
    }
    bool compile_loop() {
        if(!control||!control->do_depth){set_error("LOOP WITHOUT DO");return false;}
        const auto entry=control->do_stack[control->do_depth-1];
        if(out->source_mode==ProgramSourceMode::Structured&&!control->at_boundary(entry.opening,'D')) {
            set_error("CROSSED CONTROL BLOCK");return false;
        }
        --control->do_depth;
        if(match_word("UNTIL")) {
            if(!numeric(parse_expression()) ||
               !emit(OpCode::JZ,static_cast<int>(entry.start)))return false;
        } else if(!emit(OpCode::JMP,static_cast<int>(entry.start)))return false;
        if(entry.exit>=0)out->code[entry.exit].a=static_cast<int>(out->code_count);
        patch_exits(entry.exits);
        return true;
    }
    void patch_exits(int head) {
        while(head>=0) {
            auto& op=out->code[head];
            const int next=op.a;
            op.a=static_cast<int>(out->code_count);
            head=next;
        }
    }
    bool compile_exit() {
        if(out->source_mode!=ProgramSourceMode::Structured) {
            set_error("EXIT REQUIRES STRUCTURED MODE");return false;
        }
        int* head=nullptr;
        int discard=0;
        if(match_word("FOR")) {
            if(!control->for_depth){set_error("EXIT FOR WITHOUT FOR");return false;}
            head=&control->for_stack[control->for_depth-1].exits;
            discard=1;
        } else if(match_word("DO")) {
            if(!control->do_depth){set_error("EXIT DO WITHOUT DO");return false;}
            auto& entry=control->do_stack[control->do_depth-1];
            head=&entry.exits;
            discard=static_cast<int>(control->for_depth-entry.opening.for_depth);
        } else {set_error("EXPECTED FOR OR DO");return false;}
        const auto pc=static_cast<int>(out->code_count);
        if(!emit(OpCode::EXIT_LOOP,*head,discard,0,static_cast<std::uint16_t>(control->for_depth)))return false;
        *head=pc;
        return true;
    }
    bool block_if_boundary(bool elseif_branch,bool end) {
        if(out->source_mode!=ProgramSourceMode::Structured||!control->if_depth) {
            set_error(end?"END IF WITHOUT IF":"ELSE WITHOUT IF");return false;
        }
        auto& block=control->if_stack[control->if_depth-1];
        if(!control->at_boundary(block.opening,'I')){set_error("CROSSED CONTROL BLOCK");return false;}
        if(end) {
            if(block.pending>=0)out->code[block.pending].a=static_cast<int>(out->code_count);
            int jump=block.end;
            while(jump>=0){const int next=out->code[jump].b;out->code[jump].a=static_cast<int>(out->code_count);out->code[jump].b=0;jump=next;}
            --control->if_depth;return true;
        }
        if(block.seen_else){set_error(elseif_branch?"ELSEIF AFTER ELSE":"DUPLICATE ELSE");return false;}
        const int jump=static_cast<int>(out->code_count);
        if(!emit(OpCode::JMP,-1,block.end))return false;
        block.end=jump;
        out->code[block.pending].a=static_cast<int>(out->code_count);
        block.pending=-1;
        if(elseif_branch) {
            if(!numeric(parse_expression())||!match_word("THEN")){set_error("EXPECTED THEN");return false;}
            skip_spaces();if(*p){set_error("BLOCK ELSEIF REQUIRES EOL");return false;}
            block.pending=static_cast<int>(out->code_count);return emit(OpCode::JZ,-1);
        }
        block.seen_else=true;return true;
    }

    void patch_jumps(int head,int target) {
        while(head>=0) {
            auto& op=out->code[head];const int next=op.b;
            op.a=target;op.b=0;head=next;
        }
    }
    bool compile_select() {
        if(!match_word("CASE")){set_error("EXPECTED CASE");return false;}
        if(control->select_depth>=16){set_error("SELECT NESTING TOO DEEP");return false;}
        const auto type=parse_expression();
        if(type==ExprType::Invalid)return false;
        const auto opening=control->depths();
        control->select_stack[control->select_depth++]={type,-1,-1,false,false,opening};
        return true;
    }
    bool push_literal(DataItem item,ExprType type) {
        if(type==ExprType::String)return emit(OpCode::PUSH_STR,0,0,0,item.index());
        return emit_typed_constant(item.type()==2?NumericValue::db(out->double_pool[item.index()]):
            item.type()==3?NumericValue::in(out->integer_pool[item.index()]):NumericValue::sn(out->number_pool[item.index()]));
    }
    bool compile_case() {
        if(!control->select_depth){set_error("CASE WITHOUT SELECT");return false;}
        auto& block=control->select_stack[control->select_depth-1];
        if(!control->at_boundary(block.opening,'S')){set_error("CROSSED CONTROL BLOCK");return false;}
        const bool otherwise=match_word("ELSE");
        if(block.seen_else){set_error(otherwise?"DUPLICATE CASE ELSE":"CASE AFTER CASE ELSE");return false;}
        if(block.seen_case) {
            const int end=static_cast<int>(out->code_count);
            if(!emit(OpCode::JMP,-1,block.end))return false;
            block.end=end;
            out->code[block.pending].a=static_cast<int>(out->code_count);
            block.pending=-1;
        }
        block.seen_case=true;
        if(otherwise) {
            if(!statement_end()){set_error("BAD CASE SYNTAX");return false;}
            block.seen_else=true;
            return emit(OpCode::DROP);
        }
        int matches=-1, final_low_fail=-1, final_high_fail=-1;
        do {
            DataItem low,high;
            const auto type=parse_literal(low);
            if(type==ExprType::Invalid)return false;
            if(!compatible(type,block.type)){set_error("CASE TYPE MISMATCH");return false;}
            const bool range=match_word("TO");
            if(range) {
                if(!numeric(type)){set_error("STRING CASE RANGE NOT ALLOWED");return false;}
                if(!numeric(parse_literal(high))){set_error("CASE TYPE MISMATCH");return false;}
            }
            if(!emit(OpCode::DUP)||!push_literal(low,type)||
               !(numeric(type)?emit_numeric(range?OpCode::CGE_NUM:OpCode::CEQ_NUM,block.type,type):emit(OpCode::CEQ)))return false;
            const int low_fail=static_cast<int>(out->code_count);
            if(!emit(OpCode::JZ,-1))return false;
            int high_fail=-1;
            if(range) {
                if(!emit(OpCode::DUP)||!push_literal(high,type)||!emit_numeric(OpCode::CLE_NUM,block.type,type))return false;
                high_fail=static_cast<int>(out->code_count);
                if(!emit(OpCode::JZ,-1))return false;
            }
            const int match=static_cast<int>(out->code_count);
            if(!emit(OpCode::JMP,-1,matches))return false;
            matches=match;
            if(match_char(',')) {
                out->code[low_fail].a=static_cast<int>(out->code_count);
                if(high_fail>=0)out->code[high_fail].a=static_cast<int>(out->code_count);
            } else {
                final_low_fail=low_fail;final_high_fail=high_fail;
                break;
            }
        } while(true);
        if(!statement_end()){set_error("CASE REQUIRES LITERALS");return false;}
        // Both range failures skip the match chain and retain the selector.
        const int no_match=static_cast<int>(out->code_count);
        if(!emit(OpCode::JMP,-1))return false;
        out->code[final_low_fail].a=no_match;
        if(final_high_fail>=0)out->code[final_high_fail].a=no_match;
        block.pending=no_match;
        patch_jumps(matches,static_cast<int>(out->code_count));
        return emit(OpCode::DROP);
    }
    bool end_select() {
        if(!control->select_depth){set_error("END SELECT WITHOUT SELECT");return false;}
        auto& block=control->select_stack[control->select_depth-1];
        if(!control->at_boundary(block.opening,'S')){set_error("CROSSED CONTROL BLOCK");return false;}
        if(!block.seen_case){set_error("SELECT WITHOUT CASE");return false;}
        if(!block.seen_else) {
            const int end=static_cast<int>(out->code_count);
            if(!emit(OpCode::JMP,-1,block.end))return false;
            block.end=end;
            out->code[block.pending].a=static_cast<int>(out->code_count);
            if(!emit(OpCode::DROP))return false;
        }
        patch_jumps(block.end,static_cast<int>(out->code_count));
        --control->select_depth;
        return true;
    }

    bool compile_file_input(bool line_input) {
        if(!numeric(parse_expression())||!expect_char(','))return false;
        bool first=true;unsigned count=0;
        do {
            if(++count>8){set_error("FILE FIELD LIMIT");return false;}
            char name[kSymbolNameLength]={};
            if(!parse_identifier(name,sizeof(name))){set_error("EXPECTED INPUT VARIABLE");return false;}
            const int slot=resolve_symbol(name);
            if(slot<0)return false;
            const auto type=symbol(slot).type;
            if(line_input&&type!=ValueType::String){set_error("LINE INPUT REQUIRES STRING");return false;}
            skip_spaces();const bool last=*p!=',';
            Op op;op.code=line_input?OpCode::FILE_LINE_INPUT:OpCode::FILE_INPUT;
            op.a=static_cast<int>(type);op.flags=(first?1:0)|(last?2:0);
            if(!out->emit(op)){set_error("PROGRAM TOO COMPLEX");return false;}
            if(!emit(type==ValueType::String?OpCode::STORE_STR:OpCode::STORE_NUM,slot))return false;
            first=false;
            if(line_input)break;
        } while(match_char(','));
        return emit(OpCode::DROP);
    }
    bool compile_open() {
        if(parse_expression()!=ExprType::String){set_error("FILENAME MUST BE STRING");return false;}
        if(!match_word("FOR")){set_error("EXPECTED FOR");return false;}
        int mode=match_word("INPUT")?1:match_word("OUTPUT")?2:match_word("APPEND")?3:0;
        if(!mode){set_error("BAD FILE MODE");return false;}
        if(!match_word("AS")||!expect_char('#')||!numeric(parse_expression())){set_error("EXPECTED AS #NUMBER");return false;}
        return emit(OpCode::FILE_OPEN,mode);
    }
    bool compile_close() {
        if(statement_end())return emit(OpCode::FILE_CLOSE);
        if(!expect_char('#')||!numeric(parse_expression()))return false;
        return emit(OpCode::FILE_CLOSE,1);
    }

    bool compile_const() {
        if(!stored_program){set_error("CONST REQUIRES STORED PROGRAM");return false;}
        char name[kSymbolNameLength]={};
        if(!parse_identifier(name,sizeof(name))||!expect_char('='))return false;
        if(constant(name)){set_error("DUPLICATE CONST");return false;}
        if(out->find_function(name,true)>=0){set_error("FUNCTION / CONST NAME COLLISION");return false;}
        for(std::size_t i=0;i<out->symbol_count;++i)
            if(!std::strcmp(out->symbols[i].name,name)){set_error("CONST / VARIABLE NAME COLLISION");return false;}
        if(scope>=0)for(std::size_t i=0;i<out->functions[scope].local_count;++i)
            if(!std::strcmp(out->functions[scope].locals[i].symbol.name,name)){set_error("CONST / LOCAL NAME COLLISION");return false;}
        const auto first=out->code_count;
        const auto type=type_from_name(name);
        const auto expression=parse_expression(type);
        if(expression==ExprType::Invalid)return false;
        if((expression==ExprType::String)!=(type==ValueType::String)){set_error("CONST TYPE MISMATCH");return false;}
        struct Item {NumericValue number{};std::uint16_t text=0;bool string=false;};
        Item stack[32];std::size_t depth=0;
        for(std::size_t i=first;i<out->code_count;++i) {
            const auto& op=out->code[i];Item result;
            const char* error=nullptr;
            if(op.code==OpCode::PUSH_NUM)result.number=NumericValue::sn(out->number_pool[op.a]);
            else if(op.code==OpCode::PUSH_TYPED)result.number=op.flags==1?NumericValue::db(out->double_pool[op.a]):NumericValue::in(out->integer_pool[op.a]);
            else if(op.code==OpCode::PUSH_STR){result.string=true;result.text=op.s;}
            else if(op.code==OpCode::NEG_NUM||op.code==OpCode::NOT_NUM||op.code==OpCode::NUMERIC_UNARY) {
                if(!depth||stack[depth-1].string){set_error("CONST TYPE MISMATCH");return false;}
                const auto value=stack[--depth];
                error=evaluate_typed_unary(op.code==OpCode::NUMERIC_UNARY?static_cast<OpCode>(op.a):op.code,value.number,op.flags!=0,result.number);
            } else if(numeric_binary_opcode(op.code)||op.code==OpCode::NUMERIC_BINARY||op.code==OpCode::ADD) {
                if(depth<2){set_error("BAD CONST EXPRESSION");return false;}
                const auto rhs=stack[--depth],lhs=stack[--depth];
                if(op.code==OpCode::ADD&&lhs.string&&rhs.string) {
                    char text[128];
                    const auto lhs_length=std::strlen(out->string_pool+lhs.text);
                    const auto rhs_length=std::strlen(out->string_pool+rhs.text);
                    if(lhs_length>=sizeof(text)||rhs_length>=sizeof(text)-lhs_length){set_error("CONST STRING TOO LONG");return false;}
                    std::memcpy(text,out->string_pool+lhs.text,lhs_length);
                    std::memcpy(text+lhs_length,out->string_pool+rhs.text,rhs_length+1);
                    result.string=true;result.text=out->intern_string(text);
                    if(result.text==0xffffu){set_error("STRING POOL FULL");return false;}
                } else {
                    if(lhs.string||rhs.string){set_error("CONST TYPE MISMATCH");return false;}
                    error=evaluate_typed_binary(op.code==OpCode::NUMERIC_BINARY?static_cast<OpCode>(op.a):op.code,lhs.number,rhs.number,op.flags!=0,result.number);
                }
            } else if(op.code==OpCode::CALLFN||op.code==OpCode::CALL_TYPED) {
                if(!typed_math_function(op.a)&&op.a!=FnId::CDBL&&op.a!=FnId::CSNG&&op.a!=FnId::CINT){set_error("CONST REQUIRES CONSTANT EXPRESSION");return false;}
                if(op.b<0||op.b>8||depth<std::size_t(op.b)){set_error("BAD CONST EXPRESSION");return false;}
                NumericValue args[8];
                for(int j=op.b-1;j>=0;--j){auto value=stack[--depth];if(value.string){set_error("CONST TYPE MISMATCH");return false;}args[j]=value.number;}
                if(op.a==FnId::CDBL||op.a==FnId::CSNG||op.a==FnId::CINT) {
                    if(op.b!=1){set_error("ARGUMENT COUNT");return false;}
                    error=convert_numeric(args[0],op.a==FnId::CDBL?ValueType::Double:op.a==FnId::CINT?ValueType::Integer:ValueType::Single,result.number);
                } else error=evaluate_typed_math(op.a,args,op.b,op.flags!=0,result.number);
            } else {set_error("CONST REQUIRES CONSTANT EXPRESSION");return false;}
            if(error){set_error(error);return false;}
            if(depth>=32){set_error("CONST EXPRESSION TOO COMPLEX");return false;}
            stack[depth++]=result;
        }
        if(depth!=1){set_error("BAD CONST EXPRESSION");return false;}
        CompileControl::Constant c;std::strcpy(c.name,name);c.scope=scope;c.string=stack[0].string;c.text=stack[0].text;
        if(!c.string)if(auto error=convert_numeric(stack[0].number,type,c.number)){set_error(error);return false;}
        if(control->constant_count==kMaxSymbols){set_error("TOO MANY CONSTANTS");return false;}
        void* memory=std::realloc(control->constants,(control->constant_count+1)*sizeof(c));
        if(!memory){set_error("OUT OF MEMORY");return false;}
        control->constants=static_cast<CompileControl::Constant*>(memory);
        control->constants[control->constant_count++]=c;out->code_count=first;
        return true;
    }

    bool compile_try_boundary(int kind) {
        if(!statement_end()){set_error("BAD TRY SYNTAX");return false;}
        if(kind==0) {
            if(control->try_depth==16){set_error("TRY NESTING TOO DEEP");return false;}
            CompileControl::TryEntry entry;entry.start=static_cast<int>(out->code_count);entry.opening=control->depths();
            if(!emit(OpCode::ERROR_TRY,-1,-1))return false;
            control->try_stack[control->try_depth++]=entry;return true;
        }
        if(!control->try_depth){set_error("TRY BOUNDARY WITHOUT TRY");return false;}
        auto& entry=control->try_stack[control->try_depth-1];
        if(!control->at_boundary(entry.opening,'T')){set_error("CROSSED CONTROL BLOCK");return false;}
        if(kind==1) {
            if(entry.caught){set_error("DUPLICATE CATCH");return false;}
            entry.caught=true;entry.normal=static_cast<int>(out->code_count);
            if(!emit(OpCode::ERROR_CATCH,-1))return false;
            out->code[entry.start].a=static_cast<int>(out->code_count);return true;
        }
        if(!entry.caught){set_error("TRY WITHOUT CATCH");return false;}
        out->code[entry.start].b=static_cast<int>(out->code_count);
        out->code[entry.normal].a=static_cast<int>(out->code_count);
        --control->try_depth;return emit(OpCode::ERROR_END_TRY);
    }
    bool compile_statement() {
        // Only programs using Classic error traps pay for statement boundaries.
        // Nested IF THEN statements get independent retry/next locations.
        const auto mark=out->code_count;
        if(control->error_tracking&&!emit(OpCode::ERROR_MARK,-1))return false;
        if(!compile_statement_body())return false;
        if(control->error_tracking)out->code[mark].a=static_cast<int>(out->code_count);
        return true;
    }
    bool compile_statement_body() {
        skip_spaces();

        if (*p == '\0') return true;

        if (*p == '\'') {
            p += std::strlen(p);
            return true;
        }

        const char* save = p;
        const char initial = upper(*p);

        if (initial == 'R' && match_word("REM")) {
            p += std::strlen(p);
            return true;
        }

        if(initial=='O'&&match_word("OPTION")) {
            if(!stored_program||scope>=0||control->statement_seen){set_error("OPTION EXPLICIT MUST BE FIRST");return false;}
            if(!match_word("EXPLICIT")){set_error("EXPECTED EXPLICIT");return false;}
            control->explicit_variables=true;return true;
        }
        control->statement_seen=true;
        if(initial=='C'&&match_word("CONST"))return compile_const();
        if(out->source_mode==ProgramSourceMode::Structured && match_word("GLOBAL"))return compile_global();
        if(out->source_mode==ProgramSourceMode::Structured && match_word("LOCAL"))return compile_local();
        if(scope>=0)out->functions[scope].body_started=true;
        if(upper(*p)=='F'&&peek_word("FUNCTION")) {set_error("FUNCTION REQUIRES STRUCTURED MODE");return false;}
        if(out->source_mode==ProgramSourceMode::Structured) {
            if(control->select_depth&&!control->select_stack[control->select_depth-1].seen_case&&
               !peek_word("CASE")) {
                const char* boundary=p;
                const bool close=match_word("END")&&match_word("SELECT");p=boundary;
                if(!close){set_error("EXPECTED CASE");return false;}
            }
            if(initial=='T'&&match_word("TRY"))return compile_try_boundary(0);
            if(initial=='C'&&match_word("CATCH"))return compile_try_boundary(1);
            if(initial=='F'&&match_word("FINALLY")){set_error("FINALLY NOT SUPPORTED");return false;}
            if(initial=='S'&&match_word("SELECT"))return compile_select();
            if(initial=='C'&&match_word("CASE"))return compile_case();
            if(match_word("ELSEIF"))return block_if_boundary(true,false);
            if(match_word("ELSE"))return block_if_boundary(false,false);
            const char* saved=p;
            if(match_word("END")&&match_word("IF"))return block_if_boundary(false,true);
            p=saved;
            if(match_word("END")&&match_word("SELECT"))return end_select();
            p=saved;
            if(match_word("END")&&match_word("TRY"))return compile_try_boundary(2);
            p=saved;
        }
        if(initial=='O'&&match_word("OPEN"))return compile_open();
        if(initial=='C'&&match_word("CLOSE"))return compile_close();
        if(initial=='L') {
            const char* line_start=p;
            if(match_word("LINE")&&match_word("INPUT")) {
                if(!expect_char('#'))return false;
                return compile_file_input(true);
            }
            p=line_start;
        }
        if (initial == 'P' && match_word("PRINT")) return compile_print();
        if (initial == 'I' && match_word("INPUT")) return compile_input();
        if (initial == 'L' && match_word("LET")) return compile_assignment();
        if (initial == 'I' && match_word("IF")) return compile_if();
        if (initial == 'F' && match_word("FOR")) return compile_for();
        if (initial == 'N' && match_word("NEXT")) return compile_next();
        if (initial == 'W' && match_word("WHILE")) return compile_while();
        if (initial == 'W' && match_word("WEND")) return compile_wend();
        if (initial == 'D' && match_word("DO")) return compile_do();
        if (initial == 'L' && match_word("LOOP")) return compile_loop();
        if (initial == 'E' && out->source_mode==ProgramSourceMode::Structured&&match_word("EXIT")) return compile_exit();
        if (initial == 'R' && match_word("REDIM")) return compile_dim(true);
        if (initial == 'E' && match_word("ERASE")) {
            if(scope>=0){set_error("ARRAYS NOT SUPPORTED IN FUNCTION");return false;}
            do {
                char name[kSymbolNameLength]={};
                if(!parse_identifier(name,sizeof(name))){set_error("EXPECTED ARRAY NAME");return false;}
                const int slot=resolve_symbol(name,false,true);
                if(slot<0||!emit(OpCode::ERASE_ARR,slot))return false;
            } while(match_char(','));
            return true;
        }
        if (initial == 'D' && match_word("DIM")) return compile_dim();
        if (initial == 'D' && match_word("DATA")) return compile_data();
        if (initial == 'R' && match_word("READ")) return compile_read();
        if (initial == 'R' && match_word("RESTORE")) return compile_restore();
        if (initial == 'O' && match_word("ON")) return compile_on_branch();

        if (initial == 'G' && match_word("GOTO")) {
            std::int32_t target = 0;
            if (!parse_line_target(target)) {
                set_error("BAD GOTO TARGET");
                return false;
            }
            return emit_line_jump(OpCode::JMP, target);
        }

        if (initial == 'G' && match_word("GOSUB")) {
            std::int32_t target = 0;
            if (!parse_line_target(target)) {
                set_error("BAD GOSUB TARGET");
                return false;
            }
            return emit_line_jump(OpCode::GOSUB, target);
        }

        if(initial=='R'&&match_word("RETURN")) {
            if(out->source_mode==ProgramSourceMode::Structured)return compile_function_return();
            return emit(OpCode::RETSUB);
        }

        if(initial=='R'&&match_word("RESUME")) {
            if(out->source_mode!=ProgramSourceMode::ClassicNumbered||!stored_program){set_error("RESUME REQUIRES CLASSIC PROGRAM");return false;}
            if(match_word("NEXT"))return emit(OpCode::ERROR_RESUME,-1,0,0,1);
            if(statement_end())return emit(OpCode::ERROR_RESUME,-1);
            std::int32_t target=0;if(!parse_line_target(target)||target<=0){set_error("BAD RESUME TARGET");return false;}
            return emit_line_jump(OpCode::ERROR_RESUME,target);
        }
        if(initial=='S'&&match_word("SCREENMODE")) {
            if(match_word("LEGACY"))return emit(OpCode::SCREENMODE,0);
            if(match_word("TEXT16"))return emit(OpCode::SCREENMODE,1);
            set_error("EXPECTED LEGACY OR TEXT16");return false;
        }
        if (initial == 'S' && match_word("SCREEN")) return compile_call_statement(FnId::SCREEN);
        if (initial == 'C' && match_word("CLS")) return compile_call_statement(FnId::GCLS);
        if (initial == 'C' && match_word("COLORHSV")) return compile_call_statement(FnId::GCOLORHSV);
        if (initial == 'C' && match_word("COLOR")) return compile_call_statement(FnId::GCOLOR);
        if (initial == 'P' && match_word("PSET")) return compile_call_statement(FnId::GPSET);
        if (initial == 'L' && match_word("LINE")) return compile_line_graphics();
        if (initial == 'C' && match_word("CIRCLE")) return compile_call_statement(FnId::GCIRCLE);
        if (initial == 'B' && match_word("BOX")) return compile_call_statement(FnId::GBOX);
        if (initial == 'P' && match_word("PAINT")) return compile_call_statement(FnId::GPAINT);
        if (initial == 'F' && match_word("FLUSH")) return compile_call_statement(FnId::GFLUSH);
        if (initial == 'S' && match_word("SLEEP")) return compile_call_statement(FnId::GSLEEP);
        if (initial == 'P' && match_word("PAUSE")) return compile_call_statement(FnId::PAUSE);
        if (initial == 'B' && match_word("BEEP")) return compile_call_statement(FnId::BEEP);
        if (initial == 'P' && match_word("PLAY")) return compile_play();
        if (initial == 'W' && match_word("WAVPLAY")) return compile_call_statement(FnId::WAVPLAY);
        if (initial == 'W' && match_word("WAVSTOP")) return emit(OpCode::CALLFN, FnId::WAVSTOP, 0);
        if (initial == 'W' && match_word("WAVPAUSE")) return emit(OpCode::CALLFN, FnId::WAVPAUSE, 0);
        if (initial == 'W' && match_word("WAVRESUME")) return emit(OpCode::CALLFN, FnId::WAVRESUME, 0);
        if (initial == 'I' && match_word("I2C")) {
            if (!match_word("SCAN")) {
                set_error("EXPECTED SCAN");
                return false;
            }
            return emit(OpCode::CALLFN, FnId::I2CSCAN, 0);
        }
        if (initial == 'I' && match_word("I2CWRITE")) return compile_call_statement(FnId::I2CWRITE);
        if (initial == 'L' && match_word("LOCATE")) return compile_call_statement(FnId::LOCATE);
        if (initial == 'G' && match_word("GLOCATE")) return compile_call_statement(FnId::GLOCATE);
        if (initial == 'G' && match_word("GPRINT")) return compile_call_statement(FnId::GPRINT);
        if (initial == 'G' && match_word("GDEF")) return compile_gdef();
        if (initial == 'G' && match_word("GPALETTE")) return compile_gpalette();
        if (initial == 'R' && match_word("RANDOMIZE")) return compile_call_statement(FnId::RANDOMIZE);
        if (initial == 'L' && match_word("LOADIMAGE")) return compile_call_statement(FnId::GLOAD);
        // Both image-save spellings already normalize to the same GSAVE IL.
        if (initial == 'S' && match_word("SAVEIMAGE")) return compile_call_statement(FnId::GSAVE);

        {
            const char* save_pos = p;
            if (match_word("SAVE")) {
                if (match_word("IMAGE")) {
                    return compile_call_statement(FnId::GSAVE);
                }
                p = save_pos;
            }
        }

        if ((initial=='E'&&match_word("END")) || (initial=='S'&&match_word("STOP"))) {
            return emit(OpCode::HALT);
        }

        p = save;
        return compile_assignment();
    }

    bool compile_line() {
        while (true) {
            if (!compile_statement()) return false;

            skip_spaces();

            if (*p == '\0') return true;

            if (*p == ':') {
                ++p;
                continue;
            }

            set_error("UNEXPECTED TEXT");
            return false;
        }
    }
};

CompileResult fail_result(std::int32_t line, const char* message) {
    CompileResult result;
    result.ok = false;
    result.line = line;
    std::snprintf(result.message, sizeof(result.message), "%s", message);
    return result;
}

} // namespace

CompileResult BasicCompiler::compile(
    const ProgramStore& source,
    CompiledProgram& output
) {
    return compile_source(&source, nullptr, output);
}

CompileResult BasicCompiler::compile_direct(const char* line, CompiledProgram& output) {
    // Direct mode keeps the RAM-compatible 191-character boundary.
    char input[kMaxProgramLineLength] = {};
    if (!line || std::strlen(line) >= sizeof(input)) {
        output.reset();
        return fail_result(0, "DIRECT LINE TOO LONG");
    }
    std::strcpy(input, line);
    return compile_source(nullptr, input, output);
}

CompileResult BasicCompiler::compile_source(
    const ProgramStore* source, const char* direct_line, CompiledProgram& output
) {
    output.reset();
    struct OutputGuard {
        CompiledProgram& program;bool complete=false;
        ~OutputGuard(){if(!complete)program.reset();}
    } guard{output};

    if (source && !source->ready()) return fail_result(0, source->error());
    const std::size_t count = source ? source->size() : 1;
    if (count > kMaxSdProgramLines) {
        return fail_result(0, "TOO MANY PROGRAM LINES");
    }
    output.source_mode=source?source->source_mode():ProgramSourceMode::ClassicNumbered;
    const bool structured=output.source_mode==ProgramSourceMode::Structured;
    auto failure=[&](std::int32_t location,const char* message) {
        auto result=fail_result(structured?0:location,message);
        result.source_mode=output.source_mode;result.row=structured?location:0;return result;
    };
    if(structured ? !output.reserve_source_rows(count) : !output.reserve_lines(count))
        return failure(0,"OUT OF MEMORY");

    CompileControl control;
    if(!structured&&source) {
        for(std::size_t i=0;i<count&&!control.error_tracking;++i) {
            std::int32_t number=0;const char* body=nullptr;std::size_t length=0;
            if(!source->read_line_text(i,number,body,length))return failure(number,source->error());
            // Conservative lexical probe. Literals/comments may enable harmless
            // markers, but ordinary ASCII programs retain their original IL.
            for(const char* p=body;*p;++p) {
                Parser probe;probe.p=p;
                if(probe.match_word("ON")&&probe.match_word("ERROR")){control.error_tracking=true;break;}
            }
        }
    }
    int active_function=-1;
    // Pass 1: collect every signature before resolving any expression call.
    if(structured) {
        for(std::size_t i=0;i<count;++i) {
            std::int32_t id=0;const char* body=nullptr;std::size_t length=0;
            if(!source->read_line_text(i,id,body,length))return failure(static_cast<int>(i+1),source->error());
            Parser signature;signature.p=body;signature.out=&output;
            if(signature.match_word("FUNCTION")) {
                if(active_function>=0)return failure(static_cast<int>(i+1),"NESTED FUNCTION");
                char name[kSymbolNameLength]={};
                if(!signature.parse_identifier(name,sizeof(name))||!signature.expect_char('('))
                    return failure(static_cast<int>(i+1),"BAD FUNCTION SIGNATURE");
                char stem[kSymbolNameLength];std::strcpy(stem,name);
                const auto n=std::strlen(stem);if(n&&(stem[n-1]=='$'||stem[n-1]=='#'||stem[n-1]=='%'))stem[n-1]=0;
                char string_builtin[kSymbolNameLength+1];std::snprintf(string_builtin,sizeof(string_builtin),"%s$",stem);
                const auto reserved_builtin=[](int id){return id>=0&&id!=FnId::ERR&&id!=FnId::ERL;};
                // ERR/ERL were legal user-function names before v0.96.
                // Explicit calls to those existing functions retain precedence.
                if(reserved_builtin(function_id(name)) || reserved_builtin(function_id(stem)) || reserved_builtin(function_id(string_builtin)))
                    return failure(static_cast<int>(i+1),"BUILT-IN FUNCTION COLLISION");
                if(output.find_function(name,true)>=0)
                    return failure(static_cast<int>(i+1),"DUPLICATE FUNCTION");
                active_function=output.add_function(name);
                if(active_function<0)return failure(static_cast<int>(i+1),"FUNCTION LIMIT / OUT OF MEMORY");
                auto& fn=output.functions[active_function];fn.source_row=static_cast<int>(i+1);
                if(!signature.match_char(')')) {
                    do {
                        char param[kSymbolNameLength]={};
                        if(fn.parameter_count>=kMaxFunctionParameters ||
                           !signature.parse_identifier(param,sizeof(param)))
                            return failure(static_cast<int>(i+1),"FUNCTION PARAMETER LIMIT / BAD PARAMETER");
                        for(std::size_t j=0;j<fn.local_count;++j)
                            if(!std::strcmp(fn.locals[j].symbol.name,param))
                                return failure(static_cast<int>(i+1),"DUPLICATE PARAMETER");
                        if(output.add_local(active_function,param)<0)
                            return failure(static_cast<int>(i+1),"OUT OF MEMORY");
                        ++fn.parameter_count;
                    } while(signature.match_char(','));
                    if(!signature.expect_char(')'))return failure(static_cast<int>(i+1),"BAD FUNCTION SIGNATURE");
                }
                signature.skip_spaces();if(*signature.p)return failure(static_cast<int>(i+1),"BAD FUNCTION SIGNATURE");
            } else if(signature.match_word("END")&&signature.match_word("FUNCTION")) {
                if(active_function<0)return failure(static_cast<int>(i+1),"END FUNCTION WITHOUT FUNCTION");
                signature.skip_spaces();if(*signature.p)return failure(static_cast<int>(i+1),"UNEXPECTED TEXT");
                output.functions[active_function].end_row=static_cast<int>(i+1);active_function=-1;
            }
        }
        if(active_function>=0)return failure(output.functions[active_function].source_row,"FUNCTION WITHOUT END FUNCTION");
    }

    for (std::size_t i = 0; i < count; ++i) {
        std::int32_t stored_number = 0;
        const char* stored_text = nullptr;
        std::size_t stored_length = 0;
        if (source && !source->read_line_text(
                i, stored_number, stored_text, stored_length))
            return fail_result(0, source->error());
        const auto number = structured ? static_cast<std::int32_t>(i+1) : source ? stored_number : 10;
        const char* text = source ? stored_text : direct_line;

        if(structured)output.source_rows[output.source_row_count++]={number,static_cast<std::int32_t>(output.code_count),active_function};
        else {
        output.line_at(output.line_count).line = number;
        output.line_at(output.line_count).pc =
            static_cast<std::int32_t>(output.code_count);
        ++output.line_count;
        }

        Parser parser;
        parser.p = text;
        parser.out = &output;
        parser.control = &control;
        parser.line = number;
        parser.scope=active_function;
        parser.stored_program=source!=nullptr;
        if(structured) {
            for(std::size_t f=0;f<output.function_count;++f) {
                auto& fn=output.functions[f];
                if(fn.source_row!=number)continue;
                if(active_function>=0||control.for_depth||control.while_depth||control.do_depth||control.if_depth||control.select_depth||control.try_depth)
                    return failure(number,"FUNCTION MUST BE TOP LEVEL");
                active_function=static_cast<int>(f);
                Op skip;skip.code=OpCode::JMP;skip.a=-1;
                if(!output.emit(skip))return failure(number,"PROGRAM TOO COMPLEX");
                fn.entry_pc=static_cast<std::int32_t>(output.code_count);
                output.source_rows[output.source_row_count-1].function_id=active_function;
                break;
            }
            if(active_function>=0) {
                auto& fn=output.functions[active_function];
                if(number==fn.source_row)continue;
                if(number==fn.end_row) {
                    if(control.for_depth||control.while_depth||control.do_depth||control.if_depth||control.select_depth||control.try_depth)
                        return failure(number,"UNTERMINATED BLOCK IN FUNCTION");
                    if(!fn.has_return)return failure(number,"FUNCTION RETURN MISSING");
                    Op fallthrough;fallthrough.code=OpCode::FUNCTION_FALLTHROUGH;
                    if(!output.emit(fallthrough))return failure(number,"PROGRAM TOO COMPLEX");
                    fn.end_pc=static_cast<std::int32_t>(output.code_count);
                    output.code[fn.entry_pc-1].a=fn.end_pc;
                    active_function=-1;continue;
                }
                parser.scope=active_function;
            }
        }

        if (!parser.compile_line()) {
            return failure(
                number,
                parser.error[0] ? parser.error : "SYNTAX ERROR"
            );
        }
    }

    if(control.try_depth!=0)return failure(static_cast<std::int32_t>(count),"TRY WITHOUT END TRY");
    if(control.select_depth!=0)return failure(static_cast<std::int32_t>(count),"SELECT WITHOUT END SELECT");
    if(control.if_depth!=0)return failure(static_cast<std::int32_t>(count),"IF WITHOUT END IF");
    if (control.for_depth != 0) {
        return failure(structured?static_cast<int>(count):0, "FOR WITHOUT NEXT");
    }
    if (control.while_depth != 0) {
        return failure(structured?static_cast<int>(count):0, "WHILE WITHOUT WEND");
    }
    if (control.do_depth != 0) {
        return failure(structured?static_cast<int>(count):0, "DO WITHOUT LOOP");
    }

    if (output.code_count == 0 ||
        output.code[output.code_count - 1].code != OpCode::HALT) {
        Op halt;
        halt.code = OpCode::HALT;
        if (!output.emit(halt)) {
            return fail_result(0, "PROGRAM TOO COMPLEX");
        }
    }

    for (std::size_t i = 0; i < output.code_count; ++i) {
        Op& op = output.code[i];

        if ((op.code != OpCode::JMP && op.code != OpCode::GOSUB && op.code != OpCode::ERROR_ON && op.code != OpCode::ERROR_RESUME) ||
            op.b != 1) {
            continue;
        }

        const int pc = output.find_pc_for_line(op.a);
        if (pc < 0) {
            return fail_result(op.a, "BAD JUMP TARGET");
        }

        op.a = pc;
        op.b = 0;
    }

#ifdef RMB_OPTIMIZER_TEST
    if(!optimizer_test_disabled)
#endif
    optimize_program(output);
    if(!output.compact_data())return failure(0,"OUT OF MEMORY");
    if(output.function_count&&!validate_compiled_program(output))
        return fail_result(0,"INVALID COMPILED PROGRAM");

    CompileResult result;
    result.ok = true;
    guard.complete=true;
    return result;
}

} // namespace rmb
