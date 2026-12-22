use core::ops::Range;

/// What `indexOf` and `lastIndexOf` do with their offsets before they search.
#[derive(Debug, PartialEq, Eq)]
pub enum SearchRange {
    /// The answer, without a search.
    Done(i64),
    /// Search from `offset`, in the bytes before `end`.
    Search { offset: usize, end: usize },
}

fn index_of_offset(length: i64, offset: i64, needle_length: i64, forward: bool) -> i64 {
    if offset < 0 {
        if offset + length >= 0 {
            length + offset
        } else if forward || needle_length == 0 {
            0
        } else {
            -1
        }
    } else if offset + needle_length <= length {
        offset
    } else if needle_length == 0 {
        length
    } else if forward {
        -1
    } else {
        length - 1
    }
}

/// The range handling of Node's `src/node_buffer.cc`. `end` is the exclusive upper bound of the
/// search, `byte_offset` is not NaN.
pub fn search_range(
    haystack_length: usize,
    byte_offset: f64,
    end: f64,
    needle_length: usize,
    forward: bool,
    utf16: bool,
) -> SearchRange {
    let mut search_end = end.max(0.0).min(haystack_length as f64) as usize;
    if utf16 {
        search_end &= !1;
    }
    let found = index_of_offset(
        haystack_length as i64,
        byte_offset as i64,
        needle_length as i64,
        forward,
    );
    if needle_length == 0 {
        return SearchRange::Done(found.min(search_end as i64));
    }
    if haystack_length == 0 || found <= -1 {
        return SearchRange::Done(-1);
    }
    let mut offset = found as usize;
    if offset >= search_end {
        if forward || search_end == 0 {
            return SearchRange::Done(-1);
        }
        offset = search_end - 1;
    }
    if (forward && needle_length + offset > search_end) || needle_length > search_end {
        return SearchRange::Done(-1);
    }
    SearchRange::Search {
        offset,
        end: search_end,
    }
}

/// The part of the haystack that the search kernel reads, in units of `unit` bytes: 2 for UCS-2,
/// where a match starts on an even byte only, otherwise 1. `None` if nothing can be found.
pub fn search_window(
    offset: usize,
    end: usize,
    needle_length: usize,
    forward: bool,
    unit: usize,
) -> Option<Range<usize>> {
    if unit == 2 && (end == 1 || needle_length == 1) {
        return None;
    }
    let (offset, end, needle) = (offset / unit, end / unit, needle_length / unit);
    let window = if forward {
        offset..end
    } else {
        0..end.min(offset + needle)
    };
    (window.start <= window.end && window.len() >= needle).then_some(window)
}
