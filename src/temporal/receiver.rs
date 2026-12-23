//! What every class does with `this` and `valueOf`.

macro_rules! receiver {
    ($name:literal) => {
        fn this<'a>(
            g: &bun_jsc::JSGlobalObject,
            value: bun_jsc::bindgen::JsLocal<'a>,
            member: &str,
        ) -> bun_jsc::JsResult<bun_jsc::WrapperGuard<'a, Self>> {
            value.as_class_ref::<Self>().ok_or_else(|| {
                crate::convert::type_error(
                    g,
                    format_args!(
                        "Temporal.{}.prototype.{member} called on value that's not a {}",
                        $name, $name
                    ),
                )
            })
        }

        pub(crate) fn call(
            cx: &mut bun_jsc::bindgen::JsScope<'_>,
        ) -> bun_jsc::JsResult<bun_jsc::JSValue> {
            Err(crate::convert::type_error(
                cx.global(),
                format_args!("calling {} constructor without new is invalid", $name),
            ))
        }
    };
}

macro_rules! value_of {
    ($name:literal) => {
        pub(crate) fn value_of<'a>(
            this: bun_jsc::bindgen::JsLocal<'a>,
            cx: &mut bun_jsc::bindgen::JsScope<'a>,
        ) -> bun_jsc::JsResult<bun_jsc::JSValue> {
            let g = cx.global();
            Self::this(g, this, "valueOf")?;
            Err(crate::convert::type_error(
                g,
                format_args!(
                    "Temporal.{}.prototype.valueOf must not be called. To compare {} values, use Temporal.{}.compare",
                    $name, $name, $name
                ),
            ))
        }
    };
}

/// `get_x` of a class, from the value of the struct that it holds.
macro_rules! getters {
    ($($function:ident $member:literal |$object:ident, $g:ident| $result:expr;)*) => {
        $(
            pub(crate) fn $function<'a>(
                this: bun_jsc::bindgen::JsLocal<'a>,
                cx: &mut bun_jsc::bindgen::JsScope<'a>,
            ) -> bun_jsc::JsResult<bun_jsc::JSValue> {
                let $g = cx.global();
                let guard = Self::this($g, this, $member)?;
                let $object = &guard.0;
                Ok($result)
            }
        )*
    };
}

pub(crate) use {getters, receiver, value_of};

/// The getters of a class whose struct has a date of a calendar.
macro_rules! calendar_getters {
    () => {
        crate::receiver::getters! {
            get_calendar_id "calendarId" |date, g| crate::convert::string(g, date.calendar().identifier())?;
            get_year "year" |date, _g| crate::convert::number(date.year());
            get_month "month" |date, _g| crate::convert::number(date.month());
            get_month_code "monthCode" |date, g| crate::convert::string(g, date.month_code().as_str())?;
            get_day "day" |date, _g| crate::convert::number(date.day());
            get_day_of_week "dayOfWeek" |date, _g| crate::convert::number(date.day_of_week());
            get_day_of_year "dayOfYear" |date, _g| crate::convert::number(date.day_of_year());
            get_week_of_year "weekOfYear" |date, _g| date
                .week_of_year()
                .map_or(bun_jsc::JSValue::UNDEFINED, crate::convert::number);
            get_year_of_week "yearOfWeek" |date, _g| date
                .year_of_week()
                .map_or(bun_jsc::JSValue::UNDEFINED, crate::convert::number);
            get_days_in_week "daysInWeek" |date, _g| crate::convert::number(date.days_in_week());
            get_days_in_month "daysInMonth" |date, _g| crate::convert::number(date.days_in_month());
            get_days_in_year "daysInYear" |date, _g| crate::convert::number(date.days_in_year());
            get_months_in_year "monthsInYear" |date, _g| crate::convert::number(date.months_in_year());
            get_in_leap_year "inLeapYear" |date, _g| bun_jsc::JSValue::js_boolean(date.in_leap_year());
            get_era "era" |date, g| match date.era() {
                Some(era) => crate::convert::string(g, era.as_str())?,
                None => bun_jsc::JSValue::UNDEFINED,
            };
            get_era_year "eraYear" |date, _g| date
                .era_year()
                .map_or(bun_jsc::JSValue::UNDEFINED, crate::convert::number);
        }
    };
}

/// The getters of a class whose struct has a time of day.
macro_rules! time_getters {
    () => {
        crate::receiver::getters! {
            get_hour "hour" |time, _g| crate::convert::number(time.hour());
            get_minute "minute" |time, _g| crate::convert::number(time.minute());
            get_second "second" |time, _g| crate::convert::number(time.second());
            get_millisecond "millisecond" |time, _g| crate::convert::number(time.millisecond());
            get_microsecond "microsecond" |time, _g| crate::convert::number(time.microsecond());
            get_nanosecond "nanosecond" |time, _g| crate::convert::number(time.nanosecond());
        }
    };
}

pub(crate) use {calendar_getters, time_getters};
