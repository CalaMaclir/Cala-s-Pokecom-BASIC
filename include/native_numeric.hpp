#pragma once
#include "typed_numeric.hpp"

namespace rmb::native {
// Shared semantics, not a second implementation of math or conversions.
inline const char* evaluate_numeric(const Op& op,const NumericValue* args,int argc,NumericValue& result) {
    if(op.code==OpCode::NUMERIC_BINARY)
        return evaluate_typed_binary(static_cast<OpCode>(op.a),args[0],args[1],op.flags!=0,result);
    if(op.code==OpCode::NUMERIC_UNARY)
        return evaluate_typed_unary(static_cast<OpCode>(op.a),args[0],op.flags!=0,result);
    if(op.code!=OpCode::CALL_TYPED)return "BAD NATIVE NUMERIC OPCODE";
    if(op.a==FnId::CDBL||op.a==FnId::CSNG||op.a==FnId::CINT) {
        if(argc!=1)return "ARGUMENT COUNT";
        return convert_numeric(args[0],op.a==FnId::CDBL?ValueType::Double:
            op.a==FnId::CSNG?ValueType::Single:ValueType::Integer,result);
    }
    return evaluate_typed_math(op.a,args,argc,op.flags!=0,result);
}
} // namespace rmb::native
