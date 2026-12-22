use super::*;

#[inline(never)]
fn address_of_a_local() -> usize {
    let local = 0u8;
    core::ptr::from_ref(core::hint::black_box(&local)).addr()
}

#[test]
fn a_thread_has_no_end_until_it_is_asked_for() {
    std::thread::spawn(|| {
        assert_eq!(end(), 0);
        initialize();
        assert_ne!(end(), 0);
    })
    .join()
    .unwrap();
}

#[test]
fn the_end_is_below_the_caller_by_about_the_size_of_the_stack() {
    for size in [256 * 1024, 2 * 1024 * 1024, 16 * 1024 * 1024] {
        std::thread::Builder::new()
            .stack_size(size)
            .spawn(move || {
                initialize();
                let left = address_of_a_local() - end();
                assert!(left < size + 64 * 1024, "{left} of {size}");
                assert!(left > size / 2, "{left} of {size}");
            })
            .unwrap()
            .join()
            .unwrap();
    }
}

#[inline(never)]
fn descend(remaining_wanted: usize) -> usize {
    let page = core::hint::black_box([1u8; 4096]);
    if address_of_a_local() - end() <= remaining_wanted {
        return usize::from(page[0]);
    }
    descend(remaining_wanted) + usize::from(page[4095])
}

#[test]
fn the_whole_stack_down_to_the_end_can_be_used() {
    std::thread::Builder::new()
        .stack_size(1024 * 1024)
        .spawn(|| {
            initialize();
            assert!(descend(64 * 1024) > 1);
        })
        .unwrap()
        .join()
        .unwrap();
}

#[test]
fn a_limit_replaces_the_end_until_the_thread_is_over() {
    std::thread::spawn(|| {
        limit_to(100_000);
        let left = address_of_a_local().abs_diff(end());
        assert!((90_000..=110_000).contains(&left), "{left}");
        initialize();
        assert_eq!(address_of_a_local().abs_diff(end()), left);
    })
    .join()
    .unwrap();
}

#[test]
fn the_c_side_sees_the_same_end() {
    std::thread::spawn(|| {
        Bun__StackCheck__initialize();
        assert_ne!(end(), 0);
        assert_eq!(Bun__StackCheck__getMaxStack().addr(), end());
    })
    .join()
    .unwrap();
}
