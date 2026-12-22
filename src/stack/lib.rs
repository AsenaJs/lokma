//! Where the stack of the current thread ends: the lowest address it can grow to.

use core::cell::Cell;

thread_local! {
    static END: Cell<usize> = const { Cell::new(0) };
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

/// What the main thread may grow to when the limit of the process says nothing.
#[cfg(any(target_os = "linux", target_os = "android", target_vendor = "apple"))]
const DEFAULT_MAIN_STACK: usize = 8 * 1024 * 1024;

/// The size the main thread can grow to, which is the limit of the process, not what is mapped.
/// `limit` is valid for the write that the system makes.
#[cfg(any(target_os = "linux", target_os = "android", target_vendor = "apple"))]
fn main_stack_limit() -> usize {
    let mut limit = libc::rlimit {
        rlim_cur: 0,
        rlim_max: 0,
    };
    let read = unsafe { libc::getrlimit(libc::RLIMIT_STACK, &raw mut limit) };
    if read != 0 || limit.rlim_cur == libc::RLIM_INFINITY {
        return DEFAULT_MAIN_STACK;
    }
    usize::try_from(limit.rlim_cur).unwrap_or(DEFAULT_MAIN_STACK)
}

#[cfg(any(target_os = "linux", target_os = "android", target_os = "freebsd"))]
mod system {
    /// The lowest address and the size of the current thread's stack. The attributes are filled
    /// in before they are read, destroyed once after whatever initialized them, and `base` and
    /// `size` are valid for a write.
    fn attributes() -> Option<(usize, usize)> {
        unsafe {
            let mut attributes: libc::pthread_attr_t = core::mem::zeroed();
            #[cfg(target_os = "freebsd")]
            if libc::pthread_attr_init(&raw mut attributes) != 0 {
                return None;
            }
            #[cfg(target_os = "freebsd")]
            let got = libc::pthread_attr_get_np(libc::pthread_self(), &raw mut attributes) == 0;
            #[cfg(not(target_os = "freebsd"))]
            let got = libc::pthread_getattr_np(libc::pthread_self(), &raw mut attributes) == 0;
            let mut base = core::ptr::null_mut();
            let mut size = 0;
            let read = got
                && libc::pthread_attr_getstack(&raw const attributes, &raw mut base, &raw mut size)
                    == 0;
            if got || cfg!(target_os = "freebsd") {
                libc::pthread_attr_destroy(&raw mut attributes);
            }
            read.then(|| (base.addr(), size))
        }
    }

    #[cfg(target_os = "freebsd")]
    pub(super) fn current_thread_end() -> Option<usize> {
        attributes().map(|(base, _)| base)
    }

    /// The main thread's stack grows: musl reports only what is mapped so far, so its end comes
    /// from the limit of the process, less a guard page. `getpid`, `gettid` and `sysconf` have no
    /// preconditions.
    #[cfg(not(target_os = "freebsd"))]
    pub(super) fn current_thread_end() -> Option<usize> {
        let (base, size) = attributes()?;
        let is_main = unsafe { libc::getpid() == libc::gettid() };
        if !is_main {
            return Some(base);
        }
        let page = unsafe { libc::sysconf(libc::_SC_PAGESIZE) };
        let page = usize::try_from(page).unwrap_or(4096);
        Some((base + size).saturating_sub(super::main_stack_limit().saturating_sub(page)))
    }
}

#[cfg(target_vendor = "apple")]
mod system {
    /// None of the calls has preconditions.
    pub(super) fn current_thread_end() -> Option<usize> {
        let (origin, mut size, is_main) = unsafe {
            let thread = libc::pthread_self();
            (
                libc::pthread_get_stackaddr_np(thread).addr(),
                libc::pthread_get_stacksize_np(thread),
                libc::pthread_main_np() != 0,
            )
        };
        if is_main {
            size = super::main_stack_limit();
        }
        origin.checked_sub(size)
    }
}

#[cfg(windows)]
mod system {
    #[link(name = "kernel32")]
    unsafe extern "system" {
        fn GetCurrentThreadStackLimits(low: *mut usize, high: *mut usize);
    }

    /// Both arguments are valid for the write that the system makes.
    pub(super) fn current_thread_end() -> Option<usize> {
        let (mut low, mut high) = (0, 0);
        unsafe { GetCurrentThreadStackLimits(&raw mut low, &raw mut high) };
        Some(low)
    }
}

#[cfg(test)]
mod tests;
