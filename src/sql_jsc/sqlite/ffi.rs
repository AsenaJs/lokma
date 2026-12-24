//! The part of SQLite's C API that `bun:sqlite` calls. SQLite is linked in. With `--cfg=bun_dlopen_sqlite` it is
//! called through the function pointers of `lazy_sqlite3.h` instead, which `node:sqlite` shares.
//!
//! Every function has the contract of the SQLite function of the same name.

use core::ffi::{c_char, c_int, c_uchar, c_uint, c_void};

#[repr(C)]
pub(crate) struct sqlite3 {
    _opaque: [u8; 0],
}
#[repr(C)]
pub(crate) struct sqlite3_stmt {
    _opaque: [u8; 0],
}
#[repr(C)]
pub(crate) struct sqlite3_value {
    _opaque: [u8; 0],
}
#[repr(C)]
pub(crate) struct sqlite3_context {
    _opaque: [u8; 0],
}
#[repr(C)]
pub(crate) struct sqlite3_backup {
    _opaque: [u8; 0],
}
#[repr(C)]
pub(crate) struct sqlite3_session {
    _opaque: [u8; 0],
}
#[repr(C)]
pub(crate) struct sqlite3_changeset_iter {
    _opaque: [u8; 0],
}

#[repr(C)]
pub(crate) struct sqlite3_mem_methods {
    pub allocate: unsafe extern "C" fn(c_int) -> *mut c_void,
    pub free: unsafe extern "C" fn(*mut c_void),
    pub reallocate: unsafe extern "C" fn(*mut c_void, c_int) -> *mut c_void,
    pub size: unsafe extern "C" fn(*mut c_void) -> c_int,
    pub round_up: unsafe extern "C" fn(c_int) -> c_int,
    pub init: unsafe extern "C" fn(*mut c_void) -> c_int,
    pub shutdown: unsafe extern "C" fn(*mut c_void),
    pub data: *mut c_void,
}

pub(crate) type Destructor = Option<unsafe extern "C" fn(*mut c_void)>;
pub(crate) type ScalarFunction =
    Option<unsafe extern "C" fn(*mut sqlite3_context, c_int, *mut *mut sqlite3_value)>;
pub(crate) type FinalFunction = Option<unsafe extern "C" fn(*mut sqlite3_context)>;
pub(crate) type UpdateHook =
    Option<unsafe extern "C" fn(*mut c_void, c_int, *const c_char, *const c_char, i64)>;
pub(crate) type Authorizer = Option<
    unsafe extern "C" fn(
        *mut c_void,
        c_int,
        *const c_char,
        *const c_char,
        *const c_char,
        *const c_char,
    ) -> c_int,
>;
pub(crate) type Trace =
    Option<unsafe extern "C" fn(c_uint, *mut c_void, *mut c_void, *mut c_void) -> c_int>;
pub(crate) type ExecCallback =
    Option<unsafe extern "C" fn(*mut c_void, c_int, *mut *mut c_char, *mut *mut c_char) -> c_int>;
pub(crate) type ChangesetFilter =
    Option<unsafe extern "C" fn(*mut c_void, *const c_char) -> c_int>;
pub(crate) type ChangesetConflict =
    Option<unsafe extern "C" fn(*mut c_void, c_int, *mut sqlite3_changeset_iter) -> c_int>;

pub(crate) const OK: c_int = 0;
pub(crate) const ERROR: c_int = 1;
pub(crate) const ABORT: c_int = 4;
pub(crate) const BUSY: c_int = 5;
pub(crate) const LOCKED: c_int = 6;
pub(crate) const NOMEM: c_int = 7;
pub(crate) const DENY: c_int = 1;
pub(crate) const IGNORE: c_int = 2;
pub(crate) const CHANGESET_ABORT: c_int = 2;
pub(crate) const TRACE_PROFILE: c_uint = 2;
pub(crate) const ROW: c_int = 100;
pub(crate) const DONE: c_int = 101;

pub(crate) const INTEGER: c_int = 1;
pub(crate) const FLOAT: c_int = 2;
pub(crate) const TEXT: c_int = 3;
pub(crate) const BLOB: c_int = 4;
pub(crate) const NULL: c_int = 5;

pub(crate) const OPEN_READWRITE: c_int = 2;
pub(crate) const OPEN_CREATE: c_int = 4;
pub(crate) const OPEN_READONLY: c_int = 1;
pub(crate) const OPEN_URI: c_int = 0x40;
pub(crate) const PREPARE_PERSISTENT: c_uint = 1;
pub(crate) const PREPARE_ALL_FLAGS: c_uint = 1 | 2 | 4;
pub(crate) const DESERIALIZE_FREEONCLOSE: c_uint = 1;
pub(crate) const DESERIALIZE_RESIZEABLE: c_uint = 2;
pub(crate) const DBCONFIG_ENABLE_FKEY: c_int = 1002;
pub(crate) const DBCONFIG_ENABLE_LOAD_EXTENSION: c_int = 1005;
pub(crate) const DBCONFIG_DQS_DML: c_int = 1013;
pub(crate) const DBCONFIG_DQS_DDL: c_int = 1014;
pub(crate) const DBCONFIG_DEFENSIVE: c_int = 1010;
pub(crate) const CONFIG_MULTITHREAD: c_int = 2;
#[cfg(not(bun_asan))]
pub(crate) const CONFIG_MALLOC: c_int = 4;
pub(crate) const CONFIG_MEMSTATUS: c_int = 9;
#[cfg(not(bun_asan))]
pub(crate) const CONFIG_LOOKASIDE: c_int = 13;
pub(crate) const STMTSTATUS_REPREPARE: c_int = 5;
pub(crate) const STMTSTATUS_RUN: c_int = 6;
pub(crate) const STMTSTATUS_MEMUSED: c_int = 99;
pub(crate) const CHECKPOINT_TRUNCATE: c_int = 3;
pub(crate) const UTF8: c_uchar = 1;
pub(crate) const DETERMINISTIC: c_int = 0x800;
pub(crate) const DIRECTONLY: c_int = 0x80000;
pub(crate) const FCNTL_SET_LOCKPROXYFILE: c_int = 3;
pub(crate) const FCNTL_VFSNAME: c_int = 12;
pub(crate) const FCNTL_TEMPFILENAME: c_int = 16;
pub(crate) const DELETE_OPERATION: c_int = 9;
pub(crate) const INSERT_OPERATION: c_int = 18;
pub(crate) const UPDATE_OPERATION: c_int = 23;

/// `SQLITE_TRANSIENT`: SQLite copies the bytes before the call returns.
pub(crate) fn transient() -> Destructor {
    unsafe { core::mem::transmute::<isize, Destructor>(-1) }
}

/// Declares each function, or with `dlopen` a wrapper that calls through the pointer of `lazy_sqlite3.h`, which is set
/// when the library is loaded and not written again.
macro_rules! sqlite_api {
    ($( fn $name:ident = $lazy:ident ($($arg:ident: $ty:ty),* $(,)?) $(-> $ret:ty)?; )*) => {
        #[cfg(not(bun_dlopen_sqlite))]
        unsafe extern "C" {
            $( pub(crate) fn $name($($arg: $ty),*) $(-> $ret)?; )*
        }

        $(
            #[cfg(bun_dlopen_sqlite)]
            pub(crate) unsafe fn $name($($arg: $ty),*) $(-> $ret)? {
                unsafe extern "C" {
                    static mut $lazy: Option<unsafe extern "C" fn($($ty),*) $(-> $ret)?>;
                }
                unsafe {
                    (&raw const $lazy)
                        .read()
                        .expect("SQLite is loaded before its first call")($($arg),*)
                }
            }
        )*
    };
}

sqlite_api! {
    fn sqlite3_open_v2 = lazy_sqlite3_open_v2(filename: *const c_char, db: *mut *mut sqlite3, flags: c_int, vfs: *const c_char) -> c_int;
    fn sqlite3_close_v2 = lazy_sqlite3_close_v2(db: *mut sqlite3) -> c_int;
    fn sqlite3_busy_timeout = lazy_sqlite3_busy_timeout(db: *mut sqlite3, milliseconds: c_int) -> c_int;
    fn sqlite3_wal_checkpoint_v2 = lazy_sqlite3_wal_checkpoint_v2(db: *mut sqlite3, name: *const c_char, mode: c_int, log: *mut c_int, checkpointed: *mut c_int) -> c_int;
    fn sqlite3_extended_result_codes = lazy_sqlite3_extended_result_codes(db: *mut sqlite3, on: c_int) -> c_int;
    fn sqlite3_load_extension = lazy_sqlite3_load_extension(db: *mut sqlite3, file: *const c_char, entry: *const c_char, message: *mut *mut c_char) -> c_int;
    fn sqlite3_compileoption_used = lazy_sqlite3_compileoption_used(name: *const c_char) -> c_int;
    fn sqlite3_file_control = lazy_sqlite3_file_control(db: *mut sqlite3, name: *const c_char, op: c_int, argument: *mut c_void) -> c_int;
    fn sqlite3_get_autocommit = lazy_sqlite3_get_autocommit(db: *mut sqlite3) -> c_int;
    fn sqlite3_malloc64 = lazy_sqlite3_malloc64(size: u64) -> *mut c_void;
    fn sqlite3_free = lazy_sqlite3_free(pointer: *mut c_void);
    fn sqlite3_serialize = lazy_sqlite3_serialize(db: *mut sqlite3, schema: *const c_char, size: *mut i64, flags: c_uint) -> *mut c_uchar;
    fn sqlite3_deserialize = lazy_sqlite3_deserialize(db: *mut sqlite3, schema: *const c_char, data: *mut c_uchar, size: i64, capacity: i64, flags: c_uint) -> c_int;
    fn sqlite3_prepare_v3 = lazy_sqlite3_prepare_v3(db: *mut sqlite3, sql: *const c_char, length: c_int, flags: c_uint, statement: *mut *mut sqlite3_stmt, tail: *mut *const c_char) -> c_int;
    fn sqlite3_step = lazy_sqlite3_step(statement: *mut sqlite3_stmt) -> c_int;
    fn sqlite3_reset = lazy_sqlite3_reset(statement: *mut sqlite3_stmt) -> c_int;
    fn sqlite3_finalize = lazy_sqlite3_finalize(statement: *mut sqlite3_stmt) -> c_int;
    fn sqlite3_sql = lazy_sqlite3_sql(statement: *mut sqlite3_stmt) -> *const c_char;
    fn sqlite3_expanded_sql = lazy_sqlite3_expanded_sql(statement: *mut sqlite3_stmt) -> *mut c_char;
    fn sqlite3_db_handle = lazy_sqlite3_db_handle(statement: *mut sqlite3_stmt) -> *mut sqlite3;
    fn sqlite3_stmt_readonly = lazy_sqlite3_stmt_readonly(statement: *mut sqlite3_stmt) -> c_int;
    fn sqlite3_stmt_busy = lazy_sqlite3_stmt_busy(statement: *mut sqlite3_stmt) -> c_int;
    fn sqlite3_stmt_status = lazy_sqlite3_stmt_status(statement: *mut sqlite3_stmt, op: c_int, reset: c_int) -> c_int;
    fn sqlite3_bind_parameter_count = lazy_sqlite3_bind_parameter_count(statement: *mut sqlite3_stmt) -> c_int;
    fn sqlite3_bind_parameter_name = lazy_sqlite3_bind_parameter_name(statement: *mut sqlite3_stmt, index: c_int) -> *const c_char;
    fn sqlite3_clear_bindings = lazy_sqlite3_clear_bindings(statement: *mut sqlite3_stmt) -> c_int;
    fn sqlite3_bind_null = lazy_sqlite3_bind_null(statement: *mut sqlite3_stmt, index: c_int) -> c_int;
    fn sqlite3_bind_int64 = lazy_sqlite3_bind_int64(statement: *mut sqlite3_stmt, index: c_int, value: i64) -> c_int;
    fn sqlite3_bind_double = lazy_sqlite3_bind_double(statement: *mut sqlite3_stmt, index: c_int, value: f64) -> c_int;
    fn sqlite3_bind_text64 = lazy_sqlite3_bind_text64(statement: *mut sqlite3_stmt, index: c_int, text: *const c_char, length: u64, destructor: Destructor, encoding: c_uchar) -> c_int;
    fn sqlite3_bind_blob64 = lazy_sqlite3_bind_blob64(statement: *mut sqlite3_stmt, index: c_int, bytes: *const c_void, length: u64, destructor: Destructor) -> c_int;
    fn sqlite3_column_count = lazy_sqlite3_column_count(statement: *mut sqlite3_stmt) -> c_int;
    fn sqlite3_column_name = lazy_sqlite3_column_name(statement: *mut sqlite3_stmt, column: c_int) -> *const c_char;
    fn sqlite3_column_decltype = lazy_sqlite3_column_decltype(statement: *mut sqlite3_stmt, column: c_int) -> *const c_char;
    fn sqlite3_column_type = lazy_sqlite3_column_type(statement: *mut sqlite3_stmt, column: c_int) -> c_int;
    fn sqlite3_column_int64 = lazy_sqlite3_column_int64(statement: *mut sqlite3_stmt, column: c_int) -> i64;
    fn sqlite3_column_double = lazy_sqlite3_column_double(statement: *mut sqlite3_stmt, column: c_int) -> f64;
    fn sqlite3_column_text = lazy_sqlite3_column_text(statement: *mut sqlite3_stmt, column: c_int) -> *const c_uchar;
    fn sqlite3_column_blob = lazy_sqlite3_column_blob(statement: *mut sqlite3_stmt, column: c_int) -> *const c_void;
    fn sqlite3_column_bytes = lazy_sqlite3_column_bytes(statement: *mut sqlite3_stmt, column: c_int) -> c_int;
    fn sqlite3_errmsg = lazy_sqlite3_errmsg(db: *mut sqlite3) -> *const c_char;
    fn sqlite3_errstr = lazy_sqlite3_errstr(code: c_int) -> *const c_char;
    fn sqlite3_errcode = lazy_sqlite3_errcode(db: *mut sqlite3) -> c_int;
    fn sqlite3_extended_errcode = lazy_sqlite3_extended_errcode(db: *mut sqlite3) -> c_int;
    fn sqlite3_error_offset = lazy_sqlite3_error_offset(db: *mut sqlite3) -> c_int;
    fn sqlite3_changes64 = lazy_sqlite3_changes64(db: *mut sqlite3) -> i64;
    fn sqlite3_total_changes64 = lazy_sqlite3_total_changes64(db: *mut sqlite3) -> i64;
    fn sqlite3_last_insert_rowid = lazy_sqlite3_last_insert_rowid(db: *mut sqlite3) -> i64;
    fn sqlite3_update_hook = lazy_sqlite3_update_hook(db: *mut sqlite3, hook: UpdateHook, data: *mut c_void) -> *mut c_void;
    fn sqlite3_create_function_v2 = lazy_sqlite3_create_function_v2(db: *mut sqlite3, name: *const c_char, arguments: c_int, flags: c_int, data: *mut c_void, function: ScalarFunction, step: ScalarFunction, finish: FinalFunction, destroy: Destructor) -> c_int;
    fn sqlite3_create_window_function = lazy_sqlite3_create_window_function(db: *mut sqlite3, name: *const c_char, arguments: c_int, flags: c_int, data: *mut c_void, step: ScalarFunction, finish: FinalFunction, value: FinalFunction, inverse: ScalarFunction, destroy: Destructor) -> c_int;
    fn sqlite3_user_data = lazy_sqlite3_user_data(context: *mut sqlite3_context) -> *mut c_void;
    fn sqlite3_aggregate_context = lazy_sqlite3_aggregate_context(context: *mut sqlite3_context, size: c_int) -> *mut c_void;
    fn sqlite3_value_type = lazy_sqlite3_value_type(value: *mut sqlite3_value) -> c_int;
    fn sqlite3_value_int64 = lazy_sqlite3_value_int64(value: *mut sqlite3_value) -> i64;
    fn sqlite3_value_double = lazy_sqlite3_value_double(value: *mut sqlite3_value) -> f64;
    fn sqlite3_value_text = lazy_sqlite3_value_text(value: *mut sqlite3_value) -> *const c_uchar;
    fn sqlite3_value_blob = lazy_sqlite3_value_blob(value: *mut sqlite3_value) -> *const c_void;
    fn sqlite3_value_bytes = lazy_sqlite3_value_bytes(value: *mut sqlite3_value) -> c_int;
    fn sqlite3_result_null = lazy_sqlite3_result_null(context: *mut sqlite3_context);
    fn sqlite3_result_int64 = lazy_sqlite3_result_int64(context: *mut sqlite3_context, value: i64);
    fn sqlite3_result_double = lazy_sqlite3_result_double(context: *mut sqlite3_context, value: f64);
    fn sqlite3_result_text64 = lazy_sqlite3_result_text64(context: *mut sqlite3_context, text: *const c_char, length: u64, destructor: Destructor, encoding: c_uchar);
    fn sqlite3_result_blob64 = lazy_sqlite3_result_blob64(context: *mut sqlite3_context, bytes: *const c_void, length: u64, destructor: Destructor);
    fn sqlite3_result_error = lazy_sqlite3_result_error(context: *mut sqlite3_context, message: *const c_char, length: c_int);
    fn sqlite3_libversion = lazy_sqlite3_libversion() -> *const c_char;
    fn sqlite3_exec = lazy_sqlite3_exec(db: *mut sqlite3, sql: *const c_char, callback: ExecCallback, data: *mut c_void, message: *mut *mut c_char) -> c_int;
    fn sqlite3_db_filename = lazy_sqlite3_db_filename(db: *mut sqlite3, name: *const c_char) -> *const c_char;
    fn sqlite3_limit = lazy_sqlite3_limit(db: *mut sqlite3, id: c_int, value: c_int) -> c_int;
    fn sqlite3_sleep = lazy_sqlite3_sleep(milliseconds: c_int) -> c_int;
    fn sqlite3_set_authorizer = lazy_sqlite3_set_authorizer(db: *mut sqlite3, authorizer: Authorizer, data: *mut c_void) -> c_int;
    fn sqlite3_trace_v2 = lazy_sqlite3_trace_v2(db: *mut sqlite3, mask: c_uint, callback: Trace, data: *mut c_void) -> c_int;
    fn sqlite3_bind_parameter_index = lazy_sqlite3_bind_parameter_index(statement: *mut sqlite3_stmt, name: *const c_char) -> c_int;
    fn sqlite3_column_origin_name = lazy_sqlite3_column_origin_name(statement: *mut sqlite3_stmt, column: c_int) -> *const c_char;
    fn sqlite3_column_database_name = lazy_sqlite3_column_database_name(statement: *mut sqlite3_stmt, column: c_int) -> *const c_char;
    fn sqlite3_column_table_name = lazy_sqlite3_column_table_name(statement: *mut sqlite3_stmt, column: c_int) -> *const c_char;
    fn sqlite3_backup_init = lazy_sqlite3_backup_init(destination: *mut sqlite3, destination_name: *const c_char, source: *mut sqlite3, source_name: *const c_char) -> *mut sqlite3_backup;
    fn sqlite3_backup_step = lazy_sqlite3_backup_step(backup: *mut sqlite3_backup, pages: c_int) -> c_int;
    fn sqlite3_backup_remaining = lazy_sqlite3_backup_remaining(backup: *mut sqlite3_backup) -> c_int;
    fn sqlite3_backup_pagecount = lazy_sqlite3_backup_pagecount(backup: *mut sqlite3_backup) -> c_int;
    fn sqlite3_backup_finish = lazy_sqlite3_backup_finish(backup: *mut sqlite3_backup) -> c_int;
    fn sqlite3session_create = lazy_sqlite3session_create(db: *mut sqlite3, name: *const c_char, session: *mut *mut sqlite3_session) -> c_int;
    fn sqlite3session_attach = lazy_sqlite3session_attach(session: *mut sqlite3_session, table: *const c_char) -> c_int;
    fn sqlite3session_changeset = lazy_sqlite3session_changeset(session: *mut sqlite3_session, size: *mut c_int, changeset: *mut *mut c_void) -> c_int;
    fn sqlite3session_patchset = lazy_sqlite3session_patchset(session: *mut sqlite3_session, size: *mut c_int, patchset: *mut *mut c_void) -> c_int;
    fn sqlite3session_delete = lazy_sqlite3session_delete(session: *mut sqlite3_session);
    fn sqlite3changeset_apply = lazy_sqlite3changeset_apply(db: *mut sqlite3, size: c_int, changeset: *mut c_void, filter: ChangesetFilter, conflict: ChangesetConflict, data: *mut c_void) -> c_int;
}

macro_rules! variadic {
    ($name:ident = $lazy:ident, ($($ty:ty),*), ($($argument:expr),*)) => {{
        #[cfg(not(bun_dlopen_sqlite))]
        {
            unsafe extern "C" {
                fn $name($(_: $ty,)* ...) -> c_int;
            }
            $name($($argument),*)
        }
        #[cfg(bun_dlopen_sqlite)]
        {
            unsafe extern "C" {
                static mut $lazy: Option<unsafe extern "C" fn($($ty,)* ...) -> c_int>;
            }
            (&raw const $lazy)
                .read()
                .expect("SQLite is loaded before its first call")($($argument),*)
        }
    }};
}

/// `sqlite3_config` for an option without arguments.
pub(crate) unsafe fn config(op: c_int) -> c_int {
    unsafe { variadic!(sqlite3_config = lazy_sqlite3_config, (c_int), (op)) }
}

/// `sqlite3_config` for an option with two integers.
#[cfg(not(bun_asan))]
pub(crate) unsafe fn config_integers(op: c_int, first: c_int, second: c_int) -> c_int {
    unsafe {
        variadic!(
            sqlite3_config = lazy_sqlite3_config,
            (c_int),
            (op, first, second)
        )
    }
}

/// `sqlite3_config` for an option with one integer.
pub(crate) unsafe fn config_integer(op: c_int, value: c_int) -> c_int {
    unsafe { variadic!(sqlite3_config = lazy_sqlite3_config, (c_int), (op, value)) }
}

/// `sqlite3_config(SQLITE_CONFIG_MALLOC, ..)`.
#[cfg(not(bun_asan))]
pub(crate) unsafe fn config_memory(op: c_int, methods: *const sqlite3_mem_methods) -> c_int {
    unsafe { variadic!(sqlite3_config = lazy_sqlite3_config, (c_int), (op, methods)) }
}

/// `sqlite3_db_config` for a switch.
pub(crate) unsafe fn db_config(db: *mut sqlite3, op: c_int, on: c_int) -> c_int {
    unsafe {
        variadic!(
            sqlite3_db_config = lazy_sqlite3_db_config,
            (*mut sqlite3, c_int),
            (db, op, on, core::ptr::null_mut::<c_int>())
        )
    }
}
