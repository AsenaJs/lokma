#include "harness.h"
#include "../glue/temporal.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

int lk_lazy_define(JSContext *context, JSValueConst object, const LkLazyProperty *properties, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) {
        LkValue value = properties[i].value(context);
        if (value == LK_EMPTY || JS_DefinePropertyValueStr(context, object, properties[i].name, lk_dup(value), properties[i].flags) < 0)
            return -1;
    }
    return 0;
}

struct IntlTemporal {
    double ms;
};
LkTemporalReader *_Atomic lk_temporal_reader;

uint8_t Bun__Temporal__forFormat(LkValue value, struct IntlTemporal *out)
{
    return 0;
}

static LkValue class_named(JSContext *context, const char *name)
{
    char source[128];
    snprintf(source, sizeof(source), "(function %s(nanoseconds) { return { nanoseconds, class: '%s' }; })", name, name);
    return lk_own(context, JS_Eval(context, source, strlen(source), "class.js", JS_EVAL_TYPE_GLOBAL));
}

#define CLASS(name)                                   \
    LkValue get##name##Constructor(JSContext *context) \
    {                                                  \
        return class_named(context, #name);            \
    }
CLASS(Duration)
CLASS(Instant)
CLASS(PlainDate)
CLASS(PlainDateTime)
CLASS(PlainTime)
CLASS(PlainMonthDay)
CLASS(PlainYearMonth)
CLASS(ZonedDateTime)

#define NOW(name)                                                        \
    LkValue Bun__Temporal__##name(JSContext *context, LkCallFrame *frame) \
    {                                                                    \
        return LK_UNDEFINED;                                             \
    }
NOW(nowInstant)
NOW(nowTimeZoneId)
NOW(nowPlainDateISO)
NOW(nowPlainDateTimeISO)
NOW(nowPlainTimeISO)
NOW(nowZonedDateTimeISO)

static void intl_is_told_before_there_is_an_object(void)
{
    lk_temporal_reader = NULL;
    CHECK(holds("new Date(0).toTemporalInstant().class === 'Instant'"));
    CHECK(lk_temporal_reader == Bun__Temporal__forFormat);
    lk_temporal_reader = NULL;
    CHECK(lk_temporal_object(ctx) != LK_EMPTY);
    CHECK(lk_temporal_reader == Bun__Temporal__forFormat);
}

static void the_namespace_has_its_classes(void)
{
    give("Temporal", lk_temporal_object(ctx));
    CHECK(holds("Object.prototype.toString.call(Temporal) === '[object Temporal]'"));
    CHECK(holds("Object.getOwnPropertyNames(Temporal).join() === 'Duration,Instant,Now,PlainDate,PlainDateTime,PlainTime,PlainMonthDay,PlainYearMonth,ZonedDateTime'"));
    CHECK(holds("Object.keys(Temporal).length === 0 && Temporal.PlainDate.name === 'PlainDate'"));
    CHECK(holds("Object.getOwnPropertyNames(Temporal.Now).join() === 'instant,timeZoneId,plainDateISO,plainDateTimeISO,plainTimeISO,zonedDateTimeISO'"));
    CHECK(holds("Object.prototype.toString.call(Temporal.Now) === '[object Temporal.Now]'"));
    CHECK(holds("Temporal.Now.instant.name === 'instant' && Temporal.Now.instant.length === 0 && Temporal.Now.instant() === undefined"));
}

static void a_date_becomes_an_instant(void)
{
    CHECK(lk_temporal_define_date(ctx));
    CHECK(holds("Object.getOwnPropertyNames(Date.prototype).slice(-2).join() === 'toTemporalInstant,constructor'"));
    CHECK(holds("Date.prototype.constructor === Date && Date.prototype.toTemporalInstant.length === 0"));
    CHECK(holds("new Date(1500).toTemporalInstant().nanoseconds === 1500000000n"));
    CHECK(holds("new Date(-1).toTemporalInstant().nanoseconds === -1000000n"));
    CHECK(holds("new Date(0).toTemporalInstant().nanoseconds === 0n"));
    CHECK(holds("new Date(8.64e15).toTemporalInstant().nanoseconds === 8640000000000000000000n"));
    js("new Date(NaN).toTemporalInstant()");
    CHECK(threw("RangeError"));
    js("Date.prototype.toTemporalInstant.call({})");
    CHECK(threw("TypeError"));
}

static void a_property_is_read_through_the_prototype(void)
{
    LkValue object = js("Object.create({ get year() { return 2000; } })");
    CHECK(Bun__Temporal__get(ctx, object, (const uint8_t *)"year", 4) == js("2000"));
    CHECK(Bun__Temporal__get(ctx, object, (const uint8_t *)"month", 5) == LK_UNDEFINED);
    CHECK(Bun__Temporal__get(ctx, js("({ get day() { throw new RangeError(); } })"), (const uint8_t *)"day", 3) == LK_EMPTY);
    CHECK(threw("RangeError"));
}

static void values_are_converted_as_the_engine_does_it(void)
{
    give("big", Bun__Temporal__toBigInt(ctx, js("'12'")));
    CHECK(holds("big === 12n"));
    CHECK(Bun__Temporal__toBigInt(ctx, js("1")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    give("text", Bun__Temporal__toPrimitiveString(ctx, js("({ toString() { return 'M01'; }, valueOf() { return 1; } })")));
    CHECK(holds("text === 'M01'"));
}

RUN_TESTS(
    { "the namespace has its classes", the_namespace_has_its_classes },
    { "a date becomes an instant", a_date_becomes_an_instant },
    { "a property is read through the prototype", a_property_is_read_through_the_prototype },
    { "values are converted as the engine does it", values_are_converted_as_the_engine_does_it },
    { "Intl is told before there is an object", intl_is_told_before_there_is_an_object })
