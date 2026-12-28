use core::ffi::CStr;

use crate::jsc::{JSGlobalObject, JSValue, JsResult, bun_string_jsc};
use bun_jsc::{StringJsc, StrongOptional};
use bun_sql::shared::ColumnIdentifier;

/// What the row objects of a statement share: the names of their properties, which are made once.
#[derive(Default)]
pub struct CachedStructure {
    /// Of the columns that have a name, in column order. A column whose name is an array index takes its key from the
    /// cell. `None` until it is built.
    names: Option<Box<[bun_core::String]>>,
    /// `result.statement`. A weak reference would find it only while a result is alive: an object dies with its last owner here.
    description: StrongOptional,
}

impl CachedStructure {
    pub(crate) fn has(&self) -> bool {
        self.names.is_some()
    }

    pub(crate) fn names(&self) -> &[bun_core::String] {
        self.names.as_deref().unwrap_or_default()
    }

    pub(crate) fn description(&self) -> Option<JSValue> {
        self.description.get()
    }

    pub(crate) fn set_description(&mut self, global_object: &JSGlobalObject, description: JSValue) {
        self.description = StrongOptional::create(description, global_object);
    }

    pub(crate) fn clear_description(&mut self) {
        self.description = StrongOptional::empty();
    }

    /// The names of `columns`, which have been through `dedupe_columns()`.
    pub(crate) fn build_from_columns<'a>(
        &mut self,
        columns: impl Iterator<Item = &'a ColumnIdentifier>,
    ) {
        self.names = Some(
            columns
                .filter_map(|column| match column {
                    ColumnIdentifier::Name(name) => {
                        Some(bun_core::String::create_atom_if_possible(name))
                    }
                    ColumnIdentifier::Index(_) | ColumnIdentifier::Duplicate(_) => None,
                })
                .collect(),
        );
    }
}

/// What `result.statement` is made of, for the results of a query whose statement no other query
/// runs: nothing would share the object, so it is made when somebody reads it.
pub(crate) struct Undescribed<T>(Vec<Option<T>>);

impl<T> Default for Undescribed<T> {
    fn default() -> Self {
        Self(Vec::new())
    }
}

impl<T> Undescribed<T> {
    /// Returns the number that gets `result` back from `take`.
    pub(crate) fn push(&mut self, result: T) -> JSValue {
        self.0.push(Some(result));
        JSValue::js_number_from_uint64(self.0.len() as u64 - 1)
    }

    pub(crate) fn take(&mut self, number: JSValue) -> Option<T> {
        let index = usize::try_from(number.to_int32()).ok()?;
        self.0.get_mut(index)?.take()
    }
}

/// Makes `result.statement`: `{ string, types, columns }`, where a column is an object with `keys`, and
/// `values_of` gives the value of each.
pub(crate) fn describe_statement<Column, const KEYS: usize>(
    global_object: &JSGlobalObject,
    query: &bun_core::String,
    parameter_types: &[u32],
    keys: [&CStr; KEYS],
    columns: &[Column],
    values_of: impl Fn(&Column) -> JsResult<[JSValue; KEYS]>,
) -> JsResult<JSValue> {
    let described = JSValue::create_empty_array(global_object, columns.len())?;
    for (index, column) in (0..).zip(columns) {
        let _scope = bun_jsc::ValueScope::open();
        let values = values_of(column)?;
        let object = JSValue::create_empty_object(global_object, KEYS);
        for (key, value) in keys.iter().zip(values) {
            object.put(global_object, key.to_bytes(), value);
        }
        described.put_index(global_object, index, object)?;
    }

    let statement = JSValue::create_empty_object(global_object, 3);
    statement.put(global_object, b"string", query.to_js(global_object)?);
    let types = JSValue::create_array_from_iter(global_object, parameter_types.iter(), |&kind| {
        Ok(JSValue::js_number(f64::from(kind)))
    })?;
    statement.put(global_object, b"types", types);
    statement.put(global_object, b"columns", described);
    Ok(statement)
}

pub(crate) fn column_name_to_js(
    global_object: &JSGlobalObject,
    column: &ColumnIdentifier,
) -> JsResult<JSValue> {
    match column {
        ColumnIdentifier::Name(name) | ColumnIdentifier::Duplicate(name) => {
            bun_string_jsc::create_utf8_for_js(global_object, name)
        }
        ColumnIdentifier::Index(index) => {
            let mut digits = bun_core::fmt::ItoaBuf::new();
            bun_string_jsc::create_utf8_for_js(
                global_object,
                bun_core::fmt::itoa(&mut digits, *index),
            )
        }
    }
}

/// Runs user code that can close the connection: hold no reference into it or its statements.
pub(crate) fn transform_name(
    global_object: &JSGlobalObject,
    transform: JSValue,
    name: JSValue,
) -> JsResult<ColumnIdentifier> {
    let renamed = transform
        .call(global_object, JSValue::UNDEFINED, &[name])?
        .to_bun_string(global_object)?;
    let renamed = renamed.to_utf8();
    Ok(ColumnIdentifier::init(renamed.slice().into()))
}
