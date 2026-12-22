//! Slicing text with ANSI escape sequences by terminal columns. Indices are resolved as
//! `String.prototype.slice` does, a grapheme cluster is never cut, and the slice reopens the styles
//! and the OSC 8 hyperlink that are open where it starts.

use crate::ansi::is_escape_or_st;
use crate::grapheme::Segmenter;
use crate::sgr::{close_code, is_end_code};
use crate::unit::{
    Unit, append_ascii, append_decimal, code_point_at, find_escape, first_non_printable_ascii,
};
use crate::width::{Cluster, code_point_width, fused};
use crate::{OutOfMemory, check_list, push};

const ESC: u32 = 0x1B;
const BEL: u32 = 0x07;
const CAN: u32 = 0x18;
const SUB: u32 = 0x1A;
const C1_ST: u32 = 0x9C;
const C1_CSI: u32 = 0x9B;
const C1_OSC: u32 = 0x9D;

/// The result of [`slice_ansi`].
#[derive(Debug, PartialEq, Eq)]
pub enum Sliced<T> {
    /// The input itself.
    Unchanged,
    /// The ellipsis alone.
    Ellipsis,
    /// The text of the slice, which can be empty.
    Text(Vec<T>),
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum TerminatorKind {
    Bel,
    EscBackslash,
    C1St,
}

#[derive(Clone, Copy)]
struct Link {
    is_open: bool,
    /// The whole sequence in the input.
    start: usize,
    end: usize,
    is_c1: bool,
    terminator: TerminatorKind,
}

#[derive(Clone, Copy)]
enum Token {
    Sgr,
    Link(Link),
    Control,
}

/// Reads the CSI at `start`. Returns its end and whether it is an SGR with plain parameters.
fn parse_csi<T: Unit>(input: &[T], start: usize) -> Option<(usize, bool)> {
    let end = input.len();
    let mut at = match input[start].value() {
        ESC if input
            .get(start + 1)
            .is_some_and(|next| next.value() == u32::from(b'[')) =>
        {
            start + 2
        }
        C1_CSI => start + 1,
        _ => return None,
    };
    let mut is_plain = true;
    while at < end {
        match input[at].value() {
            unit @ 0x40..=0x7E => return Some((at + 1, unit == u32::from(b'm') && is_plain)),
            0x30..=0x3B => {}
            CAN | SUB | C1_ST => return Some((at + 1, false)),
            ESC => return Some((at, false)),
            _ => is_plain = false,
        }
        at += 1;
    }
    Some((end, false))
}

/// Reads the escape sequence at `start` that is no CSI, OSC or control string.
fn parse_short_escape<T: Unit>(input: &[T], start: usize) -> Option<usize> {
    let end = input.len();
    let at = start + 1;
    if at == end {
        return Some(end);
    }
    match input[at].value() {
        ESC => Some(at),
        0x5B | 0x5D | 0x50 | 0x58 | 0x5E | 0x5F => None,
        0x20..=0x2F => Some(match input.get(at + 1) {
            None => end,
            Some(last) if last.value() == ESC => at + 1,
            Some(_) => at + 2,
        }),
        0x30..=0x7E => Some(at + 1),
        _ => None,
    }
}

/// Reads the OSC 8 hyperlink at `start`, if a terminated one is there.
fn parse_link<T: Unit>(input: &[T], start: usize) -> Option<Link> {
    let end = input.len();
    let is = |index: usize, unit: u8| {
        input
            .get(index)
            .is_some_and(|found| found.value() == u32::from(unit))
    };
    let first = input[start].value();
    let (mut at, is_c1) =
        if first == ESC && is(start + 1, b']') && is(start + 2, b'8') && is(start + 3, b';') {
            (start + 4, false)
        } else if first == C1_OSC && is(start + 1, b'8') && is(start + 2, b';') {
            (start + 3, true)
        } else {
            return None;
        };

    while at < end && input[at].value() != u32::from(b';') {
        if matches!(input[at].value(), BEL | C1_ST | ESC | CAN | SUB) {
            return None;
        }
        at += 1;
    }
    if at >= end {
        return None;
    }
    let uri = at + 1;
    for at in uri..end {
        let (sequence_end, terminator) = match input[at].value() {
            BEL => (at + 1, TerminatorKind::Bel),
            ESC if is(at + 1, b'\\') => (at + 2, TerminatorKind::EscBackslash),
            C1_ST => (at + 1, TerminatorKind::C1St),
            ESC | CAN | SUB => return None,
            _ => continue,
        };
        return Some(Link {
            is_open: at > uri,
            start,
            end: sequence_end,
            is_c1,
            terminator,
        });
    }
    None
}

/// Reads the control string (OSC, DCS, SOS, PM, APC or a lone ST) at `start`. One that is not
/// terminated is not one: it must not take the rest of the text with it.
fn parse_control_string<T: Unit>(input: &[T], start: usize) -> Option<usize> {
    let end = input.len();
    let (body, takes_bel) = match input[start].value() {
        ESC => match input.get(start + 1)?.value() {
            0x5D => (start + 2, true),
            0x50 | 0x58 | 0x5E | 0x5F => (start + 2, false),
            0x5C => return Some(start + 2),
            _ => return None,
        },
        C1_OSC => (start + 1, true),
        0x90 | 0x98 | 0x9E | 0x9F => (start + 1, false),
        C1_ST => return Some(start + 1),
        _ => return None,
    };
    for at in body..end {
        match input[at].value() {
            BEL if takes_bel => return Some(at + 1),
            ESC => {
                let is_st = input
                    .get(at + 1)
                    .is_some_and(|next| next.value() == u32::from(b'\\'));
                return Some(if is_st { at + 2 } else { at });
            }
            CAN | SUB | C1_ST => return Some(at + 1),
            _ => {}
        }
    }
    None
}

/// The sequence that starts at `start`, and its end.
fn parse_token<T: Unit>(input: &[T], start: usize) -> Option<(Token, usize)> {
    let first = input[start].value();
    if matches!(first, ESC | C1_OSC)
        && let Some(link) = parse_link(input, start)
    {
        return Some((Token::Link(link), link.end));
    }
    if matches!(first, ESC | C1_OSC | 0x90 | 0x98 | 0x9E | 0x9F | C1_ST)
        && let Some(end) = parse_control_string(input, start)
    {
        return Some((Token::Control, end));
    }
    if matches!(first, ESC | C1_CSI)
        && let Some((end, is_sgr)) = parse_csi(input, start)
    {
        let token = if is_sgr { Token::Sgr } else { Token::Control };
        return Some((token, end));
    }
    if first == ESC {
        return parse_short_escape(input, start).map(|end| (Token::Control, end));
    }
    None
}

const MAX_PARAMS: usize = 32;

/// What a waiting sequence counts for against the limit: what it took in the C++ that this
/// replaces, so that a limit allows the same number of them.
const PENDING_BYTES: usize = 24;

struct Params {
    values: [u32; MAX_PARAMS],
    count: usize,
    has_overflow: bool,
    /// `38:2:R:G:B`: the sequence is kept as it is.
    has_colon: bool,
}

impl Params {
    /// The parameters of the SGR sequence in `input[start..end]`. An empty one is 0.
    fn parse<T: Unit>(input: &[T], start: usize, end: usize) -> Params {
        let body = if input[start].value() == C1_CSI {
            start + 1
        } else {
            start + 2
        };
        let mut params = Params {
            values: [0; MAX_PARAMS],
            count: 0,
            has_overflow: false,
            has_colon: false,
        };
        let mut current = 0;
        for unit in &input[body..end - 1] {
            match unit.value() {
                digit @ 0x30..=0x39 => {
                    if current < 100_000 {
                        current = current * 10 + (digit - 0x30);
                    }
                }
                separator @ (0x3A | 0x3B) => {
                    params.has_colon |= separator == 0x3A;
                    if !params.push(current) {
                        return params;
                    }
                    current = 0;
                }
                _ => break,
            }
        }
        params.push(current);
        params
    }

    fn push(&mut self, value: u32) -> bool {
        if self.count >= MAX_PARAMS {
            self.has_overflow = true;
            return false;
        }
        self.values[self.count] = value;
        self.count += 1;
        true
    }

    fn values(&self) -> &[u32] {
        &self.values[..self.count]
    }

    /// The first values of an extended color (`38;5;N` or `38;2;R;G;B`) from `index`, or the code
    /// alone.
    fn color_length(&self, index: usize) -> usize {
        match self.values().get(index + 1) {
            Some(5) if index + 2 < self.count => 3,
            Some(2) if index + 4 < self.count => 5,
            _ => 1,
        }
    }
}

/// How a style was opened, to write it again.
#[derive(Clone, Copy)]
enum Opening {
    Params {
        is_c1: bool,
        values: [u32; 5],
        length: u8,
    },
    /// A sequence of the input as it is.
    Verbatim { start: usize, end: usize },
}

impl Opening {
    fn params(is_c1: bool, params: &[u32]) -> Opening {
        let mut values = [0; 5];
        values[..params.len()].copy_from_slice(params);
        Opening::Params {
            is_c1,
            values,
            length: params.len() as u8,
        }
    }
}

#[derive(Clone, Copy)]
struct Style {
    /// Styles of one slot replace one another.
    slot: u32,
    /// 0 is a full reset.
    close: u32,
    opening: Opening,
}

/// Which styles replace one another: those with the same close code, except where one code closes
/// several independent styles.
fn slot_of(code: u32) -> u32 {
    match close_code(code) {
        22 | 23 | 24 | 54 => code,
        close => close,
    }
}

/// The open styles, in the order in which they were opened.
#[derive(Default)]
struct Styles(Vec<Style>);

impl Styles {
    fn start(&mut self, slot: u32, close: u32, opening: Opening) -> Result<(), OutOfMemory> {
        self.0.retain(|style| style.slot != slot);
        push(
            &mut self.0,
            Style {
                slot,
                close,
                opening,
            },
        )
    }

    /// Follows the SGR sequence in `input[start..end]`.
    fn apply<T: Unit>(&mut self, input: &[T], start: usize, end: usize) -> Result<(), OutOfMemory> {
        let is_c1 = input[start].value() == C1_CSI;
        let params = Params::parse(input, start, end);
        if params.has_colon || params.has_overflow {
            let first = params.values[0];
            return self.start(
                slot_of(first),
                close_code(first),
                Opening::Verbatim { start, end },
            );
        }
        let mut index = 0;
        while index < params.count {
            let code = params.values[index];
            let mut length = 1;
            if code == 0 {
                self.0.clear();
            } else if matches!(code, 38 | 48 | 58) {
                length = params.color_length(index);
                let opening = Opening::params(is_c1, &params.values()[index..index + length]);
                self.start(slot_of(code), close_code(code), opening)?;
            } else if is_end_code(code) {
                self.0.retain(|style| style.close != code);
            } else {
                let opening = Opening::params(is_c1, &[code]);
                self.start(slot_of(code), close_code(code), opening)?;
            }
            index += length;
        }
        Ok(())
    }

    /// Whether the sequence only closes styles that are open. Such a one still counts after the end
    /// of a slice.
    fn only_closes(&self, params: &Params) -> bool {
        let mut closes = false;
        for &code in params.values() {
            if code == 0 {
                closes |= !self.0.is_empty();
            } else if is_end_code(code) {
                closes |= self.0.iter().any(|style| style.close == code);
            } else {
                return false;
            }
        }
        closes
    }
}

/// The output of a slice.
struct Output<T> {
    units: Vec<T>,
}

impl<O: Unit> Output<O> {
    fn append<I: Unit>(&mut self, units: &[I]) -> Result<(), OutOfMemory> {
        crate::reserve(&mut self.units, units.len())?;
        self.units
            .extend(units.iter().map(|unit| O::from_value(unit.value())));
        Ok(())
    }

    fn open<I: Unit>(&mut self, input: &[I], styles: &Styles) -> Result<(), OutOfMemory> {
        for style in &styles.0 {
            match style.opening {
                Opening::Verbatim { start, end } => self.append(&input[start..end])?,
                Opening::Params {
                    is_c1,
                    values,
                    length,
                } => {
                    if is_c1 {
                        push(&mut self.units, O::from_value(C1_CSI))?;
                    } else {
                        append_ascii(&mut self.units, b"\x1b[")?;
                    }
                    for (index, &value) in values[..usize::from(length)].iter().enumerate() {
                        if index > 0 {
                            append_ascii(&mut self.units, b";")?;
                        }
                        append_decimal(&mut self.units, value)?;
                    }
                    append_ascii(&mut self.units, b"m")?;
                }
            }
        }
        Ok(())
    }

    /// The close codes in the reverse order of the styles, each one once.
    fn close(&mut self, styles: &Styles) -> Result<(), OutOfMemory> {
        for (index, style) in styles.0.iter().enumerate().rev() {
            if styles.0[index + 1..]
                .iter()
                .any(|later| later.close == style.close)
            {
                continue;
            }
            append_ascii(&mut self.units, b"\x1b[")?;
            append_decimal(&mut self.units, style.close)?;
            append_ascii(&mut self.units, b"m")?;
        }
        Ok(())
    }

    fn close_link(&mut self, link: Link) -> Result<(), OutOfMemory> {
        if link.is_c1 {
            push(&mut self.units, O::from_value(C1_OSC))?;
            append_ascii(&mut self.units, b"8;;")?;
        } else {
            append_ascii(&mut self.units, b"\x1b]8;;")?;
        }
        match link.terminator {
            TerminatorKind::Bel => append_ascii(&mut self.units, b"\x07"),
            TerminatorKind::EscBackslash => append_ascii(&mut self.units, b"\x1b\\"),
            TerminatorKind::C1St => push(&mut self.units, O::from_value(C1_ST)),
        }
    }
}

/// Where the clusters of the visible text end.
#[derive(Default)]
struct Clusters {
    cluster: Cluster,
    segmenter: Segmenter,
    previous: Option<u32>,
}

impl Clusters {
    fn is_break(&mut self, code_point: u32) -> bool {
        let Some(previous) = self.previous else {
            return true;
        };
        if previous == 0x0D && code_point == 0x0A {
            return false;
        }
        if matches!(previous, 0x0A | 0x0D) || matches!(code_point, 0x0A | 0x0D) {
            self.segmenter = Segmenter::default();
            return true;
        }
        self.segmenter.breaks(previous, code_point)
    }

    fn start(&mut self, code_point: u32, ambiguous_as_wide: bool) {
        self.cluster = Cluster::new(code_point, fused(code_point), ambiguous_as_wide);
        self.previous = Some(code_point);
    }

    fn join(&mut self, code_point: u32, ambiguous_as_wide: bool) {
        self.cluster
            .add(code_point, fused(code_point), ambiguous_as_wide);
        self.previous = Some(code_point);
    }

    /// The columns of the current cluster, which is at most 255 here.
    fn width(&self) -> usize {
        usize::from(self.cluster.width() as u8)
    }

    /// The columns of the current cluster, if there is one.
    fn pending_width(&self) -> usize {
        if self.previous.is_some() {
            self.width()
        } else {
            0
        }
    }
}

/// The width of the whole text, which negative indices are relative to.
fn total_width<T: Unit>(input: &[T], ascii_prefix: usize, ambiguous_as_wide: bool) -> usize {
    let mut total = ascii_prefix.saturating_sub(1);
    let mut clusters = Clusters::default();
    if ascii_prefix > 0 {
        clusters.start(input[ascii_prefix - 1].value(), ambiguous_as_wide);
    }
    let mut at = ascii_prefix;
    while at < input.len() {
        if is_escape_or_st(input[at].value())
            && let Some((_, end)) = parse_token(input, at)
        {
            at = end;
            continue;
        }
        let (code_point, length) = code_point_at(input, at);
        if clusters.is_break(code_point) {
            total += clusters.pending_width();
            clusters.start(code_point, ambiguous_as_wide);
        } else {
            clusters.join(code_point, ambiguous_as_wide);
        }
        at += length;
    }
    total + clusters.pending_width()
}

/// A range of columns, resolved against the width of the text.
struct Bounds {
    start: usize,
    end: usize,
    cuts_start: bool,
    cuts_end: bool,
}

/// `None` if the range is empty. Negative indices count from the end.
fn resolve_bounds(start: f64, end: f64, total: usize) -> Option<Bounds> {
    let width = total as f64;
    let from = if start < 0.0 { width + start } else { start }.max(0.0);
    let to = if end < 0.0 { width + end } else { end }.min(width);
    if !(to > from) {
        return None;
    }
    let (start, end) = (from as usize, to as usize);
    Some(Bounds {
        start,
        end,
        cuts_start: start > 0,
        cuts_end: end < total,
    })
}

#[derive(Clone, Copy)]
struct Pending {
    token: Token,
    start: usize,
    end: usize,
}

#[derive(Clone, Copy)]
enum CutEnd {
    /// Whether the end of the range is before the end of the text.
    Known(bool),
    /// Found on the way.
    Unknown,
}

/// What is left of the text once the walk has passed `end`, if it has not been found to be cut.
struct Snapshot {
    mark: usize,
    styles: Vec<Style>,
    link: Option<Link>,
}

/// One walk over the input that writes the slice.
///
/// `position` is the column of the current cluster, so it only moves at a boundary. Escape
/// sequences after the last visible character wait in `pending` until the next one shows whether
/// they are inside its cluster, or past the end, where only those that close something are kept.
struct Emitter<'a, I: Unit, O: Unit> {
    input: &'a [I],
    ellipsis: &'a [O],
    ambiguous_as_wide: bool,
    /// The first column of the slice.
    start: usize,
    /// The first column after the content, or `usize::MAX`.
    end: usize,
    /// The first column after the range the caller asked for. From `end` to here is the room of an
    /// ellipsis that is only written if something is cut.
    spec_end: usize,
    has_ellipsis: bool,
    needs_start_ellipsis: bool,
    out: Output<O>,
    styles: Styles,
    link: Option<Link>,
    position: usize,
    is_included: bool,
    clusters: Clusters,
    pending: Vec<Pending>,
    /// What the list of waiting sequences may take, in bytes.
    limit: usize,
    snapshot: Option<Snapshot>,
    is_cut_at_end: bool,
    is_past_spec_end: bool,
    at: usize,
}

impl<I: Unit, O: Unit> Emitter<'_, I, O> {
    fn is_bounded(&self) -> bool {
        self.end != usize::MAX
    }

    fn include(&mut self) -> Result<(), OutOfMemory> {
        self.is_included = true;
        self.out.open(self.input, &self.styles)?;
        if self.needs_start_ellipsis {
            self.out.append(self.ellipsis)?;
        }
        if let Some(link) = self.link {
            self.out.append(&self.input[link.start..link.end])?;
        }
        Ok(())
    }

    /// Writes the waiting sequences, or with `only_closing` those that close something.
    fn flush(&mut self, only_closing: bool) -> Result<(), OutOfMemory> {
        let input = self.input;
        for index in 0..self.pending.len() {
            let Pending { token, start, end } = self.pending[index];
            match token {
                Token::Sgr => {
                    if only_closing {
                        let params = Params::parse(input, start, end);
                        if params.has_overflow
                            || params.has_colon
                            || !self.styles.only_closes(&params)
                        {
                            continue;
                        }
                    }
                    self.styles.apply(input, start, end)?;
                }
                Token::Link(link) => {
                    if only_closing && (link.is_open || self.link.is_none()) {
                        continue;
                    }
                    self.link = link.is_open.then_some(link);
                }
                Token::Control => {
                    if only_closing {
                        continue;
                    }
                }
            }
            self.out.append(&input[start..end])?;
        }
        self.pending.clear();
        Ok(())
    }

    fn take_snapshot(&mut self) -> Result<(), OutOfMemory> {
        if self.snapshot.is_some() {
            return Ok(());
        }
        let mut styles = Vec::new();
        crate::append(&mut styles, &self.styles.0)?;
        self.snapshot = Some(Snapshot {
            mark: self.out.units.len(),
            styles,
            link: self.link,
        });
        Ok(())
    }

    /// Takes a sequence. Before the slice it only changes the state.
    fn token(&mut self, token: Token, end: usize) -> Result<(), OutOfMemory> {
        let start = self.at;
        if !self.is_included {
            match token {
                Token::Sgr => self.styles.apply(self.input, start, end)?,
                Token::Link(link) => self.link = link.is_open.then_some(link),
                Token::Control => {}
            }
        } else {
            check_list(self.pending.len(), 1, PENDING_BYTES, self.limit)?;
            push(&mut self.pending, Pending { token, start, end })?;
        }
        self.at = end;
        Ok(())
    }

    /// Takes the visible code point at `at`. `false` means that the slice has ended before it.
    fn visible(&mut self, code_point: u32, length: usize) -> Result<bool, OutOfMemory> {
        let input = self.input;
        let unit = &input[self.at..self.at + length];
        if self.clusters.is_break(code_point) {
            self.position += self.clusters.pending_width();

            if self.is_bounded() && self.position >= self.spec_end {
                if !self.has_ellipsis
                    || self.position > self.spec_end
                    || code_point_width(code_point, self.ambiguous_as_wide) > 0
                {
                    self.is_cut_at_end = true;
                    self.flush(true)?;
                    return Ok(false);
                }
                self.is_past_spec_end = true;
                self.clusters.start(code_point, self.ambiguous_as_wide);
                self.at += length;
                return Ok(true);
            }

            if !self.is_included && self.position >= self.start {
                self.include()?;
            }
            if self.is_included {
                self.flush(false)?;
                if self.is_bounded() && self.position >= self.end && self.spec_end > self.end {
                    self.take_snapshot()?;
                }
                self.out.append(unit)?;
            } else {
                self.pending.clear();
            }
            self.clusters.start(code_point, self.ambiguous_as_wide);
        } else {
            if self.is_included && !self.is_past_spec_end {
                self.flush(false)?;
                self.out.append(unit)?;
            } else if !self.is_included {
                self.pending.clear();
            }
            self.clusters.join(code_point, self.ambiguous_as_wide);
        }
        self.at += length;
        Ok(true)
    }

    /// Writes the next `count` units, which are printable ASCII, at once. `false` means that the
    /// slice has ended.
    fn ascii_run(&mut self, mut count: usize) -> Result<bool, OutOfMemory> {
        if self.clusters.previous.is_some() {
            self.position += self.clusters.width();
            self.clusters.previous = None;
            if self.is_bounded() && self.position >= self.spec_end {
                self.is_cut_at_end = true;
                self.flush(true)?;
                return Ok(false);
            }
        }
        if !self.is_included && self.position < self.start {
            let skipped = (self.start - self.position).min(count);
            self.at += skipped;
            self.position += skipped;
            count -= skipped;
        }
        if count > 0 && !self.is_included && self.position >= self.start {
            self.include()?;
        }
        if count > 0 && self.is_included {
            self.flush(false)?;
            let emitted = if self.is_bounded() {
                self.spec_end.saturating_sub(self.position).min(count)
            } else {
                count
            };
            if emitted > 0 {
                let input = self.input;
                let run = &input[self.at..self.at + emitted];
                if self.spec_end > self.end {
                    let content = self.end.saturating_sub(self.position).min(emitted);
                    self.out.append(&run[..content])?;
                    if emitted > content {
                        self.take_snapshot()?;
                        self.out.append(&run[content..])?;
                    }
                } else {
                    self.out.append(run)?;
                }
                self.at += emitted;
                self.position += emitted;
                count -= emitted;
            }
            if self.is_bounded() && self.position >= self.spec_end {
                self.is_cut_at_end = true;
                return Ok(false);
            }
        }
        self.at += count;
        self.position += count;
        Ok(true)
    }

    fn walk(&mut self) -> Result<(), OutOfMemory> {
        let input = self.input;
        let end = input.len();
        while self.at < end {
            let scan_end = if self.is_bounded() {
                let budget = self
                    .spec_end
                    .saturating_sub(self.position)
                    .saturating_add(4);
                self.at.saturating_add(budget).min(end)
            } else {
                end
            };
            let run_end =
                find_escape(&input[self.at..scan_end]).map_or(scan_end, |offset| self.at + offset);

            let ascii = first_non_printable_ascii(&input[self.at..run_end]);
            if ascii > 1 && !self.ascii_run(ascii - 1)? {
                return Ok(());
            }

            while self.at < run_end {
                let (code_point, length) = code_point_at(input, self.at);
                if !self.visible(code_point, length)? {
                    return Ok(());
                }
            }
            if self.at >= end {
                break;
            }
            if is_escape_or_st(input[self.at].value())
                && let Some((token, token_end)) = parse_token(input, self.at)
            {
                self.token(token, token_end)?;
                continue;
            }
            let (code_point, length) = code_point_at(input, self.at);
            if !self.visible(code_point, length)? {
                return Ok(());
            }
        }
        Ok(())
    }
}

struct Request<'a, O> {
    ellipsis: &'a [O],
    ellipsis_width: usize,
    ambiguous_as_wide: bool,
    start: usize,
    /// `usize::MAX` for no end.
    end: usize,
    cut_end: CutEnd,
    ascii_prefix: usize,
    limit: usize,
}

fn emit<I: Unit, O: Unit>(input: &[I], request: &Request<'_, O>) -> Result<Sliced<O>, OutOfMemory> {
    let Request {
        ellipsis,
        ellipsis_width,
        ambiguous_as_wide,
        mut start,
        mut end,
        cut_end,
        ascii_prefix,
        limit,
    } = *request;
    let is_bounded = end != usize::MAX;
    let cuts_start = start > 0;
    let start_before_budget = start;
    let mut needs_start_ellipsis = false;
    let mut needs_end_ellipsis = false;
    let mut end_budget = 0;

    if ellipsis_width > 0 {
        let room = if is_bounded {
            end - start
        } else {
            usize::MAX - start
        };
        if cuts_start && ellipsis_width < room {
            needs_start_ellipsis = true;
            start += ellipsis_width;
        }
        match cut_end {
            CutEnd::Known(cuts_end) => {
                if cuts_end && ellipsis_width < end - start {
                    needs_end_ellipsis = true;
                    end -= ellipsis_width;
                }
                if (cuts_start || cuts_end) && !needs_start_ellipsis && !needs_end_ellipsis {
                    return Ok(Sliced::Ellipsis);
                }
            }
            CutEnd::Unknown => {
                if is_bounded && ellipsis_width < end - start {
                    needs_end_ellipsis = true;
                    end_budget = ellipsis_width;
                    end -= ellipsis_width;
                }
            }
        }
    }

    let skipped = start.min(ascii_prefix.saturating_sub(1));
    let mut emitter = Emitter {
        input,
        ellipsis,
        ambiguous_as_wide,
        start,
        end,
        spec_end: end.saturating_add(end_budget),
        has_ellipsis: ellipsis_width > 0,
        needs_start_ellipsis,
        out: Output { units: Vec::new() },
        styles: Styles::default(),
        link: None,
        position: skipped,
        is_included: false,
        clusters: Clusters::default(),
        pending: Vec::new(),
        limit,
        snapshot: None,
        is_cut_at_end: false,
        is_past_spec_end: false,
        at: skipped,
    };
    emitter.walk()?;

    let reached_end = !emitter.is_cut_at_end;
    let last_cluster_column = emitter.position;
    let is_bounded = emitter.is_bounded();
    let has_cluster = emitter.clusters.previous.is_some();
    if reached_end {
        emitter.position += emitter.clusters.pending_width();
        if is_bounded && emitter.position > emitter.spec_end {
            emitter.is_cut_at_end = true;
        }
    }

    let is_start_lost = cuts_start
        && (emitter.position > start_before_budget
            || (has_cluster && last_cluster_column >= start_before_budget));
    if ellipsis_width > 0
        && (!emitter.is_included || (!needs_start_ellipsis && !needs_end_ellipsis))
        && (emitter.is_cut_at_end || is_start_lost)
    {
        return Ok(Sliced::Ellipsis);
    }
    if !emitter.is_included {
        return Ok(Sliced::Text(Vec::new()));
    }

    let mut is_discarded = false;
    if end_budget > 0 {
        if !emitter.is_cut_at_end {
            needs_end_ellipsis = false;
        } else if let Some(snapshot) = emitter.snapshot.take() {
            emitter.out.units.truncate(snapshot.mark);
            emitter.styles.0 = snapshot.styles;
            emitter.link = snapshot.link;
            is_discarded = true;
        }
    }

    if reached_end && !is_discarded {
        let only_closing = is_bounded && emitter.position >= emitter.spec_end;
        emitter.flush(only_closing)?;
    }

    if let Some(link) = emitter.link {
        emitter.out.close_link(link)?;
    }
    if needs_end_ellipsis {
        emitter.out.append(ellipsis)?;
    }
    emitter.out.close(&emitter.styles)?;
    Ok(Sliced::Text(emitter.out.units))
}

/// The columns `start..end` of `input`. The indices are integers or infinities, a negative one
/// counts from the end. `ellipsis` marks where text was cut, and `ellipsis_width` is its width.
///
/// `O` has to hold the units of `I`. Fails if the result is longer than `limit`, or if the
/// sequences that wait for the next visible character take more than `limit` bytes.
pub fn slice_ansi<I: Unit, O: Unit>(
    input: &[I],
    start: f64,
    end: f64,
    ellipsis: &[O],
    ellipsis_width: usize,
    ambiguous_as_wide: bool,
    limit: usize,
) -> Result<Sliced<O>, OutOfMemory> {
    if input.is_empty() {
        return Ok(Sliced::Text(Vec::new()));
    }
    if start == 0.0 && !end.is_finite() && end > 0.0 && ellipsis_width == 0 {
        return Ok(Sliced::Unchanged);
    }
    let is_forward = start >= 0.0 && end >= 0.0;

    let mut scanned = input.len();
    if is_forward && end.is_finite() && end + 2.0 < input.len() as f64 {
        scanned = (end + 2.0) as usize;
    }
    let ascii_prefix = first_non_printable_ascii(&input[..scanned]);

    let is_all_ascii = scanned == input.len() && ascii_prefix == input.len();
    if is_all_ascii || (is_forward && end < ascii_prefix as f64) {
        let total = if is_all_ascii {
            input.len()
        } else {
            ascii_prefix
        };
        let Some(bounds) = resolve_bounds(start, end, total) else {
            return Ok(Sliced::Text(Vec::new()));
        };
        let cuts_end = !is_all_ascii || bounds.cuts_end;
        if !bounds.cuts_start && !cuts_end {
            return Ok(Sliced::Unchanged);
        }
        let (mut from, mut to) = (bounds.start, bounds.end);
        let has_start = ellipsis_width > 0 && bounds.cuts_start && ellipsis_width < to - from;
        if has_start {
            from += ellipsis_width;
        }
        let has_end = ellipsis_width > 0 && cuts_end && ellipsis_width < to - from;
        if has_end {
            to -= ellipsis_width;
        }
        if ellipsis_width > 0 && !has_start && !has_end {
            return Ok(Sliced::Ellipsis);
        }
        let mut out = Output { units: Vec::new() };
        if has_start {
            out.append(ellipsis)?;
        }
        out.append(&input[from..to])?;
        if has_end {
            out.append(ellipsis)?;
        }
        return finish(Sliced::Text(out.units), limit);
    }

    let past_any_column = input.len() as f64 * 2.0;
    let request = if start >= 0.0 && !(end < 0.0) {
        if !start.is_finite() || start > past_any_column {
            return Ok(Sliced::Text(Vec::new()));
        }
        let start = start as usize;
        let (end, cut_end) = if !end.is_finite() || end > past_any_column {
            (usize::MAX, CutEnd::Known(false))
        } else {
            let end = end as usize;
            if end <= start {
                return Ok(Sliced::Text(Vec::new()));
            }
            (end, CutEnd::Unknown)
        };
        Request {
            ellipsis,
            ellipsis_width,
            ambiguous_as_wide,
            start,
            end,
            cut_end,
            ascii_prefix,
            limit,
        }
    } else {
        let total = total_width(input, ascii_prefix, ambiguous_as_wide);
        let Some(bounds) = resolve_bounds(start, end, total) else {
            return Ok(Sliced::Text(Vec::new()));
        };
        Request {
            ellipsis,
            ellipsis_width,
            ambiguous_as_wide,
            start: bounds.start,
            end: if bounds.cuts_end {
                bounds.end
            } else {
                usize::MAX
            },
            cut_end: CutEnd::Known(bounds.cuts_end),
            ascii_prefix,
            limit,
        }
    };
    finish(emit(input, &request)?, limit)
}

fn finish<T>(sliced: Sliced<T>, limit: usize) -> Result<Sliced<T>, OutOfMemory> {
    match sliced {
        Sliced::Text(units) if units.len() > limit => Err(OutOfMemory),
        sliced => Ok(sliced),
    }
}
