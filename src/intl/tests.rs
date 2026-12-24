//! The expected texts are what the stock `bun` 1.5.0 prints for the same input.

use crate::date::{DateOptions, date_parts, date_range, format_date, resolved};
use crate::names::display_name;
use crate::number::*;
use crate::history::{name_of, zone_named};
use crate::tables::{ENGLISH, KEYS, unpack, zones};
use crate::zone::{NAME_LONG, NAME_LONG_OFFSET, NAME_SHORT, NAME_SHORT_OFFSET, ZoneAt, date_string_zone_name};
use bun_time_zone::Zone;

fn decimal() -> NumberOptions {
    NumberOptions {
        style: STYLE_DECIMAL,
        currency_display: CURRENCY_SYMBOL,
        accounting: 0,
        notation: NOTATION_STANDARD,
        compact_long: 0,
        grouping: GROUPING_AUTO,
        sign_display: SIGN_AUTO,
        rounding_mode: ROUND_HALF_EXPAND,
        digits: DIGITS_FRACTION,
        strip_if_integer: 0,
        minimum_integer: 1,
        minimum_fraction: 0,
        maximum_fraction: 3,
        minimum_significant: 0,
        maximum_significant: 0,
        currency: *b"\0\0\0",
        rounding_increment: 1,
        locale: 0,
        unit_display: UNIT_SHORT,
        unit: 0,
        per_unit: 0,
    }
}

fn unit(name: &str, per: &str, unit_display: u8) -> NumberOptions {
    let place = |name: &str| UNITS.iter().position(|&unit| unit == name).map_or(0, |at| at as u8 + 1);
    NumberOptions {
        style: STYLE_UNIT,
        unit: place(name),
        per_unit: place(per),
        unit_display,
        ..decimal()
    }
}

fn range(options: NumberOptions, start: &str, end: &str) -> String {
    format_range(&options, start.as_bytes(), end.as_bytes()).into_text()
}

#[test]
fn units_and_compound_units() {
    assert_eq!(number(unit("kilometer", "hour", UNIT_LONG), "1"), "1 kilometer per hour");
    assert_eq!(number(unit("kilometer", "hour", UNIT_NARROW), "-2.5"), "-2.5km/h");
    assert_eq!(number(unit("acre", "day", UNIT_SHORT), "5"), "5 ac/d");
}

#[test]
fn a_unit_in_its_parts() {
    let parts = |options: NumberOptions, text: &str| number_parts(&options, text.as_bytes()).into_list();
    assert_eq!(
        parts(unit("meter", "", UNIT_LONG), "-2"),
        list("minusSign|-|integer|2|literal| |unit|meters|")
    );
    assert_eq!(parts(unit("meter", "", UNIT_NARROW), "2"), list("integer|2|unit|m|"));
    assert_eq!(
        format_range(&unit("celsius", "", UNIT_LONG), b"2", b"3").into_list(),
        list("integer|2|startRange|literal|–|shared|integer|3|endRange|literal| |shared|unit|degrees Celsius|shared|")
    );
}

#[test]
fn ranges_of_numbers() {
    for (options, start, end, expected) in [
        (decimal(), "3", "5", "3–5"),
        (decimal(), "3", "3.0001", "~3"),
        (decimal(), "-5", "-3", "-5 – -3"),
        (decimal(), "-0", "0", "-0 – 0"),
        (dollars(), "3", "5", "$3.00 – $5.00"),
        (dollars(), "-5", "-3", "-$5.00–3.00"),
        (compact(), "500", "1500", "500–1.5K"),
        (compact(), "1500", "500", "1.5K – 500"),
        (unit("liter", "", UNIT_LONG), "0", "1", "0–1 liters"),
        (unit("liter", "", UNIT_LONG), "1", "1", "~1 liter"),
    ] {
        assert_eq!(range(options, start, end), expected, "{start} {end}");
    }
    assert_eq!(
        format_range(&decimal(), b"1", b"2").into_list(),
        list("integer|1|startRange|literal|–|shared|integer|2|endRange|")
    );
}

fn dollars() -> NumberOptions {
    NumberOptions {
        style: STYLE_CURRENCY,
        minimum_fraction: 2,
        maximum_fraction: 2,
        currency: *b"USD",
        ..decimal()
    }
}

fn compact() -> NumberOptions {
    NumberOptions {
        notation: NOTATION_COMPACT,
        grouping: GROUPING_MIN2,
        digits: DIGITS_MORE_PRECISION,
        maximum_fraction: 0,
        minimum_significant: 1,
        maximum_significant: 2,
        ..decimal()
    }
}

fn number(options: NumberOptions, text: &str) -> String {
    format_number(&options, text.as_bytes())
}

#[test]
fn numbers_are_grouped_and_rounded_on_their_text() {
    for (text, expected) in [
        ("1234567.891", "1,234,567.891"),
        ("1.0005", "1.001"),
        ("0.0005", "0.001"),
        ("0.00025", "0"),
        ("-0.0001", "-0"),
        ("-0", "-0"),
        ("999999.9995", "1,000,000"),
        ("1e+21", "1,000,000,000,000,000,000,000"),
        ("1.5e-7", "0"),
        ("NaN", "NaN"),
        ("-Infinity", "-∞"),
        ("12345678901234567890", "12,345,678,901,234,567,890"),
    ] {
        assert_eq!(number(decimal(), text), expected, "{text}");
    }
}

#[test]
fn currencies() {
    assert_eq!(number(dollars(), "1234.5"), "$1,234.50");
    assert_eq!(number(dollars(), "-0"), "-$0.00");
    let accounting = NumberOptions { accounting: 1, ..dollars() };
    assert_eq!(number(accounting, "-5"), "($5.00)");
    let code = NumberOptions { currency_display: CURRENCY_CODE, ..dollars() };
    assert_eq!(number(code, "-1.5"), "-USD\u{a0}1.50");
    assert_eq!(number(code, "NaN"), "USDNaN");
    let name = NumberOptions { currency_display: CURRENCY_NAME, ..dollars() };
    assert_eq!(number(name, "1"), "1.00 US dollars");
    let franc = NumberOptions { currency: *b"CHF", ..dollars() };
    assert_eq!(number(franc, "2"), "CHF\u{a0}2.00");
    let lira = NumberOptions {
        currency: *b"TRY",
        currency_display: CURRENCY_NARROW_SYMBOL,
        ..dollars()
    };
    assert_eq!(number(lira, "2"), "₺2.00");
    let unknown = NumberOptions { currency: *b"XYZ", ..dollars() };
    assert_eq!(number(unknown, "1234.5"), "XYZ\u{a0}1,234.50");
    assert_eq!(currency_digits(*b"JPY"), 0);
    assert_eq!(currency_digits(*b"KWD"), 3);
    assert_eq!(currency_digits(*b"XYZ"), 2);
}

#[test]
fn one_of_a_currency_goes_by_the_value() {
    let name = NumberOptions {
        currency_display: CURRENCY_NAME,
        minimum_fraction: 0,
        maximum_fraction: 0,
        ..dollars()
    };
    let padded = NumberOptions { minimum_integer: 2, ..name };
    let scientific = NumberOptions { notation: NOTATION_SCIENTIFIC, ..name };
    let engineering = NumberOptions { notation: NOTATION_ENGINEERING, ..name };
    let short = NumberOptions {
        style: STYLE_CURRENCY,
        currency_display: CURRENCY_NAME,
        currency: *b"USD",
        ..compact()
    };
    let fraction = NumberOptions { minimum_fraction: 1, maximum_fraction: 1, ..name };
    for (options, text, expected) in [
        (name, "1", "1 US dollar"),
        (name, "-1", "-1 US dollar"),
        (name, "NaN", "NaN US dollars"),
        (name, "Infinity", "∞ US dollars"),
        (padded, "1", "01 US dollar"),
        (scientific, "1", "1E0 US dollar"),
        (scientific, "10", "1E1 US dollars"),
        (engineering, "1", "1E0 US dollar"),
        (short, "1", "1 US dollar"),
        (short, "1000", "1K US dollars"),
        (fraction, "1", "1.0 US dollars"),
    ] {
        assert_eq!(number(options, text), expected, "{text}");
    }
}

#[test]
fn compact_and_scientific_notation() {
    for (text, expected) in [
        ("999", "999"),
        ("1000", "1K"),
        ("1234", "1.2K"),
        ("123456", "123K"),
        ("999999", "1M"),
        ("0.000123456", "0.00012"),
        ("-1500", "-1.5K"),
        ("1234000000000000000", "1,234,000T"),
    ] {
        assert_eq!(number(compact(), text), expected, "{text}");
    }
    let long = NumberOptions { compact_long: 1, ..compact() };
    assert_eq!(number(long, "1234567"), "1.2 million");
    let scientific = NumberOptions { notation: NOTATION_SCIENTIFIC, ..decimal() };
    assert_eq!(number(scientific, "-1234567.891"), "-1.235E6");
    assert_eq!(number(scientific, "999999.5"), "1E6");
    assert_eq!(number(scientific, "0"), "0E0");
    let engineering = NumberOptions { notation: NOTATION_ENGINEERING, ..decimal() };
    assert_eq!(number(engineering, "0.000123456"), "123.456E-6");
}

#[test]
fn rounding_modes() {
    let whole = |mode| NumberOptions {
        rounding_mode: mode,
        maximum_fraction: 0,
        ..decimal()
    };
    let texts = ["1.5", "2.5", "-1.5", "-2.5", "1.4", "-1.6", "0.0001", "-0.0001"];
    for (mode, expected) in [
        (ROUND_CEIL, "2 3 -1 -2 2 -1 1 -0"),
        (ROUND_FLOOR, "1 2 -2 -3 1 -2 0 -1"),
        (ROUND_EXPAND, "2 3 -2 -3 2 -2 1 -1"),
        (ROUND_TRUNC, "1 2 -1 -2 1 -1 0 -0"),
        (ROUND_HALF_CEIL, "2 3 -1 -2 1 -2 0 -0"),
        (ROUND_HALF_FLOOR, "1 2 -2 -3 1 -2 0 -0"),
        (ROUND_HALF_EXPAND, "2 3 -2 -3 1 -2 0 -0"),
        (ROUND_HALF_TRUNC, "1 2 -1 -2 1 -2 0 -0"),
        (ROUND_HALF_EVEN, "2 2 -2 -2 1 -2 0 -0"),
    ] {
        let got = texts.map(|text| number(whole(mode), text)).join(" ");
        assert_eq!(got, expected, "mode {mode}");
    }
}

#[test]
fn rounding_to_increments() {
    let nickels = NumberOptions {
        rounding_increment: 5,
        minimum_fraction: 1,
        maximum_fraction: 1,
        ..decimal()
    };
    assert_eq!(number(nickels, "1234.5678"), "1,234.5");
    assert_eq!(number(nickels, "0.25"), "0.5");
    assert_eq!(number(nickels, "9.75"), "10.0");
}

fn zone(name: &'static str, offset: i32, is_summer: bool) -> ZoneAt<'static> {
    ZoneAt {
        name: name.as_bytes(),
        offset,
        is_summer,
    }
}

/// 2024-01-05T13:04:09.007Z
const TIME: f64 = 1_704_459_849_007.0;

fn date(options: DateOptions) -> String {
    format_date(&options, TIME, &zone("UTC", 0, false))
}

#[test]
fn date_and_time_fields() {
    let numeric = DateOptions {
        year: 1,
        month: 1,
        day: 1,
        hour: 1,
        minute: 1,
        second: 1,
        ..DateOptions::default()
    };
    assert_eq!(date(numeric), "1/5/2024, 1:04:09 PM");
    let long = DateOptions {
        weekday: 3,
        year: 1,
        month: 5,
        day: 1,
        hour: 1,
        minute: 2,
        ..DateOptions::default()
    };
    assert_eq!(date(long), "Friday, January 5, 2024 at 1:04 PM");
    let weekday = DateOptions {
        weekday: 2,
        hour: 1,
        ..DateOptions::default()
    };
    assert_eq!(date(weekday), "Fri 1 PM");
    let era = DateOptions {
        era: 2,
        year: 2,
        month: 4,
        day: 2,
        ..DateOptions::default()
    };
    assert_eq!(date(era), "Jan 05, 24 AD");
    let day_period = DateOptions {
        hour: 1,
        day_period: 2,
        ..DateOptions::default()
    };
    assert_eq!(date(day_period), "1 in the afternoon");
    let fraction = DateOptions {
        minute: 2,
        second: 2,
        fraction_digits: 3,
        ..DateOptions::default()
    };
    assert_eq!(date(fraction), "04:09.007");
}

#[test]
fn date_styles() {
    let style = |date_style, time_style, hour_cycle| DateOptions {
        date_style,
        time_style,
        hour_cycle,
        ..DateOptions::default()
    };
    assert_eq!(
        date(style(1, 1, 0)),
        "Friday, January 5, 2024 at 1:04:09 PM Coordinated Universal Time"
    );
    assert_eq!(date(style(3, 2, 0)), "Jan 5, 2024, 1:04:09 PM UTC");
    assert_eq!(date(style(4, 0, 0)), "1/5/24");
    assert_eq!(date(style(0, 4, 3)), "13:04");
}

#[test]
fn zone_names() {
    let istanbul = zone("europe/istanbul", 3 * 3600, false);
    assert_eq!(date_string_zone_name(&istanbul), "Türkiye Standard Time");
    let london = zone("Europe/London", 0, false);
    assert_eq!(date_string_zone_name(&london), "GMT+00:00");
    let dublin_summer = zone("Europe/Dublin", 3600, false);
    assert_eq!(date_string_zone_name(&dublin_summer), "Irish Standard Time");
    let fixed = zone("Etc/GMT+5", -5 * 3600, false);
    assert_eq!(date_string_zone_name(&fixed), "GMT-05:00");
    let options = DateOptions {
        hour: 1,
        zone_name: NAME_SHORT,
        ..DateOptions::default()
    };
    let new_york = zone("America/New_York", -5 * 3600, false);
    assert_eq!(format_date(&options, TIME, &new_york), "8 AM EST");
    let long = DateOptions {
        zone_name: NAME_LONG,
        ..options
    };
    assert_eq!(
        format_date(&long, TIME, &new_york),
        "8 AM Eastern Standard Time"
    );
    assert_eq!(format_date(&options, TIME, &istanbul), "4 PM GMT+3");
}

#[test]
fn before_1970_only_utc_has_a_name() {
    let text = |name, zone_name| {
        let options = DateOptions {
            hour: 1,
            zone_name,
            ..DateOptions::default()
        };
        format_date(&options, -312_249_600_000.0, &zone(name, 0, false))
    };
    assert_eq!(text("UTC", NAME_SHORT), "12 AM UTC");
    assert_eq!(text("UTC", NAME_LONG), "12 AM Coordinated Universal Time");
    for name in ["GMT", "Etc/GMT", "Africa/Abidjan", "+00:00"] {
        assert_eq!(text(name, NAME_SHORT), "12 AM GMT+0", "{name}");
        assert_eq!(text(name, NAME_LONG), "12 AM GMT+00:00", "{name}");
    }
}

fn list(text: &str) -> String {
    text.replace('|', "\0")
}

#[test]
fn a_number_in_its_parts() {
    assert_eq!(
        number_parts(&dollars(), b"-1234.5").into_list(),
        list("minusSign|-|currency|$|integer|1|group|,|integer|234|decimal|.|fraction|50|")
    );
    assert_eq!(
        number_parts(&compact(), b"1234567").into_list(),
        list("integer|1|decimal|.|fraction|2|compact|M|")
    );
}

fn date_range_of(options: DateOptions, start: i64, end: i64) -> String {
    let utc = zone("Etc/UTC", 0, false);
    date_range(&options, (start as f64, &utc), (end as f64, &utc)).into_text()
}

#[test]
fn ranges_of_dates() {
    const FIRST: i64 = 1_704_423_849_000;
    const HOUR: i64 = 3_600_000;
    let medium = DateOptions {
        year: 1,
        month: 4,
        day: 1,
        ..DateOptions::default()
    };
    let clock = DateOptions {
        hour: 1,
        minute: 1,
        ..DateOptions::default()
    };
    let both = DateOptions { hour: 1, minute: 2, ..medium };
    assert_eq!(date_range_of(medium, FIRST, FIRST + HOUR), "Jan 5, 2024");
    assert_eq!(date_range_of(medium, FIRST, FIRST + 24 * HOUR), "Jan 5 – 6, 2024");
    assert_eq!(date_range_of(clock, FIRST, FIRST + HOUR), "3:04 – 4:04 AM");
    assert_eq!(date_range_of(both, FIRST, FIRST + HOUR), "Jan 5, 2024, 3:04 – 4:04 AM");
    assert_eq!(date_range_of(clock, FIRST, FIRST + 24 * HOUR), "1/5/2024, 3:04 AM – 1/6/2024, 3:04 AM");
}

const INSTANT: i64 = 1_704_441_847_100;
const DAY: i64 = 86_400_000;

fn franc(accounting: u8) -> NumberOptions {
    NumberOptions {
        currency: *b"CHF",
        accounting,
        ..dollars()
    }
}

#[test]
fn the_space_after_a_currency_is_the_first_number_s() {
    assert_eq!(range(franc(0), "1", "Infinity"), "CHF\u{a0}1.00–∞");
    assert_eq!(range(franc(0), "Infinity", "1"), "CHF∞–1.00");
    assert_eq!(range(franc(1), "-Infinity", "-1"), "(CHF∞–1.00)");
}

#[test]
fn a_compact_percent_unit_is_not_a_sign() {
    let percent = NumberOptions {
        notation: NOTATION_COMPACT,
        grouping: GROUPING_MIN2,
        digits: DIGITS_MORE_PRECISION,
        maximum_fraction: 0,
        minimum_significant: 1,
        maximum_significant: 2,
        ..unit("percent", "", UNIT_SHORT)
    };
    assert_eq!(range(percent, "3", "5"), "3–5%");
}

#[test]
fn literals_next_to_each_other_are_one_part() {
    let parts = |start: &str, end: &str| format_range(&franc(1), start.as_bytes(), end.as_bytes()).into_list();
    assert_eq!(
        parts("-Infinity", "1"),
        list("literal|(|startRange|currency|CHF|startRange|infinity|∞|startRange|literal|) – |startRange|currency|CHF|endRange|literal|\u{a0}|endRange|integer|1|endRange|decimal|.|endRange|fraction|00|endRange|")
    );
    assert_eq!(
        parts("1", "-Infinity"),
        list("currency|CHF|startRange|literal|\u{a0}|startRange|integer|1|startRange|decimal|.|startRange|fraction|00|startRange|literal| – (|shared|currency|CHF|endRange|infinity|∞|endRange|literal|)|endRange|")
    );
}

#[test]
fn two_days_with_a_time_get_the_date_up_to_what_differs() {
    let clock = DateOptions {
        hour: 1,
        minute: 1,
        ..DateOptions::default()
    };
    let month = DateOptions { month: 5, ..clock };
    let weekday = DateOptions {
        weekday: 2,
        hour: 1,
        ..DateOptions::default()
    };
    let year = DateOptions {
        year: 1,
        hour: 1,
        ..DateOptions::default()
    };
    assert_eq!(
        date_range_of(month, INSTANT, INSTANT + DAY),
        "January 5 at 8:04 AM – January 6 at 8:04 AM"
    );
    assert_eq!(date_range_of(weekday, INSTANT, INSTANT + DAY), "5 Fri, 8 AM – 6 Sat, 8 AM");
    assert_eq!(
        date_range_of(weekday, INSTANT, INSTANT + 40 * DAY),
        "Fri, 1/5, 8 AM – Wed, 2/14, 8 AM"
    );
    assert_eq!(
        date_range_of(year, INSTANT, INSTANT + 40 * DAY),
        "1/5/2024, 8 AM – 2/14/2024, 8 AM"
    );
}

#[test]
fn two_days_have_no_leading_zero_on_a_12_hour_clock() {
    let padded = DateOptions {
        hour: 2,
        minute: 2,
        ..DateOptions::default()
    };
    assert_eq!(
        date_range_of(padded, INSTANT, INSTANT + DAY),
        "1/5/2024, 8:04 AM – 1/6/2024, 8:04 AM"
    );
    assert_eq!(
        date_range_of(DateOptions { hour_cycle: 3, ..padded }, INSTANT, INSTANT + DAY),
        "1/5/2024, 08:04 – 1/6/2024, 08:04"
    );
}

#[test]
fn a_short_time_style_shows_the_other_era() {
    let before = INSTANT - 2100 * 365 * DAY;
    let style = |date_style, time_style| DateOptions {
        date_style,
        time_style,
        ..DateOptions::default()
    };
    assert_eq!(
        date_range_of(style(2, 4), before, INSTANT),
        "May 29, 76 BC at 8:04 AM – January 5, 2024 AD at 8:04 AM"
    );
    assert_eq!(
        date_range_of(style(4, 4), before, INSTANT),
        "5/29/76 BC, 8:04 AM – 1/5/24 AD, 8:04 AM"
    );
    assert_eq!(
        date_range_of(style(2, 3), before, INSTANT),
        "May 29, 76 at 8:04:07 AM – January 5, 2024 at 8:04:07 AM"
    );
}

#[test]
fn a_zone_name_without_a_time_adds_no_fields() {
    let zoned = |options: DateOptions| DateOptions {
        zone_name: NAME_SHORT,
        ..options
    };
    let day = zoned(DateOptions {
        day: 1,
        ..DateOptions::default()
    });
    let year = zoned(DateOptions {
        year: 1,
        ..DateOptions::default()
    });
    let month = zoned(DateOptions {
        month: 4,
        ..DateOptions::default()
    });
    assert_eq!(date_range_of(day, INSTANT, INSTANT + 3 * DAY), "5, UTC – 8, UTC");
    assert_eq!(date_range_of(year, INSTANT, INSTANT + 3 * DAY), "2024, UTC");
    assert_eq!(date_range_of(month, INSTANT, INSTANT + 366 * DAY), "Jan, UTC – Jan, UTC");
    let offset = |options: DateOptions| DateOptions {
        zone_name: NAME_SHORT_OFFSET,
        ..options
    };
    assert_eq!(date_range_of(offset(day), INSTANT, INSTANT + 3 * DAY), "5 – 8");
    assert_eq!(date_range_of(offset(month), INSTANT, INSTANT + 40 * DAY), "Jan, GMT+0 – Feb, GMT+0");
}

#[test]
fn a_range_in_one_day_with_a_date_has_the_short_zone_name() {
    let full = DateOptions {
        date_style: 1,
        time_style: 1,
        ..DateOptions::default()
    };
    let fields = |zone_name| DateOptions {
        year: 1,
        month: 1,
        day: 1,
        hour: 1,
        minute: 1,
        second: 1,
        zone_name,
        ..DateOptions::default()
    };
    assert_eq!(
        date_range_of(full, INSTANT, INSTANT + 1000),
        "Friday, January 5, 2024, 8:04:07 AM UTC – 8:04:08 AM UTC"
    );
    assert_eq!(
        date_range_of(fields(NAME_LONG), INSTANT, INSTANT + 1000),
        "1/5/2024, 8:04:07 AM UTC – 8:04:08 AM UTC"
    );
    assert_eq!(
        date_range_of(fields(NAME_LONG_OFFSET), INSTANT, INSTANT + 1000),
        "1/5/2024, 8:04:07 AM – 8:04:08 AM"
    );
}

#[test]
fn a_date_in_its_parts() {
    let options = DateOptions {
        hour: 1,
        ..DateOptions::default()
    };
    assert_eq!(
        date_parts(&options, TIME, &zone("UTC", 0, false)).into_list(),
        list("hour|1|literal| |dayPeriod|PM|")
    );
}

#[test]
fn resolved_widths_are_the_ones_of_the_pattern() {
    let fields = resolved(&DateOptions {
        hour: 1,
        minute: 1,
        ..DateOptions::default()
    });
    assert_eq!((fields.hour, fields.minute, fields.hour_cycle), (1, 2, 2));
    let styled = resolved(&DateOptions {
        date_style: 3,
        ..DateOptions::default()
    });
    assert_eq!((styled.date_style, styled.month, styled.hour_cycle), (3, 0, 0));
}

#[test]
fn the_name_of_a_zone_next_to_what_stands_in_brackets() {
    let fraction = DateOptions {
        hour: 1,
        fraction_digits: 2,
        zone_name: NAME_SHORT,
        ..DateOptions::default()
    };
    assert_eq!(date(fraction), "1 PM UTC ├F14: 00┤");
    let period = DateOptions {
        second: 1,
        day_period: 2,
        zone_name: NAME_SHORT,
        ..DateOptions::default()
    };
    assert_eq!(date(period), "9 UTC");
}

#[test]
fn english_names() {
    assert_eq!(display_name(b"region;US"), Some("United States"));
    assert_eq!(display_name(b"language;en-US"), Some("American English"));
    assert_eq!(display_name(b"short/region;US"), Some("US"));
    assert_eq!(display_name(b"calendar;islamic"), Some("Hijri Calendar"));
    assert_eq!(display_name(b"region;QQ"), None);
    assert_eq!(display_name(b"region"), None);
}

#[test]
fn there_is_a_line_for_every_key() {
    for name in KEYS {
        assert!(ENGLISH.words.value(name.as_bytes()).is_some(), "{name}");
    }
}

fn time(year: i64, month: i64, day: i64, hour: i64) -> i64 {
    bun_time_zone::Date { year, month, day }.days() * 86400 + hour * 3600
}

#[test]
fn a_zone_without_the_files_of_the_system() {
    let berlin = zone_named(b"Europe/Berlin").unwrap();
    let hours = |time| (berlin.offset_at(time), berlin.is_summer_at(time));
    assert_eq!(hours(time(1890, 1, 1, 0)), (3208, false));
    assert_eq!(hours(time(1945, 6, 1, 0)), (3 * 3600, true));
    assert_eq!(hours(time(2026, 3, 29, 0)), (3600, false));
    assert_eq!(hours(time(2026, 3, 29, 1)), (2 * 3600, true));
    assert_eq!(hours(time(2099, 7, 1, 0)), (2 * 3600, true));
    let offset = |name: &[u8], time| zone_named(name).unwrap().offset_at(time);
    assert_eq!(offset(b"Asia/Tokyo", time(2026, 6, 1, 12)), 9 * 3600);
    assert_eq!(offset(b"asia/KOLKATA", time(2026, 6, 1, 12)), 19800);
    assert_eq!(offset(b"Etc/GMT+3", 0), -3 * 3600);
    assert_eq!(offset(b"Africa/Monrovia", time(1960, 1, 1, 0)), -2670);
    assert_eq!(offset(b"Pacific/Apia", time(2011, 12, 30, 9)), -10 * 3600);
    assert_eq!(offset(b"Pacific/Apia", time(2011, 12, 30, 10)), 14 * 3600);
    for unknown in [&b""[..], b"Nowhere/City", b"Europe", b"Factory", b"posixrules", b"GMT+3", b"../UTC"] {
        assert!(zone_named(unknown).is_none(), "{unknown:?}");
    }
}

#[test]
fn every_zone_has_a_history() {
    let names: Vec<_> = zones().1.iter().map(|line| line.split(';').next().unwrap()).collect();
    assert_eq!(names.len(), 597);
    for name in names {
        let zone = zone_named(name.as_bytes()).unwrap_or_else(|| panic!("{name}"));
        assert!(zone.offset_at(0).abs() <= 14 * 3600, "{name}");
    }
}

#[test]
fn the_name_of_a_copied_zone_file() {
    let name = |name: &[u8]| name_of(&zone_named(name).unwrap());
    assert_eq!(name(b"US/Eastern"), Some("America/New_York"));
    assert_eq!(name(b"Arctic/Longyearbyen"), Some("Europe/Berlin"));
    assert_eq!(name(b"Asia/Calcutta"), Some("Asia/Kolkata"));
    assert!(zone_named(b"Etc/UTC").unwrap().is_utc() && Zone::UTC.is_utc());
    assert!(!zone_named(b"Africa/Abidjan").unwrap().is_utc() && !zone_named(b"Etc/GMT+3").unwrap().is_utc());
    let until_2037 = zone_named(b"Europe/Berlin").unwrap();
    let mut changes = Vec::new();
    let mut last = 0;
    while let Some(change) = until_2037.change_after(last).filter(|&change| change < time(2038, 1, 1, 0)) {
        changes.push((change, (until_2037.offset_at(change), until_2037.is_summer_at(change))));
        last = change;
    }
    let rule = b"CET-1CEST,M3.5.0,M10.5.0/3";
    let file = Zone::of_history((3600, false), changes.clone(), rule).unwrap();
    assert_eq!(name_of(&file), Some("Europe/Berlin"));
    changes[10].1 = (0, false);
    assert_eq!(name_of(&Zone::of_history((3600, false), changes, rule).unwrap()), None);
}

#[test]
fn the_histories_say_their_version() {
    let table = unpack(include_bytes!("data/zone-histories.zst")).unwrap();
    assert!(table.starts_with(b"tzdata 2026f\n"));
}
