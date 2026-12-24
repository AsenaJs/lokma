# bun_intl

The texts of `toLocaleString`, `toLocaleDateString`, `toLocaleTimeString`, of the time zone in `Date.prototype.toString`, and of `Intl.NumberFormat` and `Intl.DateTimeFormat`, for English (`en-US`) and Turkish (`tr-TR`), with the words of the other classes and the order of Turkish letters. `src/jsc/intl_format.rs` exports it, `src/quickjs/glue/intl_format.c` reads the arguments, `src/quickjs/glue/intl_object.c` is the global `Intl`.

## Tables

`data/` has zstd frames of text, opened at first use, and `zones.txt`, which is not packed: every program that prints a date needs it, and few of these need the reader of zstd. `generate.ts` writes them from what the stock `bun` of a machine says (`bun src/intl/generate.ts`, with `zdump` and the zone files of the system). The words and patterns in them are those of CLDR, as ICU 79 gives them ([Unicode License v3](https://www.unicode.org/license.txt)).

A language has these, `xx` being `en` or `tr`:

| File | A line |
| --- | --- |
| `xx-dates.zst` | A pattern for one set of fields. `date.rs` has the order: 864 for era, weekday, year, month, day, then 432 for hour cycle, hour, minute, second, day period, fraction digits |
| `xx-names.zst` | `type;code`, a tab and the name, as `Intl.DisplayNames` says it |
| `xx-currencies.zst` | `code;digits;symbol;narrow symbol;name of one;name of others[;plain]` |
| `xx-words.zst` | A key, a tab and a text: symbols and patterns of numbers, the patterns of units, words and patterns of dates, relative times, lists, durations, plural rules as regular expressions, and the letters that are ordered on their own |
| `xx-ranges.zst` | How `formatRange` writes two dates or times, for each set of fields and each greatest field that differs. The first line numbers the lines after it, since most repeat. `date.rs` has the order |
| `xx-zones.zst` | `long;long in summer;short;short in summer` for the zone in the same line of the second half of `zones.txt`. English has none |

For all languages: `zone-list.zst`, a zone of `Intl.supportedValuesOf("timeZone")`, and `zones.txt`: first the names, `name;summer;long name;summer;short name;summer[;offset]`, each set once, with `=` for a long name that is the same as the first one, then an empty line, then `zone;line of its names`, sorted without regard to case. "Summer" is what the flag `isdst` of the system's zone file says, or in a line with an offset (in seconds) that the zone has this offset.

### Another language

One entry of `languages` in `generate.ts` (its tag, plural rules and the letters that it orders), one of `LANGUAGES` in `tables.rs` and one of `intl_options_languages` in `intl_options.h`, then run `generate.ts`. A word that `date.rs` or `number.rs` asks for by a constant name also stands in `KEYS` of `tables.rs`: a name that is not there does not compile, and a test fails for a table without a line for it. What the entry cannot express, and therefore needs code: a calendar or digits other than Gregorian and Latin, month names that differ between a date and on their own, grouping other than by thousands, a minimum grouping of its own, and a collation that is more than letters that go after or before others.

## Order of letters

`src/icu` has the root order of CLDR only. `collation.rs` rewrites the letters of a language before they are compared: `ç` as `c` and `U+FFFF`, which has the highest primary weight, so that it follows every word with `c`. The table lists the letters in both normal forms, and every character that decomposes into one of them and further marks.

## What differs from the stock `bun`

- Every language but English and Turkish is formatted as `en-US`. The standard lets the default language stand in for one that is not there.
- Of the regions of Turkish only Turkey is there: `tr-CY` is formatted as `tr-TR` and resolved as `tr`.
- A letter with a mark of a lower combining class between it and the mark that makes it a Turkish one (`o`, a dot below, a diaeresis) is not seen as that letter.
- `formatRange` of a date format writes a second date before 1582 as its `format` does. The stock `bun` writes it in the Julian calendar there: `5/31/76 BC` where its `format` says `5/29/76 BC`.
- `formatRange` of rare sets of fields is written otherwise: a weekday and a month without a day; in Turkish a numeric month and year, or a `2-digit` day or month next to a numeric one, before two times of one day, and fractions of a second on two days; seconds or fractions next to an hour without minutes; a day period with fractions and an offset as zone name.
- `U+FFFF` in a text counts as the mark of `collation.rs`: `c` and `U+FFFF` is equal to `ç` in Turkish.
- `az` has its case mapping, not its order of letters.
- `timeZoneName` uses the zone's names of today for all years from 1970 on. ICU has the names that a zone had then: Istanbul before 2016 was `Eastern European Standard Time`.
- The zone files are those of the system. ICU has its own, of another release.
- `toLocaleString()` and its sisters without arguments follow a later change of `process.env.TZ`. The stock `bun` keeps the zone that it first saw.
- `resolvedOptions` says `en-US` for a language that is not there, and `supportedLocalesOf` keeps only tags of English and Turkish.
- `Intl.Collator` takes the keywords `kn` and `kf` of every language that the stock `bun` collates, though it says `en-US`. The first of these in a list is the one that is taken: `["de", "tr"]` sorts in the root order, which is the German one, as in the stock `bun`.
- A POSIX rule in `TZ` (`UTC-3`, `CET-1CEST`) is followed as the C library does. The stock `bun` takes most of them as the zone of the system.
- `Date` has whole minutes of offset, so before the time zones `toString` is off by the seconds of local mean time. `toLocaleString` has them.

## Not built

These throw a `RangeError`: numbering systems other than `latn`, calendars other than `gregory`, `timeZoneName: "shortGeneric"` and `"longGeneric"`.

## The classes in JavaScript

`PluralRules`, `ListFormat`, `RelativeTimeFormat`, `DisplayNames`, `Segmenter`, `Locale` and `DurationFormat` are in `src/js/internal/intl.ts`. They take their words from the tables. Where they differ from the stock `bun`:

- Words are found by the rules of UAX #29. ICU has dictionaries for Chinese, Japanese, Thai, Lao, Khmer and Burmese: here an ideograph or a letter of these is a word of its own.
- `Locale` knows the likely subtags of the most used languages only, and `maximize` of another one throws, as does one without a language. `getCalendars` and `getCollations` list only what there is, `getTimeZones` of a region throws.
- `DisplayNames` has no names of language variants: `de-1901` is treated as a code without a name.
- `DurationFormat` does not read an ISO 8601 text.
