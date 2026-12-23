//! `db.createTagStore()`: a cache of prepared statements, keyed by the SQL of a tagged template. The one that was used
//! last is first, and the one at the end leaves.

use std::cell::{Cell, RefCell};
use std::rc::Rc;

use bun_jsc::bindgen::{JsHeap, JsLocal, JsScope, JsWrapper};
use bun_jsc::{ErrorCode, JsClass};

use crate::jsc::{JSGlobalObject, JSValue, JsResult};
use crate::node_sqlite::database::Core;
use crate::node_sqlite::error::{coded, invalid_state};
use crate::node_sqlite::statement::StatementSync;
use crate::sqlite::database::NulTerminated;
use crate::sqlite::error::text_to_js;
use crate::sqlite::ffi;

pub(crate) use crate::generated_bindgen::node_sqlite::js_SQLTagStore as js;

struct Entry {
    sql: Vec<u8>,
    /// Where the statement object is in the `statements` field.
    slot: u32,
}

pub struct SQLTagStore {
    core: Rc<Core>,
    capacity: usize,
    entries: RefCell<Vec<Entry>>,
    free_slots: RefCell<Vec<u32>>,
    next_slot: Cell<u32>,
}

impl SQLTagStore {
    pub(crate) fn create(
        global: &JSGlobalObject,
        database: JSValue,
        core: Rc<Core>,
        capacity: usize,
    ) -> JsResult<JSValue> {
        let statements = JSValue::create_empty_array(global, 0)?;
        let value = SQLTagStore {
            core,
            capacity,
            entries: RefCell::new(Vec::new()),
            free_slots: RefCell::new(Vec::new()),
            next_slot: Cell::new(0),
        }
        .to_js(global);
        js::database_set_cached(value, global, database);
        js::statements_set_cached(value, global, statements);
        Ok(value)
    }

    pub(crate) fn call<'a>(heap: &JsHeap<'a>) -> bun_jsc::bindgen::Result<'a, JsLocal<'a>> {
        StatementSync::call(heap)
    }

    /// The statement object of `sql`, and moves its entry to the front. One that has been finalized leaves.
    fn cached(
        &self,
        global: &JSGlobalObject,
        statements: JSValue,
        sql: &[u8],
    ) -> JsResult<Option<JSValue>> {
        let found = self
            .entries
            .borrow()
            .iter()
            .position(|entry| entry.sql == sql)
            .map(|position| (position, self.entries.borrow()[position].slot));
        let Some((position, slot)) = found else {
            return Ok(None);
        };
        let statement = statements.get_direct_index(global, slot)?;
        let usable = statement
            .as_class_ref::<StatementSync>()
            .is_some_and(|statement| !statement.is_finalized());
        if !usable {
            self.entries.borrow_mut().remove(position);
            self.free_slots.borrow_mut().push(slot);
            statements.put_index(global, slot, JSValue::UNDEFINED)?;
            return Ok(None);
        }
        self.entries.borrow_mut()[..=position].rotate_right(1);
        Ok(Some(statement))
    }

    fn insert(
        &self,
        global: &JSGlobalObject,
        statements: JSValue,
        sql: Vec<u8>,
        statement: JSValue,
    ) -> JsResult<()> {
        let slot = self.free_slots.borrow_mut().pop().unwrap_or_else(|| {
            let slot = self.next_slot.get();
            self.next_slot.set(slot + 1);
            slot
        });
        statements.put_index(global, slot, statement)?;
        self.entries.borrow_mut().insert(0, Entry { sql, slot });
        if self.entries.borrow().len() > self.capacity {
            let evicted = self.entries.borrow_mut().pop();
            if let Some(evicted) = evicted {
                self.free_slots.borrow_mut().push(evicted.slot);
                statements.put_index(global, evicted.slot, JSValue::UNDEFINED)?;
            }
        }
        Ok(())
    }

    /// The statement object for the arguments of a tag call, reset and with the values of the template bound. The
    /// authorizer runs while a new one is prepared, and can clear the store.
    fn statement(
        &self,
        global: &JSGlobalObject,
        this_value: JSValue,
        arguments: &[JsLocal<'_>],
    ) -> JsResult<JSValue> {
        if !self.core.is_open() {
            return Err(invalid_state(global, "database is not open"));
        }
        let strings = arguments
            .first()
            .map_or(JSValue::UNDEFINED, |value| value.to_js());
        if !strings.is_object() || !strings.is_array() {
            return Err(coded(
                global,
                ErrorCode::INVALID_ARG_TYPE,
                format_args!("First argument must be an array of strings (template literal)."),
            ));
        }
        let values = arguments.get(1..).unwrap_or(&[]);
        let count = u32::try_from(strings.get_length(global)?).unwrap_or(u32::MAX);
        let mut sql = Vec::new();
        for position in 0..count {
            let part = strings.get_index(global, position)?;
            if !part.is_string_literal() {
                return Err(coded(
                    global,
                    ErrorCode::INVALID_ARG_TYPE,
                    format_args!("Template literal parts must be strings."),
                ));
            }
            sql.extend_from_slice(&part.to_bun_string(global)?.to_utf8());
            if (position as usize) < values.len() {
                sql.push(b'?');
            }
        }

        let statements = js::statements_get_cached(this_value).unwrap_or(JSValue::UNDEFINED);
        let statement = match self.cached(global, statements, &sql)? {
            Some(statement) => statement,
            None => {
                let text = NulTerminated::new(global, text_to_js(global, &sql)?)?;
                let prepared = StatementSync::prepare(
                    global,
                    &self.core,
                    &text,
                    ffi::PREPARE_PERSISTENT,
                )?;
                if prepared.0.is_null() {
                    return Err(invalid_state(
                        global,
                        "The supplied SQL string contains no statements",
                    ));
                }
                let database =
                    js::database_get_cached(this_value).unwrap_or(JSValue::UNDEFINED);
                let statement = StatementSync::create(
                    global,
                    database,
                    self.core.clone(),
                    prepared,
                    self.core.statement_flags(),
                );
                let statements =
                    js::statements_get_cached(this_value).unwrap_or(JSValue::UNDEFINED);
                self.insert(global, statements, sql, statement)?;
                statement
            }
        };
        if let Some(payload) = statement.as_class_ref::<StatementSync>() {
            payload.rebind(global, values)?;
        }
        Ok(statement)
    }

    fn with_statement<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &[JsLocal<'a>],
        then: impl FnOnce(&JSGlobalObject, &StatementSync, JSValue) -> JsResult<JSValue>,
    ) -> JsResult<JSValue> {
        let this_value = this_value.to_js();
        let core = self.core.clone();
        core.busy(cx, None, |cx| {
            let global = cx.global();
            let object = self.statement(global, this_value, arguments)?;
            let Some(statement) = object.as_class_ref::<StatementSync>() else {
                return Err(invalid_state(global, "statement has been finalized"));
            };
            then(global, &statement, object)
        })
    }

    pub(crate) fn run<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &'a [JsLocal<'a>],
    ) -> JsResult<JSValue> {
        self.with_statement(this_value, cx, arguments, |global, statement, _| {
            statement.step_run(global)
        })
    }

    pub(crate) fn get<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &'a [JsLocal<'a>],
    ) -> JsResult<JSValue> {
        self.with_statement(this_value, cx, arguments, |global, statement, _| {
            statement.step_get(global)
        })
    }

    pub(crate) fn all<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &'a [JsLocal<'a>],
    ) -> JsResult<JSValue> {
        self.with_statement(this_value, cx, arguments, |global, statement, _| {
            statement.step_all(global)
        })
    }

    pub(crate) fn iterate<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
        arguments: &'a [JsLocal<'a>],
    ) -> JsResult<JSValue> {
        self.with_statement(this_value, cx, arguments, |global, statement, object| {
            Ok(statement.iterator(global, object))
        })
    }

    pub(crate) fn clear<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<()> {
        let global = cx.global();
        let statements = JSValue::create_empty_array(global, 0)?;
        self.entries.borrow_mut().clear();
        self.free_slots.borrow_mut().clear();
        self.next_slot.set(0);
        js::statements_set_cached(this_value.to_js(), global, statements);
        Ok(())
    }

    pub(crate) fn get_capacity(&self) -> f64 {
        self.capacity as f64
    }

    pub(crate) fn get_size(&self) -> f64 {
        self.entries.borrow().len() as f64
    }

    pub(crate) fn get_db<'a>(
        &self,
        this_value: JsWrapper<'a, Self>,
        _: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        Ok(js::database_get_cached(this_value.to_js()).unwrap_or(JSValue::UNDEFINED))
    }
}
