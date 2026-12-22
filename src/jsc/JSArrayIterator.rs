use bun_jsc::{HeldValue, JSGlobalObject, JSObject, JSValue, JsResult, ValueScope};

pub struct JSArrayIterator<'a> {
    pub i: u32,
    pub len: u32,
    array: HeldValue,
    pub global: &'a JSGlobalObject,
    /// Direct pointer into the JSArray butterfly when the array has Int32 or
    /// Contiguous storage and a sane prototype chain. Holes are encoded as 0.
    /// `array` keeps it alive, and each read checks that it still is the butterfly.
    /// The elements of a quickjs-ng array are no [`JSValue`]s, so there is no such pointer there.
    #[cfg(not(bun_engine_quickjs))]
    fast: Option<*const JSValue>,
    /// Outer: whether an item has a scope of its own.
    item_scope: Option<Option<ValueScope>>,
}

impl<'a> JSArrayIterator<'a> {
    /// Iterating straight out of the butterfly (see `fast`), so `next()`
    /// cannot run user JS.
    pub fn is_fast(&self) -> bool {
        #[cfg(not(bun_engine_quickjs))]
        return self.fast.is_some();
        #[cfg(bun_engine_quickjs)]
        false
    }

    pub fn init(value: JSValue, global: &'a JSGlobalObject) -> JsResult<JSArrayIterator<'a>> {
        #[cfg(not(bun_engine_quickjs))]
        {
            let mut length: u32 = 0;
            let elements = Bun__JSArray__getContiguousVector(value, &mut length);
            if !elements.is_null() {
                let mut this = Self::resume(value, global, 0, length);
                this.fast = Some(elements);
                return Ok(this);
            }
        }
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
            #[cfg(not(bun_engine_quickjs))]
            fast: None,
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
        #[cfg(not(bun_engine_quickjs))]
        if let Some(elements) = self.fast {
            if Bun__JSArray__contiguousVectorIsStillValid(self.array.peek(), elements, self.len) {
                // SAFETY: validity check above guarantees `elements[0..self.len]`
                // still backs the array's butterfly; `i < self.len`.
                let val = unsafe { *elements.add(i as usize) };
                return Ok(Some(if val.is_empty() {
                    JSValue::UNDEFINED
                } else {
                    val
                }));
            }
            self.fast = None;
        }
        Ok(Some(JSObject::get_index(
            self.array.peek(),
            self.global,
            i,
        )?))
    }
}

#[cfg(not(bun_engine_quickjs))]
unsafe extern "C" {
    safe fn Bun__JSArray__getContiguousVector(value: JSValue, out_len: &mut u32) -> *const JSValue;
    // safe: by-value `JSValue`/`u32`; `elements` is only pointer-compared against
    // the array's current butterfly storage (bindings.cpp `== expected`), never
    // dereferenced — no validity precondition.
    safe fn Bun__JSArray__contiguousVectorIsStillValid(
        value: JSValue,
        elements: *const JSValue,
        len: u32,
    ) -> bool;
}
