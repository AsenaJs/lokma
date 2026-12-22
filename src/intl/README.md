# bun_intl

The texts of `toLocaleString`, `toLocaleDateString`, `toLocaleTimeString` and of the time zone in `Date.prototype.toString`, for `en-US`. `src/jsc/intl_format.rs` exports it, `src/quickjs/glue/intl_format.c` reads the arguments.

## Tables

`data/` has zstd frames of text, opened at first use. `generate.ts` writes them from what the stock `bun` of a machine says (`bun src/intl/generate.ts`, with `zdump` and the zone files of the system). The words and patterns in them are those of CLDR, as ICU 79 gives them ([Unicode License v3](https://www.unicode.org/license.txt)).

| File | Lines | A line |
| --- | --- | --- |
| `en-dates.zst` | 1080 | A pattern for one set of fields. `date.rs` has the order: 864 for era, weekday, year, month, day, then 216 for hour cycle, hour, minute, second, day period, fraction |
| `en-currencies.zst` | 307 | `code;digits;symbol;narrow symbol;name of one;name of others` |
| `zones.zst` | 597 | `zone;name;summer;long name;summer;short name;summer`, sorted without regard to case. "Summer" is what the flag `isdst` of the system's zone file says |

## What differs from the stock `bun`

- Every language is formatted as `en-US`. The standard lets the default language stand in for one that is not there.
- `timeZoneName` uses the zone's names of today for all years from 1970 on. ICU has the names that a zone had then: Istanbul before 2016 was `Eastern European Standard Time`.
- The zone files are those of the system. ICU has its own, of another release.

## Not built

These throw a `RangeError`: `style: "unit"`, numbering systems other than `latn`, calendars other than `gregory`, `timeZoneName: "shortGeneric"` and `"longGeneric"`.

`Intl` itself is not there yet.
