#pragma once
#include "typed_numeric.hpp"
#include <cstdio>
#include <cstring>
#include <cmath>

namespace rmb {
// Bounded numeric pictures. No printf format supplied by BASIC is executed.
// Fixed pictures use # for a space-filled minimum width and 0 for zero fill;
// overflow grows the field. Decimal precision is mandatory for both markers.
[[gnu::noinline]] inline const char* format_numeric(const NumericValue& value, const char* picture,
                                  char* output, std::size_t capacity) {
    if (!picture || !*picture || !output || !capacity) return "BAD FORMAT";
    if (!std::isfinite(value.as_double())) return "NONFINITE FORMAT VALUE";
    const char* p=picture;
    const bool plus=*p=='+'; if(plus)++p;
    unsigned width=0, zeroes=0, decimals=0;
    bool grouping=false, decimal=false, scientific=false, exponent_plus=false;
    unsigned group_digits=0;
    while(*p=='#'||*p=='0'||*p==',') {
        if(*p==',') {
            if(!width || (grouping && group_digits!=3))return "BAD FORMAT";
            grouping=true;group_digits=0;
        } else { ++width; if(*p=='0')++zeroes; ++group_digits; }
        ++p;
    }
    if(!width || width>32 || (grouping && group_digits!=3))return "BAD FORMAT";
    if(*p=='.') {
        decimal=true;++p;
        while(*p=='0'||*p=='#'){++decimals;++p;}
        if(!decimals || decimals>17)return "BAD FORMAT";
    }
    if(*p=='E') {
        scientific=true;++p;
        if(*p!='+'&&*p!='-')return "BAD FORMAT";
        exponent_plus=*p=='+';++p;
        if(p[0]!='0'||p[1]!='0')return "BAD FORMAT";
        p+=2;
        if(width!=1 || grouping)return "BAD FORMAT";
    }
    if(*p || value.type==ValueType::String)return "BAD FORMAT";
    char raw[384]={};
    const bool negative=std::signbit(value.as_double());
    const double magnitude=std::fabs(value.as_double());
    int written=std::snprintf(raw,sizeof(raw),scientific?"%.*E":"%.*f",int(decimals),magnitude);
    if(written<0 || std::size_t(written)>=sizeof(raw))return "FORMAT OVERFLOW";
    char* exponent=std::strchr(raw,'E');
    if(exponent && !exponent_plus && exponent[1]=='+')
        std::memmove(exponent+1,exponent+2,std::strlen(exponent+2)+1);
    const char* dot=std::strchr(raw,'.');
    std::size_t digits=dot?std::size_t(dot-raw):exponent?std::size_t(exponent-raw):std::strlen(raw);
    const std::size_t leading=zeroes>digits?zeroes-digits:0;
    const std::size_t all_digits=digits+leading;
    const std::size_t separators=grouping?(all_digits-1)/3:0;
    const std::size_t sign=negative||plus?1:0;
    const char* tail=raw+digits;
    const std::size_t body=all_digits+separators+std::strlen(tail)+sign;
    const std::size_t minimum=width+(grouping?(width-1)/3:0)+(decimal?decimals+1:0)+(plus?1:0);
    const std::size_t spaces=!scientific && body<minimum?minimum-body:0;
    if(body+spaces>=capacity)return "FORMAT OVERFLOW";
    std::size_t n=0;
    for(std::size_t i=0;i<spaces;++i)output[n++]=' ';
    if(sign)output[n++]=negative?'-':'+';
    for(std::size_t i=0;i<all_digits;++i) {
        if(grouping && i && (all_digits-i)%3==0)output[n++]=',';
        output[n++]=i<leading?'0':raw[i-leading];
    }
    std::strcpy(output+n,tail);
    return nullptr;
}
} // namespace rmb
