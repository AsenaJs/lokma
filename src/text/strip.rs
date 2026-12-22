//! Removing ANSI escape sequences.

use crate::ansi::{consume_ansi, is_escape_or_st};
use crate::unit::{Unit, find_escape};
use crate::{OutOfMemory, reserve};

/// The text without its ANSI escape sequences, or `None` if it has none.
///
/// Fails if `input` is longer than `limit` and there is something to remove.
pub fn strip_ansi<T: Unit>(input: &[T], limit: usize) -> Result<Option<Vec<T>>, OutOfMemory> {
    let mut out = Vec::new();
    let mut stripped = false;
    let mut at = 0;
    while at < input.len() {
        let Some(found) = find_escape(&input[at..]) else {
            break;
        };
        let escape = at + found;
        if out.capacity() == 0 {
            if input.len() > limit {
                return Err(OutOfMemory);
            }
            reserve(&mut out, input.len())?;
        }
        out.extend_from_slice(&input[at..escape]);
        let end = consume_ansi::<false, T>(input, escape);
        if end == escape {
            out.push(input[escape]);
            at = escape + 1;
            continue;
        }
        stripped = true;
        at = end;
    }
    if !stripped {
        return Ok(None);
    }
    out.extend_from_slice(&input[at..]);
    out.shrink_to_fit();
    Ok(Some(out))
}

/// The pieces of the text that lie between its ANSI escape sequences.
pub struct AnsiIterator<'a> {
    input: &'a [u8],
    at: usize,
}

impl<'a> AnsiIterator<'a> {
    /// Starts at the beginning of `input`.
    pub fn init(input: &'a [u8]) -> Self {
        AnsiIterator { input, at: 0 }
    }
}

impl<'a> Iterator for AnsiIterator<'a> {
    type Item = &'a [u8];

    fn next(&mut self) -> Option<&'a [u8]> {
        let input = self.input;
        let mut start = self.at;
        while start < input.len() {
            if !is_escape_or_st(u32::from(input[start])) {
                break;
            }
            let end = consume_ansi::<false, u8>(input, start);
            if end == start {
                start += 1;
                break;
            }
            start = end;
        }
        if start >= input.len() {
            self.at = input.len();
            return None;
        }
        let end = find_escape(&input[start..]).map_or(input.len(), |found| start + found);
        self.at = end;
        Some(&input[start..end])
    }
}
