//! `Session`: the changes of a database since `createSession()`.

use core::ffi::{c_int, c_void};
use std::cell::Cell;
use std::rc::Rc;

use bun_jsc::JsClass;
use bun_jsc::bindgen::{JsHeap, JsLocal, JsScope};

use crate::jsc::{JSGlobalObject, JSValue, JsError, JsResult};
use crate::node_sqlite::database::{Core, adopt_bytes};
use crate::node_sqlite::error::{invalid_state, throw_result};
use crate::node_sqlite::statement::StatementSync;
use crate::sqlite::database::NulTerminated;
use crate::sqlite::ffi;

pub(crate) use crate::generated_bindgen::node_sqlite::js_Session as js;

/// What a database and the object of one of its sessions share. The collector takes the two in any order, so neither
/// reaches into the other.
pub(crate) struct SessionRecord {
    /// Null once it is deleted.
    handle: Cell<*mut ffi::sqlite3_session>,
    database_gone: Cell<bool>,
    /// `sqlite3session_changeset` is running for the session, and calls the authorizer from inside.
    in_use: Cell<bool>,
}

impl SessionRecord {
    pub(crate) fn create(
        global: &JSGlobalObject,
        db: *mut ffi::sqlite3,
        name: Option<&NulTerminated>,
        table: Option<&NulTerminated>,
    ) -> JsResult<Rc<SessionRecord>> {
        let name = name.map_or(c"main".as_ptr(), NulTerminated::as_ptr);
        let mut handle = core::ptr::null_mut();
        let status = unsafe { ffi::sqlite3session_create(db, name, &mut handle) };
        if status != ffi::OK {
            return Err(throw_result(global, db, status));
        }
        let record = Rc::new(SessionRecord {
            handle: Cell::new(handle),
            database_gone: Cell::new(false),
            in_use: Cell::new(false),
        });
        let table = table
            .filter(|table| table.len() > 0)
            .map_or(core::ptr::null(), NulTerminated::as_ptr);
        let status = unsafe { ffi::sqlite3session_attach(handle, table) };
        if status != ffi::OK {
            return Err(throw_result(global, db, status));
        }
        Ok(record)
    }

    fn delete(&self) {
        let handle = self.handle.replace(core::ptr::null_mut());
        if !handle.is_null() {
            unsafe { ffi::sqlite3session_delete(handle) };
        }
    }

    /// The database closes, or has read another image. Before `sqlite3_close_v2`.
    pub(crate) fn lose_database(&self) {
        self.delete();
        self.database_gone.set(true);
    }

    /// As [`lose_database`](Self::lose_database), without a call into SQLite.
    pub(crate) fn abandon(&self) {
        self.handle.set(core::ptr::null_mut());
        self.database_gone.set(true);
    }
}

impl Drop for SessionRecord {
    fn drop(&mut self) {
        self.delete();
    }
}

type Generate = unsafe fn(*mut ffi::sqlite3_session, *mut c_int, *mut *mut c_void) -> c_int;

pub struct Session {
    core: Rc<Core>,
    record: Rc<SessionRecord>,
}

impl Session {
    pub(crate) fn create(
        global: &JSGlobalObject,
        database: JSValue,
        core: Rc<Core>,
        record: Rc<SessionRecord>,
    ) -> JSValue {
        let value = Session { core, record }.to_js(global);
        js::database_set_cached(value, global, database);
        value
    }

    pub(crate) fn call<'a>(heap: &JsHeap<'a>) -> bun_jsc::bindgen::Result<'a, JsLocal<'a>> {
        StatementSync::call(heap)
    }

    fn is_stale(&self) -> bool {
        !self.core.is_open() || self.record.database_gone.get()
    }

    fn generate(&self, cx: &mut JsScope<'_>, generate: Generate) -> JsResult<JSValue> {
        let core = self.core.clone();
        core.busy(cx, None, |cx| {
            let global = cx.global();
            if self.is_stale() {
                return Err(invalid_state(global, "database is not open"));
            }
            let handle = self.record.handle.get();
            if handle.is_null() {
                return Err(invalid_state(global, "session is not open"));
            }
            if self.record.in_use.get() {
                return Err(invalid_state(
                    global,
                    "session is already generating a changeset",
                ));
            }
            let db = core.handle();
            let mut length: c_int = 0;
            let mut data: *mut c_void = core::ptr::null_mut();
            self.record.in_use.set(true);
            let status = unsafe { generate(handle, &mut length, &mut data) };
            self.record.in_use.set(false);
            if global.has_exception() {
                unsafe { ffi::sqlite3_free(data) };
                return Err(JsError::Thrown);
            }
            if status != ffi::OK {
                unsafe { ffi::sqlite3_free(data) };
                return Err(throw_result(global, db, status));
            }
            unsafe { adopt_bytes(global, data.cast(), usize::try_from(length).unwrap_or(0)) }
        })
    }

    pub(crate) fn changeset(&self, cx: &mut JsScope<'_>) -> JsResult<JSValue> {
        self.generate(cx, |session, length, data| unsafe {
            ffi::sqlite3session_changeset(session, length, data)
        })
    }

    pub(crate) fn patchset(&self, cx: &mut JsScope<'_>) -> JsResult<JSValue> {
        self.generate(cx, |session, length, data| unsafe {
            ffi::sqlite3session_patchset(session, length, data)
        })
    }

    /// Throws while SQLite may still be using the session.
    fn delete(&self, global: &JSGlobalObject) -> JsResult<()> {
        if self.record.in_use.get() {
            return Err(invalid_state(global, "session is currently in use"));
        }
        if self.core.is_busy() || self.core.is_publishing() {
            return Err(invalid_state(
                global,
                "session cannot be closed while in a callback",
            ));
        }
        self.core.forget_session(&self.record);
        self.record.delete();
        Ok(())
    }

    pub(crate) fn do_close(&self, cx: &mut JsScope<'_>) -> JsResult<()> {
        let global = cx.global();
        if self.is_stale() {
            return Err(invalid_state(global, "database is not open"));
        }
        if self.record.handle.get().is_null() {
            return Err(invalid_state(global, "session is not open"));
        }
        self.delete(global)
    }

    pub(crate) fn dispose(&self, cx: &mut JsScope<'_>) -> JsResult<()> {
        if self.is_stale() || self.record.handle.get().is_null() {
            return Ok(());
        }
        self.delete(cx.global())
    }
}
