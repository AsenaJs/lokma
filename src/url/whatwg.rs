//! <https://url.spec.whatwg.org/>, with what `WTF::URL` makes of a string and of a new value for a part. The parser knows
//! nothing of an engine. The entry points for a JS value (`href_from_js`) are in `bun_jsc`.

mod code_points;
mod host;
mod parser;
mod record;
mod setters;
#[cfg(test)]
mod tests;

use bun_core::strings::CodeUnits;
use bun_core::{
    EncodedSlice, String, UnwrapOrOom as _, WTFString, WTFStringImplExt as _, WTFStringImplStruct,
    idna, strings,
};

use parser::TrailingControls;
use record::{Offsets, Scheme, View};
use setters::Change;

/// WebKit gives ICU room for so many code units. A name whose ASCII form is longer is not valid.
const MAX_IDN_LENGTH: usize = 2048;

fn domain_to_ascii(name: &[u16]) -> Option<Vec<u8>> {
    let mut out = [0; MAX_IDN_LENGTH];
    let ascii = idna::domain_to_ascii(name, &mut out)?;
    ascii.iter().map(|&unit| u8::try_from(unit).ok()).collect()
}

fn encoded(units: CodeUnits<'_>) -> EncodedSlice<'_> {
    match units {
        CodeUnits::U8([]) | CodeUnits::U16([]) => EncodedSlice::EMPTY,
        CodeUnits::U8(units) => EncodedSlice::latin1(units),
        CodeUnits::U16(units) => EncodedSlice::utf16(units),
    }
}

fn to_wtf(string: &String) -> WTFString {
    WTFString::try_from_string(string.clone()).unwrap_or_else(|_| WTFString::empty())
}

fn copy(text: CodeUnits<'_>) -> WTFString {
    WTFString::try_copy(encoded(text)).unwrap_or_oom()
}

/// Percent-encodes the URL, punycode-encodes the hostname, and returns the normalized
/// href. If parsing fails, the returned String's tag is `Dead`.
pub fn href_from_string(str: &String) -> String {
    Parsed::from_string(str).map_or(String::DEAD, |url| url.href())
}
/// [`href_from_string`], serialized with the URL Standard's *exclude fragment* flag.
pub fn href_from_string_without_fragment(str: &String) -> String {
    Parsed::from_string(str).map_or(String::DEAD, |url| url.href_without_fragment())
}
pub fn join(base: &String, relative: &String) -> String {
    parse_joined(base, relative).map_or(String::DEAD, |url| url.href())
}
/// [`join`], serialized with the URL Standard's *exclude fragment* flag.
pub fn join_without_fragment(base: &String, relative: &String) -> String {
    parse_joined(base, relative).map_or(String::DEAD, |url| url.href_without_fragment())
}
/// A base that is not valid counts as none.
fn parse_joined(base: &String, relative: &String) -> Option<Parsed> {
    let base = Parsed::from_string(base);
    Parsed::from_string_with_base(relative, base.as_deref())
}
pub fn file_url_from_string(str: &String) -> String {
    let path = to_wtf(str);
    let url = Serialized::of_path(path.to_encoded_slice().code_units());
    String::clone_latin1(&url)
}
/// Empty if it is no `file:` URL, or the path is no UTF-8. `Dead` if it is no URL.
pub fn path_from_file_url(str: &String) -> String {
    Parsed::from_string(str).map_or(String::DEAD, |url| url.file_system_path())
}

/// A URL for the crates that have no strings of an engine.
struct Serialized {
    href: Vec<u8>,
    offsets: Offsets,
}

impl Serialized {
    fn parse(text: CodeUnits<'_>, base: Option<&Self>) -> Option<Self> {
        let base = base.map(Self::view);
        let (href, offsets) = parser::parse(text, base, TrailingControls::Strip, domain_to_ascii)?;
        Some(Self { href, offsets })
    }

    fn parse_utf8(text: &[u8], base: Option<&Self>) -> Option<Self> {
        with_code_units(text, |text| Self::parse(text, base))
    }

    fn view(&self) -> View<'_> {
        View {
            text: CodeUnits::U8(&self.href),
            offsets: &self.offsets,
        }
    }

    /// On Windows a share can have a name that is no host. It stays as it is.
    fn of_path(path: CodeUnits<'_>) -> Vec<u8> {
        let text = setters::file_url_of_path(path, cfg!(windows));
        match Self::parse(CodeUnits::U8(&text), None) {
            Some(url) => url.href,
            None => text,
        }
    }
}

/// What is no UTF-8 becomes U+FFFD.
fn with_code_units<R>(utf8: &[u8], read: impl FnOnce(CodeUnits<'_>) -> R) -> R {
    match strings::to_utf16_alloc(utf8, false) {
        Ok(None) => read(CodeUnits::U8(utf8)),
        Ok(Some(utf16)) => read(CodeUnits::U16(&utf16)),
        Err(_) => bun_alloc::out_of_memory(),
    }
}

/// [`href_from_string`] of UTF-8. `None` if parsing fails.
pub fn href_from_utf8(text: &[u8]) -> Option<Vec<u8>> {
    Some(Serialized::parse_utf8(text, None)?.href)
}
/// [`join`] of UTF-8. `None` if parsing fails.
pub fn join_utf8(base: &[u8], relative: &[u8]) -> Option<Vec<u8>> {
    let base = Serialized::parse_utf8(base, None);
    Some(Serialized::parse_utf8(relative, base.as_ref())?.href)
}
/// [`file_url_from_string`] of UTF-8.
pub fn file_url_from_utf8(path: &[u8]) -> Vec<u8> {
    with_code_units(path, Serialized::of_path)
}
/// [`path_from_file_url`] of UTF-8. `None` if it is no `file:` URL, or the path is no UTF-8.
pub fn path_from_file_url_utf8(url: &[u8]) -> Option<Vec<u8>> {
    file_system_path(Serialized::parse_utf8(url, None)?.view())
}

fn file_system_path(url: View<'_>) -> Option<Vec<u8>> {
    if url.scheme() != Scheme::File {
        return None;
    }
    #[cfg(windows)]
    {
        Some(record::decode_windows_path(url.host(), url.path()))
    }
    #[cfg(not(windows))]
    {
        record::decode_part(url.path())
    }
}

/// Returns the origin (`scheme://host[:port]`) prefix of `slice` as a borrowed
/// subslice, or `None` if `slice` does not parse as a valid WHATWG URL.
///
/// A valid URL will not have non-ASCII bytes in its origin, so only the leading ASCII prefix is parsed.
pub fn origin_from_slice(slice: &[u8]) -> Option<&[u8]> {
    let first_non_ascii = strings::first_non_ascii(slice).map_or(slice.len(), |i| i as usize);
    let ascii = &slice[..first_non_ascii];
    let url = Serialized::parse(CodeUnits::U8(ascii), None)?;
    ascii.get(..url.view().path_start())
}

/// A serialized URL and where its parts are, owned via [`Parsed`]. If it is not valid, the string is what has not parsed.
///
/// A part that is borrowed is ASCII, in 8-bit or in 16-bit code units.
#[derive(Clone)]
pub struct URL {
    string: WTFString,
    offsets: Offsets,
}

impl URL {
    #[inline]
    fn view(&self) -> View<'_> {
        View {
            text: self.string.to_encoded_slice().code_units(),
            offsets: &self.offsets,
        }
    }

    pub fn is_valid(&self) -> bool {
        self.offsets.is_valid
    }
    /// As [`href`](Self::href).
    pub fn string(&self) -> &WTFStringImplStruct {
        &self.string
    }
    pub fn has_special_scheme(&self) -> bool {
        self.view().scheme() != Scheme::NotSpecial
    }
    pub fn is_http_or_https(&self) -> bool {
        self.offsets.is_http_family
    }
    /// Of its scheme.
    pub fn is_default_port(&self, port: u16) -> bool {
        self.view().scheme() == Scheme::Special(port)
    }
    /// Empty if there is no '#'.
    pub fn fragment_identifier_with_leading_number_sign(&self) -> EncodedSlice<'_> {
        encoded(self.view().fragment_with_number_sign())
    }
    /// Empty if it is no `file:` URL, or the path is no UTF-8.
    pub fn file_system_path(&self) -> String {
        to_string(file_system_path(self.view()))
    }
    /// The URL fragment (the part after `#`), excluding the leading '#'.
    pub fn fragment_identifier(&self) -> EncodedSlice<'_> {
        encoded(self.view().fragment())
    }
    /// Without the leading '?'.
    pub fn query(&self) -> EncodedSlice<'_> {
        encoded(self.view().query())
    }
    /// Also if nothing follows the '#'.
    pub fn has_fragment_identifier(&self) -> bool {
        self.view().has_fragment()
    }
    /// Empty if there is no '?'.
    pub fn query_with_leading_question_mark(&self) -> EncodedSlice<'_> {
        encoded(self.view().query_with_question_mark())
    }
    pub fn protocol(&self) -> EncodedSlice<'_> {
        encoded(self.view().protocol())
    }
    /// What comes before the path, without credentials.
    pub fn protocol_host_and_port(&self) -> String {
        let url = self.view();
        let start = url.offsets.user_start as usize;
        let host = if url.offsets.has_credentials() {
            url.offsets.host_start()
        } else {
            start
        };
        let parts = [url.slice(0, start), url.slice(host, url.path_start())];
        concat(parts.map(encoded))
    }
    pub fn href(&self) -> String {
        String::from_wtf(self.string.clone())
    }
    fn href_without_fragment(&self) -> String {
        if !self.has_fragment_identifier() {
            return self.href();
        }
        let url = self.view();
        String::from_wtf(copy(url.slice(0, self.offsets.query_end as usize)))
    }
    /// Percent-decoded.
    pub fn username(&self) -> String {
        to_string(record::decode_part(self.view().username()))
    }
    /// Percent-decoded.
    pub fn password(&self) -> String {
        to_string(record::decode_part(self.view().password()))
    }
    pub fn encoded_username(&self) -> EncodedSlice<'_> {
        encoded(self.view().username())
    }
    pub fn encoded_password(&self) -> EncodedSlice<'_> {
        encoded(self.view().password())
    }
    pub fn has_opaque_path(&self) -> bool {
        self.offsets.has_opaque_path
    }
    /// The host WITHOUT the port (JS `hostname`).
    ///
    /// ```text
    /// URL("http://example.com:8080").host() => "example.com"
    /// ```
    pub fn host(&self) -> EncodedSlice<'_> {
        encoded(self.view().host())
    }
    /// The host WITH the port (JS `host`).
    ///
    /// ```text
    /// URL("http://example.com:8080").hostname() => "example.com:8080"
    /// ```
    pub fn hostname(&self) -> String {
        let url = self.view();
        let host_and_port = url.slice(url.offsets.host_start(), url.offsets.port_end());
        String::from_wtf(copy(host_and_port))
    }
    /// `u32::MAX` if the port is not set; otherwise within `u16` range.
    pub fn port(&self) -> u32 {
        self.view().port().map_or(u32::MAX, u32::from)
    }
    pub fn pathname(&self) -> EncodedSlice<'_> {
        encoded(self.view().path())
    }
}

fn concat<const N: usize>(parts: [EncodedSlice<'_>; N]) -> String {
    String::from_wtf(WTFString::try_concat(parts).unwrap_or_oom())
}

fn to_string(utf8: Option<Vec<u8>>) -> String {
    utf8.map_or(String::EMPTY, |utf8| String::clone_utf8(&utf8))
}

/// An owned `URL`.
#[derive(Clone)]
pub struct Parsed(URL);

impl Parsed {
    pub fn from_string(str: &String) -> Option<Self> {
        Self::from_string_with_base(str, None)
    }
    pub fn from_utf8(input: &[u8]) -> Option<Self> {
        Self::from_string(&bun_core::StringView::borrow_utf8(input))
    }
    /// `new URL(str, base)`.
    pub fn from_string_with_base(str: &String, base: Option<&URL>) -> Option<Self> {
        Some(Self::from_wtf(&to_wtf(str), base)).filter(|url| url.is_valid())
    }

    /// [`is_valid`](URL::is_valid) tells whether `string` has parsed. It is shared if it is in canonical form.
    #[inline]
    pub fn from_wtf(string: &WTFStringImplStruct, base: Option<&URL>) -> Self {
        let input = string.to_encoded_slice().code_units();
        Self::parse(input, base, TrailingControls::Strip, || string.into())
    }

    /// `input` gives the string of `text`, for a URL that is the same or not valid.
    fn parse(
        text: CodeUnits<'_>,
        base: Option<&URL>,
        trailing: TrailingControls,
        input: impl FnOnce() -> WTFString,
    ) -> Self {
        let base = base.filter(|base| base.is_valid()).map(URL::view);
        let parsed = parser::parse(text, base, trailing, domain_to_ascii)
            .filter(|(href, _)| href.len() <= String::max_length());
        let Some((href, offsets)) = parsed else {
            return Self(URL {
                string: input(),
                offsets: Offsets::default(),
            });
        };
        let string = if record::eq_ascii(text, &href) {
            input()
        } else {
            copy(CodeUnits::U8(&href))
        };
        Self(URL { string, offsets })
    }

    fn apply(&mut self, change: Option<Change>) {
        if let Some(Change { text, trailing }) = change {
            let text = text.units();
            *self = Self::parse(text, None, trailing, || copy(text));
        }
    }
}

/// A setter takes Latin-1 or UTF-16 and parses the URL again. If that fails, every part is empty.
impl Parsed {
    pub fn set_protocol(&mut self, value: EncodedSlice<'_>) {
        self.apply(self.view().with_protocol(value.code_units()))
    }
    pub fn remove_credentials(&mut self) {
        self.change(|url| url.without_credentials())
    }
    pub fn set_username(&mut self, value: EncodedSlice<'_>) {
        self.change(|url| url.with_username(value.code_units()))
    }
    pub fn set_password(&mut self, value: EncodedSlice<'_>) {
        self.change(|url| url.with_password(value.code_units()))
    }
    /// False if `value` is no host.
    pub fn set_host(&mut self, value: EncodedSlice<'_>) -> bool {
        if !self.is_valid() {
            return false;
        }
        let change = self.view().with_host(value.code_units(), domain_to_ascii);
        let is_host = change.is_some();
        self.apply(change);
        is_host && self.is_valid()
    }
    pub fn set_host_and_port(&mut self, value: EncodedSlice<'_>) {
        self.change(|url| url.with_host_and_port(value.code_units(), domain_to_ascii))
    }
    pub fn set_port(&mut self, port: Option<u16>) {
        self.change(|url| url.with_port(port))
    }
    pub fn remove_query(&mut self) {
        self.change(|url| url.with_query(None))
    }
    pub fn remove_fragment_identifier(&mut self) {
        if self.has_fragment_identifier() {
            self.0.string = copy(self.view().slice(0, self.offsets.query_end as usize));
        }
    }
    pub fn set_pathname(&mut self, value: EncodedSlice<'_>) {
        self.change(|url| url.with_path(value.code_units()))
    }
    pub fn set_query(&mut self, value: EncodedSlice<'_>) {
        self.change(|url| url.with_query(Some(value.code_units())))
    }
    pub fn set_fragment_identifier(&mut self, value: EncodedSlice<'_>) {
        self.change(|url| url.with_fragment(value.code_units()))
    }

    /// A URL that is not valid stays as it is.
    fn change(&mut self, change: impl FnOnce(View<'_>) -> Option<Change>) {
        if self.is_valid() {
            self.apply(change(self.view()))
        }
    }
}

impl core::ops::Deref for Parsed {
    type Target = URL;
    fn deref(&self) -> &URL {
        &self.0
    }
}
