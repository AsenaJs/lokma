//! `node:sqlite`, on the SQLite layer of `bun:sqlite`. `db.limits` is an object of `src/quickjs/glue/node_sqlite.c`.

use core::ffi::{c_char, c_int};

use bun_jsc::bindgen::{JsHeap, JsLocal, JsScope};
use bun_jsc::{ErrorCode, JSFunction, JSPromise};

use crate::jsc::{JSGlobalObject, JSValue, JsError, JsResult};
use crate::node_sqlite::database::{
    Core, DatabaseSync, database_path, int_of, optional_function, string_of,
};
use crate::node_sqlite::error::{
    coded, invalid_argument, invalid_state, throw_code, throw_database_error,
};
use crate::sqlite::database::{NulTerminated, Opening, load_sqlite};
use crate::sqlite::error::put_permanent;
use crate::sqlite::ffi;

pub mod database;
pub(crate) mod error;
pub(crate) mod functions;
pub mod session;
pub mod statement;
pub mod tag_store;
pub(crate) mod value;

/// `constants` of the module: those of changesets, of the answers of an authorizer and of its actions.
const CONSTANTS: [(&str, c_int); 45] = [
    ("SQLITE_CHANGESET_OMIT", 0),
    ("SQLITE_CHANGESET_REPLACE", 1),
    ("SQLITE_CHANGESET_ABORT", 2),
    ("SQLITE_CHANGESET_DATA", 1),
    ("SQLITE_CHANGESET_NOTFOUND", 2),
    ("SQLITE_CHANGESET_CONFLICT", 3),
    ("SQLITE_CHANGESET_CONSTRAINT", 4),
    ("SQLITE_CHANGESET_FOREIGN_KEY", 5),
    ("SQLITE_OK", 0),
    ("SQLITE_DENY", 1),
    ("SQLITE_IGNORE", 2),
    ("SQLITE_CREATE_INDEX", 1),
    ("SQLITE_CREATE_TABLE", 2),
    ("SQLITE_CREATE_TEMP_INDEX", 3),
    ("SQLITE_CREATE_TEMP_TABLE", 4),
    ("SQLITE_CREATE_TEMP_TRIGGER", 5),
    ("SQLITE_CREATE_TEMP_VIEW", 6),
    ("SQLITE_CREATE_TRIGGER", 7),
    ("SQLITE_CREATE_VIEW", 8),
    ("SQLITE_DELETE", 9),
    ("SQLITE_DROP_INDEX", 10),
    ("SQLITE_DROP_TABLE", 11),
    ("SQLITE_DROP_TEMP_INDEX", 12),
    ("SQLITE_DROP_TEMP_TABLE", 13),
    ("SQLITE_DROP_TEMP_TRIGGER", 14),
    ("SQLITE_DROP_TEMP_VIEW", 15),
    ("SQLITE_DROP_TRIGGER", 16),
    ("SQLITE_DROP_VIEW", 17),
    ("SQLITE_INSERT", 18),
    ("SQLITE_PRAGMA", 19),
    ("SQLITE_READ", 20),
    ("SQLITE_SELECT", 21),
    ("SQLITE_TRANSACTION", 22),
    ("SQLITE_UPDATE", 23),
    ("SQLITE_ATTACH", 24),
    ("SQLITE_DETACH", 25),
    ("SQLITE_ALTER_TABLE", 26),
    ("SQLITE_REINDEX", 27),
    ("SQLITE_ANALYZE", 28),
    ("SQLITE_CREATE_VTABLE", 29),
    ("SQLITE_DROP_VTABLE", 30),
    ("SQLITE_FUNCTION", 31),
    ("SQLITE_SAVEPOINT", 32),
    ("SQLITE_COPY", 0),
    ("SQLITE_RECURSIVE", 33),
];

/// The prototypes are not quite those of generated classes.
fn fix_prototypes(global: &JSGlobalObject) -> JsResult<()> {
    unsafe extern "C" {
        safe fn Bun__NodeSqlite__fixPrototypes(
            global: &JSGlobalObject,
            iterator: JSValue,
            session: JSValue,
            database: JSValue,
            statement: JSValue,
        ) -> bool;
    }
    let prototype_of = |constructor: JSValue| -> JsResult<JSValue> {
        Ok(constructor
            .get(global, "prototype")?
            .unwrap_or(JSValue::UNDEFINED))
    };
    let iterator = prototype_of(statement::iterator_js::get_constructor(global))?;
    let session = prototype_of(session::js::get_constructor(global))?;
    let database = prototype_of(database::js::get_constructor(global))?;
    let statement = prototype_of(statement::js::get_constructor(global))?;
    if !Bun__NodeSqlite__fixPrototypes(global, iterator, session, database, statement) {
        return Err(JsError::Thrown);
    }
    Ok(())
}

fn module(global: &JSGlobalObject) -> JsResult<JSValue> {
    fix_prototypes(global)?;
    let exports = JSValue::create_empty_object(global, 7);
    let database = database::js::get_constructor(global);
    exports.put(global, "Database", database);
    exports.put(global, "DatabaseSync", database);
    let statement = statement::js::get_constructor(global);
    exports.put(global, "Statement", statement);
    exports.put(global, "StatementSync", statement);
    exports.put(global, "Session", session::js::get_constructor(global));
    let constants = JSValue::create_empty_object_with_null_prototype(global);
    for (name, value) in CONSTANTS {
        put_permanent(global, constants, name, JSValue::js_number(f64::from(value)));
    }
    exports.put(global, "constants", constants);
    let backup = JSFunction::create(
        global,
        "backup",
        crate::generated_bindgen::node_sqlite::Bun__NodeSqlite__backup,
        2,
        Default::default(),
    );
    exports.put(global, "backup", backup);
    Ok(exports)
}

#[unsafe(no_mangle)]
pub extern "C" fn lk_native_module_NodeSqlite(global: &JSGlobalObject) -> JSValue {
    bun_jsc::to_js_host_call(global, || module(global))
}

struct Backup(*mut ffi::sqlite3_backup);

impl Drop for Backup {
    fn drop(&mut self) {
        if !self.0.is_null() {
            unsafe { ffi::sqlite3_backup_finish(self.0) };
        }
    }
}

struct Copy {
    path: Vec<u8>,
    pages_at_once: c_int,
    source: Option<NulTerminated>,
    target: Option<NulTerminated>,
    progress: Option<JSValue>,
}

fn name_or_main(name: &Option<NulTerminated>) -> *const c_char {
    name.as_ref().map_or(c"main".as_ptr(), NulTerminated::as_ptr)
}

/// The pages of the database, once all of them are copied. `None` when the thread has to end.
///
/// The whole copy runs on this thread, and `progress` is called between the steps.
fn copy_pages(
    cx: &mut JsScope<'_>,
    source: *mut ffi::sqlite3,
    copy: &Copy,
) -> JsResult<Option<c_int>> {
    let global = cx.global();
    load_sqlite(global)?;
    let mut path = copy.path.clone();
    path.push(0);
    let mut destination = Opening(core::ptr::null_mut());
    let status = unsafe {
        ffi::sqlite3_open_v2(
            path.as_ptr().cast(),
            &mut destination.0,
            ffi::OPEN_READWRITE | ffi::OPEN_CREATE | ffi::OPEN_URI,
            core::ptr::null(),
        )
    };
    if status != ffi::OK {
        return Err(if destination.0.is_null() {
            throw_code(global, status)
        } else {
            throw_database_error(global, destination.0)
        });
    }

    let mut backup = Backup(unsafe {
        ffi::sqlite3_backup_init(
            destination.0,
            name_or_main(&copy.target),
            source,
            name_or_main(&copy.source),
        )
    });
    if backup.0.is_null() {
        return Err(throw_database_error(global, destination.0));
    }

    let total = loop {
        let status = unsafe { ffi::sqlite3_backup_step(backup.0, copy.pages_at_once) };
        if ![ffi::OK, ffi::DONE, ffi::BUSY, ffi::LOCKED].contains(&status) {
            return Err(throw_code(global, status));
        }
        let (total, remaining) = unsafe {
            (
                ffi::sqlite3_backup_pagecount(backup.0),
                ffi::sqlite3_backup_remaining(backup.0),
            )
        };
        if remaining != 0 {
            if let Some(progress) = copy.progress {
                let _scope = bun_jsc::ValueScope::open();
                let payload = JSValue::create_empty_object(global, 2);
                payload.put(global, "totalPages", JSValue::js_number(f64::from(total)));
                payload.put(global, "remainingPages", JSValue::js_number(f64::from(remaining)));
                progress.call_for_running_script(global, JSValue::NULL, &[payload])?;
            }
            if JsHeap::from_global(global).check_termination().is_err() {
                return Ok(None);
            }
            if status == ffi::BUSY || status == ffi::LOCKED {
                unsafe { ffi::sqlite3_sleep(25) };
            }
            continue;
        }
        if status == ffi::DONE {
            break total;
        }
        return Err(throw_database_error(global, destination.0));
    };

    let status =
        unsafe { ffi::sqlite3_backup_finish(core::mem::replace(&mut backup.0, core::ptr::null_mut())) };
    if status != ffi::OK {
        return Err(throw_code(global, status));
    }
    Ok(Some(total))
}

fn read_copy(
    global: &JSGlobalObject,
    source: &Core,
    arguments: &[JsLocal<'_>],
) -> JsResult<Copy> {
    let argument = |index: usize| {
        arguments
            .get(index)
            .map_or(JSValue::UNDEFINED, |value| value.to_js())
    };
    let mut copy = Copy {
        path: database_path(global, argument(1))?,
        pages_at_once: 100,
        source: None,
        target: None,
        progress: None,
    };
    if arguments.len() > 2 {
        let options = argument(2);
        if !options.is_object() {
            return Err(invalid_argument(global, "options", "an object"));
        }
        if let Some(rate) = options.get(global, "rate")? {
            let Some(rate) = int_of(rate) else {
                return Err(invalid_argument(global, "options.rate", "an integer"));
            };
            copy.pages_at_once = if rate == 0 { 1 } else { rate };
        }
        if let Some(name) = options.get(global, "source")? {
            copy.source = Some(string_of(global, name, "options.source")?);
        }
        if let Some(name) = options.get(global, "target")? {
            copy.target = Some(string_of(global, name, "options.target")?);
        }
        copy.progress = optional_function(global, options, "progress")?;
    }
    source.require_open(global)?;
    Ok(copy)
}

/// `backup(sourceDb, path[, options])`. What is wrong with the arguments is thrown, what goes wrong after them rejects
/// the promise.
pub fn backup<'a>(cx: &mut JsScope<'a>, arguments: &'a [JsLocal<'a>]) -> JsResult<JSValue> {
    let global = cx.global();
    let not_a_database = |global: &JSGlobalObject| {
        coded(
            global,
            ErrorCode::INVALID_ARG_TYPE,
            format_args!("The \"sourceDb\" argument must be an object."),
        )
    };
    let value = arguments
        .first()
        .map_or(JSValue::UNDEFINED, |value| value.to_js());
    let Some(database) = value.as_class_ref::<DatabaseSync>() else {
        return Err(not_a_database(global));
    };
    let core = database.core.clone();
    if !core.is_open() {
        return Err(invalid_state(global, "database is not open"));
    }
    core.busy(cx, None, |cx| {
        let copy = read_copy(cx.global(), &core, arguments)?;
        let source = core.handle();
        match copy_pages(cx, source, &copy) {
            Ok(Some(total)) => Ok(JSPromise::resolved_promise_value(
                cx.global(),
                JSValue::js_number(f64::from(total)),
            )),
            Ok(None) => Ok(JSValue::UNDEFINED),
            Err(error) => {
                let global = cx.global();
                Ok(JSPromise::rejected_promise_with_caught_exception(global, error)?.to_js())
            }
        }
    })
}
