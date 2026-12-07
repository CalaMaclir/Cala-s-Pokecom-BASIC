#pragma once
#include "kana_dictionary.hpp"
#include <cstring>

namespace rmb::kana_dictionary {
enum class Availability { Unverified, Ready, Missing, Invalid, Busy, Unavailable, IoError, NoMemory, Checking };
struct CatalogEntry {
    const char* name = nullptr;
    const char* filename = nullptr;
    Availability availability = Availability::Unverified;
    bool selected = false;
};
inline const char* availability_text(Availability value) {
    switch(value) {
    case Availability::Unverified:return "UNVERIFIED";
    case Availability::Ready:return "READY";
    case Availability::Checking:return "READY / CHECKING";
    case Availability::Missing:return "MISSING";
    case Availability::Invalid:return "INVALID";
    case Availability::Busy:return "SD BUSY";
    case Availability::Unavailable:return "SD UNAVAILABLE";
    case Availability::IoError:return "READ FAILED";
    case Availability::NoMemory:return "OUT OF MEMORY";
    }
    return "UNVERIFIED";
}
enum class ChooseState { Idle, Running, Ready, Cancelled, Failed };
enum class ChoosePhase { Opening, Hash, Checksum, Contents, Complete };
struct ChooseProgress {
    ChooseState state = ChooseState::Idle;
    Status status = Status::Unavailable;
    ChoosePhase phase = ChoosePhase::Opening;
    std::uint32_t completed = 0, total = 0, records_done = 0, records_total = 0;
    bool trusted = false;
    const char* detail = nullptr;
    std::uint32_t candidates_checked = 0;
};
inline const char* choose_phase_text(ChoosePhase phase) {
    switch(phase) {
    case ChoosePhase::Opening:return "OPEN";
    case ChoosePhase::Hash:return "HASH";
    case ChoosePhase::Checksum:return "CRC";
    case ChoosePhase::Contents:return "FULL CHECK";
    case ChoosePhase::Complete:return "DONE";
    }
    return "CHECK";
}
struct CatalogService {
    std::size_t (*catalog)(CatalogEntry*,std::size_t) = nullptr;
    Status (*choose)(const char*) = nullptr;
    const char* (*selected)() = nullptr;
    bool (*validation_required)() = nullptr;
    ChooseProgress (*start_choose)(const char*) = nullptr;
    ChooseProgress (*step_choose)() = nullptr;
    ChooseProgress (*choose_progress)() = nullptr;
    void (*cancel_choose)() = nullptr;
    ChooseProgress (*start_select)(const char*) = nullptr;
};
inline CatalogService catalog_service{};
enum class PreparationState { Unprepared, Preparing, Paused, Ready, Unavailable, Cancelled };
struct PreparationService {
    void (*tick)()=nullptr;
    void (*suspend)()=nullptr;
    PreparationState (*snapshot)()=nullptr;
};
inline PreparationService preparation_service{};
inline bool idle_preparation_allowed=false;
inline void prepare_idle() { if(idle_preparation_allowed && preparation_service.tick) preparation_service.tick(); }
inline void suspend_preparation() { if(preparation_service.suspend) preparation_service.suspend(); }
inline PreparationState preparation_state() { return preparation_service.snapshot ? preparation_service.snapshot() : PreparationState::Unprepared; }
class IdlePreparationScope {
    bool previous_=idle_preparation_allowed;
public:
    explicit IdlePreparationScope(bool allowed) { idle_preparation_allowed=allowed; }
    ~IdlePreparationScope() { idle_preparation_allowed=previous_; }
};
// The input owner may provide progress, background polling and ESC handling
// while the synchronous search compatibility API drains the same bounded job.
// Return false to cancel; no callback is invoked for a warm dictionary search.
using ValidationWaitCallback = bool (*)(const ChooseProgress&,void*);
inline ValidationWaitCallback validation_wait_callback = nullptr;
inline void* validation_wait_context = nullptr;
class ValidationWaitScope {
public:
    ValidationWaitScope(ValidationWaitCallback callback,void* context=nullptr)
        : previous_(validation_wait_callback),previous_context_(validation_wait_context) {
        validation_wait_callback=callback;validation_wait_context=context;
    }
    ~ValidationWaitScope() {
        validation_wait_callback=previous_;validation_wait_context=previous_context_;
    }
    ValidationWaitScope(const ValidationWaitScope&)=delete;
    ValidationWaitScope& operator=(const ValidationWaitScope&)=delete;
private:
    ValidationWaitCallback previous_;
    void* previous_context_;
};
inline const char* selected_filename() {
    return catalog_service.selected ? catalog_service.selected() : "SKK_M.CPD";
}
inline std::size_t catalog(CatalogEntry* items,std::size_t capacity) {
    if(catalog_service.catalog) return catalog_service.catalog(items,capacity);
    if(!items) return 0;
    const char* names[]={"M (Standard)","L (Additional)"};
    const char* files[]={"SKK_M.CPD","SKK_L.CPD"};
    const auto count=capacity<2?capacity:2;
    for(std::size_t i=0;i<count;++i) items[i]={names[i],files[i],Availability::Unavailable,
        std::strcmp(files[i],selected_filename())==0};
    return count;
}
inline bool validation_required() {
    return catalog_service.validation_required && catalog_service.validation_required();
}
namespace preferences {
using Persist = bool (*)(const char*,void*);
inline Persist save = nullptr;
inline void* context = nullptr;
inline bool persist(const char* leaf) { return save && save(leaf,context); }
}
inline Status choose(const char* leaf) {
    return catalog_service.choose ? catalog_service.choose(leaf) : Status::Unavailable;
}
inline ChooseProgress start_choose(const char* leaf) {
    if(catalog_service.start_choose) return catalog_service.start_choose(leaf);
    // Existing host/application services can continue supplying only choose.
    const auto status=choose(leaf);
    const auto state=status==Status::Ready?ChooseState::Ready:
        status==Status::Cancelled?ChooseState::Cancelled:ChooseState::Failed;
    return {state,status,
        status==Status::Ready?ChoosePhase::Complete:ChoosePhase::Opening};
}
inline ChooseProgress start_select(const char* leaf) {
    return catalog_service.start_select ? catalog_service.start_select(leaf) : start_choose(leaf);
}
inline ChooseProgress step_choose() {
    return catalog_service.step_choose ? catalog_service.step_choose() : ChooseProgress{};
}
inline ChooseProgress choose_progress() {
    return catalog_service.choose_progress ? catalog_service.choose_progress() : ChooseProgress{};
}
inline void cancel_choose() { if(catalog_service.cancel_choose) catalog_service.cancel_choose(); }
} // namespace rmb::kana_dictionary
