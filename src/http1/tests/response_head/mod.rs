use core::mem::MaybeUninit;

use bun_core::vec::BorrowedBuf;
use bun_http1::{AutoFields, BodyFraming, DateLine, ResponseHead};

use super::show;

const AT: u64 = 784_111_777;

struct Written {
    text: String,
    framing: Option<BodyFraming>,
    has_content_length: bool,
    has_transfer_encoding: bool,
}

#[track_caller]
fn write(status: &str, texts: &[&[u8]], auto: AutoFields, seconds: u32) -> Written {
    let date = DateLine::new(AT);
    let texts = texts.iter().copied();
    let mut head = ResponseHead::new(status.as_bytes(), texts, auto, seconds, &date);
    let mut room = vec![MaybeUninit::<u8>::uninit(); head.len()];
    let mut out = BorrowedBuf::from(&mut room[..]);
    head.write_to(out.unfilled());
    assert_eq!(out.len(), head.len());
    Written {
        text: show(out.filled()),
        framing: head.framing(),
        has_content_length: head.has_content_length(),
        has_transfer_encoding: head.has_transfer_encoding(),
    }
}

#[test]
fn status_line_and_fields() {
    let none = AutoFields::empty();
    assert_eq!(write("200 OK", &[], none, 0).text, r"HTTP/1.1 200 OK\r\n");
    let fields: &[&[u8]] = &[
        b"Set-Cookie",
        b"a=1",
        b"Set-Cookie",
        b"b=2",
        b"X-Name",
        b"caf\xe9",
    ];
    assert_eq!(
        write("404 Not Found", fields, none, 0).text,
        r"HTTP/1.1 404 Not Found\r\nSet-Cookie: a=1\r\nSet-Cookie: b=2\r\nX-Name: caf\xe9\r\n"
    );
    assert_eq!(
        write("200 OK", &[b"A", b"", b"", b"b"], none, 0).text,
        r"HTTP/1.1 200 OK\r\nA: \r\n: b\r\n"
    );
}

#[test]
fn a_name_without_a_value_is_left_out() {
    let head = write("200 OK", &[b"A", b"1", b"B"], AutoFields::empty(), 0);
    assert_eq!(head.text, r"HTTP/1.1 200 OK\r\nA: 1\r\n");
}

#[test]
fn automatic_fields_follow_in_the_order_of_node() {
    let all = AutoFields::DATE
        | AutoFields::KEEP_ALIVE
        | AutoFields::KEEP_ALIVE_TIMEOUT
        | AutoFields::CHUNKED;
    assert_eq!(
        write("200 OK", &[b"A", b"1"], all, 5).text,
        r"HTTP/1.1 200 OK\r\nA: 1\r\nDate: Sun, 06 Nov 1994 08:49:37 GMT\r\nConnection: keep-alive\r\nKeep-Alive: timeout=5\r\nTransfer-Encoding: chunked\r\n"
    );
    assert_eq!(
        write("200 OK", &[], AutoFields::KEEP_ALIVE, 5).text,
        r"HTTP/1.1 200 OK\r\nConnection: keep-alive\r\n"
    );
    assert_eq!(
        write(
            "200 OK",
            &[],
            AutoFields::CLOSE | AutoFields::KEEP_ALIVE_TIMEOUT,
            5
        )
        .text,
        r"HTTP/1.1 200 OK\r\nConnection: close\r\n"
    );
    assert_eq!(
        write("200 OK", &[], AutoFields::KEEP_ALIVE_TIMEOUT, 5).text,
        r"HTTP/1.1 200 OK\r\n"
    );
    assert_eq!(
        write(
            "200 OK",
            &[],
            AutoFields::KEEP_ALIVE | AutoFields::KEEP_ALIVE_TIMEOUT,
            u32::MAX
        )
        .text,
        r"HTTP/1.1 200 OK\r\nConnection: keep-alive\r\nKeep-Alive: timeout=4294967295\r\n"
    );
}

#[test]
fn framing() {
    let none = AutoFields::empty();
    for (status, auto, expected) in [
        ("200 OK", none, None),
        ("100 Continue", none, Some(BodyFraming::NoBody)),
        ("101", none, Some(BodyFraming::NoBody)),
        ("204 No Content", none, Some(BodyFraming::NoBody)),
        ("204", none, Some(BodyFraming::NoBody)),
        ("304 Not Modified", none, None),
        ("2040 HM", none, None),
        ("1000", none, None),
        ("20", none, None),
        (
            "204 No Content",
            AutoFields::CHUNKED_BODY,
            Some(BodyFraming::Chunked),
        ),
        (
            "200 OK",
            AutoFields::BODY_UNTIL_CLOSE,
            Some(BodyFraming::UntilClose),
        ),
        ("200 OK", AutoFields::NO_BODY, Some(BodyFraming::NoBody)),
    ] {
        assert_eq!(write(status, &[], auto, 0).framing, expected, "{status}");
    }
}

#[test]
fn fields_that_frame_the_body() {
    let of = |name: &[u8]| {
        let head = write("200 OK", &[b"A", b"1", name, b"3"], AutoFields::empty(), 0);
        (head.has_content_length, head.has_transfer_encoding)
    };
    assert_eq!(of(b"Content-Length"), (true, false));
    assert_eq!(of(b"CONTENT-LENGTH"), (true, false));
    assert_eq!(of(b"transfer-encoding"), (false, true));
    assert_eq!(of(b"Content-Lengths"), (false, false));
    assert_eq!(of(b"Content_Length"), (false, false));
    let value = write("200 OK", &[b"A", b"Content-Length"], AutoFields::empty(), 0);
    assert!(!value.has_content_length);
    let chunked = write("200 OK", &[], AutoFields::CHUNKED, 0);
    assert!(!chunked.has_transfer_encoding);
}

#[test]
fn a_head_of_its_own() {
    let date = DateLine::new(AT);
    let all = AutoFields::DATE
        | AutoFields::KEEP_ALIVE
        | AutoFields::KEEP_ALIVE_TIMEOUT
        | AutoFields::CHUNKED;
    let fields: &[&[u8]] = &[b"Set-Cookie", b"a=1", b"X-Name", b"caf\xe9"];
    for (texts, auto) in [(fields, all), (&[], AutoFields::empty())] {
        let texts = texts.iter().copied();
        let mut head = ResponseHead::new(b"200 OK", texts, auto, 5, &date);
        let mut room = vec![MaybeUninit::<u8>::uninit(); head.len()];
        let mut out = BorrowedBuf::from(&mut room[..]);
        head.write_to(out.unfilled());
        assert_eq!(show(&head.to_vec()), show(out.filled()));
    }
}

#[test]
fn date_line() {
    let text = |second| write_date(&DateLine::new(second));
    assert_eq!(text(AT), r"Date: Sun, 06 Nov 1994 08:49:37 GMT\r\n");
    assert_eq!(text(0), r"Date: Thu, 01 Jan 1970 00:00:00 GMT\r\n");
    assert_eq!(
        text(951_782_400),
        r"Date: Tue, 29 Feb 2000 00:00:00 GMT\r\n"
    );
    assert_eq!(DateLine::new(AT).second(), AT);
}

fn write_date(date: &DateLine) -> String {
    let mut head = ResponseHead::new(b"200", core::iter::empty(), AutoFields::DATE, 0, date);
    let mut room = vec![MaybeUninit::<u8>::uninit(); head.len()];
    let mut out = BorrowedBuf::from(&mut room[..]);
    head.write_to(out.unfilled());
    show(out.filled()).replace(r"HTTP/1.1 200\r\n", "")
}
