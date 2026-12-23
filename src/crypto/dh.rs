//! Diffie-Hellman.

use core::ffi::c_int;

use bun_boringssl_sys::{
    BIGNUM, ClearErrorOnReturn, DH, DH_CHECK_PUBKEY_TOO_LARGE, DH_CHECK_PUBKEY_TOO_SMALL,
    Rfc3526Prime,
};

pub const STANDARD_GENERATOR: u64 = 2;

const MODP_GROUPS: [(&[u8], Rfc3526Prime); 6] = [
    (b"modp5", Rfc3526Prime::Bits1536),
    (b"modp14", Rfc3526Prime::Bits2048),
    (b"modp15", Rfc3526Prime::Bits3072),
    (b"modp16", Rfc3526Prime::Bits4096),
    (b"modp17", Rfc3526Prime::Bits6144),
    (b"modp18", Rfc3526Prime::Bits8192),
];

pub fn find_group(name: &[u8]) -> Option<Rfc3526Prime> {
    (MODP_GROUPS.into_iter())
        .find(|(group_name, _)| group_name.eq_ignore_ascii_case(name))
        .map(|(_, prime)| prime)
}

/// `DH_CHECK_*` flags. `None` if the check cannot run.
pub fn verify_error(dh: &DH) -> Option<c_int> {
    let _clear = ClearErrorOnReturn::new();
    dh.check()
}

#[derive(Debug, Clone, Copy, thiserror::Error)]
pub enum DhPublicKeyError {
    #[error("Supplied key is too small")]
    TooSmall,
    #[error("Supplied key is too large")]
    TooLarge,
    #[error("Supplied key is invalid")]
    Invalid,
    #[error("Unspecified validation error")]
    CheckFailed,
}

pub fn check_public_key(dh: &DH, key: &BIGNUM) -> Result<(), DhPublicKeyError> {
    let _clear = ClearErrorOnReturn::new();
    match dh.check_public_key(key) {
        Some(0) => Ok(()),
        Some(flags) if flags & DH_CHECK_PUBKEY_TOO_SMALL != 0 => Err(DhPublicKeyError::TooSmall),
        Some(flags) if flags & DH_CHECK_PUBKEY_TOO_LARGE != 0 => Err(DhPublicKeyError::TooLarge),
        Some(_) => Err(DhPublicKeyError::Invalid),
        None => Err(DhPublicKeyError::CheckFailed),
    }
}
