#include "web_update_core.hpp"
#include "firmware_signing_key.hpp"
#include "development_crypto.hpp"
#include "monocypher-ed25519.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

namespace rmb::web_update {
namespace {
bool equal(const char* a,const char* b) { return std::strcmp(a,b)==0; }
bool ci_equal(const char* a,const char* b) {
    while(*a && *b) {
        const auto lower=[](char c){return c>='A'&&c<='Z'?c+32:c;};
        if(lower(*a++)!=lower(*b++))return false;
    }
    return !*a && !*b;
}
bool header_name(const char* name) {
    if(!*name)return false;
    for(const char* p=name;*p;++p)
        if(!((*p>='A'&&*p<='Z')||(*p>='a'&&*p<='z')||(*p>='0'&&*p<='9')||*p=='-'))return false;
    return true;
}
bool number(const char* s,std::uint32_t& out,unsigned base=10) {
    if(!s || !*s)return false;
    std::uint32_t value=0;
    for(;*s;++s) {
        unsigned digit=*s>='0'&&*s<='9'?*s-'0':*s>='a'&&*s<='f'?*s-'a'+10:*s>='A'&&*s<='F'?*s-'A'+10:base;
        if(digit>=base || value>(UINT32_MAX-digit)/base)return false;
        value=value*base+digit;
    }
    out=value;return true;
}
bool hex(const char* s,std::uint8_t* out,std::size_t bytes) {
    if(std::strlen(s)!=bytes*2)return false;
    for(std::size_t i=0;i<bytes;++i) {
        char pair[3]={s[i*2],s[i*2+1],0};std::uint32_t value;
        if(!number(pair,value,16))return false;
        out[i]=static_cast<std::uint8_t>(value);
    }
    return true;
}
bool allowed_host(const char* h) {
    return equal(h,"github.com") || equal(h,"raw.githubusercontent.com") ||
        equal(h,"release-assets.githubusercontent.com") || equal(h,"objects.githubusercontent.com");
}
}
const char* channel_name(Channel c) { return c==Channel::Stable?"STABLE":"DEVELOPMENT"; }
const char* manifest_url(Channel c) {
    return c==Channel::Stable?
        "https://raw.githubusercontent.com/CalaMaclir/Cala-s-Pokecom-BASIC/main/stable-v2.json":
        "https://raw.githubusercontent.com/CalaMaclir/Cala-s-Pokecom-BASIC-Dev-Builds/main/development-v3.json";
}
bool parse_url(const char* input,Url& result) {
    if(!input || std::strlen(input)>=max_url || std::strncmp(input,"https://",8))return false;
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(input);*p;++p)
        if(*p<=32 || *p>=127 || *p=='\\' || *p=='#')return false;
    const char* host=input+8;const char* slash=std::strchr(host,'/');
    if(!slash || slash==host || std::size_t(slash-host)>=sizeof(result.host))return false;
    std::memcpy(result.host,host,slash-host);result.host[slash-host]=0;
    if(!allowed_host(result.host))return false;
    std::snprintf(result.path,sizeof(result.path),"%s",slash);return true;
}
bool resolve_redirect(const Url& from,const char* location,Url& result) {
    if(!location || !*location)return false;
    if(location[0]!='/')return parse_url(location,result);
    if(location[1]=='/' || std::strlen(location)+std::strlen(from.host)+8>=max_url)return false;
    // Do not construct a URL-sized stack temporary.
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(location);*p;++p)
        if(*p<=32 || *p>=127 || *p=='\\' || *p=='#')return false;
    std::snprintf(result.host,sizeof(result.host),"%s",from.host);
    std::snprintf(result.path,sizeof(result.path),"%s",location);return allowed_host(result.host);
}
bool release_asset_url(const char* input,Channel channel) {
    const char* prefix=channel==Channel::Stable?
        "https://github.com/CalaMaclir/Cala-s-Pokecom-BASIC/releases/download/":
        "https://github.com/CalaMaclir/Cala-s-Pokecom-BASIC-Dev-Builds/releases/download/";
    if(std::strncmp(input,prefix,std::strlen(prefix)))return false;
    const char* path=input+std::strlen(prefix);const char* slash=std::strchr(path,'/');
    if(!slash || slash==path || !slash[1] || std::strchr(slash+1,'/'))return false;
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(path);*p;++p)
        if(!((*p>='a'&&*p<='z') || (*p>='A'&&*p<='Z') || (*p>='0'&&*p<='9') || *p=='-' || *p=='_' || *p=='.' || *p=='/'))return false;
    return !std::strstr(path,"..");
}
Response::Response(Sink sink,void* context,std::uint32_t limit):sink_(sink),context_(context),limit_(limit) {}
bool Response::fail(const char* reason) { error_=reason;return false; }
bool Response::redirect() const { return status_==301 || status_==302 || status_==303 || status_==307 || status_==308; }
bool Response::emit(const std::uint8_t* data,std::size_t size) {
    if(size>limit_-received_)return fail("HTTP BODY TOO LARGE");
    if(size && sink_ && !sink_(context_,data,size))return fail("RECEIVER / SD WRITE ERROR");
    received_+=static_cast<std::uint32_t>(size);return true;
}
bool Response::line() {
    if(state_==State::ChunkSize) {
        char* semicolon=std::strchr(line_,';');if(semicolon)*semicolon=0;
        if(!number(line_,remaining_,16) || remaining_>limit_-received_)return fail("INVALID CHUNK SIZE");
        state_=remaining_?State::ChunkData:State::Trailers;return true;
    }
    if(state_==State::Trailers) {
        if(!used_)done_=true;
        else if(!std::strchr(line_,':') || line_[0]==' ' || line_[0]=='\t')return fail("INVALID HTTP TRAILER");
        return true;
    }
    if(!status_) {
        const auto n=std::strlen(line_);
        if(n<12 || (std::strncmp(line_,"HTTP/1.1 ",9) && std::strncmp(line_,"HTTP/1.0 ",9)) ||
            line_[9]<'1'||line_[9]>'5'||line_[10]<'0'||line_[10]>'9'||line_[11]<'0'||line_[11]>'9'||(n>12&&line_[12]!=' '))return fail("INVALID HTTP STATUS");
        status_=(line_[9]-'0')*100+(line_[10]-'0')*10+line_[11]-'0';return true;
    }
    if(!used_) {
        if(has_length_ && chunked_)return fail("AMBIGUOUS HTTP FRAMING");
        headers_=true;
        if(redirect()) { if(!has_location_)return fail("REDIRECT WITHOUT LOCATION");
        done_=true;return true; }
        if(status_!=200)return fail("HTTP STATUS NOT 200");
        if(has_length_ && length_>limit_)return fail("HTTP BODY TOO LARGE");
        state_=chunked_?State::ChunkSize:State::Body;remaining_=length_;
        if(has_length_ && !length_)done_=true;
        return true;
    }
    if(line_[0]==' ' || line_[0]=='\t')return fail("FOLDED HTTP HEADER");
    char* colon=std::strchr(line_,':');if(!colon || colon==line_)return fail("INVALID HTTP HEADER");
    *colon=0;if(!header_name(line_))return fail("INVALID HEADER NAME");
    char* value=colon+1;while(*value==' '||*value=='\t')++value;
    char* end=value+std::strlen(value);while(end>value&&(end[-1]==' '||end[-1]=='\t'))*--end=0;
    if(ci_equal(line_,"Content-Length")) {
        if(has_length_ || !number(value,length_))return fail("INVALID CONTENT LENGTH");
        has_length_=true;
    } else if(ci_equal(line_,"Transfer-Encoding")) {
        if(chunked_ || !ci_equal(value,"chunked"))return fail("UNSUPPORTED TRANSFER ENCODING");
        chunked_=true;
    } else if(ci_equal(line_,"Content-Encoding")) {
        if(has_encoding_ || !ci_equal(value,"identity"))return fail("UNSUPPORTED CONTENT ENCODING");
        has_encoding_=true;
    } else if(ci_equal(line_,"Location")) {
        if(has_location_ || !*value || std::strlen(value)>=sizeof(location_))return fail("INVALID REDIRECT");
        has_location_=true;std::strcpy(location_,value);
    }
    return true;
}
bool Response::discard_long_header() {
    // GitHub's browser-only headers (notably Content-Security-Policy) can
    // exceed the URL buffer. Discard only unused header values, without
    // allocating more SRAM or accepting truncated framing/redirect fields.
    if(state_!=State::Headers || !status_)return false;
    line_[used_]=0;
    char* colon=std::strchr(line_,':');if(!colon)return false;
    *colon=0;
    return header_name(line_) && !ci_equal(line_,"Content-Length") &&
        !ci_equal(line_,"Transfer-Encoding") && !ci_equal(line_,"Content-Encoding") &&
        !ci_equal(line_,"Location");
}
bool Response::feed(const std::uint8_t* data,std::size_t size) {
    if(error_)return false;
    while(size) {
        if(done_)return redirect()?true:fail("EXTRA HTTP BODY");
        if(state_==State::Body || state_==State::ChunkData) {
            std::size_t n=size;
            if(state_==State::ChunkData || has_length_)n=std::min<std::size_t>(size,remaining_);
            if(!emit(data,n))return false;
        data+=n;size-=n;
            if(state_==State::ChunkData || has_length_) {
                remaining_-=static_cast<std::uint32_t>(n);
                if(!remaining_) { if(state_==State::ChunkData)state_=State::ChunkCr;else done_=true; }
            }
            continue;
        }
        const auto byte=*data++;--size;
        if(state_==State::ChunkCr) { if(byte!='\r')return fail("INVALID CHUNK END");
        state_=State::ChunkLf;continue; }
        if(state_==State::ChunkLf) { if(byte!='\n')return fail("INVALID CHUNK END");
        state_=State::ChunkSize;continue; }
        if(state_!=State::ChunkSize && ++header_bytes_>16384)return fail("HTTP HEADERS TOO LARGE");
        if(cr_) {
            if(byte!='\n')return fail("INVALID HTTP LINE END");
        cr_=false;line_[used_]=0;
            if(!discard_line_ && !line())return false;
        used_=0;discard_line_=false;continue;
        }
        if(byte=='\r') {cr_=true;continue;}
        if(byte=='\n' || !byte || (byte<32 && byte!='\t') || byte==127)return fail("INVALID HTTP BYTE");
        if(discard_line_)continue; // Still count total bytes and validate CRLF/control bytes above.
        if(used_+1>=sizeof(line_)) {
            if(!discard_long_header())return fail("HTTP LINE TOO LONG");
            discard_line_=true;continue;
        }
        line_[used_++]=static_cast<char>(byte);
    }
    return !error_;
}
bool Response::eof() {
    if(error_)return false;
    if(done_)return true;
    if(state_==State::Body && !has_length_ && !chunked_) {done_=true;return true;}
    return fail("TRUNCATED HTTP RESPONSE");
}
bool parse_version(const char* text,Version& out) {
    if(!text || !*text)return false;
    out={};unsigned count=0;
    while(*text) {
        if(count==3)return false;
        const char* start=text;std::uint32_t n=0;
        while(*text>='0' && *text<='9') {if(n>(UINT32_MAX-9)/10)return false;
        n=n*10+*text++-'0';}
        if(text==start || (text-start>1 && *start=='0'))return false;
        out.parts[count++]=n;
        if(!*text)break;
        if(*text++!='.' || !*text)return false;
    }
    return count>=2;
}
int compare_version(const Version& a,const Version& b) {
    for(unsigned i=0;i<3;++i)if(a.parts[i]!=b.parts[i])return a.parts[i]<b.parts[i]?-1:1;
    return 0;
}
std::int64_t utc_epoch(int year,int month,int day,int hour,int minute,int second,int timezone) {
    const auto leap=[](int y){return y%4==0 && (y%100!=0 || y%400==0);};
    static const unsigned days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if(year<2024 || year>2099 || month<1 || month>12 || day<1 ||
        day>int(days[month-1]+(month==2 && leap(year))) || hour<0 || hour>23 ||
        minute<0 || minute>59 || second<0 || second>59 || timezone<-720 || timezone>840)return -1;
    std::int64_t total=0;
    for(int y=1970;y<year;++y)total+=365+leap(y);
    for(int m=1;m<month;++m)total+=days[m-1]+(m==2 && leap(year));
    return (total+day-1)*86400+hour*3600+minute*60+second-timezone*60;
}
namespace {
// Small bounded JSON reader; unknown values are parsed, never substring-searched.
struct Json {
    enum Kind { Object,Array,String,Number,Boolean,Null };
    struct Token { std::uint16_t start=0,end=0,next=0;Kind kind=Null; } token[128];
    const char* data;std::size_t length,pos=0;unsigned count=0;
    void space() {while(pos<length&&(data[pos]==' '||data[pos]=='\r'||data[pos]=='\n'||data[pos]=='\t'))++pos;}
    bool string(char* out,std::size_t capacity,std::size_t& at) const {
        if(at>=length || data[at++]!='"')return false;
        std::size_t written=0;
        while(at<length) {
            unsigned char c=data[at++];if(c=='"'){if(out)out[written]=0;return true;}
            if(c<32)return false;
            if(c=='\\') {
                if(at>=length)return false;
        c=data[at++];
                if(c=='u') {
                    unsigned value=0;
                    for(unsigned i=0;i<4;++i) {
                        if(at>=length)return false;
        char h[2]={data[at++],0};std::uint32_t v;
                        if(!number(h,v,16))return false;
        value=value*16+v;
                    }
                    // Feed fields are ASCII. Reject embedded NUL, controls,
                    // surrogates and Unicode rather than aliasing key names.
                    if(value<32 || value>=127)return false;
        c=static_cast<unsigned char>(value);
                } else if(c!='"' && c!='\\' && c!='/')return false;
            }
            if(out) {if(written+1>=capacity || c>=127)return false;
        out[written++]=static_cast<char>(c);}
        }
        return false;
    }
    bool text(unsigned i,char* out,std::size_t capacity) const {
        if(i>=count || token[i].kind!=String)return false;
        std::size_t at=token[i].start;return string(out,capacity,at);
    }
    bool value(unsigned depth=0) {
        space();if(depth>4 || pos>=length || count>=128)return false;
        const unsigned index=count++;auto& t=token[index];t.start=static_cast<std::uint16_t>(pos);
        char c=data[pos];
        if(c=='{' || c=='[') {
            t.kind=c=='{'?Object:Array;++pos;space();const char closing=c=='{'?'}':']';
            if(pos<length && data[pos]==closing)++pos;
            else while(true) {
                if(c=='{') {
                    space();if(pos>=length || data[pos]!='"')return false;
                    const unsigned key=count;if(!value(depth+1))return false;
                    char name[64],previous[64];if(!text(key,name,sizeof(name)))return false;
                    for(unsigned i=index+1;i<key;) {
                        if(!text(i,previous,sizeof(previous)) || equal(name,previous))return false;
                        i=token[i+1].next;
                    }
                    space();if(pos>=length || data[pos++]!=':')return false;
                }
                if(!value(depth+1))return false;
        space();if(pos>=length)return false;
                if(data[pos]==closing){++pos;break;}
                if(data[pos++]!=',')return false;
            }
        } else if(c=='"') {t.kind=String;if(!string(nullptr,0,pos))return false;}
        else if(c=='-' || (c>='0'&&c<='9')) {
            t.kind=Number;if(c=='-')++pos;if(pos>=length)return false;
            if(data[pos]=='0')++pos;
            else {if(data[pos]<'1'||data[pos]>'9')return false;
        while(pos<length&&data[pos]>='0'&&data[pos]<='9')++pos;}
            if(pos<length&&data[pos]=='.'){++pos;const auto first=pos;while(pos<length&&data[pos]>='0'&&data[pos]<='9')++pos;if(first==pos)return false;}
            if(pos<length&&(data[pos]=='e'||data[pos]=='E')){++pos;if(pos<length&&(data[pos]=='+'||data[pos]=='-'))++pos;const auto first=pos;while(pos<length&&data[pos]>='0'&&data[pos]<='9')++pos;if(first==pos)return false;}
        } else {
            const char* literal=c=='t'?"true":c=='f'?"false":c=='n'?"null":"";
            const auto size=std::strlen(literal);if(!size||size>length-pos||std::memcmp(data+pos,literal,size))return false;
            t.kind=c=='n'?Null:Boolean;pos+=size;
        }
        t.end=static_cast<std::uint16_t>(pos);t.next=static_cast<std::uint16_t>(count);return true;
    }
    unsigned member(unsigned object,const char* name) const {
        if(object>=count || token[object].kind!=Object)return count;
        for(unsigned i=object+1;i<token[object].next;) {
            char key[64];if(!text(i,key,sizeof(key)))return count;
            if(equal(key,name))return i+1;
        i=token[i+1].next;
        }
        return count;
    }
    bool field(unsigned object,const char* name,char* out,std::size_t capacity) const {return text(member(object,name),out,capacity);}
    bool integer(unsigned object,const char* name,std::uint32_t& out) const {
        const auto i=member(object,name);if(i>=count||token[i].kind!=Number)return false;
        const auto n=static_cast<std::size_t>(token[i].end-token[i].start);char digits[16];if(n>=sizeof(digits))return false;
        std::memcpy(digits,data+token[i].start,n);digits[n]=0;return number(digits,out);
    }
    bool boolean(unsigned object,const char* name,bool expected) const {
        const auto i=member(object,name);return i<count&&token[i].kind==Boolean&&data[token[i].start]==(expected?'t':'f');
    }
};
}
const char* parse_manifest(const char* data,std::size_t size,Channel channel,Manifest& out,EncryptedMetadata* encryption) {
    if(!data || !size || size>max_manifest)return "MANIFEST SIZE LIMIT";
    std::unique_ptr<Json> storage(new(std::nothrow) Json{{},data,size});
    if(!storage)return "MANIFEST MEMORY UNAVAILABLE";
    auto& json=*storage;if(!json.value())return "INVALID MANIFEST JSON";
    json.space();if(json.pos!=size || json.token[0].kind!=Json::Object)return "INVALID MANIFEST JSON";
    char field[80];
    if(!json.field(0,"schema",field,sizeof(field)))return "UNSUPPORTED MANIFEST SCHEMA";
    const bool encrypted=equal(field,"cpb-update-v3");
    if(!encrypted && !equal(field,"cpb-update-v2"))return "UNSUPPORTED MANIFEST SCHEMA";
    if(encrypted && (channel!=Channel::Development || !encryption))return "ENCRYPTED DEVELOPMENT REQUIRED";
    if(!encrypted && json.member(0,"encryption")<json.count)return "UNSUPPORTED ENCRYPTION POLICY";
    if(!json.field(0,"channel",field,sizeof(field)) || !equal(field,channel==Channel::Stable?"stable":"development"))return "WRONG UPDATE CHANNEL";
    if(!json.field(0,"board",field,sizeof(field)) || !equal(field,"pico2_w"))return "INCOMPATIBLE BOARD";
    if(!json.boolean(0,"prerelease",channel==Channel::Development))return "INVALID RELEASE STATUS";
    if(json.member(0,"signature_required")<json.count)return "UNSUPPORTED SIGNATURE POLICY";
    if(!json.field(0,"algorithm",field,sizeof(field)) || !equal(field,"Ed25519"))return "SIGNATURE REQUIRED";
    if(!json.field(0,"key_id",field,sizeof(field)) || !equal(field,signing_key_id))return "UNKNOWN SIGNING KEY";
    std::unique_ptr<Manifest> parsed_storage(new(std::nothrow) Manifest);
    if(!parsed_storage)return "MANIFEST MEMORY UNAVAILABLE";
    auto& candidate=*parsed_storage;candidate.channel=channel;Version parsed;
    if(!json.field(0,"version",candidate.version,sizeof(candidate.version)) || !parse_version(candidate.version,parsed) ||
        !json.integer(0,"build",candidate.build) || !candidate.build)return "INVALID VERSION / BUILD";
    std::uint8_t source[20];
    if(!json.field(0,"source_sha",candidate.source_sha,sizeof(candidate.source_sha)) || !hex(candidate.source_sha,source,20))return "INVALID SOURCE SHA";
    const auto uf2=json.member(0,"uf2");
    if(!json.field(uf2,"name",candidate.name,sizeof(candidate.name)) ||
        !json.field(uf2,"url",candidate.url,sizeof(candidate.url)) || !release_asset_url(candidate.url,channel) ||
        !equal(std::strrchr(candidate.url,'/')+1,candidate.name))return "INVALID UF2 URL / NAME";
    const auto n=std::strlen(candidate.name);const char* extension=encrypted?".uf2.enc":".uf2";
    if(n<=std::strlen(extension) || std::strcmp(candidate.name+n-std::strlen(extension),extension))return "INVALID UF2 NAME";
    if(!json.integer(uf2,"bytes",candidate.bytes) || !candidate.bytes || candidate.bytes>max_uf2 || candidate.bytes%512)return "INVALID UF2 SIZE";
    if(!json.field(uf2,"sha256",field,sizeof(field)) || !hex(field,candidate.digest,32))return "INVALID UF2 SHA256";
    // Exact deterministic encoding, independently implemented by the publisher.
    // JSON whitespace/order and escaped ASCII do not affect its meaning.
    struct SignedInput {
        char message[6144],encoded[129],envelopes[112*development_recipients*2+1],nonce[9],cipher_hash[65];
        std::uint8_t signature[64];EncryptedMetadata encryption;
    };
    std::unique_ptr<SignedInput> signed_input(new(std::nothrow) SignedInput);
    if(!signed_input)return "SIGNATURE MEMORY UNAVAILABLE";
    if(!json.field(0,"signature",signed_input->encoded,sizeof(signed_input->encoded)) ||
       !hex(signed_input->encoded,signed_input->signature,64))return "INVALID SIGNATURE ENCODING";
    // Hashes are normalized to lowercase; all other strings have been bounded
    // and checked by the parser. No signed field may contain a line delimiter.
    char digest_hex[65];
    static constexpr char digits[]="0123456789abcdef";
    for(unsigned i=0;i<32;++i){digest_hex[2*i]=digits[candidate.digest[i]>>4];digest_hex[2*i+1]=digits[candidate.digest[i]&15];}
    digest_hex[64]=0;
    for(char& c:candidate.source_sha)if(c>='A'&&c<='F')c+=32;
    int message_size=std::snprintf(signed_input->message,sizeof(signed_input->message),
        "%s\nEd25519\n%s\n%s\npico2_w\n%s\n%lu\n%s\n%s\n%s\n%s\n%lu\n%s\n",
        encrypted?"cpb-update-v3":"cpb-update-v2",signing_key_id,channel==Channel::Development?"development":"stable",candidate.version,
        static_cast<unsigned long>(candidate.build),channel==Channel::Development?"true":"false",
        candidate.source_sha,candidate.name,candidate.url,static_cast<unsigned long>(candidate.bytes),digest_hex);
    if(message_size<0 || std::size_t(message_size)>=sizeof(signed_input->message))return "SIGNED MESSAGE TOO LARGE";
    if(encrypted) {
        auto& e=signed_input->encryption;const auto object=json.member(0,"encryption");
        if(!json.field(object,"suite",field,sizeof(field)) || !equal(field,development_suite) ||
           !json.integer(object,"bytes",e.bytes) || e.bytes!=candidate.bytes+16*((candidate.bytes+development_chunk-1)/development_chunk) ||
           !json.field(object,"sha256",signed_input->cipher_hash,sizeof(signed_input->cipher_hash)) || !hex(signed_input->cipher_hash,e.digest,32) ||
           !json.field(object,"nonce",signed_input->nonce,sizeof(signed_input->nonce)) || !hex(signed_input->nonce,e.nonce,4) ||
           !json.field(object,"recipients",signed_input->envelopes,sizeof(signed_input->envelopes)))return "INVALID ENCRYPTED METADATA";
        const auto len=std::strlen(signed_input->envelopes);
        if(!len || len%224 || !hex(signed_input->envelopes,e.recipients,len/2))return "INVALID RECIPIENT ENVELOPE";
        e.recipients_size=len/2;
        for(std::size_t i=112;i<e.recipients_size;i+=112)
            if(std::memcmp(e.recipients+i-112,e.recipients+i,32)>=0)return "DUPLICATE / UNSORTED RECIPIENT";
        // Encryption hex fields use a single canonical lowercase representation.
        for(const char* text:{signed_input->cipher_hash,signed_input->nonce,signed_input->envelopes})
            for(const char* c=text;*c;++c)if(*c>='A'&&*c<='F')return "NONCANONICAL ENCRYPTION HEX";
        const int added=std::snprintf(signed_input->message+message_size,sizeof(signed_input->message)-message_size,
            "%s\n%lu\n%s\n%s\n%s\n",development_suite,static_cast<unsigned long>(e.bytes),
            signed_input->cipher_hash,signed_input->nonce,signed_input->envelopes);
        if(added<0 || std::size_t(message_size+added)>=sizeof(signed_input->message))return "SIGNED MESSAGE TOO LARGE";
        message_size+=added;e.enabled=true;
    }
    if(crypto_ed25519_check(signed_input->signature,signing_public_key,
        reinterpret_cast<const std::uint8_t*>(signed_input->message),std::size_t(message_size)))return "FIRMWARE SIGNATURE INVALID";
    out=candidate;if(encryption)*encryption=signed_input->encryption;return nullptr;
}
Availability assess(const Manifest& target,const char* current_version,std::uint32_t build,Channel channel) {
    Version current,next,floor;parse_version("0.98",floor);
    if(!parse_version(current_version,current) || !parse_version(target.version,next) || compare_version(next,floor)<0)return Availability::Incompatible;
    const int cmp=compare_version(next,current);
    if(cmp<0)return Availability::Downgrade;
    if(cmp>0)return Availability::Update;
    if(target.channel!=channel)return Availability::ChannelSwitch;
    return target.build>build?Availability::Update:target.build==build?Availability::Current:Availability::Downgrade;
}
const char* availability_name(Availability value) {
    switch(value) {
    case Availability::Update:return "UPDATE AVAILABLE";
    case Availability::Current:return "ALREADY CURRENT";
    case Availability::Downgrade:return "DOWNGRADE - BACK UP SD DATA";
    case Availability::ChannelSwitch:return "CHANNEL CHANGE - BACK UP SD DATA";
    case Availability::Incompatible:return "UNVERIFIED DATA / UF2 COMPATIBILITY";
    }
    return "INCOMPATIBLE";
}
bool Integrity::feed(const std::uint8_t* data,std::size_t size) {
    if(finished_ || overflow_ || size>manifest_.bytes-bytes_) {overflow_=true;return false;}
    sha_.update(data,size);bytes_+=static_cast<std::uint32_t>(size);return true;
}
const char* Integrity::finish() {
    if(finished_)return "HASH ALREADY FINALIZED";
        finished_=true;
    if(overflow_ || bytes_!=manifest_.bytes)return "UF2 SIZE MISMATCH";
    unsigned char digest[32];sha_.finish(digest);
    return std::memcmp(digest,manifest_.digest,32)?"UF2 SHA256 MISMATCH":nullptr;
}
}

