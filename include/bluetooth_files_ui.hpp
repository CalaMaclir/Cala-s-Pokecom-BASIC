#pragma once
namespace rmb::bluetooth_files_ui {
// Returns true only after a received object was committed. Caller refreshes
// Files using its original selection anchor; BASIC state is never touched.
bool run(bool receive,const char* path,const char* current_file);
}
