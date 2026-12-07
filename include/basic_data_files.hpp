#pragma once
#include "storage.hpp"
#include "file_path.hpp"
#include "program_file_guard.hpp"
#include "safe_file.hpp"
#include "typed_numeric.hpp"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>

namespace rmb {
#ifdef RMB_OPTIMIZER_TEST
inline const char* basic_data_root="/";
#else
inline constexpr const char* basic_data_root="/";
#endif
// Foreground-only owner of up to four handles and one existing storage lease.
// OUTPUT uses the common transactional writer. APPEND flushes at CLOSE;
// append records already written cannot be rolled back after a failure.
class BasicDataFiles {
    struct File {
        FILE* input=nullptr;
        SafeFileWriter* output=nullptr;
        char name[file_paths::capacity]={};
        unsigned mode=0; // 1 INPUT, 2 OUTPUT, 3 APPEND
        bool failed=false;
    };
    File files_[4]{};
    bool lease_=false;
    const char* error_=nullptr;
    bool check(int number,unsigned operation=0) {
        error_=nullptr;
        if(number<1||number>4){error_="BAD FILE NUMBER";return false;}
        auto& f=files_[number-1];
        if(!f.mode){error_="FILE NOT OPEN";return false;}
        if(storage::owner()!=storage::Owner::Firmware){error_="SD CARD OWNERSHIP ERROR";return false;}
        if(operation==1&&f.mode!=1){error_="FILE NOT OPEN FOR INPUT";return false;}
        if(operation==2&&f.mode==1){error_="FILE NOT OPEN FOR OUTPUT";return false;}
        if(f.failed){error_="FILE I/O ERROR";return false;}
        return true;
    }
    void release_if_idle() {
        for(const auto& f:files_)if(f.mode)return;
        if(lease_){storage::unlock();lease_=false;}
    }
public:
    ~BasicDataFiles(){finish(false);}
    BasicDataFiles()=default;
    BasicDataFiles(const BasicDataFiles&)=delete;
    BasicDataFiles& operator=(const BasicDataFiles&)=delete;
    const char* error() const {return error_?error_:"FILE I/O ERROR";}
    [[gnu::noinline]] bool open(const char* name,unsigned mode,int number) {
        error_=nullptr;
        if(number<1||number>4){error_="BAD FILE NUMBER";return false;}
        if(mode<1||mode>3){error_="BAD FILE MODE";return false;}
        auto& f=files_[number-1];
        if(f.mode){error_="FILE ALREADY OPEN";return false;}
        char normalized[file_paths::capacity];
        if(!file_paths::normalize(name,normalized,sizeof(normalized))||
           !program_files::visible_for_transfer(normalized)||
           program_files::in_use(normalized)) {error_="BAD OR PROTECTED FILENAME";return false;}
        const auto* leaf=file_paths::basename(normalized);
        for(int i=1;i<=4;++i) {
            char reserved[24];std::snprintf(reserved,sizeof(reserved),"BASIC%d.TMP",i);
            if(file_paths::same(leaf,reserved)){error_="PROTECTED STAGING FILE";return false;}
            std::snprintf(reserved,sizeof(reserved),"BASIC%d.BAK",i);
            if(file_paths::same(leaf,reserved)){error_="PROTECTED STAGING FILE";return false;}
        }
        for(const auto& other:files_)if(other.mode&&file_paths::same(other.name,normalized)) {
            error_="FILE ALREADY OPEN";return false;
        }
        if(!lease_) {
            if(storage::owner()!=storage::Owner::Firmware){error_="SD CARD OWNED BY USB HOST";return false;}
            if(!storage::init()||!storage::try_lock()){error_=storage::last_error();return false;}
            lease_=true;
        }
        char path[192];
        if(!file_paths::physical(basic_data_root,normalized,path,sizeof(path))) {
            error_="BAD FILENAME";release_if_idle();return false;
        }
        if(mode==2) {
            f.output=new(std::nothrow) SafeFileWriter;
            if(!f.output){error_="OUT OF MEMORY";release_if_idle();return false;}
            char staging[16];std::snprintf(staging,sizeof(staging),"BASIC%d",number);
            if(!f.output->open(normalized,staging,basic_data_root)) {
                error_=f.output->error();delete f.output;f.output=nullptr;release_if_idle();return false;
            }
        } else {
            f.input=std::fopen(path,mode==1?"rb":"ab");
            if(!f.input){error_=errno==ENOENT?"FILE NOT FOUND":"SD OPEN ERROR";release_if_idle();return false;}
        }
        f.mode=mode;std::strcpy(f.name,normalized);return true;
    }
    [[gnu::noinline]] bool close(int number,bool commit=true) {
        error_=nullptr;
        if(number<1||number>4){error_="BAD FILE NUMBER";return false;}
        auto& f=files_[number-1];
        if(!f.mode){error_="FILE NOT OPEN";return false;}
        bool ok=!f.failed;
        if(f.output) {
            if(commit&&ok)ok=f.output->commit();
            if(!ok)error_="SD WRITE ERROR";
            delete f.output;
        }
        if(f.input) {
            if(f.mode==3&&std::fflush(f.input)!=0)ok=false;
            if(std::fclose(f.input)!=0)ok=false;
            if(!ok)error_=f.mode==1?"SD READ ERROR":"SD WRITE ERROR";
        }
        f=File{};release_if_idle();return ok;
    }
    [[gnu::noinline]] bool finish(bool commit) {
        const char* first=nullptr;
        for(int i=1;i<=4;++i)if(files_[i-1].mode&&!close(i,commit)&&!first)first=error();
        release_if_idle();error_=first;return !first;
    }
    [[gnu::noinline]] bool write(int number,const char* text,std::size_t count) {
        if(!check(number,2))return false;
        auto& f=files_[number-1];
        const bool ok=f.output?f.output->write(reinterpret_cast<const std::uint8_t*>(text),count):std::fwrite(text,1,count,f.input)==count;
        if(!ok){f.failed=true;error_="SD WRITE ERROR";}
        return ok;
    }
    [[gnu::noinline]] bool eof(int number,bool& at_end) {
        if(!check(number,1))return false;
        auto& f=files_[number-1];
        const int ch=std::fgetc(f.input);
        if(ch==EOF) {
            if(std::ferror(f.input)){f.failed=true;error_="SD READ ERROR";return false;}
            at_end=true;return true;
        }
        if(std::ungetc(ch,f.input)==EOF){f.failed=true;error_="SD READ ERROR";return false;}
        at_end=false;return true;
    }
    // A complete bounded physical line. Overlong input is consumed and rejected.
    [[gnu::noinline]] bool line(int number,char* output,std::size_t capacity) {
        if(!check(number,1))return false;
        auto& f=files_[number-1];std::size_t n=0;bool any=false,overflow=false;
        int ch=0;
        while((ch=std::fgetc(f.input))!=EOF) {
            any=true;if(ch=='\n')break;
            if(ch=='\r') {const int next=std::fgetc(f.input);if(next!=EOF&&next!='\n')std::ungetc(next,f.input);break;}
            if(ch==0){overflow=true;continue;}
            if(n+1<capacity)output[n++]=char(ch);else overflow=true;
        }
        output[n]=0;
        if(std::ferror(f.input)){f.failed=true;error_="SD READ ERROR";return false;}
        if(overflow){error_="FILE LINE TOO LONG";return false;}
        if(!any&&ch==EOF){error_="INPUT PAST END OF FILE";return false;}
        return true;
    }
};

// Stack-slot snapshots keep earlier CSV/USING String values stable while later
// expressions reuse scratch buffers or a nested FUNCTION modifies a variable.
// Metadata/data are lazy, proportional to live String fields, and RUN-owned.
class BasicFileValues {
    struct Node {Node* next;std::size_t slot;};
    Node* head_=nullptr;
public:
    ~BasicFileValues(){release_from(0);}
    [[gnu::noinline]] const char* save(std::size_t slot,const char* text) {
        const auto bytes=std::strlen(text)+1;
        auto* node=static_cast<Node*>(std::malloc(sizeof(Node)+bytes));
        if(!node)return nullptr;
        node->slot=slot;node->next=head_;head_=node;
        auto* copy=reinterpret_cast<char*>(node+1);std::memcpy(copy,text,bytes);return copy;
    }
    [[gnu::noinline]] void release_from(std::size_t slot) {
        auto** link=&head_;
        while(*link) {auto* node=*link;if(node->slot>=slot){*link=node->next;std::free(node);}else link=&node->next;}
    }
};

// CSV decoding preserves spaces inside quoted fields and rejects extra text.
// CSV INPUT is record based; multiline fields are deliberately rejected.
inline const char* csv_field(const char*& input,char* output,std::size_t capacity,bool& more) {
    std::size_t n=0;const char* p=input;
    while(*p==' '||*p=='\t')++p;
    const bool quoted=*p=='"';
    if(quoted) {
        ++p;bool closed=false;
        while(*p) {
            if(*p=='"') {
                if(p[1]=='"')++p;
                else {++p;closed=true;break;}
            }
            if(n+1>=capacity)return "FILE FIELD TOO LONG";
            output[n++]=*p++;
        }
        if(!closed)return "MALFORMED CSV";
        while(*p==' '||*p=='\t')++p;
        if(*p&&*p!=',')return "MALFORMED CSV";
    } else {
        while(*p&&*p!=',') {
            if(*p=='"')return "MALFORMED CSV";
            if(n+1>=capacity)return "FILE FIELD TOO LONG";
            output[n++]=*p++;
        }
        while(n&&(output[n-1]==' '||output[n-1]=='\t'))--n;
    }
    output[n]=0;more=*p==',';input=p+(more?1:0);return nullptr;
}
inline const char* parse_file_number(const char* text,ValueType type,NumericValue& value) {
    while(*text==' '||*text=='\t')++text;
    if(!*text)return "MALFORMED NUMERIC INPUT";
    char* end=nullptr;errno=0;
    if(type==ValueType::Integer) {
        const auto n=std::strtoll(text,&end,10);
        if(errno==ERANGE||n<INT32_MIN||n>INT32_MAX)return "INTEGER RANGE ERROR";
        value=NumericValue::in(std::int32_t(n));
    } else if(type==ValueType::Double) {
        const auto n=std::strtod(text,&end);
        if((errno==ERANGE&&n==0)||!std::isfinite(n))return "DOUBLE PARSE ERROR";
        value=NumericValue::db(n);
    } else {
        const auto n=std::strtof(text,&end);
        if((errno==ERANGE&&n==0)||!std::isfinite(n))return "SINGLE PARSE ERROR";
        value=NumericValue::sn(n);
    }
    if(end==text)return "MALFORMED NUMERIC INPUT";
    while(*end==' '||*end=='\t')++end;
    return *end?"MALFORMED NUMERIC INPUT":nullptr;
}
} // namespace rmb
