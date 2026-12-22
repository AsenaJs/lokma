use super::*;

fn text(write: impl FnOnce(&mut [u8; BUFFER_LEN]) -> &[u8]) -> String {
    let mut buffer = [0u8; BUFFER_LEN];
    String::from_utf8(write(&mut buffer).to_vec()).unwrap()
}

#[test]
fn a_number_is_written_as_javascript_writes_it() {
    let cases: &[(f64, &str)] = &[
        (0.0, "0"),
        (-0.0, "0"),
        (1.0, "1"),
        (-1.5, "-1.5"),
        (100.0, "100"),
        (100000000000000000000.0, "100000000000000000000"),
        (1e21, "1e+21"),
        (1.5e300, "1.5e+300"),
        (0.000001, "0.000001"),
        (0.0000015, "0.0000015"),
        (1e-7, "1e-7"),
        (-1.25e-10, "-1.25e-10"),
        (5e-324, "5e-324"),
        (9007199254740992.0, "9007199254740992"),
        (1152921504606847000.0, "1152921504606847000"),
        (6.189700196426902e26, "6.189700196426902e+26"),
        (0.30000000000000004, "0.30000000000000004"),
        (123456.789, "123456.789"),
        (1125899906842624.0, "1125899906842624"),
        (f64::MAX, "1.7976931348623157e+308"),
        (f64::NAN, "NaN"),
        (f64::INFINITY, "Infinity"),
        (f64::NEG_INFINITY, "-Infinity"),
    ];
    for &(number, expected) in cases {
        assert_eq!(text(|b| to_string(b, number)), expected, "{number:e}");
    }
}

#[test]
fn to_fixed_rounds_the_exact_value_and_a_tie_upwards() {
    let cases: &[(f64, u32, &str)] = &[
        (0.0, 0, "0"),
        (-0.0, 2, "0.00"),
        (0.5, 0, "1"),
        (1.5, 0, "2"),
        (2.5, 0, "3"),
        (-2.5, 0, "-3"),
        (1.25, 1, "1.3"),
        (1.005, 2, "1.00"),
        (-1e-7, 2, "-0.00"),
        (9.995, 2, "9.99"),
        (9.5, 0, "10"),
        (99.999, 2, "100.00"),
        (0.000001234, 8, "0.00000123"),
        (123.456, 0, "123"),
        (100000000000000000000.0, 2, "100000000000000000000.00"),
        (1e21, 2, "1e+21"),
        (0.1, 20, "0.10000000000000000555"),
        (
            0.1,
            100,
            "0.1000000000000000055511151231257827021181583404541015625000000000000000000000000000000000000000000000",
        ),
        (0.04, 1, "0.0"),
        (0.05, 1, "0.1"),
        (
            5e-324,
            100,
            "0.0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
        ),
        (f64::NAN, 2, "NaN"),
        (f64::NEG_INFINITY, 2, "-Infinity"),
        (
            0.125,
            100,
            "0.1250000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000",
        ),
        (
            1234.5678,
            100,
            "1234.5678000000000338332029059529304504394531250000000000000000000000000000000000000000000000000000000000",
        ),
    ];
    for &(number, digits, expected) in cases {
        assert_eq!(
            text(|b| to_fixed(b, number, digits)),
            expected,
            "{number:e}"
        );
    }
}

#[test]
fn to_precision_counts_significant_digits() {
    let cases: &[(f64, u32, &str)] = &[
        (0.0, 1, "0"),
        (-0.0, 3, "0.00"),
        (2.5, 1, "3"),
        (-2.5, 1, "-3"),
        (1.25, 2, "1.3"),
        (9.95, 2, "9.9"),
        (99.5, 2, "1.0e+2"),
        (123456.0, 2, "1.2e+5"),
        (123456.0, 6, "123456"),
        (0.000001234, 2, "0.0000012"),
        (1.234e-7, 2, "1.2e-7"),
        (1e21, 1, "1e+21"),
        (5e-324, 3, "4.94e-324"),
        (f64::MAX, 5, "1.7977e+308"),
        (
            0.1,
            100,
            "0.1000000000000000055511151231257827021181583404541015625000000000000000000000000000000000000000000000",
        ),
        (f64::NAN, 3, "NaN"),
        (f64::INFINITY, 3, "Infinity"),
    ];
    for &(number, precision, expected) in cases {
        assert_eq!(
            text(|b| to_precision(b, number, precision)),
            expected,
            "{number:e}"
        );
    }
}

#[test]
fn to_exponential_with_and_without_a_number_of_digits() {
    let cases: &[(f64, u32, &str)] = &[
        (0.0, 0, "0e+0"),
        (-0.0, 2, "0.00e+0"),
        (2.5, 0, "3e+0"),
        (-1.25, 1, "-1.3e+0"),
        (9.95, 1, "9.9e+0"),
        (123456.0, 3, "1.235e+5"),
        (1e-7, 0, "1e-7"),
        (5e-324, 2, "4.94e-324"),
        (
            0.1,
            100,
            "1.0000000000000000555111512312578270211815834045410156250000000000000000000000000000000000000000000000e-1",
        ),
        (f64::NAN, 3, "NaN"),
    ];
    for &(number, digits, expected) in cases {
        assert_eq!(
            text(|b| to_exponential(b, number, Some(digits))),
            expected,
            "{number:e}"
        );
    }
    let shortest: &[(f64, &str)] = &[
        (0.0, "0e+0"),
        (-0.0, "0e+0"),
        (1.0, "1e+0"),
        (1.5, "1.5e+0"),
        (-100.0, "-1e+2"),
        (123456.0, "1.23456e+5"),
        (1e21, "1e+21"),
        (1e-7, "1e-7"),
        (5e-324, "5e-324"),
        (f64::MAX, "1.7976931348623157e+308"),
    ];
    for &(number, expected) in shortest {
        assert_eq!(
            text(|b| to_exponential(b, number, None)),
            expected,
            "{number:e}"
        );
    }
}

#[test]
fn the_shortest_digits_read_back_at_every_power_of_two() {
    for power in -1074..=1023 {
        let number = 2f64.powi(power.max(-1022)) * 2f64.powi((power + 1022).min(0));
        for number in [number, number.next_up(), number.next_down()] {
            let written = text(|b| to_string(b, number));
            assert_eq!(written.parse::<f64>().unwrap(), number, "{written}");
        }
    }
}

#[test]
fn a_prefix_is_read_up_to_where_the_number_ends() {
    let cases: &[(&[u8], Option<(f64, usize)>)] = &[
        (b"1.5", Some((1.5, 3))),
        (b"+1.5", Some((1.5, 4))),
        (b"-1.5x", Some((-1.5, 4))),
        (b".5", Some((0.5, 2))),
        (b"5.", Some((5.0, 2))),
        (b"+.5", Some((0.5, 3))),
        (b"1e", Some((1.0, 1))),
        (b"1e+", Some((1.0, 1))),
        (b"1e5", Some((100_000.0, 3))),
        (b"1.5.5", Some((1.5, 3))),
        (b"1_000", Some((1.0, 1))),
        (b"0x10", Some((0.0, 1))),
        (b"1E-400", Some((0.0, 6))),
        (b"1e999", Some((f64::INFINITY, 5))),
        (b"00012", Some((12.0, 5))),
        (b"", None),
        (b" 1", None),
        (b".", None),
        (b"+", None),
        (b"e5", None),
        (b"--1", None),
        (b"inf", None),
        (b"NaN", None),
        (b"Infinity", None),
    ];
    for &(input, expected) in cases {
        assert_eq!(parse_prefix(input), expected, "{input:?}");
    }
}
