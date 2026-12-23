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

    pub(crate) fn run() {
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
                println!(
                    "main thread: limit of {limit} bytes left out, the hard limit is {}",
                    own.rlim_max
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
        println!("main thread: ok");
    }
}

fn main() {
    #[cfg(target_os = "linux")]
    linux::run();
}
