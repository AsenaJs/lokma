# bun_intl

The texts of `toLocaleString`, `toLocaleDateString`, `toLocaleTimeString`, of the time zone in `Date.prototype.toString`, and of `Intl.NumberFormat` and `Intl.DateTimeFormat`, for English (`en` and `en-US`) on the Gregorian calendar, with the English words of the other classes. Everything else is made by `src/icu/lokma`: other languages, other regions of English, other calendars and digits, generic names of zones, rounding to steps, and ranges that begin before 15 October 1582. English is here because it is what a program gets that names no language: it needs no data of ICU, and is faster. `src/jsc/intl_format.rs` chooses and exports both, `src/quickjs/glue/intl_format.c` reads the arguments, `src/quickjs/glue/intl_object.c` is the global `Intl`.

## Tables

`data/` has zstd frames of text, opened at first use, and two tables of zones that are not packed, `zones.txt` and `zone-histories.bin`: every program that prints a date needs them, and few of these need the reader of zstd. `generate.ts` writes them from what the stock `bun` of a machine says (`bun src/intl/generate.ts`, with `zdump` and the zone files of the system). The words and patterns in them are those of CLDR, as ICU 79 gives them ([Unicode License v3](https://www.unicode.org/license.txt)).

English has these:

| File | A line |
| --- | --- |
| `en-dates.zst` | A pattern for one set of fields. `date.rs` has the order: 864 for era, weekday, year, month, day, then 432 for hour cycle, hour, minute, second, day period, fraction digits |
| `en-names.zst` | `type;code`, a tab and the name, as `Intl.DisplayNames` says it |
| `en-currencies.zst` | `code;digits;symbol;narrow symbol;name of one;name of others[;plain]` |
| `en-words.zst` | A key, a tab and a text: symbols and patterns of numbers, the patterns of units, words and patterns of dates, relative times, lists, durations, plural rules as regular expressions |
| `en-ranges.zst` | How `formatRange` writes two dates or times, for each set of fields and each greatest field that differs. The first line numbers the lines after it, since most repeat. `date.rs` has the order |

For all languages: `zone-list.zst`, a zone of `Intl.supportedValuesOf("timeZone")`, and `zones.txt`: first the names, `name;summer;long name;summer;short name;summer[;offset]`, each set once, with `=` for a long name that is the same as the first one, then an empty line, then `zone;line of its names`, sorted without regard to case. "Summer" is what the flag `isdst` of the system's zone file says, or in a line with an offset (in seconds) that the zone has this offset.

`zone-histories.bin` has when the clocks of each zone changed. `Date`, `Temporal` and `Intl` go by it, not by the zone files of the system (`src/jsc/own_zones.rs`). `generate-histories.ts` makes it from `tzdata.zi` of the [IANA time zone database](https://www.iana.org/time-zones), which is in the public domain. Its first line has the version, now 2026f. `history.rs` describes the format. `zones.txt` has to be made first: the table goes by its lines.

## What differs from the stock `bun`

- `formatRange` of rare sets of fields is written otherwise: a weekday and a month without a day; seconds or fractions next to an hour without minutes; a day period with fractions and an offset as zone name.
- `timeZoneName` uses the zone's names of today for all years from 1970 on. ICU has the names that a zone had then: Istanbul before 2016 was `Eastern European Standard Time`.
- The histories here are those of tzdata 2026f, the stock's ICU has 2026e, which is also what `src/icu` of Lokma has and answers with for other languages. As in the stock, a newer tzdata of the system changes nothing. The zone files of the system only answer for a zone that is not here.
- `toLocaleString()` and its sisters without arguments follow a later change of `process.env.TZ`. The stock `bun` keeps the zone that it first saw.
- A POSIX rule in `TZ` (`UTC-3`, `CET-1CEST`) is followed as the C library does. The stock `bun` takes most of them as the zone of the system.
- `Date` has whole minutes of offset, so before the time zones `toString` is off by the seconds of local mean time. `toLocaleString` has them.

## The classes in JavaScript

`PluralRules`, `ListFormat`, `RelativeTimeFormat`, `DisplayNames`, `Segmenter`, `Locale` and `DurationFormat` are in `src/js/internal/intl.ts`. In English they take their words from the tables here. For every other language they ask ICU (`src/icu/lokma/ask.rs`), and so does a `Segmenter` of words in English for a text with letters that need a dictionary.
