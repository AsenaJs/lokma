//! The certificate object of `node:tls`, which `fetch`, `WebSocket` and SQL hand out too.

use bun_boringssl::certificate::{self, KeyFields};
use bun_boringssl_sys::{ERR_clear_error, EVP_sha1, EVP_sha256, EVP_sha512, X509, X509_NAME};
use bun_core::{EncodedSlice, String as BunString};
use bun_jsc::{
    ArrayBuffer, EncodedSliceJsc as _, ErrorCode, JSGlobalObject, JSValue, JsError, JsResult,
    bun_string_jsc,
};

/// The object of `getPeerCertificate()`. Its property names and their order are Node's.
pub(crate) fn to_js(cert: &X509, global: &JSGlobalObject) -> JsResult<JSValue> {
    to_js_with_raw(cert, global, None)
}

/// [`to_js`] with a `raw` that exists already, so the certificate is not encoded again.
pub(crate) fn to_js_with_raw(
    cert: &X509,
    global: &JSGlobalObject,
    raw: Option<JSValue>,
) -> JsResult<JSValue> {
    let object = JSValue::create_empty_object(global, 0);
    object.put(global, "subject", name_object(global, cert.subject_name())?);
    object.put(global, "issuer", name_object(global, cert.issuer_name())?);
    let alt_names = match certificate::subject_alt_name(cert) {
        Some(text) => string(global, &text)?,
        None => JSValue::UNDEFINED,
    };
    object.put(global, "subjectaltname", alt_names);
    object.put(global, "infoAccess", info_access_object(global, cert)?);
    put_key_fields(global, object, cert)?;

    for (name, time) in [
        ("valid_from", cert.not_before()),
        ("valid_to", cert.not_after()),
    ] {
        let text = certificate::time_text(time).ok_or_else(|| failed(global))?;
        object.put(global, name, undefined_if_empty(global, &text)?);
    }
    for (name, md) in [
        ("fingerprint", EVP_sha1()),
        ("fingerprint256", EVP_sha256()),
        ("fingerprint512", EVP_sha512()),
    ] {
        let text = certificate::fingerprint(cert, md).ok_or_else(|| failed(global))?;
        object.put(global, name, string(global, &text)?);
    }

    let usage = match certificate::extended_key_usage(cert) {
        Some(usage) => strings(global, &usage)?,
        None => JSValue::UNDEFINED,
    };
    object.put(global, "ext_key_usage", usage);
    let serial = certificate::serial_number(cert).ok_or_else(|| failed(global))?;
    object.put(global, "serialNumber", undefined_if_empty(global, &serial)?);
    let raw = match raw {
        Some(raw) => raw,
        None => {
            let der = cert.to_der().ok_or_else(|| failed(global))?;
            ArrayBuffer::create_buffer(global, &der)?
        }
    };
    object.put(global, "raw", raw);
    object.put(global, "ca", JSValue::from(certificate::is_authority(cert)));
    ERR_clear_error();
    Ok(object)
}

/// [`to_js`] for `bun_sql_jsc`: the empty value when it threw.
#[unsafe(no_mangle)]
pub(crate) extern "C" fn Bun__X509__toJSLegacyEncoding(
    cert: &X509,
    global: &JSGlobalObject,
) -> JSValue {
    bun_jsc::to_js_host_call(global, || to_js(cert, global))
}

fn failed(global: &JSGlobalObject) -> JsError {
    global
        .err(
            ErrorCode::CRYPTO_OPERATION_FAILED,
            format_args!("Crypto operation failed"),
        )
        .throw()
}

fn string(global: &JSGlobalObject, utf8: &[u8]) -> JsResult<JSValue> {
    bun_string_jsc::create_utf8_for_js(global, utf8)
}

fn undefined_if_empty(global: &JSGlobalObject, utf8: &[u8]) -> JsResult<JSValue> {
    if utf8.is_empty() {
        Ok(JSValue::UNDEFINED)
    } else {
        string(global, utf8)
    }
}

fn strings(global: &JSGlobalObject, values: &[Vec<u8>]) -> JsResult<JSValue> {
    let array = JSValue::create_empty_array(global, values.len())?;
    for (index, value) in (0..).zip(values) {
        array.put_index(global, index, string(global, value)?)?;
    }
    Ok(array)
}

/// A subject or an issuer: an object without prototype, with an array for a repeated attribute.
fn name_object(global: &JSGlobalObject, name: &X509_NAME) -> JsResult<JSValue> {
    let object = JSValue::create_empty_object_with_null_prototype(global);
    for (key, values) in certificate::name_attributes(name) {
        let value = match values.as_slice() {
            [value] => string(global, value)?,
            values => strings(global, values)?,
        };
        object.put_may_be_index(global, &BunString::clone_utf8(&key), value)?;
    }
    Ok(object)
}

fn info_access_object(global: &JSGlobalObject, cert: &X509) -> JsResult<JSValue> {
    let Some(text) = certificate::info_access(cert) else {
        return Ok(JSValue::UNDEFINED);
    };
    let object = JSValue::create_empty_object_with_null_prototype(global);
    let entries = certificate::info_access_entries(&text);
    for (key, values) in certificate::group_by_key(entries) {
        let array = JSValue::create_empty_array(global, values.len())?;
        for (index, value) in (0..).zip(values) {
            let value = if value.first() == Some(&b'"') {
                EncodedSlice::utf8(value).to_json_object(global)?
            } else {
                string(global, value)?
            };
            array.put_index(global, index, value)?;
        }
        object.put_may_be_index(global, &BunString::clone_utf8(key), array)?;
    }
    Ok(object)
}

fn put_key_fields(global: &JSGlobalObject, object: JSValue, cert: &X509) -> JsResult<()> {
    match certificate::key_fields(cert) {
        Some(KeyFields::Rsa {
            modulus,
            exponent,
            bits,
            public_key,
        }) => {
            if let Some(modulus) = modulus {
                object.put(global, "modulus", string(global, &modulus)?);
            }
            let exponent = match exponent {
                Some(exponent) => string(global, &exponent)?,
                None => JSValue::NULL,
            };
            object.put(global, "exponent", exponent);
            object.put(global, "bits", JSValue::js_number(f64::from(bits)));
            if let Some(der) = public_key.filter(|der| !der.is_empty()) {
                object.put(global, "pubkey", ArrayBuffer::create_buffer(global, &der)?);
            }
        }
        Some(KeyFields::Ec {
            bits,
            public_key,
            asn1_curve,
            nist_curve,
        }) => {
            if let Some(bits) = bits {
                object.put(global, "bits", JSValue::js_number(f64::from(bits)));
            }
            if let Some(point) = public_key {
                object.put(
                    global,
                    "pubkey",
                    ArrayBuffer::create_buffer(global, &point)?,
                );
            }
            for (name, curve) in [("asn1Curve", asn1_curve), ("nistCurve", nist_curve)] {
                if let Some(curve) = curve {
                    object.put(global, name, string(global, curve)?);
                }
            }
        }
        None => {}
    }
    Ok(())
}
