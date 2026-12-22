//! Wrapping text with ANSI escape sequences to a number of columns, as the `wrap-ansi` package does.
//!
//! `\n`, `\r` and `\r\n` each end a line and come out as `\n`. Every row of a line reopens the SGR
//! style and the OSC 8 hyperlink that are open where it starts, and closes them where it ends.

use crate::ansi::{consume_ansi, is_escape};
use crate::grapheme::Segmenter;
use crate::sgr::close_code;
use crate::unit::{Unit, append_ascii, append_decimal, code_point_at, find_escape};
use crate::width::code_point_width;
use crate::{OutOfMemory, append, check_list, push};

/// The options of [`wrap_ansi`].
#[derive(Clone, Copy)]
pub struct WrapOptions {
    /// Break words that are longer than a row.
    pub hard: bool,
    /// Move a word that does not fit to the next row, instead of breaking it where the row ends.
    pub word_wrap: bool,
    /// Remove the spaces around the rows.
    pub trim: bool,
    /// Whether East Asian Ambiguous characters take one column.
    pub ambiguous_is_narrow: bool,
}

/// What a row counts for against the limit: what it took in the C++ that this replaces, so that a
/// limit allows the same number of rows.
const ROW_BYTES: usize = 32;

const SPACE: u32 = 0x20;
const TAB: u32 = 0x09;

fn is_blank<T: Unit>(unit: T) -> bool {
    matches!(unit.value(), SPACE | TAB)
}

#[derive(Clone, Copy)]
struct Row {
    start: usize,
    /// How much of the row has had its leading spaces removed.
    trimmed: usize,
    is_trim_done: bool,
}

/// The rows of one line, one after another in one buffer. Only the last one changes. Neither one
/// row nor the list of rows may take more than `limit` bytes.
struct Rows<T> {
    units: Vec<T>,
    rows: Vec<Row>,
    limit: usize,
}

impl<T: Unit> Rows<T> {
    fn clear(&mut self) {
        self.units.clear();
        self.rows.clear();
    }

    fn start_row(&mut self) -> Result<(), OutOfMemory> {
        check_list(self.rows.len(), 1, ROW_BYTES, self.limit)?;
        let start = self.units.len();
        push(
            &mut self.rows,
            Row {
                start,
                trimmed: 0,
                is_trim_done: false,
            },
        )
    }

    fn append(&mut self, units: &[T]) -> Result<(), OutOfMemory> {
        check_list(self.last().len(), units.len(), size_of::<T>(), self.limit)?;
        append(&mut self.units, units)
    }

    fn last_start(&self) -> usize {
        self.rows.last().map_or(0, |row| row.start)
    }

    fn last(&self) -> &[T] {
        &self.units[self.last_start()..]
    }

    fn row(&self, index: usize) -> &[T] {
        let end = self
            .rows
            .get(index + 1)
            .map_or(self.units.len(), |next| next.start);
        &self.units[self.rows[index].start..end]
    }

    /// Makes the last row a part of the one before it.
    fn join_last(&mut self) -> Result<(), OutOfMemory> {
        let previous = self.rows.len() - 2;
        let joined = self.units.len() - self.rows[previous].start;
        check_list(0, joined, size_of::<T>(), self.limit)?;
        self.rows.pop();
        Ok(())
    }

    /// Removes the spaces and tabs at the start of the last row, between its escape sequences.
    /// Returns how many columns that was.
    fn trim_leading_spaces(&mut self) -> usize {
        let Some(row) = self.rows.last_mut() else {
            return 0;
        };
        if row.is_trim_done {
            return 0;
        }
        let units = &mut self.units[row.start..];
        let mut read = row.trimmed;
        let mut write = row.trimmed;
        let mut removed = 0;
        while read < units.len() {
            let unit = units[read];
            if is_escape(unit.value()) {
                let length = consume_ansi::<false, T>(units, read) - read;
                units.copy_within(read..read + length, write);
                read += length;
                write += length;
            } else if is_blank(unit) {
                removed += usize::from(unit.value() == SPACE);
                read += 1;
            } else {
                row.is_trim_done = true;
                break;
            }
        }
        row.trimmed = write;
        if write != read {
            let rest = units.len() - read;
            units.copy_within(read.., write);
            self.units.truncate(row.start + write + rest);
        }
        removed
    }
}

fn visible_width<T: Unit>(units: &[T], options: WrapOptions) -> usize {
    if units.is_empty() {
        return 0;
    }
    T::width_excluding_ansi(units, !options.ambiguous_is_narrow)
}

/// A word can start with escape sequences, which hide the character that lands on the seam.
fn skip_leading_ansi<T: Unit>(word: &[T]) -> &[T] {
    match word.first() {
        Some(first) if is_escape(first.value()) => &word[consume_ansi::<false, T>(word, 0)..],
        _ => word,
    }
}

/// Whether a space before the word ends a cluster. A mark, a ZWJ or a variation selector at the
/// start of a word would make the widths of the row not add up.
fn starts_new_cluster<T: Unit>(word: &[T]) -> bool {
    let word = skip_leading_ansi(word);
    if word.is_empty() {
        return true;
    }
    let (code_point, _) = code_point_at(word, 0);
    code_point < 0x80 || Segmenter::default().breaks(SPACE, code_point)
}

/// Whether the widths add up where a word follows the row without a space between: only known if
/// both sides are ASCII.
fn is_seam_ascii<T: Unit>(row_tail: u32, word: &[T]) -> bool {
    let word = skip_leading_ansi(word);
    word.first()
        .is_none_or(|first| row_tail < 0x80 && first.value() < 0x80)
}

fn next_space<T: Unit>(units: &[T], from: usize) -> usize {
    units[from..]
        .iter()
        .position(|unit| unit.value() == SPACE)
        .map_or(units.len(), |offset| from + offset)
}

/// Where the word that starts at `start` ends. A space inside an escape sequence, as in the URL of
/// a hyperlink, does not separate words.
fn find_word_end<T: Unit>(line: &[T], start: usize) -> usize {
    let mut space = next_space(line, start);
    let mut at = start;
    loop {
        let Some(found) = find_escape(&line[at..space]) else {
            return space;
        };
        let escape = at + found;
        let end = consume_ansi::<false, T>(line, escape);
        at = if end > escape { end } else { escape + 1 };
        if at > space {
            space = next_space(line, at);
        }
    }
}

/// Appends a word to the rows, breaking it wherever a row is full.
fn wrap_word<T: Unit>(
    rows: &mut Rows<T>,
    word: &[T],
    columns: usize,
    options: WrapOptions,
) -> Result<(), OutOfMemory> {
    let mut used = visible_width(rows.last(), options);
    let mut at = 0;
    while at < word.len() {
        if is_escape(word[at].value()) {
            let end = consume_ansi::<false, T>(word, at);
            rows.append(&word[at..end])?;
            at = end;
            continue;
        }
        let (code_point, length) = code_point_at(word, at);
        let width = usize::from(code_point_width(code_point, !options.ambiguous_is_narrow));
        if used + width > columns {
            rows.start_row()?;
            used = 0;
        }
        rows.append(&word[at..at + length])?;
        used += width;
        at += length;
        if used == columns && at < word.len() {
            rows.start_row()?;
            used = 0;
        }
    }
    if used == 0 && !rows.last().is_empty() && rows.rows.len() > 1 {
        rows.join_last()?;
    }
    Ok(())
}

/// Removes the spaces after the last word of a row that has visible text. Escape sequences and
/// text without width stay.
fn trim_trailing_spaces<'a, T: Unit>(
    row: &'a [T],
    options: WrapOptions,
    scratch: &'a mut Vec<T>,
) -> Result<&'a [T], OutOfMemory> {
    let mut visible_end = 0;
    let mut start = 0;
    loop {
        let end = find_word_end(row, start);
        if visible_width(&row[start..end], options) > 0 {
            visible_end = end;
        }
        if end == row.len() {
            break;
        }
        start = end + 1;
    }
    if visible_end == row.len() {
        return Ok(row);
    }
    scratch.clear();
    append(scratch, &row[..visible_end])?;
    let mut at = visible_end;
    while at < row.len() {
        if is_escape(row[at].value()) {
            let end = consume_ansi::<false, T>(row, at);
            append(scratch, &row[at..end])?;
            at = end;
        } else {
            if row[at].value() != SPACE {
                push(scratch, row[at])?;
            }
            at += 1;
        }
    }
    Ok(scratch)
}

/// The style and the hyperlink that are open.
struct Open<T> {
    code: Option<u32>,
    /// `params;URI` of the hyperlink, or empty.
    link: Vec<T>,
}

fn sgr_code<T: Unit>(body: &[T]) -> Option<u32> {
    let mut code = 0u32;
    for unit in body {
        match unit.value() {
            digit @ 0x30..=0x39 => code = code.wrapping_mul(10).wrapping_add(digit - 0x30),
            0x6D => return Some(code),
            _ => break,
        }
    }
    None
}

/// Reads the escape sequence at `start` into `open`, and returns its end, which is past `start`.
/// Only a CSI with one number and `m`, and a terminated OSC 8, change anything. The bytes of the
/// others are skipped.
fn track_escape<T: Unit>(
    row: &[T],
    start: usize,
    open: &mut Open<T>,
) -> Result<usize, OutOfMemory> {
    let end = row.len();
    let unit_at = |index: usize| row[index].value();
    let body;
    let mut is_csi = false;
    let mut is_osc = false;
    match unit_at(start) {
        0x1B => {
            if end - start < 2 {
                return Ok(end);
            }
            body = start + 2;
            match unit_at(start + 1) {
                0x5B => is_csi = true,
                0x5D => is_osc = true,
                0x50 | 0x58 | 0x5E | 0x5F => {}
                0x20..=0x2F => {
                    let takes_one = end - start >= 3 && unit_at(body) != 0x1B;
                    return Ok(if takes_one { start + 3 } else { body });
                }
                0x30..=0x7E => return Ok(body),
                _ => return Ok(start + 1),
            }
        }
        0x9B => {
            is_csi = true;
            body = start + 1;
        }
        0x9D => {
            is_osc = true;
            body = start + 1;
        }
        0x90 | 0x98 | 0x9E | 0x9F => body = start + 1,
        _ => return Ok(start + 1),
    }

    if is_csi {
        let mut sequence_end = end;
        for index in body..end {
            let unit = unit_at(index);
            if unit == 0x1B {
                sequence_end = index;
                break;
            }
            if (0x40..=0x7E).contains(&unit) || matches!(unit, 0x18 | 0x1A | 0x9C) {
                sequence_end = index + 1;
                break;
            }
        }
        if let Some(code) = sgr_code(&row[body..sequence_end]) {
            open.code = (code != 39 && code != 0).then_some(code);
        }
        return Ok(sequence_end);
    }

    let mut sequence_end = end;
    let mut payload_end = end;
    let mut is_terminated = false;
    for index in body..end {
        let unit = unit_at(index);
        if unit == 0x1B {
            payload_end = index;
            is_terminated = index + 1 < end && unit_at(index + 1) == u32::from(b'\\');
            sequence_end = if is_terminated { index + 2 } else { index };
            break;
        }
        if (is_osc && unit == 0x07) || unit == 0x9C {
            payload_end = index;
            sequence_end = index + 1;
            is_terminated = true;
            break;
        }
        if matches!(unit, 0x18 | 0x1A) {
            payload_end = index;
            sequence_end = index + 1;
            break;
        }
    }

    let is_link = is_osc
        && is_terminated
        && payload_end - body >= 2
        && unit_at(body) == u32::from(b'8')
        && unit_at(body + 1) == u32::from(b';');
    if !is_link {
        return Ok(sequence_end);
    }
    let params = &row[body + 2..payload_end];
    let Some(separator) = params
        .iter()
        .position(|unit| unit.value() == u32::from(b';'))
    else {
        return Ok(sequence_end);
    };
    open.link.clear();
    if separator + 1 < params.len() {
        append(&mut open.link, params)?;
    }
    Ok(sequence_end)
}

fn append_sgr<T: Unit>(out: &mut Vec<T>, code: u32) -> Result<(), OutOfMemory> {
    append_ascii(out, b"\x1b[")?;
    append_decimal(out, code)?;
    append_ascii(out, b"m")
}

fn join_rows<T: Unit>(
    rows: &Rows<T>,
    options: WrapOptions,
    out: &mut Vec<T>,
    open: &mut Open<T>,
    scratch: &mut Vec<T>,
    limit: usize,
) -> Result<(), OutOfMemory> {
    open.code = None;
    open.link.clear();
    let count = rows.rows.len();
    for index in 0..count {
        if index > 0 {
            append_ascii(out, b"\n")?;
            if let Some(code) = open.code
                && close_code(code) != 0
            {
                append_sgr(out, code)?;
            }
            if !open.link.is_empty() {
                append_ascii(out, b"\x1b]8;")?;
                append(out, &open.link)?;
                append_ascii(out, b"\x07")?;
            }
        }

        let row = rows.row(index);
        let row = if options.trim {
            trim_trailing_spaces(row, options, scratch)?
        } else {
            row
        };
        let mut at = 0;
        while at < row.len() {
            let Some(found) = find_escape(&row[at..]) else {
                append(out, &row[at..])?;
                break;
            };
            let end = track_escape(row, at + found, open)?;
            append(out, &row[at..end])?;
            at = end;
        }

        if index + 1 < count {
            if !open.link.is_empty() {
                append_ascii(out, b"\x1b]8;;\x07")?;
            }
            if let Some(code) = open.code {
                let close = close_code(code);
                if close != 0 {
                    append_sgr(out, close)?;
                }
            }
        }
        if out.len() > limit {
            return Err(OutOfMemory);
        }
    }
    Ok(())
}

/// Splits one line, which has no line breaks, into rows.
fn wrap_line<T: Unit>(
    line: &[T],
    columns: usize,
    options: WrapOptions,
    rows: &mut Rows<T>,
) -> Result<(), OutOfMemory> {
    if options.trim && line.iter().all(|&unit| is_blank(unit)) {
        return Ok(());
    }
    rows.start_row()?;

    let mut row_width = 0usize;
    let mut is_row_width_stale = false;
    let mut start = 0;
    let mut is_first_word = true;
    loop {
        let end = find_word_end(line, start);
        let word = &line[start..end];

        if options.trim {
            let removed = rows.trim_leading_spaces();
            if !is_row_width_stale {
                row_width = row_width.saturating_sub(removed);
            }
        }
        if is_row_width_stale {
            row_width = visible_width(rows.last(), options);
            is_row_width_stale = false;
        }

        let mut length = row_width;
        let mut has_space_before = true;
        let mut row_tail = SPACE;
        if !is_first_word {
            if length >= columns && (!options.word_wrap || !options.trim) {
                rows.start_row()?;
                length = 0;
            }
            if length > 0 || !options.trim {
                rows.append(&[T::from_value(SPACE)])?;
                length += 1;
            } else if let Some(last) = rows.last().last() {
                has_space_before = false;
                row_tail = last.value();
            }
        }

        let word_width = visible_width(word, options);
        let mut breaks_word = options.hard && word_width > columns;
        if breaks_word {
            let remaining = columns.saturating_sub(length);
            let breaks_from_here = 1 + if word_width > remaining {
                (word_width - remaining - 1) / columns
            } else {
                0
            };
            if (word_width - 1) / columns < breaks_from_here {
                rows.start_row()?;
            }
        } else {
            if length + word_width > columns && length > 0 && word_width > 0 {
                if !options.word_wrap && length < columns {
                    breaks_word = true;
                } else {
                    rows.start_row()?;
                    length = 0;
                }
            }
            breaks_word |= length + word_width > columns && !options.word_wrap;
        }

        if breaks_word {
            is_row_width_stale = true;
            wrap_word(rows, word, columns, options)?;
        } else {
            rows.append(word)?;
            let adds_up = if has_space_before {
                starts_new_cluster(word)
            } else {
                is_seam_ascii(row_tail, word)
            };
            if adds_up {
                row_width = length + word_width;
            } else {
                is_row_width_stale = true;
            }
        }

        if end == line.len() {
            return Ok(());
        }
        start = end + 1;
        is_first_word = false;
    }
}

/// The text wrapped to `columns`, or `None` if it stays as it is: for no columns and no text.
///
/// Fails if the result, one row or the list of the rows of a line takes more than `limit` bytes,
/// a UTF-16 unit counting as two in a row. Each row reopens the hyperlink, so the result can be much
/// longer than the input.
pub fn wrap_ansi<T: Unit>(
    input: &[T],
    columns: usize,
    options: WrapOptions,
    limit: usize,
) -> Result<Option<Vec<T>>, OutOfMemory> {
    if columns == 0 || input.is_empty() {
        return Ok(None);
    }
    let mut out = Vec::new();
    let mut rows = Rows {
        units: Vec::new(),
        rows: Vec::new(),
        limit,
    };
    let mut open = Open {
        code: None,
        link: Vec::new(),
    };
    let mut scratch = Vec::new();
    let is_break = |unit: &T| matches!(unit.value(), 0x0A | 0x0D);
    let mut start = 0;
    loop {
        let end = input[start..]
            .iter()
            .position(is_break)
            .map_or(input.len(), |offset| start + offset);
        if start > 0 {
            append_ascii(&mut out, b"\n")?;
        }
        rows.clear();
        wrap_line(&input[start..end], columns, options, &mut rows)?;
        join_rows(&rows, options, &mut out, &mut open, &mut scratch, limit)?;
        if end == input.len() {
            break;
        }
        let is_pair = input[end].value() == 0x0D
            && input.get(end + 1).is_some_and(|next| next.value() == 0x0A);
        start = end + 1 + usize::from(is_pair);
    }
    if out.len() > limit {
        return Err(OutOfMemory);
    }
    Ok(Some(out))
}
