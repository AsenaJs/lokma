//! Diffie-Hellman over a prime field.

use core::ffi::{c_int, c_void};
use core::ptr::null_mut;

use bun_core::SensitiveBytes;

use crate::{BIGNUM, OwnedBignum, output, transfer_ownership};

pub const DH_CHECK_PUBKEY_TOO_SMALL: c_int = 0x1;
pub const DH_CHECK_PUBKEY_TOO_LARGE: c_int = 0x2;

bun_opaque::opaque_handle! {
    /// `struct dh_st`
    pub struct DH;
}

bun_opaque::owned_handle! {
    /// Always has `p` and `g` outside this crate.
    pub OwnedDh(DH) => DH_free;
}

unsafe extern "C" {
    safe fn DH_new() -> Option<OwnedDh>;
    fn DH_free(dh: *mut DH);
    fn DH_set0_pqg(dh: &DH, p: Option<&BIGNUM>, q: Option<&BIGNUM>, g: Option<&BIGNUM>) -> c_int;
    fn DH_set0_key(dh: &DH, pub_key: Option<&BIGNUM>, priv_key: Option<&BIGNUM>) -> c_int;
    safe fn DH_size(dh: &DH) -> c_int;
    safe fn DH_get0_p(dh: &DH) -> &BIGNUM;
    safe fn DH_get0_g(dh: &DH) -> &BIGNUM;
    safe fn DH_get0_pub_key(dh: &DH) -> Option<&BIGNUM>;
    safe fn DH_get0_priv_key(dh: &DH) -> Option<&BIGNUM>;
    fn DH_generate_parameters_ex(
        dh: &DH,
        prime_bits: c_int,
        generator: c_int,
        cb: *mut c_void,
    ) -> c_int;
    fn DH_generate_key(dh: &DH) -> c_int;
    safe fn DH_check(dh: &DH, out_flags: &mut c_int) -> c_int;
    safe fn DH_check_pub_key(dh: &DH, pub_key: &BIGNUM, out_flags: &mut c_int) -> c_int;
    fn DH_compute_key_padded(out: *mut u8, peers_key: &BIGNUM, dh: &DH) -> c_int;
}

impl OwnedDh {
    /// SAFETY: nothing else has `dh`, which takes them over.
    pub fn new(p: OwnedBignum, g: OwnedBignum) -> Option<Self> {
        let dh = DH_new()?;
        let ok = transfer_ownership([p, g], |[p, g]| unsafe {
            DH_set0_pqg(&dh, Some(p), None, Some(g))
        });
        ok.then_some(dh)
    }

    /// SAFETY: nothing else has `dh`.
    pub fn generate_parameters(prime_bits: c_int, generator: c_int) -> Option<Self> {
        DH_new().filter(|dh| unsafe {
            DH_generate_parameters_ex(dh, prime_bits, generator, null_mut()) == 1
        })
    }

    /// Keeps the private key if there is one.
    /// SAFETY: nothing borrows the key that it replaces.
    pub fn generate_key(&mut self) -> bool {
        unsafe { DH_generate_key(self) == 1 }
    }

    /// SAFETY: nothing borrows the key that it replaces, and it takes this one over.
    pub fn set_public_key(&mut self, key: OwnedBignum) -> bool {
        transfer_ownership(key, |key| unsafe { DH_set0_key(self, Some(key), None) })
    }

    /// SAFETY: as in `set_public_key`.
    pub fn set_private_key(&mut self, key: OwnedBignum) -> bool {
        transfer_ownership(key, |key| unsafe { DH_set0_key(self, None, Some(key)) })
    }
}

impl DH {
    pub fn p(&self) -> &BIGNUM {
        DH_get0_p(self)
    }

    pub fn g(&self) -> &BIGNUM {
        DH_get0_g(self)
    }

    pub fn public_key(&self) -> Option<&BIGNUM> {
        DH_get0_pub_key(self)
    }

    pub fn private_key(&self) -> Option<&BIGNUM> {
        DH_get0_priv_key(self)
    }

    /// `DH_CHECK_*` flags.
    pub fn check(&self) -> Option<c_int> {
        let mut flags = 0;
        (DH_check(self, &mut flags) == 1).then_some(flags)
    }

    /// `DH_CHECK_PUBKEY_*` flags.
    pub fn check_public_key(&self, key: &BIGNUM) -> Option<c_int> {
        let mut flags = 0;
        (DH_check_pub_key(self, key, &mut flags) == 1).then_some(flags)
    }

    /// SAFETY: it writes `DH_size` bytes.
    pub fn compute_key_padded(&self, peer: &BIGNUM) -> Option<SensitiveBytes> {
        unsafe {
            output::alloc_and_fill(DH_size(self) as usize, |out, _| {
                DH_compute_key_padded(out, peer, self).try_into().ok()
            })
        }
    }
}
