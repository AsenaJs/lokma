//! The expected errors are those of `src/jsc/bindings/webcrypto`, as `bun` 1.5.0 reports them. Known answers are of RFC 3394,
//! 4231, 5869, 7748, 8032 and 8439, and of `bun` 1.5.0.
//!
//! These need BoringSSL, see `crate::tests`.

use bun_boringssl_sys::CipherDirection;
use bun_core::SensitiveBytes;

use super::*;
use crate::ec::NamedCurve;
use crate::key::KeyObjectData;
use crate::sign::SignMode;

use Algorithm::*;
use KeyUsage::*;

mod jwk;

type Expect = Option<(&'static str, &'static str, bool)>;

const OK: Expect = None;
const OPERATION: Expect = operation("The operation failed for an operation-specific reason");
const UNSUPPORTED: Expect = not_supported("The algorithm is not supported");
const INVALID_ACCESS: Expect = access("The requested operation is not valid for the provided key");
const GENERIC_DATA: Expect = data("Data provided to an operation does not meet requirements");
const INVALID_KEY: Expect = data("Invalid keyData");
const INVALID_KEY_WITH_CAUSE: Expect = Some(("DataError", "Invalid keyData", true));
const INVALID_KEY_TYPE: Expect = data("Invalid key type");
const UNRECOGNIZED: Expect = not_supported("Unrecognized algorithm name");

const fn operation(message: &'static str) -> Expect {
    Some(("OperationError", message, false))
}

const fn not_supported(message: &'static str) -> Expect {
    Some(("NotSupportedError", message, false))
}

const fn access(message: &'static str) -> Expect {
    Some(("InvalidAccessError", message, false))
}

const fn data(message: &'static str) -> Expect {
    Some(("DataError", message, false))
}

const fn syntax(message: &'static str) -> Expect {
    Some(("SyntaxError", message, false))
}

const EMPTY_PRIVATE: Expect = syntax("Usages cannot be empty when importing a private key.");
const EMPTY_SECRET: Expect = syntax("Usages cannot be empty when importing a secret key.");

#[derive(Default)]
struct Table {
    total: usize,
    failures: Vec<std::string::String>,
}

impl Table {
    fn row<T>(&mut self, name: impl core::fmt::Display, result: Result<T>, expected: Expect) {
        self.total += 1;
        let got = result.err().map(|error| {
            (
                format!("{:?}", error.kind),
                error.message.into_owned(),
                error.cause.is_some(),
            )
        });
        let got_refs = got.as_ref().map(|(k, m, c)| (k.as_str(), m.as_str(), *c));
        if got_refs != expected {
            self.failures
                .push(format!("{name}: {got:?}, expected {expected:?}"));
        }
    }
}

fn say(device: &str, line: std::fmt::Arguments<'_>) {
    use std::io::Write as _;
    let stream = std::fs::OpenOptions::new().append(true).open(device);
    stream
        .and_then(|mut stream| writeln!(stream, "{line}"))
        .expect("cannot write");
}

impl Drop for Table {
    fn drop(&mut self) {
        say(
            "/dev/stdout",
            format_args!(
                "table of {} cases, {} failed",
                self.total,
                self.failures.len()
            ),
        );
        if !std::thread::panicking() {
            assert!(
                self.failures.is_empty(),
                "{} of {} cases failed:\n{}",
                self.failures.len(),
                self.total,
                self.failures.join("\n")
            );
        }
    }
}

fn hex(text: &str) -> Vec<u8> {
    (0..text.len() / 2)
        .map(|i| u8::from_str_radix(&text[2 * i..2 * i + 2], 16).unwrap())
        .collect()
}

fn secret_bytes(bytes: &[u8]) -> SensitiveBytes {
    SensitiveBytes::try_copy(bytes).unwrap()
}

fn with(identifier: Algorithm, params: Params) -> NormalizedAlgorithm {
    NormalizedAlgorithm { identifier, params }
}

fn plain(identifier: Algorithm) -> NormalizedAlgorithm {
    with(identifier, Params::None)
}

fn ec(identifier: Algorithm, named_curve: NamedCurve) -> NormalizedAlgorithm {
    with(
        identifier,
        Params::EcKey {
            named_curve: Some(named_curve),
        },
    )
}

fn hmac(length: Option<u32>) -> NormalizedAlgorithm {
    with(
        Hmac,
        Params::HmacImport {
            hash: HashAlgorithm::Sha256,
            length,
        },
    )
}

fn import_params(identifier: Algorithm) -> NormalizedAlgorithm {
    match identifier.key_class() {
        KeyClass::Rsa => with(
            identifier,
            Params::RsaHashedImport {
                hash: HashAlgorithm::Sha256,
            },
        ),
        KeyClass::Ec => ec(identifier, NamedCurve::P256),
        KeyClass::Hmac => hmac(None),
        _ => plain(identifier),
    }
}

fn generate_params(identifier: Algorithm) -> NormalizedAlgorithm {
    match identifier.key_class() {
        KeyClass::Rsa => rsa_generate(identifier, 1024, &[1, 0, 1]),
        KeyClass::Ec => ec(identifier, NamedCurve::P256),
        KeyClass::Aes => with(identifier, Params::AesKey { length: 128 }),
        KeyClass::Hmac => hmac_generate(HashAlgorithm::Sha256, None),
        _ => plain(identifier),
    }
}

fn rsa_generate(
    identifier: Algorithm,
    modulus_length: u32,
    exponent: &[u8],
) -> NormalizedAlgorithm {
    with(
        identifier,
        Params::RsaHashedKeyGen {
            modulus_length,
            public_exponent: secret_bytes(exponent),
            hash: HashAlgorithm::Sha256,
        },
    )
}

fn hmac_generate(hash: HashAlgorithm, length: Option<u32>) -> NormalizedAlgorithm {
    with(Hmac, Params::HmacKeyGen { hash, length })
}

fn all_usages(identifier: Algorithm) -> KeyUsages {
    let allowed = identifier.allowed_usages();
    allowed.public | allowed.private_or_secret
}

fn generate(
    normalized: &NormalizedAlgorithm,
    is_extractable: bool,
    usages: KeyUsages,
) -> Result<GeneratedKey> {
    GenerateKeyOperation::new(normalized, is_extractable, usages)?.run()
}

fn pair_of(normalized: &NormalizedAlgorithm) -> (CryptoKey, CryptoKey) {
    match generate(normalized, true, all_usages(normalized.identifier)).unwrap() {
        GeneratedKey::Pair { public, private } => (public, private),
        GeneratedKey::Secret(_) => panic!(),
    }
}

fn pair(identifier: Algorithm) -> (CryptoKey, CryptoKey) {
    pair_of(&generate_params(identifier))
}

fn secret(identifier: Algorithm) -> CryptoKey {
    match generate(&generate_params(identifier), true, all_usages(identifier)).unwrap() {
        GeneratedKey::Secret(key) => key,
        GeneratedKey::Pair { .. } => panic!(),
    }
}

fn import(
    format: KeyFormat,
    bytes: &[u8],
    normalized: &NormalizedAlgorithm,
    is_extractable: bool,
    usages: KeyUsages,
) -> Result<CryptoKey> {
    import_key(
        KeyData::Bytes(format, bytes.into()),
        normalized,
        is_extractable,
        usages,
    )
}

fn export(format: KeyFormat, key: &CryptoKey) -> Vec<u8> {
    match export_key(format, key).unwrap() {
        ExportedKey::Bytes(bytes) => bytes.to_vec(),
        ExportedKey::Jwk(_) => panic!(),
    }
}

fn none() -> KeyUsages {
    KeyUsages::empty()
}

fn cipher(
    direction: CipherDirection,
    normalized: NormalizedAlgorithm,
    key: &CryptoKey,
    data: &[u8],
) -> Result<SensitiveBytes> {
    CipherOperation::new(direction, normalized, key, data.len())?.run(data)
}

fn ctr(counter: &[u8], length: u8) -> NormalizedAlgorithm {
    with(
        AesCtr,
        Params::AesCtr {
            counter: secret_bytes(counter),
            length,
        },
    )
}

fn iv(identifier: Algorithm, iv: &[u8]) -> NormalizedAlgorithm {
    with(
        identifier,
        Params::AesCbcOrCfb {
            iv: secret_bytes(iv),
        },
    )
}

fn aead(
    identifier: Algorithm,
    iv: &[u8],
    additional_data: &[u8],
    tag_length: Option<u8>,
) -> NormalizedAlgorithm {
    with(
        identifier,
        Params::Aead {
            additional_data: secret_bytes(additional_data),
            iv: secret_bytes(iv),
            tag_length,
        },
    )
}

fn oaep() -> NormalizedAlgorithm {
    with(
        RsaOaep,
        Params::RsaOaep {
            label: SensitiveBytes::default(),
        },
    )
}

#[test]
fn zero_iterations_are_found_by_the_job() {
    let key = kdf_key(Pbkdf2, &[0; 4]);
    for length in [0, 128] {
        let operation = DeriveBitsOperation::new(pbkdf2(0), &key, Some(length)).unwrap();
        assert!(operation.run().is_err(), "length {length}");
    }
}

#[test]
fn gcm_decryption_shorter_than_the_tag_is_refused_before_it_runs() {
    let key = secret(AesGcm);
    for (tag_length, data_len, is_refused) in [
        (None, 3, true),
        (None, 15, true),
        (None, 16, false),
        (Some(96), 11, true),
        (Some(96), 12, false),
    ] {
        let normalized = aead(AesGcm, &[0; 12], &[], tag_length);
        let operation = CipherOperation::new(CipherDirection::Decrypt, normalized, &key, data_len);
        assert_eq!(operation.is_err(), is_refused, "{tag_length:?} {data_len}");
    }
}

#[test]
fn cipher_errors() {
    use CipherDirection::{Decrypt as Dec, Encrypt as Enc};
    const IV16: Expect = operation("algorithm.iv must contain exactly 16 bytes");
    const IV12: Expect = operation("algorithm.iv must contain exactly 12 bytes");
    let mut table = Table::default();

    let key = secret(AesCtr);
    for direction in [Enc, Dec] {
        for (name, counter, length, expected) in [
            ("length 0", 16, 0, OPERATION),
            ("length 129", 16, 129, OPERATION),
            ("length 255", 16, 255, OPERATION),
            ("length 128", 16, 128, OK),
            ("counter 15", 15, 64, OPERATION),
            ("counter 17", 17, 64, OPERATION),
            ("counter 0", 0, 64, OPERATION),
        ] {
            let normalized = ctr(&vec![0; counter], length);
            table.row(
                format_args!("AES-CTR {name}"),
                cipher(direction, normalized, &key, &[0; 4]),
                expected,
            );
        }
    }
    table.row(
        "AES-CTR all blocks of a 1-bit counter",
        cipher(Enc, ctr(&[0; 16], 1), &key, &[0; 32]),
        OK,
    );
    table.row(
        "AES-CTR repeated counter",
        cipher(Enc, ctr(&[0; 16], 1), &key, &[0; 33]),
        OPERATION,
    );

    for identifier in [AesCbc, AesCfb] {
        let key = secret(identifier);
        for length in [0, 15, 17] {
            for direction in [Enc, Dec] {
                let normalized = iv(identifier, &vec![0; length]);
                table.row(
                    format_args!("{} iv {length}", identifier.name()),
                    cipher(direction, normalized, &key, &[0; 4]),
                    IV16,
                );
            }
        }
    }
    let usages = all_usages(AesCbc);
    let key = import(KeyFormat::Raw, &[0; 16], &plain(AesCbc), true, usages).unwrap();
    for (name, data) in [
        ("short", &[0; 4][..]),
        ("empty", &[]),
        ("padding", &[0; 16]),
    ] {
        table.row(
            format_args!("AES-CBC decrypt {name}"),
            cipher(Dec, iv(AesCbc, &[0; 16]), &key, data),
            OPERATION,
        );
    }
    let key = secret(AesCfb);
    table.row(
        "AES-CFB-8 decrypt nothing",
        cipher(Dec, iv(AesCfb, &[0; 16]), &key, &[]),
        OK,
    );

    let key = secret(AesGcm);
    for (tag_length, message) in [
        (0, "0 is not a valid AES-GCM tag length"),
        (8, "8 is not a valid AES-GCM tag length"),
        (33, "33 is not a valid AES-GCM tag length"),
        (129, "129 is not a valid AES-GCM tag length"),
    ] {
        for direction in [Enc, Dec] {
            let normalized = aead(AesGcm, &[0; 12], &[], Some(tag_length));
            table.row(
                format_args!("AES-GCM tag {tag_length}"),
                cipher(direction, normalized, &key, &[0; 4]),
                operation(message),
            );
        }
    }
    for (name, direction, iv_length, tag_length, data, expected) in [
        ("tag 32", Enc, 12, Some(32), 4, OK),
        ("tag 128", Enc, 12, Some(128), 4, OK),
        ("iv 0", Enc, 0, None, 4, OPERATION),
        ("iv 0 decrypt", Dec, 0, None, 20, OPERATION),
        ("iv 1", Enc, 1, None, 4, OK),
        ("iv 16", Enc, 16, None, 4, OK),
        ("iv 128", Enc, 128, None, 4, OK),
        ("bad tag", Dec, 12, None, 20, OPERATION),
        ("shorter than the tag", Dec, 12, None, 4, OPERATION),
        ("nothing", Dec, 12, None, 0, OPERATION),
    ] {
        let normalized = aead(AesGcm, &vec![0; iv_length], &[], tag_length);
        table.row(
            format_args!("AES-GCM {name}"),
            cipher(direction, normalized, &key, &vec![0; data]),
            expected,
        );
    }

    let key = secret(ChaCha20Poly1305);
    for direction in [Enc, Dec] {
        for (iv_length, tag_length, expected) in [
            (8, None, IV12),
            (0, None, IV12),
            (24, None, IV12),
            (
                12,
                Some(96),
                operation("96 is not a valid ChaCha20-Poly1305 tag length"),
            ),
            (
                12,
                Some(0),
                operation("0 is not a valid ChaCha20-Poly1305 tag length"),
            ),
            (
                8,
                Some(96),
                operation("96 is not a valid ChaCha20-Poly1305 tag length"),
            ),
        ] {
            let normalized = aead(ChaCha20Poly1305, &vec![0; iv_length], &[], tag_length);
            table.row(
                format_args!("ChaCha20-Poly1305 iv {iv_length} tag {tag_length:?}"),
                cipher(direction, normalized, &key, &[0; 3]),
                expected,
            );
        }
    }
    for length in [3, 32] {
        let normalized = aead(ChaCha20Poly1305, &[0; 12], &[], None);
        table.row(
            format_args!("ChaCha20-Poly1305 decrypt {length} bytes"),
            cipher(Dec, normalized, &key, &vec![0; length]),
            OPERATION,
        );
    }

    let (public, private) = pair(RsaOaep);
    table.row(
        "RSA-OAEP encrypt with a private key",
        cipher(Enc, oaep(), &private, &[0; 4]),
        INVALID_ACCESS,
    );
    table.row(
        "RSA-OAEP decrypt with a public key",
        cipher(Dec, oaep(), &public, &[0; 128]),
        INVALID_ACCESS,
    );
    table.row(
        "RSA-OAEP too long",
        cipher(Enc, oaep(), &public, &[0; 100]),
        OPERATION,
    );
    for length in [0, 128] {
        table.row(
            format_args!("RSA-OAEP decrypt {length} bytes"),
            cipher(Dec, oaep(), &private, &vec![0; length]),
            OPERATION,
        );
    }

    let key = secret(AesKw);
    for (length, expected) in [(0, OPERATION), (8, OPERATION), (12, OPERATION), (16, OK)] {
        table.row(
            format_args!("AES-KW wrap {length}"),
            cipher(Enc, plain(AesKw), &key, &vec![0; length]),
            expected,
        );
    }
    for length in [0, 7, 8, 16, 24] {
        table.row(
            format_args!("AES-KW unwrap {length}"),
            cipher(Dec, plain(AesKw), &key, &vec![0; length]),
            OPERATION,
        );
    }

    table.row("data length", check_data_length(MAX_BUFFER_LENGTH), OK);
    table.row(
        "data too long",
        check_data_length(MAX_BUFFER_LENGTH + 1),
        operation("Input data is too large"),
    );
}

#[test]
fn generate_key_errors() {
    const EMPTY: Expect = syntax("Usages cannot be empty when creating a key.");
    const EC_USAGE: Expect = syntax("A required parameter was missing or out-of-range");
    const RSA_USAGE: Expect = syntax("Unsupported key usage for a RSA key");
    const AES_USAGE: Expect = syntax("Unsupported key usage for an AES key");
    let mut table = Table::default();

    for (identifier, expected) in [
        (RsassaPkcs1V15, RSA_USAGE),
        (RsaPss, RSA_USAGE),
        (RsaOaep, RSA_USAGE),
        (Ecdsa, EC_USAGE),
        (Ecdh, EC_USAGE),
        (AesCtr, AES_USAGE),
        (AesCbc, AES_USAGE),
        (AesGcm, AES_USAGE),
        (AesCfb, AES_USAGE),
        (AesKw, AES_USAGE),
        (Hmac, syntax("Unsupported key usage for an HMAC key")),
        (Ed25519, EC_USAGE),
        (X25519, EC_USAGE),
        (
            ChaCha20Poly1305,
            syntax("Unsupported key usage for a ChaCha20-Poly1305 key"),
        ),
        (
            MlDsa44,
            syntax("Unsupported key usage for an ML-DSA-44 key"),
        ),
        (
            MlDsa65,
            syntax("Unsupported key usage for an ML-DSA-65 key"),
        ),
        (
            MlDsa87,
            syntax("Unsupported key usage for an ML-DSA-87 key"),
        ),
        (
            MlKem768,
            syntax("Unsupported key usage for an ML-KEM-768 key"),
        ),
        (
            MlKem1024,
            syntax("Unsupported key usage for an ML-KEM-1024 key"),
        ),
    ] {
        let name = identifier.name();
        let normalized = generate_params(identifier);
        table.row(
            format_args!("{name} bad usage"),
            generate(&normalized, true, KeyUsages::all()),
            expected,
        );
        table.row(
            format_args!("{name} no usage"),
            generate(&normalized, true, none()),
            EMPTY,
        );
    }

    for identifier in [Ecdsa, Ecdh] {
        let unknown = with(identifier, Params::EcKey { named_curve: None });
        let name = identifier.name();
        table.row(
            format_args!("{name} unknown curve"),
            generate(&unknown, true, all_usages(identifier)),
            UNSUPPORTED,
        );
        table.row(
            format_args!("{name} unknown curve, no usage"),
            generate(&unknown, true, none()),
            UNSUPPORTED,
        );
        table.row(
            format_args!("{name} unknown curve, bad usage"),
            generate(&unknown, true, Encrypt.into()),
            EC_USAGE,
        );
        table.row(
            format_args!("{name} public usages only"),
            generate(
                &generate_params(identifier),
                true,
                identifier.allowed_usages().public,
            ),
            EMPTY,
        );
    }

    for identifier in [AesCtr, AesCbc, AesGcm, AesCfb, AesKw] {
        let name = identifier.name();
        for length in [0, 100] {
            let normalized = with(identifier, Params::AesKey { length });
            table.row(
                format_args!("{name} length {length}"),
                generate(&normalized, true, all_usages(identifier)),
                OPERATION,
            );
            table.row(
                format_args!("{name} length {length}, no usage"),
                generate(&normalized, true, none()),
                OPERATION,
            );
            table.row(
                format_args!("{name} length {length}, bad usage"),
                generate(&normalized, true, Sign.into()),
                AES_USAGE,
            );
        }
    }

    for length in [0, 7] {
        let normalized = hmac_generate(HashAlgorithm::Sha256, Some(length));
        table.row(
            format_args!("HMAC length {length}"),
            generate(&normalized, true, Sign.into()),
            OPERATION,
        );
        table.row(
            format_args!("HMAC length {length}, no usage"),
            generate(&normalized, true, none()),
            OPERATION,
        );
    }

    for (modulus_length, expected) in [
        (0, OPERATION),
        (128, OPERATION),
        (255, OPERATION),
        (256, OPERATION),
        (384, OPERATION),
        (511, OPERATION),
        (16385, OPERATION),
        (u32::MAX, OPERATION),
        (512, OK),
        (513, OK),
    ] {
        let normalized = rsa_generate(RsaPss, modulus_length, &[1, 0, 1]);
        table.row(
            format_args!("RSA modulus {modulus_length}"),
            generate(&normalized, true, Sign.into()),
            expected,
        );
        table.row(
            format_args!("RSA modulus {modulus_length}, no usage"),
            generate(&normalized, true, none()),
            expected.or(EMPTY),
        );
    }
    for (exponent, expected) in [
        (&[][..], OPERATION),
        (&[0], OPERATION),
        (&[1], OPERATION),
        (&[2], OPERATION),
        (&[4], OPERATION),
        (&[1, 0, 0, 0, 1], OPERATION),
        (&[3], OK),
        (&[0, 0, 0, 1, 0, 1], OK),
        (&[255, 255, 255, 255], OK),
    ] {
        let normalized = rsa_generate(RsaPss, 1024, exponent);
        table.row(
            format_args!("RSA exponent {exponent:?}"),
            generate(&normalized, true, Sign.into()),
            expected,
        );
        table.row(
            format_args!("RSA exponent {exponent:?}, no usage"),
            generate(&normalized, true, none()),
            expected.or(EMPTY),
        );
    }
}

#[test]
fn key_length_errors() {
    const MESSAGE: &str = "Cannot get key length from derivedKeyType";
    let mut table = Table::default();
    for (length, expected) in [
        (100, operation(MESSAGE)),
        (0, operation(MESSAGE)),
        (256, OK),
    ] {
        table.row(
            format_args!("AES {length}"),
            with(AesGcm, Params::AesKey { length }).get_key_length(),
            expected,
        );
    }
    for (length, expected) in [
        (Some(0), Some(("TypeError", MESSAGE, false))),
        (Some(7), OK),
        (None, OK),
    ] {
        table.row(
            format_args!("HMAC {length:?}"),
            hmac(length).get_key_length(),
            expected,
        );
    }
    table.row(
        "ChaCha20-Poly1305",
        plain(ChaCha20Poly1305).get_key_length(),
        OK,
    );
    table.row("HKDF", plain(Hkdf).get_key_length(), OK);
}

#[test]
fn sign_errors() {
    const SIGN: Expect = access("Unable to use this key to sign");
    const VERIFY: Expect = access("Unable to use this key to verify");
    const CONTEXT: Expect = Some((
        "OperationError",
        "The operation failed for an operation-specific reason",
        true,
    ));
    let mut table = Table::default();
    let pss = |salt_length| with(RsaPss, Params::RsaPss { salt_length });
    let ecdsa = || {
        with(
            Ecdsa,
            Params::Ecdsa {
                hash: HashAlgorithm::Sha256,
            },
        )
    };
    let context_of = |identifier, length| {
        with(
            identifier,
            Params::Context {
                context: secret_bytes(&vec![0; length]),
            },
        )
    };
    let context = |length| context_of(MlDsa44, length);
    let algorithms: [(Algorithm, &dyn Fn() -> NormalizedAlgorithm); 5] = [
        (RsassaPkcs1V15, &|| plain(RsassaPkcs1V15)),
        (RsaPss, &|| pss(32)),
        (Ecdsa, &ecdsa),
        (Ed25519, &|| plain(Ed25519)),
        (MlDsa44, &|| context(0)),
    ];
    for (identifier, normalized) in algorithms {
        let name = identifier.name();
        let (public, private) = pair(identifier);
        table.row(
            format_args!("{name} sign with the public key"),
            SignOperation::new(SignMode::Sign, normalized(), &public),
            SIGN,
        );
        table.row(
            format_args!("{name} verify with the private key"),
            SignOperation::new(SignMode::Verify, normalized(), &private),
            VERIFY,
        );
        table.row(
            format_args!("{name} verify what is no signature"),
            SignOperation::new(SignMode::Verify, normalized(), &public)
                .and_then(|it| it.verify(&[0; 4], &[0; 4]))
                .map(|is_valid| assert!(!is_valid, "{name}")),
            OK,
        );
    }

    let (public, private) = pair(MlDsa44);
    for (mode, key) in [(SignMode::Sign, &private), (SignMode::Verify, &public)] {
        table.row(
            "ML-DSA context of 255 bytes",
            SignOperation::new(mode, context(255), key),
            OK,
        );
    }
    table.row(
        "ML-DSA sign, context of 256 bytes",
        SignOperation::new(SignMode::Sign, context(256), &private),
        CONTEXT,
    );
    table.row(
        "ML-DSA verify, context of 256 bytes",
        SignOperation::new(SignMode::Verify, context(256), &public),
        CONTEXT,
    );
    table.row(
        "ML-DSA sign with the public key, long context",
        SignOperation::new(SignMode::Sign, context(256), &public),
        SIGN,
    );
    table.row(
        "ML-DSA sign with another algorithm, long context",
        SignOperation::new(SignMode::Sign, context_of(MlDsa65, 256), &private),
        access("Key algorithm mismatch"),
    );

    let (public, private) = pair(RsaPss);
    for (salt_length, expected) in [
        (94, OK),
        (95, OPERATION),
        (2147483647, OPERATION),
        (2147483648, OPERATION),
        (u32::MAX, OPERATION),
    ] {
        table.row(
            format_args!("RSA-PSS sign with salt {salt_length}"),
            SignOperation::new(SignMode::Sign, pss(salt_length), &private)
                .and_then(|it| it.sign(b"abc")),
            expected,
        );
        table.row(
            format_args!("RSA-PSS verify with salt {salt_length}"),
            SignOperation::new(SignMode::Verify, pss(salt_length), &public)
                .and_then(|it| it.verify(&[0; 128], b"abc"))
                .map(|is_valid| assert!(!is_valid, "{salt_length}")),
            OK,
        );
    }

    let key = secret(Hmac);
    let verify = SignOperation::new(SignMode::Verify, plain(Hmac), &key).unwrap();
    assert!(!verify.verify(&[0; 3], b"abc").unwrap());
    table.row(
        "HMAC key as ECDSA",
        SignOperation::new(SignMode::Sign, ecdsa(), &key),
        access("Key algorithm mismatch"),
    );
}

#[test]
fn an_operation_signs_or_verifies() {
    let mut table = Table::default();
    for (mode, usage) in [(SignMode::Verify, Verify), (SignMode::Sign, Sign)] {
        let key = import(KeyFormat::Raw, &[1; 32], &hmac(None), false, usage.into()).unwrap();
        let operation = SignOperation::new(mode, plain(Hmac), &key).unwrap();
        let signed = operation.sign(b"abc").map(drop);
        let verified = operation.verify(&[0; 32], b"abc").map(drop);
        let (allowed, refused) = match mode {
            SignMode::Sign => (signed, verified),
            SignMode::Verify => (verified, signed),
        };
        table.row("its own", allowed, OK);
        table.row("the other", refused, OPERATION);
    }
}

fn pbkdf2(iterations: u32) -> NormalizedAlgorithm {
    with(
        Pbkdf2,
        Params::Pbkdf2 {
            hash: HashAlgorithm::Sha256,
            iterations,
            salt: secret_bytes(&[0; 4]),
        },
    )
}

fn hkdf_params(info: usize) -> NormalizedAlgorithm {
    with(
        Hkdf,
        Params::Hkdf {
            hash: HashAlgorithm::Sha256,
            info: secret_bytes(&vec![0; info]),
            salt: secret_bytes(&[0; 4]),
        },
    )
}

fn ecdh(identifier: Algorithm, public: &CryptoKey) -> NormalizedAlgorithm {
    with(
        identifier,
        Params::EcdhKeyDerive {
            public: public.clone(),
        },
    )
}

fn derive(
    normalized: NormalizedAlgorithm,
    base_key: &CryptoKey,
    length: Option<u32>,
) -> Result<SensitiveBytes> {
    DeriveBitsOperation::new(normalized, base_key, length)?.run()
}

fn kdf_key(identifier: Algorithm, bytes: &[u8]) -> CryptoKey {
    import(
        KeyFormat::Raw,
        bytes,
        &plain(identifier),
        false,
        DeriveBits.into(),
    )
    .unwrap()
}

#[test]
fn derive_bits_errors() {
    const NULL: Expect = operation("length cannot be null");
    const MULTIPLE: Expect = operation("length must be a multiple of 8");
    const INFO: Expect = operation("algorithm.info must be at most 1024 bytes");
    const TOO_SMALL: Expect = operation("derived bit length is too small");
    let mut table = Table::default();

    let key = kdf_key(Pbkdf2, &[0; 4]);
    for (iterations, length, expected) in [
        (0, Some(128), OPERATION),
        (0, Some(0), OPERATION),
        (0, None, NULL),
        (0, Some(7), MULTIPLE),
        (1, None, NULL),
        (1, Some(7), MULTIPLE),
        (1, Some(0), OK),
        (u32::MAX, Some(0), OK),
    ] {
        table.row(
            format_args!("PBKDF2 {iterations} iterations, length {length:?}"),
            derive(pbkdf2(iterations), &key, length),
            expected,
        );
    }

    let key = kdf_key(Hkdf, &[0; 4]);
    for (info, length, expected) in [
        (4, None, NULL),
        (4, Some(7), MULTIPLE),
        (4, Some(0), OK),
        (4, Some(8 * 255 * 32), OK),
        (4, Some(8 * 255 * 32 + 8), OPERATION),
        (1024, Some(8), OK),
        (1025, Some(8), INFO),
        (1025, None, NULL),
        (1025, Some(7), MULTIPLE),
        (1025, Some(800_000), INFO),
    ] {
        table.row(
            format_args!("HKDF info {info}, length {length:?}"),
            derive(hkdf_params(info), &key, length),
            expected,
        );
    }

    let hmac_key = secret(Hmac);
    for (identifier, other) in [(Ecdh, Ecdsa), (X25519, Ed25519)] {
        let name = identifier.name();
        let (public, private) = pair(identifier);
        let (other_public, other_private) = pair(other);
        for (case, public_key, base_key, length, expected) in [
            ("length 0", &public, &private, Some(0), OK),
            ("length 7", &public, &private, Some(7), OK),
            ("all of it", &public, &private, None, OK),
            ("too long", &public, &private, Some(257), TOO_SMALL),
            (
                "private key as public",
                &private,
                &private,
                Some(8),
                INVALID_ACCESS,
            ),
            (
                "public key of another algorithm",
                &other_public,
                &private,
                Some(8),
                access("key algorithm mismatch"),
            ),
            (
                "private key of another algorithm",
                &other_private,
                &private,
                Some(8),
                INVALID_ACCESS,
            ),
            (
                "secret key as public",
                &hmac_key,
                &private,
                Some(8),
                INVALID_ACCESS,
            ),
            (
                "public key as base",
                &public,
                &public,
                Some(8),
                INVALID_ACCESS,
            ),
            (
                "private as public, public as base",
                &private,
                &public,
                Some(8),
                INVALID_ACCESS,
            ),
        ] {
            table.row(
                format_args!("{name} {case}"),
                derive(ecdh(identifier, public_key), base_key, length),
                expected,
            );
        }
    }

    let (_, private) = pair(Ecdh);
    let (p384_public, p384_private) = pair_of(&ec(Ecdh, NamedCurve::P384));
    table.row(
        "ECDH curve mismatch",
        derive(ecdh(Ecdh, &p384_public), &private, Some(8)),
        access("Named curve mismatch"),
    );
    table.row(
        "ECDH curve mismatch, private key as public",
        derive(ecdh(Ecdh, &p384_private), &private, Some(8)),
        INVALID_ACCESS,
    );

    let zero = import(KeyFormat::Raw, &[0; 32], &plain(X25519), true, none()).unwrap();
    let (_, private) = pair(X25519);
    for length in [256, 512] {
        table.row(
            format_args!("X25519 small order, length {length}"),
            derive(ecdh(X25519, &zero), &private, Some(length)),
            OPERATION,
        );
    }
}

#[test]
fn supported_derive_lengths() {
    for params in [pbkdf2(0), hkdf_params(4)] {
        for (length, expected) in [(None, false), (Some(0), false), (Some(7), false)] {
            assert_eq!(can_derive_bits(&params, length), expected, "{length:?}");
        }
        assert!(can_derive_bits(&params, Some(8 * 255 * 32 + 8)));
    }
    let (p256, _) = pair(Ecdh);
    let (p384, _) = pair_of(&ec(Ecdh, NamedCurve::P384));
    let (x25519, _) = pair(X25519);
    let (rsa, _) = pair(RsaPss);
    for (identifier, public, length, expected) in [
        (Ecdh, &p256, None, true),
        (Ecdh, &p256, Some(256), true),
        (Ecdh, &p256, Some(257), false),
        (Ecdh, &p384, Some(384), true),
        (Ecdh, &p384, Some(385), false),
        (Ecdh, &x25519, Some(128), false),
        (Ecdh, &x25519, None, false),
        (Ecdh, &rsa, Some(128), false),
        (X25519, &x25519, Some(256), true),
        (X25519, &x25519, Some(257), false),
        (X25519, &p384, Some(320), false),
    ] {
        assert_eq!(
            can_derive_bits(&ecdh(identifier, public), length),
            expected,
            "{} {length:?}",
            identifier.name()
        );
    }
}

#[test]
fn kem_errors() {
    let mut table = Table::default();
    for identifier in [MlKem768, MlKem1024] {
        let name = identifier.name();
        let (public, private) = pair(identifier);
        table.row(
            format_args!("{name} encapsulate with the private key"),
            encapsulate(identifier, &private, EncapsulateBits),
            access("encapsulationKey does not have encapsulateBits usage"),
        );
        table.row(
            format_args!("{name} decapsulate with the public key"),
            decapsulate(identifier, &public, DecapsulateKey, (&[0; 4][..]).into()),
            access("decapsulationKey does not have decapsulateKey usage"),
        );
        for length in [0, 4, 5000] {
            table.row(
                format_args!("{name} decapsulate {length} bytes"),
                decapsulate(
                    identifier,
                    &private,
                    DecapsulateBits,
                    vec![0; length].as_slice().into(),
                ),
                OPERATION,
            );
        }
    }
    let (public, _) = pair(MlKem768);
    table.row(
        "another algorithm",
        encapsulate(MlKem1024, &public, EncapsulateBits),
        access("key algorithm mismatch"),
    );
}

#[test]
fn find_registered_errors() {
    let mut table = Table::default();
    let deprecated = not_supported("RSAES-PKCS1-v1_5 support is deprecated");
    for (name, operation, expected) in [
        ("nope", Operation::ImportKey, UNRECOGNIZED),
        ("SHA-256", Operation::ImportKey, UNRECOGNIZED),
        ("HKDF", Operation::GenerateKey, UNRECOGNIZED),
        ("AES-KW", Operation::EncryptOrDecrypt, UNRECOGNIZED),
        ("RSAES-PKCS1-v1_5", Operation::ImportKey, deprecated),
        ("rsaes-pkcs1-v1_5", Operation::GenerateKey, deprecated),
        ("RSAES-PKCS1-v1_5", Operation::EncryptOrDecrypt, deprecated),
        ("RSAES-PKCS1-v1_5", Operation::SignOrVerify, UNRECOGNIZED),
        ("RSAES-PKCS1-v1_5", Operation::GetKeyLength, UNRECOGNIZED),
        ("aes-gcm", Operation::EncryptOrDecrypt, OK),
    ] {
        table.row(
            name,
            Algorithm::find_registered(name.as_bytes(), operation),
            expected,
        );
    }
    assert!(KeyFormat::from_name(bun_core::EncodedSlice::latin1(b"raw-private")).is_none());
    assert!(KeyFormat::from_name(bun_core::EncodedSlice::latin1(b"raw-seed")).is_some());
}

/// Expected: without usages, with `encrypt` and `sign`, and extractable without usages.
fn import_rows(
    table: &mut Table,
    identifier: Algorithm,
    formats: &[KeyFormat],
    expected: [Expect; 3],
) {
    let name = identifier.name();
    let cases = [
        ("no usage", false, none()),
        ("bad usage", false, Encrypt | Sign),
        ("extractable", true, none()),
    ];
    for &format in formats {
        for ((case, is_extractable, usages), expected) in cases.into_iter().zip(expected) {
            let normalized = import_params(identifier);
            let result = import(format, &[0; 4], &normalized, is_extractable, usages);
            table.row(
                format_args!("{name} {} {case}", format.name()),
                result,
                expected,
            );
        }
    }
}

#[test]
fn import_format_and_usage_errors() {
    use KeyFormat::{Pkcs8, Raw, RawPublic, RawSecret, RawSeed, Spki};
    const EMPTY: Expect = EMPTY_SECRET;
    const LENGTH: Expect = data("Invalid key length");
    let mut table = Table::default();

    macro_rules! unable {
        ($($name:literal),*) => {
            $(
                for (format, message) in [
                    (Raw, concat!("Unable to import ", $name, " using raw format")),
                    (RawPublic, concat!("Unable to import ", $name, " using raw format")),
                    (RawSecret, concat!("Unable to import ", $name, " using raw format")),
                    (RawSeed, concat!("Unable to import ", $name, " using raw-seed format")),
                ] {
                    let identifier = Algorithm::find_registered($name.as_bytes(), Operation::ImportKey).unwrap().0;
                    import_rows(&mut table, identifier, &[format], [not_supported(message); 3]);
                }
            )*
        };
    }
    unable!("RSASSA-PKCS1-v1_5", "RSA-PSS", "RSA-OAEP");

    for (identifier, usage) in [
        (
            RsassaPkcs1V15,
            syntax("Unsupported key usage for an RSASSA-PKCS1-v1_5 key"),
        ),
        (RsaPss, syntax("Unsupported key usage for an RSA-PSS key")),
        (RsaOaep, syntax("Unsupported key usage for an RSA-OAEP key")),
    ] {
        import_rows(
            &mut table,
            identifier,
            &[Spki, Pkcs8],
            [INVALID_KEY, usage, INVALID_KEY],
        );
    }

    for (identifier, usage, raw_seed) in [
        (
            Ecdsa,
            syntax("Unsupported key usage for an ECDSA key"),
            not_supported("Unable to import ECDSA using raw-seed format"),
        ),
        (
            Ecdh,
            syntax("Unsupported key usage for an ECDH key"),
            not_supported("Unable to import ECDH using raw-seed format"),
        ),
        (
            Ed25519,
            syntax("Unsupported key usage for an Ed25519 key"),
            not_supported("Unable to import Ed25519 using raw-seed format"),
        ),
        (
            X25519,
            syntax("Unsupported key usage for an X25519 key"),
            not_supported("Unable to import X25519 using raw-seed format"),
        ),
    ] {
        import_rows(
            &mut table,
            identifier,
            &[Raw, RawPublic, RawSecret, Spki, Pkcs8],
            [INVALID_KEY, usage, INVALID_KEY],
        );
        import_rows(&mut table, identifier, &[RawSeed], [raw_seed; 3]);
    }

    for (identifier, usage, raw, raw_secret) in [
        (
            MlDsa44,
            syntax("Unsupported key usage for a ML-DSA-44 key"),
            not_supported("Unable to import ML-DSA-44 using raw format"),
            not_supported("Unable to import ML-DSA-44 using raw-secret format"),
        ),
        (
            MlKem768,
            syntax("Unsupported key usage for a ML-KEM-768 key"),
            not_supported("Unable to import ML-KEM-768 using raw format"),
            not_supported("Unable to import ML-KEM-768 using raw-secret format"),
        ),
    ] {
        import_rows(&mut table, identifier, &[Raw], [raw; 3]);
        import_rows(&mut table, identifier, &[RawSecret], [raw_secret; 3]);
        import_rows(
            &mut table,
            identifier,
            &[RawPublic, RawSeed, Spki, Pkcs8],
            [INVALID_KEY_WITH_CAUSE, usage, INVALID_KEY_WITH_CAUSE],
        );
    }

    let aes_usage = syntax("Unsupported key usage for an AES key");
    for (identifier, raw_public, raw_seed) in [
        (
            AesCtr,
            "Unable to import AES-CTR using raw-public format",
            "Unable to import AES-CTR using raw-seed format",
        ),
        (
            AesCbc,
            "Unable to import AES-CBC using raw-public format",
            "Unable to import AES-CBC using raw-seed format",
        ),
        (
            AesGcm,
            "Unable to import AES-GCM using raw-public format",
            "Unable to import AES-GCM using raw-seed format",
        ),
        (
            AesCfb,
            "Unable to import AES-CFB-8 using raw-public format",
            "Unable to import AES-CFB-8 using raw-seed format",
        ),
        (
            AesKw,
            "Unable to import AES-KW using raw-public format",
            "Unable to import AES-KW using raw-seed format",
        ),
    ] {
        import_rows(
            &mut table,
            identifier,
            &[Raw, RawSecret],
            [GENERIC_DATA, aes_usage, GENERIC_DATA],
        );
        import_rows(
            &mut table,
            identifier,
            &[RawPublic],
            [not_supported(raw_public); 3],
        );
        import_rows(
            &mut table,
            identifier,
            &[RawSeed],
            [not_supported(raw_seed); 3],
        );
        import_rows(
            &mut table,
            identifier,
            &[Spki, Pkcs8],
            [UNSUPPORTED, aes_usage, UNSUPPORTED],
        );
    }

    let hmac_usage = syntax("Unsupported key usage for HMAC key");
    import_rows(
        &mut table,
        Hmac,
        &[Raw, RawSecret],
        [EMPTY, hmac_usage, EMPTY],
    );
    import_rows(
        &mut table,
        Hmac,
        &[RawPublic],
        [not_supported("Unable to import HMAC using raw-public format"); 3],
    );
    import_rows(
        &mut table,
        Hmac,
        &[RawSeed],
        [not_supported("Unable to import HMAC using raw-seed format"); 3],
    );
    import_rows(
        &mut table,
        Hmac,
        &[Spki, Pkcs8],
        [UNSUPPORTED, hmac_usage, UNSUPPORTED],
    );

    let chacha_usage = syntax("Unsupported key usage for a ChaCha20-Poly1305 key");
    import_rows(
        &mut table,
        ChaCha20Poly1305,
        &[Raw, Spki, Pkcs8],
        [UNSUPPORTED, chacha_usage, UNSUPPORTED],
    );
    import_rows(
        &mut table,
        ChaCha20Poly1305,
        &[RawSecret],
        [LENGTH, chacha_usage, LENGTH],
    );
    import_rows(
        &mut table,
        ChaCha20Poly1305,
        &[RawPublic],
        [not_supported("Unable to import ChaCha20-Poly1305 using raw-public format"); 3],
    );
    import_rows(
        &mut table,
        ChaCha20Poly1305,
        &[RawSeed],
        [not_supported("Unable to import ChaCha20-Poly1305 using raw-seed format"); 3],
    );

    for (identifier, usage, extractable, raw_seed) in [
        (
            Hkdf,
            syntax("Unsupported key usage for a HKDF key"),
            syntax("HKDF keys are not extractable"),
            not_supported("Unable to import HKDF using raw-seed format"),
        ),
        (
            Pbkdf2,
            syntax("Unsupported key usage for a PBKDF2 key"),
            syntax("PBKDF2 keys are not extractable"),
            not_supported("Unable to import PBKDF2 using raw-seed format"),
        ),
    ] {
        import_rows(
            &mut table,
            identifier,
            &[Raw, RawPublic, RawSecret],
            [EMPTY, usage, extractable],
        );
        import_rows(&mut table, identifier, &[RawSeed], [raw_seed; 3]);
        import_rows(&mut table, identifier, &[Spki, Pkcs8], [UNSUPPORTED; 3]);
    }
}

#[test]
fn import_secret_errors() {
    const ZERO: Expect = data("Zero-length key is not supported");
    const LENGTH: Expect = data("Invalid key length");
    const HMAC_ZERO: Expect = data("HmacImportParams.length cannot be 0");
    const HMAC_BITS: Expect = not_supported("Unsupported HmacImportParams.length");
    let mut table = Table::default();
    let usage = syntax("Unsupported key usage for HMAC key");
    for (length, format, bytes, usages, expected) in [
        (Some(0), KeyFormat::Raw, 4, Sign.into(), HMAC_ZERO),
        (Some(0), KeyFormat::Raw, 4, Encrypt.into(), usage),
        (Some(7), KeyFormat::Raw, 4, Sign.into(), HMAC_BITS),
        (Some(7), KeyFormat::Raw, 4, Encrypt.into(), usage),
        (Some(0), KeyFormat::Spki, 4, Sign.into(), HMAC_ZERO),
        (None, KeyFormat::Raw, 0, Sign.into(), ZERO),
        (Some(16), KeyFormat::Raw, 4, Sign.into(), LENGTH),
        (Some(32), KeyFormat::Raw, 4, Sign.into(), OK),
    ] {
        table.row(
            format_args!("HMAC length {length:?}, {bytes} bytes"),
            import(format, &vec![1; bytes], &hmac(length), false, usages),
            expected,
        );
    }
    for identifier in [AesCtr, AesCbc, AesGcm, AesCfb, AesKw] {
        for (length, expected) in [
            (0, GENERIC_DATA),
            (15, GENERIC_DATA),
            (24, OK),
            (33, GENERIC_DATA),
        ] {
            table.row(
                format_args!("{} {length} bytes", identifier.name()),
                import(
                    KeyFormat::Raw,
                    &vec![1; length],
                    &plain(identifier),
                    false,
                    identifier.allowed_usages().private_or_secret,
                ),
                expected,
            );
        }
    }
    for length in [0, 16, 33] {
        table.row(
            format_args!("ChaCha20-Poly1305 {length} bytes, no usage"),
            import(
                KeyFormat::RawSecret,
                &vec![1; length],
                &plain(ChaCha20Poly1305),
                false,
                none(),
            ),
            LENGTH,
        );
    }
}

#[test]
fn import_der_errors() {
    let mut table = Table::default();
    let targets = [
        (RsaPss, "rsa"),
        (Ecdsa, "p256"),
        (Ecdh, "p256"),
        (Ed25519, "ed"),
        (X25519, "x"),
        (MlDsa44, "dsa"),
        (MlKem768, "kem"),
    ];
    let sources: Vec<(&str, Vec<u8>, Vec<u8>)> = [
        ("rsa", pair(RsaPss)),
        ("p256", pair(Ecdsa)),
        ("p384", pair_of(&ec(Ecdsa, NamedCurve::P384))),
        ("ed", pair(Ed25519)),
        ("x", pair(X25519)),
        ("dsa", pair(MlDsa44)),
        ("kem", pair(MlKem768)),
    ]
    .into_iter()
    .map(|(name, (public, private))| {
        (
            name,
            export(KeyFormat::Spki, &public),
            export(KeyFormat::Pkcs8, &private),
        )
    })
    .collect();

    for (identifier, own) in targets {
        let target = identifier.name();
        let allowed = identifier.allowed_usages();
        let is_ec = matches!(identifier.key_class(), KeyClass::Ec);
        for (source, spki, pkcs8) in &sources {
            let expected = match (identifier.key_class(), *source) {
                _ if *source == own => OK,
                (KeyClass::Ec, "p384") => data("Named curve mismatch"),
                _ => INVALID_KEY_TYPE,
            };
            let expected_with_more = match identifier.key_class() {
                KeyClass::Rsa => expected,
                _ => INVALID_KEY,
            };
            assert!(is_ec || expected != data("Named curve mismatch"));
            for (format, der, usages) in [
                (KeyFormat::Spki, spki, allowed.public),
                (KeyFormat::Pkcs8, pkcs8, allowed.private_or_secret),
            ] {
                let normalized = import_params(identifier);
                table.row(
                    format_args!("{source} {} into {target}", format.name()),
                    import(format, der, &normalized, true, usages),
                    expected,
                );
                let mut more = der.clone();
                more.push(0);
                table.row(
                    format_args!("{source} {} and a byte into {target}", format.name()),
                    import(format, &more, &normalized, true, usages),
                    expected_with_more,
                );
            }
        }

        let invalid = match identifier.key_class() {
            KeyClass::Akp(_) => INVALID_KEY_WITH_CAUSE,
            _ => INVALID_KEY,
        };
        let (_, spki, pkcs8) = sources.iter().find(|it| it.0 == own).unwrap();
        for (format, der, usages) in [
            (KeyFormat::Spki, spki, allowed.public),
            (KeyFormat::Pkcs8, pkcs8, allowed.private_or_secret),
        ] {
            for (case, der) in [
                ("empty", &[][..]),
                ("zeros", &[0; 40]),
                ("truncated", &der[..der.len() - 1]),
            ] {
                table.row(
                    format_args!("{case} {} into {target}", format.name()),
                    import(format, der, &import_params(identifier), true, usages),
                    invalid,
                );
            }
        }
    }

    for (identifier, seedless, message) in [
        (
            MlDsa44,
            2588,
            "Importing an ML-DSA PKCS#8 key without a seed is not supported",
        ),
        (
            MlDsa65,
            4060,
            "Importing an ML-DSA PKCS#8 key without a seed is not supported",
        ),
        (
            MlDsa87,
            4924,
            "Importing an ML-DSA PKCS#8 key without a seed is not supported",
        ),
        (
            MlKem768,
            2428,
            "Importing an ML-KEM PKCS#8 key without a seed is not supported",
        ),
        (
            MlKem1024,
            3196,
            "Importing an ML-KEM PKCS#8 key without a seed is not supported",
        ),
    ] {
        table.row(
            format_args!("{} without a seed", identifier.name()),
            import(
                KeyFormat::Pkcs8,
                &vec![0; seedless],
                &plain(identifier),
                true,
                none(),
            ),
            not_supported(message),
        );
    }
}

#[test]
fn import_raw_errors() {
    let mut table = Table::default();
    for (identifier, public, seed) in [(MlDsa44, 1312, 32), (MlKem768, 1184, 64)] {
        let name = identifier.name();
        let allowed = identifier.allowed_usages();
        for (format, length, usages) in [
            (KeyFormat::RawPublic, public, allowed.public),
            (KeyFormat::RawSeed, seed, allowed.private_or_secret),
        ] {
            for bytes in [0, 1, length - 1, length + 1] {
                table.row(
                    format_args!("{name} {} of {bytes} bytes", format.name()),
                    import(format, &vec![0; bytes], &plain(identifier), true, usages),
                    INVALID_KEY_WITH_CAUSE,
                );
            }
            table.row(
                format_args!("{name} {} of zeros", format.name()),
                import(format, &vec![0; length], &plain(identifier), true, usages),
                OK,
            );
        }
    }
    for (identifier, usages) in [
        (Ecdsa, Verify.into()),
        (Ed25519, Verify.into()),
        (X25519, none()),
    ] {
        table.row(
            format_args!("{} raw of 4 bytes", identifier.name()),
            import(
                KeyFormat::Raw,
                &[0; 4],
                &import_params(identifier),
                true,
                usages,
            ),
            INVALID_KEY,
        );
    }
    let unknown = || with(Ecdsa, Params::EcKey { named_curve: None });
    for (format, usages) in [
        (KeyFormat::Raw, Verify.into()),
        (KeyFormat::Spki, Verify.into()),
        (KeyFormat::Pkcs8, Sign.into()),
    ] {
        table.row(
            format_args!("unknown curve, {}", format.name()),
            import(format, &[0; 4], &unknown(), true, usages),
            INVALID_KEY,
        );
    }
}

#[test]
fn export_errors() {
    use KeyFormat::{Pkcs8, Raw, RawPublic, RawSecret, RawSeed, Spki};
    let mut table = Table::default();
    macro_rules! unable {
        ($name:literal, $type:literal, $format:literal) => {
            not_supported(concat!(
                "Unable to export ",
                $name,
                " ",
                $type,
                " key using ",
                $format,
                " format"
            ))
        };
    }
    let mut rows = |key: &CryptoKey, expected: [Expect; 6]| {
        for (format, expected) in [Raw, RawPublic, RawSecret, RawSeed, Spki, Pkcs8]
            .into_iter()
            .zip(expected)
        {
            table.row(
                format_args!(
                    "{} {} {}",
                    key.algorithm().name(),
                    key.key_type().name(),
                    format.name()
                ),
                export_key(format, key),
                expected,
            );
        }
    };

    macro_rules! rsa {
        ($identifier:ident, $name:literal) => {
            let (public, private) = pair($identifier);
            rows(
                &public,
                [
                    UNSUPPORTED,
                    unable!($name, "public", "raw-public"),
                    UNSUPPORTED,
                    unable!($name, "public", "raw-seed"),
                    OK,
                    INVALID_ACCESS,
                ],
            );
            rows(
                &private,
                [
                    UNSUPPORTED,
                    unable!($name, "private", "raw-public"),
                    UNSUPPORTED,
                    unable!($name, "private", "raw-seed"),
                    INVALID_ACCESS,
                    OK,
                ],
            );
        };
    }
    rsa!(RsassaPkcs1V15, "RSASSA-PKCS1-v1_5");
    rsa!(RsaPss, "RSA-PSS");
    rsa!(RsaOaep, "RSA-OAEP");

    macro_rules! curve {
        ($identifier:ident, $name:literal) => {
            let (public, private) = pair($identifier);
            rows(
                &public,
                [
                    OK,
                    OK,
                    UNSUPPORTED,
                    unable!($name, "public", "raw-seed"),
                    OK,
                    INVALID_ACCESS,
                ],
            );
            rows(
                &private,
                [
                    INVALID_ACCESS,
                    unable!($name, "private", "raw-public"),
                    UNSUPPORTED,
                    unable!($name, "private", "raw-seed"),
                    INVALID_ACCESS,
                    OK,
                ],
            );
        };
    }
    curve!(Ecdsa, "ECDSA");
    curve!(Ecdh, "ECDH");
    curve!(Ed25519, "Ed25519");
    curve!(X25519, "X25519");

    macro_rules! akp {
        ($identifier:ident, $name:literal) => {
            let (public, private) = pair($identifier);
            rows(
                &public,
                [
                    unable!($name, "public", "raw"),
                    OK,
                    unable!($name, "public", "raw-secret"),
                    unable!($name, "public", "raw-seed"),
                    OK,
                    unable!($name, "public", "pkcs8"),
                ],
            );
            rows(
                &private,
                [
                    unable!($name, "private", "raw"),
                    unable!($name, "private", "raw-public"),
                    unable!($name, "private", "raw-secret"),
                    OK,
                    unable!($name, "private", "spki"),
                    OK,
                ],
            );
        };
    }
    akp!(MlDsa44, "ML-DSA-44");
    akp!(MlKem768, "ML-KEM-768");

    macro_rules! symmetric {
        ($identifier:ident, $name:literal, $raw:expr) => {
            rows(
                &secret($identifier),
                [
                    $raw,
                    unable!($name, "secret", "raw-public"),
                    OK,
                    unable!($name, "secret", "raw-seed"),
                    UNSUPPORTED,
                    UNSUPPORTED,
                ],
            );
        };
    }
    symmetric!(AesCtr, "AES-CTR", OK);
    symmetric!(AesCbc, "AES-CBC", OK);
    symmetric!(AesGcm, "AES-GCM", OK);
    symmetric!(AesCfb, "AES-CFB-8", OK);
    symmetric!(AesKw, "AES-KW", OK);
    symmetric!(Hmac, "HMAC", OK);
    symmetric!(ChaCha20Poly1305, "ChaCha20-Poly1305", UNSUPPORTED);

    let kdf = not_supported("The operation is not supported.");
    for identifier in [Hkdf, Pbkdf2] {
        let key = kdf_key(identifier, &[0; 4]);
        rows(&key, [kdf; 6]);
    }

    let locked = access("key is not extractable");
    for identifier in [AesGcm, Hmac] {
        let GeneratedKey::Secret(key) =
            generate(&generate_params(identifier), false, all_usages(identifier)).unwrap()
        else {
            panic!()
        };
        rows(&key, [locked; 6]);
    }
    for identifier in [Ecdsa, MlDsa44] {
        let GeneratedKey::Pair { private, .. } =
            generate(&generate_params(identifier), false, all_usages(identifier)).unwrap()
        else {
            panic!()
        };
        rows(&private, [locked; 6]);
    }
}

#[test]
fn get_public_key_errors() {
    let mut table = Table::default();
    let private_required = "key must be a private key";
    for (identifier, usage, public_usage) in [
        (
            RsassaPkcs1V15,
            syntax("Unsupported key usage for an RSASSA-PKCS1-v1_5 key"),
            Some(Verify),
        ),
        (
            RsaPss,
            syntax("Unsupported key usage for an RSA-PSS key"),
            Some(Verify),
        ),
        (
            RsaOaep,
            syntax("Unsupported key usage for an RSA-OAEP key"),
            Some(Encrypt),
        ),
        (
            Ecdsa,
            syntax("Unsupported key usage for an ECDSA key"),
            Some(Verify),
        ),
        (Ecdh, syntax("Unsupported key usage for an ECDH key"), None),
        (
            Ed25519,
            syntax("Unsupported key usage for an Ed25519 key"),
            Some(Verify),
        ),
        (
            X25519,
            syntax("Unsupported key usage for an X25519 key"),
            None,
        ),
        (
            MlDsa44,
            syntax("Unsupported key usage for a ML-DSA-44 key"),
            Some(Verify),
        ),
        (
            MlKem768,
            syntax("Unsupported key usage for a ML-KEM-768 key"),
            Some(EncapsulateBits),
        ),
    ] {
        let name = identifier.name();
        let (public, private) = pair(identifier);
        table.row(
            format_args!("{name} no usage"),
            private.get_public_key(none()),
            OK,
        );
        if let Some(public_usage) = public_usage {
            table.row(
                format_args!("{name} public usage"),
                private.get_public_key(public_usage.into()),
                OK,
            );
        }
        table.row(
            format_args!("{name} bad usage"),
            private.get_public_key(DeriveKey.into()),
            usage,
        );
        table.row(
            format_args!("{name} of a public key"),
            public.get_public_key(none()),
            access(private_required),
        );
    }
    table.row(
        "of a secret key",
        secret(AesGcm).get_public_key(none()),
        not_supported(private_required),
    );
}

fn from_key_object(
    key: &KeyObjectData,
    normalized: &NormalizedAlgorithm,
    is_extractable: bool,
    usages: KeyUsages,
) -> Result<CryptoKey> {
    import_key(KeyData::KeyObject(key), normalized, is_extractable, usages)
}

#[test]
fn key_object_errors() {
    const INADEQUATE: Expect = data("Provided data is inadequate.");
    const LENGTH: Expect = data("Invalid key length");
    let mut table = Table::default();
    let object = |length| KeyObjectData::new_secret(secret_bytes(&vec![1; length]));
    for (normalized, length, usages, expected) in [
        (plain(AesGcm), 0, Encrypt.into(), INADEQUATE),
        (plain(AesGcm), 4, Encrypt.into(), INADEQUATE),
        (plain(AesGcm), 16, Encrypt.into(), OK),
        (
            plain(AesGcm),
            16,
            Encrypt | Sign,
            syntax("Unsupported key usage for an AES key"),
        ),
        (plain(AesGcm), 16, none(), EMPTY_SECRET),
        (plain(AesCfb), 16, Encrypt.into(), UNRECOGNIZED),
        (plain(Ed25519), 16, Sign.into(), UNRECOGNIZED),
        (
            hmac(None),
            0,
            Sign.into(),
            data("Zero-length key is not supported"),
        ),
        (hmac(None), 4, Sign.into(), OK),
        (
            hmac(Some(0)),
            16,
            none(),
            data("HmacImportParams.length cannot be 0"),
        ),
        (hmac(Some(128)), 4, Sign.into(), LENGTH),
        (hmac(Some(128)), 16, Sign.into(), OK),
        (plain(ChaCha20Poly1305), 16, none(), LENGTH),
        (plain(ChaCha20Poly1305), 32, Encrypt.into(), OK),
        (plain(Hkdf), 0, DeriveBits.into(), OK),
        (plain(Pbkdf2), 16, none(), EMPTY_SECRET),
    ] {
        table.row(
            format_args!("{} of {length} bytes", normalized.identifier.name()),
            from_key_object(&object(length), &normalized, false, usages),
            expected,
        );
    }

    let (ecdsa_public, ecdsa_private) = pair(Ecdsa);
    let (_, p384_private) = pair_of(&ec(Ecdsa, NamedCurve::P384));
    let (_, pss_private) = pair(RsaPss);
    let (dsa_public, dsa_private) = pair(MlDsa44);
    let ed_usage = syntax("Unsupported key usage for an Ed25519 key");
    let ecdsa_usage = syntax("Unsupported key usage for an ECDSA key");
    let dsa_usage = syntax("Unsupported key usage for a ML-DSA-44 key");
    for (name, key, identifier, usages, expected) in [
        ("its own", &ecdsa_private, Ecdsa, Sign.into(), OK),
        ("its own", &ecdsa_private, Ecdsa, Verify.into(), ecdsa_usage),
        ("its own", &ecdsa_private, Ecdsa, none(), EMPTY_PRIVATE),
        ("its own", &ecdsa_public, Ecdsa, Sign.into(), ecdsa_usage),
        ("its own", &ecdsa_public, Ecdsa, none(), OK),
        (
            "ECDSA",
            &ecdsa_private,
            Ed25519,
            Sign.into(),
            INVALID_KEY_TYPE,
        ),
        ("ECDSA", &ecdsa_private, Ed25519, Verify.into(), ed_usage),
        (
            "ECDSA",
            &ecdsa_public,
            Ed25519,
            Verify.into(),
            INVALID_KEY_TYPE,
        ),
        ("RSA", &pss_private, Ecdsa, Sign.into(), INVALID_KEY_TYPE),
        (
            "P-384",
            &p384_private,
            Ecdsa,
            Sign.into(),
            data("Named curve mismatch"),
        ),
        ("its own", &dsa_private, MlDsa44, Sign.into(), OK),
        ("its own", &dsa_private, MlDsa44, Verify.into(), dsa_usage),
        ("its own", &dsa_public, MlDsa44, Verify.into(), OK),
        ("ML-DSA", &dsa_private, Ecdsa, none(), INVALID_KEY_TYPE),
        ("ECDSA", &ecdsa_private, MlDsa44, none(), INVALID_KEY_TYPE),
        ("ECDSA", &ecdsa_private, AesGcm, Sign.into(), UNRECOGNIZED),
    ] {
        table.row(
            format_args!(
                "{name} {} into {}",
                key.key_type().name(),
                identifier.name()
            ),
            from_key_object(key.handle(), &import_params(identifier), true, usages),
            expected,
        );
    }
}

/// What `unwrapKey()` looks at before it unwraps.
#[test]
fn import_format_check() {
    let mut table = Table::default();
    for (identifier, format, expected) in [
        (
            AesGcm,
            KeyFormat::RawPublic,
            not_supported("Unable to import AES-GCM using raw-public format"),
        ),
        (
            RsaPss,
            KeyFormat::RawSeed,
            not_supported("Unable to import RSA-PSS using raw-seed format"),
        ),
        (RsaPss, KeyFormat::RawPublic, OK),
        (MlDsa44, KeyFormat::RawSeed, OK),
        (ChaCha20Poly1305, KeyFormat::Raw, OK),
    ] {
        let operation = ImportKeyOperation {
            format,
            algorithm: import_params(identifier),
            is_extractable: true,
            usages: none(),
        };
        table.row(
            format_args!("{} {}", identifier.name(), format.name()),
            operation.check_format(),
            expected,
        );
    }
}

fn both_ways(
    encrypt: NormalizedAlgorithm,
    decrypt: NormalizedAlgorithm,
    key: &CryptoKey,
    plaintext: &[u8],
    ciphertext: &str,
) {
    let encrypted = cipher(CipherDirection::Encrypt, encrypt, key, plaintext).unwrap();
    assert_eq!(*encrypted, hex(ciphertext));
    let decrypted = cipher(CipherDirection::Decrypt, decrypt, key, &encrypted).unwrap();
    assert_eq!(*decrypted, *plaintext);
}

fn aes_key(identifier: Algorithm) -> CryptoKey {
    import(
        KeyFormat::Raw,
        &hex("000102030405060708090a0b0c0d0e0f"),
        &plain(identifier),
        true,
        identifier.allowed_usages().private_or_secret,
    )
    .unwrap()
}

#[test]
fn symmetric_ciphers() {
    let plaintext: Vec<u8> = (0..48).collect();

    let key = aes_key(AesCtr);
    for (counter, length, ciphertext) in [
        (
            "000102030405060708090a0b0c0d0eff",
            2,
            "eef90208486f0b77a7e8555602e003b3126d9c68b6f7c72ff2d68e9aed2e68f59c00d9d507d72f624f7b18f11537c6a4",
        ),
        (
            "ffffffffffffffffffffffffffffffff",
            128,
            "3c451d31ca0284246cdea892025db51cd6b02924939a4d9577569b79bdd5c666536731b6b1e59239615297c849d90325",
        ),
        (
            "00000000000000000000000000000007",
            3,
            "b9332d1ac22e3eeeb6d121d8ea761d16d6b02924939a4d9577569b79bdd5c666536731b6b1e59239615297c849d90325",
        ),
        (
            "0123456789abcdef0123456789abcdef",
            64,
            "3070728cf9211425932f7db153115cdd940cb39529c5d23bb716347aa4355d6bf0fe7debab12f9406a18d1f33106de0d",
        ),
    ] {
        let normalized = || ctr(&hex(counter), length);
        both_ways(normalized(), normalized(), &key, &plaintext, ciphertext);
    }

    for (identifier, ciphertext) in [
        (
            AesCbc,
            "1fe864dc33f85c8b41e989d9cfb0e115d2a7a6b445cf44d21076d60d00b9f796",
        ),
        (AesCfb, "f982b79f9ad380ed8d65dee6f92f621f86a91555"),
    ] {
        let normalized = || iv(identifier, &[7; 16]);
        both_ways(
            normalized(),
            normalized(),
            &aes_key(identifier),
            &plaintext[..20],
            ciphertext,
        );
    }

    let key = aes_key(AesGcm);
    for (iv_length, tag_length, ciphertext) in [
        (
            1,
            128,
            "2126480e94da708aba195364b3b9197fa4adfe9041a126b8d18fbe298f94e16f3cad94ec",
        ),
        (
            12,
            128,
            "3c767f38682e78ce6db125f57c5fe125b83d7afd073bc8c2f4e346e98da3990d1d38bcc0",
        ),
        (12, 32, "3c767f38682e78ce6db125f57c5fe125b83d7afd073bc8c2"),
        (
            64,
            96,
            "e14668aed01225c1c07cb387de392fb652063ef6ad5dc30be6170e38e06b977f",
        ),
    ] {
        let normalized = || aead(AesGcm, &vec![9; iv_length], &[5; 3], Some(tag_length));
        both_ways(
            normalized(),
            normalized(),
            &key,
            &plaintext[..20],
            ciphertext,
        );
    }

    both_ways(
        plain(AesKw),
        plain(AesKw),
        &aes_key(AesKw),
        &hex("00112233445566778899aabbccddeeff"),
        "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5",
    );

    let key = import(
        KeyFormat::RawSecret,
        &(0x80..0xa0).collect::<Vec<u8>>(),
        &plain(ChaCha20Poly1305),
        false,
        Encrypt | Decrypt,
    )
    .unwrap();
    let normalized = || {
        aead(
            ChaCha20Poly1305,
            &hex("070000004041424344454647"),
            &hex("50515253c0c1c2c3c4c5c6c7"),
            None,
        )
    };
    both_ways(
        normalized(),
        normalized(),
        &key,
        b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.",
        "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b61161ae10b594f09e26a7e902ecbd0600691",
    );
}

#[test]
fn rsa_oaep_round_trip() {
    let (public, private) = pair(RsaOaep);
    let encrypted = cipher(CipherDirection::Encrypt, oaep(), &public, b"abc").unwrap();
    let decrypted = cipher(CipherDirection::Decrypt, oaep(), &private, &encrypted).unwrap();
    assert_eq!(*decrypted, *b"abc");
}

fn sign_and_verify(
    normalized: &dyn Fn() -> NormalizedAlgorithm,
    private: &CryptoKey,
    public: &CryptoKey,
    message: &[u8],
) -> Vec<u8> {
    let signature = SignOperation::new(SignMode::Sign, normalized(), private)
        .unwrap()
        .sign(message)
        .unwrap();
    let verifier = SignOperation::new(SignMode::Verify, normalized(), public).unwrap();
    assert!(verifier.verify(&signature, message).unwrap());
    assert!(!verifier.verify(&signature, b"other").unwrap());
    signature
}

#[test]
fn signatures() {
    let key = import(KeyFormat::Raw, b"Jefe", &hmac(None), false, Sign | Verify).unwrap();
    let signature = sign_and_verify(&|| plain(Hmac), &key, &key, b"what do ya want for nothing?");
    assert_eq!(
        signature,
        hex("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843")
    );

    let private = import(
        KeyFormat::Pkcs8,
        &hex("302e020100300506032b6570042204209d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"),
        &plain(Ed25519),
        true,
        Sign.into(),
    )
    .unwrap();
    let public = private.get_public_key(Verify.into()).unwrap();
    assert_eq!(
        export(KeyFormat::Raw, &public),
        hex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
    );
    let signature = sign_and_verify(&|| plain(Ed25519), &private, &public, b"");
    assert_eq!(
        signature,
        hex(
            "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"
        )
    );

    let (public, private) = pair(RsassaPkcs1V15);
    sign_and_verify(&|| plain(RsassaPkcs1V15), &private, &public, b"abc");
    let (public, private) = pair(RsaPss);
    let pss = || with(RsaPss, Params::RsaPss { salt_length: 32 });
    sign_and_verify(&pss, &private, &public, b"abc");
    for curve in [NamedCurve::P256, NamedCurve::P384, NamedCurve::P521] {
        let (public, private) = pair_of(&ec(Ecdsa, curve));
        let ecdsa = || {
            with(
                Ecdsa,
                Params::Ecdsa {
                    hash: HashAlgorithm::Sha256,
                },
            )
        };
        sign_and_verify(&ecdsa, &private, &public, b"abc");
    }
    for identifier in [MlDsa44, MlDsa65, MlDsa87] {
        let (public, private) = pair(identifier);
        sign_and_verify(&|| plain(identifier), &private, &public, b"abc");
    }
}

#[test]
fn derived_bits() {
    let key = kdf_key(Hkdf, &[0x0b; 22]);
    let normalized = with(
        Hkdf,
        Params::Hkdf {
            hash: HashAlgorithm::Sha256,
            info: secret_bytes(&hex("f0f1f2f3f4f5f6f7f8f9")),
            salt: secret_bytes(&hex("000102030405060708090a0b0c")),
        },
    );
    assert_eq!(
        *derive(normalized, &key, Some(336)).unwrap(),
        hex("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865")
    );

    let key = kdf_key(Pbkdf2, b"passwd");
    for (hash, length, expected) in [
        (
            HashAlgorithm::Sha256,
            256,
            "2d412f896e76685e30df569f0a740634e31f031f749d607d9e44210bffb91a6a",
        ),
        (
            HashAlgorithm::Sha1,
            160,
            "daf9cc951ad3c6d20188f5388f813513e5689d76",
        ),
        (
            HashAlgorithm::Sha3_256,
            128,
            "65e11b791af19991799380fffdc0b01d",
        ),
    ] {
        let normalized = with(
            Pbkdf2,
            Params::Pbkdf2 {
                hash,
                iterations: 2,
                salt: secret_bytes(b"salt"),
            },
        );
        assert_eq!(
            *derive(normalized, &key, Some(length)).unwrap(),
            hex(expected)
        );
    }

    let private = import(
        KeyFormat::Pkcs8,
        &hex("302e020100300506032b656e0422042077076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a"),
        &plain(X25519),
        false,
        DeriveBits.into(),
    )
    .unwrap();
    let public = import(
        KeyFormat::Raw,
        &hex("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f"),
        &plain(X25519),
        true,
        none(),
    )
    .unwrap();
    assert_eq!(
        *derive(ecdh(X25519, &public), &private, None).unwrap(),
        hex("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742")
    );

    let private = import(
        KeyFormat::Pkcs8,
        &hex("3081ee020100301006072a8648ce3d020106052b810400230481d63081d3020101044200d24870d3d40ac75467ceec811112dfeb8f8a89ae42729ec340594173d124a7b2292cec4b13cf3146033a05d58306aa60d31f51187e0fbb5759b1934161a45a2338a18189038186000400402b43eccfaa87d1788e12ed38157b88232d920e03ea17f43db5af29b830c295388671229bc9d415178b97196b2890394915526aca81b14e156ccb8206be939bbd00b02b51f029f1e39a6769988c96edd883216c1c076d08e035a43b8290263074230e3f4678019737f82b04fb5d665f612c56ee544a04523b5900290fb53bb87c42b9"),
        &ec(Ecdh, NamedCurve::P521),
        false,
        DeriveBits.into(),
    )
    .unwrap();
    let public = import(
        KeyFormat::Raw,
        &hex("04008e30a461f38cc3870178f5d6d562e3346caef4c02e2edc2e770fa104ad0c2d626629b2471f294ed1558da0f3f620b7add91516502dd6fa08a689bcfec1db13dfd2009629a844761cbe63732ddccd920bb3fde5f7bf0f55dc2e54d7b70d42eec68db1e64d34369abcd9f3dc1b7223009d702a941213d6f6d3edc24a68b737b1312d9ce1"),
        &ec(Ecdh, NamedCurve::P521),
        true,
        none(),
    )
    .unwrap();
    let shared = "01a2d7743cbaf63ef47636e2834de6067dce5393e6ffc12e926ee557cc57efb9606e9192c23615ecf921534f19ef0dfdfe66a90f28b24ed82bf787b1edf3aebcec8c";
    for (length, expected) in [
        (None, shared.to_owned()),
        (Some(521), format!("{}80", &shared[..130])),
        (Some(13), std::string::String::from("01a0")),
    ] {
        assert_eq!(
            *derive(ecdh(Ecdh, &public), &private, length).unwrap(),
            hex(&expected),
            "{length:?}"
        );
    }
}

#[test]
fn encapsulation_round_trip() {
    for identifier in [MlKem768, MlKem1024] {
        let (public, private) = pair(identifier);
        let (ciphertext, shared) = encapsulate(identifier, &public, EncapsulateBits).unwrap();
        let decapsulated = decapsulate(
            identifier,
            &private,
            DecapsulateBits,
            ciphertext.as_slice().into(),
        )
        .unwrap();
        assert_eq!(*decapsulated, *shared);
    }
}

#[test]
fn an_akp_cause_is_what_boringssl_said() {
    let bytes = |format, identifier: Algorithm, usage: KeyUsage| {
        import(format, &[0; 4], &plain(identifier), true, usage.into())
    };
    for result in [
        bytes(KeyFormat::RawPublic, MlDsa44, Verify),
        bytes(KeyFormat::RawSeed, MlKem768, DecapsulateBits),
        bytes(KeyFormat::Spki, MlDsa44, Verify),
        bytes(KeyFormat::Pkcs8, MlKem768, DecapsulateBits),
    ] {
        let Err(Error {
            cause: Some(Cause::Openssl(cause)),
            ..
        }) = result
        else {
            panic!()
        };
        assert_eq!(
            cause.errors.message().unwrap(),
            b"error:06000066:public key routines:OPENSSL_internal:DECODE_ERROR"
        );
    }
}

#[test]
fn keys_survive_export_and_import() {
    for identifier in [
        RsassaPkcs1V15,
        RsaPss,
        RsaOaep,
        Ecdsa,
        Ecdh,
        Ed25519,
        X25519,
        MlDsa44,
        MlDsa65,
        MlDsa87,
        MlKem768,
        MlKem1024,
    ] {
        let name = identifier.name();
        let (public, private) = pair(identifier);
        let normalized = import_params(identifier);
        let again = |format, key: &CryptoKey| {
            import(
                format,
                &export(format, key),
                &normalized,
                true,
                key.usages(),
            )
            .unwrap()
        };
        assert!(again(KeyFormat::Spki, &public) == public, "{name} spki");
        assert!(again(KeyFormat::Pkcs8, &private) == private, "{name} pkcs8");
        match identifier.key_class() {
            KeyClass::Akp(_) => {
                assert!(again(KeyFormat::RawPublic, &public) == public, "{name} raw");
                assert!(
                    again(KeyFormat::RawSeed, &private) == private,
                    "{name} seed"
                );
            }
            KeyClass::Ec | KeyClass::Okp(_) => {
                assert!(again(KeyFormat::Raw, &public) == public, "{name} raw");
            }
            _ => {}
        }
    }
    for identifier in [
        AesCtr,
        AesCbc,
        AesGcm,
        AesCfb,
        AesKw,
        Hmac,
        ChaCha20Poly1305,
    ] {
        let name = identifier.name();
        let key = secret(identifier);
        let normalized = import_params(identifier);
        let format = KeyFormat::RawSecret;
        let imported = import(
            format,
            &export(format, &key),
            &normalized,
            true,
            key.usages(),
        )
        .unwrap();
        assert!(imported == key, "{name} raw-secret");
    }
}
