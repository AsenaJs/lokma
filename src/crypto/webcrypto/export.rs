//! `exportKey()`

use bun_boringssl_sys::{
    ClearErrorOnReturn, EVP_PKEY, OpensslBytes, OwnedEvpPkey, PointConversionForm,
};
use bun_core::SensitiveBytes;

use super::error::{INVALID_FOR_KEY, ensure};
use super::json_web_key::export_jwk;
use super::{CryptoKey, Error, ErrorKind, KeyClass, KeyFormat, Result};
use crate::jwk::Members;
use crate::key::{self, KeyObjectData, KeyType};

pub enum ExportedKey<'k> {
    Bytes(SensitiveBytes),
    Jwk(Members<'k>),
}

/// The public key is uncompressed.
pub fn to_pkcs8_der_with_public_key(key: &EVP_PKEY) -> Option<OpensslBytes> {
    let Some(ec_key) = key.ec_key() else {
        return key.marshal_pkcs8();
    };
    let mut copy = ec_key.try_clone()?;
    copy.include_uncompressed_public_key();
    OwnedEvpPkey::from_ec_key(copy)?.marshal_pkcs8()
}

fn unable_to_export(key: &CryptoKey, format: KeyFormat) -> Error {
    let (name, key_type, format) = (key.algorithm.name(), key.key_type().name(), format.name());
    ErrorKind::NotSupportedError.with_message(format!(
        "Unable to export {name} {key_type} key using {format} format"
    ))
}

/// `raw-public` is another name of `raw` for a public EC or OKP key. Only ML-DSA and ML-KEM know it besides, and
/// `raw-seed`.
fn alias_format(format: KeyFormat, key: &CryptoKey) -> Result<KeyFormat> {
    match (format, key.algorithm.key_class()) {
        (KeyFormat::RawPublic | KeyFormat::RawSeed, KeyClass::Akp(_)) => Ok(format),
        (KeyFormat::RawPublic, KeyClass::Ec | KeyClass::Okp(_))
            if key.key_type() == KeyType::Public =>
        {
            Ok(KeyFormat::Raw)
        }
        (KeyFormat::RawPublic | KeyFormat::RawSeed, _) => Err(unable_to_export(key, format)),
        _ => Ok(format),
    }
}

/// A zero-modulus RSA key imports from JWK, but cannot be exported.
pub fn export_key(format: KeyFormat, key: &CryptoKey) -> Result<ExportedKey<'_>> {
    let class = key.algorithm.key_class();
    if matches!(class, KeyClass::Kdf) {
        return Err(ErrorKind::NotSupportedError.with_message("The operation is not supported."));
    }
    ensure(
        key.is_extractable,
        ErrorKind::InvalidAccessError,
        "key is not extractable",
    )?;
    let format = alias_format(format, key)?;
    if (key.handle.as_asymmetric()).is_some_and(|it| it.rsa().is_some() && it.size() == 0) {
        return Err(Error::operation_failed());
    }
    let _clear = ClearErrorOnReturn::new();
    let copy = |bytes: &[u8]| SensitiveBytes::try_copy(bytes).ok();
    let bytes = match (format, class, &key.handle) {
        (KeyFormat::Jwk, ..) => {
            return export_jwk(key)
                .map(ExportedKey::Jwk)
                .ok_or_else(Error::operation_failed);
        }
        (KeyFormat::RawSecret, KeyClass::Akp(_), _)
        | (KeyFormat::Raw, KeyClass::Akp(_), _)
        | (KeyFormat::Spki, KeyClass::Akp(_), KeyObjectData::Private(_))
        | (KeyFormat::Pkcs8 | KeyFormat::RawSeed, KeyClass::Akp(_), KeyObjectData::Public(_))
        | (KeyFormat::RawPublic, KeyClass::Akp(_), KeyObjectData::Private(_)) => {
            return Err(unable_to_export(key, format));
        }
        (KeyFormat::RawSecret, _, KeyObjectData::Secret(secret))
        | (KeyFormat::Raw, KeyClass::Aes | KeyClass::Hmac, KeyObjectData::Secret(secret)) => {
            copy(secret)
        }
        (KeyFormat::Spki, _, KeyObjectData::Public(_) | KeyObjectData::Private(_)) => {
            (key.require_public(INVALID_FOR_KEY)?.marshal_spki()).and_then(|it| copy(&it))
        }
        (KeyFormat::Pkcs8, _, KeyObjectData::Public(_) | KeyObjectData::Private(_)) => {
            to_pkcs8_der_with_public_key(key.require_private(INVALID_FOR_KEY)?)
                .and_then(|it| copy(&it))
        }
        (KeyFormat::Raw, KeyClass::Ec | KeyClass::Okp(_), _)
        | (KeyFormat::RawPublic, KeyClass::Akp(_), _) => {
            let raw = key::export_raw_public(
                key.require_public(INVALID_FOR_KEY)?,
                PointConversionForm::Uncompressed,
            );
            raw.ok().map(Into::into)
        }
        (KeyFormat::RawSeed, KeyClass::Akp(_), _) => {
            key.require_private(INVALID_FOR_KEY)?.private_seed()
        }
        _ => return Err(Error::not_supported()),
    };
    (bytes.map(ExportedKey::Bytes)).ok_or_else(Error::operation_failed)
}
