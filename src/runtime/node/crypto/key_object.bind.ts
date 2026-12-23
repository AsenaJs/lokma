import * as b from "../../../codegen/bindgen-lib.ts";
import { CryptoKey } from "../../../jsc/webcore/SubtleCrypto.bind.ts";

const js = { capability: "js", throws: true } as const;
const method = { enumerable: false, invalidThis: "throwAsNode", ...js } as const;
const accessor = { invalidThis: "accept", capability: "heap", throws: true } as const;
const toCryptoKey = (rustName: string) =>
  ({
    args: { algorithm: b.any, extractable: b.any, keyUsages: b.any },
    returns: b.object,
    rustName,
    ...method,
    invalidThis: "throwAsMember",
  }) as const;
const subclass = { configurable: true, inheritsToStringTag: true } as const;
const construct = { args: { handle: b.any }, rustName: "constructor_with_handle", ...js } as const;
const typedConstruct = { args: { type: b.any, handle: b.any }, rustName: "constructor", ...js } as const;
const exportMethod = (rustName: string) =>
  ({ args: { options: b.any }, returns: b.any.returning("string", "object"), rustName, ...method }) as const;

export const KeyObjectType = b.enumeration(["public", "private", "secret"]);
export const AsymmetricKeyTypeName = b.enumeration([
  "rsa",
  "dsa",
  "dh",
  "ec",
  "ed25519",
  "x25519",
  "ml-dsa-44",
  "ml-dsa-65",
  "ml-dsa-87",
  "ml-kem-768",
  "ml-kem-1024",
]);

const toJS = { toJS: true } as const;
export const RsaKeyDetails = b.dictionary({ modulusLength: b.u32, publicExponent: b.any }, toJS);
export const DsaKeyDetails = b.dictionary({ modulusLength: b.u32, divisorLength: b.u32 }, toJS);
export const EcKeyDetails = b.dictionary({ namedCurve: b.string.local }, toJS);

export const KeyObject = b.class({
  rustPath: "crate::node::crypto::key_object::KeyObject",
  final: false,
  jsType: "JSC::ObjectType",
  configurable: true,
  estimatedSize: true,
  construct: { args: { type: b.any, handle: b.any }, ...js },
  static: {
    from: {
      args: { key: b.instance(() => CryptoKey) },
      expected: { key: ["CryptoKey"] },
      returns: b.self,
      enumerable: false,
      ...js,
    },
  },
  proto: {
    equals: {
      rustName: "do_equals",
      args: { otherKeyObject: b.any },
      returns: b.bool,
      ...method,
      invalidThis: "accept",
    },
    type: { getter: KeyObjectType, invalidThis: "throwAsNode" },
  },
  calledFromCpp: { equals: { args: { other: b.any }, returns: b.bool } },
});

export const SecretKeyObject = b.class({
  extends: KeyObject,
  ...subclass,
  construct,
  proto: {
    export: { ...exportMethod("export_secret"), invalidThis: "accept" },
    symmetricKeySize: { getter: b.u32, ...accessor },
    toCryptoKey: toCryptoKey("secret_to_crypto_key"),
  },
});

export const AsymmetricKeyObject = b.class({
  extends: KeyObject,
  final: false,
  ...subclass,
  construct: { args: { type: b.any, handle: b.any }, length: 0, rustName: "constructor", ...js },
  noConstructorProperty: true,
  proto: {
    asymmetricKeyType: { getter: AsymmetricKeyTypeName.optional, ...accessor },
    asymmetricKeyDetails: { getter: b.any, ...accessor },
  },
});

export const PublicKeyObject = b.class({
  extends: AsymmetricKeyObject,
  ...subclass,
  construct: typedConstruct,
  constructorName: "KeyObject",
  proto: { export: exportMethod("export_public"), toCryptoKey: toCryptoKey("public_to_crypto_key") },
});

export const PrivateKeyObject = b.class({
  extends: AsymmetricKeyObject,
  ...subclass,
  construct: typedConstruct,
  constructorName: "KeyObject",
  proto: { export: exportMethod("export_private"), toCryptoKey: toCryptoKey("private_to_crypto_key") },
});
