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

/// The most that a thread can have which asked for `size`: glibc gives it the stack of an ended
/// thread if that is at most four times as large.
fn at_most(size: usize) -> usize {
    4 * size + 64 * 1024
}

#[test]
fn the_end_is_below_the_caller_by_about_the_size_of_the_stack() {
    for size in [256 * 1024, 2 * 1024 * 1024, 16 * 1024 * 1024] {
        std::thread::Builder::new()
            .stack_size(size)
            .spawn(move || {
                initialize();
                let left = address_of_a_local() - end();
                assert!(left < at_most(size), "{left} of {size}");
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

#[cfg(target_os = "linux")]
#[test]
fn the_process_stack_is_found_in_the_maps_of_proc() {
    let maps: &[u8] = b"00400000-00452000 r-xp 00000000 08:02 173521 /usr/bin/a [stack] program\n\
        7f0000000000-7f0000021000 rw-p 00000000 00:00 0 \n\
        7f1000000000-7f1000001000 r--s 00000000 08:02 173522 /tmp/a [stack]\n\
        7ffd2c000000-7ffd2c021000 rw-p 00000000 00:00 0                          [stack]\n\
        7ffd2c1fe000-7ffd2c200000 r-xp 00000000 00:00 0                          [vdso]\n";
    let stack = process_stack(maps).unwrap();
    assert_eq!(stack.mapped, 0x7ffd_2c00_0000..0x7ffd_2c02_1000);
    assert_eq!(stack.below, 0x7f10_0000_1000);

    assert!(
        process_stack(&b"00400000-00452000 r-xp 00000000 08:02 173521 /usr/bin/a\n"[..]).is_none()
    );
    assert!(process_stack(&b""[..]).is_none());
    assert!(process_stack(&b"not a mapping\n"[..]).is_none());
}

#[cfg(target_os = "linux")]
#[test]
fn a_stack_that_the_program_made_ends_where_its_memory_begins() {
    extern "C" fn run(found: *mut core::ffi::c_void) -> *mut core::ffi::c_void {
        initialize();
        unsafe { *found.cast::<usize>() = end() };
        core::ptr::null_mut()
    }

    const SIZE: usize = 1024 * 1024;
    let mut found = 0usize;
    unsafe {
        let memory = libc::mmap(
            core::ptr::null_mut(),
            SIZE,
            libc::PROT_READ | libc::PROT_WRITE,
            libc::MAP_PRIVATE | libc::MAP_ANONYMOUS,
            -1,
            0,
        );
        assert_ne!(memory, libc::MAP_FAILED);
        let mut attr = core::mem::zeroed();
        assert_eq!(libc::pthread_attr_init(&raw mut attr), 0);
        assert_eq!(libc::pthread_attr_setstack(&raw mut attr, memory, SIZE), 0);
        let mut thread = core::mem::zeroed();
        let argument = (&raw mut found).cast();
        assert_eq!(
            libc::pthread_create(&raw mut thread, &raw const attr, run, argument),
            0
        );
        assert_eq!(libc::pthread_join(thread, core::ptr::null_mut()), 0);
        libc::pthread_attr_destroy(&raw mut attr);
        assert_eq!(found, memory.addr());
        libc::munmap(memory, SIZE);
    }
}

#[cfg(target_os = "linux")]
#[test]
fn a_guard_as_large_as_the_stack_takes_nothing_from_it() {
    extern "C" fn run(left: *mut core::ffi::c_void) -> *mut core::ffi::c_void {
        initialize();
        unsafe { *left.cast::<usize>() = address_of_a_local().saturating_sub(end()) };
        core::ptr::null_mut()
    }

    const SIZE: usize = 256 * 1024;
    const GUARD: usize = 64 * 1024 * 1024;
    let mut left = 0usize;
    unsafe {
        let mut attr = core::mem::zeroed();
        assert_eq!(libc::pthread_attr_init(&raw mut attr), 0);
        assert_eq!(libc::pthread_attr_setstacksize(&raw mut attr, SIZE), 0);
        assert_eq!(libc::pthread_attr_setguardsize(&raw mut attr, GUARD), 0);
        let mut thread = core::mem::zeroed();
        let argument = (&raw mut left).cast();
        assert_eq!(
            libc::pthread_create(&raw mut thread, &raw const attr, run, argument),
            0
        );
        assert_eq!(libc::pthread_join(thread, core::ptr::null_mut()), 0);
        libc::pthread_attr_destroy(&raw mut attr);
    }
    assert!(left > SIZE / 2, "{left} of {SIZE}");
}

/// The only thread of a forked child has the id of its process, like an initial thread, and the
/// stack of the thread that forked.
#[cfg(target_os = "linux")]
#[test]
fn a_child_forked_from_a_thread_still_has_the_stack_of_that_thread() {
    const SIZE: usize = 512 * 1024;
    std::thread::Builder::new()
        .stack_size(SIZE)
        .spawn(|| unsafe {
            let child = libc::fork();
            assert!(child >= 0);
            if child == 0 {
                initialize();
                let left = address_of_a_local().wrapping_sub(end());
                libc::_exit(i32::from(!(SIZE / 2..at_most(SIZE)).contains(&left)));
            }
            let mut status = 0;
            assert_eq!(libc::waitpid(child, &raw mut status, 0), child);
            assert_eq!(status, 0);
        })
        .unwrap()
        .join()
        .unwrap();
}
