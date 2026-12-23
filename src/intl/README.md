# bun_intl

The texts of `toLocaleString`, `toLocaleDateString`, `toLocaleTimeString`, of the time zone in `Date.prototype.toString`, and of `Intl.NumberFormat` and `Intl.DateTimeFormat`, for `en-US`. `src/jsc/intl_format.rs` exports it, `src/quickjs/glue/intl_format.c` reads the arguments, `src/quickjs/glue/intl_object.c` is the global `Intl`.

## Tables

`data/` has zstd frames of text, opened at first use. `generate.ts` writes them from what the stock `bun` of a machine says (`bun src/intl/generate.ts`, with `zdump` and the zone files of the system). The words and patterns in them are those of CLDR, as ICU 79 gives them ([Unicode License v3](https://www.unicode.org/license.txt)).

| File | Lines | A line |
| --- | --- | --- |
| `en-dates.zst` | 1296 | A pattern for one set of fields. `date.rs` has the order: 864 for era, weekday, year, month, day, then 432 for hour cycle, hour, minute, second, day period, fraction digits |
| `en-names.zst` | 2488 | `type;code`, a tab and the name, as `Intl.DisplayNames` says it |
| `en-currencies.zst` | 307 | `code;digits;symbol;narrow symbol;name of one;name of others` |
| `zone-list.zst` | 445 | A zone of `Intl.supportedValuesOf("timeZone")` |
| `zones.zst` | 597 | `zone;name;summer;long name;summer;short name;summer[;offset]`, sorted without regard to case. "Summer" is what the flag `isdst` of the system's zone file says, or in a line with an offset (in seconds) that the zone has this offset |

## What differs from the stock `bun`

- Every language is formatted as `en-US`. The standard lets the default language stand in for one that is not there.
- `timeZoneName` uses the zone's names of today for all years from 1970 on. ICU has the names that a zone had then: Istanbul before 2016 was `Eastern European Standard Time`.
- The zone files are those of the system. ICU has its own, of another release.
- `toLocaleString()` and its sisters without arguments follow a later change of `process.env.TZ`. The stock `bun` keeps the zone that it first saw.
- `resolvedOptions` says `en-US` (or `en`) for every language, and `supportedLocalesOf` keeps only tags of English.
- `Intl.Collator` takes the keywords `kn` and `kf` of every language that the stock `bun` collates, though it says `en-US`.
- A POSIX rule in `TZ` (`UTC-3`, `CET-1CEST`) is followed as the C library does. The stock `bun` takes most of them as the zone of the system.
- `Date` has whole minutes of offset, so before the time zones `toString` is off by the seconds of local mean time. `toLocaleString` has them.

## Not built

These throw a `RangeError`: `style: "unit"`, numbering systems other than `latn`, calendars other than `gregory`, `timeZoneName: "shortGeneric"` and `"longGeneric"`.

`formatRange` and `formatRangeToParts` are not there.

## The classes in JavaScript

`PluralRules`, `ListFormat`, `RelativeTimeFormat`, `DisplayNames`, `Segmenter`, `Locale` and `DurationFormat` are in `src/js/internal/intl.ts`, with their English texts. Where they differ from the stock `bun`:

- Words are found by the rules of UAX #29. ICU has dictionaries for Chinese, Japanese, Thai, Lao, Khmer and Burmese: here an ideograph or a letter of these is a word of its own.
- `Locale` knows the likely subtags of the most used languages only, and `maximize` of another one throws, as does one without a language. `getCalendars` and `getCollations` list only what there is, `getTimeZones` of a region throws.
- `DisplayNames` has no names of language variants: `de-1901` is treated as a code without a name.
- An `Intl.Locale` of another realm (`node:vm`) is not recognized in a list of locales.
- `DurationFormat` does not read an ISO 8601 text.
