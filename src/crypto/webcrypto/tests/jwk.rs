//! The tables of JSON Web Keys, and their round trips.

use bun_core::String as BunString;

use super::super::json_web_key::KeyOps;
use super::*;
use crate::jwk::{MemberName, MemberValue};

fn base64url(bytes: &[u8]) -> std::string::String {
    let mut out = vec![0; bytes.len().div_ceil(3) * 4];
    let len = bun_base64::encode_url_safe(&mut out, bytes);
    out.truncate(len);
    std::string::String::from_utf8(out).unwrap()
}

#[derive(Clone, Default)]
struct Jwk {
    members: Vec<(&'static str, std::string::String)>,
    ext: Option<bool>,
    ops: Option<(KeyUsages, bool)>,
    has_oth: bool,
}

impl Jwk {
    fn get(&self, name: &str) -> Option<&str> {
        (self.members.iter().find(|it| it.0 == name)).map(|it| it.1.as_str())
    }

    fn without(&self, name: &str) -> Self {
        let mut jwk = self.clone();
        jwk.members.retain(|it| it.0 != name);
        jwk
    }

    fn set(&self, name: &'static str, value: &str) -> Self {
        let mut jwk = self.without(name);
        jwk.members.push((name, value.to_owned()));
        jwk
    }

    fn ops(&self, usages: KeyUsages, has_duplicate: bool) -> Self {
        Self {
            ops: Some((usages, has_duplicate)),
            ..self.clone()
        }
    }

    fn without_ops(&self) -> Self {
        Self {
            ops: None,
            ..self.clone()
        }
    }

    fn not_extractable(&self) -> Self {
        Self {
            ext: Some(false),
            ..self.clone()
        }
    }

    fn to_key(&self) -> JsonWebKey {
        let member = |name| {
            let text = self.get(name)?.to_owned().into_boxed_str();
            Some(BunString::static_(Box::leak(text)))
        };
        JsonWebKey {
            alg: member("alg"),
            crv: member("crv"),
            d: member("d"),
            dp: member("dp"),
            dq: member("dq"),
            e: member("e"),
            ext: self.ext,
            k: member("k"),
            key_ops: self.ops.map(|(known, has_found_duplicate)| KeyOps {
                known,
                unknown: Vec::new(),
                has_found_duplicate,
            }),
            kty: member("kty"),
            n: member("n"),
            has_oth: self.has_oth,
            p: member("p"),
            r#priv: member("priv"),
            r#pub: member("pub"),
            q: member("q"),
            qi: member("qi"),
            r#use: member("use"),
            x: member("x"),
            y: member("y"),
        }
    }

    fn import(
        &self,
        normalized: &NormalizedAlgorithm,
        is_extractable: bool,
        usages: KeyUsages,
    ) -> Result<CryptoKey> {
        import_key(
            KeyData::Jwk(&self.to_key()),
            normalized,
            is_extractable,
            usages,
        )
    }

    fn export(key: &CryptoKey) -> Self {
        let ExportedKey::Jwk(members) = export_key(KeyFormat::Jwk, key).unwrap() else {
            panic!()
        };
        let mut jwk = Self::default();
        for (name, value) in members {
            let name = match name {
                MemberName::Alg => "alg",
                MemberName::Crv => "crv",
                MemberName::D => "d",
                MemberName::Dp => "dp",
                MemberName::Dq => "dq",
                MemberName::E => "e",
                MemberName::Ext => "ext",
                MemberName::K => "k",
                MemberName::KeyOps => "key_ops",
                MemberName::Kty => "kty",
                MemberName::N => "n",
                MemberName::P => "p",
                MemberName::Priv => "priv",
                MemberName::Pub => "pub",
                MemberName::Q => "q",
                MemberName::Qi => "qi",
                MemberName::X => "x",
                MemberName::Y => "y",
            };
            match value {
                MemberValue::Text(text) => jwk.members.push((name, text.to_owned())),
                MemberValue::Bytes(bytes) => jwk.members.push((name, base64url(&bytes))),
                MemberValue::BorrowedBytes(bytes) => jwk.members.push((name, base64url(bytes))),
                MemberValue::Ext => jwk.ext = Some(true),
                MemberValue::KeyOps(usages) => jwk.ops = Some((usages, false)),
            }
        }
        jwk
    }
}

/// Each case is the key, the usages if not the usual ones, and what comes of it for an extractable key.
fn jwk_rows(
    table: &mut Table,
    identifier: Algorithm,
    usual: KeyUsages,
    cases: Vec<(std::string::String, Jwk, Option<KeyUsages>, Expect)>,
) {
    let name = identifier.name();
    for (case, jwk, usages, expected) in cases {
        table.row(
            format_args!("{name} {case}"),
            jwk.import(&import_params(identifier), true, usages.unwrap_or(usual)),
            expected,
        );
    }
}

macro_rules! cases {
    ($($case:expr, $jwk:expr, $usages:expr, $expected:expr;)*) => {
        vec![$((std::string::String::from($case), $jwk, $usages, $expected)),*]
    };
}

const USE: Expect = data("Invalid JWK \"use\" Parameter");
const ALG: Expect = data("JWK \"alg\" does not match the requested algorithm");
const KTY: Expect = data("Invalid JWK \"kty\" Parameter");
const DUPLICATE: Expect = data("Duplicate key operation");
const OPS: Expect = data("Key operations and usage mismatch");
const EXT: Expect = data("JWK \"ext\" Parameter and extractable mismatch");

fn rsa_private_jwk() -> Jwk {
    Jwk::default()
        .set("kty", "RSA")
        .set("n", "oHloj-xCIbz9oyphKbzcd6z9V8uApGZjUgE79X_zlkSj1eBAVma-u4BM-LYp0ymi9l3rd9lEON9o_4qQs3Te271QTsJ5HFdAc47izwb390KfkJaM_gjhtxHs8XTRMLOZ0P9i5r9ozMQMIqDs4Fc-2EvJcGjFCs3jAuaz-8gdVp8")
        .set("e", "AQAB")
        .set("d", "DGY6dz2_lwtweP40zLyhjQO0_ZF6qqPt_QTzD5M9NzlYLsCUPWN_TaM_ufXwAbdqtpOSNqFMiAJx1_uVFltWPs_-Xx5PEX9pe9glczbpoQYUbWkgwbLlkKTAEs_YWzBQQch-qphaYvvdksfI1jbSKu3vhf7-zp_LhSf9ZAxLK7E")
        .set("p", "0aXUcsOcHWScbAPwlRMjr1OL2QWAYgHxI1v_RFE9wfhMYI9e3oR0mcTVxOjkD12WyWN0tSNOaYhptQ8ySaMbkQ")
        .set("q", "w_RVFeyQig5denvQcr6NKuVRPlV5z3TDkK8MVI23CVop7fsAPVLSpWsNQrHGfbwlBEI1-1QAj0jHx4tJ731XLw")
        .set("dp", "Dppjev7_H9kDQE7h8jBcGvlR03MbpzgFaPYeiM6z44_9GfjCnfNR_-gDD-08_YkCWNLRrVBhRN6YpmEBmrl-0Q")
        .set("dq", "Y-8kwYSfBjljRQcF_K7fccP3lhGjiMCkyBHt-OU5NsTL43mB2sR1dzVMUvo1H4SnYC-gNifWDTzx3ftUXpYOsw")
        .set("qi", "bYo0_caUtH8ybOzPJhYJiWVSwp-2jhhNcMj-HKMA1KY1psUB1fABM8YMm1NpFBaSmjwaq5yJ0uHtd7zagy6ECg")
}

#[test]
fn import_rsa_jwk() {
    let mut table = Table::default();
    let private = rsa_private_jwk();
    let public = Jwk::default()
        .set("kty", "RSA")
        .set("n", private.get("n").unwrap())
        .set("e", "AQAB");
    for (identifier, usage, public_usage, private_usage) in [
        (
            RsaPss,
            syntax("Unsupported key usage for an RSA-PSS key"),
            Verify,
            Sign,
        ),
        (
            RsassaPkcs1V15,
            syntax("Unsupported key usage for an RSASSA-PKCS1-v1_5 key"),
            Verify,
            Sign,
        ),
        (
            RsaOaep,
            syntax("Unsupported key usage for an RSA-OAEP key"),
            Encrypt,
            Decrypt,
        ),
    ] {
        let expected_use = match identifier {
            RsaOaep => "enc",
            _ => "sig",
        };
        for (jwk, usual, is_private) in [
            (&public, public_usage, false),
            (&private, private_usage, true),
        ] {
            let usual = KeyUsages::from(usual);
            let cases = cases![
                "good", jwk.clone(), None, OK;
                "good use", jwk.set("use", expected_use), None, OK;
                "no kty", jwk.without("kty"), None, INVALID_KEY;
                "bad kty", jwk.set("kty", "zzz"), None, INVALID_KEY;
                "use", jwk.set("use", "zzz"), None, USE;
                "use, no usage", jwk.set("use", "zzz"), Some(none()), if is_private { EMPTY_PRIVATE } else { OK };
                "duplicate operation", jwk.ops(usual, true), None, INVALID_KEY;
                "operations", jwk.ops(none(), false), None, INVALID_KEY;
                "ext", jwk.not_extractable(), None, INVALID_KEY;
                "alg", jwk.set("alg", "zzz"), None, ALG;
                "empty alg", jwk.set("alg", ""), None, ALG;
                "use and kty", jwk.set("use", "zzz").set("kty", "zzz"), None, USE;
                "use and alg", jwk.set("use", "zzz").set("alg", "zzz"), None, USE;
                "alg and kty", jwk.set("alg", "zzz").set("kty", "zzz"), None, ALG;
                "operations and alg", jwk.ops(none(), false).set("alg", "zzz"), None, ALG;
                "operations and kty", jwk.ops(none(), false).set("kty", "zzz"), None, INVALID_KEY;
                "ext and alg", jwk.not_extractable().set("alg", "zzz"), None, ALG;
                "usage and kty", jwk.set("kty", "zzz"), Some(Encrypt | Sign), usage;
                "no n", jwk.without("n"), None, INVALID_KEY;
                "junk n", jwk.set("n", "!!!!"), None, INVALID_KEY;
                "n of one zero byte", jwk.set("n", "AA"), None, INVALID_KEY;
                "no e", jwk.without("e"), None, INVALID_KEY;
                "junk e", jwk.set("e", "!!!!"), None, INVALID_KEY;
                "e in the standard alphabet", jwk.set("e", "+/+/"), None, INVALID_KEY;
                "e with a space", jwk.set("e", "AQAB "), None, INVALID_KEY;
                "padded e", jwk.set("e", "AQAB===="), None, OK;
                "oth", Jwk { has_oth: true, ..jwk.clone() }, None, INVALID_KEY;
            ];
            jwk_rows(&mut table, identifier, usual, cases);
        }
        jwk_rows(
            &mut table,
            identifier,
            private_usage.into(),
            cases![
                "no d", private.without("d"), None, usage;
                "empty d", private.set("d", ""), None, INVALID_KEY;
                "no p", private.without("p"), None, INVALID_KEY;
                "empty q", private.set("q", ""), None, INVALID_KEY;
                "junk dp", private.set("dp", "!!!!"), None, INVALID_KEY;
                "no dq", private.without("dq"), None, INVALID_KEY;
                "no qi", private.without("qi"), None, INVALID_KEY;
                "wrong p", private.set("p", "AQAB"), None, INVALID_KEY;
                "no crt", private.without("p").without("q").without("dp").without("dq").without("qi"), None, INVALID_KEY;
            ],
        );
    }
}

fn p256_jwk() -> Jwk {
    Jwk::default()
        .set("kty", "EC")
        .set("crv", "P-256")
        .set("x", "ROxelGJHfvEWa2jMXlnHlYlA1W9W7niFXCtSxbLr_Ss")
        .set("y", "b6j4gIuQ8diSz9gJYmqOQlrA3mt2DcygCg7QKdAf4f4")
}

const P256_D: &str = "DjtT35qW1Kob7iLB07CASoujMb9cxYaK0aCuz9diWn0";

#[test]
fn import_ec_jwk() {
    const CRV: Expect = data("JWK \"crv\" does not match the requested algorithm");
    let mut table = Table::default();
    let public = p256_jwk();
    let private = p256_jwk().set("d", P256_D);
    let zeros = base64url(&[0; 32]);
    for (identifier, usage, public_usages, private_usages) in [
        (
            Ecdsa,
            syntax("Unsupported key usage for an ECDSA key"),
            Verify.into(),
            KeyUsages::from(Sign),
        ),
        (
            Ecdh,
            syntax("Unsupported key usage for an ECDH key"),
            none(),
            DeriveBits.into(),
        ),
    ] {
        let is_ecdsa = identifier == Ecdsa;
        for (jwk, usual, is_private) in [
            (&public, public_usages, false),
            (&private, private_usages, true),
        ] {
            let has_usages = is_ecdsa || is_private;
            let checks_operations = if has_usages { INVALID_KEY } else { OK };
            let alg = if is_ecdsa { ALG } else { OK };
            let cases = cases![
                "good", jwk.clone(), None, OK;
                "no kty", jwk.without("kty"), None, INVALID_KEY;
                "bad kty", jwk.set("kty", "zzz"), None, INVALID_KEY;
                "use", jwk.set("use", "zzz"), None, if has_usages { USE } else { OK };
                "duplicate operation", jwk.ops(usual, true), None, INVALID_KEY;
                "operations", jwk.ops(none(), false), None, checks_operations;
                "ext", jwk.not_extractable(), None, INVALID_KEY;
                "alg", jwk.set("alg", "zzz"), None, alg;
                "alg and kty", jwk.set("alg", "zzz").set("kty", "zzz"), None, if is_ecdsa { ALG } else { INVALID_KEY };
                "operations and alg", jwk.ops(none(), false).set("alg", "zzz"), None, if is_ecdsa { ALG } else { checks_operations };
                "usage and kty", jwk.set("kty", "zzz"), Some(Encrypt | Sign), usage;
                "no x", jwk.without("x"), None, INVALID_KEY;
                "junk y", jwk.set("y", "!!!!"), None, INVALID_KEY;
                "off the curve", jwk.set("x", &zeros), None, INVALID_KEY;
                "no crv", jwk.without("crv"), None, INVALID_KEY;
                "no crv, alg", jwk.without("crv").set("alg", "zzz"), None, INVALID_KEY;
                "other crv", jwk.set("crv", "P-384"), None, CRV;
                "empty crv", jwk.set("crv", ""), None, CRV;
                "crv and alg", jwk.set("crv", "P-384").set("alg", "zzz"), None, CRV;
                "crv and use", jwk.set("crv", "P-384").set("use", "zzz"), None, if has_usages { USE } else { CRV };
                "crv and kty", jwk.set("crv", "P-384").set("kty", "zzz"), None, CRV;
            ];
            jwk_rows(&mut table, identifier, usual, cases);
        }
        jwk_rows(
            &mut table,
            identifier,
            private_usages,
            cases![
                "no d", private.without("d"), None, usage;
                "empty d", private.set("d", ""), None, INVALID_KEY;
                "wrong d", private.set("d", &zeros), None, INVALID_KEY;
                "no usage", private.clone(), Some(none()), EMPTY_PRIVATE;
            ],
        );
    }
}

fn ed_jwk() -> Jwk {
    Jwk::default()
        .set("kty", "OKP")
        .set("crv", "Ed25519")
        .set("x", "E_FmTtwfkMMVr8gScP0-E0FZNTgD3QyeWFwubFEBg3U")
}

fn x_jwk() -> Jwk {
    Jwk::default()
        .set("kty", "OKP")
        .set("crv", "X25519")
        .set("x", "f4zP824ZbALjV70jHjFy0wvFir9GJV2ao1TG88Q9liU")
}

const ED_D: &str = "4lbLS6vJNLtVLJ6DVBI3Fb5m2QB-uR_XpHVJ22nC_G4";
const X_D: &str = "T4oM20Dew7nu9cnhHvseHhyz75zTELQ_1uNk_g_8hZ4";

#[test]
fn import_okp_jwk() {
    const CRV: Expect = data("JWK \"crv\" Parameter and algorithm name mismatch");
    let mut table = Table::default();
    for (identifier, public, d, usage, public_usages, private_usages) in [
        (
            Ed25519,
            ed_jwk(),
            ED_D,
            syntax("Unsupported key usage for an Ed25519 key"),
            KeyUsages::from(Verify),
            KeyUsages::from(Sign),
        ),
        (
            X25519,
            x_jwk(),
            X_D,
            syntax("Unsupported key usage for an X25519 key"),
            none(),
            DeriveBits.into(),
        ),
    ] {
        let is_ed = identifier == Ed25519;
        let private = public.set("d", d);
        let alg = if is_ed { ALG } else { OK };
        for (jwk, usual, is_private) in [
            (&public, public_usages, false),
            (&private, private_usages, true),
        ] {
            let has_usages = is_ed || is_private;
            let checks_operations = if has_usages { INVALID_KEY } else { OK };
            let cases = cases![
                "good", jwk.clone(), None, OK;
                "no kty", jwk.without("kty"), None, INVALID_KEY;
                "bad kty", jwk.set("kty", "zzz"), None, INVALID_KEY;
                "use", jwk.set("use", "zzz"), None, if has_usages { USE } else { OK };
                "duplicate operation", jwk.ops(usual, true), None, INVALID_KEY;
                "operations", jwk.ops(none(), false), None, checks_operations;
                "ext", jwk.not_extractable(), None, INVALID_KEY;
                "alg", jwk.set("alg", "zzz"), None, alg;
                "alg and kty", jwk.set("alg", "zzz").set("kty", "zzz"), None, if is_ed { ALG } else { INVALID_KEY };
                "usage and kty", jwk.set("kty", "zzz"), Some(Encrypt | Sign), usage;
                "no x", jwk.without("x"), None, INVALID_KEY;
                "short x", jwk.set("x", "AAAA"), None, INVALID_KEY;
                "no crv", jwk.without("crv"), None, INVALID_KEY;
                "no crv, alg", jwk.without("crv").set("alg", "zzz"), None, if is_ed { ALG } else { INVALID_KEY };
                "other crv", jwk.set("crv", "P-384"), None, CRV;
                "crv and alg", jwk.set("crv", "P-384").set("alg", "zzz"), None, CRV;
                "crv and use", jwk.set("crv", "P-384").set("use", "zzz"), None, if has_usages { USE } else { CRV };
                "crv and kty", jwk.set("crv", "P-384").set("kty", "zzz"), None, CRV;
            ];
            jwk_rows(&mut table, identifier, usual, cases);
        }
        jwk_rows(
            &mut table,
            identifier,
            private_usages,
            cases![
                "no d", private.without("d"), None, usage;
                "empty d", private.set("d", ""), None, INVALID_KEY;
                "x of another key", private.set("x", &base64url(&[9; 32])), None, INVALID_KEY;
            ],
        );
    }
    let private = ed_jwk().set("d", ED_D);
    let seed = hex("e256cb4babc934bb552c9e8354123715be66d9007eb91fd7a47549db69c2fc6e");
    let public = hex("13f1664edc1f90c315afc81270fd3e134159353803dd0c9e585c2e6c51018375");
    let long = |first: &[u8], second: &[u8]| base64url(&[first, second].concat());
    jwk_rows(
        &mut table,
        Ed25519,
        Sign.into(),
        cases![
            "alg EdDSA", private.set("alg", "EdDSA"), None, OK;
            "alg Ed25519", private.set("alg", "Ed25519"), None, OK;
            "d with the public key", private.set("d", &long(&seed, &public)), None, OK;
            "d with another key", private.set("d", &long(&seed, &seed)), None, INVALID_KEY;
        ],
    );
}

#[test]
fn import_akp_jwk() {
    const NAME: Expect = data("JWK \"alg\" Parameter and algorithm name mismatch");
    let mut table = Table::default();
    for (identifier, usage) in [
        (MlDsa44, syntax("Unsupported key usage for a ML-DSA-44 key")),
        (
            MlKem768,
            syntax("Unsupported key usage for a ML-KEM-768 key"),
        ),
    ] {
        let (public_key, private_key) = pair(identifier);
        let public = Jwk::export(&public_key);
        let private = Jwk::export(&private_key);
        let allowed = identifier.allowed_usages();
        for (jwk, usual, is_private) in [
            (&public, allowed.public, false),
            (&private, allowed.private_or_secret, true),
        ] {
            let cases = cases![
                "good", jwk.clone(), None, OK;
                "no kty", jwk.without("kty"), None, INVALID_KEY;
                "bad kty", jwk.set("kty", "zzz"), None, KTY;
                "no alg", jwk.without("alg"), None, INVALID_KEY;
                "no pub", jwk.without("pub"), None, INVALID_KEY;
                "use", jwk.set("use", "zzz"), None, USE;
                "use, no usage", jwk.set("use", "zzz"), Some(none()), if is_private { EMPTY_PRIVATE } else { OK };
                "duplicate operation", jwk.ops(usual, true), None, DUPLICATE;
                "operations", jwk.ops(none(), false), None, OPS;
                "ext", jwk.not_extractable(), None, EXT;
                "alg", jwk.set("alg", "zzz"), None, NAME;
                "use and kty", jwk.set("use", "zzz").set("kty", "zzz"), None, KTY;
                "use and alg", jwk.set("use", "zzz").set("alg", "zzz"), None, USE;
                "operations and alg", jwk.ops(none(), false).set("alg", "zzz"), None, OPS;
                "ext and alg", jwk.not_extractable().set("alg", "zzz"), None, EXT;
                "usage and kty", jwk.set("kty", "zzz"), Some(Encrypt | Sign), KTY;
                "usage and alg", jwk.without_ops().set("alg", "zzz"), Some(Encrypt | Sign), NAME;
                "usage", jwk.without_ops(), Some(Encrypt | Sign), usage;
                "usage and junk pub", jwk.without_ops().set("pub", "!!!!"), Some(Encrypt | Sign), usage;
                "junk pub", jwk.set("pub", "!!!!"), None, INVALID_KEY;
            ];
            jwk_rows(&mut table, identifier, usual, cases);
        }
        jwk_rows(
            &mut table,
            identifier,
            allowed.public,
            cases![
                "empty pub", public.set("pub", ""), None, INVALID_KEY_WITH_CAUSE;
                "short pub", public.set("pub", "AAAA"), None, INVALID_KEY_WITH_CAUSE;
            ],
        );
        jwk_rows(
            &mut table,
            identifier,
            allowed.private_or_secret,
            cases![
                "no priv", private.without("priv"), None, usage;
                "empty priv", private.set("priv", ""), None, INVALID_KEY_WITH_CAUSE;
                "short priv", private.set("priv", "AAAA"), None, INVALID_KEY_WITH_CAUSE;
                "junk priv", private.set("priv", "!!!!"), None, INVALID_KEY;
                "short pub of a private key", private.set("pub", "AAAA"), None, INVALID_KEY;
            ],
        );
    }
}

#[test]
fn import_oct_jwk() {
    const ZERO: Expect = data("Zero-length key is not supported");
    const LENGTH: Expect = data("Invalid key length");
    let mut table = Table::default();
    let k16 = base64url(&[1; 16]);
    let jwk = Jwk::default().set("kty", "oct").set("k", &k16);

    for identifier in [AesCtr, AesCbc, AesGcm, AesCfb, AesKw] {
        let usual = identifier.allowed_usages().private_or_secret;
        let mut cases = cases![
            "good", jwk.clone(), None, OK;
            "good use", jwk.set("use", "enc"), None, OK;
            "no kty", jwk.without("kty"), None, GENERIC_DATA;
            "bad kty", jwk.set("kty", "zzz"), None, GENERIC_DATA;
            "use", jwk.set("use", "zzz"), None, GENERIC_DATA;
            "use, no usage", jwk.set("use", "zzz"), Some(none()), EMPTY_SECRET;
            "duplicate operation", jwk.ops(usual, true), None, GENERIC_DATA;
            "operations", jwk.ops(none(), false), None, GENERIC_DATA;
            "ext", jwk.not_extractable(), None, GENERIC_DATA;
            "alg", jwk.set("alg", "zzz"), None, GENERIC_DATA;
            "usage and kty", jwk.set("kty", "zzz"), Some(Sign.into()), syntax("Unsupported key usage for an AES key");
            "no k", jwk.without("k"), None, GENERIC_DATA;
            "junk k", jwk.set("k", "!!!!"), None, GENERIC_DATA;
            "padded k", jwk.set("k", &format!("{k16}==")), None, OK;
            "k in the standard alphabet", jwk.set("k", &"+/".repeat(16)), None, GENERIC_DATA;
            "k with a space", jwk.set("k", &format!(" {k16}")), None, GENERIC_DATA;
        ];
        for (length, expected) in [(0, GENERIC_DATA), (15, GENERIC_DATA), (24, OK), (32, OK)] {
            cases.push((
                format!("k of {length} bytes"),
                jwk.set("k", &base64url(&vec![1; length])),
                None,
                expected,
            ));
        }
        jwk_rows(&mut table, identifier, usual, cases);
    }

    let usual = KeyUsages::from(Sign);
    jwk_rows(
        &mut table,
        Hmac,
        usual,
        cases![
            "good", jwk.clone(), None, OK;
            "no kty", jwk.without("kty"), None, INVALID_KEY;
            "bad kty", jwk.set("kty", "zzz"), None, KTY;
            "no k", jwk.without("k"), None, INVALID_KEY;
            "use", jwk.set("use", "zzz"), None, USE;
            "duplicate operation", jwk.ops(usual, true), None, DUPLICATE;
            "operations", jwk.ops(none(), false), None, OPS;
            "ext", jwk.not_extractable(), None, EXT;
            "alg", jwk.set("alg", "zzz"), None, ALG;
            "use and kty", jwk.set("use", "zzz").set("kty", "zzz"), None, KTY;
            "use and alg", jwk.set("use", "zzz").set("alg", "zzz"), None, USE;
            "operations and alg", jwk.ops(none(), false).set("alg", "zzz"), None, OPS;
            "operations and kty", jwk.ops(none(), false).set("kty", "zzz"), None, KTY;
            "ext and alg", jwk.not_extractable().set("alg", "zzz"), None, EXT;
            "usage and kty", jwk.set("kty", "zzz"), Some(Encrypt.into()), syntax("Unsupported key usage for HMAC key");
            "empty k", jwk.set("k", ""), None, ZERO;
            "junk k", jwk.set("k", "!!!!"), None, ZERO;
            "k QUJDRA", jwk.set("k", "QUJDRA"), None, OK;
            "k QUJDRA====", jwk.set("k", "QUJDRA===="), None, OK;
            "k QUJD=", jwk.set("k", "QUJD="), None, OK;
            "k QUJDRB", jwk.set("k", "QUJDRB"), None, OK;
            "k -_-_", jwk.set("k", "-_-_"), None, OK;
            "k QUJDR", jwk.set("k", "QUJDR"), None, ZERO;
            "k +/+/", jwk.set("k", "+/+/"), None, ZERO;
            "k QU=JD", jwk.set("k", "QU=JD"), None, ZERO;
            "k QUJD space", jwk.set("k", "QUJD "), None, ZERO;
            "k QUJD newline", jwk.set("k", "QUJD\n"), None, ZERO;
            "k space QUJD", jwk.set("k", " QUJD"), None, ZERO;
            "k ====", jwk.set("k", "===="), None, ZERO;
        ],
    );
    for (length, expected) in [(128, OK), (256, LENGTH)] {
        table.row(
            format_args!("HMAC of length {length}"),
            jwk.import(&hmac(Some(length)), true, usual),
            expected,
        );
    }
    table.row(
        "HMAC length and alg",
        jwk.set("alg", "zzz").import(&hmac(Some(256)), true, usual),
        ALG,
    );

    let jwk = Jwk::default()
        .set("kty", "oct")
        .set("k", &base64url(&[1; 32]));
    let usual = KeyUsages::from(Encrypt);
    jwk_rows(
        &mut table,
        ChaCha20Poly1305,
        usual,
        cases![
            "good", jwk.clone(), None, OK;
            "alg C20P", jwk.set("alg", "C20P"), None, OK;
            "no kty", jwk.without("kty"), None, INVALID_KEY;
            "bad kty", jwk.set("kty", "zzz"), None, KTY;
            "no k", jwk.without("k"), None, INVALID_KEY;
            "use", jwk.set("use", "zzz"), None, USE;
            "duplicate operation", jwk.ops(usual, true), None, DUPLICATE;
            "operations", jwk.ops(none(), false), None, OPS;
            "ext", jwk.not_extractable(), None, EXT;
            "alg", jwk.set("alg", "zzz"), None, ALG;
            "empty k", jwk.set("k", ""), None, LENGTH;
            "short k", jwk.set("k", "AAAA"), None, LENGTH;
            "junk k", jwk.set("k", "!!!!"), None, INVALID_KEY;
            "k with a space", jwk.set("k", "AAAA "), None, INVALID_KEY;
        ],
    );
}

#[test]
fn import_usage_errors_of_a_jwk() {
    const KTY: Expect = data("Invalid JWK \"kty\" Parameter");
    let mut table = Table::default();
    let jwk = Jwk::default().set("kty", "nope");
    let rows = |table: &mut Table, identifier: Algorithm, expected: [Expect; 3]| {
        let cases = [
            ("no usage", false, none()),
            ("bad usage", false, Encrypt | Sign),
            ("extractable", true, none()),
        ];
        for ((case, is_extractable, usages), expected) in cases.into_iter().zip(expected) {
            table.row(
                format_args!("{} jwk {case}", identifier.name()),
                jwk.import(&import_params(identifier), is_extractable, usages),
                expected,
            );
        }
    };
    for (identifier, usage) in [
        (
            RsassaPkcs1V15,
            "Unsupported key usage for an RSASSA-PKCS1-v1_5 key",
        ),
        (RsaPss, "Unsupported key usage for an RSA-PSS key"),
        (RsaOaep, "Unsupported key usage for an RSA-OAEP key"),
        (Ecdsa, "Unsupported key usage for an ECDSA key"),
        (Ecdh, "Unsupported key usage for an ECDH key"),
        (Ed25519, "Unsupported key usage for an Ed25519 key"),
        (X25519, "Unsupported key usage for an X25519 key"),
    ] {
        rows(
            &mut table,
            identifier,
            [INVALID_KEY, syntax(usage), INVALID_KEY],
        );
    }
    for identifier in [MlDsa44, MlKem768] {
        rows(&mut table, identifier, [KTY; 3]);
    }
    for identifier in [AesCtr, AesCbc, AesGcm, AesCfb, AesKw] {
        let usage = syntax("Unsupported key usage for an AES key");
        rows(&mut table, identifier, [GENERIC_DATA, usage, GENERIC_DATA]);
    }
    let usage = syntax("Unsupported key usage for HMAC key");
    rows(&mut table, Hmac, [KTY, usage, KTY]);
    let usage = syntax("Unsupported key usage for a ChaCha20-Poly1305 key");
    rows(&mut table, ChaCha20Poly1305, [KTY, usage, KTY]);
    for identifier in [Hkdf, Pbkdf2] {
        rows(&mut table, identifier, [UNSUPPORTED; 3]);
    }
}

#[test]
fn import_of_an_unknown_curve() {
    let mut table = Table::default();
    let unknown = || with(Ecdsa, Params::EcKey { named_curve: None });
    let jwk = Jwk::default()
        .set("kty", "EC")
        .set("x", "AA")
        .set("y", "AA");
    table.row(
        "unknown curve, jwk",
        jwk.set("crv", "P-256")
            .import(&unknown(), true, Verify.into()),
        data("JWK \"crv\" does not match the requested algorithm"),
    );
    table.row(
        "unknown curve, jwk without crv",
        jwk.import(&unknown(), true, Verify.into()),
        INVALID_KEY,
    );
}

#[test]
fn keys_survive_a_jwk() {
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
        let (public, private) = pair(identifier);
        for key in [&public, &private] {
            let imported = Jwk::export(key)
                .import(&import_params(identifier), true, key.usages())
                .unwrap();
            assert!(imported == *key, "{}", identifier.name());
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
        let key = secret(identifier);
        let imported = Jwk::export(&key)
            .import(&import_params(identifier), true, key.usages())
            .unwrap();
        assert!(imported == key, "{}", identifier.name());
    }
}
