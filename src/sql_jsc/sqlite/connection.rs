//! One open database: what a `Database` and each of its statements hold, and what closes them when the thread or a
//! `Bun.ModuleGraph` ends.
//!
//! A connection and its statements belong to the thread that opened them. A statement pointer that is not null is
//! live: whoever finalizes one takes it out of its cell first.

use core::ffi::{c_char, c_int, c_void};
use std::cell::{Cell, RefCell};
use std::collections::BTreeMap;
use std::rc::{Rc, Weak};
use std::sync::Once;
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};

use bun_jsc::bindgen::JsScope;

use crate::jsc::{JSGlobalObject, JsError};
use crate::sqlite::ffi;

thread_local! {
    static SCRIPT_IS_FORBIDDEN: Cell<bool> = const { Cell::new(false) };
    static OPEN_CONNECTIONS: RefCell<BTreeMap<u64, Weak<Connection>>> = const { RefCell::new(BTreeMap::new()) };
}

/// JavaScript cannot run while the collector sweeps or the process exits, and what a callback reads can be gone. While
/// this is true a user function fails and the update hook is not called. They ask before anything else.
pub(crate) fn script_is_forbidden() -> bool {
    SCRIPT_IS_FORBIDDEN.get()
}

/// Sets a flag and puts the old value back when dropped.
pub(crate) struct Flag<'a> {
    cell: &'a Cell<bool>,
    previous: bool,
}

impl<'a> Flag<'a> {
    pub(crate) fn set(cell: &'a Cell<bool>, value: bool) -> Self {
        Flag {
            previous: cell.replace(value),
            cell,
        }
    }
}

impl Drop for Flag<'_> {
    fn drop(&mut self) {
        self.cell.set(self.previous);
    }
}

pub(crate) fn while_script_is_forbidden<R>(forbidden: bool, run: impl FnOnce() -> R) -> R {
    let previous = SCRIPT_IS_FORBIDDEN.replace(forbidden);
    let result = run();
    SCRIPT_IS_FORBIDDEN.set(previous);
    result
}

/// Finalizes `statement`, which the caller owns and does not use again. A null one is fine.
pub(crate) fn finalize(statement: *mut ffi::sqlite3_stmt, may_call_script: bool) {
    if statement.is_null() {
        return;
    }
    while_script_is_forbidden(!may_call_script, || {
        unsafe { ffi::sqlite3_finalize(statement) };
    });
}

/// Whether resetting or finalizing `statement` commits a write that `iterate()` stopped on a row. A full-text index
/// writes its own tables at that commit, with statements that call the update hook.
pub(crate) fn commits_when_finalized(statement: *mut ffi::sqlite3_stmt) -> bool {
    !statement.is_null()
        && unsafe {
            ffi::sqlite3_stmt_busy(statement) != 0 && ffi::sqlite3_stmt_readonly(statement) == 0
        }
}

/// What a connection has to reach in one of its statements.
pub(crate) struct StatementHandle {
    /// Null once it is finalized.
    pub(crate) stmt: Cell<*mut ffi::sqlite3_stmt>,
    /// Made by `db.query()`: `close()` finalizes these, and leaves those of `db.prepare()` usable.
    pub(crate) owned_by_database: Cell<bool>,
    pub(crate) finalized_by_close: Cell<bool>,
}

impl StatementHandle {
    pub(crate) fn finalized_message(&self) -> &'static str {
        if self.finalized_by_close.get() {
            "Database has closed"
        } else {
            "Statement has finalized"
        }
    }
}

pub(crate) struct Connection {
    db: Cell<*mut ffi::sqlite3>,
    /// `close(false)` with live statements of `db.prepare()`: closed to JavaScript, while SQLite waits for them.
    closed: Cell<bool>,
    /// SQLite is calling script of the user from inside a statement of this connection. To reset or finalize that
    /// statement now, or to close the connection, frees what SQLite returns to. So every call on the connection throws.
    pub(crate) in_callback: Cell<bool>,
    pub(crate) has_update_hook: Cell<bool>,
    /// `db.handle`
    pub(crate) handle_number: u64,
    /// The bytes of the image that `Database.deserialize()` gave to SQLite, until the connection is released. The
    /// collector's threads read it.
    pub(crate) extra_memory: AtomicUsize,
    /// The `Bun.ModuleGraph` context whose script opened it, or 0.
    graph_context: u32,
    next_statement: Cell<u64>,
    statements: RefCell<BTreeMap<u64, Rc<StatementHandle>>>,
    /// Statements that nothing owns any more and that are not finalized yet: finalizing them would call the update
    /// hook while the collector sweeps. The next call on the connection does it.
    orphans: RefCell<Vec<*mut ffi::sqlite3_stmt>>,
}

impl Connection {
    /// Takes over `db`, a connection that `sqlite3_open_v2` made.
    pub(crate) fn new(
        db: *mut ffi::sqlite3,
        deserialized_size: usize,
        graph_context: u32,
    ) -> Rc<Connection> {
        static NEXT_HANDLE_NUMBER: AtomicU64 = AtomicU64::new(0);
        let connection = Rc::new(Connection {
            db: Cell::new(db),
            closed: Cell::new(false),
            in_callback: Cell::new(false),
            has_update_hook: Cell::new(false),
            handle_number: NEXT_HANDLE_NUMBER.fetch_add(1, Ordering::Relaxed),
            extra_memory: AtomicUsize::new(deserialized_size),
            graph_context,
            next_statement: Cell::new(0),
            statements: RefCell::new(BTreeMap::new()),
            orphans: RefCell::new(Vec::new()),
        });
        OPEN_CONNECTIONS.with_borrow_mut(|connections| {
            connections.insert(connection.handle_number, Rc::downgrade(&connection))
        });
        connection
    }

    /// Null once the connection is closed to JavaScript.
    pub(crate) fn handle(&self) -> *mut ffi::sqlite3 {
        if self.closed.get() {
            core::ptr::null_mut()
        } else {
            self.db.get()
        }
    }

    pub(crate) fn is_released(&self) -> bool {
        self.db.get().is_null()
    }

    pub(crate) fn is_closed(&self) -> bool {
        self.closed.get()
    }

    pub(crate) fn add_statement(&self, handle: Rc<StatementHandle>) -> u64 {
        let id = self.next_statement.get();
        self.next_statement.set(id + 1);
        self.statements.borrow_mut().insert(id, handle);
        id
    }

    pub(crate) fn has_orphans(&self) -> bool {
        !self.orphans.borrow().is_empty()
    }

    fn take_orphan(&self) -> Option<*mut ffi::sqlite3_stmt> {
        self.orphans.borrow_mut().pop()
    }

    /// The statement of `id` has no owner any more: its object was collected.
    pub(crate) fn release_statement(&self, id: u64) {
        let Some(handle) = self.statements.borrow_mut().remove(&id) else {
            return;
        };
        let statement = handle.stmt.replace(core::ptr::null_mut());
        if self.has_update_hook.get() && commits_when_finalized(statement) {
            self.orphans.borrow_mut().push(statement);
        } else {
            finalize(statement, false);
        }
        self.close_if_drained();
    }

    /// `statement.finalize()`
    pub(crate) fn finalize_statement(&self, handle: &StatementHandle) {
        let statement = handle.stmt.replace(core::ptr::null_mut());
        if statement.is_null() {
            return;
        }
        finalize(statement, true);
        self.close_if_drained();
    }

    /// Script can run: the update hook, and the user functions. An exception that one of them throws is unrelated to
    /// the call that is running, so it is reported and not thrown.
    pub(crate) fn finalize_orphans(&self, global: &JSGlobalObject) {
        while let Some(statement) = self.take_orphan() {
            finalize(statement, true);
            if global.has_exception() {
                report_exception(global);
            }
        }
        self.close_if_drained();
    }

    /// Drained: every statement of a `Statement` object is finalized. Those that SQLite itself still holds, such as
    /// the cached ones of a virtual table module, are finalized by `sqlite3_close_v2`.
    pub(crate) fn close_if_drained(&self) {
        if !self.closed.get() || self.db.get().is_null() {
            return;
        }
        if self
            .statements
            .borrow()
            .values()
            .any(|handle| !handle.stmt.get().is_null())
        {
            return;
        }
        while let Some(statement) = self.take_orphan() {
            finalize(statement, false);
        }
        self.release(false);
    }

    fn release(&self, may_call_script: bool) -> c_int {
        let db = self.db.replace(core::ptr::null_mut());
        self.extra_memory.store(0, Ordering::Relaxed);
        while_script_is_forbidden(!may_call_script, || unsafe { ffi::sqlite3_close_v2(db) })
    }

    /// `db.close(force)`. With `force` every statement is finalized, so the file is released now. Without it the
    /// statements of `db.prepare()` stay usable and `sqlite3_close_v2` waits until they are gone. Returns the result
    /// code of SQLite.
    pub(crate) fn close(&self, force: bool, may_call_script: bool) -> c_int {
        for handle in self.statements.borrow().values() {
            if handle.stmt.get().is_null() || !(force || handle.owned_by_database.get()) {
                continue;
            }
            self.orphans
                .borrow_mut()
                .push(handle.stmt.replace(core::ptr::null_mut()));
            handle.finalized_by_close.set(true);
        }
        while let Some(statement) = self.take_orphan() {
            finalize(statement, may_call_script);
        }
        self.closed.set(true);
        if !force {
            self.close_if_drained();
            return ffi::OK;
        }
        self.release(may_call_script)
    }

    /// `process.exit()` in a callback: `sqlite3_step` stays on the stack, so nothing may finalize a statement.
    fn abandon_statements(&self) {
        for handle in self.statements.borrow().values() {
            handle.stmt.set(core::ptr::null_mut());
        }
    }

    fn open_connections() -> Vec<Rc<Connection>> {
        OPEN_CONNECTIONS
            .with_borrow(|connections| connections.values().filter_map(Weak::upgrade).collect())
    }
}

impl Drop for Connection {
    fn drop(&mut self) {
        while let Some(statement) = self.take_orphan() {
            finalize(statement, false);
        }
        self.release(false);
        let _ = OPEN_CONNECTIONS.try_with(|connections| {
            connections.borrow_mut().remove(&self.handle_number);
        });
    }
}

/// The pending exception, as an uncaught one. A termination stays pending.
pub(crate) fn report_exception(global: &JSGlobalObject) {
    if global.has_pending_termination_exception() {
        return;
    }
    let _ = JsScope::of(global, |cx| cx.report(JsError::Thrown.into()));
}

/// The one-time `sqlite3_config` calls of the process. Before the first `sqlite3_open_v2` of `bun:sqlite` or
/// `node:sqlite`, which share the library.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__initializeSQLite() {
    static ONCE: Once = Once::new();
    ONCE.call_once(|| {
        unsafe {
            ffi::config_integer(ffi::CONFIG_MEMSTATUS, 0);
            ffi::config(ffi::CONFIG_MULTITHREAD);
        }
        #[cfg(not(bun_asan))]
        memory::install();
    });
}

/// `process.versions.sqlite`: that of the library that is linked in.
#[cfg(not(bun_dlopen_sqlite))]
#[unsafe(no_mangle)]
pub extern "C" fn Bun__sqlite3_version() -> *const c_char {
    unsafe { ffi::sqlite3_libversion() }
}

/// SQLite on mimalloc, the allocator of the program. Each connection keeps SQLite's lookaside slots, as in the stock Bun.
#[cfg(not(bun_asan))]
mod memory {
    use core::ffi::{c_int, c_void};

    use bun_alloc::mimalloc;

    use crate::sqlite::ffi;

    unsafe extern "C" fn allocate(size: c_int) -> *mut c_void {
        mimalloc::mi_malloc(usize::try_from(size).unwrap_or(0))
    }

    /// SAFETY: `pointer` came from `allocate` or `reallocate`.
    unsafe extern "C" fn free(pointer: *mut c_void) {
        unsafe { mimalloc::mi_free(pointer) }
    }

    /// SAFETY: as `free`.
    unsafe extern "C" fn reallocate(pointer: *mut c_void, size: c_int) -> *mut c_void {
        unsafe { mimalloc::mi_realloc(pointer, usize::try_from(size).unwrap_or(0)) }
    }

    /// SAFETY: as `free`.
    unsafe extern "C" fn size(pointer: *mut c_void) -> c_int {
        c_int::try_from(unsafe { mimalloc::mi_usable_size(pointer) }).unwrap_or(c_int::MAX)
    }

    unsafe extern "C" fn round_up(size: c_int) -> c_int {
        c_int::try_from(mimalloc::mi_good_size(usize::try_from(size).unwrap_or(0))).unwrap_or(size)
    }

    unsafe extern "C" fn init(_: *mut c_void) -> c_int {
        ffi::OK
    }

    unsafe extern "C" fn shutdown(_: *mut c_void) {}

    pub(super) fn install() {
        let methods = ffi::sqlite3_mem_methods {
            allocate,
            free,
            reallocate,
            size,
            round_up,
            init,
            shutdown,
            data: core::ptr::null_mut(),
        };
        unsafe {
            ffi::config_memory(ffi::CONFIG_MALLOC, &raw const methods);
        }
    }
}

/// With unfinalized statements `sqlite3_close_v2` only marks the connection and leaves the checkpoint of the
/// write-ahead log to a finalize that never comes, so it is written into the database file here. The busy timeout is
/// set to zero first: the checkpoint waits for readers through the busy handler, and `process.exit()` must not.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__sqliteCheckpointForTermination(db: *mut c_void) {
    let db = db.cast::<ffi::sqlite3>();
    unsafe {
        ffi::sqlite3_busy_timeout(db, 0);
        ffi::sqlite3_wal_checkpoint_v2(
            db,
            core::ptr::null(),
            ffi::CHECKPOINT_TRUNCATE,
            core::ptr::null_mut(),
            core::ptr::null_mut(),
        );
    }
}

/// Closes the connections that the VM of this thread opened, when it ends and script no longer touches them. Not
/// inlined: `--trim` cuts the SQLite feature at this call.
#[unsafe(no_mangle)]
#[inline(never)]
pub extern "C" fn Bun__closeAllSQLiteDatabasesForTermination(_: &JSGlobalObject) {
    bun_removable_features::removable_body!(Sqlite, ReturnDefault, {
        for connection in Connection::open_connections() {
            if connection.in_callback.get() {
                connection.abandon_statements();
            } else if !connection.db.get().is_null() {
                Bun__sqliteCheckpointForTermination(connection.db.get().cast());
                connection.close(true, false);
            }
        }
    })
}

/// The databases that script of a `Bun.ModuleGraph` opened, when that graph is disposed: as `close(true)`. Runs no
/// JavaScript, since the `Database` and its callbacks can be gone.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__closeSQLiteDatabasesOfGraphContext(graph_context: u32) {
    bun_removable_features::removable_body!(Sqlite, ReturnDefault, {
        for connection in Connection::open_connections() {
            if connection.graph_context == graph_context
                && !connection.db.get().is_null()
                && !connection.in_callback.get()
            {
                connection.close(true, false);
            }
        }
    })
}
