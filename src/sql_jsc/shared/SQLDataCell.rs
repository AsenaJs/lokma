//! The values of one row, as the decoders leave them, and the row that JavaScript gets.

use crate::jsc::{JSGlobalObject, JSValue, JsError, JsResult, MarkedArgumentBuffer};
use crate::shared::CachedStructure;
use bun_collections::StringHashMap;
use bun_jsc::{BinaryType, StringJsc};
use bun_sql::shared::ColumnIdentifier;

/// A `SQLQueryResultMode` with what it takes to make a row.
#[derive(Clone, Copy)]
pub(crate) enum RowShape<'a> {
    Object(&'a CachedStructure),
    Values,
    Raw,
}

pub struct SQLDataCell {
    value: Value,
    column: Column,
}

/// Where a row object puts the value.
#[derive(Clone, Copy)]
enum Column {
    Named,
    /// The name is an array index, which is the key: not the ordinal of the column, so these land out of order.
    Index(u32),
    /// A later column has this name too, so a row object leaves this one out.
    Duplicate,
}

enum Value {
    Null,
    String(bun_core::String),
    Float8(f64),
    Int4(i32),
    Int8(i64),
    Bool(bool),
    Date(f64),
    /// Becomes a `Buffer`.
    Bytes(Vec<u8>),
    /// Empty input is `null`.
    Json(bun_core::String),
    Array(Vec<SQLDataCell>),
    Uint4(u32),
    Uint8(u64),
    /// Numbers and nulls as JS holds them. None of them is a GC cell.
    Numbers(Vec<JSValue>),
    /// In the byte order of the machine.
    Int32Array(Vec<u8>),
    /// In the byte order of the machine.
    Float32Array(Vec<u8>),
}

/// The 4 bytes of each element of a binary array of PostgreSQL, after its 4 bytes of size, turned from big-endian into
/// the order of the machine.
fn array_elements(elements: &[[u8; 8]]) -> Vec<u8> {
    elements
        .iter()
        .flat_map(|&[_, _, _, _, a, b, c, d]| u32::from_be_bytes([a, b, c, d]).to_ne_bytes())
        .collect()
}

impl SQLDataCell {
    fn new(value: Value) -> SQLDataCell {
        SQLDataCell {
            value,
            column: Column::Named,
        }
    }

    #[inline]
    pub(crate) fn null() -> SQLDataCell {
        SQLDataCell::new(Value::Null)
    }

    /// A `Null` cell for `column`, so that the cells a short DataRow has left out still say whether their column is
    /// named, an index or a duplicate.
    #[inline]
    pub(crate) fn null_for_column(column: &ColumnIdentifier) -> SQLDataCell {
        let mut cell = SQLDataCell::null();
        cell.set_column(column);
        cell
    }

    /// Tags the cell with the column it was decoded for.
    #[inline]
    pub(crate) fn set_column(&mut self, column: &ColumnIdentifier) {
        self.column = match column {
            ColumnIdentifier::Name(_) => Column::Named,
            ColumnIdentifier::Index(index) => Column::Index(*index),
            ColumnIdentifier::Duplicate(_) => Column::Duplicate,
        };
    }

    #[inline]
    pub(crate) fn int4(value: i32) -> SQLDataCell {
        SQLDataCell::new(Value::Int4(value))
    }

    #[inline]
    pub(crate) fn uint4(value: u32) -> SQLDataCell {
        SQLDataCell::new(Value::Uint4(value))
    }

    #[inline]
    pub(crate) fn int8(value: i64) -> SQLDataCell {
        SQLDataCell::new(Value::Int8(value))
    }

    #[inline]
    pub(crate) fn uint8(value: u64) -> SQLDataCell {
        SQLDataCell::new(Value::Uint8(value))
    }

    #[inline]
    pub(crate) fn float8(value: f64) -> SQLDataCell {
        SQLDataCell::new(Value::Float8(value))
    }

    #[inline]
    pub(crate) fn bool(value: bool) -> SQLDataCell {
        SQLDataCell::new(Value::Bool(value))
    }

    #[inline]
    pub(crate) fn date(value: f64) -> SQLDataCell {
        SQLDataCell::new(Value::Date(value))
    }

    #[inline]
    pub(crate) fn string(bytes: &[u8]) -> SQLDataCell {
        SQLDataCell::new(Value::String(bun_core::String::clone_utf8(bytes)))
    }

    #[inline]
    pub(crate) fn json(bytes: &[u8]) -> SQLDataCell {
        SQLDataCell::new(Value::Json(bun_core::String::clone_utf8(bytes)))
    }

    pub(crate) fn bytea(bytes: Vec<u8>) -> SQLDataCell {
        SQLDataCell::new(Value::Bytes(bytes))
    }

    pub(crate) fn array(cells: Vec<SQLDataCell>) -> SQLDataCell {
        SQLDataCell::new(Value::Array(cells))
    }

    /// An array of numbers and nulls. A GC cell among them would not be kept alive.
    pub(crate) fn numbers(values: Vec<JSValue>) -> SQLDataCell {
        SQLDataCell::new(Value::Numbers(values))
    }

    /// For each element 4 bytes of size and 4 of value, big-endian, as the PostgreSQL server sends them.
    pub(crate) fn int32_array(elements: &[[u8; 8]]) -> SQLDataCell {
        SQLDataCell::new(Value::Int32Array(array_elements(elements)))
    }

    /// As [`SQLDataCell::int32_array`].
    pub(crate) fn float32_array(elements: &[[u8; 8]]) -> SQLDataCell {
        SQLDataCell::new(Value::Float32Array(array_elements(elements)))
    }

    /// The bytes of the message as they are, for `raw()`.
    pub(crate) fn raw(bytes: &[u8]) -> SQLDataCell {
        SQLDataCell::new(Value::Bytes(bytes.to_vec()))
    }

    /// The value of the cell. A `Buffer` takes over the bytes, so a cell is converted once. PostgreSQL's
    /// 'infinity'::date and '-infinity'::timestamp arrive as ±Infinity, which a Date would turn into NaN, so they are
    /// the numbers, as with node-postgres.
    fn to_js(&mut self, global: &JSGlobalObject) -> JsResult<JSValue> {
        Ok(match &mut self.value {
            Value::Null => JSValue::NULL,
            Value::String(string) => string.to_js(global)?,
            Value::Float8(number) => JSValue::js_number(JSValue::purify_nan(*number)),
            Value::Int4(number) => JSValue::js_number_from_int32(*number),
            Value::Uint4(number) => JSValue::js_number(f64::from(*number)),
            Value::Int8(number) => JSValue::from_int64_no_truncate(global, *number)?,
            Value::Uint8(number) => JSValue::from_uint64_no_truncate(global, *number)?,
            Value::Bool(value) => JSValue::from(*value),
            Value::Date(time) if time.is_infinite() => JSValue::js_double_number(*time),
            Value::Date(time) => JSValue::from_date_number(global, *time),
            Value::Bytes(bytes) => JSValue::create_buffer(global, core::mem::take(bytes))?,
            Value::Json(text) => {
                if text.is_empty() {
                    JSValue::NULL
                } else {
                    text.to_js_by_parse_json(global)?
                }
            }
            Value::Array(cells) => MarkedArgumentBuffer::new(|values| {
                for cell in cells.iter_mut() {
                    values.append(cell.to_js(global)?);
                }
                values.construct_array(global)
            })?,
            Value::Numbers(values) => JSValue::create_array_from_slice(global, values)?,
            Value::Int32Array(bytes) => BinaryType::Int32Array.to_js(bytes, global)?,
            Value::Float32Array(bytes) => BinaryType::Float32Array.to_js(bytes, global)?,
        })
    }

    /// The row object. Its properties are defined and not set, so no setter of a prototype runs. The same names in the
    /// same order give the rows of a statement one shape.
    fn row_object(
        global: &JSGlobalObject,
        cells: &mut [SQLDataCell],
        names: &[bun_core::String],
    ) -> JsResult<JSValue> {
        let object = JSValue::create_empty_object(global, names.len());
        let mut names = names.iter();
        for cell in cells {
            match cell.column {
                Column::Named => {
                    let value = cell.to_js(global)?;
                    if let Some(name) = names.next() {
                        object.put_may_be_index(global, name, value)?;
                    }
                }
                Column::Index(index) => {
                    let value = cell.to_js(global)?;
                    object.put_index(global, index, value)?;
                }
                Column::Duplicate => {}
            }
        }
        Ok(object)
    }

    fn row_array(global: &JSGlobalObject, cells: &mut [SQLDataCell]) -> JsResult<JSValue> {
        let row = JSValue::create_empty_array(global, cells.len())?;
        for (index, cell) in (0..).zip(cells) {
            row.put_index(global, index, cell.to_js(global)?)?;
        }
        Ok(row)
    }

    /// The row of `shape`, appended to `array`. Without an array there is a new one, with the row alone, which is
    /// returned.
    pub(crate) fn to_js_object(
        global: &JSGlobalObject,
        array: JSValue,
        cells: &mut [SQLDataCell],
        shape: RowShape<'_>,
    ) -> JsResult<JSValue> {
        let row = match shape {
            RowShape::Object(cached) => SQLDataCell::row_object(global, cells, cached.names())?,
            RowShape::Values | RowShape::Raw => SQLDataCell::row_array(global, cells)?,
        };
        if array.is_array() {
            let length = array.get_length(global)?;
            let index = u32::try_from(length).map_err(|_| JsError::OutOfMemory)?;
            array.put_index(global, index, row)?;
            return Ok(array);
        }
        let array = JSValue::create_empty_array(global, 1)?;
        array.put_index(global, 0, row)?;
        Ok(array)
    }
}

/// Rewrites repeated column identifiers to [`ColumnIdentifier::Duplicate`]. Callers pass the columns in reverse order
/// so the LAST occurrence of a repeated name/index keeps its identifier.
pub(crate) fn dedupe_columns<'a>(columns: impl ExactSizeIterator<Item = &'a mut ColumnIdentifier>) {
    let mut seen_numbers: Vec<u32> = Vec::new();
    // StringHashMap clones to an owned `Box<[u8]>` key. Fine for a transient
    // dedup set.
    let mut seen_fields: StringHashMap<()> = StringHashMap::default();
    seen_fields.reserve(columns.len());

    for name_or_index in columns {
        // The verdict of an earlier pass, when the other columns may have had other names.
        if let ColumnIdentifier::Duplicate(name) = &mut *name_or_index {
            *name_or_index = ColumnIdentifier::init(core::mem::take(name).into());
        }
        match &mut *name_or_index {
            ColumnIdentifier::Name(name) => {
                if seen_fields.fetch_put(name, ()).is_some() {
                    *name_or_index = ColumnIdentifier::Duplicate(core::mem::take(name));
                }
            }
            ColumnIdentifier::Index(index) => {
                let index = *index;
                if seen_numbers.contains(&index) {
                    let mut digits = bun_core::fmt::ItoaBuf::new();
                    *name_or_index = ColumnIdentifier::Duplicate(
                        bun_core::fmt::itoa(&mut digits, index).to_vec(),
                    );
                } else {
                    seen_numbers.push(index);
                }
            }
            ColumnIdentifier::Duplicate(_) => unreachable!(),
        }
    }
}
