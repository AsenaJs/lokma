//! The text that Node.js reads out of an X.509 certificate, as the certificate object of
//! `node:tls` shows it.

use bun_boringssl_sys as boring;
use bun_collections::StringArrayHashMap;

/// Whether a name can stand in a list of names as it is. `utf8` says that bytes above ASCII
/// are part of the text.
pub(crate) fn is_safe_name(name: &[u8], utf8: bool) -> bool {
    name.iter().all(|&c| {
        !matches!(c, b'"' | b'\\' | b',' | b'\'')
            && if utf8 {
                c >= b' ' && c != 0x7f
            } else {
                matches!(c, b' '..=b'~')
            }
    })
}

/// Appends `name`, as a JSON string when it would make a list of names ambiguous. Without
/// `utf8` the bytes are Latin-1.
pub(crate) fn print_alt_name(out: &mut Vec<u8>, name: &[u8], utf8: bool) {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    if is_safe_name(name, utf8) {
        out.extend_from_slice(name);
        return;
    }
    out.push(b'"');
    for &c in name {
        match c {
            b'\\' => out.extend_from_slice(b"\\\\"),
            b'"' => out.extend_from_slice(b"\\\""),
            b' '..=b'~' if c != b',' => out.push(c),
            0x80.. if utf8 => out.push(c),
            _ => out.extend_from_slice(&[
                b'\\',
                b'u',
                b'0',
                b'0',
                HEX[usize::from(c >> 4)],
                HEX[usize::from(c & 0xf)],
            ]),
        }
    }
    out.push(b'"');
}

/// An address of the `subjectAltName` extension, in upper case and without compression.
fn print_address(out: &mut Vec<u8>, octets: &[u8]) {
    use std::io::Write as _;
    match *octets {
        [a, b, c, d] => write!(out, "{a}.{b}.{c}.{d}").expect("writing to a Vec"),
        _ if octets.len() == 16 => {
            for (index, pair) in octets.as_chunks::<2>().0.iter().enumerate() {
                let group = u16::from_be_bytes(*pair);
                let separator = if index == 0 { "" } else { ":" };
                write!(out, "{separator}{group:X}").expect("writing to a Vec");
            }
        }
        _ => out.extend_from_slice(b"<invalid>"),
    }
}

/// One name of `subjectAltName` or `authorityInfoAccess`. `false` when it cannot be printed.
fn print_general_name(out: &mut Vec<u8>, name: &boring::GENERAL_NAME) -> bool {
    use boring::GeneralName;
    let Some(name) = name.view() else {
        return false;
    };
    match name {
        GeneralName::Dns(text) => {
            out.extend_from_slice(b"DNS:");
            print_alt_name(out, text, false);
        }
        GeneralName::Email(text) => {
            out.extend_from_slice(b"email:");
            print_alt_name(out, text, false);
        }
        GeneralName::Uri(text) => {
            out.extend_from_slice(b"URI:");
            print_alt_name(out, text, false);
        }
        GeneralName::DirectoryName(directory) => {
            out.extend_from_slice(b"DirName:");
            let Some(mut text) = boring::MemSink::new() else {
                return false;
            };
            if !text.print_name(directory, boring::XN_FLAG_RFC2253_WITHIN_UTF8_JSON) {
                return false;
            }
            print_alt_name(out, text.contents(), true);
        }
        GeneralName::Ip(octets) => {
            out.extend_from_slice(b"IP Address:");
            print_address(out, octets);
        }
        GeneralName::RegisteredId(object) => {
            out.extend_from_slice(b"Registered ID:");
            let mut buf = [0u8; 256];
            out.extend_from_slice(object.text(&mut buf, true).unwrap_or_default());
        }
        GeneralName::OtherName => out.extend_from_slice(b"othername:<unsupported>"),
        GeneralName::X400Address => out.extend_from_slice(b"X400Name:<unsupported>"),
        GeneralName::EdiPartyName => out.extend_from_slice(b"EdiPartyName:<unsupported>"),
    }
    true
}

/// `DNS:a.example, IP Address:127.0.0.1`. `None` without the extension.
pub fn subject_alt_name(cert: &boring::X509) -> Option<Vec<u8>> {
    let boring::SanLookup::Names(names) = cert.subject_alt_names() else {
        boring::ERR_clear_error();
        return None;
    };
    let mut out = Vec::new();
    for (index, name) in names.iter().enumerate() {
        if index != 0 {
            out.extend_from_slice(b", ");
        }
        if !print_general_name(&mut out, name) {
            return None;
        }
    }
    Some(out)
}

/// One line for each access description, `OCSP - URI:http://..`. `None` without the extension.
pub fn info_access(cert: &boring::X509) -> Option<Vec<u8>> {
    let Some(descriptions) = cert.authority_info_access() else {
        boring::ERR_clear_error();
        return None;
    };
    let mut out = Vec::new();
    for (index, (method, location)) in descriptions.iter().enumerate() {
        if index != 0 {
            out.push(b'\n');
        }
        let mut buf = [0u8; 80];
        out.extend_from_slice(method.text(&mut buf, false).unwrap_or_default());
        out.extend_from_slice(b" - ");
        if !print_general_name(&mut out, location) {
            return None;
        }
    }
    out.push(b'\n');
    Some(out)
}

/// The lines of [`info_access`] split at their first colon. A value in quotes is a JSON string.
pub fn info_access_entries(text: &[u8]) -> Vec<(&[u8], &[u8])> {
    let mut entries = Vec::new();
    let (mut start, mut colon) = (0, None);
    for (index, &byte) in text.iter().enumerate() {
        match (byte, colon) {
            (b':', None) => colon = Some(index),
            (b'\n', Some(at)) => {
                entries.push((&text[start..at], &text[at + 1..index]));
                (start, colon) = (index + 1, None);
            }
            _ => {}
        }
    }
    if let Some(at) = colon {
        entries.push((&text[start..at], &text[at + 1..]));
    }
    entries
}

/// Gathers the values of each key, keys in the order in which they first appear.
pub fn group_by_key<K: AsRef<[u8]>, V>(
    pairs: impl IntoIterator<Item = (K, V)>,
) -> Vec<(K, Vec<V>)> {
    let mut seen = StringArrayHashMap::<()>::new();
    let mut groups: Vec<(K, Vec<V>)> = Vec::new();
    for (key, value) in pairs {
        let index = seen.get_or_put(key.as_ref()).index;
        match groups.get_mut(index) {
            Some(group) => group.1.push(value),
            None => groups.push((key, vec![value])),
        }
    }
    groups
}

/// The attributes of a subject or an issuer, `("CN", ["a.example"])`, the values as UTF-8.
pub fn name_attributes(name: &boring::X509_NAME) -> Vec<(Vec<u8>, Vec<Vec<u8>>)> {
    group_by_key(name.entries().filter_map(|(object, value)| {
        let mut buf = [0u8; 80];
        let nid = object.nid();
        let short_name = (nid != 0).then(|| boring::nid_short_name(nid)).flatten();
        let key = match short_name.filter(|name| !name.is_empty()) {
            Some(name) => name,
            None => object.text(&mut buf, true)?,
        };
        if key.is_empty() {
            return None;
        }
        Some((key.to_vec(), value.to_utf8()?))
    }))
}

/// `AB:CD:..`
fn hex_with_colons(bytes: &[u8]) -> Vec<u8> {
    const HEX: &[u8; 16] = b"0123456789ABCDEF";
    let mut out = Vec::with_capacity(bytes.len() * 3);
    for (index, &byte) in bytes.iter().enumerate() {
        if index != 0 {
            out.push(b':');
        }
        out.push(HEX[usize::from(byte >> 4)]);
        out.push(HEX[usize::from(byte & 0xf)]);
    }
    out
}

/// The digest of the whole certificate, as [`hex_with_colons`].
pub fn fingerprint(cert: &boring::X509, md: &boring::EVP_MD) -> Option<Vec<u8>> {
    let mut digest = [0u8; boring::EVP_MAX_MD_SIZE as usize];
    let len = cert.digest(md, &mut digest)?;
    (len != 0).then(|| hex_with_colons(&digest[..len]))
}

/// `Jan  1 00:00:00 2020 GMT`. `None` when there is no memory.
pub fn time_text(time: Option<&boring::asn1_string_st>) -> Option<Vec<u8>> {
    let mut text = boring::MemSink::new()?;
    if let Some(time) = time {
        text.print_time(time);
    }
    boring::ERR_clear_error();
    Some(text.contents().to_vec())
}

/// In upper case hexadecimal.
pub fn serial_number(cert: &boring::X509) -> Option<Vec<u8>> {
    let hex = cert.serial_number()?.to_hex()?;
    Some(hex.to_ascii_uppercase())
}

/// The numbers of the object identifiers of `extendedKeyUsage`. `None` without the extension.
pub fn extended_key_usage(cert: &boring::X509) -> Option<Vec<Vec<u8>>> {
    let Some(usage) = cert.extended_key_usage() else {
        boring::ERR_clear_error();
        return None;
    };
    Some(
        usage
            .iter()
            .filter_map(|object| {
                let mut buf = [0u8; 256];
                object.text(&mut buf, true).map(<[u8]>::to_vec)
            })
            .collect(),
    )
}

/// What the certificate object says about the public key.
pub enum KeyFields {
    Rsa {
        /// In upper case hexadecimal.
        modulus: Option<Vec<u8>>,
        /// `0x10001`. `None` when it takes more than 64 bits.
        exponent: Option<Vec<u8>>,
        bits: u32,
        /// The DER `SubjectPublicKeyInfo`.
        public_key: Option<boring::OpensslBytes>,
    },
    Ec {
        bits: Option<u32>,
        public_key: Option<Vec<u8>>,
        asn1_curve: Option<&'static [u8]>,
        nist_curve: Option<&'static [u8]>,
    },
}

/// `None` for a key of another kind than RSA and EC.
pub fn key_fields(cert: &boring::X509) -> Option<KeyFields> {
    let fields = cert.certificate_key().and_then(|key| match key {
        boring::CertificateKey::Rsa(rsa) => {
            let (modulus, exponent) = rsa.modulus_and_exponent();
            let (modulus, exponent) = (modulus?, exponent?);
            let printed = boring::MemSink::new().and_then(|mut text| {
                text.print_number(modulus)
                    .then(|| text.contents().to_ascii_uppercase())
            });
            Some(KeyFields::Rsa {
                modulus: printed,
                exponent: exponent
                    .as_u64()
                    .map(|exponent| format!("0x{exponent:x}").into_bytes()),
                bits: modulus.bit_count(),
                public_key: rsa.public_key_der(),
            })
        }
        boring::CertificateKey::Ec(ec) => {
            let group = ec.group()?;
            let nid = group.curve_nid();
            let named = (nid != 0).then_some(nid);
            Some(KeyFields::Ec {
                bits: u32::try_from(group.order_bits())
                    .ok()
                    .filter(|&bits| bits > 0),
                public_key: ec.public_point_bytes(),
                asn1_curve: named.and_then(boring::nid_short_name),
                nist_curve: named.and_then(boring::curve_nist_name),
            })
        }
    });
    boring::ERR_clear_error();
    fields
}

/// A certificate block of `tls.rootCertificates` (lines of 72, no newline at the end) or of
/// `tls.getCACertificates()` (lines of 64), from the base64 of its DER.
pub fn pem_block(base64: &[u8], line_length: usize, final_newline: bool) -> Vec<u8> {
    const HEADER: &[u8] = b"-----BEGIN CERTIFICATE-----\n";
    const FOOTER: &[u8] = b"-----END CERTIFICATE-----\n";
    let mut out = Vec::with_capacity(
        HEADER.len() + base64.len() + base64.len() / line_length + 1 + FOOTER.len(),
    );
    out.extend_from_slice(HEADER);
    for (index, line) in base64.chunks(line_length).enumerate() {
        if index != 0 {
            out.push(b'\n');
        }
        out.extend_from_slice(line);
    }
    out.push(b'\n');
    out.extend_from_slice(&FOOTER[..FOOTER.len() - usize::from(!final_newline)]);
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn alt_name(name: &[u8], utf8: bool) -> Vec<u8> {
        let mut out = Vec::new();
        print_alt_name(&mut out, name, utf8);
        out
    }

    #[test]
    fn latin1_names_are_escaped_above_ascii() {
        assert_eq!(alt_name(b"a.example", false), b"a.example");
        assert_eq!(alt_name(b"ex\xe4mple", false), br#""ex\u00e4mple""#);
        assert_eq!(alt_name(b"a\n", false), br#""a\u000a""#);
        assert_eq!(alt_name(b"a, DNS:b", false), br#""a\u002c DNS:b""#);
    }

    #[test]
    fn utf8_names_keep_what_is_above_ascii() {
        assert_eq!(alt_name("CN=ärger".as_bytes(), true), "CN=ärger".as_bytes());
        assert_eq!(
            alt_name("CN=ärger,O=x".as_bytes(), true),
            r#""CN=ärger\u002cO=x""#.as_bytes()
        );
        assert_eq!(alt_name(b"a\x7f\"\\", true), br#""a\u007f\"\\""#);
    }

    #[test]
    fn addresses_are_not_compressed() {
        let print = |octets: &[u8]| {
            let mut out = Vec::new();
            print_address(&mut out, octets);
            out
        };
        assert_eq!(print(&[127, 0, 0, 1]), b"127.0.0.1");
        let mut v6 = [0u8; 16];
        v6[1] = 0xab;
        v6[15] = 1;
        assert_eq!(print(&v6), b"AB:0:0:0:0:0:0:1");
        assert_eq!(print(&[1, 2, 3]), b"<invalid>");
    }

    #[test]
    fn info_access_lines_split_at_the_first_colon() {
        let text = b"OCSP - URI:http://a:80/\nCA Issuers - URI:\"b\\u002c\"\n";
        assert_eq!(
            info_access_entries(text),
            [
                (&b"OCSP - URI"[..], &b"http://a:80/"[..]),
                (&b"CA Issuers - URI"[..], &b"\"b\\u002c\""[..]),
            ]
        );
        assert!(info_access_entries(b"\n").is_empty());
        assert_eq!(info_access_entries(b"a:b"), [(&b"a"[..], &b"b"[..])]);
    }

    #[test]
    fn keys_keep_the_order_of_their_first_appearance() {
        assert_eq!(
            group_by_key([("OU", 1), ("CN", 2), ("OU", 3)]),
            [("OU", vec![1, 3]), ("CN", vec![2])]
        );
    }

    #[test]
    fn many_keys_are_grouped_in_order() {
        let keys: Vec<String> = (0..4000).map(|number| format!("1.2.{number}")).collect();
        let pairs = (0..2).flat_map(|round| {
            (keys.iter().enumerate()).map(move |(number, key)| (key.as_str(), (number, round)))
        });
        let expected: Vec<_> = (keys.iter().enumerate())
            .map(|(number, key)| (key.as_str(), vec![(number, 0), (number, 1)]))
            .collect();
        assert_eq!(group_by_key(pairs), expected);
    }

    #[test]
    fn digests_are_printed_with_colons() {
        assert_eq!(hex_with_colons(&[0x00, 0xab, 0x0f]), b"00:AB:0F");
        assert_eq!(hex_with_colons(&[]), b"");
    }

    #[test]
    fn pem_lines_are_joined_by_newlines() {
        assert_eq!(
            pem_block(b"abcdefgh", 4, true),
            b"-----BEGIN CERTIFICATE-----\nabcd\nefgh\n-----END CERTIFICATE-----\n"
        );
        assert_eq!(
            pem_block(b"abcde", 4, false),
            b"-----BEGIN CERTIFICATE-----\nabcd\ne\n-----END CERTIFICATE-----"
        );
    }
}
