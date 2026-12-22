//! `assert.partialDeepStrictEqual` (node's `kPartial` mode): `expected` has to be contained in
//! `actual`, at every depth. A cycle is accepted only where both sides come back to a value together.
//!
//! <https://github.com/nodejs/node/blob/main/lib/internal/util/comparisons.js>

use std::borrow::Cow;

use bun_core::{StackCheck, String as BunString};

use crate::bindgen::{BufferSource, JsLocal, JsScope, JsWrapper, RegExpObject};
use crate::crypto_key::{JSCryptoKey, JSKeyObject};
use crate::js_array_buffer::{JSArrayBuffer, JSArrayBufferView};
use crate::js_map::{JSMap, JSSet};
use crate::js_object::{Identifier, PropertyNameArray};
use crate::node_util_types::boxed_primitive_value;
use crate::typed_elements::{ElementKind, contains_in_order};
use crate::webcore::DOMURL;
use crate::{
    ArrayBuffer, JSGlobalObject, JSObject, JSType, JSValue, JsResult, MarkedValues, StringJsc,
    host_fn,
};

unsafe extern "C" {
    safe fn SnapshotFormat__isArray(global: &JSGlobalObject, value: JSValue) -> bool;
    safe fn Bun__JSValue__objectPrototypeToString(
        global: &JSGlobalObject,
        value: JSValue,
    ) -> JSValue;
    safe fn Bun__CryptoKey__equals(
        a: JsLocal<'_, JSCryptoKey>,
        b: JsLocal<'_, JSCryptoKey>,
    ) -> bool;
    safe fn JSC__JSValue__strictDeepEquals(a: JSValue, b: JSValue, global: &JSGlobalObject)
    -> bool;
    safe fn JSC__JSObject__ownEnumerableKeys(
        object: JsLocal<'_, JSObject>,
        global: &JSGlobalObject,
        only_non_index: bool,
    ) -> Option<PropertyNameArray>;
    safe fn JSC__JSObject__getByIdentifier(
        object: JsLocal<'_, JSObject>,
        global: &JSGlobalObject,
        name: &Identifier,
    ) -> JSValue;
}

const MAX_SAFE_INTEGER: f64 = 9_007_199_254_740_991.0;

type Compare<'a, 'cx> = fn(&mut Walk<'a, 'cx>, JsLocal<'a>, JsLocal<'a>) -> JsResult<bool>;

/// `seen` holds the addresses of the pairs on the way down, which the calls above hold alive.
struct Walk<'a, 'cx> {
    cx: &'cx mut JsScope<'a>,
    stack: StackCheck,
    actual_seen: Vec<usize>,
    expected_seen: Vec<usize>,
}

fn is_zero(value: JSValue) -> bool {
    value.is_number() && value.as_number() == 0.0
}

fn is_weak_or_promise(kind: JSType) -> bool {
    matches!(kind, JSType::WeakSet | JSType::WeakMap | JSType::JSPromise)
}

fn element_kind(kind: JSType) -> ElementKind {
    match kind {
        JSType::Int16Array | JSType::Uint16Array => ElementKind::Bits { width: 2 },
        JSType::Int32Array | JSType::Uint32Array => ElementKind::Bits { width: 4 },
        JSType::BigInt64Array | JSType::BigUint64Array => ElementKind::Bits { width: 8 },
        JSType::Float16Array => ElementKind::Float16,
        JSType::Float32Array => ElementKind::Float32,
        JSType::Float64Array => ElementKind::Float64,
        _ => ElementKind::Bits { width: 1 },
    }
}

fn is_detached(value: JsLocal<'_>) -> bool {
    value
        .downcast::<JSArrayBufferView>()
        .is_some_and(|view| view.is_detached())
        || value
            .downcast::<JSArrayBuffer>()
            .is_some_and(|buffer| buffer.is_detached())
}

/// Whether `Object.is` finds `key` among `values`.
fn contains_same<'a>(
    values: MarkedValues<'_, 'a>,
    key: JsLocal<'a>,
    global: &JSGlobalObject,
) -> JsResult<bool> {
    for index in 0..values.len() {
        let Some(value) = values.get(index) else {
            break;
        };
        if value.to_js().is_same_value(key.to_js(), global)? {
            return Ok(true);
        }
    }
    Ok(false)
}

fn same_value_zero(a: JSValue, b: JSValue, global: &JSGlobalObject) -> JsResult<bool> {
    Ok((is_zero(a) && is_zero(b)) || a.is_same_value(b, global)?)
}

impl<'a, 'cx> Walk<'a, 'cx> {
    fn compare(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        if !self.stack.is_safe_to_recurse() {
            return Err(self.cx.global().throw_stack_overflow());
        }
        let (a, b) = (actual.to_js(), expected.to_js());
        if is_zero(a) && is_zero(b) {
            return Ok(a.as_number().is_sign_negative() == b.as_number().is_sign_negative());
        }
        if a.is_same_value(b, self.cx.global())? {
            return Ok(true);
        }

        let actual_type = a.js_type();
        let expected_type = b.js_type();

        if is_weak_or_promise(actual_type) || is_weak_or_promise(expected_type) {
            return Ok(false);
        }

        if let (Some(actual_map), Some(expected_map)) =
            (actual.downcast::<JSMap>(), expected.downcast::<JSMap>())
        {
            let (a_map, b_map) = (actual_map.to_js(), expected_map.to_js());
            if let (Some(a_map), Some(b_map)) = (a_map.as_map(), b_map.as_map())
                && b_map.size() > a_map.size()
            {
                return Ok(false);
            }
            return self.guarded(actual, expected, Self::map_subset_and_properties);
        }

        if actual.downcast::<JSArrayBufferView>().is_some()
            || expected.downcast::<JSArrayBufferView>().is_some()
        {
            if actual_type != expected_type || !self.buffer_contents(actual, expected)? {
                return Ok(false);
            }
            if actual_type == JSType::DataView {
                return self.guarded(actual, expected, Self::object_subset);
            }
            return self.guarded(actual, expected, Self::non_index_object_subset);
        }

        let actual_is_buffer = actual_type == JSType::ArrayBuffer;
        let expected_is_buffer = expected_type == JSType::ArrayBuffer;
        if actual_is_buffer || expected_is_buffer {
            if actual_is_buffer != expected_is_buffer
                || !self.same_tag(actual, expected)?
                || !self.buffer_contents(actual, expected)?
            {
                return Ok(false);
            }
            return self.guarded(actual, expected, Self::object_subset);
        }

        match (
            actual.downcast::<JSKeyObject>(),
            expected.downcast::<JSKeyObject>(),
        ) {
            (None, None) => {}
            (Some(_), Some(_)) => {
                if !self.key_objects_equal(actual, expected)? {
                    return Ok(false);
                }
                return self.guarded(actual, expected, Self::object_subset);
            }
            _ => return Ok(false),
        }

        match (
            actual.downcast::<JSCryptoKey>(),
            expected.downcast::<JSCryptoKey>(),
        ) {
            (None, None) => {}
            (Some(actual_key), Some(expected_key)) => {
                if !Bun__CryptoKey__equals(actual_key, expected_key) {
                    return Ok(false);
                }
                return self.guarded(actual, expected, Self::object_subset);
            }
            _ => return Ok(false),
        }

        match (
            actual.as_value().as_wrapper::<DOMURL>(),
            expected.as_value().as_wrapper::<DOMURL>(),
        ) {
            (None, None) => {}
            (Some(actual_url), Some(expected_url)) => {
                let actual_href = self.href(actual_url)?;
                let expected_href = self.href(expected_url)?;
                if !actual_href.is_strict_equal(expected_href, self.cx.global())? {
                    return Ok(false);
                }
                return self.guarded(actual, expected, Self::object_subset);
            }
            _ => return Ok(false),
        }

        let actual_is_error = actual_type == JSType::ErrorInstance;
        let expected_is_error = expected_type == JSType::ErrorInstance;
        if actual_is_error || expected_is_error {
            if actual_is_error != expected_is_error {
                return Ok(false);
            }
            return self.guarded(actual, expected, Self::error_subset);
        }

        if let (Some(actual_set), Some(expected_set)) =
            (actual.downcast::<JSSet>(), expected.downcast::<JSSet>())
        {
            if expected_set.size() > actual_set.size() {
                return Ok(false);
            }
            return self.guarded(actual, expected, Self::set_subset_and_properties);
        }

        let actual_is_date = actual_type == JSType::JSDate;
        let expected_is_date = expected_type == JSType::JSDate;
        if actual_is_date || expected_is_date {
            if actual_is_date != expected_is_date {
                return Ok(false);
            }
            let (actual_time, expected_time) = (a.get_unix_timestamp(), b.get_unix_timestamp());
            if actual_time != expected_time && !(actual_time.is_nan() && expected_time.is_nan()) {
                return Ok(false);
            }
            return self.guarded(actual, expected, Self::object_subset);
        }

        match (
            actual.downcast::<RegExpObject>(),
            expected.downcast::<RegExpObject>(),
        ) {
            (None, None) => {}
            (Some(actual_reg_exp), Some(expected_reg_exp)) => {
                let (mut actual_flags, mut expected_flags) = ([0; 16], [0; 16]);
                if !actual_reg_exp.pattern().eql(&expected_reg_exp.pattern())
                    || actual_reg_exp.flags(&mut actual_flags)
                        != expected_reg_exp.flags(&mut expected_flags)
                {
                    return Ok(false);
                }
                if !self.same_last_index(actual, expected)? {
                    return Ok(false);
                }
                return self.guarded(actual, expected, Self::object_subset);
            }
            _ => return Ok(false),
        }

        match (boxed_primitive_value(a), boxed_primitive_value(b)) {
            (None, None) => {}
            (Some(actual_inner), Some(expected_inner)) => {
                if !actual_inner.is_same_value(expected_inner, self.cx.global())? {
                    return Ok(false);
                }
                return self.guarded(actual, expected, Self::object_subset);
            }
            _ => return Ok(false),
        }

        let global = self.cx.global();
        let actual_is_array =
            host_fn::from_js_host_call_generic(global, || SnapshotFormat__isArray(global, a))?;
        let expected_is_array =
            host_fn::from_js_host_call_generic(global, || SnapshotFormat__isArray(global, b))?;
        if actual_is_array != expected_is_array {
            return Ok(false);
        }
        if actual_is_array {
            return self.guarded(actual, expected, Self::array_subsequence);
        }

        if !a.is_object() || a.is_callable() || !b.is_object() || b.is_callable() {
            return host_fn::from_js_host_call_generic(global, || {
                JSC__JSValue__strictDeepEquals(a, b, global)
            });
        }

        if !self.same_tag(actual, expected)? {
            return Ok(false);
        }

        self.guarded(actual, expected, Self::object_subset)
    }

    fn guarded(
        &mut self,
        actual: JsLocal<'a>,
        expected: JsLocal<'a>,
        compare: Compare<'a, 'cx>,
    ) -> JsResult<bool> {
        let had_actual = self.actual_seen.contains(&actual.address());
        let had_expected = self.expected_seen.contains(&expected.address());
        if had_actual || had_expected {
            return Ok(had_actual && had_expected);
        }
        bun_core::handle_oom(self.actual_seen.try_reserve(1));
        self.actual_seen.push(actual.address());
        bun_core::handle_oom(self.expected_seen.try_reserve(1));
        self.expected_seen.push(expected.address());
        let result = compare(self, actual, expected);
        self.actual_seen.pop();
        self.expected_seen.pop();
        result
    }

    /// `Object.prototype.toString` of both, as it was when the realm was made.
    fn same_tag(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        let global = self.cx.global();
        let actual_tag = host_fn::from_js_host_call(global, || {
            Bun__JSValue__objectPrototypeToString(global, actual.to_js())
        })?;
        let expected_tag = host_fn::from_js_host_call(global, || {
            Bun__JSValue__objectPrototypeToString(global, expected.to_js())
        })?;
        actual_tag.is_strict_equal(expected_tag, global)
    }

    /// Both are views of the same type, or both `ArrayBuffer`s.
    fn buffer_contents(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        let global = self.cx.global();
        if is_detached(actual) || is_detached(expected) {
            return Err(global.throw_type_error(format_args!(
                "Cannot perform Construct on a detached ArrayBuffer"
            )));
        }
        let kind = actual.to_js().js_type();
        if kind != expected.to_js().js_type() {
            return Ok(false);
        }
        let (actual_value, expected_value) = (actual, expected);
        let (Some(actual), Some(expected)) = (
            actual.to_js().as_array_buffer(global),
            expected.to_js().as_array_buffer(global),
        ) else {
            return Ok(false);
        };
        let actual_bytes = self.bytes(actual_value, &actual);
        let expected_bytes = self.bytes(expected_value, &expected);
        Ok(contains_in_order(
            &actual_bytes,
            &expected_bytes,
            element_kind(kind),
        ))
    }

    /// The bytes of `value`, which `buffer` describes. Another thread can write to shared memory
    /// meanwhile, so that is copied first.
    fn bytes<'b>(&mut self, value: JsLocal<'a>, buffer: &'b ArrayBuffer) -> Cow<'b, [u8]> {
        if !buffer.shared {
            return Cow::Borrowed(buffer.byte_slice());
        }
        let source = value
            .downcast::<JSArrayBufferView>()
            .map(|view| view.upcast::<BufferSource>())
            .or_else(|| value.downcast::<JSArrayBuffer>().map(|it| it.upcast()));
        source.map_or(Cow::Borrowed(&[]), |source| {
            Cow::Owned(source.with_racy_bytes(&self.cx.heap, |bytes| {
                bun_core::handle_oom(bytes.try_to_vec())
            }))
        })
    }

    fn key_objects_equal(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        let Some(object) = actual.downcast::<JSObject>() else {
            return Ok(false);
        };
        let equals = object.get_named(self.cx, "equals")?.to_js();
        if !equals.is_callable() {
            return Ok(false);
        }
        let result = equals.call_for_running_script(
            self.cx.global(),
            actual.to_js(),
            &[expected.to_js()],
        )?;
        Ok(result.to_boolean())
    }

    /// What the `href` getter of the class answers, whatever the object has under that name.
    fn href(&mut self, url: JsWrapper<'a, DOMURL>) -> JsResult<JSValue> {
        let payload = url.payload_guard();
        match payload.get_href(url, &self.cx.heap) {
            Ok(href) => Ok(href.to_js()),
            Err(error) => Err(error.into_js_error(self.cx.global())),
        }
    }

    fn same_last_index(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        let (Some(actual), Some(expected)) = (
            actual.downcast::<JSObject>(),
            expected.downcast::<JSObject>(),
        ) else {
            return Ok(false);
        };
        let actual = actual.get_named(self.cx, "lastIndex")?.to_js();
        let expected = expected.get_named(self.cx, "lastIndex")?.to_js();
        actual.is_same_value(expected, self.cx.global())
    }

    fn get(&mut self, object: JsLocal<'a, JSObject>, name: &Identifier) -> JsResult<JsLocal<'a>> {
        let global = self.cx.global();
        let value = host_fn::from_js_host_call(global, || {
            JSC__JSObject__getByIdentifier(object, global, name)
        })?;
        Ok(JsLocal::new(&self.cx.heap, value))
    }

    fn keys(
        &mut self,
        object: JsLocal<'a, JSObject>,
        only_non_index: bool,
    ) -> JsResult<PropertyNameArray> {
        let global = self.cx.global();
        crate::call_null_is_throw(global, || {
            JSC__JSObject__ownEnumerableKeys(object, global, only_non_index)
        })
    }

    /// Every one of `names` is an own enumerable property of `actual`, with a value that contains
    /// what `expected` has under it.
    fn properties(
        &mut self,
        actual: JsLocal<'a, JSObject>,
        expected: JsLocal<'a, JSObject>,
        only_non_index: bool,
    ) -> JsResult<bool> {
        let names = self.keys(expected, only_non_index)?;
        for name in names.identifiers() {
            if !actual.is_own_enumerable(self.cx, name)? {
                return Ok(false);
            }
            let actual_value = self.get(actual, name)?;
            let expected_value = self.get(expected, name)?;
            if !self.compare(actual_value, expected_value)? {
                return Ok(false);
            }
        }
        Ok(true)
    }

    fn object_subset(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        let (Some(actual), Some(expected)) = (
            actual.downcast::<JSObject>(),
            expected.downcast::<JSObject>(),
        ) else {
            return Ok(false);
        };
        self.properties(actual, expected, false)
    }

    /// The elements are compared by the caller, with gaps, which a comparison by index would not allow.
    fn non_index_object_subset(
        &mut self,
        actual: JsLocal<'a>,
        expected: JsLocal<'a>,
    ) -> JsResult<bool> {
        let (Some(actual), Some(expected)) = (
            actual.downcast::<JSObject>(),
            expected.downcast::<JSObject>(),
        ) else {
            return Ok(false);
        };
        self.properties(actual, expected, true)
    }

    /// `ToLength(object.length)`
    fn length(&mut self, object: JsLocal<'a, JSObject>) -> JsResult<u64> {
        let length = object.get_named(self.cx, "length")?.to_js();
        let number = length.to_number(self.cx.global())?;
        Ok(if number > 0.0 {
            number.min(MAX_SAFE_INTEGER) as u64
        } else {
            0
        })
    }

    fn element(&mut self, object: JsLocal<'a, JSObject>, index: u64) -> JsResult<JsLocal<'a>> {
        let value = object.to_js().get_index(self.cx.global(), index as u32)?;
        Ok(JsLocal::new(&self.cx.heap, value))
    }

    fn array_subsequence(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        let (Some(actual_object), Some(expected_object)) = (
            actual.downcast::<JSObject>(),
            expected.downcast::<JSObject>(),
        ) else {
            return Ok(false);
        };
        let actual_length = self.length(actual_object)?;
        let expected_length = self.length(expected_object)?;
        if expected_length > actual_length {
            return Ok(false);
        }

        let mut position = 0;
        for index in 0..expected_length {
            let last_candidate = actual_length - expected_length + index;
            let expected_element = self.element(expected_object, index)?;
            let mut matched = false;
            while !matched && position <= last_candidate {
                let actual_element = self.element(actual_object, position)?;
                matched = self.compare(actual_element, expected_element)?;
                position += 1;
            }
            if !matched {
                return Ok(false);
            }
        }

        self.non_index_object_subset(actual, expected)
    }

    /// Each entry of `actual` answers for at most one of `expected`. A key is looked up as itself
    /// first, and an object also among the keys that contain it.
    fn map_subset(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        let (Some(actual_map), Some(expected_map)) =
            (actual.downcast::<JSMap>(), expected.downcast::<JSMap>())
        else {
            return Ok(false);
        };
        MarkedValues::scope(|entries| {
            MarkedValues::scope(|used_keys| {
                let mut used = Vec::new();
                let mut materialized = false;
                let expected_entries = expected_map.entries(&self.cx.heap);
                while let Some((expected_key, Some(expected_value))) =
                    expected_entries.next(&self.cx.heap)
                {
                    let global = self.cx.global();
                    let map_value = actual_map.to_js();
                    let Some(map) = map_value.as_map() else {
                        return Ok(false);
                    };
                    let identity_present = map.has(global, expected_key.to_js())?;
                    let already_used = contains_same(used_keys, expected_key, global)?;
                    if identity_present && !already_used {
                        let mut identity_index = None;
                        for index in 0..used.len() {
                            let Some(key) = entries.get(index * 2) else {
                                break;
                            };
                            if same_value_zero(key.to_js(), expected_key.to_js(), global)? {
                                identity_index = Some(index);
                                break;
                            }
                        }
                        if identity_index.is_none_or(|index| !used[index]) {
                            let actual_value = actual_map.get(&self.cx.heap, expected_key)?;
                            if self.compare(actual_value, expected_value)? {
                                used_keys.push(expected_key);
                                if let Some(index) = identity_index {
                                    used[index] = true;
                                }
                                continue;
                            }
                        }
                    }
                    if !expected_key.to_js().is_object() {
                        return Ok(false);
                    }
                    if !materialized {
                        materialized = true;
                        let actual_entries = actual_map.entries(&self.cx.heap);
                        while let Some((key, Some(value))) = actual_entries.next(&self.cx.heap) {
                            entries.push(key);
                            entries.push(value);
                            bun_core::handle_oom(used.try_reserve(1));
                            used.push(false);
                        }
                    }
                    let mut matched = false;
                    for index in 0..used.len() {
                        if used[index] {
                            continue;
                        }
                        let (Some(key), Some(value)) =
                            (entries.get(index * 2), entries.get(index * 2 + 1))
                        else {
                            break;
                        };
                        if contains_same(used_keys, key, self.cx.global())?
                            || !self.compare(key, expected_key)?
                        {
                            continue;
                        }
                        if self.compare(value, expected_value)? {
                            used[index] = true;
                            matched = true;
                            break;
                        }
                    }
                    if !matched {
                        return Ok(false);
                    }
                }
                Ok(true)
            })
        })
    }

    /// Items are compared as everything else is, so `{ a: 1 }` contains an item of `{ a: 1, b: 2 }`.
    fn set_subset(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        let (Some(actual_set), Some(expected_set)) =
            (actual.downcast::<JSSet>(), expected.downcast::<JSSet>())
        else {
            return Ok(false);
        };
        MarkedValues::scope(|items| {
            let mut used = Vec::new();
            let actual_items = actual_set.keys(&self.cx.heap);
            while let Some((item, _)) = actual_items.next(&self.cx.heap) {
                items.push(item);
                bun_core::handle_oom(used.try_reserve(1));
                used.push(false);
            }
            let expected_items = expected_set.keys(&self.cx.heap);
            while let Some((expected_item, _)) = expected_items.next(&self.cx.heap) {
                let mut matched = false;
                for index in 0..used.len() {
                    if used[index] {
                        continue;
                    }
                    let Some(item) = items.get(index) else {
                        break;
                    };
                    if self.compare(item, expected_item)? {
                        used[index] = true;
                        matched = true;
                        break;
                    }
                }
                if !matched {
                    return Ok(false);
                }
            }
            Ok(true)
        })
    }

    fn map_subset_and_properties(
        &mut self,
        actual: JsLocal<'a>,
        expected: JsLocal<'a>,
    ) -> JsResult<bool> {
        Ok(self.map_subset(actual, expected)? && self.object_subset(actual, expected)?)
    }

    fn set_subset_and_properties(
        &mut self,
        actual: JsLocal<'a>,
        expected: JsLocal<'a>,
    ) -> JsResult<bool> {
        Ok(self.set_subset(actual, expected)? && self.object_subset(actual, expected)?)
    }

    /// `message`, `name` and `errors`, unless `expected` has `undefined` or an empty message there.
    /// An own `cause` of `expected`, even `undefined`, has to be one of `actual` too.
    fn error_subset(&mut self, actual: JsLocal<'a>, expected: JsLocal<'a>) -> JsResult<bool> {
        let (Some(actual_object), Some(expected_object)) = (
            actual.downcast::<JSObject>(),
            expected.downcast::<JSObject>(),
        ) else {
            return Ok(false);
        };
        for name in ["message", "name", "errors"] {
            let expected_value = expected_object.get_named(self.cx, name)?;
            if expected_value.to_js().is_undefined() {
                continue;
            }
            if name == "message"
                && expected_value
                    .to_js()
                    .as_string()
                    .is_some_and(|message| message.length() == 0)
            {
                continue;
            }
            let actual_value = actual_object.get_named(self.cx, name)?;
            if !self.compare(actual_value, expected_value)? {
                return Ok(false);
            }
        }

        let global = self.cx.global();
        let cause = BunString::static_("cause").to_js(global)?;
        if expected.to_js().has_own_property_value(global, cause)? {
            if !actual.to_js().has_own_property_value(global, cause)? {
                return Ok(false);
            }
            let actual_cause = actual_object.get_named(self.cx, "cause")?;
            let expected_cause = expected_object.get_named(self.cx, "cause")?;
            if !self.compare(actual_cause, expected_cause)? {
                return Ok(false);
            }
        }
        self.object_subset(actual, expected)
    }
}

pub(crate) fn partial_deep_strict_equal<'a>(
    cx: &mut JsScope<'a>,
    actual: JsLocal<'a>,
    expected: JsLocal<'a>,
) -> JsResult<bool> {
    Walk {
        cx,
        stack: StackCheck::init(),
        actual_seen: Vec::new(),
        expected_seen: Vec::new(),
    }
    .compare(actual, expected)
}
