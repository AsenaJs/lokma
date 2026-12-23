import * as b from "../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::namespace" });

const js = { returns: b.any, capability: "js", throws: true } as const;
const named = (names: string) => Object.fromEntries(names.split(" ").filter(Boolean).map(name => [name, b.any]));
const method = (names = "", length = 0) => ({ args: named(names), length, invalidThis: "accept", ...js }) as const;
const fn = (names = "", length = 0) => ({ args: named(names), length, ...js }) as const;
const getters = (names: string) =>
  Object.fromEntries(
    names.split(" ").map(name => [name, { getter: b.any, capability: "js", throws: true, invalidThis: "accept" } as const]),
  );

const hook = (names = "") =>
  ({ args: Object.fromEntries(names.split(" ").filter(Boolean).map(name => [name, b.any])), ...js }) as const;
const temporalClass = (name: string, module: string, definition: object) =>
  ({
    rustPath: `crate::${module}::${name}`,
    className: `Temporal.${name}`,
    configurable: true,
    enumerable: false,
    ...definition,
  }) as const;

const construct = (names: string, length: number) =>
  ({
    construct: { args: named(names), length, capability: "js", throws: true, passStructure: "onDemand" },
    call: { length, ...js, returns: b.any },
  }) as const;

export const nowInstant = b.fn({ name: "instant", export: "Bun__Temporal__nowInstant", ...hook() });
export const nowTimeZoneId = b.fn({ name: "timeZoneId", export: "Bun__Temporal__nowTimeZoneId", ...hook() });
export const nowPlainDateISO = b.fn({
  name: "plainDateISO",
  export: "Bun__Temporal__nowPlainDateISO",
  ...hook("timeZone"),
});
export const nowPlainDateTimeISO = b.fn({
  name: "plainDateTimeISO",
  export: "Bun__Temporal__nowPlainDateTimeISO",
  ...hook("timeZone"),
});
export const nowPlainTimeISO = b.fn({
  name: "plainTimeISO",
  export: "Bun__Temporal__nowPlainTimeISO",
  ...hook("timeZone"),
});

export const Duration = b.class(
  temporalClass("Duration", "duration", {
    ...construct(
      "years months weeks days hours minutes seconds milliseconds microseconds nanoseconds",
      0,
    ),
    proto: {
      with: { rustName: "with_fields", ...method("fields", 1) },
      negated: method(),
      abs: method(),
      add: method("other", 1),
      subtract: method("other", 1),
      round: method("roundTo", 1),
      total: method("totalOf", 1),
      toString: method("options"),
      toJSON: method(),
      toLocaleString: method(),
      valueOf: method(),
      ...getters("years months weeks days hours minutes seconds milliseconds microseconds nanoseconds sign blank"),
    },
    static: {
      from: fn("item", 1),
      compare: fn("one two options", 2),
    },
  }),
);

export const Instant = b.class(
  temporalClass("Instant", "instant", {
    ...construct("epochNanoseconds", 1),
    proto: {
      add: method("duration", 1),
      subtract: method("duration", 1),
      until: method("other options", 1),
      since: method("other options", 1),
      round: method("roundTo", 1),
      equals: method("other", 1),
      toString: method("options"),
      toJSON: method(),
      toLocaleString: method(),
      valueOf: method(),
      ...getters("epochMilliseconds epochNanoseconds"),
    },
    static: {
      from: fn("item", 1),
      fromEpochMilliseconds: fn("epochMilliseconds", 1),
      fromEpochNanoseconds: fn("epochNanoseconds", 1),
      compare: fn("one two", 2),
    },
  }),
);

export const PlainDate = b.class(
  temporalClass("PlainDate", "plain_date", {
    ...construct("year month day calendar", 3),
    proto: {
      withCalendar: method("calendar", 1),
      add: method("duration options", 1),
      subtract: method("duration options", 1),
      with: { rustName: "with_fields", ...method("fields options", 1) },
      until: method("other options", 1),
      since: method("other options", 1),
      equals: method("other", 1),
      toPlainDateTime: method("time"),
      toString: method("options"),
      toJSON: method(),
      toLocaleString: method(),
      valueOf: method(),
      ...getters(
        "calendarId year month monthCode day dayOfWeek dayOfYear weekOfYear yearOfWeek daysInWeek daysInMonth daysInYear monthsInYear inLeapYear era eraYear",
      ),
    },
    static: {
      from: fn("item options", 1),
      compare: fn("one two", 2),
    },
  }),
);

export const PlainDateTime = b.class(
  temporalClass("PlainDateTime", "plain_date_time", {
    ...construct("year month day hour minute second millisecond microsecond nanosecond calendar", 3),
    proto: {
      add: method("duration options", 1),
      subtract: method("duration options", 1),
      until: method("other options", 1),
      since: method("other options", 1),
      with: { rustName: "with_fields", ...method("fields options", 1) },
      withCalendar: method("calendar", 1),
      withPlainTime: method("time"),
      round: method("roundTo", 1),
      equals: method("other", 1),
      toPlainDate: method(),
      toPlainTime: method(),
      toString: method("options"),
      toJSON: method(),
      toLocaleString: method(),
      valueOf: method(),
      ...getters(
        "calendarId year month monthCode day hour minute second millisecond microsecond nanosecond dayOfWeek dayOfYear weekOfYear yearOfWeek daysInWeek daysInMonth daysInYear monthsInYear inLeapYear era eraYear",
      ),
    },
    static: {
      from: fn("item options", 1),
      compare: fn("one two", 2),
    },
  }),
);

export const PlainTime = b.class(
  temporalClass("PlainTime", "plain_time", {
    ...construct("hour minute second millisecond microsecond nanosecond", 0),
    proto: {
      add: method("duration", 1),
      subtract: method("duration", 1),
      with: { rustName: "with_fields", ...method("fields options", 1) },
      until: method("other options", 1),
      since: method("other options", 1),
      round: method("roundTo", 1),
      equals: method("other", 1),
      toString: method("options"),
      toJSON: method(),
      toLocaleString: method(),
      valueOf: method(),
      ...getters("hour minute second millisecond microsecond nanosecond"),
    },
    static: {
      from: fn("item options", 1),
      compare: fn("one two", 2),
    },
  }),
);
