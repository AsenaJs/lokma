import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node::node_tls_certificates" });

const rust = (name: string) => `crate::node::node_tls_certificates::${name}` as const;
const certificates = { returns: b.any, capability: "heap", throws: true } as const;

/** `tls.rootCertificates`: frozen. */
export const getBundledRootCertificates = b.fn(certificates);
/** The certificates of `NODE_EXTRA_CA_CERTS`: frozen. */
export const getExtraCACertificates = b.fn({ ...certificates, rustPath: rust("get_extra_ca_certificates") });
/** The trust store of the system: frozen. */
export const getSystemCACertificates = b.fn({ ...certificates, rustPath: rust("get_system_ca_certificates") });
/** What OpenSSL's default file and directory hold: frozen. */
export const getOpenSSLDefaultCertificates = b.fn({
  ...certificates,
  rustPath: rust("get_openssl_default_certificates"),
});
/** Loads `NODE_EXTRA_CA_CERTS`, which prints its warning once in the process. */
export const loadExtraCACertificates = b.fn({ rustPath: rust("load_extra_ca_certificates") });
/** The certificates of an iterable of PEM strings and views, each once. */
export const parseCACertificates = b.fn({
  args: { certs: b.any },
  returns: b.any,
  capability: "js",
  throws: true,
  rustPath: rust("parse_ca_certificates"),
});
/** `(names: Map<string, T>, servername: string) => T | undefined`, matched as a listener matches its names. */
export const selectServerName = b.fn({
  args: { names: b.any, servername: b.any },
  returns: b.any,
  capability: "heap",
  throws: true,
});
/** `hash` is the SHA-256 of a DER `SubjectPublicKeyInfo`. */
export const addBlockedSPKIForTesting = b.fn({
  args: { hash: b.any, lastNotBefore: b.any, lastNotAfter: b.any },
  capability: "heap",
  throws: true,
  rustPath: rust("add_blocked_spki_for_testing"),
});
export const clearBlockedSPKIsForTesting = b.fn({ rustPath: rust("clear_blocked_spkis_for_testing") });
export const putBoringSSLErrorForTesting = b.fn({ rustPath: rust("put_boringssl_error_for_testing") });
export const takeBoringSSLErrorQueueForTesting = b.fn({
  ...certificates,
  rustPath: rust("take_boringssl_error_queue_for_testing"),
});
