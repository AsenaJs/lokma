//! `X509Certificate`

#![forbid(unsafe_code)]

use core::net::IpAddr;

use bun_alloc::AllocError;
use bun_boringssl::{certificate, check_x509_host, host_check};
use bun_boringssl_sys::{
    ASN1_TIME, CheckMatch, ClearErrorOnReturn, EVP_MD, EVP_sha1, EVP_sha256, EVP_sha512,
    OBJ_nid2ln, OwnedEvpPkey, OwnedX509, X509, X509_NAME,
};
use bun_core::EncodedSlice;
use bun_core::time::MS_PER_S;
use bun_crypto::key::KeyObjectData;
use bun_crypto::{CryptoErrorStore, x509};
use bun_jsc::ErrorCode;
use bun_jsc::bindgen::{Error, JsHeap, JsLocal, JsPayload as _, JsScope, JsWrapper, Result};
use bun_jsc::js_object::Identifier;

use super::byte_source::StringOrBufferSource;
use super::key_object::KeyObject;
use super::util::{
    EXPECTED_STRING_OR_ARRAY_BUFFER_VIEW, Text, find_one_of, operation_failed, take_crypto_error,
};
use crate::api::bun_x509;
use crate::generated_bindgen::x509_certificate::js_X509Certificate;

pub(crate) struct X509Certificate {
    x509: OwnedX509,
    /// Cached: computing it encodes the certificate.
    estimated_size: usize,
}

type Object<'a> = JsWrapper<'a, X509Certificate>;

#[cold]
fn default_operation_failed<'a>(heap: &JsHeap<'a>) -> Error<'a> {
    operation_failed(heap, "Operation failed")
}

#[cold]
fn invalid_name<'a>(heap: &JsHeap<'a>) -> Error<'a> {
    heap.error_with_code(ErrorCode::INVALID_ARG_VALUE, format_args!("Invalid name"))
}

fn create_required_ascii_string<'a>(
    heap: &JsHeap<'a>,
    text: Option<&[u8]>,
) -> Result<'a, Text<'a>> {
    heap.try_create_latin1_string(text.ok_or_else(|| default_operation_failed(heap))?)
}

fn create_optional_utf8_string<'a>(
    heap: &JsHeap<'a>,
    text: Option<&[u8]>,
) -> Result<'a, Option<Text<'a>>> {
    text.map(|it| heap.create_utf8_string(it)).transpose()
}

/// `None` for a name without attributes.
fn create_multiline_name<'a>(heap: &JsHeap<'a>, name: &X509_NAME) -> Result<'a, Option<Text<'a>>> {
    let text = x509::print_name_multiline(name);
    create_optional_utf8_string(heap, text.as_deref().filter(|it| !it.is_empty()))
}

fn create_time_string<'a>(heap: &JsHeap<'a>, time: &ASN1_TIME) -> Result<'a, Text<'a>> {
    create_required_ascii_string(heap, certificate::time_text(time).as_deref())
}

fn time_ms(time: &ASN1_TIME) -> f64 {
    (time.to_posix()).map_or(f64::NAN, |seconds| seconds as f64 * MS_PER_S as f64)
}

fn handle_match_result<'a, T>(heap: &JsHeap<'a>, result: CheckMatch<T>) -> Result<'a, Option<T>> {
    match result {
        CheckMatch::Match(found) => Ok(Some(found)),
        CheckMatch::NoMatch => Ok(None),
        CheckMatch::InvalidName => Err(invalid_name(heap)),
        CheckMatch::OperationFailed => Err(default_operation_failed(heap)),
    }
}

/// https://github.com/nodejs/node/blob/v26.12.1/lib/internal/crypto/x509.js#L59-L86
fn parse_check_flags<'a>(cx: &mut JsScope<'a>, options: JsLocal<'a>) -> Result<'a, u32> {
    const SUBJECT_FLAGS: [(&str, u32); 3] = [
        ("default", 0),
        ("always", host_check::ALWAYS_CHECK_SUBJECT),
        ("never", host_check::NEVER_CHECK_SUBJECT),
    ];
    /// The option, its default, and the flag that the other value sets.
    const BOOLEAN_FLAGS: [(&str, bool, u32); 4] = [
        ("wildcards", true, host_check::NO_WILDCARDS),
        ("partialWildcards", true, host_check::NO_PARTIAL_WILDCARDS),
        (
            "multiLabelWildcards",
            false,
            host_check::MULTI_LABEL_WILDCARDS,
        ),
        (
            "singleLabelSubdomains",
            false,
            host_check::SINGLE_LABEL_SUBDOMAINS,
        ),
    ];
    let Some(options) = cx.validate_optional_object(options, &"options")? else {
        return Ok(0);
    };
    let mut get_own = |name: &str| -> Result<'a, _> {
        let name = Identifier::new(&cx.heap, EncodedSlice::latin1(name.as_bytes()));
        let value = options.get_if_own_enumerable(cx, &name)?;
        cx.heap.release(name)?;
        Ok(value.unwrap_or(JsLocal::UNDEFINED))
    };
    let subject = get_own("subject")?;
    let mut values = [JsLocal::UNDEFINED; BOOLEAN_FLAGS.len()];
    for (value, (name, ..)) in values.iter_mut().zip(BOOLEAN_FLAGS) {
        *value = get_own(name)?;
    }
    if !subject.is_undefined() {
        cx.validate_string(subject, &"options.subject")?;
    }
    let mut flags = 0;
    for (value, (name, default, flag)) in values.into_iter().zip(BOOLEAN_FLAGS) {
        if !value.is_undefined()
            && cx.validate_boolean(value, &format_args!("options.{name}"))? != default
        {
            flags |= flag;
        }
    }
    match find_one_of(&cx.heap, subject, &SUBJECT_FLAGS)? {
        Some(flag) => Ok(flags | flag),
        None if subject.is_undefined() => Ok(flags),
        None => Err(cx.invalid_arg_value(&"options.subject", subject)),
    }
}

impl X509Certificate {
    fn new(x509: OwnedX509) -> Self {
        Self {
            estimated_size: x509.der_len(),
            x509,
        }
    }

    pub(crate) fn create<'a>(heap: &JsHeap<'a>, x509: OwnedX509) -> Object<'a> {
        Self::new(x509).into_js(heap.default_realm())
    }

    pub(crate) fn x509(&self) -> &X509 {
        &self.x509
    }

    pub(crate) fn estimated_size(&self) -> usize {
        self.estimated_size
    }

    pub(crate) fn constructor<'a>(cx: &mut JsScope<'a>, buffer: JsLocal<'a>) -> Result<'a, Self> {
        let Some(input) = StringOrBufferSource::from_js(&cx.heap, buffer, None)? else {
            return Err(cx.invalid_arg_type(
                &"buffer",
                EXPECTED_STRING_OR_ARRAY_BUFFER_VIEW,
                buffer,
            ));
        };
        let parsed = x509::parse(
            input
                .to_utf8_within_max_string_length(&cx.heap)?
                .as_racy_bytes(),
        );
        match parsed {
            Ok(x509) => Ok(Self::new(x509)),
            Err(errors) => Err(cx.crypto_error(&errors, &CryptoErrorStore::empty_queue_message())),
        }
    }

    pub(crate) fn get_ca(&self) -> bool {
        certificate::is_authority(&self.x509)
    }

    pub(crate) fn check_email<'a>(
        &self,
        cx: &mut JsScope<'a>,
        email: Text<'a>,
        options: JsLocal<'a>,
    ) -> Result<'a, Option<Text<'a>>> {
        let flags = parse_check_flags(cx, options)?;
        let heap = &cx.heap;
        let _clear = ClearErrorOnReturn::new();
        let view = email.view(heap)?;
        let utf8 = view.to_encoded_slice().try_to_utf8()?;
        let result = self.x509.check_email(&utf8, flags);
        Ok(handle_match_result(heap, result)?.map(|()| email))
    }

    pub(crate) fn check_host<'a>(
        &self,
        cx: &mut JsScope<'a>,
        name: Text<'a>,
        options: JsLocal<'a>,
    ) -> Result<'a, Option<Text<'a>>> {
        let flags = parse_check_flags(cx, options)?;
        if name.is_empty() {
            return Ok(None);
        }
        let heap = &cx.heap;
        let _clear = ClearErrorOnReturn::new();
        let view = name.view(heap)?;
        let utf8 = view.to_encoded_slice().try_to_utf8()?;
        let result = check_x509_host(&self.x509, &utf8, flags);
        create_optional_utf8_string(heap, handle_match_result(heap, result)?.as_deref())
    }

    pub(crate) fn check_ip<'a>(
        &self,
        cx: &mut JsScope<'a>,
        ip: Text<'a>,
        options: JsLocal<'a>,
    ) -> Result<'a, Option<Text<'a>>> {
        parse_check_flags(cx, options)?;
        let heap = &cx.heap;
        let _clear = ClearErrorOnReturn::new();
        let result = match ip.with_first_characters(heap, bun_core::ip_address::parse_strict)? {
            Some(IpAddr::V4(address)) => self.x509.check_ip(&address.octets()),
            Some(IpAddr::V6(address)) => self.x509.check_ip(&address.octets()),
            None => return Err(invalid_name(heap)),
        };
        Ok(handle_match_result(heap, result)?.map(|()| ip))
    }

    pub(crate) fn check_issued(&self, other_cert: &Self) -> bool {
        let _clear = ClearErrorOnReturn::new();
        self.x509.is_issued_by(&other_cert.x509)
    }

    pub(crate) fn check_private_key<'a>(
        &self,
        cx: &mut JsScope<'a>,
        pkey: JsWrapper<'a, KeyObject>,
    ) -> Result<'a, bool> {
        let _clear = ClearErrorOnReturn::new();
        match pkey.payload_guard().data() {
            KeyObjectData::Private(key) => Ok(self.x509.check_private_key(key)),
            _ => Err(cx.invalid_arg_value(&"pkey", pkey.as_value().as_value())),
        }
    }

    pub(crate) fn verify<'a>(
        &self,
        cx: &mut JsScope<'a>,
        pkey: JsWrapper<'a, KeyObject>,
    ) -> Result<'a, bool> {
        let _clear = ClearErrorOnReturn::new();
        match pkey.payload_guard().data() {
            KeyObjectData::Public(key) => Ok(self.x509.verify(key)),
            _ => Err(cx.invalid_arg_value(&"pkey", pkey.as_value().as_value())),
        }
    }

    fn create_fingerprint<'a>(&self, heap: &JsHeap<'a>, md: &EVP_MD) -> Result<'a, Text<'a>> {
        create_required_ascii_string(heap, certificate::fingerprint(&self.x509, md).as_deref())
    }

    pub(crate) fn get_fingerprint<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Text<'a>> {
        self.create_fingerprint(heap, EVP_sha1())
    }

    pub(crate) fn get_fingerprint256<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Text<'a>> {
        self.create_fingerprint(heap, EVP_sha256())
    }

    pub(crate) fn get_fingerprint512<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Text<'a>> {
        self.create_fingerprint(heap, EVP_sha512())
    }

    pub(crate) fn get_info_access<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Option<Text<'a>>> {
        create_optional_utf8_string(heap, certificate::info_access(&self.x509).as_deref())
    }

    pub(crate) fn get_issuer<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Option<Text<'a>>> {
        create_multiline_name(heap, self.x509.issuer_name())
    }

    pub(crate) fn get_subject<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Option<Text<'a>>> {
        create_multiline_name(heap, self.x509.subject_name())
    }

    /// `node:tls` defines the property on the certificates of a peer.
    pub(crate) fn get_issuer_certificate<'a>(&self, _: &JsHeap<'a>) -> JsLocal<'a> {
        JsLocal::UNDEFINED
    }

    pub(crate) fn get_key_usage<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, JsLocal<'a>> {
        let Some(usages) = certificate::extended_key_usage(&self.x509) else {
            return Ok(JsLocal::UNDEFINED);
        };
        let array = heap.create_array(&usages, |heap, usage| {
            Ok(heap.try_create_latin1_string(usage)?.as_value())
        });
        array.map(JsLocal::as_value)
    }

    pub(crate) fn get_public_key<'a>(&self, cx: &mut JsScope<'a>) -> Result<'a, JsLocal<'a>> {
        let _clear = ClearErrorOnReturn::new();
        let key = self.x509.public_key().map(OwnedEvpPkey::retain);
        let key = key.ok_or_else(|| take_crypto_error(cx))?;
        let key = KeyObject::create(&cx.heap, KeyObjectData::Public(key));
        Ok(key.as_value().as_value())
    }

    /// The `Buffer` that every read of `raw` answers, made by the first one.
    fn cached_raw<'a>(
        &self,
        this: JsWrapper<'a, Self>,
        heap: &JsHeap<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        if let Some(raw) = js_X509Certificate::raw(this, heap) {
            return Ok(raw);
        }
        let der = self.x509.to_der().ok_or(AllocError)?;
        let raw = heap.create_buffer(&der)?.as_value();
        js_X509Certificate::set_raw(this, heap, raw);
        Ok(raw)
    }

    /// `undefined` once the buffer has been detached, as for an empty one.
    pub(crate) fn get_raw<'a>(
        &self,
        this: JsWrapper<'a, Self>,
        heap: &JsHeap<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let raw = self.cached_raw(this, heap)?;
        let is_detached = (raw.as_buffer_source()).is_some_and(|it| it.is_detached());
        Ok(if is_detached { JsLocal::UNDEFINED } else { raw })
    }

    pub(crate) fn get_serial_number<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Text<'a>> {
        create_required_ascii_string(heap, certificate::serial_number(&self.x509).as_deref())
    }

    pub(crate) fn get_signature_algorithm<'a>(&self, heap: &JsHeap<'a>) -> Option<Text<'a>> {
        let name = OBJ_nid2ln(self.x509.signature_algorithm().nid()?)?;
        Some(heap.create_latin1_string(name.to_cstr().to_bytes()))
    }

    pub(crate) fn get_signature_algorithm_oid<'a>(
        &self,
        heap: &JsHeap<'a>,
    ) -> Result<'a, Option<Text<'a>>> {
        create_optional_utf8_string(heap, x509::signature_algorithm_oid(&self.x509).as_deref())
    }

    pub(crate) fn get_subject_alt_name<'a>(
        &self,
        heap: &JsHeap<'a>,
    ) -> Result<'a, Option<Text<'a>>> {
        create_optional_utf8_string(heap, certificate::subject_alt_name(&self.x509).as_deref())
    }

    pub(crate) fn to_pem<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Text<'a>> {
        heap.try_create_latin1_string(&self.x509.to_pem().ok_or(AllocError)?)
    }

    /// Its `raw` is the cached `raw` of the certificate.
    pub(crate) fn to_legacy_object<'a>(
        &self,
        this: JsWrapper<'a, Self>,
        cx: &mut JsScope<'a>,
    ) -> Result<'a, JsLocal<'a>> {
        let raw = self.cached_raw(this, &cx.heap)?;
        let object = bun_x509::to_js_with_raw(&self.x509, cx.global(), Some(raw.to_js()))?;
        Ok(JsLocal::new(&cx.heap, object))
    }

    pub(crate) fn get_valid_from<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Text<'a>> {
        create_time_string(heap, self.x509.not_before())
    }

    pub(crate) fn get_valid_from_date(&self) -> f64 {
        time_ms(self.x509.not_before())
    }

    pub(crate) fn get_valid_to<'a>(&self, heap: &JsHeap<'a>) -> Result<'a, Text<'a>> {
        create_time_string(heap, self.x509.not_after())
    }

    pub(crate) fn get_valid_to_date(&self) -> f64 {
        time_ms(self.x509.not_after())
    }
}
