//! The signals under the names that `process.on()` and `process.kill()` take, and the handlers behind the listeners.

use core::sync::atomic::{AtomicU64, Ordering};

/// The names of this platform. One number can have two, and `process` emits the event of each.
#[cfg(unix)]
const SIGNALS: &[(&str, i32)] = &[
    ("SIGHUP", libc::SIGHUP),
    ("SIGINT", libc::SIGINT),
    ("SIGQUIT", libc::SIGQUIT),
    ("SIGILL", libc::SIGILL),
    ("SIGTRAP", libc::SIGTRAP),
    ("SIGABRT", libc::SIGABRT),
    ("SIGIOT", libc::SIGABRT),
    ("SIGBUS", libc::SIGBUS),
    ("SIGFPE", libc::SIGFPE),
    ("SIGKILL", libc::SIGKILL),
    ("SIGUSR1", libc::SIGUSR1),
    ("SIGSEGV", libc::SIGSEGV),
    ("SIGUSR2", libc::SIGUSR2),
    ("SIGPIPE", libc::SIGPIPE),
    ("SIGALRM", libc::SIGALRM),
    ("SIGTERM", libc::SIGTERM),
    ("SIGCHLD", libc::SIGCHLD),
    ("SIGCONT", libc::SIGCONT),
    ("SIGSTOP", libc::SIGSTOP),
    ("SIGTSTP", libc::SIGTSTP),
    ("SIGTTIN", libc::SIGTTIN),
    ("SIGTTOU", libc::SIGTTOU),
    ("SIGURG", libc::SIGURG),
    ("SIGXCPU", libc::SIGXCPU),
    ("SIGXFSZ", libc::SIGXFSZ),
    ("SIGVTALRM", libc::SIGVTALRM),
    ("SIGPROF", libc::SIGPROF),
    ("SIGWINCH", libc::SIGWINCH),
    ("SIGIO", libc::SIGIO),
    #[cfg(any(target_os = "macos", target_os = "freebsd"))]
    ("SIGINFO", libc::SIGINFO),
    ("SIGSYS", libc::SIGSYS),
];

/// As in the C runtime of Windows. The console makes some of them: Ctrl+C is `SIGINT`, Ctrl+Break is `SIGBREAK`, closing it is `SIGHUP`, and resizing it is `SIGWINCH`.
#[cfg(windows)]
const SIGNALS: &[(&str, i32)] = &[
    ("SIGHUP", 1),
    ("SIGINT", 2),
    ("SIGQUIT", 3),
    ("SIGILL", 4),
    ("SIGABRT", 22),
    ("SIGFPE", 8),
    ("SIGKILL", 9),
    ("SIGSEGV", 11),
    ("SIGTERM", 15),
    ("SIGWINCH", 28),
    ("SIGBREAK", 21),
];

/// `SIGINFO` where the system has none. No signal has the number.
#[cfg(any(target_os = "linux", target_os = "android"))]
const NUMBER_OF_MISSING_SIGINFO: i32 = 255;

/// What a program can listen for and send. `None` for any other name.
pub fn number_of(name: &[u8]) -> Option<i32> {
    #[cfg(any(target_os = "linux", target_os = "android"))]
    if name == b"SIGINFO" {
        return Some(NUMBER_OF_MISSING_SIGINFO);
    }
    #[cfg(windows)]
    if matches!(name, b"SIGILL" | b"SIGABRT" | b"SIGFPE" | b"SIGSEGV") {
        return None;
    }
    SIGNALS
        .iter()
        .find(|(known, _)| known.as_bytes() == name)
        .map(|&(_, number)| number)
}

/// Empty for a number without a name.
pub fn names_of(number: i32) -> impl Iterator<Item = &'static str> {
    SIGNALS
        .iter()
        .filter(move |&&(_, of_name)| of_name == number)
        .map(|&(name, _)| name)
}

/// A bit for each number up to 255 whose name has a listener on the main thread, which is the only one that writes them.
static WITH_LISTENERS: [AtomicU64; 4] = [const { AtomicU64::new(0) }; 4];

fn bit_of(number: i32) -> Option<(&'static AtomicU64, u64)> {
    let number = usize::try_from(number).ok()?;
    Some((WITH_LISTENERS.get(number / 64)?, 1 << (number % 64)))
}

pub fn has_listener(number: i32) -> bool {
    bit_of(number).is_some_and(|(bits, bit)| bits.load(Ordering::Relaxed) & bit != 0)
}

/// Returns whether that changed anything.
pub(crate) fn set_has_listener(number: i32, value: bool) -> bool {
    let Some((bits, bit)) = bit_of(number) else {
        return false;
    };
    let before = if value {
        bits.fetch_or(bit, Ordering::Relaxed)
    } else {
        bits.fetch_and(!bit, Ordering::Relaxed)
    };
    (before & bit != 0) != value
}

/// The system lets nobody handle them.
pub(crate) fn can_be_handled(number: i32) -> bool {
    #[cfg(unix)]
    return !crate::posix_signal_handle::is_uncatchable_signal(number);
    #[cfg(windows)]
    return number_of(b"SIGKILL") != Some(number);
}

#[cfg(unix)]
pub use posix::{give_default_action, is_forwarded};

#[cfg(unix)]
pub(crate) mod posix {
    use core::ffi::{c_int, c_void};
    use core::mem::MaybeUninit;
    use core::sync::atomic::{AtomicI32, Ordering};

    use bun_core::ffi::zeroed;

    unsafe extern "C" {
        safe fn Bun__onPosixSignal(number: c_int);
        #[cfg(any(target_os = "linux", target_os = "android"))]
        safe fn Bun__forwardSIGSYSToJS(enabled: bool) -> bool;
        safe fn Bun__mayReportOwnCrash(number: c_int) -> bool;
        fn Bun__reportOwnCrash(number: c_int, info: *mut libc::siginfo_t, context: *mut c_void);
        fn Bun__setSignalAction(
            number: c_int,
            action: *const libc::sigaction,
            previous: *mut libc::sigaction,
        ) -> c_int;
        safe fn Bun__setDefaultSignalAction(number: c_int);
    }

    /// `bun run --watch` handles this signal for as long as the process lives, whoever listens. 0 without `--watch`.
    static HANDLED_BY_WATCH_MODE: AtomicI32 = AtomicI32::new(0);

    /// The handler that listeners share. Its address tells it from a handler that something else has installed since.
    ///
    /// The system calls it with what it says of the signal, which is handed on as it is.
    #[inline(never)]
    unsafe extern "C" fn forward_signal(
        number: c_int,
        info: *mut libc::siginfo_t,
        context: *mut c_void,
    ) {
        unsafe { Bun__reportOwnCrash(number, info, context) };
        Bun__onPosixSignal(number);
    }

    fn address_of_forwarder() -> libc::sighandler_t {
        let handler: unsafe extern "C" fn(c_int, *mut libc::siginfo_t, *mut c_void) =
            forward_signal;
        handler as usize as libc::sighandler_t
    }

    /// `None` if there is no such signal. A call that succeeds writes the whole action.
    fn current_action(number: c_int) -> Option<libc::sigaction> {
        let mut current = MaybeUninit::uninit();
        unsafe {
            (Bun__setSignalAction(number, core::ptr::null(), current.as_mut_ptr()) == 0)
                .then(|| current.assume_init())
        }
    }

    /// Whether the listeners of `process` are what the signal reaches.
    pub fn is_forwarded(number: c_int) -> Option<bool> {
        Some(current_action(number)?.sa_sigaction == address_of_forwarder())
    }

    /// `action` is a complete action on this frame, and `sigaddset` gets a number of the tables above or fails.
    pub(crate) fn install_forwarder(number: c_int) {
        #[cfg(any(target_os = "linux", target_os = "android"))]
        if number == libc::SIGSYS && Bun__forwardSIGSYSToJS(true) {
            return;
        }
        let mut action: libc::sigaction = zeroed();
        action.sa_sigaction = address_of_forwarder();
        action.sa_flags = libc::SA_RESTART | libc::SA_SIGINFO;
        if Bun__mayReportOwnCrash(number) {
            action.sa_flags |= libc::SA_ONSTACK;
        }
        unsafe {
            libc::sigemptyset(&raw mut action.sa_mask);
            libc::sigaddset(&raw mut action.sa_mask, number);
            Bun__setSignalAction(number, &raw const action, core::ptr::null_mut());
        }
    }

    pub(crate) fn uninstall_forwarder(number: c_int) {
        if number == HANDLED_BY_WATCH_MODE.load(Ordering::Relaxed) {
            return;
        }
        #[cfg(any(target_os = "linux", target_os = "android"))]
        if number == libc::SIGSYS && Bun__forwardSIGSYSToJS(false) {
            return;
        }
        if is_forwarded(number) == Some(true) {
            Bun__setDefaultSignalAction(number);
        }
    }

    pub(crate) fn install_for_watch_mode(number: c_int) {
        HANDLED_BY_WATCH_MODE.store(number, Ordering::Relaxed);
        install_forwarder(number);
    }

    /// For a signal that the program asked for: the crash handler stays out of it.
    ///
    /// `action` is a complete action on this frame.
    pub fn give_default_action(number: c_int) {
        let mut action: libc::sigaction = zeroed();
        action.sa_sigaction = libc::SIG_DFL;
        unsafe {
            libc::sigemptyset(&raw mut action.sa_mask);
            libc::sigaction(number, &raw const action, core::ptr::null_mut());
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[cfg(unix)]
    #[test]
    fn a_number_can_have_two_names() {
        let aborted = number_of(b"SIGABRT").unwrap();
        let names: Vec<_> = names_of(aborted).collect();
        assert_eq!(names, ["SIGABRT", "SIGIOT"]);
        assert_eq!(number_of(b"SIGIOT"), Some(aborted));
    }

    #[cfg(windows)]
    #[test]
    fn only_what_the_console_makes_or_what_ends_a_process_can_be_sent() {
        assert_eq!(number_of(b"SIGBREAK"), Some(21));
        assert_eq!(number_of(b"SIGABRT"), None);
        assert_eq!(names_of(22).collect::<Vec<_>>(), ["SIGABRT"]);
    }

    #[cfg(unix)]
    #[test]
    fn names_that_only_the_system_knows_are_unknown() {
        for name in [&b"SIGSTKFLT"[..], b"SIGPWR", b"SIGBREAK", b"SIGNOPE", b""] {
            assert_eq!(number_of(name), None);
        }
    }

    #[test]
    fn listeners_are_counted_once() {
        assert!(set_has_listener(255, true));
        assert!(!set_has_listener(255, true));
        assert!(has_listener(255) && !has_listener(254));
        assert!(set_has_listener(255, false));
        assert!(!set_has_listener(255, false));
        assert!(!set_has_listener(256, true) && !set_has_listener(-1, true));
    }
}
