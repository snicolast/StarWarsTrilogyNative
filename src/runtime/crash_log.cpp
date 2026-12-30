#include "crash_log.h"

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <mutex>

namespace {

constexpr const char* FILE_NAME = "save/crash.txt";

std::mutex g_mutex;   // the file and the GPU's name
std::string g_gpu;
bool g_started = false;   // this run has written to the file
std::atomic<bool> g_quiet{false};

// "[46] 2026-12-22": the newest entry of news.txt, the version the player has
std::string version() {
    std::string found = "unknown";
    if (FILE* f = fopen("news.txt", "rb")) {
        char line[256];
        while (fgets(line, sizeof(line), f))
            if (line[0] == '[') {
                line[strcspn(line, "\r\n")] = 0;
                found = line;
                break;
            }
        fclose(f);
    }
    return found;
}

}  // namespace

void crash_log_quiet() { g_quiet = true; }

void crash_log_gpu(const std::string& name) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_gpu = name;
}

bool crash_log_write(const std::string& what) {
    std::unique_lock<std::mutex> lock(g_mutex, std::try_to_lock);   // (the thread that failed may hold it)
    CreateDirectoryA("save", nullptr);
    FILE* f = fopen(FILE_NAME, g_started ? "ab" : "wb");
    if (!f) return false;
    if (!g_started) {
        char when[64] = "";
        const time_t now = time(nullptr);
        if (const tm* t = localtime(&now)) strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", t);
        fprintf(f, "Star Wars Trilogy Native: the game stopped by itself\r\nTime: %s\r\nNews: %s\r\nGPU: %s\r\n", when,
                version().c_str(), g_gpu.empty() ? "not started yet" : g_gpu.c_str());
        g_started = true;
    }
    fprintf(f, "\r\n%s\r\n", what.c_str());
    fclose(f);
    fprintf(stderr, "[crash] %s\n", what.c_str());
    return true;
}

#ifndef _WIN32

void crash_log_install() {}

#else

namespace {

// The error is written and shown by a thread of its own, made at the start:
// the one that failed may have no stack left, or hold what a new thread needs
HANDLE g_wake = nullptr, g_done = nullptr;
DWORD g_reporter = 0;
std::atomic<bool> g_failed{false};
EXCEPTION_POINTERS* g_exception = nullptr;   // null: a C++ exception nobody caught, g_text
char g_text[512] = "";

// "amdvlk64.dll+0x1234" (a system or driver file, or the game's own)
std::string place(uint64_t address, std::string* module_name = nullptr) {
    HMODULE module = nullptr;
    char path[MAX_PATH] = "", text[MAX_PATH + 32];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(uintptr_t(address)), &module) &&
        GetModuleFileNameA(module, path, MAX_PATH)) {
        const char* name = strrchr(path, '\\');   // (its name alone: the path can have the player's)
        name = name ? name + 1 : path;
        if (module_name) *module_name = name;
        snprintf(text, sizeof(text), "%s+0x%llX", name, (unsigned long long)(address - uint64_t(uintptr_t(module))));
    } else {
        snprintf(text, sizeof(text), "0x%llX", (unsigned long long)address);
    }
    return text;
}

// The calls that led to the error, the innermost first
std::string calls(const CONTEXT& from) {
    std::string out;
#if defined(_M_X64) || defined(__x86_64__)
    CONTEXT c = from;
    for (int i = 0; i < 48 && c.Rip; i++) {
        out += "  " + place(c.Rip) + "\r\n";
        DWORD64 base = 0;
        if (PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, nullptr)) {
            void* data = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frame, nullptr);
        } else {   // a function that calls nothing: only its return address is on the stack
            SIZE_T read = 0;
            DWORD64 back = 0;
            if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(c.Rsp), &back, sizeof(back), &read)) break;
            c.Rip = back;
            c.Rsp += 8;
        }
    }
#else
    (void)from;
#endif
    return out;
}

DWORD WINAPI reporter(void*) {
    WaitForSingleObject(g_wake, INFINITE);
    std::string module, what;
    if (g_exception) {
        const EXCEPTION_RECORD& r = *g_exception->ExceptionRecord;
        char text[128];
        snprintf(text, sizeof(text), "Error 0x%08lX at ", (unsigned long)r.ExceptionCode);
        what = text + place(uint64_t(uintptr_t(r.ExceptionAddress)), &module);
        if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2) {
            snprintf(text, sizeof(text), " (%s address 0x%llX)", r.ExceptionInformation[0] == 1 ? "writing" : "reading",
                     (unsigned long long)r.ExceptionInformation[1]);
            what += text;
        }
        const bool wrote = crash_log_write(what);   // (first alone: following the calls could fail too)
        if (wrote) crash_log_write("Calls:\r\n" + calls(*g_exception->ContextRecord));
    } else {
        what = g_text;
        crash_log_write(what);
    }
    if (!g_quiet) {
        const std::string message = "The game has stopped because of an error" + (module.empty() ? "" : " in " + module) +
                                    ".\n\nThe details are in save\\crash.txt, in the game's folder.";
        MessageBoxA(nullptr, message.c_str(), "Star Wars Trilogy Native", MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
    }
    SetEvent(g_done);
    return 0;
}

// Wakes the reporter and waits for it
void report(EXCEPTION_POINTERS* e) {
    if (GetCurrentThreadId() == g_reporter) return;   // (the report itself failed)
    if (g_failed.exchange(true)) Sleep(INFINITE);     // another thread was first: the program ends when it is done
    g_exception = e;
    SetEvent(g_wake);
    WaitForSingleObject(g_done, INFINITE);
}

LONG WINAPI on_exception(EXCEPTION_POINTERS* e) {
    report(e);
    return EXCEPTION_CONTINUE_SEARCH;   // and on to Windows, which notes it in its Event Viewer and ends the program
}

void on_terminate() {
    snprintf(g_text, sizeof(g_text), "C++ exception of an unknown type");
    if (std::exception_ptr p = std::current_exception()) {
        try {
            std::rethrow_exception(p);
        } catch (const std::exception& e) {
            snprintf(g_text, sizeof(g_text), "C++ exception: %s", e.what());
        } catch (...) {
        }
    }
    report(nullptr);
    abort();
}

}  // namespace

void crash_log_install() {
    g_wake = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    g_done = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = g_wake && g_done ? CreateThread(nullptr, 0, reporter, nullptr, 0, &g_reporter) : nullptr;
    if (!thread) return;
    CloseHandle(thread);
    SetUnhandledExceptionFilter(on_exception);
    std::set_terminate(on_terminate);
}

#endif
