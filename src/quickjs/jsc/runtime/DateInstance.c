/// See DateInstance.h (written from our own description and wtf/PlainGregorianDateTime.h, two-clause BSD; DateInstance.* is LGPL and was not read).
#include "DateInstance.h"
#include "JSCell.h"
#include "MarkedSpace.h"
#include <math.h>

static const double DateInstance_maxECMAScriptTime = 8.64e15;
enum { DateInstance_msPerDay = 86400000, DateInstance_daysTo1970 = 719468, DateInstance_daysPerEra = 146097 };
static int64_t DateInstance_floorDivide(int64_t a, int64_t b) { return a / b - (a % b < 0); }

PlainGregorianDateTime PlainGregorianDateTime_fromMilliseconds(double ms, int32_t offsetSeconds)
{
    if (!isfinite(ms) || fabs(ms) > DateInstance_maxECMAScriptTime + DateInstance_msPerDay)
        return 0;
    int64_t time = (int64_t)ms, days = DateInstance_floorDivide(time, DateInstance_msPerDay), seconds = (time - days * DateInstance_msPerDay) / 1000;
    int64_t shifted = days + DateInstance_daysTo1970, era = DateInstance_floorDivide(shifted, DateInstance_daysPerEra), day = shifted - era * DateInstance_daysPerEra;
    int64_t yearOfEra = (day - day / 1460 + day / 36524 - day / 146096) / 365, dayOfYear = day - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    int64_t fromMarch = (5 * dayOfYear + 2) / 153, monthDay = dayOfYear - (153 * fromMarch + 2) / 5 + 1, month = fromMarch < 10 ? fromMarch + 2 : fromMarch - 10;
    int64_t year = yearOfEra + era * 400 + (month < 2), weekDay = days + 4 - DateInstance_floorDivide(days + 4, 7) * 7;
    int32_t offset = offsetSeconds / 60;
    offset = offset > 1440 ? 1440 : offset < -1440 ? -1440 : offset;
    return (uint64_t)year << PlainGregorianDateTime_yearOffset | (uint64_t)month << PlainGregorianDateTime_monthOffset | (uint64_t)monthDay << PlainGregorianDateTime_monthDayOffset
        | (uint64_t)weekDay << PlainGregorianDateTime_weekDayOffset | (uint64_t)(seconds / 3600) << PlainGregorianDateTime_hourOffset
        | (uint64_t)(seconds / 60 % 60) << PlainGregorianDateTime_minuteOffset | (uint64_t)(seconds % 60) << PlainGregorianDateTime_secondOffset
        | ((uint64_t)(uint32_t)offset & ((UINT64_C(1) << PlainGregorianDateTime_utcOffsetInMinuteWidth) - 1)) << PlainGregorianDateTime_utcOffsetInMinuteOffset;
}

DateInstance *DateInstance_create(VM *vm, Structure *structure, double time)
{
    DateInstance *d = Heap_allocate(vm, sizeof *d, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    d->object.butterfly = NULL;
    d->internalNumber = time;
    d->cachedGregorianDateTime = d->cachedGregorianDateTimeUTC = 0;
    JSCell_initialize(&d->object.cell, structure);
    return JSCell_finishCreation(vm, d);
}
void DateInstance_setInternalNumber(DateInstance *d, double time)
{
    d->internalNumber = time;
    d->cachedGregorianDateTime = d->cachedGregorianDateTimeUTC = PlainGregorianDateTime_staleMarker;
}
PlainGregorianDateTime DateInstance_gregorianDateTimeUTC(VM *vm, DateInstance *d)
{
    (void)vm;
    if (isnan(d->internalNumber))
        return 0;
    if (!PlainGregorianDateTime_isValid(d->cachedGregorianDateTimeUTC) && !isnan(d->internalNumber))
        d->cachedGregorianDateTimeUTC = PlainGregorianDateTime_fromMilliseconds(d->internalNumber, 0);
    return d->cachedGregorianDateTimeUTC;
}
PlainGregorianDateTime DateInstance_gregorianDateTime(VM *vm, DateInstance *d)
{
    if (isnan(d->internalNumber))
        return 0;
    if (!PlainGregorianDateTime_isValid(d->cachedGregorianDateTime) && !isnan(d->internalNumber)) {
        int32_t offset = VM_localTimeOffset(vm, d->internalNumber);
        d->cachedGregorianDateTime = PlainGregorianDateTime_fromMilliseconds(d->internalNumber + offset * 1000.0, offset);
    }
    return d->cachedGregorianDateTime;
}

static bool DateInstance_makeStale(void *vm, void *cell, uint8_t kind)
{
    (void)vm;
    if (kind != HeapCell_Auxiliary && ((JSCell *)cell)->type == JSDateType)
        ((DateInstance *)cell)->cachedGregorianDateTime = PlainGregorianDateTime_staleMarker;
    return false;
}
void DateCache_timeZoneDidChange(VM *vm)
{
    MarkedSpace *space = Heap_objectSpace(vm);
    MarkedSpace_willStartIterating(space);
    MarkedSpace_forEachLiveCell(space, DateInstance_makeStale, vm);
    MarkedSpace_didFinishIterating(space);
}
