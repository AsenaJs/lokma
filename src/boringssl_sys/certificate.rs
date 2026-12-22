//! Reading the fields of an X.509 certificate, and writing certificates as PEM.
//!
//! Ground truth: `vendor/boringssl/include/openssl/{x509,x509v3,asn1,bio,pem,obj,bn,ec_key,rsa}.h`.

use bun_core::CStrRef;
use core::ffi::{c_char, c_int, c_uint, c_ulong, c_void};
use core::ptr::NonNull;

use crate::boringssl::*;
use crate::boringssl::{GEN_DNS, GEN_IPADD, GEN_URI, OPENSSL_STACK, sk_num, sk_value};

const NID_ext_key_usage: c_int = 126;
const NID_info_access: c_int = 177;
const EVP_PKEY_RSA: c_int = 6;
const EVP_PKEY_EC: c_int = 408;
pub const ERR_LIB_BN: c_int = 3;
pub const BN_R_BITS_TOO_SMALL: c_int = 103;
const ERR_LIB_PEM: u32 = 9;
const PEM_R_NO_START_LINE: u32 = 110;
const EXFLAG_BCONS: u32 = 0x1;

const GEN_OTHERNAME: c_int = 0;
const GEN_EMAIL: c_int = 1;
const GEN_X400: c_int = 3;
const GEN_DIRNAME: c_int = 4;
const GEN_EDIPARTY: c_int = 5;
const GEN_RID: c_int = 8;

const ASN1_STRFLGS_ESC_2253: c_ulong = 0x1;
const ASN1_STRFLGS_UTF8_CONVERT: c_ulong = 0x10;
const ASN1_STRFLGS_DUMP_UNKNOWN: c_ulong = 0x100;
const ASN1_STRFLGS_DUMP_DER: c_ulong = 0x200;
const XN_FLAG_SEP_COMMA_PLUS: c_ulong = 1 << 16;
const XN_FLAG_DN_REV: c_ulong = 1 << 20;
const XN_FLAG_DUMP_UNKNOWN_FIELDS: c_ulong = 1 << 24;
/// `XN_FLAG_RFC2253` without `ASN1_STRFLGS_ESC_MSB` and `ASN1_STRFLGS_ESC_CTRL`: the caller
/// escapes what a JSON string cannot hold.
pub const XN_FLAG_RFC2253_WITHIN_UTF8_JSON: c_ulong = ASN1_STRFLGS_ESC_2253
    | ASN1_STRFLGS_UTF8_CONVERT
    | ASN1_STRFLGS_DUMP_UNKNOWN
    | ASN1_STRFLGS_DUMP_DER
    | XN_FLAG_SEP_COMMA_PLUS
    | XN_FLAG_DN_REV
    | XN_FLAG_DUMP_UNKNOWN_FIELDS;

bun_opaque::opaque_handle! {
    /// `struct bignum_st` (`typedef ... BIGNUM`).
    pub struct BIGNUM;
    /// `struct evp_pkey_st` (`typedef ... EVP_PKEY`).
    pub struct EVP_PKEY;
    /// `struct ec_key_st` (`typedef ... EC_KEY`).
    pub struct EC_KEY;
    /// `struct ec_group_st` (`typedef ... EC_GROUP`).
    pub struct EC_GROUP;
    /// `struct ec_point_st` (`typedef ... EC_POINT`).
    pub struct EC_POINT;
    /// `STACK_OF(ASN1_OBJECT)`, which is `EXTENDED_KEY_USAGE`.
    struct ExtendedKeyUsageStack;
    /// `STACK_OF(ACCESS_DESCRIPTION)`, which is `AUTHORITY_INFO_ACCESS`.
    struct AccessDescriptionStack;
}

#[repr(C)]
struct ACCESS_DESCRIPTION {
    method: *mut ASN1_OBJECT,
    location: *mut GENERAL_NAME,
}

type pem_password_cb = extern "C" fn(*mut c_char, c_int, c_int, *mut c_void) -> c_int;

unsafe extern "C" {
    fn OBJ_obj2nid(object: *const ASN1_OBJECT) -> c_int;
    safe fn X509_get_issuer_name(x509: &X509) -> *mut X509_NAME;
    safe fn X509_NAME_entry_count(name: &X509_NAME) -> c_int;
    safe fn X509_NAME_ENTRY_get_object(entry: &X509_NAME_ENTRY) -> *mut ASN1_OBJECT;
    fn X509_NAME_print_ex(
        out: *mut BIO,
        name: *const X509_NAME,
        indent: c_int,
        flags: c_ulong,
    ) -> c_int;
    safe fn OBJ_nid2sn(nid: c_int) -> Option<CStrRef<'static>>;
    fn OBJ_obj2txt(
        out: *mut c_char,
        out_len: c_int,
        object: *const ASN1_OBJECT,
        always_return_oid: c_int,
    ) -> c_int;
    fn ASN1_TIME_print(out: *mut BIO, time: *const asn1_string_st) -> c_int;
    safe fn X509_get0_notBefore(x509: &X509) -> *const asn1_string_st;
    safe fn X509_get0_notAfter(x509: &X509) -> *const asn1_string_st;
    fn X509_get_ext_d2i(
        x509: *const X509,
        nid: c_int,
        out_critical: *mut c_int,
        out_idx: *mut c_int,
    ) -> *mut c_void;
    fn EXTENDED_KEY_USAGE_free(usage: *mut ExtendedKeyUsageStack);
    fn AUTHORITY_INFO_ACCESS_free(access: *mut AccessDescriptionStack);
    safe fn X509_get_serialNumber(x509: &X509) -> *mut asn1_string_st;
    fn ASN1_INTEGER_to_BN(integer: *const asn1_string_st, out: *mut BIGNUM) -> *mut BIGNUM;
    fn BN_free(number: *mut BIGNUM);
    safe fn BN_num_bits(number: &BIGNUM) -> c_uint;
    safe fn BN_get_u64(number: &BIGNUM, out: &mut u64) -> c_int;
    fn BN_bn2hex(number: *const BIGNUM) -> *mut c_char;
    fn BN_print(out: *mut BIO, number: *const BIGNUM) -> c_int;
    safe fn X509_get0_pubkey(x509: &X509) -> *mut EVP_PKEY;
    safe fn EVP_PKEY_id(key: &EVP_PKEY) -> c_int;
    safe fn EVP_PKEY_get0_RSA(key: &EVP_PKEY) -> *mut RSA;
    safe fn EVP_PKEY_get0_EC_KEY(key: &EVP_PKEY) -> *mut EC_KEY;
    fn RSA_get0_key(
        rsa: *const RSA,
        out_n: *mut *const BIGNUM,
        out_e: *mut *const BIGNUM,
        out_d: *mut *const BIGNUM,
    );
    fn i2d_RSA_PUBKEY(rsa: *const RSA, outp: *mut *mut u8) -> c_int;
    safe fn EC_KEY_get0_group(key: &EC_KEY) -> *const EC_GROUP;
    safe fn EC_KEY_get0_public_key(key: &EC_KEY) -> *const EC_POINT;
    safe fn EC_KEY_get_conv_form(key: &EC_KEY) -> c_int;
    safe fn EC_GROUP_order_bits(group: &EC_GROUP) -> c_int;
    safe fn EC_GROUP_get_curve_name(group: &EC_GROUP) -> c_int;
    fn EC_POINT_point2oct(
        group: *const EC_GROUP,
        point: *const EC_POINT,
        form: c_int,
        buf: *mut u8,
        max_out: usize,
        ctx: *mut c_void,
    ) -> usize;
    safe fn EC_curve_nid2nist(nid: c_int) -> Option<CStrRef<'static>>;
    safe fn X509_check_ca(x509: &X509) -> c_int;
    safe fn X509_get_extension_flags(x509: &X509) -> u32;
    safe fn BIO_s_mem() -> &'static BIO_METHOD;
    fn BIO_free(bio: *mut BIO) -> c_int;
    fn BIO_mem_contents(
        bio: *const BIO,
        out_contents: *mut *const u8,
        out_len: *mut usize,
    ) -> c_int;
    fn PEM_write_bio_X509(bio: *mut BIO, x509: *const X509) -> c_int;
    fn PEM_read_bio_X509(
        bio: *mut BIO,
        out: *mut *mut X509,
        callback: Option<pem_password_cb>,
        userdata: *mut c_void,
    ) -> Option<OwnedX509>;
    fn X509_digest(
        x509: *const X509,
        md: *const EVP_MD,
        out: *mut u8,
        out_len: *mut c_uint,
    ) -> c_int;
    pub safe fn X509_LAZY_CERT_SET_num(set: &X509_LAZY_CERT_SET) -> usize;
    safe fn X509_LAZY_CERT_SET_get0_der(
        set: &X509_LAZY_CERT_SET,
        index: usize,
    ) -> *const CRYPTO_BUFFER;
    safe fn CRYPTO_BUFFER_data(buffer: &CRYPTO_BUFFER) -> *const u8;
    safe fn CRYPTO_BUFFER_len(buffer: &CRYPTO_BUFFER) -> usize;
    fn ERR_put_error(
        library: c_int,
        unused: c_int,
        reason: c_int,
        file: *const c_char,
        line: c_uint,
    );
}

extern "C" fn no_password(_: *mut c_char, _: c_int, _: c_int, _: *mut c_void) -> c_int {
    0
}

/// A `BIO` that collects what is printed into it.
pub struct MemSink(NonNull<BIO>);

impl MemSink {
    /// `None` when there is no memory.
    pub fn new() -> Option<Self> {
        BIO_new(BIO_s_mem()).map(Self)
    }

    /// Why the `unsafe` here is sound: `self.0` is a live memory `BIO`; the bytes live until it is
    /// written or freed, both of which take `&mut self`.
    pub fn contents(&self) -> &[u8] {
        let mut data: *const u8 = core::ptr::null();
        let mut len = 0usize;
        unsafe {
            if BIO_mem_contents(self.0.as_ptr(), &raw mut data, &raw mut len) != 1 {
                return &[];
            }
            bun_core::ffi::slice(data, len)
        }
    }

    /// Appends the PEM block of `cert`.
    ///
    /// Why the `unsafe` here is sound: Both are live; the certificate is only read.
    pub fn write_pem(&mut self, cert: &X509) -> bool {
        unsafe { PEM_write_bio_X509(self.0.as_ptr(), cert) == 1 }
    }

    /// Why the `unsafe` here is sound: Both are live.
    pub fn print_time(&mut self, time: &asn1_string_st) -> bool {
        unsafe { ASN1_TIME_print(self.0.as_ptr(), time) == 1 }
    }

    /// `false` when BoringSSL reports an error.
    ///
    /// Why the `unsafe` here is sound: Both are live.
    pub fn print_name(&mut self, name: &X509_NAME, flags: c_ulong) -> bool {
        unsafe { X509_NAME_print_ex(self.0.as_ptr(), name, 0, flags) >= 0 }
    }

    /// In hexadecimal, without leading zeros.
    ///
    /// Why the `unsafe` here is sound: Both are live.
    pub fn print_number(&mut self, number: &BIGNUM) -> bool {
        unsafe { BN_print(self.0.as_ptr(), number) == 1 }
    }
}

impl Drop for MemSink {
    /// Why the `unsafe` here is sound: We own the `BIO`, freed once.
    fn drop(&mut self) {
        unsafe { BIO_free(self.0.as_ptr()) };
    }
}

impl MemBio<'_> {
    /// The next certificate in PEM form, `None` at the end and at a block that cannot be read.
    /// An encrypted block gets no password. The error queue tells the two apart.
    ///
    /// Why the `unsafe` here is sound: `self` is a live `BIO`.
    pub fn read_pem_certificate(&mut self) -> Option<OwnedX509> {
        unsafe {
            PEM_read_bio_X509(
                self.as_ptr(),
                core::ptr::null_mut(),
                Some(no_password),
                core::ptr::null_mut(),
            )
        }
    }
}

/// A `BIGNUM` that the holder owns.
pub struct OwnedBignum(NonNull<BIGNUM>);

impl core::ops::Deref for OwnedBignum {
    type Target = BIGNUM;
    /// Why the `unsafe` here is sound: We own the number, which nothing else frees.
    fn deref(&self) -> &BIGNUM {
        unsafe { self.0.as_ref() }
    }
}

impl Drop for OwnedBignum {
    /// Why the `unsafe` here is sound: We own the number, freed once.
    fn drop(&mut self) {
        unsafe { BN_free(self.0.as_ptr()) };
    }
}

impl BIGNUM {
    pub fn bit_count(&self) -> u32 {
        BN_num_bits(self)
    }

    /// `None` when it takes more than 64 bits.
    pub fn as_u64(&self) -> Option<u64> {
        let mut value = 0u64;
        (BN_get_u64(self, &mut value) == 1).then_some(value)
    }

    /// Two hexadecimal digits for each byte, with `-` in front of a negative number.
    ///
    /// Why the `unsafe` here is sound: `self` is live. The result is null or a NUL-terminated
    /// string that the caller frees with `OPENSSL_free`.
    pub fn to_hex(&self) -> Option<OpensslBytes> {
        unsafe {
            let hex = BN_bn2hex(self);
            if hex.is_null() {
                return None;
            }
            let len = bun_core::ffi::cstr(hex).to_bytes().len();
            OpensslBytes::from_raw(hex.cast(), len)
        }
    }
}

impl ASN1_OBJECT {
    /// Why the `unsafe` here is sound: `self` is live.
    pub fn nid(&self) -> c_int {
        unsafe { OBJ_obj2nid(self) }
    }

    /// The long name of a known object and the dotted numbers of another one, or always the
    /// numbers when `numeric`. It is cut to fit `buf`.
    ///
    /// Why the `unsafe` here is sound: `self` is live; at most `len` bytes are written to `buf`,
    /// the last one a NUL.
    pub fn text<'b>(&self, buf: &'b mut [u8], numeric: bool) -> Option<&'b [u8]> {
        let len = c_int::try_from(buf.len()).unwrap_or(c_int::MAX);
        let written =
            unsafe { OBJ_obj2txt(buf.as_mut_ptr().cast(), len, self, c_int::from(numeric)) };
        (written >= 0).then(|| bun_core::slice_to_nul(buf))
    }
}

/// The short name of `nid`, such as `CN`.
pub fn nid_short_name(nid: c_int) -> Option<&'static [u8]> {
    OBJ_nid2sn(nid).map(|name| name.to_cstr().to_bytes())
}

/// The NIST name of a curve, such as `P-256`.
pub fn curve_nist_name(nid: c_int) -> Option<&'static [u8]> {
    EC_curve_nid2nist(nid).map(|name| name.to_cstr().to_bytes())
}

impl asn1_string_st {
    /// Why the `unsafe` here is sound: An `asn1_string_st` of BoringSSL holds `length` bytes at
    /// `data`.
    pub fn bytes(&self) -> &[u8] {
        let len = usize::try_from(self.length).unwrap_or(0);
        unsafe { bun_core::ffi::slice(self.data, len) }
    }

    /// `None` when it is no string that has a UTF-8 form.
    ///
    /// Why the `unsafe` here is sound: `self` is live; `ASN1_STRING_to_UTF8` allocates `len` bytes
    /// or leaves `out` null.
    pub fn to_utf8(&self) -> Option<Vec<u8>> {
        let mut out: *mut u8 = core::ptr::null_mut();
        unsafe {
            let len = usize::try_from(ASN1_STRING_to_UTF8(&raw mut out, self)).ok()?;
            Some(OpensslBytes::from_raw(out, len).map_or_else(Vec::new, |utf8| utf8.to_vec()))
        }
    }
}

impl X509_NAME {
    /// The attributes in the order of the certificate.
    ///
    /// Why the `unsafe` here is sound: `self` owns its entries, and each entry its object and its
    /// string.
    pub fn entries(&self) -> impl Iterator<Item = (&ASN1_OBJECT, &asn1_string_st)> {
        (0..X509_NAME_entry_count(self)).filter_map(move |index| unsafe {
            let entry = X509_NAME_get_entry(self, index).as_ref()?;
            let object = X509_NAME_ENTRY_get_object(entry).as_ref()?;
            let data = X509_NAME_ENTRY_get_data(entry).as_ref()?;
            Some((object, data))
        })
    }
}

/// The `extendedKeyUsage` extension.
pub struct ExtendedKeyUsage(NonNull<ExtendedKeyUsageStack>);

impl ExtendedKeyUsage {
    /// Why the `unsafe` here is sound: We own a live stack of objects. The index is in bounds, and
    /// the stack outlives the borrow, which is tied to `&self`.
    pub fn iter(&self) -> impl Iterator<Item = &ASN1_OBJECT> {
        let stack = self.0.as_ptr().cast_const().cast::<OPENSSL_STACK>();
        let count = unsafe { sk_num(stack) };
        (0..count).filter_map(move |index| unsafe {
            sk_value(stack, index).cast::<ASN1_OBJECT>().as_ref()
        })
    }
}

impl Drop for ExtendedKeyUsage {
    /// Why the `unsafe` here is sound: We own the stack, freed once.
    fn drop(&mut self) {
        unsafe { EXTENDED_KEY_USAGE_free(self.0.as_ptr()) };
    }
}

/// The `authorityInfoAccess` extension.
pub struct AuthorityInfoAccess(NonNull<AccessDescriptionStack>);

impl AuthorityInfoAccess {
    /// The access method and the location of each description.
    ///
    /// Why the `unsafe` here is sound: We own a live stack of descriptions. The index is in
    /// bounds, and the stack outlives the borrow, which is tied to `&self`. Each description owns
    /// its method and its location.
    pub fn iter(&self) -> impl Iterator<Item = (&ASN1_OBJECT, &GENERAL_NAME)> {
        let stack = self.0.as_ptr().cast_const().cast::<OPENSSL_STACK>();
        let count = unsafe { sk_num(stack) };
        (0..count).filter_map(move |index| unsafe {
            let description = sk_value(stack, index)
                .cast::<ACCESS_DESCRIPTION>()
                .as_ref()?;
            Some((description.method.as_ref()?, description.location.as_ref()?))
        })
    }
}

impl Drop for AuthorityInfoAccess {
    /// Why the `unsafe` here is sound: We own the stack, freed once.
    fn drop(&mut self) {
        unsafe { AUTHORITY_INFO_ACCESS_free(self.0.as_ptr()) };
    }
}

/// One `GeneralName` of RFC 5280.
pub enum GeneralName<'a> {
    Email(&'a [u8]),
    Dns(&'a [u8]),
    Uri(&'a [u8]),
    DirectoryName(&'a X509_NAME),
    Ip(&'a [u8]),
    RegisteredId(&'a ASN1_OBJECT),
    OtherName,
    X400Address,
    EdiPartyName,
}

impl GENERAL_NAME {
    /// `None` when the value that the type promises is missing.
    ///
    /// Why the `unsafe` here is sound: A `GENERAL_NAME` of BoringSSL: `name_type` selects the live
    /// union arm, and what that points to lives as long as `self`.
    pub fn view(&self) -> Option<GeneralName<'_>> {
        unsafe {
            Some(match self.name_type {
                GEN_OTHERNAME => GeneralName::OtherName,
                GEN_EMAIL => GeneralName::Email(self.d.rfc822Name.as_ref()?.bytes()),
                GEN_DNS => GeneralName::Dns(self.d.dNSName.as_ref()?.bytes()),
                GEN_X400 => GeneralName::X400Address,
                GEN_DIRNAME => GeneralName::DirectoryName(self.d.directoryName.as_ref()?),
                GEN_EDIPARTY => GeneralName::EdiPartyName,
                GEN_URI => GeneralName::Uri(self.d.uniformResourceIdentifier.as_ref()?.bytes()),
                GEN_IPADD => GeneralName::Ip(self.d.ip.as_ref()?.bytes()),
                GEN_RID => GeneralName::RegisteredId(self.d.registeredID.as_ref()?),
                _ => return None,
            })
        }
    }
}

/// The public key of a certificate, when it is one that has fields of its own in the certificate
/// object of `node:tls`.
pub enum CertificateKey<'a> {
    Rsa(&'a RSA),
    Ec(&'a EC_KEY),
}

impl RSA {
    /// Why the `unsafe` here is sound: `self` is live, and owns both numbers.
    pub fn modulus_and_exponent(&self) -> (Option<&BIGNUM>, Option<&BIGNUM>) {
        let mut n: *const BIGNUM = core::ptr::null();
        let mut e: *const BIGNUM = core::ptr::null();
        unsafe {
            RSA_get0_key(self, &raw mut n, &raw mut e, core::ptr::null_mut());
            (n.as_ref(), e.as_ref())
        }
    }

    /// The key as a DER `SubjectPublicKeyInfo`.
    ///
    /// Why the `unsafe` here is sound: `self` is live. Given null, `i2d_RSA_PUBKEY` allocates
    /// `len` bytes or leaves it null.
    pub fn public_key_der(&self) -> Option<OpensslBytes> {
        let mut der: *mut u8 = core::ptr::null_mut();
        unsafe {
            let len = i2d_RSA_PUBKEY(self, &raw mut der);
            OpensslBytes::from_raw(der, usize::try_from(len).ok()?)
        }
    }
}

impl EC_KEY {
    /// Why the `unsafe` here is sound: The key owns its group.
    pub fn group(&self) -> Option<&EC_GROUP> {
        unsafe { EC_KEY_get0_group(self).as_ref() }
    }

    /// The public point in the form that the key asks for.
    ///
    /// Why the `unsafe` here is sound: The key owns its point. Group and point are live; without a
    /// buffer only the size is returned. At most `bytes.len()` bytes are written.
    pub fn public_point_bytes(&self) -> Option<Vec<u8>> {
        let group = self.group()?;
        let point = unsafe { EC_KEY_get0_public_key(self).as_ref()? };
        let form = EC_KEY_get_conv_form(self);
        let size = unsafe {
            EC_POINT_point2oct(
                group,
                point,
                form,
                core::ptr::null_mut(),
                0,
                core::ptr::null_mut(),
            )
        };
        if size == 0 {
            return None;
        }
        let mut bytes = vec![0u8; size];
        let written = unsafe {
            EC_POINT_point2oct(
                group,
                point,
                form,
                bytes.as_mut_ptr(),
                bytes.len(),
                core::ptr::null_mut(),
            )
        };
        (written == size).then_some(bytes)
    }
}

impl EC_GROUP {
    pub fn order_bits(&self) -> c_int {
        EC_GROUP_order_bits(self)
    }

    /// `NID_undef` for a curve without a name.
    pub fn curve_nid(&self) -> c_int {
        EC_GROUP_get_curve_name(self)
    }
}

impl X509 {
    /// Why the `unsafe` here is sound: The certificate owns the name.
    pub fn subject_name(&self) -> Option<&X509_NAME> {
        unsafe { X509_get_subject_name(self).as_ref() }
    }

    /// Why the `unsafe` here is sound: The certificate owns the name.
    pub fn issuer_name(&self) -> Option<&X509_NAME> {
        unsafe { X509_get_issuer_name(self).as_ref() }
    }

    /// Why the `unsafe` here is sound: The certificate owns the time.
    pub fn not_before(&self) -> Option<&asn1_string_st> {
        unsafe { X509_get0_notBefore(self).as_ref() }
    }

    /// Why the `unsafe` here is sound: The certificate owns the time.
    pub fn not_after(&self) -> Option<&asn1_string_st> {
        unsafe { X509_get0_notAfter(self).as_ref() }
    }

    /// Why the `unsafe` here is sound: The certificate owns the integer; a null `out` allocates a
    /// number.
    pub fn serial_number(&self) -> Option<OwnedBignum> {
        unsafe {
            let integer = X509_get_serialNumber(self).as_ref()?;
            NonNull::new(ASN1_INTEGER_to_BN(integer, core::ptr::null_mut())).map(OwnedBignum)
        }
    }

    /// Why the `unsafe` here is sound: The certificate owns its key, and the key what it holds.
    pub fn certificate_key(&self) -> Option<CertificateKey<'_>> {
        unsafe {
            let key = X509_get0_pubkey(self).as_ref()?;
            match EVP_PKEY_id(key) {
                EVP_PKEY_RSA => EVP_PKEY_get0_RSA(key).as_ref().map(CertificateKey::Rsa),
                EVP_PKEY_EC => EVP_PKEY_get0_EC_KEY(key).as_ref().map(CertificateKey::Ec),
                _ => None,
            }
        }
    }

    /// Why the `unsafe` here is sound: `self` is live; the result is null or a stack that the
    /// caller owns.
    pub fn extended_key_usage(&self) -> Option<ExtendedKeyUsage> {
        let stack = unsafe {
            X509_get_ext_d2i(
                self,
                NID_ext_key_usage,
                core::ptr::null_mut(),
                core::ptr::null_mut(),
            )
        };
        NonNull::new(stack.cast()).map(ExtendedKeyUsage)
    }

    /// `None` when the certificate has no such extension or it cannot be decoded.
    ///
    /// Why the `unsafe` here is sound: `self` is live; `X509V3_EXT_d2i` returns null or a stack
    /// that the caller owns, of the type that the extension's object names.
    pub fn authority_info_access(&self) -> Option<AuthorityInfoAccess> {
        let stack = unsafe {
            let index = X509_get_ext_by_NID(self, NID_info_access, -1);
            if index < 0 {
                return None;
            }
            X509V3_EXT_d2i(X509_get_ext(self, index))
        };
        NonNull::new(stack.cast()).map(AuthorityInfoAccess)
    }

    /// Whether it says in its basic constraints that it is a certificate authority.
    pub fn is_authority(&self) -> bool {
        X509_check_ca(self) == 1 && X509_get_extension_flags(self) & EXFLAG_BCONS != 0
    }

    /// Writes the digest of the whole certificate to `out` and returns its length.
    ///
    /// Why the `unsafe` here is sound: `self` is live; `X509_digest` writes at most
    /// `EVP_MAX_MD_SIZE` bytes to `out`.
    pub fn digest(&self, md: &EVP_MD, out: &mut [u8; EVP_MAX_MD_SIZE as usize]) -> Option<usize> {
        let mut len: c_uint = 0;
        let ok = unsafe { X509_digest(self, md, out.as_mut_ptr(), &raw mut len) };
        (ok == 1).then_some(len as usize)
    }
}

impl X509_LAZY_CERT_SET {
    /// The DER of certificate `index`, as the set holds it.
    ///
    /// Why the `unsafe` here is sound: The set owns its buffers.
    pub fn der(&self, index: usize) -> Option<&[u8]> {
        unsafe {
            let buffer = X509_LAZY_CERT_SET_get0_der(self, index).as_ref()?;
            Some(bun_core::ffi::slice(
                CRYPTO_BUFFER_data(buffer),
                CRYPTO_BUFFER_len(buffer),
            ))
        }
    }
}

/// Whether the error says that there is no further PEM block, which is how a list ends.
pub fn is_end_of_pem(error: u32) -> bool {
    (error >> 24) & 0xff == ERR_LIB_PEM && error & 0xfff == PEM_R_NO_START_LINE
}

/// Puts an error on the queue of the thread, for tests of how the queue is handled.
///
/// Why the `unsafe` here is sound: The file name is a NUL-terminated literal that lives as long as
/// the process.
pub fn put_error_for_testing(library: c_int, reason: c_int) {
    unsafe { ERR_put_error(library, 0, reason, c"testing".as_ptr(), 0) };
}
