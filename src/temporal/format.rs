//! What `toLocaleString` gives without `Intl`: the forms of `Date` in the engine.

pub(crate) fn date(year: i32, month: u8, day: u8) -> String {
    format!("{month:02}/{day:02}/{year:04}")
}

pub(crate) fn time(hour: u8, minute: u8, second: u8) -> String {
    let half = if hour < 12 { "AM" } else { "PM" };
    let hour = (hour + 11) % 12 + 1;
    format!("{hour:02}:{minute:02}:{second:02} {half}")
}
