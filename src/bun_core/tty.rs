use core::ffi::c_int;

/// Terminal size as reported by the tty (`struct winsize` on POSIX).
#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct Winsize {
    pub row: u16,
    pub col: u16,
    pub xpixel: u16,
    pub ypixel: u16,
}
crate::impl_zeroable!(Winsize);

#[repr(C)]
#[derive(Copy, Clone, Eq, PartialEq)]
pub enum Mode {
    Normal = 0,
    Raw = 1,
    Io = 2,
}

/// `tcsetattr` timing for [`State::set_mode`]. `Drain` (`TCSADRAIN`, libuv's
/// behavior) waits for pending output before applying, which is right for a
/// real tty. A PTY master must use `Now` (`TCSANOW`): draining waits on the
/// slave's write lock, and a child blocked in `write()` holds that lock
/// until the master's owner (the very thread calling `set_mode`) reads the
/// master, deadlocking both.
#[derive(Copy, Clone, Eq, PartialEq)]
pub enum SetAttrWhen {
    Drain,
    Now,
}

/// Per-handle raw-mode state (libuv's `uv_tty_t` fields): the mode this handle
/// last applied plus the termios it captured when leaving [`Mode::Normal`].
/// `#[repr(C)]` layout matches C++ `BunTTYState`.
#[repr(C)]
#[derive(Copy, Clone)]
pub struct State {
    mode: c_int,
    #[cfg(unix)]
    orig_termios: libc::termios,
}
crate::impl_zeroable!(State);

impl State {
    #[inline]
    pub fn new() -> Self {
        crate::ffi::zeroed()
    }

    #[inline]
    pub fn set_mode(&mut self, fd: c_int, mode: Mode, when: SetAttrWhen) -> c_int {
        self.set_mode_number(fd, mode as c_int, when)
    }

    /// As [`set_mode`](Self::set_mode), with the mode as the number that `process.binding("tty_wrap")` is given.
    ///
    /// `self` is as large as the state that `Bun__ttySetMode` copies in and out.
    #[inline]
    pub fn set_mode_number(&mut self, fd: c_int, mode: c_int, when: SetAttrWhen) -> c_int {
        let state = core::ptr::from_mut(self).cast::<u8>();
        unsafe { Bun__ttySetMode(fd, mode, state, (when == SetAttrWhen::Drain) as c_int) }
    }
}

/// How many bytes [`set_mode_of_bytes`] needs.
pub fn state_size() -> usize {
    Bun__ttyStateSize()
}

/// [`State::set_mode_number`] on a state that is kept as bytes, of any alignment, which start zeroed.
/// `None` if there are fewer than [`state_size`] of them, so `Bun__ttySetMode` stays inside the slice.
pub fn set_mode_of_bytes(
    fd: c_int,
    mode: c_int,
    state: &mut [u8],
    when: SetAttrWhen,
) -> Option<c_int> {
    (state.len() >= state_size()).then(|| unsafe {
        Bun__ttySetMode(
            fd,
            mode,
            state.as_mut_ptr(),
            (when == SetAttrWhen::Drain) as c_int,
        )
    })
}

/// RAII guard: sets `fd` to [`Mode::Raw`] on construction and restores
/// [`Mode::Normal`] on `Drop`.
pub struct RawModeGuard {
    fd: c_int,
    state: State,
}

impl RawModeGuard {
    #[inline]
    pub fn new(fd: c_int) -> Self {
        let mut state = State::new();
        let _ = state.set_mode(fd, Mode::Raw, SetAttrWhen::Drain);
        Self { fd, state }
    }
}

impl Drop for RawModeGuard {
    #[inline]
    fn drop(&mut self) {
        let _ = self
            .state
            .set_mode(self.fd, Mode::Normal, SetAttrWhen::Drain);
    }
}

unsafe extern "C" {
    fn Bun__ttySetMode(fd: c_int, mode: c_int, state: *mut u8, drain: c_int) -> c_int;
    safe fn Bun__ttyStateSize() -> usize;
}
