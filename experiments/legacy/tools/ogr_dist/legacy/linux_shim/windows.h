// Linux compatibility shim for the Win32/MSVC subset used by the OGR v3.1 CPU/GPU engine sources (src/cpu, src/gpu, src/spec via intrin.h).
// Use:  g++/nvcc -I tools/ogr_dist/legacy/linux_shim ...   (the shim directory must come first so <windows.h>/<intrin.h> resolve here).
// Only what the sources actually call is implemented.
#pragma once
#ifdef _WIN32
#error "linux_shim/windows.h is for non-Windows builds only"
#endif
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <libgen.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <string>

#define __forceinline inline __attribute__((always_inline))
#define __declspec(x) __attribute__((x))
#ifndef MAX_PATH
#define MAX_PATH 4096
#endif
#define WINAPI
#define TRUE 1
#define FALSE 0

// Windows 'long' is 32 bit. The sources use explicit-width types for everything written to disk; DWORD is pinned to 32 bit here.
typedef uint32_t DWORD;
typedef uintptr_t DWORD_PTR;
typedef int BOOL;
typedef void* HANDLE;
typedef unsigned long long ULONGLONG;
typedef long long LONGLONG;

struct FILETIME { DWORD dwLowDateTime, dwHighDateTime; };
union LARGE_INTEGER { struct { DWORD LowPart; int32_t HighPart; } u; LONGLONG QuadPart; };

// ---- file durability / atomic replace ----
#define MOVEFILE_REPLACE_EXISTING 0x1
#define MOVEFILE_WRITE_THROUGH 0x8
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
static inline int _commit(int fd) { return fsync(fd); }
static inline int _fileno(FILE* f) { return fileno(f); }
// rename() over an existing file is atomic on POSIX (same as MoveFileEx REPLACE_EXISTING); WRITE_THROUGH => fsync the directory entry.
static inline BOOL MoveFileExA(const char* from, const char* to, DWORD flags) {
    if (rename(from, to) != 0) return FALSE;
    if (flags & MOVEFILE_WRITE_THROUGH) {
        std::string d(to); char* tmp = &d[0]; const char* dir = dirname(tmp); int fd = open(dir, O_RDONLY | O_DIRECTORY);
        if (fd >= 0) { fsync(fd); close(fd); }
    }
    return TRUE;
}
static inline DWORD GetFileAttributesA(const char* p) { return access(p, F_OK) == 0 ? 0x80 : INVALID_FILE_ATTRIBUTES; }

// ---- time ----
static inline void Sleep(DWORD ms) { usleep((useconds_t)ms * 1000u); }
static inline DWORD GetLastError() { return (DWORD)errno; }
static inline DWORD GetCurrentProcessId() { return (DWORD)getpid(); }
static inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) { f->QuadPart = 1000000000LL; return TRUE; }
static inline BOOL QueryPerformanceCounter(LARGE_INTEGER* c) { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); c->QuadPart = (LONGLONG)t.tv_sec * 1000000000LL + t.tv_nsec; return TRUE; }
// CPU-time queries: Windows takes a handle; Linux CLOCK_*_CPUTIME_ID only covers the CALLING thread/process. gpu_bench.cu only ever calls these
// with GetCurrentThread()/GetCurrentProcess() from the thread being measured, which is exactly what this implements.
static inline HANDLE GetCurrentThread() { return (HANDLE)(intptr_t)-2; }
static inline HANDLE GetCurrentProcess() { return (HANDLE)(intptr_t)-1; }
static inline void ft_from_ns(FILETIME* f, long long ns) { unsigned long long u = (unsigned long long)(ns / 100); f->dwLowDateTime = (DWORD)(u & 0xFFFFFFFFu); f->dwHighDateTime = (DWORD)(u >> 32); }
static inline BOOL GetThreadTimes(HANDLE, FILETIME* c, FILETIME* e, FILETIME* k, FILETIME* u) {
    timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); ft_from_ns(c, 0); ft_from_ns(e, 0); ft_from_ns(k, 0); ft_from_ns(u, (long long)t.tv_sec * 1000000000LL + t.tv_nsec); return TRUE;
}
static inline BOOL GetProcessTimes(HANDLE, FILETIME* c, FILETIME* e, FILETIME* k, FILETIME* u) {
    timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); ft_from_ns(c, 0); ft_from_ns(e, 0); ft_from_ns(k, 0); ft_from_ns(u, (long long)t.tv_sec * 1000000000LL + t.tv_nsec); return TRUE;
}

// ---- priority / affinity ----
// BELOW_NORMAL => nice >= 10, and NEVER lowers an existing nice (so an outer `nice -n 19` is kept). Other classes are no-ops by design:
// the shim must not be able to raise priority on a shared host.
#define IDLE_PRIORITY_CLASS 0x40
#define BELOW_NORMAL_PRIORITY_CLASS 0x4000
#define NORMAL_PRIORITY_CLASS 0x20
#define ABOVE_NORMAL_PRIORITY_CLASS 0x8000
#define HIGH_PRIORITY_CLASS 0x80
#define THREAD_PRIORITY_LOWEST (-2)
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
#define THREAD_PRIORITY_NORMAL 0
#define THREAD_PRIORITY_HIGHEST 2
static inline BOOL SetPriorityClass(HANDLE, DWORD cls) {
    if (cls == BELOW_NORMAL_PRIORITY_CLASS || cls == IDLE_PRIORITY_CLASS) { int cur = getpriority(PRIO_PROCESS, 0), want = cls == IDLE_PRIORITY_CLASS ? 19 : 10; if (cur < want) setpriority(PRIO_PROCESS, 0, want); }
    return TRUE;
}
static inline BOOL SetThreadPriority(HANDLE, int) { return TRUE; }
static inline uintptr_t SetThreadAffinityMask(HANDLE, uintptr_t mask) {
    cpu_set_t s; CPU_ZERO(&s); for (int i = 0; i < 64; ++i) if ((mask >> i) & 1) CPU_SET(i, &s);
    pthread_setaffinity_np(pthread_self(), sizeof s, &s); return mask;
}

// ---- console / process APIs: only referenced by the engine's built-in Windows-only self-test (--test-ctrlc, never run by gpu_bench) ----
#define CTRL_C_EVENT 0
#define CTRL_BREAK_EVENT 1
#define CTRL_CLOSE_EVENT 2
#define CTRL_SHUTDOWN_EVENT 6
#define CREATE_NEW_PROCESS_GROUP 0x200
typedef BOOL (*PHANDLER_ROUTINE)(DWORD);
static inline BOOL SetConsoleCtrlHandler(PHANDLER_ROUTINE, BOOL) { return TRUE; }   // POSIX branch of v31_work_queue.h uses std::signal instead
struct STARTUPINFOA { DWORD cb; };
struct PROCESS_INFORMATION { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; };
static inline BOOL CreateProcessA(const char*, char*, void*, void*, BOOL, DWORD, void*, const char*, STARTUPINFOA*, PROCESS_INFORMATION*) { errno = ENOSYS; return FALSE; }
static inline DWORD GetModuleFileNameA(HANDLE, char* b, DWORD n) { ssize_t r = readlink("/proc/self/exe", b, n - 1); if (r < 0) return 0; b[r] = 0; return (DWORD)r; }
static inline BOOL GenerateConsoleCtrlEvent(DWORD, DWORD) { return FALSE; }
static inline DWORD WaitForSingleObject(HANDLE, DWORD) { return 0; }
static inline BOOL GetExitCodeProcess(HANDLE, DWORD* c) { *c = 0; return TRUE; }
static inline BOOL CloseHandle(HANDLE) { return TRUE; }
// 64-bit stdio (MSVC names)
#define _ftelli64 ftello
#define _fseeki64 fseeko
// engine self-test pins the host process to LP12-15 (Windows desktop tuning); a no-op here: affinity is the caller's business on a shared host
static inline BOOL SetProcessAffinityMask(HANDLE, uintptr_t) { return TRUE; }
