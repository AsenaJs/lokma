//! `vi.mockObject()` and automocked modules.

use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::{JSFunction, JSGlobalObject, JSMap, JSValue, JsResult};

use super::calls::set_prototype_property;
use super::engine::{self, DONT_ENUM, Intrinsic};
use super::methods::for_each_index;
use super::state::{AUTOMOCK, Mock, get, put_own_property, string};
use crate::generated_bindgen::mock as generated;

#[derive(Copy, Clone, PartialEq, Eq)]
enum Role {
    Member,
    Exports,
    Prototype,
}

struct Automocker<'a> {
    global: &'a JSGlobalObject,
    spy: bool,
    leave_original_alone: bool,
    /// From each original to what stands for it.
    replacements: JSValue,
    /// A stack of originals, replacements and kinds whose members are still to be mocked.
    pending: JSValue,
    pending_length: u32,
    accessor: Option<JSValue>,
}

impl Automocker<'_> {
    fn replacements(&self) -> &JSMap {
        JSMap::from_js(&self.replacements).expect("a map")
    }

    fn push(&mut self, value: JSValue) -> JsResult<()> {
        self.pending.put_index(self.global, self.pending_length, value)?;
        self.pending_length += 1;
        Ok(())
    }

    fn pop(&mut self) -> JsResult<JSValue> {
        self.pending_length -= 1;
        self.pending.get_index(self.global, self.pending_length)
    }

    fn replacement_for(&mut self, value: JSValue, role: Role) -> JsResult<JSValue> {
        let global = self.global;
        if !value.is_object() {
            return Ok(value);
        }
        let known = self.replacements().get(global, value)?;
        if !known.is_undefined() {
            return Ok(known);
        }

        let mut kind = engine::automock_kind(global, value)?;
        let replacement = match kind {
            engine::ARRAY => JSValue::create_empty_array(global, 0)?,
            engine::OBJECT => {
                let mut in_place = self.spy;
                if self.spy && self.leave_original_alone && role == Role::Prototype {
                    engine::create_object(global, value)?
                } else {
                    if role == Role::Exports || (self.spy && self.leave_original_alone) {
                        let prototype = value.get_prototype(global)?;
                        if !prototype.is_object()
                            || prototype == engine::intrinsic(global, Intrinsic::ObjectPrototype)
                        {
                            in_place = false;
                            if role == Role::Exports {
                                kind = engine::MODULE;
                            }
                        } else if self.spy && self.leave_original_alone && role != Role::Exports {
                            return Ok(value);
                        }
                    }
                    if in_place { value } else { JSValue::create_empty_object(global, 0) }
                }
            }
            engine::MODULE => {
                let module = engine::create_object(global, JSValue::NULL)?;
                let tag = engine::intrinsic(global, Intrinsic::ToStringTagSymbol);
                engine::put_storage(global, module, tag, string(global, "Module")?, DONT_ENUM, false)?;
                module
            }
            engine::FUNCTION => {
                let mock = Mock::create(global, true)?;
                mock.add_trait(AUTOMOCK);
                mock.copy_name_and_length(global, value)?;
                if self.spy {
                    mock.set_initial_implementation(global, value)?;
                }
                mock.function()
            }
            _ => return Ok(value),
        };

        self.replacements().set(global, value, replacement)?;
        if kind != engine::ARRAY || self.spy {
            self.push(value)?;
            self.push(replacement)?;
            self.push(JSValue::js_number_from_int32(i32::from(kind)))?;
        }
        Ok(replacement)
    }

    fn mock_elements(&mut self, original: JSValue, replacement: JSValue) -> JsResult<()> {
        let global = self.global;
        let length = u64::from(get(global, original, "length")?.to_u32());
        for_each_index(global, original, length, |index| {
            let key = JSValue::js_number_from_uint64(u64::from(index)).to_bun_string(global)?;
            let key = bun_jsc::StringJsc::into_js(key, global)?;
            if !engine::has_property(global, original, key)? {
                return Ok(());
            }
            let element = original.get_index(global, index)?;
            let mocked = self.replacement_for(element, Role::Member)?;
            replacement.put_index(global, index, mocked)
        })?;
        engine::set_array_length(global, replacement, length as u32)
    }

    fn accessor(&mut self) -> JSValue {
        let global = self.global;
        *self.accessor.get_or_insert_with(|| {
            JSFunction::create(global, "", generated::Bun__Mock__mocked, 0, Default::default())
        })
    }

    fn mock_members(&mut self, original: JSValue, replacement: JSValue, kind: u8) -> JsResult<()> {
        let global = self.global;
        let is_module = kind == engine::MODULE || get(global, original, "__esModule")?.to_boolean();
        let is_function = kind == engine::FUNCTION;
        let in_place = original == replacement;

        let object_prototype = engine::intrinsic(global, Intrinsic::ObjectPrototype);
        let function_prototype = engine::intrinsic(global, Intrinsic::FunctionPrototype);
        let reg_exp_prototype = engine::intrinsic(global, Intrinsic::RegExpPrototype);
        let prototype_key = string(global, "prototype")?;
        let mut of_every_function = [JSValue::UNDEFINED; 4];
        if is_function {
            of_every_function = [
                string(global, "length")?,
                string(global, "name")?,
                string(global, "arguments")?,
                string(global, "caller")?,
            ];
        }
        let to_string_tag = engine::intrinsic(global, Intrinsic::ToStringTagSymbol);

        let seen = JSMap::create(global);
        let seen = JSMap::from_js(&seen).expect("a map");
        let mut holder = original;
        while holder != object_prototype && holder != function_prototype && holder != reg_exp_prototype {
            let keys = engine::own_keys(global, holder)?;
            for index in 0..keys.get_length(global)? {
                let key = keys.get_index(global, index as u32)?;
                if !seen.get(global, key)?.is_undefined() {
                    continue;
                }
                seen.set(global, key, JSValue::TRUE)?;
                if is_function && key.is_string() {
                    let mut skipped = false;
                    for name in &of_every_function {
                        skipped = skipped || key.is_strict_equal(*name, global)?;
                    }
                    if skipped {
                        continue;
                    }
                }
                if kind == engine::MODULE && key == to_string_tag {
                    continue;
                }
                let Some(descriptor) = engine::own_descriptor(global, holder, key)? else {
                    continue;
                };

                let is_prototype = is_function && key.is_string() && key.is_strict_equal(prototype_key, global)?;
                let value = if descriptor.is_data() {
                    descriptor.value
                } else if is_module || !descriptor.getter.is_object() {
                    engine::get(global, original, key)?
                } else {
                    if in_place {
                        continue;
                    }
                    let mut descriptor = descriptor;
                    if !self.spy {
                        let accessor = self.accessor();
                        descriptor.getter = accessor;
                        if descriptor.setter.is_object() {
                            descriptor.setter = accessor;
                        }
                    }
                    put_own_property(global, replacement, key, &descriptor)?;
                    continue;
                };

                let role = if is_prototype { Role::Prototype } else { Role::Member };
                let mocked = self.replacement_for(value, role)?;

                if in_place {
                    if mocked != value {
                        engine::put(global, replacement, key, mocked, false)?;
                    }
                } else if is_prototype && let Some(mock) = Mock::of(replacement) {
                    set_prototype_property(global, mock, mocked)?;
                } else {
                    engine::put_storage(global, replacement, key, mocked, 0, false)?;
                }
            }

            if kind == engine::MODULE {
                break;
            }
            let next = holder.get_prototype(global)?;
            if !next.is_object() {
                break;
            }
            holder = next;
        }
        Ok(())
    }
}

fn automock(
    global: &JSGlobalObject,
    value: JSValue,
    role: Role,
    spy: bool,
    leave_original_alone: bool,
) -> JsResult<JSValue> {
    let mut automocker = Automocker {
        global,
        spy,
        leave_original_alone,
        replacements: JSMap::create(global),
        pending: JSValue::create_empty_array(global, 0)?,
        pending_length: 0,
        accessor: None,
    };
    let result = automocker.replacement_for(value, role)?;

    while automocker.pending_length > 0 {
        let kind = automocker.pop()?.to_int32() as u8;
        let replacement = automocker.pop()?;
        let original = automocker.pop()?;
        if kind == engine::ARRAY {
            automocker.mock_elements(original, replacement)?;
        } else {
            automocker.mock_members(original, replacement, kind)?;
        }
    }
    Ok(result)
}

/// Automocks a module's exports. With `spy` the mocks call through, and nested objects are mutated in place
/// unless `leave_original_alone`.
#[unsafe(no_mangle)]
extern "C" fn Bun__Mock__mockObject(
    global: &JSGlobalObject,
    exports: JSValue,
    spy: bool,
    leave_original_alone: bool,
) -> JSValue {
    bun_jsc::to_js_host_call(global, || automock(global, exports, Role::Exports, spy, leave_original_alone))
}

pub(crate) fn js_mock_object<'a>(
    cx: &mut JsScope<'a>,
    value: JsLocal<'a>,
    options: JsLocal<'a>,
) -> JsResult<JSValue> {
    let global = cx.global();
    let options = options.to_js();
    let spy = options.is_object() && get(global, options, "spy")?.to_boolean();
    automock(global, value.to_js(), Role::Member, spy, false)
}
