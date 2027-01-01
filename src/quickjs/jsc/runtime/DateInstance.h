/// Date: the time value and its calendars. Written from our own description, and from what the stock bun answers; PlainGregorianDateTime after wtf/PlainGregorianDateTime.h (BSD, two clauses).
/// DateInstance.*, JSDateMath.* and DateMath.* of JavaScriptCore are LGPL and were not read.
///
/// The two words of a date are filled at the first question. A word is right exactly while its day is not 0: compiled code reads it without a call.
#ifndef LOKMA_DATE_INSTANCE_H
#define LOKMA_DATE_INSTANCE_H
#include "heap.h"
#include "layout.h"

#define PLAIN_GREGORIAN_FIELD(name) \
    static inline int32_t PlainGregorianDateTime_##name(PlainGregorianDateTime t) { return (int32_t)(t >> PlainGregorianDateTime_##name##Offset & ((UINT64_C(1) << PlainGregorianDateTime_##name##Width) - 1)); }
PLAIN_GREGORIAN_FIELD(month)
PLAIN_GREGORIAN_FIELD(monthDay)
PLAIN_GREGORIAN_FIELD(weekDay)
PLAIN_GREGORIAN_FIELD(hour)
PLAIN_GREGORIAN_FIELD(minute)
PLAIN_GREGORIAN_FIELD(second)
#undef PLAIN_GREGORIAN_FIELD
static inline int32_t PlainGregorianDateTime_year(PlainGregorianDateTime t) { return (int32_t)((int64_t)t >> PlainGregorianDateTime_yearOffset); }
static inline int32_t PlainGregorianDateTime_utcOffsetInMinute(PlainGregorianDateTime t)
{
    return (int32_t)((int64_t)(t << (64 - PlainGregorianDateTime_utcOffsetInMinuteWidth - PlainGregorianDateTime_utcOffsetInMinuteOffset)) >> (64 - PlainGregorianDateTime_utcOffsetInMinuteWidth));
}
static inline bool PlainGregorianDateTime_isValid(PlainGregorianDateTime t) { return PlainGregorianDateTime_monthDay(t) != 0; }
/// `ms`: the time in the zone in which the parts are to be read, `offsetSeconds` east of UTC. 0 for a NaN and for more than a day behind the last date there is.
/// Nobody asks the host whether it is summer time there: PlainGregorianDateTime_isDSTOffset stays 0.
PlainGregorianDateTime PlainGregorianDateTime_fromMilliseconds(double ms, int32_t offsetSeconds);

/// Seconds east of UTC at that time, from the host. Its body lies in jsc/doors/dates.h, in the unit of the engine, where the question to the host is.
int32_t VM_localTimeOffset(VM *vm, double utc);

/// `time` is clipped already, a NaN for an invalid date.
DateInstance *DateInstance_create(VM *vm, Structure *structure, double time);
static inline double DateInstance_internalNumber(const DateInstance *d) { return d->internalNumber; }
void DateInstance_setInternalNumber(DateInstance *d, double time);
/// The parts, worked out if need be. A word whose day is 0: the date is invalid. Neither throws nor collects.
PlainGregorianDateTime DateInstance_gregorianDateTime(VM *vm, DateInstance *d), DateInstance_gregorianDateTimeUTC(VM *vm, DateInstance *d);
/// The zone of the process has changed: the local word of every date is stale. Whoever sets the zone calls it, before a script runs again.
void DateCache_timeZoneDidChange(VM *vm);
#endif
