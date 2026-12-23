//! The initial thread of a process, which the test harness does not run tests on: its stack grows
//! up to `RLIMIT_STACK`, and all of that can be used.

#[cfg(target_os = "linux")]
mod linux {
    #[inline(never)]
    fn address_of_a_local() -> usize {
        let local = 0u8;
        core::ptr::from_ref(core::hint::black_box(&local)).addr()
    }

    #[inline(never)]
    fn descend(remaining_wanted: usize) -> usize {
        let page = core::hint::black_box([1u8; 4096]);
        if address_of_a_local() - bun_stack::end() <= remaining_wanted {
            return usize::from(page[0]);
        }
        descend(remaining_wanted) + usize::from(page[4095])
    }

    /// Runs in a forked child, which keeps the stack of the initial thread: sets the limit, asks
    /// for the end and recurses down to it. `expected` is the size the end should leave. A limit
    /// that cannot be set is a failure.
    fn child(limit: libc::rlim_t, expected: usize) -> ! {
        let mut stack = libc::rlimit {
            rlim_cur: 0,
            rlim_max: 0,
        };
        unsafe {
            assert_eq!(libc::getrlimit(libc::RLIMIT_STACK, &raw mut stack), 0);
            stack.rlim_cur = limit;
            if libc::setrlimit(libc::RLIMIT_STACK, &raw const stack) != 0 {
                libc::_exit(2);
            }
        }
        bun_stack::initialize();
        let left = address_of_a_local().wrapping_sub(bun_stack::end());
        let right = left < expected && left > expected / 2 && descend(64 * 1024) > 1;
        unsafe { libc::_exit(i32::from(!right)) }
    }

    fn stack_limit() -> libc::rlimit {
        let mut limit = libc::rlimit {
            rlim_cur: 0,
            rlim_max: 0,
        };
        let read = unsafe { libc::getrlimit(libc::RLIMIT_STACK, &raw mut limit) };
        assert_eq!(read, 0);
        limit
    }

    /// The memory of the stack, in kilobytes.
    fn resident_stack() -> usize {
        let text = std::fs::read_to_string("/proc/self/smaps").unwrap();
        let stack = text.split_once("[stack]\n").unwrap().1;
        let line = stack.lines().find(|line| line.starts_with("Rss:"));
        let mut words = line.unwrap().split_ascii_whitespace();
        words.nth(1).unwrap().parse().unwrap()
    }

    /// Runs in a forked child: with the soft limit `soft` and the hard limit `hard` the stack for JavaScript has `expected`
    /// bytes, all of them can be used, untouched it takes no memory, and the limit is what it was.
    fn child_for_javascript(soft: usize, hard: Option<usize>, expected: usize) -> ! {
        let limit = libc::rlimit {
            rlim_cur: soft as libc::rlim_t,
            rlim_max: hard.map_or(stack_limit().rlim_max, |hard| hard as libc::rlim_t),
        };
        assert_eq!(
            unsafe { libc::setrlimit(libc::RLIMIT_STACK, &raw const limit) },
            0
        );
        let before = resident_stack();
        bun_stack::initialize_for_javascript();
        assert!(resident_stack() < before + 64);
        let left = address_of_a_local().wrapping_sub(bun_stack::end());
        assert!(left < expected && left > expected - 1024 * 1024, "{left}");
        assert_eq!(stack_limit().rlim_cur, limit.rlim_cur);
        let here = address_of_a_local();
        assert_eq!(
            bun_stack::end_for_native(here),
            bun_stack::end().max(here - soft)
        );
        assert!(descend(64 * 1024) > 1);
        unsafe { libc::_exit(0) }
    }

    fn say(device: &str, line: std::fmt::Arguments<'_>) {
        use std::io::Write as _;
        let stream = std::fs::OpenOptions::new().append(true).open(device);
        stream
            .and_then(|mut stream| writeln!(stream, "{line}"))
            .expect("cannot write");
    }

    fn run_for_javascript() {
        const MIB: usize = 1024 * 1024;
        let hard = stack_limit().rlim_max;
        for (soft, most, expected) in [
            (8 * MIB, None, bun_stack::FOR_JAVASCRIPT),
            (2 * MIB, None, bun_stack::FOR_JAVASCRIPT),
            (8 * MIB, Some(32 * MIB), 32 * MIB),
            (120 * MIB, None, 120 * MIB),
        ] {
            if hard < 120 * MIB as libc::rlim_t {
                say(
                    "/dev/stdout",
                    format_args!("main thread for JavaScript: left out, the hard limit is {hard}"),
                );
                return;
            }
            let mut status = 0;
            unsafe {
                let forked = libc::fork();
                assert!(forked >= 0);
                if forked == 0 {
                    child_for_javascript(soft, most, expected);
                }
                assert_eq!(libc::waitpid(forked, &raw mut status, 0), forked);
            }
            assert_eq!(status, 0, "limit of {soft} bytes, at most {most:?}");
        }
        say(
            "/dev/stdout",
            format_args!("main thread for JavaScript: ok"),
        );
    }

    pub(crate) fn run() {
        if cfg!(not(bun_hardened)) {
            run_for_javascript();
        }
        const MIB: usize = 1024 * 1024;
        let mut own = libc::rlimit {
            rlim_cur: 0,
            rlim_max: 0,
        };
        let read = unsafe { libc::getrlimit(libc::RLIMIT_STACK, &raw mut own) };
        assert_eq!(read, 0);
        let mut ran = 0;
        for (limit, expected) in [
            (2 * MIB as libc::rlim_t, 2 * MIB),
            (32 * MIB as libc::rlim_t, 32 * MIB),
            (libc::RLIM_INFINITY, 8 * MIB),
        ] {
            if limit > own.rlim_max {
                say(
                    "/dev/stdout",
                    format_args!(
                        "main thread: limit of {limit} bytes left out, the hard limit is {}",
                        own.rlim_max
                    ),
                );
                continue;
            }
            let mut status = 0;
            unsafe {
                let forked = libc::fork();
                assert!(forked >= 0);
                if forked == 0 {
                    child(limit, expected);
                }
                assert_eq!(libc::waitpid(forked, &raw mut status, 0), forked);
            }
            assert_eq!(status, 0, "limit of {limit} bytes");
            ran += 1;
        }
        assert_ne!(ran, 0, "no limit was run");
        say("/dev/stdout", format_args!("main thread: ok"));
    }
}

fn main() {
    #[cfg(target_os = "linux")]
    linux::run();
}
