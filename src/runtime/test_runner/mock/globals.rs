//! `vi.stubEnv()`, `vi.stubGlobal()` and `vi.dynamicImportSettled()`.

use bun_core::String as BunString;
use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::{JSFunction, JSGlobalObject, JSMap, JSPromise, JSValue, JsResult, StringJsc as _};

use super::engine::{self, Descriptor};
use super::realm;
use super::state::string;
use crate::generated_bindgen::mock as generated;

unsafe extern "C" {
    safe fn Bun__Timer__setTimeout(
        global: &JSGlobalObject,
        callback: JSValue,
        arguments: JSValue,
        countdown: JSValue,
    ) -> JSValue;
}

/// A JavaScript array of a map from each name to its place, the names, and the values: what was added comes back
/// in order, and the collector sees all of it.
#[derive(Copy, Clone)]
struct Stubs<'a> {
    global: &'a JSGlobalObject,
    parts: JSValue,
}

impl<'a> Stubs<'a> {
    fn create(global: &'a JSGlobalObject) -> JsResult<Self> {
        let parts = [
            JSMap::create(global),
            JSValue::create_empty_array(global, 0)?,
            JSValue::create_empty_array(global, 0)?,
        ];
        Ok(Self { global, parts: JSValue::create_array_from_slice(global, &parts)? })
    }

    fn part(self, index: u32) -> JsResult<JSValue> {
        self.parts.get_index(self.global, index)
    }

    fn place(self, name: JSValue) -> JsResult<Option<u32>> {
        let places = self.part(0)?;
        let place = JSMap::from_js(&places).expect("a map").get(self.global, name)?;
        Ok(place.is_number().then(|| place.to_u32()))
    }

    fn has(self, name: JSValue) -> JsResult<bool> {
        Ok(self.place(name)?.is_some())
    }

    fn set(self, name: JSValue, value: JSValue) -> JsResult<()> {
        let global = self.global;
        let values = self.part(2)?;
        if let Some(place) = self.place(name)? {
            return values.put_index(global, place, value);
        }
        let names = self.part(1)?;
        let place = names.get_length(global)? as u32;
        names.put_index(global, place, name)?;
        values.put_index(global, place, value)?;
        let places = self.part(0)?;
        JSMap::from_js(&places).expect("a map").set(global, name, JSValue::js_number_from_uint64(u64::from(place)))
    }

    /// Calls `apply` for each entry. An error does not stop the walk: the first one is thrown at the end.
    fn for_each(self, mut apply: impl FnMut(JSValue, JSValue) -> JsResult<()>) -> JsResult<()> {
        let global = self.global;
        let names = self.part(1)?;
        let values = self.part(2)?;
        let mut first_error = None;
        let mut index = 0;
        while u64::from(index) < names.get_length(global)? {
            let entry = apply(names.get_index(global, index)?, values.get_index(global, index)?);
            if let Err(error) = entry {
                realm::keep_first_error(global, &mut first_error, error)?;
            }
            index += 1;
        }
        realm::throw_kept(global, first_error)
    }
}

type Field = (
    fn(JSValue) -> Option<JSValue>,
    fn(JSValue, &JSGlobalObject, Option<JSValue>),
);

const ENVS: Field = (realm::stubbed_envs, realm::set_stubbed_envs);
const GLOBALS: Field = (realm::stubbed_globals, realm::set_stubbed_globals);
const ENVS_OF_PRELOAD: Field = (realm::envs_of_preload, realm::set_envs_of_preload);
const GLOBALS_OF_PRELOAD: Field = (realm::globals_of_preload, realm::set_globals_of_preload);

fn stubs<'a>(global: &'a JSGlobalObject, (get, _): Field) -> JsResult<Option<Stubs<'a>>> {
    let realm = realm::of(global)?;
    Ok(get(realm).map(|parts| Stubs { global, parts }))
}

fn ensure_stubs<'a>(global: &'a JSGlobalObject, field: Field) -> JsResult<Stubs<'a>> {
    if let Some(stubs) = stubs(global, field)? {
        return Ok(stubs);
    }
    let stubs = Stubs::create(global)?;
    (field.1)(realm::of(global)?, global, Some(stubs.parts));
    Ok(stubs)
}

/// What a preload stubbed is stubbed again when a test file ends, so the next one starts with it.
fn did_stub(global: &JSGlobalObject, of_preload: Field, name: JSValue, stub: JSValue) -> JsResult<()> {
    if crate::test_runner::module_mock::JSMock__isInPreload(global) {
        ensure_stubs(global, of_preload)?.set(name, stub)?;
    }
    Ok(())
}

/// Takes the originals out of `field` and gives each to `restore`.
fn restore_originals(
    global: &JSGlobalObject,
    field: Field,
    of_preload: Field,
    restore: impl FnMut(JSValue, JSValue) -> JsResult<()>,
) -> JsResult<()> {
    let Some(originals) = stubs(global, field)? else {
        return Ok(());
    };
    let realm = realm::of(global)?;
    (field.1)(realm, global, None);
    if global.bun_vm().is_in_preload.get() {
        (of_preload.1)(realm, global, None);
    }
    originals.for_each(restore)
}

/// The original of a stubbed global: `undefined` where there was none, else the parts of its descriptor.
fn save_descriptor(global: &JSGlobalObject, descriptor: Option<Descriptor>) -> JsResult<JSValue> {
    let Some(descriptor) = descriptor else {
        return Ok(JSValue::UNDEFINED);
    };
    JSValue::create_array_from_slice(
        global,
        &[
            JSValue::js_number_from_uint64(u64::from(descriptor.attributes)),
            descriptor.value,
            descriptor.getter,
            descriptor.setter,
        ],
    )
}

fn restore_global(global: &JSGlobalObject, name: JSValue, original: JSValue) -> JsResult<()> {
    let target = global.to_js_value();
    if original.is_undefined() {
        return engine::delete(global, target, name);
    }
    let descriptor = Descriptor::from_parts(
        original.get_index(global, 0)?.to_u32(),
        original.get_index(global, 1)?,
        original.get_index(global, 2)?,
        original.get_index(global, 3)?,
    );
    engine::define_own(global, target, name, &descriptor)
}

fn unstub_all_globals_of(global: &JSGlobalObject) -> JsResult<()> {
    restore_originals(global, GLOBALS, GLOBALS_OF_PRELOAD, |name, original| {
        restore_global(global, name, original)
    })
}

fn stub_global_of(global: &JSGlobalObject, name: JSValue, value: JSValue) -> JsResult<()> {
    let name = engine::to_property_key(global, name)?;
    let target = global.to_js_value();
    let originals = ensure_stubs(global, GLOBALS)?;
    if !originals.has(name)? {
        let descriptor = engine::own_descriptor(global, target, name)?;
        originals.set(name, save_descriptor(global, descriptor)?)?;
    }
    engine::define_own(global, target, name, &Descriptor::data(value))?;
    did_stub(global, GLOBALS_OF_PRELOAD, name, value)
}

fn set_env(global: &JSGlobalObject, env: JSValue, name: JSValue, value: JSValue) -> JsResult<()> {
    let name = engine::to_property_key(global, name)?;
    if value.is_undefined() {
        return engine::delete(global, env, name);
    }
    engine::put(global, env, name, value, true)
}

fn unstub_all_envs_of(global: &JSGlobalObject) -> JsResult<()> {
    if stubs(global, ENVS)?.is_none() {
        return Ok(());
    }
    let env = engine::process_env(global)?;
    restore_originals(global, ENVS, ENVS_OF_PRELOAD, |name, original| set_env(global, env, name, original))
}

/// Windows compares the names of environment variables without case.
fn env_key(global: &JSGlobalObject, name: &BunString, name_value: JSValue) -> JsResult<JSValue> {
    if !cfg!(windows) {
        return Ok(name_value);
    }
    let bytes = name.to_utf8();
    match core::str::from_utf8(&bytes) {
        Ok(text) => BunString::clone_utf8(text.to_uppercase().as_bytes()).into_js(global),
        Err(_) => Ok(name_value),
    }
}

fn stub_env_of(global: &JSGlobalObject, name: JSValue, mut value: JSValue) -> JsResult<()> {
    let name = name.to_bun_string(global)?;
    if !value.is_undefined() {
        value = if name.eq_ascii(b"DEV") || name.eq_ascii(b"PROD") || name.eq_ascii(b"SSR") {
            string(global, if value.to_boolean() { "1" } else { "" })?
        } else {
            value.to_js_string(global)?.to_js()
        };
    }

    let env = engine::process_env(global)?;
    let originals = ensure_stubs(global, ENVS)?;
    let name_value = name.to_js(global)?;
    let key = env_key(global, &name, name_value)?;
    if !originals.has(key)? {
        let property = engine::to_property_key(global, name_value)?;
        let original = engine::get_own_value(global, env, property)?.unwrap_or(JSValue::UNDEFINED);
        originals.set(key, original)?;
    }

    set_env(global, env, name_value, value)?;
    did_stub(global, ENVS_OF_PRELOAD, key, value)
}

pub(crate) fn unstub_all_envs(global: &JSGlobalObject) -> JsResult<()> {
    unstub_all_envs_of(global)
}

pub(crate) fn unstub_all_globals(global: &JSGlobalObject) -> JsResult<()> {
    unstub_all_globals_of(global)
}

/// Call after the two above. A test file may have undone or replaced the preload's stubs.
pub(crate) fn stub_what_preload_stubbed(global: &JSGlobalObject) -> JsResult<()> {
    if let Some(envs) = stubs(global, ENVS_OF_PRELOAD)? {
        envs.for_each(|name, stub| stub_env_of(global, name, stub))?;
    }
    if let Some(globals) = stubs(global, GLOBALS_OF_PRELOAD)? {
        globals.for_each(|name, stub| stub_global_of(global, name, stub))?;
    }
    Ok(())
}

pub(crate) fn stub_env<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    name: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    stub_env_of(global, name.to_js(), value.to_js())?;
    Ok(engine::strict_this(global, this_value.to_js()))
}

pub(crate) fn js_unstub_all_envs<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let global = cx.global();
    unstub_all_envs_of(global)?;
    Ok(engine::strict_this(global, this_value.to_js()))
}

pub(crate) fn stub_global<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    name: JsLocal<'a>,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    stub_global_of(global, name.to_js(), value.to_js())?;
    Ok(engine::strict_this(global, this_value.to_js()))
}

pub(crate) fn js_unstub_all_globals<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<JSValue> {
    let global = cx.global();
    unstub_all_globals_of(global)?;
    Ok(engine::strict_this(global, this_value.to_js()))
}

struct Imports<'a> {
    global: &'a JSGlobalObject,
    realm: JSValue,
}

impl Imports<'_> {
    /// Drops the imports that have settled and returns one that has not.
    fn pending(&self) -> JsResult<Option<JSValue>> {
        let global = self.global;
        let (Some(by_promise), Some(imports)) = (realm::imports_by_promise(self.realm), realm::imports(self.realm))
        else {
            return Ok(None);
        };
        let keys = JSMap::from_js(&by_promise).expect("a map");
        let unsettled = JSValue::create_empty_array(global, 0)?;
        let mut pending = None;
        let mut length = 0;
        for index in 0..imports.get_length(global)? {
            let import = imports.get_index(global, index as u32)?;
            let is_pending = import
                .as_any_promise()
                .is_some_and(|promise| promise.status() == bun_jsc::PromiseStatus::Pending);
            if !is_pending {
                keys.remove(global, import)?;
                continue;
            }
            unsettled.put_index(global, length, import)?;
            length += 1;
            if pending.is_some() {
                continue;
            }
            let key = keys.get(global, import)?;
            let is_factory = key.is_string()
                && engine::is_module_mock_waiting_for_factory(global, &key.to_bun_string(global)?)?;
            if !is_factory {
                pending = Some(import);
            }
        }
        realm::set_imports(self.realm, global, Some(unsettled));
        Ok(pending)
    }

    fn add(&self, import: JSValue, key: JSValue) -> JsResult<()> {
        let global = self.global;
        if realm::imports(self.realm).is_none() {
            realm::set_imports_by_promise(self.realm, global, Some(JSMap::create(global)));
            realm::set_imports(self.realm, global, Some(JSValue::create_empty_array(global, 0)?));
        }
        let by_promise = realm::imports_by_promise(self.realm).expect("set above");
        let keys = JSMap::from_js(&by_promise).expect("a map");
        let size = keys.size();
        if size >= 16 && size.is_power_of_two() {
            self.pending()?;
        }
        if keys.get(global, import)?.is_undefined() {
            let imports = realm::imports(self.realm).expect("set above");
            imports.put_index(global, imports.get_length(global)? as u32, import)?;
        }
        keys.set(global, import, if key.is_string() { key } else { JSValue::NULL })
    }

    fn name(&self, import: JSValue, key: JSValue) -> JsResult<()> {
        let Some(by_promise) = realm::imports_by_promise(self.realm) else {
            return Ok(());
        };
        let keys = JSMap::from_js(&by_promise).expect("a map");
        if keys.get(self.global, import)?.is_undefined() {
            return Ok(());
        }
        keys.set(self.global, import, key)
    }
}

fn imports(global: &JSGlobalObject) -> JsResult<Imports<'_>> {
    Ok(Imports { global, realm: realm::of(global)? })
}

/// For `vi.dynamicImportSettled()`. `import` is the module loader's own promise for an `import()`, not the one
/// script gets. `key` is `undefined` unless there are module mocks.
#[unsafe(no_mangle)]
extern "C" fn Bun__Mock__didStartDynamicImport(global: &JSGlobalObject, import: JSValue, key: JSValue) -> JSValue {
    bun_jsc::to_js_host_call(global, || {
        imports(global)?.add(import, key)?;
        Ok(JSValue::UNDEFINED)
    })
}

/// The module loader has resolved an `import()` that `Bun__Mock__didStartDynamicImport` told of. Nothing is done if
/// the import has been forgotten since.
#[unsafe(no_mangle)]
extern "C" fn Bun__Mock__didResolveDynamicImport(global: &JSGlobalObject, import: JSValue, key: JSValue) -> JSValue {
    bun_jsc::to_js_host_call(global, || {
        imports(global)?.name(import, key)?;
        Ok(JSValue::UNDEFINED)
    })
}

/// The module loader lets its registry go, so nothing of it can settle any more.
#[unsafe(no_mangle)]
extern "C" fn Bun__Mock__forgetDynamicImports(global: &JSGlobalObject) {
    forget_dynamic_imports(global);
}

pub(crate) fn forget_dynamic_imports(global: &JSGlobalObject) {
    if let Some(realm) = engine::realm(global) {
        realm::set_imports_by_promise(realm, global, None);
        realm::set_imports(realm, global, None);
    }
}

/// Uses the real `setTimeout(0)`, so anything the test scheduled earlier runs first.
fn fulfill_once_imports_settle(global: &JSGlobalObject, promise: JSValue) -> JsResult<()> {
    let fulfill = JSFunction::create(global, "", generated::Bun__ViUtils__fulfillUnlessImporting, 1, Default::default());
    bun_jsc::call_check_slow(global, || {
        Bun__Timer__setTimeout(global, fulfill, promise, JSValue::js_number_from_int32(0))
    })?;
    Ok(())
}

fn fulfill(global: &JSGlobalObject, promise: JSValue) -> JsResult<()> {
    match promise.as_any_promise() {
        Some(promise) => promise.resolve(global, JSValue::UNDEFINED),
        None => Ok(()),
    }
}

fn did_settle_function(global: &JSGlobalObject) -> JSValue {
    JSFunction::create(global, "", generated::Bun__ViUtils__dynamicImportDidSettle, 2, Default::default())
}

pub(crate) fn dynamic_import_settled(cx: &mut JsScope<'_>) -> JsResult<JSValue> {
    let global = cx.global();
    let promise = JSPromise::create(global).to_js();
    if let Some(pending) = imports(global)?.pending()?
        && engine::react_ahead_of_program(global, pending, promise, did_settle_function(global))?
    {
        return Ok(promise);
    }
    fulfill_once_imports_settle(global, promise)?;
    Ok(promise)
}

pub(crate) fn fulfill_unless_importing<'a>(cx: &mut JsScope<'a>, promise: JsLocal<'a>) -> JsResult<JSValue> {
    let global = cx.global();
    let promise = promise.to_js();
    let Some(pending) = imports(global)?.pending()? else {
        fulfill(global, promise)?;
        return Ok(JSValue::UNDEFINED);
    };
    let did_settle = did_settle_function(global);
    if !engine::react_ahead_of_program(global, pending, promise, did_settle)? {
        pending.then_with_value(
            global,
            promise,
            generated::Bun__ViUtils__dynamicImportDidSettle,
            generated::Bun__ViUtils__dynamicImportDidSettle,
        );
    }
    Ok(JSValue::UNDEFINED)
}

pub(crate) fn dynamic_import_did_settle<'a>(
    cx: &mut JsScope<'a>,
    _settled: JsLocal<'a>,
    promise: JsLocal<'a>,
) -> JsResult<JSValue> {
    fulfill_once_imports_settle(cx.global(), promise.to_js())?;
    Ok(JSValue::UNDEFINED)
}
