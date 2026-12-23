//! `importKey()`, `toCryptoKey()` and structured clone.

use bun_boringssl_sys::{
    Asn1Value, CHACHA20_POLY1305_KEY_LENGTH, ClearErrorOnReturn, EC_KEY, ERR_clear_error, EVP_PKEY,
    MarkPopErrorOnReturn, NID_X9_62_id_ecPublicKey, OwnedAsn1Sequence, OwnedEvpPkey,
    RsaPrivateComponents,
};
use bun_core::{RacyBytes, SensitiveBytes};

use super::algorithm::KeyOrigin;
use super::error::{INVALID_KEY_DATA, INVALID_KEY_TYPE, NAMED_CURVE_MISMATCH, ensure};
use super::{
    Algorithm, CryptoKey, Error, ErrorKind, HashAlgorithm, JsonWebKey, KeyClass, KeyFormat,
    KeyUsages, NormalizedAlgorithm, Params, Result,
};
use crate::ec::{self, NamedCurve};
use crate::jwk;
use crate::key::{AsymmetricKeyType, KeyObjectData, KeyType, OKP_PRIVATE_KEY_LENGTH};

#[derive(Clone, Copy)]
pub enum KeyData<'a> {
    /// In any format but [`KeyFormat::Jwk`].
    Bytes(KeyFormat, RacyBytes<'a>),
    Jwk(&'a JsonWebKey),
    KeyObject(&'a KeyObjectData),
}

/// The checks of the C++, in its order. `EVP_parse_public_key` knows neither `id-ecDH` (RFC 5480, 2.1.2), which ECDH
/// takes, nor the curves that BoringSSL lacks, which are a mismatch here.
fn import_ec_spki(der: &[u8], algorithm: Algorithm, curve: NamedCurve) -> Result<OwnedEvpPkey> {
    use Asn1Value::{BitString, Object, Sequence};
    const ID_EC_DH: &[u8] = b"\x2b\x81\x04\x01\x0c";
    let _pop = MarkPopErrorOnReturn::new();
    let other_type = || match OwnedEvpPkey::parse_spki(&mut &*der) {
        Some(_) => ErrorKind::DataError.with_message(INVALID_KEY_TYPE),
        None => Error::invalid_key_data(),
    };
    let mut rest = der;
    let info = (OwnedAsn1Sequence::parse(&mut rest).filter(|_| rest.is_empty()))
        .ok_or_else(Error::invalid_key_data)?;
    let Some([Sequence(mut identifier), point]) = info.to_array() else {
        return Err(Error::invalid_key_data());
    };
    let identifier =
        OwnedAsn1Sequence::parse(&mut identifier).ok_or_else(Error::invalid_key_data)?;
    let Some([oid, parameters]) = identifier.to_array() else {
        return Err(other_type());
    };
    let Object(oid) = oid else {
        return Err(Error::invalid_key_data());
    };
    let is_supported = oid.nid() == Some(NID_X9_62_id_ecPublicKey)
        || (oid.as_bytes() == ID_EC_DH && algorithm == Algorithm::Ecdh);
    if !is_supported {
        return Err(other_type());
    }
    let Object(parameters) = parameters else {
        return Err(Error::invalid_key_data());
    };
    ensure(
        parameters.nid() == Some(curve.nid()),
        ErrorKind::DataError,
        NAMED_CURVE_MISMATCH,
    )?;
    let BitString(point) = point else {
        return Err(Error::invalid_key_data());
    };
    ec::import_raw_public(curve.nid(), point).ok_or_else(Error::invalid_key_data)
}

/// As in WebKit, what follows an RSA key is ignored.
fn import_der_key(
    mut der: &[u8],
    class: KeyClass,
    parse: fn(&mut &[u8]) -> Option<OwnedEvpPkey>,
) -> Option<OwnedEvpPkey> {
    parse(&mut der).filter(|_| matches!(class, KeyClass::Rsa) || der.is_empty())
}

/// As in WebKit, malformed attributes make an RSA or EC key invalid.
fn parse_pkcs8(der: &[u8], class: KeyClass) -> Option<OwnedEvpPkey> {
    let parse = match class {
        KeyClass::Rsa | KeyClass::Ec => OwnedEvpPkey::parse_pkcs8_checking_attributes,
        _ => OwnedEvpPkey::parse_pkcs8,
    };
    import_der_key(der, class, parse)
}

/// https://github.com/nodejs/node/blob/4ff6e3fafbbba8684f61be8f51d4a9445f9d321b/lib/internal/crypto/ml_dsa.js#L107-L120
/// https://github.com/nodejs/node/blob/4ff6e3fafbbba8684f61be8f51d4a9445f9d321b/lib/internal/crypto/ml_kem.js#L107-L120
fn reject_pkcs8_without_seed(algorithm: Algorithm, der: &[u8]) -> Result<()> {
    let (scheme, priv_only_len) = match algorithm {
        Algorithm::MlDsa44 => ("ML-DSA", 2588),
        Algorithm::MlDsa65 => ("ML-DSA", 4060),
        Algorithm::MlDsa87 => ("ML-DSA", 4924),
        Algorithm::MlKem768 => ("ML-KEM", 2428),
        Algorithm::MlKem1024 => ("ML-KEM", 3196),
        _ => return Ok(()),
    };
    if der.len() != priv_only_len {
        return Ok(());
    }
    Err(ErrorKind::NotSupportedError.with_message(format!(
        "Importing an {scheme} PKCS#8 key without a seed is not supported"
    )))
}

fn check_asymmetric_key_type(key: &EVP_PKEY, class: KeyClass) -> Result<()> {
    let expected = match class {
        KeyClass::Okp(it) | KeyClass::Akp(it) => Some(it),
        KeyClass::Ec => Some(AsymmetricKeyType::Ec),
        KeyClass::Rsa => Some(AsymmetricKeyType::Rsa),
        KeyClass::Aes | KeyClass::Hmac | KeyClass::ChaCha20Poly1305 | KeyClass::Kdf => None,
    };
    ensure(
        expected.is_some_and(|it| it.id() == key.id()),
        ErrorKind::DataError,
        INVALID_KEY_TYPE,
    )
}

fn check_ec_key(key: &EVP_PKEY, curve: NamedCurve) -> Result<()> {
    ensure(
        key.ec_key().is_some_and(EC_KEY::check_key),
        ErrorKind::DataError,
        INVALID_KEY_DATA,
    )?;
    ensure(
        NamedCurve::from_pkey(key) == Some(curve),
        ErrorKind::DataError,
        NAMED_CURVE_MISMATCH,
    )
}

/// `raw-secret` and `raw-public` are other names of `raw` for the older algorithms with public keys and for the KDFs.
/// Only ML-DSA and ML-KEM know `raw-public` besides, and `raw-seed`.
fn alias_format(algorithm: Algorithm, format: KeyFormat) -> Result<KeyFormat> {
    let class = algorithm.key_class();
    let is_aliased = matches!(
        class,
        KeyClass::Rsa | KeyClass::Ec | KeyClass::Okp(_) | KeyClass::Kdf
    );
    match (format, class) {
        (KeyFormat::RawSecret | KeyFormat::RawPublic, _) if is_aliased => Ok(KeyFormat::Raw),
        (KeyFormat::RawPublic | KeyFormat::RawSeed, KeyClass::Akp(_)) => Ok(format),
        (KeyFormat::RawPublic | KeyFormat::RawSeed, _) => Err(unable_to_import(algorithm, format)),
        _ => Ok(format),
    }
}

fn unable_to_import(algorithm: Algorithm, format: KeyFormat) -> Error {
    let (name, format) = (algorithm.name(), format.name());
    ErrorKind::NotSupportedError
        .with_message(format!("Unable to import {name} using {format} format"))
}

fn import_asymmetric_bytes(
    format: KeyFormat,
    bytes: &[u8],
    normalized: &NormalizedAlgorithm,
) -> Result<KeyObjectData> {
    let (algorithm, class) = (normalized.identifier, normalized.identifier.key_class());
    let invalid = || match class {
        KeyClass::Akp(_) => Error::invalid_akp_key_data(),
        _ => Error::invalid_key_data(),
    };
    let curve = match normalized.params {
        Params::EcKey { named_curve } => named_curve,
        _ => None,
    };
    if matches!(class, KeyClass::Ec) && curve.is_none() {
        return Err(Error::invalid_key_data());
    }
    ERR_clear_error();
    Ok(match (format, class) {
        (KeyFormat::Pkcs8, _) => {
            reject_pkcs8_without_seed(algorithm, bytes)?;
            let key = parse_pkcs8(bytes, class).ok_or_else(invalid)?;
            check_asymmetric_key_type(&key, class)?;
            if let Some(curve) = curve {
                check_ec_key(&key, curve)?;
            }
            KeyObjectData::Private(key)
        }
        (KeyFormat::Spki, _) => {
            if let Some(curve) = curve {
                return import_ec_spki(bytes, algorithm, curve).map(KeyObjectData::Public);
            }
            let key = import_der_key(bytes, class, OwnedEvpPkey::parse_spki).ok_or_else(invalid)?;
            check_asymmetric_key_type(&key, class)?;
            KeyObjectData::Public(key)
        }
        (KeyFormat::RawSeed, KeyClass::Akp(it)) => {
            KeyObjectData::Private(it.import_raw_private_or_seed(bytes).ok_or_else(invalid)?)
        }
        (_, KeyClass::Okp(it) | KeyClass::Akp(it)) => {
            KeyObjectData::Public(it.import_raw_public(bytes).ok_or_else(invalid)?)
        }
        (_, KeyClass::Ec) => KeyObjectData::Public(
            (curve.and_then(|it| ec::import_raw_public(it.nid(), bytes))).ok_or_else(invalid)?,
        ),
        _ => return Err(unable_to_import(algorithm, format)),
    })
}

/// The members of an AKP key are looked at before the usages.
fn import_asymmetric(
    data: KeyData<'_>,
    normalized: &NormalizedAlgorithm,
    is_extractable: bool,
    usages: KeyUsages,
) -> Result<KeyObjectData> {
    let (algorithm, class) = (normalized.identifier, normalized.identifier.key_class());
    let key_type = match (data, class) {
        (KeyData::KeyObject(key), _) => key.key_type(),
        (KeyData::Jwk(jwk), KeyClass::Akp(_)) => {
            jwk.validate_akp(algorithm, is_extractable, usages)?;
            jwk.key_type(class)
        }
        (KeyData::Jwk(jwk), _) => jwk.key_type(class),
        (KeyData::Bytes(KeyFormat::Spki, _), _)
        | (KeyData::Bytes(KeyFormat::Raw, _), KeyClass::Ec | KeyClass::Okp(_))
        | (KeyData::Bytes(KeyFormat::RawPublic, _), KeyClass::Akp(_)) => KeyType::Public,
        (KeyData::Bytes(KeyFormat::Pkcs8, _), _)
        | (KeyData::Bytes(KeyFormat::RawSeed, _), KeyClass::Akp(_)) => KeyType::Private,
        (KeyData::Bytes(format, _), _) => return Err(unable_to_import(algorithm, format)),
    };
    algorithm.verify_acceptable_key_use(
        KeyOrigin::Imported,
        usages,
        algorithm.allowed_usages().for_key_type(key_type),
    )?;
    match (data, class) {
        (KeyData::Bytes(format, bytes), _) => {
            import_asymmetric_bytes(format, &SensitiveBytes::try_copy(bytes)?, normalized)
        }
        (KeyData::Jwk(jwk), KeyClass::Akp(it)) => {
            ERR_clear_error();
            jwk.to_akp_key(it)
        }
        (KeyData::Jwk(jwk), _) => jwk.to_asymmetric_key(normalized, is_extractable, usages),
        (KeyData::KeyObject(KeyObjectData::Private(pkey)), _) => {
            check_asymmetric_key_type(pkey, class)?;
            Ok(KeyObjectData::Private(pkey.clone()))
        }
        (KeyData::KeyObject(KeyObjectData::Public(pkey)), _) => {
            check_asymmetric_key_type(pkey, class)?;
            (pkey.copy_public())
                .map(KeyObjectData::Public)
                .ok_or_else(Error::operation_failed)
        }
        (KeyData::KeyObject(KeyObjectData::Secret(_)), _) => {
            Err(Error::unrecognized_algorithm_name())
        }
    }
}

fn is_valid_key_length(class: KeyClass, len: usize) -> bool {
    match class {
        KeyClass::Aes => matches!(len, 16 | 24 | 32),
        KeyClass::ChaCha20Poly1305 => len == CHACHA20_POLY1305_KEY_LENGTH,
        KeyClass::Hmac => len != 0,
        _ => true,
    }
}

fn check_secret_length(len: usize, normalized: &NormalizedAlgorithm) -> Result<()> {
    let class = normalized.identifier.key_class();
    if !is_valid_key_length(class, len) {
        return Err(match class {
            KeyClass::Aes => Error::invalid_data(),
            KeyClass::Hmac => ErrorKind::DataError.with_message("Zero-length key is not supported"),
            _ => ErrorKind::DataError.with_message("Invalid key length"),
        });
    }
    match normalized.params {
        Params::HmacImport {
            length: Some(length),
            ..
        } => ensure(
            length as usize / 8 == len,
            ErrorKind::DataError,
            "Invalid key length",
        ),
        _ => Ok(()),
    }
}

fn import_secret(
    data: KeyData<'_>,
    normalized: &NormalizedAlgorithm,
    is_extractable: bool,
    usages: KeyUsages,
) -> Result<KeyObjectData> {
    let (algorithm, class) = (normalized.identifier, normalized.identifier.key_class());
    let is_kdf = matches!(class, KeyClass::Kdf);
    if is_kdf && matches!(data, KeyData::Jwk(_)) {
        return Err(Error::not_supported());
    }
    if let KeyData::Bytes(format, _) = data
        && is_kdf
        && format != KeyFormat::Raw
    {
        return Err(Error::not_supported());
    }
    algorithm.verify_acceptable_key_use(
        KeyOrigin::Imported,
        usages,
        algorithm.allowed_usages().private_or_secret,
    )?;
    if is_kdf && is_extractable {
        let name = algorithm.name();
        return Err(ErrorKind::SyntaxError.with_message(format!("{name} keys are not extractable")));
    }
    if matches!(class, KeyClass::Hmac) {
        normalized.validate()?;
    }
    match (data, class) {
        (KeyData::KeyObject(key @ KeyObjectData::Secret(secret)), _) => {
            if matches!(class, KeyClass::Aes) && !is_valid_key_length(class, secret.len()) {
                return Err(ErrorKind::DataError.with_message("Provided data is inadequate."));
            }
            check_secret_length(secret.len(), normalized)?;
            Ok(key.clone())
        }
        (KeyData::Bytes(KeyFormat::Raw, _), KeyClass::ChaCha20Poly1305) => {
            Err(Error::not_supported())
        }
        (KeyData::Bytes(KeyFormat::Raw | KeyFormat::RawSecret, bytes), _) => {
            check_secret_length(bytes.len(), normalized)?;
            Ok(KeyObjectData::new_secret(SensitiveBytes::try_copy(bytes)?))
        }
        (KeyData::Jwk(jwk), KeyClass::Aes) => jwk
            .to_aes_secret(algorithm, is_extractable, usages)
            .map(KeyObjectData::new_secret),
        (KeyData::Jwk(jwk), _) => {
            jwk.validate_secret(algorithm, is_extractable, usages)?;
            jwk.check_alg(algorithm.jwk_alg(normalized.hash(), None))?;
            let secret = jwk.to_secret_bytes()?;
            if matches!(class, KeyClass::Hmac) {
                check_secret_length(secret.as_ref().map_or(0, |it| it.len()), normalized)?;
            }
            let secret = secret.ok_or_else(Error::invalid_key_data)?;
            check_secret_length(secret.len(), normalized)?;
            Ok(KeyObjectData::new_secret(secret))
        }
        _ => Err(Error::not_supported()),
    }
}

/// An asymmetric `KeyObject` of an algorithm that is older than ML-DSA goes through its DER, as in the C++.
pub fn import_key(
    mut data: KeyData<'_>,
    normalized: &NormalizedAlgorithm,
    is_extractable: bool,
    usages: KeyUsages,
) -> Result<CryptoKey> {
    let _clear = ClearErrorOnReturn::new();
    let algorithm = normalized.identifier;
    match &mut data {
        KeyData::Bytes(format, _) => *format = alias_format(algorithm, *format)?,
        KeyData::KeyObject(key)
            if algorithm.is_asymmetric() != key.as_asymmetric().is_some()
                || algorithm == Algorithm::AesCfb =>
        {
            return Err(Error::unrecognized_algorithm_name());
        }
        KeyData::KeyObject(key)
            if matches!(
                algorithm.key_class(),
                KeyClass::Rsa | KeyClass::Ec | KeyClass::Okp(_)
            ) && key.asymmetric_key_type() == Some(AsymmetricKeyType::Dh) =>
        {
            const MESSAGE: &str = "The operation failed for an operation-specific reason.";
            return Err(ErrorKind::OperationError.with_message(MESSAGE));
        }
        KeyData::KeyObject(key) if !matches!(algorithm.key_class(), KeyClass::Akp(_)) => {
            let encoded = match key {
                KeyObjectData::Public(key) => Some((KeyFormat::Spki, key.marshal_spki())),
                KeyObjectData::Private(key) => Some((KeyFormat::Pkcs8, key.marshal_pkcs8())),
                KeyObjectData::Secret(_) => None,
            };
            if let Some((format, der)) = encoded {
                let der = der.ok_or_else(Error::operation_failed)?;
                let data = KeyData::Bytes(format, (&*der).into());
                return import_key(data, normalized, is_extractable, usages);
            }
        }
        KeyData::Jwk(_) | KeyData::KeyObject(_) => {}
    }
    let key = if algorithm.is_asymmetric() {
        import_asymmetric(data, normalized, is_extractable, usages)?
    } else {
        import_secret(data, normalized, is_extractable, usages)?
    };
    if usages.is_empty() && key.key_type() != KeyType::Public {
        let key_type = key.key_type().name();
        return Err(ErrorKind::SyntaxError.with_message(format!(
            "Usages cannot be empty when importing a {key_type} key."
        )));
    }
    Ok(CryptoKey {
        algorithm,
        hash: normalized.hash(),
        is_extractable,
        usages,
        handle: key,
    })
}

/// The arguments of `importKey()` except `keyData`.
pub struct ImportKeyOperation {
    pub format: KeyFormat,
    pub algorithm: NormalizedAlgorithm,
    pub is_extractable: bool,
    pub usages: KeyUsages,
}

impl ImportKeyOperation {
    fn import(&self, data: KeyData<'_>) -> Result<CryptoKey> {
        import_key(data, &self.algorithm, self.is_extractable, self.usages)
    }

    /// What `unwrapKey()` looks at before it unwraps.
    pub fn check_format(&self) -> Result<()> {
        alias_format(self.algorithm.identifier, self.format).map(drop)
    }

    pub fn import_jwk(&self, jwk: &JsonWebKey) -> Result<CryptoKey> {
        self.import(KeyData::Jwk(jwk))
    }

    pub fn import_bytes(&self, bytes: RacyBytes<'_>) -> Result<CryptoKey> {
        self.import(KeyData::Bytes(self.format, bytes))
    }
}

pub enum StructuredCloneKey<'a> {
    Secret(&'a [u8]),
    Rsa {
        n: &'a [u8],
        e: &'a [u8],
        private: Option<RsaPrivateComponents<&'a [u8]>>,
    },
    /// A point.
    EcPublic(NamedCurve, &'a [u8]),
    /// PKCS #8
    EcPrivate(NamedCurve, &'a [u8]),
    OkpOrAkpPublic(&'a [u8]),
    /// For Ed25519, the public key may follow.
    OkpPrivate(&'a [u8]),
    /// PKCS #8
    AkpPrivate(&'a [u8]),
}

pub fn import_structured_clone_key(
    algorithm: Algorithm,
    hash: Option<HashAlgorithm>,
    is_extractable: bool,
    usages: KeyUsages,
    serialized: StructuredCloneKey<'_>,
) -> Option<CryptoKey> {
    let _clear = ClearErrorOnReturn::new();
    let class = algorithm.key_class();
    let key = match (serialized, class) {
        (StructuredCloneKey::Secret(bytes), _) if !algorithm.is_asymmetric() => {
            let bytes = Some(bytes).filter(|it| is_valid_key_length(class, it.len()))?;
            KeyObjectData::new_secret(SensitiveBytes::try_copy(bytes).ok()?)
        }
        (StructuredCloneKey::Rsa { n, e, private }, KeyClass::Rsa) => {
            let components =
                (private.iter()).flat_map(|it| [it.d, it.p, it.q, it.dp, it.dq, it.qi]);
            if components.chain([n, e]).any(<[u8]>::is_empty) {
                return None;
            }
            jwk::import_rsa(n, e, private)?
        }
        (StructuredCloneKey::EcPublic(curve, point), KeyClass::Ec) => {
            KeyObjectData::Public(ec::import_raw_public(curve.nid(), point)?)
        }
        (StructuredCloneKey::EcPrivate(curve, der), KeyClass::Ec) => {
            let key = parse_pkcs8(der, class)?;
            let is_valid = NamedCurve::from_pkey(&key) == Some(curve) && key.ec_key()?.check_key();
            KeyObjectData::Private(is_valid.then_some(key)?)
        }
        (StructuredCloneKey::OkpOrAkpPublic(raw), KeyClass::Okp(it) | KeyClass::Akp(it)) => {
            KeyObjectData::Public(it.import_raw_public(raw)?)
        }
        (StructuredCloneKey::OkpPrivate(raw), KeyClass::Okp(it)) => {
            match raw.split_at_checked(OKP_PRIVATE_KEY_LENGTH)? {
                (private, []) => KeyObjectData::Private(it.import_raw_private_or_seed(private)?),
                (seed, public) if algorithm == Algorithm::Ed25519 => {
                    jwk::import_okp_or_akp(it, public, Some(seed))?
                }
                _ => return None,
            }
        }
        (StructuredCloneKey::AkpPrivate(der), KeyClass::Akp(it)) => {
            let key = parse_pkcs8(der, class)?;
            KeyObjectData::Private((key.id() == it.id()).then_some(key)?)
        }
        _ => return None,
    };
    Some(CryptoKey {
        algorithm,
        hash,
        is_extractable,
        usages,
        handle: key,
    })
}
