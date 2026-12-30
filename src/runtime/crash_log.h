// save/crash.txt: what is known when the game stops by itself (an error in
// the game or in a driver it uses, or the GPU not answering any more), and a
// message that says so. Without it the window just goes, and a report of it
// has nothing to look at (issue #234).
#pragma once
#include <string>

// From here on an error is written down and shown. Once in the game's folder
// (save/ is made there when there is something to write). Windows only: on
// Linux and the Mac the system says it, and only crash_log_write is of use
void crash_log_install();
// No message, only the file: runs without a window
void crash_log_quiet();
// The GPU and its driver, for the file
void crash_log_gpu(const std::string& name);
// Adds to the file (started again by the first thing written in a run); true if it could
bool crash_log_write(const std::string& what);
