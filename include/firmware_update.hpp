#pragma once
#include "input_hotkeys.hpp"
#include "menu_scroll.hpp"
#include "verified_firmware.hpp"
#include <cstdint>
#include <cstdio>
namespace rmb::firmware_update {
inline constexpr bool is_back(int key) {return key==0xb1 || key==27 || key==8 || key==127;}
enum class CheckStage { Contents, Map, Readback };
// Pre-write display only: bounded character bar, updated once per percentage
// or stage change. This is independent of the SRAM-only WRITE/VERIFY renderer.
class CheckProgress {
    CheckStage stage_=CheckStage::Contents;
    int percent_=-1;
public:
    bool advance(CheckStage stage,std::uint32_t done,std::uint32_t total) {
        if(!total || done>total)return false;
        const int percent=static_cast<int>(std::uint64_t(done)*100/total);
        if(stage==stage_ && percent==percent_)return false;
        stage_=stage;percent_=percent;return true;
    }
    const char* label() const {
        switch(stage_) {
        case CheckStage::Contents:return "1/3  UF2 CONTENTS";
        case CheckStage::Map:return "2/3  SD READ PREPARATION";
        case CheckStage::Readback:return "3/3  SD READBACK CHECK";
        }
        return "CHECKING";
    }
    void bar(char* output,std::size_t capacity) const {
        constexpr int cells=20;
        const int percent=percent_<0?0:percent_;
        char contents[cells+1];
        for(int i=0;i<cells;++i)contents[i]=i<percent*cells/100?'#':'.';
        contents[cells]=0;
        std::snprintf(output,capacity,"[%s] %3d%%",contents,percent);
    }
};
enum class Decision { Pending, Cancel, Update };
// Fresh confirmations always select Cancel; only explicit navigation can arm
// Update. Activation repeats from the Files menu cannot accept a dialog.
class Confirmation {
    menu_scroll::State choice_{};
    input_hotkeys::EventOwner owner_;
public:
    bool update_selected() const { return choice_.selected==1; }
    Decision process(int key,bool shift,bool repeat) {
        if(key<0 || owner_.begin(key,repeat))return Decision::Pending;
        menu_scroll::Move direction;
        if(menu_scroll::decode_move_key(key,shift,direction)) {
            menu_scroll::move(choice_,direction,2,2);return Decision::Pending;
        }
        if(repeat)return Decision::Pending;
        if(is_back(key)){owner_.consume(key);return Decision::Cancel;}
        if(key==13 || key==10) {
            owner_.consume(key);return update_selected()?Decision::Update:Decision::Cancel;
        }
        return Decision::Pending;
    }
};
// Only the firmware bootstrap binds the destructive hardware implementation.
// Host UI tests have no path to a real flash operation.
inline void (*service)(const char*)=nullptr;
inline void run(const char* path) { if(service) service(path); }
inline void (*verified_service)(VerifiedFirmware&)=nullptr;
inline void run_verified(VerifiedFirmware& result) {if(verified_service)verified_service(result);}
void bind();
}
