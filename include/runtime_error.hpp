#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <initializer_list>
namespace rmb {
// Stable public codes. Preserve descriptions in diagnostics; never derive codes
// from hashes or occurrence order. Unknown application errors use Runtime=1.
enum class RuntimeErrorCode : std::int32_t {
    None=0, Runtime=1, OutOfMemory=7, DivisionByZero=11, TypeMismatch=13,
    Overflow=6, Domain=5, Subscript=9, OutOfData=4, File=52,
    ResumeWithoutError=20, Internal=255
};
inline RuntimeErrorCode runtime_error_code(const char* message) {
    for(const auto* internal:{"STACK UNDERFLOW","BAD ERROR MARK","BAD ERROR HANDLER","BAD RESUME TARGET","BAD TRY TARGET","BAD CATCH TARGET","END TRY WITHOUT TRY","BAD SCREEN MODE","BAD VARIABLE SLOT","BAD LOCAL SLOT","BAD LOCAL FUSION","BAD TYPED OPERAND","BAD NUMERIC OPERAND","BAD FILE OPCODE","UNIMPLEMENTED IL OPCODE","PC OUT OF RANGE"})
        if(!std::strcmp(message,internal))return RuntimeErrorCode::Internal;
    if(!std::strcmp(message,"DIVISION BY ZERO"))return RuntimeErrorCode::DivisionByZero;
    if(std::strstr(message,"OUT OF MEMORY")||std::strstr(message,"MEMORY FULL"))return RuntimeErrorCode::OutOfMemory;
    if(std::strstr(message,"TYPE MISMATCH"))return RuntimeErrorCode::TypeMismatch;
    if(std::strstr(message,"OVERFLOW"))return RuntimeErrorCode::Overflow;
    if(std::strstr(message,"DOMAIN")||std::strstr(message,"BAD ARGUMENT")||!std::strcmp(message,"ASC REQUIRES 8BIT CHARACTER")||!std::strcmp(message,"BAD STRING POSITION"))return RuntimeErrorCode::Domain;
    if(std::strstr(message,"SUBSCRIPT")||std::strstr(message,"UNDEF'D ARRAY")||std::strstr(message,"BAD DIMENSION"))return RuntimeErrorCode::Subscript;
    if(!std::strcmp(message,"OUT OF DATA"))return RuntimeErrorCode::OutOfData;
    if(std::strstr(message,"FILE")||std::strstr(message,"CSV"))return RuntimeErrorCode::File;
    if(!std::strcmp(message,"RESUME WITHOUT ERROR"))return RuntimeErrorCode::ResumeWithoutError;
    return RuntimeErrorCode::Runtime;
}
struct RuntimeErrorContext {
    RuntimeErrorCode code=RuntimeErrorCode::None;
    std::int32_t pc=0,line=0,row=0,resume_pc=0,next_pc=0;
    std::int32_t handler_pc=-1;
    std::size_t expression_base=0,for_depth=0,return_depth=0;
    bool handling=false;
};
}
