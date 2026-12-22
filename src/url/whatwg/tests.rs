//! The expected values are those of Bun 1.5.0 with WebKit's parser. Names that are not ASCII go to a stand-in for ICU here:
//! `test/js/web/url/url-wpt-constructor.test.ts` covers UTS #46.

use bun_core::strings::CodeUnits;

use super::parser::{TrailingControls, parse};
use super::record::{Offsets, View, decode_part, decode_windows_path, slice_of};
use super::setters::{Change, file_url_of_path};

fn domain_to_ascii(name: &[u16]) -> Option<Vec<u8>> {
    let name: String = char::decode_utf16(name.iter().copied())
        .collect::<Result<_, _>>()
        .ok()?;
    match name.as_str() {
        "bücher.example" => Some(b"xn--bcher-kva.example".to_vec()),
        "１２７.1" => Some(b"127.1".to_vec()),
        "a％41" => Some(b"a%41".to_vec()),
        _ => None,
    }
}

struct Url {
    href: Vec<u8>,
    offsets: Offsets,
}

impl Url {
    fn read(input: CodeUnits<'_>, base: Option<&Url>, trailing: TrailingControls) -> Option<Self> {
        let (href, offsets) = parse(input, base.map(Url::view), trailing, domain_to_ascii)?;
        Some(Self { href, offsets })
    }

    fn new(input: &str) -> Option<Self> {
        let utf16: Vec<u16> = input.encode_utf16().collect();
        Self::read(CodeUnits::U16(&utf16), None, TrailingControls::Strip)
    }

    fn view(&self) -> View<'_> {
        View {
            text: CodeUnits::U8(&self.href),
            offsets: &self.offsets,
        }
    }

    fn href(&self) -> &str {
        core::str::from_utf8(&self.href).unwrap()
    }
}

fn text(units: CodeUnits<'_>) -> String {
    match units {
        CodeUnits::U8(units) => units.iter().map(|&it| char::from(it)).collect(),
        CodeUnits::U16(units) => String::from_utf16_lossy(units),
    }
}

/// It gives the same for Latin-1 and for UTF-16, and for a base in either.
#[track_caller]
fn resolve(input: &str, base: &str) -> Option<String> {
    let base = (!base.is_empty()).then(|| Url::new(base).expect("a valid base"));
    let utf16: Vec<u16> = input.encode_utf16().collect();
    let read = |input| Url::read(input, base.as_ref(), TrailingControls::Strip);
    let url = read(CodeUnits::U16(&utf16));
    let href = url.as_ref().map(|url| url.href().to_owned());
    if let Ok(latin1) = utf16
        .iter()
        .map(|&it| u8::try_from(it))
        .collect::<Result<Vec<u8>, _>>()
    {
        let narrow = read(CodeUnits::U8(&latin1));
        assert_eq!(
            narrow.map(|url| (url.href, url.offsets)),
            url.map(|url| (url.href, url.offsets))
        );
    }
    if let Some(base) = &base {
        let wide: Vec<u16> = base.href.iter().map(|&it| it.into()).collect();
        let base = View {
            text: CodeUnits::U16(&wide),
            offsets: &base.offsets,
        };
        let input = CodeUnits::U16(&utf16);
        let url = parse(input, Some(base), TrailingControls::Strip, domain_to_ascii);
        assert_eq!(
            url.map(|(href, _)| href),
            href.as_ref().map(|it| it.clone().into_bytes())
        );
    }
    href
}

#[track_caller]
fn check(cases: &[(&str, &str, &str)]) {
    for &(input, base, expected) in cases {
        let href = resolve(input, base);
        assert_eq!(
            href.as_deref().unwrap_or("invalid"),
            expected,
            "{input:?} against {base:?}"
        );
    }
}

#[test]
fn absolute_urls() {
    check(&[
        ("http://example.com", "", "http://example.com/"),
        (
            " \0HtTp:\\\\u:p@EXAMPLE.com:080\\a\\..\\b?q'#f` \n",
            "",
            "http://u:p@example.com/b?q%27#f%60",
        ),
        ("ht\ntp://a\tb/\rc", "", "http://ab/c"),
        ("http:///////a", "", "http://a/"),
        ("http://a?b", "", "http://a/?b"),
        ("http://u@@h/", "", "http://u%40@h/"),
        ("http://:@h/", "", "http://h/"),
        ("http://:p@h/", "", "http://:p@h/"),
        ("http://u:@h/", "", "http://u@h/"),
        ("http://h:65535/", "", "http://h:65535/"),
        ("http://h:/", "", "http://h/"),
        (
            "http://h/%7Eé 😀{}^|",
            "",
            "http://h/%7E%C3%A9%20%F0%9F%98%80%7B%7D%5E|",
        ),
        ("http://", "", "invalid"),
        ("http://:80", "", "invalid"),
        ("http://u@/", "", "invalid"),
        ("http://h:65536/", "", "invalid"),
        ("http://h:8a/", "", "invalid"),
        ("http://a b/", "", "invalid"),
        ("a", "", "invalid"),
        ("", "", "invalid"),
        ("1a:b", "", "invalid"),
    ]);
}

#[test]
fn schemes_that_are_not_special() {
    check(&[
        ("foo://", "", "foo://"),
        ("foo://H%41:80", "", "foo://H%41:80"),
        ("foo://h\\", "", "invalid"),
        ("foo://é/\\a", "", "foo://%C3%A9/\\a"),
        ("foo://u@h?q", "", "foo://u@h/?q"),
        ("foo://h?q", "", "foo://h?q"),
        ("foo:/a/..//b", "", "foo:/.//b"),
        ("foo:a b ?q'", "", "foo:a b%20?q'"),
        ("foo:a/../b", "", "foo:a/../b"),
        ("foo://𠀠/", "", "invalid"),
        ("data:text/plain,é", "", "data:text/plain,%C3%A9"),
    ]);
}

#[test]
fn relative_urls() {
    let base = "http://u:p@h:81/a/b?q#f";
    check(&[
        ("", base, "http://u:p@h:81/a/b?q"),
        ("c", base, "http://u:p@h:81/a/c"),
        ("/c", base, "http://u:p@h:81/c"),
        ("//c", base, "http://c/"),
        ("\\\\c", base, "http://c/"),
        ("?c", base, "http://u:p@h:81/a/b?c"),
        ("#c", base, "http://u:p@h:81/a/b?q#c"),
        ("../../..", base, "http://u:p@h:81/"),
        (".%2E/c", base, "http://u:p@h:81/c"),
        ("http:c", base, "http://u:p@h:81/a/c"),
        ("http:", base, "http://u:p@h:81/a/b?q"),
        ("https:c", base, "https://c/"),
        ("x", "foo:/.//a/b", "foo:/.//a/x"),
        ("..", "foo:/.//a/b", "foo:/.//"),
        ("x", "foo://h", "foo://h/x"),
        ("//c/d", "foo://h/a", "foo://c/d"),
        ("#x", "foo:a?q", "foo:a?q#x"),
        ("x", "foo:a", "invalid"),
        ("", "foo:a", "invalid"),
    ]);
}

#[test]
fn file_urls() {
    check(&[
        ("file:", "", "file:///"),
        ("file:a", "", "file:///a"),
        ("file:?q", "", "file:///?q"),
        ("file:#f", "", "file:///#f"),
        ("file://localhost/a", "", "file:///a"),
        ("file://LOCALHOST", "", "file:///"),
        ("file://h", "", "file://h/"),
        ("file://h:80/", "", "invalid"),
        ("file://C|", "", "file:///C:"),
        ("file://C|/../a", "", "file:///C:/a"),
        ("file:///c|/a/../..", "", "file:///c:/"),
        ("file:C|?q", "", "file:///C:?q"),
        ("a", "file:///C:/x/y", "file:///C:/x/a"),
        ("/a", "file:///C:/x/y", "file:///C:/a"),
        ("D|/a", "file:///C:/x/y", "file:///D:/a"),
        ("D|", "file://h/C:/x/y", "file://h/D:"),
        ("//h2/a", "file://h/C:/x", "file://h2/a"),
        ("?q", "file://h/a#f", "file://h/a?q"),
        ("/a", "file://h/b", "file://h/a"),
        ("", "file://h/a?q#f", "file://h/a?q"),
    ]);
}

#[test]
fn ipv4_hosts() {
    check(&[
        ("http://127.1/", "", "http://127.0.0.1/"),
        ("http://0x7F.0.0.0x1./", "", "http://127.0.0.1/"),
        ("http://0300.010.258/", "", "http://192.8.1.2/"),
        ("http://4294967295/", "", "http://255.255.255.255/"),
        ("http://%31.2.3.4:8/", "", "http://1.2.3.4:8/"),
        ("http://１２７.1/", "", "http://127.0.0.1/"),
        ("http://0x/", "", "http://0.0.0.0/"),
        ("http://1.2.3.4../", "", "http://1.2.3.4../"),
        ("http://1.2.3.4a/", "", "http://1.2.3.4a/"),
        ("foo://127.1/", "", "foo://127.1/"),
        ("http://4294967296/", "", "invalid"),
        ("http://256.1.1.1/", "", "invalid"),
        ("http://1.2.3.4.5/", "", "invalid"),
        ("http://a.09/", "", "invalid"),
        ("http://1..2/", "", "invalid"),
        ("http://42949672950x/", "", "invalid"),
    ]);
}

#[test]
fn ipv6_hosts() {
    check(&[
        ("http://[::]/", "", "http://[::]/"),
        (
            "http://[0:0:1:0:0:0:0:ABCD]:81/",
            "",
            "http://[0:0:1::abcd]:81/",
        ),
        ("http://[1:0:2:3:4:5:6:7]/", "", "http://[1:0:2:3:4:5:6:7]/"),
        ("http://[::ffff:1.2.3.4]/", "", "http://[::ffff:102:304]/"),
        ("foo://[1:\t2::0003]/", "", "foo://[1:2::3]/"),
        ("http://[1:2:3:4:5:6:7::]/", "", "http://[1:2:3:4:5:6:7:0]/"),
        ("http://[1::2:]/", "", "http://[1::2]/"),
        ("http://[::2:3:4:5:1.2.3.4]/", "", "invalid"),
        ("http://[1:2:3:4:5:6:7:8:9]/", "", "invalid"),
        ("http://[1:2:3:4:5:6:7:]/", "", "invalid"),
        ("http://[1::2::3]/", "", "invalid"),
        ("http://[:1::2]/", "", "invalid"),
        ("http://[::01.2.3.4]/", "", "invalid"),
        ("http://[::1.2.3]/", "", "invalid"),
        ("http://[::12345]/", "", "invalid"),
        ("http://[::1]a/", "", "invalid"),
        ("http://[::1/", "", "invalid"),
    ]);
}

#[test]
fn names_that_are_not_ascii() {
    check(&[
        (
            "http://bücher.example/",
            "",
            "http://xn--bcher-kva.example/",
        ),
        (
            "http://b%C3%BCcher.example:8/",
            "",
            "http://xn--bcher-kva.example:8/",
        ),
        ("http://a％41/", "", "invalid"),
        ("http://b%FCcher.example/", "", "invalid"),
        ("http://a\u{2fffe}/", "", "invalid"),
    ]);
    let lone_surrogate = [
        &"http://a".encode_utf16().collect::<Vec<_>>()[..],
        &[0xd800],
    ]
    .concat();
    let read = |input| Url::read(CodeUnits::U16(input), None, TrailingControls::Strip);
    assert!(read(&lone_surrogate).is_none());
    let in_path = [
        &"http://a/".encode_utf16().collect::<Vec<_>>()[..],
        &[0xdc00],
    ]
    .concat();
    assert_eq!(read(&in_path).unwrap().href(), "http://a/%EF%BF%BD");
}

#[test]
fn parts() {
    let url = Url::new("https://us%20er:pa:ss@example.com:8443/a/b%20c?q=1#f#g").unwrap();
    let view = url.view();
    let parts = [
        view.protocol(),
        view.username(),
        view.password(),
        view.host(),
        view.path(),
        view.query(),
        view.query_with_question_mark(),
        view.fragment(),
        view.fragment_with_number_sign(),
    ];
    let expected = [
        "https",
        "us%20er",
        "pa%3Ass",
        "example.com",
        "/a/b%20c",
        "q=1",
        "?q=1",
        "f#g",
        "#f#g",
    ];
    assert_eq!(parts.map(text), expected);
    assert_eq!(view.port(), Some(8443));
    assert_eq!(
        text(view.slice(0, view.path_start())),
        "https://us%20er:pa%3Ass@example.com:8443"
    );
    assert_eq!(decode_part(view.path()).unwrap(), b"/a/b c");
    assert_eq!(decode_part(CodeUnits::U8(b"/%ff")), None);

    let url = Url::new("foo:/.//p").unwrap();
    assert_eq!(text(url.view().path()), "//p");
    assert!(!url.view().has_fragment());
    assert!(Url::new("foo:a#").unwrap().view().has_fragment());
}

/// The URL that `change` makes of `href`, or `unchanged`.
#[track_caller]
fn after(href: &str, change: impl Fn(View<'_>) -> Option<Change>) -> String {
    let url = Url::new(href).unwrap();
    assert_eq!(url.href(), href);
    let Some(change) = change(url.view()) else {
        return "unchanged".to_owned();
    };
    let url = Url::read(change.text.units(), None, change.trailing);
    url.map_or("invalid".to_owned(), |url| url.href().to_owned())
}

fn latin1(text: &str) -> CodeUnits<'_> {
    assert!(text.is_ascii());
    CodeUnits::U8(text.as_bytes())
}

#[test]
fn setters_of_the_authority() {
    let host = |href, value| after(href, |url| url.with_host(latin1(value), domain_to_ascii));
    assert_eq!(host("http://u@h:81/p", "a.b/c"), "http://u@a.b:81/p");
    assert_eq!(host("http://h/", "a:1"), "unchanged");
    assert_eq!(host("http://h/", "a@b"), "unchanged");
    assert_eq!(host("http://h/", "a b"), "invalid");
    assert_eq!(host("foo:/p", "a"), "foo://a/p");
    assert_eq!(host("foo:/.//p", "a"), "foo://a//p");
    assert_eq!(host("foo:p", "a"), "unchanged");
    let name: Vec<u16> = "bücher.example".encode_utf16().collect();
    let idn = after("http://h/", |url| {
        url.with_host(CodeUnits::U16(&name), domain_to_ascii)
    });
    assert_eq!(idn, "http://xn--bcher-kva.example/");

    let both = |href, value| {
        after(href, |url| {
            url.with_host_and_port(latin1(value), domain_to_ascii)
        })
    };
    assert_eq!(both("http://h:1/p", "a:2x"), "http://a:2/p");
    assert_eq!(both("http://h:1/p", "a:80"), "http://a/p");
    assert_eq!(both("http://h:1/p", "a:99999"), "http://a/p");
    assert_eq!(both("http://h:1/p", "a:"), "http://a:1/p");
    assert_eq!(both("http://h:1/p", "[::1]"), "http://[::1]:1/p");
    assert_eq!(both("http://h:1/p", "[::1]:2"), "http://[::1]:2/p");
    assert_eq!(both("http://h:1/p", "a:b:2"), "unchanged");
    assert_eq!(both("http://h:1/p", ":2"), "unchanged");

    assert_eq!(
        after("http://h/p", |url| url.with_port(Some(8))),
        "http://h:8/p"
    );
    assert_eq!(
        after("http://h:8/p", |url| url.with_port(Some(80))),
        "http://h/p"
    );
    assert_eq!(
        after("http://h:8/p", |url| url.with_port(None)),
        "http://h/p"
    );
    assert_eq!(after("http://h/p", |url| url.with_port(None)), "unchanged");

    let user = |href, value| after(href, |url| url.with_username(latin1(value)));
    assert_eq!(user("http://h/", "a:@"), "http://a%3A%40@h/");
    assert_eq!(user("http://u:p@h/", "a"), "http://a:p@h/");
    assert_eq!(user("http://u:p@h/", ""), "http://:p@h/");
    assert_eq!(user("http://u@h/", ""), "http://h/");
    let password = |href, value| after(href, |url| url.with_password(latin1(value)));
    assert_eq!(password("http://h/", "a/"), "http://:a%2F@h/");
    assert_eq!(password("http://u:p@h/", "a"), "http://u:a@h/");
    assert_eq!(password("http://u:p@h/", ""), "http://u@h/");
    assert_eq!(password("http://:p@h/", ""), "http://h/");
    assert_eq!(
        after("http://u:p@h/", |url| url.without_credentials()),
        "http://h/"
    );
    assert_eq!(
        after("http://h/", |url| url.without_credentials()),
        "unchanged"
    );
}

#[test]
fn setters_of_the_other_parts() {
    let protocol = |href, value| after(href, |url| url.with_protocol(latin1(value)));
    assert_eq!(protocol("http://h:443/", "HTTPS:x"), "https://h/");
    assert_eq!(protocol("http://h/", "foo"), "unchanged");
    assert_eq!(protocol("http://h:1/", "file"), "unchanged");
    assert_eq!(protocol("file:///p", "http"), "unchanged");
    assert_eq!(protocol("http://h/", "1a"), "unchanged");

    let path = |href, value| after(href, |url| url.with_path(latin1(value)));
    assert_eq!(
        path("http://h/a?q#f", "b?c#d "),
        "http://h/b%3Fc%23d%20?q#f"
    );
    assert_eq!(path("http://h/a", ""), "http://h/");
    assert_eq!(path("foo://h/a", ""), "foo://h");
    assert_eq!(path("foo:/a", "//b"), "foo:/.//b");

    let query = |href, value: Option<&str>| after(href, |url| url.with_query(value.map(latin1)));
    assert_eq!(
        query("http://h/a?q#f", Some("a b ")),
        "http://h/a?a%20b%20#f"
    );
    assert_eq!(query("http://h/a?q", Some("?")), "http://h/a?");
    assert_eq!(query("http://h/a?q#f", None), "http://h/a#f");

    let fragment = |href, value| after(href, |url| url.with_fragment(latin1(value)));
    assert_eq!(fragment("http://h/a#f", "g h "), "http://h/a#g%20h%20");
}

#[test]
fn paths_of_files() {
    let url = |path: &str, is_windows| {
        String::from_utf8(file_url_of_path(latin1(path), is_windows)).unwrap()
    };
    assert_eq!(url("/a b\\c~[%]", false), "file:///a%20b%5Cc%7E%5B%25%5D");
    assert_eq!(url("a", false), "file:///a");
    assert_eq!(url(r"C:\a b", true), r"file:///C:\a%20b");
    assert_eq!(url(r"\\server\share", true), r"file://server\share");
    assert_eq!(
        file_url_of_path(CodeUnits::U8(b"/\xe9"), false),
        b"file:///%C3%A9"
    );

    let path = |href: &str| {
        let url = Url::new(href).unwrap();
        String::from_utf8(decode_windows_path(url.view().host(), url.view().path())).unwrap()
    };
    assert_eq!(path("file:///C:/a%20b/c"), r"C:\a b\c");
    assert_eq!(path("file://server/share/%2F"), r"\\server\share\/");
}

#[test]
fn dots_behind_dots() {
    let input = ["http://h/", &"a/../".repeat(1000), "b"].concat();
    assert_eq!(Url::new(&input).unwrap().href(), "http://h/b");
    let slice = slice_of(CodeUnits::U8(b"abc"), 2, 9);
    assert_eq!(text(slice), "");
}

#[test]
fn deviations_of_webkit_from_the_standard() {
    let base = Url::new("foo:a").unwrap();
    let url = Url::read(latin1("#x"), Some(&base), TrailingControls::Strip).unwrap();
    assert_eq!(url.href(), "foo:a#x");
    assert!(!url.offsets.has_opaque_path);
    assert!(Url::new("foo:a#x").unwrap().offsets.has_opaque_path);

    assert_eq!(text(Url::new("foo:/.foo").unwrap().view().path()), "foo");
    assert_eq!(text(Url::new("foo:/..a").unwrap().view().path()), ".a");
}
