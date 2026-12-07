#pragma once
#include <cstdint>
namespace rmb {
enum class TextScreenMode : std::uint8_t { Legacy, Text16 };
namespace runtime_screen {
// Runtime and future editor/default preferences have independent ownership.
using Apply = bool (*)(TextScreenMode);
inline Apply apply=nullptr;
inline bool (*prepare_text16)()=nullptr;
inline TextScreenMode current=TextScreenMode::Legacy;
inline TextScreenMode default_mode=TextScreenMode::Legacy;
inline TextScreenMode editor_mode=TextScreenMode::Legacy;
inline bool editor_active=false;
inline bool preserve_output=false;
inline bool set(TextScreenMode mode) {
    if(apply&&!apply(mode))return false;
    current=mode;return true;
}
struct Lease {
    ~Lease(){if(!preserve_output&&current!=default_mode)set(default_mode);}
};
// The interactive execution owner retains the last rendered console until
// the next RUN starts. Standalone VM callers keep the default restore policy.
struct PreserveOutput {
    bool previous=preserve_output;
    PreserveOutput() { preserve_output=true; }
    ~PreserveOutput() { preserve_output=previous; }
    PreserveOutput(const PreserveOutput&)=delete;
    PreserveOutput& operator=(const PreserveOutput&)=delete;
};
struct MenuLease {
    TextScreenMode previous=current;
    MenuLease() { if(current!=TextScreenMode::Legacy) set(TextScreenMode::Legacy); }
    ~MenuLease() { if(current!=previous) set(previous); }
};
}
}
