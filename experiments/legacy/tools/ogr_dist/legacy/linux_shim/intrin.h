// Linux shim for MSVC <intrin.h> (see windows.h). Needs -mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt (build_linux.sh adds them).
#pragma once
#include <cstdint>
#include <x86intrin.h>
#define __popcnt64(x) ((unsigned long long)__builtin_popcountll((unsigned long long)(x)))
#define __popcnt(x) ((unsigned int)__builtin_popcount((unsigned int)(x)))
// MSVC: unsigned char _BitScan*64(unsigned long* idx, unsigned __int64 mask). Overloaded for both pointer widths (Windows long = 32 bit).
static inline unsigned char _BitScanReverse64(unsigned long* i, unsigned long long m) { if (!m) return 0; *i = 63 - __builtin_clzll(m); return 1; }
static inline unsigned char _BitScanForward64(unsigned long* i, unsigned long long m) { if (!m) return 0; *i = __builtin_ctzll(m); return 1; }
static inline unsigned char _BitScanReverse64(unsigned int* i, unsigned long long m) { if (!m) return 0; *i = 63 - __builtin_clzll(m); return 1; }
static inline unsigned char _BitScanForward64(unsigned int* i, unsigned long long m) { if (!m) return 0; *i = __builtin_ctzll(m); return 1; }
