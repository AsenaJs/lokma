//! The text kernels that need no JavaScript engine: terminal width, slicing, wrapping and stripping
//! of text with ANSI escape sequences, and HTML escaping.
//!
//! Text from JavaScript is Latin-1 or UTF-16, so most of it is generic over [`Unit`]. The `utf8`
//! functions are for the callers in Rust that hold bytes.

mod ansi;
mod escape_html;
mod grapheme;
mod sgr;
mod slice;
mod strip;
mod tables;
mod unit;
mod width;
mod wrap;

#[cfg(test)]
mod stand_ins;
#[cfg(test)]
mod tests;

pub use escape_html::{escape_html, html_escape_entity, xml_escape_entity};
pub use slice::{Sliced, slice_ansi};
pub use strip::{AnsiIterator, strip_ansi};
pub use unit::Unit;
pub use width::{latin1_width, per_code_point_width, utf8_index_at_width, utf8_width, utf16_width};
pub use wrap::{WrapOptions, wrap_ansi};

/// The result or a list on the way to it is longer than the caller allows, or there is no memory
/// for it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct OutOfMemory;

/// Fails if a list that holds `len` entries of `entry_bytes` each cannot take `additional` more
/// within `limit` bytes. The input decides how long such a list gets.
#[inline]
fn check_list(
    len: usize,
    additional: usize,
    entry_bytes: usize,
    limit: usize,
) -> Result<(), OutOfMemory> {
    if len + additional > limit / entry_bytes {
        return Err(OutOfMemory);
    }
    Ok(())
}

fn reserve<T>(out: &mut Vec<T>, additional: usize) -> Result<(), OutOfMemory> {
    out.try_reserve(additional).map_err(|_| OutOfMemory)
}

fn append<T: Copy>(out: &mut Vec<T>, units: &[T]) -> Result<(), OutOfMemory> {
    reserve(out, units.len())?;
    out.extend_from_slice(units);
    Ok(())
}

fn push<T>(out: &mut Vec<T>, unit: T) -> Result<(), OutOfMemory> {
    reserve(out, 1)?;
    out.push(unit);
    Ok(())
}
