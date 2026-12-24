#ifndef LOKMA_LOCAL_TIME_H
#define LOKMA_LOCAL_TIME_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/// The local time of the engine. `core.c` includes this before the engine, which has only `localtime_r` for it and reads
/// only `tm_gmtoff` of what it gives.
///
/// The seconds east of UTC at a time, for a zone that the C library has no file for. NULL as long as the C library knows the
/// zone of the process, which is nearly always. `glue/services.c` sets it, for all threads.
static int (*_Atomic lk_offset_without_library)(int64_t time);

static inline struct tm *lk_local_time(const time_t *time, struct tm *fields)
{
    int (*offset)(int64_t) = atomic_load_explicit(&lk_offset_without_library, memory_order_relaxed);
    if (__builtin_expect(!offset, true))
        return localtime_r(time, fields);
    *fields = (struct tm) { .tm_gmtoff = offset(*time) };
    return fields;
}

#define localtime_r lk_local_time

#endif
