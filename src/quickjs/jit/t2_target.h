/// The one place that asks for the system and the processor. `scripts/build/deps/quickjs.ts` says where the JIT is part of a build.

#if defined(__linux__) && defined(__x86_64__)
#include "t2_stencils_linux_x64.h"
#include "t2_code_x64.h"
#include "t2_memory_linux.h"
/// The region of the first thread. Only addresses are taken, memory comes with the code that is written. Beside this one there is no room within
/// reach for many of its size, so workers have smaller ones. arm64 calls through the beginning of the region, 128 MB away at most, and Windows
/// commits the data at once: both keep one size.
#ifndef T2_LARGE_CODE_SIZE
#define T2_LARGE_CODE_SIZE ((size_t)96 << 20)
#define T2_LARGE_DATA_SIZE ((size_t)24 << 20)
#endif
/// There is a second compiler here (jit2/): somebody has written x64.h for the processor and tried it on this system.
#define J2_HAS_WRITER
#elif defined(__linux__) && defined(__aarch64__)
#include "t2_stencils_linux_arm64.h"
#include "t2_code_arm64.h"
#include "t2_memory_linux.h"
/// The second compiler writes with arm64.h here.
#define J2_HAS_WRITER
#elif defined(__APPLE__) && defined(__aarch64__)
/// The second compiler is no part of a program here, only of a test build that asks for it with `-DJ2_HAS_WRITER`.
#include "t2_stencils_macos_arm64.h"
#include "t2_code_arm64.h"
#include "t2_memory_macos.h"
#elif defined(_WIN32) && defined(__x86_64__)
#include "t2_stencils_windows_x64.h"
#include "t2_code_x64.h"
#include "t2_memory_windows.h"
#else
#error "there is no machine code for this system: build it without LOKMA_JIT"
#endif
