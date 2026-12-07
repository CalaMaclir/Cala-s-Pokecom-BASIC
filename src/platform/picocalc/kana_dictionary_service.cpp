#include "kana_dictionary.hpp"
#include "kana_dictionary_block_reader.hpp"
#include "dictionary_preferences.hpp"
#include "file_path.hpp"
#include "storage.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace rmb::kana_dictionary {
namespace {
// Allocated lazily for the first operation and retained for the session.
// No whole-dictionary SRAM/PSRAM copy.
struct State {
    Dictionary dictionary;
    Page staging;
    std::uint32_t generation=0, content_generation=0;
    const TrustedBlockDictionary* known=nullptr;
    unsigned char coverage[kTrustedCoverageBytes]{};
    std::uint32_t scan=0;
    std::unique_ptr<BlockReader> blocks;
    struct Saved {
        Dictionary dictionary;
        std::uint32_t generation=0,content_generation=0,scan=0;
        const TrustedBlockDictionary* known=nullptr;
        unsigned char coverage[kTrustedCoverageBytes]{};
        bool ready=false;
    } saved[2];
    // Index/key windows plus a two-way value window keep an offset table and
    // its payload together. This adds one 512-byte window, never a dictionary
    // copy; all windows are invalidated for each operation's file identity.
    struct Block { std::uint32_t at=0,length=0;unsigned char data[512]{}; } cache[4];
    unsigned next_value=2;
};
std::unique_ptr<State> state;
char filename[80]="SKK_M.CPD";
Availability selected_availability=Availability::Unverified;
void retain_selected() {
    if(!state) return;
    const auto slot=storage::dictionary_slot(filename);
    if(slot>=2) { state->dictionary.invalidate();return; }
    auto& saved=state->saved[slot];
    state->dictionary.discard_query();saved.dictionary=std::move(state->dictionary);
    saved.generation=state->generation;saved.content_generation=state->content_generation;
    saved.known=state->known;saved.scan=state->scan;
    std::memcpy(saved.coverage,state->coverage,sizeof(saved.coverage));
    saved.ready=selected_availability==Availability::Ready;
    state->dictionary.invalidate();
}
bool restore_selected() {
    if(!state) return false;
    const auto slot=storage::dictionary_slot(filename);if(slot>=2) return false;
    auto& saved=state->saved[slot];
    if(!saved.ready || saved.generation!=storage::media_generation() ||
       saved.content_generation!=storage::dictionary_generation(filename)) return false;
    state->dictionary=std::move(saved.dictionary);saved.ready=false;
    state->generation=saved.generation;state->content_generation=saved.content_generation;
    state->known=saved.known;state->scan=saved.scan;
    std::memcpy(state->coverage,saved.coverage,sizeof(state->coverage));
    selected_availability=Availability::Ready;return true;
}
void invalidate_selected() {
    if(state) { state->dictionary.invalidate();state->known=nullptr;state->scan=0;std::memset(state->coverage,0,sizeof(state->coverage)); }
    selected_availability=Availability::Unverified;
}
void mark_unverified() { selected_availability=Availability::Unverified; }
void invalidate_all() {
    invalidate_selected();
    if(state) for(auto& saved:state->saved) { saved.dictionary.invalidate();saved.ready=false; }
}
struct Lease {
    bool held=storage::try_lock();
    ~Lease() { if(held) storage::unlock(); }
};
struct File {
    FILE* fp=nullptr;
    Reader reader{};
    std::uint32_t position=0;
    bool position_known=false;
    bool cached=true;
    BlockReader* blocks=nullptr;
    const char* guard_leaf=filename;
    std::uint32_t guard_generation=storage::media_generation(),guard_content=storage::dictionary_generation(filename);
    bool admitted() const {
        return storage::firmware_owns_card() && storage::available() && storage::card_present_fast() &&
            guard_generation==storage::media_generation() && guard_content==storage::dictionary_generation(guard_leaf);
    }
    bool close() { auto* closing=fp;fp=nullptr;return !closing || std::fclose(closing)==0; }
    ~File() { (void)close(); }
    bool read_exact(std::uint32_t at,void* output,std::size_t n) {
        if((!position_known || position!=at) && std::fseek(fp,at,SEEK_SET)) { position_known=false;return false; }
        if(std::fread(output,1,n,fp)!=n) { position_known=false;return false; }
        position=at+static_cast<std::uint32_t>(n);position_known=true;return true;
    }
    static bool raw_read(void* context,std::uint32_t at,void* output,std::size_t n) {
        auto* self=static_cast<File*>(context);
        return self->admitted() && at<=self->reader.size && n<=self->reader.size-at && self->read_exact(at,output,n);
    }
    bool read_verified(std::uint32_t at,void* output,std::size_t n) {
        return blocks ? BlockReader::read(blocks,at,output,n) : read_exact(at,output,n);
    }
    static bool read(void* context,std::uint32_t at,void* output,std::size_t n) {
        auto* self=static_cast<File*>(context);
        if(at>self->reader.size || n>self->reader.size-at) return false;
        // The validator accounts every underlying read against its tick
        // budget. Do not inflate its short reads to a service cache window.
        if(!self->cached) return self->read_verified(at,output,n);
        if(n>=512) return self->read_verified(at,output,n);
        // Partition header/index, keys, candidates; adjacent records share one
        // 512-byte window. All windows die with the operation's file lease.
        auto slot=at<self->keys ? 0u : at<self->values ? 1u : state->next_value;
        for(unsigned i=slot<2?slot:2;i<(slot<2?slot+1:4);++i) {
            const auto& cached=state->cache[i];
            if(cached.length && at>=cached.at && at-cached.at<=cached.length && n<=cached.length-(at-cached.at)) {
                if(i>=2) state->next_value=i==2?3:2;
                std::memcpy(output,cached.data+at-cached.at,n);return true;
            }
        }
        auto& block=state->cache[slot];
        if(slot>=2) state->next_value=slot==2?3:2;
        block.at=at;block.length=std::min<std::uint32_t>(512,self->reader.size-at);
        if(!self->read_verified(at,block.data,block.length)) { block.length=0;return false; }
        if(n>block.length) return false;
        std::memcpy(output,block.data,n);return true;
    }
    std::uint32_t keys=0,values=0;
};
struct ChooseJob {
    File file;
    std::unique_ptr<Dictionary> replacement;
    std::unique_ptr<Validator> validator;
    char leaf[80]{};
    std::uint32_t generation=0;
    bool held=false, background=false;
    std::uint32_t content_generation=0;
    ~ChooseJob() {
        // The SD handle must be closed before the validator/reader context is
        // discarded and before USB or another FAT operation can take a lease.
        (void)file.close();
        validator.reset();replacement.reset();
        if(held) storage::unlock();
    }
};
std::unique_ptr<ChooseJob> choose_job;
ChooseProgress last_progress;
PreparationState preparation=PreparationState::Unprepared;
std::uint32_t preparation_generation=0, preparation_content_generation=0;
bool resume_job();
void suspend_preparation_impl();
ChooseProgress start_job(const char* leaf,bool catalog_only);
ChooseProgress step_choose_impl();
void cancel_choose_impl();
Status drain_job(ChooseProgress progress);
void select_impl(const char* leaf) {
    if(choose_job && choose_job->background) suspend_preparation_impl();
    if(choose_job) return;
    if(!leaf || !file_paths::valid_relative(leaf) || std::strchr(leaf,'/') || std::strlen(leaf)+10>=80) return;
    if(file_paths::same(leaf,filename)) return;
    retain_selected();
    std::snprintf(filename,sizeof(filename),"%s",leaf);
    invalidate_selected();(void)restore_selected();
    preparation=PreparationState::Unprepared;
}
struct SearchResult { Status status;bool needs_validation=false; };
SearchResult checked_search(const char* reading,std::uint32_t first,Page& result) {
    if(!storage::available() || !storage::firmware_owns_card() || !storage::card_present()) {
        invalidate_all();
        return {storage::owner()==storage::Owner::UsbHost ? Status::Busy : Status::Unavailable};
    }
    Lease lease;if(!lease.held) return {Status::Busy};
    if(!state) state.reset(new(std::nothrow) State);
    if(!state) return {Status::NoMemory};
    for(auto& block:state->cache) block.length=0;
    char relative[80]{},physical[84]{};
    if(!file_paths::join("CPB/DICT",filename,relative,sizeof(relative)) || !file_paths::physical("/",relative,physical,sizeof(physical))) return {Status::Missing};
    File file;file.fp=std::fopen(physical,"rb");
    if(!file.fp) { mark_unverified();return {Status::Missing}; }
    if(std::fseek(file.fp,0,SEEK_END)) { mark_unverified();return {Status::IoError}; }
    const auto length=std::ftell(file.fp);
    if(length<64 || static_cast<unsigned long>(length)>kMaximumFileBytes) { mark_unverified();return {Status::Invalid}; }
    file.reader={&file,static_cast<std::uint32_t>(length),File::read};
    unsigned char h[64];
    if(std::fseek(file.fp,0,SEEK_SET) || std::fread(h,1,64,file.fp)!=64) { mark_unverified();return {Status::IoError}; }
    file.position=64;file.position_known=true;
    auto u32=[](const unsigned char* p) { return p[0]|std::uint32_t(p[1])<<8|std::uint32_t(p[2])<<16|std::uint32_t(p[3])<<24; };
    file.keys=u32(h+28);file.values=u32(h+36);
    const auto generation=storage::media_generation();
    const auto* known=block_certificate(h,file.reader.size);
    if(state->generation!=generation || state->content_generation!=storage::dictionary_generation(filename) ||
       selected_availability!=Availability::Ready || !state->dictionary.matches(h,file.reader.size)) {
        invalidate_selected();
        if(known && !state->blocks) state->blocks.reset(new(std::nothrow) BlockReader);
        if(!known || !state->blocks) return {Status::Invalid,true};
        state->blocks->reset({&file,file.reader.size,File::raw_read},known,state->coverage);
        file.blocks=state->blocks.get();
        if(!state->dictionary.open_verified(file.reader,*known->identity)) {
            if(!file.admitted()) { invalidate_all();return {storage::owner()==storage::Owner::UsbHost?Status::Busy:Status::Unavailable}; }
            return {state->blocks->io_error?Status::IoError:Status::Invalid};
        }
        state->generation=generation;state->content_generation=storage::dictionary_generation(filename);
        state->known=known;state->scan=0;selected_availability=Availability::Ready;
    } else if(state->known) {
        if(!state->blocks) state->blocks.reset(new(std::nothrow) BlockReader);
        if(!state->blocks) { mark_unverified();return {Status::NoMemory}; }
        state->blocks->reset({&file,file.reader.size,File::raw_read},state->known,state->coverage);
        file.blocks=state->blocks.get();
    }
    auto status=state->dictionary.search(file.reader,reading,first,state->staging);
    if(file.blocks && file.blocks->invalid) { status=Status::Invalid;invalidate_selected(); }
    if(file.blocks && file.blocks->io_error) { status=Status::IoError;mark_unverified(); }
    if(!file.admitted()) { status=storage::owner()==storage::Owner::UsbHost?Status::Busy:Status::Unavailable;invalidate_all(); }
    if(!file.close()) { status=Status::IoError;mark_unverified(); }
    if(status==Status::Ready) result=state->staging;
    if(status==Status::Ready || status==Status::NotFound) selected_availability=Availability::Ready;
    else if(status==Status::IoError) mark_unverified();
    return {status};
}
Status search_impl(const char* reading,std::uint32_t first,Page& result) {
    // A first conversion may arrive before the first idle tick. Tie its
    // terminal/cancel state to this identity so idle cannot restart it.
    preparation_generation=storage::media_generation();
    preparation_content_generation=storage::dictionary_generation(filename);
    if(choose_job) {
        if(!choose_job->background) return Status::Busy;
        if(choose_job->generation!=storage::media_generation() ||
           choose_job->content_generation!=storage::dictionary_generation(choose_job->leaf)) {
            suspend_preparation_impl();
        } else if(choose_job->validator->progress().trusted_path) {
            suspend_preparation_impl();
        } else {
            if(!resume_job()) return Status::Busy;
            choose_job->background=false;
            const auto status=drain_job(last_progress);
            preparation=status==Status::Ready?PreparationState::Ready:
                status==Status::Cancelled?PreparationState::Cancelled:PreparationState::Unavailable;
            if(status!=Status::Ready) return status;
        }
    }
    const auto checked=checked_search(reading,first,result);
    if(!checked.needs_validation) {
        if(state && state->known && selected_availability==Availability::Ready &&
           (checked.status==Status::Ready || checked.status==Status::NotFound))
            preparation=state->scan<state->known->blocks?PreparationState::Preparing:PreparationState::Ready;
        return checked.status;
    }
    // No SD lease remains from the header check. The replacement job owns
    // its FILE/lease across each bounded tick, exactly as explicit selection.
    const auto status=drain_job(start_job(filename,false));
    preparation=status==Status::Ready?PreparationState::Ready:
        status==Status::Cancelled?PreparationState::Cancelled:PreparationState::Unavailable;
    if(status!=Status::Ready) return status;
    const auto ready=checked_search(reading,first,result);
    // Never repeatedly restart a job if the identity changed before lookup.
    return ready.status;
}
Availability media_availability() {
    const auto value=storage::owner()==storage::Owner::UsbHost ? Availability::Busy :
        !storage::available() || !storage::firmware_owns_card() || !storage::card_present()
            ? Availability::Unavailable : Availability::Unverified;
    if(value!=Availability::Unverified) {
        invalidate_all();
    }
    return value;
}
std::size_t catalog_impl(CatalogEntry* items,std::size_t capacity) {
    if(!items) return 0;
    const char* names[]={"M (Standard)","L (Additional)"};
    const char* leaves[]={"SKK_M.CPD","SKK_L.CPD"};
    const auto count=std::min<std::size_t>(2,capacity);
    if(choose_job) {
        // A diagnostic catalog never steps, replaces or cancels the job.
        for(std::size_t i=0;i<count;++i)
            items[i]={names[i],leaves[i],Availability::Busy,file_paths::same(leaves[i],filename)};
        return count;
    }
    const auto media=media_availability();
    for(std::size_t i=0;i<count;++i) {
        const bool current=file_paths::same(leaves[i],filename);
        auto status=media;
        if(media==Availability::Unverified) {
            Lease lease;
            if(!lease.held) status=Availability::Busy;
            else {
                char relative[80]{},physical[84]{};
                if(!file_paths::join("CPB/DICT",leaves[i],relative,sizeof(relative)) ||
                   !file_paths::physical("/",relative,physical,sizeof(physical))) status=Availability::Invalid;
                else {
                    FILE* fp=std::fopen(physical,"rb");
                    if(!fp) status=Availability::Missing;
                    else {
                        unsigned char header[kHeaderBytes]{};
                        if(std::fread(header,1,sizeof(header),fp)!=sizeof(header)) status=Availability::IoError;
                        else if(std::memcmp(header,"CPBDICT\0",8) || header[8]!=1 || header[9] || header[10]!=64 || header[11]) status=Availability::Invalid;
                        else if(state) {
                            auto& saved=state->saved[i];
                            const auto generation=storage::media_generation(),content=storage::dictionary_generation(leaves[i]);
                            const bool valid=current ? state->generation==generation && state->content_generation==content && selected_availability==Availability::Ready :
                                saved.ready && saved.generation==generation && saved.content_generation==content;
                            const auto& dictionary=current?state->dictionary:saved.dictionary;
                            const auto* known=current?state->known:saved.known;
                            const auto scan=current?state->scan:saved.scan;
                            if(valid) {
                                if(std::fseek(fp,0,SEEK_END)) status=Availability::IoError;
                                else {
                                    const auto length=std::ftell(fp);
                                    if(length>=0 && dictionary.matches(header,static_cast<std::uint32_t>(length)))
                                        status=known && scan<known->blocks?Availability::Checking:Availability::Ready;
                                }
                            }
                        }
                        std::fclose(fp);
                    }
                }
            }
        }
        items[i]={names[i],leaves[i],status,current};
    }
    return count;
}
ChooseProgress failed_progress(Status status,const char* detail=nullptr) {
    ChooseProgress result;
    result.state=ChooseState::Failed;result.status=status;result.detail=detail;
    return result;
}
ChooseProgress finish_job(ChooseState terminal,Status status,const char* detail=nullptr) {
    if(choose_job) {
        // Keep the old metadata/query transaction owned, but prevent its use
        // when a failed recheck or changed medium made the validation stale.
        const bool medium_changed=choose_job->generation!=storage::media_generation() ||
            choose_job->content_generation!=storage::dictionary_generation(choose_job->leaf) ||
            !storage::firmware_owns_card() || !storage::available() || status==Status::Unavailable;
        const bool selected_failed=file_paths::same(choose_job->leaf,filename) &&
            (status==Status::Invalid || status==Status::IoError || status==Status::Missing ||
             ((status==Status::Cancelled || status==Status::NoMemory) && choose_job->file.reader.size));
        if(medium_changed || selected_failed)
            selected_availability=Availability::Unverified;
    }
    last_progress.state=terminal;last_progress.status=status;last_progress.detail=detail;
    choose_job.reset(); // close -> discard -> unlock, in that order
    return last_progress;
}
ChooseProgress start_job(const char* leaf,bool catalog_only) {
    if(choose_job) return failed_progress(Status::Busy);
    if(!leaf || !file_paths::valid_relative(leaf) || std::strchr(leaf,'/') ||
        std::strlen(leaf)+10>=sizeof(filename) ||
        (catalog_only && std::strcmp(leaf,"SKK_M.CPD") && std::strcmp(leaf,"SKK_L.CPD"))) {
        last_progress=failed_progress(Status::Invalid);return last_progress;
    }
    const auto media=media_availability();
    if(media!=Availability::Unverified) {
        last_progress=failed_progress(media==Availability::Busy?Status::Busy:Status::Unavailable);
        return last_progress;
    }
    auto pending=std::unique_ptr<ChooseJob>(new(std::nothrow) ChooseJob);
    if(!pending) { last_progress=failed_progress(Status::NoMemory);return last_progress; }
    if(!storage::try_lock()) { last_progress=failed_progress(Status::Busy);return last_progress; }
    pending->held=true;
    std::snprintf(pending->leaf,sizeof(pending->leaf),"%s",leaf);
    pending->generation=storage::media_generation();
    pending->content_generation=storage::dictionary_generation(leaf);
    if(!state) state.reset(new(std::nothrow) State);
    if(!state) { last_progress=failed_progress(Status::NoMemory);return last_progress; }
    pending->replacement.reset(new(std::nothrow) Dictionary);
    if(!pending->replacement) { last_progress=failed_progress(Status::NoMemory);return last_progress; }
    choose_job=std::move(pending);
    last_progress={};last_progress.state=ChooseState::Running;last_progress.status=Status::Busy;
    char relative[80]{},physical[84]{};
    if(!file_paths::join("CPB/DICT",leaf,relative,sizeof(relative)) ||
       !file_paths::physical("/",relative,physical,sizeof(physical))) return finish_job(ChooseState::Failed,Status::Invalid);
    auto& file=choose_job->file;
    file.cached=false;
    file.fp=std::fopen(physical,"rb");
    if(!file.fp) return finish_job(ChooseState::Failed,Status::Missing);
    if(std::fseek(file.fp,0,SEEK_END)) return finish_job(ChooseState::Failed,Status::IoError);
    const auto length=std::ftell(file.fp);
    if(length<64 || static_cast<unsigned long>(length)>kMaximumFileBytes) return finish_job(ChooseState::Failed,Status::Invalid);
    file.reader={&file,static_cast<std::uint32_t>(length),File::read};
    last_progress.total=file.reader.size;
    choose_job->validator.reset(new(std::nothrow) Validator(*choose_job->replacement,file.reader));
    if(!choose_job->validator) return finish_job(ChooseState::Failed,Status::NoMemory);
    return last_progress;
}
ChooseProgress start_choose_impl(const char* leaf) {
    if(choose_job && choose_job->background) suspend_preparation_impl();
    preparation=PreparationState::Unprepared;
    return start_job(leaf,true);
}
ChooseProgress step_choose_impl() {
    if(!choose_job) return last_progress;
    // Check admission again before every read tick and before publication.
    if(!storage::firmware_owns_card() || !storage::available() || !storage::card_present_fast() ||
        (choose_job->generation!=storage::media_generation() ||
         choose_job->content_generation!=storage::dictionary_generation(choose_job->leaf)))
        return finish_job(ChooseState::Failed,
            storage::owner()==storage::Owner::UsbHost?Status::Busy:Status::Unavailable);
    const auto current=choose_job->validator->step();
    const auto progress=choose_job->validator->progress();
    switch(progress.phase) {
    case ValidationPhase::Header:last_progress.phase=ChoosePhase::Opening;break;
    case ValidationPhase::Sha:last_progress.phase=ChoosePhase::Hash;break;
    case ValidationPhase::Crc:last_progress.phase=ChoosePhase::Checksum;break;
    case ValidationPhase::Structure:last_progress.phase=ChoosePhase::Contents;break;
    case ValidationPhase::Done:last_progress.phase=ChoosePhase::Complete;break;
    }
    last_progress.completed=progress.completed;last_progress.total=progress.total;
    last_progress.records_done=progress.records_done;last_progress.records_total=progress.records_total;
    last_progress.candidates_checked=progress.candidates_checked;
    last_progress.trusted=progress.trusted_path;
    if(current==ValidationState::Working) return last_progress;
    if(current==ValidationState::NoMemory) return finish_job(ChooseState::Failed,Status::NoMemory,choose_job->replacement->error());
    if(current==ValidationState::Cancelled) return finish_job(ChooseState::Cancelled,Status::Cancelled);
    if(current!=ValidationState::Ready) return finish_job(ChooseState::Failed,Status::Invalid,choose_job->replacement->error());
    if(!storage::firmware_owns_card() || !storage::available() || !storage::card_present() ||
        (choose_job->generation!=storage::media_generation() ||
         choose_job->content_generation!=storage::dictionary_generation(choose_job->leaf)))
        return finish_job(ChooseState::Failed,Status::Unavailable);
    if(!choose_job->file.close()) return finish_job(ChooseState::Failed,Status::IoError);
    choose_job->validator.reset();
    // Only a fully checked replacement reaches this commit point. Old query
    // ownership and the selected filename survive every failure/cancel path.
    if(!file_paths::same(choose_job->leaf,filename)) retain_selected();
    state->dictionary=std::move(*choose_job->replacement);
    state->known=block_certificate(state->dictionary.checked_header(),choose_job->file.reader.size);
    state->scan=state->known?state->known->blocks:0;
    std::memset(state->coverage,state->known?0xff:0,sizeof(state->coverage));
    std::snprintf(filename,sizeof(filename),"%s",choose_job->leaf);
    state->generation=choose_job->generation;
    state->content_generation=choose_job->content_generation;
    preparation_generation=state->generation;
    preparation_content_generation=state->content_generation;
    preparation=PreparationState::Ready;
    selected_availability=Availability::Ready;
    return finish_job(ChooseState::Ready,Status::Ready);
}
ChooseProgress start_select_impl(const char* leaf) {
    if(choose_job && choose_job->background) suspend_preparation_impl();
    if(choose_job) return failed_progress(Status::Busy);
    if(!leaf || (std::strcmp(leaf,"SKK_M.CPD") && std::strcmp(leaf,"SKK_L.CPD"))) return failed_progress(Status::Invalid);
    const auto media=media_availability();
    if(media!=Availability::Unverified) return failed_progress(media==Availability::Busy?Status::Busy:Status::Unavailable);
    bool full=false;
    {
        Lease lease;if(!lease.held) return failed_progress(Status::Busy);
        if(!state) state.reset(new(std::nothrow) State);
        if(!state) return failed_progress(Status::NoMemory);
        char relative[80]{},physical[84]{};
        if(!file_paths::join("CPB/DICT",leaf,relative,sizeof(relative)) || !file_paths::physical("/",relative,physical,sizeof(physical))) return failed_progress(Status::Invalid);
        File file;file.guard_leaf=leaf;file.guard_content=storage::dictionary_generation(leaf);
        file.fp=std::fopen(physical,"rb");
        if(!file.fp) return failed_progress(Status::Missing);
        if(std::fseek(file.fp,0,SEEK_END)) return failed_progress(Status::IoError);
        const auto length=std::ftell(file.fp);
        if(length<64 || static_cast<unsigned long>(length)>kMaximumFileBytes) return failed_progress(Status::Invalid);
        file.reader={&file,static_cast<std::uint32_t>(length),File::read};file.cached=false;
        unsigned char header[64];
        if(!file.read_exact(0,header,sizeof(header))) return failed_progress(Status::IoError);
        const auto* known=block_certificate(header,file.reader.size);
        const bool same=file_paths::same(leaf,filename);
        auto& saved=state->saved[storage::dictionary_slot(leaf)];
        const bool warm=same ? selected_availability==Availability::Ready && state->generation==storage::media_generation() &&
            state->content_generation==storage::dictionary_generation(leaf) && state->dictionary.matches(header,file.reader.size) :
            saved.ready && saved.generation==storage::media_generation() && saved.content_generation==storage::dictionary_generation(leaf) && saved.dictionary.matches(header,file.reader.size);
        std::unique_ptr<Dictionary> next;
        if(known) {
            if(!state->blocks) state->blocks.reset(new(std::nothrow) BlockReader);
            if(!state->blocks) full=true;
            else {
                state->blocks->reset({&file,file.reader.size,File::raw_read},known);
                file.blocks=state->blocks.get();
                if(!warm) {
                    next.reset(new(std::nothrow) Dictionary);
                    if(!next) return failed_progress(Status::NoMemory);
                    if(!next->open_verified(file.reader,*known->identity)) {
                        if(same) mark_unverified();
                        return failed_progress(state->blocks->io_error?Status::IoError:Status::Invalid);
                    }
                } else if(!file.reader.read(file.reader.context,0,header,sizeof(header))) {
                    if(same) mark_unverified();
                    return failed_progress(state->blocks->io_error?Status::IoError:Status::Invalid);
                }
            }
        } else if(!warm) full=true;
        if(!file.admitted()) return failed_progress(Status::Unavailable);
        if(!file.close()) return failed_progress(Status::IoError);
        if(!full) {
            if(!same) { retain_selected();std::snprintf(filename,sizeof(filename),"%s",leaf);invalidate_selected(); }
            if(warm && !same) (void)restore_selected();
            else if(next) {
                state->dictionary=std::move(*next);state->known=known;
                state->generation=storage::media_generation();state->content_generation=storage::dictionary_generation(leaf);
                state->scan=0;std::memset(state->coverage,0,sizeof(state->coverage));state->coverage[0]=1;
            }
            selected_availability=Availability::Ready;
            preparation_generation=state->generation;preparation_content_generation=state->content_generation;
            preparation=state->known && state->scan<state->known->blocks?PreparationState::Preparing:PreparationState::Ready;
            ChooseProgress ready;ready.state=ChooseState::Ready;ready.status=Status::Ready;ready.phase=ChoosePhase::Complete;
            ready.trusted=known!=nullptr;last_progress=ready;return ready;
        }
    }
    return start_job(leaf,true);
}
ChooseProgress choose_progress_impl() { return last_progress; }
void cancel_choose_impl() {
    if(!choose_job) return;
    // Do not cancel the validator before the FILE is closed: its reader
    // context belongs to this job until cleanup has completed.
    (void)finish_job(ChooseState::Cancelled,Status::Cancelled);
}
Status drain_job(ChooseProgress progress) {
    while(progress.state==ChooseState::Running) {
        if(validation_wait_callback && !validation_wait_callback(progress,validation_wait_context)) {
            cancel_choose_impl();return Status::Cancelled;
        }
        progress=step_choose_impl();
    }
    return progress.status;
}
Status choose_impl(const char* leaf) {
    return drain_job(start_choose_impl(leaf));
}
// Idle ticks close FILE before releasing the FAT lease. The Reader context and
// Validator stay owned, but hold no FAT object between ticks. Reopening is safe
// only while both media and mutation epochs match. Explicit jobs retain their
// existing lease contract, including progress/cancellation callbacks.
bool resume_job() {
    if(!choose_job) return false;
    if(choose_job->held) return true;
    if(!storage::try_lock()) return false;
    choose_job->held=true;
    char relative[80]{},physical[84]{};
    if(!file_paths::join("CPB/DICT",choose_job->leaf,relative,sizeof(relative)) ||
       !file_paths::physical("/",relative,physical,sizeof(physical))) {
        (void)finish_job(ChooseState::Failed,Status::Invalid);return false;
    }
    auto& file=choose_job->file;
    file.fp=std::fopen(physical,"rb");file.position_known=false;
    if(!file.fp) { (void)finish_job(ChooseState::Failed,Status::Missing);return false; }
    return true;
}
void suspend_preparation_impl() {
    if(choose_job && choose_job->background) cancel_choose_impl();
    preparation=PreparationState::Paused;
}
bool prepare_blocks() {
    if(!state || !state->known || selected_availability!=Availability::Ready) return false;
    if(!storage::available() || !storage::firmware_owns_card() || !storage::card_present_fast()) {
        invalidate_all();preparation=PreparationState::Paused;return true;
    }
    const auto* known=state->known;
    while(state->scan<known->blocks && (state->coverage[state->scan/8]&(1u<<(state->scan%8)))) ++state->scan;
    if(state->scan==known->blocks) { preparation=PreparationState::Ready;return true; }
    Lease lease;if(!lease.held) { preparation=PreparationState::Paused;return true; }
    if(!state->blocks) state->blocks.reset(new(std::nothrow) BlockReader);
    if(!state->blocks) { preparation=PreparationState::Paused;return true; }
    char relative[80]{},physical[84]{};
    if(!file_paths::join("CPB/DICT",filename,relative,sizeof(relative)) || !file_paths::physical("/",relative,physical,sizeof(physical))) { invalidate_selected();preparation=PreparationState::Unavailable;return true; }
    File file;file.fp=std::fopen(physical,"rb");
    if(!file.fp || std::fseek(file.fp,0,SEEK_END) || std::ftell(file.fp)!=static_cast<long>(known->identity->bytes)) { invalidate_selected();preparation=PreparationState::Unavailable;return true; }
    file.reader={&file,known->identity->bytes,File::raw_read};
    if(state->blocks->certificate!=known || state->blocks->invalid || state->blocks->io_error)
        state->blocks->reset(file.reader,known,state->coverage);
    else { state->blocks->input=file.reader;state->blocks->coverage=state->coverage; }
    const bool complete=state->blocks->step(state->scan,4096);
    if(!file.admitted() || state->blocks->invalid || state->blocks->io_error || !file.close()) {
        invalidate_selected();preparation=PreparationState::Unavailable;return true;
    }
    if(complete) ++state->scan;
    preparation=state->scan==known->blocks?PreparationState::Ready:PreparationState::Preparing;
    return true;
}
void prepare_idle_impl() {
    const auto generation=storage::media_generation(), content=storage::dictionary_generation(filename);
    if(generation!=preparation_generation || content!=preparation_content_generation) {
        if(choose_job && choose_job->background) cancel_choose_impl();
        preparation_generation=generation;preparation_content_generation=content;
        invalidate_selected();preparation=PreparationState::Unprepared;
    }
    if(choose_job && !choose_job->background) return;
    if(!choose_job && prepare_blocks()) return;
    if(!choose_job && state && selected_availability==Availability::Ready &&
       state->generation==generation && state->content_generation==content) {
        preparation=PreparationState::Ready;return;
    }
    if(preparation==PreparationState::Ready || preparation==PreparationState::Unavailable ||
       preparation==PreparationState::Cancelled) return;
    if(!storage::available() || !storage::firmware_owns_card() || !storage::card_present_fast()) {
        suspend_preparation_impl();return;
    }
    if(!choose_job) {
        // A foreground transfer may own FAT for many polls. Leave it alone.
        const auto progress=start_job(filename,false);
        if(progress.state!=ChooseState::Running) {
            preparation=progress.status==Status::Busy?PreparationState::Paused:PreparationState::Unavailable;return;
        }
        choose_job->background=true;
    } else if(!resume_job()) {
        preparation=choose_job?PreparationState::Paused:PreparationState::Unavailable;return;
    }
    preparation=PreparationState::Preparing;
    const auto progress=step_choose_impl();
    if(!choose_job) {
        preparation=progress.status==Status::Ready?PreparationState::Ready:PreparationState::Unavailable;return;
    }
    if(!choose_job->file.close()) {
        (void)finish_job(ChooseState::Failed,Status::IoError);preparation=PreparationState::Unavailable;return;
    }
    storage::unlock();choose_job->held=false;
}
PreparationState preparation_snapshot_impl() {
    if(preparation_generation!=storage::media_generation() ||
       preparation_content_generation!=storage::dictionary_generation(filename)) return PreparationState::Unprepared;
    return preparation;
}
const char* selected_impl() { return filename; }
bool validation_required_impl() {
    // This is an early UI hint based on the known selected state. Each search
    // still reads the current header/length, and validates if either changed.
    // Explicit choose always reads the full payload, even for the same file.
    return !state || state->generation!=storage::media_generation() ||
        state->content_generation!=storage::dictionary_generation(filename) || selected_availability!=Availability::Ready;
}

}
void bind_sd_service() {
    service={search_impl,select_impl};
    preparation_service={prepare_idle_impl,suspend_preparation_impl,preparation_snapshot_impl};
    storage::before_media_handoff=suspend_preparation_impl;
    catalog_service={catalog_impl,choose_impl,selected_impl,validation_required_impl,
        start_choose_impl,step_choose_impl,choose_progress_impl,cancel_choose_impl,start_select_impl};
}
} // namespace rmb::kana_dictionary
