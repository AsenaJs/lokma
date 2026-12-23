//! Converts JavaScript values to `bun_crypto::webcrypto` and its errors back, with the messages of Node's lib/internal/webidl.js.

use core::fmt::{self, Display};

use bun_base64::{Alphabet, url_safe_encode_len};
use bun_core::{EncodedSlice, RacyBytes, SensitiveBytes};
use bun_crypto::ec::NamedCurve;
use bun_crypto::jwk::{self, MemberName, MemberValue};
use bun_crypto::webcrypto::{
    self, Algorithm, Cause, DictionaryType, ErrorKind, HashAlgorithm, JsonWebKey, KeyFormat,
    KeyOps, KeyUsage, KeyUsages, MAX_BUFFER_LENGTH, NormalizedAlgorithm, Operation, Params,
};
use bun_simdutf_sys::simdutf;

use super::CryptoKey;
use super::crypto_key::create_usages;
use crate::bindgen::{BufferSource, Error, JsHeap, JsLocal, JsScope, Result};
use crate::generated_bindgen::subtle_crypto::{JwkKtyOrCrv, JwkMemberName};
use crate::js_final_object::DEFAULT_INLINE_CAPACITY;
use crate::virtual_machine::synthetic_allocation_limit;
use crate::{
    BuiltinName, DOMExceptionCode, ErrorCode, JSArray, JSArrayBuffer, JSArrayBufferView, JSObject,
    JSString, JSType, JSValue, StringJsc as _, WrapperGuard,
};

#[cold]
pub(super) fn webcrypto_error<'a>(cx: &mut JsScope<'a>, error: webcrypto::Error) -> Error<'a> {
    let (heap, message) = (&cx.heap, &*error.message);
    let error_with_code =
        |code, message: &str| heap.error_with_code(code, format_args!("{message}"));
    let code = match error.kind {
        ErrorKind::NotSupportedError => DOMExceptionCode::NotSupportedError,
        ErrorKind::SyntaxError => DOMExceptionCode::SyntaxError,
        ErrorKind::InvalidAccessError => DOMExceptionCode::InvalidAccessError,
        ErrorKind::DataError => DOMExceptionCode::DataError,
        ErrorKind::OperationError => DOMExceptionCode::OperationError,
        ErrorKind::TypeError => return heap.type_error(format_args!("{message}")),
    };
    let cause = match error.cause {
        None => return heap.dom_exception(code, format_args!("{message}")),
        Some(Cause::Openssl(error)) => cx.openssl_error(&error),
        Some(Cause::OperationFailed(reason)) => {
            error_with_code(ErrorCode::CRYPTO_OPERATION_FAILED, reason)
        }
        Some(Cause::InvalidJwk(reason)) => error_with_code(ErrorCode::CRYPTO_INVALID_JWK, reason),
        Some(Cause::InvalidRawKey) => {
            error_with_code(ErrorCode::INVALID_ARG_VALUE, "Invalid key data")
        }
        Some(Cause::OutOfRange(reason)) => error_with_code(ErrorCode::OUT_OF_RANGE, reason),
    };
    cx.dom_exception_with_cause(code, format_args!("{message}"), cause)
}

/// The `TypeError` that `throwTypeError` of the C++ throws without a message.
#[cold]
fn plain_type_error<'a>(heap: &JsHeap<'a>) -> Error<'a> {
    heap.type_error(format_args!("Type error"))
}

#[cold]
fn not_a_sequence<'a>(heap: &JsHeap<'a>) -> Error<'a> {
    let message = EncodedSlice::latin1(b"Value is not a sequence");
    heap.coded_type_error(ErrorCode::INVALID_ARG_TYPE, [message])
}

#[cold]
fn missing_member<'a>(
    heap: &JsHeap<'a>,
    dictionary: &str,
    member: &str,
    member_type: &str,
) -> Error<'a> {
    let message = format!(
        "Member {dictionary}.{member} is required and must be an instance of {member_type}"
    );
    let message = EncodedSlice::latin1(message.as_bytes());
    heap.coded_type_error(ErrorCode::MISSING_OPTION, [message])
}

/// `None` for a caught exception. A termination still propagates.
fn ok_unless_terminated<'a, T>(
    cx: &mut JsScope<'a>,
    result: Result<'a, T>,
) -> Result<'a, Option<T>> {
    match result {
        Ok(value) => Ok(Some(value)),
        Err(error) => Ok(error.into_value(cx).map(|_| None)?),
    }
}

#[derive(Clone, Copy)]
enum ValueSource {
    Method(&'static str),
    AlgorithmNormalization,
    ToCryptoKey,
    /// Nothing is inherited, as if it had been parsed in a realm of its own.
    ParsedJson,
}

#[derive(Clone, Copy)]
enum MessageContext<'p> {
    Value,
    Argument(usize),
    PassedAlgorithm,
    Member(&'static str, &'p Self),
    Element(&'p Self, usize),
}

/// `options.prefix` in Node.
impl Display for ValueSource {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Method(name) => write!(f, "Failed to execute '{name}' on 'SubtleCrypto': "),
            Self::AlgorithmNormalization => f.write_str("Failed to normalize algorithm: "),
            Self::ToCryptoKey | Self::ParsedJson => Ok(()),
        }
    }
}

impl Display for MessageContext<'_> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Value => f.write_str("Value"),
            Self::Argument(index) => {
                let suffix = ["st", "nd", "rd"].get(*index).unwrap_or(&"th");
                write!(f, "{}{suffix} argument", index + 1)
            }
            Self::PassedAlgorithm => f.write_str("passed algorithm"),
            Self::Member(key, Self::Value) => f.write_str(key),
            Self::Member(key, parent) => write!(f, "{key} in {parent}"),
            Self::Element(parent, index) => write!(f, "{parent}[{index}]"),
        }
    }
}

#[derive(Clone, Copy)]
pub(super) struct ValueToConvert<'a, 'p> {
    pub(super) value: JsLocal<'a>,
    source: ValueSource,
    context: MessageContext<'p>,
}

#[derive(Clone, Copy)]
pub(super) enum AlgorithmIdentifier<'a> {
    Object(JsLocal<'a, JSObject>),
    Name(JsLocal<'a, JSString>),
}

pub(super) fn check_allocation_limit<'a>(
    heap: &JsHeap<'a>,
    len: usize,
    name: &str,
) -> Result<'a, ()> {
    if len <= synthetic_allocation_limit().min(MAX_BUFFER_LENGTH) {
        return Ok(());
    }
    let code = DOMExceptionCode::OperationError;
    Err(heap.dom_exception(code, format_args!("{name} data is too large")))
}

pub(super) fn with_bytes_within_allocation_limit<'a, R>(
    heap: &JsHeap<'a>,
    buffer: JsLocal<'a, BufferSource>,
    f: impl FnOnce(RacyBytes<'_>) -> R,
) -> Result<'a, R> {
    buffer.with_racy_bytes(heap, |bytes| {
        check_allocation_limit(heap, bytes.len(), "Input")?;
        Ok(f(bytes))
    })
}

pub(super) fn copy_bytes<'a>(
    heap: &JsHeap<'a>,
    buffer: JsLocal<'a, BufferSource>,
) -> Result<'a, SensitiveBytes> {
    Ok(with_bytes_within_allocation_limit(heap, buffer, |it| {
        SensitiveBytes::try_copy(it)
    })??)
}

impl<'a> ValueToConvert<'a, '_> {
    pub(super) fn argument_of_to_crypto_key(value: JsLocal<'a>) -> Self {
        Self {
            value,
            source: ValueSource::ToCryptoKey,
            context: MessageContext::Value,
        }
    }

    fn is_parsed_json(self) -> bool {
        matches!(self.source, ValueSource::ParsedJson)
    }

    #[cold]
    fn make_exception_with_code(
        self,
        heap: &JsHeap<'a>,
        code: ErrorCode,
        reason: &dyn Display,
    ) -> Error<'a> {
        let message = format!("{}{} {reason}", self.source, self.context);
        heap.coded_type_error(code, [EncodedSlice::latin1(message.as_bytes())])
    }

    #[cold]
    fn make_exception(self, heap: &JsHeap<'a>, reason: &str) -> Error<'a> {
        self.make_exception_with_code(heap, ErrorCode::INVALID_ARG_TYPE, &reason)
    }

    pub(super) fn to_boolean(self) -> bool {
        self.value.to_boolean()
    }

    pub(super) fn to_dom_string(self, cx: &mut JsScope<'a>) -> Result<'a, JsLocal<'a, JSString>> {
        if let Some(string) = self.value.as_string() {
            return Ok(string);
        }
        if self.value.to_js().is_symbol() {
            let message = format_args!("Cannot convert a symbol to a string");
            return Err(cx.heap.type_error(message));
        }
        if self.is_parsed_json() && self.value.to_js().is_object() {
            let message = format_args!("Cannot convert object to primitive value");
            return Err(cx.heap.type_error(message));
        }
        Ok(self.value.to_string(cx)?)
    }

    fn to_bun_string(self, cx: &mut JsScope<'a>) -> Result<'a, bun_core::String> {
        Ok(self.to_dom_string(cx)?.to_js().to_bun_string(cx.global())?)
    }

    /// With `[EnforceRange]`, as `convertToIntegerEnforceRange` of the C++ did it: a non-negative
    /// 32-bit integer that is too large gets a `TypeError` without a range.
    fn convert_to_int(self, cx: &mut JsScope<'a>, max: u32) -> Result<'a, u32> {
        let value = self.value.to_js();
        if value.is_big_int() {
            let message = format_args!("Conversion from 'BigInt' to 'number' is not allowed.");
            return Err(cx.heap.type_error(message));
        }
        if value.is_symbol() {
            let message = format_args!("Cannot convert a symbol to a number");
            return Err(cx.heap.type_error(message));
        }
        if value.is_int32() && value.as_int32() >= 0 && value.as_int32().unsigned_abs() > max {
            return Err(plain_type_error(&cx.heap));
        }
        let number = value.to_number(cx.global())?;
        let integer = number.trunc();
        if number.is_finite() && (0.0..=f64::from(max)).contains(&integer) {
            return Ok(integer as u32);
        }
        let shown = if number.is_finite() { integer } else { number };
        let shown = JsLocal::new(&cx.heap, JSValue::js_number(shown)).to_string(cx)?;
        let shown = shown.to_js().to_bun_string(cx.global())?;
        let message = format_args!("Value {shown} is outside the range [0, {max}]");
        Err(cx.heap.type_error(message))
    }

    pub(super) fn to_unsigned_long(self, cx: &mut JsScope<'a>) -> Result<'a, u32> {
        self.convert_to_int(cx, u32::MAX)
    }

    /// Without `[EnforceRange]`: modulo 2^32, so `undefined` is 0.
    pub(super) fn to_wrapping_unsigned_long(self, cx: &mut JsScope<'a>) -> Result<'a, u32> {
        if self.value.to_js().is_big_int() {
            let message = format_args!("Conversion from 'BigInt' to 'number' is not allowed.");
            return Err(cx.heap.type_error(message));
        }
        Ok(self.value.to_js().coerce_to_i32(cx.global())? as u32)
    }

    fn to_unsigned_short(self, cx: &mut JsScope<'a>) -> Result<'a, u16> {
        Ok(self.convert_to_int(cx, u16::MAX.into())? as u16)
    }

    fn to_octet(self, cx: &mut JsScope<'a>) -> Result<'a, u8> {
        Ok(self.convert_to_int(cx, u8::MAX.into())? as u8)
    }

    fn to_enumeration<T>(
        self,
        cx: &mut JsScope<'a>,
        enum_name: &str,
        from_name: fn(EncodedSlice<'_>) -> Option<T>,
    ) -> Result<'a, T> {
        let text = self.to_dom_string(cx)?.view(&cx.heap)?;
        from_name(text.to_encoded_slice()).ok_or_else(|| {
            let prefix = format!("{}{} '", self.source, self.context);
            let suffix = format!("' is not a valid enum value of type {enum_name}.");
            cx.heap.coded_type_error(
                ErrorCode::INVALID_ARG_VALUE,
                [
                    EncodedSlice::latin1(prefix.as_bytes()),
                    text.to_encoded_slice(),
                    EncodedSlice::latin1(suffix.as_bytes()),
                ],
            )
        })
    }

    pub(super) fn to_key_format(self, cx: &mut JsScope<'a>) -> Result<'a, KeyFormat> {
        self.to_enumeration(cx, "KeyFormat", KeyFormat::from_name)
    }

    fn for_each_element(
        self,
        cx: &mut JsScope<'a>,
        f: &mut dyn FnMut(&mut JsScope<'a>, ValueToConvert<'a, '_>) -> Result<'a, ()>,
    ) -> Result<'a, ()> {
        /// No dense array is longer. A sparse one can be, and an iterator may never end.
        const MAX_ELEMENTS: usize = 1 << 28;
        let mut visit = |cx: &mut JsScope<'a>, value, index| {
            if index == MAX_ELEMENTS {
                return Err(self.make_exception(&cx.heap, "has too many elements."));
            }
            let element = ValueToConvert {
                value,
                source: self.source,
                context: MessageContext::Element(&self.context, index),
            };
            f(cx, element)
        };
        if self.is_parsed_json() {
            let Some(array) = self.value.downcast::<JSArray>() else {
                return Err(not_a_sequence(&cx.heap));
            };
            for index in 0..array.length() {
                let value = JSObject::get_index(array.to_js(), cx.global(), index)?;
                let value = JsLocal::new(&cx.heap, value);
                visit(cx, value, index as usize)?;
            }
            return Ok(());
        } else if let Some(object) = self.value.downcast::<JSObject>()
            && let Some(method) = object.get(cx, BuiltinName::iterator)?.as_callable()
        {
            let mut index = 0;
            return Ok(object.try_for_each_with(cx, method, |cx, value| {
                visit(cx, value, index).map_err(|error| error.into_js_error(cx.global()))?;
                index += 1;
                Ok(())
            })?);
        }
        Err(not_a_sequence(&cx.heap))
    }

    pub(super) fn to_key_usages(self, cx: &mut JsScope<'a>) -> Result<'a, KeyUsages> {
        let mut usages = KeyUsages::empty();
        self.for_each_element(cx, &mut |cx, usage| {
            if usage.value.to_js().is_symbol() {
                return Err(cx.heap.type_error(format_args!("value must be a string")));
            }
            usages |= usage.to_enumeration(cx, "KeyUsage", KeyUsage::from_name)?;
            Ok(())
        })?;
        Ok(usages)
    }

    pub(super) fn to_crypto_key(
        self,
        heap: &JsHeap<'a>,
    ) -> Result<'a, WrapperGuard<'a, CryptoKey>> {
        (self.value.as_class_ref())
            .ok_or_else(|| self.make_exception(heap, "is not of type CryptoKey."))
    }

    /// Whether the value takes the buffer branch of the union `(ArrayBufferView or ArrayBuffer or
    /// dictionary)`. A shared buffer that cannot grow falls through to the dictionary, a resizable
    /// one is refused by [`to_buffer_source`](Self::to_buffer_source).
    pub(super) fn is_buffer_source(self) -> bool {
        if let Some(view) = self.value.downcast::<JSArrayBufferView>() {
            return !view.is_shared() || view.is_resizable();
        }
        (self.value.downcast::<JSArrayBuffer>())
            .is_some_and(|it| !it.is_shared() || it.max_byte_length().is_some())
    }

    /// Whether the value is an `ArrayBuffer` or a view of one, shared and resizable ones included.
    pub(super) fn is_array_buffer_or_view(self) -> bool {
        self.value.downcast::<JSArrayBufferView>().is_some()
            || self.value.downcast::<JSArrayBuffer>().is_some()
    }

    /// Whether [`to_buffer_source`](Self::to_buffer_source) takes the value.
    pub(super) fn is_fixed_unshared_buffer_source(self) -> bool {
        if let Some(view) = self.value.downcast::<JSArrayBufferView>() {
            return !view.is_shared() && !view.is_resizable();
        }
        (self.value.downcast::<JSArrayBuffer>())
            .is_some_and(|it| !it.is_shared() && it.max_byte_length().is_none())
    }

    /// Neither shared nor resizable.
    pub(super) fn to_buffer_source(
        self,
        heap: &JsHeap<'a>,
    ) -> Result<'a, JsLocal<'a, BufferSource>> {
        if let Some(view) = self.value.downcast::<JSArrayBufferView>() {
            if view.is_resizable() {
                let message = format_args!("ArrayBufferView cannot be resizable");
                return Err(heap.type_error(message));
            }
            if !view.is_shared() {
                return Ok(view.upcast());
            }
        } else if let Some(buffer) = self.value.downcast::<JSArrayBuffer>() {
            if buffer.max_byte_length().is_some() {
                let message = format_args!("ArrayBuffer cannot be resizable");
                return Err(heap.type_error(message));
            }
            if !buffer.is_shared() {
                return Ok(buffer.upcast());
            }
        }
        Err(plain_type_error(heap))
    }

    fn to_uint8_array(self, heap: &JsHeap<'a>) -> Result<'a, JsLocal<'a, BufferSource>> {
        match self.value.to_js().js_type() {
            JSType::Uint8Array if self.is_fixed_unshared_buffer_source() => {
                self.to_buffer_source(heap)
            }
            _ => Err(plain_type_error(heap)),
        }
    }

    pub(super) fn to_algorithm_identifier(
        self,
        cx: &mut JsScope<'a>,
    ) -> Result<'a, AlgorithmIdentifier<'a>> {
        match self.value.downcast() {
            Some(object) => Ok(AlgorithmIdentifier::Object(object)),
            None => self.to_dom_string(cx).map(AlgorithmIdentifier::Name),
        }
    }

    fn get_member(
        &self,
        cx: &mut JsScope<'a>,
        key: &'static str,
    ) -> Result<'a, Option<ValueToConvert<'a, '_>>> {
        let value = match self.value.downcast::<JSObject>() {
            None => None,
            Some(object) if self.is_parsed_json() => {
                object.get_own(cx, EncodedSlice::latin1(key.as_bytes()))?
            }
            Some(object) => Some(object.get_named(cx, key)?),
        };
        Ok(value
            .filter(|it| !it.is_undefined())
            .map(|value| ValueToConvert {
                value,
                source: self.source,
                context: MessageContext::Member(key, &self.context),
            }))
    }

    fn check_dictionary(self, heap: &JsHeap<'a>) -> Result<'a, ()> {
        if self.value.is_undefined_or_null() || self.value.to_js().is_object() {
            return Ok(());
        }
        Err(plain_type_error(heap))
    }

    fn get_string_member(
        &self,
        cx: &mut JsScope<'a>,
        key: &'static str,
    ) -> Result<'a, Option<bun_core::String>> {
        (self.get_member(cx, key)?.map(|it| it.to_bun_string(cx))).transpose()
    }

    pub(super) fn to_json_web_key(self, cx: &mut JsScope<'a>) -> Result<'a, JsonWebKey> {
        self.check_dictionary(&cx.heap)?;
        Ok(JsonWebKey {
            alg: self.get_string_member(cx, "alg")?,
            crv: self.get_string_member(cx, "crv")?,
            d: self.get_string_member(cx, "d")?,
            dp: self.get_string_member(cx, "dp")?,
            dq: self.get_string_member(cx, "dq")?,
            e: self.get_string_member(cx, "e")?,
            ext: self.get_member(cx, "ext")?.map(ValueToConvert::to_boolean),
            k: self.get_string_member(cx, "k")?,
            key_ops: match self.get_member(cx, "key_ops")? {
                None => None,
                Some(value) => {
                    let mut key_ops = KeyOps::default();
                    value.for_each_element(cx, &mut |cx, name| {
                        let name = name.to_dom_string(cx)?.as_value().to_wtf_string(cx)?;
                        Ok(key_ops.add(name)?)
                    })?;
                    Some(key_ops)
                }
            },
            kty: self.get_string_member(cx, "kty")?,
            n: self.get_string_member(cx, "n")?,
            has_oth: match self.get_member(cx, "oth")? {
                None => false,
                Some(primes) => {
                    primes.for_each_element(cx, &mut |cx, prime| {
                        prime.check_dictionary(&cx.heap)?;
                        for key in ["d", "r", "t"] {
                            if prime.get_string_member(cx, key)?.is_none() {
                                let dictionary = "RsaOtherPrimesInfo";
                                return Err(missing_member(&cx.heap, dictionary, key, "DOMString"));
                            }
                        }
                        Ok(())
                    })?;
                    true
                }
            },
            p: self.get_string_member(cx, "p")?,
            r#priv: self.get_string_member(cx, "priv")?,
            r#pub: self.get_string_member(cx, "pub")?,
            q: self.get_string_member(cx, "q")?,
            qi: self.get_string_member(cx, "qi")?,
            r#use: self.get_string_member(cx, "use")?,
            x: self.get_string_member(cx, "x")?,
            y: self.get_string_member(cx, "y")?,
        })
    }
}

/// https://w3c.github.io/webcrypto/#concept-parse-a-jwk
/// The error of a text that does not parse is ours: the parser's own message would quote key material.
pub(super) fn parse_jwk<'a>(cx: &mut JsScope<'a>, utf8: &[u8]) -> Result<'a, JsonWebKey> {
    let mut parsed = None;
    if bun_core::strings::is_valid_utf8(utf8) {
        let json = bun_core::StringView::from_bytes(bun_core::strings::without_utf8_bom(utf8));
        let value = json.to_js_by_parse_json(cx.global());
        let value = value.map(|it| JsLocal::new(&cx.heap, it));
        parsed = ok_unless_terminated(cx, value.map_err(Error::from))?;
    }
    let Some(value) = parsed else {
        let message = format_args!("WrappedKey cannot be converted to a JSON object");
        return Err((cx.heap).dom_exception(DOMExceptionCode::DataError, message));
    };
    ValueToConvert {
        value,
        source: ValueSource::ParsedJson,
        context: MessageContext::Value,
    }
    .to_json_web_key(cx)
}

impl From<MemberName> for JwkMemberName {
    fn from(name: MemberName) -> Self {
        match name {
            MemberName::Alg => Self::Alg,
            MemberName::Crv => Self::Crv,
            MemberName::D => Self::D,
            MemberName::Dp => Self::Dp,
            MemberName::Dq => Self::Dq,
            MemberName::E => Self::E,
            MemberName::Ext => Self::Ext,
            MemberName::K => Self::K,
            MemberName::KeyOps => Self::KeyOps,
            MemberName::Kty => Self::Kty,
            MemberName::N => Self::N,
            MemberName::P => Self::P,
            MemberName::Priv => Self::Priv,
            MemberName::Pub => Self::Pub,
            MemberName::Q => Self::Q,
            MemberName::Qi => Self::Qi,
            MemberName::X => Self::X,
            MemberName::Y => Self::Y,
        }
    }
}

impl<'a> JsHeap<'a> {
    pub fn create_jwk(&self, members: &jwk::Members<'_>) -> Result<'a, JsLocal<'a>> {
        let object = self.create_object_with_room_for(members.len().max(DEFAULT_INLINE_CAPACITY));
        for (name, value) in members {
            let value = match value {
                MemberValue::Text(text) => {
                    match (JwkKtyOrCrv::SPELLINGS.iter())
                        .find(|(_, spellings)| spellings[0] == *text)
                    {
                        Some((known, _)) => known.to_js_string(self).as_value(),
                        None => self.create_latin1_string(text.as_bytes()).as_value(),
                    }
                }
                MemberValue::Ext => JsLocal::boolean(true),
                MemberValue::KeyOps(usages) => create_usages(self, *usages)?.as_value(),
                MemberValue::Bytes(_) | MemberValue::BorrowedBytes(_) => {
                    let bytes = value.as_bytes().unwrap_or_default();
                    let len = url_safe_encode_len(bytes);
                    (self.try_create_latin1_string_with(len, |out| {
                        simdutf::base64::encode(bytes, out, Alphabet::UrlSafe);
                    })?)
                    .as_value()
                }
            };
            let name = JwkMemberName::from(*name).to_js_string(self);
            object.upcast().put_under_atom(self, name, value)?;
        }
        Ok(object.as_seen().as_value())
    }
}

/// The arguments of a method of `SubtleCrypto`, from left to right.
pub(super) struct ArgumentReader<'a> {
    method: &'static str,
    args: &'a [JsLocal<'a>],
    index: usize,
}

impl<'a> ArgumentReader<'a> {
    pub(super) fn new(
        heap: &JsHeap<'a>,
        method: &'static str,
        args: &'a [JsLocal<'a>],
        required: usize,
    ) -> Result<'a, Self> {
        if args.len() >= required {
            return Ok(Self {
                method,
                args,
                index: 0,
            });
        }
        let message = EncodedSlice::latin1(b"Not enough arguments");
        Err(heap.coded_type_error(ErrorCode::MISSING_ARGS, [message]))
    }

    pub(super) fn has_next(&self) -> bool {
        self.index < self.args.len()
    }

    pub(super) fn next(&mut self) -> ValueToConvert<'a, 'static> {
        let index = self.index;
        self.index += 1;
        ValueToConvert {
            value: (self.args.get(index).copied()).unwrap_or(JsLocal::UNDEFINED),
            source: ValueSource::Method(self.method),
            context: MessageContext::Argument(index),
        }
    }
}

/// <https://w3c.github.io/webcrypto/#algorithm-normalization>
struct AlgorithmDictionary<'a> {
    value: ValueToConvert<'a, 'static>,
    identifier: Option<Algorithm>,
    dictionary_type: DictionaryType,
}

impl<'a> AlgorithmDictionary<'a> {
    fn optional_member(
        &self,
        cx: &mut JsScope<'a>,
        key: &'static str,
    ) -> Result<'a, Option<ValueToConvert<'a, '_>>> {
        self.value.get_member(cx, key)
    }

    /// The name of the dictionary in the IDL of the C++.
    fn webidl_name(&self) -> &'static str {
        match self.dictionary_type {
            DictionaryType::Algorithm => "CryptoAlgorithmParameters",
            DictionaryType::EcKeyGenParams | DictionaryType::EcKeyImportParams => "EcKeyParams",
            DictionaryType::EcdhKeyDeriveParams if self.identifier == Some(Algorithm::X25519) => {
                "X25519Params"
            }
            DictionaryType::AesKeyGenParams | DictionaryType::AesDerivedKeyParams => "AesKeyParams",
            DictionaryType::AesCbcParams | DictionaryType::AesCfbParams => "AesCbcCfbParams",
            DictionaryType::AeadParams if self.identifier == Some(Algorithm::AesGcm) => {
                "AesGcmParams"
            }
            DictionaryType::HmacKeyGenParams | DictionaryType::HmacImportParams => "HmacKeyParams",
            other => other.name(),
        }
    }

    fn required_member(
        &self,
        cx: &mut JsScope<'a>,
        key: &'static str,
    ) -> Result<'a, ValueToConvert<'a, '_>> {
        (self.value.get_member(cx, key)?).ok_or_else(|| {
            let member = match key {
                "public" => "publicKey",
                key => key,
            };
            let member_type = match key {
                "hash" => "(object or DOMString)",
                "iv" | "counter" | "info" | "salt" => "(ArrayBufferView or ArrayBuffer)",
                "length" if matches!(self.dictionary_type, DictionaryType::AesCtrParams) => "octet",
                "length" => "unsigned short",
                "modulusLength" | "saltLength" | "iterations" => "unsigned long",
                "publicExponent" => "Uint8Array",
                "public" => "CryptoKey",
                _ => "DOMString",
            };
            missing_member(&cx.heap, self.webidl_name(), member, member_type)
        })
    }

    fn required_buffer_source(
        &self,
        cx: &mut JsScope<'a>,
        key: &'static str,
    ) -> Result<'a, JsLocal<'a, BufferSource>> {
        self.required_member(cx, key)?.to_buffer_source(&cx.heap)
    }

    fn optional_buffer_source(
        &self,
        cx: &mut JsScope<'a>,
        key: &'static str,
    ) -> Result<'a, Option<JsLocal<'a, BufferSource>>> {
        (self
            .optional_member(cx, key)?
            .map(|it| it.to_buffer_source(&cx.heap)))
        .transpose()
    }

    fn required_hash(&self, cx: &mut JsScope<'a>) -> Result<'a, AlgorithmIdentifier<'a>> {
        self.required_member(cx, "hash")?
            .to_algorithm_identifier(cx)
    }

    /// All members are read before a hash is normalized. That can run script, so buffers are copied last.
    fn to_params(&self, cx: &mut JsScope<'a>) -> Result<'a, Params> {
        let copy_or_empty = |heap: &JsHeap<'a>, buffer: Option<JsLocal<'a, BufferSource>>| {
            buffer.map_or_else(
                || Ok(SensitiveBytes::default()),
                |buffer| copy_bytes(heap, buffer),
            )
        };
        if !matches!(self.dictionary_type, DictionaryType::Algorithm)
            && self.value.value.to_js().is_object()
        {
            self.required_member(cx, "name")?.to_dom_string(cx)?;
        }
        Ok(match self.dictionary_type {
            DictionaryType::Algorithm => Params::None,
            DictionaryType::RsaHashedKeyGenParams => {
                let modulus_length = self
                    .required_member(cx, "modulusLength")?
                    .to_unsigned_long(cx)?;
                let exponent =
                    (self.required_member(cx, "publicExponent")?).to_uint8_array(&cx.heap)?;
                Params::RsaHashedKeyGen {
                    hash: self.required_hash(cx)?.normalize_hash(cx)?,
                    modulus_length,
                    public_exponent: copy_bytes(&cx.heap, exponent)?,
                }
            }
            DictionaryType::RsaHashedImportParams => Params::RsaHashedImport {
                hash: self.required_hash(cx)?.normalize_hash(cx)?,
            },
            DictionaryType::EcdsaParams => Params::Ecdsa {
                hash: self.required_hash(cx)?.normalize_hash(cx)?,
            },
            DictionaryType::RsaPssParams => Params::RsaPss {
                salt_length: self
                    .required_member(cx, "saltLength")?
                    .to_unsigned_long(cx)?,
            },
            DictionaryType::RsaOaepParams => {
                let label = self.optional_buffer_source(cx, "label")?;
                Params::RsaOaep {
                    label: copy_or_empty(&cx.heap, label)?,
                }
            }
            DictionaryType::EcKeyGenParams | DictionaryType::EcKeyImportParams => {
                let name = self.required_member(cx, "namedCurve")?.to_dom_string(cx)?;
                Params::EcKey {
                    named_curve: NamedCurve::from_name(name.view(&cx.heap)?.to_encoded_slice()),
                }
            }
            DictionaryType::EcdhKeyDeriveParams => {
                let public = self
                    .required_member(cx, "public")?
                    .to_crypto_key(&cx.heap)?;
                Params::EcdhKeyDerive {
                    public: webcrypto::CryptoKey::clone(&public),
                }
            }
            DictionaryType::AesKeyGenParams | DictionaryType::AesDerivedKeyParams => {
                Params::AesKey {
                    length: self.required_member(cx, "length")?.to_unsigned_short(cx)?,
                }
            }
            DictionaryType::AesCtrParams => {
                let counter = self.required_buffer_source(cx, "counter")?;
                Params::AesCtr {
                    length: self.required_member(cx, "length")?.to_octet(cx)?,
                    counter: copy_bytes(&cx.heap, counter)?,
                }
            }
            DictionaryType::AesCbcParams | DictionaryType::AesCfbParams => {
                let iv = self.required_buffer_source(cx, "iv")?;
                Params::AesCbcOrCfb {
                    iv: copy_bytes(&cx.heap, iv)?,
                }
            }
            DictionaryType::AeadParams => {
                let additional_data = self.optional_buffer_source(cx, "additionalData")?;
                let iv = self.required_buffer_source(cx, "iv")?;
                let tag_length = self.optional_member(cx, "tagLength")?;
                Params::Aead {
                    tag_length: tag_length.map(|it| it.to_octet(cx)).transpose()?,
                    additional_data: copy_or_empty(&cx.heap, additional_data)?,
                    iv: copy_bytes(&cx.heap, iv)?,
                }
            }
            DictionaryType::HmacKeyGenParams | DictionaryType::HmacImportParams => {
                let hash = self.required_hash(cx)?;
                let length = self.optional_member(cx, "length")?;
                let length = length.map(|it| it.to_unsigned_long(cx)).transpose()?;
                let hash = hash.normalize_hash(cx)?;
                match self.dictionary_type {
                    DictionaryType::HmacKeyGenParams => Params::HmacKeyGen { hash, length },
                    _ => Params::HmacImport { hash, length },
                }
            }
            DictionaryType::HkdfParams => {
                let hash = self.required_hash(cx)?;
                let (info, salt) = (
                    self.required_buffer_source(cx, "info")?,
                    self.required_buffer_source(cx, "salt")?,
                );
                Params::Hkdf {
                    hash: hash.normalize_hash(cx)?,
                    info: copy_bytes(&cx.heap, info)?,
                    salt: copy_bytes(&cx.heap, salt)?,
                }
            }
            DictionaryType::Pbkdf2Params => {
                let hash = self.required_hash(cx)?;
                let iterations = self
                    .required_member(cx, "iterations")?
                    .to_unsigned_long(cx)?;
                let salt = self.required_buffer_source(cx, "salt")?;
                Params::Pbkdf2 {
                    hash: hash.normalize_hash(cx)?,
                    iterations,
                    salt: copy_bytes(&cx.heap, salt)?,
                }
            }
            DictionaryType::ContextParams => {
                let context = self.optional_buffer_source(cx, "context")?;
                Params::Context {
                    context: copy_or_empty(&cx.heap, context)?,
                }
            }
        })
    }
}

impl<'a> AlgorithmIdentifier<'a> {
    fn to_dictionary(
        self,
        identifier: Option<Algorithm>,
        dictionary_type: DictionaryType,
    ) -> AlgorithmDictionary<'a> {
        let value = ValueToConvert {
            value: match self {
                Self::Object(object) => object.as_value(),
                Self::Name(_) => JsLocal::UNDEFINED,
            },
            source: ValueSource::AlgorithmNormalization,
            context: MessageContext::PassedAlgorithm,
        };
        AlgorithmDictionary {
            value,
            identifier,
            dictionary_type,
        }
    }

    fn name(self, cx: &mut JsScope<'a>) -> Result<'a, JsLocal<'a, JSString>> {
        match self {
            Self::Name(name) => Ok(name),
            Self::Object(_) => {
                let dictionary = self.to_dictionary(None, DictionaryType::Algorithm);
                dictionary.required_member(cx, "name")?.to_dom_string(cx)
            }
        }
    }

    /// The inner `Err` is not a JavaScript error yet.
    fn normalize_hash_deferring_error(
        self,
        cx: &mut JsScope<'a>,
    ) -> Result<'a, webcrypto::Result<HashAlgorithm>> {
        self.name(cx)?
            .with_first_characters(&cx.heap, HashAlgorithm::from_name)
    }

    pub(super) fn normalize_hash(self, cx: &mut JsScope<'a>) -> Result<'a, HashAlgorithm> {
        self.normalize_hash_deferring_error(cx)?
            .map_err(|error| webcrypto_error(cx, error))
    }

    /// `None` where [`normalize_hash`](Self::normalize_hash) throws.
    pub(super) fn normalize_hash_or_none(
        self,
        cx: &mut JsScope<'a>,
    ) -> Result<'a, Option<HashAlgorithm>> {
        let hash = self.normalize_hash_deferring_error(cx);
        Ok(ok_unless_terminated(cx, hash)?.and_then(|it| it.ok()))
    }

    /// The inner `Err` is not a JavaScript error yet.
    pub(super) fn normalize_deferring_error(
        self,
        cx: &mut JsScope<'a>,
        operation: Operation,
    ) -> Result<'a, webcrypto::Result<NormalizedAlgorithm>> {
        let name = self.name(cx)?;
        match name
            .with_first_characters(&cx.heap, |name| Algorithm::find_registered(name, operation))?
        {
            Ok((identifier, dictionary_type)) => {
                let dictionary = self.to_dictionary(Some(identifier), dictionary_type);
                let params = dictionary.to_params(cx)?;
                Ok(Ok(NormalizedAlgorithm { identifier, params }))
            }
            Err(error) => Ok(Err(error)),
        }
    }

    pub(super) fn normalize(
        self,
        cx: &mut JsScope<'a>,
        operation: Operation,
    ) -> Result<'a, NormalizedAlgorithm> {
        self.normalize_deferring_error(cx, operation)?
            .map_err(|error| webcrypto_error(cx, error))
    }

    /// `None` where [`normalize`](Self::normalize) throws.
    pub(super) fn normalize_or_none(
        self,
        cx: &mut JsScope<'a>,
        operation: Operation,
    ) -> Result<'a, Option<NormalizedAlgorithm>> {
        let normalized = self.normalize_deferring_error(cx, operation);
        Ok(ok_unless_terminated(cx, normalized)?.and_then(|it| it.ok()))
    }
}
