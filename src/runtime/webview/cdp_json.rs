//! The field scanner and the command builder of `src/runtime/webview/ChromeBackend.cpp` and
//! `src/runtime/webview/ChromeBackend.h`. The messages of the DevTools protocol are flat and their shapes known, so what
//! is read is cut out of the text, and only a value that JavaScript gets is parsed.
#![forbid(unsafe_code)]

use std::io::Write as _;

/// The value that begins at `start`, which ends at a comma or at the bracket that closes what holds it.
fn scan_value(json: &[u8]) -> &[u8] {
    let (mut depth, mut in_string, mut escaped) = (0usize, false, false);
    for (index, &byte) in json.iter().enumerate() {
        if escaped {
            escaped = false;
            continue;
        }
        match byte {
            b'\\' => escaped = true,
            b'"' => in_string = !in_string,
            _ if in_string => {}
            b'{' | b'[' => depth += 1,
            b'}' | b']' if depth == 0 => return &json[..index],
            b'}' | b']' => depth -= 1,
            b',' if depth == 0 => return &json[..index],
            _ => {}
        }
    }
    json
}

/// The text of the value of `key` in the outermost object, empty if it has none.
pub(crate) fn field<'a>(json: &'a [u8], key: &str) -> &'a [u8] {
    let key = key.as_bytes();
    let (mut depth, mut in_string, mut escaped) = (0isize, false, false);
    let mut index = 0;
    while index + key.len() + 3 < json.len() {
        let byte = json[index];
        index += 1;
        if escaped {
            escaped = false;
            continue;
        }
        match byte {
            b'\\' => escaped = true,
            b'"' => {
                if !in_string
                    && depth == 1
                    && json[index..].starts_with(key)
                    && json[index + key.len()..].starts_with(b"\":")
                {
                    return scan_value(&json[index + key.len() + 2..]);
                }
                in_string = !in_string;
            }
            _ if in_string => {}
            b'{' | b'[' => depth += 1,
            b'}' | b']' => depth -= 1,
            _ => {}
        }
    }
    b""
}

/// What is between the quotes of a string value, escapes and all. Empty if the value is no string.
pub(crate) fn string(value: &[u8]) -> &[u8] {
    match value.trim_ascii() {
        [b'"', inner @ .., b'"'] => inner,
        _ => b"",
    }
}

/// The `id` of a response. 0: the message is an event.
pub(crate) fn id(json: &[u8]) -> u32 {
    field(json, "id")
        .iter()
        .map_while(|&byte| byte.is_ascii_digit().then(|| u32::from(byte - b'0')))
        .fold(0, |id, digit| id.wrapping_mul(10).wrapping_add(digit))
}

/// `units` as a JSON string in UTF-8. A surrogate without its other half stays an escape.
pub(crate) fn quote(out: &mut Vec<u8>, units: impl Iterator<Item = u16>) {
    out.push(b'"');
    for unit in char::decode_utf16(units) {
        match unit {
            Ok('"') => out.extend_from_slice(b"\\\""),
            Ok('\\') => out.extend_from_slice(b"\\\\"),
            Ok('\u{8}') => out.extend_from_slice(b"\\b"),
            Ok('\u{c}') => out.extend_from_slice(b"\\f"),
            Ok('\n') => out.extend_from_slice(b"\\n"),
            Ok('\r') => out.extend_from_slice(b"\\r"),
            Ok('\t') => out.extend_from_slice(b"\\t"),
            Ok(control @ '\0'..='\x1f') => {
                let _ = write!(out, "\\u{:04x}", u32::from(control));
            }
            Ok(other) => {
                out.extend_from_slice(other.encode_utf8(&mut [0; 4]).as_bytes());
            }
            Err(lone) => {
                let _ = write!(out, "\\u{:04x}", lone.unpaired_surrogate());
            }
        }
    }
    out.push(b'"');
}

/// One command, without the NUL that ends it on a pipe.
pub(crate) struct Command {
    frame: Vec<u8>,
    has_param: bool,
    /// `params` came as JSON, so there is no brace of it to close.
    has_raw_params: bool,
}

impl Command {
    fn head(id: u32, session: &[u8], method: impl FnOnce(&mut Vec<u8>)) -> Vec<u8> {
        let mut frame = Vec::with_capacity(96);
        let _ = write!(frame, "{{\"id\":{id},\"method\":");
        method(&mut frame);
        if !session.is_empty() {
            frame.extend_from_slice(b",\"sessionId\":\"");
            frame.extend_from_slice(session);
            frame.push(b'"');
        }
        frame.extend_from_slice(b",\"params\":");
        frame
    }

    pub(crate) fn new(id: u32, method: &str, session: &[u8]) -> Self {
        let mut frame = Self::head(id, session, |frame| {
            frame.push(b'"');
            frame.extend_from_slice(method.as_bytes());
            frame.push(b'"');
        });
        frame.push(b'{');
        Self {
            frame,
            has_param: false,
            has_raw_params: false,
        }
    }

    /// `method` and `params` as the caller of `view.cdp()` wrote them. `params` is what `JSON.stringify` made.
    pub(crate) fn raw(id: u32, method: &[u16], session: &[u8], params: &[u8]) -> Self {
        let mut frame = Self::head(id, session, |frame| quote(frame, method.iter().copied()));
        frame.extend_from_slice(params);
        Self {
            frame,
            has_param: false,
            has_raw_params: true,
        }
    }

    fn key(&mut self, key: &str) {
        if self.has_param {
            self.frame.push(b',');
        }
        self.has_param = true;
        let _ = write!(self.frame, "\"{key}\":");
    }

    pub(crate) fn text(mut self, key: &str, value: &[u16]) -> Self {
        self.key(key);
        quote(&mut self.frame, value.iter().copied());
        self
    }

    pub(crate) fn str(mut self, key: &str, value: &str) -> Self {
        self.key(key);
        quote(&mut self.frame, value.encode_utf16());
        self
    }

    /// Bytes that came from the browser.
    pub(crate) fn bytes(self, key: &str, value: &[u8]) -> Self {
        let value = String::from_utf8_lossy(value);
        self.str(key, &value)
    }

    pub(crate) fn int(mut self, key: &str, value: i64) -> Self {
        self.key(key);
        let _ = write!(self.frame, "{value}");
        self
    }

    /// `value` as `String(value)` writes it.
    pub(crate) fn number(mut self, key: &str, value: f64) -> Self {
        self.key(key);
        let mut buffer = [0; 124];
        self.frame
            .extend_from_slice(bun_core::fmt::FormatDouble::dtoa(&mut buffer, value));
        self
    }

    pub(crate) fn boolean(mut self, key: &str, value: bool) -> Self {
        self.key(key);
        let _ = write!(self.frame, "{value}");
        self
    }

    pub(crate) fn finish(mut self) -> Vec<u8> {
        if !self.has_raw_params {
            self.frame.push(b'}');
        }
        self.frame.push(b'}');
        self.frame
    }
}
