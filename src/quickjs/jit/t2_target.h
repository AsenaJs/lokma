/// The one place that asks for the system and the processor. `scripts/build/deps/quickjs.ts` says where the JIT is part of a build.

#if defined(__linux__) && defined(__x86_64__)
#include "t2_stencils_linux_x64.h"
#include "t2_code_x64.h"
#include "t2_memory_linux.h"
#elif defined(__linux__) && defined(__aarch64__)
#include "t2_stencils_linux_arm64.h"
#include "t2_code_arm64.h"
#include "t2_memory_linux.h"
#elif defined(__APPLE__) && defined(__aarch64__)
#include "t2_stencils_macos_arm64.h"
#include "t2_code_arm64.h"
#include "t2_memory_macos.h"
#else
#error "there is no machine code for this system: build it without LOKMA_JIT"
#endif
