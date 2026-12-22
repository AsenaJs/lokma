//! `spyOn()` and `mockRestore()`.

use bun_core::String as BunString;
use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::{JSFunction, JSGlobalObject, JSType, JSValue, JsResult, StringBuilder};

use super::engine::{self, ACCESSOR, DONT_DELETE, DONT_ENUM, READ_ONLY};
use super::methods::wrap_function;
use super::realm::{self, List};
use super::state::{
    JEST, Kind, Mock, SPY, SPY_OF_ACCESSOR, SPY_OF_EXPORT, SPY_OF_OPAQUE, VITEST, string,
};
use crate::generated_bindgen::mock as generated;

#[derive(Copy, Clone, PartialEq, Eq)]
enum Access {
    Value,
    Get,
    Set,
}

/// A property key as a message shows it.
fn key_for_message(global: &JSGlobalObject, key: JSValue) -> JsResult<String> {
    if key.is_symbol() {
        return Ok(format!("Symbol({})", key.get_description(global)));
    }
    Ok(key.to_bun_string(global)?.to_string())
}

/// The name of the getter or setter of `key`.
fn accessor_name(global: &JSGlobalObject, prefix: &str, key: JSValue) -> JsResult<JSValue> {
    let mut name = StringBuilder::init();
    name.append_latin1(prefix.as_bytes());
    name.append_latin1(b" ");
    if key.is_symbol() {
        name.append_latin1(b"[");
        name.append_string(&key.get_description(global));
        name.append_latin1(b"]");
    } else {
        name.append_string(&key.to_bun_string(global)?);
    }
    name.to_string(global)
}

fn is_prototype_key(global: &JSGlobalObject, key: JSValue) -> JsResult<bool> {
    Ok(key.is_string() && key.is_strict_equal(string(global, "prototype")?, global)?)
}

/// A function reads `prototype` straight from its storage, so an accessor put there would escape to script.
fn refuse_prototype_of_function(global: &JSGlobalObject, object: JSValue, key: JSValue) -> JsResult<()> {
    if is_prototype_key(global, key)? && engine::function_kind(object) == engine::SCRIPT_VISIBLE_FUNCTION {
        return Err(global.throw(format_args!("Cannot spy on the `prototype` property because it is not a function")));
    }
    Ok(())
}

/// The descriptor of `key` and the object of the prototype chain that has it.
fn find_descriptor(
    global: &JSGlobalObject,
    object: JSValue,
    key: JSValue,
) -> JsResult<Option<(JSValue, engine::Descriptor)>> {
    let mut holder = object;
    loop {
        if let Some(descriptor) = engine::own_descriptor(global, holder, key)? {
            return Ok(Some((holder, descriptor)));
        }
        let prototype = holder.get_prototype(global)?;
        if !prototype.is_object() {
            return Ok(None);
        }
        holder = prototype;
    }
}

/// Where a spy is installed.
#[derive(Copy, Clone)]
struct Target {
    object: JSValue,
    key: JSValue,
    is_opaque: bool,
}

impl Target {
    fn put(self, global: &JSGlobalObject, storage: JSValue, attributes: u32) -> JsResult<()> {
        engine::put_storage(global, self.object, self.key, storage, attributes, self.is_opaque)
    }

    /// `original` is what the object held under the key itself, `None` if it had no such property of its own.
    fn did_install(
        self,
        global: &JSGlobalObject,
        mock: Mock,
        original: Option<JSValue>,
        attributes: u32,
        flags: u8,
    ) -> JsResult<()> {
        realm::enter(global, mock, List::Spies)?;
        mock.add_trait(SPY);
        mock.set_spy_target(global, Some(self.object));
        mock.set_spy_key(global, Some(self.key));
        mock.set_spy_original(global, original);
        let payload = mock.payload();
        payload.attributes.set(attributes);
        payload.spy.set(flags | if self.is_opaque { SPY_OF_OPAQUE } else { 0 });
        Ok(())
    }
}

/// What the property is, before anything is changed.
struct Property {
    is_easy: bool,
    is_opaque: bool,
    has: bool,
    is_own: bool,
    is_data: bool,
    attributes: u32,
    value: Option<JSValue>,
    descriptor: Option<engine::Descriptor>,
}

fn inspect(global: &JSGlobalObject, object: JSValue, key: JSValue, access: Access) -> JsResult<Property> {
    if access == Access::Value && object.js_type() != JSType::ProxyObject {
        engine::materialize_getter(global, object, key)?;
    }

    let (found, attributes, value) = engine::lookup(global, object, key)?;
    let has = found & engine::HAS != 0;
    let mut property = Property {
        is_easy: false,
        is_opaque: false,
        has,
        is_own: found & engine::OWN != 0,
        is_data: found & engine::DATA != 0,
        attributes: if has { attributes } else { 0 },
        value,
        descriptor: None,
    };
    property.is_easy = access == Access::Value && (!has || property.is_data);

    property.is_opaque = engine::is_opaque_property(global, object, key)?;
    let is_opaque = property.is_opaque;
    if has && (!property.is_easy || is_opaque) {
        let found = find_descriptor(global, object, key)?;
        if is_opaque {
            let descriptor = found.map(|(_, descriptor)| descriptor);
            property.is_own = found.is_some_and(|(holder, _)| holder == object);
            property.attributes = descriptor
                .map_or(0, |descriptor| descriptor.attributes & (READ_ONLY | DONT_ENUM | DONT_DELETE | ACCESSOR));
            property.is_data = descriptor.is_some_and(|descriptor| descriptor.is_data());
            property.is_easy = access == Access::Value && property.is_data;
        }
        property.descriptor = found.map(|(_, descriptor)| descriptor);
    }

    engine::check_spy_is_allowed(global, object, key)?;
    Ok(property)
}

fn spy_on(cx: &mut JsScope<'_>, arguments: &[JsLocal<'_>], is_vitest: bool) -> JsResult<JSValue> {
    let global = cx.global();
    let argument = |index: usize| arguments.get(index).map_or(JSValue::UNDEFINED, |value| value.to_js());
    let object = argument(0);
    if arguments.len() < 2 || !object.is_object() {
        return Err(global.throw(format_args!("spyOn(target, prop) expects a target object and a property key")));
    }
    let key = engine::to_property_key(global, argument(1))?;

    let mut access = Access::Value;
    let access_type = argument(2);
    if access_type.to_boolean() {
        if access_type.is_string_literal() {
            let access_type = access_type.to_bun_string(global)?;
            if access_type.eq_ascii(b"get") {
                access = Access::Get;
            } else if access_type.eq_ascii(b"set") {
                access = Access::Set;
            }
        }
        if access == Access::Value {
            return Err(global.throw_type_error(format_args!(
                "spyOn(target, prop, accessType) expects accessType to be \"get\" or \"set\""
            )));
        }
    }

    let object = engine::spy_target(global, object, key)?;
    let property = inspect(global, object, key, access)?;
    let target = Target { object, key, is_opaque: property.is_opaque };
    if property.is_easy {
        spy_on_value(global, target, &property, is_vitest)
    } else {
        spy_on_accessor(global, target, &property, access, is_vitest)
    }
}

/// A property with a value, or a property that the object does not have.
fn spy_on_value(global: &JSGlobalObject, target: Target, property: &Property, is_vitest: bool) -> JsResult<JSValue> {
    let Target { object, key, .. } = target;
    let mut value = JSValue::UNDEFINED;
    if property.has {
        value = match property.value {
            Some(value) => value,
            None => engine::get(global, object, key)?,
        };
        if Mock::of(value).is_some() {
            return Ok(value);
        }
    }

    let is_namespace = engine::is_module_namespace(object);
    if is_namespace && !property.has {
        return Err(global.throw_type_error(format_args!(
            "spyOn(target, prop) expects the module namespace object to export `{}`",
            key_for_message(global, key)?
        )));
    }

    let mock = Mock::create(global, is_vitest)?;
    let attributes = if property.is_own { property.attributes } else { property.attributes & !DONT_DELETE };
    if property.has && value.is_callable() {
        wrap_function(global, mock, value, None)?;
        if !engine::replace_export(global, object, key, mock.function())? {
            target.put(global, mock.function(), attributes)?;
        }
    } else {
        refuse_prototype_of_function(global, object, key)?;
        mock.push_implementation(global, Kind::ReturnValue, value)?;
        if !engine::replace_export(global, object, key, mock.function())? {
            let accessor = engine::create_accessor(global, mock.function(), mock.function())?;
            target.put(global, accessor, attributes | ACCESSOR)?;
        }
    }

    let flags = if is_namespace { SPY_OF_EXPORT } else { 0 };
    target.did_install(global, mock, property.is_own.then_some(value), property.attributes, flags)?;
    Ok(mock.function())
}

/// A property's getter or setter, or the method that a getter returns.
fn spy_on_accessor(
    global: &JSGlobalObject,
    target: Target,
    property: &Property,
    access: Access,
    is_vitest: bool,
) -> JsResult<JSValue> {
    let Target { object, key, is_opaque } = target;
    let which = if access == Access::Set { "setter" } else { "getter" };
    if !property.has {
        return Err(global.throw_type_error(format_args!(
            "spyOn(target, prop, accessType) expects target to have the property `{}`",
            key_for_message(global, key)?
        )));
    }
    if engine::is_module_namespace(object) {
        return Err(global.throw_type_error(format_args!(
            "Cannot spy on the {which} of the `{}` export because the exports of a module namespace object are not accessors",
            key_for_message(global, key)?
        )));
    }
    refuse_prototype_of_function(global, object, key)?;

    let descriptor = property.descriptor;
    let accessor = descriptor.filter(|descriptor| descriptor.is_accessor());
    let mut getter = accessor.map_or(JSValue::UNDEFINED, |descriptor| descriptor.getter);
    let mut setter = accessor.map_or(JSValue::UNDEFINED, |descriptor| descriptor.setter);

    let mut original = if access == Access::Set { setter } else { getter };
    if access == Access::Value && !(getter == setter && Mock::of(getter).is_some()) {
        original = engine::get(global, object, key)?;
        if !original.is_callable() {
            let kind = if original.is_null() {
                String::from("null")
            } else {
                original.js_type_string(global).to_string()
            };
            return Err(global.throw_type_error(format_args!(
                "Cannot spy on the `{}` property because it is not a function; {kind} given instead",
                key_for_message(global, key)?
            )));
        }
    }
    if Mock::of(original).is_some() {
        return Ok(original);
    }

    let (storage, attributes) = engine::own_storage(global, object, key)?;
    if storage.is_some() && !is_opaque && !engine::can_redefine(global, object, key)? {
        return Err(global.throw_type_error(format_args!(
            "Cannot spy on the {which} of the `{}` property because it cannot be redefined",
            key_for_message(global, key)?
        )));
    }

    let mock = Mock::create(global, is_vitest)?;
    if original.is_callable() {
        wrap_function(global, mock, original, None)?;
    } else if access == Access::Get
        && let Some(data) = descriptor.filter(|descriptor| descriptor.is_data())
    {
        mock.push_implementation(global, Kind::ReturnValue, data.value)?;
    }

    match access {
        Access::Value => {
            let return_this = JSFunction::create(global, "", generated::Bun__Mock__returnBoundThis, 0, Default::default());
            getter = return_this.bind(global, mock.function(), &BunString::static_("bound "), 0.0, &[])?;
            mock.set_spy_getter(global, Some(getter));
        }
        Access::Get => {
            mock.set_name(global, accessor_name(global, "get", key)?)?;
            getter = mock.function();
        }
        Access::Set => {
            mock.set_name(global, accessor_name(global, "set", key)?)?;
            setter = mock.function();
        }
    }

    let replacement = engine::create_accessor(global, getter, setter)?;
    let dont_enum = descriptor.map_or(0, |descriptor| descriptor.attributes & DONT_ENUM);
    target.put(global, replacement, ACCESSOR | dont_enum)?;

    target.did_install(global, mock, storage, attributes, SPY_OF_ACCESSOR)?;
    Ok(mock.function())
}

impl Mock {
    pub(super) fn did_uninstall(self, global: &JSGlobalObject) {
        self.set_spy_target(global, None);
        self.set_spy_key(global, None);
        self.set_spy_original(global, None);
        self.set_spy_getter(global, None);
        let payload = self.payload();
        payload.spy.set(0);
        payload.attributes.set(0);
        drop(payload);
        realm::leave(self, List::Spies);
    }

    /// Puts the property back as it was. That can throw, for a module namespace export or an indexed property,
    /// and the spy stays then.
    pub(super) fn clear_spy(self, global: &JSGlobalObject, should_reset: bool) -> JsResult<()> {
        if should_reset {
            self.clear(global)?;
            self.reset_configuration(global)?;
        }
        if let Some(target) = self.spy_target()
            && let Err(error) = self.put_back_original(global, target)
        {
            let mut kept = None;
            realm::keep_first_error(global, &mut kept, error)?;
            realm::enter(global, self, List::Spies)?;
            return realm::throw_kept(global, kept);
        }
        self.did_uninstall(global);
        Ok(())
    }

    fn put_back_original(self, global: &JSGlobalObject, object: JSValue) -> JsResult<()> {
        let original = self.spy_original();
        let Some(key) = self.spy_key() else {
            return Ok(());
        };
        let payload = self.payload();
        let (flags, attributes) = (payload.spy.get(), payload.attributes.get());
        drop(payload);
        let is_opaque = flags & SPY_OF_OPAQUE != 0;

        if flags & SPY_OF_EXPORT != 0 {
            return match original {
                Some(original) => engine::restore_export(global, object, key, original),
                None => Ok(()),
            };
        }

        if flags & SPY_OF_ACCESSOR != 0 {
            let (current, _) = engine::own_storage(global, object, key)?;
            let is_installed = current.is_some_and(|current| {
                engine::accessor_contains(current, self.function(), false)
                    || self.spy_getter().is_some_and(|getter| engine::accessor_contains(current, getter, true))
            });
            if !is_installed {
                return Ok(());
            }
        }

        match original {
            Some(original) => engine::put_storage(global, object, key, original, attributes, is_opaque),
            None => engine::remove_own(global, object, key, is_opaque),
        }
    }
}

/// For the fake timers, which leave a spy that was restored alone.
pub(crate) fn is_restored_spy(value: JSValue) -> bool {
    Mock::of(value).is_some_and(Mock::is_restored_spy)
}

pub(crate) fn js_spy_on<'a>(cx: &mut JsScope<'a>, args: &'a [JsLocal<'a>]) -> JsResult<JSValue> {
    spy_on(cx, args, false)
}

pub(crate) fn jest_spy_on<'a>(cx: &mut JsScope<'a>, args: &'a [JsLocal<'a>]) -> JsResult<JSValue> {
    let spy = spy_on(cx, args, false)?;
    if let Some(mock) = Mock::of(spy)
        && !mock.has_trait(VITEST)
    {
        mock.add_trait(JEST);
    }
    Ok(spy)
}

pub(crate) fn vitest_spy_on<'a>(cx: &mut JsScope<'a>, args: &'a [JsLocal<'a>]) -> JsResult<JSValue> {
    spy_on(cx, args, true)
}
