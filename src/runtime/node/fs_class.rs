//! What `fs.Stats`, `fs.BigIntStats`, `StatFs` and `fs.Dirent` share: a prototype that each realm makes once, a
//! constructor for all but `StatFs`, and instances that are plain objects with the same properties in the same order.

use bun_core::{EncodedSlice, UnwrapOrOom as _};
use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::js_object::Writable;
use bun_jsc::webcore::{GlobalScope, NativeObject, NativeShape};
use bun_jsc::{JSFunction, JSHostFn, JSObject, JsResult, MarkedValues};

pub(crate) struct Class {
    /// `Symbol.toStringTag` of the prototype.
    pub tag: &'static str,
    pub prototype: NativeObject,
    pub constructor: Option<Constructor>,
    pub methods: &'static [(&'static str, JSHostFn)],
    /// The date accessors of a `Stats` (`false`) or of a `BigIntStats` (`true`).
    pub date_accessors: Option<bool>,
}

pub(crate) struct Constructor {
    pub slot: NativeObject,
    pub name: &'static str,
    pub length: u32,
    pub call: JSHostFn,
    pub construct: JSHostFn,
}

impl Class {
    pub(crate) fn prototype<'a>(&self, cx: &mut JsScope<'a>) -> JsLocal<'a, JSObject> {
        let realm = cx.default_realm();
        match GlobalScope::native_object(&realm.heap, self.prototype) {
            Some(prototype) => prototype,
            None => self.make(realm),
        }
    }

    /// Panics if the class has none.
    pub(crate) fn constructor<'a>(&self, cx: &mut JsScope<'a>) -> JsLocal<'a, JSObject> {
        let slot = self.constructor.as_ref().expect("a constructor").slot;
        self.prototype(cx);
        GlobalScope::native_object(&cx.default_realm().heap, slot).expect("made with the prototype")
    }

    fn make<'a>(&self, realm: &mut JsScope<'a>) -> JsLocal<'a, JSObject> {
        let prototype = {
            let heap = &realm.heap;
            let object = heap.create_object_with_prototype(heap.object_prototype());
            object
                .upcast()
                .put_to_string_tag(heap, self.tag, Writable::No);
            object.as_seen().upcast::<JSObject>()
        };
        for &(name, method) in self.methods {
            let function = JSFunction::create(realm.global(), name, method, 0, Default::default());
            prototype.to_js().put(realm.global(), name, function);
        }
        if let Some(big) = self.date_accessors {
            prototype.put_stats_date_accessors(&realm.heap, big);
        }
        if let Some(constructor) = &self.constructor {
            let function = realm.heap.create_constructor(
                constructor.name,
                constructor.length,
                constructor.call,
                constructor.construct,
                prototype,
            );
            GlobalScope::set_native_object(&realm.heap, constructor.slot, function);
        }
        GlobalScope::set_native_object(&realm.heap, self.prototype, prototype);
        prototype
    }

    /// An instance with `values` under `names`. Every call with one `shape` has the same class and names.
    pub(crate) fn create_instance<'a>(
        &self,
        cx: &mut JsScope<'a>,
        shape: NativeShape,
        names: &[&'static str],
        values: MarkedValues<'_, 'a>,
    ) -> JsResult<JsLocal<'a, JSObject>> {
        let prototype = self.prototype(cx);
        let heap = &cx.default_realm().heap;
        if let Some(shape) = GlobalScope::native_shape(heap, shape) {
            return Ok(shape.create_object(heap, values, 0).as_seen().upcast());
        }
        let object = heap.create_object_with_prototype(prototype);
        for (index, &name) in names.iter().enumerate() {
            let value = values.get(index).expect("a value for each name");
            object
                .upcast()
                .put(heap, EncodedSlice::latin1(name.as_bytes()), value)?;
        }
        if let Some(first) = object.shape() {
            GlobalScope::set_native_shape(heap, shape, first);
        }
        Ok(object.as_seen().upcast())
    }

    /// The prototype of what `new` makes, unless `new_target` is the constructor itself or has no object to offer.
    pub(crate) fn prototype_for<'a>(
        &self,
        cx: &mut JsScope<'a>,
        new_target: JsLocal<'a>,
    ) -> JsResult<Option<JsLocal<'a, JSObject>>> {
        if new_target.to_js() == self.constructor(cx).to_js() {
            return Ok(None);
        }
        let Some(new_target) = new_target.downcast::<JSObject>() else {
            return Ok(None);
        };
        Ok(new_target
            .get_named(cx, "prototype")?
            .downcast::<JSObject>())
    }
}

pub(crate) fn push<'a>(values: MarkedValues<'_, 'a>, value: JsLocal<'a>) {
    values.try_push(value).unwrap_or_oom();
}
