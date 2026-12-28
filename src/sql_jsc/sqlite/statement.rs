//! `statement.native` of `bun:sqlite`: a prepared statement.
//!
//! A statement pointer that goes to SQLite here is not null and live: [`Statement::prepared`] checks it, and nothing
//! finalizes it while the connection is in a callback.

use core::ffi::c_int;
use std::cell::{Cell, RefCell};
use std::collections::BTreeMap;
use std::rc::Rc;

use bstr::ByteSlice;
use bun_jsc::JsClass;
use bun_jsc::bindgen::{JsLocal, JsScope, JsWrapper};
use bun_sql::shared::array_index;

use crate::jsc::{JSGlobalObject, JSValue, JsError, JsResult, MarkedArgumentBuffer};
use crate::sqlite::bind::{Binder, Parameters, parameter_count};
use crate::sqlite::connection::{Connection, Flag, StatementHandle};
use crate::sqlite::database::{NulTerminated, Statements, changes_since, run_statements};
use crate::sqlite::error::{c_bytes, text_to_js, throw_error_of};
use crate::sqlite::ffi;
use crate::sqlite::value::{Source, to_js, to_js_bytes};

pub(crate) use crate::generated_bindgen::sqlite::js_SQLStatement as js;

#[derive(Clone)]
enum ColumnKey {
    Index(u32),
    Name(bun_core::String),
}

/// The keys of a row object, built once per statement.
struct RowShape {
    /// Every column name with its NUL, in column order. SQLite changes them only when a step prepares the statement
    /// again.
    names: Vec<u8>,
    /// In property order, with the column that gives the value.
    columns: Vec<(ColumnKey, c_int)>,
}

pub struct Statement {
    connection: Rc<Connection>,
    id: u64,
    handle: Rc<StatementHandle>,
    memory_used: usize,
    parameters: Parameters,
    safe_integers: Cell<bool>,
    shape: RefCell<Option<Rc<RowShape>>>,
}

/// The run of a statement ends with the call that stepped it, however that call is left: a write that stayed on a row
/// would be committed by whatever ended it later.
struct Run<'a> {
    handle: &'a StatementHandle,
    armed: bool,
}

impl<'a> Run<'a> {
    fn new(handle: &'a StatementHandle) -> Self {
        Run {
            handle,
            armed: true,
        }
    }

    fn keep(mut self) {
        self.armed = false;
    }
}

impl Drop for Run<'_> {
    fn drop(&mut self) {
        let statement = self.handle.stmt.get();
        if self.armed && !statement.is_null() {
            unsafe { ffi::sqlite3_reset(statement) };
        }
    }
}

/// `SQLITE_ROW` or `SQLITE_DONE`. Anything else is thrown.
fn step(global: &JSGlobalObject, statement: *mut ffi::sqlite3_stmt) -> JsResult<c_int> {
    let status = unsafe { ffi::sqlite3_step(statement) };
    if global.has_exception() {
        return Err(JsError::Thrown);
    }
    if status != ffi::ROW && status != ffi::DONE {
        return Err(throw_error_of(global, unsafe {
            ffi::sqlite3_db_handle(statement)
        }));
    }
    Ok(status)
}

fn reset(global: &JSGlobalObject, statement: *mut ffi::sqlite3_stmt) -> JsResult<()> {
    if unsafe { ffi::sqlite3_reset(statement) } != ffi::OK {
        return Err(throw_error_of(global, unsafe {
            ffi::sqlite3_db_handle(statement)
        }));
    }
    Ok(())
}

/// A number that only this run of the statement has. (EXPLAIN does not count as a run.)
fn run_count_of(statement: *mut ffi::sqlite3_stmt) -> i32 {
    unsafe { ffi::sqlite3_stmt_status(statement, ffi::STMTSTATUS_RUN, 0) }
}

fn column_count_of(statement: *mut ffi::sqlite3_stmt) -> c_int {
    unsafe { ffi::sqlite3_column_count(statement) }
}

/// The name of a column. Valid until the statement is prepared again.
///
/// SAFETY: `statement` is live, and stays so while the result is used.
unsafe fn column_name<'a>(statement: *mut ffi::sqlite3_stmt, column: c_int) -> &'a [u8] {
    unsafe { c_bytes(ffi::sqlite3_column_name(statement, column)) }
}

impl Statement {
    /// Takes over `statement` of `connection`, and makes the object for it.
    pub(crate) fn create(
        global: &JSGlobalObject,
        database: JSValue,
        connection: Rc<Connection>,
        statement: *mut ffi::sqlite3_stmt,
        flags: Statements,
    ) -> (JSValue, Rc<StatementHandle>) {
        let memory_used =
            unsafe { ffi::sqlite3_stmt_status(statement, ffi::STMTSTATUS_MEMUSED, 0) };
        let handle = Rc::new(StatementHandle {
            stmt: Cell::new(statement),
            owned_by_database: Cell::new(flags.contains(Statements::OWNED_BY_DATABASE)),
            finalized_by_close: Cell::new(false),
        });
        let value = Statement {
            id: connection.add_statement(handle.clone()),
            connection,
            handle: handle.clone(),
            memory_used: usize::try_from(memory_used).unwrap_or(0),
            parameters: Parameters::new(flags.contains(Statements::STRICT)),
            safe_integers: Cell::new(flags.contains(Statements::SAFE_INTEGERS)),
            shape: RefCell::new(None),
        }
        .to_js(global);
        js::database_set_cached(value, global, database);
        (value, handle)
    }

    pub(crate) fn connection(&self) -> &Connection {
        &self.connection
    }

    pub(crate) fn binder<'a>(
        &'a self,
        global: &'a JSGlobalObject,
        statement: *mut ffi::sqlite3_stmt,
    ) -> Binder<'a> {
        Binder {
            global,
            connection: &self.connection,
            stmt: statement,
            statement: Some(&self.handle),
            parameters: &self.parameters,
            safe_integers: self.safe_integers.get(),
        }
    }

    pub(crate) fn estimated_size(&self) -> usize {
        self.memory_used
    }

    fn finalized(&self, global: &JSGlobalObject) -> JsError {
        global.throw(format_args!("{}", self.handle.finalized_message()))
    }

    /// The statement, for a call on a connection that is free.
    fn prepared(&self, global: &JSGlobalObject) -> JsResult<*mut ffi::sqlite3_stmt> {
        if self.handle.stmt.get().is_null() {
            return Err(self.finalized(global));
        }
        self.connection.check_free(global)?;
        let statement = self.handle.stmt.get();
        if statement.is_null() {
            return Err(self.finalized(global));
        }
        Ok(statement)
    }

    /// The run that starts here takes the cursor from the one before it.
    fn reset_and_bind(
        &self,
        global: &JSGlobalObject,
        arguments: JSValue,
    ) -> JsResult<*mut ffi::sqlite3_stmt> {
        let statement = self.prepared(global)?;
        reset(global, statement)?;
        if !arguments.is_undefined() {
            self.binder(global, statement).bind(arguments, false)?;
        }
        Ok(statement)
    }

    fn drop_row_shape(&self) {
        *self.shape.borrow_mut() = None;
    }

    fn column_key(
        &self,
        global: &JSGlobalObject,
        transform: Option<JSValue>,
        name: &[u8],
    ) -> JsResult<(Vec<u16>, ColumnKey)> {
        let name = name.to_str_lossy();
        let key = match transform {
            None => bun_core::String::create_atom_if_possible(name.as_bytes()),
            Some(transform) => {
                let _busy = Flag::set(&self.connection.in_callback, true);
                let argument = text_to_js(global, name.as_bytes())?;
                let key =
                    transform.call_for_running_script(global, JSValue::UNDEFINED, &[argument])?;
                key.to_bun_string(global)?
            }
        };
        let units = (0..key.length()).map(|i| key.char_at(i)).collect();
        let index = array_index(&key.to_utf8());
        Ok(match index {
            Some(index) => (units, ColumnKey::Index(index)),
            None => (units, ColumnKey::Name(key)),
        })
    }

    /// After a `sqlite3_step` that returned a row: the first one of a run, or one after `drop_row_shape`. As in
    /// `{ a: 1, b: 2, a: 3 }`, the key stays where it first was, and the last value wins. A column name transform
    /// cannot finalize the statement, since the connection is busy while it runs.
    fn update_row_shape(&self, global: &JSGlobalObject, this_value: JSValue) -> JsResult<()> {
        let statement = self.handle.stmt.get();
        let reprepared =
            unsafe { ffi::sqlite3_stmt_status(statement, ffi::STMTSTATUS_REPREPARE, 1) != 0 };
        let current = self.shape.borrow().clone();
        if !reprepared && current.is_some() {
            return Ok(());
        }

        let count = column_count_of(statement);
        let mut names = Vec::new();
        for i in 0..count {
            names.extend_from_slice(unsafe { column_name(statement, i) });
            names.push(0);
        }
        if current.is_some_and(|shape| shape.names == names) {
            return Ok(());
        }
        self.drop_row_shape();

        let transform = js::column_name_transform_get_cached(this_value);
        let mut columns: Vec<(ColumnKey, c_int)> = Vec::new();
        let mut positions: BTreeMap<Vec<u16>, usize> = BTreeMap::new();
        for i in 0..count {
            let name = unsafe { column_name(statement, i) };
            let (units, key) = self.column_key(global, transform, name)?;
            match positions.get(&units) {
                Some(&position) => columns[position].1 = i,
                None => {
                    positions.insert(units, columns.len());
                    columns.push((key, i));
                }
            }
        }
        *self.shape.borrow_mut() = Some(Rc::new(RowShape { names, columns }));
        Ok(())
    }

    fn row(&self, cx: &mut JsScope<'_>, this_value: JSValue) -> JsResult<JSValue> {
        if self.shape.borrow().is_none() {
            self.update_row_shape(cx.global(), this_value)?;
        }
        let statement = self.handle.stmt.get();
        let shape = self.shape.borrow().clone();
        let columns = shape.as_ref().map_or(&[][..], |shape| &shape.columns[..]);

        let object = match js::user_prototype_get_cached(this_value)
            .and_then(|prototype| JsLocal::new(&cx.heap, prototype).as_object())
        {
            Some(prototype) => cx.heap.create_object_with_prototype(prototype).to_js(),
            None => JSValue::create_empty_object(cx.global(), columns.len()),
        };
        let global = cx.global();
        let safe_integers = self.safe_integers.get();
        for (key, column) in columns {
            let value = to_js(global, Source::Column(statement, *column), safe_integers)?;
            match key {
                ColumnKey::Index(index) => object.put_index(global, *index, value)?,
                ColumnKey::Name(name) => object.put_may_be_index(global, name, value)?,
            }
        }
        Ok(object)
    }

    /// The next row, or null at the end.
    fn step_iterator(
        &self,
        cx: &mut JsScope<'_>,
        this_value: JSValue,
        is_first_step: bool,
    ) -> JsResult<JSValue> {
        if step(cx.global(), self.handle.stmt.get())? == ffi::DONE {
            return Ok(JSValue::NULL);
        }
        if is_first_step {
            self.update_row_shape(cx.global(), this_value)?;
        }
        self.row(cx, this_value)
    }

    /// The array of what `make_row` makes of each row, starting at the one of `status`. Not with `push`: an indexed
    /// setter on a prototype would get the row in place of the array.
    fn collect(
        &self,
        cx: &mut JsScope<'_>,
        mut status: c_int,
        mut make_row: impl FnMut(&mut JsScope<'_>) -> JsResult<JSValue>,
    ) -> JsResult<JSValue> {
        let rows = JSValue::create_empty_array(cx.global(), 0)?;
        let mut length: u32 = 0;
        while status == ffi::ROW {
            cx.heap.check_termination()?;
            let _scope = bun_jsc::ValueScope::open();
            let row = make_row(cx)?;
            rows.put_index(cx.global(), length, row)?;
            length += 1;
            status = step(cx.global(), self.handle.stmt.get())?;
        }
        Ok(rows)
    }

    /// `values()` and `raw()`: a row is the array of what `convert` makes of each column.
    fn collect_arrays(
        &self,
        cx: &mut JsScope<'_>,
        arguments: JSValue,
        convert: impl Fn(&JSGlobalObject, Source) -> JsResult<JSValue>,
    ) -> JsResult<JSValue> {
        let statement = self.reset_and_bind(cx.global(), arguments)?;
        let run = Run::new(&self.handle);
        let status = step(cx.global(), statement)?;
        let column_count = column_count_of(statement);
        let rows = self.collect(cx, status, |cx| {
            let global = cx.global();
            MarkedArgumentBuffer::new(|values| {
                for i in 0..column_count {
                    values.append(convert(global, Source::Column(statement, i))?);
                }
                values.construct_array(global)
            })
        })?;
        run.keep();
        Ok(rows)
    }

    /// COMMIT and RELEASE are read-only, but they flush FTS5, which moves `sqlite3_total_changes64`.
    pub(crate) fn run<'a>(
        &self,
        cx: &mut JsScope<'a>,
        changes: JsLocal<'a>,
        bindings: JsLocal<'a>,
    ) -> JsResult<()> {
        let global = cx.global();
        let statement = self.reset_and_bind(global, bindings.to_js())?;
        let db = unsafe { ffi::sqlite3_db_handle(statement) };
        let (can_write, total_before) = unsafe {
            let can_write = ffi::sqlite3_stmt_readonly(statement) == 0;
            (
                can_write,
                if can_write {
                    ffi::sqlite3_total_changes64(db)
                } else {
                    0
                },
            )
        };

        let run = Run::new(&self.handle);
        while step(global, statement)? == ffi::ROW {
            cx_check(global)?;
        }
        run.keep();

        let count = if can_write {
            changes_since(db, total_before)
        } else {
            0
        };
        crate::sqlite::database::put_changes(
            global,
            changes.to_js(),
            db,
            count,
            self.safe_integers.get(),
        )
    }

    /// The other rows are not read. For INSERT ... RETURNING, which has made all its changes by the first row, the
    /// reset is the commit.
    pub(crate) fn get<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        bindings: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let statement = self.reset_and_bind(cx.global(), bindings.to_js())?;
        let run = Run::new(&self.handle);
        let row = self.step_iterator(cx, this_value.to_js(), true)?;
        run.keep();
        if row.is_null() {
            return Ok(row);
        }
        let global = cx.global();
        let status = unsafe { ffi::sqlite3_reset(statement) };
        if global.has_exception() {
            return Err(JsError::Thrown);
        }
        if status != ffi::OK {
            return Err(throw_error_of(global, unsafe {
                ffi::sqlite3_db_handle(statement)
            }));
        }
        Ok(row)
    }

    pub(crate) fn all<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        bindings: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let this_value = this_value.to_js();
        let statement = self.reset_and_bind(cx.global(), bindings.to_js())?;
        let run = Run::new(&self.handle);
        let status = step(cx.global(), statement)?;
        if status == ffi::ROW {
            self.update_row_shape(cx.global(), this_value)?;
        }
        let rows = self.collect(cx, status, |cx| self.row(cx, this_value))?;
        run.keep();
        Ok(rows)
    }

    /// The first row. The run stays for [`Statement::iterate_next`].
    pub(crate) fn iterate<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        bindings: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        self.reset_and_bind(cx.global(), bindings.to_js())?;
        let run = Run::new(&self.handle);
        let row = self.step_iterator(cx, this_value.to_js(), true)?;
        cx.heap.check_termination()?;
        run.keep();
        Ok(row)
    }

    /// A statement that is not busy has no run to go on with: a call that failed to bind has reset it without a new
    /// run.
    pub(crate) fn iterate_next<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        run_count: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let global = cx.global();
        let statement = self.prepared(global)?;
        if !is_number(run_count.to_js(), run_count_of(statement))
            || unsafe { ffi::sqlite3_stmt_busy(statement) } == 0
        {
            return Err(global.throw(format_args!(
                "This iterator was invalidated: its statement was run again. Use db.prepare() to get a statement with a cursor of its own."
            )));
        }
        let run = Run::new(&self.handle);
        let row = self.step_iterator(cx, this_value.to_js(), false)?;
        cx.heap.check_termination()?;
        run.keep();
        Ok(row)
    }

    /// For INSERT ... RETURNING that was left after a row, the reset is the commit, and it can fail.
    pub(crate) fn iterate_end<'a>(
        &self,
        cx: &mut JsScope<'a>,
        run_count: JsLocal<'a>,
    ) -> JsResult<()> {
        let global = cx.global();
        if self.handle.stmt.get().is_null() {
            return Ok(());
        }
        self.connection.check_free(global)?;
        let statement = self.handle.stmt.get();
        if !statement.is_null() && is_number(run_count.to_js(), run_count_of(statement)) {
            reset(global, statement)?;
        }
        Ok(())
    }

    pub(crate) fn values<'a>(
        &self,
        cx: &mut JsScope<'a>,
        bindings: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        self.collect_arrays(cx, bindings.to_js(), |global, source| {
            to_js(global, source, self.safe_integers.get())
        })
    }

    pub(crate) fn raw<'a>(&self, cx: &mut JsScope<'a>, bindings: JsLocal<'a>) -> JsResult<JSValue> {
        self.collect_arrays(cx, bindings.to_js(), to_js_bytes)
    }

    /// `statement.as(Class)`
    pub(crate) fn as_class<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        class: JsLocal<'a>,
    ) -> JsResult<()> {
        let global = cx.global();
        self.connection.check_free(global)?;
        let class = class.to_js();
        let prototype = if class.is_undefined() {
            JSValue::ZERO
        } else if class.is_object() {
            if !class.is_constructor() {
                return Err(global.throw_type_error(format_args!("Expected a constructor")));
            }
            let Some(prototype) = class.get_if_property_exists(global, b"prototype")? else {
                return Err(global
                    .throw_type_error(format_args!("Expected constructor to have a prototype")));
            };
            if !prototype.is_object() {
                return Err(global.throw_type_error(format_args!(
                    "Expected a constructor prototype to be an object"
                )));
            }
            prototype
        } else {
            return Err(global.throw_type_error(format_args!(
                "Expected class to be a constructor or undefined"
            )));
        };
        js::user_prototype_set_cached(this_value.to_js(), global, prototype);
        self.drop_row_shape();
        Ok(())
    }

    pub(crate) fn finalize_statement(&self, cx: &mut JsScope<'_>) -> JsResult<()> {
        if !self.handle.stmt.get().is_null() {
            self.connection.check_free(cx.global())?;
            self.connection.finalize_statement(&self.handle);
        }
        Ok(())
    }

    /// The SQL with the bound values in place.
    pub(crate) fn expanded_sql(&self, cx: &mut JsScope<'_>) -> JsResult<JSValue> {
        let text = unsafe { ffi::sqlite3_expanded_sql(self.handle.stmt.get()) };
        let result = text_to_js(cx.global(), unsafe { c_bytes(text) });
        unsafe { ffi::sqlite3_free(text.cast()) };
        result
    }

    pub(crate) fn get_run_count(&self, cx: &mut JsScope<'_>) -> JsResult<i32> {
        Ok(run_count_of(self.prepared(cx.global())?))
    }

    pub(crate) fn get_columns(&self, cx: &mut JsScope<'_>) -> JsResult<JSValue> {
        let global = cx.global();
        let statement = self.prepared(global)?;
        let count = column_count_of(statement);
        let columns = JSValue::create_empty_array(global, count as usize)?;
        for i in 0..count {
            let name = text_to_js(global, unsafe { column_name(statement, i) })?;
            columns.put_index(global, i as u32, name)?;
        }
        Ok(columns)
    }

    pub(crate) fn get_columns_count(&self, cx: &mut JsScope<'_>) -> JsResult<i32> {
        Ok(column_count_of(self.prepared(cx.global())?))
    }

    pub(crate) fn get_params_count(&self, cx: &mut JsScope<'_>) -> JsResult<i32> {
        Ok(parameter_count(self.prepared(cx.global())?) as i32)
    }

    pub(crate) fn get_is_finalized(&self) -> bool {
        self.handle.stmt.get().is_null()
    }

    pub(crate) fn get_readonly(&self, cx: &mut JsScope<'_>) -> JsResult<bool> {
        let statement = self.prepared(cx.global())?;
        Ok(unsafe { ffi::sqlite3_stmt_readonly(statement) != 0 })
    }

    /// The types of the first row, so the statement runs. Only one that writes nothing may.
    pub(crate) fn get_column_types(&self, cx: &mut JsScope<'_>) -> JsResult<JSValue> {
        let global = cx.global();
        let statement = self.prepared(global)?;
        if unsafe { ffi::sqlite3_stmt_readonly(statement) } == 0 {
            return Err(global.throw(format_args!(
                "columnTypes is not available for non-read-only statements (INSERT, UPDATE, DELETE, etc.)"
            )));
        }
        reset(global, statement)?;
        let _run = Run::new(&self.handle);
        let status = step(global, statement)?;

        let count = column_count_of(statement);
        MarkedArgumentBuffer::new(|types| {
            for i in 0..count {
                let kind = if status == ffi::ROW {
                    unsafe { ffi::sqlite3_column_type(statement, i) }
                } else {
                    ffi::NULL
                };
                let name: Option<&[u8]> = match kind {
                    ffi::INTEGER => Some(b"INTEGER"),
                    ffi::FLOAT => Some(b"FLOAT"),
                    ffi::TEXT => Some(b"TEXT"),
                    ffi::BLOB => Some(b"BLOB"),
                    ffi::NULL => Some(b"NULL"),
                    _ => None,
                };
                types.append(match name {
                    Some(name) => text_to_js(global, name)?,
                    None => JSValue::NULL,
                });
            }
            types.construct_array(global)
        })
    }

    pub(crate) fn get_declared_types(&self, cx: &mut JsScope<'_>) -> JsResult<JSValue> {
        let global = cx.global();
        let statement = self.prepared(global)?;
        let count = column_count_of(statement);
        let types = JSValue::create_empty_array(global, count as usize)?;
        for i in 0..count {
            let text = unsafe { ffi::sqlite3_column_decltype(statement, i) };
            let value = if text.is_null() {
                JSValue::NULL
            } else {
                text_to_js(global, unsafe { c_bytes(text) })?
            };
            types.put_index(global, i as u32, value)?;
        }
        Ok(types)
    }

    pub(crate) fn get_safe_integers(&self, cx: &mut JsScope<'_>) -> JsResult<bool> {
        self.prepared(cx.global())?;
        Ok(self.safe_integers.get())
    }

    pub(crate) fn set_safe_integers(&self, cx: &mut JsScope<'_>, value: bool) -> JsResult<()> {
        self.prepared(cx.global())?;
        self.safe_integers.set(value);
        Ok(())
    }

    /// `Bun.sql`'s `transform.column.from`: makes the key of a row object from the name of a column.
    pub(crate) fn set_column_name_transform<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        transform: JsLocal<'a>,
    ) -> JsResult<()> {
        let global = cx.global();
        self.prepared(global)?;
        let transform = transform.to_js();
        let transform = if transform.is_undefined_or_null() {
            JSValue::ZERO
        } else if transform.is_callable() {
            transform
        } else {
            return Err(global.throw_type_error(format_args!("Expected a function or null")));
        };
        js::column_name_transform_set_cached(this_value.to_js(), global, transform);
        self.drop_row_shape();
        Ok(())
    }

    /// For `Bun.sql`: runs what follows the statement in `sql`, the text that it was prepared from. The values of a
    /// query are the first statement's, so a later one with a parameter is refused. Returns how many rows changed, or
    /// undefined when nothing follows.
    pub(crate) fn run_tail<'a>(&self, cx: &mut JsScope<'a>, sql: JsLocal<'a>) -> JsResult<JSValue> {
        let global = cx.global();
        let statement = self.prepared(global)?;
        let sql = sql.to_js();
        if !sql.is_string_literal() {
            return Err(global.throw(format_args!("Expected SQL string")));
        }
        let sql = NulTerminated::new(global, sql)?;
        let (own_length, db) = unsafe {
            (
                c_bytes(ffi::sqlite3_sql(statement)).len(),
                ffi::sqlite3_db_handle(statement),
            )
        };
        let changes = run_statements(
            global,
            &self.connection,
            db,
            &sql,
            own_length.min(sql.len()),
            None,
            true,
        )?;
        Ok(match changes {
            Some(changes) => JSValue::js_number(changes as f64),
            None => JSValue::UNDEFINED,
        })
    }
}

fn cx_check(global: &JSGlobalObject) -> JsResult<()> {
    bun_jsc::bindgen::JsHeap::from_global(global).check_termination()
}

fn is_number(value: JSValue, expected: i32) -> bool {
    value.is_number() && value.as_number() == f64::from(expected)
}

impl Drop for Statement {
    fn drop(&mut self) {
        self.connection.release_statement(self.id);
    }
}
