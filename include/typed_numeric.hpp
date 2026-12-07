#pragma once
#include "il.hpp"
#include "integer_numeric.hpp"
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace rmb {
// Owned temporary used by cold typed operations; never expands the Single stack.
struct NumericValue {
    ValueType type=ValueType::Single;
    union { BasicNumber single; double real; std::int32_t integer; };
    NumericValue():single(0){}
    static NumericValue sn(BasicNumber n) { NumericValue v;v.single=n;return v; }
    static NumericValue db(double n) { NumericValue v;v.type=ValueType::Double;v.real=n;return v; }
    static NumericValue in(std::int32_t n) { NumericValue v;v.type=ValueType::Integer;v.integer=n;return v; }
    double as_double() const { return type==ValueType::Double?real:type==ValueType::Integer?double(integer):double(single); }
    BasicNumber as_single() const { return type==ValueType::Single?single:static_cast<BasicNumber>(as_double()); }
};
inline bool numeric_int32(double n,std::int32_t& result) {
    // The bounded comparisons also reject NaN and both infinities.
    if(!(n>=-2147483648.0&&n<=2147483647.0))return false;
    // C++ floating-to-integer conversion already truncates toward zero. The
    // finite/range guard above makes that conversion defined; an extra trunc
    // call penalizes every array index and numeric conversion unnecessarily.
    result=static_cast<std::int32_t>(n);return true;
}
inline const char* convert_numeric(const NumericValue& source,ValueType type,NumericValue& result) {
    if(type==ValueType::String||source.type==ValueType::String)return "TYPE MISMATCH";
    if(type==ValueType::Integer) {
        std::int32_t n=0;
        if(!numeric_int32(source.as_double(),n))return "INTEGER RANGE ERROR";
        result=NumericValue::in(n);
    } else if(type==ValueType::Double)result=NumericValue::db(source.as_double());
    else result=NumericValue::sn(source.as_single());
    return nullptr;
}
// The token is located without converting to float. Integer text goes directly
// through strtoll with full-token and range checks (including INT32_MIN).
inline const char* parse_numeric_literal(const char*& text,bool double_context,NumericValue& result) {
    const char* start=text;char* end=nullptr;
    const bool hex=start[0]=='&'&&(start[1]=='H'||start[1]=='h');
    double hex_value=0;
    if(hex) {
        errno=0;hex_value=static_cast<double>(std::strtoll(start+2,&end,16));
        if(end==start+2||errno==ERANGE||hex_value<0||hex_value>2147483647.0)return "BAD NUMBER";
    } else {
        // Locate the decimal token lexically: the common Single literal needs
        // only strtof, and a # literal goes straight to strtod without rounding.
        const char* scan=start;
        if(*scan=='+'||*scan=='-')++scan;
        if(scan[0]=='0'&&(scan[1]=='x'||scan[1]=='X')) {
            // Preserve the legacy C-style hexadecimal floating literal parser.
            std::strtod(start,&end);
        } else {
            auto digit=[](char c){return c>='0'&&c<='9';};
            bool digits=false;
            while(digit(*scan)){digits=true;++scan;}
            if(*scan=='.'){++scan;while(digit(*scan)){digits=true;++scan;}}
            if(!digits)return "BAD NUMBER";
            if(*scan=='e'||*scan=='E') {
                const char* exponent=scan++;if(*scan=='+'||*scan=='-')++scan;
                if(!digit(*scan))scan=exponent;
                else while(digit(*scan))++scan;
            }
            end=const_cast<char*>(scan);
        }
        if(end==start)return "BAD NUMBER";
    }
    const char suffix=*end;
    if(suffix=='%') {
        char* integer_end=nullptr;errno=0;
        const long long integer=std::strtoll(hex?start+2:start,&integer_end,hex?16:10);
        if(integer_end!=end||errno==ERANGE||integer<-2147483648LL||integer>2147483647LL)
            return "INTEGER LITERAL RANGE ERROR";
        result=NumericValue::in(static_cast<std::int32_t>(integer));
    } else if(suffix=='#'||double_context) result=NumericValue::db(hex?hex_value:std::strtod(start,nullptr));
    else result=NumericValue::sn(hex?static_cast<BasicNumber>(hex_value):std::strtof(start,nullptr));
    text=end+((suffix=='#'||suffix=='%')?1:0);return nullptr;
}
inline const char* checked_integer(std::int64_t n,NumericValue& result) {
    if(n<-2147483648LL||n>2147483647LL)return "INTEGER OVERFLOW";
    result=NumericValue::in(static_cast<std::int32_t>(n));return nullptr;
}
inline bool numeric_binary_opcode(OpCode op) {
    switch(op) {
    case OpCode::ADD_NUM:case OpCode::SUB_NUM:case OpCode::MUL_NUM:case OpCode::DIV_NUM:
    case OpCode::POW_NUM:case OpCode::MOD_NUM:case OpCode::IDIV_NUM:case OpCode::SHL_NUM:
    case OpCode::SHR_NUM:case OpCode::BXOR_NUM:case OpCode::CEQ_NUM:case OpCode::CNE_NUM:
    case OpCode::CLT_NUM:case OpCode::CLE_NUM:case OpCode::CGT_NUM:case OpCode::CGE_NUM:
    case OpCode::AND_NUM:case OpCode::OR_NUM:return true;
    default:return false;
    }
}
[[gnu::noinline]] inline const char* evaluate_typed_binary(OpCode op,const NumericValue& a,
        const NumericValue& b,bool double_context,NumericValue& result) {
    if(!numeric_binary_opcode(op))return "BAD NUMERIC OPERATOR";
    const bool dbl=double_context||a.type==ValueType::Double||b.type==ValueType::Double;
    const bool integer=!dbl&&a.type==ValueType::Integer&&b.type==ValueType::Integer;
    const double x=a.as_double(),y=b.as_double();
    if(op==OpCode::IDIV_NUM||op==OpCode::SHL_NUM||op==OpCode::SHR_NUM||op==OpCode::BXOR_NUM) {
        std::int32_t lhs=0,rhs=0;
        if(!numeric_int32(x,lhs)||!numeric_int32(y,rhs))return "INTEGER RANGE ERROR";
        if(op==OpCode::IDIV_NUM) {
            if(!rhs)return "DIVISION BY ZERO";
            if(auto error=checked_integer(static_cast<std::int64_t>(lhs)/rhs,result))return error;
        } else if(op==OpCode::BXOR_NUM)result=NumericValue::in(signed_bit_pattern(static_cast<std::uint32_t>(lhs)^static_cast<std::uint32_t>(rhs)));
        else {
            if(rhs<0||rhs>31)return "SHIFT COUNT ERROR";
            if(op==OpCode::SHL_NUM&&integer) {
                if(auto error=checked_integer(static_cast<std::int64_t>(lhs)*(std::int64_t{1}<<rhs),result))return error;
            } else {
                auto bits=static_cast<std::uint32_t>(lhs);
                if(op==OpCode::SHL_NUM)bits<<=rhs;
                else if(rhs){bits>>=rhs;if(lhs<0)bits|=0xffffffffu<<(32-rhs);}
                result=NumericValue::in(signed_bit_pattern(bits));
            }
        }
        if(!integer)result=dbl?NumericValue::db(result.as_double()):NumericValue::sn(result.as_single());
        return nullptr;
    }
    if(integer) {
        const std::int64_t lhs=a.integer,rhs=b.integer;
        if(op==OpCode::ADD_NUM)return checked_integer(lhs+rhs,result);
        if(op==OpCode::SUB_NUM)return checked_integer(lhs-rhs,result);
        if(op==OpCode::MUL_NUM)return checked_integer(lhs*rhs,result);
        if(op==OpCode::MOD_NUM) {
            if(!rhs)return "DIVISION BY ZERO";
            return checked_integer(lhs%rhs,result);
        }
    }
    double n=0;
    switch(op) {
    case OpCode::CEQ_NUM:n=x==y?-1:0;break;case OpCode::CNE_NUM:n=x!=y?-1:0;break;
    case OpCode::CLT_NUM:n=x<y?-1:0;break;case OpCode::CLE_NUM:n=x<=y?-1:0;break;
    case OpCode::CGT_NUM:n=x>y?-1:0;break;case OpCode::CGE_NUM:n=x>=y?-1:0;break;
    case OpCode::AND_NUM:n=x!=0&&y!=0?-1:0;break;case OpCode::OR_NUM:n=x!=0||y!=0?-1:0;break;
    case OpCode::DIV_NUM:if(y==0)return "DIVISION BY ZERO";n=dbl?x/y:double(a.as_single()/b.as_single());break;
    case OpCode::MOD_NUM:if(y==0)return "DIVISION BY ZERO";n=dbl?std::fmod(x,y):double(std::fmod(a.as_single(),b.as_single()));break;
    case OpCode::ADD_NUM:n=dbl?x+y:double(a.as_single()+b.as_single());break;
    case OpCode::SUB_NUM:n=dbl?x-y:double(a.as_single()-b.as_single());break;
    case OpCode::MUL_NUM:n=dbl?x*y:double(a.as_single()*b.as_single());break;
    case OpCode::POW_NUM:n=dbl?std::pow(x,y):double(std::pow(a.as_single(),b.as_single()));break;
    default:return "BAD NUMERIC OPERATOR";
    }
    // Comparisons/logical operators keep the historical Single boolean result.
    const bool boolean=(op>=OpCode::CEQ_NUM&&op<=OpCode::CGE_NUM)||op==OpCode::AND_NUM||op==OpCode::OR_NUM;
    result=dbl&&!boolean?NumericValue::db(n):NumericValue::sn(static_cast<BasicNumber>(n));return nullptr;
}
[[gnu::noinline]] inline const char* evaluate_typed_unary(OpCode op,const NumericValue& a,
        bool double_context,NumericValue& result) {
    if(op==OpCode::NOT_NUM){result=NumericValue::sn(a.as_double()==0?-1:0);return nullptr;}
    if(op!=OpCode::NEG_NUM)return "BAD NUMERIC OPERATOR";
    if(!double_context&&a.type==ValueType::Integer)return checked_integer(-static_cast<std::int64_t>(a.integer),result);
    result=double_context||a.type==ValueType::Double?NumericValue::db(-a.as_double()):NumericValue::sn(-a.as_single());return nullptr;
}
inline bool typed_math_function(int id) {
    return id==FnId::ABS||id==FnId::INT||
        (id>=FnId::SIN&&id<=FnId::ATAN2&&id!=FnId::RNDI);
}
template<class T> inline const char* typed_math(int id,T x,T y,T z,T& result) {
    constexpr T pi=static_cast<T>(3.141592653589793238462643383279502884);
    switch(id) {
    case FnId::ABS:result=std::fabs(x);break;case FnId::INT:result=std::floor(x);break;
    case FnId::SIN:result=std::sin(x);break;case FnId::COS:result=std::cos(x);break;
    case FnId::TAN:result=std::tan(x);break;case FnId::SQR:if(x<0)return "DOMAIN ERROR";result=std::sqrt(x);break;
    case FnId::ATN:result=std::atan(x);break;
    case FnId::LOG:case FnId::LN:
        if(!std::isfinite(x)||x<=0)return "DOMAIN ERROR";
        result=id==FnId::LOG?std::log10(x):std::log(x);break;
    case FnId::ASIN:case FnId::ACOS:
        if(!std::isfinite(x)||x<-1||x>1)return "DOMAIN ERROR";
        result=id==FnId::ASIN?std::asin(x):std::acos(x);break;
    case FnId::ATAN2:
        if(!std::isfinite(x)||!std::isfinite(y))return "DOMAIN ERROR";
        result=std::atan2(x,y);break;
    case FnId::EXP:result=std::exp(x);break;case FnId::PI:result=pi;break;
    case FnId::RAD:result=x*pi/static_cast<T>(180);break;
    case FnId::DEG:result=x*static_cast<T>(180)/pi;break;
    case FnId::SGN:result=x>0?1:x<0?-1:0;break;
    case FnId::MIN:result=x<y?x:y;break;case FnId::MAX:result=x>y?x:y;break;
    case FnId::CLAMP:result=x;if(result<y)result=y;if(result>z)result=z;break;
    default:return "UNDEF'D FUNCTION";
    }
    return nullptr;
}
[[gnu::noinline]] inline const char* evaluate_typed_math(int id,const NumericValue* args,int argc,
        bool context,NumericValue& result) {
    const int wanted=id==FnId::PI?0:id==FnId::CLAMP?3:
        id==FnId::MIN||id==FnId::MAX||id==FnId::ATAN2?2:1;
    if(argc!=wanted)return "ARGUMENT COUNT";
    bool dbl=context,integer=argc>0;
    for(int i=0;i<argc;++i) {
        if(args[i].type==ValueType::String)return "TYPE MISMATCH";
        dbl=dbl||args[i].type==ValueType::Double;integer=integer&&args[i].type==ValueType::Integer;
    }
    if(integer&&!dbl&&(id==FnId::ABS||id==FnId::INT||id==FnId::MIN||id==FnId::MAX||id==FnId::CLAMP)) {
        std::int64_t n=args[0].integer;
        if(id==FnId::ABS&&n<0)n=-n;
        if(id==FnId::MIN&&args[1].integer<n)n=args[1].integer;
        if(id==FnId::MAX&&args[1].integer>n)n=args[1].integer;
        if(id==FnId::CLAMP){if(n<args[1].integer)n=args[1].integer;if(n>args[2].integer)n=args[2].integer;}
        return checked_integer(n,result);
    }
    if(dbl) {
        double n=0;
        if(auto error=typed_math(id,argc?args[0].as_double():0,argc>1?args[1].as_double():0,
                argc>2?args[2].as_double():0,n))return error;
        result=NumericValue::db(n);
    } else {
        BasicNumber n=0;
        if(auto error=typed_math(id,argc?args[0].as_single():0.f,argc>1?args[1].as_single():0.f,
                argc>2?args[2].as_single():0.f,n))return error;
        result=NumericValue::sn(n);
    }
    return nullptr;
}
} // namespace rmb
