//! `ToTemporalDate` and its relatives: an object of `Temporal`, an object with fields, or a string.

use bun_jsc::{JSGlobalObject, JSValue, JsResult};
use temporal_rs::fields::{
    CalendarFields, DateTimeFields, YearMonthCalendarFields, ZonedDateTimeFields,
};
use temporal_rs::options::{Disambiguation, OffsetDisambiguation, Overflow, RelativeTo};
use temporal_rs::parsers::intermediates::ParsedZonedDateTime;
use temporal_rs::partial::{
    PartialDate, PartialDateTime, PartialDuration, PartialTime, PartialYearMonth,
    PartialZonedDateTime,
};
use temporal_rs::{
    Calendar, Duration, Instant, MonthCode, PlainDate, PlainDateTime, PlainMonthDay, PlainTime,
    PlainYearMonth, TimeZone, TinyAsciiStr, UtcOffset, ZonedDateTime,
};

use crate::convert::{self, lib, lossy, range_error, type_error};
use crate::provider::Zones;

/// Which properties [`read`] looks at. `year` stands for `era` and `eraYear` too, `month` for `monthCode`.
#[derive(Clone, Copy)]
pub(crate) struct Wanted {
    day: bool,
    month: bool,
    year: bool,
    time: bool,
    offset: bool,
    zone: bool,
    needs_zone: bool,
}

impl Wanted {
    const NOTHING: Self = Self {
        day: false,
        month: false,
        year: false,
        time: false,
        offset: false,
        zone: false,
        needs_zone: false,
    };
    pub(crate) const DATE: Self = Self { day: true, month: true, year: true, ..Self::NOTHING };
    pub(crate) const TIME: Self = Self { time: true, ..Self::NOTHING };
    pub(crate) const DATE_TIME: Self = Self { time: true, ..Self::DATE };
    pub(crate) const DATE_TIME_OFFSET: Self = Self { offset: true, ..Self::DATE_TIME };
    pub(crate) const ZONED: Self = Self { zone: true, ..Self::DATE_TIME_OFFSET };
    /// [`Self::ZONED`] where the time zone is required: nothing is read after a missing one.
    pub(crate) const ZONED_REQUIRED: Self = Self { needs_zone: true, ..Self::ZONED };
    pub(crate) const YEAR_MONTH: Self = Self { month: true, year: true, ..Self::NOTHING };
    pub(crate) const YEAR: Self = Self { year: true, ..Self::NOTHING };
    pub(crate) const DAY: Self = Self { day: true, ..Self::NOTHING };
}

#[derive(Default)]
pub(crate) struct Fields {
    day: Option<f64>,
    era: Option<TinyAsciiStr<19>>,
    era_year: Option<f64>,
    hour: Option<f64>,
    microsecond: Option<f64>,
    millisecond: Option<f64>,
    minute: Option<f64>,
    month: Option<f64>,
    month_code: Option<MonthCode>,
    nanosecond: Option<f64>,
    second: Option<f64>,
    year: Option<f64>,
    offset: Option<UtcOffset>,
    time_zone: Option<TimeZone>,
    is_era_invalid: bool,
}

fn has_eras(calendar: &Calendar) -> bool {
    !matches!(calendar.identifier(), "iso8601" | "chinese" | "dangi")
}

fn value_of(g: &JSGlobalObject, item: JSValue, name: &str) -> JsResult<Option<JSValue>> {
    let value = convert::get(g, item, name)?;
    Ok((!value.is_undefined()).then_some(value))
}

fn integer(g: &JSGlobalObject, item: JSValue, name: &str) -> JsResult<Option<f64>> {
    match value_of(g, item, name)? {
        Some(value) => Ok(Some(convert::truncated(g, value, name)?)),
        None => Ok(None),
    }
}

fn positive_integer(g: &JSGlobalObject, item: JSValue, name: &str) -> JsResult<Option<f64>> {
    match value_of(g, item, name)? {
        Some(value) => Ok(Some(convert::positive(g, value, name)?)),
        None => Ok(None),
    }
}

fn month_code(g: &JSGlobalObject, item: JSValue) -> JsResult<Option<MonthCode>> {
    let Some(value) = value_of(g, item, "monthCode")? else {
        return Ok(None);
    };
    let value = convert::to_primitive_string(g, value)?;
    if !value.is_string() {
        return Err(type_error(g, format_args!("monthCode must be a string")));
    }
    match MonthCode::try_from_utf8(&convert::text(g, value)?) {
        Ok(code) => Ok(Some(code)),
        Err(_) => Err(range_error(g, format_args!("Invalid monthCode"))),
    }
}

/// `PrepareCalendarFields`: the properties are read and converted in alphabetical order.
pub(crate) fn read(
    g: &JSGlobalObject,
    item: JSValue,
    calendar: Option<&Calendar>,
    wanted: Wanted,
) -> JsResult<Fields> {
    let eras = wanted.year && calendar.is_some_and(has_eras);
    let mut fields = Fields::default();
    if wanted.day {
        fields.day = positive_integer(g, item, "day")?;
    }
    if eras {
        if let Some(value) = value_of(g, item, "era")? {
            match TinyAsciiStr::<19>::try_from_utf8(&convert::text(g, value)?) {
                Ok(era) => fields.era = Some(era),
                Err(_) => fields.is_era_invalid = true,
            }
        }
        fields.era_year = integer(g, item, "eraYear")?;
    }
    if wanted.time {
        fields.hour = integer(g, item, "hour")?;
        fields.microsecond = integer(g, item, "microsecond")?;
        fields.millisecond = integer(g, item, "millisecond")?;
        fields.minute = integer(g, item, "minute")?;
    }
    if wanted.month {
        fields.month = positive_integer(g, item, "month")?;
        fields.month_code = month_code(g, item)?;
    }
    if wanted.time {
        fields.nanosecond = integer(g, item, "nanosecond")?;
    }
    if wanted.offset {
        if let Some(value) = value_of(g, item, "offset")? {
            fields.offset = Some(convert::offset_string(g, value)?);
        }
    }
    if wanted.time {
        fields.second = integer(g, item, "second")?;
    }
    if wanted.zone {
        if let Some(value) = value_of(g, item, "timeZone")? {
            fields.time_zone = Some(convert::time_zone(g, value)?);
        } else if wanted.needs_zone {
            return Ok(fields);
        }
    }
    if wanted.year {
        fields.year = integer(g, item, "year")?;
    }
    Ok(fields)
}

impl Fields {
    pub(crate) fn has_date(&self) -> bool {
        self.day.is_some()
            || self.era.is_some()
            || self.is_era_invalid
            || self.era_year.is_some()
            || self.month.is_some()
            || self.month_code.is_some()
            || self.year.is_some()
    }

    pub(crate) fn has_offset(&self) -> bool {
        self.offset.is_some()
    }

    pub(crate) fn has_time(&self) -> bool {
        [
            self.hour,
            self.minute,
            self.second,
            self.millisecond,
            self.microsecond,
            self.nanosecond,
        ]
        .iter()
        .any(Option::is_some)
    }

    fn has_era(&self) -> bool {
        self.era.is_some() || self.is_era_invalid
    }

    fn check_era_pair(&self, g: &JSGlobalObject) -> JsResult<()> {
        if self.has_era() != self.era_year.is_some() {
            return Err(type_error(
                g,
                format_args!("era and eraYear must both be present or both absent"),
            ));
        }
        Ok(())
    }

    /// An `era` that no calendar has is refused only here, after all properties have been read.
    fn check_era_name(&self, g: &JSGlobalObject) -> JsResult<()> {
        if self.is_era_invalid {
            return Err(range_error(g, format_args!("era is not valid for this calendar")));
        }
        Ok(())
    }

    /// For `with`, where one of `era` and `eraYear` alone takes the year of the receiver away.
    pub(crate) fn check_era(&self, g: &JSGlobalObject) -> JsResult<()> {
        if self.has_era() != self.era_year.is_some() && self.year.is_none() {
            return Err(type_error(g, format_args!("year property must be present")));
        }
        self.check_era_pair(g)?;
        self.check_era_name(g)
    }

    fn lacks_year(&self) -> bool {
        self.year.is_none() && !(self.has_era() && self.era_year.is_some())
    }

    fn lacks_month(&self) -> bool {
        self.month.is_none() && self.month_code.is_none()
    }

    /// What is checked after all of the required properties are there.
    fn check_year(&self, g: &JSGlobalObject) -> JsResult<()> {
        self.check_era_pair(g)?;
        self.check_era_name(g)?;
        if self.year.is_some_and(|year| year.abs() > 300_000.0) {
            return Err(range_error(g, format_args!("Date is not within representable range")));
        }
        Ok(())
    }

    /// The year of an ISO month and day only decides whether 29 February fits, so it has no range.
    fn keep_only_leapness_of_year(&mut self) {
        self.year = self.year.map(|year| {
            let leap = year % 4.0 == 0.0 && (year % 100.0 != 0.0 || year % 400.0 == 0.0);
            if leap { 1972.0 } else { 1973.0 }
        });
    }

    fn require_year_month(&self, g: &JSGlobalObject) -> JsResult<()> {
        let missing = if self.lacks_year() {
            "year"
        } else if self.lacks_month() {
            "month or monthCode"
        } else {
            return self.check_year(g);
        };
        Err(type_error(g, format_args!("{missing} property must be present")))
    }

    fn require_month_day(&self, g: &JSGlobalObject, calendar: &Calendar) -> JsResult<()> {
        let needs_year = !calendar.identifier().eq("iso8601")
            && self.month_code.is_none()
            && self.lacks_year();
        let missing = if self.day.is_none() {
            "day"
        } else if self.lacks_month() {
            "month or monthCode"
        } else {
            self.check_era_pair(g)?;
            if needs_year {
                "year"
            } else {
                return self.check_year(g);
            }
        };
        Err(type_error(g, format_args!("{missing} property must be present")))
    }

    pub(crate) fn require_date(&self, g: &JSGlobalObject) -> JsResult<()> {
        let missing = if self.lacks_year() {
            "year"
        } else if self.day.is_none() {
            "day"
        } else if self.lacks_month() {
            "month or monthCode"
        } else {
            return self.check_year(g);
        };
        Err(type_error(g, format_args!("{missing} property must be present")))
    }

    pub(crate) fn date(&self) -> CalendarFields {
        CalendarFields::new()
            .with_optional_year(self.year.map(convert::clamp_i32))
            .with_optional_month(self.month.map(convert::clamp_u8))
            .with_optional_month_code(self.month_code)
            .with_optional_day(self.day.map(convert::clamp_u8))
            .with_era(self.era)
            .with_era_year(self.era_year.map(convert::clamp_i32))
    }

    pub(crate) fn year_month(&self) -> YearMonthCalendarFields {
        YearMonthCalendarFields::new()
            .with_optional_year(self.year.map(convert::clamp_i32))
            .with_optional_month(self.month.map(convert::clamp_u8))
            .with_optional_month_code(self.month_code)
            .with_era(self.era)
            .with_era_year(self.era_year.map(convert::clamp_i32))
    }

    pub(crate) fn zoned(
        &self,
        g: &JSGlobalObject,
        overflow: Overflow,
    ) -> JsResult<ZonedDateTimeFields> {
        let mut fields = ZonedDateTimeFields::default();
        fields.calendar_fields = self.date();
        fields.time = self.time_for(g, overflow)?;
        fields.offset = self.offset;
        Ok(fields)
    }

    pub(crate) fn time(&self) -> PartialTime {
        let part = |value: Option<f64>| {
            value.map(|value| if value < 0.0 { u8::MAX } else { convert::clamp_u8(value) })
        };
        let fraction = |value: Option<f64>| {
            value.map(|value| if value < 0.0 { u16::MAX } else { convert::clamp_u16(value) })
        };
        let mut time = PartialTime::default();
        time.hour = part(self.hour);
        time.minute = part(self.minute);
        time.second = part(self.second);
        time.millisecond = fraction(self.millisecond);
        time.microsecond = fraction(self.microsecond);
        time.nanosecond = fraction(self.nanosecond);
        time
    }

    /// With `reject`, the first part that no clock shows.
    fn check_time(&self, g: &JSGlobalObject) -> JsResult<()> {
        let parts = [
            (self.hour, 23.0, "hour"),
            (self.minute, 59.0, "minute"),
            (self.second, 59.0, "second"),
            (self.millisecond, 999.0, "millisecond"),
            (self.microsecond, 999.0, "microsecond"),
            (self.nanosecond, 999.0, "nanosecond"),
        ];
        for (value, most, name) in parts {
            if let Some(value) = value {
                convert::part(g, value, 0.0..=most, name)?;
            }
        }
        Ok(())
    }

    /// The same, with what is below zero drawn up to zero, as `constrain` does.
    pub(crate) fn time_for(&self, g: &JSGlobalObject, overflow: Overflow) -> JsResult<PartialTime> {
        if overflow == Overflow::Reject {
            self.check_time(g)?;
            return Ok(self.time());
        }
        let mut constrained = Fields::default();
        let floor = |value: Option<f64>| value.map(|value| value.max(0.0));
        constrained.hour = floor(self.hour);
        constrained.minute = floor(self.minute);
        constrained.second = floor(self.second);
        constrained.millisecond = floor(self.millisecond);
        constrained.microsecond = floor(self.microsecond);
        constrained.nanosecond = floor(self.nanosecond);
        Ok(constrained.time())
    }

    pub(crate) fn date_time(&self, g: &JSGlobalObject, overflow: Overflow) -> JsResult<DateTimeFields> {
        let mut fields = DateTimeFields::default();
        fields.calendar_fields = self.date();
        fields.time = self.time_for(g, overflow)?;
        Ok(fields)
    }
}

fn overflow(g: &JSGlobalObject, options: JSValue) -> JsResult<Overflow> {
    let options = convert::options(g, options)?;
    convert::overflow_option(g, options)
}

pub(crate) fn date(g: &JSGlobalObject, item: JSValue, options: JSValue) -> JsResult<PlainDate> {
    if item.is_object() {
        if let Some(date) = item.as_class_ref::<crate::plain_date::PlainDate>() {
            let date = date.0.clone();
            overflow(g, options)?;
            return Ok(date);
        }
        if let Some(date_time) = item.as_class_ref::<crate::plain_date_time::PlainDateTime>() {
            let date = date_time.0.to_plain_date();
            overflow(g, options)?;
            return Ok(date);
        }
        if let Some(zoned) = item.as_class_ref::<crate::zoned_date_time::ZonedDateTime>() {
            let date = zoned.0.to_plain_date();
            overflow(g, options)?;
            return Ok(date);
        }
        let calendar = convert::calendar_of(g, item)?;
        let fields = read(g, item, Some(&calendar), Wanted::DATE)?;
        let overflow = overflow(g, options)?;
        fields.require_date(g)?;
        let partial = PartialDate { calendar_fields: fields.date(), calendar };
        return lib(g, PlainDate::from_partial(partial, Some(overflow)));
    }
    if !item.is_string() {
        return Err(type_error(
            g,
            format_args!("can only convert to PlainDate from object or string values"),
        ));
    }
    let text = convert::text(g, item)?;
    let date = PlainDate::from_utf8(&text)
        .or_else(|_| Err(convert::unparsed(g, &text, "invalid date string")))?;
    overflow(g, options)?;
    Ok(date)
}

pub(crate) fn date_time(
    g: &JSGlobalObject,
    item: JSValue,
    options: JSValue,
) -> JsResult<PlainDateTime> {
    if item.is_object() {
        if let Some(date_time) = item.as_class_ref::<crate::plain_date_time::PlainDateTime>() {
            let date_time = date_time.0.clone();
            overflow(g, options)?;
            return Ok(date_time);
        }
        if let Some(date) = item.as_class_ref::<crate::plain_date::PlainDate>() {
            let date = date.0.clone();
            overflow(g, options)?;
            return lib(g, date.to_plain_date_time(None));
        }
        if let Some(zoned) = item.as_class_ref::<crate::zoned_date_time::ZonedDateTime>() {
            let date_time = zoned.0.to_plain_date_time();
            overflow(g, options)?;
            return Ok(date_time);
        }
        let calendar = convert::calendar_of(g, item)?;
        let fields = read(g, item, Some(&calendar), Wanted::DATE_TIME)?;
        let overflow = overflow(g, options)?;
        fields.require_date(g)?;
        let partial = PartialDateTime { fields: fields.date_time(g, overflow)?, calendar };
        return lib(g, PlainDateTime::from_partial(partial, Some(overflow)));
    }
    if !item.is_string() {
        return Err(type_error(
            g,
            format_args!("can only convert to PlainDateTime from object or string values"),
        ));
    }
    let text = convert::text(g, item)?;
    let date_time = PlainDateTime::from_utf8(&text)
        .or_else(|_| Err(convert::unparsed(g, &text, "invalid date string")))?;
    overflow(g, options)?;
    Ok(date_time)
}

pub(crate) fn time(g: &JSGlobalObject, item: JSValue, options: JSValue) -> JsResult<PlainTime> {
    if item.is_object() {
        if let Some(time) = item.as_class_ref::<crate::plain_time::PlainTime>() {
            let time = time.0;
            overflow(g, options)?;
            return Ok(time);
        }
        if let Some(date_time) = item.as_class_ref::<crate::plain_date_time::PlainDateTime>() {
            let time = date_time.0.to_plain_time();
            overflow(g, options)?;
            return Ok(time);
        }
        if let Some(zoned) = item.as_class_ref::<crate::zoned_date_time::ZonedDateTime>() {
            let time = zoned.0.to_plain_time();
            overflow(g, options)?;
            return Ok(time);
        }
        let fields = read(g, item, None, Wanted::TIME)?;
        require_time(g, &fields)?;
        let overflow = overflow(g, options)?;
        return lib(g, PlainTime::from_partial(fields.time_for(g, overflow)?, Some(overflow)));
    }
    if !item.is_string() {
        return Err(type_error(
            g,
            format_args!("can only convert to PlainTime from object or string values"),
        ));
    }
    let time = PlainTime::from_utf8(&convert::text(g, item)?)
        .or_else(|_| Err(range_error(g, format_args!("invalid time string"))))?;
    overflow(g, options)?;
    Ok(time)
}

pub(crate) fn require_time(g: &JSGlobalObject, fields: &Fields) -> JsResult<()> {
    if fields.has_time() {
        return Ok(());
    }
    Err(type_error(
        g,
        format_args!("Object must contain at least one Temporal time property"),
    ))
}

pub(crate) fn instant(g: &JSGlobalObject, item: JSValue) -> JsResult<Instant> {
    if let Some(instant) = item.as_class_ref::<crate::instant::Instant>() {
        return Ok(instant.get());
    }
    if let Some(zoned) = item.as_class_ref::<crate::zoned_date_time::ZonedDateTime>() {
        return Ok(zoned.0.to_instant());
    }
    let item = convert::to_primitive_string(g, item)?;
    if !item.is_string() {
        return Err(type_error(
            g,
            format_args!("can only convert to Instant from object or string values"),
        ));
    }
    let text = convert::text(g, item)?;
    Instant::from_utf8(&text).or_else(|_| {
        Err(range_error(
            g,
            format_args!("'{}' is not a valid Temporal.Instant string", lossy(&text)),
        ))
    })
}

/// The number of one property of a duration, which has to be whole.
pub(crate) fn whole(g: &JSGlobalObject, value: JSValue) -> JsResult<f64> {
    let number = value.to_number(g)?;
    if !number.is_finite() || number.fract() != 0.0 {
        return Err(range_error(
            g,
            format_args!("Temporal.Duration properties must be integers"),
        ));
    }
    Ok(number + 0.0)
}

pub(crate) fn duration_range(g: &JSGlobalObject) -> bun_jsc::JsError {
    range_error(
        g,
        format_args!("Temporal.Duration properties must be finite and of consistent sign"),
    )
}

fn duration_part<T>(g: &JSGlobalObject, value: Option<f64>) -> JsResult<Option<T>>
where
    T: TryFrom<i128>,
{
    let Some(value) = value else {
        return Ok(None);
    };
    if value.abs() >= 1e38 {
        return Err(duration_range(g));
    }
    T::try_from(value as i128).map(Some).map_err(|_| duration_range(g))
}

/// `ToTemporalPartialDurationRecord`, in the order years, months, weeks, days, hours, minutes, seconds, milliseconds,
/// microseconds, nanoseconds. They are read in alphabetical order.
pub(crate) fn partial_duration(g: &JSGlobalObject, item: JSValue) -> JsResult<[Option<f64>; 10]> {
    const ALPHABETICAL: [(&str, usize); 10] = [
        ("days", 3),
        ("hours", 4),
        ("microseconds", 8),
        ("milliseconds", 7),
        ("minutes", 5),
        ("months", 1),
        ("nanoseconds", 9),
        ("seconds", 6),
        ("weeks", 2),
        ("years", 0),
    ];
    let mut parts = [None; 10];
    for (name, index) in ALPHABETICAL {
        if let Some(value) = value_of(g, item, name)? {
            parts[index] = Some(whole(g, value)?);
        }
    }
    if parts.iter().all(Option::is_none) {
        return Err(type_error(
            g,
            format_args!("Object must contain at least one Temporal.Duration property"),
        ));
    }
    Ok(parts)
}

pub(crate) fn duration_of(g: &JSGlobalObject, parts: [Option<f64>; 10]) -> JsResult<Duration> {
    let mut partial = PartialDuration::default();
    partial.years = duration_part(g, parts[0])?;
    partial.months = duration_part(g, parts[1])?;
    partial.weeks = duration_part(g, parts[2])?;
    partial.days = duration_part(g, parts[3])?;
    partial.hours = duration_part(g, parts[4])?;
    partial.minutes = duration_part(g, parts[5])?;
    partial.seconds = duration_part(g, parts[6])?;
    partial.milliseconds = duration_part(g, parts[7])?;
    partial.microseconds = duration_part(g, parts[8])?;
    partial.nanoseconds = duration_part(g, parts[9])?;
    Duration::from_partial_duration(partial).map_err(|_| duration_range(g))
}

pub(crate) fn duration(g: &JSGlobalObject, item: JSValue) -> JsResult<Duration> {
    if let Some(duration) = item.as_class_ref::<crate::duration::Duration>() {
        return Ok(duration.get());
    }
    if item.is_object() {
        let parts = partial_duration(g, item)?;
        return duration_of(g, parts);
    }
    if !item.is_string() {
        return Err(type_error(
            g,
            format_args!("can only convert to Duration from object or string values"),
        ));
    }
    let text = convert::text(g, item)?;
    Duration::from_utf8(&text).or_else(|_| {
        Err(range_error(
            g,
            format_args!("'{}' is not a valid Duration string", lossy(&text)),
        ))
    })
}

/// The options of `ToTemporalZonedDateTime`.
fn zoned_options(
    g: &JSGlobalObject,
    options: JSValue,
) -> JsResult<(Disambiguation, OffsetDisambiguation, Overflow)> {
    let options = convert::options(g, options)?;
    let disambiguation = convert::disambiguation_option(g, options)?;
    let offset = convert::offset_option(g, options, OffsetDisambiguation::Reject)?;
    let overflow = convert::overflow_option(g, options)?;
    Ok((disambiguation, offset, overflow))
}

pub(crate) fn zoned_date_time(
    g: &JSGlobalObject,
    item: JSValue,
    options: JSValue,
) -> JsResult<ZonedDateTime> {
    if item.is_object() {
        if let Some(zoned) = item.as_class_ref::<crate::zoned_date_time::ZonedDateTime>() {
            let zoned = zoned.0.as_ref().clone();
            zoned_options(g, options)?;
            return Ok(zoned);
        }
        let calendar = convert::calendar_of(g, item)?;
        let fields = read(g, item, Some(&calendar), Wanted::ZONED_REQUIRED)?;
        let Some(time_zone) = fields.time_zone else {
            return Err(type_error(
                g,
                format_args!("Temporal.ZonedDateTime.from: timeZone property is required"),
            ));
        };
        let (disambiguation, offset, overflow) = zoned_options(g, options)?;
        fields.require_date(g)?;
        let mut partial = PartialZonedDateTime::new();
        partial.fields = fields.zoned(g, overflow)?;
        partial.timezone = Some(time_zone);
        partial.calendar = calendar;
        return lib(
            g,
            ZonedDateTime::from_partial_with_provider(
                partial,
                Some(overflow),
                Some(disambiguation),
                Some(offset),
                &Zones,
            ),
        );
    }
    if !item.is_string() {
        return Err(type_error(
            g,
            format_args!("Temporal.ZonedDateTime.from: argument must be a ZonedDateTime, string, or object"),
        ));
    }
    let text = convert::text(g, item)?;
    let parsed = ParsedZonedDateTime::from_utf8_with_provider(&text, &Zones).or_else(|_| {
        let message = format!("'{}' is not a valid Temporal.ZonedDateTime string", lossy(&text));
        Err(convert::unparsed(g, &text, &message))
    })?;
    let (disambiguation, offset, _) = zoned_options(g, options)?;
    lib(g, ZonedDateTime::from_parsed_with_provider(parsed, disambiguation, offset, &Zones))
}

pub(crate) fn year_month(
    g: &JSGlobalObject,
    item: JSValue,
    options: JSValue,
) -> JsResult<PlainYearMonth> {
    if item.is_object() {
        if let Some(year_month) = item.as_class_ref::<crate::plain_year_month::PlainYearMonth>() {
            let year_month = year_month.0.clone();
            overflow(g, options)?;
            return Ok(year_month);
        }
        let calendar = convert::calendar_of(g, item)?;
        let fields = read(g, item, Some(&calendar), Wanted::YEAR_MONTH)?;
        let overflow = overflow(g, options)?;
        fields.require_year_month(g)?;
        let partial = PartialYearMonth { calendar_fields: fields.year_month(), calendar };
        return lib(g, PlainYearMonth::from_partial(partial, Some(overflow)));
    }
    if !item.is_string() {
        return Err(type_error(
            g,
            format_args!("can only convert to PlainYearMonth from object or string values"),
        ));
    }
    let text = convert::text(g, item)?;
    let year_month = PlainYearMonth::from_utf8(&text).or_else(|error| {
        if error.into_message() == "Exceeded valid range." {
            return Err(crate::plain_year_month::out_of_range(g));
        }
        let message = format!("Temporal.PlainYearMonth.from: invalid year-month string {}", lossy(&text));
        Err(convert::unparsed(g, &text, &message))
    })?;
    overflow(g, options)?;
    Ok(year_month)
}

pub(crate) fn month_day(
    g: &JSGlobalObject,
    item: JSValue,
    options: JSValue,
) -> JsResult<PlainMonthDay> {
    if item.is_object() {
        if let Some(month_day) = item.as_class_ref::<crate::plain_month_day::PlainMonthDay>() {
            let month_day = month_day.0.clone();
            overflow(g, options)?;
            return Ok(month_day);
        }
        let calendar = convert::calendar_of(g, item)?;
        let mut fields = read(g, item, Some(&calendar), Wanted::DATE)?;
        let overflow = overflow(g, options)?;
        if calendar.identifier() == "iso8601" {
            fields.keep_only_leapness_of_year();
        }
        fields.require_month_day(g, &calendar)?;
        let partial = PartialDate { calendar_fields: fields.date(), calendar };
        return lib(g, PlainMonthDay::from_partial(partial, Some(overflow)));
    }
    if !item.is_string() {
        return Err(type_error(
            g,
            format_args!("can only convert to PlainMonthDay from object or string values"),
        ));
    }
    let text = convert::text(g, item)?;
    let month_day = PlainMonthDay::from_utf8(&text).or_else(|_| {
        let message = format!("Temporal.PlainMonthDay.from: invalid date string {}", lossy(&text));
        Err(convert::unparsed(g, &text, &message))
    })?;
    overflow(g, options)?;
    Ok(month_day)
}

/// `GetTemporalRelativeToOption`.
pub(crate) fn relative_to(
    g: &JSGlobalObject,
    options: Option<JSValue>,
) -> JsResult<Option<RelativeTo>> {
    let Some(options) = options else {
        return Ok(None);
    };
    let Some(value) = value_of(g, options, "relativeTo")? else {
        return Ok(None);
    };
    if value.is_object() {
        if let Some(zoned) = value.as_class_ref::<crate::zoned_date_time::ZonedDateTime>() {
            return Ok(Some(RelativeTo::ZonedDateTime(zoned.0.as_ref().clone())));
        }
        if let Some(date) = value.as_class_ref::<crate::plain_date::PlainDate>() {
            return Ok(Some(RelativeTo::PlainDate(date.0.clone())));
        }
        if let Some(date_time) = value.as_class_ref::<crate::plain_date_time::PlainDateTime>() {
            return Ok(Some(RelativeTo::PlainDate(date_time.0.to_plain_date())));
        }
        let calendar = convert::calendar_of(g, value)?;
        let fields = read(g, value, Some(&calendar), Wanted::ZONED)?;
        fields.require_date(g)?;
        let Some(time_zone) = fields.time_zone else {
            let partial = PartialDate { calendar_fields: fields.date(), calendar };
            let date = lib(g, PlainDate::from_partial(partial, Some(Overflow::Constrain)))?;
            return Ok(Some(RelativeTo::PlainDate(date)));
        };
        let mut partial = PartialZonedDateTime::new();
        partial.fields = fields.zoned(g, Overflow::Constrain)?;
        partial.timezone = Some(time_zone);
        partial.calendar = calendar;
        let zoned = lib(
            g,
            ZonedDateTime::from_partial_with_provider(
                partial,
                Some(Overflow::Constrain),
                Some(Disambiguation::Compatible),
                Some(OffsetDisambiguation::Reject),
                &Zones,
            ),
        )?;
        return Ok(Some(RelativeTo::ZonedDateTime(zoned)));
    }
    if !value.is_string() {
        return Err(type_error(
            g,
            format_args!("relativeTo must be a string or an object"),
        ));
    }
    let text = convert::text(g, value)?;
    core::str::from_utf8(&text)
        .ok()
        .and_then(|text| RelativeTo::try_from_str_with_provider(text, &Zones).ok())
        .map(Some)
        .ok_or_else(|| range_error(g, format_args!("invalid date string")))
}
