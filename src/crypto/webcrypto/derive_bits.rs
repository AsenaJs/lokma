//! `deriveBits()` and `deriveKey()`

use bun_boringssl_sys::{ClearErrorOnReturn, X25519_SHARED_KEY_LEN, hkdf, pbkdf2_hmac_buf};
use bun_core::SensitiveBytes;

use super::error::{INVALID_FOR_KEY, NAMED_CURVE_MISMATCH, ensure};
use super::{Algorithm, CryptoKey, Error, ErrorKind, NormalizedAlgorithm, Params, Result};
use crate::ec::NamedCurve;
use crate::key::KeyObjectData;

fn require_kdf_length(length: Option<u32>) -> Result<u32> {
    let length =
        length.ok_or_else(|| ErrorKind::OperationError.with_message("length cannot be null"))?;
    ensure(
        length % 8 == 0,
        ErrorKind::OperationError,
        "length must be a multiple of 8",
    )?;
    Ok(length)
}

fn check_kdf_derive_bits(params: &Params, length: Option<u32>) -> Result<()> {
    match *params {
        Params::Hkdf { .. } => require_kdf_length(length).map(drop),
        Params::Pbkdf2 { iterations, .. } => {
            require_kdf_length(length)?;
            if iterations == 0 {
                return Err(Error::operation_failed());
            }
            Ok(())
        }
        _ => Ok(()),
    }
}

/// What `SubtleCrypto.supports()` says, for parameters that nobody has validated.
pub fn can_derive_bits(normalized: &NormalizedAlgorithm, length: Option<u32>) -> bool {
    match &normalized.params {
        Params::Hkdf { .. } | Params::Pbkdf2 { .. } => {
            length.is_some_and(|length| length != 0 && length % 8 == 0)
        }
        Params::EcdhKeyDerive { public } => {
            let max_length = match (normalized.identifier, public.named_curve()) {
                (Algorithm::X25519, _) => X25519_SHARED_KEY_LEN as u32 * 8,
                (_, None) => return false,
                (_, Some(NamedCurve::P256)) => 256,
                (_, Some(NamedCurve::P384)) => 384,
                (_, Some(NamedCurve::P521)) => 528,
            };
            length.is_none_or(|length| length <= max_length)
        }
        _ => true,
    }
}

fn truncate_to_bit_length(mut secret: SensitiveBytes, bits: u32) -> Result<SensitiveBytes> {
    let len = bits.div_ceil(8) as usize;
    ensure(
        len <= secret.len(),
        ErrorKind::OperationError,
        "derived bit length is too small",
    )?;
    secret.truncate(len);
    if bits % 8 != 0
        && let Some(last) = secret.last_mut()
    {
        *last &= 0xff << (8 - bits % 8);
    }
    Ok(secret)
}

/// `new` does the cheap checks. The rest can run on another thread.
pub struct DeriveBitsOperation {
    base_key: KeyObjectData,
    params: Params,
    length: Option<u32>,
}

impl DeriveBitsOperation {
    /// After [`CryptoKey::check_as_base_key`].
    pub fn new(
        normalized: NormalizedAlgorithm,
        base_key: &CryptoKey,
        length: Option<u32>,
    ) -> Result<Self> {
        check_kdf_derive_bits(&normalized.params, length)?;
        if let Params::EcdhKeyDerive { .. } = normalized.params {
            base_key.require_private(INVALID_FOR_KEY)?;
        }
        normalized.validate()?;
        if let Params::EcdhKeyDerive { public } = &normalized.params {
            ensure(
                public.named_curve() == base_key.named_curve(),
                ErrorKind::InvalidAccessError,
                NAMED_CURVE_MISMATCH,
            )?;
        }
        Ok(Self {
            base_key: base_key.handle.clone(),
            params: normalized.params,
            length,
        })
    }

    pub fn run(&self) -> Result<SensitiveBytes> {
        let _clear = ClearErrorOnReturn::new();
        let derived = match (&self.base_key, &self.params, self.length) {
            (KeyObjectData::Private(private), Params::EcdhKeyDerive { public }, length) => {
                let secret = (public.handle.as_asymmetric()).and_then(|it| private.derive(it));
                match (secret, length) {
                    (Some(secret), Some(bits)) => Some(truncate_to_bit_length(secret, bits)?),
                    (secret, _) => secret,
                }
            }
            (KeyObjectData::Secret(key), Params::Hkdf { hash, info, salt }, Some(bits)) => {
                SensitiveBytes::try_new_with(bits as usize / 8, |out| {
                    hkdf(hash.md(), key, salt, info, out)
                })
            }
            (
                KeyObjectData::Secret(key),
                Params::Pbkdf2 {
                    hash,
                    iterations,
                    salt,
                },
                Some(bits),
            ) => SensitiveBytes::try_new_with(bits as usize / 8, |out| {
                pbkdf2_hmac_buf(key, salt, *iterations, hash.md(), out)
            }),
            _ => None,
        };
        derived.ok_or_else(Error::operation_failed)
    }
}
