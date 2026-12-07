#pragma once

#include "il.hpp"
#include "local_numeric_fusion.hpp"
#include "typed_numeric.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace rmb {
enum class ExecutionEngine : std::uint8_t { VM, Native };
struct EngineReport {
    ExecutionEngine actual = ExecutionEngine::VM;
    const char* fallback = nullptr;
    std::uint32_t code_bytes = 0, compiled_ops = 0;
    std::uint64_t native_ops = 0, helper_ops = 0, vm_ops = 0;
    bool partial = false, reclaimed = false;
    std::uint64_t compile_us = 0, execute_us = 0;
};

namespace native {
// Fixed ARM ABI; no raw pointer or generated code is serialized in the IL cache.
struct Frame {
    std::uint32_t top, integers, arrays, begin, end, budget, runtime;
    std::uint32_t singles, locals, helper, context;
    std::uint32_t helper_ops, next_pc, integer_locals, offsets, code_base;
};
static_assert(sizeof(Frame)==64 && offsetof(Frame,helper)==36 &&
              offsetof(Frame,helper_ops)==44 && offsetof(Frame,code_base)==60);

enum class Exit : std::uint32_t { Dispatch, Runtime, Guard };

// Compile integer/Single kernels and calls to the shared typed evaluator.
// Cold services (DIM, FOR, FUNCTION, strings, handlers, source marks) enter
// the same runtime used by the VM. Guard failures also use that runtime once,
// with the original operands intact, preserving the canonical error behavior.
class Code {
public:
    static constexpr std::size_t max_bytes = 64u*1024u;
    static constexpr std::uint32_t missing = 0xffffffffu;
    Code() = default;
    Code(const Code&) = delete;
    Code& operator=(const Code&) = delete;
    ~Code() { clear(); }
    void clear() {
        std::free(words_);std::free(offsets_);
        words_=nullptr;offsets_=nullptr;bytes_=count_=compiled_=0;partial_=false;
    }
    std::size_t bytes() const { return bytes_; }
    const std::uint16_t* words() const { return words_; }
    std::uint32_t offset(std::size_t pc) const { return pc<count_?offsets_[pc]:missing; }
    bool has(std::int32_t pc) const { return pc>=0 && offset(std::size_t(pc))!=missing; }
    std::size_t compiled_ops() const { return compiled_; }
    bool partial() const { return partial_; }
    const char* prepare(const CompiledProgram& p,std::size_t limit=max_bytes) {
        clear();
        if(!validate_compiled_program(p)) return "invalid IL";
        if(std::none_of(p.code,p.code+p.code_count,[&](const Op& op){return kernel(p,op);}))
            return "no Native kernel";
        count_=p.code_count;
        offsets_=static_cast<std::uint32_t*>(std::malloc(count_*sizeof(*offsets_)));
        if(!offsets_) return failed("code map allocation failed");
        limit=std::min(limit,max_bytes);
        bool allocation_failed=false;
        while(true) {
            choose(p,limit);
            if(!compiled_)return failed(allocation_failed?"code allocation failed":"Native code limit");
            Writer sizing{nullptr,0};
            generate(p,sizing,Pass::Layout);
            if(!sizing.ok || sizing.at*2>limit)return failed("Native layout failed");
            bytes_=sizing.at*2;
            words_=static_cast<std::uint16_t*>(std::malloc(bytes_));
            if(words_)break;
            allocation_failed=true;
            limit=bytes_/2;
        }
        Writer output{words_,bytes_/2};
        generate(p,output,Pass::Emit);
        if(!output.ok || output.at*2!=bytes_) return failed("Native branch range");
#if defined(__ARM_ARCH_8M_MAIN__) && defined(__thumb__)
        // RP2350 internal SRAM: publish completed instruction stores before
        // fetching them. No flash writes, PSRAM execution or persistent cache.
        __asm volatile("dsb sy\n\tisb sy" ::: "memory");
#endif
        return nullptr;
    }
    std::int32_t execute(Frame& frame,std::int32_t pc) const {
#if defined(__ARM_ARCH_8M_MAIN__) && defined(__thumb__)
        using Entry=std::int32_t(*)(Frame*,std::uintptr_t);
        const auto base=reinterpret_cast<std::uintptr_t>(words_);
        frame.offsets=std::uint32_t(reinterpret_cast<std::uintptr_t>(offsets_));
        frame.code_base=std::uint32_t(base);
        return reinterpret_cast<Entry>(base|1u)(&frame,(base+offset(std::size_t(pc)))|1u);
#else
        (void)frame; return pc; // Hosts must report VM, never simulated Native speed.
#endif
    }
private:
    enum class Pass { Estimate, Layout, Emit };
    static constexpr std::size_t prologue_bytes=10;
    const char* failed(const char* reason) { clear();return reason; }
    struct Writer {
        std::uint16_t* out;
        std::size_t capacity,at=0;
        bool ok=true;
        void h(std::uint16_t n) { if(out){if(at<capacity)out[at]=n;else ok=false;}++at; }
        void mov(unsigned r,std::uint32_t n) {
            if(n<=255){h(std::uint16_t(0x2000|(r<<8)|n));return;}
            auto half=[&](std::uint16_t base,std::uint16_t v) {
                h(base|((v>>12)&15)|(((v>>11)&1)<<10));
                h((((v>>8)&7)<<12)|(r<<8)|(v&255));
            };
            half(0xf240,std::uint16_t(n));
            if(n>>16)half(0xf2c0,std::uint16_t(n>>16));
        }
        void ld(unsigned d,unsigned b,unsigned off=0) { h(0x6800|((off/4)<<6)|(b<<3)|d); }
        void st(unsigned d,unsigned b,unsigned off=0) { h(0x6000|((off/4)<<6)|(b<<3)|d); }
        void cmp(unsigned a,unsigned b) { h(0x4280|(b<<3)|a); }
        void add(unsigned d,unsigned a,unsigned b) { h(0x1800|(b<<6)|(a<<3)|d); }
        void addi(unsigned r,unsigned n) { h(0x3000|(r<<8)|n); }
        void subi(unsigned r,unsigned n) { h(0x3800|(r<<8)|n); }
        std::size_t cond(unsigned c) { const auto x=at;h(0xd000|(c<<8));return x; }
        void patch_cond(std::size_t where,std::size_t target) {
            const auto delta=std::int64_t(target*2)-std::int64_t(where*2+4);
            if(delta < -256 || delta>254 || (delta&1)){ok=false;return;}
            if(out && where<capacity)out[where]|=std::uint16_t((delta/2)&255);
        }
        void branch(std::size_t target) {
            const auto delta=std::int64_t(target*2)-std::int64_t(at*2+4);
            const auto bits=std::uint32_t(delta)&0x01ffffff;
            const auto s=(bits>>24)&1,i1=(bits>>23)&1,i2=(bits>>22)&1;
            h(0xf000|(s<<10)|((bits>>12)&1023));
            h(0x9000|(((~i1^s)&1)<<13)|(((~i2^s)&1)<<11)|((bits>>1)&2047));
        }
    };
    static bool binary(OpCode op) {
        return op==OpCode::ADD_NUM||op==OpCode::SUB_NUM||op==OpCode::MUL_NUM||
            op==OpCode::IDIV_NUM||op==OpCode::MOD_NUM||op==OpCode::BXOR_NUM||
            (op>=OpCode::CEQ_NUM&&op<=OpCode::CGE_NUM);
    }
    static bool kernel(const CompiledProgram& p,const Op& o) {
        switch(o.code) {
        case OpCode::PUSH_NUM:case OpCode::LOAD_NUM:case OpCode::STORE_NUM:
        case OpCode::LOAD_LOCAL_NUM:case OpCode::STORE_LOCAL_NUM:
        case OpCode::ADD_NUM:case OpCode::SUB_NUM:case OpCode::MUL_NUM:
        case OpCode::DIV_NUM:case OpCode::NEG_NUM:return true;
        case OpCode::PUSH_TYPED:case OpCode::LOAD_TYPED:case OpCode::STORE_TYPED:
            return o.flags==unsigned(ValueType::Integer)||o.flags==unsigned(ValueType::Double);
        case OpCode::NUMERIC_BINARY:case OpCode::NUMERIC_UNARY:return true;
        case OpCode::CALL_TYPED:return typed_math_function(o.a)||o.a==FnId::CDBL||o.a==FnId::CSNG||o.a==FnId::CINT;
        case OpCode::LOAD_ARR:case OpCode::STORE_ARR:return p.symbols[o.a].type!=ValueType::String;
        case OpCode::FOR_TYPED_CHECK:case OpCode::FOR_TYPED_INCR:
            return o.flags==unsigned(ValueType::Integer);
        case OpCode::LOCAL_NUM_FUSED:return true;
        case OpCode::JMP:case OpCode::JZ:return true;
        default:return false;
        }
    }
    void choose(const CompiledProgram& p,std::size_t limit) {
        // The existing PC table doubles as scratch: low 16 bits are the
        // worst-case bytes per IL, upper bits hold a loop-depth difference.
        Writer estimate{nullptr,0};
        generate(p,estimate,Pass::Estimate);
        auto loop=[&](std::size_t first,std::size_t last) {
            if(first>=last || last>=count_)return;
            offsets_[first]+=0x10000u;
            if(last+1<count_)offsets_[last+1]-=0x10000u;
        };
        for(std::size_t pc=0;pc<count_;++pc) {
            const auto& op=p.code[pc];
            if(op.code==OpCode::JMP||op.code==OpCode::JZ) {
                loop(std::size_t(op.a),pc);
            } else if((op.code==OpCode::FOR_CHECK||op.code==OpCode::FOR_LOCAL_CHECK||
                       op.code==OpCode::FOR_TYPED_CHECK) && pc+1<count_) {
                // Compiler layout: CHECK, JMP after NEXT, loop body.
                const auto& skip=p.code[pc+1];
                if(op.b==std::int32_t(pc+2)&&skip.code==OpCode::JMP&&skip.a>op.b)
                    loop(std::size_t(op.b),std::size_t(skip.a-1));
            }
        }
        std::uint32_t depth=0;
        for(std::size_t pc=0;pc<count_;++pc) {
            depth=(depth+(offsets_[pc]>>16))&0xffffu;
            offsets_[pc]=(offsets_[pc]&0xffffu)|(std::min<std::uint32_t>(depth,2)<<16);
        }
        std::size_t left=limit>prologue_bytes?limit-prologue_bytes:0;
        compiled_=0;
        for(int tier=2;tier>=0;--tier) {
            for(std::size_t pc=0;pc<count_;++pc) {
                const auto info=offsets_[pc];
                if((info>>16)!=unsigned(tier))continue;
                const auto size=info&0xffffu;
                if(size && size<=left) {
                    left-=size;offsets_[pc]=0x80000000u;++compiled_;
                }
            }
        }
        partial_=false;
        for(std::size_t pc=0;pc<count_;++pc) {
            if(offsets_[pc]==0x80000000u)offsets_[pc]=0;
            else {
                partial_=partial_||kernel(p,p.code[pc]);
                offsets_[pc]=missing;
            }
        }
    }
    void generate(const CompiledProgram& p,Writer& w,Pass pass) {
        const bool estimate=pass==Pass::Estimate, final=pass==Pass::Emit;
        w.h(0xb5f8);w.h(0x4604);w.ld(5,4);w.ld(6,4,4);w.h(0x4708);
        const auto return_branch=[&]() { w.st(5,4);w.h(0xbdf8); };
        auto leave=[&](std::size_t pc,unsigned runtime) {
            w.h(std::uint16_t(0x2300|runtime));w.st(3,4,24);w.mov(0,std::uint32_t(pc));return_branch();
        };
        auto target=[&](std::size_t pc) {
            if(!estimate&&pc<count_&&offsets_[pc]!=missing)w.branch(final?offsets_[pc]/2:0);
            else leave(pc,1);
        };
        for(std::size_t pc=0;pc<count_;++pc) {
            if(estimate&&!kernel(p,p.code[pc])) {offsets_[pc]=0;continue;}
            if(!estimate&&offsets_[pc]==missing)continue;
            const auto start=w.at;
            if(pass==Pass::Layout)offsets_[pc]=std::uint32_t(w.at*2);
            const auto& o=p.code[pc];
            w.ld(0,4,20);w.h(0x2800);const auto has_budget=w.cond(1);
            leave(pc,0);w.patch_cond(has_budget,w.at);
            const unsigned cost=o.code==OpCode::LOCAL_NUM_FUSED?o.s:1u;
            if(cost>1) {
                w.h(std::uint16_t(0x2800|cost));const auto enough=w.cond(2);
                leave(pc,1);w.patch_cond(enough,w.at);
            }
            w.subi(0,cost);w.st(0,4,20);
            std::size_t guards[24]{};unsigned guards_n=0;
            auto guard=[&](unsigned condition) { if(guards_n<24)guards[guards_n++]=w.cond(condition);else w.ok=false; };
            auto need=[&](unsigned n) {
                w.ld(3,4,12);w.addi(3,n*8);w.cmp(5,3);guard(3); // CC: underflow
            };
            auto room=[&]() { w.ld(3,4,16);w.cmp(5,3);guard(2); };
            auto address=[&](unsigned n) { w.h(0x462f);w.subi(7,n*8); }; // r7 = top - n cells
            auto tags=[&](unsigned n,unsigned type=2) {
                need(n);address(n);w.mov(2,type<<8);
                for(unsigned i=0;i<n;++i) {
                    w.h(std::uint16_t(0x8800|((i*8/2)<<6)|(7<<3)|3)); // ldrh r3,[r7,#i*8]
                    w.cmp(3,2);guard(1);
                }
            };
            auto push=[&](unsigned r,unsigned type=2) {
                w.mov(2,type<<8);w.h(0x802a);w.st(r,5,4);w.addi(5,8);
            };
            auto result=[&](unsigned consumed,unsigned type=2) {
                w.subi(5,(consumed-1)*8);address(1);w.st(0,7,4);
                w.mov(2,type<<8);w.h(0x803a);
            };
            const bool numeric=o.code==OpCode::NUMERIC_BINARY||o.code==OpCode::NUMERIC_UNARY||o.code==OpCode::CALL_TYPED;
            const bool for_step=o.code==OpCode::FOR_TYPED_CHECK||o.code==OpCode::FOR_TYPED_INCR;
            auto helper=[&]() {
                // AAPCS: the six-word prologue preserves 8-byte SP alignment.
                // s0/s1 are caller-saved; no value survives a helper call.
                w.st(5,4);w.h(0x4620);w.mov(1,std::uint32_t(pc));w.ld(3,4,36);w.h(0x4798);
                w.ld(5,4);w.h(0x2800);auto failed=w.cond(0);
                w.ld(3,4,44);w.addi(3,1);w.st(3,4,44);
                if(for_step) {
                    // The live FOR frame determines the next PC (including
                    // Classic GOTO/GOSUB). Chain to compiled entries if present.
                    w.ld(0,4,48);w.ld(3,4,56);w.h(0x0081); // lsls r1,r0,#2
                    w.add(3,3,1);w.ld(1,3);
                    w.mov(3,missing);w.cmp(1,3);const auto cold=w.cond(0);
                    w.ld(3,4,60);w.add(3,3,1);w.addi(3,1);w.h(0x4718);
                    w.patch_cond(cold,w.at);w.mov(3,1);w.st(3,4,24);return_branch();
                } else target(pc+1);
                w.patch_cond(failed,w.at);leave(pc,2);
            };
            auto fp_binary=[&](OpCode op) {
                if(op==OpCode::DIV_NUM) {
                    w.ld(0,7,12);w.h(0x0040);w.h(0x2800);guard(0); // +/- zero
                }
                w.h(0xed97);w.h(0x0a01);w.h(0xedd7);w.h(0x0a03);
                w.h(op==OpCode::ADD_NUM||op==OpCode::SUB_NUM?0xee30:op==OpCode::MUL_NUM?0xee20:0xee80);
                w.h(op==OpCode::SUB_NUM?0x0a60:0x0a20);
                w.h(0xee10);w.h(0x0a10);result(2,0);
            };
            const bool double_typed=(o.code==OpCode::PUSH_TYPED||o.code==OpCode::LOAD_TYPED||
                o.code==OpCode::STORE_TYPED)&&o.flags==unsigned(ValueType::Double);
            const bool array=o.code==OpCode::LOAD_ARR||o.code==OpCode::STORE_ARR;
            const bool helper_only=for_step||double_typed||(array&&p.symbols[o.a].type==ValueType::Double)||(numeric &&
                (o.code==OpCode::CALL_TYPED||o.flags||
                 (o.code==OpCode::NUMERIC_BINARY&&!binary(static_cast<OpCode>(o.a)))||
                 (o.code==OpCode::NUMERIC_UNARY&&o.a!=int(OpCode::NEG_NUM))));
            if(helper_only) {
                helper();
                if(estimate){offsets_[pc]=w.ok?std::uint32_t((w.at-start)*2):0;w.ok=true;}
                continue;
            }
            if(o.code==OpCode::PUSH_NUM||o.code==OpCode::LOAD_NUM||o.code==OpCode::LOAD_LOCAL_NUM) {
                room();
                if(o.code==OpCode::PUSH_NUM) {
                    std::uint32_t bits;std::memcpy(&bits,p.number_pool+o.a,4);w.mov(0,bits);
                } else {
                    w.ld(7,4,o.code==OpCode::LOAD_LOCAL_NUM?32:28);
                    w.h(0x2f00);guard(0);w.mov(3,std::uint32_t(o.a*4));w.add(7,7,3);w.ld(0,7);
                }
                push(0,0);
            } else if(o.code==OpCode::STORE_NUM||o.code==OpCode::STORE_LOCAL_NUM) {
                tags(1,0);w.ld(0,7,4);w.ld(7,4,o.code==OpCode::STORE_LOCAL_NUM?32:28);
                w.h(0x2f00);guard(0);w.mov(3,std::uint32_t(o.a*4));w.add(7,7,3);w.st(0,7);w.subi(5,8);
            } else if(o.code==OpCode::ADD_NUM||o.code==OpCode::SUB_NUM||o.code==OpCode::MUL_NUM||o.code==OpCode::DIV_NUM) {
                tags(2,0);fp_binary(o.code);
            } else if(o.code==OpCode::NEG_NUM) {
                tags(1,0);w.ld(0,7,4);w.mov(1,0x80000000);w.h(0x4048);result(1,0);
            } else if(o.code==OpCode::PUSH_TYPED||o.code==OpCode::LOAD_TYPED) {
                room();
                if(o.code==OpCode::PUSH_TYPED)w.mov(0,std::uint32_t(p.integer_pool[o.a]));
                else {
                    if(o.s){w.ld(7,4,52);w.h(0x2f00);guard(0);}
                    else w.h(0x4637); // mov r7,r6
                    w.mov(3,std::uint32_t(o.a*4));w.add(7,7,3);w.ld(0,7);
                }
                push(0);
            } else if(o.code==OpCode::STORE_TYPED) {
                tags(1);w.ld(0,7,4);
                if(o.s){w.ld(7,4,52);w.h(0x2f00);guard(0);}
                else w.h(0x4637);
                w.mov(3,std::uint32_t(o.a*4));w.add(7,7,3);w.st(0,7);w.subi(5,8);
            } else if(o.code==OpCode::NUMERIC_BINARY) {
                // Single fast path keeps one rounded operation per IL. Mixed
                // tags and Double use the shared typed evaluator below.
                const auto operation=static_cast<OpCode>(o.a);
                if(operation==OpCode::ADD_NUM||operation==OpCode::SUB_NUM||operation==OpCode::MUL_NUM) {
                    need(2);address(2);w.h(0x883b);w.h(0x2b00);auto int1=w.cond(1);
                    w.h(0x893b);w.h(0x2b00);auto int2=w.cond(1);
                    fp_binary(operation);target(pc+1);
                    w.patch_cond(int1,w.at);w.patch_cond(int2,w.at);
                }
                tags(2);w.ld(0,7,4);w.ld(1,7,12);
                const auto op=static_cast<OpCode>(o.a);unsigned type=2;
                if(op==OpCode::ADD_NUM){w.h(0x1840);guard(6);} // adds r0,r0,r1; VS
                else if(op==OpCode::SUB_NUM){w.h(0x1a40);guard(6);}
                else if(op==OpCode::MUL_NUM) {
                    w.h(0xfb80);w.h(0x2301); // smull r2,r3,r0,r1
                    w.h(0x17d1);w.cmp(3,1);guard(1);w.h(0x4610);
                } else if(op==OpCode::IDIV_NUM||op==OpCode::MOD_NUM) {
                    w.h(0x2900);guard(0);
                    w.mov(2,0x80000000);w.cmp(0,2);auto not_min=w.cond(1);
                    w.mov(2,0xffffffff);w.cmp(1,2);guard(0);w.patch_cond(not_min,w.at);
                    w.h(0xfb90);w.h(0xf2f1); // sdiv r2,r0,r1
                    if(op==OpCode::MOD_NUM){w.h(0xfb02);w.h(0x0011);} // mls r0,r2,r1,r0
                    else w.h(0x4610);
                } else if(op==OpCode::BXOR_NUM)w.h(0x4048);
                else {
                    w.cmp(0,1);unsigned condition=0;
                    switch(op){case OpCode::CEQ_NUM:condition=0;break;case OpCode::CNE_NUM:condition=1;break;
                    case OpCode::CLT_NUM:condition=11;break;case OpCode::CLE_NUM:condition=13;break;
                    case OpCode::CGT_NUM:condition=12;break;default:condition=10;break;}
                    auto yes=w.cond(condition);w.mov(0,0);auto done=w.at;w.branch(0);
                    w.patch_cond(yes,w.at);w.mov(0,0xbf800000);if(final){Writer patch{w.out,w.capacity,done};patch.branch(w.at);}
                    type=0;
                }
                result(2,type);
            } else if(o.code==OpCode::NUMERIC_UNARY) {
                tags(1);w.ld(0,7,4);w.h(0x4240);guard(6);result(1);
            } else if(o.code==OpCode::LOCAL_NUM_FUSED) {
                // Preserve the canonical stack-overflow PC by deferring to
                // VM when the original template may exceed stack capacity.
                w.ld(3,4,16);w.subi(3,24);w.cmp(5,3);guard(8);
                w.ld(7,4,32);w.h(0x2f00);guard(0);
                auto load=[&](unsigned fp,unsigned operand) {
                    w.h(std::uint16_t(0xed97|((fp&1)<<6)));
                    w.h(std::uint16_t(((fp>>1)<<12)|0x0a00|local_operand(o,operand)));
                };
                auto constant=[&](unsigned fp) {
                    std::uint32_t bits;
                    std::memcpy(&bits,p.number_pool+o.b,sizeof(bits));
                    w.mov(0,bits);
                    w.h(std::uint16_t(0xee00|(fp>>1)));
                    w.h(std::uint16_t(0x0a10|((fp&1)<<7)));
                };
                auto arithmetic=[&](OpCode op,unsigned dest,unsigned lhs,unsigned rhs) {
                    w.h(std::uint16_t((op==OpCode::MUL_NUM?0xee20:0xee30)|
                        ((dest&1)<<6)|(lhs>>1)));
                    w.h(std::uint16_t(((dest>>1)<<12)|0x0a00|
                        ((lhs&1)<<7)|((rhs&1)<<5)|(rhs>>1)|
                        (op==OpCode::SUB_NUM?0x40:0)));
                };
                auto pair=[&](OpCode op,unsigned first) {
                    load(0,first);load(1,first+1);arithmetic(op,0,0,1);
                };
                bool pushes=false;
                switch(static_cast<LocalNumericPattern>(o.flags)) {
                case LocalNumericPattern::Move:load(0,1);break;
                case LocalNumericPattern::Constant:constant(0);break;
                case LocalNumericPattern::AddPush:pair(OpCode::ADD_NUM,0);pushes=true;break;
                case LocalNumericPattern::SubPush:pair(OpCode::SUB_NUM,0);pushes=true;break;
                case LocalNumericPattern::MulPush:pair(OpCode::MUL_NUM,0);pushes=true;break;
                case LocalNumericPattern::AddStore:pair(OpCode::ADD_NUM,1);break;
                case LocalNumericPattern::SubStore:pair(OpCode::SUB_NUM,1);break;
                case LocalNumericPattern::MulStore:pair(OpCode::MUL_NUM,1);break;
                case LocalNumericPattern::AddProduct:
                case LocalNumericPattern::ProductAdd:
                    pair(OpCode::MUL_NUM,2);load(1,1);
                    if(o.flags==unsigned(LocalNumericPattern::AddProduct))
                        arithmetic(OpCode::ADD_NUM,0,1,0);
                    else arithmetic(OpCode::ADD_NUM,0,0,1);
                    break;
                case LocalNumericPattern::ProductsDifferenceAdd:
                    pair(OpCode::MUL_NUM,1);load(2,3);load(3,4);
                    arithmetic(OpCode::MUL_NUM,2,2,3);
                    arithmetic(OpCode::SUB_NUM,0,0,2);
                    load(1,5);arithmetic(OpCode::ADD_NUM,0,0,1);break;
                case LocalNumericPattern::ConstantProductAdd:
                    constant(0);load(1,1);arithmetic(OpCode::MUL_NUM,0,0,1);
                    load(1,2);arithmetic(OpCode::MUL_NUM,0,0,1);
                    load(1,3);arithmetic(OpCode::ADD_NUM,0,0,1);break;
                case LocalNumericPattern::AddConstant:
                case LocalNumericPattern::SubConstant:
                case LocalNumericPattern::MulConstant:
                    load(0,0);constant(1);
                    arithmetic(o.flags==unsigned(LocalNumericPattern::AddConstant)?OpCode::ADD_NUM:
                        o.flags==unsigned(LocalNumericPattern::SubConstant)?OpCode::SUB_NUM:OpCode::MUL_NUM,0,0,1);
                    pushes=true;break;
                case LocalNumericPattern::ConstantMul:
                    constant(0);load(1,0);arithmetic(OpCode::MUL_NUM,0,0,1);
                    pushes=true;break;
                case LocalNumericPattern::AddConstantProduct:
                    load(0,2);constant(1);arithmetic(OpCode::MUL_NUM,0,0,1);
                    load(1,1);arithmetic(OpCode::ADD_NUM,0,1,0);break;
                }
                if(pushes) {w.h(0xee10);w.h(0x0a10);push(0,0);}
                else {w.h(0xed87);w.h(std::uint16_t(0x0a00|local_operand(o,0)));}
            } else if(o.code==OpCode::JMP) {
                target(std::size_t(o.a));
            } else if(o.code==OpCode::JZ) {
                need(1);address(1);w.ld(0,7,4);w.h(0x883b);w.h(0x2b00);auto single=w.cond(0);
                w.mov(2,0x0200);w.cmp(3,2);guard(1);auto check=w.at;w.branch(0);
                w.patch_cond(single,w.at);w.h(0x0040); // Single +/- zero have the same truth value
                if(final){Writer patch{w.out,w.capacity,check};patch.branch(w.at);}
                w.h(0x2800);w.subi(5,8); // SUBS clobbers flags, so compare again
                w.h(0x2800);auto yes=w.cond(0);target(pc+1);w.patch_cond(yes,w.at);target(std::size_t(o.a));
            } else { // Numeric arrays. All checks precede any mutation.
                const bool store=o.code==OpCode::STORE_ARR;const unsigned n=unsigned(o.b)+(store?1:0);
                const unsigned type=unsigned(p.symbols[o.a].type);
                need(n);address(n);
                for(unsigned i=0;i<n;++i) {
                    w.mov(2,((store&&i==n-1)?type:2u)<<8);
                    w.h(std::uint16_t(0x8800|((i*8/2)<<6)|(7<<3)|3));
                    w.cmp(3,2);guard(1);
                }
                w.ld(0,7,4); // first subscript
                if(o.b==2)w.ld(1,7,12);
                if(store)w.ld(2,7,4+(n-1)*8);
                w.ld(7,4,8);w.mov(3,std::uint32_t(o.a*16));w.add(7,7,3);
                w.h(0x783b);w.h(0x2b01);guard(1); // defined
                w.h(0x787b);w.h(std::uint16_t(0x2b00|o.b));guard(1);
                w.ld(3,7,4);w.cmp(0,3);guard(2);
                if(o.b==2) {w.ld(3,7,8);w.cmp(1,3);guard(2);w.h(0x4358);w.h(0x1840);} // i*n2+j
                w.h(0x0080);w.ld(3,7,12);w.add(7,3,0);
                if(store) {w.st(2,7);w.subi(5,n*8);}
                else {w.ld(0,7);result(n,type);}
            }
            if(o.code!=OpCode::JMP&&o.code!=OpCode::JZ)target(pc+cost);
            const auto slow=w.at;for(unsigned i=0;i<guards_n;++i)w.patch_cond(guards[i],slow);
            if(numeric||array)helper();else leave(pc,2);
            if(estimate){offsets_[pc]=w.ok?std::uint32_t((w.at-start)*2):0;w.ok=true;}
        }
    }
    std::uint16_t* words_=nullptr;
    std::uint32_t* offsets_=nullptr;
    std::size_t bytes_=0,count_=0,compiled_=0;
    bool partial_=false;
};
} // namespace native
} // namespace rmb
