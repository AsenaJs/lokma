//! The descendants of a script on macOS, for `bun run --no-orphans`. A port of `src/jsc/bindings/NoOrphansTracker.cpp`.
//!
//! A script that calls `setsid()` and forks twice leaves a process that is in another group and whose parent is launchd,
//! and macOS has nothing like `PR_SET_CHILD_SUBREAPER`. But the kernel keeps for every process the unique number of the
//! one that forked it, which never changes and is never used again. So whoever has a known number there belongs to the
//! script, also after what stood between them has ended. `NOTE_FORK` on every known process says when to look again.
//!
//! One gap stays: a process that forks and ends before the look that its own birth causes is not recorded. The loop in
//! [`Tracker::kill_all`], which stops the processes before it looks again, makes it small.

use core::ffi::{c_int, c_void};
use std::collections::HashSet;

use bun_core::Mutex;
use libc::pid_t;

unsafe extern "C" {
    fn proc_listallpids(buffer: *mut c_void, size: c_int) -> c_int;
    fn proc_listchildpids(parent: pid_t, buffer: *mut c_void, size: c_int) -> c_int;
    fn proc_pidinfo(pid: c_int, flavor: c_int, arg: u64, buffer: *mut c_void, size: c_int)
    -> c_int;
}

const PROC_PIDUNIQIDENTIFIERINFO: c_int = 17;

/// `proc_uniqidentifierinfo` of xnu's `bsd/sys/proc_info_private.h`.
#[repr(C)]
#[derive(Default)]
struct UniqueIds {
    uuid: [u8; 16],
    own: u64,
    of_parent: u64,
    version: i32,
    original_version_of_parent: i32,
    reserved: [u64; 2],
}

const _: () = assert!(size_of::<UniqueIds>() == 56);

impl UniqueIds {
    /// SAFETY of the body: the kernel writes at most the size that is passed, and every value of the bytes is valid.
    fn of(pid: pid_t) -> Option<Self> {
        let mut ids = Self::default();
        let size = size_of::<Self>() as c_int;
        let written = unsafe {
            proc_pidinfo(
                pid,
                PROC_PIDUNIQIDENTIFIERINFO,
                0,
                (&raw mut ids).cast(),
                size,
            )
        };
        (written == size).then_some(ids)
    }
}

struct Tracked {
    pid: pid_t,
    unique: u64,
}

impl Tracked {
    /// Whether the pid still belongs to the process that was recorded.
    fn is_same(&self) -> bool {
        UniqueIds::of(self.pid).is_some_and(|ids| ids.own == self.unique)
    }
}

struct Tracker {
    /// Every number that was seen, also of processes that have ended: their children are found by it.
    seen: Option<HashSet<u64>>,
    /// Those that live.
    alive: Vec<Tracked>,
    /// Belongs to the loop that waits for the script. -1 if there is none.
    kqueue: c_int,
}

static TRACKER: Mutex<Tracker> = Mutex::new(Tracker {
    seen: None,
    alive: Vec::new(),
    kqueue: -1,
});

const NOW: libc::timespec = libc::timespec {
    tv_sec: 0,
    tv_nsec: 0,
};

/// SAFETY of the call: by-value integers, a pid that is gone is an error of the call.
fn signal(pid: pid_t, number: c_int) {
    unsafe { libc::kill(pid, number) };
}

impl Tracker {
    fn begin(&mut self, kqueue: c_int, root: pid_t) {
        let mut seen = HashSet::new();
        self.alive.clear();
        self.kqueue = kqueue;
        if let Some(ids) = UniqueIds::of(root) {
            seen.insert(ids.own);
            self.alive.push(Tracked {
                pid: root,
                unique: ids.own,
            });
        }
        self.seen = Some(seen);
    }

    /// Records `pid` if a known process has forked it. Returns whether it is new.
    ///
    /// SAFETY of the body: `change` lives through the call, and no events are asked for.
    fn add_if_new(&mut self, pid: pid_t) -> bool {
        if pid <= 1 || pid == std::process::id() as pid_t {
            return false;
        }
        let (Some(ids), Some(seen)) = (UniqueIds::of(pid), &mut self.seen) else {
            return false;
        };
        if !seen.contains(&ids.of_parent) || !seen.insert(ids.own) {
            return false;
        }
        self.alive.push(Tracked {
            pid,
            unique: ids.own,
        });
        if self.kqueue >= 0 {
            let change = libc::kevent {
                ident: pid as usize,
                filter: libc::EVFILT_PROC,
                flags: libc::EV_ADD | libc::EV_CLEAR,
                fflags: libc::NOTE_FORK | libc::NOTE_EXIT,
                data: 0,
                udata: core::ptr::null_mut(),
            };
            unsafe { libc::kevent(self.kqueue, &change, 1, core::ptr::null_mut(), 0, &NOW) };
        }
        true
    }

    /// Looks for new descendants: first at the children of the known ones, which is quick enough to see most before their
    /// parent ends, then at all processes, until nothing new comes.
    ///
    /// SAFETY of the calls: the buffers have the sizes that are passed.
    fn scan(&mut self) {
        if self.seen.as_ref().is_none_or(HashSet::is_empty) {
            return;
        }
        let mut children = [0 as pid_t; 256];
        let mut index = 0;
        while let Some(tracked) = self.alive.get(index) {
            let count = unsafe {
                proc_listchildpids(
                    tracked.pid,
                    children.as_mut_ptr().cast(),
                    size_of_val(&children) as c_int,
                )
            };
            for &child in children.iter().take(usize::try_from(count).unwrap_or(0)) {
                self.add_if_new(child);
            }
            index += 1;
        }

        let count = unsafe { proc_listallpids(core::ptr::null_mut(), 0) };
        let Ok(count @ 1..) = usize::try_from(count) else {
            return;
        };
        let mut all = vec![0 as pid_t; count + 64];
        loop {
            let count = unsafe {
                proc_listallpids(all.as_mut_ptr().cast(), size_of_val(all.as_slice()) as c_int)
            };
            let mut has_grown = false;
            for &pid in all.iter().take(usize::try_from(count).unwrap_or(0)) {
                has_grown |= self.add_if_new(pid);
            }
            if !has_grown {
                return;
            }
        }
    }

    /// Stops the known processes, looks for new ones and stops those, until none comes: a stopped process can not fork.
    /// Then kills each whose number is still the recorded one. Another has got the pid of one that ended: it gets no
    /// signal, and if it came after the stop, it goes on.
    ///
    /// SAFETY of the call: the buffer has the length that is passed.
    fn kill_all(&mut self) {
        let mut stopped = 0;
        loop {
            while let Some(tracked) = self.alive.get(stopped) {
                if tracked.is_same() {
                    signal(tracked.pid, libc::SIGSTOP);
                    stopped += 1;
                } else {
                    self.alive.swap_remove(stopped);
                }
            }
            if self.kqueue >= 0 {
                let mut events = [const { core::mem::MaybeUninit::<libc::kevent>::uninit() }; 32];
                while unsafe {
                    libc::kevent(
                        self.kqueue,
                        core::ptr::null(),
                        0,
                        events.as_mut_ptr().cast(),
                        32,
                        &NOW,
                    )
                } > 0
                {}
            }
            self.scan();
            if stopped == self.alive.len() {
                break;
            }
        }
        for tracked in self.alive.drain(..) {
            signal(tracked.pid, if tracked.is_same() { libc::SIGKILL } else { libc::SIGCONT });
        }
        self.seen = None;
        self.kqueue = -1;
    }
}

/// `kqueue` is that of the loop that waits for the script `root`.
#[unsafe(no_mangle)]
extern "C" fn Bun__noOrphans_begin(kqueue: c_int, root: pid_t) {
    TRACKER.lock().begin(kqueue, root);
}

/// The kqueue is about to be closed.
#[unsafe(no_mangle)]
extern "C" fn Bun__noOrphans_releaseKq() {
    TRACKER.lock().kqueue = -1;
}

#[unsafe(no_mangle)]
extern "C" fn Bun__noOrphans_onFork() {
    TRACKER.lock().scan();
}

/// A signal must not reach whoever gets the pid next.
#[unsafe(no_mangle)]
extern "C" fn Bun__noOrphans_onExit(pid: pid_t) {
    let alive = &mut TRACKER.lock().alive;
    if let Some(index) = alive.iter().position(|tracked| tracked.pid == pid) {
        alive.remove(index);
    }
}

#[unsafe(no_mangle)]
extern "C" fn Bun__noOrphans_killTracked() {
    TRACKER.lock().kill_all();
}
