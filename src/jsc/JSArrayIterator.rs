use bun_jsc::{HeldValue, JSGlobalObject, JSObject, JSValue, JsResult, ValueScope};

pub struct JSArrayIterator<'a> {
    pub i: u32,
    pub len: u32,
    array: HeldValue,
    pub global: &'a JSGlobalObject,
    /// Outer: whether an item has a scope of its own.
    item_scope: Option<Option<ValueScope>>,
}

impl<'a> JSArrayIterator<'a> {
    /// Whether `next()` cannot run user JS. The elements of a quickjs-ng array are no [`JSValue`]s, so none is read in place.
    pub fn is_fast(&self) -> bool {
        false
    }

    pub fn init(value: JSValue, global: &'a JSGlobalObject) -> JsResult<JSArrayIterator<'a>> {
        let length = value.get_length(global)? as u32;
        Ok(Self::resume(value, global, 0, length))
    }

    /// What an item is, and what the body of the loop makes of it, goes away when the next one is asked for. Only for a loop
    /// that takes no [`JSValue`] out but in what holds it: an object, a `Strong`, a `HeldValue`.
    #[must_use]
    pub fn with_item_scopes(mut self) -> Self {
        self.item_scope = Some(None);
        self
    }

    /// Goes on from the `i` and `len` of an earlier iterator of `array`.
    pub fn resume(array: JSValue, global: &'a JSGlobalObject, i: u32, len: u32) -> Self {
        JSArrayIterator {
            i,
            len,
            array: HeldValue::new(array),
            global,
            item_scope: None,
        }
    }

    pub fn next(&mut self) -> JsResult<Option<JSValue>> {
        let has_next = self.i < self.len;
        if let Some(scope) = &mut self.item_scope {
            *scope = None;
            *scope = has_next.then(ValueScope::open);
        }
        if !has_next {
            return Ok(None);
        }
        let i = self.i;
        self.i += 1;
        Ok(Some(JSObject::get_index(
            self.array.peek(),
            self.global,
            i,
        )?))
    }
}
