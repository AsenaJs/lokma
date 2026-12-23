//! `StatementSync` and the iterator of its rows.
//!
//! A statement pointer that goes to SQLite here is not null and live: [`StatementSync::require`] checks it, a
//! `close()` during a call waits for the call to return, and `statement.close()` is refused during one.

use core::ffi::{c_int, c_uint};
use std::cell::{Cell, RefCell};
use std::collections::BTreeMap;
use std::rc::Rc;

use bstr::ByteSlice;
use bun_jsc::bindgen::{JsHeap, JsLocal, JsScope, JsWrapper};
use bun_jsc::{ErrorCode, JsClass, Strong};

use crate::jsc::{JSGlobalObject, JSType, JSValue, JsError, JsResult};
use crate::node_sqlite::database::{Core, read_bool};
use crate::node_sqlite::error::{
    coded, invalid_argument, invalid_state, throw_database_error, throw_message,
};
use crate::node_sqlite::value::{Converted, from_js, to_js};
use crate::sqlite::bind::get_by_name;
use crate::sqlite::connection::finalize;
use crate::sqlite::database::NulTerminated;
use crate::sqlite::error::{c_bytes, text_to_js};
use crate::sqlite::ffi;
use crate::sqlite::value::{Sink, Source};

pub(crate) use crate::generated_bindgen::node_sqlite::js_StatementSync as js;
pub(crate) use crate::generated_bindgen::node_sqlite::js_StatementSyncIterator as iterator_js;

/// What a statement takes over from its database, and can change for itself.
#[derive(Clone, Copy)]
pub(crate) struct Flags {
    read_big_ints: bool,
    return_arrays: bool,
    allow_bare_names: bool,
    allow_unknown_names: bool,
}

impl Default for Flags {
    fn default() -> Self {
        Flags {
            read_big_ints: false,
            return_arrays: false,
            allow_bare_names: true,
            allow_unknown_names: false,
        }
    }
}

impl Flags {
    pub(crate) fn read(&mut self, global: &JSGlobalObject, options: JSValue) -> JsResult<()> {
        read_bool(global, options, "readBigInts", &mut self.read_big_ints)?;
        read_bool(global, options, "returnArrays", &mut self.return_arrays)?;
        read_bool(
            global,
            options,
            "allowBareNamedParameters",
            &mut self.allow_bare_names,
        )?;
        read_bool(
            global,
            options,
            "allowUnknownNamedParameters",
            &mut self.allow_unknown_names,
        )
    }
}

/// What a database has to reach in one of its statements.
pub(crate) struct Handle {
    /// Null once it is finalized.
    pub(crate) stmt: Cell<*mut ffi::sqlite3_stmt>,
    /// The calls on the statement that are running.
    pub(crate) busy_depth: Cell<u32>,
    /// While this is not 0, a `sqlite3_step` or `sqlite3_reset` of the statement can be on the stack.
    stepping_depth: Cell<u32>,
    /// Counts the resets, so an iterator knows that its run is over.
    generation: Cell<u32>,
}

impl Handle {
    fn is_stepping(&self) -> bool {
        self.stepping_depth.get() > 0
    }

    pub(crate) fn while_stepping<R>(&self, body: impl FnOnce() -> R) -> R {
        self.stepping_depth.set(self.stepping_depth.get() + 1);
        let result = body();
        self.stepping_depth.set(self.stepping_depth.get() - 1);
        result
    }
}

/// Finalizes a statement that no object has taken, when dropped.
pub(crate) struct Prepared(pub(crate) *mut ffi::sqlite3_stmt);

impl Drop for Prepared {
    fn drop(&mut self) {
        finalize(self.0, true);
    }
}

/// Resets the statement when the run that started is left.
struct Run(*mut ffi::sqlite3_stmt);

impl Run {
    /// A write with `RETURNING` that has rows left commits here, which can fail.
    fn end(mut self) -> c_int {
        unsafe { ffi::sqlite3_reset(core::mem::replace(&mut self.0, core::ptr::null_mut())) }
    }
}

impl Drop for Run {
    fn drop(&mut self) {
        if !self.0.is_null() {
            unsafe { ffi::sqlite3_reset(self.0) };
        }
    }
}

fn pending_exception(global: &JSGlobalObject) -> JsResult<()> {
    if global.has_exception() {
        return Err(JsError::Thrown);
    }
    Ok(())
}

fn error_of_statement(global: &JSGlobalObject, statement: *mut ffi::sqlite3_stmt) -> JsError {
    throw_database_error(global, unsafe { ffi::sqlite3_db_handle(statement) })
}

fn column_count(statement: *mut ffi::sqlite3_stmt) -> c_int {
    unsafe { ffi::sqlite3_column_count(statement) }
}

fn parameter_name<'a>(statement: *mut ffi::sqlite3_stmt, index: c_int) -> Option<&'a [u8]> {
    let name = unsafe { ffi::sqlite3_bind_parameter_name(statement, index) };
    (!name.is_null()).then(|| unsafe { c_bytes(name) })
}

fn parameter_index(statement: *mut ffi::sqlite3_stmt, name: &[u8]) -> c_int {
    let mut terminated = Vec::with_capacity(name.len() + 1);
    terminated.extend_from_slice(name);
    terminated.push(0);
    unsafe { ffi::sqlite3_bind_parameter_index(statement, terminated.as_ptr().cast()) }
}

fn null_prototype_object(global: &JSGlobalObject) -> JSValue {
    JSValue::create_empty_object_with_null_prototype(global)
}

/// The keys of a row, in column order.
struct RowKeys {
    names: Vec<bun_core::String>,
    /// An object with these keys that no script sees. It keeps the shape alive, so all rows share it, the first one too.
    _shape: Strong,
}

pub struct StatementSync {
    core: Rc<Core>,
    /// In the list of the database, if there is a statement to finalize.
    id: Option<u64>,
    handle: Rc<Handle>,
    memory_used: usize,
    flags: Cell<Flags>,
    /// The parameter for each name without its `$`, `:` or `@`.
    bare_names: RefCell<Option<BTreeMap<Vec<u8>, Vec<u8>>>>,
    /// SQLite changes the column names only when a step prepares the statement again.
    keys: RefCell<Option<Rc<RowKeys>>>,
}

impl Drop for StatementSync {
    /// Still stepping means `process.exit()` in a callback: `sqlite3_finalize` of a running statement would call script.
    fn drop(&mut self) {
        if self.handle.is_stepping() {
            self.handle.stmt.set(core::ptr::null_mut());
        }
        if let Some(id) = self.id {
            self.core.release_statement(id);
        }
    }
}

impl StatementSync {
    /// Null for SQL that has no statement.
    pub(crate) fn prepare(
        global: &JSGlobalObject,
        core: &Core,
        sql: &NulTerminated,
        flags: c_uint,
    ) -> JsResult<Prepared> {
        let db = core.require_open(global)?;
        let mut statement = Prepared(core::ptr::null_mut());
        let status = unsafe {
            ffi::sqlite3_prepare_v3(
                db,
                sql.as_ptr(),
                -1,
                flags,
                &mut statement.0,
                core::ptr::null_mut(),
            )
        };
        pending_exception(global)?;
        if status != ffi::OK {
            return Err(throw_database_error(global, db));
        }
        Ok(statement)
    }

    pub(crate) fn create(
        global: &JSGlobalObject,
        database: JSValue,
        core: Rc<Core>,
        mut prepared: Prepared,
        flags: Flags,
    ) -> JSValue {
        let statement = core::mem::replace(&mut prepared.0, core::ptr::null_mut());
        let handle = Rc::new(Handle {
            stmt: Cell::new(statement),
            busy_depth: Cell::new(0),
            stepping_depth: Cell::new(0),
            generation: Cell::new(0),
        });
        let mut id = None;
        let mut memory_used = 0;
        if !statement.is_null() {
            id = Some(core.add_statement(handle.clone()));
            let used =
                unsafe { ffi::sqlite3_stmt_status(statement, ffi::STMTSTATUS_MEMUSED, 0) };
            memory_used = usize::try_from(used).unwrap_or(0);
        }
        let value = StatementSync {
            core,
            id,
            handle,
            memory_used,
            flags: Cell::new(flags),
            bare_names: RefCell::new(None),
            keys: RefCell::new(None),
        }
        .to_js(global);
        js::database_set_cached(value, global, database);
        value
    }

    pub(crate) fn estimated_size(&self) -> usize {
        self.memory_used
    }

    pub(crate) fn call<'a>(heap: &JsHeap<'a>) -> bun_jsc::bindgen::Result<'a, JsLocal<'a>> {
        Err(heap.error_with_code(
            ErrorCode::ILLEGAL_CONSTRUCTOR,
            format_args!("Illegal constructor"),
        ))
    }

    pub(crate) fn is_finalized(&self) -> bool {
        self.handle.stmt.get().is_null() || !self.core.is_open()
    }

    fn require(&self, global: &JSGlobalObject) -> JsResult<*mut ffi::sqlite3_stmt> {
        if self.is_finalized() {
            return Err(invalid_state(global, "statement has been finalized"));
        }
        Ok(self.handle.stmt.get())
    }

    /// A callback of the running step must not reset the statement.
    fn require_idle(&self, global: &JSGlobalObject) -> JsResult<()> {
        if self.handle.is_stepping() {
            return Err(invalid_state(global, "statement is currently executing"));
        }
        Ok(())
    }

    /// The generation goes up first, so a callback of the reset cannot use an iterator of the run that ends.
    fn reset(&self) {
        self.handle
            .generation
            .set(self.handle.generation.get().wrapping_add(1));
        let statement = self.handle.stmt.get();
        self.handle
            .while_stepping(|| unsafe { ffi::sqlite3_reset(statement) });
    }

    fn bind_value(&self, global: &JSGlobalObject, index: c_int, value: JSValue) -> JsResult<()> {
        let sink = Sink::Parameter(self.handle.stmt.get(), index);
        match from_js(global, sink, value)? {
            Converted::Code(ffi::OK) => Ok(()),
            Converted::Code(_) => Err(throw_database_error(global, self.core.handle())),
            Converted::BigIntTooLarge => Err(coded(
                global,
                ErrorCode::INVALID_ARG_VALUE,
                format_args!("BigInt value is too large to bind."),
            )),
            Converted::Unsupported => Err(coded(
                global,
                ErrorCode::INVALID_ARG_TYPE,
                format_args!("Provided value cannot be bound to SQLite parameter {index}."),
            )),
        }
    }

    fn read_bare_names(&self, global: &JSGlobalObject) -> JsResult<()> {
        if self.bare_names.borrow().is_some() {
            return Ok(());
        }
        let statement = self.handle.stmt.get();
        let mut names = BTreeMap::new();
        for index in 1..=unsafe { ffi::sqlite3_bind_parameter_count(statement) } {
            let Some(full) = parameter_name(statement, index).filter(|name| !name.is_empty()) else {
                continue;
            };
            let bare = full[1..].to_vec();
            if let Some(other) = names.insert(bare.clone(), full.to_vec()) {
                let message = format!(
                    "Cannot create bare named parameter '{}' because of conflicting names '{}' and '{}'.",
                    bare.to_str_lossy(),
                    other.to_str_lossy(),
                    full.to_str_lossy()
                );
                return Err(invalid_state(global, &message));
            }
        }
        *self.bare_names.borrow_mut() = Some(names);
        Ok(())
    }

    /// Node takes any object but a view of a buffer as the named parameters, an array too. A getter in it can change the
    /// flags for the names after its own.
    fn bind_names(&self, global: &JSGlobalObject, named: JSValue) -> JsResult<()> {
        let statement = self.handle.stmt.get();
        if self.flags.get().allow_bare_names {
            self.read_bare_names(global)?;
        }
        let keys = named.keys(global)?;
        for position in 0..keys.get_length(global)? {
            let name = keys.get_index(global, position as u32)?.to_bun_string(global)?;
            let key = name.to_utf8();
            let flags = self.flags.get();
            let mut index = parameter_index(statement, &key);
            if index == 0 && flags.allow_bare_names {
                let names = self.bare_names.borrow();
                if let Some(full) = names.as_ref().and_then(|names| names.get(key.as_bytes())) {
                    index = parameter_index(statement, full);
                }
            }
            if index == 0 {
                if flags.allow_unknown_names {
                    continue;
                }
                let message = format!("Unknown named parameter '{}'", key.to_str_lossy());
                return Err(invalid_state(global, &message));
            }
            let value = get_by_name(global, named, &name)?;
            if self.is_finalized() {
                return Err(throw_database_error(global, self.core.handle()));
            }
            self.bind_value(global, index, value)?;
        }
        Ok(())
    }

    fn bind_all(&self, global: &JSGlobalObject, arguments: &[JsLocal<'_>]) -> JsResult<()> {
        let statement = self.handle.stmt.get();
        unsafe { ffi::sqlite3_clear_bindings(statement) };

        let mut positional = arguments;
        if let Some(first) = arguments.first().map(|value| value.to_js())
            && first.is_object()
            && first
                .as_array_buffer(global)
                .is_none_or(|buffer| buffer.typed_array_type == JSType::ArrayBuffer)
        {
            self.bind_names(global, first)?;
            positional = &arguments[1..];
        }

        let mut index: c_int = 1;
        for value in positional {
            while parameter_name(statement, index).is_some_and(|name| name.first() != Some(&b'?')) {
                index += 1;
            }
            self.bind_value(global, index, value.to_js())?;
            index += 1;
        }
        Ok(())
    }

    /// Binds the values of a tagged template, which are positional. The values that no parameter is for are left.
    pub(crate) fn rebind(
        &self,
        global: &JSGlobalObject,
        values: &[JsLocal<'_>],
    ) -> JsResult<()> {
        self.require_idle(global)?;
        let statement = self.handle.stmt.get();
        self.reset();
        pending_exception(global)?;
        unsafe { ffi::sqlite3_clear_bindings(statement) };
        let count = unsafe { ffi::sqlite3_bind_parameter_count(statement) };
        for (index, value) in (1..=count).zip(values) {
            self.bind_value(global, index, value.to_js())?;
        }
        Ok(())
    }

    /// Names that are the same after the statement was prepared again leave the shape of the rows as it is.
    fn keys(
        &self,
        global: &JSGlobalObject,
        statement: *mut ffi::sqlite3_stmt,
    ) -> JsResult<Rc<RowKeys>> {
        let prepared_again =
            unsafe { ffi::sqlite3_stmt_status(statement, ffi::STMTSTATUS_REPREPARE, 1) } != 0;
        let count = column_count(statement);
        let current = self.keys.borrow().clone();
        if !prepared_again
            && let Some(keys) = &current
            && keys.names.len() == count as usize
        {
            return Ok(keys.clone());
        }
        let names: Vec<bun_core::String> = (0..count)
            .map(|column| {
                let name = unsafe { c_bytes(ffi::sqlite3_column_name(statement, column)) };
                bun_core::String::create_atom_if_possible(name.to_str_lossy().as_bytes())
            })
            .collect();
        if let Some(keys) = current
            && keys.names.len() == names.len()
            && keys.names.iter().zip(&names).all(|(old, new)| old.eql(new))
        {
            return Ok(keys);
        }
        *self.keys.borrow_mut() = None;
        let shape = null_prototype_object(global);
        for name in &names {
            shape.put_may_be_index(global, name, JSValue::UNDEFINED)?;
        }
        let keys = Rc::new(RowKeys {
            names,
            _shape: Strong::create(shape, global),
        });
        *self.keys.borrow_mut() = Some(keys.clone());
        Ok(keys)
    }

    /// The row that the statement is on. Of two columns with one name, the key stays where it first was, and the last
    /// value wins.
    fn row(&self, global: &JSGlobalObject) -> JsResult<JSValue> {
        let statement = self.handle.stmt.get();
        let flags = self.flags.get();
        let count = column_count(statement);
        let value_of =
            |column| to_js(global, Source::Column(statement, column), flags.read_big_ints);
        if flags.return_arrays {
            let row = JSValue::create_empty_array(global, count as usize)?;
            for column in 0..count {
                row.put_index(global, column as u32, value_of(column)?)?;
            }
            return Ok(row);
        }
        let keys = self.keys(global, statement)?;
        let row = null_prototype_object(global);
        for (column, key) in (0..count).zip(&keys.names) {
            row.put_may_be_index(global, key, value_of(column)?)?;
        }
        Ok(row)
    }

    /// `run()` after binding. The rows are not read. A write has made all its changes before its first row, and
    /// `sqlite3_changes64` has them once the statement is reset.
    pub(crate) fn step_run(&self, global: &JSGlobalObject) -> JsResult<JSValue> {
        let statement = self.handle.stmt.get();
        let run = Run(statement);
        self.handle.while_stepping(|| {
            let mut status = unsafe { ffi::sqlite3_step(statement) };
            if status == ffi::ROW {
                status = run.end();
            }
            pending_exception(global)?;
            let db = unsafe { ffi::sqlite3_db_handle(statement) };
            if status != ffi::DONE && status != ffi::OK {
                return Err(throw_database_error(global, db));
            }
            let (changes, rowid) = unsafe {
                (
                    ffi::sqlite3_changes64(db),
                    ffi::sqlite3_last_insert_rowid(db),
                )
            };
            let number = |value: i64| {
                if self.flags.get().read_big_ints {
                    JSValue::from_int64_no_truncate(global, value)
                } else {
                    Ok(JSValue::js_number(value as f64))
                }
            };
            let result = JSValue::create_empty_object(global, 2);
            result.put(global, "changes", number(changes)?);
            result.put(global, "lastInsertRowid", number(rowid)?);
            Ok(result)
        })
    }

    /// `get()` after binding.
    pub(crate) fn step_get(&self, global: &JSGlobalObject) -> JsResult<JSValue> {
        let statement = self.handle.stmt.get();
        let run = Run(statement);
        self.handle.while_stepping(|| {
            let status = unsafe { ffi::sqlite3_step(statement) };
            pending_exception(global)?;
            if status == ffi::DONE {
                return Ok(JSValue::UNDEFINED);
            }
            if status != ffi::ROW {
                return Err(error_of_statement(global, statement));
            }
            if column_count(statement) == 0 {
                return Ok(JSValue::UNDEFINED);
            }
            let row = self.row(global)?;
            let status = run.end();
            pending_exception(global)?;
            if status != ffi::OK {
                return Err(error_of_statement(global, statement));
            }
            Ok(row)
        })
    }

    /// `all()` after binding.
    pub(crate) fn step_all(&self, global: &JSGlobalObject) -> JsResult<JSValue> {
        let statement = self.handle.stmt.get();
        let _run = Run(statement);
        self.handle.while_stepping(|| {
            let rows = JSValue::create_empty_array(global, 0)?;
            let mut length: u32 = 0;
            loop {
                let status = unsafe { ffi::sqlite3_step(statement) };
                if status != ffi::ROW {
                    pending_exception(global)?;
                    if status != ffi::DONE {
                        return Err(error_of_statement(global, statement));
                    }
                    return Ok(rows);
                }
                JsHeap::from_global(global).check_termination()?;
                let _scope = bun_jsc::ValueScope::open();
                let row = self.row(global)?;
                rows.put_index(global, length, row)?;
                length += 1;
            }
        })
    }

    /// `run()`, `get()`, `all()` and `iterate()` up to their first step.
    fn start<'a>(
        &self,
        cx: &mut JsScope<'a>,
        arguments: &[JsLocal<'a>],
        then: impl FnOnce(&JSGlobalObject) -> JsResult<JSValue>,
    ) -> JsResult<JSValue> {
        let core = self.core.clone();
        let handle = self.handle.clone();
        core.busy(cx, Some(&handle), |cx| {
            let global = cx.global();
            self.require(global)?;
            self.require_idle(global)?;
            self.reset();
            pending_exception(global)?;
            self.bind_all(global, arguments)?;
            then(global)
        })
    }

    pub(crate) fn run<'a>(
        &self,
        _: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &'a [JsLocal<'a>],
    ) -> JsResult<JSValue> {
        self.start(cx, arguments, |global| self.step_run(global))
    }

    pub(crate) fn get<'a>(
        &self,
        _: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &'a [JsLocal<'a>],
    ) -> JsResult<JSValue> {
        self.start(cx, arguments, |global| self.step_get(global))
    }

    pub(crate) fn all<'a>(
        &self,
        _: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &'a [JsLocal<'a>],
    ) -> JsResult<JSValue> {
        self.start(cx, arguments, |global| self.step_all(global))
    }

    /// The first step is that of the first `next()`.
    pub(crate) fn iterate<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &'a [JsLocal<'a>],
    ) -> JsResult<JSValue> {
        let this_value = this_value.to_js();
        self.start(cx, arguments, |global| {
            Ok(self.iterator(global, this_value))
        })
    }

    /// An iterator of the run that starts here. `object` is that of `self`.
    pub(crate) fn iterator(&self, global: &JSGlobalObject, object: JSValue) -> JSValue {
        let iterator = StatementSyncIterator {
            generation: self.handle.generation.get(),
            done: Cell::new(false),
        }
        .to_js(global);
        iterator_js::statement_set_cached(iterator, global, object);
        iterator
    }

    pub(crate) fn columns<'a>(&self, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let global = cx.global();
        let statement = self.require(global)?;
        let count = column_count(statement);
        let columns = JSValue::create_empty_array(global, count as usize)?;
        for i in 0..count {
            let column = null_prototype_object(global);
            let texts = unsafe {
                [
                    ("column", ffi::sqlite3_column_origin_name(statement, i)),
                    ("database", ffi::sqlite3_column_database_name(statement, i)),
                    ("name", ffi::sqlite3_column_name(statement, i)),
                    ("table", ffi::sqlite3_column_table_name(statement, i)),
                    ("type", ffi::sqlite3_column_decltype(statement, i)),
                ]
            };
            for (key, text) in texts {
                let value = if text.is_null() {
                    JSValue::NULL
                } else {
                    text_to_js(global, unsafe { c_bytes(text) })?
                };
                column.put(global, key, value);
            }
            columns.put_index(global, i as u32, column)?;
        }
        Ok(columns)
    }

    fn close_now<'a>(&self, cx: &mut JsScope<'a>) -> JsResult<()> {
        if self.handle.busy_depth.get() > 0 || self.handle.is_stepping() {
            return Err(invalid_state(cx.global(), "statement is currently executing"));
        }
        let core = self.core.clone();
        core.busy(cx, None, |cx| {
            if let Some(id) = self.id {
                core.finalize_statement(id);
            }
            pending_exception(cx.global())
        })
    }

    pub(crate) fn do_close<'a>(&self, cx: &mut JsScope<'a>) -> JsResult<()> {
        self.require(cx.global())?;
        self.close_now(cx)
    }

    pub(crate) fn dispose<'a>(&self, cx: &mut JsScope<'a>) -> JsResult<()> {
        if self.is_finalized() {
            return Ok(());
        }
        self.close_now(cx)
    }

    pub(crate) fn get_source_sql(&self, cx: &mut JsScope<'_>) -> JsResult<JSValue> {
        let global = cx.global();
        let statement = self.require(global)?;
        text_to_js(global, unsafe { c_bytes(ffi::sqlite3_sql(statement)) })
    }

    pub(crate) fn get_expanded_sql(&self, cx: &mut JsScope<'_>) -> JsResult<JSValue> {
        let global = cx.global();
        let statement = self.require(global)?;
        let text = unsafe { ffi::sqlite3_expanded_sql(statement) };
        if text.is_null() {
            return Err(throw_message(
                global,
                ffi::NOMEM,
                b"Expanded SQL text would exceed configured limits",
            ));
        }
        let result = text_to_js(global, unsafe { c_bytes(text) });
        unsafe { ffi::sqlite3_free(text.cast()) };
        result
    }

    fn set_flag(
        &self,
        global: &JSGlobalObject,
        value: JSValue,
        name: &str,
        set: impl FnOnce(&mut Flags, bool),
    ) -> JsResult<()> {
        self.require(global)?;
        if !value.is_boolean() {
            return Err(invalid_argument(global, name, "a boolean"));
        }
        let mut flags = self.flags.get();
        set(&mut flags, value.to_boolean());
        self.flags.set(flags);
        Ok(())
    }

    pub(crate) fn set_read_big_ints<'a>(
        &self,
        cx: &mut JsScope<'a>,
        value: JsLocal<'a>,
    ) -> JsResult<()> {
        self.set_flag(cx.global(), value.to_js(), "readBigInts", |flags, on| {
            flags.read_big_ints = on
        })
    }

    pub(crate) fn set_return_arrays<'a>(
        &self,
        cx: &mut JsScope<'a>,
        value: JsLocal<'a>,
    ) -> JsResult<()> {
        self.set_flag(cx.global(), value.to_js(), "returnArrays", |flags, on| {
            flags.return_arrays = on
        })
    }

    pub(crate) fn set_allow_bare_named_parameters<'a>(
        &self,
        cx: &mut JsScope<'a>,
        value: JsLocal<'a>,
    ) -> JsResult<()> {
        self.set_flag(
            cx.global(),
            value.to_js(),
            "allowBareNamedParameters",
            |flags, on| flags.allow_bare_names = on,
        )
    }

    /// Node calls the argument of this one `enabled`.
    pub(crate) fn set_allow_unknown_named_parameters<'a>(
        &self,
        cx: &mut JsScope<'a>,
        value: JsLocal<'a>,
    ) -> JsResult<()> {
        self.set_flag(cx.global(), value.to_js(), "enabled", |flags, on| {
            flags.allow_unknown_names = on
        })
    }
}

/// The object that `next()` and `return()` answer with.
fn iteration(global: &JSGlobalObject, done: bool, value: JSValue) -> JSValue {
    let result = null_prototype_object(global);
    result.put(global, "done", JSValue::from(done));
    result.put(global, "value", value);
    result
}

pub struct StatementSyncIterator {
    generation: u32,
    done: Cell<bool>,
}

impl StatementSyncIterator {
    pub(crate) fn call<'a>(heap: &JsHeap<'a>) -> bun_jsc::bindgen::Result<'a, JsLocal<'a>> {
        StatementSync::call(heap)
    }

    /// An iterator that is done stays done, whatever becomes of its statement.
    pub(crate) fn next<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let global = cx.global();
        if self.done.get() {
            return Ok(iteration(global, true, JSValue::NULL));
        }
        let object = iterator_js::statement_get_cached(this_value.to_js())
            .unwrap_or(JSValue::UNDEFINED);
        let Some(statement) = object.as_class_ref::<StatementSync>() else {
            return Err(invalid_state(global, "statement has been finalized"));
        };
        let core = statement.core.clone();
        let handle = statement.handle.clone();
        core.busy(cx, Some(&handle), |cx| {
            let global = cx.global();
            statement.require(global)?;
            if self.generation != handle.generation.get() {
                return Err(invalid_state(global, "iterator was invalidated"));
            }
            statement.require_idle(global)?;
            let stmt = handle.stmt.get();
            handle.while_stepping(|| {
                let status = unsafe { ffi::sqlite3_step(stmt) };
                if status != ffi::ROW && status != ffi::DONE {
                    unsafe { ffi::sqlite3_reset(stmt) };
                    self.done.set(true);
                    pending_exception(global)?;
                    return Err(error_of_statement(global, stmt));
                }
                pending_exception(global)?;
                if status == ffi::ROW {
                    let row = statement.row(global)?;
                    return Ok(iteration(global, false, row));
                }
                unsafe { ffi::sqlite3_reset(stmt) };
                self.done.set(true);
                Ok(iteration(global, true, JSValue::NULL))
            })
        })
    }

    /// `for..of` calls it on `break`, so it does nothing to a statement that has been closed or that has gone on to
    /// another run.
    pub(crate) fn finish<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let object = iterator_js::statement_get_cached(this_value.to_js())
            .unwrap_or(JSValue::UNDEFINED);
        let done = self.done.replace(true);
        if !done
            && let Some(statement) = object.as_class_ref::<StatementSync>()
            && !statement.is_finalized()
            && !statement.handle.is_stepping()
            && self.generation == statement.handle.generation.get()
        {
            let core = statement.core.clone();
            let handle = statement.handle.clone();
            core.busy(cx, Some(&handle), |cx| {
                statement.reset();
                pending_exception(cx.global())
            })?;
        }
        Ok(iteration(cx.global(), true, JSValue::NULL))
    }
}
