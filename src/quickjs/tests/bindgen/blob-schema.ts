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

/** Keys of a schema that the classes of `src/jsc/bindgen_test.bind.ts` do not have. */
export const Key = b.class({
  rustPath: "crate::blob::Key",
  construct: { args: { bits: b.u32 } },
  call: { args: { bits: b.u32 }, returns: b.self, capability: "heap", rustName: "doubled" },
  own: { bits: { getter: b.u32, configurable: true } },
  proto: {
    usage: { getter: b.u32, ignoresAssignment: "lenientSetter" },
    fixed: { getter: b.u32, configurable: true, ignoresAssignment: true },
  },
});

/** WebIDL: the promise of a call that throws stays pending in a context that has stopped. */
export const later = b.fn({
  args: { delay: b.f64 },
  returns: b.any,
  capability: "heap",
  throws: true,
  rejects: true,
  webIDL: true,
});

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
