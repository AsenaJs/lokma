//! `DatabaseSync`, and what its statements, sessions and tag stores share with it.
//!
//! A database closes while a call on it is running: it reads as closed at once, and the outermost call takes the
//! connection down when it returns, since one of its statements may be stepping.

use core::ffi::{c_char, c_int, c_uint, c_void};
use std::cell::{Cell, RefCell};
use std::collections::BTreeMap;
use std::rc::{Rc, Weak};
use std::sync::atomic::{AtomicU64, Ordering};

use bstr::ByteSlice;
use bun_jsc::bindgen::{JsHeap, JsLocal, JsScope, JsStructure, JsWrapper};
use bun_jsc::diagnostics_channel::{self, DiagnosticsHook};
use bun_jsc::webcore::DomContext;
use bun_jsc::{ErrorCode, GlobalRef, UnrootedValue};

use crate::jsc::{JSGlobalObject, JSType, JSValue, JsError, JsResult};
use crate::node_sqlite::error::{
    coded, error_object, invalid_argument, invalid_state, throw_code, throw_database_error,
    throw_result,
};
use crate::node_sqlite::functions::{self, Function};
use crate::node_sqlite::session::{Session, SessionRecord};
use crate::node_sqlite::statement::{Flags, Handle, StatementSync};
use crate::node_sqlite::tag_store::SQLTagStore;
use crate::sqlite::connection::{
    Flag, commits_when_finalized, finalize, report_exception, script_is_forbidden,
    while_script_is_forbidden,
};
use crate::sqlite::database::{NulTerminated, Opening, load_sqlite};
use crate::sqlite::error::{c_bytes, text_to_js};
use crate::sqlite::ffi;

pub(crate) use crate::generated_bindgen::node_sqlite::js_DatabaseSync as js;

/// The names of `db.limits`, at the index that is their `SQLITE_LIMIT_*`.
const LIMITS: [&str; 11] = [
    "length",
    "sqlLength",
    "column",
    "exprDepth",
    "compoundSelect",
    "vdbeOp",
    "functionArg",
    "attach",
    "likePatternLength",
    "variableNumber",
    "triggerDepth",
];

struct Configuration {
    read_only: bool,
    foreign_keys: bool,
    double_quoted_strings: bool,
    defensive: bool,
    allow_extension: bool,
    timeout: c_int,
    limits: [Option<c_int>; LIMITS.len()],
    statements: Flags,
}

impl Default for Configuration {
    fn default() -> Self {
        Configuration {
            read_only: false,
            foreign_keys: true,
            double_quoted_strings: false,
            defensive: true,
            allow_extension: false,
            timeout: 0,
            limits: [None; LIMITS.len()],
            statements: Flags::default(),
        }
    }
}

struct FinishedQuery {
    sql: Vec<u8>,
    nanoseconds: i64,
}

pub(crate) struct Core {
    pub(crate) global: GlobalRef,
    /// The `DatabaseSync` object, which marks the callbacks. It reads as empty as soon as the object is gone, which is
    /// before the finalizer runs: the thread can end in between. It does not keep the object alive: SQLite calls script
    /// from inside a call whose object or arguments do.
    pub(crate) object: UnrootedValue,
    location: Vec<u8>,
    configuration: Configuration,
    db: Cell<*mut ffi::sqlite3>,
    /// The connection between a `close()` and the end of the outermost call.
    deferred: Cell<*mut ffi::sqlite3>,
    busy_depth: Cell<u32>,
    load_extension_is_on: Cell<bool>,
    statements: RefCell<BTreeMap<u64, Rc<Handle>>>,
    next_statement: Cell<u64>,
    /// Statements that nothing owns any more and whose commit would call the authorizer. The next outermost call
    /// finalizes them, or whatever closes the connection does.
    orphans: RefCell<Vec<*mut ffi::sqlite3_stmt>>,
    sessions: RefCell<Vec<Rc<SessionRecord>>>,
    /// The name and argument count of each user function. The values of the function at `i` are at `4 * i` in the
    /// `callbacks` field.
    functions: RefCell<Vec<(Vec<u8>, c_int)>>,
    has_authorizer: Cell<bool>,
    /// Node publishes from inside of `sqlite3_step()`. That would drop a pending exception, so these wait for their
    /// call to return.
    finished_queries: RefCell<Vec<FinishedQuery>>,
    is_traced: Cell<bool>,
    is_finalizing: Cell<bool>,
    is_publishing: Cell<bool>,
    id: u64,
    /// The `Bun.ModuleGraph` context whose script opened the connection, or 0.
    graph_context: Cell<u32>,
}

thread_local! {
    static OPEN_DATABASES: RefCell<BTreeMap<u64, Weak<Core>>> = const { RefCell::new(BTreeMap::new()) };
}

fn open_databases() -> Vec<Rc<Core>> {
    OPEN_DATABASES.with_borrow(|databases| databases.values().filter_map(Weak::upgrade).collect())
}

fn unregister(id: u64) {
    let _ = OPEN_DATABASES.try_with(|databases| {
        databases.borrow_mut().remove(&id);
    });
}

/// SAFETY: `sqlite3_trace_v2` calls it, with the `Core` of [`Core::trace_if_subscribed`].
unsafe extern "C" fn did_finish_query(
    _: c_uint,
    core: *mut c_void,
    statement: *mut c_void,
    nanoseconds: *mut c_void,
) -> c_int {
    if script_is_forbidden() {
        return 0;
    }
    let core = unsafe { &*core.cast::<Core>() };
    if core.is_finalizing.get() {
        return 0;
    }
    let statement = statement.cast::<ffi::sqlite3_stmt>();
    let (sql, nanoseconds) = unsafe {
        let expanded = ffi::sqlite3_expanded_sql(statement);
        let sql = if expanded.is_null() {
            c_bytes(ffi::sqlite3_sql(statement)).to_vec()
        } else {
            c_bytes(expanded).to_vec()
        };
        ffi::sqlite3_free(expanded.cast());
        (sql, *nanoseconds.cast::<i64>())
    };
    core.finished_queries
        .borrow_mut()
        .push(FinishedQuery { sql, nanoseconds });
    0
}

impl Core {
    fn new(global: &JSGlobalObject, location: Vec<u8>, configuration: Configuration) -> Rc<Core> {
        static NEXT_ID: AtomicU64 = AtomicU64::new(0);
        Rc::new(Core {
            global: GlobalRef::new(global),
            object: UnrootedValue::new(JSValue::ZERO),
            location,
            configuration,
            db: Cell::new(core::ptr::null_mut()),
            deferred: Cell::new(core::ptr::null_mut()),
            busy_depth: Cell::new(0),
            load_extension_is_on: Cell::new(false),
            statements: RefCell::new(BTreeMap::new()),
            next_statement: Cell::new(0),
            orphans: RefCell::new(Vec::new()),
            sessions: RefCell::new(Vec::new()),
            functions: RefCell::new(Vec::new()),
            has_authorizer: Cell::new(false),
            finished_queries: RefCell::new(Vec::new()),
            is_traced: Cell::new(false),
            is_finalizing: Cell::new(false),
            is_publishing: Cell::new(false),
            id: NEXT_ID.fetch_add(1, Ordering::Relaxed),
            graph_context: Cell::new(0),
        })
    }

    /// Null when the database is not open.
    pub(crate) fn handle(&self) -> *mut ffi::sqlite3 {
        self.db.get()
    }

    pub(crate) fn is_open(&self) -> bool {
        !self.db.get().is_null()
    }

    pub(crate) fn require_open(&self, global: &JSGlobalObject) -> JsResult<*mut ffi::sqlite3> {
        let db = self.db.get();
        if db.is_null() {
            return Err(invalid_state(global, "database is not open"));
        }
        Ok(db)
    }

    pub(crate) fn is_busy(&self) -> bool {
        self.busy_depth.get() > 0
    }

    pub(crate) fn is_publishing(&self) -> bool {
        self.is_publishing.get()
    }

    pub(crate) fn statement_flags(&self) -> Flags {
        self.configuration.statements
    }

    fn open(self: &Rc<Self>, global: &JSGlobalObject) -> JsResult<()> {
        if !self.db.get().is_null() || !self.deferred.get().is_null() {
            return Err(invalid_state(global, "database is already open"));
        }
        load_sqlite(global)?;
        let configuration = &self.configuration;
        let flags = ffi::OPEN_URI
            | if configuration.read_only {
                ffi::OPEN_READONLY
            } else {
                ffi::OPEN_READWRITE | ffi::OPEN_CREATE
            };
        let mut location = self.location.clone();
        location.push(0);

        let mut db = Opening(core::ptr::null_mut());
        let status = unsafe {
            ffi::sqlite3_open_v2(location.as_ptr().cast(), &mut db.0, flags, core::ptr::null())
        };
        if status != ffi::OK {
            return Err(if db.0.is_null() {
                throw_code(global, status)
            } else {
                throw_database_error(global, db.0)
            });
        }

        let set = |option: c_int, on: bool| unsafe {
            ffi::db_config(db.0, option, c_int::from(on))
        };
        set(ffi::DBCONFIG_DQS_DML, configuration.double_quoted_strings);
        set(ffi::DBCONFIG_DQS_DDL, configuration.double_quoted_strings);
        for (option, on) in [
            (ffi::DBCONFIG_ENABLE_FKEY, configuration.foreign_keys),
            (ffi::DBCONFIG_DEFENSIVE, configuration.defensive),
        ] {
            let status = set(option, on);
            if status != ffi::OK {
                return Err(throw_result(global, db.0, status));
            }
        }
        for (id, limit) in configuration.limits.iter().enumerate() {
            if let Some(limit) = limit {
                unsafe { ffi::sqlite3_limit(db.0, id as c_int, *limit) };
            }
        }
        let status = unsafe { ffi::sqlite3_busy_timeout(db.0, configuration.timeout) };
        if status != ffi::OK {
            return Err(throw_result(global, db.0, status));
        }
        if configuration.allow_extension {
            let status = set(ffi::DBCONFIG_ENABLE_LOAD_EXTENSION, true);
            if status != ffi::OK {
                return Err(throw_result(global, db.0, status));
            }
        }
        self.load_extension_is_on.set(configuration.allow_extension);

        self.db.set(db.finish());
        self.graph_context.set(DomContext::owner_of_sqlite_database(
            JsHeap::from_global(global),
        ));
        OPEN_DATABASES.with_borrow_mut(|databases| {
            databases.insert(self.id, Rc::downgrade(self));
        });
        Ok(())
    }

    /// `may_call_script` is false while the collector sweeps and when the process ends.
    pub(crate) fn close(&self, may_call_script: bool) {
        let db = self.db.replace(core::ptr::null_mut());
        if db.is_null() {
            return;
        }
        self.deferred.set(db);
        if !self.is_busy() {
            self.finish_close(may_call_script);
        }
    }

    /// Finalizing can call the `xFinal` of an aggregate, which runs script. The depth keeps a call that this makes on
    /// the database from coming back here.
    fn finish_close(&self, may_call_script: bool) {
        self.busy_depth.set(self.busy_depth.get() + 1);
        self.finalize_statements(may_call_script);
        self.busy_depth.set(self.busy_depth.get() - 1);
        self.delete_sessions();
        let db = self.deferred.replace(core::ptr::null_mut());
        while_script_is_forbidden(!may_call_script, || unsafe { ffi::sqlite3_close_v2(db) });
        self.is_traced.set(false);
        self.has_authorizer.set(false);
        unregister(self.id);
        self.functions.borrow_mut().clear();
        let object = self.object.get();
        if !object.is_empty() {
            js::callbacks_set_cached(object, &self.global, JSValue::ZERO);
            js::authorizer_set_cached(object, &self.global, JSValue::ZERO);
        }
    }

    /// `process.exit()` in a callback: `sqlite3_step` stays on the stack, so nothing may call into SQLite.
    fn abandon(&self) {
        self.db.set(core::ptr::null_mut());
        self.deferred.set(core::ptr::null_mut());
        for handle in self.statements.borrow().values() {
            handle.stmt.set(core::ptr::null_mut());
        }
        self.statements.borrow_mut().clear();
        self.orphans.borrow_mut().clear();
        for session in self.sessions.borrow_mut().drain(..) {
            session.abandon();
        }
        unregister(self.id);
    }

    pub(crate) fn add_statement(&self, handle: Rc<Handle>) -> u64 {
        let id = self.next_statement.get();
        self.next_statement.set(id + 1);
        self.statements.borrow_mut().insert(id, handle);
        id
    }

    fn take_statement(&self) -> Option<Rc<Handle>> {
        self.statements
            .borrow_mut()
            .pop_first()
            .map(|(_, handle)| handle)
    }

    fn take_orphan(&self) -> Option<*mut ffi::sqlite3_stmt> {
        self.orphans.borrow_mut().pop()
    }

    fn finalize_statements(&self, may_call_script: bool) {
        let was_finalizing = self.is_finalizing.replace(true);
        while let Some(handle) = self.take_statement() {
            finalize(handle.stmt.replace(core::ptr::null_mut()), may_call_script);
        }
        while let Some(statement) = self.take_orphan() {
            finalize(statement, may_call_script);
        }
        self.is_finalizing.set(was_finalizing);
    }

    /// An exception that a callback throws here is unrelated to the call that is running, so it is reported.
    fn finalize_orphans(&self, global: &JSGlobalObject) {
        let was_finalizing = self.is_finalizing.replace(true);
        while let Some(statement) = self.take_orphan() {
            finalize(statement, true);
            if global.has_exception() {
                report_exception(global);
            }
        }
        self.is_finalizing.set(was_finalizing);
    }

    /// The statement of `id` has no owner any more: its object was collected.
    pub(crate) fn release_statement(&self, id: u64) {
        let Some(handle) = self.statements.borrow_mut().remove(&id) else {
            return;
        };
        let statement = handle.stmt.replace(core::ptr::null_mut());
        if self.has_authorizer.get() && commits_when_finalized(statement) {
            self.orphans.borrow_mut().push(statement);
        } else {
            finalize(statement, false);
        }
    }

    /// `statement.close()`
    pub(crate) fn finalize_statement(&self, id: u64) {
        let Some(handle) = self.statements.borrow_mut().remove(&id) else {
            return;
        };
        let was_finalizing = self.is_finalizing.replace(true);
        finalize(handle.stmt.replace(core::ptr::null_mut()), true);
        self.is_finalizing.set(was_finalizing);
    }

    pub(crate) fn add_session(&self, session: Rc<SessionRecord>) {
        self.sessions.borrow_mut().push(session);
    }

    pub(crate) fn forget_session(&self, session: &Rc<SessionRecord>) {
        self.sessions
            .borrow_mut()
            .retain(|other| !Rc::ptr_eq(other, session));
    }

    fn delete_sessions(&self) {
        for session in self.sessions.borrow_mut().drain(..) {
            session.lose_database();
        }
    }

    /// A session whose object was collected cannot be deleted then, since that can happen inside `sqlite3_step`.
    fn delete_unowned_sessions(&self) {
        if self.is_busy() {
            return;
        }
        self.sessions
            .borrow_mut()
            .retain(|session| Rc::strong_count(session) > 1);
    }

    fn trace_if_subscribed(&self, global: &JSGlobalObject) {
        let subscribed = diagnostics_channel::hook(global, DiagnosticsHook::SqliteQuery).is_some();
        let db = self.db.get();
        if subscribed == self.is_traced.get() || db.is_null() {
            return;
        }
        self.is_traced.set(subscribed);
        unsafe {
            ffi::sqlite3_trace_v2(
                db,
                if subscribed { ffi::TRACE_PROFILE } else { 0 },
                Some(did_finish_query),
                core::ptr::from_ref(self).cast_mut().cast(),
            )
        };
    }

    fn publish_finished_queries(&self, global: &JSGlobalObject) {
        let queries = core::mem::take(&mut *self.finished_queries.borrow_mut());
        if global.has_pending_termination_exception() {
            return;
        }
        let pending = global.try_take_exception();
        let publishing = Flag::set(&self.is_publishing, true);
        for query in queries {
            let _scope = bun_jsc::ValueScope::open();
            let Some(hook) = diagnostics_channel::hook(global, DiagnosticsHook::SqliteQuery) else {
                break;
            };
            let published = text_to_js(global, &query.sql).and_then(|sql| {
                let arguments = [
                    sql,
                    self.object.get(),
                    JSValue::js_number(query.nanoseconds as f64),
                ];
                hook.call_for_running_script(global, JSValue::UNDEFINED, &arguments)
            });
            if published.is_err() {
                if global.has_pending_termination_exception() {
                    return;
                }
                report_exception(global);
            }
        }
        drop(publishing);
        if let Some(pending) = pending {
            let _ = global.throw_value(pending);
        }
    }

    /// Every call that can run script runs in here. A callback can close the database, so `body` looks whether it is
    /// open after this has started. What a callback of the deferred close throws, the call throws.
    pub(crate) fn busy<'a, R>(
        self: &Rc<Self>,
        cx: &mut JsScope<'a>,
        statement: Option<&Handle>,
        body: impl FnOnce(&mut JsScope<'a>) -> JsResult<R>,
    ) -> JsResult<R> {
        if let Some(statement) = statement {
            statement.busy_depth.set(statement.busy_depth.get() + 1);
        }
        let mut queries_before = self.finished_queries.borrow().len();
        self.delete_unowned_sessions();
        self.busy_depth.set(self.busy_depth.get() + 1);
        if self.busy_depth.get() == 1 && !self.orphans.borrow().is_empty() {
            self.finalize_orphans(cx.global());
        }
        self.trace_if_subscribed(cx.global());

        let result = body(cx);

        self.busy_depth.set(self.busy_depth.get() - 1);
        if !self.is_busy() {
            queries_before = 0;
            if !self.deferred.get().is_null() {
                self.finish_close(true);
            }
        }
        if self.finished_queries.borrow().len() > queries_before {
            match statement {
                Some(statement) => statement.while_stepping(|| {
                    self.publish_finished_queries(cx.global());
                }),
                None => self.publish_finished_queries(cx.global()),
            }
        }
        if let Some(statement) = statement {
            statement.busy_depth.set(statement.busy_depth.get() - 1);
        }
        if result.is_ok() && cx.global().has_exception() {
            return Err(JsError::Thrown);
        }
        result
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

    /// The array that keeps what the user functions call.
    fn callbacks(&self, global: &JSGlobalObject) -> JsResult<JSValue> {
        let object = self.object.get();
        if let Some(callbacks) = js::callbacks_get_cached(object) {
            return Ok(callbacks);
        }
        let callbacks = JSValue::create_empty_array(global, 0)?;
        js::callbacks_set_cached(object, global, callbacks);
        Ok(callbacks)
    }
}

impl Drop for Core {
    fn drop(&mut self) {
        self.close(false);
    }
}

/// Closes the databases of the thread that ends. One that a callback is running in is left alone. Not inlined:
/// `--trim` cuts the SQLite feature at this call.
#[unsafe(no_mangle)]
#[inline(never)]
pub extern "C" fn Bun__closeAllNodeSqliteDatabasesForTermination(_: &JSGlobalObject) {
    bun_removable_features::removable_body!(Sqlite, ReturnDefault, {
        for core in open_databases() {
            if core.is_busy() {
                continue;
            }
            if core.is_open() {
                crate::sqlite::connection::Bun__sqliteCheckpointForTermination(core.handle().cast());
            }
            core.close(false);
        }
    })
}

/// The databases that script of a `Bun.ModuleGraph` opened, when that graph is disposed. Runs no JavaScript.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__closeNodeSqliteDatabasesOfGraphContext(graph_context: u32) {
    bun_removable_features::removable_body!(Sqlite, ReturnDefault, {
        for core in open_databases() {
            if core.graph_context.get() == graph_context {
                core.close(false);
            }
        }
    })
}

/// A value that is an integer in the range of `int`.
pub(crate) fn int_of(value: JSValue) -> Option<c_int> {
    if !value.is_number() {
        return None;
    }
    let number = value.as_number();
    (number.trunc() == number
        && number >= f64::from(c_int::MIN)
        && number <= f64::from(c_int::MAX))
    .then_some(number as c_int)
}

pub(crate) fn read_bool(
    global: &JSGlobalObject,
    options: JSValue,
    name: &str,
    out: &mut bool,
) -> JsResult<()> {
    let Some(value) = options.get(global, name)? else {
        return Ok(());
    };
    if !value.is_boolean() {
        return Err(coded(
            global,
            ErrorCode::INVALID_ARG_TYPE,
            format_args!("The \"options.{name}\" argument must be a boolean."),
        ));
    }
    *out = value.to_boolean();
    Ok(())
}

/// The UTF-8 of `value`, which is a string. `what` names it in the error when it is not one.
pub(crate) fn string_of(
    global: &JSGlobalObject,
    value: JSValue,
    what: &str,
) -> JsResult<NulTerminated> {
    if !value.is_string_literal() {
        return Err(invalid_argument(global, what, "a string"));
    }
    NulTerminated::new(global, value)
}

/// A function that is a member of an options object.
pub(crate) fn optional_function(
    global: &JSGlobalObject,
    options: JSValue,
    name: &str,
) -> JsResult<Option<JSValue>> {
    let value = options.get(global, name)?;
    if value.is_some_and(|value| !value.is_callable()) {
        return Err(invalid_argument(
            global,
            &format!("options.{name}"),
            "a function",
        ));
    }
    Ok(value)
}

fn without_nul(global: &JSGlobalObject, path: &[u8]) -> JsResult<()> {
    if bun_core::strings::contains_char(path, 0) {
        return Err(path_type_error(global));
    }
    Ok(())
}

fn path_type_error(global: &JSGlobalObject) -> JsError {
    coded(
        global,
        ErrorCode::INVALID_ARG_TYPE,
        format_args!(
            "The \"path\" argument must be a string, Uint8Array, or URL without null bytes."
        ),
    )
}

fn url_scheme_error(global: &JSGlobalObject) -> JsError {
    coded(
        global,
        ErrorCode::INVALID_URL_SCHEME,
        format_args!("The URL must be of scheme file:"),
    )
}

/// A path as `new DatabaseSync()` and `backup()` take it. A URL keeps its query: SQLite reads it, as the database is
/// opened with `SQLITE_OPEN_URI`.
pub(crate) fn database_path(global: &JSGlobalObject, value: JSValue) -> JsResult<Vec<u8>> {
    if value.is_string_literal() {
        let view = value.to_js_string_view(global)?;
        let path = view.to_utf8().to_vec();
        without_nul(global, &path)?;
        return Ok(path);
    }
    if let Some(buffer) = value.as_array_buffer(global)
        && buffer.typed_array_type == JSType::Uint8Array
    {
        let path = buffer.byte_slice().to_vec();
        if core::str::from_utf8(&path).is_err() {
            return Err(coded(
                global,
                ErrorCode::INVALID_ARG_VALUE,
                format_args!(
                    "The \"path\" argument must be a Uint8Array containing a valid UTF-8 byte sequence."
                ),
            ));
        }
        without_nul(global, &path)?;
        return Ok(path);
    }
    if value.is_object() {
        let href = value.get(global, "href")?;
        let protocol = value.get(global, "protocol")?;
        if let (Some(href), Some(protocol)) = (href, protocol)
            && href.is_string_literal()
            && protocol.is_string_literal()
        {
            if protocol.to_bun_string(global)?.to_utf8().as_bytes() != b"file:" {
                return Err(url_scheme_error(global));
            }
            let path = href.to_bun_string(global)?.to_utf8().to_vec();
            if !path.starts_with(b"file:") {
                return Err(url_scheme_error(global));
            }
            without_nul(global, &path)?;
            return Ok(path);
        }
    }
    Err(path_type_error(global))
}

fn read_configuration(
    global: &JSGlobalObject,
    options: JSValue,
    configuration: &mut Configuration,
    open: &mut bool,
) -> JsResult<()> {
    if !options.is_object() {
        return Err(invalid_argument(global, "options", "an object"));
    }
    read_bool(global, options, "open", open)?;
    read_bool(global, options, "readOnly", &mut configuration.read_only)?;
    read_bool(
        global,
        options,
        "enableForeignKeyConstraints",
        &mut configuration.foreign_keys,
    )?;
    read_bool(
        global,
        options,
        "enableDoubleQuotedStringLiterals",
        &mut configuration.double_quoted_strings,
    )?;
    read_bool(
        global,
        options,
        "allowExtension",
        &mut configuration.allow_extension,
    )?;
    configuration.statements.read(global, options)?;
    read_bool(global, options, "defensive", &mut configuration.defensive)?;

    if let Some(limits) = options.get(global, "limits")? {
        if !limits.is_object() {
            return Err(invalid_argument(global, "options.limits", "an object"));
        }
        for (id, name) in LIMITS.iter().enumerate() {
            let Some(value) = limits.get(global, name)? else {
                continue;
            };
            let Some(limit) = int_of(value) else {
                return Err(coded(
                    global,
                    ErrorCode::INVALID_ARG_TYPE,
                    format_args!("The \"options.limits.{name}\" argument must be an integer."),
                ));
            };
            if limit < 0 {
                return Err(coded(
                    global,
                    ErrorCode::OUT_OF_RANGE,
                    format_args!("The \"options.limits.{name}\" argument must be non-negative."),
                ));
            }
            configuration.limits[id] = Some(limit);
        }
    }

    if let Some(timeout) = options.get(global, "timeout")? {
        let Some(timeout) = int_of(timeout) else {
            return Err(invalid_argument(global, "options.timeout", "an integer"));
        };
        configuration.timeout = timeout;
    }
    Ok(())
}

/// Frees what `sqlite3_serialize` or a session allocated.
unsafe extern "C" fn free_of_sqlite(pointer: *mut c_void, _: *mut c_void) {
    unsafe { ffi::sqlite3_free(pointer) };
}

/// A `Uint8Array` that takes over `length` bytes that SQLite allocated.
///
/// SAFETY: `data` is null or was allocated by SQLite, has `length` bytes, and nothing else frees it.
pub(crate) unsafe fn adopt_bytes(
    global: &JSGlobalObject,
    data: *mut u8,
    length: usize,
) -> JsResult<JSValue> {
    if data.is_null() || length == 0 {
        unsafe { ffi::sqlite3_free(data.cast()) };
        return bun_jsc::ArrayBuffer::create_uint8_array(global, b"");
    }
    let bytes = unsafe { core::slice::from_raw_parts_mut(data, length) };
    unsafe {
        bun_jsc::ArrayBuffer::from_bytes(bytes, JSType::Uint8Array).to_js_with_context(
            global,
            core::ptr::null_mut(),
            Some(free_of_sqlite),
        )
    }
}

pub struct DatabaseSync {
    pub(crate) core: Rc<Core>,
}

impl Drop for DatabaseSync {
    fn drop(&mut self) {
        let core = &self.core;
        core.object.set(JSValue::ZERO);
        if core.is_busy() {
            core.abandon();
        } else {
            core.close(false);
        }
    }
}

impl DatabaseSync {
    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        structure: JsStructure<'a, Self>,
        path: JsLocal<'a>,
        options: Option<JsLocal<'a>>,
    ) -> JsResult<JsWrapper<'a, Self>> {
        let global = cx.global();
        let location = database_path(global, path.to_js())?;
        let mut configuration = Configuration::default();
        let mut open = true;
        if let Some(options) = options {
            read_configuration(global, options.to_js(), &mut configuration, &mut open)?;
        }

        let core = Core::new(global, location, configuration);
        let this_value = structure.create(&cx.heap, DatabaseSync { core: core.clone() });
        let global = cx.global();
        core.object.set(this_value.to_js());
        let flavor = text_to_js(global, b"node:sqlite")?;
        JSValue::put_to_property_key(
            this_value.to_js(),
            global,
            JSValue::symbol_for(global, b"sqlite-type"),
            flavor,
        )?;
        if open {
            core.open(global)?;
        }
        Ok(this_value)
    }

    pub(crate) fn call<'a>(
        heap: &JsHeap<'a>,
    ) -> bun_jsc::bindgen::Result<'a, JsLocal<'a>> {
        Err(heap.error_with_code(
            ErrorCode::CONSTRUCT_CALL_REQUIRED,
            format_args!("Cannot call constructor without `new`"),
        ))
    }

    pub(crate) fn do_open(&self, cx: &mut JsScope<'_>) -> JsResult<()> {
        self.core.open(cx.global())
    }

    fn close_now(&self, global: &JSGlobalObject) -> JsResult<()> {
        self.core.clone().close(true);
        if global.has_exception() {
            return Err(JsError::Thrown);
        }
        Ok(())
    }

    pub(crate) fn do_close(&self, cx: &mut JsScope<'_>) -> JsResult<()> {
        let global = cx.global();
        self.core.require_open(global)?;
        if self.core.is_publishing() {
            return Err(invalid_state(
                global,
                "database cannot be closed while in a callback",
            ));
        }
        self.close_now(global)
    }

    pub(crate) fn dispose(&self, cx: &mut JsScope<'_>) -> JsResult<()> {
        if self.core.is_open() && !self.core.is_publishing() {
            self.close_now(cx.global())?;
        }
        Ok(())
    }

    pub(crate) fn get_is_open(&self) -> bool {
        self.core.is_open()
    }

    pub(crate) fn get_is_transaction(&self, cx: &mut JsScope<'_>) -> JsResult<JSValue> {
        let db = self.core.require_open(cx.global())?;
        Ok(JSValue::from(unsafe { ffi::sqlite3_get_autocommit(db) } == 0))
    }

    /// The same object for as long as the database object lives.
    pub(crate) fn get_limits<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        unsafe extern "C" {
            safe fn Bun__NodeSqlite__createLimits(
                global: &JSGlobalObject,
                database: JSValue,
            ) -> JSValue;
        }
        let global = cx.global();
        let this_value = this_value.to_js();
        if let Some(limits) = js::limits_get_cached(this_value) {
            return Ok(limits);
        }
        let limits = bun_jsc::from_js_host_call(global, || {
            Bun__NodeSqlite__createLimits(global, this_value)
        })?;
        js::limits_set_cached(this_value, global, limits);
        Ok(limits)
    }

    pub(crate) fn exec<'a>(&self, cx: &mut JsScope<'a>, sql: JsLocal<'a>) -> JsResult<()> {
        let core = self.core.clone();
        core.busy(cx, None, |cx| {
            let global = cx.global();
            core.require_open(global)?;
            let sql = string_of(global, sql.to_js(), "sql")?;
            let db = core.handle();
            let status = unsafe {
                ffi::sqlite3_exec(
                    db,
                    sql.as_ptr(),
                    None,
                    core::ptr::null_mut(),
                    core::ptr::null_mut(),
                )
            };
            if global.has_exception() {
                return Err(JsError::Thrown);
            }
            if status != ffi::OK {
                return Err(throw_database_error(global, db));
            }
            Ok(())
        })
    }

    pub(crate) fn prepare<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        sql: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let core = self.core.clone();
        core.busy(cx, None, |cx| {
            let global = cx.global();
            core.require_open(global)?;
            let sql = string_of(global, sql.to_js(), "sql")?;
            let mut flags = core.statement_flags();
            let options = options.to_js();
            if !options.is_undefined() {
                if !options.is_object() {
                    return Err(invalid_argument(global, "options", "an object"));
                }
                flags.read(global, options)?;
                core.require_open(global)?;
            }
            let statement = StatementSync::prepare(global, &core, &sql, 0)?;
            Ok(StatementSync::create(
                global,
                this_value.to_js(),
                core.clone(),
                statement,
                flags,
            ))
        })
    }

    pub(crate) fn location<'a>(
        &self,
        cx: &mut JsScope<'a>,
        name: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let global = cx.global();
        self.core.require_open(global)?;
        let name = match name.to_js() {
            name if name.is_undefined() => None,
            name => Some(string_of(global, name, "dbName")?),
        };
        let name = name.as_ref().map_or(c"main".as_ptr(), NulTerminated::as_ptr);
        let db = self.core.require_open(global)?;
        let filename = unsafe { c_bytes(ffi::sqlite3_db_filename(db, name)) };
        if filename.is_empty() {
            return Ok(JSValue::NULL);
        }
        text_to_js(global, filename)
    }

    pub(crate) fn enable_load_extension<'a>(
        &self,
        cx: &mut JsScope<'a>,
        allow: JsLocal<'a>,
    ) -> JsResult<()> {
        let global = cx.global();
        let db = self.core.require_open(global)?;
        let allow = allow.to_js();
        if !allow.is_boolean() {
            return Err(invalid_argument(global, "allow", "a boolean"));
        }
        let allow = allow.to_boolean();
        if allow && !self.core.configuration.allow_extension {
            return Err(invalid_state(
                global,
                "Cannot enable extension loading because it was disabled at database creation.",
            ));
        }
        let status = unsafe {
            ffi::db_config(db, ffi::DBCONFIG_ENABLE_LOAD_EXTENSION, c_int::from(allow))
        };
        if status != ffi::OK {
            return Err(throw_result(global, db, status));
        }
        self.core.load_extension_is_on.set(allow);
        Ok(())
    }

    pub(crate) fn enable_defensive<'a>(
        &self,
        cx: &mut JsScope<'a>,
        active: JsLocal<'a>,
    ) -> JsResult<()> {
        let global = cx.global();
        let db = self.core.require_open(global)?;
        let active = active.to_js();
        if !active.is_boolean() {
            return Err(invalid_argument(global, "active", "a boolean"));
        }
        let status = unsafe {
            ffi::db_config(db, ffi::DBCONFIG_DEFENSIVE, c_int::from(active.to_boolean()))
        };
        if status != ffi::OK {
            return Err(throw_result(global, db, status));
        }
        Ok(())
    }

    /// The entry point of the extension can run SQL, which calls the authorizer.
    pub(crate) fn load_extension<'a>(
        &self,
        cx: &mut JsScope<'a>,
        path: JsLocal<'a>,
        entry_point: JsLocal<'a>,
    ) -> JsResult<()> {
        let core = self.core.clone();
        core.busy(cx, None, |cx| {
            let global = cx.global();
            core.require_open(global)?;
            if !core.configuration.allow_extension || !core.load_extension_is_on.get() {
                return Err(invalid_state(global, "extension loading is not allowed"));
            }
            let path = string_of(global, path.to_js(), "path")?;
            let entry_point = match entry_point.to_js() {
                value if value.is_undefined() => None,
                value => Some(string_of(global, value, "entryPoint")?),
            };
            let db = core.require_open(global)?;
            let mut message: *mut c_char = core::ptr::null_mut();
            let status = unsafe {
                ffi::sqlite3_load_extension(
                    db,
                    path.as_ptr(),
                    entry_point
                        .as_ref()
                        .map_or(core::ptr::null(), NulTerminated::as_ptr),
                    &mut message,
                )
            };
            if status == ffi::OK {
                return Ok(());
            }
            let text = unsafe {
                let text = if message.is_null() {
                    c_bytes(ffi::sqlite3_errstr(status))
                } else {
                    c_bytes(message)
                };
                let text = text.to_str_lossy().into_owned();
                ffi::sqlite3_free(message.cast());
                text
            };
            if global.has_exception() {
                return Err(JsError::Thrown);
            }
            Err(coded(
                global,
                ErrorCode::LOAD_SQLITE_EXTENSION,
                format_args!("{text}"),
            ))
        })
    }

    pub(crate) fn function<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &'a [JsLocal<'a>],
    ) -> JsResult<()> {
        let core = self.core.clone();
        core.require_open(cx.global())?;
        core.busy(cx, None, |cx| {
            let global = cx.global();
            let argument = |index: usize| {
                arguments
                    .get(index)
                    .map_or(JSValue::UNDEFINED, |value| value.to_js())
            };
            let name = string_of(global, argument(0), "name")?;
            let function_index = if arguments.len() < 3 { 1 } else { 2 };
            let callback = argument(function_index);

            let mut use_big_int_arguments = false;
            let mut varargs = false;
            let mut deterministic = false;
            let mut direct_only = false;
            if function_index == 2 {
                let options = argument(1);
                if !options.is_object() {
                    return Err(invalid_argument(global, "options", "an object"));
                }
                read_bool(global, options, "useBigIntArguments", &mut use_big_int_arguments)?;
                read_bool(global, options, "varargs", &mut varargs)?;
                read_bool(global, options, "deterministic", &mut deterministic)?;
                read_bool(global, options, "directOnly", &mut direct_only)?;
            }
            if !callback.is_callable() {
                return Err(invalid_argument(global, "function", "a function"));
            }
            let argument_count = if varargs {
                -1
            } else {
                length_of(global, callback)?
            };
            let flags = c_int::from(ffi::UTF8)
                | if deterministic { ffi::DETERMINISTIC } else { 0 }
                | if direct_only { ffi::DIRECTONLY } else { 0 };
            core.define_function(
                global,
                this_value.to_js(),
                &name,
                argument_count,
                flags,
                use_big_int_arguments,
                [callback, JSValue::UNDEFINED, JSValue::UNDEFINED, JSValue::UNDEFINED],
                None,
            )
        })
    }

    pub(crate) fn aggregate<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        name: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<()> {
        let core = self.core.clone();
        core.require_open(cx.global())?;
        core.busy(cx, None, |cx| {
            let global = cx.global();
            let name = string_of(global, name.to_js(), "name")?;
            let options = options.to_js();
            if !options.is_object() {
                return Err(invalid_argument(global, "options", "an object"));
            }
            let start = options.get(global, "start")?.ok_or_else(|| {
                coded(
                    global,
                    ErrorCode::INVALID_ARG_TYPE,
                    format_args!(
                        "The \"options.start\" argument must be a function or a primitive value."
                    ),
                )
            })?;
            let step = options.get(global, "step")?.unwrap_or(JSValue::UNDEFINED);
            if !step.is_callable() {
                return Err(invalid_argument(global, "options.step", "a function"));
            }
            let result = optional_function(global, options, "result")?;

            let mut use_big_int_arguments = false;
            let mut varargs = false;
            let mut direct_only = false;
            read_bool(global, options, "useBigIntArguments", &mut use_big_int_arguments)?;
            read_bool(global, options, "varargs", &mut varargs)?;
            read_bool(global, options, "directOnly", &mut direct_only)?;
            let inverse = optional_function(global, options, "inverse")?;

            let argument_count = if varargs {
                -1
            } else {
                let mut count = length_of(global, step)?.saturating_sub(1).max(0);
                if let Some(inverse) = inverse {
                    count = count.max(length_of(global, inverse)?.saturating_sub(1));
                }
                count
            };
            let flags =
                c_int::from(ffi::UTF8) | if direct_only { ffi::DIRECTONLY } else { 0 };
            core.define_function(
                global,
                this_value.to_js(),
                &name,
                argument_count,
                flags,
                use_big_int_arguments,
                [
                    step,
                    start,
                    inverse.unwrap_or(JSValue::UNDEFINED),
                    result.unwrap_or(JSValue::UNDEFINED),
                ],
                Some(inverse.is_some()),
            )
        })
    }

    pub(crate) fn create_session<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        options: Option<JsLocal<'a>>,
    ) -> JsResult<JSValue> {
        let core = self.core.clone();
        core.require_open(cx.global())?;
        core.busy(cx, None, |cx| {
            let global = cx.global();
            let mut table = None;
            let mut name = None;
            if let Some(options) = options {
                let options = options.to_js();
                if !options.is_object() {
                    return Err(invalid_argument(global, "options", "an object"));
                }
                if let Some(value) = options.get(global, "table")? {
                    table = Some(string_of(global, value, "options.table")?);
                }
                if let Some(value) = options.get(global, "db")? {
                    name = Some(string_of(global, value, "options.db")?);
                }
            }
            let db = core.require_open(global)?;
            let record = SessionRecord::create(global, db, name.as_ref(), table.as_ref())?;
            core.add_session(record.clone());
            Ok(Session::create(global, this_value.to_js(), core.clone(), record))
        })
    }

    pub(crate) fn apply_changeset<'a>(
        &self,
        cx: &mut JsScope<'a>,
        changeset: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let core = self.core.clone();
        core.require_open(cx.global())?;
        core.busy(cx, None, |cx| {
            let global = cx.global();
            let changeset = changeset.to_js();
            let uint8_array = |value: JSValue| {
                value
                    .as_array_buffer(global)
                    .filter(|buffer| buffer.typed_array_type == JSType::Uint8Array)
            };
            if uint8_array(changeset).is_none() {
                return Err(coded(
                    global,
                    ErrorCode::INVALID_ARG_TYPE,
                    format_args!("The \"changeset\" argument must be a Uint8Array."),
                ));
            }

            let mut on_conflict = None;
            let mut filter = None;
            let options = options.to_js();
            if !options.is_undefined() {
                if !options.is_object() {
                    return Err(invalid_argument(global, "options", "an object"));
                }
                on_conflict = optional_function(global, options, "onConflict")?;
                filter = optional_function(global, options, "filter")?;
            }

            let Some(buffer) = uint8_array(changeset).filter(|buffer| !buffer.is_detached()) else {
                return Err(coded(
                    global,
                    ErrorCode::INVALID_ARG_VALUE,
                    format_args!("The \"changeset\" argument must not be detached."),
                ));
            };
            let bytes = buffer.byte_slice();
            if c_int::try_from(bytes.len()).is_err() {
                return Err(coded(
                    global,
                    ErrorCode::OUT_OF_RANGE,
                    format_args!("The \"changeset\" argument is too large for SQLite."),
                ));
            }
            let mut owned = Vec::new();
            owned.try_reserve_exact(bytes.len()).map_err(|_| {
                coded(
                    global,
                    ErrorCode::MEMORY_ALLOCATION_FAILED,
                    format_args!("Failed to allocate memory for changeset"),
                )
            })?;
            owned.extend_from_slice(bytes);

            let db = core.require_open(global)?;
            let status =
                functions::apply_changeset(global, db, &mut owned, on_conflict, filter);
            if global.has_exception() {
                return Err(JsError::Thrown);
            }
            if status == ffi::ABORT {
                return Ok(JSValue::FALSE);
            }
            if status != ffi::OK {
                let message = unsafe { c_bytes(ffi::sqlite3_errstr(status)) };
                return Err(global.throw_value(error_object(global, status, message, false)?));
            }
            Ok(JSValue::TRUE)
        })
    }

    pub(crate) fn set_authorizer<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        callback: JsLocal<'a>,
    ) -> JsResult<()> {
        let global = cx.global();
        let db = self.core.require_open(global)?;
        let callback = callback.to_js();
        if callback.is_null() {
            functions::set_authorizer(db, None);
            js::authorizer_set_cached(this_value.to_js(), global, JSValue::ZERO);
            self.core.has_authorizer.set(false);
            return Ok(());
        }
        if !callback.is_callable() {
            return Err(invalid_argument(global, "callback", "a function or null"));
        }
        js::authorizer_set_cached(this_value.to_js(), global, callback);
        let status = functions::set_authorizer(db, Some(Rc::as_ptr(&self.core)));
        if status != ffi::OK {
            return Err(throw_result(global, db, status));
        }
        self.core.has_authorizer.set(true);
        Ok(())
    }

    pub(crate) fn serialize<'a>(
        &self,
        cx: &mut JsScope<'a>,
        name: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let core = self.core.clone();
        core.busy(cx, None, |cx| {
            let global = cx.global();
            core.require_open(global)?;
            let name = match name.to_js() {
                name if name.is_undefined() => None,
                name => Some(string_of(global, name, "dbName")?),
            };
            let name = name.as_ref().map_or(c"main".as_ptr(), NulTerminated::as_ptr);
            let db = core.require_open(global)?;
            let mut length: i64 = 0;
            let data = unsafe { ffi::sqlite3_serialize(db, name, &mut length, 0) };
            if global.has_exception() {
                unsafe { ffi::sqlite3_free(data.cast()) };
                return Err(JsError::Thrown);
            }
            if data.is_null() && length != 0 {
                return Err(throw_database_error(global, db));
            }
            unsafe { adopt_bytes(global, data, usize::try_from(length).unwrap_or(0)) }
        })
    }

    pub(crate) fn deserialize<'a>(
        &self,
        cx: &mut JsScope<'a>,
        buffer: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<()> {
        let core = self.core.clone();
        let global = cx.global();
        core.require_open(global)?;
        if core.is_busy() || core.is_publishing() {
            return Err(invalid_state(
                global,
                "cannot deserialize database while a statement is executing",
            ));
        }
        core.busy(cx, None, |cx| {
            let global = cx.global();
            let buffer = buffer.to_js();
            let empty = || {
                coded(
                    global,
                    ErrorCode::INVALID_ARG_VALUE,
                    format_args!("The \"buffer\" argument must not be empty."),
                )
            };
            let uint8_array = || {
                buffer
                    .as_array_buffer(global)
                    .filter(|buffer| buffer.typed_array_type == JSType::Uint8Array)
            };
            match uint8_array() {
                None => return Err(invalid_argument(global, "buffer", "a Uint8Array")),
                Some(bytes) if bytes.byte_slice().is_empty() => return Err(empty()),
                Some(_) => {}
            }

            let mut name = None;
            let options = options.to_js();
            if !options.is_undefined() {
                if !options.is_object() {
                    return Err(invalid_argument(global, "options", "an object"));
                }
                if let Some(value) = options.get(global, "dbName")? {
                    name = Some(string_of(global, value, "options.dbName")?);
                }
            }
            let name = name.as_ref().map_or(c"main".as_ptr(), NulTerminated::as_ptr);
            core.require_open(global)?;

            let Some(bytes) = uint8_array() else {
                return Err(empty());
            };
            let bytes = bytes.byte_slice();
            if bytes.is_empty() {
                return Err(empty());
            }
            let owned = unsafe { ffi::sqlite3_malloc64(bytes.len() as u64) }.cast::<u8>();
            if owned.is_null() {
                return Err(coded(
                    global,
                    ErrorCode::MEMORY_ALLOCATION_FAILED,
                    format_args!("Failed to allocate memory for SQLite deserialize"),
                ));
            }
            unsafe { core::ptr::copy_nonoverlapping(bytes.as_ptr(), owned, bytes.len()) };
            let length = bytes.len() as i64;

            let db = core.handle();
            core.finalize_statements(true);
            let status = unsafe {
                ffi::sqlite3_deserialize(
                    db,
                    name,
                    owned,
                    length,
                    length,
                    ffi::DESERIALIZE_FREEONCLOSE | ffi::DESERIALIZE_RESIZEABLE,
                )
            };
            if global.has_exception() {
                return Err(JsError::Thrown);
            }
            if status != ffi::OK {
                return Err(throw_result(global, db, status));
            }
            core.delete_sessions();
            Ok(())
        })
    }

    pub(crate) fn create_tag_store<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        capacity: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let global = cx.global();
        self.core.require_open(global)?;
        let capacity = capacity.to_js();
        let capacity = if capacity.is_number() {
            capacity.coerce_to_i32(global)? as usize
        } else {
            1000
        };
        SQLTagStore::create(global, this_value.to_js(), self.core.clone(), capacity)
    }
}

fn length_of(global: &JSGlobalObject, function: JSValue) -> JsResult<c_int> {
    match function.get(global, "length")? {
        Some(length) => length.coerce_to_i32(global),
        None => Ok(0),
    }
}

impl Core {
    /// `values` are `function` or `step`, `start`, `inverse` and `result`.
    #[allow(clippy::too_many_arguments)]
    fn define_function(
        &self,
        global: &JSGlobalObject,
        object: JSValue,
        name: &NulTerminated,
        argument_count: c_int,
        flags: c_int,
        use_big_int_arguments: bool,
        values: [JSValue; 4],
        aggregate: Option<bool>,
    ) -> JsResult<()> {
        let db = self.require_open(global)?;
        let name_bytes = unsafe { c_bytes(name.as_ptr()) };
        let known = self.functions.borrow().len();
        let index = self.function_index(name_bytes, argument_count);
        let first_slot = (4 * index) as u32;
        debug_assert_eq!(object, self.object.get());
        let status = functions::create(
            db,
            name.as_ptr(),
            argument_count,
            flags,
            Function {
                core: core::ptr::from_ref(self),
                first_slot,
                use_big_int_arguments,
            },
            aggregate,
        );
        if status != ffi::OK {
            self.functions.borrow_mut().truncate(known);
            return Err(throw_result(global, db, status));
        }
        let callbacks = self.callbacks(global)?;
        for (slot, value) in (first_slot..).zip(values) {
            callbacks.put_index(global, slot, value)?;
        }
        Ok(())
    }
}

/// `db.limits[name]` of the database object, for the exotic object of `src/quickjs/glue/node_sqlite.c`. `false` with
/// an exception pending.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__NodeSqlite__getLimit(
    global: &JSGlobalObject,
    database: JSValue,
    id: c_int,
    out: &mut c_int,
) -> bool {
    let Some(database) = database.as_class_ref::<DatabaseSync>() else {
        return false;
    };
    let Ok(db) = database.core.require_open(global) else {
        return false;
    };
    *out = unsafe { ffi::sqlite3_limit(db, id, -1) };
    true
}

/// `db.limits[name] = value`. `+Infinity` goes back to the largest limit, which SQLite clamps to.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__NodeSqlite__setLimit(
    global: &JSGlobalObject,
    database: JSValue,
    id: c_int,
    value: JSValue,
) -> bool {
    let Some(database) = database.as_class_ref::<DatabaseSync>() else {
        return false;
    };
    let Ok(db) = database.core.require_open(global) else {
        return false;
    };
    let is_infinite = value.is_number() && value.as_number() == f64::INFINITY;
    let limit = if is_infinite {
        c_int::MAX
    } else {
        let Some(limit) = int_of(value) else {
            let _ = coded(
                global,
                ErrorCode::INVALID_ARG_TYPE,
                format_args!("Limit value must be a non-negative integer or Infinity."),
            );
            return false;
        };
        if limit < 0 {
            let _ = coded(
                global,
                ErrorCode::OUT_OF_RANGE,
                format_args!("Limit value must be non-negative."),
            );
            return false;
        }
        limit
    };
    unsafe { ffi::sqlite3_limit(db, id, limit) };
    true
}
