//! The script that SQLite calls: `db.function()`, `db.aggregate()` and the update hook.
//!
//! The database object marks the functions. A `Strong` in the context that SQLite owns would leak a database that one
//! of its callbacks closes over. What a callback throws stays pending: whoever called `sqlite3_step` looks for it
//! before the result code of SQLite.

use core::ffi::{c_char, c_int, c_void};

use bun_jsc::{GlobalRef, Strong};

use crate::jsc::{JSGlobalObject, JSValue, JsError, JsResult, MarkedArgumentBuffer};
use crate::sqlite::connection::{Connection, Flag, report_exception, script_is_forbidden};
use crate::sqlite::database::{Database, js};
use crate::sqlite::error::{c_bytes, text_to_js};
use crate::sqlite::ffi;
use crate::sqlite::value::{Converted, Sink, Source, from_js, integer_to_js, to_js};

pub(crate) struct Function {
    pub(crate) global: GlobalRef,
    /// The database object, which marks `callbacks`. A statement or an argument of the call that steps keeps it alive.
    pub(crate) database: JSValue,
    /// Outlives the functions: they go when it closes SQLite.
    pub(crate) connection: *const Connection,
    pub(crate) name: bun_core::String,
    /// Where the four values of the function start in `callbacks`: the function or `step`, `start`, `inverse`,
    /// `result`.
    pub(crate) first_slot: u32,
    pub(crate) safe_integers: bool,
}

const STEP: u32 = 0;
const START: u32 = 1;
const INVERSE: u32 = 2;
const RESULT: u32 = 3;

impl Function {
    fn connection(&self) -> &Connection {
        unsafe { &*self.connection }
    }

    fn callback(&self, which: u32) -> JsResult<JSValue> {
        match js::callbacks_get_cached(self.database) {
            Some(callbacks) => callbacks.get_direct_index(&self.global, self.first_slot + which),
            None => Ok(JSValue::UNDEFINED),
        }
    }

    fn call(&self, callback: JSValue, arguments: &[JSValue]) -> JsResult<JSValue> {
        let _busy = Flag::set(&self.connection().in_callback, true);
        callback.call_for_running_script(&self.global, JSValue::UNDEFINED, arguments)
    }

    /// Calls `callback` with `first`, if there is one, and then the SQL arguments.
    fn call_with(
        &self,
        callback: JSValue,
        first: Option<JSValue>,
        arguments: &[*mut ffi::sqlite3_value],
    ) -> JsResult<JSValue> {
        let global: &JSGlobalObject = &self.global;
        MarkedArgumentBuffer::new(|roots| {
            let mut values = Vec::with_capacity(arguments.len() + 1);
            if let Some(first) = first {
                roots.append(first);
                values.push(first);
            }
            for &argument in arguments {
                let value = to_js(global, Source::Argument(argument), self.safe_integers)?;
                roots.append(value);
                values.push(value);
            }
            self.call(callback, &values)
        })
    }

    fn set_result(&self, context: *mut ffi::sqlite3_context, value: JSValue) -> JsResult<()> {
        let global: &JSGlobalObject = &self.global;
        match from_js(global, Sink::Result(context), value, self.safe_integers)? {
            Converted::Code(_) => Ok(()),
            Converted::Unsupported => Err(global.throw_type_error(format_args!(
                "User-defined function {}() returned an invalid value",
                self.name
            ))),
        }
    }
}

/// The statement that called the function fails.
fn fail(context: *mut ffi::sqlite3_context) {
    unsafe { ffi::sqlite3_result_error(context, c"".as_ptr(), 0) };
}

/// Runs `body` for a callback, if script can run, and fails the statement if an exception is pending after it.
///
/// SAFETY: `context` is that of a callback of a function that [`create`] made, which is running.
unsafe fn enter(context: *mut ffi::sqlite3_context, body: impl FnOnce(&Function) -> JsResult<()>) {
    if script_is_forbidden() {
        return fail(context);
    }
    let function = unsafe { &*ffi::sqlite3_user_data(context).cast::<Function>() };
    let global: &JSGlobalObject = &function.global;
    if global.has_exception() {
        return fail(context);
    }
    let _scope = bun_jsc::ValueScope::open();
    if let Err(JsError::OutOfMemory) = body(function) {
        let _ = global.throw_out_of_memory();
    }
    if global.has_exception() {
        fail(context);
    }
}

/// SAFETY: `argv` has `argc` values.
unsafe fn arguments_of<'a>(
    argc: c_int,
    argv: *mut *mut ffi::sqlite3_value,
) -> &'a [*mut ffi::sqlite3_value] {
    let count = usize::try_from(argc).unwrap_or(0);
    if count == 0 {
        return &[];
    }
    unsafe { core::slice::from_raw_parts(argv, count) }
}

/// SAFETY: `sqlite3_create_function_v2` calls it, as for [`enter`].
unsafe extern "C" fn call_scalar(
    context: *mut ffi::sqlite3_context,
    argc: c_int,
    argv: *mut *mut ffi::sqlite3_value,
) {
    unsafe {
        let arguments = arguments_of(argc, argv);
        enter(context, |function| {
            let callback = function.callback(STEP)?;
            let result = function.call_with(callback, None, arguments)?;
            function.set_result(context, result)
        });
    }
}

/// Lives from the first step of a group to `finish`. A window function keeps it from one `sqlite3_step` to the next,
/// so it is a root.
struct Accumulator {
    value: Strong,
    is_window: bool,
}

/// Where `sqlite3_aggregate_context` keeps the pointer to the accumulator. It starts as null.
///
/// SAFETY: as [`enter`], for an aggregate. `size` 0 makes none.
unsafe fn accumulator_slot(
    context: *mut ffi::sqlite3_context,
    size: usize,
) -> Option<*mut *mut Accumulator> {
    let slot = unsafe { ffi::sqlite3_aggregate_context(context, size as c_int) };
    (!slot.is_null()).then(|| slot.cast())
}

/// The accumulator of the group, made with `start`. `None` without memory for it. `finish` finds `undefined` if
/// `start` throws.
///
/// SAFETY: as [`enter`], for an aggregate.
unsafe fn accumulator<'a>(
    context: *mut ffi::sqlite3_context,
    function: &Function,
) -> JsResult<Option<&'a mut Accumulator>> {
    let Some(slot) = (unsafe { accumulator_slot(context, size_of::<*mut Accumulator>()) }) else {
        return Ok(None);
    };
    unsafe {
        if !(*slot).is_null() {
            return Ok(Some(&mut **slot));
        }
        *slot = Box::into_raw(Box::new(Accumulator {
            value: Strong::create(JSValue::UNDEFINED, &function.global),
            is_window: false,
        }));
    }
    let mut first = function.callback(START)?;
    if first.is_callable() {
        first = function.call(first, &[])?;
    }
    let accumulator = unsafe { &mut **slot };
    accumulator.value.set(&function.global, first);
    Ok(Some(accumulator))
}

/// SAFETY: as [`enter`], for an aggregate, from its `finish`. The box is freed once, since the slot is cleared.
unsafe fn destroy_accumulator(context: *mut ffi::sqlite3_context) {
    unsafe {
        if let Some(slot) = accumulator_slot(context, 0)
            && !(*slot).is_null()
        {
            drop(Box::from_raw(*slot));
            *slot = core::ptr::null_mut();
        }
    }
}

/// SAFETY: as [`enter`], for an aggregate.
unsafe fn step_or_inverse(
    context: *mut ffi::sqlite3_context,
    argc: c_int,
    argv: *mut *mut ffi::sqlite3_value,
    which: u32,
) {
    unsafe {
        let arguments = arguments_of(argc, argv);
        enter(context, |function| {
            let Some(accumulator) = accumulator(context, function)? else {
                return Ok(());
            };
            let callback = function.callback(which)?;
            let next = function.call_with(callback, Some(accumulator.value.get()), arguments)?;
            if !next.is_undefined() {
                accumulator.value.set(&function.global, next);
            }
            Ok(())
        });
    }
}

/// SAFETY: as [`step_or_inverse`].
unsafe extern "C" fn call_step(
    context: *mut ffi::sqlite3_context,
    argc: c_int,
    argv: *mut *mut ffi::sqlite3_value,
) {
    unsafe { step_or_inverse(context, argc, argv, STEP) };
}

/// SAFETY: as [`step_or_inverse`].
unsafe extern "C" fn call_inverse(
    context: *mut ffi::sqlite3_context,
    argc: c_int,
    argv: *mut *mut ffi::sqlite3_value,
) {
    unsafe { step_or_inverse(context, argc, argv, INVERSE) };
}

/// SAFETY: as [`enter`], for an aggregate.
unsafe fn value_or_final(context: *mut ffi::sqlite3_context, is_final: bool) {
    unsafe {
        enter(context, |function| {
            let Some(accumulator) = accumulator(context, function)? else {
                return Ok(());
            };
            if is_final && accumulator.is_window {
                return Ok(());
            }
            accumulator.is_window = !is_final;
            let mut value = accumulator.value.get();
            let result = function.callback(RESULT)?;
            if result.is_callable() {
                value = function.call(result, &[value])?;
            }
            function.set_result(context, value)
        });
        if is_final {
            destroy_accumulator(context);
        }
    }
}

/// SAFETY: as [`value_or_final`].
unsafe extern "C" fn call_value(context: *mut ffi::sqlite3_context) {
    unsafe { value_or_final(context, false) };
}

/// SAFETY: as [`value_or_final`].
unsafe extern "C" fn call_final(context: *mut ffi::sqlite3_context) {
    unsafe { value_or_final(context, true) };
}

/// SQLite calls it once, also when the function cannot be made, and while the collector sweeps: it touches no cell.
///
/// SAFETY: `function` is the box that [`create`] gave to SQLite.
unsafe extern "C" fn destroy(function: *mut c_void) {
    drop(unsafe { Box::from_raw(function.cast::<Function>()) });
}

/// `aggregate` is `None` for a scalar function, and otherwise whether there is an `inverse`. `name` ends in a NUL.
/// Returns the result code of SQLite.
pub(crate) fn create(
    db: *mut ffi::sqlite3,
    name: &[u8],
    argument_count: c_int,
    flags: c_int,
    function: Function,
    aggregate: Option<bool>,
) -> c_int {
    let data = Box::into_raw(Box::new(function)).cast::<c_void>();
    let name = name.as_ptr().cast::<c_char>();
    unsafe {
        match aggregate {
            None => ffi::sqlite3_create_function_v2(
                db,
                name,
                argument_count,
                flags,
                data,
                Some(call_scalar),
                None,
                None,
                Some(destroy),
            ),
            Some(has_inverse) => ffi::sqlite3_create_window_function(
                db,
                name,
                argument_count,
                flags,
                data,
                Some(call_step),
                Some(call_final),
                if has_inverse { Some(call_value) } else { None },
                if has_inverse {
                    Some(call_inverse)
                } else {
                    None
                },
                Some(destroy),
            ),
        }
    }
}

/// `db.onInsert`, `db.onUpdate` or `db.onDelete` of the database object, for an operation of SQLite.
pub(crate) fn hook_of(database: JSValue, operation: c_int) -> Option<JSValue> {
    match operation {
        ffi::INSERT_OPERATION => js::insert_hook_get_cached(database),
        ffi::UPDATE_OPERATION => js::update_hook_get_cached(database),
        ffi::DELETE_OPERATION => js::delete_hook_get_cached(database),
        _ => None,
    }
}

fn call_hook(
    database: &Database,
    operation: c_int,
    schema: &[u8],
    table: &[u8],
    rowid: i64,
) -> JsResult<()> {
    let value = database.value.get();
    let Some(hook) = hook_of(value, operation) else {
        return Ok(());
    };
    let global: &JSGlobalObject = &database.global;
    let _scope = bun_jsc::ValueScope::open();
    let wrapper = js::wrapper_get_cached(value).unwrap_or(JSValue::UNDEFINED);
    MarkedArgumentBuffer::new(|roots| {
        roots.append(wrapper);
        let table = text_to_js(global, table)?;
        roots.append(table);
        let rowid = integer_to_js(global, rowid, database.hooks_use_big_int.get())?;
        roots.append(rowid);
        let schema = text_to_js(global, schema)?;
        roots.append(schema);
        hook.call_for_running_script(global, wrapper, &[wrapper, table, rowid, schema])
            .map(drop)
    })
}

/// SAFETY: `sqlite3_update_hook` calls it, with the `Database` of [`set_update_hook`].
unsafe extern "C" fn on_update(
    database: *mut c_void,
    operation: c_int,
    schema: *const c_char,
    table: *const c_char,
    rowid: i64,
) {
    if script_is_forbidden() {
        return;
    }
    let database = unsafe { &*database.cast::<Database>() };
    let global: &JSGlobalObject = &database.global;
    if global.has_exception() {
        return;
    }
    let (schema, table) = unsafe { (c_bytes(schema), c_bytes(table)) };
    let _busy = Flag::set(&database.connection.in_callback, true);
    if call_hook(database, operation, schema, table, rowid).is_err() {
        report_exception(global);
    }
}

/// With `database` `None` there is no hook any more.
pub(crate) fn set_update_hook(db: *mut ffi::sqlite3, database: Option<*const Database>) {
    let hook: ffi::UpdateHook = if database.is_some() {
        Some(on_update)
    } else {
        None
    };
    let data = database.map_or(core::ptr::null_mut(), |database| {
        database.cast_mut().cast::<c_void>()
    });
    unsafe { ffi::sqlite3_update_hook(db, hook, data) };
}
