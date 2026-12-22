//! What an `X509Certificate` reads besides [`bun_boringssl::certificate`].

use bun_boringssl_sys::{
    ASN1_STRFLGS_ESC_2253, ASN1_STRFLGS_ESC_CTRL, ASN1_STRFLGS_UTF8_CONVERT, BioBytes,
    ClearErrorOnReturn, ERR_LIB_PEM, ERR_PACK, ERR_get_error, MarkPopErrorOnReturn, OidFormat,
    OwnedX509, PEM_R_NO_START_LINE, X509, X509_NAME, XN_FLAG_FN_SN, XN_FLAG_SEP_MULTILINE,
};
use bun_core::RacyBytes;

use crate::CryptoErrorStore;

/// They bound the text of an object identifier, and include the NUL. Node 26 has no bound.
const OID_BUFFER_SIZE: usize = 256;
const SIGNATURE_ALGORITHM_OID_BUFFER_SIZE: usize = 128;

/// DER or PEM. Exact DER skips the PEM reader, and reports the error that the reader would have left.
pub fn parse(data: RacyBytes<'_>) -> Result<OwnedX509, CryptoErrorStore> {
    let _clear = ClearErrorOnReturn::new();
    let data = crate::skip_byte_order_mark(data);
    let der = crate::der::leading_sequence(data);
    let cert = match der.filter(|it| it.len() == data.len()) {
        Some(der) => OwnedX509::from_der(der).ok_or(ERR_PACK(ERR_LIB_PEM, PEM_R_NO_START_LINE)),
        None => (OwnedX509::from_pem(data).or_else(|| OwnedX509::from_der(der?)))
            .ok_or_else(ERR_get_error),
    };
    cert.map_err(CryptoErrorStore::from_primary_error)
}

/// `None` if it is too long.
pub fn signature_algorithm_oid(cert: &X509) -> Option<Vec<u8>> {
    let _pop = MarkPopErrorOnReturn::new();
    let mut buf = [0; OID_BUFFER_SIZE];
    let oid = cert
        .signature_algorithm()
        .to_text(&mut buf, OidFormat::Dotted)?;
    (oid.len() < SIGNATURE_ALGORITHM_OID_BUFFER_SIZE).then(|| oid.to_vec())
}

pub fn print_name_multiline(name: &X509_NAME) -> Option<BioBytes> {
    let _pop = MarkPopErrorOnReturn::new();
    name.print(
        ASN1_STRFLGS_ESC_2253
            | ASN1_STRFLGS_ESC_CTRL
            | ASN1_STRFLGS_UTF8_CONVERT
            | XN_FLAG_SEP_MULTILINE
            | XN_FLAG_FN_SN,
    )
}
