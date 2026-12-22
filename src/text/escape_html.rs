//! HTML and XML escaping.

use crate::unit::Unit;
use crate::{OutOfMemory, reserve};

/// Below this, a loop is faster than a call of a kernel.
const SHORT: usize = 32;

/// HTML entity for one byte. `'` is `&#x27;`: `&apos;` is not in HTML4.
#[inline(always)]
pub const fn html_escape_entity(c: u8) -> Option<&'static [u8]> {
    match c {
        b'&' => Some(b"&amp;"),
        b'<' => Some(b"&lt;"),
        b'>' => Some(b"&gt;"),
        b'"' => Some(b"&quot;"),
        b'\'' => Some(b"&#x27;"),
        _ => None,
    }
}

/// XML entity for one byte. Differs from [`html_escape_entity`] only in `'`, which is `&apos;`.
#[inline(always)]
pub const fn xml_escape_entity(c: u8) -> Option<&'static [u8]> {
    match c {
        b'\'' => Some(b"&apos;"),
        _ => html_escape_entity(c),
    }
}

/// The length of the entity of each byte, or 0: one load for each unit, where the match of
/// [`html_escape_entity`] is several branches.
static ENTITY_LENGTHS: [u8; 256] = {
    let mut lengths = [0; 256];
    let mut byte = 0;
    while byte < 256 {
        if let Some(entity) = html_escape_entity(byte as u8) {
            lengths[byte] = entity.len() as u8;
        }
        byte += 1;
    }
    lengths
};

#[inline]
fn entity_length<T: Unit>(unit: T) -> u8 {
    let value = unit.value();
    if value < 256 {
        ENTITY_LENGTHS[value as usize]
    } else {
        0
    }
}

/// Writes the entity of `unit`, which is `N` long, to the start of `out`, with a copy of a fixed
/// size.
#[inline(always)]
fn put<T: Unit, const N: usize>(out: &mut [T], unit: T) -> usize {
    let entity = html_escape_entity(unit.value() as u8).unwrap_or_default();
    if let (Some(to), Ok(from)) = (out.first_chunk_mut::<N>(), <[u8; N]>::try_from(entity)) {
        *to = from.map(|byte| T::from_value(u32::from(byte)));
    }
    N
}

/// The text with `& < > " '` replaced by their entities, or `None` if it has none of them.
///
/// Fails if the result is longer than `limit`.
pub fn escape_html<T: Unit>(input: &[T], limit: usize) -> Result<Option<Vec<T>>, OutOfMemory> {
    let first = if input.len() < SHORT {
        input
            .iter()
            .position(|&unit| entity_length(unit) != 0)
            .unwrap_or(input.len())
    } else {
        T::index_of_html_escape(input)
    };
    if first == input.len() {
        return Ok(None);
    }
    let length = input
        .len()
        .checked_add(T::html_escape_extra_len(&input[first..]))
        .filter(|&length| length <= limit)
        .ok_or(OutOfMemory)?;
    let mut out = Vec::new();
    reserve(&mut out, length)?;
    out.resize(length, T::from_value(0));
    out[..first].copy_from_slice(&input[..first]);
    let mut at = first;
    for &unit in &input[first..] {
        let rest = &mut out[at..];
        at += match entity_length(unit) {
            0 => {
                rest[0] = unit;
                1
            }
            4 => put::<T, 4>(rest, unit),
            5 => put::<T, 5>(rest, unit),
            _ => put::<T, 6>(rest, unit),
        };
    }
    Ok(Some(out))
}
