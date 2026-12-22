const UTF8: u8 = 0;
const UCS2: u8 = 1;
const UTF16LE: u8 = 2;
const BASE64: u8 = 5;
const BASE64URL: u8 = 6;

/// Bytes that become one piece of the string a [`StringDecoder`] returns.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Part {
    /// Bytes the decoder held back, as they were when the piece was made.
    Held { bytes: [u8; 4], length: u8 },
    /// `input[start..end]`.
    Input { start: usize, end: usize },
}

impl Part {
    /// The bytes of the piece. `input` is the input of the call that returned it.
    pub fn bytes<'a>(&'a self, input: &'a [u8]) -> &'a [u8] {
        match self {
            Self::Held { bytes, length } => &bytes[..usize::from(*length).min(4)],
            Self::Input { start, end } => &input[*start..*end],
        }
    }
}

/// The pieces of one result, in order. Their strings are concatenated.
#[derive(Default, Debug)]
pub struct Parts {
    parts: [Option<Part>; 3],
    count: usize,
}

impl Parts {
    fn push(&mut self, part: Part) {
        let empty = match part {
            Part::Held { length, .. } => length == 0,
            Part::Input { start, end } => start >= end,
        };
        if !empty {
            self.parts[self.count] = Some(part);
            self.count += 1;
        }
    }

    pub fn iter(&self) -> impl Iterator<Item = &Part> {
        self.parts.iter().flatten()
    }
}

/// The state of `node:string_decoder`: the bytes of a character that is not complete yet. The engine
/// glue embeds it in the object, so its layout is that of the C `struct` there.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct StringDecoder {
    pub last_char: [u8; 4],
    pub last_total: u8,
    pub last_need: u8,
    /// `BufferEncodingType`.
    pub encoding: u8,
}

fn check_byte(byte: u8) -> i8 {
    if byte <= 0x7F {
        0
    } else if byte >> 5 == 0x06 {
        2
    } else if byte >> 4 == 0x0E {
        3
    } else if byte >> 3 == 0x1E {
        4
    } else if byte >> 6 == 0x02 {
        -1
    } else {
        -2
    }
}

impl StringDecoder {
    pub fn new(encoding: u8) -> Self {
        Self {
            encoding,
            ..Self::default()
        }
    }

    fn held(self, length: u8) -> Part {
        Part::Held {
            bytes: self.last_char,
            length,
        }
    }

    fn keep(&mut self, at: u8, bytes: &[u8]) {
        let at = usize::from(at).min(4);
        let length = bytes.len().min(4 - at);
        self.last_char[at..at + length].copy_from_slice(&bytes[..length]);
    }

    /// Looks at the last three bytes at most for a UTF-8 character that is not complete, and returns
    /// how many bytes it has in all.
    fn check_incomplete(&mut self, buffer: &[u8], start: usize) -> u8 {
        let Some(mut j) = buffer.len().checked_sub(1) else {
            return 0;
        };
        if j < start {
            return 0;
        }
        for back in 1..=3u8 {
            let count = check_byte(buffer[j]);
            if count >= 0 {
                let mut count = count as u8;
                if count > 0 {
                    if back == 3 && count == 2 {
                        count = 0;
                    } else {
                        self.last_need = count.saturating_sub(back);
                    }
                }
                return count;
            }
            if back == 3 || j == 0 {
                return 0;
            }
            j -= 1;
            if j < start || count == -2 {
                return 0;
            }
        }
        0
    }

    fn held_back(self) -> u8 {
        self.last_total.saturating_sub(self.last_need)
    }

    /// Completes the held character with the start of `input`. `None` while it stays incomplete.
    fn fill_last(&mut self, input: &[u8]) -> Option<Part> {
        let have = self.held_back();
        let need = usize::from(self.last_need);
        if self.encoding == UTF8 {
            for i in 0..input.len().min(need) {
                if input[i] & 0xC0 != 0x80 {
                    self.keep(have, &input[..i]);
                    self.last_need = i as u8;
                    return Some(self.held(have + i as u8));
                }
            }
        }
        if need <= input.len() {
            self.keep(have, &input[..need]);
            return Some(self.held(self.last_total));
        }

        self.keep(have, input);
        let length = input.len() as u8;
        if self.encoding == UTF8 {
            let last_need = self.last_need;
            let held = self.last_char;
            let held_length = (usize::from(have) + input.len()).min(4);
            if self.check_incomplete(&held[..held_length], 0) == 0 {
                self.last_need = length;
                return Some(self.held(have + length));
            }
            self.last_need = last_need;
        }
        self.last_need -= length;
        None
    }

    /// Decodes `input[offset..]`, holding back what is not complete.
    fn text(&mut self, input: &[u8], offset: usize) -> Part {
        let length = input.len();
        let end = match self.encoding {
            UCS2 | UTF16LE => {
                if length == offset {
                    length
                } else if (length - offset).is_multiple_of(2) {
                    let unit = u16::from_le_bytes([input[length - 2], input[length - 1]]);
                    if (0xD800..=0xDBFF).contains(&unit) {
                        self.last_need = 2;
                        self.last_total = 4;
                        self.keep(0, &input[length - 2..]);
                        length - 2
                    } else {
                        length
                    }
                } else {
                    self.last_need = 1;
                    self.last_total = 2;
                    self.keep(0, &input[length - 1..]);
                    length - 1
                }
            }
            UTF8 => {
                let total = self.check_incomplete(input, offset);
                if self.last_need == 0 {
                    length
                } else {
                    self.last_total = total;
                    let end = length - usize::from(self.held_back()).min(length - offset);
                    self.keep(0, &input[end..]);
                    end
                }
            }
            _ => {
                let rest = (length - offset) % 3;
                if rest != 0 {
                    self.last_need = 3 - rest as u8;
                    self.last_total = 3;
                    self.keep(0, &input[length - rest..]);
                }
                length - rest
            }
        };
        Part::Input { start: offset, end }
    }

    fn holds_back(self) -> bool {
        matches!(self.encoding, UTF8 | UCS2 | UTF16LE | BASE64 | BASE64URL)
    }

    /// `decoder.write(input)`.
    pub fn write(&mut self, input: &[u8]) -> Parts {
        let mut parts = Parts::default();
        if input.is_empty() {
            return parts;
        }
        if !self.holds_back() {
            parts.push(Part::Input {
                start: 0,
                end: input.len(),
            });
            return parts;
        }
        if self.last_need == 0 {
            let part = self.text(input, 0);
            parts.push(part);
            return parts;
        }
        let Some(first) = self.fill_last(input) else {
            return parts;
        };
        parts.push(first);
        let offset = usize::from(self.last_need);
        self.last_need = 0;
        self.last_total = 0;
        if offset < input.len() {
            let part = self.text(input, offset);
            parts.push(part);
        }
        parts
    }

    /// `decoder.end(input)`. The bytes held back stay where they are, only their counts are cleared,
    /// as in Node's `FlushData`.
    pub fn end(&mut self, input: &[u8]) -> Parts {
        let mut parts = self.write(input);
        if self.holds_back() && self.last_need != 0 {
            let length = match self.encoding {
                BASE64 | BASE64URL => 3u8.saturating_sub(self.last_need),
                _ => self.held_back(),
            };
            parts.push(self.held(length));
        }
        self.last_total = 0;
        self.last_need = 0;
        parts
    }
}
