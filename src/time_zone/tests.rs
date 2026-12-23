use super::*;

/// A zone file with both blocks. Its first block is empty but for one kind, as newer files are.
fn file(changes: &[(i64, u8)], offsets: &[i32], rule: &str) -> Vec<u8> {
    let block = |changes: &[(i64, u8)], offsets: &[i32]| {
        let mut bytes = b"TZif2".to_vec();
        bytes.extend([0; 15]);
        for count in [0, 0, 0, changes.len(), offsets.len(), 4] {
            bytes.extend((count as u32).to_be_bytes());
        }
        bytes.extend(changes.iter().flat_map(|(time, _)| time.to_be_bytes()));
        bytes.extend(changes.iter().map(|&(_, kind)| kind));
        for offset in offsets {
            bytes.extend(offset.to_be_bytes());
            bytes.extend([0, 0]);
        }
        bytes.extend(b"XYZ\0");
        bytes
    };
    let mut bytes = block(&[], &[0]);
    bytes.extend(block(changes, offsets));
    bytes.extend(format!("\n{rule}\n").as_bytes());
    bytes
}

fn at(year: i64, month: i64, day: i64, hour: i64) -> i64 {
    Date { year, month, day }.days() * DAY + hour * 3600
}

fn ruled(rule: &str) -> Zone {
    Zone::parse(&file(&[], &[0], rule)).unwrap()
}

#[test]
fn dates_go_both_ways() {
    assert_eq!(
        Date::of_day(0),
        Date {
            year: 1970,
            month: 1,
            day: 1
        }
    );
    assert_eq!(
        Date {
            year: 2000,
            month: 2,
            day: 29
        }
        .days(),
        11_016
    );
    for days in (-1_000_000..1_000_000).step_by(37) {
        assert_eq!(Date::of_day(days).days(), days);
    }
    assert_eq!(weekday_of_day(0), 4);
    assert_eq!(weekday_of_day(-5), 6);
    assert_eq!(
        Date {
            year: 2026,
            month: 13,
            day: 32
        }
        .days(),
        Date {
            year: 2027,
            month: 2,
            day: 1
        }
        .days()
    );
}

#[test]
fn changes_then_the_rule() {
    let zone = Zone::parse(&file(
        &[(100, 1), (200, 2), (300, 1)],
        &[-60, 3600, 7200],
        "EST5",
    ))
    .unwrap();
    let offsets = [i64::MIN, 99, 100, 199, 200, 299].map(|time| zone.offset_at(time));
    assert_eq!(offsets, [-60, -60, 3600, 3600, 7200, 7200]);
    assert_eq!(
        [300, i64::MAX].map(|time| zone.offset_at(time)),
        [-5 * 3600; 2]
    );
    let zone = Zone::parse(&file(&[(100, 1)], &[0, 3600], "")).unwrap();
    assert_eq!(zone.offset_at(1 << 40), 3600);
    assert_eq!(Zone::UTC.offset_at(5), 0);
}

#[test]
fn rules_of_the_north_and_the_south() {
    let new_york = ruled("EST5EDT,M3.2.0,M11.1.0");
    assert_eq!(new_york.offset_at(at(2026, 3, 8, 7) - 1), -5 * 3600);
    assert_eq!(new_york.offset_at(at(2026, 3, 8, 7)), -4 * 3600);
    assert_eq!(new_york.offset_at(at(2026, 11, 1, 6) - 1), -4 * 3600);
    assert_eq!(new_york.offset_at(at(2026, 11, 1, 6)), -5 * 3600);
    let sydney = ruled("AEST-10AEDT,M10.1.0,M4.1.0/3");
    assert_eq!(sydney.offset_at(at(2026, 1, 1, 0)), 11 * 3600);
    assert_eq!(sydney.offset_at(at(2026, 7, 1, 0)), 10 * 3600);
    assert_eq!(sydney.offset_at(at(2026, 4, 4, 16) - 1), 11 * 3600);
    assert_eq!(sydney.offset_at(at(2026, 4, 4, 16)), 10 * 3600);
}

#[test]
fn summer_time_is_known() {
    let north = ruled("CET-1CEST,M3.5.0,M10.5.0/3");
    assert!(!north.is_summer_at(at(2024, 1, 5, 0)));
    assert!(north.is_summer_at(at(2024, 7, 5, 0)));
    let negative = ruled("IST-1GMT0,M10.5.0,M3.5.0/1");
    assert!(negative.is_summer_at(at(2024, 1, 5, 0)));
    assert!(!negative.is_summer_at(at(2024, 7, 5, 0)));
    assert!(!ruled("JST-9").is_summer_at(at(2024, 7, 5, 0)));
    assert!(!Zone::UTC.is_summer_at(0));
}

#[test]
fn type_0_says_if_the_time_before_the_changes_is_summer_time() {
    for changes in [&[][..], &[(100, 1)]] {
        let mut bytes = file(changes, &[3600, 0], "");
        let records_of_second_block = 54 + 44 + changes.len() * 9;
        bytes[records_of_second_block + 4] = 1;
        let zone = Zone::parse(&bytes).unwrap();
        assert_eq!(zone.offset_at(99), 3600);
        assert!(zone.is_summer_at(99));
        assert_eq!(zone.is_summer_at(100), changes.is_empty());
    }
}

#[test]
fn zones_of_a_rule_alone() {
    let january = at(2024, 1, 5, 0);
    let july = at(2024, 7, 5, 0);
    let found = |rule: &str| {
        let zone = Zone::of_rule(rule.as_bytes()).unwrap();
        [january, july].map(|time| (zone.offset_at(time), zone.is_summer_at(time)))
    };
    assert_eq!(found("UTC-3"), [(3 * 3600, false); 2]);
    assert_eq!(found("<+03>-3"), [(3 * 3600, false); 2]);
    assert_eq!(found("CET-1CEST"), [(3600, false), (7200, true)]);
    assert_eq!(
        found("EST5EDT,M3.2.0,M11.1.0"),
        [(-5 * 3600, false), (-4 * 3600, true)]
    );
    assert_eq!(Zone::of_rule(b"UTC0"), Some(Zone::UTC));
    for rule in ["Nope", "", "Europe/Nope", "CET-1CEST,M3.5.0"] {
        assert_eq!(Zone::of_rule(rule.as_bytes()), None, "{rule}");
    }
}

#[test]
fn unusual_rules() {
    let nuuk = ruled("<-02>2<-01>,M3.5.0/-1,M10.5.0/0");
    assert_eq!(nuuk.offset_at(at(2026, 3, 29, 1) - 1), -2 * 3600);
    assert_eq!(nuuk.offset_at(at(2026, 3, 29, 1)), -3600);
    let dublin = ruled("IST-1GMT0,M10.5.0,M3.5.0/1");
    assert_eq!(dublin.offset_at(at(2026, 1, 1, 0)), 0);
    assert_eq!(dublin.offset_at(at(2026, 7, 1, 0)), 3600);
    let always_summer = ruled("XXX3EDT4,0/0,J365/23");
    assert_eq!(always_summer.offset_at(at(2026, 1, 1, 12)), -4 * 3600);
    assert_eq!(always_summer.offset_at(at(2027, 1, 1, 3)), -4 * 3600);
    let julian = ruled("AAA0BBB,J60,300/2:30:15");
    assert_eq!(julian.offset_at(at(2024, 3, 1, 2)), 3600);
    assert_eq!(julian.offset_at(at(2024, 3, 1, 2) - 1), 0);
    assert_eq!(julian.offset_at(at(2024, 10, 27, 1) + 30 * 60 + 14), 3600);
    assert_eq!(julian.offset_at(at(2024, 10, 27, 1) + 30 * 60 + 15), 0);
    assert_eq!(ruled("<+0545>-5:45").offset_at(0), 5 * 3600 + 45 * 60);
}

#[test]
fn local_times_that_come_twice_or_never() {
    let paris = ruled("CET-1CEST,M3.5.0,M10.5.0/3");
    assert_eq!(paris.time_of_local(at(2026, 7, 1, 12)), at(2026, 7, 1, 10));
    let skipped = at(2026, 3, 29, 2) + 30 * 60;
    assert_eq!(paris.time_of_local(skipped), at(2026, 3, 29, 1) + 30 * 60);
    let twice = at(2026, 10, 25, 2) + 30 * 60;
    assert_eq!(paris.time_of_local(twice), at(2026, 10, 25, 0) + 30 * 60);
    assert_eq!(
        paris.time_of_local(at(2026, 10, 25, 3)),
        at(2026, 10, 25, 2)
    );
    assert_eq!(paris.time_of_local(at(2026, 3, 29, 3)), at(2026, 3, 29, 1));
}

#[test]
fn files_that_are_none() {
    let whole = file(&[(100, 1)], &[0, 3600], "CET-1CEST,M3.5.0,M10.5.0/3");
    assert!(Zone::parse(&whole).is_some());
    for length in 0..whole.len() {
        assert_eq!(Zone::parse(&whole[..length]), None, "{length}");
    }
    assert_eq!(Zone::parse(&file(&[(100, 9)], &[0], "UTC0")), None);
    assert_eq!(
        Zone::parse(&file(&[(200, 0), (100, 0)], &[0], "UTC0")),
        None
    );
    assert_eq!(Zone::parse(&file(&[], &[], "UTC0")), None);
    for rule in [
        "U0",
        "UTC",
        "UTC0X",
        "CET-1CEST",
        "CET-1CEST,M3.5.0",
        "CET-1CEST,M13.5.0,M10.5.0",
        "<X",
        "UTC1234",
        "CET-1CEST,M3.5.0,M10.5.0/3!",
    ] {
        assert_eq!(Zone::parse(&file(&[], &[0], rule)), None, "{rule}");
    }
    let mut huge = whole.clone();
    huge[32..36].fill(0xff);
    assert_eq!(Zone::parse(&huge), None);
}

#[test]
fn names() {
    for name in [
        "UTC",
        "Europe/Istanbul",
        "America/Argentina/Buenos_Aires",
        "Etc/GMT+5",
        "GMT-0",
    ] {
        assert!(is_name(name.as_bytes()), "{name}");
    }
    for name in [
        "",
        "/",
        "/etc/localtime",
        "Europe/",
        "a//b",
        "../passwd",
        "Europe/..",
        "a.b",
        ":Europe/Paris",
        "Europe/Istanbul ",
        "a\0b",
        "é",
    ] {
        assert!(!is_name(name.as_bytes()), "{name}");
    }
}

#[test]
fn changes_of_a_rule_are_found_in_both_directions() {
    let zone = ruled("CET-1CEST,M3.5.0,M10.5.0/3");
    let spring = at(2024, 3, 31, 1);
    let autumn = at(2024, 10, 27, 1);
    assert_eq!(zone.change_after(at(2024, 1, 1, 0)), Some(spring));
    assert_eq!(zone.change_after(spring), Some(autumn));
    assert_eq!(zone.change_after(spring - 1), Some(spring));
    assert_eq!(zone.change_before(autumn), Some(spring));
    assert_eq!(zone.change_before(spring + 1), Some(spring));
    assert_eq!(zone.change_before(spring), Some(at(2023, 10, 29, 1)));
    assert_eq!(Zone::UTC.change_after(0), None);
    assert_eq!(Zone::UTC.change_before(0), None);
}

#[test]
fn a_change_of_name_alone_is_no_change() {
    let zone = Zone::parse(&file(&[(1000, 1), (2000, 0)], &[3600, 3600], "XYZ-1")).unwrap();
    assert_eq!(zone.change_after(0), None);
    assert_eq!(zone.change_before(5000), None);
}

#[test]
fn a_local_time_can_be_shown_twice_or_never() {
    let zone = ruled("CET-1CEST,M3.5.0,M10.5.0/3");
    assert_eq!(zone.offsets_of_local(at(2024, 6, 1, 0)), [Some(7200), None]);
    assert_eq!(zone.offsets_of_local(at(2024, 3, 31, 2) + 1800), [None, None]);
    assert_eq!(
        zone.offsets_of_local(at(2024, 10, 27, 2) + 1800),
        [Some(7200), Some(3600)]
    );
}

#[test]
fn changes_closer_together_than_two_days() {
    let zone = Zone::parse(&file(&[(0, 1), (7200, 0)], &[0, 3600], "")).unwrap();
    assert_eq!(zone.offsets_of_local(8000), [Some(3600), Some(0)]);
    assert_eq!(zone.offsets_of_local(1000), [None, None]);
    assert_eq!(zone.gap_of_local(1000), Some((0, 0, 3600)));
    assert_eq!(zone.gap_of_local(8000), None);
    assert_eq!(zone.offsets_of_local(-1), [Some(0), None]);
    assert_eq!(zone.offsets_of_local(3600), [Some(3600), None]);
    assert_eq!(zone.offsets_of_local(10800), [Some(0), None]);
}
