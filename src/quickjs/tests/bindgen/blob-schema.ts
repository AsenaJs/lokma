/// What `b.blob` takes, in the place of `src/runtime/webcore/Blob.bind.ts`. The build would take a file with such a name: `prepare.ts` gives it one.
import * as b from "../../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::blob" });

export const Blob = b.class({
  rustPath: "crate::blob::Blob",
  refCounted: true,
  construct: { args: { parts: b.any } },
  static: {
    file: { returns: b.any, capability: "heap" },
    SMALLEST: { constant: 1 },
    LARGEST: { constant: 9, writable: true },
    kinds: { getter: b.any, looksLikeData: true, enumerable: true, configurable: true, capability: "heap" },
  },
  proto: { slice: { args: { start: b.i32, end: b.i32 }, returns: b.any, capability: "heap" } },
});

/** The keys of `EventTarget`, whose own schema needs the generators of JavaScriptCore. */
export const Target = b.class({
  rustPath: "crate::blob::Target",
  webIDL: true,
  final: false,
  structSize: 8,
  immutablePrototype: true,
  construct: "illegal",
});
export const DerivedTarget = b.class({
  rustPath: "crate::blob::DerivedTarget",
  extends: Target,
  webIDL: true,
  construct: "illegal",
});
