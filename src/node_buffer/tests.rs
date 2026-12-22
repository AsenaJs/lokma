use super::*;

const UTF8: u8 = 0;
const UTF16LE: u8 = 2;
const LATIN1: u8 = 3;
const BASE64: u8 = 5;

fn decoded(parts: &Parts, input: &[u8]) -> Vec<Vec<u8>> {
    parts
        .iter()
        .map(|part| part.bytes(input).to_vec())
        .collect()
}

fn write(decoder: &mut StringDecoder, input: &[u8]) -> Vec<Vec<u8>> {
    decoded(&decoder.write(input), input)
}

fn end(decoder: &mut StringDecoder, input: &[u8]) -> Vec<Vec<u8>> {
    decoded(&decoder.end(input), input)
}

fn pieces(list: &[&[u8]]) -> Vec<Vec<u8>> {
    list.iter().map(|piece| piece.to_vec()).collect()
}

#[test]
fn utf8_character_split_over_every_byte() {
    let euro = "€".as_bytes();
    let mut decoder = StringDecoder::new(UTF8);
    assert_eq!(write(&mut decoder, &euro[..1]), pieces(&[]));
    assert_eq!((decoder.last_need, decoder.last_total), (2, 3));
    assert_eq!(write(&mut decoder, &euro[1..2]), pieces(&[]));
    assert_eq!((decoder.last_need, decoder.last_total), (1, 3));
    assert_eq!(write(&mut decoder, &euro[2..]), pieces(&[euro]));
    assert_eq!(decoder.last_need, 0);
}

#[test]
fn utf8_four_bytes_then_more_text() {
    let smile = "😀".as_bytes();
    let mut decoder = StringDecoder::new(UTF8);
    assert_eq!(
        write(&mut decoder, &[b'a', smile[0], smile[1]]),
        pieces(&[b"a"])
    );
    assert_eq!((decoder.last_need, decoder.last_total), (2, 4));
    assert_eq!(
        write(&mut decoder, &[smile[2], smile[3], b'b']),
        pieces(&[smile, b"b"])
    );
}

#[test]
fn utf8_broken_character_is_returned_before_the_new_one() {
    let mut decoder = StringDecoder::new(UTF8);
    assert_eq!(write(&mut decoder, &[0xCC]), pieces(&[]));
    assert_eq!(
        write(&mut decoder, &[0xCC, 0x8C]),
        pieces(&[&[0xCC], &[0xCC, 0x8C]])
    );
}

#[test]
fn utf8_invalid_continuation_while_still_short() {
    let mut decoder = StringDecoder::new(UTF8);
    assert_eq!(write(&mut decoder, &[0xF6, 0x90]), pieces(&[]));
    assert_eq!(write(&mut decoder, &[0xD0]), pieces(&[&[0xF6, 0x90]]));
    assert_eq!(decoder.last_need, 1);
    assert_eq!(end(&mut decoder, &[]), pieces(&[&[0xD0]]));
}

#[test]
fn utf8_end_returns_what_is_held_and_resets() {
    let mut decoder = StringDecoder::new(UTF8);
    assert_eq!(end(&mut decoder, &[0xE2, 0x82]), pieces(&[&[0xE2, 0x82]]));
    assert_eq!((decoder.last_need, decoder.last_total), (0, 0));
    assert_eq!(&decoder.last_char[..2], &[0xE2, 0x82]);
    assert_eq!(end(&mut decoder, &[]), pieces(&[]));
}

#[test]
fn utf8_two_byte_lead_with_two_continuations_holds_nothing() {
    let mut decoder = StringDecoder::new(UTF8);
    let input = [0xC3, 0xA9, 0x80];
    assert_eq!(write(&mut decoder, &input), pieces(&[&input]));
    assert_eq!(decoder.last_need, 0);
}

#[test]
fn utf16_odd_byte_and_surrogate_pair() {
    let smile: [u8; 4] = [0x3D, 0xD8, 0x00, 0xDE];
    let mut decoder = StringDecoder::new(UTF16LE);
    assert_eq!(write(&mut decoder, &smile[..1]), pieces(&[]));
    assert_eq!((decoder.last_need, decoder.last_total), (1, 2));
    assert_eq!(write(&mut decoder, &smile[1..3]), pieces(&[&smile[..2]]));
    assert_eq!((decoder.last_need, decoder.last_total), (1, 2));

    let mut decoder = StringDecoder::new(UTF16LE);
    assert_eq!(write(&mut decoder, &smile[..2]), pieces(&[]));
    assert_eq!((decoder.last_need, decoder.last_total), (2, 4));
    assert_eq!(write(&mut decoder, &smile[2..3]), pieces(&[]));
    assert_eq!(write(&mut decoder, &smile[3..]), pieces(&[&smile]));
}

#[test]
fn utf16_end_returns_the_lone_surrogate() {
    let mut decoder = StringDecoder::new(UTF16LE);
    assert_eq!(end(&mut decoder, &[0x3D, 0xD8]), pieces(&[&[0x3D, 0xD8]]));
}

#[test]
fn base64_holds_the_rest_of_three() {
    let mut decoder = StringDecoder::new(BASE64);
    assert_eq!(write(&mut decoder, b"abcd"), pieces(&[b"abc"]));
    assert_eq!((decoder.last_need, decoder.last_total), (2, 3));
    assert_eq!(write(&mut decoder, b"e"), pieces(&[]));
    assert_eq!(decoder.last_need, 1);
    assert_eq!(write(&mut decoder, b"fg"), pieces(&[b"def"]));
    assert_eq!(end(&mut decoder, &[]), pieces(&[b"g"]));
}

#[test]
fn other_encodings_hold_nothing() {
    let mut decoder = StringDecoder::new(LATIN1);
    assert_eq!(write(&mut decoder, &[0xE2]), pieces(&[&[0xE2]]));
    assert_eq!(end(&mut decoder, &[]), pieces(&[]));
}

#[test]
fn every_split_of_every_input_keeps_all_utf8_bytes() {
    let input = "a€😀é".as_bytes();
    for first in 0..=input.len() {
        for second in first..=input.len() {
            let mut decoder = StringDecoder::new(UTF8);
            let mut out = write(&mut decoder, &input[..first]).concat();
            out.extend(write(&mut decoder, &input[first..second]).concat());
            out.extend(end(&mut decoder, &input[second..]).concat());
            assert_eq!(out, input, "split at {first} and {second}");
        }
    }
}

#[test]
fn numbers_become_int32_like_in_javascript() {
    assert_eq!(to_int32(f64::NAN), 0);
    assert_eq!(to_int32(f64::INFINITY), 0);
    assert_eq!(to_int32(-1.9), -1);
    assert_eq!(to_int32(4_294_967_297.0), 1);
    assert_eq!(to_int32(2_147_483_648.0), i32::MIN);
    assert_eq!(to_uint32(-1.0), u32::MAX);
}

#[test]
fn integers_of_every_width_round_trip() {
    for width in 1..=6 {
        for signed in [false, true] {
            let (min, max) = int_range(width, signed);
            for value in [min, max, 0.0, max - 1.0, min + 1.0] {
                for little_endian in [false, true] {
                    let mut bytes = vec![0u8; width];
                    write_int(&mut bytes, value, little_endian);
                    assert_eq!(read_int(&bytes, little_endian, signed), value);
                }
            }
            assert!(!is_in_int_range(max + 1.0, width, signed));
            assert!(!is_in_int_range(min - 1.0, width, signed));
            assert!(is_in_int_range(f64::NAN, width, signed));
        }
    }
}

#[test]
fn byte_order_of_three_and_six_bytes() {
    let mut bytes = [0u8; 3];
    write_int(&mut bytes, f64::from(0x123456), false);
    assert_eq!(bytes, [0x12, 0x34, 0x56]);
    let mut bytes = [0u8; 6];
    write_int(&mut bytes, 0x1234567890abu64 as f64, true);
    assert_eq!(bytes, [0xab, 0x90, 0x78, 0x56, 0x34, 0x12]);
}

#[test]
fn slice_offsets() {
    assert_eq!(adjust_slice_offset(-1.0, 4), 3);
    assert_eq!(adjust_slice_offset(-9.0, 4), 0);
    assert_eq!(adjust_slice_offset(9.0, 4), 4);
    assert_eq!(adjust_slice_offset(1.9, 4), 1);
    assert_eq!(adjust_slice_offset(-0.5, 4), 0);
    assert_eq!(adjust_slice_offset(f64::NAN, 4), 0);
    assert_eq!(adjust_slice_offset(f64::NEG_INFINITY, 4), 0);
    assert_eq!(adjust_slice_offset(f64::INFINITY, 4), 4);
}

#[test]
fn copy_offsets() {
    assert_eq!(copy_offset(1e308, true), 1e308);
    assert_eq!(copy_offset(1e308, false), 0.0);
    assert_eq!(copy_offset(-0.5, true), -1.0);
    assert_eq!(copy_offset(1.5, true), 1.0);
    assert_eq!(copy_offset(f64::NAN, true), 0.0);
    assert_eq!(copy_offset(f64::INFINITY, true), 0.0);
}

#[test]
fn search_ranges() {
    let inf = f64::INFINITY;
    assert_eq!(
        search_range(10, 0.0, inf, 0, true, false),
        SearchRange::Done(0)
    );
    assert_eq!(
        search_range(10, 20.0, inf, 0, true, false),
        SearchRange::Done(10)
    );
    assert_eq!(
        search_range(10, 20.0, inf, 1, true, false),
        SearchRange::Done(-1)
    );
    assert_eq!(
        search_range(0, 0.0, inf, 1, true, false),
        SearchRange::Done(-1)
    );
    assert_eq!(
        search_range(10, -20.0, inf, 1, false, false),
        SearchRange::Done(-1)
    );
    assert_eq!(
        search_range(10, -3.0, inf, 1, true, false),
        SearchRange::Search { offset: 7, end: 10 }
    );
    assert_eq!(
        search_range(10, 20.0, inf, 2, false, false),
        SearchRange::Search { offset: 9, end: 10 }
    );
    assert_eq!(
        search_range(10, 8.0, 5.0, 2, false, false),
        SearchRange::Search { offset: 4, end: 5 }
    );
    assert_eq!(
        search_range(10, 8.0, 0.0, 2, false, false),
        SearchRange::Done(-1)
    );
    assert_eq!(
        search_range(10, 0.0, 3.0, 4, true, false),
        SearchRange::Done(-1)
    );
}

#[test]
fn search_windows() {
    assert_eq!(search_window(2, 10, 3, true, 1), Some(2..10));
    assert_eq!(search_window(8, 10, 3, true, 1), None);
    assert_eq!(search_window(2, 10, 3, false, 1), Some(0..5));
    assert_eq!(search_window(9, 10, 3, false, 1), Some(0..10));
    assert_eq!(search_window(0, 1, 1, false, 1), Some(0..1));
    assert_eq!(search_window(3, 10, 4, true, 2), Some(1..5));
    assert_eq!(search_window(9, 10, 4, false, 2), Some(0..5));
    assert_eq!(search_window(0, 10, 1, true, 2), None);
}

#[test]
fn repeated_prefix() {
    let mut bytes = *b"abc.......";
    repeat_prefix(&mut bytes, 3);
    assert_eq!(&bytes, b"abcabcabca");
    let mut bytes = *b"ab";
    repeat_prefix(&mut bytes, 5);
    assert_eq!(&bytes, b"ab");
    let mut bytes = *b"ab";
    repeat_prefix(&mut bytes, 0);
    assert_eq!(&bytes, b"ab");
}

#[test]
fn inspect_prefix() {
    assert_eq!(inspect_bytes(b"", 50.0), b"<Buffer");
    assert_eq!(inspect_bytes(b"\x00\xff", 50.0), b"<Buffer 00 ff");
    assert_eq!(inspect_bytes(b"abc", 1.0), b"<Buffer 61 ... 2 more bytes");
    assert_eq!(inspect_bytes(b"ab", 1.0), b"<Buffer 61 ... 1 more byte");
    assert_eq!(inspect_bytes(b"ab", 0.0), b"<Buffer ... 2 more bytes");
    assert_eq!(inspect_bytes(b"ab", f64::INFINITY), b"<Buffer 61 62");
}
