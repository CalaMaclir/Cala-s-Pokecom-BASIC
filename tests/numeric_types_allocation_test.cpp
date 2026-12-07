#include "language93_test_support.hpp"
namespace {
int remaining=0;
bool failed=false;
bool fail() { if(remaining>0&&--remaining==0){failed=true;return true;}return false; }
}
extern "C" {
void* __real_calloc(std::size_t,std::size_t);
void* __real_malloc(std::size_t);
void* __real_realloc(void*,std::size_t);
void* __wrap_calloc(std::size_t n,std::size_t size){return fail()?nullptr:__real_calloc(n,size);}
void* __wrap_malloc(std::size_t size){return fail()?nullptr:__real_malloc(size);}
void* __wrap_realloc(void* p,std::size_t size){return fail()?nullptr:__real_realloc(p,size);}
}
int main() {
    Language93Session s;
    // A Single-only scalar program must not allocate native pools or file state.
    s.require_compile("A=1\nA=A+1\nPRINT A");
    failed=false;remaining=1;output.clear();
    auto single=s.vm->run(*s.code);
    assert(single.ok&&!failed&&remaining==1&&output=="2\r\n");remaining=0;
    s.require_compile("FUNCTION F#(X#)\nLOCAL Y%,Z#\nY%=16777217%\nZ#=X#+CDBL(Y%)\nRETURN Z#\nEND FUNCTION\nDIM D#(1),I%(1)\nD#(0)=1#/3#\nI%(0)=16777217%\nFOR N%=1% TO 2%\nD#(1)=F#(D#(0))\nNEXT N%\nPRINT I%(0)");
    int tested=0;
    for(int nth=1;nth<32;++nth) {
        output.clear();failed=false;remaining=nth;const auto result=s.vm->run(*s.code);remaining=0;
        if(!failed){assert(result.ok);break;}
        assert(!result.ok&&std::strstr(result.message,"OUT OF MEMORY"));++tested;
        s.run(*s.code,"16777217\r\n");
    }
    assert(tested>=6);
    // Reject corrupt native pool references and unsupported type tags before execution.
    s.require_compile("PRINT 1#,16777217%");
    for(std::size_t i=0;i<s.code->code_count;++i) {
        auto& op=s.code->code[i];if(op.code!=rmb::OpCode::PUSH_TYPED)continue;
        const auto saved=op;op.a=1536;assert(!rmb::validate_compiled_program(*s.code));op=saved;
        op.flags=255;assert(!rmb::validate_compiled_program(*s.code));op=saved;
    }
    s.code->double_count=1537;assert(!rmb::validate_compiled_program(*s.code));
    std::printf("v0.95 allocation failure / recovery and invalid native metadata: PASS (%d allocation sites)\n",tested);
}
