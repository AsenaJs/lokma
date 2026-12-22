//! The crate has no C of its own, so these need the BoringSSL of a build. Its objects are in
//! `build/<profile>/obj/vendor/boringssl`: put them into an archive. What Bun gives BoringSSL and `bun_highway` from C++
//! is needed too: `OPENSSL_system_*`, `OPENSSL_pem_public_base64_*` and `highway_index_of_*`. Then
//! `cargo rustc -p bun_crypto --lib --profile test -- -C link-arg=<archive> -C link-arg=-lstdc++`.
//!
//! The files are Node's. Expected values are of RFC 4231, RFC 5869 and `openssl`.

use bun_boringssl::certificate::is_authority;
use bun_boringssl_sys::{
    BN_prime_checks_for_validation, DerOrPem, DigestCtx, ERR_clear_error, ERR_get_error, EVP_MD,
    EVP_PKEY, EcParamEncoding, HmacCtx, KeyEncryption, OwnedBignum, OwnedX509, PointConversionForm,
    PrimeKind, RSA_F4, RsaPrivateComponents, builtin_curve_nids, cipher_names, hkdf,
};
use bun_core::SensitiveBytes;

use crate::jwk::{self, MemberName, Members};
use crate::key::{
    self, AsymmetricKeyType, KeyInputFormat, KeyObjectData, ParseKeyError, PkEncodingType,
};
use crate::keygen::KeyPairParams;
use crate::sign::{self, MessageSignOptions, RsaSignOptions};
use crate::{cipher, digest, ec, prime, spkac, x509};

macro_rules! fixture {
    ($name:literal) => {
        include_bytes!(concat!("../../test/js/node/test/fixtures/keys/", $name)).as_slice()
    };
}

const PRIVATE_KEYS: [(&[u8], &[u8], AsymmetricKeyType); 11] = [
    (
        fixture!("rsa_private_2048.pem"),
        fixture!("rsa_public_2048.pem"),
        AsymmetricKeyType::Rsa,
    ),
    (
        fixture!("rsa_private_4096.pem"),
        fixture!("rsa_public_4096.pem"),
        AsymmetricKeyType::Rsa,
    ),
    (
        fixture!("ec_p256_private.pem"),
        fixture!("ec_p256_public.pem"),
        AsymmetricKeyType::Ec,
    ),
    (
        fixture!("ec_p384_private.pem"),
        fixture!("ec_p384_public.pem"),
        AsymmetricKeyType::Ec,
    ),
    (
        fixture!("ec_p521_private.pem"),
        fixture!("ec_p521_public.pem"),
        AsymmetricKeyType::Ec,
    ),
    (
        fixture!("ed25519_private.pem"),
        fixture!("ed25519_public.pem"),
        AsymmetricKeyType::Ed25519,
    ),
    (
        fixture!("x25519_private.pem"),
        fixture!("x25519_public.pem"),
        AsymmetricKeyType::X25519,
    ),
    (
        fixture!("ml_dsa_44_private_seed_only.pem"),
        fixture!("ml_dsa_44_public.pem"),
        AsymmetricKeyType::MlDsa44,
    ),
    (
        fixture!("ml_dsa_87_private_seed_only.pem"),
        fixture!("ml_dsa_87_public.pem"),
        AsymmetricKeyType::MlDsa87,
    ),
    (
        fixture!("ml_kem_768_private_seed_only.pem"),
        fixture!("ml_kem_768_public.pem"),
        AsymmetricKeyType::MlKem768,
    ),
    (
        fixture!("ml_kem_1024_private_seed_only.pem"),
        fixture!("ml_kem_1024_public.pem"),
        AsymmetricKeyType::MlKem1024,
    ),
];

fn hex(bytes: &[u8]) -> String {
    bytes.iter().map(|byte| format!("{byte:02x}")).collect()
}

fn unhex(text: &str) -> Vec<u8> {
    (0..text.len())
        .step_by(2)
        .map(|i| u8::from_str_radix(&text[i..i + 2], 16).unwrap())
        .collect()
}

fn number(value: u64) -> OwnedBignum {
    OwnedBignum::from_u64(value).unwrap()
}

fn private(pem: &[u8]) -> KeyObjectData {
    KeyObjectData::Private(key::parse_private(pem, KeyInputFormat::Pem, None).unwrap())
}

fn public(pem: &[u8]) -> KeyObjectData {
    KeyObjectData::Public(key::parse_public_or_private(pem, KeyInputFormat::Pem, None).unwrap())
}

fn pkey(key: &KeyObjectData) -> &EVP_PKEY {
    key.as_asymmetric().unwrap()
}

fn member<'k>(members: &'k Members<'_>, name: MemberName) -> &'k [u8] {
    let found = members.iter().find(|&&(it, _)| it as u8 == name as u8);
    found.and_then(|(_, value)| value.as_bytes()).unwrap()
}

fn has_members(members: &Members<'_>, names: &[MemberName]) -> bool {
    (members.iter().map(|&(it, _)| it as u8)).eq(names.iter().map(|&it| it as u8))
}

const SHA256_ABC: &str = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

fn digest_of(name: &str, data: &[u8]) -> String {
    hex(&digest::by_name(name.as_bytes())
        .unwrap()
        .digest(data.into()))
}

fn sha256() -> &'static EVP_MD {
    digest::by_name(b"sha256").unwrap()
}

#[test]
fn every_listed_digest_computes() {
    assert_eq!(digest::NAMES.len(), 62);
    assert_eq!(digest::NAMES.first(), Some(&"RSA-MD5"));
    assert_eq!(digest::NAMES.last(), Some(&"ssl3-sha1"));
    for name in digest::NAMES {
        let md = digest::by_name(name.as_bytes()).unwrap();
        assert_eq!(digest_of(name, b"abc").len(), 2 * md.size(), "{name}");
    }
}

#[test]
fn names_of_digests() {
    for name in ["sha256", "ShA256", "RSA-SHA256", "sha2-256", "SHA256"] {
        assert_eq!(digest_of(name, b"abc"), SHA256_ABC, "{name}");
    }
    assert_eq!(digest_of("dss1", b"abc"), digest_of("sha1", b"abc"));
    assert_eq!(digest_of("sha128", b"abc"), digest_of("sha1", b"abc"));
    for name in ["Dss1", "nope", "", "shake128", "blake2s256", "sh\u{e4}256"] {
        assert!(digest::by_name(name.as_bytes()).is_none(), "{name}");
    }
}

#[test]
fn a_digest_in_pieces_and_its_copy() {
    let mut context = DigestCtx::new(sha256());
    context.update(b"a"[..].into());
    context.update(b""[..].into());
    let copy = context.clone();
    context.update(b"bc"[..].into());
    assert_eq!(hex(&context.finish()), SHA256_ABC);
    assert_eq!(hex(&copy.finish()), digest_of("sha256", b"a"));
}

#[test]
fn hmac_of_rfc_4231() {
    let mut hmac = HmacCtx::new(sha256(), b"Jefe"[..].into()).unwrap();
    hmac.update(b"what do ya want "[..].into());
    hmac.update(b"for nothing?"[..].into());
    assert_eq!(
        hex(&hmac.finish()),
        "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"
    );
    let empty_key = HmacCtx::new(sha256(), b""[..].into()).unwrap();
    assert_eq!(
        hex(&empty_key.finish()),
        "b613679a0814d9ec772f95d778c35fc5ff1697c493715653c6c712144292c5ad"
    );
}

fn hkdf_sha256(salt: &[u8], info: &[u8], len: usize) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(len);
    let derive =
        |out: bun_core::vec::BorrowedCursor<'_, u8>| hkdf(sha256(), &[0x0b; 22], salt, info, out);
    bun_core::vec::append_with(&mut out, len, derive).then_some(out)
}

#[test]
fn hkdf_of_rfc_5869() {
    let salt = unhex("000102030405060708090a0b0c");
    let info = unhex("f0f1f2f3f4f5f6f7f8f9");
    assert_eq!(
        hex(&hkdf_sha256(&salt, &info, 42).unwrap()),
        "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865"
    );
    let longest = crate::hkdf::max_output_length(sha256());
    assert_eq!(longest, 255 * 32);
    assert!(hkdf_sha256(b"", b"", longest).is_some());
    assert!(hkdf_sha256(b"", b"", longest + 1).is_none());
    ERR_clear_error();
}

#[test]
fn curves() {
    let names: Vec<_> = builtin_curve_nids()
        .filter_map(bun_boringssl_sys::EC_GROUP::from_curve_nid)
        .filter_map(ec::curve_short_name)
        .map(|name| String::from_utf8_lossy(name).into_owned())
        .collect();
    for name in ["prime256v1", "secp224r1", "secp384r1", "secp521r1"] {
        assert!(names.iter().any(|it| it == name), "{name}");
    }
    assert_eq!(
        ec::curve_nid_from_name(b"P-256"),
        ec::curve_nid_from_short_name(b"prime256v1")
    );
    assert_eq!(ec::curve_nid_from_short_name(b"P-256"), None);
    assert_eq!(ec::curve_nid_from_name(b"nope"), None);
    assert_eq!(ec::curve_nid_from_name(&[b'a'; 200]), None);
}

#[test]
fn ciphers() {
    let names = cipher_names();
    assert!(names.contains(&&b"aes-256-gcm"[..]));
    let gcm = cipher::by_name(b"aes-128-gcm").unwrap();
    assert_eq!((gcm.nid(), cipher::mode_label(gcm)), (895, "gcm"));
    assert_eq!(
        (gcm.key_length(), gcm.iv_length(), gcm.block_size()),
        (16, 12, 1)
    );
    assert_eq!(cipher::by_name(b"AES256").unwrap().nid(), 427);
    let ecb = cipher::by_name(b"aes-128-ecb").unwrap();
    assert_eq!(
        (cipher::expected_iv_length(ecb), cipher::mode_label(ecb)),
        (0, "ecb")
    );
    assert!(cipher::by_name(b"nope").is_none());
    assert!(cipher::by_name(b"").is_none());
}

#[test]
fn primes() {
    let checks = BN_prime_checks_for_validation;
    for (candidate, is) in [(0, false), (1, false), (2, true), (3, true), (4, false)] {
        let found = prime::is_prime(&number(candidate), checks, || true);
        assert_eq!(found, Some(is), "{candidate}");
    }
    let mersenne = 2_147_483_647;
    assert_eq!(prime::is_prime(&number(mersenne), 0, || true), Some(true));
    assert_eq!(
        prime::is_prime(&number(mersenne * 3), 0, || true),
        Some(false)
    );

    let made = prime::generate(96, PrimeKind::Any, None, None, || true).unwrap();
    assert_eq!(made.num_bits(), 96);
    assert_eq!(prime::is_prime(&made, 0, || true), Some(true));
    let (add, rem) = (number(12), number(11));
    let made = prime::generate(32, PrimeKind::Any, Some(&add), Some(&rem), || true).unwrap();
    assert_eq!(made.to_u64().unwrap() % 12, 11);
    let made = prime::generate(3, PrimeKind::Safe, None, None, || true).unwrap();
    assert_eq!(made.to_u64(), Some(7));
}

#[test]
fn a_prime_that_cannot_be_made_says_why() {
    for (bits, kind) in [
        (1, PrimeKind::Any),
        (2, PrimeKind::Safe),
        (4, PrimeKind::Safe),
        (5, PrimeKind::Safe),
    ] {
        ERR_clear_error();
        assert!(prime::generate(bits, kind, None, None, || true).is_none());
        assert_ne!(ERR_get_error(), 0, "{bits}");
    }
    let mut asked = 0;
    let given_up = prime::generate(512, PrimeKind::Any, None, None, || {
        asked += 1;
        false
    });
    assert!(given_up.is_none() && asked > 0);
    ERR_clear_error();
}

#[test]
fn spkac_of_nodes_fixture() {
    let valid = fixture!("rsa_spkac.spkac");
    let challenge = spkac::export_challenge(valid.into()).unwrap();
    assert_eq!(&*challenge, b"this-is-a-challenge");
    let pem = spkac::export_public_key(valid.into()).unwrap();
    assert!(pem.starts_with(b"-----BEGIN PUBLIC KEY-----\nMIIBIjANBgkqhkiG9w0BAQEF"));
    for input in [&b""[..], b"  \n", b"not base64 at all"] {
        assert!(!spkac::verify(input.into()));
        assert!(spkac::export_challenge(input.into()).is_none());
        assert!(spkac::export_public_key(input.into()).is_none());
    }
}

#[test]
fn keys_keep_their_encoding() {
    for (private_pem, public_pem, key_type) in PRIVATE_KEYS {
        let name = key_type.name();
        let (private, public) = (private(private_pem), public(public_pem));
        assert!(private.asymmetric_key_type() == Some(key_type), "{name}");
        assert!(public.asymmetric_key_type() == Some(key_type), "{name}");
        assert!(private != public, "{name}");
        assert!(pkey(&private).public_eq(pkey(&public)), "{name}");

        let spki = key::write_public(pkey(&private), DerOrPem::Pem, PkEncodingType::Spki);
        assert_eq!(&*spki.unwrap(), public_pem, "{name}");
        let pkcs8 = |format| {
            key::write_private(pkey(&private), format, PkEncodingType::Pkcs8, None).unwrap()
        };
        let der = pkcs8(DerOrPem::Der);
        let again =
            key::parse_private(&der, KeyInputFormat::Der(PkEncodingType::Pkcs8), None).unwrap();
        assert!(KeyObjectData::Private(again) == private, "{name}");
        let again = key::parse_private(&pkcs8(DerOrPem::Pem), KeyInputFormat::Pem, None).unwrap();
        assert!(KeyObjectData::Private(again) == private, "{name}");

        let derived = public_of(private_pem);
        assert!(derived == public, "{name}");
    }
}

fn public_of(private_pem: &[u8]) -> KeyObjectData {
    let key = key::parse_public_or_private(private_pem, KeyInputFormat::Pem, None).unwrap();
    KeyObjectData::Public(key.copy_public().unwrap())
}

#[test]
fn rsa_as_pkcs1_and_pkcs8() {
    let rsa = private(fixture!("rsa_private.pem"));
    assert!(rsa == private(fixture!("rsa_private_pkcs8.pem")));
    let write = |encoding| key::write_private(pkey(&rsa), DerOrPem::Pem, encoding, None).unwrap();
    assert_eq!(&*write(PkEncodingType::Pkcs1), fixture!("rsa_private.pem"));
    assert_eq!(
        &*write(PkEncodingType::Pkcs8),
        fixture!("rsa_private_pkcs8.pem")
    );
    let der = key::write_public(pkey(&rsa), DerOrPem::Der, PkEncodingType::Pkcs1).unwrap();
    let format = KeyInputFormat::Der(PkEncodingType::Pkcs1);
    let read = key::parse_public_or_private(&der, format, None).unwrap();
    assert!(KeyObjectData::Public(read) == public(fixture!("rsa_public.pem")));
    let der = key::write_private(pkey(&rsa), DerOrPem::Der, PkEncodingType::Pkcs1, None).unwrap();
    let read = key::parse_public_or_private(&der, format, None).unwrap();
    assert!(KeyObjectData::Private(read) == rsa);
}

#[test]
fn ec_as_sec1() {
    let key = private(fixture!("ec_p256_private.pem"));
    let der = key::write_private(pkey(&key), DerOrPem::Der, PkEncodingType::Sec1, None).unwrap();
    let format = KeyInputFormat::Der(PkEncodingType::Sec1);
    let read = key::parse_private(&der, format, None).unwrap();
    assert!(KeyObjectData::Private(read) == key);
    let pem = key::write_private(pkey(&key), DerOrPem::Pem, PkEncodingType::Sec1, None).unwrap();
    assert!(pem.starts_with(b"-----BEGIN EC "));
    assert!(private(&pem) == key);
    let rsa = private(fixture!("rsa_private.pem"));
    assert!(key::write_private(pkey(&rsa), DerOrPem::Der, PkEncodingType::Sec1, None).is_err());
}

#[test]
fn passphrases() {
    let encrypted = fixture!("rsa_private_encrypted.pem");
    let read = |passphrase| key::parse_private(encrypted, KeyInputFormat::Pem, passphrase);
    let key = KeyObjectData::Private(read(Some(b"password")).unwrap());
    assert!(key == private(fixture!("rsa_private.pem")));
    assert!(matches!(read(None), Err(ParseKeyError::NeedsPassphrase)));
    let wrong = match read(Some(b"wrong")) {
        Err(ParseKeyError::Openssl(error)) => error.errors.details().unwrap().code,
        _ => panic!("a wrong passphrase is an error of BoringSSL"),
    };
    assert_eq!(String::from_utf8_lossy(&wrong), "ERR_OSSL_BAD_DECRYPT");

    let encryption = || KeyEncryption {
        cipher: cipher::by_name(b"aes-256-cbc").unwrap(),
        passphrase: SensitiveBytes::try_copy(&b"secret"[..]).unwrap(),
    };
    for encoding in [PkEncodingType::Pkcs8, PkEncodingType::Pkcs1] {
        let pem =
            key::write_private(pkey(&key), DerOrPem::Pem, encoding, Some(&encryption())).unwrap();
        let read = |passphrase| key::parse_private(&pem, KeyInputFormat::Pem, passphrase);
        assert!(KeyObjectData::Private(read(Some(b"secret")).unwrap()) == key);
        assert!(matches!(read(None), Err(ParseKeyError::NeedsPassphrase)));
    }
    let der = key::write_private(
        pkey(&key),
        DerOrPem::Der,
        PkEncodingType::Pkcs8,
        Some(&encryption()),
    );
    let (der, format) = (der.unwrap(), KeyInputFormat::Der(PkEncodingType::Pkcs8));
    let read = key::parse_private(&der, format, Some(b"secret")).unwrap();
    assert!(KeyObjectData::Private(read) == key);
    assert!(key::parse_private(&der, format, Some(b"wrong")).is_err());
}

#[test]
fn what_is_no_key() {
    for input in [
        &b""[..],
        b"text",
        fixture!("ed25519_private.pem").split_at(60).0,
        fixture!("rsa_public.pem"),
    ] {
        assert!(key::parse_private(input, KeyInputFormat::Pem, None).is_err());
        for encoding in [
            PkEncodingType::Pkcs1,
            PkEncodingType::Pkcs8,
            PkEncodingType::Spki,
            PkEncodingType::Sec1,
        ] {
            let format = KeyInputFormat::Der(encoding);
            assert!(key::parse_private(input, format, None).is_err());
            assert!(key::parse_public_or_private(input, format, None).is_err());
        }
        assert_eq!(ERR_get_error(), 0);
    }
}

#[test]
fn a_public_key_out_of_a_certificate() {
    let certificate = fixture!("agent1-cert.pem");
    assert!(public(certificate) == public_of(fixture!("agent1-key.pem")));
    let certificate = x509::parse(certificate.into()).unwrap();
    let agent = private(fixture!("agent1-key.pem"));
    assert!(certificate.check_private_key(pkey(&agent)));
    let ca = x509::parse(fixture!("ca1-cert.pem").into()).unwrap();
    assert!(certificate.is_issued_by(&ca) && !ca.is_issued_by(&certificate));
    assert!(certificate.verify(ca.public_key().unwrap()));
    assert!(!certificate.verify(certificate.public_key().unwrap()));
    assert!(is_authority(&ca) && !is_authority(&certificate));
    let again = OwnedX509::from_pem((&*certificate.to_pem().unwrap()).into()).unwrap();
    assert_eq!(
        again.digest(sha256()).unwrap()[..],
        certificate.digest(sha256()).unwrap()[..]
    );
    assert!(x509::parse(b"text"[..].into()).is_err());
    assert_eq!(
        x509::signature_algorithm_oid(&certificate).unwrap(),
        b"1.2.840.113549.1.1.11"
    );
    let subject = x509::print_name_multiline(certificate.subject_name()).unwrap();
    assert!(
        subject.starts_with(b"C=US\nST=CA\nL=SF\nO=Joyent\n"),
        "{}",
        String::from_utf8_lossy(&subject)
    );
}

#[test]
fn json_web_keys() {
    use MemberName::{Crv, D, Dp, Dq, E, K, Kty, N, P, Priv, Pub, Q, Qi, X, Y};
    let rsa = private(fixture!("rsa_private_2048.pem"));
    let members = jwk::export(&rsa).unwrap();
    assert!(has_members(&members, &[Kty, N, E, D, P, Q, Dp, Dq, Qi]));
    assert_eq!(member(&members, E), [1, 0, 1]);
    let of = |name| member(&members, name);
    let components = || RsaPrivateComponents {
        d: of(D),
        p: of(P),
        q: of(Q),
        dp: of(Dp),
        dq: of(Dq),
        qi: of(Qi),
    };
    assert!(jwk::import_rsa(of(N), of(E), Some(components())) == Some(rsa.clone()));
    let public_rsa = public(fixture!("rsa_public_2048.pem"));
    assert!(jwk::import_rsa(of(N), of(E), None) == Some(public_rsa));
    assert!(jwk::import_rsa(b"", of(E), Some(components())).is_none());

    let ec_key = private(fixture!("ec_p521_private.pem"));
    let members = jwk::export(&ec_key).unwrap();
    assert!(has_members(&members, &[Kty, X, Y, Crv, D]));
    let of = |name| member(&members, name);
    assert_eq!((of(X).len(), of(Y).len(), of(D).len()), (66, 66, 66));
    let nid = ec::curve_nid_from_name(b"P-521").unwrap();
    assert!(jwk::import_ec(nid, of(X), of(Y), Some(of(D))) == Some(ec_key.clone()));
    assert!(jwk::import_ec(nid, of(Y), of(X), None).is_none());
    assert!(jwk::import_ec(nid, of(X), of(Y), Some(&[1])).is_none());

    for (pem, _, key_type) in PRIVATE_KEYS {
        if !key_type.is_okp() && !key_type.is_pqc() {
            continue;
        }
        let key = private(pem);
        let members = jwk::export(&key).unwrap();
        let (public_name, private_name) = match key_type.is_pqc() {
            true => (Pub, Priv),
            false => (X, D),
        };
        let (x, d) = (
            member(&members, public_name),
            member(&members, private_name),
        );
        assert!(jwk::import_okp_or_akp(key_type, x, Some(d)) == Some(key.clone()));
        let mut other = x.to_vec();
        other[0] ^= 1;
        assert!(jwk::import_okp_or_akp(key_type, &other, Some(d)).is_none());
    }

    let secret = KeyObjectData::new_secret(SensitiveBytes::try_copy(&b"abc"[..]).unwrap());
    assert_eq!(member(&jwk::export(&secret).unwrap(), K), b"abc");
    assert!(jwk::export(&private(fixture!("dsa_private.pem"))).is_err());
}

#[test]
fn raw_keys() {
    for (pem, _, key_type) in PRIVATE_KEYS {
        let key = private(pem);
        let name = key_type.name();
        let public = key::export_raw_public(pkey(&key), PointConversionForm::Uncompressed);
        if key_type == AsymmetricKeyType::Rsa {
            assert!(public.is_err() && key::export_raw_private(pkey(&key)).is_err());
            continue;
        }
        let public = public.unwrap();
        if key_type == AsymmetricKeyType::Ec {
            let nid = pkey(&key).ec_key().unwrap().group().curve_nid();
            let compressed =
                key::export_raw_public(pkey(&key), PointConversionForm::Compressed).unwrap();
            assert_eq!((public[0], compressed.len()), (4, public.len() / 2 + 1));
            for point in [public, compressed] {
                let read = ec::import_raw_public(nid, &point).unwrap();
                assert!(read.public_eq(pkey(&key)));
            }
            let scalar = key::export_raw_private(pkey(&key)).unwrap();
            let read = ec::import_raw_private(nid, &scalar).unwrap();
            assert!(KeyObjectData::Private(read) == key);
            assert!(ec::import_raw_private(nid, &scalar[1..]).is_none());
            continue;
        }
        assert!(
            key_type
                .import_raw_public(&public)
                .unwrap()
                .public_eq(pkey(&key)),
            "{name}"
        );
        assert!(key_type.import_raw_public(&public[1..]).is_none(), "{name}");
        let bytes = match key_type.is_pqc() {
            true => key::export_raw_seed(pkey(&key)),
            false => key::export_raw_private(pkey(&key)),
        };
        let read = key_type
            .import_raw_private_or_seed(&bytes.unwrap())
            .unwrap();
        assert!(KeyObjectData::Private(read) == key, "{name}");
    }
    ERR_clear_error();
}

#[test]
fn signatures() {
    let walrus = b"I AM THE WALRUS";
    let options = MessageSignOptions {
        md: Some(sha256()),
        ..Default::default()
    };
    let key = private(fixture!("rsa_private_b.pem"));
    let expected = fixture!("I_AM_THE_WALRUS_sha256_signature_signedby_rsa_private_b.sha256");
    assert_eq!(
        sign::sign_message(pkey(&key), options, walrus).unwrap(),
        expected
    );
    let mut context = DigestCtx::new(sha256());
    context.update(walrus[..].into());
    let copy = context.clone();
    let rsa_options = RsaSignOptions::default();
    assert_eq!(
        sign::sign_digest(pkey(&key), rsa_options, context).unwrap(),
        expected
    );
    let public_key = public(fixture!("rsa_public_b.pem"));
    let verified = sign::verify_digest(pkey(&public_key), rsa_options, expected, copy);
    assert!(verified.unwrap());

    for (pem, public_pem, key_type) in PRIVATE_KEYS {
        let (key, public_key) = (private(pem), public(public_pem));
        let options = match key_type {
            AsymmetricKeyType::Rsa | AsymmetricKeyType::Ec => options,
            _ if sign::is_one_shot(pkey(&key)) => MessageSignOptions::default(),
            _ => continue,
        };
        let name = key_type.name();
        let signature = sign::sign_message(pkey(&key), options, walrus).unwrap();
        let verify = |signature: &[u8], message: &[u8]| {
            sign::verify_message(pkey(&public_key), options, signature, message)
        };
        assert_eq!(verify(&signature, walrus), Some(true), "{name}");
        assert_eq!(verify(&signature, b"I AM"), Some(false), "{name}");
        assert_eq!(verify(b"", walrus), Some(false), "{name}");
        if key_type == AsymmetricKeyType::Ec {
            let size = sign::bytes_of_rs(pkey(&key)).unwrap();
            let p1363 = sign::der_to_p1363(&signature, size).unwrap();
            assert_eq!(p1363.len(), 2 * size);
            assert_eq!(&*sign::p1363_to_der(&p1363, size).unwrap(), &signature[..]);
            assert!(sign::p1363_to_der(&p1363[1..], size).is_none());
        }
    }
    ERR_clear_error();
}

#[test]
fn generated_keys() {
    let p256 = ec::curve_nid_from_name(b"P-256").unwrap();
    for (params, key_type) in [
        (
            KeyPairParams::Rsa {
                modulus_bits: 1024,
                exponent: RSA_F4,
            },
            AsymmetricKeyType::Rsa,
        ),
        (
            KeyPairParams::Rsa {
                modulus_bits: 1024,
                exponent: 3,
            },
            AsymmetricKeyType::Rsa,
        ),
        (
            KeyPairParams::Ec {
                nid: p256,
                param_encoding: EcParamEncoding::Named,
            },
            AsymmetricKeyType::Ec,
        ),
        (
            KeyPairParams::Named(AsymmetricKeyType::X25519),
            AsymmetricKeyType::X25519,
        ),
        (
            KeyPairParams::Named(AsymmetricKeyType::MlDsa65),
            AsymmetricKeyType::MlDsa65,
        ),
    ] {
        let key = params.generate().unwrap();
        assert!(AsymmetricKeyType::from_pkey(&key) == Some(key_type));
        let pem = key::write_private(&key, DerOrPem::Pem, PkEncodingType::Pkcs8, None).unwrap();
        assert!(private(&pem) == KeyObjectData::Private(key));
    }
    assert!(KeyPairParams::Unsupported.generate().is_none());
    assert_ne!(ERR_get_error(), 0);
    let (a, b) = (
        KeyObjectData::generate_secret(32).unwrap(),
        KeyObjectData::generate_secret(32).unwrap(),
    );
    assert!(a != b && a == a.clone());
}
