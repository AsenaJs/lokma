//! Where the stack of the current thread ends: the lowest address it can grow to. And a larger stack for the initial thread.

use core::cell::Cell;

thread_local! {
    static END: Cell<usize> = const { Cell::new(0) };
    static MOST_FOR_NATIVE: Cell<usize> = const { Cell::new(usize::MAX) };
}

/// Asks the system where the stack of the current thread ends. A thread's bounds are fixed, so
/// only the first call on a thread does anything.
pub fn initialize() {
    if END.get() == 0 {
        END.set(system::current_thread_end().unwrap_or(0));
    }
}

/// The end of the current thread's stack. 0 before [`initialize`] or [`limit_to`], and if the
/// system would not say.
#[inline]
pub fn end() -> usize {
    END.get()
}

/// The end for a recursion of native code that begins at `here`. On a thread with a stack for JavaScript such a recursion
/// gets no more than [`limit_native_to`] allows: its frames are as large as in the stock Bun, so it ends at the same depth
/// and with the same error, and there is stack left for what walks its result without a check.
#[inline]
pub fn end_for_native(here: usize) -> usize {
    END.get().max(here.saturating_sub(MOST_FOR_NATIVE.get()))
}

/// The most that a recursion of native code gets on the current thread, wherever it begins.
pub fn limit_native_to(bytes: usize) {
    MOST_FOR_NATIVE.set(bytes);
}

/// Ends the stack of the current thread `remaining` bytes below the caller, for a program that
/// bounds recursion more tightly than the system does.
pub fn limit_to(remaining: usize) {
    let here = 0u8;
    END.set(
        core::ptr::from_ref(core::hint::black_box(&here))
            .addr()
            .saturating_sub(remaining),
    );
}

/// What a thread that runs JavaScript gets. A call of JavaScript takes about ten times the stack that it takes in the stock
/// Bun: 1.2 KB for a function that calls itself, 1.5 KB for a getter, 3 KB for a callback of `forEach`. With this size each
/// of the three reaches the depth that it has there on 8 MB. Only pages that were touched count as memory.
pub const FOR_JAVASCRIPT: usize = 96 * 1024 * 1024;

/// [`initialize`] for the initial thread, with [`FOR_JAVASCRIPT`] in place of the limit of the process where that is lower.
/// To be called before there is another thread. If the system refuses, the stack stays as it is. So it does in a hardened
/// build, where the initial thread has a second stack, which was made with the limit of the process.
pub fn initialize_for_javascript() {
    #[cfg(all(any(target_os = "linux", target_os = "android"), not(bun_hardened)))]
    if let Some(end) = system::grow_initial_stack(FOR_JAVASCRIPT) {
        END.set(end);
        limit_native_to(main_stack_limit().unwrap_or(UNLIMITED_MAIN_STACK));
    }
    initialize();
}

/// [`initialize`] for the C side.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__StackCheck__initialize() {
    initialize();
}

/// [`end`] for the C side.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__StackCheck__getMaxStack() -> *mut core::ffi::c_void {
    core::ptr::without_provenance_mut(end())
}

/// What the main thread gets on Linux when the process has no limit on its stack: the usual
/// limit. A recursion has to end somewhere before the memory is gone.
#[cfg(any(target_os = "linux", target_os = "android"))]
const UNLIMITED_MAIN_STACK: usize = 8 * 1024 * 1024;

/// The soft limit `RLIMIT_STACK` of getrlimit(2): what the stack of the main thread may grow to,
/// of which only a part is mapped. `None` when it is unlimited or cannot be read. `limit` is
/// valid for the one write that the system makes.
#[cfg(any(target_os = "linux", target_os = "android", target_vendor = "apple"))]
fn main_stack_limit() -> Option<usize> {
    let mut limit = libc::rlimit {
        rlim_cur: 0,
        rlim_max: 0,
    };
    let read = unsafe { libc::getrlimit(libc::RLIMIT_STACK, &raw mut limit) };
    if read != 0 || limit.rlim_cur == libc::RLIM_INFINITY {
        return None;
    }
    usize::try_from(limit.rlim_cur).ok()
}

/// The mapping that proc(5) calls `[stack]`, the stack of the initial thread, and the address at
/// which the mapping below it ends.
#[cfg(any(target_os = "linux", target_os = "android"))]
struct ProcessStack {
    mapped: core::ops::Range<usize>,
    below: usize,
}

/// Looks for `[stack]` in the text of `/proc/<pid>/maps`, whose lines are sorted by address and
/// start with `from-to `, both in hexadecimal. A file may be called `[stack]` too, but its line
/// has its path, which contains a `/`; the line of the kernel's own `[stack]` has none.
#[cfg(any(target_os = "linux", target_os = "android"))]
fn process_stack(mut maps: impl std::io::BufRead) -> Option<ProcessStack> {
    fn hex(digits: &mut impl Iterator<Item = u8>, stop: u8) -> Option<usize> {
        let mut value = 0usize;
        for byte in digits {
            if byte == stop {
                return Some(value);
            }
            let digit = char::from(byte).to_digit(16)?;
            value = value.checked_mul(16)?.checked_add(digit as usize)?;
        }
        None
    }

    let mut line = Vec::new();
    let mut below = 0;
    loop {
        line.clear();
        if maps.read_until(b'\n', &mut line).ok()? == 0 {
            return None;
        }
        let mut bytes = line.iter().copied();
        let from = hex(&mut bytes, b'-')?;
        let to = hex(&mut bytes, b' ')?;
        if line.ends_with(b" [stack]\n") && !bytes.any(|byte| byte == b'/') {
            return Some(ProcessStack {
                mapped: from..to,
                below,
            });
        }
        below = to;
    }
}

#[cfg(any(target_os = "linux", target_os = "android", target_os = "freebsd"))]
mod system {
    use core::mem::MaybeUninit;
    use core::ops::Range;

    /// The stack that the thread library describes for the calling thread: the range that
    /// pthread_attr_getstack(3) gives. glibc since 2.27, musl and FreeBSD give a lowest address
    /// above the guard. Older glibc counts the guard in, by default one page, which is far less
    /// than what the users of the end keep in reserve. For a thread that runs on memory of the
    /// program's own the range is that memory. `attr` is filled before it is read and destroyed
    /// once.
    fn described() -> Option<Range<usize>> {
        let mut attr = MaybeUninit::<libc::pthread_attr_t>::uninit();

        #[cfg(target_os = "freebsd")]
        unsafe {
            if libc::pthread_attr_init(attr.as_mut_ptr()) != 0 {
                return None;
            }
            if libc::pthread_attr_get_np(libc::pthread_self(), attr.as_mut_ptr()) != 0 {
                libc::pthread_attr_destroy(attr.as_mut_ptr());
                return None;
            }
        }
        #[cfg(not(target_os = "freebsd"))]
        if unsafe { libc::pthread_getattr_np(libc::pthread_self(), attr.as_mut_ptr()) } != 0 {
            return None;
        }

        let mut lowest = core::ptr::null_mut();
        let mut size = 0;
        let read = unsafe {
            let read = libc::pthread_attr_getstack(attr.as_ptr(), &raw mut lowest, &raw mut size);
            libc::pthread_attr_destroy(attr.as_mut_ptr());
            read
        };
        if read != 0 || lowest.is_null() || size == 0 {
            return None;
        }
        let lowest = lowest.addr();
        Some(lowest..lowest.saturating_add(size))
    }

    #[cfg(target_os = "freebsd")]
    pub(super) fn current_thread_end() -> Option<usize> {
        Some(described()?.start)
    }

    /// The kernel lets no stack grow to within this of the mapping below it.
    #[cfg(not(target_os = "freebsd"))]
    const GUARD_GAP: usize = 1024 * 1024;

    /// The stack of the calling thread, if that is the initial one.
    ///
    /// The initial thread is the one whose described stack lies in `[stack]`: after fork(2) from
    /// another thread the only thread has the process id and still its own stack. Without
    /// `/proc` there is no telling, and no answer.
    ///
    /// The file is read with `std::fs::File` because `bun_sys` is built on this crate.
    #[cfg(not(target_os = "freebsd"))]
    #[allow(clippy::disallowed_types)]
    fn initial_stack(described: &Range<usize>) -> Option<Option<super::ProcessStack>> {
        if unsafe { libc::gettid() != libc::getpid() } {
            return Some(None);
        }
        let maps = std::fs::File::open("/proc/self/maps").ok()?;
        let stack = super::process_stack(std::io::BufReader::new(maps))?;
        let is_inside = described.end > stack.mapped.start && described.end <= stack.mapped.end;
        Some(is_inside.then_some(stack))
    }

    /// The stack of the initial thread grows on demand, and what a thread library says about it
    /// differs: musl reports the part that is mapped. So for that thread the answer is the top of
    /// `[stack]` less the limit of the process, and not into the gap above the next mapping. What
    /// is mapped already can be used whatever the limit says.
    #[cfg(not(target_os = "freebsd"))]
    pub(super) fn current_thread_end() -> Option<usize> {
        let described = described()?;
        let Some(stack) = initial_stack(&described)? else {
            return Some(described.start);
        };
        let limit = super::main_stack_limit().unwrap_or(super::UNLIMITED_MAIN_STACK);
        let by_limit = stack.mapped.end.saturating_sub(limit);
        Some(
            by_limit
                .max(stack.below.saturating_add(GUARD_GAP))
                .min(stack.mapped.start),
        )
    }

    /// Maps the stack of the initial thread down to `wanted` bytes below its top and returns where it ends now. `None` if
    /// the limit of the process allows as much already, or if the system refuses.
    ///
    /// The kernel grows a stack up to the limit that the process has at that moment. So the limit is raised, the lowest page
    /// is written once, and the limit is put back: started programs inherit the one that the user has set, and nothing in
    /// this process sees another. One page and its page table are the whole cost. The kernel itself makes the write, as the
    /// answer of a system call: where it cannot grow the stack, the call fails and no signal is sent. Without the advice a
    /// mapping of this size could get huge pages.
    #[cfg(not(target_os = "freebsd"))]
    pub(super) fn grow_initial_stack(wanted: usize) -> Option<usize> {
        let stack = initial_stack(&described()?)??;
        let mut own = libc::rlimit {
            rlim_cur: 0,
            rlim_max: 0,
        };
        if unsafe { libc::getrlimit(libc::RLIMIT_STACK, &raw mut own) } != 0 {
            return None;
        }
        let wanted = wanted.min(usize::try_from(own.rlim_max).unwrap_or(usize::MAX));
        if own.rlim_cur != libc::RLIM_INFINITY && own.rlim_cur >= wanted as libc::rlim_t {
            return None;
        }
        let page = usize::try_from(unsafe { libc::sysconf(libc::_SC_PAGESIZE) }).ok()?;
        let lowest = stack
            .mapped
            .end
            .saturating_sub(wanted)
            .max(stack.below.saturating_add(GUARD_GAP))
            .next_multiple_of(page);
        if lowest >= stack.mapped.start {
            return None;
        }
        let raised = libc::rlimit {
            rlim_cur: own.rlim_cur.max(wanted as libc::rlim_t),
            rlim_max: own.rlim_max,
        };
        let written = unsafe {
            libc::madvise(
                core::ptr::with_exposed_provenance_mut(stack.mapped.start),
                stack.mapped.end - stack.mapped.start,
                libc::MADV_NOHUGEPAGE,
            );
            if libc::setrlimit(libc::RLIMIT_STACK, &raw const raised) != 0 {
                return None;
            }
            let written = libc::syscall(
                libc::SYS_prlimit64,
                0,
                libc::RLIMIT_STACK,
                core::ptr::null::<libc::rlimit>(),
                core::ptr::with_exposed_provenance_mut::<libc::rlimit>(lowest),
            );
            libc::setrlimit(libc::RLIMIT_STACK, &raw const own);
            written
        };
        (written == 0).then_some(lowest)
    }
}

#[cfg(target_vendor = "apple")]
mod system {
    /// `pthread_get_stackaddr_np` is the top of the stack. The main thread grows to the limit of
    /// the process; what the thread library says about its size is used only without a limit.
    /// All three calls only read what is known about the calling thread.
    pub(super) fn current_thread_end() -> Option<usize> {
        let (top, size, main) = unsafe {
            let thread = libc::pthread_self();
            (
                libc::pthread_get_stackaddr_np(thread).addr(),
                libc::pthread_get_stacksize_np(thread),
                libc::pthread_main_np() != 0,
            )
        };
        let size = match super::main_stack_limit() {
            Some(limit) if main => limit,
            _ => size,
        };
        (top != 0 && size != 0).then(|| top.saturating_sub(size))
    }
}

#[cfg(windows)]
mod system {
    #[link(name = "kernel32")]
    unsafe extern "system" {
        safe fn GetCurrentThreadStackLimits(low: &mut usize, high: &mut usize);
    }

    /// The lowest pages of the reservation take the guard page and the overflow exception.
    const GUARD: usize = 16 * 1024;

    pub(super) fn current_thread_end() -> Option<usize> {
        let (mut low, mut high) = (0, 0);
        GetCurrentThreadStackLimits(&mut low, &mut high);
        (low != 0 && high > low).then(|| low.saturating_add(GUARD))
    }
}

#[cfg(test)]
mod tests;
