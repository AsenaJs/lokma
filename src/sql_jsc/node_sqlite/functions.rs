//! The script that SQLite calls for `node:sqlite`: user functions, the authorizer and the callbacks of
//! `applyChangeset()`.
//!
//! The database object marks what they call. What a callback throws stays pending: whoever called SQLite looks for it
//! before the result code.

use core::ffi::{c_char, c_int, c_void};

use bun_jsc::Strong;

use crate::jsc::{JSGlobalObject, JSValue, JsError, JsResult, MarkedArgumentBuffer};
use crate::node_sqlite::database::{Core, int_of, js};
use crate::node_sqlite::value::{Converted, from_js, to_js};
use crate::sqlite::connection::script_is_forbidden;
use crate::sqlite::error::{c_bytes, text_to_js};
use crate::sqlite::ffi;
use crate::sqlite::value::{Sink, Source};

pub(crate) struct Function {
    /// Outlives the functions: they go when it closes SQLite.
    pub(crate) core: *const Core,
    /// Where the four values of the function start in `callbacks`: the function or `step`, `start`, `inverse`,
    /// `result`.
    pub(crate) first_slot: u32,
    pub(crate) use_big_int_arguments: bool,
}

const STEP: u32 = 0;
const START: u32 = 1;
const INVERSE: u32 = 2;
const RESULT: u32 = 3;

impl Function {
    fn core(&self) -> &Core {
        unsafe { &*self.core }
    }

    fn global(&self) -> &JSGlobalObject {
        &self.core().global
    }

    fn callback(&self, which: u32) -> JsResult<JSValue> {
        let object = self.core().object.get();
        if object.is_empty() {
            return Ok(JSValue::UNDEFINED);
        }
        match js::callbacks_get_cached(object) {
            Some(callbacks) => callbacks.get_direct_index(self.global(), self.first_slot + which),
            None => Ok(JSValue::UNDEFINED),
        }
    }

    /// Calls `callback` with `first`, if there is one, and then the SQL arguments.
    fn call_with(
        &self,
        callback: JSValue,
        first: Option<JSValue>,
        arguments: &[*mut ffi::sqlite3_value],
    ) -> JsResult<JSValue> {
        let global = self.global();
        MarkedArgumentBuffer::new(|roots| {
            let mut values = Vec::with_capacity(arguments.len() + 1);
            if let Some(first) = first {
                roots.append(first);
                values.push(first);
            }
            for &argument in arguments {
                let value = to_js(
                    global,
                    Source::Argument(argument),
                    self.use_big_int_arguments,
                )?;
                roots.append(value);
                values.push(value);
            }
            callback.call_for_running_script(global, JSValue::UNDEFINED, &values)
        })
    }

    /// The messages are those of Node; `sqlite3_step` makes an `ERR_SQLITE_ERROR` of them.
    fn set_result(&self, context: *mut ffi::sqlite3_context, value: JSValue) -> JsResult<()> {
        let value = if value.is_undefined() {
            JSValue::NULL
        } else {
            value
        };
        let message = match from_js(self.global(), Sink::Result(context), value)? {
            Converted::Code(_) => return Ok(()),
            Converted::BigIntTooLarge => c"BigInt value is too large for SQLite",
            Converted::Unsupported if value.as_any_promise().is_some() => {
                c"Asynchronous user-defined functions are not supported"
            }
            Converted::Unsupported => {
                c"Returned JavaScript value cannot be converted to a SQLite value"
            }
        };
        unsafe { ffi::sqlite3_result_error(context, message.as_ptr(), -1) };
        Ok(())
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
    let global = function.global();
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

/// The accumulator of the group, made with `start`, which a function makes. `None` without memory for it.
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
            value: Strong::create(JSValue::UNDEFINED, function.global()),
            is_window: false,
        }));
    }
    let mut first = function.callback(START)?;
    if first.is_callable() {
        first = first.call_for_running_script(function.global(), JSValue::NULL, &[])?;
    }
    let accumulator = unsafe { &mut **slot };
    accumulator.value.set(function.global(), first);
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
            accumulator.value.set(function.global(), next);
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

/// A window function gives its results through `value`. `finish` then only ends it.
///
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
                value =
                    result.call_for_running_script(function.global(), JSValue::NULL, &[value])?;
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
    name: *const c_char,
    argument_count: c_int,
    flags: c_int,
    function: Function,
    aggregate: Option<bool>,
) -> c_int {
    let data = Box::into_raw(Box::new(function)).cast::<c_void>();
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

fn ask_authorizer(core: &Core, action: c_int, details: [&[u8]; 4], present: [bool; 4]) -> JsResult<c_int> {
    let global: &JSGlobalObject = &core.global;
    let object = core.object.get();
    if object.is_empty() {
        return Ok(ffi::DENY);
    }
    let Some(callback) = js::authorizer_get_cached(object) else {
        return Ok(ffi::OK);
    };
    let _scope = bun_jsc::ValueScope::open();
    let answer = MarkedArgumentBuffer::new(|roots| {
        let mut arguments = vec![JSValue::js_number(f64::from(action))];
        for (detail, present) in details.into_iter().zip(present) {
            let value = if present {
                text_to_js(global, detail)?
            } else {
                JSValue::NULL
            };
            roots.append(value);
            arguments.push(value);
        }
        callback.call_for_running_script(global, JSValue::UNDEFINED, &arguments)
    })?;
    let Some(code) = int_of(answer) else {
        return Err(global.throw_type_error(format_args!(
            "Authorizer callback must return an integer authorization code"
        )));
    };
    if ![ffi::OK, ffi::DENY, ffi::IGNORE].contains(&code) {
        return Err(global.throw_value(global.create_range_error_instance(format_args!(
            "Authorizer callback returned a invalid authorization code"
        ))));
    }
    Ok(code)
}

/// SAFETY: `sqlite3_set_authorizer` calls it, with the `Core` of [`set_authorizer`].
unsafe extern "C" fn authorize(
    core: *mut c_void,
    action: c_int,
    first: *const c_char,
    second: *const c_char,
    third: *const c_char,
    fourth: *const c_char,
) -> c_int {
    if script_is_forbidden() {
        return ffi::DENY;
    }
    let core = unsafe { &*core.cast::<Core>() };
    if core.global.has_exception() {
        return ffi::DENY;
    }
    let pointers = [first, second, third, fourth];
    let details = pointers.map(|pointer| unsafe { c_bytes(pointer) });
    let present = pointers.map(|pointer| !pointer.is_null());
    ask_authorizer(core, action, details, present).unwrap_or(ffi::DENY)
}

/// With `core` `None` there is no authorizer any more. Returns the result code of SQLite.
pub(crate) fn set_authorizer(db: *mut ffi::sqlite3, core: Option<*const Core>) -> c_int {
    let authorizer: ffi::Authorizer = if core.is_some() {
        Some(authorize)
    } else {
        None
    };
    let data = core.map_or(core::ptr::null_mut(), |core| core.cast_mut().cast::<c_void>());
    unsafe { ffi::sqlite3_set_authorizer(db, authorizer, data) }
}

struct Apply<'a> {
    global: &'a JSGlobalObject,
    on_conflict: Option<JSValue>,
    filter: Option<JSValue>,
}

/// Node gives SQLite only an integer. Anything else is `-1`, which `sqlite3changeset_apply` refuses with
/// `SQLITE_MISUSE`.
///
/// SAFETY: `sqlite3changeset_apply` calls it, with the `Apply` of [`apply_changeset`].
unsafe extern "C" fn on_conflict(
    context: *mut c_void,
    conflict: c_int,
    _: *mut ffi::sqlite3_changeset_iter,
) -> c_int {
    let apply = unsafe { &*context.cast::<Apply>() };
    let Some(callback) = apply.on_conflict else {
        return ffi::CHANGESET_ABORT;
    };
    if apply.global.has_exception() {
        return ffi::CHANGESET_ABORT;
    }
    let _scope = bun_jsc::ValueScope::open();
    let arguments = [JSValue::js_number(f64::from(conflict))];
    match callback.call_for_running_script(apply.global, JSValue::NULL, &arguments) {
        Ok(answer) => int_of(answer).unwrap_or(-1),
        Err(_) => ffi::CHANGESET_ABORT,
    }
}

/// SAFETY: as [`on_conflict`].
unsafe extern "C" fn filter_table(context: *mut c_void, table: *const c_char) -> c_int {
    let apply = unsafe { &*context.cast::<Apply>() };
    let Some(callback) = apply.filter else {
        return 1;
    };
    if apply.global.has_exception() {
        return 0;
    }
    let _scope = bun_jsc::ValueScope::open();
    let answer = text_to_js(apply.global, unsafe { c_bytes(table) })
        .and_then(|table| callback.call_for_running_script(apply.global, JSValue::NULL, &[table]));
    match answer {
        Ok(answer) => c_int::from(answer.to_boolean()),
        Err(_) => 0,
    }
}

/// Returns the result code of SQLite, which reads `changeset` while the callbacks run and does not write it.
pub(crate) fn apply_changeset(
    global: &JSGlobalObject,
    db: *mut ffi::sqlite3,
    changeset: &mut [u8],
    conflict: Option<JSValue>,
    filter: Option<JSValue>,
) -> c_int {
    let apply = Apply {
        global,
        on_conflict: conflict,
        filter,
    };
    unsafe {
        ffi::sqlite3changeset_apply(
            db,
            changeset.len() as c_int,
            changeset.as_mut_ptr().cast(),
            Some(filter_table),
            Some(on_conflict),
            core::ptr::from_ref(&apply).cast_mut().cast(),
        )
    }
}
