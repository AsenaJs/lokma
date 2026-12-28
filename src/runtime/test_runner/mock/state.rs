//! What one mock function keeps: the flags in the struct, every JavaScript value in an internal field.

use core::cell::Cell;

use bun_core::String as BunString;
use bun_jsc::{JSGlobalObject, JSMap, JSValue, JsClass as _, JsResult, StringJsc as _, WrapperGuard};

use super::engine::{self, ACCESSOR, DONT_DELETE, DONT_ENUM, Intrinsic, READ_ONLY};
use super::realm::{self, List};
use crate::generated_bindgen::mock::{js_MockImplementation as js_implementation, js_MockState as js};

/// Made by `mockObject()` or by an automocked module.
pub(super) const AUTOMOCK: u8 = 1 << 0;
pub(super) const VITEST: u8 = 1 << 1;
/// Made through `jest`. With neither flag it comes from `bun:test`'s `mock()` or `spyOn()`, and its mock name is
/// its `name`.
pub(super) const JEST: u8 = 1 << 2;
pub(super) const SPY: u8 = 1 << 3;
/// Preloads and their `beforeAll()` hooks run once for all test files, so the end of a test file leaves it alone.
pub(super) const MADE_BY_PRELOAD: u8 = 1 << 4;

/// The spy stands for an export of a module namespace object.
pub(super) const SPY_OF_EXPORT: u8 = 1 << 0;
/// The spy is the property's getter or setter, or what its getter returns.
pub(super) const SPY_OF_ACCESSOR: u8 = 1 << 1;
/// The property was opaque when the spy was installed, so it is restored the same way.
pub(super) const SPY_OF_OPAQUE: u8 = 1 << 2;

#[derive(Default)]
pub(crate) struct MockState {
    pub(super) traits: Cell<u8>,
    /// The lists this mock is in, one bit for each.
    pub(super) member: Cell<u8>,
    /// The lists whose array of weak handles holds this mock, which outlasts `member`.
    pub(super) queued: Cell<u8>,
    pub(super) spy: Cell<u8>,
    /// The engine's attributes of the property that the spy replaced.
    pub(super) attributes: Cell<u32>,
}

#[derive(Copy, Clone, Default, PartialEq, Eq)]
pub(super) enum Kind {
    #[default]
    Call,
    ReturnValue,
    ReturnThis,
    RejectedValue,
    ThrowValue,
    /// `mockImplementation()` without a function. Calls return undefined, and so does `getMockImplementation()`.
    Nothing,
}

#[derive(Default)]
pub(crate) struct MockImplementation {
    kind: Cell<Kind>,
    once: Cell<bool>,
}

macro_rules! fields {
    ($module:ident: $($get:ident, $set:ident => $read:ident, $write:ident;)*) => {
        $(
            pub(super) fn $get(self) -> Option<JSValue> {
                $module::$read(self.0)
            }

            pub(super) fn $set(self, global: &JSGlobalObject, value: Option<JSValue>) {
                $module::$write(self.0, global, value.unwrap_or_default());
            }
        )*
    };
}

/// One entry of the queue: what a call does.
#[derive(Copy, Clone, PartialEq, Eq)]
pub(super) struct Implementation(pub(super) JSValue);

impl Implementation {
    pub(super) fn new(global: &JSGlobalObject, kind: Kind, value: JSValue, once: bool) -> Self {
        let cell = MockImplementation { kind: Cell::new(kind), once: Cell::new(once) }.to_js(global);
        let implementation = Self(cell);
        implementation.set_value(global, Some(value));
        implementation
    }

    fn payload(&self) -> WrapperGuard<'_, MockImplementation> {
        self.0.as_class_ref::<MockImplementation>().expect("a mock implementation")
    }

    pub(super) fn kind(self) -> Kind {
        self.payload().kind.get()
    }

    pub(super) fn is_once(self) -> bool {
        self.payload().once.get()
    }

    fields! { js_implementation:
        value_field, set_value => value_get_cached, value_set_cached;
        shorthand, set_shorthand => shorthand_get_cached, shorthand_set_cached;
        next_field, set_next_field => next_get_cached, next_set_cached;
    }

    pub(super) fn value(self) -> JSValue {
        self.value_field().unwrap_or(JSValue::UNDEFINED)
    }

    pub(super) fn next(self) -> Option<Implementation> {
        self.next_field().map(Implementation)
    }

    fn set_next(self, global: &JSGlobalObject, next: Option<Implementation>) {
        self.set_next_field(global, next.map(|next| next.0));
    }

    /// Changes what an entry does where it stands in the queue.
    fn replace(self, global: &JSGlobalObject, kind: Kind, value: JSValue) {
        self.payload().kind.set(kind);
        self.set_value(global, Some(value));
        self.set_shorthand(global, None);
    }
}

/// A mock function, by its state.
#[derive(Copy, Clone, PartialEq, Eq)]
pub(super) struct Mock(pub(super) JSValue);

pub(super) fn string(global: &JSGlobalObject, text: &'static str) -> JsResult<JSValue> {
    BunString::static_(text).to_js(global)
}

pub(super) fn define(
    global: &JSGlobalObject,
    object: JSValue,
    key: &'static str,
    value: JSValue,
    attributes: u32,
) -> JsResult<()> {
    let key = string(global, key)?;
    engine::put_storage(global, object, key, value, attributes, false)
}

pub(super) fn get(global: &JSGlobalObject, object: JSValue, key: &'static str) -> JsResult<JSValue> {
    let key = string(global, key)?;
    engine::get(global, object, key)
}

impl Mock {
    pub(super) fn of(value: JSValue) -> Option<Mock> {
        engine::state_of(value).map(Mock)
    }

    /// A mock function without a name of its own, with a `prototype` as every function has.
    pub(super) fn create(global: &JSGlobalObject, is_vitest: bool) -> JsResult<Mock> {
        let realm = realm::of(global)?;
        let state = MockState { traits: Cell::new(if is_vitest { VITEST } else { 0 }), ..MockState::default() };
        let mock = Mock(state.to_js(global));
        mock.set_name_field(global, Some(global.common_strings().mocked_function()));
        let function = engine::create_function(global, mock.0)?;
        mock.set_function_field(global, Some(function));
        if realm::preload_may_be_running(realm) && crate::test_runner::module_mock::JSMock__isInPreload(global) {
            mock.add_trait(MADE_BY_PRELOAD);
        }

        let prototype = JSValue::create_empty_object(global, 1);
        define(global, prototype, "constructor", function, DONT_ENUM)?;
        define(global, function, "prototype", prototype, DONT_ENUM | DONT_DELETE)?;
        mock.set_own_prototype(global, Some(prototype));
        mock.set_own_prototype_parent(global, Some(engine::intrinsic(global, Intrinsic::ObjectPrototype)));
        Ok(mock)
    }

    pub(super) fn payload(&self) -> WrapperGuard<'_, MockState> {
        self.0.as_class_ref::<MockState>().expect("a mock state")
    }

    pub(super) fn has_trait(self, wanted: u8) -> bool {
        self.payload().traits.get() & wanted != 0
    }

    pub(super) fn add_trait(self, added: u8) {
        let payload = self.payload();
        payload.traits.set(payload.traits.get() | added);
    }

    fields! { js:
        function_field, set_function_field => function_get_cached, function_set_cached;
        name_field, set_name_field => name_get_cached, name_set_cached;
        calls, set_calls => calls_get_cached, calls_set_cached;
        contexts, set_contexts => contexts_get_cached, contexts_set_cached;
        instances, set_instances => instances_get_cached, instances_set_cached;
        results, set_results => results_get_cached, results_set_cached;
        invocation_call_order, set_invocation_call_order => invocation_call_order_get_cached, invocation_call_order_set_cached;
        state_object, set_state_object => state_get_cached, state_set_cached;
        implementation_field, set_implementation_field => implementation_get_cached, implementation_set_cached;
        tail_field, set_tail_field => tail_get_cached, tail_set_cached;
        fallback_field, set_fallback_field => fallback_get_cached, fallback_set_cached;
        mock_name, set_mock_name => mock_name_get_cached, mock_name_set_cached;
        initial_implementation, set_initial_implementation_field => initial_implementation_get_cached, initial_implementation_set_cached;
        own_prototype, set_own_prototype => own_prototype_get_cached, own_prototype_set_cached;
        own_prototype_parent, set_own_prototype_parent => own_prototype_parent_get_cached, own_prototype_parent_set_cached;
        prototype_mock_field, set_prototype_mock_field => prototype_mock_get_cached, prototype_mock_set_cached;
        spy_target, set_spy_target => spy_target_get_cached, spy_target_set_cached;
        spy_key, set_spy_key => spy_key_get_cached, spy_key_set_cached;
        spy_original, set_spy_original => spy_original_get_cached, spy_original_set_cached;
        spy_getter, set_spy_getter => spy_getter_get_cached, spy_getter_set_cached;
    }

    pub(super) fn function(self) -> JSValue {
        self.function_field().unwrap_or(JSValue::UNDEFINED)
    }

    pub(super) fn name(self) -> JSValue {
        self.name_field().unwrap_or(JSValue::UNDEFINED)
    }

    /// Of an automocked class instance's method mock: the mock of the same method on the class prototype.
    pub(super) fn prototype_mock(self) -> Option<Mock> {
        self.prototype_mock_field().map(Mock)
    }

    pub(super) fn implementation(self) -> Option<Implementation> {
        self.implementation_field().map(Implementation)
    }

    pub(super) fn fallback(self) -> Option<Implementation> {
        self.fallback_field().map(Implementation)
    }

    fn tail(self) -> Option<Implementation> {
        self.tail_field().map(Implementation)
    }

    pub(super) fn set_name(self, global: &JSGlobalObject, name: JSValue) -> JsResult<()> {
        self.set_name_field(global, Some(name));
        engine::set_name(global, self.function(), name)
    }

    fn define_length(self, global: &JSGlobalObject, function: JSValue) -> JsResult<()> {
        let length = get(global, function, "length")?;
        if length.is_number() {
            define(global, self.function(), "length", length, DONT_ENUM | READ_ONLY)?;
        }
        Ok(())
    }

    pub(super) fn copy_length(self, global: &JSGlobalObject, function: JSValue) -> JsResult<()> {
        if engine::function_kind(function) != engine::SCRIPT_VISIBLE_FUNCTION {
            return Ok(());
        }
        self.define_length(global, function)
    }

    pub(super) fn copy_name_and_length(self, global: &JSGlobalObject, value: JSValue) -> JsResult<()> {
        let name = if Mock::of(value).is_some() {
            let name = get(global, value, "name")?;
            name.to_bun_string(global)?.to_js(global)?
        } else if engine::function_kind(value) == engine::SCRIPT_VISIBLE_FUNCTION {
            let mut name = engine::intrinsic_name(global, value)?;
            if name.to_bun_string(global)?.is_empty() {
                match get(global, value, "name") {
                    Ok(property) if property.is_string_literal() => name = property,
                    Ok(_) => {}
                    Err(error) => {
                        if !global.clear_exception_except_termination() {
                            return Err(error);
                        }
                    }
                }
            }
            self.define_length(global, value)?;
            name
        } else if value.is_callable() {
            engine::intrinsic_name(global, value)?
        } else {
            string(global, "mockConstructor")?
        };
        self.set_name(global, name)
    }

    /// The properties that the function and its prototype chain have and a mock lacks.
    pub(super) fn copy_static_properties(self, global: &JSGlobalObject, function: JSValue) -> JsResult<()> {
        let mock = self.function();
        let function_prototype = engine::intrinsic(global, Intrinsic::FunctionPrototype);
        let object_prototype = engine::intrinsic(global, Intrinsic::ObjectPrototype);
        let promisify = JSValue::symbol_for(global, b"nodejs.util.promisify.custom");
        let skipped = [string(global, "length")?, string(global, "name")?, string(global, "prototype")?];

        let mut without_descriptor = None;
        let mut holder = function;
        while holder != function_prototype && holder != object_prototype {
            let keys = engine::own_keys(global, holder)?;
            for index in 0..keys.get_length(global)? {
                let key = keys.get_index(global, index as u32)?;
                let is_of_every_function = key.is_string() && {
                    let mut found = false;
                    for skipped in skipped {
                        found = found || key.is_strict_equal(skipped, global)?;
                    }
                    found
                };
                if is_of_every_function || key == promisify {
                    continue;
                }
                if let Some(keys) = without_descriptor
                    && !JSMap::from_js(&keys).expect("a map").get(global, key)?.is_undefined()
                {
                    continue;
                }
                if engine::has_property(global, mock, key)? {
                    continue;
                }
                match engine::own_descriptor(global, holder, key)? {
                    Some(descriptor) => put_own_property(global, mock, key, &descriptor)?,
                    None => {
                        let keys = *without_descriptor.get_or_insert_with(|| JSMap::create(global));
                        JSMap::from_js(&keys).expect("a map").set(global, key, JSValue::TRUE)?;
                    }
                }
            }
            let next = holder.get_prototype(global)?;
            if !next.is_object() {
                break;
            }
            holder = next;
        }
        Ok(())
    }

    /// The queue: the entry that runs next, which is taken out if it runs once.
    pub(super) fn take_next_implementation(self, global: &JSGlobalObject) -> JsResult<Option<Implementation>> {
        let Some(implementation) = self.implementation() else {
            return Ok(None);
        };
        if implementation.is_once() {
            realm::enter(global, self, List::Configured)?;
            let next = implementation.next();
            self.set_implementation(global, next);
            if !next.is_some_and(Implementation::is_once) {
                self.set_tail(global, None);
            }
        }
        Ok(Some(implementation))
    }

    fn set_implementation(self, global: &JSGlobalObject, implementation: Option<Implementation>) {
        self.set_implementation_field(global, implementation.map(|value| value.0));
    }

    fn set_tail(self, global: &JSGlobalObject, tail: Option<Implementation>) {
        self.set_tail_field(global, tail.map(|value| value.0));
    }

    /// The implementation that is not taken out of the queue. There is one at most.
    fn set_fallback(self, global: &JSGlobalObject, kind: Kind, value: JSValue) {
        if let Some(current) = self.fallback() {
            current.replace(global, kind, value);
            return;
        }
        let implementation = Implementation::new(global, kind, value, false);
        self.set_fallback_field(global, Some(implementation.0));
        match self.tail() {
            Some(tail) => tail.set_next(global, Some(implementation)),
            None => self.set_implementation(global, Some(implementation)),
        }
    }

    pub(super) fn push_implementation(self, global: &JSGlobalObject, kind: Kind, value: JSValue) -> JsResult<()> {
        realm::enter(global, self, List::Configured)?;
        self.set_fallback(global, kind, value);
        self.update_prototype(global)
    }

    pub(super) fn push_implementation_once(self, global: &JSGlobalObject, kind: Kind, value: JSValue) -> JsResult<()> {
        realm::enter(global, self, List::Configured)?;
        let implementation = Implementation::new(global, kind, value, true);
        match self.tail() {
            Some(tail) => tail.set_next(global, Some(implementation)),
            None => self.set_implementation(global, Some(implementation)),
        }
        if let Some(fallback) = self.fallback() {
            implementation.set_next(global, Some(fallback));
        }
        self.set_tail(global, Some(implementation));
        self.update_prototype(global)
    }

    /// The queue as `withImplementation()` saves and restores it.
    pub(super) fn set_implementations(
        self,
        global: &JSGlobalObject,
        implementation: Option<JSValue>,
        tail: Option<JSValue>,
        fallback: Option<JSValue>,
    ) -> JsResult<()> {
        realm::enter(global, self, List::Configured)?;
        self.set_implementation_field(global, implementation);
        self.set_tail_field(global, tail);
        self.set_fallback_field(global, fallback);
        self.update_prototype(global)
    }

    pub(super) fn reset_configuration(self, global: &JSGlobalObject) -> JsResult<()> {
        self.set_tail(global, None);
        self.set_mock_name(global, None);
        self.set_implementation(global, None);
        let initial = self.initial_implementation();
        match initial {
            None => self.set_fallback_field(global, None),
            Some(_) => self.set_implementation(global, self.fallback()),
        }
        if let Some(initial) = initial {
            self.set_fallback(global, Kind::Call, initial);
        }
        realm::leave(self, List::Configured);
        self.update_prototype(global)
    }

    /// What `mockReset()` goes back to in Vitest: the function given to `vi.fn()`, or a spy's original. Only for a
    /// new mock.
    pub(super) fn set_initial_implementation(self, global: &JSGlobalObject, function: JSValue) -> JsResult<()> {
        self.set_initial_implementation_field(global, Some(function));
        self.set_fallback(global, Kind::Call, function);
        self.update_prototype(global)
    }

    fn update_prototype(self, global: &JSGlobalObject) -> JsResult<()> {
        let constructor = self.implementation().filter(|next| next.kind() == Kind::Call).map(Implementation::value);
        self.set_prototype_parent(global, constructor)
    }

    /// Instances are made from `mock.prototype`, so the implementation's `prototype` is chained behind it. An object
    /// that the test assigned to `prototype`, or a chain it set up by hand, is not changed.
    pub(super) fn set_prototype_parent(self, global: &JSGlobalObject, constructor: Option<JSValue>) -> JsResult<()> {
        if self.has_trait(AUTOMOCK) {
            return Ok(());
        }
        let prototype = get(global, self.function(), "prototype")?;
        if Some(prototype) != self.own_prototype() {
            return Ok(());
        }

        let mut parent = engine::intrinsic(global, Intrinsic::ObjectPrototype);
        if let Some(constructor) = constructor.filter(|constructor| constructor.is_object()) {
            let constructor_prototype = get(global, constructor, "prototype")?;
            if constructor_prototype.is_object() {
                parent = constructor_prototype;
            }
        }
        if prototype == parent {
            return Ok(());
        }
        let current = prototype.get_prototype(global)?;
        if current == parent || Some(current) != self.own_prototype_parent() {
            return Ok(());
        }
        self.set_own_prototype_parent(global, Some(parent));
        engine::set_prototype(global, prototype, parent)
    }

    /// `mockClear()`: what was recorded goes.
    pub(super) fn clear(self, global: &JSGlobalObject) -> JsResult<()> {
        self.set_calls(global, None);
        self.set_instances(global, None);
        self.set_results(global, None);
        self.set_contexts(global, None);
        self.set_invocation_call_order(global, None);

        match self.state_object() {
            Some(_) if !self.has_trait(VITEST) => self.set_state_object(global, None),
            Some(state) => {
                for (name, array) in self.recorded_arrays(global)? {
                    define(global, state, name, array, DONT_DELETE | READ_ONLY)?;
                }
            }
            None => {}
        }
        realm::leave(self, List::Called);
        Ok(())
    }

    /// The five arrays of `fn.mock`, in the order of its keys. Those that nothing was recorded into are made here.
    pub(super) fn recorded_arrays(self, global: &JSGlobalObject) -> JsResult<[(&'static str, JSValue); 5]> {
        let ensure = |array: Option<JSValue>, set: fn(Mock, &JSGlobalObject, Option<JSValue>)| -> JsResult<JSValue> {
            if let Some(array) = array {
                return Ok(array);
            }
            let array = JSValue::create_empty_array(global, 0)?;
            set(self, global, Some(array));
            Ok(array)
        };
        Ok([
            ("calls", ensure(self.calls(), Mock::set_calls)?),
            ("contexts", ensure(self.contexts(), Mock::set_contexts)?),
            ("instances", ensure(self.instances(), Mock::set_instances)?),
            ("results", ensure(self.results(), Mock::set_results)?),
            ("invocationCallOrder", ensure(self.invocation_call_order(), Mock::set_invocation_call_order)?),
        ])
    }

    pub(super) fn is_restored_spy(self) -> bool {
        self.has_trait(SPY) && self.spy_target().is_none()
    }
}

/// Defines what `descriptor` describes, without asking what the object already has under `key`.
pub(super) fn put_own_property(
    global: &JSGlobalObject,
    object: JSValue,
    key: JSValue,
    descriptor: &engine::Descriptor,
) -> JsResult<()> {
    let storage = if descriptor.is_accessor() {
        engine::create_accessor(global, descriptor.getter, descriptor.setter)?
    } else {
        descriptor.value
    };
    let attributes = descriptor.attributes & (READ_ONLY | DONT_ENUM | DONT_DELETE | ACCESSOR);
    engine::put_storage(global, object, key, storage, attributes, false)
}
