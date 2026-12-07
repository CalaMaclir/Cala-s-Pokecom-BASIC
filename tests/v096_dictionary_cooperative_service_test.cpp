#include "kana_dictionary.hpp"
#include "dictionary_preferences.hpp"
#include "kana_dictionary_test_fixture.hpp"
#include "storage.hpp"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace {
bool mounted=true,present=true,leased=false,usb=false,fail_read=false,fail_close=false,fail_validation_window=false;
int fail_allocation_after=-1;
volatile std::size_t opens=0,closes=0,reads=0,bytes=0,seeks=0;
std::size_t ordinary_card_samples=0,fast_card_samples=0;
std::vector<FILE*> handles;
std::string root;
using namespace rmb::kana_dictionary;

struct Trial {
    std::size_t ticks=0,max_bytes=0,max_reads=0,max_candidates=0;
    std::uint32_t checked_candidates=0;
    bool hash=false,contents=false;
};
ChooseProgress tick(Trial& trial) {
    const auto before_bytes=bytes,before_reads=reads;
    const auto progress=step_choose();
    const auto tick_bytes=bytes-before_bytes,tick_reads=reads-before_reads;
    const auto candidates=progress.candidates_checked-trial.checked_candidates;
    assert(tick_bytes<=4096 && tick_reads<=8 && candidates<=32);
    trial.checked_candidates=progress.candidates_checked;
    trial.max_bytes=std::max(trial.max_bytes,tick_bytes);
    trial.max_reads=std::max(trial.max_reads,tick_reads);++trial.ticks;
    trial.max_candidates=std::max<std::size_t>(trial.max_candidates,candidates);
    trial.hash|=progress.phase==ChoosePhase::Hash;
    trial.contents|=progress.phase==ChoosePhase::Contents;
    return progress;
}
ChooseProgress finish(ChooseProgress progress,Trial& trial,const char* retained) {
    while(progress.state==ChooseState::Running) {
        assert(leased && handles.size()==1 && !std::strcmp(selected_filename(),retained));
        progress=tick(trial);assert(trial.ticks<100000);
    }
    assert(!leased && handles.empty());return progress;
}
void write_fixture(const std::vector<unsigned char>& fixture,const char* leaf="SKK_M.CPD") {
    std::ofstream output(root+"/"+leaf,std::ios::binary|std::ios::trunc);
    output.write(reinterpret_cast<const char*>(fixture.data()),fixture.size());
    output.close();assert(output);
    rmb::storage::notify_content_write(("CPB/DICT/"+std::string(leaf)).c_str());
}
struct Wait { unsigned calls=0,stop_after=0;bool hash=false;std::uint32_t first_completed=0,first_candidates=0; };
bool wait_progress(const ChooseProgress& progress,void* context) {
    auto& wait=*static_cast<Wait*>(context);
    assert(progress.state==ChooseState::Running && leased && handles.size()==1);
    if(!wait.calls) { wait.first_completed=progress.completed;wait.first_candidates=progress.candidates_checked; }
    ++wait.calls;wait.hash|=progress.phase==ChoosePhase::Hash || progress.phase==ChoosePhase::Checksum;
    return !wait.stop_after || wait.calls<wait.stop_after;
}
}

void* operator new(std::size_t size,const std::nothrow_t&) noexcept {
    if(fail_validation_window && size>=6144 && size<7000) return nullptr;
    if(fail_allocation_after==0) return nullptr;
    if(fail_allocation_after>0) --fail_allocation_after;
    try { return ::operator new(size); } catch(...) { return nullptr; }
}
namespace rmb::storage {
bool available(){return mounted && !usb;}
bool firmware_owns_card(){return mounted && !usb;}
bool card_present(){++ordinary_card_samples;return present;}
bool card_present_fast(){assert(ordinary_card_samples);++fast_card_samples;return present;}
Owner owner(){return usb?Owner::UsbHost:mounted?Owner::Firmware:Owner::Unavailable;}
bool try_lock(){if(leased || !available())return false;leased=true;return true;}
void unlock(){assert(leased && handles.empty());leased=false;}
}
extern "C" FILE* __real_fopen(const char*,const char*);
extern "C" int __real_fclose(FILE*);
extern "C" std::size_t __real_fread(void*,std::size_t,std::size_t,FILE*);
extern "C" int __real_fseek(FILE*,long,int);
extern "C" FILE* __wrap_fopen(const char* name,const char* mode) {
    if(std::strncmp(name,"/CPB/DICT/",10)) return __real_fopen(name,mode);
    ++opens;assert(leased);
    const auto physical=root+"/"+(name+10);
    auto* file=__real_fopen(physical.c_str(),mode);
    if(file) handles.push_back(file);
    return file;
}
extern "C" int __wrap_fclose(FILE* file) {
    const auto found=std::find(handles.begin(),handles.end(),file);
    const bool tracked=found!=handles.end();
    if(found!=handles.end()) {
        assert(leased);++closes;handles.erase(found);
    }
    const auto result=__real_fclose(file);
    return tracked && fail_close?EOF:result;
}
extern "C" int __wrap_fseek(FILE* file,long offset,int origin) {
    ++seeks;return __real_fseek(file,offset,origin);
}
extern "C" std::size_t __wrap_fread(void* data,std::size_t size,std::size_t count,FILE* file) {
    ++reads;bytes+=size*count;
    assert(leased);
    if(fail_read) return 0;
    return __real_fread(data,size,count,file);
}
extern "C" std::size_t __wrap___fread_chk(void* data,std::size_t capacity,std::size_t size,std::size_t count,FILE* file) {
    assert(!size || count<=capacity/size);return __wrap_fread(data,size,count,file);
}

int main() {
    using namespace rmb;
    char directory[]="/tmp/cpb-ime-coop-XXXXXX";assert(mkdtemp(directory));root=directory;
    const auto m=std::filesystem::path("dictionaries/CPB/DICT/SKK_M.CPD");
    const auto l=std::filesystem::path("optional-dictionaries/CPB/DICT/SKK_L.CPD");
    std::filesystem::copy_file(m,root+"/SKK_M.CPD");
    std::filesystem::copy_file(l,root+"/SKK_L.CPD");
    bind_sd_service();assert(opens==0 && choose_progress().state==ChooseState::Idle);
    Page page;assert(search("にほんご",0,page)==Status::Ready);
    assert(!std::strcmp(page.text[0],"日本語") && !leased && handles.empty());
    const Page original=page;

    auto before_bytes=bytes,before_opens=opens,before_closes=closes;
    auto progress=start_choose("SKK_L.CPD");
    assert(progress.state==ChooseState::Running && leased && handles.size()==1);
    assert(bytes==before_bytes && opens==before_opens+1);
    assert(!std::strcmp(selected_filename(),"SKK_M.CPD"));
    assert(search("にほんご",0,page)==Status::Busy && !std::memcmp(&page,&original,sizeof(page)));
    CatalogEntry items[2];assert(catalog(items,2)==2);
    assert(items[0].availability==Availability::Busy && items[0].selected);
    assert(bytes==before_bytes && opens==before_opens+1);
    assert(start_choose("SKK_M.CPD").status==Status::Busy);
    assert(choose("SKK_L.CPD")==Status::Busy && choose_progress().state==ChooseState::Running);
    select("MISSING.CPD");assert(!std::strcmp(selected_filename(),"SKK_M.CPD"));
    Trial cancelled;
    for(unsigned i=0;i<5;++i) assert(tick(cancelled).state==ChooseState::Running);
    cancel_choose();assert(choose_progress().state==ChooseState::Cancelled);
    assert(!leased && handles.empty() && closes==before_closes+1);
    const auto after_cancel_bytes=bytes;
    cancel_choose();assert(step_choose().state==ChooseState::Cancelled && bytes==after_cancel_bytes);
    assert(search("にほんご",0,page)==Status::Ready && bytes-after_cancel_bytes<20000);
    assert(!std::memcmp(&page,&original,sizeof(page)));

    before_bytes=bytes;const auto before_reads=reads,before_seeks=seeks;
    const auto before_ordinary_card=ordinary_card_samples,before_fast_card=fast_card_samples;
    const auto started=std::chrono::steady_clock::now();
    Trial large;
    progress=finish(start_choose("SKK_L.CPD"),large,"SKK_M.CPD");
    const auto elapsed=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-started).count();
    assert(progress.state==ChooseState::Ready && progress.status==Status::Ready && progress.trusted && large.hash);
    assert(bytes-before_bytes>=std::filesystem::file_size(l));
    assert(!std::strcmp(selected_filename(),"SKK_L.CPD"));
    assert(ordinary_card_samples-before_ordinary_card==2 && fast_card_samples-before_fast_card==large.ticks);

    std::printf("COOPERATIVE_SERVICE_METRIC {\"dictionary\":\"L\",\"reads\":%zu,\"seeks\":%zu,\"bytes\":%zu,\"ticks\":%zu,\"max_tick_bytes\":%zu,\"max_tick_reads\":%zu,\"host_us\":%lld,\"hardware\":\"NOT_RUN\"}\n",
        reads-before_reads,seeks-before_seeks,bytes-before_bytes,large.ticks,large.max_bytes,large.max_reads,static_cast<long long>(elapsed));
    assert(search("こう",0,page)==Status::Ready && page.total>200);
    const Page large_page=page;
    before_bytes=bytes;Trial repeat;
    assert(finish(start_choose("SKK_L.CPD"),repeat,"SKK_L.CPD").state==ChooseState::Ready);
    assert(bytes-before_bytes>=std::filesystem::file_size(l)); // No session hash-result reuse.
    assert(search("こう",0,page)==Status::Ready);

    fail_close=true;Trial close_failure;
    progress=finish(start_choose("SKK_M.CPD"),close_failure,"SKK_L.CPD");
    fail_close=false;
    assert(progress.status==Status::IoError && !std::strcmp(selected_filename(),"SKK_L.CPD"));
    assert(!leased && handles.empty());

    // Every required nothrow allocation can fail without publishing a reader.
    for(int failure=0;failure<4;++failure) {
        fail_allocation_after=failure;
        progress=start_choose("SKK_M.CPD");
        if(progress.state==ChooseState::Running) progress=step_choose();
        fail_allocation_after=-1;
        assert(progress.state==ChooseState::Failed && progress.status==Status::NoMemory);
        assert(!leased && handles.empty() && !std::strcmp(selected_filename(),"SKK_L.CPD"));
        const auto warm_bytes=bytes;
        assert(search("こう",0,page)==Status::Ready && bytes-warm_bytes<20000);
        assert(!std::memcmp(&page,&large_page,sizeof(page)));
    }

    progress=start_choose("SKK_M.CPD");assert(progress.state==ChooseState::Running);
    before_bytes=bytes;storage::invalidate_media_cache();
    assert(step_choose().status==Status::Unavailable && bytes==before_bytes && !leased && handles.empty());
    assert(!std::strcmp(selected_filename(),"SKK_L.CPD") && validation_required());
    assert(search("こう",0,page)==Status::Ready);
    progress=start_choose("SKK_M.CPD");assert(progress.state==ChooseState::Running);
    before_bytes=bytes;usb=true;
    assert(step_choose().status==Status::Busy && bytes==before_bytes && !leased && handles.empty());
    usb=false;assert(search("こう",0,page)==Status::Ready);
    progress=start_choose("SKK_M.CPD");assert(progress.state==ChooseState::Running);
    before_bytes=bytes;present=false;
    assert(step_choose().status==Status::Unavailable && bytes==before_bytes && !leased && handles.empty());
    present=true;assert(validation_required() && search("こう",0,page)==Status::Ready);

    progress=start_choose("SKK_M.CPD");assert(progress.state==ChooseState::Running);
    fail_read=true;assert(step_choose().status==Status::Invalid);fail_read=false;
    assert(!leased && handles.empty() && !validation_required());
    assert(!std::strcmp(selected_filename(),"SKK_L.CPD"));

    // Same length, header and generation: actual payload bytes are hashed.
    {std::fstream file(root+"/SKK_L.CPD",std::ios::binary|std::ios::in|std::ios::out);file.seekp(100);file.put('\xff');}
    Trial corrupt;progress=finish(start_choose("SKK_L.CPD"),corrupt,"SKK_L.CPD");
    assert(progress.status==Status::Invalid && validation_required());
    assert(!std::memcmp(&page,&large_page,sizeof(page)));
    assert(search("こう",0,page)==Status::Invalid && !std::memcmp(&page,&large_page,sizeof(page)));
    std::filesystem::copy_file(l,root+"/SKK_L.CPD",std::filesystem::copy_options::overwrite_existing);
    assert(search("こう",0,page)==Status::Ready);

    // Cancelling a same-file recheck cannot re-enable its old validation when
    // the payload changed without a header/size/generation change.
    {std::fstream file(root+"/SKK_L.CPD",std::ios::binary|std::ios::in|std::ios::out);file.seekp(100);file.put('\xff');}
    assert(start_choose("SKK_L.CPD").state==ChooseState::Running);
    cancel_choose();assert(validation_required() && !leased && handles.empty());
    assert(!std::memcmp(&page,&large_page,sizeof(page)));
    assert(search("こう",0,page)==Status::Invalid && !std::memcmp(&page,&large_page,sizeof(page)));
    std::filesystem::copy_file(l,root+"/SKK_L.CPD",std::filesystem::copy_options::overwrite_existing);
    assert(search("こう",0,page)==Status::Ready);

    {std::fstream file(root+"/SKK_L.CPD",std::ios::binary|std::ios::in|std::ios::out);file.seekp(100);file.put('\xff');}
    fail_allocation_after=2; // Job + replacement succeed; Validator handle fails after FILE open.
    assert(start_choose("SKK_L.CPD").status==Status::NoMemory);fail_allocation_after=-1;
    assert(validation_required() && !leased && handles.empty());
    assert(!std::strcmp(selected_filename(),"SKK_L.CPD") && !std::memcmp(&page,&large_page,sizeof(page)));
    assert(search("こう",0,page)==Status::Invalid);
    std::filesystem::copy_file(l,root+"/SKK_L.CPD",std::filesystem::copy_options::overwrite_existing);
    assert(search("こう",0,page)==Status::Ready);

    // Unknown/custom first-use validation keeps the full cancellable lifecycle.
    // Known M/L now use certified blocks and need no full-file foreground wait.
    std::vector<std::string> automatic_candidates;
    for(unsigned i=0;i<1000;++i) automatic_candidates.push_back("候補"+std::to_string(i));
    const auto automatic_fixture=dictionary_test_fixture::build({{"こう",automatic_candidates},{"にほんご",{"日本語"}}});
    write_fixture(automatic_fixture,"SKK_L.CPD");
    storage::invalidate_media_cache();Wait wait{0,6,false};const Page retained=page;
    {
        ValidationWaitScope scope(wait_progress,&wait);
        assert(search("こう",0,page)==Status::Cancelled);
        assert(wait.calls==6 && wait.hash && !leased && handles.empty());
        assert(!std::memcmp(&page,&retained,sizeof(page)));
        Wait nested;
        {ValidationWaitScope nested_scope(wait_progress,&nested);assert(validation_wait_context==&nested);}
        assert(validation_wait_context==&wait);
    }
    assert(!validation_wait_callback && !validation_wait_context);
    wait={};
    {ValidationWaitScope scope(wait_progress,&wait);assert(search("こう",0,page)==Status::Ready);}
    assert(wait.calls>1 && wait.hash && !leased && handles.empty());

    // Unknown/custom CPBDICT v1 receives CRC and the full production validator.
    std::vector<std::string> candidates;
    for(unsigned i=0;i<80;++i) candidates.push_back("候補"+std::to_string(i));
    auto fixture=dictionary_test_fixture::build({{"こう",candidates},{"たb",{"食"}},{"にほんご",{"日本語"}}});
    write_fixture(fixture);Trial custom;
    progress=finish(start_choose("SKK_M.CPD"),custom,"SKK_L.CPD");
    assert(progress.state==ChooseState::Ready && !progress.trusted && custom.contents && custom.max_candidates==32);
    assert(search("たべる",0,page)==Status::Ready && !std::strcmp(page.text[0],"食べる"));
    fail_validation_window=true;Trial full_fallback;
    progress=finish(start_choose("SKK_M.CPD"),full_fallback,"SKK_M.CPD");
    fail_validation_window=false;
    assert(progress.state==ChooseState::Ready && !progress.trusted && full_fallback.contents);
    assert(full_fallback.checked_candidates==82 && full_fallback.max_candidates<=32);
    std::printf("COOPERATIVE_FULL_VALIDATION_METRIC {\"candidates_checked\":%u,\"ticks\":%zu,\"max_tick_bytes\":%zu,\"max_tick_reads\":%zu,\"max_tick_candidates\":%zu,\"temporary_windows_failed\":true,\"hardware\":\"NOT_RUN\"}\n",
        full_fallback.checked_candidates,full_fallback.ticks,full_fallback.max_bytes,full_fallback.max_reads,full_fallback.max_candidates);
    assert(search("たべる",0,page)==Status::Ready && !std::strcmp(page.text[0],"食べる"));
    const Page custom_page=page;
    auto malformed=fixture;malformed.back()=0xff;dictionary_test_fixture::checksum(malformed);write_fixture(malformed);
    Trial malformed_trial;progress=finish(start_choose("SKK_M.CPD"),malformed_trial,"SKK_M.CPD");
    assert(progress.status==Status::Invalid && !progress.trusted && malformed_trial.contents);
    assert(!std::memcmp(&page,&custom_page,sizeof(page)));
    assert(search("たべる",0,page)==Status::Invalid);
    write_fixture(dictionary_test_fixture::build({{"にほんご",{"日本語"}}}));
    Trial legacy;assert(finish(start_choose("SKK_M.CPD"),legacy,"SKK_M.CPD").state==ChooseState::Ready);
    assert(search("にほんご",0,page)==Status::Ready && !std::strcmp(page.text[0],"日本語"));
    assert(search("たべる",0,page)==Status::NotFound);

    // Idle preparation holds no FILE/lease between ticks and can hand the
    // already hashed prefix to foreground conversion without restarting.
    write_fixture(automatic_fixture,"SKK_L.CPD");
    select("SKK_L.CPD");idle_preparation_allowed=true;
    for(int i=0;i<5;++i) { prepare_idle();assert(!leased && handles.empty()); }
    assert(preparation_state()==PreparationState::Preparing);
    const auto prepared_bytes=bytes;
    assert(storage::try_lock());storage::unlock(); // Read-only SD work can run.
    prepare_idle();assert(bytes>prepared_bytes && !leased && handles.empty());
    const auto prepared_prefix=choose_progress().completed;
    const auto prepared_candidates=choose_progress().candidates_checked;
    Wait handoff;
    {ValidationWaitScope scope(wait_progress,&handoff);assert(search("にほんご",0,page)==Status::Ready);}
    assert(handoff.first_completed==prepared_prefix && handoff.first_candidates==prepared_candidates && (prepared_prefix>0 || prepared_candidates>0));
    assert(preparation_state()==PreparationState::Ready && !leased && handles.empty());
    storage::notify_content_write();
    const auto snapshot_bytes=bytes,snapshot_opens=opens;
    assert(preparation_state()==PreparationState::Unprepared && validation_required());
    assert(bytes==snapshot_bytes && opens==snapshot_opens); // Read-only diagnostics.
    for(int i=0;i<3;++i)prepare_idle();
    const auto before_mutation=bytes;
    storage::notify_content_write();prepare_idle();
    assert(bytes>before_mutation && choose_progress().completed<=4096);
    Wait idle_cancel{0,2,false};
    { ValidationWaitScope scope(wait_progress,&idle_cancel);assert(search("こう",0,page)==Status::Cancelled); }
    const auto cancelled_bytes=bytes;
    for(int i=0;i<5;++i)prepare_idle();
    assert(bytes==cancelled_bytes && preparation_state()==PreparationState::Cancelled);
    storage::invalidate_media_cache();prepare_idle();assert(!leased && handles.empty());
    usb=true;prepare_idle();assert(!leased && handles.empty());usb=false;
    storage::invalidate_media_cache();prepare_idle();assert(preparation_state()==PreparationState::Preparing);
    suspend_preparation();assert(!leased && handles.empty());
    // Reset/media change followed by conversion before any idle tick.
    storage::invalidate_media_cache();
    Wait immediate_cancel{0,2,false};
    {ValidationWaitScope scope(wait_progress,&immediate_cancel);assert(search("こう",0,page)==Status::Cancelled);}
    const auto first_cancel_bytes=bytes;
    assert(preparation_state()==PreparationState::Cancelled);
    for(int i=0;i<5;++i)prepare_idle();
    assert(bytes==first_cancel_bytes && !leased && handles.empty());
    Wait immediate_retry;
    {ValidationWaitScope scope(wait_progress,&immediate_retry);assert(search("こう",0,page)==Status::Ready);}
    assert(preparation_state()==PreparationState::Ready);
    const auto foreground_ready_bytes=bytes;
    prepare_idle();assert(bytes==foreground_ready_bytes); // No duplicate validation.
    idle_preparation_allowed=false;
    std::puts("Stage 3 idle preparation: close/unlock ticks, read lease, same-job handoff, mutation restart, cancel latch, USB/media/sleep PASS");
    assert(!leased && handles.empty());std::filesystem::remove_all(root);
    std::puts("Cooperative production dictionary service: bounded ticks / cancel / leases / media / failure / trusted payload / custom full validation PASS; hardware NOT_RUN");
}
