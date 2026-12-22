//! Binds what script passed to the parameters of a statement. The statement that goes to SQLite here is live.

use core::ffi::c_int;
use std::cell::{Cell, RefCell};
use std::rc::Rc;

use bstr::ByteSlice;
use bun_core::WTFString;
use bun_jsc::StringJsc;
use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_sql::shared::array_index;

use crate::jsc::{JSGlobalObject, JSType, JSValue, JsError, JsResult};
use crate::sqlite::connection::{Connection, StatementHandle};
use crate::sqlite::error::{c_bytes, throw_error_of};
use crate::sqlite::ffi;
use crate::sqlite::value::{Converted, Sink, from_js};

pub(crate) struct ParameterName {
    /// "$a", ":a", "@a", "?2". `None` for a plain "?".
    prefixed: Option<bun_core::String>,
    /// "a". `None` when `index` is the key.
    bare: Option<bun_core::String>,
    /// The position of "?" and "?2", from 0. 1 for "$1".
    index: u32,
}

/// What a statement knows about its parameters.
#[derive(Default)]
pub(crate) struct Parameters {
    /// The bare key is tried first, and a parameter without a value throws.
    pub(crate) strict: Cell<bool>,
    /// Loaded at the first object of named parameters. Empty when no parameter has a name: the key of each one is
    /// its position.
    names: RefCell<Option<Rc<[ParameterName]>>>,
}

impl Parameters {
    pub(crate) fn new(strict: bool) -> Self {
        Parameters {
            strict: Cell::new(strict),
            names: RefCell::new(None),
        }
    }

    /// `statement` is live.
    fn names(&self, statement: *mut ffi::sqlite3_stmt) -> Rc<[ParameterName]> {
        if let Some(names) = self.names.borrow().as_ref() {
            return names.clone();
        }
        let count = parameter_count(statement);
        let mut names: Vec<ParameterName> = Vec::new();
        for i in 0..count {
            let name =
                unsafe { c_bytes(ffi::sqlite3_bind_parameter_name(statement, i as c_int + 1)) };
            if name.is_empty() {
                continue;
            }
            if names.is_empty() {
                names.extend((0..count).map(|index| ParameterName {
                    prefixed: None,
                    bare: None,
                    index,
                }));
            }
            let text = name.to_str_lossy();
            let parameter = &mut names[i as usize];
            parameter.prefixed = Some(bun_core::String::clone_utf8(text.as_bytes()));
            if name[0] == b'?' {
                continue;
            }
            let bare = &text.as_bytes()[1..];
            match array_index(bare) {
                Some(index) => parameter.index = index,
                None => parameter.bare = Some(bun_core::String::clone_utf8(bare)),
            }
        }
        let names: Rc<[ParameterName]> = names.into();
        *self.names.borrow_mut() = Some(names.clone());
        names
    }
}

pub(crate) fn parameter_count(statement: *mut ffi::sqlite3_stmt) -> u32 {
    u32::try_from(unsafe { ffi::sqlite3_bind_parameter_count(statement) }).unwrap_or(0)
}

/// Whether `value` is an object of named parameters. A Date, a Map or a Promise is a value (one that cannot be bound).
fn holds_named_parameters(value: JSValue) -> bool {
    if !value.is_object() {
        return false;
    }
    let kind = value.js_type();
    matches!(
        kind,
        JSType::FinalObject | JSType::Object | JSType::CompiledObject | JSType::ProxyObject
    ) || kind.is_arguments()
}

fn throw(global: &JSGlobalObject, message: &str) -> JsError {
    global.throw(format_args!("{message}"))
}

pub(crate) struct Binder<'a> {
    pub(crate) global: &'a JSGlobalObject,
    pub(crate) connection: &'a Connection,
    pub(crate) stmt: *mut ffi::sqlite3_stmt,
    /// `None` for the transient statement of `db.run()`.
    pub(crate) statement: Option<&'a StatementHandle>,
    pub(crate) parameters: &'a Parameters,
    pub(crate) safe_integers: bool,
}

impl Binder<'_> {
    /// `arguments` is the array of what script passed. Its first element decides: an array is the list of values, an
    /// object of named parameters is that, and anything else makes `arguments` itself the list. With an empty array
    /// the values of the last call stay bound. `db.prepare()` has always dropped a value that is not a list:
    /// `texts.map(db.prepare, db)` passes the index.
    pub(crate) fn bind(&self, arguments: JSValue, at_prepare: bool) -> JsResult<()> {
        let db = unsafe { ffi::sqlite3_db_handle(self.stmt) };
        let mut values = arguments.is_array().then_some(arguments);
        let mut named = None;
        let mut first = arguments;
        if let Some(array) = values {
            if array.get_length(self.global)? == 0 {
                return Ok(());
            }
            first = self.element(db, array, 0)?;
        }

        if values.is_some() && first.is_array() {
            values = Some(first);
        } else if holds_named_parameters(first) {
            named = Some(first);
        } else if values.is_none() {
            return Err(self
                .global
                .throw_type_error(format_args!("Expected object or array")));
        }

        unsafe { ffi::sqlite3_clear_bindings(self.stmt) };
        if let Some(target) = named {
            return self.bind_named(db, target);
        }
        let Some(values) = values else {
            return Ok(());
        };

        let count = values.get_length(self.global)?;
        if count == 0 {
            return Ok(());
        }
        let required = u64::from(parameter_count(self.stmt));
        if count != required {
            if at_prepare && values == arguments {
                return Ok(());
            }
            return Err(self.global.throw(format_args!(
                "SQLite query expected {required} values, received {count}"
            )));
        }

        for i in 0..count as u32 {
            let value = self.element(db, values, i)?;
            self.bind_value(db, i, value)?;
        }
        Ok(())
    }

    /// Script that ran during a property read can have finalized the statement (`statement.finalize()`,
    /// `db.close()`).
    fn check_still_alive(&self, db: *mut ffi::sqlite3) -> JsResult<()> {
        let message = match self.statement {
            Some(statement) if statement.stmt.get() != self.stmt => statement.finalized_message(),
            None if self.connection.handle() != db => "Database has closed",
            _ => return Ok(()),
        };
        Err(throw(self.global, message))
    }

    fn element(&self, db: *mut ffi::sqlite3, array: JSValue, index: u32) -> JsResult<JSValue> {
        let value = array.get_direct_index(self.global, index)?;
        self.check_still_alive(db)?;
        Ok(if value.is_empty() {
            JSValue::UNDEFINED
        } else {
            value
        })
    }

    /// The own property `name` of `target`, or `index` when `name` is `None`. A named property of a proxy is looked
    /// up with one `getOwnPropertyDescriptor`, and its value is what one `get` says.
    fn own_property(
        &self,
        db: *mut ffi::sqlite3,
        target: JSValue,
        name: Option<&bun_core::String>,
        index: u32,
    ) -> JsResult<Option<JSValue>> {
        let value = match name {
            Some(name) if target.js_type() == JSType::ProxyObject => {
                if target.has_own_property_value(self.global, name.to_js(self.global)?)? {
                    Some(self.get_by_name(target, name)?)
                } else {
                    None
                }
            }
            Some(name) => target.get_own(self.global, name)?,
            None => {
                let value = target.get_direct_index(self.global, index)?;
                (!value.is_empty()).then_some(value)
            }
        };
        self.check_still_alive(db)?;
        Ok(value)
    }

    /// `object[name]`, for an `object` that is one.
    fn get_by_name(&self, object: JSValue, name: &bun_core::String) -> JsResult<JSValue> {
        let name = WTFString::try_from_string(name.clone())
            .map_err(|_| self.global.throw_out_of_memory())?;
        JsScope::of(self.global, |cx| {
            let Some(object) = JsLocal::new(&cx.heap, object).as_object() else {
                return Ok(JSValue::UNDEFINED);
            };
            object.get_by_impl(cx, &name).map(JsLocal::to_js)
        })
    }

    fn bind_named(&self, db: *mut ffi::sqlite3, target: JSValue) -> JsResult<()> {
        let names = self.parameters.names(self.stmt);
        let strict = self.parameters.strict.get();
        let count = parameter_count(self.stmt);

        for i in 0..count {
            let name = names.get(i as usize).filter(|name| name.prefixed.is_some());
            let value = match name {
                None => self.own_property(db, target, None, i)?,
                Some(name) => {
                    let prefixed = (name.prefixed.as_ref(), 0);
                    let bare = (name.bare.as_ref(), name.index);
                    let (first, second) = if strict {
                        (bare, prefixed)
                    } else {
                        (prefixed, bare)
                    };
                    match self.own_property(db, target, first.0, first.1)? {
                        Some(value) => Some(value),
                        None => self.own_property(db, target, second.0, second.1)?,
                    }
                }
            };

            let Some(value) = value else {
                if !strict {
                    continue;
                }
                return Err(self.throw_missing_parameter(&names, i));
            };
            self.bind_value(db, i, value)?;
        }
        Ok(())
    }

    /// With a numbered parameter ("?1", "$1") in the statement, names are spelled as in the SQL.
    fn throw_missing_parameter(&self, names: &[ParameterName], i: u32) -> JsError {
        let numbers_any = names
            .iter()
            .any(|name| name.prefixed.is_some() && name.bare.is_none());
        let spelled = names.get(i as usize).and_then(|name| {
            name.prefixed.as_ref()?;
            if numbers_any {
                name.prefixed.as_ref()
            } else {
                name.bare.as_ref()
            }
        });
        match spelled {
            Some(name) => self
                .global
                .throw(format_args!("Missing parameter \"{name}\"")),
            None => self
                .global
                .throw(format_args!("Missing parameter \"?{}\"", i + 1)),
        }
    }

    /// `i` is from 0.
    fn bind_value(&self, db: *mut ffi::sqlite3, i: u32, value: JSValue) -> JsResult<()> {
        let sink = Sink::Parameter(self.stmt, i as c_int + 1);
        match from_js(self.global, sink, value, self.safe_integers) {
            Ok(Converted::Code(ffi::OK)) => Ok(()),
            Ok(Converted::Code(_)) => Err(throw_error_of(self.global, db)),
            Ok(Converted::Unsupported) => Err(self.global.throw_type_error(format_args!(
                "Binding expected string, TypedArray, boolean, number, bigint or null"
            ))),
            Err(error) => {
                unsafe { ffi::sqlite3_clear_bindings(self.stmt) };
                Err(error)
            }
        }
    }
}
