//! What a `Database` of `bun:sqlite` keeps in `#handle`, and the functions that `src/js/bun/sqlite.ts` calls with it.
//!
//! What goes to SQLite here is an open connection, a live statement, and text that ends in a NUL.

use core::ffi::{c_char, c_int, c_void};
use std::cell::{Cell, RefCell};
use std::rc::Rc;
use std::sync::atomic::Ordering;

use bstr::ByteSlice;
use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::webcore::DomContext;
use bun_jsc::{ErrorCode, GlobalRef, JsClass};

use crate::jsc::{JSGlobalObject, JSType, JSValue, JsError, JsResult};
use crate::sqlite::bind::{Binder, Parameters, parameter_count};
use crate::sqlite::connection::{Connection, finalize};
use crate::sqlite::error::{c_bytes, create_error, error_of, throw_error_of};
use crate::sqlite::ffi;
use crate::sqlite::functions::{self, Function};
use crate::sqlite::statement::Statement;
use crate::sqlite::value::{has_nul, integer_to_js};

pub(crate) use crate::generated_bindgen::sqlite::js_SQLDatabase as js;

bitflags::bitflags! {
    /// The `kSafeIntegersFlag` and its siblings of `src/js/bun/sqlite.ts`.
    #[derive(Clone, Copy)]
    pub(crate) struct Statements: i32 {
        const SAFE_INTEGERS = 1 << 1;
        const STRICT = 1 << 2;
        const OWNED_BY_DATABASE = 1 << 3;
    }
}

impl Statements {
    fn of(value: JSValue) -> Statements {
        Statements::from_bits_truncate(if value.is_int32() {
            value.to_int32()
        } else {
            0
        })
    }
}

pub struct Database {
    pub(crate) connection: Rc<Connection>,
    pub(crate) global: GlobalRef,
    /// A hook gets the rowid as a BigInt.
    pub(crate) hooks_use_big_int: Cell<bool>,
    /// The name and argument count of each user function. The values of the function at `i` are at `4 * i` in the
    /// `callbacks` field.
    functions: RefCell<Vec<(Vec<u8>, c_int)>>,
    /// The object of this struct, for the update hook. It does not keep the object alive: the hook runs from inside a
    /// statement of the connection, whose object or arguments do.
    pub(crate) value: Cell<JSValue>,
}

impl Database {
    fn create(
        cx: &mut JsScope<'_>,
        db: *mut ffi::sqlite3,
        deserialized_size: usize,
    ) -> JsResult<JSValue> {
        let graph_context = DomContext::owner_of_sqlite_database(&cx.heap);
        let global = cx.global();
        Ok(Database {
            connection: Connection::new(db, deserialized_size, graph_context),
            global: GlobalRef::new(global),
            hooks_use_big_int: Cell::new(false),
            functions: RefCell::new(Vec::new()),
            value: Cell::new(JSValue::ZERO),
        }
        .to_js(global))
    }

    pub(crate) fn estimated_size(&self) -> usize {
        self.connection.extra_memory.load(Ordering::Relaxed)
    }

    /// The index of the function in `callbacks`. One with the same name and argument count is replaced.
    fn function_index(&self, name: &[u8], argument_count: c_int) -> usize {
        let mut functions = self.functions.borrow_mut();
        functions
            .iter()
            .position(|(other, count)| *count == argument_count && other.eq_ignore_ascii_case(name))
            .unwrap_or_else(|| {
                functions.push((name.to_vec(), argument_count));
                functions.len() - 1
            })
    }

    /// After SQLite closed the connection.
    fn drop_callbacks(&self, this_value: JSValue, global: &JSGlobalObject) {
        self.functions.borrow_mut().clear();
        js::callbacks_set_cached(this_value, global, JSValue::ZERO);
        js::insert_hook_set_cached(this_value, global, JSValue::ZERO);
        js::update_hook_set_cached(this_value, global, JSValue::ZERO);
        js::delete_hook_set_cached(this_value, global, JSValue::ZERO);
        js::wrapper_set_cached(this_value, global, JSValue::ZERO);
    }
}

/// The database of `handle`, for a call on a connection that is free.
fn database_of<'a>(
    global: &JSGlobalObject,
    handle: JsLocal<'a>,
) -> JsResult<bun_jsc::WrapperGuard<'a, Database>> {
    let Some(database) = handle.as_class_ref::<Database>() else {
        return Err(global.throw(format_args!("Invalid database handle")));
    };
    database.connection.check_free(global)?;
    Ok(database)
}

impl Connection {
    /// Throws while SQLite runs script from inside a statement. Otherwise finalizes what is left to finalize.
    pub(crate) fn check_free(&self, global: &JSGlobalObject) -> JsResult<()> {
        if self.in_callback.get() {
            return Err(global.throw_type_error(format_args!(
                "This database connection is busy executing a query"
            )));
        }
        if self.has_orphans() {
            self.finalize_orphans(global);
        }
        Ok(())
    }
}

/// The handle of a connection that is open, or the error `message`.
fn open_handle(
    global: &JSGlobalObject,
    connection: &Connection,
    message: &str,
) -> JsResult<*mut ffi::sqlite3> {
    let db = connection.handle();
    if db.is_null() {
        return Err(global.throw(format_args!("{message}")));
    }
    Ok(db)
}

/// `value` as `util.inspect` quotes a string.
fn quoted(value: &str) -> String {
    let quote = if value.contains('\'') { '"' } else { '\'' };
    let mut out = String::from(quote);
    for c in value.chars() {
        match c {
            '\u{8}' => out.push_str("\\b"),
            '\t' => out.push_str("\\t"),
            '\n' => out.push_str("\\n"),
            '\u{c}' => out.push_str("\\f"),
            '\r' => out.push_str("\\r"),
            '\\' => out.push_str("\\\\"),
            c if c == quote => {
                out.push('\\');
                out.push(c);
            }
            c if c < ' ' || ('\u{7f}'..='\u{9f}').contains(&c) => {
                use core::fmt::Write;
                let _ = write!(out, "\\x{:02x}", u32::from(c));
            }
            c => out.push(c),
        }
    }
    out.push(quote);
    out
}

/// For a string that SQLite or `dlopen` reads up to its first NUL: its UTF-8 with that NUL. Throws when that is not
/// the whole string.
fn c_string(global: &JSGlobalObject, argument: &str, value: JSValue) -> JsResult<Vec<u8>> {
    let string = value.to_bun_string(global)?;
    let utf8 = string.to_utf8();
    if has_nul(&utf8) {
        return Err(global
            .err(
                ErrorCode::INVALID_ARG_VALUE,
                format_args!(
                    "The argument '{argument}' must be a string without null bytes. Received {}",
                    quoted(&utf8.to_str_lossy())
                ),
            )
            .throw());
    }
    let mut bytes = Vec::new();
    bytes
        .try_reserve_exact(utf8.len() + 1)
        .map_err(|_| global.throw_out_of_memory())?;
    bytes.extend_from_slice(&utf8);
    bytes.push(0);
    Ok(bytes)
}

/// SQL text that ends in a NUL: SQLite parses it in place, and copies any other text once for each prepare.
pub(crate) struct NulTerminated(Vec<u8>);

impl NulTerminated {
    pub(crate) fn new(global: &JSGlobalObject, string: JSValue) -> JsResult<NulTerminated> {
        let view = string.to_js_string_view(global)?;
        let utf8 = view.to_utf8();
        let mut bytes = Vec::new();
        bytes
            .try_reserve_exact(utf8.len() + 1)
            .map_err(|_| global.throw_out_of_memory())?;
        bytes.extend_from_slice(&utf8);
        bytes.push(0);
        Ok(NulTerminated(bytes))
    }

    /// Without the NUL.
    pub(crate) fn len(&self) -> usize {
        self.0.len() - 1
    }

    /// The text from `offset`, which is at most `len()`.
    fn at(&self, offset: usize) -> *const c_char {
        self.0[offset..].as_ptr().cast()
    }
}

/// The rows that a statement which can write changed itself: not those of its triggers and foreign key actions.
/// `sqlite3_changes64` keeps the count of an earlier statement when this one counted nothing.
pub(crate) fn changes_since(db: *mut ffi::sqlite3, total_before: i64) -> i64 {
    unsafe {
        if ffi::sqlite3_total_changes64(db) == total_before {
            0
        } else {
            ffi::sqlite3_changes64(db)
        }
    }
}

/// Puts `changes` and `lastInsertRowid` into the array `tuple`.
pub(crate) fn put_changes(
    global: &JSGlobalObject,
    tuple: JSValue,
    db: *mut ffi::sqlite3,
    changes: i64,
    safe_integers: bool,
) -> JsResult<()> {
    if !tuple.is_array() {
        return Ok(());
    }
    let rowid = unsafe { ffi::sqlite3_last_insert_rowid(db) };
    let rowid = integer_to_js(global, rowid, safe_integers)?;
    tuple.put_index(global, 0, JSValue::js_number(changes as f64))?;
    tuple.put_index(global, 1, rowid)
}

/// Finalizes a statement that nothing else has, when dropped.
struct Transient(*mut ffi::sqlite3_stmt);

impl Drop for Transient {
    fn drop(&mut self) {
        finalize(self.0, true);
    }
}

fn is_skipped(byte: u8) -> bool {
    matches!(byte, b' ' | b';' | b'\t'..=b'\r')
}

/// Runs the statements of `sql` from `head` on. The first of them gets `bindings`. Returns how many rows they changed,
/// or `None` when there is no statement. `db.run()` has always run a statement that nothing was bound to with NULL;
/// `refuse_parameters` throws instead of running it.
///
/// A `close()` during binding leaves the statement that is running to finish the `sqlite3_close_v2` when it is
/// finalized. A NUL inside the text ends the loop.
pub(crate) fn run_statements(
    global: &JSGlobalObject,
    connection: &Connection,
    db: *mut ffi::sqlite3,
    sql: &NulTerminated,
    mut head: usize,
    bindings: Option<(JSValue, Statements)>,
    refuse_parameters: bool,
) -> JsResult<Option<i64>> {
    let mut changes = None;
    loop {
        while head < sql.len() && is_skipped(sql.0[head]) {
            head += 1;
        }
        if head == sql.len() {
            break;
        }

        let mut statement = Transient(core::ptr::null_mut());
        let mut tail: *const c_char = core::ptr::null();
        let mut status = unsafe {
            ffi::sqlite3_prepare_v3(db, sql.at(head), -1, 0, &mut statement.0, &mut tail)
        };

        if status == ffi::OK && !statement.0.is_null() {
            if refuse_parameters && parameter_count(statement.0) > 0 {
                return Err(global.throw(format_args!(
                    "Only the first statement of a SQLite query can have parameters"
                )));
            }

            if changes.is_none()
                && let Some((values, flags)) = bindings
                && !values.is_undefined_or_null()
            {
                let parameters = Parameters::new(flags.contains(Statements::STRICT));
                Binder {
                    global,
                    connection,
                    stmt: statement.0,
                    statement: None,
                    parameters: &parameters,
                    safe_integers: flags.contains(Statements::SAFE_INTEGERS),
                }
                .bind(values, false)?;
            }

            let (can_write, total_before) = unsafe {
                let can_write = ffi::sqlite3_stmt_readonly(statement.0) == 0;
                (
                    can_write,
                    if can_write {
                        ffi::sqlite3_total_changes64(db)
                    } else {
                        0
                    },
                )
            };

            loop {
                bun_jsc::bindgen::JsHeap::from_global(global).check_termination()?;
                status = unsafe { ffi::sqlite3_step(statement.0) };
                if status != ffi::ROW {
                    break;
                }
            }

            if status == ffi::DONE {
                status = ffi::OK;
                let count = if can_write {
                    changes_since(db, total_before)
                } else {
                    0
                };
                changes = Some(changes.unwrap_or(0) + count);
            }
        }

        if status != ffi::OK {
            if global.has_exception() {
                return Err(JsError::Thrown);
            }
            return Err(match error_of(global, db, head) {
                Ok(error) => global.throw_value(error),
                Err(error) => error,
            });
        }

        if tail == sql.at(head) {
            break;
        }
        head = tail as usize - sql.at(0) as usize;
    }
    if global.has_exception() {
        return Err(JsError::Thrown);
    }
    Ok(changes)
}

/// Loads SQLite, which the first call with `dlopen` does, and configures it. Before the first `sqlite3_open_v2`.
fn load_sqlite(global: &JSGlobalObject) -> JsResult<()> {
    #[cfg(bun_dlopen_sqlite)]
    {
        unsafe extern "C" {
            safe fn Bun__loadSQLite(message: &mut bun_core::String) -> bool;
        }
        let mut message = bun_core::String::EMPTY;
        if !Bun__loadSQLite(&mut message) {
            return Err(global.throw(format_args!("{message}")));
        }
    }
    #[cfg(not(bun_dlopen_sqlite))]
    let _ = global;
    crate::sqlite::connection::Bun__initializeSQLite();
    Ok(())
}

/// `sqlite3_db_config` of every connection.
fn configure(db: *mut ffi::sqlite3) {
    unsafe {
        ffi::db_config(db, ffi::DBCONFIG_ENABLE_LOAD_EXTENSION, 1);
        ffi::db_config(db, ffi::DBCONFIG_DEFENSIVE, 1);
    }
}

/// Closes a connection that no `Connection` owns yet, when dropped.
struct Opening(*mut ffi::sqlite3);

impl Opening {
    fn finish(mut self) -> *mut ffi::sqlite3 {
        core::mem::replace(&mut self.0, core::ptr::null_mut())
    }
}

impl Drop for Opening {
    fn drop(&mut self) {
        unsafe { ffi::sqlite3_close_v2(self.0) };
    }
}

pub(crate) fn open<'a>(
    cx: &mut JsScope<'a>,
    path: JsLocal<'a>,
    flags: Option<JsLocal<'a>>,
) -> JsResult<JSValue> {
    let global = cx.global();
    let path = path.to_js();
    if !path.is_string_literal() {
        return Err(global.throw(format_args!("Expected string")));
    }
    load_sqlite(global)?;
    let path = c_string(global, "filename", path)?;
    let mut open_flags = ffi::OPEN_READWRITE | ffi::OPEN_CREATE;
    if let Some(flags) = flags {
        let flags = flags.to_js();
        if !flags.is_number() {
            return Err(global.throw(format_args!("Expected number")));
        }
        open_flags = flags.coerce::<i32>(global)?;
    }

    let mut db = Opening(core::ptr::null_mut());
    let status = unsafe {
        ffi::sqlite3_open_v2(
            path.as_ptr().cast(),
            &mut db.0,
            open_flags,
            core::ptr::null(),
        )
    };
    if status != ffi::OK {
        return Err(throw_error_of(global, db.0));
    }
    unsafe { ffi::sqlite3_extended_result_codes(db.0, 1) };
    configure(db.0);
    Database::create(cx, db.finish(), 0)
}

/// The image goes into memory of SQLite with 20 bytes of slack, since SQLite can read a few bytes past the end of a
/// malformed one. SQLite opens no image in WAL mode, since there is no log in memory, so both versions of the format
/// are set to 1 as its manual says. With `SQLITE_DESERIALIZE_FREEONCLOSE`, SQLite frees the image also when
/// `sqlite3_deserialize` fails.
pub(crate) fn deserialize<'a>(
    cx: &mut JsScope<'a>,
    serialized: JsLocal<'a>,
    deserialize_flags: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    let flags = ffi::DESERIALIZE_FREEONCLOSE
        | ffi::DESERIALIZE_RESIZEABLE
        | deserialize_flags.to_js().coerce::<i32>(global)? as u32;

    let view = serialized
        .to_js()
        .as_array_buffer(global)
        .filter(|buffer| buffer.typed_array_type != JSType::ArrayBuffer);
    let Some(view) = view else {
        return Err(global.throw(format_args!("Expected Uint8Array or Buffer")));
    };
    if view.is_detached() {
        return Err(global.throw(format_args!("TypedArray is detached")));
    }
    load_sqlite(global)?;

    let image = view.byte_slice();
    if image.is_empty() {
        return Err(global.throw(format_args!("ArrayBuffer must not be empty")));
    }
    const SLACK: usize = 20;
    let length = image.len();
    let data = unsafe { ffi::sqlite3_malloc64((length + SLACK) as u64) }.cast::<u8>();
    if data.is_null() {
        return Err(global.throw(format_args!("Failed to allocate memory")));
    }
    let copy = unsafe {
        data.copy_from_nonoverlapping(image.as_ptr(), length);
        data.add(length).write_bytes(0, SLACK);
        core::slice::from_raw_parts_mut(data, length)
    };

    if length > 19 && copy.starts_with(b"SQLite format 3\0") {
        for version in &mut copy[18..20] {
            if *version == 2 {
                *version = 1;
            }
        }
    }

    let mut db = Opening(core::ptr::null_mut());
    let opened = unsafe {
        ffi::sqlite3_open_v2(
            c":memory:".as_ptr(),
            &mut db.0,
            ffi::OPEN_READWRITE | ffi::OPEN_CREATE,
            core::ptr::null(),
        )
    };
    if opened != ffi::OK {
        unsafe { ffi::sqlite3_free(data.cast()) };
        return Err(global.throw(format_args!("Failed to open SQLite")));
    }
    configure(db.0);

    let status = unsafe {
        ffi::sqlite3_deserialize(
            db.0,
            c"main".as_ptr(),
            data,
            length as i64,
            (length + SLACK) as i64,
            flags,
        )
    };
    match status {
        ffi::OK => Database::create(cx, db.finish(), length + SLACK),
        ffi::BUSY => Err(global.throw(format_args!("SQLITE_BUSY"))),
        ffi::ERROR => Err(global.throw(format_args!("unable to deserialize database"))),
        status => {
            let message = unsafe { c_bytes(ffi::sqlite3_errstr(status)) };
            Err(global.throw(format_args!("{}", message.as_bstr())))
        }
    }
}

/// Frees what `sqlite3_serialize` allocated.
unsafe extern "C" fn free_serialized(pointer: *mut c_void, _: *mut c_void) {
    unsafe { ffi::sqlite3_free(pointer) };
}

/// The handle is read after the name: a `toString()` of the user can close the database. The `Buffer` takes over the
/// memory of SQLite.
pub(crate) fn serialize<'a>(
    cx: &mut JsScope<'a>,
    handle: JsLocal<'a>,
    name: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    let database = database_of(global, handle)?;
    let name = c_string(global, "name", name.to_js())?;
    if name.len() == 1 {
        return Err(global.throw(format_args!("Expected attached database name")));
    }
    let db = open_handle(
        global,
        &database.connection,
        "Can't do this on a closed database",
    )?;
    let mut length: i64 = -1;
    let data = unsafe { ffi::sqlite3_serialize(db, name.as_ptr().cast(), &mut length, 0) };
    if data.is_null() && length != 0 {
        return Err(global.throw(format_args!("Out of memory")));
    }
    let length = usize::try_from(length).unwrap_or(0);
    unsafe { JSValue::create_buffer_with_deallocator(global, data, length, free_serialized) }
}

pub(crate) fn load_extension<'a>(
    cx: &mut JsScope<'a>,
    handle: JsLocal<'a>,
    extension: JsLocal<'a>,
    entry_point: JsLocal<'a>,
) -> JsResult<()> {
    let global = cx.global();
    let database = database_of(global, handle)?;
    let extension = extension.to_js();
    if !extension.is_string_literal() {
        return Err(global.throw_type_error(format_args!("Expected string")));
    }
    let path = c_string(global, "extension", extension)?;
    let entry_point = entry_point.to_js();
    let entry_point = if entry_point.is_string_literal() {
        Some(c_string(global, "entryPoint", entry_point)?).filter(|name| name.len() > 1)
    } else {
        None
    };
    let db = open_handle(
        global,
        &database.connection,
        "Can't do this on a closed database",
    )?;
    if unsafe { ffi::sqlite3_compileoption_used(c"SQLITE_OMIT_LOAD_EXTENSION".as_ptr()) } != 0 {
        return Err(global.throw(format_args!(
            "This build of sqlite3 does not support dynamic extension loading"
        )));
    }

    let mut message: *mut c_char = core::ptr::null_mut();
    let status = unsafe {
        ffi::sqlite3_load_extension(
            db,
            path.as_ptr().cast(),
            entry_point
                .as_ref()
                .map_or(core::ptr::null(), |name| name.as_ptr().cast()),
            &mut message,
        )
    };
    let result = if status == ffi::OK {
        Ok(())
    } else {
        let text = unsafe {
            c_bytes(if message.is_null() {
                ffi::sqlite3_errmsg(db)
            } else {
                message
            })
        };
        Err(global.throw(format_args!("{}", text.as_bstr())))
    };
    unsafe { ffi::sqlite3_free(message.cast()) };
    result
}

/// `Database.setCustomSQLite()`. False where SQLite is linked in.
pub(crate) fn set_custom_sqlite<'a>(cx: &mut JsScope<'a>, path: JsLocal<'a>) -> JsResult<bool> {
    let global = cx.global();
    let path = path.to_js();
    if !path.is_string_literal() {
        return Err(global.throw(format_args!("Expected SQLite path")));
    }
    let path = c_string(global, "path", path)?;
    #[cfg(bun_dlopen_sqlite)]
    {
        unsafe extern "C" {
            fn Bun__setCustomSQLite(path: *const c_char, message: *mut bun_core::String) -> bool;
        }
        let mut message = bun_core::String::EMPTY;
        if !unsafe { Bun__setCustomSQLite(path.as_ptr().cast(), &mut message) } {
            return Err(global.throw(format_args!("{message}")));
        }
        crate::sqlite::connection::Bun__initializeSQLite();
        Ok(true)
    }
    #[cfg(not(bun_dlopen_sqlite))]
    {
        let _ = path;
        Ok(false)
    }
}

pub(crate) fn is_in_transaction<'a>(cx: &mut JsScope<'a>, handle: JsLocal<'a>) -> JsResult<bool> {
    let global = cx.global();
    let database = database_of(global, handle)?;
    let db = open_handle(global, &database.connection, "Database has closed")?;
    Ok(unsafe { ffi::sqlite3_get_autocommit(db) } == 0)
}

pub(crate) fn handle_number<'a>(cx: &mut JsScope<'a>, handle: JsLocal<'a>) -> JsResult<JSValue> {
    let database = database_of(cx.global(), handle)?;
    Ok(JSValue::js_number(database.connection.handle_number as f64))
}

/// Nothing to do if already closed. `close(true)` after `close(false)` still finalizes what was kept.
pub(crate) fn close<'a>(cx: &mut JsScope<'a>, handle: JsLocal<'a>, force: bool) -> JsResult<()> {
    let global = cx.global();
    let database = database_of(global, handle)?;
    let connection = &database.connection;
    if connection.is_released() || (connection.is_closed() && !force) {
        return Ok(());
    }
    let status = connection.close(force, true);
    if connection.is_released() {
        database.drop_callbacks(handle.to_js(), global);
    }
    if status != ffi::OK {
        let message = unsafe { c_bytes(ffi::sqlite3_errstr(status)) };
        return Err(global.throw(format_args!("{}", message.as_bstr())));
    }
    Ok(())
}

pub(crate) fn run<'a>(
    cx: &mut JsScope<'a>,
    handle: JsLocal<'a>,
    internal_flags: JsLocal<'a>,
    changes: JsLocal<'a>,
    sql: JsLocal<'a>,
    bindings: JsLocal<'a>,
) -> JsResult<()> {
    let global = cx.global();
    let database = database_of(global, handle)?;
    let db = open_handle(global, &database.connection, "Database has closed")?;
    let sql = sql.to_js();
    if !sql.is_string_literal() {
        return Err(global.throw(format_args!("Expected SQL string")));
    }
    let sql = NulTerminated::new(global, sql)?;
    if sql.len() == 0 {
        return Err(global.throw(format_args!("SQL string mustn't be blank")));
    }
    let flags = Statements::of(internal_flags.to_js());
    let changed = run_statements(
        global,
        &database.connection,
        db,
        &sql,
        0,
        Some((bindings.to_js(), flags)),
        false,
    )?;
    let Some(changed) = changed else {
        return Err(global.throw(format_args!(
            "Query contained no valid SQL statement; likely empty query."
        )));
    };
    put_changes(
        global,
        changes.to_js(),
        db,
        changed,
        flags.contains(Statements::SAFE_INTEGERS),
    )
}

/// A statement whose values cannot be bound is finalized at once: nobody gets it, and left to the collector it would
/// keep the file open after `db.close()`.
pub(crate) fn prepare<'a>(
    cx: &mut JsScope<'a>,
    handle: JsLocal<'a>,
    sql: JsLocal<'a>,
    bindings: JsLocal<'a>,
    prepare_flags: JsLocal<'a>,
    internal_flags: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    let database = database_of(global, handle)?;
    let sql = sql.to_js();
    if !sql.is_string_literal() {
        return Err(global.throw(format_args!("Expected SQL string")));
    }
    let db = database.connection.handle();
    if db.is_null() {
        return Err(global.throw_value(
            global.create_range_error_instance(format_args!("Cannot use a closed database")),
        ));
    }
    let invalid = || {
        global
            .throw_value(global.create_range_error_instance(format_args!("Invalid SQL statement")))
    };
    let sql = NulTerminated::new(global, sql)?;
    if sql.len() == 0 {
        return Err(invalid());
    }

    let mut flags = ffi::PREPARE_PERSISTENT;
    let prepare_flags = prepare_flags.to_js();
    if prepare_flags.is_number() {
        let requested = prepare_flags.coerce::<i32>(global)?;
        flags = match u32::try_from(requested) {
            Ok(requested) if requested <= ffi::PREPARE_ALL_FLAGS => requested,
            _ => {
                return Err(global.throw_value(
                    global.create_range_error_instance(format_args!("Invalid prepare flags")),
                ));
            }
        };
    }

    let mut statement: *mut ffi::sqlite3_stmt = core::ptr::null_mut();
    let status = unsafe {
        ffi::sqlite3_prepare_v3(
            db,
            sql.at(0),
            -1,
            flags,
            &mut statement,
            core::ptr::null_mut(),
        )
    };
    if status != ffi::OK {
        if global.has_exception() {
            finalize(statement, true);
            return Err(JsError::Thrown);
        }
        return Err(throw_error_of(global, db));
    }
    if statement.is_null() {
        return Err(invalid());
    }

    let (value, owner) = Statement::create(
        global,
        handle.to_js(),
        database.connection.clone(),
        statement,
        Statements::of(internal_flags.to_js()),
    );
    let bindings = bindings.to_js();
    if !bindings.is_undefined() {
        let Some(created) = value.as_class_ref::<Statement>() else {
            return Ok(value);
        };
        if let Err(error) = created.binder(global, statement).bind(bindings, true) {
            created.connection().finalize_statement(&owner);
            return Err(error);
        }
    }
    Ok(value)
}

/// SQLite reads the argument without a null check, so it gets -1, which is "query" for the opcodes that read and
/// write, unless the caller gave one. A typed array of at least 8 bytes is passed as it is: what it means is up to the
/// caller, as in SQLite. For the two opcodes that give a string, SQLite allocates it and it is freed here.
pub(crate) fn file_control<'a>(
    cx: &mut JsScope<'a>,
    handle: JsLocal<'a>,
    name: JsLocal<'a>,
    op: JsLocal<'a>,
    argument: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    let database = database_of(global, handle)?;
    let op = op.to_js();
    if !op.is_number() {
        return Err(global.throw(format_args!("Expected number")));
    }
    let op = op.coerce::<i32>(global)?;
    let db = database.connection.handle();
    if db.is_null() {
        return Ok(JSValue::UNDEFINED);
    }

    let name = name.to_js();
    let name = if name.is_string_literal() {
        Some(c_string(global, "zDbName", name)?)
    } else {
        None
    };

    let mut scratch: i64 = -1;
    let scratch_pointer: *mut c_void = (&raw mut scratch).cast();
    let mut pointer = scratch_pointer;
    let argument = argument.to_js();
    let mut view = None;
    if argument.is_number() {
        let value = argument.coerce::<i32>(global)?;
        unsafe { scratch_pointer.cast::<i64>().write(i64::from(value)) };
    } else if let Some(buffer) = argument
        .as_array_buffer(global)
        .filter(|buffer| buffer.typed_array_type != JSType::ArrayBuffer)
    {
        if buffer.is_detached() {
            return Err(global.throw(format_args!("TypedArray is detached")));
        }
        let bytes = view.insert(buffer).byte_slice_mut();
        if bytes.len() < size_of::<i64>() {
            return Err(global.throw(format_args!("TypedArray must be at least 8 bytes")));
        }
        pointer = bytes.as_mut_ptr().cast();
    } else if argument.is_undefined_or_null() {
        if op == ffi::FCNTL_SET_LOCKPROXYFILE {
            pointer = core::ptr::null_mut();
        }
    } else {
        return Err(global.throw(format_args!(
            "Expected result to be a number, null or a TypedArray"
        )));
    }

    let name = name
        .as_ref()
        .map_or(core::ptr::null(), |name| name.as_ptr().cast());
    let status;
    if pointer == scratch_pointer && (op == ffi::FCNTL_VFSNAME || op == ffi::FCNTL_TEMPFILENAME) {
        let mut string: *mut c_char = core::ptr::null_mut();
        status = unsafe { ffi::sqlite3_file_control(db, name, op, (&raw mut string).cast()) };
        unsafe { ffi::sqlite3_free(string.cast()) };
    } else {
        status = unsafe { ffi::sqlite3_file_control(db, name, op, pointer) };
    }

    if status == ffi::ERROR {
        return Err(throw_error_of(global, db));
    }
    Ok(JSValue::js_number(f64::from(status)))
}

/// `db.function()`: (handle, name, argumentCount, flags, safeIntegers, function). `db.aggregate()`: (handle, name,
/// argumentCount, flags, safeIntegers, start, step, inverse, result).
pub(crate) fn define_function<'a>(
    cx: &mut JsScope<'a>,
    handle: JsLocal<'a>,
    name: JsLocal<'a>,
    argument_count: JsLocal<'a>,
    function_flags: JsLocal<'a>,
    safe_integers: JsLocal<'a>,
    function_or_start: JsLocal<'a>,
    step: Option<JsLocal<'a>>,
    inverse: Option<JsLocal<'a>>,
    result: Option<JsLocal<'a>>,
) -> JsResult<()> {
    let global = cx.global();
    let database = database_of(global, handle)?;

    let is_aggregate = step.is_some();
    let callback = |value: Option<JsLocal<'a>>| {
        value
            .map(JsLocal::to_js)
            .filter(|value| value.is_callable())
            .unwrap_or(JSValue::UNDEFINED)
    };
    let function = callback(if is_aggregate {
        step
    } else {
        Some(function_or_start)
    });
    let (name, argument_count, function_flags) =
        (name.to_js(), argument_count.to_js(), function_flags.to_js());
    if !name.is_string_literal()
        || !argument_count.is_int32()
        || !function_flags.is_int32()
        || function.is_undefined()
    {
        return Err(
            global.throw_type_error(format_args!("Expected a name, two integers and a function"))
        );
    }

    let text = name.to_bun_string(global)?;
    let c_name = c_string(global, "name", name)?;
    let argument_count = argument_count.to_int32();
    let flags = c_int::from(ffi::UTF8)
        | (function_flags.to_int32() & (ffi::DETERMINISTIC | ffi::DIRECTONLY));
    let db = open_handle(global, &database.connection, "Database has closed")?;

    let values = if is_aggregate {
        [
            function,
            function_or_start.to_js(),
            callback(inverse),
            callback(result),
        ]
    } else {
        [
            function,
            JSValue::UNDEFINED,
            JSValue::UNDEFINED,
            JSValue::UNDEFINED,
        ]
    };
    let key = c_name[..c_name.len() - 1].to_vec();
    let index = database.function_index(&key, argument_count);

    let this_value = handle.to_js();
    let callbacks = match js::callbacks_get_cached(this_value) {
        Some(callbacks) => callbacks,
        None => {
            let callbacks = JSValue::create_empty_array(global, 0)?;
            js::callbacks_set_cached(this_value, global, callbacks);
            callbacks
        }
    };

    let status = functions::create(
        db,
        &c_name,
        argument_count,
        flags,
        Function {
            global: database.global,
            database: this_value,
            connection: Rc::as_ptr(&database.connection),
            name: text,
            first_slot: index as u32 * 4,
            safe_integers: safe_integers.to_js() == JSValue::TRUE,
        },
        is_aggregate.then(|| !values[2].is_undefined()),
    );
    if status != ffi::OK {
        let has_message = unsafe { ffi::sqlite3_errcode(db) } & 0xff == status & 0xff;
        let error = if has_message {
            error_of(global, db, 0)?
        } else {
            let message = unsafe { c_bytes(ffi::sqlite3_errstr(status)) };
            create_error(global, status, message, -1)?
        };
        return Err(global.throw_value(error));
    }

    for (slot, value) in (index as u32 * 4..).zip(values) {
        callbacks.put_index(global, slot, value)?;
    }
    Ok(())
}

/// The arguments of `updateHook` and `setUpdateHook`: which of the three hooks.
fn hook_operation(global: &JSGlobalObject, operation: JSValue) -> JsResult<c_int> {
    let known = operation
        .is_int32()
        .then(|| operation.to_int32())
        .filter(|&operation| {
            matches!(
                operation,
                ffi::INSERT_OPERATION | ffi::UPDATE_OPERATION | ffi::DELETE_OPERATION
            )
        });
    known.ok_or_else(|| {
        global.throw_type_error(format_args!(
            "Expected SQLITE_INSERT, SQLITE_UPDATE or SQLITE_DELETE"
        ))
    })
}

pub(crate) fn update_hook<'a>(
    cx: &mut JsScope<'a>,
    handle: JsLocal<'a>,
    operation: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    database_of(global, handle)?;
    let operation = hook_operation(global, operation.to_js())?;
    Ok(functions::hook_of(handle.to_js(), operation).unwrap_or(JSValue::NULL))
}

pub(crate) fn set_update_hook<'a>(
    cx: &mut JsScope<'a>,
    handle: JsLocal<'a>,
    operation: JsLocal<'a>,
    hook: JsLocal<'a>,
    wrapper: JsLocal<'a>,
    internal_flags: JsLocal<'a>,
) -> JsResult<()> {
    let global = cx.global();
    let database = database_of(global, handle)?;
    let operation = hook_operation(global, operation.to_js())?;
    let hook = hook.to_js();
    if !hook.is_undefined_or_null() && !hook.is_callable() {
        return Err(global.throw_type_error(format_args!("Expected a function or null")));
    }
    let db = open_handle(global, &database.connection, "Database has closed")?;

    let this_value = handle.to_js();
    let hook = if hook.is_callable() {
        hook
    } else {
        JSValue::ZERO
    };
    match operation {
        ffi::INSERT_OPERATION => js::insert_hook_set_cached(this_value, global, hook),
        ffi::UPDATE_OPERATION => js::update_hook_set_cached(this_value, global, hook),
        _ => js::delete_hook_set_cached(this_value, global, hook),
    }
    let has_hook = [
        ffi::INSERT_OPERATION,
        ffi::UPDATE_OPERATION,
        ffi::DELETE_OPERATION,
    ]
    .into_iter()
    .any(|operation| functions::hook_of(this_value, operation).is_some());
    let wrapper = wrapper.to_js();
    js::wrapper_set_cached(
        this_value,
        global,
        if has_hook && wrapper.is_object() {
            wrapper
        } else {
            JSValue::ZERO
        },
    );
    database
        .hooks_use_big_int
        .set(Statements::of(internal_flags.to_js()).contains(Statements::SAFE_INTEGERS));
    let data: *const Database = &*database;
    database.value.set(this_value);
    functions::set_update_hook(db, has_hook.then_some(data));
    if has_hook {
        database.connection.has_update_hook.set(true);
    }
    Ok(())
}
