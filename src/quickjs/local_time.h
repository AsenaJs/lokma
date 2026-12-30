#ifndef LOKMA_LOCAL_TIME_H
#define LOKMA_LOCAL_TIME_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/// The local time of the engine. `core.c` includes this before the engine, which has only `localtime_r` for it and reads
/// only `tm_gmtoff` of what it gives.
///
/// Gives the seconds east of UTC at a time, for a zone of the process that the program carries. False leaves the time to the C
/// library. `glue/services.c` sets it, for all threads.
static bool (*_Atomic lk_offset_of_zone)(int64_t time, int *seconds);

static inline struct tm *lk_local_time(const time_t *time, struct tm *fields)
{
    bool (*offset)(int64_t, int *) = atomic_load_explicit(&lk_offset_of_zone, memory_order_relaxed);
    int seconds;
    if (!offset || !offset(*time, &seconds))
        return localtime_r(time, fields);
    *fields = (struct tm) { .tm_gmtoff = seconds };
    return fields;
}

#define localtime_r lk_local_time

#endif
