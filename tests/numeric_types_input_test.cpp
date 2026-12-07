#define CPB_REAL_LINE_EDITOR 1
#include "language93_test_support.hpp"
#include <vector>
namespace { std::vector<std::string> input_rows;std::size_t input_cursor=0;
std::vector<rmb::InputContext> expected_contexts; }
namespace rmb::psram { void test_set_available(bool); }
namespace rmb {
std::size_t LineEditor::read_input(char* out,std::size_t capacity) { return read(out,capacity); }
std::size_t LineEditor::read_input(char* out,std::size_t capacity,InputContext context) {
    assert(context==(expected_contexts.empty()?InputContext::ProgramNumber:expected_contexts.at(input_cursor)));
    return read_input(out,capacity);
}
std::size_t LineEditor::read(char* out,std::size_t capacity,CommandHistory*,const char*) {
    assert(input_cursor<input_rows.size());const auto& text=input_rows[input_cursor++];
    std::snprintf(out,capacity,"%s",text.c_str());return std::strlen(out);
}
#ifdef RMB_LINE_EDITOR_WORKFLOW_API
std::size_t LineEditor::read(char* out,std::size_t capacity,CommandHistory* history,const char* seed,bool) {
    return read(out,capacity,history,seed);
}
#endif
}
int main() {
    using rmb::InputContext;
    for(bool classic:{false,true}) {
        Language93Session s;
        s.require_compile("INPUT S\nPRINT S",classic);
        input_rows={"7.125"};input_cursor=0;s.run(*s.code,"? 7.125\r\n");
        s.require_compile("INPUT A#\nINPUT I%\nPRINT A#;\":\";I%",classic);
        input_rows={"1.23456789012345","16777217"};input_cursor=0;
        s.run(*s.code,"? ? 1.23456789012345:16777217\r\n");
        s.require_compile("INPUT I%\nPRINT I%",classic);
        input_rows={"-2147483648"};input_cursor=0;s.run(*s.code,"? -2147483648\r\n");
        input_rows={"2147483648"};input_cursor=0;s.run(*s.code,"","INTEGER RANGE ERROR");
        input_rows={"NAN"};input_cursor=0;s.run(*s.code,"","INTEGER RANGE ERROR");
        input_rows={"12junk"};input_cursor=0;s.run(*s.code,"","REDO FROM START");
        input_rows={"-1.9"};input_cursor=0;s.run(*s.code,"? -1\r\n");
        // Production compiler/VM knows each destination type even when text,
        // numeric and typed INPUT occur in one Classic/Structured program.
        s.require_compile("INPUT A$\nINPUT X\nINPUT I%\nINPUT D#\nINPUT B$\nPRINT A$;\":\";X;\":\";I%;\":\";D#;\":\";B$",classic);
        input_rows={"日本語","-1.25E+2","16777217","1.23456789012345","ｶﾞＡ"};input_cursor=0;
        expected_contexts={InputContext::ProgramText,InputContext::ProgramNumber,InputContext::ProgramNumber,
                           InputContext::ProgramNumber,InputContext::ProgramText};
        s.run(*s.code,"? ? ? ? ? 日本語:-125:16777217:1.23456789012345:ｶﾞＡ\r\n");
        expected_contexts.clear();
    }
    {
    Language93Session fn;
    fn.require_compile("FUNCTION READ#()\nLOCAL X#\nINPUT X#\nRETURN X#\nEND FUNCTION\nPRINT READ#()");
    input_rows={"1.23456789012345"};input_cursor=0;fn.run(*fn.code,"? 1.23456789012345\r\n");
    fn.require_compile("FUNCTION READ$()\nLOCAL X$\nINPUT X$\nRETURN X$\nEND FUNCTION\nPRINT READ$()");
    input_rows={"日本語"};input_cursor=0;expected_contexts={InputContext::ProgramText};
    fn.run(*fn.code,"? 日本語\r\n");expected_contexts.clear();
    }
    for(bool psram:{false,true}) {
        rmb::psram::test_set_available(psram);
        Language93Session s;
        assert(s.compiler.compile_direct("D#=1#/3#",*s.code).ok);assert(s.vm->run_direct(*s.code).ok);
        assert(s.vm->direct_state_in_psram()==psram);
        assert(s.compiler.compile_direct("I%=16777217%",*s.code).ok);assert(s.vm->run_direct(*s.code).ok);
        // An error cannot commit changed typed Direct state.
        assert(s.compiler.compile_direct("I%=123%:I%=2147483647%+1%",*s.code).ok);
        assert(!s.vm->run_direct(*s.code).ok);
        assert(s.compiler.compile_direct("PRINT D#;\":\";I%",*s.code).ok);
        output.clear();assert(s.vm->run_direct(*s.code).ok);
        assert(output=="0.33333333333333331:16777217\r\n");s.vm->clear_direct_state();
    }
    rmb::psram::test_set_available(true);
    std::puts("v0.95 INPUT and transactional Direct PSRAM/SRAM state: PASS");
}
