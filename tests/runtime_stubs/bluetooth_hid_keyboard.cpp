#include "bluetooth_hid_keyboard_core.hpp"

namespace rmb::bluetooth_hid {

void set_layout(KeyboardLayout) {
    // Host-side REPL tests do not initialize the Pico W Bluetooth stack.
}

} // namespace rmb::bluetooth_hid

#include "bluetooth_files.hpp"
#include "bluetooth_files_ui.hpp"
namespace rmb::bluetooth_files { void poll() {} }
namespace rmb::bluetooth_files_ui {
#ifdef CPB_BLUETOOTH_FILES_DISPATCH_TEST
bool (*host_run)(bool,const char*,const char*)=nullptr;
bool run(bool receive,const char* path,const char* current) { return host_run?host_run(receive,path,current):false; }
#else
bool run(bool,const char*,const char*) { return false; }
#endif
}
