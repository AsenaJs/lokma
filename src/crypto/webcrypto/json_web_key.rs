//! What the Web Crypto API adds to JSON Web Keys.

use bun_alloc::AllocError;
use bun_base64::Alphabet;
use bun_boringssl_sys::{RsaPrivateComponents, constant_time_eq};
use bun_core::{SensitiveBytes, String, WTFString, WTFStringImplExt as _};
use bun_sort::SortByNumber as _;
use hashbrown::HashTable;
use hashbrown::hash_table::Entry;

use super::error::{INVALID_KEY_DATA, ensure};
use super::{
    Algorithm, CryptoKey, Error, ErrorKind, KeyClass, KeyUsage, KeyUsages, NormalizedAlgorithm,
    Params, Result,
};
use crate::base64;
use crate::ec::NamedCurve;
use crate::jwk::{self, MemberName, MemberValue, Members};
use crate::key::{AsymmetricKeyType, KeyObjectData, KeyType, OKP_PRIVATE_KEY_LENGTH};

pub struct JsonWebKey {
    pub alg: Option<String>,
    pub crv: Option<String>,
    pub d: Option<String>,
    pub dp: Option<String>,
    pub dq: Option<String>,
    pub e: Option<String>,
    pub ext: Option<bool>,
    pub k: Option<String>,
    pub key_ops: Option<KeyOps>,
    pub kty: Option<String>,
    pub n: Option<String>,
    pub has_oth: bool,
    pub p: Option<String>,
    pub r#priv: Option<String>,
    pub r#pub: Option<String>,
    pub q: Option<String>,
    pub qi: Option<String>,
    pub r#use: Option<String>,
    pub x: Option<String>,
    pub y: Option<String>,
}

#[derive(Default)]
pub struct KeyOps {
    pub(super) known: KeyUsages,
    pub(super) unknown: Vec<WTFString>,
    pub(super) has_found_duplicate: bool,
}

impl KeyOps {
    /// A run of equal names, like the holes of a sparse array, is caught without storing it.
    /// Grows more often than by doubling, so that this tends to run out of memory before JavaScriptCore,
    /// which aborts.
    pub fn add(&mut self, name: WTFString) -> Result<(), AllocError> {
        if self.has_found_duplicate {
            return Ok(());
        }
        if let Some(usage) = KeyUsage::from_name(name.to_encoded_slice()) {
            self.has_found_duplicate = !self.known.insert(usage);
            return Ok(());
        }
        self.has_found_duplicate = (self.unknown.last()).is_some_and(|it| it.eq_code_units(&name));
        let len = self.unknown.len();
        if len == self.unknown.capacity() {
            (self.unknown.try_reserve_exact(len / 2 + 4)).map_err(|_| AllocError)?;
        }
        self.unknown.push(name);
        Ok(())
    }

    /// `WTFString::hash` has 24 bits, and hashbrown takes its tag from the top bits of 64.
    fn has_duplicate(&self) -> Result<bool, AllocError> {
        let hash = |it: &&WTFString| u64::from(it.hash()).wrapping_mul(0x9e37_79b9_7f4a_7c15);
        if self.has_found_duplicate {
            return Ok(true);
        }
        let mut seen = HashTable::new();
        for name in &self.unknown {
            seen.try_reserve(1, hash).map_err(|_| AllocError)?;
            match seen.entry(hash(&name), |it| it.eq_code_units(name), hash) {
                Entry::Occupied(_) => return Ok(true),
                Entry::Vacant(entry) => entry.insert(name),
            };
        }
        Ok(false)
    }
}

fn member_equals(member: Option<&String>, expected: &str) -> bool {
    member.is_some_and(|it| it.eq_ascii(expected.as_bytes()))
}

fn decode_member_url(member: Option<&String>) -> Option<SensitiveBytes> {
    base64::decode_url(member?.to_encoded_slice()).ok()?
}

fn decode_member_lenient(member: Option<&String>) -> Option<SensitiveBytes> {
    base64::decode_lenient(member?.to_encoded_slice(), Alphabet::UrlSafe).ok()
}

/// `None` if it is present but invalid.
fn decode_optional_member(
    member: Option<&String>,
    decode: fn(Option<&String>) -> Option<SensitiveBytes>,
) -> Option<Option<SensitiveBytes>> {
    match member {
        Some(_) => decode(member).map(Some),
        None => Some(None),
    }
}

impl JsonWebKey {
    pub(super) fn key_type(&self, class: KeyClass) -> KeyType {
        let private_member = match class {
            KeyClass::Akp(_) => &self.r#priv,
            _ => &self.d,
        };
        match private_member {
            Some(_) => KeyType::Private,
            None => KeyType::Public,
        }
    }

    fn check_use(&self, algorithm: Algorithm, usages: KeyUsages) -> Result<()> {
        let expected = if algorithm
            .allowed_usages()
            .private_or_secret
            .contains(KeyUsage::Sign)
        {
            "sig"
        } else {
            "enc"
        };
        ensure(
            usages.is_empty()
                || self.r#use.is_none()
                || member_equals(self.r#use.as_ref(), expected),
            ErrorKind::DataError,
            "Invalid JWK \"use\" Parameter",
        )
    }

    fn check_kty(&self, expected: &str) -> Result<()> {
        ensure(self.kty.is_some(), ErrorKind::DataError, INVALID_KEY_DATA)?;
        ensure(
            member_equals(self.kty.as_ref(), expected),
            ErrorKind::DataError,
            "Invalid JWK \"kty\" Parameter",
        )
    }

    fn check_key_ops(&self, usages: KeyUsages) -> Result<()> {
        let Some(key_ops) = &self.key_ops else {
            return Ok(());
        };
        ensure(
            !key_ops.has_duplicate()?,
            ErrorKind::DataError,
            "Duplicate key operation",
        )?;
        ensure(
            key_ops.known.is_superset(usages),
            ErrorKind::DataError,
            "Key operations and usage mismatch",
        )
    }

    fn check_ext(&self, is_extractable: bool) -> Result<()> {
        ensure(
            !is_extractable || self.ext != Some(false),
            ErrorKind::DataError,
            "JWK \"ext\" Parameter and extractable mismatch",
        )
    }

    /// For the algorithms that say which of `kty`, `key_ops` and `ext` is wrong. The others do not.
    fn check_members(
        &self,
        kty: &str,
        required: &[&Option<String>],
        algorithm: Algorithm,
        is_extractable: bool,
        usages: KeyUsages,
    ) -> Result<()> {
        self.check_kty(kty)?;
        ensure(
            required.iter().all(|it| it.is_some()),
            ErrorKind::DataError,
            INVALID_KEY_DATA,
        )?;
        self.check_use(algorithm, usages)?;
        self.check_key_ops(usages)?;
        self.check_ext(is_extractable)
    }

    /// HMAC and ChaCha20-Poly1305.
    pub(super) fn validate_secret(
        &self,
        algorithm: Algorithm,
        is_extractable: bool,
        usages: KeyUsages,
    ) -> Result<()> {
        self.check_members("oct", &[&self.k], algorithm, is_extractable, usages)
    }

    /// ML-DSA and ML-KEM, before the usages are compared with the algorithm.
    pub(super) fn validate_akp(
        &self,
        algorithm: Algorithm,
        is_extractable: bool,
        usages: KeyUsages,
    ) -> Result<()> {
        let required = [&self.alg, &self.r#pub];
        self.check_members("AKP", &required, algorithm, is_extractable, usages)?;
        ensure(
            member_equals(self.alg.as_ref(), algorithm.name()),
            ErrorKind::DataError,
            "JWK \"alg\" Parameter and algorithm name mismatch",
        )
    }

    pub(super) fn check_alg(&self, expected: Option<&str>) -> Result<()> {
        ensure(
            self.alg.is_none() || expected.is_some_and(|it| member_equals(self.alg.as_ref(), it)),
            ErrorKind::DataError,
            "JWK \"alg\" does not match the requested algorithm",
        )
    }

    /// `None` if it is not base64url.
    pub(super) fn to_secret_bytes(&self) -> Result<Option<SensitiveBytes>> {
        let k = self.k.as_ref().ok_or_else(Error::invalid_key_data)?;
        Ok(base64::decode_url(k.to_encoded_slice())?)
    }

    /// Whether `kty`, `key_ops` and `ext` allow the key.
    fn allows(&self, kty: &str, is_extractable: bool, usages: KeyUsages) -> Result<bool> {
        let key_ops = match &self.key_ops {
            Some(it) => !it.has_duplicate()? && it.known.is_superset(usages),
            None => true,
        };
        Ok(member_equals(self.kty.as_ref(), kty)
            && key_ops
            && self.check_ext(is_extractable).is_ok())
    }

    /// Whatever is wrong with an AES key, the error is the same.
    pub(super) fn to_aes_secret(
        &self,
        algorithm: Algorithm,
        is_extractable: bool,
        usages: KeyUsages,
    ) -> Result<SensitiveBytes> {
        let secret = self
            .to_secret_bytes()
            .ok()
            .flatten()
            .ok_or_else(Error::invalid_data)?;
        let is_valid = matches!(secret.len(), 16 | 24 | 32)
            && self
                .check_alg(algorithm.jwk_alg(None, Some(secret.len())))
                .is_ok()
            && self.check_use(algorithm, usages).is_ok()
            && self.allows("oct", is_extractable, usages)?;
        if !is_valid {
            return Err(Error::invalid_data());
        }
        Ok(secret)
    }

    fn to_rsa_key(&self) -> Option<KeyObjectData> {
        let (n, e) = (
            decode_member_url(self.n.as_ref())?,
            decode_member_url(self.e.as_ref())?,
        );
        let n = n.strip_prefix(&[0]).unwrap_or(&n);
        if n.is_empty() || e.is_empty() || self.has_oth {
            return None;
        }
        if self.d.is_none() {
            return jwk::import_rsa(n, &e, None);
        }
        let component = |member| decode_member_url(member).filter(|it| !it.is_empty());
        let (d, p, q) = (
            component(self.d.as_ref())?,
            component(self.p.as_ref())?,
            component(self.q.as_ref())?,
        );
        let (dp, dq, qi) = (
            component(self.dp.as_ref())?,
            component(self.dq.as_ref())?,
            component(self.qi.as_ref())?,
        );
        let components = RsaPrivateComponents {
            d: &*d,
            p: &p,
            q: &q,
            dp: &dp,
            dq: &dq,
            qi: &qi,
        };
        jwk::import_rsa(n, &e, Some(components))
    }

    fn require(&self, kty: &str, is_extractable: bool, usages: KeyUsages) -> Result<()> {
        ensure(
            self.allows(kty, is_extractable, usages)?,
            ErrorKind::DataError,
            INVALID_KEY_DATA,
        )
    }

    /// Other libraries append the public key to the seed.
    fn to_okp_key(&self, algorithm: Algorithm, kind: AsymmetricKeyType) -> Option<KeyObjectData> {
        self.crv.as_ref()?;
        let (x, d) = (
            decode_member_lenient(self.x.as_ref())?,
            decode_optional_member(self.d.as_ref(), decode_member_lenient)?,
        );
        let seed = (d.as_deref()).and_then(|it| it.strip_suffix(&x[..]));
        let seed =
            seed.filter(|it| it.len() == OKP_PRIVATE_KEY_LENGTH && algorithm == Algorithm::Ed25519);
        jwk::import_okp_or_akp(kind, &x, seed.or(d.as_deref()))
    }

    fn to_ec_key(&self, curve: NamedCurve) -> Option<KeyObjectData> {
        self.crv.as_ref()?;
        let (x, y, d) = (
            decode_member_url(self.x.as_ref())?,
            decode_member_url(self.y.as_ref())?,
            decode_optional_member(self.d.as_ref(), decode_member_url)?,
        );
        jwk::import_ec(curve.nid(), &x, &y, d.as_deref())
    }

    /// An RSA, EC or OKP key.
    pub(super) fn to_asymmetric_key(
        &self,
        normalized: &NormalizedAlgorithm,
        is_extractable: bool,
        usages: KeyUsages,
    ) -> Result<KeyObjectData> {
        let algorithm = normalized.identifier;
        self.check_use(algorithm, usages)?;
        let key = match (algorithm.key_class(), &normalized.params) {
            (KeyClass::Okp(kind), _) => {
                ensure(
                    self.crv.is_none() || member_equals(self.crv.as_ref(), algorithm.name()),
                    ErrorKind::DataError,
                    "JWK \"crv\" Parameter and algorithm name mismatch",
                )?;
                if algorithm == Algorithm::Ed25519 && !member_equals(self.alg.as_ref(), "EdDSA") {
                    self.check_alg(Some("Ed25519"))?;
                }
                self.require("OKP", is_extractable, usages)?;
                self.to_okp_key(algorithm, kind)
            }
            (KeyClass::Ec, &Params::EcKey { named_curve }) => {
                if self.crv.is_some() {
                    ensure(
                        named_curve.is_some_and(|it| member_equals(self.crv.as_ref(), it.name())),
                        ErrorKind::DataError,
                        "JWK \"crv\" does not match the requested algorithm",
                    )?;
                    if algorithm == Algorithm::Ecdsa {
                        self.check_alg(named_curve.map(NamedCurve::jwk_alg))?;
                    }
                }
                self.require("EC", is_extractable, usages)?;
                named_curve.and_then(|curve| self.to_ec_key(curve))
            }
            (KeyClass::Rsa, _) => {
                self.check_alg(algorithm.jwk_alg(normalized.hash(), None))?;
                self.require("RSA", is_extractable, usages)?;
                self.to_rsa_key()
            }
            _ => None,
        };
        key.ok_or_else(Error::invalid_key_data)
    }

    pub(super) fn to_akp_key(&self, kind: AsymmetricKeyType) -> Result<KeyObjectData> {
        let public = decode_member_url(self.r#pub.as_ref()).ok_or_else(Error::invalid_key_data)?;
        let Some(seed) = decode_optional_member(self.r#priv.as_ref(), decode_member_url)
            .ok_or_else(Error::invalid_key_data)?
        else {
            return (kind.import_raw_public(&public))
                .map(KeyObjectData::Public)
                .ok_or_else(Error::invalid_akp_key_data);
        };
        let key =
            (kind.import_raw_private_or_seed(&seed)).ok_or_else(Error::invalid_akp_key_data)?;
        ensure(
            (key.raw_public_key()).is_some_and(|it| constant_time_eq(&it, &public)),
            ErrorKind::DataError,
            INVALID_KEY_DATA,
        )?;
        Ok(KeyObjectData::Private(key))
    }
}

pub(super) fn export_jwk(key: &CryptoKey) -> Option<Members<'_>> {
    let secret_key_len = match &key.handle {
        KeyObjectData::Secret(secret) => Some(secret.len()),
        KeyObjectData::Public(_) | KeyObjectData::Private(_) => None,
    };
    let alg = key.algorithm.jwk_alg(key.hash, secret_key_len);
    let mut members = jwk::export(&key.handle).ok()?;
    members.extend(alg.map(|alg| (MemberName::Alg, MemberValue::Text(alg))));
    members.push((MemberName::Ext, MemberValue::Ext));
    members.push((MemberName::KeyOps, MemberValue::KeyOps(key.usages)));
    members.sort_by_number(|&(name, _)| name as u8);
    Some(members)
}
