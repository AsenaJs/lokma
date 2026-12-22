use bun_core::fmt::{ItoaBuf, itoa};
use bun_core::strings::eql_case_insensitive_ascii_check_length as eql_ignoring_case;
use bun_core::vec::BorrowedCursor;
use bun_http_types::date::write_http_date;

bitflags::bitflags! {
    /// The fields that a `ServerResponse` has decided on and leaves to native code: `kAutoHeader*` in src/js/node/_http_server.ts.
    #[derive(Clone, Copy, Debug, PartialEq, Eq)]
    pub struct AutoFields: u32 {
        const DATE = 1 << 0;
        const KEEP_ALIVE = 1 << 1;
        const CLOSE = 1 << 2;
        /// With `KEEP_ALIVE`: a `Keep-Alive` field too.
        const KEEP_ALIVE_TIMEOUT = 1 << 3;
        const CHUNKED = 1 << 4;
        const CHUNKED_BODY = 1 << 5;
        const BODY_UNTIL_CLOSE = 2 << 5;
        const NO_BODY = 3 << 5;
    }
}

/// How the end of a response's body is told (RFC 9112 §6.3), where the head or its status decides it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum BodyFraming {
    Chunked,
    UntilClose,
    /// The response ends at the empty line.
    NoBody,
}

/// `Date: <IMF-fixdate>\r\n`, for one second.
#[derive(Clone, Copy)]
pub struct DateLine {
    second: u64,
    line: [u8; Self::LEN],
}

impl DateLine {
    const LEN: usize = 37;

    /// `second` is counted from 1970.
    pub fn new(second: u64) -> Self {
        let mut line = *b"Date: Thu, 01 Jan 1970 00:00:00 GMT\r\n";
        let mut buffer = [0; 32];
        let date = write_http_date(&mut buffer, second.saturating_mul(1000));
        if let Some((_, rest)) = line.split_first_chunk_mut::<6>() {
            for (to, from) in rest.iter_mut().zip(date) {
                *to = *from;
            }
        }
        Self { second, line }
    }

    pub fn second(&self) -> u64 {
        self.second
    }

    fn as_bytes(&self) -> &[u8] {
        &self.line
    }
}

const VERSION: &[u8] = b"HTTP/1.1 ";
const KEEP_ALIVE: &[u8] = b"Connection: keep-alive\r\n";
const KEEP_ALIVE_TIMEOUT: &[u8] = b"Keep-Alive: timeout=";
const CLOSE: &[u8] = b"Connection: close\r\n";
const CHUNKED: &[u8] = b"Transfer-Encoding: chunked\r\n";

/// Names and values in turn.
pub trait Texts<'a>: Iterator<Item = &'a [u8]> + Clone {}
impl<'a, T: Iterator<Item = &'a [u8]> + Clone> Texts<'a> for T {}

/// The status line and the fields of a response of a `node:http` server, without the empty line that ends them.
///
/// `texts` gives the name and the value of each field in turn. They are written as they are: `ServerResponse` has checked them.
pub struct ResponseHead<'a, T> {
    status: &'a [u8],
    texts: T,
    auto: AutoFields,
    keep_alive_timeout: ItoaBuf,
    keep_alive_seconds: u32,
    date: &'a DateLine,
    len: usize,
    has_content_length: bool,
    has_transfer_encoding: bool,
}

impl<'a, T: Texts<'a>> ResponseHead<'a, T> {
    /// `status` is `200 OK`.
    pub fn new(
        status: &'a [u8],
        texts: T,
        auto: AutoFields,
        keep_alive_seconds: u32,
        date: &'a DateLine,
    ) -> Self {
        let mut head = Self {
            status,
            texts,
            auto,
            keep_alive_timeout: ItoaBuf::new(),
            keep_alive_seconds,
            date,
            len: 0,
            has_content_length: false,
            has_transfer_encoding: false,
        };
        let mut texts = head.texts.clone();
        while let (Some(name), Some(_)) = (texts.next(), texts.next()) {
            match name.len() {
                14 => head.has_content_length |= eql_ignoring_case(name, b"content-length"),
                17 => head.has_transfer_encoding |= eql_ignoring_case(name, b"transfer-encoding"),
                _ => {}
            }
        }
        let mut len = 0;
        head.each_piece(|piece| len += piece.len());
        head.len = len;
        head
    }

    fn each_piece(&mut self, mut piece: impl FnMut(&[u8])) {
        piece(VERSION);
        piece(self.status);
        piece(b"\r\n");
        let mut texts = self.texts.clone();
        while let (Some(name), Some(value)) = (texts.next(), texts.next()) {
            piece(name);
            piece(b": ");
            piece(value);
            piece(b"\r\n");
        }
        if self.auto.contains(AutoFields::DATE) {
            piece(self.date.as_bytes());
        }
        if self.auto.contains(AutoFields::KEEP_ALIVE) {
            piece(KEEP_ALIVE);
            if self.auto.contains(AutoFields::KEEP_ALIVE_TIMEOUT) {
                piece(KEEP_ALIVE_TIMEOUT);
                piece(itoa(&mut self.keep_alive_timeout, self.keep_alive_seconds));
                piece(b"\r\n");
            }
        } else if self.auto.contains(AutoFields::CLOSE) {
            piece(CLOSE);
        }
        if self.auto.contains(AutoFields::CHUNKED) {
            piece(CHUNKED);
        }
    }

    #[expect(clippy::len_without_is_empty, reason = "it has a status line")]
    pub fn len(&self) -> usize {
        self.len
    }

    /// `out` has room for [`len`](Self::len) bytes.
    pub fn write_to(&mut self, mut out: BorrowedCursor<'_, u8>) {
        self.each_piece(|piece| out.append(piece));
    }

    /// What [`write_to`](Self::write_to) writes, on its own.
    pub fn to_vec(&mut self) -> Vec<u8> {
        let len = self.len();
        let mut rendered = Vec::with_capacity(len);
        bun_core::vec::append_with(&mut rendered, len, |out| self.write_to(out));
        rendered
    }

    /// Whether a field of the program says how long the body is.
    pub fn has_content_length(&self) -> bool {
        self.has_content_length
    }

    /// Whether a field of the program says how the body is encoded.
    pub fn has_transfer_encoding(&self) -> bool {
        self.has_transfer_encoding
    }

    /// What JavaScript decided goes before what the status says.
    pub fn framing(&self) -> Option<BodyFraming> {
        match self.auto.intersection(AutoFields::NO_BODY) {
            AutoFields::CHUNKED_BODY => Some(BodyFraming::Chunked),
            AutoFields::BODY_UNTIL_CLOSE => Some(BodyFraming::UntilClose),
            AutoFields::NO_BODY => Some(BodyFraming::NoBody),
            _ => is_status_without_body(self.status).then_some(BodyFraming::NoBody),
        }
    }
}

/// RFC 9110 §8.6: a 1xx or a 204 has no body. A 304 can have the length of one, so its caller decides.
fn is_status_without_body(status: &[u8]) -> bool {
    matches!(
        status,
        [b'1', _, _] | [b'1', _, _, b' ', ..] | b"204" | [b'2', b'0', b'4', b' ', ..]
    )
}
