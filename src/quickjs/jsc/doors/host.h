/// What `core.c`, `wasm/` and `glue/` ask of the new core beside `borders/doors.h`: part 4.K9. The bodies on today's core stand in `engine/doors_glue_today.h` under the same names.
#ifndef LOKMA_DOORS_HOST_H
#define LOKMA_DOORS_HOST_H
#include "buffers.h"
#include "host_bytes.h"
#include "WeakHandles.h"
#include "ExtraMemory.h"
#include "host_roots.h"
#include "host_values.h"

/// The host that a deadline stopped is not asked for again: here the trap is taken with the exception, and nothing is left to forget.
static inline void js_forget_stopped_host(VM *vm) { (void)vm; }
#if __has_include("host_g25.h")
#include "host_g25.h"
#endif
#endif
